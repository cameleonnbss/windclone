/* WindClone — couche sockets (voir include/socket.h).
 *
 * Table fixe de WC_SOCK_MAX sockets. Un socket UDP pointe sur un slot
 * net_udp ; un socket TCP pointe sur un handle de la table multi-connexions
 * de tcp.c (tcp_id). bind + listen transforment un socket TCP en socket
 * d'ecoute ; accept rend une nouvelle socket qui porte la connexion enfant.
 *
 * SPDX-License-Identifier: MIT
 */
#include "socket.h"
#include "net.h"
#include "tcp.h"
#include "proc.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "io.h"

struct wc_socket {
    int used;
    int type;
    int pid;
    uint16_t port;
    int udp_sock;
    int tcp_id;
    uint32_t peer_ip;
    uint16_t peer_port;
};

static struct wc_socket socks[WC_SOCK_MAX];

static int sock_pid(void)
{
    int pid = proc_current_pid();
    return pid > 0 ? pid : 0;
}

void sockets_init(void)
{
    memset(socks, 0, sizeof socks);
}

int sockets_count(void)
{
    int n = 0;
    for (int i = 0; i < WC_SOCK_MAX; i++)
        if (socks[i].used)
            n++;
    return n;
}

static int stream_port_bound(uint16_t port)
{
    for (int i = 0; i < WC_SOCK_MAX; i++)
        if (socks[i].used && socks[i].type == WC_SOCK_STREAM &&
            socks[i].port == port)
            return 1;
    return 0;
}

int wc_socket(int domain, int type, int protocol)
{
    (void)protocol;
    if (domain != WC_AF_INET)
        return -22;                 /* EINVAL */
    if (type != WC_SOCK_DGRAM && type != WC_SOCK_STREAM)
        return -22;
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        if (socks[i].used)
            continue;
        memset(&socks[i], 0, sizeof socks[i]);
        socks[i].used = 1;
        socks[i].type = type;
        socks[i].pid = sock_pid();
        socks[i].udp_sock = -1;
        socks[i].tcp_id = -1;
        return i;
    }
    return -24;                     /* EMFILE */
}

static struct wc_socket *sock_of(int fd)
{
    if (fd < 0 || fd >= WC_SOCK_MAX || !socks[fd].used)
        return NULL;
    return &socks[fd];
}

int wc_bind(int fd, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type == WC_SOCK_DGRAM) {
        if (s->udp_sock >= 0)
            return -22;
        int u = net_udp_open(port, s->pid);
        if (u < 0)
            return -98;             /* EADDRINUSE */
        s->udp_sock = u;
        s->port = port;
        return 0;
    }
    /* TCP : le port est reserve ici, la socket d'ecoute nait au listen(). */
    if (s->tcp_id >= 0)
        return -22;
    if (port == 0)
        return -22;
    if (stream_port_bound(port))
        return -98;
    s->port = port;
    return 0;
}

int wc_listen(int fd, int backlog)
{
    struct wc_socket *s = sock_of(fd);
    (void)backlog;
    if (s == NULL)
        return -9;
    if (s->type != WC_SOCK_STREAM)
        return -95;                 /* EOPNOTSUPP */
    if (s->tcp_id >= 0)
        return 0;                   /* deja en ecoute */
    if (s->port == 0)
        return -22;
    if (!net_lease_valid())
        return -101;                /* ENETUNREACH */
    int h = tcp_listen_open(net_lease_ip(), s->port);
    if (h < 0)
        return h;
    s->tcp_id = h;
    return 0;
}

int wc_accept(int fd, struct wc_sockaddr *out)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type != WC_SOCK_STREAM || s->tcp_id < 0)
        return -95;
    uint8_t pip[4];
    uint16_t pport = 0;
    int child = tcp_listen_accept(s->tcp_id, pip, &pport);
    if (child < 0)
        return child;               /* -11 EAGAIN, -22, -9 */
    int nfd = -1;
    for (int i = 0; i < WC_SOCK_MAX; i++)
        if (!socks[i].used) { nfd = i; break; }
    if (nfd < 0) {
        tcp_close_conn(child);
        tcp_release(child);
        return -24;
    }
    struct wc_socket *n = &socks[nfd];
    memset(n, 0, sizeof *n);
    n->used = 1;
    n->type = WC_SOCK_STREAM;
    n->pid = s->pid;
    n->udp_sock = -1;
    n->tcp_id = child;
    n->port = s->port;
    n->peer_ip = ((uint32_t)pip[0] << 24) | ((uint32_t)pip[1] << 16) |
                 ((uint32_t)pip[2] << 8) | pip[3];
    n->peer_port = pport;
    if (out) {
        out->family = WC_AF_INET;
        out->port = pport;
        out->addr = n->peer_ip;
    }
    return nfd;
}

int wc_connect(int fd, uint32_t ip, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    s->peer_ip = ip;
    s->peer_port = port;
    if (s->type == WC_SOCK_DGRAM)
        return 0;
    if (s->tcp_id >= 0)
        return -22;
    if (!net_lease_valid())
        return -101;                /* ENETUNREACH */
    uint8_t src[4], dst[4], mac[6];
    const uint8_t *l = net_lease_ip();
    for (int i = 0; i < 4; i++) {
        src[i] = l[i];
        dst[i] = (uint8_t)((ip >> (24 - 8 * i)) & 0xFF);
    }
    net_gateway_mac(mac);
    int h = tcp_open(src, dst, mac, port);
    if (h < 0)
        return -24;                 /* EMFILE : table TCP pleine */
    s->tcp_id = h;
    return 0;
}

int wc_sendto(int fd, const void *data, int len, uint32_t ip, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || data == NULL || len < 0)
        return -9;
    s->peer_ip = ip;
    s->peer_port = port;
    if (s->type == WC_SOCK_DGRAM) {
        if (s->udp_sock < 0) {
            int u = net_udp_open(0, s->pid);
            if (u < 0)
                return -24;
            s->udp_sock = u;
        }
        return net_udp_send(s->udp_sock, s->pid, ip, port,
                            (const uint8_t *)data, (uint32_t)len) < 0 ? -5 : len;
    }
    if (s->tcp_id < 0)
        return -107;                /* ENOTCONN */
    return tcp_send_conn(s->tcp_id, (const uint8_t *)data, len);
}

int wc_send(int fd, const void *data, int len)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type == WC_SOCK_DGRAM && s->peer_ip != 0)
        return wc_sendto(fd, data, len, s->peer_ip, s->peer_port);
    if (s->type == WC_SOCK_STREAM) {
        if (s->tcp_id < 0)
            return -107;
        return tcp_send_conn(s->tcp_id, (const uint8_t *)data, len);
    }
    return -89;                     /* EDESTADDRREQ */
}

int wc_recvfrom(int fd, void *buf, int cap, uint32_t *ip, uint16_t *port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || buf == NULL || cap < 0)
        return -9;
    if (s->type != WC_SOCK_DGRAM) {
        if (s->tcp_id < 0)
            return -9;
        int r = tcp_read_conn(s->tcp_id, (uint8_t *)buf, cap);
        if (r >= 0 && ip) *ip = s->peer_ip;
        if (r >= 0 && port) *port = s->peer_port;
        return r;
    }
    if (s->udp_sock < 0)
        return -11;                 /* EAGAIN */
    int r = net_udp_recv(s->udp_sock, s->pid, (uint8_t *)buf,
                         (uint32_t)cap, ip, port);
    return r;
}

int wc_recv(int fd, void *buf, int cap)
{
    return wc_recvfrom(fd, buf, cap, NULL, NULL);
}

int wc_recv_ready(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return 1;
    if (s->type != WC_SOCK_STREAM)
        return 1;
    if (s->tcp_id < 0)
        return 1;
    return tcp_read_ready_conn(s->tcp_id);
}

int wc_send_ready(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return 1;
    if (s->type != WC_SOCK_STREAM)
        return 1;
    if (s->tcp_id < 0)
        return 1;
    return tcp_send_room_conn(s->tcp_id);
}

int wc_accept_ready(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return 1;
    if (s->type != WC_SOCK_STREAM || s->tcp_id < 0)
        return 1;
    return tcp_listen_accept_ready(s->tcp_id);
}

int wc_close(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type == WC_SOCK_DGRAM && s->udp_sock >= 0)
        net_udp_close(s->udp_sock, s->pid);
    if (s->type == WC_SOCK_STREAM && s->tcp_id >= 0) {
        tcp_close_conn(s->tcp_id);
        tcp_release(s->tcp_id);
    }
    s->used = 0;
    return 0;
}

/* Un processus qui sort sans fermer ses sockets (chemin d'echec de connexion
 * notamment) ne doit pas laisser la table WC_SOCK_MAX pleine : chaque socket
 * de ce pid est ferme ici, UDP comme TCP, et le handle TCP est rendu. */
int sockets_release_pid(int pid)
{
    int n = 0;
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        struct wc_socket *s = &socks[i];
        if (!s->used || s->pid != pid)
            continue;
        if (s->type == WC_SOCK_DGRAM && s->udp_sock >= 0)
            net_udp_close(s->udp_sock, pid);
        if (s->type == WC_SOCK_STREAM && s->tcp_id >= 0) {
            tcp_close_conn(s->tcp_id);
            tcp_release(s->tcp_id);
        }
        s->used = 0;
        s->udp_sock = -1;
        s->tcp_id = -1;
        n++;
    }
    return n;
}

/* 1 quand un socket TCP est etabli (ou un socket UDP, toujours "connecte"),
 * 0 pendant la poignee de main, -1 en echec ou socket inconnu. Sert aux
 * syscalls bloquants de connect() pour attendre le troisieme ACK. */
int wc_tcp_connected(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -1;
    if (s->type != WC_SOCK_STREAM)
        return 1;
    if (s->tcp_id < 0)
        return 0;
    if (tcp_failed_conn(s->tcp_id))
        return -1;
    return tcp_connected_conn(s->tcp_id) ? 1 : 0;
}

int wc_is_stream(int fd)
{
    struct wc_socket *s = sock_of(fd);
    return s != NULL && s->type == WC_SOCK_STREAM;
}

int wc_getsockname(int fd, struct wc_sockaddr *out)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || out == NULL)
        return -9;
    out->family = WC_AF_INET;
    out->port = s->port;
    out->addr = 0;
    if (s->type == WC_SOCK_STREAM && s->tcp_id >= 0) {
        uint16_t lp = tcp_local_port_conn(s->tcp_id);
        if (lp) out->port = lp;
    }
    return 0;
}

void sockets_list(void)
{
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        if (!socks[i].used)
            continue;
        serial_write("sockets: ");
        serial_write_dec((uint64_t)i);
        serial_write(socks[i].type == WC_SOCK_DGRAM ? " udp" : " tcp");
        serial_write(" pid ");
        serial_write_dec((uint64_t)socks[i].pid);
        serial_write(" port ");
        serial_write_dec(socks[i].port);
        serial_write(" tcp_id ");
        serial_write_dec((uint64_t)(socks[i].tcp_id < 0 ? 0 : socks[i].tcp_id + 1));
        serial_write("\n");
    }
    serial_write("sockets: active ");
    serial_write_dec((uint64_t)sockets_count());
    serial_write(" tcp_active ");
    serial_write_dec((uint64_t)tcp_active_count());
    serial_write(" tcp_buffers ");
    serial_write_dec((uint64_t)tcp_buffer_bytes());
    serial_write(" udp ");
    serial_write_dec((uint64_t)net_udp_used_count());
    serial_write("\n");
}

void sockets_selftest(void)
{
    sockets_init();
    int u = wc_socket(WC_AF_INET, WC_SOCK_DGRAM, 0);
    if (u < 0)
        goto fail;
    if (wc_bind(u, 9010) != 0)
        goto fail;
    struct wc_sockaddr sa;
    if (wc_getsockname(u, &sa) != 0 || sa.port != 9010 ||
        sa.family != WC_AF_INET)
        goto fail;
    if (sockets_count() != 1)
        goto fail;
    if (wc_close(u) != 0 || sockets_count() != 0)
        goto fail;
    serial_write("sockets: udp bind/getsockname/close ok\n");
    int t = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (t < 0)
        goto fail;
    /* Un socket TCP non connecte refuse l'envoi (-107 ENOTCONN) et se ferme
     * proprement sans toucher a la table. */
    if (wc_send(t, "x", 1) != -107)
        goto fail;
    if (wc_close(t) != 0 || sockets_count() != 0)
        goto fail;
    serial_write("sockets: tcp open/send/close ok\n");

    /* Quatre sockets TCP simultanes dans la table, puis reutilisation des
     * creneaux : la table est propre et ne fuit pas au close. */
    int ts[4];
    for (int i = 0; i < 4; i++) {
        ts[i] = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
        if (ts[i] < 0)
            goto fail;
        if (i > 0 && ts[i] == ts[i - 1])
            goto fail;
    }
    if (sockets_count() != 4)
        goto fail;
    for (int i = 0; i < 4; i++)
        if (wc_close(ts[i]) != 0)
            goto fail;
    if (sockets_count() != 0)
        goto fail;
    int again = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (again != 0)
        goto fail;
    if (wc_close(again) != 0 || sockets_count() != 0)
        goto fail;
    serial_write("sockets: 4 concurrent tcp sockets table ok\n");
    serial_write("sockets: selftest ok\n");
    return;
fail:
    sockets_init();
    serial_write("sockets: selftest FAIL\n");
}

/* --- Auto-test reseau reel multi-connexions ---------------------------- */

static int mem_has(const char *hay, int n, const char *needle)
{
    int m = 0;
    while (needle[m]) m++;
    if (m == 0 || n < m) return 0;
    for (int i = 0; i + m <= n; i++) {
        int k = 0;
        while (k < m && hay[i + k] == needle[k]) k++;
        if (k == m) return 1;
    }
    return 0;
}

static void multi_log2(const char *a, long v)
{
    serial_write(a);
    serial_write(" ");
    if (v < 0) { serial_write("-"); v = -v; }
    serial_write_dec((uint64_t)v);
    serial_write("\n");
}

int sockets_multi_selftest(void)
{
    static const char req0[] =
        "GET /second.html HTTP/1.1\r\nHost: 10.0.2.2:8080\r\n"
        "Connection: close\r\n\r\n";
    static const char req1[] =
        "GET / HTTP/1.1\r\nHost: 10.0.2.2:8081\r\n"
        "Connection: close\r\n\r\n";
    const uint32_t ip = 0x0a000202u;

    if (!net_lease_valid() || !net_resolved()) {
        serial_write("sockets: multi selftest FAIL (no lease)\n");
        return -1;
    }
    int c0 = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    int c1 = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    int l0 = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    int l1 = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (c0 < 0 || c1 < 0 || l0 < 0 || l1 < 0)
        goto fail;
    if (wc_connect(c0, ip, 8080) != 0 || wc_connect(c1, ip, 8081) != 0)
        goto fail;
    if (wc_bind(l0, 9123) != 0 || wc_bind(l1, 9124) != 0)
        goto fail;
    if (wc_listen(l0, 4) != 0 || wc_listen(l1, 4) != 0)
        goto fail;

    serial_write("sockets: multi open 4 (2 client, 2 listening) count ");
    serial_write_dec((uint64_t)sockets_count());
    serial_write("\n");
    serial_write("sockets: listening on port 9123\n");
    serial_write("sockets: listening on port 9124\n");

    /* Le GET part des maintenant : la file d'emission le garde jusqu'a ce que
     * le handshake de c0 soit etabli, et c1 reste etablie sans rien envoyer
     * tant que c0 n'a pas fini et ferme. */
    if (wc_send(c0, req0, (int)sizeof req0 - 1) != (int)sizeof req0 - 1)
        goto fail;
    int sent1 = 0;

    char b0[4096], b1[4096];
    int n0 = 0, n1 = 0;
    int a0 = -1, a1 = -1, echo0 = 0, echo1 = 0;
    int closed0 = 0, closed1 = 0, fail = 0;
    char echo[128];

    uint64_t t0 = timer_ticks();
    while (timer_ticks() - t0 < 1500) {
        tcp_poll();

        if (a0 < 0) {
            int a = wc_accept(l0, NULL);
            if (a >= 0) {
                a0 = a;
                serial_write("sockets: accept A\n");
            }
        }
        if (a1 < 0) {
            int a = wc_accept(l1, NULL);
            if (a >= 0) {
                a1 = a;
                serial_write("sockets: accept B\n");
            }
        }

        if (!closed0 && n0 < (int)sizeof b0 - 1) {
            int r = wc_recv(c0, b0 + n0, (int)sizeof b0 - 1 - n0);
            if (r > 0) n0 += r;
            else if (r == -1 || r == -2) {
                b0[n0] = '\0';
                int ok = mem_has(b0, n0, "windclone-second-page") &&
                         !mem_has(b0, n0, "windclone-first-fetch");
                serial_write("sockets: multi conn A closed ");
                multi_log2("bytes", n0);
                if (!ok) {
                    serial_write("sockets: multi conn A wrong body\n");
                    fail = 1;
                }
                wc_close(c0);
                closed0 = 1;
                /* c1 est restee etablie pendant tout ce temps : on s'en sert
                 * maintenant, ce qui prouve que fermer A ne touche pas B. */
                if (wc_send(c1, req1, (int)sizeof req1 - 1) ==
                    (int)sizeof req1 - 1)
                    sent1 = 1;
                else {
                    serial_write("sockets: multi send B failed\n");
                    fail = 1;
                }
            }
        }

        if (closed0 && sent1 && !closed1 && n1 < (int)sizeof b1 - 1) {
            int r = wc_recv(c1, b1 + n1, (int)sizeof b1 - 1 - n1);
            if (r > 0) n1 += r;
            else if (r == -1 || r == -2) {
                b1[n1] = '\0';
                int ok = mem_has(b1, n1, "windclone-first-fetch") &&
                         !mem_has(b1, n1, "windclone-second-page");
                serial_write("sockets: multi conn B closed ");
                multi_log2("bytes", n1);
                if (!ok) {
                    serial_write("sockets: multi conn B wrong body\n");
                    fail = 1;
                }
                wc_close(c1);
                closed1 = 1;
            }
        }

        if (a0 >= 0 && !echo0) {
            int r = wc_recv(a0, echo, (int)sizeof echo);
            if (r > 0) {
                wc_send(a0, echo, r);
                serial_write("sockets: listen A echo ");
                serial_write_dec((uint64_t)r);
                serial_write(" bytes\n");
                echo0 = 1;
                wc_close(a0);
            }
        }
        if (a1 >= 0 && !echo1) {
            int r = wc_recv(a1, echo, (int)sizeof echo);
            if (r > 0) {
                wc_send(a1, echo, r);
                serial_write("sockets: listen B echo ");
                serial_write_dec((uint64_t)r);
                serial_write(" bytes\n");
                echo1 = 1;
                wc_close(a1);
            }
        }

        if (closed0 && closed1 && echo0 && echo1)
            break;
        hlt();
    }

    if (!closed0 || !closed1 || !echo0 || !echo1)
        fail = 1;
    if (fail) {
        if (!closed0) wc_close(c0);
        if (!closed1) wc_close(c1);
        if (a0 >= 0 && !echo0) wc_close(a0);
        if (a1 >= 0 && !echo1) wc_close(a1);
        wc_close(l0);
        wc_close(l1);
        serial_write("sockets: multi selftest FAIL\n");
        return -1;
    }

    wc_close(l0);
    wc_close(l1);
    /* Laisse filer les FIN et liberer les handles TCP. */
    t0 = timer_ticks();
    while (timer_ticks() - t0 < 300 && tcp_active_count() > 0) {
        tcp_poll();
        hlt();
    }

    serial_write("sockets: multi table sockets=");
    serial_write_dec((uint64_t)sockets_count());
    serial_write(" tcp=");
    serial_write_dec((uint64_t)tcp_active_count());
    serial_write("\n");
    if (sockets_count() != 0 || tcp_active_count() != 0) {
        serial_write("sockets: multi selftest FAIL (table not empty)\n");
        return -1;
    }
    serial_write("sockets: multi selftest ok\n");
    return 0;

fail:
    serial_write("sockets: multi selftest FAIL\n");
    return -1;
}
