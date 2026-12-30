/* WindClone browser layout engine (C++17, freestanding).
 * Box model (margin/border/padding), block geometry and positions, inline
 * word wrapping driven by a pluggable text measure callback. */
#ifndef WCL_BROWSER_LAYOUT_HPP
#define WCL_BROWSER_LAYOUT_HPP

#include "browser_layout.h"

namespace wcl {

struct Rect {
    int x, y, w, h;
};

struct Edges {
    int top, right, bottom, left;
};

struct BoxModel {
    Edges margin;
    Edges border;
    Edges padding;
};

struct BlockBox {
    int x0, y0;       /* border box top-left */
    int bw;           /* border box width */
    int cx, cy;       /* content box top-left */
    int cw;           /* content width */
    int mt, mb;       /* vertical margins kept for the caller */
};

struct InlinePlacement {
    int x, y, w;
};

/* Result of a length expression: px + pct% of the containing length. */
struct CalcLen {
    int ok;   /* 1 when the expression is supported */
    int px, pct;
};

/* Explicit grid placement: start lines are 1-based, 0 means auto. */
struct GridItemSpec {
    int col_start, col_span, row_start, row_span;
};

struct GridPos {
    int col, row, col_span, row_span;
};

typedef int (*MeasureFn)(const char *text, int len, int font, int bold);

class BrowserLayout {
public:
    BrowserLayout() : measure_(0) {}

    void set_measure(MeasureFn fn) { measure_ = fn; }
    int text_width(const char *s, int len, int font, int bold) const;

    /* Resolve a block's horizontal/vertical box model against an available
     * width and page width, matching the browser's CSS-ish rules (width px/%,
     * auto centering, right alignment, page-edge clamp, min content width). */
    BlockBox block_box(int x, int y, int avail_w, int page_w, int width_px,
                       int width_pct, int align, int ml_auto, int mr_auto,
                       int box_sizing, const BoxModel &m,
                       int width_cpx = 0, int allow_wide = 0) const;

    /* Evaluate a length expression: calc() with + - between px/% terms and
     * * or / by a plain number, or a single plain length. Unsupported forms
     * (nested functions, other units, division by zero) return ok = 0. */
    CalcLen calc_length(const char *expr, int parent_px) const;

    /* Same, with the context needed by em (font_px), rem (root_px) and
     * min()/max()/clamp(). Percentages inside min()/max()/clamp() compare
     * against parent_px (containing width); a function that needs that width
     * fails when parent_px <= 0 so the caller can resolve it later. */
    CalcLen calc_length_ex(const char *expr, int parent_px, int font_px,
                           int root_px) const;

    /* Same, with viewport units: vw/vh against vw/vh px, vmin/vmax against
     * the smaller/larger of the two, ch/ex against ch_px/ex_px. Units whose
     * context is 0 fail (ok = 0), so existing callers keep the old rules. */
    CalcLen calc_length_units(const char *expr, int parent_px, int font_px,
                              int root_px, int vw, int vh, int ch_px,
                              int ex_px) const;

    /* Place grid items into ncol columns (1..8). Explicit starts are kept
     * when free, collisions move to the next free slot, auto items use a
     * sparse row/column cursor, or the first free slot when dense != 0.
     * Returns the number of rows used. */
    int grid_place(const GridItemSpec *items, int n, int ncol, int max_rows,
                   GridPos *out, int dense = 0) const;

    /* grid-auto-flow: column [dense] placement: auto items fill the nrow
     * rows of a column before moving to the next column (implicit columns
     * up to max_cols). Returns the number of columns used. */
    int grid_place_col(const GridItemSpec *items, int n, int nrow, int max_cols,
                       GridPos *out, int dense = 0) const;

    /* Split the grid-template / grid shorthands into rows, columns, quoted
     * area rows and auto-flow flags. Returns out->ok (1 parsed, 2 none). */
    int grid_shorthand(const char *v, int is_grid,
                       struct wc_browser_grid_short *out) const;

    /* Grid track lists: parse minmax(), fit-content(), fr/px/%/auto and
     * repeat() including repeat(auto-fill|auto-fit, <track>). */
    int tracks_parse(const char *v, struct wc_browser_tracks *out) const;

    /* Number of columns for the container width: explicit tracks plus the
     * auto-fill/auto-fit repeat count, capped at 8. */
    int tracks_ncol(const struct wc_browser_tracks *tr, int cw, int gap) const;

    /* Resolve column widths. force_ncol > ncol adds 1fr tracks. used[k] is
     * non-zero when an item occupies column k; under auto-fit empty repeated
     * tracks collapse to width 0 with live[k] = 0 (no gap). Returns the
     * column count. */
    int tracks_size(const struct wc_browser_tracks *tr, int cw, int gap,
                    int force_ncol, const unsigned char *used,
                    int *colw, unsigned char *live,
                    const int *maxcap = 0) const;

    int border_bottom(int y0, int content_bottom, int padding_bottom,
                      int border_w) const;
    int next_y(int end_y, int margin_bottom) const;

    /* Inline flow: true when a word must wrap to the next line. */
    int inline_wrap(int x, int left, int right, int started, int word_w) const;

    /* Lay out whitespace-separated words of a text run into placements using
     * text_width(); returns placement count (may exceed cap) and bottom y. */
    int layout_inline(const char *text, int len, int left, int top, int width,
                      int line_h, int font, int bold, InlinePlacement *out,
                      int cap, int *out_bottom) const;

    /* Stack blocks vertically; outer_heights include margin-bottom. */
    int layout_blocks(int y, const int *outer_heights, int count,
                      int *out_y) const;

    /* --- CSS layout helpers for real pages --- */
    /* Split flex items into lines (wrap = 0: one line). main_sz holds each
     * item's main size. Fills line_start/line_cnt (cap entries), returns the
     * line count. */
    int flex_lines(const int *main_sz, int n, int avail_main, int gap, int wrap,
                   int *line_start, int *line_cnt, int cap) const;

    /* align-content: mode 0 flex-start, 1 flex-end, 2 center, 3 space-between,
     * 4 space-around, 5 stretch, 6 space-evenly. free_cross is the space left
     * after the lines and the base gap. Fills off[i] (offset of line i),
     * extra[i] (cross growth, stretch only) and *gap_add (extra gap). */
    int align_content(int mode, int nlines, int free_cross, int *off,
                      int *extra, int *gap_add) const;

    /* Media query condition: comma (or) list, "not"/"only", media types and
     * (feature: value) with px/em/rem/vw/vh. root_px resolves em/rem. */
    int media_feature(const char *s, int len, int vw, int vh, int root_px) const;
    int media_eval(const char *cond, int vw, int vh, int root_px) const;

    /* Cascade: positive when declaration a (spec, order) wins over b. */
    int cascade_cmp(int spec_a, int order_a, int spec_b, int order_b) const;

    /* Paint order key: positive when element a paints above b. z-index first
     * (negative below normal flow, positive above), document order breaks
     * ties so later positioned elements sit on top. */
    int stacking_cmp(int z_a, int order_a, int z_b, int order_b) const;

    /* srcset + sizes: choose the best candidate for viewport vw x vh, with
     * root_px for em in sizes. Returns the candidate index and the URL span
     * (out_start/out_len) inside srcset, -1 when none. */
    int srcset_pick(const char *srcset, const char *sizes, int vw, int vh,
                    int root_px, int *out_start, int *out_len) const;

    /* object-fit: fit 1 fill, 2 cover, 3 contain, 4 scale-down, 5 none.
     * Gives the drawn rectangle (dx, dy, dw, dh) inside the box. */
    void fit_rect(int fit, int bw, int bh, int nw, int nh,
                  int *dx, int *dy, int *dw, int *dh) const;

    /* Table column widths: px/pct are explicit column widths, weight the
     * content width for auto layout. Fills out_w[ncol], returns the total. */
    int table_cols(int ncol, int table_w, int fixed, const int *px,
                   const int *pct, const int *weight, int *out_w) const;

private:
    MeasureFn measure_;
};

} // namespace wcl

#endif
