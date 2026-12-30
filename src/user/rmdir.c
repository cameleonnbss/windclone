/* WindClone — /bin/rmdir: remove empty directories.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "locale_user.h"

static void rmdir_error(const char *path, long err)
{
    ut_err3("rmdir: failed to remove '", path, "': ");
    if (err == WC_ENOTEMPTY) {
        ut_err("Directory not empty\n");
        return;
    }
    if (err == WC_ENOENT) {
        ut_err("No such file or directory\n");
        return;
    }
    if (err == WC_ENOTDIR) {
        ut_err("Not a directory\n");
        return;
    }
    if (err == WC_EACCES || err == WC_EPERM) {
        ut_err("Permission denied\n");
        return;
    }
    char msg[LOC_VAL_MAX];
    loc_strerror(err, msg, (int)sizeof msg);
    ut_err(msg);
    ut_err("\n");
}

void _start(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--"))
        i++;
    if (i >= argc) {
        wc_puts("usage: rmdir DIRECTORY...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        long r = wc_rmdir(argv[i]);
        if (r != 0) {
            rmdir_error(argv[i], r);
            rc = 1;
        }
    }
    wc_exit(rc);
}
