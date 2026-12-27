/* WindClone — kernel binding for the C++ HTML/CSS layout engine (lot 7).
 *
 * The engine itself (src/kernel/ui/desktop/htmlui.cpp) is shared with the
 * hosted test. This file fills its HtmlCanvas with the kernel gfx primitives
 * and exposes the C ABI used by desktop.c, settings.c and shell.c.
 *
 * SPDX-License-Identifier: MIT
 */
#include "htmlui.hpp"
#include "htmlui.h"
#include <stdint.h>

extern "C" {
void gfx_fill(int x, int y, int w, int h, uint32_t rgb);
void gfx_round_rect(int x, int y, int w, int h, int r, uint32_t rgb);
void gfx_frame(int x, int y, int w, int h, uint32_t rgb);
void gfx_text_ui(int x, int y, const char *s, uint32_t rgb);
void gfx_text_ui_bold(int x, int y, const char *s, uint32_t rgb);
void gfx_text_ui_big(int x, int y, const char *s, uint32_t rgb);
void gfx_text_ui_big_scaled(int x, int y, const char *s, uint32_t rgb, int pct);
int  gfx_text_ui_width(const char *s);
int  gfx_text_ui_bold_width(const char *s);
int  gfx_text_ui_big_width(const char *s);
int  gfx_text_ui_big_scaled_width(const char *s, int pct);
uint32_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);

int64_t vfs_open(const char *path);
int64_t vfs_read(int fd, void *buf, uint64_t len);
int64_t vfs_close(int fd);
void klog(const char *fmt, ...);
void serial_write(const char *s);
void serial_write_dec(uint64_t v);
void panic(const char *s);
void gfx_set_target(uint32_t *surf, int w, int h);
uint32_t *gfx_alloc_surface(int w, int h);
void gfx_blit_surface(const uint32_t *src, int x, int y, int w, int h, int stride);
}

using namespace wcl;

struct KCanvas {
    uint32_t *surf;
    int sw, sh;
    int rects;
    int texts;
    int max_x;
};

static void k_rect(void *ud, int x, int y, int w, int h, unsigned rgb,
                   int radius, int border_rgb)
{
    KCanvas *k = (KCanvas *)ud;
    if (w <= 0 || h <= 0) return;
    k->rects++;
    if (x + w > k->max_x) k->max_x = x + w;
    if (radius > 0) gfx_round_rect(x, y, w, h, radius, rgb ? rgb : 0xffffffu);
    else if (rgb) gfx_fill(x, y, w, h, rgb);
    if (border_rgb >= 0) gfx_frame(x, y, w, h, (uint32_t)border_rgb);
}

static void k_text(void *ud, int x, int y, const char *s, int style, unsigned rgb)
{
    KCanvas *k = (KCanvas *)ud;
    k->texts++;
    int w = style >= 3 ? gfx_text_ui_big_scaled_width(s, 140) :
            style >= 2 ? gfx_text_ui_big_width(s) :
            style == 1 ? gfx_text_ui_bold_width(s) : gfx_text_ui_width(s);
    if (x + w > k->max_x) k->max_x = x + w;
    if (style >= 3) gfx_text_ui_big_scaled(x, y, s, rgb, 140);
    else if (style >= 2) gfx_text_ui_big(x, y, s, rgb);
    else if (style == 1) gfx_text_ui_bold(x, y, s, rgb);
    else gfx_text_ui(x, y, s, rgb);
}

static int k_measure(void *ud, const char *s, int style)
{
    (void)ud;
    if (style >= 3) return gfx_text_ui_big_scaled_width(s, 140);
    if (style >= 2) return gfx_text_ui_big_width(s);
    if (style == 1) return gfx_text_ui_bold_width(s);
    return gfx_text_ui_width(s);
}

static HtmlCanvas g_canvas = { k_rect, k_text, k_measure };

extern "C" int wc_html_read_file(const char *path, char *buf, int cap)
{
    if (!path || !buf || cap <= 1) return -1;
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0;
    while (n < cap - 1) {
        int64_t got = vfs_read(fd, buf + n, (uint64_t)(cap - 1 - n));
        if (got <= 0) break;
        n += (int)got;
    }
    buf[n] = '\0';
    vfs_close(fd);
    return n;
}

extern "C" int wc_html_draw(const char *html, int hlen, const char *css, int clen,
                 int x, int y, int w,
                 const char *const *names, const char *const *vals, int nvars)
{
    if (!html || hlen <= 0 || w <= 0) return 0;
    static HtmlDoc doc;
    if (!doc.parse(html, hlen, css, clen)) return 0;
    KCanvas k = { 0, 0, 0, 0, 0, x };
    return doc.layout(x, y, w, g_canvas, &k, names, vals, nvars);
}

extern "C" void wc_html_selftest(void)
{
    serial_write("cxx: htmlui selftest (HTML/CSS layout engine)\n");
    static char html[1024], css[2048];
    int hn = wc_html_read_file("/System/ui/login.html", html, (int)sizeof html);
    int cn = wc_html_read_file("/etc/theme.css", css, (int)sizeof css);
    if (hn <= 0) panic("cxx: htmlui missing /System/ui/login.html");
    if (cn <= 0) panic("cxx: htmlui missing /etc/theme.css");
    static HtmlDoc doc;
    if (!doc.parse(html, hn, css, cn)) panic("cxx: htmlui parse failed");
    if (doc.node_count() < 3 || doc.css_length() < 20) panic("cxx: htmlui empty doc");
    static uint32_t surf[512 * 256];
    gfx_set_target(surf, 512, 256);
    gfx_fill(0, 0, 512, 256, gfx_rgb(0xF3, 0xF3, 0xF3));
    KCanvas k = { surf, 512, 256, 0, 0, 0 };
    const char *names[2] = { "version", "user" };
    const char *vals[2] = { "0.1.642", "user" };
    int h = doc.layout(16, 12, 480, g_canvas, &k, names, vals, 2);
    gfx_set_target(0, 0, 0);
    if (h <= 0 || k.rects < 1 || k.texts < 2 || k.max_x > 560)
        panic("cxx: htmlui layout selftest failed");
    serial_write("cxx: htmlui nodes=");
    serial_write_dec((uint64_t)doc.node_count());
    serial_write(" rects=");
    serial_write_dec((uint64_t)k.rects);
    serial_write(" texts=");
    serial_write_dec((uint64_t)k.texts);
    serial_write(" height=");
    serial_write_dec((uint64_t)h);
    serial_write("\n");
    serial_write("step: cxx htmlui ok (HTML/CSS engine used by login, settings, widgets, help)\n");
}
