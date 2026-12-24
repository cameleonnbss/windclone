/* WindClone — /bin/rmdir: remove empty directories.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

void _start(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--"))
        i++;
    if (i >= argc) {
        wc_puts("usage: rmdir DIRECTORY...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        if (wc_rmdir(argv[i]) != 0) {
            ut_err2("rmdir: failed to remove '", argv[i]);
            ut_err("rmdir: Directory not empty or missing\n");
            rc = 1;
        }
    }
    wc_exit(rc);
}
