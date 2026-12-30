/* WindClone — /bin/wakebench: ring-3 sleep/wake latency workload (v0.1.812).
 *
 * Measures the kernel's wake-up path through ordinary wc_sleep(10) calls:
 * the kernel stamps the TSC when the timer tick marks the sleeper READY and
 * accounts the delay when the scheduler resumes it. With `load`, a forked
 * child spins in ring 3 for the whole run, so the sleeper has to preempt a
 * CPU-bound task instead of waking into an idle desktop. The QEMU scenario
 * `waketest` then reads the counters with the shell `perf` command.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

#define CYCLES 24

void _start(int argc, char **argv)
{
    int load = 0;
    if (argc > 1 && argv[1] != 0 && argv[1][0] == 'l')
        load = 1;

    long hog = -1;
    if (load) {
        hog = wc_fork();
        if (hog == 0) {
            volatile unsigned long x = 1;
            for (;;)
                x = x * 1664525UL + 1013904223UL;
            wc_exit(0);
        }
        if (hog < 0) {
            wc_puts("[wakebench] fork failed\n");
            wc_exit(20);
        }
    }

    unsigned long start = wc_ticks();
    for (int i = 0; i < CYCLES; i++)
        wc_sleep(10);
    unsigned long elapsed = wc_ticks() - start;

    if (hog > 0) {
        wc_kill(hog, 9);
        int st = -1;
        wc_waitpid(hog, &st, 0);
    }

    if (elapsed == 0) {
        wc_puts("[wakebench] timer did not advance\n");
        wc_exit(21);
    }
    if (load)
        wc_puts("[wakebench] PASS cycles=24 mode=load\n");
    else
        wc_puts("[wakebench] PASS cycles=24 mode=idle\n");
    wc_exit(0);
}
