/* WindClone — /bin/df: report file system space usage (0.1.573).
 *
 * Since the statfs syscall (SYS_STATFS) the numbers come from the kernel's
 * live stores:
 *   - tmpfs: the writable RAM pool (TMPFS_MAX_FILES slots of TMPFS_FILE_MAX),
 *     used = sum of the live files, free = capacity - used;
 *   - initrd: the read-only boot archive, blocks = module size, free = 0;
 *   - FAT volumes: the driver's real cluster counters, listed in /proc/mounts;
 *   - proc/sysfs: virtual file systems with zero blocks (dashes).
 * No figure is read from /proc/meminfo any more.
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

static void put_left(const char *s, int width)
{
    int n = 0;
    while (s[n] != '\0') {
        n++;
    }
    put_text(s);
    for (int k = n; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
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

static void put_size(uint64_t bytes)
{
    if (opt_human) {
        char b[24];
        dfd_human(bytes, b, (int)sizeof b);
        put_text(b);
    } else {
        put_pad(dfd_blocks(bytes), 10);
    }
}

static void put_dash(int width)
{
    for (int k = 0; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
    wc_write(STDOUT_FILENO, "-", 1);
}

static void show_row(const char *fs, const char *mount,
                     const struct wc_statfs *st)
{
    struct dfd_fs f;
    dfd_fs_calc(st->bsize, st->blocks, st->bfree, st->bavail, &f);
    put_left(fs, 15);
    put_size(f.total_bytes);
    wc_write(STDOUT_FILENO, " ", 1);
    if (f.dash) {
        put_dash(10);
        wc_write(STDOUT_FILENO, " ", 1);
        put_dash(10);
        wc_write(STDOUT_FILENO, " ", 1);
        put_dash(4);
        put_text(" ");
    } else {
        put_size(f.used_bytes);
        wc_write(STDOUT_FILENO, " ", 1);
        put_size(f.avail_bytes);
        wc_write(STDOUT_FILENO, " ", 1);
        put_pad(f.pct, 3);
        put_text("% ");
    }
    put_text(mount);
    put_text("\n");
}

static void header(void)
{
    put_text("Filesystem     1K-blocks    Used Available Use% Mounted on\n");
}

static int show_default(void)
{
    struct wc_statfs st;
    wc_disk_scan();
    header();
    if (wc_statfs("/", &st) == 0)
        show_row("tmpfs", "/", &st);
    if (wc_statfs("/etc/passwd", &st) == 0) {
        put_left("initrd", 15);
        struct dfd_fs f;
        dfd_fs_calc(st.bsize, st.blocks, st.bfree, st.bavail, &f);
        put_size(f.total_bytes);
        wc_write(STDOUT_FILENO, " ", 1);
        put_size(f.used_bytes);
        wc_write(STDOUT_FILENO, " ", 1);
        put_size(f.avail_bytes);
        wc_write(STDOUT_FILENO, " ", 1);
        put_pad(f.pct, 3);
        put_text("% / (initrd, lecture seule)\n");
    }
    if (wc_statfs("/proc", &st) == 0)
        show_row("proc", "/proc", &st);
    if (wc_statfs("/sys", &st) == 0)
        show_row("sysfs", "/sys", &st);

    static char text[4096];
    long n = ut_read_file("/proc/mounts", text, (int)sizeof text - 1);
    if (n > 0) {
        text[n] = '\0';
        const char *cur = text;
        char mp[UT_PATH_MAX], ftype[32];
        char seen[24][UT_PATH_MAX];
        int nseen = 0;
        while (dfd_next_mount(text, &cur, mp, (int)sizeof mp,
                              ftype, (int)sizeof ftype)) {
            if (wc_streq(mp, "/"))
                continue;               /* tmpfs root + initrd were shown above */
            int dup = 0;
            for (int k = 0; k < nseen; k++)
                if (wc_streq(seen[k], mp)) { dup = 1; break; }
            if (dup)
                continue;
            if (nseen < 24) {
                int z = 0;
                while (mp[z] != '\0' && z < UT_PATH_MAX - 1) {
                    seen[nseen][z] = mp[z];
                    z++;
                }
                seen[nseen][z] = '\0';
                nseen++;
            }
            struct wc_statfs fs;
            if (wc_statfs(mp, &fs) != 0)
                continue;
            if (wc_streq(ftype, "devtmpfs")) {
                fs.blocks = 0;              /* virtual tree: show dashes */
            }
            const char *label = fs.fstype[0] ? fs.fstype : ftype;
            if (wc_streq(ftype, "proc") || wc_streq(ftype, "sysfs") ||
                wc_streq(ftype, "devtmpfs"))
                label = ftype;
            show_row(label, mp, &fs);
        }
    }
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
    wc_disk_scan();
    if (i >= argc) {
        rc = show_default();
    } else {
        header();
        for (; i < argc; i++) {
            struct wc_statfs st;
            struct wc_stat pst;
            if (wc_stat(argv[i], &pst) != 0) {
                ut_err("df: ");
                ut_err(argv[i]);
                ut_err(": No such file or directory\n");
                rc = 1;
                continue;
            }
            if (wc_statfs(argv[i], &st) != 0) {
                ut_err("df: cannot statfs '");
                ut_err(argv[i]);
                ut_err("'\n");
                rc = 1;
                continue;
            }
            show_row(st.fstype[0] ? st.fstype : "?", argv[i], &st);
        }
    }
    wc_exit(rc);
}
