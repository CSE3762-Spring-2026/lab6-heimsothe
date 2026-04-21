# ================================================================
# Makefile - Lab 6: Distributed File Information Retrieval System
# Author: Elijah Heimsoth
# Date: 04-20-2026
# ================================================================

CC = gcc
CFLAGS = -Wall -g

C_SRCS = client.c libs/cJSON.c file_processing.c utils/utils.c file_registry.c
C_HDRS = libs/cJSON.h file_processing.h utils/utils.h file_registry.h

S_SRCS = server.c libs/cJSON.c utils/utils.c file_registry.c
S_HDRS = libs/cJSON.h utils/utils.h file_registry.h

LIBS = -lssl -lcrypto

all: client server

# Client: file processing + cJSON + utils + OpenSSL
client: $(C_SRCS) $(C_HDRS)
	$(CC) $(CFLAGS) -o client $(C_SRCS) $(LIBS)

# Server: cJSON + utils (no OpenSSL, no file_processing)
server: $(S_SRCS) $(S_HDRS)
	$(CC) $(CFLAGS) -o server $(S_SRCS)

# client_send_array: $(C_ARRAY_SRCS) $(C_HDRS)
# 	$(CC) $(CFLAGS) -o client_send_array $(C_ARRAY_SRCS) $(LIBS)

clean:
	rm -rf client server client.dSYM/ server.dSYM/
# clean:
# 	rm -rf client server client_send_array client.dSYM/ server.dSYM/ client_send_array.dSYM/
