/* WindClone — /bin/cp: copy files, and directories with -r.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int copy_any(const char *src, const char *dst, int recursive)
{
    struct wc_stat st;
    if (wc_stat(src, &st) < 0) {
        ut_err2("cp: cannot stat '", src);
        return 1;
    }
    if (st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0) {
        if (!recursive) {
            ut_err2("cp: -r not specified; omitting directory '", src);
            return 1;
        }
        if (wc_mkdir(dst, 0777) != 0 && !ut_is_dir(dst)) {
            ut_err2("cp: cannot create directory '", dst);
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
            if (copy_any(s, d, 1) != 0)
                rc = 1;
        }
        return rc;
    }
    if (ut_copy_file(src, dst, 0) != 0) {
        ut_err3("cp: cannot copy '", src, "'");
        return 1;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int recursive = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-r") || wc_streq(argv[i], "-R") ||
            wc_streq(argv[i], "-a")) {
            recursive = 1;
            i++;
            continue;
        }
        ut_err2("cp: invalid option '", argv[i]);
        wc_exit(2);
    }
    int n = argc - i;
    if (n < 2) {
        wc_puts("usage: cp [-r] SOURCE... DEST\n");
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
        if (copy_any(argv[k], target, recursive) != 0)
            rc = 1;
    }
    wc_exit(rc);
}
