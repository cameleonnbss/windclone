/* WindClone — /bin/bell: a process that exists to be killed.
 *
 * The kill() demo needs a victim that is *alive and busy* when it is stopped —
 * not one that exits on its own, because a kill that arrives after a natural
 * exit proves nothing. So this program works through its rounds with no yields
 * and no exit of its own until the very last one: it is a live, compute-bound
 * process the whole time it is running, which is the only shape that makes
 * "the parent called kill() and this stopped" a real observation.
 *
 * The evidence is in two parts, and the second is an absence:
 *
 *     [bell] round 1        <- it was running, printing as it went
 *     [bell] round 2
 *     (no [bell] done)      <- and then it never reached the end
 *
 * Rounds 1..5 print; the rest burn silently, because the log is a serial port
 * and a killed process should not have written 400 lines to prove one point.
 * A round is short compared with the 10 ms the timer gives this process before
 * the scheduler takes it back, so the first lines are on the log well before
 * the parent reaches its kill(). The whole run is far longer than that, and
 * deliberately not infinite: if kill() were broken, this finishes on its own,
 * the parent's wait() returns code 0 instead of -9, and CI says so instead of
 * hanging.
 *
 * There is no label in these lines, unlike /bin/spin: exactly one bell runs,
 * and its pid is what the parent's kill() and wait() cross-check against.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define BELL_ROUNDS 400
#define BELL_WORK   2000000ULL
#define BELL_NOISE  5

/* Optional first argument: how many rounds to burn. Defaults to the historical
 * BELL_ROUNDS so /bin/reaper and the kill demo keep their timing, while the
 * scheduler test can ask for a longer-lived victim (`bell 1200`). */
static unsigned long bell_rounds(int argc, char **argv)
{
    unsigned long v = 0;
    int any = 0;
    if (argc > 1) {
        for (int i = 0; argv[1][i]; i++) {
            char c = argv[1][i];
            if (c < '0' || c > '9')
                break;
            v = v * 10 + (unsigned long)(c - '0');
            any = 1;
            if (v > 1000000)
                return BELL_ROUNDS;
        }
    }
    return any && v > 0 ? v : BELL_ROUNDS;
}

void _start(int argc, char **argv)
{
    unsigned long rounds = bell_rounds(argc, argv);

    long pid = wc_getpid();

    {
        char line[64];
        unsigned n = 0;
        n = wc_app_str(line, n, "[bell] ringing pid ");
        n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
        n = wc_app_str(line, n, "\n");
        wc_write(STDOUT_FILENO, line, n);
    }

    volatile unsigned long burn = 0;
    for (unsigned long r = 1; r <= rounds; r++) {
        for (unsigned long i = 0; i < BELL_WORK; i++)
            burn += i;
        if (r > BELL_NOISE)
            continue;

        char line[64];
        unsigned n = 0;
        n = wc_app_str(line, n, "[bell] round ");
        n = wc_app_dec(line, n, (unsigned long)r);
        n = wc_app_str(line, n, "\n");
        wc_write(STDOUT_FILENO, line, n);
    }

    /* Should never be reached while the parent is doing its job. */
    wc_puts("[bell] done\n");
    wc_exit(0);
}
