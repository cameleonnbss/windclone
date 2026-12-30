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
                                         in->width_cpx, in->allow_wide);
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
    return wc_browser_calc_ex(expr, 0, 0, 0, px, pct);
}

int wc_browser_calc_ex(const char *expr, int parent_px, int font_px, int root_px,
                       int *px, int *pct)
{
    wcl::CalcLen r = g_layout.calc_length_ex(expr, parent_px, font_px, root_px);
    if (px) *px = r.px;
    if (pct) *pct = r.pct;
    return r.ok;
}

int wc_browser_calc_units(const char *expr, int parent_px, int font_px, int root_px,
                          int vw, int vh, int ch_px, int ex_px,
                          int *px, int *pct)
{
    wcl::CalcLen r = g_layout.calc_length_units(expr, parent_px, font_px, root_px,
                                                vw, vh, ch_px, ex_px);
    if (px) *px = r.px;
    if (pct) *pct = r.pct;
    return r.ok;
}

int wc_browser_grid_place(const struct wc_browser_grid_item *items, int n, int ncol,
                          int max_rows, struct wc_browser_grid_pos *out)
{
    return wc_browser_grid_place_ex(items, n, ncol, max_rows, 0, out);
}

int wc_browser_grid_place_ex(const struct wc_browser_grid_item *items, int n, int ncol,
                             int max_rows, int dense, struct wc_browser_grid_pos *out)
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
    int rows = g_layout.grid_place(spec, n, ncol, max_rows, pos, dense);
    for (int i = 0; i < n; i++) {
        out[i].col = pos[i].col;
        out[i].row = pos[i].row;
        out[i].col_span = pos[i].col_span;
        out[i].row_span = pos[i].row_span;
    }
    return rows;
}

int wc_browser_grid_shorthand(const char *v, int is_grid,
                              struct wc_browser_grid_short *out)
{
    if (!out) return 0;
    return g_layout.grid_shorthand(v, is_grid, out);
}

int wc_browser_tracks_parse(const char *v, struct wc_browser_tracks *out)
{
    return g_layout.tracks_parse(v, out);
}

int wc_browser_tracks_ncol(const struct wc_browser_tracks *tr, int cw, int gap)
{
    return g_layout.tracks_ncol(tr, cw, gap);
}

int wc_browser_tracks_size(const struct wc_browser_tracks *tr, int cw, int gap,
                           int force_ncol, const unsigned char *used,
                           int *colw, unsigned char *live)
{
    return g_layout.tracks_size(tr, cw, gap, force_ncol, used, colw, live);
}

int wc_browser_tracks_size_cap(const struct wc_browser_tracks *tr, int cw, int gap,
                               int force_ncol, const unsigned char *used,
                               int *colw, unsigned char *live, const int *maxcap)
{
    return g_layout.tracks_size(tr, cw, gap, force_ncol, used, colw, live, maxcap);
}

int wc_browser_grid_place_col(const struct wc_browser_grid_item *items, int n, int nrow,
                              int max_cols, int dense, struct wc_browser_grid_pos *out)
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
    int cols = g_layout.grid_place_col(spec, n, nrow, max_cols, pos, dense);
    for (int i = 0; i < n; i++) {
        out[i].col = pos[i].col;
        out[i].row = pos[i].row;
        out[i].col_span = pos[i].col_span;
        out[i].row_span = pos[i].row_span;
    }
    return cols;
}

int wc_browser_flex_lines(const int *main_sz, int n, int avail_main, int gap, int wrap,
                          int *line_start, int *line_cnt, int cap)
{
    return g_layout.flex_lines(main_sz, n, avail_main, gap, wrap, line_start, line_cnt, cap);
}

int wc_browser_align_content(int mode, int nlines, int free_cross,
                             int *off, int *extra, int *gap_add)
{
    return g_layout.align_content(mode, nlines, free_cross, off, extra, gap_add);
}

int wc_browser_media_eval(const char *cond, int vw, int vh, int root_px)
{
    return g_layout.media_eval(cond, vw, vh, root_px);
}

int wc_browser_cascade_cmp(int spec_a, int order_a, int spec_b, int order_b)
{
    return g_layout.cascade_cmp(spec_a, order_a, spec_b, order_b);
}

int wc_browser_stacking_cmp(int z_a, int order_a, int z_b, int order_b)
{
    return g_layout.stacking_cmp(z_a, order_a, z_b, order_b);
}

int wc_browser_srcset_pick(const char *srcset, const char *sizes, int vw, int vh,
                           int root_px, int *out_start, int *out_len)
{
    return g_layout.srcset_pick(srcset, sizes, vw, vh, root_px, out_start, out_len);
}

void wc_browser_fit_rect(int fit, int bw, int bh, int nw, int nh,
                         int *dx, int *dy, int *dw, int *dh)
{
    g_layout.fit_rect(fit, bw, bh, nw, nh, dx, dy, dw, dh);
}

int wc_browser_table_cols(int ncol, int table_w, int fixed, const int *px,
                          const int *pct, const int *weight, int *out_w)
{
    return g_layout.table_cols(ncol, table_w, fixed, px, pct, weight, out_w);
}
