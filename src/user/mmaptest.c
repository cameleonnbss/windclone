/* WindClone — /bin/mmaptest: large demand-paged mmap and MAP_SHARED.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void out_dec(unsigned long v)
{
    char b[24];
    int i = 0;
    if (v == 0) {
        out("0");
        return;
    }
    while (v != 0) {
        b[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0)
        wc_write(STDOUT_FILENO, &b[--i], 1);
}

static void out_hex2(unsigned v)
{
    static const char h[] = "0123456789abcdef";
    char b[2];
    b[0] = h[(v >> 4) & 15];
    b[1] = h[v & 15];
    wc_write(STDOUT_FILENO, b, 2);
}

/* MemFree from /proc/meminfo, in 4 KiB pages. The PMM counters are live. */
static unsigned long memfree_pages(void)
{
    char buf[512];
    long fd = wc_open("/proc/meminfo");
    if (fd < 0)
        return 0;
    long n = wc_read(fd, buf, sizeof buf - 1);
    wc_close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    for (long i = 0; i + 8 < n; i++) {
        if (buf[i] == 'M' && buf[i + 1] == 'e' && buf[i + 2] == 'm' &&
            buf[i + 3] == 'F' && buf[i + 4] == 'r' && buf[i + 5] == 'e' &&
            buf[i + 6] == 'e' && buf[i + 7] == ':') {
            long j = i + 8;
            while (j < n && (buf[j] == ' ' || buf[j] == '\t'))
                j++;
            unsigned long kb = 0;
            while (j < n && buf[j] >= '0' && buf[j] <= '9') {
                kb = kb * 10 + (unsigned long)(buf[j] - '0');
                j++;
            }
            return kb / 4;
        }
    }
    return 0;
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

static int test_addresses(void)
{
    unsigned long a = (unsigned long)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    unsigned long b = (unsigned long)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    unsigned long c = (unsigned long)wc_mmap(0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (a == (unsigned long)-1 || b == (unsigned long)-1 ||
        c == (unsigned long)-1)
        return 1;
    if ((a & 0xFFF) != 0 || (b & 0xFFF) != 0 || (c & 0xFFF) != 0)
        return 2;
    if (a == b || b == c || a == c)
        return 3;
    if (!(a + 4096 <= b || b + 8192 <= a) ||
        !(b + 8192 <= c || c + 4096 <= b) ||
        !(a + 4096 <= c || c + 4096 <= a))
        return 4;
    if (wc_munmap((void *)a, 4096) != 0 ||
        wc_munmap((void *)b, 8192) != 0 ||
        wc_munmap((void *)c, 4096) != 0)
        return 5;
    out("mmaptest: addresses aligned distinct ok\n");
    return 0;
}

static int test_file_readonly(void)
{
    const char *path = "/tmp/maprobe";
    const char data[] = "readonly-copy-data";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    if (wc_write(fd, data, 18) != 18) {
        wc_close(fd);
        return 2;
    }
    unsigned char *p = (unsigned char *)wc_mmap(0, 4096, WC_PROT_READ,
        WC_MAP_PRIVATE, fd, 0);
    wc_close(fd);
    if (p == WC_MAP_FAILED)
        return 3;
    if (p[0] != 'r' || p[9] != 'c' || p[17] != 'a')
        return 4;
    long pid = wc_fork();
    if (pid < 0)
        return 5;
    if (pid == 0) {
        if (p[0] != 'r')
            wc_exit(42);
        p[0] = 'X';              /* read-only file page: must fault */
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid)
        return 6;
    if (st != -11)
        return 7;
    if (p[0] != 'r')
        return 8;
    if (wc_munmap(p, 4096) != 0)
        return 9;
    fd = wc_open(path);
    char c = 0;
    if (fd < 0 || wc_read(fd, &c, 1) != 1 || c != 'r') {
        if (fd >= 0) wc_close(fd);
        return 10;
    }
    wc_close(fd);
    wc_unlink(path);
    out("mmaptest: file read-only refused ok\n");
    return 0;
}

static int test_unmap_fault(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 0x44;
    p[4096] = 0x55;
    long pid = wc_fork();
    if (pid < 0)
        return 2;
    if (pid == 0) {
        if (wc_munmap(p, 8192) != 0)
            wc_exit(42);
        volatile unsigned char c = p[0];   /* unmapped: must fault */
        (void)c;
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid)
        return 3;
    if (st != -11)
        return 4;
    if (p[0] != 0x44 || p[4096] != 0x55)
        return 5;
    if (wc_munmap(p, 8192) != 0)
        return 6;
    out("mmaptest: munmap reread refused ok\n");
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
    out("mmaptest: probe reread=0x");
    out_hex2(p[0]);
    out("\n");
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
    if (st != -11)
        return 7;
    if (p[0] != 0x5A)
        return 8;
    out("mmaptest: probe ro_write=refused signal=11\n");
    if (wc_mprotect(p, 4096, WC_PROT_READ | WC_PROT_WRITE) != 0)
        return 9;
    p[0] = 0x33;
    if (p[0] != 0x33)
        return 10;
    if (wc_munmap(p, 4096) != 0)
        return 11;
    return 0;
}

static int test_fork_rights(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 0x5A;
    if (wc_mprotect(p, 8192, WC_PROT_READ) != 0)
        return 2;
    long pid = wc_fork();
    if (pid < 0)
        return 3;
    if (pid == 0) {
        if (p[0] != 0x5A)
            wc_exit(42);
        if (p[4096] != 0)         /* untouched page inherits READ */
            wc_exit(43);
        p[4096] = 0x77;           /* inherited READ must refuse write */
        wc_exit(0);
    }
    int st = 0;
    if (wc_waitpid(pid, &st, 0) != pid)
        return 4;
    if (st != -11)
        return 5;
    if (p[0] != 0x5A || p[4096] != 0)
        return 6;
    if (wc_mprotect(p, 8192, WC_PROT_READ | WC_PROT_WRITE) != 0)
        return 7;
    p[4096] = 0x66;
    if (p[4096] != 0x66)
        return 8;
    if (wc_munmap(p, 8192) != 0)
        return 9;
    out("mmaptest: fork keeps rights ok\n");
    return 0;
}

static int test_probe_freed(void)
{
    const unsigned long pages = 8;
    for (int attempt = 0; attempt < 8; attempt++) {
        unsigned char *p = (unsigned char *)wc_mmap(0, pages * 4096,
            WC_PROT_READ | WC_PROT_WRITE,
            WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
        if (p == WC_MAP_FAILED)
            return 1;
        for (unsigned long i = 0; i < pages; i++)
            p[i * 4096] = (unsigned char)(0x40 + i);
        unsigned long mapped = memfree_pages();
        if (wc_munmap(p, pages * 4096) != 0)
            return 2;
        unsigned long after = memfree_pages();
        if (mapped == 0 || after == 0)
            return 3;
        unsigned long freed = after > mapped ? after - mapped : 0;
        if (freed == pages) {
            out("mmaptest: probe pages_freed=");
            out_dec(freed);
            out(" mapped=");
            out_dec(pages);
            out("\n");
            return 0;
        }
    }
    return 4;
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
    if ((r = test_addresses()) != 0) { out("mmaptest: FAIL addr\n"); wc_exit(r); }
    if ((r = test_file_readonly()) != 0) { out("mmaptest: FAIL filero\n"); wc_exit(r); }
    if ((r = test_unmap_fault()) != 0) { out("mmaptest: FAIL unmaps\n"); wc_exit(r); }
    if ((r = test_ro_write_refused()) != 0) { out("mmaptest: FAIL rowrite\n"); wc_exit(r); }
    if ((r = test_fork_rights()) != 0) { out("mmaptest: FAIL forkrights\n"); wc_exit(r); }
    if ((r = test_probe_freed()) != 0) { out("mmaptest: FAIL freed\n"); wc_exit(r); }
    out("mmaptest: ALL OK\n");
    wc_exit(0);
}
