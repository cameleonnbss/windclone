/* WindClone — FIPS 180-4 SHA-256 and RFC 2104 HMAC-SHA256.
 * See sha256.h for why these two shapes exist.
 *
 * The implementation is the plain textbook one: a 16-word message schedule
 * expanded to 64 words, 64 rounds of the compression function, big-endian
 * words on the wire. It is deliberately not optimised - no tables of round
 * constants beyond the 64 the standard publishes, no unrolling - because a
 * handshake hashes a few kilobytes and clarity is worth more here than the
 * milliseconds a message-schedule cache would save.
 *
 * The 64 round constants are the fractional parts of the cube roots of the
 * first 64 primes, copied from FIPS 180-4 section 4.2.2. They are constants
 * of the algorithm, not state, so a static table is correct.
 *
 * SPDX-License-Identifier: MIT
 */
#include "sha256.h"
#include "string.h"

static const uint32_t K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotr(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

/* One 64-byte block through the compression function. The schedule array is
 * 64 words of stack; both this kernel's stack pages and the fixed layout of
 * the standard make that the simplest correct thing. */
static void transform(sha256_ctx *c, const uint8_t *p)
{
    uint32_t w[64];
    uint32_t a, b, d, e, f, g, h;
    uint32_t cc;

    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16)
             | ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3];
    e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;

        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }

    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;

    /* The schedule held message bytes; wipe it so a later block cannot read
     * leftovers. Cheap, and the habit is the point. */
    for (int i = 0; i < 64; i++)
        w[i] = 0;
}

void sha256_init(sha256_ctx *c)
{
    /* FIPS 180-4 section 5.3.3: the initial hash value. */
    c->h[0] = 0x6a09e667u; c->h[1] = 0xbb67ae85u;
    c->h[2] = 0x3c6ef372u; c->h[3] = 0xa54ff53au;
    c->h[4] = 0x510e527fu; c->h[5] = 0x9b05688cu;
    c->h[6] = 0x1f83d9abu; c->h[7] = 0x5be0cd19u;
    c->total = 0;
    c->buflen = 0;
}

void sha256_update(sha256_ctx *c, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    c->total += (uint64_t)len;

    /* Fill the tail from the previous call first. */
    if (c->buflen != 0) {
        size_t need = 64 - c->buflen;
        size_t take = len < need ? len : need;
        memcpy(c->buf + c->buflen, p, take);
        c->buflen += take;
        p += take;
        len -= take;
        if (c->buflen == 64) {
            transform(c, c->buf);
            c->buflen = 0;
        }
    }

    /* Whole blocks go straight from the caller's buffer. */
    while (len >= 64) {
        transform(c, p);
        p += 64;
        len -= 64;
    }

    /* The remainder waits for the next call or for final(). */
    if (len != 0) {
        memcpy(c->buf, p, len);
        c->buflen = len;
    }
}

void sha256_final(sha256_ctx *c, uint8_t out[32])
{
    /* The length field is the message length in bits, taken before the
     * padding below touches `total`. */
    uint64_t bits = c->total * 8;
    uint8_t pad[72];
    size_t padlen = (c->buflen < 56) ? (56 - c->buflen) : (120 - c->buflen);

    memset(pad, 0, sizeof pad);
    pad[0] = 0x80;                    /* the mandatory one bit */
    for (int i = 0; i < 8; i++)
        pad[padlen + i] = (uint8_t)(bits >> (56 - i * 8));

    /* padlen is at most 64 and the length is 8, so the 72-byte buffer always
     * holds one complete padded block sequence. */
    sha256_update(c, pad, padlen + 8);

    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)c->h[i];
    }
    memset(c, 0, sizeof *c);
}

void sha256_hash(const void *data, size_t len, uint8_t out[32])
{
    sha256_ctx c;

    sha256_init(&c);
    sha256_update(&c, data, len);
    sha256_final(&c, out);
}

void hmac_sha256_init(hmac_sha256_ctx *h, const uint8_t *key, size_t keylen)
{
    uint8_t k[64];
    uint8_t pad[64];

    /* RFC 2104: a key longer than the block size is replaced by its hash; a
     * shorter one is right-padded with zeros to the block size. Both cases
     * end up as a 64-byte array here. */
    memset(k, 0, sizeof k);
    if (keylen > 64)
        sha256_hash(key, keylen, k);
    else if (keylen != 0)
        memcpy(k, key, keylen);

    for (int i = 0; i < 64; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x36);
    sha256_init(&h->inner);
    sha256_update(&h->inner, pad, 64);

    for (int i = 0; i < 64; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x5c);
    sha256_init(&h->outer);
    sha256_update(&h->outer, pad, 64);

    /* The padded key and the ipad block are key material. */
    memset(k, 0, sizeof k);
    memset(pad, 0, sizeof pad);
}

void hmac_sha256_update(hmac_sha256_ctx *h, const void *data, size_t len)
{
    sha256_update(&h->inner, data, len);
}

void hmac_sha256_final(hmac_sha256_ctx *h, uint8_t out[32])
{
    uint8_t inner[32];

    sha256_final(&h->inner, inner);
    sha256_update(&h->outer, inner, sizeof inner);
    sha256_final(&h->outer, out);
    memset(inner, 0, sizeof inner);
}

void hmac_sha256(const uint8_t *key, size_t keylen,
                 const void *msg, size_t msglen, uint8_t out[32])
{
    hmac_sha256_ctx h;

    hmac_sha256_init(&h, key, keylen);
    hmac_sha256_update(&h, msg, msglen);
    hmac_sha256_final(&h, out);
}
