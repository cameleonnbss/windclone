/* WindClone — BMP decoder for the shared browser image path.
 *
 * Windows bitmaps are still common for small site assets. This header reads
 * uncompressed BI_RGB files (1/4/8-bit palette, 24-bit BGR, 32-bit BGRX,
 * bottom-up or top-down) and fills the same RGB24 output as png_decode(),
 * downscaling by nearest neighbour to maxw x maxh.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_BMP_H
#define WINDCLONE_BMP_H

#include <stdint.h>
#include <stddef.h>

#define BMP_SRC_MAX 1024

static uint8_t bmp_row[BMP_SRC_MAX * 3];
static uint8_t bmp_pal[256 * 3];

static uint32_t bmp_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t bmp_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int bmp_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                      int maxw, int maxh, int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (!data || !out || len < 54)
        return JPEG_ERR_FORMAT;
    if (data[0] != 'B' || data[1] != 'M')
        return JPEG_ERR_FORMAT;
    uint32_t data_off = bmp_u32(data + 10);
    uint32_t dib = bmp_u32(data + 14);
    if (dib < 40 || 14 + (long)dib > len)
        return JPEG_ERR_UNSUP;
    int32_t w = (int32_t)bmp_u32(data + 18);
    int32_t hraw = (int32_t)bmp_u32(data + 22);
    int top_down = hraw < 0;
    long long hh = top_down ? -(long long)hraw : (long long)hraw;
    int bpp = bmp_u16(data + 28);
    uint32_t comp = bmp_u32(data + 30);
    if (w < 1 || hh < 1 || w > BMP_SRC_MAX || hh > BMP_SRC_MAX)
        return JPEG_ERR_BIG;
    if (comp != 0 || dib == 12)
        return JPEG_ERR_UNSUP;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)
        return JPEG_ERR_UNSUP;
    int h = (int)hh;
    int ncol = 0;
    if (bpp <= 8) {
        ncol = (int)bmp_u32(data + 46);
        if (ncol == 0) ncol = 1 << bpp;
        if (ncol > 256) ncol = 256;
        long po = 14 + (long)dib;
        if (po + ncol * 4 > len) return JPEG_ERR_TRUNC;
        for (int i = 0; i < ncol; i++) {
            bmp_pal[i * 3] = data[po + i * 4 + 2];
            bmp_pal[i * 3 + 1] = data[po + i * 4 + 1];
            bmp_pal[i * 3 + 2] = data[po + i * 4];
        }
    }
    long stride = (((long)w * bpp + 31) / 32) * 4;
    if (data_off + stride * h > (long)len)
        return JPEG_ERR_TRUNC;

    int dw = (int)w, dh = h;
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
    if ((long long)outcap < (long long)dw * dh * 3)
        return JPEG_ERR_BIG;

    int last_sy = -1;
    for (int yy = 0; yy < dh; yy++) {
        int sy = (int)((long long)yy * h / dh);
        if (sy != last_sy) {
            int row = top_down ? sy : (h - 1 - sy);
            const uint8_t *src = data + data_off + (long)row * stride;
            for (int x = 0; x < (int)w; x++) {
                uint8_t r = 0, g = 0, b = 0;
                if (bpp == 24) {
                    b = src[x * 3]; g = src[x * 3 + 1]; r = src[x * 3 + 2];
                } else if (bpp == 32) {
                    b = src[x * 4]; g = src[x * 4 + 1]; r = src[x * 4 + 2];
                } else {
                    int idx;
                    if (bpp == 8) idx = src[x];
                    else if (bpp == 4) idx = (x & 1) ? (src[x >> 1] & 15) : (src[x >> 1] >> 4);
                    else idx = (src[x >> 3] >> (7 - (x & 7))) & 1;
                    if (idx >= 0 && idx < ncol) {
                        r = bmp_pal[idx * 3]; g = bmp_pal[idx * 3 + 1]; b = bmp_pal[idx * 3 + 2];
                    }
                }
                bmp_row[x * 3] = r; bmp_row[x * 3 + 1] = g; bmp_row[x * 3 + 2] = b;
            }
            last_sy = sy;
        }
        uint8_t *d = out + (unsigned long)yy * (unsigned long)dw * 3UL;
        for (int xx = 0; xx < dw; xx++) {
            int sx = (int)((long long)xx * w / dw);
            d[xx * 3] = bmp_row[sx * 3];
            d[xx * 3 + 1] = bmp_row[sx * 3 + 1];
            d[xx * 3 + 2] = bmp_row[sx * 3 + 2];
        }
    }
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    return JPEG_OK;
}

#endif
