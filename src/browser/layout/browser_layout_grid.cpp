/* WindClone browser layout engine: grid placement and track sizing. */
#include "browser_layout.hpp"


namespace {

const char *cl_skip(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f') p++;
    return p;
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

/* Minimum size a track contributes before free space is shared. minmax(auto, Npx)
 * keeps the fixed Npx maximum as its floor; auto/fr start at zero. */
int tr_track_min(const struct wc_browser_track *t, int cw)
{
    if (t->mink == 0) return t->minv;
    if (t->mink == 1) return cw * t->minv / 100;
    if (t->mink == 3 && t->maxk == 0) return t->maxv;
    return 0;
}

/* Number of auto-fill / auto-fit repetitions that fit next to the explicit
 * tracks: the explicit tracks and their gaps are removed first, then each
 * new track costs its minimum plus one gap. */
int tr_repeat_count(const struct wc_browser_tracks *tr, int cw, int gap)
{
    const struct wc_browser_track *r = &tr->rep;
    int mn = tr_track_min(r, cw);
    if (mn <= 0) return 1;
    int nfix = tr->n;
    if (nfix < 0) nfix = 0;
    if (nfix > 8) nfix = 8;
    int fixed = 0;
    for (int k = 0; k < nfix; k++) fixed += tr_track_min(&tr->t[k], cw);
    if (nfix) fixed += gap * nfix;
    int avail = cw - fixed;
    if (avail < mn) return 1;
    int count = (avail + gap) / (mn + gap);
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

int BrowserLayout::grid_place_col(const GridItemSpec *items, int n, int nrow,
                                  int max_cols, GridPos *out, int dense) const
{
    if (!items || !out || n <= 0) return 0;
    if (nrow < 1) nrow = 1;
    if (nrow > 64) nrow = 64;
    if (max_cols < 1) max_cols = 1;
    if (max_cols > 8) max_cols = 8;
    for (int i = 0; i < 64 * 8; i++) g_grid_occ[i] = 0;
    int cur_r = 0, cur_c = 0;
    int cols_used = 0;
    for (int k = 0; k < n; k++) {
        int cs = items[k].col_span > 0 ? items[k].col_span : 1;
        int rs = items[k].row_span > 0 ? items[k].row_span : 1;
        if (cs > max_cols) cs = max_cols;
        if (rs > nrow) rs = nrow;
        int cdef = items[k].col_start > 0;
        int rdef = items[k].row_start > 0;
        int c0 = cdef ? items[k].col_start - 1 : -1;
        if (c0 >= 0 && c0 + cs > max_cols) c0 = max_cols - cs;
        if (c0 < 0) c0 = cdef ? 0 : -1;
        int r0 = rdef ? items[k].row_start - 1 : -1;
        if (r0 >= 0 && r0 + rs > nrow) r0 = nrow - rs;
        if (r0 < 0) r0 = rdef ? 0 : -1;
        int pr = -1, pc = -1;
        if (rdef && cdef) {
            if (grid_fits(max_cols, r0, rs, c0, cs, nrow)) { pr = r0; pc = c0; }
            else {
                for (int c = 0; c + cs <= max_cols && pr < 0; c++)
                    for (int r = 0; r + rs <= nrow; r++)
                        if (grid_fits(max_cols, r, rs, c, cs, nrow)) { pr = r; pc = c; break; }
            }
        } else if (rdef) {
            /* fixed row, auto column: first free column at that row */
            for (int c = 0; c + cs <= max_cols && pr < 0; c++)
                if (grid_fits(max_cols, r0, rs, c, cs, nrow)) { pr = r0; pc = c; }
            if (pr < 0) {
                for (int r = r0; r + rs <= nrow && pr < 0; r++)
                    for (int c = 0; c + cs <= max_cols; c++)
                        if (grid_fits(max_cols, r, rs, c, cs, nrow)) { pr = r; pc = c; break; }
            }
        } else if (cdef) {
            for (int r = 0; r + rs <= nrow && pr < 0; r++)
                if (grid_fits(max_cols, r, rs, c0, cs, nrow)) { pr = r; pc = c0; }
        } else if (dense) {
            /* column dense: first free slot scanning columns top to bottom */
            for (int c = 0; c + cs <= max_cols && pr < 0; c++)
                for (int r = 0; r + rs <= nrow; r++)
                    if (grid_fits(max_cols, r, rs, c, cs, nrow)) { pr = r; pc = c; break; }
        } else {
            /* sparse column flow: fill down a column, then move right */
            for (int c = cur_c; c + cs <= max_cols && pr < 0; c++) {
                int rstart = (c == cur_c) ? cur_r : 0;
                for (int r = rstart; r + rs <= nrow; r++)
                    if (grid_fits(max_cols, r, rs, c, cs, nrow)) { pr = r; pc = c; break; }
            }
            if (pr >= 0) {
                cur_r = pr + rs;
                if (cur_r >= nrow) { cur_r = 0; cur_c = pc + 1; }
                else cur_c = pc;
            }
        }
        if (pr < 0) {
            pr = rdef ? r0 : 0;
            pc = cdef ? c0 : max_cols - cs;
            if (pc < 0) pc = 0;
            if (pr < 0) pr = 0;
            if (pr + rs > nrow) pr = nrow - rs;
            if (pc + cs > max_cols) pc = max_cols - cs;
        }
        for (int y = pr; y < pr + rs; y++)
            for (int x = pc; x < pc + cs; x++)
                g_grid_occ[y * 8 + x] = 1;
        out[k].col = pc; out[k].row = pr;
        out[k].col_span = cs; out[k].row_span = rs;
        if (pc + cs > cols_used) cols_used = pc + cs;
    }
    return cols_used;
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
    int rn = 0, auto_flow = 0, dense = 0, col_flow = 0;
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
            auto_flow = 1;
            if (sh_tok_eq(ts, tl, "column")) col_flow = 1;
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
    out->col_flow = col_flow;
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
                               int *colw, unsigned char *live,
                               const int *maxcap) const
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
        /* fit-content(): the caller may cap it below maxv with the measured
         * content width, so the track hugs its content and never passes the
         * declared limit. */
        if (t->fit && maxcap && maxcap[k] >= 0 && maxpx[k] > maxcap[k])
            maxpx[k] = maxcap[k];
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

/* --- CSS layout helpers for real pages: flex lines, align-content, media
 * queries, cascade order, srcset selection, object-fit and table columns. --- */

static int cl_ci_eq(const char *p, int n, const char *lit)
{
    int k = 0;
    for (; lit[k]; k++) {
        if (k >= n) return 0;
        char a = p[k];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != lit[k]) return 0;
    }
    return k == n;
}

/* Parse "<number>[unit]" with units px, em, rem, vw, vh. Returns 0 on error. */
static int cl_css_len(const char *p, int len, int vw, int vh, int root_px, int *ok)
{
    *ok = 0;
    {
        const char *p0 = p;
        p = cl_skip(p);
        len -= (int)(p - p0);
    }
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
    int neg = 0, i = 0;
    if (i < len && (p[i] == '-' || p[i] == '+')) { neg = p[i] == '-'; i++; }
    int ip = 0, fp = 0, fs = 1, any = 0;
    while (i < len && p[i] >= '0' && p[i] <= '9') { ip = ip * 10 + (p[i++] - '0'); any = 1; }
    if (i < len && p[i] == '.') {
        i++;
        while (i < len && p[i] >= '0' && p[i] <= '9' && fs < 100000) {
            fp = fp * 10 + (p[i++] - '0'); fs *= 10; any = 1;
        }
    }
    if (!any) return 0;
    int hundred = ip * 100 + (fp * 100) / fs;
    const char *u = p + i;
    int ul = len - i;
    int val;
    if (ul == 2 && cl_ci_eq(u, 2, "px")) val = (hundred + 50) / 100;
    else if (ul == 2 && cl_ci_eq(u, 2, "em")) val = (hundred * root_px + 50) / 100;
    else if (ul == 3 && cl_ci_eq(u, 3, "rem")) val = (hundred * root_px + 50) / 100;
    else if (ul == 2 && cl_ci_eq(u, 2, "vw")) val = (hundred * vw + 5000) / 10000;
    else if (ul == 2 && cl_ci_eq(u, 2, "vh")) val = (hundred * vh + 5000) / 10000;
    else if (ul == 0) val = 0;
    else return 0;
    *ok = 1;
    return neg ? -val : val;
}

int BrowserLayout::flex_lines(const int *main_sz, int n, int avail_main, int gap,
                              int wrap, int *line_start, int *line_cnt,
                              int cap) const
{
    if (n <= 0) return 0;
    if (!wrap || !main_sz) {
        if (line_start && cap > 0) line_start[0] = 0;
        if (line_cnt && cap > 0) line_cnt[0] = n;
        return 1;
    }
    int lines = 0, i = 0;
    while (i < n) {
        int start = i, used = main_sz[i] > 0 ? main_sz[i] : 0;
        i++;
        while (i < n) {
            int w = main_sz[i] > 0 ? main_sz[i] : 0;
            if (used + gap + w > avail_main) break;
            used += gap + w;
            i++;
        }
        if (lines < cap) {
            if (line_start) line_start[lines] = start;
            if (line_cnt) line_cnt[lines] = i - start;
        }
        lines++;
    }
    return lines;
}

int BrowserLayout::align_content(int mode, int nlines, int free_cross,
                                 int *off, int *extra, int *gap_add) const
{
    if (gap_add) *gap_add = 0;
    if (nlines <= 0) return 0;
    for (int i = 0; i < nlines; i++) {
        if (off) off[i] = 0;
        if (extra) extra[i] = 0;
    }
    if (free_cross < 0) free_cross = 0;
    int base = 0, add = 0;
    switch (mode) {
    case 1: base = free_cross; break;                              /* flex-end */
    case 2: base = free_cross / 2; break;                          /* center */
    case 3: add = nlines > 1 ? free_cross / (nlines - 1) : 0; break; /* space-between */
    case 4: add = free_cross / nlines; base = add / 2; break;      /* space-around */
    case 5: {                                                      /* stretch */
        int each = free_cross / nlines, rem = free_cross % nlines;
        for (int i = 0; i < nlines; i++) {
            if (extra) extra[i] = each + (i < rem ? 1 : 0);
        }
        break;
    }
    case 6: add = free_cross / (nlines + 1); base = add; break;    /* space-evenly */
    default: break;                                                /* flex-start */
    }
    for (int i = 0; i < nlines; i++) if (off) off[i] = base;
    if (gap_add) *gap_add = add;
    return 1;
}

int BrowserLayout::media_feature(const char *s, int len, int vw, int vh, int root_px) const
{
    s = cl_skip(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) len--;
    int colon = -1;
    for (int k = 0; k < len; k++) if (s[k] == ':') { colon = k; break; }
    const char *name = s;
    int nl = colon >= 0 ? colon : len;
    while (nl > 0 && (name[nl - 1] == ' ' || name[nl - 1] == '\t')) nl--;
    const char *val = colon >= 0 ? s + colon + 1 : "";
    int vl = colon >= 0 ? len - colon - 1 : 0;
    {
        const char *v0 = val;
        val = cl_skip(val);
        vl -= (int)(val - v0);
        while (vl > 0 && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) vl--;
    }
    int neg = 0;
    if (nl > 4 && cl_ci_eq(name, 4, "not ")) { neg = 1; name += 4; nl -= 4; }
    int ok;
    if (colon < 0) {
        return neg ? 0 : 1;
    }
    int p_ok = 0;
    int px = cl_css_len(val, vl, vw, vh, root_px, &p_ok);
    if (nl == 9 && cl_ci_eq(name, 9, "min-width")) ok = p_ok ? vw >= px : 0;
    else if (nl == 9 && cl_ci_eq(name, 9, "max-width")) ok = p_ok ? vw <= px : 0;
    else if (nl == 5 && cl_ci_eq(name, 5, "width")) ok = p_ok ? vw == px : 0;
    else if (nl == 10 && cl_ci_eq(name, 10, "min-height")) ok = p_ok ? vh >= px : 0;
    else if (nl == 10 && cl_ci_eq(name, 10, "max-height")) ok = p_ok ? vh <= px : 0;
    else if (nl == 6 && cl_ci_eq(name, 6, "height")) ok = p_ok ? vh == px : 0;
    else if (nl == 11 && cl_ci_eq(name, 11, "orientation")) {
        if (vl == 9 && cl_ci_eq(val, 9, "landscape")) ok = vw >= vh;
        else if (vl == 8 && cl_ci_eq(val, 8, "portrait")) ok = vh > vw;
        else ok = 0;
    } else if (nl == 20 && cl_ci_eq(name, 20, "prefers-color-scheme")) {
        ok = (vl == 4 && cl_ci_eq(val, 4, "dark")) ? 0 : 1;
    } else if (nl == 22 && cl_ci_eq(name, 22, "prefers-reduced-motion")) {
        ok = (vl == 6 && cl_ci_eq(val, 6, "reduce")) ? 0 : 1;
    } else if ((nl == 5 && cl_ci_eq(name, 5, "hover")) || (nl == 9 && cl_ci_eq(name, 9, "any-hover")) ||
               (nl == 7 && cl_ci_eq(name, 7, "pointer")) || (nl == 11 && cl_ci_eq(name, 11, "any-pointer"))) {
        ok = (vl == 4 && cl_ci_eq(val, 4, "none")) ? 0 : 1;
    } else if (nl == 17 && cl_ci_eq(name, 17, "prefers-contrast")) ok = 1;
    else if (nl == 13 && cl_ci_eq(name, 13, "forced-colors")) ok = 0;
    else ok = 0;
    return neg ? !ok : ok;
}

int BrowserLayout::media_eval(const char *cond, int vw, int vh, int root_px) const
{
    if (!cond || !*cond) return 1;
    int i = 0;
    while (cond[i]) {
        while (cond[i] == ' ' || cond[i] == '\t' || cond[i] == ',') i++;
        if (!cond[i]) break;
        int neg = 0, bad = 0, ok = 1, features = 0, k = i;
        while (cond[k] && cond[k] != ',') k++;
        int end = k;
        while (i < end && (cond[i] == ' ' || cond[i] == '\t')) i++;
        if (end - i >= 4 && cl_ci_eq(cond + i, 4, "not ")) { neg = 1; i += 4; }
        else if (end - i >= 5 && cl_ci_eq(cond + i, 5, "only ")) i += 5;
        while (i < end) {
            while (i < end && (cond[i] == ' ' || cond[i] == '\t')) i++;
            if (i >= end) break;
            if (cond[i] == '(') {
                int s = ++i, d = 1;
                while (i < end && d > 0) {
                    if (cond[i] == '(') d++;
                    else if (cond[i] == ')') { d--; if (!d) break; }
                    i++;
                }
                features++;
                if (!media_feature(cond + s, i - s, vw, vh, root_px)) ok = 0;
                if (i < end) i++;
            } else {
                int s = i;
                while (i < end && cond[i] != ' ' && cond[i] != '(' && cond[i] != '\t') i++;
                int l = i - s;
                if ((l == 5 && cl_ci_eq(cond + s, 5, "print")) ||
                    (l == 6 && cl_ci_eq(cond + s, 6, "speech")))
                    bad = 1;
            }
        }
        if (bad) ok = 0;
        if (!features && !bad) ok = 1;
        if (neg) ok = !ok;
        if (ok) return 1;
        i = k;
        if (cond[i] == ',') i++;
    }
    return 0;
}

int BrowserLayout::cascade_cmp(int spec_a, int order_a, int spec_b, int order_b) const
{
    if (spec_a != spec_b) return spec_a - spec_b;
    return order_a - order_b;
}

int BrowserLayout::stacking_cmp(int z_a, int order_a, int z_b, int order_b) const
{
    if (z_a != z_b) return z_a - z_b;
    return order_a - order_b;
}

/* Parse one candidate "url [descriptor]" from a srcset span. Returns URL span
   and descriptor: *dw = width in w units (0 if none), *dx = x scale * 100. */
static void cl_srcset_one(const char *p, int len, int *ul, int *dw, int *dx)
{
    p = cl_skip(p);
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
    int i = 0;
    while (i < len && p[i] != ' ' && p[i] != '\t') i++;
    int u_len = i;
    while (i < len && (p[i] == ' ' || p[i] == '\t')) i++;
    int w = 0, x = 0;
    if (i < len) {
        int neg = 0;
        if (p[i] == '-') { neg = 1; i++; }
        int ip = 0, fp = 0, fs = 1;
        while (i < len && p[i] >= '0' && p[i] <= '9') { ip = ip * 10 + (p[i++] - '0'); }
        if (i < len && p[i] == '.') {
            i++;
            while (i < len && p[i] >= '0' && p[i] <= '9' && fs < 1000) {
                fp = fp * 10 + (p[i++] - '0'); fs *= 10;
            }
        }
        int hundred = ip * 100 + (fp * 100) / fs;
        if (neg) hundred = -hundred;
        if (i < len && (p[i] == 'w' || p[i] == 'W')) w = (hundred + 50) / 100;
        else if (i < len && (p[i] == 'x' || p[i] == 'X')) x = hundred;
    }
    *ul = u_len;
    *dw = w;
    *dx = x;
}

int cl_media_eval_pub(const char *cond, int vw, int vh, int root_px)
{
    BrowserLayout l;
    return l.media_eval(cond, vw, vh, root_px);
}

/* Evaluate a sizes attribute: first matching media condition gives the slot
   width in px; a bare length is the default. Returns vw when empty. */
static int cl_sizes_px(const char *sizes, int vw, int vh, int root_px)
{
    if (!sizes || !*sizes) return vw;
    int i = 0;
    while (sizes[i]) {
        while (sizes[i] == ' ' || sizes[i] == '\t' || sizes[i] == ',') i++;
        if (!sizes[i]) break;
        int k = i, d = 0;
        while (sizes[k]) {
            if (sizes[k] == '(') d++;
            else if (sizes[k] == ')') d--;
            else if (sizes[k] == ',' && d <= 0) break;
            k++;
        }
        int s = i, e = k;
        while (s < e && (sizes[s] == ' ' || sizes[s] == '\t')) s++;
        while (e > s && (sizes[e - 1] == ' ' || sizes[e - 1] == '\t')) e--;
        if (s < e && sizes[s] == '(') {
            int d2 = 1, q = s + 1;
            while (q < e && d2 > 0) {
                if (sizes[q] == '(') d2++;
                else if (sizes[q] == ')') { d2--; if (!d2) break; }
                q++;
            }
            int cond_ok = 1;
            if (q > s + 1) {
                char cond[96];
                int cl = q - s + 1; /* keep the parentheses */
                if (cl > 95) cl = 95;
                for (int t = 0; t < cl; t++) cond[t] = sizes[s + t];
                cond[cl] = '\0';
                cond_ok = cl_media_eval_pub(cond, vw, vh, root_px);
            }
            int ls = q + 1;
            while (ls < e && (sizes[ls] == ' ' || sizes[ls] == '\t')) ls++;
            if (cond_ok && ls < e) {
                int ok = 0;
                int px = cl_css_len(sizes + ls, e - ls, vw, vh, root_px, &ok);
                if (ok) return px > 0 ? px : 0;
            }
        } else {
            int ok = 0;
            int px = cl_css_len(sizes + s, e - s, vw, vh, root_px, &ok);
            if (ok) return px > 0 ? px : 0;
        }
        i = k;
        if (sizes[i] == ',') i++;
    }
    return vw;
}

int BrowserLayout::srcset_pick(const char *srcset, const char *sizes, int vw,
                               int vh, int root_px, int *out_start, int *out_len) const
{
    if (!srcset || !*srcset) return -1;
    int slot = cl_sizes_px(sizes, vw, vh, root_px);
    if (slot <= 0) slot = vw;
    int best = -1, best_w = 0, best_x = 0;
    int i = 0, idx = -1;
    while (srcset[i]) {
        while (srcset[i] == ' ' || srcset[i] == '\t' || srcset[i] == ',') i++;
        if (!srcset[i]) break;
        int k = i, d = 0;
        while (srcset[k]) {
            if (srcset[k] == '(') d++;
            else if (srcset[k] == ')') d--;
            else if (srcset[k] == ',' && d <= 0) break;
            k++;
        }
        int ul, dw, dx;
        cl_srcset_one(srcset + i, k - i, &ul, &dw, &dx);
        idx++;
        if (ul > 0) {
            if (dw > 0) {
                /* smallest candidate that covers the slot, else the largest */
                if (best < 0 || best_x != 0 || best_w == 0 ||
                    (dw >= slot && dw < best_w) || (best_w < slot && dw > best_w)) {
                    best = idx; best_w = dw; best_x = 0;
                    if (out_start) *out_start = i;
                    if (out_len) *out_len = ul;
                }
            } else {
                int want = 100; /* 1x */
                if (dx <= 0) dx = 100;
                if (best < 0 || (best_x != 0 && ((dx >= want && dx < best_x) ||
                                                 (best_x < want && dx > best_x)))) {
                    best = idx; best_x = dx; best_w = 0;
                    if (out_start) *out_start = i;
                    if (out_len) *out_len = ul;
                }
            }
        }
        i = k;
        if (srcset[i] == ',') i++;
    }
    return best;
}

void BrowserLayout::fit_rect(int fit, int bw, int bh, int nw, int nh,
                             int *dx, int *dy, int *dw, int *dh) const
{
    int x = 0, y = 0, w = bw, h = bh;
    if (bw < 0) bw = 0;
    if (bh < 0) bh = 0;
    if (nw <= 0 || nh <= 0) {
        if (dx) *dx = x;
        if (dy) *dy = y;
        if (dw) *dw = w;
        if (dh) *dh = h;
        return;
    }
    if (fit == 1) { /* fill: box */ }
    else if (fit == 5) { /* none: natural size, centred */
        w = nw; h = nh; x = (bw - w) / 2; y = (bh - h) / 2;
    } else if (fit == 2) { /* cover */
        int sw = bw * 100 / nw, sh = bh * 100 / nh;
        int s = sw > sh ? sw : sh;
        w = nw * s / 100; h = nh * s / 100;
        x = (bw - w) / 2; y = (bh - h) / 2;
    } else { /* contain (3) and scale-down (4) */
        if (fit == 4 && nw <= bw && nh <= bh) {
            w = nw; h = nh; x = (bw - w) / 2; y = (bh - h) / 2;
        } else {
            int sw = bw * 100 / nw, sh = bh * 100 / nh;
            int s = sw < sh ? sw : sh;
            w = nw * s / 100; h = nh * s / 100;
            x = (bw - w) / 2; y = (bh - h) / 2;
        }
    }
    if (dx) *dx = x;
        if (dy) *dy = y;
        if (dw) *dw = w;
        if (dh) *dh = h;
}

int BrowserLayout::table_cols(int ncol, int table_w, int fixed, const int *px,
                              const int *pct, const int *weight, int *out_w) const
{
    if (ncol <= 0 || !out_w) return 0;
    if (ncol > 16) ncol = 16;
    if (table_w < 0) table_w = 0;
    for (int i = 0; i < ncol; i++) out_w[i] = 0;
    if (fixed) {
        int used = 0, auto_n = 0;
        int isauto[16];
        for (int i = 0; i < ncol; i++) {
            int w = 0;
            if (px && px[i] > 0) w = px[i];
            else if (pct && pct[i] > 0) w = table_w * pct[i] / 100;
            if (w > 0) { out_w[i] = w; used += w; }
            else { auto_n++; }
            isauto[i] = w > 0 ? 0 : 1;
        }
        if (auto_n > 0) {
            int rem = table_w - used;
            if (rem < 0) rem = 0;
            int each = rem / auto_n, left = rem % auto_n;
            for (int i = 0; i < ncol; i++) {
                if (!isauto[i]) continue;
                out_w[i] = each + (left > 0 ? 1 : 0);
                if (left > 0) left--;
            }
        }
        if (used > table_w && table_w > 0) {
            for (int i = 0; i < ncol; i++) out_w[i] = out_w[i] * table_w / used;
        }
    } else {
        int sum = 0;
        for (int i = 0; i < ncol; i++) {
            int w = weight ? weight[i] : 0;
            if (w < 0) w = 0;
            out_w[i] = w;
            sum += w;
        }
        if (sum <= 0) {
            for (int i = 0; i < ncol; i++) out_w[i] = table_w / ncol;
        } else {
            int used = 0;
            for (int i = 0; i < ncol; i++) {
                out_w[i] = table_w * out_w[i] / sum;
                used += out_w[i];
            }
            out_w[0] += table_w - used;
        }
    }
    int total = 0;
    for (int i = 0; i < ncol; i++) total += out_w[i];
    return total;
}

} // namespace wcl
