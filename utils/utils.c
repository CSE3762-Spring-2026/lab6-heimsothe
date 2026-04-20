/* ================================================================
 * utils.h - Shared Utility Functions
 * 
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Common functions used by both client and server programs.
 * 
 * Functions:
 *   validateArguments() - CLI argument validation
 *   setupSocket()       - UDP socket creation and configuration
 * ================================================================ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include "utils.h"


/* ================================================================
 * validateArguments():
 * Validates command-line arguments for multicast client/server programs.
 * 
 * MODE_SERVER expects: ./server <multicast_ip> <port>
 * MODE_CLIENT expects: ./client <multicast_ip> <port> <dir>
 *
 * Checks:
 *  1. Argument count (program name, IP, port, directory path (CLIENT Only))
 *  2. IPv4 address format using inet_pton()
 *  3. Multicast range check (first octet must be 224-239)
 *  4. Port is numeric (all digits) and in valid range (0-65535)
 *  5. Directory path exists and is a directory (CLIENT only)
 *
 * On any validation failure, prints a descriptive error and exits.
 * On success, the parsed IP is stored in *addr, port in *port,
 * and the directory path in *dirPath (NULL for MODE_SERVER).
 * ================================================================ */
void validateArguments(int argc, char *argv[], struct in_addr *addr,
                       int *port, char **dirPath, ProgramMode mode) {

    // Step 1: Argument count check
    int requiredArgc = (mode == MODE_SERVER) ? 3 : 4;
    if (argc < requiredArgc) {
        // Server mode
        if (mode == MODE_SERVER) {
            printf("Error: Usage is %s <multicast_ip> <portnumber>\n",
                    argv[0]);
            printf("Example: %s 239.0.0.1 5000\n", argv[0]);
        }
        // Client mode
        else {
            printf("Error: Usage is %s <multicast_ip> <portnumber> <directory_path>\n",
                    argv[0]);
            printf("Example: %s 239.0.0.1 5000 /path/to/directory\n", argv[0]);
        }
        exit(1);
    }

    // Step 2: Validate IPv4 address format and store in struct
    if (inet_pton(AF_INET, argv[1], addr) != 1) {
        printf("Error: Invalid IP address format: %s\n", argv[1]);
        exit(1);
    }

    // Step 3: Verify the address falls within the multicast range
    unsigned char firstOctet = ((unsigned char *)&addr->s_addr)[0];
    if (firstOctet < 224 || firstOctet > 239) {
        printf("Error: Not a multicast address: %s\n", argv[1]);
        printf("Multicast range: 224.0.0.0 - 239.255.255.255\n");
        exit(1);
    }

    // Step 4a: Validate port number format (must be all digits)
    for (size_t i = 0; i < strlen(argv[2]); i++) {
        if (!isdigit(argv[2][i])) {
            printf("Error: The port number isn't a number\n");
            exit(1);
        }
    }

    // Step 4b: Convert port string to int, store, and validate range (0-65535)
    *port = strtol(argv[2], NULL, 10);
    if (*port < 0 || *port > 65535) {
        printf("Error: Invalid port number\n");
        printf("Valid Port Range: 0-65535\n");
        exit(1);
    }

    // Step 5: Validate directory path (if CLIENT)
    if (mode == MODE_CLIENT) {
        struct stat dirStat;
        if (stat(argv[3], &dirStat) == -1) {
            perror("stat");
            printf("Error: Cannot access directory: %s\n", argv[3]);
            exit(1);
        }
        if (!S_ISDIR(dirStat.st_mode)) {
            printf("Error: Not a directory: %s\n", argv[3]);
            exit(1);
        }
        *dirPath = argv[3];
    }
    // Server mode: no directory argument expected
    else {
        *dirPath = NULL;
    }
}


/* ================================================================
 * setupSocket():
 * Create and configure a UDP socket
 *
 * Behavior depends on mode:
 *  MODE_CLIENT: Creates socket, sets sin_family and sin_port.
 *               Does NOT set sin_addr (caller sets via inet_pton).
 *               Does NOT bind (OS assigns ephemeral port on sendto).
 *
 *  MODE_SERVER: Creates socket, sets SO_REUSEADDR and SO_REUSEPORT,
 *               sets sin_family, sin_port, sin_addr to INADDR_ANY,
 *               then binds to the address.
 * ================================================================ */
void setupSocket(int *sd, int port, struct sockaddr_in *address, ProgramMode mode) {
    // Create UDP socket
    *sd = socket(AF_INET, SOCK_DGRAM, 0);
    if (*sd == -1) {
        perror("socket");
        exit(1);
    }

    // Set address family and port
    address->sin_family = AF_INET;
    address->sin_port = htons(port);

    // Server-only: set socket options, set INADDR_ANY, and bind
    if (mode == MODE_SERVER) {
        int reuse = 1;
        setsockopt(*sd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        setsockopt(*sd, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));

        address->sin_addr.s_addr = INADDR_ANY;

        if (bind(*sd, (struct sockaddr *)address, sizeof(*address)) == -1) {
            perror("bind");
            exit(1);
        }
    }
    // Client mode: sin_addr already set during argument validation
}


