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
    /* Optional argument: a finite number of work rounds, so a priority test can
     * let a hog finish and compare which one ends first. No argument keeps the
     * historical infinite loop. */
    unsigned long rounds = 0;
    int finite = 0;
    if (argc > 1 && argv[1] != 0) {
        const char *s = argv[1];
        unsigned long v = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (unsigned long)(*s - '0');
            if (v > 100000UL) { v = 100000UL; break; }
            s++;
        }
        if (*s == '\0' && v > 0) {
            rounds = v;
            finite = 1;
        }
    }

    long pid = wc_getpid();
    char line[64];
    unsigned n = 0;
    n = wc_app_str(line, n, "[cpuhog] start pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    volatile unsigned long burn = 0;
    if (!finite) {
        for (;;) {
            for (unsigned long i = 0; i < CPUHOG_WORK; i++)
                burn += i;
        }
    }
    for (unsigned long r = 0; r < rounds; r++) {
        for (unsigned long i = 0; i < CPUHOG_WORK; i++)
            burn += i;
    }
    n = 0;
    n = wc_app_str(line, n, "[cpuhog] done pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    n = wc_app_str(line, n, " loops ");
    n = wc_app_dec(line, n, rounds);
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);
    wc_exit(0);
}
