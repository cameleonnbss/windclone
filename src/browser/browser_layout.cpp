/* WindClone browser layout engine (C++17, freestanding). */
#include "browser_layout.hpp"

namespace {

struct CalcTerm {
    int kind;   /* 0 plain number, 1 length (px and/or %) */
    int px100;
    int pct100;
};

const char *cl_skip(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f') p++;
    return p;
}

const char *cl_number(const char *p, int *out100)
{
    int ip = 0, fp = 0, fs = 1, digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (ip < 100000) ip = ip * 10 + (*p - '0');
        digits++; p++;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (fs < 1000) { fp = fp * 10 + (*p - '0'); fs *= 10; }
            digits++; p++;
        }
    }
    if (!digits) return 0;
    *out100 = ip * 100 + (fp * 100) / fs;
    return p;
}

const char *cl_factor(const char *p, CalcTerm *t)
{
    p = cl_skip(p);
    int sign = 1;
    if (*p == '+') p++;
    else if (*p == '-') { sign = -1; p++; }
    p = cl_skip(p);
    if (*p == '(') return 0;
    int n = 0;
    p = cl_number(p, &n);
    if (!p) return 0;
    p = cl_skip(p);
    t->kind = 0; t->px100 = 0; t->pct100 = 0;
    if (*p == '%') { t->kind = 1; t->pct100 = sign * n; p++; }
    else if ((p[0] == 'p' || p[0] == 'P') && (p[1] == 'x' || p[1] == 'X')) {
        t->kind = 1; t->px100 = sign * n; p += 2;
    } else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) {
        return 0;   /* em, rem, vw, ... unsupported */
    } else {
        t->px100 = sign * n;
    }
    return p;
}

const char *cl_term(const char *p, CalcTerm *t)
{
    p = cl_factor(p, t);
    if (!p) return 0;
    for (;;) {
        p = cl_skip(p);
        if (*p != '*' && *p != '/') break;
        char op = *p++;
        CalcTerm f;
        p = cl_factor(p, &f);
        if (!p) return 0;
        if (op == '*') {
            if (t->kind == 0 && f.kind == 0) {
                t->px100 = t->px100 * f.px100 / 100;
            } else if (t->kind == 1 && f.kind == 0) {
                t->px100 = t->px100 * f.px100 / 100;
                t->pct100 = t->pct100 * f.px100 / 100;
            } else if (t->kind == 0 && f.kind == 1) {
                int num = t->px100;
                t->kind = 1;
                t->px100 = f.px100 * num / 100;
                t->pct100 = f.pct100 * num / 100;
            } else {
                return 0;   /* length * length */
            }
        } else {
            if (f.kind != 0 || f.px100 == 0) return 0;
            if (t->kind == 0) {
                t->px100 = t->px100 * 100 / f.px100;
            } else {
                t->px100 = t->px100 * 100 / f.px100;
                t->pct100 = t->pct100 * 100 / f.px100;
            }
        }
    }
    return p;
}

const char *cl_expr(const char *p, CalcTerm *t)
{
    p = cl_term(p, t);
    if (!p) return 0;
    for (;;) {
        p = cl_skip(p);
        if (*p != '+' && *p != '-') break;
        char op = *p++;
        CalcTerm f;
        p = cl_term(p, &f);
        if (!p) return 0;
        if (t->kind != f.kind) return 0;   /* number + length */
        if (op == '+') { t->px100 += f.px100; t->pct100 += f.pct100; }
        else { t->px100 -= f.px100; t->pct100 -= f.pct100; }
    }
    return p;
}

const char *cl_calc_open(const char *p)
{
    static const char lit[] = "calc(";
    for (int i = 0; lit[i]; i++) {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != lit[i]) return 0;
    }
    return p + 5;
}

int cl_round100(int v)
{
    return v >= 0 ? (v + 50) / 100 : -((-v + 50) / 100);
}

unsigned char g_grid_occ[64 * 8];

int grid_fits(int ncol, int r, int rr, int c, int cc, int max_rows)
{
    if (r < 0 || c < 0 || r + rr > max_rows || c + cc > ncol) return 0;
    for (int y = r; y < r + rr; y++)
        for (int x = c; x < c + cc; x++)
            if (g_grid_occ[y * 8 + x]) return 0;
    return 1;
}

} // namespace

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
                                  const BoxModel &m, int width_cpx) const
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
    if (bw > avail_w) bw = avail_w;
    if (bw < 12) bw = 12;
    int x0 = x + ml;
    if (width_px > 0 || width_pct > 0) {
        if (ml_auto && mr_auto) x0 = x + (avail_w - bw) / 2;
        else if (align == 1) x0 = x + (avail_w - bw) / 2;
        else if (align == 2) x0 = x + avail_w - bw - mr;
    }
    if (x0 < 0) x0 = 0;
    if (x0 + bw > page_w - 2) bw = page_w - 2 - x0;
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

CalcLen BrowserLayout::calc_length(const char *expr, int parent_px) const
{
    CalcLen r = {0, 0, 0};
    (void)parent_px;
    if (!expr) return r;
    const char *p = cl_skip(expr);
    const char *inside = cl_calc_open(p);
    CalcTerm t;
    t.kind = 0; t.px100 = 0; t.pct100 = 0;
    if (inside) {
        p = cl_expr(inside, &t);
        if (!p) return r;
        p = cl_skip(p);
        if (*p != ')') return r;
        p = cl_skip(p + 1);
        if (*p) return r;
    } else {
        p = cl_factor(p, &t);
        if (!p) return r;
        p = cl_skip(p);
        if (*p) return r;
    }
    if (t.kind != 1) return r;   /* a bare number is not a length */
    r.ok = 1;
    r.px = cl_round100(t.px100);
    r.pct = cl_round100(t.pct100);
    return r;
}

int BrowserLayout::grid_place(const GridItemSpec *items, int n, int ncol,
                              int max_rows, GridPos *out) const
{
    if (!items || !out || n <= 0) return 0;
    if (ncol < 1) ncol = 1;
    if (ncol > 8) ncol = 8;
    if (max_rows < 1) max_rows = 1;
    if (max_rows > 64) max_rows = 64;
    for (int i = 0; i < 64 * 8; i++) g_grid_occ[i] = 0;
    int cur_r = 0, cur_c = 0;
    int rows_used = 0;
    for (int k = 0; k < n; k++) {
        int cs = items[k].col_span > 0 ? items[k].col_span : 1;
        int rs = items[k].row_span > 0 ? items[k].row_span : 1;
        if (cs > ncol) cs = ncol;
        if (rs > max_rows) rs = max_rows;
        int cdef = items[k].col_start > 0;
        int rdef = items[k].row_start > 0;
        int c0 = cdef ? items[k].col_start - 1 : -1;
        if (c0 >= 0 && c0 + cs > ncol) c0 = ncol - cs;
        if (c0 < 0) c0 = cdef ? 0 : -1;
        int r0 = rdef ? items[k].row_start - 1 : -1;
        if (r0 >= 0 && r0 + rs > max_rows) r0 = max_rows - rs;
        if (r0 < 0) r0 = rdef ? 0 : -1;
        int pr = -1, pc = -1;
        if (rdef && cdef) {
            /* Manual cell: keep it unless a neighbour already sits there,
             * then move to the next free slot so nothing is overwritten. */
            if (grid_fits(ncol, r0, rs, c0, cs, max_rows)) { pr = r0; pc = c0; }
            else {
                for (int r = r0; r + rs <= max_rows && pr < 0; r++)
                    for (int c = (r == r0 ? c0 + 1 : 0); c + cs <= ncol; c++)
                        if (grid_fits(ncol, r, rs, c, cs, max_rows)) { pr = r; pc = c; break; }
            }
        } else if (rdef) {
            for (int r = r0; r + rs <= max_rows && pr < 0; r++)
                for (int c = 0; c + cs <= ncol; c++)
                    if (grid_fits(ncol, r, rs, c, cs, max_rows)) { pr = r; pc = c; break; }
        } else if (cdef) {
            for (int r = 0; r + rs <= max_rows && pr < 0; r++)
                if (grid_fits(ncol, r, rs, c0, cs, max_rows)) { pr = r; pc = c0; }
        } else {
            for (int r = cur_r; r + rs <= max_rows && pr < 0; r++) {
                int cstart = (r == cur_r) ? cur_c : 0;
                for (int c = cstart; c + cs <= ncol; c++)
                    if (grid_fits(ncol, r, rs, c, cs, max_rows)) { pr = r; pc = c; break; }
            }
            if (pr >= 0) {
                cur_c = pc + cs;
                if (cur_c >= ncol) { cur_c = 0; cur_r = pr + 1; }
                else cur_r = pr;
            }
        }
        if (pr < 0) {
            pr = rdef ? r0 : max_rows - rs;
            pc = cdef ? c0 : 0;
            if (pr < 0) pr = 0;
            if (pr + rs > max_rows) pr = max_rows - rs;
            if (pc + cs > ncol) pc = ncol - cs;
        }
        for (int y = pr; y < pr + rs; y++)
            for (int x = pc; x < pc + cs; x++)
                g_grid_occ[y * 8 + x] = 1;
        out[k].col = pc; out[k].row = pr;
        out[k].col_span = cs; out[k].row_span = rs;
        if (pr + rs > rows_used) rows_used = pr + rs;
    }
    return rows_used;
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
