/* Freestanding shims for h264bsd (no libc). */
#ifndef H264BSD_FREESTANDING_H
#define H264BSD_FREESTANDING_H

#include <stddef.h>

/* Provide malloc/free using a static bump allocator. */
#define H264BSD_HEAP_SIZE (4 * 1024 * 1024)
static unsigned char h264bsd_heap[H264BSD_HEAP_SIZE];
static unsigned long h264bsd_heap_pos = 0;

static void *malloc(size_t size) __attribute__((used));
static void *malloc(size_t size) {
    if (size == 0) return 0;
    /* align to 8 */
    size = (size + 7) & ~7UL;
    if (h264bsd_heap_pos + size > H264BSD_HEAP_SIZE) return 0;
    void *p = &h264bsd_heap[h264bsd_heap_pos];
    h264bsd_heap_pos += size;
    return p;
}

static void free(void *p) __attribute__((used));
static void free(void *p) { (void)p; /* bump allocator, no free */ }

static void *calloc(size_t n, size_t size) {
    size_t total = n * size;
    void *p = malloc(total);
    if (p) {
        unsigned char *q = p;
        for (size_t i = 0; i < total; i++) q[i] = 0;
    }
    return p;
}

static void *realloc(void *p, size_t size) { (void)p;
    /* Simplified: allocate new, don't copy (h264bsd doesn't use realloc) */
    return malloc(size);
}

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
