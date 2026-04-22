/* ================================================================
 * client.c - UDP Multicast Client for File Metadata Transmission
 *
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Reads a directory of files, breaks each file into 500KB chunks,
 * computes SHA256 hashes for each chunk and the full file, then
 * stores chunks in a CHUNKS/ subdirectory, and sends each file's
 * JSON metadata as a separate UDP datagram to a multicast group.
 *
 * Usage: ./client <multicast_ip> <port> <directory_path>
 * Example: ./client 239.0.0.1 5000 ./input/AllFiles
 * ================================================================ */

// C library headers
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>           // printing int64_t fileSize

// POSIX/system headers
#include <unistd.h>
#include <sys/stat.h>
#include <sys/select.h>         // fd_set, FD_ZERO, FD_SET, FD_ISSET, select
#include <dirent.h>

// Networking headers
#include <netinet/in.h>

// Project headers
#include "libs/cJSON.h"
#include "utils/utils.h"
#include "file_processing.h"
#include "file_registry.h"      // struct FileInfo, registerFileFromQueryResponse

#define BUFFER_SIZE 65508


// Forward declarations
static int  uploadDirectory(int sd, const struct sockaddr_in *server_address,
                            const char *destIP, int destPort,
                            const char *dirPath, const char *chunksDir);
static int  sendQuery(int sd, const struct sockaddr_in *server_address);
static int  readMenuChoice(void);
static void renderLiveRegion(struct FileInfo *head, int *rendered);
static void handleIncomingResponse(int sd, struct FileInfo **aggregated);


/* ================================================================
 * main():
 * Orchestrator for Client
 *
 * Flow:
 *   Phase 1 setup and upload:
 *     1. Validate arguments (multicast IP, port, directory path)
 *     2. Create socket and set destination address
 *     3. Create CHUNKS/ subdirectory
 *     4. Upload file metadata for each file in the directory
 *   Phase 2 event loop:
 *     5. select() on stdin + socket, dispatch to menu handler or
 *        incoming queryResponse handler until user chooses exit
 *   Phase 3 cleanup:
 *     6. Free aggregated registry and close socket
 * ================================================================ */
int main(int argc, char *argv[]) {
    int sd;                             // Socket descriptor
    struct sockaddr_in server_address;  // Server address
    int portNumber;                     // Port number
    char *dirPath;                      // Directory path

    printf("========================SETUP========================\n");

    /* ----------------------------------------------------------
     * Step 1: Validate arguments and set server IP address
     *
     * MODE_CLIENT expects: ./client <multicast_ip> <port> <dir>
     * ---------------------------------------------------------- */
    validateArguments(argc, argv, &server_address.sin_addr, &portNumber, &dirPath, MODE_CLIENT);

    /* ----------------------------------------------------------
     * Step 2: Create UDP socket
     * - does NOT bind: OS will assign an source port
     * ---------------------------------------------------------- */
    setupSocket(&sd, portNumber, &server_address, MODE_CLIENT);

    // Print the destination IP and Port and Directory Path
    printf("Socket created, destination set to %s:%d\n", argv[1], portNumber);
    printf("Directory: %s\n", dirPath);

    // Step 3: Create CHUNKS/ subdirectory inside the given directory
    char chunksDir[1024];
    snprintf(chunksDir, sizeof(chunksDir), "%s/CHUNKS", dirPath);

    // mkdir() returns -1 on error; EEXIST means it already exists (OK)
    if (mkdir(chunksDir, 0755) == -1 && errno != EEXIST) {
        perror("mkdir");
        printf("Error: Could not create CHUNKS directory: %s\n", chunksDir);
        close(sd);
        exit(1);
    }
    printf("CHUNKS directory: %s\n", chunksDir);

    printf("=====================================================\n\n");

    // Step 4: Upload metadata for each file in the directory to the multicast group
    if (uploadDirectory(sd, &server_address, argv[1], portNumber, dirPath, chunksDir) != 0) {
        close(sd);
        exit(1);
    }

    printf("All files processed and sent. Entering menu.\n");

    /* ----------------------------------------------------------
     * Step 5: Event loop
     *
     * select() blocks until user menu input (stdin) or the socket
     * receives a queryResponse from a server, then dispatch based
     * on which fd.
     * ---------------------------------------------------------- */
    struct FileInfo *aggregated = NULL;  // client-side aggregated registry
    int rendered = 0;                    // 0 until renderLiveRegion has anchored once

    renderLiveRegion(aggregated, &rendered);  // initial menu prompt

    while (1) {
        // Rebuild the fd_set every iteration and clear state
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        FD_SET(sd, &fds);
        int max = (sd > STDIN_FILENO) ? sd : STDIN_FILENO;

        // NULL timeout: block indefinitely until at least one fd is readable.
        int rc = select(max + 1, &fds, NULL, NULL, NULL);
        if (rc < 0) {
            if (errno == EINTR) {
                continue; // interrupted by signal: just retry
            }
            else {
                perror("select");
                break; // error: exit the loop
            }
        }

        // Two independent if branches. A single select() can report both fds ready simultaneously.
        // Stdin branch: user typed a menu choice
        if (FD_ISSET(STDIN_FILENO, &fds)) {
            int choice = readMenuChoice();
            if (choice == 1) {
                sendQuery(sd, &server_address);
            }
            else if (choice == 2 || choice == -2) {
                break;  // explicit exit (2) or EOF / ^D (-2)
            }
            // choice == -1 (invalid) falls through to the re-render, silently reprompt
            renderLiveRegion(aggregated, &rendered);
        }

        // Socket branch: a server replied with a queryResponse
        if (FD_ISSET(sd, &fds)) {
            handleIncomingResponse(sd, &aggregated);
            renderLiveRegion(aggregated, &rendered);
        }
    }

    
    // Step 6 cleanup: walk the aggregated list, free every node, and close the socket.
    freeFileRegistry(&aggregated);
    close(sd);

    printf("Exiting...\n");
    return 0;
}


/* ================================================================
 * uploadDirectory():
 * Iterates over files in `dirPath`, processes each with processFile()
 * (chunk + hash + store), and sends each file's JSON metadata as a UDP
 * datagram to the multicast group.
 *
 * Parameters:
 *  - sd:             UDP socket descriptor
 *  - server_address: destination (multicast group + port)
 *  - destIP:         multicast IP string
 *  - destPort:       destination port
 *  - dirPath:        directory to scan for files
 *  - chunksDir:      directory where chunks will be written
 *
 * Returns: 0 on success, -1 if the directory could not be opened.
 * ================================================================ */
static int uploadDirectory(int sd, const struct sockaddr_in *server_address,
                           const char *destIP, int destPort,
                           const char *dirPath, const char *chunksDir) {
    DIR *dir = opendir(dirPath);
    if (dir == NULL) {
        perror("opendir");
        printf("Error: Could not open directory: %s\n", dirPath);
        return -1;
    }

    // Process, serialize, send each file
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        // Skip "." and ".." directory entries
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        // Build full path to the file
        char filePath[1024];
        snprintf(filePath, sizeof(filePath), "%s/%s", dirPath, entry->d_name);

        // Check if this entry is a regular file using stat()
        struct stat entryStat;
        if (stat(filePath, &entryStat) == -1) {
            perror("stat");
            printf("Error: Could not stat file: %s, skipping\n", entry->d_name);
            continue;
        }
        if (!S_ISREG(entryStat.st_mode)) {
            continue; // Skip directories, symlinks, etc
        }

        printf("Processing: %s (%lld bytes)\n", entry->d_name, (long long)entryStat.st_size);

        // Step a: Process the file: chunk it, hash it, store chunks
        cJSON *fileObj = processFile(filePath, entry->d_name, chunksDir);
        if (fileObj == NULL) {
            printf("Warning: Failed to process %s, skipping\n", entry->d_name);
            continue;
        }

        // Step b: Serialize object to unformatted JSON string for sending
        char *jsonString = cJSON_PrintUnformatted(fileObj);
        if (jsonString == NULL) {
            printf("Error: cJSON_PrintUnformatted() failed for %s, skipping\n",
                   entry->d_name);
            cJSON_Delete(fileObj);
            continue;
        }

        // Step c: Send the JSON datagram via sendto()
        ssize_t bytesSent = sendto(sd, jsonString, strlen(jsonString), 0,
                                   (const struct sockaddr *)server_address,
                                   sizeof(*server_address));

        if (bytesSent == -1) {
            perror("sendto");
            printf("Error: Failed to send data for %s, skipping\n", entry->d_name);
        }

        // Step d: Print what was sent (formatted)
        char *formattedJson = cJSON_Print(fileObj);
        if (formattedJson != NULL) {
            printf("Sent to %s:%d:\n", destIP, destPort);
            printf("=====================================================\n");
            printf("%s\n", formattedJson);
            printf("=====================================================\n\n");
            cJSON_free(formattedJson);
        }

        // Step e: Cleanup and delay
        cJSON_free(jsonString);
        cJSON_Delete(fileObj);
        // usleep(500000);
    }

    closedir(dir);
    return 0;
}


/* ================================================================
 * sendQuery():
 * Sends a multicast `query` request to the configured group.
 * Servers on the group reply with a unicast `queryResponse`
 *
 * Parameters:
 *  - sd:             UDP socket descriptor
 *  - server_address: multicast destination (group + port)
 * ================================================================ */
static int sendQuery(int sd, const struct sockaddr_in *server_address) {
    // Step 1: Build the query object: {"requestType":"query"}
    cJSON *q = cJSON_CreateObject();
    if (q == NULL) {
        printf("Error: cJSON_CreateObject failed in sendQuery\n");
        return -1;
    }
    cJSON_AddStringToObject(q, "requestType", "query");

    // Step 2: Serialize to a compact JSON string
    char *s = cJSON_PrintUnformatted(q);
    if (s == NULL) {
        printf("Error: cJSON_PrintUnformatted failed in sendQuery\n");
        cJSON_Delete(q);
        return -1;
    }

    // Step 3: Multicast the query datagram
    ssize_t sent = sendto(sd, s, strlen(s), 0,
                          (const struct sockaddr *)server_address,
                          sizeof(*server_address));

    // Step 4: Cleanup printed string and cJSON tree
    cJSON_free(s);
    cJSON_Delete(q);

    if (sent == -1) {
        perror("sendto(query)");
        return -1;
    }
    return 0;
}


/* ================================================================
 * readMenuChoice():
 * Reads one line from stdin and interprets it as a menu choice.
 *
 * Returns:
 *    1   -> user entered "1" (query)
 *    2   -> user entered "2" (exit)
 *   -1   -> invalid input (empty line, non-"1"/"2" text)
 *   -2   -> EOF on stdin (Ctrl-D or closed stdin)
 * ================================================================ */
static int readMenuChoice(void) {
    // Step 1: Read one line (up to 63 chars + null terminator) from stdin.
    char line[64];
    if (fgets(line, sizeof(line), stdin) == NULL) {
        return -2;
    }

    /* ----------------------------------------------------------
     * Step 2: Strip the trailing newline that fgets preserves, if
     * present. Guarded by len > 0 so we never touch line[-1] on an
     * empty buffer.
     * ---------------------------------------------------------- */
    size_t len = strlen(line);
    if (len > 0 && line[len - 1] == '\n') {
        line[len - 1] = '\0';
    }

    // Step 3: Strict match. Anything other than exactly "1" or "2" is invalid.
    if (strcmp(line, "1") == 0) return 1;
    if (strcmp(line, "2") == 0) return 2;
    return -1;
}


/* ================================================================
 * renderLiveRegion():
 * Redraws the live region at the bottom of the terminal:
 * The aggregated file table (if any) plus the menu and the "> " prompt.
 *
 * ANSI cursor save/restore to anchor the top of the region:
 *  - \033[s: save the current cursor position
 *  - \033[u: restore the cursor to the saved position
 *  - \033[J: erase from cursor to end of screen
 *
 * Parameters:
 *   head     - aggregated FileInfo list (NULL = empty state, table suppressed)
 *   rendered - in/out flag: 0 on the first call (no anchor yet), nonzero after.
 * 
 * ================================================================ */
static void renderLiveRegion(struct FileInfo *head, int *rendered) {
    /* ----------------------------------------------------------
     * Step 1: On re-render, restore cursor to the saved anchor and
     * erase everything below it. First call: nothing to restore.
     * ---------------------------------------------------------- */
    if (*rendered) {
        printf("\033[u\033[J");
    }

    // Step 2: Save the current cursor position as the anchor for NEXT cycle.
    printf("\033[s");

    // Step 3: Table (only if we have aggregated entries).
    if (head != NULL) {
        printf("\nFiles Available Across Servers:\n");

        const char *hr = "--------------------------------------------------------";
        printf("%s\n", hr);
        printf("Choice | File Name                  | Size     | Full Hash\n");
        printf("%s\n", hr);

        int choice = 1;
        for (struct FileInfo *n = head; n != NULL; n = n->next) {
            printf("%-6d | %-26s | %8" PRId64 " | %s\n",
                   choice++, n->filename, n->fileSize, n->fullFileHash);
        }
        printf("\n");
    }

    // Step 4: Menu options + prompt.
    printf("Select an option:\n");
    printf("1. Request JSON of files from servers\n");
    printf("2. Exit\n");
    printf("> ");

    // Step 5: Flush the stdout buffer to ensure the prompt is displayed.
    fflush(stdout);
    // Flip the flag so subsequent calls erase.
    *rendered = 1;
}


/* ================================================================
 * handleIncomingResponse():
 * Reads one UDP datagram from sd, expects a queryResponse, and
 * merges its files[] into the aggregated FileInfo registry. Silently 
 * drops any datagram whose requestType is not "queryResponse".
 *
 * Parameters:
 *   sd         - socket descriptor (the same one we send on)
 *   aggregated - pointer to the head pointer of the client-side registry;
 *                double pointer because merging may create the first node
 * ================================================================ */
static void handleIncomingResponse(int sd, struct FileInfo **aggregated) {
    // Step 1: Receive a UDP datagram from the multicast group.
    char buf[BUFFER_SIZE];
    struct sockaddr_in from;
    socklen_t fromlen = sizeof(from);

    ssize_t n = recvfrom(sd, buf, sizeof(buf) - 1, 0,
                         (struct sockaddr *)&from, &fromlen);
    if (n < 0) {
        perror("recvfrom(queryResponse)");
        return;
    }
    buf[n] = '\0'; // Null terminate the buffer.

    // Step 2: Parse the raw bytes into a cJSON tree.
    cJSON *root = cJSON_Parse(buf);
    if (root == NULL) {
        printf("Error: Invalid JSON on client socket, dropping\n");
        return;
    }

    // Step 3: Validate requestType. Anything other than "queryResponse" is dropped.
    const char *reqType = cJSON_GetStringValue(
        cJSON_GetObjectItem(root, "requestType"));
    if (reqType == NULL || strcmp(reqType, "queryResponse") != 0) {
        cJSON_Delete(root);
        return;
    }

    // Step 4: Extract the files[] array.
    cJSON *files = cJSON_GetObjectItem(root, "files");
    if (!cJSON_IsArray(files)) {
        printf("Error: queryResponse missing 'files' array, dropping\n");
        cJSON_Delete(root);
        return;
    }

    // Step 5: Merge every file entry into the aggregated registry.
    int count = cJSON_GetArraySize(files);
    for (int i = 0; i < count; i++) {
        cJSON *f = cJSON_GetArrayItem(files, i);
        if (registerFileFromQueryResponse(aggregated, f) != 0) {
            printf("Warning: could not merge queryResponse file index %d\n", i);
        }
    }

    // Step 6: Free the parsed tree (children are freed recursively).
    cJSON_Delete(root);
}
