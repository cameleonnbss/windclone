#ifndef WC_DAV1D_STDLIB_H
#define WC_DAV1D_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
void abort(void);
void *aligned_alloc(size_t align, size_t size);
#endif
