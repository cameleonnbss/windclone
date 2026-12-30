/* WindClone — C ABI for the C++ browser layout engine. */
#ifndef WCL_BROWSER_LAYOUT_H
#define WCL_BROWSER_LAYOUT_H

#ifdef __cplusplus
extern "C" {
#endif

struct wc_browser_box_in {
    int x, y, w, page_w;
    int width_px, width_pct, align, ml_auto, mr_auto;
    int mt, mr, mb, ml;
    int bt, br, bb, bl;   /* border widths: top, right, bottom, left */
    int pt, pr, pb, pl;   /* padding per side */
    int box_sizing;       /* 0 content-box (default), 1 border-box */
    int width_cpx;        /* px part of a calc() width, added to width_pct */
    int allow_wide;       /* 1 inside a horizontal overflow box: do not clamp */
};

struct wc_browser_grid_item {
    int col_start, col_span, row_start, row_span;
};

struct wc_browser_grid_pos {
    int col, row, col_span, row_span;
};

struct wc_browser_box_out {
    int x0, y0, bw, cx, cy, cw;
};

/* Split of the grid-template / grid shorthands: rows and columns in the
 * syntax of grid-template-rows / grid-template-columns, area rows (with
 * their quotes) in areas, auto-flow flags. ok: 0 invalid, 1 parsed, 2 none. */
struct wc_browser_grid_short {
    int ok, auto_flow, dense, has_areas, col_flow;
    char rows[64], cols[64], areas[120];
};

/* One grid track: minimum and maximum size. k: 0 px, 1 %, 2 fr, 3 auto.
 * fit is set for fit-content(px): minimum auto, maximum capped at maxv. */
struct wc_browser_track {
    signed char mink, maxk;
    unsigned char fit, mm; /* mm: explicit minmax() or fit-content() track */
    short minv, maxv;
};

/* Parsed grid-template-columns / rows. auto_mode: 0 none, 1 auto-fill,
 * 2 auto-fit; rep is the track repeated by repeat(auto-fill|auto-fit, ...). */
struct wc_browser_tracks {
    signed char ok, auto_mode, n, pad;
    struct wc_browser_track t[8];
    struct wc_browser_track rep;
};

int wc_browser_tracks_parse(const char *v, struct wc_browser_tracks *out);
int wc_browser_tracks_ncol(const struct wc_browser_tracks *tr, int cw, int gap);
int wc_browser_tracks_size(const struct wc_browser_tracks *tr, int cw, int gap,
                           int force_ncol, const unsigned char *used,
                           int *colw, unsigned char *live);
int wc_browser_tracks_size_cap(const struct wc_browser_tracks *tr, int cw, int gap,
                               int force_ncol, const unsigned char *used,
                               int *colw, unsigned char *live, const int *maxcap);

void wc_browser_layout_set_measure(int (*fn)(const char *, int, int, int));
int wc_browser_text_w(const char *s, int len, int font, int bold);
void wc_browser_box(const struct wc_browser_box_in *in, struct wc_browser_box_out *out);
int wc_browser_border_bottom(int y0, int bottom, int pb, int bdr);
int wc_browser_next_y(int end_y, int mb);
int wc_browser_inline_wrap(int x, int left, int right, int started, int ww);
int wc_browser_calc(const char *expr, int *px, int *pct);
int wc_browser_calc_ex(const char *expr, int parent_px, int font_px, int root_px,
                       int *px, int *pct);
int wc_browser_calc_units(const char *expr, int parent_px, int font_px, int root_px,
                          int vw, int vh, int ch_px, int ex_px,
                          int *px, int *pct);
int wc_browser_grid_place(const struct wc_browser_grid_item *items, int n, int ncol,
                          int max_rows, struct wc_browser_grid_pos *out);
int wc_browser_grid_place_ex(const struct wc_browser_grid_item *items, int n, int ncol,
                             int max_rows, int dense, struct wc_browser_grid_pos *out);
int wc_browser_grid_place_col(const struct wc_browser_grid_item *items, int n, int nrow,
                              int max_cols, int dense, struct wc_browser_grid_pos *out);
int wc_browser_grid_shorthand(const char *v, int is_grid, struct wc_browser_grid_short *out);

#ifdef __cplusplus
#endif

int wc_browser_flex_lines(const int *main_sz, int n, int avail_main, int gap, int wrap,
                          int *line_start, int *line_cnt, int cap);
int wc_browser_align_content(int mode, int nlines, int free_cross,
                             int *off, int *extra, int *gap_add);
int wc_browser_media_eval(const char *cond, int vw, int vh, int root_px);
int wc_browser_cascade_cmp(int spec_a, int order_a, int spec_b, int order_b);
int wc_browser_stacking_cmp(int z_a, int order_a, int z_b, int order_b);
int wc_browser_srcset_pick(const char *srcset, const char *sizes, int vw, int vh,
                           int root_px, int *out_start, int *out_len);
void wc_browser_fit_rect(int fit, int bw, int bh, int nw, int nh,
                         int *dx, int *dy, int *dw, int *dh);
int wc_browser_table_cols(int ncol, int table_w, int fixed, const int *px,
                          const int *pct, const int *weight, int *out_w);

#ifdef __cplusplus
}
#endif

#endif
