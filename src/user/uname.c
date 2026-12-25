/* WindClone — /bin/uname: describe the Unix ABI the kernel exposes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

void _start(int argc, char **argv)
{
    int a = 0, s = 0, n = 0, r = 0, v = 0, m = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'a') a = 1;
            else if (c == 's') s = 1;
            else if (c == 'n') n = 1;
            else if (c == 'r') r = 1;
            else if (c == 'v') v = 1;
            else if (c == 'm') m = 1;
            else if (c == 'o') { /* domain is not part of -a */ }
            else {
                ut_err2("uname: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (!a && !s && !n && !r && !v && !m)
        s = 1;
    if (a) s = n = r = v = m = 1;
    if (i < argc) {
        ut_err2("uname: unexpected operand '", argv[i]);
        wc_exit(2);
    }
    struct wc_utsname u;
    if (wc_uname(&u) != 0) {
        ut_err("uname: syscall failed\n");
        wc_exit(1);
    }
    u.sysname[64] = u.nodename[64] = u.release[64] = '\0';
    u.version[64] = u.machine[64] = u.domain[64] = '\0';
    int first = 1;
    const char *fields[5] = { u.sysname, u.nodename, u.release, u.version,
                              u.machine };
    int on[5] = { s, n, r, v, m };
    for (int k = 0; k < 5; k++) {
        if (!on[k])
            continue;
        if (!first)
            wc_write(STDOUT_FILENO, " ", 1);
        put_text(fields[k]);
        first = 0;
    }
    wc_write(STDOUT_FILENO, "\n", 1);
    wc_exit(0);
}
