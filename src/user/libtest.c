/* WindClone — /bin/libtest: DT_NEEDED shared library loaded at startup.
 * Checks GLOB_DAT (libwc_data), JUMP_SLOT (libwc_add) and global-dynamic TLS
 * through the kernel-provided __tls_get_addr stub.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

extern int libwc_data;
extern int libwc_add(int a, int b);
extern int libwc_tls_get(void);
extern int libwc_tls_set(int v);

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

void _start(int argc, char **argv);

static int fail(const char *what)
{
    out("libtest: FAIL ");
    out(what);
    out("\n");
    return 1;
}

static int test_lib(void)
{
    if (libwc_data != 40)
        return 1;
    if (libwc_add(2, 3) != 5)
        return 2;
    if (libwc_tls_get() != 3)
        return 3;
    if (libwc_tls_set(9) != 9 || libwc_tls_get() != 9)
        return 4;
    out("libtest: shared reloc ok\n");

    long pid = wc_fork();
    if (pid < 0)
        return 5;
    if (pid == 0) {
        if (libwc_tls_get() != 9)
            wc_exit(91);
        if (libwc_tls_set(11) != 11 || libwc_tls_get() != 11)
            wc_exit(92);
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0)
        return 6;
    if (libwc_tls_get() != 9)
        return 7;
    out("libtest: ALL OK\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r = test_lib();
    if (r) wc_exit(fail("lib") + r);
    wc_exit(0);
}
