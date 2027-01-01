/* WindClone — hôte: noyau AF_UNIX (socket.c) avec stubs VFS/réseau.
 * Vérifie DGRAM (10 messages, lecteur tardif), STREAM (accept, échanges),
 * socketpair, EADDRINUSE, ECONNREFUSED et suppression du chemin au close.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "socket.h"
#include "vfs.h"
#include "wcabi.h"

/* --- stubs minimaux pour la table de chemins socket --- */
#define HP_MAX 8
static char hp_path[HP_MAX][128];
static int hp_used[HP_MAX];
static int cur_pid = 10;
static unsigned long long now_ticks = 100;

int proc_current_pid(void) { return cur_pid; }
void proc_net_wake(void) { }
void serial_write(const char *s) { (void)s; }
void serial_write_dec(unsigned long long v) { (void)v; }
uint64_t timer_ticks(void) { return now_ticks; }

int net_lease_valid(void) { return 0; }
const uint8_t *net_lease_ip(void) { static const uint8_t z[4] = {0,0,0,0}; return z; }
void net_gateway_mac(uint8_t out[6]) { memset(out, 0, 6); }
int net_resolved(void) { return 0; }
int net_udp_open(uint16_t port, int pid) { (void)port; (void)pid; return -1; }
void net_udp_close(int u, int pid) { (void)u; (void)pid; }
int net_udp_send(int u, int pid, uint32_t ip, uint16_t port,
                 const uint8_t *d, uint32_t n) { (void)u;(void)pid;(void)ip;(void)port;(void)d;(void)n; return -1; }
int net_udp_recv(int u, int pid, uint8_t *b, uint32_t cap,
                 uint32_t *ip, uint16_t *port) { (void)u;(void)pid;(void)b;(void)cap;(void)ip;(void)port; return 0; }
int net_udp_used_count(void) { return 0; }
void net_udp_release_pid(int pid) { (void)pid; }
const char *net_last_addr(void) { return NULL; }
int tcp_active_count(void) { return 0; }
int tcp_buffer_bytes(void) { return 0; }
int tcp_open(const uint8_t *s, const uint8_t *d, const uint8_t *m, uint16_t p)
{ (void)s;(void)d;(void)m;(void)p; return -1; }
int tcp_listen_open(const uint8_t *s, uint16_t p) { (void)s;(void)p; return -1; }
int tcp_listen_accept(int l, uint8_t ip[4], uint16_t *p) { (void)l;(void)ip;(void)p; return -WC_EAGAIN; }
int tcp_connected_conn(int h) { (void)h; return 0; }
int tcp_info_conn(int h, uint8_t l[4], uint16_t *lp, uint8_t r[4], uint16_t *rp, int *st) { (void)h;(void)l;(void)lp;(void)r;(void)rp;(void)st; return 0; }
int tcp_failed_conn(int h) { (void)h; return 1; }
uint16_t tcp_local_port_conn(int h) { (void)h; return 0; }
int tcp_send_conn(int h, const uint8_t *d, int n) { (void)h;(void)d;(void)n; return -WC_EAGAIN; }
int tcp_read_conn(int h, uint8_t *o, int c) { (void)h;(void)o;(void)c; return -WC_EAGAIN; }
void tcp_close_conn(int h) { (void)h; }
void tcp_release(int h) { (void)h; }
int tcp_read_ready_conn(int h) { (void)h; return 0; }
int tcp_send_room_conn(int h) { (void)h; return 1; }
int tcp_listen_accept_ready(int h) { (void)h; return 0; }
void tcp_pump_all(void) { }
void tcp_poll(void) { }

static int hp_find(const char *path)
{
    for (int i = 0; i < HP_MAX; i++)
        if (hp_used[i] && strcmp(hp_path[i], path) == 0)
            return i;
    return -1;
}

int64_t vfs_lstat(const char *path, struct wc_stat *st)
{
    if (hp_find(path) < 0)
        return WC_ENOENT;
    memset(st, 0, sizeof *st);
    st->mode = 0140644;
    st->type = WC_ENTRY_SOCK;
    return 0;
}

int64_t vfs_mksock(const char *path)
{
    if (path == NULL || path[0] == '\0' || strlen(path) >= 128)
        return WC_EINVAL;
    if (hp_find(path) >= 0)
        return WC_EEXIST;
    for (int i = 0; i < HP_MAX; i++) {
        if (!hp_used[i]) {
            hp_used[i] = 1;
            { size_t k; for (k = 0; path[k] && k < sizeof hp_path[0] - 1; k++) hp_path[i][k] = path[k]; hp_path[i][k] = '\0'; }
            return 0;
        }
    }
    return WC_ENOSPC;
}

int64_t vfs_remove(const char *path)
{
    int i = hp_find(path);
    if (i < 0)
        return WC_ENOENT;
    hp_used[i] = 0;
    return 0;
}

static int checks, fails;

static void chk(int cond, const char *what)
{
    checks++;
    if (!cond) {
        fails++;
        printf("unix_socket_host_test: FAIL %s\n", what);
    }
}

int main(void)
{
    sockets_init();

    /* 1. erreurs et type de chemin */
    cur_pid = 10;
    int s1 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(s1 >= 0, "socket dgram");
    chk(wc_bind_path(s1, "/tmp/host.sock") == 0, "bind path");
    struct wc_stat st;
    chk(vfs_lstat("/tmp/host.sock", &st) == 0 && st.type == WC_ENTRY_SOCK,
        "socket path marker");
    int s2 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(wc_bind_path(s2, "/tmp/host.sock") == WC_EADDRINUSE, "EADDRINUSE bind");
    int s3 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(wc_connect_path(s3, "/tmp/none.sock") == WC_ECONNREFUSED,
        "dgram ECONNREFUSED missing");
    int s4 = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    chk(wc_connect_path(s4, "/tmp/host.sock") == WC_ECONNREFUSED,
        "stream ECONNREFUSED no listener");
    chk(wc_connect_path(s4, "/tmp/none.sock") == WC_ECONNREFUSED,
        "stream ECONNREFUSED missing");
    chk(wc_close(s1) == 0, "close bound dgram");
    chk(vfs_lstat("/tmp/host.sock", &st) == WC_ENOENT, "close removes path");
    wc_close(s2);
    wc_close(s3);
    wc_close(s4);

    /* 2. 10 datagrammes d'affilee sans perte */
    cur_pid = 20;
    int srv = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(srv >= 0 && wc_bind_path(srv, "/tmp/dgram10.sock") == 0, "dgram10 bind");
    cur_pid = 21;
    int cli = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(cli >= 0, "dgram10 client socket");
    for (int i = 0; i < 10; i++) {
        char msg[32];
        snprintf(msg, sizeof msg, "dgram-%d", i);
        long r = wc_sendto_path(cli, "/tmp/dgram10.sock", msg, strlen(msg));
        chk(r == (long)strlen(msg), "dgram10 send");
    }
    cur_pid = 20;
    int got = 0;
    for (int i = 0; i < 10; i++) {
        char buf[64];
        long n = wc_recvfrom(srv, buf, sizeof buf, NULL, NULL);
        if (n <= 0)
            break;
        buf[n] = '\0';
        char want[32];
        snprintf(want, sizeof want, "dgram-%d", i);
        if (strcmp(buf, want) != 0)
            break;
        got++;
    }
    chk(got == 10, "dgram10 received 10 in order");
    chk(wc_recvfrom(srv, (char[64]){0}, 64, NULL, NULL) == WC_EAGAIN,
        "dgram10 queue empty after 10");
    wc_close(cli);
    wc_close(srv);
    chk(vfs_lstat("/tmp/dgram10.sock", &st) == WC_ENOENT, "dgram10 path removed");

    /* 3. lecteur demarre apres l'ecrivain */
    cur_pid = 30;
    int latec = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(wc_sendto_path(latec, "/tmp/late.sock", "late", 4) == WC_ECONNREFUSED,
        "late writer refused before reader");
    cur_pid = 31;
    int lates = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(lates >= 0 && wc_bind_path(lates, "/tmp/late.sock") == 0,
        "late reader binds after writer");
    cur_pid = 30;
    chk(wc_sendto_path(latec, "/tmp/late.sock", "late", 4) == 4,
        "late writer sends after reader");
    cur_pid = 31;
    char lbuf[32];
    long ln = wc_recvfrom(lates, lbuf, sizeof lbuf, NULL, NULL);
    chk(ln == 4 && memcmp(lbuf, "late", 4) == 0, "late reader got message");
    wc_close(latec);
    wc_close(lates);

    /* 4. STREAM : listen/accept, plusieurs messages dans les deux sens */
    cur_pid = 40;
    int ls = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    chk(ls >= 0 && wc_bind_path(ls, "/tmp/stream.sock") == 0, "stream bind");
    chk(wc_listen(ls, 4) == 0, "stream listen");
    chk(wc_accept_ready(ls) == 0, "accept not ready before connect");
    cur_pid = 41;
    int cs = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    chk(cs >= 0 && wc_connect_path(cs, "/tmp/stream.sock") == 0,
        "stream connect");
    cur_pid = 40;
    chk(wc_accept_ready(ls) == 1, "accept ready after connect");
    int ac = wc_accept(ls, NULL);
    chk(ac >= 0, "stream accept");
    cur_pid = 41;
    for (int i = 0; i < 3; i++) {
        char msg[32];
        int n = snprintf(msg, sizeof msg, "c%d", i);
        chk(wc_send(cs, msg, n) == n, "stream client send");
    }
    cur_pid = 40;
    char sbuf[128];
    int sn = 0;
    for (int tries = 0; tries < 100 && sn < 6; tries++) {
        long r = wc_recv(ac, sbuf + sn, (int)sizeof sbuf - sn);
        if (r > 0)
            sn += (int)r;
    }
    chk(sn == 6 && memcmp(sbuf, "c0c1c2", 6) == 0, "stream server got 3 messages");
    for (int i = 0; i < 3; i++) {
        char msg[32];
        int n = snprintf(msg, sizeof msg, "s%d", i);
        chk(wc_send(ac, msg, n) == n, "stream server send");
    }
    cur_pid = 41;
    char cbuf[128];
    int cn = 0;
    for (int tries = 0; tries < 100 && cn < 6; tries++) {
        long r = wc_recv(cs, cbuf + cn, (int)sizeof cbuf - cn);
        if (r > 0)
            cn += (int)r;
    }
    chk(cn == 6 && memcmp(cbuf, "s0s1s2", 6) == 0, "stream client got 3 replies");
    wc_close(cs);
    wc_close(ac);
    cur_pid = 40;
    char eofbuf[8];
    chk(wc_recv(ls, eofbuf, sizeof eofbuf) == WC_ENOTCONN, "stream listener not connected");
    wc_close(ls);
    chk(vfs_lstat("/tmp/stream.sock", &st) == WC_ENOENT, "stream path removed");

    /* 5. socketpair DGRAM + STREAM */
    cur_pid = 50;
    int pair[2];
    chk(wc_socketpair(WC_AF_UNIX, WC_SOCK_DGRAM, 0, pair) == 0, "socketpair dgram");
    chk(wc_send(pair[0], "pair", 4) == 4, "socketpair dgram send");
    char pbuf[16];
    long pn = wc_recv(pair[1], pbuf, sizeof pbuf);
    chk(pn == 4 && memcmp(pbuf, "pair", 4) == 0, "socketpair dgram recv");
    wc_close(pair[0]);
    wc_close(pair[1]);
    chk(wc_socketpair(WC_AF_UNIX, WC_SOCK_STREAM, 0, pair) == 0, "socketpair stream");
    chk(wc_send(pair[1], "abc", 3) == 3, "socketpair stream send");
    pn = wc_recv(pair[0], pbuf, sizeof pbuf);
    chk(pn == 3 && memcmp(pbuf, "abc", 3) == 0, "socketpair stream recv");
    wc_close(pair[0]);
    wc_close(pair[1]);

    /* 6. sortie d'un processus : chemin retire */
    cur_pid = 60;
    int sp = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    chk(sp >= 0 && wc_bind_path(sp, "/tmp/release.sock") == 0, "release bind");
    chk(sockets_release_pid(60) == 1, "release pid closes socket");
    chk(vfs_lstat("/tmp/release.sock", &st) == WC_ENOENT, "release removes path");

    if (fails == 0)
        printf("unix_socket_host_test: ALL OK (%d checks)\n", checks);
    else
        printf("unix_socket_host_test: %d FAILURES (%d checks)\n", fails, checks);
    return fails ? 1 : 0;
}
