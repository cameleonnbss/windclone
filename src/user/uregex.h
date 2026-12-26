/* WindClone — small shared basic regular expression matcher for grep/sed.
 * Supports: literals, . ^ $, [...] / [^...] with ranges, * \+ \?,
 * backslash-escaped literals and top-level \| alternation.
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
        char lo = atom[i++];
        if (lo == '\\' && i < alen - 1)
            lo = atom[i++];
        if (atom[i] == '-' && i + 1 < alen - 1) {
            i++;
            char hi = atom[i++];
            if (hi == '\\' && i < alen - 1)
                hi = atom[i++];
            if (icase) {
                if (lo >= 'A' && lo <= 'Z') lo = (char)(lo - 'A' + 'a');
                if (hi >= 'A' && hi <= 'Z') hi = (char)(hi - 'A' + 'a');
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            }
            if (c >= lo && c <= hi)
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
            if (*p == '[')
                bracket = 1;
            else if (*p == ']' && bracket)
                bracket = 0;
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
