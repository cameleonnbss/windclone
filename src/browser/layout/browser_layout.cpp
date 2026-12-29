/* WindClone browser layout engine (C++17, freestanding).
 * Box model, block geometry and inline flow. */
#include "browser_layout.hpp"

namespace wcl {

int BrowserLayout::text_width(const char *s, int len, int font, int bold) const
{
    if (len <= 0 || s == 0) return 0;
    if (measure_) return measure_(s, len, font, bold);
    return len * 7;
}

BlockBox BrowserLayout::block_box(int x, int y, int avail_w, int page_w,
                                  int width_px, int width_pct, int align,
                                  int ml_auto, int mr_auto, int box_sizing,
                                  const BoxModel &m, int width_cpx, int allow_wide) const
{
    BlockBox b;
    int ml = m.margin.left, mr = m.margin.right;
    int avail = avail_w - ml - mr;
    if (avail < 20) avail = 20;
    /* Horizontal padding + border: added to an explicit width under the
     * default content-box model, already included under border-box. */
    int hpad = m.border.left + m.border.right + m.padding.left + m.padding.right;
    int bw = avail;
    if (width_px > 0) bw = box_sizing ? width_px : width_px + hpad;
    else if (width_pct > 0) {
        int inner = avail_w * width_pct / 100 + width_cpx;
        if (inner < 0) inner = 0;
        bw = box_sizing ? inner : inner + hpad;
    }
    if (!allow_wide && bw > avail_w) bw = avail_w;
    if (bw < 12) bw = 12;
    int x0 = x + ml;
    if (width_px > 0 || width_pct > 0) {
        if (ml_auto && mr_auto) x0 = x + (avail_w - bw) / 2;
        else if (align == 1) x0 = x + (avail_w - bw) / 2;
        else if (align == 2) x0 = x + avail_w - bw - mr;
    }
    if (x0 < 0) x0 = 0;
    if (!allow_wide && x0 + bw > page_w - 2) bw = page_w - 2 - x0;
    int y0 = y + m.margin.top;
    int cx = x0 + m.border.left + m.padding.left;
    int cy = y0 + m.border.top + m.padding.top;
    int cw = bw - hpad;
    if (cw < 12) cw = 12;
    b.x0 = x0; b.y0 = y0; b.bw = bw;
    b.cx = cx; b.cy = cy; b.cw = cw;
    b.mt = m.margin.top; b.mb = m.margin.bottom;
    return b;
}

int BrowserLayout::border_bottom(int y0, int content_bottom,
                                 int padding_bottom, int border_w) const
{
    int end_y = content_bottom + padding_bottom + border_w;
    if (end_y < y0 + 2) end_y = y0 + 2;
    return end_y;
}

int BrowserLayout::next_y(int end_y, int margin_bottom) const
{
    return end_y + margin_bottom;
}

int BrowserLayout::inline_wrap(int x, int left, int right, int started,
                               int word_w) const
{
    (void)left;
    return (started && x + word_w > right) ? 1 : 0;
}

int BrowserLayout::layout_inline(const char *text, int len, int left, int top,
                                 int width, int line_h, int font, int bold,
                                 InlinePlacement *out, int cap,
                                 int *out_bottom) const
{
    if (width < 1) width = 1;
    if (line_h < 1) line_h = 1;
    int x = left, y = top;
    int count = 0;
    int space_w = text_width(" ", 1, font, bold);
    int i = 0;
    int first_on_line = 1;
    while (i < len) {
        while (i < len && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r'))
            i++;
        int start = i;
        while (i < len && text[i] != ' ' && text[i] != '\t' && text[i] != '\n' && text[i] != '\r')
            i++;
        if (i <= start) break;
        int ww = text_width(text + start, i - start, font, bold);
        if (!first_on_line) {
            if (inline_wrap(x, left, left + width, 1, space_w + ww)) {
                x = left;
                y += line_h;
            } else {
                x += space_w;
            }
        }
        if (inline_wrap(x, left, left + width, first_on_line ? 0 : 1, ww)) {
            x = left;
            y += line_h;
        }
        if (out != 0 && count < cap) {
            out[count].x = x;
            out[count].y = y;
            out[count].w = ww;
        }
        count++;
        x += ww;
        first_on_line = 0;
    }
    if (out_bottom) *out_bottom = y + line_h;
    return count;
}

int BrowserLayout::layout_blocks(int y, const int *outer_heights, int count,
                                 int *out_y) const
{
    int cur = y;
    for (int i = 0; i < count; ++i) {
        if (out_y) out_y[i] = cur;
        int h = outer_heights ? outer_heights[i] : 0;
        if (h < 0) h = 0;
        cur += h;
    }
    return cur;
}
} // namespace wcl
