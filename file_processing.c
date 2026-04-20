/* ================================================================
 * file_processing.c - File Chunking and SHA256 Hashing
 * 
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Reads files in 500KB chunks, computes SHA256 hashes for each
 * chunk and the full file, and stores chunks to disk.
 * ================================================================ */

// C library headers
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

// POSIX/system headers
#include <sys/stat.h>

// OpenSSL headers
#include <openssl/evp.h>

// Project headers
#include "file_processing.h"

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
cJSON *processFile(const char *filePath, const char *fileName,
                   const char *chunksDir) {
    // Open the file in binary read mode
    FILE *fp = fopen(filePath, "rb");
    if (fp == NULL) {
        perror("fopen file");
        printf("Warning: Could not open file %s, skipping\n", filePath);
        return NULL;
    }

    // Get file size using fstat
    // fileno() converts FILE* to file descriptor for fstat()
    struct stat fileStat;
    if (fstat(fileno(fp), &fileStat) == -1) {
        perror("fstat");
        printf("Warning: Could not stat file %s, skipping\n", filePath);
        fclose(fp);
        return NULL;
    }
    int64_t fileSize = (int64_t)fileStat.st_size;

    // Initialize the full-file SHA256 context
    // This context lives for the entire file, accumulating all bytes
    EVP_MD_CTX *fileCtx = EVP_MD_CTX_new();
    if (fileCtx == NULL) {
        printf("Error: EVP_MD_CTX_new() failed\n");
        fclose(fp);
        return NULL;
    }
    if (EVP_DigestInit_ex(fileCtx, EVP_sha256(), NULL) != 1) {
        printf("Error: EVP_DigestInit_ex() failed for file context\n");
        EVP_MD_CTX_free(fileCtx);
        fclose(fp);
        return NULL;
    }

    // Create a cJSON array to hold chunk hash strings
    cJSON *chunkHashesArray = cJSON_CreateArray();
    if (chunkHashesArray == NULL) {
        EVP_MD_CTX_free(fileCtx);
        fclose(fp);
        return NULL;
    }

    // Buffer for reading file data - one chunk at a time
    unsigned char buffer[CHUNK_SIZE];
    unsigned char chunkHash[SHA256_DIGEST_LENGTH];
    char chunkHexStr[SHA256_HEX_LENGTH];
    size_t bytesRead;
    int chunkCount = 0;

    // Main read loop: read 500KB at a time
    while ((bytesRead = fread(buffer, 1, CHUNK_SIZE, fp)) > 0) {

        // Feed bytes to the full-file SHA256 context
        // (accumulates across all chunks for the full file hash)
        if (EVP_DigestUpdate(fileCtx, buffer, bytesRead) != 1) {
            printf("Error: EVP_DigestUpdate() failed for file context\n");
            EVP_MD_CTX_free(fileCtx);
            cJSON_Delete(chunkHashesArray);
            fclose(fp);
            return NULL;
        }

        // Compute the SHA256 hash for this individual chunk
        if (computeSHA256(buffer, bytesRead, chunkHash) != 0) {
            printf("Warning: SHA256 failed for chunk %d of %s, skipping file\n",
                   chunkCount, fileName);
            EVP_MD_CTX_free(fileCtx);
            cJSON_Delete(chunkHashesArray);
            fclose(fp);
            return NULL;
        }

        // Convert the binary hash to a hex string
        hashToHex(chunkHash, chunkHexStr);

        // Write the chunk to CHUNKS/<hex_string>
        char chunkPath[1024];
        snprintf(chunkPath, sizeof(chunkPath), "%s/%s", chunksDir, chunkHexStr);

        FILE *chunkFp = fopen(chunkPath, "wb");
        if (chunkFp == NULL) {
            perror("fopen chunk");
            printf("Error: Could not write chunk file %s\n", chunkPath);
            EVP_MD_CTX_free(fileCtx);
            cJSON_Delete(chunkHashesArray);
            fclose(fp);
            return NULL;
        }

        fwrite(buffer, 1, bytesRead, chunkFp);
        fclose(chunkFp);

        // Add the chunk hash hex string to the JSON array
        cJSON_AddItemToArray(chunkHashesArray, cJSON_CreateString(chunkHexStr));
        chunkCount++;
    }

    // Check for read error (as opposed to normal EOF)
    if (ferror(fp)) {
        perror("fread");
        printf("Warning: Error reading file %s, skipping\n", fileName);
        EVP_MD_CTX_free(fileCtx);
        cJSON_Delete(chunkHashesArray);
        fclose(fp);
        return NULL;
    }

    fclose(fp);

    // Finalize the full-file hash
    unsigned char fileHash[SHA256_DIGEST_LENGTH];
    unsigned int fileHashLength;
    if (EVP_DigestFinal_ex(fileCtx, fileHash, &fileHashLength) != 1) {
        printf("Error: EVP_DigestFinal_ex() failed for file hash\n");
        EVP_MD_CTX_free(fileCtx);
        cJSON_Delete(chunkHashesArray);
        return NULL;
    }
    EVP_MD_CTX_free(fileCtx);

    // Convert the full-file hash to a hex string
    char fileHexStr[SHA256_HEX_LENGTH];
    hashToHex(fileHash, fileHexStr);

    // Build the JSON object for this file
    cJSON *fileObj = cJSON_CreateObject();
    if (fileObj == NULL) {
        cJSON_Delete(chunkHashesArray);
        return NULL;
    }

    cJSON_AddStringToObject(fileObj, "requestType", "upload");
    cJSON_AddStringToObject(fileObj, "fileName", fileName);
    cJSON_AddNumberToObject(fileObj, "fileSize", fileSize);
    cJSON_AddNumberToObject(fileObj, "numberOfChunks", chunkCount);
    cJSON_AddItemToObject(fileObj, "chunk_hashes", chunkHashesArray);
    cJSON_AddStringToObject(fileObj, "fullFileHash", fileHexStr);

    return fileObj;
}

/* ================================================================
 * hashToHex():
 * Converts a binary SHA256 hash (32 bytes) into a lowercase
 * hexadecimal string (64 characters + null terminator).
 *
 * Parameters:
 *   hash    - 32-byte binary hash from EVP_DigestFinal_ex()
 *   hexStr  - output buffer, must be at least 65 bytes
 * ================================================================ */
void hashToHex(const unsigned char *hash, char *hexStr) {
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) {
        sprintf(hexStr + (i * 2), "%02x", hash[i]);
    }
    hexStr[SHA256_HEX_LENGTH - 1] = '\0';
}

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
int computeSHA256(const unsigned char *buffer, size_t bufferSize, unsigned char *hash) {
    unsigned int hashLength;

    // Create a new digest context
    EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
    if (mdctx == NULL) {
        printf("Error: EVP_MD_CTX_new() failed\n");
        return -1;
    }

    // Initialize the digest context with SHA256
    // EVP_sha256() returns a pointer to the SHA256 algorithm.
    // NULL for the engine parameter means use the default engine.
    if (EVP_DigestInit_ex(mdctx, EVP_sha256(), NULL) != 1) {
        printf("Error: EVP_DigestInit_ex() failed\n");
        EVP_MD_CTX_free(mdctx);
        return -1;
    }

    // Feed the data into the hash computation
    // Feed the entire buffer at once.
    if (EVP_DigestUpdate(mdctx, buffer, bufferSize) != 1) {
        printf("Error: EVP_DigestUpdate() failed\n");
        EVP_MD_CTX_free(mdctx);
        return -1;
    }

    // Compute the final hash value
    // hash receives the 32 byte digest, hashLength receives the length of the digest.
    if (EVP_DigestFinal_ex(mdctx, hash, &hashLength) != 1) {
        printf("Error: EVP_DigestFinal_ex() failed\n");
        EVP_MD_CTX_free(mdctx);
        return -1;
    }

    // Clean up/Free the digest context
    EVP_MD_CTX_free(mdctx);
    return 0;
}
