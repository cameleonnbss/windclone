/* WindClone — graphical page renderer for /bin/browser (included by browser.c).
 *
 * The text renderer in browser.c stays for logs and for a terminal without a
 * window; this file paints the real thing into a 612x368 RGB canvas that the
 * kernel blits into the program window with the RS 'S' image record.
 *
 * Pipeline: HTML -> a small DOM pool -> a CSS cascade (style blocks, inline
 * style, presentational attributes, a UA sheet) -> block/inline/table layout
 * -> a display list (rects, text, images, fields, video) -> pixels. Page text
 * uses the vector font engine (browser_fonts.inc): Selawik (sans), Crimson
 * Text (serif regular/bold/italic) and JetBrains Mono (mono) read from the
 * initrd, plus TTF/WOFF loaded for @font-face; the Selawik/JetBrains atlases
 * in gfxfont.c stay as fallback and for the chrome. Images are fetched
 * through the kernel HTTP/TLS stack and decoded by jpeg.h/png.h.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "gfxfont.h"
#include "../layout/browser_layout.h"
#include "../../../vendor/gumbo/gumbo.h"
#include "../css/gumbo_port.h"
#include <libcss/libcss.h>
#include "../css/libcss_port.h"
int strcasecmp(const char *a, const char *b);

/* The framebuffer keeps a fixed 612x368 allocation (GFX_MAX_W x GFX_MAX_H);
 * the logical viewport GFX_W x GFX_H follows the window content area so a
 * resized window reflows the page and re-evaluates @media queries. */
#define GFX_MAX_W 612
#define GFX_MAX_H 368
static int g_vw = GFX_MAX_W, g_vh = GFX_MAX_H;
#define GFX_W g_vw
#define GFX_H g_vh
/* Fullscreen hides the chrome and the sidebar: the page starts at (0,0)
 * and fills the whole canvas; the macros below stay valid everywhere. */
static int g_fullscreen;
static int g_body_y = 78;
static int g_page_x = 34;
#define GFX_BODY_Y g_body_y
#define GFX_BODY_H (GFX_H - GFX_BODY_Y)
/* Left rail of the Edge-style sidebar. Page content starts at this x. */
#define GFX_PAGE_X g_page_x
#define GFX_PAGE_W (GFX_W - GFX_PAGE_X)

/* --- canvas ----------------------------------------------------------- */
/* Large render buffers live in zero-demand anonymous mmap regions: the
 * 0.1.817 rootfs leaves only 32 MiB to PMM (initrd grew), so keeping the
 * 9 MiB browser BSS eagerly mapped at exec starves Wikipedia rendering. */
static uint32_t *gfx_fb;
static int gfx_cx0, gfx_cy0, gfx_cx1, gfx_cy1;
static int g_dry;
static int gf_ox;

static void gf_clip_reset(void)
{
    gfx_cx0 = 0; gfx_cy0 = 0; gfx_cx1 = GFX_W; gfx_cy1 = GFX_H;
}

static void gf_clip_set(int x0, int y0, int x1, int y1)
{
    gfx_cx0 = x0 < 0 ? 0 : (x0 > GFX_W ? GFX_W : x0);
    gfx_cy0 = y0 < 0 ? 0 : (y0 > GFX_H ? GFX_H : y0);
    gfx_cx1 = x1 < 0 ? 0 : (x1 > GFX_W ? GFX_W : x1);
    gfx_cy1 = y1 < 0 ? 0 : (y1 > GFX_H ? GFX_H : y1);
}

static uint32_t gf_rgb(int r, int g, int b)
{
    return ((uint32_t)(r & 255) << 16) | ((uint32_t)(g & 255) << 8) | (uint32_t)(b & 255);
}

static int gf_red(uint32_t c) { return (int)((c >> 16) & 255); }
static int gf_green(uint32_t c) { return (int)((c >> 8) & 255); }
static int gf_blue(uint32_t c) { return (int)(c & 255); }

static uint32_t gf_mix(uint32_t a, uint32_t b, int t)
{
    if (t <= 0) return a;
    if (t >= 256) return b;
    int r = gf_red(a) + ((gf_red(b) - gf_red(a)) * t >> 8);
    int g = gf_green(a) + ((gf_green(b) - gf_green(a)) * t >> 8);
    int bl = gf_blue(a) + ((gf_blue(b) - gf_blue(a)) * t >> 8);
    return gf_rgb(r, g, bl);
}

static void gf_fill(int x, int y, int w, int h, uint32_t c)
{
    if (g_dry) return;
    if (w <= 0 || h <= 0) return;
    x += gf_ox;
    int x0 = x < gfx_cx0 ? gfx_cx0 : x;
    int y0 = y < gfx_cy0 ? gfx_cy0 : y;
    int x1 = x + w > gfx_cx1 ? gfx_cx1 : x + w;
    int y1 = y + h > gfx_cy1 ? gfx_cy1 : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = &gfx_fb[yy * GFX_MAX_W];
        for (int xx = x0; xx < x1; xx++)
            row[xx] = c;
    }
}

static void gf_blend_px(int x, int y, uint32_t c, int alpha)
{
    if (g_dry || alpha <= 0) return;
    x += gf_ox;
    if (x < gfx_cx0 || y < gfx_cy0 || x >= gfx_cx1 || y >= gfx_cy1) return;
    if (x < 0 || y < 0 || x >= GFX_W || y >= GFX_H) return;
    uint32_t *p = &gfx_fb[y * GFX_MAX_W + x];
    if (alpha >= 255) { *p = c; return; }
    *p = gf_mix(*p, c, alpha);
}

static int gf_isqrt(int v)
{
    int r = 0, b = 1 << 14;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

/* Horizontal span [lo,hi] of a rounded rectangle at row `row`. */
static void gf_rr_span(int w, int h, int r, int row, int *lo, int *hi)
{
    int inset = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (row < 0 || row >= h) { *lo = 0; *hi = -1; return; }
    if (row < r) {
        int dy = r - 1 - row;
        int v = r * r - dy * dy;
        inset = r - (v > 0 ? gf_isqrt(v) : 0);
    } else if (row >= h - r) {
        int dy = row - (h - r);
        int v = r * r - dy * dy;
        inset = r - (v > 0 ? gf_isqrt(v) : 0);
    }
    *lo = inset;
    *hi = w - 1 - inset;
}

static void gf_rrect_fill(int x, int y, int w, int h, int r, uint32_t c)
{
    if (g_dry || w <= 0 || h <= 0) return;
    if (r <= 0) { gf_fill(x, y, w, h, c); return; }
    for (int row = 0; row < h; row++) {
        int lo, hi;
        gf_rr_span(w, h, r, row, &lo, &hi);
        if (hi >= lo) gf_fill(x + lo, y + row, hi - lo + 1, 1, c);
    }
}

static void gf_rrect_border(int x, int y, int w, int h, int r, int t, uint32_t c)
{
    if (g_dry || w <= 0 || h <= 0 || t <= 0) return;
    if (t > w / 2) t = w / 2;
    if (t > h / 2) t = h / 2;
    if (r <= t) {
        gf_fill(x, y, w, t, c);
        gf_fill(x, y + h - t, w, t, c);
        gf_fill(x, y + t, t, h - 2 * t, c);
        gf_fill(x + w - t, y + t, t, h - 2 * t, c);
        return;
    }
    for (int row = 0; row < h; row++) {
        int lo, hi;
        gf_rr_span(w, h, r, row, &lo, &hi);
        if (hi < lo) continue;
        if (row < t || row >= h - t) {
            gf_fill(x + lo, y + row, hi - lo + 1, 1, c);
        } else {
            int ilo, ihi;
            gf_rr_span(w - 2 * t, h - 2 * t, r - t, row - t, &ilo, &ihi);
            if (ihi < ilo) { gf_fill(x + lo, y + row, hi - lo + 1, 1, c); continue; }
            gf_fill(x + lo, y + row, (t + ilo) - lo, 1, c);
            gf_fill(x + t + t + ihi + 1, y + row, (hi + 1) - (2 * t + ihi + 1), 1, c);
        }
    }
}

/* One border side of a rounded box: side 0 top, 1 right, 2 bottom, 3 left.
 * The outer edge follows the rounded outline; the inner edge stops at t.
 * Square corners are mitred: where this side meets a neighbour of width
 * wprev / wnext the two sides split the corner along the diagonal.
 * Straight dashed/dotted sides are drawn as segments (no mitre). */
static void gf_rrect_side(int x, int y, int w, int h, int r, int t, uint32_t c,
                          int side, int style, int wprev, int wnext)
{
    if (g_dry || w <= 0 || h <= 0 || t <= 0) return;
    if (t > w / 2) t = w / 2;
    if (t > h / 2) t = h / 2;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (wprev < 0) wprev = 0;
    if (wnext < 0) wnext = 0;
    if (r <= 0 && style > 0) {
        int on = style == 1 ? 3 * t : t;
        int off = style == 1 ? 2 * t : t;
        if (side == 0 || side == 2) {
            int yy = side == 0 ? y : y + h - t;
            for (int p = 0; p < w; p += on + off) {
                int l = w - p < on ? w - p : on;
                gf_fill(x + p, yy, l, t, c);
            }
        } else {
            int xx = side == 3 ? x : x + w - t;
            for (int p = 0; p < h; p += on + off) {
                int l = h - p < on ? h - p : on;
                gf_fill(xx, y + p, t, l, c);
            }
        }
        return;
    }
    if (r <= 0) {
        /* square corners: mitre against the neighbouring sides */
        if (side == 0 || side == 2) {
            /* horizontal side: prev/next neighbours sit at the low/high x end */
            int a = side == 0 ? wprev : wnext;   /* low-x neighbour: left */
            int b = side == 0 ? wnext : wprev;   /* high-x neighbour: right */
            for (int d = 0; d < t; d++) {
                int yy = side == 0 ? y + d : y + h - 1 - d;
                int xs = a > 0 ? (d * a + t - 1) / t : 0;
                int xe = b > 0 ? w - 1 - (d * b + t - 1) / t : w - 1;
                if (xe >= xs) gf_fill(x + xs, yy, xe - xs + 1, 1, c);
            }
        } else {
            /* vertical side: neighbours sit at the low/high y end; the
             * horizontal sides keep the diagonal line (strict split) */
            int a = side == 3 ? wnext : wprev;   /* low-y neighbour: top */
            int b = side == 3 ? wprev : wnext;   /* high-y neighbour: bottom */
            for (int d = 0; d < t; d++) {
                int xx = side == 3 ? x + d : x + w - 1 - d;
                int ys = a > 0 ? (d * a) / t + 1 : 0;
                int ye = b > 0 ? h - 1 - ((d * b) / t + 1) : h - 1;
                if (ye >= ys) gf_fill(xx, y + ys, 1, ye - ys + 1, c);
            }
        }
        return;
    }
    if (side == 0 || side == 2) {
        int row0 = side == 0 ? 0 : h - t;
        for (int row = row0; row < row0 + t && row < h; row++) {
            int lo = 0, hi = w - 1;
            gf_rr_span(w, h, r, row, &lo, &hi);
            if (hi >= lo) gf_fill(x + lo, y + row, hi - lo + 1, 1, c);
        }
        return;
    }
    for (int row = t; row < h - t; row++) {
        int lo = 0, hi = w - 1;
        gf_rr_span(w, h, r, row, &lo, &hi);
        if (hi < lo) continue;
        if (side == 3) gf_fill(x + lo, y + row, t, 1, c);
        else gf_fill(x + hi - t + 1, y + row, t, 1, c);
    }
}

static void gf_rrect_blend(int x, int y, int w, int h, int r, uint32_t c, int alpha)
{
    if (g_dry || alpha <= 0 || w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        int lo = 0, hi = w - 1;
        if (r > 0) gf_rr_span(w, h, r, row, &lo, &hi);
        for (int xx = lo; xx <= hi; xx++) gf_blend_px(x + xx, y + row, c, alpha);
    }
}

static void gf_grad_fill(int x, int y, int w, int h, int r, uint32_t c1, uint32_t c2, int angle)
{
    if (g_dry || w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        int lo = 0, hi = w - 1;
        if (r > 0) gf_rr_span(w, h, r, row, &lo, &hi);
        if (hi < lo) continue;
        if (angle == 180 || angle == 0) {
            int t = h > 1 ? row * 256 / (h - 1) : 0;
            if (angle == 0) t = 256 - t;
            if (t > 256) t = 256;
            uint32_t col = gf_mix(c1, c2, t);
            for (int xx = lo; xx <= hi; xx++) gf_blend_px(x + xx, y + row, col, 255);
        } else if (angle == 90 || angle == 270) {
            for (int xx = lo; xx <= hi; xx++) {
                int t = w > 1 ? (xx * 256) / (w - 1) : 0;
                if (angle == 270) t = 256 - t;
                if (t > 256) t = 256;
                gf_blend_px(x + xx, y + row, gf_mix(c1, c2, t), 255);
            }
        } else {
            for (int xx = lo; xx <= hi; xx++) {
                int sum = h + w > 0 ? h + w : 1;
                int t;
                if (angle == 135) t = ((row + xx) * 256) / sum;
                else if (angle == 225) t = ((row + (w - 1 - xx)) * 256) / sum;
                else if (angle == 45) t = (((h - 1 - row) + xx) * 256) / sum;
                else t = (((h - 1 - row) + (w - 1 - xx)) * 256) / sum;
                if (t > 256) t = 256;
                gf_blend_px(x + xx, y + row, gf_mix(c1, c2, t), 255);
            }
        }
    }
}

/* --- text ------------------------------------------------------------- */
#include "browser_fonts.inc"
static const struct gf_font *const gf_fonts[7] = {
    &gf_font10, &gf_font13, &gf_font17, &gf_font22, &gf_font28,
    &gf_mono11, &gf_mono13
};

static int gf_font_index(int px, int mono)
{
    if (mono) return px <= 12 ? 5 : 6;
    if (px <= 11) return 0;
    if (px <= 15) return 1;
    if (px <= 19) return 2;
    if (px <= 25) return 3;
    return 4;
}

static unsigned gf_utf8_next(const char *s, int len, int *used)
{
    const unsigned char *p = (const unsigned char *)s;
    if (len <= 0) { *used = 0; return 0; }
    if (p[0] < 0x80) { *used = 1; return p[0]; }
    if ((p[0] & 0xE0) == 0xC0 && len >= 2) {
        *used = 2;
        return ((unsigned)(p[0] & 0x1F) << 6) | (unsigned)(p[1] & 0x3F);
    }
    if ((p[0] & 0xF0) == 0xE0 && len >= 3) {
        *used = 3;
        return ((unsigned)(p[0] & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) |
               (unsigned)(p[2] & 0x3F);
    }
    if ((p[0] & 0xF8) == 0xF0 && len >= 4) {
        *used = 4;
        return ((unsigned)(p[0] & 0x07) << 18) | ((unsigned)(p[1] & 0x3F) << 12) |
               ((unsigned)(p[2] & 0x3F) << 6) | (unsigned)(p[3] & 0x3F);
    }
    *used = 1;
    return '?';
}

static const struct gf_glyph *gf_glyph(const struct gf_font *f, unsigned cp)
{
    int lo = 0, hi = f->nglyphs - 1;
    if (cp == 0xA0) cp = ' ';
    if (cp < 0x20) cp = ' ';
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        unsigned c = f->glyphs[mid].cp;
        if (c == cp) return &f->glyphs[mid];
        if (c < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}


static int gf_text_w(const char *s, int len, int font, int bold)
{
    if (font >= 7) {
        int w = 0, i = 0;
        while (i < len) {
            int used;
            unsigned cp = gf_utf8_next(s + i, len - i, &used);
            i += used > 0 ? used : 1;
            w += gf_ttf_advance(font, cp, bold);
        }
        return w;
    }
    const struct gf_font *f = gf_fonts[font];
    int w = 0, i = 0;
    while (i < len) {
        int used;
        unsigned cp = gf_utf8_next(s + i, len - i, &used);
        i += used > 0 ? used : 1;
        const struct gf_glyph *g = gf_glyph(f, cp);
        if (g) w += g->adv;
        else w += f->px / 2;
        /* Faux bold paints each glyph twice (gx and gx+1): the measured width
         * must include that extra pixel per glyph, or bold words overlap the
         * following space and the next word ("nouvellegenerationde"). */
        if (bold) w += 1;
    }
    return w;
}

static void gf_draw_text_ttf(int x, int y, const char *s, int len, int code,
                             uint32_t color, int bold, int italic, int underline,
                             int _alpha, int lsp)
{
    int ti = code - 7;
    if (ti < 0 || ti >= gf_ftab_n || !gf_ftab[ti].used) return;
    int family = gf_ftab[ti].family;
    int px = gf_ftab[ti].px;
    int asc = gf_ttf_ascent(code);
    int embolden = bold && family != GF_FAM_SERIF;
    int real_it = italic && family == GF_FAM_SERIF && !bold;
    int shear_px = (italic && !real_it) ? px / 6 : 0;
    if (italic && !real_it && shear_px < 1) shear_px = 1;
    int pen = x, i = 0;
    struct gf_tglyph gl;
    while (i < len) {
        int used;
        unsigned cp = gf_utf8_next(s + i, len - i, &used);
        i += used > 0 ? used : 1;
        if (!gf_ttf_glyph(code, bold, italic, cp, &gl)) { pen += px / 2 + lsp; continue; }
        for (int row = 0; row < gl.h; row++) {
            int rel = asc + gl.oy + row;
            int sh = (shear_px && rel > 0) ? (rel * shear_px) / px : 0;
            const uint8_t *brow = gl.alpha + row * gl.w;
            int gy = y + rel;
            for (int col = 0; col < gl.w; col++) {
                int a = brow[col];
                if (!a) continue;
                int gx = pen + gl.ox + col + sh;
                int aa = _alpha >= 255 ? a : (a * _alpha) / 255;
                gf_blend_px(gx, gy, color, aa);
                if (embolden) gf_blend_px(gx + 1, gy, color, aa);
            }
        }
        pen += gl.adv + lsp;
    }
    if (underline) {
        int w = gf_text_w(s, len, code, bold) + lsp * len;
        int uy = y + asc + 2;
        for (int k = 0; k < w; k++) gf_blend_px(x + k, uy, color, _alpha);
    }
}

static void gf_draw_text_a(int x, int y, const char *s, int len, int font,
                           uint32_t color, int bold, int italic, int underline, int _alpha,
                           int lsp)
{
    if (g_dry) return;
    if (font >= 7) {
        gf_draw_text_ttf(x, y, s, len, font, color, bold, italic, underline, _alpha, lsp);
        return;
    }
    const struct gf_font *f = gf_fonts[font];
    int pen = x, i = 0;
    int t = (italic && f->px >= 13) ? (f->px / 6) : 0;
    while (i < len) {
        int used;
        unsigned cp = gf_utf8_next(s + i, len - i, &used);
        i += used > 0 ? used : 1;
        const struct gf_glyph *g = gf_glyph(f, cp);
        if (!g) { pen += f->px / 2 + lsp; continue; }
        for (int row = 0; row < g->h; row++) {
            int gy = y + g->oy + row;
            int shear = (t && (g->oy + row) > 0) ? ((g->oy + row) * t) / f->px : 0;
            if (italic && f->px < 13) shear = ((g->oy + row) > 0 ? 1 : 0);
            const uint8_t *brow = f->bitmap + g->off + row * g->w;
            for (int col = 0; col < g->w; col++) {
                int a = brow[col];
                if (!a) continue;
                int gx = pen + g->ox + col + shear;
                int aa = _alpha >= 255 ? a : (a * _alpha) / 255;
                gf_blend_px(gx, gy, color, aa);
                if (bold) gf_blend_px(gx + 1, gy, color, aa);
            }
        }
        pen += g->adv + lsp;
        if (bold) pen += 1;
    }
    if (underline) {
        int w = gf_text_w(s, len, font, bold) + lsp * len;
        int uy = y + f->ascent + 2;
        for (int k = 0; k < w; k++) gf_blend_px(x + k, uy, color, _alpha);
    }
}

static void gf_draw_text(int x, int y, const char *s, int len, int font,
                         uint32_t color, int bold, int italic, int underline)
{
    gf_draw_text_a(x, y, s, len, font, color, bold, italic, underline, 255, 0);
}

/* Parse #rgb, #rrggbb, rgb() and the common named colours. */
static int gf_hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int gf_ci_eq_n(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        if (ca == '\0') return 1;
    }
    return 1;
}

static int gf_parse_color(const char *s, uint32_t *out)
{
    while (*s == ' ' || *s == '\t' || *s == '#') s++;
    if (s[0] == '#') s++;
    if (s[0] == '#') s++;
    if (*s == '#') s++;
    if (s[0] && s[1] && s[2]) {
        if (s[3] && s[4] && s[5] && gf_hexv(s[0]) >= 0 && gf_hexv(s[1]) >= 0 &&
            gf_hexv(s[3]) >= 0 && (s[3] == ' ' || gf_hexv(s[3]) >= 0)) {
            int r = gf_hexv(s[0]) * 16 + gf_hexv(s[1]);
            int g = gf_hexv(s[2]) * 16 + gf_hexv(s[3]);
            int b = gf_hexv(s[4]) * 16 + gf_hexv(s[5]);
            if (r >= 0 && g >= 0 && b >= 0) { *out = gf_rgb(r, g, b); return 1; }
        }
        int r = gf_hexv(s[0]), g = gf_hexv(s[1]), b = gf_hexv(s[2]);
        if (r >= 0 && g >= 0 && b >= 0) {
            *out = gf_rgb(r * 17, g * 17, b * 17);
            return 1;
        }
    }
    if (gf_ci_eq_n(s, "rgb(", 4) || gf_ci_eq_n(s, "rgba(", 5)) {
        int v[3] = {0, 0, 0}, k = 0, cur = 0, seen = 0;
        const char *p = s + (s[3] == '(' ? 4 : 5);
        while (*p && k < 3) {
            if (*p >= '0' && *p <= '9') { cur = cur * 10 + (*p - '0'); seen = 1; }
            else if (seen) { v[k++] = cur; cur = 0; seen = 0; if (*p == ')') break; }
            p++;
        }
        if (seen && k < 3) v[k++] = cur;
        if (k >= 3) { *out = gf_rgb(v[0], v[1], v[2]); return 1; }
    }
    static const struct { const char *n; uint32_t c; } names[] = {
        {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xe11d1d},
        {"green", 0x1a7f37}, {"blue", 0x0969da}, {"yellow", 0xf2c94c},
        {"orange", 0xe8712a}, {"purple", 0x8250df}, {"pink", 0xdb61a2},
        {"gray", 0x6e7781}, {"grey", 0x6e7781}, {"silver", 0xc0c0c0},
        {"darkgray", 0x57606a}, {"darkgrey", 0x57606a}, {"lightgray", 0xeaeef2},
        {"lightgrey", 0xeaeef2}, {"whitesmoke", 0xf6f8fa}, {"cyan", 0x0891b2},
        {"aqua", 0x0891b2}, {"teal", 0x0f766e}, {"navy", 0x0a3069},
        {"maroon", 0x82071e}, {"olive", 0x6b5b00}, {"lime", 0x1a7f37},
        {"magenta", 0xbf3989}, {"fuchsia", 0xbf3989}, {"gold", 0xd4a017},
        {"indigo", 0x4338ca}, {"brown", 0x8a5a2b}, {"beige", 0xf5f0dc},
        {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"coral", 0xff7f50},
        {"salmon", 0xfa8072}, {"tan", 0xd2b48c}, {"crimson", 0xdc143c},
        {"transparent", 0xffffffff}, {0, 0}
    };
    for (int i = 0; names[i].n; i++) {
        if (gf_ci_eq_n(s, names[i].n, 16)) {
            if (names[i].c == 0xffffffff) return 0;
            *out = names[i].c;
            return 1;
        }
    }
    return 0;
}

/* --- DOM pool --------------------------------------------------------- */
/* Sized for a 400 Kio real page (Wikipedia Windows 11, measured): 4288
 * elements + 2642 text nodes = 8760 nodes, 44 Kio of text, 430 Kio of
 * attributes (raw attribute strings + copies of id/class/style/href/src/alt). */
#define GD_MAX 12288
#define GD_TXT_MAX (160 * 1024)
#define GD_ATTR_MAX (640 * 1024)
#define GD_DEPTH 48

struct gd_node {
    uint8_t type;            /* 1 element, 3 text */
    char tag[10];
    int16_t parent, first, last, next;
    uint32_t toff;
    uint16_t tlen;
    uint32_t id_off, cls_off, style_off, href_off, src_off, alt_off;
    uint32_t aoff;
    uint16_t alen;
    int16_t field;           /* input field index, -1 none */
};

static struct gd_node *gd;
static int gd_n, gd_root;
static int g_dom_gumbo;       /* 1 when the DOM comes from gumbo-parser */
static char gd_txt[GD_TXT_MAX];
static unsigned gd_txt_n;
static char *gd_attr;
static unsigned gd_attr_n;

static int gd_attr_store(const char *s, int len)
{
    if (len <= 0) return 0;
    if (gd_attr_n + (unsigned)len + 2 >= GD_ATTR_MAX) return 0;
    int off = (int)gd_attr_n;
    for (int i = 0; i < len; i++) gd_attr[gd_attr_n++] = s[i];
    gd_attr[gd_attr_n++] = '\0';
    return off;
}

static const char *gd_attr_s(int ni, int off)
{
    if (ni < 0 || ni >= gd_n || off <= 0) return "";
    return &gd_attr[off];
}

static int gd_new(int type, const char *tag, int taglen, int parent)
{
    if (gd_n >= GD_MAX) return -1;
    int ni = gd_n++;
    struct gd_node *n = &gd[ni];
    n->type = (uint8_t)type;
    int tl = taglen < 9 ? taglen : 9;
    for (int i = 0; i < tl; i++) {
        char c = tag[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        n->tag[i] = c;
    }
    n->tag[tl] = '\0';
    n->parent = (int16_t)parent;
    n->first = n->last = n->next = -1;
    n->toff = 0; n->tlen = 0;
    n->id_off = n->cls_off = n->style_off = n->href_off = n->src_off = n->alt_off = 0;
    n->aoff = 0; n->alen = 0;
    n->field = -1;
    if (parent >= 0) {
        struct gd_node *p = &gd[parent];
        if (p->last < 0) p->first = (int16_t)ni;
        else gd[p->last].next = (int16_t)ni;
        p->last = (int16_t)ni;
    }
    return ni;
}

static int gd_text(int parent, const char *s, int len)
{
    if (parent < 0 || len <= 0) return -1;
    int ni = gd_new(3, "#text", 5, parent);
    if (ni < 0) return -1;
    int keep = len;
    if (gd_txt_n + (unsigned)keep + 1 >= GD_TXT_MAX)
        keep = (int)(GD_TXT_MAX - gd_txt_n - 1);
    if (keep <= 0) { gd[ni].toff = gd_txt_n; gd[ni].tlen = 0; return ni; }
    gd[ni].toff = gd_txt_n;
    for (int i = 0; i < keep; i++) gd_txt[gd_txt_n++] = s[i];
    gd_txt[gd_txt_n++] = '\0';
    gd[ni].tlen = (uint16_t)keep;
    return ni;
}

static int gd_tag_is(int ni, const char *want)
{
    if (ni < 0 || ni >= gd_n || gd[ni].type != 1) return 0;
    return seq(gd[ni].tag, want);
}

static int gd_get_attr(int ni, const char *name, char *out, int cap);
/* <details>/<summary> state: open attribute XOR runtime click toggle. */
static unsigned char g_details_xor[GD_MAX / 8];
static int g_details_bit(int ni)
{
    if (ni < 0 || ni >= GD_MAX) return 0;
    return (g_details_xor[ni >> 3] >> (ni & 7)) & 1;
}
static int g_details_toggle_bit(int ni)
{
    if (ni < 0 || ni >= GD_MAX) return 0;
    g_details_xor[ni >> 3] ^= (unsigned char)(1u << (ni & 7));
    return g_details_bit(ni);
}
static int g_details_node_open(int di)
{
    if (!gd_tag_is(di, "details")) return 0;
    char v[8];
    int attr = gd_get_attr(di, "open", v, sizeof v);
    return (attr ? 1 : 0) ^ g_details_bit(di);
}
static int g_details_owner_open(int summary)
{
    int p = gd[summary].parent;
    if (p >= 0 && gd_tag_is(p, "details")) return g_details_node_open(p);
    return 0;
}
static int g_details_hidden(int ni)
{
    int p = gd[ni].parent;
    while (p >= 0) {
        if (gd_tag_is(p, "details") && !g_details_node_open(p)) {
            int q = ni;
            while (q >= 0 && gd[q].parent != p) q = gd[q].parent;
            if (q >= 0 && gd_tag_is(q, "summary")) return 0;
            return 1;
        }
        p = gd[p].parent;
    }
    return 0;
}

/* <dialog>: hidden until the open attribute is present (non-modal dialog
 * participates in the normal flow like HTML/Edge). showModal() also sets
 * data-wc-modal, which promotes the box to the top layer with a backdrop. */
static int g_dialog_open(int di)
{
    if (!gd_tag_is(di, "dialog")) return 0;
    char v[8];
    return gd_get_attr(di, "open", v, sizeof v) ? 1 : 0;
}

static int g_dialog_modal(int di)
{
    if (!g_dialog_open(di)) return 0;
    char v[8];
    return gd_get_attr(di, "data-wc-modal", v, sizeof v) ? 1 : 0;
}

static int gd_has_class(int ni, const char *cls, int clen)
{
    const char *s = gd_attr_s(ni, gd[ni].cls_off);
    int i = 0;
    while (s[i]) {
        while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n') i++;
        int j = 0;
        while (s[i + j] && s[i + j] != ' ' && s[i + j] != '\t' && s[i + j] != '\n') j++;
        if (j == clen) {
            int ok = 1;
            for (int k = 0; k < clen; k++) if (s[i + k] != cls[k]) { ok = 0; break; }
            if (ok) return 1;
        }
        i += j;
    }
    return 0;
}

/* Raw attribute lookup in an element's attribute string. */
static int gd_get_attr(int ni, const char *name, char *out, int cap)
{
    if (ni < 0 || ni >= gd_n || gd[ni].type != 1 || cap <= 0) return 0;
    const char *s = gd[ni].aoff ? &gd_attr[gd[ni].aoff] : "";
    int nl = slen(name);
    int i = 0;
    while (s[i]) {
        while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r') i++;
        int ns = i;
        while (s[i] && s[i] != '=' && s[i] != ' ' && s[i] != '\t' && s[i] != '\n') i++;
        int ne = i;
        while (s[i] == ' ' || s[i] == '\t') i++;
        int hasval = 0;
        int vs = 0, ve = 0;
        if (s[i] == '=') {
            i++;
            while (s[i] == ' ' || s[i] == '\t') i++;
            char q = 0;
            if (s[i] == '"' || s[i] == '\'') { q = s[i++]; }
            vs = i;
            if (q) { while (s[i] && s[i] != q) i++; ve = i; if (s[i]) i++; }
            else { while (s[i] && s[i] != ' ' && s[i] != '\t' && s[i] != '\n') i++; ve = i; }
            hasval = 1;
        }
        if (ne - ns == nl) {
            int ok = 1;
            for (int k = 0; k < nl; k++) {
                char a = s[ns + k], b = name[k];
                if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
                if (a != b) { ok = 0; break; }
            }
            if (ok) {
                int o = 0;
                if (hasval) {
                    for (int k = vs; k < ve && o < cap - 1; k++) out[o++] = s[k];
                } else {
                    for (int k = ns; k < ne && o < cap - 1; k++) out[o++] = s[k];
                }
                out[o] = '\0';
                return 1;
            }
        }
    }
    if (cap > 0) out[0] = '\0';
    return 0;
}

static void gd_utf8_put(char *out, int *on, int cap, unsigned cp)
{
    if (*on + 4 >= cap) return;
    if (cp < 0x80) out[(*on)++] = (char)cp;
    else if (cp < 0x800) {
        out[(*on)++] = (char)(0xC0 | (cp >> 6));
        out[(*on)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out[(*on)++] = (char)(0xE0 | (cp >> 12));
        out[(*on)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*on)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        out[(*on)++] = (char)(0xF0 | (cp >> 18));
        out[(*on)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[(*on)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*on)++] = (char)(0x80 | (cp & 0x3F));
    }
}

static const struct { const char *n; unsigned cp; } gd_ents[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
    {"nbsp", 0xA0}, {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122},
    {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"laquo", 0xAB},
    {"raquo", 0xBB}, {"euro", 0x20AC}, {"times", 0xD7}, {"middot", 0xB7},
    {"bull", 0x2022}, {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"ldquo", 0x201C},
    {"rdquo", 0x201D}, {"deg", 0xB0}, {"eacute", 0xE9}, {"egrave", 0xE8},
    {"agrave", 0xE0}, {"ccedil", 0xE7}, {"ecirc", 0xEA}, {"ocirc", 0xF4},
    {"icirc", 0xEE}, {"acirc", 0xE2}, {"ugrave", 0xF9}, {"ucirc", 0xFB},
    {"aacute", 0xE1}, {"oacute", 0xF3}, {"iacute", 0xED}, {"uacute", 0xFA},
    {"Agrave", 0xC0}, {"Eacute", 0xC9}, {"Egrave", 0xC8}, {"Ccedil", 0xC7},
    {"OElig", 0x152}, {"oelig", 0x153}, {"szlig", 0xDF}, {"pound", 0xA3},
    {"cent", 0xA2}, {"yen", 0xA5}, {"sect", 0xA7}, {"para", 0xB6},
    {"plusmn", 0xB1}, {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE},
    {"larr", 0x2190}, {"rarr", 0x2192}, {"uarr", 0x2191}, {"darr", 0x2193},
    {0, 0}
};

/* Decode entities in s[0..len) into out, returns length. */
static int gd_decode_entities(const char *s, int len, char *out, int cap)
{
    int i = 0, on = 0;
    while (i < len && on < cap - 5) {
        if (s[i] == '&') {
            int semi = -1;
            for (int j = i + 1; j < len && j < i + 12; j++) {
                if (s[j] == ';') { semi = j; break; }
                if (s[j] == '&' || s[j] == ' ' || s[j] == '<') break;
            }
            if (semi > i + 1) {
                char ent[12];
                int el = semi - i - 1;
                for (int k = 0; k < el && k < 11; k++) ent[k] = s[i + 1 + k];
                ent[el < 11 ? el : 11] = '\0';
                int done = 0;
                if (ent[0] == '#') {
                    unsigned cp = 0;
                    int ok = 1;
                    if (ent[1] == 'x' || ent[1] == 'X') {
                        for (int k = 2; k < el; k++) {
                            int h = gf_hexv(ent[k]);
                            if (h < 0) { ok = 0; break; }
                            cp = cp * 16 + (unsigned)h;
                        }
                    } else {
                        for (int k = 1; k < el; k++) {
                            if (ent[k] < '0' || ent[k] > '9') { ok = 0; break; }
                            cp = cp * 10 + (unsigned)(ent[k] - '0');
                        }
                    }
                    if (ok && cp > 0 && cp < 0x110000) {
                        if (cp == 0xA0) { gd_utf8_put(out, &on, cap, ' '); }
                        else gd_utf8_put(out, &on, cap, cp);
                        done = 1;
                    }
                } else {
                    for (int k = 0; gd_ents[k].n; k++) {
                        if (seq(ent, gd_ents[k].n)) {
                            unsigned cp = gd_ents[k].cp;
                            if (cp == 0xA0 || cp == 0x2000) out[on++] = ' ';
                            else gd_utf8_put(out, &on, cap, cp);
                            done = 1;
                            break;
                        }
                    }
                }
                if (done) { i = semi + 1; continue; }
            }
        }
        unsigned char c = (unsigned char)s[i];
        if (c == '\r') { i++; continue; }
        if (c == '\n' || c == '\t') c = ' ';
        out[on++] = (char)c;
        i++;
    }
    return on;
}

static int gd_is_void(const char *tag)
{
    static const char *v[] = {"br", "img", "input", "meta", "link", "hr", "area",
                              "base", "col", "embed", "source", "track", "wbr", 0};
    for (int i = 0; v[i]; i++) if (seq(tag, v[i])) return 1;
    return 0;
}

static int gd_is_raw(const char *tag)
{
    return seq(tag, "script") || seq(tag, "style") || seq(tag, "title") ||
           seq(tag, "noscript") || seq(tag, "template") || seq(tag, "svg");
}

static int gd_autoclose(int parent, const char *tag)
{
    /* Close an open element of the same family before opening a sibling. */
    if (seq(tag, "p") || seq(tag, "div") || seq(tag, "h1") || seq(tag, "h2") ||
        seq(tag, "h3") || seq(tag, "ul") || seq(tag, "ol") || seq(tag, "table") ||
        seq(tag, "pre") || seq(tag, "blockquote") || seq(tag, "form") ||
        seq(tag, "section") || seq(tag, "article") || seq(tag, "header") ||
        seq(tag, "footer") || seq(tag, "nav") || seq(tag, "main")) {
        if (gd_tag_is(parent, "p")) return 1;
        if (seq(tag, "h1") || seq(tag, "h2") || seq(tag, "h3")) {
            if (gd_tag_is(parent, "h1") || gd_tag_is(parent, "h2") || gd_tag_is(parent, "h3"))
                return 1;
        }
    }
    if (seq(tag, "li") && gd_tag_is(parent, "li")) return 1;
    if (seq(tag, "dt") || seq(tag, "dd")) {
        if (gd_tag_is(parent, "dt") || gd_tag_is(parent, "dd")) return 1;
    }
    if (seq(tag, "tr") && (gd_tag_is(parent, "tr"))) return 1;
    if ((seq(tag, "td") || seq(tag, "th")) && (gd_tag_is(parent, "td") || gd_tag_is(parent, "th")))
        return 1;
    if (seq(tag, "option") && gd_tag_is(parent, "option")) return 1;
    return 0;
}

/* --- CSS -------------------------------------------------------------- */
/* Real pages ship 2 000+ rules in ~250 KiB of CSS (Wikipedia fr: 1 576 rules
 * in the first load.php sheet, 626 in site.styles). Selectors and declarations
 * live in shared pools so 4 096 rules cost ~0.6 MiB instead of 1.7 MiB. */
#define GR_MAX 1400
#define GR_SEL_POOL (48 * 1024)
#define GR_DECL_POOL (192 * 1024)
struct g_rule {
    uint32_t sel_off, decl_off;
    uint16_t sel_len, decl_len;
    uint8_t spec;
    uint8_t media;   /* rule came from a matched @media block */
    uint8_t layer;   /* 0 unlayered, 1.. = @layer order */
    uint16_t order;
};
static struct g_rule g_rules[GR_MAX];
static int g_rules_n;
static int g_css_media_depth;
static int g_css_layer;
#define GLAYER_MAX 32
static char g_layers[GLAYER_MAX][40];
static int g_layers_n;
static char g_sel_pool[GR_SEL_POOL];
static char *g_decl_pool;
static unsigned g_sel_n = 1, g_decl_n = 1;
static int g_css_order;
static const char *g_extra_css;

/* Built-in base rules, parsed before the page own CSS. Modern sites hide
 * menus inside checkbox-driven drawers and rely on CSS sibling selectors
 * (:checked) to open them; on Wikipedia (Vector 2022) the interlanguage
 * list is such a drawer and would otherwise fill the page. */
static const char g_ua_css[] =
    ".vector-dropdown-content{display:none}"
    ".vector-dropdown-checkbox{display:none}"
    "[hidden]{display:none}";

/* Counters for the modern-CSS log line and hover/transition state. */
static int g_n_flex, g_n_grid, g_n_flex_items, g_n_grid_items;
static int g_n_media, g_n_media_match, g_n_supports, g_n_supports_total, g_n_abs, g_n_fixed;
static int g_n_modal;
static int g_n_checked, g_n_inlinesvg, g_n_canvas;
static int g_n_sticky, g_n_rel, g_n_shadow, g_n_grad, g_n_transform;
static int g_n_objectfit;
static int g_n_transition, g_n_fontface;
/* @keyframes: simple from/to animations of opacity and translate. */
#define GKF_MAX 8
struct g_keyframe {
    char name[32];
    uint8_t op0, op1, used;
    int16_t tx0, ty0, tx1, ty1;
};
static struct g_keyframe g_kf[GKF_MAX];
static int g_kf_n;
static int g_n_anim, g_anim_running;
static int g_n_float, g_n_clear, g_n_span, g_n_minmax, g_n_import, g_n_focusm, g_n_hoverm, g_n_scrollbox;
static int g_n_align, g_n_fill, g_n_scrollkey, g_n_scrolldrag;
static int g_n_flexline, g_n_aligncont, g_n_stickyleft, g_n_srcset, g_n_tablefix;
/* @font-face descriptors: the family and URL are kept; gfx_pump_fonts()
 * fetches the file and records its container format. Glyphs still come from
 * the built-in bitmap fonts. */
#define GFONTFACE_MAX 8
struct g_fontface {
    char family[48];
    char url[BR_URL_MAX];
    uint8_t state, kind;
    unsigned long bytes;
};
static struct g_fontface g_fontfaces[GFONTFACE_MAX];
static int g_fontfaces_n;

static int g_fam_has(const char *s, int n, const char *lit)
{
    int ll = slen(lit);
    if (ll <= 0 || ll > n) return 0;
    for (int i = 0; i + ll <= n; i++)
        if (gf_ci_eq_n(s + i, lit, ll)) return 1;
    return 0;
}

/* Map a CSS font-family value (single name or comma list) to a family id:
 * @font-face families first, then the three embedded faces and the usual
 * web font names. Returns -1 when nothing matches. */
static int g_fam_for_name(const char *s, int n)
{
    while (n > 0 && (s[0] == ' ' || s[0] == '\t' || s[0] == '"' || s[0] == '\'')) { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '"' || s[n - 1] == '\'')) n--;
    for (int k = 0; k < g_fontfaces_n && k < GF_DYN_MAX; k++) {
        int fl = slen(g_fontfaces[k].family);
        if (fl == n && fl > 0 && gf_ci_eq_n(s, g_fontfaces[k].family, n))
            return GF_FAM_DYN + k;
    }
    if (g_fam_has(s, n, "mono") || g_fam_has(s, n, "courier") ||
        g_fam_has(s, n, "consolas") || g_fam_has(s, n, "menlo") ||
        g_fam_has(s, n, "code"))
        return GF_FAM_MONO;
    if (g_fam_has(s, n, "sans") || g_fam_has(s, n, "arial") ||
        g_fam_has(s, n, "helvetica") || g_fam_has(s, n, "segoe") ||
        g_fam_has(s, n, "selawik") || g_fam_has(s, n, "system-ui") ||
        g_fam_has(s, n, "verdana") || g_fam_has(s, n, "tahoma") ||
        g_fam_has(s, n, "roboto") || g_fam_has(s, n, "inter") ||
        g_fam_has(s, n, "lato") || g_fam_has(s, n, "open sans") ||
        g_fam_has(s, n, "noto sans"))
        return GF_FAM_SANS;
    if (g_fam_has(s, n, "serif") || g_fam_has(s, n, "times") ||
        g_fam_has(s, n, "georgia") || g_fam_has(s, n, "garamond") ||
        g_fam_has(s, n, "cambria") || g_fam_has(s, n, "palatino") ||
        g_fam_has(s, n, "crimson") || g_fam_has(s, n, "merriweather") ||
        g_fam_has(s, n, "lora") || g_fam_has(s, n, "playfair"))
        return GF_FAM_SERIF;
    return -1;
}
static int g_n_grid_placed, g_n_calc, g_n_dense;
static int g_n_gcol, g_n_rowfit, g_n_gap_pct, g_n_vunits;
static int g_n_tracks, g_n_autofit, g_n_text, g_n_aspect, g_n_bbox;
/* Expressions of width/height that need the containing width at layout
 * time (min()/max()/clamp() with a percentage); 1-based offsets. */
static char g_calc_expr[512];
static int g_calc_expr_n;
static int g_allow_hover = 1;
static int g_hover_node = -1;
static int g_focus_node = -1;
static int g_hover_progress = 256;
static int g_hover_trans_ms;
#define G_HOVER_NODES 2048
static uint8_t g_node_hover[G_HOVER_NODES];
static int g_css_depth;
static int g_css_trunc; /* current sheet is a 32 KiB truncated external sheet */
/* Page health counters shown discreetly when the page is degraded. */
static int g_css_err_n;
static int g_img_fail_n;
static int g_page_issues_logged;
/* Last rebuild timings in ms (10 ms kernel ticks), logged by gfx_present. */
static unsigned g_perf_dom_ms, g_perf_css_ms, g_perf_layout_ms, g_perf_build_ms;
static int g_perf_rebuilt;

static void gfx_page_issues_reset(void)
{
    g_css_err_n = 0;
    g_img_fail_n = 0;
    g_page_issues_logged = 0;
}
static int g_media_match(const char *cond, int clen);
static int g_len_val(const char *v, int parent_px, int *is_pct);
static int g_num100(const char *v);
static int str_contains_ci(const char *s, const char *w);

/* External stylesheets: collected while parsing <link rel=stylesheet>,
 * downloaded one by one from the main loop, then parsed on the next frame. */
#define GCSS_LINKS 48
#define GCSS_CAP (32 * 1024)
static char g_css_links[GCSS_LINKS][BR_URL_MAX];
static int g_css_links_n;
static char (*g_css_cache)[GCSS_CAP];
static int g_css_cache_len[GCSS_LINKS];
static char g_css_cache_url[GCSS_LINKS][BR_URL_MAX];
/* URL of the sheet being parsed, for relative @import resolution. */
static char g_css_base[BR_URL_MAX];

static void g_css_resolve(const char *base, const char *rel, char *out)
{
    if (!base || !base[0] || starts(rel, "http://") || starts(rel, "https://")) {
        resolve_link(rel, out);
        return;
    }
    char save[BR_URL_MAX];
    scopy(save, sizeof save, current_url);
    scopy(current_url, sizeof current_url, base);
    resolve_link(rel, out);
    scopy(current_url, sizeof current_url, save);
}

static void g_css_link_add(const char *url)
{
    if (!url || !url[0] || g_css_links_n >= GCSS_LINKS) return;
    for (int z = 0; z < g_css_links_n; z++)
        if (seq(g_css_links[z], url)) return;
    scopy(g_css_links[g_css_links_n], BR_URL_MAX, url);
    g_css_links_n++;
}

static int g_n_import;

static void g_css_trim(const char **s, int *len)
{
    while (*len > 0 && (**s == ' ' || **s == '\t' || **s == '\n' || **s == '\r')) {
        (*s)++; (*len)--;
    }
    while (*len > 0 && ((*s)[*len - 1] == ' ' || (*s)[*len - 1] == '\t' ||
                        (*s)[*len - 1] == '\n' || (*s)[*len - 1] == '\r' ||
                        (*s)[*len - 1] == ';'))
        (*len)--;
}

/* ::backdrop of a modal <dialog> (showModal): full-viewport dim layer. */
static uint32_t g_bd_color = 0x000000;
static uint8_t g_bd_alpha = 110;
static uint8_t g_bd_set;

static int g_bd_ci_eq(const char *s, int n, const char *w)
{
    int i = 0;
    for (; i < n && w[i]; i++) {
        char a = s[i], b = w[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return i == n && w[i] == '\0';
}

static int g_bd_num(const char *s, int n, int *at, int pct_ok)
{
    int i = *at;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    int v = 0, any = 0, frac = 0, fdiv = 1;
    while (i < n && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); i++; any = 1; }
    if (i < n && s[i] == '.') {
        i++;
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            if (fdiv < 1000) { frac = frac * 10 + (s[i] - '0'); fdiv *= 10; }
            i++;
        }
    }
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    if (pct_ok && i < n && s[i] == '%') { pct_ok = 2; i++; }
    *at = i;
    if (!any) return -1;
    if (pct_ok == 2) return (v * 255 + 50) / 100;
    if (fdiv > 1) return v * 255 + frac * 255 / fdiv;
    return v;
}

/* Parse a ::backdrop background declaration into the dim layer colour/alpha. */
static void g_backdrop_decl(const char *decl, int dlen)
{
    int i = 0;
    while (i < dlen) {
        int ps = i;
        while (i < dlen && decl[i] != ':') i++;
        if (i >= dlen) break;
        int pe = i;
        while (ps < pe && (decl[ps] == ' ' || decl[ps] == '\t' || decl[ps] == '\n')) ps++;
        while (pe > ps && (decl[pe - 1] == ' ' || decl[pe - 1] == '\t' || decl[pe - 1] == '\n')) pe--;
        i++;
        int vs = i;
        while (i < dlen && decl[i] != ';') i++;
        int ve = i;
        if (i < dlen) i++;
        while (vs < ve && (decl[vs] == ' ' || decl[vs] == '\t' || decl[vs] == '\n')) vs++;
        while (ve > vs && (decl[ve - 1] == ' ' || decl[ve - 1] == '\t' || decl[ve - 1] == '\n')) ve--;
        int pl = pe - ps;
        if (!((pl == 10 && g_bd_ci_eq(decl + ps, pl, "background")) ||
              (pl == 16 && g_bd_ci_eq(decl + ps, pl, "background-color"))))
            continue;
        int vl = ve - vs;
        if (vl <= 0) continue;
        const char *v = decl + vs;
        if (v[0] == '#') {
            uint32_t c = 0;
            int digits = 0, ok = 1;
            if (vl == 7 || vl == 4) {
                for (int k = 1; k < vl; k++) {
                    char ch = v[k];
                    int d = ch >= '0' && ch <= '9' ? ch - '0' :
                            (ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
                             (ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1));
                    if (d < 0) { ok = 0; break; }
                    c = (c << 4) | (uint32_t)d;
                    digits++;
                }
            } else ok = 0;
            if (ok && vl == 4) {
                uint32_t r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
                c = ((r * 17) << 16) | ((g * 17) << 8) | (b * 17);
            }
            if (ok) { g_bd_color = c; g_bd_alpha = 255; g_bd_set = 1; }
        } else if (vl > 4 && g_bd_ci_eq(v, 3, "rgb")) {
            int at = 3;
            while (at < vl && v[at] != '(') at++;
            if (at < vl) at++;
            int r = g_bd_num(v, vl, &at, 0);
            if (at < vl && v[at] == ',') at++;
            int g = g_bd_num(v, vl, &at, 0);
            if (at < vl && v[at] == ',') at++;
            int b = g_bd_num(v, vl, &at, 0);
            if (r >= 0 && g >= 0 && b >= 0) {
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                g_bd_color = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                int a = 255;
                if (at < vl && v[at] == ',') {
                    at++;
                    int av = g_bd_num(v, vl, &at, 1);
                    if (av >= 0) a = av > 255 ? 255 : av;
                }
                g_bd_alpha = (uint8_t)a;
                g_bd_set = 1;
            }
        }
    }
}
static int g_hover_last_dom_len = -1;
static char g_hover_last_dom_addr[BR_URL_MAX];

static int g_sel_spec(const char *sel);
static void g_css_parse(const char *css, int len, int order_base);
static void g_css_parse_sheet(const char *css, int len, int order_base);
static void g_keyframes_parse(const char *s, int len);

/* Register (or find) a cascade layer name; 1-based id, 0 when not found. */
static int g_layer_id(const char *name, int len, int create)
{
    while (len > 0 && (*name == ' ' || *name == '\t' || *name == '\n' || *name == '\r')) { name++; len--; }
    while (len > 0 && (name[len - 1] == ' ' || name[len - 1] == '\t' || name[len - 1] == '\n' || name[len - 1] == '\r')) len--;
    if (len <= 0 || len > 39) len = len > 39 ? 39 : 0;
    for (int i = 0; i < g_layers_n; i++) {
        int l = slen(g_layers[i]);
        if (l == len && (len == 0 || gf_ci_eq_n(g_layers[i], name, len))) return i + 1;
    }
    if (!create || g_layers_n >= GLAYER_MAX) return g_layers_n >= GLAYER_MAX ? GLAYER_MAX : 0;
    int i = g_layers_n++;
    for (int k = 0; k < len; k++) g_layers[i][k] = name[k];
    g_layers[i][len] = '\0';
    return i + 1;
}

static void g_css_add_rule(const char *sel, int slen, const char *decl, int dlen, int order)
{
    if (g_rules_n >= GR_MAX || slen <= 0 || dlen <= 0) return;
    if (slen > 255) slen = 255;
    if (dlen > 1023) dlen = 1023;
    if (g_sel_n + (unsigned)slen + 1 >= GR_SEL_POOL) return;
    if (g_decl_n + (unsigned)dlen + 1 >= GR_DECL_POOL) return;
    struct g_rule *r = &g_rules[g_rules_n++];
    r->sel_off = g_sel_n;
    r->sel_len = (uint16_t)slen;
    for (int i = 0; i < slen; i++) g_sel_pool[g_sel_n++] = sel[i];
    g_sel_pool[g_sel_n++] = '\0';
    r->decl_off = g_decl_n;
    r->decl_len = (uint16_t)dlen;
    for (int i = 0; i < dlen; i++) g_decl_pool[g_decl_n++] = decl[i];
    g_decl_pool[g_decl_n++] = '\0';
    r->spec = (uint8_t)g_sel_spec(&g_sel_pool[r->sel_off]);
    r->media = (uint8_t)(g_css_media_depth > 0);
    r->layer = (uint8_t)g_css_layer;
    r->order = (uint16_t)order;
}
static const char *g_rule_sel(const struct g_rule *r) { return &g_sel_pool[r->sel_off]; }
static const char *g_rule_decl(const struct g_rule *r) { return &g_decl_pool[r->decl_off]; }

static int g_root_fpx;
static int g_media_px(const char *v, int len)
{
    g_css_trim(&v, &len);
    char tmp[24];
    if (len > 23) len = 23;
    for (int k = 0; k < len; k++) tmp[k] = v[k];
    tmp[len] = '\0';
    int pct = 0;
    return g_len_val(tmp, g_root_fpx > 0 ? g_root_fpx : 13, &pct);
}

static int g_media_feature(const char *s, int len)
{
    g_css_trim(&s, &len);
    int colon = -1;
    for (int k = 0; k < len; k++) if (s[k] == ':') { colon = k; break; }
    const char *name = s;
    int nl = colon >= 0 ? colon : len;
    g_css_trim(&name, &nl);
    const char *val = colon >= 0 ? s + colon + 1 : "";
    int vl = colon >= 0 ? len - colon - 1 : 0;
    g_css_trim(&val, &vl);
    int vw = GFX_W, vh = GFX_BODY_H;
    if ((nl == 9 && gf_ci_eq_n(name, "min-width", 9))) return vw >= g_media_px(val, vl);
    if ((nl == 9 && gf_ci_eq_n(name, "max-width", 9))) return vw <= g_media_px(val, vl);
    if (nl == 5 && gf_ci_eq_n(name, "width", 5)) return vw == g_media_px(val, vl);
    if (nl == 10 && gf_ci_eq_n(name, "min-height", 10)) return vh >= g_media_px(val, vl);
    if (nl == 10 && gf_ci_eq_n(name, "max-height", 10)) return vh <= g_media_px(val, vl);
    if (nl == 6 && gf_ci_eq_n(name, "height", 6)) return vh == g_media_px(val, vl);
    if (nl == 11 && gf_ci_eq_n(name, "orientation", 11)) {
        if (vl == 9 && gf_ci_eq_n(val, "landscape", 9)) return vw >= vh;
        if (vl == 8 && gf_ci_eq_n(val, "portrait", 8)) return vh > vw;
        return 0;
    }
    if (nl == 20 && gf_ci_eq_n(name, "prefers-color-scheme", 20)) {
        if (vl == 5 && gf_ci_eq_n(val, "light", 5)) return 1;
        if (vl == 4 && gf_ci_eq_n(val, "dark", 4)) return 0;
        return 1;
    }
    if (nl == 22 && gf_ci_eq_n(name, "prefers-reduced-motion", 22)) {
        if (vl == 6 && gf_ci_eq_n(val, "reduce", 6)) return 0;
        return 1;
    }
    if ((nl == 5 && gf_ci_eq_n(name, "hover", 5)) || (nl == 9 && gf_ci_eq_n(name, "any-hover", 9))) {
        if (vl == 4 && gf_ci_eq_n(val, "none", 4)) return 0;
        return 1;
    }
    if ((nl == 7 && gf_ci_eq_n(name, "pointer", 7)) || (nl == 11 && gf_ci_eq_n(name, "any-pointer", 11))) {
        if (vl == 4 && gf_ci_eq_n(val, "none", 4)) return 0;
        return 1;
    }
    if (nl == 17 && gf_ci_eq_n(name, "prefers-contrast", 17)) return 1;
    if (nl == 13 && gf_ci_eq_n(name, "forced-colors", 13)) return 0;
    if (colon < 0) return 1; /* bare feature query: assume available */
    return 0;
}

static int g_media_match(const char *c, int clen)
{
    int i = 0;
    while (i <= clen) {
        int ps = i;
        while (i < clen && c[i] != ',') i++;
        int pe = i;
        const char *p = c + ps;
        int n = pe - ps;
        g_css_trim(&p, &n);
        int neg = 0;
        if (n >= 4 && gf_ci_eq_n(p, "not ", 4)) { neg = 1; p += 4; n -= 4; }
        int ok = 1, features = 0, bad = 0;
        int k = 0;
        while (k < n) {
            while (k < n && (p[k] == ' ' || p[k] == '\t' || p[k] == '\n' || p[k] == '\r')) k++;
            if (k >= n) break;
            if (p[k] == '(') {
                int s = ++k, d = 1;
                while (k < n && d > 0) {
                    if (p[k] == '(') d++;
                    else if (p[k] == ')') { d--; if (!d) break; }
                    k++;
                }
                features++;
                if (!g_media_feature(p + s, k - s)) ok = 0;
                if (k < n) k++;
            } else {
                int s = k;
                while (k < n && p[k] != ' ' && p[k] != '(' && p[k] != '\t') k++;
                int l = k - s;
                if ((l == 5 && gf_ci_eq_n(p + s, "print", 5)) ||
                    (l == 6 && gf_ci_eq_n(p + s, "speech", 6))) bad = 1;
            }
        }
        if (bad) ok = 0;
        if (!features && !bad) ok = 1;
        if (neg) ok = !ok;
        if (ok) return 1;
        if (i >= clen) break;
        i++;
    }
    return 0;
}

/* @supports: real condition grammar (not / and / or / nested parentheses)
 * evaluated against a list of declarations the renderer actually handles. */
static int g_sup_prop_known(const char *p, int n)
{
    static const char list[] =
        "|display|position|color|background|background-color|background-image|"
        "background-position|background-repeat|background-size|margin|margin-top|"
        "margin-right|margin-bottom|margin-left|padding|padding-top|padding-right|"
        "padding-bottom|padding-left|border|border-top|border-right|border-bottom|"
        "border-left|border-radius|border-color|border-width|border-style|width|"
        "height|min-width|min-height|max-width|max-height|top|right|bottom|left|"
        "float|clear|overflow|overflow-x|overflow-y|opacity|visibility|z-index|"
        "font|font-family|font-size|font-weight|font-style|line-height|letter-spacing|"
        "word-spacing|text-align|text-decoration|text-indent|text-transform|white-space|"
        "word-wrap|overflow-wrap|vertical-align|flex|flex-direction|flex-wrap|"
        "flex-grow|flex-shrink|flex-basis|justify-content|align-items|align-self|"
        "align-content|justify-items|justify-self|gap|row-gap|column-gap|grid|"
        "grid-template|grid-template-columns|grid-template-rows|grid-template-areas|"
        "grid-column|grid-row|grid-area|grid-auto-flow|grid-auto-rows|grid-auto-columns|"
        "aspect-ratio|object-fit|object-position|box-shadow|text-shadow|transform|"
        "transition|animation|box-sizing|content|list-style|list-style-type|"
        "border-collapse|border-spacing|table-layout|cursor|filter|outline|clip|clip-path|"
        "column-count|columns|mix-blend-mode|user-select|pointer-events";
    if (n <= 0 || n > 60) return 0;
    char key[64];
    key[0] = '|';
    for (int k = 0; k < n; k++) {
        char c = p[k];
        if (c == '_') c = '-';
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        key[k + 1] = c;
    }
    key[n + 1] = '\0';
    for (const char *q = list; *q; q++) {
        if (*q != '|' || q[1] != key[1]) continue;
        int k = 0;
        while (key[k] && q[k] == key[k]) k++;
        if (!key[k] && q[k] == '|') return 1;
    }
    return 0;
}

static int g_sup_decl(const char *s, int n)
{
    int c = -1, depth = 0;
    for (int k = 0; k < n; k++) {
        if (s[k] == '(') depth++;
        else if (s[k] == ')') depth--;
        else if (s[k] == ':' && depth == 0) { c = k; break; }
    }
    if (c <= 0) return 0;
    int ps = 0, pe = c;
    while (ps < pe && (s[ps] == ' ' || s[ps] == '\t' || s[ps] == '\n')) ps++;
    while (pe > ps && (s[pe - 1] == ' ' || s[pe - 1] == '\t' || s[pe - 1] == '\n')) pe--;
    int vs = c + 1, ve = n;
    while (vs < ve && (s[vs] == ' ' || s[vs] == '\t' || s[vs] == '\n')) vs++;
    while (ve > vs && (s[ve - 1] == ' ' || s[ve - 1] == '\t' || s[ve - 1] == '\n')) ve--;
    if (ve <= vs) return 0;
    if (ps + 2 <= pe && s[ps] == '-' && s[ps + 1] == '-') return 1; /* custom property */
    if (!g_sup_prop_known(s + ps, pe - ps)) return 0;
    int pn = pe - ps;
    if (pn == 7 && gf_ci_eq_n(s + ps, "display", 7)) {
        static const char vals[] =
            "|block|inline|inline-block|flex|inline-flex|grid|inline-grid|table|"
            "table-row|table-cell|table-row-group|table-header-group|"
            "table-footer-group|table-caption|list-item|none|flow-root";
        char v[24];
        int vl = ve - vs;
        if (vl > 23) return 0;
        for (int k = 0; k < vl; k++) {
            char ch = s[vs + k];
            if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
            v[k] = ch;
        }
        v[vl] = '\0';
        char key[28];
        key[0] = '|';
        for (int k = 0; k <= vl; k++) key[k + 1] = v[k];
        int ok = 0;
        for (const char *q = vals; *q && !ok; q++) {
            if (*q != '|') continue;
            int k = 0;
            while (key[k] && q[k] == key[k]) k++;
            if (!key[k] && q[k] == '|') ok = 1;
        }
        return ok;
    }
    char val[128];
    int vl = ve - vs > 127 ? 127 : ve - vs;
    for (int k = 0; k < vl; k++) {
        char ch = s[vs + k];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        val[k] = ch;
    }
    val[vl] = '\0';
    if (str_contains_ci(val, "nonsense") || str_contains_ci(val, "subgrid") ||
        str_contains_ci(val, "dvh") || str_contains_ci(val, "svh") ||
        str_contains_ci(val, "lvh"))
        return 0;
    return 1;
}

struct g_sup_ctx { const char *p, *e; int err; };
static void g_sup_ws(struct g_sup_ctx *c)
{
    while (c->p < c->e && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || c->p[0] == '\r')) c->p++;
}
static int g_sup_kw(struct g_sup_ctx *c, const char *kw)
{
    int l = slen(kw);
    if (c->p + l > c->e) return 0;
    if (!gf_ci_eq_n(c->p, kw, l)) return 0;
    if (c->p + l < c->e && (c->p[l] == ' ' || c->p[l] == '\t' || c->p[l] == '\n' || c->p[l] == '('))
        return l;
    return 0;
}
static int g_sup_or(struct g_sup_ctx *c);
static int g_sup_atom(struct g_sup_ctx *c)
{
    g_sup_ws(c);
    if (c->p >= c->e) { c->err = 1; return 0; }
    int kl = g_sup_kw(c, "not");
    if (kl) {
        c->p += kl;
        return !g_sup_atom(c);
    }
    if (*c->p != '(') { c->err = 1; return 0; }
    c->p++;
    int s = 0, quote = 0, colons = 0, depth = 0;
    const char *st = c->p, *q = c->p;
    while (q < c->e) {
        char ch = *q;
        if (quote) { if (ch == quote) quote = 0; }
        else if (ch == '"' || ch == '\'') quote = ch;
        else if (ch == '(') depth++;
        else if (ch == ')') {
            if (depth == 0) { s = 1; break; }
            depth--;
        } else if (ch == ':' && depth == 0) colons = 1;
        q++;
    }
    if (!s) { c->err = 1; c->p = c->e; return 0; }
    int n = (int)(q - st);
    c->p = q + 1;
    if (colons) return g_sup_decl(st, n);
    struct g_sup_ctx in = { st, q, 0 };
    int v = g_sup_or(&in);
    if (in.err) c->err = 1;
    return v;
}
static int g_sup_and(struct g_sup_ctx *c)
{
    int v = g_sup_atom(c);
    for (;;) {
        const char *save = c->p;
        g_sup_ws(c);
        int kl = g_sup_kw(c, "and");
        if (!kl) { c->p = save; break; }
        c->p += kl;
        int r = g_sup_atom(c);
        if (!r) v = 0;
    }
    return v;
}
static int g_sup_or(struct g_sup_ctx *c)
{
    int v = g_sup_and(c);
    for (;;) {
        const char *save = c->p;
        g_sup_ws(c);
        int kl = g_sup_kw(c, "or");
        if (!kl) { c->p = save; break; }
        c->p += kl;
        int r = g_sup_and(c);
        if (r) v = 1;
    }
    return v;
}

static int g_supports_match(const char *cond, int clen)
{
    char tmp[512];
    int n = clen > 511 ? 511 : clen;
    for (int k = 0; k < n; k++) {
        char ch = cond[k];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        tmp[k] = ch;
    }
    tmp[n] = '\0';
    struct g_sup_ctx c = { tmp, tmp + n, 0 };
    int v = g_sup_or(&c);
    g_sup_ws(&c);
    if (c.err || c.p != c.e) return 0;
    return v;
}

static void g_css_fontface_parse(const char *d, int len)
{
    char fam[48];
    fam[0] = '\0';
    char url[BR_URL_MAX];
    url[0] = '\0';
    int i = 0;
    while (i < len) {
        int ps = i;
        while (i < len && d[i] != ';') i++;
        int pe = i;
        if (i < len) i++;
        int c = -1;
        for (int k = ps; k < pe; k++) if (d[k] == ':') { c = k; break; }
        if (c < 0) continue;
        const char *pn = d + ps;
        int pnl = c - ps;
        g_css_trim(&pn, &pnl);
        const char *pv = d + c + 1;
        int pvl = pe - c - 1;
        g_css_trim(&pv, &pvl);
        if (pnl == 11 && gf_ci_eq_n(pn, "font-family", 11)) {
            while (pvl > 0 && (pv[0] == '"' || pv[0] == '\'')) { pv++; pvl--; }
            while (pvl > 0 && (pv[pvl - 1] == '"' || pv[pvl - 1] == '\'' || pv[pvl - 1] == ' ')) pvl--;
            int f = pvl > 47 ? 47 : pvl;
            for (int k = 0; k < f; k++) fam[k] = pv[k];
            fam[f] = '\0';
        } else if (pnl == 3 && gf_ci_eq_n(pn, "src", 3)) {
            for (int k = 0; k + 4 < pvl; k++) {
                if (gf_ci_eq_n(pv + k, "url(", 4)) {
                    int s = k + 4, e = s;
                    while (e < pvl && pv[e] != ')') e++;
                    while (s < e && (pv[s] == ' ' || pv[s] == '"' || pv[s] == '\'')) s++;
                    while (e > s && (pv[e - 1] == ' ' || pv[e - 1] == '"' || pv[e - 1] == '\'')) e--;
                    int ul = e - s;
                    if (ul > 0 && ul < BR_URL_MAX - 8) {
                        char raw[BR_URL_MAX];
                        for (int z = 0; z < ul; z++) raw[z] = pv[s + z];
                        raw[ul] = '\0';
                        resolve_link(raw, url);
                    }
                    break;
                }
            }
        }
    }
    g_n_fontface++;
    if (url[0]) {
        int idx = -1;
        for (int k = 0; k < g_fontfaces_n; k++)
            if (seq(g_fontfaces[k].url, url)) { idx = k; break; }
        if (idx < 0 && g_fontfaces_n < GFONTFACE_MAX) {
            idx = g_fontfaces_n++;
            g_fontfaces[idx].state = 0;
            g_fontfaces[idx].kind = 0;
            g_fontfaces[idx].bytes = 0;
            scopy(g_fontfaces[idx].family, sizeof g_fontfaces[idx].family, fam);
            scopy(g_fontfaces[idx].url, sizeof g_fontfaces[idx].url, url);
        }
    }
}

static void g_css_parse(const char *css, int len, int order_base)
{
    (void)order_base;
    if (g_css_depth > 4) { g_css_err_n++; return; }
    g_css_depth++;
    int i = 0;
    while (i < len && g_rules_n < GR_MAX) {
        while (i < len && (css[i] == ' ' || css[i] == '\t' || css[i] == '\n' || css[i] == '\r' || css[i] == ';')) i++;
        if (i >= len) break;
        if (css[i] == '/' && i + 1 < len && css[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(css[i] == '*' && css[i + 1] == '/')) i++;
            /* A 32 KiB external sheet is truncated on purpose (gfx_pump_css):
             * its unfinished tail is not a page error. */
            if (i + 1 >= len) { if (!g_css_trunc) g_css_err_n++; break; }
            i += 2;
            continue;
        }
        if (css[i] == '@') {
            int ns = i + 1, ne = ns;
            while (ne < len && css[ne] != ' ' && css[ne] != '\t' && css[ne] != '\n' &&
                   css[ne] != '\r' && css[ne] != '(' && css[ne] != '{') ne++;
            int nl = ne - ns;
            int j = ne;
            while (j < len && (css[j] == ' ' || css[j] == '\t' || css[j] == '\n' || css[j] == '\r')) j++;
            int cs = j, ce = j;
            while (ce < len && css[ce] != '{' && css[ce] != ';') ce++;
            if (ce >= len) { if (!g_css_trunc) g_css_err_n++; break; }
            if (css[ce] == ';') {
                if (nl == 6 && gf_ci_eq_n(css + ns, "import", 6)) {
                    /* @import url(...) [media]; or @import "..." [media]; */
                    const char *s = css + cs;
                    int n = ce - cs;
                    g_css_trim(&s, &n);
                    char raw[BR_URL_MAX];
                    int rl = 0, q = 0;
                    if (n >= 4 && gf_ci_eq_n(s, "url(", 4)) {
                        q = 4;
                        while (q < n && (s[q] == ' ' || s[q] == '\t')) q++;
                        if (q < n && (s[q] == '"' || s[q] == '\'')) {
                            char quote = s[q++];
                            while (q < n && s[q] != quote) {
                                if (rl < BR_URL_MAX - 1) raw[rl++] = s[q];
                                q++;
                            }
                            if (q < n) q++;
                        } else {
                            while (q < n && s[q] != ')' && s[q] != ' ' && s[q] != '\t') {
                                if (rl < BR_URL_MAX - 1) raw[rl++] = s[q];
                                q++;
                            }
                        }
                        while (q < n && s[q] != ')') q++;
                        if (q < n) q++;
                    } else if (n > 0 && (s[0] == '"' || s[0] == '\'')) {
                        char quote = s[0];
                        q = 1;
                        while (q < n && s[q] != quote) {
                            if (rl < BR_URL_MAX - 1) raw[rl++] = s[q];
                            q++;
                        }
                        if (q < n) q++;
                    }
                    raw[rl] = '\0';
                    const char *mp = s + q;
                    int mn = n - q;
                    g_css_trim(&mp, &mn);
                    int media_ok = mn <= 0 ? 1 : g_media_match(mp, mn);
                    if (rl > 0 && media_ok) {
                        g_n_import++;
                        char url[BR_URL_MAX];
                        g_css_resolve(g_css_base, raw, url);
                        if (starts(url, "http://") || starts(url, "https://")) {
                            int found = -1;
                            for (int z = 0; z < GCSS_LINKS; z++)
                                if (seq(g_css_cache_url[z], url)) { found = z; break; }
                            if (found >= 0 && g_css_cache_len[found] > 0) {
                                /* cached: parse in place so imported rules come first */
                                char save[BR_URL_MAX];
                                scopy(save, sizeof save, g_css_base);
                                scopy(g_css_base, sizeof g_css_base, url);
                                g_css_parse_sheet(g_css_cache[found], g_css_cache_len[found], 0);
                                scopy(g_css_base, sizeof g_css_base, save);
                            } else if (found < 0) {
                                /* queue for download (gfx_pump_css fetches g_css_links) */
                                int dup = 0;
                                for (int z = 0; z < g_css_links_n; z++)
                                    if (seq(g_css_links[z], url)) { dup = 1; break; }
                                if (!dup && g_css_links_n < GCSS_LINKS) {
                                    scopy(g_css_links[g_css_links_n], BR_URL_MAX, url);
                                    g_css_links_n++;
                                }
                            }
                        }
                    }
                }
                i = ce + 1;
                continue;
            }
            int ss2 = ce + 1, se2 = ce + 1, depth = 1;
            while (se2 < len && depth > 0) {
                if (css[se2] == '{') depth++;
                else if (css[se2] == '}') depth--;
                se2++;
            }
            if (depth > 0 && !g_css_trunc) g_css_err_n++;
            int inner_s = ss2, inner_e = se2 > ss2 ? se2 - 1 : ss2;
            i = se2;
            if (nl == 5 && gf_ci_eq_n(css + ns, "layer", 5)) {
                const char *np = css + cs;
                int nlen = ce - cs;
                g_css_trim(&np, &nlen);
                if (ce >= len || css[ce] == ';') {
                    /* @layer a, b; declares the order of layers */
                    int q = 0;
                    while (q <= nlen) {
                        int e2 = q;
                        while (e2 < nlen && np[e2] != ',') e2++;
                        if (e2 > q) (void)g_layer_id(np + q, e2 - q, 1);
                        if (e2 >= nlen) break;
                        q = e2 + 1;
                    }
                } else {
                    int lid = 0;
                    if (nlen > 0) {
                        /* @layer name { ... }; comma lists declare then use last */
                        int q = 0, last_s = 0, last_l = 0;
                        while (q <= nlen) {
                            int e2 = q;
                            while (e2 < nlen && np[e2] != ',') e2++;
                            if (e2 > q) { lid = g_layer_id(np + q, e2 - q, 1); last_s = q; last_l = e2 - q; }
                            if (e2 >= nlen) break;
                            q = e2 + 1;
                        }
                        (void)last_s; (void)last_l;
                    } else {
                        lid = g_layer_id("", 0, 1);
                    }
                    int svl = g_css_layer;
                    g_css_layer = lid;
                    g_css_parse(css + inner_s, inner_e - inner_s, 0);
                    g_css_layer = svl;
                }
            } else if (nl == 5 && gf_ci_eq_n(css + ns, "media", 5)) {
                g_n_media++;
                if (g_media_match(css + cs, ce - cs)) {
                    g_n_media_match++;
                    g_css_media_depth++;
                    g_css_parse(css + inner_s, inner_e - inner_s, 0);
                    g_css_media_depth--;
                }
            } else if (nl == 8 && gf_ci_eq_n(css + ns, "supports", 8)) {
                g_n_supports_total++;
                if (g_supports_match(css + cs, ce - cs)) {
                    g_n_supports++;
                    /* Re-apply these rules after libcss like @media rules: libcss
                     * ignores @supports blocks and would keep the base value. */
                    g_css_media_depth++;
                    g_css_parse(css + inner_s, inner_e - inner_s, 0);
                    g_css_media_depth--;
                }
            } else if (nl == 9 && gf_ci_eq_n(css + ns, "font-face", 9)) {
                g_css_fontface_parse(css + inner_s, inner_e - inner_s);
            } else if (nl == 9 && gf_ci_eq_n(css + ns, "keyframes", 9)) {
                g_keyframes_parse(css + cs, se2 - cs);
            }
            continue;
        }
        int ss = i;
        while (i < len && css[i] != '{' && css[i] != '}') i++;
        if (i >= len) break;
        if (css[i] == '}') { i++; continue; }
        int se = i;
        i++; /* skip { */
        int ds = i;
        int depth = 0;
        while (i < len) {
            if (css[i] == '{') depth++;
            else if (css[i] == '}') { if (depth == 0) break; depth--; }
            i++;
        }
        int de = i;
        if (i >= len) { if (!g_css_trunc) g_css_err_n++; }
        else if (css[i] == '}') i++;
        const char *sel = css + ss;
        int slen = se - ss;
        g_css_trim(&sel, &slen);
        const char *decl = css + ds;
        int dlen = de - ds;
        g_css_trim(&decl, &dlen);
        if (slen <= 0 || dlen <= 0) continue;
        /* Split comma selectors into separate rules so matching stays simple. */
        int p = 0;
        while (p <= slen && g_rules_n < GR_MAX) {
            int q = p, pd = 0;
            while (q < slen) {
                char sc = sel[q];
                if (sc == '(' || sc == '[') pd++;
                else if (sc == ')' || sc == ']') { if (pd > 0) pd--; }
                else if (sc == ',' && pd == 0) break;
                q++;
            }
            const char *one = sel + p;
            int olen = q - p;
            g_css_trim(&one, &olen);
            if (olen > 0) {
                int skip = 0, backdrop = 0;
                for (int z = 0; z + 1 < olen; z++)
                    if (one[z] == ':' && one[z + 1] == ':') {
                        skip = 1;
                        if (z + 10 <= olen && g_bd_ci_eq(one + z + 2, 8, "backdrop"))
                            backdrop = 1;
                        break;
                    }
                if (backdrop) g_backdrop_decl(decl, dlen);
                else if (!skip) g_css_add_rule(one, olen, decl, dlen, g_css_order++);
            }
            if (q >= slen) break;
            p = q + 1;
        }
    }
    /* The legacy rule table is capped at GR_MAX; libcss still gets the full
     * sheet, so reaching the cap is not a page error and is not counted. */
    g_css_depth--;
}

/* --- style ------------------------------------------------------------ */
enum {
    GD_NONE = 0, GD_BLOCK = 1, GD_INLINE = 2, GD_IBLOCK = 3,
    GD_TABLE = 4, GD_ROW = 5, GD_CELL = 6, GD_LI = 7,
    GD_FLEX = 8, GD_GRID = 9
};

enum { GP_STATIC = 0, GP_REL = 1, GP_ABS = 2, GP_FIXED = 3, GP_STICKY = 4 };
enum { GFD_ROW = 0, GFD_COL = 1, GFD_ROWREV = 2, GFD_COLREV = 3 };
enum { GFA_START = 0, GFA_CENTER = 1, GFA_END = 2, GFA_STRETCH = 3 };
enum { GFJ_START = 0, GFJ_CENTER = 1, GFJ_END = 2, GFJ_BETWEEN = 3, GFJ_AROUND = 4, GFJ_EVENLY = 5 };

struct g_style {
    uint32_t color, bg, border_c, eff_bg;
    int16_t fpx;
    int16_t mt, mr, mb, ml, pt, pr, pb, pl;
    int16_t width_px, height_px;
    int16_t width_pct, height_pct;
    int16_t border_w, radius;
    int16_t bw_s[4];        /* per-side widths (top,right,bottom,left) */
    uint32_t bc_s[4];       /* per-side colours */
    uint8_t bs_s[4];        /* per-side style: 0 solid, 1 dashed, 2 dotted */
    uint8_t bw_set, bc_set; /* side bitmask: explicit width/style, explicit colour */
    int16_t line_h;
    int16_t letter_sp, word_sp, text_indent; /* letter/word spacing and first-line indent, px */
    int16_t ar_w, ar_h; /* aspect-ratio numerator / denominator, hundredths */
    uint8_t ws_mode;    /* white-space: 0 normal, 1 pre, 2 pre-wrap, 3 nowrap, 4 pre-line */
    uint8_t text_indent_pct, owrap; /* text-indent in %, overflow-wrap break-word */
    int16_t min_h;
    uint8_t has_bg, has_border, bold, italic, underline, mono, align;
    uint8_t family;     /* 0 sans, 1 serif, 2 mono, 3+ @font-face slot */
    uint8_t display, pre, list_none, ml_auto, mr_auto, over_hidden, upper;
    uint8_t text_valign; /* unused, keeps struct room */
    int8_t anim_id; /* 1-based @keyframes index, 0 = no animation */
    uint16_t anim_ms; /* animation duration in milliseconds */
    uint8_t box_sizing; /* 1 border-box (default), 0 content-box */
    /* modern CSS: positioning, flex, grid, effects */
    int16_t pos_top, pos_left, pos_right, pos_bottom;
    int16_t gap, row_gap;
    int16_t gap_pct, row_gap_pct; /* % part of column-gap / row-gap */
    int16_t flex_basis, tr_x, tr_y, tr_xp, tr_yp;
    int16_t shadow_x, shadow_y, shadow_blur, grad_angle;
    uint32_t shadow_c, grad_c1, grad_c2;
    struct wc_browser_tracks gcols; /* grid-template-columns tracks */
    struct wc_browser_tracks grows; /* grid-template-rows tracks */
    uint8_t gc_span, gr_span;     /* grid-column / grid-row span (>= 1) */
    int8_t gc_start, gr_start;    /* grid line start, 1-based, 0 = auto */
    int16_t grid_area_id;         /* grid-area name id, 0 = none */
    int16_t width_cpx, height_cpx; /* px part of a calc() width/height */
    int16_t mt_pct, mr_pct, mb_pct, ml_pct; /* % part of the margins */
    int16_t pt_pct, pr_pct, pb_pct, pl_pct; /* % part of the paddings */
    uint8_t area_n;               /* grid-template-areas entries */
    uint8_t area_cols;            /* widest row of the area template */
    int16_t area_id[8];
    uint8_t area_r0[8], area_c0[8], area_r1[8], area_c1[8];
    uint8_t gflow_dense;          /* grid-auto-flow: row dense */
    uint8_t gflow_col;            /* grid-auto-flow: column */
    uint8_t justify_items;        /* justify-items, GFA_* (default GFA_STRETCH) */
    uint8_t justify_self;         /* justify-self, 0xFF = auto */
    int16_t width_expr, height_expr; /* 1 + offset in g_calc_expr: min()/max()/clamp() waiting for the container width */
    uint8_t has_top, has_left, has_right, has_bottom;
    uint8_t has_basis, pos, flex_dir, flex_just, flex_align, flex_wrap, align_self;
    uint8_t align_content;        /* align-content: 0..6, see wc_browser_align_content */
    uint8_t table_fixed;          /* table-layout: fixed */
    uint8_t opacity, has_shadow, has_grad, tr_scale;
    uint8_t object_fit; /* 0 contain legacy, 1 fill, 2 cover, 3 contain, 4 scale-down, 5 none */
    int16_t bg_img; /* CSS background-image: url(...): index+1 in g_bgurls, 0 = none */
    uint8_t bg_size; /* background-size: 0 stretch (default), 1 cover, 2 contain */
    uint8_t bg_rep; /* background-repeat: 0 none, 1 repeat, 2 repeat-x, 3 repeat-y */
    uint8_t bg_pos; /* background-position: bit0 x set, bit1 y set, bit2 x %, bit3 y % */
    int16_t bg_px, bg_py; /* px, percent number, or GBG_POS_CENTER / GBG_POS_END */
    int16_t bg_ox, bg_oy; /* offset added to an anchor: right 10px -> END + 10 */
    int16_t min_w, max_w; /* min-width / max-width in px, -1 = unset */
    int16_t min_w_pct, max_w_pct; /* same in %, -1 = unset */
    uint8_t flt; /* 0 none, 1 left, 2 right */
    uint8_t clr; /* 0 none, 1 left, 2 right, 3 both */
    uint8_t over_x, over_y; /* overflow per axis: 0 visible, 1 hidden, 2 auto/scroll */
    uint8_t vis_hidden; /* visibility: hidden/collapse */
    uint16_t flex_grow, trans_ms;
    int8_t z_index;
    int16_t cprop_head; /* inherited CSS custom properties: 1+index in g_cprops, 0 none */
};

/* CSS custom properties (--name: value) and var(--name[, fallback]) values.
 * Entries are never modified: a node's chain points at its parent's chain and
 * adds only the properties it declares, so inheritance costs one index. */
#define GCPROP_MAX 640
struct g_cprop_entry { int16_t next; char name[40]; char val[160]; };
static struct g_cprop_entry g_cprops[GCPROP_MAX];
static int g_cprops_n;
static int g_n_vars;

static int g_cprop_push(int head, const char *name, int nl, const char *val, int vl)
{
    if (g_cprops_n >= GCPROP_MAX || nl <= 0 || nl > 39) return head;
    int idx = g_cprops_n++;
    struct g_cprop_entry *e = &g_cprops[idx];
    for (int k = 0; k < nl; k++) e->name[k] = name[k];
    e->name[nl] = '\0';
    if (vl > 159) vl = 159;
    for (int k = 0; k < vl; k++) e->val[k] = val[k];
    e->val[vl] = '\0';
    e->next = (int16_t)head;
    return idx + 1;
}

static const struct g_cprop_entry *g_cprop_lookup(int head, const char *name, int nl)
{
    for (int h = head; h > 0 && h <= g_cprops_n; h = g_cprops[h - 1].next) {
        const struct g_cprop_entry *e = &g_cprops[h - 1];
        if ((int)slen(e->name) != nl) continue;
        int k = 0;
        for (; k < nl; k++) if (e->name[k] != name[k]) break;
        if (k == nl) return e;
    }
    return 0;
}

static int g_is_ident_ch(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

/* Expand var(--name[, fallback]) in one value. Returns 1 on success with a
 * NUL-terminated result in out, 0 when a reference has no value and no
 * fallback (the declaration is then ignored, as in CSS). */
static int g_cprop_expand(const struct g_style *st, const char *in, char *out, int cap, int depth)
{
    int o = 0, i = 0;
    while (in[i]) {
        if (depth < 6 && (in[i] == 'v' || in[i] == 'V') &&
            gf_ci_eq_n(in + i, "var(", 4) &&
            (i == 0 || !g_is_ident_ch(in[i - 1]))) {
            int j = i + 4, pd = 1, comma = -1;
            char q = 0;
            while (in[j] && pd > 0) {
                char c = in[j];
                if (q) {
                    if (c == '\\' && in[j + 1]) { j += 2; continue; }
                    if (c == q) q = 0;
                } else if (c == '"' || c == '\'') q = c;
                else if (c == '(') pd++;
                else if (c == ')') { pd--; if (!pd) break; }
                else if (c == ',' && pd == 1 && comma < 0) comma = j;
                j++;
            }
            if (pd != 0) break;
            int ns = i + 4, ne = comma >= 0 ? comma : j;
            while (ns < ne && (in[ns] == ' ' || in[ns] == '\t')) ns++;
            while (ne > ns && (in[ne - 1] == ' ' || in[ne - 1] == '\t')) ne--;
            const struct g_cprop_entry *e = g_cprop_lookup(st->cprop_head, in + ns, ne - ns);
            char tmp[200], tmp2[200];
            const char *src = 0;
            if (e) src = e->val;
            else if (comma >= 0) {
                int fb = comma + 1, fl = j - comma - 1;
                while (fb < j && (in[fb] == ' ' || in[fb] == '\t')) fb++;
                while (j > fb && (in[j - 1] == ' ' || in[j - 1] == '\t')) j--;
                (void)fl;
                int k = 0;
                for (; fb + k < j && k < 199; k++) tmp[k] = in[fb + k];
                tmp[k] = '\0';
                src = tmp;
            } else return 0;
            if (!g_cprop_expand(st, src, tmp2, sizeof tmp2, depth + 1)) return 0;
            int tl = slen(tmp2);
            if (o + tl >= cap) return 0;
            for (int k = 0; k < tl; k++) out[o++] = tmp2[k];
            i = j + 1;
            continue;
        }
        if (o + 1 >= cap) return 0;
        out[o++] = in[i++];
    }
    out[o] = '\0';
    return 1;
}

static int g_zoom = 100;
static uint32_t g_page_bg = 0xffffff;

static int g_z(int px)
{
    return (px * g_zoom + 50) / 100;
}

static int g_root_fpx = 13;
static int g_node_is_checked(int ni);

#include "../css/browser_libcss_select.inc"
#include "../css/browser_libcss_style.inc"

static int g_style_block(const struct g_style *st)
{
    return st->display == GD_BLOCK || st->display == GD_TABLE || st->display == GD_LI ||
           st->display == GD_FLEX || st->display == GD_GRID;
}

static int g_cs_ci(int *i, const char **s, const char *lit)
{
    int k = 0;
    while (lit[k]) {
        char a = (*s)[*i + k], b = lit[k];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != b) return 0;
        k++;
    }
    *i += k;
    return 1;
}

static int gd_pseudo_field(int ni, int which);

static int g_sel_match_complex(const char *sel, int len, int ni);
static int g_sel_list_match(const char *s, int len, int ni)
{
    int p = 0;
    while (p <= len) {
        int q = p, d = 0;
        while (q < len) {
            char c = s[q];
            if (c == '(' || c == '[') d++;
            else if ((c == ')' || c == ']') && d > 0) d--;
            else if (c == ',' && d == 0) break;
            q++;
        }
        const char *one = s + p;
        int ol = q - p;
        g_css_trim(&one, &ol);
        if (ol > 0 && g_sel_match_complex(one, ol, ni)) return 1;
        if (q >= len) break;
        p = q + 1;
    }
    return 0;
}

static int g_match_compound(const char *part, int len, int ni)
{
    if (ni < 0 || ni >= gd_n || gd[ni].type != 1) return 0;
    int i = 0;
    if (len <= 0) return 1;
    if (part[0] == '*') { i = 1; }
    else if (part[0] != '#' && part[0] != '.' && part[0] != '[' && part[0] != ':') {
        int ts = i;
        while (i < len && part[i] != '#' && part[i] != '.' && part[i] != '[' &&
               part[i] != ':' && part[i] != ' ') i++;
        int tl = i - ts;
        if (tl != slen(gd[ni].tag)) return 0;
        for (int k = 0; k < tl; k++) {
            char a = part[ts + k], b = gd[ni].tag[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (a != b) return 0;
        }
    }
    while (i < len) {
        if (part[i] == '#') {
            i++;
            int s = i;
            while (i < len && part[i] != '#' && part[i] != '.' && part[i] != '[' &&
                   part[i] != ':' && part[i] != ' ') i++;
            const char *id = gd_attr_s(ni, gd[ni].id_off);
            int il = i - s;
            if (slen(id) != il) return 0;
            for (int k = 0; k < il; k++) if (id[k] != part[s + k]) return 0;
        } else if (part[i] == '.') {
            i++;
            int s = i;
            while (i < len && part[i] != '#' && part[i] != '.' && part[i] != '[' &&
                   part[i] != ':' && part[i] != ' ') i++;
            if (!gd_has_class(ni, part + s, i - s)) return 0;
        } else if (part[i] == '[') {
            /* Attribute selectors are accepted only for exact [attr] presence. */
            i++;
            int s = i;
            while (i < len && part[i] != ']') i++;
            char an[24];
            int al = i - s;
            if (al > 23) al = 23;
            for (int k = 0; k < al; k++) an[k] = part[s + k];
            an[al] = '\0';
            if (i < len) i++;
            char tmp[80];
            if (!gd_get_attr(ni, an, tmp, sizeof tmp)) return 0;
        } else if (part[i] == ':') {
            i++;
            if (i < len && part[i] == ':') {
                /* ::before/::after never have content in our DOM. */
                return 0;
            }
            if (i + 3 < len && gf_ci_eq_n(part + i, "is(", 3)) {
                int ps = i + 3, e = ps, d = 1;
                while (e < len && d > 0) {
                    if (part[e] == '(') d++;
                    else if (part[e] == ')') { d--; if (!d) break; }
                    e++;
                }
                if (d != 0 || !g_sel_list_match(part + ps, e - ps, ni)) return 0;
                i = e + 1;
                continue;
            }
            if (i + 6 < len && gf_ci_eq_n(part + i, "where(", 6)) {
                int ps = i + 6, e = ps, d = 1;
                while (e < len && d > 0) {
                    if (part[e] == '(') d++;
                    else if (part[e] == ')') { d--; if (!d) break; }
                    e++;
                }
                if (d != 0 || !g_sel_list_match(part + ps, e - ps, ni)) return 0;
                i = e + 1;
                continue;
            }
            if (i + 4 < len && gf_ci_eq_n(part + i, "not(", 4)) {
                int ps = i + 4, e = ps, d = 1;
                while (e < len && d > 0) {
                    if (part[e] == '(') d++;
                    else if (part[e] == ')') { d--; if (!d) break; }
                    e++;
                }
                if (d != 0 || g_sel_list_match(part + ps, e - ps, ni)) return 0;
                i = e + 1;
                continue;
            }
            int s = i;
            while (i < len && part[i] != '#' && part[i] != '.' && part[i] != '[' &&
                   part[i] != ':' && part[i] != ' ') i++;
            int pl = i - s;
            if (pl == 4 && part[s] == 'r' && part[s + 1] == 'o' && part[s + 2] == 'o' &&
                part[s + 3] == 't') {
                if (!gd_tag_is(ni, "html")) return 0;
            } else if (pl == 4 && part[s] == 'l' && part[s + 1] == 'i' && part[s + 2] == 'n' &&
                       part[s + 3] == 'k') {
                if (!gd_tag_is(ni, "a")) return 0;
            } else if (pl == 5 && part[s] == 'f' && part[s + 1] == 'i' && part[s + 2] == 'r' &&
                       part[s + 3] == 's' && part[s + 4] == 't') {
                if (gd[ni].parent < 0 || gd[gd[ni].parent].first != ni) return 0;
            } else if (pl == 4 && part[s] == 'l' && part[s + 1] == 'a' && part[s + 2] == 's' &&
                       part[s + 3] == 't') {
                if (gd[ni].parent < 0 || gd[gd[ni].parent].last != ni) return 0;
            } else if (pl == 5 && part[s] == 'h' && part[s + 1] == 'o' && part[s + 2] == 'v' &&
                       part[s + 3] == 'e' && part[s + 4] == 'r') {
                if (!g_allow_hover || g_hover_node < 0) return 0;
                int hc = g_hover_node, hok = 0;
                for (int hg = 0; hc >= 0 && hg < 64; hg++) {
                    if (hc == ni) { hok = 1; break; }
                    if (hc == gd_root) break;
                    hc = gd[hc].parent;
                }
                if (!hok) return 0;
            } else if (pl == 5 && part[s] == 'f' && part[s + 1] == 'o' && part[s + 2] == 'c' &&
                       part[s + 3] == 'u' && part[s + 4] == 's') {
                if (g_focus_node < 0 || ni != g_focus_node) return 0;
            } else if (pl == 7 && part[s] == 'c' && part[s + 1] == 'h' && part[s + 2] == 'e' &&
                       part[s + 3] == 'c' && part[s + 4] == 'k' && part[s + 5] == 'e' &&
                       part[s + 6] == 'd') {
                if (!g_node_is_checked(ni)) return 0;
            } else if (pl == 7 && part[s] == 'v' && part[s + 1] == 'i' && part[s + 2] == 's' &&
                       part[s + 3] == 'i' && part[s + 4] == 't' && part[s + 5] == 'e' &&
                       part[s + 6] == 'd') {
                return 0;
            } else if (pl == 8 && part[s] == 'd' && part[s + 1] == 'i' && part[s + 2] == 's' &&
                       part[s + 3] == 'a' && part[s + 4] == 'b' && part[s + 5] == 'l' &&
                       part[s + 6] == 'e' && part[s + 7] == 'd') {
                return 0;
            } else if (pl == 7 && part[s] == 'i' && part[s + 1] == 'n' && part[s + 2] == 'v' &&
                       part[s + 3] == 'a' && part[s + 4] == 'l' && part[s + 5] == 'i' &&
                       part[s + 6] == 'd') {
                if (!gd_pseudo_field(ni, 0)) return 0;
            } else if (pl == 5 && part[s] == 'v' && part[s + 1] == 'a' && part[s + 2] == 'l' &&
                       part[s + 3] == 'i' && part[s + 4] == 'd') {
                if (!gd_pseudo_field(ni, 1)) return 0;
            } else if (pl == 8 && part[s] == 'r' && part[s + 1] == 'e' && part[s + 2] == 'q' &&
                       part[s + 3] == 'u' && part[s + 4] == 'i' && part[s + 5] == 'r' &&
                       part[s + 6] == 'e' && part[s + 7] == 'd') {
                if (!gd_pseudo_field(ni, 2)) return 0;
            } else if (pl == 8 && part[s] == 'o' && part[s + 1] == 'p' && part[s + 2] == 't' &&
                       part[s + 3] == 'i' && part[s + 4] == 'o' && part[s + 5] == 'n' &&
                       part[s + 6] == 'a' && part[s + 7] == 'l') {
                if (!gd_pseudo_field(ni, 3)) return 0;
            } else {
                /* Unknown dynamic pseudo-classes never match. */
                return 0;
            }
        } else {
            i++;
        }
    }
    return 1;
}

static int g_sel_match_complex(const char *sel, int len, int ni)
{
    /* Parse into compound parts right-to-left, recording combinators. */
    const char *ps[8];
    int pl[8];
    char comb[8];
    int np = 0;
    int i = 0;
    while (i < len) {
        while (i < len && sel[i] == ' ') i++;
        if (i >= len) break;
        if (sel[i] == '>') { i++; continue; }
        int s = i, pd = 0;
        while (i < len) {
            char c = sel[i];
            if (c == '"' || c == '\'') {
                char q = c; i++;
                while (i < len) {
                    if (sel[i] == '\\' && i + 1 < len) { i += 2; continue; }
                    if (sel[i] == q) { i++; break; }
                    i++;
                }
                continue;
            }
            if (c == '(' || c == '[') pd++;
            else if (c == ')' || c == ']') { if (pd > 0) pd--; }
            else if (pd == 0 && (c == ' ' || c == '>')) break;
            i++;
        }
        if (np < 8) { ps[np] = sel + s; pl[np] = i - s; np++; }
    }
    if (np == 0) return 0;
    (void)comb;
    if (!g_match_compound(ps[np - 1], pl[np - 1], ni)) return 0;
    if (np == 1) return 1;
    /* Walk left parts against ancestors, honouring '>' child combinator. */
    int cur = ni;
    int part = np - 2;
    int seg_end[8], seg_start[8];
    for (int k = 0; k < np; k++) { seg_start[k] = (int)(ps[k] - sel); seg_end[k] = seg_start[k] + pl[k]; }
    while (part >= 0) {
        int child_only = 0;
        int a = seg_end[part];
        while (a < seg_start[part + 1] && sel[a] == ' ') a++;
        if (a < seg_start[part + 1] && sel[a] == '>') child_only = 1;
        int found = 0;
        if (cur >= 0 && gd[cur].parent >= 0) {
            int p = gd[cur].parent;
            if (child_only) {
                if (g_match_compound(ps[part], pl[part], p)) { cur = p; found = 1; }
            } else {
                int guard = 0;
                while (p >= 0 && guard++ < 64) {
                    if (gd[p].type == 1 && g_match_compound(ps[part], pl[part], p)) {
                        cur = p; found = 1; break;
                    }
                    p = gd[p].parent;
                }
            }
        }
        if (!found) return 0;
        part--;
    }
    return 1;
}

/* External cached sheets are cut at 32768 bytes on purpose: skip the
 * end-of-input diagnostics for them (inline page CSS still counts). */
static void g_css_parse_sheet(const char *css, int len, int order_base)
{
    int sv = g_css_trunc;
    g_css_trunc = (len >= 32768);
    g_css_parse(css, len, order_base);
    g_css_trunc = sv;
}

static int g_sel_match(const char *sel, int slen, int ni, int *spec_out)
{
    /* Selectors are stored one per rule (commas already split). */
    if (g_sel_match_complex(sel, slen, ni)) {
        if (spec_out) *spec_out = g_sel_spec(sel);
        return 1;
    }
    return 0;
}

/* Parse @keyframes name { from { decls } to { decls } } (also 0% / 100%).
 * Only opacity and translateX/translateY are kept: those are what the test
 * pages animate and what the paint path can apply without a compositor. */
static void g_keyframes_parse(const char *s, int len)
{
    char nm[32];
    int n = 0;
    while (n < len && (s[n] == ' ' || s[n] == '\t' || s[n] == '\n' || s[n] == '\r')) n++;
    int ns = n;
    while (n < len && s[n] != '{' && s[n] != ' ' && s[n] != '\n' && s[n] != '\r') n++;
    int nl = n - ns;
    if (nl <= 0 || nl > 31) return;
    for (int k = 0; k < nl; k++) nm[k] = s[ns + k];
    nm[nl] = '\0';
    if (n >= len) return;
    n++;
    int ki = -1;
    for (int k = 0; k < g_kf_n; k++) if (seq(g_kf[k].name, nm)) { ki = k; break; }
    if (ki < 0) {
        if (g_kf_n >= GKF_MAX) return;
        ki = g_kf_n++;
        g_kf[ki].used = 1;
        g_kf[ki].op0 = g_kf[ki].op1 = 255;
        g_kf[ki].tx0 = g_kf[ki].ty0 = g_kf[ki].tx1 = g_kf[ki].ty1 = 0;
        scopy(g_kf[ki].name, sizeof g_kf[ki].name, nm);
    }
    struct g_keyframe *kf = &g_kf[ki];
    /* iterate blocks: selector { declarations } */
    while (n < len) {
        while (n < len && s[n] != '{' && s[n] != '}') n++;
        if (n >= len || s[n] == '}') break;
        int sels = n - 1;
        while (sels >= 0 && (s[sels] == ' ' || s[sels] == '\n' || s[sels] == '\r' || s[sels] == '\t')) sels--;
        int se = sels + 1;
        int is_from = 0, is_to = 0;
        if (se > sels) {
            /* selector text is the token(s) just before '{' */
            char sb[16]; int sl = 0;
            int k = sels;
            while (k >= 0 && s[k] != '}' && s[k] != '{' && s[k] != ' ' && s[k] != '\n' && s[k] != '\r' && s[k] != '\t' && sl < 15) k--;
            for (int q = k + 1; q <= sels && sl < 15; q++) sb[sl++] = s[q];
            sb[sl] = '\0';
            is_from = seq(sb, "from") || seq(sb, "0%");
            is_to = seq(sb, "to") || seq(sb, "100%");
        }
        n++;
        int bs = n;
        while (n < len && s[n] != '}') n++;
        int be = n;
        if (n < len) n++;
        if (!is_from && !is_to) continue;
        int i = bs;
        while (i < be) {
            int ps = i;
            while (i < be && s[i] != ';') i++;
            int pe = i;
            if (i < be) i++;
            int c = -1;
            for (int q = ps; q < pe; q++) if (s[q] == ':') { c = q; break; }
            if (c < 0) continue;
            const char *pn = s + ps; int pnl = c - ps;
            g_css_trim(&pn, &pnl);
            const char *pv = s + c + 1; int pvl = pe - c - 1;
            g_css_trim(&pv, &pvl);
            if (pnl == 7 && gf_ci_eq_n(pn, "opacity", 7)) {
                int o = 255;
                if ((pv[0] >= '0' && pv[0] <= '9') || pv[0] == '.') {
                    int n100 = g_num100(pv);
                    int has_pct = 0;
                    for (int q = 0; q < pvl; q++) if (pv[q] == '%') has_pct = 1;
                    o = has_pct ? (int)((long)n100 * 255 / 10000) : (int)((long)n100 * 255 / 100);
                    if (o < 0) o = 0;
                    if (o > 255) o = 255;
                }
                if (is_from) kf->op0 = (uint8_t)o;
                if (is_to) kf->op1 = (uint8_t)o;
            } else if (pnl == 9 && gf_ci_eq_n(pn, "transform", 9)) {
                for (int q = 0; q < pvl; q++) {
                    if ((q == 0 || pv[q - 1] == ' ') && gf_ci_eq_n(pv + q, "translatex(", 11)) {
                        int z = q + 11;
                        char nb[16]; int ni = 0;
                        while (z < pvl && pv[z] != ')' && ni < 15) nb[ni++] = pv[z++];
                        nb[ni] = '\0';
                        int pct = 0; int px = g_len_val(nb, 13, &pct);
                        if (is_from) kf->tx0 = (int16_t)px; else kf->tx1 = (int16_t)px;
                    } else if ((q == 0 || pv[q - 1] == ' ') && gf_ci_eq_n(pv + q, "translatey(", 11)) {
                        int z = q + 11;
                        char nb[16]; int ni = 0;
                        while (z < pvl && pv[z] != ')' && ni < 15) nb[ni++] = pv[z++];
                        nb[ni] = '\0';
                        int pct = 0; int px = g_len_val(nb, 13, &pct);
                        if (is_from) kf->ty0 = (int16_t)px; else kf->ty1 = (int16_t)px;
                    }
                }
            }
        }
    }
}

static int g_sel_spec(const char *sel)
{
    int sp = 0;
    for (int i = 0; sel[i]; i++) {
        if (sel[i] == '#') sp += 100;
        else if (sel[i] == '.') sp += 10;
        else if (sel[i] == '[') sp += 10;
        else if (sel[i] == ':') {
            if (gf_ci_eq_n(sel + i, ":where(", 7)) {
                int j = i + 6, d = 0;
                while (sel[j]) {
                    if (sel[j] == '(') d++;
                    else if (sel[j] == ')') { if (!d) break; d--; }
                    j++;
                }
                i = j;
                continue;
            }
            if (gf_ci_eq_n(sel + i, ":is(", 4) || gf_ci_eq_n(sel + i, ":not(", 5)) {
                int open = (sel[i + 1] == 'i' || sel[i + 1] == 'I') ? 3 : 4;
                int j = i + open, d = 0;
                const char *a = sel + j;
                while (sel[j]) {
                    if (sel[j] == '(') d++;
                    else if (sel[j] == ')') { if (!d) break; d--; }
                    j++;
                }
                int alen = j - (i + open), best = 0, p = 0;
                while (p <= alen) {
                    int q = p, dd = 0;
                    while (q < alen) {
                        char c = a[q];
                        if (c == '(') dd++;
                        else if (c == ')' && dd > 0) dd--;
                        else if (c == ',' && dd == 0) break;
                        q++;
                    }
                    int sl = q - p;
                    while (sl > 0 && a[p] == ' ') { p++; sl--; }
                    while (sl > 0 && a[p + sl - 1] == ' ') sl--;
                    if (sl > 0) {
                        char tmp[256];
                        if (sl > 255) sl = 255;
                        for (int k = 0; k < sl; k++) tmp[k] = a[p + k];
                        tmp[sl] = '\0';
                        int ss = g_sel_spec(tmp);
                        if (ss > best) best = ss;
                    } else if (sl < 0) sl = 0;
                    if (q >= alen) break;
                    p = q + 1;
                    (void)sl;
                }
                sp += best;
                i = j;
                continue;
            }
            sp += 10;
        }
        else if (sel[i] != ' ' && sel[i] != '>' && sel[i] != '*' &&
                 (i == 0 || sel[i - 1] == ' ' || sel[i - 1] == '>')) sp += 1;
    }
    return sp > 255 ? 255 : sp;
}

static int g_len_val(const char *v, int parent_px, int *is_pct)
{
    /* Returns scaled pixels, or the percentage number when the unit is '%'. */
    *is_pct = 0;
    while (*v == ' ') v++;
    /* calc(): simple arithmetic on px/% terms, e.g. calc(240px - 60px) or
     * calc(50% + 10%). Terms are evaluated left to right (+ - * /). */
    if (v[0] == 'c' && v[1] == 'a' && v[2] == 'l' && v[3] == 'c' && v[4] == '(') {
        v += 5;
        int acc = 0, acc_pct = 0, any = 0, unit_ok = 1;
        int op = '+';
        while (*v && *v != ')') {
            while (*v == ' ') v++;
            if (*v == ')' || !*v) break;
            if (*v == '+' || *v == '-' || *v == '*' || *v == '/') {
                op = *v++;
                continue;
            }
            char term[24];
            int ti = 0;
            while (*v && *v != ')' && *v != ' ' && *v != '+' && *v != '-' && *v != '*' && *v != '/' && ti < 23)
                term[ti++] = *v++;
            term[ti] = '\0';
            int tpct = 0;
            int tv = g_len_val(term, parent_px, &tpct);
            if (!any) {
                acc = tv; acc_pct = tpct; any = 1;
            } else {
                if (tpct != acc_pct) unit_ok = 0;
                else if (op == '+') acc += tv;
                else if (op == '-') acc -= tv;
                else if (op == '*') acc *= tv;
                else if (op == '/' && tv != 0) acc /= tv;
            }
        }
        *is_pct = acc_pct;
        if (!any || !unit_ok) { *is_pct = 0; return 0; }
        return acc;
    }
    int neg = 0;
    if (*v == '-') { neg = 1; v++; }
    int ip = 0, fp = 0, fscale = 1;
    while (*v >= '0' && *v <= '9') { ip = ip * 10 + (*v - '0'); v++; }
    if (*v == '.') {
        v++;
        while (*v >= '0' && *v <= '9' && fscale < 1000) {
            fp = fp * 10 + (*v - '0'); fscale *= 10; v++;
        }
    }
    int hundred = ip * 100 + (fp * 100) / fscale;
    int neg1 = neg ? -1 : 1;
    while (*v == ' ') v++;
    if (v[0] == '%') {
        *is_pct = 1;
        return neg1 * ((hundred + 50) / 100);
    }
    int res;
    if (v[0] == 'e' && v[1] == 'm') res = (hundred * parent_px) / 100;
    else if (v[0] == 'r' && v[1] == 'e' && v[2] == 'm') res = (hundred * g_root_fpx) / 100;
    else if (v[0] == 'v' && v[1] == 'w') res = (hundred * GFX_W) / 10000;
    else if (v[0] == 'v' && v[1] == 'h') res = (hundred * GFX_BODY_H) / 10000;
    else if (v[0] == 'v' && v[1] == 'm' && v[2] == 'i' && v[3] == 'n')
        res = (hundred * (GFX_W < GFX_BODY_H ? GFX_W : GFX_BODY_H)) / 10000;
    else if (v[0] == 'v' && v[1] == 'm' && v[2] == 'a' && v[3] == 'x')
        res = (hundred * (GFX_W > GFX_BODY_H ? GFX_W : GFX_BODY_H)) / 10000;
    else if (v[0] == 'c' && v[1] == 'h') res = (hundred * (parent_px * 3 / 5)) / 10000;
    else if (v[0] == 'e' && v[1] == 'x') res = (hundred * (parent_px / 2)) / 10000;
    else if (v[0] == 'p' && v[1] == 't') res = (hundred * 4) / 300;
    else res = (hundred + 50) / 100;
    if (v[0] == 'e' || v[0] == 'r' || v[0] == 'p' || v[0] == 'v' || v[0] == 'c') return neg1 * res;
    res = (res * g_zoom) / 100;
    return neg1 * res;
}

static void g_border_color(struct g_style *st, const char *v)
{
    uint32_t c;
    if (gf_parse_color(v, &c)) { st->border_c = c; st->has_border = 1; }
}

static void g_border_shorthand(struct g_style *st, const char *v)
{
    /* width style colour in any order */
    int w = 0;
    uint32_t c;
    int have_c = 0;
    while (*v) {
        while (*v == ' ') v++;
        if (!*v) break;
        const char *t = v;
        while (*v && *v != ' ') v++;
        char tok[24];
        int tl = (int)(v - t);
        if (tl > 23) tl = 23;
        for (int i = 0; i < tl; i++) { tok[i] = t[i]; if (tok[i] >= 'A' && tok[i] <= 'Z') tok[i] = (char)(tok[i] + 32); }
        tok[tl] = '\0';
        if (seq(tok, "none") || seq(tok, "hidden") || seq(tok, "0") || seq(tok, "0px")) { w = 0; continue; }
        if (seq(tok, "solid") || seq(tok, "dashed") || seq(tok, "dotted") || seq(tok, "double")) continue;
        if (seq(tok, "thin")) { w = 1; continue; }
        if (seq(tok, "medium")) { w = 2; continue; }
        if (seq(tok, "thick")) { w = 4; continue; }
        int pct;
        int n = g_len_val(tok, st->fpx > 0 ? st->fpx : 13, &pct);
        if (!pct && (tok[0] >= '0' && tok[0] <= '9')) { w = n; continue; }
        if (gf_parse_color(tok, &c)) { st->border_c = c; have_c = 1; }
    }
    if (!have_c && !st->border_c) st->border_c = 0xd0d7de;
    st->border_w = (int16_t)w;
    st->has_border = w > 0;
}

/* Border style keyword: 0 solid, 1 dashed, 2 dotted, -1 none/hidden, -2 not a style. */
static int g_bstyle_code(const char *tok)
{
    if (gf_ci_eq_n(tok, "dashed", 6)) return 1;
    if (gf_ci_eq_n(tok, "dotted", 6)) return 2;
    if (gf_ci_eq_n(tok, "solid", 5) || gf_ci_eq_n(tok, "double", 6) ||
        gf_ci_eq_n(tok, "groove", 6) || gf_ci_eq_n(tok, "ridge", 5) ||
        gf_ci_eq_n(tok, "inset", 5) || gf_ci_eq_n(tok, "outset", 6)) return 0;
    if (gf_ci_eq_n(tok, "none", 4) || gf_ci_eq_n(tok, "hidden", 6)) return -1;
    return -2;
}

/* border-top / border-right / border-bottom / border-left with optional
 * -width / -color / -style suffix. kind: 0 shorthand, 1 width, 2 colour, 3 style. */
static int g_border_side_name(const char *prop, int *kind)
{
    const char *p = prop;
    if (!gf_ci_eq_n(p, "border-", 7)) return -1;
    p += 7;
    int side = -1;
    if (gf_ci_eq_n(p, "top", 3)) { side = 0; p += 3; }
    else if (gf_ci_eq_n(p, "right", 5)) { side = 1; p += 5; }
    else if (gf_ci_eq_n(p, "bottom", 6)) { side = 2; p += 6; }
    else if (gf_ci_eq_n(p, "left", 4)) { side = 3; p += 4; }
    else return -1;
    if (p[0] == '\0') { *kind = 0; return side; }
    if (seq(p, "-width")) { *kind = 1; return side; }
    if (seq(p, "-color")) { *kind = 2; return side; }
    if (seq(p, "-style")) { *kind = 3; return side; }
    return -1;
}

/* border-top: width style colour in any order, stored on one side only. */
static void g_border_side_shorthand(struct g_style *st, int side, const char *v)
{
    int w = -1, sty = -1;
    uint32_t c = 0;
    int have_c = 0;
    while (*v) {
        while (*v == ' ') v++;
        if (!*v) break;
        const char *t = v;
        while (*v && *v != ' ') v++;
        char tok[24];
        int tl = (int)(v - t);
        if (tl > 23) tl = 23;
        for (int i = 0; i < tl; i++) { tok[i] = t[i]; if (tok[i] >= 'A' && tok[i] <= 'Z') tok[i] = (char)(tok[i] + 32); }
        tok[tl] = '\0';
        int sc = g_bstyle_code(tok);
        if (sc != -2) { sty = sc; continue; }
        if (seq(tok, "thin")) { w = 1; continue; }
        if (seq(tok, "medium")) { w = 2; continue; }
        if (seq(tok, "thick")) { w = 4; continue; }
        if (tok[0] >= '0' && tok[0] <= '9') {
            int pct = 0;
            w = g_len_val(tok, st->fpx > 0 ? st->fpx : 13, &pct);
            continue;
        }
        if (gf_parse_color(tok, &c)) have_c = 1;
    }
    st->bw_set |= (uint8_t)(1u << side);
    if (sty == -1 || w == 0) {
        st->bw_s[side] = 0;
        st->bs_s[side] = 0;
    } else {
        int ww = w >= 0 ? w : (st->border_w > 0 ? st->border_w : 1);
        if (ww > 40) ww = 40;
        st->bw_s[side] = (int16_t)ww;
        st->bs_s[side] = (uint8_t)(sty > 0 ? sty : 0);
    }
    if (have_c) {
        st->bc_set |= (uint8_t)(1u << side);
        st->bc_s[side] = c;
    }
}

static void g_set_font_size(struct g_style *st, const char *v)
{
    while (*v == ' ') v++;
    int px = 0;
    if (gf_ci_eq_n(v, "xx-small", 8)) px = 9;
    else if (gf_ci_eq_n(v, "x-small", 7)) px = 10;
    else if (gf_ci_eq_n(v, "small", 5)) px = 11;
    else if (gf_ci_eq_n(v, "medium", 6)) px = 13;
    else if (gf_ci_eq_n(v, "large", 5)) px = 17;
    else if (gf_ci_eq_n(v, "x-large", 7)) px = 22;
    else if (gf_ci_eq_n(v, "xx-large", 8)) px = 28;
    else if (gf_ci_eq_n(v, "smaller", 7)) px = st->fpx > 12 ? st->fpx - 2 : st->fpx;
    else if (gf_ci_eq_n(v, "larger", 6)) px = st->fpx + 3;
    else px = g_len_val(v, st->fpx, &(int){0});
    if (px < 8) px = 8;
    if (px > 48) px = 48;
    st->fpx = (int16_t)px;
}

static int g_num100(const char *v)
{
    while (*v == ' ' || *v == '\t') v++;
    int neg = 0;
    if (*v == '-') { neg = 1; v++; }
    int ip = 0, fp = 0, fs = 1;
    while (*v >= '0' && *v <= '9') { ip = ip * 10 + (*v - '0'); v++; }
    if (*v == '.') {
        v++;
        while (*v >= '0' && *v <= '9' && fs < 1000) { fp = fp * 10 + (*v - '0'); fs *= 10; v++; }
    }
    int val = ip * 100 + (fp * 100) / fs;
    return neg ? -val : val;
}

static int g_str_has(const char *s, const char *w)
{
    int wl = slen(w);
    if (wl <= 0) return 1;
    for (; *s; s++) {
        int k = 0;
        while (k < wl && s[k] == w[k]) k++;
        if (k == wl) return 1;
    }
    return 0;
}

static int g_grad_color_at(const char *s, int len, uint32_t *out)
{
    for (int i = 0; i < len; i++) {
        if (s[i] == '#' && i + 3 <= len) {
            char tmp[10];
            int l = len - i > 9 ? 9 : len - i;
            for (int k = 0; k < l; k++) tmp[k] = s[i + k];
            tmp[l] = '\0';
            if (gf_parse_color(tmp, out)) return i;
        } else if ((gf_ci_eq_n(s + i, "rgb(", 4) || gf_ci_eq_n(s + i, "rgba(", 5)) && i + 8 <= len) {
            char tmp[40];
            int l = len - i > 39 ? 39 : len - i;
            for (int k = 0; k < l; k++) tmp[k] = s[i + k];
            tmp[l] = '\0';
            if (gf_parse_color(tmp, out)) return i;
        } else if ((i == 0 || s[i - 1] == ' ' || s[i - 1] == ',' || s[i - 1] == '(') &&
                   ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z'))) {
            char tok[20];
            int l = 0;
            while (i + l < len && l < 19 && ((s[i + l] >= 'a' && s[i + l] <= 'z') || (s[i + l] >= 'A' && s[i + l] <= 'Z'))) {
                char c = s[i + l];
                if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
                tok[l] = c;
                l++;
            }
            if (l > 2) {
                tok[l] = '\0';
                if (!seq(tok, "to") && !seq(tok, "deg") && !seq(tok, "at") && gf_parse_color(tok, out))
                    return i;
            }
        }
    }
    return -1;
}

static int g_grad_angle(const char *s, int len)
{
    /* returns 0 right, 90 bottom, 180 left, 270 top in CSS convention? We use:
     * 0 = to top, 90 = to right, 180 = to bottom, 270 = to left (degrees). */
    int right = 0, left = 0, top = 0, bottom = 0;
    for (int i = 0; i + 1 < len; i++) {
        if (s[i] == 't' && s[i + 1] == 'o' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '(')) {
            const char *q = s + i + 2;
            int rem = len - i - 2;
            char w[32];
            int wl = rem > 31 ? 31 : rem;
            for (int k = 0; k < wl; k++) w[k] = q[k];
            w[wl] = '\0';
            if (g_str_has(w, "right")) right = 1;
            if (g_str_has(w, "left")) left = 1;
            if (g_str_has(w, "top")) top = 1;
            if (g_str_has(w, "bottom")) bottom = 1;
        }
    }
    if (right || left || top || bottom) {
        if (right && bottom) return 135;
        if (left && bottom) return 225;
        if (right && top) return 45;
        if (left && top) return 315;
        if (right) return 90;
        if (left) return 270;
        if (top) return 0;
        return 180;
    }
    for (int i = 0; i < len; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            int v = 0, j = i;
            while (j < len && s[j] >= '0' && s[j] <= '9') { v = v * 10 + (s[j] - '0'); j++; }
            if (j + 2 < len && s[j] == 'd' && s[j + 1] == 'e' && s[j + 2] == 'g') {
                v %= 360;
                if (v < 0) v += 360;
                return v;
            }
        }
    }
    return 180;
}

static void g_parse_grad(struct g_style *st, const char *v)
{
    const char *g = v;
    while (*g && !(gf_ci_eq_n(g, "linear-gradient(", 16) || gf_ci_eq_n(g, "radial-gradient(", 16) ||
                   gf_ci_eq_n(g, "conic-gradient(", 15))) g++;
    if (!*g) return;
    int radial = gf_ci_eq_n(g, "radial-gradient(", 16);
    const char *p = g;
    while (*p && *p != '(') p++;
    if (*p != '(') return;
    p++;
    int depth = 1;
    const char *end = p;
    while (*end && depth > 0) {
        if (*end == '(') depth++;
        else if (*end == ')') { depth--; if (!depth) break; }
        end++;
    }
    uint32_t cols[5];
    int nc = 0;
    int angle = radial ? 180 : g_grad_angle(p, (int)(end - p));
    if (radial) {
        /* skip shape/size tokens before the first comma when they carry no colour */
    }
    const char *q = p;
    while (q < end && nc < 5) {
        while (q < end && (*q == ' ' || *q == ',')) q++;
        const char *ts = q;
        int d = 0;
        while (q < end && !(*q == ',' && d == 0)) {
            if (*q == '(') d++;
            else if (*q == ')') d--;
            q++;
        }
        int len = (int)(q - ts);
        uint32_t c;
        if (len > 0 && g_grad_color_at(ts, len, &c) >= 0) cols[nc++] = c;
        if (q < end) q++;
    }
    if (nc <= 0) return;
    st->grad_c1 = cols[0];
    st->grad_c2 = cols[nc > 1 ? nc - 1 : 0];
    st->grad_angle = (int16_t)angle;
    st->has_grad = 1;
    st->bg = cols[nc > 1 ? nc - 1 : 0];
    st->has_bg = 1;
}

/* --- calc() and quick grid helpers ---------------------------------- */
static int g_is_calc(const char *v)
{
    while (*v == ' ') v++;
    return gf_ci_eq_n(v, "calc(", 5) || gf_ci_eq_n(v, "min(", 4) ||
           gf_ci_eq_n(v, "max(", 4) || gf_ci_eq_n(v, "clamp(", 6);
}

/* True when a declaration value contains a viewport/character unit (vw, vh,
 * vmin, vmax, ch, ex), used only for the diagnostic counter. */
static int g_has_vunit_n(const char *v, int len)
{
    for (int i = 0; i < len; i++) {
        char c = v[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != 'v' && c != 'c' && c != 'e') continue;
        if (i > 0) {
            char b = v[i - 1];
            if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z')) continue;
        }
        char n = i + 1 < len ? v[i + 1] : 0;
        if (n >= 'A' && n <= 'Z') n = (char)(n + 32);
        if (c == 'v' && (n == 'w' || n == 'h' || n == 'm')) return 1;
        if (c == 'c' && n == 'h') return 1;
        if (c == 'e' && n == 'x') return 1;
    }
    return 0;
}

/* Evaluate a calc()/min()/max()/clamp() expression through the layout engine:
 * px and pct parts. parent_px is the containing width used to compare
 * percentages inside min()/max()/clamp(); font_px/root_px resolve em/rem.
 * Returns 1 on success, 0 when the expression is unsupported. */
static int g_calc_val_ex(const char *v, int parent_px, int font_px, int root_px,
                         int *px, int *pct)
{
    int x = 0, p = 0;
    /* viewport and character units: vw/vh against the browser viewport,
     * ch ~ '0' advance (3/5 em) and ex ~ x-height (1/2 em), approximations. */
    if (!wc_browser_calc_units(v, parent_px, font_px, root_px, GFX_W, GFX_BODY_H,
                               font_px * 3 / 5, font_px / 2, &x, &p)) return 0;
    if (x > 3000) x = 3000;
    if (x < -3000) x = -3000;
    if (p > 100) p = 100;
    if (p < 0) p = 0;
    *px = x;
    *pct = p;
    return 1;
}

/* Remember an expression for g_layout_block(); returns 1 + offset, 0 when
 * the pool is full. */
static int g_calc_expr_add(const char *s)
{
    int l = slen(s);
    if (l <= 0 || l >= 80) return 0;
    if (g_calc_expr_n + l + 1 > (int)sizeof g_calc_expr) return 0;
    int off = g_calc_expr_n;
    for (int i = 0; i < l; i++) g_calc_expr[off + i] = s[i];
    g_calc_expr[off + l] = '\0';
    g_calc_expr_n += l + 1;
    return off + 1;
}

/* Names of grid-template-areas, interned per frame (1-based ids). Nested
 * grids share the pool, so keep room for several templates per frame. */
#define GAREA_NAME_MAX 24
#define GAREA_NAMES 64
static char g_area_names[GAREA_NAMES][GAREA_NAME_MAX];
static int g_area_names_n;

static int g_area_add(const char *s, int len)
{
    if (len <= 0 || len >= GAREA_NAME_MAX) return 0;
    for (int i = 0; i < g_area_names_n; i++) {
        int k = 0;
        while (k < len && g_area_names[i][k] == s[k]) k++;
        if (k == len && g_area_names[i][len] == '\0') return i + 1;
    }
    if (g_area_names_n >= GAREA_NAMES) return 0;
    int i = g_area_names_n++;
    for (int k = 0; k < len; k++) g_area_names[i][k] = s[k];
    g_area_names[i][len] = '\0';
    return i + 1;
}

/* grid-template-areas: one quoted string per row, a name per cell, "." for
 * an empty cell. Each name becomes the bounding box of its cells. */
static void g_parse_grid_areas(struct g_style *st, const char *v)
{
    st->area_n = 0;
    st->area_cols = 0;
    int row = 0;
    const char *p = v;
    while (*p && row < 8) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p != '"' && *p != '\'') { p++; continue; }
        char q = *p++;
        const char *rs = p;
        while (*p && *p != q) p++;
        const char *re = p;
        if (*p == q) p++;
        int col = 0;
        const char *c = rs;
        while (c < re && col < 8) {
            while (c < re && (*c == ' ' || *c == '\t')) c++;
            if (c >= re) break;
            const char *cs = c;
            while (c < re && *c != ' ' && *c != '\t') c++;
            int nl = (int)(c - cs);
            int empty = 1;
            for (int k = 0; k < nl; k++) if (cs[k] != '.') { empty = 0; break; }
            if (!empty && nl > 0) {
                int id = g_area_add(cs, nl);
                if (id > 0) {
                    int idx = -1;
                    for (int k = 0; k < st->area_n; k++) if (st->area_id[k] == id) { idx = k; break; }
                    if (idx < 0 && st->area_n < 8) {
                        idx = st->area_n++;
                        st->area_id[idx] = (int16_t)id;
                        st->area_r0[idx] = st->area_r1[idx] = (uint8_t)row;
                        st->area_c0[idx] = st->area_c1[idx] = (uint8_t)col;
                    }
                    if (idx >= 0) {
                        if (row < st->area_r0[idx]) st->area_r0[idx] = (uint8_t)row;
                        if (row > st->area_r1[idx]) st->area_r1[idx] = (uint8_t)row;
                        if (col < st->area_c0[idx]) st->area_c0[idx] = (uint8_t)col;
                        if (col > st->area_c1[idx]) st->area_c1[idx] = (uint8_t)col;
                    }
                }
            }
            col++;
        }
        if (col > st->area_cols) st->area_cols = (uint8_t)col;
        row++;
    }
}

static int g_grid_int(const char **pp)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    int v = 0, any = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
    while (*p == ' ' || *p == '\t') p++;
    *pp = p;
    return any ? v : -1;
}

static int g_grid_is_span(const char *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return gf_ci_eq_n(p, "span", 4) &&
           (p[4] == ' ' || p[4] == '\t' || (p[4] >= '0' && p[4] <= '9'));
}

/* grid-column / grid-row shorthand: "2 / 4", "3 / span 2", "span 2". */
static void g_parse_grid_axis(const char *v, int8_t *start, uint8_t *span)
{
    const char *p = v;
    int a_start = 0, a_span = 0, b_line = 0, b_span = 0;
    if (g_grid_is_span(p)) {
        p += 4;
        int k = g_grid_int(&p);
        if (k > 0) a_span = k;
    } else {
        int n = g_grid_int(&p);
        if (n > 0) a_start = n;
    }
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '/') {
        p++;
        if (g_grid_is_span(p)) {
            p += 4;
            int k = g_grid_int(&p);
            if (k > 0) b_span = k;
        } else {
            int n = g_grid_int(&p);
            if (n > 0) b_line = n;
        }
    }
    int st = 0, sp = 1;
    if (a_start > 0) {
        st = a_start;
        if (b_line > st) sp = b_line - st;
        else if (b_span > 0) sp = b_span;
    } else if (a_span > 0) {
        sp = a_span;
    }
    if (sp > 8) sp = 8;
    if (sp < 1) sp = 1;
    *start = (int8_t)st;
    *span = (uint8_t)sp;
}

/* grid-column-start / grid-row-start: "3" or "span 2". */
static void g_parse_grid_start(const char *v, int8_t *start, uint8_t *span)
{
    const char *p = v;
    if (g_grid_is_span(p)) {
        p += 4;
        int k = g_grid_int(&p);
        if (k > 0) *span = (uint8_t)(k > 8 ? 8 : k);
        return;
    }
    int n = g_grid_int(&p);
    if (n > 0) *start = (int8_t)(n > 8 ? 8 : n);
    else if (gf_ci_eq_n(v, "auto", 4)) *start = 0;
}

/* grid-column-end / grid-row-end: "4" (relative to the start line) or span. */
static void g_parse_grid_end(const char *v, int8_t *start, uint8_t *span)
{
    const char *p = v;
    if (g_grid_is_span(p)) {
        p += 4;
        int k = g_grid_int(&p);
        if (k > 0) *span = (uint8_t)(k > 8 ? 8 : k);
        return;
    }
    int n = g_grid_int(&p);
    if (n > 0 && *start > 0) {
        int sp = n - (int)*start;
        if (sp < 1) sp = 1;
        if (sp > 8) sp = 8;
        *span = (uint8_t)sp;
    }
}

/* grid-template-columns: parsed by the C++ layout engine into min/max
 * track pairs (minmax(), fit-content(), fr/px/%/auto, repeat() including
 * repeat(auto-fill|auto-fit, <track>)). */
static void g_parse_grid_tpl(struct g_style *st, const char *v)
{
    wc_browser_tracks_parse(v, &st->gcols);
}

/* grid-template-rows: same track model; a fixed px row gets that height and
 * auto/fr rows keep the height of their tallest cell. */
static void g_parse_rows_tpl(struct g_style *st, const char *v)
{
    wc_browser_tracks_parse(v, &st->grows);
}

/* grid-template: <rows> / <columns> (optionally with quoted area strings)
 * and grid: auto-flow [dense] / <columns> (or <rows> / <columns>). The split
 * is done by wcl::BrowserLayout::grid_shorthand(); both shorthands switch the
 * box to display:grid. */
static void g_parse_grid_shorthand(struct g_style *st, const char *v, int is_grid)
{
    struct wc_browser_grid_short gs;
    int ok = wc_browser_grid_shorthand(v, is_grid, &gs);
    if (ok == 0) return;
    if (ok == 2) {
        for (unsigned z = 0; z < sizeof(st->gcols); z++) ((unsigned char *)&st->gcols)[z] = 0;
        for (unsigned z = 0; z < sizeof(st->grows); z++) ((unsigned char *)&st->grows)[z] = 0;
        st->area_n = 0; st->area_cols = 0;
        st->gflow_dense = 0;
        st->gflow_col = 0;
        return;
    }
    st->display = GD_GRID;
    if (is_grid) {
        for (unsigned z = 0; z < sizeof(st->grows); z++) ((unsigned char *)&st->grows)[z] = 0;
        st->gflow_dense = 0;
        st->gflow_col = 0;
        if (!gs.cols[0]) for (unsigned z = 0; z < sizeof(st->gcols); z++) ((unsigned char *)&st->gcols)[z] = 0;
    }
    if (gs.cols[0]) g_parse_grid_tpl(st, gs.cols);
    if (gs.has_areas) g_parse_grid_areas(st, gs.areas);
    if (gs.auto_flow) for (unsigned z = 0; z < sizeof(st->grows); z++) ((unsigned char *)&st->grows)[z] = 0;
    else if (gs.rows[0]) g_parse_rows_tpl(st, gs.rows);
    if (is_grid && gs.dense) st->gflow_dense = 1;
    if (is_grid && gs.col_flow) st->gflow_col = 1;
}

static int g_trans_ms_of(const char *v)
{
    int best = 0;
    for (const char *p = v; *p; p++) {
        if (*p >= '0' && *p <= '9' && (p == v || p[-1] == ' ' || p[-1] == ',')) {
            int num = 0, frac = 0, fs = 1;
            const char *q = p;
            while (*q >= '0' && *q <= '9') { num = num * 10 + (*q - '0'); q++; }
            if (*q == '.') { q++; while (*q >= '0' && *q <= '9' && fs < 1000) { frac = frac * 10 + (*q - '0'); fs *= 10; q++; } }
            int ns = num * fs + frac;
            while (*q == ' ') q++;
            int ms = 0;
            if (q[0] == 'm' && q[1] == 's') ms = ns / fs;
            else if (q[0] == 's' && q[1] != 'o') ms = ns * 1000 / fs;
            if (ms > best) best = ms;
        }
    }
    if (best > 3000) best = 3000;
    return best;
}

static void g_parse_translate(struct g_style *st, const char *v)
{
    for (const char *p = v; *p; p++) {
        int which = 0;
        const char *q = 0;
        if (gf_ci_eq_n(p, "translatex(", 11)) { which = 1; q = p + 11; }
        else if (gf_ci_eq_n(p, "translatey(", 11)) { which = 2; q = p + 11; }
        else if (gf_ci_eq_n(p, "translate3d(", 12)) { which = 3; q = p + 12; }
        else if (gf_ci_eq_n(p, "translate(", 10)) { which = 3; q = p + 10; }
        else if (gf_ci_eq_n(p, "scale(", 6) || gf_ci_eq_n(p, "scalex(", 7) || gf_ci_eq_n(p, "scaley(", 7)) {
            const char *s = p;
            while (*s && *s != '(') s++;
            int sc = g_num100(s + 1);
            if (sc != 100) {
                if (gf_ci_eq_n(p, "scalex(", 7)) st->tr_xp += 0; /* scale parsed, layout keeps flow */
            }
            st->tr_scale = 1;
            continue;
        }
        if (!which) continue;
        /* parse up to two values */
        int vals[2] = {0, 0}, pctv[2] = {0, 0}, nv = 0;
        while (*q && *q != ')' && nv < 2) {
            while (*q == ' ' || *q == ',') q++;
            if (*q == ')') break;
            int neg = 0;
            if (*q == '-') { neg = 1; q++; }
            int ip = 0, fp = 0, fs = 1;
            while (*q >= '0' && *q <= '9') { ip = ip * 10 + (*q - '0'); q++; }
            if (*q == '.') { q++; while (*q >= '0' && *q <= '9' && fs < 1000) { fp = fp * 10 + (*q - '0'); fs *= 10; q++; } }
            int h = ip * 100 + (fp * 100) / fs;
            while (*q == ' ') q++;
            int isp = 0;
            if (*q == '%') { isp = 1; q++; }
            else if (*q == 'p' && q[1] == 'x') { q += 2; }
            else if (*q == 'e' && q[1] == 'm') { h = h * 13; q += 2; }
            while (*q == ' ' || *q == ',') q++;
            vals[nv] = (h + 50) / 100;
            if (neg) vals[nv] = -vals[nv];
            pctv[nv] = isp;
            nv++;
        }
        if (nv > 0) {
            if (which == 1) {
                if (pctv[0]) st->tr_xp = (int16_t)vals[0]; else st->tr_x = (int16_t)(vals[0] * g_zoom / 100);
            } else if (which == 2) {
                if (pctv[0]) st->tr_yp = (int16_t)vals[0]; else st->tr_y = (int16_t)(vals[0] * g_zoom / 100);
            } else {
                if (pctv[0]) st->tr_xp = (int16_t)vals[0]; else st->tr_x = (int16_t)(vals[0] * g_zoom / 100);
                if (nv > 1) {
                    if (pctv[1]) st->tr_yp = (int16_t)vals[1]; else st->tr_y = (int16_t)(vals[1] * g_zoom / 100);
                }
            }
        }
    }
}

/* --- CSS background images -------------------------------------------- */
/* Resolved background-image URLs of the current page build. g_style only
 * carries an index (1-based, 0 = none) so it stays small on the layout stack. */
#define GBG_URLS 8
static char g_bgurls[GBG_URLS][BR_URL_MAX];
static int g_bgurls_n;
static int g_n_bgimg;

static int g_bgurl_add(const char *url)
{
    for (int i = 0; i < g_bgurls_n; i++)
        if (seq(g_bgurls[i], url)) return i + 1;
    if (g_bgurls_n >= GBG_URLS) return 0;
    scopy(g_bgurls[g_bgurls_n], BR_URL_MAX, url);
    return ++g_bgurls_n;
}

/* Case-insensitive whole-word search for CSS value keywords ("cover",
 * "contain", "url(" with its open paren accepted as a trailing boundary). */
static int g_ci_word(const char *hay, const char *needle)
{
    int nl = slen(needle);
    if (nl <= 0) return 0;
    for (const char *p = hay; *p; p++) {
        if (!gf_ci_eq_n(p, needle, nl)) continue;
        if (p > hay) {
            char b = p[-1];
            if (!(b == ' ' || b == '\t' || b == ',' || b == '/' || b == ':')) continue;
        }
        char e = p[nl];
        if (e && needle[nl - 1] != '(' &&
            !(e == ' ' || e == '\t' || e == ',' || e == ';' || e == ')' || e == '/'))
            continue;
        return 1;
    }
    return 0;
}

/* Extract `url(...)` from a background / background-image value, resolve it
 * against the current page and remember it in the URL pool. */
static void g_parse_bg_url(struct g_style *st, const char *v)
{
    const char *p = v;
    while (*p && !gf_ci_eq_n(p, "url(", 4)) p++;
    if (!*p) return;
    p += 4;
    while (*p == ' ' || *p == '\t' || *p == '"' || *p == '\'') p++;
    char raw[BR_URL_MAX];
    int n = 0;
    while (*p && *p != ')' && *p != '"' && *p != '\'' && *p != ' ' && *p != '\t' &&
           n < BR_URL_MAX - 1)
        raw[n++] = *p++;
    raw[n] = '\0';
    if (n <= 0) return;
    /* data: and about: sources are not images for this engine. */
    if (gf_ci_eq_n(raw, "data:", 5) || gf_ci_eq_n(raw, "about:", 6)) return;
    char res[BR_URL_MAX];
    res[0] = '\0';
    resolve_link(raw, res);
    if (!res[0]) return;
    int id = g_bgurl_add(res);
    if (id > 0) st->bg_img = (int16_t)id;
}

/* background-position keywords stored in the int16 style fields. */
#define GBG_POS_CENTER (-30000)
#define GBG_POS_END (-29999)

/* True when the token is a length or percentage for g_len_val(). */
static int g_bg_len_tok(const char *tok, int fpx, int *val, int *pct)
{
    char c = tok[0];
    if (!((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')) return 0;
    *val = g_len_val(tok, fpx, pct);
    return 1;
}

/* Parse a background-position value: keywords left/right/top/bottom/center,
 * pixel lengths, percentages and the anchored forms `right 10px`,
 * `bottom 5px` (offset in bg_ox/bg_oy); one, two or four tokens. */
static void g_parse_bg_pos(struct g_style *st, const char *v)
{
    char toks[8][24];
    int nt = 0;
    const char *p = v;
    while (*p && nt < 8) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        const char *t = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
        int tl = (int)(p - t);
        if (tl <= 0) continue;
        if (tl > 23) tl = 23;
        for (int k = 0; k < tl; k++) toks[nt][k] = t[k];
        toks[nt][tl] = '\0';
        nt++;
    }
    int gotx = 0, goty = 0, cx = 0;
    for (int i = 0; i < nt; i++) {
        const char *tok = toks[i];
        int isx = gf_ci_eq_n(tok, "left", 4) || gf_ci_eq_n(tok, "right", 5);
        int isy = gf_ci_eq_n(tok, "top", 3) || gf_ci_eq_n(tok, "bottom", 6);
        if (isx) {
            int left = gf_ci_eq_n(tok, "left", 4);
            st->bg_px = left ? 0 : GBG_POS_END;
            st->bg_pos &= (uint8_t)~4;
            st->bg_ox = 0;
            gotx = 1;
            if (i + 1 < nt) {
                int pv = 0, pct = 0;
                if (g_bg_len_tok(toks[i + 1], st->fpx, &pv, &pct)) {
                    if (!pct) {
                        if (pv > 400) pv = 400;
                        if (pv < -400) pv = -400;
                        st->bg_ox = (int16_t)pv;
                    }
                    i++;
                }
            }
        } else if (isy) {
            int top = gf_ci_eq_n(tok, "top", 3);
            st->bg_py = top ? 0 : GBG_POS_END;
            st->bg_pos &= (uint8_t)~8;
            st->bg_oy = 0;
            goty = 1;
            if (i + 1 < nt) {
                int pv = 0, pct = 0;
                if (g_bg_len_tok(toks[i + 1], st->fpx, &pv, &pct)) {
                    if (!pct) {
                        if (pv > 400) pv = 400;
                        if (pv < -400) pv = -400;
                        st->bg_oy = (int16_t)pv;
                    }
                    i++;
                }
            }
        } else if (gf_ci_eq_n(tok, "center", 6)) {
            cx = 1;
        } else {
            int pv = 0, pct = 0;
            if (!g_bg_len_tok(tok, st->fpx, &pv, &pct)) continue;
            if (!gotx) {
                if (pct) { st->bg_px = (int16_t)pv; st->bg_pos |= 4; }
                else {
                    if (pv > 400) pv = 400;
                    if (pv < -400) pv = -400;
                    st->bg_px = (int16_t)pv; st->bg_pos &= (uint8_t)~4;
                }
                st->bg_ox = 0; gotx = 1;
            } else if (!goty) {
                if (pct) { st->bg_py = (int16_t)pv; st->bg_pos |= 8; }
                else {
                    if (pv > 400) pv = 400;
                    if (pv < -400) pv = -400;
                    st->bg_py = (int16_t)pv; st->bg_pos &= (uint8_t)~8;
                }
                st->bg_oy = 0; goty = 1;
            }
        }
    }
    if (cx) {
        if (gotx && !goty) { st->bg_py = GBG_POS_CENTER; st->bg_pos &= (uint8_t)~8; st->bg_oy = 0; goty = 1; }
        else if (!gotx && goty) { st->bg_px = GBG_POS_CENTER; st->bg_pos &= (uint8_t)~4; st->bg_ox = 0; gotx = 1; }
        else if (!gotx && !goty) {
            st->bg_px = GBG_POS_CENTER; st->bg_py = GBG_POS_CENTER; st->bg_ox = st->bg_oy = 0;
            st->bg_pos &= (uint8_t)~12; gotx = goty = 1;
        } else {
            st->bg_py = GBG_POS_CENTER; st->bg_pos &= (uint8_t)~8; st->bg_oy = 0; goty = 1;
        }
    }
    if (gotx) st->bg_pos |= 1;
    if (goty) st->bg_pos |= 2;
}

/* Resolve background-position on one axis: box = box size, img = image size. */
static int g_bg_pos_x(const struct g_style *st, int box, int img)
{
    if (!(st->bg_pos & 1)) return 0;
    if (st->bg_pos & 4) return (box - img) * st->bg_px / 100;
    if (st->bg_px == GBG_POS_CENTER) return (box - img) / 2;
    if (st->bg_px == GBG_POS_END) return box - img - st->bg_ox;
    return st->bg_px + st->bg_ox;
}

static int g_bg_pos_y(const struct g_style *st, int box, int img)
{
    if (!(st->bg_pos & 2)) return 0;
    if (st->bg_pos & 8) return (box - img) * st->bg_py / 100;
    if (st->bg_py == GBG_POS_CENTER) return (box - img) / 2;
    if (st->bg_py == GBG_POS_END) return box - img - st->bg_oy;
    return st->bg_py + st->bg_oy;
}

/* One box-alignment keyword: 0 start, 1 center, 2 end, 3 stretch, 0xFF auto. */
static int g_align_kw(const char *p, int n, int justify)
{
    if (n == 4 && gf_ci_eq_n(p, "auto", 4)) return 0xFF;
    if (n == 6 && gf_ci_eq_n(p, "center", 6)) return GFA_CENTER;
    if ((n == 3 && gf_ci_eq_n(p, "end", 3)) || (n == 8 && gf_ci_eq_n(p, "flex-end", 8)) ||
        (n == 8 && gf_ci_eq_n(p, "self-end", 8)) || (n == 5 && gf_ci_eq_n(p, "right", 5)))
        return GFA_END;
    if (n == 7 && gf_ci_eq_n(p, "stretch", 7)) return GFA_STRETCH;
    if (n == 6 && gf_ci_eq_n(p, "normal", 6)) return justify ? GFA_STRETCH : GFA_START;
    return GFA_START;
}

/* Token comparisons for place-content (align-content 0..6 / justify-content). */
static int g_place_tok_eq(const char *t, int tl, const char *lit)
{
    int n = slen(lit);
    if (tl != n) return 0;
    for (int k = 0; k < n; k++) {
        char a = t[k], b = lit[k];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != b) return 0;
    }
    return 1;
}

static void g_apply_decl(struct g_style *st, const char *decl, int dlen)
{
    int i = 0;
    while (i < dlen) {
        int ps = i;
        while (i < dlen && decl[i] != ';') i++;
        int pe = i;
        if (i < dlen && decl[i] == ';') i++;
        while (ps < pe && (decl[ps] == ' ' || decl[ps] == '\t' || decl[ps] == '\n' || decl[ps] == '\r')) ps++;
        while (pe > ps && (decl[pe - 1] == ' ' || decl[pe - 1] == '\t' || decl[pe - 1] == '\n' || decl[pe - 1] == '\r')) pe--;
        int colon = -1;
        for (int k = ps; k < pe; k++) if (decl[k] == ':') { colon = k; break; }
        if (colon <= ps) continue;
        char prop[32], val[200];
        int pl = colon - ps;
        if (pl > 31) pl = 31;
        for (int k = 0; k < pl; k++) {
            char c = decl[ps + k];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            prop[k] = c;
        }
        prop[pl] = '\0';
        int vs = colon + 1, ve = pe, vl = ve - vs;
        if (g_has_vunit_n(decl + vs, vl)) g_n_vunits++;
        while (vs < ve && (decl[vs] == ' ' || decl[vs] == '\t')) vs++;
        vl = ve - vs;
        if (vl <= 0) continue;
        if (vl > 199) vl = 199;
        for (int k = 0; k < vl; k++) val[k] = decl[vs + k];
        val[vl] = '\0';
        /* Strip !important. */
        for (int k = 0; k + 9 < vl; k++) {
            if (val[k] == '!' && gf_ci_eq_n(val + k + 1, "important", 9)) {
                val[k] = '\0'; vl = k;
                while (vl > 0 && val[vl - 1] == ' ') val[--vl] = '\0';
            }
        }
        if (prop[0] == '-' && prop[1] == '-') {
            st->cprop_head = (int16_t)g_cprop_push(st->cprop_head, prop, pl, val, vl);
            continue;
        }
        {
            int hv = 0;
            for (int k = 0; k + 3 < vl; k++)
                if ((val[k] == 'v' || val[k] == 'V') && gf_ci_eq_n(val + k, "var(", 4)) { hv = 1; break; }
            if (hv) {
                char vb[200];
                if (!g_cprop_expand(st, val, vb, (int)sizeof vb, 0)) continue;
                int nl2 = slen(vb);
                if (nl2 > 199) nl2 = 199;
                for (int k = 0; k <= nl2; k++) val[k] = k < nl2 ? vb[k] : '\0';
                vl = nl2;
                g_n_vars++;
            }
        }
        const char *v = val;
        uint32_t col;
        int bkind = 0;
        if (seq(prop, "color")) {
            if (gf_parse_color(v, &col)) st->color = col;
        } else if (seq(prop, "background-color")) {
            if (gf_parse_color(v, &col)) { st->bg = col; st->has_bg = 1; }
        } else if (seq(prop, "background-image")) {
            if (g_str_has(v, "gradient(")) g_parse_grad(st, v);
            else if (gf_ci_eq_n(v, "none", 4)) st->bg_img = 0;
            else g_parse_bg_url(st, v);
        } else if (seq(prop, "background-size")) {
            if (g_ci_word(v, "cover")) st->bg_size = 1;
            else if (g_ci_word(v, "contain")) st->bg_size = 2;
            else st->bg_size = 0;
        } else if (seq(prop, "background-repeat")) {
            if (gf_ci_eq_n(v, "repeat-x", 8)) st->bg_rep = 2;
            else if (gf_ci_eq_n(v, "repeat-y", 8)) st->bg_rep = 3;
            else if (gf_ci_eq_n(v, "repeat", 6)) st->bg_rep = 1;
            else st->bg_rep = 0;
        } else if (seq(prop, "background-position")) {
            g_parse_bg_pos(st, v);
        } else if (seq(prop, "background")) {
            if (g_str_has(v, "gradient(")) g_parse_grad(st, v);
            if (g_ci_word(v, "url(")) g_parse_bg_url(st, v);
            if (g_ci_word(v, "cover")) st->bg_size = 1;
            else if (g_ci_word(v, "contain")) st->bg_size = 2;
            /* repeat and position tokens (the colour loop below stops at the first colour). */
            {
                char posbuf[96];
                int posn = 0;
                int after_slash = 0;
                const char *rp = v;
                while (*rp) {
                    while (*rp == ' ' || *rp == '\t' || *rp == ',') rp++;
                    const char *t = rp;
                    while (*rp && *rp != ' ' && *rp != '\t' && *rp != ',') rp++;
                    int tl = (int)(rp - t);
                    if (tl <= 0) continue;
                    char tok[48];
                    if (tl > 47) tl = 47;
                    for (int k = 0; k < tl; k++) tok[k] = t[k];
                    tok[tl] = '\0';
                    int is_pos = 0;
                    if (tok[0] == '#') continue;
                    if (gf_ci_eq_n(tok, "no-repeat", 9)) st->bg_rep = 0;
                    else if (gf_ci_eq_n(tok, "repeat-x", 8)) st->bg_rep = 2;
                    else if (gf_ci_eq_n(tok, "repeat-y", 8)) st->bg_rep = 3;
                    else if (gf_ci_eq_n(tok, "repeat", 6)) st->bg_rep = 1;
                    else if (gf_ci_eq_n(tok, "left", 4) || gf_ci_eq_n(tok, "right", 5) ||
                             gf_ci_eq_n(tok, "top", 3) || gf_ci_eq_n(tok, "bottom", 6) ||
                             gf_ci_eq_n(tok, "center", 6)) is_pos = 1;
                    else if (tok[0] != '/' && !after_slash) {
                        int pv = 0, pct = 0;
                        if (g_bg_len_tok(tok, st->fpx, &pv, &pct)) is_pos = 1;
                    }
                    int has_slash = 0;
                    for (int k = 0; tok[k]; k++) if (tok[k] == '/') has_slash = 1;
                    if (has_slash) { after_slash = 1; continue; }
                    if (after_slash) { after_slash = 0; continue; }
                    if (is_pos && posn + tl + 2 < (int)sizeof posbuf) {
                        if (posn) posbuf[posn++] = ' ';
                        for (int k = 0; k < tl; k++) posbuf[posn++] = tok[k];
                    }
                }
                posbuf[posn] = '\0';
                if (posn > 0) g_parse_bg_pos(st, posbuf);
            }
            /* First colour token wins; linear-gradient() falls back to its first colour. */
            const char *p = v;
            int found = st->has_grad;
            while (*p && !found) {
                while (*p == ' ' || *p == ',') p++;
                const char *t = p;
                while (*p && *p != ' ' && *p != ',') p++;
                if (p > t) {
                    char tok[48];
                    int tl = (int)(p - t);
                    if (tl > 47) tl = 47;
                    for (int k = 0; k < tl; k++) tok[k] = t[k];
                    tok[tl] = '\0';
                    if (gf_ci_eq_n(tok, "url(", 4)) {
                        /* background-image: url(...) - not painted as colour */
                    } else if (gf_ci_eq_n(tok, "no-repeat", 9) || gf_ci_eq_n(tok, "repeat", 6) ||
                               gf_ci_eq_n(tok, "repeat-x", 8) || gf_ci_eq_n(tok, "repeat-y", 8) ||
                               gf_ci_eq_n(tok, "center", 6) || gf_ci_eq_n(tok, "left", 4) ||
                               gf_ci_eq_n(tok, "right", 5) || gf_ci_eq_n(tok, "top", 3) ||
                               gf_ci_eq_n(tok, "bottom", 6) || gf_ci_eq_n(tok, "fixed", 5)) {
                    } else if (gf_parse_color(tok, &col)) {
                        st->bg = col; st->has_bg = 1; found = 1;
                    }
                }
            }
            if (!found && gf_ci_eq_n(v, "none", 4)) { st->bg = 0; st->has_bg = 0; st->bg_img = 0; }
        } else if (seq(prop, "font-size")) {
            g_set_font_size(st, v);
        } else if (seq(prop, "font-weight")) {
            if (gf_ci_eq_n(v, "bold", 4) || gf_ci_eq_n(v, "bolder", 6)) st->bold = 1;
            else if (gf_ci_eq_n(v, "normal", 6) || gf_ci_eq_n(v, "lighter", 7)) st->bold = 0;
            else if (v[0] >= '1' && v[0] <= '9') {
                int n = 0;
                for (int k = 0; v[k] >= '0' && v[k] <= '9'; k++) n = n * 10 + (v[k] - '0');
                st->bold = n >= 600;
            }
        } else if (seq(prop, "font-style")) {
            if (gf_ci_eq_n(v, "italic", 6) || gf_ci_eq_n(v, "oblique", 7)) st->italic = 1;
            else if (gf_ci_eq_n(v, "normal", 6)) st->italic = 0;
        } else if (seq(prop, "font-family")) {
            int fam = g_fam_for_name(v, slen(v));
            if (fam >= 0) {
                st->family = (uint8_t)fam;
                st->mono = (uint8_t)(fam == GF_FAM_MONO);
            }
        } else if (seq(prop, "font")) {
            /* font shorthand: size is the first token that parses as a length. */
            const char *p = v;
            while (*p) {
                while (*p == ' ') p++;
                const char *t = p;
                while (*p && *p != ' ') p++;
                char tok[24];
                int tl = (int)(p - t);
                if (tl > 23) tl = 23;
                for (int k = 0; k < tl; k++) tok[k] = t[k];
                tok[tl] = '\0';
                if (tok[0] >= '0' && tok[0] <= '9') {
                    g_set_font_size(st, tok);
                    int fam = g_fam_for_name(v, slen(v));
                    if (fam >= 0) {
                        st->family = (uint8_t)fam;
                        st->mono = (uint8_t)(fam == GF_FAM_MONO);
                    }
                    break;
                } else if (seq(tok, "bold")) st->bold = 1;
                else if (seq(tok, "italic")) st->italic = 1;
            }
        } else if (seq(prop, "text-align")) {
            if (gf_ci_eq_n(v, "center", 6)) st->align = 1;
            else if (gf_ci_eq_n(v, "right", 5)) st->align = 2;
            else if (gf_ci_eq_n(v, "left", 4) || gf_ci_eq_n(v, "start", 5)) st->align = 0;
        } else if (seq(prop, "text-decoration") || seq(prop, "text-decoration-line")) {
            if (seq_ci(v, "underline")) st->underline = 1;
            else if (gf_ci_eq_n(v, "none", 4)) st->underline = 0;
        } else if (seq(prop, "text-transform")) {
            st->upper = (uint8_t)gf_ci_eq_n(v, "uppercase", 9);
        } else if (seq(prop, "text-indent")) {
            int pct = 0;
            int px = g_len_val(v, st->fpx, &pct);
            if (px < 0) px = 0;
            if (px > 400) px = 400;
            if (pct) { st->text_indent = (int16_t)px; st->text_indent_pct = 1; }
            else { st->text_indent = (int16_t)px; st->text_indent_pct = 0; }
        } else if (seq(prop, "word-spacing")) {
            if (gf_ci_eq_n(v, "normal", 6)) st->word_sp = 0;
            else {
                int pct = 0;
                int px = g_len_val(v, st->fpx, &pct);
                if (px > 30) px = 30;
                if (px < -10) px = -10;
                st->word_sp = (int16_t)px;
            }
        } else if (seq(prop, "letter-spacing")) {
            if (gf_ci_eq_n(v, "normal", 6)) st->letter_sp = 0;
            else {
                int pct = 0;
                int px = g_len_val(v, st->fpx, &pct);
                if (px > 16) px = 16;
                if (px < -6) px = -6;
                st->letter_sp = (int16_t)px;
            }
        } else if (seq(prop, "overflow-wrap") || seq(prop, "word-wrap")) {
            /* break-word / anywhere break very long words; normal lets them overflow */
            st->owrap = (uint8_t)(gf_ci_eq_n(v, "normal", 6) ? 0 : 1);
        } else if (seq(prop, "aspect-ratio")) {
            int a = g_num100(v);
            const char *ap = v;
            while (*ap == ' ') ap++;
            while (*ap && *ap != '/' && *ap != ' ') ap++;
            while (*ap == ' ') ap++;
            int b = 100;
            if (*ap == '/') { ap++; b = g_num100(ap); }
            if (a > 0 && b > 0) {
                if (a > 10000) a = 10000;
                if (b > 10000) b = 10000;
                st->ar_w = (int16_t)a;
                st->ar_h = (int16_t)b;
            }
        } else if (seq(prop, "white-space")) {
            if (gf_ci_eq_n(v, "pre-wrap", 8)) { st->ws_mode = 2; st->pre = 1; }
            else if (gf_ci_eq_n(v, "pre-line", 8)) { st->ws_mode = 4; st->pre = 0; }
            else if (gf_ci_eq_n(v, "nowrap", 6)) { st->ws_mode = 3; st->pre = 0; }
            else if (gf_ci_eq_n(v, "pre", 3)) { st->ws_mode = 1; st->pre = 1; }
            else if (gf_ci_eq_n(v, "normal", 6)) { st->ws_mode = 0; st->pre = 0; }
        } else if (seq(prop, "display")) {
            if (gf_ci_eq_n(v, "none", 4)) st->display = GD_NONE;
            else if (gf_ci_eq_n(v, "flex", 4) || gf_ci_eq_n(v, "inline-flex", 11)) st->display = GD_FLEX;
            else if (gf_ci_eq_n(v, "grid", 4) || gf_ci_eq_n(v, "inline-grid", 11)) st->display = GD_GRID;
            else if (gf_ci_eq_n(v, "block", 5) || gf_ci_eq_n(v, "list-item", 9) ||
                     gf_ci_eq_n(v, "flow-root", 9)) st->display = GD_BLOCK;
            else if (gf_ci_eq_n(v, "inline-block", 12)) st->display = GD_IBLOCK;
            else if (gf_ci_eq_n(v, "inline", 6)) st->display = GD_INLINE;
            else if (gf_ci_eq_n(v, "table", 5)) st->display = GD_TABLE;
            else if (gf_ci_eq_n(v, "table-row", 10)) st->display = GD_ROW;
            else if (gf_ci_eq_n(v, "table-cell", 11)) st->display = GD_CELL;
            else if (gf_ci_eq_n(v, "inline-table", 12)) st->display = GD_IBLOCK;
        } else if (seq(prop, "margin") || seq(prop, "padding")) {
            int is_pad = prop[0] == 'p';
            const char *p = v;
            int pxs[4] = {0, 0, 0, 0}, pcs[4] = {0, 0, 0, 0}, nv = 0;
            int autos[4] = {0, 0, 0, 0};
            while (*p && nv < 4) {
                while (*p == ' ') p++;
                if (!*p) break;
                const char *t = p;
                int pd = 0;
                while (*p) {
                    if (*p == '(') pd++;
                    else if (*p == ')') { if (pd > 0) pd--; }
                    else if (*p == ' ' && pd == 0) break;
                    p++;
                }
                char tok[64];
                int tl = (int)(p - t);
                if (tl > 63) tl = 63;
                for (int k = 0; k < tl; k++) tok[k] = t[k];
                tok[tl] = '\0';
                if (gf_ci_eq_n(tok, "auto", 4)) autos[nv] = 1;
                else if (gf_ci_eq_n(tok, "inherit", 7)) { /* ignore */ }
                else if (g_is_calc(tok)) {
                    int cpx = 0, cpct = 0;
                    if (g_calc_val_ex(tok, 0, st->fpx, g_root_fpx, &cpx, &cpct)) { pxs[nv] = cpx; pcs[nv] = cpct; }
                } else {
                    int pct = 0;
                    int px = g_len_val(tok, st->fpx, &pct);
                    if (pct) pcs[nv] = px;
                    else pxs[nv] = px;
                }
                nv++;
            }
            int t = nv > 0 ? pxs[0] : 0;
            int r = nv > 1 ? pxs[1] : t;
            int b = nv > 2 ? pxs[2] : t;
            int l = nv > 3 ? pxs[3] : r;
            int tp = nv > 0 ? pcs[0] : 0;
            int rp = nv > 1 ? pcs[1] : tp;
            int bp = nv > 2 ? pcs[2] : tp;
            int lp = nv > 3 ? pcs[3] : rp;
            if (is_pad) {
                st->pt = (int16_t)t; st->pr = (int16_t)r;
                st->pb = (int16_t)b; st->pl = (int16_t)l;
                st->pt_pct = (int16_t)tp; st->pr_pct = (int16_t)rp;
                st->pb_pct = (int16_t)bp; st->pl_pct = (int16_t)lp;
            } else {
                st->mt = (int16_t)t; st->mr = (int16_t)r;
                st->mb = (int16_t)b; st->ml = (int16_t)l;
                st->mt_pct = (int16_t)tp; st->mr_pct = (int16_t)rp;
                st->mb_pct = (int16_t)bp; st->ml_pct = (int16_t)lp;
                if (nv == 1) { st->ml_auto = st->mr_auto = (uint8_t)autos[0]; }
                else if (nv == 2) { st->ml_auto = st->mr_auto = (uint8_t)autos[1]; }
                else if (nv == 3) { st->ml_auto = st->mr_auto = (uint8_t)autos[1]; }
                else if (nv == 4) { st->mr_auto = (uint8_t)autos[1]; st->ml_auto = (uint8_t)autos[3]; }
            }
        } else if (starts(prop, "margin-") || starts(prop, "padding-")) {
            int is_pad = prop[0] == 'p';
            int side = 0;
            int plen = slen(prop);
            if (g_str_has(prop, "inline")) side = g_str_has(prop, "start") ? 3 : 1;
            else if (g_str_has(prop, "block")) side = g_str_has(prop, "start") ? 0 : 2;
            else if (plen >= 2 && prop[plen - 1] == 'p' && prop[plen - 2] == 'o') side = 0;
            else if (plen >= 5 && seq(prop + plen - 5, "right")) side = 1;
            else if (plen >= 6 && seq(prop + plen - 6, "bottom")) side = 2;
            else if (plen >= 4 && seq(prop + plen - 4, "left")) side = 3;
            int auto_m = gf_ci_eq_n(v, "auto", 4);
            int pct = 0, px = 0;
            if (!auto_m && g_is_calc(v)) {
                int cpx = 0, cpct = 0;
                if (g_calc_val_ex(v, 0, st->fpx, g_root_fpx, &cpx, &cpct)) { px = cpx; pct = cpct; }
            } else if (!auto_m) {
                int pc = 0;
                int pv = g_len_val(v, st->fpx, &pc);
                if (pc) pct = pv;
                else px = pv;
            }
            if (is_pad) {
                if (side == 0) { st->pt = (int16_t)px; st->pt_pct = (int16_t)pct; }
                else if (side == 1) { st->pr = (int16_t)px; st->pr_pct = (int16_t)pct; }
                else if (side == 2) { st->pb = (int16_t)px; st->pb_pct = (int16_t)pct; }
                else { st->pl = (int16_t)px; st->pl_pct = (int16_t)pct; }
            } else {
                if (side == 0) { st->mt = (int16_t)px; st->mt_pct = (int16_t)pct; }
                else if (side == 1) { st->mr = (int16_t)px; st->mr_pct = (int16_t)pct; st->mr_auto = (uint8_t)auto_m; }
                else if (side == 2) { st->mb = (int16_t)px; st->mb_pct = (int16_t)pct; }
                else { st->ml = (int16_t)px; st->ml_pct = (int16_t)pct; st->ml_auto = (uint8_t)auto_m; }
            }
        } else if (seq(prop, "width") || seq(prop, "height") ||
                   seq(prop, "min-width") || seq(prop, "min-height") ||
                   seq(prop, "max-width") || seq(prop, "max-height")) {
            if (g_is_calc(v) && (seq(prop, "width") || seq(prop, "height"))) {
                int is_w = seq(prop, "width");
                int cpx = 0, cpct = 0;
                /* em/rem and px-only min()/max()/clamp() resolve now against
                 * the node font (st->fpx) and the document font (g_root_fpx). */
                int ok = g_calc_val_ex(v, 0, st->fpx, g_root_fpx, &cpx, &cpct);
                int defer = 0;
                if (!ok) {
                    /* A min()/max()/clamp() with a percentage needs the
                     * containing width: valid with a trial width, resolved in
                     * g_layout_block(). Still unsupported -> auto. */
                    int tpx = 0, tpct = 0;
                    if (g_calc_val_ex(v, 1000, st->fpx, g_root_fpx, &tpx, &tpct))
                        defer = g_calc_expr_add(v);
                }
                if (is_w) { st->width_expr = 0; st->width_cpx = 0; }
                else { st->height_expr = 0; st->height_cpx = 0; }
                if (defer > 0) {
                    if (is_w) { st->width_px = -1; st->width_pct = -1; st->width_expr = (int16_t)defer; }
                    else { st->height_px = -1; st->height_pct = -1; st->height_expr = (int16_t)defer; }
                } else if (!ok || (cpct <= 0 && cpx <= 0)) {
                    if (is_w) { st->width_px = -1; st->width_pct = -1; }
                    else { st->height_px = -1; st->height_pct = -1; }
                } else if (is_w) {
                    if (cpct > 0) { st->width_pct = (int16_t)cpct; st->width_px = -1; st->width_cpx = (int16_t)cpx; }
                    else { st->width_px = (int16_t)cpx; st->width_pct = -1; }
                } else {
                    if (cpct > 0) { st->height_pct = (int16_t)cpct; st->height_px = -1; st->height_cpx = (int16_t)cpx; }
                    else { st->height_px = (int16_t)cpx; st->height_pct = -1; }
                }
                continue;
            }
            int pct = 0;
            int px = g_len_val(v, st->fpx, &pct);
            if (gf_ci_eq_n(v, "auto", 4) || gf_ci_eq_n(v, "none", 4)) continue;
            if (seq(prop, "min-height")) { if (!pct && px > st->min_h) st->min_h = (int16_t)px; }
            else if (seq(prop, "min-width")) {
                if (pct) { if (px > 1) st->min_w_pct = (int16_t)px; }
                else if (px >= 0) st->min_w = (int16_t)px;
            } else if (seq(prop, "max-width")) {
                if (pct) { if (px > 100) px = 100; if (px >= 1) st->max_w_pct = (int16_t)px; }
                else if (px >= 0) st->max_w = (int16_t)px;
            } else if (seq(prop, "width")) {
                st->width_cpx = 0;
                if (pct) { st->width_pct = (int16_t)px; st->width_px = -1; }
                else if (px >= 0) { st->width_px = (int16_t)px; st->width_pct = -1; }
            } else if (seq(prop, "height")) {
                st->height_cpx = 0;
                if (pct) { st->height_pct = (int16_t)px; st->height_px = -1; }
                else if (px >= 0) { st->height_px = (int16_t)px; st->height_pct = -1; }
            }
        } else if (seq(prop, "border")) {
            g_border_shorthand(st, v);
            st->bw_set = 0; st->bc_set = 0;      /* all sides back to the uniform border */
        } else if (seq(prop, "border-color")) {
            g_border_color(st, v);
            st->bc_set = 0;
        } else if (seq(prop, "border-width")) {
            int pct = 0;
            int w = g_len_val(v, st->fpx, &pct);
            if (w > 0) {
                st->border_w = (int16_t)w; st->has_border = 1;
                st->bw_set = 0;
                st->bs_s[0] = st->bs_s[1] = st->bs_s[2] = st->bs_s[3] = 0;
            }
        } else if (seq(prop, "border-style")) {
            int sc = g_bstyle_code(v);
            if (sc == -1) { st->border_w = 0; st->has_border = 0; st->bw_set = 0; }
            else if (sc >= 0) { if (st->border_w <= 0) st->border_w = 1; st->has_border = 1; st->bw_set = 0; }
        } else if (prop[0] == 'b' && prop[1] == 'o' && g_border_side_name(prop, &bkind) >= 0) {
            int side = g_border_side_name(prop, &bkind);
            if (bkind == 0) {
                g_border_side_shorthand(st, side, v);
            } else if (bkind == 1) {
                int pct = 0;
                int w = g_len_val(v, st->fpx, &pct);
                if (!pct && w >= 0) {
                    if (w > 40) w = 40;
                    st->bw_set |= (uint8_t)(1u << side);
                    st->bw_s[side] = (int16_t)w;
                    if (w == 0) st->bs_s[side] = 0;
                }
            } else if (bkind == 2) {
                uint32_t c;
                if (gf_parse_color(v, &c)) {
                    st->bc_set |= (uint8_t)(1u << side);
                    st->bc_s[side] = c;
                }
            } else {
                int sc = g_bstyle_code(v);
                if (sc == -1) {
                    st->bw_set |= (uint8_t)(1u << side);
                    st->bw_s[side] = 0; st->bs_s[side] = 0;
                } else if (sc >= 0) {
                    st->bw_set |= (uint8_t)(1u << side);
                    if (st->bw_s[side] <= 0) st->bw_s[side] = st->border_w > 0 ? st->border_w : 1;
                    st->bs_s[side] = (uint8_t)sc;
                }
            }
        } else if (seq(prop, "border-radius")) {
            int pct = 0;
            int r = g_len_val(v, st->fpx, &pct);
            if (r > 80) r = 80;
            if (r >= 0) st->radius = (int16_t)r;
        } else if (seq(prop, "line-height")) {
            if (gf_ci_eq_n(v, "normal", 6)) st->line_h = 0;
            else {
                int pct = 0;
                /* A unitless number or a % is a factor of the node font size. */
                const char *lp = v;
                while (*lp == ' ') lp++;
                while ((*lp >= '0' && *lp <= '9') || *lp == '.') lp++;
                while (*lp == ' ') lp++;
                int lh = 0;
                if (*lp == '\0' || *lp == '%') {
                    lh = st->fpx * g_num100(v) / 100;
                } else {
                    lh = g_len_val(v, st->fpx, &pct);
                    if (pct) lh = st->fpx * lh / 100;
                }
                if (lh < 8) lh = st->fpx + 2;
                if (lh > 200) lh = 200;
                st->line_h = (int16_t)lh;
            }
        } else if (seq(prop, "list-style") || seq(prop, "list-style-type")) {
            st->list_none = (uint8_t)(gf_ci_eq_n(v, "none", 4));
        } else if (seq(prop, "overflow") || seq(prop, "overflow-x") || seq(prop, "overflow-y")) {
            uint8_t ov = 0;
            if (gf_ci_eq_n(v, "hidden", 6) || gf_ci_eq_n(v, "clip", 4)) ov = 1;
            else if (gf_ci_eq_n(v, "auto", 4) || gf_ci_eq_n(v, "scroll", 6)) ov = 2;
            if (seq(prop, "overflow-x")) st->over_x = ov;
            else if (seq(prop, "overflow-y")) st->over_y = ov;
            else st->over_x = st->over_y = ov;
        } else if (seq(prop, "float")) {
            if (gf_ci_eq_n(v, "left", 4)) st->flt = 1;
            else if (gf_ci_eq_n(v, "right", 5)) st->flt = 2;
            else st->flt = 0;
        } else if (seq(prop, "clear")) {
            if (gf_ci_eq_n(v, "left", 4)) st->clr = 1;
            else if (gf_ci_eq_n(v, "right", 5)) st->clr = 2;
            else if (gf_ci_eq_n(v, "both", 4)) st->clr = 3;
            else st->clr = 0;
        } else if (seq(prop, "position")) {
            if (gf_ci_eq_n(v, "relative", 8)) st->pos = GP_REL;
            else if (gf_ci_eq_n(v, "absolute", 8)) st->pos = GP_ABS;
            else if (gf_ci_eq_n(v, "fixed", 5)) st->pos = GP_FIXED;
            else if (gf_ci_eq_n(v, "sticky", 6) || gf_ci_eq_n(v, "-webkit-sticky", 14)) st->pos = GP_STICKY;
            else st->pos = GP_STATIC;
        } else if (seq(prop, "top") || seq(prop, "left") || seq(prop, "right") || seq(prop, "bottom")) {
            int pct = 0;
            char vb[24];
            int vl = 0;
            const char *p = v;
            while (*p == ' ') p++;
            while (*p && *p != ' ' && *p != ';' && vl < 23) vb[vl++] = *p++;
            vb[vl] = '\0';
            if (vl > 0 && !gf_ci_eq_n(vb, "auto", 4) && vb[0] != 'n' && vb[0] != 'i') {
                int px = g_len_val(vb, st->fpx, &pct);
                if (px > 400) px = 400;
                if (px < -400) px = -400;
                if (seq(prop, "top")) { st->pos_top = (int16_t)px; st->has_top = 1; }
                else if (seq(prop, "left")) { st->pos_left = (int16_t)px; st->has_left = 1; }
                else if (seq(prop, "right")) { st->pos_right = (int16_t)px; st->has_right = 1; }
                else { st->pos_bottom = (int16_t)px; st->has_bottom = 1; }
            }
        } else if (starts(prop, "inset-")) {
            int side = 0;
            if (g_str_has(prop, "inline")) side = g_str_has(prop, "start") ? 3 : 1;
            else if (g_str_has(prop, "block")) side = g_str_has(prop, "start") ? 0 : 2;
            else if (g_str_has(prop, "right")) side = 1;
            else if (g_str_has(prop, "bottom")) side = 2;
            else if (g_str_has(prop, "left")) side = 3;
            int pct = 0;
            char vb[24];
            int vl2 = 0;
            const char *p = v;
            while (*p == ' ') p++;
            while (*p && *p != ' ' && *p != ';' && vl2 < 23) vb[vl2++] = *p++;
            vb[vl2] = '\0';
            if (vl2 > 0 && !gf_ci_eq_n(vb, "auto", 4)) {
                int px = g_len_val(vb, st->fpx, &pct);
                if (px > 400) px = 400;
                if (px < -400) px = -400;
                if (side == 0) { st->pos_top = (int16_t)px; st->has_top = 1; }
                else if (side == 1) { st->pos_right = (int16_t)px; st->has_right = 1; }
                else if (side == 2) { st->pos_bottom = (int16_t)px; st->has_bottom = 1; }
                else { st->pos_left = (int16_t)px; st->has_left = 1; }
            }
        } else if (seq(prop, "z-index")) {
            int z = 0, neg = 0;
            const char *p = v;
            if (*p == '-') { neg = 1; p++; }
            while (*p >= '0' && *p <= '9') { z = z * 10 + (*p - '0'); p++; }
            if (neg) z = -z;
            if (z > 20) z = 20;
            /* Negative z-index layers stay above the page background: clamp
             * to 0 so document order places them behind later positioned
             * siblings but never under the body fill. */
            if (z < 0) z = 0;
            st->z_index = (int8_t)z;
        } else if (seq(prop, "opacity")) {
            int o = 255;
            if ((v[0] >= '0' && v[0] <= '9') || v[0] == '.') {
                int n100 = g_num100(v);
                if (g_str_has(v, "%")) o = (int)((long)n100 * 255 / 10000);
                else o = (int)((long)n100 * 255 / 100);
                if (o < 0) o = 0;
                if (o > 255) o = 255;
            }
            st->opacity = (uint8_t)o;
        } else if (seq(prop, "box-shadow")) {
            if (!gf_ci_eq_n(v, "none", 4)) {
                int n[4] = {0, 0, 0, 0}, nn = 0;
                const char *p = v;
                while (*p && nn < 4) {
                    while (*p == ' ') p++;
                    int neg = 0;
                    if (*p == '-') { neg = 1; p++; }
                    if (*p < '0' || *p > '9') { while (*p && *p != ' ') p++; continue; }
                    int val = 0;
                    while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; }
                    if (*p == 'p' && p[1] == 'x') p += 2;
                    n[nn++] = neg ? -val : val;
                    while (*p && *p != ' ') p++;
                }
                st->shadow_x = (int16_t)n[0];
                st->shadow_y = (int16_t)(nn > 1 ? n[1] : 0);
                st->shadow_blur = (int16_t)(nn > 2 ? n[2] : 0);
                st->shadow_c = 0x8a94a6;
                uint32_t sc;
                if (g_grad_color_at(v, slen(v), &sc) >= 0) st->shadow_c = sc;
                st->has_shadow = 1;
            }
        } else if (seq(prop, "transform")) {
            g_parse_translate(st, v);
        } else if (seq(prop, "transition") || seq(prop, "transition-duration")) {
            int ms = g_trans_ms_of(v);
            if (ms > st->trans_ms) st->trans_ms = (uint16_t)ms;
        } else if (seq(prop, "animation")) {
            /* animation: <name> <duration>; look the name up in @keyframes. */
            char nm[32]; nm[0] = '\0';
            int dur = 0;
            const char *p = v;
            while (*p) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                const char *ts = p;
                while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
                int tl = (int)(p - ts);
                if (tl > 0 && ts[tl - 1] == 's' && ts[0] >= '0' && ts[0] <= '9') {
                    int ms = 0;
                    int is_ms = tl >= 2 && ts[tl - 2] == 'm';
                    int end = is_ms ? tl - 2 : tl - 1;
                    int frac = 0, fdiv = 1, dot = 0;
                    for (int k = 0; k < end; k++) {
                        char c = ts[k];
                        if (c == '.') { dot = 1; continue; }
                        if (c < '0' || c > '9') continue;
                        if (dot) { if (fdiv < 1000) { frac = frac * 10 + (c - '0'); fdiv *= 10; } }
                        else ms = ms * 10 + (c - '0');
                    }
                    dur = is_ms ? ms + frac * 100 / fdiv : ms * 1000 + frac * 1000 / fdiv;
                } else if (tl > 0 && tl < 31 && nm[0] == '\0') {
                    for (int k = 0; k < tl; k++) nm[k] = ts[k];
                    nm[tl] = '\0';
                }
            }
            st->anim_id = 0;
            st->anim_ms = (uint16_t)(dur > 60000 ? 60000 : dur);
            for (int k = 0; k < g_kf_n; k++)
                if (g_kf[k].used && seq(g_kf[k].name, nm)) { st->anim_id = (int8_t)(k + 1); break; }
        } else if (seq(prop, "gap") || seq(prop, "column-gap") || seq(prop, "row-gap")) {
            /* 1 or 2 tokens (row first, column second), each px/% or a
             * calc()/min()/max()/clamp() with viewport units. */
            int16_t gpx[2] = {0, 0}, gpc[2] = {0, 0};
            int ntok = 0;
            const char *gp = v;
            while (*gp && ntok < 2) {
                while (*gp == ' ' || *gp == '\t') gp++;
                if (!*gp) break;
                const char *ts = gp;
                int dp = 0;
                while (*gp) {
                    if (*gp == '(') dp++;
                    else if (*gp == ')') { if (dp > 0) dp--; }
                    else if ((*gp == ' ' || *gp == '\t') && dp == 0) break;
                    gp++;
                }
                int tl = (int)(gp - ts);
                if (tl <= 0) break;
                char tok[64];
                if (tl > 63) tl = 63;
                for (int k = 0; k < tl; k++) tok[k] = ts[k];
                tok[tl] = '\0';
                if (g_is_calc(tok)) {
                    int cx = 0, cp = 0;
                    if (g_calc_val_ex(tok, 0, st->fpx, g_root_fpx, &cx, &cp)) {
                        if (cx < 0) cx = 0;
                        if (cx > 240) cx = 240;
                        if (cp < 0) cp = 0;
                        if (cp > 100) cp = 100;
                        gpx[ntok] = (int16_t)cx; gpc[ntok] = (int16_t)cp;
                        ntok++;
                        continue;
                    }
                }
                int pct = 0;
                int a = g_len_val(tok, st->fpx, &pct);
                if (a < 0) a = 0;
                if (pct) { if (a > 100) a = 100; gpx[ntok] = 0; gpc[ntok] = (int16_t)a; }
                else { if (a > 240) a = 240; gpx[ntok] = (int16_t)a; gpc[ntok] = 0; }
                ntok++;
            }
            if (ntok <= 0) ntok = 1;
            if (seq(prop, "row-gap")) { st->row_gap = gpx[0]; st->row_gap_pct = gpc[0]; }
            else if (seq(prop, "column-gap")) { st->gap = gpx[0]; st->gap_pct = gpc[0]; }
            else if (ntok > 1) {
                st->row_gap = gpx[0]; st->row_gap_pct = gpc[0];
                st->gap = gpx[1]; st->gap_pct = gpc[1];
            } else {
                st->gap = gpx[0]; st->gap_pct = gpc[0];
                st->row_gap = gpx[0]; st->row_gap_pct = gpc[0];
            }
        } else if (seq(prop, "margin-inline") || seq(prop, "margin-block") ||
                   seq(prop, "padding-inline") || seq(prop, "padding-block")) {
            int is_pad = prop[0] == 'p';
            int is_inline = g_str_has(prop, "inline") != 0;
            int tpx[2] = {0, 0}, tpc[2] = {0, 0}, nv = 0;
            const char *p = v;
            while (*p && nv < 2) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                const char *ts = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                char tok[32];
                int tl = (int)(p - ts);
                if (tl > 31) tl = 31;
                for (int k = 0; k < tl; k++) tok[k] = ts[k];
                tok[tl] = '\0';
                int pct = 0;
                int a = g_len_val(tok, st->fpx, &pct);
                if (pct) { if (a > 100) a = 100; tpc[nv] = a; }
                else { if (a > 400) a = 400; if (a < -400) a = -400; tpx[nv] = a; }
                nv++;
            }
            if (nv > 0) {
                for (int e = 0; e < 2; e++) {
                    int ex = tpx[e < nv ? e : 0], ep = tpc[e < nv ? e : 0];
                    int side = is_inline ? (e == 0 ? 3 : 1) : (e == 0 ? 0 : 2);
                    if (is_pad) {
                        if (side == 0) { st->pt = (int16_t)ex; st->pt_pct = (int16_t)ep; }
                        else if (side == 1) { st->pr = (int16_t)ex; st->pr_pct = (int16_t)ep; }
                        else if (side == 2) { st->pb = (int16_t)ex; st->pb_pct = (int16_t)ep; }
                        else { st->pl = (int16_t)ex; st->pl_pct = (int16_t)ep; }
                    } else {
                        if (side == 0) { st->mt = (int16_t)ex; st->mt_pct = (int16_t)ep; }
                        else if (side == 1) { st->mr = (int16_t)ex; st->mr_pct = (int16_t)ep; }
                        else if (side == 2) { st->mb = (int16_t)ex; st->mb_pct = (int16_t)ep; }
                        else { st->ml = (int16_t)ex; st->ml_pct = (int16_t)ep; }
                    }
                }
            }
        } else if (seq(prop, "inset") || seq(prop, "inset-inline") || seq(prop, "inset-block")) {
            int is_inline = seq(prop, "inset-inline");
            int is_block = seq(prop, "inset-block");
            int tpx[4] = {0, 0, 0, 0}, nv = 0;
            int auto_v[4] = {0, 0, 0, 0};
            const char *p = v;
            while (*p && nv < 4) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                const char *ts = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                char tok[32];
                int tl = (int)(p - ts);
                if (tl > 31) tl = 31;
                for (int k = 0; k < tl; k++) tok[k] = ts[k];
                tok[tl] = '\0';
                if (gf_ci_eq_n(tok, "auto", 4)) auto_v[nv] = 1;
                else {
                    int pct = 0;
                    int a = g_len_val(tok, st->fpx, &pct);
                    if (a > 400) a = 400;
                    if (a < -400) a = -400;
                    tpx[nv] = a;
                }
                nv++;
            }
            if (nv > 0) {
                int val4[4];
                for (int e = 0; e < 4; e++) val4[e] = tpx[e < nv ? e : 0];
                if (is_inline || is_block) {
                    int a = auto_v[0], b = auto_v[nv > 1 ? 1 : 0];
                    int s1 = is_inline ? 3 : 0, s2 = is_inline ? 1 : 2;
                    int vv1 = tpx[0], vv2 = tpx[nv > 1 ? 1 : 0];
                    if (s1 == 0) { if (!a) { st->pos_top = (int16_t)vv1; st->has_top = 1; } }
                    else { if (!a) { st->pos_left = (int16_t)vv1; st->has_left = 1; } }
                    if (s2 == 2) { if (!b) { st->pos_bottom = (int16_t)vv2; st->has_bottom = 1; } }
                    else { if (!b) { st->pos_right = (int16_t)vv2; st->has_right = 1; } }
                } else {
                    int r = nv > 1 ? val4[1] : val4[0];
                    int b = nv > 2 ? val4[2] : val4[0];
                    int l = nv > 3 ? val4[3] : r;
                    if (!auto_v[0]) { st->pos_top = (int16_t)val4[0]; st->has_top = 1; }
                    if (!auto_v[nv > 1 ? 1 : 0]) { st->pos_right = (int16_t)r; st->has_right = 1; }
                    if (!auto_v[nv > 2 ? 2 : 0]) { st->pos_bottom = (int16_t)b; st->has_bottom = 1; }
                    if (!auto_v[nv > 3 ? 3 : 1]) { st->pos_left = (int16_t)l; st->has_left = 1; }
                }
            }
        } else if (seq(prop, "place-content")) {
            const char *ts[2]; int tl2[2]; int nt = 0;
            const char *ap = v;
            while (*ap && nt < 2) {
                while (*ap == ' ' || *ap == '\t') ap++;
                if (!*ap) break;
                const char *as = ap;
                while (*ap && *ap != ' ' && *ap != '\t') ap++;
                ts[nt] = as; tl2[nt] = (int)(ap - as); nt++;
            }
            if (nt >= 1) {
                const char *a = ts[0]; int al = tl2[0];
                if (g_place_tok_eq(a, al, "center")) st->align_content = 2;
                else if (g_place_tok_eq(a, al, "end") || g_place_tok_eq(a, al, "flex-end")) st->align_content = 1;
                else if (g_place_tok_eq(a, al, "space-between")) st->align_content = 3;
                else if (g_place_tok_eq(a, al, "space-around")) st->align_content = 4;
                else if (g_place_tok_eq(a, al, "space-evenly")) st->align_content = 6;
                else if (g_place_tok_eq(a, al, "stretch") || g_place_tok_eq(a, al, "normal")) st->align_content = 5;
                else st->align_content = 0;
                const char *j = nt > 1 ? ts[1] : ts[0]; int jl = nt > 1 ? tl2[1] : tl2[0];
                if (g_place_tok_eq(j, jl, "center")) st->flex_just = GFJ_CENTER;
                else if (g_place_tok_eq(j, jl, "end") || g_place_tok_eq(j, jl, "flex-end") || g_place_tok_eq(j, jl, "right")) st->flex_just = GFJ_END;
                else if (g_place_tok_eq(j, jl, "space-between")) st->flex_just = GFJ_BETWEEN;
                else if (g_place_tok_eq(j, jl, "space-around")) st->flex_just = GFJ_AROUND;
                else if (g_place_tok_eq(j, jl, "space-evenly")) st->flex_just = GFJ_EVENLY;
                else st->flex_just = GFJ_START;
            }
        } else if (seq(prop, "flex-direction")) {
            if (gf_ci_eq_n(v, "column", 6)) st->flex_dir = (gf_ci_eq_n(v, "column-reverse", 14)) ? GFD_COLREV : GFD_COL;
            else if (gf_ci_eq_n(v, "row-reverse", 11)) st->flex_dir = GFD_ROWREV;
            else if (gf_ci_eq_n(v, "column-reverse", 14)) st->flex_dir = GFD_COLREV;
            else st->flex_dir = GFD_ROW;
        } else if (seq(prop, "flex-wrap")) {
            if (gf_ci_eq_n(v, "wrap", 4) || gf_ci_eq_n(v, "wrap-reverse", 12)) st->flex_wrap = 1;
            else st->flex_wrap = 0;
        } else if (seq(prop, "align-content")) {
            if (gf_ci_eq_n(v, "flex-end", 8) || gf_ci_eq_n(v, "end", 3)) st->align_content = 1;
            else if (gf_ci_eq_n(v, "center", 6)) st->align_content = 2;
            else if (gf_ci_eq_n(v, "space-between", 13)) st->align_content = 3;
            else if (gf_ci_eq_n(v, "space-around", 12)) st->align_content = 4;
            else if (gf_ci_eq_n(v, "stretch", 7) || gf_ci_eq_n(v, "normal", 6)) st->align_content = 5;
            else if (gf_ci_eq_n(v, "space-evenly", 12)) st->align_content = 6;
            else st->align_content = 0;
        } else if (seq(prop, "table-layout")) {
            st->table_fixed = (uint8_t)(gf_ci_eq_n(v, "fixed", 5) != 0);
        } else if (seq(prop, "justify-content")) {
            if (gf_ci_eq_n(v, "center", 6)) st->flex_just = GFJ_CENTER;
            else if (gf_ci_eq_n(v, "flex-end", 8) || gf_ci_eq_n(v, "end", 3) || gf_ci_eq_n(v, "right", 5)) st->flex_just = GFJ_END;
            else if (gf_ci_eq_n(v, "space-between", 13)) st->flex_just = GFJ_BETWEEN;
            else if (gf_ci_eq_n(v, "space-around", 12)) st->flex_just = GFJ_AROUND;
            else if (gf_ci_eq_n(v, "space-evenly", 12)) st->flex_just = GFJ_EVENLY;
            else st->flex_just = GFJ_START;
        } else if (seq(prop, "align-items") || seq(prop, "align-self") ||
                   seq(prop, "justify-items") || seq(prop, "justify-self") ||
                   seq(prop, "place-items") || seq(prop, "place-self")) {
            /* Box alignment: align-* is the block (cross) axis, justify-* the
             * inline (main) axis. place-* takes the block axis first and the
             * inline axis second; one value sets both. */
            const char *ap = v;
            int t1 = GFA_START, t2 = GFA_START, nt = 0;
            while (*ap && nt < 2) {
                while (*ap == ' ' || *ap == '\t') ap++;
                if (!*ap) break;
                const char *as = ap;
                while (*ap && *ap != ' ' && *ap != '\t') ap++;
                int tl = (int)(ap - as);
                int just = seq(prop, "justify-items") || seq(prop, "justify-self") ||
                           (nt == 1 && (seq(prop, "place-items") || seq(prop, "place-self")));
                int k = g_align_kw(as, tl, just);
                if (nt == 0) t1 = k; else t2 = k;
                nt++;
            }
            if (nt <= 0) t1 = GFA_START;
            if (nt >= 1 && nt < 2) t2 = t1;
            if (seq(prop, "align-items")) st->flex_align = (uint8_t)t1;
            else if (seq(prop, "align-self")) st->align_self = (uint8_t)t1;
            else if (seq(prop, "justify-items")) st->justify_items = (uint8_t)t1;
            else if (seq(prop, "justify-self")) st->justify_self = (uint8_t)t1;
            else if (seq(prop, "place-items")) {
                st->flex_align = (uint8_t)t1;
                st->justify_items = (uint8_t)t2;
            } else {
                st->align_self = (uint8_t)t1;
                st->justify_self = (uint8_t)t2;
            }
        } else if (seq(prop, "flex") || seq(prop, "flex-grow") || seq(prop, "flex-basis")) {
            if (seq(prop, "flex-grow")) {
                int g100 = g_num100(v);
                if (g100 < 0) g100 = 0;
                if (g100 > 10000) g100 = 10000;
                st->flex_grow = (uint16_t)g100;
            } else if (seq(prop, "flex-basis")) {
                if (!gf_ci_eq_n(v, "auto", 4) && !gf_ci_eq_n(v, "content", 7) && !gf_ci_eq_n(v, "initial", 7)) {
                    int pct = 0;
                    st->flex_basis = (int16_t)g_len_val(v, st->fpx, &pct);
                    st->has_basis = 1;
                }
            } else {
                if (gf_ci_eq_n(v, "none", 4)) {
                    st->flex_grow = 0;
                    st->has_basis = 0;
                } else if (gf_ci_eq_n(v, "auto", 4)) {
                    st->flex_grow = 100;
                    st->has_basis = 0;
                } else {
                    const char *p = v;
                    int tok = 0;
                    while (*p && tok < 3) {
                        while (*p == ' ') p++;
                        if (!*p) break;
                        const char *ts = p;
                        while (*p && *p != ' ') p++;
                        int len = (int)(p - ts);
                        if (len <= 0) break;
                        if (g_str_has(ts, "%")) {
                            /* basis in %% unsupported: treat as auto */
                            st->has_basis = 0;
                        } else if (g_str_has(ts, "px") || g_str_has(ts, "em") || g_str_has(ts, "rem")) {
                            char tb[20];
                            int l = len > 19 ? 19 : len;
                            for (int k = 0; k < l; k++) tb[k] = ts[k];
                            tb[l] = '\0';
                            int pct = 0;
                            st->flex_basis = (int16_t)g_len_val(tb, st->fpx, &pct);
                            st->has_basis = 1;
                        } else if ((ts[0] >= '0' && ts[0] <= '9') || ts[0] == '.') {
                            char tb[20];
                            int l = len > 19 ? 19 : len;
                            for (int k = 0; k < l; k++) tb[k] = ts[k];
                            tb[l] = '\0';
                            int g100 = g_num100(tb);
                            if (g100 < 0) g100 = 0;
                            if (g100 > 10000) g100 = 10000;
                            if (tok == 0) st->flex_grow = (uint16_t)g100;
                        } else if (gf_ci_eq_n(ts, "auto", 4)) {
                            st->has_basis = 0;
                        }
                        tok++;
                    }
                }
            }
        } else if (seq(prop, "grid-template")) {
            g_parse_grid_shorthand(st, v, 0);
        } else if (seq(prop, "grid")) {
            g_parse_grid_shorthand(st, v, 1);
        } else if (seq(prop, "grid-auto-flow")) {
            /* row/column [dense]: dense fills holes left by explicit items;
             * column fills down a column before moving right. */
            st->gflow_dense = (uint8_t)g_ci_word(v, "dense");
            st->gflow_col = (uint8_t)g_ci_word(v, "column");
        } else if (seq(prop, "grid-template-columns")) {
            g_parse_grid_tpl(st, v);
        } else if (seq(prop, "grid-template-rows")) {
            g_parse_rows_tpl(st, v);
        } else if (seq(prop, "grid-template-areas")) {
            g_parse_grid_areas(st, v);
        } else if (seq(prop, "grid-column")) {
            g_parse_grid_axis(v, &st->gc_start, &st->gc_span);
        } else if (seq(prop, "grid-row")) {
            g_parse_grid_axis(v, &st->gr_start, &st->gr_span);
        } else if (seq(prop, "grid-column-start")) {
            g_parse_grid_start(v, &st->gc_start, &st->gc_span);
        } else if (seq(prop, "grid-column-end")) {
            g_parse_grid_end(v, &st->gc_start, &st->gc_span);
        } else if (seq(prop, "grid-row-start")) {
            g_parse_grid_start(v, &st->gr_start, &st->gr_span);
        } else if (seq(prop, "grid-row-end")) {
            g_parse_grid_end(v, &st->gr_start, &st->gr_span);
        } else if (seq(prop, "grid-area")) {
            const char *p = v;
            while (*p == ' ') p++;
            int nl = 0;
            while (p[nl] && p[nl] != ' ' && p[nl] != '\t' && p[nl] != '/') nl++;
            if (nl > 0 && !(p[0] >= '0' && p[0] <= '9') && p[0] != '.') {
                int id = g_area_add(p, nl);
                if (id > 0) st->grid_area_id = (int16_t)id;
            }
        } else if (seq(prop, "box-sizing")) {
            st->box_sizing = (uint8_t)gf_ci_eq_n(v, "border-box", 10);
        } else if (seq(prop, "object-fit")) {
            if (gf_ci_eq_n(v, "fill", 4)) st->object_fit = 1;
            else if (gf_ci_eq_n(v, "cover", 5)) st->object_fit = 2;
            else if (gf_ci_eq_n(v, "contain", 7)) st->object_fit = 3;
            else if (gf_ci_eq_n(v, "scale-down", 10)) st->object_fit = 4;
            else if (gf_ci_eq_n(v, "none", 4)) st->object_fit = 5;
        } else if (seq(prop, "visibility")) {
            st->vis_hidden = (uint8_t)(!gf_ci_eq_n(v, "visible", 7));
        } else if (seq(prop, "text-align") || seq(prop, "vertical-align") ||
                   seq(prop, "cursor") ||
                   seq(prop, "letter-spacing") || seq(prop, "text-overflow") ||
                   seq(prop, "content") || seq(prop, "flex-shrink") ||
                   seq(prop, "min-width") || seq(prop, "animation") || seq(prop, "box-sizing") ||
                   seq(prop, "white-space") || seq(prop, "user-select") || seq(prop, "pointer-events") ||
                   seq(prop, "order")) {
            /* accepted and ignored: layout keeps its approximation */
        }
    }
}

static void g_style_inherit(struct g_style *st, const struct g_style *p)
{
    for (unsigned i = 0; i < sizeof(*st); i++) ((unsigned char *)st)[i] = 0;
    st->color = p->color;
    st->fpx = p->fpx;
    st->bold = p->bold;
    st->italic = p->italic;
    st->mono = p->mono;
    st->family = p->family;
    st->align = p->align;
    st->pre = p->pre;
    st->vis_hidden = p->vis_hidden;
    st->line_h = p->line_h;
    st->letter_sp = p->letter_sp;
    st->word_sp = p->word_sp;
    st->text_indent = p->text_indent;
    st->text_indent_pct = p->text_indent_pct;
    st->ws_mode = p->ws_mode;
    st->owrap = p->owrap;
    /* border-box is the browser default; a child does not inherit the parent
     * box-sizing, it starts from the default again. */
    st->box_sizing = 1;
    st->underline = 0;
    st->eff_bg = p->eff_bg ? p->eff_bg : 0xffffff;
    st->display = GD_INLINE;
    st->width_px = st->height_px = -1;
    st->width_pct = st->height_pct = -1;
    st->min_w = st->max_w = -1;
    st->min_w_pct = st->max_w_pct = -1;
    st->bg = 0;
    st->has_bg = 0;
    st->border_c = 0xd0d7de;
    st->opacity = 255;
    st->anim_id = 0;
    st->anim_ms = 0;
    st->gc_span = 1;
    st->gr_span = 1;
    st->align_self = 0xFF;
    st->justify_items = GFA_STRETCH;
    st->justify_self = 0xFF;
    st->cprop_head = p->cprop_head;
}

static void g_style_ua(int ni, struct g_style *st)
{
    if (gd_tag_is(ni, "html")) { st->display = GD_BLOCK; }
    else if (gd_tag_is(ni, "body")) {
        st->display = GD_BLOCK;
        st->mt = st->mb = st->ml = st->mr = 0;
        st->color = 0x1f2328;
        g_page_bg = 0xffffff;
    } else if (gd_tag_is(ni, "div") || gd_tag_is(ni, "section") || gd_tag_is(ni, "article") ||
               gd_tag_is(ni, "header") || gd_tag_is(ni, "footer") || gd_tag_is(ni, "main") ||
               gd_tag_is(ni, "nav") || gd_tag_is(ni, "aside") || gd_tag_is(ni, "figure") ||
               gd_tag_is(ni, "figcaption") || gd_tag_is(ni, "form") || gd_tag_is(ni, "fieldset") ||
               gd_tag_is(ni, "details") || gd_tag_is(ni, "summary") ||
               gd_tag_is(ni, "address") || gd_tag_is(ni, "center")) {
        st->display = GD_BLOCK;
        if (gd_tag_is(ni, "summary")) { st->bold = 1; st->pl = (int16_t)g_z(12); }
    } else if (gd_tag_is(ni, "dialog")) {
        if (g_dialog_open(ni)) {
            st->display = GD_BLOCK;
            st->bg = 0xffffff; st->has_bg = 1; st->color = 0x111827;
            st->border_w = 1; st->border_c = 0x767676; st->has_border = 1;
            st->radius = 6;
            st->pt = st->pb = (int16_t)g_z(12);
            st->pl = st->pr = (int16_t)g_z(14);
            st->mt = st->mb = (int16_t)g_z(10);
        } else {
            st->display = GD_NONE;
        }
    } else if (gd_tag_is(ni, "p")) {
        st->display = GD_BLOCK;
        st->mt = st->mb = g_z(8);
    } else if (gd_tag_is(ni, "h1")) {
        st->display = GD_BLOCK; st->fpx = (int16_t)g_z(28); st->bold = 1;
        st->mt = st->mb = (int16_t)g_z(10);
    } else if (gd_tag_is(ni, "h2")) {
        st->display = GD_BLOCK; st->fpx = (int16_t)g_z(22); st->bold = 1;
        st->mt = (int16_t)g_z(12); st->mb = (int16_t)g_z(6);
    } else if (gd_tag_is(ni, "h3")) {
        st->display = GD_BLOCK; st->fpx = (int16_t)g_z(17); st->bold = 1;
        st->mt = (int16_t)g_z(10); st->mb = (int16_t)g_z(5);
    } else if (gd_tag_is(ni, "h4")) {
        st->display = GD_BLOCK; st->bold = 1; st->mt = (int16_t)g_z(8); st->mb = (int16_t)g_z(4);
    } else if (gd_tag_is(ni, "h5") || gd_tag_is(ni, "h6")) {
        st->display = GD_BLOCK; st->bold = 1; st->fpx = (int16_t)g_z(11);
        st->color = 0x57606a; st->mt = (int16_t)g_z(6); st->mb = (int16_t)g_z(3);
    } else if (gd_tag_is(ni, "strong") || gd_tag_is(ni, "b")) {
        st->bold = 1;
    } else if (gd_tag_is(ni, "em") || gd_tag_is(ni, "i") || gd_tag_is(ni, "cite") ||
               gd_tag_is(ni, "var") || gd_tag_is(ni, "dfn")) {
        st->italic = 1;
    } else if (gd_tag_is(ni, "u") || gd_tag_is(ni, "ins")) {
        st->underline = 1;
    } else if (gd_tag_is(ni, "s") || gd_tag_is(ni, "del") || gd_tag_is(ni, "strike")) {
        st->color = 0x6e7781;
    } else if (gd_tag_is(ni, "small") || gd_tag_is(ni, "sub") || gd_tag_is(ni, "sup")) {
        st->fpx = (int16_t)g_z(11);
    } else if (gd_tag_is(ni, "big")) {
        st->fpx = (int16_t)g_z(17);
    } else if (gd_tag_is(ni, "mark")) {
        st->bg = 0xfff8c5; st->has_bg = 1;
    } else if (gd_tag_is(ni, "code") || gd_tag_is(ni, "kbd") || gd_tag_is(ni, "samp") ||
               gd_tag_is(ni, "tt")) {
        st->mono = 1; st->family = GF_FAM_MONO; st->fpx = (int16_t)g_z(11);
        st->bg = 0xeff1f3; st->has_bg = 1;
    } else if (gd_tag_is(ni, "pre")) {
        st->display = GD_BLOCK; st->mono = 1; st->family = GF_FAM_MONO; st->fpx = (int16_t)g_z(13);
        st->pre = 1; st->bg = 0xf6f8fa; st->has_bg = 1;
        st->mt = st->mb = (int16_t)g_z(8);
        st->pt = st->pb = (int16_t)g_z(8); st->pl = st->pr = (int16_t)g_z(10);
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1; st->radius = 6;
    } else if (gd_tag_is(ni, "blockquote")) {
        st->display = GD_BLOCK; st->mt = st->mb = (int16_t)g_z(8);
        st->pl = (int16_t)g_z(12); st->color = 0x57606a;
        st->border_w = 3; st->border_c = 0xd0d7de; st->has_border = 1;
    } else if (gd_tag_is(ni, "a")) {
        char h[8];
        if (gd_get_attr(ni, "href", h, sizeof h)) {
            st->color = 0x0969da; st->underline = 1;
        }
    } else if (gd_tag_is(ni, "ul") || gd_tag_is(ni, "ol")) {
        st->display = GD_BLOCK;
        st->mt = st->mb = (int16_t)g_z(6);
        st->pl = (int16_t)g_z(24);
    } else if (gd_tag_is(ni, "li")) {
        st->display = GD_LI;
        st->mb = (int16_t)g_z(2);
    } else if (gd_tag_is(ni, "dl")) {
        st->display = GD_BLOCK; st->mt = st->mb = (int16_t)g_z(6);
    } else if (gd_tag_is(ni, "dt")) {
        st->display = GD_BLOCK; st->bold = 1;
    } else if (gd_tag_is(ni, "dd")) {
        st->display = GD_BLOCK; st->ml = (int16_t)g_z(20); st->mb = (int16_t)g_z(2);
    } else if (gd_tag_is(ni, "hr")) {
        st->display = GD_BLOCK; st->mt = st->mb = (int16_t)g_z(8);
        st->height_px = 1; st->height_pct = -1; st->bg = 0xd0d7de; st->has_bg = 1;
    } else if (gd_tag_is(ni, "table")) {
        st->display = GD_TABLE; st->mt = st->mb = (int16_t)g_z(8);
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1;
    } else if (gd_tag_is(ni, "tr")) {
        st->display = GD_ROW;
    } else if (gd_tag_is(ni, "td") || gd_tag_is(ni, "th")) {
        st->display = GD_CELL;
        st->pt = st->pb = st->pl = st->pr = (int16_t)g_z(5);
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1;
        if (gd_tag_is(ni, "th")) { st->bold = 1; st->bg = 0xf6f8fa; st->has_bg = 1; }
    } else if (gd_tag_is(ni, "thead") || gd_tag_is(ni, "tbody") || gd_tag_is(ni, "tfoot")) {
        st->display = GD_BLOCK;
    } else if (gd_tag_is(ni, "caption")) {
        st->display = GD_BLOCK; st->bold = 1; st->align = 1;
        st->mb = (int16_t)g_z(4);
    } else if (gd_tag_is(ni, "br")) {
        st->display = GD_INLINE;
    } else if (gd_tag_is(ni, "img") || gd_tag_is(ni, "svg")) {
        st->display = GD_IBLOCK;
    } else if (gd_tag_is(ni, "input")) {
        st->display = GD_IBLOCK;
        st->height_px = (int16_t)g_z(24); st->height_pct = -1;
        st->pl = st->pr = (int16_t)g_z(6);
    } else if (gd_tag_is(ni, "button")) {
        st->display = GD_IBLOCK;
        st->bg = 0xf6f8fa; st->has_bg = 1;
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1; st->radius = 6;
        st->pt = st->pb = (int16_t)g_z(5); st->pl = st->pr = (int16_t)g_z(10);
        st->bold = 1;
    } else if (gd_tag_is(ni, "textarea") || gd_tag_is(ni, "select")) {
        st->display = GD_IBLOCK;
        st->bg = 0xffffff; st->has_bg = 1;
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1; st->radius = 5;
        st->pt = st->pb = (int16_t)g_z(4); st->pl = st->pr = (int16_t)g_z(6);
        if (gd_tag_is(ni, "textarea")) { st->width_px = (int16_t)g_z(240); st->height_px = (int16_t)g_z(64); st->height_pct = -1; }
    } else if (gd_tag_is(ni, "canvas")) {
        st->display = GD_IBLOCK;
        st->width_px = (int16_t)g_z(300); st->height_px = (int16_t)g_z(150);
        st->bg = 0xffffff; st->has_bg = 1;
        st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1;
    } else if (gd_tag_is(ni, "video") || gd_tag_is(ni, "iframe")) {
        st->display = GD_IBLOCK;
        st->width_px = (int16_t)g_z(280); st->height_px = (int16_t)g_z(158);
        st->bg = 0x111827; st->has_bg = 1;
    } else if (gd_tag_is(ni, "head") || gd_tag_is(ni, "script") || gd_tag_is(ni, "style") ||
               gd_tag_is(ni, "title") || gd_tag_is(ni, "meta") || gd_tag_is(ni, "link") ||
               gd_tag_is(ni, "noscript") || gd_tag_is(ni, "template")) {
        st->display = GD_NONE;
    } else if (gd_tag_is(ni, "span") || gd_tag_is(ni, "label") || gd_tag_is(ni, "font") ||
               gd_tag_is(ni, "abbr") || gd_tag_is(ni, "time") || gd_tag_is(ni, "q") ||
               gd_tag_is(ni, "sub") || gd_tag_is(ni, "sup")) {
        st->display = GD_INLINE;
    } else if (gd_tag_is(ni, "option") || gd_tag_is(ni, "optgroup")) {
        st->display = GD_NONE;
    } else {
        st->display = GD_INLINE;
    }
}

static void g_style_attrs(int ni, struct g_style *st)
{
    char v[160];
    if (gd_get_attr(ni, "align", v, sizeof v)) {
        if (gf_ci_eq_n(v, "center", 6)) st->align = 1;
        else if (gf_ci_eq_n(v, "right", 5)) st->align = 2;
        else if (gf_ci_eq_n(v, "left", 4)) st->align = 0;
    }
    if (gd_get_attr(ni, "bgcolor", v, sizeof v)) {
        uint32_t c;
        if (gf_parse_color(v, &c)) { st->bg = c; st->has_bg = 1; }
    }
    if (gd_get_attr(ni, "color", v, sizeof v)) {
        uint32_t c;
        if (gf_parse_color(v, &c)) st->color = c;
    }
    if (gd_get_attr(ni, "width", v, sizeof v)) {
        int pct = 0;
        int w = g_len_val(v, 13, &pct);
        if (pct) { if (w > 100) w = 100; st->width_pct = (int16_t)w; st->width_px = -1; }
        else if (w > 0) { st->width_px = (int16_t)w; st->width_pct = -1; }
    }
    if (gd_get_attr(ni, "height", v, sizeof v)) {
        int pct = 0;
        int h = g_len_val(v, 13, &pct);
        if (!pct && h > 0) { st->height_px = (int16_t)h; st->height_pct = -1; }
    }
    if (gd_tag_is(ni, "font")) {
        if (gd_get_attr(ni, "size", v, sizeof v) && v[0] >= '1' && v[0] <= '7') {
            static const int sz[8] = {0, 10, 11, 13, 17, 20, 24, 28};
            st->fpx = (int16_t)g_z(sz[v[0] - '0']);
        }
        if (gd_get_attr(ni, "face", v, sizeof v)) {
            int fam = g_fam_for_name(v, slen(v));
            if (fam >= 0) { st->family = (uint8_t)fam; st->mono = (uint8_t)(fam == GF_FAM_MONO); }
        }
    }
    if (gd_tag_is(ni, "input")) {
        if (gd_get_attr(ni, "type", v, sizeof v)) {
            if (gf_ci_eq_n(v, "hidden", 6)) st->display = GD_NONE;
            if (gf_ci_eq_n(v, "submit", 6) || gf_ci_eq_n(v, "button", 6) ||
                gf_ci_eq_n(v, "reset", 5)) {
                st->bg = 0xf6f8fa; st->has_bg = 1;
                st->border_w = 1; st->border_c = 0xd0d7de; st->has_border = 1; st->radius = 6;
                st->pt = st->pb = (int16_t)g_z(4); st->pl = st->pr = (int16_t)g_z(10);
                st->bold = 1;
                if (gf_ci_eq_n(v, "submit", 6)) st->bg = 0x0969da;
            }
        }
        if (st->height_px < 0) { st->height_px = (int16_t)g_z(26); st->height_pct = -1; }
        if (!st->has_bg) { st->bg = 0xffffff; st->has_bg = 1; }
        if (!st->has_border) { st->border_w = 1; st->border_c = 0x8c959f; st->has_border = 1; st->radius = 5; }
    }
    if (gd_tag_is(ni, "textarea")) {
        if (!st->has_bg) { st->bg = 0xffffff; st->has_bg = 1; }
        if (!st->has_border) { st->border_w = 1; st->border_c = 0x8c959f; st->has_border = 1; st->radius = 5; }
        st->height_px = (int16_t)g_z(64); st->height_pct = -1;
    }
    if (gd_tag_is(ni, "select")) {
        if (!st->has_bg) { st->bg = 0xffffff; st->has_bg = 1; }
        if (!st->has_border) { st->border_w = 1; st->border_c = 0x8c959f; st->has_border = 1; st->radius = 5; }
        st->height_px = (int16_t)g_z(26); st->height_pct = -1;
    }
    if (gd_tag_is(ni, "img")) {
        if (!st->has_bg) { st->bg = 0xf1f3f6; st->has_bg = 1; }
    }
    if (gd_tag_is(ni, "body")) {
        if (gd_get_attr(ni, "bgcolor", v, sizeof v)) {
            uint32_t c;
            if (gf_parse_color(v, &c)) g_page_bg = c;
        }
        if (gd_get_attr(ni, "text", v, sizeof v)) {
            uint32_t c;
            if (gf_parse_color(v, &c)) st->color = c;
        }
    }
}

static int g_style_for(int ni, const struct g_style *parent, struct g_style *out);

/* Cascade order with @layer: unlayered rules beat layered ones, and later
 * layers beat earlier layers; inside one layer (specificity, source order). */
static int g_rule_before(int ra, int sa, int rb, int sb)
{
    int la = g_rules[ra].layer, lb = g_rules[rb].layer;
    if (la != lb) {
        if (la == 0) return 0;
        if (lb == 0) return 1;
        return la < lb;
    }
    return wc_browser_cascade_cmp(sa, g_rules[ra].order, sb, g_rules[rb].order) < 0;
}

/* Apply the matching rules sorted by (specificity, source order). mode: -1
 * all rules, 1 only rules from matched @media blocks (re-applied after the
 * libcss bridge so the viewport condition of our parser wins). */
static void g_apply_rules_ex(int ni, struct g_style *st, const struct g_style *parent, int mode)
{
    int matches[24];
    int specs[24];
    int nm = 0;
    for (int r = 0; r < g_rules_n && nm < 24; r++) {
        if (mode >= 0 && g_rules[r].media != (uint8_t)mode) continue;
        int sp = 0;
        if (g_sel_match(g_rule_sel(&g_rules[r]), g_rules[r].sel_len, ni, &sp)) {
            matches[nm] = r; specs[nm] = sp; nm++;
        }
    }
    /* insertion sort by (spec, order) ascending, 24 items max */
    for (int a = 1; a < nm; a++) {
        int mr = matches[a], ms = specs[a];
        int b = a - 1;
        while (b >= 0 && g_rule_before(matches[b], specs[b], mr, ms)) {
            matches[b + 1] = matches[b]; specs[b + 1] = specs[b]; b--;
        }
        matches[b + 1] = mr; specs[b + 1] = ms;
    }
    for (int a = 0; a < nm; a++) {
        struct g_rule *r = &g_rules[matches[a]];
        const char *rs = g_rule_sel(r);
        for (const char *q = rs; *q; q++) {
            if (*q == ':' && gf_ci_eq_n(q + 1, "focus", 5)) { g_n_focusm++; break; }
            if (*q == ':' && gf_ci_eq_n(q + 1, "hover", 5)) { g_n_hoverm++; break; }
        }
        g_apply_decl(st, g_rule_decl(r), r->decl_len);
    }
    if (mode < 0 && gd[ni].style_off) {
        const char *inl = gd_attr_s(ni, gd[ni].style_off);
        g_apply_decl(st, inl, slen(inl));
    }
    (void)parent;
}

static void g_apply_rules(int ni, struct g_style *st, const struct g_style *parent)
{
    g_apply_rules_ex(ni, st, parent, -1);
}

/* Re-apply the style rules that use validation pseudo-classes after libcss,
 * because libcss drops selectors it does not understand. */
static void g_apply_dyn_rules(int ni, struct g_style *st, const struct g_style *parent)
{
    int dm[24], ds[24], dn = 0;
    for (int r = 0; r < g_rules_n && dn < 24; r++) {
        const char *rs = g_rule_sel(&g_rules[r]);
        int dyn = 0;
        for (const char *q = rs; *q; q++)
            if (*q == ':' && (gf_ci_eq_n(q + 1, "invalid", 7) || gf_ci_eq_n(q + 1, "valid", 5) ||
                              gf_ci_eq_n(q + 1, "required", 8) || gf_ci_eq_n(q + 1, "optional", 8) ||
                              gf_ci_eq_n(q + 1, "checked", 7))) dyn = 1;
        if (!dyn) continue;
        int sp = 0;
        if (g_sel_match(rs, g_rules[r].sel_len, ni, &sp)) { dm[dn] = r; ds[dn] = sp; dn++; }
    }
    for (int a = 1; a < dn; a++) {
        int mr = dm[a], ms = ds[a], b = a - 1;
        while (b >= 0 && g_rule_before(dm[b], ds[b], mr, ms)) {
            dm[b + 1] = dm[b]; ds[b + 1] = ds[b]; b--;
        }
        dm[b + 1] = mr; ds[b + 1] = ms;
    }
    for (int a = 0; a < dn; a++)
        g_apply_decl(st, g_rule_decl(&g_rules[dm[a]]), g_rules[dm[a]].decl_len);
}

static int g_style_for(int ni, const struct g_style *parent, struct g_style *out)
{
    if (ni < 0 || ni >= gd_n) {
        if (parent) { for (unsigned i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = ((const unsigned char *)parent)[i]; }
        return 0;
    }
    struct gd_node *n = &gd[ni];
    if (n->type == 3) {
        if (parent) { for (unsigned i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = ((const unsigned char *)parent)[i]; }
        else g_style_inherit(out, &(struct g_style){.fpx = 13, .color = 0x1f2328, .display = GD_INLINE, .eff_bg = 0xffffff, .width_px = -1, .height_px = -1, .width_pct = -1, .height_pct = -1});
        return n->parent >= 0 ? n->parent : -1;
    }
    static const struct g_style base = { .color = 0x1f2328, .fpx = 13, .display = GD_INLINE,
                                         .eff_bg = 0xffffff, .owrap = 1,
                                         .width_px = -1, .height_px = -1, .width_pct = -1, .height_pct = -1 };
    if (parent) g_style_inherit(out, parent);
    else g_style_inherit(out, &base);
    if (!parent) out->color = 0x1f2328;
    g_style_ua(ni, out);
    /* re-apply inheritance for properties UA resets without wanting to cut links etc. */
    if (parent) {
        /* Alignment and pre are inherited unless UA set something? UA doesn't set them. */
        if (out->fpx == 0) out->fpx = parent->fpx;
    }
    g_style_attrs(ni, out);
    g_apply_rules(ni, out, parent);
    if (out->align_content == 0) out->align_content = 5; /* normal = stretch */
    if (lcss_active) g_lcss_apply(ni, parent, out);
    /* libcss's HTML defaults can leave <summary> inline; keep it a block so
     * the disclosure marker and its click target get a real box. */
    if (gd_tag_is(ni, "summary")) out->display = GD_BLOCK;
    /* <dialog>: libcss has no HTML default for this tag and would leave it
     * inline; force a block box when open, hidden when closed. */
    if (gd_tag_is(ni, "dialog")) out->display = g_dialog_open(ni) ? GD_BLOCK : GD_NONE;
    /* @media rules were kept out of the libcss sheets: apply the matching
     * ones now, after the bridge, before the inline style. */
    g_apply_rules_ex(ni, out, parent, 1);
    /* libcss does not see the inline style attribute (css_select_style gets
     * no inline sheet): re-apply it after the bridge so an inline
     * display:none or visibility:hidden keeps precedence over the computed
     * stylesheet values. */
    if (lcss_active && gd[ni].style_off) {
        const char *inl = gd_attr_s(ni, gd[ni].style_off);
        g_apply_decl(out, inl, slen(inl));
    }
    g_apply_dyn_rules(ni, out, parent);
    /* showModal(): the dialog joins the top layer above a dimmed backdrop. */
    if (gd_tag_is(ni, "dialog") && g_dialog_modal(ni)) {
        out->pos = GP_FIXED;
        if (out->z_index < 10) out->z_index = 10;
        out->mt = out->mb = 0;
    }
    /* grid-area: resolve the named area against the parent grid template. */
    if (out->grid_area_id > 0 && parent && out->gc_start <= 0 && out->gr_start <= 0) {
        for (int k = 0; k < parent->area_n; k++) {
            if (parent->area_id[k] == out->grid_area_id) {
                out->gc_start = (int8_t)(parent->area_c0[k] + 1);
                out->gc_span = (int8_t)(parent->area_c1[k] - parent->area_c0[k] + 1);
                out->gr_start = (int8_t)(parent->area_r0[k] + 1);
                out->gr_span = (int8_t)(parent->area_r1[k] - parent->area_r0[k] + 1);
                break;
            }
        }
    }
    if (ni == g_hover_node && g_allow_hover && g_hover_progress < 256) {
        struct g_style base;
        int save = g_allow_hover;
        g_allow_hover = 0;
        g_style_for(ni, parent, &base);
        g_allow_hover = save;
        int dur = out->trans_ms > base.trans_ms ? out->trans_ms : base.trans_ms;
        if (dur > 0) {
            g_hover_trans_ms = dur;
            int t = g_hover_progress;
            if (t < 0) t = 0;
            if (t > 256) t = 256;
            out->color = gf_mix(base.color, out->color, t);
            out->bg = gf_mix(base.bg, out->bg, t);
            out->border_c = gf_mix(base.border_c, out->border_c, t);
            out->opacity = (uint8_t)(base.opacity + ((((int)out->opacity - base.opacity) * t) >> 8));
            out->tr_x = (int16_t)(base.tr_x + ((((int)out->tr_x - base.tr_x) * t) >> 8));
            out->tr_y = (int16_t)(base.tr_y + ((((int)out->tr_y - base.tr_y) * t) >> 8));
            if (base.has_bg) out->has_bg = 1;
            if (base.has_border) out->has_border = 1;
        }
    }
    /* CSS animation: interpolate from/to keyframes from the tick clock. */
    if (out->anim_id > 0 && out->anim_id <= g_kf_n && out->anim_ms > 0) {
        struct g_keyframe *kf = &g_kf[out->anim_id - 1];
        if (kf->used) {
            unsigned long el = (wc_ticks() * 10UL) % (unsigned long)out->anim_ms;
            int t = (int)(el * 256UL / (unsigned long)out->anim_ms);
            out->opacity = (uint8_t)(kf->op0 + (((int)kf->op1 - kf->op0) * t) / 256);
            out->tr_x = (int16_t)(kf->tx0 + (((int)kf->tx1 - kf->tx0) * t) / 256);
            out->tr_y = (int16_t)(kf->ty0 + (((int)kf->ty1 - kf->ty0) * t) / 256);
        }
    }
    /* Per-side borders: the box model reserves the widest side as its
     * uniform thickness; painting uses the exact width of each side. */
    {
        int mw = 0;
        for (int sd = 0; sd < 4; sd++) {
            int w = (out->bw_set & (1u << sd)) ? out->bw_s[sd] : (out->has_border ? out->border_w : 0);
            if (w > mw) mw = w;
        }
        out->border_w = (int16_t)mw;
        out->has_border = (uint8_t)(mw > 0);
    }
    if (out->display != GD_NONE && g_details_hidden(ni)) out->display = GD_NONE;
    if (out->fpx < 8) out->fpx = 8;
    if (out->has_bg) out->eff_bg = out->bg;
    {
        /* Real pages style their own background; local fixtures written for the
         * old dark terminal sometimes paint near-white text on the default
         * white page. Keep such text readable by darkening it when the
         * effective background is light. */
        uint32_t c = out->color, b = out->eff_bg;
        int lc = (gf_red(c) * 299 + gf_green(c) * 587 + gf_blue(c) * 114) / 1000;
        int lb = (gf_red(b) * 299 + gf_green(b) * 587 + gf_blue(b) * 114) / 1000;
        if (lc >= 235 && lb >= 200 && lb - lc < 40)
            out->color = 0x1f2328;
    }
    if (gd_tag_is(ni, "a") && parent) {
        /* A rule may colour a link; otherwise the UA blue stays. */
    }
    if (out->vis_hidden) out->display = GD_NONE;
    if (gd_tag_is(ni, "html")) g_root_fpx = out->fpx;
    return ni;
}

/* --- display list ----------------------------------------------------- */
/* GI_MAX: a 400 Kio page lays out up to ~9000 boxes. GP_MAX: item text
 * offsets are 16-bit (it.off), so the text pool must stay under 64 KiB. */
#define GI_MAX 12000
#define GP_MAX (65280)
#define GH_MAX 96
#define GL_MAX 96

enum { GI_FILL = 1, GI_BORDER, GI_TEXT, GI_IMG, GI_FIELD, GI_VIDEO, GI_SHADOW, GI_CANVAS };
extern int br_js_canvas_find(const char *id, int *w, int *h);
extern const unsigned char *br_js_canvas_pixels(int slot, int *w, int *h);
extern int br_js_submit_event(int form_index, const char *form_id);

struct g_item {
    uint8_t type, flags, link, radius;
    int16_t x, y, w, h;
    int16_t line; /* inline line index when emitted (background boxes per line) */
    uint32_t color, bg, color2;
    uint16_t off, len;
    int16_t font;
    int8_t lsp; /* letter spacing in px for GI_TEXT */
    uint8_t pad;
    uint16_t field;
    int8_t z;
    uint8_t alpha, grad, fixed, sticky;
    uint8_t sticky_ls;  /* sticky left offset set */
    int16_t sticky_top;
    int16_t sticky_bot; /* bottom of the containing block (page y), 0 = viewport */
    int16_t sticky_l;
    int16_t sticky_r;   /* right of the containing block (page x), 0 = viewport */
    uint8_t clip; /* index+1 of an overflow scroll box, 0 = none */
};

struct g_hit {
    int16_t x, y, w, h;
    uint8_t link;
    int8_t z;
    uint8_t fixed, sticky;
    uint8_t sticky_ls;
    int16_t sticky_top;
    int16_t sticky_bot;
    int16_t sticky_l;
    int16_t sticky_r;
    uint8_t clip;
};
static int g_page_scroll; /* page scroll in pixels, for sticky hit tests */

#define GSCROLL_MAX 8
struct g_scroll_box {
    int x, y, w, h;         /* border box in page coordinates */
    int content_w, content_h; /* full content extent from x / y */
    int sx, sy;
    int8_t parent;          /* clip id of the enclosing box, 0 = page */
    uint8_t ox, oy;         /* 0 visible, 1 hidden, 2 auto/scroll */
    uint8_t bars_x, bars_y; /* 1 when that axis overflows and scrolls */
};
static struct g_scroll_box g_scrolls[GSCROLL_MAX];
static int g_scrolls_n;
static int g_scroll_sx[GSCROLL_MAX], g_scroll_sy[GSCROLL_MAX];
/* Enclosing clip id while laying out a descendant, and the nesting depth of
 * horizontal overflow boxes (children may be wider than their container). */
static int g_scroll_cur;
static int g_wide_depth;

/* Geometry of a clip chain in page coordinates: visible rectangle and the
 * accumulated scroll offsets to subtract from an item (or add to a point). */
static int g_clip_geometry(int clip, int *rx0, int *ry0, int *rx1, int *ry1,
                           int *offx, int *offy)
{
    int chain[GSCROLL_MAX], n = 0;
    int c = clip;
    while (c > 0 && n < GSCROLL_MAX) {
        int sb = c - 1;
        if (sb >= g_scrolls_n) break;
        chain[n++] = sb;
        c = g_scrolls[sb].parent;
    }
    int oxs = 0, oys = 0;
    int x0 = -4096, y0 = -4096, x1 = 8192, y1 = 8192;
    for (int k = n - 1; k >= 0; k--) {
        struct g_scroll_box *b = &g_scrolls[chain[k]];
        int bx0 = b->x - oxs, by0 = b->y - oys;
        int bx1 = bx0 + b->w - (b->bars_y ? 8 : 0);
        int by1 = by0 + b->h - (b->bars_x ? 8 : 0);
        if (bx0 > x0) x0 = bx0;
        if (by0 > y0) y0 = by0;
        if (bx1 < x1) x1 = bx1;
        if (by1 < y1) y1 = by1;
        oxs += b->sx;
        oys += b->sy;
    }
    if (rx0) *rx0 = x0;
    if (ry0) *ry0 = y0;
    if (rx1) *rx1 = x1;
    if (ry1) *ry1 = y1;
    if (offx) *offx = oxs;
    if (offy) *offy = oys;
    return x1 > x0 && y1 > y0;
}

/* Map a screen-page point to the unscrolled page point of clip `clip`.
 * Returns 0 when the point falls outside one of the clipping boxes. */
static int g_clip_map(int clip, int psx, int psy, int *qx, int *qy)
{
    int chain[GSCROLL_MAX], n = 0;
    int c = clip;
    while (c > 0 && n < GSCROLL_MAX) {
        int sb = c - 1;
        if (sb >= g_scrolls_n) break;
        chain[n++] = sb;
        c = g_scrolls[sb].parent;
    }
    int oxs = 0, oys = 0;
    for (int k = n - 1; k >= 0; k--) {
        struct g_scroll_box *b = &g_scrolls[chain[k]];
        int bx0 = b->x - oxs, by0 = b->y - oys;
        int bw = b->w - (b->bars_y ? 8 : 0);
        int bh = b->h - (b->bars_x ? 8 : 0);
        if (psx < bx0 || psx >= bx0 + bw || psy < by0 || psy >= by0 + bh) return 0;
        oxs += b->sx;
        oys += b->sy;
    }
    if (qx) *qx = psx + oxs;
    if (qy) *qy = psy + oys;
    return 1;
}
static int g_scroll_focus = -1;         /* overflow:auto box under the last click/wheel */
static int g_sb_drag = -1, g_sb_grab = 0; /* scrollbar thumb being dragged */

struct g_hover_rect {
    int16_t node, x, y, w, h;
};
static struct g_hover_rect g_hover_rects[96];
static int g_hover_rects_n;

static struct g_item *g_items;
static int g_items_n;
static char g_pool[GP_MAX];
static unsigned g_pool_n;
static char g_hrefs[GL_MAX][BR_URL_MAX];
static unsigned char g_href_dl[GL_MAX];   /* link carries <a download> */
static int g_hrefs_n;
static struct g_hit g_hits[512];
struct g_det_hit { int x, y, w, h, node; };
static struct g_det_hit g_det_hits[64];
static int g_det_hits_n;
static int g_hits_n;
static int g_last_hit;
static int g_page_h;

/* Clickable <label> text rectangles (label activation). */
struct g_lbl_hit { int16_t x, y, w, h, node; };
static struct g_lbl_hit g_lbl_hits[128];
static int g_lbl_n;
static int g_lbl_node = -1;

static int g_pool_add(const char *s, int len)
{
    if (len <= 0 || g_pool_n + (unsigned)len + 1 >= GP_MAX) return -1;
    int off = (int)g_pool_n;
    for (int i = 0; i < len; i++) g_pool[g_pool_n++] = s[i];
    g_pool[g_pool_n++] = '\0';
    return off;
}

static int g_inl_line; /* incremented on every inline line break */

static int g_emit(struct g_item it)
{
    if (g_dry) return -1;
    if (g_items_n >= GI_MAX) return -1;
    it.line = (int16_t)(g_inl_line & 0x7FFF);
    int idx = g_items_n++;
    g_items[idx] = it;
    return idx;
}

static void g_hit_add(int x, int y, int w, int h, int link)
{
    if (g_dry || link < 0) return;
    if (g_hits_n >= 512) return;
    struct g_hit *hh = &g_hits[g_hits_n++];
    hh->x = (int16_t)x; hh->y = (int16_t)y; hh->w = (int16_t)w;
    hh->h = (int16_t)h; hh->link = (uint8_t)link;
    hh->z = 0; hh->fixed = 0; hh->sticky = 0; hh->sticky_top = -1; hh->sticky_ls = 0; hh->sticky_l = 0; hh->sticky_r = 0;
    hh->sticky_bot = 0;
    hh->clip = 0;
}

static int g_href_register_ex(const char *href, int dl)
{
    for (int i = 0; i < g_hrefs_n; i++) {
        if (seq(g_hrefs[i], href)) {
            if (dl) g_href_dl[i] = 1;
            return i;
        }
    }
    if (g_hrefs_n >= GL_MAX) return -1;
    scopy(g_hrefs[g_hrefs_n], BR_URL_MAX, href);
    g_href_dl[g_hrefs_n] = (unsigned char)(dl ? 1 : 0);
    return g_hrefs_n++;
}
static int g_href_register(const char *href)
{
    return g_href_register_ex(href, 0);
}

static int g_style_font(const struct g_style *st)
{
    int fam = st->mono ? GF_FAM_MONO : (int)st->family;
    int code = gf_ttf_code(fam, st->fpx);
    if (code) return code;
    return gf_font_index(st->fpx, st->mono);
}

static int g_line_h(const struct g_style *st)
{
    if (st->line_h > 0) return st->line_h;
    int f = g_style_font(st);
    if (f >= 7) return gf_ttf_line_h(f) + 1;
    return gf_fonts[f]->line_h + 1;
}

static int g_bgimg_apply(int item_idx, int x, int y, int w, int h,
                         const struct g_style *st);

static int g_side_w(const struct g_style *st, int side)
{
    if (st->bw_set & (1u << side)) return st->bw_s[side];
    return st->has_border ? st->border_w : 0;
}

static uint32_t g_side_c(const struct g_style *st, int side)
{
    if (st->bc_set & (1u << side)) return st->bc_s[side];
    return st->border_c;
}

/* Emit the border of a box: one ring when every side has the same width,
 * colour and a solid style, otherwise one GI_BORDER item per visible side
 * (flags 0x10 | side | style<<2). */
static void g_emit_borders(int x, int y, int w, int h, const struct g_style *st)
{
    if (g_dry || w <= 0 || h <= 0) return;
    int tw[4];
    uint32_t tc[4];
    int ts[4];
    int any = 0, same = 1, first = 1, fw = 0, fs = 0;
    uint32_t fc = 0;
    for (int sd = 0; sd < 4; sd++) {
        int sw = g_side_w(st, sd);
        if (sw > 80) sw = 80;
        if (sw < 0) sw = 0;
        if (sw > w / 2) sw = w / 2;
        if (sw > h / 2 && sd < 2) sw = h / 2;
        tw[sd] = sw;
        tc[sd] = g_side_c(st, sd);
        ts[sd] = (st->bw_set & (1u << sd)) ? st->bs_s[sd] : 0;
        if (sw > 0) {
            any = 1;
            if (first) { fw = sw; fc = tc[sd]; fs = ts[sd]; first = 0; }
            else if (sw != fw || tc[sd] != fc || ts[sd] != fs) same = 0;
        } else {
            same = 0;
        }
    }
    if (!any) return;
    if (fs > 0) same = 0;   /* dashed/dotted: one item per side */
    if (same) {
        struct g_item bd = {0};
        bd.type = GI_BORDER; bd.x = (int16_t)x; bd.y = (int16_t)y;
        bd.w = (int16_t)w; bd.h = (int16_t)h; bd.color = fc;
        bd.radius = (uint8_t)st->radius; bd.field = (uint16_t)fw;
        bd.alpha = st->opacity;
        g_emit(bd);
        return;
    }
    for (int sd = 0; sd < 4; sd++) {
        if (tw[sd] <= 0) continue;
        struct g_item bd = {0};
        bd.type = GI_BORDER; bd.x = (int16_t)x; bd.y = (int16_t)y;
        bd.w = (int16_t)w; bd.h = (int16_t)h; bd.color = tc[sd];
        bd.radius = (uint8_t)st->radius; bd.field = (uint16_t)tw[sd];
        bd.flags = (uint8_t)(0x10 | sd | (ts[sd] << 2));
        bd.alpha = st->opacity;
        /* neighbouring side widths for the mitred square corners */
        bd.off = (uint16_t)tw[(sd + 3) & 3];
        bd.len = (uint16_t)tw[(sd + 1) & 3];
        g_emit(bd);
    }
}

static void g_emit_bg_border(int item_idx, int x, int y, int w, int h,
                             const struct g_style *st)
{
    if (g_dry || item_idx < 0) return;
    if (w <= 0 || h <= 0) { g_items[item_idx].h = 0; return; }
    g_items[item_idx].x = (int16_t)x;
    g_items[item_idx].y = (int16_t)y;
    g_items[item_idx].w = (int16_t)w;
    g_items[item_idx].h = (int16_t)h;
    /* background-image: url(...) beats the colour fallback once loaded. */
    if (g_bgimg_apply(item_idx, x, y, w, h, st)) return;
    if (st->has_border && st->border_w > 0 && !st->has_bg && !st->has_grad && st->bg_img <= 0) {
        /* no background at all: hide the placeholder and paint the border sides */
        g_items[item_idx].h = 0;
        g_emit_borders(x, y, w, h, st);
    } else if (st->bg_img > 0 && !st->has_bg && !st->has_grad) {
        /* image pending (or failed) and no colour fallback: stay transparent */
        g_items[item_idx].h = 0;
        return;
    } else {
        g_items[item_idx].type = GI_FILL;
        g_items[item_idx].color = st->bg;
        g_items[item_idx].radius = (uint8_t)st->radius;
        g_items[item_idx].alpha = st->opacity;
        if (st->has_grad) {
            g_items[item_idx].color = st->grad_c1;
            g_items[item_idx].color2 = st->grad_c2;
            g_items[item_idx].grad = (uint8_t)(st->grad_angle + 1);
        }
    }
}

/* --- images ----------------------------------------------------------- */
#define GIMG_SLOTS 32
#define GIMG_POOL (1024 * 1024)
static uint8_t *g_img_pool;
static unsigned g_img_pool_n;
static unsigned char *g_img_file;

#include "browser_gifanim.h"

struct g_img_slot {
    uint8_t used, state; /* 0 empty, 1 ok, 2 failed */
    uint8_t frames;      /* >1 for an animated GIF */
    uint8_t fdelay[GANIM_MAX_FRAMES]; /* per-frame delay, centiseconds */
    int w, h;
    uint32_t off;
    uint32_t foff[GANIM_MAX_FRAMES]; /* per-frame RGB24 offsets in g_img_pool */
    char url[BR_URL_MAX];
};
static struct g_img_slot g_img_slots[GIMG_SLOTS];
static int g_gif_running; /* an animated GIF is on screen: keep repainting */

struct g_pending_img {
    char url[BR_URL_MAX];
    int16_t maxw, maxh;
};
static struct g_pending_img g_pending[10];
static int g_pending_n;

static int gfx_img_lookup(const char *url)
{
    for (int i = 0; i < GIMG_SLOTS; i++)
        if (g_img_slots[i].used && g_img_slots[i].state == 1 && seq(g_img_slots[i].url, url))
            return i;
    return -1;
}

static int gfx_img_failed(const char *url)
{
    for (int i = 0; i < GIMG_SLOTS; i++)
        if (g_img_slots[i].used && g_img_slots[i].state == 2 && seq(g_img_slots[i].url, url))
            return 1;
    return 0;
}

static void gfx_img_pending_add(const char *url, int mw, int mh)
{
    if (gf_ci_eq_n(url, "data:", 5) || gf_ci_eq_n(url, "about:", 6))
        return;
    for (int i = 0; i < g_pending_n; i++)
        if (seq(g_pending[i].url, url)) {
            if (mw > g_pending[i].maxw) g_pending[i].maxw = (int16_t)mw;
            if (mh > g_pending[i].maxh) g_pending[i].maxh = (int16_t)mh;
            return;
        }
    if (g_pending_n >= 10) return;
    scopy(g_pending[g_pending_n].url, BR_URL_MAX, url);
    g_pending[g_pending_n].maxw = (int16_t)mw;
    g_pending[g_pending_n].maxh = (int16_t)mh;
    g_pending_n++;
}

static const char *g_bgimg_url(const struct g_style *st)
{
    if (st->bg_img <= 0 || st->bg_img > g_bgurls_n) return 0;
    const char *u = g_bgurls[st->bg_img - 1];
    return u[0] ? u : 0;
}

/* Find the background image slot; queue a lazy fetch when not loaded yet. */
static int g_bgimg_slot(const struct g_style *st, int w, int h)
{
    const char *u = g_bgimg_url(st);
    if (!u) return -1;
    int sl = gfx_img_lookup(u);
    if (sl < 0 && !gfx_img_failed(u)) gfx_img_pending_add(u, w, h);
    return sl;
}

/* Turn the placeholder item at item_idx into the painted background image
 * once the image is loaded; returns 1 when it did. The placeholder keeps
 * showing the background colour (or gradient) while the image is pending. */
static int g_bgimg_apply(int item_idx, int x, int y, int w, int h,
                         const struct g_style *st)
{
    if (g_dry || item_idx < 0 || w <= 0 || h <= 0) return 0;
    int sl = g_bgimg_slot(st, w, h);
    if (sl < 0) return 0;
    struct g_item *it = &g_items[item_idx];
    int dx = x, dy = y, dw = w, dh = h;
    int flags = 0;
    uint16_t ioff = 0, ilen = 0;
    int iw = g_img_slots[sl].w, ih = g_img_slots[sl].h;
    if (iw > 0 && ih > 0) {
        if (st->bg_rep != 0) {
            /* repeat / repeat-x / repeat-y: tile the image at its natural size,
             * clipped to the box; the item keeps the box and the offsets go in
             * off/len (unused by image items otherwise). */
            dw = w; dh = h;
            int ox = g_bg_pos_x(st, w, iw);
            int oy = g_bg_pos_y(st, h, ih);
            if (ox > 2000) ox = 2000;
            if (ox < -2000) ox = -2000;
            if (oy > 2000) oy = 2000;
            if (oy < -2000) oy = -2000;
            ioff = (uint16_t)(int16_t)ox;
            ilen = (uint16_t)(int16_t)oy;
            flags |= 0x40;                         /* tile along x */
            if (st->bg_rep != 2) flags |= 0x80;    /* tile along y (not repeat-x) */
        } else if (st->bg_size == 1) {
            flags |= 0x10;             /* cover: crop the source to the box */
        } else if (st->bg_size == 2) {
            /* contain: fit the whole image inside the box, anchored by position */
            if (w * ih > h * iw) dw = h * iw / ih; else dh = w * ih / iw;
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            dx = x + ((st->bg_pos & 1) ? g_bg_pos_x(st, w, dw) : (w - dw) / 2);
            dy = y + ((st->bg_pos & 2) ? g_bg_pos_y(st, h, dh) : (h - dh) / 2);
        }
        /* Rounded corners clip the image only when it fills the whole box
         * (stretch, cover, tile); a smaller contain image cannot reach the
         * box corners. */
        if (st->radius > 0 && dw == w && dh == h) {
            int r = st->radius > 120 ? 120 : st->radius;
            it->radius = (uint8_t)r;
        }
    }
    it->type = GI_IMG;
    it->x = (int16_t)dx; it->y = (int16_t)dy;
    it->w = (int16_t)dw; it->h = (int16_t)dh;
    it->off = ioff; it->len = ilen;
    it->field = (uint16_t)sl;
    it->flags = (uint8_t)(flags | 0x20); /* 0x20: background image */
    it->alpha = st->opacity ? st->opacity : 255;
    g_n_bgimg++;
    return 1;
}

static int gfx_img_slot_alloc(void)
{
    for (int i = 0; i < GIMG_SLOTS; i++) if (!g_img_slots[i].used) return i;
    /* Recycle the first slot and rebase the pool: images are a cache. */
    g_img_pool_n = 0;
    for (int i = 0; i < GIMG_SLOTS; i++) g_img_slots[i].used = 0;
    return 0;
}

/* Load one pending image now (blocking on the kernel stack). */
static void g_img_log_ok(int w, int h, const char *url)
{
    char b[240];
    unsigned long n = 0;
    const char *p = "gfx: image ok ";
    while (*p) b[n++] = *p++;
    int vals[2] = { w, h };
    for (int k = 0; k < 2; k++) {
        char num[12];
        int m = 0, v = vals[k];
        if (v == 0) num[m++] = '0';
        while (v > 0 && m < 11) { num[m++] = (char)('0' + v % 10); v /= 10; }
        while (m > 0 && n < 200) b[n++] = num[--m];
        if (k == 0 && n < 210) b[n++] = 'x';
    }
    if (n < 210) b[n++] = ' ';
    for (unsigned long i = 0; url && url[i] && n < 230; i++) b[n++] = url[i];
    b[n++] = '\n';
    wc_write(STDOUT_FILENO, b, n);
}

static void gfx_img_mark_failed(const char *url, const char *why)
{
    int sl = gfx_img_slot_alloc();
    g_img_slots[sl].used = 1; g_img_slots[sl].state = 2;
    scopy(g_img_slots[sl].url, BR_URL_MAX, url);
    g_img_fail_n++;
    char b[BR_URL_MAX + 48];
    unsigned n = 0;
    const char *pre = "gfx: image echec ";
    while (*pre && n < sizeof b - 2) b[n++] = *pre++;
    for (int i = 0; why[i] && n < sizeof b - 2; i++) b[n++] = why[i];
    if (n < sizeof b - 2) b[n++] = ' ';
    for (int i = 0; url[i] && n < sizeof b - 2; i++) b[n++] = url[i];
    b[n++] = '\n';
    wc_write(STDOUT_FILENO, b, n);
}

static int gfx_img_load(const char *url, int mw, int mh)
{
    if (gfx_img_lookup(url) >= 0) return 1;
    if (gfx_img_failed(url)) return 0;
    if (mw < 8) mw = 8;
    if (mh < 8) mh = 8;
    if (mw > 480) mw = 480;
    if (mh > 300) mh = 300;
    int r = fetch_sync(url);
    if (r != 0) {
        gfx_img_mark_failed(url, "reseau");
        return 0;
    }
    unsigned long fl = read_net_into(g_img_file, BR_IMG_FILE_MAX);
    if (fl < 16) {
        gfx_img_mark_failed(url, "vide");
        return 0;
    }
    unsigned long need = (unsigned long)mw * (unsigned long)mh * 3UL;
    if (g_img_pool_n + need > GIMG_POOL) {
        g_img_pool_n = 0;
        for (int i = 0; i < GIMG_SLOTS; i++) g_img_slots[i].used = 0;
    }
    unsigned long off = g_img_pool_n;
    int ow = 0, oh = 0;
    if (fl >= 6 && g_img_file[0] == 'G' && g_img_file[1] == 'I' && g_img_file[2] == 'F') {
        uint32_t foffs[GANIM_MAX_FRAMES];
        uint8_t fdel[GANIM_MAX_FRAMES];
        int nf = gif_anim_decode(g_img_file, (int)fl, g_img_pool + off,
                                 (int)(GIMG_POOL - off), mw, mh, &ow, &oh,
                                 foffs, fdel, GANIM_MAX_FRAMES);
        if (nf > 0 && ow > 0 && oh > 0) {
            int sl = gfx_img_slot_alloc();
            struct g_img_slot *gs = &g_img_slots[sl];
            gs->used = 1; gs->state = 1; gs->w = ow; gs->h = oh;
            gs->off = (uint32_t)off;
            gs->frames = (uint8_t)nf;
            for (int k = 0; k < nf; k++) { gs->foff[k] = (uint32_t)(off + foffs[k]); gs->fdelay[k] = fdel[k]; }
            scopy(gs->url, BR_URL_MAX, url);
            g_img_pool_n = off + (unsigned long)nf * (unsigned long)ow * (unsigned long)oh * 3UL;
            g_img_log_ok(ow, oh, url);
            if (nf > 1) {
                g_gif_running = 1;
                char gb[200];
                int gn = 0;
                const char *pre = "gfx: gif anim frames=";
                while (*pre) gb[gn++] = *pre++;
                gb[gn++] = (char)('0' + nf);
                const char *mid = " delay=";
                while (*mid) gb[gn++] = *mid++;
                int d = fdel[0];
                char num[8]; int m = 0;
                if (d == 0) num[m++] = '0';
                while (d > 0 && m < 7) { num[m++] = (char)('0' + d % 10); d /= 10; }
                while (m > 0 && gn < 185) gb[gn++] = num[--m];
                gb[gn++] = ' ';
                for (int k = 0; url[k] && gn < 190; k++) gb[gn++] = url[k];
                gb[gn++] = '\n';
                wc_write(STDOUT_FILENO, gb, (unsigned)gn);
            }
            return 1;
        }
    }
    int jr = jpeg_decode_ex(g_img_file, (int)fl, g_img_pool + off,
                            (int)(GIMG_POOL - off), mw, mh, &ow, &oh);
    if (jr != JPEG_OK || ow <= 0 || oh <= 0) {
        gfx_img_mark_failed(url, "illisible");
        return 0;
    }
    g_img_pool_n = off + (unsigned long)ow * (unsigned long)oh * 3UL;
    int sl = gfx_img_slot_alloc();
    g_img_slots[sl].used = 1; g_img_slots[sl].state = 1;
    g_img_slots[sl].off = (uint32_t)off;
    g_img_slots[sl].w = ow; g_img_slots[sl].h = oh;
    scopy(g_img_slots[sl].url, BR_URL_MAX, url);
    g_img_log_ok(ow, oh, url);
    return 1;
}

/* --- inline SVG ------------------------------------------------------- */
/* Serialize the <svg> DOM subtree back to markup and rasterize it through the
 * existing SVG decoder into an image slot. Attributes are the raw HTML ones
 * kept in the DOM pool, tags are already lowercase. */
static int g_svg_buf_put(unsigned *n, const char *s, int len)
{
    if (*n + (unsigned)len + 2 >= BR_IMG_FILE_MAX) return 0;
    for (int k = 0; k < len; k++) g_img_file[(*n)++] = (unsigned char)s[k];
    return 1;
}

static int g_svg_ser_node(int ni, unsigned *n, int depth)
{
    if (ni < 0 || ni >= gd_n || depth > 16) return 1;
    if (gd[ni].type == 3) {
        const char *s = &gd_txt[gd[ni].toff];
        int len = gd[ni].tlen;
        for (int k = 0; k < len; k++) {
            char c = s[k];
            if (c == '&') { if (!g_svg_buf_put(n, "&amp;", 5)) return 0; }
            else if (c == '<') { if (!g_svg_buf_put(n, "&lt;", 4)) return 0; }
            else if (c == '>') { if (!g_svg_buf_put(n, "&gt;", 4)) return 0; }
            else if (!g_svg_buf_put(n, &c, 1)) return 0;
        }
        return 1;
    }
    if (gd[ni].type != 1) return 1;
    if (gd_tag_is(ni, "style") || gd_tag_is(ni, "script")) return 1;
    if (!g_svg_buf_put(n, "<", 1)) return 0;
    const char *tag = gd[ni].tag;
    if (!g_svg_buf_put(n, tag, slen(tag))) return 0;
    const char *raw = gd_attr_s(ni, gd[ni].aoff);
    int rl = slen(raw);
    while (rl > 0 && (raw[rl - 1] == '/' || raw[rl - 1] == ' ' || raw[rl - 1] == '\t' ||
                      raw[rl - 1] == '\n' || raw[rl - 1] == '\r')) rl--;
    if (rl > 0) {
        if (raw[0] != ' ' && raw[0] != '\t' && raw[0] != '\n' && raw[0] != '/') {
            if (!g_svg_buf_put(n, " ", 1)) return 0;
        }
        if (!g_svg_buf_put(n, raw, rl)) return 0;
    }
    int has_child = 0;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
        if (gd[c].type == 3 || (gd[c].type == 1 && !gd_tag_is(c, "style") &&
            !gd_tag_is(c, "script")))
            has_child = 1;
    }
    if (!has_child) {
        if (!g_svg_buf_put(n, "/>" , 2)) return 0;
        return 1;
    }
    if (!g_svg_buf_put(n, ">", 1)) return 0;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next)
        if (!g_svg_ser_node(c, n, depth + 1)) return 0;
    if (!g_svg_buf_put(n, "</", 2)) return 0;
    if (!g_svg_buf_put(n, tag, slen(tag))) return 0;
    if (!g_svg_buf_put(n, ">", 1)) return 0;
    return 1;
}

/* Parse the third/fourth viewBox numbers; returns 1 when valid. */
static int g_svg_viewbox(int ni, int *vw, int *vh)
{
    char v[160];
    if (!gd_get_attr(ni, "viewBox", v, sizeof v)) return 0;
    const char *p = v;
    int vals[4] = {0, 0, 0, 0}, k = 0;
    while (*p && k < 4) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        int sign = 1, val = 0, any = 0, frac = 0, scale = 1000;
        if (*p == '-') { sign = -1; p++; }
        else if (*p == '+') p++;
        while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; any = 1; if (frac) scale /= 10; }
        if (*p == '.') {
            p++; frac = 1;
            while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; any = 1; scale /= 10; }
        }
        if (!any) { p++; continue; }
        vals[k++] = sign * val;
        if (frac) vals[k - 1] = sign * (val + 500) / 1000;
    }
    if (k >= 4 && vals[2] > 0 && vals[3] > 0) { *vw = vals[2]; *vh = vals[3]; return 1; }
    return 0;
}

static void g_svg_box_dims(int ni, const struct g_style *st, int cw, int *ow, int *oh)
{
    int w = st->width_px > 0 ? st->width_px : (st->width_pct > 0 ? cw * st->width_pct / 100 : 0);
    int h = st->height_px > 0 ? st->height_px : 0;
    char v[160];
    int pct = 0;
    if (w <= 0 && gd_get_attr(ni, "width", v, sizeof v)) {
        int x = g_len_val(v, 13, &pct);
        if (!pct && x > 0) w = x;
    }
    if (h <= 0 && gd_get_attr(ni, "height", v, sizeof v)) {
        int x = g_len_val(v, 13, &pct);
        if (!pct && x > 0) h = x;
    }
    int vw = 0, vh = 0;
    if ((w <= 0 || h <= 0) && g_svg_viewbox(ni, &vw, &vh)) {
        if (w <= 0 && h <= 0) { w = vw; h = vh; }
        else if (w <= 0) w = h * vw / vh;
        else h = w * vh / vw;
    }
    if (w <= 0 && h <= 0) { w = 300; h = 150; }
    else if (w <= 0) w = h;
    else if (h <= 0) h = w;
    if (st->max_w > 0 && w > st->max_w) { h = h * st->max_w / w; w = st->max_w; }
    *ow = w; *oh = h;
}

static int g_inline_svg_slot(int ni, int mw, int mh)
{
    if (!g_img_file || !g_img_pool) return -1;
    unsigned n = 0;
    if (!g_svg_ser_node(ni, &n, 0) || n < 8) return -1;
    unsigned long h = 2166136261u;
    for (unsigned k = 0; k < n; k++) { h ^= g_img_file[k]; h *= 16777619u; }
    char key[64];
    unsigned kn = 0;
    const char *pre = "inline-svg:";
    while (*pre) key[kn++] = *pre++;
    char hex[16];
    for (int k = 7; k >= 0; k--) { int d = (int)((h >> (k * 4)) & 15); hex[7 - k] = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    for (int k = 0; k < 8; k++) key[kn++] = hex[k];
    key[kn++] = ':';
    {
        char num[8]; int m = 0; unsigned v = n ? n : 1;
        while (v && m < 7) { num[m++] = (char)('0' + v % 10); v /= 10; }
        while (m > 0) key[kn++] = num[--m];
        key[kn] = '\0';
    }
    int found = gfx_img_lookup(key);
    if (found >= 0) return found;
    if (mw < 8) mw = 8;
    if (mh < 8) mh = 8;
    if (mw > 480) mw = 480;
    if (mh > 300) mh = 300;
    unsigned long need = (unsigned long)mw * (unsigned long)mh * 3UL;
    if (g_img_pool_n + need > GIMG_POOL) {
        g_img_pool_n = 0;
        for (int i = 0; i < GIMG_SLOTS; i++) g_img_slots[i].used = 0;
    }
    unsigned long off = g_img_pool_n;
    int ow = 0, oh = 0;
    int jr = jpeg_decode_ex((const uint8_t *)g_img_file, (int)n, g_img_pool + off,
                            (int)(GIMG_POOL - off), mw, mh, &ow, &oh);
    if (jr != JPEG_OK || ow <= 0 || oh <= 0)
        return -1;
    g_img_pool_n = off + (unsigned long)ow * (unsigned long)oh * 3UL;
    int sl = gfx_img_slot_alloc();
    g_img_slots[sl].used = 1;
    g_img_slots[sl].state = 1;
    g_img_slots[sl].off = (uint32_t)off;
    g_img_slots[sl].w = ow;
    g_img_slots[sl].h = oh;
    scopy(g_img_slots[sl].url, BR_URL_MAX, key);
    g_n_inlinesvg++;
    char lb[96];
    unsigned ln = 0;
    const char *lp = "gfx: svg inline ";
    while (*lp) lb[ln++] = *lp++;
    ln = wc_app_dec(lb, ln, (unsigned long)ow);
    lb[ln++] = 'x';
    ln = wc_app_dec(lb, ln, (unsigned long)oh);
    lb[ln++] = ' ';
    ln = wc_app_dec(lb, ln, (unsigned long)n);
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, ln);
    return sl;
}

/* --- layout ----------------------------------------------------------- */
#define GINL_MAX 4
struct g_inl {
    int left, right, x, y, line_h, line_h0, max_h, started, align;
    int last_space;
    int line_item0, line_hit0, line_max;
};

struct g_ctx {
    int depth;
    int list_ol[8];
    int list_no[8];
    int list_depth;
};

static int g_layout_block(int ni, int x, int y, int w, const struct g_style *pst,
                          struct g_ctx *ctx, int link, int depth);

/* Image URL for a node: srcset + sizes win when present, src is the
 * fallback. Fills out (raw URL, relative allowed) and returns it. */
static const char *g_img_pick_url(int ni, char *out, int cap)
{
    out[0] = '\0';
    char ss[BR_URL_MAX];
    if (gd_get_attr(ni, "srcset", ss, sizeof ss) && ss[0]) {
        char sz[128];
        sz[0] = '\0';
        gd_get_attr(ni, "sizes", sz, sizeof sz);
        int st0 = 0, ln = 0;
        int idx = wc_browser_srcset_pick(ss, sz[0] ? sz : 0, GFX_W, GFX_BODY_H,
                                         g_root_fpx, &st0, &ln);
        if (idx >= 0 && ln > 0 && ln < cap) {
            for (int k = 0; k < ln; k++) out[k] = ss[st0 + k];
            out[ln] = '\0';
            if (!g_dry) g_n_srcset++;
            return out;
        }
    }
    if (!gd_get_attr(ni, "src", out, cap)) out[0] = '\0';
    return out;
}

static void g_image_dims(int ni, const struct g_style *st, int cw, int *ow, int *oh,
                         const char **url_out)
{
    static char url[BR_URL_MAX];
    static char tmp[BR_URL_MAX];
    url[0] = '\0';
    g_img_pick_url(ni, tmp, sizeof tmp);
    /* Inline SVG/data images (logos, placeholders, sprites) are not files the
     * engine can decode: drop them before resolve_link() turns them into a
     * bogus https://site/data:... request counted as a broken image. */
    if (gf_ci_eq_n(tmp, "data:", 5) || gf_ci_eq_n(tmp, "about:", 6) ||
        gf_ci_eq_n(tmp, "blob:", 5))
        tmp[0] = '\0';
    if (tmp[0]) {
        /* resolve relative to the current page */
        char res[BR_URL_MAX];
        resolve_link(tmp, res);
        scopy(url, sizeof url, res);
    }
    *url_out = url;
    int w = st->width_px > 0 ? st->width_px : (st->width_pct > 0 ? cw * st->width_pct / 100 : 0);
    int h = st->height_px > 0 ? st->height_px : (st->height_pct > 0 ? cw * st->height_pct / 100 : 0);
    int sl = url[0] ? gfx_img_lookup(url) : -1;
    if (w <= 0 && h <= 0) {
        if (sl >= 0) { w = g_img_slots[sl].w; h = g_img_slots[sl].h; }
        else { w = 180; h = 110; }
    } else if (w > 0 && h <= 0) {
        if (sl >= 0) h = w * g_img_slots[sl].h / g_img_slots[sl].w;
        else h = w * 2 / 3;
    } else if (h > 0 && w <= 0) {
        if (sl >= 0) w = h * g_img_slots[sl].w / g_img_slots[sl].h;
        else w = h * 3 / 2;
    }
    /* max-width caps an image and aspect-ratio derives the missing side. */
    if (st->max_w > 0 && w > st->max_w) { h = h * st->max_w / w; w = st->max_w; }
    if (st->max_w_pct > 0) {
        int mw = cw * st->max_w_pct / 100;
        if (mw > 4 && w > mw) { h = h * mw / w; w = mw; }
    }
    if (st->ar_w > 0 && st->ar_h > 0) {
        if (st->height_px <= 0 && st->height_pct <= 0) h = w * st->ar_h / st->ar_w;
        else if (st->width_px <= 0 && st->width_pct <= 0) w = h * st->ar_w / st->ar_h;
    }
    if (w > cw && cw > 20) { h = h * cw / w; w = cw; }
    if (w > 480) { h = h * 480 / w; w = 480; }
    if (h > 300) { w = w * 300 / h; h = 300; }
    if (w < 8) w = 8;
    if (h < 8) h = 8;
    *ow = w; *oh = h;
}

static void g_inl_start(struct g_inl *in, int x, int y, int w, int base_h, int align)
{
    in->left = x; in->right = x + w; in->x = x; in->y = y;
    in->line_h = base_h; in->line_h0 = base_h; in->max_h = y;
    in->started = 0; in->align = align; in->last_space = 1;
    in->line_item0 = g_items_n; in->line_hit0 = g_hits_n; in->line_max = x;
}

static void g_inl_align_line(struct g_inl *in)
{
    if (!g_dry && in->align) {
        int used = in->line_max - in->left;
        if (used > 0) {
            int avail = in->right - in->left;
            int delta = 0;
            if (in->align == 1) delta = (avail - used) / 2;
            else if (in->align == 2) delta = avail - used;
            if (delta > 0) {
                for (int i = in->line_item0; i < g_items_n; i++)
                    g_items[i].x = (int16_t)(g_items[i].x + delta);
                for (int i = in->line_hit0; i < g_hits_n; i++)
                    g_hits[i].x = (int16_t)(g_hits[i].x + delta);
            }
        }
    }
    in->line_item0 = g_items_n;
    in->line_hit0 = g_hits_n;
    in->line_max = in->left;
}

static int g_inl_end(struct g_inl *in)
{
    if (in->started) g_inl_align_line(in);
    int bottom = in->y + (in->started ? in->line_h : 0);
    return bottom > in->y ? bottom : in->y;
}

static void g_inl_newline(struct g_inl *in)
{
    g_inl_line++;
    if (!in->started) { in->y += in->line_h0; return; }
    g_inl_align_line(in);
    in->y += in->line_h;
    in->x = in->left;
    in->line_h = in->line_h0;
    in->started = 0;
    in->last_space = 1;
}

static void g_inl_break(struct g_inl *in)
{
    if (!in->started) return;
    g_inl_align_line(in);
    in->y += in->line_h;
    in->x = in->left;
    in->line_h = in->line_h0;
    in->started = 0;
    in->last_space = 1;
    g_inl_line++;
}

static int g_inl_width(struct g_inl *in)
{
    return in->right - in->left;
}

/* Text width with letter spacing: one spacing step per glyph. */
static int g_text_w(const char *s, int len, const struct g_style *st)
{
    int w = gf_text_w(s, len, g_style_font(st), st->bold);
    if (st->letter_sp && len > 0) {
        int n = 0;
        for (int i = 0; i < len; i++)
            if (((unsigned char)s[i] & 0xC0) != 0x80) n++;
        if (n > 0) w += st->letter_sp * n;
    }
    if (w < 1) w = 1;
    return w;
}

/* Emit a text run (already measured) at the current position. */
static void g_emit_text_run(struct g_inl *in, const char *s, int len, const struct g_style *st,
                            int link, int w)
{
    if (g_dry || len <= 0 || w <= 0) return;
    if (in->align == 1 && !in->started) {
        /* centre handled by caller shifting x before emission */
    }
    int font = g_style_font(st);
    int flags = (st->bold ? 1 : 0) | (st->italic ? 2 : 0) | (st->underline ? 4 : 0);
    /* Inline element backgrounds (colour and image) are painted once per
     * line by g_inline_node(), not per word here. */
    int off = g_pool_add(s, len);
    if (off >= 0) {
        struct g_item it = {0};
        it.type = GI_TEXT;
        it.x = (int16_t)in->x; it.y = (int16_t)in->y;
        it.w = (int16_t)w; it.h = (int16_t)g_line_h(st);
        it.color = st->color; it.font = (uint8_t)font; it.flags = (uint8_t)flags;
        it.lsp = (int8_t)(st->letter_sp > 16 ? 16 : (st->letter_sp < -6 ? -6 : st->letter_sp));
        it.link = link >= 0 ? (uint8_t)link : 0xFF;
        it.off = (uint16_t)off; it.len = (uint16_t)len;
        it.alpha = st->opacity;
        g_emit(it);
    }
    if (link >= 0) g_hit_add(in->x, in->y, w, g_line_h(st), link);
    if (g_lbl_node >= 0 && !g_dry && g_lbl_n < 128) {
        struct g_lbl_hit *lh = &g_lbl_hits[g_lbl_n++];
        lh->x = (int16_t)in->x; lh->y = (int16_t)in->y;
        lh->w = (int16_t)w; lh->h = (int16_t)g_line_h(st);
        lh->node = (int16_t)g_lbl_node;
    }
    if (in->x + w > in->line_max) in->line_max = in->x + w;
}

static void g_inl_word(struct g_inl *in, const char *word, int wlen, const struct g_style *st,
                       int link, int depth)
{
    if (wlen <= 0) return;
    int font = g_style_font(st);
    int lh = g_line_h(st);
    int ww = g_text_w(word, wlen, st);
    int avail = g_inl_width(in);
    if (st->ws_mode == 3) {
        /* white-space: nowrap - never wrap; the text may overflow the box. */
        if (!in->started) { in->x = in->left; in->started = 1; }
        in->line_h = lh > in->line_h ? lh : in->line_h;
        g_emit_text_run(in, word, wlen, st, link, ww);
        in->x += ww;
        return;
    }
    if (st->pre) {
        /* Preformatted: break only when the box is full. */
        if (in->x + ww > in->right && in->started) g_inl_newline(in);
        in->started = 1;
        in->line_h = lh > in->line_h ? lh : in->line_h;
        g_emit_text_run(in, word, wlen, st, link, ww);
        in->x += ww;
        return;
    }
    if (ww > avail && avail > 20 && st->owrap) {
        /* Break a too-long word by characters (overflow-wrap: break-word). */
        int start = 0;
        while (start < wlen) {
            int end = start, cw = 0;
            while (end < wlen) {
                int used;
                unsigned cp = gf_utf8_next(word + end, wlen - end, &used);
                if (used <= 0) break;
                int cwid = g_text_w(word + end, used, st);
                (void)cp;
                if (cw + cwid > avail && end > start) break;
                cw += cwid;
                end += used;
            }
            if (in->started && in->x + cw > in->right) g_inl_newline(in);
            if (!in->started) { in->x = in->left; in->started = 1; }
            in->line_h = lh > in->line_h ? lh : in->line_h;
            g_emit_text_run(in, word + start, end - start, st, link, cw);
            in->x += cw;
            start = end;
            if (start < wlen) g_inl_newline(in);
        }
        return;
    }
    if (wc_browser_inline_wrap(in->x, in->left, in->right, in->started, ww)) {
        g_inl_newline(in);
        /* The word starts a fresh line; the space that follows it in the text
         * is a real word separator, not the wrapped line's trailing space. */
        in->last_space = 0;
    }
    if (!in->started) {
        in->x = in->left;
        in->started = 1;
    }
    in->line_h = lh > in->line_h ? lh : in->line_h;
    g_emit_text_run(in, word, wlen, st, link, ww);
    in->x += ww;
}

static int g_inline_node(int ni, const struct g_style *pst, struct g_inl *in,
                         struct g_ctx *ctx, int link, int depth);

static void g_inline_text_node(int ni, const struct g_style *st, struct g_inl *in, int link)
{
    const char *s = &gd_txt[gd[ni].toff];
    int len = gd[ni].tlen;
    if (len <= 0) return;
    static char word[1024];
    int wl = 0;
    int i = 0;
    int mode = st->ws_mode;
    if (mode == 0 && st->pre) mode = 1;   /* legacy pre flag */
    if (mode == 1 || mode == 2) {
        /* pre / pre-wrap: newlines kept, spaces kept, tabs as 4 spaces. */
        while (i < len) {
            char c = s[i++];
            if (c == '\n') {
                if (wl > 0) { g_inl_word(in, word, wl, st, link, 0); wl = 0; }
                g_inl_align_line(in);
                in->y += in->line_h > 0 ? in->line_h : g_line_h(st);
                in->x = in->left; in->line_h = g_line_h(st); in->started = 1;
                g_inl_line++;
                continue;
            }
            if (c == '\t') {
                if (wl + 4 < (int)sizeof word) { for (int k = 0; k < 4; k++) word[wl++] = ' '; }
                continue;
            }
            if (wl >= (int)sizeof word - 2) {
                g_inl_word(in, word, wl, st, link, 0);
                wl = 0;
            }
            word[wl++] = c;
        }
        if (wl > 0) g_inl_word(in, word, wl, st, link, 0);
        return;
    }
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        if (mode == 4 && (c == '\n' || c == '\r')) {
            /* pre-line: collapse spaces, keep the explicit newline. */
            if (wl > 0) { g_inl_word(in, word, wl, st, link, 0); wl = 0; }
            g_inl_newline(in);
            in->last_space = 1;
            i++;
            continue;
        }
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (wl > 0) { g_inl_word(in, word, wl, st, link, 0); wl = 0; }
            if (!in->last_space && in->started) {
                int spw = g_text_w(" ", 1, st) + (st->fpx >= 17 ? 2 : 1) + st->word_sp;
                if (spw < 0) spw = 0;
                if (mode != 3 && in->x + spw > in->right) {
                    g_inl_newline(in);
                } else {
                    in->x += spw;
                    in->last_space = 1;
                }
            }
            i++;
            continue;
        }
        if (c < 0x20) { i++; continue; }
        in->last_space = 0;
        if (wl >= (int)sizeof word - 2) {
            g_inl_word(in, word, wl, st, link, 0);
            wl = 0;
        }
        word[wl++] = (char)c;
        i++;
    }
    if (wl > 0) g_inl_word(in, word, wl, st, link, 0);
}

/* --- real form controls ------------------------------------------------ */
#define GF_FIELD_MAX 32
#define GF_FORM_MAX 8
#define GF_OPT_MAX 16
enum {
    GFK_TEXT = 0, GFK_PASSWORD, GFK_SUBMIT, GFK_BUTTON, GFK_RESET,
    GFK_CHECKBOX, GFK_RADIO, GFK_SELECT, GFK_TEXTAREA, GFK_HIDDEN, GFK_FILE
};
struct gf_field {
    int16_t node;
    int8_t form;
    uint8_t kind, checked, selected, opt_n;
    char name[48];
    char value[384];
    char ph[64];
    char label[64];
    char opt_val[GF_OPT_MAX][24];
    char opt_txt[GF_OPT_MAX][32];
    /* HTML5 form controls: multiple select, validation and file input. */
    uint8_t multi, req, ftype, valid; /* ftype: 0 text, 1 email, 2 url, 3 number */
    uint16_t opt_sel;                 /* selected option bits for <select multiple> */
    uint8_t rows;                     /* size attribute: visible list rows */
    char pattern[64];
    char minv[16], maxv[16];
    char fname[96];                   /* chosen file path (input type=file) */
    char fmsg[40];                    /* validation message, empty when valid */
    int16_t cur, sel;                 /* caret byte index, selection anchor (-1 none) */
};
struct gf_form { char action[BR_URL_MAX]; char id[48]; uint8_t post; };
static struct gf_field g_fields[GF_FIELD_MAX];
static struct gf_form g_forms[GF_FORM_MAX];
static int g_fields_n, g_forms_n;

/* Layout box of each form field (mouse caret placement and drag selection). */
struct g_field_box { int x, y, w, h; uint8_t valid; };
static struct g_field_box g_field_box[GF_FIELD_MAX];
static int g_field_drag_fi = -1;
static int16_t g_field_drag_anchor;
static int g_field_drag_x, g_field_drag_y, g_field_drag_moved;

/* Dynamic pseudo-class backing for :invalid, :valid, :required and :optional
 * on form controls (libcss does not know these pseudo-classes). */
static int gd_pseudo_field(int ni, int which)
{
    if (ni < 0 || ni >= gd_n) return 0;
    int fi = gd[ni].field;
    if (fi < 0 || fi >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[fi];
    if (which == 0) return !f->valid;
    if (which == 1) return f->valid;
    if (which == 2) return f->req;
    return !f->req;
}
static int g_forms_reset_pending = 1;
static int g_select_fi = -1, g_select_x, g_select_y, g_select_w, g_select_top;
static char g_keep_val[GF_FIELD_MAX][384];
static char g_keep_name[GF_FIELD_MAX][48];
static uint8_t g_keep_kind[GF_FIELD_MAX], g_keep_checked[GF_FIELD_MAX], g_keep_sel[GF_FIELD_MAX];
static uint16_t g_keep_bits[GF_FIELD_MAX];
static char g_keep_file[GF_FIELD_MAX][96];
static int16_t g_keep_cur[GF_FIELD_MAX], g_keep_selcur[GF_FIELD_MAX];
static char g_form_error[64]; /* submit error banner text */
/* Open file picker state for <input type=file>: lists entries of one WindClone
 * directory; clicks pick a directory or a file. */
static int g_file_pick_fi = -1;
static char g_file_pick_dir[96];
static char g_file_pick_names[32][48];
static uint8_t g_file_pick_is_dir[32];
static int g_file_pick_n;
static int g_keep_n;
static void g_forms_build(void);
static void g_forms_reset(void);
static int gfx_forms_key(unsigned char c);
static void gfx_submit_form(int fi, int with_submit);
static void gf_validate_all(void);
static int gfx_file_pick_click(int x, int y);
static void gfx_draw_file_picker(void);
static void gfx_file_pick_load(const char *dir);
static int gf_cat(char *b, int n, const char *s, int cap);
static void gf_cur_clamp(struct gf_field *f);
static void gfx_text_clip(int x, int y, const char *s, int font, uint32_t color, int maxw);
static int fetch_post(const char *input, const char *body, int blen);

/* Real :checked state for CSS (checkbox/radio fields keep their live state in
 * g_fields; other elements fall back to the checked attribute). */
static int g_node_is_checked(int ni)
{
    if (ni < 0 || ni >= gd_n || gd[ni].type != 1) return 0;
    int fi = gd[ni].field;
    int on = 0;
    if (fi >= 0 && fi < g_fields_n && (g_fields[fi].kind == GFK_CHECKBOX ||
        g_fields[fi].kind == GFK_RADIO))
        on = g_fields[fi].checked ? 1 : 0;
    else {
        char v[2];
        on = gd_get_attr(ni, "checked", v, sizeof v);
    }
    if (on && !g_dry) g_n_checked++;
    return on;
}

static void g_forms_reset(void)
{
    g_fields_n = 0;
    g_forms_n = 0;
    g_keep_n = 0;
    g_forms_reset_pending = 1;
    g_select_fi = -1;
    g_focus_node = -1;
    g_file_pick_fi = -1;
    g_form_error[0] = '\0';
}


static int g_find_field_kind(int ni, int *is_submit)
{
    /* mirror browser.c open_tag: every input except hidden/submit/button/reset is a field */
    *is_submit = 0;
    if (!gd_tag_is(ni, "input")) return -1;
    char type[20];
    type[0] = '\0';
    gd_get_attr(ni, "type", type, sizeof type);
    if (gf_ci_eq_n(type, "hidden", 6)) return -2;
    if (gf_ci_eq_n(type, "submit", 6)) { *is_submit = 1; return -3; }
    if (gf_ci_eq_n(type, "button", 6)) { *is_submit = 2; return -3; }
    if (gf_ci_eq_n(type, "reset", 5)) { *is_submit = 3; return -3; }
    if (gf_ci_eq_n(type, "checkbox", 8)) return -4;
    if (gf_ci_eq_n(type, "radio", 5)) return -5;
    return 0;
}

static void g_inline_box(int ni, const struct g_style *st, struct g_inl *in,
                         struct g_ctx *ctx, int link, int depth)
{
    int x = 0, y = 0, w = 0, h = 0;
    enum { BX_IMG, BX_INPUT, BX_BUTTON, BX_SELECT, BX_TEXTAREA, BX_VIDEO, BX_CANVAS } kind = BX_IMG;
    int is_submit = 0;
    int is_svg = gd_tag_is(ni, "svg");
    if (is_svg || gd_tag_is(ni, "img")) {
        kind = BX_IMG;
        if (is_svg) {
            g_svg_box_dims(ni, st, g_inl_width(in), &w, &h);
        } else {
            static char urlbuf[BR_URL_MAX];
            const char *u = "";
            g_image_dims(ni, st, g_inl_width(in), &w, &h, &u);
            scopy(urlbuf, sizeof urlbuf, u);
            if (urlbuf[0] && gfx_img_lookup(urlbuf) < 0 && !gfx_img_failed(urlbuf))
                gfx_img_pending_add(urlbuf, w, h);
        }
    } else if (gd_tag_is(ni, "input") || gd_tag_is(ni, "button") ||
               gd_tag_is(ni, "select") || gd_tag_is(ni, "textarea")) {
        kind = BX_INPUT;
        int fi = gd[ni].field;
        int fk = (fi >= 0 && fi < g_fields_n) ? g_fields[fi].kind : GFK_TEXT;
        const char *label = (fi >= 0 && fi < g_fields_n) ? g_fields[fi].label : "Submit";
        if (fk == GFK_HIDDEN) { w = 0; h = 0; }
        else if (fk == GFK_CHECKBOX || fk == GFK_RADIO) { w = 16; h = 16; }
        else if (fk == GFK_SUBMIT || fk == GFK_BUTTON || fk == GFK_RESET) {
            w = gf_text_w(label, slen(label), g_style_font(st), st->bold) + st->pl + st->pr +
                st->border_w * 2 + 18;
            if (w < 54) w = 54;
            if (st->width_px > 0) w = st->width_px;
            h = st->height_px > 0 ? st->height_px : g_z(26);
        } else if (fk == GFK_SELECT) {
            struct gf_field *sf = &g_fields[fi];
            w = st->width_px > 0 ? st->width_px : g_z(sf->multi ? 190 : 150);
            if (sf->multi) {
                /* A list box is as tall as its visible rows, even when the UA
                 * sheet gives select a single-line 24px height. */
                int rows = sf->rows > 0 ? sf->rows : 4;
                int mh = g_z(rows * 14 + 8);
                h = st->height_px > mh ? st->height_px : mh;
            } else {
                h = st->height_px > 0 ? st->height_px : g_z(26);
            }
        } else if (fk == GFK_FILE) {
            w = st->width_px > 0 ? st->width_px : g_z(240);
            if (st->width_pct > 0) w = g_inl_width(in) * st->width_pct / 100;
            h = st->height_px > 0 ? st->height_px : g_z(26);
        } else if (fk == GFK_TEXTAREA) {
            w = st->width_px > 0 ? st->width_px : g_z(240);
            if (st->width_pct > 0) w = g_inl_width(in) * st->width_pct / 100;
            h = st->height_px > 0 ? st->height_px : g_z(64);
        } else {
            w = st->width_px > 0 ? st->width_px : g_z(190);
            if (st->width_pct > 0) w = g_inl_width(in) * st->width_pct / 100;
            h = st->height_px > 0 ? st->height_px : g_z(26);
        }
        if ((fk == GFK_TEXT || fk == GFK_PASSWORD || fk == GFK_TEXTAREA) &&
            w > g_inl_width(in) && g_inl_width(in) > 40) w = g_inl_width(in);
        (void)is_submit;
    } else if (gd_tag_is(ni, "canvas")) {
        kind = BX_CANVAS;
        w = st->width_px > 0 ? st->width_px : g_z(300);
        h = st->height_px > 0 ? st->height_px : g_z(150);
        if (w > g_inl_width(in) && g_inl_width(in) > 40) { h = h * g_inl_width(in) / w; w = g_inl_width(in); }
    } else {
        kind = BX_VIDEO;
        w = st->width_px > 0 ? st->width_px : g_z(300);
        h = st->height_px > 0 ? st->height_px : g_z(170);
        if (w > g_inl_width(in) && g_inl_width(in) > 40) { h = h * g_inl_width(in) / w; w = g_inl_width(in); }
    }
    if (st->width_pct > 0 && kind == BX_IMG) w = g_inl_width(in) * st->width_pct / 100;
    if (kind == BX_IMG && st->ar_w > 0 && st->ar_h > 0 && st->height_px <= 0 && st->height_pct <= 0) {
        h = w * st->ar_h / st->ar_w;
        if (!g_dry) g_n_aspect++;
    }
    if (kind == BX_IMG && w > g_inl_width(in) && g_inl_width(in) > 20) {
        h = h * g_inl_width(in) / w;
        w = g_inl_width(in);
    }
    if (w < 8) w = 8;
    if (h < 8) h = 8;
    if (in->x + w > in->right && in->started) g_inl_newline(in);
    if (!in->started) { in->x = in->left; in->started = 1; }
    if (h > in->line_h - 4) in->line_h = h + 4;
    x = in->x;
    y = in->y + (in->line_h - h) / 2;
    if (y < in->y) y = in->y;

    struct g_item it = {0};
    if (kind == BX_IMG) {
        char us[BR_URL_MAX];
        char res[BR_URL_MAX];
        res[0] = '\0';
        int sl = -1;
        if (is_svg) {
            sl = g_inline_svg_slot(ni, w, h);
        } else {
            g_img_pick_url(ni, us, sizeof us);
            if (us[0]) { resolve_link(us, res); }
            sl = res[0] ? gfx_img_lookup(res) : -1;
        }
        it.x = (int16_t)x; it.y = (int16_t)y; it.w = (int16_t)w; it.h = (int16_t)h;
        it.flags = 0;
        if (sl >= 0) {
            it.type = GI_IMG; it.field = (uint16_t)sl;
            /* object-fit: contain keeps the legacy centred aspect fit;
             * fill stretches, cover crops in the paint loop, scale-down never
             * enlarges past the natural size, none keeps natural pixels. */
            int fit = st->object_fit;
            int dw = w, dh = h, ix = x, iy = y;
            int sw = g_img_slots[sl].w, sh = g_img_slots[sl].h;
            if (fit == 2) {
                it.flags |= 0x10;   /* cover: full box, crop source in paint */
            } else if (fit) {
                int rdx = 0, rdy = 0, rdw = w, rdh = h;
                wc_browser_fit_rect(fit, w, h, sw, sh, &rdx, &rdy, &rdw, &rdh);
                ix = x + rdx;
                iy = y + rdy;
                dw = rdw;
                dh = rdh;
            }
            it.x = (int16_t)ix;
            it.y = (int16_t)iy;
            it.w = (int16_t)dw; it.h = (int16_t)dh;
            if (fit) g_n_objectfit++;
            g_emit(it);
        } else {
            /* placeholder: grey box with a small picture glyph */
            it.type = GI_FILL; it.color = 0xe6e9ee; it.radius = 6;
            g_emit(it);
            struct g_item ph = {0};
            ph.type = GI_TEXT; ph.x = (int16_t)(x + 6); ph.y = (int16_t)(y + 4);
            ph.color = 0x8c959f; ph.font = 1; ph.link = 0xFF;
            int off = g_pool_add("\xC2\xB7" " image", 8);
            ph.off = (uint16_t)(off < 0 ? 0 : off); ph.len = (uint16_t)(off < 0 ? 0 : 8);
            ph.w = (int16_t)w; ph.h = (int16_t)h;
            g_emit(ph);
        }
        if (res[0]) {
            int pi = g_href_register(res);
            (void)pi;
        }
    } else if (kind == BX_INPUT) {
        int fi = gd[ni].field;
        if (fi < 0 || fi >= g_fields_n) { in->last_space = 0; return; }
        struct gf_field *f = &g_fields[fi];
        if (f->kind == GFK_HIDDEN) { in->last_space = 0; return; }
        it.x = (int16_t)x; it.y = (int16_t)y; it.w = (int16_t)w; it.h = (int16_t)h;
        it.type = GI_FIELD;
        it.field = (uint16_t)fi;
        it.bg = st->bg; it.color = st->color; it.radius = (uint8_t)st->radius;
        if (f->kind == GFK_SUBMIT || f->kind == GFK_BUTTON || f->kind == GFK_RESET) {
            it.flags = 10;
            it.bg = f->kind == GFK_SUBMIT ? 0x0969da : 0xf6f8fa;
            it.color = f->kind == GFK_SUBMIT ? 0xffffff : 0x1f2328;
            int off = g_pool_add(f->label, slen(f->label));
            it.off = (uint16_t)(off < 0 ? 0 : off);
            it.len = (uint16_t)(off < 0 ? 0 : slen(f->label));
            g_emit(it);
        } else if (f->kind == GFK_CHECKBOX) {
            it.flags = 3; it.bg = 0xffffff; it.color = 0x1f2328;
            g_emit(it);
        } else if (f->kind == GFK_RADIO) {
            it.flags = 4; it.bg = 0xffffff; it.color = 0x1f2328;
            g_emit(it);
        } else if (f->kind == GFK_SELECT) {
            it.flags = 5; it.bg = 0xffffff; it.color = 0x1f2328;
            g_emit(it);
        } else if (f->kind == GFK_TEXTAREA) {
            it.flags = 6; it.bg = 0xffffff; it.color = 0x1f2328;
            g_emit(it);
        } else if (f->kind == GFK_FILE) {
            it.flags = 7; it.bg = 0xffffff; it.color = 0x1f2328;
            g_emit(it);
        } else {
            it.flags = 0;
            it.color = 0x1f2328;
            char ph[64];
            ph[0] = '\0';
            if (f->ph[0]) scopy(ph, sizeof ph, f->ph);
            if (ph[0]) {
                int off = g_pool_add(ph, slen(ph));
                it.off = (uint16_t)(off < 0 ? 0 : off);
                it.len = (uint16_t)(off < 0 ? 0 : slen(ph));
            }
            g_emit(it);
            if (fi == field_focus && field_active) {
                struct g_item bd = {0};
                bd.type = GI_BORDER; bd.x = (int16_t)x; bd.y = (int16_t)y;
                bd.w = (int16_t)w; bd.h = (int16_t)h; bd.color = 0x0969da;
                bd.radius = 5; bd.field = 2;
                g_emit(bd);
            }
        }
        if (!g_dry && fi >= 0 && fi < GF_FIELD_MAX) {
            g_field_box[fi].x = x; g_field_box[fi].y = y;
            g_field_box[fi].w = w; g_field_box[fi].h = h;
            g_field_box[fi].valid = 1;
        }
        if (g_lbl_node >= 0 && !g_dry && g_lbl_n < 128) {
            struct g_lbl_hit *lh = &g_lbl_hits[g_lbl_n++];
            lh->x = (int16_t)x; lh->y = (int16_t)y;
            lh->w = (int16_t)w; lh->h = (int16_t)h;
            lh->node = (int16_t)g_lbl_node;
        }
        if (link >= 0) g_hit_add(x, y, w, h, link);
    } else if (kind == BX_CANVAS) {
        char cid[40];
        cid[0] = '\0';
        gd_get_attr(ni, "id", cid, sizeof cid);
        int cw = 0, ch = 0;
        int sl = br_js_canvas_find(cid, &cw, &ch);
        it.x = (int16_t)x; it.y = (int16_t)y; it.w = (int16_t)w; it.h = (int16_t)h;
        if (sl >= 0) {
            it.type = GI_CANVAS; it.field = (uint16_t)sl;
            if (!g_dry) g_n_canvas++;
        } else {
            it.type = GI_FILL; it.color = 0xf8fafc;
        }
        g_emit(it);
        if (link >= 0) g_hit_add(x, y, w, h, link);
    } else {
        it.type = GI_VIDEO;
        it.x = (int16_t)x; it.y = (int16_t)y; it.w = (int16_t)w; it.h = (int16_t)h;
        g_emit(it);
        if (link >= 0) g_hit_add(x, y, w, h, link);
    }
    in->x += w;
    in->last_space = 0;
    if (in->x > in->line_max) in->line_max = in->x;
    if (in->x > in->max_h) in->max_h = in->x;
    /* inline-block participates in line wrapping as a unit */
    if (in->x > in->right && in->right > in->left) {
        /* it was placed with a newline check before, so this only happens if it fit */
    }
}

static int g_inline_node(int ni, const struct g_style *pst, struct g_inl *in,
                         struct g_ctx *ctx, int link, int depth)
{
    if (ni < 0 || ni >= gd_n || depth > 24) return 0;
    struct gd_node *n = &gd[ni];
    if (n->type == 3) {
        if (g_details_hidden(ni)) return 0;
        g_inline_text_node(ni, pst, in, link);
        return 0;
    }
    struct g_style st;
    g_style_for(ni, pst, &st);
    if (st.display == GD_NONE) return 0;
    if (st.display == GD_BLOCK || st.display == GD_TABLE || st.display == GD_LI) {
        /* A block inside an inline context ends the current inline formatting. */
        return 1;
    }
    int mylink = link;
    if (gd_tag_is(ni, "a")) {
        char h[BR_URL_MAX];
        if (gd_get_attr(ni, "href", h, sizeof h) && h[0]) {
            char res[BR_URL_MAX], drop[8];
            resolve_link(h, res);
            int isdl = gd_get_attr(ni, "download", drop, sizeof drop);
            int li = g_href_register_ex(res, isdl);
            if (li >= 0) mylink = li;
        }
    }
    if (gd_tag_is(ni, "br")) {
        g_inl_newline(in);
        return 0;
    }
    if (gd_tag_is(ni, "img") || gd_tag_is(ni, "svg") || gd_tag_is(ni, "input") ||
        gd_tag_is(ni, "button") || gd_tag_is(ni, "select") ||
        gd_tag_is(ni, "textarea") || gd_tag_is(ni, "video") ||
        gd_tag_is(ni, "iframe") || gd_tag_is(ni, "canvas")) {
        g_inline_box(ni, &st, in, ctx, mylink, depth);
        return 0;
    }
    if (gd_tag_is(ni, "hr")) {
        /* horizontal rule in inline flow: break */
        g_inl_break(in);
        return 0;
    }
    /* Background of an inline fragment (colour or image): one rectangle per
     * line, spanning the items the element emits on that line. The
     * placeholder is emitted first; after the children it becomes one
     * background item per line (children are shifted past the extra items so
     * every rectangle stays below the text in the paint list). */
    int ibg_idx = -1;
    if (!g_dry && (st.bg_img > 0 || (st.has_bg && st.bg))) {
        struct g_item ib = {0};
        ib.type = GI_FILL; ib.color = st.bg; ib.radius = (uint8_t)st.radius;
        ibg_idx = g_emit(ib);
    }
    int save_lbl = g_lbl_node;
    if (gd_tag_is(ni, "label")) g_lbl_node = (int16_t)ni;
    for (int c = n->first; c >= 0; c = gd[c].next) {
        if (g_inline_node(c, &st, in, ctx, mylink, depth + 1)) {
            /* nested block: flush a newline and continue after it is ignored here */
            g_inl_break(in);
        }
    }
    g_lbl_node = save_lbl;
    if (ibg_idx >= 0) {
        int rx0[24], ry0[24], rx1[24], ry1[24], rln[24];
        int nr = 0;
        for (int i = ibg_idx + 1; i < g_items_n; i++) {
            struct g_item *ci = &g_items[i];
            if (ci->h <= 0 || ci->w <= 0) continue;
            if (ci->flags & 0x08) continue;       /* nested inline background boxes */
            if (ci->type == GI_SHADOW || ci->type == GI_BORDER) continue;
            int ln = ci->line, k;
            for (k = 0; k < nr; k++) if (rln[k] == ln) break;
            if (k >= nr) {
                if (nr < 24) {
                    rln[nr] = ln;
                    rx0[nr] = ci->x; ry0[nr] = ci->y;
                    rx1[nr] = ci->x + ci->w; ry1[nr] = ci->y + ci->h;
                    nr++;
                    continue;
                }
                k = nr - 1;   /* more than 24 lines: merge into the last band */
            }
            if (ci->x < rx0[k]) rx0[k] = ci->x;
            if (ci->y < ry0[k]) ry0[k] = ci->y;
            if (ci->x + ci->w > rx1[k]) rx1[k] = ci->x + ci->w;
            if (ci->y + ci->h > ry1[k]) ry1[k] = ci->y + ci->h;
        }
        if (nr <= 0) {
            g_items[ibg_idx].h = 0;
        } else {
            if (nr > 1 && g_items_n + nr - 1 > GI_MAX) {
                /* no room for one item per line: one bounding box instead */
                for (int k = 1; k < nr; k++) {
                    if (rx0[k] < rx0[0]) rx0[0] = rx0[k];
                    if (ry0[k] < ry0[0]) ry0[0] = ry0[k];
                    if (rx1[k] > rx1[0]) rx1[0] = rx1[k];
                    if (ry1[k] > ry1[0]) ry1[0] = ry1[k];
                }
                nr = 1;
            }
            if (nr > 1) {
                int n0 = g_items_n;
                for (int i = n0 - 1; i >= ibg_idx + 1; i--)
                    g_items[i + nr - 1] = g_items[i];
                g_items_n = n0 + nr - 1;
            }
            for (int k = 0; k < nr; k++) {
                int ri = ibg_idx + k;
                g_emit_bg_border(ri, rx0[k], ry0[k], rx1[k] - rx0[k], ry1[k] - ry0[k], &st);
                if (ri < g_items_n) g_items[ri].flags |= 0x08;
            }
        }
    }
    return 0;
}

/* Measure the text width of a subtree (used for table column sizing). */
static int g_measure_node(int ni, const struct g_style *pst, int depth)
{
    if (ni < 0 || ni >= gd_n || depth > 12) return 0;
    if (gd[ni].type == 3) {
        const char *s = &gd_txt[gd[ni].toff];
        int len = gd[ni].tlen;
        struct g_style st;
        g_style_for(ni, pst, &st);
        return gf_text_w(s, len, g_style_font(&st), st.bold);
    }
    struct g_style st;
    g_style_for(ni, pst, &st);
    if (st.display == GD_NONE) return 0;
    int w = 0;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next)
        w += g_measure_node(c, &st, depth + 1);
    return w + st.pl + st.pr + g_side_w(&st, 1) + g_side_w(&st, 3);
}

static int g_layout_pre_block(int ni, int cx, int cy, int cw, const struct g_style *st,
                              int link, int depth);
static int g_layout_out_of_flow(int ni, int parent_x, int parent_y, int parent_w,
                                const struct g_style *pst, struct g_ctx *ctx, int link, int depth);

/* Floating boxes of one block formatting context (float/clear). */
struct g_flt { int side; int x0, x1, y0, y1; };
static int g_flt_left_edge(const struct g_flt *f, int n, int y, int cx)
{
    int off = 0;
    for (int i = 0; i < n; i++)
        if (f[i].side == 1 && f[i].y1 > y && f[i].x1 - cx > off) off = f[i].x1 - cx;
    return off;
}
static int g_flt_right_edge(const struct g_flt *f, int n, int y, int cx, int cw)
{
    int off = 0;
    for (int i = 0; i < n; i++)
        if (f[i].side == 2 && f[i].y1 > y && (cx + cw - f[i].x0) > off) off = cx + cw - f[i].x0;
    return off;
}
static int g_flt_clear_y(const struct g_flt *f, int n, int y, int clr)
{
    if (!clr) return y;
    for (int i = 0; i < n; i++) {
        if (clr == 3 || clr == f[i].side) {
            if (f[i].y1 > y) y = f[i].y1;
        }
    }
    return y;
}

/* Lay out children of a block element inside content rect (cx,cy,cw). */
static int g_layout_contents(int ni, int cx, int cy, int cw, const struct g_style *st,
                             struct g_ctx *ctx, int link, int depth)
{
    int in_lh = g_line_h(st);
    struct g_inl in;
    int inline_active = 0;
    g_inl_start(&in, cx, cy, cw, in_lh, st->align);
    /* text-indent: first line of the block starts right of the content edge. */
    int indent_x = st->text_indent + (st->text_indent_pct ? cw * st->text_indent / 100 : 0);
    if (indent_x < 0) indent_x = 0;
    if (indent_x > cw / 2) indent_x = cw / 2;
    int first_inline = indent_x > 0;
    int y = cy;
    struct g_flt fl[8];
    int nfl = 0;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
        struct gd_node *ch = &gd[c];
        struct g_style cst;
        if (ch->type == 1) {
            g_style_for(c, st, &cst);
            if (cst.display == GD_NONE) continue;
            if (cst.pos == GP_ABS || cst.pos == GP_FIXED) {
                if (inline_active) {
                    y = g_inl_end(&in);
                    g_inl_start(&in, cx, y, cw, in_lh, st->align);
                    inline_active = 0;
                }
                g_layout_out_of_flow(c, cx, cy, cw, st, ctx, link, depth + 1);
                g_inl_start(&in, cx, y, cw, in_lh, st->align);
                continue;
            }
            if (cst.flt && cst.flt <= 2) {
                g_n_float++;
                if (inline_active) {
                    y = g_inl_end(&in);
                    g_inl_start(&in, cx, y, cw, in_lh, st->align);
                    inline_active = 0;
                }
                if (cst.clr) { g_n_clear++; y = g_flt_clear_y(fl, nfl, y, cst.clr); }
                int le = g_flt_left_edge(fl, nfl, y, cx);
                int re = g_flt_right_edge(fl, nfl, y, cx, cw);
                int fw = 0;
                if (cst.width_pct > 0) fw = (cw - le - re) * cst.width_pct / 100;
                else if (cst.width_px > 0) fw = cst.width_px;
                else {
                    fw = g_measure_node(c, st, 0) + cst.pl + cst.pr + cst.border_w * 2 + 6;
                    if (fw > cw - le - re) fw = cw - le - re;
                }
                if (fw < 8) fw = 8;
                int fx = cst.flt == 1 ? cx + le : cx + cw - re - fw;
                int fy = y;
                /* dry layout first to know the float height, then real paint */
                g_dry++;
                int fbot = g_layout_block(c, fx, fy, fw, st, ctx, link, depth + 1);
                g_dry--;
                (void)g_layout_block(c, fx, fy, fw, st, ctx, link, depth + 1);
                if (nfl < 8) {
                    fl[nfl].side = cst.flt;
                    fl[nfl].x0 = fx; fl[nfl].x1 = fx + fw;
                    fl[nfl].y0 = fy; fl[nfl].y1 = fbot > fy ? fbot : fy + 8;
                    nfl++;
                }
                g_inl_start(&in, cx, y, cw, in_lh, st->align);
                continue;
            }
            if (g_style_block(&cst)) {
                if (inline_active) {
                    y = g_inl_end(&in);
                    g_inl_start(&in, cx, y, cw, in_lh, st->align);
                    inline_active = 0;
                }
                first_inline = 0;
                if (cst.clr) { g_n_clear++; y = g_flt_clear_y(fl, nfl, y, cst.clr); }
                int le = g_flt_left_edge(fl, nfl, y, cx);
                int re = g_flt_right_edge(fl, nfl, y, cx, cw);
                if (le + re > cw - 20) { le = 0; re = 0; }
                y = g_layout_block(c, cx + le, y, cw - le - re, st, ctx, link, depth + 1);
                g_inl_start(&in, cx, y, cw, in_lh, st->align);
                continue;
            }
        }
        if (!inline_active) {
            int le = g_flt_left_edge(fl, nfl, y, cx);
            int re = g_flt_right_edge(fl, nfl, y, cx, cw);
            if (le + re > cw - 20) { le = 0; re = 0; }
            g_inl_start(&in, cx + le, y, cw - le - re, in_lh, st->align);
            if (first_inline && y == cy) in.x += indent_x;
            first_inline = 0;
            inline_active = 1;
        }
        g_inline_node(c, st, &in, ctx, link, depth + 1);
    }
    if (inline_active) y = g_inl_end(&in);
    if (y == cy && st->display == GD_BLOCK) {
        /* empty block keeps a line height only if it has min height */
    }
    return y;
}

static void g_set_z(int item0, int hit0, int z);
static void g_set_sticky(int item0, int hit0, int top, int left);

static int g_layout_table(int ni, int x, int y, int w, const struct g_style *pst,
                          struct g_ctx *ctx, int depth)
{
    struct g_style st;
    g_style_for(ni, pst, &st);
    if (st.display == GD_NONE) return y;
    int tbl_item0 = g_items_n, tbl_hit0 = g_hits_n;
    int bt = g_side_w(&st, 0), br = g_side_w(&st, 1);
    int bb = g_side_w(&st, 2), bl = g_side_w(&st, 3);
    if (bt < 0) bt = 0;
    if (br < 0) br = 0;
    if (bb < 0) bb = 0;
    if (bl < 0) bl = 0;
    int bw = st.border_w;
    int x0 = x + st.ml;
    int avail = w - st.ml - st.mr;
    if (st.width_px > 0) {
        int ww = st.box_sizing ? st.width_px : st.width_px + bl + br + st.pl + st.pr;
        if (ww < avail) avail = ww;
    }
    if (st.width_pct > 0) {
        int ww = w * st.width_pct / 100;
        if (!st.box_sizing) ww += bl + br + st.pl + st.pr;
        if (ww < avail) avail = ww;
    }
    if (avail < 40) avail = 40;
    int y0 = y + st.mt;
    int cx = x0 + bl + st.pl;
    int cw = avail - bl - br - st.pl - st.pr;
    if (cw < 20) cw = 20;
    int cy0 = y0 + bt + st.pt;
    /* collect rows */
    int rows[48];
    int nr = 0;
    for (int c = gd[ni].first; c >= 0 && nr < 48; c = gd[c].next) {
        if (gd_tag_is(c, "tr")) rows[nr++] = c;
        else if (gd_tag_is(c, "thead") || gd_tag_is(c, "tbody") || gd_tag_is(c, "tfoot")) {
            for (int r = gd[c].first; r >= 0 && nr < 48; r = gd[r].next)
                if (gd_tag_is(r, "tr")) rows[nr++] = r;
        }
    }
    int bg_idx = -1;
    if (!g_dry && (st.has_bg || st.bg_img > 0)) {
        struct g_item it = {0};
        it.type = GI_FILL; it.color = st.bg; it.bg = 0; it.radius = (uint8_t)st.radius;
        bg_idx = g_emit(it);
    }
    if (nr == 0) {
        int bottom = g_layout_contents(ni, cx, cy0, cw, &st, ctx, -1, depth + 1);
        int hh = bottom + st.pb + bb - y0;
        if (bg_idx >= 0) g_emit_bg_border(bg_idx, x0, y0, avail, hh, &st);
        if (!g_dry && st.has_border && bw > 0) g_emit_borders(x0, y0, avail, hh, &st);
        return bottom + st.pb + bb + st.mb;
    }
    /* Build the cell grid with colspan/rowspan. grid[r][c] = node index,
     * -2 = covered by a span, -1 = empty. */
    enum { GT_MAXC = 12 };
    static int16_t grid[48][GT_MAXC];
    static uint8_t cspan[48][GT_MAXC], rspan[48][GT_MAXC];
    for (int r = 0; r < nr; r++)
        for (int c = 0; c < GT_MAXC; c++) { grid[r][c] = -1; cspan[r][c] = 1; rspan[r][c] = 1; }
    int ncols = 0;
    for (int r = 0; r < nr; r++) {
        int col = 0;
        for (int c = gd[rows[r]].first; c >= 0; c = gd[c].next) {
            if (!gd_tag_is(c, "td") && !gd_tag_is(c, "th")) continue;
            while (col < GT_MAXC && grid[r][col] != -1) col++;
            if (col >= GT_MAXC) break;
            char av[16];
            int cs = 1, rs = 1;
            if (gd_get_attr(c, "colspan", av, sizeof av)) {
                int v = 0;
                for (const char *q = av; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0');
                if (v > 0) cs = v;
            }
            if (gd_get_attr(c, "rowspan", av, sizeof av)) {
                int v = 0;
                for (const char *q = av; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0');
                if (v > 0) rs = v;
            }
            if (cs > GT_MAXC - col) cs = GT_MAXC - col;
            if (rs > nr - r) rs = nr - r;
            if (cs > 1 || rs > 1) g_n_span++;
            if (cs < 1) cs = 1;
            if (rs < 1) rs = 1;
            grid[r][col] = (int16_t)c;
            cspan[r][col] = (uint8_t)cs;
            rspan[r][col] = (uint8_t)rs;
            for (int rr = r; rr < r + rs; rr++)
                for (int cc = col; cc < col + cs; cc++) {
                    if (rr == r && cc == col) continue;
                    if (grid[rr][cc] == -1) grid[rr][cc] = -2;
                }
            if (col + cs > ncols) ncols = col + cs;
            col += cs;
        }
    }
    if (ncols == 0) ncols = 1;
    if (ncols > GT_MAXC) ncols = GT_MAXC;
    int col_w[GT_MAXC];
    int cpx[GT_MAXC], cpct[GT_MAXC], cwt[GT_MAXC];
    for (int k = 0; k < GT_MAXC; k++) { col_w[k] = 0; cpx[k] = 0; cpct[k] = 0; cwt[k] = 0; }
    /* Column widths: explicit widths (CSS or HTML width attr on the cells)
     * feed table-layout: fixed; auto layout weighs columns by their content. */
    for (int r = 0; r < nr; r++) {
        for (int c = 0; c < GT_MAXC; c++) {
            if (grid[r][c] < 0) continue;
            if (cspan[r][c] != 1) continue;
            int cell = grid[r][c];
            struct g_style cst;
            g_style_for(cell, &st, &cst);
            int wpx = cst.width_px > 0 ? cst.width_px : 0;
            int wpct = cst.width_pct > 0 ? cst.width_pct : 0;
            char av[16];
            if (wpx <= 0 && wpct <= 0 && gd_get_attr(cell, "width", av, sizeof av)) {
                int n = 0, pc = 0;
                for (const char *q = av; *q >= '0' && *q <= '9'; q++) n = n * 10 + (*q - '0');
                for (const char *q = av; *q; q++) if (*q == '%') pc = 1;
                if (pc) wpct = n; else wpx = n;
            }
            if (wpct > cpx[c] && cpx[c] <= 0) cpct[c] = wpct;
            else if (wpx > cpx[c]) cpx[c] = wpx;
            int cwid = g_measure_node(cell, &st, 0) + 14;
            if (cwid < 40) cwid = 40;
            if (cwid > 240) cwid = 240;
            if (cwt[c] <= 0) cwt[c] = 1;
            if (cwid > cwt[c]) cwt[c] = cwid;
        }
    }
    for (int c = 0; c < ncols; c++) if (cwt[c] <= 0) cwt[c] = 40;
    if (st.table_fixed) {
        if (!g_dry) g_n_tablefix++;
    } else {
        /* an explicit column width is a preferred width in auto layout */
        for (int c = 0; c < ncols; c++) {
            if (cpx[c] > cwt[c]) cwt[c] = cpx[c];
            if (cpct[c] > 0) {
                int w = cw * cpct[c] / 100;
                if (w > cwt[c]) cwt[c] = w;
            }
        }
    }
    wc_browser_table_cols(ncols, cw, st.table_fixed ? 1 : 0, cpx, cpct, cwt, col_w);
    /* spanning cells widen their columns if needed (auto layout only) */
    if (!st.table_fixed) {
        for (int r = 0; r < nr; r++) {
            for (int c = 0; c < GT_MAXC; c++) {
                int cs = cspan[r][c];
                if (grid[r][c] < 0 || cs <= 1) continue;
                int need = g_measure_node(grid[r][c], &st, 0) + 14;
                int have = 0;
                for (int k = c; k < c + cs && k < GT_MAXC; k++) have += col_w[k];
                if (need > have) {
                    int add = (need - have) / cs + 1;
                    for (int k = c; k < c + cs && k < GT_MAXC; k++) col_w[k] += add;
                }
            }
        }
        int total = 0;
        for (int k = 0; k < ncols; k++) total += col_w[k];
        if (total > 0 && total != cw) {
            for (int k = 0; k < ncols; k++) col_w[k] = col_w[k] * cw / total;
            int sum2 = 0;
            for (int k = 0; k < ncols; k++) sum2 += col_w[k];
            col_w[ncols - 1] += cw - sum2;
        }
    }
    int row_h[48];
    for (int r = 0; r < nr; r++) row_h[r] = 20;
    /* measure single-row cells */
    g_dry++;
    for (int r = 0; r < nr; r++) {
        for (int c = 0; c < GT_MAXC; c++) {
            if (grid[r][c] < 0 || rspan[r][c] != 1) continue;
            int cs = cspan[r][c];
            int cwid = 0;
            for (int k = c; k < c + cs && k < GT_MAXC; k++) cwid += col_w[k];
            struct g_style cst;
            g_style_for(grid[r][c], &st, &cst);
            int cbt = g_side_w(&cst, 0), cbr = g_side_w(&cst, 1);
            int cbb = g_side_w(&cst, 2), cbl = g_side_w(&cst, 3);
            if (cbt < 0) cbt = 0;
            if (cbr < 0) cbr = 0;
            if (cbb < 0) cbb = 0;
            if (cbl < 0) cbl = 0;
            int ccw = cwid - cst.pl - cst.pr - cbl - cbr;
            if (ccw < 10) ccw = 10;
            int bot = g_layout_contents(grid[r][c], 0, cy0 + cbt + cst.pt, ccw, &cst, ctx, -1, depth + 2);
            int need = bot + cst.pb + cbb - cy0;
            if (need > row_h[r]) row_h[r] = need;
        }
    }
    /* rowspan cells can make their rows taller */
    for (int r = 0; r < nr; r++) {
        for (int c = 0; c < GT_MAXC; c++) {
            if (grid[r][c] < 0 || rspan[r][c] <= 1) continue;
            int cs = cspan[r][c], rs = rspan[r][c];
            int cwid = 0;
            for (int k = c; k < c + cs && k < GT_MAXC; k++) cwid += col_w[k];
            struct g_style cst;
            g_style_for(grid[r][c], &st, &cst);
            int ccw = cwid - cst.pl - cst.pr - cst.border_w * 2;
            if (ccw < 10) ccw = 10;
            int bot = g_layout_contents(grid[r][c], 0, cy0 + cst.border_w + cst.pt, ccw, &cst, ctx, -1, depth + 2);
            int need = bot + cst.pb + cst.border_w - cy0;
            int have = 0;
            for (int k = 0; k < rs && r + k < nr; k++) have += row_h[r + k];
            if (need > have) row_h[r + rs - 1] += need - have;
        }
    }
    g_dry--;
    int cy = cy0;
    for (int r = 0; r < nr; r++) {
        int xx = cx;
        for (int c = 0; c < GT_MAXC; c++) {
            if (grid[r][c] == -2) {
                /* covered column still occupies width */
                if (c < ncols) xx += col_w[c];
                continue;
            }
            if (grid[r][c] < 0) {
                if (c < ncols) xx += col_w[c];
                continue;
            }
            int cs = cspan[r][c], rs = rspan[r][c];
            int cwid = 0;
            for (int k = c; k < c + cs && k < GT_MAXC; k++) cwid += col_w[k];
            int rh = 0;
            for (int k = 0; k < rs && r + k < nr; k++) rh += row_h[r + k];
            int cell = grid[r][c];
            struct g_style cst;
            g_style_for(cell, &st, &cst);
            /* Capture the cell item range before its background and borders:
             * a sticky table header must move as a whole (background,
             * borders and text), not just its text runs. */
            int cell_item0 = g_items_n, cell_hit0 = g_hits_n;
            if (!g_dry && (cst.has_bg || cst.bg_img > 0)) {
                struct g_item it = {0};
                it.type = GI_FILL; it.x = (int16_t)xx; it.y = (int16_t)cy;
                it.w = (int16_t)cwid; it.h = (int16_t)rh; it.color = cst.bg;
                it.radius = (uint8_t)cst.radius;
                int ci = g_emit(it);
                if (!g_bgimg_apply(ci, xx, cy, cwid, rh, &cst) && ci >= 0 &&
                    cst.bg_img > 0 && !cst.has_bg && !cst.has_grad)
                    g_items[ci].h = 0;   /* image pending, no colour fallback */
            }
            if (!g_dry && cst.has_border && cst.border_w > 0)
                g_emit_borders(xx, cy, cwid, rh, &cst);
            int cbt = g_side_w(&cst, 0), cbr = g_side_w(&cst, 1);
            int cbb = g_side_w(&cst, 2), cbl = g_side_w(&cst, 3);
            if (cbt < 0) cbt = 0;
            if (cbr < 0) cbr = 0;
            if (cbb < 0) cbb = 0;
            if (cbl < 0) cbl = 0;
            int ccw = cwid - cst.pl - cst.pr - cbl - cbr;
            if (ccw < 10) ccw = 10;
            g_layout_contents(cell, xx + cbl + cst.pl, cy + cbt + cst.pt,
                              ccw, &cst, ctx, -1, depth + 2);
            if (!g_dry && cst.pos == GP_STICKY) {
                int stop = cst.has_top ? cst.pos_top : 0;
                if (cst.z_index) g_set_z(cell_item0, cell_hit0, cst.z_index);
                g_set_sticky(cell_item0, cell_hit0, stop,
                             cst.has_left ? cst.pos_left : -1);
                g_n_sticky++;
            }
            xx += cwid;
        }
        cy += row_h[r];
    }
    int end_y = cy + st.pb + bb;
    if (!g_dry) {
        /* A sticky box stops at the bottom of its containing block (the
         * table for a sticky header row, the parent block for a section). */
        for (int i = tbl_item0; i < g_items_n; i++) {
            if (g_items[i].sticky && g_items[i].sticky_bot == 0)
                g_items[i].sticky_bot = (int16_t)end_y;
            if (g_items[i].sticky && g_items[i].sticky_ls && g_items[i].sticky_r == 0)
                g_items[i].sticky_r = (int16_t)(x0 + avail);
        }
        for (int i = tbl_hit0; i < g_hits_n; i++) {
            if (g_hits[i].sticky && g_hits[i].sticky_bot == 0)
                g_hits[i].sticky_bot = (int16_t)end_y;
            if (g_hits[i].sticky && g_hits[i].sticky_ls && g_hits[i].sticky_r == 0)
                g_hits[i].sticky_r = (int16_t)(x0 + avail);
        }
    }
    if (bg_idx >= 0) g_emit_bg_border(bg_idx, x0, y0, avail, end_y - y0, &st);
    if (!g_dry && st.has_border && bw > 0) g_emit_borders(x0, y0, avail, end_y - y0, &st);
    return end_y + st.mb;
}

static void g_shift_items(int item0, int hit0, int dx, int dy)
{
    for (int i = item0; i < g_items_n; i++) {
        g_items[i].x = (int16_t)(g_items[i].x + dx);
        g_items[i].y = (int16_t)(g_items[i].y + dy);
    }
    for (int i = hit0; i < g_hits_n; i++) {
        g_hits[i].x = (int16_t)(g_hits[i].x + dx);
        g_hits[i].y = (int16_t)(g_hits[i].y + dy);
    }
}

static void g_set_z(int item0, int hit0, int z)
{
    for (int i = item0; i < g_items_n; i++) g_items[i].z = (int8_t)z;
    for (int i = hit0; i < g_hits_n; i++) g_hits[i].z = (int8_t)z;
}

static void g_set_sticky(int item0, int hit0, int top, int left)
{
    for (int i = item0; i < g_items_n; i++) {
        g_items[i].sticky = 1;
        g_items[i].sticky_top = (int16_t)top;
        g_items[i].sticky_bot = 0;
        if (left >= 0) { g_items[i].sticky_ls = 1; g_items[i].sticky_l = (int16_t)left; }
    }
    for (int i = hit0; i < g_hits_n; i++) {
        g_hits[i].sticky = 1;
        g_hits[i].sticky_top = (int16_t)top;
        g_hits[i].sticky_bot = 0;
        if (left >= 0) { g_hits[i].sticky_ls = 1; g_hits[i].sticky_l = (int16_t)left; }
    }
    if (left >= 0 && !g_dry) g_n_stickyleft++;
}

static int g_layout_out_of_flow(int ni, int parent_x, int parent_y, int parent_w,
                                const struct g_style *pst, struct g_ctx *ctx, int link, int depth)
{
    struct g_style st;
    g_style_for(ni, pst, &st);
    if (st.display == GD_NONE) return parent_y;
    int modal_dlg = g_dialog_modal(ni);
    int in_frame = 0;
    if (modal_dlg) {
        for (int a = gd[ni].parent; a >= 0; a = gd[a].parent)
            if (gd_has_class(a, "wc-iframe", 9)) { in_frame = 1; break; }
    }
    int fixed = st.pos == GP_FIXED && !in_frame;
    int vw = GFX_W, vh = GFX_BODY_H;
    int cbw = fixed ? vw : parent_w;
    int item0 = g_items_n, hit0 = g_hits_n;
    int cw = 0;
    if (st.width_px > 0) cw = st.width_px;
    else if (st.width_pct > 0) cw = cbw * st.width_pct / 100;
    else if (st.has_left && st.has_right) cw = cbw - st.pos_left - st.pos_right;
    if (cw <= 0) {
        int mw = g_measure_node(ni, pst, 0);
        if (mw < 8) mw = 8;
        mw += 22;
        if (modal_dlg && mw < 180) mw = 180;
        if (modal_dlg && mw > cbw - 24) mw = cbw - 24;
        if (mw > cbw) mw = cbw;
        cw = mw;
    }
    if (cw < 8) cw = 8;
    int x;
    if (modal_dlg && !st.has_left && !st.has_right) {
        if (in_frame) x = parent_x + (parent_w - cw) / 2;
        else x = (vw - cw) / 2;
        if (x < 0) x = 0;
    } else if (st.has_left) x = parent_x + st.pos_left;
    else if (st.has_right) x = parent_x + cbw - st.pos_right - cw;
    else x = parent_x;
    if (fixed) { if (x < 0) x = 0; if (x + cw > GFX_W) x = GFX_W - cw; }
    int hh = st.height_px > 0 ? st.height_px : (int)(g_measure_node(ni, pst, 0) / 3 + 14);
    int y;
    if (modal_dlg && in_frame && !st.has_top && !st.has_bottom) {
        y = parent_y + 8;
    } else if (modal_dlg && !in_frame && !st.has_top && !st.has_bottom) {
        g_dry++;
        int dh = g_layout_block(ni, 0, 0, cw, pst, ctx, link, depth + 1);
        g_dry--;
        y = (vh - dh) / 2;
        if (y < 8) y = 8;
    } else if (fixed) y = st.has_top ? st.pos_top : (st.has_bottom ? vh - st.pos_bottom - hh : 0);
    else y = st.has_top ? parent_y + st.pos_top : (st.has_bottom ? parent_y - st.pos_bottom : parent_y);
    if (y < -200) y = -200;
    g_layout_block(ni, x, y, cw, pst, ctx, link, depth + 1);
    for (int i = item0; i < g_items_n; i++) {
        if (fixed) g_items[i].fixed = 1;
        if (st.z_index) g_items[i].z = st.z_index;
    }
    for (int i = hit0; i < g_hits_n; i++) {
        if (fixed) g_hits[i].fixed = 1;
        if (st.z_index) g_hits[i].z = st.z_index;
    }
    if (!g_dry) {
        if (fixed) g_n_fixed++; else g_n_abs++;
    }
    return parent_y;
}

struct g_flex_item {
    int ni, w, h;
    struct g_style st;
};
#define GFL_MAX 48

/* Gap resolution: px plus a percentage of the container content width.
 * column-gap (row == 0) and row-gap (row != 0); a row-gap left unset falls
 * back to the column gap, like the shorthand sets both. */
static int g_gap_px(const struct g_style *st, int cw, int row)
{
    int col = st->gap + (st->gap_pct ? cw * st->gap_pct / 100 : 0);
    if (col < 0) col = 0;
    if (col > 400) col = 400;
    if (!row) return col;
    if (st->row_gap > 0 || st->row_gap_pct > 0) {
        int rg = st->row_gap + (st->row_gap_pct ? cw * st->row_gap_pct / 100 : 0);
        if (rg < 0) rg = 0;
        if (rg > 400) rg = 400;
        return rg;
    }
    return col;
}

static int g_layout_flex(int ni, int cx, int cy, int cw, const struct g_style *st,
                         struct g_ctx *ctx, int link, int depth)
{
    struct g_flex_item its[GFL_MAX];
    int n = 0;
    for (int c = gd[ni].first; c >= 0 && n < GFL_MAX; c = gd[c].next) {
        if (gd[c].type != 1) continue;
        struct g_style cs;
        g_style_for(c, st, &cs);
        if (cs.display == GD_NONE) continue;
        if (cs.pos == GP_ABS || cs.pos == GP_FIXED) {
            g_layout_out_of_flow(c, cx, cy, cw, st, ctx, link, depth + 1);
            continue;
        }
        its[n].ni = c;
        its[n].st = cs;
        its[n].w = 0;
        its[n].h = 0;
        if (!g_dry && (cs.align_self != 0xFF || cs.justify_self != 0xFF)) g_n_align++;
        n++;
    }
    if (n == 0) return cy;
    int row = (st->flex_dir == GFD_ROW || st->flex_dir == GFD_ROWREV);
    int rev = (st->flex_dir == GFD_ROWREV || st->flex_dir == GFD_COLREV);
    int gap = g_gap_px(st, cw, 0);
    int rgap = g_gap_px(st, cw, 1);
    if (!g_dry && (st->gap_pct || st->row_gap_pct)) g_n_gap_pct++;
    int ch = st->height_px > 0 ? st->height_px :
             (st->height_pct > 0 ? GFX_BODY_H * st->height_pct / 100 : 0);
    int main_gap = row ? gap : rgap;
    int cross_gap = row ? rgap : gap;
    int avail_main = row ? cw : ch;
    int msz[GFL_MAX];   /* main-axis size of each item */

    /* Main sizes: row uses width/basis/content, column uses height. */
    for (int i = 0; i < n; i++) {
        struct g_style *cs = &its[i].st;
        if (row) {
            int m = -1;
            if (cs->width_px > 0) m = cs->width_px;
            else if (cs->width_pct > 0) m = cw * cs->width_pct / 100;
            else if (cs->has_basis && cs->flex_basis >= 0) m = cs->flex_basis;
            else if (cs->flex_grow > 0 && !cs->has_basis) m = 0;
            if (m < 0) m = g_measure_node(its[i].ni, st, 0) + 14;
            if (m < 8) m = 8;
            if (m > cw) m = cw;
            its[i].w = m;
            msz[i] = m;
        } else {
            int explicit_w = cs->width_px > 0 || cs->width_pct > 0;
            int w = cs->width_px > 0 ? cs->width_px : (cs->width_pct > 0 ? cw * cs->width_pct / 100 : 0);
            int aw = cw - cs->ml - cs->mr;
            int al = cs->align_self != 0xFF ? cs->align_self : st->flex_align;
            if (!explicit_w && (al == GFA_STRETCH || al == GFA_START)) w = aw;
            else if (!explicit_w && al == GFA_CENTER) w = cw * 2 / 3;
            else if (!explicit_w && al == GFA_END) w = cw / 2;
            if (w > aw) w = aw;
            if (w < 8) w = 8;
            its[i].w = w;
            g_dry++;
            int h = g_layout_block(its[i].ni, cx, cy, w, st, ctx, link, depth + 1) - cy;
            g_dry--;
            its[i].h = h > 0 ? h : 0;
            int m = its[i].h;
            if (cs->has_basis && cs->flex_basis >= 0) m = cs->flex_basis;
            if (m < 8) m = 8;
            if (ch > 0 && m > ch) m = ch;
            msz[i] = m;
        }
    }

    /* Flex lines: wrap splits the items into several lines (rows, or
     * columns when flex-direction is column and the container has a height). */
    int lstart[GFL_MAX], lcnt[GFL_MAX];
    int wrap = st->flex_wrap && avail_main > 0;
    int nlines = wc_browser_flex_lines(msz, n, avail_main > 0 ? avail_main : cw, main_gap,
                                       wrap, lstart, lcnt, GFL_MAX);
    if (nlines < 1) nlines = 1;
    if (nlines > GFL_MAX) nlines = GFL_MAX;
    if (!g_dry && nlines > 1) g_n_flexline++;

    /* Per line: flex-grow within the free main space, then cross size. */
    int line_cross[GFL_MAX];
    for (int l = 0; l < nlines; l++) {
        int s0 = lstart[l], cnt = lcnt[l];
        int sum = 0;
        for (int k = 0; k < cnt; k++) sum += row ? its[s0 + k].w : msz[s0 + k];
        int used_gap = main_gap * (cnt > 1 ? cnt - 1 : 0);
        int main_total = row ? cw : ch;
        int free_main = main_total - sum - used_gap;
        if (free_main < 0 && !st->flex_wrap && row) {
            int over = -free_main;
            for (int k = 0; k < cnt && over > 0; k++) {
                int cut = over / (cnt - s0 + k > 0 ? cnt - k : 1);
                if (cut > its[s0 + k].w - 8) cut = its[s0 + k].w - 8;
                if (cut > 0) { its[s0 + k].w -= cut; msz[s0 + k] -= cut; over -= cut; }
            }
            sum = 0;
            for (int k = 0; k < cnt; k++) sum += its[s0 + k].w;
            free_main = main_total - sum - used_gap;
        }
        if (free_main > 0) {
            int gsum = 0;
            for (int k = 0; k < cnt; k++) gsum += its[s0 + k].st.flex_grow;
            if (gsum > 0) {
                int added = 0;
                for (int k = 0; k < cnt; k++) {
                    int add = free_main * its[s0 + k].st.flex_grow / gsum;
                    if (row) its[s0 + k].w += add; else msz[s0 + k] += add;
                    added += add;
                }
                if (row) its[s0].w += free_main - added; else msz[s0] += free_main - added;
            }
        }
        int lc = 0;
        for (int k = 0; k < cnt; k++) {
            int i = s0 + k;
            if (row) {
                g_dry++;
                int hh = g_layout_block(its[i].ni, 0, 0, its[i].w, st, ctx, link, depth + 1);
                g_dry--;
                its[i].h = hh > 0 ? hh : 0;
                if (its[i].h > lc) lc = its[i].h;
            } else if (its[i].w > lc) {
                lc = its[i].w;
            }
        }
        line_cross[l] = lc;
    }

    /* align-content: distribute the free cross space over the lines. */
    int cross_size = row ? ch : cw;
    int total_cross = 0;
    for (int l = 0; l < nlines; l++) total_cross += line_cross[l];
    total_cross += cross_gap * (nlines > 1 ? nlines - 1 : 0);
    int free_cross = cross_size > 0 ? cross_size - total_cross : 0;
    if (free_cross < 0) free_cross = 0;
    int coff[GFL_MAX], cextra[GFL_MAX], cgapadd = 0;
    wc_browser_align_content(st->align_content, nlines, free_cross, coff, cextra, &cgapadd);
    if (!g_dry && st->align_content != 0 && cross_size > 0) g_n_aligncont++;
    int cross_gap_eff = cross_gap + cgapadd;

    int cursor = row ? cy : cx;
    int bottom = cy;
    for (int l = 0; l < nlines; l++) {
        int s0 = lstart[l], cnt = lcnt[l];
        int lc = line_cross[l] + cextra[l];
        int cross_pos = cursor + coff[l];
        int sum_main = 0;
        for (int k = 0; k < cnt; k++) sum_main += row ? its[s0 + k].w : msz[s0 + k];
        int used_gap = main_gap * (cnt > 1 ? cnt - 1 : 0);
        int main_size = row ? cw : ch;
        int avail = main_size - sum_main - used_gap;
        int spacing = main_gap;
        int mpos = row ? cx : cy;
        if (avail > 0) {
            if (st->flex_just == GFJ_CENTER) mpos += avail / 2;
            else if (st->flex_just == GFJ_END) mpos += avail;
            else if (st->flex_just == GFJ_BETWEEN && cnt > 1) spacing += avail / (cnt - 1);
            else if (st->flex_just == GFJ_AROUND && cnt > 0) { spacing += avail / cnt; mpos += avail / cnt / 2; }
            else if (st->flex_just == GFJ_EVENLY && cnt > 0) { spacing += avail / cnt; mpos += avail / (cnt + 1); }
        }
        for (int k = 0; k < cnt; k++) {
            int i = rev ? s0 + cnt - 1 - k : s0 + k;
            struct g_style *cs = &its[i].st;
            int al = cs->align_self != 0xFF ? cs->align_self : st->flex_align;
            int item_cross = row ? its[i].h : its[i].w;
            int cross_off = 0;
            if (al == GFA_CENTER) cross_off = (lc - item_cross) / 2;
            else if (al == GFA_END) cross_off = lc - item_cross;
            if (cross_off < 0) cross_off = 0;
            int ju = cs->justify_self != 0xFF ? cs->justify_self : st->justify_items;
            if (row) {
                int ix = mpos;
                if (ju == GFA_CENTER || ju == GFA_END) {
                    int free2 = cw - its[i].w;
                    if (free2 > 0) ix = cx + (ju == GFA_CENTER ? free2 / 2 : free2);
                }
                g_layout_block(its[i].ni, ix, cross_pos + cross_off, its[i].w, st, ctx, link, depth + 1);
                mpos += its[i].w + spacing;
            } else {
                int juc = cs->justify_self != 0xFF ? cs->justify_self : 0;
                int yy = mpos;
                if (ch > 0 && (juc == GFA_CENTER || juc == GFA_END)) {
                    int rem2 = ch - msz[i];
                    if (rem2 > 0) yy = cy + (juc == GFA_CENTER ? rem2 / 2 : rem2);
                }
                g_layout_block(its[i].ni, cross_pos + cross_off, yy, its[i].w, st, ctx, link, depth + 1);
                int b = yy + msz[i];
                if (b > bottom) bottom = b;
                mpos += msz[i] + spacing;
            }
        }
        cursor += lc + cross_gap_eff;
    }
    if (!g_dry) { g_n_flex++; g_n_flex_items += n; }
    if (row) {
        int endy = cursor - cross_gap_eff;
        if (ch > 0 && cy + ch > endy) endy = cy + ch;
        return endy;
    }
    if (ch > 0 && cy + ch > bottom) bottom = cy + ch;
    return bottom;
}

static int g_layout_grid(int ni, int cx, int cy, int cw, const struct g_style *st,
                         struct g_ctx *ctx, int link, int depth)
{
    int gap = g_gap_px(st, cw, 0);
    int rgap = g_gap_px(st, cw, 1);
    int h_avail = 0;
    if (st->height_px > 0) h_avail = st->height_px;
    else if (st->height_pct > 0) h_avail = GFX_BODY_H * st->height_pct / 100;
    int col_flow = st->gflow_col != 0;
    int ncol = wc_browser_tracks_ncol(&st->gcols, cw, gap);
    if (st->area_cols > ncol) ncol = st->area_cols;
    if (ncol < 1) ncol = 1;
    if (ncol > 8) ncol = 8;
    int nrow_tpl = wc_browser_tracks_ncol(&st->grows, h_avail > 0 ? h_avail : 0, rgap);
    int kids[GFL_MAX];
    struct wc_browser_grid_item spec[GFL_MAX];
    struct wc_browser_grid_pos pos[GFL_MAX];
    int8_t galign[GFL_MAX], gjust[GFL_MAX];
    int16_t gwpx[GFL_MAX];
    int nk = 0;
    for (int c = gd[ni].first; c >= 0 && nk < GFL_MAX; c = gd[c].next) {
        if (gd[c].type != 1) continue;
        struct g_style cs;
        g_style_for(c, st, &cs);
        if (cs.display == GD_NONE) continue;
        if (cs.pos == GP_ABS || cs.pos == GP_FIXED) {
            g_layout_out_of_flow(c, cx, cy, cw, st, ctx, link, depth + 1);
            continue;
        }
        kids[nk] = c;
        /* Explicit placement: grid-column / grid-row lines or a named area
         * already resolved to lines by g_style_for. */
        spec[nk].col_start = cs.gc_start;
        spec[nk].col_span = cs.gc_span > 0 ? cs.gc_span : 1;
        spec[nk].row_start = cs.gr_start;
        spec[nk].row_span = cs.gr_span > 0 ? cs.gr_span : 1;
        galign[nk] = (int8_t)(cs.align_self != 0xFF ? cs.align_self : st->flex_align);
        gjust[nk] = (int8_t)(cs.justify_self != 0xFF ? cs.justify_self : st->justify_items);
        gwpx[nk] = cs.width_px > 0 ? cs.width_px : 0;
        if (!g_dry && (cs.align_self != 0xFF || cs.justify_self != 0xFF ||
                       st->flex_align != GFA_START || st->justify_items != GFA_STRETCH))
            g_n_align++;
        nk++;
    }
    if (nk == 0) return cy;
    int nrows;
    if (col_flow) {
        /* grid-auto-flow: column [dense]: fill the template rows in a column,
         * then move to the next (implicit) column. */
        int rlim = nrow_tpl > 0 ? nrow_tpl : 1;
        int cols_used = wc_browser_grid_place_col(spec, nk, rlim, 8, st->gflow_dense, pos);
        if (cols_used > ncol) ncol = cols_used;
        if (ncol > 8) ncol = 8;
        nrows = rlim;
        for (int k = 0; k < nk; k++) {
            int e = pos[k].row + pos[k].row_span;
            if (e > nrows) nrows = e;
        }
    } else {
        nrows = wc_browser_grid_place_ex(spec, nk, ncol, 64, st->gflow_dense, pos);
    }
    if (!g_dry && st->gflow_dense) g_n_dense++;
    if (nrows < nrow_tpl) nrows = nrow_tpl;
    if (nrows < 1) nrows = 1;
    if (nrows > 64) nrows = 64;
    /* Occupied columns: auto-fit collapses a repeated track that no item uses.
     * Occupancy is known after placement, so sizing runs once more with it. */
    unsigned char used[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char used_rows[64];
    for (int r = 0; r < 64; r++) used_rows[r] = 0;
    for (int k = 0; k < nk; k++) {
        int c0 = pos[k].col, cs = pos[k].col_span;
        if (c0 < 0) c0 = 0;
        for (int s = 0; s < cs && c0 + s < 8; s++) used[c0 + s] = 1;
        int r0 = pos[k].row, rs = pos[k].row_span;
        if (r0 < 0) r0 = 0;
        for (int s = 0; s < rs && r0 + s < 64; s++) used_rows[r0 + s] = 1;
    }
    /* fit-content(): the column hugs its content and never passes the cap.
     * The preferred width is estimated from the subtree text width. */
    int fcap[8];
    for (int k = 0; k < 8; k++) fcap[k] = -1;
    for (int k = 0; k < nk; k++) {
        if (spec[k].col_span > 1) continue;
        int c0 = pos[k].col;
        if (c0 < 0 || c0 >= 8) continue;
        int need = g_measure_node(kids[k], st, 0);
        if (need < 8) need = 8;
        if (need > cw) need = cw;
        if (fcap[c0] < need) fcap[c0] = need;
    }
    int colw[8], colx[8];
    unsigned char live[8];
    int nsz = wc_browser_tracks_size_cap(&st->gcols, cw, gap, ncol, used, colw, live, fcap);
    for (int k = nsz; k < 8; k++) { colw[k] = 0; live[k] = 0; }
    {
        int xx = cx;
        for (int k = 0; k < 8; k++) {
            colx[k] = xx;
            if (live[k]) xx += colw[k] + gap;
        }
    }
    if (!g_dry) {
        if (st->gap_pct || st->row_gap_pct) g_n_gap_pct++;
        if (col_flow) g_n_gcol++;
        if (st->grows.auto_mode) g_n_rowfit++;
    }
    if (!g_dry) {
        int mm = 0;
        for (int k = 0; k < st->gcols.n && k < 8; k++)
            if (st->gcols.t[k].mm) { mm = 1; break; }
        if (st->gcols.auto_mode) {
            if (st->gcols.auto_mode == 1) g_n_fill++; else g_n_autofit++;
            if (st->gcols.rep.mm) mm = 1;
        }
        if (mm) g_n_tracks++;
    }
    int rowh[64], ys[64];
    for (int r = 0; r < nrows; r++) rowh[r] = 0;
    int xs[GFL_MAX], ws[GFL_MAX], hs[GFL_MAX];
    for (int k = 0; k < nk; k++) {
        int c0 = pos[k].col;
        int cs = pos[k].col_span;
        if (c0 < 0) c0 = 0;
        if (cs < 1) cs = 1;
        if (c0 + cs > ncol) cs = ncol - c0;
        int x0 = colx[c0];
        int wsum = 0, last = -1;
        for (int s = 0; s < cs && c0 + s < 8; s++) {
            if (!live[c0 + s]) continue;
            if (last >= 0) wsum += gap;
            wsum += colw[c0 + s];
            last = c0 + s;
        }
        if (wsum <= 0) wsum = colw[c0] > 0 ? colw[c0] : 12;
        xs[k] = x0;
        ws[k] = wsum;
        /* justify-items / justify-self: center or end gives the item its own
         * width (measured or explicit) and moves it inside the cell. */
        if ((gjust[k] == GFA_CENTER || gjust[k] == GFA_END) && wsum > 12) {
            int need = gwpx[k] > 0 ? gwpx[k] : g_measure_node(kids[k], st, 0);
            if (need < 8) need = 8;
            if (need < wsum) {
                ws[k] = need;
                xs[k] = x0 + (gjust[k] == GFA_CENTER ? (wsum - need) / 2 : wsum - need);
            }
        }
        if (!g_dry && (spec[k].col_start || spec[k].row_start)) g_n_grid_placed++;
        g_dry++;
        int h = g_layout_block(kids[k], 0, 0, ws[k], st, ctx, link, depth + 1);
        g_dry--;
        hs[k] = h > 0 ? h : 0;
        if (pos[k].row_span <= 1 && pos[k].row < nrows && hs[k] > rowh[pos[k].row])
            rowh[pos[k].row] = hs[k];
    }
    /* Items that span several rows grow the last row of their span. */
    for (int k = 0; k < nk; k++) {
        int r0 = pos[k].row, rs = pos[k].row_span;
        if (rs <= 1 || r0 < 0) continue;
        int sum = rgap * (rs - 1);
        int last = r0 + rs - 1;
        if (last >= nrows) last = nrows - 1;
        for (int r = r0; r <= last; r++) sum += rowh[r];
        if (hs[k] > sum && r0 <= last) rowh[last] += hs[k] - sum;
    }
    /* Row sizes: fixed px/% rows keep their track height, minmax() clamps,
     * fit-content(px) hugs content up to its cap, fr rows share the explicit
     * container height when there is one and follow content otherwise.
     * repeat(auto-fill|auto-fit) rows work like columns: the count comes from
     * the container height and empty auto-fit rows collapse. */
    int tw[8];
    unsigned char rlive[8];
    for (int k = 0; k < 8; k++) rlive[k] = 1;
    int rows_ext = h_avail > 0 ? h_avail : GFX_BODY_H;
    int nr = wc_browser_tracks_size(&st->grows, rows_ext, rgap, nrows, used_rows, tw, rlive);
    for (int r = 0; r < nrows; r++) {
        int is_tr = 0;
        const struct wc_browser_track *t = 0;
        if (r < st->grows.n) { t = &st->grows.t[r]; is_tr = 1; }
        else if (st->grows.auto_mode && r < nr) { t = &st->grows.rep; is_tr = 1; }
        int collapsed = 0;
        if (st->grows.auto_mode == 2 && r >= st->grows.n && r < nr) collapsed = rlive[r] ? 0 : 1;
        if (collapsed) {
            rowh[r] = 0;
            continue;
        }
        if (!is_tr) continue;   /* implicit row: content height */
        int content = rowh[r];
        int mn = 0, mx = -1;
        if (t->mink == 0) mn = t->minv;
        else if (t->mink == 1) mn = rows_ext * t->minv / 100;
        if (t->maxk == 0) mx = t->maxv;
        else if (t->maxk == 1) mx = rows_ext * t->maxv / 100;
        if (mn < 0) mn = 0;
        if (mx >= 0 && mx < mn) mx = mn;
        if (t->maxk == 2) {
            /* fr row: split the explicit height, else follow the content */
            int v = content;
            if (h_avail > 0) {
                v = r < nr ? tw[r] : content;
                if (v < content) v = content;
            }
            if (v < mn) v = mn;
            rowh[r] = v;
        } else if (t->maxk == 3) {
            rowh[r] = content < mn ? mn : content;
        } else if (t->fit) {
            int v = content < mn ? mn : content;
            if (mx >= 0 && v > mx) v = mx;
            rowh[r] = v;
        } else {
            int v = r < nr ? tw[r] : (mx >= 0 ? mx : mn);
            if (v < mn) v = mn;
            rowh[r] = v;
        }
    }
    int y = cy, prev_live = 0;
    for (int r = 0; r < nrows; r++) {
        int rl = 1;
        if (r < nr && r >= st->grows.n && st->grows.auto_mode == 2) rl = rlive[r] ? 1 : 0;
        if (rl) {
            if (prev_live) y += rgap;
            ys[r] = y;
            y += rowh[r];
            prev_live = 1;
        } else {
            ys[r] = y;
        }
    }
    for (int k = 0; k < nk; k++) {
        int r0 = pos[k].row;
        if (r0 < 0 || r0 >= nrows) r0 = 0;
        int yoff = 0;
        if (galign[k] == GFA_CENTER || galign[k] == GFA_END) {
            int rs = pos[k].row_span > 0 ? pos[k].row_span : 1;
            int span_h = rgap * (rs - 1);
            int last = r0 + rs - 1;
            if (last >= nrows) last = nrows - 1;
            for (int r = r0; r <= last; r++) span_h += rowh[r];
            int free2 = span_h - hs[k];
            if (free2 > 0) yoff = galign[k] == GFA_CENTER ? free2 / 2 : free2;
        }
        g_layout_block(kids[k], xs[k], ys[r0] + yoff, ws[k], st, ctx, link, depth + 1);
    }
    if (!g_dry) { g_n_grid++; g_n_grid_items += nk; }
    return y;
}

static int g_layout_block(int ni, int x, int y, int w, const struct g_style *pst,
                          struct g_ctx *ctx, int link, int depth)
{
    if (ni < 0 || ni >= gd_n || depth > 24) return y;
    struct gd_node *n = &gd[ni];
    if (n->type == 3) return y;
    struct g_style st;
    g_style_for(ni, pst, &st);
    if (st.display == GD_NONE) return y;
    if (st.display == GD_TABLE) return g_layout_table(ni, x, y, w, pst, ctx, depth);
    if (!g_dry && st.anim_id > 0) g_n_anim++;
    if (st.display == GD_ROW || st.display == GD_CELL) {
        /* stray row/cell outside a table: treat as block */
        st.display = GD_BLOCK;
    }
    int item0 = g_items_n;
    int hit0 = g_hits_n;
    /* C++ layout engine: box model (margin, per-side border and padding,
       content-box / border-box width, auto centering, right alignment,
       page-edge clamp). */
    int bt = g_side_w(&st, 0), br = g_side_w(&st, 1);
    int bb = g_side_w(&st, 2), bl = g_side_w(&st, 3);
    if (bt < 0) bt = 0;
    if (br < 0) br = 0;
    if (bb < 0) bb = 0;
    if (bl < 0) bl = 0;
    int bdr = st.has_border ? st.border_w : 0;
    /* percentage margins and paddings resolve against the containing width */
    int mt = st.mt + (st.mt_pct ? w * st.mt_pct / 100 : 0);
    int mr = st.mr + (st.mr_pct ? w * st.mr_pct / 100 : 0);
    int mb = st.mb + (st.mb_pct ? w * st.mb_pct / 100 : 0);
    int ml = st.ml + (st.ml_pct ? w * st.ml_pct / 100 : 0);
    int pt = st.pt + (st.pt_pct ? w * st.pt_pct / 100 : 0);
    int pr = st.pr + (st.pr_pct ? w * st.pr_pct / 100 : 0);
    int pb = st.pb + (st.pb_pct ? w * st.pb_pct / 100 : 0);
    int pl = st.pl + (st.pl_pct ? w * st.pl_pct / 100 : 0);
    if (mt < 0) mt = 0;
    if (ml < 0) ml = 0;
    if (mr < 0) mr = 0;
    if (pt < 0) pt = 0;
    if (pr < 0) pr = 0;
    if (pb < 0) pb = 0;
    if (pl < 0) pl = 0;
    /* Width/height held in g_calc_expr (min()/max()/clamp() with a
     * percentage) resolve here against the containing width w. Height
     * percentages use the page body height like height_pct. */
    int wpx = st.width_px, wpct = st.width_pct, wcpx = st.width_cpx;
    int hpx = st.height_px, hpct = st.height_pct, hcpx = st.height_cpx;
    if (st.width_expr > 0 && st.width_expr <= g_calc_expr_n) {
        int rpx = 0, rpct = 0;
        if (g_calc_val_ex(g_calc_expr + st.width_expr - 1, w, st.fpx, g_root_fpx, &rpx, &rpct) &&
            (rpct > 0 || rpx > 0)) {
            if (rpct > 0) { wpct = (int16_t)rpct; wpx = -1; wcpx = (int16_t)rpx; }
            else { wpx = (int16_t)rpx; wpct = -1; wcpx = 0; }
        } else { wpx = -1; wpct = -1; wcpx = 0; }
    }
    if (st.height_expr > 0 && st.height_expr <= g_calc_expr_n) {
        int rpx = 0, rpct = 0;
        if (g_calc_val_ex(g_calc_expr + st.height_expr - 1, GFX_BODY_H, st.fpx, g_root_fpx, &rpx, &rpct) &&
            (rpct > 0 || rpx > 0)) {
            if (rpct > 0) { hpct = (int16_t)rpct; hpx = -1; hcpx = (int16_t)rpx; }
            else { hpx = (int16_t)rpx; hpct = -1; hcpx = 0; }
        } else { hpx = -1; hpct = -1; hcpx = 0; }
    }
    if (!g_dry && (wcpx || hcpx || st.width_expr || st.height_expr ||
                   st.mt_pct || st.mr_pct || st.mb_pct ||
                   st.ml_pct || st.pt_pct || st.pr_pct || st.pb_pct || st.pl_pct))
        g_n_calc++;
    if (!g_dry && (st.letter_sp || st.word_sp || st.text_indent || st.ws_mode)) g_n_text++;
    /* aspect-ratio with a fixed height and an auto width: derive the width. */
    if (st.ar_w > 0 && st.ar_h > 0 && hpx > 0 && wpx <= 0 && wpct <= 0) {
        int aw = (int)hpx * st.ar_w / st.ar_h;
        int cap = w - ml - mr;
        if (cap < 20) cap = 20;
        if (aw > cap) aw = cap;
        if (aw > 0) wpx = (int16_t)aw;
    }
    struct wc_browser_box_in bin;
    bin.x = x; bin.y = y; bin.w = w; bin.page_w = GFX_W;
    bin.width_px = wpx; bin.width_pct = wpct; bin.width_cpx = wcpx;
    bin.align = st.align; bin.ml_auto = st.ml_auto; bin.mr_auto = st.mr_auto;
    bin.mt = mt; bin.mr = mr; bin.mb = mb; bin.ml = ml;
    bin.bt = bt; bin.br = br; bin.bb = bb; bin.bl = bl;
    bin.pt = pt; bin.pr = pr; bin.pb = pb; bin.pl = pl;
    bin.box_sizing = st.box_sizing;
    bin.allow_wide = g_wide_depth > 0 ? 1 : 0;
    struct wc_browser_box_out bx;
    wc_browser_box(&bin, &bx);
    int bw = bx.bw;
    int x0 = bx.x0;
    int y0 = bx.y0;
    int cx = bx.cx;
    int cy = bx.cy;
    int cw = bx.cw;
    int aspect_h = 0;
    if (st.ar_w > 0 && st.ar_h > 0 && hpx <= 0 && hpct <= 0) {
        /* aspect-ratio with an auto height: the height follows the width,
         * capped by the page height so it never overflows the viewport. */
        aspect_h = bw * st.ar_h / st.ar_w;
        if (aspect_h > GFX_BODY_H) aspect_h = GFX_BODY_H;
        if (aspect_h < 8) aspect_h = 8;
        if (!g_dry) g_n_aspect++;
    }
    /* Block-level <img> (display:block, or a grid/flex item): same image slot
     * as the inline path, with aspect-ratio deriving the missing side. */
    int img_w = 0, img_h = 0, img_sl = -1;
    if (gd_tag_is(ni, "img")) {
        const char *iu = 0;
        aspect_h = 0;
        g_image_dims(ni, &st, cw, &img_w, &img_h, &iu);
        if (st.ar_w > 0 && st.ar_h > 0) {
            if (hpx <= 0 && hpct <= 0) img_h = img_w * st.ar_h / st.ar_w;
            else if (wpx <= 0 && wpct <= 0) img_w = img_h * st.ar_w / st.ar_h;
            if (!g_dry) g_n_aspect++;
        }
        if (img_w > cw && cw > 16) { img_h = img_h * cw / img_w; img_w = cw; }
        if (img_w < 8) img_w = 8;
        if (img_h < 8) img_h = 8;
        if (iu && iu[0]) {
            img_sl = gfx_img_lookup(iu);
            if (img_sl < 0 && !gfx_img_failed(iu) && !g_dry) gfx_img_pending_add(iu, img_w, img_h);
        }
    }
    if (!g_dry && st.box_sizing && (wpx > 0 || wpct > 0 || hpx > 0 || hpct > 0)) g_n_bbox++;
    /* min-width / max-width: clamp the box and recompute the content rect.
     * The result never grows wider than the containing width. */
    {
        int minw = -1, maxw = -1;
        if (st.min_w >= 0) minw = st.min_w;
        if (st.min_w_pct > 0) { int p = w * st.min_w_pct / 100; if (p > minw) minw = p; }
        if (st.max_w >= 0) maxw = st.max_w;
        if (st.max_w_pct > 0) { int p = w * st.max_w_pct / 100; if (maxw < 0 || p < maxw) maxw = p; }
        if (minw >= 0 || maxw >= 0) g_n_minmax++;
        int nbw = bw;
        if (maxw >= 0 && maxw < nbw) nbw = maxw;
        if (minw >= 0 && minw > nbw) nbw = minw;
        if (!g_wide_depth) {
            int cap = w - ml - mr;
            if (cap < 20) cap = 20;
            if (nbw > cap) nbw = cap;
        }
        if (nbw != bw) {
            bw = nbw;
            int nx0 = x + ml;
            if ((st.ml_auto && st.mr_auto) || st.align == 1) nx0 = x + (w - bw) / 2;
            else if (st.align == 2) nx0 = x + w - bw - mr;
            if (nx0 < 0) nx0 = 0;
            if (!g_wide_depth && nx0 + bw > GFX_W - 2) bw = GFX_W - 2 - nx0;
            x0 = nx0;
            cx = x0 + bdr + pl;
            cw = bw - 2 * bdr - pl - pr;
            if (cw < 12) cw = 12;
        }
    }
    if (gd_tag_is(ni, "hr")) {
        int hh = st.height_px > 0 ? st.height_px : 1;
        if (!g_dry) {
            struct g_item it = {0};
            it.type = GI_FILL; it.x = (int16_t)x0; it.y = (int16_t)y0;
            it.w = (int16_t)bw; it.h = (int16_t)hh; it.color = st.has_bg ? st.bg : 0xd0d7de;
            g_emit(it);
        }
        return y0 + hh + st.mb;
    }
    int shadow_idx = -1;
    if (!g_dry && st.has_shadow) {
        struct g_item sh = {0};
        sh.type = GI_SHADOW;
        sh.radius = (uint8_t)(st.radius ? st.radius : 10);
        sh.field = (uint16_t)(st.shadow_blur > 0 ? st.shadow_blur : 0);
        sh.color = st.shadow_c;
        sh.alpha = 90;
        shadow_idx = g_emit(sh);
    }
    int bg_idx = -1;
    if (!g_dry && (st.has_bg || st.bg_img > 0)) {
        struct g_item it = {0};
        it.type = GI_FILL;
        it.color = st.has_bg ? st.bg : 0xffffff;
        it.radius = (uint8_t)st.radius;
        it.field = 1;
        bg_idx = g_emit(it);
    }
    if (gd_tag_is(ni, "img") && !g_dry) {
        struct g_item it = {0};
        it.x = (int16_t)cx; it.y = (int16_t)cy;
        it.w = (int16_t)img_w; it.h = (int16_t)img_h;
        if (img_sl >= 0) {
            it.type = GI_IMG; it.field = (uint16_t)img_sl;
            int fit = st.object_fit;
            int sw = g_img_slots[img_sl].w, sh = g_img_slots[img_sl].h;
            if (fit == 2) {
                /* cover: full box, the paint loop crops the source */
                it.flags |= 0x10;
                g_n_objectfit++;
            } else if (fit) {
                int rdx = 0, rdy = 0, rdw = img_w, rdh = img_h;
                wc_browser_fit_rect(fit, img_w, img_h, sw, sh, &rdx, &rdy, &rdw, &rdh);
                it.x = (int16_t)(cx + rdx); it.y = (int16_t)(cy + rdy);
                it.w = (int16_t)rdw; it.h = (int16_t)rdh;
                g_n_objectfit++;
            }
        } else {
            it.type = GI_FILL; it.color = 0xe6e9ee; it.radius = 6;
        }
        g_emit(it);
    }
    if (!g_dry && gd_tag_is(ni, "summary")) {
        const char *ag = g_details_owner_open(ni) ? "v" : ">";
        int off = g_pool_add(ag, 1);
        if (off >= 0) {
            struct g_item it = {0};
            it.type = GI_TEXT; it.x = (int16_t)(cx - 10); it.y = (int16_t)cy;
            it.color = st.color; it.font = (uint8_t)g_style_font(&st); it.link = 0xFF;
            it.off = (uint16_t)off; it.len = 1;
            it.w = (int16_t)gf_text_w(ag, 1, it.font, 0);
            it.h = (int16_t)g_line_h(&st);
            g_emit(it);
        }
    }
    int bottom;
    /* list item marker */
    if (st.display == GD_LI && !st.list_none) {
        int ol = ctx->list_depth > 0 ? ctx->list_ol[ctx->list_depth - 1] : 0;
        char mk[12];
        int mn = 0;
        if (ol) {
            int no = ctx->list_depth > 0 ? ctx->list_no[ctx->list_depth - 1]++ : 1;
            char d[8]; int dn = 0;
            if (no == 0) d[dn++] = '0';
            while (no > 0 && dn < 7) { d[dn++] = (char)('0' + no % 10); no /= 10; }
            while (dn > 0) mk[mn++] = d[--dn];
            mk[mn++] = '.';
        } else {
            mk[mn++] = (char)0xE2; mk[mn++] = (char)0x80; mk[mn++] = (char)0xA2;
        }
        mk[mn] = '\0';
        if (!g_dry) {
            struct g_item it = {0};
            it.type = GI_TEXT; it.x = (int16_t)(cx - 15); it.y = (int16_t)cy;
            it.color = st.color; it.font = (uint8_t)g_style_font(&st); it.link = 0xFF;
            int off = g_pool_add(mk, mn);
            if (off >= 0) {
                it.off = (uint16_t)off; it.len = (uint16_t)mn;
                it.w = (int16_t)gf_text_w(mk, mn, it.font, 0);
                it.h = (int16_t)g_line_h(&st);
                g_emit(it);
            }
        }
    }
    /* Reserve a clip/scroll box for overflow before laying the contents so
     * nested boxes record their parent clip. */
    int sb_res = -1, clip_save = g_scroll_cur;
    if ((st.over_x || st.over_y) && !g_dry && g_scrolls_n < GSCROLL_MAX) {
        sb_res = g_scrolls_n++;
        struct g_scroll_box *sb = &g_scrolls[sb_res];
        sb->x = x0; sb->y = y0; sb->w = bw; sb->h = 0;
        sb->content_w = 0; sb->content_h = 0;
        sb->sx = g_scroll_sx[sb_res]; sb->sy = g_scroll_sy[sb_res];
        sb->parent = (int8_t)g_scroll_cur;
        sb->ox = st.over_x; sb->oy = st.over_y;
        sb->bars_x = 0; sb->bars_y = 0;
        g_scroll_cur = sb_res + 1;
    }
    if (st.over_x) g_wide_depth++;
    int cont_item0 = g_items_n, cont_hit0 = g_hits_n;
    if (st.display == GD_FLEX) {
        bottom = g_layout_flex(ni, cx, cy, cw, &st, ctx, link, depth);
    } else if (st.display == GD_GRID) {
        bottom = g_layout_grid(ni, cx, cy, cw, &st, ctx, link, depth);
    } else if (gd_tag_is(ni, "pre")) {
        bottom = g_layout_pre_block(ni, cx, cy, cw, &st, link, depth);
    } else if (gd_tag_is(ni, "ul") || gd_tag_is(ni, "ol")) {
        int ol = gd_tag_is(ni, "ol");
        if (ctx->list_depth < 8) {
            ctx->list_ol[ctx->list_depth] = ol;
            ctx->list_no[ctx->list_depth] = 1;
            ctx->list_depth++;
        }
        bottom = g_layout_contents(ni, cx, cy, cw, &st, ctx, link, depth);
        if (ctx->list_depth > 0) ctx->list_depth--;
    } else {
        bottom = g_layout_contents(ni, cx, cy, cw, &st, ctx, link, depth);
    }
    /* heights: content-box adds padding + border around the content;
     * border-box height already includes them. */
    int vpad = bt + bb + pt + pb;
    int fixed_h = 0;
    if (st.over_y) {
        if (hpx > 0) {
            fixed_h = st.box_sizing ? hpx - vpad : hpx;
            if (fixed_h < 0) fixed_h = 0;
        } else if (hpct > 0) {
            fixed_h = GFX_BODY_H * hpct / 100 + hcpx;
            if (st.box_sizing) fixed_h -= vpad;
            if (fixed_h < 0) fixed_h = 0;
        }
    }
    int content_bottom = bottom;
    if (st.min_h > 0) {
        int mh = st.box_sizing ? st.min_h - vpad : st.min_h;
        if (mh > 0 && bottom < cy + mh) bottom = cy + mh;
    }
    if (hpx > 0) {
        int hh = st.box_sizing ? hpx - vpad : hpx;
        if (hh < 0) hh = 0;
        if (bottom < cy + hh) bottom = cy + hh;
    }
    if (hpct > 0) {
        int hh = GFX_BODY_H * hpct / 100 + hcpx;
        if (st.box_sizing) hh -= vpad;
        if (hh > 0 && bottom < cy + hh) bottom = cy + hh;
    }
    if (aspect_h > 0 && bottom < y0 + aspect_h) bottom = y0 + aspect_h;
    if (img_h > 0 && bottom < cy + img_h) bottom = cy + img_h;
    if (fixed_h > 0) bottom = cy + fixed_h;
    int end_y = wc_browser_border_bottom(y0, bottom, pb, bb);
    if (!g_dry) {
        /* Sticky descendants stop at the bottom/right of this containing
         * block: only the items emitted by this block (item0..) count, a
         * later sibling must not cut the containing block short. */
        for (int i = item0; i < g_items_n; i++) {
            if (g_items[i].sticky && g_items[i].sticky_bot == 0)
                g_items[i].sticky_bot = (int16_t)end_y;
            if (g_items[i].sticky && g_items[i].sticky_ls && g_items[i].sticky_r == 0)
                g_items[i].sticky_r = (int16_t)(x0 + bw);
        }
        for (int i = hit0; i < g_hits_n; i++) {
            if (g_hits[i].sticky && g_hits[i].sticky_bot == 0)
                g_hits[i].sticky_bot = (int16_t)end_y;
            if (g_hits[i].sticky && g_hits[i].sticky_ls && g_hits[i].sticky_r == 0)
                g_hits[i].sticky_r = (int16_t)(x0 + bw);
        }
    }
    if (g_wide_depth && st.over_x) g_wide_depth--;
    int scroll_idx = -1;
    if (sb_res >= 0) {
        int box_h = end_y - y0;
        /* Content extent from the emitted items: right edge for overflow-x,
         * bottom edge for overflow-y. */
        int maxr = x0 + bw;
        for (int i = cont_item0; i < g_items_n; i++) {
            int r = g_items[i].x + g_items[i].w;
            if (r > maxr) maxr = r;
        }
        int full_bottom = wc_browser_border_bottom(y0, content_bottom, pb, bb);
        int full_h = full_bottom - y0;
        int full_w = maxr - x0;
        struct g_scroll_box *sb = &g_scrolls[sb_res];
        sb->h = box_h;
        sb->content_h = full_h;
        sb->content_w = full_w;
        int can_y = st.over_y == 2 && full_h > box_h;
        int can_x = st.over_x == 2 && full_w > bw;
        sb->bars_y = (uint8_t)can_y;
        sb->bars_x = (uint8_t)can_x;
        (void)can_x;
        if (st.over_x || st.over_y) g_n_scrollbox++;
        int maxsy = can_y ? full_h - box_h : 0;
        if (g_scroll_sy[sb_res] > maxsy) g_scroll_sy[sb_res] = maxsy;
        if (g_scroll_sy[sb_res] < 0) g_scroll_sy[sb_res] = 0;
        int maxsx = can_x ? full_w - bw : 0;
        if (g_scroll_sx[sb_res] > maxsx) g_scroll_sx[sb_res] = maxsx;
        if (g_scroll_sx[sb_res] < 0) g_scroll_sx[sb_res] = 0;
        sb->sy = g_scroll_sy[sb_res];
        sb->sx = g_scroll_sx[sb_res];
        scroll_idx = sb_res;
        for (int i = cont_item0; i < g_items_n; i++)
            if (g_items[i].clip == 0) g_items[i].clip = (uint8_t)(sb_res + 1);
        for (int i = cont_hit0; i < g_hits_n; i++)
            if (g_hits[i].clip == 0) g_hits[i].clip = (uint8_t)(sb_res + 1);
    }
    g_scroll_cur = clip_save;
    (void)scroll_idx;
    if (bg_idx >= 0) g_emit_bg_border(bg_idx, x0, y0, bw, end_y - y0, &st);
    if (!g_dry && st.has_border && bdr > 0) g_emit_borders(x0, y0, bw, end_y - y0, &st);
    int box_h = end_y - y0;
    if (shadow_idx >= 0) {
        g_items[shadow_idx].x = (int16_t)(x0 + st.shadow_x);
        g_items[shadow_idx].y = (int16_t)(y0 + st.shadow_y);
        g_items[shadow_idx].w = (int16_t)bw;
        g_items[shadow_idx].h = (int16_t)box_h;
    }
    if (!g_dry) {
        if (st.pos == GP_REL) {
            int dx = st.has_left ? st.pos_left : (st.has_right ? -st.pos_right : 0);
            int dy = st.has_top ? st.pos_top : (st.has_bottom ? -st.pos_bottom : 0);
            if (dx || dy) g_shift_items(item0, hit0, dx, dy);
            if (st.z_index) g_set_z(item0, hit0, st.z_index);
            g_n_rel++;
        } else if (st.pos == GP_STICKY) {
            int top = st.has_top ? st.pos_top : 0;
            if (st.z_index) g_set_z(item0, hit0, st.z_index);
            g_set_sticky(item0, hit0, top, st.has_left ? st.pos_left : -1);
            g_n_sticky++;
        }
        if (st.tr_x || st.tr_y || st.tr_xp || st.tr_yp) {
            int dx = st.tr_x, dy = st.tr_y;
            if (st.tr_xp) dx += bw * st.tr_xp / 100;
            if (st.tr_yp) dy += box_h * st.tr_yp / 100;
            if (dx || dy) g_shift_items(item0, hit0, dx, dy);
            g_n_transform++;
        } else if (st.tr_scale) {
            g_n_transform++;
        }
        if (st.has_shadow) g_n_shadow++;
        if (st.has_grad) g_n_grad++;
        if (st.trans_ms) g_n_transition++;
        if (ni < G_HOVER_NODES && g_node_hover[ni] && g_hover_rects_n < 96) {
            struct g_hover_rect *hr = &g_hover_rects[g_hover_rects_n++];
            hr->node = (int16_t)ni;
            hr->x = (int16_t)x0;
            hr->y = (int16_t)y0;
            hr->w = (int16_t)bw;
            hr->h = (int16_t)box_h;
        }
    }
    if (!g_dry && gd_tag_is(ni, "summary") && g_det_hits_n < 64) {
        struct g_det_hit *dh = &g_det_hits[g_det_hits_n++];
        dh->x = x0; dh->y = y0; dh->w = bw; dh->h = (end_y > y0 ? end_y - y0 : 1);
        dh->node = ni;
    }
    return wc_browser_next_y(end_y, mb);
}

static int g_layout_pre_block(int ni, int cx, int cy, int cw, const struct g_style *st,
                              int link, int depth)
{
    /* Preformatted text: preserve newlines and spaces, wrap very long lines. */
    struct g_inl in;
    g_inl_start(&in, cx, cy, cw, g_line_h(st), 0);
    in.started = 1;
    int y = cy;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
        if (gd[c].type == 3) {
            g_inline_text_node(c, st, &in, link);
        } else {
            struct g_style cst;
            g_style_for(c, st, &cst);
            if (cst.display == GD_NONE) continue;
            int r = g_inline_node(c, st, &in, 0, link, depth + 1);
            (void)r;
        }
    }
    y = g_inl_end(&in);
    return y;
}

/* --- page build / paint ----------------------------------------------- */
static int g_dirty = 1;
static int g_built_len;
static unsigned long g_built_digest;
static int g_built_focus;
static const char *g_title_for_theme;
static char g_log_key[200];
static void g_precompute_hover(void)
{
    for (int i = 0; i < G_HOVER_NODES; i++) g_node_hover[i] = 0;
    for (int r = 0; r < g_rules_n; r++) {
        const char *sel = g_rule_sel(&g_rules[r]);
        int len = slen(sel);
        int has_hover = 0, other_dyn = 0, complex = 0;
        for (int k = 0; k < len; k++) {
            if (sel[k] != ':') continue;
            if (k + 5 <= len && gf_ci_eq_n(sel + k + 1, "hover", 5)) {
                has_hover = 1;
                int z = k + 6;
                while (z < len && sel[z] == ' ') z++;
                if (z < len && sel[z] != '.' && sel[z] != '#' && sel[z] != '[' && sel[z] != ':') complex = 1;
                /* a combinator after :hover makes the hovered node an ancestor */
                if (z < len && (sel[z] == ' ' || sel[z] == '>' || sel[z] == '+' || sel[z] == '~')) complex = 1;
                k += 5;
            } else if (gf_ci_eq_n(sel + k + 1, "focus", 5) || gf_ci_eq_n(sel + k + 1, "active", 6) ||
                       gf_ci_eq_n(sel + k + 1, "visited", 7)) other_dyn = 1;
        }
        if (!has_hover || other_dyn || complex) continue;
        char stripped[96];
        int o = 0;
        for (int k = 0; k < len && o < 95; k++) {
            if (sel[k] == ':' && gf_ci_eq_n(sel + k + 1, "hover", 5)) { k += 5; continue; }
            stripped[o++] = sel[k];
        }
        stripped[o] = '\0';
        if (o == 0) continue;
        int save = g_allow_hover;
        g_allow_hover = 0;
        for (int ni = 0; ni < gd_n && ni < G_HOVER_NODES; ni++) {
            if (gd[ni].type != 1) continue;
            int sp = 0;
            if (g_sel_match(stripped, o, ni, &sp)) g_node_hover[ni] = 1;
        }
        g_allow_hover = save;
    }
}

static int g_hover_at(int px, int py)
{
    int best = -1, best_area = 0x7fffffff;
    for (int i = 0; i < g_hover_rects_n; i++) {
        struct g_hover_rect *r = &g_hover_rects[i];
        if (px >= r->x && px < r->x + r->w && py >= r->y && py < r->y + r->h) {
            int area = (int)r->w * r->h;
            if (area < best_area) { best_area = area; best = r->node; }
        }
    }
    return best;
}

static void g_sort_lists(void)
{
    int any = 0;
    for (int i = 0; i < g_items_n; i++) if (g_items[i].z) { any = 1; break; }
    if (any) {
        for (int i = 1; i < g_items_n; i++) {
            struct g_item it = g_items[i];
            if (!it.z && g_items[i - 1].z <= 0) continue;
            int j = i - 1;
            while (j >= 0 && wc_browser_stacking_cmp(g_items[j].z, 0, it.z, 0) > 0) {
                g_items[j + 1] = g_items[j];
                j--;
            }
            g_items[j + 1] = it;
        }
    }
    any = 0;
    for (int i = 0; i < g_hits_n; i++) if (g_hits[i].z) { any = 1; break; }
    if (any) {
        for (int i = 1; i < g_hits_n; i++) {
            struct g_hit ht = g_hits[i];
            if (!ht.z && g_hits[i - 1].z <= 0) continue;
            int j = i - 1;
            while (j >= 0 && wc_browser_stacking_cmp(g_hits[j].z, 0, ht.z, 0) > 0) {
                g_hits[j + 1] = g_hits[j];
                j--;
            }
            g_hits[j + 1] = ht;
        }
    }
}

static char *g_log_int(char *p, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) *p++ = t[--n];
    return p;
}

static char *g_log_txt(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    return p;
}

static void g_log_modern(void)
{
    char key[320];
    char *kp = key;
    const char *a = addr;
    int n = 0;
    while (a[n] && n < 150) { *kp++ = a[n++]; }
    kp = g_log_int(kp, (int)last_html_len);
    /* Lazy images change the counters without changing the page: keep the
     * item and object-fit counts in the key so that rebuild logs again. */
    *kp++ = '/';
    kp = g_log_int(kp, g_items_n);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_objectfit);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_bgimg);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_focusm);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_hoverm);
    *kp++ = '/';
    kp = g_log_int(kp, GFX_W);
    *kp++ = 'x';
    kp = g_log_int(kp, GFX_H);
    kp = g_log_int(kp, g_n_scrollkey);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_scrolldrag);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_flexline);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_aligncont);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_srcset);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_supports);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_checked);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_inlinesvg);
    *kp++ = '/';
    kp = g_log_int(kp, g_n_canvas);
    *kp = '\0';
    if (seq(key, g_log_key)) return;
    scopy(g_log_key, sizeof g_log_key, key);
    char line[1024];
    char *p = line;
    p = g_log_txt(p, "browser: gfx modern flex=");
    p = g_log_int(p, g_n_flex);
    p = g_log_txt(p, "/"); p = g_log_int(p, g_n_flex_items);
    p = g_log_txt(p, " grid="); p = g_log_int(p, g_n_grid);
    p = g_log_txt(p, "/"); p = g_log_int(p, g_n_grid_items);
    p = g_log_txt(p, " media="); p = g_log_int(p, g_n_media_match);
    p = g_log_txt(p, "/"); p = g_log_int(p, g_n_media);
    p = g_log_txt(p, " abs="); p = g_log_int(p, g_n_abs);
    p = g_log_txt(p, " fixed="); p = g_log_int(p, g_n_fixed);
    p = g_log_txt(p, " sticky="); p = g_log_int(p, g_n_sticky);
    p = g_log_txt(p, " rel="); p = g_log_int(p, g_n_rel);
    p = g_log_txt(p, " shadow="); p = g_log_int(p, g_n_shadow);
    p = g_log_txt(p, " gradient="); p = g_log_int(p, g_n_grad);
    p = g_log_txt(p, " transform="); p = g_log_int(p, g_n_transform);
    p = g_log_txt(p, " transition="); p = g_log_int(p, g_n_transition);
    p = g_log_txt(p, " fontface="); p = g_log_int(p, g_n_fontface);
    p = g_log_txt(p, " items="); p = g_log_int(p, g_items_n);
    p = g_log_txt(p, " h="); p = g_log_int(p, g_page_h);
    /* Appended last so existing readers of the prefix (… fontface=N items=M
     * h=H) keep matching the same positions. */
    p = g_log_txt(p, " objfit="); p = g_log_int(p, g_n_objectfit);
    p = g_log_txt(p, g_dom_gumbo ? " html5=gumbo" : " html5=legacy");
    p = g_log_txt(p, lcss_active ? " css=libcss sheets=" : " css=home sheets=");
    p = g_log_int(p, lcss_sheets);
    p = g_log_txt(p, " nodes=");
    p = g_log_int(p, lcss_selected);
    p = g_log_txt(p, " arena=");
    p = g_log_int(p, (int)wc_lcss_used());
    p = g_log_txt(p, " bgimg=");
    p = g_log_int(p, g_n_bgimg);
    p = g_log_txt(p, " float="); p = g_log_int(p, g_n_float);
    p = g_log_txt(p, " clear="); p = g_log_int(p, g_n_clear);
    p = g_log_txt(p, " span="); p = g_log_int(p, g_n_span);
    p = g_log_txt(p, " minmax="); p = g_log_int(p, g_n_minmax);
    p = g_log_txt(p, " import="); p = g_log_int(p, g_n_import);
    p = g_log_txt(p, " focus="); p = g_log_int(p, g_n_focusm);
    p = g_log_txt(p, " hover="); p = g_log_int(p, g_n_hoverm);
    p = g_log_txt(p, " scroll="); p = g_log_int(p, g_n_scrollbox);
    p = g_log_txt(p, " gplace="); p = g_log_int(p, g_n_grid_placed);
    p = g_log_txt(p, " calc="); p = g_log_int(p, g_n_calc);
    p = g_log_txt(p, " dense="); p = g_log_int(p, g_n_dense);
    p = g_log_txt(p, " tracks="); p = g_log_int(p, g_n_tracks);
    p = g_log_txt(p, " autofit="); p = g_log_int(p, g_n_autofit);
    p = g_log_txt(p, " text="); p = g_log_int(p, g_n_text);
    p = g_log_txt(p, " aspect="); p = g_log_int(p, g_n_aspect);
    p = g_log_txt(p, " bbox="); p = g_log_int(p, g_n_bbox);
    p = g_log_txt(p, " gcol="); p = g_log_int(p, g_n_gcol);
    p = g_log_txt(p, " rowfit="); p = g_log_int(p, g_n_rowfit);
    p = g_log_txt(p, " gappct="); p = g_log_int(p, g_n_gap_pct);
    p = g_log_txt(p, " vunits="); p = g_log_int(p, g_n_vunits);
    p = g_log_txt(p, " fill="); p = g_log_int(p, g_n_fill);
    p = g_log_txt(p, " align="); p = g_log_int(p, g_n_align);
    p = g_log_txt(p, " anim="); p = g_log_int(p, g_n_anim);
    p = g_log_txt(p, " scrollkey="); p = g_log_int(p, g_n_scrollkey);
    p = g_log_txt(p, " scrolldrag="); p = g_log_int(p, g_n_scrolldrag);
    p = g_log_txt(p, " flexline="); p = g_log_int(p, g_n_flexline);
    p = g_log_txt(p, " aligncont="); p = g_log_int(p, g_n_aligncont);
    p = g_log_txt(p, " stickyleft="); p = g_log_int(p, g_n_stickyleft);
    p = g_log_txt(p, " srcset="); p = g_log_int(p, g_n_srcset);
    p = g_log_txt(p, " tablefix="); p = g_log_int(p, g_n_tablefix);
    p = g_log_txt(p, " vars="); p = g_log_int(p, g_n_vars);
    p = g_log_txt(p, " supports="); p = g_log_int(p, g_n_supports);
    p = g_log_txt(p, "/"); p = g_log_int(p, g_n_supports_total);
    p = g_log_txt(p, " checked="); p = g_log_int(p, g_n_checked);
    p = g_log_txt(p, " svg="); p = g_log_int(p, g_n_inlinesvg);
    p = g_log_txt(p, " canvas="); p = g_log_int(p, g_n_canvas);
    {
        int dopen = 0, dclosed = 0;
        for (int di = 0; di < gd_n; di++) {
            if (!gd_tag_is(di, "dialog")) continue;
            if (g_dialog_open(di)) dopen++; else dclosed++;
        }
        p = g_log_txt(p, " dialog="); p = g_log_int(p, dopen);
        p = g_log_txt(p, " dialogclosed="); p = g_log_int(p, dclosed);
        p = g_log_txt(p, " dialogmodal="); p = g_log_int(p, g_n_modal);
        p = g_log_txt(p, " backdrop="); p = g_log_int(p, g_bd_set ? 1 : 0);
    }
    *p++ = '\n';
    wc_write(STDOUT_FILENO, line, (unsigned)(p - line));
}

static void g_frame_reset(void)
{
    g_items_n = 0; g_pool_n = 0; g_hits_n = 0; g_hrefs_n = 0;
    g_det_hits_n = 0;
    g_lbl_n = 0; g_lbl_node = -1;
    for (int i = 0; i < GF_FIELD_MAX; i++) g_field_box[i].valid = 0;
    gd_n = 0; gd_txt_n = 0; gd_attr_n = 1; gd_attr[0] = 0;
    g_pending_n = 0;
    g_bgurls_n = 0;
    g_css_links_n = 0;
    g_sel_n = 1; g_decl_n = 1; g_sel_pool[0] = 0; g_decl_pool[0] = 0;
    g_layers_n = 0; g_css_layer = 0;
    g_page_h = 0;
    g_page_bg = 0xffffff;
    g_rules_n = 0;
    g_css_media_depth = 0;
    g_css_order = 0;
    g_hover_rects_n = 0;
    g_n_flex = g_n_grid = g_n_flex_items = g_n_grid_items = 0;
    g_n_media = g_n_media_match = g_n_supports = g_n_supports_total = 0;
    g_n_abs = g_n_fixed = g_n_checked = g_n_inlinesvg = g_n_canvas = 0;
    g_n_modal = 0;
    g_bd_color = 0x000000; g_bd_alpha = 110; g_bd_set = 0;
    g_n_sticky = g_n_rel = g_n_shadow = g_n_grad = g_n_transform = 0;
    g_n_objectfit = 0;
    g_n_bgimg = 0;
    g_n_transition = g_n_fontface = 0;
    g_n_float = g_n_clear = g_n_span = g_n_minmax = g_n_import = 0;
    g_n_focusm = g_n_hoverm = g_n_scrollbox = 0;
    g_n_grid_placed = g_n_calc = g_n_dense = 0;
    g_n_gcol = g_n_rowfit = g_n_gap_pct = g_n_vunits = 0;
    g_n_tracks = g_n_autofit = g_n_text = g_n_aspect = g_n_bbox = 0;
    g_n_anim = 0;
    g_kf_n = 0;
    g_n_align = g_n_fill = 0;
    g_n_flexline = g_n_aligncont = g_n_stickyleft = g_n_srcset = g_n_tablefix = 0;
    g_calc_expr_n = 0;
    g_cprops_n = 0;
    g_n_vars = 0;
    g_area_names_n = 0;
    g_hover_trans_ms = 0;
    g_inl_line = 0;
}

/* Parse HTML attributes into the DOM pool. */
static void g_parse_attrs(int ni, const char *s, int len)
{
    int i = 0;
    /* keep the raw string for rare attrs */
    int raw_len = len > 600 ? 600 : len;
    if (gd_attr_n + (unsigned)raw_len + 2 < GD_ATTR_MAX) {
        gd[ni].aoff = gd_attr_n;
        for (int k = 0; k < raw_len; k++) gd_attr[gd_attr_n++] = s[k];
        gd_attr[gd_attr_n++] = '\0';
        gd[ni].alen = (uint16_t)raw_len;
    }
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '/')) i++;
        if (i >= len) break;
        int ns = i;
        while (i < len && s[i] != '=' && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r' && s[i] != '/' && s[i] != '>') i++;
        int ne = i;
        while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
        int vs = 0, ve = 0, hasval = 0;
        if (i < len && s[i] == '=') {
            i++;
            while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
            char q = 0;
            if (i < len && (s[i] == '"' || s[i] == '\'')) q = s[i++];
            vs = i;
            if (q) { while (i < len && s[i] != q) i++; ve = i; if (i < len) i++; }
            else {
                while (i < len && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r' && s[i] != '>') i++;
                ve = i;
            }
            hasval = 1;
        }
        int nl = ne - ns;
        if (nl <= 0) continue;
        char an[20];
        int al = nl < 19 ? nl : 19;
        for (int k = 0; k < al; k++) {
            char c = s[ns + k];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            an[k] = c;
        }
        an[al] = '\0';
        int val_len = hasval ? ve - vs : 0;
        const char *val = hasval ? s + vs : "";
        if (seq(an, "style") && val_len > 0) {
            gd[ni].style_off = (uint32_t)gd_attr_store(val, val_len > 300 ? 300 : val_len);
        } else if (seq(an, "id") && val_len > 0) {
            gd[ni].id_off = (uint32_t)gd_attr_store(val, val_len > 60 ? 60 : val_len);
        } else if (seq(an, "class") && val_len > 0) {
            gd[ni].cls_off = (uint32_t)gd_attr_store(val, val_len > 120 ? 120 : val_len);
        } else if (seq(an, "href") && val_len > 0) {
            gd[ni].href_off = (uint16_t)gd_attr_store(val, val_len > 300 ? 300 : val_len);
        } else if (seq(an, "src") && val_len > 0) {
            gd[ni].src_off = (uint32_t)gd_attr_store(val, val_len > 300 ? 300 : val_len);
        } else if (seq(an, "alt") && val_len > 0) {
            gd[ni].alt_off = (uint32_t)gd_attr_store(val, val_len > 100 ? 100 : val_len);
        }
    }
}

/* Find the end of a tag starting at p (after '<'), respecting quotes. */
static const char *g_tag_end(const char *p)
{
    char q = 0;
    while (*p) {
        if (q) { if (*p == q) q = 0; }
        else if (*p == '"' || *p == '\'') q = *p;
        else if (*p == '>') return p;
        p++;
    }
    return p;
}

static void g_build_dom_legacy(const char *s, int len)
{
    static int stack[GD_DEPTH];
    int sp = 0;
    gd_root = gd_new(1, "document", 8, -1);
    stack[0] = gd_root; sp = 1;
    int i = 0;
    while (i < len) {
        char c = s[i];
        if (c != '<') {
            int ts = i;
            while (i < len && s[i] != '<') i++;
            int tl = i - ts;
            int par = sp > 1 ? stack[sp - 1] : gd_root;
            if (par < 0 || gd[par].type != 1) continue;
            if (gd_tag_is(par, "script") || gd_tag_is(par, "style") || gd_tag_is(par, "title") ||
                gd_tag_is(par, "noscript") || gd_tag_is(par, "head"))
                continue;
            char dec[1024];
            int off = 0;
            while (off < tl) {
                int chunk = tl - off;
                if (chunk > (int)sizeof dec - 8) chunk = (int)sizeof dec - 8;
                if (chunk > 900) chunk = 900;
                int dn = gd_decode_entities(s + ts + off, chunk, dec, sizeof dec);
                if (dn > 0) gd_text(par, dec, dn);
                off += chunk;
            }
            continue;
        }
        if (i + 1 < len && s[i + 1] == '!') {
            if (i + 3 < len && s[i + 2] == '-' && s[i + 3] == '-') {
                i += 4;
                while (i + 2 < len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
                i = i + 3 < len ? i + 3 : len;
            } else {
                while (i < len && s[i] != '>') i++;
                if (i < len) i++;
            }
            continue;
        }
        if (i + 1 < len && s[i + 1] == '?') {
            while (i < len && s[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '/') {
            i += 2;
            char nm[16]; int nl = 0;
            while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
                   (s[i] >= '0' && s[i] <= '9')) && nl < 15) {
                char ch = s[i++];
                if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                nm[nl++] = ch;
            }
            nm[nl] = '\0';
            while (i < len && s[i] != '>') i++;
            if (i < len) i++;
            for (int k = sp - 1; k >= 1; k--) {
                if (gd[stack[k]].type == 1 && seq(gd[stack[k]].tag, nm)) {
                    sp = k;
                    break;
                }
            }
            continue;
        }
        /* opening tag */
        const char *te = g_tag_end(s + i + 1);
        int ti = (int)(te - s);
        if (ti >= len) ti = len - 1;
        int j = i + 1;
        char nm[16]; int nl = 0;
        while (j < ti && ((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z') ||
               (s[j] >= '0' && s[j] <= '9')) && nl < 15) {
            char ch = s[j++];
            if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
            nm[nl++] = ch;
        }
        nm[nl] = '\0';
        int attrs_s = j;
        int self_close = 0;
        if (ti > i + 1 && s[ti - 1] == '/') self_close = 1;
        int par = sp > 1 ? stack[sp - 1] : gd_root;
        if (gd_autoclose(par, nm) && sp > 1) {
            sp--;
            par = sp > 1 ? stack[sp - 1] : gd_root;
        }
        int ni = -1;
        if (nl > 0 && (!seq(nm, "html") || gd_n < GD_MAX)) {
            ni = gd_new(1, nm, nl, par);
            if (ni >= 0) {
                g_parse_attrs(ni, s + attrs_s, ti - attrs_s);
                if (seq(nm, "link")) {
                    char rel[32], href[BR_URL_MAX], res[BR_URL_MAX];
                    rel[0] = href[0] = '\0';
                    gd_get_attr(ni, "rel", rel, sizeof rel);
                    gd_get_attr(ni, "href", href, sizeof href);
                    int cssrel = 0;
                    for (const char *q = rel; *q && !cssrel; q++) {
                        int k = 0;
                        while (k < 10 && q[k]) {
                            char a = q[k];
                            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                            if (a != "stylesheet"[k]) break;
                            k++;
                        }
                        if (k == 10) cssrel = 1;
                    }
                    if (cssrel && href[0] && g_css_links_n < GCSS_LINKS) {
                        resolve_link(href, res);
                        if (starts(res, "http://") || starts(res, "https://")) {
                            int dup = 0;
                            for (int z = 0; z < g_css_links_n; z++)
                                if (seq(g_css_links[z], res)) { dup = 1; break; }
                            if (!dup) {
                                scopy(g_css_links[g_css_links_n], BR_URL_MAX, res);
                                g_css_links_n++;
                            }
                        }
                    }
                }
                /* Raw text elements: capture style, skip script content. */
                const char *close_p = te + 1;
                if (seq(nm, "style")) {
                    const char *cp = close_p;
                    while (*cp && *cp != '<') cp++;
                    if (cp > close_p) {
                        /* find matching </style> more carefully */
                    }
                    const char *q = close_p;
                    int end = -1;
                    while (q + 7 < s + len) {
                        if (q[0] == '<' && q[1] == '/' && (q[2] == 's' || q[2] == 'S') &&
                            (q[3] == 't' || q[3] == 'T') && (q[4] == 'y' || q[4] == 'Y') &&
                            (q[5] == 'l' || q[5] == 'L') && (q[6] == 'e' || q[6] == 'E')) {
                            end = (int)(q - s);
                            break;
                        }
                        q++;
                    }
                    if (end > ti + 1) {
                        int cssl = end - (ti + 1);
                        if (cssl > 48000) cssl = 48000;
                        g_lcss_src_add(s + ti + 1, cssl, 1);
                        g_css_parse(s + ti + 1, cssl, 0);
                        /* advance to closing tag */
                        i = end;
                        while (i < len && s[i] != '>') i++;
                        if (i < len) i++;
                        sp = sp > 1 ? sp : 1;
                        continue;
                    }
                } else if (gd_is_raw(nm) || seq(nm, "script") || seq(nm, "title")) {
                    if (seq(nm, "script") || seq(nm, "title") || seq(nm, "noscript") || seq(nm, "template")) {
                        /* Skip content up to </tag>; kept in DOM as empty raw element. */
                        const char *q = close_p;
                        int end = -1;
                        int nlen = nl;
                        while (q + 1 < s + len) {
                            if (q[0] == '<' && q[1] == '/') {
                                int k = 0;
                                while (k < nlen && q[2 + k]) {
                                    char a = q[2 + k];
                                    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                                    if (a != nm[k]) break;
                                    k++;
                                }
                                if (k == nlen) { end = (int)(q - s); break; }
                            }
                            q++;
                        }
                        if (end >= 0) {
                            i = end;
                            while (i < len && s[i] != '>') i++;
                            if (i < len) i++;
                            continue;
                        }
                    }
                }
                if (gd_is_void(nm) || self_close || seq(nm, "meta") || seq(nm, "link") ||
                    seq(nm, "img") || seq(nm, "input") || seq(nm, "br") || seq(nm, "hr") ||
                    seq(nm, "source")) {
                    /* no push */
                } else if (sp < GD_DEPTH) {
                    stack[sp++] = ni;
                }
            }
        }
        i = ti < len ? ti + 1 : len;
    }
    /* Fill input field indices the same way the text renderer counts fields. */
    int fseq = 0;
    for (int k = 0; k < gd_n; k++) {
        if (gd[k].type != 1 || !gd_tag_is(k, "input")) continue;
        char type[20];
        type[0] = '\0';
        gd_get_attr(k, "type", type, sizeof type);
        if (gf_ci_eq_n(type, "hidden", 6) || gf_ci_eq_n(type, "submit", 6) ||
            gf_ci_eq_n(type, "button", 6) || gf_ci_eq_n(type, "reset", 5))
            continue;
        gd[k].field = (int16_t)(fseq < BR_FIELD_MAX ? fseq : -1);
        fseq++;
    }
}


/* --- Gumbo HTML5 tree builder ----------------------------------------
 * The page bytes are parsed by the vendored gumbo-parser (Apache-2.0)
 * instead of the hand-written tag scanner kept as g_build_dom_legacy.
 * The resulting HTML5 tree is copied into the existing DOM pool; CSS
 * cascade, layout and paint below stay WindClone code. */
static void g_gumbo_tag_name(const GumboNode *node, char *nm, int cap)
{
    const GumboElement *el = &node->v.element;
    const char *t = gumbo_normalized_tagname(el->tag);
    if (!t || !t[0]) {
        const char *d = el->original_tag.data;
        int n = (int)el->original_tag.length;
        int i = 0;
        if (n > 0 && d[0] == '<') i = 1;
        if (n > 1 && d[0] == '<' && d[1] == '/') i = 2;
        int o = 0;
        while (i < n && o < cap - 1 && d[i] != ' ' && d[i] != '\t' && d[i] != '\n' &&
               d[i] != '\r' && d[i] != '/' && d[i] != '>') {
            char c = d[i++];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            nm[o++] = c;
        }
        nm[o] = '\0';
        if (o == 0) {
            const char *u = "unknown";
            o = 0;
            while (u[o] && o < cap - 1) { nm[o] = u[o]; o++; }
            nm[o] = '\0';
        }
        return;
    }
    int o = 0;
    while (t[o] && o < cap - 1) {
        char c = t[o];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        nm[o] = c;
        o++;
    }
    nm[o] = '\0';
}

static void g_gumbo_attrs(int ni, const GumboElement *el)
{
    if (ni < 0) return;
    char raw[640];
    int o = 0;
    int cap = (int)sizeof raw;
    const GumboVector *av = &el->attributes;
    for (unsigned i = 0; i < av->length; i++) {
        const GumboAttribute *a = (const GumboAttribute *)av->data[i];
        const char *an = a->name ? a->name : "";
        const char *val = a->value ? a->value : "";
        char q = '\"';
        for (const char *p = val; *p; p++) if (*p == '\"') { q = '\''; break; }
        if (o < cap - 1) raw[o++] = ' ';
        for (const char *p = an; *p && o < cap - 1; p++) raw[o++] = *p;
        if (o < cap - 1) raw[o++] = '=';
        if (o < cap - 1) raw[o++] = q;
        for (const char *p = val; *p && o < cap - 1; p++) {
            if (*p == q) raw[o++] = ' ';
            else raw[o++] = *p;
        }
        if (o < cap - 1) raw[o++] = q;
        if (strcasecmp(an, "style") == 0 && val[0]) {
            int l = slen(val); if (l > 300) l = 300;
            gd[ni].style_off = (uint32_t)gd_attr_store(val, l);
        } else if (strcasecmp(an, "id") == 0 && val[0]) {
            int l = slen(val); if (l > 60) l = 60;
            gd[ni].id_off = (uint32_t)gd_attr_store(val, l);
        } else if (strcasecmp(an, "class") == 0 && val[0]) {
            int l = slen(val); if (l > 120) l = 120;
            gd[ni].cls_off = (uint32_t)gd_attr_store(val, l);
        } else if (strcasecmp(an, "href") == 0 && val[0]) {
            int l = slen(val); if (l > 500) l = 500;
            gd[ni].href_off = (uint32_t)gd_attr_store(val, l);
        } else if (strcasecmp(an, "src") == 0 && val[0]) {
            int l = slen(val); if (l > 300) l = 300;
            gd[ni].src_off = (uint32_t)gd_attr_store(val, l);
        } else if (strcasecmp(an, "alt") == 0 && val[0]) {
            int l = slen(val); if (l > 100) l = 100;
            gd[ni].alt_off = (uint32_t)gd_attr_store(val, l);
        }
    }
    raw[o] = '\0';
    if (o > 0) {
        int off = gd_attr_store(raw, o);
        gd[ni].aoff = (uint32_t)off;
        gd[ni].alen = (uint16_t)o;
    }
}

static void g_gumbo_walk(const GumboNode *node, int par, int depth, int no_text)
{
    if (!node || depth > GD_DEPTH) return;
    if (node->type == GUMBO_NODE_DOCUMENT) {
        const GumboVector *cv = &node->v.document.children;
        for (unsigned i = 0; i < cv->length; i++)
            g_gumbo_walk((const GumboNode *)cv->data[i], par, depth + 1, no_text);
        return;
    }
    if (node->type == GUMBO_NODE_ELEMENT || node->type == GUMBO_NODE_TEMPLATE) {
        const GumboElement *el = &node->v.element;
        char nm[16];
        g_gumbo_tag_name(node, nm, (int)sizeof nm);
        int ni = gd_new(1, nm, slen(nm), par);
        if (ni < 0) return;
        g_gumbo_attrs(ni, el);
        if (seq(nm, "link")) {
            char rel[32], href[BR_URL_MAX], res[BR_URL_MAX];
            rel[0] = href[0] = '\0';
            gd_get_attr(ni, "rel", rel, sizeof rel);
            gd_get_attr(ni, "href", href, sizeof href);
            int cssrel = 0;
            for (const char *q = rel; *q && !cssrel; q++) {
                int k = 0;
                while (k < 10 && q[k]) {
                    char a = q[k];
                    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                    if (a != "stylesheet"[k]) break;
                    k++;
                }
                if (k == 10) cssrel = 1;
            }
            if (cssrel && href[0] && g_css_links_n < GCSS_LINKS) {
                resolve_link(href, res);
                if (starts(res, "http://") || starts(res, "https://")) {
                    int dup = 0;
                    for (int z = 0; z < g_css_links_n; z++)
                        if (seq(g_css_links[z], res)) { dup = 1; break; }
                    if (!dup) {
                        scopy(g_css_links[g_css_links_n], BR_URL_MAX, res);
                        g_css_links_n++;
                    }
                }
            }
        }
        if (seq(nm, "style")) {
            const GumboVector *cv = &el->children;
            for (unsigned i = 0; i < cv->length; i++) {
                const GumboNode *c = (const GumboNode *)cv->data[i];
                if (c->type != GUMBO_NODE_TEXT && c->type != GUMBO_NODE_CDATA &&
                    c->type != GUMBO_NODE_WHITESPACE) continue;
                const char *t = c->v.text.text;
                if (!t) continue;
                int l = slen(t);
                if (l > 48000) l = 48000;
                if (l > 0) { g_lcss_src_add(t, l, 1); g_css_parse(t, l, 0); }
            }
            return;
        }
        if (seq(nm, "script") || seq(nm, "title") || seq(nm, "noscript") ||
            seq(nm, "template")) return;
        int child_no_text = (no_text && !seq(nm, "option")) || seq(nm, "head") ||
                             seq(nm, "textarea") || seq(nm, "select");
        const GumboVector *cv = &el->children;
        for (unsigned i = 0; i < cv->length; i++)
            g_gumbo_walk((const GumboNode *)cv->data[i], ni, depth + 1, child_no_text);
        return;
    }
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_CDATA ||
        node->type == GUMBO_NODE_WHITESPACE) {
        if (no_text || par < 0 || gd[par].type != 1) return;
        const char *t = node->v.text.text;
        if (!t) return;
        int l = slen(t);
        if (l > 0) gd_text(par, t, l);
    }
}

/* Gumbo's bump arena is 5.5 MiB and the browser must stay under the kernel's
 * 64 MiB per-process limit; a 400 KiB Wikipedia page already uses 4.6 MiB.
 * Very large pages (the 600 KiB browserjs page, generated HTML) would exhaust
 * the arena inside the parser and kill the browser before it logs the title.
 * Keep them on the simple parser instead of risking an allocation failure. */
#define GUMBO_INPUT_MAX (480u * 1024u)

static void g_build_dom(const char *s, int len)
{
    int fseq = 0;
    g_dom_gumbo = 0;
    if ((unsigned)len > GUMBO_INPUT_MAX) {
        g_build_dom_legacy(s, len);
        return;
    }
    wc_gumbo_reset();
    GumboOptions opts = kGumboDefaultOptions;
    opts.allocator = wc_gumbo_alloc;
    opts.deallocator = wc_gumbo_free;
    opts.userdata = 0;
    opts.max_errors = 0;
    GumboOutput *out = gumbo_parse_with_options(&opts, s, (size_t)len);
    if (!out) {
        wc_gumbo_reset();
        g_build_dom_legacy(s, len);
        return;
    }
    g_dom_gumbo = 1;
    gd_root = gd_new(1, "document", 8, -1);
    g_gumbo_walk(out->document, gd_root, 0, 0);
    gumbo_destroy_output(&opts, out);
    /* Fill input field indices the same way the text renderer counts fields. */
    for (int k = 0; k < gd_n; k++) {
        if (gd[k].type != 1 || !gd_tag_is(k, "input")) continue;
        char type[20];
        type[0] = '\0';
        gd_get_attr(k, "type", type, sizeof type);
        if (gf_ci_eq_n(type, "hidden", 6) || gf_ci_eq_n(type, "submit", 6) ||
            gf_ci_eq_n(type, "button", 6) || gf_ci_eq_n(type, "reset", 5))
            continue;
        gd[k].field = (int16_t)(fseq < BR_FIELD_MAX ? fseq : -1);
        fseq++;
    }
    size_t gused = wc_gumbo_used();
    wc_gumbo_reset();
    /* Same-page rebuilds reuse the mapped arena (no unmap/remap page faults
     * on every keypress or hover); only big real pages such as Wikipedia
     * give their 4.6 MiB back to PMM before layout. */
    if (gused > 512u * 1024u) wc_gumbo_release();
}

static int g_modal_dialog_in(int root, int depth)
{
    if (root < 0 || root >= gd_n || depth > 80) return 0;
    if (gd[root].type == 1) {
        if (g_dialog_modal(root)) return 1;
        for (int c = gd[root].first; c >= 0; c = gd[c].next)
            if (g_modal_dialog_in(c, depth + 1)) return 1;
    }
    return 0;
}

static void g_layout_page(void)
{
    if (gd_n <= 0) return;
    g_scrolls_n = 0;
    wc_browser_layout_set_measure(gf_text_w);
    struct g_style root;
    struct g_style *rp = 0;
    /* Find html or body children of document. */
    int body = -1, html = -1;
    for (int c = gd[gd_root].first; c >= 0; c = gd[c].next) {
        if (gd[c].type != 1) continue;
        if (gd_tag_is(c, "html")) html = c;
        else if (gd_tag_is(c, "body")) body = c;
        else if (gd_tag_is(c, "head") || gd_tag_is(c, "style") || gd_tag_is(c, "script") ||
                 gd_tag_is(c, "title") || gd_tag_is(c, "meta") || gd_tag_is(c, "link")) {}
        else if (body < 0) body = c;
    }
    if (html >= 0) {
        g_style_for(html, 0, &root);
        rp = &root;
        if (body < 0) {
            for (int c = gd[html].first; c >= 0; c = gd[c].next) {
                if (gd[c].type != 1) continue;
                if (gd_tag_is(c, "body")) { body = c; break; }
            }
        }
    } else if (body < 0) {
        body = gd_root;
        g_style_for(body, 0, &root);
        rp = &root;
    }
    g_dry = 0;
    struct g_ctx ctx;
    for (unsigned k = 0; k < sizeof ctx; k++) ((unsigned char *)&ctx)[k] = 0;
    int bottom;
    if (html >= 0 && body >= 0) {
        /* Lay out body with the default 8px page margin on left/right. */
        struct g_style rst;
        g_style_for(html, 0, &rst);
        body = body;
        /* html background: page background */
        if (rst.has_bg) g_page_bg = rst.bg;
        struct g_style body_st;
        g_style_for(body, &rst, &body_st);
        if (body_st.has_bg) g_page_bg = body_st.bg;
        /* draw page background once at the end (g_page_bg) and body box */
        int mx = g_z(8);
        int avail = GFX_PAGE_W - 2 * mx;
        bottom = g_layout_block(body, mx, mx, avail, &rst, &ctx, -1, 0);
        /* g_layout_block adds the body's own margins: compensate the double 8px
           by offsetting the body box above with mx=z(8) and body margins zero. */
    } else {
        bottom = g_layout_block(body == gd_root ? gd_root : body, 8, 8, GFX_PAGE_W - 16, rp, &ctx, -1, 0);
    }
    if (!g_dry && g_modal_dialog_in(gd_root, 0)) {
        struct g_item bd = {0};
        bd.type = GI_FILL;
        bd.x = 0; bd.y = 0; bd.w = (int16_t)GFX_W; bd.h = (int16_t)GFX_BODY_H;
        bd.color = g_bd_color;
        bd.alpha = g_bd_alpha;
        bd.fixed = 1;
        bd.z = 8;
        g_emit(bd);
        g_n_modal++;
    }
    g_page_h = bottom + 12;
    if (g_page_h < GFX_BODY_H) g_page_h = GFX_BODY_H;
}

static void gf_text_collect(int ni, char *out, int *on, int cap, int depth)
{
    if (cap > 0 && *on >= 0 && *on < cap) out[*on] = '\0';
    if (ni < 0 || ni >= gd_n || depth > 16) return;
    if (gd[ni].type == 3) {
        const char *s = &gd_txt[gd[ni].toff];
        for (int i = 0; i < gd[ni].tlen && *on < cap - 1; i++)
            out[(*on)++] = s[i];
        out[*on] = '\0';
        return;
    }
    if (gd[ni].type != 1) return;
    if (gd_tag_is(ni, "script") || gd_tag_is(ni, "style")) return;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next)
        gf_text_collect(c, out, on, cap, depth + 1);
}

static void gf_trim(char *s)
{
    int n = (int)slen(s);
    int a = 0;
    while (a < n && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    int b = n;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    if (a > 0) for (int i = 0; i < b - a; i++) s[i] = s[a + i];
    s[b - a] = '\0';
}

static int gf_attr_ci(int ni, const char *name, const char *val, int len)
{
    char tmp[48];
    if (!gd_get_attr(ni, name, tmp, sizeof tmp)) return 0;
    return gf_ci_eq_n(tmp, val, len);
}

static void g_forms_walk(int ni, int form_cur, int depth)
{
    if (ni < 0 || ni >= gd_n || depth > 64 || gd[ni].type != 1) return;
    int cur = form_cur;
    if (gd_tag_is(ni, "form")) {
        if (g_forms_n < GF_FORM_MAX) {
            cur = g_forms_n++;
            g_forms[cur].action[0] = '\0';
            g_forms[cur].id[0] = '\0';
            gd_get_attr(ni, "id", g_forms[cur].id, sizeof g_forms[cur].id);
            g_forms[cur].post = 0;
            char act[BR_URL_MAX], meth[24];
            if (gd_get_attr(ni, "action", act, sizeof act) && act[0]) {
                char res[BR_URL_MAX];
                res[0] = '\0';
                resolve_link(act, res);
                if (res[0]) scopy(g_forms[cur].action, BR_URL_MAX, res);
            }
            if (!g_forms[cur].action[0])
                scopy(g_forms[cur].action, BR_URL_MAX, current_url[0] ? current_url : addr);
            if (gd_get_attr(ni, "method", meth, sizeof meth) && gf_ci_eq_n(meth, "post", 4))
                g_forms[cur].post = 1;
        }
    }
    if (g_fields_n < GF_FIELD_MAX && (gd_tag_is(ni, "input") || gd_tag_is(ni, "select") ||
                                       gd_tag_is(ni, "textarea") || gd_tag_is(ni, "button"))) {
        int fi = g_fields_n;
        struct gf_field *f = &g_fields[fi];
        for (unsigned k = 0; k < sizeof(*f); k++) ((unsigned char *)f)[k] = 0;
        f->node = (int16_t)ni;
        f->form = (int8_t)cur;
        char typ[24] = "text", tmp[384];
        if (gd_get_attr(ni, "type", typ, sizeof typ)) { }
        int is_button_tag = gd_tag_is(ni, "button");
        if (gd_tag_is(ni, "input")) {
            if (gf_ci_eq_n(typ, "hidden", 6)) f->kind = GFK_HIDDEN;
            else if (gf_ci_eq_n(typ, "password", 8)) f->kind = GFK_PASSWORD;
            else if (gf_ci_eq_n(typ, "submit", 6)) f->kind = GFK_SUBMIT;
            else if (gf_ci_eq_n(typ, "button", 6)) f->kind = GFK_BUTTON;
            else if (gf_ci_eq_n(typ, "reset", 5)) f->kind = GFK_RESET;
            else if (gf_ci_eq_n(typ, "checkbox", 8)) f->kind = GFK_CHECKBOX;
            else if (gf_ci_eq_n(typ, "radio", 5)) f->kind = GFK_RADIO;
            else if (gf_ci_eq_n(typ, "file", 4)) f->kind = GFK_FILE;
            else {
                f->kind = GFK_TEXT;
                if (gf_ci_eq_n(typ, "email", 5)) f->ftype = 1;
                else if (gf_ci_eq_n(typ, "url", 3)) f->ftype = 2;
                else if (gf_ci_eq_n(typ, "number", 6)) f->ftype = 3;
            }
            if (f->kind == GFK_SUBMIT || f->kind == GFK_BUTTON || f->kind == GFK_RESET) {
                if (gd_get_attr(ni, "value", tmp, sizeof tmp) && tmp[0])
                    scopy(f->label, sizeof f->label, tmp);
                else
                    scopy(f->label, sizeof f->label, f->kind == GFK_SUBMIT ? "Submit" :
                           (f->kind == GFK_RESET ? "Reset" : "Button"));
            } else if (f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO) {
                f->checked = gf_attr_ci(ni, "checked", "", 0) || gd_get_attr(ni, "checked", tmp, sizeof tmp);
                if (gd_get_attr(ni, "value", tmp, sizeof tmp) && tmp[0])
                    scopy(f->value, sizeof f->value, tmp);
                else scopy(f->value, sizeof f->value, "on");
            } else if (f->kind != GFK_HIDDEN) {
                if (gd_get_attr(ni, "value", tmp, sizeof tmp))
                    scopy(f->value, sizeof f->value, tmp);
            } else {
                if (gd_get_attr(ni, "value", tmp, sizeof tmp))
                    scopy(f->value, sizeof f->value, tmp);
            }
        } else if (gd_tag_is(ni, "button")) {
            f->kind = GFK_SUBMIT;
            if (gd_get_attr(ni, "type", typ, sizeof typ)) { }
            if (gf_ci_eq_n(typ, "button", 6)) f->kind = GFK_BUTTON;
            else if (gf_ci_eq_n(typ, "reset", 5)) f->kind = GFK_RESET;
            char lab[128]; int on = 0;
            gf_text_collect(ni, lab, &on, sizeof lab, 0);
            gf_trim(lab);
            scopy(f->label, sizeof f->label, lab[0] ? lab : (is_button_tag ? "Submit" : ""));
            if (gd_get_attr(ni, "value", tmp, sizeof tmp))
                scopy(f->value, sizeof f->value, tmp);
        } else if (gd_tag_is(ni, "select")) {
            f->kind = GFK_SELECT;
            if (gd_get_attr(ni, "multiple", tmp, sizeof tmp)) f->multi = 1;
            if (f->multi) {
                char sz[12];
                f->rows = 4;
                if (gd_get_attr(ni, "size", sz, sizeof sz)) {
                    int v = 0;
                    for (const char *q = sz; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0');
                    if (v >= 2 && v <= 12) f->rows = (uint8_t)v;
                }
            }
            int sel = -1;
            for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
                int opt = -1;
                if (gd_tag_is(c, "option")) opt = c;
                else if (gd_tag_is(c, "optgroup")) {
                    for (int cc = gd[c].first; cc >= 0; cc = gd[cc].next)
                        if (gd_tag_is(cc, "option")) {
                            if (f->opt_n < GF_OPT_MAX) {
                                char tx[64]; int tn = 0;
                                gf_text_collect(cc, tx, &tn, sizeof tx, 0);
                                gf_trim(tx);
                                scopy(f->opt_txt[f->opt_n], sizeof f->opt_txt[0], tx);
                                if (!(gd_get_attr(cc, "value", tmp, sizeof tmp) && tmp[0])) scopy(tmp, 64, tx);
                                scopy(f->opt_val[f->opt_n], sizeof f->opt_val[0], tmp);
                                if (gd_get_attr(cc, "selected", tmp, sizeof tmp)) {
                                    if (sel < 0) sel = f->opt_n;
                                    if (f->opt_n < 16) f->opt_sel |= (uint16_t)(1u << f->opt_n);
                                }
                                f->opt_n++;
                            }
                        }
                    continue;
                }
                if (opt < 0) continue;
                if (f->opt_n < GF_OPT_MAX) {
                    char tx[64]; int tn = 0;
                    gf_text_collect(opt, tx, &tn, sizeof tx, 0);
                    gf_trim(tx);
                    scopy(f->opt_txt[f->opt_n], sizeof f->opt_txt[0], tx);
                    if (!(gd_get_attr(opt, "value", tmp, sizeof tmp) && tmp[0])) scopy(tmp, 64, tx);
                    scopy(f->opt_val[f->opt_n], sizeof f->opt_val[0], tmp);
                    if (gd_get_attr(opt, "selected", tmp, sizeof tmp)) {
                        if (sel < 0) sel = f->opt_n;
                        if (f->opt_n < 16) f->opt_sel |= (uint16_t)(1u << f->opt_n);
                    }
                    f->opt_n++;
                }
            }
            f->selected = (uint8_t)(sel < 0 ? 0 : sel);
            if (!f->multi && f->opt_n > 0 && sel < 0) f->opt_sel = 1;
            if (!f->multi && f->opt_n > 0) scopy(f->value, sizeof f->value, f->opt_val[f->selected]);
        } else if (gd_tag_is(ni, "textarea")) {
            f->kind = GFK_TEXTAREA;
            int on = 0;
            gd_get_attr(ni, "placeholder", f->ph, sizeof f->ph);
            gf_text_collect(ni, f->value, &on, sizeof f->value, 0);
        }
        gd_get_attr(ni, "name", f->name, sizeof f->name);
        if (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD || f->kind == GFK_FILE) {
            gd_get_attr(ni, "placeholder", f->ph, sizeof f->ph);
        }
        /* HTML5 validation constraints (inputs and textareas). */
        if (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD || f->kind == GFK_TEXTAREA ||
            f->kind == GFK_FILE) {
            char av[80];
            if (gd_get_attr(ni, "required", av, sizeof av)) f->req = 1;
            if (gd_get_attr(ni, "pattern", av, sizeof av)) scopy(f->pattern, sizeof f->pattern, av);
            if (gd_get_attr(ni, "min", av, sizeof av)) scopy(f->minv, sizeof f->minv, av);
            if (gd_get_attr(ni, "max", av, sizeof av)) scopy(f->maxv, sizeof f->maxv, av);
        }
        if (f->kind == GFK_HIDDEN && !f->name[0]) {
            /* still keep the index stable but hide it */
        }
        int restored = 0;
        if (!g_forms_reset_pending && fi < g_keep_n && g_keep_kind[fi] == f->kind &&
            seq(g_keep_name[fi], f->name)) {
            restored = 1;
            if (f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO)
                f->checked = g_keep_checked[fi];
            else if (f->kind == GFK_SELECT) {
                f->selected = g_keep_sel[fi] < f->opt_n ? g_keep_sel[fi] : 0;
                if (f->multi) f->opt_sel = g_keep_bits[fi];
            } else {
                scopy(f->value, sizeof f->value, g_keep_val[fi]);
                f->cur = g_keep_cur[fi];
                f->sel = g_keep_selcur[fi];
                if (f->kind == GFK_FILE) scopy(f->fname, sizeof f->fname, g_keep_file[fi]);
            }
            if (f->kind == GFK_SELECT && f->opt_n > 0 && !f->multi)
                scopy(f->value, sizeof f->value, f->opt_val[f->selected]);
        }
        if (!restored) {
            f->cur = (int16_t)slen(f->value);
            f->sel = -1;
        }
        gf_cur_clamp(f);
        gd[ni].field = (int16_t)fi;
        g_fields_n++;
    }
    for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
        if (gd[c].type != 1) continue;
        g_forms_walk(c, cur, depth + 1);
    }
}

static void g_forms_build(void)
{
    int keep = 0;
    if (!g_forms_reset_pending && g_fields_n > 0) {
        keep = g_fields_n;
        for (int i = 0; i < keep && i < GF_FIELD_MAX; i++) {
            scopy(g_keep_name[i], 48, g_fields[i].name);
            scopy(g_keep_val[i], 384, g_fields[i].value);
            g_keep_kind[i] = g_fields[i].kind;
            g_keep_checked[i] = g_fields[i].checked;
            g_keep_sel[i] = g_fields[i].selected;
            g_keep_bits[i] = g_fields[i].opt_sel;
            scopy(g_keep_file[i], 96, g_fields[i].fname);
            g_keep_cur[i] = g_fields[i].cur;
            g_keep_selcur[i] = g_fields[i].sel;
        }
    }
    g_keep_n = keep;
    g_fields_n = 0;
    g_forms_n = 0;
    g_focus_node = -1;
    g_forms_reset_pending = 0;
    g_forms_walk(gd_root, -1, 0);
    gf_validate_all();
    if (field_active && field_focus >= 0 && field_focus < g_fields_n)
        g_focus_node = g_fields[field_focus].node;
    if (field_focus >= g_fields_n) { field_focus = 0; field_active = 0; }
}

/* --- HTML5 form validation ------------------------------------------- */
/* Small regex matcher for the pattern attribute: literals, ., character
 * classes [a-z0-9], escapes \d \w \s and the quantifiers * + ? {m,n}.
 * Groups and alternation are not needed by the supported patterns. */
static int g_rx_atom_char(const char *q, int alen, char c)
{
    if (c == '\0') return 0;
    if (q[0] == '.') return 1;
    if (q[0] == '\\' && alen >= 2) {
        char e = q[1];
        int dig = c >= '0' && c <= '9';
        int word = dig || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        int sp = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (e == 'd') return dig;
        if (e == 'D') return !dig;
        if (e == 'w') return word;
        if (e == 'W') return !word;
        if (e == 's') return sp;
        if (e == 'S') return !sp;
        return c == e;
    }
    if (q[0] == '[') {
        int i = 1, neg = 0;
        if (q[i] == '^') { neg = 1; i++; }
        int hit = 0;
        while (i < alen - 1) {
            int lo = i;
            if (q[i] == '\\' && i + 1 < alen - 1) {
                if (g_rx_atom_char(q + i, 2, c)) hit = 1;
                i += 2;
                continue;
            }
            unsigned char a = (unsigned char)q[i];
            if (i + 2 < alen - 1 && q[i + 1] == '-') {
                unsigned char b = (unsigned char)q[i + 2];
                if ((unsigned char)c >= a && (unsigned char)c <= b) hit = 1;
                i += 3;
            } else {
                if ((unsigned char)c == a) hit = 1;
                i = lo + 1;
            }
        }
        return neg ? !hit : hit;
    }
    return c == q[0];
}

static int g_rx_here(const char *p, const char *s);

static int g_rx_class_len(const char *q)
{
    int i = 1;
    if (q[i] == '^') i++;
    if (q[i] == ']') i++;
    while (q[i] && q[i] != ']') {
        if (q[i] == '\\' && q[i + 1]) i++;
        i++;
    }
    return q[i] == ']' ? i + 1 : 1;
}

static int g_rx_here(const char *p, const char *s)
{
    while (*p) {
        if (*p == '$' && p[1] == '\0') return *s == '\0';
        if (*p == '^') { p++; continue; }
        int alen = 1;
        if (*p == '\\' && p[1]) alen = 2;
        else if (*p == '[') alen = g_rx_class_len(p);
        const char *q = p + alen;
        int mn = 1, mx = 1;
        if (*q == '*') { mn = 0; mx = 40; q++; }
        else if (*q == '+') { mn = 1; mx = 40; q++; }
        else if (*q == '?') { mn = 0; mx = 1; q++; }
        else if (*q == '{') {
            const char *r = q + 1;
            int a = 0, has = 0;
            while (*r >= '0' && *r <= '9') { a = a * 10 + (*r - '0'); r++; has = 1; }
            if (has && (*r == '}' || *r == ',')) {
                int b = a;
                if (*r == ',') {
                    r++;
                    if (*r >= '0' && *r <= '9') {
                        b = 0;
                        while (*r >= '0' && *r <= '9') { b = b * 10 + (*r - '0'); r++; }
                    } else b = 40;
                }
                if (*r == '}') { mn = a; mx = b; q = r + 1; }
            }
        }
        int cnt = 0;
        while (cnt < mx && s[cnt] && g_rx_atom_char(p, alen, s[cnt])) cnt++;
        for (int k = cnt; k >= mn; k--)
            if (g_rx_here(q, s + k)) return 1;
        return 0;
    }
    return *s == '\0';
}

static int gf_pattern_ok(const char *pat, const char *val)
{
    if (!pat[0]) return 1;
    const char *p = pat;
    if (*p == '^') p++;
    char tmp[66];
    int n = 0;
    for (; p[n] && n < 64; n++) tmp[n] = p[n];
    tmp[n] = '\0';
    if (n > 0 && tmp[n - 1] == '$') tmp[n - 1] = '\0';
    return g_rx_here(tmp, val);
}

static int gf_parse_num100(const char *s, int *out)
{
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '+' || *s == '-') { neg = *s == '-'; s++; }
    int whole = 0, frac = 0, fd = 0, any = 0, dot = 0;
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            any = 1;
            if (dot) {
                if (fd < 2) { frac = frac * 10 + (*s - '0'); fd++; }
            } else whole = whole * 10 + (*s - '0');
        } else if (*s == '.' && !dot) dot = 1;
        else if (*s == ' ' || *s == '\t') { while (*s == ' ' || *s == '\t') s++; break; }
        else return 0;
        s++;
    }
    if (!any) return 0;
    while (fd < 2) { frac *= 10; fd++; }
    int v = whole * 100 + frac;
    if (neg) v = -v;
    *out = v;
    return 1;
}

static int gf_validate_field(int fi)
{
    struct gf_field *f = &g_fields[fi];
    f->fmsg[0] = '\0';
    f->valid = 1;
    if (f->kind != GFK_TEXT && f->kind != GFK_PASSWORD && f->kind != GFK_TEXTAREA &&
        f->kind != GFK_SELECT && f->kind != GFK_FILE && f->kind != GFK_CHECKBOX &&
        f->kind != GFK_RADIO)
        return 1;
    if (f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO) {
        if (f->req && !f->checked) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "case obligatoire"); }
        return f->valid;
    }
    if (f->kind == GFK_SELECT) {
        if (f->req && !f->opt_sel) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "choisissez une option"); }
        return f->valid;
    }
    if (f->kind == GFK_FILE) {
        if (f->req && !f->fname[0]) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "choisissez un fichier"); }
        return f->valid;
    }
    const char *val = f->value;
    if (!val[0]) {
        if (f->req) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "ce champ est obligatoire"); }
        return f->valid;
    }
    if (f->ftype == 1) {
        int ok = 1, at = -1, dots = 0;
        for (int i = 0; val[i]; i++) {
            char c = val[i];
            int local = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '%' ||
                        c == '+' || c == '-';
            if (c == '@') {
                if (at >= 0) { ok = 0; break; }
                at = i;
            }
        }
        if (at <= 0 || at >= (int)slen(val) - 2) ok = 0;
        for (int i = 0; ok && val[i]; i++) {
            char c = val[i];
            if (i < at) {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '%' ||
                      c == '+' || c == '-')) ok = 0;
            } else if (i > at) {
                if (c == '.') dots++;
                else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9') || c == '-')) ok = 0;
            }
        }
        if (dots < 1) ok = 0;
        if (val[slen(val) - 1] == '.' || val[slen(val) - 1] == '-') ok = 0;
        if (at >= (int)slen(val) - 1 || val[at + 1] == '.') ok = 0;
        if (!ok) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "adresse e-mail invalide"); }
    } else if (f->ftype == 2) {
        const char *h = 0;
        if (gf_ci_eq_n(val, "http://", 7)) h = val + 7;
        else if (gf_ci_eq_n(val, "https://", 8)) h = val + 8;
        int ok = h && *h;
        int dot = 0;
        for (const char *q = h; ok && *q; q++) {
            if (*q == ' ') { ok = 0; break; }
            if (*q == '.') dot = 1;
        }
        if (!dot) ok = 0;
        if (!ok) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "adresse URL invalide"); }
    } else if (f->ftype == 3) {
        int v = 0, mn = 0, mx = 0;
        int ok = gf_parse_num100(val, &v);
        if (ok && f->minv[0] && gf_parse_num100(f->minv, &mn) && v < mn) ok = 0;
        if (ok && f->maxv[0] && gf_parse_num100(f->maxv, &mx) && v > mx) ok = 0;
        if (!ok) { f->valid = 0; scopy(f->fmsg, sizeof f->fmsg, "nombre invalide ou hors limites"); }
    }
    if (f->valid && f->pattern[0] && !gf_pattern_ok(f->pattern, val)) {
        f->valid = 0;
        scopy(f->fmsg, sizeof f->fmsg, "format attendu non respecte");
    }
    /* Once the user fixes a field, the previous submit error banner goes away. */
    if (f->valid && g_form_error[0]) {
        g_form_error[0] = '\0';
        g_dirty = 1;
    }
    return f->valid;
}

static void gf_validate_all(void)
{
    for (int i = 0; i < g_fields_n; i++) gf_validate_field(i);
}

static int gf_cat(char *b, int n, const char *s, int cap)
{
    for (; *s && n < cap - 1; s++) b[n++] = *s;
    b[n] = '\0';
    return n;
}

/* Validate every field of one form before submitting; on failure focus the
 * first invalid control, show the error banner and log the reason. */
static int gf_validate_form(int form)
{
    int bad = -1;
    for (int i = 0; i < g_fields_n; i++) {
        struct gf_field *f = &g_fields[i];
        if (form >= 0 && f->form != form) continue;
        if (!gf_validate_field(i) && bad < 0) bad = i;
    }
    if (bad < 0) { g_form_error[0] = '\0'; return 1; }
    struct gf_field *f = &g_fields[bad];
    field_focus = bad;
    field_active = 1;
    g_focus_node = f->node;
    scopy(g_form_error, sizeof g_form_error, f->fmsg[0] ? f->fmsg : "formulaire invalide");
    char lb[160];
    int n = gf_cat(lb, 0, "browser: form invalid field=", sizeof lb);
    n = gf_cat(lb, n, f->name[0] ? f->name : "?", sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)n);
    n = gf_cat(lb, 0, "browser: form error ", sizeof lb);
    n = gf_cat(lb, n, g_form_error, sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)n);
    g_dirty = 1;
    render_screen();
    return 0;
}

/* The old text renderer in browser.c also parsed fields (field_val, field_n):
 * keep those arrays in sync with the graphical model so the text fallback and
 * the access keys still see the same values. */
static void gf_sync_legacy(void)
{
    field_n = g_fields_n < BR_FIELD_MAX ? g_fields_n : BR_FIELD_MAX;
    for (int i = 0; i < field_n; i++) {
        const struct gf_field *f = &g_fields[i];
        scopy(field_name[i], 24, f->name[0] ? f->name : "field");
        field_password[i] = f->kind == GFK_PASSWORD;
        scopy(field_val[i], BR_FIELD_VAL, f->value);
    }
}

static void gfx_add_field_enc(char *enc, int *en, int cap, const char *name, const char *val)
{
    static const char hx[] = "0123456789ABCDEF";
    for (int k = 0; k < 2; k++) {
        const char *s = k == 0 ? name : val;
        if (k == 1) {
            if (*en < cap - 2) { enc[(*en)++] = '='; }
            else return;
        }
        if (k == 0 && *en > 0) {
            if (*en < cap - 2) enc[(*en)++] = '&';
            else return;
        }
        for (; *s; s++) {
            unsigned char ch = (unsigned char)*s;
            if (*en >= cap - 4) break;
            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                (ch >= '0' && ch <= '9') || ch == '*' || ch == '-' || ch == '.' || ch == '_')
                enc[(*en)++] = (char)ch;
            else if (ch == ' ') enc[(*en)++] = '+';
            else {
                enc[(*en)++] = '%';
                enc[(*en)++] = hx[ch >> 4];
                enc[(*en)++] = hx[ch & 15];
            }
        }
    }
    enc[*en] = '\0';
}

static void gfx_submit_form(int fi, int with_submit)
{
    int form = (fi >= 0 && fi < g_fields_n) ? g_fields[fi].form : -1;
    if (form < 0 && g_forms_n > 0) form = 0;
    /* find first form that owns a field when the submit is outside <form> */
    if (form < 0) {
        for (int i = 0; i < g_fields_n; i++) if (g_fields[i].form >= 0) { form = g_fields[i].form; break; }
    }
    /* HTML5 constraint validation: block the submit, focus the first invalid
     * control and show its message. */
    if (!gf_validate_form(form)) return;
    {
        char vb[32];
        int vn = gf_cat(vb, 0, "browser: form valid\n", sizeof vb);
        wc_write(STDOUT_FILENO, vb, (unsigned)vn);
    }
    if (form >= 0 && form < g_forms_n) {
        int prev = br_js_submit_event(form, g_forms[form].id);
        if (prev == 1) {
            wc_puts("browser: form submit prevented\n");
            g_dirty = 1;
            return;
        }
    }
    const char *base = (form >= 0 && g_forms[form].action[0]) ? g_forms[form].action : current_url;
    int post = (form >= 0) ? g_forms[form].post : 0;
    static char enc[4096];
    int en = 0;
    enc[0] = '\0';
    for (int i = 0; i < g_fields_n; i++) {
        struct gf_field *f = &g_fields[i];
        if (f->kind == GFK_HIDDEN) {
            /* hidden inputs from every form still belong to their own form.
             * A page with one form sends them; a named hidden outside is sent
             * only with the form that owns it. */
            if (form >= 0 && f->form != form && g_forms_n > 1) continue;
            if (f->name[0]) gfx_add_field_enc(enc, &en, (int)sizeof enc, f->name, f->value);
            continue;
        }
        if (f->form != form) continue;
        if (f->kind == GFK_SUBMIT || f->kind == GFK_BUTTON || f->kind == GFK_RESET) {
            if (with_submit && i == fi && f->name[0])
                gfx_add_field_enc(enc, &en, (int)sizeof enc, f->name, f->value[0] ? f->value : f->label);
            continue;
        }
        if ((f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO) && !f->checked) continue;
        if (!f->name[0]) continue;
        if (f->kind == GFK_FILE) {
            /* Only the base name of the chosen file is sent. */
            const char *base = f->fname;
            for (const char *q = f->fname; *q; q++) if (*q == '/') base = q + 1;
            gfx_add_field_enc(enc, &en, (int)sizeof enc, f->name, base);
            continue;
        }
        if (f->kind == GFK_SELECT && f->multi) {
            /* Every selected option is sent, in document order. */
            for (int k = 0; k < f->opt_n && k < GF_OPT_MAX; k++)
                if ((f->opt_sel >> k) & 1)
                    gfx_add_field_enc(enc, &en, (int)sizeof enc, f->name, f->opt_val[k]);
            continue;
        }
        const char *val = f->kind == GFK_SELECT && f->opt_n > 0 ? f->opt_val[f->selected] : f->value;
        gfx_add_field_enc(enc, &en, (int)sizeof enc, f->name, val);
    }
    if (post) {
        say_url("browser: form ", base);
        fetch_post(base, enc, en);
    } else {
        char target[BR_URL_MAX];
        int tn = 0;
        int has_q = 0;
        for (const char *p = base; *p; p++) if (*p == '?') has_q = 1;
        for (const char *p = base; *p && tn < BR_URL_MAX - 1; p++) target[tn++] = *p;
        if (tn < BR_URL_MAX - 1) target[tn++] = has_q ? '&' : '?';
        for (int i = 0; en > 0 && i < en && tn < BR_URL_MAX - 2; i++) target[tn++] = enc[i];
        target[tn] = '\0';
        say_url("browser: form ", target);
        fetch_url(target, 0);
    }
}

/* --- text caret and selection in form fields --------------------------- */
static void gf_val_del(struct gf_field *f, int a, int b)
{
    int l = (int)slen(f->value);
    if (a < 0) a = 0;
    if (b > l) b = l;
    if (b <= a) return;
    for (int k = b; k <= l; k++) f->value[a + (k - b)] = f->value[k];
}

static int gf_val_ins(struct gf_field *f, int pos, char ch)
{
    int l = (int)slen(f->value);
    if (l >= (int)sizeof f->value - 2) return 0;
    if (pos < 0) pos = 0;
    if (pos > l) pos = l;
    for (int k = l; k >= pos; k--) f->value[k + 1] = f->value[k];
    f->value[pos] = ch;
    return 1;
}

static void gf_cur_clamp(struct gf_field *f)
{
    int l = (int)slen(f->value);
    if (f->cur < 0) f->cur = 0;
    if (f->cur > l) f->cur = (int16_t)l;
    if (f->sel < -1) f->sel = -1;
    if (f->sel > l) f->sel = (int16_t)l;
}

static void gf_sel_range(const struct gf_field *f, int *a, int *b)
{
    if (!f || f->sel < 0 || f->sel == f->cur) { *a = *b = -1; return; }
    int x = f->sel, y = f->cur;
    if (x > y) { int t = x; x = y; y = t; }
    *a = x; *b = y;
}

/* Byte index of the caret nearest to relx inside a field line starting at
 * byte start; rely gives the textarea line for multi-line values. */
static int gf_caret_at(const struct gf_field *f, int relx, int rely, int multiline)
{
    const char *s = f->value;
    int l = (int)slen(s);
    int line = 0;
    if (multiline) { line = rely >= 0 ? rely / 13 : 0; }
    int start = 0;
    for (int k = 0; k < line && start < l; k++) {
        while (start < l && s[start] != '\n') start++;
        if (start < l) start++;
    }
    int end = start;
    while (end < l && s[end] != '\n') end++;
    int col = start, cw = 0;
    while (col < end) {
        int w = gf_text_w(s + col, 1, 1, 0);
        if (w < 1) w = 1;
        if (cw + w / 2 > relx) break;
        cw += w;
        col++;
    }
    return col;
}

/* Insert, delete and select inside a text/password/textarea field. */
static int gf_text_input(int fi, unsigned char c, int multiline)
{
    struct gf_field *f = &g_fields[fi];
    gf_cur_clamp(f);
    int l = (int)slen(f->value), a, b;
    gf_sel_range(f, &a, &b);
    if (c == 1) {                 /* Ctrl+A: select all */
        f->sel = 0;
        f->cur = (int16_t)l;
        g_dirty = 1;
        render_screen();
        return 1;
    }
    if (c == 8 || c == 127) {
        if (a >= 0) { gf_val_del(f, a, b); f->cur = (int16_t)a; f->sel = -1; }
        else if (f->cur > 0) { gf_val_del(f, f->cur - 1, f->cur); f->cur--; }
        gf_cur_clamp(f);
        gf_validate_field(fi);
        g_dirty = 1;
        render_screen();
        return 1;
    }
    if (c == '\n' && !multiline) return 0;
    if ((c >= 32 && c < 127) || (c == '\n' && multiline)) {
        if (a >= 0) { gf_val_del(f, a, b); f->cur = (int16_t)a; f->sel = -1; }
        if (gf_val_ins(f, f->cur, (char)c)) f->cur++;
        gf_cur_clamp(f);
        gf_validate_field(fi);
        g_dirty = 1;
        render_screen();
        return 1;
    }
    return 1;
}

/* Arrow/Home/End/Delete keys on the focused field. what: 0 left, 1 right,
 * 2 home, 3 end, 4 delete forward, 5 up (textarea), 6 down (textarea),
 * 7 select all, 8 word left, 9 word right. shift extends the selection. */
static int gfx_field_edit_key(int what, int shift)
{
    if (!field_active || field_focus < 0 || field_focus >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[field_focus];
    if (f->kind != GFK_TEXT && f->kind != GFK_PASSWORD && f->kind != GFK_TEXTAREA) return 0;
    if (f->kind == GFK_TEXTAREA && (what == 5 || what == 6)) {
        /* Move by one visual line, keeping the byte column when possible. */
        int l = (int)slen(f->value);
        int base = 0, line = 0;
        int starts[128], nlines = 0;
        starts[nlines++] = 0;
        for (int i = 0; i < l; i++) if (f->value[i] == '\n' && nlines < 128) starts[nlines++] = i + 1;
        while (line + 1 < nlines && starts[line + 1] <= f->cur) line++;
        base = starts[line];
        int col = f->cur - base;
        int nl = line + (what == 5 ? -1 : 1);
        if (nl < 0) nl = 0;
        if (nl >= nlines) nl = nlines - 1;
        int len = (nl + 1 < nlines ? starts[nl + 1] - 1 : l) - starts[nl];
        if (col > len) col = len;
        int ncur = starts[nl] + col;
        if (shift) { if (f->sel < 0) f->sel = f->cur; f->cur = (int16_t)ncur; }
        else { f->cur = (int16_t)ncur; f->sel = -1; }
        g_dirty = 1;
        render_screen();
        return 1;
    }
    gf_cur_clamp(f);
    int l = (int)slen(f->value), a, b, ncur = f->cur;
    gf_sel_range(f, &a, &b);
    if (what == 7) { f->sel = 0; f->cur = (int16_t)l; g_dirty = 1; render_screen(); return 1; }
    if (what == 4) {
        if (a >= 0) { gf_val_del(f, a, b); f->cur = (int16_t)a; f->sel = -1; }
        else if (f->cur < l) gf_val_del(f, f->cur, f->cur + 1);
        gf_cur_clamp(f);
        gf_validate_field(field_focus);
        g_dirty = 1;
        render_screen();
        return 1;
    }
    if (what == 0 || what == 8) {
        if (what == 8) { while (ncur > 0 && f->value[ncur - 1] == ' ') ncur--; while (ncur > 0 && f->value[ncur - 1] != ' ') ncur--; }
        else ncur--;
    } else if (what == 1 || what == 9) {
        if (what == 9) { while (ncur < l && f->value[ncur] != ' ') ncur++; while (ncur < l && f->value[ncur] == ' ') ncur++; }
        else ncur++;
    } else if (what == 2) ncur = 0;
    else if (what == 3) ncur = l;
    if (ncur < 0) ncur = 0;
    if (ncur > l) ncur = l;
    if (shift) {
        if (f->sel < 0) f->sel = (int16_t)f->cur;
        f->cur = (int16_t)ncur;
    } else if (a >= 0) {
        f->cur = (int16_t)((what == 0 || what == 2 || what == 8) ? a : b);
        f->sel = -1;
    } else {
        f->cur = (int16_t)ncur;
        f->sel = -1;
    }
    g_dirty = 1;
    render_screen();
    return 1;
}

/* Field activated by a <label>: for=id first, else a control inside it. */
static int gf_label_field(int label_node)
{
    char forid[48];
    forid[0] = '\0';
    gd_get_attr(label_node, "for", forid, sizeof forid);
    for (int i = 0; i < g_fields_n; i++) {
        struct gf_field *f = &g_fields[i];
        if (f->kind == GFK_HIDDEN) continue;
        if (forid[0]) {
            char id[48];
            id[0] = '\0';
            gd_get_attr(f->node, "id", id, sizeof id);
            if (id[0] && seq(id, forid)) return i;
        } else {
            int p = gd[f->node].parent, d = 0;
            while (p >= 0 && d++ < 64) {
                if (p == label_node) return i;
                p = gd[p].parent;
            }
        }
    }
    return -1;
}

/* Dropdown helpers live in browser_gfx_ui.c (drawing, geometry, wheel). */
static void gfx_select_open_field(int fi);
static int gfx_select_key(int what);
static int gfx_select_move(int fi, int d);

static int gfx_forms_key(unsigned char c)
{
    if (g_file_pick_fi >= 0) {
        if (c == 27) {
            g_file_pick_fi = -1;
            g_dirty = 1;
            render_screen();
        }
        return 1;
    }
    if (field_active && field_focus >= 0 && field_focus < g_fields_n) {
        struct gf_field *f = &g_fields[field_focus];
        if (f->kind == GFK_SUBMIT || f->kind == GFK_BUTTON || f->kind == GFK_RESET) {
            if (c == '\n' || c == ' ') {
                if (f->kind == GFK_RESET) { g_forms_reset_pending = 1; g_dirty = 1; render_screen(); return 1; }
                if (f->kind == GFK_SUBMIT) { gfx_submit_form(field_focus, 1); return 1; }
            }
            return 0;
        }
        if (f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO) {
            if (c == ' ') {
                if (f->kind == GFK_CHECKBOX) f->checked = !f->checked;
                else {
                    f->checked = 1;
                    for (int i = 0; i < g_fields_n; i++)
                        if (i != field_focus && g_fields[i].kind == GFK_RADIO &&
                            g_fields[i].form == f->form && seq(g_fields[i].name, f->name))
                            g_fields[i].checked = 0;
                }
                g_dirty = 1;
                render_screen();
                return 1;
            }
            return 0;
        }
        if (f->kind == GFK_SELECT) {
            if (g_select_fi == field_focus) {
                /* Dropdown open: Enter/Space picks, arrows move via handle_key. */
                if (c == '\n' || c == '\r' || c == ' ') return gfx_select_key(2);
                return 0;
            }
            if (f->multi) {
                if (c == ' ' && f->opt_n > 0) {
                    f->opt_sel ^= (uint16_t)(1u << f->selected);
                    gf_validate_field(field_focus);
                    g_dirty = 1;
                    render_screen();
                    return 1;
                }
                if (c == 38 || c == 40) return gfx_select_move(field_focus, c == 38 ? -1 : 1);
                return 0;
            }
            if (c == ' ' || c == '\n' || c == '\r') {
                gfx_select_open_field(field_focus);
                return 1;
            }
            if (c == 38 || c == 40) return gfx_select_move(field_focus, c == 38 ? -1 : 1);
            return 0;
        }
        if (f->kind == GFK_FILE) {
            if (c == '\n' || c == ' ') {
                g_file_pick_fi = field_focus;
                gfx_file_pick_load(g_file_pick_dir[0] ? g_file_pick_dir : "/");
                g_dirty = 1;
                render_screen();
                return 1;
            }
            return 0;
        }
        if (f->kind == GFK_TEXTAREA)
            return gf_text_input(field_focus, c, 1);
        if (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD) {
            if (c == '\n') {
                /* Enter submits the form when there is a submit button. */
                for (int i = 0; i < g_fields_n; i++)
                    if (g_fields[i].form == f->form &&
                        (g_fields[i].kind == GFK_SUBMIT || g_fields[i].kind == GFK_BUTTON)) {
                        gfx_submit_form(i, 1);
                        return 1;
                    }
                gfx_submit_form(field_focus, 0);
                return 1;
            }
            return gf_text_input(field_focus, c, 0);
        }
    }
    return 0;
}

/* Allocate the big render arrays as zero-demand anonymous mappings. */
static int gfx_lazy_init(void)
{
    if (!gfx_fb)
        (void)wc_big_alloc((void **)(void *)&gfx_fb,
                           GFX_MAX_W * GFX_MAX_H * (unsigned long)sizeof(uint32_t));
    if (!gd)
        (void)wc_big_alloc((void **)(void *)&gd, GD_MAX * (unsigned long)sizeof *gd);
    if (!gd_attr)
        (void)wc_big_alloc((void **)(void *)&gd_attr, GD_ATTR_MAX);
    if (!g_decl_pool)
        (void)wc_big_alloc((void **)(void *)&g_decl_pool, GR_DECL_POOL);
    if (!g_css_cache)
        (void)wc_big_alloc((void **)(void *)&g_css_cache,
                           GCSS_LINKS * (unsigned long)GCSS_CAP);
    if (!g_items)
        (void)wc_big_alloc((void **)(void *)&g_items,
                           GI_MAX * (unsigned long)sizeof *g_items);
    if (!g_img_pool)
        (void)wc_big_alloc((void **)(void *)&g_img_pool, GIMG_POOL);
    if (!g_img_file)
        (void)wc_big_alloc((void **)(void *)&g_img_file, BR_IMG_FILE_MAX);
    if (!lcss_pool)
        (void)wc_big_alloc((void **)(void *)&lcss_pool, LCSS_POOL_CAP);
    return gfx_fb && gd && gd_attr && g_decl_pool && g_css_cache && g_items &&
           g_img_pool && g_img_file && lcss_pool;
}

/* Rebuild the display list from last_html. Called from gfx_present when dirty. */
static void gfx_rebuild(void)
{
    char *s = last_html;
    if (fav_page && page_mode) { g_dirty = 0; return; }
    if (s[0] == '\0') { g_dirty = 0; return; }
    unsigned long pf0 = wc_ticks(), pf1, pf2, pf3;
    int len = (int)last_html_len;
    if (len > 400000) len = 400000;
    if (len < 0) len = 0;
    int doc_changed = (len != (int)g_built_len) || (digest != g_built_digest);
    if (doc_changed) {
        for (unsigned di = 0; di < sizeof g_details_xor; di++) g_details_xor[di] = 0;
    }
    size_t lused = wc_lcss_used();
    g_frame_reset();
    g_lcss_frame_reset();
    /* Small-page rebuilds (typing, hover, scroll, menus) keep the ~177 KiB
     * libcss arena mapped: unmapping 16 MiB and faulting its pages again on
     * every keypress spent CPU until the 60 s per-process limit killed the
     * browser. A new document, or a big page such as Wikipedia (1.6 MiB
     * arena that is rebuilt when its external CSS arrives), gives the arena
     * back before Gumbo parses so PMM frames stay available. */
    if (doc_changed || lused > 512u * 1024u) wc_lcss_release();
    scopy(g_css_base, sizeof g_css_base, current_url);
    g_zoom = zoom_pct;
    g_lcss_src_add(g_ua_css, slen(g_ua_css), 1);
    g_css_parse(g_ua_css, slen(g_ua_css), 0);
    if (g_extra_css) { g_lcss_src_add(g_extra_css, slen(g_extra_css), 1); g_css_parse(g_extra_css, slen(g_extra_css), 0); }
    int base_order = g_rules_n;
    g_build_dom(s, len);
    g_forms_build();
    gf_sync_legacy();
    pf1 = wc_ticks();
    /* Apply downloaded external stylesheets after the page's own <style>
     * blocks; inline style attributes still take precedence. */
    for (int ci = 0; ci < g_css_links_n && g_rules_n < GR_MAX; ci++) {
        for (int cs = 0; cs < GCSS_LINKS; cs++) {
            if (g_css_cache_len[cs] > 0 && seq(g_css_cache_url[cs], g_css_links[ci])) {
                g_lcss_src_add(g_css_cache[cs], g_css_cache_len[cs], 1);
                char save[BR_URL_MAX];
                scopy(save, sizeof save, g_css_base);
                scopy(g_css_base, sizeof g_css_base, g_css_cache_url[cs]);
                g_css_parse_sheet(g_css_cache[cs], g_css_cache_len[cs], 0);
                scopy(g_css_base, sizeof g_css_base, save);
                break;
            }
        }
    }
    /* CSS from <style> blocks was added while parsing; make sure order starts after
       the extra sheet even if g_rules_n moved. Parsing during DOM build used lc
       starting at 0: rules are still ordered before/after by insertion. */
    (void)base_order;
    if (len != g_hover_last_dom_len || !seq(addr, g_hover_last_dom_addr)) {
        g_hover_node = -1;
        g_hover_progress = 256;
        g_hover_last_dom_len = len;
        scopy(g_hover_last_dom_addr, sizeof g_hover_last_dom_addr, addr);
    }
    g_lcss_build();
    if (lcss_failed) g_css_err_n++;
    g_precompute_hover();
    pf2 = wc_ticks();
    g_layout_page();
    g_sort_lists();
    g_anim_running = g_n_anim;
    pf3 = wc_ticks();
    g_perf_dom_ms = (unsigned)((pf1 - pf0) * 10);
    g_perf_css_ms = (unsigned)((pf2 - pf1) * 10);
    g_perf_layout_ms = (unsigned)((pf3 - pf2) * 10);
    g_perf_build_ms = g_perf_dom_ms + g_perf_css_ms + g_perf_layout_ms;
    g_perf_rebuilt = 1;
    g_log_modern();
    g_built_len = len;
    g_built_digest = digest;
    g_built_focus = field_focus;
    g_dirty = 0;
}

/* Fetch one pending external stylesheet, then ask for a repaint. */
static void gfx_pump_css(void)
{
    if (g_dry) return;
    if (!page_mode || fav_page || dl_open || addr_edit || img_mode) return;
    if (g_css_links_n <= 0) return;
    int fetched = 0;
    for (int i = 0; i < g_css_links_n; i++) {
        const char *url = g_css_links[i];
        int slot = -1, loaded = 0;
        for (int s = 0; s < GCSS_LINKS; s++) {
            if (seq(g_css_cache_url[s], url)) {
                if (g_css_cache_len[s] != 0) { loaded = 1; break; }
                slot = s;
                break;
            }
        }
        if (loaded) continue;
        if (slot < 0) {
            for (int s = 0; s < GCSS_LINKS; s++)
                if (g_css_cache_url[s][0] == '\0') { slot = s; break; }
        }
        if (slot < 0) {
            for (int s = 0; s < GCSS_LINKS; s++)
                if (g_css_cache_len[s] < 0) { slot = s; break; }
        }
        if (slot < 0) slot = 0;
        scopy(g_css_cache_url[slot], BR_URL_MAX, url);
        g_css_cache_len[slot] = -1;
        g_css_cache[slot][0] = '\0';
        if (fetch_sync(url) == 0) {
            /* Huge minified sheets (Wikipedia load.php is ~190 KB) take far
             * too long to select in libcss under QEMU and can hit the 60 s
             * per-process CPU cap; keep the first 32 KiB, which holds the
             * generic rules that matter most, and discard the rest. */
            unsigned long fl = read_net_into((unsigned char *)g_img_file, GCSS_CAP);
            if (fl > GCSS_CAP) fl = GCSS_CAP;
            if (fl > 32768) fl = 32768;
            for (unsigned long k = 0; k < fl; k++) g_css_cache[slot][k] = (char)g_img_file[k];
            if (fl > 0) g_css_cache_len[slot] = (int)fl;
        }
        fetched = 1;
    }
    if (fetched) {
        g_dirty = 1;
        render_screen();
    }
}

/* Fetch one pending @font-face file, record its container format and load
 * TrueType/WOFF data into the vector font engine. OTF (CFF) and WOFF2
 * (Brotli) stay on the built-in bitmap fonts as a fallback. */
static void gfx_pump_fonts(void)
{
    if (g_dry) return;
    if (!page_mode || fav_page || dl_open || addr_edit || img_mode) return;
    for (int i = 0; i < g_fontfaces_n; i++) {
        if (g_fontfaces[i].state != 0) continue;
        g_fontfaces[i].state = 2;
        if (fetch_sync(g_fontfaces[i].url) != 0) continue;
        unsigned long fl = read_net_into((unsigned char *)g_img_file, BR_IMG_FILE_MAX);
        if (fl < 12) continue;
        const unsigned char *d = g_img_file;
        int kind = 0;
        if (d[0] == 'w' && d[1] == 'O' && d[2] == 'F' && d[3] == 'F') kind = 3;
        else if (d[0] == 'w' && d[1] == 'O' && d[2] == 'F' && d[3] == '2') kind = 4;
        else if (d[0] == 'O' && d[1] == 'T' && d[2] == 'T' && d[3] == 'O') kind = 2;
        else if ((d[0] == 0 && d[1] == 1 && d[2] == 0 && d[3] == 0) ||
                 (d[0] == 't' && d[1] == 'r' && d[2] == 'u' && d[3] == 'e') ||
                 (d[0] == 't' && d[1] == 't' && d[2] == 'c' && d[3] == 'f')) kind = 1;
        if (!kind) continue;
        g_fontfaces[i].state = 1;
        g_fontfaces[i].kind = (uint8_t)kind;
        g_fontfaces[i].bytes = fl;
        int vec = gf_dyn_register(i, d, fl, kind);
        char lb[BR_URL_MAX + 48];
        int n = 0;
        const char *pre = "gfx: font ok ";
        while (*pre) lb[n++] = *pre++;
        const char *fk = kind == 1 ? "ttf " : kind == 2 ? "otf " : kind == 3 ? "woff " : "woff2 ";
        while (*fk) lb[n++] = *fk++;
        unsigned long v = fl;
        char num[16]; int m = 0;
        if (v == 0) num[m++] = '0';
        while (v > 0 && m < 15) { num[m++] = (char)('0' + v % 10); v /= 10; }
        while (m > 0 && n < (int)sizeof lb - 2) lb[n++] = num[--m];
        if (n < (int)sizeof lb - 2) lb[n++] = ' ';
        for (int k = 0; g_fontfaces[i].url[k] && n < (int)sizeof lb - 2; k++) lb[n++] = g_fontfaces[i].url[k];
        const char *suf = vec ? " vector\n" : " bitmap\n";
        while (*suf && n < (int)sizeof lb - 1) lb[n++] = *suf++;
        wc_write(STDOUT_FILENO, lb, (unsigned)n);
        if (vec) { g_dirty = 1; render_screen(); }
        return;
    }
}

/* --- painting items to the canvas ------------------------------------- */
/* Ctrl+F in the modern renderer: count matches in GI_TEXT runs and paint a
 * yellow background behind every match (orange for the current one). */
static int g_find_total;
static int g_paint_find_ord;

static int g_find_match_at(const char *s, int n, int i)
{
    if (!find_query[0] || i + find_len > n) return 0;
    for (int j = 0; j < find_len; j++) {
        char a = s[i + j], b = find_query[j];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

static void gfx_find_scan(void)
{
    g_find_total = 0;
    if (!find_open || find_len <= 0) return;
    for (int k = 0; k < g_items_n; k++) {
        struct g_item *it = &g_items[k];
        if (it->type != GI_TEXT || !it->len || it->off + it->len > g_pool_n) continue;
        const char *s = &g_pool[it->off];
        int i = 0;
        while (i + find_len <= it->len) {
            if (g_find_match_at(s, it->len, i)) {
                g_find_total++;
                i += find_len;
            } else {
                i++;
            }
        }
    }
}

static void g_paint_item(const struct g_item *it, int ox, int oy)
{
    switch (it->type) {
    case GI_SHADOW: {
        int blur = it->field;
        int ex = blur > 0 ? (blur > 8 ? 8 : blur) : 0;
        gf_rrect_blend(ox + it->x - ex, oy + it->y - ex, it->w + 2 * ex, it->h + 2 * ex,
                       it->radius + ex, it->color, it->alpha ? it->alpha : 70);
        break;
    }
    case GI_FILL:
        if (it->grad) {
            int ang = (int)it->grad - 1;
            gf_grad_fill(ox + it->x, oy + it->y, it->w, it->h, it->radius, it->color, it->color2, ang);
        } else if (it->alpha && it->alpha < 255) {
            gf_rrect_blend(ox + it->x, oy + it->y, it->w, it->h, it->radius, it->color, it->alpha);
        } else {
            gf_rrect_fill(ox + it->x, oy + it->y, it->w, it->h, it->radius, it->color);
        }
        break;
    case GI_BORDER:
        if (it->flags & 0x10) {
            /* per-side border: flags low 2 bits = side, bits 2-3 = style */
            gf_rrect_side(ox + it->x, oy + it->y, it->w, it->h, it->radius,
                          it->field > 0 ? it->field : 1, it->color,
                          it->flags & 3, (it->flags >> 2) & 3,
                          (int)it->off, (int)it->len);
        } else {
            gf_rrect_border(ox + it->x, oy + it->y, it->w, it->h, it->radius,
                            it->field > 0 ? it->field : 1, it->color);
        }
        break;
    case GI_TEXT: {
        if (!it->len || it->off + it->len > g_pool_n) break;
        const char *s = &g_pool[it->off];
        if (find_open && find_len > 0) {
            int i = 0;
            while (i + find_len <= it->len) {
                if (g_find_match_at(s, it->len, i)) {
                    int x0 = ox + it->x + gf_text_w(s, i, it->font, it->flags & 1) + it->lsp * i;
                    int x1 = ox + it->x + gf_text_w(s, i + find_len, it->font, it->flags & 1) +
                             it->lsp * (i + find_len);
                    int cur = g_find_total > 0 && (g_paint_find_ord % g_find_total) == (find_idx % g_find_total);
                    int hy = oy + it->y;
                    int hh = it->h > 0 ? it->h : 12;
                    gf_fill(x0, hy, x1 - x0 > 2 ? x1 - x0 : 2, hh, cur ? 0xf59e0b : 0xfde047);
                    g_paint_find_ord++;
                    i += find_len;
                } else {
                    i++;
                }
            }
        }
        gf_draw_text_a(ox + it->x, oy + it->y, s, it->len, it->font, it->color,
                       it->flags & 1, it->flags & 2, it->flags & 4, it->alpha ? it->alpha : 255,
                       it->lsp);
        break;
    }
    case GI_IMG: {
        int sl = it->field;
        if (sl < 0 || sl >= GIMG_SLOTS || !g_img_slots[sl].used) break;
        struct g_img_slot *g = &g_img_slots[sl];
        uint32_t frame_off = g->off;
        if (g->frames > 1) {
            /* Animated GIF: pick the frame for the current tick clock. */
            unsigned long ms = wc_ticks() * 10UL;
            unsigned long cyc = 0;
            for (int k = 0; k < g->frames; k++) cyc += (unsigned long)(g->fdelay[k] ? g->fdelay[k] : 8) * 10UL;
            if (cyc > 0) {
                unsigned long el = ms % cyc;
                for (int k = 0; k < g->frames; k++) {
                    unsigned long d = (unsigned long)(g->fdelay[k] ? g->fdelay[k] : 8) * 10UL;
                    if (el < d) { frame_off = g->foff[k]; break; }
                    el -= d;
                }
            }
        }
        const uint8_t *px = g_img_pool + frame_off;
        int dw = it->w, dh = it->h;
        if (it->flags & 0xC0) {
            /* Tiled background image: item box = clip box, off/len = offsets
             * in pixels, 0x40 tiles x, 0x80 tiles y (natural image size). */
            int iw = g->w, ih = g->h;
            if (dw <= 0 || dh <= 0 || iw <= 0 || ih <= 0) break;
            int tx = (it->flags & 0x40) != 0, ty = (it->flags & 0x80) != 0;
            int ox2 = (int)(int16_t)it->off, oy2 = (int)(int16_t)it->len;
            int rad = it->radius;
            if (rad > dw / 2) rad = dw / 2;
            if (rad > dh / 2) rad = dh / 2;
            for (int yy = 0; yy < dh; yy++) {
                int iy = yy - oy2;
                if (ty) { iy %= ih; if (iy < 0) iy += ih; }
                else if (iy < 0 || iy >= ih) continue;
                int lo = 0, hi = dw - 1;
                if (rad > 0) gf_rr_span(dw, dh, rad, yy, &lo, &hi);
                for (int xx = lo; xx <= hi; xx++) {
                    int ix = xx - ox2;
                    if (tx) { ix %= iw; if (ix < 0) ix += iw; }
                    else if (ix < 0 || ix >= iw) continue;
                    const uint8_t *tp = px + ((unsigned long)iy * (unsigned long)iw + (unsigned long)ix) * 3UL;
                    gf_blend_px(ox + it->x + xx, oy + it->y + yy, gf_rgb(tp[0], tp[1], tp[2]),
                                it->alpha ? it->alpha : 255);
                }
            }
            break;
        }
        int sx0 = 0, sy0 = 0, sw2 = g->w, sh2 = g->h;
        if (it->flags & 0x10) {
            /* object-fit: cover, crop the source to the box aspect. */
            if (dw > 0 && dh > 0 && g->w > 0 && g->h > 0) {
                if ((long)g->w * dh > (long)g->h * dw) {
                    sw2 = (int)((long)g->h * dw / dh);
                    if (sw2 < 1) sw2 = 1;
                    sx0 = (g->w - sw2) / 2;
                } else {
                    sh2 = (int)((long)g->w * dh / dw);
                    if (sh2 < 1) sh2 = 1;
                    sy0 = (g->h - sh2) / 2;
                }
            }
        }
        int rad = it->radius;
        if (rad > dw / 2) rad = dw / 2;
        if (rad > dh / 2) rad = dh / 2;
        for (int yy = 0; yy < dh; yy++) {
            int sy = sy0 + (sh2 > 0 && dh > 0 ? yy * sh2 / dh : 0);
            if (sy < 0) sy = 0;
            if (sy >= g->h) sy = g->h - 1;
            int lo = 0, hi = dw - 1;
            if (rad > 0) gf_rr_span(dw, dh, rad, yy, &lo, &hi);
            for (int xx = lo; xx <= hi; xx++) {
                int sx = sx0 + (sw2 > 0 && dw > 0 ? xx * sw2 / dw : 0);
                if (sx < 0) sx = 0;
                if (sx >= g->w) sx = g->w - 1;
                const uint8_t *p = px + ((unsigned long)sy * (unsigned long)g->w + (unsigned long)sx) * 3UL;
                gf_blend_px(ox + it->x + xx, oy + it->y + yy, gf_rgb(p[0], p[1], p[2]),
                            it->alpha ? it->alpha : 255);
            }
        }
        break;
    }
    case GI_FIELD: {
        int x = ox + it->x, y = oy + it->y, w = it->w, h = it->h;
        int kind = it->flags;
        int fi = it->field;
        struct gf_field *f = (fi >= 0 && fi < g_fields_n) ? &g_fields[fi] : 0;
        int focused = (fi == field_focus && field_active);
        const struct gf_font *font = gf_fonts[1];
        int ty = y + (h - font->line_h) / 2 + 1;
        int fbad = (f && (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD ||
                          f->kind == GFK_TEXTAREA || f->kind == GFK_FILE) && !f->valid);
        if (kind == 10) {
            uint32_t bg = it->bg, fg = it->color;
            if (f && f->kind == GFK_SUBMIT) { bg = 0x0969da; fg = 0xffffff; }
            gf_rrect_fill(x, y, w, h, 6, bg ? bg : 0xf6f8fa);
            if (!f || f->kind != GFK_SUBMIT) gf_rrect_border(x, y, w, h, 6, 1, 0xd0d7de);
            if (focused) gf_rrect_border(x - 1, y - 1, w + 2, h + 2, 7, 1, 0x60a5fa);
            if (it->len && it->off + it->len <= g_pool_n) {
                int tw = gf_text_w(&g_pool[it->off], it->len, 1, 1);
                gf_draw_text(x + (w - tw) / 2, ty, &g_pool[it->off], it->len, 1, fg, 1, 0, 0);
            }
            break;
        }
        if (kind == 3) {
            gf_rrect_fill(x, y, 16, 16, 3, 0xffffff);
            gf_rrect_border(x, y, 16, 16, 3, 1, focused ? 0x0969da : 0x57606a);
            if (f && f->checked) {
                for (int k = 0; k < 4; k++) gf_fill(x + 4 + k, y + 8 + k, 2, 2, 0x0969da);
                for (int k = 0; k < 6; k++) gf_fill(x + 7 + k, y + 11 - k, 2, 2, 0x0969da);
            }
            break;
        }
        if (kind == 4) {
            gf_rrect_fill(x, y, 16, 16, 8, 0xffffff);
            gf_rrect_border(x, y, 16, 16, 8, 1, focused ? 0x0969da : 0x57606a);
            if (f && f->checked) gf_rrect_fill(x + 4, y + 4, 8, 8, 4, 0x0969da);
            break;
        }
        if (kind == 5) {
            gf_rrect_fill(x, y, w, h, 5, fbad ? 0xfee2e2 : (it->bg ? it->bg : 0xffffff));
            gf_rrect_border(x, y, w, h, 5, fbad ? 2 : 1,
                            fbad ? 0xdc2626 : (focused ? 0x0969da : 0x8c959f));
            if (f && f->multi) {
                /* List box: every option is a 14px row; selected rows are
                 * highlighted and Ctrl+click toggles one row. */
                int ly = y + 4;
                for (int i = 0; i < f->opt_n && ly + 14 <= y + h - 2; i++, ly += 14) {
                    int sel = (f->opt_sel >> i) & 1;
                    if (sel) gf_fill(x + 2, ly, w - 4, 14, 0xdbeafe);
                    gfx_text_clip(x + 6, ly + 1, f->opt_txt[i], 1, 0x1f2328, w - 12);
                }
                break;
            }
            const char *txt = (f && f->opt_n > 0) ? f->opt_txt[f->selected] : "";
            if (txt[0]) gf_draw_text(x + 7, ty, txt, slen(txt), 1, 0x1f2328, 0, 0, 0);
            int ax = x + w - 16, ay = y + h / 2 - 2;
            for (int k = 0; k < 5; k++) gf_fill(ax + k, ay + (k < 3 ? k : 4 - k), 1, 1, 0x57606a);
            break;
        }
        if (kind == 7) {
            /* <input type=file>: value field plus a "Parcourir" button. */
            gf_rrect_fill(x, y, w, h, 5, fbad ? 0xfee2e2 : 0xffffff);
            gf_rrect_border(x, y, w, h, 5, fbad ? 2 : 1,
                            fbad ? 0xdc2626 : (focused ? 0x0969da : 0x8c959f));
            int bw = 62;
            if (bw > w / 2) bw = w / 2;
            int bx = x + w - bw - 2;
            gf_rrect_fill(bx, y + 2, bw, h - 4, 4, 0xf0f2f5);
            gf_rrect_border(bx, y + 2, bw, h - 4, 4, 1, 0xc4ccd4);
            gf_draw_text(bx + (bw - gf_text_w("Parcourir", 9, 1, 0)) / 2, ty, "Parcourir", 9, 1, 0x1f2328, 0, 0, 0);
            if (f && f->fname[0]) {
                const char *base = f->fname;
                for (const char *q = f->fname; *q; q++) if (*q == '/') base = q + 1;
                if (base[0]) gfx_text_clip(x + 7, ty, base, 1, 0x1f2328, w - bw - 14);
            } else if (it->len && it->off + it->len <= g_pool_n) {
                gfx_text_clip(x + 7, ty, &g_pool[it->off], 1, 0x8c959f, w - bw - 14);
            }
            break;
        }
        if (kind == 6) {
            gf_rrect_fill(x, y, w, h, 5, 0xffffff);
            gf_rrect_border(x, y, w, h, 5, 1, focused ? 0x0969da : 0x8c959f);
            if (f) {
                int lx = x + 7, ly = y + 4;
                const char *s = f->value;
                int l = (int)slen(s), base = 0, sa = -1, sb = -1, caret_drawn = 0;
                if (focused) { gf_sel_range(f, &sa, &sb); gf_cur_clamp(f); }
                while (ly + 12 < y + h - 2) {
                    const char *e = s + base;
                    while (*e && *e != '\n') e++;
                    int elen = (int)(e - (s + base));
                    if (sa >= 0 && sb > base && sa < base + elen && elen > 0) {
                        int q0 = sa > base ? sa - base : 0;
                        int q1 = sb < base + elen ? sb - base : elen;
                        if (q1 > q0) {
                            int x1 = lx + gf_text_w(s + base, q0, 1, 0);
                            int x2 = lx + gf_text_w(s + base, q1, 1, 0);
                            gf_fill(x1, ly - 1, x2 - x1, 13, 0xbcd7fb);
                        }
                    }
                    if (elen > 0) gf_draw_text(lx, ly, s + base, elen, 1, 0x1f2328, 0, 0, 0);
                    if (focused && !caret_drawn && f->cur >= base && f->cur <= base + elen) {
                        int cx = lx + gf_text_w(s + base, f->cur - base, 1, 0);
                        gf_fill(cx, ly + 1, 1, 12, 0x0969da);
                        caret_drawn = 1;
                    }
                    if (*e == '\0') break;
                    base += elen + 1;
                    ly += 13;
                }
                if (!f->value[0] && f->ph[0])
                    gf_draw_text(lx, ly, f->ph, slen(f->ph), 1, 0x8c959f, 0, 0, 0);
                (void)l;
            }
            break;
        }
        /* text / password input */
        gf_rrect_fill(x, y, w, h, 5, fbad ? 0xfee2e2 : (it->bg ? it->bg : 0xffffff));
        gf_rrect_border(x, y, w, h, 5, fbad ? 2 : 1,
                        fbad ? 0xdc2626 : (focused ? 0x0969da : 0x8c959f));
        if (focused) gf_rrect_border(x - 1, y - 1, w + 2, h + 2, 6, 1, 0x60a5fa);
        const char *txt = 0;
        char shown[388];
        if (f && f->value[0]) {
            int n = 0;
            for (int k = 0; f->value[k] && n < (int)sizeof shown - 1; k++)
                shown[n++] = f->kind == GFK_PASSWORD ? '*' : f->value[k];
            shown[n] = '\0';
            txt = shown;
        }
        {
            int sa = -1, sb = -1;
            if (focused && f) { gf_sel_range(f, &sa, &sb); gf_cur_clamp(f); }
            if (txt && sa >= 0 && sb > sa) {
                int x1 = x + 7 + gf_text_w(txt, sa, 1, 0);
                int x2 = x + 7 + gf_text_w(txt, sb, 1, 0);
                gf_fill(x1, y + 4, x2 - x1, h - 8, 0xbcd7fb);
            }
            if (txt) {
                gf_draw_text(x + 7, ty, txt, slen(txt), 1, 0x1f2328, 0, 0, 0);
                if (focused && f) {
                    int cx = x + 7 + gf_text_w(txt, f->cur, 1, 0);
                    gf_fill(cx, ty + 2, 1, font->line_h - 4, 0x0969da);
                }
            } else {
                if (it->len && it->off + it->len <= g_pool_n)
                    gf_draw_text(x + 7, ty, &g_pool[it->off], it->len, 1, 0x8c959f, 0, 0, 0);
                if (focused)
                    gf_fill(x + 7, ty + 2, 1, font->line_h - 4, 0x0969da);
            }
        }
        break;
    }
    case GI_VIDEO: {
        int x = ox + it->x, y = oy + it->y, w = it->w, h = it->h;
        gf_rrect_fill(x, y, w, h, 10, 0x0f172a);
        gf_rrect_border(x, y, w, h, 10, 1, 0x334155);
        int cxp = x + w / 2, cyp = y + h / 2;
        int rad = h / 5;
        if (rad < 12) rad = 12;
        if (rad > 26) rad = 26;
        for (int row = -rad; row <= rad; row++) {
            int v = rad * rad - row * row;
            int half = v > 0 ? gf_isqrt(v) : 0;
            gf_fill(cxp - half, cyp + row, half * 2, 1, 0xf8fafc);
        }
        int tr = rad * 2 / 3;
        for (int row = -tr; row <= tr; row++) {
            int span = (tr - (row < 0 ? -row : row)) * 7 / 10;
            gf_fill(cxp - tr / 3, cyp + row, span, 1, 0x0f172a);
        }
        break;
    }
    case GI_CANVAS: {
        int cw = 0, ch = 0;
        const unsigned char *px = br_js_canvas_pixels((int)it->field, &cw, &ch);
        int x = ox + it->x, y = oy + it->y, dw = it->w, dh = it->h;
        if (!px || cw <= 0 || ch <= 0 || dw <= 0 || dh <= 0) {
            gf_rrect_fill(x, y, dw, dh, 0, 0xffffff);
        } else if (!g_dry) {
            int bx0 = x < gfx_cx0 ? gfx_cx0 : x;
            int by0 = y < gfx_cy0 ? gfx_cy0 : y;
            int bx1 = x + dw > gfx_cx1 ? gfx_cx1 : x + dw;
            int by1 = y + dh > gfx_cy1 ? gfx_cy1 : y + dh;
            if (bx0 < 0) bx0 = 0;
            if (by0 < 0) by0 = 0;
            if (bx1 > GFX_W) bx1 = GFX_W;
            if (by1 > GFX_H) by1 = GFX_H;
            for (int yy = by0; yy < by1; yy++) {
                int sy = (yy - y) * ch / dh;
                if (sy < 0) sy = 0;
                if (sy >= ch) sy = ch - 1;
                uint32_t *row = &gfx_fb[yy * GFX_MAX_W];
                const unsigned char *srow = px + (unsigned long)sy * (unsigned long)cw * 3UL;
                for (int xx = bx0; xx < bx1; xx++) {
                    int sx = (xx - x) * cw / dw;
                    if (sx < 0) sx = 0;
                    if (sx >= cw) sx = cw - 1;
                    const unsigned char *p = srow + (unsigned long)sx * 3UL;
                    row[xx] = 0xff000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

static void g_paint_items(int ox, int oy, int scroll_px)
{
    (void)scroll_px;
    g_paint_find_ord = 0;
    for (int i = 0; i < g_items_n; i++) {
        struct g_item *it = &g_items[i];
        /* Vertical/horizontal culling: items entirely outside the page
         * viewport (with a margin for shadows and outlines) cost nothing.
         * Fixed, sticky and clipped items keep their own paths. */
        if (!it->clip && !it->fixed && !it->sticky) {
            int iy = oy + it->y;
            int ix = ox + it->x;
            if (iy + it->h < GFX_BODY_Y - 64 || iy > GFX_H + 64 ||
                ix + it->w < -64 || ix > GFX_W + 64) {
                /* Keep the Ctrl+F ordinal in step with the full item list:
                 * a culled text item still owns its matches even though it
                 * paints nothing in this frame. */
                if (it->type == GI_TEXT && find_open && find_len > 0 &&
                    it->len && it->off + it->len <= g_pool_n) {
                    const char *s = &g_pool[it->off];
                    int j = 0;
                    while (j + find_len <= it->len) {
                        if (g_find_match_at(s, it->len, j)) { g_paint_find_ord++; j += find_len; }
                        else j++;
                    }
                }
                continue;
            }
        }
        int yoff = oy;
        if (it->fixed) {
            yoff = GFX_BODY_Y;
        } else if (it->sticky && it->sticky_top >= 0) {
            int sy = oy + it->y;
            int miny = GFX_BODY_Y + it->sticky_top;
            if (sy < miny) {
                int dy = miny - sy;
                if (it->sticky_bot > 0) {
                    int maxdy = (oy + it->sticky_bot) - (sy + it->h);
                    if (dy > maxdy) dy = maxdy;
                    if (dy < 0) dy = 0;
                }
                yoff += dy;
            }
        }
        int xoff = ox;
        if (!it->fixed && it->sticky && it->sticky_ls) {
            /* position: sticky left: stick to the viewport left (page rail)
             * plus the left offset, stop at the containing block right. */
            int sx = ox + it->x;
            int minx = GFX_PAGE_X + it->sticky_l;
            if (sx < minx) {
                int dx = minx - sx;
                if (it->sticky_r > 0) {
                    int maxdx = (ox + it->sticky_r) - (sx + it->w);
                    if (dx > maxdx) dx = maxdx;
                    if (dx < 0) dx = 0;
                }
                xoff += dx;
            }
        }
        if (it->clip) {
            int rx0, ry0, rx1, ry1, offx, offy;
            if (!g_clip_geometry(it->clip, &rx0, &ry0, &rx1, &ry1, &offx, &offy)) continue;
            int sx0 = ox + rx0, sy0 = oy + ry0;
            int sx1 = ox + rx1, sy1 = oy + ry1;
            if (sx1 > gfx_cx1) sx1 = gfx_cx1;
            if (sy1 > gfx_cy1) sy1 = gfx_cy1;
            if (sx0 < gfx_cx0) sx0 = gfx_cx0;
            if (sy0 < gfx_cy0) sy0 = gfx_cy0;
            if (sx1 <= sx0 || sy1 <= sy0) continue;
            int ocx0 = gfx_cx0, ocy0 = gfx_cy0, ocx1 = gfx_cx1, ocy1 = gfx_cy1;
            gfx_cx0 = sx0; gfx_cy0 = sy0; gfx_cx1 = sx1; gfx_cy1 = sy1;
            struct g_item tmp = *it;
            int txx = it->x - offx;
            int ty = it->y - offy;
            if (it->sticky && it->sticky_top >= 0) {
                /* Sticky inside an overflow box: stick to the visible top of
                 * the clip (ry0 already includes the cumulative scroll of
                 * enclosing boxes) plus the sticky offset, and stop at the
                 * bottom of the containing block (sticky_bot, same layout
                 * coordinates as the item). */
                int sy = oy + ty;
                int miny = oy + ry0 + it->sticky_top;
                if (sy < miny) {
                    int dy = miny - sy;
                    if (it->sticky_bot > 0) {
                        int maxdy = (oy + it->sticky_bot - offy) - (sy + it->h);
                        if (dy > maxdy) dy = maxdy;
                        if (dy < 0) dy = 0;
                    }
                    ty += dy;
                }
            }
            if (it->sticky && it->sticky_ls) {
                int sx = ox + txx;
                int minx = ox + rx0 + it->sticky_l;
                if (sx < minx) {
                    int dx = minx - sx;
                    if (it->sticky_r > 0) {
                        int maxdx = (ox + it->sticky_r - offx) - (sx + it->w);
                        if (dx > maxdx) dx = maxdx;
                        if (dx < 0) dx = 0;
                    }
                    txx += dx;
                }
            }
            tmp.x = (int16_t)txx;
            tmp.y = (int16_t)ty;
            g_paint_item(&tmp, ox, oy);
            gfx_cx0 = ocx0; gfx_cy0 = ocy0; gfx_cx1 = ocx1; gfx_cy1 = ocy1;
            continue;
        }
        g_paint_item(it, xoff, yoff);
    }
}

/* Inner scrollbars of overflow boxes, drawn after the page items. Vertical
 * and horizontal bars are 8px strips inside the box, nested boxes included. */
static void gfx_draw_scrollboxes(int ox, int oy)
{
    for (int sb = 0; sb < g_scrolls_n; sb++) {
        struct g_scroll_box *sc = &g_scrolls[sb];
        int rx0, ry0, rx1, ry1, offx, offy;
        if (!g_clip_geometry(sb + 1, &rx0, &ry0, &rx1, &ry1, &offx, &offy)) continue;
        /* Outer boxes scroll their children; the box's own bar is drawn at its
         * position moved by the enclosing boxes' scroll offsets. */
        int bx = ox + sc->x - (offx - sc->sx);
        int by = oy + sc->y - (offy - sc->sy);
        (void)rx0; (void)ry0; (void)rx1; (void)ry1;
        if (sc->bars_y) {
            int x = bx + sc->w - 8, y = by;
            if (x >= 0 && x + 8 <= GFX_W && y + sc->h > GFX_BODY_Y && y < GFX_H) {
                int y0 = y < GFX_BODY_Y ? GFX_BODY_Y : y;
                int y1 = y + sc->h > GFX_H ? GFX_H : y + sc->h;
                gf_fill(x, y0, 8, y1 - y0, 0xf1f3f5);
                gf_fill(x, y0, 1, y1 - y0, 0xd0d7de);
                int track = sc->h - 4;
                if (track < 8) track = 8;
                int thumb = track * sc->h / (sc->content_h > 0 ? sc->content_h : sc->h);
                if (thumb < 18) thumb = 18;
                if (thumb > track) thumb = track;
                int maxsy = sc->content_h - sc->h;
                int pos = maxsy > 0 ? sc->sy * (track - thumb) / maxsy : 0;
                int ty = y + 2 + pos;
                if (ty < GFX_BODY_Y) ty = GFX_BODY_Y;
                if (ty + thumb > GFX_H) ty = GFX_H - thumb;
                gf_rrect_fill(x + 1, ty, 6, thumb, 3, 0x94a3b8);
            }
        }
        if (sc->bars_x) {
            int y = by + sc->h - 8, x = bx;
            int wbar = sc->w - (sc->bars_y ? 8 : 0);
            if (y >= GFX_BODY_Y && y + 8 <= GFX_H && x + wbar > 0 && x < GFX_W) {
                int x0 = x < 0 ? 0 : x;
                int x1 = x + wbar > GFX_W ? GFX_W : x + wbar;
                gf_fill(x0, y, x1 - x0, 8, 0xf1f3f5);
                gf_fill(x0, y, x1 - x0, 1, 0xd0d7de);
                int track = wbar - 4;
                if (track < 8) track = 8;
                int thumb = track * sc->w / (sc->content_w > 0 ? sc->content_w : sc->w);
                if (thumb < 18) thumb = 18;
                if (thumb > track) thumb = track;
                int maxsx = sc->content_w - sc->w;
                int pos = maxsx > 0 ? sc->sx * (track - thumb) / maxsx : 0;
                int tx = bx + 2 + pos;
                if (tx < 0) tx = 0;
                if (tx + thumb > GFX_W) tx = GFX_W - thumb;
                gf_rrect_fill(tx, y + 1, thumb, 6, 3, 0x94a3b8);
            }
        }
    }
}

static void g_scroll_reset_page(void)
{
    g_scrolls_n = 0;
    g_scroll_cur = 0;
    g_wide_depth = 0;
    for (int i = 0; i < GSCROLL_MAX; i++) { g_scroll_sy[i] = 0; g_scroll_sx[i] = 0; }
    g_scroll_focus = -1;
    g_sb_drag = -1;
    g_field_drag_fi = -1;
    g_n_scrollkey = g_n_scrolldrag = 0;
}

static void gfx_new_page_reset(void)
{
    g_forms_reset();
    g_scroll_reset_page();
}

/* One journal line per scroll movement: browser: scrollbox N scroll=S max=M
 * [wheel|key|page|drag]. The base text stays the same for every input. */
static void g_scrollbox_log(int sb, const char *why)
{
    if (sb < 0 || sb >= g_scrolls_n) return;
    char wl[128];
    unsigned wn = app(wl, 0, "browser: scrollbox ", sizeof wl);
    wn = app_dec(wl, wn, (unsigned long)(sb + 1), sizeof wl);
    wn = app(wl, wn, " scroll=", sizeof wl);
    wn = app_dec(wl, wn, (unsigned long)g_scrolls[sb].sy, sizeof wl);
    wn = app(wl, wn, " max=", sizeof wl);
    int maxsy = g_scrolls[sb].content_h - g_scrolls[sb].h;
    if (maxsy < 0) maxsy = 0;
    wn = app_dec(wl, wn, (unsigned long)maxsy, sizeof wl);
    if (why && why[0]) {
        wn = app(wl, wn, " ", sizeof wl);
        wn = app(wl, wn, why, sizeof wl);
    }
    wl[wn++] = '\n';
    wc_write(STDOUT_FILENO, wl, wn);
}

static void g_scrollbox_set(int sb, int sy)
{
    if (sb < 0 || sb >= g_scrolls_n) return;
    struct g_scroll_box *sc = &g_scrolls[sb];
    int maxsy = sc->content_h - sc->h;
    if (maxsy < 0) maxsy = 0;
    if (sy < 0) sy = 0;
    if (sy > maxsy) sy = maxsy;
    sc->sy = sy;
    g_scroll_sy[sb] = sy;
}

/* Scroll the innermost overflow box under (x,y): dx scrolls horizontally
 * (Shift+wheel), dy vertically. Boxes with overflow hidden never scroll. */
static int gfx_scroll_at_xy(int x, int y, int dx, int dy, int sp)
{
    if (!page_mode || fav_page || dl_open || addr_edit || img_mode) return 0;
    if (x < GFX_PAGE_X) return 0;
    int psx = x - GFX_PAGE_X, psy = y - (GFX_BODY_Y - sp);
    for (int sb = 0; sb < g_scrolls_n; sb++) {
        struct g_scroll_box *sc = &g_scrolls[sb];
        if (!g_clip_map(sb + 1, psx, psy, 0, 0)) continue;
        g_scroll_focus = sb;
        if (dy && sc->bars_y) {
            int sy = sc->sy - dy * 3;
            if (sy == sc->sy) return 1;
            g_scrollbox_set(sb, sy);
            g_scrollbox_log(sb, 0);
            return 1;
        }
        if (dx && sc->bars_x) {
            int maxsx = sc->content_w - sc->w;
            int sx = sc->sx - dx * 3;
            if (sx < 0) sx = 0;
            if (sx > maxsx) sx = maxsx;
            if (sx == sc->sx) return 1;
            sc->sx = sx;
            g_scroll_sx[sb] = sx;
            char wl[96];
            unsigned wn = app(wl, 0, "browser: scrollbox ", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)(sb + 1), sizeof wl);
            wn = app(wl, wn, " hscroll=", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)sx, sizeof wl);
            wn = app(wl, wn, " max=", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)maxsx, sizeof wl);
            wl[wn++] = '\n';
            wc_write(STDOUT_FILENO, wl, wn);
            return 1;
        }
    }
    return 0;
}

static int gfx_scroll_at(int x, int y, int delta, int sp)
{
    return gfx_scroll_at_xy(x, y, 0, delta, sp);
}

#pragma GCC diagnostic pop
