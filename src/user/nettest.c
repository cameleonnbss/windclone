/* WindClone — /bin/nettest : client de test reseau reel (0.1.909).
 *
 *   nettest http HOST PORT PATH [OUTFILE]   GET, ecrit le corps, affiche code
 *   nettest head HOST PORT PATH             HEAD, affiche code/taille
 *   nettest telnet HOST PORT USER PASS 'CMD' session telnetd + login + shell
 *   nettest hold HOST PORT SECONDS          garde une connexion ouverte
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "nettool.h"

static long connect_tcp(const char *host, const char *port_s)
{
    uint8_t ip[4];
    if (!nt_parse_ip(host, ip)) {
        ut_err("nettest: bad address\n");
        return -1;
    }
    int port = 0;
    for (int i = 0; port_s[i]; i++) {
        if (port_s[i] < '0' || port_s[i] > '9') {
            ut_err("nettest: bad port\n");
            return -1;
        }
        port = port * 10 + (port_s[i] - '0');
    }
    unsigned ipv = ((unsigned)ip[0] << 24) | ((unsigned)ip[1] << 16) |
                   ((unsigned)ip[2] << 8) | ip[3];
    long s = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (s < 0) {
        ut_err("nettest: socket failed\n");
        return -1;
    }
    long r = wc_connect(s, ipv, (unsigned)port, 5000);
    if (r < 0) {
        wc_sock_close(s);
        ut_err("nettest: connect failed\n");
        return -1;
    }
    return s;
}

static int send_str(long s, const char *str)
{
    unsigned len = (unsigned)wc_strlen(str);
    unsigned off = 0;
    while (off < len) {
        long r = wc_send(s, str + off, len - off, 5000);
        if (r > 0) {
            off += (unsigned)r;
            continue;
        }
        if (r == WC_EAGAIN || r == WC_EINTR)
            continue;
        return -1;
    }
    return 0;
}

static void out_str(const char *s)
{
    wc_write(1, s, wc_strlen(s));
}

static void out_num(unsigned long v)
{
    char d[24];
    int k = 0;
    if (v == 0)
        d[k++] = '0';
    while (v > 0 && k < (int)sizeof d) {
        d[k++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (k > 0) {
        char c = d[--k];
        wc_write(1, &c, 1);
    }
}

static int has_needle(const char *buf, int len, const char *needle)
{
    int nl = (int)wc_strlen(needle);
    if (nl == 0)
        return 1;
    for (int i = 0; i + nl <= len; i++) {
        int k = 0;
        while (k < nl && buf[i + k] == needle[k])
            k++;
        if (k == nl)
            return 1;
    }
    return 0;
}

/* Reads until needle, EOF, or stall. Returns length; sets *eof. */
static int recv_until(long s, char *buf, int cap, const char *needle,
                      int attempts, int *eof)
{
    int len = 0;
    *eof = 0;
    if (cap <= 0)
        return 0;
    for (int a = 0; a < attempts; a++) {
        long r = wc_recv(s, buf + len, cap - 1 - len, 300);
        if (r > 0) {
            len += (int)r;
            buf[len] = '\0';
            if (needle != NULL && has_needle(buf, len, needle))
                return len;
            a = 0;                  /* new bytes: reset stall counter */
            continue;
        }
        if (r == 0) {
            *eof = 1;
            break;
        }
        if (r == WC_EAGAIN)
            continue;
        break;
    }
    buf[len] = '\0';
    return len;
}

static int find_hdr_end(const char *buf, int len)
{
    for (int i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' &&
            buf[i + 2] == '\r' && buf[i + 3] == '\n')
            return i + 4;
    }
    return -1;
}

static int parse_status(const char *buf, int len)
{
    int i = 0;
    while (i < len && buf[i] != ' ')
        i++;
    i++;
    int code = 0, digits = 0;
    while (i < len && buf[i] >= '0' && buf[i] <= '9') {
        code = code * 10 + (buf[i] - '0');
        i++;
        digits++;
    }
    return digits == 3 ? code : -1;
}

static void find_header_value(const char *buf, int hdr_end, const char *name,
                              char *out, int cap)
{
    out[0] = '\0';
    int nl = (int)wc_strlen(name);
    for (int i = 0; i + nl < hdr_end; i++) {
        int k = 0;
        while (k < nl && buf[i + k] == name[k])
            k++;
        if (k != nl)
            continue;
        if (i > 0 && buf[i - 1] != '\n')
            continue;
        int p = i + nl;
        if (p < hdr_end && buf[p] == ':')
            p++;
        while (p < hdr_end && (buf[p] == ' ' || buf[p] == '\t'))
            p++;
        int o = 0;
        while (p < hdr_end && buf[p] != '\r' && buf[p] != '\n' && o < cap - 1)
            out[o++] = buf[p++];
        out[o] = '\0';
        return;
    }
}

static int do_http(const char *host, const char *port, const char *path,
                   const char *outfile, int is_head)
{
    long s = connect_tcp(host, port);
    if (s < 0)
        return 2;
    char req[1200];
    unsigned rn = 0;
    rn = nt_app(req, rn, sizeof req, is_head ? "HEAD " : "GET ");
    rn = nt_app(req, rn, sizeof req, path);
    rn = nt_app(req, rn, sizeof req, " HTTP/1.0\r\nHost: ");
    rn = nt_app(req, rn, sizeof req, host);
    rn = nt_app(req, rn, sizeof req, "\r\nConnection: close\r\n\r\n");
    if (send_str(s, req) != 0) {
        wc_sock_close(s);
        ut_err("nettest: send failed\n");
        return 2;
    }
    static char resp[65536];
    int len = 0;
    for (;;) {
        long r = wc_recv(s, resp + len, (long)sizeof resp - 1 - len, 3000);
        if (r > 0) {
            len += (int)r;
            if (len >= (int)sizeof resp - 1)
                break;
            continue;
        }
        if (r == 0)
            break;
        if (r == WC_EAGAIN || r == WC_EINTR)
            continue;
        break;
    }
    wc_sock_close(s);
    resp[len] = '\0';
    int code = parse_status(resp, len);
    int hend = find_hdr_end(resp, len);
    char ctype[80];
    ctype[0] = '\0';
    char clen[32];
    clen[0] = '\0';
    if (hend > 0) {
        find_header_value(resp, hend, "Content-Type", ctype, (int)sizeof ctype);
        find_header_value(resp, hend, "Content-Length", clen, (int)sizeof clen);
    }
    int body_off = hend > 0 ? hend : len;
    int body_len = hend > 0 ? len - hend : 0;
    if (code < 0) {
        ut_err("nettest: invalid response\n");
        return 2;
    }
    if (!is_head && outfile != NULL) {
        long f = wc_open_flags(outfile, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (f < 0) {
            ut_err("nettest: cannot write output\n");
            return 2;
        }
        int off = 0;
        while (off < body_len) {
            long w = wc_write(f, resp + body_off + off, (unsigned long)(body_len - off));
            if (w <= 0)
                break;
            off += (int)w;
        }
        wc_close(f);
    }
    out_str("nettest: ");
    out_str(is_head ? "head" : "http");
    out_str(" code=");
    out_num((unsigned long)code);
    out_str(" bytes=");
    out_num((unsigned long)body_len);
    out_str(" length=");
    out_str(clen[0] ? clen : "-");
    out_str(" type=");
    out_str(ctype[0] ? ctype : "-");
    out_str("\n");
    return 0;
}

static int do_telnet(const char *host, const char *port, const char *user,
                     const char *pass, const char *cmd)
{
    long s = connect_tcp(host, port);
    if (s < 0)
        return 2;
    static char buf[32768];
    int eof = 0;
    int n = recv_until(s, buf, (int)sizeof buf, "login: ", 30, &eof);
    out_str(buf);
    if (n <= 0 || eof) {
        wc_sock_close(s);
        ut_err("nettest: no login prompt\n");
        return 1;
    }
    char line[256];
    unsigned ln = nt_app(line, 0, sizeof line, user);
    ln = nt_app(line, ln, sizeof line, "\n");
    wc_send(s, line, (long)ln, 5000);
    n = recv_until(s, buf, (int)sizeof buf, "Password: ", 30, &eof);
    out_str(buf);
    ln = nt_app(line, 0, sizeof line, pass);
    ln = nt_app(line, ln, sizeof line, "\n");
    wc_send(s, line, (long)ln, 5000);
    n = recv_until(s, buf, (int)sizeof buf, NULL, 6, &eof);
    out_str(buf);
    if (has_needle(buf, n, "Login incorrect")) {
        wc_sock_close(s);
        return 1;
    }
    /* commande shell puis sortie */
    ln = nt_app(line, 0, sizeof line, cmd);
    ln = nt_app(line, ln, sizeof line, "\n");
    wc_send(s, line, (long)ln, 5000);
    n = recv_until(s, buf, (int)sizeof buf, NULL, 10, &eof);
    out_str(buf);
    wc_sock_close(s);
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        ut_err("usage: nettest http|head|telnet|hold ...\n");
        wc_exit(2);
    }
    if (wc_streq(argv[1], "http") || wc_streq(argv[1], "HEAD") ||
        wc_streq(argv[1], "head")) {
        if (argc < 5) {
            ut_err("usage: nettest http HOST PORT PATH [OUTFILE]\n");
            wc_exit(2);
        }
        int is_head = wc_streq(argv[1], "HEAD") || wc_streq(argv[1], "head");
        int rc = do_http(argv[2], argv[3], argv[4],
                         argc > 5 ? argv[5] : NULL, is_head);
        wc_exit(rc);
    }
    if (wc_streq(argv[1], "telnet")) {
        if (argc < 7) {
            ut_err("usage: nettest telnet HOST PORT USER PASS CMD\n");
            wc_exit(2);
        }
        int rc = do_telnet(argv[2], argv[3], argv[4], argv[5], argv[6]);
        wc_exit(rc);
    }
    if (wc_streq(argv[1], "hold")) {
        if (argc < 5) {
            ut_err("usage: nettest hold HOST PORT SECONDS\n");
            wc_exit(2);
        }
        long s = connect_tcp(argv[2], argv[3]);
        if (s < 0)
            wc_exit(2);
        int secs = 0;
        for (int i = 0; argv[4][i]; i++)
            if (argv[4][i] >= '0' && argv[4][i] <= '9')
                secs = secs * 10 + (argv[4][i] - '0');
        out_str("nettest: hold connected\n");
        for (int i = 0; i < secs * 10; i++)
            wc_sleep(100);
        wc_sock_close(s);
        out_str("nettest: hold closed\n");
        wc_exit(0);
    }
    ut_err("nettest: unknown command\n");
    wc_exit(2);
}
