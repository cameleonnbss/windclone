#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include "wcuser.h"
#include "py/mpconfig.h"
#include "py/runtime.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/builtin.h"
#include "py/parsenum.h"
#include "py/mperrno.h"

extern void *memcpy(void *, const void *, size_t);
extern void *memmove(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int memcmp(const void *, const void *, size_t);
extern size_t strlen(const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern char *strcpy(char *, const char *);
extern char *strchr(const char *, int);

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst; const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst; const unsigned char *s = (const unsigned char *)src;
    if (d < s) { while (n--) *d++ = *s++; }
    else if (d > s) { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst; while (n--) *d++ = (unsigned char)c; return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; x++; y++; }
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n == 0 ? 0 : (int)(unsigned char)*a - (int)(unsigned char)*b;
}
char *strcpy(char *dst, const char *src) { char *d = dst; while ((*d++ = *src++)) {} return dst; }
char *strchr(const char *s, int c) { while (*s) { if (*s == (char)c) return (char *)s; s++; } return c == 0 ? (char *)s : 0; }

int mp_hal_stdin_rx_chr(void) {
    unsigned char c = 0;
    long r = wc_read(0, &c, 1);
    return r == 1 ? (int)c : 4;
}
mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len) {
    wc_write(1, str, len);
    return len;
}
void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len) {
    wc_write(1, str, len);
}

void nlr_jump_fail(void *val) {
    (void)val;
    wc_write(2, "mpy: nlr jump failed\n", 21);
    wc_exit(70);
    for (;;) {}
}
void __fatal_error(const char *msg) {
    if (msg) wc_write(2, msg, strlen(msg));
    wc_write(2, "\n", 1);
    wc_exit(70);
    for (;;) {}
}
mp_import_stat_t mp_import_stat(const char *path) { (void)path; return MP_IMPORT_STAT_NO_EXIST; }
mp_lexer_t *mp_lexer_new_from_file(qstr filename) {
    (void)filename;
    mp_raise_OSError(MP_ENOENT);
    return 0;
}
