/* WindClone — small system applets adapted from toybox 0.8.12 (0BSD).
 *
 * Sources (toys/other and toys/posix in toybox 0.8.12):
 *   factor.c   Copyright 2014 Rob Landley <rob@landley.net>
 *   shuf.c     Copyright 2023 Rob Landley <rob@landley.net>
 *   free.c     Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 *   uptime.c   Copyright 2012 Elie De Brauwer, 2012 Luis Felipe Strano Moraes,
 *              Copyright 2013 Jeroen van Rijn
 *   printenv.c Copyright 2012 Georgi Chorbadzhiyski
 *   unlink.c   Copyright 2011 Rob Landley
 *   clear.c    Copyright 2012 Rob Landley
 *   usleep.c   Copyright 2012 Elie De Brauwer
 *
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: no libc or malloc (static buffers sized for
 * the initrd tools), wcabi syscalls instead of stdio, free/uptime read
 * /proc/meminfo and /proc/uptime instead of Linux sysinfo(2), and uptime
 * omits utmp users and load averages that WindClone does not expose.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

/* ---- printenv ---------------------------------------------------------- */

int tb_printenv(int argc, char **argv)
{
    int nul = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("0", &arg)) != -1) {
        if (c == '0')
            nul = 1;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    char delim = nul ? '\0' : '\n';
    int rc = 0;
    char line[512];
    if (tb_optc >= argc) {
        for (long i = 0; i < 256; i++) {
            if (wc_getenv_at(i, line, sizeof line) < 0)
                break;
            line[sizeof line - 1] = '\0';
            tb_puts(line);
            tb_putc(delim);
        }
        return 0;
    }
    for (int i = tb_optc; i < argc; i++) {
        int found = 0;
        unsigned long len = wc_strlen(argv[i]);
        for (long k = 0; k < 256; k++) {
            if (wc_getenv_at(k, line, sizeof line) < 0)
                break;
            line[sizeof line - 1] = '\0';
            if (tb_strncmp(line, argv[i], len) == 0 && line[len] == '=') {
                tb_puts(line + len + 1);
                tb_putc(delim);
                found = 1;
                break;
            }
        }
        if (!found)
            rc = 1;
    }
    return rc;
}

/* ---- unlink ------------------------------------------------------------ */

int tb_unlink(int argc, char **argv)
{
    if (argc != 2) {
        tb_error("usage: unlink FILE");
        return 1;
    }
    long r = wc_unlink(argv[1]);
    if (r < 0) {
        tb_error("couldn't unlink '%s': %s", argv[1], tb_errstr(r));
        return 1;
    }
    return 0;
}

/* ---- clear / usleep ---------------------------------------------------- */

int tb_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    tb_puts("\x1b[2J\x1b[H");
    return 0;
}

int tb_usleep(int argc, char **argv)
{
    if (argc != 2) {
        tb_error("usage: usleep MICROSECONDS");
        return 1;
    }
    const char *end = NULL;
    long long us = tb_strtoll(argv[1], &end, 10);
    if (end == argv[1] || *end != '\0' || us < 0) {
        tb_error("invalid number '%s'", argv[1]);
        return 1;
    }
    long ms = (long)((us + 999) / 1000);
    if (ms > 0)
        wc_sleep((unsigned long)ms);
    return 0;
}

/* ---- factor ------------------------------------------------------------ */

static void factor_one(char *s, int human, int hex)
{
    for (;;) {
        char *err = s;
        int dash = 0;
        while (tb_isspace(*s))
            s++;
        if (*s == '-') {
            dash = 1;
            s++;
        }
        if (*s == '\0')
            return;
        const char *end = NULL;
        unsigned long long l = (unsigned long long)tb_strtoll(s, &end, 0);
        if (end == s || (*end != '\0' && !tb_isspace(*end))) {
            tb_error("%s: not integer", err);
            while (*end != '\0' && !tb_isspace(*end))
                end++;
            s = (char *)end;
            continue;
        }
        s = (char *)end;
        if (dash)
            tb_putc('-');
        if (hex)
            tb_printf("%llx:", l);
        else
            tb_printf("%llu:", l);
        if (dash)
            tb_puts(" -1");
        for (unsigned long long ll = 2;; ll += 1 + (ll != 2)) {
            unsigned long long lll = ll * ll;
            if (lll > l || lll < ll) {
                if (l > 1 || ll == 2) {
                    if (hex)
                        tb_printf(" %llx", l);
                    else
                        tb_printf(" %llu", l);
                }
                break;
            }
            int n = 0;
            while (l % ll == 0) {
                if (!n || !human) {
                    if (hex)
                        tb_printf(" %llx", ll);
                    else
                        tb_printf(" %llu", ll);
                }
                l /= ll;
                n++;
            }
            if (n > 1 && human)
                tb_printf("^%d", n);
        }
        tb_putc('\n');
    }
}

int tb_factor(int argc, char **argv)
{
    int human = 0, hex = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("hx", &arg)) != -1) {
        if (c == 'h') human = 1;
        else if (c == 'x') hex = 1;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    if (tb_optc < argc) {
        for (int i = tb_optc; i < argc; i++)
            factor_one(argv[i], human, hex);
        return 0;
    }
    char line[512];
    struct tb_lines r;
    tb_lines_init(&r, STDIN_FILENO);
    while (tb_getline(&r, line, (int)sizeof line))
        factor_one(line, human, hex);
    return 0;
}

/* ---- shuf -------------------------------------------------------------- */

int tb_shuf(int argc, char **argv)
{
    int zero = 0, echo = 0;
    long limit = -1;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("zen:", &arg)) != -1) {
        if (c == 'z') zero = 1;
        else if (c == 'e') echo = 1;
        else if (c == 'n') limit = tb_atol(arg);
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    static char store[65536];
    static char *lines[1024];
    int count = 0;
    if (echo) {
        for (int i = tb_optc; i < argc && count < 1024; i++)
            lines[count++] = argv[i];
    } else {
        long used = 0;
        for (int i = tb_optc; i < argc; i++) {
            long fd = tb_open_ro(argv[i]);
            if (fd < 0) {
                tb_error("%s: %s", argv[i], tb_errstr(fd));
                return 1;
            }
            used += (long)tb_read_all(fd, store + used, (unsigned long)(sizeof store - 1 - used));
            tb_close_ro(fd);
        }
        if (tb_optc >= argc) {
            long fd = tb_open_ro("-");
            if (fd < 0)
                return 1;
            used += (long)tb_read_all(fd, store + used, (unsigned long)(sizeof store - 1 - used));
            tb_close_ro(fd);
        }
        store[used] = '\0';
        char sep = zero ? '\0' : '\n';
        long start = 0;
        for (long i = 0; i <= used; i++) {
            if (i == used ? start < used : store[i] == sep) {
                if (i == used && start >= used)
                    break;
                if (count < 1024) {
                    store[i] = '\0';
                    lines[count++] = store + start;
                }
                start = i + 1;
            }
        }
    }
    if (count <= 0 || limit == 0)
        return 0;
    if (limit < 0 || limit > count)
        limit = count;
    struct wc_rtc rtc;
    unsigned long long seed = 0x9e3779b97f4a7c15ULL;
    if (wc_rtc(&rtc) == 0)
        seed ^= (unsigned long long)(rtc.hour * 3600 + rtc.minute * 60 + rtc.second + 1);
    seed ^= (unsigned long long)wc_getpid() * 0x2545f4914f6cdd1dULL;
    if (seed == 0)
        seed = 1;
    char sep = zero ? '\0' : '\n';
    for (long n = 0; n < limit; n++) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        int pick = (int)(seed % (unsigned long long)count);
        tb_puts(lines[pick]);
        tb_putc(sep);
        lines[pick] = lines[--count];
    }
    return 0;
}

/* ---- free -------------------------------------------------------------- */

static unsigned long long meminfo_kb(const char *buf, const char *key)
{
    unsigned long klen = wc_strlen(key);
    for (const char *p = buf; *p != '\0';) {
        if (tb_strncmp(p, key, klen) == 0) {
            p += klen;
            while (*p == ' ' || *p == '\t' || *p == ':')
                p++;
            const char *end = NULL;
            return (unsigned long long)tb_strtoll(p, &end, 10);
        }
        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
    }
    return 0;
}

static void fmt_size(char *out, int cap, unsigned long long kb, int unit,
                     int human)
{
    /* unit: 1 = bytes, 1024 = KiB, 1024^2 = MiB, 1024^3 = GiB */
    unsigned long long bytes = kb * 1024ULL;
    if (human) {
        static const char *suf[] = { "B", "K", "M", "G", "T" };
        unsigned long long v = bytes;
        int u = 0;
        while (v >= 1024 && u < 4) {
            v /= 1024;
            u++;
        }
        tb_snprintf(out, cap, "%llu%s", v, suf[u]);
        return;
    }
    tb_snprintf(out, cap, "%llu", bytes / (unsigned long long)unit);
}

int tb_free(int argc, char **argv)
{
    int unit = 1024, human = 0;   /* default KiB, like Linux free(1) */
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("bkmgh", &arg)) != -1) {
        if (c == 'b') unit = 1;
        else if (c == 'k') unit = 1024;
        else if (c == 'm') unit = 1024 * 1024;
        else if (c == 'g') unit = 1024 * 1024 * 1024;
        else if (c == 'h') human = 1;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    static char info[4096];
    long n = tb_read_file("/proc/meminfo", info, (long)sizeof info - 1);
    if (n < 0) {
        tb_error("/proc/meminfo: %s", tb_errstr(n));
        return 1;
    }
    info[n] = '\0';
    unsigned long long total = meminfo_kb(info, "MemTotal");
    unsigned long long avail = meminfo_kb(info, "MemAvailable");
    unsigned long long freem = meminfo_kb(info, "MemFree");
    unsigned long long buffers = meminfo_kb(info, "Buffers");
    unsigned long long cached = meminfo_kb(info, "Cached");
    unsigned long long shared = meminfo_kb(info, "Shmem");
    unsigned long long swapt = meminfo_kb(info, "SwapTotal");
    unsigned long long swapf = meminfo_kb(info, "SwapFree");
    unsigned long long used = avail ? total - avail : total - freem;
    if (used > total)
        used = total;
    unsigned long long swapu = swapt - swapf;
    char a[24], b[24], d[24], e[24], f[24], g[24], h[24], i[24], j[24], k[24];
    fmt_size(a, sizeof a, total, unit, human);
    fmt_size(b, sizeof b, used, unit, human);
    fmt_size(d, sizeof d, freem, unit, human);
    fmt_size(e, sizeof e, shared, unit, human);
    fmt_size(f, sizeof f, buffers, unit, human);
    unsigned long long used2 = used > buffers + cached ? used - buffers - cached : 0;
    fmt_size(g, sizeof g, used2, unit, human);
    fmt_size(h, sizeof h, freem + buffers + cached, unit, human);
    fmt_size(i, sizeof i, swapt, unit, human);
    fmt_size(j, sizeof j, swapu, unit, human);
    fmt_size(k, sizeof k, swapf, unit, human);
    tb_printf("%10s%10s%10s%10s%10s%10s%10s\n", "", "total", "used",
              "free", "shared", "buffers", "cached");
    tb_printf("Mem:%8s%10s%10s%10s%10s%10s%10s\n", a, b, d, e, f, h);
    tb_printf("-/+ buffers/cache:%8s%10s\n", g, h);
    tb_printf("Swap:%9s%10s%10s\n", i, j, k);
    return 0;
}

/* ---- uptime ------------------------------------------------------------ */

int tb_uptime(int argc, char **argv)
{
    int pretty = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("p", &arg)) != -1) {
        if (c == 'p') pretty = 1;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    static char buf[256];
    long n = tb_read_file("/proc/uptime", buf, (long)sizeof buf - 1);
    if (n <= 0) {
        tb_error("/proc/uptime: %s", tb_errstr(n < 0 ? n : -WC_ENOENT));
        return 1;
    }
    buf[n] = '\0';
    unsigned long long secs = 0;
    for (long i = 0; i < n && tb_isdigit(buf[i]); i++)
        secs = secs * 10 + (unsigned long long)(buf[i] - '0');
    unsigned long long minutes = secs / 60;
    unsigned long long hours = minutes / 60;
    unsigned long long days = hours / 24;
    hours %= 24;
    minutes %= 60;
    if (pretty) {
        int any = 0;
        tb_puts("up ");
        if (days) {
            tb_printf("%llu day%s", days, days == 1 ? "" : "s");
            any = 1;
        }
        if (hours) {
            tb_printf("%s%llu hour%s", any ? ", " : "", hours, hours == 1 ? "" : "s");
            any = 1;
        }
        if (minutes || !any)
            tb_printf("%s%llu minute%s", any ? ", " : "", minutes,
                      minutes == 1 ? "" : "s");
        tb_putc('\n');
        return 0;
    }
    struct wc_rtc rtc;
    if (wc_rtc(&rtc) == 0)
        tb_printf(" %02d:%02d:%02d up ", rtc.hour, rtc.minute, rtc.second);
    else
        tb_printf(" up ");
    if (days)
        tb_printf("%llu day%s, ", days, days == 1 ? "" : "s");
    if (hours)
        tb_printf("%2llu:%02llu, ", hours, minutes);
    else
        tb_printf("%llu min, ", minutes);
    tb_printf("0 users, load average: 0.00, 0.00, 0.00\n");
    return 0;
}
