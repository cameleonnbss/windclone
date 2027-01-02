/* WindClone — linear framebuffer graphics (Phase 8).
 *
 * Three things make this less trivial than it looks:
 *
 *  1. The framebuffer is device memory, outside the higher-half direct map
 *     (that covers RAM only). We map it ourselves, uncached, in a fixed low
 *     window, so the *physical* address is what matters — Limine hands us a
 *     virtual one, which we translate back through the HHDM offset.
 *  2. `pitch` is bytes per scanline, not width*4. Getting that wrong gives
 *     a picture that looks like it was drawn on a rubber sheet.
 *  3. Every write goes through a volatile pointer: the compiler must not
 *     cache or reorder what is ultimately MMIO.
 *
 * The font is 5x7, uppercase, compiled in. A real typographic stack is not
 * what Phase 8 is about; readable text on a window is.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include <limine.h>

#include "gfx.h"
#include "icons.h"
#include "font8.h"
#include "uifont.h"
#include "uifont20.h"
#include "monofont.h"
#include "kmalloc.h"
#include "paging.h"
#include "serial.h"
#include "pci.h"

/* Where we map the device buffer. Any low address we own will do; keeping
 * it away from the heap (0x4000000000) and userland (4-8 MiB) matters. */
#define FB_VIRT 0x10000000ULL

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST,
    .revision = 0,
    .response = NULL,
};

static volatile uint32_t *fb;
static int      width, height;
static uint32_t stride_px;      /* pixels per scanline, not bytes */

/* --- physical screens ------------------------------------------------ */
#define GFX_MAX_SCREENS 2
#define FB2_VIRT       0x11000000ULL
#define FB2_MMIO_VIRT  0x12000000ULL
#define FB2_MAP_SIZE   0x400000ULL     /* 4 MiB: covers 1280x720x4 and more */
#define BOCHS_MMIO_SIZE 0x1000ULL
#define BOCHS_BOCHS_OFF 0x500

struct gfx_phys {
    volatile uint32_t *fb;
    int w, h;
    uint32_t stride;                /* pixels per scanline in this buffer */
    int vx, vy;                     /* origin in the virtual desktop */
    int present;
    int bochs;                      /* 1 = QEMU bochs-display driven by us */
};

static struct gfx_phys gphys[GFX_MAX_SCREENS];
static int screen_count = 1;
static int second_present = 0;
static int second_left = 0;
static int second_res = 0;          /* 0=800x600, 1=1024x768, 2=1280x720 */
static int primary_screen = 0;
static uint64_t bb_bytes = 0;
static volatile uint8_t *bochs_mmio = NULL;

static const int second_res_w[3] = { 800, 1024, 1280 };
static const int second_res_h[3] = { 600, 768, 720 };

static int bochs_find(uint8_t out[3])
{
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                uint32_t vd = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                             (uint8_t)fn, 0x00);
                if (vd == 0xFFFFFFFFu || vd == 0) {
                    if (fn == 0) break;
                    continue;
                }
                uint32_t cls = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                              (uint8_t)fn, 0x08) >> 8;
                if ((uint16_t)(vd & 0xFFFF) == 0x1234 &&
                    (uint16_t)(vd >> 16) == 0x1111 && cls == 0x038000) {
                    out[0] = (uint8_t)bus; out[1] = (uint8_t)dev; out[2] = (uint8_t)fn;
                    return 1;
                }
                if ((pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x0C)
                     & 0x00800000u) == 0)
                    break;
            }
    return 0;
}

static void bochs_wreg(int idx, uint16_t val)
{
    if (bochs_mmio == NULL) return;
    *(volatile uint16_t *)(bochs_mmio + BOCHS_BOCHS_OFF + idx * 2) = val;
}

static void bochs_set_mode(int w, int h)
{
    bochs_wreg(0x4, 0x00);              /* disable while reprogramming */
    bochs_wreg(0x1, (uint16_t)w);       /* XRES */
    bochs_wreg(0x2, (uint16_t)h);       /* YRES */
    bochs_wreg(0x3, 32);                /* BPP */
    bochs_wreg(0x6, (uint16_t)w);       /* VIRT_WIDTH */
    bochs_wreg(0x7, (uint16_t)h);       /* VIRT_HEIGHT */
    bochs_wreg(0x8, 0);                 /* X_OFFSET */
    bochs_wreg(0x9, 0);                 /* Y_OFFSET */
    bochs_wreg(0x4, 0x41);              /* ENABLED | LFB_ENABLED */
}

static void gfx_detect_second(void)
{
    uint8_t bdf[3];
    if (!bochs_find(bdf)) {
        serial_write("gfx: no second display device\n");
        return;
    }
    pci_enable_mmio_and_bus_master(bdf[0], bdf[1], bdf[2]);
    uint64_t bar0 = pci_bar(bdf[0], bdf[1], bdf[2], 0);
    uint64_t bar2 = pci_bar(bdf[0], bdf[1], bdf[2], 2);
    if (bar0 == 0 || bar2 == 0) {
        serial_write("gfx: bochs-display BARs missing\n");
        return;
    }
    for (uint64_t off = 0; off < FB2_MAP_SIZE; off += 4096)
        paging_map_page(FB2_VIRT + off, bar0 + off, PTE_WRITE | PTE_PCD);
    for (uint64_t off = 0; off < BOCHS_MMIO_SIZE; off += 4096)
        paging_map_page(FB2_MMIO_VIRT + off, bar2 + off, PTE_WRITE | PTE_PCD);
    bochs_mmio = (volatile uint8_t *)(uintptr_t)FB2_MMIO_VIRT;
    uint16_t id = *(volatile uint16_t *)(bochs_mmio + BOCHS_BOCHS_OFF);
    if (id != 0xB0C5) {
        serial_write("gfx: bochs-display id mismatch ");
        serial_write_hex(id);
        serial_write("\n");
        bochs_mmio = NULL;
        return;
    }
    int w = second_res_w[second_res], h = second_res_h[second_res];
    bochs_set_mode(w, h);
    gphys[1].fb = (volatile uint32_t *)(uintptr_t)FB2_VIRT;
    gphys[1].w = w; gphys[1].h = h; gphys[1].stride = (uint32_t)w;
    gphys[1].present = 1; gphys[1].bochs = 1;
    second_present = 1;
    serial_write("gfx: screen 1 bochs-display pci=");
    serial_write_dec((uint64_t)bdf[0]); serial_write(":");
    serial_write_dec((uint64_t)bdf[1]); serial_write(".");
    serial_write_dec((uint64_t)bdf[2]);
    serial_write(" vram="); serial_write_hex(bar0);
    serial_write(" mmio="); serial_write_hex(bar2);
    serial_write(" id="); serial_write_hex(id);
    serial_write(" mode="); serial_write_dec((uint64_t)w);
    serial_write("x"); serial_write_dec((uint64_t)h);
    serial_write(" bpp=32\n");
}

/* Compute the virtual desktop that spans the physical screens. Heights are
 * bottom-aligned, so the one global taskbar strip sits at the bottom edge of
 * every screen even when the second screen has a different resolution. */
static void screens_layout(void)
{
    if (screen_count < 2 || !second_present) {
        gphys[0].vx = 0; gphys[0].vy = 0;
        width = gphys[0].w; height = gphys[0].h;
        stride_px = (uint32_t)width;
        return;
    }
    int p = primary_screen ? 1 : 0;
    /* "second_left" is relative to the primary screen. */
    if (!second_left) {
        if (p == 0) { gphys[0].vx = 0; gphys[1].vx = gphys[0].w; }
        else        { gphys[1].vx = 0; gphys[0].vx = gphys[1].w; }
    } else {
        if (p == 0) { gphys[1].vx = 0; gphys[0].vx = gphys[1].w; }
        else        { gphys[0].vx = 0; gphys[1].vx = gphys[0].w; }
    }
    int maxh = gphys[0].h > gphys[1].h ? gphys[0].h : gphys[1].h;
    gphys[0].vy = maxh - gphys[0].h;
    gphys[1].vy = maxh - gphys[1].h;
    width = gphys[0].w + gphys[1].w;
    height = maxh;
    stride_px = (uint32_t)width;
}

static void screens_log(void)
{
    serial_write("gfx: screens count=");
    serial_write_dec((uint64_t)screen_count);
    serial_write(" virtual=");
    serial_write_dec((uint64_t)width);
    serial_write("x");
    serial_write_dec((uint64_t)height);
    serial_write(" primary=");
    serial_write_dec((uint64_t)primary_screen);
    serial_write(" second=");
    serial_write(second_left ? "left" : "right");
    serial_write(" pos=");
    serial_write_dec((uint64_t)gphys[1].vx);
    serial_write(",");
    serial_write_dec((uint64_t)gphys[1].vy);
    serial_write("\n");
}

/* The back buffer and the current clip box. Every primitive draws into `bb`
 * (a plain RAM framebuffer) instead of straight into the MMIO `fb`, so a frame
 * is composed invisibly and pushed to the display in one gfx_flip() blit - the
 * visible screen is never caught half-drawn. `bb == NULL` (no heap, or the
 * allocation failed) drops every primitive back to writing `fb` directly, so a
 * machine that cannot give us 3 MB still boots and still paints. The clip box
 * bounds what a recompose touches, which is what makes a small damage region
 * cost a small amount of work instead of the whole 1024x768. */
static uint32_t *bb;
static int ui_text_scale = 100;
static int ui_contrast = 0;
void gfx_set_text_scale(int pct)
{
    if (pct < 100) pct = 100;
    if (pct > 150) pct = 150;
    int nv = pct == 150 ? 150 : (pct == 125 ? 125 : 100);
    if (nv != ui_text_scale) {
        ui_text_scale = nv;
        serial_write("gfx: text scale ");
        serial_write_dec((uint64_t)nv);
        serial_write("\n");
    }
}
int gfx_text_scale(void) { return ui_text_scale; }
void gfx_set_contrast(int on) { ui_contrast = on ? 1 : 0; }
int gfx_contrast_on(void) { return ui_contrast; }
static int cl_x0, cl_y0, cl_x1, cl_y1;   /* current clip, in pixels */

/* Where the primitives actually write. Normally the back buffer (`tgt = bb`,
 * `tgt_stride = stride_px`), but gfx_set_target() can point them at a plain RAM
 * surface of its own size instead — that is how the wallpaper gets painted once
 * into a cached surface and copied from it ever after, instead of being
 * recomputed by the compositor on every frame. With no back buffer at all
 * `tgt` is NULL and the writes go straight to the framebuffer, as they always
 * did. `bb` itself stays the flip source: pointing the pen elsewhere never
 * changes what gets pushed to the screen. */
static uint32_t *tgt;
static int tgt_stride, tgt_w, tgt_h;

void gfx_set_target(uint32_t *surf, int w, int h)
{
    if (surf != NULL) {
        tgt = surf; tgt_stride = w; tgt_w = w; tgt_h = h;
        gfx_set_clip(0, 0, w, h);      /* the surface is its own whole world */
        return;
    }
    tgt = bb;
    tgt_stride = (int)stride_px;
    tgt_w = width;
    tgt_h = height;
    gfx_reset_clip();                  /* back to the screen, clip and all */
}

int gfx_has_backbuffer(void)
{
    return bb != NULL;
}

int gfx_ready(void)
{
    return fb != NULL;
}

int gfx_width(void)  { return width; }
int gfx_height(void) { return height; }

uint32_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

int gfx_init(uint64_t hhdm_offset)
{
    for (int i = 0; i < GFX_MAX_SCREENS; i++) {
        gphys[i].fb = NULL; gphys[i].w = gphys[i].h = 0;
        gphys[i].stride = 0; gphys[i].vx = gphys[i].vy = 0;
        gphys[i].present = 0; gphys[i].bochs = 0;
    }
    if (framebuffer_request.response == NULL ||
        framebuffer_request.response->framebuffer_count == 0) {
        serial_write("gfx: no framebuffer from the bootloader - staying in text mode\n");
        return -1;
    }

    struct limine_framebuffer *f = framebuffer_request.response->framebuffers[0];

    if (f->bpp != 32) {
        serial_write("gfx: unsupported bpp ");
        serial_write_dec(f->bpp);
        serial_write(" (only 32-bit direct colour is supported)\n");
        return -1;
    }

    uint64_t vaddr = (uint64_t)f->address;
    uint64_t paddr = (hhdm_offset != 0 && vaddr >= hhdm_offset) ? vaddr - hhdm_offset : vaddr;
    uint64_t bytes = (uint64_t)f->pitch * f->height;

    for (uint64_t off = 0; off < bytes; off += 4096)
        paging_map_page(FB_VIRT + off, paddr + off, PTE_WRITE | PTE_PCD);

    fb        = (volatile uint32_t *)(uintptr_t)FB_VIRT;
    width     = (int)f->width;
    height    = (int)f->height;
    stride_px = (uint32_t)(f->pitch / 4);
    gphys[0].fb = fb;
    gphys[0].w = width; gphys[0].h = height;
    gphys[0].stride = stride_px;
    gphys[0].vx = 0; gphys[0].vy = 0;
    gphys[0].present = 1;
    screen_count = 1;
    primary_screen = 0;
    bb        = NULL;                 /* direct-to-fb until a back buffer is got */
    tgt       = NULL;                 /* same: the pen points at the framebuffer */
    tgt_stride = (int)stride_px;
    tgt_w     = width;
    tgt_h     = height;
    cl_x0 = cl_y0 = 0;                /* clip starts as the whole screen         */
    cl_x1 = width;
    cl_y1 = height;
    bb_bytes = 0;

    serial_write("gfx: framebuffer_count ");
    serial_write_dec(framebuffer_request.response->framebuffer_count);
    serial_write("\n");
    serial_write("gfx: framebuffer ");
    serial_write_dec((uint64_t)width);
    serial_write("x");
    serial_write_dec((uint64_t)height);
    serial_write(" bpp=32 pitch=");
    serial_write_dec(f->pitch);
    serial_write(" physical=");
    serial_write_hex(paddr);
    serial_write("\n");
    gfx_detect_second();
    return 0;
}

void gfx_pixel(int x, int y, uint32_t rgb)
{
    if (fb == NULL || x < cl_x0 || y < cl_y0 || x >= cl_x1 || y >= cl_y1)
        return;
    if (tgt != NULL)
        tgt[(uint32_t)y * (uint32_t)tgt_stride + (uint32_t)x] = rgb;
    else
        fb[(uint32_t)y * stride_px + (uint32_t)x] = rgb;
}

void gfx_fill(int x, int y, int w, int h, uint32_t rgb)
{
    if (fb == NULL)
        return;
    /* Clip first, then write: this one bounds check is what every other
     * primitive (frame, text, glyph pixels, the gradient's per-row fill)
     * inherits, so a recompose of a small damage box draws only that box. */
    int x0 = x < cl_x0 ? cl_x0 : x;
    int y0 = y < cl_y0 ? cl_y0 : y;
    int x1 = x + w > cl_x1 ? cl_x1 : x + w;
    int y1 = y + h > cl_y1 ? cl_y1 : y + h;

    /* Remplissage 64 bits quand la destination est alignee : les grandes
     * surfaces (fond de fenetre, barres, degrade du fond d'ecran) passent de
     * deux ecritures 32 bits a une seule ecriture 64 bits par deux pixels. */
    uint64_t pair = ((uint64_t)rgb << 32) | (uint64_t)rgb;
    for (int row = y0; row < y1; row++) {
        if (tgt != NULL) {
            uint32_t *line = tgt + (uint32_t)row * (uint32_t)tgt_stride;
            int col = x0;
            if (((uintptr_t)(line + col) & 7) != 0 && col < x1) {
                line[col] = rgb;
                col++;
            }
            for (; col + 1 < x1; col += 2)
                *(uint64_t *)(line + col) = pair;
            if (col < x1)
                line[col] = rgb;
        } else {
            volatile uint32_t *line = fb + (uint32_t)row * stride_px;
            int col = x0;
            if (((uintptr_t)(line + col) & 7) != 0 && col < x1) {
                line[col] = rgb;
                col++;
            }
            for (; col + 1 < x1; col += 2)
                *(volatile uint64_t *)(line + col) = pair;
            if (col < x1)
                line[col] = rgb;
        }
    }
}

void gfx_gradient_v(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    if (fb == NULL || h <= 0)
        return;

    int r0 = (int)((top >> 16) & 0xFF), g0 = (int)((top >> 8) & 0xFF), b0 = (int)(top & 0xFF);
    int r1 = (int)((bottom >> 16) & 0xFF), g1 = (int)((bottom >> 8) & 0xFF), b1 = (int)(bottom & 0xFF);

    for (int row = 0; row < h; row++) {
        int sy = y + row;
        if (sy < cl_y0 || sy >= cl_y1)   /* the wallpaper's only real cost is
                                          * the rows it touches: skip the rest */
            continue;
        int r = r0 + (r1 - r0) * row / h;
        int g = g0 + (g1 - g0) * row / h;
        int b = b0 + (b1 - b0) * row / h;
        gfx_fill(x, sy, w, 1, gfx_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
    }
}

void gfx_frame(int x, int y, int w, int h, uint32_t rgb)
{
    gfx_fill(x, y, w, 1, rgb);
    gfx_fill(x, y + h - 1, w, 1, rgb);
    gfx_fill(x, y, 1, h, rgb);
    gfx_fill(x + w - 1, y, 1, h, rgb);
}

uint32_t gfx_read_pixel(int x, int y)
{
    if (fb == NULL || x < 0 || y < 0 || x >= gfx_width() || y >= gfx_height())
        return 0;
    if (tgt != NULL)
        return tgt[(uint32_t)y * (uint32_t)tgt_stride + (uint32_t)x];
    return fb[(uint32_t)y * stride_px + (uint32_t)x];
}

void gfx_copy_out(uint32_t *dst, int dst_stride, int x, int y, int w, int h)
{
    if (dst == NULL || dst_stride <= 0 || w <= 0 || h <= 0)
        return;
    int W = gfx_width(), H = gfx_height();
    if (x < 0) { w += x; dst += -x; x = 0; }
    if (y < 0) { h += y; dst += (uint32_t)(-y) * (uint32_t)dst_stride; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0)
        return;
    const uint32_t *src = tgt != NULL ? tgt + (uint32_t)y * (uint32_t)tgt_stride
                                      : (const uint32_t *)(fb + (uint32_t)y * stride_px);
    int st = tgt != NULL ? tgt_stride : (int)stride_px;
    for (int row = 0; row < h; row++) {
        uint32_t *d = dst + (uint32_t)row * (uint32_t)dst_stride;
        const uint32_t *s = src + (uint32_t)row * (uint32_t)st + (uint32_t)x;
        for (int col = 0; col < w; col++) d[col] = s[col];
    }
}

void gfx_blend_rect(int x, int y, int w, int h, uint32_t rgb, int alpha)
{
    if (fb == NULL || w <= 0 || h <= 0)
        return;
    if (alpha <= 0)
        return;
    if (alpha >= 255) { gfx_fill(x, y, w, h, rgb); return; }

    int sr = (int)((rgb >> 16) & 0xFF), sg = (int)((rgb >> 8) & 0xFF), sb = (int)(rgb & 0xFF);

    int x0 = x < cl_x0 ? cl_x0 : x;
    int y0 = y < cl_y0 ? cl_y0 : y;
    int x1 = x + w > cl_x1 ? cl_x1 : x + w;
    int y1 = y + h > cl_y1 ? cl_y1 : y + h;

    for (int row = y0; row < y1; row++) {
        uint32_t *line = tgt != NULL
            ? tgt + (uint32_t)row * (uint32_t)tgt_stride
            : (uint32_t *)fb + (uint32_t)row * stride_px;
        for (int col = x0; col < x1; col++) {
            uint32_t d = line[col];
            int dr = (int)((d >> 16) & 0xFF);
            int dg = (int)((d >> 8) & 0xFF);
            int db = (int)(d & 0xFF);
            /* Integer "over" compositing: dst*(1-a) + src*a, with the rounding
             * bias added so a 50% blend of two greys does not come out dark. */
            int r = (dr * (255 - alpha) + sr * alpha + 127) / 255;
            int g = (dg * (255 - alpha) + sg * alpha + 127) / 255;
            int b = (db * (255 - alpha) + sb * alpha + 127) / 255;
            line[col] = gfx_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }
}

/* Is the pixel `dx`,`dy` from the outer tip of a corner box of radius `r`
 * inside the quarter disc? The centre sits at (r-1, r-1) and the comparison is
 * made against r*r + r, which rounds the arc through the pixel centres rather
 * than clipping it short: the same rule for every corner, rotated by the
 * caller's own choice of dx/dy. */
static int in_corner(int dx, int dy, int r)
{
    int cx = r - 1 - dx, cy = r - 1 - dy;
    return cx * cx + cy * cy <= r * r + r;
}

/* How many pixels the first row of a rounded box gives up on each side. Beyond
 * the corner box nothing is given up at all, so `dy >= r` means a full-width row. */
static int corner_inset(int dy, int r)
{
    int inset = 0;
    while (inset < r && !in_corner(inset, dy, r))
        inset++;
    return inset;
}

/* `corners` picks which corners are rounded: bit 0 top-left, bit 1 top-right,
 * bit 2 bottom-left, bit 3 bottom-right. The rows in the middle of the box are
 * always full width. */
static void round_box_mask(int x, int y, int w, int h, int r, int corners,
                           uint32_t rgb)
{
    if (fb == NULL || w <= 0 || h <= 0)
        return;
    if (r <= 0) { gfx_fill(x, y, w, h, rgb); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { gfx_fill(x, y, w, h, rgb); return; }

    for (int row = 0; row < h; row++) {
        int il = 0, ir = 0;
        if (row < r) {
            int ins = corner_inset(row, r);
            if (corners & 1) il = ins;
            if (corners & 2) ir = ins;
        }
        if (row >= h - r) {
            int ins = corner_inset(h - 1 - row, r);
            if (corners & 4) il = ins;
            if (corners & 8) ir = ins;
        }
        if (il + ir >= w)
            continue;                       /* nothing of this row survives */
        gfx_fill(x + il, y + row, w - il - ir, 1, rgb);
    }
}

void gfx_round_rect(int x, int y, int w, int h, int r, uint32_t rgb)
{
    round_box_mask(x, y, w, h, r, 15, rgb);
}

void gfx_round_top(int x, int y, int w, int h, int r, uint32_t rgb)
{
    round_box_mask(x, y, w, h, r, 3, rgb);
}

void gfx_round_corner(int x, int y, int w, int h, int r, int corners,
                      uint32_t rgb)
{
    round_box_mask(x, y, w, h, r, corners, rgb);
}

void gfx_round_blend_rect(int x, int y, int w, int h, int r, uint32_t rgb,
                          int alpha)
{
    if (fb == NULL || w <= 0 || h <= 0 || alpha <= 0)
        return;
    if (alpha >= 255) { round_box_mask(x, y, w, h, r, 15, rgb); return; }
    if (r <= 0) { gfx_blend_rect(x, y, w, h, rgb, alpha); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        int ins = 0;
        if (row < r) ins = corner_inset(row, r);
        else if (row >= h - r) ins = corner_inset(h - 1 - row, r);
        if (ins * 2 >= w) continue;
        gfx_blend_rect(x + ins, y + row, w - 2 * ins, 1, rgb, alpha);
    }
}

static int gfx_isqrt(int v)
{
    int r = 0, bit = 1 << 15;
    while (bit > v)
        bit >>= 1;
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 1;
    }
    return r;
}

/* Signed distance to a rounded rectangle, blurred outward. Edge bands use the
 * linear distance; only the four corner squares need the square root, so the
 * shadow stays cheap under emulation while every pixel blends once over the
 * wallpaper. */
void gfx_shadow_round(int x, int y, int w, int h, int r, int spread, int dy,
                      int alpha)
{
    if (fb == NULL || w <= 0 || h <= 0 || spread <= 0 || alpha <= 0)
        return;
    if (r < 0) r = 0;
    int bx0 = x - spread, by0 = y + dy - spread;
    int bx1 = x + w + spread, by1 = y + h + dy + spread;
    if (bx0 < cl_x0) bx0 = cl_x0;
    if (by0 < cl_y0) by0 = cl_y0;
    if (bx1 > cl_x1) bx1 = cl_x1;
    if (by1 > cl_y1) by1 = cl_y1;
    if (bx0 >= bx1 || by0 >= by1)
        return;

    int cx = x + w / 2, cy = y + dy + h / 2;
    int hx = w / 2 - r, hy = h / 2 - r;
    if (hx < 0) hx = 0;
    if (hy < 0) hy = 0;
    int denom = spread * spread;

    for (int py = by0; py < by1; py++) {
        uint32_t *line = tgt != NULL
            ? tgt + (uint32_t)py * (uint32_t)tgt_stride
            : (uint32_t *)fb + (uint32_t)py * stride_px;
        int ddy = py - cy;
        if (ddy < 0) ddy = -ddy;
        int ay = ddy - hy;
        for (int px = bx0; px < bx1; px++) {
            int ddx = px - cx;
            if (ddx < 0) ddx = -ddx;
            int ax = ddx - hx;
            int sdf;
            if (ax <= 0 && ay <= 0)
                continue;                   /* inside: the window covers it */
            if (ay <= 0)
                sdf = ax - r;
            else if (ax <= 0)
                sdf = ay - r;
            else
                sdf = gfx_isqrt(ax * ax + ay * ay) - r;
            if (sdf <= 0 || sdf >= spread)
                continue;
            int t = spread - sdf;
            int a = alpha * t * t / denom;
            if (a <= 0)
                continue;
            uint32_t d = line[px];
            int dr = (int)((d >> 16) & 0xFF);
            int dg = (int)((d >> 8) & 0xFF);
            int db = (int)(d & 0xFF);
            dr = (dr * (255 - a) + 127) / 255;
            dg = (dg * (255 - a) + 127) / 255;
            db = (db * (255 - a) + 127) / 255;
            line[px] = gfx_rgb((uint8_t)dr, (uint8_t)dg, (uint8_t)db);
        }
    }
}

void gfx_blit_surface(const uint32_t *src, int x, int y, int w, int h, int stride)
{
    if (fb == NULL || src == NULL || w <= 0 || h <= 0)
        return;

    int x0 = x < cl_x0 ? cl_x0 : x;
    int y0 = y < cl_y0 ? cl_y0 : y;
    int x1 = x + w > cl_x1 ? cl_x1 : x + w;
    int y1 = y + h > cl_y1 ? cl_y1 : y + h;

    int n = x1 - x0;
    if (n <= 0)
        return;
    for (int row = y0; row < y1; row++) {
        const uint32_t *s = src + (uint32_t)(row - y) * (uint32_t)stride
                          + (uint32_t)(x0 - x);
        uint32_t *row_d = tgt != NULL
            ? tgt + (uint32_t)row * (uint32_t)tgt_stride
            : (uint32_t *)fb + (uint32_t)row * stride_px;
        uint32_t *d = row_d + x0;
        /* Two pixels per 64-bit store when the destination is aligned; the
         * wallpaper blit copies 786k pixels at boot under TCG, so halving the
         * store count is measurable. */
        int i = 0;
        if (((uintptr_t)d & 7) != 0) {
            d[0] = s[0];
            i = 1;
        }
        for (; i + 1 < n; i += 2) {
            uint64_t v = ((uint64_t)s[i + 1] << 32) | (uint64_t)s[i];
            *(volatile uint64_t *)(d + i) = v;
        }
        if (i < n)
            d[i] = s[i];
    }
}

/* Colour-keyed surface blit: pixels equal to 0 leave the destination alone.
 * Same clipping and strides as gfx_blit_surface(); used for the cached item
 * icons so a slot redraws with one call instead of 1024 gfx_pixel calls. */
void gfx_blit_surface_key(const uint32_t *src, int x, int y, int w, int h, int stride)
{
    if (fb == NULL || src == NULL || w <= 0 || h <= 0)
        return;

    int x0 = x < cl_x0 ? cl_x0 : x;
    int y0 = y < cl_y0 ? cl_y0 : y;
    int x1 = x + w > cl_x1 ? cl_x1 : x + w;
    int y1 = y + h > cl_y1 ? cl_y1 : y + h;

    for (int row = y0; row < y1; row++) {
        const uint32_t *s = src + (uint32_t)(row - y) * (uint32_t)stride
                          + (uint32_t)(x0 - x);
        uint32_t *d = tgt != NULL
            ? tgt + (uint32_t)row * (uint32_t)tgt_stride
            : (uint32_t *)fb + (uint32_t)row * stride_px;
        for (int col = x0; col < x1; col++) {
            if (*s) d[col] = *s;
            s++;
        }
    }
}

void gfx_blit_surface_scaled(const uint32_t *src, int w, int h,
                             int dx, int dy, int dw, int dh)
{
    if (fb == NULL || src == NULL || w <= 0 || h <= 0 || dw <= 0 || dh <= 0)
        return;

    int x0 = dx < cl_x0 ? cl_x0 : dx;
    int y0 = dy < cl_y0 ? cl_y0 : dy;
    int x1 = dx + dw > cl_x1 ? cl_x1 : dx + dw;
    int y1 = dy + dh > cl_y1 ? cl_y1 : dy + dh;
    if (x1 <= x0 || y1 <= y0)
        return;

    int sxs = x0 - dx, sys = y0 - dy;
    /* Video frames and icons are often upscaled by an exact integer factor
     * (128x72 -> 512x288). Replicating each source pixel beats recomputing
     * the fixed-point index for every output pixel, which matters under the
     * emulated CPU where the compositor is the frame cost. */
    if (dw % w == 0 && dh % h == 0) {
        int scale_x = dw / w, scale_y = dh / h;
        if (scale_x >= 1 && scale_x <= 16 && scale_y >= 1 && scale_y <= 16) {
            for (int row = y0; row < y1; row++) {
                const uint32_t *s = src + (size_t)((row - dy) / scale_y) * (size_t)w;
                uint32_t *d = tgt != NULL
                    ? tgt + (uint32_t)row * (uint32_t)tgt_stride
                    : (uint32_t *)fb + (uint32_t)row * stride_px;
                int col = x0;
                int ix = (x0 - dx) / scale_x;
                int rem = scale_x - ((x0 - dx) % scale_x);
                while (col < x1) {
                    uint32_t p = s[ix++];
                    int run = rem;
                    if (col + run > x1) run = x1 - col;
                    rem = scale_x;
                    if (scale_x == 4 && col + 4 <= x1) {
                        d[col] = p; d[col + 1] = p; d[col + 2] = p; d[col + 3] = p;
                        col += 4;
                        continue;
                    }
                    while (run-- > 0)
                        d[col++] = p;
                }
            }
            return;
        }
    }
    uint32_t xstep = (uint32_t)(((uint64_t)w << 16) / (uint64_t)dw);
    uint32_t ystep = (uint32_t)(((uint64_t)h << 16) / (uint64_t)dh);
    uint32_t sy = (uint32_t)sys * ystep;
    for (int row = y0; row < y1; row++, sy += ystep) {
        const uint32_t *s = src + (size_t)(sy >> 16) * (size_t)w;
        uint32_t sx = (uint32_t)sxs * xstep;
        uint32_t *d = tgt != NULL ? tgt + (uint32_t)row * (uint32_t)tgt_stride
                                  : (uint32_t *)fb + (uint32_t)row * stride_px;
        for (int col = x0; col < x1; col++, sx += xstep)
            d[col] = s[sx >> 16];
    }
}

void gfx_blit_surface_rect(const uint32_t *src, int stride,
                           int sx, int sy, int w, int h,
                           int dx, int dy)
{
    if (fb == NULL || src == NULL || w <= 0 || h <= 0)
        return;

    int x0 = dx < cl_x0 ? cl_x0 : dx;
    int y0 = dy < cl_y0 ? cl_y0 : dy;
    int x1 = dx + w > cl_x1 ? cl_x1 : dx + w;
    int y1 = dy + h > cl_y1 ? cl_y1 : dy + h;

    int n = x1 - x0;
    if (n <= 0)
        return;
    for (int row = y0; row < y1; row++) {
        const uint32_t *s = src + (uint32_t)(sy + (row - dy)) * (uint32_t)stride
                          + (uint32_t)(sx + (x0 - dx));
        uint32_t *row_d = tgt != NULL
            ? tgt + (uint32_t)row * (uint32_t)tgt_stride
            : (uint32_t *)fb + (uint32_t)row * stride_px;
        uint32_t *d = row_d + x0;
        int i = 0;
        if (((uintptr_t)d & 7) != 0) {
            d[0] = s[0];
            i = 1;
        }
        for (; i + 1 < n; i += 2) {
            uint64_t v = ((uint64_t)s[i + 1] << 32) | (uint64_t)s[i];
            *(volatile uint64_t *)(d + i) = v;
        }
        if (i < n)
            d[i] = s[i];
    }
}

/* --- 5x7 font ---------------------------------------------------------- */

struct glyph {
    char    c;
    uint8_t rows[7];   /* bit 4 = leftmost column */
};

static const struct glyph font[] = {
    {'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'B', {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
    {'C', {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
    {'D', {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}},
    {'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
    {'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'G', {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
    {'H', {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'I', {0x1F,0x04,0x04,0x04,0x04,0x04,0x1F}},
    {'J', {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
    {'K', {0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
    {'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
    {'N', {0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
    {'O', {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'Q', {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
    {'R', {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
    {'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
    {'T', {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
    {'U', {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
    {'V', {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
    {'W', {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
    {'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
    {'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
    {'1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2', {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},
    {'3', {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
    {'4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
    {'5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
    {'6', {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},
    {'7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
    {'8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
    {'9', {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
    {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    {':', {0x00,0x04,0x04,0x00,0x04,0x04,0x00}},
    {'-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
    {'.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
    {'!', {0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
    /* Appended after ' ' on purpose: glyph_for() falls back to font[36],
     * which must stay the space. Every character the UI writes must be in
     * this table — an unknown one silently becomes a blank, which is how
     * "/bin/hello" ended up printed as "  BIN  HELLO".
     * Punctuation the kernel actually prints: , / + ' ( )
     */
    {',', {0x00,0x00,0x00,0x00,0x0C,0x04,0x08}},
    {'/', {0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
    {'+', {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
    {'\'', {0x04,0x04,0x08,0x00,0x00,0x00,0x00}},
    {'(', {0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
    {')', {0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
    {'*', {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}},
    /* The accents French words actually carry. The cell is seven rows and a
     * capital fills all seven, so an accented letter spends its top two rows on
     * the mark and squeezes the body into five: readable at scale 1 and 2, which
     * is the only scale the chrome draws at. Keyed by the uppercase Latin-1 code
     * point — decode_utf8() hands that back for the two bytes the source file
     * holds, and fold_accent() brings a lowercase one to the same row. Without
     * these the interface says "SYSTEME ECRIT": a desktop that announces, in the
     * middle of its own French labels, that it is not really French. */
    {(char)0xC9, {0x08,0x10,0x1F,0x10,0x1E,0x10,0x1F}},   /* É é */
    {(char)0xC8, {0x10,0x08,0x1F,0x10,0x1E,0x10,0x1F}},   /* È è */
    {(char)0xCA, {0x04,0x0A,0x1F,0x10,0x1E,0x10,0x1F}},   /* Ê ê */
    {(char)0xC0, {0x10,0x08,0x0E,0x11,0x1F,0x11,0x11}},   /* À à */
    {(char)0xD9, {0x10,0x08,0x11,0x11,0x11,0x11,0x0E}},   /* Ù ù */
    {(char)0xC7, {0x00,0x0E,0x11,0x10,0x11,0x0E,0x06}},   /* Ç ç */
};

/* Latin-1 puts an accented capital exactly 0x20 below its lowercase, the same
 * offset ASCII uses for a-z; '÷' and 'ð' fold too and simply come out blank, as
 * they already did. One rule, and every accent the table holds can be typed in
 * either case. */
static char fold_accent(char c)
{
    unsigned char u = (unsigned char)c;
    if (u >= 0xE0 && u <= 0xFC)
        u = (unsigned char)(u - 0x20);
    return (char)u;
}

static const uint8_t *glyph_for(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');       /* uppercase-only font */
    else
        c = fold_accent(c);

    for (size_t i = 0; i < sizeof font / sizeof font[0]; i++)
        if (font[i].c == c)
            return font[i].rows;

    return font[36].rows;                /* unknown -> space */
}

/* The source files are UTF-8, so an accented letter reaches the kernel as two
 * bytes: a 110xxxxx lead followed by a 10xxxxxx continuation. Decode the pair
 * back to the code point the table above is keyed by and step over both; any
 * other byte is passed through as itself, which is what it always was. Three-
 * byte sequences are not passed through as one glyph — they land as the blanks
 * they used to land as, and nothing in this interface needs them.
 *
 * The point is that a label in this repository can be spelled the way French
 * spells it. The alternative was writing "SYST\xC8ME" in the source and calling
 * it readable. */
static const char *decode_utf8(const char *s, char *cp)
{
    unsigned char c = (unsigned char)*s;

    if ((c & 0xE0) == 0xC0 && s[1] != '\0' &&
        ((unsigned char)s[1] & 0xC0) == 0x80) {
        int v = ((c & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F);
        *cp = (char)((v >= 0x80 && v <= 0xFF) ? v : ' ');
        return s + 2;
    }
    *cp = (char)c;
    return s + 1;
}

void gfx_text(int x, int y, const char *s, uint32_t rgb, int scale)
{
    if (scale < 1)
        scale = 1;
    if (fb == NULL || s == NULL)
        return;
    uint32_t *base = tgt != NULL ? tgt : (uint32_t *)fb;
    int st = tgt != NULL ? tgt_stride : (int)stride_px;

    int cx = x;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const uint8_t *rows = glyph_for(cp);
        for (int row = 0; row < 7; row++) {
            uint8_t bits = rows[row];
            if (bits == 0)
                continue;
            int by = y + row * scale;
            int py0 = by < cl_y0 ? cl_y0 : by;
            int py1 = by + scale > cl_y1 ? cl_y1 : by + scale;
            if (py1 <= py0)
                continue;
            for (int col = 0; col < 5; col++) {
                if (!(bits & (0x10 >> col)))
                    continue;
                int bx = cx + col * scale;
                int px0 = bx < cl_x0 ? cl_x0 : bx;
                int px1 = bx + scale > cl_x1 ? cl_x1 : bx + scale;
                for (int py = py0; py < py1; py++) {
                    uint32_t *d = base + (uint32_t)py * (uint32_t)st;
                    for (int px = px0; px < px1; px++)
                        d[px] = rgb;
                }
            }
        }
        cx += 6 * scale;                 /* 5 columns + 1 of spacing */
    }
}

int gfx_text_width(const char *s, int scale)
{
    if (scale < 1)
        scale = 1;
    int n = 0;
    /* Count cells, not bytes: an accent is one glyph wide, and a label centred
     * on a byte count would sit a pixel or two off its icon. */
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        n++;
    }
    return n == 0 ? 0 : (n * 6 - 1) * scale;
}

/* --- 8x8 chrome font ----------------------------------------------------
 * Same decode, different table: wc_font8 is indexed by the Latin-1 code point
 * decode_utf8() already produces, and its rows run bit 0 = leftmost, the
 * opposite of the 5x7 table above. That is the whole reason this is a second
 * function and not a flag on gfx_text(): one bit order per renderer is a rule
 * a reader can check against a glyph, and a mixed-up one is a font that looks
 * like static.
 *
 * No scale: the chrome draws this at 100%, where one glyph pixel is one screen
 * pixel. A caption is not where a font should be resampled. */
void gfx_text8(int x, int y, const char *s, uint32_t rgb)
{
    if (fb == NULL || s == NULL)
        return;
    uint32_t *base = tgt != NULL ? tgt : (uint32_t *)fb;
    int st = tgt != NULL ? tgt_stride : (int)stride_px;
    int cx = x;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const uint8_t *rows = wc_font8[(unsigned char)cp];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = rows[row];
            if (bits == 0)
                continue;
            int py = y + row;
            if (py < cl_y0 || py >= cl_y1)
                continue;
            uint32_t *d = base + (uint32_t)py * (uint32_t)st;
            int px0 = cx < cl_x0 ? cl_x0 : cx;
            int px1 = cx + 8 > cl_x1 ? cl_x1 : cx + 8;
            for (int px = px0; px < px1; px++)
                if (bits & (1u << (px - cx)))
                    d[px] = rgb;
        }
        cx += 8;
    }
}

int gfx_text8_width(const char *s)
{
    int n = 0;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        n++;
    }
    return n * 8;
}

/* --- proportional UI font ----------------------------------------------
 * Selawik 13 px, rasterised by tools/assets/mkfont.py and blended from its 8-bit
 * coverage. This is the face of the chrome: captions, menus, Explorer,
 * Settings. The 5x7 and 8x8 tables stay for the console and for the two
 * oversized headings, where a fixed grid is the point. */
const struct ui_glyph *ui_glyph_find(uint16_t cp)
{
    int lo = 0, hi = uifont_glyph_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (uifont_glyphs[mid].cp == cp)
            return &uifont_glyphs[mid];
        if (uifont_glyphs[mid].cp < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

/* One coverage sample of a glyph over the composition. The clip is checked
 * here for the same reason gfx_pixel checks it: a glyph half outside a damage
 * box must not write the half that is outside. */
static void gfx_blend_pixel(int x, int y, uint32_t rgb, int alpha)
{
    if (fb == NULL || alpha <= 0 || x < cl_x0 || y < cl_y0 ||
        x >= cl_x1 || y >= cl_y1)
        return;
    uint32_t *p = tgt != NULL
        ? &tgt[(uint32_t)y * (uint32_t)tgt_stride + (uint32_t)x]
        : (uint32_t *)&fb[(uint32_t)y * stride_px + (uint32_t)x];
    uint32_t bg = *p;
    int br = (bg >> 16) & 0xFF, bgc = (bg >> 8) & 0xFF, bb = bg & 0xFF;
    int fr = (rgb >> 16) & 0xFF, fg = (rgb >> 8) & 0xFF, fb2 = rgb & 0xFF;
    int r = br * (255 - alpha) + fr * alpha + 128;
    int g = bgc * (255 - alpha) + fg * alpha + 128;
    int b = bb * (255 - alpha) + fb2 * alpha + 128;
    r = (r + (r >> 8)) >> 8;
    g = (g + (g >> 8)) >> 8;
    b = (b + (b >> 8)) >> 8;
    *p = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* One atlas, one renderer. ui_glyph_find() only searches the 13 px table, so
 * the 20 px face gets its own binary search here rather than a second copy of
 * the loop. */
static const struct ui_glyph *glyph_in(const struct ui_glyph *tab, int n, uint16_t cp)
{
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (tab[mid].cp == cp)
            return &tab[mid];
        if (tab[mid].cp < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

static void text_atlas(int x, int y, const char *s, uint32_t rgb,
                       const struct ui_glyph *tab, int count, const uint8_t *bits0)
{
    if (fb == NULL || s == NULL)
        return;
    uint32_t *base = tgt != NULL ? tgt : (uint32_t *)fb;
    int st = tgt != NULL ? tgt_stride : (int)stride_px;
    int fr = (int)((rgb >> 16) & 0xFF);
    int fg = (int)((rgb >> 8) & 0xFF);
    int fb2 = (int)(rgb & 0xFF);
    int cx = x;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const struct ui_glyph *gl = glyph_in(tab, count, (unsigned char)cp);
        if (gl == NULL) {
            cx += 4;
            continue;
        }
        int gx = cx + gl->ox;
        int gy = y + gl->oy;
        int px0 = gx < cl_x0 ? cl_x0 : gx;
        int px1 = gx + gl->w > cl_x1 ? cl_x1 : gx + gl->w;
        if (px1 > px0) {
            for (int row = 0; row < gl->h; row++) {
                int py = gy + row;
                if (py < cl_y0 || py >= cl_y1)
                    continue;
                const uint8_t *bits = bits0 + gl->off + row * gl->w;
                uint32_t *d = base + (uint32_t)py * (uint32_t)st;
                for (int px = px0; px < px1; px++) {
                    int a = bits[px - gx];
                    if (a <= 0)
                        continue;
                    if (a >= 255) {
                        d[px] = rgb;
                        continue;
                    }
                    uint32_t bg = d[px];
                    int br = (int)((bg >> 16) & 0xFF);
                    int bgc = (int)((bg >> 8) & 0xFF);
                    int bb = (int)(bg & 0xFF);
                    /* (bg*(255-a) + fg*a + 128) / 255 without a divide:
                     * t/255 == (t + (t >> 8)) >> 8 for 0 <= t <= 65536. */
                    int r = br * (255 - a) + fr * a + 128;
                    int g = bgc * (255 - a) + fg * a + 128;
                    int b = bb * (255 - a) + fb2 * a + 128;
                    r = (r + (r >> 8)) >> 8;
                    g = (g + (g >> 8)) >> 8;
                    b = (b + (b >> 8)) >> 8;
                    d[px] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
            }
        }
        cx += gl->adv;
    }
}

static int text_atlas_width(const char *s, const struct ui_glyph *tab, int count)
{
    int w = 0;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const struct ui_glyph *gl = glyph_in(tab, count, (unsigned char)cp);
        w += gl != NULL ? gl->adv : 4;
    }
    return w;
}

static void text_atlas_scaled(int x, int y, const char *s, uint32_t rgb,
                              const struct ui_glyph *tab, int count,
                              const uint8_t *bits0, int pct);
static int text_atlas_scaled_width(const char *s,
                                   const struct ui_glyph *tab, int count, int pct);

static int gfx_text_bad(const char *s, const char *fn, void *ra)
{
    if (s == NULL)
        return 1;
    if ((uint64_t)(uintptr_t)s >= 0xffffffff80000000ULL)
        return 0;
    serial_write("gfx: bad text ptr ");
    serial_write_hex((uint64_t)(uintptr_t)s);
    serial_write(" fn=");
    serial_write(fn);
    serial_write(" ra=");
    serial_write_hex((uint64_t)(uintptr_t)ra);
    serial_write("\n");
    return 1;
}

void gfx_text_ui(int x, int y, const char *s, uint32_t rgb)
{
    if (gfx_text_bad(s, "ui", __builtin_return_address(0)))
        return;
    if (ui_text_scale != 100) {
        text_atlas_scaled(x, y, s, rgb, uifont_glyphs, uifont_glyph_count,
                          uifont_bitmap, ui_text_scale);
        return;
    }
    text_atlas(x, y, s, rgb, uifont_glyphs, uifont_glyph_count, uifont_bitmap);
}

int gfx_text_ui_width(const char *s)
{
    if (ui_text_scale != 100)
        return text_atlas_scaled_width(s, uifont_glyphs, uifont_glyph_count,
                                       ui_text_scale);
    return text_atlas_width(s, uifont_glyphs, uifont_glyph_count);
}

void gfx_text_ui_bold(int x, int y, const char *s, uint32_t rgb)
{
    gfx_text_ui(x, y, s, rgb);
    int dx = (ui_text_scale + 50) / 100;
    if (dx < 1) dx = 1;
    gfx_text_ui(x + dx, y, s, rgb);
}

int gfx_text_ui_bold_width(const char *s)
{
    int dx = (ui_text_scale + 50) / 100;
    if (dx < 1) dx = 1;
    return gfx_text_ui_width(s) + dx;
}

void gfx_text_ui_big(int x, int y, const char *s, uint32_t rgb)
{
    if (ui_text_scale != 100) {
        text_atlas_scaled(x, y, s, rgb, uifont20_glyphs, uifont20_glyph_count,
                          uifont20_bitmap, ui_text_scale);
        return;
    }
    text_atlas(x, y, s, rgb, uifont20_glyphs, uifont20_glyph_count, uifont20_bitmap);
}

int gfx_text_ui_big_width(const char *s)
{
    if (ui_text_scale != 100)
        return text_atlas_scaled_width(s, uifont20_glyphs, uifont20_glyph_count,
                                       ui_text_scale);
    return text_atlas_width(s, uifont20_glyphs, uifont20_glyph_count);
}

static void text_atlas_scaled(int x, int y, const char *s, uint32_t rgb,
                              const struct ui_glyph *tab, int count,
                              const uint8_t *bits0, int pct)
{
    if (pct < 25) pct = 25;
    if (pct > 400) pct = 400;
    int cx = x;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const struct ui_glyph *gl = glyph_in(tab, count, (unsigned char)cp);
        if (gl == NULL) {
            int adv = (4 * pct + 50) / 100;
            cx += adv < 1 ? 1 : adv;
            continue;
        }
        for (int row = 0; row < gl->h; row++) {
            const uint8_t *bits = bits0 + gl->off + row * gl->w;
            int y0 = y + (gl->oy + row) * pct / 100;
            int y1 = y + (gl->oy + row + 1) * pct / 100;
            if (y1 <= y0) y1 = y0 + 1;
            for (int col = 0; col < gl->w; col++) {
                int a = bits[col];
                if (a <= 0) continue;
                int x0 = cx + (gl->ox + col) * pct / 100;
                int x1 = cx + (gl->ox + col + 1) * pct / 100;
                if (x1 <= x0) x1 = x0 + 1;
                for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++)
                        gfx_blend_pixel(xx, yy, rgb, a);
            }
        }
        int adv = (gl->adv * pct + 50) / 100;
        cx += adv < 1 ? 1 : adv;
    }
}

static int text_atlas_scaled_width(const char *s,
                                   const struct ui_glyph *tab, int count, int pct)
{
    if (pct < 25) pct = 25;
    if (pct > 400) pct = 400;
    int w = 0;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        const struct ui_glyph *gl = glyph_in(tab, count, (unsigned char)cp);
        int adv = ((gl != NULL ? gl->adv : 4) * pct + 50) / 100;
        w += adv < 1 ? 1 : adv;
    }
    return w;
}

void gfx_text_ui_scaled(int x, int y, const char *s, uint32_t rgb, int pct)
{
    if (pct == 100) { text_atlas(x, y, s, rgb, uifont_glyphs, uifont_glyph_count, uifont_bitmap); return; }
    text_atlas_scaled(x, y, s, rgb, uifont_glyphs, uifont_glyph_count, uifont_bitmap, pct);
}

int gfx_text_ui_scaled_width(const char *s, int pct)
{
    if (pct == 100) return text_atlas_width(s, uifont_glyphs, uifont_glyph_count);
    return text_atlas_scaled_width(s, uifont_glyphs, uifont_glyph_count, pct);
}

void gfx_text_ui_big_scaled(int x, int y, const char *s, uint32_t rgb, int pct)
{
    if (pct == 100) { text_atlas(x, y, s, rgb, uifont20_glyphs, uifont20_glyph_count, uifont20_bitmap); return; }
    text_atlas_scaled(x, y, s, rgb, uifont20_glyphs, uifont20_glyph_count, uifont20_bitmap, pct);
}

int gfx_text_ui_big_scaled_width(const char *s, int pct)
{
    if (pct == 100) return text_atlas_width(s, uifont20_glyphs, uifont20_glyph_count);
    return text_atlas_scaled_width(s, uifont20_glyphs, uifont20_glyph_count, pct);
}

void gfx_text_mono(int x, int y, const char *s, uint32_t rgb)
{
    text_atlas(x, y, s, rgb, monofont_glyphs, monofont_glyph_count,
               monofont_bitmap);
}

int gfx_text_mono_width(const char *s)
{
    int n = 0;
    if (s == NULL)
        return 0;
    for (; *s != '\0'; ) {
        char cp;
        s = decode_utf8(s, &cp);
        n++;
    }
    return n * GFX_MONO_ADVANCE;
}

void gfx_text_ui_bold_scaled(int x, int y, const char *s, uint32_t rgb, int pct)
{
    gfx_text_ui_scaled(x, y, s, rgb, pct);
    int dx = (pct + 50) / 100;
    if (dx < 1) dx = 1;
    gfx_text_ui_scaled(x + dx, y, s, rgb, pct);
}

int gfx_text_ui_bold_scaled_width(const char *s, int pct)
{
    int dx = (pct + 50) / 100;
    if (dx < 1) dx = 1;
    return gfx_text_ui_scaled_width(s, pct) + dx;
}

/* --- icons ------------------------------------------------------------- */
void gfx_blit_argb(const uint32_t *px, int size, int x, int y)
{
    if (px == NULL)
        return;
    for (int row = 0; row < size; row++) {
        for (int col = 0; col < size; col++) {
            uint32_t p = px[row * size + col];
            int a = (int)(p >> 24);
            if (a > 0)
                gfx_blend_pixel(x + col, y + row, p & 0xFFFFFFu, a);
        }
    }
}

/* The same icon, painted in one colour: only the alpha of every pixel is
 * used. The Windows symbol glyphs (the caption marks, the chevrons, the Wi-Fi
 * fan) are masks by nature - the operating system draws them black on a light
 * title bar and white on the red close button - so the shell stores one mask
 * and picks the colour here instead of shipping a recoloured copy per state. */
void gfx_blit_argb_tint(const uint32_t *px, int size, int x, int y, uint32_t rgb)
{
    if (px == NULL)
        return;
    for (int row = 0; row < size; row++) {
        for (int col = 0; col < size; col++) {
            int a = (int)(px[row * size + col] >> 24);
            if (a > 0)
                gfx_blend_pixel(x + col, y + row, rgb, a);
        }
    }
}

/* One resampled icon pixel: `sa` is the summed alpha weight and sr/sg/sb
 * the same weights already multiplied by the pixel colour, so averaging is
 * done premultiplied and transparent edges do not bleed black. */
static void icon_resample_pixel(int x, int y, uint32_t sa, uint32_t sr,
                                uint32_t sg, uint32_t sb, uint32_t total,
                                uint32_t tint, int use_tint)
{
    if (sa == 0 || total == 0)
        return;
    int a = (int)((sa + total / 2) / total);
    if (a <= 0)
        return;
    if (a > 255) a = 255;
    uint32_t rgb;
    if (use_tint) {
        rgb = tint & 0xFFFFFFu;
    } else {
        uint32_t r = ((sr + sa / 2) / sa) & 0xFFu;
        uint32_t g = ((sg + sa / 2) / sa) & 0xFFu;
        uint32_t b = ((sb + sa / 2) / sa) & 0xFFu;
        rgb = (r << 16) | (g << 8) | b;
    }
    gfx_blend_pixel(x, y, rgb, a);
}

/* The icon tables are stored at 16/24/32/48/64 px only. A caller asking for
 * 44, 56, 40, 20 or 14 px still gets one of those arrays, so the source side
 * and the destination box are two different numbers. Shrinking now averages
 * the area each destination pixel covers (alpha-weighted), instead of
 * dropping rows with nearest-neighbour sampling: a 48 px icon painted at
 * 44 px stays sharp without the jagged, pixelated edges that made tiles,
 * Explorer rows and Start tiles look noisy. Enlarging past 64 px uses
 * bilinear interpolation between pixel centres. */
static void gfx_blit_argb_scaled(const uint32_t *px, int src, int x, int y,
                                int dst, uint32_t tint, int use_tint)
{
    if (px == NULL || src <= 0 || dst <= 0)
        return;
    if (src >= dst) {
        uint32_t total = (uint32_t)(src * src);
        for (int row = 0; row < dst; row++) {
            int sy0 = row * src, sy1 = sy0 + src;
            int iy0 = sy0 / dst, iy1 = (sy1 - 1) / dst;
            for (int col = 0; col < dst; col++) {
                int sx0 = col * src, sx1 = sx0 + src;
                int ix0 = sx0 / dst, ix1 = (sx1 - 1) / dst;
                uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
                for (int sy = iy0; sy <= iy1; sy++) {
                    int top = sy * dst > sy0 ? sy * dst : sy0;
                    int bot = (sy + 1) * dst < sy1 ? (sy + 1) * dst : sy1;
                    uint32_t wy = (uint32_t)(bot - top);
                    const uint32_t *s = px + sy * src;
                    for (int sx = ix0; sx <= ix1; sx++) {
                        int left = sx * dst > sx0 ? sx * dst : sx0;
                        int right = (sx + 1) * dst < sx1 ? (sx + 1) * dst : sx1;
                        uint32_t w = wy * (uint32_t)(right - left);
                        uint32_t p = s[sx];
                        uint32_t a = p >> 24;
                        if (a == 0)
                            continue;
                        sa += a * w;
                        sr += ((p >> 16) & 0xFFu) * a * w;
                        sg += ((p >> 8) & 0xFFu) * a * w;
                        sb += (p & 0xFFu) * a * w;
                    }
                }
                icon_resample_pixel(x + col, y + row, sa, sr, sg, sb, total,
                                    tint, use_tint);
            }
        }
        return;
    }
    for (int row = 0; row < dst; row++) {
        int fy = ((2 * row + 1) * src * 128) / dst - 128;
        if (fy < 0) fy = 0;
        if (fy > (src - 1) * 256) fy = (src - 1) * 256;
        int y0 = fy >> 8, ty = fy & 255;
        int y1 = y0 + 1 < src ? y0 + 1 : y0;
        for (int col = 0; col < dst; col++) {
            int fx = ((2 * col + 1) * src * 128) / dst - 128;
            if (fx < 0) fx = 0;
            if (fx > (src - 1) * 256) fx = (src - 1) * 256;
            int x0 = fx >> 8, tx = fx & 255;
            int x1 = x0 + 1 < src ? x0 + 1 : x0;
            uint32_t p00 = px[y0 * src + x0], p01 = px[y0 * src + x1];
            uint32_t p10 = px[y1 * src + x0], p11 = px[y1 * src + x1];
            uint32_t w00 = (uint32_t)((256 - tx) * (256 - ty));
            uint32_t w01 = (uint32_t)(tx * (256 - ty));
            uint32_t w10 = (uint32_t)((256 - tx) * ty);
            uint32_t w11 = (uint32_t)(tx * ty);
            uint32_t sa = (p00 >> 24) * w00 + (p01 >> 24) * w01 +
                          (p10 >> 24) * w10 + (p11 >> 24) * w11;
            uint32_t sr = ((p00 >> 16) & 0xFFu) * (p00 >> 24) * w00 +
                          ((p01 >> 16) & 0xFFu) * (p01 >> 24) * w01 +
                          ((p10 >> 16) & 0xFFu) * (p10 >> 24) * w10 +
                          ((p11 >> 16) & 0xFFu) * (p11 >> 24) * w11;
            uint32_t sg = ((p00 >> 8) & 0xFFu) * (p00 >> 24) * w00 +
                          ((p01 >> 8) & 0xFFu) * (p01 >> 24) * w01 +
                          ((p10 >> 8) & 0xFFu) * (p10 >> 24) * w10 +
                          ((p11 >> 8) & 0xFFu) * (p11 >> 24) * w11;
            uint32_t sb = (p00 & 0xFFu) * (p00 >> 24) * w00 +
                          (p01 & 0xFFu) * (p01 >> 24) * w01 +
                          (p10 & 0xFFu) * (p10 >> 24) * w10 +
                          (p11 & 0xFFu) * (p11 >> 24) * w11;
            icon_resample_pixel(x + col, y + row, sa, sr, sg, sb, 65536u,
                                tint, use_tint);
        }
    }
}

void gfx_blit_icon(int id, int size, int x, int y)
{
    int side = wc_icon_side(size);
    const uint32_t *px = wc_icon_pixels((enum wc_icon)id, size);
    if (side == size)
        gfx_blit_argb(px, size, x, y);
    else
        gfx_blit_argb_scaled(px, side, x, y, size, 0, 0);
}

void gfx_blit_icon_tint(int id, int size, int x, int y, uint32_t rgb)
{
    int side = wc_icon_side(size);
    const uint32_t *px = wc_icon_pixels((enum wc_icon)id, size);
    if (side == size)
        gfx_blit_argb_tint(px, size, x, y, rgb);
    else
        gfx_blit_argb_scaled(px, side, x, y, size, rgb, 1);
}

/* Text that must never run out of its box: print it if it fits, otherwise cut
 * it and end it with three dots. Windows sets an ellipsis where a name is too
 * long for its column; the 5x7 and Selawik atlases have no U+2026, so the
 * three dots are the same characters at the same size. A cut never lands in
 * the middle of a UTF-8 sequence, or "Téléchargements" would lose its last
 * accented character and print a stray byte. */
void gfx_text_ui_ellipsis(int x, int y, const char *s, int maxw, uint32_t rgb)
{
    char buf[160];
    int n = 0;

    if (gfx_text_bad(s, "ell", __builtin_return_address(0)))
        return;
    if (maxw <= 0)
        return;
    if (gfx_text_ui_width(s) <= maxw) {
        gfx_text_ui(x, y, s, rgb);
        return;
    }
    int room = maxw - gfx_text_ui_width("...");
    while (s[n] != '\0' && n < (int)sizeof buf - 4) {
        buf[n] = s[n];
        buf[n + 1] = '\0';
        if (gfx_text_ui_width(buf) > room)
            break;
        n++;
    }
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
        n--;
    buf[n] = '.';
    buf[n + 1] = '.';
    buf[n + 2] = '.';
    buf[n + 3] = '\0';
    gfx_text_ui(x, y, buf, rgb);
}

/* --- acrylic blur ------------------------------------------------------ */
/* A 5x5 box blur, horizontal then vertical, in place. It runs on the composed
 * pixels behind a panel, so a translucent menu has something soft to let
 * through. The writes stay inside the clip: a partial repaint blurs only the
 * part it is about to cover. */
/* Real separable Gaussian blur: real Gaussian weights (sigma = radius / 3),
 * a horizontal pass then a vertical pass. Radius is adjustable from Settings. */
static int blur_radius = 4;
static const uint16_t gauss_k[13][25] = {
    { 0 },
    { 712, 64112, 712 },
    { 436, 12729, 39206, 12729, 436 },
    { 291, 3539, 15862, 26152, 15862, 3539, 291 },
    { 218, 1561, 6370, 14810, 19618, 14810, 6370, 1561, 218 },
    { 174, 881, 3107, 7642, 13114, 15700, 13114, 7642, 3107, 881, 174 },
    { 145, 575, 1771, 4248, 7937, 11548, 13088, 11548, 7937, 4248, 1771, 575, 145 },
    { 125, 411, 1129, 2581, 4909, 7770, 10234, 11218, 10234, 7770, 4909, 2581, 1129, 411, 125 },
    { 109, 313, 781, 1693, 3187, 5214, 7411, 9151, 9818, 9151, 7411, 5214, 3187, 1693, 781, 313, 109 },
    { 97, 249, 574, 1181, 2176, 3588, 5294, 6989, 8256, 8728, 8256, 6989, 5294, 3588, 2176, 1181, 574, 249, 97 },
    { 87, 205, 441, 866, 1555, 2550, 3824, 5240, 6562, 7510, 7856, 7510, 6562, 5240, 3824, 2550, 1555, 866, 441, 205, 87 },
    { 79, 173, 351, 661, 1155, 1872, 2819, 3939, 5111, 6155, 6882, 7142, 6882, 6155, 5111, 3939, 2819, 1872, 1155, 661, 351, 173, 79 },
    { 73, 149, 288, 521, 886, 1416, 2126, 2998, 3971, 4942, 5778, 6346, 6548, 6346, 5778, 4942, 3971, 2998, 2126, 1416, 886, 521, 288, 149, 73 },
};

void gfx_blur_set_radius(int r)
{
    if (r < 1) r = 1;
    if (r > 12) r = 12;
    blur_radius = r;
}

int gfx_blur_radius(void) { return blur_radius; }

void gfx_blur_rect(int x, int y, int w, int h)
{
    if (tgt == NULL || w <= 0 || h <= 0)
        return;

    int x0 = x < cl_x0 ? cl_x0 : x;
    int y0 = y < cl_y0 ? cl_y0 : y;
    int x1 = x + w > cl_x1 ? cl_x1 : x + w;
    int y1 = y + h > cl_y1 ? cl_y1 : y + h;
    if (x0 >= x1 || y0 >= y1)
        return;

    static uint32_t in[2048];
    const int lim_x = x1 - x0 < 2048 ? x1 - x0 : 2048;
    const int lim_y = y1 - y0 < 2048 ? y1 - y0 : 2048;
    int r = blur_radius;
    const uint16_t *kw = gauss_k[r];

    /* Horizontal pass. */
    for (int row = y0; row < y0 + lim_y; row++) {
        uint32_t *p = tgt + (uint32_t)row * (uint32_t)tgt_stride;
        for (int col = 0; col < lim_x; col++)
            in[col] = p[x0 + col];
        for (int col = 0; col < lim_x; col++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = col + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_x) idx = lim_x - 1;
                uint32_t q = in[idx];
                uint32_t wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            p[x0 + col] = ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
    }

    /* Vertical pass. */
    for (int col = x0; col < x1; col++) {
        for (int row = 0; row < lim_y; row++)
            in[row] = tgt[(uint32_t)(y0 + row) * (uint32_t)tgt_stride + col];
        for (int row = 0; row < lim_y; row++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = row + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_y) idx = lim_y - 1;
                uint32_t q = in[idx];
                uint32_t wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            tgt[(uint32_t)(y0 + row) * (uint32_t)tgt_stride + col] =
                ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
    }
}

/* Real separable Gaussian blur on a standalone tightly packed buffer
 * (row-major, width w, height h): horizontal pass then vertical pass with
 * clamped edges. Used by the quarter-resolution local backdrop cache. */
static void gfx_blur_buffer_gauss(uint32_t *buf, int w, int h, int r)
{
    if (buf == NULL || w <= 0 || h <= 0)
        return;
    if (r < 1) r = 1;
    if (r > 12) r = 12;
    static uint32_t line[2048];
    const int lim_x = w < 2048 ? w : 2048;
    const int lim_y = h < 2048 ? h : 2048;
    const uint16_t *kw = gauss_k[r];
    const int taps = 2 * r + 1;

    /* Pass horizontal : coeur sans test de bord (pointeur direct), bords
     * gauche/droite avec echantillonnage clampe. */
    for (int row = 0; row < h; row++) {
        uint32_t *p = buf + (uint32_t)row * (uint32_t)w;
        for (int col = 0; col < lim_x; col++)
            line[col] = p[col];
        int a = r < lim_x ? r : lim_x;
        int b = lim_x - r; if (b < a) b = a;
        for (int col = 0; col < a; col++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = col + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_x) idx = lim_x - 1;
                uint32_t q = line[idx], wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            p[col] = ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
        for (int col = a; col < b; col++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            const uint32_t *q = line + col - r;
            for (int k = 0; k < taps; k++) {
                uint32_t v = q[k], wt = kw[k];
                rs += ((v >> 16) & 0xFF) * wt;
                gs += ((v >> 8) & 0xFF) * wt;
                bs += (v & 0xFF) * wt;
            }
            p[col] = ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
        for (int col = b; col < lim_x; col++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = col + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_x) idx = lim_x - 1;
                uint32_t q = line[idx], wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            p[col] = ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
    }

    /* Pass vertical : meme decoupage en lignes interieures / bords. */
    for (int col = 0; col < w; col++) {
        for (int row = 0; row < lim_y; row++)
            line[row] = buf[(uint32_t)row * (uint32_t)w + col];
        int a = r < lim_y ? r : lim_y;
        int b = lim_y - r; if (b < a) b = a;
        for (int row = 0; row < a; row++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = row + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_y) idx = lim_y - 1;
                uint32_t q = line[idx], wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            buf[(uint32_t)row * (uint32_t)w + col] =
                ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
        for (int row = a; row < b; row++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            const uint32_t *q = line + row - r;
            for (int k = 0; k < taps; k++) {
                uint32_t v = q[k], wt = kw[k];
                rs += ((v >> 16) & 0xFF) * wt;
                gs += ((v >> 8) & 0xFF) * wt;
                bs += (v & 0xFF) * wt;
            }
            buf[(uint32_t)row * (uint32_t)w + col] =
                ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
        for (int row = b; row < lim_y; row++) {
            uint32_t rs = 0, gs = 0, bs = 0;
            for (int k = -r; k <= r; k++) {
                int idx = row + k;
                if (idx < 0) idx = 0;
                else if (idx >= lim_y) idx = lim_y - 1;
                uint32_t q = line[idx], wt = kw[k + r];
                rs += ((q >> 16) & 0xFF) * wt;
                gs += ((q >> 8) & 0xFF) * wt;
                bs += (q & 0xFF) * wt;
            }
            buf[(uint32_t)row * (uint32_t)w + col] =
                ((rs >> 16) << 16) | ((gs >> 16) << 8) | (bs >> 16);
        }
    }
}

void gfx_local_backdrop_ex(const uint32_t *src, int src_stride,
                           const uint32_t *above, const int *above_rects,
                           int above_n,
                           int x, int y, int w, int h, int offx, int offy,
                           int bx0, int by0, int bx1, int by1,
                           uint32_t *dst, int dst_stride)
{
    if (dst == NULL || w <= 0 || h <= 0 || dst_stride <= 0)
        return;
    if (src == NULL) {
        if (tgt == NULL) return;
        src = tgt; src_stride = tgt_stride;
    }
    if (src_stride <= 0)
        return;
    int SW = gfx_width(), SH = gfx_height();
    if (SW <= 0 || SH <= 0)
        return;
    /* Clamp the sampling bounds to the monitor that owns this window, so a
     * window crossing a boundary samples its own screen's backdrop. */
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > SW) bx1 = SW;
    if (by1 > SH) by1 = SH;
    if (bx1 <= bx0) { bx0 = 0; bx1 = SW; }
    if (by1 <= by0) { by0 = 0; by1 = SH; }

    int r = blur_radius;
    if (r < 1) r = 1;
    if (r > 12) r = 12;
    int mar = r;
    /* Full resolution: one pixel of margin per blur radius, so the Gaussian
     * reads real pixels outside the window rectangle instead of smearing its
     * own clamped edge. */
    int lw = w + 2 * mar, lh = h + 2 * mar;
    if (lw <= 0 || lh <= 0 || lw > 2048 || lh > 2048)
        return;

    /* Reused across frames so the compositor never allocates per window. */
    static uint32_t *full;
    static int full_cap;
    int need = lw * lh;
    if (need > full_cap) {
        uint32_t *nf = (uint32_t *)kmalloc((size_t)need * 4);
        if (nf == NULL)
            return;
        if (full != NULL)
            kfree(full);
        full = nf;
        full_cap = need;
    }

    for (int row = 0; row < lh; row++) {
        int sy = y - mar + row - offy;
        if (sy < by0) sy = by0;
        if (sy >= by1) sy = by1 - 1;
        const uint32_t *srow = src + (uint32_t)sy * (uint32_t)src_stride;
        const uint32_t *arow = (above != NULL && above_n > 0)
                                   ? above + (uint32_t)sy * (uint32_t)SW : NULL;
        uint32_t *lrow = full + (uint32_t)row * (uint32_t)lw;
        for (int col = 0; col < lw; col++) {
            int sx = x - mar + col - offx;
            if (sx < bx0) sx = bx0;
            if (sx >= bx1) sx = bx1 - 1;
            uint32_t v = srow[sx];
            if (arow != NULL) {
                for (int k = 0; k < above_n; k++) {
                    int ax = above_rects[k * 4], ay = above_rects[k * 4 + 1];
                    int aw = above_rects[k * 4 + 2], ah = above_rects[k * 4 + 3];
                    if (sx >= ax && sx < ax + aw && sy >= ay && sy < ay + ah) {
                        v = arow[sx];
                        break;
                    }
                }
            }
            lrow[col] = v;
        }
    }
    gfx_blur_buffer_gauss(full, lw, lh, r);

    for (int row = 0; row < h; row++) {
        const uint32_t *srow = full + (uint32_t)(row + mar) * (uint32_t)lw + mar;
        uint32_t *drow = dst + (uint32_t)row * (uint32_t)dst_stride;
        for (int col = 0; col < w; col++)
            drow[col] = srow[col];
    }
}

void gfx_local_backdrop(int x, int y, int w, int h, int offx, int offy,
                        int bx0, int by0, int bx1, int by1,
                        uint32_t *dst, int dst_stride)
{
    gfx_local_backdrop_ex(NULL, 0, NULL, NULL, 0, x, y, w, h, offx, offy,
                          bx0, by0, bx1, by1, dst, dst_stride);
}

/* --- back buffer, clip, and flip ------------------------------------- */

/* Take the RAM back buffer. It is stride_px*height so it matches the real
 * framebuffer row for row (including any pitch padding), which is what lets
 * gfx_flip_rect copy the same offsets straight across. Called from the kernel
 * once the heap is up, before the first composite; if it fails the primitives
 * fall back to writing the framebuffer directly and nothing blanks. */
int gfx_alloc_backbuffer(void)
{
    if (fb == NULL)
        return -1;
    if (second_present) {
        screen_count = 2;
        screens_layout();
        serial_write("gfx: second physical screen active\n");
        screens_log();
    }
    uint64_t bytes = (uint64_t)width * (uint64_t)height * 4;
    if (width <= 0 || height <= 0 || bytes == 0 || bytes > (32ULL << 20)) {
        serial_write("gfx: back buffer size rejected, direct framebuffer\n");
        return -1;
    }
    bb = (uint32_t *)kmalloc((size_t)bytes);
    if (bb == NULL) {
        serial_write("gfx: back buffer alloc failed, direct framebuffer\n");
        return -1;
    }
    bb_bytes = bytes;
    serial_write("gfx: back buffer ");
    serial_write_dec(bytes);
    serial_write(" bytes\n");
    tgt = bb;                      /* the pen follows the buffer: primitives now
                                    * compose in RAM instead of on the screen */
    tgt_stride = (int)stride_px;
    tgt_w = width;
    tgt_h = height;
    return 0;
}

int gfx_screen_count(void) { return screen_count; }
int gfx_second_present(void) { return second_present; }
int gfx_primary_screen(void) { return primary_screen; }
int gfx_screen_rect(int idx, int *x, int *y, int *w, int *h)
{
    if (idx < 0 || idx >= screen_count || !gphys[idx].present) return 0;
    if (x) *x = gphys[idx].vx;
    if (y) *y = gphys[idx].vy;
    if (w) *w = gphys[idx].w;
    if (h) *h = gphys[idx].h;
    return 1;
}
int gfx_screen_at(int x, int y)
{
    for (int i = 0; i < screen_count; i++) {
        if (!gphys[i].present) continue;
        if (x >= gphys[i].vx && x < gphys[i].vx + gphys[i].w &&
            y >= gphys[i].vy && y < gphys[i].vy + gphys[i].h)
            return i;
    }
    return 0;
}

void gfx_apply_screens(int res_idx, int left, int primary)
{
    if (!second_present) {
        serial_write("gfx: screens single (no second display)\n");
        return;
    }
    if (res_idx < 0 || res_idx > 2) res_idx = 0;
    second_res = res_idx;
    second_left = left ? 1 : 0;
    primary_screen = primary ? 1 : 0;
    int w = second_res_w[second_res], h = second_res_h[second_res];
    if (gphys[1].w != w || gphys[1].h != h || bochs_mmio != NULL) {
        bochs_set_mode(w, h);
        gphys[1].w = w; gphys[1].h = h; gphys[1].stride = (uint32_t)w;
    }
    if (bb == NULL) {                  /* layout activates with the back buffer */
        serial_write("gfx: screens pending second=");
        serial_write_dec((uint64_t)w); serial_write("x");
        serial_write_dec((uint64_t)h);
        serial_write(left ? " left" : " right");
        serial_write(" primary="); serial_write_dec((uint64_t)primary_screen);
        serial_write("\n");
        return;
    }
    screen_count = 2;
    screens_layout();
    uint64_t bytes = (uint64_t)width * (uint64_t)height * 4;
    if (bytes != bb_bytes && bytes > 0 && bytes <= (32ULL << 20)) {
        uint32_t *nb = (uint32_t *)kmalloc((size_t)bytes);
        if (nb != NULL) {
            if (bb != NULL) kfree(bb);
            bb = nb; bb_bytes = bytes;
        }
    }
    tgt = bb;
    tgt_stride = (int)stride_px;
    tgt_w = width; tgt_h = height;
    cl_x0 = cl_y0 = 0; cl_x1 = width; cl_y1 = height;
    serial_write("gfx: screens reconfigured second=");
    serial_write_dec((uint64_t)w); serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write(left ? " left" : " right");
    serial_write(" primary="); serial_write_dec((uint64_t)primary_screen);
    serial_write("\n");
    screens_log();
}

/* A tightly packed w*h surface. Kept in gfx.c rather than the caller's file so
 * the layout it hands back is the layout gfx_blit_surface() reads: one rule for
 * what a pixel is, in one place. Returns NULL when the heap has no room, and a
 * caller with no surface paints the expensive way instead. */
uint32_t *gfx_alloc_surface(int w, int h)
{
    if (fb == NULL || w <= 0 || h <= 0)
        return NULL;
    /* Refuse absurd dimensions before multiplying: w*h*4 in size_t must not
     * wrap into a small allocation that the caller then paints past the end.
     * 16384 x 16384 pixels is already 1 GiB, well above the 64 MiB heap. */
    if (w > 16384 || h > 16384)
        return NULL;
    return (uint32_t *)kmalloc((size_t)w * (size_t)h * 4);
}

void gfx_set_clip(int x, int y, int w, int h)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    /* Bounded by whatever is being drawn on now — the screen, or an offscreen
     * surface that may be smaller than it. A clip that could reach past the end
     * of the surface would be a heap overflow wearing the face of a rectangle. */
    int x1 = x + w > tgt_w ? tgt_w : x + w;
    int y1 = y + h > tgt_h ? tgt_h : y + h;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    cl_x0 = x0; cl_y0 = y0;
    cl_x1 = x1 < x0 ? x0 : x1;    /* never invert the clip */
    cl_y1 = y1 < y0 ? y0 : y1;
}

void gfx_reset_clip(void)
{
    cl_x0 = cl_y0 = 0;
    cl_x1 = tgt_w;
    cl_y1 = tgt_h;
}

void gfx_get_clip(int *x, int *y, int *w, int *h)
{
    if (x) *x = cl_x0;
    if (y) *y = cl_y0;
    if (w) *w = cl_x1 - cl_x0;
    if (h) *h = cl_y1 - cl_y0;
}

/* Push one rectangle from the back buffer to the screen. Returns the pixels
 * in that (clamped) rectangle - the honest measure of how much a frame touched,
 * whether we copied them (bb present) or already wrote them straight to fb
 * (no back buffer, so the flip has nothing to do but the work still happened). */
uint64_t gfx_flip_rect(int x, int y, int w, int h)
{
    if (fb == NULL)
        return 0;
    uint64_t area = 0;
    for (int i = 0; i < screen_count; i++) {
        struct gfx_phys *s = &gphys[i];
        if (!s->present || s->fb == NULL) continue;
        int x0 = x < s->vx ? s->vx : x;
        int y0 = y < s->vy ? s->vy : y;
        int x1 = x + w > s->vx + s->w ? s->vx + s->w : x + w;
        int y1 = y + h > s->vy + s->h ? s->vy + s->h : y + h;
        if (x1 <= x0 || y1 <= y0) continue;
        int n = x1 - x0;
        if (bb != NULL) {
            for (int row = y0; row < y1; row++) {
                volatile uint32_t *d = s->fb + (uint32_t)(row - s->vy) * s->stride
                                            + (uint32_t)(x0 - s->vx);
                const uint32_t *src = bb + (uint32_t)row * stride_px + (uint32_t)x0;
                int k = 0;
                if (((uintptr_t)d & 7) != 0 && n > 0) { d[0] = src[0]; k = 1; }
                for (; k + 1 < n; k += 2) {
                    uint64_t v = ((uint64_t)src[k + 1] << 32) | (uint64_t)src[k];
                    *(volatile uint64_t *)(d + k) = v;
                }
                if (k < n) d[k] = src[k];
            }
        }
        area += (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);
    }
    return area;
}

uint64_t gfx_flip(void)
{
    return gfx_flip_rect(0, 0, width, height);
}

void gfx_magnify_apply(int pct, int cx, int cy)
{
    if (pct <= 100 || pct > 400) return;
    if (bb == NULL || fb == NULL) return;
    int W = width, H = height;
    int sw = W * 100 / pct;
    int sh = H * 100 / pct;
    if (sw < 1) sw = 1;
    if (sw > W) sw = W;
    if (sh < 1) sh = 1;
    if (sh > H) sh = H;
    int left = cx * (W - sw) / W;
    int top = cy * (H - sh) / H;
    if (left < 0) left = 0;
    if (left > W - sw) left = W - sw;
    if (top < 0) top = 0;
    if (top > H - sh) top = H - sh;
    static uint32_t *mag_buf;
    static size_t mag_cap;
    size_t need = (size_t)sw * (size_t)sh * sizeof(uint32_t);
    if (mag_cap < need) {
        if (mag_buf) kfree(mag_buf);
        mag_buf = (uint32_t *)kmalloc(need);
        mag_cap = mag_buf ? need : 0;
    }
    if (!mag_buf) return;
    for (int y = 0; y < sh; y++) {
        const uint32_t *srow = bb + (size_t)(top + y) * stride_px + left;
        uint32_t *drow = mag_buf + (size_t)y * sw;
        for (int x = 0; x < sw; x++) drow[x] = srow[x];
    }
    for (int y = 0; y < H; y++) {
        int sy = y * sh / H;
        const uint32_t *srow = mag_buf + (size_t)sy * sw;
        uint32_t *drow = bb + (size_t)y * stride_px;
        for (int x = 0; x < W; x++) {
            int sx = x * sw / W;
            drow[x] = srow[sx];
        }
    }
}

