/* WindClone — assembly hot-path selftest and microbenchmarks.
 *
 * Correctness first: a wrong memcpy is a kernel panic waiting for a page
 * boundary, so every primitive is checked over all sizes 0..257 at every
 * source/destination misalignment, plus overlapping memmove in both
 * directions and memcmp differences at the first and last byte.
 *
 * Then the clock: RDTSC around fixed loops gives cycles per call, printed as
 * `asmbench: ...` lines. The same benchmark runs before and after switching
 * the implementation to src/kernel/string_asm.asm, so the log carries its own
 * before/after evidence instead of a remembered number.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "string.h"
#include "serial.h"
#include "perf.h"
#include "kassert.h"
#include "asmproof.h"

static uint8_t ab_src[8192] __attribute__((aligned(64)));
static uint8_t ab_dst[8192] __attribute__((aligned(64)));
static char ab_str[512];

/* One saved syscall/context frame: struct syscall_frame is 22 qwords. */
struct ab_ctx { uint64_t w[22]; };
static struct ab_ctx ab_ctx_src, ab_ctx_dst;
extern void ctx_copy_asm(void *dst, const void *src);

/* Reference implementation of the overwriting backward copy (the old C /
 * byte-loop shape) so the boot log shows the measured gain of the asm path. */
static void memmove_ref_back(void *dst, const void *src, unsigned n)
{
    unsigned char *d = (unsigned char *)dst + n;
    const unsigned char *s = (const unsigned char *)src + n;
    while (n--) *--d = *--s;
}

static void ab_fail(const char *what, unsigned a, unsigned b)
{
    serial_write("asmbench: FAIL ");
    serial_write(what);
    serial_write(" a=");
    serial_write_dec(a);
    serial_write(" b=");
    serial_write_dec(b);
    serial_write("\n");
    panic("asmbench: byte-copy selftest failed");
}

static void ab_selftest(void)
{
    /* Every size with every alignment pair. The pattern depends on the index
     * so a copy that repeats a byte or shifts by one is caught immediately. */
    for (unsigned so = 0; so < 16; so++) {
        for (unsigned doff = 0; doff < 16; doff++) {
            for (unsigned n = 0; n <= 257; n++) {
                for (unsigned i = 0; i < n; i++)
                    ab_src[so + i] = (uint8_t)(i * 37u + so * 11u + 0x5Au);
                /* poison the destination so a missing byte is visible */
                for (unsigned i = 0; i < n + 16; i++)
                    ab_dst[doff + i] = 0xEE;
                uint8_t *want = ab_dst + doff;
                memcpy(ab_dst + doff, ab_src + so, n);
                for (unsigned i = 0; i < n; i++)
                    if (ab_dst[doff + i] != ab_src[so + i])
                        ab_fail("memcpy", n, i);
                /* memmove forward overlap: dst = src + 1 */
                for (unsigned i = 0; i < n; i++)
                    ab_src[so + i] = (uint8_t)(i * 13u + 7u);
                memmove(ab_src + so + 1, ab_src + so, n);
                for (unsigned i = 0; i < n; i++)
                    if (ab_src[so + 1 + i] != (uint8_t)(i * 13u + 7u))
                        ab_fail("memmove forward", n, i);
                /* memmove backward overlap: dst = src - 1 */
                for (unsigned i = 0; i < n; i++)
                    ab_src[so + 1 + i] = (uint8_t)(i * 17u + 3u);
                memmove(ab_src + so, ab_src + so + 1, n);
                for (unsigned i = 0; i < n; i++)
                    if (ab_src[so + i] != (uint8_t)(i * 17u + 3u))
                        ab_fail("memmove backward", n, i);
                /* and a 5-byte overlap, so the qword backward path is exercised
                 * with a distance smaller than one qword. */
                if (n >= 5) {
                    for (unsigned i = 0; i < n; i++)
                        ab_src[so + 5 + i] = (uint8_t)(i * 19u + 11u);
                    memmove(ab_src + so, ab_src + so + 5, n - 5);
                    for (unsigned i = 0; i < n - 5; i++)
                        if (ab_src[so + i] != (uint8_t)(i * 19u + 11u))
                            ab_fail("memmove backward 5", n, i);
                }
                (void)want;
                /* memset must fill exactly n bytes, no more. */
                for (unsigned i = 0; i < n + 16; i++)
                    ab_dst[doff + i] = 0x77;
                memset(ab_dst + doff, 0xA5, n);
                for (unsigned i = 0; i < n; i++)
                    if (ab_dst[doff + i] != 0xA5)
                        ab_fail("memset", n, i);
                for (unsigned i = n; i < n + 16; i++)
                    if (ab_dst[doff + i] != 0x77)
                        ab_fail("memset overrun", n, i);
                /* memcmp: equal buffers, then one difference at each end. */
                for (unsigned i = 0; i < n; i++)
                    ab_src[so + i] = ab_dst[doff + i] = (uint8_t)(i ^ 0x3C);
                if (n > 0 && memcmp(ab_src + so, ab_dst + doff, n) != 0)
                    ab_fail("memcmp equal", n, 0);
                if (n > 0) {
                    ab_dst[doff + n - 1] ^= 0x01;
                    if (memcmp(ab_src + so, ab_dst + doff, n) == 0)
                        ab_fail("memcmp tail", n, 0);
                    ab_dst[doff + n - 1] ^= 0x01;
                    ab_dst[doff] ^= 0x80;
                    if (memcmp(ab_src + so, ab_dst + doff, n) == 0)
                        ab_fail("memcmp head", n, 0);
                }
            }
        }
    }

    /* strlen: every length 0..300 at every misalignment 0..15. */
    for (unsigned off = 0; off < 16; off++) {
        for (unsigned n = 0; n <= 300; n++) {
            for (unsigned i = 0; i < n; i++)
                ab_str[off + i] = 'a';
            ab_str[off + n] = '\0';
            if (strlen(ab_str + off) != n)
                ab_fail("strlen", n, off);
        }
    }

    /* memchr: the REPNE SCASB scan finds the marker at every position and
     * reports no match when the byte is absent (or the length is zero). */
    for (unsigned off = 0; off < 16; off++) {
        for (unsigned n = 0; n <= 150; n++) {
            for (unsigned i = 0; i < n; i++)
                ab_str[off + i] = 'a';
            void *mark = 0;
            if (n > 0) {
                unsigned k = n / 2;
                ab_str[off + k] = 'Z';
                mark = ab_str + off + k;
            }
            ab_str[off + n] = '\0';
            if (memchr(ab_str + off, 'Z', n) != mark)
                ab_fail("memchr hit", n, off);
            if (memchr(ab_str + off, 'Q', n) != 0)
                ab_fail("memchr miss", n, off);
            if (memchr(ab_str + off, 'Z', 0) != 0)
                ab_fail("memchr zero", n, off);
        }
    }
}

static void bench_line(const char *name, unsigned size, unsigned reps,
                       uint64_t delta)
{
    serial_write("asmbench: ");
    serial_write(name);
    serial_write(" ");
    serial_write_dec(size);
    serial_write("B x");
    serial_write_dec(reps);
    serial_write(" = ");
    serial_write_dec(delta / reps);
    serial_write(" cycles/call\n");
}

void asmproof_boot(void)
{
    ab_selftest();

    /* Warm the cache before timing, exactly once for every size. */
    memset(ab_dst, 0, sizeof ab_dst);

    volatile uint64_t sink = 0;

    /* 4096-byte bulk copy: page-sized, the shape VFS/ELF/initrd traffic uses. */
    uint64_t t0 = perf_rdtsc();
    for (int i = 0; i < 128; i++) {
        memcpy(ab_dst, ab_src, 4096);
        sink += ab_dst[i & 4095];
    }
    uint64_t t1 = perf_rdtsc();
    bench_line("memcpy", 4096, 128, t1 - t0);

    /* 64-byte copy: paths, dirents, strings. */
    t0 = perf_rdtsc();
    for (int i = 0; i < 4096; i++) {
        memcpy(ab_dst + (i & 63), ab_src, 64);
        sink += ab_dst[(i & 63) + 7];
    }
    t1 = perf_rdtsc();
    bench_line("memcpy", 64, 4096, t1 - t0);

    t0 = perf_rdtsc();
    for (int i = 0; i < 256; i++) {
        memset(ab_dst, (i & 0x7F) + 1, 4096);
        sink += ab_dst[i];
    }
    t1 = perf_rdtsc();
    bench_line("memset", 4096, 256, t1 - t0);

    for (int i = 0; i < 255; i++)
        ab_str[i] = 'x';
    ab_str[255] = '\0';
    t0 = perf_rdtsc();
    for (int i = 0; i < 4096; i++) {
        sink += strlen(ab_str);
        ab_str[i & 127] = (char)('a' + (i & 15));
    }
    t1 = perf_rdtsc();
    bench_line("strlen", 255, 4096, t1 - t0);

    /* Context-switch frame copy (sched_switch saves and restores one of
     * these per switch). The loop changes one word of the source so the
     * compiler cannot collapse the copies. */
    for (unsigned i = 0; i < 22; i++)
        ab_ctx_src.w[i] = i * 0x1111111111111111ULL;
    for (unsigned i = 0; i < 22; i++)
        ab_ctx_dst.w[i] = 0;
    ctx_copy_asm(&ab_ctx_dst, &ab_ctx_src);
    for (unsigned i = 0; i < 22; i++)
        if (ab_ctx_dst.w[i] != ab_ctx_src.w[i]) {
            serial_write("asmbench: FAIL ctx_copy word ");
            serial_write_dec(i);
            serial_write("\n");
            panic("asmbench: context frame copy selftest failed");
        }
    t0 = perf_rdtsc();
    for (int i = 0; i < 4096; i++) {
        ctx_copy_asm(&ab_ctx_dst, &ab_ctx_src);
        sink += ab_ctx_dst.w[i % 22];
        ab_ctx_src.w[i % 22] += 1;
    }
    t1 = perf_rdtsc();
    bench_line("ctxcopy", (unsigned)sizeof ab_ctx_src, 4096, t1 - t0);

    /* Overlapping backward copy (scrollback / VFS move): old byte loop vs the
     * new qword asm path, in the same run. */
    for (unsigned i = 0; i < 4096; i++) ab_src[i] = (uint8_t)i;
    t0 = perf_rdtsc();
    for (int i = 0; i < 256; i++) {
        memmove_ref_back(ab_src + 1, ab_src, 4096);
        sink += ab_src[i & 4095];
    }
    t1 = perf_rdtsc();
    uint64_t ref_cyc = t1 - t0;
    t0 = perf_rdtsc();
    for (int i = 0; i < 256; i++) {
        memmove(ab_src + 1, ab_src, 4096);
        sink += ab_src[i & 4095];
    }
    t1 = perf_rdtsc();
    uint64_t asm_cyc = t1 - t0;
    serial_write("asmbench: memmove 4096B x256 ref=");
    serial_write_dec(ref_cyc / 256);
    serial_write(" cycles/call asm=");
    serial_write_dec(asm_cyc / 256);
    serial_write(" cycles/call gain=");
    if (asm_cyc > 0)
        serial_write_dec((ref_cyc > asm_cyc ? (ref_cyc - asm_cyc) * 100 / ref_cyc : 0));
    else
        serial_write_dec(0);
    serial_write("%\n");

    if (sink == 0x123456789ULL)  /* keep the volatile sink alive */
        serial_write("");

    serial_write("step: asm copy ok (memcpy/memmove/memset/memcmp/memchr/strlen selftest)\n");
}
