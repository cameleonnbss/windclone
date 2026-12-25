/* WindClone — /bin/umask: print or set the file-creation mask.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void print_mask(long m)
{
    char buf[5];
    buf[0] = '0';
    unsigned v = (unsigned)m & 0777u;
    buf[1] = (char)('0' + ((v >> 6) & 7u));
    buf[2] = (char)('0' + ((v >> 3) & 7u));
    buf[3] = (char)('0' + (v & 7u));
    buf[4] = '\0';
    wc_puts(buf);
    wc_puts("\n");
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        print_mask(wc_umask(-1));
        wc_exit(0);
    }
    long v = 0;
    for (int i = 0; argv[1][i] != '\0'; i++) {
        char c = argv[1][i];
        if (c < '0' || c > '7') {
            ut_err2("umask: invalid mask '", argv[1]);
            wc_exit(2);
        }
        v = (v << 3) | (c - '0');
        if (v > 0777) {
            ut_err2("umask: invalid mask '", argv[1]);
            wc_exit(2);
        }
    }
    wc_umask(v);
    wc_exit(0);
}
