/* WindClone — Markdown -> HTML converter core (C++, header-only).
 *
 * A small renderer for the Markdown subset used by WindClone documents:
 * headings, paragraphs, bold/italic/code spans, links, fenced code blocks,
 * unordered/ordered lists, blockquotes and horizontal rules. It writes into a
 * caller buffer and never allocates. Used by /bin/md2html and the host test.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MD_CORE_HPP
#define WINDCLONE_MD_CORE_HPP

namespace wcmd {

struct Sink {
    char *out;
    int cap;
    int len;
    bool overflow;

    Sink(char *o, int c) : out(o), cap(c), len(0), overflow(false) {}

    void putc(char ch)
    {
        if (len < cap)
            out[len++] = ch;
        else
            overflow = true;
    }

    void put(const char *p, int n)
    {
        for (int i = 0; i < n; i++) putc(p[i]);
    }

    void puts(const char *s)
    {
        while (*s) putc(*s++);
    }
};

inline void escape_html(Sink &o, const char *p, int n)
{
    for (int i = 0; i < n; i++) {
        char c = p[i];
        if (c == '&') o.puts("&amp;");
        else if (c == '<') o.puts("&lt;");
        else if (c == '>') o.puts("&gt;");
        else if (c == '"') o.puts("&quot;");
        else o.putc(c);
    }
}

inline int find_seq(const char *p, int n, int from, const char *needle)
{
    for (int i = from; i < n; i++) {
        int k = 0;
        while (needle[k] && i + k < n && p[i + k] == needle[k]) k++;
        if (!needle[k]) return i;
    }
    return -1;
}

inline bool starts_with(const char *p, int n, const char *s)
{
    int i = 0;
    while (s[i]) {
        if (i >= n || p[i] != s[i]) return false;
        i++;
    }
    return true;
}

inline void inline_md(Sink &o, const char *p, int n, int depth);

inline void inline_md(Sink &o, const char *p, int n, int depth)
{
    if (depth > 6) {
        escape_html(o, p, n);
        return;
    }
    int i = 0;
    while (i < n) {
        char c = p[i];
        if (c == '\\' && i + 1 < n) {
            escape_html(o, p + i + 1, 1);
            i += 2;
            continue;
        }
        if (c == '`') {
            int e = i + 1;
            while (e < n && p[e] != '`') e++;
            if (e < n) {
                o.puts("<code>");
                escape_html(o, p + i + 1, e - i - 1);
                o.puts("</code>");
                i = e + 1;
                continue;
            }
        }
        if (c == '*' && i + 1 < n && p[i + 1] == '*') {
            int e = find_seq(p, n, i + 2, "**");
            if (e >= 0) {
                o.puts("<strong>");
                inline_md(o, p + i + 2, e - i - 2, depth + 1);
                o.puts("</strong>");
                i = e + 2;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < n) {
            int e = i + 1;
            while (e < n && p[e] != c) e++;
            if (e < n && e > i + 1) {
                o.puts("<em>");
                inline_md(o, p + i + 1, e - i - 1, depth + 1);
                o.puts("</em>");
                i = e + 1;
                continue;
            }
        }
        if (c == '[') {
            int rb = i + 1;
            while (rb < n && p[rb] != ']') rb++;
            if (rb + 1 < n && p[rb + 1] == '(') {
                int rp = rb + 2;
                while (rp < n && p[rp] != ')') rp++;
                if (rp < n) {
                    o.puts("<a href=\"");
                    escape_html(o, p + rb + 2, rp - rb - 2);
                    o.puts("\">");
                    inline_md(o, p + i + 1, rb - i - 1, depth + 1);
                    o.puts("</a>");
                    i = rp + 1;
                    continue;
                }
            }
        }
        escape_html(o, p + i, 1);
        i++;
    }
}

inline void close_block(Sink &o, int &para)
{
    if (para == 1) o.puts("</p>\n");
    else if (para == 2) o.puts("</ul>\n");
    else if (para == 3) o.puts("</ol>\n");
    para = 0;
}

inline bool is_rule(const char *p, int n)
{
    if (n < 3) return false;
    char c = p[0];
    if (c != '-' && c != '*') return false;
    for (int i = 1; i < n; i++)
        if (p[i] != c) return false;
    return true;
}

inline int convert(const char *src, int n, char *out, int cap)
{
    Sink o(out, cap);
    int pos = 0;
    int para = 0; /* 0 = none, 1 = p, 2 = ul, 3 = ol */
    bool fence = false;
    while (pos < n) {
        int ls = pos;
        while (pos < n && src[pos] != '\n') pos++;
        int le = pos;
        if (le > ls && src[le - 1] == '\r') le--;
        if (pos < n) pos++;
        const char *line = src + ls;
        int len = le - ls;

        if (fence) {
            if (len >= 3 && line[0] == '`' && line[1] == '`' && line[2] == '`') {
                o.puts("</code></pre>\n");
                fence = false;
            } else {
                escape_html(o, line, len);
                o.putc('\n');
            }
            continue;
        }
        if (len == 0) {
            close_block(o, para);
            continue;
        }
        if (len >= 3 && line[0] == '`' && line[1] == '`' && line[2] == '`') {
            close_block(o, para);
            o.puts("<pre><code>");
            fence = true;
            continue;
        }
        int h = 0;
        while (h < len && h < 6 && line[h] == '#') h++;
        if (h > 0 && h < len && line[h] == ' ') {
            close_block(o, para);
            o.puts("<h");
            o.putc((char)('0' + h));
            o.puts(">");
            inline_md(o, line + h + 1, len - h - 1, 0);
            o.puts("</h");
            o.putc((char)('0' + h));
            o.puts(">\n");
            continue;
        }
        if (is_rule(line, len)) {
            close_block(o, para);
            o.puts("<hr>\n");
            continue;
        }
        if (line[0] == '>') {
            close_block(o, para);
            int start = 1;
            if (start < len && line[start] == ' ') start++;
            o.puts("<blockquote>");
            inline_md(o, line + start, len - start, 0);
            o.puts("</blockquote>\n");
            continue;
        }
        if (len >= 2 && (line[0] == '-' || line[0] == '*') && line[1] == ' ') {
            if (para != 2) {
                close_block(o, para);
                o.puts("<ul>\n");
                para = 2;
            }
            o.puts("<li>");
            inline_md(o, line + 2, len - 2, 0);
            o.puts("</li>\n");
            continue;
        }
        int d = 0;
        while (d < len && line[d] >= '0' && line[d] <= '9') d++;
        if (d > 0 && d + 1 < len && line[d] == '.' && line[d + 1] == ' ') {
            if (para != 3) {
                close_block(o, para);
                o.puts("<ol>\n");
                para = 3;
            }
            o.puts("<li>");
            inline_md(o, line + d + 2, len - d - 2, 0);
            o.puts("</li>\n");
            continue;
        }
        if (para != 1) {
            close_block(o, para);
            o.puts("<p>");
            para = 1;
        } else {
            o.putc(' ');
        }
        inline_md(o, line, len, 0);
    }
    if (fence) o.puts("</code></pre>\n");
    close_block(o, para);
    return o.overflow ? -1 : o.len;
}

} // namespace wcmd

#endif
