/* WindClone — /bin/stat: show metadata for files and symbolic links.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void put_octal(unsigned mode)
{
    char buf[8];
    int n = 0;
    buf[n++] = '0';
    unsigned v = mode & 07777u;
    char tmp[8];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < 8) {
        tmp[t++] = (char)('0' + (v & 7u));
        v >>= 3;
    }
    while (t > 0)
        buf[n++] = tmp[--t];
    wc_write(STDOUT_FILENO, buf, (unsigned long)n);
}

void _start(int argc, char **argv)
{
    int follow = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 'L')
                follow = 1;
            else {
                ut_err2("stat: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (i >= argc) {
        wc_puts("usage: stat [-L] FILE...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        struct wc_stat st;
        long r = follow ? wc_stat(argv[i], &st) : wc_lstat(argv[i], &st);
        if (r < 0) {
            ut_err2("stat: cannot stat '", argv[i]);
            rc = 1;
            continue;
        }
        int link = !follow &&
                   (st.type == WC_ENTRY_LINK || (st.mode & WC_S_IFLNK) == WC_S_IFLNK);
        int dir = st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0;
        int chr = (st.mode & WC_S_IFCHR) == WC_S_IFCHR;
        wc_puts("  File: ");
        wc_puts(argv[i]);
        wc_puts("\n  Size: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.size);
        wc_puts("\n  Mode: ");
        put_octal(st.mode);
        wc_puts("\n  Uid: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.uid);
        wc_puts("  Gid: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.gid);
        wc_puts("\n  Type: ");
        if (link)
            wc_puts("symbolic link");
        else if (dir)
            wc_puts("directory");
        else if (chr)
            wc_puts("character device");
        else
            wc_puts("regular file");
        wc_puts("\n");
        wc_puts("  Mtime: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.mtime);
        wc_puts("\n");
        if (link) {
            char target[UT_PATH_MAX];
            long n = wc_readlink(argv[i], target, sizeof target);
            if (n >= 0) {
                wc_puts("  Link: -> ");
                wc_write(STDOUT_FILENO, target, (unsigned long)n);
                wc_puts("\n");
            }
        }
    }
    wc_exit(rc);
}
