/* WindClone — /bin/udptest: four concurrent UDP sockets on the kernel stack.
 *
 * Opens four ephemeral sockets, sends a distinct datagram from each to the
 * harness UDP echo server at 10.0.2.2:9099, then yields while the idle loop
 * pumps the card. Every reply must come back on the matching socket with the
 * matching payload, which proves per-socket demultiplexing rather than one
 * shared receive queue.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define NSOCKS 4
#define ECHO_IP 0x0a000202u
#define ECHO_PORT 9099

static char payload[NSOCKS][32];
static unsigned plen[NSOCKS];
static long socks[NSOCKS];
static char rx[NSOCKS][64];

static void log2(const char *a, long v)
{
    char line[96];
    unsigned n = wc_app_str(line, 0, "udptest: ");
    n = wc_app_str(line, n, a);
    n = wc_app_str(line, n, " ");
    n = wc_app_signed(line, n, v);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static void log4(const char *a, long v, const char *b, long w)
{
    char line[110];
    unsigned n = wc_app_str(line, 0, "udptest: ");
    n = wc_app_str(line, n, a);
    n = wc_app_str(line, n, " ");
    n = wc_app_signed(line, n, v);
    n = wc_app_str(line, n, " ");
    n = wc_app_str(line, n, b);
    n = wc_app_str(line, n, " ");
    n = wc_app_signed(line, n, w);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    static const char *words[NSOCKS] = {
        "echo-0-alpha", "echo-1-bravo", "echo-2-charlie", "echo-3-delta"
    };

    for (int i = 0; i < NSOCKS; i++) {
        socks[i] = wc_udp_open(0);
        log4("open socket", i, "id", socks[i]);
        if (socks[i] < 0) {
            wc_puts("udptest: open failed\n");
            wc_exit(1);
        }
        unsigned n = wc_strlen(words[i]);
        for (unsigned j = 0; j <= n; j++)
            payload[i][j] = words[i][j];
        plen[i] = n;
        long r = wc_udp_send(socks[i], ECHO_IP, ECHO_PORT, payload[i], plen[i]);
        log4("send socket", i, "result", r);
        if (r != (long)plen[i]) {
            wc_puts("udptest: send failed\n");
            for (int k = 0; k < NSOCKS; k++)
                if (socks[k] >= 0) wc_udp_close(socks[k]);
            wc_exit(1);
        }
    }

    int got = 0, good = 0;
    unsigned long t0 = wc_ticks();
    unsigned long last_send = t0;
    while (wc_ticks() - t0 < 500 && got < NSOCKS) {
        /* SLIRP can drop a datagram under heavy load: resend every socket
         * that has not answered yet, twice per second, until the 5 s window
         * ends. This keeps the test reliable without hiding real failures. */
        if (wc_ticks() - last_send >= 50) {
            last_send = wc_ticks();
            for (int i = 0; i < NSOCKS; i++)
                if (rx[i][0] == 0)
                    wc_udp_send(socks[i], ECHO_IP, ECHO_PORT, payload[i], plen[i]);
        }
        for (int i = 0; i < NSOCKS; i++) {
            if (rx[i][0] != 0)
                continue;
            struct wc_udp_addr from;
            long n = wc_udp_recv(socks[i], rx[i], sizeof rx[i] - 1, &from);
            if (n <= 0)
                continue;
            rx[i][n] = 0;
            int match = (n == (long)plen[i] && from.ip == ECHO_IP &&
                         from.port == ECHO_PORT);
            for (unsigned j = 0; j < plen[i] && match; j++)
                if (rx[i][j] != payload[i][j])
                    match = 0;
            got++;
            if (match) good++;
            log4("recv socket", i, "bytes", n);
            log2("match socket", match ? i : -1);
            log2("from port", from.port);
            log2("from ip", (long)from.ip);
        }
        wc_sched_yield();
    }

    for (int i = 0; i < NSOCKS; i++)
        log2("close", wc_udp_close(socks[i]));

    if (got == NSOCKS && good == NSOCKS) {
        wc_puts("udptest: 4 concurrent sockets ok\n");
        wc_exit(0);
    }
    log4("failed got", got, " good", good);
    wc_exit(1);
}
