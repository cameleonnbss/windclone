#ifndef WC_BEARSSL_STDLIB_H
#define WC_BEARSSL_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
void abort(void);
#endif
