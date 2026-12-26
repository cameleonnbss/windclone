/* WindClone — /bin/rm: remove files, and directories with -r.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "locale_user.h"

void _start(int argc, char **argv)
{
    int recursive = 0, force = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'r' || c == 'R')
                recursive = 1;
            else if (c == 'f')
                force = 1;
            else {
                ut_err2("rm: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (i >= argc) {
        if (force)
            wc_exit(0);
        wc_puts("usage: rm [-rf] FILE...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        struct wc_stat lst;
        if (wc_lstat(argv[i], &lst) != 0) {
            if (!force) {
                ut_err2("rm: cannot remove '", argv[i]);
                if (loc_is_legacy_c()) {
                    ut_err("rm: No such file or directory\n");
                } else {
                    char msg[LOC_VAL_MAX];
                    loc_strerror(WC_ENOENT, msg, (int)sizeof msg);
                    ut_err("rm: ");
                    ut_err(msg);
                    ut_err("\n");
                }
                rc = 1;
            }
            continue;
        }
        if (lst.type == WC_ENTRY_LINK || (lst.mode & WC_S_IFLNK) == WC_S_IFLNK) {
            if (wc_unlink(argv[i]) != 0) {
                ut_err2("rm: cannot remove '", argv[i]);
                rc = 1;
            }
            continue;
        }
        if (ut_is_dir(argv[i])) {
            if (!recursive) {
                ut_err2("rm: cannot remove '", argv[i]);
                if (loc_is_legacy_c()) {
                    ut_err("rm: Is a directory\n");
                } else {
                    char msg[LOC_VAL_MAX];
                    loc_strerror(WC_EISDIR, msg, (int)sizeof msg);
                    ut_err("rm: ");
                    ut_err(msg);
                    ut_err("\n");
                }
                rc = 1;
                continue;
            }
            if (ut_remove_tree(argv[i]) != 0) {
                ut_err2("rm: cannot remove '", argv[i]);
                rc = 1;
            }
        } else if (wc_unlink(argv[i]) != 0) {
            ut_err2("rm: cannot remove '", argv[i]);
            rc = 1;
        }
    }
    wc_exit(rc);
}
