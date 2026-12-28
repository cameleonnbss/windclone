/* WindClone — base locale engine shared by date, ls, cat, mkdir, rm, locale,
 * localedef and the host test tests/cxx/locale_test.c.
 *
 * Pure C, no libc, fixed pools:
 *   - LANG / LC_MESSAGES / LC_ALL resolution (LC_ALL > LC_MESSAGES > LANG,
 *     fallback "C"); supported locales C/POSIX, en_US.UTF-8, fr_FR.UTF-8 with
 *     the usual spellings (en_US, en_US.utf8, ...);
 *   - setlocale() state per POSIX category (CTYPE, NUMERIC, TIME, COLLATE,
 *     MONETARY, MESSAGES, ALL);
 *   - strict UTF-8 validation (rejects overlong forms, surrogates, values
 *     above U+10FFFF, truncated or stray continuation bytes);
 *   - UTF-8 catalog parser (key=value lines, # comments) and required-key
 *     validation for the shipped catalogs under /usr/share/locale;
 *   - strftime-like date formatting with %A %a %B %b %d %e %m %Y %% using
 *     the catalog's weekday and month tables (UTF-8, accented names intact).
 *
 * The catalog data itself lives in rootfs/usr/share/locale/<dir>/LC_MESSAGES/
 * windclone.msg; this header only provides the engine.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LOCALE_CORE_H
#define WINDCLONE_LOCALE_CORE_H

#include "locale_utf8.h"

#define LOC_NAME_MAX      32
#define LOC_KEY_MAX       32
#define LOC_VAL_MAX       128
#define LOC_CAT_MAX       96
#define LOC_LINE_MAX      220
#define LOC_ERR_MAX       96

#define LC_CTYPE          0
#define LC_NUMERIC        1
#define LC_TIME           2
#define LC_COLLATE        3
#define LC_MONETARY       4
#define LC_MESSAGES       5
#define LC_ALL            6
#define LOC_CAT_COUNT     6

struct loc_entry {
    char key[LOC_KEY_MAX];
    char value[LOC_VAL_MAX];
};

struct loc_catalog {
    struct loc_entry entries[LOC_CAT_MAX];
    int count;
    int err_line;
    char err[LOC_ERR_MAX];
};

static const char *const loc_supported_names[] = {
    "C", "POSIX", "en_US.UTF-8", "fr_FR.UTF-8"
};
#define LOC_SUPPORTED_COUNT ((int)(sizeof loc_supported_names / \
                                   sizeof loc_supported_names[0]))

/* ---- small string helpers ---- */
static inline int loc_isspace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static inline int loc_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static inline void loc_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return;
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static inline void loc_append(char *dst, int cap, const char *src)
{
    int n = 0;
    while (n < cap - 1 && dst[n])
        n++;
    int i = 0;
    while (src[i] && n < cap - 1)
        dst[n++] = src[i++];
    dst[n] = '\0';
}

static inline void loc_append_digits(char *dst, int cap, int v)
{
    char tmp[16];
    int n = 0;
    if (v < 0) {
        loc_append(dst, cap, "-");
        v = -v;
    }
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    char add[17];
    for (int i = 0; i < n; i++)
        add[i] = tmp[n - 1 - i];
    add[n] = '\0';
    loc_append(dst, cap, add);
}

static inline char loc_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static inline int loc_ieq(const char *a, const char *b)
{
    while (*a && *b && loc_lower(*a) == loc_lower(*b)) {
        a++;
        b++;
    }
    return loc_lower(*a) == loc_lower(*b);
}

/* ---- locale names ---- */
/* Canonicalize a locale name.  Returns 1 on success (canon written), 0 on an
 * unsupported name.  "C.UTF-8"/"C.utf8" map to "C" (legacy C behaviour but
 * UTF-8 files are passed through). */
static inline int loc_canon(const char *name, char *out, int cap)
{
    if (name == 0 || name[0] == '\0')
        return 0;
    if (loc_streq(name, "C") || loc_ieq(name, "POSIX") ||
        loc_ieq(name, "C.UTF-8") || loc_ieq(name, "C.utf8") ||
        loc_ieq(name, "C.utf-8")) {
        loc_copy(out, cap, "C");
        return 1;
    }
    const char *base = 0;
    if (loc_ieq(name, "en_US") || loc_ieq(name, "en_US.UTF-8") ||
        loc_ieq(name, "en_US.utf8") || loc_ieq(name, "en_US.utf-8")) {
        base = "en_US.UTF-8";
    } else if (loc_ieq(name, "fr_FR") || loc_ieq(name, "fr_FR.UTF-8") ||
               loc_ieq(name, "fr_FR.utf8") || loc_ieq(name, "fr_FR.utf-8")) {
        base = "fr_FR.UTF-8";
    } else {
        return 0;
    }
    loc_copy(out, cap, base);
    return 1;
}

/* Locale id: 0 = C, 1 = en_US, 2 = fr_FR, -1 = unknown. */
static inline int loc_id(const char *canon)
{
    if (canon == 0)
        return -1;
    if (loc_streq(canon, "C"))
        return 0;
    if (loc_streq(canon, "en_US.UTF-8"))
        return 1;
    if (loc_streq(canon, "fr_FR.UTF-8"))
        return 2;
    return -1;
}

/* Directory component under /usr/share/locale: en_US / fr_FR. */
static inline int loc_dir(const char *canon, char *out, int cap)
{
    if (canon == 0)
        return -1;
    if (loc_streq(canon, "en_US.UTF-8")) {
        loc_copy(out, cap, "en_US");
        return 0;
    }
    if (loc_streq(canon, "fr_FR.UTF-8")) {
        loc_copy(out, cap, "fr_FR");
        return 0;
    }
    return -1;
}

/* Resolve effective locale from environment values (arguments may be "" for
 * unset).  Precedence LC_ALL > LC_MESSAGES > LANG; unsupported or empty
 * values fall back to "C".  Returns canonical name (always succeeds). */
static inline void loc_resolve(const char *lc_all, const char *lc_messages,
                               const char *lang, char *out, int cap)
{
    const char *pick = 0;
    if (lc_all != 0 && lc_all[0] != '\0')
        pick = lc_all;
    else if (lc_messages != 0 && lc_messages[0] != '\0')
        pick = lc_messages;
    else if (lang != 0 && lang[0] != '\0')
        pick = lang;
    if (pick == 0 || !loc_canon(pick, out, cap))
        loc_copy(out, cap, "C");
}

/* Resolve the character-type locale: LC_ALL > LC_CTYPE > LANG, canonicalized,
 * "C" fallback.  Used by grep, sed and awk (0.1.668). */
static inline void loc_resolve_ctype(const char *lc_all, const char *lc_ctype,
                                     const char *lang, char *out, int cap)
{
    const char *pick = 0;
    if (lc_all != 0 && lc_all[0] != '\0')
        pick = lc_all;
    else if (lc_ctype != 0 && lc_ctype[0] != '\0')
        pick = lc_ctype;
    else if (lang != 0 && lang[0] != '\0')
        pick = lang;
    if (pick == 0 || !loc_canon(pick, out, cap))
        loc_copy(out, cap, "C");
}

/* UTF-8 mode: the shipped UTF-8 locales en_US.UTF-8 and fr_FR.UTF-8.  "C"
 * (including POSIX and C.UTF-8, canonicalized to "C") stays in byte mode. */
static inline int loc_utf8_mode(const char *canon)
{
    return lu_utf8_locale(canon);
}

/* French collation (accents secondary, case tertiary): fr_FR.UTF-8 only. */
static inline int loc_french_collate(const char *canon)
{
    return lu_french_locale(canon);
}

/* ---- setlocale state (one per program) ---- */
static char loc_cat_state[LOC_CAT_COUNT][LOC_NAME_MAX] = {
    "C", "C", "C", "C", "C", "C"
};
static char loc_query_buf[LOC_NAME_MAX];

/* Minimal setlocale(): name NULL queries; valid category 0..5 or LC_ALL;
 * returns the canonical current name for the category (or NULL when the
 * locale is unsupported).  "" is not resolved here: callers use
 * loc_resolve() with the environment first. */
static inline const char *loc_setlocale(int category, const char *name)
{
    if (category < 0 || category > LC_ALL)
        return 0;
    if (name == 0) {
        if (category == LC_ALL) {
            int same = 1;
            for (int i = 1; i < LOC_CAT_COUNT; i++)
                if (!loc_streq(loc_cat_state[i], loc_cat_state[0]))
                    same = 0;
            if (same) {
                loc_copy(loc_query_buf, (int)sizeof loc_query_buf,
                         loc_cat_state[0]);
                return loc_query_buf;
            }
            return "";
        }
        return loc_cat_state[category];
    }
    char canon[LOC_NAME_MAX];
    if (!loc_canon(name, canon, (int)sizeof canon))
        return 0;
    if (category == LC_ALL) {
        for (int i = 0; i < LOC_CAT_COUNT; i++)
            loc_copy(loc_cat_state[i], LOC_NAME_MAX, canon);
    } else {
        loc_copy(loc_cat_state[category], LOC_NAME_MAX, canon);
    }
    return category == LC_ALL ? loc_cat_state[0] : loc_cat_state[category];
}

/* ---- strict UTF-8 validation ---- */
static inline int loc_utf8_valid(const char *str, unsigned long len)
{
    const unsigned char *s = (const unsigned char *)str;
    unsigned long i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= len || (s[i + 1] & 0xC0) != 0x80)
                return 0;
            i += 2;
            continue;
        }
        if (c == 0xE0) {
            if (i + 2 >= len || s[i + 1] < 0xA0 || s[i + 1] > 0xBF ||
                (s[i + 2] & 0xC0) != 0x80)
                return 0;
            i += 3;
            continue;
        }
        if ((c >= 0xE1 && c <= 0xEC) || (c >= 0xEE && c <= 0xEF)) {
            if (i + 2 >= len || (s[i + 1] & 0xC0) != 0x80 ||
                (s[i + 2] & 0xC0) != 0x80)
                return 0;
            i += 3;
            continue;
        }
        if (c == 0xED) {
            if (i + 2 >= len || s[i + 1] < 0x80 || s[i + 1] > 0x9F ||
                (s[i + 2] & 0xC0) != 0x80)
                return 0;
            i += 3;
            continue;
        }
        if (c == 0xF0) {
            if (i + 3 >= len || s[i + 1] < 0x90 || s[i + 1] > 0xBF ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80)
                return 0;
            i += 4;
            continue;
        }
        if (c >= 0xF1 && c <= 0xF3) {
            if (i + 3 >= len || (s[i + 1] & 0xC0) != 0x80 ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80)
                return 0;
            i += 4;
            continue;
        }
        if (c == 0xF4) {
            if (i + 3 >= len || s[i + 1] < 0x80 || s[i + 1] > 0x8F ||
                (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80)
                return 0;
            i += 4;
            continue;
        }
        return 0;
    }
    return 1;
}

static inline int loc_utf8_valid_cstr(const char *s)
{
    unsigned long n = 0;
    while (s[n])
        n++;
    return loc_utf8_valid(s, n);
}

/* ---- catalog parsing ---- */
static inline int loc_is_key_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}

static inline void loc_cat_seterr(struct loc_catalog *c, int line,
                                  const char *msg)
{
    c->err_line = line;
    loc_copy(c->err, (int)sizeof c->err, msg);
}

static inline void loc_cat_init(struct loc_catalog *c)
{
    c->count = 0;
    c->err_line = 0;
    c->err[0] = '\0';
}

static inline int loc_cat_get(const struct loc_catalog *c, const char *key,
                              char *out, int cap)
{
    for (int i = 0; i < c->count; i++) {
        if (loc_streq(c->entries[i].key, key)) {
            loc_copy(out, cap, c->entries[i].value);
            return 0;
        }
    }
    return -1;
}

/* Parse and validate a UTF-8 catalog: key=value lines, # comments, blank
 * lines.  Returns 0 or -1 (err_line / err set). */
static inline int loc_cat_parse(struct loc_catalog *c, const char *text,
                                unsigned long len)
{
    loc_cat_init(c);
    if (len > 16000UL) {
        loc_cat_seterr(c, 0, "catalog too large");
        return -1;
    }
    if (!loc_utf8_valid(text, len)) {
        /* locate the first offending line for a useful message */
        int line = 1;
        for (unsigned long i = 0; i < len; i++)
            if (text[i] == '\n')
                line++;
        loc_cat_seterr(c, line, "invalid UTF-8");
        return -1;
    }
    for (unsigned long i = 0; i < len; i++) {
        if (text[i] == '\0') {
            loc_cat_seterr(c, 1, "NUL byte in catalog");
            return -1;
        }
    }
    unsigned long pos = 0;
    int line_no = 0;
    while (pos < len) {
        line_no++;
        unsigned long start = pos;
        while (pos < len && text[pos] != '\n')
            pos++;
        unsigned long end = pos;
        if (pos < len && text[pos] == '\n')
            pos++;
        while (end > start && text[end - 1] == '\r')
            end--;
        unsigned long ll = end - start;
        if (ll > LOC_LINE_MAX - 1) {
            loc_cat_seterr(c, line_no, "line too long");
            return -1;
        }
        char line[LOC_LINE_MAX];
        for (unsigned long k = 0; k < ll; k++)
            line[k] = text[start + k];
        line[ll] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '#')
            continue;
        char *eq = 0;
        for (char *q = p; *q; q++) {
            if (*q == '=') {
                eq = q;
                break;
            }
        }
        if (eq == 0) {
            loc_cat_seterr(c, line_no, "missing '='");
            return -1;
        }
        *eq = '\0';
        char *key = p;
        int kl = 0;
        while (key[kl])
            kl++;
        if (kl == 0 || kl >= LOC_KEY_MAX) {
            loc_cat_seterr(c, line_no, "invalid key");
            return -1;
        }
        for (int k = 0; k < kl; k++) {
            if (!loc_is_key_char(key[k])) {
                loc_cat_seterr(c, line_no, "invalid key");
                return -1;
            }
        }
        char *val = eq + 1;
        int vl = 0;
        while (val[vl])
            vl++;
        if (vl == 0) {
            loc_cat_seterr(c, line_no, "empty value");
            return -1;
        }
        if (vl >= LOC_VAL_MAX) {
            loc_cat_seterr(c, line_no, "value too long");
            return -1;
        }
        for (int k = 0; k < c->count; k++) {
            if (loc_streq(c->entries[k].key, key)) {
                loc_cat_seterr(c, line_no, "duplicate key");
                return -1;
            }
        }
        if (c->count >= LOC_CAT_MAX) {
            loc_cat_seterr(c, line_no, "too many entries");
            return -1;
        }
        struct loc_entry *e = &c->entries[c->count++];
        loc_copy(e->key, LOC_KEY_MAX, key);
        loc_copy(e->value, LOC_VAL_MAX, val);
    }
    return 0;
}

/* Verify that a catalog for canonical locale `canon` contains all the keys
 * the base tools use.  Returns 0, or -1 with a short reason in why[]. */
static inline int loc_cat_validate(const struct loc_catalog *c,
                                   const char *canon, char *why, int cap)
{
    char buf[LOC_VAL_MAX];
    if (loc_cat_get(c, "locale", buf, (int)sizeof buf) != 0) {
        loc_copy(why, cap, "missing key 'locale'");
        return -1;
    }
    if (!loc_streq(buf, canon)) {
        loc_copy(why, cap, "locale key does not match name");
        return -1;
    }
    static const char *const fixed[] = {
        "charset", "date.format", "ls.entries", "ls.bytes",
        "err.noent", "err.perm", "err.isdir", "err.notdir", "err.exist",
        "err.invalid", "err.nospace", "err.io"
    };
    for (int i = 0; i < (int)(sizeof fixed / sizeof fixed[0]); i++) {
        if (loc_cat_get(c, fixed[i], buf, (int)sizeof buf) != 0) {
            loc_copy(why, cap, "missing key '");
            loc_append(why, cap, fixed[i]);
            loc_append(why, cap, "'");
            return -1;
        }
    }
    for (int i = 0; i < 7; i++) {
        char k[20];
        loc_copy(k, (int)sizeof k, "day.");
        loc_append_digits(k, (int)sizeof k, i);
        if (loc_cat_get(c, k, buf, (int)sizeof buf) != 0) {
            loc_copy(why, cap, "missing key '");
            loc_append(why, cap, k);
            loc_append(why, cap, "'");
            return -1;
        }
        loc_copy(k, (int)sizeof k, "day.abbr.");
        loc_append_digits(k, (int)sizeof k, i);
        if (loc_cat_get(c, k, buf, (int)sizeof buf) != 0) {
            loc_copy(why, cap, "missing key '");
            loc_append(why, cap, k);
            loc_append(why, cap, "'");
            return -1;
        }
    }
    for (int i = 1; i <= 12; i++) {
        char k[20];
        loc_copy(k, (int)sizeof k, "month.");
        loc_append_digits(k, (int)sizeof k, i);
        if (loc_cat_get(c, k, buf, (int)sizeof buf) != 0) {
            loc_copy(why, cap, "missing key '");
            loc_append(why, cap, k);
            loc_append(why, cap, "'");
            return -1;
        }
        loc_copy(k, (int)sizeof k, "month.abbr.");
        loc_append_digits(k, (int)sizeof k, i);
        if (loc_cat_get(c, k, buf, (int)sizeof buf) != 0) {
            loc_copy(why, cap, "missing key '");
            loc_append(why, cap, k);
            loc_append(why, cap, "'");
            return -1;
        }
    }
    return 0;
}

/* ---- date formatting ---- */
static inline int loc_weekday(int year, int month, int day)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (month < 1 || month > 12 || day < 1 || day > 31)
        return -1;
    if (month < 3)
        year -= 1;
    int w = (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
    if (w < 0)
        w += 7;
    return w;
}

static inline void loc_put_dec2(char *out, int cap, int *o, int v)
{
    if (*o < cap - 1)
        out[(*o)++] = (char)('0' + (v / 10) % 10);
    if (*o < cap - 1)
        out[(*o)++] = (char)('0' + v % 10);
}

/* Format the current date with the catalog's date.format pattern.
 * Returns 0 on success, -1 if a key/token is missing or output overflows. */
static inline int loc_format_date(const struct loc_catalog *c, int year,
                                  int month, int day, char *out, int cap)
{
    if (cap <= 0)
        return -1;
    out[0] = '\0';
    int wd = loc_weekday(year, month, day);
    if (wd < 0 || month < 1 || month > 12 || day < 1 || day > 31)
        return -1;
    char pat[LOC_VAL_MAX];
    if (loc_cat_get(c, "date.format", pat, (int)sizeof pat) != 0)
        return -1;
    char daykey[20], mkey[20];
    loc_copy(daykey, (int)sizeof daykey, "day.");
    loc_append_digits(daykey, (int)sizeof daykey, wd);
    char daykey_abbr[24];
    loc_copy(daykey_abbr, (int)sizeof daykey_abbr, "day.abbr.");
    loc_append_digits(daykey_abbr, (int)sizeof daykey_abbr, wd);
    loc_copy(mkey, (int)sizeof mkey, "month.");
    loc_append_digits(mkey, (int)sizeof mkey, month);
    char mkey_abbr[24];
    loc_copy(mkey_abbr, (int)sizeof mkey_abbr, "month.abbr.");
    loc_append_digits(mkey_abbr, (int)sizeof mkey_abbr, month);
    int o = 0;
    for (int i = 0; pat[i]; i++) {
        if (pat[i] != '%') {
            if (o < cap - 1)
                out[o++] = pat[i];
            else
                return -1;
            continue;
        }
        char t = pat[++i];
        if (t == '\0')
            return -1;
        char val[LOC_VAL_MAX];
        val[0] = '\0';
        int ok = 1;
        if (t == '%') {
            val[0] = '%';
            val[1] = '\0';
        } else if (t == 'A' || t == 'a') {
            ok = loc_cat_get(c, t == 'A' ? daykey : daykey_abbr, val,
                             (int)sizeof val) == 0;
        } else if (t == 'B' || t == 'b') {
            ok = loc_cat_get(c, t == 'B' ? mkey : mkey_abbr, val,
                             (int)sizeof val) == 0;
        } else if (t == 'd' || t == 'm' || t == 'e' || t == 'Y') {
            if (t == 'd' || t == 'm') {
                int oo = 0;
                loc_put_dec2(val, (int)sizeof val, &oo, t == 'd' ? day : month);
                val[oo] = '\0';
            } else if (t == 'e') {
                loc_append_digits(val, (int)sizeof val, day);
            } else {
                char tmp[16];
                int n = 0, v = year;
                if (v == 0)
                    tmp[n++] = '0';
                while (v > 0 && n < 10) {
                    tmp[n++] = (char)('0' + (v % 10));
                    v /= 10;
                }
                while (n < 4)
                    tmp[n++] = '0';
                for (int k = 0; k < n; k++)
                    val[k] = tmp[n - 1 - k];
                val[n] = '\0';
            }
        } else {
            return -1;
        }
        if (!ok)
            return -1;
        for (int k = 0; val[k]; k++) {
            if (o < cap - 1)
                out[o++] = val[k];
            else
                return -1;
        }
    }
    out[o] = '\0';
    return 0;
}

#endif
