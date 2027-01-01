/* WindClone — pure helpers for /bin/sh (0.1.593).
 *
 * No syscalls here: the same code compiles into the freestanding shell and
 * into the host test tests/cxx/sh_core_test.c.  It holds the pieces that are
 * easy to get subtly wrong and are worth testing on the build machine:
 *   - wildcard matching used by case patterns, ${VAR#pat} and ${VAR%pat};
 *   - integer arithmetic for $((...)) with variables, comparisons, logical
 *     operators, ternary and simple assignment (`i=i+1`, `i+=2`);
 *   - IFS field splitting of unquoted expansions.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SH_CORE_H
#define WINDCLONE_SH_CORE_H

#include <stdint.h>
#include "locale_utf8.h"

static inline int shc_is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* Shell pattern match: '*' any run, '?' one character, '[...]' one
 * character from the set (ranges, leading '^'/'!' negation and POSIX
 * classes such as [[:alpha:]]); '\' escapes the next character.
 * shc_wild_match is the legacy byte matcher; shc_wild_match_utf8 handles
 * UTF-8 code points and locale-aware classes when utf8 is set. */
static inline int shc_cp_at(const char *s, int utf8)
{
    int cp;
    if (!utf8)
        return (unsigned char)*s;
    lu_decode(s, &cp);
    return cp;
}

static inline int shc_cp_len(const char *s, int utf8)
{
    int cp;
    if (*s == '\0')
        return 0;
    if (!utf8)
        return 1;
    return lu_decode(s, &cp);
}

static inline int shc_wild_match_utf8(const char *pat, const char *str, int utf8)
{
    while (*pat != '\0') {
        if (*pat == '*') {
            while (*pat == '*')
                pat++;
            if (*pat == '\0')
                return 1;
            for (const char *s = str; ; ) {
                if (shc_wild_match_utf8(pat, s, utf8))
                    return 1;
                if (*s == '\0')
                    break;
                s += shc_cp_len(s, utf8);
            }
            return 0;
        }
        if (*pat == '?') {
            if (*str == '\0')
                return 0;
            pat++;
            str += shc_cp_len(str, utf8);
            continue;
        }
        if (*pat == '\\' && pat[1] != '\0') {
            int pc = shc_cp_at(pat + 1, utf8);
            if (*str == '\0' || shc_cp_at(str, utf8) != pc)
                return 0;
            pat += 1 + shc_cp_len(pat + 1, utf8);
            str += shc_cp_len(str, utf8);
            continue;
        }
        if (*pat == '[') {
            const char *p = pat + 1;
            int neg = 0;
            if (*p == '^' || *p == '!') {
                neg = 1;
                p++;
            }
            int have = *str != '\0';
            int sc = have ? shc_cp_at(str, utf8) : 0;
            int matched = 0;
            int first = 1;
            while (*p != '\0' && (*p != ']' || first)) {
                first = 0;
                if (p[0] == '[' && p[1] == ':') {
                    const char *q = p + 2;
                    while (*q != '\0' && !(q[0] == ':' && q[1] == ']'))
                        q++;
                    if (q[0] == ':') {
                        int clen = (int)(q - (p + 2));
                        if (have && lu_class_named(p + 2, clen, sc, utf8))
                            matched = 1;
                        p = q + 2;
                        continue;
                    }
                }
                int lo_cp, lo_len;
                if (*p == '\\' && p[1] != '\0') {
                    lo_cp = shc_cp_at(p + 1, utf8);
                    lo_len = 1 + shc_cp_len(p + 1, utf8);
                } else {
                    lo_cp = shc_cp_at(p, utf8);
                    lo_len = shc_cp_len(p, utf8);
                }
                p += lo_len;
                if (*p == '-' && p[1] != '\0' && p[1] != ']') {
                    p++;
                    int hi_cp;
                    if (*p == '\\' && p[1] != '\0') {
                        hi_cp = shc_cp_at(p + 1, utf8);
                        p += 1 + shc_cp_len(p + 1, utf8);
                    } else {
                        hi_cp = shc_cp_at(p, utf8);
                        p += shc_cp_len(p, utf8);
                    }
                    if (have && sc >= lo_cp && sc <= hi_cp)
                        matched = 1;
                } else if (have && sc == lo_cp) {
                    matched = 1;
                }
            }
            if (*p == ']')
                p++;
            if (!have || matched == neg)
                return 0;
            pat = p;
            str += shc_cp_len(str, utf8);
            continue;
        }
        if (*str == '\0')
            return 0;
        if (shc_cp_at(pat, utf8) != shc_cp_at(str, utf8))
            return 0;
        pat += shc_cp_len(pat, utf8);
        str += shc_cp_len(str, utf8);
    }
    return *str == '\0';
}

static inline int shc_wild_match(const char *pat, const char *str)
{
    return shc_wild_match_utf8(pat, str, 0);
}

/* ${VAR#pat} / ## / % / %%: mode bit 0 = longest, bit 1 = suffix (%).
 * Copies the trimmed value into out (NUL-terminated, bounded). Returns 0 when
 * a pattern matched, -1 when the value is unchanged. */
static inline int shc_trim_pattern_utf8(const char *val, const char *pat,
                                        int mode, char *out, int cap, int utf8)
{
    int vlen = 0;
    while (val[vlen] != '\0')
        vlen++;
    int matched = 0;
    int cut = -1;
    int longest = mode & 1;
    if (mode & 2) {
        /* suffix: shortest is the rightmost matching start, longest the leftmost */
        if (longest) {
            for (int i = 0; i <= vlen; i++) {
                if (utf8 && i < vlen &&
                    ((unsigned char)val[i] & 0xC0) == 0x80)
                    continue;
                if (shc_wild_match_utf8(pat, val + i, utf8)) {
                    matched = 1;
                    cut = i;
                    break;
                }
            }
        } else {
            for (int i = vlen; i >= 0; i--) {
                if (utf8 && i < vlen &&
                    ((unsigned char)val[i] & 0xC0) == 0x80)
                    continue;
                if (shc_wild_match_utf8(pat, val + i, utf8)) {
                    matched = 1;
                    cut = i;
                    break;
                }
            }
        }
        if (!matched)
            cut = 0;
    } else {
        /* prefix: try every prefix length on a character boundary */
        char tmp[1024];
        for (int i = 0; i <= vlen; i++) {
            if (utf8 && i < vlen &&
                ((unsigned char)val[i] & 0xC0) == 0x80)
                continue;
            int n = i < (int)sizeof tmp - 1 ? i : (int)sizeof tmp - 1;
            for (int k = 0; k < n; k++)
                tmp[k] = val[k];
            tmp[n] = '\0';
            if (shc_wild_match_utf8(pat, tmp, utf8)) {
                matched = 1;
                cut = i;
                if (!longest)
                    break;
            }
        }
        if (!matched)
            cut = 0;
    }
    int n = 0;
    if (mode & 2) {
        int keep = cut;
        for (int i = 0; i < keep && n < cap - 1; i++)
            out[n++] = val[i];
    } else {
        for (int i = cut; val[i] != '\0' && n < cap - 1; i++)
            out[n++] = val[i];
    }
    if (!matched) {
        n = 0;
        for (int i = 0; i < vlen && n < cap - 1; i++)
            out[n++] = val[i];
    }
    out[n] = '\0';
    return matched ? 0 : -1;
}

static inline int shc_trim_pattern(const char *val, const char *pat, int mode,
                                   char *out, int cap)
{
    return shc_trim_pattern_utf8(val, pat, mode, out, cap, 0);
}

/* --- arithmetic ------------------------------------------------------- */

struct shc_arith {
    const char *p;
    long (*get)(const char *name, void *ctx);
    void (*set)(const char *name, long value, void *ctx);
    void *ctx;
    int ok;
    int depth;
};

static inline void shc_askip(struct shc_arith *a)
{
    while (*a->p == ' ' || *a->p == '\t' || *a->p == '\n' || *a->p == '\r')
        a->p++;
}

static inline long shc_aexpr(struct shc_arith *a);

static inline long shc_aassign(struct shc_arith *a)
{
    const char *save = a->p;
    shc_askip(a);
    const char *s = a->p;
    if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || *s == '_'))
        return shc_aexpr(a);
    const char *e = s + 1;
    while ((*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z') ||
           (*e >= '0' && *e <= '9') || *e == '_')
        e++;
    while (*e == ' ' || *e == '\t')
        e++;
    int op = 0; /* 1 = '=' plain, 2 = compound */
    char cop = 0;
    if (*e == '=' && e[1] != '=') {
        op = 1;
    } else if ((*e == '+' || *e == '-' || *e == '*' || *e == '/' || *e == '%') &&
               e[1] == '=') {
        op = 2;
        cop = *e;
    }
    if (op == 0) {
        a->p = save;
        return shc_aexpr(a);
    }
    int nlen = (int)(e - s);
    if (op == 2)
        nlen = (int)(e - s);
    char name[40];
    int k = 0;
    const char *nmend = s;
    while (nmend < e && ((*nmend >= 'a' && *nmend <= 'z') ||
                         (*nmend >= 'A' && *nmend <= 'Z') ||
                         (*nmend >= '0' && *nmend <= '9') || *nmend == '_')) {
        if (k < (int)sizeof name - 1)
            name[k++] = *nmend;
        nmend++;
    }
    name[k] = '\0';
    (void)nlen;
    a->p = op == 1 ? e + 1 : e + 2;
    long rhs = shc_aassign(a);
    if (!a->ok)
        return 0;
    if (op == 2) {
        long old = a->get ? a->get(name, a->ctx) : 0;
        if (cop == '+') rhs = old + rhs;
        else if (cop == '-') rhs = old - rhs;
        else if (cop == '*') rhs = old * rhs;
        else if (cop == '/') { if (rhs == 0) { a->ok = 0; return 0; } rhs = old / rhs; }
        else if (cop == '%') { if (rhs == 0) { a->ok = 0; return 0; } rhs = old % rhs; }
    }
    if (a->set)
        a->set(name, rhs, a->ctx);
    return rhs;
}

static inline long shc_aprimary(struct shc_arith *a)
{
    shc_askip(a);
    if (!a->ok)
        return 0;
    char c = *a->p;
    if (c == '(') {
        a->p++;
        long v = shc_aassign(a);
        shc_askip(a);
        if (*a->p == ')')
            a->p++;
        else
            a->ok = 0;
        return v;
    }
    if (c == '+' || c == '-' || c == '!' || c == '~') {
        a->p++;
        long v = shc_aprimary(a);
        if (c == '-') return -v;
        if (c == '!') return !v;
        if (c == '~') return ~v;
        return v;
    }
    if (c >= '0' && c <= '9') {
        long v = 0;
        if (c == '0' && (a->p[1] == 'x' || a->p[1] == 'X')) {
            a->p += 2;
            while ((*a->p >= '0' && *a->p <= '9') ||
                   (*a->p >= 'a' && *a->p <= 'f') ||
                   (*a->p >= 'A' && *a->p <= 'F')) {
                char h = *a->p++;
                int d = h <= '9' ? h - '0' : (h | 32) - 'a' + 10;
                v = v * 16 + d;
            }
            return v;
        }
        if (c == '0' && a->p[1] >= '0' && a->p[1] <= '7') {
            while (*a->p >= '0' && *a->p <= '7') {
                v = v * 8 + (*a->p - '0');
                a->p++;
            }
            return v;
        }
        while (*a->p >= '0' && *a->p <= '9') {
            v = v * 10 + (*a->p - '0');
            a->p++;
        }
        return v;
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
        char name[40];
        int k = 0;
        while ((*a->p >= 'a' && *a->p <= 'z') || (*a->p >= 'A' && *a->p <= 'Z') ||
               (*a->p >= '0' && *a->p <= '9') || *a->p == '_') {
            if (k < (int)sizeof name - 1)
                name[k++] = *a->p;
            a->p++;
        }
        name[k] = '\0';
        long v = a->get ? a->get(name, a->ctx) : 0;
        return v;
    }
    a->ok = 0;
    return 0;
}

static inline long shc_amul(struct shc_arith *a)
{
    long v = shc_aprimary(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '*' && a->p[1] == '*') {
            a->p += 2;
            long e = shc_aprimary(a);
            long r = 1;
            if (e < 0) { a->ok = 0; return 0; }
            for (long i = 0; i < e; i++) r *= v;
            v = r;
            continue;
        }
        char c = *a->p;
        if (c != '*' && c != '/' && c != '%')
            break;
        a->p++;
        long r = shc_aprimary(a);
        if ((c == '/' || c == '%') && r == 0) {
            a->ok = 0;
            return 0;
        }
        if (c == '*') v *= r;
        else if (c == '/') v /= r;
        else v %= r;
    }
    return v;
}

static inline long shc_aadd(struct shc_arith *a)
{
    long v = shc_amul(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '+' && a->p[1] != '+' && a->p[1] != '=') {
            a->p++;
            v += shc_amul(a);
        } else if (a->p[0] == '-' && a->p[1] != '-' && a->p[1] != '=') {
            a->p++;
            v -= shc_amul(a);
        } else {
            break;
        }
    }
    return v;
}

static inline long shc_ashift(struct shc_arith *a)
{
    long v = shc_aadd(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '<' && a->p[1] == '<') {
            a->p += 2;
            long r = shc_aadd(a);
            v = (r >= 0 && r < 63) ? (v << r) : 0;
        } else if (a->p[0] == '>' && a->p[1] == '>') {
            a->p += 2;
            long r = shc_aadd(a);
            v = (r >= 0 && r < 63) ? (v >> r) : 0;
        } else {
            break;
        }
    }
    return v;
}

static inline long shc_arel(struct shc_arith *a)
{
    long v = shc_ashift(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '<' && a->p[1] == '=') { a->p += 2; v = v <= shc_ashift(a); }
        else if (a->p[0] == '>' && a->p[1] == '=') { a->p += 2; v = v >= shc_ashift(a); }
        else if (a->p[0] == '<' && a->p[1] != '<') { a->p++; v = v < shc_ashift(a); }
        else if (a->p[0] == '>' && a->p[1] != '>') { a->p++; v = v > shc_ashift(a); }
        else break;
    }
    return v;
}

static inline long shc_aeq(struct shc_arith *a)
{
    long v = shc_arel(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '=' && a->p[1] == '=') { a->p += 2; v = v == shc_arel(a); }
        else if (a->p[0] == '!' && a->p[1] == '=') { a->p += 2; v = v != shc_arel(a); }
        else break;
    }
    return v;
}

static inline long shc_aband(struct shc_arith *a)
{
    long v = shc_aeq(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '&' && a->p[1] == '&') break;
        if (a->p[0] == '&' && a->p[1] != '=') { a->p++; v = v & shc_aeq(a); }
        else break;
    }
    return v;
}

static inline long shc_axor(struct shc_arith *a)
{
    long v = shc_aband(a);
    while (a->p[0] == '^' && a->p[1] != '=') {
        a->p++;
        v = v ^ shc_aband(a);
    }
    return v;
}

static inline long shc_abor(struct shc_arith *a)
{
    long v = shc_axor(a);
    while (a->p[0] == '|' && a->p[1] != '|' && a->p[1] != '=') {
        a->p++;
        v = v | shc_axor(a);
    }
    return v;
}

static inline long shc_aland(struct shc_arith *a)
{
    long v = shc_abor(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '&' && a->p[1] == '&') {
            a->p += 2;
            long r = shc_abor(a);
            v = (v != 0 && r != 0) ? 1 : 0;
        } else {
            break;
        }
    }
    return v;
}

static inline long shc_alor(struct shc_arith *a)
{
    long v = shc_aland(a);
    for (;;) {
        shc_askip(a);
        if (a->p[0] == '|' && a->p[1] == '|') {
            a->p += 2;
            long r = shc_aland(a);
            v = (v != 0 || r != 0) ? 1 : 0;
        } else {
            break;
        }
    }
    return v;
}

static inline long shc_acond(struct shc_arith *a)
{
    long v = shc_alor(a);
    shc_askip(a);
    if (*a->p == '?') {
        a->p++;
        long t = shc_aassign(a);
        shc_askip(a);
        if (*a->p == ':')
            a->p++;
        else
            a->ok = 0;
        long f = shc_acond(a);
        return v ? t : f;
    }
    return v;
}

static inline long shc_aexpr(struct shc_arith *a)
{
    if (a->depth > 24) {
        a->ok = 0;
        return 0;
    }
    a->depth++;
    long v = shc_acond(a);
    a->depth--;
    return v;
}

/* Evaluate an integer expression. Returns 0 and sets *ok = 0 on error. */
static inline long shc_arith_eval(const char *expr,
                                  long (*get)(const char *, void *),
                                  void (*set)(const char *, long, void *),
                                  void *ctx, int *ok)
{
    struct shc_arith a;
    a.p = expr;
    a.get = get;
    a.set = set;
    a.ctx = ctx;
    a.ok = 1;
    a.depth = 0;
    shc_askip(&a);
    long v;
    if (*a.p == '\0')
        v = 0;
    else
        v = shc_aassign(&a);
    shc_askip(&a);
    if (*a.p != '\0')
        a.ok = 0;
    if (ok != 0)
        *ok = a.ok;
    return v;
}

/* Field splitting of an unquoted expansion on IFS whitespace (space, tab,
 * newline). Stops when out is full. Returns the number of fields added. */
static inline int shc_split_fields(const char *val, char *out, int stride, int max)
{
    int n = 0;
    const char *p = val;
    while (*p != '\0' && n < max) {
        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
        if (*p == '\0')
            break;
        int o = 0;
        char *dst = out + n * stride;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') {
            if (o < stride - 1)
                dst[o++] = *p;
            p++;
        }
        dst[o] = '\0';
        n++;
    }
    return n;
}

/* Field splitting with a caller-supplied IFS string (0.1.606). IFS whitespace
 * (space, tab, newline present in ifs) collapses and is ignored at the ends;
 * any other IFS byte is a hard delimiter and adjacent ones produce empty
 * fields. An empty ifs means no splitting: the whole value is one field. */
static inline int shc_ifs_member(char c, const char *ifs)
{
    for (; *ifs != '\0'; ifs++)
        if (*ifs == c)
            return 1;
    return 0;
}

static inline int shc_ifs_ws(char c, const char *ifs)
{
    if (!shc_ifs_member(c, ifs))
        return 0;
    return c == ' ' || c == '\t' || c == '\n';
}

static inline int shc_split_ifs(const char *val, const char *ifs, char *out,
                                int stride, int max)
{
    if (ifs == 0 || ifs[0] == '\0') {
        if (max <= 0)
            return 0;
        int o = 0;
        while (val[o] != '\0' && o < stride - 1) {
            out[o] = val[o];
            o++;
        }
        out[o] = '\0';
        return 1;
    }
    int n = 0;
    const char *p = val;
    while (*p != '\0' && shc_ifs_ws(*p, ifs))
        p++;
    while (*p != '\0' && n < max) {
        int o = 0;
        char *dst = out + n * stride;
        while (*p != '\0' && !shc_ifs_member(*p, ifs)) {
            if (o < stride - 1)
                dst[o++] = *p;
            p++;
        }
        dst[o] = '\0';
        n++;
        int had_hard = 0;
        while (*p != '\0' && shc_ifs_ws(*p, ifs))
            p++;
        if (*p != '\0' && shc_ifs_member(*p, ifs)) {
            had_hard = 1;
            p++;
            while (*p != '\0' && shc_ifs_ws(*p, ifs))
                p++;
        }
        if (*p == '\0' && had_hard && n < max) {
            out[n * stride] = '\0';
            n++;
        }
    }
    return n;
}

#endif
