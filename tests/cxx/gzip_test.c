/* Host test for the gzip/DEFLATE engine (src/user/gzip_core.h).
 * Builds with the host gcc; checks real round-trips on text and binary,
 * decompression of gzip streams produced by GNU gzip/Python zlib (fixed and
 * dynamic Huffman blocks, FNAME/FEXTRA header flags), and error reporting
 * for bad magic, truncation, CRC corruption and small output buffers.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gzip_core.h"

static int failures = 0;
static int checks = 0;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static int compress_alloc(const unsigned char *in, unsigned long len,
                          unsigned char **out, unsigned long *outlen)
{
    unsigned long cap = len + len / 8 + 128;
    unsigned char *buf = (unsigned char *)malloc(cap ? cap : 1);
    if (!buf)
        return -999;
    int r = gz_compress(in, len, buf, cap, outlen);
    if (r != GZ_OK) {
        free(buf);
        return r;
    }
    *out = buf;
    return GZ_OK;
}

static void roundtrip(const unsigned char *in, unsigned long len,
                      const char *name)
{
    unsigned char *comp = NULL;
    unsigned long clen = 0;
    int r = compress_alloc(in, len, &comp, &clen);
    check(r == GZ_OK, name);
    if (r != GZ_OK) {
        printf("  compress failed: %d\n", r);
        return;
    }
    check(clen >= 19, name);
    check(comp[0] == 0x1f && comp[1] == 0x8b && comp[2] == 8, name);
    check((comp[3] & 0xE0) == 0, name);

    unsigned long cap = len + 64;
    unsigned char *dec = (unsigned char *)malloc(cap ? cap : 1);
    unsigned long dlen = 0;
    int rr = gz_decompress(comp, clen, dec, cap, &dlen);
    check(rr == GZ_OK, name);
    if (rr == GZ_OK) {
        check(dlen == len, name);
        check(len == 0 || memcmp(dec, in, len) == 0, name);
    } else {
        printf("  decompress failed: %d\n", rr);
    }
    free(dec);
    free(comp);
}

static unsigned long hex2bin(const char *hex, unsigned char *out)
{
    unsigned long n = 0;
    for (unsigned long i = 0; hex[i] && hex[i + 1]; i += 2) {
        unsigned v = 0;
        for (int k = 0; k < 2; k++) {
            char c = hex[i + k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        }
        out[n++] = (unsigned char)v;
    }
    return n;
}

static void test_gnu_vector(const char *hex, const unsigned char *want,
                            unsigned long wantlen, const char *name)
{
    unsigned char comp[4096];
    unsigned long clen = hex2bin(hex, comp);
    unsigned char out[8192];
    unsigned long outlen = 0;
    int r = gz_decompress(comp, clen, out, sizeof out, &outlen);
    check(r == GZ_OK, name);
    if (r != GZ_OK) {
        printf("  vector decompress failed: %d\n", r);
        return;
    }
    check(outlen == wantlen, name);
    check(memcmp(out, want, wantlen) == 0, name);
}

int main(void)
{
    /* 1. Empty input (20-byte gzip member). */
    roundtrip((const unsigned char *)"", 0, "empty");

    /* 2. Short text. */
    const char *hello = "hello world\n";
    roundtrip((const unsigned char *)hello, strlen(hello), "hello");

    /* 3. Text with repetition: compressor must really shrink it. */
    char text[8192];
    unsigned long tlen = 0;
    for (int i = 0; i < 64; i++) {
        const char *line = "the quick brown fox jumps over the lazy dog\n";
        memcpy(text + tlen, line, strlen(line));
        tlen += strlen(line);
    }
    unsigned char *comp = NULL;
    unsigned long clen = 0;
    int r = compress_alloc((const unsigned char *)text, tlen, &comp, &clen);
    check(r == GZ_OK, "text compress");
    check(r == GZ_OK && clen < tlen / 2, "text really compressed");
    if (r == GZ_OK && clen < tlen / 2) {
        unsigned long dlen = 0;
        unsigned char *dec = (unsigned char *)malloc(tlen + 16);
        int rr = gz_decompress(comp, clen, dec, tlen + 16, &dlen);
        check(rr == GZ_OK && dlen == tlen &&
              memcmp(dec, text, tlen) == 0, "text roundtrip");
        free(dec);
    }
    free(comp);
    roundtrip((const unsigned char *)text, tlen, "text-large");

    /* 4. All byte values, repeated (binary, exercises 9-bit literals too). */
    unsigned char bin[2048];
    for (unsigned long i = 0; i < sizeof bin; i++)
        bin[i] = (unsigned char)((i * 37u + (i >> 3) * 11u) & 0xFFu);
    for (int rep = 0; rep < 4; rep++)
        roundtrip(bin, sizeof bin, "binary-pattern");

    /* 5. Incompressible pseudo-random binary (stored-like size growth). */
    unsigned char rnd[4096];
    unsigned long seed = 0x12345678UL;
    for (unsigned long i = 0; i < sizeof rnd; i++) {
        seed = seed * 1103515245UL + 12345UL;
        rnd[i] = (unsigned char)(seed >> 16);
    }
    roundtrip(rnd, sizeof rnd, "binary-random");

    /* 6. Overlapping run and long distance match. */
    unsigned char run[300];
    memset(run, 'A', sizeof run);
    roundtrip(run, sizeof run, "run-A");
    unsigned char far[40000];
    for (unsigned long i = 0; i < sizeof far; i++)
        far[i] = (unsigned char)(i % 251);
    memcpy(far + 35000, far, 1000);
    roundtrip(far, sizeof far, "far-match");

    /* 7. Real gzip streams from GNU gzip / Python zlib (fixed + dynamic). */
    const char *v1 = "1f8b0800000000000203cb48cdc9c95728cf2fca49e102002d3b08af0c000000";
    test_gnu_vector(v1, (const unsigned char *)"hello world\n", 12,
                    "gnu hello (fixed)");

    unsigned char v2want[352];
    for (int i = 0; i < 8; i++) {
        const char *line = "the quick brown fox jumps over the lazy dog\n";
        memcpy(v2want + i * 44, line, 44);
    }
    const char *v2 = "1f8b08000000000002032bc94855282ccd4cce56482aca2fcf5348cbaf50c82acd2d2856c82f4b2d5228014ae72456552aa4e4a773958caa25592d00a744757460010000";
    test_gnu_vector(v2, v2want, 352, "gnu fox (dynamic)");

    unsigned char v3want[1024];
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 256; k++)
            v3want[i * 256 + k] = (unsigned char)k;
    const char *v3 = "1f8b08000000000002036360646266616563e7e0e4e2e6e1e5e3171014121611151397909492969195935750545256515553d7d0d4d2d6d1d5d33730343236313533b7b0b4b2b6b1b5b37770747276717573f7f0f4f2f6f1f5f30f080c0a0e090d0b8f888c8a8e898d8b4f484c4a4e494d4bcfc8cccacec9cdcb2f282c2a2e292d2bafa8acaaaea9adab6f686c6a6e696d6befe8eceaeee9edeb9f3071d2e42953a74d9f3173d6ec3973e7cd5fb070d1e2254b972d5fb172d5ea356bd7addfb071d3e62d5bb76ddfb173d7ee3d7bf7ed3f70f0d0e123478f1d3f71f2d4e93367cf9dbf70f1d2e52b57af5dbf71f3d6ed3b77efdd7ff0f0d1e3274f9f3d7ff1f2d5eb376fdfbdfff0f1d3e72f5fbf7dfff1f3d7ef3f7ffffd6718f5ffa8ff47b0ff01264c0bb700040000";
    test_gnu_vector(v3, v3want, 1024, "gnu bytes (dynamic)");

    /* 8. Header with FNAME + FEXTRA + FCOMMENT accepted. */
    {
        unsigned char gz[256];
        unsigned long n = 0;
        /* compress "abcabcabc" first */
        const char *msg = "abcabcabc";
        unsigned char raw[128];
        unsigned long rl = 0;
        r = gz_compress((const unsigned char *)msg, 9, raw, sizeof raw, &rl);
        check(r == GZ_OK, "flags raw");
        /* raw = 10-byte header + block + 8-byte trailer */
        gz[n++] = 0x1f; gz[n++] = 0x8b; gz[n++] = 8;
        gz[n++] = 0x04 | 0x08 | 0x10; /* FEXTRA FNAME FCOMMENT */
        for (int i = 0; i < 4; i++) gz[n++] = 0;
        gz[n++] = 0; gz[n++] = 3;
        gz[n++] = 2; gz[n++] = 0; gz[n++] = 'X'; gz[n++] = 'Y';
        gz[n++] = 'n'; gz[n++] = 'a'; gz[n++] = 'm'; gz[n++] = 'e'; gz[n++] = 0;
        gz[n++] = 'c'; gz[n++] = 0;
        memcpy(gz + n, raw + 10, rl - 10);
        n += rl - 10;
        unsigned char out[64];
        unsigned long ol = 0;
        int rr = gz_decompress(gz, n, out, sizeof out, &ol);
        check(rr == GZ_OK && ol == 9 && memcmp(out, msg, 9) == 0,
              "header flags");
    }

    /* 9. Error detection. */
    unsigned char good[128];
    unsigned long gl = 0;
    r = gz_compress((const unsigned char *)"payload payload payload", 23,
                    good, sizeof good, &gl);
    check(r == GZ_OK, "err base compress");
    if (r == GZ_OK) {
        unsigned char out[128];
        unsigned long ol = 0;
        check(gz_decompress(good, gl - 1, out, sizeof out, &ol) == GZ_ERR_TRUNC,
              "truncated");
        check(gz_decompress(good, 5, out, sizeof out, &ol) == GZ_ERR_TRUNC,
              "short header");
        unsigned char bad[128];
        memcpy(bad, good, gl);
        bad[0] = 0x1e;
        check(gz_decompress(bad, gl, out, sizeof out, &ol) == GZ_ERR_FORMAT,
              "bad magic");
        memcpy(bad, good, gl);
        bad[2] = 9;
        check(gz_decompress(bad, gl, out, sizeof out, &ol) == GZ_ERR_FORMAT,
              "bad method");
        memcpy(bad, good, gl);
        bad[gl - 8] ^= 0x55;
        check(gz_decompress(bad, gl, out, sizeof out, &ol) == GZ_ERR_CRC,
              "bad crc");
        memcpy(bad, good, gl);
        bad[gl - 4] ^= 0x01;
        check(gz_decompress(bad, gl, out, sizeof out, &ol) == GZ_ERR_FORMAT,
              "bad isize");
        check(gz_decompress(good, gl, out, 4, &ol) == GZ_ERR_OUTPUT,
              "output too small");
        unsigned char comp_small[8];
        unsigned long csl = 0;
        check(gz_compress((const unsigned char *)"payload payload payload", 23,
                          comp_small, sizeof comp_small, &csl) == GZ_ERR_OUTPUT,
              "compress cap too small");
    }

    /* 10. CRC32 known values. */
    check(gz_crc32((const unsigned char *)"123456789", 9) == 0xCBF43926UL,
          "crc32 vector");
    check(gz_crc32((const unsigned char *)"", 0) == 0UL, "crc32 empty");

    /* 11. Stored block (BTYPE=00) decompression, hand-built member. */
    {
        unsigned char gz[64];
        unsigned long n = 0;
        gz[n++] = 0x1f; gz[n++] = 0x8b; gz[n++] = 8; gz[n++] = 0;
        for (int i = 0; i < 4; i++) gz[n++] = 0;
        gz[n++] = 0; gz[n++] = 3;
        gz[n++] = 0x01;               /* BFINAL=1 BTYPE=00, rest pad zeros */
        const char *s = "stored-block-data";
        unsigned sl = (unsigned)strlen(s);
        gz[n++] = (unsigned char)(sl & 0xFF);
        gz[n++] = (unsigned char)(sl >> 8);
        gz[n++] = (unsigned char)(~sl & 0xFF);
        gz[n++] = (unsigned char)((~sl >> 8) & 0xFF);
        memcpy(gz + n, s, sl);
        n += sl;
        unsigned long crc = gz_crc32((const unsigned char *)s, sl);
        for (int i = 0; i < 4; i++) gz[n++] = (unsigned char)(crc >> (8 * i));
        for (int i = 0; i < 4; i++) gz[n++] = (unsigned char)(sl >> (8 * i));
        unsigned char out[64];
        unsigned long ol = 0;
        int rr = gz_decompress(gz, n, out, sizeof out, &ol);
        check(rr == GZ_OK && ol == sl && memcmp(out, s, sl) == 0,
              "stored block");
    }

    printf("gzip_host_test: %d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
