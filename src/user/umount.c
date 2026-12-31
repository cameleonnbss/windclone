/* WindClone — /bin/umount: remove a runtime mount from the kernel and drop
 * the files that lived under it.  SPDX-License-Identifier: MIT */
#include "utools.h"

static void err(const char *s) { wc_write(STDERR_FILENO, s, wc_strlen(s)); }

void _start(int argc, char **argv)
{
    const char *target = NULL;
    int lazy = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-l")) { lazy = 1; continue; }
        if (wc_streq(argv[i], "-f")) { lazy = 1; continue; }
        target = argv[i];
    }
    if (target == NULL) {
        err("usage: umount [-l] TARGET\n");
        wc_exit(2);
    }
    char resolved[128];
    const char *use = target;
    if (wc_strnlen(target, 4) >= 4 && target[0] == '/' && target[1] == 'd' &&
        target[2] == 'e' && target[3] == 'v') {
        long fd = wc_open("/proc/mounts");
        if (fd >= 0) {
            char buf[2048];
            long n = wc_read(fd, buf, sizeof buf - 1);
            wc_close(fd);
            if (n > 0) {
                buf[n] = '\0';
                long p = 0;
                while (p < n) {
                    long e = p;
                    while (e < n && buf[e] != '\n') e++;
                    long f = p;
                    while (f < e && buf[f] != ' ') f++;
                    if ((int)(f - p) == (int)wc_strlen(target)) {
                        int same = 1;
                        for (int k = 0; target[k]; k++)
                            if (buf[p + k] != target[k]) { same = 0; break; }
                        if (same) {
                            long m = f;
                            while (m < e && buf[m] == ' ') m++;
                            int z = 0;
                            while (m < e && buf[m] != ' ' && z < 127)
                                resolved[z++] = buf[m++];
                            resolved[z] = '\0';
                            if (z > 0 && resolved[0] == '/') use = resolved;
                        }
                    }
                    p = e < n ? e + 1 : n;
                }
            }
        }
    }
    long r = wc_umount_opts(use, lazy ? 1 : 0);
    if (r < 0) {
        err("umount: ");
        err(target);
        err(r == -16 ? ": busy\n" : ": not mounted or busy\n");
        wc_exit(1);
    }
    wc_exit(0);
}
