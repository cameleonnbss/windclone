/* WindClone — C wrappers around wcl::BrowserLayout for the C browser. */
#include "browser_layout.h"
#include "browser_layout.hpp"

static wcl::BrowserLayout g_layout;

void wc_browser_layout_set_measure(int (*fn)(const char *, int, int, int))
{
    g_layout.set_measure(fn);
}

int wc_browser_text_w(const char *s, int len, int font, int bold)
{
    return g_layout.text_width(s, len, font, bold);
}

void wc_browser_box(const struct wc_browser_box_in *in,
                    struct wc_browser_box_out *out)
{
    if (in == 0 || out == 0) return;
    wcl::BoxModel m;
    m.margin.top = in->mt; m.margin.right = in->mr;
    m.margin.bottom = in->mb; m.margin.left = in->ml;
    m.border.top = in->bt; m.border.right = in->br;
    m.border.bottom = in->bb; m.border.left = in->bl;
    m.padding.top = in->pt; m.padding.right = in->pr;
    m.padding.bottom = in->pb; m.padding.left = in->pl;
    wcl::BlockBox b = g_layout.block_box(in->x, in->y, in->w, in->page_w,
                                         in->width_px, in->width_pct, in->align,
                                         in->ml_auto, in->mr_auto, in->box_sizing, m,
                                         in->width_cpx);
    out->x0 = b.x0; out->y0 = b.y0; out->bw = b.bw;
    out->cx = b.cx; out->cy = b.cy; out->cw = b.cw;
}

int wc_browser_border_bottom(int y0, int bottom, int pb, int bdr)
{
    return g_layout.border_bottom(y0, bottom, pb, bdr);
}

int wc_browser_next_y(int end_y, int mb)
{
    return g_layout.next_y(end_y, mb);
}

int wc_browser_inline_wrap(int x, int left, int right, int started, int ww)
{
    return g_layout.inline_wrap(x, left, right, started, ww);
}

int wc_browser_calc(const char *expr, int *px, int *pct)
{
    wcl::CalcLen r = g_layout.calc_length(expr, 0);
    if (px) *px = r.px;
    if (pct) *pct = r.pct;
    return r.ok;
}

int wc_browser_grid_place(const struct wc_browser_grid_item *items, int n, int ncol,
                          int max_rows, struct wc_browser_grid_pos *out)
{
    if (!items || !out) return 0;
    wcl::GridItemSpec spec[48] = {};
    wcl::GridPos pos[48] = {};
    if (n > 48) n = 48;
    for (int i = 0; i < n; i++) {
        spec[i].col_start = items[i].col_start;
        spec[i].col_span = items[i].col_span;
        spec[i].row_start = items[i].row_start;
        spec[i].row_span = items[i].row_span;
    }
    int rows = g_layout.grid_place(spec, n, ncol, max_rows, pos);
    for (int i = 0; i < n; i++) {
        out[i].col = pos[i].col;
        out[i].row = pos[i].row;
        out[i].col_span = pos[i].col_span;
        out[i].row_span = pos[i].row_span;
    }
    return rows;
}
