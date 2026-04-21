/* ================================================================
 * server.c - UDP Multicast Server with File Registry
 *
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Joins a multicast group and receives serialized JSON strings over
 * UDP. Each datagram contains metadata for one file (or an array of
 * file objects). The server parses the JSON with cJSON, prints it,
 * and registers each file in a linked-list-based FileInfo registry
 * that tracks which clients possess each file by SHA-256 hash.
 *
 * Runs continuously until Ctrl+C.
 *
 * Usage: ./server <multicast_ip> <port>
 * Example: ./server 239.0.0.1 5000
 * ================================================================ */

// C library headers
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

// Networking headers
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

// cJSON library
#include "libs/cJSON.h"

// Shared utilities
#include "utils/utils.h"

// File registry for client tracking
#include "file_registry.h"


/* ================================================================
 * BUFFER_SIZE: Maximum bytes for an incoming UDP datagram.
 *
 * The maximum UDP payload is 65507 bytes
 * 65535 - 20 byte IP header - 8 byte UDP header
 * = 65507 + 1 byte null terminator
 * = 65508
 * ================================================================ */
#define UDP_PAYLOAD_LIMIT 65507
#define BUFFER_SIZE 65508


int joinMulticastGroup(int sd, const char *multicastIP);
void handleFileObject(struct FileInfo **head, cJSON *obj, const char *ip, int port);
void dispatchRequest(int sd, cJSON *obj, struct FileInfo **head,
                     struct sockaddr_in *from, const char *ip, int port);
void handleQuery(int sd, struct FileInfo *head, struct sockaddr_in *from);


/* ================================================================
 * main():
 * Orchestrator for Server
 *
 * Flow:
 *   1. Validate arguments (multicast IP, port)
 *   2. Create socket and bind to port
 *   3. Join the multicast group
 *   4. Receive loop:
 *      - receive object OR array JSON string
 *      - parse and display
 *      - register files in FileInfo linked list
 *      - print the full file registry
 *      - repeat
 *   5. Cleanup (unreachable, server runs until Ctrl+C)
 * ================================================================ */
int main(int argc, char *argv[]) {
    int sd;                             // Socket descriptor
    struct sockaddr_in server_address;  // Server address structure
    int portNumber;                     // Validated port number
    char *dirPath;                      // Unused for server (set to NULL)
    struct FileInfo *fileList = NULL;   // Linked list head for file registry

    printf("========================SETUP========================\n");

    /* ----------------------------------------------------------
     * Step 1: Validate arguments and set server IP address
     *
     * MODE_SERVER expects: ./server <multicast_ip> <port>
     * ---------------------------------------------------------- */
    struct in_addr multicast_check;
    validateArguments(argc, argv, &multicast_check, &portNumber, &dirPath, MODE_SERVER);

    // Step 2: Create UDP socket and bind to port
    setupSocket(&sd, portNumber, &server_address, MODE_SERVER);

    // Step 3: Join the multicast group
    if (joinMulticastGroup(sd, argv[1]) == -1) {
        printf("Error: Failed to join multicast group %s\n", argv[1]);
        close(sd);
        exit(1);
    }

    printf("Socket created, joined multicast group %s on port %d...\n",
           argv[1], portNumber);
    printf("=====================================================\n");
    printf("Listening for incoming JSON data...\n\n");

    // Step 4: Receive loop
    char buffer[BUFFER_SIZE];              // Buffer for incoming datagram
    struct sockaddr_in client_address;     // Filled by recvfrom() with sender info
    socklen_t addr_len;                    // Length of client address struct
    int bytesReceived;                     // Number of bytes received
    char clientIP[INET_ADDRSTRLEN];        // Sender IP as printable string
    int lastRegistryLines = 0;             // Lines printed by the last registry display

    while (1) {
        // Reset addr_len before EACH recvfrom() call.
        addr_len = sizeof(client_address);

        // recvfrom(): Receive a UDP datagram.
        bytesReceived = recvfrom(sd, buffer, BUFFER_SIZE - 1, 0,
                                (struct sockaddr *)&client_address, &addr_len);

        if (bytesReceived == -1) {
            perror("recvfrom");
            continue; // Skip and continue running
        }

        /* ----------------------------------------------------------
         * Erase ONLY the previous file registry section.
         *
         * Move the cursor up by the number of lines the last 
         * printFileList() call produced, then erase from the cursor
         * to the end of the screen. Preserves the setup banner and 
         * all log messages (received from, registration arrows) while 
         * the registry table refreshes in place at the bottom.
         *
         * ANSI escape sequences used:
         *  - \033[<N>A: move cursor up N lines
         *  - \033[J: erase from cursor to end of screen
         *
         * On the very first datagram (lastRegistryLines == 0),
         * nothing is erased.
         * ---------------------------------------------------------- */
        if (lastRegistryLines > 0) {
            printf("\033[%dA\033[J", lastRegistryLines);
            printf("\n");  // Flushes and adds blank line separating previous entry
        }

        // Null terminate buffer
        buffer[bytesReceived] = '\0';

        // Convert client binary IP to string and display
        inet_ntop(AF_INET, &client_address.sin_addr, clientIP, INET_ADDRSTRLEN);
        printf("Received from %s:%d\n", clientIP, ntohs(client_address.sin_port));
        printf("=====================================================\n");

        // Parse the received JSON string with cJSON object
        cJSON *json = cJSON_Parse(buffer);
        if (json == NULL) {
            printf("Error: Invalid JSON received.\n");
            printf("Raw data: %s\n", buffer);
            printf("=====================================================\n\n");
            continue; // Don't crash, keep listening
        }

        /* ----------------------------------------------------------
         * Array vs Object Detection
         *
         * Client may send one JSON object at a time or send a JSON
         * array containing multiple file objects. Need to handle both
         * cases.
         * ---------------------------------------------------------- */
        // Array case: iterate over each element in the array
        if (cJSON_IsArray(json)) {
            int arraySize = cJSON_GetArraySize(json);
            printf("Received array with %d file(s):\n\n", arraySize);

            for (int i = 0; i < arraySize; i++) {
                cJSON *item = cJSON_GetArrayItem(json, i);
                // Print the parsed JSON
                char *printed = cJSON_Print(item);
                if (printed != NULL) {
                    printf("%s\n", printed);
                    cJSON_free(printed);
                }
                else {
                    printf("Error: Could not print array item %d\n", i);
                }

                // Route this file object through the requestType dispatcher
                dispatchRequest(sd, item, &fileList, &client_address,
                                clientIP, ntohs(client_address.sin_port));
            }
        }
        // Single object case: print it directly
        else if (cJSON_IsObject(json)) {
            // Print the parsed JSON
            char *printed = cJSON_Print(json);
            if (printed != NULL) {
                printf("%s\n", printed);
                cJSON_free(printed);
            } else {
                printf("Error: Could not print JSON object\n");
            }

            // Route this JSON object through the requestType dispatcher
            dispatchRequest(sd, json, &fileList, &client_address,
                            clientIP, ntohs(client_address.sin_port));
        }
        // Unexpected JSON type (not an object or array)
        else {
            printf("Error: Unexpected JSON format (not an object or array)\n");
            printf("Raw data: %s\n", buffer);
        }

        /* Display the full file registry after each datagram
         * Store line count to erase this section next time */
        lastRegistryLines = printFileList(fileList);

        // Free the cJSON object
        cJSON_Delete(json);

    }

    // Cleanup (unreachable, loop runs until Ctrl+C)
    close(sd);
    return 0;
}



/* ================================================================
 * joinMulticastGroup():
 * Join a UDP socket to a multicast group
 *
 * Parameters:
 *  - sd: socket descriptor
 *  - multicastIP: multicast group IP address
 *
 * Returns:
 *  - 0 on success
 *  - -1 on error (perror)
 * ================================================================ */
int joinMulticastGroup(int sd, const char *multicastIP) {
    struct ip_mreq mreq;

    // Zero out multicast request structure
    memset(&mreq, 0, sizeof(mreq));

    /* -------------------------------------------------------------
     * 1. Convert the multicast IP string to binary
     * 2. Fill in the multicast request structure
     *     - imr_multiaddr: multicast group IP address
     *     - imr_interface: which network interface to use
     * -------------------------------------------------------------- */
    int result = inet_pton(AF_INET, multicastIP, &mreq.imr_multiaddr);
    if (result == 0) {
        fprintf(stderr, "joinMulticastGroup: invalid IP address format: %s\n",
                multicastIP);
        return -1;
    }
    else if (result == -1) {
        perror("inet_pton");
        return -1;
    }
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);

    /* -------------------------------------------------------------
     * Join the multicast group
     * 
     * - IPPROTO_IP: IP Proctocol IPv4 level option
     * - IP_ADD_MEMBERSHIP: Add multicast membership option
     * ------------------------------------------------------------- */
    if (setsockopt(sd, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                   &mreq, sizeof(mreq)) == -1) {
        perror("setsockopt IP_ADD_MEMBERSHIP");
        return -1;
    }

    return 0;
}



/* ================================================================
 * handleFileObject():
 * Helper to register a single JSON file object into the linked
 * list and report the result.
 *
 * Parameters:
 *   head      - pointer to pointer to the linked list head
 *   obj       - parsed cJSON object containing file metadata
 *   ip        - sender's IP address string
 *   port      - sender's port number
 * ================================================================ */
void handleFileObject(struct FileInfo **head, cJSON *obj,
                      const char *ip, int port) {
    int result = registerFile(head, obj, ip, port);
    if (result != 0) {
        printf("Warning: Failed to register file from %s:%d\n", ip, port);
    }
}


/* ================================================================
 * dispatchRequest():
 * Reads "requestType" from a parsed JSON object and routes to the
 * matching handler:
 *   - "upload" -> handleFileObject() (Lab 5 registration path)
 *   - "query"  -> handleQuery()
 * 
 * Logs and returns for missing or unknown requestType values.
 *
 * Parameters:
 *   sd    - server socket descriptor
 *   obj   - parsed cJSON object
 *   head  - double pointer to the FileInfo list head
 *   from  - the sender's sockaddr_in from recvfrom()
 *   ip    - sender's IP as printable string
 *   port  - sender's port (host byte order)
 * ================================================================ */
void dispatchRequest(int sd, cJSON *obj, struct FileInfo **head,
                     struct sockaddr_in *from, const char *ip, int port) {
    cJSON *typeItem = cJSON_GetObjectItem(obj, "requestType");
    const char *reqType = cJSON_GetStringValue(typeItem);

    // Validate, requestType must be present.
    if (reqType == NULL) {
        printf("  -> Error: missing requestType field, dropping\n");
        return;
    }

    // Upload request, handle the file object.
    if (strcmp(reqType, "upload") == 0) {
        handleFileObject(head, obj, ip, port);
    }
    
    // Query request, handle the query object.
    else if (strcmp(reqType, "query") == 0) {
        printf("  -> Received query from %s:%d\n", ip, port);
        handleQuery(sd, *head, from);
    }
    
    // Unknown requestType, drop the request.
    else {
        printf("  -> Error: unknown requestType '%s', dropping\n", reqType);
    }
}


/* ================================================================
 * handleQuery():
 * Builds a queryResponse JSON object from the current registry
 * and unicasts it back to the sender captured by recvfrom().
 *
 * Parameters:
 *   sd   - server socket descriptor (same socket that received)
 *   head - registry head (read-only walk)
 *   from - sender sockaddr_in captured by recvfrom() (unicast dest)
 * 
 * QueryResponse Object:
 *   {
 *     "requestType": "queryResponse",
 *     "files": [
 *       {
 *         "filename":     "...",
 *         "fileSize":     ...,
 *         "fullFileHash": "...",
 *         "clientIPs":    ["...", "..."],
 *         "ports":        [..., ...]
 *       },
 *       ...
 *     ]
 *   }
 * 
 * ================================================================ */
void handleQuery(int sd, struct FileInfo *head, struct sockaddr_in *from) {
    // Step 1: Build the root queryResponse object
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        printf("Error: cJSON_CreateObject failed in handleQuery\n");
        return;
    }

    // Add the requestType field to the root object.
    cJSON_AddStringToObject(root, "requestType", "queryResponse");

    // Add the files array to the root object.
    cJSON *files = cJSON_AddArrayToObject(root, "files");

    // Step 2: Iterate through FileInfo nodes in the registry.
    for (struct FileInfo *n = head; n != NULL; n = n->next) {
        // Create a new JSON object for the file.
        cJSON *f = cJSON_CreateObject();

        // Add the node filename, fileSize, and fullFileHash fields to the file object.
        cJSON_AddStringToObject(f, "filename",     n->filename);
        cJSON_AddNumberToObject(f, "fileSize",     (double)n->fileSize);
        cJSON_AddStringToObject(f, "fullFileHash", n->fullFileHash);

        // Add the clientIPs and ports arrays to the file object.
        cJSON *ips   = cJSON_AddArrayToObject(f, "clientIPs");
        cJSON *ports = cJSON_AddArrayToObject(f, "ports");

        // Iterate through the node's peers.
        for (int i = 0; i < n->numberOfPeers; i++) {
            // Add the node clientIP and clientPort to the file object arrays.
            cJSON_AddItemToArray(ips,   cJSON_CreateString(n->clientIP[i]));
            cJSON_AddItemToArray(ports, cJSON_CreateNumber(n->clientPort[i]));
        }

        // Add the file object to the files array.
        cJSON_AddItemToArray(files, f);
    }

    // Step 3: Serialize the queryResponse object to an unformatted string to be sent.
    char *s = cJSON_PrintUnformatted(root);
    if (s == NULL) {
        printf("Error: cJSON_PrintUnformatted failed for queryResponse\n");
        cJSON_Delete(root);
        return;
    }

    // Step 4: Validate the queryResponse object size is within the UDP payload limit.
    size_t len = strlen(s);
    if (len > UDP_PAYLOAD_LIMIT) {
        fprintf(stderr,
                "queryResponse exceeds UDP limit (%zu > %d) - send aborted\n",
                len, UDP_PAYLOAD_LIMIT);
        cJSON_free(s);
        cJSON_Delete(root);
        return;
    }

    // Step 5: Unicast the response to the sender's address.
    ssize_t sent = sendto(sd, s, len, 0, (struct sockaddr *)from, sizeof(*from));
    if (sent == -1) {
        perror("sendto");
    }
    else {
        char ipStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &from->sin_addr, ipStr, sizeof(ipStr));
        printf("  -> Sent queryResponse (%zd bytes) to %s:%d\n",
               sent, ipStr, ntohs(from->sin_port));
    }

    // Step 6: Cleanup: free both the printed string and the tree.
    cJSON_free(s);
    cJSON_Delete(root);
}
