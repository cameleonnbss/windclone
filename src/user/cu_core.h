/* WindClone — shared pure helpers for the extra coreutils (0.1.575).
 *
 * No syscalls here: the same code compiles into the freestanding multi-call
 * /bin/cu tools and into the host test tests/cxx/cu_test.c.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CU_CORE_H
#define WINDCLONE_CU_CORE_H

#include <stdint.h>

/* Copy the POSIX basename of path into out (bounded, NUL-terminated). */
static inline void cub_basename_copy(const char *path, char *out, int cap)
{
    int n = 0;
    if (cap <= 0)
        return;
    if (path == NULL || path[0] == '\0') {
        out[0] = '.';
        out[1 < cap ? 1 : 0] = '\0';
        return;
    }
    int len = 0;
    while (path[len] != '\0')
        len++;
    int end = len;
    while (end > 1 && path[end - 1] == '/')
        end--;
    if (end == 1 && path[0] == '/') {
        out[0] = '/';
        out[1 < cap ? 1 : 0] = '\0';
        return;
    }
    int b = end;
    while (b > 0 && path[b - 1] != '/')
        b--;
    for (int i = b; i < end && n < cap - 1; i++)
        out[n++] = path[i];
    out[n] = '\0';
}

/* Copy the POSIX dirname of path into out (bounded, NUL-terminated). */
static inline void cub_dirname_copy(const char *path, char *out, int cap)
{
    int n = 0;
    if (cap <= 0)
        return;
    if (path == NULL || path[0] == '\0') {
        out[0] = '.';
        out[1 < cap ? 1 : 0] = '\0';
        return;
    }
    int len = 0;
    while (path[len] != '\0')
        len++;
    int end = len;
    while (end > 1 && path[end - 1] == '/')
        end--;
    int slash = end;
    while (slash > 0 && path[slash - 1] != '/')
        slash--;
    if (slash == 0) {
        out[0] = '.';
        out[1 < cap ? 1 : 0] = '\0';
        return;
    }
    while (slash > 1 && path[slash - 1] == '/')
        slash--;
    for (int i = 0; i < slash && n < cap - 1; i++)
        out[n++] = path[i];
    out[n] = '\0';
}

/* Fill out[] with first, first+inc, ... up to last (inclusive).  Returns the
 * count, or -1 for inc == 0. */
static inline int cub_seq(long first, long inc, long last, long *out, int cap)
{
    if (inc == 0)
        return -1;
    int n = 0;
    if (inc > 0) {
        for (long v = first; v <= last && n < cap; v += inc)
            out[n++] = v;
    } else {
        for (long v = first; v >= last && n < cap; v += inc)
            out[n++] = v;
    }
    return n;
}

/* Parse a cut-style list ("1,3-5,8-") into sel[1..max].  Returns 0 on success,
 * -1 on an empty or malformed list. */
static inline int cub_parse_list(const char *list, unsigned char *sel, int max)
{
    for (int i = 0; i <= max; i++)
        sel[i] = 0;
    if (list == NULL)
        return -1;
    const char *p = list;
    int any = 0;
    while (*p != '\0') {
        while (*p == ',' || *p == ' ')
            p++;
        if (*p == '\0')
            break;
        long a = 0, b = 0;
        int has = 0;
        while (*p >= '0' && *p <= '9') {
            a = a * 10 + (*p - '0');
            p++;
            has = 1;
        }
        if (!has)
            return -1;
        if (*p == '-') {
            p++;
            if (*p >= '0' && *p <= '9') {
                while (*p >= '0' && *p <= '9') {
                    b = b * 10 + (*p - '0');
                    p++;
                }
            } else {
                b = max;
            }
        } else {
            b = a;
        }
        if (a < 1 || b < 1 || a > b)
            return -1;
        if (b > max)
            b = max;
        if (a <= max)
            for (long i = a; i <= b; i++)
                sel[i] = 1;
        any = 1;
        if (*p == ',')
            p++;
        else if (*p != '\0' && *p != ' ')
            return -1;
    }
    return any ? 0 : -1;
}

static inline int cub_set_match(const char *p, const char *name)
{
    while (*p != '\0' && *name != '\0' && *p == *name) {
        p++;
        name++;
    }
    return *p == '\0' && *name == '\0';
}

/* Expand a tr set (ranges a-z, classes [:lower:] [:upper:] [:digit:]
 * [:alpha:] [:space:], escapes \n \t \r \\).  Returns length or -1. */
static inline int cub_tr_expand(const char *set, unsigned char *out, int cap)
{
    int n = 0;
    int i = 0;
    while (set[i] != '\0') {
        if (set[i] == '\\' && set[i + 1] != '\0') {
            char c = set[i + 1];
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c == '0') c = '\0';
            if (n >= cap) return -1;
            out[n++] = (unsigned char)c;
            i += 2;
            continue;
        }
        if (set[i] == '[' && set[i + 1] == ':') {
            const char *rest = set + i + 2;
            const char *end = rest;
            while (*end != '\0' && !(*end == ':' && end[1] == ']')) end++;
            if (*end == '\0') return -1;
            int clen = (int)(end - rest);
            char cls[16];
            if (clen >= (int)sizeof cls) return -1;
            for (int k = 0; k < clen; k++) cls[k] = rest[k];
            cls[clen] = '\0';
            for (int c = 1; c < 128; c++) {
                int hit = 0;
                if (cub_set_match(cls, "lower")) hit = (c >= 'a' && c <= 'z');
                else if (cub_set_match(cls, "upper")) hit = (c >= 'A' && c <= 'Z');
                else if (cub_set_match(cls, "digit")) hit = (c >= '0' && c <= '9');
                else if (cub_set_match(cls, "alpha")) hit = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
                else if (cub_set_match(cls, "alnum")) hit = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'));
                else if (cub_set_match(cls, "space")) hit = (c == ' ' || (c >= '\t' && c <= '\r'));
                else return -1;
                if (hit) {
                    if (n >= cap) return -1;
                    out[n++] = (unsigned char)c;
                }
            }
            i = (int)(end - set) + 2;
            continue;
        }
        if (set[i + 1] == '-' && set[i + 2] != '\0') {
            unsigned char a = (unsigned char)set[i];
            unsigned char b = (unsigned char)set[i + 2];
            if (a > b) return -1;
            for (int c = a; c <= b; c++) {
                if (n >= cap) return -1;
                out[n++] = (unsigned char)c;
            }
            i += 3;
            continue;
        }
        if (n >= cap) return -1;
        out[n++] = (unsigned char)set[i++];
    }
    return n;
}

static inline long cub_atol(const char *s)
{
    long v = 0;
    int neg = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-' || *s == '+') {
        neg = *s == '-';
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return neg ? -v : v;
}

static inline int cub_putc(char *out, int cap, int *o, char c)
{
    if (*o >= cap - 1)
        return -1;
    out[(*o)++] = c;
    return 0;
}

static inline int cub_emit_pad(char *out, int cap, int *o, char c, int n)
{
    while (n-- > 0)
        if (cub_putc(out, cap, o, c) != 0)
            return -1;
    return 0;
}

/* Small printf used by /bin/printf: %[ flags ][width][.prec] spec with specs
 * s d i u x X o c % and flags '-' '0' '+' and width/precision digits.
 * Arguments are strings (the way the shell hands them over).  Returns the
 * output length, or -1 on overflow/bad format. */
static inline int cub_printf(char *out, int cap, const char *fmt,
                             const char *const *args, int nargs)
{
    int o = 0;
    int ai = 0;
    if (cap <= 0)
        return -1;
    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p == '\\') {
            char e = p[1];
            if (e == '\0') {
                if (cub_putc(out, cap, &o, '\\') != 0) { out[o] = '\0'; return -1; }
                break;
            }
            p++;
            char c = e;
            if (e >= '0' && e <= '7') {
                /* POSIX printf octal escape: 1 to 3 digits, including \0. */
                int v = e - '0';
                int digits = 1;
                while (digits < 3 && p[1] >= '0' && p[1] <= '7') {
                    v = v * 8 + (p[1] - '0');
                    p++;
                    digits++;
                }
                c = (char)(v & 0xff);
            } else if (e == 'n') c = '\n';
            else if (e == 't') c = '\t';
            else if (e == 'r') c = '\r';
            else if (e == 'a') c = '\a';
            else if (e == 'b') c = '\b';
            else if (e == 'f') c = '\f';
            else if (e == 'v') c = '\v';
            else if (e == 'e') c = 27;
            if (cub_putc(out, cap, &o, c) != 0) { out[o] = '\0'; return -1; }
            continue;
        }
        if (*p != '%') {
            if (cub_putc(out, cap, &o, *p) != 0) { out[o] = '\0'; return -1; }
            continue;
        }
        p++;
        int left = 0, zero = 0, plus = 0;
        while (*p == '-' || *p == '0' || *p == '+') {
            if (*p == '-') left = 1;
            else if (*p == '0') zero = 1;
            else plus = 1;
            p++;
        }
        int width = 0;
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }
        int prec = -1;
        if (*p == '.') {
            p++;
            prec = 0;
            while (*p >= '0' && *p <= '9') {
                prec = prec * 10 + (*p - '0');
                p++;
            }
        }
        char spec = *p;
        if (spec == '\0')
            return -1;
        char tmp[64];
        const char *emit = tmp;
        int tn = 0;
        int emitn = 0;
        const char *arg = ai < nargs ? args[ai++] : "";
        if (spec == '%') {
            tmp[tn++] = '%';
        } else if (spec == 's') {
            int al = 0;
            while (arg[al] != '\0') al++;
            if (prec >= 0 && prec < al) al = prec;
            emit = arg;
            emitn = al;
        } else if (spec == 'c') {
            tmp[tn++] = arg[0] != '\0' ? arg[0] : '\0';
        } else if (spec == 'd' || spec == 'i' || spec == 'u' ||
                   spec == 'x' || spec == 'X' || spec == 'o') {
            int signed_form = (spec == 'd' || spec == 'i');
            long sv = cub_atol(arg);
            unsigned long uv = signed_form ? (unsigned long)sv : (unsigned long)sv;
            int neg = 0;
            if (signed_form && sv < 0) {
                neg = 1;
                uv = (unsigned long)(-sv);
            }
            char digits[32];
            int dn = 0;
            unsigned base = spec == 'x' || spec == 'X' ? 16 : spec == 'o' ? 8 : 10;
            const char *hex = spec == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            if (uv == 0)
                digits[dn++] = '0';
            while (uv > 0) {
                digits[dn++] = hex[uv % base];
                uv /= base;
            }
            if (neg) tmp[tn++] = '-';
            else if ((plus || signed_form) && spec != 'u' && spec != 'x' &&
                     spec != 'X' && spec != 'o' && (plus || signed_form)) {
                if (plus) tmp[tn++] = '+';
            }
            for (int k = dn - 1; k >= 0 && tn < (int)sizeof tmp; k--)
                tmp[tn++] = digits[k];
        } else {
            return -1;
        }
        if (spec != 's') {
            emit = tmp;
            emitn = tn;
        }
        int pad = width > emitn ? width - emitn : 0;
        if (!left && !zero)
            if (cub_emit_pad(out, cap, &o, ' ', pad) != 0) { out[o] = '\0'; return -1; }
        if (!left && zero)
            if (cub_emit_pad(out, cap, &o, '0', pad) != 0) { out[o] = '\0'; return -1; }
        for (int k = 0; k < emitn; k++) {
            if (cub_putc(out, cap, &o, emit[k]) != 0) { out[o] = '\0'; return -1; }
        }
        if (left)
            if (cub_emit_pad(out, cap, &o, ' ', pad) != 0) { out[o] = '\0'; return -1; }
    }
    out[o] = '\0';
    return o;
}

/* ---- human sizes (sort -h, 0.1.605) ----------------------------------- */
/* Parse a GNU sort -h number: optional sign, digits with optional decimal
 * part, optional K/M/G/T suffix (1024-based). Returns the value in tenths of
 * a byte so 1.5K and 1536 compare exactly. Non-numeric input returns 0. */
static inline long cub_human_key(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    long whole = 0;
    while (*s >= '0' && *s <= '9') { whole = whole * 10 + (*s - '0'); s++; }
    long frac = 0;
    if (*s == '.') {
        s++;
        if (*s >= '0' && *s <= '9') { frac = *s - '0'; s++; }
    }
    long mult = 10;                 /* tenths per unit */
    if (*s == 'K' || *s == 'k') mult *= 1024L;
    else if (*s == 'M' || *s == 'm') mult *= 1024L * 1024L;
    else if (*s == 'G' || *s == 'g') mult *= 1024L * 1024L * 1024L;
    else if (*s == 'T' || *s == 't') mult *= 1024L * 1024L * 1024L * 1024L;
    long v = whole * mult + (frac * mult) / 10;
    return neg ? -v : v;
}

/* ---- calendar helpers (cal, 0.1.605) ---------------------------------- */
static inline int cub_is_leap(int y)
{
    return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}

static inline int cub_month_days(int y, int m)
{
    static const int md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12)
        return 0;
    if (m == 2 && cub_is_leap(y))
        return 29;
    return md[m - 1];
}

/* Weekday of a Gregorian date, 0 = Sunday .. 6 = Saturday (Sakamoto). */
static inline int cub_weekday(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y--;
    int h = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    if (h < 0)
        h += 7;
    return h;                        /* 0 = Sunday */
}


#endif
