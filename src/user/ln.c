/* WindClone — /bin/ln: make hard links and symbolic links (-s).
 * SPDX-License-Identifier: MIT */
#include "utools.h"

void _start(int argc, char **argv)
{
    int sym = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 's')
                sym = 1;
            else {
                ut_err2("ln: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (argc - i < 1) {
        wc_puts("usage: ln [-s] TARGET [LINK_NAME]\n");
        wc_exit(2);
    }
    const char *target = argv[i];
    char link[UT_PATH_MAX];
    const char *name = NULL;
    if (argc - i >= 2) {
        name = argv[i + 1];
    } else {
        const char *base = target;
        for (int k = 0; target[k] != '\0'; k++)
            if (target[k] == '/')
                base = &target[k + 1];
        if (base[0] == '\0') {
            ut_err("ln: cannot make a link named after this target\n");
            wc_exit(1);
        }
        char cwd[UT_PATH_MAX];
        if (wc_getcwd(cwd, sizeof cwd) != 0) {
            cwd[0] = '/';
            cwd[1] = '\0';
        }
        ut_join(link, sizeof link, cwd, base);
        name = link;
    }
    long r = sym ? wc_symlink(target, name) : wc_link(target, name);
    if (r < 0) {
        ut_err3(sym ? "ln: failed to create symbolic link '" : "ln: failed to create hard link '",
                name, "'");
        wc_exit(1);
    }
    wc_exit(0);
}
