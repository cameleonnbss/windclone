/* WindClone — small SVG rasterizer for the shared browser image path.
 *
 * Wikipedia logos, wordmarks and most site icons are SVG. A full SVG engine
 * is out of scope for the 64 MiB browser, so this header implements the
 * static subset those files use: <svg> viewBox/width/height, <g> transforms
 * (matrix/translate/scale/rotate), <path> with M/L/H/V/C/S/Q/T/A/Z (absolute
 * and relative), <rect> (with rounded corners), <circle>, <ellipse>,
 * <polyline>, <polygon>, <line>, solid fills, fill-opacity/opacity,
 * fill-rule nonzero/evenodd, named/#hex/rgb() colours and linear/radial
 * gradients approximated by their middle stop. No floating point (integer
 * 16.16 fixed point), scanline fill with 4 sub-scanlines per pixel, output
 * RGB24 composited over white, aspect-preserving fit into maxw x maxh.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SVG_H
#define WINDCLONE_SVG_H

#include <stdint.h>
#include <stddef.h>

#define SVG_MAX_EDGES 4096
#define SVG_MAX_GRAD 8
#define SVG_OUT_MAX 640
#define SVG_MAX_W 1024
#define SVG_MAX_H 1024

struct svg_edge { int32_t x0, y0, x1, y1; };   /* 1/16 px */
static struct svg_edge svg_edges[SVG_MAX_EDGES];
static int svg_nedges, svg_edge_over;
static uint16_t svg_cov[SVG_OUT_MAX];

struct svg_grad { char id[24]; uint32_t c0, c1; int ok; };
static struct svg_grad svg_grads[SVG_MAX_GRAD];
static int svg_ngrad;

struct svg_mat { int32_t a, b, c, d, e, f; };  /* 16.16 */
struct svg_col { uint32_t rgb; int alpha; int none; };
struct svg_state {
    struct svg_mat ctm;
    struct svg_col fill;
    uint32_t stroke;
    int stroke_alpha;
    int evenodd;
    int alpha;          /* group opacity 0..255 */
};

static int32_t svg_mul(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * (int64_t)b) >> 16);
}

static struct svg_mat svg_mat_mul(struct svg_mat A, struct svg_mat B)
{
    struct svg_mat R;
    R.a = svg_mul(A.a, B.a) + svg_mul(A.c, B.b);
    R.b = svg_mul(A.b, B.a) + svg_mul(A.d, B.b);
    R.c = svg_mul(A.a, B.c) + svg_mul(A.c, B.d);
    R.d = svg_mul(A.b, B.c) + svg_mul(A.d, B.d);
    R.e = svg_mul(A.a, B.e) + svg_mul(A.c, B.f) + A.e;
    R.f = svg_mul(A.b, B.e) + svg_mul(A.d, B.f) + A.f;
    return R;
}

static int32_t svg_isqrt64(uint64_t v)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (int32_t)r;
}

/* sqrt of a 16.16 value, result 16.16 */
static int32_t svg_sqrt(int32_t v)
{
    if (v <= 0) return 0;
    return svg_isqrt64((uint64_t)(int64_t)v << 16);
}

static int32_t svg_abs(int32_t v) { return v < 0 ? -v : v; }

/* Parse a decimal number into 16.16 fixed point. */
static int32_t svg_num(const char **pp, int *ok)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') p++;
    int neg = 0;
    if (*p == '+') p++;
    else if (*p == '-') { neg = 1; p++; }
    int64_t ip = 0;
    int any = 0;
    while (*p >= '0' && *p <= '9') { ip = ip * 10 + (*p - '0'); p++; any = 1; }
    int64_t frac = 0, fscale = 1;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9' && fscale < 1000000) {
            frac = frac * 10 + (*p - '0');
            fscale *= 10;
            p++;
            any = 1;
        }
    }
    if (!any) { *ok = 0; *pp = p; if (neg) *pp = p; return 0; }
    int64_t val = (ip << 16) + (frac << 16) / fscale;
    if (neg) val = -val;
    /* Skip a known unit suffix; a command letter must never be consumed. */
    if (*p == '%') p++;
    else {
        int ul = 0;
        if ((p[0] == 'r' || p[0] == 'R') && (p[1] == 'e' || p[1] == 'E') && (p[2] == 'm' || p[2] == 'M')) ul = 3;
        else if (p[0] && p[1] &&
                 ((p[0] == 'p' || p[0] == 'P') && (p[1] == 'x' || p[1] == 'X' || p[1] == 't' || p[1] == 'T' || p[1] == 'c' || p[1] == 'C')) ) ul = 2;
        else if (p[0] && p[1] &&
                 ((p[0] == 'm' || p[0] == 'M') && (p[1] == 'm' || p[1] == 'M')) ) ul = 2;
        else if (p[0] && p[1] &&
                 ((p[0] == 'c' || p[0] == 'C') && (p[1] == 'm' || p[1] == 'M')) ) ul = 2;
        else if (p[0] && p[1] &&
                 ((p[0] == 'i' || p[0] == 'I') && (p[1] == 'n' || p[1] == 'N')) ) ul = 2;
        else if (p[0] && p[1] &&
                 ((p[0] == 'e' || p[0] == 'E') && (p[1] == 'm' || p[1] == 'M' || p[1] == 'x' || p[1] == 'X')) ) ul = 2;
        p += ul;
    }
    *pp = p;
    if (val > (int64_t)1 << 30) val = (int64_t)1 << 30;
    if (val < -((int64_t)1 << 30)) val = -((int64_t)1 << 30);
    *ok = 1;
    return (int32_t)val;
}

static int svg_ci_eq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
    }
    return 1;
}

static int svg_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int svg_strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int svg_streq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

/* Find attribute value in the tag body s[0..len). Returns length or -1. */
static int svg_attr(const char *s, int len, const char *name, char *out, int cap)
{
    int nl = 0;
    while (name[nl]) nl++;
    for (int i = 0; i < len; i++) {
        if (i > 0 && !svg_ws(s[i - 1]) && s[i - 1] != '<') continue;
        if (i + nl >= len) break;
        if (!svg_ci_eq(s + i, name, nl)) continue;
        int j = i + nl;
        if (j < len && (s[j] >= 'a' && s[j] <= 'z')) continue;
        if (j < len && s[j] == '-') continue;
        while (j < len && svg_ws(s[j])) j++;
        if (j >= len || s[j] != '=') continue;
        j++;
        while (j < len && svg_ws(s[j])) j++;
        if (j >= len) return -1;
        char q = s[j];
        if (q == '"' || q == '\'') {
            j++;
            int st = j;
            while (j < len && s[j] != q) j++;
            int n = j - st;
            if (out) {
                int k = n < cap - 1 ? n : cap - 1;
                for (int z = 0; z < k; z++) out[z] = s[st + z];
                if (cap > 0) out[k] = '\0';
            }
            return n;
        }
        int st = j;
        while (j < len && !svg_ws(s[j]) && s[j] != '>' && s[j] != '/') j++;
        int n = j - st;
        if (out) {
            int k = n < cap - 1 ? n : cap - 1;
            for (int z = 0; z < k; z++) out[z] = s[st + z];
            if (cap > 0) out[k] = '\0';
        }
        return n;
    }
    if (out && cap > 0) out[0] = '\0';
    return -1;
}

/* Like svg_attr but returns a slice into the tag body (large values). */
static int svg_attr_slice(const char *s, int len, const char *name, const char **out, int *outlen)
{
    int nl = 0;
    while (name[nl]) nl++;
    for (int i = 0; i < len; i++) {
        if (i > 0 && !svg_ws(s[i - 1]) && s[i - 1] != '<') continue;
        if (i + nl >= len) break;
        if (!svg_ci_eq(s + i, name, nl)) continue;
        int j = i + nl;
        if (j < len && ((s[j] >= 'a' && s[j] <= 'z') || s[j] == '-')) continue;
        while (j < len && svg_ws(s[j])) j++;
        if (j >= len || s[j] != '=') continue;
        j++;
        while (j < len && svg_ws(s[j])) j++;
        if (j >= len) return -1;
        char q = s[j];
        if (q == '"' || q == '\'') {
            j++;
            int st = j;
            while (j < len && s[j] != q) j++;
            *out = s + st;
            *outlen = j - st;
            return j - st;
        }
        int st = j;
        while (j < len && !svg_ws(s[j]) && s[j] != '>' && s[j] != '/') j++;
        *out = s + st;
        *outlen = j - st;
        return j - st;
    }
    *out = s;
    *outlen = 0;
    return -1;
}

static void svg_parse_number_attr(const char *s, int len, const char *name, int32_t *out, int *have)
{
    char v[48];
    if (svg_attr(s, len, name, v, (int)sizeof v) >= 0) {
        const char *p = v;
        int ok = 0;
        int32_t n = svg_num(&p, &ok);
        if (ok) { *out = n; if (have) *have = 1; }
    }
}

/* --- colours ---------------------------------------------------------- */
static int svg_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static uint32_t svg_color_parse(const char *s, int len, int *none, int *aout)
{
    int i = 0;
    while (i < len && svg_ws(s[i])) i++;
    int e = len;
    while (e > i && svg_ws(s[e - 1])) e--;
    if (none) *none = 0;
    if (aout) *aout = 255;
    if (e - i <= 0) return 0;
    if (e - i == 4 && svg_ci_eq(s + i, "none", 4)) { if (none) *none = 1; return 0; }
    if (e - i == 11 && svg_ci_eq(s + i, "transparent", 11)) { if (none) *none = 1; return 0; }
    if (s[i] == '#') {
        int n = e - i - 1;
        if (n == 3 || n == 4) {
            int r = svg_hexval(s[i + 1]), g = svg_hexval(s[i + 2]), b = svg_hexval(s[i + 3]);
            if (r >= 0 && g >= 0 && b >= 0) {
                if (n == 4 && aout) { int a = svg_hexval(s[i + 4]); if (a >= 0) *aout = a * 17; }
                return (uint32_t)(r * 17) << 16 | (uint32_t)(g * 17) << 8 | (uint32_t)(b * 17);
            }
        } else if (n == 6 || n == 8) {
            int r1 = svg_hexval(s[i + 1]), r2 = svg_hexval(s[i + 2]);
            int g1 = svg_hexval(s[i + 3]), g2 = svg_hexval(s[i + 4]);
            int b1 = svg_hexval(s[i + 5]), b2 = svg_hexval(s[i + 6]);
            if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
                if (n == 8 && aout) {
                    int a1 = svg_hexval(s[i + 7]), a2 = svg_hexval(s[i + 8]);
                    if (a1 >= 0 && a2 >= 0) *aout = a1 * 17 + a2;
                }
                return (uint32_t)(r1 * 16 + r2) << 16 | (uint32_t)(g1 * 16 + g2) << 8 |
                       (uint32_t)(b1 * 16 + b2);
            }
        }
        return 0;
    }
    if ((e - i > 4 && svg_ci_eq(s + i, "rgb(", 4)) || (e - i > 5 && svg_ci_eq(s + i, "rgba(", 5))) {
        int k = i + (s[i + 3] == 'a' || s[i + 3] == 'A' ? 5 : 4);
        int comp[4] = { 0, 0, 0, 255 };
        int ci = 0;
        while (k < e && ci < 4) {
            while (k < e && (svg_ws(s[k]) || s[k] == ',')) k++;
            if (k >= e || s[k] == ')') break;
            int ip = 0, fp = 0, fs = 1, pct = 0;
            while (k < e && s[k] >= '0' && s[k] <= '9') { ip = ip * 10 + (s[k] - '0'); k++; }
            if (k < e && s[k] == '.') {
                k++;
                while (k < e && s[k] >= '0' && s[k] <= '9' && fs < 1000) {
                    fp = fp * 10 + (s[k] - '0'); fs *= 10; k++;
                }
            }
            if (k < e && s[k] == '%') { pct = 1; k++; }
            int val = ip;
            if (pct) val = (ip * 255 + 50) / 100;
            else if (ci == 3) val = ip * 255 / 100;
            comp[ci++] = val;
            while (k < e && !svg_ws(s[k]) && s[k] != ',' && s[k] != ')') k++;
        }
        if (aout && ci >= 4 && comp[3] >= 0 && comp[3] <= 255) *aout = comp[3];
        uint32_t r = (uint32_t)(comp[0] < 0 ? 0 : comp[0] > 255 ? 255 : comp[0]);
        uint32_t g = (uint32_t)(comp[1] < 0 ? 0 : comp[1] > 255 ? 255 : comp[1]);
        uint32_t b = (uint32_t)(comp[2] < 0 ? 0 : comp[2] > 255 ? 255 : comp[2]);
        return (r << 16) | (g << 8) | b;
    }
    struct { const char *n; uint32_t c; } names[] = {
        {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xff0000}, {"green", 0x008000},
        {"blue", 0x0000ff}, {"yellow", 0xffff00}, {"gray", 0x808080}, {"grey", 0x808080},
        {"silver", 0xc0c0c0}, {"maroon", 0x800000}, {"navy", 0x000080}, {"teal", 0x008080},
        {"purple", 0x800080}, {"orange", 0xffa500}, {"lime", 0x00ff00}, {"aqua", 0x00ffff},
        {"fuchsia", 0xff00ff}, {"olive", 0x808000}, {"brown", 0xa52a2a}, {"pink", 0xffc0cb},
        {"darkgray", 0xa9a9a9}, {"darkgrey", 0xa9a9a9}, {"lightgray", 0xd3d3d3},
        {"lightgrey", 0xd3d3d3}, {"gold", 0xffd700}, {"cyan", 0x00ffff}, {"magenta", 0xff00ff},
        {"currentcolor", 0x000000},
    };
    for (unsigned k = 0; k < sizeof names / sizeof names[0]; k++) {
        int nl = 0;
        while (names[k].n[nl]) nl++;
        if (e - i == nl && svg_ci_eq(s + i, names[k].n, nl)) return names[k].c;
    }
    return 0;
}

static int svg_grad_find(const char *id)
{
    for (int i = 0; i < svg_ngrad; i++)
        if (svg_grads[i].ok) {
            int k = 0;
            while (id[k] && svg_grads[i].id[k] == id[k]) k++;
            if (id[k] == '\0' && svg_grads[i].id[k] == '\0') return i;
        }
    return -1;
}

/* Resolve fill/stroke paint value into a colour. */
static void svg_paint(const char *v, int len, int is_fill, struct svg_col *fill, uint32_t *stroke,
                      int *stroke_alpha, int *alpha_out)
{
    int i = 0;
    (void)alpha_out;
    while (i < len && svg_ws(v[i])) i++;
    int e = len;
    while (e > i && svg_ws(v[e - 1])) e--;
    if (e - i <= 0) return;
    if (e - i > 5 && svg_ci_eq(v + i, "url(#", 5)) {
        char id[24];
        int k = i + 5, o = 0;
        while (k < e && v[k] != ')' && o < 23) id[o++] = v[k++];
        id[o] = '\0';
        int g = svg_grad_find(id);
        uint32_t c = 0x808080;
        if (g >= 0) {
            int r0 = (int)((svg_grads[g].c0 >> 16) & 255), g0 = (int)((svg_grads[g].c0 >> 8) & 255), b0 = (int)(svg_grads[g].c0 & 255);
            int r1 = (int)((svg_grads[g].c1 >> 16) & 255), g1 = (int)((svg_grads[g].c1 >> 8) & 255), b1 = (int)(svg_grads[g].c1 & 255);
            c = (uint32_t)((r0 + r1) / 2) << 16 | (uint32_t)((g0 + g1) / 2) << 8 | (uint32_t)((b0 + b1) / 2);
        }
        if (is_fill) { fill->rgb = c; fill->none = 0; }
        else { *stroke = c; *stroke_alpha = 255; }
        return;
    }
    int none = 0, alpha = 255;
    uint32_t c = svg_color_parse(v + i, e - i, &none, &alpha);
    if (is_fill) {
        fill->rgb = c; fill->none = none; fill->alpha = alpha;
    } else {
        *stroke = c; *stroke_alpha = none ? 0 : alpha;
    }
}

/* Parse style="fill:...;opacity:...". */
static void svg_apply_style(const char *st, int len, struct svg_col *fill, int *evenodd,
                            int *opacity, int *fill_opacity)
{
    int i = 0;
    while (i < len) {
        int ps = i;
        while (i < len && st[i] != ';') i++;
        int pe = i;
        if (i < len) i++;
        int c = -1;
        for (int k = ps; k < pe; k++) if (st[k] == ':') { c = k; break; }
        if (c < 0) continue;
        const char *pn = st + ps;
        int pnl = c - ps;
        while (pnl > 0 && svg_ws(pn[0])) { pn++; pnl--; }
        while (pnl > 0 && svg_ws(pn[pnl - 1])) pnl--;
        const char *pv = st + c + 1;
        int pvl = pe - c - 1;
        while (pvl > 0 && svg_ws(pv[0])) { pv++; pvl--; }
        while (pvl > 0 && svg_ws(pv[pvl - 1])) pvl--;
        if (pnl == 4 && svg_ci_eq(pn, "fill", 4)) {
            svg_paint(pv, pvl, 1, fill, 0, 0, 0);
        } else if (pnl == 12 && svg_ci_eq(pn, "fill-opacity", 12)) {
            const char *p = pv;
            int ok = 0;
            int32_t v = svg_num(&p, &ok);
            if (ok) {
                int pc = pvl > 0 && pv[pvl - 1] == '%';
                if (pc) v = svg_mul(v, 65536 / 100);
                if (v < 0) v = 0;
                if (v > 65536) v = 65536;
                *fill_opacity = (int)((v * 255 + 32768) >> 16);
            }
        } else if (pnl == 7 && svg_ci_eq(pn, "opacity", 7)) {
            const char *p = pv;
            int ok = 0;
            int32_t v = svg_num(&p, &ok);
            if (ok) {
                if (pvl > 0 && pv[pvl - 1] == '%') v = svg_mul(v, 65536 / 100);
                if (v < 0) v = 0;
                if (v > 65536) v = 65536;
                *opacity = (int)((v * 255 + 32768) >> 16);
            }
        } else if (pnl == 10 && svg_ci_eq(pn, "fill-rule", 10)) {
            if (pvl == 7 && svg_ci_eq(pv, "evenodd", 7)) *evenodd = 1;
            else if (pvl == 7 && svg_ci_eq(pv, "nonzero", 7)) *evenodd = 0;
        }
    }
}

/* --- edges ------------------------------------------------------------ */
static void svg_edge_add(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (y0 == y1) return;
    if (svg_nedges >= SVG_MAX_EDGES) { svg_edge_over = 1; return; }
    struct svg_edge *e = &svg_edges[svg_nedges++];
    e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1;
}

/* Add a line from user-space p0 to p1 after applying ctm. */
static void svg_line_user(const struct svg_mat *m, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t X0 = svg_mul(m->a, x0) + svg_mul(m->c, y0) + m->e;
    int32_t Y0 = svg_mul(m->b, x0) + svg_mul(m->d, y0) + m->f;
    int32_t X1 = svg_mul(m->a, x1) + svg_mul(m->c, y1) + m->e;
    int32_t Y1 = svg_mul(m->b, x1) + svg_mul(m->d, y1) + m->f;
    /* 16.16 px -> 1/16 px */
    svg_edge_add(X0 >> 12, Y0 >> 12, X1 >> 12, Y1 >> 12);
}

static int32_t svg_px16(int32_t v)
{
    int32_t r = v >> 12;
    if (r > 1000000) r = 1000000;
    if (r < -1000000) r = -1000000;
    return r;
}

static void svg_point_to_out(const struct svg_mat *m, int32_t x, int32_t y, int32_t *ox, int32_t *oy)
{
    *ox = svg_px16(svg_mul(m->a, x) + svg_mul(m->c, y) + m->e);
    *oy = svg_px16(svg_mul(m->b, x) + svg_mul(m->d, y) + m->f);
}

/* Composite one shape (current svg_edges) into out. */
static void svg_fill(const struct svg_col *fill, int alpha, int evenodd, uint8_t *out, int dw, int dh)
{
    if (svg_nedges <= 0 || fill->none || alpha <= 0) { svg_nedges = 0; svg_edge_over = 0; return; }
    if (svg_edge_over) { svg_nedges = 0; svg_edge_over = 0; return; }
    if (dw > SVG_OUT_MAX) dw = SVG_OUT_MAX;
    int fr = (int)((fill->rgb >> 16) & 255), fg = (int)((fill->rgb >> 8) & 255), fb = (int)(fill->rgb & 255);
    int fa = alpha * fill->alpha / 255;
    for (int row = 0; row < dh; row++) {
        for (int k = 0; k < dw; k++) svg_cov[k] = 0;
        for (int s = 0; s < 4; s++) {
            int32_t ys = row * 16 + 2 + s * 4;
            struct svg_x { int32_t x; int dir; } xs[256];
            int nx = 0;
            for (int ei = 0; ei < svg_nedges; ei++) {
                const struct svg_edge *e = &svg_edges[ei];
                int32_t ay = e->y0, by = e->y1, ax = e->x0, bx = e->x1, dir = 1;
                if (ay > by) { int32_t t = ay; ay = by; by = t; t = ax; ax = bx; bx = t; dir = -1; }
                if (ys < ay || ys >= by) continue;
                int64_t num = (int64_t)(bx - ax) * (int64_t)(ys - ay);
                int64_t den = (int64_t)(by - ay);
                int32_t x = ax + (int32_t)(num / den);
                if (nx < 256) { xs[nx].x = x; xs[nx].dir = (int)dir; nx++; }
            }
            /* insertion sort by x */
            for (int a = 1; a < nx; a++) {
                struct svg_x t = xs[a];
                int b = a - 1;
                while (b >= 0 && xs[b].x > t.x) { xs[b + 1] = xs[b]; b--; }
                xs[b + 1] = t;
            }
            int wind = 0;
            int in = 0;
            int32_t span0 = 0;
            for (int a = 0; a < nx; a++) {
                int prev_in = in;
                if (evenodd) wind ^= 1;
                else wind += xs[a].dir;
                in = evenodd ? (wind != 0) : (wind != 0);
                if (!prev_in && in) span0 = xs[a].x;
                else if (prev_in && !in) {
                    int32_t xa = span0, xb = xs[a].x;
                    if (xb <= xa) continue;
                    if (xa < 0) xa = 0;
                    if (xb > dw * 16) xb = dw * 16;
                    if (xa >= xb) continue;
                    int px = xa >> 4;
                    int endpx = (xb - 1) >> 4;
                    for (; px <= endpx && px < dw; px++) {
                        int32_t l = px * 16, rr = l + 16;
                        int32_t lo = xa > l ? xa : l;
                        int32_t hi = xb < rr ? xb : rr;
                        if (hi > lo) svg_cov[px] = (uint16_t)(svg_cov[px] + (hi - lo));
                    }
                }
            }
        }
        uint8_t *drow = out + (unsigned long)row * (unsigned long)dw * 3UL;
        for (int x = 0; x < dw; x++) {
            int c = svg_cov[x];
            if (c <= 0) continue;
            if (c > 64) c = 64;
            int a = c * fa / 64;
            if (a <= 0) continue;
            uint8_t *d = drow + x * 3;
            if (a >= 255) { d[0] = (uint8_t)fr; d[1] = (uint8_t)fg; d[2] = (uint8_t)fb; }
            else {
                d[0] = (uint8_t)((d[0] * (255 - a) + fr * a + 127) / 255);
                d[1] = (uint8_t)((d[1] * (255 - a) + fg * a + 127) / 255);
                d[2] = (uint8_t)((d[2] * (255 - a) + fb * a + 127) / 255);
            }
        }
    }
    svg_nedges = 0;
    svg_edge_over = 0;
}

/* --- path parsing ----------------------------------------------------- */
struct svg_path {
    struct svg_mat m;
    int32_t cx, cy, sx, sy;
    int32_t lcx, lcy;
    int last_cmd;
};

/* Cubic Bezier flatten. */
static void svg_curve(struct svg_path *p, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                      int32_t x3, int32_t y3)
{
    int32_t x0 = p->cx, y0 = p->cy;
    /* estimate length in pixels with control polygon */
    int32_t ox0, oy0, ox1, oy1, ox2, oy2, ox3, oy3;
    svg_point_to_out(&p->m, x0, y0, &ox0, &oy0);
    svg_point_to_out(&p->m, x1, y1, &ox1, &oy1);
    svg_point_to_out(&p->m, x2, y2, &ox2, &oy2);
    svg_point_to_out(&p->m, x3, y3, &ox3, &oy3);
    int32_t len = svg_abs(ox1 - ox0) + svg_abs(oy1 - oy0) + svg_abs(ox2 - ox1) + svg_abs(oy2 - oy1) +
                  svg_abs(ox3 - ox2) + svg_abs(oy3 - oy2);
    int n = (int)(len / 24) + 2;          /* 24/16 = 1.5 px per segment */
    if (n < 3) n = 3;
    if (n > 28) n = 28;
    int32_t px = x0, py = y0;
    for (int i = 1; i <= n; i++) {
        int32_t t = (int32_t)(((int64_t)i << 16) / n);
        int32_t u = 65536 - t;
        int32_t a = svg_mul(svg_mul(u, u), u);
        int32_t b = 3 * svg_mul(svg_mul(u, u), t);
        int32_t c = 3 * svg_mul(svg_mul(u, t), t);
        int32_t d = svg_mul(svg_mul(t, t), t);
        int32_t qx = svg_mul(a, x0) + svg_mul(b, x1) + svg_mul(c, x2) + svg_mul(d, x3);
        int32_t qy = svg_mul(a, y0) + svg_mul(b, y1) + svg_mul(c, y2) + svg_mul(d, y3);
        svg_line_user(&p->m, px, py, qx, qy);
        px = qx; py = qy;
    }
    p->cx = x3; p->cy = y3;
}

static void svg_quad(struct svg_path *p, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    int32_t x0 = p->cx, y0 = p->cy;
    /* elevate to cubic */
    int32_t c1x = x0 + 2 * (x1 - x0) / 3, c1y = y0 + 2 * (y1 - y0) / 3;
    int32_t c2x = x2 + 2 * (x1 - x2) / 3, c2y = y2 + 2 * (y1 - y2) / 3;
    svg_curve(p, c1x, c1y, c2x, c2y, x2, y2);
}

/* Elliptical arc: endpoint parameterization, sampled with fixed-point steps. */
static void svg_arc(struct svg_path *p, int32_t rx, int32_t ry, int32_t rot_deg,
                    int laf, int sf, int32_t ex, int32_t ey)
{
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    if (rx == 0 || ry == 0 || (p->cx == ex && p->cy == ey)) {
        if (p->cx != ex || p->cy != ey) svg_line_user(&p->m, p->cx, p->cy, ex, ey);
        p->cx = ex; p->cy = ey;
        return;
    }
    /* Work in 16.16 with int64 intermediates. Rotation sin/cos via 1-degree table. */
    static const int16_t svg_sin[91] = {
        0,17,35,52,70,87,105,122,139,156,174,191,208,225,242,259,276,292,309,326,
        342,358,375,391,407,423,438,454,469,485,500,515,530,545,559,574,588,602,
        616,629,643,656,669,682,695,707,719,731,743,755,766,777,788,799,809,819,
        829,839,848,857,866,875,883,891,899,906,914,921,927,934,940,946,951,956,
        961,966,970,974,978,982,985,988,990,993,995,996,998,999,999,1000,1000
    };
    int32_t ang = rot_deg % 360;
    if (ang < 0) ang += 360;
    int32_t sa, ca;
    {
        int d = ang % 90;
        int q = ang / 90;
        int sv = svg_sin[90 - d];
        int cv = svg_sin[d];
        if (q == 0) { sa = sv; ca = cv; }
        else if (q == 1) { sa = cv; ca = -sv; }
        else if (q == 2) { sa = -sv; ca = -cv; }
        else { sa = -cv; ca = sv; }
        sa = sa * 65536 / 1000;
        ca = ca * 65536 / 1000;
    }
    int32_t x1 = p->cx, y1 = p->cy;
    int32_t dx = (x1 - ex) / 2, dy = (y1 - ey) / 2;
    int32_t x1p = svg_mul(ca, dx) + svg_mul(sa, dy);
    int32_t y1p = -svg_mul(sa, dx) + svg_mul(ca, dy);
    int64_t rx2 = (int64_t)rx * rx, ry2 = (int64_t)ry * ry;
    int64_t xp2 = (int64_t)x1p * x1p, yp2 = (int64_t)y1p * y1p;
    /* scale radii if needed */
    if (rx2 > 0 && ry2 > 0) {
        int64_t l = (xp2 * 65536) / rx2 + (yp2 * 65536) / ry2;
        if (l > 65536) {
            if (l > 0x7fffffffLL) l = 0x7fffffffLL;
            int32_t k = svg_sqrt((int32_t)l);
            if (k > 0) {
                rx = (int32_t)((int64_t)rx * 65536 / k);
                ry = (int32_t)((int64_t)ry * 65536 / k);
                rx2 = (int64_t)rx * rx; ry2 = (int64_t)ry * ry;
            }
        }
    }
    int64_t num = rx2 * ry2 - rx2 * yp2 - ry2 * xp2;
    if (num < 0) num = 0;
    int64_t den = rx2 * yp2 + ry2 * xp2;
    int32_t coef = 0;
    if (den > 0) {
        /* num/den is in 16.16 squared scale -> sqrt gives 16.16 */
        int64_t q = (num * 65536) / den;
        if (q > 0x7fffffffLL) q = 0x7fffffffLL;
        coef = svg_sqrt((int32_t)q);
    }
    if (laf == sf) coef = -coef;
    int32_t cxp = 0, cyp = 0;
    if (ry != 0) cxp = (int32_t)(((int64_t)coef * rx * y1p) / ((int64_t)ry * 65536));
    if (rx != 0) cyp = (int32_t)(-((int64_t)coef * ry * x1p) / ((int64_t)rx * 65536));
    int32_t ccx = svg_mul(ca, cxp) - svg_mul(sa, cyp) + (x1 + ex) / 2;
    int32_t ccy = svg_mul(sa, cxp) + svg_mul(ca, cyp) + (y1 + ey) / 2;
    /* start angle vector (in unrotated ellipse space) and end vector */
    int32_t ux = (rx != 0) ? (int32_t)(((int64_t)(x1p - cxp) << 16) / rx) : 0;
    int32_t uy = (ry != 0) ? (int32_t)(((int64_t)(y1p - cyp) << 16) / ry) : 0;
    int32_t vx = (rx != 0) ? (int32_t)(((int64_t)(-x1p - cxp) << 16) / rx) : 0;
    int32_t vy = (ry != 0) ? (int32_t)(((int64_t)(-y1p - cyp) << 16) / ry) : 0;
    /* angles by atan2 approximation using a 91-entry sin table */
    int a0 = 0, a1 = 0;
    {
        /* atan2 in degrees using binary search on sin table is overkill; use a
         * coarse polynomial: atan(x) ~ x*(0.995 - 0.28*x^2) for |x|<=1 (max 1.5 deg). */
        for (int which = 0; which < 2; which++) {
            int32_t X = which ? vx : ux, Y = which ? vy : uy;
            int32_t Q10 = 1000; /* 1.0 */
            int32_t ax = svg_abs(X), ay = svg_abs(Y);
            int deg;
            if (ay == 0) deg = 0;
            else if (ax == 0) deg = 90;
            else if (ay <= ax) {
                int32_t r = (int32_t)(((int64_t)ay * Q10) / ax);
                deg = (int)(((int64_t)r * (995 - (int64_t)r * r * 280 / 1000000)) / 1000);
            } else {
                int32_t r = (int32_t)(((int64_t)ax * Q10) / ay);
                deg = 90 - (int)(((int64_t)r * (995 - (int64_t)r * r * 280 / 1000000)) / 1000);
            }
            if (X < 0) deg = 180 - deg;
            if (Y < 0) deg = -deg;
            if (which == 0) a0 = deg; else a1 = deg;
        }
    }
    int dth = a1 - a0;
    while (dth > 180) dth -= 360;
    while (dth < -180) dth += 360;
    if (!sf && dth > 0) dth -= 360;
    if (sf && dth < 0) dth += 360;
    int steps = (dth < 0 ? -dth : dth) / 5 + 1;
    if (steps < 1) steps = 1;
    if (steps > 72) steps = 72;
    /* step rotation in 16.16 from the table */
    int step_deg = dth / steps;
    int32_t ss, cs;
    {
        /* normalize to [0,90) plus quadrant */
        int ad = step_deg;
        while (ad < 0) ad += 360;
        while (ad >= 360) ad -= 360;
        int quad = ad / 90;
        int d = ad % 90;
        int sv = svg_sin[d] * 65536 / 1000;
        int cv = svg_sin[90 - d] * 65536 / 1000;
        if (quad == 0) { ss = sv; cs = cv; }
        else if (quad == 1) { ss = cv; cs = -sv; }
        else if (quad == 2) { ss = -sv; cs = -cv; }
        else { ss = -cv; cs = sv; }
    }
    /* current point in unrotated ellipse space: P = (rx*cos, ry*sin) */
    int32_t Px = x1p - cxp, Py = y1p - cyp;
    int32_t ppx = p->cx, ppy = p->cy;
    for (int i = 1; i <= steps; i++) {
        /* rotate P by step angle */
        int32_t nx = svg_mul(cs, Px) - svg_mul(ss, Py);
        int32_t ny = svg_mul(ss, Px) + svg_mul(cs, Py);
        Px = nx; Py = ny;
        int32_t qx, qy;
        if (i == steps) { qx = ex; qy = ey; }
        else {
            qx = svg_mul(ca, Px + cxp) - svg_mul(sa, Py + cyp) + (x1 + ex) / 2;
            qy = svg_mul(sa, Px + cxp) + svg_mul(ca, Py + cyp) + (y1 + ey) / 2;
            (void)ccx; (void)ccy;
        }
        svg_line_user(&p->m, ppx, ppy, qx, qy);
        ppx = qx; ppy = qy;
    }
    p->cx = ex; p->cy = ey;
}

static void svg_path_data(struct svg_path *p, const struct svg_mat *m, const char *d, int len)
{
    p->m = *m;
    p->cx = p->cy = p->sx = p->sy = 0;
    p->lcx = p->lcy = 0;
    p->last_cmd = 0;
    const char *s = d, *end = d + len;
    char cmd = 0;
    int started = 0;
    while (s < end) {
        while (s < end && (svg_ws(*s) || *s == ',')) s++;
        if (s >= end) break;
        if ((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z')) {
            cmd = *s++;
            if (cmd == 'Z' || cmd == 'z') {
                if (started) {
                    if (p->cx != p->sx || p->cy != p->sy)
                        svg_line_user(&p->m, p->cx, p->cy, p->sx, p->sy);
                    p->cx = p->sx; p->cy = p->sy;
                }
                p->last_cmd = 'Z';
                continue;
            }
        } else if (!cmd) break;
        int rel = cmd >= 'a' && cmd <= 'z';
        char c = (char)(rel ? cmd - 32 : cmd);
        int ok = 0;
        if (c == 'M') {
            int32_t x = svg_num(&s, &ok);
            int32_t y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x += p->cx; y += p->cy; }
            p->cx = x; p->cy = y;
            p->sx = x; p->sy = y;
            started = 1;
            p->last_cmd = c;
            cmd = rel ? 'l' : 'L';
            continue;
        } else if (c == 'L') {
            int32_t x = svg_num(&s, &ok);
            int32_t y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x += p->cx; y += p->cy; }
            svg_line_user(&p->m, p->cx, p->cy, x, y);
            p->cx = x; p->cy = y;
            p->last_cmd = c;
        } else if (c == 'H') {
            int32_t x = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) x += p->cx;
            svg_line_user(&p->m, p->cx, p->cy, x, p->cy);
            p->cx = x;
            p->last_cmd = c;
        } else if (c == 'V') {
            int32_t y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) y += p->cy;
            svg_line_user(&p->m, p->cx, p->cy, p->cx, y);
            p->cy = y;
            p->last_cmd = c;
        } else if (c == 'C') {
            int32_t x1 = svg_num(&s, &ok), y1 = svg_num(&s, &ok);
            int32_t x2 = svg_num(&s, &ok), y2 = svg_num(&s, &ok);
            int32_t x = svg_num(&s, &ok), y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x1 += p->cx; y1 += p->cy; x2 += p->cx; y2 += p->cy; x += p->cx; y += p->cy; }
            svg_curve(p, x1, y1, x2, y2, x, y);
            p->lcx = x2; p->lcy = y2;
            p->last_cmd = c;
        } else if (c == 'S') {
            int32_t x2 = svg_num(&s, &ok), y2 = svg_num(&s, &ok);
            int32_t x = svg_num(&s, &ok), y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x2 += p->cx; y2 += p->cy; x += p->cx; y += p->cy; }
            int32_t x1 = p->cx, y1 = p->cy;
            if (p->last_cmd == 'C' || p->last_cmd == 'S') {
                x1 = 2 * p->cx - p->lcx; y1 = 2 * p->cy - p->lcy;
            }
            svg_curve(p, x1, y1, x2, y2, x, y);
            p->lcx = x2; p->lcy = y2;
            p->last_cmd = c;
        } else if (c == 'Q') {
            int32_t x1 = svg_num(&s, &ok), y1 = svg_num(&s, &ok);
            int32_t x = svg_num(&s, &ok), y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x1 += p->cx; y1 += p->cy; x += p->cx; y += p->cy; }
            svg_quad(p, x1, y1, x, y);
            p->lcx = x1; p->lcy = y1;
            p->last_cmd = c;
        } else if (c == 'T') {
            int32_t x = svg_num(&s, &ok), y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x += p->cx; y += p->cy; }
            int32_t x1 = p->cx, y1 = p->cy;
            if (p->last_cmd == 'Q' || p->last_cmd == 'T') {
                x1 = 2 * p->cx - p->lcx; y1 = 2 * p->cy - p->lcy;
            }
            svg_quad(p, x1, y1, x, y);
            p->lcx = x1; p->lcy = y1;
            p->last_cmd = c;
        } else if (c == 'A') {
            int32_t rx = svg_num(&s, &ok), ry = svg_num(&s, &ok);
            int32_t rot = svg_num(&s, &ok);
            while (s < end && (svg_ws(*s) || *s == ',')) s++;
            if (s >= end) break;
            int laf = *s++ == '1';
            while (s < end && (svg_ws(*s) || *s == ',')) s++;
            if (s >= end) break;
            int sf = *s++ == '1';
            int32_t x = svg_num(&s, &ok), y = svg_num(&s, &ok);
            if (!ok) break;
            if (rel) { x += p->cx; y += p->cy; }
            svg_arc(p, rx, ry, rot, laf, sf, x, y);
            p->last_cmd = c;
        } else {
            break;
        }
    }
}

/* Parse transform="..." into m. */
static struct svg_mat svg_parse_transform(const char *s, int len)
{
    struct svg_mat m = { 65536, 0, 0, 65536, 0, 0 };
    int i = 0;
    while (i < len) {
        while (i < len && (svg_ws(s[i]) || s[i] == ',')) i++;
        if (i >= len) break;
        int ns = i;
        while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z'))) i++;
        int nl = i - ns;
        while (i < len && svg_ws(s[i])) i++;
        if (i >= len || s[i] != '(') break;
        i++;
        int as = i;
        while (i < len && s[i] != ')') i++;
        int ae = i;
        if (i < len) i++;
        struct svg_mat t = { 65536, 0, 0, 65536, 0, 0 };
        const char *p = s + as, *e = s + ae;
        int ok = 0;
        if (nl == 9 && svg_ci_eq(s + ns, "translate", 9)) {
            int32_t x = svg_num(&p, &ok);
            int32_t y = 0;
            if (p < e && (svg_ws(*p) || *p == ',')) { const char *q = p; y = svg_num(&q, &ok); if (ok) p = q; }
            if (!ok) { ok = 0; x = 0; }
            t.e = x; t.f = y;
        } else if (nl == 5 && svg_ci_eq(s + ns, "scale", 5)) {
            int32_t x = svg_num(&p, &ok);
            int32_t y = x;
            if (p < e && (svg_ws(*p) || *p == ',')) { const char *q = p; int o2 = 0; int32_t v = svg_num(&q, &o2); if (o2) { y = v; p = q; } }
            if (!ok) { x = 65536; y = 65536; }
            t.a = x; t.d = y;
        } else if (nl == 6 && svg_ci_eq(s + ns, "matrix", 6)) {
            int32_t v[6];
            for (int k = 0; k < 6; k++) { int o2 = 0; v[k] = svg_num(&p, &o2); if (!o2) { v[k] = k < 4 ? (k == 0 || k == 3 ? 65536 : 0) : 0; } }
            t.a = v[0]; t.b = v[1]; t.c = v[2]; t.d = v[3]; t.e = v[4]; t.f = v[5];
        } else if (nl == 6 && svg_ci_eq(s + ns, "rotate", 6)) {
            int32_t deg = svg_num(&p, &ok);
            int32_t cx = 0, cy = 0;
            if (ok && p < e) {
                const char *q = p;
                int o2 = 0;
                int32_t v1 = svg_num(&q, &o2);
                if (o2) { int o3 = 0; int32_t v2 = svg_num(&q, &o3); if (o3) { cx = v1; cy = v2; } }
            }
            if (!ok) deg = 0;
            int ad = deg % 360;
            if (ad < 0) ad += 360;
            /* sin/cos via the same small table in svg_arc: 1 deg precision */
            static const int16_t sn[91] = {
                0,17,35,52,70,87,105,122,139,156,174,191,208,225,242,259,276,292,309,326,
                342,358,375,391,407,423,438,454,469,485,500,515,530,545,559,574,588,602,
                616,629,643,656,669,682,695,707,719,731,743,755,766,777,788,799,809,819,
                829,839,848,857,866,875,883,891,899,906,914,921,927,934,940,946,951,956,
                961,966,970,974,978,982,985,988,990,993,995,996,998,999,999,1000,1000
            };
            int quad = ad / 90, d = ad % 90;
            int sv = sn[d] * 65536 / 1000, cv = sn[90 - d] * 65536 / 1000;
            int32_t s32, c32;
            if (quad == 0) { s32 = sv; c32 = cv; }
            else if (quad == 1) { s32 = cv; c32 = -sv; }
            else if (quad == 2) { s32 = -sv; c32 = -cv; }
            else { s32 = -cv; c32 = sv; }
            struct svg_mat r = { c32, s32, -s32, c32, 0, 0 };
            if (cx || cy) {
                struct svg_mat t1 = { 65536, 0, 0, 65536, cx, cy };
                struct svg_mat t2 = { 65536, 0, 0, 65536, -cx, -cy };
                r = svg_mat_mul(svg_mat_mul(t1, r), t2);
            }
            t = r;
        }
        m = svg_mat_mul(m, t);
    }
    return m;
}

/* Apply an element's style + presentation attributes to a child state. */
static void svg_elem_state(const char *tag, int tlen, const struct svg_state *base, struct svg_state *st)
{
    *st = *base;
    char v[160];
    int op = 255, fop = 255;
    if (svg_attr(tag, tlen, "transform", v, (int)sizeof v) >= 0) {
        struct svg_mat tm = svg_parse_transform(v, (int)svg_strlen(v));
        st->ctm = svg_mat_mul(st->ctm, tm);
    }
    if (svg_attr(tag, tlen, "opacity", v, (int)sizeof v) >= 0) {
        const char *p = v;
        int ok = 0;
        int32_t o = svg_num(&p, &ok);
        if (ok) {
            if (v[svg_strlen(v) - 1] == '%') o = svg_mul(o, 65536 / 100);
            if (o < 0) o = 0;
            if (o > 65536) o = 65536;
            op = (int)((o * 255 + 32768) >> 16);
        }
    }
    if (svg_attr(tag, tlen, "fill-opacity", v, (int)sizeof v) >= 0) {
        const char *p = v;
        int ok = 0;
        int32_t o = svg_num(&p, &ok);
        if (ok) {
            if (v[svg_strlen(v) - 1] == '%') o = svg_mul(o, 65536 / 100);
            if (o < 0) o = 0;
            if (o > 65536) o = 65536;
            fop = (int)((o * 255 + 32768) >> 16);
        }
    }
    if (svg_attr(tag, tlen, "fill", v, (int)sizeof v) >= 0) {
        svg_paint(v, (int)svg_strlen(v), 1, &st->fill, 0, 0, 0);
    }
    if (svg_attr(tag, tlen, "fill-rule", v, (int)sizeof v) >= 0) {
        if (svg_streq(v, "evenodd")) st->evenodd = 1;
        else if (svg_streq(v, "nonzero")) st->evenodd = 0;
    }
    if (svg_attr(tag, tlen, "stroke", v, (int)sizeof v) >= 0) {
        svg_paint(v, (int)svg_strlen(v), 0, &st->fill, &st->stroke, &st->stroke_alpha, 0);
    }
    if (svg_attr(tag, tlen, "style", v, (int)sizeof v) >= 0) {
        int eo = st->evenodd;
        svg_apply_style(v, (int)svg_strlen(v), &st->fill, &eo, &op, &fop);
        st->evenodd = eo;
    }
    if (fop < 255) st->fill.alpha = st->fill.alpha * fop / 255;
    if (op < 255) st->alpha = st->alpha * op / 255;
}

static void svg_skip_element(const char *s, int len, int *pos, const char *name)
{
    int i = *pos;
    int nl = (int)svg_strlen(name);
    while (i + nl + 3 < len) {
        if (s[i] == '<' && s[i + 1] == '/') {
            int j = i + 2;
            while (j < len && svg_ws(s[j])) j++;
            if (j + nl <= len && svg_ci_eq(s + j, name, nl)) {
                while (j < len && s[j] != '>') j++;
                *pos = j < len ? j + 1 : len;
                return;
            }
        }
        i++;
    }
    *pos = len;
}

static int svg_decode(const uint8_t *data, int len, uint8_t *out, int outcap,
                      int maxw, int maxh, int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (!data || !out || len < 8)
        return JPEG_ERR_FORMAT;
    const char *s = (const char *)data;
    int limit = len;
    if (limit > 0 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        s += 3, limit -= 3;
    /* Find the root <svg> element. */
    int root = -1;
    for (int i = 0; i + 4 < limit; i++) {
        if (s[i] == '<' && svg_ci_eq(s + i + 1, "svg", 3) &&
            (svg_ws(s[i + 4]) || s[i + 4] == '>' || s[i + 4] == '/')) { root = i; break; }
    }
    if (root < 0)
        return JPEG_ERR_FORMAT;
    int rend = root + 1;
    int quote = 0;
    while (rend < limit) {
        char c = s[rend];
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '>') break;
        rend++;
    }
    if (rend >= limit) return JPEG_ERR_FORMAT;
    int hlen = rend - (root + 1);
    const char *htag = s + root + 1;

    /* viewBox and width/height. */
    int32_t vbx = 0, vby = 0, vbw = 0, vbh = 0;
    int have_vb = 0, have_w = 0, have_h = 0;
    int32_t wat = 0, hat = 0;
    char v[160];
    if (svg_attr(htag, hlen, "viewBox", v, (int)sizeof v) >= 0) {
        const char *p = v;
        int ok = 0;
        vbx = svg_num(&p, &ok);
        if (ok) vby = svg_num(&p, &ok);
        if (ok) vbw = svg_num(&p, &ok);
        if (ok) vbh = svg_num(&p, &ok);
        if (ok && vbw > 0 && vbh > 0) have_vb = 1;
    }
    svg_parse_number_attr(htag, hlen, "width", &wat, &have_w);
    svg_parse_number_attr(htag, hlen, "height", &hat, &have_h);
    if (have_w && wat <= 0) have_w = 0;
    if (have_h && hat <= 0) have_h = 0;
    if (!have_vb) {
        vbx = 0; vby = 0;
        vbw = have_w ? wat : 300 * 65536;
        vbh = have_h ? hat : 150 * 65536;
        if (!have_w && have_h) vbw = vbh;
        if (have_w && !have_h) vbh = vbw;
        if (vbw <= 0) vbw = 300 * 65536;
        if (vbh <= 0) vbh = 150 * 65536;
    }
    int sw = (int)((vbw + 32768) >> 16);
    int sh = (int)((vbh + 32768) >> 16);
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;
    if (sw > SVG_MAX_W || sh > SVG_MAX_H)
        return JPEG_ERR_BIG;
    if (maxw < 1) maxw = JPEG_MAX_W;
    if (maxh < 1) maxh = JPEG_MAX_H;
    if (maxw > SVG_OUT_MAX) maxw = SVG_OUT_MAX;
    if (maxh > JPEG_MAX_H) maxh = JPEG_MAX_H;
    int dw = sw, dh = sh;
    if (dw > maxw || dh > maxh) {
        if ((long long)dw * maxh >= (long long)dh * maxw) {
            dh = (int)((long long)dh * maxw / dw);
            if (dh < 1) dh = 1;
            dw = maxw;
        } else {
            dw = (int)((long long)dw * maxh / dh);
            if (dw < 1) dw = 1;
            dh = maxh;
        }
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if ((long long)outcap < (long long)dw * dh * 3)
        return JPEG_ERR_BIG;

    unsigned long total = (unsigned long)dw * (unsigned long)dh * 3UL;
    for (unsigned long i = 0; i < total; i++) out[i] = 255;
    svg_nedges = 0;
    svg_edge_over = 0;
    svg_ngrad = 0;

    /* Map viewBox to output pixels, preserveAspectRatio xMidYMid meet. */
    int32_t scx = (int32_t)(((int64_t)dw << 32) / vbw);
    int32_t scy = (int32_t)(((int64_t)dh << 32) / vbh);
    int32_t sc = scx < scy ? scx : scy;
    if (sc <= 0) sc = 1;
    int32_t vpw = svg_mul(vbw, sc), vph = svg_mul(vbh, sc);
    int32_t ox16 = ((int32_t)(dw << 16) - vpw) / 2;
    int32_t oy16 = ((int32_t)(dh << 16) - vph) / 2;
    struct svg_mat rootm;
    rootm.a = sc; rootm.b = 0; rootm.c = 0; rootm.d = sc;
    rootm.e = ox16 - svg_mul(sc, vbx);
    rootm.f = oy16 - svg_mul(sc, vby);

    struct svg_state stack[10];
    int sp = 0;
    struct svg_state cur;
    cur.ctm = rootm;
    cur.fill.rgb = 0;
    cur.fill.alpha = 255;
    cur.fill.none = 0;
    cur.stroke = 0;
    cur.stroke_alpha = 0;
    cur.evenodd = 0;
    cur.alpha = 255;
    stack[sp++] = cur;

    int pos = rend + 1;
    int defs = 0;
    int done_root = 0;
    while (pos < limit) {
        while (pos < limit && s[pos] != '<') pos++;
        if (pos >= limit) break;
        if (pos + 1 < limit && s[pos + 1] == '!') {
            if (pos + 3 < limit && s[pos + 2] == '-' && s[pos + 3] == '-') {
                pos += 4;
                while (pos + 2 < limit && !(s[pos] == '-' && s[pos + 1] == '-' && s[pos + 2] == '>')) pos++;
                pos += 3;
            } else if (pos + 8 < limit && svg_ci_eq(s + pos + 2, "[CDATA[", 7)) {
                pos += 9;
                while (pos + 2 < limit && !(s[pos] == ']' && s[pos + 1] == ']' && s[pos + 2] == '>')) pos++;
                pos += 3;
            } else {
                while (pos < limit && s[pos] != '>') pos++;
                pos++;
            }
            continue;
        }
        if (pos + 1 < limit && s[pos + 1] == '?') {
            while (pos + 1 < limit && !(s[pos] == '?' && s[pos + 1] == '>')) pos++;
            pos += 2;
            continue;
        }
        int close = (pos + 1 < limit && s[pos + 1] == '/');
        int ns = pos + (close ? 2 : 1);
        int ne = ns;
        while (ne < limit && ((s[ne] >= 'a' && s[ne] <= 'z') || (s[ne] >= 'A' && s[ne] <= 'Z') ||
               (s[ne] >= '0' && s[ne] <= '9') || s[ne] == ':' || s[ne] == '-')) ne++;
        int nl = ne - ns;
        int te = ne;
        quote = 0;
        while (te < limit) {
            char c = s[te];
            if (quote) { if (c == quote) quote = 0; }
            else if (c == '"' || c == '\'') quote = c;
            else if (c == '>') break;
            te++;
        }
        if (te >= limit) break;
        int self = te > ne && s[te - 1] == '/';
        int tlen = te - ns;
        const char *tag = s + ns;
        pos = te + 1;
        if (nl <= 0) continue;
        if (close) {
            if (nl == 3 && svg_ci_eq(tag, "svg", 3)) { done_root = 1; break; }
            if (nl == 4 && svg_ci_eq(tag, "defs", 4)) { if (defs > 0) defs--; continue; }
            if (sp > 1) sp--;
            cur = stack[sp - 1];
            continue;
        }
        /* skip non-rendered containers */
        if ((nl == 5 && svg_ci_eq(tag, "style", 5)) || (nl == 5 && svg_ci_eq(tag, "title", 5)) ||
            (nl == 4 && svg_ci_eq(tag, "desc", 4)) || (nl == 8 && svg_ci_eq(tag, "metadata", 8)) ||
            (nl == 6 && svg_ci_eq(tag, "script", 6))) {
            if (!self) {
                char nm[16];
                int k = nl < 15 ? nl : 15;
                for (int z = 0; z < k; z++) nm[z] = tag[z];
                nm[k] = '\0';
                svg_skip_element(s, limit, &pos, nm);
            }
            continue;
        }
        if (nl == 4 && svg_ci_eq(tag, "defs", 4)) { if (!self) defs++; continue; }
        if ((nl == 8 && svg_ci_eq(tag, "clipPath", 8)) || (nl == 4 && svg_ci_eq(tag, "mask", 4)) ||
            (nl == 6 && svg_ci_eq(tag, "symbol", 6)) || (nl == 7 && svg_ci_eq(tag, "pattern", 7)) ||
            (nl == 6 && svg_ci_eq(tag, "marker", 6)) || (nl == 6 && svg_ci_eq(tag, "filter", 6))) {
            if (!self) {
                char nm[16];
                int k = nl < 15 ? nl : 15;
                for (int z = 0; z < k; z++) nm[z] = tag[z];
                nm[k] = '\0';
                svg_skip_element(s, limit, &pos, nm);
            }
            continue;
        }
        /* gradients (also inside <defs>) */
        if ((nl == 14 && svg_ci_eq(tag, "linearGradient", 14)) ||
            (nl == 14 && svg_ci_eq(tag, "radialGradient", 14))) {
            char gid[24];
            if (svg_attr(tag, tlen, "id", gid, (int)sizeof gid) >= 0 && svg_ngrad < SVG_MAX_GRAD) {
                int gi = svg_ngrad++;
                int k = 0;
                for (; gid[k] && k < 23; k++) svg_grads[gi].id[k] = gid[k];
                svg_grads[gi].id[k] = '\0';
                svg_grads[gi].c0 = 0x808080;
                svg_grads[gi].c1 = 0x808080;
                svg_grads[gi].ok = 0;
                int nstops = 0;
                int q = pos;
                const char *close_name = nl == 14 && svg_ci_eq(tag, "radialGradient", 14) ?
                                         "radialGradient" : "linearGradient";
                int cl = (int)svg_strlen(close_name);
                while (q + 4 < limit) {
                    if (s[q] == '<' && s[q + 1] == '/') {
                        int r = q + 2;
                        while (r < limit && svg_ws(s[r])) r++;
                        if (r + cl <= limit && svg_ci_eq(s + r, close_name, cl)) {
                            while (r < limit && s[r] != '>') r++;
                            q = r < limit ? r + 1 : limit;
                            break;
                        }
                    }
                    if (s[q] == '<' && q + 4 < limit && svg_ci_eq(s + q + 1, "stop", 4)) {
                        int se = q + 5;
                        quote = 0;
                        while (se < limit) {
                            char c = s[se];
                            if (quote) { if (c == quote) quote = 0; }
                            else if (c == '"' || c == '\'') quote = c;
                            else if (c == '>') break;
                            se++;
                        }
                        char sv[80], so[40];
                        uint32_t c = 0;
                        int al = 255;
                        if (svg_attr(s + q + 5, se - (q + 5), "stop-color", sv, (int)sizeof sv) >= 0) {
                            c = svg_color_parse(sv, (int)svg_strlen(sv), 0, &al);
                        }
                        if (svg_attr(s + q + 5, se - (q + 5), "style", sv, (int)sizeof sv) >= 0) {
                            struct svg_col tmp = { 0, 255, 0 };
                            int eo = 0, op = 255, fo = 255;
                            svg_apply_style(sv, (int)svg_strlen(sv), &tmp, &eo, &op, &fo);
                            c = tmp.rgb;
                        }
                        (void)so;
                        if (nstops == 0) svg_grads[gi].c0 = c;
                        svg_grads[gi].c1 = c;
                        nstops++;
                        svg_grads[gi].ok = 1;
                        q = se + 1;
                        continue;
                    }
                    q++;
                }
                pos = q;
            }
            continue;
        }
        if (defs > 0) continue;
        int is_gsvg = (nl == 3 && svg_ci_eq(tag, "svg", 3)) || (nl == 1 && (tag[0] == 'g' || tag[0] == 'G')) ||
                      (nl == 6 && svg_ci_eq(tag, "switch", 6)) || (nl == 1 && (tag[0] == 'a' || tag[0] == 'A'));
        int is_shape = (nl == 4 && (svg_ci_eq(tag, "path", 4) || svg_ci_eq(tag, "rect", 4) || svg_ci_eq(tag, "line", 4))) ||
                       (nl == 6 && svg_ci_eq(tag, "circle", 6)) ||
                       (nl == 7 && (svg_ci_eq(tag, "ellipse", 7) || svg_ci_eq(tag, "polygon", 7))) ||
                       (nl == 8 && svg_ci_eq(tag, "polyline", 8));
        if (!is_gsvg && !is_shape) {
            if (!self) {
                char nm[16];
                int k = nl < 15 ? nl : 15;
                for (int z = 0; z < k; z++) nm[z] = tag[z];
                nm[k] = '\0';
                svg_skip_element(s, limit, &pos, nm);
            }
            continue;
        }
        struct svg_state child;
        svg_elem_state(tag, tlen, &cur, &child);
        if (child.alpha < 0) child.alpha = 0;
        if (child.alpha > 255) child.alpha = 255;

        if (is_gsvg) {
            if (!self && sp < 10) { stack[sp++] = child; cur = child; }
            continue;
        }
        int art_alpha = child.fill.alpha * child.alpha / 255;
        if (nl == 4 && svg_ci_eq(tag, "path", 4)) {
            const char *dp = NULL;
            int dlen = 0;
            if (svg_attr_slice(tag, tlen, "d", &dp, &dlen) >= 0) {
                struct svg_path p;
                svg_nedges = 0; svg_edge_over = 0;
                svg_path_data(&p, &child.ctm, dp, dlen);
                svg_fill(&child.fill, art_alpha, child.evenodd, out, dw, dh);
            }
        } else if (nl == 4 && svg_ci_eq(tag, "rect", 4)) {
            int32_t x = 0, y = 0, w = 0, h = 0, rx = 0, ry = 0;
            int hw = 0, hh = 0;
            svg_parse_number_attr(tag, tlen, "x", &x, 0);
            svg_parse_number_attr(tag, tlen, "y", &y, 0);
            svg_parse_number_attr(tag, tlen, "width", &w, &hw);
            svg_parse_number_attr(tag, tlen, "height", &h, &hh);
            if (svg_attr(tag, tlen, "rx", v, (int)sizeof v) >= 0) { const char *p = v; int ok = 0; rx = svg_num(&p, &ok); }
            if (svg_attr(tag, tlen, "ry", v, (int)sizeof v) >= 0) { const char *p = v; int ok = 0; ry = svg_num(&p, &ok); }
            if (rx <= 0 && ry > 0) rx = ry;
            if (ry <= 0 && rx > 0) ry = rx;
            if (hw && hh && w > 0 && h > 0) {
                svg_nedges = 0; svg_edge_over = 0;
                if (rx > 0 && ry > 0) {
                    if (rx > w / 2) rx = w / 2;
                    if (ry > h / 2) ry = h / 2;
                    struct svg_path p;
                    p.m = child.ctm;
                    p.cx = x + rx; p.cy = y;
                    p.sx = p.cx; p.sy = p.cy;
                    p.lcx = p.lcy = 0; p.last_cmd = 0;
                    svg_line_user(&p.m, p.cx, p.cy, x + w - rx, y);
                    svg_arc(&p, rx, ry, 0, 0, 1, x + w, y + ry);
                    svg_line_user(&p.m, p.cx, p.cy, x + w, y + h - ry);
                    svg_arc(&p, rx, ry, 0, 0, 1, x + w - rx, y + h);
                    svg_line_user(&p.m, p.cx, p.cy, x + rx, y + h);
                    svg_arc(&p, rx, ry, 0, 0, 1, x, y + h - ry);
                    svg_line_user(&p.m, p.cx, p.cy, x, y + ry);
                    svg_arc(&p, rx, ry, 0, 0, 1, x + rx, y);
                } else {
                    svg_line_user(&child.ctm, x, y, x + w, y);
                    svg_line_user(&child.ctm, x + w, y, x + w, y + h);
                    svg_line_user(&child.ctm, x + w, y + h, x, y + h);
                    svg_line_user(&child.ctm, x, y + h, x, y);
                }
                svg_fill(&child.fill, art_alpha, child.evenodd, out, dw, dh);
            }
        } else if ((nl == 6 && svg_ci_eq(tag, "circle", 6)) || (nl == 7 && svg_ci_eq(tag, "ellipse", 7))) {
            int32_t cx = 0, cy = 0, rx = 0, ry = 0;
            int okc = 0, okr = 0;
            svg_parse_number_attr(tag, tlen, "cx", &cx, 0);
            svg_parse_number_attr(tag, tlen, "cy", &cy, 0);
            if (nl == 6) {
                svg_parse_number_attr(tag, tlen, "r", &rx, &okr);
                ry = rx;
            } else {
                svg_parse_number_attr(tag, tlen, "rx", &rx, &okc);
                svg_parse_number_attr(tag, tlen, "ry", &ry, &okr);
            }
            if (okr && rx > 0 && ry > 0) {
                svg_nedges = 0; svg_edge_over = 0;
                const int32_t K = 36196; /* 0.55228 in 16.16 */
                int32_t hx = svg_mul(rx, K), hy = svg_mul(ry, K);
                struct svg_path p;
                p.m = child.ctm;
                p.cx = cx + rx; p.cy = cy; p.sx = p.cx; p.sy = p.cy;
                p.lcx = p.lcy = 0; p.last_cmd = 0;
                svg_curve(&p, cx + rx, cy + hy, cx + hx, cy + ry, cx, cy + ry);
                svg_curve(&p, cx - hx, cy + ry, cx - rx, cy + hy, cx - rx, cy);
                svg_curve(&p, cx - rx, cy - hy, cx - hx, cy - ry, cx, cy - ry);
                svg_curve(&p, cx + hx, cy - ry, cx + rx, cy - hy, cx + rx, cy);
                svg_fill(&child.fill, art_alpha, child.evenodd, out, dw, dh);
            }
        } else if ((nl == 4 && svg_ci_eq(tag, "line", 4)) ||
                   (nl == 8 && svg_ci_eq(tag, "polyline", 8)) ||
                   (nl == 7 && svg_ci_eq(tag, "polygon", 7))) {
            int32_t pts[64];
            int np = 0;
            if (nl == 4) {
                int h1 = 0, h2 = 0;
                svg_parse_number_attr(tag, tlen, "x1", &pts[0], &h1);
                svg_parse_number_attr(tag, tlen, "y1", &pts[1], &h1);
                svg_parse_number_attr(tag, tlen, "x2", &pts[2], &h2);
                svg_parse_number_attr(tag, tlen, "y2", &pts[3], &h2);
                if (h1 && h2) np = 2;
            } else {
                const char *pts_s = NULL;
                int pts_l = 0;
                if (svg_attr_slice(tag, tlen, "points", &pts_s, &pts_l) < 0) pts_l = 0;
                char pbuf[512];
                int cp = pts_l < (int)sizeof pbuf - 1 ? pts_l : (int)sizeof pbuf - 1;
                for (int z = 0; z < cp; z++) pbuf[z] = pts_s[z];
                pbuf[cp] = '\0';
                const char *p = pbuf;
                int ok = 0;
                while (np < 64) {
                    int32_t x = svg_num(&p, &ok);
                    if (!ok) break;
                    int32_t y = svg_num(&p, &ok);
                    if (!ok) break;
                    pts[np * 2] = x; pts[np * 2 + 1] = y;
                    np++;
                }
            }
            if (np >= 2) {
                svg_nedges = 0; svg_edge_over = 0;
                for (int k = 0; k + 1 < np; k++)
                    svg_line_user(&child.ctm, pts[k * 2], pts[k * 2 + 1], pts[k * 2 + 2], pts[k * 2 + 3]);
                if (nl == 7) svg_line_user(&child.ctm, pts[(np - 1) * 2], pts[(np - 1) * 2 + 1], pts[0], pts[1]);
                if (nl == 4) {
                    /* a stroked line: fill a thin rectangle around it in output space */
                    int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    svg_point_to_out(&child.ctm, pts[0], pts[1], &x0, &y0);
                    svg_point_to_out(&child.ctm, pts[2], pts[3], &x1, &y1);
                    int32_t sw2 = 8; /* 0.5 px half thickness in 1/16 px */
                    svg_nedges = 0; svg_edge_over = 0;
                    int32_t dx = x1 - x0, dy = y1 - y0;
                    if (dx != 0 || dy != 0) {
                        int32_t l = svg_abs(dx) + svg_abs(dy);
                        int32_t nx = -(int32_t)(((int64_t)dy * sw2) / (l ? l : 1));
                        int32_t ny = (int32_t)(((int64_t)dx * sw2) / (l ? l : 1));
                        if (nx == 0 && ny == 0) ny = sw2;
                        svg_edge_add(x0 - nx, y0 - ny, x1 - nx, y1 - ny);
                        svg_edge_add(x1 - nx, y1 - ny, x1 + nx, y1 + ny);
                        svg_edge_add(x1 + nx, y1 + ny, x0 + nx, y0 + ny);
                        svg_edge_add(x0 + nx, y0 + ny, x0 - nx, y0 - ny);
                    }
                    if (svg_nedges > 0) {
                        uint32_t sc2 = child.stroke;
                        int sa = child.stroke_alpha ? child.stroke_alpha : 255;
                        struct svg_col sc3;
                        sc3.rgb = sc2; sc3.alpha = 255; sc3.none = 0;
                        /* stroke colour set, fall back to fill when absent */
                        if (svg_attr(tag, tlen, "stroke", v, (int)sizeof v) < 0 && child.stroke_alpha == 0) {
                            sc3 = child.fill;
                            sa = child.fill.alpha;
                        }
                        svg_fill(&sc3, sa * child.alpha / 255, 0, out, dw, dh);
                    }
                } else {
                    svg_fill(&child.fill, art_alpha, child.evenodd, out, dw, dh);
                }
            }
        }
        if (!is_gsvg && !self) {
            char nm[16];
            int k = nl < 15 ? nl : 15;
            for (int z = 0; z < k; z++) nm[z] = tag[z];
            nm[k] = '\0';
            svg_skip_element(s, limit, &pos, nm);
        }
        if (done_root) break;
    }
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    return JPEG_OK;
}

#endif
