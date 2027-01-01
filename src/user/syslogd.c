/* WindClone — syslogd: user-space system logger daemon.
 *
 *   syslogd [-f]
 *
 * Receives datagrams on /dev/log (an AF_UNIX/SOCK_DGRAM socket created at
 * service start), writes
 * every message to /var/log/syslog in the form
 *   YYYY-MM-DD HH:MM:SS host tag[pid]: message
 * and routes copies through /etc/syslog.conf selectors (facility.severity or
 * program-name selectors such as daemon.*, auth.*, kern.*).  SIGHUP (or the
 * /var/run/syslogd.reload marker used by logrotate) reloads the configuration.
 * Files are opened per write, so a rotated path is recreated and written on
 * the next message even if a signal raced with rotation.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "syslog_common.h"

#define SLD_CONF       "/etc/syslog.conf"
#define SLD_SOCKET     "/dev/log"
#define SLD_SYSLOG     "/var/log/syslog"
#define SLD_MESSAGES   "/var/log/messages"
#define SLD_PID        "/var/run/syslogd.pid"
#define SLD_RELOAD     "/var/run/syslogd.reload"
#define SLD_MAX_RULES  24
#define SLD_RULE_PATH  160
#define SLD_RULE_SEL   32
#define SLD_LINE_MAX   1024
#define SLD_IN_MAX     2048

struct sld_rule {
    char fac[SLD_RULE_SEL];
    char sev[SLD_RULE_SEL];
    char path[SLD_RULE_PATH];
};

static struct sld_rule rules[SLD_MAX_RULES];
static int rule_count;
static volatile int got_hup;
static char pid_path[64] = SLD_PID;

static void on_hup(int sig)
{
    (void)sig;
    got_hup = 1;
}

static void install_handler(int sig, uint64_t h)
{
    struct wc_sigaction sa;
    for (unsigned i = 0; i < sizeof sa; i++)
        ((unsigned char *)&sa)[i] = 0;
    sa.handler = h;
    sa.mask = 0;
    (void)wc_sigaction(sig, &sa, 0);
}

static int write_path(const char *path, const char *data, int len)
{
    if (path == NULL || path[0] == '\0')
        return -1;
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
    if (fd < 0)
        return -1;
    int r = ut_write_all(fd, data, len);
    wc_close(fd);
    (void)wc_chmod(path, 0666);
    return r;
}

static void add_rule(const char *fac, const char *sev, const char *path)
{
    if (rule_count >= SLD_MAX_RULES || path == NULL || path[0] == '\0')
        return;
    struct sld_rule *r = &rules[rule_count];
    int n = 0;
    const char *a = fac;
    while (a && *a && n < SLD_RULE_SEL - 1) r->fac[n++] = *a++;
    r->fac[n] = '\0';
    n = 0;
    a = sev;
    while (a && *a && n < SLD_RULE_SEL - 1) r->sev[n++] = *a++;
    r->sev[n] = '\0';
    n = 0;
    a = path;
    if (*a == '"' || *a == '\'') {
        char q = *a++;
        while (*a && *a != q && n < SLD_RULE_PATH - 1)
            r->path[n++] = *a++;
    } else {
        while (*a && n < SLD_RULE_PATH - 1)
            r->path[n++] = *a++;
    }
    r->path[n] = '\0';
    if (r->path[0] == '/')
        rule_count++;
}

static void load_conf(void)
{
    rule_count = 0;
    static char buf[8192];
    long n = ut_read_file(SLD_CONF, buf, (int)sizeof buf - 1);
    if (n <= 0) {
        add_rule("*", "*", SLD_SYSLOG);
        return;
    }
    buf[n] = '\0';
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        while (*line == ' ' || *line == '\t' || *line == '\r')
            line++;
        if (*line == '\0' || *line == '#')
            continue;
        char *hash = line;
        while (*hash && *hash != '#')
            hash++;
        if (*hash == '#')
            *hash = '\0';
        char *sel = line;
        while (*line && *line != ' ' && *line != '\t' && *line != '\r')
            line++;
        if (*line == '\0')
            continue;
        *line++ = '\0';
        while (*line == ' ' || *line == '\t' || *line == '\r')
            line++;
        if (*line == '\0')
            continue;
        char *path = line;
        char *end = path;
        while (*end && *end != ' ' && *end != '\t' && *end != '\r')
            end++;
        *end = '\0';
        char *dot = sel;
        while (*dot && *dot != '.')
            dot++;
        if (*dot != '.')
            continue;
        *dot++ = '\0';
        add_rule(sel, dot, path);
    }
    if (rule_count == 0)
        add_rule("*", "*", SLD_SYSLOG);
}

static int rule_matches(const struct sld_rule *r, int fac, int sev,
                        const char *tag)
{
    int fm = 0;
    if (wc_streq(r->fac, "*")) {
        fm = 1;
    } else {
        const char *fname = (fac >= 0 && fac < SL_FAC_COUNT)
                                ? sl_fac_names[fac] : "user";
        if (sl_ci_eq(r->fac, fname))
            fm = 1;
        else if (sl_ci_eq(r->fac, tag))
            fm = 1;
        else if (sl_starts(tag, r->fac))
            fm = 1;
        else if (sl_ci_eq(r->fac, "kern") && sl_starts(tag, "kernel"))
            fm = 1;
    }
    if (!fm)
        return 0;
    if (wc_streq(r->sev, "*"))
        return 1;
    int lim = sl_sev_from_name(r->sev);
    if (lim < 0)
        return 0;
    return sev <= lim;
}

static int make_line(char *line, int cap, const char *tag, long pid,
                     const char *msg)
{
    int n = 0;
    char ts[24];
    sl_now_ts(ts, (int)sizeof ts);
    sl_app(line, &n, cap, ts);
    sl_appc(line, &n, cap, ' ');
    sl_app(line, &n, cap, SL_HOSTNAME);
    sl_appc(line, &n, cap, ' ');
    sl_app(line, &n, cap, tag != NULL && tag[0] ? tag : "logger");
    sl_appc(line, &n, cap, '[');
    sl_appu(line, &n, cap, (unsigned long)(pid > 0 ? pid : 0));
    sl_app(line, &n, cap, "]: ");
    sl_app(line, &n, cap, msg != NULL ? msg : "");
    sl_appc(line, &n, cap, '\n');
    return n;
}

static void deliver_event(const char *tag, long pid, int fac, int sev,
                          const char *msg, int also_messages);

static void deliver(const char *tag, long pid, int fac, int sev,
                    const char *msg)
{
    deliver_event(tag, pid, fac, sev, msg, 0);
}

static void deliver_event(const char *tag, long pid, int fac, int sev,
                          const char *msg, int also_messages)
{
    char line[SLD_LINE_MAX];
    int n = make_line(line, (int)sizeof line, tag, pid, msg);
    int wrote_syslog = 0;
    for (int i = 0; i < rule_count; i++) {
        if (!rule_matches(&rules[i], fac, sev, tag))
            continue;
        if (wc_streq(rules[i].path, SLD_SYSLOG))
            wrote_syslog = 1;
        (void)write_path(rules[i].path, line, n);
    }
    if (!wrote_syslog)
        (void)write_path(SLD_SYSLOG, line, n);
    if (also_messages)
        (void)write_path(SLD_MESSAGES, line, n);
}

static void daemon_event(const char *msg)
{
    deliver_event("syslogd", wc_getpid(), SL_FAC_DAEMON, SL_SEV_INFO, msg, 1);
}

static void check_reload(void)
{
    int reload = got_hup;
    got_hup = 0;
    if (ut_exists(SLD_RELOAD)) {
        (void)wc_unlink(SLD_RELOAD);
        reload = 1;
    }
    if (reload) {
        load_conf();
        daemon_event("reloading configuration");
    }
}

/* Decode "<PRI>tag[pid]: message" (or a bare text line) and deliver it. */
static void handle_record(char *rec, int len)
{
    while (len > 0 && (rec[len - 1] == '\n' || rec[len - 1] == '\r'))
        rec[--len] = '\0';
    if (len <= 0)
        return;
    char *p = rec;
    int fac = SL_FAC_USER;
    int sev = SL_SEV_NOTICE;
    if (*p == '<') {
        int pri = 0, any = 0;
        char *q = p + 1;
        while (*q >= '0' && *q <= '9') {
            pri = pri * 10 + (*q - '0');
            any = 1;
            q++;
            if (pri > 255)
                break;
        }
        if (any && *q == '>') {
            fac = (pri / 8) % SL_FAC_COUNT;
            sev = pri % 8;
            p = q + 1;
        }
    }
    char *colon = p;
    while (*colon && *colon != ':' && *colon != '\n')
        colon++;
    char tag[48];
    long pid = 0;
    char *msg = p;
    if (*colon == ':') {
        char *left = p;
        char *br = left;
        while (br < colon && *br != '[')
            br++;
        int tn = 0;
        char *te = (br < colon) ? br : colon;
        while (left < te && tn < (int)sizeof tag - 1) {
            char c = *left++;
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                c = '_';
            tag[tn++] = c;
        }
        tag[tn] = '\0';
        if (tn == 0) {
            tag[0] = 'l'; tag[1] = 'o'; tag[2] = 'g'; tag[3] = 'g';
            tag[4] = 'e'; tag[5] = 'r'; tag[6] = '\0';
        }
        if (br < colon && *br == '[') {
            br++;
            while (br < colon && *br >= '0' && *br <= '9') {
                pid = pid * 10 + (*br - '0');
                br++;
            }
        }
        msg = colon + 1;
        if (*msg == ' ')
            msg++;
    } else {
        tag[0] = 'l'; tag[1] = 'o'; tag[2] = 'g'; tag[3] = 'g';
        tag[4] = 'e'; tag[5] = 'r'; tag[6] = '\0';
    }
    if (tag[0] == '\0') {
        tag[0] = 'l'; tag[1] = 'o'; tag[2] = 'g'; tag[3] = 'g';
        tag[4] = 'e'; tag[5] = 'r'; tag[6] = '\0';
    }
    deliver(tag, pid, fac, sev, msg);
}

static void write_pid_file(void)
{
    const char *paths[3] = { SLD_PID, "/run/syslogd.pid", "/tmp/syslogd.pid" };
    for (int i = 0; i < 3; i++) {
        long fd = wc_open_flags(paths[i],
                                WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            continue;
        char num[24];
        int n = 0;
        sl_appu(num, &n, (int)sizeof num,
                (unsigned long)wc_getpid());
        num[n++] = '\n';
        ut_write_all(fd, num, n);
        wc_close(fd);
        (void)wc_chmod(paths[i], 0666);
        int k = 0;
        while (paths[i][k] && k < (int)sizeof pid_path - 1) {
            pid_path[k] = paths[i][k];
            k++;
        }
        pid_path[k] = '\0';
        return;
    }
}

static void bind_error_text(long e)
{
    if (e == WC_EADDRINUSE)
        ut_err("syslogd: /dev/log: address already in use (another syslogd is running?)\n");
    else if (e == WC_EACCES || e == WC_EPERM)
        ut_err("syslogd: /dev/log: permission denied\n");
    else if (e == WC_ENOENT)
        ut_err("syslogd: /dev/log: no such directory\n");
    else
        ut_err("syslogd: cannot bind /dev/log\n");
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    install_handler(SIGHUP, (uint64_t)(unsigned long)&on_hup);
    install_handler(SIGPIPE, WC_SIG_IGN);

    load_conf();
    long sock = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    if (sock < 0) {
        ut_err("syslogd: cannot create AF_UNIX socket\n");
        wc_exit(1);
    }
    long br = wc_bind_path(sock, SLD_SOCKET);
    if (br < 0) {
        bind_error_text(br);
        wc_sock_close(sock);
        wc_exit(1);
    }
    (void)wc_chmod(SLD_SOCKET, 0666);
    write_pid_file();
    daemon_event("started");

    static char inbuf[SLD_IN_MAX];
    int inlen = 0;
    for (;;) {
        check_reload();
        char buf[1024];
        long n = wc_recvfrom(sock, buf, sizeof buf, 0, 250);
        if (n > 0) {
            check_reload();
            for (long i = 0; i < n; i++) {
                char c = buf[i];
                if (c == '\n') {
                    inbuf[inlen] = '\0';
                    handle_record(inbuf, inlen);
                    inlen = 0;
                    check_reload();
                } else if (inlen < (int)sizeof inbuf - 1) {
                    inbuf[inlen++] = c;
                } else {
                    inbuf[inlen] = '\0';
                    handle_record(inbuf, inlen);
                    inlen = 0;
                }
            }
            if (inlen > 0) {
                inbuf[inlen] = '\0';
                handle_record(inbuf, inlen);
                inlen = 0;
            }
            continue;
        }
        if (n < 0 && n != WC_EAGAIN) {
            ut_err("syslogd: receive error on /dev/log\n");
            wc_sleep(50);
        }
    }
}
