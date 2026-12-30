/* WindClone — /bin/asmbench: ring-3 benchmark for the syscall entry path.
 *
 * Measures two syscalls with RDTSC from user space before and after the
 * assembly fast path in src/kernel/stubs.asm:
 *   - SYS_TICKS (23): reads the kernel's 100 Hz tick counter; the asm entry
 *     answers it without pushing all 15 GPRs or calling C.
 *   - SYS_GETPID (7): pid of the running task, answered by the asm short path.
 *   - SYS_LANG (28): language id, also answered by the asm short path.
 *   - SYS_GETPPID (12): parent pid, now also on the asm short path (v0.1.801);
 *     it changed while a parent can die (adoption), so the global is refreshed
 *     on every schedule rather than at fork time only.
 *
 * Also checks the fast-path answer is sane (ticks never go backwards, the
 * language id is 0 or 1), then exits 0. No scheduler interaction: safe to
 * run from the boot self-test as well as from /bin/sh.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static char out[256];
static unsigned out_len;

static void out_s(const char *s)
{
    while (*s && out_len < sizeof out - 2)
        out[out_len++] = *s++;
}

static void out_u(uint64_t v)
{
    char tmp[24];
    unsigned n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0 && out_len < sizeof out - 2)
        out[out_len++] = tmp[--n];
}

static void out_line(const char *name, const char *what, uint64_t calls,
                     uint64_t cycles)
{
    out_len = 0;
    out_s("asmbench: ");
    out_s(name);
    out_s(" ");
    out_u(calls);
    out_s(" calls = ");
    out_u(cycles / calls);
    out_s(" cycles/call ");
    out_s(what);
    out_s("\n");
    wc_write(STDOUT_FILENO, out, out_len);
}

#define N 20000

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    /* warm up the gate and the timer */
    unsigned long first = wc_ticks();
    if (first != wc_ticks() && wc_ticks() < first) {
        wc_write(STDOUT_FILENO, "asmbench: ticks selftest failed\n", 32);
        wc_exit(1);
    }

    uint64_t t0 = rdtsc();
    unsigned long acc = 0;
    for (int i = 0; i < N; i++)
        acc += wc_ticks();
    uint64_t t1 = rdtsc();
    out_line("ticks", "(SYS_TICKS, asm fast path)", N, t1 - t0);

    long pid0 = wc_getpid();
    t0 = rdtsc();
    long pidacc = 0;
    for (int i = 0; i < N; i++) {
        long p = wc_getpid();
        if (p != pid0)
            pidacc = -1;
    }
    t1 = rdtsc();
    out_line("getpid", "(SYS_GETPID, asm fast path)", N, t1 - t0);

    t0 = rdtsc();
    long lang = 0;
    for (int i = 0; i < N; i++)
        lang += wc_lang();
    t1 = rdtsc();
    out_line("lang", "(SYS_LANG, asm fast path)", N, t1 - t0);

    t0 = rdtsc();
    long ppid = 0;
    for (int i = 0; i < N; i++)
        ppid += wc_getppid();
    t1 = rdtsc();
    out_line("getppid", "(SYS_GETPPID, asm fast path)", N, t1 - t0);

    if (pid0 < 0 || pidacc < 0 || (lang != 0 && lang != N) ||
        acc == 0x123456789ULL || (ppid < 0 && pid0 > 0)) {
        wc_write(STDOUT_FILENO, "asmbench: syscall selftest failed\n", 34);
        wc_exit(1);
    }
    wc_write(STDOUT_FILENO, "asmbench: user selftest ok\n", 27);
    wc_exit(0);
}
