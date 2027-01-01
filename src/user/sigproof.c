/* WindClone — /bin/sigproof: real delivery and wait codes (0.1.884).
 *
 * Proves the four signal claims end to end in ring 3:
 *   1. wait() recovers a child's exit code (42 and 7);
 *   2. SIGCHLD is really delivered to a parent when its child dies, and the
 *      handler runs even when the parent was blocked in waitpid();
 *   3. SIGTERM with the default action kills a sleeping child, and wait()
 *      reports code -15; with a handler installed the signal is delivered and
 *      the process continues;
 *   4. SIGINT with a handler is delivered to the process itself, and with the
 *      default action kills the child (-2).
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static volatile int chld_hits;
static volatile int term_hits;
static volatile int int_hits;

static void on_chld(int sig) { (void)sig; chld_hits++; }
static void on_term(int sig) { (void)sig; term_hits++; }
static void on_int(int sig) { (void)sig; int_hits++; }

static void set_handler(int sig, void (*fn)(int))
{
    struct wc_sigaction sa;
    unsigned char *b = (unsigned char *)&sa;
    for (unsigned long i = 0; i < sizeof sa; i++)
        b[i] = 0;
    sa.handler = (uint64_t)(uintptr_t)fn;
    sa.mask = 0;
    wc_sigaction(sig, &sa, 0);
}

static void set_default(int sig)
{
    struct wc_sigaction sa;
    unsigned char *b = (unsigned char *)&sa;
    for (unsigned long i = 0; i < sizeof sa; i++)
        b[i] = 0;
    sa.handler = WC_SIG_DFL;
    sa.mask = 0;
    wc_sigaction(sig, &sa, 0);
}

static int wait_hits(volatile int *counter, int want)
{
    for (int i = 0; i < 40 && *counter < want; i++)
        wc_sleep(5);
    return *counter >= want;
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    long pid = wc_getpid();
    char line[128];
    unsigned n = 0;
    n = wc_app_str(line, n, "[sigproof] start pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    set_handler(SIGCHLD, on_chld);
    chld_hits = 0;

    /* 1a. exit code + SIGCHLD: child exits 42 while parent is in waitpid. */
    long c1 = wc_fork();
    if (c1 == 0) {
        wc_sleep(30);
        wc_exit(42);
    }
    if (c1 < 0) { wc_puts("[sigproof] FAIL fork1\n"); wc_exit(2); }
    int st = 0;
    long w = wc_waitpid(c1, &st, 0);
    if (w != c1 || st != 42) {
        wc_puts("[sigproof] FAIL wait exit code\n");
        wc_exit(3);
    }
    if (!wait_hits(&chld_hits, 1)) {
        wc_puts("[sigproof] FAIL SIGCHLD not delivered\n");
        wc_exit(4);
    }
    wc_puts("[sigproof] wait code 42 + SIGCHLD handler ran\n");

    /* 1b. plain second wait code: 7. */
    long c2 = wc_fork();
    if (c2 == 0)
        wc_exit(7);
    if (c2 < 0) { wc_puts("[sigproof] FAIL fork2\n"); wc_exit(5); }
    st = 0;
    w = wc_waitpid(c2, &st, 0);
    if (w != c2 || st != 7) {
        wc_puts("[sigproof] FAIL wait code 7\n");
        wc_exit(6);
    }
    wc_puts("[sigproof] wait code 7 recovered\n");

    /* 2a. SIGTERM default action kills a sleeping child, wait reports -15. */
    long c3 = wc_fork();
    if (c3 == 0) {
        wc_sleep(5000);
        wc_exit(0);
    }
    if (c3 < 0) { wc_puts("[sigproof] FAIL fork3\n"); wc_exit(7); }
    wc_sleep(30);
    if (wc_kill(c3, SIGTERM) != 0) {
        wc_puts("[sigproof] FAIL kill SIGTERM\n");
        wc_exit(8);
    }
    st = 0;
    w = wc_waitpid(c3, &st, 0);
    if (w != c3 || st != -SIGTERM) {
        wc_puts("[sigproof] FAIL SIGTERM wait code\n");
        wc_exit(9);
    }
    wc_puts("[sigproof] SIGTERM default killed child code -15\n");

    /* 2b. SIGTERM with a handler is delivered and the process continues. */
    set_handler(SIGTERM, on_term);
    term_hits = 0;
    if (wc_raise(SIGTERM) != 0) {
        wc_puts("[sigproof] FAIL raise SIGTERM\n");
        wc_exit(10);
    }
    if (!wait_hits(&term_hits, 1)) {
        wc_puts("[sigproof] FAIL SIGTERM handler\n");
        wc_exit(11);
    }
    wc_puts("[sigproof] SIGTERM handler ran and process survived\n");

    /* 3a. SIGINT with a handler is delivered to the process itself. */
    set_handler(SIGINT, on_int);
    int_hits = 0;
    if (wc_raise(SIGINT) != 0) {
        wc_puts("[sigproof] FAIL raise SIGINT\n");
        wc_exit(12);
    }
    if (!wait_hits(&int_hits, 1)) {
        wc_puts("[sigproof] FAIL SIGINT handler\n");
        wc_exit(13);
    }
    wc_puts("[sigproof] SIGINT handler ran and process survived\n");

    /* 3b. SIGINT default action kills the child, wait reports -2. */
    long c4 = wc_fork();
    if (c4 == 0) {
        set_default(SIGINT);
        wc_sleep(5000);
        wc_exit(0);
    }
    if (c4 < 0) { wc_puts("[sigproof] FAIL fork4\n"); wc_exit(14); }
    wc_sleep(30);
    if (wc_kill(c4, SIGINT) != 0) {
        wc_puts("[sigproof] FAIL kill SIGINT\n");
        wc_exit(15);
    }
    st = 0;
    w = wc_waitpid(c4, &st, 0);
    if (w != c4 || st != -SIGINT) {
        wc_puts("[sigproof] FAIL SIGINT wait code\n");
        wc_exit(16);
    }
    wc_puts("[sigproof] SIGINT default killed child code -2\n");

    wc_puts("[sigproof] ALL OK\n");
    wc_exit(0);
}
