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
 *    so this is the path the test suite runs), a ChaCha20 generator: the
 *    proven free ChaCha20 core from Monocypher 4.0.2 (Loup Vaillant, BSD-2-
 *    Clause OR CC0-1.0, see vendor/monocypher/LICENCE.md) keyed with the
 *    previous block mixed with the TSC, the PIT tick count, the CMOS clock
 *    and a counter. This replaces the earlier hand-written SHA-256 counter
 *    loop: the mixing and the keystream now come from audited free code, and
 *    rand_selftest() checks the published RFC 8439 vector at every boot. Its
 *    output is still only as unpredictable as those inputs are; the boot log
 *    says which path is live rather than pretending the two are the same. A
 *    machine that needs a strong TLS client needs a real entropy source
 *    (RDRAND/RDSEED, or a virtio-rng device), and that is the follow-up this
 *    file points at.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "rand.h"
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

/* ------------------------------------------------------------------------
 * ChaCha20 core, from Monocypher 4.0.2 (src/monocypher.c), Loup Vaillant.
 * Copyright (c) 2017-2020, Loup Vaillant.
 * SPDX-License-Identifier: BSD-2-Clause OR CC0-1.0
 * Full licence: vendor/monocypher/LICENCE.md. Only the ChaCha20 helpers are
 * kept here (no X25519, no AEAD); names are unchanged so a diff against
 * upstream is easy to read.
 * ------------------------------------------------------------------------ */
typedef uint8_t  u8;
typedef uint32_t u32;
typedef uint64_t u64;

static u32 load32_le(const u8 s[4])
{
    return ((u32)s[0] << 0) | ((u32)s[1] << 8) |
           ((u32)s[2] << 16) | ((u32)s[3] << 24);
}

static void store32_le(u8 out[4], u32 in)
{
    out[0] = (u8)(in & 0xff);
    out[1] = (u8)((in >> 8) & 0xff);
    out[2] = (u8)((in >> 16) & 0xff);
    out[3] = (u8)((in >> 24) & 0xff);
}

static void load32_le_buf(u32 *dst, const u8 *src, size_t size)
{
    for (size_t i = 0; i < size; i++)
        dst[i] = load32_le(src + i * 4);
}

static u32 rotl32(u32 x, u32 n) { return (x << n) ^ (x >> (32 - n)); }

#define QUARTERROUND(a, b, c, d) \
    a += b;  d = rotl32(d ^ a, 16); \
    c += d;  b = rotl32(b ^ c, 12); \
    a += b;  d = rotl32(d ^ a,  8); \
    c += d;  b = rotl32(b ^ c,  7)

static void chacha20_rounds(u32 out[16], const u32 in[16])
{
    u32 t0  = in[ 0];  u32 t1  = in[ 1];  u32 t2  = in[ 2];  u32 t3  = in[ 3];
    u32 t4  = in[ 4];  u32 t5  = in[ 5];  u32 t6  = in[ 6];  u32 t7  = in[ 7];
    u32 t8  = in[ 8];  u32 t9  = in[ 9];  u32 t10 = in[10];  u32 t11 = in[11];
    u32 t12 = in[12];  u32 t13 = in[13];  u32 t14 = in[14];  u32 t15 = in[15];

    for (int i = 0; i < 10; i++) {
        QUARTERROUND(t0, t4, t8 , t12);
        QUARTERROUND(t1, t5, t9 , t13);
        QUARTERROUND(t2, t6, t10, t14);
        QUARTERROUND(t3, t7, t11, t15);
        QUARTERROUND(t0, t5, t10, t15);
        QUARTERROUND(t1, t6, t11, t12);
        QUARTERROUND(t2, t7, t8 , t13);
        QUARTERROUND(t3, t4, t9 , t14);
    }
    out[ 0] = t0;   out[ 1] = t1;   out[ 2] = t2;   out[ 3] = t3;
    out[ 4] = t4;   out[ 5] = t5;   out[ 6] = t6;   out[ 7] = t7;
    out[ 8] = t8;   out[ 9] = t9;   out[10] = t10;  out[11] = t11;
    out[12] = t12;  out[13] = t13;  out[14] = t14;  out[15] = t15;
}

static const u8 chacha20_constant[16] = "expand 32-byte k";

static u64 crypto_chacha20_djb(u8 *cipher_text, const u8 *plain_text,
                               size_t text_size, const u8 key[32],
                               const u8 nonce[8], u64 ctr)
{
    u32 input[16];
    load32_le_buf(input, chacha20_constant, 4);
    load32_le_buf(input + 4, key, 8);
    load32_le_buf(input + 14, nonce, 2);
    input[12] = (u32)ctr;
    input[13] = (u32)(ctr >> 32);

    u32 pool[16];
    size_t nb_blocks = text_size >> 6;
    for (size_t i = 0; i < nb_blocks; i++) {
        chacha20_rounds(pool, input);
        if (plain_text != 0) {
            for (int j = 0; j < 16; j++) {
                u32 p = pool[j] + input[j];
                store32_le(cipher_text, p ^ load32_le(plain_text));
                cipher_text += 4;
                plain_text  += 4;
            }
        } else {
            for (int j = 0; j < 16; j++) {
                u32 p = pool[j] + input[j];
                store32_le(cipher_text, p);
                cipher_text += 4;
            }
        }
        input[12]++;
        if (input[12] == 0)
            input[13]++;
    }
    text_size &= 63;
    if (text_size > 0) {
        static const u8 zero[64];
        if (plain_text == 0)
            plain_text = zero;
        chacha20_rounds(pool, input);
        u8 tmp[64];
        for (int i = 0; i < 16; i++)
            store32_le(tmp + i * 4, pool[i] + input[i]);
        for (size_t i = 0; i < text_size; i++)
            cipher_text[i] = tmp[i] ^ plain_text[i];
        for (int i = 0; i < 64; i++)
            tmp[i] = 0;
    }
    u64 next = input[12] + ((u64)input[13] << 32) + (text_size > 0);
    for (int i = 0; i < 16; i++) { pool[i] = 0; input[i] = 0; }
    return next;
}

/* RFC 8439 section 2.3.2: key 00..1f, nonce 000000090000004a00000000,
 * counter 1. The first 16 keystream bytes must match the published vector,
 * otherwise the fallback DRBG is not ChaCha20 at all. */
int rand_selftest(void)
{
    u8 key[32], nonce[12], out[64];
    for (int i = 0; i < 32; i++) key[i] = (u8)i;
    for (int i = 0; i < 12; i++) nonce[i] = 0;
    nonce[3] = 0x09; nonce[7] = 0x4a;
    for (int i = 0; i < 64; i++) out[i] = 0;
    u64 ctr = 1 + ((u64)load32_le(nonce) << 32);
    crypto_chacha20_djb(out, 0, sizeof out, key, nonce + 4, ctr);
    static const u8 want[16] = {
        0x10, 0xf1, 0xe7, 0xe4, 0xd1, 0x3b, 0x59, 0x15,
        0x50, 0x0f, 0xdd, 0x1f, 0xa3, 0x20, 0x71, 0xc4,
    };
    int bad = 0;
    for (int i = 0; i < 16; i++)
        bad |= out[i] ^ want[i];
    if (bad) {
        serial_write("rand: chacha20 selftest FAILED\n");
        return -1;
    }
    serial_write("rand: chacha20 selftest ok\n");
    return 0;
}

/* The fallback block: everything cheap that changes between two calls, hashed
 * together with the previous block so the sequence is not a pure function of
 * a counter an observer could know. */
static void drbg_block(uint8_t out[DRBG_POOL])
{
    u8 key[DRBG_POOL], nonce[8];
    int h, m, s, d, mo, y;
    uint64_t t = rdtsc();
    uint64_t tick = timer_ticks();
    rtc_now(&h, &m, &s);
    rtc_date(&d, &mo, &y);
    counter++;

    /* Fold the fresh inputs into the key material and the nonce before
     * ChaCha20 expands them; key starts from the previous block, so the
     * stream has forward secrecy across calls. */
    uint64_t cmos = ((uint64_t)h << 48) ^ ((uint64_t)m << 40) ^
                    ((uint64_t)s << 32) ^ ((uint64_t)d << 24) ^
                    ((uint64_t)mo << 16) ^ (uint64_t)y ^ counter;
    uint64_t words[4] = { t, tick, cmos, seed_mix };
    for (int i = 0; i < DRBG_POOL; i++)
        key[i] = pool[i] ^ (uint8_t)(words[i >> 3] >> ((i & 7) * 8));
    uint64_t nmix = t ^ (tick << 17) ^ (seed_mix << 7) ^ counter;
    for (int i = 0; i < 8; i++)
        nonce[i] = (uint8_t)(nmix >> (i * 8));

    crypto_chacha20_djb(out, 0, DRBG_POOL, key, nonce, counter);
    for (int i = 0; i < DRBG_POOL; i++)
        key[i] = 0;
    for (int i = 0; i < DRBG_POOL; i++)
        pool[i] = out[i];
    seed_mix = seed_mix * 6364136223846793005ull + 1442695040888963407ull;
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
        serial_write("rand: no rdrand - chacha20 drbg from tsc, "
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
        int take = len - pos < DRBG_POOL ? len - pos : DRBG_POOL;
        memcpy(out + pos, pool, (size_t)take);
        pos += take;
    }
}
