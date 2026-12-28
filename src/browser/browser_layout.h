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
};

struct wc_browser_box_out {
    int x0, y0, bw, cx, cy, cw;
};

void wc_browser_layout_set_measure(int (*fn)(const char *, int, int, int));
int wc_browser_text_w(const char *s, int len, int font, int bold);
void wc_browser_box(const struct wc_browser_box_in *in, struct wc_browser_box_out *out);
int wc_browser_border_bottom(int y0, int bottom, int pb, int bdr);
int wc_browser_next_y(int end_y, int mb);
int wc_browser_inline_wrap(int x, int left, int right, int started, int ww);

#ifdef __cplusplus
}
#endif

#endif
