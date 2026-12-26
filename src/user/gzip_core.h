/* WindClone — gzip/DEFLATE engine shared by /bin/gzip, /bin/gunzip and the
 * host test tests/cxx/gzip_test.c.
 *
 * Compression is a real LZ77 matcher (32 KiB window, hash chains) emitting a
 * fixed-Huffman DEFLATE block inside a gzip member (CRC32 + ISIZE trailer).
 * Decompression is a complete DEFLATE inflater: stored blocks, fixed Huffman
 * blocks and dynamic Huffman blocks (code-length tree, repeats 16/17/18),
 * gzip header flags FEXTRA/FNAME/FCOMMENT/FHCRC and CRC32/ISIZE checks.
 *
 * Pure C, no libc and no syscalls (freestanding userland is built with
 * -mno-sse and no libc).  All memory is caller-provided; the compressor uses
 * two static 32 KiB tables.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_GZIP_CORE_H
#define WINDCLONE_GZIP_CORE_H

#define GZ_OK          0
#define GZ_ERR_FORMAT  (-1)
#define GZ_ERR_TRUNC   (-2)
#define GZ_ERR_CRC     (-3)
#define GZ_ERR_OUTPUT  (-4)
#define GZ_ERR_INPUT   (-5)

/* ---- CRC32 (IEEE 802.3, reflected polynomial 0xEDB88320) ---- */
static inline unsigned long gz_crc32(const unsigned char *p, unsigned long n)
{
    unsigned long crc = 0xFFFFFFFFUL;
    for (unsigned long i = 0; i < n; i++) {
        crc ^= (unsigned long)p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1UL)
                crc = (crc >> 1) ^ 0xEDB88320UL;
            else
                crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

/* ---- bit reader (DEFLATE bits are packed LSB-first) ---- */
struct gz_br {
    const unsigned char *in;
    unsigned long len;
    unsigned long pos;
    unsigned int bitbuf;
    int bitcnt;
};

static inline int gz_br_bits(struct gz_br *b, int need, unsigned int *out)
{
    while (b->bitcnt < need) {
        if (b->pos >= b->len)
            return GZ_ERR_TRUNC;
        b->bitbuf |= (unsigned int)b->in[b->pos++] << b->bitcnt;
        b->bitcnt += 8;
    }
    *out = b->bitbuf & ((1u << need) - 1u);
    b->bitbuf >>= need;
    b->bitcnt -= need;
    return GZ_OK;
}

/* Discard the remaining bits of the current byte (after a final block or
 * before a stored block).  Leftover bits can only come from the last byte
 * loaded, so pos already points at the next whole byte. */
static inline void gz_br_align(struct gz_br *b)
{
    b->bitbuf = 0;
    b->bitcnt = 0;
}

/* ---- canonical Huffman decoder (puff-style) ---- */
struct gz_huff {
    short count[16];
    short symbol[288];
};

static inline int gz_huff_build(struct gz_huff *h, const unsigned char *lengths,
                                int n)
{
    int offs[16];

    if (n > 288)
        return GZ_ERR_FORMAT;
    for (int len = 0; len <= 15; len++)
        h->count[len] = 0;
    for (int i = 0; i < n; i++) {
        if (lengths[i] > 15)
            return GZ_ERR_FORMAT;
        h->count[lengths[i]]++;
    }
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return GZ_ERR_FORMAT;      /* oversubscribed code */
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = offs[len] + h->count[len];
    for (int i = 0; i < n; i++) {
        if (lengths[i] != 0)
            h->symbol[offs[lengths[i]]++] = (short)i;
    }
    return GZ_OK;
}

static inline int gz_huff_decode(struct gz_br *br, const struct gz_huff *h,
                                 int *sym)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        unsigned int bit = 0;
        int r = gz_br_bits(br, 1, &bit);
        if (r != GZ_OK)
            return r;
        code |= (int)bit;
        int count = h->count[len];
        if (code - count < first) {
            *sym = h->symbol[index + (code - first)];
            return GZ_OK;
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return GZ_ERR_FORMAT;
}

/* ---- length / distance tables (RFC 1951) ---- */
static const unsigned short gz_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char gz_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short gz_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193,
    12289, 16385, 24577
};
static const unsigned char gz_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static inline int gz_inflate_codes(struct gz_br *br,
                                   const struct gz_huff *lit,
                                   const struct gz_huff *dist,
                                   unsigned char *out, unsigned long cap,
                                   unsigned long *outlen)
{
    for (;;) {
        int sym = 0;
        int r = gz_huff_decode(br, lit, &sym);
        if (r != GZ_OK)
            return r;
        if (sym < 256) {
            if (*outlen >= cap)
                return GZ_ERR_OUTPUT;
            out[(*outlen)++] = (unsigned char)sym;
            continue;
        }
        if (sym == 256)
            return GZ_OK;
        if (sym < 257 || sym > 285)
            return GZ_ERR_FORMAT;
        int li = sym - 257;
        unsigned int extra = 0;
        int eb = gz_len_extra[li];
        if (eb > 0) {
            r = gz_br_bits(br, eb, &extra);
            if (r != GZ_OK)
                return r;
        }
        unsigned long mlen = (unsigned long)gz_len_base[li] + extra;
        int dsym = 0;
        r = gz_huff_decode(br, dist, &dsym);
        if (r != GZ_OK)
            return r;
        if (dsym < 0 || dsym > 29)
            return GZ_ERR_FORMAT;
        unsigned int dextra = 0;
        eb = gz_dist_extra[dsym];
        if (eb > 0) {
            r = gz_br_bits(br, eb, &dextra);
            if (r != GZ_OK)
                return r;
        }
        unsigned long mdist = (unsigned long)gz_dist_base[dsym] + dextra;
        if (mdist == 0 || mdist > *outlen)
            return GZ_ERR_FORMAT;
        if (*outlen + mlen > cap)
            return GZ_ERR_OUTPUT;
        for (unsigned long k = 0; k < mlen; k++) {
            out[*outlen] = out[*outlen - mdist];
            (*outlen)++;
        }
    }
}

static inline void gz_fixed_lengths(unsigned char *lit, unsigned char *dist)
{
    for (int i = 0; i < 144; i++) lit[i] = 8;
    for (int i = 144; i < 256; i++) lit[i] = 9;
    for (int i = 256; i < 280; i++) lit[i] = 7;
    for (int i = 280; i < 288; i++) lit[i] = 8;
    for (int i = 0; i < 32; i++) dist[i] = 5;
}

static inline int gz_read_dynamic(struct gz_br *br, struct gz_huff *lit,
                                  struct gz_huff *dist)
{
    static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    unsigned int v = 0;
    unsigned char lengths[320];
    unsigned char clen[19];
    struct gz_huff ch;
    int r;

    r = gz_br_bits(br, 5, &v);
    if (r != GZ_OK) return r;
    int hlit = (int)v + 257;
    r = gz_br_bits(br, 5, &v);
    if (r != GZ_OK) return r;
    int hdist = (int)v + 1;
    r = gz_br_bits(br, 4, &v);
    if (r != GZ_OK) return r;
    int hclen = (int)v + 4;
    if (hlit > 286 || hdist > 30)
        return GZ_ERR_FORMAT;

    for (int i = 0; i < 19; i++)
        clen[i] = 0;
    for (int i = 0; i < hclen; i++) {
        r = gz_br_bits(br, 3, &v);
        if (r != GZ_OK) return r;
        clen[order[i]] = (unsigned char)v;
    }
    r = gz_huff_build(&ch, clen, 19);
    if (r != GZ_OK)
        return r;

    int total = hlit + hdist;
    int idx = 0;
    while (idx < total) {
        int sym = 0;
        r = gz_huff_decode(br, &ch, &sym);
        if (r != GZ_OK) return r;
        if (sym < 16) {
            lengths[idx++] = (unsigned char)sym;
        } else if (sym == 16) {
            if (idx == 0)
                return GZ_ERR_FORMAT;
            unsigned char prev = lengths[idx - 1];
            r = gz_br_bits(br, 2, &v);
            if (r != GZ_OK) return r;
            int rep = (int)v + 3;
            if (idx + rep > total)
                return GZ_ERR_FORMAT;
            while (rep-- > 0)
                lengths[idx++] = prev;
        } else if (sym == 17) {
            r = gz_br_bits(br, 3, &v);
            if (r != GZ_OK) return r;
            int rep = (int)v + 3;
            if (idx + rep > total)
                return GZ_ERR_FORMAT;
            while (rep-- > 0)
                lengths[idx++] = 0;
        } else if (sym == 18) {
            r = gz_br_bits(br, 7, &v);
            if (r != GZ_OK) return r;
            int rep = (int)v + 11;
            if (idx + rep > total)
                return GZ_ERR_FORMAT;
            while (rep-- > 0)
                lengths[idx++] = 0;
        } else {
            return GZ_ERR_FORMAT;
        }
    }
    r = gz_huff_build(lit, lengths, hlit);
    if (r != GZ_OK) return r;
    r = gz_huff_build(dist, lengths + hlit, hdist);
    if (r != GZ_OK) return r;
    return GZ_OK;
}

static inline unsigned long gz_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

/* Decompress one gzip member from in[0..len) into out[0..cap). */
static inline int gz_decompress(const unsigned char *in, unsigned long len,
                                unsigned char *out, unsigned long cap,
                                unsigned long *outlen)
{
    unsigned long pos = 0;
    unsigned long total = 0;

    if (len < 10)
        return GZ_ERR_TRUNC;
    if (in[0] != 0x1f || in[1] != 0x8b || in[2] != 8)
        return GZ_ERR_FORMAT;
    unsigned char flg = in[3];
    if (flg & 0xE0)
        return GZ_ERR_FORMAT;
    pos = 10;
    if (flg & 0x04) {            /* FEXTRA */
        if (pos + 2 > len)
            return GZ_ERR_TRUNC;
        unsigned long xlen = (unsigned long)in[pos] |
                             ((unsigned long)in[pos + 1] << 8);
        pos += 2;
        if (pos + xlen > len)
            return GZ_ERR_TRUNC;
        pos += xlen;
    }
    if (flg & 0x08) {            /* FNAME */
        while (pos < len && in[pos] != 0)
            pos++;
        if (pos >= len)
            return GZ_ERR_TRUNC;
        pos++;
    }
    if (flg & 0x10) {            /* FCOMMENT */
        while (pos < len && in[pos] != 0)
            pos++;
        if (pos >= len)
            return GZ_ERR_TRUNC;
        pos++;
    }
    if (flg & 0x02) {            /* FHCRC */
        if (pos + 2 > len)
            return GZ_ERR_TRUNC;
        pos += 2;
    }

    struct gz_br br;
    br.in = in;
    br.len = len;
    br.pos = pos;
    br.bitbuf = 0;
    br.bitcnt = 0;

    int final = 0;
    while (!final) {
        unsigned int v = 0;
        int r = gz_br_bits(&br, 1, &v);
        if (r != GZ_OK) return r;
        final = (int)v;
        r = gz_br_bits(&br, 2, &v);
        if (r != GZ_OK) return r;
        int btype = (int)v;
        if (btype == 0) {
            gz_br_align(&br);
            if (br.pos + 4 > br.len)
                return GZ_ERR_TRUNC;
            unsigned int slen = (unsigned int)in[br.pos] |
                                ((unsigned int)in[br.pos + 1] << 8);
            unsigned int nlen = (unsigned int)in[br.pos + 2] |
                                ((unsigned int)in[br.pos + 3] << 8);
            br.pos += 4;
            if ((slen ^ 0xFFFFu) != nlen)
                return GZ_ERR_FORMAT;
            if (br.pos + slen > br.len)
                return GZ_ERR_TRUNC;
            if (total + slen > cap)
                return GZ_ERR_OUTPUT;
            for (unsigned int k = 0; k < slen; k++)
                out[total++] = in[br.pos++];
        } else if (btype == 1) {
            unsigned char lit_len[288], dist_len[32];
            struct gz_huff lit, dist;
            gz_fixed_lengths(lit_len, dist_len);
            int r2 = gz_huff_build(&lit, lit_len, 288);
            if (r2 != GZ_OK) return r2;
            r2 = gz_huff_build(&dist, dist_len, 32);
            if (r2 != GZ_OK) return r2;
            r2 = gz_inflate_codes(&br, &lit, &dist, out, cap, &total);
            if (r2 != GZ_OK) return r2;
        } else if (btype == 2) {
            struct gz_huff lit, dist;
            int r2 = gz_read_dynamic(&br, &lit, &dist);
            if (r2 != GZ_OK) return r2;
            r2 = gz_inflate_codes(&br, &lit, &dist, out, cap, &total);
            if (r2 != GZ_OK) return r2;
        } else {
            return GZ_ERR_FORMAT;
        }
    }
    gz_br_align(&br);
    pos = br.pos;
    if (pos + 8 > len)
        return GZ_ERR_TRUNC;
    unsigned long want_crc = gz_le32(in + pos);
    unsigned long want_size = gz_le32(in + pos + 4);
    if (gz_crc32(out, total) != want_crc)
        return GZ_ERR_CRC;
    if ((total & 0xFFFFFFFFUL) != want_size)
        return GZ_ERR_FORMAT;
    *outlen = total;
    return GZ_OK;
}

/* ---- compressor: LZ77 + fixed Huffman DEFLATE inside a gzip member ---- */
struct gz_bw {
    unsigned char *out;
    unsigned long cap;
    unsigned long len;
    unsigned int bitbuf;
    int bitcnt;
    int err;
};

static inline void gz_bw_put(struct gz_bw *w, unsigned int val, int nbits)
{
    if (nbits <= 0 || w->err)
        return;
    w->bitbuf |= (val & ((1u << nbits) - 1u)) << w->bitcnt;
    w->bitcnt += nbits;
    while (w->bitcnt >= 8) {
        if (w->len >= w->cap) {
            w->err = 1;
            return;
        }
        w->out[w->len++] = (unsigned char)(w->bitbuf & 0xFFu);
        w->bitbuf >>= 8;
        w->bitcnt -= 8;
    }
}

static inline void gz_bw_byte(struct gz_bw *w, unsigned int c)
{
    if (w->len >= w->cap) {
        w->err = 1;
        return;
    }
    w->out[w->len++] = (unsigned char)c;
}

static inline void gz_bw_flush(struct gz_bw *w)
{
    if (w->err)
        return;
    if (w->bitcnt > 0) {
        if (w->len >= w->cap) {
            w->err = 1;
            return;
        }
        w->out[w->len++] = (unsigned char)(w->bitbuf & 0xFFu);
        w->bitbuf = 0;
        w->bitcnt = 0;
    }
}

static inline unsigned int gz_rev(unsigned int code, int bits)
{
    unsigned int r = 0;
    for (int i = 0; i < bits; i++)
        r = (r << 1) | ((code >> i) & 1u);
    return r;
}

static inline void gz_emit_lit(struct gz_bw *w, int sym)
{
    unsigned int code;
    int bits;
    if (sym <= 143) {
        code = 0x30u + (unsigned int)sym;
        bits = 8;
    } else if (sym <= 255) {
        code = 0x190u + (unsigned int)(sym - 144);
        bits = 9;
    } else if (sym <= 279) {
        code = (unsigned int)(sym - 256);
        bits = 7;
    } else {
        code = 0xC0u + (unsigned int)(sym - 280);
        bits = 8;
    }
    gz_bw_put(w, gz_rev(code, bits), bits);
}

static inline int gz_len_index(unsigned long len)
{
    for (int i = 0; i < 29; i++) {
        unsigned long top = (unsigned long)gz_len_base[i] +
                            (1UL << gz_len_extra[i]) - 1UL;
        if (len >= (unsigned long)gz_len_base[i] && len <= top)
            return i;
    }
    return 28;
}

static inline int gz_dist_index(unsigned long dist)
{
    for (int i = 0; i < 30; i++) {
        unsigned long top = (unsigned long)gz_dist_base[i] +
                            (1UL << gz_dist_extra[i]) - 1UL;
        if (dist >= (unsigned long)gz_dist_base[i] && dist <= top)
            return i;
    }
    return 29;
}

/* Compress in[0..len) into a gzip member in out[0..cap).  cap must hold at
 * least len + len/8 + 64 bytes (fixed Huffman worst case is 9 bits/byte). */
static inline int gz_compress(const unsigned char *in, unsigned long len,
                              unsigned char *out, unsigned long cap,
                              unsigned long *outlen)
{
    static int head[32768];
    static int prev[32768];

    for (int i = 0; i < 32768; i++)
        head[i] = -1;
    for (int i = 0; i < 32768; i++)
        prev[i] = 0;

    struct gz_bw w;
    w.out = out;
    w.cap = cap;
    w.len = 0;
    w.bitbuf = 0;
    w.bitcnt = 0;
    w.err = 0;

    /* gzip header: ID1 ID2 CM FLG MTIME(4) XFL OS */
    gz_bw_byte(&w, 0x1f);
    gz_bw_byte(&w, 0x8b);
    gz_bw_byte(&w, 8);
    gz_bw_byte(&w, 0);
    for (int i = 0; i < 4; i++)
        gz_bw_byte(&w, 0);
    gz_bw_byte(&w, 0);
    gz_bw_byte(&w, 3);

    /* one final fixed-Huffman block */
    gz_bw_put(&w, 1, 1);         /* BFINAL */
    gz_bw_put(&w, 1, 2);         /* BTYPE = 01 (fixed) */

    unsigned long pos = 0;
    while (pos < len) {
        int best_len = 0;
        int best_dist = 0;
        if (pos + 2 < len) {
            unsigned int h = (((unsigned int)in[pos] << 10) ^
                              ((unsigned int)in[pos + 1] << 5) ^
                              (unsigned int)in[pos + 2]) & 32767u;
            int cand = head[h];
            int attempts = 32;
            unsigned long maxlen = len - pos;
            if (maxlen > 258)
                maxlen = 258;
            while (cand >= 0 && attempts-- > 0) {
                unsigned long dist = pos - (unsigned long)cand;
                if (dist == 0 || dist > 32768)
                    break;
                if (maxlen >= 3 &&
                    in[cand] == in[pos] &&
                    in[cand + 1] == in[pos + 1] &&
                    in[cand + 2] == in[pos + 2]) {
                    unsigned long ml = 3;
                    while (ml < maxlen &&
                           in[(unsigned long)cand + ml] == in[pos + ml])
                        ml++;
                    if ((int)ml > best_len) {
                        best_len = (int)ml;
                        best_dist = (int)dist;
                        if (ml == maxlen)
                            break;
                    }
                }
                int next = prev[(unsigned int)cand & 32767u];
                if (next >= cand)
                    break;
                cand = next;
            }
            /* insert current position */
            prev[(unsigned int)pos & 32767u] = head[h];
            head[h] = (int)pos;
        }
        if (best_len >= 3) {
            int li = gz_len_index((unsigned long)best_len);
            gz_emit_lit(&w, 257 + li);
            gz_bw_put(&w, (unsigned int)((unsigned long)best_len -
                                         (unsigned long)gz_len_base[li]),
                      gz_len_extra[li]);
            int di = gz_dist_index((unsigned long)best_dist);
            gz_bw_put(&w, gz_rev((unsigned int)di, 5), 5);
            gz_bw_put(&w, (unsigned int)((unsigned long)best_dist -
                                         (unsigned long)gz_dist_base[di]),
                      gz_dist_extra[di]);
            /* insert skipped positions so later matches can find them */
            for (int k = 1; k < best_len; k++) {
                unsigned long p = pos + (unsigned long)k;
                if (p + 2 >= len)
                    break;
                unsigned int h = (((unsigned int)in[p] << 10) ^
                                  ((unsigned int)in[p + 1] << 5) ^
                                  (unsigned int)in[p + 2]) & 32767u;
                prev[p & 32767u] = head[h];
                head[h] = (int)p;
            }
            pos += (unsigned long)best_len;
        } else {
            gz_emit_lit(&w, in[pos]);
            pos++;
        }
        if (w.err)
            return GZ_ERR_OUTPUT;
    }
    gz_emit_lit(&w, 256);        /* end of block */
    gz_bw_flush(&w);
    if (w.err)
        return GZ_ERR_OUTPUT;

    unsigned long crc = gz_crc32(in, len);
    unsigned long isize = len & 0xFFFFFFFFUL;
    for (int i = 0; i < 4; i++)
        gz_bw_byte(&w, (crc >> (8 * i)) & 0xFFu);
    for (int i = 0; i < 4; i++)
        gz_bw_byte(&w, (isize >> (8 * i)) & 0xFFu);
    if (w.err)
        return GZ_ERR_OUTPUT;
    *outlen = w.len;
    return GZ_OK;
}

#endif
