/* WindClone — PNG decoder for the shared browser/vidplay image path.
 *
 * The Photos app has its own small PNG reader for files it loads itself. The
 * browser's I key, however, goes through jpeg_decode() in jpeg.h, so a real
 * page whose <img> is a PNG used to fail even though the OS could show PNGs
 * elsewhere. This header fills that gap without editing browser.c: jpeg.h
 * dispatches the PNG signature here and keeps the same RGB24 contract.
 *
 * Supported: non-interlaced PNG, 1/2/4/8-bit gray and palette, 8-bit RGB,
 * gray+alpha and RGBA, all five row filters, CRC-skipped chunks, PLTE and
 * tRNS alpha. DEFLATE comes from inflate.h; zlib header and Adler-32 trailer
 * are checked. Alpha is composited over white, the background a normal web
 * page assumes. Source images are capped at 640x480 because browser.c's image
 * buffer is 64 KiB and the user process has a 12 MiB image ceiling. Larger
 * images are refused honestly rather than truncated.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PNG_H
#define WINDCLONE_PNG_H

#include <stdint.h>
#include <stddef.h>
#include "inflate.h"

#define PNG_SRC_MAX_W 640
#define PNG_SRC_MAX_H 480
#define PNG_IDAT_MAX  65536

static uint8_t png_dec_idat[PNG_IDAT_MAX];
#define PNG_DEC_RAW_SIZE (PNG_SRC_MAX_H * (1 + PNG_SRC_MAX_W * 4))
#ifdef WC_BIG_JPEG
/* Browser: 1.2 MiB of inflate output mapped on demand (wcbig.h). */
static uint8_t *png_dec_raw;
#else
static uint8_t png_dec_raw[PNG_DEC_RAW_SIZE];
#endif
static uint8_t png_dec_plte[256 * 3];
static uint8_t png_dec_trns[256];
static int     png_dec_plte_n;
static int     png_dec_trns_n;

static uint32_t png_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint8_t png_paeth(uint8_t a, uint8_t b, uint8_t c)
{
    int p = (int)a + (int)b - (int)c;
    int pa = p >= a ? p - a : a - p;
    int pb = p >= b ? p - b : b - p;
    int pc = p >= c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

/* Convert one unfiltered row pixel to RGB24, compositing alpha over white. */
static void png_pixel_rgb(const uint8_t *row, int x, int ctype, int depth,
                          int channels, int bitspp, uint8_t *dst)
{
    unsigned r = 0, g = 0, b = 0, a = 255;
    unsigned sample = 0;

    if (ctype == 0 || ctype == 4) {
        if (depth == 8) {
            sample = row[(unsigned long)x * (unsigned long)channels];
        } else {
            unsigned bitpos = (unsigned)x * (unsigned)bitspp;
            unsigned shift = 8U - (unsigned)depth - (bitpos & 7U);
            sample = ((unsigned)row[bitpos >> 3] >> shift) &
                     ((1U << (unsigned)depth) - 1U);
        }
        if (ctype == 0) {
            unsigned v = depth == 8 ? sample
                                    : sample * 255U / ((1U << (unsigned)depth) - 1U);
            r = g = b = v;
            if (png_dec_trns_n >= 2 && depth == 8) {
                unsigned tv = ((unsigned)png_dec_trns[0] << 8) | png_dec_trns[1];
                if (sample == (tv & 0xFFU)) a = 0;
            }
        } else {
            g = sample;
            r = b = g;
            a = row[(unsigned long)x * 2UL + 1UL];
        }
    } else if (ctype == 2 || ctype == 6) {
        const uint8_t *p = &row[(unsigned long)x * (unsigned long)channels];
        r = p[0]; g = p[1]; b = p[2];
        if (ctype == 6)
            a = p[3];
        else if (png_dec_trns_n >= 6) {
            unsigned tr = ((unsigned)png_dec_trns[0] << 8) | png_dec_trns[1];
            unsigned tg = ((unsigned)png_dec_trns[2] << 8) | png_dec_trns[3];
            unsigned tb = ((unsigned)png_dec_trns[4] << 8) | png_dec_trns[5];
            if (r == (tr & 0xFFU) && g == (tg & 0xFFU) && b == (tb & 0xFFU))
                a = 0;
        }
    } else {
        unsigned idx;
        if (depth == 8) {
            idx = row[x];
        } else {
            unsigned bitpos = (unsigned)x * (unsigned)bitspp;
            unsigned shift = 8U - (unsigned)depth - (bitpos & 7U);
            idx = ((unsigned)row[bitpos >> 3] >> shift) &
                  ((1U << (unsigned)depth) - 1U);
        }
        if ((int)idx < png_dec_plte_n) {
            r = png_dec_plte[idx * 3];
            g = png_dec_plte[idx * 3 + 1];
            b = png_dec_plte[idx * 3 + 2];
        }
        if ((int)idx < png_dec_trns_n)
            a = png_dec_trns[idx];
    }

    if (a != 255) {
        r = (r * a + 255U * (255U - a) + 127U) / 255U;
        g = (g * a + 255U * (255U - a) + 127U) / 255U;
        b = (b * a + 255U * (255U - a) + 127U) / 255U;
    }
    dst[0] = (uint8_t)r;
    dst[1] = (uint8_t)g;
    dst[2] = (uint8_t)b;
}

static int png_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                      int maxw, int maxh, int *ow, int *oh)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    unsigned long pos, idat_n = 0;
    int w = 0, h = 0, depth = 0, ctype = -1, interlace = 0;
    int have_ihdr = 0, have_iend = 0;
    unsigned long stride, need;
    int channels, bitspp;

    if (len < 8)
        return JPEG_ERR_FORMAT;
#ifdef WC_BIG_JPEG
    if (!png_dec_raw) {
        void *p = wc_mmap(0, (unsigned long)PNG_DEC_RAW_SIZE,
                          WC_PROT_READ | WC_PROT_WRITE,
                          WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
        if (p == WC_MAP_FAILED || (long)p < 0)
            return JPEG_ERR_CAP;
        png_dec_raw = (uint8_t *)p;
    }
#endif
    for (int i = 0; i < 8; i++)
        if (data[i] != sig[i])
            return JPEG_ERR_FORMAT;

    png_dec_plte_n = 0;
    png_dec_trns_n = 0;
    pos = 8;
    while (pos + 12 <= (unsigned long)len) {
        uint32_t clen = png_be32(data + pos);
        const uint8_t *type = data + pos + 4;
        const uint8_t *chunk = data + pos + 8;
        unsigned long next = pos + 12UL + (unsigned long)clen;
        if (next < pos || next > (unsigned long)len)
            return JPEG_ERR_TRUNC;
        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (clen != 13)
                return JPEG_ERR_FORMAT;
            if (png_be32(chunk) > PNG_SRC_MAX_W || png_be32(chunk + 4) > PNG_SRC_MAX_H)
                return JPEG_ERR_BIG;
            w = (int)png_be32(chunk);
            h = (int)png_be32(chunk + 4);
            depth = chunk[8];
            ctype = chunk[9];
            if (chunk[10] != 0 || chunk[11] != 0)
                return JPEG_ERR_UNSUP;
            interlace = chunk[12];
            have_ihdr = 1;
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            unsigned long n = clen / 3UL;
            if (n > 256UL) n = 256UL;
            png_dec_plte_n = (int)n;
            for (unsigned long i = 0; i < n * 3UL; i++)
                png_dec_plte[i] = chunk[i];
        } else if (type[0] == 't' && type[1] == 'R' && type[2] == 'N' && type[3] == 'S') {
            unsigned long n = clen > 256UL ? 256UL : clen;
            png_dec_trns_n = (int)n;
            for (unsigned long i = 0; i < n; i++)
                png_dec_trns[i] = chunk[i];
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            if (idat_n + (unsigned long)clen > sizeof png_dec_idat)
                return JPEG_ERR_BIG;
            for (unsigned long i = 0; i < (unsigned long)clen; i++)
                png_dec_idat[idat_n++] = chunk[i];
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            have_iend = 1;
            break;
        }
        pos = next;
    }

    if (!have_ihdr || w < 1 || h < 1 || interlace != 0 || idat_n == 0)
        return JPEG_ERR_FORMAT;
    if ((ctype == 0 && depth != 1 && depth != 2 && depth != 4 && depth != 8) ||
        (ctype == 2 && depth != 8) ||
        (ctype == 3 && depth != 1 && depth != 2 && depth != 4 && depth != 8) ||
        (ctype == 4 && depth != 8) ||
        (ctype == 6 && depth != 8))
        return JPEG_ERR_UNSUP;
    if (ctype == 3 && png_dec_plte_n == 0)
        return JPEG_ERR_FORMAT;
    (void)have_iend;

    channels = (ctype == 0) ? 1 : (ctype == 2) ? 3 : (ctype == 3) ? 1 :
               (ctype == 4) ? 2 : 4;
    bitspp = channels * depth;
    stride = ((unsigned long)w * (unsigned long)bitspp + 7UL) / 8UL;
    need = (unsigned long)h * (stride + 1UL);
    if (need > PNG_DEC_RAW_SIZE)
        return JPEG_ERR_BIG;

    if (idat_n < 6 || (png_dec_idat[0] & 0x0FU) != 8 ||
        (png_dec_idat[0] >> 4) > 7 || (png_dec_idat[1] & 0x20U) != 0 ||
        ((((unsigned)png_dec_idat[0] << 8) | png_dec_idat[1]) % 31U) != 0)
        return JPEG_ERR_FORMAT;
    {
        unsigned long produced = 0;
        int err = inflate_bytes(png_dec_idat + 2, idat_n - 6UL, png_dec_raw,
                                PNG_DEC_RAW_SIZE, &produced);
        if (err != INFLATE_OK)
            return JPEG_ERR_TRUNC;
        if (produced < need)
            return JPEG_ERR_TRUNC;
        /* Adler-32 over the decompressed stream is the zlib trailer. */
        {
            uint32_t a = 1, b = 0;
            for (unsigned long i = 0; i < need; i++) {
                a = (a + png_dec_raw[i]) % 65521U;
                b = (b + a) % 65521U;
            }
            {
                uint32_t want = ((uint32_t)png_dec_idat[idat_n - 4] << 24) |
                                ((uint32_t)png_dec_idat[idat_n - 3] << 16) |
                                ((uint32_t)png_dec_idat[idat_n - 2] << 8) |
                                (uint32_t)png_dec_idat[idat_n - 1];
                if (((b << 16) | a) != want)
                    return JPEG_ERR_FORMAT;
            }
        }
    }

    {
        unsigned long bpp = (unsigned long)((bitspp + 7) / 8);
        if (bpp < 1) bpp = 1;
        for (int y = 0; y < h; y++) {
            unsigned long ro = (unsigned long)y * (stride + 1UL);
            unsigned ftype = png_dec_raw[ro];
            uint8_t *cur = &png_dec_raw[ro + 1UL];
            const uint8_t *prev = y > 0 ? &png_dec_raw[(unsigned long)(y - 1) * (stride + 1UL) + 1UL] : 0;
            if (ftype > 4)
                return JPEG_ERR_FORMAT;
            for (unsigned long i = 0; i < stride; i++) {
                uint8_t a = i >= bpp ? cur[i - bpp] : 0;
                uint8_t b = prev ? prev[i] : 0;
                uint8_t c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                uint8_t add;
                switch (ftype) {
                case 0: add = 0; break;
                case 1: add = a; break;
                case 2: add = b; break;
                case 3: add = (uint8_t)(((unsigned)a + (unsigned)b) >> 1); break;
                default: add = png_paeth(a, b, c); break;
                }
                cur[i] = (uint8_t)(cur[i] + add);
            }
        }
    }

    {
        int dw = w, dh = h;
        uint8_t *dst = out;
        if (maxw < 1) maxw = PNG_SRC_MAX_W;
        if (maxh < 1) maxh = PNG_SRC_MAX_H;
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
        if ((long long)outcap < (long long)dw * dh * 3)
            return JPEG_ERR_CAP;
        for (int yy = 0; yy < dh; yy++) {
            int sy = (int)((long long)yy * h / dh);
            const uint8_t *row = &png_dec_raw[(unsigned long)sy * (stride + 1UL) + 1UL];
            for (int xx = 0; xx < dw; xx++) {
                int sx = (int)((long long)xx * w / dw);
                png_pixel_rgb(row, sx, ctype, depth, channels, bitspp, dst);
                dst += 3;
            }
        }
        if (ow) *ow = dw;
        if (oh) *oh = dh;
    }
    return JPEG_OK;
}

#endif
