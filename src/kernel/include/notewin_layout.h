/* WindClone — C ABI to the C++ Notepad layout engine.
 *
 * notewin_layout.hpp/.cpp owns the Fluent ribbon geometry (12 measured
 * buttons, hover/open rects, dropdown anchors), the Font/Format dropdown
 * hit zones, the tab strip (tab rects, close zone, plus button), the editor
 * line height and wrap columns, and the caret column hit test driven by the
 * scaled text-measure callback. notewin.c draws and hit-tests through these
 * entry points.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NOTEWIN_LAYOUT_H
#define WINDCLONE_NOTEWIN_LAYOUT_H

#ifdef __cplusplus
extern "C" {
#endif

struct wc_note_rect {
    int x, y, w, h;
};

enum {
    WC_NOTE_RIBBON_COUNT = 12,
    WC_NOTE_TAB_NONE = -1,
    WC_NOTE_TAB_PLUS = -2,
    WC_NOTE_TAB_CLOSE_BASE = -100
};

int wc_note_ribbon_count(void);
const char *wc_note_ribbon_label(int index);
int wc_note_ribbon_rect(int wx, int wy, int index, struct wc_note_rect *out);
int wc_note_ribbon_hit(int wx, int wy, int mx, int my);
int wc_note_dropdown_x(int wx, int opener_index);

int wc_note_font_menu_rect(int wx, int wy, struct wc_note_rect *out);
int wc_note_font_menu_hit(int wx, int wy, int mx, int my);
int wc_note_format_menu_rect(int wx, int wy, struct wc_note_rect *out);
int wc_note_format_menu_hit(int wx, int wy, int mx, int my);

int wc_note_tab_rect(int wx, int wy, int ww, int ntab, int index,
                     struct wc_note_rect *out);
int wc_note_plus_rect(int wx, int wy, int ww, int ntab,
                      struct wc_note_rect *out);
int wc_note_plus_fits(int wx, int wy, int ww, int ntab);
int wc_note_tab_hit(int wx, int wy, int ww, int ntab, int mx, int my);

int wc_note_line_height(int font_sel, int zoom_pct);
int wc_note_wrap_cols(int width, int char_w);
int wc_note_caret_col(const char *line, int len, int rel_x,
                      int font_sel, int zoom_pct);

void notewin_layout_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
