/* WindClone — /bin/sigign: a foreground program that ignores SIGINT
 * (0.1.887).
 *
 * The shell's Ctrl+C now delivers SIGINT instead of SIGKILL. This program
 * sets SIGINT to SIG_IGN and prints a line every 300 ms; the killclean
 * scenario presses Ctrl+C and requires it to keep running, then ends it with
 * taskkill (SIGKILL).
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct wc_sigaction sa;
    for (unsigned i = 0; i < sizeof sa; i++)
        ((unsigned char *)&sa)[i] = 0;
    sa.handler = WC_SIG_IGN;
    sa.mask = 0;
    wc_sigaction(SIGINT, &sa, 0);

    long pid = wc_getpid();
    char line[96];
    unsigned n = 0;
    n = wc_app_str(line, n, "[sigign] ready pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);

    for (int round = 1; round <= 40; round++) {
        wc_sleep(300);
        n = 0;
        n = wc_app_str(line, n, "[sigign] still alive pid ");
        n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
        n = wc_app_str(line, n, " round ");
        n = wc_app_dec(line, n, (unsigned long)round);
        line[n++] = '\n';
        wc_write(STDOUT_FILENO, line, n);
    }
    wc_puts("[sigign] done without dying\n");
    wc_exit(0);
}
