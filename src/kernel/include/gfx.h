/* WindClone — linear framebuffer graphics (Phase 8).
 *
 * Limine hands us the video mode it already programmed: a linear buffer of
 * 32-bit pixels with a pitch we must respect (it is not always width*4).
 * Everything here is "write a pixel" plus the few primitives a desktop
 * needs — rectangles, a vertical gradient, and text from a 5x7 bitmap font
 * compiled into the kernel (no font files, no freetype, no libc).
 *
 * The buffer is device memory: it is NOT in the higher-half direct map
 * (that covers RAM only), so gfx_init() maps it explicitly, uncached.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_GFX_H
#define WINDCLONE_GFX_H

#include <stdint.h>

/* 0 = no framebuffer (text mode only); callers must check gfx_ready().
 * The HHDM offset turns Limine's virtual framebuffer address back into the
 * physical one we map into our own low window. */
int  gfx_init(uint64_t hhdm_offset);
int  gfx_ready(void);

int  gfx_width(void);
int  gfx_height(void);

uint32_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);
uint32_t gfx_read_pixel(int x, int y);

void gfx_pixel(int x, int y, uint32_t rgb);
void gfx_fill(int x, int y, int w, int h, uint32_t rgb);

/* Vertical gradient: useful enough to be a primitive, and a 1024x768
 * wallpaper is 786 432 pixels — the inner loop is what makes it instant
 * instead of a noticeable pause at boot. */
void gfx_gradient_v(int x, int y, int w, int h, uint32_t top, uint32_t bottom);

/* 1-pixel frame, cheap window borders. */
void gfx_frame(int x, int y, int w, int h, uint32_t rgb);

/* Alpha blend: mix `rgb` (0xRRGGBB) over whatever is already in the composition
 * at `alpha` (0..255). That single line of maths is all an acrylic panel is: the
 * taskbar and the start menu keep the wallpaper underneath them and let part of
 * it through, instead of hiding it behind a flat colour. */
void gfx_blend_rect(int x, int y, int w, int h, uint32_t rgb, int alpha);

/* Filled rectangle with corners that give up `r` pixels of their own box. The
 * compositor paints back to front into the back buffer, so the pixels a rounded
 * rect declines to write still hold whatever was drawn there before: a rounded
 * window corner needs no mask and no knowledge of what is behind it.
 * gfx_round_top() rounds the two corners a title bar shows and leaves the
 * bottom square, because that bottom edge joins the body it sits on. */
void gfx_round_rect(int x, int y, int w, int h, int r, uint32_t rgb);
void gfx_round_top(int x, int y, int w, int h, int r, uint32_t rgb);

/* Rounded rectangle with a chosen set of corners: bit 0 top-left, bit 1
 * top-right, bit 2 bottom-left, bit 3 bottom-right. A close button hover has
 * to fill its own corner of the window without squaring the round off. */
void gfx_round_corner(int x, int y, int w, int h, int r, int corners,
                      uint32_t rgb);

/* Rounded rectangle filled with an alpha blend over what is already there:
 * the acrylic panel primitive. The corners decline to write and the fill lets
 * the blurred wallpaper through, so glass panels stay rounded and tinted. */
void gfx_round_blend_rect(int x, int y, int w, int h, int r, uint32_t rgb,
                          int alpha);

/* Soft drop shadow around a rounded box: `spread` pixels of blur fading to
 * nothing, shifted down by `dy`, darkest at the box edge with peak alpha. */
void gfx_shadow_round(int x, int y, int w, int h, int r, int spread, int dy,
                      int alpha);

/* Copy a RAM surface (same 0xRRGGBB layout, `stride` pixels per row) into the
 * composition at (x,y), honouring the clip. This is how the wallpaper costs one
 * blit per frame instead of a gradient and a few hundred shape tests: it is
 * painted once into a cached surface and copied from there ever after. */
void gfx_blit_surface(const uint32_t *src, int x, int y, int w, int h, int stride);
/* same, but source pixels equal to 0 are transparent (sprites, item icons) */
void gfx_blit_surface_key(const uint32_t *src, int x, int y, int w, int h, int stride);

/* Nearest-neighbour scale a tightly packed w*h surface into the rectangle
 * (dx,dy,dw,dh), clipped exactly like every other primitive. Video frames and
 * pictures use it so resizing a window enlarges or shrinks the image. */
void gfx_blit_surface_scaled(const uint32_t *src, int w, int h,
                             int dx, int dy, int dw, int dh);

/* Accessibility magnifier: zoom the composed back buffer around (cx,cy).
 * pct is 101..400; a smaller viewport of the scene is copied aside and
 * scaled nearest-neighbour across the whole screen. A no-op without a back
 * buffer. */
void gfx_magnify_apply(int pct, int cx, int cy);

/* The same copy, from a rectangle inside the source instead of its origin.
 * This is what a wallpaper that moves needs: the cached picture is drawn
 * shifted, in two pieces, without asking the caller to slice it by hand. The
 * source rectangle (sx,sy,w,h) must lie inside the surface; the destination is
 * clipped exactly like gfx_blit_surface(), and nothing is allocated. */
void gfx_blit_surface_rect(const uint32_t *src, int stride,
                           int sx, int sy, int w, int h,
                           int dx, int dy);

/* 5x7 font, `scale` multiplies the glyph (2 = 10x14). Uppercase only:
 * the font is ASCII A-Z, 0-9 and the punctuation the UI actually uses. */
void gfx_text(int x, int y, const char *s, uint32_t rgb, int scale);
int  gfx_text_width(const char *s, int scale);

/* 8x8 font, one scale only (1 px per pixel column), for the chrome: window
 * titles, the taskbar and the alt-tab overlay. It is a second font rather than
 * a bigger scale on the first because 5x7 doubled gives 10x14 chunky capitals,
 * while this one is an 8x8 cut that stays crisp at 100% - the size a caption
 * is read at. The body text keeps 5x7: a window's content has more rows to fit
 * than a title bar ever will. */
void gfx_text8(int x, int y, const char *s, uint32_t rgb);
int  gfx_text8_width(const char *s);

/* Proportional UI font: Selawik 13 px, anti-aliased, Latin-1 with accents.
 * `y` is the top of the ascender box; the glyph ink starts a few pixels below
 * it, as it does in a text editor. Use gfx_text_ui_width() for centring and
 * right alignment - the widths are no longer one number times a character
 * count. Licence and generation: resources/fonts/SELAWIK-LICENSE.txt, tools/assets/mkfont.py. */
void gfx_text_ui(int x, int y, const char *s, uint32_t rgb);
int  gfx_text_ui_width(const char *s);
/* Accessibility: menu caption text scale (100/125/150) and high contrast. */
void gfx_set_text_scale(int pct);
int  gfx_text_scale(void);
void gfx_set_contrast(int on);
int  gfx_contrast_on(void);

/* Semibold, the way Windows 11 sets a heading and a selected navigation row:
 * the same 13 px atlas drawn twice, one pixel apart. One extra pass is cheaper
 * than a second atlas and reads as weight, not as a shadow. */
void gfx_text_ui_bold(int x, int y, const char *s, uint32_t rgb);
int  gfx_text_ui_bold_width(const char *s);

/* 20 px Selawik for the one heading a Settings page has above its controls. */
void gfx_text_ui_big(int x, int y, const char *s, uint32_t rgb);
int  gfx_text_ui_big_width(const char *s);

/* Monospace terminal font: DejaVu Sans Mono 14 px, antialiased, 8 px cells
 * and 17 px lines. Lowercase, accents and descenders stay readable at both
 * 1024x768 and 1920x1080. Licence and generation: resources/fonts/DEJAVU-LICENSE.txt,
 * tools/assets/mkmonofont.py. */
#define GFX_MONO_ADVANCE 8
#define GFX_MONO_LINE_H  17
void gfx_text_mono(int x, int y, const char *s, uint32_t rgb);
int  gfx_text_mono_width(const char *s);

/* Scaled variants for the Bloc-notes zoom. `pct` is 100 for the normal size;
 * the glyph atlas is nearest-neighbour scaled so the text really changes size. */
void gfx_text_ui_scaled(int x, int y, const char *s, uint32_t rgb, int pct);
int  gfx_text_ui_scaled_width(const char *s, int pct);
void gfx_text_ui_big_scaled(int x, int y, const char *s, uint32_t rgb, int pct);
int  gfx_text_ui_big_scaled_width(const char *s, int pct);
void gfx_text_ui_bold_scaled(int x, int y, const char *s, uint32_t rgb, int pct);
int  gfx_text_ui_bold_scaled_width(const char *s, int pct);

/* One ARGB icon (0xAARRGGBB, top row first) blended over the composition.
 * The icons come from tools/assets/mkicons.py at 16, 24, 32, 48 or 64 px. */
void gfx_blit_argb(const uint32_t *px, int size, int x, int y);

/* The same icon painted in `rgb`, using only its alpha. Every Windows symbol
 * glyph (caption mark, chevron, Wi-Fi fan) is stored once as a white mask and
 * coloured at the call site, so a hover state is a colour, not an asset. */
void gfx_blit_argb_tint(const uint32_t *px, int size, int x, int y, uint32_t rgb);

/* An icon by id, at the requested box size. The icon tables store only 16,
 * 24, 32, 48 and 64 px; this helper asks for the stored art and scales it to
 * the box when the two differ, so a 44 px desktop tile uses the 48 px array
 * with the correct 48 px stride instead of shearing the image. */
void gfx_blit_icon(int id, int size, int x, int y);
void gfx_blit_icon_tint(int id, int size, int x, int y, uint32_t rgb);

/* Print `s` on one line of at most `maxw` pixels: as-is when it fits, else cut
 * with three dots. A name in a list column must never overlap the next column. */
void gfx_text_ui_ellipsis(int x, int y, const char *s, int maxw, uint32_t rgb);

/* Real separable Gaussian blur (horizontal then vertical pass) inside the
 * rectangle. The radius is adjustable from Settings. */
void gfx_blur_rect(int x, int y, int w, int h);
void gfx_blur_set_radius(int r);
int  gfx_blur_radius(void);

/* Build a blurred backdrop of the composed pixels in (x,y,w,h) into dst
 * (row stride dst_stride), sampling the source shifted by (offx,offy) for the
 * Windows 11 background offset and clamped to monitor bounds (bx0,by0)-(bx1,by1).
 * The source is sampled at quarter resolution with a two-cell halo, blurred by
 * a real separable Gaussian with the Settings radius, then expanded with
 * bilinear filtering: local Mica/Acrylic stays soft and per-window, follows
 * moves and resizes without block steps, and never smears a clamped window
 * edge. */
void gfx_local_backdrop(int x, int y, int w, int h, int offx, int offy,
                        int bx0, int by0, int bx1, int by1,
                        uint32_t *dst, int dst_stride);

/* Same local backdrop at full resolution (no quarter-res cells, no bilinear
 * upscale), reading `src` (NULL = the live back buffer). `above` is an
 * optional full-screen snapshot of the last completed frame used wherever
 * the sample point falls inside one of the `above_n` window rectangles
 * (x,y,w,h each), so the glass reads the windows stacked above it too. */
void gfx_local_backdrop_ex(const uint32_t *src, int src_stride,
                           const uint32_t *above, const int *above_rects,
                           int above_n,
                           int x, int y, int w, int h, int offx, int offy,
                           int bx0, int by0, int bx1, int by1,
                           uint32_t *dst, int dst_stride);

/* Copy a rectangle of the live composition (back buffer, or the framebuffer
 * without one) into `dst`, ignoring the draw clip. */
void gfx_copy_out(uint32_t *dst, int dst_stride, int x, int y, int w, int h);

/* --- double buffer, clip, and damage ---------------------------------
 * Everything above draws into a RAM back buffer (once gfx_alloc_backbuffer()
 * has taken it) rather than the screen, so a frame is composed invisibly and
 * pushed to the display in a single flip. gfx_set_clip bounds what the next
 * draws touch, so recomposing a small damage region costs a small region. With
 * no back buffer (allocation failed, or before it is taken) the primitives
 * write the framebuffer directly and gfx_has_backbuffer() returns 0 - the
 * caller then repaints whole frames and never clips. */

/* Take the back buffer from the heap. Must be called after kmalloc_init().
 * 0 = back buffer in use, -1 = none (callers fall back to direct drawing). */
int  gfx_alloc_backbuffer(void);
int  gfx_has_backbuffer(void);

/* A standalone RAM surface of w*h pixels, laid out exactly like the back buffer
 * (row-major 0xRRGGBB, tightly packed), or NULL when the heap says no. Callers
 * paint into it once and blit from it often — that is the whole reason the
 * wallpaper can be elaborate and the desktop still be cheap to recompose. */
uint32_t *gfx_alloc_surface(int w, int h);

/* Point the primitives at a surface instead of the screen, and back at the
 * screen with NULL. The clip follows the target — drawing on a surface can never
 * write outside that surface — so painting a wallpaper into its own buffer and
 * blitting it per frame needs no new drawing code at all. Flip is unaffected:
 * it always pushes the back buffer, whatever the pen was last doing. */
void gfx_set_target(uint32_t *surf, int w, int h);

void gfx_set_clip(int x, int y, int w, int h);
void gfx_reset_clip(void);

/* Read the live clip, so a caller that needs a temporary narrower box (a
 * window body while its text is drawn) can put the compositor's damage clip
 * back afterwards. Width/height are x1-x0 / y1-y0, never negative. */
void gfx_get_clip(int *x, int *y, int *w, int *h);

/* Copy the back buffer to the screen, whole or by rectangle, and return how
 * many pixels that region covers (the work the frame did). */
uint64_t gfx_flip(void);
uint64_t gfx_flip_rect(int x, int y, int w, int h);

/* --- physical screens (0.1.767) -------------------------------------
 * Screen 0 is the Limine framebuffer (1024x768 under QEMU std-vga). A QEMU
 * bochs-display PCI device (class 0x038000) is driven directly as screen 1,
 * with its own resolution and linear framebuffer. gfx_width()/gfx_height()
 * describe the virtual desktop that spans every physical screen; flip_rect
 * pushes each screen's own rectangle to its own buffer. */
int  gfx_screen_count(void);
int  gfx_second_present(void);
/* Geometry of physical screen idx: its size and its origin in the virtual
 * desktop, in pixels. Returns 0 if idx is absent. */
int  gfx_screen_rect(int idx, int *x, int *y, int *w, int *h);
int  gfx_primary_screen(void);
/* Index of the physical screen holding virtual point (x,y), or 0. */
int  gfx_screen_at(int x, int y);
/* Configure the second physical screen: resolution index (0=800x600,
 * 1=1024x768, 2=1280x720), 1 = second screen placed left of the primary,
 * primary screen index (0 or 1). Safe to call when no second screen exists. */
void gfx_apply_screens(int res_idx, int left, int primary);

/* --- VESA/VBE et curseur matériel (0.1.946) --------------------------
 * gfx_set_mode() change la résolution du framebuffer principal à chaud
 * (VBE dispi ou VMware SVGA-II). Retourne 0 si le matériel a accepté.
 * Le curseur matériel SVGA remplace le curseur logiciel quand il est prêt. */
int  gfx_set_mode(int w, int h);
int  gfx_hw_cursor_available(void);
void gfx_hw_cursor_move(int x, int y);
void gfx_hw_cursor_show(int on);

#endif
