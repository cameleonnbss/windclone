/* WindClone — couche sockets (voir include/socket.h).
 * SPDX-License-Identifier: MIT
 */
#include "socket.h"
#include "net.h"
#include "tcp.h"
#include "proc.h"
#include "serial.h"
#include "string.h"

struct wc_socket {
    int used;
    int type;
    int pid;
    uint16_t port;
    int udp_sock;
    int tcp;
    int tcp_connected;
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
        socks[i].tcp = (type == WC_SOCK_STREAM);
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
    if (s->type != WC_SOCK_DGRAM)
        return -95;                 /* EOPNOTSUPP */
    if (s->udp_sock >= 0)
        return -22;
    int u = net_udp_open(port, s->pid);
    if (u < 0)
        return -98;                 /* EADDRINUSE */
    s->udp_sock = u;
    s->port = port;
    return 0;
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
    if (!net_lease_valid())
        return -101;                /* ENETUNREACH */
    uint8_t src[4], dst[4], mac[6];
    const uint8_t *l = net_lease_ip();
    for (int i = 0; i < 4; i++) {
        src[i] = l[i];
        dst[i] = (uint8_t)((ip >> (24 - 8 * i)) & 0xFF);
    }
    net_gateway_mac(mac);
    tcp_connect(src, dst, mac, port);
    s->tcp_connected = 1;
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
    return tcp_send((const uint8_t *)data, len);
}

int wc_send(int fd, const void *data, int len)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type == WC_SOCK_DGRAM && s->peer_ip != 0)
        return wc_sendto(fd, data, len, s->peer_ip, s->peer_port);
    if (s->type == WC_SOCK_STREAM)
        return tcp_send((const uint8_t *)data, len);
    return -89;                     /* EDESTADDRREQ */
}

int wc_recvfrom(int fd, void *buf, int cap, uint32_t *ip, uint16_t *port)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || buf == NULL || cap < 0)
        return -9;
    if (s->type != WC_SOCK_DGRAM)
        return tcp_read((uint8_t *)buf, cap);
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

int wc_close(int fd)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL)
        return -9;
    if (s->type == WC_SOCK_DGRAM && s->udp_sock >= 0)
        net_udp_close(s->udp_sock, s->pid);
    if (s->type == WC_SOCK_STREAM && s->tcp_connected)
        tcp_close();
    s->used = 0;
    return 0;
}

int wc_getsockname(int fd, struct wc_sockaddr *out)
{
    struct wc_socket *s = sock_of(fd);
    if (s == NULL || out == NULL)
        return -9;
    out->family = WC_AF_INET;
    out->port = s->port;
    out->addr = 0;
    if (s->type == WC_SOCK_DGRAM && s->udp_sock >= 0) {
        /* le port effectif est tenu par la couche UDP ; le socket stocke
         * celui demande, 0 si le systeme en a choisi un. */
        out->addr = 0;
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
        serial_write("\n");
    }
    serial_write("sockets: active ");
    serial_write_dec((uint64_t)sockets_count());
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
    if (wc_send(t, "x", 1) < 0)
        goto fail;
    if (wc_close(t) != 0 || sockets_count() != 0)
        goto fail;
    serial_write("sockets: tcp open/send/close ok\n");
    serial_write("sockets: selftest ok\n");
    return;
fail:
    serial_write("sockets: selftest FAIL\n");
}
