/* WindClone — /bin/polltest: poll/select wake on fd readiness, not timeout.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static int wait_child(long pid)
{
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid)
        return -1;
    return st;
}

static int test_poll_wake(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    long pid = wc_fork();
    if (pid < 0)
        return 2;
    if (pid == 0) {
        wc_sleep(100);
        if (wc_write(pp[1], "Z", 1) != 1)
            wc_exit(3);
        wc_exit(0);
    }
    struct wc_pollfd p;
    p.fd = pp[0]; p.events = WC_POLLIN; p.revents = 0;
    unsigned long t0 = wc_ticks();
    long r = wc_poll(&p, 1, 3000);
    unsigned long dt = wc_ticks() - t0;
    if (r != 1 || !(p.revents & WC_POLLIN))
        return 4;
    if (dt > 150)                 /* timeout is 300 ticks (3 s) */
        return 5;
    char c = 0;
    if (wc_read(pp[0], &c, 1) != 1 || c != 'Z')
        return 6;
    if (wait_child(pid) != 0)
        return 7;
    wc_close(pp[0]); wc_close(pp[1]);
    out("polltest: poll wake ok\n");
    return 0;
}

static int test_poll_timeout(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    struct wc_pollfd p;
    p.fd = pp[0]; p.events = WC_POLLIN; p.revents = 0;
    unsigned long t0 = wc_ticks();
    long r = wc_poll(&p, 1, 80);
    unsigned long dt = wc_ticks() - t0;
    wc_close(pp[0]); wc_close(pp[1]);
    if (r != 0 || p.revents != 0)
        return 2;
    if (dt < 5 || dt > 200)
        return 3;
    out("polltest: timeout ok\n");
    return 0;
}

static int test_poll_write_wake(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    char zero[512];
    for (unsigned i = 0; i < sizeof zero; i++) zero[i] = 'x';
    unsigned sent = 0;
    while (sent < 4096) {
        long n = wc_write(pp[1], zero, sizeof zero);
        if (n <= 0)
            break;
        sent += (unsigned)n;
    }
    if (sent < 4096)
        return 2;
    long pid = wc_fork();
    if (pid < 0)
        return 3;
    if (pid == 0) {
        wc_sleep(100);
        char c;
        wc_read(pp[0], &c, 1);
        wc_exit(0);
    }
    struct wc_pollfd p;
    p.fd = pp[1]; p.events = WC_POLLOUT; p.revents = 0;
    unsigned long t0 = wc_ticks();
    long r = wc_poll(&p, 1, 3000);
    unsigned long dt = wc_ticks() - t0;
    if (r != 1 || !(p.revents & WC_POLLOUT) || dt > 150)
        return 4;
    if (wait_child(pid) != 0)
        return 5;
    wc_close(pp[0]); wc_close(pp[1]);
    out("polltest: write wake ok\n");
    return 0;
}

static int test_select_wake(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    long pid = wc_fork();
    if (pid < 0)
        return 2;
    if (pid == 0) {
        wc_sleep(100);
        wc_write(pp[1], "Q", 1);
        wc_exit(0);
    }
    unsigned long rfds = 1UL << pp[0];
    struct wc_timeval tv;
    tv.tv_sec = 3; tv.tv_usec = 0;
    unsigned long t0 = wc_ticks();
    long r = wc_select(pp[0] + 1, &rfds, 0, 0, &tv);
    unsigned long dt = wc_ticks() - t0;
    if (r != 1 || !(rfds & (1UL << pp[0])) || dt > 150)
        return 3;
    char c = 0;
    if (wc_read(pp[0], &c, 1) != 1 || c != 'Q')
        return 4;
    if (wait_child(pid) != 0)
        return 5;
    wc_close(pp[0]); wc_close(pp[1]);
    out("polltest: select wake ok\n");
    return 0;
}

static int test_close_hup(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    long pid = wc_fork();
    if (pid < 0)
        return 2;
    if (pid == 0) {
        wc_sleep(100);
        wc_close(pp[1]);
        wc_exit(0);
    }
    wc_close(pp[1]);
    struct wc_pollfd p;
    p.fd = pp[0]; p.events = WC_POLLIN; p.revents = 0;
    unsigned long t0 = wc_ticks();
    long r = wc_poll(&p, 1, 3000);
    unsigned long dt = wc_ticks() - t0;
    if (r != 1 || !(p.revents & WC_POLLHUP) || dt > 150)
        return 3;
    if (wait_child(pid) != 0)
        return 4;
    wc_close(pp[0]);
    out("polltest: close wake ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r;
    if ((r = test_poll_wake()) != 0) { out("polltest: FAIL pollwake\n"); wc_exit(r); }
    if ((r = test_poll_timeout()) != 0) { out("polltest: FAIL timeout\n"); wc_exit(r); }
    if ((r = test_poll_write_wake()) != 0) { out("polltest: FAIL writewake\n"); wc_exit(r); }
    if ((r = test_select_wake()) != 0) { out("polltest: FAIL selectwake\n"); wc_exit(r); }
    if ((r = test_close_hup()) != 0) { out("polltest: FAIL closehup\n"); wc_exit(r); }
    out("polltest: ALL OK\n");
    wc_exit(0);
}
