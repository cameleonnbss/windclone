/* WindClone — /bin/cp: copy files, and directories with -r.
 *   cp [-r] [-p] SOURCE... DEST
 * -p / --preserve keeps the source modification and access times
 * (utimensat since 0.1.699) and the directory permission bits; -a implies
 * -r -p.  SPDX-License-Identifier: MIT */
#include "utools.h"
#include "locale_user.h"

static void cp_set_times(const char *dst, const struct wc_stat *st)
{
    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)st->atime;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = (int64_t)st->mtime;
    ts[1].tv_nsec = 0;
    (void)wc_utimensat(dst, ts, 0);
}

static int copy_any(const char *src, const char *dst, int recursive,
                    int preserve)
{
    struct wc_stat st;
    long sr = wc_stat(src, &st);
    if (sr < 0) {
        ut_err3("cp: cannot stat '", src, "': ");
        char msg[LOC_VAL_MAX];
        loc_strerror(sr, msg, (int)sizeof msg);
        ut_err(msg);
        ut_err("\n");
        return 1;
    }
    if (st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0) {
        if (!recursive) {
            ut_err2("cp: -r not specified; omitting directory '", src);
            return 1;
        }
        long mk = wc_mkdir(dst, 0777);
        if (mk != 0 && !ut_is_dir(dst)) {
            ut_err3("cp: cannot create directory '", dst, "': ");
            char msg[LOC_VAL_MAX];
            loc_strerror(mk, msg, (int)sizeof msg);
            ut_err(msg);
            ut_err("\n");
            return 1;
        }
        int rc = 0;
        struct wc_dirent de;
        for (unsigned long i = 0; i < 512; i++) {
            if (wc_readdir(src, i, &de) != 0)
                break;
            unsigned long l = wc_strnlen(de.name, sizeof de.name);
            if (l == 0 || (l == 1 && de.name[0] == '.') ||
                (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
                continue;
            char s[UT_PATH_MAX], d[UT_PATH_MAX];
            ut_join(s, sizeof s, src, de.name);
            ut_join(d, sizeof d, dst, de.name);
            if (copy_any(s, d, 1, preserve) != 0)
                rc = 1;
        }
        if (preserve && rc == 0) {
            (void)wc_chmod(dst, (long)(st.mode & 0777u));
            cp_set_times(dst, &st);
        }
        return rc;
    }
    int cr = ut_copy_file(src, dst, 0);
    if (cr != 0) {
        ut_err3("cp: cannot copy '", src, "' to '");
        ut_err(dst);
        ut_err("': ");
        if (cr == WC_ENOTEMPTY)
            ut_err("Directory not empty\n");
        else {
            ut_err(ut_err_text(cr));
            ut_err("\n");
        }
        return 1;
    }
    if (preserve)
        cp_set_times(dst, &st);
    return 0;
}

void _start(int argc, char **argv)
{
    int recursive = 0;
    int preserve = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--preserve")) {
            preserve = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--recursive")) {
            recursive = 1;
            i++;
            continue;
        }
        if (argv[i][1] == '-') {
            ut_err2("cp: invalid option '", argv[i]);
            wc_exit(2);
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'r' || c == 'R') {
                recursive = 1;
            } else if (c == 'p') {
                preserve = 1;
            } else if (c == 'a') {
                recursive = 1;
                preserve = 1;
            } else if (c == 'f') {
                /* overwrite without prompting: always the default here */
            } else {
                ut_err2("cp: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    int n = argc - i;
    if (n < 2) {
        wc_puts("usage: cp [-r] [-p] SOURCE... DEST\n");
        wc_exit(2);
    }
    const char *dst = argv[argc - 1];
    int dst_is_dir = ut_is_dir(dst);
    if (n > 2 && !dst_is_dir) {
        ut_err2("cp: target '", dst);
        ut_err("cp: target is not a directory\n");
        wc_exit(1);
    }
    int rc = 0;
    for (int k = i; k < argc - 1; k++) {
        char target[UT_PATH_MAX];
        if (dst_is_dir) {
            ut_join(target, sizeof target, dst, ut_base(argv[k]));
        } else {
            int p = 0;
            for (; dst[p] != '\0' && p < (int)sizeof target - 1; p++)
                target[p] = dst[p];
            target[p] = '\0';
        }
        if (copy_any(argv[k], target, recursive, preserve) != 0)
            rc = 1;
    }
    wc_exit(rc);
}
