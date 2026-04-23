/* ================================================================
 * file_registry.c - File Registry Linked List Implementation
 *
 * Author: Elijah Heimsoth
 * Date: 04-09-2026
 *
 * Data structure and functions for tracking file registrations
 * from multiple clients. Each file is identified by its SHA-256
 * hash, and stores a list of up to MAXPEERS clients (IP + port) 
 * that possess it.
 * ================================================================ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "file_registry.h"


/* ================================================================
 *                        INTERNAL HELPERS
 * ================================================================ */

/* ================================================================
 * findFileByHash():
 * Search the linked list for a node with a matching fullFileHash.
 *
 * Parameters:
 *  - head: pointer to the first node in the linked list
 *  - hash: the SHA-256 hash string to search for
 *
 * Returns: pointer to the matching node, or NULL if not found
 * 
 * ================================================================ */
static struct FileInfo *findFileByHash(struct FileInfo *head, const char *hash) {
    struct FileInfo *current = head;

    while (current != NULL) {
        /* Compare the full 64-character hash strings strcmp() returns 0
         * when strings are equal. */ 
        if (strcmp(current->fullFileHash, hash) == 0) {
            return current;  // Found match
        }

        // Move to the next node
        current = current->next;
    }

    return NULL;  // No match found
}


/* ================================================================
 * isClientRegistered():
 * Check if a client, identified by IP + port, is already registered 
 * in a FileInfo node's peer arrays.
 *
 * Parameters:
 *  - node: the FileInfo node to check
 *  - ip: client IP address string
 *  - port: client port number
 *
 * Returns: 1 if the client is already registered, 0 if not
 * 
 * ================================================================ */
static int isClientRegistered(struct FileInfo *node, const char *ip, int port) {
    for (int i = 0; i < node->numberOfPeers; i++) {
        /* Check both IP and port - a client is uniquely identified
         * by the (IP, port) pair from recvfrom(). */
        if (strcmp(node->clientIP[i], ip) == 0 &&
            node->clientPort[i] == port) {
            return 1;  // Duplicate found
        }
    }

    return 0;  // Not registered
}


/* ================================================================
 * addPeerToFile():
 * Add a client's IP and port to an existing FileInfo node.
 * Checks for duplicates and MAXPEERS capacity before adding.
 *
 * Parameters:
 *  - node: the FileInfo node to add the client to
 *  - ip: client IP address string
 *  - port: client port number
 *
 * Returns: 0 on success, -1 if duplicate or MAXPEERS reached
 * 
 * ================================================================ */
static int addPeerToFile(struct FileInfo *node, const char *ip, int port) {
    // Check for duplicate, same client already registered
    if (isClientRegistered(node, ip, port)) {
        return -1;
    }

    // Check if capacity exceeds MAXPEERS
    if (node->numberOfPeers >= MAXPEERS) {
        printf("  -> MAXPEERS (%d) reached for file %s\n",
               MAXPEERS, node->filename);
        return -1;
    }

    /* ----------------------------------------------------------
     * Add the new client to the next available slot.
     * numberOfPeers == count and the index for the next insertion.
     * ---------------------------------------------------------- */
    strncpy(node->clientIP[node->numberOfPeers], ip, INET_ADDRSTRLEN - 1);
    node->clientIP[node->numberOfPeers][INET_ADDRSTRLEN - 1] = '\0';
    node->clientPort[node->numberOfPeers] = port;
    node->numberOfPeers++;

    return 0;  // Success
}


/* ================================================================
 * createFileInfo():
 * Allocates a new FileInfo node, initializes all fields, and
 * registers the first client.
 *
 * Parameters:
 *  - filename: the file's name
 *  - hash: the file's SHA-256 hash string
 *  - ip: first client's IP address string
 *  - port: first client's port number
 *
 * Returns: pointer to the new node, or NULL on malloc failure
 * 
 * ================================================================ */
static struct FileInfo *createFileInfo(const char *filename, const char *hash,
                                       int64_t fileSize,
                                       const char *ip, int port) {

    // Allocate memory for the new node
    struct FileInfo *node = malloc(sizeof(struct FileInfo));
    if (node == NULL) {
        perror("malloc");
        return NULL;
    }

    // Zero out the entire struct
    memset(node, 0, sizeof(struct FileInfo));

    // Copy the filename and hash into the node
    strncpy(node->filename, filename, sizeof(node->filename) - 1); // strncpy prevents buffer overflow
    node->filename[sizeof(node->filename) - 1] = '\0';

    strncpy(node->fullFileHash, hash, sizeof(node->fullFileHash) - 1);
    node->fullFileHash[sizeof(node->fullFileHash) - 1] = '\0';

    // Store the file size
    node->fileSize = fileSize;

    // Register the first client using addPeerToFile()
    addPeerToFile(node, ip, port);

    // Return the new node
    return node;
}


/* ================================================================
 * peerAtIndex():
 * Validate and extract one (ip, port) peer from the parallel
 * clientIPs[] / ports[] arrays at index i. On success, writes the
 * extracted values into *outIP and *outPort and returns 1. On
 * failure, logs a warning and returns 0 (caller should skip this peer).
 *
 * A peer is considered valid when:
 *   - clientIPs[i] is a non-empty JSON string
 *   - ports[i]     is a JSON number in the range 1..65535
 * ================================================================ */
static int peerAtIndex(cJSON *ipsArr, cJSON *portsArr, int i,
                       const char *filename,
                       const char **outIP, int *outPort) {
    const char *ip = cJSON_GetStringValue(cJSON_GetArrayItem(ipsArr, i));
    cJSON *portItem = cJSON_GetArrayItem(portsArr, i);

    if (ip == NULL || ip[0] == '\0' || !cJSON_IsNumber(portItem)) {
        printf("Warning: queryResponse file '%s' skipping malformed peer at index %d\n",
               filename, i);
        return 0;
    }

    int port = (int)cJSON_GetNumberValue(portItem);
    if (port < 1 || port > 65535) {
        printf("Warning: queryResponse file '%s' skipping out-of-range port %d at index %d\n",
               filename, port, i);
        return 0;
    }

    *outIP = ip;
    *outPort = port;
    return 1;
}


/* ================================================================
 *                          PUBLIC API
 * ================================================================ */

/* ================================================================
 * registerFile():
 * Extracts fileName, fullFileHash, and fileSize from a parsed cJSON
 * object, finds or creates the FileInfo node, and adds the client as
 * a peer.
 *
 * Parameters:
 *  - head: pointer to pointer to the linked list head
 *  - fileObj: parsed cJSON object containing file metadata
 *  - clientIP: the sender's IP address string (from recvfrom)
 *  - clientPort: the sender's port number (from recvfrom)
 *
 * Returns: 0 on success, -1 on error (missing fields, malloc fail)
 * 
 * ================================================================ */
int registerFile(struct FileInfo **head, cJSON *fileObj,
                 const char *clientIP, int clientPort) {

    /* ----------------------------------------------------------
     * Step 1: Extract "fileName", "fullFileHash", and "fileSize"
     * from the JSON object.
     *
     * cJSON_GetObjectItem() returns the cJSON node for the given
     * key using a case insensitive match (accepts "filename" or 
     * "FileName").
     * 
     * cJSON_GetStringValue() then extracts the string value, 
     * returning NULL if the node isn't a string.
     * ---------------------------------------------------------- */
    cJSON *nameItem = cJSON_GetObjectItem(fileObj, "fileName");
    cJSON *hashItem = cJSON_GetObjectItem(fileObj, "fullFileHash");
    cJSON *sizeItem = cJSON_GetObjectItem(fileObj, "fileSize");

    const char *filename = cJSON_GetStringValue(nameItem);
    const char *hash     = cJSON_GetStringValue(hashItem);

    // Validate, every upload must have fileName, fullFileHash, and fileSize.
    if (filename == NULL || hash == NULL || !cJSON_IsNumber(sizeItem)) {
        printf("Error: JSON missing 'fileName', 'fullFileHash', or 'fileSize' field\n");
        return -1;
    }

    int64_t fileSize = (int64_t)cJSON_GetNumberValue(sizeItem);

    // Step 2: Search for an existing node with the same hash
    struct FileInfo *existing = findFileByHash(*head, hash);

    // File already registered, add client as a new peer.
    if (existing != NULL) {
        printf("  -> File '%s' already in registry, adding peer %s:%d\n",
               filename, clientIP, clientPort);
        addPeerToFile(existing, clientIP, clientPort);
        // Do NOT overwrite existing->fileSize. Same hash implies same bytes.
    }

    // New file, create a node and insert at the head of the linked list.
    else {
        printf("  -> Registering new file '%s' from %s:%d\n", filename,
               clientIP, clientPort);

        struct FileInfo *newNode = createFileInfo(filename, hash,
                                                  fileSize,
                                                  clientIP, clientPort);

        // Check if the node was created successfully
        if (newNode == NULL) {
            printf("Error: Failed to create FileInfo for '%s'\n", filename);
            return -1;
        }

        // Insert at head of linked list
        newNode->next = *head;
        *head = newNode;
    }

    return 0;  // Success
}


/* ================================================================
 * registerFileFromQueryResponse():
 * Extracts fileName, fileSize, fullFileHash, and the parallel
 * clientIPs[] / ports[] arrays. Merges one queryResponse file
 * entry's peers into the aggregated registry, keyed by
 * fullFileHash.
 *
 * Parameters:
 *  - head:    pointer to pointer to the linked list head
 *  - fileObj: parsed cJSON object with queryResponse-shape fields
 *
 * Returns:  1 if aggregated registry changed (new file node created or new
 *             peer added to an existing node),
 *           0 if the entry was valid but nothing changed (all peers already
 *             present, or skipped due to empty/malformed peer list),
 *          -1 on missing or malformed required fields.
 * ================================================================ */
int registerFileFromQueryResponse(struct FileInfo **head, cJSON *fileObj) {
    /* ----------------------------------------------------------
     * Step 1: Extract "fileName", "fullFileHash", and "fileSize"
     * from the JSON object.
     *
     * cJSON_GetObjectItem() returns the cJSON node for the given
     * key using a case insensitive match (accepts "filename" or 
     * "FileName").
     * 
     * cJSON_GetStringValue() then extracts the string value, 
     * returning NULL if the node isn't a string.
     * ---------------------------------------------------------- */
    cJSON *nameItem = cJSON_GetObjectItem(fileObj, "fileName");
    cJSON *hashItem = cJSON_GetObjectItem(fileObj, "fullFileHash");
    cJSON *sizeItem = cJSON_GetObjectItem(fileObj, "fileSize");

    const char *filename = cJSON_GetStringValue(nameItem);
    const char *hash     = cJSON_GetStringValue(hashItem);

    // Validate, queryResponse file must have fileName, fullFileHash, and fileSize fields.
    if (filename == NULL || hash == NULL || !cJSON_IsNumber(sizeItem)) {
        printf("Error: queryResponse file missing 'fileName', 'fullFileHash', or 'fileSize' field\n");
        return -1;
    }

    int64_t fileSize = (int64_t)cJSON_GetNumberValue(sizeItem);

    // Step 2: Extract parallel clientIPs[] / ports[] arrays
    cJSON *ipsArr   = cJSON_GetObjectItem(fileObj, "clientIPs");
    cJSON *portsArr = cJSON_GetObjectItem(fileObj, "ports");

    // Validate, queryResponse file must have clientIPs[] and ports[] arrays.
    if (!cJSON_IsArray(ipsArr) || !cJSON_IsArray(portsArr)) {
        printf("Error: queryResponse file '%s' missing clientIPs[] or ports[]\n",
               filename);
        return -1;
    }

    int ipCount   = cJSON_GetArraySize(ipsArr);
    int portCount = cJSON_GetArraySize(portsArr);
    if (ipCount != portCount) {
        printf("Error: queryResponse file '%s' has mismatched clientIPs/ports "
               "lengths (%d vs %d)\n", filename, ipCount, portCount);
        return -1;
    }

    /* ----------------------------------------------------------
     * Step 3: Find or create the FileInfo node for this hash.
     * 
     * If FileInfo node already exists, merge peers into the
     * existing node.
     * ---------------------------------------------------------- */
    struct FileInfo *node = findFileByHash(*head, hash);

    // New file, create a node and insert at the head of the linked list.
    if (node == NULL) {
        // An entry with no peers can't be downloaded from - skip it.
        if (ipCount == 0) {
            printf("Warning: queryResponse file '%s' has no peers, skipping\n",
                   filename);
            return 0;
        }

        // Extract and validate peer 0. If it's bad, skip the entire entry.
        const char *firstIP;
        int firstPort;
        if (!peerAtIndex(ipsArr, portsArr, 0, filename, &firstIP, &firstPort)) {
            printf("Warning: queryResponse file '%s' has malformed peer at index 0, skipping\n",
                   filename);
            return 0;
        }

        // Create a new FileInfo node for this hash and add the first peer.
        node = createFileInfo(filename, hash, fileSize, firstIP, firstPort);
        if (node == NULL) {
            printf("Error: Failed to create FileInfo for '%s'\n", filename);
            return -1;
        }

        // Insert at head of linked list
        node->next = *head;
        *head = node;

        // Add remaining peers, skipping invalid ones.
        for (int i = 1; i < ipCount; i++) {
            const char *ip;
            int port;
            if (peerAtIndex(ipsArr, portsArr, i, filename, &ip, &port)) {
                addPeerToFile(node, ip, port);
            }
        }
        return 1;  // Created a new node = state changed.
    }

    // Existing node, merge valid peers
    else {
        // Flag whether addPeerToFile accepted any new peers (returned 0)
        int anyAdded = 0;
        for (int i = 0; i < ipCount; i++) {
            const char *ip;
            int port;
            // Extract and validate peer i. If it's bad, skip it.
            if (peerAtIndex(ipsArr, portsArr, i, filename, &ip, &port)) {
                // Try to add the peer to the node. If it's a duplicate, it will return -1.
                if (addPeerToFile(node, ip, port) == 0) {
                    anyAdded = 1;
                }
            }
        }
        return anyAdded;
    }
}


/* ================================================================
 * freeFileRegistry():
 * Walks the linked list and frees every node, then sets *head = NULL.
 * Used on client exit.
 *
 * Parameters:
 *  - head: pointer to pointer to the linked list head
 * ================================================================ */
void freeFileRegistry(struct FileInfo **head) {
    struct FileInfo *current = *head;
    while (current != NULL) {
        struct FileInfo *next = current->next;
        free(current);
        current = next;
    }
    *head = NULL;
}


/* ================================================================
 * printFileList():
 * Prints the full file registry. For each file, prints the filename,
 * full SHA-256 hash, and all registered clients with their IP:port
 * pairs.
 *
 * Parameters:
 *  - head: pointer to the first node in the linked list
 *
 * ================================================================ */
void printFileList(struct FileInfo *head) {
    printf("\n================== FILE REGISTRY ==================\n");

    // Handle empty registry
    if (head == NULL) {
        printf("  (empty - no files registered)\n");
        printf("====================================================\n\n");
        return;
    }

    // Iterate through the linked list and print each file's information
    struct FileInfo *current = head;

    while (current != NULL) {
        printf("File: %s\n", current->filename);
        printf("Hash: %s\n", current->fullFileHash);
        printf("Peers (%d):\n", current->numberOfPeers);

        // Print each registered client's IP:port
        for (int i = 0; i < current->numberOfPeers; i++) {
            printf("  %d. %s:%d\n",
                   i + 1,
                   current->clientIP[i],
                   current->clientPort[i]);
        }

        current = current->next;

        // Blank line between entries (but not after the last one)
        if (current != NULL) {
            printf("\n");
        }
    }

    printf("====================================================\n\n");
}
