/* WindClone — /bin/chmod: change permission bits (octal modes, -R).
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int parse_octal(const char *s, long *out)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    long v = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '7')
            return -1;
        v = (v << 3) | (s[i] - '0');
        if (v > 07777)
            return -1;
    }
    *out = v;
    return 0;
}

static int apply_tree(const char *path, long mode, int recursive)
{
    int rc = 0;
    if (wc_chmod(path, mode) != 0) {
        ut_err2("chmod: cannot change mode of '", path);
        return 1;
    }
    if (!recursive || !ut_is_dir(path) || ut_is_symlink(path))
        return 0;
    struct wc_dirent de;
    for (unsigned long i = 0; i < 512; i++) {
        if (wc_readdir(path, i, &de) != 0)
            break;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || (l == 1 && de.name[0] == '.') ||
            (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
            continue;
        char child[UT_PATH_MAX];
        ut_join(child, sizeof child, path, de.name);
        if (ut_is_symlink(child))
            continue;
        if (apply_tree(child, mode, recursive) != 0)
            rc = 1;
    }
    return rc;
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
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 'R')
                recursive = 1;
            else {
                ut_err2("chmod: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (argc - i < 2) {
        wc_puts("usage: chmod [-R] MODE FILE...\n");
        wc_exit(2);
    }
    long mode = 0;
    if (parse_octal(argv[i], &mode) != 0) {
        ut_err2("chmod: invalid mode '", argv[i]);
        wc_exit(2);
    }
    int rc = 0;
    for (i++; i < argc; i++)
        if (apply_tree(argv[i], mode, recursive) != 0)
            rc = 1;
    wc_exit(rc);
}
