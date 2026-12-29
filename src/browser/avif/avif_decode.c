/* AVIF still-image decoder for the WindClone browser.
 *
 * The AV1 bitstream is decoded by dav1d 1.5.0 (BSD-2-Clause, VideoLAN), built
 * from vendor/dav1d as pure C, 8-bit, single-threaded. This file owns the
 * small ISOBMFF/AVIF container parser (ftyp/meta/pitm/iinf/iloc/idat), the
 * YUV -> RGB24 conversion with BT.601/BT.709/BT.2020 matrices, and the
 * freestanding allocator dav1d uses (a bump arena mapped on demand with
 * mmap, reset before each image).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stddef.h>
#include <stdint.h>

#include "dav1d/dav1d.h"
#include "dav1d/data.h"
#include "dav1d/picture.h"
#include "dav1d/headers.h"

#ifndef WC_AVIF_HOST
#include "wcuser.h"
#include "avif.h"
#else
#include <stdlib.h>
#include <string.h>
int wc_avif_decode(const unsigned char *file, int flen, unsigned char *out,
                   int outcap, int maxw, int maxh, int *ow, int *oh);
#endif

/* ---------- allocator for the freestanding build ---------- */
#ifndef WC_AVIF_HOST
/* 6 MiB virtual arena: only touched pages become physical RAM. dav1d frees
 * nothing in this build; the arena is reset before each decode and the
 * picture is copied to the caller's RGB buffer before that. */
#define AVIF_ARENA_BYTES (6u * 1024u * 1024u)
static unsigned char *avif_arena;
static unsigned long avif_arena_used;

static unsigned char *avif_bump(unsigned long n, unsigned long align)
{
    if (!avif_arena) {
        long r = wc_mmap(0, AVIF_ARENA_BYTES, WC_PROT_READ | WC_PROT_WRITE,
                         WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
        if (r < 0)
            return 0;
        avif_arena = (unsigned char *)r;
    }
    if (align < 16)
        align = 16;
    unsigned long off = (avif_arena_used + align - 1) & ~(align - 1);
    if (off > AVIF_ARENA_BYTES || n > AVIF_ARENA_BYTES - off)
        return 0;
    avif_arena_used = off + n;
    return avif_arena + off;
}

static void *wc_malloc_impl(unsigned long n)
{
    unsigned char *p = avif_bump(n + 16, 64);
    if (!p)
        return 0;
    *(unsigned long *)p = n;
    return p + 16;
}

void *wc_dav_malloc(size_t n) { return wc_malloc_impl((unsigned long)n); }
void wc_dav_free(void *p) { (void)p; }
void *wc_dav_calloc(size_t n, size_t sz)
{
    unsigned long total = (unsigned long)n * (unsigned long)sz;
    unsigned char *p = (unsigned char *)wc_malloc_impl(total);
    if (!p)
        return 0;
    for (unsigned long i = 0; i < total; i++)
        p[i] = 0;
    return p;
}
void *wc_dav_realloc(void *p, size_t n)
{
    if (!p)
        return wc_malloc_impl((unsigned long)n);
    unsigned long old = *(unsigned long *)((unsigned char *)p - 16);
    unsigned char *q = (unsigned char *)wc_malloc_impl((unsigned long)n);
    if (!q)
        return 0;
    unsigned long k = old < (unsigned long)n ? old : (unsigned long)n;
    for (unsigned long i = 0; i < k; i++)
        q[i] = ((unsigned char *)p)[i];
    return q;
}
void *wc_dav_aligned_alloc(size_t align, size_t size)
{
    if (align < 64)
        align = 64;
    unsigned char *p = avif_bump((unsigned long)size, (unsigned long)align);
    if (!p)
        return 0;
    return p;
}
void wc_dav_abort(void)
{
    wc_exit(134);
    for (;;) {}
}
long long llabs(long long v) { return v < 0 ? -v : v; }
#else
static void *wc_malloc_impl(unsigned long n) { return malloc(n); }
#endif

static void avif_noop_free(const uint8_t *buf, void *cookie)
{
    (void)buf;
    (void)cookie;
}

/* ---------- ISOBMFF container parser ---------- */
static uint32_t rd16(const unsigned char *p)
{
    return ((uint32_t)p[0] << 8) | p[1];
}
static uint32_t rd32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static uint64_t rd64(const unsigned char *p)
{
    return ((uint64_t)rd32(p) << 32) | rd32(p + 4);
}
static uint64_t rd_n(const unsigned char *p, int n)
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++)
        v = (v << 8) | p[i];
    return v;
}

/* Parse one box header at p[0..len). Returns payload offset/length and total
 * box size, or 0 if malformed. */
static int box_hdr(const unsigned char *p, int len, uint32_t *type,
                   int *payload, int *plen, int *total)
{
    if (len < 8)
        return 0;
    uint64_t sz = rd32(p);
    int hdr = 8;
    if (sz == 1) {
        if (len < 16)
            return 0;
        sz = rd64(p + 8);
        hdr = 16;
    } else if (sz == 0) {
        sz = (uint64_t)len;
    }
    if (sz < (uint64_t)hdr || sz > (uint64_t)len)
        return 0;
    *type = rd32(p + 4);
    *payload = hdr;
    *plen = (int)(sz - (uint64_t)hdr);
    *total = (int)sz;
    return 1;
}

#define BOXTYPE(a,b,c,d) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(uint32_t)(d))

struct avif_item {
    uint32_t id;
    char type[5];
    int have_type;
    unsigned base;
    int cm;
    int next;
    int last;
};

struct avif_extent {
    struct avif_item item;
    uint64_t off;
    uint64_t len;
    int next;
};

static struct avif_extent avif_ext[64];
static int avif_ext_count;

static int parse_iloc(const unsigned char *p, int plen)
{
    if (plen < 8)
        return 0;
    int version = p[0];
    int q = 4;
    int off_size = p[q] >> 4, len_size = p[q] & 15;
    q++;
    int base_size = p[q] >> 4;
    int idx_size = (version == 1 || version == 2) ? (p[q] & 15) : 0;
    q++;
    if (off_size > 8 || len_size > 8 || base_size > 8 || idx_size > 8)
        return 0;
    if (q + 2 > plen)
        return 0;
    uint32_t count;
    if (version < 2) {
        count = rd16(p + q);
        q += 2;
    } else {
        if (q + 4 > plen)
            return 0;
        count = rd32(p + q);
        q += 4;
    }
    if (count > 32)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t id;
        if (version < 2) {
            if (q + 2 > plen) return 0;
            id = rd16(p + q); q += 2;
        } else {
            if (q + 4 > plen) return 0;
            id = rd32(p + q); q += 4;
        }
        int cm = 0;
        if (version == 1 || version == 2) {
            if (q + 2 > plen) return 0;
            cm = p[q + 1] & 15;
            q += 2;
        }
        if (q + 2 + base_size + 2 > plen) return 0;
        q += 2; /* data_reference_index */
        uint64_t base = rd_n(p + q, base_size);
        q += base_size;
        uint32_t ec = rd16(p + q);
        q += 2;
        if (ec > 32) return 0;
        for (uint32_t e = 0; e < ec; e++) {
            if (q + idx_size + off_size + len_size > plen) return 0;
            q += idx_size;
            uint64_t off = rd_n(p + q, off_size);
            q += off_size;
            uint64_t elen = rd_n(p + q, len_size);
            q += len_size;
            if (avif_ext_count >= 64) return 0;
            struct avif_extent *x = &avif_ext[avif_ext_count++];
            x->item.id = id;
            x->item.base = (unsigned)base;
            x->item.cm = cm;
            x->off = off;
            x->len = elen;
        }
    }
    return 1;
}

struct avif_item avif_items[16];
int avif_item_count;

static struct avif_item *item_get(uint32_t id)
{
    for (int i = 0; i < avif_item_count; i++)
        if (avif_items[i].id == id)
            return &avif_items[i];
    if (avif_item_count >= 16)
        return 0;
    struct avif_item *it = &avif_items[avif_item_count++];
    for (int k = 0; k < (int)sizeof *it; k++)
        ((unsigned char *)it)[k] = 0;
    it->id = id;
    return it;
}

static void parse_iinf(const unsigned char *p, int plen)
{
    if (plen < 6)
        return;
    int version = p[0];
    int q = (version == 0) ? 6 : 8;
    while (q + 8 <= plen) {
        uint32_t type;
        int pay, paylen, total;
        if (!box_hdr(p + q, plen - q, &type, &pay, &paylen, &total))
            break;
        q += total;
        if (type != BOXTYPE('i','n','f','e'))
            continue;
        const unsigned char *b = p + q - total + pay;
        if (paylen < 8)
            continue;
        int v = b[0];
        uint32_t id = 0;
        const unsigned char *t = 0;
        if (v == 2) {
            id = rd16(b + 4);
            if (paylen < 12) continue;
            t = b + 8;
        } else if (v == 3) {
            if (paylen < 14) continue;
            id = rd32(b + 4);
            t = b + 10;
        } else {
            continue;
        }
        struct avif_item *it = item_get(id);
        if (!it)
            continue;
        it->type[0] = (char)t[0]; it->type[1] = (char)t[1];
        it->type[2] = (char)t[2]; it->type[3] = (char)t[3];
        it->type[4] = 0;
        it->have_type = 1;
    }
}

/* Decode a YUV picture from dav1d to RGB24, optionally downsampled so it fits
 * maxw x maxh. Returns 0 on success. */
static int avif_to_rgb(const Dav1dPicture *pic, unsigned char *out, int outcap,
                       int maxw, int maxh, int *ow, int *oh)
{
    int w = pic->p.w, h = pic->p.h;
    if (w <= 0 || h <= 0 || pic->p.bpc != 8)
        return -1;
    int layout = pic->p.layout;
    const Dav1dSequenceHeader *sh = pic->seq_hdr;
    int full = sh && sh->color_range;
    int mc = sh ? (int)sh->mtrx : 1;
    if (mc == DAV1D_MC_UNKNOWN || mc == DAV1D_MC_RESERVED)
        mc = DAV1D_MC_BT709;

    int dw = w, dh = h;
    if (maxw > 0 && dw > maxw) {
        dh = (int)(((long)dh * maxw + dw - 1) / dw);
        dw = maxw;
    }
    if (maxh > 0 && dh > maxh) {
        dw = (int)(((long)dw * maxh + dh - 1) / dh);
        dh = maxh;
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if ((long)dw * dh * 3 > outcap)
        return -1;

    const unsigned char *yp = (const unsigned char *)pic->data[0];
    const unsigned char *ub = layout == DAV1D_PIXEL_LAYOUT_I400 ? 0 : (const unsigned char *)pic->data[1];
    const unsigned char *vb = layout == DAV1D_PIXEL_LAYOUT_I400 ? 0 : (const unsigned char *)pic->data[2];
    long ys = (long)pic->stride[0], cs = (long)pic->stride[1];
    int sx = 1, sy = 1;
    if (layout == DAV1D_PIXEL_LAYOUT_I420) { sx = 2; sy = 2; }
    else if (layout == DAV1D_PIXEL_LAYOUT_I422) { sx = 2; sy = 1; }

    /* Matrix coefficients (kr, kb) in Q15. */
    long kr = 2126, kb = 722;
    if (mc == DAV1D_MC_BT709) { kr = 2126; kb = 722; }
    else if (mc == DAV1D_MC_BT470BG || mc == DAV1D_MC_BT601) { kr = 2990; kb = 1140; }
    else if (mc == DAV1D_MC_BT2020_NCL || mc == DAV1D_MC_BT2020_CL) { kr = 2627; kb = 593; }
    else if (mc == DAV1D_MC_FCC) { kr = 3000; kb = 1100; }
    else if (mc == DAV1D_MC_SMPTE240) { kr = 2120; kb = 870; }
    long kg = 10000 - kr - kb;
    if (kg <= 0) { kr = 2126; kb = 722; kg = 7152; }

    for (int y = 0; y < dh; y++) {
        int sy0 = (int)(((long)y * h) / dh);
        const unsigned char *yr = yp + sy0 * ys;
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)(((long)x * w) / dw);
            long Y = yr[sx0];
            long R, G, B;
            if (layout == DAV1D_PIXEL_LAYOUT_I400) {
                R = G = B = Y;
            } else if (mc == DAV1D_MC_IDENTITY && layout == DAV1D_PIXEL_LAYOUT_I444) {
                R = vb[y * cs + x];
                G = Y;
                B = ub[y * cs + x];
            } else {
                int cx = sx0 / sx, cy = sy0 / sy;
                long Cb = ub[cy * cs + cx];
                long Cr = vb[cy * cs + cx];
                long yv, cb, cr;
                if (full) {
                    yv = Y;
                    cb = Cb - 128;
                    cr = Cr - 128;
                } else {
                    yv = ((Y - 16) * 255 * 1000 + 109500) / 219000;
                    cb = ((Cb - 128) * 255 * 1000 + 112000) / 224000;
                    cr = ((Cr - 128) * 255 * 1000 + 112000) / 224000;
                }
                /* R = Y + 2(1-kr)Cr; B = Y + 2(1-kb)Cb;
                 * G = Y - (2kb(1-kb)/kg)Cb - (2kr(1-kr)/kg)Cr */
                long crr = (2 * (10000 - kr) * cr + (cr >= 0 ? 500 : -500)) / 10000;
                long cbb = (2 * (10000 - kb) * cb + (cb >= 0 ? 500 : -500)) / 10000;
                long cgr = (2 * kr * (10000 - kr) * cr + (cr >= 0 ? 5000000 : -5000000)) / (10000 * kg);
                long cgb = (2 * kb * (10000 - kb) * cb + (cb >= 0 ? 5000000 : -5000000)) / (10000 * kg);
                R = yv + crr;
                B = yv + cbb;
                G = yv - cgr - cgb;
            }
            if (R < 0) R = 0; else if (R > 255) R = 255;
            if (G < 0) G = 0; else if (G > 255) G = 255;
            if (B < 0) B = 0; else if (B > 255) B = 255;
            unsigned char *o = out + ((long)y * dw + x) * 3;
            o[0] = (unsigned char)R;
            o[1] = (unsigned char)G;
            o[2] = (unsigned char)B;
        }
    }
    *ow = dw;
    *oh = dh;
    return 0;
}

int wc_avif_decode(const unsigned char *file, int flen, unsigned char *out,
                   int outcap, int maxw, int maxh, int *ow, int *oh)
{
    if (!file || flen < 16 || !out || !ow || !oh)
        return -1;
    *ow = 0;
    *oh = 0;
#ifndef WC_AVIF_HOST
    if (avif_arena)
        avif_arena_used = 0;
#endif
    avif_ext_count = 0;
    avif_item_count = 0;

    int have_ftyp = 0, meta_pay = -1, meta_len = 0, idat_abs = -1, idat_len = 0;
    uint32_t primary = 0;
    int have_pitm = 0;

    int q = 0;
    while (q + 8 <= flen) {
        uint32_t type;
        int pay, paylen, total;
        if (!box_hdr(file + q, flen - q, &type, &pay, &paylen, &total))
            break;
        if (type == BOXTYPE('f','t','y','p')) {
            const unsigned char *b = file + q + pay;
            if (paylen >= 4) {
                for (int k = 0; k + 4 <= paylen && k < 64; k += 4) {
                    uint32_t br = rd32(b + k);
                    if (br == BOXTYPE('a','v','i','f') || br == BOXTYPE('a','v','i','s'))
                        have_ftyp = 1;
                }
            }
        } else if (type == BOXTYPE('m','e','t','a')) {
            meta_pay = q + pay;
            meta_len = paylen;
        } else if (type == BOXTYPE('i','d','a','t')) {
            idat_abs = q + pay;
            idat_len = paylen;
        }
        q += total;
    }
    if (!have_ftyp || meta_pay < 0 || meta_len < 8)
        return -1;

    const unsigned char *meta = file + meta_pay;
    int r = 4; /* meta is a FullBox */
    while (r + 8 <= meta_len) {
        uint32_t type;
        int pay, paylen, total;
        if (!box_hdr(meta + r, meta_len - r, &type, &pay, &paylen, &total))
            break;
        const unsigned char *b = meta + r + pay;
        if (type == BOXTYPE('p','i','t','m')) {
            if (paylen >= 6) {
                int v = b[0];
                primary = (v == 0) ? rd16(b + 4) : rd32(b + 4);
                have_pitm = 1;
            }
        } else if (type == BOXTYPE('i','i','n','f')) {
            parse_iinf(b, paylen);
        } else if (type == BOXTYPE('i','l','o','c')) {
            if (!parse_iloc(b, paylen))
                return -1;
        } else if (type == BOXTYPE('i','d','a','t')) {
            idat_abs = meta_pay + r + pay;
            idat_len = paylen;
        }
        r += total;
    }
    if (!have_pitm) {
        for (int i = 0; i < avif_item_count; i++) {
            if (avif_items[i].have_type &&
                avif_items[i].type[0] == 'a' && avif_items[i].type[1] == 'v' &&
                avif_items[i].type[2] == '0' && avif_items[i].type[3] == '1') {
                primary = avif_items[i].id;
                break;
            }
        }
    }
    struct avif_item *main_item = 0;
    for (int i = 0; i < avif_item_count; i++) {
        if (avif_items[i].id == primary) {
            main_item = &avif_items[i];
            break;
        }
    }
    if (!main_item || !main_item->have_type ||
        main_item->type[0] != 'a' || main_item->type[1] != 'v' ||
        main_item->type[2] != '0' || main_item->type[3] != '1')
        return -1;

    /* Collect extents for the primary item. */
    uint64_t total = 0;
    for (int i = 0; i < avif_ext_count; i++) {
        struct avif_extent *x = &avif_ext[i];
        if (x->item.id != primary)
            continue;
        uint64_t len = x->len;
        if (len == 0)
            len = (uint64_t)flen;
        if (len > (uint64_t)flen)
            return -1;
        if (x->item.cm == 0) {
            uint64_t o = (uint64_t)x->item.base + x->off;
            if (o > (uint64_t)flen || len > (uint64_t)flen - o)
                return -1;
        } else if (x->item.cm == 1) {
            if (idat_abs < 0)
                return -1;
            uint64_t o = (uint64_t)x->item.base + x->off;
            if (o > (uint64_t)idat_len || len > (uint64_t)idat_len - o)
                return -1;
        } else {
            return -1;
        }
        total += len;
        if (total > 8u * 1024u * 1024u)
            return -1;
    }
    if (total == 0)
        return -1;

    unsigned char *bitstream = (unsigned char *)wc_malloc_impl((unsigned long)total);
    if (!bitstream)
        return -1;
    uint64_t pos = 0;
    for (int i = 0; i < avif_ext_count; i++) {
        struct avif_extent *x = &avif_ext[i];
        if (x->item.id != primary)
            continue;
        uint64_t len = x->len ? x->len : (uint64_t)flen;
        const unsigned char *src;
        if (x->item.cm == 0)
            src = file + (uint64_t)x->item.base + x->off;
        else
            src = file + idat_abs + (uint64_t)x->item.base + x->off;
        for (uint64_t k = 0; k < len; k++)
            bitstream[pos + k] = src[k];
        pos += len;
    }

    Dav1dSettings st;
    dav1d_default_settings(&st);
    st.n_threads = 1;
    st.max_frame_delay = 1;
    st.apply_grain = 0;
    st.frame_size_limit = 4096u * 4096u;
    Dav1dContext *ctx = 0;
    if (dav1d_open(&ctx, &st) < 0)
        return -1;

    Dav1dData din;
    for (int k = 0; k < (int)sizeof din; k++)
        ((unsigned char *)&din)[k] = 0;
    if (dav1d_data_wrap(&din, bitstream, (size_t)total, avif_noop_free, 0) < 0) {
        dav1d_close(&ctx);
        return -1;
    }
    int sent = dav1d_send_data(ctx, &din);
    if (sent < 0 && sent != DAV1D_ERR(EAGAIN)) {
        dav1d_data_unref(&din);
        dav1d_close(&ctx);
        return -1;
    }
    Dav1dPicture pic;
    for (int k = 0; k < (int)sizeof pic; k++)
        ((unsigned char *)&pic)[k] = 0;
    int got = 0;
    for (int tries = 0; tries < 4; tries++) {
        int g = dav1d_get_picture(ctx, &pic);
        if (g < 0)
            break;
        if (!got) {
            got = 1;
            break;
        }
        dav1d_picture_unref(&pic);
    }
    dav1d_data_unref(&din);
    if (!got) {
        dav1d_close(&ctx);
        return -1;
    }
    int rc = avif_to_rgb(&pic, out, outcap, maxw, maxh, ow, oh);
    dav1d_picture_unref(&pic);
    dav1d_close(&ctx);
    return rc ? -1 : 0;
}
