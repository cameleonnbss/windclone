/* WindClone — patch adapted from toybox 0.8.12 (0BSD).
 *
 * Source: toys/posix/patch.c
 *   Copyright 2010 Rob Landley <rob@landley.net>
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: rewritten as a bounded in-memory unified-diff
 * applier (static buffers, no malloc, no libc stdio, exact/loose line match
 * without fuzz).  Supports -p, -R, -i, -d, -l, --dry-run, -s, -v and file
 * creation/deletion via /dev/null.  The hunk matcher is simplified compared
 * to toybox: no fuzz factor, no fuzzy \"possibly reversed hunk\" search.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

#define P_MAX_PATCH   131072
#define P_MAX_FILE    196608
#define P_MAX_OUT     262144
#define P_MAX_LINES   4096
#define P_MAX_HUNKS   256
#define P_MAX_HUNK_L  2048

static char p_patch[P_MAX_PATCH];
static char p_in[P_MAX_FILE];
static char p_out[P_MAX_OUT];
static char *p_inlines[P_MAX_LINES];
static int p_ninline;
static char *p_hl[P_MAX_HUNK_L];
static int p_nhl;
static struct { int old_start, old_count, new_start, new_count; int old_idx, old_n, new_idx, new_n; } p_hunks[P_MAX_HUNKS];
static int p_nhunk;

static int opt_R, opt_l, opt_dry, opt_s, opt_v, opt_p_set;
static int opt_p;

static int loose_eq(const char *a, const char *b)
{
    if (!opt_l)
        return tb_streq(a, b);
    for (;;) {
        int wa = tb_isspace(*a), wb = tb_isspace(*b);
        if (wa || wb) {
            if (!(wa && wb))
                return 0;
            while (tb_isspace(*a)) a++;
            while (tb_isspace(*b)) b++;
            continue;
        }
        if (*a != *b)
            return 0;
        if (*a == '\0')
            return 1;
        a++;
        b++;
    }
}

static int parse_num(const char **pp, int *out)
{
    const char *p = *pp;
    int v = 0, any = 0;
    while (tb_isdigit(*p)) {
        v = v * 10 + (*p - '0');
        any = 1;
        p++;
    }
    *pp = p;
    *out = v;
    return any;
}

/* Parse "@@ -l[,c] +l[,c] @@".  Returns 1 on success. */
static int parse_hunk_header(const char *line, int *os, int *oc, int *ns, int *nc)
{
    const char *p = line;
    if (p[0] != '@' || p[1] != '@')
        return 0;
    p += 2;
    while (*p == ' ')
        p++;
    if (*p != '-')
        return 0;
    p++;
    if (!parse_num(&p, os))
        return 0;
    *oc = 1;
    if (*p == ',') {
        p++;
        if (!parse_num(&p, oc))
            return 0;
    }
    if (*p != ' ')
        return 0;
    while (*p == ' ')
        p++;
    if (*p != '+')
        return 0;
    p++;
    if (!parse_num(&p, ns))
        return 0;
    *nc = 1;
    if (*p == ',') {
        p++;
        if (!parse_num(&p, nc))
            return 0;
    }
    while (*p == ' ')
        p++;
    return p[0] == '@' && p[1] == '@';
}

static int strip_name(const char *src, const char *dest, char *out, int cap)
{
    const char *s = src;
    if (tb_streq(s, "/dev/null")) {
        out[0] = '\0';
        return 0;
    }
    char tmp[256];
    int n = 0;
    while (*s != '\0' && *s != '\t' && *s != '\n' && n < (int)sizeof tmp - 1)
        tmp[n++] = *s++;
    while (n > 0 && tb_isspace(tmp[n - 1]))
        n--;
    tmp[n] = '\0';
    const char *b = tmp;
    if (opt_p_set) {
        int left = opt_p;
        while (left > 0) {
            const char *slash = tb_strchr(b, '/');
            if (slash == NULL)
                break;
            b = slash + 1;
            while (*b == '/')
                b++;
            left--;
        }
    } else {
        const char *slash = tb_strrchr(b, '/');
        if (slash != NULL)
            b = slash + 1;
    }
    int l = (int)tb_strlen(b);
    if (l == 0) {
        l = (int)tb_strlen(dest);
        if (l >= cap)
            l = cap - 1;
        tb_memcpy(out, dest, (unsigned long)l);
    } else {
        if (l >= cap)
            l = cap - 1;
        tb_memcpy(out, b, (unsigned long)l);
    }
    out[l] = '\0';
    return 1;
}

static int split_lines(char *buf, long len, char **lines, int max)
{
    int n = 0;
    long i = 0;
    while (i < len && n < max) {
        char *start = buf + i;
        while (i < len && buf[i] != '\n')
            i++;
        if (i < len) {
            long end = i;
            if (end > 0 && buf[end - 1] == '\r' && (start < buf + end))
                buf[end - 1] = '\0';
            buf[i++] = '\0';
        }
        lines[n++] = start;
    }
    return n;
}

static void append_line(struct tb_sink *s, const char *line)
{
    tb_sk_puts_n(s, line, tb_strlen(line));
    tb_sk_putc(s, '\n');
}

static int match_at(char **lines, int at, int n, char **pat, int pn)
{
    if (at < 0 || at + pn > n)
        return 0;
    for (int i = 0; i < pn; i++)
        if (!loose_eq(lines[at + i], pat[i]))
            return 0;
    return 1;
}

static int apply_file(const char *oldname, const char *newname, int create, int del)
{
    const char *target = del ? oldname : newname;
    if (target[0] == '\0') {
        tb_error("no file name in patch");
        return 1;
    }
    p_ninline = 0;
    long inlen = 0;
    if (!create) {
        long r = tb_read_file(target, p_in, (long)sizeof p_in - 1);
        if (r < 0) {
            tb_error("%s: %s", target, tb_errstr(r));
            return 1;
        }
        inlen = r;
    }
    p_ninline = split_lines(p_in, inlen, p_inlines, P_MAX_LINES);

    struct tb_sink out;
    out.fd = -1;
    out.buf = p_out;
    out.cap = (int)sizeof p_out;
    out.len = 0;
    out.tn = 0;

    int pos = 0, failed = 0;
    for (int h = 0; h < p_nhunk; h++) {
        int on = p_hunks[h].old_n, nn = p_hunks[h].new_n;
        char **opa = &p_hl[p_hunks[h].old_idx];
        char **npa = &p_hl[p_hunks[h].new_idx];
        int os = p_hunks[h].old_start, ns = p_hunks[h].new_start;
        if (opt_R) {
            char **t = opa; opa = npa; npa = t;
            int k = on; on = nn; nn = k;
            k = os; os = ns; ns = k;
        }
        int hint = os - 1;
        if (hint < pos)
            hint = pos;
        if (opt_v)
            tb_printf("Hunk #%d (offset %d lines) %s:%d\n", h + 1, hint - pos,
                      tb_cur_tool, h + 1);
        int at = -1;
        if (match_at(p_inlines, hint, p_ninline, opa, on))
            at = hint;
        else {
            for (int k = pos; k + on <= p_ninline; k++) {
                if (match_at(p_inlines, k, p_ninline, opa, on)) {
                    at = k;
                    break;
                }
            }
        }
        if (at < 0) {
            failed = 1;
            if (!opt_s)
                tb_error("hunk #%d FAILED at %d", h + 1, os);
            continue;
        }
        for (int k = pos; k < at; k++)
            append_line(&out, p_inlines[k]);
        for (int k = 0; k < nn; k++)
            append_line(&out, npa[k]);
        pos = at + on;
        if (opt_v && !opt_s)
            tb_printf("patching file %s\n", target);
    }
    for (int k = pos; k < p_ninline; k++)
        append_line(&out, p_inlines[k]);
    if (out.len >= out.cap - 1) {
        tb_error("%s: output too large", target);
        return 1;
    }
    if (opt_dry) {
        if (opt_v)
            tb_printf("checking file %s\n", target);
        return failed;
    }
    if (del) {
        wc_unlink(target);
        return failed;
    }
    long fd = wc_open_flags(target, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        tb_error("%s: %s", target, tb_errstr(fd));
        return 1;
    }
    tb_write_all(fd, p_out, (unsigned long)out.len);
    wc_close(fd);
    return failed;
}

int tb_patch(int argc, char **argv)
{
    const char *patchfile = NULL;
    const char *dir = NULL;
    char *av[64];
    int ac = 0;
    if (argc > 64)
        argc = 64;
    for (int ai = 0; ai < argc; ai++) {
        if (ai > 0 && tb_streq(argv[ai], "--dry-run")) {
            opt_dry = 1;
            continue;
        }
        av[ac++] = argv[ai];
    }
    argv = av;
    argc = ac;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("p:Ri:d:lsvF:Nf", &arg)) != -1) {
        switch (c) {
        case 'p':
            opt_p = (int)tb_atol(arg);
            opt_p_set = 1;
            break;
        case 'R': opt_R = 1; break;
        case 'i': patchfile = arg; break;
        case 'd': dir = arg; break;
        case 'l': opt_l = 1; break;
        case 's': opt_s = 1; break;
        case 'v': opt_v = 1; break;
        case 'F': case 'N': case 'f': break;
        case ':':
            tb_error("option needs an argument");
            return 1;
        default:
            tb_error("unknown option");
            return 1;
        }
    }
    if (tb_optc < argc) {
        if (patchfile == NULL) {
            if (argc - tb_optc == 1)
                patchfile = argv[tb_optc];
            else if (argc - tb_optc > 1) {
                tb_error("extra operand '%s'", argv[tb_optc + 1]);
                return 1;
            }
        } else if (argc - tb_optc > 1) {
            tb_error("extra operand '%s'", argv[tb_optc + 1]);
            return 1;
        }
    }
    if (dir != NULL) {
        long r = wc_chdir(dir);
        if (r < 0) {
            tb_error("%s: %s", dir, tb_errstr(r));
            return 1;
        }
    }
    long r = tb_read_file(patchfile, p_patch, (long)sizeof p_patch - 1);
    if (r < 0) {
        tb_error("%s: %s", patchfile ? patchfile : "-", tb_errstr(r));
        return 1;
    }
    p_patch[r] = '\0';
    char *plines[P_MAX_LINES];
    int npl = split_lines(p_patch, r, plines, P_MAX_LINES);

    int rc = 0;
    int i = 0;
    while (i < npl) {
        if (!(tb_strncmp(plines[i], "--- ", 4) == 0 && i + 1 < npl &&
              tb_strncmp(plines[i + 1], "+++ ", 4) == 0)) {
            i++;
            continue;
        }
        char oldname[256], newname[256];
        int oldnull = tb_streq(plines[i] + 4, "/dev/null");
        int newnull = tb_streq(plines[i + 1] + 4, "/dev/null");
        strip_name(plines[i] + 4, "", oldname, (int)sizeof oldname);
        strip_name(plines[i + 1] + 4, "", newname, (int)sizeof newname);
        i += 2;
        p_nhunk = 0;
        p_nhl = 0;
        while (i < npl && tb_strncmp(plines[i], "@@ ", 3) == 0) {
            int os = 0, oc = 0, ns = 0, nc = 0;
            if (!parse_hunk_header(plines[i], &os, &oc, &ns, &nc)) {
                tb_error("bad hunk header: %s", plines[i]);
                rc = 1;
                i++;
                continue;
            }
            i++;
            if (p_nhunk >= P_MAX_HUNKS) {
                tb_error("too many hunks");
                rc = 1;
                break;
            }
            int start = i, got_old = 0, got_new = 0, end;
            while (i < npl && (got_old < oc || got_new < nc)) {
                char tag = plines[i][0];
                if (tag == ' ' || tag == '\0') {
                    if (got_old < oc) got_old++;
                    if (got_new < nc) got_new++;
                } else if (tag == '-') {
                    if (got_old < oc) got_old++;
                } else if (tag == '+') {
                    if (got_new < nc) got_new++;
                } else {
                    break;
                }
                i++;
            }
            end = i;
            int need_old = 0, need_new = 0;
            for (int k = start; k < end; k++) {
                char tag = plines[k][0];
                if (tag == ' ' || tag == '\0' || tag == '-') need_old++;
                if (tag == ' ' || tag == '\0' || tag == '+') need_new++;
            }
            if (p_nhl + need_old + need_new > P_MAX_HUNK_L) {
                tb_error("hunk too large");
                rc = 1;
                continue;
            }
            int old_idx = p_nhl;
            for (int k = start; k < end; k++) {
                char *l = plines[k];
                char tag = l[0];
                if (tag == ' ' || tag == '\0' || tag == '-')
                    p_hl[p_nhl++] = (tag == ' ' || tag == '\0') ? l + (tag == ' ' ? 1 : 0) : l + 1;
            }
            int old_n = p_nhl - old_idx;
            int new_idx = p_nhl;
            for (int k = start; k < end; k++) {
                char *l = plines[k];
                char tag = l[0];
                if (tag == ' ' || tag == '\0' || tag == '+')
                    p_hl[p_nhl++] = (tag == ' ' || tag == '\0') ? l + (tag == ' ' ? 1 : 0) : l + 1;
            }
            int new_n = p_nhl - new_idx;
            int h = p_nhunk++;
            p_hunks[h].old_start = os;
            p_hunks[h].old_count = oc;
            p_hunks[h].new_start = ns;
            p_hunks[h].new_count = nc;
            p_hunks[h].old_idx = old_idx;
            p_hunks[h].old_n = old_n;
            p_hunks[h].new_idx = new_idx;
            p_hunks[h].new_n = new_n;
        }
        rc |= apply_file(oldname, newname, oldnull, newnull);
        i++;
        while (i < npl && !(tb_strncmp(plines[i], "--- ", 4) == 0 && i + 1 < npl &&
                            tb_strncmp(plines[i + 1], "+++ ", 4) == 0))
            i++;
    }
    return rc;
}
