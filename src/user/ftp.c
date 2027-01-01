/* WindClone — /bin/ftp : client FTP (0.1.911).
 *
 * Mode automatique / script :
 *   ftp [-u USER] [-w PASS] [-P PORT] HOST get DISTANT [LOCAL]
 *   ftp [-u USER] [-w PASS] [-P PORT] HOST put LOCAL [DISTANT]
 *   ftp [-u USER] [-w PASS] [-P PORT] HOST ls [CHEMIN]
 *   ftp [-u USER] [-w PASS] [-P PORT] HOST -c "open 127.0.0.1 21; ..."
 *   printf 'open hote 21\nget ...\nbye\n' | ftp -u USER -w PASS
 * Commandes : open, user, pass, login, get, put, ls, pwd, cd, delete, mkdir,
 * rmdir, binary, ascii, quote, bye.  Aucune libc.  SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "nettool.h"

#define FT_CMD_MAX 1024

struct ftpconn {
    long ctl;
    int connected;
    int logged;
    int binary;
    char host[64];
    int port;
    char user[64];
    char pass[96];
    char rbuf[2048];
    int rlen;
    int rpos;
};

static void err_s(const char *s)
{
    ut_err("ftp: ");
    ut_err(s);
    ut_err("\n");
}

static void copy_s(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return;
    while (src && src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int all_digits(const char *s)
{
    if (!s || !s[0])
        return 0;
    for (int i = 0; s[i]; i++)
        if (s[i] < '0' || s[i] > '9')
            return 0;
    return 1;
}

static int parse_port_s(const char *s)
{
    int v = 0;
    if (!all_digits(s))
        return 0;
    for (int i = 0; s[i]; i++)
        v = v * 10 + (s[i] - '0');
    if (v > 0 && v < 65536)
        return v;
    return 0;
}

static long send_all(long fd, const char *buf, long len)
{
    long off = 0;
    while (off < len) {
        long r = wc_send(fd, buf + off, len - off, 10000);
        if (r > 0) {
            off += r;
            continue;
        }
        if (r == WC_EINTR || r == WC_EAGAIN)
            continue;
        return -1;
    }
    return 0;
}

static int ctl_readline(struct ftpconn *c, char *out, int cap)
{
    int n = 0;
    for (;;) {
        char ch;
        if (c->rpos >= c->rlen) {
            long r = wc_recv(c->ctl, c->rbuf, sizeof c->rbuf, 15000);
            if (r <= 0) {
                if (r == WC_EAGAIN || r == WC_EINTR)
                    continue;
                return -1;
            }
            c->rlen = (int)r;
            c->rpos = 0;
        }
        ch = c->rbuf[c->rpos++];
        if (ch == '\n')
            break;
        if (ch == '\r')
            continue;
        if (n < cap - 1)
            out[n++] = ch;
    }
    out[n] = '\0';
    return n;
}

static void print_reply(const char *text)
{
    for (const char *p = text; *p; p++) {
        if (*p == '\n')
            wc_write(1, "\r\n", 2);
        else
            wc_write(1, p, 1);
    }
}

/* Lit une reponse complete (une ou plusieurs lignes).  Retourne le code a
 * trois chiffres, ou -1. */
static int read_reply(struct ftpconn *c, char *text, int tcap, int show)
{
    char line[512];
    int n = ctl_readline(c, line, (int)sizeof line);
    if (n < 3)
        return -1;
    int code = 0;
    for (int i = 0; i < 3; i++) {
        if (line[i] < '0' || line[i] > '9')
            return -1;
        code = code * 10 + (line[i] - '0');
    }
    int multi = line[3] == '-';
    int tn = 0;
    if (tcap > 0) {
        int k = 0;
        while (line[k] && tn < tcap - 2)
            text[tn++] = line[k++];
        text[tn++] = '\n';
        text[tn] = '\0';
    }
    while (multi) {
        n = ctl_readline(c, line, (int)sizeof line);
        if (n < 0)
            return -1;
        if (tcap > 0) {
            int k = 0;
            while (line[k] && tn < tcap - 2)
                text[tn++] = line[k++];
            text[tn++] = '\n';
            text[tn] = '\0';
        }
        if (line[0] - '0' == code / 100 &&
            line[1] - '0' == (code / 10) % 10 &&
            line[2] - '0' == code % 10 && line[3] != '-')
            multi = 0;
    }
    if (show && text && tcap > 0)
        print_reply(text);
    return code;
}

static int send_cmd(struct ftpconn *c, const char *cmd, const char *arg)
{
    char b[FT_CMD_MAX];
    int n = 0;
    while (*cmd && n < (int)sizeof b - 4)
        b[n++] = *cmd++;
    if (arg && arg[0]) {
        if (n < (int)sizeof b - 4)
            b[n++] = ' ';
        while (*arg && n < (int)sizeof b - 3)
            b[n++] = *arg++;
    }
    b[n++] = '\r';
    b[n++] = '\n';
    return send_all(c->ctl, b, n) < 0 ? -1 : 0;
}

static int close_ctl(struct ftpconn *c)
{
    if (c->connected && c->ctl >= 0)
        wc_sock_close(c->ctl);
    c->ctl = -1;
    c->connected = 0;
    c->logged = 0;
    c->rlen = 0;
    c->rpos = 0;
    return 0;
}

static int connect_ctl(struct ftpconn *c, const char *host, int port)
{
    uint8_t ip[4];
    if (!nt_parse_ip(host, ip)) {
        if (wc_streq(host, "localhost")) {
            ip[0] = 127; ip[1] = 0; ip[2] = 0; ip[3] = 1;
        } else {
            ut_err("ftp: cannot resolve host\n");
            return -1;
        }
    }
    long s = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (s < 0) {
        ut_err("ftp: socket failed\n");
        return -1;
    }
    unsigned ipv = ((unsigned)ip[0] << 24) | ((unsigned)ip[1] << 16) |
                   ((unsigned)ip[2] << 8) | ip[3];
    if (wc_connect(s, ipv, (unsigned)port, 10000) != 0) {
        wc_sock_close(s);
        ut_err("ftp: connection failed\n");
        return -1;
    }
    c->ctl = s;
    c->connected = 1;
    c->logged = 0;
    c->rlen = 0;
    c->rpos = 0;
    char text[512];
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 220) {
        close_ctl(c);
        return -1;
    }
    copy_s(c->host, (int)sizeof c->host, host);
    c->port = port;
    return 0;
}

static int login_ctl(struct ftpconn *c, const char *user, const char *pass)
{
    if (user == NULL || user[0] == '\0')
        user = "anonymous";
    if (pass == NULL || pass[0] == '\0') {
        if (wc_streq(user, "anonymous") || wc_streq(user, "ftp"))
            pass = "anonymous@";
    }
    copy_s(c->user, (int)sizeof c->user, user);
    copy_s(c->pass, (int)sizeof c->pass, pass ? pass : "");
    char text[512];
    if (send_cmd(c, "USER", user) < 0)
        return -1;
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code == 331) {
        if (send_cmd(c, "PASS", c->pass) < 0)
            return -1;
        code = read_reply(c, text, (int)sizeof text, 1);
    }
    if (code != 230 && code != 202) {
        ut_err("ftp: login failed\n");
        return -1;
    }
    c->logged = 1;
    return 0;
}

static int open_ctl(struct ftpconn *c, const char *host, int port,
                    const char *user, const char *pass)
{
    if (c->connected)
        close_ctl(c);
    if (port <= 0)
        port = 21;
    if (connect_ctl(c, host, port) != 0)
        return -1;
    if (login_ctl(c, user, pass) != 0) {
        close_ctl(c);
        return -1;
    }
    return 0;
}

/* --- mode passif -------------------------------------------------------- */

static int parse_pasv(const char *text, uint32_t *ip, uint16_t *port)
{
    const char *p = text;
    while (*p && *p != '(')
        p++;
    if (*p != '(')
        return -1;
    p++;
    unsigned v[6];
    for (int i = 0; i < 6; i++) {
        unsigned x = 0;
        int any = 0;
        while (*p >= '0' && *p <= '9') {
            x = x * 10u + (unsigned)(*p - '0');
            p++;
            any = 1;
        }
        if (!any || x > 255)
            return -1;
        v[i] = x;
        if (i < 5) {
            if (*p != ',')
                return -1;
            p++;
        }
    }
    *ip = ((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) |
          ((uint32_t)v[2] << 8) | (uint32_t)v[3];
    *port = (uint16_t)(v[4] * 256u + v[5]);
    return 0;
}

static int parse_epsv(const char *text, uint16_t *port)
{
    const char *p = text;
    while (*p && !(p[0] == '(' && p[1] == '|' && p[2] == '|' && p[3] == '|'))
        p++;
    if (!*p)
        return -1;
    p += 4;
    unsigned x = 0;
    int any = 0;
    while (*p >= '0' && *p <= '9') {
        x = x * 10u + (unsigned)(*p - '0');
        p++;
        any = 1;
    }
    if (!any || x == 0 || x > 65535 || *p != '|')
        return -1;
    *port = (uint16_t)x;
    return 0;
}

static long data_connect_ctl(struct ftpconn *c, uint16_t *used_port)
{
    char text[512];
    if (send_cmd(c, "PASV", NULL) < 0)
        return -1;
    int code = read_reply(c, text, (int)sizeof text, 0);
    uint32_t ip = 0;
    uint16_t port = 0;
    if (code != 227 || parse_pasv(text, &ip, &port) != 0) {
        if (send_cmd(c, "EPSV", NULL) < 0)
            return -1;
        code = read_reply(c, text, (int)sizeof text, 0);
        if (code != 229 || parse_epsv(text, &port) != 0) {
            ut_err("ftp: PASV failed\n");
            return -1;
        }
        ip = (127u << 24) | 1u;
    }
    long d = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (d < 0)
        return -1;
    if (wc_connect(d, ip, (unsigned)port, 10000) != 0) {
        wc_sock_close(d);
        ut_err("ftp: data connection failed\n");
        return -1;
    }
    if (used_port)
        *used_port = port;
    return d;
}

static const char *base_name(const char *path)
{
    const char *b = path;
    for (int i = 0; path[i]; i++)
        if (path[i] == '/')
            b = path + i + 1;
    return b[0] ? b : path;
}

static int recv_to_file(long d, const char *local)
{
    long f = wc_open_flags(local, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (f < 0) {
        ut_err("ftp: cannot create local file\n");
        return -1;
    }
    char buf[2048];
    int ok = 1;
    for (;;) {
        long r = wc_recv(d, buf, sizeof buf, 10000);
        if (r == 0)
            break;
        if (r < 0) {
            if (r == WC_EAGAIN || r == WC_EINTR)
                continue;
            ok = 0;
            break;
        }
        int off = 0;
        while (off < (int)r) {
            long w = wc_write(f, buf + off, (unsigned long)((int)r - off));
            if (w <= 0) {
                ok = 0;
                break;
            }
            off += (int)w;
        }
        if (!ok)
            break;
    }
    wc_close(f);
    return ok ? 0 : -1;
}

static int cmd_get(struct ftpconn *c, const char *remote, const char *local)
{
    if (!c->connected || !c->logged) {
        err_s("not connected");
        return 1;
    }
    if (!remote || !remote[0]) {
        err_s("get needs a remote file");
        return 1;
    }
    char text[512];
    if (send_cmd(c, "TYPE", "I") < 0)
        return 1;
    (void)read_reply(c, text, (int)sizeof text, 0);
    if (!local || !local[0])
        local = base_name(remote);
    long d = data_connect_ctl(c, NULL);
    if (d < 0)
        return 1;
    if (send_cmd(c, "RETR", remote) < 0) {
        wc_sock_close(d);
        return 1;
    }
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 150 && code != 125) {
        wc_sock_close(d);
        return 1;
    }
    int ok = recv_to_file(d, local);
    wc_sock_close(d);
    code = read_reply(c, text, (int)sizeof text, 1);
    if (ok != 0)
        return 1;
    if (code != 226 && code != 250)
        return 1;
    return 0;
}

static int send_file_to_data(long d, long f)
{
    char buf[2048];
    for (;;) {
        long r = wc_read(f, buf, sizeof buf);
        if (r < 0)
            return -1;
        if (r == 0)
            return 0;
        if (send_all(d, buf, r) < 0)
            return -1;
    }
}

static int cmd_put(struct ftpconn *c, const char *local, const char *remote)
{
    if (!c->connected || !c->logged) {
        err_s("not connected");
        return 1;
    }
    if (!local || !local[0]) {
        err_s("put needs a local file");
        return 1;
    }
    long f = wc_open(local);
    if (f < 0) {
        ut_err("ftp: cannot open local file\n");
        return 1;
    }
    if (!remote || !remote[0])
        remote = base_name(local);
    char text[512];
    if (send_cmd(c, "TYPE", "I") < 0) {
        wc_close(f);
        return 1;
    }
    (void)read_reply(c, text, (int)sizeof text, 0);
    long d = data_connect_ctl(c, NULL);
    if (d < 0) {
        wc_close(f);
        return 1;
    }
    if (send_cmd(c, "STOR", remote) < 0) {
        wc_sock_close(d);
        wc_close(f);
        return 1;
    }
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 150 && code != 125) {
        wc_sock_close(d);
        wc_close(f);
        return 1;
    }
    int ok = send_file_to_data(d, f);
    wc_close(f);
    wc_sock_close(d);
    code = read_reply(c, text, (int)sizeof text, 1);
    if (ok != 0 || (code != 226 && code != 250))
        return 1;
    return 0;
}

static int cmd_ls(struct ftpconn *c, const char *path)
{
    if (!c->connected || !c->logged) {
        err_s("not connected");
        return 1;
    }
    char text[512];
    if (send_cmd(c, "TYPE", "A") < 0)
        return 1;
    (void)read_reply(c, text, (int)sizeof text, 0);
    long d = data_connect_ctl(c, NULL);
    if (d < 0)
        return 1;
    if (send_cmd(c, "LIST", path && path[0] ? path : NULL) < 0) {
        wc_sock_close(d);
        return 1;
    }
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 150 && code != 125) {
        wc_sock_close(d);
        return 1;
    }
    char buf[2048];
    for (;;) {
        long r = wc_recv(d, buf, sizeof buf, 10000);
        if (r == 0)
            break;
        if (r < 0) {
            if (r == WC_EAGAIN || r == WC_EINTR)
                continue;
            break;
        }
        wc_write(1, buf, (unsigned long)r);
    }
    wc_sock_close(d);
    code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 226 && code != 250)
        return 1;
    return 0;
}

static int simple_cmd(struct ftpconn *c, const char *cmd, const char *arg,
                      int ok1, int ok2)
{
    if (!c->connected) {
        err_s("not connected");
        return 1;
    }
    char text[512];
    if (send_cmd(c, cmd, arg) < 0)
        return 1;
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code == ok1 || (ok2 != 0 && code == ok2))
        return 0;
    return 1;
}

static int cmd_user(struct ftpconn *c, const char *arg)
{
    if (!arg || !arg[0]) {
        err_s("user needs a name");
        return 1;
    }
    copy_s(c->user, (int)sizeof c->user, arg);
    if (!c->connected)
        return 0;
    c->logged = 0;
    char text[512];
    if (send_cmd(c, "USER", arg) < 0)
        return 1;
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code == 230)
        c->logged = 1;
    return (code == 331 || code == 230) ? 0 : 1;
}

static int cmd_pass(struct ftpconn *c, const char *arg)
{
    if (arg)
        copy_s(c->pass, (int)sizeof c->pass, arg);
    if (!c->connected) {
        err_s("not connected");
        return 1;
    }
    char text[512];
    if (send_cmd(c, "PASS", c->pass) < 0)
        return 1;
    int code = read_reply(c, text, (int)sizeof text, 1);
    if (code != 230 && code != 202)
        return 1;
    c->logged = 1;
    return 0;
}

static int cmd_login(struct ftpconn *c, const char *user, const char *pass)
{
    if (!c->connected) {
        err_s("not connected");
        return 1;
    }
    if (user)
        copy_s(c->user, (int)sizeof c->user, user);
    if (pass)
        copy_s(c->pass, (int)sizeof c->pass, pass);
    return login_ctl(c, c->user, c->pass) == 0 ? 0 : 1;
}

static int cmd_open(struct ftpconn *c, const char *host, int port,
                    const char *user, const char *pass)
{
    if (!host || !host[0]) {
        err_s("open needs a host");
        return 1;
    }
    const char *u = user ? user : (c->user[0] ? c->user : NULL);
    const char *p = pass ? pass : (c->pass[0] ? c->pass : NULL);
    return open_ctl(c, host, port, u, p) == 0 ? 0 : 1;
}

static int cmd_bye(struct ftpconn *c)
{
    if (c->connected) {
        char text[256];
        (void)send_cmd(c, "QUIT", NULL);
        (void)read_reply(c, text, (int)sizeof text, 1);
        close_ctl(c);
    }
    return 0;
}

/* --- interpretation des commandes --------------------------------------- */

static int is_cmd_name(const char *s)
{
    static const char *names[] = { "open", "user", "pass", "login", "get",
        "put", "ls", "pwd", "cd", "delete", "mkdir", "rmdir", "binary",
        "ascii", "quote", "bye", "quit", "close", NULL };
    for (int i = 0; names[i]; i++)
        if (wc_streq(s, names[i]))
            return 1;
    return 0;
}

static int tokenize(char *line, char **tok, int max)
{
    int n = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            p++;
        if (!*p)
            break;
        if (n >= max)
            break;
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        if (*p)
            *p++ = '\0';
    }
    return n;
}

static int run_tokens(struct ftpconn *c, char **tok, int nt,
                      const char *cfg_user, const char *cfg_pass, int cfg_port)
{
    int rc = 0;
    int i = 0;
    while (i < nt) {
        const char *cmd = tok[i++];
        if (wc_streq(cmd, "open")) {
            const char *host = NULL;
            int port = cfg_port > 0 ? cfg_port : 21;
            if (i < nt && !is_cmd_name(tok[i]))
                host = tok[i++];
            if (i < nt && all_digits(tok[i])) {
                int p = parse_port_s(tok[i]);
                if (p > 0) {
                    port = p;
                    i++;
                }
            }
            rc |= cmd_open(c, host, port, cfg_user, cfg_pass);
        } else if (wc_streq(cmd, "user")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_user(c, a);
        } else if (wc_streq(cmd, "pass")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_pass(c, a);
        } else if (wc_streq(cmd, "login")) {
            const char *u = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            const char *p = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_login(c, u, p);
        } else if (wc_streq(cmd, "get")) {
            const char *r = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            const char *l = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_get(c, r, l);
        } else if (wc_streq(cmd, "put")) {
            const char *l = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            const char *r = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_put(c, l, r);
        } else if (wc_streq(cmd, "ls")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= cmd_ls(c, a);
        } else if (wc_streq(cmd, "pwd")) {
            rc |= simple_cmd(c, "PWD", NULL, 257, 0);
        } else if (wc_streq(cmd, "cd")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= simple_cmd(c, "CWD", a, 250, 0);
        } else if (wc_streq(cmd, "delete")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= simple_cmd(c, "DELE", a, 250, 0);
        } else if (wc_streq(cmd, "mkdir")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= simple_cmd(c, "MKD", a, 257, 250);
        } else if (wc_streq(cmd, "rmdir")) {
            const char *a = (i < nt && !is_cmd_name(tok[i])) ? tok[i++] : NULL;
            rc |= simple_cmd(c, "RMD", a, 250, 0);
        } else if (wc_streq(cmd, "binary")) {
            c->binary = 1;
            rc |= simple_cmd(c, "TYPE", "I", 200, 0);
        } else if (wc_streq(cmd, "ascii")) {
            c->binary = 0;
            rc |= simple_cmd(c, "TYPE", "A", 200, 0);
        } else if (wc_streq(cmd, "quote")) {
            if (i < nt && !is_cmd_name(tok[i])) {
                char text[512];
                if (send_cmd(c, tok[i++], NULL) < 0)
                    rc |= 1;
                else {
                    (void)read_reply(c, text, (int)sizeof text, 1);
                }
            } else {
                err_s("quote needs a command");
                rc |= 1;
            }
        } else if (wc_streq(cmd, "bye") || wc_streq(cmd, "quit")) {
            rc |= cmd_bye(c);
        } else if (wc_streq(cmd, "close")) {
            close_ctl(c);
        } else {
            err_s("unknown command");
            rc |= 1;
        }
    }
    return rc;
}

static int run_line(struct ftpconn *c, char *line, const char *user,
                    const char *pass, int port)
{
    char *tok[32];
    int nt = tokenize(line, tok, 32);
    if (nt == 0)
        return 0;
    return run_tokens(c, tok, nt, user, pass, port);
}

static int run_script(struct ftpconn *c, const char *script, const char *user,
                      const char *pass, int port)
{
    char buf[4096];
    copy_s(buf, (int)sizeof buf, script);
    int rc = 0;
    char *p = buf;
    while (*p) {
        char *start = p;
        while (*p && *p != ';' && *p != '\n')
            p++;
        if (*p)
            *p++ = '\0';
        rc |= run_line(c, start, user, pass, port);
    }
    return rc;
}

static int run_stdin(struct ftpconn *c, const char *user, const char *pass,
                     int port)
{
    int rc = 0;
    char line[1024];
    int n = 0;
    for (;;) {
        char ch;
        long r = wc_read(0, &ch, 1);
        if (r == 0)
            break;
        if (r < 0)
            break;
        if (ch == '\n') {
            line[n] = '\0';
            rc |= run_line(c, line, user, pass, port);
            n = 0;
            continue;
        }
        if (ch == '\r')
            continue;
        if (n < (int)sizeof line - 1)
            line[n++] = ch;
    }
    if (n > 0) {
        line[n] = '\0';
        rc |= run_line(c, line, user, pass, port);
    }
    return rc;
}

void _start(int argc, char **argv)
{
    const char *user = NULL;
    const char *pass = NULL;
    const char *script = NULL;
    int port = 0;
    char *words[64];
    int nw = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-u") || wc_streq(a, "--user")) {
            if (i + 1 < argc)
                user = argv[++i];
        } else if (wc_streq(a, "-w") || wc_streq(a, "--pass") ||
                   wc_streq(a, "--password")) {
            if (i + 1 < argc)
                pass = argv[++i];
        } else if (wc_streq(a, "-P") || wc_streq(a, "--port") ||
                   wc_streq(a, "-p")) {
            if (i + 1 < argc) {
                int p = parse_port_s(argv[++i]);
                if (p > 0)
                    port = p;
            }
        } else if (wc_streq(a, "-c") || wc_streq(a, "--command")) {
            if (i + 1 < argc)
                script = argv[++i];
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: ftp [-u USER] [-w PASS] [-P PORT] [HOST] [CMD...]\n"
                   "       ftp HOST PORT get REMOTE [LOCAL] | put LOCAL [REMOTE]\n"
                   "       ftp HOST ls [PATH] | ftp HOST -c \"get R L; put L R; bye\"\n");
            wc_exit(0);
        } else {
            if (nw < (int)(sizeof words / sizeof words[0]))
                words[nw++] = argv[i];
        }
    }
    struct ftpconn c;
    c.ctl = -1;
    c.connected = 0;
    c.logged = 0;
    c.binary = 1;
    c.host[0] = '\0';
    c.port = 0;
    c.user[0] = '\0';
    c.pass[0] = '\0';
    c.rlen = 0;
    c.rpos = 0;
    if (user)
        copy_s(c.user, (int)sizeof c.user, user);
    if (pass)
        copy_s(c.pass, (int)sizeof c.pass, pass);

    int rc = 0;
    if (nw == 0) {
        if (script)
            rc |= run_script(&c, script, user, pass, port);
        else
            rc |= run_stdin(&c, user, pass, port);
    } else if (is_cmd_name(words[0])) {
        rc |= run_tokens(&c, words, nw, user, pass, port);
        if (script)
            rc |= run_script(&c, script, user, pass, port);
    } else {
        const char *host = words[0];
        int idx = 1;
        if (idx < nw && all_digits(words[idx])) {
            int p = parse_port_s(words[idx]);
            if (p > 0) {
                port = p;
                idx++;
            }
        }
        if (open_ctl(&c, host, port > 0 ? port : 21, user, pass) != 0)
            wc_exit(1);
        if (script)
            rc |= run_script(&c, script, user, pass, port > 0 ? port : 21);
        if (idx < nw)
            rc |= run_tokens(&c, words + idx, nw - idx, user, pass,
                             port > 0 ? port : 21);
        if (!script && idx >= nw)
            rc |= run_stdin(&c, user, pass, port > 0 ? port : 21);
    }
    if (c.connected)
        (void)cmd_bye(&c);
    wc_exit(rc ? 1 : 0);
}
