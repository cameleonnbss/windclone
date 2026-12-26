/* WindClone — small shared basic regular expression matcher for grep/sed.
 * Supports: literals, . ^ $, [...] / [^...] with ranges and POSIX classes
 * [[:alpha:]] etc., *, \+ \?, intervals \{m,n\}, backslash-escaped literals
 * and top-level \| alternation.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_UREGEX_H
#define WINDCLONE_UREGEX_H

#include "wcstr.h"

#define UR_PAT_MAX 256

static inline int ur_chr_eq(char a, char b, int icase)
{
    if (icase) {
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    }
    return a == b;
}

static inline int ur_is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static inline int ur_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static inline int ur_class_named(const char *n, int len, char c)
{
#define UR_CN(s) (len == (int)sizeof(s) - 1 && \
    n[0] == s[0] && n[1] == s[1] && n[2] == s[2] && \
    (sizeof(s) <= 4 || n[3] == s[3]) && \
    (sizeof(s) <= 5 || n[4] == s[4]) && \
    (sizeof(s) <= 6 || n[5] == s[5]) && \
    (sizeof(s) <= 7 || n[6] == s[6]) && \
    (sizeof(s) <= 8 || n[7] == s[7]))
    if (UR_CN("alpha")) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (UR_CN("digit")) return ur_is_digit(c);
    if (UR_CN("alnum")) return ur_is_word(c) && c != '_';
    if (UR_CN("space")) return c == ' ' || c == '\t' || c == '\n' ||
                               c == '\r' || c == '\f' || c == '\v';
    if (UR_CN("blank")) return c == ' ' || c == '\t';
    if (UR_CN("upper")) return c >= 'A' && c <= 'Z';
    if (UR_CN("lower")) return c >= 'a' && c <= 'z';
    if (UR_CN("punct")) return c > 32 && c < 127 && !ur_is_word(c);
    if (UR_CN("xdigit")) return ur_is_digit(c) ||
        (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (UR_CN("cntrl")) return (unsigned char)c < 32 || c == 127;
    if (UR_CN("graph")) return c > 32 && c < 127;
    if (UR_CN("print")) return c >= 32 && c < 127;
#undef UR_CN
    return 0;
}

/* Does the character class atom[0..alen) accept c?  atom starts with '[' and
 * ends with ']'. */
static inline int ur_class_matches(const char *atom, int alen, char c, int icase)
{
    int i = 1;
    int neg = 0;
    if (i < alen - 1 && atom[i] == '^') {
        neg = 1;
        i++;
    }
    int hit = 0;
    while (i < alen - 1) {
        if (atom[i] == '[' && i + 1 < alen - 1 && atom[i + 1] == ':') {
            int j = i + 2;
            while (j + 1 < alen && !(atom[j] == ':' && atom[j + 1] == ']'))
                j++;
            if (j + 1 < alen) {
                if (ur_class_named(atom + i + 2, j - (i + 2), c))
                    hit = 1;
                i = j + 2;
                continue;
            }
        }
        char lo = atom[i++];
        if (lo == '\\' && i < alen - 1)
            lo = atom[i++];
        if (atom[i] == '-' && i + 1 < alen - 1) {
            i++;
            char hi = atom[i++];
            if (hi == '\\' && i < alen - 1)
                hi = atom[i++];
            char cc = c;
            if (icase) {
                if (lo >= 'A' && lo <= 'Z') lo = (char)(lo - 'A' + 'a');
                if (hi >= 'A' && hi <= 'Z') hi = (char)(hi - 'A' + 'a');
                if (cc >= 'A' && cc <= 'Z') cc = (char)(cc - 'A' + 'a');
            }
            if (cc >= lo && cc <= hi)
                hit = 1;
            continue;
        }
        if (ur_chr_eq(c, lo, icase))
            hit = 1;
    }
    return neg ? !hit : hit;
}

/* Match one atom against one character.  Returns 1 on match. */
static inline int ur_atom_matches(char c, const char *atom, int alen, int icase)
{
    if (atom[0] == '[' && alen >= 2 && atom[alen - 1] == ']')
        return ur_class_matches(atom, alen, c, icase);
    if (alen == 1 && atom[0] == '.')
        return 1;
    if (atom[0] == '\\' && alen == 2)
        return ur_chr_eq(c, atom[1], icase);
    return ur_chr_eq(c, atom[0], icase);
}

static inline int ur_parse_interval(const char **qp, int *min_rep,
                                    int *max_rep, int *unbounded)
{
    const char *q = *qp;
    if (q[0] != '\\' || q[1] != '{')
        return 0;
    const char *r = q + 2;
    int n1 = 0, d1 = 0;
    while (ur_is_digit(*r)) {
        if (n1 < 64) n1 = n1 * 10 + (*r - '0');
        r++; d1++;
    }
    if (d1 == 0 && *r != ',')
        return 0;
    int n2 = n1, has2 = 0, unb = 0;
    if (*r == ',') {
        r++;
        has2 = 1;
        if (*r == '}' || (r[0] == '\\' && r[1] == '}')) {
            unb = 1;
        } else {
            n2 = 0;
            int d2 = 0;
            while (ur_is_digit(*r)) {
                if (n2 < 64) n2 = n2 * 10 + (*r - '0');
                r++; d2++;
            }
            if (d2 == 0)
                return 0;
        }
    }
    int endlen = 0;
    if (*r == '}')
        endlen = 1;
    else if (r[0] == '\\' && r[1] == '}')
        endlen = 2;
    if (endlen == 0)
        return 0;
    if (!has2)
        n2 = n1;
    if (n1 < 0) n1 = 0;
    if (n1 > 64) n1 = 64;
    if (!unb) {
        if (n2 < n1) n2 = n1;
        if (n2 > 64) n2 = 64;
    }
    *min_rep = n1;
    *max_rep = unb ? n1 : n2;
    *unbounded = unb;
    *qp = r + endlen;
    return 1;
}

/* Match pattern p against the prefix of s; returns a pointer just past the
 * matched text, or NULL.  `line` is the start of the whole line so ^ can be
 * anchored.  Greedy: quantifiers try the longest repeat first. */
static inline const char *ur_match_here(const char *s, const char *p,
                                        int icase, const char *line)
{
    if (*p == '\0')
        return s;
    if (*p == '^')
        return (s == line) ? ur_match_here(s, p + 1, icase, line) : NULL;
    if (*p == '$' && p[1] == '\0')
        return (*s == '\0') ? s : NULL;

    const char *atom = p;
    int alen;
    if (*p == '[') {
        const char *q = p + 1;
        if (*q == '^')
            q++;
        if (*q == ']')
            q++;
        while (*q != '\0' && *q != ']') {
            if (*q == '[' && q[1] == ':') {
                q += 2;
                while (*q != '\0' && !(*q == ':' && q[1] == ']'))
                    q++;
                if (*q == ':')
                    q += 2;
                continue;
            }
            if (*q == '\\' && q[1] != '\0')
                q += 2;
            else
                q++;
        }
        if (*q == ']')
            alen = (int)(q + 1 - p);
        else
            alen = 1;                 /* unmatched '[' is a literal */
    } else if (*p == '\\' && p[1] != '\0') {
        alen = 2;
    } else {
        alen = 1;
    }

    const char *q = p + alen;
    int min_rep = 1, max_rep = 1, unbounded = 0;
    const char *rest;
    if (*q == '*') {
        min_rep = 0;
        unbounded = 1;
        rest = q + 1;
    } else if (q[0] == '\\' && q[1] == '+') {
        min_rep = 1;
        unbounded = 1;
        rest = q + 2;
    } else if (q[0] == '\\' && q[1] == '?') {
        min_rep = 0;
        max_rep = 1;
        rest = q + 2;
    } else if (q[0] == '\\' && q[1] == '{' &&
               ur_parse_interval(&q, &min_rep, &max_rep, &unbounded)) {
        rest = q;
    } else {
        rest = q;
    }

    int count = 0;
    const char *ss = s;
    while (*ss != '\0' && (unbounded || count < max_rep) &&
           ur_atom_matches(*ss, atom, alen, icase)) {
        ss++;
        count++;
    }
    if (count < min_rep)
        return NULL;
    for (int k = count; k >= min_rep; k--) {
        const char *r = ur_match_here(s + k, rest, icase, line);
        if (r != NULL)
            return r;
    }
    return NULL;
}

static inline int ur_search_branch(const char *line, const char *pat,
                                   int icase, int start, int *mstart, int *mend)
{
    int len = (int)wc_strlen(line);
    if (start > len)
        start = len;
    for (int i = start; i <= len; i++) {
        const char *r = ur_match_here(line + i, pat, icase, line);
        if (r != NULL) {
            *mstart = i;
            *mend = (int)(r - line);
            return 1;
        }
    }
    return 0;
}

/* Leftmost-longest search from offset `start`.  Returns 1 and sets [mstart,
 * mend) when a match exists.  Top-level \| branches are tried separately. */
static inline int ur_bre_search(const char *line, const char *pat, int icase,
                                int start, int *mstart, int *mend)
{
    const char *p = pat;
    int have = 0, best_s = 0, best_e = 0;
    while (1) {
        char branch[UR_PAT_MAX];
        int bn = 0, bracket = 0;
        while (*p != '\0') {
            if (*p == '\\' && p[1] != '\0') {
                if (!bracket && p[1] == '|')
                    break;
                if (bn < UR_PAT_MAX - 2) {
                    branch[bn++] = *p;
                    branch[bn++] = p[1];
                }
                p += 2;
                continue;
            }
            if (!bracket && *p == '[') {
                bracket = 1;
            } else if (bracket && *p == '[' && p[1] == ':') {
                if (bn < UR_PAT_MAX - 2) {
                    branch[bn++] = *p++;
                    branch[bn++] = *p++;
                } else {
                    p += 2;
                }
                while (*p != '\0' && !(*p == ':' && p[1] == ']')) {
                    if (bn < UR_PAT_MAX - 1)
                        branch[bn++] = *p;
                    p++;
                }
                if (*p == ':') {
                    if (bn < UR_PAT_MAX - 2) {
                        branch[bn++] = *p++;
                        branch[bn++] = *p++;
                    } else {
                        p += 2;
                    }
                }
                continue;
            } else if (bracket && *p == ']') {
                bracket = 0;
            }
            if (bn < UR_PAT_MAX - 1)
                branch[bn++] = *p;
            p++;
        }
        branch[bn] = '\0';
        int ms = 0, me = 0;
        if (ur_search_branch(line, branch, icase, start, &ms, &me)) {
            if (!have || ms < best_s || (ms == best_s && me > best_e)) {
                have = 1;
                best_s = ms;
                best_e = me;
            }
        }
        if (*p == '\\' && p[1] == '|') {
            p += 2;
            continue;
        }
        break;
    }
    if (!have)
        return 0;
    *mstart = best_s;
    *mend = best_e;
    return 1;
}

static inline int ur_fixed_search(const char *line, const char *pat, int icase,
                                  int start, int *mstart, int *mend)
{
    int plen = (int)wc_strlen(pat);
    int len = (int)wc_strlen(line);
    if (plen == 0) {
        if (start > len)
            start = len;
        *mstart = start;
        *mend = start;
        return 1;
    }
    for (int i = start; i + plen <= len; i++) {
        int ok = 1;
        for (int k = 0; k < plen; k++) {
            if (!ur_chr_eq(line[i + k], pat[k], icase)) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            *mstart = i;
            *mend = i + plen;
            return 1;
        }
    }
    return 0;
}

#endif
