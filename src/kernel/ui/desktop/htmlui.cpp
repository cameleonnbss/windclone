/* WindClone — HTML/CSS layout engine (see htmlui.hpp).
 * SPDX-License-Identifier: MIT */
#include "htmlui.hpp"
#include <stdint.h>
#include <stddef.h>

extern "C" {
int rust_css_color(const char *s);
int rust_css_decl(const char *decl, int len, const char *prop, char *out, int cap);
int rust_css_match(const char *css, int len, const char *tag, const char *cls,
                   const char *id, const char *prop, char *out, int cap);
int rust_html_decode(const char *in, int len, char *out, int cap);
}

namespace wcl {

static int ci_eq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
        if (x == 0) return 1;
    }
    return 1;
}

static int name_eq(const char *a, int alen, const char *b)
{
    int n = 0;
    while (b[n]) n++;
    if (alen != n) return 0;
    return ci_eq(a, b, n);
}

static void copy_cap(char *dst, int cap, const char *src, int n)
{
    int i = 0;
    if (cap <= 0) return;
    while (i < n && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

const char *HtmlDoc::tag_name(int tag) const
{
    switch (tag) {
    case T_DIV: return "div";
    case T_P: return "p";
    case T_H1: return "h1";
    case T_H2: return "h2";
    case T_H3: return "h3";
    case T_UL: return "ul";
    case T_OL: return "ol";
    case T_LI: return "li";
    case T_SPAN: return "span";
    case T_B: return "b";
    case T_I: return "i";
    case T_CODE: return "code";
    case T_A: return "a";
    case T_BR: return "br";
    case T_HR: return "hr";
    case T_STRONG: return "strong";
    case T_EM: return "em";
    case T_TEXT: return "#text";
    default: return "div";
    }
}

int HtmlDoc::node_tag_name(const Node &n, char *out, int cap)
{
    const char *t = tag_name(n.tag);
    int i = 0;
    while (t[i] && i + 1 < cap) { out[i] = t[i]; i++; }
    out[i] = '\0';
    return i;
}

int HtmlDoc::add_node(int tag, int parent)
{
    if (nodes_n >= MAX_NODES) return -1;
    int i = nodes_n++;
    Node &n = nodes[i];
    n.tag = (unsigned char)tag;
    n.parent = (short)parent;
    n.next = -1;
    n.first = n.last = -1;
    n.cls = n.id = n.style = n.text = 0;
    n.clslen = n.idlen = n.stylelen = n.textlen = 0;
    n.y = n.h = 0;
    if (parent >= 0) {
        Node &p = nodes[parent];
        if (p.last >= 0) nodes[p.last].next = (short)i;
        else p.first = i;
        p.last = i;
    }
    return i;
}

void HtmlDoc::parse_attrs(const char *s, int n, const char **cls, int *clslen,
                          const char **id, int *idlen, const char **style, int *stylelen,
                          bool *selfclose)
{
    int i = 0;
    *selfclose = false;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        if (i >= n) break;
        if (s[i] == '/') { *selfclose = true; i++; continue; }
        int ns = i;
        while (i < n && s[i] != '=' && s[i] != ' ' && s[i] != '\t' && s[i] != '/') i++;
        int ne = i;
        while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
        if (i >= n || s[i] != '=') continue;
        i++;
        while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
        char q = 0;
        if (i < n && (s[i] == '"' || s[i] == '\'')) { q = s[i++]; }
        int vs = i;
        if (q) {
            while (i < n && s[i] != q) i++;
        } else {
            while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '/') i++;
        }
        int ve = i;
        if (q && i < n) i++;
        if (name_eq(s + ns, ne - ns, "class")) { *cls = s + vs; *clslen = ve - vs; }
        else if (name_eq(s + ns, ne - ns, "id")) { *id = s + vs; *idlen = ve - vs; }
        else if (name_eq(s + ns, ne - ns, "style")) { *style = s + vs; *stylelen = ve - vs; }
    }
}

bool HtmlDoc::parse(const char *html, int len, const char *css, int csslen)
{
    nodes_n = 0;
    css_n = 0;
    if (css && csslen > 0) {
        int i = 0;
        while (i < csslen && css_n + 1 < MAX_CSS) cssbuf[css_n++] = css[i++];
    }
    if (css_n < MAX_CSS) cssbuf[css_n] = '\0';
    if (!html || len <= 0) return false;
    int stack[MAX_DEPTH];
    int sp = 0;
    int root = add_node(T_ROOT, -1);
    if (root < 0) return false;
    int body = add_node(T_DIV, root);
    stack[0] = root;
    stack[1] = body;
    sp = 2;
    int i = 0;
    while (i < len) {
        if (html[i] != '<') {
            int s = i;
            while (i < len && html[i] != '<') i++;
            if (i > s && sp > 0) {
                int t = add_node(T_TEXT, stack[sp - 1]);
                if (t >= 0) { nodes[t].text = html + s; nodes[t].textlen = i - s; }
            }
            continue;
        }
        if (i + 3 < len && html[i + 1] == '!' && html[i + 2] == '-' && html[i + 3] == '-') {
            i += 4;
            while (i + 2 < len && !(html[i] == '-' && html[i + 1] == '-' && html[i + 2] == '>')) i++;
            i = (i + 2 < len) ? i + 3 : len;
            continue;
        }
        if (i + 1 < len && (html[i + 1] == '!' || html[i + 1] == '?')) {
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        int close = 0;
        int p = i + 1;
        if (p < len && html[p] == '/') { close = 1; p++; }
        int ns = p;
        while (p < len && ((html[p] >= 'a' && html[p] <= 'z') || (html[p] >= 'A' && html[p] <= 'Z') || (html[p] >= '0' && html[p] <= '9'))) p++;
        int ne = p;
        int tag_end = p;
        while (tag_end < len && html[tag_end] != '>') tag_end++;
        if (tag_end >= len) break;
        if (close) {
            for (int k = sp - 1; k >= 1; k--) {
                if (name_eq(html + ns, ne - ns, tag_name(nodes[stack[k]].tag))) {
                    sp = k;
                    break;
                }
            }
            i = tag_end + 1;
            continue;
        }
        int tag = T_SPAN;
        if (name_eq(html + ns, ne - ns, "div")) tag = T_DIV;
        else if (name_eq(html + ns, ne - ns, "p")) tag = T_P;
        else if (name_eq(html + ns, ne - ns, "h1")) tag = T_H1;
        else if (name_eq(html + ns, ne - ns, "h2")) tag = T_H2;
        else if (name_eq(html + ns, ne - ns, "h3")) tag = T_H3;
        else if (name_eq(html + ns, ne - ns, "ul")) tag = T_UL;
        else if (name_eq(html + ns, ne - ns, "ol")) tag = T_OL;
        else if (name_eq(html + ns, ne - ns, "li")) tag = T_LI;
        else if (name_eq(html + ns, ne - ns, "b")) tag = T_B;
        else if (name_eq(html + ns, ne - ns, "strong")) tag = T_STRONG;
        else if (name_eq(html + ns, ne - ns, "i")) tag = T_I;
        else if (name_eq(html + ns, ne - ns, "em")) tag = T_EM;
        else if (name_eq(html + ns, ne - ns, "code")) tag = T_CODE;
        else if (name_eq(html + ns, ne - ns, "a")) tag = T_A;
        else if (name_eq(html + ns, ne - ns, "br")) tag = T_BR;
        else if (name_eq(html + ns, ne - ns, "hr")) tag = T_HR;
        else if (name_eq(html + ns, ne - ns, "style")) {
            int s = tag_end + 1;
            int e = s;
            while (e + 7 < len && !(html[e] == '<' && html[e + 1] == '/' &&
                   (html[e + 2] == 's' || html[e + 2] == 'S'))) e++;
            int k = s;
            while (k < e && css_n + 1 < MAX_CSS) cssbuf[css_n++] = html[k++];
            if (css_n < MAX_CSS) cssbuf[css_n] = '\0';
            i = e;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        } else if (name_eq(html + ns, ne - ns, "script") || name_eq(html + ns, ne - ns, "head")) {
            i = tag_end + 1;
            int e = i;
            while (e + 8 < len) {
                if (html[e] == '<' && html[e + 1] == '/') {
                    int q = e + 2;
                    int qs = q;
                    while (q < len && ((html[q] >= 'a' && html[q] <= 'z') || (html[q] >= 'A' && html[q] <= 'Z'))) q++;
                    if (name_eq(html + qs, q - qs, name_eq(html + ns, ne - ns, "script") ? "script" : "head")) break;
                }
                e++;
            }
            if (e + 8 >= len) { i = len; break; }
            i = e;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        const char *cls = 0, *id = 0, *sty = 0;
        int clslen = 0, idlen = 0, stylen = 0;
        bool selfclose = false;
        parse_attrs(html + ne, tag_end - ne, &cls, &clslen, &id, &idlen, &sty, &stylen, &selfclose);
        int idx = add_node(tag, sp > 0 ? stack[sp - 1] : root);
        if (idx >= 0) {
            nodes[idx].cls = cls; nodes[idx].clslen = clslen;
            nodes[idx].id = id; nodes[idx].idlen = idlen;
            nodes[idx].style = sty; nodes[idx].stylelen = stylen;
        }
        bool void_tag = (tag == T_BR || tag == T_HR);
        if (idx >= 0 && !void_tag && !selfclose && sp < MAX_DEPTH) {
            stack[sp++] = idx;
        }
        i = tag_end + 1;
    }
    return nodes_n > 1;
}

void HtmlDoc::css_get(const Node &n, const char *prop, char *out, int cap)
{
    out[0] = '\0';
    if (n.style && n.stylelen > 0) {
        if (rust_css_decl(n.style, n.stylelen, prop, out, cap)) return;
    }
    char tag[12], cls[64], id[64];
    node_tag_name(n, tag, (int)sizeof tag);
    copy_cap(cls, (int)sizeof cls, n.cls ? n.cls : "", n.clslen);
    copy_cap(id, (int)sizeof id, n.id ? n.id : "", n.idlen);
    if (css_n > 0 && rust_css_match(cssbuf, css_n, tag, cls, id, prop, out, cap))
        return;
    out[0] = '\0';
}

bool HtmlDoc::css_color(const Node &n, const char *prop, unsigned *out)
{
    char v[48];
    css_get(n, prop, v, (int)sizeof v);
    if (!v[0]) return false;
    int c = rust_css_color(v);
    if (c < 0) return false;
    *out = (unsigned)c;
    return true;
}

int HtmlDoc::css_px(const Node &n, const char *prop, int fallback)
{
    char v[32];
    css_get(n, prop, v, (int)sizeof v);
    if (!v[0]) return fallback;
    int i = 0, val = 0, digits = 0;
    while (v[i] == ' ') i++;
    while (v[i] >= '0' && v[i] <= '9') { val = val * 10 + (v[i] - '0'); digits++; i++; }
    if (!digits) return fallback;
    if (val > 128) val = 128;
    return val;
}

unsigned HtmlDoc::inherited_color(const Node &n, int depth)
{
    unsigned c = 0;
    if (css_color(n, "color", &c)) return c;
    if (n.parent >= 0 && depth < 12) return inherited_color(nodes[n.parent], depth + 1);
    return 0x1a1a1a;
}

bool HtmlDoc::inherited_bold(const Node &n)
{
    char v[24];
    css_get(n, "font-weight", v, (int)sizeof v);
    if (v[0]) return (v[0] == 'b' || v[0] == 'B' || (v[0] == '7' && v[1] == '0'));
    if (n.tag == T_B || n.tag == T_STRONG || n.tag == T_H1 || n.tag == T_H2 || n.tag == T_H3)
        return true;
    if (n.parent >= 0) return inherited_bold(nodes[n.parent]);
    return false;
}

int HtmlDoc::style_base(const Node &n) const
{
    if (n.tag == T_H1) return 3;
    if (n.tag == T_H2) return 2;
    if (n.tag == T_H3) return 1;
    return 0;
}

int HtmlDoc::margin_px(const Node &n, const char *prop, int fallback)
{
    return css_px(n, prop, fallback);
}

int HtmlDoc::build_text(const Node &n, char *out, int cap)
{
    if (!n.text || n.textlen <= 0 || cap <= 1) { if (cap > 0) out[0] = 0; return 0; }
    char mid[512];
    int mn = rust_html_decode(n.text, n.textlen, mid, (int)sizeof mid);
    if (mn < 0) {
        copy_cap(mid, (int)sizeof mid, n.text, n.textlen);
        mn = 0; while (mid[mn]) mn++;
    }
    int o = 0, i = 0;
    while (i < mn && o + 1 < cap) {
        if (mid[i] == '{' && i + 1 < mn && mid[i + 1] == '{') {
            int e = i + 2;
            while (e < mn && e < i + 34 && !(mid[e] == '}' && e + 1 < mn && mid[e + 1] == '}')) e++;
            if (e + 1 < mn && mid[e] == '}' && mid[e + 1] == '}') {
                int ns = i + 2, nl = e - ns;
                bool hit = false;
                for (int k = 0; k < nvars; k++) {
                    if (!vnames || !vnames[k] || !vvals || !vvals[k]) continue;
                    const char *vn = vnames[k];
                    int vl = 0; while (vn[vl]) vl++;
                    if (vl == nl && ci_eq(vn, mid + ns, nl)) {
                        const char *vv = vvals[k];
                        for (int q = 0; vv[q] && o + 1 < cap; q++) out[o++] = vv[q];
                        hit = true;
                        break;
                    }
                }
                if (hit) { i = e + 2; continue; }
            }
        }
        out[o++] = mid[i++];
    }
    out[o] = '\0';
    return o;
}

int HtmlDoc::measure(const char *s, int style)
{
    return cv ? cv->measure(ud, s, style) : 0;
}

void HtmlDoc::emit_rect(int x, int y, int w, int h, unsigned rgb, int radius, int border_rgb)
{
    if (cv && cv->rect) cv->rect(ud, x, y, w, h, rgb, radius, border_rgb);
}

void HtmlDoc::emit_text(int x, int y, const char *s, int style, unsigned rgb)
{
    if (cv && cv->text) cv->text(ud, x, y, s, style, rgb);
}

bool HtmlDoc::is_inline_tag(int tag)
{
    return tag == T_TEXT || tag == T_SPAN || tag == T_B || tag == T_I ||
           tag == T_STRONG || tag == T_EM || tag == T_CODE || tag == T_A || tag == T_BR;
}

int HtmlDoc::flow_run(int idx, int x, int y, int w, bool draw, unsigned color,
                      int base_style, int *cx, int *cy, int *line_h, int *out_next)
{
    (void)y;
    int i = idx;
    while (i >= 0) {
        Node &n = nodes[i];
        if (!is_inline_tag(n.tag)) break;
        if (n.tag == T_BR) {
            *cy += *line_h > 0 ? *line_h : 16;
            *cx = x; *line_h = 0;
            i = n.next;
            continue;
        }
        if (n.tag != T_TEXT) {
            unsigned col = color;
            int st = base_style;
            unsigned cc;
            if (css_color(n, "color", &cc)) col = cc;
            if ((n.tag == T_B || n.tag == T_STRONG) && st == 0) st = 1;
            if (inherited_bold(n) && st == 0) st = 1;
            if (n.first >= 0) {
                int sub = -1;
                flow_run(n.first, x, y, w, draw, col, st, cx, cy, line_h, &sub);
            }
            i = n.next;
            continue;
        }
        char txt[512];
        int tn = build_text(n, txt, (int)sizeof txt);
        if (tn <= 0) { i = n.next; continue; }
        int st = base_style;
        if (st == 0 && inherited_bold(n)) st = 1;
        char word[512];
        int wn = 0;
        for (int k = 0; k <= tn; k++) {
            char ch = k < tn ? txt[k] : ' ';
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                if (wn > 0) {
                    word[wn] = '\0';
                    int ww = measure(word, st);
                    int lh = st >= 3 ? 34 : (st >= 2 ? 24 : 16);
                    if (*cx + ww > x + w && *cx > x) {
                        *cx = x;
                        *cy += *line_h > 0 ? *line_h : lh;
                        *line_h = 0;
                    }
                    if (draw) emit_text(*cx, *cy, word, st, color);
                    *cx += ww;
                    wn = 0;
                    if (lh > *line_h) *line_h = lh;
                }
                int sw = measure(" ", st);
                if (*cx > x && ch != '\n') *cx += sw;
                if (*cx - x > w) { *cx = x; *cy += *line_h; *line_h = 0; }
            } else if (wn + 1 < (int)sizeof word) {
                word[wn++] = ch;
            }
        }
        i = n.next;
    }
    if (out_next) *out_next = i;
    return 0;
}

int HtmlDoc::flow_inline(int idx, int x, int y, int w, bool draw,
                         unsigned color, int base_style, int *out_next)
{
    int cx = x, cy = y, line_h = 0;
    flow_run(idx, x, y, w, draw, color, base_style, &cx, &cy, &line_h, out_next);
    return cy + line_h - y;
}

int HtmlDoc::layout_block(int idx, int x, int y, int w)
{
    Node &n = nodes[idx];
    int def_mt = 0, def_mb = 0;
    if (n.tag == T_H1) { def_mt = 8; def_mb = 8; }
    else if (n.tag == T_H2) { def_mt = 8; def_mb = 6; }
    else if (n.tag == T_H3) { def_mt = 6; def_mb = 4; }
    else if (n.tag == T_P) { def_mt = 6; def_mb = 6; }
    else if (n.tag == T_LI) { def_mt = 2; def_mb = 2; }
    else if (n.tag == T_UL || n.tag == T_OL) { def_mt = 4; def_mb = 4; }
    else if (n.tag == T_HR) { def_mt = 8; def_mb = 8; }
    int mt = css_px(n, "margin-top", css_px(n, "margin", def_mt));
    int mb = css_px(n, "margin-bottom", css_px(n, "margin", def_mb));
    int pad = css_px(n, "padding", 0);
    int y0 = y + mt;
    int px = x + pad;
    int pw = w - 2 * pad;
    if (pw < 8) pw = 8;
    int cy = y0 + pad;
    if (n.tag == T_HR) {
        n.y = y0; n.h = 2;
        return mt + 2 + mb;
    }
    int c = n.first;
    if (n.tag == T_LI && c >= 0) {
        // list bullet handled as a prefix line
        int lh = 16;
        cy += lh;
    }
    while (c >= 0) {
        if (is_inline_tag(nodes[c].tag)) {
            int next = -1;
            int h = flow_inline(c, px, cy, pw, false, inherited_color(n, 0),
                                n.tag == T_H1 ? 3 : (n.tag == T_H2 ? 2 :
                                (n.tag == T_H3 ? 1 : 0)), &next);
            cy += h;
            c = next;
        } else {
            int h = layout_block(c, px, cy, pw);
            cy += h;
            c = nodes[c].next;
        }
    }
    if (n.tag == T_LI) cy += 2;
    int total = (cy + pad) - y0;
    if (total < 0) total = 0;
    n.y = y0;
    n.h = total;
    return mt + total + mb;
}

void HtmlDoc::paint_block(int idx, int x, int y, int w)
{
    (void)y;
    Node &n = nodes[idx];
    unsigned bg, border;
    int pad = css_px(n, "padding", 0);
    int px = x + pad;
    int pw = w - 2 * pad;
    if (pw < 8) pw = 8;
    bool has_bg = css_color(n, "background", &bg) || css_color(n, "background-color", &bg);
    bool has_border = css_color(n, "border-color", &border) || css_color(n, "border", &border);
    int radius = css_px(n, "border-radius", 0);
    if (radius > 12) radius = 12;
    if (has_bg || has_border)
        emit_rect(x, n.y, w, n.h, has_bg ? bg : 0, radius, has_border ? (int)border : -1);
    if (n.tag == T_HR) {
        emit_rect(x, n.y, w, 1, 0xcccccc, 0, -1);
        return;
    }
    unsigned base_color = inherited_color(n, 0);
    int base_style = n.tag == T_H1 ? 3 : (n.tag == T_H2 ? 2 : (n.tag == T_H3 ? 1 : 0));
    int cy = n.y + pad;
    if (n.tag == T_LI) {
        emit_text(px, cy, "- ", base_style, base_color);
        cy += 16;
    }
    int c = n.first;
    while (c >= 0) {
        if (is_inline_tag(nodes[c].tag)) {
            int next = -1;
            int h = flow_inline(c, px, cy, pw, true, base_color, base_style, &next);
            cy += h;
            c = next;
        } else {
            paint_block(c, px, cy, pw);
            cy += css_px(nodes[c], "margin-top", 0) + nodes[c].h +
                  css_px(nodes[c], "margin-bottom", 0);
            c = nodes[c].next;
        }
    }
}

int HtmlDoc::layout(int x, int y, int w, const HtmlCanvas &canvas, void *user,
                    const char *const *names, const char *const *vals, int nv)
{
    cv = &canvas;
    ud = user;
    vnames = names;
    vvals = vals;
    nvars = nv;
    if (nodes_n <= 1 || w <= 0) return 0;
    // Root holds one body child (div). Style the body background if asked.
    Node &body = nodes[1];
    int total = layout_block(1, x, y, w);
    unsigned bg;
    if (css_color(body, "background", &bg) || css_color(body, "background-color", &bg)) {
        emit_rect(x, y, w, total, bg, 0, -1);
    }
    paint_block(1, x, y, w);
    return total;
}

} // namespace wcl
