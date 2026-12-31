/* WindClone — .wcpkg package format core (format v1).
 *
 * Pure helpers shared by /bin/apt, /bin/winget, the repository builder and
 * the host tests: SHA-256, base64 decoding, path checks, index parsing,
 * package parsing, verification and install/uninstall through a small fs
 * callback table.  No syscalls and no libc: userland programs include this
 * header directly, and tests/cxx/wcpkg_test.c compiles it hosted.
 *
 * See docs/packages/WCPKG.md for the text format.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCPKG_CORE_H
#define WINDCLONE_WCPKG_CORE_H

#include <stddef.h>
#include <stdint.h>

#define WCPKG_INDEX_MAX        64
#define WCPKG_NAME_MAX         32
#define WCPKG_VER_MAX          24
#define WCPKG_DESC_MAX         96
#define WCPKG_PATH_MAX         96
#define WCPKG_FILENAME_MAX     80
#define WCPKG_FILES_MAX        8
#define WCPKG_DEPS_MAX         8
#define WCPKG_SHA_HEX          65
#define WCPKG_FILE_MAX         (256 * 1024)

struct wcpkg_sha256 {
    uint32_t h[8];
    uint64_t total;
    uint8_t  block[64];
    unsigned blen;
};

/* --- tiny string helpers ------------------------------------------------ */
static inline int wcpkg_streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static inline int wcpkg_starts(const char *s, const char *p)
{
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static inline size_t wcpkg_strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static inline int wcpkg_copy(char *out, size_t cap, const char *s, size_t n)
{
    if (n + 1 > cap) return -1;
    for (size_t i = 0; i < n; i++) out[i] = s[i];
    out[n] = '\0';
    return 0;
}

static inline int wcpkg_eq_span(const char *a, size_t n, const char *b)
{
    size_t bl = 0;
    while (b[bl] != '\0') bl++;
    if (bl != n) return 0;
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

/* --- SHA-256 ------------------------------------------------------------ */
static const uint32_t wcpkg_sha_k[64] = {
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

static inline uint32_t wcpkg_rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static inline void wcpkg_sha_block(struct wcpkg_sha256 *c, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = wcpkg_rotr(w[i - 15], 7) ^ wcpkg_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = wcpkg_rotr(w[i - 2], 17) ^ wcpkg_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = wcpkg_rotr(e, 6) ^ wcpkg_rotr(e, 11) ^ wcpkg_rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + wcpkg_sha_k[i] + w[i];
        uint32_t S0 = wcpkg_rotr(a, 2) ^ wcpkg_rotr(a, 13) ^ wcpkg_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static inline void wcpkg_sha256_init(struct wcpkg_sha256 *c)
{
    c->h[0] = 0x6a09e667u; c->h[1] = 0xbb67ae85u;
    c->h[2] = 0x3c6ef372u; c->h[3] = 0xa54ff53au;
    c->h[4] = 0x510e527fu; c->h[5] = 0x9b05688cu;
    c->h[6] = 0x1f83d9abu; c->h[7] = 0x5be0cd19u;
    c->total = 0;
    c->blen = 0;
}

static inline void wcpkg_sha256_update(struct wcpkg_sha256 *c, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    c->total += len;
    while (len > 0) {
        unsigned take = 64 - c->blen;
        if (take > len) take = (unsigned)len;
        for (unsigned i = 0; i < take; i++)
            c->block[c->blen + i] = p[i];
        c->blen += take;
        p += take;
        len -= take;
        if (c->blen == 64) {
            wcpkg_sha_block(c, c->block);
            c->blen = 0;
        }
    }
}

static inline void wcpkg_sha256_final(struct wcpkg_sha256 *c, uint8_t out[32])
{
    uint64_t bits = c->total * 8u;
    uint8_t pad = 0x80;
    wcpkg_sha256_update(c, &pad, 1);
    uint8_t zero = 0;
    while (c->blen != 56)
        wcpkg_sha256_update(c, &zero, 1);
    uint8_t lenb[8];
    for (int i = 0; i < 8; i++)
        lenb[i] = (uint8_t)(bits >> (56 - i * 8));
    wcpkg_sha256_update(c, lenb, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)c->h[i];
    }
}

static inline void wcpkg_sha256_hex(const void *data, size_t len, char out[WCPKG_SHA_HEX])
{
    static const char digits[] = "0123456789abcdef";
    struct wcpkg_sha256 c;
    uint8_t raw[32];
    wcpkg_sha256_init(&c);
    wcpkg_sha256_update(&c, data, len);
    wcpkg_sha256_final(&c, raw);
    for (int i = 0; i < 32; i++) {
        out[i * 2] = digits[raw[i] >> 4];
        out[i * 2 + 1] = digits[raw[i] & 15];
    }
    out[64] = '\0';
}

static inline int wcpkg_hex64_ok(const char *s)
{
    for (int i = 0; i < 64; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F')))
            return 0;
    }
    return s[64] == '\0';
}

static inline int wcpkg_hex_eq(const char *a, const char *b)
{
    for (int i = 0; i < 64; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'F') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'F') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return 1;
}

/* --- base64 decode ------------------------------------------------------ */
static inline int wcpkg_b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* Decode base64 text (whitespace ignored). Returns 0 and sets *outlen, or
 * -1 for a bad character, bad padding or an output larger than outcap. */
static inline int wcpkg_b64_decode(const char *in, size_t inlen, uint8_t *out,
                            size_t outcap, size_t *outlen)
{
    uint32_t acc = 0;
    int nbits = 0, pad = 0;
    size_t n = 0;
    for (size_t i = 0; i < inlen; i++) {
        char c = in[i];
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t')
            continue;
        if (c == '=') {
            pad++;
            if (pad > 2) return -1;
            continue;
        }
        if (pad) return -1;              /* data after padding */
        int v = wcpkg_b64_val(c);
        if (v < 0) return -1;
        acc = (acc << 6) | (uint32_t)v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            if (n >= outcap) return -1;
            out[n++] = (uint8_t)((acc >> nbits) & 0xFF);
        }
    }
    if (nbits >= 6) return -1;
    if (pad) {
        /* Padding must complete the last quantum: 2 pad => 2 chars, 1 pad => 3. */
        size_t data_chars = 0;
        for (size_t i = 0; i < inlen; i++) {
            char c = in[i];
            if (c == '\r' || c == '\n' || c == ' ' || c == '\t' || c == '=')
                continue;
            data_chars++;
        }
        if (pad == 1 && data_chars % 4 != 3) return -1;
        if (pad == 2 && data_chars % 4 != 2) return -1;
    }
    *outlen = n;
    return 0;
}

/* --- paths and small number parsing ------------------------------------ */
/* A package path is relative, uses '/' separators, has no empty or dot
 * component, and only safe printable filename characters. */
static inline int wcpkg_path_ok(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    size_t n = 0;
    int comp = 0;
    for (; path[n] != '\0'; n++) {
        char c = path[n];
        if (n + 1 >= WCPKG_PATH_MAX)
            return 0;
        if (c == '/') {
            if (comp == 0)
                return 0;                /* leading or doubled slash */
            comp = 0;
            continue;
        }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
        comp++;
    }
    if (comp == 0)
        return 0;                        /* trailing slash */
    /* Check dot components. */
    size_t s = 0;
    while (s < n) {
        size_t e = s;
        while (e < n && path[e] != '/') e++;
        size_t l = e - s;
        if ((l == 1 && path[s] == '.') ||
            (l == 2 && path[s] == '.' && path[s + 1] == '.'))
            return 0;
        s = e + 1;
    }
    return 1;
}

static inline int wcpkg_filename_ok(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return 0;
    size_t n = 0;
    for (; name[n] != '\0'; n++) {
        char c = name[n];
        if (n + 1 >= WCPKG_FILENAME_MAX)
            return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    if (name[0] == '.')
        return 0;
    return 1;
}

static inline int wcpkg_name_ok(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return 0;
    size_t n = 0;
    for (; name[n] != '\0'; n++) {
        char c = name[n];
        if (n + 1 >= WCPKG_NAME_MAX)
            return 0;
        int alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9');
        if (!(alnum || c == '-' || c == '_' || c == '.'))
            return 0;
    }
    if (name[0] == '-' || name[0] == '.')
        return 0;
    return 1;
}

static inline int wcpkg_ver_ok(const char *ver)
{
    if (ver == NULL || ver[0] == '\0')
        return 0;
    size_t n = 0;
    for (; ver[n] != '\0'; n++) {
        char c = ver[n];
        if (n + 1 >= WCPKG_VER_MAX)
            return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ||
              c == '+'))
            return 0;
    }
    return 1;
}

/* Installing a package over another version of the same name is a version
 * conflict: use pkg upgrade to replace it (0.1.804). */
static inline int wcpkg_version_conflict(int installed, const char *installed_ver,
                                         const char *new_ver)
{
    if (!installed)
        return 0;
    return !wcpkg_streq(installed_ver, new_ver);
}

static inline int wcpkg_parse_dec(const char *s, size_t n, unsigned long *out)
{
    if (n == 0 || n > 12) return -1;
    unsigned long v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (unsigned long)(s[i] - '0');
    }
    *out = v;
    return 0;
}

static inline int wcpkg_parse_octal(const char *s, size_t n, unsigned *out)
{
    if (n == 0 || n > 4) return -1;
    unsigned v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '7') return -1;
        v = v * 8 + (unsigned)(s[i] - '0');
    }
    *out = v;
    return 0;
}

/* --- index -------------------------------------------------------------- */
struct wcpkg_index_entry {
    char name[WCPKG_NAME_MAX];
    char version[WCPKG_VER_MAX];
    char filename[WCPKG_FILENAME_MAX];
    char sha256[WCPKG_SHA_HEX];
    char description[WCPKG_DESC_MAX];
    unsigned long size;
};

struct wcpkg_index {
    int count;
    char repo[WCPKG_NAME_MAX];
    struct wcpkg_index_entry pkg[WCPKG_INDEX_MAX];
};

static inline void wcpkg_set_why(char *why, size_t cap, const char *msg)
{
    if (why == NULL || cap == 0) return;
    size_t i = 0;
    for (; msg[i] && i + 1 < cap; i++) why[i] = msg[i];
    why[i] = '\0';
}

/* One line span from a buffer, stripped of trailing CR. Returns 1 for a line,
 * 0 at end, -1 when a line is longer than maxline. */
static inline int wcpkg_next_line(const char *buf, size_t len, size_t *pos,
                           const char **line, size_t *ll, size_t maxline)
{
    if (*pos >= len) return 0;
    size_t s = *pos, e = s;
    while (e < len && buf[e] != '\n') e++;
    size_t l = e - s;
    if (l > 0 && buf[s + l - 1] == '\r') l--;
    if (l > maxline) return -1;
    *line = buf + s;
    *ll = l;
    *pos = (e < len) ? e + 1 : len;
    return 1;
}

/* Split whitespace-separated tokens; returns token count or -1 if more than
 * max tokens. Each token is a span into line. */
static inline int wcpkg_tokens(const char *line, size_t ll,
                        const char *tok[], size_t tlen[], int max)
{
    int n = 0;
    size_t i = 0;
    while (i < ll) {
        while (i < ll && (line[i] == ' ' || line[i] == '\t')) i++;
        if (i >= ll) break;
        size_t s = i;
        while (i < ll && line[i] != ' ' && line[i] != '\t') i++;
        if (n >= max) return -1;
        tok[n] = line + s;
        tlen[n] = i - s;
        n++;
    }
    return n;
}

static inline int wcpkg_index_parse(const char *buf, size_t len,
                             struct wcpkg_index *out, char *why, size_t whycap)
{
    size_t pos = 0, ll;
    const char *line;
    int first = 1, lineno = 0;
    out->count = 0;
    out->repo[0] = '\0';
    while (1) {
        int r = wcpkg_next_line(buf, len, &pos, &line, &ll, 240);
        if (r < 0) { wcpkg_set_why(why, whycap, "index line too long"); return -1; }
        if (r == 0) break;
        lineno++;
        if (first) {
            if (!wcpkg_eq_span(line, ll, "wcpkg-index-v1")) {
                wcpkg_set_why(why, whycap, "not a wcpkg-index-v1 file");
                return -1;
            }
            first = 0;
            continue;
        }
        while (ll > 0 && (line[ll - 1] == ' ' || line[ll - 1] == '\t')) ll--;
        if (ll == 0) continue;
        if (line[0] == '#') continue;
        if (wcpkg_starts(line, "repo:")) {
            size_t p = 5;
            while (p < ll && (line[p] == ' ' || line[p] == '\t')) p++;
            if (wcpkg_copy(out->repo, sizeof out->repo, line + p, ll - p) != 0) {
                wcpkg_set_why(why, whycap, "index repo name too long");
                return -1;
            }
            continue;
        }
        const char *tok[5];
        size_t tlen[5];
        size_t ti = 0;
        while (ti < ll && (line[ti] == ' ' || line[ti] == '\t')) ti++;
        const char *desc = NULL;
        size_t dlen = 0;
        for (int tk = 0; tk < 5; tk++) {
            if (ti >= ll) {
                wcpkg_set_why(why, whycap, "malformed index package line");
                return -1;
            }
            size_t s = ti;
            while (ti < ll && line[ti] != ' ' && line[ti] != '\t') ti++;
            tok[tk] = line + s;
            tlen[tk] = ti - s;
            while (ti < ll && (line[ti] == ' ' || line[ti] == '\t')) ti++;
        }
        if (ti < ll) {
            desc = line + ti;
            dlen = ll - ti;
            while (dlen > 0 && (desc[dlen - 1] == ' ' || desc[dlen - 1] == '\t'))
                dlen--;
        }
        if (out->count >= WCPKG_INDEX_MAX) {
            wcpkg_set_why(why, whycap, "too many packages in index");
            return -1;
        }
        struct wcpkg_index_entry *e = &out->pkg[out->count];
        if (wcpkg_copy(e->name, sizeof e->name, tok[0], tlen[0]) != 0 ||
            !wcpkg_name_ok(e->name)) {
            wcpkg_set_why(why, whycap, "bad package name in index");
            return -1;
        }
        if (wcpkg_copy(e->version, sizeof e->version, tok[1], tlen[1]) != 0 ||
            !wcpkg_ver_ok(e->version)) {
            wcpkg_set_why(why, whycap, "bad package version in index");
            return -1;
        }
        if (wcpkg_parse_dec(tok[2], tlen[2], &e->size) != 0 ||
            e->size == 0 || e->size > WCPKG_FILE_MAX) {
            wcpkg_set_why(why, whycap, "bad package size in index");
            return -1;
        }
        if (wcpkg_copy(e->sha256, sizeof e->sha256, tok[3], tlen[3]) != 0 ||
            !wcpkg_hex64_ok(e->sha256)) {
            wcpkg_set_why(why, whycap, "bad package sha256 in index");
            return -1;
        }
        if (wcpkg_copy(e->filename, sizeof e->filename, tok[4], tlen[4]) != 0 ||
            !wcpkg_filename_ok(e->filename)) {
            wcpkg_set_why(why, whycap, "bad package filename in index");
            return -1;
        }
        e->description[0] = '\0';
        if (desc != NULL && dlen > 0) {
            if (wcpkg_copy(e->description, sizeof e->description, desc, dlen) != 0) {
                wcpkg_set_why(why, whycap, "description too long in index");
                return -1;
            }
        }
        for (int k = 0; k < out->count; k++) {
            if (wcpkg_streq(out->pkg[k].name, e->name)) {
                wcpkg_set_why(why, whycap, "duplicate package name in index");
                return -1;
            }
        }
        out->count++;
    }
    if (first) {
        wcpkg_set_why(why, whycap, "empty index");
        return -1;
    }
    (void)lineno;
    return 0;
}

/* --- package ------------------------------------------------------------ */
struct wcpkg_entry {
    char path[WCPKG_PATH_MAX];
    unsigned mode;
    unsigned long size;
    char sha256[WCPKG_SHA_HEX];
    size_t data_off;
    size_t data_len;
};

struct wcpkg_pkg {
    char name[WCPKG_NAME_MAX];
    char version[WCPKG_VER_MAX];
    char description[WCPKG_DESC_MAX];
    char license[WCPKG_NAME_MAX];
    char maintainer[WCPKG_NAME_MAX];
    int nfiles;
    struct wcpkg_entry files[WCPKG_FILES_MAX];
    int ndeps;
    char deps[WCPKG_DEPS_MAX][WCPKG_NAME_MAX];
};

static inline int wcpkg_header_field(const char *line, size_t ll, const char *key,
                              const char **val, size_t *vlen)
{
    size_t k = wcpkg_strlen(key);
    if (ll <= k || line[k] != ':') return 0;
    for (size_t i = 0; i < k; i++)
        if (line[i] != key[i]) return 0;
    size_t p = k + 1;
    while (p < ll && (line[p] == ' ' || line[p] == '\t')) p++;
    *val = line + p;
    *vlen = ll - p;
    return 1;
}

/* Parse package structure. Does not decode payloads; installation verifies
 * each payload's size and SHA-256 before writing any file. */
static inline int wcpkg_pkg_parse(const char *buf, size_t len, struct wcpkg_pkg *out,
                           char *why, size_t whycap)
{
    size_t pos = 0, ll;
    const char *line, *val;
    size_t vlen;
    int first = 1, seen_name = 0, seen_ver = 0, done = 0;

    out->name[0] = out->version[0] = out->description[0] = '\0';
    out->license[0] = out->maintainer[0] = '\0';
    out->nfiles = 0;
    out->ndeps = 0;

    while (1) {
        int r = wcpkg_next_line(buf, len, &pos, &line, &ll, 2048);
        if (r < 0) { wcpkg_set_why(why, whycap, "package line too long"); return -1; }
        if (r == 0) break;
        if (first) {
            if (!wcpkg_eq_span(line, ll, "wcpkg-v1")) {
                wcpkg_set_why(why, whycap, "not a wcpkg-v1 package");
                return -1;
            }
            first = 0;
            continue;
        }
        while (ll > 0 && (line[ll - 1] == ' ' || line[ll - 1] == '\t')) ll--;
        if (ll == 0) {
            if (done) continue;
            continue;
        }
        if (done) {
            wcpkg_set_why(why, whycap, "data after endpkg");
            return -1;
        }
        if (wcpkg_eq_span(line, ll, "endpkg")) {
            done = 1;
            continue;
        }
        if (wcpkg_header_field(line, ll, "name", &val, &vlen)) {
            if (wcpkg_copy(out->name, sizeof out->name, val, vlen) != 0 ||
                !wcpkg_name_ok(out->name)) {
                wcpkg_set_why(why, whycap, "bad package name");
                return -1;
            }
            seen_name = 1;
        } else if (wcpkg_header_field(line, ll, "version", &val, &vlen)) {
            if (wcpkg_copy(out->version, sizeof out->version, val, vlen) != 0 ||
                !wcpkg_ver_ok(out->version)) {
                wcpkg_set_why(why, whycap, "bad package version");
                return -1;
            }
            seen_ver = 1;
        } else if (wcpkg_header_field(line, ll, "description", &val, &vlen)) {
            if (wcpkg_copy(out->description, sizeof out->description, val, vlen) != 0) {
                wcpkg_set_why(why, whycap, "description too long");
                return -1;
            }
        } else if (wcpkg_header_field(line, ll, "license", &val, &vlen)) {
            if (wcpkg_copy(out->license, sizeof out->license, val, vlen) != 0) {
                wcpkg_set_why(why, whycap, "license too long");
                return -1;
            }
        } else if (wcpkg_header_field(line, ll, "maintainer", &val, &vlen)) {
            if (wcpkg_copy(out->maintainer, sizeof out->maintainer, val, vlen) != 0) {
                wcpkg_set_why(why, whycap, "maintainer too long");
                return -1;
            }
        } else if (wcpkg_header_field(line, ll, "depends", &val, &vlen)) {
            const char *dtok[WCPKG_DEPS_MAX];
            size_t dtlen[WCPKG_DEPS_MAX];
            int nt = wcpkg_tokens(val, vlen, dtok, dtlen, WCPKG_DEPS_MAX);
            if (nt <= 0) {
                wcpkg_set_why(why, whycap, "empty depends header");
                return -1;
            }
            for (int di = 0; di < nt; di++) {
                char dn[WCPKG_NAME_MAX];
                size_t dl = dtlen[di];
                if (dl > 0 && dtok[di][dl - 1] == ',')
                    dl--;
                if (wcpkg_copy(dn, sizeof dn, dtok[di], dl) != 0 ||
                    !wcpkg_name_ok(dn)) {
                    wcpkg_set_why(why, whycap, "bad dependency name");
                    return -1;
                }
                int dup = 0;
                for (int k = 0; k < out->ndeps; k++)
                    if (wcpkg_streq(out->deps[k], dn)) dup = 1;
                if (!dup) {
                    if (out->ndeps >= WCPKG_DEPS_MAX) {
                        wcpkg_set_why(why, whycap, "too many dependencies");
                        return -1;
                    }
                    wcpkg_copy(out->deps[out->ndeps], WCPKG_NAME_MAX, dn, wcpkg_strlen(dn));
                    out->ndeps++;
                }
            }
        } else if (wcpkg_header_field(line, ll, "file", &val, &vlen)) {
            if (out->nfiles >= WCPKG_FILES_MAX) {
                wcpkg_set_why(why, whycap, "too many files in package");
                return -1;
            }
            const char *tok[4];
            size_t tlen[4];
            int ntok = wcpkg_tokens(val, vlen, tok, tlen, 4);
            if (ntok != 4) {
                wcpkg_set_why(why, whycap, "malformed file header");
                return -1;
            }
            struct wcpkg_entry *e = &out->files[out->nfiles];
            if (wcpkg_copy(e->path, sizeof e->path, tok[0], tlen[0]) != 0 ||
                !wcpkg_path_ok(e->path)) {
                wcpkg_set_why(why, whycap, "unsafe or bad file path in package");
                return -1;
            }
            for (int k = 0; k < out->nfiles; k++) {
                if (wcpkg_streq(out->files[k].path, e->path)) {
                    wcpkg_set_why(why, whycap, "duplicate file path in package");
                    return -1;
                }
            }
            if (wcpkg_parse_octal(tok[1], tlen[1], &e->mode) != 0) {
                wcpkg_set_why(why, whycap, "bad file mode");
                return -1;
            }
            if (wcpkg_parse_dec(tok[2], tlen[2], &e->size) != 0 ||
                e->size > WCPKG_FILE_MAX) {
                wcpkg_set_why(why, whycap, "bad file size");
                return -1;
            }
            if (wcpkg_copy(e->sha256, sizeof e->sha256, tok[3], tlen[3]) != 0 ||
                !wcpkg_hex64_ok(e->sha256)) {
                wcpkg_set_why(why, whycap, "bad file sha256");
                return -1;
            }
            /* Payload lines follow until a line equal to endfile. */
            size_t data_start = pos;
            int found_end = 0;
            while (1) {
                size_t save = pos;
                r = wcpkg_next_line(buf, len, &pos, &line, &ll, 2048);
                if (r < 0) {
                    wcpkg_set_why(why, whycap, "payload line too long");
                    return -1;
                }
                if (r == 0) break;
                if (wcpkg_eq_span(line, ll, "endfile")) {
                    found_end = 1;
                    e->data_off = data_start;
                    e->data_len = save - data_start;
                    break;
                }
            }
            if (!found_end) {
                wcpkg_set_why(why, whycap, "missing endfile");
                return -1;
            }
            out->nfiles++;
        } else {
            wcpkg_set_why(why, whycap, "unknown package header line");
            return -1;
        }
    }
    if (first) {
        wcpkg_set_why(why, whycap, "empty package");
        return -1;
    }
    if (!done) {
        wcpkg_set_why(why, whycap, "missing endpkg");
        return -1;
    }
    if (!seen_name || !seen_ver) {
        wcpkg_set_why(why, whycap, "package missing name or version");
        return -1;
    }
    if (out->nfiles == 0) {
        wcpkg_set_why(why, whycap, "package has no files");
        return -1;
    }
    return 0;
}

/* Decode and verify one entry into scratch. Returns 0 or -1 with why. */
static inline int wcpkg_entry_decode(const char *buf, const struct wcpkg_entry *e,
                              uint8_t *scratch, size_t scratchcap,
                              size_t *outlen, char *why, size_t whycap)
{
    size_t n = 0;
    if (wcpkg_b64_decode(buf + e->data_off, e->data_len, scratch,
                         scratchcap, &n) != 0) {
        wcpkg_set_why(why, whycap, "invalid base64 payload");
        return -1;
    }
    if (n != (size_t)e->size) {
        wcpkg_set_why(why, whycap, "payload size mismatch");
        return -1;
    }
    char got[WCPKG_SHA_HEX];
    wcpkg_sha256_hex(scratch, n, got);
    if (!wcpkg_hex_eq(got, e->sha256)) {
        wcpkg_set_why(why, whycap, "file checksum mismatch");
        return -1;
    }
    *outlen = n;
    return 0;
}

/* --- install target callbacks ------------------------------------------ */
struct wcpkg_target {
    void *ctx;
    /* Write a file at relative path (no leading slash) with mode bits. */
    int (*write_file)(void *ctx, const char *path, const uint8_t *data,
                      size_t len, unsigned mode);
    /* Remove a file at relative path; a missing file is not an error. */
    int (*remove_file)(void *ctx, const char *path);
};

/* Verify every payload first, then write every file. On a write failure the
 * files already written by this call are removed again. */
static inline int wcpkg_pkg_install_buf(const struct wcpkg_pkg *pkg, const char *buf,
                                 size_t len, uint8_t *scratch,
                                 size_t scratchcap, struct wcpkg_target *t,
                                 char *why, size_t whycap)
{
    (void)len;
    for (int i = 0; i < pkg->nfiles; i++) {
        size_t n;
        if (wcpkg_entry_decode(buf, &pkg->files[i], scratch, scratchcap,
                               &n, why, whycap) != 0)
            return -1;
    }
    int written = 0;
    for (int i = 0; i < pkg->nfiles; i++) {
        size_t n;
        if (wcpkg_entry_decode(buf, &pkg->files[i], scratch, scratchcap,
                               &n, why, whycap) != 0) {
            wcpkg_set_why(why, whycap, "package changed during install");
            for (int k = written - 1; k >= 0; k--)
                if (t->remove_file) t->remove_file(t->ctx, pkg->files[k].path);
            return -1;
        }
        if (t->write_file == NULL ||
            t->write_file(t->ctx, pkg->files[i].path, scratch, n,
                          pkg->files[i].mode) != 0) {
            char msg[96];
            size_t o = 0;
            const char *pre = "cannot write ";
            for (size_t k = 0; pre[k] && o + 1 < sizeof msg; k++) msg[o++] = pre[k];
            for (size_t k = 0; pkg->files[i].path[k] && o + 1 < sizeof msg; k++)
                msg[o++] = pkg->files[i].path[k];
            msg[o] = '\0';
            wcpkg_set_why(why, whycap, msg);
            for (int k = written - 1; k >= 0; k--)
                if (t->remove_file) t->remove_file(t->ctx, pkg->files[k].path);
            return -1;
        }
        written++;
    }
    return 0;
}

static inline int wcpkg_pkg_uninstall(const struct wcpkg_pkg *pkg, struct wcpkg_target *t,
                               char *why, size_t whycap)
{
    if (t->remove_file == NULL) {
        wcpkg_set_why(why, whycap, "no remove callback");
        return -1;
    }
    int bad = 0;
    for (int i = pkg->nfiles - 1; i >= 0; i--) {
        if (t->remove_file(t->ctx, pkg->files[i].path) != 0)
            bad = 1;
    }
    if (bad) {
        wcpkg_set_why(why, whycap, "could not remove a package file");
        return -1;
    }
    return 0;
}

/* --- URLs --------------------------------------------------------------- */
static inline int wcpkg_is_remote(const char *url)
{
    return wcpkg_starts(url, "http://") || wcpkg_starts(url, "https://");
}

static inline int wcpkg_is_https(const char *url)
{
    return wcpkg_starts(url, "https://");
}

/* Resolve a package filename against an index URL or local path. */
static inline int wcpkg_resolve_url(const char *base, const char *file,
                             char *out, size_t cap)
{
    if (file == NULL || file[0] == '\0') return -1;
    if (wcpkg_is_remote(file)) {
        if (wcpkg_copy(out, cap, file, wcpkg_strlen(file)) != 0) return -1;
        return 0;
    }
    size_t n = wcpkg_strlen(base);
    size_t dir = 0;
    for (size_t i = 0; i < n; i++)
        if (base[i] == '/') dir = i + 1;
    if (n > 0 && base[n - 1] == '/') dir = n;
    size_t fl = wcpkg_strlen(file);
    if (dir + fl + 1 > cap) return -1;
    for (size_t i = 0; i < dir; i++) out[i] = base[i];
    for (size_t i = 0; i < fl; i++) out[dir + i] = file[i];
    out[dir + fl] = '\0';
    return 0;
}

#endif /* WINDCLONE_WCPKG_CORE_H */
