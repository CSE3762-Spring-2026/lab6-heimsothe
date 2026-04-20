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

// POSIX/system headers
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>

// Networking headers
#include <netinet/in.h>

// Project headers
#include "libs/cJSON.h"
#include "utils/utils.h"
#include "file_processing.h"


/* ================================================================
 * main():
 * Orchestrator for Client
 *
 * Flow:
 *   1. Validate arguments (multicast IP, port, directory path)
 *   2. Create socket and set destination address
 *   3. Create CHUNKS/ subdirectory
 *   4. Open directory and iterate over regular files
 *   5. For each file:
 *      a. processFile() -> cJSON object with metadata
 *          - chunk, hash, store
 *      b. Serialize to unformatted JSON string (for sending)
 *      c. Print formatted JSON + destination to stdout
 *      d. sendto() the compact JSON to the multicast group
 *      e. Cleanup and sleep 500ms
 *   6. Cleanup and exit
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

    // Step 4: Open directory and iterate over files
    DIR *dir = opendir(dirPath);
    if (dir == NULL) {
        perror("opendir");
        printf("Error: Could not open directory: %s\n", dirPath);
        close(sd);
        exit(1);
    }

    // Step 5: Process, serialize, send each file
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

        // Step 5a: Process the file: chunk it, hash it, store chunks
        cJSON *fileObj = processFile(filePath, entry->d_name, chunksDir);
        if (fileObj == NULL) {
            printf("Warning: Failed to process %s, skipping\n", entry->d_name);
            continue;
        }

        // Step 5b: Serialize object to unformatted JSON string for sending
        char *jsonString = cJSON_PrintUnformatted(fileObj);
        if (jsonString == NULL) {
            printf("Error: cJSON_PrintUnformatted() failed for %s, skipping\n",
                   entry->d_name);
            cJSON_Delete(fileObj);
            continue;
        }


        // Step 5c: Send the JSON datagram via sendto()
        ssize_t bytesSent = sendto(sd, jsonString, strlen(jsonString), 0,
                                   (struct sockaddr *)&server_address,
                                   sizeof(server_address));

        if (bytesSent == -1) {
            perror("sendto");
            printf("Error: Failed to send data for %s, skipping\n", entry->d_name);
        }

        // Step 5d: Print what was sent (formatted)
        char *formattedJson = cJSON_Print(fileObj);
        if (formattedJson != NULL) {
            printf("Sent to %s:%d:\n", argv[1], portNumber);
            printf("=====================================================\n");
            printf("%s\n", formattedJson);
            printf("=====================================================\n\n");
            cJSON_free(formattedJson);
        }

        // Step 5e: Cleanup and delay
        cJSON_free(jsonString);
        cJSON_Delete(fileObj);
        usleep(500000);
    }

    // Step 6: Cleanup
    closedir(dir);
    close(sd);

    printf("All files processed and sent.\n");
    return 0;
}
