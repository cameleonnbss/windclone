/* WindClone — /bin/df: report file system space usage (0.1.560).
 *
 * The kernel does not expose per-file-system counters (no statfs syscall), so
 * this tool reports what is real: the RAM-backed writable store (tmpfs) from
 * /proc/meminfo, and the read-only initrd archive with dashes.  There is no
 * invented FAT/VFS free-space number.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "dfdu_core.h"

static int opt_human;

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void put_pad(uint64_t v, int width)
{
    char d[24];
    int n = 0;
    if (v == 0)
        d[n++] = '0';
    while (v > 0 && n < (int)sizeof d) {
        d[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    for (int k = n; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
    while (n > 0) {
        char c = d[--n];
        wc_write(STDOUT_FILENO, &c, 1);
    }
}

static void put_size(uint64_t kb)
{
    if (opt_human) {
        char b[24];
        dfd_human(kb * 1024ULL, b, (int)sizeof b);
        put_text(b);
    } else {
        put_pad(kb, 10);
    }
}

static void put_dash(int width)
{
    for (int k = 0; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
    wc_write(STDOUT_FILENO, "-", 1);
}

static int show(const char *mount)
{
    static char text[4096];
    long n = ut_read_file("/proc/meminfo", text, (int)sizeof text - 1);
    if (n < 0) {
        ut_err("df: cannot read /proc/meminfo\n");
        return 1;
    }
    text[n] = '\0';
    uint64_t total = 0, free_kb = 0, avail = 0;
    if (!dfd_meminfo(text, &total, &free_kb, &avail)) {
        ut_err("df: no MemTotal in /proc/meminfo\n");
        return 1;
    }
    uint64_t used = total > free_kb ? total - free_kb : 0;
    if (avail > total)
        avail = total;
    put_text("Filesystem     1K-blocks    Used Available Use% Mounted on\n");
    put_text("tmpfs           ");
    put_size(total);
    wc_write(STDOUT_FILENO, " ", 1);
    put_size(used);
    wc_write(STDOUT_FILENO, " ", 1);
    put_size(avail);
    wc_write(STDOUT_FILENO, " ", 1);
    put_pad(dfd_pct(total, used), 3);
    put_text("% ");
    put_text(mount);
    put_text(" (tmpfs)\n");
    put_text("initrd          ");
    put_dash(10);
    wc_write(STDOUT_FILENO, " ", 1);
    put_dash(7);
    wc_write(STDOUT_FILENO, " ", 1);
    put_dash(9);
    wc_write(STDOUT_FILENO, " ", 1);
    put_dash(3);
    put_text("  / (initrd, lecture seule)\n");
    return 0;
}

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-h"))
            opt_human = 1;
        else if (wc_streq(argv[i], "-k"))
            ;
        else {
            ut_err2("df: invalid option '", argv[i]);
            ut_err("usage: df [-hk] [PATH...]\n");
            wc_exit(2);
        }
        i++;
    }
    int rc = 0;
    if (i >= argc) {
        rc = show("/");
    } else {
        for (; i < argc; i++) {
            struct wc_stat st;
            if (wc_stat(argv[i], &st) != 0) {
                ut_err("df: cannot access '");
                ut_err(argv[i]);
                ut_err("'\n");
                rc = 1;
                continue;
            }
            if (show(argv[i]) != 0)
                rc = 1;
        }
    }
    wc_exit(rc);
}
