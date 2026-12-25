/* WindClone — /bin/posixdemo: exercise mmap, mprotect, munmap, poll, select.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void msg(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static int test_mmap_anon(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED || p == 0)
        return 1;
    for (int i = 0; i < 8192; i++)
        if (p[i] != 0)
            return 2;
    p[0] = 0x41;
    p[4096] = 0x42;
    p[8191] = 0x43;
    if (p[0] != 0x41 || p[4096] != 0x42 || p[8191] != 0x43)
        return 3;
    if (wc_mprotect(p, 8192, WC_PROT_READ) != 0)
        return 4;
    if (wc_mprotect(p, 8192, WC_PROT_READ | WC_PROT_WRITE) != 0)
        return 5;
    p[10] = 0x55;
    if (wc_munmap(p, 8192) != 0)
        return 6;
    return 0;
}

static int test_mmap_file(void)
{
    const char *path = "/tmp/mapdemo";
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    const char data[] = "mmap file content 12345";
    if (wc_write(fd, data, sizeof data) != (long)sizeof data) {
        wc_close(fd);
        return 2;
    }
    wc_close(fd);
    fd = wc_open(path);
    if (fd < 0)
        return 3;
    char *p = (char *)wc_mmap(0, 4096, WC_PROT_READ, WC_MAP_PRIVATE, fd, 0);
    wc_close(fd);
    if (p == WC_MAP_FAILED || p == 0)
        return 4;
    for (unsigned i = 0; i < sizeof data; i++)
        if (p[i] != data[i]) {
            wc_munmap(p, 4096);
            return 5;
        }
    wc_munmap(p, 4096);
    wc_unlink(path);
    return 0;
}

static int test_poll(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    wc_write(pp[1], "x", 1);
    struct wc_pollfd fds[2];
    fds[0].fd = pp[0]; fds[0].events = WC_POLLIN;  fds[0].revents = 0;
    fds[1].fd = pp[1]; fds[1].events = WC_POLLOUT; fds[1].revents = 0;
    long r = wc_poll(fds, 2, 0);
    if (r != 2 || !(fds[0].revents & WC_POLLIN) || !(fds[1].revents & WC_POLLOUT))
        return 2;
    char c;
    wc_read(pp[0], &c, 1);
    wc_close(pp[1]);
    fds[0].revents = 0;
    r = wc_poll(fds, 1, 0);
    if (r != 1 || !(fds[0].revents & WC_POLLHUP))
        return 3;
    wc_close(pp[0]);
    return 0;
}

static int test_select(void)
{
    int pp[2];
    if (wc_pipe(pp) != 0)
        return 1;
    wc_write(pp[1], "y", 1);
    unsigned long rf = 1UL << pp[0], wf = 1UL << pp[1], ef = 0;
    struct wc_timeval tv = { 0, 0 };
    long r = wc_select(pp[1] + 1, &rf, &wf, &ef, &tv);
    if (r != 2 || !(rf & (1UL << pp[0])) || !(wf & (1UL << pp[1])))
        return 2;
    wc_close(pp[0]);
    wc_close(pp[1]);
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int rc = test_mmap_anon();
    if (rc != 0) {
        msg("posixdemo: mmap anon FAILED ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)rc);
        msg("\n");
        wc_exit(1);
    }
    msg("posixdemo: mmap anon ok\n");
    rc = test_mmap_file();
    if (rc != 0) {
        msg("posixdemo: mmap file FAILED ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)rc);
        msg("\n");
        wc_exit(1);
    }
    msg("posixdemo: mmap file ok\n");
    rc = test_poll();
    if (rc != 0) {
        msg("posixdemo: poll FAILED ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)rc);
        msg("\n");
        wc_exit(1);
    }
    msg("posixdemo: poll ok\n");
    rc = test_select();
    if (rc != 0) {
        msg("posixdemo: select FAILED ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)rc);
        msg("\n");
        wc_exit(1);
    }
    msg("posixdemo: select ok\n");
    wc_exit(0);
}
