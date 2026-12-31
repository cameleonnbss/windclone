#ifndef WC_LIBCSS_PORT_H
#define WC_LIBCSS_PORT_H
#include <stddef.h>
void wc_lcss_reset(void);
void wc_lcss_arena_reset(void);
void wc_lcss_release(void);
void wc_lwapcaplet_reset(void);
size_t wc_lcss_used(void);
void *wc_lcss_malloc(size_t n);
void *wc_lcss_calloc(size_t n, size_t sz);
void *wc_lcss_realloc(void *p, size_t n);
void wc_lcss_free(void *p);
#endif
