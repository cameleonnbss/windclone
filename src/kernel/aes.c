/* WindClone — AES-128 (FIPS 197) and AES-128-GCM (NIST SP 800-38D).
 *
 * The code is deliberately table-light and allocation-free: one 256-byte
 * S-box in .rodata, round keys on the caller's stack, and no integer wider
 * than 32 bits. This kernel is built with -mno-sse -msoft-float, so anything
 * that leaned on vector registers or floating point would fault before it ran.
 *
 * Two details are worth spelling out because they are where a hand-written
 * GCM usually goes wrong:
 *
 * 1) GHASH's multiplication is over GF(2^128) with the reduction polynomial
 *    R = 11100001 || 0^120, and its operands are *bit-reflected* relative to
 *    the usual big-endian reading: the most significant bit of the first byte
 *    is the first bit multiplied. The bit-serial loop below follows the
 *    specification's own pseudocode (Algorithm 1 in SP 800-38D) instead of a
 *    clever table, because the vectors are what have to pass, not a benchmark.
 *
 * 2) The tag is computed over the ciphertext, not the plaintext. Decryption
 *    therefore computes GHASH before it touches the output buffer, compares
 *    the tag in constant time, and only decrypts when it matches. A caller
 *    that ignores the return value still cannot be handed forged plaintext.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "aes.h"
#include "string.h"

/* FIPS 197 Figure 7. One table, read only. */
static const uint8_t sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5,
    0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0,
    0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc,
    0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a,
    0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0,
    0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b,
    0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85,
    0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5,
    0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17,
    0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c,
    0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9,
    0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6,
    0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e,
    0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94,
    0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68,
    0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

/* FIPS 197 §5.2: one round constant per round, 10 rounds for a 128-bit key. */
static const uint8_t rcon[10] = {
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36
};

/* Multiply by x in GF(2^8) modulo x^8 + x^4 + x^3 + x + 1 (0x11b). */
static uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0x00));
}

/* §5.2 KeyExpansion: the 16 key bytes become 44 words; words 4i..4i+3 are
 * round key i. The rotation, the S-box and the round constant are applied
 * every fourth word, which is what makes the schedule one key big. */
void aes128_init(aes128_ctx *c, const uint8_t key[16])
{
    uint8_t *w = c->rk;

    memcpy(w, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        t[0] = w[i - 4];
        t[1] = w[i - 3];
        t[2] = w[i - 2];
        t[3] = w[i - 1];
        if (i % 16 == 0) {
            uint8_t first = t[0];
            t[0] = (uint8_t)(sbox[t[1]] ^ rcon[i / 16 - 1]);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[first];
        }
        for (int j = 0; j < 4; j++)
            w[i + j] = (uint8_t)(w[i - 16 + j] ^ t[j]);
    }
}

static void add_round_key(uint8_t s[16], const uint8_t *rk)
{
    for (int i = 0; i < 16; i++)
        s[i] ^= rk[i];
}

/* §5.1.2 ShiftRows. The state is column-major: byte r + 4c is row r of
 * column c, so row r moves left by r columns exactly as written here. */
static void shift_rows(uint8_t s[16])
{
    uint8_t t[16];

    t[0]  = s[0];  t[1]  = s[5];  t[2]  = s[10]; t[3]  = s[15];
    t[4]  = s[4];  t[5]  = s[9];  t[6]  = s[14]; t[7]  = s[3];
    t[8]  = s[8];  t[9]  = s[13]; t[10] = s[2];  t[11] = s[7];
    t[12] = s[12]; t[13] = s[1];  t[14] = s[6];  t[15] = s[11];
    memcpy(s, t, 16);
}

/* §5.1.3 MixColumns, written in the usual "all four bytes at once" form:
 * each output byte is 2*a ^ 3*b ^ c ^ d, which is the matrix column. */
static void mix_columns(uint8_t s[16])
{
    for (int col = 0; col < 4; col++) {
        uint8_t *p = &s[col * 4];
        uint8_t a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);

        p[0] ^= (uint8_t)(all ^ xtime((uint8_t)(a0 ^ a1)));
        p[1] ^= (uint8_t)(all ^ xtime((uint8_t)(a1 ^ a2)));
        p[2] ^= (uint8_t)(all ^ xtime((uint8_t)(a2 ^ a3)));
        p[3] ^= (uint8_t)(all ^ xtime((uint8_t)(a3 ^ a0)));
    }
}

void aes128_encrypt_block(const aes128_ctx *c, const uint8_t in[16],
                          uint8_t out[16])
{
    uint8_t s[16];

    memcpy(s, in, 16);
    add_round_key(s, c->rk);
    for (int round = 1; round <= 10; round++) {
        for (int i = 0; i < 16; i++)
            s[i] = sbox[s[i]];
        shift_rows(s);
        if (round != 10)              /* the last round has no MixColumns */
            mix_columns(s);
        add_round_key(s, c->rk + round * 16);
    }
    memcpy(out, s, 16);
}

/* --- GCM ------------------------------------------------------------------ */

/* z = x * y in GF(2^128), SP 800-38D Algorithm 1. z may alias x, which is why
 * x is copied: the loop reads one bit of x per iteration while z is written
 * from the first iteration on. */
static void gf_mul(uint8_t z[16], const uint8_t x[16], const uint8_t y[16])
{
    uint8_t xb[16], v[16];

    memcpy(xb, x, 16);
    memcpy(v, y, 16);
    memset(z, 0, 16);
    for (int i = 0; i < 128; i++) {
        if ((xb[i >> 3] >> (7 - (i & 7))) & 1)
            for (int j = 0; j < 16; j++)
                z[j] ^= v[j];
        /* v = v >> 1, and if a 1 fell off the bottom, xor the reduction
         * constant 0xe1 into the top byte. */
        int lsb = v[15] & 1;
        for (int j = 15; j > 0; j--)
            v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
        v[0] >>= 1;
        if (lsb)
            v[0] ^= 0xe1;
    }
}

static void xor16(uint8_t a[16], const uint8_t b[16])
{
    for (int i = 0; i < 16; i++)
        a[i] ^= b[i];
}

/* GHASH over AAD || pad || ciphertext || pad || lengths, SP 800-38D §6.4.
 * Both lengths are in bits, each written big-endian in 8 bytes, which is the
 * final block every GCM tag depends on. The caller passes the ciphertext for
 * both encryption and decryption - the tag is defined over the ciphertext. */
static void ghash(const uint8_t h[16], const uint8_t *aad, int aadlen,
                  const uint8_t *ct, int len, uint8_t out[16])
{
    uint8_t y[16], blk[16];
    uint64_t abits = (uint64_t)(aadlen < 0 ? 0 : aadlen) * 8u;
    uint64_t cbits = (uint64_t)(len < 0 ? 0 : len) * 8u;
    int i;

    memset(y, 0, 16);
    for (i = 0; aad != 0 && i + 16 <= aadlen; i += 16) {
        xor16(y, aad + i);
        gf_mul(y, y, h);
    }
    if (aad != 0 && i < aadlen) {
        memset(blk, 0, 16);
        memcpy(blk, aad + i, (size_t)(aadlen - i));
        xor16(y, blk);
        gf_mul(y, y, h);
    }

    for (i = 0; ct != 0 && i + 16 <= len; i += 16) {
        xor16(y, ct + i);
        gf_mul(y, y, h);
    }
    if (ct != 0 && i < len) {
        memset(blk, 0, 16);
        memcpy(blk, ct + i, (size_t)(len - i));
        xor16(y, blk);
        gf_mul(y, y, h);
    }

    memset(blk, 0, 16);
    for (int k = 0; k < 8; k++) {
        blk[k]     = (uint8_t)(abits >> (56 - 8 * k));
        blk[8 + k] = (uint8_t)(cbits >> (56 - 8 * k));
    }
    xor16(y, blk);
    gf_mul(y, y, h);
    memcpy(out, y, 16);
}

/* J0: for a 96-bit IV it is the IV followed by the counter 1; for any other
 * length it is GHASH of the IV, which the specification defines with the
 * same padding and length block as a message. */
static void make_j0(const gcm_ctx *g, const uint8_t *iv, int ivlen,
                    uint8_t j0[16])
{
    if (ivlen == 12) {
        memcpy(j0, iv, 12);
        j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    } else {
        ghash(g->h, 0, 0, iv, ivlen, j0);
    }
}

/* Increment the low 32 bits of the counter block, big-endian, modulo 2^32.
 * GCM's counter never carries into the 12-byte nonce part. */
static void inc32(uint8_t ctr[16])
{
    for (int i = 15; i >= 12; i--) {
        ctr[i] = (uint8_t)(ctr[i] + 1);
        if (ctr[i] != 0)
            break;
    }
}

/* CTR keystream over len bytes, starting at counter block ctr. */
static void ctr_xor(gcm_ctx *g, uint8_t ctr[16], const uint8_t *in, int len,
                    uint8_t *out)
{
    uint8_t ks[16];

    for (int off = 0; off < len; off += 16) {
        int n = len - off;
        inc32(ctr);
        aes128_encrypt_block(&g->aes, ctr, ks);
        if (n > 16)
            n = 16;
        for (int i = 0; i < n; i++)
            out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
    }
}

void gcm_init(gcm_ctx *g, const uint8_t key[16])
{
    static const uint8_t zero[16] = { 0 };

    aes128_init(&g->aes, key);
    aes128_encrypt_block(&g->aes, zero, g->h);   /* H = E_K(0^128) */
}

void gcm_encrypt(gcm_ctx *g, const uint8_t *iv, int ivlen,
                 const uint8_t *aad, int aadlen,
                 const uint8_t *in, int len, uint8_t *out, uint8_t tag[16])
{
    uint8_t j0[16], ctr[16], s[16], ek[16];

    make_j0(g, iv, ivlen, j0);
    memcpy(ctr, j0, 16);
    ctr_xor(g, ctr, in, len, out);

    /* The tag is GHASH over AAD and ciphertext, masked with E_K(J0). */
    ghash(g->h, aad, aadlen, out, len, s);
    aes128_encrypt_block(&g->aes, j0, ek);
    for (int i = 0; i < 16; i++)
        tag[i] = (uint8_t)(s[i] ^ ek[i]);
}

int gcm_decrypt(gcm_ctx *g, const uint8_t *iv, int ivlen,
                const uint8_t *aad, int aadlen,
                const uint8_t *in, int len, const uint8_t tag[16],
                uint8_t *out)
{
    uint8_t j0[16], s[16], ek[16], diff;
    uint8_t ctr[16];

    make_j0(g, iv, ivlen, j0);
    ghash(g->h, aad, aadlen, in, len, s);
    aes128_encrypt_block(&g->aes, j0, ek);

    /* Constant-time compare: the loop looks at all 16 bytes whether or not an
     * early mismatch has already decided the answer. */
    diff = 0;
    for (int i = 0; i < 16; i++)
        diff |= (uint8_t)(s[i] ^ ek[i] ^ tag[i]);
    if (diff != 0)
        return 0;                    /* forged or corrupt: out stays untouched */

    memcpy(ctr, j0, 16);
    ctr_xor(g, ctr, in, len, out);
    return 1;
}
