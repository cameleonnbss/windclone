/* WindClone — sockets BSD au-dessus de la pile TCP/IP (net/).
 *
 * socket(AF_INET, SOCK_DGRAM) s'appuie sur net_udp_* (datagrammes IPv4/UDP),
 * socket(AF_INET, SOCK_STREAM) sur tcp_* (flux TCP). Les descripteurs de
 * socket sont distincts des fichiers : table fixe, proprietaire = pid courant.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SOCKET_H
#define WINDCLONE_SOCKET_H

#include <stdint.h>

#define WC_AF_INET     2
#define WC_SOCK_STREAM 1
#define WC_SOCK_DGRAM  2
#define WC_SOCK_MAX    8

struct wc_sockaddr {
    uint16_t family;
    uint16_t port;      /* hote */
    uint32_t addr;      /* IPv4 en ordre reseau (10.0.2.2 = 0x0a000202) */
};

void sockets_init(void);
int  wc_socket(int domain, int type, int protocol);
int  wc_bind(int fd, uint16_t port);
int  wc_connect(int fd, uint32_t ip, uint16_t port);
int  wc_send(int fd, const void *data, int len);
int  wc_recv(int fd, void *buf, int cap);
int  wc_sendto(int fd, const void *data, int len, uint32_t ip, uint16_t port);
int  wc_recvfrom(int fd, void *buf, int cap, uint32_t *ip, uint16_t *port);
int  wc_close(int fd);
int  wc_getsockname(int fd, struct wc_sockaddr *out);
int  sockets_count(void);
void sockets_list(void);
void sockets_selftest(void);

#endif
