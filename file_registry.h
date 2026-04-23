/* ================================================================
 * file_registry.h - File Registry Linked List
 *
 * Author: Elijah Heimsoth
 * Date: 04-09-2026
 *
 * Data structure and functions for tracking file registrations
 * from multiple clients. Each file is identified by its SHA-256
 * hash, and stores a list of up to MAXPEERS clients (IP + port) 
 * that possess it.
 * ================================================================ */

#ifndef FILE_REGISTRY_H
#define FILE_REGISTRY_H

#include <arpa/inet.h>   // for INET_ADDRSTRLEN
#include <stdint.h>      // for int64_t
#include "libs/cJSON.h"  // for cJSON type in registerFile()

#define MAXPEERS 100      // Maximum number of clients per file

/* ================================================================
 * FileInfo struct:
 * Represents one file in the registry linked list.
 *
 * Fields:
 *  - filename: the file's name
 *  - fullFileHash: SHA-256 hash (64 hex chars + null terminator)
 *  - clientIP: array of client IP address strings
 *  - clientPort: array of client port numbers (parallel to clientIP)
 *  - numberOfPeers: how many clients have registered this file
 *  - next: pointer to the next node in the linked list
 * 
 * ================================================================ */
struct FileInfo {
    char    filename[100];
    char    fullFileHash[65];
    int64_t fileSize;
    char    clientIP[MAXPEERS][INET_ADDRSTRLEN];
    int     clientPort[MAXPEERS];
    int     numberOfPeers;
    struct FileInfo *next;
};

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
                 const char *clientIP, int clientPort);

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
 *           0 if the entry was valid but nothing changed,
 *          -1 on missing or malformed required fields.
 * ================================================================ */
int registerFileFromQueryResponse(struct FileInfo **head, cJSON *fileObj);

/* ================================================================
 * freeFileRegistry():
 * Walks the linked list and frees every node, then sets *head = NULL.
 * Used on client exit.
 *
 * Parameters:
 *  - head: pointer to pointer to the linked list head
 * ================================================================ */
void freeFileRegistry(struct FileInfo **head);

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
void printFileList(struct FileInfo *head);

#endif /* FILE_REGISTRY_H */