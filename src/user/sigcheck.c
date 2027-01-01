/* WindClone — /bin/sigcheck: prove SIGTERM, SIGINT, SIGCHLD and wait status
 * (0.1.887).
 *
 *   - SIGTERM reaches a custom handler once and the process stays alive;
 *   - SIGINT set to SIG_IGN leaves the process alive after raise();
 *   - a child that exits(42) sends SIGCHLD to its parent, the handler runs
 *     and waitpid() still returns the pid with status 42;
 *   - a child killed by SIGTERM ends with status -15 and SIGCHLD fires;
 *   - a child killed by SIGINT ends with status -2.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static volatile int term_hits;
static volatile int chld_hits;

static void on_term(int sig)
{
    (void)sig;
    term_hits++;
}

static void on_chld(int sig)
{
    (void)sig;
    chld_hits++;
}

static void set_act(int sig, uint64_t h)
{
    struct wc_sigaction sa;
    for (unsigned i = 0; i < sizeof sa; i++)
        ((unsigned char *)&sa)[i] = 0;
    sa.handler = h;
    sa.mask = 0;
    wc_sigaction(sig, &sa, 0);
}

static void say(const char *what, long v)
{
    char line[128];
    unsigned n = 0;
    n = wc_app_str(line, n, "[sigcheck] ");
    n = wc_app_str(line, n, what);
    n = wc_app_str(line, n, " ");
    n = wc_app_signed(line, n, v);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    set_act(SIGTERM, (uint64_t)(uintptr_t)&on_term);
    set_act(SIGCHLD, (uint64_t)(uintptr_t)&on_chld);
    term_hits = 0;
    chld_hits = 0;

    /* 1. SIGTERM delivered to a custom handler, process stays alive. */
    if (wc_raise(SIGTERM) != 0)
        wc_exit(2);
    wc_sleep(10);
    if (term_hits != 1)
        wc_exit(3);
    wc_puts("[sigcheck] SIGTERM handler ok\n");

    /* 2. SIGINT ignored: raise leaves the process alive. */
    set_act(SIGINT, WC_SIG_IGN);
    wc_raise(SIGINT);
    wc_puts("[sigcheck] SIGINT ignored ok\n");
    set_act(SIGINT, WC_SIG_DFL);

    /* 3. SIGCHLD + status: child exits 42, handler runs, waitpid returns 42. */
    chld_hits = 0;
    long pid = wc_fork();
    if (pid == 0) {
        set_act(SIGTERM, WC_SIG_DFL);
        set_act(SIGINT, WC_SIG_DFL);
        wc_exit(42);
    }
    if (pid < 0)
        wc_exit(4);
    int st = 0;
    long w = wc_waitpid(pid, &st, 0);
    wc_sleep(20);
    if (w != pid || st != 42) {
        say("bad exit status", st);
        wc_exit(5);
    }
    if (chld_hits < 1)
        wc_exit(6);
    say("SIGCHLD handler ok, status", st);

    /* 4. SIGTERM default kills a child; status -15; SIGCHLD tells us. */
    int before = chld_hits;
    pid = wc_fork();
    if (pid == 0) {
        set_act(SIGTERM, WC_SIG_DFL);
        set_act(SIGINT, WC_SIG_DFL);
        set_act(SIGCHLD, WC_SIG_DFL);
        for (;;)
            wc_sleep(1000);
    }
    if (pid < 0)
        wc_exit(7);
    wc_sleep(20);
    if (wc_kill(pid, SIGTERM) != 0)
        wc_exit(8);
    st = 0;
    w = wc_waitpid(pid, &st, 0);
    wc_sleep(20);
    if (w != pid || st != -SIGTERM) {
        say("bad SIGTERM status", st);
        wc_exit(9);
    }
    if (chld_hits <= before)
        wc_exit(10);
    say("SIGTERM child status", st);

    /* 5. SIGINT default kills a child with status -2. */
    pid = wc_fork();
    if (pid == 0) {
        set_act(SIGTERM, WC_SIG_DFL);
        set_act(SIGINT, WC_SIG_DFL);
        set_act(SIGCHLD, WC_SIG_DFL);
        for (;;)
            wc_sleep(1000);
    }
    if (pid < 0)
        wc_exit(11);
    wc_sleep(20);
    if (wc_kill(pid, SIGINT) != 0)
        wc_exit(12);
    st = 0;
    w = wc_waitpid(pid, &st, 0);
    if (w != pid || st != -SIGINT) {
        say("bad SIGINT status", st);
        wc_exit(13);
    }
    say("SIGINT child status", st);

    wc_puts("sigcheck: PASS SIGTERM SIGINT SIGCHLD status\n");
    wc_exit(0);
}
