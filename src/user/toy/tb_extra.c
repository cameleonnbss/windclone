/* WindClone — truncate, tsort et pidof adaptés de toybox 0.8.12 (0BSD).
 *
 * Sources:
 *   toys/other/truncate.c  Copyright 2011 Rob Landley <rob@landley.net>
 *   toys/posix/tsort.c     Copyright 2023 Rob Landley <rob@landley.net>
 *   toys/lsb/pidof.c       Copyright 2012 Andreas Heck <aheck@gmx.de>,
 *                          Copyright 2012 Elie De Brauwer
 *                          <eliedebrauwer@gmail.com>
 * Licence: 0BSD (voir vendor/toybox/LICENSE.txt).
 * Adaptations WindClone : appels wcabi sans libc, tampons statiques,
 * tsort réécrit avec un tri par second élément et un parcours Kahn borné
 * (512 paires, 64 Kio d'entrée), pidof lit la table noyau SYS_PROC_LIST.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

/* ====================================================================== */
/* truncate [-c] -s SIZE FILE...                                          */
/* ====================================================================== */

static int tr_parse_size(const char *s, long long *out, char *prefix)
{
    *prefix = 0;
    if (*s == '+' || *s == '-' || *s == '<' || *s == '>' || *s == '/' ||
        *s == '%')
        *prefix = *s++;
    if (*s < '0' || *s > '9')
        return -1;
    const char *end = NULL;
    long long v = tb_strtoll(s, &end, 10);
    if (end == NULL)
        return -1;
    long long mult = 1;
    if (*end != '\0') {
        char c = *end++;
        if (c == 'K' || c == 'k') mult = 1024LL;
        else if (c == 'M' || c == 'm') mult = 1024LL * 1024;
        else if (c == 'G' || c == 'g') mult = 1024LL * 1024 * 1024;
        else if (c == 'T' || c == 't') mult = 1024LL * 1024 * 1024 * 1024LL;
        else return -1;
        if (*end == 'B' || *end == 'b') end++;
        if (*end != '\0')
            return -1;
    }
    *out = v * mult;
    return 0;
}

int tb_truncate(int argc, char **argv)
{
    int no_create = 0;
    const char *size_arg = NULL;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("cs:", &arg)) != -1) {
        if (c == 'c') no_create = 1;
        else if (c == 's') size_arg = arg;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    (void)arg;
    if (size_arg == NULL || tb_optc >= argc) {
        tb_puts("usage: truncate [-c] -s SIZE FILE...\n");
        return 1;
    }
    long long want = 0;
    char prefix = 0;
    if (tr_parse_size(size_arg, &want, &prefix) != 0) {
        tb_error("bad size '%s'", size_arg);
        return 1;
    }
    if ((prefix == '/' || prefix == '%') && want <= 0) {
        tb_error("bad size '%s'", size_arg);
        return 1;
    }
    int rc = 0;
    for (int i = tb_optc; i < argc; i++) {
        const char *path = argv[i];
        struct wc_stat st;
        long sr = wc_stat(path, &st);
        if (sr < 0) {
            if (no_create)
                continue;
            long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT);
            if (fd < 0) {
                tb_error("%s: %s", path, tb_errstr(fd));
                rc = 1;
                continue;
            }
            wc_close(fd);
            st.size = 0;
        }
        long long cur = (long long)st.size;
        long long size;
        if (prefix == 0)
            size = want;
        else if (prefix == '+')
            size = cur + want;
        else if (prefix == '-')
            size = cur - want < 0 ? 0 : cur - want;
        else if (prefix == '<') {
            if (cur <= want)
                continue;
            size = want;
        } else if (prefix == '>') {
            if (cur >= want)
                continue;
            size = want;
        } else if (prefix == '/') {
            size = (cur / want) * want;
        } else {
            size = ((cur + want - 1) / want) * want;
        }
        long tr = wc_truncate(path, (unsigned long)size);
        if (tr < 0) {
            tb_error("%s: %s", path, tb_errstr(tr));
            rc = 1;
        }
    }
    return rc;
}

/* ====================================================================== */
/* tsort [FILE]                                                           */
/* ====================================================================== */

#define TS_MAX_PAIRS 512
#define TS_MAX_TOKENS 1024
#define TS_ARENA 65536

static char ts_arena[TS_ARENA];
static unsigned long ts_used;
static char *ts_tok[TS_MAX_TOKENS];
static int ts_ntok;
static int ts_ia[TS_MAX_PAIRS], ts_ib[TS_MAX_PAIRS];
static int ts_ord[TS_MAX_PAIRS];
static unsigned char ts_active[TS_MAX_PAIRS];
static unsigned char ts_seen[TS_MAX_TOKENS];

static int ts_intern(const char *s, unsigned long n)
{
    for (int i = 0; i < ts_ntok; i++) {
        const char *t = ts_tok[i];
        unsigned long k = 0;
        while (k < n && t[k] == s[k] && t[k] != '\0')
            k++;
        if (k == n && t[k] == '\0')
            return i;
    }
    if (ts_ntok >= TS_MAX_TOKENS || ts_used + n + 1 > TS_ARENA)
        return -1;
    char *p = ts_arena + ts_used;
    for (unsigned long k = 0; k < n; k++)
        p[k] = s[k];
    p[n] = '\0';
    ts_used += n + 1;
    ts_tok[ts_ntok] = p;
    return ts_ntok++;
}

static int ts_emit(int idx)
{
    if (idx < 0 || ts_seen[idx])
        return 0;
    ts_seen[idx] = 1;
    tb_puts(ts_tok[idx]);
    tb_putc('\n');
    return 1;
}

int tb_tsort(int argc, char **argv)
{
    if (argc > 1 && (tb_streq(argv[1], "--help") || tb_streq(argv[1], "-h"))) {
        tb_puts("usage: tsort [FILE]\n");
        return 0;
    }
    if (argc > 2) {
        tb_error("too many arguments");
        return 1;
    }
    static char inbuf[TS_ARENA];
    long len = 0;
    if (argc == 2) {
        long fd = tb_open_ro(argv[1]);
        if (fd < 0) {
            tb_error("%s: %s", argv[1], tb_errstr(fd));
            return 1;
        }
        len = wc_read(fd, inbuf, sizeof inbuf - 1);
        tb_close_ro(fd);
    } else {
        long r;
        while (len < (long)sizeof inbuf - 1 &&
               (r = wc_read(STDIN_FILENO, inbuf + len,
                            (unsigned long)(sizeof inbuf - 1 - len))) > 0)
            len += r;
    }
    if (len < 0) {
        tb_error("read error");
        return 1;
    }
    inbuf[len > 0 ? len : 0] = '\0';
    ts_ntok = 0;
    ts_used = 0;
    int npairs = 0;
    int first = -1;
    unsigned long i = 0;
    for (;;) {
        while (i < (unsigned long)len &&
               (inbuf[i] == ' ' || inbuf[i] == '\t' || inbuf[i] == '\n' ||
                inbuf[i] == '\r' || inbuf[i] == '\v' || inbuf[i] == '\f'))
            i++;
        if (i >= (unsigned long)len)
            break;
        unsigned long start = i;
        while (i < (unsigned long)len &&
               !(inbuf[i] == ' ' || inbuf[i] == '\t' || inbuf[i] == '\n' ||
                 inbuf[i] == '\r' || inbuf[i] == '\v' || inbuf[i] == '\f'))
            i++;
        int t = ts_intern(inbuf + start, i - start);
        if (t < 0) {
            tb_error("input too large");
            return 1;
        }
        if (first < 0)
            first = t;
        else {
            if (npairs >= TS_MAX_PAIRS) {
                tb_error("input too large");
                return 1;
            }
            ts_ia[npairs] = first;
            ts_ib[npairs] = t;
            npairs++;
            first = -1;
        }
    }
    if (first >= 0) {
        tb_error("bad input (not pairs)");
        return 1;
    }
    /* Trie les paires par second élément (tri d'insertion stable), puis retire
     * les paires dont le premier n'est le second d'aucune paire restante. */
    for (int k = 0; k < npairs; k++)
        ts_ord[k] = k;
    for (int k = 1; k < npairs; k++) {
        int v = ts_ord[k];
        int j = k - 1;
        while (j >= 0 && tb_strcmp(ts_tok[ts_ib[ts_ord[j]]],
                                   ts_tok[ts_ib[v]]) > 0) {
            ts_ord[j + 1] = ts_ord[j];
            j--;
        }
        ts_ord[j + 1] = v;
    }
    for (int k = 0; k < npairs; k++)
        ts_active[k] = 1;
    for (int k = 0; k < ts_ntok; k++)
        ts_seen[k] = 0;
    int remaining = npairs;
    for (;;) {
        int progress = 0;
        for (int oi = 0; oi < npairs; oi++) {
            int p = ts_ord[oi];
            if (!ts_active[p])
                continue;
            int a = ts_ia[p], b = ts_ib[p];
            int blocked = 0;
            for (int q = 0; q < npairs; q++)
                if (ts_active[q] && q != p && ts_ib[q] == a) {
                    blocked = 1;
                    break;
                }
            if (blocked)
                continue;
            ts_active[p] = 0;
            remaining--;
            progress = 1;
            ts_emit(a);
            if (a != b) {
                int need = 0;
                for (int q = 0; q < npairs; q++)
                    if (ts_active[q] && ts_ib[q] == b) {
                        need = 1;
                        break;
                    }
                if (!need)
                    ts_emit(b);
            }
        }
        if (!progress)
            break;
    }
    if (remaining) {
        tb_error("cycle pairs");
        for (int oi = 0; oi < npairs; oi++) {
            int p = ts_ord[oi];
            if (!ts_active[p])
                continue;
            tb_printf("%s %s\n", ts_tok[ts_ia[p]], ts_tok[ts_ib[p]]);
        }
        return 1;
    }
    return 0;
}

/* ====================================================================== */
/* pidof [-s] [-o PIDS] [-x] NAME...                                      */
/* ====================================================================== */

static int pid_in_list(const char *list, int pid)
{
    if (list == NULL)
        return 0;
    char buf[16];
    int n = 0;
    unsigned v = pid < 0 ? 0u : (unsigned)pid;
    char rev[16];
    int rn = 0;
    if (v == 0)
        rev[rn++] = '0';
    while (v > 0) {
        rev[rn++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (rn > 0)
        buf[n++] = rev[--rn];
    buf[n] = '\0';
    const char *p = list;
    while (*p != '\0') {
        while (*p == ',' || *p == ' ')
            p++;
        if (*p == '\0')
            break;
        const char *s = p;
        while (*p != '\0' && *p != ',')
            p++;
        unsigned long l = (unsigned long)(p - s);
        if ((int)l == n) {
            int eq = 1;
            for (int i = 0; i < n; i++)
                if (s[i] != buf[i]) {
                    eq = 0;
                    break;
                }
            if (eq)
                return 1;
        }
    }
    return 0;
}

int tb_pidof(int argc, char **argv)
{
    int single = 0;
    int shell_scripts = 0;
    const char *omit = NULL;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("so:x", &arg)) != -1) {
        (void)arg;
        if (c == 's') single = 1;
        else if (c == 'o') omit = arg;
        else if (c == 'x') shell_scripts = 1;
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    (void)shell_scripts;
    if (tb_optc >= argc) {
        tb_puts("usage: pidof [-s] [-o PIDS] [-x] NAME...\n");
        return 1;
    }
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0) {
        tb_error("cannot read the process table");
        return 1;
    }
    int found = 0;
    for (long i = 0; i < n && i < 64; i++) {
        int match = 0;
        for (int a = tb_optc; a < argc; a++)
            if (tb_streq(list[i].name, argv[a])) {
                match = 1;
                break;
            }
        if (!match || pid_in_list(omit, list[i].pid))
            continue;
        if (found)
            tb_putc(' ');
        tb_printf("%d", (int)list[i].pid);
        found++;
        if (single)
            break;
    }
    if (!found)
        return 1;
    tb_putc('\n');
    return 0;
}
