/* WindClone — GIF decoder for the shared browser image path.
 *
 * Real pages still use GIF for icons and small banners. This header decodes
 * the first frame of a GIF87a/GIF89a file (global or local colour table,
 * transparency from the graphic control extension, optional interlacing)
 * into the RGB24 contract of jpeg_decode_ex(): aspect-preserving downscale to
 * maxw x maxh, transparent pixels left in the page white.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_GIF_H
#define WINDCLONE_GIF_H

#include <stdint.h>
#include <stddef.h>

#define GIF_SRC_MAX 1024

static uint8_t gif_pal[256 * 3];
static uint16_t gif_prefix[4096];
static uint8_t gif_suffix[4096];
static uint8_t gif_stack[4096];
static uint16_t gif_rowmap[GIF_SRC_MAX];

struct gif_bits {
    const uint8_t *p;
    int len, pos;      /* packet pointer and end, inside the data sub-blocks */
    int block_left;    /* bytes left in the current sub-block */
    uint32_t buf;
    int nbits;
    int err;
};

static int gif_next_byte(struct gif_bits *b)
{
    if (b->block_left == 0) {
        if (b->pos >= b->len) { b->err = 1; return 0; }
        b->block_left = b->p[b->pos++];
        if (b->block_left == 0) { b->err = 1; return 0; }
    }
    if (b->pos >= b->len) { b->err = 1; return 0; }
    b->block_left--;
    return b->p[b->pos++];
}

static int gif_code(struct gif_bits *b, int size)
{
    while (b->nbits < size) {
        int v = gif_next_byte(b);
        if (b->err) return -1;
        b->buf |= (uint32_t)v << b->nbits;
        b->nbits += 8;
    }
    int c = (int)(b->buf & ((1u << size) - 1u));
    b->buf >>= size;
    b->nbits -= size;
    return c;
}

/* Decode one GIF file. Returns JPEG_OK or a negative JPEG_ERR_*. */
static int gif_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                      int maxw, int maxh, int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (!data || !out || len < 13)
        return JPEG_ERR_FORMAT;
    if (data[0] != 'G' || data[1] != 'I' || data[2] != 'F' ||
        data[3] != '8' || (data[4] != '7' && data[4] != '9') || data[5] != 'a')
        return JPEG_ERR_FORMAT;
    int sw = data[6] | (data[7] << 8);
    int sh = data[8] | (data[9] << 8);
    int packed = data[10];
    int bg = data[11];
    if (sw < 1 || sh < 1 || sw > GIF_SRC_MAX || sh > GIF_SRC_MAX)
        return sw > GIF_SRC_MAX || sh > GIF_SRC_MAX ? JPEG_ERR_BIG : JPEG_ERR_FORMAT;
    int ncol = 0;
    int has_gct = packed & 0x80;
    if (has_gct) ncol = 2 << (packed & 7);
    int pos = 13;
    for (int i = 0; i < 256; i++) {
        gif_pal[i * 3] = gif_pal[i * 3 + 1] = gif_pal[i * 3 + 2] = 0;
    }
    if (has_gct) {
        if (pos + ncol * 3 > len) return JPEG_ERR_TRUNC;
        for (int i = 0; i < ncol; i++) {
            gif_pal[i * 3] = data[pos + i * 3];
            gif_pal[i * 3 + 1] = data[pos + i * 3 + 1];
            gif_pal[i * 3 + 2] = data[pos + i * 3 + 2];
        }
        pos += ncol * 3;
    }
    int tr_index = -1;
    int have_image = 0;
    int fx = 0, fy = 0, fw = 0, fh = 0, interlace = 0, min_code = 0;
    const uint8_t *lzw = 0;
    int lzw_len = 0;
    int pal_off[256];
    int use_lct = 0;

    while (pos < len) {
        int b = data[pos++];
        if (b == 0x3B) break;                       /* trailer */
        if (b == 0x21) {                            /* extension */
            if (pos >= len) return JPEG_ERR_TRUNC;
            int label = data[pos++];
            if (label == 0xF9) {                    /* graphic control */
                if (pos + 5 > len) return JPEG_ERR_TRUNC;
                int sz = data[pos++];
                if (sz < 4 || pos + sz > len) return JPEG_ERR_TRUNC;
                if (data[pos] & 1) tr_index = data[pos + 3];
                pos += sz;
                if (pos < len && data[pos] != 0) {
                    /* skip trailing sub-blocks */
                    while (pos < len && data[pos] != 0) {
                        int n = data[pos++];
                        if (pos + n > len) return JPEG_ERR_TRUNC;
                        pos += n;
                    }
                }
                if (pos < len) pos++;               /* block terminator */
            } else {
                while (pos < len) {
                    int n = data[pos++];
                    if (n == 0) break;
                    if (pos + n > len) return JPEG_ERR_TRUNC;
                    pos += n;
                }
            }
            continue;
        }
        if (b == 0x2C) {                            /* image descriptor */
            if (pos + 9 > len) return JPEG_ERR_TRUNC;
            fx = data[pos] | (data[pos + 1] << 8);
            fy = data[pos + 2] | (data[pos + 3] << 8);
            fw = data[pos + 4] | (data[pos + 5] << 8);
            fh = data[pos + 6] | (data[pos + 7] << 8);
            int ip = data[pos + 8];
            pos += 9;
            if (fw < 1 || fh < 1 || fw > GIF_SRC_MAX || fh > GIF_SRC_MAX)
                return JPEG_ERR_BIG;
            int nl = 0;
            if (ip & 0x80) nl = 2 << (ip & 7);
            if (nl > 0) {
                if (pos + nl * 3 > len) return JPEG_ERR_TRUNC;
                if (nl > 256) return JPEG_ERR_FORMAT;
                for (int i = 0; i < nl; i++) {
                    pal_off[i * 3] = data[pos + i * 3];
                    pal_off[i * 3 + 1] = data[pos + i * 3 + 1];
                    pal_off[i * 3 + 2] = data[pos + i * 3 + 2];
                    gif_pal[i * 3] = (uint8_t)pal_off[i * 3];
                    gif_pal[i * 3 + 1] = (uint8_t)pal_off[i * 3 + 1];
                    gif_pal[i * 3 + 2] = (uint8_t)pal_off[i * 3 + 2];
                }
                use_lct = 1;
                pos += nl * 3;
            }
            interlace = (ip & 0x40) != 0;
            if (pos >= len) return JPEG_ERR_TRUNC;
            min_code = data[pos++];
            if (min_code < 2 || min_code > 8) return JPEG_ERR_FORMAT;
            lzw = data + pos;
            /* find the end of the sub-block chain without moving pos yet */
            {
                int q = pos;
                while (q < len) {
                    int n = data[q++];
                    if (n == 0) break;
                    if (q + n > len) return JPEG_ERR_TRUNC;
                    q += n;
                }
                lzw_len = q - pos;
                pos = q;
            }
            have_image = 1;
            break;
        }
        /* unknown block: stop */
        break;
    }
    (void)use_lct;
    if (!have_image || !lzw || lzw_len <= 0)
        return JPEG_ERR_FORMAT;

    int dw = sw, dh = sh;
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

    /* Transparent pixels keep the page white; an opaque background uses the
     * global colour table's background entry when there is one. */
    uint8_t br = 255, bgc = 255, bb = 255;
    if (has_gct && bg < ncol) {
        br = gif_pal[bg * 3]; bgc = gif_pal[bg * 3 + 1]; bb = gif_pal[bg * 3 + 2];
    }
    unsigned long total = (unsigned long)dw * (unsigned long)dh * 3UL;
    for (unsigned long i = 0; i < total; i += 3) {
        out[i] = br; out[i + 1] = bgc; out[i + 2] = bb;
    }

    /* Row order: top-down or the four GIF interlace passes. */
    if (interlace) {
        int ri = 0;
        for (int pass = 0; pass < 4; pass++) {
            int start = pass == 0 ? 0 : pass == 1 ? 4 : pass == 2 ? 2 : 1;
            int step = pass == 0 ? 8 : pass == 1 ? 8 : pass == 2 ? 4 : 2;
            for (int y = start; y < fh; y += step) {
                if (ri < GIF_SRC_MAX) gif_rowmap[ri++] = (uint16_t)y;
            }
        }
        for (; ri < GIF_SRC_MAX; ri++) gif_rowmap[ri] = (uint16_t)(fh - 1);
    }

    int clear = 1 << min_code;
    int eoi = clear + 1;
    int code_size = min_code + 1;
    int next = eoi + 1;
    int prev = -1;
    int first_prev = 0;
    struct gif_bits gb;
    gb.p = lzw; gb.len = lzw_len; gb.pos = 0; gb.block_left = 0;
    gb.buf = 0; gb.nbits = 0; gb.err = 0;

    int total_px = fw * fh;
    int px = 0;
    while (px < total_px && !gb.err) {
        int code = gif_code(&gb, code_size);
        if (code < 0) break;
        if (code == clear) {
            code_size = min_code + 1;
            next = eoi + 1;
            prev = -1;
            continue;
        }
        if (code == eoi)
            break;
        int sp = 0;
        int incode = code;
        if (code >= next) {
            if (prev < 0 || code > next) { gb.err = 1; break; }
            gif_stack[sp++] = (uint8_t)first_prev;
            code = prev;
        }
        int guard = 0;
        while (code >= 256 && guard++ < 4096) {
            if (sp >= 4096) { gb.err = 1; break; }
            gif_stack[sp++] = gif_suffix[code];
            code = gif_prefix[code];
        }
        if (gb.err) break;
        if (sp >= 4096) { gb.err = 1; break; }
        gif_stack[sp++] = (uint8_t)code;
        int first_cur = (uint8_t)code;
        while (sp > 0 && px < total_px) {
            int idx = gif_stack[--sp];
            int seq = px;
            int row = seq / fw;
            int col = seq % fw;
            px++;
            if (idx == tr_index) continue;
            int fyrow = interlace ? (int)gif_rowmap[row] : row;
            int cx = fx + col, cy = fy + fyrow;
            if (cx < 0 || cy < 0 || cx >= sw || cy >= sh) continue;
            int tx = (int)((long long)cx * dw / sw);
            int ty = (int)((long long)cy * dh / sh);
            if (tx < 0) tx = 0;
            if (tx >= dw) tx = dw - 1;
            if (ty < 0) ty = 0;
            if (ty >= dh) ty = dh - 1;
            uint8_t *d = out + ((unsigned long)ty * (unsigned long)dw + (unsigned long)tx) * 3UL;
            if (idx >= 0 && idx < 256) {
                d[0] = gif_pal[idx * 3];
                d[1] = gif_pal[idx * 3 + 1];
                d[2] = gif_pal[idx * 3 + 2];
            }
        }
        if (prev >= 0 && next < 4096) {
            gif_prefix[next] = (uint16_t)prev;
            gif_suffix[next] = (uint8_t)first_cur;
            next++;
            if (next == (1 << code_size) && code_size < 12)
                code_size++;
        }
        first_prev = first_cur;
        prev = incode;
    }
    if (px == 0)
        return JPEG_ERR_FORMAT;
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    return JPEG_OK;
}

#endif
