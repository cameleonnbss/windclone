/* WindClone — /bin/readlink: print the target of a symbolic link.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

void _start(int argc, char **argv)
{
    if (argc < 2) {
        wc_puts("usage: readlink LINK...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char buf[UT_PATH_MAX];
        long n = wc_readlink(argv[i], buf, sizeof buf);
        if (n < 0) {
            ut_err2("readlink: not a symbolic link: ", argv[i]);
            rc = 1;
            continue;
        }
        wc_write(STDOUT_FILENO, buf, (unsigned long)n);
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_exit(rc);
}
