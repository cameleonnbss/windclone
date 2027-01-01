/* WindClone — /bin/inetd : super-serveur sur /etc/inetd.conf (0.1.909).
 *
 *   inetd [-c FILE]     lit le fichier (defaut /etc/inetd.conf)
 *
 * Format d'une ligne : port protocole attente utilisateur programme arguments
 * (protocole tcp/stream ; les lignes vide ou # sont ignorees).  Le demon
 * ecoute tous les ports declares, accepte les connexions et lance le programme
 * associe avec le socket en stdin, stdout et stderr.  SPDX-License-Identifier: MIT
 */
#include "utools.h"

#define INETD_MAX_SVC 16
#define INETD_MAX_ARGS 10
#define INETD_ARG_LEN 128

struct inetd_svc {
    int port;
    int wait_mode;
    char user[32];
    char prog[INETD_ARG_LEN];
    char args[INETD_MAX_ARGS][INETD_ARG_LEN];
    int nargs;
    long fd;
};

static struct inetd_svc services[INETD_MAX_SVC];
static int nservices;

static int parse_num(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    int v = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (s[i] - '0');
        if (v > 65535)
            return -1;
    }
    return v;
}

static int parse_port_field(const char *s)
{
    int n = parse_num(s);
    if (n > 0)
        return n;
    if (wc_streq(s, "echo")) return 7;
    if (wc_streq(s, "discard")) return 9;
    if (wc_streq(s, "daytime")) return 13;
    if (wc_streq(s, "ftp")) return 21;
    if (wc_streq(s, "telnet")) return 23;
    if (wc_streq(s, "smtp")) return 25;
    if (wc_streq(s, "http") || wc_streq(s, "www")) return 80;
    if (wc_streq(s, "pop3")) return 110;
    if (wc_streq(s, "https")) return 443;
    if (wc_streq(s, "http-alt")) return 8080;
    return -1;
}

static int is_tcp_proto(const char *s)
{
    return wc_streq(s, "tcp") || wc_streq(s, "tcp4") ||
           wc_streq(s, "stream");
}

static void copy_tok(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void parse_line(char *line)
{
    int in_comment = 0;
    for (int i = 0; line[i]; i++) {
        if (line[i] == '#') {
            line[i] = '\0';
            in_comment = 1;
            break;
        }
    }
    (void)in_comment;
    char *tok[24];
    int nt = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            p++;
        if (!*p)
            break;
        if (nt >= 24)
            break;
        tok[nt++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        if (*p)
            *p++ = '\0';
    }
    if (nt < 5)
        return;
    if (nservices >= INETD_MAX_SVC)
        return;
    if (!is_tcp_proto(tok[1]))
        return;
    int port = parse_port_field(tok[0]);
    if (port <= 0)
        return;
    struct inetd_svc *s = &services[nservices];
    s->port = port;
    s->wait_mode = wc_streq(tok[2], "wait");
    copy_tok(s->user, (int)sizeof s->user, tok[3]);
    copy_tok(s->prog, (int)sizeof s->prog, tok[4]);
    if (s->prog[0] != '/') {
        char tmp[INETD_ARG_LEN];
        copy_tok(tmp, (int)sizeof tmp, "/bin/");
        unsigned a = (unsigned)wc_strlen(tmp);
        int b = 0;
        while (s->prog[b] && a + 1 < (unsigned)sizeof tmp) {
            tmp[a++] = s->prog[b++];
        }
        tmp[a] = '\0';
        copy_tok(s->prog, (int)sizeof s->prog, tmp);
    }
    s->nargs = 0;
    copy_tok(s->args[s->nargs++], INETD_ARG_LEN, s->prog);
    for (int i = 5; i < nt && s->nargs < INETD_MAX_ARGS; i++)
        copy_tok(s->args[s->nargs++], INETD_ARG_LEN, tok[i]);
    s->nargs = s->nargs < INETD_MAX_ARGS ? s->nargs : INETD_MAX_ARGS - 1;
    s->args[s->nargs][0] = '\0';
    s->fd = -1;
    nservices++;
}

static int load_config(const char *path)
{
    static char buf[8192];
    long n = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (n < 0)
        return -1;
    buf[n] = '\0';
    long start = 0;
    for (long i = 0; i <= n; i++) {
        if (buf[i] == '\n' || buf[i] == '\0') {
            char saved = buf[i];
            buf[i] = '\0';
            if (i > start)
                parse_line(buf + start);
            buf[i] = saved;
            start = i + 1;
        }
    }
    return 0;
}

static void close_all_listeners_except(long keep)
{
    for (int i = 0; i < nservices; i++) {
        if (services[i].fd >= 0 && services[i].fd != keep) {
            wc_sock_close(services[i].fd);
            services[i].fd = -1;
        }
    }
}

static int drop_to_user(const char *name)
{
    if (name == NULL || name[0] == '\0' || wc_streq(name, "root"))
        return 0;
    static char buf[4096];
    long n = ut_read_file("/etc/passwd", buf, (int)sizeof buf - 1);
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        long ll = e - p;
        char line[256];
        if (ll > 0 && ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = buf[p + k];
            line[ll] = '\0';
            char *fld[8];
            int nf = 0;
            char *q = line;
            while (nf < 8) {
                fld[nf++] = q;
                while (*q && *q != ':')
                    q++;
                if (!*q)
                    break;
                *q++ = '\0';
            }
            if (nf >= 4 && wc_streq(fld[0], name)) {
                int gid = parse_num(fld[3]);
                int uid = parse_num(fld[2]);
                if (uid < 0 || gid < 0)
                    return -1;
                if (wc_setgid(gid) != 0)
                    return -1;
                if (wc_setuid(uid) != 0)
                    return -1;
                return 0;
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    return -1;
}

static void launch(int idx, long conn)
{
    struct inetd_svc *s = &services[idx];
    close_all_listeners_except(-1);
    wc_dup2(conn, 0);
    wc_dup2(conn, 1);
    wc_dup2(conn, 2);
    if (conn > 2)
        wc_sock_close(conn);
    if (drop_to_user(s->user) != 0) {
        ut_err("inetd: unknown user ");
        ut_err(s->user);
        ut_err("\n");
        wc_exit(127);
    }
    char *argv[INETD_MAX_ARGS + 1];
    for (int i = 0; i < s->nargs; i++)
        argv[i] = s->args[i];
    argv[s->nargs] = 0;
    char *envp[2];
    envp[0] = (char *)"PATH=/bin:/usr/bin";
    envp[1] = 0;
    (void)wc_exec(s->prog, s->nargs, argv, envp);
    ut_err("inetd: cannot exec ");
    ut_err(s->prog);
    ut_err("\n");
    wc_exit(127);
}

void _start(int argc, char **argv)
{
    const char *conf = "/etc/inetd.conf";
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-c") || wc_streq(argv[i], "--config")) {
            if (i + 1 < argc)
                conf = argv[++i];
        } else if (wc_streq(argv[i], "-h") || wc_streq(argv[i], "--help")) {
            ut_err("usage: inetd [-c /etc/inetd.conf]\n");
            wc_exit(0);
        } else if (wc_streq(argv[i], "-d")) {
            /* mode diagnostic accepte, le demon reste au premier plan */
        } else {
            ut_err("inetd: unknown option\n");
            wc_exit(2);
        }
    }
    if (load_config(conf) != 0) {
        ut_err("inetd: cannot read ");
        ut_err(conf);
        ut_err("\n");
        wc_exit(1);
    }
    if (nservices == 0) {
        ut_err("inetd: no tcp service in ");
        ut_err(conf);
        ut_err("\n");
        wc_exit(1);
    }
    int bound = 0;
    for (int i = 0; i < nservices; i++) {
        struct inetd_svc *s = &services[i];
        long fd = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
        if (fd < 0)
            continue;
        if (wc_bind(fd, s->port) != 0 || wc_listen(fd, 8) != 0) {
            wc_sock_close(fd);
            continue;
        }
        s->fd = fd;
        bound++;
    }
    if (bound == 0) {
        ut_err("inetd: cannot listen on any configured port\n");
        wc_exit(1);
    }
    for (;;) {
        for (int i = 0; i < nservices; i++) {
            struct inetd_svc *s = &services[i];
            if (s->fd < 0)
                continue;
            long c = wc_accept(s->fd, 0, 20);
            if (c == WC_EAGAIN || c == WC_EINTR)
                continue;
            if (c < 0)
                continue;
            long pid = wc_fork();
            if (pid == 0) {
                launch(i, c);
            }
            if (pid < 0) {
                close_all_listeners_except(-1);
                launch(i, c);
            }
            wc_sock_close(c);
            while (wc_waitpid(-1, 0, WC_WNOHANG) > 0)
                ;
        }
    }
}
