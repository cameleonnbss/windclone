/* WindClone — /bin/mv: rename or move files and directories.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-f") || wc_streq(argv[i], "-i")) {
            i++;
            continue;
        }
        ut_err2("mv: invalid option '", argv[i]);
        wc_exit(2);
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
        if (!ut_exists(argv[k])) {
            ut_err2("mv: cannot stat '", argv[k]);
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
            ut_err2("mv: cannot move '", argv[k]);
            rc = 1;
        }
    }
    wc_exit(rc);
}
