/* WindClone — /bin/rm: move to /Corbeille, or delete for good with --purge.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "trash_api.h"
#include "locale_user.h"

static void rm_reason(long er)
{
    char msg[LOC_VAL_MAX];
    loc_strerror(er, msg, (int)sizeof msg);
    ut_err(msg);
}

void _start(int argc, char **argv)
{
    int recursive = 0, force = 0, purge = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--purge")) {
            purge = 1;
            i++;
            continue;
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
        wc_puts("usage: rm [-rf] [--purge] FILE...\n");
        wc_exit(2);
    }

    char root[UT_PATH_MAX];
    trash_root(root, (int)sizeof root);
    int rc = 0;
    for (; i < argc; i++) {
        struct wc_stat lst;
        long er = wc_lstat(argv[i], &lst);
        if (er != 0) {
            if (!force) {
                ut_err3("rm: cannot remove '", argv[i], "': ");
                rm_reason(er);
                ut_err("\n");
                rc = 1;
            }
            continue;
        }
        int is_dir = (lst.type == WC_ENTRY_DIR ||
                      (lst.mode & WC_S_IFDIR) == WC_S_IFDIR) ? 1 : 0;
        int is_link = (lst.type == WC_ENTRY_LINK ||
                       (lst.mode & WC_S_IFLNK) == WC_S_IFLNK) ? 1 : 0;
        int is_special = !is_dir && !is_link &&
            (lst.type == WC_ENTRY_FIFO ||
             (lst.mode & WC_S_IFREG) != WC_S_IFREG);
        if (is_dir && !recursive) {
            ut_err3("rm: cannot remove '", argv[i], "': ");
            rm_reason(WC_EISDIR);
            ut_err("\n");
            rc = 1;
            continue;
        }
        if (purge || is_special) {
            int pr;
            if (is_dir)
                pr = ut_remove_tree(argv[i]);
            else if (is_link || is_special)
                pr = (int)wc_unlink(argv[i]);
            else
                pr = (int)wc_unlink(argv[i]);
            if (pr != 0) {
                ut_err3("rm: cannot remove '", argv[i], "': ");
                rm_reason(pr < 0 ? pr : WC_EACCES);
                ut_err("\n");
                rc = 1;
            }
            continue;
        }
        int tr = trash_move(argv[i], root, NULL, 0);
        if (tr != 0) {
            ut_err3("rm: cannot trash '", argv[i], "': ");
            rm_reason(tr);
            ut_err("\n");
            rc = 1;
        }
    }
    wc_exit(rc);
}
