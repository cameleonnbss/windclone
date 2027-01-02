/* WindClone — couche sockets (voir include/socket.h).
 *
 * Table fixe de WC_SOCK_MAX sockets. Un socket UDP pointe sur un slot
 * net_udp ; un socket TCP pointe sur un handle de la table multi-connexions
 * de tcp.c (tcp_id). bind + listen transforment un socket TCP en socket
 * d'ecoute ; accept rend une nouvelle socket qui porte la connexion enfant.
 *
 * Les sockets AF_UNIX (0.1.907) ont leurs propres files : datagrammes copies
 * dans un pool fixe avec file par destinataire, et flux SOCK_STREAM via des
 * connexions a deux coteaux et deux anneaux de 4 Kio. bind cree un marqueur
 * de type socket dans tmpfs (stat S_IFSOCK) et close retire le chemin.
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
#include "vfs.h"
#include "wcabi.h"

#define WC_AF_UNIX     1
#define WC_SOCK_MAX    24
#define UNX_PATH_MAX   108
#define UNX_DG_MAX     1024
#define UNX_DG_QUEUE   16
#define UNX_DG_POOL    64
#define UNX_STREAM_MAX 4096
#define UNX_STREAM_CONNS 12

struct unix_dgram {
    int used;
    int dest;
    int src_pid;
    int len;
    char src_path[UNX_PATH_MAX];
    unsigned char data[UNX_DG_MAX];
};

struct unix_conn {
    int used;
    int closed[2];
    int len[2];
    int head[2];
    unsigned char buf[2][UNX_STREAM_MAX];
};

struct wc_socket {
    int used;
    int domain;
    int type;
    int pid;
    uint16_t port;
    int udp_sock;
    int tcp_id;
    uint32_t peer_ip;
    uint16_t peer_port;

    /* AF_UNIX */
    int bound;
    int listening;
    int backlog;
    char path[UNX_PATH_MAX];
    char peer_path[UNX_PATH_MAX];
    int has_peer;
    int conn_id;
    int conn_side;
    int peer_sid;               /* socketpair SOCK_DGRAM */
    int refs;                   /* references de descripteurs processus  */
    unsigned char dq[UNX_DG_QUEUE];
    int dq_head;
    int dq_count;
    int accept_q[8];
    int aq_head;
    int aq_count;
};

static struct wc_socket socks[WC_SOCK_MAX];
static struct unix_dgram dgrams[UNX_DG_POOL];
static struct unix_conn conns[UNX_STREAM_CONNS];

static int sock_pid(void)
{
    int pid = proc_current_pid();
    return pid > 0 ? pid : 0;
}

static void sock_clear(struct wc_socket *s)
{
    memset(s, 0, sizeof *s);
    s->udp_sock = -1;
    s->tcp_id = -1;
    s->conn_id = -1;
    s->conn_side = -1;
    s->peer_sid = -1;
}

void sockets_init(void)
{
    for (int i = 0; i < WC_SOCK_MAX; i++)
        sock_clear(&socks[i]);
    memset(dgrams, 0, sizeof dgrams);
    memset(conns, 0, sizeof conns);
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
        if (socks[i].used && socks[i].domain == WC_AF_INET &&
            socks[i].type == WC_SOCK_STREAM && socks[i].port == port)
            return 1;
    return 0;
}

static int sock_alloc(int domain, int type)
{
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        if (socks[i].used)
            continue;
        sock_clear(&socks[i]);
        socks[i].used = 1;
        socks[i].domain = domain;
        socks[i].type = type;
        socks[i].pid = sock_pid();
        socks[i].refs = 0;
        return i;
    }
    return WC_EMFILE;
}

int wc_socket(int domain, int type, int protocol)
{
    (void)protocol;
    if (domain != WC_AF_INET && domain != WC_AF_UNIX)
        return WC_EAFNOSUPPORT;
    if (type != WC_SOCK_DGRAM && type != WC_SOCK_STREAM)
        return WC_EINVAL;
    return sock_alloc(domain, type);
}

static struct wc_socket *sock_of(int fd)
{
    if (fd < 0 || fd >= WC_SOCK_MAX || !socks[fd].used)
        return NULL;
    return &socks[fd];
}

static int unix_path_copy(char *dst, const char *src)
{
    if (src == NULL || src[0] == '\0')
        return WC_EINVAL;
    size_t n = strlen(src);
    if (n >= UNX_PATH_MAX)
        return WC_ENAMETOOLONG;
    memcpy(dst, src, n + 1);
    return (int)n;
}

static int unix_find_bound(const char *path, int type, int need_listen)
{
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        struct wc_socket *s = &socks[i];
        if (!s->used || s->domain != WC_AF_UNIX || !s->bound ||
            s->type != type)
            continue;
        if (need_listen && !s->listening)
            continue;
        if (strcmp(s->path, path) == 0)
            return i;
    }
    return -1;
}

int wc_bind(int fd, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->domain == WC_AF_UNIX)
        return WC_EINVAL;
    if (s->type == WC_SOCK_DGRAM) {
        if (s->udp_sock >= 0)
            return WC_EINVAL;
        int u = net_udp_open(port, s->pid);
        if (u < 0)
            return WC_EADDRINUSE;
        s->udp_sock = u;
        s->port = port;
        return 0;
    }
    /* TCP : le port est reserve ici, la socket d'ecoute nait au listen(). */
    if (s->tcp_id >= 0)
        return WC_EINVAL;
    if (port == 0)
        return WC_EINVAL;
    if (stream_port_bound(port))
        return WC_EADDRINUSE;
    s->port = port;
    return 0;
}

int wc_bind_path(int fd, const char *path)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->domain != WC_AF_UNIX)
        return WC_EINVAL;
    if (s->bound || s->conn_id >= 0 || s->has_peer || s->peer_sid >= 0)
        return WC_EINVAL;
    char p[UNX_PATH_MAX];
    int n = unix_path_copy(p, path);
    if (n < 0)
        return n;
    struct wc_stat st;
    if (vfs_lstat(path, &st) == 0)
        return WC_EADDRINUSE;
    int64_t r = vfs_mksock(path);
    if (r < 0)
        return r == WC_EEXIST ? WC_EADDRINUSE : (int)r;
    memcpy(s->path, p, (size_t)n + 1);
    s->bound = 1;
    return 0;
}

int wc_listen(int fd, int backlog)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->type != WC_SOCK_STREAM)
        return WC_EOPNOTSUPP;
    if (s->domain == WC_AF_UNIX) {
        if (!s->bound)
            return WC_EINVAL;
        if (s->listening)
            return 0;
        s->listening = 1;
        s->backlog = backlog > 0 ? (backlog > 8 ? 8 : backlog) : 4;
        s->aq_head = 0;
        s->aq_count = 0;
        return 0;
    }
    if (s->tcp_id >= 0)
        return 0;
    if (s->port == 0)
        return WC_EINVAL;
    uint8_t loopip[4] = { 127, 0, 0, 1 };
    const uint8_t *lip = net_lease_valid() ? net_lease_ip() : loopip;
    int h = tcp_listen_open(lip, s->port);
    if (h < 0)
        return h;
    s->tcp_id = h;
    return 0;
}

static int unix_conn_alloc(void)
{
    for (int i = 0; i < UNX_STREAM_CONNS; i++) {
        if (conns[i].used)
            continue;
        memset(&conns[i], 0, sizeof conns[i]);
        conns[i].used = 1;
        return i;
    }
    return -1;
}

static void unix_conn_endpoint_gone(int cid)
{
    if (cid < 0 || cid >= UNX_STREAM_CONNS || !conns[cid].used)
        return;
    int other = 0;
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        if (socks[i].used && socks[i].conn_id == cid) {
            other = 1;
            break;
        }
    }
    if (!other)
        conns[cid].used = 0;
}

int wc_accept(int fd, struct wc_sockaddr *out)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->type != WC_SOCK_STREAM)
        return WC_EOPNOTSUPP;
    if (s->domain == WC_AF_UNIX) {
        if (!s->listening)
            return WC_EINVAL;
        if (s->aq_count <= 0)
            return WC_EAGAIN;
        int cid = s->accept_q[s->aq_head];
        s->aq_head = (s->aq_head + 1) % 8;
        s->aq_count--;
        int nfd = sock_alloc(WC_AF_UNIX, WC_SOCK_STREAM);
        if (nfd < 0)
            return nfd;
        socks[nfd].conn_id = cid;
        socks[nfd].conn_side = 1;
        if (out) {
            out->family = WC_AF_UNIX;
            out->port = 0;
            out->addr = 0;
        }
        return nfd;
    }
    if (s->tcp_id < 0)
        return WC_EOPNOTSUPP;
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
        return WC_EMFILE;
    }
    sock_clear(&socks[nfd]);
    socks[nfd].used = 1;
    socks[nfd].domain = WC_AF_INET;
    socks[nfd].type = WC_SOCK_STREAM;
    socks[nfd].pid = s->pid;
    socks[nfd].tcp_id = child;
    socks[nfd].port = tcp_local_port_conn(child);
    socks[nfd].peer_ip = ((uint32_t)pip[0] << 24) | ((uint32_t)pip[1] << 16) |
                         ((uint32_t)pip[2] << 8) | (uint32_t)pip[3];
    socks[nfd].peer_port = pport;
    if (out) {
        out->family = WC_AF_INET;
        out->port = pport;
        out->addr = socks[nfd].peer_ip;
    }
    return nfd;
}

int wc_connect(int fd, uint32_t ip, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->domain == WC_AF_UNIX) {
        if (ip == 0)
            return WC_EINVAL;
        return wc_connect_path(fd, (const char *)(uintptr_t)ip);
    }
    if (s->type == WC_SOCK_STREAM) {
        if (s->tcp_id >= 0)
            return WC_EINVAL;
        uint8_t src[4], dst[4], mac[6];
        for (int i = 0; i < 4; i++)
            dst[i] = (uint8_t)((ip >> (24 - 8 * i)) & 0xFF);
        int loop = dst[0] == 127;
        if (!loop && net_lease_valid()) {
            const uint8_t *l = net_lease_ip();
            loop = memcmp(l, dst, 4) == 0;
        }
        if (!loop && !net_lease_valid())
            return -101;            /* ENETUNREACH */
        if (loop) {
            for (int i = 0; i < 4; i++)
                src[i] = dst[i];
        } else {
            const uint8_t *l = net_lease_ip();
            for (int i = 0; i < 4; i++)
                src[i] = l[i];
        }
        net_gateway_mac(mac);
        int h = tcp_open(src, dst, mac, port);
        if (h < 0)
            return WC_EMFILE;
        s->tcp_id = h;
        return 0;
    }
    s->peer_ip = ip;
    s->peer_port = port;
    return 0;
}

int wc_connect_path(int fd, const char *path)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->domain != WC_AF_UNIX)
        return WC_EINVAL;
    char p[UNX_PATH_MAX];
    int n = unix_path_copy(p, path);
    if (n < 0)
        return n;
    if (s->type == WC_SOCK_DGRAM) {
        if (unix_find_bound(p, WC_SOCK_DGRAM, 0) < 0)
            return WC_ECONNREFUSED;
        memcpy(s->peer_path, p, (size_t)n + 1);
        s->has_peer = 1;
        return 0;
    }
    if (s->conn_id >= 0)
        return WC_EINVAL;
    int lsid = unix_find_bound(p, WC_SOCK_STREAM, 1);
    if (lsid < 0)
        return WC_ECONNREFUSED;
    struct wc_socket *lst = &socks[lsid];
    if (lst->aq_count >= lst->backlog || lst->aq_count >= 8)
        return WC_EAGAIN;
    int cid = unix_conn_alloc();
    if (cid < 0)
        return WC_EMFILE;
    s->conn_id = cid;
    s->conn_side = 0;
    lst->accept_q[(lst->aq_head + lst->aq_count) % 8] = cid;
    lst->aq_count++;
    proc_net_wake();
    return 0;
}

int wc_sendto(int fd, const void *data, int len, uint32_t ip, uint16_t port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || data == NULL || len < 0)
        return WC_EBADF;
    if (s->domain == WC_AF_UNIX) {
        if (ip == 0)
            return WC_EDESTADDRREQ;
        return wc_sendto_path(fd, (const char *)(uintptr_t)ip, data, len);
    }
    s->peer_ip = ip;
    s->peer_port = port;
    if (s->type == WC_SOCK_DGRAM) {
        if (s->udp_sock < 0) {
            int u = net_udp_open(0, s->pid);
            if (u < 0)
                return WC_EMFILE;
            s->udp_sock = u;
        }
        return net_udp_send(s->udp_sock, s->pid, ip, port,
                            (const uint8_t *)data, (uint32_t)len) < 0 ? -5 : len;
    }
    if (s->tcp_id < 0)
        return WC_ENOTCONN;
    return tcp_send_conn(s->tcp_id, (const uint8_t *)data, len);
}

static int unix_dgram_deliver(int src, int dest, const void *data, int len)
{
    struct wc_socket *ds = &socks[dest];
    if (len > UNX_DG_MAX)
        return WC_EMSGSIZE;
    if (ds->dq_count >= UNX_DG_QUEUE)
        return WC_EAGAIN;
    int slot = -1;
    for (int i = 0; i < UNX_DG_POOL; i++)
        if (!dgrams[i].used) { slot = i; break; }
    if (slot < 0)
        return WC_EAGAIN;
    struct unix_dgram *m = &dgrams[slot];
    m->used = 1;
    m->dest = dest;
    m->src_pid = socks[src].pid;
    m->len = len;
    m->src_path[0] = '\0';
    if (socks[src].bound) {
        int k = 0;
        while (socks[src].path[k] && k < UNX_PATH_MAX - 1) {
            m->src_path[k] = socks[src].path[k];
            k++;
        }
        m->src_path[k] = '\0';
    }
    if (len > 0)
        memcpy(m->data, data, (size_t)len);
    ds->dq[(ds->dq_head + ds->dq_count) % UNX_DG_QUEUE] = (unsigned char)slot;
    ds->dq_count++;
    proc_net_wake();
    return len;
}

int wc_sendto_path(int fd, const char *path, const void *data, int len)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->domain != WC_AF_UNIX || s->type != WC_SOCK_DGRAM)
        return WC_EOPNOTSUPP;
    if (data == NULL || len < 0)
        return WC_EINVAL;
    char p[UNX_PATH_MAX];
    int n = unix_path_copy(p, path);
    if (n < 0)
        return n;
    int dest = unix_find_bound(p, WC_SOCK_DGRAM, 0);
    if (dest < 0)
        return WC_ECONNREFUSED;
    return unix_dgram_deliver(fd, dest, data, len);
}

static int unix_stream_write(struct unix_conn *c, int side,
                             const void *data, int len)
{
    if (c->closed[1 - side])
        return WC_EPIPE;
    int room = UNX_STREAM_MAX - c->len[side];
    if (room <= 0)
        return WC_EAGAIN;
    int take = len < room ? len : room;
    int tail = (c->head[side] + c->len[side]) % UNX_STREAM_MAX;
    const unsigned char *p = (const unsigned char *)data;
    for (int i = 0; i < take; i++) {
        c->buf[side][tail] = p[i];
        tail = (tail + 1) % UNX_STREAM_MAX;
    }
    c->len[side] += take;
    proc_net_wake();
    return take;
}

static int unix_stream_read(struct unix_conn *c, int side, void *buf, int cap)
{
    int rd = 1 - side;
    if (c->len[rd] > 0) {
        int take = cap < c->len[rd] ? cap : c->len[rd];
        unsigned char *p = (unsigned char *)buf;
        int head = c->head[rd];
        for (int i = 0; i < take; i++) {
            p[i] = c->buf[rd][head];
            head = (head + 1) % UNX_STREAM_MAX;
        }
        c->head[rd] = head;
        c->len[rd] -= take;
        proc_net_wake();
        return take;
    }
    if (c->closed[rd])
        return -1;                  /* EOF, comme TCP */
    return WC_EAGAIN;
}

int wc_send(int fd, const void *data, int len)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (data == NULL || len < 0)
        return WC_EINVAL;
    if (s->domain == WC_AF_UNIX) {
        if (s->type == WC_SOCK_DGRAM) {
            if (s->has_peer)
                return wc_sendto_path(fd, s->peer_path, data, len);
            if (s->peer_sid >= 0 && socks[s->peer_sid].used)
                return unix_dgram_deliver(fd, s->peer_sid, data, len);
            return WC_EDESTADDRREQ;
        }
        if (s->conn_id < 0 || s->conn_id >= UNX_STREAM_CONNS ||
            !conns[s->conn_id].used)
            return WC_ENOTCONN;
        if (len == 0)
            return 0;
        return unix_stream_write(&conns[s->conn_id], s->conn_side, data, len);
    }
    if (s->type == WC_SOCK_DGRAM && s->peer_ip != 0)
        return wc_sendto(fd, data, len, s->peer_ip, s->peer_port);
    if (s->type == WC_SOCK_STREAM) {
        if (s->tcp_id < 0)
            return WC_ENOTCONN;
        return tcp_send_conn(s->tcp_id, (const uint8_t *)data, len);
    }
    return WC_EDESTADDRREQ;
}

int wc_recvfrom(int fd, void *buf, int cap, uint32_t *ip, uint16_t *port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || buf == NULL || cap < 0)
        return WC_EBADF;
    if (s->domain == WC_AF_UNIX) {
        if (s->type == WC_SOCK_DGRAM) {
            if (s->dq_count <= 0)
                return WC_EAGAIN;
            int slot = s->dq[s->dq_head];
            s->dq_head = (s->dq_head + 1) % UNX_DG_QUEUE;
            s->dq_count--;
            struct unix_dgram *m = &dgrams[slot];
            int take = m->len < cap ? m->len : cap;
            if (take > 0)
                memcpy(buf, m->data, (size_t)take);
            if (ip) *ip = 0;
            if (port) *port = 0;
            m->used = 0;
            proc_net_wake();
            return take;
        }
        if (s->conn_id < 0 || s->conn_id >= UNX_STREAM_CONNS ||
            !conns[s->conn_id].used)
            return WC_ENOTCONN;
        return unix_stream_read(&conns[s->conn_id], s->conn_side, buf, cap);
    }
    if (s->type != WC_SOCK_DGRAM) {
        if (s->tcp_id < 0)
            return WC_EBADF;
        int r = tcp_read_conn(s->tcp_id, (uint8_t *)buf, cap);
        if (r >= 0 && ip) *ip = s->peer_ip;
        if (r >= 0 && port) *port = s->peer_port;
        return r;
    }
    if (s->udp_sock < 0)
        return WC_EAGAIN;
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
    if (s->domain == WC_AF_UNIX) {
        if (s->type == WC_SOCK_DGRAM)
            return s->dq_count > 0;
        if (s->conn_id < 0 || s->conn_id >= UNX_STREAM_CONNS ||
            !conns[s->conn_id].used)
            return 1;
        struct unix_conn *c = &conns[s->conn_id];
        int rd = 1 - s->conn_side;
        return c->len[rd] > 0 || c->closed[rd];
    }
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
    if (s->domain == WC_AF_UNIX) {
        if (s->type == WC_SOCK_DGRAM) {
            if (s->has_peer) {
                int d = unix_find_bound(s->peer_path, WC_SOCK_DGRAM, 0);
                if (d < 0)
                    return 1;
                if (socks[d].dq_count >= UNX_DG_QUEUE)
                    return 0;
                for (int i = 0; i < UNX_DG_POOL; i++)
                    if (!dgrams[i].used)
                        return 1;
                return 0;
            }
            return 1;
        }
        if (s->conn_id < 0 || s->conn_id >= UNX_STREAM_CONNS ||
            !conns[s->conn_id].used)
            return 1;
        struct unix_conn *c = &conns[s->conn_id];
        if (c->closed[1 - s->conn_side])
            return 1;
        return c->len[s->conn_side] < UNX_STREAM_MAX;
    }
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
    if (s->type != WC_SOCK_STREAM)
        return 1;
    if (s->domain == WC_AF_UNIX) {
        if (!s->listening)
            return 1;
        return s->aq_count > 0;
    }
    if (s->tcp_id < 0)
        return 1;
    return tcp_listen_accept_ready(s->tcp_id);
}

static void unix_dq_clear(struct wc_socket *s)
{
    while (s->dq_count > 0) {
        int slot = s->dq[s->dq_head];
        s->dq_head = (s->dq_head + 1) % UNX_DG_QUEUE;
        s->dq_count--;
        if (slot >= 0 && slot < UNX_DG_POOL)
            dgrams[slot].used = 0;
    }
}

static void sock_free_idx(int i)
{
    struct wc_socket *s = &socks[i];
    if (!s->used)
        return;
    if (s->domain == WC_AF_UNIX) {
        if (s->bound && s->path[0] != '\0') {
            (void)vfs_remove(s->path);
            s->bound = 0;
        }
        if (s->type == WC_SOCK_DGRAM) {
            unix_dq_clear(s);
            if (s->peer_sid >= 0 && s->peer_sid < WC_SOCK_MAX &&
                socks[s->peer_sid].used &&
                socks[s->peer_sid].peer_sid == i)
                socks[s->peer_sid].peer_sid = -1;
        }
        if (s->type == WC_SOCK_STREAM) {
            if (s->listening) {
                while (s->aq_count > 0) {
                    int cid = s->accept_q[s->aq_head];
                    s->aq_head = (s->aq_head + 1) % 8;
                    s->aq_count--;
                    for (int j = 0; j < WC_SOCK_MAX; j++)
                        if (socks[j].used && socks[j].conn_id == cid)
                            socks[j].conn_id = -1;
                    if (cid >= 0 && cid < UNX_STREAM_CONNS)
                        conns[cid].used = 0;
                }
            }
            int cid = s->conn_id;
            s->conn_id = -1;
            if (cid >= 0 && cid < UNX_STREAM_CONNS && conns[cid].used) {
                int side = s->conn_side;
                if (side == 0 || side == 1)
                    conns[cid].closed[side] = 1;
                proc_net_wake();
                unix_conn_endpoint_gone(cid);
            }
        }
    }
    if (s->domain == WC_AF_INET) {
        if (s->type == WC_SOCK_DGRAM && s->udp_sock >= 0)
            net_udp_close(s->udp_sock, s->pid);
        if (s->type == WC_SOCK_STREAM && s->tcp_id >= 0) {
            tcp_close_conn(s->tcp_id);
            tcp_release(s->tcp_id);
        }
    }
    sock_clear(s);
}

int wc_close(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    sock_free_idx(fd);
    return 0;
}

int wc_socket_ref(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    s->refs++;
    return 0;
}

int wc_socket_alive(int fd)
{
    return sock_of(fd) != NULL;
}

int wc_socket_unref(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return WC_EBADF;
    if (s->refs > 0)
        s->refs--;
    if (s->refs == 0)
        sock_free_idx(fd);
    return 0;
}

int sockets_snapshot(struct wc_sock_info *out, int max)
{
    if (out == NULL || max < 0)
        return WC_EINVAL;
    int n = 0;
    for (int i = 0; i < WC_SOCK_MAX && n < max; i++) {
        struct wc_socket *s = &socks[i];
        if (!s->used || s->domain != WC_AF_INET)
            continue;
        struct wc_sock_info info;
        memset(&info, 0, sizeof info);
        info.family = WC_AF_INET;
        info.type = (uint32_t)s->type;
        info.pid = s->pid;
        if (s->type == WC_SOCK_STREAM) {
            if (s->tcp_id < 0) {
                if (s->port == 0)
                    continue;
                info.local_ip = 0;
                if (net_lease_valid()) {
                    const uint8_t *l = net_lease_ip();
                    info.local_ip = ((uint32_t)l[0] << 24) |
                                    ((uint32_t)l[1] << 16) |
                                    ((uint32_t)l[2] << 8) | l[3];
                }
                info.local_port = s->port;
                info.state = WC_TCP_LISTEN;
            } else {
                uint8_t lip[4], rip[4];
                uint16_t lp = 0, rp = 0;
                int st = 0;
                if (!tcp_info_conn(s->tcp_id, lip, &lp, rip, &rp, &st))
                    continue;
                info.local_ip = ((uint32_t)lip[0] << 24) |
                                ((uint32_t)lip[1] << 16) |
                                ((uint32_t)lip[2] << 8) | lip[3];
                info.local_port = lp;
                info.remote_ip = ((uint32_t)rip[0] << 24) |
                                 ((uint32_t)rip[1] << 16) |
                                 ((uint32_t)rip[2] << 8) | rip[3];
                info.remote_port = rp;
                info.state = (uint16_t)st;
            }
        } else {
            if (s->udp_sock < 0)
                continue;
            info.local_port = s->port;
            if (net_lease_valid()) {
                const uint8_t *l = net_lease_ip();
                info.local_ip = ((uint32_t)l[0] << 24) |
                                ((uint32_t)l[1] << 16) |
                                ((uint32_t)l[2] << 8) | l[3];
            }
            info.state = WC_TCP_LISTEN;   /* UDP non connecte */
        }
        out[n++] = info;
    }
    return n;
}

int wc_socketpair(int domain, int type, int protocol, int fds[2])
{
    (void)protocol;
    if (domain != WC_AF_UNIX)
        return WC_EAFNOSUPPORT;
    if (type != WC_SOCK_DGRAM && type != WC_SOCK_STREAM)
        return WC_EINVAL;
    if (fds == NULL)
        return WC_EFAULT;
    int a = sock_alloc(WC_AF_UNIX, type);
    if (a < 0)
        return a;
    int b = sock_alloc(WC_AF_UNIX, type);
    if (b < 0) {
        sock_free_idx(a);
        return b;
    }
    if (type == WC_SOCK_STREAM) {
        int cid = unix_conn_alloc();
        if (cid < 0) {
            sock_free_idx(a);
            sock_free_idx(b);
            return WC_EMFILE;
        }
        socks[a].conn_id = cid;
        socks[a].conn_side = 0;
        socks[b].conn_id = cid;
        socks[b].conn_side = 1;
    } else {
        socks[a].peer_sid = b;
        socks[b].peer_sid = a;
    }
    fds[0] = a;
    fds[1] = b;
    return 0;
}

/* Un processus qui sort sans fermer ses sockets (chemin d'echec de connexion
 * notamment) ne doit pas laisser la table WC_SOCK_MAX pleine : chaque socket
 * de ce pid est ferme ici, UDP comme TCP, et le handle TCP est rendu. */
int sockets_release_pid(int pid)
{
    int n = 0;
    for (int i = 0; i < WC_SOCK_MAX; i++) {
        if (!socks[i].used || socks[i].pid != pid)
            continue;
        if (socks[i].refs > 0)
            continue;               /* encore tenu par un enfant/dup */
        sock_free_idx(i);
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
    if (s->domain == WC_AF_UNIX) {
        if (s->type != WC_SOCK_STREAM)
            return 1;
        return s->conn_id >= 0 && s->conn_side >= 0 ? 1 : -1;
    }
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

int wc_is_unix(int fd)
{
    struct wc_socket *s = sock_of(fd);
    return s != NULL && s->domain == WC_AF_UNIX;
}

int wc_getsockname(int fd, struct wc_sockaddr *out)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || out == NULL)
        return WC_EBADF;
    if (s->domain == WC_AF_UNIX) {
        out->family = WC_AF_UNIX;
        out->port = 0;
        out->addr = 0;
        return 0;
    }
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
        if (socks[i].domain == WC_AF_UNIX) {
            serial_write(" unix");
            serial_write(socks[i].type == WC_SOCK_DGRAM ? " dgram" : " stream");
            if (socks[i].bound) {
                serial_write(" ");
                serial_write(socks[i].path);
            }
        } else {
            serial_write(socks[i].type == WC_SOCK_DGRAM ? " udp" : " tcp");
            serial_write(" port ");
            serial_write_dec((uint64_t)socks[i].port);
        }
        serial_write(" pid ");
        serial_write_dec((uint64_t)socks[i].pid);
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
