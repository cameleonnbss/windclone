/* WindClone — freestanding glue for the toybox-derived applets in /bin.
 *
 * The applets under src/user/toy/ are adapted from toybox 0.8.12
 * (https://landley.net/toybox, 0BSD licence, see vendor/toybox/LICENSE.txt).
 * toybox assumes a host libc (stdio, malloc, getopt, regex...).  This header
 * provides the small subset those applets need on WindClone: a formatted
 * writer, a getopt-style option scanner, bounded text helpers and error
 * reporting over the wcabi system calls.  Everything is static inline or
 * static so each applet that includes it keeps only what it uses.
 *
 * Modifications for WindClone are documented in docs/CREDITS.md; the applet
 * sources keep their original copyright and 0BSD notice.
 *
 * SPDX-License-Identifier: 0BSD
 */
#ifndef WINDCLONE_TOY_COMPAT_H
#define WINDCLONE_TOY_COMPAT_H

#include <stdarg.h>
#include "utools.h"

typedef unsigned long long tb_u64;
typedef long long tb_i64;

/* ---- small string helpers -------------------------------------------- */

static inline int tb_streq(const char *a, const char *b)
{
    if (a == NULL || b == NULL)
        return 0;
    return wc_streq(a, b);
}

static inline int tb_strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline int tb_strncmp(const char *a, const char *b, unsigned long n)
{
    while (n > 0 && *a != '\0' && *a == *b) {
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline const char *tb_strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return s;
        if (*s == '\0')
            return NULL;
    }
}

static inline const char *tb_strrchr(const char *s, int c)
{
    const char *last = NULL;
    for (;; s++) {
        if (*s == (char)c)
            last = s;
        if (*s == '\0')
            return last;
    }
}

static inline unsigned long tb_strlen(const char *s)
{
    return s == NULL ? 0 : wc_strlen(s);
}

static inline void tb_memcpy(void *dst, const void *src, unsigned long n)
{
    char *d = (char *)dst;
    const char *s = (const char *)src;
    while (n-- > 0)
        *d++ = *s++;
}

static inline void tb_memset(void *dst, int c, unsigned long n)
{
    char *d = (char *)dst;
    while (n-- > 0)
        *d++ = (char)c;
}

static inline int tb_memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (unsigned long i = 0; i < n; i++) {
        if (x[i] != y[i])
            return (int)x[i] - (int)y[i];
    }
    return 0;
}

static inline int tb_isdigit(int c)
{
    return c >= '0' && c <= '9';
}

static inline int tb_isspace(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' ||
           c == '\r';
}

/* ---- error reporting -------------------------------------------------- */

extern const char *tb_cur_tool;

static inline void tb_write_all(long fd, const void *data, unsigned long len)
{
    const char *p = (const char *)data;
    while (len > 0) {
        long w = wc_write(fd, p, len);
        if (w <= 0)
            return;
        p += w;
        len -= (unsigned long)w;
    }
}

static inline unsigned long tb_read_all(long fd, void *buf, unsigned long cap)
{
    char *p = (char *)buf;
    unsigned long n = 0;
    while (n < cap) {
        long r = wc_read(fd, p + n, cap - n);
        if (r <= 0)
            break;
        n += (unsigned long)r;
    }
    return n;
}

static inline const char *tb_errstr(long err)
{
    if (err < 0)
        err = -err;
    switch (err) {
    case -WC_ENOENT: return "No such file or directory";
    case -WC_EPERM: return "Operation not permitted";
    case -WC_EACCES: return "Permission denied";
    case -WC_EISDIR: return "Is a directory";
    case -WC_ENOTDIR: return "Not a directory";
    case -WC_EEXIST: return "File exists";
    case -WC_ENOTEMPTY: return "Directory not empty";
    case -WC_EMFILE: return "Too many open files";
    case -WC_ENOMEM: return "Out of memory";
    case -WC_EINVAL: return "Invalid argument";
    case -WC_EBADF: return "Bad file descriptor";
    case -WC_ENOSPC: return "No space left on device";
    default: return "System error";
    }
}

/* ---- formatted output ------------------------------------------------- */

struct tb_sink {
    long fd;         /* used when buf == NULL */
    char *buf;       /* buffer mode when non-NULL */
    int cap;
    int len;         /* total bytes the format wanted to write */
    char tmp[256];
    int tn;
};

static inline void tb_sk_flush(struct tb_sink *s)
{
    if (s->fd >= 0 && s->tn > 0)
        tb_write_all(s->fd, s->tmp, (unsigned long)s->tn);
    s->tn = 0;
}

static inline void tb_sk_putc(struct tb_sink *s, char c)
{
    if (s->buf != NULL) {
        if (s->len < s->cap - 1)
            s->buf[s->len] = c;
        s->len++;
        return;
    }
    s->tmp[s->tn++] = c;
    if (s->tn == (int)sizeof s->tmp)
        tb_sk_flush(s);
}

static inline void tb_sk_puts_n(struct tb_sink *s, const char *p, unsigned long n)
{
    if (s->buf != NULL) {
        for (unsigned long i = 0; i < n; i++)
            tb_sk_putc(s, p[i]);
        return;
    }
    if (s->tn + (int)n >= (int)sizeof s->tmp) {
        tb_sk_flush(s);
        if (n >= sizeof s->tmp) {
            tb_write_all(s->fd, p, n);
            return;
        }
    }
    for (unsigned long i = 0; i < n; i++)
        s->tmp[s->tn++] = p[i];
}

static inline void tb_sk_pad(struct tb_sink *s, char c, int n)
{
    while (n-- > 0)
        tb_sk_putc(s, c);
}

static inline void tb_sk_number(struct tb_sink *s, unsigned long long v, int base,
                         int upper, int neg, int plus, int space, int alt,
                         int width, int left, int zero, int prec, int hasprec)
{
    char digits[32];
    const char *hexl = "0123456789abcdef";
    const char *hexu = "0123456789ABCDEF";
    int n = 0;
    char prefix[3];
    int plen = 0;

    if (v == 0) {
        if (!(hasprec && prec == 0))
            digits[n++] = '0';
    } else {
        while (v > 0) {
            unsigned d = (unsigned)(v % (unsigned)base);
            digits[n++] = upper ? hexu[d] : hexl[d];
            v /= (unsigned)base;
        }
    }
    if (neg)
        prefix[plen++] = '-';
    else if (plus)
        prefix[plen++] = '+';
    else if (space)
        prefix[plen++] = ' ';
    if (alt && base == 16 && (n != 1 || digits[0] != '0')) {
        prefix[plen++] = '0';
        prefix[plen++] = upper ? 'X' : 'x';
    } else if (alt && base == 8) {
        if (n == 0 || digits[n - 1] != '0') {
            digits[n++] = '0';
        }
    }
    int total = plen + n;
    if (hasprec && prec > n)
        total += prec - n;
    int pad = width > total ? width - total : 0;
    if (!left && !zero)
        tb_sk_pad(s, ' ', pad);
    for (int i = 0; i < plen; i++)
        tb_sk_putc(s, prefix[i]);
    if (!left && zero)
        tb_sk_pad(s, '0', pad);
    if (hasprec && prec > n)
        tb_sk_pad(s, '0', prec - n);
    while (n > 0)
        tb_sk_putc(s, digits[--n]);
    if (left)
        tb_sk_pad(s, ' ', pad);
}

static inline void tb_vfmt(struct tb_sink *s, const char *fmt, va_list ap)
{
    for (const char *f = fmt; *f != '\0'; f++) {
        if (*f != '%') {
            tb_sk_putc(s, *f);
            continue;
        }
        f++;
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '+') plus = 1;
            else if (*f == ' ') space = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        int width = 0;
        if (*f == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left = 1;
                width = -width;
            }
            f++;
        } else {
            while (tb_isdigit(*f)) {
                width = width * 10 + (*f - '0');
                f++;
            }
        }
        int prec = 0, hasprec = 0;
        if (*f == '.') {
            hasprec = 1;
            f++;
            if (*f == '*') {
                prec = va_arg(ap, int);
                f++;
            } else {
                while (tb_isdigit(*f)) {
                    prec = prec * 10 + (*f - '0');
                    f++;
                }
            }
        }
        int lng = 0;   /* 0 int, 1 long, 2 long long */
        for (;; f++) {
            if (*f == 'l') lng++;
            else if (*f == 'h' || *f == 'z' || *f == 't' || *f == 'j') {
                if (lng < 1)
                    lng = 1;
            } else break;
        }
        char conv = *f;
        if (conv == '\0')
            break;
        if (conv == '%') {
            tb_sk_putc(s, '%');
        } else if (conv == 'c') {
            char c = (char)va_arg(ap, int);
            if (!left)
                tb_sk_pad(s, ' ', width > 1 ? width - 1 : 0);
            tb_sk_putc(s, c);
            if (left)
                tb_sk_pad(s, ' ', width > 1 ? width - 1 : 0);
        } else if (conv == 's') {
            const char *str = va_arg(ap, const char *);
            if (str == NULL)
                str = "(null)";
            unsigned long n = wc_strlen(str);
            if (hasprec && (int)n > prec)
                n = (unsigned long)prec;
            int pad = width > (int)n ? width - (int)n : 0;
            if (!left)
                tb_sk_pad(s, ' ', pad);
            tb_sk_puts_n(s, str, n);
            if (left)
                tb_sk_pad(s, ' ', pad);
        } else if (conv == 'd' || conv == 'i') {
            long long v;
            if (lng >= 2) v = va_arg(ap, long long);
            else v = (long long)va_arg(ap, long);
            int neg = v < 0;
            unsigned long long mag = neg ? 0ULL - (unsigned long long)v : (unsigned long long)v;
            tb_sk_number(s, mag, 10, 0, neg, plus, space, 0, width, left,
                         zero && !hasprec, prec, hasprec);
        } else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
            unsigned long long v;
            if (lng >= 2) v = va_arg(ap, unsigned long long);
            else v = (unsigned long long)va_arg(ap, unsigned long);
            int base = conv == 'o' ? 8 : conv == 'u' ? 10 : 16;
            tb_sk_number(s, v, base, conv == 'X', 0, 0, 0,
                         alt && conv != 'u', width, left, zero && !hasprec,
                         prec, hasprec);
        } else if (conv == 'p') {
            unsigned long long v = (unsigned long long)va_arg(ap, void *);
            tb_sk_puts_n(s, "0x", 2);
            tb_sk_number(s, v, 16, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0);
        } else {
            tb_sk_putc(s, '%');
            tb_sk_putc(s, conv);
        }
    }
}

static inline void tb_vprintf_fd(long fd, const char *fmt, va_list ap)
{
    struct tb_sink s;
    s.fd = fd;
    s.buf = NULL;
    s.cap = 0;
    s.len = 0;
    s.tn = 0;
    tb_vfmt(&s, fmt, ap);
    tb_sk_flush(&s);
}

static inline void tb_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    tb_vprintf_fd(STDOUT_FILENO, fmt, ap);
    va_end(ap);
}

static inline void tb_eprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    tb_vprintf_fd(STDERR_FILENO, fmt, ap);
    va_end(ap);
}

static inline int tb_snprintf(char *buf, int cap, const char *fmt, ...)
{
    struct tb_sink s;
    s.fd = -1;
    s.buf = buf;
    s.cap = cap;
    s.len = 0;
    s.tn = 0;
    va_list ap;
    va_start(ap, fmt);
    tb_vfmt(&s, fmt, ap);
    va_end(ap);
    if (cap > 0)
        buf[s.len < cap ? s.len : cap - 1] = '\0';
    return s.len;
}

static inline void tb_putc(int c)
{
    char ch = (char)c;
    tb_write_all(STDOUT_FILENO, &ch, 1);
}

static inline void tb_puts(const char *s)
{
    if (s != NULL)
        tb_write_all(STDOUT_FILENO, s, wc_strlen(s));
}

static inline void tb_puts_n(const char *s, unsigned long n)
{
    tb_write_all(STDOUT_FILENO, s, n);
}

static inline void tb_eputs(const char *s)
{
    if (s != NULL)
        tb_write_all(STDERR_FILENO, s, wc_strlen(s));
}

/* Error lines look like toybox's: "tool: message: system reason". */
static inline void tb_error(const char *fmt, ...)
{
    char buf[512];
    struct tb_sink s;
    s.fd = -1;
    s.buf = buf;
    s.cap = (int)sizeof buf;
    s.len = 0;
    s.tn = 0;
    tb_sk_puts_n(&s, tb_cur_tool, wc_strlen(tb_cur_tool));
    tb_sk_puts_n(&s, ": ", 2);
    va_list ap;
    va_start(ap, fmt);
    tb_vfmt(&s, fmt, ap);
    va_end(ap);
    buf[s.len < (int)sizeof buf ? s.len : (int)sizeof buf - 1] = '\0';
    tb_eputs(buf);
    tb_eputs("\n");
}

static inline void tb_perror(const char *what, long err)
{
    tb_error("%s: %s", what, tb_errstr(err));
}

/* ---- number parsing --------------------------------------------------- */

static inline long long tb_strtoll(const char *s, const char **end, int base)
{
    const char *p = s;
    int neg = 0;
    unsigned long long v = 0;
    while (tb_isspace(*p))
        p++;
    if (*p == '-' || *p == '+') {
        neg = *p == '-';
        p++;
    }
    if (base == 0) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            base = 16;
            p += 2;
        } else if (p[0] == '0') {
            base = 8;
            p++;
        } else {
            base = 10;
        }
    } else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    for (;; p++) {
        int d;
        if (*p >= '0' && *p <= '9') d = *p - '0';
        else if (*p >= 'a' && *p <= 'z') d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'Z') d = *p - 'A' + 10;
        else break;
        if (d >= base)
            break;
        v = v * (unsigned long long)base + (unsigned long long)d;
    }
    if (end != NULL)
        *end = p;
    return neg ? -(long long)v : (long long)v;
}

static inline long tb_atol(const char *s)
{
    return (long)tb_strtoll(s, NULL, 10);
}

static inline unsigned long long tb_atoull(const char *s)
{
    return (unsigned long long)tb_strtoll(s, NULL, 10);
}

/* ---- option scanning (getopt-like, short options only) ---------------- */

extern int tb_opta, tb_optb, tb_optc;
extern char **tb_optargv;

static inline void tb_getopt_init(int argc, char **argv)
{
    tb_optargv = argv;
    tb_opta = argc;
    tb_optb = 1;
    tb_optc = 1;
}

/* Returns the option letter, '?' for unknown, ':' for missing argument, -1 at
 * end.  Remaining operands start at tb_optc. */
static inline int tb_getopt(const char *opts, const char **arg)
{
    if (arg != NULL)
        *arg = NULL;
    if (tb_optb == 1) {
        if (tb_optc >= tb_opta)
            return -1;
        const char *a = tb_optargv[tb_optc];
        if (a[0] != '-' || a[1] == '\0') {
            tb_opta = tb_optc;      /* stop at first operand */
            return -1;
        }
        if (a[1] == '-' && a[2] == '\0') {
            tb_optc++;
            tb_opta = tb_optc;
            return -1;
        }
        tb_optb = 1;
    }
    const char *cur = tb_optargv[tb_optc];
    char c = cur[tb_optb];
    const char *p = tb_strchr(opts, c);
    tb_optb++;
    if (p == NULL) {
        if (cur[tb_optb] == '\0') {
            tb_optc++;
            tb_optb = 1;
        }
        return '?';
    }
    int needs = p[1] == ':';
    if (needs) {
        if (cur[tb_optb] != '\0') {
            if (arg != NULL)
                *arg = &cur[tb_optb];
            tb_optc++;
            tb_optb = 1;
        } else if (tb_optc + 1 < tb_opta) {
            if (arg != NULL)
                *arg = tb_optargv[tb_optc + 1];
            tb_optc += 2;
            tb_optb = 1;
        } else {
            tb_optc++;
            tb_optb = 1;
            return ':';
        }
    } else if (cur[tb_optb] == '\0') {
        tb_optc++;
        tb_optb = 1;
    }
    return (unsigned char)c;
}

/* Number of operands left and the operand array after tb_getopt stopped. */
static inline int tb_opt_count(int argc, char **argv)
{
    (void)argv;
    return argc - tb_optc < 0 ? 0 : argc - tb_optc;
}

/* ---- file helpers ----------------------------------------------------- */

/* Open a file or "-" for reading.  Returns fd or negative -WC_*. */
static inline long tb_open_ro(const char *path)
{
    if (path == NULL || tb_streq(path, "-"))
        return STDIN_FILENO;
    return wc_open(path);
}

static inline void tb_close_ro(long fd)
{
    if (fd > 2)
        wc_close(fd);
}

/* Read a whole file into buf (up to cap bytes).  Returns byte count or
 * negative -WC_* on open failure. */
static inline long tb_read_file(const char *path, char *buf, long cap)
{
    long fd = tb_open_ro(path);
    if (fd < 0)
        return fd;
    long n = (long)tb_read_all(fd, buf, (unsigned long)cap);
    tb_close_ro(fd);
    return n;
}

/* Read one line (without the newline) from a cookie reader. */
struct tb_lines {
    long fd;
    char buf[2048];
    int len;
    int pos;
};

static inline void tb_lines_init(struct tb_lines *r, long fd)
{
    r->fd = fd;
    r->len = 0;
    r->pos = 0;
}

/* Returns 1 when a line was read, 0 at EOF.  The line is truncated to cap-1
 * bytes; a longer physical line is consumed whole. */
static inline int tb_getline(struct tb_lines *r, char *out, int cap)
{
    int n = 0, got = 0;
    for (;;) {
        if (r->pos >= r->len) {
            long k = wc_read(r->fd, r->buf, sizeof r->buf);
            if (k <= 0)
                break;
            r->len = (int)k;
            r->pos = 0;
        }
        got = 1;
        char c = r->buf[r->pos++];
        if (c == '\n')
            break;
        if (n < cap - 1)
            out[n++] = c;
    }
    if (cap > 0)
        out[n] = '\0';
    return got;
}

#endif
