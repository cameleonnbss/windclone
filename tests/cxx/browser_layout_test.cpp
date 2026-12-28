/* Host test for the C++ browser layout engine (box model + inline flow). */
#include "../../src/browser/browser_layout.hpp"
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
