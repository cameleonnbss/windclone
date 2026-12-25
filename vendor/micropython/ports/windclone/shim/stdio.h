#ifndef WC_STDIO_H
#define WC_STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct wc_mpy_FILE FILE;
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
int printf(const char *fmt, ...);
int snprintf(char *out, size_t cap, const char *fmt, ...);
int vsnprintf(char *out, size_t cap, const char *fmt, va_list ap);
#endif
