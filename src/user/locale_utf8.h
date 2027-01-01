/* WindClone — UTF-8 character utilities and collation shared by the locale
 * engine (locale_core.h) and the text tools (grep, sed, awk).
 *
 * Pure inline helpers, no libc, no mutable global state.  Coverage matches
 * the shipped UTF-8 locales en_US.UTF-8 and fr_FR.UTF-8: ASCII, Latin-1
 * Supplement (U+00C0..U+00FF letters), Latin Extended-A (U+0100..U+017F),
 * Greek, Cyrillic, and the major caseless scripts (Hiragana, Katakana,
 * Hangul/Jamo, CJK Unified Ideographs and extensions) plus the common
 * punctuation/space code points.  Invalid UTF-8 bytes are treated as single
 * code points equal to the byte value, so tools never loop forever on broken
 * input.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LOCALE_UTF8_H
#define WINDCLONE_LOCALE_UTF8_H

/* Decode one code point from NUL-terminated UTF-8.  Returns the number of
 * bytes consumed (1..4).  A stray or truncated sequence yields the raw byte
 * as a one-byte code point. */
static inline int lu_decode(const char *str, int *cp)
{
    const unsigned char *s = (const unsigned char *)str;
    unsigned char c = s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if (c >= 0xC2 && c <= 0xDF) {
        unsigned char b1 = s[1];
        if (b1 != '\0' && (b1 & 0xC0) == 0x80) {
            *cp = ((c & 0x1F) << 6) | (b1 & 0x3F);
            return 2;
        }
    } else if (c >= 0xE0 && c <= 0xEF) {
        unsigned char b1 = s[1];
        if (b1 != '\0' && (b1 & 0xC0) == 0x80) {
            unsigned char b2 = s[2];
            if (b2 != '\0' && (b2 & 0xC0) == 0x80) {
                int v = ((c & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
                if (v >= 0x800 && !(v >= 0xD800 && v <= 0xDFFF)) {
                    *cp = v;
                    return 3;
                }
            }
        }
    } else if (c >= 0xF0 && c <= 0xF4) {
        unsigned char b1 = s[1];
        if (b1 != '\0' && (b1 & 0xC0) == 0x80) {
            unsigned char b2 = s[2];
            if (b2 != '\0' && (b2 & 0xC0) == 0x80) {
                unsigned char b3 = s[3];
                if (b3 != '\0' && (b3 & 0xC0) == 0x80) {
                    int v = ((c & 0x07) << 18) | ((b1 & 0x3F) << 12) |
                            ((b2 & 0x3F) << 6) | (b3 & 0x3F);
                    if (v >= 0x10000 && v <= 0x10FFFF) {
                        *cp = v;
                        return 4;
                    }
                }
            }
        }
    }
    *cp = c;
    return 1;
}

/* Encode one code point into out[0..3]; returns the byte count. */
static inline int lu_encode(int cp, char *out)
{
    if (cp < 0 || cp > 0x10FFFF)
        cp = 0xFFFD;
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* Canonical locale name predicates (shared with locale_core.h). */
static inline int lu_streq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static inline int lu_utf8_locale(const char *canon)
{
    return canon != 0 && (lu_streq(canon, "en_US.UTF-8") ||
                          lu_streq(canon, "fr_FR.UTF-8"));
}

static inline int lu_french_locale(const char *canon)
{
    return canon != 0 && lu_streq(canon, "fr_FR.UTF-8");
}

/* ---- character classification (code points) ---- */

static inline int lu_cp_alpha(int cp)
{
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z'))
        return 1;
    if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7)
        return 1;
    if (cp == 0xAA || cp == 0xB5 || cp == 0xBA)
        return 1;
    if (cp >= 0x100 && cp <= 0x17F)       /* Latin Extended-A */
        return 1;
    if (cp >= 0x180 && cp <= 0x24F)       /* Latin Extended-B */
        return 1;
    /* Greek and Coptic (basic letters and accented forms). */
    if (cp >= 0x386 && cp <= 0x3CE &&
        cp != 0x38B && cp != 0x38D && cp != 0x3A2)
        return 1;
    if (cp >= 0x3D0 && cp <= 0x3D7)
        return 1;
    /* Cyrillic (basic Russian alphabet and extensions). */
    if (cp >= 0x400 && cp <= 0x52F && cp != 0x482 && cp != 0x4CF &&
        cp != 0x4D0)
        return 1;
    /* Hiragana and Katakana letters (U+30A0/U+30FB/U+30FD..FF are
     * punctuation, prolonged sound mark or iteration marks, not letters). */
    if (cp >= 0x3041 && cp <= 0x3096)
        return 1;
    if (cp >= 0x309D && cp <= 0x309F)
        return 1;
    if (cp >= 0x30A1 && cp <= 0x30FA)
        return 1;
    if (cp == 0x3005 || cp == 0x3006 || cp == 0x3007)
        return 1;
    /* Hangul Jamo, compatibility Jamo, and precomposed syllables. */
    if (cp >= 0x1100 && cp <= 0x11FF)
        return 1;
    if (cp >= 0x3130 && cp <= 0x318F)
        return 1;
    if (cp >= 0xAC00 && cp <= 0xD7A3)
        return 1;
    /* CJK Unified Ideographs (base, Extension A, compatibility) and the
     * supplementary-plane ideograph extensions B..F (4-byte UTF-8). */
    if (cp >= 0x3400 && cp <= 0x4DBF)
        return 1;
    if (cp >= 0x4E00 && cp <= 0x9FFF)
        return 1;
    if (cp >= 0xF900 && cp <= 0xFAFF)
        return 1;
    if (cp >= 0x20000 && cp <= 0x2FA1F)
        return 1;
    /* Bopomofo and Yi (common caseless alphabetic scripts). */
    if (cp >= 0x3105 && cp <= 0x312F)
        return 1;
    if (cp >= 0xA000 && cp <= 0xA48C)
        return 1;
    return 0;
}

static inline int lu_cp_digit(int cp)
{
    return cp >= '0' && cp <= '9';
}

static inline int lu_cp_space(int cp)
{
    if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' ||
        cp == '\f' || cp == '\v')
        return 1;
    if (cp == 0x85 || cp == 0xA0 || cp == 0x1680)
        return 1;
    if (cp >= 0x2000 && cp <= 0x200A)
        return 1;
    if (cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F ||
        cp == 0x3000)
        return 1;
    return 0;
}

static inline int lu_cp_upper(int cp)
{
    if (cp >= 'A' && cp <= 'Z')
        return 1;
    if (cp >= 0xC0 && cp <= 0xD6)
        return 1;
    if (cp >= 0xD8 && cp <= 0xDE)
        return 1;
    if (cp >= 0x100 && cp <= 0x137)
        return (cp & 1) == 0;
    if (cp >= 0x139 && cp <= 0x148)
        return (cp & 1) == 1;
    if (cp >= 0x14A && cp <= 0x177)
        return (cp & 1) == 0;
    if (cp == 0x178)
        return 1;
    if (cp >= 0x179 && cp <= 0x17E)
        return (cp & 1) == 1;
    /* Latin Extended-B pairs (0x180..0x24F, even/odd; uppercase is even). */
    if (cp >= 0x180 && cp <= 0x24F)
        return (cp & 1) == 0;
    /* Greek uppercase. */
    if (cp >= 0x391 && cp <= 0x3AB && cp != 0x3A2)
        return 1;
    if (cp == 0x386 || (cp >= 0x388 && cp <= 0x38A) ||
        cp == 0x38C || cp == 0x38E || cp == 0x38F)
        return 1;
    /* Cyrillic uppercase: А-Я, Ё, and the paired extensions. */
    if (cp >= 0x400 && cp <= 0x42F)
        return 1;
    if (cp >= 0x460 && cp <= 0x481)
        return (cp & 1) == 0;
    if (cp >= 0x48A && cp <= 0x4BF)
        return (cp & 1) == 0;
    if (cp >= 0x4C1 && cp <= 0x4CE)
        return (cp & 1) == 1;
    return 0;
}

static inline int lu_cp_lower(int cp)
{
    if (cp >= 'a' && cp <= 'z')
        return 1;
    if (cp >= 0xDF && cp <= 0xF6)
        return 1;
    if (cp >= 0xF8 && cp <= 0xFF)
        return 1;
    if (cp >= 0x100 && cp <= 0x137)
        return (cp & 1) == 1;
    if (cp >= 0x139 && cp <= 0x148)
        return (cp & 1) == 0;
    if (cp >= 0x14A && cp <= 0x177)
        return (cp & 1) == 1;
    if (cp >= 0x179 && cp <= 0x17F)
        return (cp & 1) == 0;
    if (cp >= 0x180 && cp <= 0x24F)
        return (cp & 1) == 1;
    /* Greek lowercase (including final sigma). */
    if (cp >= 0x3B1 && cp <= 0x3CE && cp != 0x3C2)
        return 1;
    if (cp == 0x3C2 || cp == 0x390 || cp == 0x3D0 || cp == 0x3D1 ||
        cp == 0x3D5 || cp == 0x3D6)
        return 1;
    if (cp == 0x3AC || (cp >= 0x3AD && cp <= 0x3AF) ||
        cp == 0x3CC || cp == 0x3CD || cp == 0x3CE)
        return 1;
    /* Cyrillic lowercase: а-я, ё, and the paired extensions. */
    if (cp >= 0x430 && cp <= 0x45F)
        return 1;
    if (cp >= 0x461 && cp <= 0x481)
        return (cp & 1) == 1;
    if (cp >= 0x48B && cp <= 0x4BF)
        return (cp & 1) == 1;
    if (cp >= 0x4C2 && cp <= 0x4CE)
        return (cp & 1) == 0;
    if (cp == 0x4CF)
        return 1;
    return 0;
}

/* Locale-aware case mapping (ASCII, Latin-1 Supplement, Latin Extended-A). */
static inline int lu_cp_to_lower(int cp)
{
    if (cp >= 'A' && cp <= 'Z')
        return cp + 32;
    if (cp >= 0xC0 && cp <= 0xD6)
        return cp + 32;
    if (cp >= 0xD8 && cp <= 0xDE)
        return cp + 32;
    if (cp == 0x178)
        return 0xFF;
    if (cp == 0x152)
        return 0x153;
    if (cp >= 0x100 && cp <= 0x137 && (cp & 1) == 0)
        return cp + 1;
    if (cp >= 0x139 && cp <= 0x148 && (cp & 1) == 1)
        return cp + 1;
    if (cp >= 0x14A && cp <= 0x177 && (cp & 1) == 0)
        return cp + 1;
    if (cp >= 0x179 && cp <= 0x17E && (cp & 1) == 1)
        return cp + 1;
    /* Latin Extended-B paired letters. */
    if (cp >= 0x180 && cp <= 0x24F && (cp & 1) == 0)
        return cp + 1;
    /* Greek. */
    if (cp >= 0x391 && cp <= 0x3A9 && cp != 0x3A2)
        return cp + 32;
    if (cp == 0x386) return 0x3AC;
    if (cp == 0x388) return 0x3AD;
    if (cp == 0x389) return 0x3AE;
    if (cp == 0x38A) return 0x3AF;
    if (cp == 0x38C) return 0x3CC;
    if (cp == 0x38E) return 0x3CD;
    if (cp == 0x38F) return 0x3CE;
    /* Cyrillic. */
    if (cp >= 0x400 && cp <= 0x40F) return cp + 0x50;
    if (cp >= 0x410 && cp <= 0x42F) return cp + 0x20;
    if (cp >= 0x460 && cp <= 0x481 && (cp & 1) == 0) return cp + 1;
    if (cp >= 0x48A && cp <= 0x4BF && (cp & 1) == 0) return cp + 1;
    if (cp >= 0x4C1 && cp <= 0x4CE && (cp & 1) == 1) return cp + 1;
    return cp;
}

static inline int lu_cp_to_upper(int cp)
{
    if (cp >= 'a' && cp <= 'z')
        return cp - 32;
    if (cp >= 0xE0 && cp <= 0xF6)
        return cp - 32;
    if (cp >= 0xF8 && cp <= 0xFE)
        return cp - 32;
    if (cp == 0xFF)
        return 0x178;
    if (cp == 0x153)
        return 0x152;
    if (cp >= 0x100 && cp <= 0x137 && (cp & 1) == 1)
        return cp - 1;
    if (cp >= 0x139 && cp <= 0x148 && (cp & 1) == 0)
        return cp - 1;
    if (cp >= 0x14A && cp <= 0x177 && (cp & 1) == 1)
        return cp - 1;
    if (cp >= 0x179 && cp <= 0x17E && (cp & 1) == 0)
        return cp - 1;
    if (cp >= 0x180 && cp <= 0x24F && (cp & 1) == 1)
        return cp - 1;
    /* Greek. */
    if (cp >= 0x3B1 && cp <= 0x3C9 && cp != 0x3C2)
        return cp - 32;
    if (cp == 0x3C2) return 0x3A3;
    if (cp == 0x3AC) return 0x386;
    if (cp == 0x3AD) return 0x388;
    if (cp == 0x3AE) return 0x389;
    if (cp == 0x3AF) return 0x38A;
    if (cp == 0x3CC) return 0x38C;
    if (cp == 0x3CD) return 0x38E;
    if (cp == 0x3CE) return 0x38F;
    /* Cyrillic. */
    if (cp >= 0x450 && cp <= 0x45F) return cp - 0x50;
    if (cp >= 0x430 && cp <= 0x44F) return cp - 0x20;
    if (cp >= 0x461 && cp <= 0x481 && (cp & 1) == 1) return cp - 1;
    if (cp >= 0x48B && cp <= 0x4BF && (cp & 1) == 1) return cp - 1;
    if (cp >= 0x4C2 && cp <= 0x4CE && (cp & 1) == 0) return cp - 1;
    if (cp == 0x4CF) return 0x4C0;
    return cp;
}

static inline int lu_cp_cntrl(int cp)
{
    return cp < 32 || cp == 127 || (cp >= 0x80 && cp <= 0x9F);
}

static inline int lu_ascii_punct(int cp)
{
    return cp > 32 && cp < 127 && !((cp >= 'a' && cp <= 'z') ||
           (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9') || cp == '_');
}

/* Character class named `name[0..len)` tested against code point cp.
 * `utf8` selects Unicode-aware behaviour for multi-byte code points; ASCII
 * code points behave the same in both modes. */
static inline int lu_class_named(const char *n, int len, int cp, int utf8)
{
#define LU_CN(s) (len == (int)sizeof(s) - 1 && \
    n[0] == s[0] && n[1] == s[1] && n[2] == s[2] && \
    (sizeof(s) <= 4 || n[3] == s[3]) && \
    (sizeof(s) <= 5 || n[4] == s[4]) && \
    (sizeof(s) <= 6 || n[5] == s[5]) && \
    (sizeof(s) <= 7 || n[6] == s[6]) && \
    (sizeof(s) <= 8 || n[7] == s[7]))
    if (utf8) {
        if (LU_CN("alpha")) return lu_cp_alpha(cp);
        if (LU_CN("digit")) return lu_cp_digit(cp);
        if (LU_CN("alnum"))
            return lu_cp_alpha(cp) || lu_cp_digit(cp) ||
                   (cp >= 0x660 && cp <= 0x669);
        if (LU_CN("space")) return lu_cp_space(cp);
        if (LU_CN("blank")) return cp == ' ' || cp == '\t' || cp == 0xA0;
        if (LU_CN("upper")) return lu_cp_upper(cp);
        if (LU_CN("lower")) return lu_cp_lower(cp);
        if (LU_CN("punct"))
            return (cp > 32 && cp < 127 && lu_ascii_punct(cp)) ||
                   (cp >= 0xA1 && cp <= 0xBF && !lu_cp_alpha(cp) &&
                    !lu_cp_digit(cp)) ||
                   cp == 0xD7 || cp == 0xF7 ||
                   (cp >= 0x2010 && cp <= 0x2027) ||
                   (cp >= 0x2030 && cp <= 0x205E);
        if (LU_CN("xdigit"))
            return lu_cp_digit(cp) || (cp >= 'a' && cp <= 'f') ||
                   (cp >= 'A' && cp <= 'F');
        if (LU_CN("cntrl")) return lu_cp_cntrl(cp);
        if (LU_CN("graph"))
            return cp > 32 && !lu_cp_cntrl(cp) && !lu_cp_space(cp);
        if (LU_CN("print")) return cp >= 32 && !lu_cp_cntrl(cp);
        return 0;
    }
    if (LU_CN("alpha")) return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    if (LU_CN("digit")) return cp >= '0' && cp <= '9';
    if (LU_CN("alnum"))
        return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
               (cp >= '0' && cp <= '9');
    if (LU_CN("space"))
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' ||
               cp == '\f' || cp == '\v';
    if (LU_CN("blank")) return cp == ' ' || cp == '\t';
    if (LU_CN("upper")) return cp >= 'A' && cp <= 'Z';
    if (LU_CN("lower")) return cp >= 'a' && cp <= 'z';
    if (LU_CN("punct")) return lu_ascii_punct(cp);
    if (LU_CN("xdigit"))
        return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'f') ||
               (cp >= 'A' && cp <= 'F');
    if (LU_CN("cntrl")) return cp < 32 || cp == 127;
    if (LU_CN("graph")) return cp > 32 && cp < 127;
    if (LU_CN("print")) return cp >= 32 && cp < 127;
#undef LU_CN
    return 0;
}

/* ---- collation ---- */

/* Primary weight (French collation): lowercase with diacritics removed.
 * Two-weight letters (oe, ae) return their first letter and set *pending. */
static inline int lu_base_cp(int cp, int *pending)
{
    *pending = 0;
    cp = lu_cp_to_lower(cp);
    if (cp == 0x153) {              /* oe */
        *pending = 'e';
        return 'o';
    }
    if (cp == 0xE6) {               /* ae */
        *pending = 'e';
        return 'a';
    }
    switch (cp) {
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5:
        return 'a';
    case 0xE7: return 'c';
    case 0xE8: case 0xE9: case 0xEA: case 0xEB: return 'e';
    case 0xEC: case 0xED: case 0xEE: case 0xEF: return 'i';
    case 0xF1: return 'n';
    case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6: return 'o';
    case 0xF9: case 0xFA: case 0xFB: case 0xFC: return 'u';
    case 0xFD: case 0xFF: return 'y';
    /* Latin Extended-A: fold common diacritics to their base letter */
    case 0x101: case 0x103: case 0x105: return 'a';
    case 0x107: case 0x109: case 0x10B: case 0x10D: return 'c';
    case 0x10F: case 0x111: return 'd';
    case 0x113: case 0x115: case 0x117: case 0x119: case 0x11B: return 'e';
    case 0x11D: case 0x11F: case 0x121: case 0x123: return 'g';
    case 0x125: case 0x127: return 'h';
    case 0x129: case 0x12B: case 0x12D: case 0x12F: case 0x131: return 'i';
    case 0x135: return 'j';
    case 0x137: case 0x138: return 'k';
    case 0x13A: case 0x13C: case 0x13E: case 0x142: return 'l';
    case 0x144: case 0x148: case 0x149: return 'n';
    case 0x14B: case 0x14D: case 0x14F: case 0x151: return 'o';
    case 0x155: case 0x157: case 0x159: return 'r';
    case 0x15B: case 0x15D: case 0x15F: case 0x161: return 's';
    case 0x163: case 0x165: case 0x167: return 't';
    case 0x169: case 0x16B: case 0x16D: case 0x16F: case 0x171: return 'u';
    case 0x173: return 'w';
    case 0x175: case 0x177: return 'y';
    case 0x17A: case 0x17C: case 0x17E: return 'z';
    default:
        return cp;
    }
}

struct lu_base_it {
    const char *s;
    int pending;
};

static inline int lu_base_next(struct lu_base_it *it)
{
    if (it->pending != 0) {
        int c = it->pending;
        it->pending = 0;
        return c;
    }
    if (*it->s == '\0')
        return 0;
    int cp;
    it->s += lu_decode(it->s, &cp);
    return lu_base_cp(cp, &it->pending);
}

/* Compare two strings.  With `utf8` and `french` set (fr_FR.UTF-8), French
 * collation applies: primary pass ignores case and accents (oe/ae expanded),
 * secondary pass compares the accent-preserving folded forms, tertiary pass
 * is byte order.  Without french collation the comparison is plain byte order
 * (same as the C locale, and valid code point order for UTF-8). */
static inline int lu_strcoll(const char *a, const char *b, int utf8, int french)
{
    if (utf8 && french) {
        struct lu_base_it ia, ib;
        ia.s = a;
        ia.pending = 0;
        ib.s = b;
        ib.pending = 0;
        for (;;) {
            int ca = lu_base_next(&ia);
            int cb = lu_base_next(&ib);
            if (ca != cb)
                return ca < cb ? -1 : 1;
            if (ca == 0)
                break;
        }
        /* secondary: folded code points with accents intact */
        const char *pa = a, *pb = b;
        for (;;) {
            if (*pa == '\0' || *pb == '\0')
                break;
            int ca, cb;
            pa += lu_decode(pa, &ca);
            pb += lu_decode(pb, &cb);
            ca = lu_cp_to_lower(ca);
            cb = lu_cp_to_lower(cb);
            if (ca != cb)
                return ca < cb ? -1 : 1;
        }
        if (*pa != '\0' || *pb != '\0')
            return *pa == '\0' ? -1 : 1;
    }
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    while (*x != '\0' && *x == *y) {
        x++;
        y++;
    }
    return (int)*x - (int)*y;
}

#endif
