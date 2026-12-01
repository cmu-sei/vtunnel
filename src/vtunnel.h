/*
 * vtunnel
 *
 * Copyright 2018 Carnegie Mellon University. All Rights Reserved.
 *
 * NO WARRANTY. THIS CARNEGIE MELLON UNIVERSITY AND SOFTWARE ENGINEERING INSTITUTE MATERIAL IS FURNISHED ON AN "AS-IS" BASIS. CARNEGIE MELLON UNIVERSITY MAKES NO WARRANTIES OF ANY KIND, EITHER EXPRESSED OR IMPLIED, AS TO ANY MATTER INCLUDING, BUT NOT LIMITED TO, WARRANTY OF FITNESS FOR PURPOSE OR MERCHANTABILITY, EXCLUSIVITY, OR RESULTS OBTAINED FROM USE OF THE MATERIAL. CARNEGIE MELLON UNIVERSITY DOES NOT MAKE ANY WARRANTY OF ANY KIND WITH RESPECT TO FREEDOM FROM PATENT, TRADEMARK, OR COPYRIGHT INFRINGEMENT.
 *
 * Released under a BSD (SEI)-style license, please see license.txt or contact permission@sei.cmu.edu for full terms.
 *
 * [DISTRIBUTION STATEMENT A] This material has been approved for public release and unlimited distribution.  Please see Copyright notice for non-US Government use and distribution.
 *
 * Carnegie Mellon® and CERT® are registered in the U.S. Patent and Trademark Office by Carnegie Mellon University.
 *
 * This Software includes and/or makes use of the following Third-Party Software subject to its own license:
 * 1. open-vm-tools (https://github.com/vmware/open-vm-tools/blob/9369f1d77fdd90f50b60b44f1ba8c8da00ef55ca/open-vm-tools/LICENSE) Copyright 2018 VMware, Inc..
 * 
 * DM18-1221
 */

#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>
#include <stdio.h>
#include <getopt.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>
#include <sys/time.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>

#ifdef _WIN32
  #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0501  /* Windows XP. */
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include "vmci_sockets.h"
  #include "windows_error.h"
  SERVICE_STATUS          g_ServiceStatus = {0};
  SERVICE_STATUS_HANDLE   g_StatusHandle = NULL;
  HANDLE                  g_ServiceStopEvent = INVALID_HANDLE_VALUE;
  HANDLE hThread;
  #define SERVICE_NAME  "vtunnel"
  #define sock_error windows_error
#else
  #include <sys/ioctl.h>
  #include <sys/signal.h>
  #include <sys/select.h>
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <sys/types.h>
  #include <sys/wait.h>
  /* vmci_sockets removed in favor of more generic vm_scockets */
  //#include "vmci_sockets.h"
  #include <linux/vm_sockets.h>
  #define IOCTL_VMCI_SOCKETS_GET_AF_VALUE    0x7b8
  #include <sys/utsname.h>
  /** ESXi 5.5 and 6.0 do not have 2.24 so we need to link older one */
  #if defined(VTUNNEL_ESX) && defined(__x86_64__)
  __asm__(".symver memcpy,memcpy@GLIBC_2.2.5");
  #endif
  #define sock_error perror
#endif

/** Buffer size for VMX config file */
/* vmci_sockets.h (Windows) does not define the well known host CID */
#ifndef VMADDR_CID_HOST
#define VMADDR_CID_HOST 2
#endif

#define LINE_BUF        1024

/** longest authentication string, with its terminating NUL */
#define AUTH_MAX        128
/** bytes of random challenge sent by the server */
#define NONCE_LEN       32
/** hex characters of an HMAC-SHA256 answer */
#define AUTH_MAC_HEX    64

void print_help(int);
unsigned int parse_vmx(char *, char *);
unsigned int get_dst_cid(char *);
int close_socket(int);
void *process_tunnel_win(void *);
void process_tunnel(int, int);
void *client_handler(void *);
unsigned int ip2ui(char *);
char *ui2ip(unsigned int);
unsigned int createBitmask(const char *);
int check_address(char *);
int compare_address(char *);
int udp_frame_push(unsigned char *, const unsigned char *, int);
int udp_frame_pop(unsigned char *, int *, unsigned char *, int *);
void udp_server_relay(int, int);
int auth_file_mode_ok(unsigned int);
int qm_line_matches(const char *, const char *, unsigned int *);
unsigned int qm_args_guest_cid(const char *);
unsigned int qm_guest_cid(unsigned int);
struct sha256_ctx;
void sha256_init(struct sha256_ctx *);
void sha256_update(struct sha256_ctx *, const void *, size_t);
void sha256_final(struct sha256_ctx *, unsigned char *);
void hmac_sha256(const unsigned char *, size_t, const unsigned char *, size_t, unsigned char *);
void hex_encode(const unsigned char *, size_t, char *);
int hex_decode(const char *, unsigned char *, size_t);
void auth_mac_hex(const char *, const unsigned char *, const char *, int, const char *, char *);
int parse_challenge(const char *, unsigned char *);
int fill_random(unsigned char *, size_t);
int recv_line(int, char *, int, int);
int pick_vsock_af(int, int);
int ct_equal(const char *, const char *, size_t);
int parse_cid_list(char *);
int cid_allowed(unsigned int);
int parse_request(char *, char *, size_t, char *, size_t, int *, char *, size_t);
int parse_request(char *, char *, size_t, char *, size_t, int *, char *, size_t);
void *server_handler(void *);
void *run_as_server(void *);
void *run_as_client(void *);
void kill_handler(void);

