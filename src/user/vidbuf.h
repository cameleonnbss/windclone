/* WindClone — bounded file reader (ring buffer + cached header) for vidplay.
 *
 * Replaces the old `file[VIDEO_FILE_MAX]` absolute-offset array. Parsers and
 * decoders read bytes through vb_byte()/vb_peek()/vb_ptr() using ABSOLUTE
 * file offsets; the reader keeps a cached header (first HDR bytes) plus a
 * sliding window (ring) over the tail, and drops bytes already consumed.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef VIDBUF_H
#define VIDBUF_H

#include "wcbig.h"

#ifndef VIDBUF_HDR_CAP
#define VIDBUF_HDR_CAP   (1 << 22)   /* 4 MiB cached header (full file)   */
#endif
#ifndef VIDBUF_RING_CAP
#define VIDBUF_RING_CAP  (1 << 19)   /* 512 KiB sliding window            */
#endif

static char    *vb_hdr;
static unsigned long vb_hdr_len;
static char    *vb_ring;
static int      vb_ok;
static unsigned long vb_ring_base;   /* absolute offset of vb_ring[0]      */
static unsigned long vb_ring_len;    /* bytes currently in ring            */
static unsigned long vb_total;       /* total bytes appended (= flen)      */
static unsigned long vb_drop;        /* bytes dropped from front           */

static void vb_init(void)
{
    if (!vb_hdr)
        vb_hdr = (char *)wc_big_alloc((void **)(void *)&vb_hdr, VIDBUF_HDR_CAP);
    if (!vb_ring)
        vb_ring = (char *)wc_big_alloc((void **)(void *)&vb_ring, VIDBUF_RING_CAP);
    vb_ok = vb_hdr && vb_ring;
    vb_hdr_len = 0;
    vb_ring_base = 0;
    vb_ring_len = 0;
    vb_total = 0;
    vb_drop = 0;
}

static void vb_append(const void *data, unsigned long n)
{
    if (!vb_ok) return;
    const unsigned char *p = (const unsigned char *)data;
    unsigned long i;
    for (i = 0; i < n; i++) {
        unsigned long off = vb_total + i;
        if (off < VIDBUF_HDR_CAP) {
            vb_hdr[off] = (char)p[i];
            if (off + 1 > vb_hdr_len) vb_hdr_len = off + 1;
        } else {
            unsigned long ridx = (off - vb_ring_base) % VIDBUF_RING_CAP;
            /* make sure ring_base tracks: if ring empty, set base */
            if (vb_ring_len == 0 && vb_ring_base == 0 && off >= VIDBUF_HDR_CAP) {
                vb_ring_base = off;
            }
            /* if offset before ring_base (already dropped), skip */
            if (off < vb_ring_base) continue;
            /* grow ring_base window if needed */
            while (off >= vb_ring_base + VIDBUF_RING_CAP) {
                vb_ring_base += VIDBUF_RING_CAP / 2;
                vb_ring_len = 0;
            }
            ridx = (off - vb_ring_base) % VIDBUF_RING_CAP;
            vb_ring[ridx] = (char)p[i];
            if (off - vb_ring_base + 1 > vb_ring_len)
                vb_ring_len = off - vb_ring_base + 1;
        }
    }
    vb_total += n;
}

static int vb_byte_valid(unsigned long off)
{
    if (!vb_ok || off >= vb_total) return 0;
    if (off < vb_hdr_len) return 1;
    if (off < vb_ring_base) return 0; /* dropped */
    if (off >= vb_ring_base + vb_ring_len) return 0;
    return 1;
}

static unsigned char vb_byte(unsigned long off)
{
    if (off < vb_hdr_len) return (unsigned char)vb_hdr[off];
    unsigned long ridx = (off - vb_ring_base) % VIDBUF_RING_CAP;
    return (unsigned char)vb_ring[ridx];
}

static unsigned long vb_peek(unsigned long off, void *dst, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    unsigned long got = 0;
    while (got < n && vb_byte_valid(off + got)) {
        d[got] = vb_byte(off + got);
        got++;
    }
    return got;
}

/* Return a direct pointer only if [off, off+n) is contiguous in hdr or ring
 * without wrap; otherwise NULL (caller must use vb_peek into a temp buffer). */
static const unsigned char *vb_ptr(unsigned long off, unsigned long n)
{
    if (off + n > vb_total) return 0;
    if (off + n <= vb_hdr_len) return (const unsigned char *)vb_hdr + off;
    if (off < vb_ring_base) return 0; /* dropped / spans */
    if (off + n > vb_ring_base + vb_ring_len) return 0;
    unsigned long r0 = off - vb_ring_base;
    if (r0 + n > VIDBUF_RING_CAP) return 0; /* wraps */
    return (const unsigned char *)vb_ring + r0;
}

static unsigned long __attribute__((unused)) vb_len(void) { return vb_total; }

/* Drop bytes up to `upto` (exclusive) from the front of the window. */
static void __attribute__((unused)) vb_consume(unsigned long upto)
{
    if (upto <= vb_drop) return;
    if (upto > vb_total) upto = vb_total;
    vb_drop = upto;
    if (upto > vb_ring_base) {
        unsigned long newbase = upto;
        /* align */
        if (newbase < vb_ring_base + vb_ring_len) {
            /* keep overlap */
        }
        vb_ring_base = newbase;
        if (vb_ring_base > vb_total) vb_ring_base = vb_total;
        vb_ring_len = (vb_total > vb_ring_base) ? (vb_total - vb_ring_base) : 0;
        if (vb_ring_len > VIDBUF_RING_CAP) vb_ring_len = VIDBUF_RING_CAP;
    }
}

#endif
