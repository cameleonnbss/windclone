/* WindClone — a baseline JPEG/MJPEG decoder shared by /bin/vidplay and
 * /bin/browser.
 *
 * The OS has no libjpeg and no floating point in userland (`-mno-sse
 * -mno-80387 -msoft-float`, no libgcc), so this header is a small, integer-only
 * decoder for the JPEG subset cameras and MJPEG encoders produce:
 *
 *   - baseline / extended sequential 8-bit Huffman JPEG (SOF0/SOF1)
 *   - 1 or 3 components, YCbCr 4:4:4, 4:2:2 and 4:2:0 (gray supported)
 *   - DQT (8/16-bit), DHT (DC/AC), DRI restart intervals, byte stuffing
 *   - separable fixed-point IDCT with a precomputed cosine table
 *   - RGB24 output, top-down, row-major
 *
 * Not supported (refused, never guessed): progressive, arithmetic, 12-bit,
 * CMYK, non-interleaved multiple scans. Images are capped at JPEG_MAX_W x
 * JPEG_MAX_H so the working planes stay in static BSS (a windclone process
 * image is limited to 64 pages) and the window raster can display them.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_JPEG_H
#define WINDCLONE_JPEG_H

#include <stdint.h>
#include <stddef.h>

#define JPEG_SRC_MAX_W 1280   /* largest coded JPEG accepted (downscaled) */
#define JPEG_SRC_MAX_H 720
#define JPEG_MAX_W 640        /* largest RGB24 output the surfaces can paint */
#define JPEG_MAX_H 480

/* Return codes: 0 = decoded, negative = refused. */
#define JPEG_OK          0
#define JPEG_ERR_FORMAT  (-1)
#define JPEG_ERR_UNSUP   (-2)
#define JPEG_ERR_TRUNC   (-3)
#define JPEG_ERR_BIG     (-4)
#define JPEG_ERR_CAP     (-5)

/* jpeg_decode_ex() also accepts PNG and WebP: real pages use PNG and WebP
 * <img> as often as JPEG, and browser.c has one image entry point. */
#include "png.h"
#ifdef JPEG_WITH_WEBP
#include "webp.h"
#endif
#ifdef JPEG_WITH_IMAGES
#include "gif.h"
#include "bmp.h"
#include "svg.h"
#include "avif.h"
#endif

struct jpg_huff {
    uint8_t  counts[17];
    uint8_t  vals[256];
    int      nvals;
    uint32_t first_code[17];
    int      first_idx[17];
};

struct jpg_comp {
    int id, h, v, tq, td, ta;
    int pred;
    int stride;
    int pw, ph;              /* padded plane dimensions in samples */
};

static uint16_t jpg_qt[4][64];
static uint8_t  jpg_qtok[4];
static struct jpg_huff jpg_hdc[4], jpg_hac[4];
static uint8_t  jpg_hdc_ok[4], jpg_hac_ok[4];
#ifdef WC_BIG_JPEG
/* Browser: 2.7 MiB of working planes mapped on demand (wcbig.h). */
static uint8_t (*jpg_planes)[JPEG_SRC_MAX_W * JPEG_SRC_MAX_H];
static int jpg_planes_ensure(void)
{
    if (jpg_planes)
        return 1;
    unsigned long bytes = 3UL * JPEG_SRC_MAX_W * JPEG_SRC_MAX_H;
    void *p = wc_mmap(0, bytes, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED || (long)p < 0)
        return 0;
    jpg_planes = (uint8_t (*)[JPEG_SRC_MAX_W * JPEG_SRC_MAX_H])p;
    return 1;
}
#else
static uint8_t  jpg_planes[3][JPEG_SRC_MAX_W * JPEG_SRC_MAX_H];
#endif

static int jpg_ncomp, jpg_w, jpg_h, jpg_maxh, jpg_maxv;
static int jpg_mcu_w, jpg_mcu_h, jpg_mcu_cols, jpg_mcu_rows;
static int jpg_ri;
static struct jpg_comp jpg_c[3];
static int jpg_sc[3];

static const uint8_t jpg_zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

/* 0.5 * C(u) * cos((2x+1) u pi / 16), scaled by 4096. C(0) = 1/sqrt(2). */
static const int16_t jpg_cos[8][8] = {
    { 1448,  2009,  1892,  1703,  1448,  1138,   784,   400},
    { 1448,  1703,   784,  -400, -1448, -2009, -1892, -1138},
    { 1448,  1138,  -784, -2009, -1448,   400,  1892,  1703},
    { 1448,   400, -1892, -1138,  1448,  1703,  -784, -2009},
    { 1448,  -400, -1892,  1138,  1448, -1703,  -784,  2009},
    { 1448, -1138,  -784,  2009, -1448,  -400,  1892, -1703},
    { 1448, -1703,   784,   400, -1448,  2009, -1892,  1138},
    { 1448, -2009,  1892, -1703,  1448, -1138,   784,  -400},
};

/* --- entropy-coded stream ---------------------------------------------- */
static const uint8_t *jpg_dp;
static int jpg_dpos, jpg_dend;
static uint32_t jpg_bitbuf;
static int jpg_bitcnt;
static int jpg_err;

static int jpg_next_byte(void)
{
    while (jpg_dpos < jpg_dend) {
        uint8_t b = jpg_dp[jpg_dpos++];
        if (b != 0xFF)
            return b;
        while (jpg_dpos < jpg_dend && jpg_dp[jpg_dpos] == 0xFF)
            jpg_dpos++;
        if (jpg_dpos >= jpg_dend) {
            jpg_err = 1;
            return 0;
        }
        uint8_t b2 = jpg_dp[jpg_dpos++];
        if (b2 == 0x00)
            return 0xFF;
        jpg_err = 1;                  /* a marker arrived mid-bitstream */
        return 0;
    }
    jpg_err = 1;
    return 0;
}

static int jpg_get_bit(void)
{
    if (jpg_bitcnt == 0) {
        jpg_bitbuf = (uint32_t)jpg_next_byte();
        jpg_bitcnt = 8;
    }
    jpg_bitcnt--;
    return (int)((jpg_bitbuf >> jpg_bitcnt) & 1u);
}

static int jpg_get_bits(int n)
{
    int v = 0;
    for (int i = 0; i < n; i++)
        v = (v << 1) | jpg_get_bit();
    return v;
}

static int jpg_huff_decode(const struct jpg_huff *h)
{
    uint32_t code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | (uint32_t)jpg_get_bit();
        int c = h->counts[l];
        if (c > 0 && code >= h->first_code[l]
            && code - h->first_code[l] < (uint32_t)c)
            return h->vals[h->first_idx[l] + (int)(code - h->first_code[l])];
        if (jpg_err)
            return -1;
    }
    return -1;
}

static int jpg_receive(int s)
{
    if (s <= 0)
        return 0;
    if (s > 15) {
        jpg_err = 1;
        return 0;
    }
    int v = jpg_get_bits(s);
    int vt = 1 << (s - 1);
    if (v < vt)
        v -= (1 << s) - 1;
    return v;
}

/* --- header parsing ----------------------------------------------------- */
static int jpg_parse_dqt(const uint8_t *seg, int slen)
{
    int i = 0;
    while (i < slen) {
        int pq = seg[i] >> 4, tq = seg[i] & 15;
        i++;
        if (pq > 1 || tq > 3)
            return JPEG_ERR_UNSUP;
        if (i + 64 * (pq + 1) > slen)
            return JPEG_ERR_FORMAT;
        for (int k = 0; k < 64; k++) {
            int v;
            if (pq) {
                v = ((int)seg[i] << 8) | seg[i + 1];
                i += 2;
            } else {
                v = seg[i++];
            }
            jpg_qt[tq][jpg_zigzag[k]] = (uint16_t)v;
        }
        jpg_qtok[tq] = 1;
    }
    return 0;
}

static int jpg_parse_dht(const uint8_t *seg, int slen)
{
    int i = 0;
    while (i < slen) {
        if (i + 17 > slen)
            return JPEG_ERR_FORMAT;
        int tc = seg[i] >> 4, th = seg[i] & 15;
        i++;
        if (tc > 1 || th > 3)
            return JPEG_ERR_UNSUP;
        struct jpg_huff *h = tc ? &jpg_hac[th] : &jpg_hdc[th];
        int total = 0;
        h->counts[0] = 0;
        for (int l = 1; l <= 16; l++) {
            h->counts[l] = seg[i++];
            total += h->counts[l];
        }
        if (total > 256 || i + total > slen)
            return JPEG_ERR_FORMAT;
        for (int k = 0; k < total; k++)
            h->vals[k] = seg[i++];
        h->nvals = total;
        uint32_t code = 0;
        int idx = 0;
        for (int l = 1; l <= 16; l++) {
            h->first_code[l] = code;
            h->first_idx[l] = idx;
            code = (code + h->counts[l]) << 1;
            idx += h->counts[l];
        }
        if (tc)
            jpg_hac_ok[th] = 1;
        else
            jpg_hdc_ok[th] = 1;
    }
    return 0;
}

static int jpg_parse_sof(const uint8_t *seg, int slen)
{
    if (slen < 6)
        return JPEG_ERR_FORMAT;
    if (seg[0] != 8)
        return JPEG_ERR_UNSUP;
    int h = ((int)seg[1] << 8) | seg[2];
    int w = ((int)seg[3] << 8) | seg[4];
    int n = seg[5];
    if (w < 1 || h < 1)
        return JPEG_ERR_FORMAT;
    if (w > JPEG_SRC_MAX_W || h > JPEG_SRC_MAX_H)
        return JPEG_ERR_BIG;
    if (n < 1 || n > 3 || slen < 6 + 3 * n)
        return JPEG_ERR_UNSUP;

    jpg_w = w;
    jpg_h = h;
    jpg_ncomp = n;
    jpg_maxh = jpg_maxv = 1;
    int blocks = 0;
    for (int i = 0; i < n; i++) {
        struct jpg_comp *c = &jpg_c[i];
        c->id = seg[6 + i * 3];
        int hv = seg[7 + i * 3];
        c->h = hv >> 4;
        c->v = hv & 15;
        c->tq = seg[8 + i * 3];
        c->pred = 0;
        if (c->h < 1 || c->h > 2 || c->v < 1 || c->v > 2 || c->tq > 3)
            return JPEG_ERR_UNSUP;
        if (c->h > jpg_maxh) jpg_maxh = c->h;
        if (c->v > jpg_maxv) jpg_maxv = c->v;
        blocks += c->h * c->v;
    }
    if (blocks > 6)
        return JPEG_ERR_UNSUP;
    jpg_mcu_w = jpg_maxh * 8;
    jpg_mcu_h = jpg_maxv * 8;
    jpg_mcu_cols = (w + jpg_mcu_w - 1) / jpg_mcu_w;
    jpg_mcu_rows = (h + jpg_mcu_h - 1) / jpg_mcu_h;
    for (int i = 0; i < n; i++) {
        struct jpg_comp *c = &jpg_c[i];
        c->pw = jpg_mcu_cols * c->h * 8;
        c->ph = jpg_mcu_rows * c->v * 8;
        c->stride = c->pw;
        if (c->pw > JPEG_SRC_MAX_W || c->ph > JPEG_SRC_MAX_H
            || c->pw * c->ph > JPEG_SRC_MAX_W * JPEG_SRC_MAX_H)
            return JPEG_ERR_BIG;
    }
    return 0;
}

/* --- inverse DCT -------------------------------------------------------- */
static int jpg_clamp(int v)
{
    if (v < 0) return 0;
    if (255 < v) return 255;
    return v;
}

static void jpg_idct_store(const int *blk, uint8_t *plane, int stride)
{
    int nz = 0;
    for (int i = 1; i < 64; i++)
        if (blk[i] != 0) { nz = 1; break; }
    if (!nz) {
        int64_t v = ((int64_t)blk[0] * 1448 * 1448 + (1 << 23)) >> 24;
        int p = jpg_clamp((int)v + 128);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                plane[y * stride + x] = (uint8_t)p;
        return;
    }

    int tmp[64];
    for (int y = 0; y < 8; y++) {
        const int *row = blk + y * 8;
        int rz = 1;
        for (int u = 1; u < 8; u++)
            if (row[u] != 0) { rz = 0; break; }
        if (rz) {
            int64_t acc = (int64_t)row[0] * jpg_cos[0][0];
            int v = (int)((acc + 2048) >> 12);
            for (int x = 0; x < 8; x++)
                tmp[y * 8 + x] = v;
            continue;
        }
        for (int x = 0; x < 8; x++) {
            int64_t acc = (int64_t)row[0] * jpg_cos[x][0];
            for (int u = 1; u < 8; u++)
                if (row[u] != 0)
                    acc += (int64_t)row[u] * jpg_cos[x][u];
            tmp[y * 8 + x] = (int)((acc + 2048) >> 12);
        }
    }

    for (int x = 0; x < 8; x++) {
        int col[8];
        int cz = 1;
        for (int v = 0; v < 8; v++) {
            col[v] = tmp[v * 8 + x];
            if (v > 0 && col[v] != 0) cz = 0;
        }
        if (cz) {
            int64_t acc = (int64_t)col[0] * jpg_cos[0][0];
            int v = (int)((acc + 2048) >> 12) + 128;
            uint8_t p = (uint8_t)jpg_clamp(v);
            for (int y = 0; y < 8; y++)
                plane[y * stride + x] = p;
            continue;
        }
        for (int y = 0; y < 8; y++) {
            int64_t acc = (int64_t)col[0] * jpg_cos[y][0];
            for (int v = 1; v < 8; v++)
                if (col[v] != 0)
                    acc += (int64_t)col[v] * jpg_cos[y][v];
            int val = (int)((acc + 2048) >> 12) + 128;
            plane[y * stride + x] = (uint8_t)jpg_clamp(val);
        }
    }
}

static int jpg_decode_block(int ci, uint8_t *plane, int stride)
{
    struct jpg_comp *c = &jpg_c[ci];
    const uint16_t *qt = jpg_qt[c->tq];
    int blk[64];
    for (int i = 0; i < 64; i++)
        blk[i] = 0;

    int t = jpg_huff_decode(&jpg_hdc[c->td]);
    if (t < 0 || t > 11)
        return JPEG_ERR_FORMAT;
    c->pred += jpg_receive(t);
    blk[0] = c->pred * (int)qt[0];

    const struct jpg_huff *ac = &jpg_hac[c->ta];
    int k = 1;
    while (k < 64) {
        int rs = jpg_huff_decode(ac);
        if (rs < 0)
            return JPEG_ERR_FORMAT;
        int r = rs >> 4, s = rs & 15;
        if (s == 0) {
            if (r == 15) {
                k += 16;
                continue;
            }
            break;
        }
        k += r;
        if (k >= 64)
            break;
        int v = jpg_receive(s);
        blk[jpg_zigzag[k]] = v * (int)qt[jpg_zigzag[k]];
        k++;
    }
    if (jpg_err)
        return JPEG_ERR_TRUNC;
    jpg_idct_store(blk, plane, stride);
    return 0;
}

static int jpg_parse_sos(const uint8_t *seg, int slen)
{
    if (slen < 1)
        return JPEG_ERR_FORMAT;
    int ns = seg[0];
    if (ns < 1 || ns > 3 || slen < 1 + 2 * ns + 3)
        return JPEG_ERR_FORMAT;
    if (ns != jpg_ncomp || jpg_ncomp == 0)
        return JPEG_ERR_UNSUP;
    for (int k = 0; k < ns; k++) {
        int id = seg[1 + k * 2];
        int tbl = seg[2 + k * 2];
        int found = -1;
        for (int i = 0; i < jpg_ncomp; i++)
            if (jpg_c[i].id == id)
                found = i;
        if (found < 0)
            return JPEG_ERR_FORMAT;
        jpg_sc[k] = found;
        jpg_c[found].td = tbl >> 4;
        jpg_c[found].ta = tbl & 15;
        if (jpg_c[found].td > 3 || jpg_c[found].ta > 3
            || !jpg_hdc_ok[jpg_c[found].td] || !jpg_hac_ok[jpg_c[found].ta]
            || !jpg_qtok[jpg_c[found].tq])
            return JPEG_ERR_FORMAT;
    }
    int ss = seg[1 + ns * 2], se = seg[2 + ns * 2], ahal = seg[3 + ns * 2];
    if (ss != 0 || se != 63 || ahal != 0)
        return JPEG_ERR_UNSUP;
    return 0;
}

static int jpg_restart_marker(void)
{
    jpg_bitbuf = 0;
    jpg_bitcnt = 0;
    while (jpg_dpos + 1 < jpg_dend && jpg_dp[jpg_dpos] == 0xFF
           && jpg_dp[jpg_dpos + 1] == 0xFF)
        jpg_dpos++;
    if (jpg_dpos + 1 >= jpg_dend || jpg_dp[jpg_dpos] != 0xFF
        || (jpg_dp[jpg_dpos + 1] & 0xF8) != 0xD0)
        return JPEG_ERR_FORMAT;
    jpg_dpos += 2;
    for (int k = 0; k < jpg_ncomp; k++)
        jpg_c[k].pred = 0;
    return 0;
}

static int jpg_decode_scan(int *pos_io, int len)
{
    jpg_dpos = *pos_io;
    jpg_dend = len;
    jpg_bitbuf = 0;
    jpg_bitcnt = 0;
    jpg_err = 0;

    int total_mcu = jpg_mcu_cols * jpg_mcu_rows;
    int mcu_no = 0;
    for (int my = 0; my < jpg_mcu_rows; my++) {
        for (int mx = 0; mx < jpg_mcu_cols; mx++) {
            for (int k = 0; k < jpg_ncomp; k++) {
                int ci = jpg_sc[k];
                struct jpg_comp *c = &jpg_c[ci];
                for (int by = 0; by < c->v; by++) {
                    for (int bx = 0; bx < c->h; bx++) {
                        int px = (mx * c->h + bx) * 8;
                        int py = (my * c->v + by) * 8;
                        if (px + 8 > c->pw || py + 8 > c->ph)
                            return JPEG_ERR_BIG;
                        int r = jpg_decode_block(ci,
                                  jpg_planes[ci] + py * c->stride + px,
                                  c->stride);
                        if (r != 0)
                            return r;
                        if (jpg_err)
                            return JPEG_ERR_TRUNC;
                    }
                }
            }
            mcu_no++;
            if (jpg_ri > 0 && (mcu_no % jpg_ri) == 0 && mcu_no < total_mcu) {
                int r = jpg_restart_marker();
                if (r != 0)
                    return r;
            }
        }
    }
    *pos_io = jpg_dpos;
    return 0;
}

/* YCbCr (full range, JFIF) to RGB24. */
static void jpg_ycbcr_to_rgb(uint8_t y, uint8_t cb, uint8_t cr,
                             uint8_t *out)
{
    int c = (int)cb - 128, d = (int)cr - 128;
    int r = (int)y + ((91881 * d) >> 16);
    int g = (int)y - ((22554 * c + 46802 * d) >> 16);
    int b = (int)y + ((116130 * c) >> 16);
    out[0] = (uint8_t)jpg_clamp(r);
    out[1] = (uint8_t)jpg_clamp(g);
    out[2] = (uint8_t)jpg_clamp(b);
}

/* Decode one baseline JPEG image. Returns 0 and fills *ow and *oh, or negative. */
static int jpeg_decode_ex(const uint8_t *data, int len, uint8_t *out,
                          int outcap, int maxw, int maxh, int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (data == NULL || len < 4 || out == NULL)
        return JPEG_ERR_FORMAT;
    if (len >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' &&
        data[3] == 'G' && data[4] == 0x0D && data[5] == 0x0A &&
        data[6] == 0x1A && data[7] == 0x0A)
        return png_decode(data, len, out, outcap, maxw, maxh, ow, oh);
#ifdef JPEG_WITH_WEBP
    if (len >= 12 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == 'F' && data[8] == 'W' && data[9] == 'E' && data[10] == 'B' &&
        data[11] == 'P')
        return webp_decode(data, len, out, outcap, maxw, maxh, ow, oh);
#endif
#ifdef JPEG_WITH_IMAGES
    if (len >= 12 && data[4] == 'f' && data[5] == 't' && data[6] == 'y' &&
        data[7] == 'p') {
        int av = 0;
        for (int k = 8; k + 4 <= len && k < 64; k += 4) {
            if (data[k] == 'a' && data[k + 1] == 'v' && data[k + 2] == 'i' &&
                (data[k + 3] == 'f' || data[k + 3] == 's')) {
                av = 1;
                break;
            }
        }
        if (av) {
            int r = wc_avif_decode(data, len, out, outcap, maxw, maxh, ow, oh);
            if (r == 0)
                return JPEG_OK;
            return JPEG_ERR_FORMAT;
        }
    }
    if (len >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == '8' && (data[4] == '7' || data[4] == '9') && data[5] == 'a')
        return gif_decode(data, len, out, outcap, maxw, maxh, ow, oh);
    if (len >= 26 && data[0] == 'B' && data[1] == 'M')
        return bmp_decode(data, len, out, outcap, maxw, maxh, ow, oh);
    {
        /* SVG is text: skip a BOM and white space, then look for <svg. */
        int i = 0;
        if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) i = 3;
        while (i < len && (data[i] == ' ' || data[i] == '\t' || data[i] == '\n' || data[i] == '\r'))
            i++;
        if (i < len && data[i] == '<') {
            int lim = i + 1024;
            if (lim > len - 4) lim = len - 4;
            for (int k = i; k <= lim; k++) {
                if (data[k] == '<' &&
                    (data[k + 1] == 's' || data[k + 1] == 'S') &&
                    (data[k + 2] == 'v' || data[k + 2] == 'V') &&
                    (data[k + 3] == 'g' || data[k + 3] == 'G')) {
                    int r = svg_decode(data, len, out, outcap, maxw, maxh, ow, oh);
                    if (r != JPEG_ERR_FORMAT)
                        return r;
                    break;
                }
            }
        }
    }
#endif
    if (data[0] != 0xFF || data[1] != 0xD8)
        return JPEG_ERR_FORMAT;
#ifdef WC_BIG_JPEG
    /* Only a real JPEG needs the 2.7 MiB working planes: PNG/WebP/GIF/BMP/SVG
     * thumbnails used to map and touch them for nothing, starving PMM on the
     * 32 MiB rootfs during a Wikipedia image batch. */
    if (!jpg_planes_ensure())
        return JPEG_ERR_CAP;
#endif

    jpg_dp = data;
    jpg_ncomp = 0;
    jpg_w = jpg_h = 0;
    jpg_ri = 0;
    for (int i = 0; i < 4; i++) {
        jpg_qtok[i] = 0;
        jpg_hdc_ok[i] = jpg_hac_ok[i] = 0;
    }
    for (int i = 0; i < 3; i++) {
        jpg_c[i].pred = 0;
        jpg_sc[i] = i;
    }

    int pos = 2;
    while (pos < len) {
        if (data[pos] != 0xFF) {
            pos++;
            continue;
        }
        while (pos < len && data[pos] == 0xFF)
            pos++;
        if (pos >= len)
            return JPEG_ERR_TRUNC;
        uint8_t marker = data[pos++];
        if (marker == 0xD9)
            break;
        if (marker == 0x00 || marker == 0xD8
            || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01)
            continue;
        if (pos + 2 > len)
            return JPEG_ERR_TRUNC;
        int mlen = ((int)data[pos] << 8) | data[pos + 1];
        if (mlen < 2 || pos + mlen > len)
            return JPEG_ERR_TRUNC;
        const uint8_t *seg = data + pos + 2;
        int slen = mlen - 2;
        pos += mlen;

        int r = 0;
        if (marker == 0xDB) {
            r = jpg_parse_dqt(seg, slen);
        } else if (marker == 0xC4) {
            r = jpg_parse_dht(seg, slen);
        } else if (marker == 0xDD) {
            if (slen < 2) return JPEG_ERR_FORMAT;
            jpg_ri = ((int)seg[0] << 8) | seg[1];
        } else if (marker == 0xC0 || marker == 0xC1) {
            r = jpg_parse_sof(seg, slen);
        } else if (marker == 0xC2 || marker == 0xC3 || marker == 0xC5
                   || marker == 0xC6 || marker == 0xC7 || marker == 0xC9
                   || marker == 0xCA || marker == 0xCB || marker == 0xCD
                   || marker == 0xCE || marker == 0xCF) {
            return JPEG_ERR_UNSUP;
        } else if (marker == 0xDA) {
            r = jpg_parse_sos(seg, slen);
            if (r != 0)
                return r;
            int scan_pos = pos;
            r = jpg_decode_scan(&scan_pos, len);
            if (r != 0)
                return r;
            if (jpg_w < 1 || jpg_h < 1)
                return JPEG_ERR_FORMAT;
            /* Fit the decoded picture into the caller's output box by
             * nearest-neighbour sampling while converting. A 1280x720 photo
             * becomes 640x360 instead of overrunning the surface raster. */
            int dw = jpg_w, dh = jpg_h;
            if (maxw < 1) maxw = JPEG_MAX_W;
            if (maxh < 1) maxh = JPEG_MAX_H;
            if (dw > maxw || dh > maxh) {
                if ((long long)dw * maxh >= (long long)dh * maxw) {
                    dh = (int)((long long)dh * maxw / dw);
                    if (dh < 1) dh = 1;
                    dw = maxw;
                } else {
                    dw = (int)((long long)dw * maxh / dh);
                    if (dw < 1) dw = 1;
                    dh = maxh;
                }
            }
            if (outcap < dw * dh * 3)
                return JPEG_ERR_CAP;

            uint8_t *dst = out;
            if (jpg_ncomp == 1) {
                struct jpg_comp *y = &jpg_c[0];
                for (int yy = 0; yy < dh; yy++) {
                    int sy = (int)((long long)yy * jpg_h / dh);
                    int py = sy * y->v / jpg_maxv;
                    for (int xx = 0; xx < dw; xx++) {
                        int sx = (int)((long long)xx * jpg_w / dw);
                        int px = sx * y->h / jpg_maxh;
                        uint8_t v = jpg_planes[0][py * y->stride + px];
                        dst[0] = v; dst[1] = v; dst[2] = v;
                        dst += 3;
                    }
                }
            } else {
                struct jpg_comp *cy = &jpg_c[0];
                struct jpg_comp *cb = &jpg_c[1];
                struct jpg_comp *cr = &jpg_c[2];
                for (int yy = 0; yy < dh; yy++) {
                    int sy = (int)((long long)yy * jpg_h / dh);
                    int ysy = sy * cy->v / jpg_maxv;
                    int bsy = sy * cb->v / jpg_maxv;
                    int rsy = sy * cr->v / jpg_maxv;
                    for (int xx = 0; xx < dw; xx++) {
                        int sx = (int)((long long)xx * jpg_w / dw);
                        int ysx = sx * cy->h / jpg_maxh;
                        int bsx = sx * cb->h / jpg_maxh;
                        int rsx = sx * cr->h / jpg_maxh;
                        uint8_t yv = jpg_planes[0][ysy * cy->stride + ysx];
                        uint8_t bv = jpg_planes[1][bsy * cb->stride + bsx];
                        uint8_t rv = jpg_planes[2][rsy * cr->stride + rsx];
                        jpg_ycbcr_to_rgb(yv, bv, rv, dst);
                        dst += 3;
                    }
                }
            }
            if (ow) *ow = dw;
            if (oh) *oh = dh;
            return JPEG_OK;
        }
        if (r != 0)
            return r;
    }
    return JPEG_ERR_FORMAT;
}

/* Decode with the full 640x480 output ceiling. */
static int jpeg_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                       int *ow, int *oh)
{
    return jpeg_decode_ex(data, len, out, outcap, JPEG_MAX_W, JPEG_MAX_H, ow, oh);
}

#endif
