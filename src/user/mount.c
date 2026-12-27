/* WindClone — /bin/mount: list mounts from /proc/mounts or mount a tmpfs.
 *   mount [-t TYPE]                 list /proc/mounts, optional type filter
 *   mount -t tmpfs [SOURCE] TARGET  add a real runtime mount in the kernel
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void err(const char *s) { wc_write(STDERR_FILENO, s, wc_strlen(s)); }

static int field3_is(const char *line, int len, const char *type)
{
    int f = 0;
    int tlen = (int)wc_strlen(type);
    int start = 0;
    for (int i = 0; i <= len; i++) {
        if (i == len || line[i] == ' ' || line[i] == '\t') {
            if (f == 2) {
                if (i - start != tlen) return 0;
                for (int k = 0; k < tlen; k++)
                    if (line[start + k] != type[k]) return 0;
                return 1;
            }
            f++;
            while (i + 1 < len && (line[i + 1] == ' ' || line[i + 1] == '\t')) i++;
            start = i + 1;
        }
    }
    return 0;
}

static int list_mounts(const char *filter)
{
    long fd = wc_open("/proc/mounts");
    if (fd < 0) {
        err("mount: cannot read /proc/mounts\n");
        return 1;
    }
    static char buf[4096];
    long n = 0, got;
    while (n < (long)sizeof buf - 1 &&
           (got = wc_read(fd, buf + n, (unsigned long)(sizeof buf - 1 - n))) > 0)
        n += got;
    wc_close(fd);
    int p = 0;
    while (p < n) {
        int e = p;
        while (e < n && buf[e] != '\n') e++;
        int len = e - p;
        if (len > 0 && buf[e - 1] == '\r') len--;
        if (filter == NULL || field3_is(buf + p, len, filter)) {
            wc_write(STDOUT_FILENO, buf + p, (unsigned long)len);
            wc_write(STDOUT_FILENO, "\n", 1);
        }
        p = e < n ? e + 1 : n;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    const char *filter = NULL;
    int i = 1;
    while (i < argc && argv[i][0] == '-') {
        if (wc_streq(argv[i], "-t") && i + 1 < argc) { filter = argv[++i]; i++; continue; }
        if (wc_streq(argv[i], "-o") && i + 1 < argc) { i += 2; continue; }
        if (wc_streq(argv[i], "--")) { i++; break; }
        err("usage: mount [-t TYPE] [SOURCE] TARGET\n");
        wc_exit(2);
    }
    int left = argc - i;
    if (left == 0)
        wc_exit(list_mounts(filter));
    const char *src, *tgt;
    if (left == 1) {
        if (filter == NULL) {
            err("usage: mount -t TYPE [SOURCE] TARGET\n");
            wc_exit(2);
        }
        src = filter;
        tgt = argv[i];
    } else if (left == 2) {
        src = argv[i];
        tgt = argv[i + 1];
    } else {
        err("usage: mount -t TYPE [SOURCE] TARGET\n");
        wc_exit(2);
    }
    const char *type = filter != NULL ? filter : "tmpfs";
    long r = wc_mount(src, tgt, type);
    if (r < 0) {
        err("mount: ");
        err(tgt);
        err(": failed\n");
        wc_exit(1);
    }
    wc_exit(0);
}
