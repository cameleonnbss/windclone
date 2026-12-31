/* WindClone — base64/base32 adapted from toybox 0.8.12 (0BSD).
 *
 * Source: toys/other/base64.c
 *   Copyright 2014 Rob Landley <rob@landley.net>
 *   See https://tools.ietf.org/html/rfc4648
 * Licence: 0BSD (see vendor/toybox/LICENSE.txt).
 * Modifications for WindClone: wcabi syscalls instead of stdio/malloc,
 * static alphabet/buffer tables and explicit output buffering.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

static void wraput(char c, int *x, long wrap, unsigned long long *total)
{
    tb_putc(c);
    (*total)++;
    if (wrap && ++*x == wrap) {
        *x = 0;
        tb_putc('\n');
    }
}

static int base_one(long fd, int decode, int ignore, long wrap, int n,
                    int align, const char *alpha)
{
    unsigned long long total = 0;   /* output characters, as toybox counts */
    unsigned out = 0;
    int bits = 0, x = 0;
    char buf[2048];
    for (;;) {
        long len = wc_read(fd, buf, sizeof buf);
        if (len < 0)
            return 1;
        if (len == 0) {
            if (!decode) {
                if (bits)
                    wraput(alpha[out << (n - bits)], &x, wrap, &total);
                while (total & (unsigned)align)
                    wraput('=', &x, wrap, &total);
                if (x && wrap)
                    tb_putc('\n');
            }
            return 0;
        }
        for (long i = 0; i < len; i++) {
            unsigned char ch = (unsigned char)buf[i];
            if (decode) {
                if (ch == '=')
                    return 0;
                const char *p = tb_strchr(alpha, ch);
                if (p != NULL) {
                    out = (out << n) + (unsigned)(p - alpha);
                    bits += n;
                    if (bits >= 8) {
                        tb_putc((int)(out >> (bits -= 8)));
                        out &= (1U << bits) - 1;
                    }
                    continue;
                }
                if (ch == '\n' || ignore)
                    continue;
                return 1;
            }
            out = (out << 8) + ch;
            bits += 8;
            while (bits >= n) {
                wraput(alpha[out >> (bits -= n)], &x, wrap, &total);
                out &= (1U << bits) - 1;
            }
        }
    }
}

int tb_base64(int argc, char **argv, int base32)
{
    int decode = 0, ignore = 0;
    long wrap = 76;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("diw:", &arg)) != -1) {
        if (c == 'd') decode = 1;
        else if (c == 'i') ignore = 1;
        else if (c == 'w') wrap = tb_atol(arg);
        else if (c == '?') {
            tb_error("unknown option");
            return 1;
        }
    }
    const char *alpha = base32
        ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"
        : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int n = base32 ? 5 : 6;
    int align = base32 ? 7 : 3;
    int rc = 0;
    int nfiles = argc - tb_optc;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles && tb_strcmp(argv[tb_optc + pass], "-") != 0) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                rc = 1;
                continue;
            }
        }
        if (base_one(fd, decode, ignore, wrap, n, align, alpha) != 0)
            rc = 1;
        if (fd != STDIN_FILENO)
            tb_close_ro(fd);
    }
    return rc;
}
