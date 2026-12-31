/* WindClone — /bin/which: locate a command along $PATH.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int which_one(const char *name, const char *path)
{
    if (name[0] == '\0')
        return 1;
    for (int i = 0; name[i] != '\0'; i++) {
        if (name[i] == '/') {
            if (ut_exists(name) && !ut_is_dir(name)) {
                wc_write(STDOUT_FILENO, name, wc_strlen(name));
                wc_write(STDOUT_FILENO, "\n", 1);
                return 0;
            }
            return 1;
        }
    }
    char full[UT_PATH_MAX];
    int start = 0;
    for (int i = 0; ; i++) {
        if (path[i] == ':' || path[i] == '\0') {
            char dir[UT_PATH_MAX];
            int n = 0;
            for (int k = start; k < i && n < (int)sizeof dir - 1; k++)
                dir[n++] = path[k];
            dir[n] = '\0';
            if (n > 0) {
                ut_join(full, sizeof full, dir, name);
                if (wc_access(full, WC_X_OK) == 0 && !ut_is_dir(full)) {
                    wc_write(STDOUT_FILENO, full, wc_strlen(full));
                    wc_write(STDOUT_FILENO, "\n", 1);
                    return 0;
                }
            }
            if (path[i] == '\0')
                break;
            start = i + 1;
        }
    }
    return 1;
}

void _start(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--"))
        i++;
    if (i >= argc) {
        wc_puts("usage: which NAME...\n");
        wc_exit(2);
    }
    char path[1024];
    if (wc_getenv("PATH", path, sizeof path) < 0) {
        const char *d = "/bin:/usr/bin";
        int n = 0;
        while (d[n] != '\0' && n < (int)sizeof path - 1) {
            path[n] = d[n];
            n++;
        }
        path[n] = '\0';
    }
    int rc = 0;
    for (; i < argc; i++)
        if (which_one(argv[i], path) != 0)
            rc = 1;
    wc_exit(rc);
}
