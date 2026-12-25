/* WindClone — /bin/pietest: ET_DYN/PIE relocations and NX enforcement.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static const char okmsg[] = "pietest: pie reloc ok\n";
static const char *volatile reloc_ptr = okmsg;
static char codebuf[16];

static int add2(int a, int b)
{
    return a + b;
}

static int (*volatile reloc_fn)(int, int) = add2;

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

void _start(int argc, char **argv);

static int fail(const char *what)
{
    out("pietest: FAIL ");
    out(what);
    out("\n");
    return 1;
}

static int test_pie(void)
{
    if ((unsigned long)(uintptr_t)&_start < 0x400000UL)
        return 1;
    if (reloc_ptr != okmsg || reloc_ptr[0] != 'p')
        return 2;
    if (reloc_fn == 0 || reloc_fn(2, 3) != 5)
        return 3;
    out(okmsg);
    return 0;
}

static int test_nx(void)
{
    long pid = wc_fork();
    if (pid < 0)
        return 1;
    if (pid == 0) {
        unsigned char *p = (unsigned char *)wc_mmap(0, 4096,
            WC_PROT_READ | WC_PROT_WRITE, WC_MAP_PRIVATE | WC_MAP_ANONYMOUS,
            -1, 0);
        if (p == WC_MAP_FAILED)
            wc_exit(90);
        p[0] = 0xC3;                 /* ret */
        ((void (*)(void))p)();
        wc_exit(91);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != -SIGSEGV)
        return 2;

    pid = wc_fork();
    if (pid < 0)
        return 3;
    if (pid == 0) {
        codebuf[0] = 0xC3;           /* ret in a non-executable data page */
        ((void (*)(void))codebuf)();
        wc_exit(92);
    }
    st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != -SIGSEGV)
        return 4;

    pid = wc_fork();
    if (pid < 0)
        return 5;
    if (pid == 0) {
        volatile unsigned char local[8];
        local[0] = 0xC3;             /* ret on the NX user stack */
        ((void (*)(void))(uintptr_t)local)();
        wc_exit(93);
    }
    st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != -SIGSEGV)
        return 6;
    out("pietest: nx ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r = test_pie();
    if (r) wc_exit(fail("pie") + r);
    r = test_nx();
    if (r) wc_exit(fail("nx") + r);
    out("pietest: ALL OK\n");
    wc_exit(0);
}
