/* WindClone browser - multi-frame GIF87a/GIF89a decoder for animated images.
 *
 * Decodes up to 4 frames of a GIF into RGB24 images of the same size as the
 * first-frame decoder (aspect-preserving downscale to maxw x maxh), with the
 * frame delays (centiseconds) and disposal of the graphic control extension.
 * Transparent pixels keep the previous frame. The first frame is written at
 * out[0], the following frames at the returned offsets.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_BROWSER_GIFANIM_H
#define WINDCLONE_BROWSER_GIFANIM_H

#define GANIM_MAX_FRAMES 4
#define GANIM_SRC_MAX 512

struct ganim {
    const uint8_t *d;
    int len, pos;
    int err;
};

static int ganim_u8(struct ganim *g)
{
    if (g->pos >= g->len) { g->err = 1; return 0; }
    return g->d[g->pos++];
}
static int ganim_u16(struct ganim *g)
{
    int a = ganim_u8(g), b = ganim_u8(g);
    return a | (b << 8);
}
static int ganim_skip_sub(struct ganim *g)
{
    for (;;) {
        int n = ganim_u8(g);
        if (g->err || n == 0) return 0;
        if (g->pos + n > g->len) { g->err = 1; return 0; }
        g->pos += n;
    }
}

/* LZW stream over image sub-blocks. Writes indices to dst[0..fw*fh). */
static int ganim_lzw(struct ganim *g, int min_code, uint8_t *dst, int total)
{
    int clear = 1 << min_code, eoi = clear + 1;
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4096];
    int next = eoi + 1, code_size = min_code + 1;
    int prev = -1, first = 0, outn = 0;
    uint32_t bits = 0;
    int nbits = 0, block_left = 0;
    (void)first;
    while (outn < total && !g->err) {
        while (nbits < code_size) {
            if (block_left == 0) {
                int n = ganim_u8(g);
                if (g->err || n == 0) return outn;
                if (g->pos + n > g->len) { g->err = 1; return outn; }
                block_left = n;
            }
            bits |= (uint32_t)g->d[g->pos++] << nbits;
            nbits += 8;
            block_left--;
        }
        int code = (int)(bits & ((1u << code_size) - 1));
        bits >>= code_size;
        nbits -= code_size;
        if (code == clear) {
            next = eoi + 1;
            code_size = min_code + 1;
            prev = -1;
            continue;
        }
        if (code == eoi) break;
        int incode = code;
        int sp = 0;
        if (code >= next) {
            if (prev < 0 || code > next) break;
            stack[sp++] = (uint8_t)first;
            code = prev;
        }
        int guard = 0;
        while (code >= clear && guard++ < 4096) {
            if (sp >= 4096) break;
            stack[sp++] = suffix[code];
            code = prefix[code];
        }
        if (sp >= 4096) break;
        stack[sp++] = (uint8_t)code;
        first = (uint8_t)code;
        while (sp > 0 && outn < total) dst[outn++] = stack[--sp];
        if (prev >= 0 && next < 4096) {
            prefix[next] = (uint16_t)prev;
            suffix[next] = (uint8_t)first;
            next++;
            if (next == (1 << code_size) && code_size < 12) code_size++;
        }
        prev = incode;
    }
    /* The pixel count is reached before the end-of-information code: drop the
     * rest of the current sub-block and its terminator so the frame parser
     * lands on the next block marker. */
    if (!g->err) {
        if (block_left > 0) {
            if (g->pos + block_left > g->len) g->err = 1;
            else g->pos += block_left;
        }
        if (!g->err) ganim_skip_sub(g);
    }
    return outn;
}

/* Decode a GIF file with one or more frames.
 * Returns the number of frames (0 on error), fills ow/oh (all frames share the
 * same size), offsets[0..nf-1] inside out, delays[0..nf-1] in centiseconds. */
static int gif_anim_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                           int mw, int mh, int *ow, int *oh, uint32_t *offsets,
                           uint8_t *delays, int maxframes)
{
    struct ganim gg = { data, len, 0, 0 };
    struct ganim *g = &gg;
    if (len < 13) return 0;
    if (!(data[0] == 'G' && data[1] == 'I' && data[2] == 'F')) return 0;
    if (mw < 8) mw = 8;
    if (mh < 8) mh = 8;
    if (mw > 480) mw = 480;
    if (mh > 300) mh = 300;
    g->pos = 6;
    int sw = ganim_u16(g), sh = ganim_u16(g);
    int packed = ganim_u8(g);
    ganim_u8(g);
    ganim_u8(g);
    if (sw < 1 || sh < 1 || sw > GANIM_SRC_MAX || sh > GANIM_SRC_MAX) return 0;
    uint8_t gct[256 * 3];
    int gct_n = 0;
    if (packed & 0x80) {
        gct_n = 1 << ((packed & 7) + 1);
        if (g->pos + gct_n * 3 > g->len) return 0;
        for (int i = 0; i < gct_n * 3; i++) gct[i] = data[g->pos + i];
        g->pos += gct_n * 3;
    }
    int dw = sw, dh = sh;
    if (dw > mw || dh > mh) {
        if (dw * mh > dh * mw) { dh = dh * mw / dw; dw = mw; }
        else { dw = dw * mh / dh; dh = mh; }
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if (dw * dh * 3 > outcap) return 0;
    int fsize = dw * dh * 3;
    static uint8_t idxbuf[4096];
    int nf = 0;
    int delay = 0, tr = -1, disposal = 0;
    int prev_disposal = 0, prev_fx = 0, prev_fy = 0, prev_fw = 0, prev_fh = 0;
    while (!g->err && g->pos < g->len && nf < maxframes) {
        int b = ganim_u8(g);
        if (g->err) break;
        if (b == 0x3B) break;
        if (b == 0x21) {
            int lab = ganim_u8(g);
            if (lab == 0xF9) {
                int sz = ganim_u8(g);
                if (sz >= 4) {
                    int fl = ganim_u8(g);
                    int dl = ganim_u16(g);
                    int ti = ganim_u8(g);
                    ganim_u8(g); /* terminator */
                    disposal = (fl >> 2) & 7;
                    delay = dl;
                    tr = (fl & 1) ? ti : -1;
                } else {
                    ganim_skip_sub(g);
                }
            } else {
                ganim_skip_sub(g);
            }
            continue;
        }
        if (b != 0x2C) break;
        int fx = ganim_u16(g), fy = ganim_u16(g);
        int fw = ganim_u16(g), fh = ganim_u16(g);
        int ip = ganim_u8(g);
        if (g->err || fw <= 0 || fh <= 0 || fw > GANIM_SRC_MAX || fh > GANIM_SRC_MAX) break;
        if (fw * fh > 4096) break;
        uint8_t lct[256 * 3];
        uint8_t *pal = gct;
        int pal_n = gct_n;
        if (ip & 0x80) {
            pal_n = 1 << ((ip & 7) + 1);
            if (g->pos + pal_n * 3 > g->len) break;
            for (int i = 0; i < pal_n * 3; i++) lct[i] = data[g->pos + i];
            g->pos += pal_n * 3;
            pal = lct;
        }
        int min_code = ganim_u8(g);
        if (min_code < 2 || min_code > 8) break;
        int total = fw * fh;
        int got = ganim_lzw(g, min_code, idxbuf, total);
        if (got <= 0) break;
        uint32_t off = (uint32_t)(nf * fsize);
        uint8_t *cur = out + off;
        if (nf == 0) {
            for (int i = 0; i < fsize; i++) cur[i] = 255;
        } else {
            uint32_t poff = (uint32_t)((nf - 1) * fsize);
            const uint8_t *prev = out + poff;
            for (int i = 0; i < fsize; i++) cur[i] = prev[i];
            if (prev_disposal == 2) {
                for (int y = prev_fy; y < prev_fy + prev_fh; y++) {
                    int ty = (int)((long long)y * dh / sh);
                    if (ty < 0 || ty >= dh) continue;
                    for (int x = prev_fx; x < prev_fx + prev_fw; x++) {
                        int tx = (int)((long long)x * dw / sw);
                        if (tx < 0 || tx >= dw) continue;
                        uint8_t *q = cur + ((unsigned long)ty * dw + tx) * 3;
                        q[0] = q[1] = q[2] = 255;
                    }
                }
            }
        }
        /* interlaced rows map to source row order */
        static uint16_t rowmap[GANIM_SRC_MAX];
        if (ip & 0x40) {
            int row = 0;
            for (int pass = 0; pass < 4; pass++) {
                int start = pass == 0 ? 0 : pass == 1 ? 4 : pass == 2 ? 2 : 1;
                int step = pass == 0 ? 8 : pass == 1 ? 8 : pass == 2 ? 4 : 2;
                for (int y = start; y < fh && row < fh; y += step) rowmap[row++] = (uint16_t)y;
            }
        } else {
            for (int y = 0; y < fh; y++) rowmap[y] = (uint16_t)y;
        }
        for (int row = 0; row < fh && row < got / fw; row++) {
            int src_y = (ip & 0x40) ? rowmap[row] : row;
            for (int col = 0; col < fw; col++) {
                int idx = idxbuf[row * fw + col];
                if (idx == tr) continue;
                int cx = fx + col, cy = fy + src_y;
                if (cx < 0 || cy < 0 || cx >= sw || cy >= sh) continue;
                int tx = (int)((long long)cx * dw / sw);
                int ty = (int)((long long)cy * dh / sh);
                if (tx < 0 || tx >= dw || ty < 0 || ty >= dh) continue;
                uint8_t *q = cur + ((unsigned long)ty * dw + tx) * 3;
                if (idx >= 0 && idx < pal_n) {
                    q[0] = pal[idx * 3];
                    q[1] = pal[idx * 3 + 1];
                    q[2] = pal[idx * 3 + 2];
                }
            }
        }
        offsets[nf] = off;
        delays[nf] = (uint8_t)(delay > 0 ? (delay > 200 ? 200 : delay) : 8);
        nf++;
        prev_disposal = disposal;
        prev_fx = fx; prev_fy = fy; prev_fw = fw; prev_fh = fh;
        delay = 0; tr = -1; disposal = 0;
    }
    if (nf <= 0) return 0;
    *ow = dw;
    *oh = dh;
    return nf;
}

#endif /* WINDCLONE_BROWSER_GIFANIM_H */
