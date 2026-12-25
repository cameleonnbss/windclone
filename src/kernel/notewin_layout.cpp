/* WindClone — C++ side of the Notepad layout engine.
 *
 * Compiled freestanding into the kernel (no libstdc++). notewin.c calls
 * these C ABI wrappers for ribbon drawing/hit tests, dropdown anchors,
 * the tab strip, editor line height / wrap columns and the caret column
 * from a text-measured click. The boot self-test checks the contract.
 *
 * SPDX-License-Identifier: MIT
 */
#include "notewin_layout.hpp"
#include "notewin_layout.h"

extern "C" int gfx_text_ui_width(const char *s);
extern "C" int gfx_text_ui_scaled_width(const char *s, int pct);
extern "C" int gfx_text_ui_big_scaled_width(const char *s, int pct);
extern "C" int gfx_text_ui_bold_scaled_width(const char *s, int pct);
extern "C" void serial_write(const char *s);
extern "C" void panic(const char *reason) __attribute__((noreturn));

static int g_doc_font = 0;
static int g_doc_zoom = 100;

static int measure_doc(const char *s)
{
    if (g_doc_font == 1)
        return gfx_text_ui_big_scaled_width(s, g_doc_zoom);
    if (g_doc_font == 2)
        return gfx_text_ui_bold_scaled_width(s, g_doc_zoom);
    return gfx_text_ui_scaled_width(s, g_doc_zoom);
}

static void fill_rect(const wcn::Rect &r, wc_note_rect *out)
{
    if (out == 0)
        return;
    out->x = r.x;
    out->y = r.y;
    out->w = r.w;
    out->h = r.h;
}

extern "C" int wc_note_ribbon_count(void)
{
    return wcn::kRibbonCount;
}

extern "C" const char *wc_note_ribbon_label(int index)
{
    return wcn::RibbonLayout(0, 0, gfx_text_ui_width).label(index);
}

extern "C" int wc_note_ribbon_rect(int wx, int wy, int index, struct wc_note_rect *out)
{
    if (index < 0 || index >= wcn::kRibbonCount) {
        if (out != 0) {
            out->x = out->y = out->w = out->h = 0;
        }
        return 0;
    }
    wcn::RibbonLayout r(wx, wy, gfx_text_ui_width);
    fill_rect(r.button(index), out);
    return 1;
}

extern "C" int wc_note_ribbon_hit(int wx, int wy, int mx, int my)
{
    wcn::RibbonLayout r(wx, wy, gfx_text_ui_width);
    return r.hit(mx, my);
}

extern "C" int wc_note_dropdown_x(int wx, int opener_index)
{
    wcn::RibbonLayout r(wx, 0, gfx_text_ui_width);
    return r.dropdown_x(opener_index);
}

extern "C" int wc_note_font_menu_rect(int wx, int wy, struct wc_note_rect *out)
{
    fill_rect(wcn::font_menu_rect(wx, wy, gfx_text_ui_width), out);
    return 1;
}

extern "C" int wc_note_font_menu_hit(int wx, int wy, int mx, int my)
{
    wcn::Rect r = wcn::font_menu_rect(wx, wy, gfx_text_ui_width);
    if (!r.contains(mx, my))
        return -1;
    return wcn::font_menu_item(r, my);
}

extern "C" int wc_note_format_menu_rect(int wx, int wy, struct wc_note_rect *out)
{
    fill_rect(wcn::format_menu_rect(wx, wy, gfx_text_ui_width), out);
    return 1;
}

extern "C" int wc_note_format_menu_hit(int wx, int wy, int mx, int my)
{
    return wcn::format_menu_rect(wx, wy, gfx_text_ui_width).contains(mx, my) ? 1 : 0;
}

extern "C" int wc_note_tab_rect(int wx, int wy, int ww, int ntab, int index,
                                struct wc_note_rect *out)
{
    if (ntab < 1 || index < 0 || index >= ntab) {
        if (out != 0) {
            out->x = out->y = out->w = out->h = 0;
        }
        return 0;
    }
    fill_rect(wcn::TabStripLayout(wx, wy, ww, ntab).tab(index), out);
    return 1;
}

extern "C" int wc_note_plus_rect(int wx, int wy, int ww, int ntab,
                                 struct wc_note_rect *out)
{
    fill_rect(wcn::TabStripLayout(wx, wy, ww, ntab).plus(), out);
    return 1;
}

extern "C" int wc_note_plus_fits(int wx, int wy, int ww, int ntab)
{
    return wcn::TabStripLayout(wx, wy, ww, ntab).plus_fits() ? 1 : 0;
}

extern "C" int wc_note_tab_hit(int wx, int wy, int ww, int ntab, int mx, int my)
{
    return wcn::TabStripLayout(wx, wy, ww, ntab).hit(mx, my);
}

extern "C" int wc_note_line_height(int font_sel, int zoom_pct)
{
    return wcn::line_height(font_sel, zoom_pct);
}

extern "C" int wc_note_wrap_cols(int width, int char_w)
{
    return wcn::wrap_cols(width, char_w);
}

extern "C" int wc_note_caret_col(const char *line, int len, int rel_x,
                                 int font_sel, int zoom_pct)
{
    g_doc_font = font_sel;
    g_doc_zoom = zoom_pct;
    return wcn::caret_column(line, len, rel_x, measure_doc);
}

static void lcheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("cxx: notewin_layout selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("cxx: notewin_layout selftest failed");
    }
}

static int fake_width(const char *s)
{
    int n = 0;
    while (s != 0 && s[n] != '\0')
        ++n;
    return n * 7;
}

extern "C" void notewin_layout_selftest(void)
{
    serial_write("cxx: notewin layout selftest (ribbon + tabs + editor metrics, C++17)\n");

    wcn::RibbonLayout ribbon(100, 50, fake_width);
    lcheck("ribbon count", ribbon.count(), wcn::kRibbonCount);
    lcheck("ribbon label 0", wcn::text_width(ribbon.label(0), fake_width), 7 * 7);
    lcheck("ribbon label 6", wcn::text_width(ribbon.label(6), fake_width), 6 * 7);
    wcn::Rect b0 = ribbon.button(0);
    lcheck("ribbon b0 x", b0.x, 104);
    lcheck("ribbon b0 w", b0.w, 7 * 7 + 8);
    lcheck("ribbon b0 y", b0.y, 52);
    lcheck("ribbon hit b0", ribbon.hit(105, 55), 0);
    lcheck("ribbon hit none", ribbon.hit(105, 45), -1);
    int anchor6 = 104;
    for (int i = 0; i < 6; ++i)
        anchor6 += wcn::text_width(ribbon.label(i), fake_width) + 12;
    lcheck("ribbon dropdown police", ribbon.dropdown_x(6), anchor6);
    lcheck("ribbon dropdown format",
           ribbon.dropdown_x(7),
           anchor6 + wcn::text_width(ribbon.label(6), fake_width) + 12);

    wcn::Rect fm = wcn::font_menu_rect(100, 50, fake_width);
    lcheck("font menu x", fm.x, anchor6);
    lcheck("font menu y", fm.y, 76);
    lcheck("font menu w", fm.w, 170);
    lcheck("font menu item0", wcn::font_menu_item(fm, 80), 0);
    lcheck("font menu item1", wcn::font_menu_item(fm, 104), 1);
    lcheck("font menu item2", wcn::font_menu_item(fm, 128), 2);
    lcheck("font menu outside", wcn::font_menu_item(fm, 60), -1);
    wcn::Rect fmt = wcn::format_menu_rect(100, 50, fake_width);
    lcheck("format menu x", fmt.x, ribbon.dropdown_x(7));
    lcheck("format menu h", fmt.h, 32);

    wcn::TabStripLayout tabs(0, 0, 800, 4);
    lcheck("tab w", tabs.tab_w(), 160);
    wcn::Rect t0 = tabs.tab(0);
    lcheck("tab0 x", t0.x, 4);
    lcheck("tab0 y", t0.y, 25);
    lcheck("tab0 w", t0.w, tabs.tab_w() - 2);
    lcheck("tab hit 0", tabs.hit(t0.x + 4, 30), 0);
    lcheck("tab hit close", tabs.hit(t0.x + t0.w - 2, 30), WC_NOTE_TAB_CLOSE_BASE);
    lcheck("tab hit none strip", tabs.hit(t0.x + 4, 10), WC_NOTE_TAB_NONE);
    wcn::Rect p = tabs.plus();
    lcheck("tab plus x", p.x, 4 + 4 * tabs.tab_w());
    lcheck("tab plus hit", tabs.hit(p.x + 2, 30), WC_NOTE_TAB_PLUS);
    lcheck("tab plus fits", tabs.plus_fits(), 1);
    wcn::TabStripLayout narrow(0, 0, 200, 8);
    lcheck("tab min width", narrow.tab_w(), 60);
    lcheck("tab narrow plus hidden", narrow.plus_fits(), 0);

    lcheck("line h normal", wcn::line_height(0, 100), 14);
    lcheck("line h big", wcn::line_height(1, 100), 24);
    lcheck("line h zoom", wcn::line_height(2, 200), 28);
    lcheck("line h floor", wcn::line_height(0, 40), 8);
    lcheck("wrap cols", wcn::wrap_cols(108, 8), 12);
    lcheck("wrap min", wcn::wrap_cols(20, 8), 4);
    lcheck("wrap bad cw", wcn::wrap_cols(108, 0), 100);
    lcheck("caret col 0", wcn::caret_column("abc", 3, 0, fake_width), 0);
    lcheck("caret col 1", wcn::caret_column("abc", 3, 8, fake_width), 1);
    lcheck("caret col 2", wcn::caret_column("abc", 3, 21, fake_width), 3);
    lcheck("caret col empty", wcn::caret_column("", 0, 50, fake_width), 0);

    serial_write("cxx: ribbon widths/hit, dropdowns, tab strip, line height, wrap and caret column ok\n");
    serial_write("step: cxx notewin layout ok (C++ layout engine shared with Bloc-notes)\n");
}
