/* WindClone — freestanding platform glue for NetSurf libcss, libparserutils
 * and libwapcaplet (MIT).  A reset-per-render bump arena backs malloc/free;
 * realloc keeps the old block header so it copies the right byte count. */
#include <stddef.h>
#include <stdint.h>
#include "libcss_port.h"

/* 4.5 MiB: Wikipedia needs the UA sheet, inline styles, two load.php sheets
 * (193 KiB + 55 KiB) and up to 1024 computed styles in the same arena. */
#define WC_LCSS_ARENA (4608u * 1024u)
typedef union { long double ld; void *p; long l; } lcss_align;
typedef struct { size_t size; size_t pad; lcss_align a; } lcss_hdr;
static unsigned char lcss_arena[WC_LCSS_ARENA] __attribute__((aligned(16)));
static size_t lcss_used;

void wc_lcss_reset(void) { lcss_used = 0; }
size_t wc_lcss_used(void) { return lcss_used; }

void *wc_lcss_malloc(size_t n)
{
    n = (n + 15u) & ~(size_t)15u;
    if (n == 0) n = 16;
    if (lcss_used + sizeof(lcss_hdr) + n > WC_LCSS_ARENA) return 0;
    lcss_hdr *h = (lcss_hdr *)(lcss_arena + lcss_used);
    h->size = n;
    h->pad = 0;
    lcss_used += sizeof(lcss_hdr) + n;
    return (void *)(h + 1);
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
void *wc_lcss_realloc(void *p, size_t n)
{
    if (!p) return wc_lcss_malloc(n);
    lcss_hdr *h = (lcss_hdr *)p - 1;
    size_t old = h->size;
    void *q = wc_lcss_malloc(n);
    if (!q) return 0;
    size_t k = old < n ? old : n;
    unsigned char *d = (unsigned char *)q, *s = (unsigned char *)p;
    for (size_t i = 0; i < k; i++) d[i] = s[i];
    return q;
}
void wc_lcss_free(void *p) { (void)p; }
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
