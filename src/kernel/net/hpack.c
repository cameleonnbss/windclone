/* HPACK (RFC 7541): static table, dynamic table, Huffman code.
 * The table constants are from RFC 7541 Appendix A/B; see docs/CREDITS.md. */
#include "hpack.h"
#include "hpack_rfc7541.h"
#include <stddef.h>

static int slen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int scmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void copy_str(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0) return;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

void hpack_ctx_init(struct hpack_ctx *c)
{
    int i;
    for (i = 0; i < HPACK_DYN_MAX; i++) c->dyn[i].used = 0;
    c->count = 0;
    c->size = 0;
    c->max_size = 4096;
}

static void hpack_evict(struct hpack_ctx *c)
{
    while (c->size > c->max_size && c->count > 0) {
        int i;
        struct hpack_entry *last = &c->dyn[c->count - 1];
        c->size -= last->size;
        last->used = 0;
        c->count--;
        for (i = 0; i < c->count; i++)
            c->dyn[i] = c->dyn[i];
    }
}

void hpack_ctx_set_max(struct hpack_ctx *c, uint32_t max_size)
{
    c->max_size = max_size;
    hpack_evict(c);
}

static void hpack_add(struct hpack_ctx *c, const char *name, const char *value)
{
    struct hpack_entry e;
    uint32_t sz;
    int i;
    e.used = 1;
    copy_str(e.name, HPACK_NAME_MAX, name);
    copy_str(e.value, HPACK_VALUE_MAX, value);
    sz = (uint32_t)(slen(e.name) + slen(e.value) + 32);
    e.size = sz;
    if (sz > c->max_size) {
        for (i = 0; i < HPACK_DYN_MAX; i++) c->dyn[i].used = 0;
        c->count = 0;
        c->size = 0;
        return;
    }
    while (c->size + sz > c->max_size && c->count > 0) {
        c->size -= c->dyn[c->count - 1].size;
        c->dyn[c->count - 1].used = 0;
        c->count--;
    }
    if (c->count >= HPACK_DYN_MAX) {
        c->size -= c->dyn[c->count - 1].size;
        c->count--;
    }
    for (i = c->count; i > 0; i--)
        c->dyn[i] = c->dyn[i - 1];
    c->dyn[0] = e;
    c->count++;
    c->size += sz;
}

static int hpack_get(struct hpack_ctx *c, uint32_t idx, char *name,
                     char *value, int vcap)
{
    if (idx == 0) return -1;
    if (idx <= HPACK_STATIC_N) {
        copy_str(name, HPACK_VALUE_MAX, hpack_static[idx - 1].name);
        copy_str(value, vcap, hpack_static[idx - 1].value);
        return 0;
    }
    idx -= HPACK_STATIC_N + 1;
    if ((int)idx >= c->count) return -1;
    copy_str(name, HPACK_VALUE_MAX, c->dyn[idx].name);
    copy_str(value, vcap, c->dyn[idx].value);
    return 0;
}

static int read_int(const uint8_t *in, int len, int *pos, int bits,
                    uint32_t *out)
{
    uint32_t v;
    if (*pos >= len) return -1;
    v = in[*pos] & ((1u << bits) - 1u);
    (*pos)++;
    if (v < ((1u << bits) - 1u)) { *out = v; return 0; }
    uint32_t m = 0;
    while (*pos < len) {
        uint8_t b = in[(*pos)++];
        v += (uint32_t)(b & 0x7f) << m;
        if (m > 21) return -1;
        if (!(b & 0x80)) { *out = v; return 0; }
        m += 7;
    }
    return -1;
}

int hpack_huff_decode(const uint8_t *in, int len, char *out, int cap)
{
    uint32_t cur = 0;
    int nbits = 0, n = 0;
    int i, b;
    for (i = 0; i < len; i++) {
        for (b = 7; b >= 0; b--) {
            int bit = (in[i] >> b) & 1;
            cur = (cur << 1) | (uint32_t)bit;
            nbits++;
            if (nbits > 30) return -1;
            int sym = -1;
            for (int s = 0; s < 257; s++) {
                if (hpack_huff_len[s] == nbits && hpack_huff_code[s] == cur) {
                    sym = s;
                    break;
                }
            }
            if (sym >= 0) {
                if (sym == 256) return -1;
                /* Long header values are truncated to the buffer; the rest
                 * of the Huffman stream is still consumed so the block stays
                 * in sync instead of rejecting the whole page. */
                if (n < cap - 1) out[n++] = (char)sym;
                cur = 0;
                nbits = 0;
            }
        }
    }
    if (nbits > 7) return -1;
    if (nbits > 0 && cur != ((1u << nbits) - 1u)) return -1;
    out[n] = '\0';
    return n;
}

static int read_str(const uint8_t *in, int len, int *pos, char *out, int cap)
{
    uint32_t n;
    int huff;
    if (*pos >= len) return -1;
    huff = (in[*pos] & 0x80) != 0;
    if (read_int(in, len, pos, 7, &n) != 0) return -1;
    if ((int)n > len - *pos) return -1;
    if (huff) {
        int r = hpack_huff_decode(in + *pos, (int)n, out, cap);
        if (r < 0) return -1;
        *pos += (int)n;
        return r;
    }
    if (cap <= 0) return -1;
    {
        int w = (int)n < cap - 1 ? (int)n : cap - 1;
        for (int i = 0; i < w; i++) out[i] = (char)in[*pos + i];
        out[w] = '\0';
    }
    *pos += (int)n;
    return (int)n;
}

int hpack_decode_block(struct hpack_ctx *c, const uint8_t *in, int len,
                       hpack_cb cb, void *ctx)
{
    int pos = 0, count = 0;
    char name[HPACK_VALUE_MAX], value[HPACK_VALUE_MAX];
    while (pos < len) {
        uint8_t b = in[pos];
        uint32_t idx = 0;
        if (b & 0x80) {
            if (read_int(in, len, &pos, 7, &idx) != 0) return -1;
            if (hpack_get(c, idx, name, value, sizeof value) != 0) return -1;
            if (cb) cb(ctx, name, value);
            count++;
        } else if ((b & 0xe0) == 0x20) {
            uint32_t maxs;
            if (read_int(in, len, &pos, 5, &maxs) != 0) return -1;
            hpack_ctx_set_max(c, maxs);
        } else {
            int incremental = (b & 0x40) != 0;
            int bits = incremental ? 6 : 4;
            if (read_int(in, len, &pos, bits, &idx) != 0) return -1;
            if (idx == 0) {
                if (read_str(in, len, &pos, name, sizeof name) < 0) return -1;
            } else if (hpack_get(c, idx, name, value, sizeof value) != 0) {
                return -1;
            }
            if (read_str(in, len, &pos, value, sizeof value) < 0) return -1;
            if (cb) cb(ctx, name, value);
            count++;
            if (incremental) hpack_add(c, name, value);
        }
    }
    return count;
}

static int put_int(uint8_t *out, int cap, int *pos, int bits, uint32_t mask,
                   uint32_t val)
{
    uint32_t lim = (1u << bits) - 1u;
    if (*pos >= cap) return -1;
    if (val < lim) {
        out[(*pos)++] = (uint8_t)(mask | val);
        return 0;
    }
    out[(*pos)++] = (uint8_t)(mask | lim);
    val -= lim;
    while (val >= 128) {
        if (*pos >= cap) return -1;
        out[(*pos)++] = (uint8_t)((val & 0x7f) | 0x80);
        val >>= 7;
    }
    if (*pos >= cap) return -1;
    out[(*pos)++] = (uint8_t)val;
    return 0;
}

static int huff_encoded_len(const char *s)
{
    int bits = 0;
    for (int i = 0; s[i]; i++) {
        unsigned char ch = (unsigned char)s[i];
        bits += hpack_huff_len[ch];
    }
    return (bits + 7) / 8;
}

static int put_str(uint8_t *out, int cap, int *pos, const char *s)
{
    int n = slen(s);
    int hl = huff_encoded_len(s);
    if (hl < n) {
        if (put_int(out, cap, pos, 7, 0x80, (uint32_t)hl) != 0) return -1;
        uint32_t acc = 0;
        int nb = 0;
        for (int i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)s[i];
            acc = (acc << hpack_huff_len[ch]) | hpack_huff_code[ch];
            nb += hpack_huff_len[ch];
            while (nb >= 8) {
                if (*pos >= cap) return -1;
                out[(*pos)++] = (uint8_t)(acc >> (nb - 8));
                nb -= 8;
                if (nb == 0) acc = 0;
                else acc &= (1u << nb) - 1u;
            }
        }
        if (nb > 0) {
            if (*pos >= cap) return -1;
            out[(*pos)++] = (uint8_t)((acc << (8 - nb)) | ((1u << (8 - nb)) - 1u));
        }
        return 0;
    }
    if (put_int(out, cap, pos, 7, 0x00, (uint32_t)n) != 0) return -1;
    if (*pos + n > cap) return -1;
    for (int i = 0; i < n; i++) out[(*pos)++] = (uint8_t)s[i];
    return 0;
}

int hpack_encode_field(struct hpack_ctx *c, uint8_t *out, int cap,
                       const char *name, const char *value)
{
    int pos = 0;
    int exact = 0, name_idx = 0;
    for (int i = 0; i < HPACK_STATIC_N; i++) {
        if (scmp(hpack_static[i].name, name) == 0) {
            if (!name_idx) name_idx = i + 1;
            if (scmp(hpack_static[i].value, value) == 0) {
                exact = i + 1;
                break;
            }
        }
    }
    if (!exact) {
        for (int i = 0; i < c->count; i++) {
            if (scmp(c->dyn[i].name, name) == 0) {
                if (!name_idx) name_idx = HPACK_STATIC_N + 1 + i;
                if (scmp(c->dyn[i].value, value) == 0) {
                    exact = HPACK_STATIC_N + 1 + i;
                    break;
                }
            }
        }
    }
    if (exact) {
        if (pos >= cap) return -1;
        if (put_int(out, cap, &pos, 7, 0x80, (uint32_t)exact) != 0) return -1;
        return pos;
    }
    if (put_int(out, cap, &pos, 6, 0x40, (uint32_t)name_idx) != 0) return -1;
    if (name_idx == 0) {
        if (put_str(out, cap, &pos, name) != 0) return -1;
    }
    if (put_str(out, cap, &pos, value) != 0) return -1;
    hpack_add(c, name, value);
    return pos;
}
