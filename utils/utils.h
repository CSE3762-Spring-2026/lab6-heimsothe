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

#ifndef UTILS_H
#define UTILS_H

#include <netinet/in.h>

/* ================================================================
 * ProgramMode enum:
 * Specifies the program mode for shared functions.
 * ================================================================ */
typedef enum {
    MODE_CLIENT,
    MODE_SERVER
} ProgramMode;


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
                       int *port, char **dirPath, ProgramMode mode);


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
void setupSocket(int *sd, int port, struct sockaddr_in *address, ProgramMode mode);


#endif /* UTILS_H */
