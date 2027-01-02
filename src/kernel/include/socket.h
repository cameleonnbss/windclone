/* WindClone — sockets BSD au-dessus de la pile TCP/IP (net/).
 *
 * socket(AF_INET, SOCK_DGRAM) s'appuie sur net_udp_* (datagrammes IPv4/UDP),
 * socket(AF_INET, SOCK_STREAM) sur tcp_* (flux TCP multi-connexions). Chaque
 * socket TCP garde son propre handle de connexion : plusieurs sockets client
 * et plusieurs sockets en ecoute (bind + listen + accept) coexistent dans la
 * meme table, chaque accept rend une nouvelle socket independante.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SOCKET_H
#define WINDCLONE_SOCKET_H

#include <stdint.h>

#ifndef WC_AF_UNIX
#define WC_AF_UNIX     1
#endif
#ifndef WC_AF_INET
#define WC_AF_INET     2
#endif
#define WC_SOCK_STREAM 1
#define WC_SOCK_DGRAM  2
#define WC_SOCK_MAX    24

struct wc_sockaddr {
    uint16_t family;
    uint16_t port;      /* hote */
    uint32_t addr;      /* IPv4 en ordre reseau (10.0.2.2 = 0x0a000202) */
};

void sockets_init(void);
int  wc_socket(int domain, int type, int protocol);
int  wc_bind(int fd, uint16_t port);
int  wc_bind_path(int fd, const char *path);
int  wc_listen(int fd, int backlog);
int  wc_accept(int fd, struct wc_sockaddr *peer);
int  wc_connect(int fd, uint32_t ip, uint16_t port);
int  wc_connect_path(int fd, const char *path);
int  wc_send(int fd, const void *data, int len);
int  wc_recv(int fd, void *buf, int cap);
/* Disponibilite sans consommation pour les attentes bloquees BLOCK_NET. */
int  wc_recv_ready(int fd);
int  wc_send_ready(int fd);
int  wc_accept_ready(int fd);
int  wc_sendto(int fd, const void *data, int len, uint32_t ip, uint16_t port);
int  wc_sendto_path(int fd, const char *path, const void *data, int len);
int  wc_socketpair(int domain, int type, int protocol, int fds[2]);
int  wc_recvfrom(int fd, void *buf, int cap, uint32_t *ip, uint16_t *port);
int  wc_close(int fd);
int  wc_socket_ref(int fd);
int  wc_socket_unref(int fd);
struct wc_sock_info;
int  sockets_snapshot(struct wc_sock_info *out, int max);
int  wc_getsockname(int fd, struct wc_sockaddr *out);
/* 1 etabli / UDP, 0 poignee de main en cours, -1 echec ou socket inconnu. */
int  wc_tcp_connected(int fd);
int  wc_is_stream(int fd);
int  wc_is_unix(int fd);
int  sockets_count(void);
/* Ferme tous les sockets d'un pid (UDP compris) : appele a la mort d'un
 * processus pour ne pas laisser la table WC_SOCK_MAX pleine pour toujours.
 * Retourne le nombre de sockets liberes. */
int  sockets_release_pid(int pid);
int  wc_socket_alive(int fd);
void sockets_list(void);
void sockets_selftest(void);

/* Auto-test reseau reel (invoke par le builtin shell `tcpmulti`) : deux
 * sockets clientes et deux sockets en ecoute simultanees, telechargements
 * HTTP concurrents sur deux ports, accept/echo des connexions entrantes,
 * fermeture ordonnee et table vide a la fin. Retourne 0 si tout passe. */
int  sockets_multi_selftest(void);

#endif
