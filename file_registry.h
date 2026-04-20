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
struct FileInfo *findFileByHash(struct FileInfo *head, const char *hash);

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
int isClientRegistered(struct FileInfo *node, const char *ip, int port);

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
int addPeerToFile(struct FileInfo *node, const char *ip, int port);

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
struct FileInfo *createFileInfo(const char *filename, const char *hash,
                                int64_t fileSize,
                                const char *ip, int port);

/* ================================================================
 * registerFile():
 * Extracts fileName and fullFileHash from a parsed cJSON object, 
 * finds or creates the FileInfo node, and adds  the client as a peer.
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
 * printFileList():
 * Prints the full file registry. For each file, prints the filename, 
 * full SHA-256 hash, and all registered clients with their IP:port 
 * pairs.
 *
 * Parameters:
 *  - head: pointer to the first node in the linked list
 *
 * Returns: number of terminal lines printed (used by the server
 *          to erase and replace only the registry section)
 *
 * ================================================================ */
int printFileList(struct FileInfo *head);

#endif /* FILE_REGISTRY_H */