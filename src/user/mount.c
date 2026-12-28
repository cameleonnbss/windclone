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

static int parse_size(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    int any = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned long)(*s - '0'); s++; any = 1; }
    if (!any)
        return -1;
    if (*s == 'k' || *s == 'K') { v *= 1024UL; s++; }
    else if (*s == 'm' || *s == 'M') { v *= 1024UL * 1024UL; s++; }
    else if (*s == 'g' || *s == 'G') { v *= 1024UL * 1024UL * 1024UL; s++; }
    else { v *= 1024UL; }                 /* bare number = KiB */
    if (*s != '\0')
        return -1;
    *out = v;
    return 0;
}

static int parse_opts(const char *opts, unsigned long *quota)
{
    /* comma-separated; recognise size=N */
    while (*opts) {
        const char *e = opts;
        while (*e && *e != ',') e++;
        if (e - opts > 5 && opts[0] == 's' && opts[1] == 'i' && opts[2] == 'z' &&
            opts[3] == 'e' && opts[4] == '=') {
            char tmp[32];
            int n = (int)(e - opts - 5);
            if (n >= (int)sizeof tmp) return -1;
            for (int k = 0; k < n; k++) tmp[k] = opts[5 + k];
            tmp[n] = '\0';
            if (parse_size(tmp, quota) != 0) return -1;
        }
        opts = *e == ',' ? e + 1 : e;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    const char *filter = NULL;
    unsigned long quota = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-') {
        if (wc_streq(argv[i], "-t") && i + 1 < argc) { filter = argv[++i]; i++; continue; }
        if (wc_streq(argv[i], "-o") && i + 1 < argc) {
            if (parse_opts(argv[i + 1], &quota) != 0) {
                err("mount: invalid -o option\n");
                wc_exit(2);
            }
            i += 2; continue;
        }
        if (wc_streq(argv[i], "--")) { i++; break; }
        err("usage: mount [-t TYPE] [-o size=SIZE] [SOURCE] TARGET\n");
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
    long r = wc_mount_opts(src, tgt, type, quota);
    if (r < 0) {
        err("mount: ");
        err(tgt);
        err(r == -17 ? ": already mounted or busy\n" : ": failed\n");
        wc_exit(1);
    }
    wc_exit(0);
}
