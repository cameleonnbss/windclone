/* WindClone browser layout engine (C++17, freestanding).
 * Box model (margin/border/padding), block geometry and positions, inline
 * word wrapping driven by a pluggable text measure callback. */
#ifndef WCL_BROWSER_LAYOUT_HPP
#define WCL_BROWSER_LAYOUT_HPP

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
                       int box_sizing, const BoxModel &m) const;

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

private:
    MeasureFn measure_;
};

} // namespace wcl

#endif
