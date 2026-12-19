/* WindClone — /bin/cpuhog: an infinite compute-bound process.
 *
 * It never yields and never exits on its own. The only reason the desktop,
 * the shell and the other test programs keep running while it spins is the
 * timer interrupt preempting it. The single startup line lets a test match
 * the pid; after that it burns CPU silently until it is killed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define CPUHOG_WORK 1000000UL

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long pid = wc_getpid();
    char line[64];
    unsigned n = 0;
    n = wc_app_str(line, n, "[cpuhog] start pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    volatile unsigned long burn = 0;
    for (;;) {
        for (unsigned long i = 0; i < CPUHOG_WORK; i++)
            burn += i;
    }
}
