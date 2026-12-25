/* WindClone — C++ Notepad layout engine: Fluent ribbon, dropdowns, tabs,
 * editor metrics and text-measured hit zones (freestanding).
 *
 * notewin.c used to repeat the 12-button ribbon walk in drawing, clicking
 * and the Font/Format dropdown anchors, and duplicated the tab strip and
 * editor geometry. This header owns those layouts. Widths come from a
 * MeasureFn callback: the kernel passes gfx_text_ui_width() for the ribbon
 * and the scaled editor fonts for caret hit tests; the hosted test passes a
 * deterministic fake measure. No libc/libstdc++.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NOTEWIN_LAYOUT_HPP
#define WINDCLONE_NOTEWIN_LAYOUT_HPP

#include "notewin_layout.h"

namespace wcn {

using MeasureFn = int (*)(const char *);

struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const
    {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

inline constexpr int kRibbonCount = WC_NOTE_RIBBON_COUNT;
inline constexpr int kRibbonGap = 4;
inline constexpr int kRibbonPad = 8;
inline constexpr int kTabPlusW = 26;
inline constexpr int kTabCloseW = 16;

inline const char *const *ribbon_labels()
{
    static const char *const labels[kRibbonCount] = {
        "Nouveau", "Ouvrir", "Enregistrer", "Annuler",
        "Rétablir", "Rechercher", "Police", "Format", "Fermer", "PDF",
        "Imprimer", "Apercu"
    };
    return labels;
}

inline int text_width(const char *s, MeasureFn measure)
{
    return (s != 0 && measure != 0) ? measure(s) : 0;
}

/* Fluent compact ribbon: buttons start at wx+4, width = measured label + 8,
 * then 4 px gap; the bar sits at wy+2 with a 22 px row. The old
 * note_police_x/note_format_x anchors are exactly button(6).x/button(7).x. */
struct RibbonLayout {
    int wx, wy;
    MeasureFn measure;
    RibbonLayout(int wx_, int wy_, MeasureFn m) : wx(wx_), wy(wy_), measure(m) {}

    int count() const { return kRibbonCount; }
    const char *label(int i) const
    {
        const char *const *l = ribbon_labels();
        return (i >= 0 && i < kRibbonCount) ? l[i] : "";
    }
    Rect button(int i) const
    {
        const char *const *l = ribbon_labels();
        if (i < 0)
            i = 0;
        if (i >= kRibbonCount)
            i = kRibbonCount - 1;
        int x = wx + 4;
        for (int k = 0; k < i; ++k)
            x += text_width(l[k], measure) + kRibbonPad + kRibbonGap;
        int w = text_width(l[i], measure) + kRibbonPad;
        return { x, wy + 2, w, 22 };
    }
    int button_x(int i) const { return button(i).x; }
    int hit(int mx, int my) const
    {
        for (int i = 0; i < kRibbonCount; ++i)
            if (button(i).contains(mx, my))
                return i;
        return -1;
    }
    int dropdown_x(int opener) const { return button(opener).x; }
};

/* Font dropdown (3 rows, 24 px pitch) opens under "Police"; Format dropdown
 * (wrap toggle) opens under "Format". Both at wy+26 like the old code. */
inline Rect font_menu_rect(int wx, int wy, MeasureFn measure)
{
    RibbonLayout r(wx, wy, measure);
    return { r.dropdown_x(6), wy + 26, 170, 80 };
}

inline int font_menu_item(const Rect &panel, int my)
{
    if (my < panel.y || my >= panel.y + panel.h)
        return -1;
    return (my - (panel.y + 4)) / 24; /* 0..3; caller accepts only 0..2 */
}

inline Rect format_menu_rect(int wx, int wy, MeasureFn measure)
{
    RibbonLayout r(wx, wy, measure);
    return { r.dropdown_x(7), wy + 26, 250, 32 };
}

/* Tab strip: n tabs in the 22 px strip at wy+24, plus button after them.
 * Tab width is (ww-8-plusw-4)/n clamped to 60..160; each visual tab is
 * tw-2 wide starting at wy+25 and leaves the last 16 px as the close zone.
 * Hit test returns the tab index, WC_NOTE_TAB_CLOSE_BASE-i for its close
 * zone, WC_NOTE_TAB_PLUS for the plus button, or WC_NOTE_TAB_NONE. */
struct TabStripLayout {
    int wx, wy, ww, n;
    TabStripLayout(int wx_, int wy_, int ww_, int n_)
        : wx(wx_), wy(wy_), ww(ww_), n(n_ < 1 ? 1 : n_) {}

    int tab_w() const
    {
        int tw = (ww - 8 - kTabPlusW - 4) / n;
        if (tw > 160)
            tw = 160;
        if (tw < 60)
            tw = 60;
        return tw;
    }
    Rect tab(int i) const
    {
        int tw = tab_w();
        if (i < 0)
            i = 0;
        if (i >= n)
            i = n - 1;
        return { wx + 4 + i * tw, wy + 25, tw - 2, 21 };
    }
    Rect plus() const
    {
        int tw = tab_w();
        return { wx + 4 + n * tw, wy + 25, kTabPlusW - 2, 21 };
    }
    bool plus_fits() const { return plus().x + kTabPlusW <= wx + ww; }
    int hit(int mx, int my) const
    {
        if (my < wy + 24 || my >= wy + 46)
            return WC_NOTE_TAB_NONE;
        for (int i = 0; i < n; ++i) {
            Rect r = tab(i);
            if (mx >= r.x && mx < r.x + r.w) {
                if (mx >= r.x + r.w - kTabCloseW)
                    return WC_NOTE_TAB_CLOSE_BASE - i;
                return i;
            }
        }
        Rect p = plus();
        if (plus_fits() && mx >= p.x && mx < p.x + kTabPlusW)
            return WC_NOTE_TAB_PLUS;
        return WC_NOTE_TAB_NONE;
    }
};

/* Editor metrics shared by drawing, scrolling and wrapping. The line height
 * follows the selected typeface and zoom, with an 8 px floor; wrap columns
 * subtract the 8 px inner margin and keep at least 4 columns. */
inline int line_height(int font_sel, int zoom_pct)
{
    int base = (font_sel == 1) ? 24 : 14;
    int h = base * zoom_pct / 100;
    return h < 8 ? 8 : h;
}

inline int wrap_cols(int width, int char_w)
{
    if (char_w < 1)
        char_w = 1;
    int cols = (width - 8) / char_w;
    return cols < 4 ? 4 : cols;
}

/* Caret column from a click: advance by measured glyph widths until the
 * click lies left of the glyph midpoint. This is the text-measuring half of
 * the editor hit test; the kernel measure uses the selected scaled font. */
inline int caret_column(const char *line, int len, int rel_x, MeasureFn measure)
{
    if (line == 0 || len <= 0)
        return 0;
    int col = 0;
    int cx = 0;
    while (col < len) {
        char s[2] = { line[col], '\0' };
        int cw = text_width(s, measure);
        if (rel_x < cx + cw / 2)
            break;
        cx += cw;
        ++col;
    }
    return col;
}

} // namespace wcn

#endif
