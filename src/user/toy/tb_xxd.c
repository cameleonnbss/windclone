/* WindClone — xxd adapted from toybox 0.8.12 (0BSD).
 *
 * Source: toys/other/xxd.c
 *   Copyright 2015 The Android Open Source Project
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: wcabi syscalls instead of stdio, a small
 * scanning helper replaces fscanf/ungetc/feof, static line buffer instead of
 * malloc'd stdio buffers.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

static long opt_s, opt_g, opt_o, opt_l, opt_c;
static int opt_e, opt_i, opt_p, opt_r;

static void xxd_dump(long fd)
{
    char buf[4096];
    long long pos = 0, limit = opt_l;
    if (opt_s > 0) {
        long long left = opt_s;
        while (left > 0) {
            long r = wc_read(fd, buf, (unsigned long)(left > (long long)sizeof buf ? (long long)sizeof buf : left));
            if (r <= 0) {
                pos = opt_s;
                left = 0;
                break;
            }
            pos += r;
            left -= r;
        }
        if (opt_l)
            limit += opt_s;
    }
    long c = opt_c;
    for (;;) {
        long want = c;
        if (limit && limit - pos < want)
            want = (long)(limit - pos);
        if (want <= 0)
            break;
        long len = wc_read(fd, buf, (unsigned long)want);
        if (len <= 0)
            break;
        if (!opt_p)
            tb_printf("%08llx: ", opt_o + pos);
        pos += len;
        int space = 2 * (int)opt_c;
        space += opt_g ? (int)((opt_c + opt_g - 1) / opt_g + 1) : 2;
        int i, j;
        for (i = 0, j = 1; i < len;) {
            if (opt_e && j == 1 && (len - i) < opt_g) {
                for (int k = 0; k < (opt_g - (len - i)); k++) {
                    tb_puts("  ");
                    space -= 2;
                    j++;
                }
            }
            tb_printf("%02x", (unsigned char)buf[opt_e ? (i + opt_g - j) : i]);
            space -= 2;
            i++;
            j += 2;
            if (!opt_p && opt_g && !(i % opt_g)) {
                tb_putc(' ');
                space--;
                j = 1;
            }
        }
        if (!opt_p) {
            tb_printf("%*s", space, "");
            for (i = 0; i < len; i++) {
                unsigned char ch = (unsigned char)buf[i];
                tb_putc((ch >= ' ' && ch <= '~') ? ch : '.');
            }
        }
        if (opt_c || !opt_p)
            tb_putc('\n');
    }
    if (!opt_c && opt_p)
        tb_putc('\n');
}

static void xxd_include(long fd)
{
    long c = 1;
    char buf[4096];
    for (;;) {
        long len = wc_read(fd, buf, sizeof buf);
        if (len <= 0)
            break;
        for (long i = 0; i < len; i++) {
            tb_printf("%s0x%02x", c > 1 ? ", " : "  ", (unsigned char)buf[i]);
            if (c++ == opt_c) {
                tb_puts(",\n");
                c = 1;
            }
        }
    }
    if (c > 1)
        tb_putc('\n');
}

static int dehex(int ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return ch == '\n' ? -2 : -1;
}

static void xxd_reverse(long fd)
{
    char line[4096];
    struct tb_lines r;
    tb_lines_init(&r, fd);
    long long current_pos = 0;
    if (opt_i) {
        while (tb_getline(&r, line, (int)sizeof line)) {
            const char *p = line;
            while (*p != '\0') {
                while (*p == ' ' || *p == ',' || *p == '\t')
                    p++;
                if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
                    break;
                int n = dehex((unsigned char)p[2]);
                int m = dehex((unsigned char)p[3]);
                if (n < 0 || m < 0)
                    break;
                tb_putc((n << 4) | m);
                p += 4;
                while (*p == ' ' || *p == ',')
                    p++;
            }
        }
        return;
    }
    int first_line = 1;
    while (tb_getline(&r, line, (int)sizeof line)) {
        const char *p = line;
        int col = 0;
        if (!opt_p) {
            if (first_line)
                first_line = 0;
            else if (*p == '\0')
                continue;
            while (*p == ' ')
                p++;
            const char *q = p;
            long long pos = 0;
            int any = 0;
            while (*q != '\0') {
                int d = dehex((unsigned char)*q);
                if (d < 0)
                    break;
                pos = pos * 16 + d;
                any = 1;
                q++;
            }
            if (!any)
                continue;
            if (*q != ':' && *q != ' ')
                continue;
            if (pos != current_pos) {
                if (wc_lseek(STDOUT_FILENO, (long)pos, WC_SEEK_SET) < 0) {
                    tb_error("seek %llx failed", pos);
                    return;
                }
                current_pos = pos;
            }
            p = q + 1;
        }
        while (*p != '\0' && (opt_p || !opt_c || col < opt_c)) {
            while (*p == ' ')
                p++;
            if (*p == '\0')
                break;
            int n1 = dehex((unsigned char)p[0]);
            if (n1 < 0) {
                if (opt_p) {
                    p++;
                    continue;
                }
                break;
            }
            int n2 = dehex((unsigned char)p[1]);
            if (n2 < 0)
                break;
            tb_putc((n1 << 4) | n2);
            p += 2;
            col++;
            current_pos++;
            while (*p == ' ')
                p++;
        }
    }
}

int tb_xxd(int argc, char **argv)
{
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("c:eg:il:o:prs:", &arg)) != -1) {
        switch (c) {
        case 'c': opt_c = tb_atol(arg); break;
        case 'e': opt_e = 1; break;
        case 'g': opt_g = tb_atol(arg); break;
        case 'i': opt_i = 1; break;
        case 'l': opt_l = tb_atol(arg); break;
        case 'o': opt_o = tb_atol(arg); break;
        case 'p': opt_p = 1; break;
        case 'r': opt_r = 1; break;
        case 's': opt_s = tb_atol(arg); break;
        default:
            tb_error("usage: xxd [-cglos N] [-eipr] [FILE]");
            return 1;
        }
    }
    if ((opt_r && opt_s) || (opt_r && opt_e) ||
        (opt_c && (opt_c < 0 || opt_c > 256))) {
        tb_error("bad options");
        return 1;
    }
    if (!opt_c)
        opt_c = opt_p ? 30 : opt_i ? 12 : 16;
    if (opt_e && !opt_g)
        opt_g = 4;
    if (opt_p && !opt_g)
        opt_g = opt_c;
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
        if (opt_r)
            xxd_reverse(fd);
        else if (opt_i)
            xxd_include(fd);
        else
            xxd_dump(fd);
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    return rc;
}
