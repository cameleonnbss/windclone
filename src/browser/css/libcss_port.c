/* WindClone — freestanding platform glue for NetSurf libcss, libparserutils
 * and libwapcaplet (MIT).  The arena is a 16 MiB anonymous mmap region with a
 * real first-fit allocator (free list, coalescing) instead of the old bump
 * pointer whose free() was a no-op: libcss allocates and frees temporary
 * selector/property blocks for every element, and reclaiming them keeps the
 * peak for a 5 000-node page far below the arena.  The mapping replaces the
 * former static 4.5 MiB BSS array, so the bridge can select every node of the
 * DOM (GD_MAX = 12 288) without competing with the 64 MiB ELF image ceiling. */
#include <stddef.h>
#include <stdint.h>
#include "wcuser.h"
#include "libcss_port.h"

#define WC_LCSS_ARENA (16u * 1024u * 1024u)
#define LCSS_HDR 32u
#define LCSS_FOOT 4u
#define LCSS_MIN 48u

typedef struct lcss_blk {
    uint32_t size;            /* total block bytes: header + payload + footer */
    uint32_t free;            /* 1 when the block is on the free list        */
    struct lcss_blk *next;    /* next free block                             */
    struct lcss_blk **pprev;  /* link that points to this free block         */
    uint64_t pad;
} lcss_blk;
_Static_assert(sizeof(lcss_blk) == LCSS_HDR, "libcss block header size");

static unsigned char *lcss_arena;
static size_t lcss_arena_size;
static lcss_blk *lcss_free;
static size_t lcss_live, lcss_peak;
static int lcss_map_tried, lcss_map_ok;

static uint32_t lcss_align(size_t n) { return (uint32_t)((n + 15u) & ~(size_t)15u); }
static uint32_t *lcss_footer(lcss_blk *b)
{
    return (uint32_t *)(void *)((unsigned char *)b + b->size - LCSS_FOOT);
}
static void lcss_fl_remove(lcss_blk *b)
{
    *b->pprev = b->next;
    if (b->next) b->next->pprev = b->pprev;
    b->next = 0;
    b->pprev = 0;
}
static void lcss_fl_add(lcss_blk *b)
{
    b->next = lcss_free;
    b->pprev = &lcss_free;
    if (lcss_free) lcss_free->pprev = &b->next;
    lcss_free = b;
}

static void lcss_arena_init(void)
{
    if (lcss_map_ok) return;
    lcss_map_tried = 1;
    void *p;
    if (lcss_arena)
        p = wc_mmap(lcss_arena, WC_LCSS_ARENA, WC_PROT_READ | WC_PROT_WRITE,
                    WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED, -1, 0);
    else
        p = wc_mmap(0, WC_LCSS_ARENA, WC_PROT_READ | WC_PROT_WRITE,
                    WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == 0 || p == WC_MAP_FAILED || (long)p < 0) return;
    lcss_arena = (unsigned char *)p;
    lcss_arena_size = WC_LCSS_ARENA;
    lcss_map_ok = 1;
}

void wc_lcss_reset(void)
{
    lcss_arena_init();
    lcss_live = 0;
    lcss_peak = 0;
    lcss_free = 0;
    if (!lcss_map_ok) return;
    lcss_blk *b = (lcss_blk *)(void *)lcss_arena;
    b->size = (uint32_t)lcss_arena_size;
    b->free = 1;
    b->next = 0;
    b->pprev = &lcss_free;
    b->pad = 0;
    *lcss_footer(b) = b->size;
    lcss_free = b;
}

size_t wc_lcss_used(void) { return lcss_peak; }

void *wc_lcss_malloc(size_t n)
{
    if (n == 0) n = 1;
    if (n > 0x7fffffffUL) return 0;
    uint32_t need = lcss_align((size_t)LCSS_HDR + n + LCSS_FOOT);
    if (need < LCSS_MIN) need = LCSS_MIN;
    for (lcss_blk *b = lcss_free; b; b = b->next) {
        if (b->size < need) continue;
        lcss_fl_remove(b);
        if (b->size >= need + LCSS_MIN) {
            lcss_blk *r = (lcss_blk *)(void *)((unsigned char *)b + need);
            r->size = b->size - need;
            r->free = 1;
            r->next = 0;
            r->pprev = 0;
            r->pad = 0;
            *lcss_footer(r) = r->size;
            lcss_fl_add(r);
            b->size = need;
            *lcss_footer(b) = b->size;
        }
        b->free = 0;
        lcss_live += b->size;
        if (lcss_live > lcss_peak) lcss_peak = lcss_live;
        return (void *)(b + 1);
    }
    return 0;
}

void *wc_lcss_calloc(size_t n, size_t sz)
{
    size_t t = n * sz;
    if (sz && t / sz != n) return 0;
    void *p = wc_lcss_malloc(t);
    if (!p) return 0;
    unsigned char *b = (unsigned char *)p;
    for (size_t i = 0; i < t; i++) b[i] = 0;
    return p;
}

void wc_lcss_release(void)
{
    if (lcss_map_ok && lcss_arena)
        wc_munmap(lcss_arena, lcss_arena_size);
    lcss_arena_size = 0;
    lcss_free = 0;
    lcss_live = 0;
    lcss_peak = 0;
    lcss_map_tried = 0;
    lcss_map_ok = 0;
}

void wc_lcss_free(void *p)
{
    if (!p || !lcss_map_ok) return;
    lcss_blk *b = (lcss_blk *)p - 1;
    if (b->free) return;
    if (lcss_live >= b->size) lcss_live -= b->size;
    else lcss_live = 0;
    b->free = 1;
    lcss_blk *nb = (lcss_blk *)(void *)((unsigned char *)b + b->size);
    if ((unsigned char *)nb + LCSS_MIN <= lcss_arena + lcss_arena_size && nb->free) {
        lcss_fl_remove(nb);
        b->size += nb->size;
        *lcss_footer(b) = b->size;
    }
    if ((unsigned char *)b > lcss_arena) {
        uint32_t psz = *(uint32_t *)(void *)((unsigned char *)b - LCSS_FOOT);
        lcss_blk *pb = (lcss_blk *)(void *)((unsigned char *)b - psz);
        if (psz >= LCSS_MIN && (unsigned char *)pb >= lcss_arena && pb->free) {
            lcss_fl_remove(pb);
            pb->size += b->size;
            *lcss_footer(pb) = pb->size;
            b = pb;
        }
    }
    lcss_fl_add(b);
}

void *wc_lcss_realloc(void *p, size_t n)
{
    if (!p) return wc_lcss_malloc(n);
    if (n == 0) { wc_lcss_free(p); return 0; }
    lcss_blk *h = (lcss_blk *)p - 1;
    size_t old = (size_t)h->size - LCSS_HDR - LCSS_FOOT;
    void *q = wc_lcss_malloc(n);
    if (!q) return 0;
    size_t k = old < n ? old : n;
    unsigned char *d = (unsigned char *)q, *s = (unsigned char *)p;
    for (size_t i = 0; i < k; i++) d[i] = s[i];
    wc_lcss_free(p);
    return q;
}

int abs(int x) { return x < 0 ? -x : x; }
char *strdup(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    char *d = (char *)wc_lcss_malloc(n + 1);
    if (!d) return 0;
    for (size_t i = 0; i <= n; i++) d[i] = s[i];
    return d;
}
char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    unsigned char *b = (unsigned char *)base;
    for (size_t i = 1; i < n; i++) {
        unsigned char tmp[256];
        if (sz > sizeof tmp) return;
        size_t j = i;
        while (j > 0) {
            unsigned char *a = b + (j - 1) * sz, *c = b + j * sz;
            if (cmp(a, c) <= 0) break;
            for (size_t k = 0; k < sz; k++) tmp[k] = a[k];
            for (size_t k = 0; k < sz; k++) a[k] = c[k];
            for (size_t k = 0; k < sz; k++) c[k] = tmp[k];
            j--;
        }
    }
}
void *bsearch(const void *key, const void *base, size_t n, size_t sz,
              int (*cmp)(const void *, const void *))
{
    const unsigned char *b = (const unsigned char *)base;
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int r = cmp(key, b + mid * sz);
        if (r == 0) return (void *)(b + mid * sz);
        if (r < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}
