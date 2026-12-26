/* Host test for the C++ Notepad layout engine (src/kernel/include/notewin_layout.hpp):
 * Fluent ribbon measurement/hit zones, Font/Format dropdowns, tab strip,
 * editor line height, wrap columns and caret column hit test.
 *
 * The same header is compiled freestanding into the kernel by
 * src/kernel/ui/notewin_layout.cpp and exercised by the boot self-test in QEMU.
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/kernel/include/notewin_layout.hpp"

using wcn::Rect;
using wcn::RibbonLayout;
using wcn::TabStripLayout;

static int failures;

static void check(const char *name, int got, int want)
{
    if (got != want) {
        std::printf("FAIL %-30s got %d want %d\n", name, got, want);
        failures++;
    } else {
        std::printf("ok   %-30s %d\n", name, got);
    }
}

static int measured(const char *s)
{
    int n = 0;
    while (s[n])
        ++n;
    return n * 7;
}

static int fixed6(const char *)
{
    return 6; /* every glyph/word is 6 px wide */
}

int main()
{
    check("ribbon count", wcn::kRibbonCount, 12);
    check("label 0 Nouveau", std::strcmp(wcn::ribbon_labels()[0], "Nouveau"), 0);
    check("label 6 Police", std::strcmp(wcn::ribbon_labels()[6], "Police"), 0);
    check("label 11 Apercu", std::strcmp(wcn::ribbon_labels()[11], "Apercu"), 0);

    RibbonLayout r(100, 50, measured);
    Rect b0 = r.button(0);
    check("b0 x", b0.x, 104);
    check("b0 y", b0.y, 52);
    check("b0 w", b0.w, 7 * 7 + 8);
    check("b0 text fits", b0.w > measured("Nouveau"), 1);
    Rect b1 = r.button(1);
    check("b1 x gap", b1.x, b0.x + b0.w + 4);
    check("hit b0", r.hit(b0.x, b0.y), 0);
    check("hit b0 end", r.hit(b0.x + b0.w - 1, b0.y + 21), 0);
    check("miss gap", r.hit(b0.x + b0.w, b0.y + 4), -1);
    check("miss above", r.hit(b0.x + 2, b0.y - 1), -1);
    const char *const *l = wcn::ribbon_labels();
    int anchor6 = 104;
    for (int i = 0; i < 6; ++i)
        anchor6 += measured(l[i]) + 12;
    check("police anchor", r.dropdown_x(6), anchor6);
    check("format anchor", r.dropdown_x(7), anchor6 + measured(l[6]) + 12);
    check("hit police", r.hit(r.dropdown_x(6) + 2, 60), 6);
    check("hit format", r.hit(r.dropdown_x(7) + 2, 60), 7);

    Rect fm = wcn::font_menu_rect(100, 50, measured);
    check("font menu x", fm.x, anchor6);
    check("font menu y", fm.y, 76);
    check("font menu w", fm.w, 170);
    check("font menu h", fm.h, 80);
    check("font item 0", wcn::font_menu_item(fm, fm.y), 0);
    check("font item 1", wcn::font_menu_item(fm, fm.y + 28), 1);
    check("font item 2", wcn::font_menu_item(fm, fm.y + 52), 2);
    check("font item padding", wcn::font_menu_item(fm, fm.y + 76), 3);
    check("font item out", wcn::font_menu_item(fm, fm.y - 1), -1);
    Rect fmt = wcn::format_menu_rect(100, 50, measured);
    check("format menu x", fmt.x, r.dropdown_x(7));
    check("format menu y", fmt.y, 76);
    check("format menu w", fmt.w, 250);
    check("format menu h", fmt.h, 32);

    TabStripLayout t(10, 20, 800, 4);
    int tw = 160; /* (800-38)/4 = 190, clamped to 160 */
    check("tab w", t.tab_w(), tw);
    Rect t0 = t.tab(0);
    check("tab0 x", t0.x, 14);
    check("tab0 y", t0.y, 45);
    check("tab0 w", t0.w, tw - 2);
    check("tab0 h", t0.h, 21);
    check("tab2 x", t.tab(2).x, 14 + 2 * tw);
    check("tab hit 0", t.hit(t0.x + 4, 50), 0);
    check("tab hit 1", t.hit(t.tab(1).x + 4, 50), 1);
    check("tab hit close 2", t.hit(t.tab(2).x + t.tab(2).w - 1, 50),
          WC_NOTE_TAB_CLOSE_BASE - 2);
    check("tab miss gap", t.hit(t0.x + t0.w, 50), WC_NOTE_TAB_NONE);
    check("tab miss strip", t.hit(t0.x + 4, 20), WC_NOTE_TAB_NONE);
    Rect p = t.plus();
    check("plus x", p.x, 14 + 4 * tw);
    check("plus w", p.w, 24);
    check("plus hit", t.hit(p.x + 1, 50), WC_NOTE_TAB_PLUS);
    check("plus tail", t.hit(p.x + 26, 50), WC_NOTE_TAB_NONE);
    check("plus fits", t.plus_fits(), 1);
    TabStripLayout tmax(0, 0, 400, 2);
    check("tab max width", tmax.tab_w(), 160);
    TabStripLayout tmin(0, 0, 300, 8);
    check("tab min width", tmin.tab_w(), 60);
    check("narrow plus hidden", tmin.plus_fits(), 0);
    check("narrow plus miss", tmin.hit(tmin.plus().x + 1, 30), WC_NOTE_TAB_NONE);
    check("tab one tab", TabStripLayout(0, 0, 800, 1).tab_w(), 160);

    check("line normal", wcn::line_height(0, 100), 14);
    check("line big", wcn::line_height(1, 100), 24);
    check("line bold", wcn::line_height(2, 100), 14);
    check("line zoom 75", wcn::line_height(0, 75), 10);
    check("line zoom 200 big", wcn::line_height(1, 200), 48);
    check("line floor", wcn::line_height(0, 40), 8);
    check("wrap normal", wcn::wrap_cols(108, 8), 12);
    check("wrap min", wcn::wrap_cols(20, 8), 4);
    check("wrap bad cw", wcn::wrap_cols(108, 0), 100);
    check("caret 0", wcn::caret_column("abc", 3, 0, measured), 0);
    check("caret 1", wcn::caret_column("abc", 3, 8, measured), 1);
    check("caret 2", wcn::caret_column("abc", 3, 15, measured), 2);
    check("caret end", wcn::caret_column("abc", 3, 21, measured), 3);
    check("caret empty", wcn::caret_column("", 0, 50, measured), 0);
    check("caret fixed", wcn::caret_column("abcd", 4, 13, fixed6), 2);

    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("CXX NOTEWIN LAYOUT TEST OK\n");
    return 0;
}
