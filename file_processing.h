/* ================================================================
 * file_processing.h - File Chunking and SHA256 Hashing
 * 
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 * 
 * Functions for reading files in chunks, computing SHA256 hashes,
 * and storing chunks to disk. Used by the client to prepare files
 * for multicast distribution.
 * ================================================================ */

#ifndef FILE_PROCESSING_H
#define FILE_PROCESSING_H

#include <stddef.h>
#include "libs/cJSON.h"

// Constants
#define SHA256_DIGEST_LENGTH 32       // 32 bytes in a SHA256 hash
#define SHA256_HEX_LENGTH    65       // 64 hex chars + null terminator
#define CHUNK_SIZE           (500 * 1024) // 500 KB chunks for file processing

/* ================================================================
 * processFile():
 * Reads a file in 500KB chunks, computes SHA256 hashes, and writes
 * each chunk to the CHUNKS directory.
 *
 * Two SHA256 contexts run simultaneously:
 *   - Full-file context: accumulates every byte across all chunks
 *   - Chunk context: fresh for each 500KB chunk
 *
 * This means the file is only read once.
 *
 * Parameters:
 *   filePath  - full path to the file to process
 *   fileName  - just the filename (for JSON output)
 *   chunksDir - path to the CHUNKS/ directory
 *
 * Returns: cJSON object with file metadata, or NULL on error
 * ================================================================ */
cJSON *processFile(const char *filePath, const char *fileName, const char *chunksDir);

/* ================================================================
 * hashToHex():
 * Converts a binary SHA256 hash (32 bytes) into a lowercase
 * hexadecimal string (64 characters + null terminator).
 *
 * Parameters:
 *   hash    - 32-byte binary hash from EVP_DigestFinal_ex()
 *   hexStr  - output buffer, must be at least 65 bytes
 * ================================================================ */
void hashToHex(const unsigned char *hash, char *hexStr);

/* ================================================================
 * computeSHA256():
 * Computes the SHA256 hash of a buffer using the OpenSSL EVP API.
 *
 * This wraps the three-step EVP digest process:
 *   1. EVP_DigestInit_ex()  - initialize context for SHA-256
 *   2. EVP_DigestUpdate()   - feed data into the hash
 *   3. EVP_DigestFinal_ex() - finalize and retrieve the hash
 *
 * Parameters:
 *   buffer     - data to hash
 *   bufferSize - number of bytes in buffer
 *   hash       - output buffer for 32-byte binary hash
 *
 * Returns: 0 on success, -1 on error
 * ================================================================ */
int computeSHA256(const unsigned char *buffer, size_t bufferSize, unsigned char *hash);

#endif /* FILE_PROCESSING_H */
