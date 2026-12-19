/* WindClone — /bin/mtworker: the ordinary process that keeps advancing.
 *
 * While cpuhogs burn infinite loops and another task blocks in wait(), this
 * program prints a numbered step and yields. Its lines are the observable
 * progress that proves the scheduler still gives CPU to normal work in
 * parallel with the hogs, the crashing program and the blocked waiter.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define MTW_STEPS 100
#define MTW_WORK  3000000UL

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long pid = wc_getpid();
    volatile unsigned long burn = 0;

    for (int i = 1; i <= MTW_STEPS; i++) {
        for (unsigned long k = 0; k < MTW_WORK; k++)
            burn += k;

        char line[80];
        unsigned n = 0;
        n = wc_app_str(line, n, "[mtworker] step ");
        n = wc_app_dec(line, n, (unsigned long)i);
        n = wc_app_str(line, n, " pid ");
        n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
        n = wc_app_str(line, n, "\n");
        wc_write(STDOUT_FILENO, line, n);
        wc_sched_yield();
    }

    wc_puts("[mtworker] done\n");
    wc_exit(0);
}
