/* WindClone — /bin/killme: a compute-bound program that owns resources.
 *
 * Opens a writable file descriptor and a UDP socket, reports both, then spins
 * without ever yielding or closing anything. The shell's Ctrl+C must kill it
 * through the normal process exit path so the VFS closes the descriptor, the
 * network layer releases the socket and the PMM gets every frame back.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long me = wc_getpid();
    long fd = wc_open_flags("/tmp/killme.txt",
                            WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    long sock = wc_udp_open(0);

    char line[80];
    unsigned n = 0;
    n = wc_app_str(line, n, "killme: armed pid ");
    n = wc_app_dec(line, n, (unsigned long)(me < 0 ? 0 : me));
    n = wc_app_str(line, n, " fd ");
    n = wc_app_signed(line, n, fd);
    n = wc_app_str(line, n, " sock ");
    n = wc_app_signed(line, n, sock);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);

    volatile unsigned long burn = 0;
    for (;;) {
        for (unsigned long i = 0; i < 2000000UL; i++)
            burn += i;
    }
}
