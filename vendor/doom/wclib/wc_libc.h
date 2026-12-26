/* WindClone — minimal C library for the vendored DOOM engine.
 * The engine is compiled freestanding for the kernel: no SSE, no libc.
 * SPDX-License-Identifier: MIT
 */
#ifndef WC_LIBC_H
#define WC_LIBC_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

typedef struct wc_file FILE;
extern FILE *stdin, *stdout, *stderr;

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);
size_t fread(void *ptr, size_t sz, size_t n, FILE *f);
size_t fwrite(const void *ptr, size_t sz, size_t n, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
int fflush(FILE *f);
int feof(FILE *f);
int ferror(FILE *f);
int putc(int c, FILE *f);
int fputc(int c, FILE *f);
int fputs(const char *s, FILE *f);
int puts(const char *s);
int putchar(int c);
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *b, const char *fmt, ...);
int snprintf(char *b, size_t n, const char *fmt, ...);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int vsnprintf(char *b, size_t n, const char *fmt, va_list ap);
int sscanf(const char *s, const char *fmt, ...);
char *fgets(char *b, int n, FILE *f);
int remove(const char *p);
int rename(const char *a, const char *b);
void perror(const char *s);

void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
void exit(int code) __attribute__((noreturn));
int atoi(const char *s);
long strtol(const char *s, char **end, int base);
int abs(int v);
long labs(long v);
int rand(void);
void srand(unsigned s);
int system(const char *cmd);
char *getenv(const char *name);
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *));

void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, size_t n);
char *strcat(char *d, const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
size_t strlcpy(char *d, const char *s, size_t n);

int isalpha(int c);
int isdigit(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isalnum(int c);
int ispunct(int c);
int isprint(int c);
int isxdigit(int c);
int toupper(int c);
int tolower(int c);

int mkdir(const char *p, int mode);
int unlink(const char *p);
int stat(const char *p, void *buf);
int access(const char *p, int mode);
int open(const char *p, int flags, ...);
int close(int fd);
long read(int fd, void *buf, size_t n);
long write(int fd, const void *buf, size_t n);

#endif
