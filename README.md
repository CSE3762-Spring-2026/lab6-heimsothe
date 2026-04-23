# Lab 6 - Distributed File Query with Multicast Request / Unicast Response

- **Author:** Elijah Heimsoth
- **Course:** Network Programming 3762
- **Date:** 04-22-2026

## Overview

This lab extends the Lab 5 client–server registry with a **distributed query path**. Every JSON datagram now carries a `requestType` field that multiplexes three flows over a single UDP socket:

- `upload` (client → server, multicast)
- `**query`** (client → server, multicast)
- `**queryResponse**` (server → client, **unicast**)

The client is no longer a oneshot uploader. After registering its own files it enters an **event loop** built on `select()` that watches both stdin and the UDP socket simultaneously. A looped menu offers "View Available Files" (which sends a fresh `query` and renders the aggregated results as a numbered table) and "Exit". Multiple `queryResponse` datagrams, one from each server that heard the multicast `query`, are merged into a single client-side registry keyed by `fullFileHash`, so the table stays consistent no matter how many servers reply.

## Building

### Linux

```bash
make            # Build both client and server
make client     # Build only the client
make server     # Build only the server
make clean      # Remove compiled binaries
```

### macOS (Homebrew OpenSSL)

```bash
make -f makefile-mac            # Build both client and server
make client -f makefile-mac     # Build only the client
make server -f makefile-mac     # Build only the server
make clean -f makefile-mac      # Remove compiled binaries
```

## Running

### 1. Start the server(s)

```bash
./server <multicast_ip> <port>
```

Example:

```bash
./server 239.0.0.1 5000
```

- `multicast_ip` must be in the multicast range: 224.0.0.0-239.255.255.255
- `port` must be between 0 and 65535

The server joins the specified multicast group and runs continuously until interrupted with Ctrl+C. Multiple servers can join the same group simultaneously. Each maintains its own registry and answers every `query` it hears.

### 2. Start the client(s)

```bash
./client <multicast_ip> <port> <directory_path>
```

Example:

```bash
./client 239.0.0.1 5000 ./input/AllFiles
```

- `multicast_ip` must be in the multicast range: 224.0.0.0-239.255.255.255
- `port` must be between 0 and 65535
- `directory_path` must be an existing directory containing files to process

The client processes every regular file under `directory_path` (creating a `CHUNKS/` subdirectory for chunk storage), sends one `upload` datagram per file to the multicast group, and then enters the interactive menu loop. Each press of "1" re-queries the servers. Results are merged into the client's aggregated view.

## JSON Structure

Lab 6 defines three message shapes. The `requestType` field always lives **inside each file object** when the payload is an array of objects.

### `upload` (client → server, multicast)

```json
{
    "requestType":    "upload",
    "filename":       "BangkokTemple.jpeg",
    "fileSize":       3973590,
    "numberOfChunks": 8,
    "chunk_hashes":   ["2fbf...", "d4a...", "..."],
    "fullFileHash":   "f8a39..."
}
```

### `query` (client → server, multicast)

```json
{ "requestType": "query" }
```

### `queryResponse` (server → client, unicast)

```json
{
    "requestType": "queryResponse",
    "files": [
        {
            "filename":     "example.txt",
            "fileSize":     1024,
            "fullFileHash": "abc123...",
            "clientIPs":    ["10.65.100.16", "10.65.100.17"],
            "ports":        [59469, 51822]
        }
    ]
}
```

## Example Output

### Client

```
========================SETUP========================
Socket created, destination set to 239.0.0.1:5000
Directory: ./input/AllFiles
CHUNKS directory: ./input/AllFiles/CHUNKS
=====================================================

Processing: Agora.jpeg (2585827 bytes)
Sent to 239.0.0.1:5000:
=====================================================
{
    "requestType":  "upload",
    "filename":     "Agora.jpeg",
    "fileSize":     2585827,
    "numberOfChunks": 6,
    "chunk_hashes": ["a1b2c3d4...", "e5f6a7b8...", ...],
    "fullFileHash": "e5f6a7b8c9d0..."
}
=====================================================
...
All files processed and sent. Entering menu.

Files Available Across Servers:
------------------------------------------------------------------------
Choice | File Name                  |     Size | Full Hash
------------------------------------------------------------------------
1      | Agora.jpeg                 |  2585827 | e5f6a7b8c9d0e1f2...
------------------------------------------------------------------------

Select an option:
1. View Available Files
2. Exit
>
```

### Server

```
========================SETUP========================
Socket created, joined multicast group 239.0.0.1 on port 5000...
=====================================================
Listening for incoming JSON data...

Received from 192.168.1.100:58762
=====================================================
{ "requestType": "upload", "filename": "Agora.jpeg", ... }
  -> Registering new file 'Agora.jpeg' from 192.168.1.100:58762

Received from 192.168.1.100:58762
=====================================================
{ "requestType": "query" }
  -> Query from 192.168.1.100:58762, sent queryResponse (391 bytes)

================== FILE REGISTRY ==================
File: Agora.jpeg
Hash: e5f6a7b8c9d0e1f2a3b4c5d6e7f8a9b0c1d2e3f4a5b6c7d8e9f0a1b2c3d4e5f6
Peers (1):
  1. 192.168.1.100:58762
====================================================
```

## FileInfo Data Structure

```c
#define MAXPEERS 100

struct FileInfo {
    char    filename[100];
    char    fullFileHash[65];                       // 64 hex chars + null
    int64_t fileSize;                               // added for Lab 6 queryResponse
    char    clientIP[MAXPEERS][INET_ADDRSTRLEN];    // parallel with clientPort
    int     clientPort[MAXPEERS];
    int     numberOfPeers;
    struct FileInfo *next;
};
```

- `fullFileHash` is the unique identifier - the key used by both `registerFile` and `registerFileFromQueryResponse` to detect duplicates.
- `fileSize` is a signed 64-bit integer (`int64_t` from `<stdint.h>`) 
- `clientIP[]` / `clientPort[]` are parallel arrays encoding peer tuples
- New nodes are inserted at the **head** of the list for O(1) insertion.

## Files


| File                                      | Description                                                                                                                                |
| ----------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------ |
| `client.c`                                | UDP multicast client: uploads file metadata, runs the interactive menu loop, aggregates `queryResponse` datagrams                          |
| `server.c`                                | UDP multicast server: receives uploads, dispatches on `requestType`, answers queries with a unicast `queryResponse`                        |
| `file_registry.c` / `file_registry.h`     | `FileInfo` linked list: public API (`registerFile`, `registerFileFromQueryResponse`, `freeFileRegistry`, `printFileList`) + static helpers |
| `file_processing.c` / `file_processing.h` | File chunking (500 KB) and SHA-256 hashing via OpenSSL EVP; emits the `upload` cJSON object                                                |
| `libs/cJSON.c` / `libs/cJSON.h`           | cJSON library for JSON serialization / deserialization                                                                                     |
| `utils/utils.c` / `utils/utils.h`         | Shared argument validation and socket setup                                                                                                |
| `makefile`                                | Build configuration for Linux                                                                                                              |
| `makefile-mac`                            | Build configuration for macOS (Homebrew OpenSSL paths)                                                                                     |
| `input/AllFiles/`                         | Test data directory containing all 12 sample image files                                                                                   |
| `input/OneFile/`                          | Test data directory containing a single file (Agora.jpeg)                                                                                  |
| `input/TwoFiles/`                         | Test data directory containing two files (Agora.jpeg, AngkorWat.jpeg)                                                                      |


## Due Date

[Review Assignment Due Date](https://classroom.github.com/a/nO23n19T)