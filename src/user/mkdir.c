/* WindClone — /bin/mkdir: make directories, with -p for parents.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "locale_user.h"

void _start(int argc, char **argv)
{
    int parents = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-p")) {
            parents = 1;
            i++;
            continue;
        }
        ut_err2("mkdir: invalid option '", argv[i]);
        wc_exit(2);
    }
    if (i >= argc) {
        wc_puts("usage: mkdir [-p] DIRECTORY...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        if (parents) {
            if (ut_mkdir_p(argv[i]) != 0) {
                ut_err2("mkdir: cannot create directory '", argv[i]);
                rc = 1;
            }
        } else {
            long mr = wc_mkdir(argv[i], 0777);
            if (mr != 0) {
                if (loc_is_legacy_c()) {
                    ut_err2("mkdir: cannot create directory '", argv[i]);
                } else {
                    char msg[LOC_VAL_MAX];
                    loc_strerror(mr, msg, (int)sizeof msg);
                    ut_err3("mkdir: cannot create directory '", argv[i],
                            "': ");
                    ut_err(msg);
                    ut_err("\n");
                }
                rc = 1;
            }
        }
    }
    wc_exit(rc);
}
