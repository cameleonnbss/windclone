#ifndef WC_DAV1D_STDIO_H
#define WC_DAV1D_STDIO_H
#include <stddef.h>
typedef struct wc_dav1d_file FILE;
extern FILE *stdout, *stderr;
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
FILE *fopen(const char *p, const char *m);
int fclose(FILE *f);
size_t fwrite(const void *p, size_t s, size_t n, FILE *f);
#endif
