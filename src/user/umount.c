/* WindClone — /bin/umount: remove a runtime mount from the kernel and drop
 * the files that lived under it.  SPDX-License-Identifier: MIT */
#include "utools.h"

static void err(const char *s) { wc_write(STDERR_FILENO, s, wc_strlen(s)); }

void _start(int argc, char **argv)
{
    const char *target = NULL;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-l") || wc_streq(argv[i], "-f"))
            continue;
        target = argv[i];
    }
    if (target == NULL) {
        err("usage: umount TARGET\n");
        wc_exit(2);
    }
    long r = wc_umount(target);
    if (r < 0) {
        err("umount: ");
        err(target);
        err(": not mounted or busy\n");
        wc_exit(1);
    }
    wc_exit(0);
}
