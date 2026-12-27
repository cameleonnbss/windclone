#ifndef WC_LIB_CSS_STDLIB_H
#define WC_LIB_CSS_STDLIB_H
#include <stddef.h>
void *wc_lcss_malloc(size_t n);
void *wc_lcss_calloc(size_t n, size_t sz);
void *wc_lcss_realloc(void *p, size_t n);
void wc_lcss_free(void *p);
#define malloc wc_lcss_malloc
#define calloc wc_lcss_calloc
#define realloc wc_lcss_realloc
#define free wc_lcss_free
void abort(void);
int abs(int x);
void *bsearch(const void *key, const void *base, size_t n, size_t sz,
              int (*cmp)(const void *, const void *));
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *));
#endif
