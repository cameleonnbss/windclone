/* WindClone — freestanding libc subset and arena for gumbo-parser (Apache-2.0).
 * The parser only needs malloc/free and a few string helpers; the arena is
 * reset after each parsed page, so no allocator metadata is required. */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include "gumbo_port.h"
#include "wcbig.h"
#include "wcuser.h"

/* Big real pages need several MiB: the Wikipedia article Windows 11
 * (400 Kio of HTML) uses 4,645,920 bytes of arena with this bump allocator.
 * The arena is only touched as gumbo allocates, and reset before each page. */
#define WC_GUMBO_ARENA (12 * 1024 * 1024)
static unsigned char *arena;
static size_t arena_used;
static int arena_mapped;

void wc_gumbo_reset(void) { arena_used = 0; }

size_t wc_gumbo_used(void) { return arena_used; }

/* Release the parser arena once the DOM is copied out: on the 0.1.817
 * rootfs the low free frame pool is only 32 MiB, and keeping the 4.6 MiB
 * Wikipedia arena mapped during layout/CSS/images exhausts PMM. */
void wc_gumbo_release(void)
{
    if (arena && arena_mapped) wc_munmap(arena, WC_GUMBO_ARENA);
    arena_mapped = 0;
    arena_used = 0;
}

void *wc_gumbo_alloc(void *ud, size_t size)
{
    (void)ud;
    size = (size + 15u) & ~(size_t)15u;
    if (size == 0) size = 16;
    if (!arena) {
        arena = (unsigned char *)wc_big_alloc((void **)(void *)&arena, WC_GUMBO_ARENA);
        if (!arena) return 0;
        arena_mapped = 1;
    } else if (!arena_mapped) {
        /* The per-process mmap window is 128 MiB and mmap_next never rewinds:
         * re-map the same address with MAP_FIXED instead of allocating a new
         * range on every page parse. */
        void *p = wc_mmap(arena, WC_GUMBO_ARENA, WC_PROT_READ | WC_PROT_WRITE,
                          WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED, -1, 0);
        if (p == WC_MAP_FAILED || (long)p < 0) { arena = 0; return 0; }
        arena_mapped = 1;
    }
    if (arena_used + size > WC_GUMBO_ARENA) return 0;
    void *p = arena + arena_used;
    arena_used += size;
    return p;
}

void wc_gumbo_free(void *ud, void *ptr) { (void)ud; (void)ptr; }

void *malloc(size_t n) { return wc_gumbo_alloc(0, n); }
void *calloc(size_t n, size_t sz)
{
    size_t total = n * sz;
    void *p = wc_gumbo_alloc(0, total);
    if (!p) return 0;
    unsigned char *b = (unsigned char *)p;
    for (size_t i = 0; i < total; i++) b[i] = 0;
    return p;
}
void *realloc(void *p, size_t n)
{
    if (!p) return wc_gumbo_alloc(0, n);
    void *q = wc_gumbo_alloc(0, n);
    if (!q) return 0;
    /* Old block size is unknown here; copy at most n bytes. Gumbo's vectors
     * do their own allocate+copy, so this path is only a safety net. */
    unsigned char *d = (unsigned char *)q, *s = (unsigned char *)p;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return q;
}
void free(void *p) { (void)p; }
void abort(void) { for (;;) { } }

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++) != 0) { }
    return r;
}
static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int strcasecmp(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}
int strncasecmp(const char *a, const char *b, size_t n)
{
    while (n && *a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; n--; }
    return n ? lower((unsigned char)*a) - lower((unsigned char)*b) : 0;
}
int printf(const char *fmt, ...) { (void)fmt; return 0; }
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
    (void)fmt; (void)ap;
    if (n) buf[0] = 0;
    return 0;
}
