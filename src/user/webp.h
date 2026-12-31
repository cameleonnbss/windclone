/* WindClone — WebP images for /bin/browser and the image surfaces.
 *
 * WebP containers (RIFF/WEBP) carry a VP8 lossy or VP8L lossless bitstream.
 * The decoder is simplewebp (BSD-3-Clause, Google Inc. + Miku AuahDark),
 * vendored in vendor/simplewebp/simplewebp.h; this header gives it a static
 * bump arena (no libc malloc in WindClone) and the same interface as
 * png_decode(): RGB24 output, aspect-preserving downscale to maxw x maxh.
 *
 * SPDX-License-Identifier: MIT (WindClone glue); simplewebp: BSD-3-Clause.
 */
#ifndef WINDCLONE_WEBP_H
#define WINDCLONE_WEBP_H

#include <stddef.h>
#include <stdint.h>
#include "wcbig.h"

#define SIMPLEWEBP_DISABLE_STDIO
#define SIMPLEWEBP_NO_STDLIB
#define SIMPLEWEBP_NO_DEFAULT_ALLOC
#define NDEBUG
/* The kernel headers declare memcpy/memset/memcmp globally and the media
 * code in browser.c defines its own static copies; simplewebp gets private
 * helpers so the two never meet. */
static void *swebp_memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = (unsigned char *)d;
    const unsigned char *sp = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) dp[i] = sp[i];
    return d;
}
static void *swebp_memset(void *d, int c, size_t n)
{
    unsigned char *dp = (unsigned char *)d;
    for (size_t i = 0; i < n; i++) dp[i] = (unsigned char)c;
    return d;
}
static int swebp_memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    return 0;
}
static int swebp_abs(int x) { return x < 0 ? -x : x; }
#define memcpy swebp_memcpy
#define memset swebp_memset
#define memcmp swebp_memcmp
#define abs swebp_abs
#define SIMPLEWEBP_IMPLEMENTATION
#include "../../vendor/simplewebp/simplewebp.h"
#undef memcpy
#undef memset
#undef memcmp
#undef abs

/* 6 MiB, mapped on demand with mmap: the arena only costs the pages a
 * decoded picture actually touches, and does not grow the ELF image.
 * 960x600 (srcset picks it on Wikipedia) needs ~3.3 MiB for the decoder
 * plus 1.7 MiB for the RGB24 copy, so 4 MiB was too tight. */
#define WEBP_ARENA (6u * 1024u * 1024u)
static uint8_t *webp_arena;
static size_t webp_arena_used;
static int webp_arena_mapped;

static void *webp_arena_alloc(size_t n)
{
    n = (n + 15u) & ~(size_t)15u;
    if (n < 16u)
        n = 16u;
    if (!webp_arena) {
        webp_arena = (uint8_t *)wc_big_alloc((void **)(void *)&webp_arena, WEBP_ARENA);
        if (!webp_arena)
            return NULL;
        webp_arena_mapped = 1;
    } else if (!webp_arena_mapped) {
        void *p = wc_mmap(webp_arena, WEBP_ARENA, WC_PROT_READ | WC_PROT_WRITE,
                          WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED, -1, 0);
        if (p == WC_MAP_FAILED || (long)p < 0)
            return NULL;
        webp_arena_mapped = 1;
    }
    if (webp_arena_used + n > WEBP_ARENA)
        return NULL;
    void *p = webp_arena + webp_arena_used;
    webp_arena_used += n;
    return p;
}

static void *webp_alloc_cb(void *userdata, size_t n)
{
    (void)userdata;
    return webp_arena_alloc(n);
}

static void webp_free_cb(void *userdata, void *p)
{
    (void)userdata;
    (void)p;   /* bump arena: reset at the start of the next decode */
}

static int webp_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                       int maxw, int maxh, int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (data == NULL || out == NULL || len < 12)
        return JPEG_ERR_FORMAT;
    if (data[0] != 'R' || data[1] != 'I' || data[2] != 'F' || data[3] != 'F' ||
        data[8] != 'W' || data[9] != 'E' || data[10] != 'B' || data[11] != 'P')
        return JPEG_ERR_FORMAT;
    webp_arena_used = 0;
    simplewebp_allocator al = { webp_alloc_cb, webp_free_cb, 0 };
    simplewebp *w = NULL;
    simplewebp_error e = simplewebp_load_from_memory((void *)(uintptr_t)data,
                                                     (size_t)len, &al, &w);
    if (e != SIMPLEWEBP_NO_ERROR || w == NULL) {
        if (w) simplewebp_unload(w);
        return e == SIMPLEWEBP_ALLOC_ERROR ? JPEG_ERR_BIG : JPEG_ERR_FORMAT;
    }
    size_t sw = 0, sh = 0;
    simplewebp_get_dimensions(w, &sw, &sh);
    if (sw == 0 || sh == 0 || sw > 1600 || sh > 1200 ||
        sw * sh > (size_t)WEBP_ARENA / 4u) {
        simplewebp_unload(w);
        return JPEG_ERR_BIG;
    }
    uint8_t *tmp = (uint8_t *)webp_arena_alloc(sw * sh * 3u);
    if (!tmp) {
        simplewebp_unload(w);
        return JPEG_ERR_BIG;
    }
    e = simplewebp_decode24(w, tmp, NULL);
    simplewebp_unload(w);
    if (e != SIMPLEWEBP_NO_ERROR)
        return JPEG_ERR_FORMAT;

    int dw = (int)sw, dh = (int)sh;
    if (maxw < 1) maxw = JPEG_MAX_W;
    if (maxh < 1) maxh = JPEG_MAX_H;
    if (dw > maxw || dh > maxh) {
        if ((long long)dw * maxh >= (long long)dh * maxw) {
            dh = (int)((long long)dh * maxw / dw);
            dw = maxw;
        } else {
            dw = (int)((long long)dw * maxh / dh);
            dh = maxh;
        }
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if ((long long)outcap < (long long)dw * dh * 3)
        return JPEG_ERR_BIG;
    if (dw == (int)sw && dh == (int)sh) {
        for (unsigned long i = 0; i < (unsigned long)dw * (unsigned long)dh * 3UL; i++)
            out[i] = tmp[i];
    } else {
        for (int y = 0; y < dh; y++) {
            int sy = (int)(((long long)y * sh) / dh);
            const uint8_t *srow = tmp + (unsigned long)sy * sw * 3UL;
            uint8_t *drow = out + (unsigned long)y * (unsigned long)dw * 3UL;
            for (int x = 0; x < dw; x++) {
                int sx = (int)(((long long)x * sw) / dw);
                drow[x * 3 + 0] = srow[sx * 3 + 0];
                drow[x * 3 + 1] = srow[sx * 3 + 1];
                drow[x * 3 + 2] = srow[sx * 3 + 2];
            }
        }
    }
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    /* Free the 6 MiB decoder arena after copying RGB24 out: keeping it mapped
     * ate the PMM frames needed by the next page rebuild on the 32 MiB rootfs. */
    if (webp_arena && webp_arena_mapped) {
        wc_munmap(webp_arena, WEBP_ARENA);
        webp_arena_mapped = 0;
    }
    webp_arena_used = 0;
    return JPEG_OK;
}

#endif
