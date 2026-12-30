/* WindClone — /bin/schedbench: ring-3 context-switch latency workload
 * (v0.1.815).
 *
 * Forks a child and makes both processes call wc_sched_yield() ROUNDS times.
 * Each yield takes the full scheduler path because the peer is READY, so the
 * pair ping-pongs for about 2 * ROUNDS real context switches. The parent
 * measures the elapsed TSC cycles around its own yields and prints the
 * cycles per switch from ring 3 (syscall entry + sched_switch + return).
 * The QEMU scenario `schedtest` also reads the kernel's own
 * `perf: ctx=... ctx_avg=...` counters, which exclude the syscall border.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

#define ROUNDS 1000

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long pid = wc_fork();
    if (pid == 0) {
        for (int i = 0; i < ROUNDS; i++)
            wc_sched_yield();
        wc_exit(0);
    }
    if (pid < 0) {
        wc_puts("[schedbench] fork failed\n");
        wc_exit(20);
    }

    uint64_t t0 = rdtsc();
    for (int i = 0; i < ROUNDS; i++)
        wc_sched_yield();
    uint64_t t1 = rdtsc();

    int code = -1;
    long w = wc_waitpid(pid, &code, 0);
    if (w != pid || code != 0) {
        wc_puts("[schedbench] child did not finish cleanly\n");
        wc_exit(21);
    }
    if (t1 <= t0) {
        wc_puts("[schedbench] tsc did not advance\n");
        wc_exit(22);
    }

    /* Two switches per round trip (parent -> child, child -> parent). The
     * child's exit also switches back to the parent, so the count is close
     * to 2 * ROUNDS; dividing by 2 * ROUNDS keeps the figure honest. */
    uint64_t per = (t1 - t0) / (2ULL * ROUNDS);
    char line[128];
    unsigned n = 0;
    const char *p = "[schedbench] PASS yields=1000 switches=2000 cycles_per_switch=";
    while (*p && n < sizeof line - 2)
        line[n++] = *p++;
    char dig[24];
    unsigned d = 0;
    uint64_t v = per;
    if (v == 0)
        dig[d++] = '0';
    while (v > 0) {
        dig[d++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (d > 0 && n < sizeof line - 2)
        line[n++] = dig[--d];
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    wc_exit(0);
}
