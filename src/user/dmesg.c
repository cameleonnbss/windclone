/* WindClone — /bin/dmesg: print the recent kernel message ring (0.1.823).
 *
 * The ring lives in the kernel (src/kernel/kernel/log.c, last 48 messages),
 * exposed read-only as /proc/kmsg.  No arguments needed; `--` is accepted.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"

void _start(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "--"))
            continue;
        if (wc_streq(argv[i], "-h") || wc_streq(argv[i], "--help")) {
            wc_puts("usage: dmesg\n");
            wc_exit(0);
        }
        ut_err("dmesg: unsupported option\n");
        ut_err("usage: dmesg\n");
        wc_exit(2);
    }
    long fd = wc_open("/proc/kmsg");
    if (fd < 0) {
        ut_err("dmesg: cannot read kernel log (/proc/kmsg)\n");
        wc_exit(1);
    }
    char buf[1024];
    long r;
    while ((r = wc_read(fd, buf, sizeof buf)) > 0) {
        long off = 0;
        while (off < r) {
            long w = wc_write(STDOUT_FILENO, buf + off, (unsigned long)(r - off));
            if (w <= 0)
                break;
            off += w;
        }
    }
    wc_close(fd);
    if (r < 0) {
        ut_err("dmesg: read error\n");
        wc_exit(1);
    }
    wc_exit(0);
}
