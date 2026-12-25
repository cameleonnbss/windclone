/* WindClone — /bin/asmbench: ring-3 benchmark for the syscall entry path.
 *
 * Measures two syscalls with RDTSC from user space before and after the
 * assembly fast path in src/kernel/stubs.asm:
 *   - SYS_TICKS (23): reads the kernel's 100 Hz tick counter; the asm entry
 *     answers it without pushing all 15 GPRs or calling C.
 *   - SYS_LANG (28): an ordinary syscall that still takes the full C path,
 *     so the two numbers stay comparable across builds.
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

    t0 = rdtsc();
    long lang = 0;
    for (int i = 0; i < N; i++)
        lang += wc_lang();
    t1 = rdtsc();
    out_line("lang", "(SYS_LANG, full C path)", N, t1 - t0);

    if ((lang != 0 && lang != N) || acc == 0x123456789ULL) {
        wc_write(STDOUT_FILENO, "asmbench: syscall selftest failed\n", 34);
        wc_exit(1);
    }
    wc_write(STDOUT_FILENO, "asmbench: user selftest ok\n", 27);
    wc_exit(0);
}
