/* WindClone — minimal C library and stdio backend for the vendored DOOM
 * engine (vendor/doom, doomgeneric + Freedoom).
 *
 * The engine is compiled freestanding for the kernel: no SSE, no libc.
 * This file gives it what it needs:
 *   - FILE streams that read files out of the initrd (the Freedoom WAD
 *     lives in resources/games/freedoom1.wad); opening for writing fails, so
 *     the config file and savegames are quietly skipped;
 *   - malloc/free on the kernel heap;
 *   - printf family written to the serial log, the string and ctype calls
 *     the kernel does not already provide.
 *
 * exit() does not return to the caller: it jumps back to the setjmp point
 * armed by doom_open() (doom_wc.c), so the desktop window stays alive.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "doom/wclib/wc_libc.h"
#include "kmalloc.h"
#include "initrd.h"
#include "serial.h"
#include "vfs.h"
#include "wcabi.h"
#include "disk.h"

/* Provided by the kernel (string_asm.asm / string.c). */
extern void *memcpy(void *dst, const void *src, size_t n);
extern void *memset(void *dst, int c, size_t n);
extern void *memmove(void *dst, const void *src, size_t n);
extern int   memcmp(const void *a, const void *b, size_t n);
extern size_t strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, size_t n);

/* ---- exit() escape hatch (armed by doom_wc.c) -------------------------- */
void *doom_jmp_buf[8];
int doom_jmp_armed;

void exit(int code)
{
    (void)code;
    serial_write("doom: exit\n");
    if (doom_jmp_armed) {
        doom_jmp_armed = 0;
        __builtin_longjmp(doom_jmp_buf, 1);
    }
    for (;;) { }
}

int *__errno_location(void)
{
    static int e;
    return &e;
}

/* ---- strings ----------------------------------------------------------- */
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) { } return r; }

char *strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}

char *strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++) != 0) { } return r; }

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = 0;
    for (;; s++) {
        if (*s == (char)c) last = s;
        if (!*s) return (char *)last;
    }
}

char *strstr(const char *h, const char *n)
{
    size_t nl = strlen(n);
    if (!nl) return (char *)h;
    for (; *h; h++)
        if (strncmp(h, n, nl) == 0) return (char *)h;
    return 0;
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = lower((unsigned char)*a), cb = lower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int ca = lower((unsigned char)*a), cb = lower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
    return 0;
}

char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

size_t strlcpy(char *d, const char *s, size_t n)
{
    size_t l = strlen(s);
    if (n) {
        size_t c = l < n - 1 ? l : n - 1;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return l;
}

/* ---- ctype ------------------------------------------------------------- */
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int ispunct(int c) { return c > 32 && c < 127 && !isalnum(c); }
int isprint(int c) { return c >= 32 && c < 127; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int toupper(int c) { return islower(c) ? c - 32 : c; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }

/* ---- stdlib ------------------------------------------------------------ */
#define MALLOC_HDR 16
void *malloc(size_t n)
{
    uint8_t *p = (uint8_t *)kmalloc(n + MALLOC_HDR);
    if (!p) return 0;
    *(uint64_t *)p = (uint64_t)n;
    return p + MALLOC_HDR;
}

void *calloc(size_t n, size_t sz)
{
    size_t total = n * sz;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void free(void *p)
{
    if (!p) return;
    kfree((uint8_t *)p - MALLOC_HDR);
}

void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    size_t old = (size_t)*(uint64_t *)((uint8_t *)p - MALLOC_HDR);
    if (n <= old) return p;
    void *q = malloc(n);
    if (!q) return 0;
    memcpy(q, p, old);
    free(p);
    return q;
}

int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

int atoi(const char *s) { return (int)strtol(s, 0, 10); }

long strtol(const char *s, char **end, int base)
{
    while (isspace((unsigned char)*s)) s++;
    const char *s0 = s;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    long v = 0;
    int any = 0;
    for (;; s++) {
        int c = (unsigned char)*s, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d;
        any = 1;
    }
    if (end) *end = (char *)(any ? s : s0);
    return neg ? -v : v;
}


static unsigned long rng_state = 1;
int rand(void)
{
    rng_state = rng_state * 1103515245UL + 12345UL;
    return (int)((rng_state >> 16) & 0x7fff);
}
void srand(unsigned s) { rng_state = s; }

int system(const char *cmd) { (void)cmd; return -1; }
char *getenv(const char *name) { (void)name; return 0; }

void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    uint8_t *b = (uint8_t *)base;
    for (size_t i = 1; i < n; i++) {
        for (size_t j = i; j > 0 && cmp(b + (j - 1) * sz, b + j * sz) > 0; j--) {
            for (size_t k = 0; k < sz; k++) {
                uint8_t t = b[(j - 1) * sz + k];
                b[(j - 1) * sz + k] = b[j * sz + k];
                b[j * sz + k] = t;
            }
        }
    }
}

/* ---- FILE streams: initrd read, VFS read/write (v0.1.592) -------------- */
struct wc_file {
    const uint8_t *data;
    uint8_t *owned;          /* VFS read copy, freed on close */
    size_t size;
    size_t pos;
    int used;
    int fd;                  /* >= 0 for a writable VFS stream */
    int writable;
    char vpath[160];
};
static struct wc_file wc_files[8];
static FILE wc_out, wc_err, wc_in;
FILE *stdout = &wc_out;
FILE *stderr = &wc_err;
FILE *stdin = &wc_in;

static const char *base_name(const char *p)
{
    const char *b = p;
    for (const char *s = p; *s; s++) if (*s == '/' || *s == '\\') b = s + 1;
    return b;
}

/* Every Doom write/read-after-write lives under /Doom on the persistent
 * store: ".default.cfg" -> "/Doom/.default.cfg", "./.savegame/x.dsg" ->
 * "/Doom/.savegame/x.dsg". Parent directories are created on demand. */
static int doom_map_path(const char *path, char *out, size_t cap)
{
    if (!path || !out || cap < 8) return -1;
    const char *p = path;
    while (p[0] == '.' && p[1] == '/') p += 2;
    while (*p == '/') p++;
    size_t n = 0;
    const char *pre = "/Doom/";
    for (int i = 0; pre[i]; i++) out[n++] = pre[i];
    for (int i = 0; p[i] && n + 1 < cap; i++) out[n++] = p[i];
    while (n > 1 && out[n - 1] == '/') n--;
    out[n] = 0;
    return 0;
}

static void doom_mkparents(char *vpath)
{
    vfs_mkdir("/Doom");
    for (int i = 6; vpath[i]; i++) {
        if (vpath[i] != '/')
            continue;
        vpath[i] = 0;
        vfs_mkdir(vpath);
        vpath[i] = '/';
    }
}

static struct wc_file *wc_alloc(void)
{
    for (int i = 0; i < 8; i++) {
        if (!wc_files[i].used) {
            memset(&wc_files[i], 0, sizeof wc_files[i]);
            wc_files[i].used = 1;
            wc_files[i].fd = -1;
            return &wc_files[i];
        }
    }
    return 0;
}

FILE *fopen(const char *path, const char *mode)
{
    if (!path || !mode) return 0;
    int wr = 0, append = 0, plus = 0;
    for (const char *m = mode; *m; m++) {
        if (*m == 'w') wr = 1;
        else if (*m == 'a') { wr = 1; append = 1; }
        else if (*m == '+') plus = 1;
    }
    if (wr) {
        char vpath[160];
        if (doom_map_path(path, vpath, sizeof vpath) != 0) return 0;
        char tmp[160];
        for (int i = 0; vpath[i] && i < (int)sizeof tmp - 1; i++) tmp[i] = vpath[i];
        tmp[sizeof tmp - 1] = 0;
        /* copy length safely */
        int tl = 0; while (vpath[tl] && tl < (int)sizeof tmp - 1) { tmp[tl] = vpath[tl]; tl++; }
        tmp[tl] = 0;
        doom_mkparents(tmp);
        uint64_t flags = WC_O_WRONLY | WC_O_CREAT;
        if (append) flags |= WC_O_APPEND; else flags |= WC_O_TRUNC;
        int64_t fd = vfs_open_flags(vpath, flags);
        if (fd < 0) return 0;
        struct wc_file *s = wc_alloc();
        if (!s) { vfs_close((int)fd); return 0; }
        s->fd = (int)fd;
        s->writable = 1;
        int k = 0;
        while (vpath[k] && k < (int)sizeof s->vpath - 1) { s->vpath[k] = vpath[k]; k++; }
        s->vpath[k] = 0;
        return (FILE *)s;
    }
    (void)plus;
    char name[160];
    const struct initrd_file *f = 0;
    /* the Freedoom WAD shipped in resources/games */
    const char *b = base_name(path);
    int n = 0;
    const char *pfx = "/games/";
    while (pfx[n]) { name[n] = pfx[n]; n++; }
    for (int i = 0; b[i] && n < (int)sizeof name - 1; i++) name[n++] = b[i];
    name[n] = 0;
    f = initrd_find(name);
    if (!f) f = initrd_find(path);
    if (!f) {
        /* any other top-level directory of the initrd (docs, Users, ...) */
        name[0] = '/';
        n = 1;
        for (int i = 0; path[i] && n < (int)sizeof name - 1; i++) name[n++] = path[i];
        name[n] = 0;
        f = initrd_find(name);
    }
    if (f) {
        struct wc_file *s = wc_alloc();
        if (!s) return 0;
        s->data = f->data;
        s->size = (size_t)f->size;
        return (FILE *)s;
    }
    /* Not in the initrd: look on the persistent VFS store (/Doom/...). */
    char vpath[160];
    if (doom_map_path(path, vpath, sizeof vpath) != 0) return 0;
    int64_t fd = vfs_open(vpath);
    if (fd < 0) return 0;
    int64_t sz = vfs_size((int)fd);
    if (sz < 0 || sz > 1024 * 1024) { vfs_close((int)fd); return 0; }
    uint8_t *buf = (sz > 0) ? kmalloc((size_t)sz) : 0;
    if (sz > 0 && !buf) { vfs_close((int)fd); return 0; }
    int64_t got = sz > 0 ? vfs_read((int)fd, buf, (uint64_t)sz) : 0;
    vfs_close((int)fd);
    if (got < 0) { if (buf) kfree(buf); return 0; }
    struct wc_file *s = wc_alloc();
    if (!s) { if (buf) kfree(buf); return 0; }
    s->owned = buf;
    s->data = buf;
    s->size = (size_t)got;
    serial_write("doom: vfs read ");
    serial_write(vpath);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)got);
    serial_write("\n");
    return (FILE *)s;
}

int fclose(FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8]) return 0;
    if (s->writable && s->fd >= 0) {
        vfs_close(s->fd);
        s->fd = -1;
        disk_save();
        serial_write("doom: saved ");
        serial_write(s->vpath);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)s->pos);
        serial_write("\n");
    }
    if (s->owned) kfree(s->owned);
    s->used = 0;
    s->owned = 0;
    s->writable = 0;
    return 0;
}

size_t fread(void *ptr, size_t sz, size_t n, FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8] || !s->used || s->writable) return 0;
    size_t want = sz * n;
    size_t avail = s->pos < s->size ? s->size - s->pos : 0;
    if (want > avail) want = avail;
    if (want) memcpy(ptr, s->data + s->pos, want);
    s->pos += want;
    return sz ? want / sz : 0;
}

size_t fwrite(const void *ptr, size_t sz, size_t n, FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8] || !s->used)
        return 0;
    if (!s->writable || s->fd < 0)
        return n * sz;       /* stdout/stderr-like stream: not a file */
    size_t want = sz * n;
    if (!want) return 0;
    int64_t wrote = vfs_write(s->fd, ptr, (uint64_t)want);
    if (wrote <= 0) return 0;
    s->pos += (size_t)wrote;
    return sz ? (size_t)wrote / sz : 0;
}

int fseek(FILE *f, long off, int whence)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8]) return -1;
    if (s->writable) return off == 0 && whence == SEEK_CUR ? 0 : -1;
    long np = whence == SEEK_SET ? off : (whence == SEEK_CUR ? (long)s->pos + off : (long)s->size + off);
    if (np < 0) np = 0;
    s->pos = (size_t)np;
    return 0;
}

long ftell(FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    return (s && s >= &wc_files[0] && s < &wc_files[8]) ? (long)s->pos : -1;
}

int fflush(FILE *f) { (void)f; return 0; }
int feof(FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    return (s && s >= &wc_files[0] && s < &wc_files[8] && !s->writable && s->pos >= s->size) ? 1 : 0;
}
int ferror(FILE *f) { (void)f; return 0; }
int remove(const char *p)
{
    if (!p) return -1;
    char vpath[160];
    if (doom_map_path(p, vpath, sizeof vpath) != 0) return -1;
    int64_t r = vfs_remove(vpath);
    if (r == 0) { disk_save(); serial_write("doom: removed "); serial_write(vpath); serial_write("\n"); return 0; }
    return -1;
}
int rename(const char *a, const char *b)
{
    if (!a || !b) return -1;
    char va[160], vb[160];
    if (doom_map_path(a, va, sizeof va) != 0 || doom_map_path(b, vb, sizeof vb) != 0) return -1;
    int64_t r = vfs_rename(va, vb);
    if (r == 0) { disk_save(); serial_write("doom: renamed "); serial_write(va); serial_write(" -> "); serial_write(vb); serial_write("\n"); return 0; }
    return -1;
}
void perror(const char *s) { (void)s; }
int mkdir(const char *p, int mode)
{
    (void)mode;
    if (!p) return -1;
    char vpath[160];
    if (doom_map_path(p, vpath, sizeof vpath) != 0) return -1;
    int64_t r = vfs_mkdir(vpath);
    return r == 0 ? 0 : -1;
}
int unlink(const char *p) { return remove(p); }
int stat(const char *p, void *buf) { (void)p; (void)buf; return -1; }
int access(const char *p, int mode)
{
    (void)mode;
    if (!p) return -1;
    char vpath[160];
    if (doom_map_path(p, vpath, sizeof vpath) != 0) return -1;
    return vfs_exists(vpath) ? 0 : -1;
}
int open(const char *p, int flags, ...) { (void)p; (void)flags; return -1; }
int close(int fd) { (void)fd; return -1; }
long read(int fd, void *buf, size_t n) { (void)fd; (void)buf; (void)n; return -1; }
long write(int fd, const void *buf, size_t n) { (void)fd; (void)buf; (void)n; return -1; }

/* ---- printf family: format into a buffer, printed to the serial log ----- */
struct out { char *b; size_t cap; size_t n; };
static int g_prec = -1;      /* integer precision: minimum digits */

static void oc(struct out *o, char c)
{
    if (o->n + 1 < o->cap) o->b[o->n] = c;
    o->n++;
}

static void os(struct out *o, const char *s, int width, int zero, int left)
{
    size_t l = strlen(s);
    int pad = width > (int)l ? width - (int)l : 0;
    if (!left) while (pad-- > 0) oc(o, zero ? '0' : ' ');
    for (size_t i = 0; i < l; i++) oc(o, s[i]);
    if (left) while (pad-- > 0) oc(o, ' ');
}

static void ou(struct out *o, uint64_t v, int base, int upper, int neg, int width, int zero, int left, int alt)
{
    char tmp[32];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) {
        int d = (int)(v % (uint64_t)base);
        tmp[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
        v /= (uint64_t)base;
    }
    while (n < g_prec) tmp[n++] = '0';
    char buf[40];
    int k = 0;
    if (neg) buf[k++] = '-';
    if (alt) { if (upper) { buf[k++] = '0'; buf[k++] = 'X'; } else { buf[k++] = '0'; buf[k++] = 'x'; } }
    for (int i = n - 1; i >= 0; i--) buf[k++] = tmp[i];
    buf[k] = 0;
    os(o, buf, width, zero, left);
}

static void vfmt(struct out *o, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') { oc(o, *fmt); continue; }
        fmt++;
        int zero = 0, left = 0, alt = 0, width = 0, lng = 0;
        for (;; fmt++) {
            if (*fmt == '0') zero = 1;
            else if (*fmt == '-') left = 1;
            else if (*fmt == '#') alt = 1;
            else if (*fmt == '+' || *fmt == ' ') { }
            else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        g_prec = -1;
        if (*fmt == '.') {
            fmt++;
            g_prec = 0;
            if (*fmt == '*') { g_prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') { g_prec = g_prec * 10 + (*fmt - '0'); fmt++; }
        }
        if (*fmt == 'l') { lng = 1; fmt++; if (*fmt == 'l') fmt++; }
        else if (*fmt == 'h') { fmt++; if (*fmt == 'h') fmt++; }
        else if (*fmt == 'z') { lng = 1; fmt++; }
        switch (*fmt) {
        case 'd': case 'i': {
            long long v = lng ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            uint64_t u = v < 0 ? (uint64_t)-v : (uint64_t)v;
            ou(o, u, 10, 0, v < 0, width, zero, left, 0);
            break;
        }
        case 'u': {
            unsigned long long v = lng ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned int);
            ou(o, v, 10, 0, 0, width, zero, left, 0);
            break;
        }
        case 'x': case 'X': {
            unsigned long long v = lng ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned int);
            int up = *fmt == 'X';
            if (alt && v) {
                char pre[3] = { '0', up ? 'X' : 'x', 0 };
                os(o, pre, 0, 0, 0);
            }
            ou(o, v, 16, up, 0, width, zero, left, 0);
            break;
        }
        case 'p': {
            uint64_t v = (uint64_t)(uintptr_t)va_arg(ap, void *);
            os(o, "0x", 0, 0, 0);
            ou(o, v, 16, 0, 0, width, 1, left, 0);
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            oc(o, c);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            if (g_prec >= 0) {
                char tmp[120];
                int k = 0;
                while (s[k] && k < g_prec && k < (int)sizeof tmp - 1) { tmp[k] = s[k]; k++; }
                tmp[k] = 0;
                os(o, tmp, width, 0, left);
            } else {
                os(o, s, width, 0, left);
            }
            break;
        }
        case '%': oc(o, '%'); break;
        case 'f': case 'g': case 'e': {
            /* no float formatting in the kernel (no SSE): a plain 0 */
            oc(o, '0');
            break;
        }
        default: oc(o, '%'); if (*fmt) oc(o, *fmt); break;
        }
        g_prec = -1;
        if (!*fmt) break;
    }
    if (o->cap) o->b[o->n < o->cap ? o->n : o->cap - 1] = 0;
}

int vsnprintf(char *b, size_t n, const char *fmt, va_list ap)
{
    struct out o = { b, n, 0 };
    vfmt(&o, fmt, ap);
    return (int)o.n;
}

int snprintf(char *b, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(b, n, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(b, 0x7fffffff, fmt, ap);
    va_end(ap);
    return r;
}

static void serial_line(const char *s)
{
    serial_write("doom: ");
    serial_write(s);
    serial_write("\n");
}

int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    char buf[240];
    struct out o = { buf, sizeof buf, 0 };
    vfmt(&o, fmt, ap);
    struct wc_file *ws = (struct wc_file *)f;
    if (ws >= &wc_files[0] && ws < &wc_files[8] && ws->used &&
        ws->writable && ws->fd >= 0) {
        int bl = 0;
        while (buf[bl] && bl < (int)sizeof buf - 1) bl++;
        int64_t wr = vfs_write(ws->fd, buf, (uint64_t)bl);
        if (wr > 0) ws->pos += (size_t)wr;
        return (int)o.n;
    }
    if (f == stdout) serial_line(buf);
    else {
        int n = 0;
        while (buf[n] && n < 200) n++;
        buf[n] = 0;
        serial_line(buf);
    }
    return (int)o.n;
}

int fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

int putc(int c, FILE *f) { (void)f; char b[2] = { (char)c, 0 }; serial_line(b); return c; }
int fputc(int c, FILE *f) { return putc(c, f); }
int putchar(int c) { return putc(c, stdout); }
int fputs(const char *s, FILE *f) { (void)f; serial_line(s); return 0; }
int puts(const char *s) { serial_line(s); return 0; }

char *fgets(char *b, int n, FILE *f)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8] || n <= 1) return 0;
    int i = 0;
    while (i < n - 1 && s->pos < s->size) {
        char c = (char)s->data[s->pos++];
        b[i++] = c;
        if (c == '\n') break;
    }
    if (!i) return 0;
    b[i] = 0;
    return b;
}

/* Minimal fscanf for Doom's config loader: supports "%79s %99[^\n]\n". */
int fscanf(FILE *f, const char *fmt, ...)
{
    struct wc_file *s = (struct wc_file *)f;
    if (!s || s < &wc_files[0] || s >= &wc_files[8] || !s->used || s->writable)
        return -1;
    va_list ap;
    va_start(ap, fmt);
    int done = 0;
    while (*fmt) {
        if (*fmt == ' ' || *fmt == '\t' || *fmt == '\n') {
            while (*fmt == ' ' || *fmt == '\t' || *fmt == '\n') fmt++;
            while (s->pos < s->size &&
                   (s->data[s->pos] == ' ' || s->data[s->pos] == '\t' ||
                    s->data[s->pos] == '\r' || s->data[s->pos] == '\n'))
                s->pos++;
            continue;
        }
        if (*fmt != '%') {
            if (s->pos >= s->size || s->data[s->pos] != (uint8_t)*fmt) break;
            s->pos++;
            fmt++;
            continue;
        }
        fmt++;
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        if (*fmt == 's') {
            while (s->pos < s->size && (s->data[s->pos] == ' ' || s->data[s->pos] == '\t' ||
                   s->data[s->pos] == '\r' || s->data[s->pos] == '\n'))
                s->pos++;
            if (s->pos >= s->size) break;
            char *d = va_arg(ap, char *);
            int k = 0;
            while (s->pos < s->size && s->data[s->pos] != ' ' && s->data[s->pos] != '\t' &&
                   s->data[s->pos] != '\r' && s->data[s->pos] != '\n' &&
                   (width == 0 || k < width))
                d[k++] = (char)s->data[s->pos++];
            d[k] = 0;
            if (k == 0) break;
            done++;
            fmt++;
        } else if (*fmt == '[') {
            int neg = 0;
            fmt++;
            if (*fmt == '^') { neg = 1; fmt++; }
            char delim = *fmt;
            while (*fmt && *fmt != ']') fmt++;
            if (*fmt == ']') fmt++;
            char *d = va_arg(ap, char *);
            int k = 0;
            while (s->pos < s->size && (width == 0 || k < width)) {
                uint8_t c = s->data[s->pos];
                int isdelim = (c == (uint8_t)delim);
                if (neg ? isdelim : !isdelim) break;
                s->pos++;
                if (c == '\r') continue;
                d[k++] = (char)c;
            }
            d[k] = 0;
            done++;
        } else {
            break;
        }
    }
    va_end(ap);
    return done;
}

int sscanf(const char *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int done = 0;
    for (; *fmt; fmt++) {
        if (*fmt == ' ' || *fmt == '\t') { while (isspace((unsigned char)*s)) s++; continue; }
        if (*fmt != '%') {
            if (*s != *fmt) break;
            s++;
            continue;
        }
        fmt++;
        int lng = 0;
        if (*fmt == 'l') { lng = 1; fmt++; }
        if (*fmt == 'd' || *fmt == 'i' || *fmt == 'u' || *fmt == 'x' || *fmt == 'X') {
            char *end = 0;
            long v = strtol(s, &end, *fmt == 'x' || *fmt == 'X' ? 16 : (*fmt == 'i' ? 0 : 10));
            if (end == s) break;
            s = end;
            if (lng) *va_arg(ap, long *) = v;
            else *va_arg(ap, int *) = (int)v;
            done++;
        } else if (*fmt == 's') {
            char *d = va_arg(ap, char *);
            while (isspace((unsigned char)*s)) s++;
            while (*s && !isspace((unsigned char)*s)) *d++ = *s++;
            *d = 0;
            done++;
        } else if (*fmt == 'c') {
            char *d = va_arg(ap, char *);
            *d = *s++;
            done++;
        } else break;
    }
    va_end(ap);
    return done;
}
