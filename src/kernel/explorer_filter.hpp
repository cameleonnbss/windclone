/* WindClone — C++ Explorer search/filter engine (real Explorer component).
 *
 * Explorer's search box used to do one inline case-insensitive substring
 * test. This freestanding C++17 component owns the whole filter pipeline:
 *   - query tokens (whitespace separated, AND semantics),
 *   - `*` and `?` wildcards, plain tokens are substrings,
 *   - `-term` / `!term` exclusion tokens,
 *   - type (dirs/docs/images/archives/apps), date (today/7d/30d) and size
 *     (small/medium/large) filters matching the Explorer search panel.
 *
 * No libc/libstdc++ dependency: the kernel compiles explorer_filter.cpp with
 * -ffreestanding -fno-exceptions -fno-rtti; tests/cxx builds the same header
 * with a hosted compiler.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXPLORER_FILTER_HPP
#define WINDCLONE_EXPLORER_FILTER_HPP

namespace wcex {

inline char fold_ascii(char c)
{
    if (c >= 'A' && c <= 'Z')
        return static_cast<char>(c - 'A' + 'a');
    return c;
}

inline bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline int ascii_len(const char *s)
{
    int n = 0;
    while (s != 0 && s[n] != 0)
        ++n;
    return n;
}

/* Case-insensitive `*` (any run) and `?` (one byte) matcher, iterative so a
 * pathological query cannot recurse deeply in kernel context. */
inline bool wildcard_match(const char *name, const char *pat)
{
    const char *s = name;
    const char *p = pat;
    const char *star = 0;
    const char *ss = s;
    while (*s != 0) {
        if (*p == '?' || (*p != 0 && fold_ascii(*p) == fold_ascii(*s))) {
            ++s;
            ++p;
        } else if (*p == '*') {
            star = p++;
            ss = s;
        } else if (star != 0) {
            p = star + 1;
            s = ++ss;
        } else {
            return false;
        }
    }
    while (*p == '*')
        ++p;
    return *p == 0;
}

inline bool contains_ci(const char *haystack, const char *needle, int nlen)
{
    if (nlen == 0)
        return true;
    for (int a = 0; haystack[a] != 0; ++a) {
        int b = 0;
        while (b < nlen && haystack[a + b] != 0 &&
               fold_ascii(haystack[a + b]) == fold_ascii(needle[b])) {
            ++b;
        }
        if (b == nlen)
            return true;
    }
    return false;
}

inline bool token_matches(const char *name, const char *tok, int len)
{
    bool wild = false;
    for (int i = 0; i < len; ++i) {
        if (tok[i] == '*' || tok[i] == '?')
            wild = true;
    }
    if (wild) {
        char pat[64];
        int n = len < 63 ? len : 63;
        for (int i = 0; i < n; ++i)
            pat[i] = tok[i];
        pat[n] = 0;
        return wildcard_match(name, pat);
    }
    return contains_ci(name, tok, len);
}

/* Query matches when every whitespace token matches: a plain/wildcard token
 * must hit the name, a `-term`/`!term` token must not hit it. */
inline bool query_matches(const char *name, const char *query)
{
    if (query == 0 || name == 0)
        return query == 0 || query[0] == 0;
    int i = 0;
    while (query[i] != 0) {
        while (is_space(query[i]))
            ++i;
        if (query[i] == 0)
            break;
        int start = i;
        while (query[i] != 0 && !is_space(query[i]))
            ++i;
        int len = i - start;
        bool exclude = false;
        if (len > 1 && (query[start] == '-' || query[start] == '!')) {
            exclude = true;
            ++start;
            --len;
        }
        bool hit = token_matches(name, query + start, len);
        if (exclude ? hit : !hit)
            return false;
    }
    return true;
}

inline bool ends_with_ci(const char *s, const char *suffix)
{
    const int ls = ascii_len(s);
    const int lf = ascii_len(suffix);
    if (lf > ls)
        return false;
    for (int i = 0; i < lf; ++i) {
        if (fold_ascii(s[ls - lf + i]) != fold_ascii(suffix[i]))
            return false;
    }
    return true;
}

inline bool any_suffix(const char *full, const char *const *exts, int n)
{
    for (int i = 0; i < n; ++i) {
        if (ends_with_ci(full, exts[i]))
            return true;
    }
    return false;
}

inline bool type_matches(const char *full, bool is_dir, int ftype)
{
    if (ftype == 0)
        return true;
    if (ftype == 1)
        return is_dir;
    if (is_dir)
        return false;
    if (full == 0)
        return false;
    if (ftype == 2) {
        static const char *const exts[] = {
            ".txt", ".md", ".csv", ".pdf", ".rtf", ".log"
        };
        return any_suffix(full, exts, 6);
    }
    if (ftype == 3) {
        static const char *const exts[] = {
            ".bmp", ".png", ".jpg", ".jpeg", ".gif"
        };
        return any_suffix(full, exts, 5);
    }
    if (ftype == 4) {
        static const char *const exts[] = { ".zip" };
        return any_suffix(full, exts, 1);
    }
    if (ftype == 5) {
        static const char *const exts[] = { ".exe", ".bat", ".com" };
        return any_suffix(full, exts, 3);
    }
    return true;
}

inline bool date_matches(unsigned long long mtime, int fdate,
                         unsigned long long now)
{
    if (fdate == 0)
        return true;
    if (mtime == 0 || now == 0)
        return false;
    if (fdate == 1)
        return now / 86400ULL == mtime / 86400ULL;
    if (fdate == 2)
        return !(now > mtime && now - mtime > 7ULL * 86400ULL);
    if (fdate == 3)
        return !(now > mtime && now - mtime > 30ULL * 86400ULL);
    return true;
}

inline bool size_matches(unsigned int size, int fsize)
{
    if (fsize == 1)
        return size < 1024u;
    if (fsize == 2)
        return size >= 1024u && size <= 10240u;
    if (fsize == 3)
        return size > 10240u;
    return true;
}

struct FilterSpec {
    const char *query;
    int ftype;
    int fdate;
    int fsize;
    unsigned long long now;
};

class ExplorerFilter {
public:
    static bool matches_name(const char *name, const char *query)
    {
        return query_matches(name, query);
    }

    static bool matches(const char *name, const char *full, bool is_dir,
                        unsigned long long mtime, unsigned int size,
                        const FilterSpec &spec)
    {
        if (!query_matches(name, spec.query))
            return false;
        if (!type_matches(full, is_dir, spec.ftype))
            return false;
        if (!date_matches(mtime, spec.fdate, spec.now))
            return false;
        if (!size_matches(size, spec.fsize))
            return false;
        return true;
    }
};

} // namespace wcex

#endif
