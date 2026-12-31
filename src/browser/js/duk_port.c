/* WindClone — freestanding port layer for Duktape (no libc, no filesystem).
 *
 * Duktape's amalgamation is compiled with SSE2 (the userland kernel now
 * enables XMM state and switches it per process). This file supplies the small
 * subset of C library functions Duktape references: memory/string helpers, the
 * basic Math functions, a heap allocator carved out of a static BSS array, a
 * tick-based Date provider and minimal printf/scanf formatters.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"
#include "wcbig.h"
#include <stdarg.h>

void *memcpy(void *dst, const void *src, unsigned long n);

#define DUK_HEAP_BYTES (6u * 1024u * 1024u)

static unsigned char *duk_heap;
static int duk_heap_ready;
static int duk_heap_mapped;
static unsigned long wc_deadline;

struct duk_blk {
    unsigned long size;          /* payload bytes, excluding this header */
    int used;
    struct duk_blk *next;
};

#define DUK_BLK_HDR ((unsigned long)sizeof(struct duk_blk))
#define DUK_ALIGN8(x) (((x) + 7ul) & ~7ul)

static void duk_heap_init(void)
{
    if (!duk_heap) {
        duk_heap = (unsigned char *)wc_big_alloc((void **)(void *)&duk_heap,
                                                 DUK_HEAP_BYTES);
        if (duk_heap) duk_heap_mapped = 1;
    } else if (!duk_heap_mapped) {
        void *p = wc_mmap(duk_heap, DUK_HEAP_BYTES, WC_PROT_READ | WC_PROT_WRITE,
                          WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED, -1, 0);
        if (p == WC_MAP_FAILED || (long)p < 0) return;
        duk_heap_mapped = 1;
    }
    if (!duk_heap)
        return;
    struct duk_blk *b = (struct duk_blk *)(void *)duk_heap;
    b->size = DUK_HEAP_BYTES - DUK_BLK_HDR;
    b->used = 0;
    b->next = 0;
    duk_heap_ready = 1;
}

void *duk_port_alloc(void *udata, unsigned long size)
{
    (void)udata;
    /* Duktape's compile phase does not poll the execution timeout hook; fail
     * allocations once the per-script deadline passes so a giant script
     * cannot freeze the browser. */
    if (wc_deadline && wc_ticks() > wc_deadline) return 0;
    if (!duk_heap_ready)
        duk_heap_init();
    if (!duk_heap)
        return 0;
    if (size == 0)
        size = 1;
    size = DUK_ALIGN8(size);
    struct duk_blk *b = (struct duk_blk *)(void *)duk_heap;
    while (b) {
        if (!b->used && b->size >= size) {
            if (b->size >= size + DUK_BLK_HDR + 16) {
                struct duk_blk *n = (struct duk_blk *)(void *)
                    ((unsigned char *)b + DUK_BLK_HDR + size);
                n->size = b->size - size - DUK_BLK_HDR;
                n->used = 0;
                n->next = b->next;
                b->size = size;
                b->next = n;
            }
            b->used = 1;
            return (unsigned char *)b + DUK_BLK_HDR;
        }
        b = b->next;
    }
    return 0;
}

void duk_port_release(void)
{
    if (duk_heap && duk_heap_mapped) wc_munmap(duk_heap, DUK_HEAP_BYTES);
    duk_heap_mapped = 0;
    duk_heap_ready = 0;
}

void *duk_port_realloc(void *udata, void *ptr, unsigned long size)
{
    (void)udata;
    if (wc_deadline && wc_ticks() > wc_deadline) return 0;
    if (!ptr)
        return duk_port_alloc(udata, size);
    if (size == 0) {
        /* free path is below; zero-size means free in Duktape */
        struct duk_blk *h = (struct duk_blk *)(void *)((unsigned char *)ptr - DUK_BLK_HDR);
        h->used = 0;
        return 0;
    }
    struct duk_blk *h = (struct duk_blk *)(void *)((unsigned char *)ptr - DUK_BLK_HDR);
    unsigned long need = DUK_ALIGN8(size);
    if (h->size >= need)
        return ptr;
    void *np = duk_port_alloc(udata, size);
    if (!np)
        return 0;
    unsigned long copy = h->size < need ? h->size : need;
    memcpy(np, ptr, copy);
    h->used = 0;
    return np;
}

void duk_port_free(void *udata, void *ptr)
{
    (void)udata;
    if (!ptr)
        return;
    struct duk_blk *h = (struct duk_blk *)(void *)((unsigned char *)ptr - DUK_BLK_HDR);
    h->used = 0;
    /* Coalesce adjacent free blocks so repeated page loads do not leak the
     * static heap. */
    struct duk_blk *b = (struct duk_blk *)(void *)duk_heap;
    while (b && b->next) {
        if (!b->used && !b->next->used) {
            b->size += DUK_BLK_HDR + b->next->size;
            b->next = b->next->next;
        } else {
            b = b->next;
        }
    }
}

/* --- memory / string helpers (Duktape references these directly) ------- */

void *memcpy(void *dst, const void *src, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
}

int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    while (n--) {
        if (*x != *y)
            return (int)*x - (int)*y;
        x++;
        y++;
    }
    return 0;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, unsigned long n)
{
    while (n && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* --- minimal formatting (Duktape uses only a handful of specifiers) ----- */

static void fmt_put(char *out, unsigned long cap, unsigned long *pos, char c)
{
    if (*pos + 1 < cap)
        out[*pos] = c;
    (*pos)++;
}

static void fmt_uint(char *out, unsigned long cap, unsigned long *pos,
                     unsigned long long v, int base, int upper, int width,
                     int zero)
{
    char tmp[32];
    int n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0)
        tmp[n++] = '0';
    while (v) {
        tmp[n++] = digits[v % (unsigned)base];
        v /= (unsigned)base;
    }
    int pad = width > n ? width - n : 0;
    while (pad-- > 0)
        fmt_put(out, cap, pos, zero ? '0' : ' ');
    while (n > 0)
        fmt_put(out, cap, pos, tmp[--n]);
}

static void fmt_double(char *out, unsigned long cap, unsigned long *pos, double d)
{
    /* Duktape uses %lg only for debug/error paths. Print up to 6 fractional
     * digits with a sign, enough for readable diagnostics. */
    if (d < 0) {
        fmt_put(out, cap, pos, '-');
        d = -d;
    }
    if (d != d) {
        const char *s = "nan";
        while (*s) fmt_put(out, cap, pos, *s++);
        return;
    }
    unsigned long long ip = (unsigned long long)d;
    fmt_uint(out, cap, pos, ip, 10, 0, 0, 0);
    double frac = d - (double)ip;
    if (frac > 0.0) {
        fmt_put(out, cap, pos, '.');
        for (int i = 0; i < 6; i++) {
            frac *= 10.0;
            int dig = (int)frac;
            fmt_put(out, cap, pos, (char)('0' + dig));
            frac -= (double)dig;
        }
    }
}

int wc_port_vsnprintf(char *out, unsigned long cap, const char *fmt, __builtin_va_list ap)
{
    unsigned long pos = 0;
    if (cap == 0) {
        out = 0;
    }
    while (*fmt) {
        if (*fmt != '%') {
            fmt_put(out, cap, &pos, *fmt++);
            continue;
        }
        fmt++;
        int zero = 0, width = 0;
        while (*fmt == '0' || *fmt == '-') {
            if (*fmt == '0') zero = 1;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int lcount = 0;
        while (*fmt == 'l') { lcount++; fmt++; }
        if (*fmt == 'z') { lcount = 1; fmt++; }
        char c = *fmt ? *fmt++ : '\0';
        if (c == '%') {
            fmt_put(out, cap, &pos, '%');
        } else if (c == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = 0;
            while (s[n]) n++;
            int pad = width > n ? width - n : 0;
            while (pad-- > 0) fmt_put(out, cap, &pos, ' ');
            while (*s) fmt_put(out, cap, &pos, *s++);
        } else if (c == 'c') {
            fmt_put(out, cap, &pos, (char)va_arg(ap, int));
        } else if (c == 'd' || c == 'i') {
            long long v;
            if (lcount >= 2) v = va_arg(ap, long long);
            else if (lcount == 1) v = va_arg(ap, long);
            else v = va_arg(ap, int);
            if (v < 0) {
                fmt_put(out, cap, &pos, '-');
                fmt_uint(out, cap, &pos, 0ULL - (unsigned long long)v, 10, 0, 0, 0);
            } else {
                fmt_uint(out, cap, &pos, (unsigned long long)v, 10, 0, width, zero);
            }
        } else if (c == 'u' || c == 'x' || c == 'X') {
            unsigned long long v;
            if (lcount >= 2) v = va_arg(ap, unsigned long long);
            else if (lcount == 1) v = va_arg(ap, unsigned long);
            else v = va_arg(ap, unsigned int);
            int base = (c == 'u') ? 10 : 16;
            fmt_uint(out, cap, &pos, v, base, c == 'X', width, zero);
        } else if (c == 'p') {
            unsigned long v = (unsigned long)va_arg(ap, void *);
            fmt_put(out, cap, &pos, '0');
            fmt_put(out, cap, &pos, 'x');
            fmt_uint(out, cap, &pos, v, 16, 0, 0, 0);
        } else if (c == 'f' || c == 'g' || c == 'e') {
            double d = va_arg(ap, double);
            fmt_double(out, cap, &pos, d);
        } else {
            fmt_put(out, cap, &pos, '%');
            if (c) fmt_put(out, cap, &pos, c);
        }
    }
    if (cap > 0)
        out[pos < cap ? pos : cap - 1] = '\0';
    return (int)pos;
}

int wc_port_snprintf(char *out, unsigned long cap, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int r = wc_port_vsnprintf(out, cap, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

int wc_port_sprintf(char *out, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int r = wc_port_vsnprintf(out, 0x7fffffffUL, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

int wc_port_sscanf(const char *str, const char *fmt, ...)
{
    /* Used only for DUK_STR_FMT_PTR ("%p") in pointer parsing. */
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int done = 0;
    while (*fmt) {
        if (*fmt != '%') {
            if (*str != *fmt) break;
            str++; fmt++; continue;
        }
        fmt++;
        if (*fmt == 'p') {
            unsigned long v = 0;
            while (*str == ' ') str++;
            if (str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) str += 2;
            int digits = 0;
            for (;;) {
                int d;
                if (*str >= '0' && *str <= '9') d = *str - '0';
                else if (*str >= 'a' && *str <= 'f') d = *str - 'a' + 10;
                else if (*str >= 'A' && *str <= 'F') d = *str - 'A' + 10;
                else break;
                v = v * 16 + (unsigned)d;
                str++; digits++;
            }
            if (digits) {
                void **pp = va_arg(ap, void **);
                if (pp) *pp = (void *)v;
                done++;
            }
            fmt++;
        } else {
            /* consume a simple literal conversion if ever reached */
            fmt++;
            done++;
        }
    }
    __builtin_va_end(ap);
    return done;
}

/* --- script execution deadline (infinite-loop protection) --------------- */

void wc_port_set_deadline(unsigned long ticks)
{
    wc_deadline = ticks;
}

int wc_port_exec_timeout(void *udata)
{
    (void)udata;
    return wc_deadline != 0 && wc_ticks() > wc_deadline;
}

/* --- Date provider ------------------------------------------------------ */

double wc_port_now(void)
{
    return (double)wc_ticks() * 10.0;
}

/* Duktape's fatal handler: an internal error (corrupted heap, failed assert)
 * that no script try/catch can catch. It must not kill the browser: write the
 * error to the console (stderr), count it, and return so the page shows what it
 * can. The count is read by the page health chip as a JS error. */
static unsigned long wc_fatal_count;

unsigned long wc_port_fatal_count(void)
{
    return wc_fatal_count;
}

void wc_port_reset_fatal(void)
{
    wc_fatal_count = 0;
}

void wc_port_fatal(void *udata, const char *msg)
{
    (void)udata;
    wc_fatal_count++;
    /* Do not flood the console if the heap keeps failing. */
    if (wc_fatal_count <= 8) {
        static const char pfx[] = "js: erreur fatale interne (le navigateur continue): ";
        wc_write(2, pfx, sizeof pfx - 1);
        if (msg) {
            unsigned long n = 0;
            while (msg[n]) n++;
            wc_write(2, msg, n);
        }
        wc_write(2, "\n", 1);
    }
}

/* --- Math (SSE2 double, no libm) ---------------------------------------- */

typedef union { double d; unsigned long u; } dbit;

static double d_abs(double x)
{
    dbit v;
    v.d = x;
    v.u &= ~(1UL << 63);
    return v.d;
}

double fabs(double x) { return d_abs(x); }

static double d_trunc(double x)
{
    if (x != x || x > 9.0e18 || x < -9.0e18)
        return x;
    return (double)(long long)x;
}

double trunc(double x) { return d_trunc(x); }

double floor(double x)
{
    if (x != x || x > 9.0e18 || x < -9.0e18)
        return x;
    double t = d_trunc(x);
    if (t > x)
        t -= 1.0;
    return t;
}

double ceil(double x)
{
    if (x != x || x > 9.0e18 || x < -9.0e18)
        return x;
    double t = d_trunc(x);
    if (t < x)
        t += 1.0;
    return t;
}

static double d_ldexp(double x, int e)
{
    dbit v;
    v.d = x;
    int ex = (int)((v.u >> 52) & 0x7fful);
    if (ex == 0 || ex == 2047)
        return x;
    ex += e;
    if (ex <= 0) return 0.0;
    if (ex >= 2047) return x > 0 ? 1.0 / 0.0 : -1.0 / 0.0;
    v.u = (v.u & ~(0x7ffUL << 52)) | ((unsigned long)ex << 52);
    return v.d;
}

double sqrt(double x)
{
    double r;
    __asm__ ("sqrtsd %1, %0" : "=x"(r) : "x"(x));
    return r;
}

double exp(double x)
{
    if (x != x)
        return x;
    if (x > 709.0)
        return 1.0 / 0.0;
    if (x < -745.0)
        return 0.0;
    const double ln2 = 0.6931471805599453094;
    int k = (int)(x / ln2 + (x >= 0 ? 0.5 : -0.5));
    double r = x - (double)k * ln2;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i < 16; i++) {
        term *= r / (double)i;
        sum += term;
    }
    return d_ldexp(sum, k);
}

double log(double x)
{
    if (x != x || x < 0.0)
        return 0.0 / 0.0;
    if (x == 0.0)
        return -1.0 / 0.0;
    dbit v;
    v.d = x;
    int e = (int)((v.u >> 52) & 0x7fful) - 1023;
    if ((v.u >> 52 & 0x7fful) == 0) {
        /* subnormal: scale up */
        v.d = x * 18014398509481984.0; /* 2^54 */
        e = (int)((v.u >> 52) & 0x7fful) - 1023 - 54;
    }
    v.u = (v.u & ~(0x7ffUL << 52)) | (1023UL << 52);
    double m = v.d;
    if (m > 1.4142135623730951) {
        m *= 0.5;
        e++;
    }
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z;
    double term = z, sum = 0.0;
    for (int i = 1; i < 30; i += 2) {
        sum += term / (double)i;
        term *= z2;
    }
    return 2.0 * sum + (double)e * 0.6931471805599453094;
}

double log10(double x) { return log(x) * 0.43429448190325182765; }
double log2(double x) { return log(x) * 1.44269504088896340736; }

double pow(double x, double y)
{
    if (y == 0.0)
        return 1.0;
    if (y == 1.0)
        return x;
    if (y == (double)(long long)y && y > -64.0 && y < 64.0) {
        long long n = (long long)y;
        double r = 1.0, b = x;
        int neg = n < 0;
        unsigned long un = (unsigned long)(neg ? -n : n);
        while (un) {
            if (un & 1) r *= b;
            b *= b;
            un >>= 1;
        }
        return neg ? 1.0 / r : r;
    }
    if (x < 0.0)
        return 0.0 / 0.0;
    if (x == 0.0)
        return y > 0 ? 0.0 : 1.0 / 0.0;
    return exp(y * log(x));
}

double sin(double x)
{
    const double twopi = 6.2831853071795864769;
    x = x - twopi * floor(x / twopi);
    if (x > 3.14159265358979323846) x -= twopi;
    double term = x, sum = x;
    for (int i = 1; i < 14; i++) {
        term *= -x * x / (double)((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}

double cos(double x)
{
    const double twopi = 6.2831853071795864769;
    x = x - twopi * floor(x / twopi);
    double term = 1.0, sum = 1.0;
    for (int i = 1; i < 14; i++) {
        term *= -x * x / (double)((2 * i - 1) * (2 * i));
        sum += term;
    }
    return sum;
}

double tan(double x) { return sin(x) / cos(x); }

static double d_atan(double x)
{
    if (x != x)
        return x;
    int neg = x < 0;
    if (neg) x = -x;
    int inv = 0;
    if (x > 1.0) { x = 1.0 / x; inv = 1; }
    int shift = 0;
    if (x > 0.4142135623730951) {
        x = (x - 1.0) / (x + 1.0);
        shift = 1;
    }
    double x2 = x * x, term = x, sum = 0.0;
    for (int i = 1; i < 30; i += 2) {
        sum += term / (double)i;
        term *= -x2;
    }
    if (shift) sum += 0.78539816339744830962;
    if (inv) sum = 1.57079632679489661923 - sum;
    return neg ? -sum : sum;
}

double atan(double x) { return d_atan(x); }

double atan2(double y, double x)
{
    if (x > 0.0) return d_atan(y / x);
    if (x < 0.0) return d_atan(y / x) + (y >= 0.0 ? 3.14159265358979323846 : -3.14159265358979323846);
    if (y > 0.0) return 1.57079632679489661923;
    if (y < 0.0) return -1.57079632679489661923;
    return 0.0;
}

double asin(double x)
{
    if (x > 1.0 || x < -1.0)
        return 0.0 / 0.0;
    return atan2(x, sqrt(1.0 - x * x));
}

double acos(double x)
{
    if (x > 1.0 || x < -1.0)
        return 0.0 / 0.0;
    return 1.57079632679489661923 - asin(x);
}

double fmod(double x, double y)
{
    if (y == 0.0 || x != x || y != y)
        return 0.0 / 0.0;
    double q = d_trunc(x / y);
    double r = x - q * y;
    if (d_abs(r) >= d_abs(y))
        r -= d_trunc(r / y) * y;
    return r;
}

double cbrt(double x)
{
    if (x == 0.0 || x != x)
        return x;
    if (x < 0.0)
        return -pow(-x, 1.0 / 3.0);
    return pow(x, 1.0 / 3.0);
}
