/* WindClone — /bin/tlstest: ET_DYN/PIE static TLS (PT_TLS) smoke test.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

__thread int tls_a = 5;
__thread int tls_b;
__thread long tls_c = 0x1122334455667788L;

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

void _start(int argc, char **argv);

static int fail(const char *what)
{
    out("tlstest: FAIL ");
    out(what);
    out("\n");
    return 1;
}

static int test_tls(void)
{
    if (tls_a != 5 || tls_b != 0 || tls_c != 0x1122334455667788L)
        return 1;
    tls_a = 42;
    tls_b = 7;
    if (tls_a != 42 || tls_b != 7)
        return 2;
    long pid = wc_fork();
    if (pid < 0)
        return 3;
    if (pid == 0) {
        if (tls_a != 42 || tls_b != 7)
            wc_exit(91);
        tls_a = 99;
        tls_b = 100;
        if (tls_a != 99 || tls_b != 100)
            wc_exit(92);
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0)
        return 4;
    if (tls_a != 42 || tls_b != 7)
        return 5;
    out("tlstest: tls ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r = test_tls();
    if (r) wc_exit(fail("tls") + r);
    out("tlstest: ALL OK\n");
    wc_exit(0);
}
