/* WindClone — /bin/sigtest: fcntl + POSIX signal delivery self-test.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static volatile int hits;

static void zero(void *p, unsigned long n)
{
    unsigned char *b = (unsigned char *)p;
    for (unsigned long i = 0; i < n; i++) b[i] = 0;
}

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void on_usr1(int sig)
{
    (void)sig;
    hits++;
}

static int fail(const char *what)
{
    out("sigtest: FAIL ");
    out(what);
    out("\n");
    return 1;
}

static int test_fcntl(void)
{
    const char *path = "/tmp/fcntltest";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return 1;
    if (wc_write(fd, "abc", 3) != 3) return 2;
    long fd2 = wc_fcntl(fd, WC_F_DUPFD, 6);
    if (fd2 < 6) return 3;
    long fl = wc_fcntl(fd, WC_F_GETFL, 0);
    if (fl < 0 || (fl & WC_O_ACCMODE) != WC_O_RDWR) return 4;
    if (wc_fcntl(fd, WC_F_SETFL, fl | WC_O_APPEND) != 0) return 5;
    fl = wc_fcntl(fd2, WC_F_GETFL, 0);
    if (!(fl & WC_O_APPEND)) return 6;
    if (wc_write(fd2, "de", 2) != 2) return 7;
    wc_lseek(fd, 0, WC_SEEK_SET);
    char buf[8];
    long n = wc_read(fd, buf, sizeof buf - 1);
    if (n != 5) return 8;
    buf[n] = 0;
    if (buf[0] != 'a' || buf[4] != 'e') return 9;

    long lfd1 = wc_open(path);
    long lfd2 = wc_open(path);
    if (lfd1 < 0 || lfd2 < 0) return 10;
    struct wc_flock lk;
    zero(&lk, sizeof lk);
    lk.l_type = WC_F_WRLCK;
    lk.l_whence = WC_SEEK_SET;
    lk.l_start = 0;
    lk.l_len = 0;
    if (wc_fcntl(lfd1, WC_F_SETLK, (long)&lk) != 0) return 11;

    /* A child must see the conflict, then succeed once the parent unlocks. */
    long pid = wc_fork();
    if (pid < 0) return 12;
    if (pid == 0) {
        struct wc_flock c;
        zero(&c, sizeof c);
        c.l_type = WC_F_WRLCK;
        c.l_whence = WC_SEEK_SET;
        c.l_len = 0;
        long r1 = wc_fcntl(lfd2, WC_F_SETLK, (long)&c);
        if (r1 != WC_EAGAIN) wc_exit(13);
        struct wc_flock g;
        zero(&g, sizeof g);
        g.l_type = WC_F_RDLCK;
        g.l_whence = WC_SEEK_SET;
        g.l_len = 0;
        if (wc_fcntl(lfd2, WC_F_GETLK, (long)&g) != 0) wc_exit(14);
        if (g.l_type != WC_F_WRLCK || g.l_pid <= 0) wc_exit(15);
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0) return 16;
    lk.l_type = WC_F_UNLCK;
    if (wc_fcntl(lfd1, WC_F_SETLK, (long)&lk) != 0) return 17;
    pid = wc_fork();
    if (pid < 0) return 18;
    if (pid == 0) {
        struct wc_flock c;
        zero(&c, sizeof c);
        c.l_type = WC_F_WRLCK;
        c.l_whence = WC_SEEK_SET;
        c.l_len = 0;
        wc_exit(wc_fcntl(lfd2, WC_F_SETLK, (long)&c) == 0 ? 0 : 19);
    }
    st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0) return 20;

    /* F_SETLKW must block until the child releases the lock, not spin-fail. */
    volatile int *ready = (volatile int *)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_SHARED | WC_MAP_ANONYMOUS, -1, 0);
    if (ready == WC_MAP_FAILED) return 21;
    *ready = 0;
    pid = wc_fork();
    if (pid < 0) return 22;
    if (pid == 0) {
        struct wc_flock c;
        zero(&c, sizeof c);
        c.l_type = WC_F_WRLCK;
        c.l_whence = WC_SEEK_SET;
        c.l_len = 0;
        if (wc_fcntl(lfd2, WC_F_SETLK, (long)&c) != 0) wc_exit(23);
        *ready = 1;
        wc_sleep(150);
        c.l_type = WC_F_UNLCK;
        if (wc_fcntl(lfd2, WC_F_SETLK, (long)&c) != 0) wc_exit(25);
        wc_exit(0);
    }
    for (int spin = 0; spin < 1000 && *ready == 0; spin++)
        wc_sleep(1);
    if (*ready == 0) return 26;
    lk.l_type = WC_F_WRLCK;
    unsigned long t0 = wc_ticks();
    long wr = wc_fcntl(lfd1, WC_F_SETLKW, (long)&lk);
    unsigned long waited = wc_ticks() - t0;
    if (wr != 0) return 27;
    if (waited < 8) return 28;          /* 150 ms at 100 Hz must be visible */
    st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0) return 29;
    lk.l_type = WC_F_UNLCK;
    if (wc_fcntl(lfd1, WC_F_SETLK, (long)&lk) != 0) return 30;
    wc_close(fd); wc_close(fd2); wc_close(lfd1); wc_close(lfd2);
    wc_unlink(path);
    out("sigtest: fcntl ok\n");
    return 0;
}

static int test_signals(void)
{
    struct wc_sigaction sa, old;
    zero(&sa, sizeof sa);
    sa.handler = (uint64_t)(uintptr_t)&on_usr1;
    sa.mask = 0;
    if (wc_sigaction(SIGUSR1, &sa, &old) != 0) return 1;

    hits = 0;
    if (wc_raise(SIGUSR1) != 0) return 2;
    if (hits != 1) return 3;

    unsigned long oldmask = 0;
    if (wc_sigprocmask(WC_SIG_BLOCK, WC_SIG_BIT(SIGUSR1), &oldmask) != 0)
        return 4;
    if (wc_raise(SIGUSR1) != 0) return 5;
    if (hits != 1) return 6;            /* blocked: not delivered yet */
    int got = 0;
    long w = wc_sigwait(WC_SIG_BIT(SIGUSR1), &got);
    if (w != 0 || got != SIGUSR1) return 7;
    if (hits != 1) return 8;            /* sigwait consumed it without handler */
    if (wc_sigprocmask(WC_SIG_SETMASK, oldmask, 0) != 0) return 9;

    /* sigsuspend: a child signals us while we wait with everything unblocked. */
    if (wc_sigprocmask(WC_SIG_BLOCK, WC_SIG_BIT(SIGUSR1), 0) != 0) return 10;
    long pid = wc_fork();
    if (pid < 0) return 11;
    if (pid == 0) {
        wc_sleep(60);
        wc_kill(wc_getppid(), SIGUSR1);
        wc_exit(0);
    }
    long r = wc_sigsuspend(0);
    if (r != WC_EINTR) return 12;
    if (hits != 2) return 13;
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid || st != 0) return 14;
    if (wc_sigprocmask(WC_SIG_SETMASK, oldmask, 0) != 0) return 15;
    if (wc_sigaction(SIGUSR1, &sa, 0) != 0) return 16;
    out("sigtest: signals ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r = test_fcntl();
    if (r) wc_exit(fail("fcntl") + r);
    r = test_signals();
    if (r) wc_exit(fail("signals") + r);
    out("sigtest: ALL OK\n");
    wc_exit(0);
}
