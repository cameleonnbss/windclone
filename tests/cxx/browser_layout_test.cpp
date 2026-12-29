/* Host test for the C++ browser layout engine (box model + inline flow). */
#include "../../src/browser/layout/browser_layout.hpp"
#include <cstdio>
#include <cstring>

static int fake_measure(const char *s, int len, int font, int bold)
{
    (void)s; (void)font; (void)bold;
    return len * 7;
}

static int checks = 0, fails = 0;
static void check(const char *name, int got, int want)
{
    checks++;
    if (got != want) {
        fails++;
        std::printf("FAIL %s: got %d want %d\n", name, got, want);
    }
}

int main()
{
    wcl::BrowserLayout layout;
    layout.set_measure(fake_measure);
    check("measure", layout.text_width("abc", 3, 0, 0), 21);

    wcl::BoxModel m;
    std::memset(&m, 0, sizeof m);
    m.margin.top = 4; m.margin.left = 8; m.margin.right = 8; m.margin.bottom = 6;
    m.border.left = 1; m.border.right = 1; m.border.top = 1; m.border.bottom = 1;
    m.padding.top = 2; m.padding.left = 10; m.padding.right = 10; m.padding.bottom = 3;

    wcl::BlockBox b = layout.block_box(8, 8, 1024 - 16, 1024, 0, 0, 0, 0, 0, 0, m);
    check("box x0", b.x0, 16);
    check("box y0", b.y0, 12);
    check("box bw", b.bw, 1024 - 16 - 16);
    check("box cx", b.cx, 16 + 1 + 10);
    check("box cy", b.cy, 12 + 1 + 2);
    check("box cw", b.cw, b.bw - 2 - 20);

    m.margin.left = 0; m.margin.right = 0;
    m.padding.left = 0; m.padding.right = 0; m.padding.top = 0; m.padding.bottom = 0;
    m.border.left = 0; m.border.right = 0; m.border.top = 0; m.border.bottom = 0;
    wcl::BlockBox c = layout.block_box(0, 0, 800, 1000, 300, 0, 0, 1, 1, 0, m);
    check("center x0", c.x0, (800 - 300) / 2);
    wcl::BlockBox pct = layout.block_box(10, 0, 800, 1000, 0, 50, 0, 0, 0, 0, m);
    check("pct bw", pct.bw, 400);
    wcl::BlockBox right = layout.block_box(0, 0, 800, 1000, 200, 0, 2, 0, 0, 0, m);
    check("right x0", right.x0, 600);
    wcl::BlockBox clamped = layout.block_box(0, 0, 800, 500, 600, 0, 0, 0, 0, 0, m);
    check("page clamp", clamped.bw, 498);

    /* Per-side padding/border and box-sizing: content-box adds padding and
     * borders around an explicit width, border-box includes them. */
    wcl::BoxModel m2;
    std::memset(&m2, 0, sizeof m2);
    m2.border.left = 6; m2.border.right = 2; m2.border.top = 2; m2.border.bottom = 4;
    m2.padding.left = 14; m2.padding.right = 14; m2.padding.top = 10; m2.padding.bottom = 10;
    wcl::BlockBox cb = layout.block_box(0, 0, 800, 1000, 200, 0, 0, 0, 0, 0, m2);
    check("content-box bw", cb.bw, 200 + 6 + 2 + 14 + 14);
    check("content-box cx", cb.cx, 6 + 14);
    check("content-box cy", cb.cy, 2 + 10);
    check("content-box cw", cb.cw, 200);
    wcl::BlockBox bb2 = layout.block_box(0, 0, 800, 1000, 200, 0, 0, 0, 0, 1, m2);
    check("border-box bw", bb2.bw, 200);
    check("border-box cw", bb2.cw, 200 - 6 - 2 - 14 - 14);
    check("border-box cy", bb2.cy, 2 + 10);
    wcl::BlockBox pct2 = layout.block_box(0, 0, 800, 1000, 0, 50, 0, 0, 0, 0, m2);
    check("pct content-box bw", pct2.bw, 400 + 36);
    wcl::BlockBox auto1 = layout.block_box(0, 0, 800, 1000, 0, 0, 0, 0, 0, 0, m2);
    check("auto bw", auto1.bw, 800);
    check("auto cw", auto1.cw, 800 - 36);

    /* calc() mixed px/%: addition, subtraction, multiplication and division
     * by a plain number; unsupported forms report ok = 0. */
    wcl::CalcLen c1 = layout.calc_length("calc(50% - 20px)", 0);
    check("calc ok", c1.ok, 1);
    check("calc pct", c1.pct, 50);
    check("calc px", c1.px, -20);
    wcl::CalcLen c2 = layout.calc_length("calc(10px + 2%)", 0);
    check("calc add px", c2.px, 10);
    check("calc add pct", c2.pct, 2);
    wcl::CalcLen c3 = layout.calc_length("calc(20px * 2 + 4px)", 0);
    check("calc mul px", c3.px, 44);
    check("calc mul pct", c3.pct, 0);
    wcl::CalcLen c4 = layout.calc_length("calc(100% / 2 - 5px)", 0);
    check("calc div pct", c4.pct, 50);
    check("calc div px", c4.px, -5);
    wcl::CalcLen c5 = layout.calc_length("calc(100% - 2em)", 0);
    check("calc unsupported", c5.ok, 0);
    wcl::CalcLen c6 = layout.calc_length("calc(50% / 0)", 0);
    check("calc div zero", c6.ok, 0);
    wcl::CalcLen c7 = layout.calc_length("calc(2 + 3)", 0);
    check("calc bare number", c7.ok, 0);
    wcl::BlockBox cbx = layout.block_box(0, 0, 800, 1000, 0, 50, 0, 0, 0, 0, m, -20);
    check("calc width", cbx.bw, 380);

    /* calc() with em (node font) and rem (document root font). Without a
     * font those units stay unsupported. */
    wcl::CalcLen e1 = layout.calc_length_ex("calc(100% - 2em)", 0, 16, 13);
    check("calc em ok", e1.ok, 1);
    check("calc em px", e1.px, -32);
    check("calc em pct", e1.pct, 100);
    wcl::CalcLen e2 = layout.calc_length_ex("calc(2rem + 4px)", 0, 16, 13);
    check("calc rem ok", e2.ok, 1);
    check("calc rem px", e2.px, 30);
    wcl::CalcLen e3 = layout.calc_length_ex("calc(1.5em)", 0, 12, 13);
    check("calc em half px", e3.px, 18);
    check("calc em no font", layout.calc_length_ex("calc(100% - 2em)", 0, 0, 13).ok, 0);
    check("calc rem no root", layout.calc_length_ex("calc(2rem + 4px)", 0, 16, 0).ok, 0);

    /* min(), max() and clamp() on lengths: percentages compare against the
     * containing width (parent_px); the winner comes back in px. */
    wcl::CalcLen f1 = layout.calc_length_ex("min(50%, 300px)", 800, 13, 13);
    check("min ok", f1.ok, 1);
    check("min px", f1.px, 300);
    check("min pct", f1.pct, 0);
    wcl::CalcLen f2 = layout.calc_length_ex("min(50%, 300px)", 400, 13, 13);
    check("min pct wins", f2.px, 200);
    wcl::CalcLen f3 = layout.calc_length_ex("max(11em, 50px)", 0, 16, 13);
    check("max em", f3.ok, 1);
    check("max px", f3.px, 176);
    wcl::CalcLen f4 = layout.calc_length_ex("clamp(100px, 50%, 250px)", 800, 13, 13);
    check("clamp hi", f4.px, 250);
    wcl::CalcLen f5 = layout.calc_length_ex("clamp(100px, 5%, 250px)", 800, 13, 13);
    check("clamp lo", f5.px, 100);
    wcl::CalcLen f6 = layout.calc_length_ex("clamp(100px, 50%, 250px)", 500, 13, 13);
    check("clamp mid", f6.px, 250);
    check("min needs parent", layout.calc_length_ex("min(50%, 300px)", 0, 13, 13).ok, 0);
    check("clamp two args", layout.calc_length_ex("clamp(10px, 20px)", 800, 13, 13).ok, 0);
    wcl::BlockBox mbx = layout.block_box(0, 0, 800, 1000, f4.px, f4.pct, 0, 0, 0, 0, m);
    check("clamp width", mbx.bw, 250);

    /* Viewport and character units in calc() / min() / max() / clamp(): vw,
     * vh, vmin, vmax, ch, ex combine with px and %; they fail without a
     * viewport context. */
    wcl::CalcLen v1 = layout.calc_length_units("calc(50vw - 20px)", 0, 13, 13, 612, 500, 8, 6);
    check("vw ok", v1.ok, 1);
    check("vw px", v1.px, 286);
    check("vw pct", v1.pct, 0);
    check("vw no viewport", layout.calc_length_units("calc(50vw - 20px)", 0, 13, 13, 0, 500, 8, 6).ok, 0);
    check("vw old call fails", layout.calc_length_ex("calc(50vw - 20px)", 0, 13, 13).ok, 0);
    check("vw pct mix", layout.calc_length_units("calc(100% - 10vw)", 0, 13, 13, 600, 500, 8, 6).px, -60);
    wcl::CalcLen v2 = layout.calc_length_units("calc(10vh + 4px)", 0, 13, 13, 612, 500, 8, 6);
    check("vh px", v2.px, 54);
    wcl::CalcLen v3 = layout.calc_length_units("calc(10vmin + 1px)", 0, 13, 13, 800, 500, 8, 6);
    check("vmin px", v3.px, 51);
    wcl::CalcLen v4 = layout.calc_length_units("calc(10vmax - 1px)", 0, 13, 13, 800, 500, 8, 6);
    check("vmax px", v4.px, 79);
    wcl::CalcLen v5 = layout.calc_length_units("calc(10ch + 2ex)", 0, 13, 13, 612, 500, 8, 6);
    check("ch ex px", v5.px, 92);
    wcl::CalcLen v6 = layout.calc_length_units("min(50vw, 300px)", 0, 13, 13, 800, 500, 8, 6);
    check("min vw px", v6.px, 300);
    wcl::CalcLen v7 = layout.calc_length_units("max(2rem, 10vw)", 0, 13, 13, 800, 500, 8, 6);
    check("max vw px", v7.px, 80);
    wcl::CalcLen v8 = layout.calc_length_units("clamp(100px, 20vw, 200px)", 0, 13, 13, 612, 500, 8, 6);
    check("clamp vw px", v8.px, 122);
    wcl::CalcLen v9 = layout.calc_length_units("min(20vw, 10vh)", 0, 13, 13, 612, 500, 8, 6);
    check("min mixed units", v9.px, 50);
    check("ch no font", layout.calc_length_units("1ch", 0, 0, 0, 612, 500, 0, 0).ok, 0);

    /* grid-template / grid shorthands: rows and columns split, auto-flow and
     * dense flags, quoted area rows kept apart, "none" resets. */
    struct wc_browser_grid_short gsh;
    check("short ok", layout.grid_shorthand("100px 1fr / 1fr 2fr", 0, &gsh), 1);
    check("short rows", std::strcmp(gsh.rows, "100px 1fr"), 0);
    check("short cols", std::strcmp(gsh.cols, "1fr 2fr"), 0);
    check("short no flow", gsh.auto_flow, 0);
    check("short no dense", gsh.dense, 0);
    check("grid short ok", layout.grid_shorthand("auto-flow dense / 1fr 1fr", 1, &gsh), 1);
    check("grid short flow", gsh.auto_flow, 1);
    check("grid short dense", gsh.dense, 1);
    check("grid short rows empty", gsh.rows[0], 0);
    check("grid short cols", std::strcmp(gsh.cols, "1fr 1fr"), 0);
    check("short areas ok", layout.grid_shorthand("\"a a\" 100px \"b b\" 50px / 1fr 1fr", 0, &gsh), 1);
    check("short areas flag", gsh.has_areas, 1);
    check("short area rows", std::strcmp(gsh.rows, "100px 50px"), 0);
    check("short area cols", std::strcmp(gsh.cols, "1fr 1fr"), 0);
    check("short none", layout.grid_shorthand("none", 0, &gsh), 2);
    check("grid short col ok", layout.grid_shorthand("auto-flow column / 100px", 1, &gsh), 1);
    check("grid short col flow", gsh.col_flow, 1);
    check("grid short col auto", gsh.auto_flow, 1);
    check("grid short col dense off", gsh.dense, 0);
    check("grid short col dense", layout.grid_shorthand("auto-flow column dense / 100px", 1, &gsh), 1);
    check("grid short coldense col", gsh.col_flow, 1);
    check("grid short coldense dense", gsh.dense, 1);
    check("grid short row no col", layout.grid_shorthand("auto-flow row dense / 100px", 1, &gsh), 1);
    check("grid short row col_flow", gsh.col_flow, 0);
    check("grid short row dense", gsh.dense, 1);

    /* Explicit grid placement: grid-column: 2 / 4, grid-row: 1 / span 2,
     * areas resolved to lines by the caller, auto fill and collision. */
    wcl::GridItemSpec gs[5];
    wcl::GridPos gp[5];
    std::memset(gs, 0, sizeof gs);
    std::memset(gp, 0, sizeof gp);
    gs[0].col_start = 2; gs[0].col_span = 2;
    gs[3].row_start = 1; gs[3].row_span = 2;
    int gr = layout.grid_place(gs, 5, 3, 32, gp);
    check("grid rows", gr, 3);
    check("grid manual col", gp[0].col, 1);
    check("grid manual span", gp[0].col_span, 2);
    check("grid manual row", gp[0].row, 0);
    check("grid auto1 col", gp[1].col, 0);
    check("grid auto1 row", gp[1].row, 0);
    check("grid auto2 col", gp[2].col, 0);
    check("grid auto2 row", gp[2].row, 1);
    check("grid rowspan col", gp[3].col, 1);
    check("grid rowspan row", gp[3].row, 1);
    check("grid rowspan span", gp[3].row_span, 2);
    check("grid auto3 col", gp[4].col, 2);
    check("grid auto3 row", gp[4].row, 1);
    wcl::GridItemSpec gc[2];
    wcl::GridPos gcp[2];
    std::memset(gc, 0, sizeof gc);
    gc[0].col_start = 2; gc[0].col_span = 2;
    gc[1].col_start = 2; gc[1].col_span = 2;
    int gcr = layout.grid_place(gc, 2, 3, 32, gcp);
    check("grid collide rows", gcr, 2);
    check("grid collide row", gcp[1].row, 1);
    check("grid collide col", gcp[1].col, 1);

    /* grid-auto-flow: row dense. Two manual cells take (0,2) and (0,1), an
     * auto item spanning 2 columns lands on (1,0)-(1,1); the next auto item
     * fills the hole (0,0) left by the manual cells instead of going after
     * the cursor, so the grid uses 2 rows instead of 3. No overlap. */
    wcl::GridItemSpec gd[5];
    wcl::GridPos gdp[5], gsp[5];
    std::memset(gd, 0, sizeof gd);
    gd[0].col_start = 3; gd[0].row_start = 1;
    gd[1].col_start = 2; gd[1].row_start = 1;
    gd[2].col_span = 2;
    int gdr = layout.grid_place(gd, 5, 3, 32, gdp, 1);
    check("dense rows", gdr, 2);
    check("dense manual c3", gdp[0].col, 2);
    check("dense manual c2", gdp[1].col, 1);
    check("dense span col", gdp[2].col, 0);
    check("dense span row", gdp[2].row, 1);
    check("dense hole col", gdp[3].col, 0);
    check("dense hole row", gdp[3].row, 0);
    check("dense last col", gdp[4].col, 2);
    check("dense last row", gdp[4].row, 1);
    int gsr = layout.grid_place(gd, 5, 3, 32, gsp, 0);
    check("sparse rows", gsr, 3);
    check("sparse no fill row", gsp[3].row, 1);
    check("sparse no fill col", gsp[3].col, 2);
    check("sparse last row", gsp[4].row, 2);
    for (int a = 0; a < 5; a++)
        for (int b = a + 1; b < 5; b++) {
            int ax = gdp[a].col, ay = gdp[a].row;
            int bx = gdp[b].col, by = gdp[b].row;
            int ox = ax < bx + gdp[b].col_span && bx < ax + gdp[a].col_span;
            int oy = ay < by + gdp[b].row_span && by < ay + gdp[a].row_span;
            check("dense no overlap", ox && oy, 0);
        }

    /* grid-auto-flow: column [dense] with 2 template rows: auto items fill
     * down the first column, then start a new (implicit) column. Column
     * dense fills the hole an explicit item leaves. */
    {
        wcl::GridItemSpec ci[5];
        wcl::GridPos cp[5];
        std::memset(ci, 0, sizeof ci);
        int cols = layout.grid_place_col(ci, 5, 2, 8, cp);
        check("colflow cols", cols, 3);
        check("colflow 0", cp[0].col * 10 + cp[0].row, 0);
        check("colflow 1", cp[1].col * 10 + cp[1].row, 1);
        check("colflow 2", cp[2].col * 10 + cp[2].row, 10);
        check("colflow 3", cp[3].col * 10 + cp[3].row, 11);
        check("colflow 4", cp[4].col * 10 + cp[4].row, 20);
        /* explicit (c0,r1); a 2-row auto item cannot fit column 0, so it
         * takes (c1,r0)-(c1,r1); a 1x1 auto item then starts column 2 in
         * sparse mode, while column dense fills the hole (c0,r0). */
        std::memset(ci, 0, sizeof ci);
        ci[0].row_start = 2; ci[0].col_start = 1;
        ci[1].row_span = 2;
        cols = layout.grid_place_col(ci, 3, 2, 8, cp);
        check("coldense sparse cols", cols, 3);
        check("coldense explicit", cp[0].col * 10 + cp[0].row, 1);
        check("coldense span", cp[1].col * 10 + cp[1].row, 10);
        check("coldense sparse last", cp[2].col * 10 + cp[2].row, 20);
        cols = layout.grid_place_col(ci, 3, 2, 8, cp, 1);
        check("coldense dense cols", cols, 2);
        check("coldense dense span", cp[1].col * 10 + cp[1].row, 10);
        check("coldense dense hole", cp[2].col * 10 + cp[2].row, 0);
    }

    /* Grid tracks: minmax(), fit-content(), repeat(auto-fill|auto-fit) and
     * auto-fit collapse of the repeated tracks no item uses. */
    struct wc_browser_tracks tr;
    check("tracks parse", layout.tracks_parse("minmax(240px, 1fr) fit-content(200px) 100px 25%", &tr), 1);
    check("tracks n", tr.n, 4);
    check("mm min kind", tr.t[0].mink, 0);
    check("mm min val", tr.t[0].minv, 240);
    check("mm max kind", tr.t[0].maxk, 2);
    check("mm max val", tr.t[0].maxv, 1);
    check("mm flag", tr.t[0].mm, 1);
    check("fit min kind", tr.t[1].mink, 3);
    check("fit max kind", tr.t[1].maxk, 0);
    check("fit max val", tr.t[1].maxv, 200);
    check("fit flag", tr.t[1].fit, 1);
    check("px track", tr.t[2].maxv, 100);
    check("pct track", tr.t[3].maxk, 1);
    check("pct val", tr.t[3].maxv, 25);
    check("no auto repeat", tr.auto_mode, 0);
    check("repeat px", layout.tracks_parse("repeat(3, 1fr)", &tr), 1);
    check("repeat px n", tr.n, 3);
    check("repeat px fr", tr.t[2].maxv, 1);
    check("auto-fill parse", layout.tracks_parse("repeat(auto-fill, minmax(240px, 1fr))", &tr), 1);
    check("auto-fill mode", tr.auto_mode, 1);
    check("auto-fill explicit n", tr.n, 0);
    check("auto-fill rep min", tr.rep.minv, 240);
    check("auto-fill rep fr", tr.rep.maxv, 1);
    check("auto-fill rep mm", tr.rep.mm, 1);
    check("auto-fit parse", layout.tracks_parse("repeat(auto-fit, minmax(240px, 1fr))", &tr), 1);
    check("auto-fit mode", tr.auto_mode, 2);

    int colw[8];
    unsigned char live[8];
    unsigned char usednone[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    check("ncol 612", layout.tracks_ncol(&tr, 612, 8), 2);
    check("ncol 1000", layout.tracks_ncol(&tr, 1000, 8), 4);
    check("ncol narrow", layout.tracks_ncol(&tr, 100, 8), 1);
    layout.tracks_parse("repeat(auto-fill, minmax(240px, 1fr))", &tr);
    int tcol = layout.tracks_size(&tr, 612, 8, 0, usednone, colw, live);
    check("fill ncol", tcol, 2);
    check("fill w0", colw[0], (612 - 8) / 2);
    check("fill w1", colw[1], (612 - 8) / 2);
    check("fill live", live[0], 1);
    /* auto-fill next to an explicit track: the explicit track and its gap are
     * removed before counting (100 + 10 + 3*(100 + 10) = 440 fits in 500). */
    layout.tracks_parse("100px repeat(auto-fill, minmax(100px, 1fr))", &tr);
    check("fill explicit parse", tr.n, 1);
    check("fill explicit ncol", layout.tracks_ncol(&tr, 500, 10), 4);
    /* minmax(auto, 90px) keeps its 90 px maximum as the repetition floor. */
    layout.tracks_parse("repeat(auto-fill, minmax(auto, 90px))", &tr);
    check("fill auto max ncol", layout.tracks_ncol(&tr, 400, 10), 4);
    /* auto-fill keeps every track live, even those no item occupies. */
    layout.tracks_parse("repeat(auto-fill, minmax(150px, 1fr))", &tr);
    unsigned char used2[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    tcol = layout.tracks_size(&tr, 578, 8, 0, used2, colw, live);
    check("fill keep ncol", tcol, 3);
    check("fill keep live0", live[0], 1);
    check("fill keep live1", live[1], 1);
    check("fill keep live2", live[2], 1);
    check("fill keep w1", colw[1], (578 - 16) / 3);
    /* auto-fit: a repeated track with no item collapses; the others keep
     * the whole width minus the gap between the live tracks. */
    layout.tracks_parse("repeat(auto-fit, minmax(240px, 1fr))", &tr);
    unsigned char used1[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    tcol = layout.tracks_size(&tr, 800, 8, 0, used1, colw, live);
    check("fit ncol", tcol, 3);
    check("fit w0", colw[0], 800);
    check("fit w1 collapsed", colw[1], 0);
    check("fit live0", live[0], 1);
    check("fit live1", live[1], 0);
    /* minmax(100px, 200px): 200 px when there is room, shrinking toward the
     * 100 px minimum when the container is too narrow; fit-content(150px)
     * caps at 150 px. */
    layout.tracks_parse("minmax(100px, 200px) fit-content(150px)", &tr);
    tcol = layout.tracks_size(&tr, 800, 10, 0, 0, colw, live);
    check("mm ncol", tcol, 2);
    check("mm fixed w", colw[0], 200);
    check("fitcontent w", colw[1], 150);
    tcol = layout.tracks_size(&tr, 260, 10, 0, 0, colw, live);
    check("mm shrink w0", colw[0], 160);
    check("mm shrink w1", colw[1], 90);
    layout.tracks_parse("100px", &tr);
    tcol = layout.tracks_size(&tr, 300, 10, 2, 0, colw, live);
    check("force ncol", tcol, 2);
    check("force w0", colw[0], 100);
    check("force w1", colw[1], 190);
    layout.tracks_parse("25% minmax(10%, 1fr)", &tr);
    tcol = layout.tracks_size(&tr, 400, 0, 0, 0, colw, live);
    check("pct ncol", tcol, 2);
    check("pct w0", colw[0], 100);
    check("pct mm w1", colw[1], 300);
    /* fit-content(): the caller caps it with the measured content width, so
     * the track hugs its content and never passes the declared cap; the fr
     * track takes the rest. */
    layout.tracks_parse("fit-content(180px) minmax(120px, 1fr)", &tr);
    int cap1[8] = {90, -1, -1, -1, -1, -1, -1, -1};
    tcol = layout.tracks_size(&tr, 600, 8, 0, 0, colw, live, cap1);
    check("fitcap ncol", tcol, 2);
    check("fitcap w0", colw[0], 90);
    check("fitcap w1", colw[1], 600 - 8 - 90);
    /* the cap never raises the track above fit-content(180px) */
    int cap2[8] = {400, -1, -1, -1, -1, -1, -1, -1};
    tcol = layout.tracks_size(&tr, 600, 8, 0, 0, colw, live, cap2);
    check("fitcap clamped", colw[0], 180);
    /* rows reuse the same model: auto-fill with 64px rows in 300px of
     * height gives 4 rows, auto-fit collapses unused ones. */
    layout.tracks_parse("repeat(auto-fill, 64px)", &tr);
    check("rowfill ncol", layout.tracks_ncol(&tr, 300, 8), 4);
    layout.tracks_parse("repeat(auto-fit, 64px)", &tr);
    unsigned char rused[8] = {1, 0, 1, 0, 0, 0, 0, 0};
    int trow = layout.tracks_size(&tr, 300, 8, 0, rused, colw, live);
    check("rowfit nrow", trow, 4);
    check("rowfit live0", live[0], 1);
    check("rowfit live1", live[1], 0);
    check("rowfit live2", live[2], 1);
    check("rowfit live3", live[3], 0);

    check("border bottom", layout.border_bottom(10, 20, 3, 1), 24);
    check("border min", layout.border_bottom(10, 10, 0, 0), 12);
    check("next y", layout.next_y(24, 6), 30);

    check("wrap false", layout.inline_wrap(10, 0, 100, 1, 20), 0);
    check("wrap true", layout.inline_wrap(90, 0, 100, 1, 20), 1);
    check("wrap not started", layout.inline_wrap(190, 0, 100, 0, 20), 0);

    wcl::InlinePlacement pl[8];
    int bottom = 0;
    const char *para = "alpha beta gamma delta";
    int n = layout.layout_inline(para, (int)std::strlen(para), 10, 20, 100, 14, 0, 0, pl, 8, &bottom);
    check("inline count", n, 4);
    check("w0 x", pl[0].x, 10);
    check("w0 w", pl[0].w, 35);
    check("w1 x", pl[1].x, 10 + 35 + 7);
    check("w2 wraps", pl[2].y > pl[1].y, 1);
    check("w2 x reset", pl[2].x, 10);
    check("inline bottom", bottom, pl[2].y + 14);

    int heights[3] = {20, 30, 10};
    int ys[3];
    int end = layout.layout_blocks(50, heights, 3, ys);
    check("stack y0", ys[0], 50);
    check("stack y1", ys[1], 70);
    check("stack y2", ys[2], 100);
    check("stack end", end, 110);

    if (fails) {
        std::printf("browser_layout: %d/%d checks failed\n", fails, checks);
        return 1;
    }
    std::printf("browser_layout: %d checks ok\n", checks);
    return 0;
}
