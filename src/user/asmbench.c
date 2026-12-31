/* WindClone — /bin/asmbench: ring-3 benchmark for the syscall entry path.
 *
 * Measures syscalls with RDTSC from user space before and after their assembly
 * short path in src/kernel/arch/x86/stubs.asm:
 *   - SYS_TICKS (23): reads the kernel's 100 Hz tick counter; the asm entry
 *     answers it without pushing all 15 GPRs or calling C.
 *   - SYS_GETPID (7): pid of the running task, answered by the asm short path.
 *   - SYS_LANG (28): language id, also answered by the asm short path.
 *   - SYS_GETPPID (12): parent pid, also on the asm short path (v0.1.799).
 *   - SYS_SCHED_YIELD (8): cooperative yield, short path when no other task
 *     is READY (v0.1.804).
 *   - SYS_WRITE (1) and SYS_READ (4) on a 64-byte tmpfs file: small-file
 *     read/write short path (v0.1.804).
 *   - SYS_WRITE (1) and SYS_READ (4) on a 4096-byte tmpfs file: fast path
 *     above 256 bytes, direct copy without the bounce buffer (v0.1.815).
 *
 * Also checks the answers are sane (ticks never go backwards, the language id
 * is 0 or 1, the 64-byte file reads back what was written), then exits 0. No
 * scheduler interaction: safe to run from the boot self-test as well as from
 * /bin/sh.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static char out[256];
static unsigned out_len;

static void out_s(const char *s)
{
    while (*s && out_len < sizeof out - 2)
        out[out_len++] = *s++;
}

static void out_u(uint64_t v)
{
    char tmp[24];
    unsigned n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0 && out_len < sizeof out - 2)
        out[out_len++] = tmp[--n];
}

static void out_line(const char *name, const char *what, uint64_t calls,
                     uint64_t cycles)
{
    out_len = 0;
    out_s("asmbench: ");
    out_s(name);
    out_s(" ");
    out_u(calls);
    out_s(" calls = ");
    out_u(cycles / calls);
    out_s(" cycles/call ");
    out_s(what);
    out_s("\n");
    wc_write(STDOUT_FILENO, out, out_len);
}

#define N 20000
#define IO_SIZE 64
#define BIG_SIZE 4096
#define BIG_N 512

static char bigw[BIG_SIZE];
static char bigr[BIG_SIZE];

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    /* warm up the gate and the timer */
    unsigned long first = wc_ticks();
    if (first != wc_ticks() && wc_ticks() < first) {
        wc_write(STDOUT_FILENO, "asmbench: ticks selftest failed\n", 32);
        wc_exit(1);
    }

    uint64_t t0 = rdtsc();
    unsigned long acc = 0;
    for (int i = 0; i < N; i++)
        acc += wc_ticks();
    uint64_t t1 = rdtsc();
    out_line("ticks", "(SYS_TICKS, asm fast path)", N, t1 - t0);

    long pid0 = wc_getpid();
    t0 = rdtsc();
    long pidacc = 0;
    for (int i = 0; i < N; i++) {
        long p = wc_getpid();
        if (p != pid0)
            pidacc = -1;
    }
    t1 = rdtsc();
    out_line("getpid", "(SYS_GETPID, asm fast path)", N, t1 - t0);

    t0 = rdtsc();
    long lang = 0;
    for (int i = 0; i < N; i++)
        lang += wc_lang();
    t1 = rdtsc();
    out_line("lang", "(SYS_LANG, asm fast path)", N, t1 - t0);

    t0 = rdtsc();
    long ppid = 0;
    for (int i = 0; i < N; i++)
        ppid += wc_getppid();
    t1 = rdtsc();
    out_line("getppid", "(SYS_GETPPID, asm fast path)", N, t1 - t0);

    long uid0 = wc_getuid();
    t0 = rdtsc();
    long uidacc = 0;
    for (int i = 0; i < N; i++)
        uidacc += wc_getuid();
    t1 = rdtsc();
    out_line("getuid", "(SYS_GETUID)", N, t1 - t0);

    long gid0 = wc_getgid();
    t0 = rdtsc();
    long gidacc = 0;
    for (int i = 0; i < N; i++)
        gidacc += wc_getgid();
    t1 = rdtsc();
    out_line("getgid", "(SYS_GETGID)", N, t1 - t0);

    t0 = rdtsc();
    long yacc = 0;
    for (int i = 0; i < N; i++)
        yacc += wc_sched_yield();
    t1 = rdtsc();
    out_line("yield", "(SYS_SCHED_YIELD)", N, t1 - t0);

    char wbuf[IO_SIZE];
    char rbuf[IO_SIZE];
    for (int i = 0; i < IO_SIZE; i++)
        wbuf[i] = (char)('A' + (i % 26));
    long fd = wc_open_flags("/tmp/asmbench.io",
                            WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    long wtot = -1, rtot = -1;
    int same = 1;
    if (fd >= 0) {
        /* Warm the file's first block and the descriptor path outside the
         * measured loop, then rewind so the timed writes cover 1.28 MiB in
         * 64-byte calls (under the 4 MiB per-file cap). */
        wc_write(fd, wbuf, IO_SIZE);
        wc_lseek(fd, 0, WC_SEEK_SET);

        t0 = rdtsc();
        wtot = 0;
        for (int i = 0; i < N; i++)
            wtot += wc_write(fd, wbuf, IO_SIZE);
        t1 = rdtsc();
        out_line("file_write", "(SYS_WRITE 64 B tmpfs file)", N, t1 - t0);

        wc_lseek(fd, 0, WC_SEEK_SET);
        t0 = rdtsc();
        rtot = 0;
        for (int i = 0; i < N; i++)
            rtot += wc_read(fd, rbuf, IO_SIZE);
        t1 = rdtsc();
        out_line("file_read", "(SYS_READ 64 B tmpfs file)", N, t1 - t0);
        same = 1;
        for (int i = 0; i < IO_SIZE; i++)
            if (rbuf[i] != wbuf[i])
                same = 0;
        wc_close(fd);
        wc_unlink("/tmp/asmbench.io");
    } else {
        wc_write(STDOUT_FILENO, "asmbench: file open failed\n", 27);
    }

    /* Large-file fast path (> 256 bytes): 512 writes and reads of 4096 bytes,
     * 2 MiB in total, direct between the ring-3 buffer and the tmpfs blocks. */
    for (int i = 0; i < BIG_SIZE; i++)
        bigw[i] = (char)((i * 31 + 7) & 0xFF);
    long bfd = wc_open_flags("/tmp/asmbench.big",
                             WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    long wbig = -1, rbig = -1;
    int big_same = 1;
    if (bfd >= 0) {
        wc_write(bfd, bigw, BIG_SIZE);
        wc_lseek(bfd, 0, WC_SEEK_SET);
        t0 = rdtsc();
        wbig = 0;
        for (int i = 0; i < BIG_N; i++)
            wbig += wc_write(bfd, bigw, BIG_SIZE);
        t1 = rdtsc();
        out_line("file_write_big", "(SYS_WRITE 4096 B tmpfs file)", BIG_N, t1 - t0);

        wc_lseek(bfd, 0, WC_SEEK_SET);
        t0 = rdtsc();
        rbig = 0;
        for (int i = 0; i < BIG_N; i++)
            rbig += wc_read(bfd, bigr, BIG_SIZE);
        t1 = rdtsc();
        out_line("file_read_big", "(SYS_READ 4096 B tmpfs file)", BIG_N, t1 - t0);

        /* Verify the whole 2 MiB content outside the timed loop. */
        wc_lseek(bfd, 0, WC_SEEK_SET);
        for (int i = 0; i < BIG_N; i++) {
            long got = wc_read(bfd, bigr, BIG_SIZE);
            if (got != BIG_SIZE) {
                big_same = 0;
                break;
            }
            for (int k = 0; k < BIG_SIZE; k++)
                if (bigr[k] != bigw[k]) {
                    big_same = 0;
                    break;
                }
        }
        wc_close(bfd);
        wc_unlink("/tmp/asmbench.big");
    } else {
        wc_write(STDOUT_FILENO, "asmbench: big file open failed\n", 30);
    }

    if (pid0 < 0 || pidacc < 0 || (lang != 0 && lang != N) ||
        acc == 0x123456789ULL || (ppid < 0 && pid0 > 0) ||
        uid0 < 0 || uidacc != uid0 * N || gid0 < 0 || gidacc != gid0 * N ||
        yacc != 0 || wtot != (long)N * IO_SIZE ||
        rtot != (long)N * IO_SIZE || !same ||
        wbig != (long)BIG_N * BIG_SIZE || rbig != (long)BIG_N * BIG_SIZE ||
        !big_same) {
        wc_write(STDOUT_FILENO, "asmbench: syscall selftest failed\n", 34);
        wc_exit(1);
    }
    wc_write(STDOUT_FILENO, "asmbench: user selftest ok\n", 27);
    wc_exit(0);
}
