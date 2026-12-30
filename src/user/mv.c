/* WindClone — /bin/mv: rename or move files and directories.
 *   mv [-f] [-i] [-p] SOURCE... DEST
 * A rename keeps timestamps, ownership and mode.  If the rename is refused
 * (for example across mounts), a regular file is copied and its dates are
 * restored with utimensat (0.1.699) before the source is removed.  -p is
 * accepted for scripts that ask for it explicitly: mv always keeps dates.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "locale_user.h"

static void mv_set_times(const char *dst, const struct wc_stat *st)
{
    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)st->atime;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = (int64_t)st->mtime;
    ts[1].tv_nsec = 0;
    (void)wc_utimensat(dst, ts, 0);
}

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--preserve")) {
            i++;
            continue;
        }
        if (argv[i][1] == '-') {
            ut_err2("mv: invalid option '", argv[i]);
            wc_exit(2);
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'f' || c == 'i' || c == 'p') {
                /* -f/-i: overwrite policy is fixed; -p: dates always kept */
            } else {
                ut_err2("mv: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    int n = argc - i;
    if (n < 2) {
        wc_puts("usage: mv SOURCE... DEST\n");
        wc_exit(2);
    }
    const char *dst = argv[argc - 1];
    int dst_is_dir = ut_is_dir(dst);
    if (n > 2 && !dst_is_dir) {
        ut_err2("mv: target '", dst);
        ut_err("mv: target is not a directory\n");
        wc_exit(1);
    }
    int rc = 0;
    for (int k = i; k < argc - 1; k++) {
        struct wc_stat st;
        long sr = wc_stat(argv[k], &st);
        if (sr < 0) {
            ut_err3("mv: cannot stat '", argv[k], "': ");
            char msg[LOC_VAL_MAX];
            loc_strerror(sr, msg, (int)sizeof msg);
            ut_err(msg);
            ut_err("\n");
            rc = 1;
            continue;
        }
        char target[UT_PATH_MAX];
        if (dst_is_dir) {
            ut_join(target, sizeof target, dst, ut_base(argv[k]));
        } else {
            int p = 0;
            for (; dst[p] != '\0' && p < (int)sizeof target - 1; p++)
                target[p] = dst[p];
            target[p] = '\0';
        }
        if (wc_rename(argv[k], target) != 0) {
            int is_dir = st.type == WC_ENTRY_DIR ||
                         (st.mode & WC_S_IFDIR) != 0;
            int cr = is_dir ? -1 : ut_copy_file(argv[k], target, 0);
            if (!is_dir && cr == 0) {
                mv_set_times(target, &st);
                wc_unlink(argv[k]);
            } else {
                ut_err3("mv: cannot move '", argv[k], "': ");
                if (!is_dir) {
                    if (cr == WC_ENOTEMPTY)
                        ut_err("Directory not empty\n");
                    else
                        ut_err(ut_err_text(cr));
                    if (cr != WC_ENOTEMPTY)
                        ut_err("\n");
                } else {
                    ut_err("cannot move directory across mounts\n");
                }
                rc = 1;
            }
        }
    }
    wc_exit(rc);
}
