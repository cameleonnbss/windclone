/* WindClone — the kernel's random bytes, and an honest account of where they
 * come from.
 *
 * A TLS client needs two kinds of randomness: 32 public bytes for the
 * ClientHello random, and a private scalar for ECDHE that an attacker must not
 * be able to guess. The second one is the whole security of the key exchange,
 * so the source has to be named rather than assumed.
 *
 * Two sources exist here:
 *
 * 1) RDRAND, when the CPU advertises it. It is a hardware generator inside the
 *    core, reseeded from its own entropy source, and it is what a modern CPU
 *    has instead of a dedicated chip. We check CPUID leaf 1, ECX bit 30, and
 *    only then issue the instruction - on a CPU without it, the opcode is an
 *    invalid instruction and would fault in ring 0 with no help in sight.
 *
 * 2) When RDRAND is absent (QEMU's default qemu64 CPU model does not have it,
 *    so this is the path the test suite runs), a hash-based generator: SHA-256
 *    over a counter, the TSC, the PIT tick count, the CMOS second, and the
 *    previous block. Its output is unpredictable only to the extent that those
 *    inputs are; TSC jitter under an emulator is real but small. This is a
 *    fallback for a hobby kernel, and the boot log says which path is live
 *    rather than pretending the two are the same. A machine that needs a
 *    strong TLS client needs a real entropy source (RDRAND/RDSEED, or a
 *    virtio-rng device), and that is the follow-up this file points at.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "rand.h"
#include "sha256.h"
#include "timer.h"
#include "rtc.h"
#include "serial.h"
#include "string.h"

#define DRBG_POOL 32

static int      have_rdrand;       /* CPUID said yes and one call worked     */
static int      probed;
static uint8_t  pool[DRBG_POOL];   /* last block: feeds the next one         */
static uint64_t counter;
static uint64_t seed_mix;

/* CPUID leaf 1, ECX bit 30 = RDRAND. The inline asm is the only way to ask;
 * there is no intrinsic in a freestanding build. `volatile` matters: gcc would
 * otherwise be free to fold the two reads into one. */
static int cpu_has_rdrand(void)
{
    uint32_t eax, ebx, ecx, edx;

    eax = 1;
    __asm__ volatile("cpuid"
                     : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                     : "a"(eax));
    (void)ebx;
    (void)edx;
    return (ecx & (1u << 30)) != 0;
}

/* One 64-bit RDRAND, retried the number of times Intel's manual suggests.
 * CF=1 means the value is good; CF=0 means the generator was temporarily out
 * of entropy and the destination must be ignored. Returns 0 on failure. */
static int rdrand64(uint64_t *out)
{
    uint64_t v;
    unsigned char ok;

    for (int i = 0; i < 10; i++) {
        __asm__ volatile("rdrand %0; setc %1"
                         : "=r"(v), "=qm"(ok)
                         : : "cc");
        if (ok) {
            *out = v;
            return 1;
        }
    }
    return 0;
}

static uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* The fallback block: everything cheap that changes between two calls, hashed
 * together with the previous block so the sequence is not a pure function of
 * a counter an observer could know. */
static void drbg_block(uint8_t out[DRBG_POOL])
{
    sha256_ctx c;
    uint8_t tmp[8];
    int h, m, s, d, mo, y;

    counter++;
    sha256_init(&c);
    sha256_update(&c, pool, sizeof pool);

    tmp[0] = (uint8_t)(counter >> 56); tmp[1] = (uint8_t)(counter >> 48);
    tmp[2] = (uint8_t)(counter >> 40); tmp[3] = (uint8_t)(counter >> 32);
    tmp[4] = (uint8_t)(counter >> 24); tmp[5] = (uint8_t)(counter >> 16);
    tmp[6] = (uint8_t)(counter >> 8);  tmp[7] = (uint8_t)counter;
    sha256_update(&c, tmp, sizeof tmp);

    uint64_t t = rdtsc();
    for (int i = 0; i < 8; i++)
        tmp[i] = (uint8_t)(t >> (i * 8));
    sha256_update(&c, tmp, sizeof tmp);

    t = timer_ticks();
    for (int i = 0; i < 8; i++)
        tmp[i] = (uint8_t)(t >> (i * 8));
    sha256_update(&c, tmp, sizeof tmp);

    /* The CMOS registers change once a second; a boot has one or two ticks of
     * them to offer, so this is only a small part of the mix. */
    rtc_now(&h, &m, &s);
    rtc_date(&d, &mo, &y);
    tmp[0] = (uint8_t)h; tmp[1] = (uint8_t)m; tmp[2] = (uint8_t)s;
    tmp[3] = (uint8_t)d; tmp[4] = (uint8_t)mo; tmp[5] = (uint8_t)y;
    sha256_update(&c, tmp, 6);

    sha256_final(&c, out);
}

void wc_rand_init(void)
{
    uint64_t probe = 0;

    if (probed)
        return;
    probed = 1;

    /* Seed the fallback pool from the boot's own state before either path is
     * used, so the first wc_rand_bytes() call has something behind it. */
    for (int i = 0; i < DRBG_POOL; i++)
        pool[i] = (uint8_t)(rdtsc() >> ((i & 7) * 8));
    seed_mix = rdtsc() ^ timer_ticks();

    have_rdrand = cpu_has_rdrand() && rdrand64(&probe);
    if (have_rdrand) {
        serial_write("rand: rdrand available - hardware random for tls\n");
    } else {
        serial_write("rand: no rdrand - sha256 drbg from tsc, "
                     "tick count and cmos (weaker, see rand.c)\n");
    }
}

void wc_rand_bytes(uint8_t *out, int len)
{
    if (!probed)
        wc_rand_init();
    if (out == 0 || len <= 0)
        return;

    /* RDRAND first, in 8-byte pieces; a failed call falls back to the hash
     * generator for the rest of this request rather than leaving zeros. */
    if (have_rdrand) {
        int i = 0;
        while (i < len) {
            uint64_t v = 0;
            if (!rdrand64(&v)) {
                have_rdrand = 0;
                break;
            }
            for (int b = 0; b < 8 && i < len; b++, i++)
                out[i] = (uint8_t)(v >> (b * 8));
        }
        if (i == len)
            return;
    }

    int pos = 0;
    while (pos < len) {
        drbg_block(pool);
        /* Mix the previous seed too: if two boots share a TSC value (a restored
         * snapshot does), the generated stream still differs. */
        for (int i = 0; i < DRBG_POOL; i++)
            pool[i] ^= (uint8_t)(seed_mix >> ((i & 7) * 8));
        seed_mix = seed_mix * 6364136223846793005ull + 1442695040888963407ull;
        int take = len - pos < DRBG_POOL ? len - pos : DRBG_POOL;
        memcpy(out + pos, pool, (size_t)take);
        pos += take;
    }
}
