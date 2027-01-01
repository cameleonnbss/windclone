/* WindClone — /bin/mmaptest: large demand-paged mmap and MAP_SHARED.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static int wait_ok(long pid)
{
    int st = 0;
    return wc_waitpid(pid, &st, 0) == pid && st == 0;
}

static int test_large_demand(void)
{
    const unsigned long len = 64UL * 1024UL * 1024UL;
    unsigned char *p = (unsigned char *)wc_mmap(0, len,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    if (p[0] != 0 || p[len - 1] != 0 || p[len / 2] != 0)
        return 2;
    p[0] = 0x11;
    p[4096] = 0x22;
    p[len / 2] = 0x33;
    p[len - 1] = 0x44;
    if (p[0] != 0x11 || p[4096] != 0x22 || p[len / 2] != 0x33 ||
        p[len - 1] != 0x44)
        return 3;
    if (wc_munmap(p, len) != 0)
        return 4;
    out("mmaptest: large demand ok\n");
    return 0;
}

static int test_shared_anon_fork(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_SHARED | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 0x50;                 /* 'P' */
    p[5000] = 7;
    long pid = wc_fork();
    if (pid < 0)
        return 2;
    if (pid == 0) {
        if (p[0] != 0x50 || p[5000] != 7)
            wc_exit(3);
        p[0] = 0x43;             /* 'C' */
        p[5000] = 99;
        p[6000] = 123;           /* page first touched in child */
        wc_exit(0);
    }
    if (!wait_ok(pid))
        return 4;
    if (p[0] != 0x43 || p[5000] != 99 || p[6000] != 123)
        return 5;
    if (wc_munmap(p, 8192) != 0)
        return 6;
    out("mmaptest: shared anon fork ok\n");
    return 0;
}

static int test_shared_file(void)
{
    const char *path = "/tmp/mapshared";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    char page[512];
    for (unsigned i = 0; i < sizeof page; i++)
        page[i] = (char)('a' + (i % 26));
    if (wc_write(fd, page, sizeof page) != (long)sizeof page) {
        wc_close(fd);
        return 2;
    }
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_SHARED, fd, 0);
    if (p == WC_MAP_FAILED) {
        wc_close(fd);
        return 3;
    }
    /* mmap stays valid after the descriptor is closed. */
    wc_close(fd);
    if (p[0] != 'a' || p[511] != page[511] || p[4096] != 0)
        return 4;

    long pid = wc_fork();
    if (pid < 0)
        return 5;
    if (pid == 0) {
        long cfd = wc_open_flags(path, WC_O_RDWR);
        if (cfd < 0)
            wc_exit(6);
        unsigned char *q = (unsigned char *)wc_mmap(0, 8192,
            WC_PROT_READ | WC_PROT_WRITE, WC_MAP_SHARED, cfd, 0);
        wc_close(cfd);
        if (q == WC_MAP_FAILED)
            wc_exit(7);
        if (q[0] != 'a' || q[7] != page[7])
            wc_exit(8);
        q[0] = 'X';
        q[4096] = 'Y';           /* extends the shared mapping */
        wc_exit(wc_munmap(q, 8192) == 0 ? 0 : 9);
    }
    if (!wait_ok(pid))
        return 10;
    if (p[0] != 'X' || p[4096] != 'Y')
        return 11;
    if (wc_munmap(p, 8192) != 0)
        return 12;
    fd = wc_open(path);
    if (fd < 0)
        return 13;
    char c0 = 0, c1 = 0;
    if (wc_read(fd, &c0, 1) != 1 || c0 != 'X') {
        wc_close(fd);
        return 14;
    }
    if (wc_lseek(fd, 4096, WC_SEEK_SET) != 4096 ||
        wc_read(fd, &c1, 1) != 1 || c1 != 'Y') {
        wc_close(fd);
        return 15;
    }
    wc_close(fd);
    wc_unlink(path);
    out("mmaptest: shared file ok\n");
    return 0;
}

static int test_private_file(void)
{
    const char *path = "/tmp/mapshared2";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    if (wc_write(fd, "private-data", 12) != 12) {
        wc_close(fd);
        return 2;
    }
    unsigned char *p = (unsigned char *)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_PRIVATE, fd, 0);
    wc_close(fd);
    if (p == WC_MAP_FAILED)
        return 3;
    if (p[0] != 'p' || p[11] != 'a')
        return 4;
    p[0] = 'Z';
    if (wc_munmap(p, 4096) != 0)
        return 5;
    fd = wc_open(path);
    char c = 0;
    if (fd < 0 || wc_read(fd, &c, 1) != 1 || c != 'p') {
        if (fd >= 0) wc_close(fd);
        return 6;
    }
    wc_close(fd);
    wc_unlink(path);
    out("mmaptest: private file ok\n");
    return 0;
}

static int test_msync(void)
{
    const char *path = "/tmp/mapmsync";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    if (wc_write(fd, "abc", 3) != 3) {
        wc_close(fd);
        return 2;
    }
    unsigned char *p = (unsigned char *)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_SHARED, fd, 0);
    if (p == WC_MAP_FAILED) {
        wc_close(fd);
        return 3;
    }
    p[0] = 'S';
    p[4095] = 'Z';
    if (wc_msync(p, 4096, WC_MS_SYNC) != 0) {
        wc_close(fd);
        return 4;
    }
    /* The file must already contain the changes before munmap. */
    char c0 = 0, cz = 0;
    if (wc_lseek(fd, 0, WC_SEEK_SET) != 0 || wc_read(fd, &c0, 1) != 1 ||
        c0 != 'S')
        return 5;
    if (wc_lseek(fd, 4095, WC_SEEK_SET) != 4095 ||
        wc_read(fd, &cz, 1) != 1 || cz != 'Z')
        return 6;
    if (wc_msync(p, 4096, 0x80) != WC_EINVAL)
        return 7;
    if (wc_msync((void *)0x100, 4096, WC_MS_SYNC) != WC_EINVAL)
        return 8;
    wc_close(fd);
    if (wc_munmap(p, 4096) != 0)
        return 9;
    wc_unlink(path);
    out("mmaptest: msync ok\n");
    return 0;
}

static int test_mprotect(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 0x5A;
    if (wc_mprotect(p, 8192, WC_PROT_READ) != 0)
        return 2;
    if (p[0] != 0x5A)
        return 3;
    if (wc_mprotect(p, 8192, WC_PROT_READ | WC_PROT_WRITE) != 0)
        return 4;
    p[4096] = 0x6B;
    if (p[4096] != 0x6B)
        return 5;
    if (wc_munmap(p, 8192) != 0)
        return 6;
    out("mmaptest: mprotect ok\n");
    return 0;
}

static int test_ro_write_refused(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 0x5A;
    if (p[0] != 0x5A)
        return 2;
    if (wc_mprotect(p, 4096, WC_PROT_READ) != 0)
        return 3;
    if (p[0] != 0x5A)
        return 4;
    long pid = wc_fork();
    if (pid < 0)
        return 5;
    if (pid == 0) {
        p[0] = 0x77;             /* read-only page: this store must fault */
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid)
        return 6;
    if (st != -11)               /* -SIGSEGV */
        return 7;
    if (p[0] != 0x5A)
        return 8;
    if (wc_mprotect(p, 4096, WC_PROT_READ | WC_PROT_WRITE) != 0)
        return 9;
    p[0] = 0x33;
    if (p[0] != 0x33)
        return 10;
    if (wc_munmap(p, 4096) != 0)
        return 11;
    out("mmaptest: read-only write refused ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r;
    if ((r = test_large_demand()) != 0) { out("mmaptest: FAIL large\n"); wc_exit(r); }
    if ((r = test_shared_anon_fork()) != 0) { out("mmaptest: FAIL shareanon\n"); wc_exit(r); }
    if ((r = test_shared_file()) != 0) { out("mmaptest: FAIL sharefile\n"); wc_exit(r); }
    if ((r = test_private_file()) != 0) { out("mmaptest: FAIL private\n"); wc_exit(r); }
    if ((r = test_msync()) != 0) { out("mmaptest: FAIL msync\n"); wc_exit(r); }
    if ((r = test_mprotect()) != 0) { out("mmaptest: FAIL mprotect\n"); wc_exit(r); }
    if ((r = test_ro_write_refused()) != 0) { out("mmaptest: FAIL rowrite\n"); wc_exit(r); }
    out("mmaptest: ALL OK\n");
    wc_exit(0);
}
