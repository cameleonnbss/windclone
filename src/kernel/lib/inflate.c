/* WindClone — small self-contained RFC 1951 inflater (gzip and zlib wrappers).
 * No allocation, no libc; output goes into the caller's buffer. */
#include <stdint.h>
#include "inflate.h"

struct inf {
    const uint8_t *in;
    int inlen;
    int pos;
    uint32_t bb;
    int bc;
    uint8_t *out;
    int outcap;
    int olen;
};

struct huff {
    int count[16];
    int sym[288];
};

static int inf_bit(struct inf *s)
{
    if (s->bc == 0) {
        if (s->pos >= s->inlen) return -1;
        s->bb = s->in[s->pos++];
        s->bc = 8;
    }
    int v = (int)(s->bb & 1);
    s->bb >>= 1;
    s->bc--;
    return v;
}

static int inf_bits(struct inf *s, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        int b = inf_bit(s);
        if (b < 0) return -1;
        v |= b << i;
    }
    *out = v;
    return 0;
}

static int huff_build(struct huff *h, const uint8_t *len, int n)
{
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) {
        if (len[i] > 15) return -1;
        h->count[len[i]]++;
    }
    int offs[16];
    int total = 0;
    for (int i = 1; i < 16; i++) {
        offs[i] = total;
        total += h->count[i];
    }
    if (total > 288) return -1;
    for (int i = 0; i < n; i++)
        if (len[i]) h->sym[offs[len[i]]++] = i;
    return 0;
}

static int huff_decode(struct inf *s, const struct huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        int b = inf_bit(s);
        if (b < 0) return -1;
        code |= b;
        int cnt = h->count[len];
        if (code - first < cnt) {
            int idx = index + (code - first);
            if (idx < 0 || idx >= 288) return -1;
            return h->sym[idx];
        }
        index += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}

static const int len_base[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
    67,83,99,115,131,163,195,227,258
};
static const int len_extra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const int dist_base[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const int dist_extra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};

static int inf_block(struct inf *s, const struct huff *lit, const struct huff *dist)
{
    for (;;) {
        int sym = huff_decode(s, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->olen >= s->outcap) return -1;
            s->out[s->olen++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            int li = sym - 257;
            if (li < 0 || li >= 29) return -1;
            int extra = 0;
            if (inf_bits(s, len_extra[li], &extra) < 0) return -1;
            int length = len_base[li] + extra;
            int dsym = huff_decode(s, dist);
            if (dsym < 0 || dsym >= 30) return -1;
            if (inf_bits(s, dist_extra[dsym], &extra) < 0) return -1;
            int distance = dist_base[dsym] + extra;
            if (distance <= 0 || distance > s->olen) return -1;
            if (s->olen + length > s->outcap) return -1;
            for (int i = 0; i < length; i++) {
                s->out[s->olen] = s->out[s->olen - distance];
                s->olen++;
            }
        }
    }
}

static int inf_raw(struct inf *s)
{
    static struct huff lit, dist, clen;
    static uint8_t lengths[320];
    for (;;) {
        int bfinal, btype;
        if (inf_bits(s, 1, &bfinal) < 0 || inf_bits(s, 2, &btype) < 0)
            return -1;
        if (btype == 0) {
            s->bc = 0;
            s->bb = 0;
            if (s->pos + 4 > s->inlen) return -1;
            int len = s->in[s->pos] | (s->in[s->pos + 1] << 8);
            int nlen = s->in[s->pos + 2] | (s->in[s->pos + 3] << 8);
            s->pos += 4;
            if ((len ^ 0xFFFF) != nlen) return -1;
            if (s->pos + len > s->inlen || s->olen + len > s->outcap)
                return -1;
            for (int i = 0; i < len; i++)
                s->out[s->olen++] = s->in[s->pos++];
        } else if (btype == 1) {
            for (int i = 0; i <= 143; i++) lengths[i] = 8;
            for (int i = 144; i <= 255; i++) lengths[i] = 9;
            for (int i = 256; i <= 279; i++) lengths[i] = 7;
            for (int i = 280; i <= 287; i++) lengths[i] = 8;
            if (huff_build(&lit, lengths, 288) < 0) return -1;
            for (int i = 0; i < 32; i++) lengths[i] = 5;
            if (huff_build(&dist, lengths, 32) < 0) return -1;
            if (inf_block(s, &lit, &dist) < 0) return -1;
        } else if (btype == 2) {
            int hlit, hdist, hclen;
            if (inf_bits(s, 5, &hlit) < 0 || inf_bits(s, 5, &hdist) < 0 ||
                inf_bits(s, 4, &hclen) < 0)
                return -1;
            hlit += 257;
            hdist += 1;
            hclen += 4;
            if (hlit > 286 || hdist > 30) return -1;
            static const uint8_t order[19] = {
                16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
            };
            uint8_t cl[19];
            for (int i = 0; i < 19; i++) cl[i] = 0;
            for (int i = 0; i < hclen; i++) {
                int v;
                if (inf_bits(s, 3, &v) < 0) return -1;
                cl[order[i]] = (uint8_t)v;
            }
            if (huff_build(&clen, cl, 19) < 0) return -1;
            int n = hlit + hdist;
            int i = 0;
            while (i < n) {
                int sym = huff_decode(s, &clen);
                if (sym < 0) return -1;
                if (sym < 16) {
                    lengths[i++] = (uint8_t)sym;
                } else if (sym == 16) {
                    if (i == 0) return -1;
                    int rep;
                    if (inf_bits(s, 2, &rep) < 0) return -1;
                    rep += 3;
                    uint8_t prev = lengths[i - 1];
                    while (rep-- > 0 && i < n) lengths[i++] = prev;
                    if (i > n) return -1;
                } else if (sym == 17) {
                    int rep;
                    if (inf_bits(s, 3, &rep) < 0) return -1;
                    rep += 3;
                    if (i + rep > n) return -1;
                    while (rep-- > 0) lengths[i++] = 0;
                } else if (sym == 18) {
                    int rep;
                    if (inf_bits(s, 7, &rep) < 0) return -1;
                    rep += 11;
                    if (i + rep > n) return -1;
                    while (rep-- > 0) lengths[i++] = 0;
                } else {
                    return -1;
                }
            }
            if (i != n) return -1;
            if (huff_build(&lit, lengths, hlit) < 0) return -1;
            if (huff_build(&dist, lengths + hlit, hdist) < 0) return -1;
            if (inf_block(s, &lit, &dist) < 0) return -1;
        } else {
            return -1;
        }
        if (bfinal) return 0;
    }
}

int inflate_decode(const uint8_t *in, int inlen, int encoding,
                   uint8_t *out, int outcap, int *outlen)
{
    int off = 0;
    if (in == 0 || out == 0 || outlen == 0 || inlen <= 0 || outcap <= 0)
        return -1;
    if (encoding == 1) {
        if (inlen < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8)
            return -1;
        int flg = in[3];
        off = 10;
        if (flg & 4) {
            if (off + 2 > inlen) return -1;
            int xlen = in[off] | (in[off + 1] << 8);
            off += 2 + xlen;
        }
        if (flg & 8) {
            while (off < inlen && in[off]) off++;
            off++;
        }
        if (flg & 16) {
            while (off < inlen && in[off]) off++;
            off++;
        }
        if (flg & 2) off += 2;
        if (off >= inlen) return -1;
    } else if (encoding == 2) {
        if (inlen >= 2) {
            unsigned cmf = in[0], flg = in[1];
            if ((cmf & 0x0F) == 8 && ((cmf >> 4) <= 7) &&
                (((cmf << 8) + flg) % 31) == 0) {
                off = 2;
                if (flg & 0x20) off += 4;
                if (off >= inlen) return -1;
            }
        }
    } else {
        return -1;
    }
    struct inf s;
    s.in = in + off;
    s.inlen = inlen - off;
    s.pos = 0;
    s.bb = 0;
    s.bc = 0;
    s.out = out;
    s.outcap = outcap;
    s.olen = 0;
    if (inf_raw(&s) < 0) return -1;
    *outlen = s.olen;
    return 0;
}
