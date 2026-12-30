/* Freestanding shims for h264bsd (no libc). */
#ifndef H264BSD_FREESTANDING_H
#define H264BSD_FREESTANDING_H

#include <stddef.h>

/* Provide malloc/free using a static heap with a free list so buffers reused
 * across decoded frames do not exhaust the heap. */
#define H264BSD_HEAP_SIZE (4 * 1024 * 1024)
#ifdef WC_BIG_VIDEO
static unsigned char *h264bsd_heap;
#else
static unsigned char h264bsd_heap[H264BSD_HEAP_SIZE];
#endif
static unsigned long h264bsd_heap_pos = 0;
struct h264bsd_blk { unsigned long size; struct h264bsd_blk *next; };
static struct h264bsd_blk *h264bsd_free_list = 0;
static unsigned long h264bsd_malloc_fails = 0;

static void *malloc(size_t size) __attribute__((used));
static void *malloc(size_t size) {
    if (size == 0) return 0;
    size = (size + 7) & ~7UL;
    struct h264bsd_blk **pp = &h264bsd_free_list;
    while (*pp) {
        struct h264bsd_blk *b = *pp;
        if (b->size >= size) {
            if (b->size >= size + sizeof(struct h264bsd_blk) + 8) {
                struct h264bsd_blk *rest =
                    (struct h264bsd_blk *)((unsigned char *)(b + 1) + size);
                rest->size = b->size - size - sizeof(struct h264bsd_blk);
                rest->next = b->next;
                *pp = rest;
                b->size = size;
            } else {
                *pp = b->next;
            }
            return (void *)(b + 1);
        }
        pp = &b->next;
    }
    unsigned long need = sizeof(struct h264bsd_blk) + size;
#ifdef WC_BIG_VIDEO
    if (!h264bsd_heap)
        h264bsd_heap = (unsigned char *)wc_big_alloc((void **)&h264bsd_heap,
                                                     H264BSD_HEAP_SIZE);
    if (!h264bsd_heap) { h264bsd_malloc_fails++; return 0; }
#endif
    if (h264bsd_heap_pos + need > H264BSD_HEAP_SIZE) { h264bsd_malloc_fails++; return 0; }
    struct h264bsd_blk *b =
        (struct h264bsd_blk *)(void *)(h264bsd_heap + h264bsd_heap_pos);
    b->size = size;
    b->next = 0;
    h264bsd_heap_pos += need;
    return (void *)(b + 1);
}

static void free(void *p) __attribute__((used));
static void free(void *p) {
    if (!p) return;
    struct h264bsd_blk *b = ((struct h264bsd_blk *)p) - 1;
    b->next = h264bsd_free_list;
    h264bsd_free_list = b;
}

static void *calloc(size_t n, size_t size) {
    size_t total = n * size;
    void *p = malloc(total);
    if (p) {
        unsigned char *q = p;
        for (size_t i = 0; i < total; i++) q[i] = 0;
    }
    return p;
}

static void *realloc(void *p, size_t size) { (void)p; return malloc(size); }

/* memcpy/memset/memmove as manual implementations */
static void *memcpy(void *dst, const void *src, size_t n) __attribute__((used));
static void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    /* Copy in 4-byte chunks when aligned */
    if (((unsigned long)d & 3) == 0 && ((unsigned long)s & 3) == 0) {
        unsigned int *di = (unsigned int *)d;
        const unsigned int *si = (const unsigned int *)s;
        size_t nw = n / 4;
        for (size_t i = 0; i < nw; i++) di[i] = si[i];
        d += nw * 4; s += nw * 4; n -= nw * 4;
    }
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

static void *memset(void *dst, int c, size_t n) __attribute__((used));
static void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    unsigned int ci = (unsigned char)c;
    ci |= ci << 8; ci |= ci << 16;
    if (((unsigned long)d & 3) == 0) {
        unsigned int *di = (unsigned int *)d;
        size_t nw = n / 4;
        for (size_t i = 0; i < nw; i++) di[i] = ci;
        d += nw * 4; n -= nw * 4;
    }
    for (size_t i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

static void *memmove(void *dst, const void *src, size_t n) __attribute__((used));
static void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        if (((unsigned long)d & 3) == 0 && ((unsigned long)s & 3) == 0) {
            unsigned int *di = (unsigned int *)d;
            const unsigned int *si = (const unsigned int *)s;
            size_t nw = n / 4;
            for (size_t i = 0; i < nw; i++) di[i] = si[i];
            d += nw * 4; s += nw * 4; n -= nw * 4;
        }
        for (size_t i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; i--) d[i-1] = s[i-1];
    }
    return dst;
}

/* printf stub */
static int printf(const char *fmt, ...) { (void)fmt; return 0; }
static int fprintf(void *f, const char *fmt, ...) { (void)f; (void)fmt; return 0; }
static int __attribute__((unused)) sprintf(char *buf, const char *fmt, ...) { (void)buf; (void)fmt; return 0; }

#endif
