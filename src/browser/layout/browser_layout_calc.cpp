/* WindClone browser layout engine: calc(), min(), max(), clamp() parser. */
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
    int vw;
    int vh;
    int ch_px;
    int ex_px;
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
    } else if ((*p == 'v' || *p == 'V') && (p[1] == 'w' || p[1] == 'W') &&
               !((p[2] >= 'a' && p[2] <= 'z') || (p[2] >= 'A' && p[2] <= 'Z'))) {
        if (g_cenv.vw <= 0) return 0;   /* vw needs the viewport width */
        t->kind = 1; t->px100 = sign * n * g_cenv.vw / 100; p += 2;
    } else if ((*p == 'v' || *p == 'V') && (p[1] == 'h' || p[1] == 'H') &&
               !((p[2] >= 'a' && p[2] <= 'z') || (p[2] >= 'A' && p[2] <= 'Z'))) {
        if (g_cenv.vh <= 0) return 0;   /* vh needs the viewport height */
        t->kind = 1; t->px100 = sign * n * g_cenv.vh / 100; p += 2;
    } else if ((*p == 'v' || *p == 'V') && (p[1] == 'm' || p[1] == 'M') &&
               (p[2] == 'i' || p[2] == 'I') && (p[3] == 'n' || p[3] == 'N') &&
               !((p[4] >= 'a' && p[4] <= 'z') || (p[4] >= 'A' && p[4] <= 'Z'))) {
        if (g_cenv.vw <= 0 || g_cenv.vh <= 0) return 0;
        int mn = g_cenv.vw < g_cenv.vh ? g_cenv.vw : g_cenv.vh;
        t->kind = 1; t->px100 = sign * n * mn / 100; p += 4;
    } else if ((*p == 'v' || *p == 'V') && (p[1] == 'm' || p[1] == 'M') &&
               (p[2] == 'a' || p[2] == 'A') && (p[3] == 'x' || p[3] == 'X') &&
               !((p[4] >= 'a' && p[4] <= 'z') || (p[4] >= 'A' && p[4] <= 'Z'))) {
        if (g_cenv.vw <= 0 || g_cenv.vh <= 0) return 0;
        int mx = g_cenv.vw > g_cenv.vh ? g_cenv.vw : g_cenv.vh;
        t->kind = 1; t->px100 = sign * n * mx / 100; p += 4;
    } else if ((*p == 'c' || *p == 'C') && (p[1] == 'h' || p[1] == 'H') &&
               !((p[2] >= 'a' && p[2] <= 'z') || (p[2] >= 'A' && p[2] <= 'Z'))) {
        if (g_cenv.ch_px <= 0) return 0;   /* ch needs the '0' advance */
        t->kind = 1; t->px100 = sign * n * g_cenv.ch_px; p += 2;
    } else if ((*p == 'e' || *p == 'E') && (p[1] == 'x' || p[1] == 'X') &&
               !((p[2] >= 'a' && p[2] <= 'z') || (p[2] >= 'A' && p[2] <= 'Z'))) {
        if (g_cenv.ex_px <= 0) return 0;   /* ex needs the x-height */
        t->kind = 1; t->px100 = sign * n * g_cenv.ex_px; p += 2;
    } else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) {
        return 0;   /* unknown unit */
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
} // namespace

namespace wcl {

CalcLen BrowserLayout::calc_length(const char *expr, int parent_px) const
{
    return calc_length_ex(expr, parent_px, 0, 0);
}

CalcLen BrowserLayout::calc_length_ex(const char *expr, int parent_px,
                                      int font_px, int root_px) const
{
    return calc_length_units(expr, parent_px, font_px, root_px, 0, 0, 0, 0);
}

CalcLen BrowserLayout::calc_length_units(const char *expr, int parent_px,
                                         int font_px, int root_px, int vw,
                                         int vh, int ch_px, int ex_px) const
{
    CalcLen r = {0, 0, 0};
    if (!expr) return r;
    g_cenv.parent_px = parent_px;
    g_cenv.font_px = font_px;
    g_cenv.root_px = root_px;
    g_cenv.vw = vw;
    g_cenv.vh = vh;
    g_cenv.ch_px = ch_px;
    g_cenv.ex_px = ex_px;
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
} // namespace wcl
