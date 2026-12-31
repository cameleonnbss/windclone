/* WindClone — /bin/pgrep and /bin/pkill (same binary, argv[0] selects).
 * Options: -x exact name, -f match /proc/PID/cmdline, -l list name,
 * -n newest/highest PID, pkill accepts -SIG/-N and sends the signal.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"

static int pg_contains(const char *hay, const char *needle)
{
    if (needle[0] == '\0')
        return 1;
    for (const char *p = hay; *p; p++) {
        const char *a = p, *b = needle;
        while (*b && *a == *b) { a++; b++; }
        if (*b == '\0')
            return 1;
    }
    return 0;
}

static int pg_match(const char *hay, const char *bre, int exact)
{
    int ms = 0, me = 0;
    if (!ur_bre_search(hay, bre, 0, 0, &ms, &me))
        return 0;
    if (exact)
        return ms == 0 && me == (int)wc_strlen(hay);
    return 1;
}

static int pg_sig(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    int v = 0;
    if (ut_parse_uint(s, &v) == 0)
        return v;
    if (wc_streq(s, "HUP")) return SIGHUP;
    if (wc_streq(s, "INT")) return SIGINT;
    if (wc_streq(s, "QUIT")) return SIGQUIT;
    if (wc_streq(s, "KILL")) return SIGKILL;
    if (wc_streq(s, "TERM")) return SIGTERM;
    if (wc_streq(s, "USR1")) return SIGUSR1;
    if (wc_streq(s, "USR2")) return SIGUSR2;
    if (wc_streq(s, "CONT")) return SIGCONT;
    if (wc_streq(s, "STOP")) return SIGSTOP;
    if (wc_streq(s, "TSTP")) return SIGTSTP;
    return -1;
}

static int pg_cmdline(int pid, char *out, int cap)
{
    char path[40];
    int o = 0;
    const char *pfx = "/proc/";
    for (int i = 0; pfx[i] && o < (int)sizeof path - 1; i++) path[o++] = pfx[i];
    char num[16];
    int n = 0;
    unsigned v = pid < 0 ? 0u : (unsigned)pid;
    if (v == 0) num[n++] = '0';
    while (v > 0) { num[n++] = (char)('0' + v % 10); v /= 10; }
    for (int i = n - 1; i >= 0 && o < (int)sizeof path - 1; i--) path[o++] = num[i];
    for (const char *s = "/cmdline"; *s && o < (int)sizeof path - 1; s++) path[o++] = *s;
    path[o] = '\0';
    long fd = wc_open(path);
    if (fd < 0)
        return 0;
    long r = wc_read(fd, out, (unsigned long)(cap - 1));
    wc_close(fd);
    if (r <= 0) {
        out[0] = '\0';
        return 0;
    }
    int len = (int)r;
    out[len] = '\0';
    for (int i = 0; i < len; i++)
        if (out[i] == '\0')
            out[i] = ' ';
    return 1;
}

void _start(int argc, char **argv)
{
    const char *base = (argc > 0 && argv[0] != NULL) ? ut_base(argv[0]) : "";
    int is_pkill = pg_contains(base, "pkill");
    int exact = 0, full = 0, list_name = 0, newest = 0;
    int sig = SIGTERM;
    const char *pat = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (pat == NULL && a[0] == '-' && a[1] != '\0') {
            if (wc_streq(a, "--")) continue;
            if (wc_streq(a, "-x")) { exact = 1; continue; }
            if (wc_streq(a, "-f")) { full = 1; continue; }
            if (wc_streq(a, "-l")) { list_name = 1; continue; }
            if (wc_streq(a, "-n")) { newest = 1; continue; }
            if (is_pkill) {
                int s = pg_sig(a + 1);
                if (s > 0) { sig = s; continue; }
            }
            ut_err3("pkill/pgrep: invalid option '", a, "'");
            wc_exit(2);
        }
        if (pat == NULL)
            pat = a;
        else {
            ut_err("pgrep/pkill: one pattern only\n");
            wc_exit(2);
        }
    }
    if (pat == NULL) {
        ut_err("usage: pgrep [-x] [-f] [-l] [-n] PATTERN | pkill [-SIG] [-x] [-f] [-n] PATTERN\n");
        wc_exit(2);
    }
    if (wc_strlen(pat) >= UR_PAT_MAX) {
        ut_err("pgrep/pkill: pattern too long\n");
        wc_exit(2);
    }
    char pgbre[UR_PAT_MAX];
    ur_ere_to_bre(pat, pgbre, (int)sizeof pgbre);
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0) {
        ut_err("pgrep/pkill: cannot read the process table\n");
        wc_exit(2);
    }
    long self = wc_getpid();
    int matched = 0, killed = 0, rc = 0;
    long best = -1;
    for (long i = 0; i < n && i < 64; i++) {
        char cmd[256];
        const char *hay = list[i].name;
        if (full) {
            cmd[0] = '\0';
            if (pg_cmdline(list[i].pid, cmd, (int)sizeof cmd))
                hay = cmd;
        }
        int m = pg_match(hay, pgbre, exact);
        if (!m)
            continue;
        if ((long)list[i].pid == self)
            continue;
        if (newest) {
            if (best < 0 || list[i].pid > best) {
                best = list[i].pid;
                matched = 1;
                if (is_pkill)
                    killed = (wc_kill(list[i].pid, sig) == 0);
            }
            continue;
        }
        matched++;
        if (is_pkill) {
            if (wc_kill(list[i].pid, sig) == 0)
                killed++;
            else
                rc = 1;
        } else {
            wc_put_dec(STDOUT_FILENO, (unsigned long)(list[i].pid < 0 ? 0 : list[i].pid));
            if (list_name) {
                wc_puts(" ");
                wc_puts(list[i].name);
            }
            wc_puts("\n");
        }
    }
    if (is_pkill && newest && best < 0)
        wc_exit(1);
    if (is_pkill && matched > 0 && killed == 0)
        wc_exit(1);
    wc_exit(is_pkill ? (matched ? rc : 1) : (matched ? 0 : 1));
}
