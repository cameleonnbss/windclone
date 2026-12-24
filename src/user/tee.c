/* WindClone — /bin/tee: copy stdin to stdout and to files.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

#define TEE_MAX 8
static char buf[2048];

void _start(int argc, char **argv)
{
    int append = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-a")) {
            append = 1;
            i++;
            continue;
        }
        ut_err2("tee: invalid option '", argv[i]);
        wc_exit(2);
    }
    if (!wc_stdin_piped()) {
        ut_err("tee: no pipeline input, and stdin here is the keyboard\n");
        wc_exit(1);
    }
    long fds[TEE_MAX];
    for (int k = 0; k < TEE_MAX; k++)
        fds[k] = -1;
    int nf = 0, rc = 0;
    for (; i < argc && nf < TEE_MAX; i++) {
        long flags = WC_O_WRONLY | WC_O_CREAT | (append ? WC_O_APPEND : WC_O_TRUNC);
        long fd = wc_open_flags(argv[i], flags);
        if (fd < 0) {
            ut_err2("tee: cannot open '", argv[i]);
            rc = 1;
            continue;
        }
        fds[nf++] = fd;
    }
    if (i < argc) {
        ut_err("tee: too many output files\n");
        rc = 1;
    }
    for (;;) {
        long n = wc_read(STDIN_FILENO, buf, sizeof buf);
        if (n <= 0)
            break;
        if (ut_write_all(STDOUT_FILENO, buf, (int)n) != 0)
            rc = 1;
        for (int k = 0; k < nf; k++)
            if (ut_write_all(fds[k], buf, (int)n) != 0)
                rc = 1;
    }
    for (int k = 0; k < nf; k++) {
        (void)wc_fsync(fds[k]);
        wc_close(fds[k]);
    }
    wc_exit(rc);
}
