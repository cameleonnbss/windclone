/* WindClone browser layout engine (C++17, freestanding). */
#include "browser_layout.hpp"

namespace {

struct CalcTerm {
    int kind;   /* 0 plain number, 1 length (px and/or %) */
    int px100;
    int pct100;
};

/* Resolution context for em (font_px), rem (root_px) and min()/max()/clamp()
 * (parent_px). Single-threaded engine: one context per evaluation. */
struct CalcEnv {
    int parent_px;
    int font_px;
    int root_px;
};

CalcEnv g_cenv;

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
    } else if ((p[0] == 'r' || p[0] == 'R') && (p[1] == 'e' || p[1] == 'E') &&
               (p[2] == 'm' || p[2] == 'M')) {
        if (g_cenv.root_px <= 0) return 0;   /* rem needs the root font */
        t->kind = 1; t->px100 = sign * n * g_cenv.root_px; p += 3;
    } else if ((*p == 'e' || *p == 'E') && (p[1] == 'm' || p[1] == 'M') &&
               !((p[2] >= 'a' && p[2] <= 'z') || (p[2] >= 'A' && p[2] <= 'Z'))) {
        if (g_cenv.font_px <= 0) return 0;   /* em needs the node font */
        t->kind = 1; t->px100 = sign * n * g_cenv.font_px; p += 2;
    } else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) {
        return 0;   /* vw, vh, ... unsupported */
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

/* Match a function name (ci) followed by '('; returns the position after '('. */
const char *cl_fn_open(const char *p, const char *lit, int n)
{
    for (int i = 0; i < n; i++) {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != lit[i]) return 0;
    }
    return p + n;
}

/* Numeric value of a term in hundredths of px against parent_px. Returns 0
 * when the term carries a percentage and parent_px is unknown. */
int cl_term_value(const CalcTerm *t, int parent_px, int *out100)
{
    if (t->kind != 1) return 0;
    if (t->pct100 != 0 && parent_px <= 0) return 0;
    *out100 = t->px100 + parent_px * t->pct100 / 100;
    return 1;
}

/* min(a, b, ...), max(a, b, ...) and clamp(lo, val, hi): every argument is a
 * length expression compared against parent_px. The winner is returned as an
 * absolute length (pct100 = 0) so the caller can use it directly. */
const char *cl_fn_value(const char *p, int fn, CalcTerm *t)
{
    int nargs = 0, have = 0, v100 = 0, lo100 = 0, hi100 = 0;
    for (;;) {
        CalcTerm a;
        a.kind = 0; a.px100 = 0; a.pct100 = 0;
        p = cl_expr(p, &a);
        if (!p) return 0;
        int val = 0;
        if (!cl_term_value(&a, g_cenv.parent_px, &val)) return 0;
        if (nargs == 0) { v100 = val; lo100 = val; hi100 = val; }
        else if (fn == 0) { if (val < v100) v100 = val; }       /* min */
        else if (fn == 1) { if (val > v100) v100 = val; }       /* max */
        else if (nargs == 1) { v100 = val; }                    /* clamp value */
        else {
            /* clamp: lo100 kept from arg 0, hi100 from arg 2 */
            hi100 = val;
        }
        nargs++;
        (void)have;
        p = cl_skip(p);
        if (*p == ',') { p++; continue; }
        if (*p == ')') { p++; break; }
        return 0;
    }
    if (nargs < 1) return 0;
    if (fn == 2) {
        if (nargs != 3) return 0;
        if (v100 < lo100) v100 = lo100;
        if (v100 > hi100) v100 = hi100;
    }
    t->kind = 1; t->px100 = v100; t->pct100 = 0;
    return p;
}

/* Parse one value: calc(...), min(...), max(...), clamp(...) or a single
 * plain length factor. */
const char *cl_value(const char *p, CalcTerm *t)
{
    const char *in = cl_calc_open(p);
    if (in) {
        p = cl_expr(in, t);
        if (!p) return 0;
        p = cl_skip(p);
        if (*p != ')') return 0;
        return p + 1;
    }
    int fn = -1, n = 0;
    if ((in = cl_fn_open(p, "min(", 4))) { fn = 0; n = 4; }
    else if ((in = cl_fn_open(p, "max(", 4))) { fn = 1; n = 4; }
    else if ((in = cl_fn_open(p, "clamp(", 6))) { fn = 2; n = 6; }
    if (fn >= 0) { (void)n; return cl_fn_value(in, fn, t); }
    return cl_factor(p, t);
}

int cl_round100(int v)
{
    return v >= 0 ? (v + 50) / 100 : -((-v + 50) / 100);
}

int sh_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

int sh_tok_eq(const char *s, int len, const char *lit)
{
    int i = 0;
    while (lit[i]) {
        if (i >= len) return 0;
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != lit[i]) return 0;
        i++;
    }
    return i == len;
}

/* --- grid tracks: minmax(), fit-content(), repeat(auto-fill|auto-fit) --- */

const char *tr_digits(const char *p, int *out100)
{
    int ip = 0, fp = 0, fs = 1, any = 0;
    while (*p >= '0' && *p <= '9') { ip = ip * 10 + (*p - '0'); p++; any = 1; }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (fs < 1000) { fp = fp * 10 + (*p - '0'); fs *= 10; }
            p++; any = 1;
        }
    }
    if (!any) return 0;
    *out100 = ip * 100 + (fp * 100) / fs;
    return p;
}

/* Length inside a track token: kind 0 px, 1 %, 3 unsupported. */
void tr_parse_len(const char *s, int len, int *kind, int *val)
{
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    int n = 0;
    const char *p = tr_digits(s + i, &n);
    *kind = 3; *val = 0;
    if (!p) return;
    int j = (int)(p - s);
    while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
    if (j < len && s[j] == '%') { *kind = 1; *val = (n + 50) / 100; return; }
    if (j + 1 < len && (s[j] == 'p' || s[j] == 'P') && (s[j + 1] == 'x' || s[j + 1] == 'X')) {
        *kind = 0; *val = (n + 50) / 100; return;
    }
    if (j >= len) { *kind = 0; *val = (n + 50) / 100; return; }
}

void tr_parse_track(const char *s, int len, struct wc_browser_track *t)
{
    for (unsigned i = 0; i < sizeof(*t); i++) ((unsigned char *)t)[i] = 0;
    t->mink = t->maxk = 3; t->minv = t->maxv = 0; t->fit = 0;
    int a = 0, b = len;
    while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) b--;
    if (b <= a) return;
    if (sh_tok_eq(s + a, b - a, "auto")) return;
    if (b - a > 7 && sh_tok_eq(s + a, 7, "minmax(") && s[b - 1] == ')') {
        int ia = a + 7, ib = b - 1, comma = -1, pd = 0;
        for (int i = ia; i < ib; i++) {
            if (s[i] == '(') pd++;
            else if (s[i] == ')') pd--;
            else if (s[i] == ',' && pd == 0) { comma = i; break; }
        }
        if (comma < 0) return;
        struct wc_browser_track mn, mx;
        tr_parse_track(s + ia, comma - ia, &mn);
        tr_parse_track(s + comma + 1, ib - comma - 1, &mx);
        if (mn.maxk == 2) { t->mink = 3; t->minv = 0; }   /* fr minimum -> auto */
        else { t->mink = mn.maxk; t->minv = mn.maxv; }
        t->maxk = mx.maxk; t->maxv = mx.maxv; t->fit = mx.fit; t->mm = 1;
        if (t->minv < 0) t->minv = 0;
        if (t->maxv < 0) t->maxv = 0;
        return;
    }
    if (b - a > 12 && sh_tok_eq(s + a, 12, "fit-content(") && s[b - 1] == ')') {
        int k = 0, v = 0;
        tr_parse_len(s + a + 12, b - a - 13, &k, &v);
        if (k != 0 && k != 1) return;
        t->mink = 3; t->minv = 0;
        t->maxk = (signed char)k; t->maxv = (short)v; t->fit = 1; t->mm = 1;
        return;
    }
    {
        int n = 0;
        const char *p = tr_digits(s + a, &n);
        if (p) {
            int j = (int)(p - s);
            while (j < b && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j + 2 <= b && (s[j] == 'f' || s[j] == 'F') && (s[j + 1] == 'r' || s[j + 1] == 'R')) {
                int fr = (n + 99) / 100;
                if (fr < 1) fr = 1;
                t->mink = 3; t->minv = 0; t->maxk = 2; t->maxv = (short)fr;
                return;
            }
        }
    }
    int k = 0, v = 0;
    tr_parse_len(s + a, b - a, &k, &v);
    if (k == 3) return;   /* unknown unit -> auto */
    t->mink = t->maxk = (signed char)k;
    t->minv = t->maxv = (short)v;
}

int tr_top_comma(const char *s, int a, int b)
{
    int pd = 0;
    for (int i = a; i < b; i++) {
        if (s[i] == '(') pd++;
        else if (s[i] == ')') pd--;
        else if (s[i] == ',' && pd == 0) return i;
    }
    return -1;
}

int tr_repeat_count(const struct wc_browser_tracks *tr, int cw, int gap)
{
    const struct wc_browser_track *r = &tr->rep;
    int mn = 0;
    if (r->mink == 0) mn = r->minv;
    else if (r->mink == 1) mn = cw * r->minv / 100;
    if (mn <= 0) return 1;
    int count = (cw + gap) / (mn + gap);
    return count < 1 ? 1 : count;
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
    return calc_length_ex(expr, parent_px, 0, 0);
}

CalcLen BrowserLayout::calc_length_ex(const char *expr, int parent_px,
                                      int font_px, int root_px) const
{
    CalcLen r = {0, 0, 0};
    if (!expr) return r;
    g_cenv.parent_px = parent_px;
    g_cenv.font_px = font_px;
    g_cenv.root_px = root_px;
    const char *p = cl_skip(expr);
    CalcTerm t;
    t.kind = 0; t.px100 = 0; t.pct100 = 0;
    p = cl_value(p, &t);
    if (!p) return r;
    p = cl_skip(p);
    if (*p) return r;
    if (t.kind != 1) return r;   /* a bare number is not a length */
    r.ok = 1;
    r.px = cl_round100(t.px100);
    r.pct = cl_round100(t.pct100);
    return r;
}

int BrowserLayout::grid_place(const GridItemSpec *items, int n, int ncol,
                              int max_rows, GridPos *out, int dense) const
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
        } else if (dense) {
            /* dense: fill the first free cell from the top-left, so an auto
             * item takes a hole left by an explicit item. */
            for (int r = 0; r + rs <= max_rows && pr < 0; r++)
                for (int c = 0; c + cs <= ncol; c++)
                    if (grid_fits(ncol, r, rs, c, cs, max_rows)) { pr = r; pc = c; break; }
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

int BrowserLayout::grid_shorthand(const char *v, int is_grid,
                                  struct wc_browser_grid_short *out) const
{
    if (!out) return 0;
    for (unsigned i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    if (!v) return 0;
    const char *p = cl_skip(v);
    if (sh_tok_eq(p, 4, "none") && (p[4] == 0 || p[4] == ' ' || p[4] == '\t')) {
        out->ok = 2;
        return 2;
    }
    /* Top-level '/' outside quotes and parentheses. */
    const char *slash = 0;
    int pd = 0, q = 0;
    for (const char *s = p; *s; s++) {
        if (q) { if (*s == q) q = 0; continue; }
        if (*s == '"' || *s == '\'') { q = *s; continue; }
        if (*s == '(') pd++;
        else if (*s == ')') { if (pd > 0) pd--; }
        else if (*s == '/' && pd == 0) { slash = s; break; }
    }
    char left[120], right[64];
    int ll = slash ? (int)(slash - p) : sh_len(p);
    if (ll > 119) ll = 119;
    for (int i = 0; i < ll; i++) left[i] = p[i];
    left[ll] = 0;
    int rl = 0;
    if (slash) {
        const char *r = cl_skip(slash + 1);
        while (r[rl] && rl < 63) { right[rl] = r[rl]; rl++; }
    }
    while (rl > 0 && (right[rl - 1] == ' ' || right[rl - 1] == '\t')) rl--;
    right[rl] = 0;
    int has_quote = 0;
    for (int i = 0; i < ll; i++) if (left[i] == '"' || left[i] == '\'') has_quote = 1;
    /* Tokens of the rows side: quoted area strings are kept in areas only;
     * auto-flow/dense/row/column are flags, the rest builds the rows list. */
    int rn = 0, auto_flow = 0, dense = 0;
    const char *s = left;
    int qq = 0;
    while (*s) {
        if (qq) { if (*s == qq) qq = 0; s++; continue; }
        if (*s == '"' || *s == '\'') { qq = *s; s++; continue; }
        if (*s == ' ' || *s == '\t') { s++; continue; }
        const char *ts = s;
        int dp = 0;
        while (*s) {
            if (*s == '"' || *s == '\'') break;
            if (*s == '(') dp++;
            else if (*s == ')') { if (dp > 0) dp--; }
            else if ((*s == ' ' || *s == '\t') && dp == 0) break;
            s++;
        }
        int tl = (int)(s - ts);
        if (tl <= 0) continue;
        if (sh_tok_eq(ts, tl, "auto-flow")) { auto_flow = 1; continue; }
        if (sh_tok_eq(ts, tl, "dense")) { if (is_grid) dense = 1; continue; }
        if (is_grid && (sh_tok_eq(ts, tl, "row") || sh_tok_eq(ts, tl, "column"))) {
            auto_flow = 1;   /* column flow is treated as row flow */
            continue;
        }
        if (rn + tl + 2 < 64) {
            if (rn) out->rows[rn++] = ' ';
            for (int i = 0; i < tl; i++) out->rows[rn++] = ts[i];
            out->rows[rn] = 0;
        }
    }
    if (has_quote) {
        int al = ll < 119 ? ll : 119;
        for (int i = 0; i < al; i++) out->areas[i] = left[i];
        out->areas[al] = 0;
        out->has_areas = 1;
    }
    for (int i = 0; i < rl; i++) out->cols[i] = right[i];
    out->cols[rl] = 0;
    if (is_grid && auto_flow) out->rows[0] = 0;
    out->auto_flow = auto_flow;
    out->dense = dense;
    out->ok = 1;
    return 1;
}

int BrowserLayout::tracks_parse(const char *v, struct wc_browser_tracks *out) const
{
    if (!out) return 0;
    for (unsigned i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    if (!v) return 0;
    int n = 0;
    const char *p = v;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        const char *s = p;
        int pd = 0;
        while (*p) {
            if (*p == '(') pd++;
            else if (*p == ')') { if (pd > 0) pd--; }
            else if ((*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') && pd == 0) break;
            p++;
        }
        int len = (int)(p - s);
        if (len <= 0) break;
        if (len > 7 && sh_tok_eq(s, 7, "repeat(") && s[len - 1] == ')') {
            int comma = tr_top_comma(s, 7, len - 1);
            if (comma < 0) continue;
            const char *fp = s + 7;
            int fl = comma - 7;
            while (fl > 0 && (*fp == ' ' || *fp == '\t')) { fp++; fl--; }
            while (fl > 0 && (fp[fl - 1] == ' ' || fp[fl - 1] == '\t')) fl--;
            if (sh_tok_eq(fp, fl, "auto-fill") || sh_tok_eq(fp, fl, "auto-fit")) {
                out->auto_mode = (signed char)(sh_tok_eq(fp, fl, "auto-fit") ? 2 : 1);
                tr_parse_track(s + comma + 1, len - 1 - comma - 1, &out->rep);
                continue;
            }
            int rep = 0, any = 0;
            for (int i = 0; i < fl; i++) {
                if (fp[i] >= '0' && fp[i] <= '9') { rep = rep * 10 + (fp[i] - '0'); any = 1; }
                else if (any) break;
            }
            if (!any || rep < 1) rep = 1;
            struct wc_browser_track t;
            tr_parse_track(s + comma + 1, len - 1 - comma - 1, &t);
            for (int r = 0; r < rep && n < 8; r++) out->t[n++] = t;
        } else if (n < 8) {
            tr_parse_track(s, len, &out->t[n]);
            n++;
        }
    }
    out->n = (signed char)n;
    out->ok = 1;
    return 1;
}

int BrowserLayout::tracks_ncol(const struct wc_browser_tracks *tr, int cw, int gap) const
{
    if (!tr) return 1;
    int n = tr->n;
    if (n < 0) n = 0;
    if (n > 8) n = 8;
    if (tr->auto_mode && n < 8) {
        int count = tr_repeat_count(tr, cw, gap);
        if (n + count > 8) count = 8 - n;
        n += count;
    }
    if (n < 1) n = 1;
    return n;
}

int BrowserLayout::tracks_size(const struct wc_browser_tracks *tr, int cw, int gap,
                               int force_ncol, const unsigned char *used,
                               int *colw, unsigned char *live) const
{
    struct wc_browser_track ts[8];
    int n = 0, auto_end = 0;
    if (cw < 1) cw = 1;
    if (gap < 0) gap = 0;
    if (tr) {
        for (int k = 0; k < tr->n && n < 8; k++) ts[n++] = tr->t[k];
        if (tr->auto_mode && n < 8) {
            int count = tr_repeat_count(tr, cw, gap);
            if (n + count > 8) count = 8 - n;
            for (int k = 0; k < count; k++) ts[n++] = tr->rep;
        }
    }
    auto_end = n;
    if (n < 1) {
        for (unsigned i = 0; i < sizeof(ts[0]); i++) ((unsigned char *)&ts[0])[i] = 0;
        ts[0].mink = 3; ts[0].maxk = 2; ts[0].maxv = 1;
        n = 1; auto_end = 1;
    }
    if (force_ncol > n) {
        while (n < force_ncol && n < 8) {
            for (unsigned i = 0; i < sizeof(ts[0]); i++) ((unsigned char *)&ts[n])[i] = 0;
            ts[n].mink = 3; ts[n].maxk = 2; ts[n].maxv = 1;
            n++;
        }
    }
    int base_n = tr ? tr->n : 1;
    int minpx[8], maxpx[8], fr[8], isauto[8], coll[8];
    int live_n = 0, fixed_sum = 0, frsum = 0, nauto = 0;
    for (int k = 0; k < n; k++) {
        coll[k] = (tr && tr->auto_mode == 2 && k >= base_n && k < auto_end &&
                   used && !used[k]) ? 1 : 0;
        if (coll[k]) {
            minpx[k] = 0; maxpx[k] = -1; fr[k] = 0; isauto[k] = 0;
            continue;
        }
        live_n++;
        const struct wc_browser_track *t = &ts[k];
        int mn = 0;
        if (t->mink == 0) mn = t->minv;
        else if (t->mink == 1) mn = cw * t->minv / 100;
        if (mn < 0) mn = 0;
        minpx[k] = mn;
        isauto[k] = 0; fr[k] = 0; maxpx[k] = -1;
        if (t->maxk == 0) maxpx[k] = t->maxv;
        else if (t->maxk == 1) maxpx[k] = cw * t->maxv / 100;
        else if (t->maxk == 2) fr[k] = t->maxv > 0 ? t->maxv : 1;
        else isauto[k] = 1;
        if (maxpx[k] >= 0 && maxpx[k] < minpx[k]) maxpx[k] = minpx[k];
        if (maxpx[k] >= 0) fixed_sum += maxpx[k];
        else if (fr[k]) { fixed_sum += minpx[k]; frsum += fr[k]; }
        else { fixed_sum += minpx[k]; nauto++; }
    }
    int avail = cw - gap * (live_n > 1 ? live_n - 1 : 0);
    int rem = avail - fixed_sum;
    if (rem < 0) {
        /* Shrink fixed/fit-content tracks toward their minimum first. */
        int excess = -rem;
        long slack = 0;
        for (int k = 0; k < n; k++)
            if (!coll[k] && maxpx[k] >= 0) slack += maxpx[k] - minpx[k];
        for (int k = 0; k < n; k++) {
            if (coll[k]) { colw[k] = 0; live[k] = 0; continue; }
            live[k] = 1;
            if (maxpx[k] >= 0) {
                int w = maxpx[k];
                if (slack > 0) w -= (int)((long)excess * (maxpx[k] - minpx[k]) / slack);
                if (w < minpx[k]) w = minpx[k];
                colw[k] = w;
            } else {
                colw[k] = minpx[k];
            }
        }
        return n;
    }
    int each = nauto > 0 ? rem / nauto : 0;
    for (int k = 0; k < n; k++) {
        if (coll[k]) { colw[k] = 0; live[k] = 0; continue; }
        live[k] = 1;
        if (frsum > 0) {
            if (fr[k]) {
                /* free space is added on top of the track minimum, so
                 * minmax(240px, 1fr) starts at 240 px and grows. */
                int share = minpx[k] + rem * fr[k] / frsum;
                colw[k] = share > minpx[k] ? share : minpx[k];
            } else if (isauto[k]) {
                colw[k] = minpx[k];
            } else {
                colw[k] = maxpx[k] >= 0 ? maxpx[k] : minpx[k];
            }
        } else if (nauto > 0 && isauto[k]) {
            colw[k] = each > minpx[k] ? each : minpx[k];
        } else {
            colw[k] = maxpx[k] >= 0 ? maxpx[k] : minpx[k];
        }
    }
    return n;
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
