/* WindClone — Windows 11 Fluent design tokens and small controls.
 *
 * Shared by the built-in apps so every window uses the same Mica surfaces,
 * rounded corners, 1 px hairline borders, accent colour and hover states.
 * Colours follow the Windows 11 light and dark palettes and switch with
 * desktop_theme(). Nothing here changes hit testing: callers keep their own
 * geometry and only draw through these helpers.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN11_H
#define WINDCLONE_WIN11_H

#include <stdint.h>
#include "gfx.h"
#include "desktop.h"

/* ---- palette ------------------------------------------------------------ */

static inline int w11_is_dark(void) { return desktop_theme() ? 1 : 0; }

static inline uint32_t w11_bg(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3);
}
static inline uint32_t w11_layer(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x27, 0x27, 0x27) : gfx_rgb(0xF9, 0xF9, 0xF9);
}
static inline uint32_t w11_card(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x2D, 0x2D, 0x2D) : gfx_rgb(0xFF, 0xFF, 0xFF);
}
static inline uint32_t w11_side(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3);
}
static inline uint32_t w11_border(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xFF, 0xFF);
    return w11_is_dark() ? gfx_rgb(0x3D, 0x3D, 0x3D) : gfx_rgb(0xE2, 0xE2, 0xE2);
}
static inline uint32_t w11_border_strong(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xFF, 0xFF);
    return w11_is_dark() ? gfx_rgb(0x52, 0x52, 0x52) : gfx_rgb(0xC8, 0xC8, 0xC8);
}
static inline uint32_t w11_ink(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xFF, 0xFF);
    return w11_is_dark() ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
}
static inline uint32_t w11_muted(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xFF, 0x00);
    return w11_is_dark() ? gfx_rgb(0xB4, 0xB4, 0xB4) : gfx_rgb(0x5D, 0x5D, 0x5D);
}
static inline uint32_t w11_accent(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xD7, 0x00);
    if (w11_is_dark()) return gfx_rgb(0x60, 0xCD, 0xFF);
    return desktop_accent_color();
}
static inline uint32_t w11_accent_deep(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0xFF, 0xFF, 0x00);
    return w11_is_dark() ? gfx_rgb(0x4C, 0xA8, 0xD8) : gfx_rgb(0x00, 0x5F, 0xB8);
}
static inline uint32_t w11_accent_soft(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x33, 0x33, 0x00);
    return w11_is_dark() ? gfx_rgb(0x1F, 0x3A, 0x4D) : gfx_rgb(0xE8, 0xF1, 0xFB);
}
static inline uint32_t w11_hover(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x33, 0x33, 0x00);
    return w11_is_dark() ? gfx_rgb(0x33, 0x33, 0x33) : gfx_rgb(0xEE, 0xEE, 0xEE);
}
static inline uint32_t w11_press(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x44, 0x44, 0x00);
    return w11_is_dark() ? gfx_rgb(0x3B, 0x3B, 0x3B) : gfx_rgb(0xE2, 0xE2, 0xE2);
}
static inline uint32_t w11_control(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x2D, 0x2D, 0x2D) : gfx_rgb(0xFF, 0xFF, 0xFF);
}
static inline uint32_t w11_control_hot(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x22, 0x22, 0x00);
    return w11_is_dark() ? gfx_rgb(0x38, 0x38, 0x38) : gfx_rgb(0xF5, 0xF5, 0xF5);
}
static inline uint32_t w11_track(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x22, 0x22, 0x00);
    return w11_is_dark() ? gfx_rgb(0x3A, 0x3A, 0x3A) : gfx_rgb(0xE4, 0xE4, 0xE4);
}
static inline uint32_t w11_field(void)
{
    if (gfx_contrast_on()) return gfx_rgb(0x00, 0x00, 0x00);
    return w11_is_dark() ? gfx_rgb(0x2B, 0x2B, 0x2B) : gfx_rgb(0xFF, 0xFF, 0xFF);
}
static inline uint32_t w11_white(void) { return gfx_rgb(0xFF, 0xFF, 0xFF); }
static inline uint32_t w11_close(void)
{
    return gfx_contrast_on() ? gfx_rgb(0xFF, 0x30, 0x30) : gfx_rgb(0xC4, 0x2B, 0x1C);
}

/* ---- controls ----------------------------------------------------------- */

/* Filled rounded rectangle with a 1 px hairline border. */
static inline void w11_box(int x, int y, int w, int h, int r, uint32_t fill, uint32_t border)
{
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    gfx_round_rect(x, y, w, h, r, border);
    if (w > 2 && h > 2)
        gfx_round_rect(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, fill);
}

/* Modal dialog: a floating rounded card with the Windows 11 drop shadow.
 * Draw it after the window dim layer and before the dialog controls. */
static inline void w11_dialog(int x, int y, int w, int h, int r,
                              uint32_t fill, uint32_t border)
{
    if (!gfx_contrast_on())
        gfx_shadow_round(x, y, w, h, r, 24, 8, 150);
    w11_box(x, y, w, h, r, fill, border);
}

/* Fluent card / layer surface: rounded, hairline border, optional bottom edge. */
static inline void w11_panel(int x, int y, int w, int h, int r)
{
    w11_box(x, y, w, h, r, w11_card(), w11_border());
}

/* 1 px separator. */
static inline void w11_separator(int x, int y, int w)
{
    gfx_fill(x, y, w, 1, w11_border());
}

/* Standard Fluent push button: 4 px radius, centred label, hover and accent
 * variants. `enabled` 0 dims the text. */
static inline void w11_button(int x, int y, int w, int h, const char *label,
                              int hot, int primary, int enabled)
{
    if (w <= 0 || h <= 0) return;
    int r = h >= 26 ? 5 : 4;
    if (primary && enabled) {
        uint32_t f = hot ? w11_accent_deep() : w11_accent();
        if (gfx_contrast_on()) f = hot ? gfx_rgb(0xFF, 0xFF, 0x00) : gfx_rgb(0xFF, 0xD7, 0x00);
        gfx_round_rect(x, y, w, h, r, f);
    } else {
        uint32_t f = (hot && enabled) ? w11_control_hot() : w11_control();
        w11_box(x, y, w, h, r, f, enabled ? w11_border_strong() : w11_border());
    }
    uint32_t ink = (primary && enabled) ? (gfx_contrast_on() ? gfx_rgb(0, 0, 0) : w11_white()) : w11_ink();
    if (!enabled) ink = w11_muted();
    int lw = gfx_text_ui_width(label);
    if (lw > w - 4) lw = w - 4;
    gfx_text_ui_ellipsis(x + (w - lw) / 2, y + (h - 14) / 2, label, w - 2, ink);
}

/* Push button with a keyboard-focus ring (2 px accent, like Windows 11).
 * `focus` follows the dialog's keyboard selection; `hot` is the pointer. */
static inline void w11_button_focus(int x, int y, int w, int h, const char *label,
                                    int hot, int primary, int enabled, int focus)
{
    if (focus) {
        int r = (h >= 26 ? 5 : 4) + 2;
        gfx_round_rect(x - 2, y - 2, w + 4, h + 4, r, w11_accent());
    }
    w11_button(x, y, w, h, label, hot, primary, enabled);
}

/* Small square icon button: 32x32 with hover pill. */
static inline void w11_icon_hover(int x, int y, int w, int h, int hot)
{
    if (hot) gfx_round_rect(x, y, w, h, 5, w11_hover());
}

/* Pivot / tab strip item. */
static inline void w11_pivot(int x, int y, int w, int h, const char *label, int active, int hot)
{
    if (active) {
        w11_box(x, y, w, h, 5, w11_card(), w11_border());
        gfx_text_ui_bold(x + (w - gfx_text_ui_bold_width(label)) / 2, y + (h - 14) / 2, label, w11_accent());
        gfx_fill(x + 12, y + h - 2, w - 24, 2, w11_accent());
    } else {
        if (hot) gfx_round_rect(x, y, w, h, 5, w11_hover());
        gfx_text_ui(x + (w - gfx_text_ui_width(label)) / 2, y + (h - 14) / 2, label,
                    hot ? w11_ink() : w11_muted());
    }
}

/* Toggle switch, 40x20. */
static inline void w11_toggle(int x, int y, int on)
{
    uint32_t off = w11_is_dark() ? gfx_rgb(0x5A, 0x5A, 0x5A) : gfx_rgb(0x9A, 0xA5, 0xB4);
    gfx_round_rect(x, y, 40, 20, 10, on ? w11_accent() : off);
    gfx_round_rect(x + (on ? 22 : 2), y + 2, 16, 16, 8, w11_is_dark() ? w11_ink() : w11_white());
}

/* Focus / selection ring. */
static inline void w11_focus(int x, int y, int w, int h, int r)
{
    gfx_round_rect(x, y, w, h, r, w11_accent());
    if (w > 2 && h > 2)
        gfx_round_rect(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, w11_card());
}

#endif
