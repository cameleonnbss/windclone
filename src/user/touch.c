/* WindClone — /bin/touch: create a file if it does not exist.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

void _start(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--"))
        i++;
    if (i >= argc) {
        wc_puts("usage: touch FILE...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        if (ut_exists(argv[i]))
            continue;
        long fd = wc_open_flags(argv[i], WC_O_WRONLY | WC_O_CREAT);
        if (fd < 0) {
            ut_err2("touch: cannot touch '", argv[i]);
            rc = 1;
            continue;
        }
        wc_close(fd);
    }
    wc_exit(rc);
}
