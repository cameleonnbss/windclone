/* WindClone — text applets adapted from toybox 0.8.12 (0BSD).
 *
 * Sources (toys/other and toys/posix in toybox 0.8.12):
 *   rev.c      Copyright 2012 Elie De Brauwer <eliedebrauwer@gmail.com>
 *   tac.c      Copyright 2012 Rob Landley <rob@landley.net>
 *   nl.c       Copyright 2013 CE Strake <strake888@gmail.com>
 *   fold.c     Copyright 2023 Rob Landley <rob@landley.net>
 *   fmt.c      Copyright 2017 The Android Open Source Project
 *   strings.c  Copyright 2014 Kyung-su Kim, Copyright 2014 Kyungwan Han
 *   cmp.c      Copyright 2012 Timothy Elliott <tle@holymonkey.com>
 *   expand.c   Copyright 2012 Jonathan Clairembault
 *
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: no libc or malloc (static buffers sized for
 * the initrd tools), wcabi syscalls instead of stdio, ASCII column counting
 * instead of wcwidth() locale tables, nl's -b pREGEX is not implemented.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"
#include "uregex.h"

/* ---- rev --------------------------------------------------------------- */

static void rev_one(int fd)
{
    char line[4096];
    struct tb_lines r;
    tb_lines_init(&r, fd);
    while (tb_getline(&r, line, (int)sizeof line)) {
        int n = (int)wc_strlen(line);
        for (int i = 0; i < n / 2; i++) {
            char t = line[i];
            line[i] = line[n - 1 - i];
            line[n - 1 - i] = t;
        }
        tb_puts(line);
        tb_putc('\n');
    }
}

int tb_rev(int argc, char **argv)
{
    int rc = 0;
    if (argc <= 1) {
        rev_one(STDIN_FILENO);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        long fd = tb_open_ro(argv[i]);
        if (fd < 0) {
            tb_error("%s: %s", argv[i], tb_errstr(fd));
            rc = 1;
            continue;
        }
        rev_one((int)fd);
        tb_close_ro(fd);
    }
    return rc;
}

/* ---- tac --------------------------------------------------------------- */

static char tac_buf[65536];
static int tac_off[1024];
static int tac_len[1024];

static void tac_one(int fd)
{
    int used = 0, n = 0;
    for (;;) {
        if (used >= (int)sizeof tac_buf - 1)
            break;
        long r = wc_read(fd, tac_buf + used, (unsigned long)(sizeof tac_buf - 1 - used));
        if (r <= 0)
            break;
        used += (int)r;
    }
    tac_buf[used] = '\0';
    int start = 0;
    for (int i = 0; i <= used; i++) {
        if (i == used ? start < used : tac_buf[i] == '\n') {
            if (i == used && start >= used)
                break;
            if (n < 1024) {
                tac_off[n] = start;
                tac_len[n] = i - start + (i < used ? 1 : 0);
                n++;
            }
            start = i + 1;
        }
    }
    for (int k = n - 1; k >= 0; k--) {
        tb_puts_n(tac_buf + tac_off[k], (unsigned long)tac_len[k]);
        if (tac_len[k] == 0 || tac_buf[tac_off[k] + tac_len[k] - 1] != '\n')
            tb_putc('\n');
    }
}

int tb_tac(int argc, char **argv)
{
    if (argc <= 1) {
        tac_one(STDIN_FILENO);
        return 0;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        long fd = tb_open_ro(argv[i]);
        if (fd < 0) {
            tb_error("%s: %s", argv[i], tb_errstr(fd));
            rc = 1;
            continue;
        }
        tac_one((int)fd);
        tb_close_ro(fd);
    }
    return rc;
}

/* ---- nl ---------------------------------------------------------------- */

int tb_nl(int argc, char **argv)
{
    const char *bmode = "t", *nstyle = "rn", *sep = "\t";
    long width = 6, lskip = 0, startnum = 1;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("b:n:s:v:w:l:E", &arg)) != -1) {
        switch (c) {
        case 'b': bmode = arg; break;
        case 'n': nstyle = arg; break;
        case 's': sep = arg; break;
        case 'w': width = tb_atol(arg); break;
        case 'v': startnum = tb_atol(arg); break;
        case 'l': lskip = tb_atol(arg); break;
        case 'E': break;
        default:
            tb_error("unknown option");
            return 1;
        }
    }
    if (width < 1 || width > 40) {
        tb_error("bad width");
        return 1;
    }
    if (!tb_streq(bmode, "a") && !tb_streq(bmode, "t") && !tb_streq(bmode, "n") &&
        bmode[0] != 'p') {
        tb_error("bad -b '%s'", bmode);
        return 1;
    }
    if (bmode[0] == 'p' && bmode[1] == '\0') {
        tb_error("bad -b 'p': empty regex");
        return 1;
    }
    if (!tb_streq(nstyle, "ln") && !tb_streq(nstyle, "rn") && !tb_streq(nstyle, "rz")) {
        tb_error("bad -n '%s'", nstyle);
        return 1;
    }
    long num = startnum;
    long blanks = 0;
    unsigned long slen = wc_strlen(sep);
    int rc = 0;
    int nfiles = argc - tb_optc;
    int pass;
    for (pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                rc = 1;
                continue;
            }
        }
        char line[4096];
        struct tb_lines r;
        tb_lines_init(&r, fd);
        while (tb_getline(&r, line, (int)sizeof line)) {
            int empty = line[0] == '\0';
            int match;
            if (bmode[0] == 'a')
                match = 1;
            else if (bmode[0] == 'n')
                match = 0;
            else if (bmode[0] == 'p') {
                int ms = 0, me = 0;
                match = ur_bre_search(line, bmode + 1, 0, 0, &ms, &me);
                if (!match)
                    match = 0;
            } else
                match = !empty || (lskip && ++blanks >= lskip);
            if (!empty || match)
                blanks = 0;
            if (match) {
                char nb[48];
                int k = 0;
                long v = num++;
                char digits[24];
                int d = 0;
                int neg = v < 0;
                unsigned long mag = neg ? 0UL - (unsigned long)v : (unsigned long)v;
                if (mag == 0) digits[d++] = '0';
                while (mag > 0) { digits[d++] = (char)('0' + mag % 10); mag /= 10; }
                if (neg) digits[d++] = '-';
                if (k < (int)sizeof nb - 1 && d > (int)width - 1)
                    k = (int)sizeof nb - 1;
                int pad = (int)width - d;
                if (pad < 0) pad = 0;
                if (!tb_streq(nstyle, "ln")) {
                    char padc = tb_streq(nstyle, "rz") ? '0' : ' ';
                    for (int i = 0; i < pad; i++)
                        if (k < 46) nb[k++] = padc;
                }
                for (int i = d - 1; i >= 0 && k < 46; i--)
                    nb[k++] = digits[i];
                if (tb_streq(nstyle, "ln"))
                    for (int i = 0; i < pad; i++)
                        if (k < 46) nb[k++] = ' ';
                nb[k] = '\0';
                tb_puts(nb);
                tb_puts(sep);
            } else {
                for (long i = 0; i < width; i++)
                    tb_putc(' ');
                for (unsigned long i = 0; i < slen; i++)
                    tb_putc(' ');
            }
            tb_puts(line);
            tb_putc('\n');
        }
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    return rc;
}

/* ---- fold -------------------------------------------------------------- */

int tb_fold(int argc, char **argv)
{
    long width = 80;
    int bytes = 0, spaces = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("bsw:", &arg)) != -1) {
        if (c == 'b') bytes = 1;
        else if (c == 's') spaces = 1;
        else if (c == 'w') width = tb_atol(arg);
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    (void)bytes;
    if (width < 1) {
        tb_error("bad width");
        return 1;
    }
    int rc = 0;
    int nfiles = argc - tb_optc;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                rc = 1;
                continue;
            }
        }
        char out[4200];
        int outn = 0, col = 0, lastspace = -1;
        char in[2048];
        for (;;) {
            long r = wc_read(fd, in, sizeof in);
            if (r <= 0)
                break;
            for (long i = 0; i < r; i++) {
                char ch = in[i];
                if (ch == '\n') {
                    if (outn > 0)
                        tb_puts_n(out, (unsigned long)outn);
                    outn = 0;
                    col = 0;
                    lastspace = -1;
                    tb_putc('\n');
                    continue;
                }
                if (ch == '\b' && col > 0)
                    col--;
                int w = 1;
                if (ch == '\t')
                    w = 8 - (col & 7);
                if (col > 0 && col + w > width) {
                    if (spaces && lastspace > 0) {
                        tb_puts_n(out, (unsigned long)lastspace);
                        tb_putc('\n');
                        int rest = outn - lastspace;
                        for (int k = 0; k < rest; k++)
                            out[k] = out[lastspace + k];
                        outn = rest;
                        col = rest;
                        lastspace = -1;
                    } else {
                        tb_puts_n(out, (unsigned long)outn);
                        tb_putc('\n');
                        outn = 0;
                        col = 0;
                        lastspace = -1;
                    }
                }
                if (outn < (int)sizeof out - 1)
                    out[outn++] = ch;
                if (ch == ' ' || ch == '\t')
                    lastspace = outn;
                col += w;
            }
        }
        if (outn > 0)
            tb_puts_n(out, (unsigned long)outn);
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    return rc;
}

/* ---- fmt --------------------------------------------------------------- */

int tb_fmt(int argc, char **argv)
{
    long width = 75;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("w:", &arg)) != -1) {
        if (c == 'w') width = tb_atol(arg);
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    if (width < 1) {
        tb_error("bad width");
        return 1;
    }
    long level = 0;
    char out[2048];
    int outn = 0;
    int nfiles = argc - tb_optc;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                return 1;
            }
        }
        char line[2048];
        struct tb_lines r;
        tb_lines_init(&r, fd);
        while (tb_getline(&r, line, (int)sizeof line)) {
            int idx = 0;
            long count = 0;
            while (line[idx] == ' ' || line[idx] == '\t') {
                if (line[idx] == '\t')
                    count += 8 - (count & 7);
                else
                    count++;
                idx++;
            }
            int indent = idx;
            if (line[idx] == '\0') {
                if (outn > 0) {
                    tb_puts_n(out, (unsigned long)outn);
                    tb_putc('\n');
                    outn = 0;
                }
                tb_putc('\n');
                level = 0;
                continue;
            }
            if (count != level && outn > 0) {
                tb_puts_n(out, (unsigned long)outn);
                tb_putc('\n');
                outn = 0;
            }
            level = count;
            while (line[idx] != '\0') {
                int wstart = idx;
                while (line[idx] != '\0' && line[idx] != ' ' && line[idx] != '\t')
                    idx++;
                int wlen = idx - wstart;
                if (outn > 0 && level + outn + 1 + wlen > width) {
                    tb_puts_n(out, (unsigned long)outn);
                    tb_putc('\n');
                    outn = 0;
                }
                if (outn == 0) {
                    for (int k = 0; k < indent && outn < (int)sizeof out - 1; k++)
                        out[outn++] = line[k];
                } else if (outn < (int)sizeof out - 1) {
                    out[outn++] = ' ';
                }
                for (int k = 0; k < wlen && outn < (int)sizeof out - 1; k++)
                    out[outn++] = line[wstart + k];
                while (line[idx] == ' ' || line[idx] == '\t')
                    idx++;
            }
        }
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    if (outn > 0) {
        tb_puts_n(out, (unsigned long)outn);
        tb_putc('\n');
    }
    return 0;
}

/* ---- strings ----------------------------------------------------------- */

int tb_strings(int argc, char **argv)
{
    long minlen = 4;
    const char *ttype = NULL;
    int show_file = 0, octal = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("t:n:foa", &arg)) != -1) {
        if (c == 't') ttype = arg;
        else if (c == 'n') minlen = tb_atol(arg);
        else if (c == 'f') show_file = 1;
        else if (c == 'o') octal = 1;
        else if (c == 'a') { }
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    if (ttype != NULL && (ttype[0] == '\0' || tb_strchr("oxd", ttype[0]) == NULL)) {
        tb_error("-t needs oxd");
        return 1;
    }
    if (minlen < 1)
        minlen = 1;
    int nfiles = argc - tb_optc;
    int rc = 0;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        const char *name = nfiles ? argv[tb_optc + pass] : "-";
        long fd = tb_open_ro(name);
        if (fd < 0) {
            tb_error("%s: %s", name, tb_errstr(fd));
            rc = 1;
            continue;
        }
        char curb[512];
        int clen = 0, stored = 0;
        unsigned long long off = 0, start = 0;
        char in[2048];
        for (;;) {
            long r = wc_read(fd, in, sizeof in);
            if (r <= 0)
                break;
            for (long i = 0; i < r; i++) {
                unsigned char ch = (unsigned char)in[i];
                int printable = (ch >= 32 && ch <= 126) || ch == '\t';
                if (printable) {
                    if (clen == 0)
                        start = off + (unsigned long long)i;
                    if (stored < (int)sizeof curb - 1)
                        curb[stored++] = (char)ch;
                    clen++;
                } else {
                    if (clen >= (int)minlen) {
                        if (show_file)
                            tb_printf("%s: ", name);
                        if (ttype != NULL || octal) {
                            char t = ttype != NULL ? ttype[0] : 'd';
                            if (t == 'o')
                                tb_printf("%7llo ", start);
                            else if (t == 'x')
                                tb_printf("%7llx ", start);
                            else
                                tb_printf("%7llu ", start);
                        }
                        tb_puts_n(curb, (unsigned long)stored);
                        tb_putc('\n');
                    }
                    clen = 0;
                    stored = 0;
                }
            }
            off += (unsigned long long)r;
        }
        if (clen >= (int)minlen) {
            if (show_file)
                tb_printf("%s: ", name);
            if (ttype != NULL || octal) {
                char t = ttype != NULL ? ttype[0] : 'd';
                if (t == 'o')
                    tb_printf("%7llo ", start);
                else if (t == 'x')
                    tb_printf("%7llx ", start);
                else
                    tb_printf("%7llu ", start);
            }
            tb_puts_n(curb, (unsigned long)stored);
            tb_putc('\n');
        }
        tb_close_ro(fd);
    }
    return rc;
}

/* ---- cmp --------------------------------------------------------------- */

int tb_cmp(int argc, char **argv)
{
    int list = 0, silent = 0;
    long limit = -1;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("lsn:", &arg)) != -1) {
        if (c == 'l') list = 1;
        else if (c == 's') silent = 1;
        else if (c == 'n') limit = tb_atol(arg);
        else if (c == '?') {
            tb_error("unknown option");
            return 2;
        }
    }
    int nargs = argc - tb_optc;
    if (nargs < 1 || nargs > 4) {
        tb_error("usage: cmp [-ls] [-n LEN] FILE1 [FILE2 [SKIP1 [SKIP2]]]");
        return 2;
    }
    const char *n1 = argv[tb_optc];
    const char *n2 = nargs >= 2 ? argv[tb_optc + 1] : "-";
    long skip1 = nargs >= 3 ? tb_atol(argv[tb_optc + 2]) : 0;
    long skip2 = nargs >= 4 ? tb_atol(argv[tb_optc + 3]) : 0;
    if (skip1 < 0 || skip2 < 0) {
        tb_error("invalid skip");
        return 2;
    }
    long fd1 = tb_open_ro(n1);
    if (fd1 < 0) {
        if (!silent)
            tb_error("%s: %s", n1, tb_errstr(fd1));
        return 2;
    }
    long fd2 = tb_open_ro(n2);
    if (fd2 < 0) {
        if (!silent)
            tb_error("%s: %s", n2, tb_errstr(fd2));
        tb_close_ro(fd1);
        return 2;
    }
    char tmp[64];
    for (long s = skip1; s > 0;) {
        long k = s > (long)sizeof tmp ? (long)sizeof tmp : s;
        long r = wc_read(fd1, tmp, (unsigned long)k);
        if (r <= 0)
            break;
        s -= r;
    }
    for (long s = skip2; s > 0;) {
        long k = s > (long)sizeof tmp ? (long)sizeof tmp : s;
        long r = wc_read(fd2, tmp, (unsigned long)k);
        if (r <= 0)
            break;
        s -= r;
    }
    char b1[1024], b2[1024];
    long long byte_no = 1, line_no = 1;
    int rc = 0;
    while (limit != 0) {
        long want = 1024;
        if (limit > 0 && limit < want)
            want = limit;
        long l1 = (long)tb_read_all(fd1, b1, (unsigned long)want);
        long l2 = (long)tb_read_all(fd2, b2, (unsigned long)want);
        if (limit > 0)
            limit -= want;
        long min = l1 < l2 ? l1 : l2;
        for (long i = 0; i < min; i++) {
            if (b1[i] != b2[i]) {
                rc = 1;
                if (list) {
                    tb_printf("%lld %o %o\n", byte_no,
                              (unsigned)(unsigned char)b1[i],
                              (unsigned)(unsigned char)b2[i]);
                } else {
                    if (!silent)
                        tb_printf("%s %s differ: char %lld, line %lld\n",
                                  n1, n2, byte_no, line_no);
                    goto done;
                }
            }
            byte_no++;
            if (b1[i] == '\n')
                line_no++;
        }
        if (l1 != l2) {
            rc = 1;
            if (!silent) {
                if (list)
                    tb_printf("EOF on %s after byte %lld\n", l1 < l2 ? n1 : n2,
                              byte_no - 1);
                else
                    tb_printf("%s: EOF on %s after byte %lld, line %lld\n",
                              tb_cur_tool, l1 < l2 ? n1 : n2, byte_no - 1,
                              line_no - 1);
            }
            break;
        }
        if (l1 < 1)
            break;
    }
done:
    tb_close_ro(fd1);
    tb_close_ro(fd2);
    return rc;
}

/* ---- expand ------------------------------------------------------------ */

static unsigned tabstops[32];
static int tabcount = 0;

static int parse_tablist(const char *s)
{
    int n = 0;
    while (*s != '\0' && n < 32) {
        while (*s == ' ' || *s == ',')
            s++;
        if (!tb_isdigit(*s))
            break;
        unsigned v = 0;
        while (tb_isdigit(*s))
            v = v * 10 + (unsigned)(*s++ - '0');
        if (n > 0 && tabstops[n - 1] >= v) {
            tb_error("bad tablist");
            return -1;
        }
        tabstops[n++] = v;
        while (*s == ' ' || *s == ',')
            s++;
        if (*s == '\0')
            break;
        if (!tb_isdigit(*s) && *s != ',') {
            tb_error("bad tablist");
            return -1;
        }
    }
    if (*s != '\0') {
        tb_error("bad tablist");
        return -1;
    }
    return n;
}

static void expand_one(int fd)
{
    int col = 0, stop = 0;
    char in[1024];
    for (;;) {
        long r = wc_read(fd, in, sizeof in);
        if (r <= 0)
            break;
        for (long i = 0; i < r; i++) {
            char ch = in[i];
            if (ch == '\t') {
                int width;
                if (tabcount < 2) {
                    width = tabcount ? (int)tabstops[0] : 8;
                    width -= col % width;
                } else {
                    width = 1;
                    while (stop < tabcount) {
                        if ((int)tabstops[stop] > col) {
                            width = (int)tabstops[stop] - col;
                            break;
                        }
                        stop++;
                    }
                }
                for (int k = 0; k < width; k++)
                    tb_putc(' ');
                col += width;
                continue;
            }
            if (ch == '\n') {
                col = 0;
                stop = 0;
            } else if (ch == '\b' && col > 0) {
                col--;
            } else {
                col++;
            }
            tb_putc(ch);
        }
    }
}

int tb_expand(int argc, char **argv)
{
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("t:", &arg)) != -1) {
        if (c == 't') {
            tabcount = parse_tablist(arg);
            if (tabcount < 0)
                return 1;
        } else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    int rc = 0;
    int nfiles = argc - tb_optc;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                rc = 1;
                continue;
            }
        }
        expand_one((int)fd);
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    return rc;
}
