/* WindClone — JavaScript in the browser.
 *
 * Duktape (vendored, MIT) runs the page's <script> tags with a small DOM:
 * getElementById, querySelector, createElement/appendChild, textContent,
 * innerHTML, document.write, console.log, window.alert, timers, XMLHttpRequest
 * / fetch on the same origin, JSON (Duktape built-in) and localStorage.
 * A throwing script is reported and the next one still runs; the page is
 * rendered even when every script fails. Mutated nodes are serialized back so
 * the text surface shows what the script changed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "browser_js.h"
#include "duk_port.h"
#include "wcuser.h"
#include "wcbig.h"
#include "duktape.h"
#include "../render/gfxfont.h"
#include "js_prelude.h"
static int xform_async(const char *in, unsigned len, char *out, unsigned cap,
                       unsigned *outlen);

#define JS_NODE_MAX      16384
#define JS_TAG_MAX       16
#define JS_ID_MAX        40
#define JS_CLS_MAX       96
#define JS_ATTR_MAX      200
#define JS_TEXT_MAX      512
/* Attributes and text share this arena: one 2 MiB pool for the whole
 * 8 192-node DOM instead of a 512-byte union inside every node. */
#define JS_STR_MAX       (2u * 1024u * 1024u)
#define JS_SCRIPT_MAX    64
/* One script up to 4 MiB (netbuf holds a fetched script); the async/await
 * transform and module buffers are 2 MiB each, above which the raw source
 * is compiled. All four buffers are mmap'd on demand (wcbig.h), so only the
 * bytes a big page really uses take physical RAM. */
#define JS_SCRIPT_LIMIT  (4u * 1024u * 1024u)
#define JS_XFORM_LIMIT   (2u * 1024u * 1024u)
#define JS_MODULE_LIMIT  (2u * 1024u * 1024u)
#define JS_TOTAL_BUDGET  (32u * 1024u * 1024u)
#define JS_NET_MAX       (JS_SCRIPT_LIMIT + 16u)
#define JS_XFORM_MAX     (JS_XFORM_LIMIT + 64u)
#define JS_SER_MAX       32768
#define MOD_URL_MAX      256
#define MOD_IMPORT_MAX   12
#define MOD_VISIT_MAX    20
#define JS_STACK_MAX     64
#define JS_TIMEOUT_TICKS 300
#define JS_PAGE_TICKS    8000

enum { JS_DOC = 9, JS_ELEM = 1, JS_TEXT = 3 };

struct js_node {
    unsigned char type;
    unsigned char svg;      /* element created in the SVG namespace */
    char tag[JS_TAG_MAX];
    char id[JS_ID_MAX];
    char cls[JS_CLS_MAX];
    /* Attributes and text live in the shared js_str arena; off is the byte
     * offset (0 = empty). The node is 180 octets, so the 8 192-node DOM fits
     * the 64 MiB image budget. */
    unsigned off;
    int parent, first, last, next, prev;
};

struct js_script {
    unsigned off;
    unsigned len;
    char src[512];
    int too_big;
    int line;
    int is_module;
};

/* DOM and scripts descriptors live in BSS; the big shared string, network,
 * transform and module buffers are mmap'd on demand (wcbig.h), as is
 * Duktape's heap (duk_port.c). */
static struct js_node *nodes;
static int node_count;
static int body_id = -1, head_id = -1, html_id = -1, title_id = -1;

static struct js_script scripts[JS_SCRIPT_MAX];
static int script_count;
/* Errors seen on the current page: syntax, runtime, timeout, timers. */
static int js_err_total;

static char *netbuf;
static char *xform_buf;
static char *module_buf;
static char ser_tmp[JS_SER_MAX];
static char *ser_out;
static unsigned ser_cap, ser_len;
static int dom_dirty;
static int title_dirty;
/* 1 when the page HTML overflowed the small JS DOM (JS_NODE_MAX nodes). */
static int dom_truncated;
static const char *base_url = "";
static int js_vw_pending, js_vh_pending;
static int last_js_scripts, last_js_ok, last_js_errors;
static duk_context *g_ctx;

void br_js_set_viewport(int w, int h)
{
    js_vw_pending = w;
    js_vh_pending = h;
}

void br_js_last_stats(int *scripts, int *ok, int *errors)
{
    if (scripts) *scripts = last_js_scripts;
    if (ok) *ok = last_js_ok;
    if (errors) *errors = last_js_errors;
}

/* localStorage backing store, persisted in /localstorage.dat (key<TAB>value
 * lines) so values survive page reloads and reboots. */
#define JS_LS_MAX 32
#define JS_LS_PATH "/localstorage.dat"
static char ls_keys[JS_LS_MAX][64];
static char ls_vals[JS_LS_MAX][192];
static int ls_count;
static int ls_loaded;

static void jzero(void *p, unsigned long n);
static unsigned long jlen(const char *s);
static void jcopy(char *dst, unsigned long cap, const char *src);
static int jseq_ci_n(const char *a, const char *b, unsigned long n);
static int jseq_ci(const char *a, const char *b);
static void js_log_line(const char *prefix, const char *msg);

static void ls_load(void)
{
    if (ls_loaded) return;
    ls_loaded = 1;
    ls_count = 0;
    long fd = wc_open(JS_LS_PATH);
    if (fd < 0) return;
    static char buf[4096];
    long got = wc_read(fd, buf, (long)sizeof(buf) - 1);
    wc_close(fd);
    if (got <= 0) return;
    buf[got] = '\0';
    char *p = buf;
    while (*p && ls_count < JS_LS_MAX) {
        char *line = p;
        while (*p && *p != '\n') p++;
        if (*p == '\n') *p++ = '\0';
        char *tab = line;
        while (*tab && *tab != '\t') tab++;
        if (*tab != '\t') continue;
        *tab++ = '\0';
        if (!line[0]) continue;
        jcopy(ls_keys[ls_count], sizeof ls_keys[0], line);
        jcopy(ls_vals[ls_count], sizeof ls_vals[0], tab);
        ls_count++;
    }
}

static void ls_save(void)
{
    long fd = wc_open_flags(JS_LS_PATH, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    for (int i = 0; i < ls_count; i++) {
        char line[320];
        unsigned long n = 0;
        const char *k = ls_keys[i], *v = ls_vals[i];
        while (*k && n + 2 < sizeof line) line[n++] = *k++;
        line[n++] = '\t';
        while (*v && n + 2 < sizeof line) line[n++] = *v++;
        line[n++] = '\n';
        wc_write(fd, line, n);
    }
    wc_close(fd);
}

/* --- Canvas 2D: live page pixels rendered by the gfx engine -------------- */
#define JS_CANVAS_MAX 1
#define JS_CANVAS_W 240
#define JS_CANVAS_H 150
static struct js_canvas {
    unsigned char used;
    int nid;
    int w, h;
    char id[JS_ID_MAX];
} canvases[JS_CANVAS_MAX];
static unsigned char canvas_px[JS_CANVAS_MAX][JS_CANVAS_W * JS_CANVAS_H * 3];
static int canvas_dirty;
static int live_active;
static int live_root;
static unsigned long live_t0;
static unsigned long live_steps;
static unsigned long live_cb_total;
static char cors_last[512];

static int c_isqrt(int v)
{
    if (v <= 0) return 0;
    int r = 0, bit = 1 << 14;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static struct js_canvas *canvas_slot(int slot)
{
    if (slot < 0 || slot >= JS_CANVAS_MAX || !canvases[slot].used) return 0;
    return &canvases[slot];
}

static void canvas_blend(int slot, int x, int y, unsigned r, unsigned g, unsigned b, unsigned a)
{
    struct js_canvas *c = canvas_slot(slot);
    if (!c || x < 0 || y < 0 || x >= c->w || y >= c->h || a == 0) return;
    unsigned char *p = &canvas_px[slot][((unsigned long)y * (unsigned long)c->w + (unsigned long)x) * 3UL];
    if (a >= 255) { p[0] = (unsigned char)r; p[1] = (unsigned char)g; p[2] = (unsigned char)b; }
    else {
        p[0] = (unsigned char)((r * a + p[0] * (255 - a)) / 255);
        p[1] = (unsigned char)((g * a + p[1] * (255 - a)) / 255);
        p[2] = (unsigned char)((b * a + p[2] * (255 - a)) / 255);
    }
    canvas_dirty = 1;
}

static unsigned canvas_arg(duk_context *ctx, duk_idx_t idx)
{
    double d = 0;
    if (duk_get_top(ctx) > idx) d = duk_get_number(ctx, idx);
    long long v = (long long)d;
    return (unsigned)(unsigned long)(unsigned long long)v;
}

static void canvas_fill_rect(int slot, int x, int y, int w, int h, unsigned argb)
{
    struct js_canvas *c = canvas_slot(slot);
    if (!c) return;
    unsigned a = (argb >> 24) & 0xff, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            canvas_blend(slot, xx, yy, r, g, b, a);
    canvas_dirty = 1;
}

static void canvas_line_draw(int slot, int x0, int y0, int x1, int y1, int width, unsigned argb)
{
    if (width < 1) width = 1;
    int dx = x1 - x0, dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int steps = adx > ady ? adx : ady;
    if (steps == 0) {
        canvas_fill_rect(slot, x0, y0, width, width, argb);
        return;
    }
    int half = width / 2;
    unsigned a = (argb >> 24) & 0xff, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    for (int i = 0; i <= steps; i++) {
        int x = x0 + dx * i / steps, y = y0 + dy * i / steps;
        for (int yy = -half; yy <= half; yy++)
            for (int xx = -half; xx <= half; xx++)
                canvas_blend(slot, x + xx, y + yy, r, g, b, a);
    }
    canvas_dirty = 1;
}

static void canvas_circle_draw(int slot, int cx, int cy, int rad, unsigned argb,
                               int fill, int width)
{
    if (rad < 1) rad = 1;
    int outer = rad + (fill ? 0 : width / 2 + 1);
    int inner = fill ? -1 : rad - width / 2;
    unsigned a = (argb >> 24) & 0xff, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    for (int yy = cy - outer; yy <= cy + outer; yy++) {
        int dy = yy - cy;
        for (int xx = cx - outer; xx <= cx + outer; xx++) {
            int dx = xx - cx;
            int d2 = dx * dx + dy * dy;
            if (fill) {
                if (d2 <= rad * rad) canvas_blend(slot, xx, yy, r, g, b, a);
            } else {
                int o = inner > 0 ? inner : 0;
                if (d2 <= rad * rad + rad && d2 >= o * o) canvas_blend(slot, xx, yy, r, g, b, a);
            }
        }
    }
    canvas_dirty = 1;
}

static void canvas_poly_draw(int slot, int *pts, int n, unsigned argb, int fill,
                             int closed, int width)
{
    if (n < 2) return;
    if (!fill) {
        for (int i = 0; i + 1 < n; i++)
            canvas_line_draw(slot, pts[i * 2], pts[i * 2 + 1], pts[(i + 1) * 2], pts[(i + 1) * 2 + 1], width, argb);
        if (closed && n > 2)
            canvas_line_draw(slot, pts[(n - 1) * 2], pts[(n - 1) * 2 + 1], pts[0], pts[1], width, argb);
        return;
    }
    if (n < 3) return;
    int miny = pts[1], maxy = pts[1];
    for (int i = 1; i < n; i++) {
        int y = pts[i * 2 + 1];
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    struct js_canvas *c = canvas_slot(slot);
    if (!c) return;
    if (miny < 0) miny = 0;
    if (maxy >= c->h) maxy = c->h - 1;
    unsigned a = (argb >> 24) & 0xff, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    for (int y = miny; y <= maxy; y++) {
        int xs[64], xn = 0;
        for (int i = 0; i < n && xn < 63; i++) {
            int j = (i + 1) % n;
            int y0 = pts[i * 2 + 1], y1 = pts[j * 2 + 1];
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) {
                int x0 = pts[i * 2], x1 = pts[j * 2];
                xs[xn++] = x0 + (x1 - x0) * (y - y0) / (y1 - y0);
            }
        }
        for (int i = 1; i < xn; i++) {
            int v = xs[i], j = i - 1;
            while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; j--; }
            xs[j + 1] = v;
        }
        for (int i = 0; i + 1 < xn; i += 2) {
            int xa = xs[i] < 0 ? 0 : xs[i];
            int xb = xs[i + 1] >= c->w ? c->w - 1 : xs[i + 1];
            for (int x = xa; x <= xb; x++) canvas_blend(slot, x, y, r, g, b, a);
        }
    }
    canvas_dirty = 1;
}

static const struct gf_glyph *canvas_glyph(const struct gf_font *f, unsigned cp)
{
    int lo = 0, hi = f->nglyphs - 1;
    if (cp == 0xA0 || cp < 0x20) cp = ' ';
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        unsigned c = f->glyphs[mid].cp;
        if (c == cp) return &f->glyphs[mid];
        if (c < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

static void canvas_text_draw(int slot, int x, int y, const char *s, unsigned argb, int size)
{
    struct js_canvas *c = canvas_slot(slot);
    if (!c || !s) return;
    int sc = size >= 20 ? 2 : 1;
    const struct gf_font *f = &gf_font10;
    unsigned a = (argb >> 24) & 0xff, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    int pen = x, top = y - 9 * sc;
    for (const char *p = s; *p; p++) {
        unsigned cp = (unsigned char)*p;
        const struct gf_glyph *gl = canvas_glyph(f, cp);
        if (!gl) { pen += 4 * sc; continue; }
        for (int row = 0; row < gl->h; row++) {
            const uint8_t *brow = f->bitmap + gl->off + row * gl->w;
            for (int col = 0; col < gl->w; col++) {
                unsigned ga = brow[col];
                if (!ga) continue;
                for (int sy = 0; sy < sc; sy++)
                    for (int sx = 0; sx < sc; sx++)
                        canvas_blend(slot, pen + (gl->ox + col) * sc + sx, top + (gl->oy + row) * sc + sy,
                                     r, g, b, ga * a / 255);
            }
        }
        pen += gl->adv * sc;
    }
    canvas_dirty = 1;
}

static duk_ret_t js_canvas_create(duk_context *ctx)
{
    int nid = (int)duk_get_int(ctx, 0);
    duk_size_t il = 0;
    const char *id = duk_safe_to_lstring(ctx, 1, &il);
    (void)il;
    int w = (int)duk_get_int(ctx, 2), h = (int)duk_get_int(ctx, 3);
    if (w < 8) w = 8;
    if (w > JS_CANVAS_W) w = JS_CANVAS_W;
    if (h < 8) h = 8;
    if (h > JS_CANVAS_H) h = JS_CANVAS_H;
    int slot = -1;
    for (int i = 0; i < JS_CANVAS_MAX; i++)
        if (canvases[i].used && canvases[i].nid == nid) { slot = i; break; }
    if (slot < 0)
        for (int i = 0; i < JS_CANVAS_MAX; i++)
            if (!canvases[i].used) { slot = i; break; }
    if (slot < 0) { duk_push_int(ctx, -1); return 1; }
    struct js_canvas *c = &canvases[slot];
    c->used = 1;
    c->nid = nid;
    c->w = w;
    c->h = h;
    jcopy(c->id, sizeof c->id, id ? id : "");
    for (int i = 0; i < JS_CANVAS_W * JS_CANVAS_H * 3; i++) canvas_px[slot][i] = 0xff;
    canvas_dirty = 1;
    char msg[96];
    unsigned long mn = 0;
    const char *pz = "canvas create ";
    while (*pz) msg[mn++] = *pz++;
    int v = w;
    char num[12]; int k = 0;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 11) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) msg[mn++] = num[--k];
    msg[mn++] = 'x';
    v = h; k = 0;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 11) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) msg[mn++] = num[--k];
    pz = " id=";
    while (*pz) msg[mn++] = *pz++;
    for (unsigned long i = 0; id && id[i] && mn + 1 < sizeof msg; i++) msg[mn++] = id[i];
    msg[mn] = '\0';
    js_log_line("js: ", msg);
    duk_push_int(ctx, slot);
    return 1;
}

static duk_ret_t js_canvas_fill(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    canvas_fill_rect(slot, (int)duk_get_int(ctx, 1), (int)duk_get_int(ctx, 2),
                     (int)duk_get_int(ctx, 3), (int)duk_get_int(ctx, 4), canvas_arg(ctx, 5));
    return 0;
}

static duk_ret_t js_canvas_clear(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    canvas_fill_rect(slot, (int)duk_get_int(ctx, 1), (int)duk_get_int(ctx, 2),
                     (int)duk_get_int(ctx, 3), (int)duk_get_int(ctx, 4), 0xffffffffu);
    return 0;
}

static duk_ret_t js_canvas_line(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    canvas_line_draw(slot, (int)duk_get_int(ctx, 1), (int)duk_get_int(ctx, 2),
                     (int)duk_get_int(ctx, 3), (int)duk_get_int(ctx, 4),
                     (int)duk_get_int(ctx, 5), canvas_arg(ctx, 6));
    return 0;
}

static duk_ret_t js_canvas_circle(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    int fill = duk_get_boolean(ctx, 5) ? 1 : 0;
    canvas_circle_draw(slot, (int)duk_get_int(ctx, 1), (int)duk_get_int(ctx, 2),
                       (int)duk_get_int(ctx, 3), canvas_arg(ctx, 4), fill,
                       (int)duk_get_int(ctx, 6));
    return 0;
}

static duk_ret_t js_canvas_poly(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    if (!canvas_slot(slot) || !duk_is_array(ctx, 1)) return 0;
    int n = (int)duk_get_length(ctx, 1) / 2;
    if (n > 64) n = 64;
    int pts[128];
    for (int i = 0; i < n * 2; i++) {
        duk_get_prop_index(ctx, 1, (duk_uint_t)i);
        pts[i] = (int)duk_get_number(ctx, -1);
        duk_pop(ctx);
    }
    canvas_poly_draw(slot, pts, n, canvas_arg(ctx, 2), duk_get_boolean(ctx, 3) ? 1 : 0,
                     duk_get_boolean(ctx, 4) ? 1 : 0, (int)duk_get_int(ctx, 5));
    return 0;
}

static duk_ret_t js_canvas_text(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    int x = (int)duk_get_int(ctx, 1), y = (int)duk_get_int(ctx, 2);
    duk_size_t tl = 0;
    const char *s = duk_safe_to_lstring(ctx, 3, &tl);
    (void)tl;
    canvas_text_draw(slot, x, y, s ? s : "", canvas_arg(ctx, 4), (int)duk_get_int(ctx, 5));
    return 0;
}

static duk_ret_t js_canvas_grad(duk_context *ctx)
{
    int slot = (int)duk_get_int(ctx, 0);
    int x = (int)duk_get_int(ctx, 1), y = (int)duk_get_int(ctx, 2);
    int w = (int)duk_get_int(ctx, 3), h = (int)duk_get_int(ctx, 4);
    unsigned c1 = canvas_arg(ctx, 5), c2 = canvas_arg(ctx, 6);
    int vert = duk_get_boolean(ctx, 7) ? 1 : 0;
    struct js_canvas *c = canvas_slot(slot);
    if (!c) return 0;
    unsigned r1 = (c1 >> 16) & 0xff, g1 = (c1 >> 8) & 0xff, b1 = c1 & 0xff;
    unsigned r2 = (c2 >> 16) & 0xff, g2 = (c2 >> 8) & 0xff, b2 = c2 & 0xff;
    int span = vert ? h : w;
    if (span < 1) span = 1;
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            int k = vert ? yy : xx;
            unsigned r = r1 + (r2 - r1) * (unsigned)k / (unsigned)span;
            unsigned g = g1 + (g2 - g1) * (unsigned)k / (unsigned)span;
            unsigned b = b1 + (b2 - b1) * (unsigned)k / (unsigned)span;
            canvas_blend(slot, x + xx, y + yy, r, g, b, 255);
        }
    }
    canvas_dirty = 1;
    return 0;
}

static void jzero(void *p, unsigned long n)
{
    unsigned char *b = (unsigned char *)p;
    while (n--)
        *b++ = 0;
}

static unsigned long jlen(const char *s)
{
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

static void jcopy(char *dst, unsigned long cap, const char *src)
{
    unsigned long i = 0;
    if (cap == 0)
        return;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void jcopy_n(char *dst, unsigned long cap, const char *src,
                    unsigned long n)
{
    unsigned long i = 0;
    if (cap == 0)
        return;
    while (i < n && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int jseq_ci_n(const char *a, const char *b, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return 1;
}

static int jseq_ci(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b) {
        unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* --- DOM storage -------------------------------------------------------- */

/* Shared string arena for node attributes and text. Append-only: a rewritten
 * string takes a new slot, the previous bytes stay until the next page. */
static char *js_str;
static unsigned long js_str_used = 1;

static const char *jstr(int id)
{
    if (id < 0 || id >= node_count)
        return "";
    return js_str + nodes[id].off;
}

static void jstr_set_n(int id, const char *s, unsigned long n, unsigned long cap)
{
    if (id < 0 || id >= node_count)
        return;
    if (!s || cap == 0 || n + 1 > JS_STR_MAX - js_str_used) {
        nodes[id].off = 0;
        return;
    }
    if (n > cap - 1)
        n = cap - 1;
    unsigned long off = js_str_used;
    js_str_used += n + 1;
    for (unsigned long i = 0; i < n; i++)
        js_str[off + i] = s[i];
    js_str[off + n] = '\0';
    nodes[id].off = (unsigned)off;
}

static void jstr_append_n(int id, const char *s, unsigned long n, unsigned long cap)
{
    if (id < 0 || id >= node_count || !s)
        return;
    const char *old = jstr(id);
    unsigned long have = jlen(old);
    if (have + 1 >= cap)
        return;
    unsigned long room = cap - 1 - have;
    if (n > room)
        n = room;
    if (have + n + 1 > JS_STR_MAX - js_str_used)
        return;
    unsigned long off = js_str_used;
    js_str_used += have + n + 1;
    for (unsigned long i = 0; i < have; i++)
        js_str[off + i] = old[i];
    for (unsigned long i = 0; i < n; i++)
        js_str[off + have + i] = s[i];
    js_str[off + have + n] = '\0';
    nodes[id].off = (unsigned)off;
}

static void jstr_copy(int dst, int src, unsigned long cap)
{
    if (dst < 0 || dst >= node_count || src < 0 || src >= node_count)
        return;
    const char *s = jstr(src);
    unsigned long n = jlen(s);
    jstr_set_n(dst, s, n, cap);
}

static int new_node(int type, const char *tag)
{
    if (node_count >= JS_NODE_MAX) {
        dom_truncated = 1;
        return -1;
    }
    int id = node_count++;
    struct js_node *n = &nodes[id];
    jzero(n, sizeof *n);
    n->type = (unsigned char)type;
    n->parent = n->first = n->last = n->next = n->prev = -1;
    if (tag)
        jcopy(n->tag, sizeof n->tag, tag);
    return id;
}

static void detach_node(int id)
{
    struct js_node *n = &nodes[id];
    if (n->parent < 0)
        return;
    struct js_node *p = &nodes[n->parent];
    if (n->prev >= 0)
        nodes[n->prev].next = n->next;
    else
        p->first = n->next;
    if (n->next >= 0)
        nodes[n->next].prev = n->prev;
    else
        p->last = n->prev;
    n->parent = n->first = n->last = n->next = n->prev = -1;
}

static void clear_children(int id)
{
    if (id < 0 || id >= node_count)
        return;
    int c = nodes[id].first;
    while (c >= 0) {
        int nx = nodes[c].next;
        nodes[c].parent = nodes[c].first = nodes[c].last = -1;
        nodes[c].next = nodes[c].prev = -1;
        c = nx;
    }
    nodes[id].first = nodes[id].last = -1;
}

static void append_child_node(int parent, int child)
{
    if (parent < 0 || child < 0 || parent >= node_count || child >= node_count)
        return;
    if (child == parent)
        return;
    /* avoid cycles: child must not be an ancestor of parent */
    for (int p = parent; p >= 0; p = nodes[p].parent)
        if (p == child)
            return;
    detach_node(child);
    struct js_node *p = &nodes[parent];
    struct js_node *c = &nodes[child];
    c->parent = parent;
    c->next = -1;
    c->prev = p->last;
    if (p->last >= 0)
        nodes[p->last].next = child;
    else
        p->first = child;
    p->last = child;
}

static int find_tag(int root, const char *tag)
{
    if (root < 0)
        return -1;
    struct js_node *n = &nodes[root];
    if (n->type == JS_ELEM && jseq_ci(n->tag, tag))
        return root;
    for (int c = n->first; c >= 0; c = nodes[c].next) {
        int r = find_tag(c, tag);
        if (r >= 0)
            return r;
    }
    return -1;
}

static void collect_text(int id, char *out, unsigned long cap, unsigned long *len)
{
    if (id < 0 || id >= node_count)
        return;
    struct js_node *n = &nodes[id];
    if (n->type == JS_TEXT) {
        const char *tx = jstr(id);
        unsigned long l = jlen(tx);
        for (unsigned long i = 0; i < l && *len + 1 < cap; i++)
            out[(*len)++] = tx[i];
        return;
    }
    for (int c = n->first; c >= 0; c = nodes[c].next)
        collect_text(c, out, cap, len);
}

static void set_text_content(int id, const char *s, unsigned long slen)
{
    if (id < 0 || id >= node_count)
        return;
    clear_children(id);
    if (slen == 0)
        return;
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    unsigned long copy = slen < JS_TEXT_MAX - 1 ? slen : JS_TEXT_MAX - 1;
    jstr_set_n(t, s, copy, JS_TEXT_MAX);
    append_child_node(id, t);
}

/* --- HTML fragment parser ---------------------------------------------- */

static int hex_digit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int jeq_n(const char *a, const char *b, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static unsigned long named_entity(const char *e, unsigned long l)
{
    static const struct { const char *name; unsigned long cp; } tab[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
        {"nbsp", 0xA0},
        {"eacute", 0xE9}, {"egrave", 0xE8}, {"ecirc", 0xEA}, {"euml", 0xEB},
        {"Eacute", 0xC9}, {"Egrave", 0xC8}, {"Ecirc", 0xCA}, {"Euml", 0xCB},
        {"agrave", 0xE0}, {"aacute", 0xE1}, {"acirc", 0xE2}, {"auml", 0xE4},
        {"atilde", 0xE3}, {"aring", 0xE5}, {"Agrave", 0xC0}, {"Aacute", 0xC1},
        {"Acirc", 0xC2}, {"Auml", 0xC4}, {"Atilde", 0xC3}, {"Aring", 0xC5},
        {"ccedil", 0xE7}, {"Ccedil", 0xC7},
        {"igrave", 0xEC}, {"iacute", 0xED}, {"icirc", 0xEE}, {"iuml", 0xEF},
        {"Igrave", 0xCC}, {"Iacute", 0xCD}, {"Icirc", 0xCE}, {"Iuml", 0xCF},
        {"ograve", 0xF2}, {"oacute", 0xF3}, {"ocirc", 0xF4}, {"ouml", 0xF6},
        {"otilde", 0xF5}, {"oslash", 0xF8}, {"Ograve", 0xD2}, {"Oacute", 0xD3},
        {"Ocirc", 0xD4}, {"Ouml", 0xD6}, {"Otilde", 0xD5}, {"Oslash", 0xD8},
        {"ugrave", 0xF9}, {"uacute", 0xFA}, {"ucirc", 0xFB}, {"uuml", 0xFC},
        {"Ugrave", 0xD9}, {"Uacute", 0xDA}, {"Ucirc", 0xDB}, {"Uuml", 0xDC},
        {"ntilde", 0xF1}, {"Ntilde", 0xD1}, {"yuml", 0xFF}, {"Yuml", 0x178},
        {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161},
        {"Zcaron", 0x17D}, {"zcaron", 0x17E},
        {"laquo", 0xAB}, {"raquo", 0xBB}, {"ldquo", 0x201C}, {"rdquo", 0x201D},
        {"bdquo", 0x201E}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A},
        {"mdash", 0x2014}, {"ndash", 0x2013}, {"minus", 0x2212},
        {"hellip", 0x2026}, {"middot", 0xB7}, {"bull", 0x2022},
        {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122},
        {"euro", 0x20AC}, {"pound", 0xA3}, {"yen", 0xA5}, {"cent", 0xA2},
        {"deg", 0xB0}, {"ordm", 0xBA}, {"ordf", 0xAA}, {"times", 0xD7},
        {"divide", 0xF7}, {"plusmn", 0xB1}, {"sup2", 0xB2}, {"sup3", 0xB3},
        {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE},
        {"iexcl", 0xA1}, {"iquest", 0xBF}, {"sect", 0xA7}, {"para", 0xB6},
        {"dagger", 0x2020}, {"permil", 0x2030}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
        {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009},
        {"zwnj", 0x200C}, {"zwj", 0x200D}, {"lrm", 0x200E}, {"rlm", 0x200F},
        {"shy", 0xAD},
    };
    for (unsigned long i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        unsigned long nl = jlen(tab[i].name);
        if (nl == l && jeq_n(e, tab[i].name, l))
            return tab[i].cp;
    }
    return 0;
}

static unsigned long decode_entities(const char *src, unsigned long n,
                                     char *dst, unsigned long cap)
{
    unsigned long o = 0;
    for (unsigned long i = 0; i < n && o + 1 < cap; ) {
        if (src[i] == '&') {
            unsigned long j = i + 1;
            while (j < n && j - i < 10 && src[j] != ';' &&
                   ((src[j] >= 'a' && src[j] <= 'z') ||
                    (src[j] >= 'A' && src[j] <= 'Z') ||
                    (src[j] >= '0' && src[j] <= '9') || src[j] == '#'))
                j++;
            if (j < n && src[j] == ';') {
                unsigned long l = j - i - 1;
                const char *e = src + i + 1;
                unsigned long c = 0;
                int ok = 1;
                if (l >= 2 && e[0] == '#') {
                    unsigned long k = 1;
                    int base = 10;
                    if (k < l && (e[k] == 'x' || e[k] == 'X')) { base = 16; k++; }
                    c = 0;
                    int any = 0;
                    for (; k < l; k++) {
                        int d = base == 16 ? hex_digit(e[k]) :
                                (e[k] >= '0' && e[k] <= '9' ? e[k] - '0' : -1);
                        if (d < 0) { ok = 0; break; }
                        c = c * (unsigned long)base + (unsigned long)d;
                        any = 1;
                    }
                    if (!any) ok = 0;
                } else {
                    c = named_entity(e, l);
                    if (!c) ok = 0;
                }
                if (ok && c) {
                    if (c < 0x80) dst[o++] = (char)c;
                    else if (c < 0x800) {
                        if (o + 2 < cap) {
                            dst[o++] = (char)(0xC0 | (c >> 6));
                            dst[o++] = (char)(0x80 | (c & 0x3F));
                        }
                    } else {
                        if (o + 3 < cap) {
                            dst[o++] = (char)(0xE0 | (c >> 12));
                            dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
                            dst[o++] = (char)(0x80 | (c & 0x3F));
                        }
                    }
                    i = j + 1;
                    continue;
                }
            }
        }
        dst[o++] = src[i++];
    }
    dst[o] = '\0';
    return o;
}

static void append_text_decoded(int parent, const char *s, unsigned long n)
{
    if (parent < 0 || n == 0)
        return;
    char tmp[JS_TEXT_MAX];
    unsigned long l = decode_entities(s, n, tmp, sizeof tmp);
    if (l == 0)
        return;
    /* merge into the previous text sibling when it has room */
    int last = nodes[parent].last;
    if (last >= 0 && nodes[last].type == JS_TEXT) {
        jstr_append_n(last, tmp, l, JS_TEXT_MAX);
        return;
    }
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    jstr_set_n(t, tmp, l, JS_TEXT_MAX);
    append_child_node(parent, t);
}

static void append_raw_text(int parent, const char *s, unsigned long n)
{
    if (parent < 0 || n == 0)
        return;
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    unsigned long copy = n < JS_TEXT_MAX - 1 ? n : JS_TEXT_MAX - 1;
    jstr_set_n(t, s, copy, JS_TEXT_MAX);
    append_child_node(parent, t);
}

static void attr_escape_append(char *out, unsigned long cap, unsigned long *len,
                               const char *s, unsigned long n)
{
    for (unsigned long i = 0; i < n && *len + 1 < cap; i++) {
        char c = s[i];
        if (c == '"') {
            if (*len + 7 < cap) {
                const char *e = "&quot;";
                for (int k = 0; e[k] && *len + 1 < cap; k++)
                    out[(*len)++] = e[k];
                continue;
            }
        } else if (c == '&') {
            if (*len + 6 < cap) {
                const char *e = "&amp;";
                for (int k = 0; e[k] && *len + 1 < cap; k++)
                    out[(*len)++] = e[k];
                continue;
            }
        }
        out[(*len)++] = c;
    }
    if (cap)
        out[*len < cap ? *len : cap - 1] = '\0';
}

#define JSEQ(a, b) jseq_ci((a), (b))

/* Browser-like <script type>: only empty, classic JavaScript and module
 * types are executed. JSON/importmap blocks are data, not code. */
static int script_type_is_js(const char *s, unsigned long n)
{
    unsigned long i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                         s[i] == '\r' || s[i] == '/')) i++;
        if (i >= n) break;
        char name[32]; unsigned long nl = 0;
        while (i < n && s[i] != '=' && s[i] != ' ' && s[i] != '\t' &&
               s[i] != '\n' && s[i] != '\r' && s[i] != '>' && s[i] != '/') {
            if (nl + 1 < sizeof name) name[nl++] = s[i];
            i++;
        }
        name[nl] = '\0';
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
        char val[64]; unsigned long vl = 0;
        if (i < n && s[i] == '=') {
            i++;
            while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                char q = s[i++];
                while (i < n && s[i] != q && vl + 1 < sizeof val) val[vl++] = s[i++];
                if (i < n && s[i] == q) i++;
            } else {
                while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' &&
                       s[i] != '\r' && s[i] != '>') {
                    if (vl + 1 < sizeof val) val[vl++] = s[i];
                    i++;
                }
            }
        }
        val[vl] = '\0';
        if (JSEQ(name, "type")) {
            for (unsigned long k = 0; k < vl; k++)
                if (val[k] >= 'A' && val[k] <= 'Z') val[k] = (char)(val[k] + 32);
            if (!vl) return 1;
            if (jseq_ci(val, "module"))
                return 2;
            if (jseq_ci(val, "javascript") ||
                jseq_ci(val, "text/javascript") || jseq_ci(val, "application/javascript") ||
                jseq_ci(val, "application/ecmascript") || jseq_ci(val, "text/ecmascript"))
                return 1;
            return 0;
        }
    }
    return 1;
}

/* Parse the attributes inside an opening tag. When nid >= 0, fill its id,
 * class and attrs; src_out receives the src attribute if present. */
static void parse_attrs(int nid, const char *s, unsigned long n,
                        char *src_out, unsigned long src_cap)
{
    if (src_out && src_cap)
        src_out[0] = '\0';
    char abuf[JS_ATTR_MAX];
    unsigned long al0 = 0;
    if (nid >= 0) {
        const char *prev = jstr(nid);
        while (prev[al0] && al0 + 1 < sizeof abuf) {
            abuf[al0] = prev[al0];
            al0++;
        }
    }
    abuf[al0] = '\0';
    unsigned long i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                         s[i] == '\r' || s[i] == '/'))
            i++;
        if (i >= n)
            break;
        char name[32];
        unsigned long nl = 0;
        while (i < n && s[i] != '=' && s[i] != ' ' && s[i] != '\t' &&
               s[i] != '\n' && s[i] != '\r' && s[i] != '>' && s[i] != '/') {
            if (nl + 1 < sizeof name)
                name[nl++] = s[i];
            i++;
        }
        name[nl] = '\0';
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                         s[i] == '\r'))
            i++;
        char val[256];
        unsigned long vl = 0;
        if (i < n && s[i] == '=') {
            i++;
            while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                             s[i] == '\r'))
                i++;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                char q = s[i++];
                /* Skip the whole value even when it is longer than val:
                 * Wikipedia tags carry data-mw attributes of several KiB. */
                while (i < n && s[i] != q) {
                    if (vl + 1 < sizeof val)
                        val[vl++] = s[i];
                    i++;
                }
                if (i < n && s[i] == q)
                    i++;
            } else {
                while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' &&
                       s[i] != '\r' && s[i] != '>') {
                    if (vl + 1 < sizeof val)
                        val[vl++] = s[i];
                    i++;
                }
            }
        }
        val[vl] = '\0';
        if (!name[0]) {
            /* A '>' inside a quoted value: never stall on this character. */
            if (i < n)
                i++;
            continue;
        }
        if (JSEQ(name, "id")) {
            if (nid >= 0)
                jcopy(nodes[nid].id, sizeof nodes[nid].id, val);
        } else if (JSEQ(name, "class")) {
            if (nid >= 0)
                jcopy(nodes[nid].cls, sizeof nodes[nid].cls, val);
        } else if (src_out && JSEQ(name, "src")) {
            jcopy(src_out, src_cap, val);
        } else if (nid >= 0) {
            unsigned long al = jlen(abuf);
            if (al + nl + vl + 4 < sizeof abuf) {
                abuf[al++] = ' ';
                for (unsigned long k = 0; name[k] && al + 1 < sizeof abuf; k++)
                    abuf[al++] = name[k];
                if (vl > 0) {
                    abuf[al++] = '=';
                    abuf[al++] = '"';
                    attr_escape_append(abuf, sizeof abuf, &al, val, vl);
                    if (al + 1 < sizeof abuf)
                        abuf[al++] = '"';
                }
                abuf[al] = '\0';
            }
        }
    }
    if (nid >= 0)
        jstr_set_n(nid, abuf, jlen(abuf), JS_ATTR_MAX);
}

static int is_void_tag(const char *t)
{
    return JSEQ(t, "br") || JSEQ(t, "img") || JSEQ(t, "input") ||
           JSEQ(t, "meta") || JSEQ(t, "link") || JSEQ(t, "hr") ||
           JSEQ(t, "area") || JSEQ(t, "base") || JSEQ(t, "col") ||
           JSEQ(t, "embed") || JSEQ(t, "source") || JSEQ(t, "track") ||
           JSEQ(t, "wbr") || JSEQ(t, "param");
}

static int find_close_tag(const char *s, unsigned long len, unsigned long from,
                          const char *tag)
{
    unsigned long tl = jlen(tag);
    for (unsigned long i = from; i + 2 + tl <= len; i++) {
        if (s[i] == '<' && s[i + 1] == '/') {
            unsigned long j = i + 2;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j + tl <= len && jseq_ci_n(s + j, tag, tl)) {
                unsigned long k = j + tl;
                if (k >= len || s[k] == '>' || s[k] == ' ' || s[k] == '\t' ||
                    s[k] == '\n' || s[k] == '\r')
                    return (int)i;
            }
        }
    }
    return -1;
}

static unsigned long find_tag_end(const char *s, unsigned long len,
                                  unsigned long from)
{
    int quote = 0;
    for (unsigned long i = from; i < len; i++) {
        char c = s[i];
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return i;
        }
    }
    return len;
}

static void parse_html(const char *s, unsigned long len, int root)
{
    int stack[JS_STACK_MAX];
    int top = 0;
    stack[0] = root;
    unsigned long i = 0;
    while (i < len) {
        if (s[i] != '<') {
            unsigned long j = i;
            while (j < len && s[j] != '<') j++;
            append_text_decoded(stack[top], s + i, j - i);
            i = j;
            continue;
        }
        if (i + 3 < len && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') {
            unsigned long j = i + 4;
            while (j + 2 < len && !(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>'))
                j++;
            i = (j + 3 <= len) ? j + 3 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '!' ) {
            unsigned long gt = find_tag_end(s, len, i + 1);
            i = gt < len ? gt + 1 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '?') {
            unsigned long gt = find_tag_end(s, len, i + 1);
            i = gt < len ? gt + 1 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '/') {
            unsigned long j = i + 2;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            char name[JS_TAG_MAX];
            unsigned long nl = 0;
            while (j < len && ((s[j] >= 'a' && s[j] <= 'z') ||
                               (s[j] >= 'A' && s[j] <= 'Z') ||
                               (s[j] >= '0' && s[j] <= '9') || s[j] == '-')) {
                if (nl + 1 < sizeof name) name[nl++] = s[j];
                j++;
            }
            name[nl] = '\0';
            unsigned long gt = find_tag_end(s, len, j);
            i = gt < len ? gt + 1 : len;
            if (!name[0])
                continue;
            for (int k = top; k >= 1; k--) {
                if (jseq_ci(nodes[stack[k]].tag, name)) {
                    top = k - 1;
                    break;
                }
            }
            continue;
        }
        unsigned long j = i + 1;
        char name[JS_TAG_MAX];
        unsigned long nl = 0;
        while (j < len && ((s[j] >= 'a' && s[j] <= 'z') ||
                           (s[j] >= 'A' && s[j] <= 'Z') ||
                           (s[j] >= '0' && s[j] <= '9') || s[j] == '-')) {
            char c = s[j];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (nl + 1 < sizeof name) name[nl++] = c;
            j++;
        }
        name[nl] = '\0';
        unsigned long gt = find_tag_end(s, len, j);
        if (!name[0]) {
            i = gt < len ? gt + 1 : len;
            continue;
        }
        const char *ab = s + j;
        unsigned long al = gt > j ? gt - j : 0;
        int selfclose = al > 0 && ab[al - 1] == '/';
        if (selfclose)
            al--;
        i = gt < len ? gt + 1 : len;

        if (JSEQ(name, "script")) {
            char src[512];
            parse_attrs(-1, ab, al, src, sizeof src);
            int close = find_close_tag(s, len, i, "script");
            unsigned long end = close >= 0 ? (unsigned long)close : len;
            int stype = script_type_is_js(ab, al);
            if (stype && script_count < JS_SCRIPT_MAX) {
                struct js_script *sc = &scripts[script_count++];
                jzero(sc, sizeof *sc);
                jcopy(sc->src, sizeof sc->src, src);
                sc->is_module = (stype == 2);
                int ln = 1;
                for (unsigned long z = 0; z < i && z < len; z++)
                    if (s[z] == '\n') ln++;
                sc->line = ln;
                unsigned long cl = end - i;
                if (src[0] == '\0') {
                    /* Inline source stays in pagebuf (untouched until all
                     * scripts finish); no fixed script pool limit. */
                    sc->off = (unsigned)i;
                    sc->len = (unsigned)cl;
                    if (cl > JS_SCRIPT_LIMIT) sc->too_big = 1;
                }
            }
            if (close >= 0) {
                unsigned long cg = find_tag_end(s, len, (unsigned long)close);
                i = cg < len ? cg + 1 : len;
            }
            continue;
        }
        if (JSEQ(name, "style")) {
            int sid = new_node(JS_ELEM, "style");
            parse_attrs(sid, ab, al, 0, 0);
            if (sid >= 0)
                append_child_node(stack[top], sid);
            int close = find_close_tag(s, len, i, "style");
            unsigned long end = close >= 0 ? (unsigned long)close : len;
            if (sid >= 0)
                append_raw_text(sid, s + i, end - i);
            if (close >= 0) {
                unsigned long cg = find_tag_end(s, len, (unsigned long)close);
                i = cg < len ? cg + 1 : len;
            }
            continue;
        }
        /* Inert/raw blocks: template and noscript never render their
         * contents; keep an empty element for DOM presence, not its text. */
        if (JSEQ(name, "template") || JSEQ(name, "noscript")) {
            int tid = -1;
            if (JSEQ(name, "template")) {
                tid = new_node(JS_ELEM, name);
                if (tid >= 0) {
                    parse_attrs(tid, ab, al, 0, 0);
                    append_child_node(stack[top], tid);
                }
            }
            int close = find_close_tag(s, len, i, name);
            if (close >= 0) {
                unsigned long cg = find_tag_end(s, len, (unsigned long)close);
                i = cg < len ? cg + 1 : len;
            } else {
                i = len;
            }
            continue;
        }

        int eid = new_node(JS_ELEM, name);
        if (eid < 0)
            continue;
        parse_attrs(eid, ab, al, 0, 0);
        if (JSEQ(name, "svg") ||
            (stack[top] >= 0 && stack[top] < node_count &&
             nodes[stack[top]].type == JS_ELEM && nodes[stack[top]].svg))
            nodes[eid].svg = 1;
        append_child_node(stack[top], eid);
        if (!selfclose && !is_void_tag(name) && top + 1 < JS_STACK_MAX) {
            stack[++top] = eid;
        }
    }
}

/* --- serialization ------------------------------------------------------ */

static void ser_reset(char *out, unsigned cap)
{
    ser_out = out;
    ser_cap = cap;
    ser_len = 0;
    if (cap)
        out[0] = '\0';
}

static void ser_putc(char c)
{
    if (ser_out && ser_len + 1 < ser_cap)
        ser_out[ser_len] = c;
    ser_len++;
}

static void ser_puts(const char *s, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++)
        ser_putc(s[i]);
}

static void ser_escaped(const char *s, unsigned long n, int attr)
{
    for (unsigned long i = 0; i < n; i++) {
        char c = s[i];
        if (c == '&') ser_puts("&amp;", 5);
        else if (c == '<') ser_puts("&lt;", 4);
        else if (c == '>') ser_puts("&gt;", 4);
        else if (attr && c == '"') ser_puts("&quot;", 6);
        else ser_putc(c);
    }
}

static void serialize_children(int id);

static void serialize_node(int id, int parent_tag_style)
{
    if (id < 0 || id >= node_count)
        return;
    struct js_node *n = &nodes[id];
    if (n->type == JS_TEXT) {
        const char *tx = jstr(id);
        if (parent_tag_style)
            ser_puts(tx, jlen(tx));
        else
            ser_escaped(tx, jlen(tx), 0);
        return;
    }
    if (n->type != JS_ELEM) {
        serialize_children(id);
        return;
    }
    ser_putc('<');
    ser_puts(n->tag, jlen(n->tag));
    if (n->id[0]) {
        ser_puts(" id=\"", 5);
        ser_escaped(n->id, jlen(n->id), 1);
        ser_putc('"');
    }
    if (n->cls[0]) {
        ser_puts(" class=\"", 8);
        ser_escaped(n->cls, jlen(n->cls), 1);
        ser_putc('"');
    }
    {
        const char *at = jstr(id);
        if (at[0])
            ser_puts(at, jlen(at));
    }
    ser_putc('>');
    if (JSEQ(n->tag, "style")) {
        serialize_children(id);
    } else {
        serialize_children(id);
    }
    if (!is_void_tag(n->tag)) {
        ser_puts("</", 2);
        ser_puts(n->tag, jlen(n->tag));
        ser_putc('>');
    }
}

static void serialize_children(int id)
{
    if (id < 0 || id >= node_count)
        return;
    int style = nodes[id].type == JS_ELEM && JSEQ(nodes[id].tag, "style");
    for (int c = nodes[id].first; c >= 0; c = nodes[c].next)
        serialize_node(c, style);
}

/* --- querySelector ------------------------------------------------------ */

static int class_has(const char *cls, const char *want, unsigned long wl)
{
    unsigned long i = 0;
    while (cls[i]) {
        while (cls[i] == ' ' || cls[i] == '\t') i++;
        unsigned long start = i;
        while (cls[i] && cls[i] != ' ' && cls[i] != '\t') i++;
        if (i - start == wl && jseq_ci_n(cls + start, want, wl))
            return 1;
    }
    return 0;
}

static int match_simple(int id, const char *sel, unsigned long slen)
{
    if (id < 0 || id >= node_count || nodes[id].type != JS_ELEM)
        return 0;
    struct js_node *n = &nodes[id];
    unsigned long i = 0;
    char tag[24];
    unsigned long tl = 0;
    while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':' &&
           sel[i] != '[') {
        if (tl + 1 < sizeof tag) tag[tl++] = sel[i];
        i++;
    }
    tag[tl] = '\0';
    if (tl > 0 && !JSEQ(n->tag, tag))
        return 0;
    while (i < slen) {
        if (sel[i] == '#') {
            i++;
            unsigned long st = i;
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':')
                i++;
            char idv[JS_ID_MAX];
            jcopy_n(idv, sizeof idv, sel + st, i - st);
            if (!JSEQ(n->id, idv))
                return 0;
        } else if (sel[i] == '.') {
            i++;
            unsigned long st = i;
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':')
                i++;
            if (!class_has(n->cls, sel + st, i - st))
                return 0;
        } else if (sel[i] == ':') {
            /* pseudo classes unsupported: ignore to the next separator */
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ' ') i++;
        } else {
            i++;
        }
    }
    return 1;
}

static int selector_match(int id, const char *sel, unsigned long slen)
{
    char parts[4][48];
    int np = 0;
    unsigned long i = 0;
    while (i < slen && np < 4) {
        while (i < slen && (sel[i] == ' ' || sel[i] == '\t' || sel[i] == '>')) i++;
        if (i >= slen) break;
        unsigned long st = i;
        while (i < slen && sel[i] != ' ' && sel[i] != '\t' && sel[i] != '>') i++;
        jcopy_n(parts[np], sizeof parts[np], sel + st, i - st);
        np++;
    }
    if (np == 0)
        return 0;
    if (!match_simple(id, parts[np - 1], jlen(parts[np - 1])))
        return 0;
    int anc = nodes[id].parent;
    for (int p = np - 2; p >= 0; p--) {
        int found = 0;
        while (anc >= 0) {
            if (match_simple(anc, parts[p], jlen(parts[p]))) {
                found = 1;
                anc = nodes[anc].parent;
                break;
            }
            anc = nodes[anc].parent;
        }
        if (!found)
            return 0;
    }
    return 1;
}

static int query_first(int root, const char *sel, int include_root)
{
    if (root < 0 || root >= node_count)
        return -1;
    if (include_root && selector_match(root, sel, jlen(sel)))
        return root;
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next) {
        int r = query_first(c, sel, 1);
        if (r >= 0)
            return r;
    }
    return -1;
}

static int query_collect(int root, const char *sel, int include_root,
                         int *out, int max, int *count)
{
    if (root < 0 || root >= node_count)
        return 0;
    if (include_root && nodes[root].type == JS_ELEM &&
        selector_match(root, sel, jlen(sel))) {
        if (*count < max)
            out[*count] = root;
        (*count)++;
    }
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next)
        query_collect(c, sel, 1, out, max, count);
    return 0;
}

/* --- Duktape helpers ---------------------------------------------------- */

static int obj_nid(duk_context *ctx, duk_idx_t idx)
{
    if (!duk_is_object(ctx, idx))
        return -1;
    if (!duk_get_prop_string(ctx, idx, "__nid")) {
        duk_pop(ctx);
        return -1;
    }
    int n = duk_is_number(ctx, -1) ? (int)duk_get_int(ctx, -1) : -1;
    duk_pop(ctx);
    return (n >= 0 && n < node_count) ? n : -1;
}

static int this_nid(duk_context *ctx)
{
    duk_push_this(ctx);
    int n = obj_nid(ctx, -1);
    duk_pop(ctx);
    return n;
}

static void push_node(duk_context *ctx, int nid)
{
    if (nid < 0) {
        duk_push_null(ctx);
        return;
    }
    /* One wrapper object per DOM node keeps element identity stable across
     * calls (a === document.getElementById('a'), event.target === a). */
    duk_get_global_string(ctx, "__wc_node_objs");
    int cache = duk_is_array(ctx, -1);
    if (cache) {
        duk_get_prop_index(ctx, -1, (duk_uint_t)nid);
        if (duk_is_object(ctx, -1)) {
            duk_remove(ctx, -2);
            return;
        }
        duk_pop(ctx);
    }
    duk_push_object(ctx);
    duk_push_int(ctx, nid);
    duk_put_prop_string(ctx, -2, "__nid");
    duk_get_global_string(ctx, "__wc_node_proto");
    duk_set_prototype(ctx, -2);
    if (cache) {
        duk_dup(ctx, -1);
        duk_put_prop_index(ctx, -3, (duk_uint_t)nid);
        duk_remove(ctx, -2);
    } else {
        duk_pop(ctx);
    }
}

static void push_null_or_node(duk_context *ctx, int nid)
{
    if (nid >= 0 && nid < node_count)
        push_node(ctx, nid);
    else
        duk_push_null(ctx);
}

static int arg_str(duk_context *ctx, duk_idx_t idx, const char **out,
                   duk_size_t *outlen)
{
    *out = duk_safe_to_lstring(ctx, idx, outlen);
    return *out != 0;
}

static void js_log_line(const char *prefix, const char *msg)
{
    char line[360];
    unsigned long n = 0;
    unsigned long pl = jlen(prefix);
    for (unsigned long i = 0; i < pl && n + 1 < sizeof line; i++)
        line[n++] = prefix[i];
    for (unsigned long i = 0; msg[i] && n + 1 < sizeof line; i++) {
        char c = msg[i];
        if (c == '\n' || c == '\r')
            c = ' ';
        line[n++] = c;
    }
    line[n++] = '\n';
    wc_write(1, line, n);
}

/* Rebuild node attrs without the named attribute, then append a new one. */
static void node_del_attr(int nid, const char *name)
{
    if (nid < 0 || nid >= node_count)
        return;
    struct js_node *n = &nodes[nid];
    if (JSEQ(name, "id")) { n->id[0] = '\0'; dom_dirty = 1; return; }
    if (JSEQ(name, "class")) { n->cls[0] = '\0'; dom_dirty = 1; return; }
    char out[JS_ATTR_MAX];
    unsigned long o = 0;
    const char *p = jstr(nid);
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *st = p;
        while (*p && *p != ' ' && *p != '=') p++;
        unsigned long nl = (unsigned long)(p - st);
        if (*p == '=') {
            p++;
            if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p == '"') p++; }
            else while (*p && *p != ' ') p++;
        }
        const char *seg = st;
        unsigned long sl = (unsigned long)(p - st);
        if (nl == jlen(name) && jseq_ci_n(st, name, nl)) { dom_dirty = 1; continue; }
        if (o + sl + 2 < sizeof out) {
            out[o++] = ' ';
            for (unsigned long k = 0; k < sl; k++) out[o++] = seg[k];
        }
    }
    out[o] = '\0';
    jstr_set_n(nid, out, o, JS_ATTR_MAX);
}

static void node_set_attr(int nid, const char *name, const char *val)
{
    if (nid < 0 || nid >= node_count)
        return;
    struct js_node *n = &nodes[nid];
    if (JSEQ(name, "id")) {
        jcopy(n->id, sizeof n->id, val);
        dom_dirty = 1;
        return;
    }
    if (JSEQ(name, "class")) {
        jcopy(n->cls, sizeof n->cls, val);
        dom_dirty = 1;
        return;
    }
    char out[JS_ATTR_MAX];
    unsigned long o = 0;
    const char *s = jstr(nid);
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *st = s;
        while (*s && *s != ' ' && *s != '=') s++;
        unsigned long nl = (unsigned long)(s - st);
        const char *after = s;
        if (*s == '=') {
            s++;
            if (*s == '"') {
                s++;
                while (*s && *s != '"') s++;
                if (*s == '"') s++;
            } else {
                while (*s && *s != ' ') s++;
            }
        }
        if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
            s = after;
            if (*s == '=') {
                s++;
                if (*s == '"') {
                    s++;
                    while (*s && *s != '"') s++;
                    if (*s == '"') s++;
                } else {
                    while (*s && *s != ' ') s++;
                }
            }
            continue;
        }
        const char *seg = st;
        unsigned long sl = (unsigned long)(s - st);
        if (o + sl + 3 < sizeof out) {
            out[o++] = ' ';
            for (unsigned long k = 0; k < sl; k++) out[o++] = seg[k];
        }
    }
    unsigned long vl = jlen(val);
    unsigned long nl = jlen(name);
    if (o + nl + vl + 8 < sizeof out) {
        out[o++] = ' ';
        for (unsigned long k = 0; k < nl; k++) out[o++] = name[k];
        out[o++] = '=';
        out[o++] = '"';
        attr_escape_append(out, sizeof out, &o, val, vl);
        out[o++] = '"';
    }
    out[o] = '\0';
    jstr_set_n(nid, out, o, JS_ATTR_MAX);
    dom_dirty = 1;
}

static int node_get_attr(int nid, const char *name, char *out, unsigned long cap)
{
    if (nid < 0 || nid >= node_count)
        return 0;
    struct js_node *n = &nodes[nid];
    if (JSEQ(name, "id")) { jcopy(out, cap, n->id); return 1; }
    if (JSEQ(name, "class")) { jcopy(out, cap, n->cls); return 1; }
    const char *s = jstr(nid);
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *st = s;
        while (*s && *s != ' ' && *s != '=') s++;
        unsigned long nl = (unsigned long)(s - st);
        if (*s == '=') {
            s++;
            char q = 0;
            if (*s == '"' || *s == '\'') { q = *s++; }
            const char *vs = s;
            if (q) { while (*s && *s != q) s++; }
            else { while (*s && *s != ' ') s++; }
            unsigned long vl = (unsigned long)(s - vs);
            if (q && *s == q) s++;
            if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
                jcopy_n(out, cap, vs, vl);
                return 1;
            }
        } else {
            if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
                jcopy(out, cap, "");
                return 1;
            }
        }
    }
    return 0;
}

/* --- JS node methods and accessors -------------------------------------- */

static duk_ret_t js_get_textContent(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    static char buf[JS_SER_MAX];
    unsigned long l = 0;
    collect_text(nid, buf, sizeof buf, &l);
    duk_push_lstring(ctx, buf, (duk_size_t)l);
    return 1;
}

static duk_ret_t js_set_textContent(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (nid >= 0) {
        set_text_content(nid, s, (unsigned long)l);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_get_innerHTML(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    if (nodes[nid].type == JS_TEXT) {
        duk_push_string(ctx, jstr(nid));
        return 1;
    }
    ser_reset(ser_tmp, sizeof ser_tmp);
    serialize_children(nid);
    if (ser_len + 1 < ser_cap)
        ser_tmp[ser_len] = '\0';
    else if (ser_cap)
        ser_tmp[ser_cap - 1] = '\0';
    duk_push_string(ctx, ser_tmp);
    return 1;
}

static duk_ret_t js_set_innerHTML(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (nid >= 0) {
        clear_children(nid);
        parse_html(s, (unsigned long)l, nid);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_appendChild(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    if (parent >= 0 && child >= 0) {
        append_child_node(parent, child);
        dom_dirty = 1;
    }
    duk_dup(ctx, 0);
    return 1;
}

static duk_ret_t js_removeChild(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    if (parent >= 0 && child >= 0 && nodes[child].parent == parent) {
        detach_node(child);
        dom_dirty = 1;
    }
    duk_dup(ctx, 0);
    return 1;
}

static duk_ret_t js_node_remove(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0) {
        detach_node(nid);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_node_matches(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    int ok = nid >= 0 && selector_match(nid, sel, (unsigned long)l);
    duk_push_boolean(ctx, ok);
    return 1;
}

static duk_ret_t js_node_closest(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    while (nid >= 0) {
        if (nodes[nid].type == JS_ELEM && selector_match(nid, sel, (unsigned long)l)) {
            push_node(ctx, nid);
            return 1;
        }
        nid = nodes[nid].parent;
    }
    duk_push_null(ctx);
    return 1;
}

static void collect_tag(int root, const char *tag, int *ids, int max, int *count)
{
    if (root < 0 || root >= node_count) return;
    if (nodes[root].type == JS_ELEM) {
        if (!tag[0] || jseq_ci(tag, "*") || JSEQ(nodes[root].tag, tag)) {
            if (*count < max) ids[*count] = root;
            (*count)++;
        }
    }
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next)
        collect_tag(c, tag, ids, max, count);
}

static void collect_class(int root, const char *cls, int *ids, int max, int *count)
{
    if (root < 0 || root >= node_count) return;
    if (nodes[root].type == JS_ELEM && class_has(nodes[root].cls, cls, jlen(cls))) {
        if (*count < max) ids[*count] = root;
        (*count)++;
    }
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next)
        collect_class(c, cls, ids, max, count);
}

static duk_ret_t js_node_getElementsByTagName(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) nid = 0;
    duk_size_t l = 0;
    const char *tag = duk_safe_to_lstring(ctx, 0, &l);
    char low[JS_TAG_MAX];
    unsigned long n = l < sizeof low - 1 ? (unsigned long)l : sizeof low - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = tag[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        low[i] = c;
    }
    low[n] = '\0';
    int ids[128];
    int count = 0;
    collect_tag(nid, low, ids, 128, &count);
    duk_idx_t arr = duk_push_array(ctx);
    for (int i = 0; i < count && i < 128; i++) {
        push_node(ctx, ids[i]);
        duk_put_prop_index(ctx, arr, (duk_uint_t)i);
    }
    return 1;
}

static duk_ret_t js_node_getElementsByClassName(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) nid = 0;
    duk_size_t l = 0;
    const char *cls = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    int ids[128];
    int count = 0;
    collect_class(nid, cls, ids, 128, &count);
    duk_idx_t arr = duk_push_array(ctx);
    for (int i = 0; i < count && i < 128; i++) {
        push_node(ctx, ids[i]);
        duk_put_prop_index(ctx, arr, (duk_uint_t)i);
    }
    return 1;
}

static void insert_before_node(int parent, int child, int ref)
{
    if (parent < 0 || child < 0 || child == parent || child >= node_count) return;
    for (int p = parent; p >= 0; p = nodes[p].parent)
        if (p == child) return;
    detach_node(child);
    if (ref < 0 || ref >= node_count || nodes[ref].parent != parent) {
        append_child_node(parent, child);
        return;
    }
    struct js_node *c = &nodes[child];
    c->parent = parent;
    c->prev = nodes[ref].prev;
    c->next = ref;
    if (c->prev >= 0) nodes[c->prev].next = child;
    else nodes[parent].first = child;
    nodes[ref].prev = child;
    dom_dirty = 1;
}

static duk_ret_t js_node_insertBefore(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    int ref = -1;
    if (duk_get_top(ctx) > 1 && !duk_is_null_or_undefined(ctx, 1))
        ref = obj_nid(ctx, 1);
    if (parent >= 0 && child >= 0) {
        insert_before_node(parent, child, ref);
        dom_dirty = 1;
    }
    duk_dup(ctx, 0);
    return 1;
}

static duk_ret_t js_node_replaceChild(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    int old = obj_nid(ctx, 1);
    if (parent >= 0 && child >= 0 && old >= 0 && nodes[old].parent == parent) {
        int nxt = nodes[old].next;
        detach_node(old);
        insert_before_node(parent, child, nxt);
        dom_dirty = 1;
    }
    duk_dup(ctx, 1);
    return 1;
}

static duk_ret_t js_node_removeAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid < 0) return 0;
    if (JSEQ(name, "id")) { nodes[nid].id[0] = '\0'; dom_dirty = 1; return 0; }
    if (JSEQ(name, "class")) { nodes[nid].cls[0] = '\0'; dom_dirty = 1; return 0; }
    char out[JS_ATTR_MAX];
    unsigned long o = 0;
    const char *p = jstr(nid);
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *st = p;
        while (*p && *p != ' ' && *p != '=') p++;
        unsigned long nl = (unsigned long)(p - st);
        if (*p == '=') {
            p++;
            if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p == '"') p++; }
            else while (*p && *p != ' ') p++;
        }
        const char *seg = st;
        unsigned long sl = (unsigned long)(p - st);
        if (nl == jlen(name) && jseq_ci_n(st, name, nl)) { dom_dirty = 1; continue; }
        if (o + sl + 2 < sizeof out) {
            out[o++] = ' ';
            for (unsigned long k = 0; k < sl; k++) out[o++] = seg[k];
        }
    }
    out[o] = '\0';
    jstr_set_n(nid, out, o, JS_ATTR_MAX);
    return 0;
}

static duk_ret_t js_node_hasAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    char val[256];
    int has = nid >= 0 && node_get_attr(nid, name, val, sizeof val);
    duk_push_boolean(ctx, has);
    return 1;
}

static int clone_subtree(int src, int depth)
{
    if (src < 0 || src >= node_count || depth > 24) return -1;
    if (nodes[src].type == JS_TEXT) {
        int t = new_node(JS_TEXT, 0);
        if (t < 0) return -1;
        jstr_copy(t, src, JS_TEXT_MAX);
        return t;
    }
    int id = new_node(JS_ELEM, nodes[src].tag);
    if (id < 0) return -1;
    jcopy(nodes[id].id, sizeof nodes[id].id, nodes[src].id);
    jcopy(nodes[id].cls, sizeof nodes[id].cls, nodes[src].cls);
    jstr_copy(id, src, JS_ATTR_MAX);
    nodes[id].svg = nodes[src].svg;
    for (int c = nodes[src].first; c >= 0; c = nodes[c].next) {
        int cp = clone_subtree(c, depth + 1);
        if (cp >= 0) append_child_node(id, cp);
    }
    return id;
}

static duk_ret_t js_node_cloneNode(duk_context *ctx)
{
    int nid = this_nid(ctx);
    int deep = duk_get_top(ctx) > 0 ? duk_to_boolean(ctx, 0) : 0;
    int id = -1;
    if (nid >= 0) {
        if (deep) {
            id = clone_subtree(nid, 0);
        } else if (nodes[nid].type == JS_TEXT) {
            id = new_node(JS_TEXT, 0);
            if (id >= 0) jstr_copy(id, nid, JS_TEXT_MAX);
        } else {
            id = new_node(JS_ELEM, nodes[nid].tag);
            if (id >= 0) {
                jcopy(nodes[id].id, sizeof nodes[id].id, nodes[nid].id);
                jcopy(nodes[id].cls, sizeof nodes[id].cls, nodes[nid].cls);
                jstr_copy(id, nid, JS_ATTR_MAX);
                nodes[id].svg = nodes[nid].svg;
            }
        }
    }
    if (id >= 0) dom_dirty = 1;
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_node_getBoundingClientRect(duk_context *ctx)
{
    (void)ctx;
    duk_push_object(ctx);
    duk_push_number(ctx, 0); duk_put_prop_string(ctx, -2, "top");
    duk_push_number(ctx, 0); duk_put_prop_string(ctx, -2, "left");
    duk_push_number(ctx, 60); duk_put_prop_string(ctx, -2, "right");
    duk_push_number(ctx, 20); duk_put_prop_string(ctx, -2, "bottom");
    duk_push_number(ctx, 60); duk_put_prop_string(ctx, -2, "width");
    duk_push_number(ctx, 20); duk_put_prop_string(ctx, -2, "height");
    duk_push_number(ctx, 0); duk_put_prop_string(ctx, -2, "x");
    duk_push_number(ctx, 0); duk_put_prop_string(ctx, -2, "y");
    return 1;
}

static duk_ret_t js_node_click(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0) {
        duk_get_global_string(ctx, "__wc_fire_event");
        if (duk_is_function(ctx, -1)) {
            push_node(ctx, nid);
            duk_push_string(ctx, "click");
            duk_call(ctx, 2);
        }
        duk_pop(ctx);
    }
    return 0;
}

static duk_ret_t js_node_show(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0 && JSEQ(nodes[nid].tag, "dialog")) {
        node_set_attr(nid, "open", "");
        node_del_attr(nid, "data-wc-modal");
    }
    return 0;
}

static duk_ret_t js_node_showModal(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0 && JSEQ(nodes[nid].tag, "dialog")) {
        node_set_attr(nid, "open", "");
        node_set_attr(nid, "data-wc-modal", "1");
    }
    return 0;
}

static duk_ret_t js_node_close_dialog(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0 && JSEQ(nodes[nid].tag, "dialog")) {
        node_del_attr(nid, "open");
        node_del_attr(nid, "data-wc-modal");
    }
    return 0;
}

static duk_ret_t js_node_noop(duk_context *ctx)
{
    (void)ctx;
    return 0;
}

static duk_ret_t js_get_parentNode(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].parent : -1);
    return 1;
}

static duk_ret_t js_get_firstChild(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].first : -1);
    return 1;
}

static duk_ret_t js_get_lastChild(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].last : -1);
    return 1;
}

static duk_ret_t js_get_nextSibling(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].next : -1);
    return 1;
}

static duk_ret_t js_get_prevSibling(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].prev : -1);
    return 1;
}

static duk_ret_t js_get_childNodes(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_idx_t arr = duk_push_array(ctx);
    if (nid >= 0) {
        duk_uint_t i = 0;
        for (int c = nodes[nid].first; c >= 0; c = nodes[c].next) {
            push_node(ctx, c);
            duk_put_prop_index(ctx, arr, i++);
        }
    }
    return 1;
}

static duk_ret_t js_get_children(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_idx_t arr = duk_push_array(ctx);
    if (nid >= 0) {
        duk_uint_t i = 0;
        for (int c = nodes[nid].first; c >= 0; c = nodes[c].next) {
            if (nodes[c].type != JS_ELEM)
                continue;
            push_node(ctx, c);
            duk_put_prop_index(ctx, arr, i++);
        }
    }
    return 1;
}

static duk_ret_t js_get_tagName(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    if (nodes[nid].type == JS_TEXT) { duk_push_string(ctx, "#text"); return 1; }
    if (nodes[nid].type == JS_DOC) { duk_push_string(ctx, "#document"); return 1; }
    char up[JS_TAG_MAX];
    unsigned long l = jlen(nodes[nid].tag);
    for (unsigned long i = 0; i < l; i++) {
        char c = nodes[nid].tag[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        up[i] = c;
    }
    up[l] = '\0';
    duk_push_string(ctx, up);
    return 1;
}

static duk_ret_t js_get_nodeType(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_int(ctx, nid >= 0 ? nodes[nid].type : 0);
    return 1;
}

static duk_ret_t js_get_namespaceURI(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0 && nodes[nid].svg)
        duk_push_string(ctx, "http://www.w3.org/2000/svg");
    else
        duk_push_string(ctx, "http://www.w3.org/1999/xhtml");
    return 1;
}

/* Generic reflected attribute accessors used by the SVG/common attributes. */
static duk_ret_t js_attr_get_named(duk_context *ctx, const char *name)
{
    int nid = this_nid(ctx);
    char val[256];
    if (nid >= 0 && node_get_attr(nid, name, val, sizeof val))
        duk_push_string(ctx, val);
    else
        duk_push_string(ctx, "");
    return 1;
}

static duk_ret_t js_attr_set_named(duk_context *ctx, const char *name)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0)
        node_set_attr(nid, name, s);
    return 0;
}

#define SVG_ATTR_PROP(fn, attr) \
    static duk_ret_t js_get_##fn(duk_context *ctx) { return js_attr_get_named(ctx, attr); } \
    static duk_ret_t js_set_##fn(duk_context *ctx) { return js_attr_set_named(ctx, attr); }
SVG_ATTR_PROP(viewBox, "viewBox")
SVG_ATTR_PROP(width, "width")
SVG_ATTR_PROP(height, "height")
SVG_ATTR_PROP(x, "x")
SVG_ATTR_PROP(y, "y")
SVG_ATTR_PROP(x1, "x1")
SVG_ATTR_PROP(y1, "y1")
SVG_ATTR_PROP(x2, "x2")
SVG_ATTR_PROP(y2, "y2")
SVG_ATTR_PROP(cx, "cx")
SVG_ATTR_PROP(cy, "cy")
SVG_ATTR_PROP(r, "r")
SVG_ATTR_PROP(rx, "rx")
SVG_ATTR_PROP(ry, "ry")
SVG_ATTR_PROP(d, "d")
SVG_ATTR_PROP(fill, "fill")
SVG_ATTR_PROP(stroke, "stroke")
SVG_ATTR_PROP(strokeWidth, "stroke-width")
SVG_ATTR_PROP(href, "href")
SVG_ATTR_PROP(xmlns, "xmlns")
SVG_ATTR_PROP(transform, "transform")
SVG_ATTR_PROP(opacity, "opacity")
SVG_ATTR_PROP(points, "points")
SVG_ATTR_PROP(preserveAspectRatio, "preserveAspectRatio")

static duk_ret_t js_get_id(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_string(ctx, nid >= 0 ? nodes[nid].id : "");
    return 1;
}

static duk_ret_t js_set_id(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) {
        jcopy(nodes[nid].id, sizeof nodes[nid].id, s);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_get_className(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_string(ctx, nid >= 0 ? nodes[nid].cls : "");
    return 1;
}

static duk_ret_t js_set_className(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) {
        jcopy(nodes[nid].cls, sizeof nodes[nid].cls, s);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_setAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t nl = 0, vl = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &nl);
    const char *val = duk_safe_to_lstring(ctx, 1, &vl);
    (void)nl; (void)vl;
    if (nid >= 0)
        node_set_attr(nid, name, val);
    return 0;
}

static duk_ret_t js_getAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t nl = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &nl);
    (void)nl;
    char val[256];
    if (nid >= 0 && node_get_attr(nid, name, val, sizeof val))
        duk_push_string(ctx, val);
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_addEventListener(duk_context *ctx)
{
    (void)ctx;
    return 0;
}

static duk_ret_t js_get_style(duk_context *ctx)
{
    duk_push_object(ctx);
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "setProperty");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "getPropertyValue");
    duk_push_string(ctx, "");
    duk_put_prop_string(ctx, -2, "cssText");
    return 1;
}

static void class_add_str(int nid, const char *s)
{
    if (nid < 0 || s == 0 || s[0] == '\0') return;
    if (class_has(nodes[nid].cls, s, jlen(s))) return;
    unsigned long have = jlen(nodes[nid].cls);
    unsigned long sl = jlen(s);
    if (have + 1 + sl + 1 > sizeof nodes[nid].cls) return;
    if (have) nodes[nid].cls[have++] = ' ';
    for (unsigned long i = 0; i < sl; i++) nodes[nid].cls[have + i] = s[i];
    nodes[nid].cls[have + sl] = '\0';
    dom_dirty = 1;
}

static void class_remove_str(int nid, const char *s)
{
    if (nid < 0 || s == 0) return;
    unsigned long l = jlen(s);
    char out[JS_CLS_MAX];
    unsigned long o = 0;
    const char *c = nodes[nid].cls;
    int changed = 0;
    while (*c) {
        while (*c == ' ') c++;
        const char *st = c;
        while (*c && *c != ' ') c++;
        unsigned long wl = (unsigned long)(c - st);
        if (wl == 0) continue;
        if (wl == l && jseq_ci_n(st, s, wl)) { changed = 1; continue; }
        if (o + wl + 2 < sizeof out) {
            if (o) out[o++] = ' ';
            for (unsigned long k = 0; k < wl; k++) out[o++] = st[k];
        }
    }
    out[o] = '\0';
    if (changed) {
        jcopy(nodes[nid].cls, sizeof nodes[nid].cls, out);
        dom_dirty = 1;
    }
}

static duk_ret_t js_classList_add(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) class_add_str(nid, s);
    return 0;
}

static duk_ret_t js_classList_remove(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) class_remove_str(nid, s);
    return 0;
}

static duk_ret_t js_classList_contains(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    int has = nid >= 0 && class_has(nodes[nid].cls, s, (unsigned long)l);
    duk_push_boolean(ctx, has);
    return 1;
}

static duk_ret_t js_classList_toggle(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    int has = nid >= 0 && class_has(nodes[nid].cls, s, (unsigned long)l);
    int want;
    if (duk_get_top(ctx) > 1 && !duk_is_undefined(ctx, 1))
        want = duk_to_boolean(ctx, 1);
    else
        want = !has;
    if (nid >= 0) {
        if (want) class_add_str(nid, s);
        else class_remove_str(nid, s);
    }
    duk_push_boolean(ctx, want);
    return 1;
}

static duk_ret_t js_classList_item(duk_context *ctx)
{
    int nid = this_nid(ctx);
    int want = duk_get_int(ctx, 0);
    if (nid >= 0) {
        int idx = 0;
        const char *c = nodes[nid].cls;
        while (*c) {
            while (*c == ' ') c++;
            const char *st = c;
            while (*c && *c != ' ') c++;
            unsigned long wl = (unsigned long)(c - st);
            if (wl == 0) continue;
            if (idx == want) {
                duk_push_lstring(ctx, st, (duk_size_t)wl);
                return 1;
            }
            idx++;
        }
    }
    duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_classList_length(duk_context *ctx)
{
    int nid = this_nid(ctx);
    int count = 0;
    if (nid >= 0) {
        const char *c = nodes[nid].cls;
        while (*c) {
            while (*c == ' ') c++;
            const char *st = c;
            while (*c && *c != ' ') c++;
            if (c > st) count++;
        }
    }
    duk_push_int(ctx, count);
    return 1;
}

static duk_ret_t js_classList_replace(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t ol = 0, nl = 0;
    const char *o = duk_safe_to_lstring(ctx, 0, &ol);
    const char *n = duk_safe_to_lstring(ctx, 1, &nl);
    (void)ol; (void)nl;
    int ok = nid >= 0 && class_has(nodes[nid].cls, o, jlen(o));
    if (ok) {
        class_remove_str(nid, o);
        class_add_str(nid, n);
    }
    duk_push_boolean(ctx, ok);
    return 1;
}

static duk_ret_t js_classList_valueOf(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_string(ctx, nid >= 0 ? nodes[nid].cls : "");
    return 1;
}

static duk_ret_t js_get_classList(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_object(ctx);
    duk_push_int(ctx, nid);
    duk_put_prop_string(ctx, -2, "__nid");
    duk_push_c_function(ctx, js_classList_add, 1);
    duk_put_prop_string(ctx, -2, "add");
    duk_push_c_function(ctx, js_classList_remove, 1);
    duk_put_prop_string(ctx, -2, "remove");
    duk_push_c_function(ctx, js_classList_contains, 1);
    duk_put_prop_string(ctx, -2, "contains");
    duk_push_c_function(ctx, js_classList_toggle, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "toggle");
    duk_push_c_function(ctx, js_classList_item, 1);
    duk_put_prop_string(ctx, -2, "item");
    duk_push_c_function(ctx, js_classList_replace, 2);
    duk_put_prop_string(ctx, -2, "replace");
    duk_push_c_function(ctx, js_classList_valueOf, 0);
    duk_put_prop_string(ctx, -2, "toString");
    duk_push_c_function(ctx, js_classList_valueOf, 0);
    duk_put_prop_string(ctx, -2, "valueOf");
    duk_push_string(ctx, "length");
    duk_push_c_function(ctx, js_classList_length, 0);
    duk_def_prop(ctx, -3, DUK_DEFPROP_HAVE_GETTER | DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_SET_CONFIGURABLE);
    return 1;
}

/* --- document methods --------------------------------------------------- */

static duk_ret_t js_getElementById(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *id = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    for (int i = 0; i < node_count; i++) {
        if (nodes[i].type == JS_ELEM && jseq_ci(nodes[i].id, id) &&
            nodes[i].id[0]) {
            push_node(ctx, i);
            return 1;
        }
    }
    duk_push_null(ctx);
    return 1;
}

static int js_tag_is_svg(const char *t)
{
    static const char *names[] = {
        "svg", "g", "path", "circle", "ellipse", "rect", "line", "polyline",
        "polygon", "defs", "use", "symbol", "clippath", "mask", "pattern",
        "lineargradient", "radialgradient", "stop", "text", "tspan", "title",
        "desc", "marker", "animate", "view", "image", "switch", "foreignobject"
    };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        if (JSEQ(t, names[i])) return 1;
    return 0;
}

static duk_ret_t js_doc_createElement(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *tag = duk_safe_to_lstring(ctx, 0, &l);
    char low[JS_TAG_MAX];
    unsigned long n = l < sizeof low - 1 ? (unsigned long)l : sizeof low - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = tag[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        low[i] = c;
    }
    low[n] = '\0';
    int id = new_node(JS_ELEM, low);
    if (id >= 0 && js_tag_is_svg(low)) nodes[id].svg = 1;
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_doc_createElementNS(duk_context *ctx)
{
    duk_size_t nl = 0, tl = 0;
    const char *ns = duk_safe_to_lstring(ctx, 0, &nl);
    const char *tag = duk_safe_to_lstring(ctx, 1, &tl);
    (void)nl;
    /* Accept the standard SVG namespace and a null/undefined namespace with
     * a plain SVG tag name (common in lightweight SVG helpers). */
    int svg = 0;
    for (unsigned long i = 0; ns[i]; i++) {
        if ((ns[i] == 's' || ns[i] == 'S') &&
            (ns[i+1] == 'v' || ns[i+1] == 'V') &&
            (ns[i+2] == 'g' || ns[i+2] == 'G')) { svg = 1; break; }
    }
    if (tag[0] == 's' && tag[1] == 'v' && tag[2] == 'g' && tag[3] == ':') {
        tag += 4; tl -= 4;
    }
    if (tag[0] == 'x' && tag[1] == 'm' && tag[2] == 'l' && tag[3] == 'n' && tag[4] == 's' && tag[5] == ':') {
        tag += 6; tl -= 6;
    }
    char low[JS_TAG_MAX];
    unsigned long n = tl < sizeof low - 1 ? (unsigned long)tl : sizeof low - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = tag[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        low[i] = c;
    }
    low[n] = '\0';
    int id = new_node(JS_ELEM, low);
    if (!svg && js_tag_is_svg(low)) svg = 1;
    if (id >= 0 && svg) nodes[id].svg = 1;
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_doc_createTextNode(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    int id = new_node(JS_TEXT, 0);
    if (id >= 0)
        jstr_set_n(id, s, (unsigned long)l, JS_TEXT_MAX);
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_querySelector(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    int root = 0, include = 1;
    duk_push_this(ctx);
    if (duk_is_object(ctx, -1)) {
        int n = obj_nid(ctx, -1);
        if (n >= 0) { root = n; include = 0; }
    }
    duk_pop(ctx);
    int id = query_first(root, sel, include);
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_querySelectorAll(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    int root = 0, include = 1;
    int ids[64];
    int count = 0;
    query_collect(root, sel, include, ids, 64, &count);
    duk_idx_t arr = duk_push_array(ctx);
    for (int i = 0; i < count && i < 64; i++) {
        push_node(ctx, ids[i]);
        duk_put_prop_index(ctx, arr, (duk_uint_t)i);
    }
    return 1;
}

/* A script can document.write serialized data. A JSON-looking string is
 * data, not page text: keep it out of the visible document. */
static int looks_like_json_text(const char *s, unsigned long n)
{
    unsigned long i = 0;
    if (n >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB &&
        (unsigned char)s[2] == 0xBF)
        i = 3;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
        i++;
    if (i >= n || (s[i] != '{' && s[i] != '['))
        return 0;
    int quote = 0, colon = 0;
    for (unsigned long k = i; k < n; k++) {
        if (s[k] == '"') quote = 1;
        if (s[k] == ':') colon = 1;
    }
    /* Arrays of plain words still have quotes and commas; require an object
     * colon or a quoted array so ordinary prose in brackets stays visible. */
    return quote && (colon || s[i] == '[');
}

static duk_ret_t js_doc_write(duk_context *ctx)
{
    int top = duk_get_top(ctx);
    int target = body_id >= 0 ? body_id : 0;
    for (int i = 0; i < top; i++) {
        duk_size_t l = 0;
        const char *s = duk_safe_to_lstring(ctx, i, &l);
        if (looks_like_json_text(s, (unsigned long)l))
            continue;
        parse_html(s, (unsigned long)l, target);
    }
    dom_dirty = 1;
    return 0;
}

static duk_ret_t js_doc_writeln(duk_context *ctx)
{
    js_doc_write(ctx);
    parse_html("\n", 1, body_id >= 0 ? body_id : 0);
    return 0;
}

static duk_ret_t js_doc_get_body(duk_context *ctx)
{
    (void)ctx;
    push_null_or_node(ctx, body_id);
    return 1;
}
static duk_ret_t js_doc_get_head(duk_context *ctx)
{
    (void)ctx;
    push_null_or_node(ctx, head_id);
    return 1;
}
static duk_ret_t js_doc_get_documentElement(duk_context *ctx)
{
    (void)ctx;
    int root = html_id >= 0 ? html_id : 0;
    if (html_id < 0) {
        root = nodes[0].first;
        while (root >= 0 && nodes[root].type != JS_ELEM)
            root = nodes[root].next;
    }
    push_null_or_node(ctx, root);
    return 1;
}

static duk_ret_t js_doc_get_title(duk_context *ctx)
{
    (void)ctx;
    if (title_id < 0)
        title_id = find_tag(0, "title");
    if (title_id < 0) { duk_push_string(ctx, ""); return 1; }
    static char tbuf[256];
    unsigned long l = 0;
    collect_text(title_id, tbuf, sizeof tbuf, &l);
    duk_push_lstring(ctx, tbuf, (duk_size_t)l);
    return 1;
}

static duk_ret_t js_doc_set_title(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (title_id < 0)
        title_id = find_tag(0, "title");
    if (title_id < 0) {
        int parent = head_id >= 0 ? head_id : 0;
        title_id = new_node(JS_ELEM, "title");
        if (title_id >= 0)
            append_child_node(parent, title_id);
    }
    if (title_id >= 0)
        set_text_content(title_id, s, (unsigned long)l);
    title_dirty = 1;
    return 0;
}

/* document.title changed since the last poll: copy it into buf without
 * serializing the DOM (a serialized live DOM drops the page's stylesheets). */
int br_js_take_title(char *buf, int cap)
{
    if (!title_dirty) return 0;
    title_dirty = 0;
    if (!buf || cap <= 0) return 1;
    buf[0] = '\0';
    if (title_id < 0)
        title_id = find_tag(0, "title");
    if (title_id < 0) return 1;
    unsigned long l = 0;
    char tbuf[256];
    collect_text(title_id, tbuf, sizeof tbuf, &l);
    if (l >= (unsigned long)cap) l = (unsigned long)cap - 1;
    for (unsigned long i = 0; i < l; i++) buf[i] = tbuf[i];
    buf[l] = '\0';
    return 1;
}

/* --- console, alert, localStorage, fetch --------------------------------- */

static duk_ret_t js_console(duk_context *ctx)
{
    int top = duk_get_top(ctx);
    char msg[280];
    unsigned long n = 0;
    for (int i = 0; i < top; i++) {
        duk_size_t l = 0;
        const char *s = duk_safe_to_lstring(ctx, i, &l);
        if (i > 0 && n + 1 < sizeof msg) msg[n++] = ' ';
        for (unsigned long k = 0; k < (unsigned long)l && n + 1 < sizeof msg; k++)
            msg[n++] = s[k];
    }
    msg[n] = '\0';
    js_log_line("js: console ", msg);
    return 0;
}

static duk_ret_t js_alert(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    char msg[220];
    unsigned long n = l < sizeof msg - 1 ? (unsigned long)l : sizeof msg - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\n' || c == '\r') c = ' ';
        msg[i] = c;
    }
    msg[n] = '\0';
    js_log_line("js: alert ", msg);
    return 0;
}

static duk_ret_t js_timer_error(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    js_err_total++;
    js_log_line("js: erreur timer: ", s);
    return 0;
}

static duk_ret_t js_ls_get(duk_context *ctx)
{
    ls_load();
    duk_size_t l = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            duk_push_string(ctx, ls_vals[i]);
            return 1;
        }
    }
    duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_ls_set(duk_context *ctx)
{
    ls_load();
    duk_size_t kl = 0, vl = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &kl);
    const char *v = duk_safe_to_lstring(ctx, 1, &vl);
    (void)kl; (void)vl;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            jcopy(ls_vals[i], sizeof ls_vals[i], v);
            ls_save();
            return 0;
        }
    }
    if (ls_count < JS_LS_MAX) {
        jcopy(ls_keys[ls_count], sizeof ls_keys[0], k);
        jcopy(ls_vals[ls_count], sizeof ls_vals[0], v);
        ls_count++;
        ls_save();
    }
    return 0;
}

static duk_ret_t js_ls_remove(duk_context *ctx)
{
    ls_load();
    duk_size_t kl = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &kl);
    (void)kl;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            for (int j = i; j + 1 < ls_count; j++) {
                jcopy(ls_keys[j], sizeof ls_keys[0], ls_keys[j + 1]);
                jcopy(ls_vals[j], sizeof ls_vals[0], ls_vals[j + 1]);
            }
            ls_count--;
            ls_save();
            break;
        }
    }
    return 0;
}

static duk_ret_t js_ls_clear(duk_context *ctx)
{
    (void)ctx;
    ls_load();
    ls_count = 0;
    ls_save();
    return 0;
}

static duk_ret_t js_ls_key(duk_context *ctx)
{
    ls_load();
    int idx = (int)duk_get_int(ctx, 0);
    if (idx >= 0 && idx < ls_count)
        duk_push_string(ctx, ls_keys[idx]);
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_ls_length(duk_context *ctx)
{
    ls_load();
    duk_push_int(ctx, ls_count);
    return 1;
}

static int origin_host(const char *u, char *out, unsigned long cap,
                       char *scheme, unsigned long scap)
{
    unsigned long i = 0;
    while (u[i] && u[i] != ':' && i + 1 < scap) {
        scheme[i] = u[i];
        i++;
    }
    scheme[i] = '\0';
    if (!(u[i] == ':' && u[i + 1] == '/' && u[i + 2] == '/'))
        return 0;
    i += 3;
    unsigned long o = 0;
    while (u[i] && u[i] != '/' && u[i] != '?' && u[i] != '#' && o + 1 < cap)
        out[o++] = u[i++];
    out[o] = '\0';
    return o > 0;
}

/* Resolve `rel` against page URL. same_only refuses a different host (XHR and
 * fetch); script tags use same_only=0 like a browser loading external JS. */
static int resolve_url_mode(const char *rel, char *out, unsigned long cap,
                            int *secure_out, int same_only)
{
    char bscheme[12], bhost[96], rscheme[12], rhost[96];
    if (!origin_host(base_url, bhost, sizeof bhost, bscheme, sizeof bscheme))
        return 0;
    unsigned long rl = jlen(rel);
    if (rl == 0)
        return 0;
    if (jseq_ci_n(rel, "http://", 7) || jseq_ci_n(rel, "https://", 8)) {
        if (!origin_host(rel, rhost, sizeof rhost, rscheme, sizeof rscheme))
            return 0;
        if (same_only && !JSEQ(rhost, bhost))
            return 0;
        jcopy(out, cap, rel);
        *secure_out = jseq_ci_n(rscheme, "https", 5);
        return 1;
    }
    if (rel[0] == '/' && rel[1] == '/') {
        /* scheme-relative: same host required */
        char tmp[160];
        unsigned long bl = jlen(bscheme);
        if (bl + 1 + rl >= sizeof tmp)
            return 0;
        for (unsigned long i = 0; i < bl; i++) tmp[i] = bscheme[i];
        tmp[bl] = ':';
        for (unsigned long i = 0; i < rl; i++) tmp[bl + 1 + i] = rel[i];
        tmp[bl + 1 + rl] = '\0';
        if (!origin_host(tmp, rhost, sizeof rhost, rscheme, sizeof rscheme))
            return 0;
        if (same_only && !JSEQ(rhost, bhost))
            return 0;
        jcopy(out, cap, tmp);
        *secure_out = jseq_ci_n(rscheme, "https", 5);
        return 1;
    }
    unsigned long o = 0;
    unsigned long sl = jlen(bscheme);
    if (sl + 3 + jlen(bhost) + rl + 2 >= cap)
        return 0;
    for (unsigned long i = 0; i < sl; i++) out[o++] = bscheme[i];
    out[o++] = ':'; out[o++] = '/'; out[o++] = '/';
    for (const char *p = bhost; *p; p++) out[o++] = *p;
    if (rel[0] == '/') {
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    } else if (rel[0] == '?' || rel[0] == '#') {
        const char *bp = base_url + (jlen(base_url) - jlen(bhost) -
                                    (sl + 3));
        const char *path = bp;
        while (*path && *path != '?') path++;
        unsigned long pathlen = (unsigned long)(path - bp);
        if (pathlen == 0) out[o++] = '/';
        else for (unsigned long i = 0; i < pathlen; i++) out[o++] = bp[i];
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    } else {
        /* relative to the current directory */
        const char *p = base_url;
        const char *hostp = bhost;
        (void)hostp;
        while (*p && *p != ':') p++;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
        while (*p && *p != '/' && *p != '?' && *p != '#') p++;
        const char *dir_end = p;
        while (*dir_end && *dir_end != '?' && *dir_end != '#') dir_end++;
        const char *lastslash = 0;
        for (const char *q = p; q < dir_end; q++)
            if (*q == '/') lastslash = q;
        if (lastslash) {
            for (const char *q = p; q <= lastslash; q++) out[o++] = *q;
        } else {
            out[o++] = '/';
        }
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    }
    out[o] = '\0';
    *secure_out = jseq_ci_n(bscheme, "https", 5);
    return 1;
}

static int resolve_same_origin(const char *rel, char *out, unsigned long cap,
                               int *secure_out)
{
    return resolve_url_mode(rel, out, cap, secure_out, 1);
}

static void url_norm_dots(char *url)
{
    char *p = url;
    while (*p && *p != ':') p++;
    if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
    while (*p && *p != '/') p++;
    if (!*p) return;
    for (;;) {
        int changed = 0;
        for (char *q = p; *q; q++) {
            if (q[0] == '/' && q[1] == '.' && q[2] == '/') {
                for (char *r = q; ; r++) {
                    *r = r[2];
                    if (!*r) break;
                }
                changed = 1;
                break;
            }
            if (q[0] == '/' && q[1] == '.' && q[2] == '.' && q[3] == '/') {
                char *seg = q;
                while (seg > p && seg[-1] != '/') seg--;
                if (seg > p) {
                    for (char *r = seg; ; r++) {
                        *r = r[3];
                        if (!*r) break;
                    }
                    changed = 1;
                    break;
                }
            }
        }
        if (!changed) break;
    }
}

static int resolve_any_url(const char *rel, char *out, unsigned long cap,
                           int *secure_out)
{
    int r = resolve_url_mode(rel, out, cap, secure_out, 0);
    if (r) url_norm_dots(out);
    return r;
}

static int wait_idle(unsigned long max)
{
    unsigned long spins = 0;
    while (wc_net_busy() && spins < max) {
        wc_sched_yield();
        spins++;
    }
    return !wc_net_busy();
}

static unsigned long fetch_total_size;
static int fetch_too_big;

static int fetch_url_resolved(const char *method, const char *full,
                              int secure, const char *body,
                              char *out, unsigned long cap)
{
    fetch_total_size = 0;
    fetch_too_big = 0;
    if (!wait_idle(200000))
        return 0;
    long r;
    if (JSEQ(method, "POST"))
        r = wc_fetch_post(full, secure, body, jlen(body));
    else
        r = wc_fetch(full, secure);
    if (r < 0)
        return 0;
    if (!wait_idle(4000000))
        return 0;
    long fd = wc_open("/net/fetched");
    if (fd < 0)
        return 0;
    unsigned long n = 0;
    /* Read through a small stack buffer: the kernel refuses a syscall buffer
     * whose pages are not present yet, and out may be a demand-paged mmap
     * arena. Copying in user mode faults the pages in normally. */
    char chunk[4096];
    while (n + 1 < cap) {
        unsigned long room = cap - 1 - n;
        unsigned long want = room < sizeof chunk ? room : sizeof chunk;
        long got = wc_read(fd, chunk, want);
        if (got <= 0)
            break;
        for (long i = 0; i < got; i++)
            out[n + (unsigned long)i] = chunk[i];
        n += (unsigned long)got;
    }
    fetch_total_size = n;
    if (n + 1 >= cap) {
        char probe[256];
        long more = wc_read(fd, probe, sizeof probe);
        if (more > 0) {
            fetch_too_big = 1;
            fetch_total_size += (unsigned long)more;
            while ((more = wc_read(fd, probe, sizeof probe)) > 0)
                fetch_total_size += (unsigned long)more;
        }
    }
    wc_close(fd);
    out[n < cap ? n : cap - 1] = '\0';
    if (fetch_too_big)
        return 0;
    struct wc_net_status st;
    if (wc_net_status(&st) == 0 && st.http_code == 0 && !st.ok)
        return 0;
    return 1;
}

static int fetch_url_raw(const char *method, const char *url, const char *body,
                         char *out, unsigned long cap)
{
    char full[512];
    int secure = 0;
    if (!resolve_same_origin(url, full, sizeof full, &secure))
        return 0;
    return fetch_url_resolved(method, full, secure, body, out, cap);
}

static int fetch_url_any(const char *method, const char *url, const char *body,
                         char *out, unsigned long cap, char *full_out,
                         unsigned long full_cap, int *secure_out)
{
    char full[512];
    int secure = 0;
    if (!resolve_any_url(url, full, sizeof full, &secure))
        return 0;
    if (full_out && full_cap)
        jcopy(full_out, full_cap, full);
    if (secure_out)
        *secure_out = secure;
    return fetch_url_resolved(method, full, secure, body, out, cap);
}

static char js_nav_url[512];
static char js_push_url[512];

static duk_ret_t js_host_navigate(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *u = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    char full[512];
    int secure = 0;
    if (resolve_any_url(u, full, sizeof full, &secure))
        jcopy(js_nav_url, sizeof js_nav_url, full);
    return 0;
}

static duk_ret_t js_host_pushstate(duk_context *ctx)
{
    if (duk_get_top(ctx) > 2 && !duk_is_null_or_undefined(ctx, 2)) {
        duk_size_t l = 0;
        const char *u = duk_safe_to_lstring(ctx, 2, &l);
        (void)l;
        char full[512];
        int secure = 0;
        if (resolve_any_url(u, full, sizeof full, &secure)) {
            jcopy(js_push_url, sizeof js_push_url, full);
        }
    }
    return 0;
}

/* Synchronous dynamic <script src>: webpack chunk loaders (franceinfo and
 * many real sites) create a script element, set src, then append it to head
 * and wait for onload. Our JS runs synchronously, so appendChild calls this
 * helper: fetch the chunk, apply the modern-syntax transform, compile and run
 * it, then the prelude fires onload. */
static duk_ret_t js_load_script(duk_context *ctx)
{
    duk_size_t ul = 0;
    const char *url = duk_safe_to_lstring(ctx, 0, &ul);
    (void)ul;
    char full[512];
    int secure = 0;
    if (!url || !url[0] || !resolve_any_url(url, full, sizeof full, &secure)) {
        duk_push_boolean(ctx, 0);
        return 1;
    }
    if (!fetch_url_resolved("GET", full, secure, "", netbuf, JS_NET_MAX)) {
        duk_push_boolean(ctx, 0);
        return 1;
    }
    unsigned long len = fetch_total_size;
    if (len > JS_NET_MAX - 1) len = JS_NET_MAX - 1;
    if (len > 0 && netbuf[len] == '\0' && netbuf[len - 1] == '\0') len--;
    const char *code = netbuf;
    unsigned elen = (unsigned)len;
    unsigned xl = 0;
    if (xform_async(netbuf, elen, xform_buf, JS_XFORM_MAX, &xl)) {
        code = xform_buf;
        elen = xl;
    }
    unsigned long dl = wc_ticks() + JS_TIMEOUT_TICKS;
    wc_port_set_deadline(dl);
    duk_push_string(ctx, full);
    int rc = duk_pcompile_lstring_filename(ctx, DUK_COMPILE_EVAL, code, (duk_size_t)elen);
    if (rc == 0) rc = duk_pcall(ctx, 0);
    wc_port_set_deadline(0);
    if (rc != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        js_log_line("js: erreur script dynamique ", msg ? msg : "?");
        js_log_line("js: dynamique url ", full);
        duk_pop(ctx);
        duk_push_boolean(ctx, 0);
        return 1;
    }
    duk_pop(ctx);
    duk_push_boolean(ctx, 1);
    return 1;
}

static duk_ret_t js_host_fetch(duk_context *ctx)
{
    duk_size_t ml = 0, ul = 0, bl = 0;
    const char *method = duk_safe_to_lstring(ctx, 0, &ml);
    const char *url = duk_safe_to_lstring(ctx, 1, &ul);
    const char *body = "";
    if (duk_get_top(ctx) > 2 && !duk_is_null_or_undefined(ctx, 2))
        body = duk_safe_to_lstring(ctx, 2, &bl);
    (void)ml; (void)ul; (void)bl;
    char full[512];
    int secure = 0, cross = 0, ok = 0;
    if (resolve_any_url(url, full, sizeof full, &secure)) {
        char bhost[96], bscheme[12], rhost[96], rscheme[12];
        if (origin_host(base_url, bhost, sizeof bhost, bscheme, sizeof bscheme) &&
            origin_host(full, rhost, sizeof rhost, rscheme, sizeof rscheme) &&
            !JSEQ(rhost, bhost))
            cross = 1;
        /* Basic CORS: cross-origin http(s) requests are allowed and answered
         * as if the server sent Access-Control-Allow-Origin: *. */
        int method_ok = JSEQ(method, "GET") || JSEQ(method, "POST") ||
                        JSEQ(method, "HEAD") || JSEQ(method, "PUT") ||
                        JSEQ(method, "DELETE") || JSEQ(method, "OPTIONS");
        if (!cross || method_ok) {
            ok = fetch_url_resolved(method, full, secure, body, netbuf, JS_NET_MAX);
            if (ok && cross && !JSEQ(cors_last, full)) {
                jcopy(cors_last, sizeof cors_last, full);
                js_log_line("js: fetch cors ", full);
            }
        }
    }
    struct wc_net_status st;
    int status = 0;
    if (ok && wc_net_status(&st) == 0)
        status = st.http_code;
    duk_idx_t arr = duk_push_array(ctx);
    duk_push_int(ctx, status);
    duk_put_prop_index(ctx, arr, 0);
    duk_push_string(ctx, ok ? netbuf : "");
    duk_put_prop_index(ctx, arr, 1);
    duk_push_boolean(ctx, cross && ok ? 1 : 0);
    duk_put_prop_index(ctx, arr, 2);
    return 1;
}

/* --- environment prelude ------------------------------------------------ */

static void install_node_proto(duk_context *ctx)
{
    duk_push_object(ctx);
    duk_push_c_function(ctx, js_appendChild, 1);
    duk_put_prop_string(ctx, -2, "appendChild");
    duk_push_c_function(ctx, js_removeChild, 1);
    duk_put_prop_string(ctx, -2, "removeChild");
    duk_push_c_function(ctx, js_node_remove, 0);
    duk_put_prop_string(ctx, -2, "remove");
    duk_push_c_function(ctx, js_setAttribute, 2);
    duk_put_prop_string(ctx, -2, "setAttribute");
    duk_push_c_function(ctx, js_getAttribute, 1);
    duk_put_prop_string(ctx, -2, "getAttribute");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "addEventListener");
    duk_push_c_function(ctx, js_querySelector, 1);
    duk_put_prop_string(ctx, -2, "querySelector");
    duk_push_c_function(ctx, js_querySelectorAll, 1);
    duk_put_prop_string(ctx, -2, "querySelectorAll");
    duk_push_c_function(ctx, js_node_matches, 1);
    duk_put_prop_string(ctx, -2, "matches");
    duk_push_c_function(ctx, js_node_closest, 1);
    duk_put_prop_string(ctx, -2, "closest");
    duk_push_c_function(ctx, js_node_getElementsByTagName, 1);
    duk_put_prop_string(ctx, -2, "getElementsByTagName");
    duk_push_c_function(ctx, js_node_getElementsByClassName, 1);
    duk_put_prop_string(ctx, -2, "getElementsByClassName");
    duk_push_c_function(ctx, js_node_insertBefore, 2);
    duk_put_prop_string(ctx, -2, "insertBefore");
    duk_push_c_function(ctx, js_node_replaceChild, 2);
    duk_put_prop_string(ctx, -2, "replaceChild");
    duk_push_c_function(ctx, js_node_removeAttribute, 1);
    duk_put_prop_string(ctx, -2, "removeAttribute");
    duk_push_c_function(ctx, js_node_hasAttribute, 1);
    duk_put_prop_string(ctx, -2, "hasAttribute");
    duk_push_c_function(ctx, js_node_cloneNode, 1);
    duk_put_prop_string(ctx, -2, "cloneNode");
    duk_push_c_function(ctx, js_node_getBoundingClientRect, 0);
    duk_put_prop_string(ctx, -2, "getBoundingClientRect");
    duk_push_c_function(ctx, js_node_click, 0);
    duk_put_prop_string(ctx, -2, "click");
    duk_push_c_function(ctx, js_node_noop, 0);
    duk_put_prop_string(ctx, -2, "focus");
    duk_push_c_function(ctx, js_node_noop, 0);
    duk_put_prop_string(ctx, -2, "blur");
    duk_push_c_function(ctx, js_node_noop, 0);
    duk_put_prop_string(ctx, -2, "scrollIntoView");
    duk_push_c_function(ctx, js_node_showModal, 0);
    duk_put_prop_string(ctx, -2, "showModal");
    duk_push_c_function(ctx, js_node_show, 0);
    duk_put_prop_string(ctx, -2, "show");
    duk_push_c_function(ctx, js_node_close_dialog, 0);
    duk_put_prop_string(ctx, -2, "close");

    const struct { const char *name; duk_c_function get; duk_c_function set; } props[] = {
        {"textContent", js_get_textContent, js_set_textContent},
        {"innerText", js_get_textContent, js_set_textContent},
        {"innerHTML", js_get_innerHTML, js_set_innerHTML},
        {"tagName", js_get_tagName, 0},
        {"nodeName", js_get_tagName, 0},
        {"nodeType", js_get_nodeType, 0},
        {"namespaceURI", js_get_namespaceURI, 0},
        {"viewBox", js_get_viewBox, js_set_viewBox},
        {"width", js_get_width, js_set_width},
        {"height", js_get_height, js_set_height},
        {"x", js_get_x, js_set_x},
        {"y", js_get_y, js_set_y},
        {"x1", js_get_x1, js_set_x1},
        {"y1", js_get_y1, js_set_y1},
        {"x2", js_get_x2, js_set_x2},
        {"y2", js_get_y2, js_set_y2},
        {"cx", js_get_cx, js_set_cx},
        {"cy", js_get_cy, js_set_cy},
        {"r", js_get_r, js_set_r},
        {"rx", js_get_rx, js_set_rx},
        {"ry", js_get_ry, js_set_ry},
        {"d", js_get_d, js_set_d},
        {"fill", js_get_fill, js_set_fill},
        {"stroke", js_get_stroke, js_set_stroke},
        {"strokeWidth", js_get_strokeWidth, js_set_strokeWidth},
        {"href", js_get_href, js_set_href},
        {"xmlns", js_get_xmlns, js_set_xmlns},
        {"transform", js_get_transform, js_set_transform},
        {"opacity", js_get_opacity, js_set_opacity},
        {"points", js_get_points, js_set_points},
        {"preserveAspectRatio", js_get_preserveAspectRatio, js_set_preserveAspectRatio},
        {"id", js_get_id, js_set_id},
        {"className", js_get_className, js_set_className},
        {"parentNode", js_get_parentNode, 0},
        {"firstChild", js_get_firstChild, 0},
        {"lastChild", js_get_lastChild, 0},
        {"nextSibling", js_get_nextSibling, 0},
        {"previousSibling", js_get_prevSibling, 0},
        {"childNodes", js_get_childNodes, 0},
        {"children", js_get_children, 0},
        {"style", js_get_style, 0},
        {"classList", js_get_classList, 0},
    };
    duk_idx_t proto_idx = duk_get_top(ctx) - 1;
    for (unsigned long i = 0; i < sizeof props / sizeof props[0]; i++) {
        duk_push_string(ctx, props[i].name);
        duk_push_c_function(ctx, props[i].get, 0);
        if (props[i].set)
            duk_push_c_function(ctx, props[i].set, 1);
        duk_uint_t flags = DUK_DEFPROP_HAVE_GETTER |
                           DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_SET_CONFIGURABLE;
        if (props[i].set)
            flags |= DUK_DEFPROP_HAVE_SETTER;
        duk_def_prop(ctx, proto_idx, flags);
    }
    duk_put_global_string(ctx, "__wc_node_proto");
}

static void install_globals(duk_context *ctx)
{
    install_node_proto(ctx);

    duk_push_object(ctx);
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "log");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "warn");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "error");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "info");
    duk_put_global_string(ctx, "console");

    duk_push_c_function(ctx, js_alert, 1);
    duk_put_global_string(ctx, "alert");

    duk_push_c_function(ctx, js_host_fetch, DUK_VARARGS);
    duk_put_global_string(ctx, "__wc_fetch");
    duk_push_c_function(ctx, js_load_script, 1);
    duk_put_global_string(ctx, "__wc_load_script");
    duk_push_c_function(ctx, js_canvas_create, 4);
    duk_put_global_string(ctx, "__wc_canvas_create");
    duk_push_c_function(ctx, js_canvas_fill, 6);
    duk_put_global_string(ctx, "__wc_canvas_fill");
    duk_push_c_function(ctx, js_canvas_clear, 5);
    duk_put_global_string(ctx, "__wc_canvas_clear");
    duk_push_c_function(ctx, js_canvas_line, 7);
    duk_put_global_string(ctx, "__wc_canvas_line");
    duk_push_c_function(ctx, js_canvas_circle, 7);
    duk_put_global_string(ctx, "__wc_canvas_circle");
    duk_push_c_function(ctx, js_canvas_poly, 6);
    duk_put_global_string(ctx, "__wc_canvas_poly");
    duk_push_c_function(ctx, js_canvas_text, 6);
    duk_put_global_string(ctx, "__wc_canvas_text");
    duk_push_c_function(ctx, js_canvas_grad, 8);
    duk_put_global_string(ctx, "__wc_canvas_grad");
    duk_push_c_function(ctx, js_timer_error, 1);
    duk_put_global_string(ctx, "__wc_timer_error");
    duk_push_c_function(ctx, js_ls_get, 1);
    duk_put_global_string(ctx, "__wc_ls_get");
    duk_push_c_function(ctx, js_ls_set, 2);
    duk_put_global_string(ctx, "__wc_ls_set");
    duk_push_c_function(ctx, js_ls_remove, 1);
    duk_put_global_string(ctx, "__wc_ls_remove");
    duk_push_c_function(ctx, js_ls_clear, 0);
    duk_put_global_string(ctx, "__wc_ls_clear");
    duk_push_c_function(ctx, js_ls_key, 1);
    duk_put_global_string(ctx, "__wc_ls_key");
    duk_push_c_function(ctx, js_ls_length, 0);
    duk_put_global_string(ctx, "__wc_ls_length");
    duk_push_c_function(ctx, js_host_navigate, 1);
    duk_put_global_string(ctx, "__wc_navigate");
    duk_push_c_function(ctx, js_host_pushstate, 3);
    duk_put_global_string(ctx, "__wc_pushstate");

    duk_push_object(ctx);
    duk_push_c_function(ctx, js_getElementById, 1);
    duk_put_prop_string(ctx, -2, "getElementById");
    duk_push_c_function(ctx, js_doc_createElement, 1);
    duk_put_prop_string(ctx, -2, "createElement");
    duk_push_c_function(ctx, js_doc_createElementNS, 2);
    duk_put_prop_string(ctx, -2, "createElementNS");
    duk_push_c_function(ctx, js_doc_createTextNode, 1);
    duk_put_prop_string(ctx, -2, "createTextNode");
    duk_push_c_function(ctx, js_querySelector, 1);
    duk_put_prop_string(ctx, -2, "querySelector");
    duk_push_c_function(ctx, js_querySelectorAll, 1);
    duk_put_prop_string(ctx, -2, "querySelectorAll");
    duk_push_c_function(ctx, js_doc_write, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "write");
    duk_push_c_function(ctx, js_doc_writeln, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "writeln");
    duk_push_c_function(ctx, js_node_getElementsByTagName, 1);
    duk_put_prop_string(ctx, -2, "getElementsByTagName");
    duk_push_c_function(ctx, js_node_getElementsByClassName, 1);
    duk_put_prop_string(ctx, -2, "getElementsByClassName");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "removeEventListener");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "dispatchEvent");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "addEventListener");
    const struct { const char *name; duk_c_function get; duk_c_function set; } dprops[] = {
        {"body", js_doc_get_body, 0},
        {"head", js_doc_get_head, 0},
        {"documentElement", js_doc_get_documentElement, 0},
        {"title", js_doc_get_title, js_doc_set_title},
    };
    duk_idx_t doc_idx = duk_get_top(ctx) - 1;
    for (unsigned long i = 0; i < sizeof dprops / sizeof dprops[0]; i++) {
        duk_push_string(ctx, dprops[i].name);
        duk_push_c_function(ctx, dprops[i].get, 0);
        duk_uint_t flags = DUK_DEFPROP_HAVE_GETTER |
                           DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_SET_CONFIGURABLE;
        if (dprops[i].set) {
            duk_push_c_function(ctx, dprops[i].set, 1);
            flags |= DUK_DEFPROP_HAVE_SETTER;
        }
        duk_def_prop(ctx, doc_idx, flags);
    }
    duk_push_string(ctx, "complete");
    duk_put_prop_string(ctx, -2, "readyState");
    duk_put_global_string(ctx, "document");

    /* window === globalThis; location/navigator/screen minimal stubs. */
    duk_push_global_object(ctx);
    duk_put_global_string(ctx, "window");
    duk_push_global_object(ctx);
    duk_put_global_string(ctx, "self");

    duk_push_object(ctx);
    duk_push_string(ctx, base_url ? base_url : "");
    duk_put_prop_string(ctx, -2, "href");
    {
        char host[96], scheme[12];
        origin_host(base_url ? base_url : "", host, sizeof host, scheme, sizeof scheme);
        if (!host[0]) { jcopy(host, sizeof host, "localhost"); jcopy(scheme, sizeof scheme, "http"); }
        char origin[128];
        jcopy(origin, sizeof origin, scheme);
        jcopy(origin + jlen(origin), sizeof origin - jlen(origin), "://");
        jcopy(origin + jlen(origin), sizeof origin - jlen(origin), host);
        duk_push_string(ctx, scheme);
        duk_put_prop_string(ctx, -2, "protocol");
        duk_push_string(ctx, host);
        duk_put_prop_string(ctx, -2, "host");
        duk_push_string(ctx, host);
        duk_put_prop_string(ctx, -2, "hostname");
        duk_push_string(ctx, origin);
        duk_put_prop_string(ctx, -2, "origin");
        const char *p = base_url ? base_url : "";
        while (*p && *p != ':') p++;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
        while (*p && *p != '/' && *p != '?' && *p != '#') p++;
        char path[128];
        unsigned long pn = 0;
        if (*p == '/') {
            while (*p && *p != '?' && *p != '#' && pn + 1 < sizeof path)
                path[pn++] = *p++;
        } else {
            path[pn++] = '/';
        }
        path[pn] = '\0';
        duk_push_string(ctx, path);
        duk_put_prop_string(ctx, -2, "pathname");
        duk_push_string(ctx, "");
        duk_put_prop_string(ctx, -2, "search");
        duk_push_string(ctx, "");
        duk_put_prop_string(ctx, -2, "hash");
        duk_push_string(ctx, base_url ? base_url : "");
        duk_put_prop_string(ctx, -2, "href");
    }
    duk_push_c_function(ctx, js_host_navigate, 1);
    duk_put_prop_string(ctx, -2, "assign");
    duk_push_c_function(ctx, js_host_navigate, 1);
    duk_put_prop_string(ctx, -2, "replace");
    duk_push_c_function(ctx, js_host_navigate, 0);
    duk_put_prop_string(ctx, -2, "reload");
    duk_put_global_string(ctx, "location");

    duk_push_object(ctx);
    duk_push_string(ctx, "Mozilla/5.0 (WindClone; x86_64)");
    duk_put_prop_string(ctx, -2, "userAgent");
    duk_push_boolean(ctx, 1);
    duk_put_prop_string(ctx, -2, "onLine");
    duk_push_boolean(ctx, 1);
    duk_put_prop_string(ctx, -2, "cookieEnabled");
    duk_push_string(ctx, "WindClone");
    duk_put_prop_string(ctx, -2, "vendor");
    duk_push_int(ctx, 4);
    duk_put_prop_string(ctx, -2, "hardwareConcurrency");
    duk_push_object(ctx);
    duk_push_string(ctx, "fr");
    duk_put_prop_index(ctx, -2, 0);
    duk_push_string(ctx, "fr-FR");
    duk_put_prop_index(ctx, -2, 1);
    duk_put_prop_string(ctx, -2, "languages");
    duk_push_string(ctx, "fr");
    duk_put_prop_string(ctx, -2, "language");
    duk_put_global_string(ctx, "navigator");

    duk_push_object(ctx);
    duk_push_int(ctx, 60);
    duk_put_prop_string(ctx, -2, "width");
    duk_push_int(ctx, 20);
    duk_put_prop_string(ctx, -2, "height");
    duk_put_global_string(ctx, "screen");
}

/* --- script runner ------------------------------------------------------ */

static void log_js_error(int idx, const char *msg, const char *src, int line)
{
    js_err_total++;
    char linebuf[640];
    unsigned long n = 0;
    char num[16];
    unsigned long k = 0;
    if (idx == 0) num[k++] = '0';
    while (idx > 0 && k < sizeof num) { num[k++] = (char)('0' + idx % 10); idx /= 10; }
    const char *p = "js: erreur script ";
    for (unsigned long i = 0; p[i] && n + 1 < sizeof linebuf; i++) linebuf[n++] = p[i];
    while (k > 0 && n + 1 < sizeof linebuf) linebuf[n++] = num[--k];
    if (n + 2 < sizeof linebuf) { linebuf[n++] = ':'; linebuf[n++] = ' '; }
    for (unsigned long i = 0; msg && msg[i] && n + 1 < sizeof linebuf; i++) {
        char c = msg[i];
        if (c == '\n' || c == '\r') c = ' ';
        linebuf[n++] = c;
    }
    if (n + 3 < sizeof linebuf) { linebuf[n++] = ' '; linebuf[n++] = '['; }
    for (unsigned long i = 0; src && src[i] && n + 1 < sizeof linebuf; i++)
        linebuf[n++] = src[i];
    if (n + 1 < sizeof linebuf) linebuf[n++] = ':';
    char ln[16]; int lk = 0;
    int v = line;
    if (v <= 0) ln[lk++] = '0';
    while (v > 0 && lk < 15) { ln[lk++] = (char)('0' + v % 10); v /= 10; }
    while (lk > 0 && n + 1 < sizeof linebuf) linebuf[n++] = ln[--lk];
    if (n + 2 < sizeof linebuf) { linebuf[n++] = ']'; linebuf[n++] = '\n'; }
    wc_write(1, linebuf, n);
}

static unsigned long append_ul(char *b, unsigned long p, unsigned long v)
{
    char rev[24]; int k = 0;
    if (v == 0) rev[k++] = '0';
    while (v > 0) { rev[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[p++] = rev[--k];
    return p;
}

static void log_script_skip(int idx, const char *what, unsigned long size,
                            const char *limit, const char *src, int line)
{
    char msg[640]; unsigned long p = 0;
    for (unsigned long i = 0; what[i] && p + 1 < sizeof msg; i++) msg[p++] = what[i];
    const char *t = " taille=";
    for (unsigned long i = 0; t[i] && p + 1 < sizeof msg; i++) msg[p++] = t[i];
    p = append_ul(msg, p, size);
    t = " bytes (limite ";
    for (unsigned long i = 0; t[i] && p + 1 < sizeof msg; i++) msg[p++] = t[i];
    for (unsigned long i = 0; limit[i] && p + 1 < sizeof msg; i++) msg[p++] = limit[i];
    t = ")";
    for (unsigned long i = 0; t[i] && p + 1 < sizeof msg; i++) msg[p++] = t[i];
    msg[p] = '\0';
    log_js_error(idx, msg, src, line);
}

static int has_word(const char *s, unsigned n, const char *w)
{
    unsigned wl = (unsigned)jlen(w);
    if (wl == 0 || n < wl) return 0;
    for (unsigned i = 0; i + wl <= n; i++) {
        int ok = 1;
        for (unsigned k = 0; k < wl; k++)
            if (s[i + k] != w[k]) { ok = 0; break; }
        if (!ok) continue;
        int before = (i == 0) || !((s[i-1] >= 'a' && s[i-1] <= 'z') ||
                                   (s[i-1] >= 'A' && s[i-1] <= 'Z') ||
                                   (s[i-1] >= '0' && s[i-1] <= '9') ||
                                   s[i-1] == '_' || s[i-1] == '$');
        unsigned e = i + wl;
        int after = (e >= n) || !((s[e] >= 'a' && s[e] <= 'z') ||
                                  (s[e] >= 'A' && s[e] <= 'Z') ||
                                  (s[e] >= '0' && s[e] <= '9') ||
                                  s[e] == '_' || s[e] == '$');
        if (before && after) return 1;
    }
    return 0;
}

/* Validate one UTF-8 sequence at s[i] (i < n). Returns its length, or 0 if
 * invalid (overlong, surrogate, out of range, truncated). */
static int utf8_seq_len(const char *s, unsigned n, unsigned i)
{
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c <= 0xDF) {
        if (i + 1 < n && ((unsigned char)s[i + 1] & 0xC0) == 0x80) return 2;
        return 0;
    }
    if (c >= 0xE0 && c <= 0xEF) {
        if (i + 2 >= n) return 0;
        unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
        if ((a & 0xC0) != 0x80 || (b & 0xC0) != 0x80) return 0;
        unsigned cp = ((unsigned)(c & 15) << 12) | ((unsigned)(a & 63) << 6) | (b & 63);
        if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if (i + 3 >= n) return 0;
        unsigned char a = (unsigned char)s[i + 1], b = (unsigned char)s[i + 2];
        unsigned char d = (unsigned char)s[i + 3];
        if ((a & 0xC0) != 0x80 || (b & 0xC0) != 0x80 || (d & 0xC0) != 0x80) return 0;
        unsigned cp = ((unsigned)(c & 7) << 18) | ((unsigned)(a & 63) << 12) |
                      ((unsigned)(b & 63) << 6) | (d & 63);
        if (cp < 0x10000 || cp > 0x10FFFF) return 0;
        return 4;
    }
    return 0;
}

#include "js_modern.h"

static int mod_is_relative(const char *s)
{
    if (!s || !s[0]) return 0;
    if (s[0] == '/') return 1;
    if (s[0] == '.' && (s[1] == '/' || (s[1] == '.' && s[2] == '/'))) return 1;
    if (jseq_ci_n(s, "http://", 7) || jseq_ci_n(s, "https://", 8)) return 1;
    return 0;
}

static unsigned long mod_copy(char *out, unsigned long o, unsigned long cap,
                              const char *src, unsigned long n)
{
    for (unsigned long i = 0; i < n && o + 1 < cap; i++) {
        if (src[i] == '\n') out[o++] = '\n';
    }
    return o;
}

static int mod_add_import(const char *spec);
static int eval_script(const char *code, unsigned len, int idx,
                       unsigned long deadline_page, const char *src_name,
                       int line_base);

/* Remove ES module import/export syntax while preserving line breaks.
 * Relative/absolute import specifiers are collected when collect != 0. */
static unsigned long module_strip(const char *in, unsigned long len, char *out,
                                  unsigned long cap, int collect)
{
    unsigned long o = 0, i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\'' || c == '`') {
            char q = (char)c;
            if (o + 1 >= cap) break;
            out[o++] = in[i++];
            while (i < len) {
                char d = in[i];
                if (o + 1 >= cap) break;
                out[o++] = d;
                i++;
                if (d == '\\' && i < len) {
                    if (o + 1 >= cap) break;
                    out[o++] = in[i++];
                    continue;
                }
                if (d == q) break;
            }
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '/') {
            while (i < len && in[i] != '\n') {
                if (o + 1 >= cap) break;
                out[o++] = in[i++];
            }
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '*') {
            if (o + 2 >= cap) break;
            out[o++] = in[i++]; out[o++] = in[i++];
            while (i < len) {
                if (o + 1 >= cap) break;
                out[o++] = in[i++];
                if (i >= 2 && out[o - 2] == '*' && out[o - 1] == '/') break;
            }
            continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$') {
            unsigned long st = i;
            while (i < len && ((in[i] >= 'a' && in[i] <= 'z') ||
                               (in[i] >= 'A' && in[i] <= 'Z') ||
                               (in[i] >= '0' && in[i] <= '9') ||
                               in[i] == '_' || in[i] == '$'))
                i++;
            unsigned long wl = i - st;
            int is_import = (wl == 6 && in[st] == 'i' && in[st+1] == 'm' &&
                             in[st+2] == 'p' && in[st+3] == 'o' && in[st+4] == 'r' &&
                             in[st+5] == 't');
            int is_export = (wl == 6 && in[st] == 'e' && in[st+1] == 'x' &&
                             in[st+2] == 'p' && in[st+3] == 'o' && in[st+4] == 'r' &&
                             in[st+5] == 't');
            if (is_import) {
                unsigned long p = i;
                while (p < len && (in[p] == ' ' || in[p] == '\t' || in[p] == '\r' ||
                                   in[p] == '\n')) p++;
                if (p < len && (in[p] == '(' || in[p] == '.')) {
                    for (unsigned long z = st; z < i && o + 1 < cap; z++) out[o++] = in[z];
                    continue;
                }
                char spec[256]; unsigned long sl = 0;
                int have = 0;
                unsigned long q = p;
                int depth = 0;
                while (q < len) {
                    char d = in[q];
                    if (d == '"' || d == '\'') {
                        char qq = d; q++;
                        sl = 0;
                        while (q < len && in[q] != qq) {
                            if (sl + 1 < sizeof spec) spec[sl++] = in[q];
                            q++;
                        }
                        if (q < len && in[q] == qq) q++;
                        spec[sl] = '\0';
                        have = 1;
                        break;
                    }
                    if (d == '{' || d == '(' || d == '[') depth++;
                    else if ((d == '}' || d == ')' || d == ']') && depth > 0) depth--;
                    if ((d == ';' || d == '\n') && depth == 0) break;
                    q++;
                }
                if (!have) {
                    for (unsigned long z = st; z < i && o + 1 < cap; z++) out[o++] = in[z];
                    continue;
                }
                unsigned long e = q;
                depth = 0;
                while (e < len) {
                    char d = in[e];
                    if (d == '"' || d == '\'') {
                        char qq = d; e++;
                        while (e < len && in[e] != qq) {
                            if (in[e] == '\\' && e + 1 < len) e++;
                            e++;
                        }
                        if (e < len) e++;
                        continue;
                    }
                    if (d == '{' || d == '(' || d == '[') depth++;
                    else if ((d == '}' || d == ')' || d == ']') && depth > 0) depth--;
                    if ((d == ';' || d == '\n') && depth == 0) { if (d == ';') e++; break; }
                    e++;
                }
                if (collect && mod_is_relative(spec))
                    mod_add_import(spec);
                if (o + 1 < cap) out[o++] = ';';
                o = mod_copy(out, o, cap, in + st, e - st);
                i = e;
                continue;
            }
            if (is_export) {
                unsigned long p = i;
                while (p < len && (in[p] == ' ' || in[p] == '\t' || in[p] == '\r' ||
                                   in[p] == '\n')) p++;
                if (p + 1 < len && in[p] == '{') {
                    unsigned long q = p + 1; int depth = 1;
                    while (q < len && depth > 0) {
                        char d = in[q];
                        if (d == '"' || d == '\'') {
                            char qq = d; q++;
                            while (q < len && in[q] != qq) {
                                if (in[q] == '\\' && q + 1 < len) q++;
                                q++;
                            }
                            if (q < len) q++;
                            continue;
                        }
                        if (d == '{') depth++;
                        else if (d == '}') depth--;
                        q++;
                    }
                    char spec[256]; spec[0] = '\0';
                    unsigned long e = q;
                    while (e < len && (in[e] == ' ' || in[e] == '\t' || in[e] == '\r')) e++;
                    if (e + 4 <= len && in[e] == 'f' && in[e+1] == 'r' && in[e+2] == 'o' && in[e+3] == 'm') {
                        e += 4;
                        while (e < len && (in[e] == ' ' || in[e] == '\t')) e++;
                        if (e < len && (in[e] == '"' || in[e] == '\'')) {
                            char qq = in[e++]; unsigned long sl = 0;
                            while (e < len && in[e] != qq) {
                                if (sl + 1 < sizeof spec) spec[sl++] = in[e];
                                e++;
                            }
                            if (e < len) e++;
                            spec[sl] = '\0';
                        }
                    }
                    while (e < len && in[e] != ';' && in[e] != '\n') e++;
                    if (e < len && in[e] == ';') e++;
                    if (collect && mod_is_relative(spec))
                        mod_add_import(spec);
                    if (o + 1 < cap) out[o++] = ';';
                    o = mod_copy(out, o, cap, in + st, e - st);
                    i = e;
                    continue;
                }
                if (p + 1 < len && in[p] == '*') {
                    unsigned long e = p;
                    char spec[256]; spec[0] = '\0';
                    while (e < len && in[e] != ';' && in[e] != '\n') {
                        if (in[e] == '"' || in[e] == '\'') {
                            char qq = in[e++]; unsigned long sl = 0;
                            while (e < len && in[e] != qq) {
                                if (sl + 1 < sizeof spec) spec[sl++] = in[e];
                                e++;
                            }
                            if (e < len) e++;
                            spec[sl] = '\0';
                            break;
                        }
                        e++;
                    }
                    while (e < len && in[e] != ';' && in[e] != '\n') e++;
                    if (e < len && in[e] == ';') e++;
                    if (collect && mod_is_relative(spec))
                        mod_add_import(spec);
                    if (o + 1 < cap) out[o++] = ';';
                    o = mod_copy(out, o, cap, in + st, e - st);
                    i = e;
                    continue;
                }
                if (p + 7 <= len && in[p] == 'd' && in[p+1] == 'e' && in[p+2] == 'f' &&
                    in[p+3] == 'a' && in[p+4] == 'u' && in[p+5] == 'l' && in[p+6] == 't') {
                    p += 7;
                    while (p < len && (in[p] == ' ' || in[p] == '\t' || in[p] == '\r' ||
                                       in[p] == '\n')) p++;
                    i = p;
                    continue;
                }
                i = p;
                continue;
            }
            for (unsigned long z = st; z < i && o + 1 < cap; z++) out[o++] = in[z];
            continue;
        }
        if (o + 1 >= cap) break;
        out[o++] = in[i++];
    }
    if (o < cap) out[o] = '\0';
    else out[cap - 1] = '\0';
    return o;
}

static char mod_imports[MOD_IMPORT_MAX][MOD_URL_MAX];
static int mod_import_count;
static char mod_visited[MOD_VISIT_MAX][MOD_URL_MAX];
static int mod_visited_count;

static int mod_add_import(const char *spec)
{
    if (!spec || !spec[0] || mod_import_count >= MOD_IMPORT_MAX) return 0;
    jcopy(mod_imports[mod_import_count], MOD_URL_MAX, spec);
    mod_import_count++;
    return 1;
}

static int mod_visited_add(const char *url)
{
    if (!url || !url[0]) return 0;
    char u[MOD_URL_MAX];
    jcopy(u, sizeof u, url);
    for (int i = 0; i < mod_visited_count; i++)
        if (jseq_ci(mod_visited[i], u)) return 0;
    if (mod_visited_count >= MOD_VISIT_MAX) return 0;
    jcopy(mod_visited[mod_visited_count++], MOD_URL_MAX, u);
    return 1;
}

static int run_module_source(const char *source, unsigned len, const char *base,
                             int idx, unsigned long page_deadline,
                             const char *src_name, int line_base)
{
    if (len > JS_MODULE_LIMIT) {
        log_script_skip(idx, "module trop volumineux", (unsigned long)len,
                        "4 Mio", src_name, line_base);
        return 1;
    }
    if (wc_ticks() > page_deadline) {
        log_js_error(idx, "budget JavaScript de la page depasse", src_name, line_base);
        return 1;
    }
    mod_import_count = 0;
    unsigned long slen = module_strip(source, len, module_buf, (JS_MODULE_LIMIT + 16u), 1);
    for (int n = 0; n < mod_import_count; n++) {
        if (wc_ticks() > page_deadline) {
            log_js_error(idx, "budget JavaScript de la page depasse", src_name, line_base);
            return 1;
        }
        char full[512]; int secure = 0;
        const char *old = base_url;
        base_url = base && base[0] ? base : old;
        int rok = resolve_any_url(mod_imports[n], full, sizeof full, &secure);
        base_url = old;
        if (!rok) {
            log_js_error(idx, "module import URL invalide", mod_imports[n], 0);
            continue;
        }
        if (!mod_visited_add(full)) continue;
        if (!fetch_url_resolved("GET", full, secure, "", netbuf, JS_NET_MAX)) {
            if (fetch_too_big || fetch_total_size > JS_SCRIPT_LIMIT)
                log_script_skip(idx, "module trop volumineux", fetch_total_size,
                                "4 Mio", full, 0);
            else
                log_js_error(idx, "module import introuvable", full, 0);
            continue;
        }
        unsigned dlen = (unsigned)jlen(netbuf);
        if (dlen > JS_SCRIPT_LIMIT) continue;
        /* Strip dependency syntax in place; netbuf is no longer needed by
         * the parent because the parent lives in module_buf. */
        unsigned dl = (unsigned)module_strip(netbuf, dlen, netbuf, JS_NET_MAX, 0);
        netbuf[dl] = '\0';
        eval_script(netbuf, dl, idx, page_deadline, full, 1);
    }
    return eval_script(module_buf, (unsigned)slen, idx, page_deadline,
                       src_name, line_base);
}

static int eval_script(const char *code, unsigned len, int idx,
                       unsigned long deadline_page, const char *src_name,
                       int line_base)
{
    if (wc_ticks() > deadline_page) {
        log_js_error(idx, "budget JavaScript de la page depasse", src_name, line_base);
        return 1;
    }
    const char *eval_code = code;
    unsigned eval_len = len;
    {
        unsigned xl = 0;
        /* Always copy through the transform: strips BOM/NUL and repairs
         * invalid UTF-8 even when no async/await appears. */
        if (xform_async(code, len, xform_buf, (unsigned)JS_XFORM_MAX, &xl)) {
            eval_code = xform_buf;
            eval_len = xl;
        }
    }
    unsigned long dl = wc_ticks() + JS_TIMEOUT_TICKS;
    wc_port_set_deadline(dl);
    duk_push_string(g_ctx, src_name ? src_name : "inline");
    int rc = duk_pcompile_lstring_filename(g_ctx, DUK_COMPILE_EVAL, eval_code,
                                           (duk_size_t)eval_len);
    if (rc == 0)
        rc = duk_pcall(g_ctx, 0);
    wc_port_set_deadline(0);
    if (rc != 0) {
        duk_idx_t ei = duk_get_top(g_ctx) - 1;
        int eline = 0;
        char fbuf[320];
        fbuf[0] = '\0';
        duk_get_prop_string(g_ctx, ei, "lineNumber");
        if (duk_is_number(g_ctx, -1))
            eline = duk_get_int(g_ctx, -1);
        duk_pop(g_ctx);
        duk_get_prop_string(g_ctx, ei, "fileName");
        if (duk_is_string(g_ctx, -1))
            jcopy(fbuf, sizeof fbuf, duk_get_string(g_ctx, -1));
        duk_pop(g_ctx);
        const char *msg = duk_safe_to_string(g_ctx, -1);
        int rep_line = eline;
        if (!fbuf[0])
            jcopy(fbuf, sizeof fbuf, src_name ? src_name : "inline");
        if (line_base > 1 && eline > 0)
            rep_line = line_base + eline - 1;
        log_js_error(idx, msg ? msg : "erreur inconnue", fbuf, rep_line);
        duk_pop(g_ctx);
        return 1;
    }
    duk_pop(g_ctx);
    return 0;
}

void br_js_live_reset(void);

static int js_bufs_mapped;

static int js_buf_map_one(void *slotp, unsigned long bytes)
{
    void **slot = (void **)slotp;
    if (!*slot) {
        if (!wc_big_alloc(slot, bytes)) return 0;
        return 1;
    }
    if (js_bufs_mapped) return 1;
    void *p = wc_mmap(*slot, bytes, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED, -1, 0);
    if (p == WC_MAP_FAILED || (long)p < 0) return 0;
    return 1;
}

static int js_bufs_init(void)
{
    if (!js_buf_map_one(&nodes, JS_NODE_MAX * (unsigned long)sizeof *nodes)) return 0;
    if (!js_buf_map_one(&netbuf, JS_NET_MAX)) return 0;
    if (!js_buf_map_one(&xform_buf, JS_XFORM_MAX)) return 0;
    if (!js_buf_map_one(&module_buf, JS_MODULE_LIMIT + 16u)) return 0;
    if (!js_buf_map_one(&js_str, JS_STR_MAX)) return 0;
    js_bufs_mapped = 1;
    return nodes && netbuf && xform_buf && module_buf && js_str;
}

static void js_bufs_release(void)
{
    if (!js_bufs_mapped) return;
    if (nodes) wc_munmap(nodes, JS_NODE_MAX * (unsigned long)sizeof *nodes);
    if (netbuf) wc_munmap(netbuf, JS_NET_MAX);
    if (xform_buf) wc_munmap(xform_buf, JS_XFORM_MAX);
    if (module_buf) wc_munmap(module_buf, JS_MODULE_LIMIT + 16u);
    if (js_str) wc_munmap(js_str, JS_STR_MAX);
    js_bufs_mapped = 0;
}

unsigned br_js_run_page(char *pagebuf, unsigned plen, const char *url,
                        unsigned cap)
{
    unsigned long start = wc_ticks();
    int set_vw = js_vw_pending, set_vh = js_vh_pending;
    js_vw_pending = js_vh_pending = 0;
    last_js_scripts = last_js_ok = last_js_errors = 0;
    br_js_live_reset();
    if (!js_bufs_init()) {
        log_js_error(1, "memoire JavaScript insuffisante", url ? url : "", 1);
        return 0;
    }
    js_str[0] = '\0';
    node_count = 0;
    js_str_used = 1;
    body_id = head_id = html_id = title_id = -1;
    script_count = 0;
    br_js_reset_errors();
    dom_dirty = 0;
    dom_truncated = 0;
    base_url = url ? url : "";
    js_nav_url[0] = '\0';
    js_push_url[0] = '\0';

    int root = new_node(JS_DOC, 0);
    if (root < 0)
        return 0;
    parse_html(pagebuf, plen, root);

    body_id = find_tag(root, "body");
    head_id = find_tag(root, "head");
    html_id = find_tag(root, "html");
    title_id = find_tag(root, "title");
    if (body_id < 0) {
        body_id = new_node(JS_ELEM, "body");
        if (body_id >= 0) {
            int c = nodes[root].first;
            while (c >= 0) {
                int nx = nodes[c].next;
                append_child_node(body_id, c);
                c = nx;
            }
            append_child_node(root, body_id);
        }
    }

    if (script_count == 0) {
        /* Nothing to execute: leave the raw HTML and its digest untouched. */
        duk_port_release();
        js_bufs_release();
        return 0;
    }

    duk_context *ctx = duk_create_heap(
        (duk_alloc_function)duk_port_alloc,
        (duk_realloc_function)duk_port_realloc,
        (duk_free_function)duk_port_free,
        0, 0);
    if (!ctx) {
        js_err_total++;
        js_log_line("js: erreur ", "impossible de creer le moteur Duktape");
        return 0;
    }
    g_ctx = ctx;
    install_globals(ctx);
    if (duk_peval_string(ctx, js_prelude) != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        js_err_total++;
        js_log_line("js: erreur prelude: ", msg ? msg : "?");
        duk_pop(ctx);
        duk_destroy_heap(ctx);
        g_ctx = 0;
        return 0;
    }
    duk_pop(ctx);
    /* Separate iframe viewport: override the prelude 80x24 stub for this
     * document only (the next page run keeps the default). */
    if (set_vw > 0 && set_vh > 0) {
        duk_push_int(ctx, set_vw);
        duk_put_global_string(ctx, "innerWidth");
        duk_push_int(ctx, set_vh);
        duk_put_global_string(ctx, "innerHeight");
    }

    int ok = 0, errors = 0;
    unsigned long page_deadline = start + JS_PAGE_TICKS;
    unsigned long js_total = 0;
    for (int i = 0; i < script_count; i++) {
        struct js_script *sc = &scripts[i];
        const char *code = 0;
        unsigned len = 0;
        const char *src_name = "inline";
        int line_base = sc->line > 0 ? sc->line : 1;
        if (sc->src[0]) {
            int secure = 0;
            char full[512];
            full[0] = '\0';
            if (!resolve_any_url(sc->src, full, sizeof full, &secure)) {
                log_js_error(i + 1, "script externe URL invalide", sc->src, 0);
                errors++;
                continue;
            }
            if (!fetch_url_any("GET", sc->src, "", netbuf, JS_NET_MAX,
                               full, sizeof full, &secure)) {
                if (fetch_too_big || fetch_total_size > JS_SCRIPT_LIMIT)
                    log_script_skip(i + 1, "script trop volumineux",
                                    fetch_total_size, "4 Mio", full, 0);
                else
                    log_js_error(i + 1, "script externe introuvable", full, 0);
                errors++;
                continue;
            }
            len = (unsigned)jlen(netbuf);
            code = netbuf;
            src_name = full;
            line_base = 1;
        } else {
            src_name = base_url && base_url[0] ? base_url : "inline";
            if (sc->too_big || sc->len > JS_SCRIPT_LIMIT) {
                log_script_skip(i + 1, "script trop volumineux",
                                (unsigned long)sc->len, "4 Mio",
                                src_name, line_base);
                errors++;
                continue;
            }
            code = pagebuf + sc->off;
            len = sc->len;
        }
        if ((unsigned long)len > JS_SCRIPT_LIMIT) {
            log_script_skip(i + 1, "script trop volumineux",
                            (unsigned long)len, "4 Mio", src_name, line_base);
            errors++;
            continue;
        }
        if (js_total + (unsigned long)len > JS_TOTAL_BUDGET) {
            log_script_skip(i + 1, "budget JavaScript total depasse",
                            (unsigned long)len, "32 Mio", src_name, line_base);
            errors++;
            continue;
        }
        js_total += (unsigned long)len;
        int er;
        if (sc->is_module) {
            mod_visited_count = 0;
            const char *mb = sc->src[0] ? src_name :
                             (base_url && base_url[0] ? base_url : "");
            mod_visited_add(mb);
            er = run_module_source(code, len, mb, i + 1, page_deadline,
                                   src_name, line_base);
        } else {
            er = eval_script(code, len, i + 1, page_deadline, src_name, line_base);
        }
        if (er == 0)
            ok++;
        else
            errors++;
    }

    /* Run timers queued by the scripts, catching timer errors separately.
     * Keep them under the same page deadline so stuck timers cannot stall. */
    wc_port_set_deadline(page_deadline);
    if (duk_peval_string(ctx, "__wc_pump_timers()") != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        js_err_total++;
        js_log_line("js: erreur timer: ", msg ? msg : "?");
        duk_pop(ctx);
    } else {
        duk_pop(ctx);
    }
    wc_port_set_deadline(0);

    last_js_scripts = script_count;
    last_js_ok = ok;
    last_js_errors = errors;
    unsigned long ms = (wc_ticks() - start) * 10UL;
    char stats[128];
    unsigned long sn = 0;
    const char *pz = "js: scripts=";
    while (*pz) stats[sn++] = *pz++;
    char num[16];
    int k = 0;
    if (script_count == 0) num[k++] = '0';
    int v = script_count;
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " ok=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; v = ok;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " erreurs=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; v = errors;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " time=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; unsigned long mv = ms;
    if (mv == 0) num[k++] = '0';
    while (mv > 0 && k < 16) { num[k++] = (char)('0' + mv % 10); mv /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = "ms\n";
    while (*pz) stats[sn++] = *pz++;
    wc_write(1, stats, sn);

    /* Keep the Duktape heap alive only when timers, requestAnimationFrame or
     * canvas 2D still need it. On a large real page (Wikipedia) with no live
     * callbacks left, unmap the heap before layout so PMM keeps enough frames
     * on the 0.1.817 rootfs (32 MiB available). */
    int live_pending = 1;
    if (duk_peval_string(ctx, "__wc_live_pending()") == 0) {
        live_pending = duk_get_int(ctx, -1);
        duk_pop(ctx);
    }
    /* Small pages keep the Duktape context alive even without timers: form
     * onsubmit/preventDefault and other event handlers call back into it
     * (edge-forms). Only big pages (Wikipedia, >100 KiB) or truncated JS
     * DOMs give the heap and JS buffers back before layout. */
    int release_heap = (live_pending <= 0) &&
                       (dom_truncated || plen > 100000u);
    if (release_heap) {
        duk_destroy_heap(ctx);
        g_ctx = 0;
        duk_port_release();
        live_active = 0;
        live_root = root;
        live_t0 = wc_ticks();
        live_steps = 0;
        live_cb_total = 0;
        char ll[64];
        unsigned ln = 0;
        const char *pp = "js: heap released pending=";
        while (*pp) ll[ln++] = *pp++;
        ll[ln++] = '0';
        ll[ln++] = '\n';
        wc_write(1, ll, ln);
    } else {
        live_active = 1;
        live_root = root;
        live_t0 = wc_ticks();
        live_steps = 0;
        live_cb_total = 0;
        char ll[64];
        unsigned ln = 0;
        const char *pp = "js: heap kept pending=";
        while (*pp) ll[ln++] = *pp++;
        char num2[16];
        int n2 = 0; int v2 = live_pending;
        while (v2 > 0 && n2 < 16) { num2[n2++] = (char)('0' + v2 % 10); v2 /= 10; }
        while (n2 > 0) ll[ln++] = num2[--n2];
        ll[ln++] = '\n';
        wc_write(1, ll, ln);
    }

    if (!dom_dirty) {
        if (release_heap) js_bufs_release();
        return 0;
    }
    dom_dirty = 0;
    /* The JS DOM holds only JS_NODE_MAX nodes. On a big real page its
     * serialization is just the start of the document (Wikipedia: the
     * sidebar menu), so do not overwrite the raw HTML in pagebuf with it. */
    if (dom_truncated) {
        if (release_heap) js_bufs_release();
        return 0;
    }

    ser_reset(pagebuf, cap);
    serialize_children(root);
    unsigned outn;
    if (ser_len < cap) {
        pagebuf[ser_len] = '\0';
        outn = (unsigned)ser_len;
    } else {
        pagebuf[cap ? cap - 1 : 0] = '\0';
        outn = cap ? cap - 1 : 0;
    }
    /* Serialization is finished: the JS node pool and string buffers are no
     * longer needed when no timer/rAF keeps the page alive. Keeping them
     * mapped starved PMM during the following layout on the 32 MiB rootfs. */
    if (release_heap) js_bufs_release();
    return outn;
}

/* 1 when the page HTML did not fit in the JS DOM: its serialization is then
 * only the first JS_NODE_MAX nodes of the document. */
int br_js_dom_truncated(void)
{
    return dom_truncated;
}

int br_js_error_count(void)
{
    return js_err_total + (int)wc_port_fatal_count();
}

void br_js_reset_errors(void)
{
    js_err_total = 0;
    wc_port_reset_fatal();
}

unsigned br_js_take_navigation(char *out, unsigned cap)
{
    unsigned n = 0;
    if (out && cap) {
        while (js_nav_url[n] && n + 1 < cap) { out[n] = js_nav_url[n]; n++; }
        out[n] = '\0';
    }
    js_nav_url[0] = '\0';
    return n;
}

int br_js_submit_event(int form_index, const char *form_id)
{
    if (!g_ctx || !live_active) return -1;
    duk_get_global_string(g_ctx, "__wc_dispatch_submit");
    if (!duk_is_function(g_ctx, -1)) { duk_pop(g_ctx); return -1; }
    duk_push_int(g_ctx, form_index);
    duk_push_string(g_ctx, form_id ? form_id : "");
    int rv = -1;
    if (duk_pcall(g_ctx, 2) == 0) {
        rv = duk_get_int(g_ctx, -1);
    } else {
        const char *msg = duk_safe_to_string(g_ctx, -1);
        js_err_total++;
        js_log_line("js: erreur submit: ", msg ? msg : "?");
    }
    duk_pop(g_ctx);
    return rv;
}

unsigned br_js_take_push(char *out, unsigned cap)
{
    unsigned n = 0;
    if (out && cap) {
        while (js_push_url[n] && n + 1 < cap) { out[n] = js_push_url[n]; n++; }
        out[n] = '\0';
    }
    js_push_url[0] = '\0';
    return n;
}

/* --- live page: timers, animation frames and canvas --------------------- */

void br_js_live_reset(void)
{
    if (g_ctx) {
        duk_destroy_heap(g_ctx);
        g_ctx = 0;
    }
    duk_port_release();
    js_bufs_release();
    live_active = 0;
    live_root = 0;
    live_steps = 0;
    live_cb_total = 0;
    canvas_dirty = 0;
    cors_last[0] = '\0';
    dom_dirty = 0;
    js_nav_url[0] = '\0';
    js_push_url[0] = '\0';
    for (int i = 0; i < JS_CANVAS_MAX; i++) {
        canvases[i].used = 0;
        canvases[i].nid = -1;
        canvases[i].id[0] = '\0';
    }
}

int br_js_live_canvas_dirty(void)
{
    int d = canvas_dirty;
    canvas_dirty = 0;
    return d;
}

int br_js_canvas_find(const char *id, int *w, int *h)
{
    for (int i = 0; i < JS_CANVAS_MAX; i++) {
        if (!canvases[i].used) continue;
        if ((id && id[0] && JSEQ(canvases[i].id, id)) || !id || !id[0]) {
            if (w) *w = canvases[i].w;
            if (h) *h = canvases[i].h;
            return i;
        }
    }
    return -1;
}

const unsigned char *br_js_canvas_pixels(int slot, int *w, int *h)
{
    struct js_canvas *c = canvas_slot(slot);
    if (!c) return 0;
    if (w) *w = c->w;
    if (h) *h = c->h;
    return canvas_px[slot];
}

static unsigned long japp_dec(char *b, unsigned long n, unsigned long v)
{
    char num[16];
    int k = 0;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[n++] = num[--k];
    return n;
}

unsigned br_js_live_pump(char *pagebuf, unsigned cap)
{
    if (!live_active || !g_ctx || !pagebuf) return 0;
    unsigned long now_ms = (wc_ticks() - live_t0) * 10UL;
    unsigned long dl = wc_ticks() + 50;
    wc_port_set_deadline(dl);
    int ran = 0;
    duk_get_global_string(g_ctx, "__wc_live_step");
    if (duk_is_function(g_ctx, -1)) {
        duk_push_number(g_ctx, (double)now_ms);
        if (duk_pcall(g_ctx, 1) == 0) {
            ran = duk_get_int(g_ctx, -1);
        } else {
            const char *msg = duk_safe_to_string(g_ctx, -1);
            js_err_total++;
            js_log_line("js: erreur live: ", msg ? msg : "?");
        }
    }
    duk_pop(g_ctx);
    wc_port_set_deadline(0);
    if (ran > 0) {
        live_steps++;
        if (live_cb_total > 1000000UL) live_cb_total = 0;
        live_cb_total += (unsigned long)ran;
        if (live_steps <= 6 || (live_steps % 60UL) == 0) {
            char line[128];
            unsigned long n = 0;
            const char *pz = "js: live callbacks=";
            while (*pz) line[n++] = *pz++;
            n = japp_dec(line, n, (unsigned long)ran);
            pz = " total=";
            while (*pz) line[n++] = *pz++;
            n = japp_dec(line, n, live_cb_total);
            pz = " t=";
            while (*pz) line[n++] = *pz++;
            n = japp_dec(line, n, now_ms);
            pz = "ms\n";
            while (*pz) line[n++] = *pz++;
            wc_write(1, line, n);
        }
    }
    if (dom_dirty) {
        dom_dirty = 0;
        if (dom_truncated) {
            /* Big page: the live DOM is only its start, never overwrite the
             * real HTML with this partial copy. */
            wc_write(1, "js: live dom ignore page trop grande\n", 37);
            return 0;
        }
        ser_reset(pagebuf, cap);
        serialize_children(live_root);
        unsigned nl = ser_len < cap ? (unsigned)ser_len : (cap ? cap - 1 : 0);
        if (cap) pagebuf[nl] = '\0';
        char line[64];
        unsigned long n = 0;
        const char *pz = "js: live dom bytes=";
        while (*pz) line[n++] = *pz++;
        n = japp_dec(line, n, (unsigned long)nl);
        line[n++] = '\n';
        wc_write(1, line, n);
        return nl;
    }
    return 0;
}
