#include "browser_icons.h"
/* WindClone — browser window chrome, raster emission and hit testing.
 * Included by browser.c right after browser_gfx.c. */

static void render_screen(void);
static void gfx_pump_images_pause(void);
static void gfx_pump_images_resume(void);
static int g_site_kind;      /* 0 generic, 1 custom site painter, 2 generic below header */
static int g_body_shift;     /* vertical offset of generic items (GitHub blob) */
static int gfx_site_detect(void);
static int gfx_site_prepare(void);
static void gfx_site_paint_custom(int oy);
static void gfx_site_paint_blob_header(int oy);
static int gfx_site_click_custom(int x, int by);
static int cookie_blocked(const char *host);
static void hist_back(void);
static void hist_forward(void);
static unsigned long save_fetched_to_dir(const char *url, const char *dir, int notify);
static void browser_reload(void);
static void home_page(void);
static void fav_add_current(void);
static void fav_remove(int idx);
static void fav_open_idx(int idx);
static void fav_page_open(void);
static int gfx_theme_dark(void);

/* gfx_present() only wants to know whether the window is still mapped, but
 * wc_wm_pointer() hands out the latched clicks exactly once. Keep any click
 * seen by that probe so the input loops (main loop, download loop, page-load
 * stop poll) still receive it through browser_pointer_poll(). */
static struct wc_pointer_info gfx_pi_stash;
static int gfx_pi_stashed;

static int gfx_win_ok(void)
{
    struct wc_pointer_info pi;
    if (wc_wm_pointer(&pi) != 0) return 0;
    if ((pi.clicked || pi.right_clicked || pi.middle_clicked) && !gfx_pi_stashed) {
        gfx_pi_stash = pi;
        gfx_pi_stashed = 1;
    }
    return 1;
}

static int browser_pointer_poll(struct wc_pointer_info *pi)
{
    if (gfx_pi_stashed) {
        *pi = gfx_pi_stash;
        gfx_pi_stashed = 0;
        return 0;
    }
    return wc_wm_pointer(pi);
}

static void gfx_invalidate(void)
{
    g_dirty = 1;
}

static char gfx_hexd(unsigned v)
{
    static const char d[] = "0123456789abcdef";
    return d[v & 15];
}

/* Send the 612x368 RGB canvas as an RS 'S' image record after a form feed. */
static void gfx_emit_frame(void)
{
    char hdr[10];
    hdr[0] = 0x1E;
    hdr[1] = 'S';
    hdr[2] = gfx_hexd((unsigned)GFX_W >> 12);
    hdr[3] = gfx_hexd((unsigned)GFX_W >> 8);
    hdr[4] = gfx_hexd((unsigned)GFX_W >> 4);
    hdr[5] = gfx_hexd((unsigned)GFX_W);
    hdr[6] = gfx_hexd((unsigned)GFX_H >> 12);
    hdr[7] = gfx_hexd((unsigned)GFX_H >> 8);
    hdr[8] = gfx_hexd((unsigned)GFX_H >> 4);
    hdr[9] = gfx_hexd((unsigned)GFX_H);
    wc_write(STDOUT_FILENO, "\f", 1);
    wc_write(STDOUT_FILENO, hdr, sizeof hdr);
    /* Keep small writes: the kernel program-output surface handles a 4 KiB
     * write atomically, a 16 KiB one blocks the whole desktop. */
    char out[4095];
    unsigned on = 0;
    for (int yy = 0; yy < GFX_H; yy++) {
        for (int xx = 0; xx < GFX_W; xx++) {
            uint32_t c = gfx_fb[yy * GFX_MAX_W + xx];
            out[on++] = (char)((c >> 16) & 255);
            out[on++] = (char)((c >> 8) & 255);
            out[on++] = (char)(c & 255);
            if (on >= sizeof out - 3) {
                long w = wc_write(STDOUT_FILENO, out, on);
                if (w <= 0) return;
                on = 0;
            }
        }
    }
    if (on > 0) wc_write(STDOUT_FILENO, out, on);
}

/* Send one rectangle of the canvas as an RS 'P' patch record: 16 hex digits
 * (x, y, w, h, 16-bit each) then RGB24 pixels for that box only. The kernel
 * writes them into the existing raster and damages just that box, so a scroll
 * does not resend the whole 612x368 frame. */
static void gfx_emit_partial(int px, int py, int pw, int ph)
{
    if (px < 0 || py < 0 || pw <= 0 || ph <= 0) return;
    if (px + pw > GFX_W || py + ph > GFX_H) return;
    char hdr[18];
    hdr[0] = 0x1E;
    hdr[1] = 'P';
    hdr[2] = gfx_hexd((unsigned)px >> 12);
    hdr[3] = gfx_hexd((unsigned)px >> 8);
    hdr[4] = gfx_hexd((unsigned)px >> 4);
    hdr[5] = gfx_hexd((unsigned)px);
    hdr[6] = gfx_hexd((unsigned)py >> 12);
    hdr[7] = gfx_hexd((unsigned)py >> 8);
    hdr[8] = gfx_hexd((unsigned)py >> 4);
    hdr[9] = gfx_hexd((unsigned)py);
    hdr[10] = gfx_hexd((unsigned)pw >> 12);
    hdr[11] = gfx_hexd((unsigned)pw >> 8);
    hdr[12] = gfx_hexd((unsigned)pw >> 4);
    hdr[13] = gfx_hexd((unsigned)pw);
    hdr[14] = gfx_hexd((unsigned)ph >> 12);
    hdr[15] = gfx_hexd((unsigned)ph >> 8);
    hdr[16] = gfx_hexd((unsigned)ph >> 4);
    hdr[17] = gfx_hexd((unsigned)ph);
    wc_write(STDOUT_FILENO, hdr, sizeof hdr);
    char out[4095];
    unsigned on = 0;
    for (int yy = py; yy < py + ph; yy++) {
        for (int xx = px; xx < px + pw; xx++) {
            uint32_t c = gfx_fb[yy * GFX_MAX_W + xx];
            out[on++] = (char)((c >> 16) & 255);
            out[on++] = (char)((c >> 8) & 255);
            out[on++] = (char)(c & 255);
            if (on >= sizeof out - 3) {
                long w = wc_write(STDOUT_FILENO, out, on);
                if (w <= 0) return;
                on = 0;
            }
        }
    }
    if (on > 0) wc_write(STDOUT_FILENO, out, on);
}

/* Follow the window content area: the logical viewport shrinks with the window
 * (down to a 360x240 floor) and never grows past the 612x368 canvas, which the
 * desktop scales up as before. A change marks the page dirty so the layout and
 * every @media query are evaluated again for the new viewport. */
static int gfx_view_update(int w, int h)
{
    if (w <= 0 || h <= 0) return 0;
    int nw = w < 360 ? 360 : (w > GFX_MAX_W ? GFX_MAX_W : w);
    int nh = h < 240 ? 240 : (h > GFX_MAX_H ? GFX_MAX_H : h);
    if (nw == g_vw && nh == g_vh) return 0;
    g_vw = nw;
    g_vh = nh;
    g_dirty = 1;
    char lb[80];
    int n = 0;
    const char *pre = "browser: viewport ";
    while (*pre) lb[n++] = *pre++;
    n = wc_app_dec(lb, (unsigned)n, (unsigned long)nw);
    lb[n++] = 'x';
    n = wc_app_dec(lb, (unsigned)n, (unsigned long)nh);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)n);
    render_screen();
    return 1;
}

/* --- chrome ----------------------------------------------------------- */
#define CH_BG 0x23272f
#define CH_BG2 0x2b303b
#define CH_LINE 0x3b4252
#define CH_TEXT 0xe5e7eb
#define CH_DIM 0x94a3b8
#define CH_ACCENT 0x60a5fa

static void gf_px(int x, int y, uint32_t c)
{
    if (x >= 0 && x < GFX_W && y >= 0 && y < GFX_H)
        gfx_fb[y * GFX_MAX_W + x] = c;
}

static void gfx_icon_blend(int x, int y, uint32_t color, int a)
{
    if (a <= 0) return;
    if (x < 0 || x >= GFX_W || y < 0 || y >= GFX_H) return;
    uint32_t *d = &gfx_fb[y * GFX_MAX_W + x];
    if (a >= 255) { *d = color; return; }
    uint32_t bg = *d;
    int ia = 255 - a;
    int r = (int)((bg >> 16) & 255) * ia / 255 + (int)((color >> 16) & 255) * a / 255;
    int g = (int)((bg >> 8) & 255) * ia / 255 + (int)((color >> 8) & 255) * a / 255;
    int b = (int)(bg & 255) * ia / 255 + (int)(color & 255) * a / 255;
    *d = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* Fluent glyph mask at native 16x16 (browser_icons.h). */
static void gfx_icon(int x, int y, int id, uint32_t color)
{
    if (id < 0 || id >= BI_COUNT) return;
    const unsigned char *m = bi_masks[id];
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            gfx_icon_blend(x + c, y + r, color, m[r * 16 + c]);
}

/* Legacy ASCII masks used by the built-in site mockups (browser_sites.c):
 * the GitHub octocat mark is a brand drawing, not a toolbar pictogram. */
static void gfx_mask(int x, int y, const char *const *rows, int n, uint32_t color)
{
    for (int r = 0; r < n; r++) {
        const char *s = rows[r];
        for (int c = 0; s[c]; c++)
            if (s[c] == '#') gf_px(x + c, y + r, color);
    }
}

/* Same mask scaled down by nearest neighbour for compact slots (tabs, rows). */
static void gfx_icon_s(int x, int y, int id, int size, uint32_t color)
{
    if (id < 0 || id >= BI_COUNT || size <= 0) return;
    const unsigned char *m = bi_masks[id];
    for (int r = 0; r < size; r++) {
        int sy = (r * 16 + 8) / size;
        if (sy > 15) sy = 15;
        for (int c = 0; c < size; c++) {
            int sx = (c * 16 + 8) / size;
            if (sx > 15) sx = 15;
            gfx_icon_blend(x + c, y + r, color, m[sy * 16 + sx]);
        }
    }
}

static void gfx_text_clip(int x, int y, const char *s, int font, uint32_t color, int maxw)
{
    int len = slen(s);
    int w = gf_text_w(s, len, font, 0);
    if (w <= maxw) { gf_draw_text(x, y, s, len, font, color, 0, 0, 0); return; }
    int end = 0, acc = 0;
    while (end < len) {
        int used;
        unsigned cp = gf_utf8_next(s + end, len - end, &used);
        (void)cp;
        if (used <= 0) used = 1;
        int cw = gf_text_w(s + end, used, font, 0);
        if (acc + cw > maxw - 6) break;
        acc += cw;
        end += used;
    }
    if (end > 0) {
        char buf[160];
        int n = end < 159 ? end : 159;
        for (int i = 0; i < n; i++) buf[i] = s[i];
        buf[n++] = '.';
        buf[n++] = '.';
        buf[n] = '\0';
        gf_draw_text(x, y, buf, n, font, color, 0, 0, 0);
    }
}

static const char *gfx_tab_title(int t)
{
    if (t < 0 || t >= BR_TAB_MAX) return "Nouvel onglet";
    if (t == tab_idx) return tab_title[t][0] ? tab_title[t] : "Nouvel onglet";
    if (t >= 0 && t < BR_TAB_MAX && tab_saved[t] && tab_store[t].title[0])
        return tab_store[t].title;
    if (tab_title[t][0]) return tab_title[t];
    if (tab_url[t][0]) return tab_url[t];
    return "Nouvel onglet";
}

/* --- tab strip layout, gestures ---------------------------------------- */
/* Pinned tabs sit at the left as 28px icon slots, regular tabs are 90px wide
 * (the same 90px slots the legacy click columns mapped to). Pinned tabs always
 * precede regular ones: tab_pin_toggle() reorders the slots to keep that. */
#define BR_TABP_W 32
static int tab_drag_from = -1, tab_drag_start_x, tab_drag_x, tab_drag_active;

static int tab_slot(int t, int *px, int *pw)
{
    /* Regular tabs shrink when the window is narrow, leaving room for the
     * caption cluster on the right (92px + 18px margin). */
    int regs = 0, pins = 0;
    for (int i = 0; i < tab_count; i++) {
        if (tab_pinned[i]) pins++; else regs++;
    }
    int tw = 116;
    int avail = GFX_W - 110 - 6 - pins * BR_TABP_W;
    if (regs > 0 && avail / regs < tw) tw = avail / regs;
    if (tw < 48) tw = 48;
    int x = 6;
    for (int i = 0; i < t && i < tab_count; i++)
        x += tab_pinned[i] ? BR_TABP_W : tw;
    if (px) *px = x;
    int w = (t >= 0 && t < tab_count && tab_pinned[t]) ? BR_TABP_W : tw;
    if (pw) *pw = w;
    return w;
}

static int tab_at_x(int x)
{
    for (int t = 0; t < tab_count; t++) {
        int sx, sw;
        tab_slot(t, &sx, &sw);
        if (x >= sx && x < sx + sw) return t;
    }
    return -1;
}

/* Slot whose centre is nearest to x, ignoring the dragged tab: where the tab
 * lands when the drag is released. */
static int tab_drop_index(int x, int from)
{
    int best = from, bestd = 1 << 30;
    for (int t = 0; t < tab_count; t++) {
        if (t == from) continue;
        int sx, sw;
        tab_slot(t, &sx, &sw);
        int c = sx + sw / 2;
        int d = x > c ? x - c : c - x;
        if (d < bestd) { bestd = d; best = t; }
    }
    return best;
}

static int tab_pin_count(void)
{
    int n = 0;
    for (int t = 0; t < tab_count; t++) if (tab_pinned[t]) n++;
    return n;
}

static void gfx_pin_icon(int x, int y, uint32_t col)
{
    gf_fill(x + 1, y, 5, 2, col);
    gf_fill(x, y + 2, 7, 1, col);
    gf_fill(x + 2, y + 3, 3, 1, col);
    gf_fill(x + 3, y + 4, 1, 3, col);
}

#define GFX_SUG_MAX 6
#define GFX_SUG_Y0 (GFX_BODY_Y + 8)
#define GFX_SUG_H 22
struct gfx_sug { char url[BR_URL_MAX]; char title[BR_TITLE_MAX]; };

static int gfx_ci_sub(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    int nl = slen(needle);
    for (const char *p = hay; *p; p++) {
        int k = 0;
        while (k < nl && p[k]) {
            char a = p[k], b = needle[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            k++;
        }
        if (k == nl) return 1;
    }
    return 0;
}

static int gfx_sug_build(struct gfx_sug *out, int max)
{
    int n = 0;
    for (int pass = 0; pass < 2 && n < max; pass++) {
        int cnt = pass ? fav_n : recent_n;
        for (int i = 0; i < cnt && n < max; i++) {
            const char *u = pass ? favs[i] : recent_url[i];
            const char *t = pass ? fav_title[i] : recent_title[i];
            if (!u[0]) continue;
            if (addr[0] && !gfx_ci_sub(u, addr) && !gfx_ci_sub(t, addr)) continue;
            int dup = 0;
            for (int k = 0; k < n; k++) if (seq(out[k].url, u)) { dup = 1; break; }
            if (dup) continue;
            scopy(out[n].url, BR_URL_MAX, u);
            scopy(out[n].title, BR_TITLE_MAX, (t && t[0]) ? t : u);
            n++;
        }
    }
    return n;
}

static void gfx_tab_icon(int x, int y, const char *url, int active)
{
    const char *p = url;
    if (p[0] == 'h' && p[1] == 't' && p[2] == 't' && p[3] == 'p') {
        p += (p[4] == 's') ? 5 : 4;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
    }
    if (p[0] == 'w' && p[1] == 'w' && p[2] == 'w' && p[3] == '.') p += 4;
    int yt = 0, gg = 0, gh = 0;
    if (p[0] == 'y' && p[1] == 'o' && p[2] == 'u' && p[3] == 't') yt = 1;
    if (p[0] == 'g' && p[1] == 'o' && p[2] == 'o' && p[3] == 'g') gg = 1;
    if (p[0] == 'g' && p[1] == 'i' && p[2] == 't' && p[3] == 'h') gh = 1;
    uint32_t bg = 0x475569;
    if (yt) bg = 0xff0033;
    else if (gg) bg = 0x1a73e8;
    else if (gh) bg = 0x24292f;
    else if (url[0]) {
        unsigned h = 0;
        for (const char *q = p; *q && *q != '/'; q++) h = h * 31u + (unsigned char)*q;
        static const uint32_t pal[6] = { 0x0ea5e9, 0x16a34a, 0xd97706, 0x7c3aed, 0xdc2626, 0x0891b2 };
        bg = pal[h % 6];
    } else {
        bg = 0x64748b;
    }
    if (!active) {
        int r = (int)((bg >> 16) & 255), g = (int)((bg >> 8) & 255), b = (int)(bg & 255);
        bg = (uint32_t)(((r + 35) > 255 ? 255 : (r + 35)) << 16) |
             (uint32_t)(((g + 35) > 255 ? 255 : (g + 35)) << 8) |
             (uint32_t)((b + 35) > 255 ? 255 : (b + 35));
    }
    gf_rrect_fill(x, y, 10, 9, 2, bg);
    if (yt) {
        gf_fill(x + 4, y + 2, 2, 5, 0xffffff);
        gf_fill(x + 5, y + 2, 1, 5, 0xffffff);
        gf_fill(x + 3, y + 3, 1, 3, 0xffffff);
        gf_fill(x + 2, y + 4, 1, 1, 0xffffff);
    } else {
        gfx_icon_s(x + 1, y + 1, BI_PAGE, 8, 0xf8fafc);
    }
}

#define CH_TABS_H 26
#define CH_TOOL_Y 26
#define CH_TOOL_H 34
#define CH_FAV_Y 60
#define CH_FAV_H 18

static void gfx_draw_caption_btn(int x, int kind, int hot)
{
    if (hot) gf_rrect_fill(x, 2, 28, 22, 4, kind == 2 ? 0xc42b1c : 0x3a3a3a);
    uint32_t col = 0xe8e8e8;
    if (kind == 0) gf_fill(x + 9, 12, 10, 1, col);
    else if (kind == 1) gf_rrect_border(x + 9, 8, 10, 9, 1, 1, col);
    else {
        for (int k = 0; k < 10; k++) {
            gf_fill(x + 9 + k, 8 + k, 1, 1, col);
            gf_fill(x + 18 - k, 8 + k, 1, 1, col);
        }
    }
}

static void gfx_draw_chrome(void)
{
    /* Edge-style dark chrome: integrated tab strip (y 0..25), toolbar
     * (y 26..59), favourites bar (y 60..77). */
    gf_fill(0, 0, GFX_W, CH_TABS_H, 0x202020);
    gf_fill(0, CH_TOOL_Y, GFX_W, CH_TOOL_H, 0x2b2b2b);
    gf_fill(0, CH_FAV_Y, GFX_W, CH_FAV_H, 0x262626);
    gf_fill(0, CH_FAV_Y, GFX_W, 1, 0x3a3a3a);
    gf_fill(0, CH_FAV_Y + CH_FAV_H - 1, GFX_W, 1, 0x171717);

    int nx = 6;
    for (int t = 0; t < tab_count && t < BR_TAB_MAX; t++) {
        int x, w;
        tab_slot(t, &x, &w);
        nx = x + w;
        int active = t == tab_idx;
        if (active) {
            gf_rrect_fill(x, 4, w, 23, 8, 0x2b2b2b);
            gf_fill(x, 22, w, 5, 0x2b2b2b);
            gf_rrect_border(x, 4, w, 22, 8, 1, 0x3a3a3a);
            gf_fill(x + 2, 5, w - 4, 1, 0x2b2b2b);
        } else {
            gf_rrect_fill(x + 1, 6, w - 2, 18, 6, 0x272727);
            gf_rrect_fill(x + 3, 8, w - 6, 14, 4, 0x202020);
        }
        const char *tu = tab_url[t][0] ? tab_url[t] : (tab_saved[t] ? tab_store[t].url : "");
        if (tab_pinned[t]) {
            gfx_tab_icon(x + 8, 12, tu, active);
            if (tab_muted[t]) gf_fill(x + 22, 18, 2, 2, 0xf59e0b);
        } else {
            gfx_tab_icon(x + 10, 12, tu, active);
            const char *tt = gfx_tab_title(t);
            int tw = w - 44;
            gfx_text_clip(x + 23, 9, tt, 1, active ? 0xffffff : 0xb8b8b8,
                          tw < 24 ? 24 : tw);
            if (tab_muted[t]) gf_fill(x + w - 31, 14, 3, 6, 0xf59e0b);
            if (active) {
                int cx = x + w - 18;
                for (int k = 0; k < 5; k++) {
                    gf_fill(cx + k, 13 + k, 1, 1, 0xd0d0d0);
                    gf_fill(cx + 8 - k, 13 + k, 1, 1, 0xd0d0d0);
                }
                if (tab_loading[t]) {
                    int bw = w - 20;
                    gf_rrect_fill(x + 10, 24, bw, 2, 1, 0x3a3a3a);
                    gf_rrect_fill(x + 10, 24, bw / 3, 2, 1, 0x4cc2ff);
                }
            }
        }
        if (t + 1 < tab_count && tab_pinned[t] != tab_pinned[t + 1])
            gf_fill(x + w, 8, 1, 12, 0x3a3a3a);
    }
    /* "+" new tab button */
    if (tab_count < BR_TAB_MAX) {
        int px = nx + 5;
        if (px > 480) px = 480;
        gf_rrect_fill(px, 6, 22, 18, 5, 0x2c2c2c);
        gfx_icon_s(px + 6, 10, BI_PLUS, 9, 0xd8d8d8);
    }
    /* Edge window caption buttons at the right of the title/tab strip.
     * The right cluster slides left when the window is narrower than 612. */
    int chs = GFX_W - GFX_MAX_W;
    gfx_draw_caption_btn(520 + chs, 0, 0);
    gfx_draw_caption_btn(550 + chs, 1, 0);
    gfx_draw_caption_btn(580 + chs, 2, 0);

    /* Toolbar: back, forward, reload, home, omnibox, star, collections,
     * profile, three-dot menu. */
    {
        int ti = (tab_idx >= 0 && tab_idx < BR_TAB_MAX) ? tab_idx : 0;
        int can_back = hist_pos[ti] > 0;
        int can_fwd = hist_pos[ti] + 1 < hist_n[ti];
        uint32_t on = 0xe6e6e6, off = 0x5a5a5a;
        gfx_icon(5, 35, BI_BACK, can_back ? on : off);
        gfx_icon(31, 35, BI_FWD, can_fwd ? on : off);
        if (nav_loading) gfx_icon(57, 35, BI_STOP, 0xf87171);
        else gfx_icon(57, 35, BI_RELOAD, on);
        gfx_icon(83, 35, BI_HOME, on);
    }
    /* omnibox */
    {
        int editing = addr_edit && !ui_newtab;
        int omw = 350 + chs;
        if (omw < 100) omw = 100;
        gf_rrect_fill(114, 32, omw, 22, 11, editing ? 0x1f1f1f : 0x3b3b3b);
        gf_rrect_border(114, 32, omw, 22, 11, 1, editing ? 0x4cc2ff : 0x4a4a4a);
        gfx_icon(119, 35, current_secure ? BI_LOCK : BI_PAGE,
                 current_secure ? 0x9ae6b4 : 0xb0b0b0);
        gfx_icon(135, 35, BI_SEARCH, 0xb0b0b0);
        const char *u = addr;
        if (!addr[0] && current_url[0]) u = current_url;
        if (!u[0]) u = "";
        if (!u[0]) {
            const char *ph = "Rechercher ou entrer une adresse Web";
            gf_draw_text(155, 36, ph, slen(ph), 0, 0x9a9a9a, 0, 0, 0);
        } else if (editing) {
            int ul = slen(u), maxw = 292 + chs;
            int start = 0;
            while (start < ul && gf_text_w(u + start, ul - start, 1, 0) > maxw) start++;
            gf_draw_text(155, 35, u + start, ul - start, 1, 0xf5f5f5, 0, 0, 0);
            int cw = gf_text_w(u + start, ul - start, 1, 0);
            gf_fill(155 + cw + 1, 36, 1, 13, 0x4cc2ff);
        } else {
            gfx_text_clip(155, 35, u, 1, 0xf0f0f0, 292 + chs);
        }
    }
    gfx_icon(472 + chs, 35, BI_STAR, fav_bar ? 0xfbbf24 : 0xd0d0d0);
    gfx_icon(500 + chs, 35, BI_COLLECTIONS, ui_sidebar == 2 ? 0x4cc2ff : 0xd0d0d0);
    /* profile circle */
    gf_rrect_fill(524 + chs, 34, 18, 18, 9, 0x6b5bd2);
    gfx_icon(525 + chs, 35, BI_CONTACT, 0xffffff);
    /* three-dot menu */
    if (menu_open) gf_rrect_fill(556 + chs, 33, 40, 20, 6, 0x3f3f3f);
    gf_rrect_fill(567 + chs, 43, 4, 4, 2, menu_open ? 0xffffff : 0xd8d8d8);
    gf_rrect_fill(574 + chs, 43, 4, 4, 2, menu_open ? 0xffffff : 0xd8d8d8);
    gf_rrect_fill(581 + chs, 43, 4, 4, 2, menu_open ? 0xffffff : 0xd8d8d8);

    /* Favourites bar (always visible under the toolbar) */
    gf_fill(8, 64, 12, 10, 0x2f2f2f);
    gf_rrect_fill(10, 63, 9, 4, 1, 0xfbbf24);
    gf_rrect_fill(10, 67, 9, 5, 1, 0xfbbf24);
    gf_rrect_fill(12, 66, 5, 5, 1, 0x262626);
    if (fav_bar) {
        if (fav_n == 0) {
            gf_draw_text(28, 63, "Ajouter un favori (Ctrl+D)", 26, 0, 0x8a8a8a, 0, 0, 0);
        } else {
            for (int i = 0; i < fav_n && i < 5; i++) {
                int fx = 30 + i * 112;
                if (fx + 108 > GFX_W - 4) break;
                const char *tt = fav_title[i][0] ? fav_title[i] : favs[i];
                gf_rrect_fill(fx, 63, 106, 12, 4, 0x333333);
                gf_rrect_fill(fx + 4, 66, 6, 6, 1, 0x4cc2ff);
                gfx_text_clip(fx + 14, 62, tt, 0, 0xe0e0e0, 88);
            }
        }
    } else {
        gf_draw_text(28, 63, "Barre des favoris masquee", 25, 0, 0x7a7a7a, 0, 0, 0);
    }
}

/* --- internal pages / overlays ---------------------------------------- */
static void gfx_draw_downloads(void)
{
    gf_clip_set(0, GFX_BODY_Y, GFX_W, GFX_H);
    gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, 0xffffff);
    int list_y = GFX_BODY_Y;
    if (dl_busy) {
        /* Active transfer card: name, progress bar, percent/speed and two
         * buttons whose zones match dl_poll_cancel() (body y +26..+42). */
        gf_rrect_fill(6, GFX_BODY_Y + 2, GFX_W - 12, 40, 5, 0xeff6ff);
        gf_rrect_border(6, GFX_BODY_Y + 2, GFX_W - 12, 40, 5, 1, 0xbfdbfe);
        char tb[72];
        int tn = 0;
        const char *pre = "Téléchargement : ";
        for (int i = 0; pre[i]; i++) tb[tn++] = pre[i];
        for (int i = 0; dl_current_name[i] && i < 34 && tn < 68; i++) tb[tn++] = dl_current_name[i];
        tb[tn] = '\0';
        gf_draw_text(40, GFX_BODY_Y, tb, tn, 1, 0x1f2328, 1, 0, 0);
        int bx = 40, by = GFX_BODY_Y + 16, bw = 220, bh = 8;
        gf_rrect_fill(bx, by, bw, bh, 4, 0xdbeafe);
        int fill = dl_percent_now;
        if (fill < 0) fill = 0;
        if (fill > 100) fill = 100;
        int fw = bw * fill / 100;
        if (fw > 0) gf_rrect_fill(bx, by, fw < 3 ? 3 : fw, bh, 4, 0x2563eb);
        char sb[40];
        int sn = (int)app_dec(sb, 0, (unsigned long)dl_percent_now, (unsigned)sizeof sb);
        sb[sn++] = '%';
        sb[sn++] = ' ';
        if (dl_speed_now >= 1024UL) {
            sn = (int)app_dec(sb, (unsigned)sn, (unsigned long)(dl_speed_now / 1024UL), (unsigned)sizeof sb);
            const char *u = " Ko/s";
            for (int i = 0; u[i]; i++) sb[sn++] = u[i];
        } else {
            sn = (int)app_dec(sb, (unsigned)sn, (unsigned long)dl_speed_now, (unsigned)sizeof sb);
            const char *u = " o/s";
            for (int i = 0; u[i]; i++) sb[sn++] = u[i];
        }
        sb[sn] = '\0';
        gf_draw_text(bx + bw + 10, by - 1, sb, sn, 1, 0x1e3a8a, 1, 0, 0);
        if (dl_paused) gf_draw_text(bx + bw + 10, by + 7, "en pause", 8, 0, 0xb45309, 1, 0, 0);
        gf_rrect_fill(40, GFX_BODY_Y + 28, 62, 11, 4, dl_paused ? 0x16a34a : 0xf59e0b);
        const char *pl2 = dl_paused ? "REPRISE" : "PAUSE";
        int pl2w = (int)slen(pl2);
        gf_draw_text(40 + (62 - pl2w * 6) / 2, GFX_BODY_Y + 28, pl2, pl2w, 0, 0xffffff, 1, 0, 0);
        gf_rrect_fill(110, GFX_BODY_Y + 28, 64, 11, 4, 0xdc2626);
        gf_draw_text(110 + (64 - 7 * 6) / 2, GFX_BODY_Y + 28, "ANNULER", 7, 0, 0xffffff, 1, 0, 0);
        list_y = GFX_BODY_Y + 44;
        gf_fill(2, list_y - 1, GFX_W - 4, 1, 0xd0d7de);
    }
    if (dl_n == 0) {
        if (!dl_busy)
            gf_draw_text(14, GFX_BODY_Y + 8, "Aucun téléchargement", 20, 1, 0x6e7781, 0, 1, 0);
    }
    for (int i = 0; i < dl_n && i < 24; i++) {
        int y = list_y + i * 11;
        if (i == dl_sel) gf_fill(2, y, GFX_W - 4, 10, 0xeff6ff);
        else if (i & 1) gf_fill(2, y, GFX_W - 4, 10, 0xf8fafc);
        gf_rrect_fill(38, y + 1, 42, 9, 3, 0xe0e7ef);
        gf_draw_text(41, y - 1, "Ouvrir", 6, 0, 0x0969da, 0, 0, 0);
        char nb[48];
        int nn = 0;
        const char *nm = dl_name[i];
        for (int k = 0; nm[k] && k < 30; k++) nb[nn++] = nm[k];
        nb[nn] = '\0';
        gf_draw_text(86, y - 1, nb, nn, 1, 0x1f2328, 1, 0, 0);
        char sz[24]; int sn = 0;
        unsigned long v = dl_size[i];
        char d[20]; int dn = 0;
        if (v == 0) d[dn++] = '0';
        while (v > 0 && dn < 19) { d[dn++] = (char)('0' + v % 10); v /= 10; }
        while (dn > 0) sz[sn++] = d[--dn];
        sz[sn++] = ' '; sz[sn++] = 'o';
        gf_draw_text(280, y - 1, sz, sn, 0, 0x57606a, 0, 0, 0);
        if (dl_date[i][0]) gf_draw_text(340, y - 1, dl_date[i], slen(dl_date[i]), 0, 0x6e7781, 0, 0, 0);
        if (dl_failed[i]) gf_draw_text(474, y - 1, "Échec", (int)slen("Échec"), 0, 0xcf222e, 1, 0, 0);
        else if (dl_size[i] > 0) gf_draw_text(474, y - 1, "Terminé", (int)slen("Terminé"), 0, 0x1a7f37, 1, 0, 0);
        else gf_draw_text(474, y - 1, "Échec", (int)slen("Échec"), 0, 0xcf222e, 1, 0, 0);
        gf_rrect_fill(GFX_W - 66, y + 1, 60, 9, 3, 0xfde8e8);
        gf_draw_text(GFX_W - 61, y - 1, "Supprimer", 9, 0, 0xcf222e, 1, 0, 0);
    }
    gf_clip_set(0, 0, GFX_W, GFX_H);
}

static void gfx_draw_favorites(void)
{
    gf_clip_set(0, GFX_BODY_Y, GFX_W, GFX_H);
    gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, 0xffffff);
    gf_fill(0, GFX_BODY_Y, GFX_W, 11, 0xf6f8fa);
    gf_fill(0, GFX_BODY_Y + 10, GFX_W, 1, 0xd0d7de);
    gf_draw_text(8, GFX_BODY_Y - 2, "Favoris", 7, 0, 0x1f2328, 1, 0, 0);
    {
        char c[64]; int cn = 0;
        cn = (int)app(c, 0, " - ", (unsigned)sizeof c);
        cn = (int)app_dec(c, (unsigned)cn, (unsigned long)fav_n, (unsigned)sizeof c);
        cn = (int)app(c, (unsigned)cn, " lien(s)  -  clic: ouvrir, bouton Retirer: supprimer",
                      (unsigned)sizeof c);
        gf_draw_text(58, GFX_BODY_Y - 2, c, cn, 0, 0x57606a, 0, 0, 0);
    }
    if (fav_n == 0) {
        gf_draw_text(12, GFX_BODY_Y + 16, "Aucun favori - utilisez l'étoile pour ajouter une page.",
                     55, 1, 0x6e7781, 0, 1, 0);
    }
    for (int i = 0; i < fav_n && i < 24; i++) {
        int y = GFX_BODY_Y + 11 + i * 11;
        if (i & 1) gf_fill(2, y, GFX_W - 4, 10, 0xf8fafc);
        gf_rrect_fill(8, y + 1, 12, 9, 2, 0xe0e7ef);
        char num[4]; num[0] = (char)('1' + (i < 9 ? i : 8)); num[1] = '\0';
        gf_draw_text(11, y - 1, num, 1, 0, 0x0969da, 1, 0, 0);
        const char *tt = fav_title[i][0] ? fav_title[i] : favs[i];
        int tl = slen(tt);
        char tb[72];
        if (tl > 68) tl = 68;
        for (int k = 0; k < tl; k++) tb[k] = tt[k];
        tb[tl] = '\0';
        gf_draw_text(26, y - 1, tb, tl, 1, 0x0969da, 0, 0, 1);
        const char *u = favs[i];
        gfx_text_clip(330, y - 1, u, 0, 0x6e7781, 120);
        gf_rrect_fill(460, y + 1, 44, 9, 3, 0xfde8e8);
        gf_draw_text(465, y - 1, "Retirer", 7, 0, 0xcf222e, 1, 0, 0);
    }
    gf_clip_set(0, 0, GFX_W, GFX_H);
}

static void gfx_draw_find_box(void)
{
    if (!find_open) return;
    gf_clip_set(0, GFX_BODY_Y, GFX_W, GFX_H);
    gf_rrect_fill(360, GFX_BODY_Y + 6, 246, 22, 6, 0xffffff);
    gf_rrect_border(360, GFX_BODY_Y + 6, 246, 22, 6, 1, 0x0969da);
    char s[96]; int n = 0;
    const char *pre = "Rechercher : ";
    for (int i = 0; pre[i]; i++) s[n++] = pre[i];
    for (int i = 0; find_query[i] && n < 70; i++) s[n++] = find_query[i];
    s[n] = '\0';
    gf_draw_text(368, GFX_BODY_Y + 8, s, n, 1, 0x1f2328, 0, 0, 0);
    int cw = gf_text_w(s, n, 1, 0);
    gf_fill(368 + cw + 1, GFX_BODY_Y + 11, 1, 12, 0x0969da);
    if (find_count > 0) {
        /* Show the current match position (2/5), so Enter has a visible
         * effect even when two matches sit close together. */
        char r[24]; int rn = 0;
        rn = (int)app_dec(r, 0, (unsigned long)(find_idx + 1), sizeof r);
        r[rn++] = '/';
        rn = (int)app_dec(r, (unsigned long)rn, (unsigned long)find_count, (unsigned long)sizeof r);
        gf_draw_text(368 + cw + 12, GFX_BODY_Y + 8, r, rn, 0, 0x57606a, 0, 0, 0);
    }
    gf_clip_set(0, 0, GFX_W, GFX_H);
}

static void gfx_draw_scrollbar(void)
{
    if (!page_mode || fav_page || dl_open || g_page_h <= GFX_BODY_H) return;
    int track_h = GFX_BODY_H - 4;
    int x = GFX_W - 8;
    gf_rrect_fill(x, GFX_BODY_Y + 2, 6, track_h, 3, 0xe5e7eb);
    int max_scroll = g_page_h - GFX_BODY_H;
    int thumb = track_h * GFX_BODY_H / g_page_h;
    if (thumb < 26) thumb = 26;
    if (thumb > track_h) thumb = track_h;
    int sp = scroll * 11;
    if (sp > max_scroll) sp = max_scroll;
    if (sp < 0) sp = 0;
    int pos = max_scroll > 0 ? sp * (track_h - thumb) / max_scroll : 0;
    gf_rrect_fill(x, GFX_BODY_Y + 2 + pos, 6, thumb, 3, 0x94a3b8);
}

/* --- present ---------------------------------------------------------- */
static const char *gfx_home_css(void)
{
    return "html,body{background:#0f172a;color:#e2e8f0}"
           "body{padding-top:6px}"
           "h1{color:#f8fafc;text-align:center;font-size:28px;margin-top:12px;margin-bottom:6px}"
           "h2{color:#e2e8f0;font-size:17px;margin-top:14px;margin-bottom:6px}"
           "p{color:#94a3b8;text-align:center;margin-top:6px;margin-bottom:6px}"
           "a{color:#60a5fa;text-decoration:none}"
           "ul{padding-left:140px;margin-top:2px;margin-bottom:4px}"
           "li{color:#cbd5e1;margin-bottom:2px}";
}

/* lazy image loading budget */
static int g_img_loads;
static int g_img_last_len = -1;

static void gfx_build_if_needed(void)
{
    if (g_dry) return;
    if (!fav_page && page_mode && g_dirty) {
        g_extra_css = 0;
        g_site_kind = 0;
        g_body_shift = 0;
        if (gfx_site_detect()) {
            int pr = gfx_site_prepare();
            if (pr == 1) {
                g_site_kind = 1;
                g_built_len = (int)last_html_len;
                g_built_focus = field_focus;
                g_dirty = 0;
                return;
            }
            if (pr == 2) {
                g_site_kind = 2;
                gfx_rebuild();
                g_page_h += g_body_shift;
                if (g_built_len != g_img_last_len) {
                    g_img_last_len = g_built_len;
                    g_img_loads = 0;
                }
                return;
            }
        }
        if (seq(addr, "about:home") || (title[0] && seq(title, "Nouvel onglet")))
            g_extra_css = gfx_home_css();
        gfx_rebuild();
        if (g_built_len != g_img_last_len) {
            g_img_last_len = g_built_len;
            g_img_loads = 0;
        }
    }
}

static void gfx_draw_suggest(void)
{
    struct gfx_sug s[GFX_SUG_MAX];
    int n = gfx_sug_build(s, GFX_SUG_MAX);
    int x = ui_newtab ? 124 : 114;
    int w = ui_newtab ? 400 : 350;
    int y0 = ui_newtab ? 192 : 60;
    if (n == 0) return;
    int h = n * 24 + 6;
    int dark = gfx_theme_dark();
    uint32_t s_bg = dark ? 0x2d2d2d : 0xffffff;
    uint32_t s_bd = dark ? 0x4a4a4a : 0xcfcfcf;
    uint32_t s_sel = dark ? 0x3d3d3d : 0xe8f1fb;
    uint32_t s_ink = dark ? 0xe0e0e0 : 0x1a1a1a;
    uint32_t s_dim = dark ? 0x8a8a8a : 0x5a5a5a;
    uint32_t s_acc = dark ? 0x9ad8ff : 0x0f6cbd;
    gf_rrect_fill(x + 3, y0 + 4, w, h, 8, dark ? 0x0b0b0b : 0xc9ced4);
    gf_rrect_fill(x, y0, w, h, 8, s_bg);
    gf_rrect_border(x, y0, w, h, 8, 1, s_bd);
    for (int i = 0; i < n; i++) {
        int ry = y0 + 3 + i * 24;
        if (i == 0) gf_rrect_fill(x + 4, ry, w - 8, 23, 5, s_sel);
        gfx_icon_s(x + 10, ry + 7, BI_PAGE, 9, i == 0 ? s_acc : s_dim);
        gfx_text_clip(x + 26, ry + 5, s[i].title, 1, i == 0 ? (dark ? 0xffffff : 0x0f3d66) : s_ink, 180);
        gfx_text_clip(x + 210, ry + 6, s[i].url, 0, i == 0 ? s_acc : s_dim, w - 220);
    }
    gf_clip_set(0, 0, GFX_W, GFX_H);
}

static int gfx_sug_click(int x, int y)
{
    struct gfx_sug s[GFX_SUG_MAX];
    int n = gfx_sug_build(s, GFX_SUG_MAX);
    int bx = ui_newtab ? 124 : 114;
    int bw = ui_newtab ? 400 : 350;
    int y0 = ui_newtab ? 192 : 60;
    if (x < bx || x >= bx + bw || y < y0 + 3) return 0;
    int idx = (y - (y0 + 3)) / 24;
    if (idx < 0 || idx >= n) return 0;
    char u[BR_URL_MAX];
    scopy(u, sizeof u, s[idx].url);
    addr_edit = 0;
    page_mode = 1;
    dl_open = 0;
    ui_newtab = 0;
    scopy(addr, sizeof addr, u);
    addr_len = slen(addr);
    say_url("browser: suggestion click ", u);
    fetch_url(u, 0);
    return 1;
}

#define GFX_MENU_W 206
#define GFX_MENU_X (GFX_W - GFX_MENU_W - 6)
#define GFX_MENU_Y 56
#define GFX_MENU_ROW 21
#define GFX_MENU_GAP 5
#define GFX_MENU_N 7
#define GFX_MENU_SEP1 1     /* separator after row 0 */
#define GFX_MENU_SEP2 5     /* separator after row 4 */
#define GFX_MENU_H (GFX_MENU_N * GFX_MENU_ROW + 8 + 2 * GFX_MENU_GAP)
static const char *const gfx_menu_label[GFX_MENU_N] = {
    "Nouvel onglet", "Favoris", "Historique", "Téléchargements",
    "Cookies", "Zoom", "Plus d'outils"
};
static const char *const gfx_menu_key[GFX_MENU_N] = {
    "Ctrl+T", "", "", "Ctrl+J", "", "", ""
};
static const char *const gfx_menu_symbol[GFX_MENU_N] = {
    "+", "*", "H", "D", "C", "", ""
};
static const char *const gfx_sub_label[2][3] = {
    { "Zoom +", "Zoom -", "Zoom 100%" },
    { "Mode lecture", "Plein écran", "À propos de WindClone" }
};
static const char *const gfx_sub_key[2][3] = {
    { "Ctrl++", "Ctrl+-", "Ctrl+0" },
    { "F9", "F11", "" }
};

static int gfx_menu_row_y(int i)
{
    int y = GFX_MENU_Y + 4 + i * GFX_MENU_ROW;
    if (i > 0) y += GFX_MENU_GAP;
    if (i > 4) y += GFX_MENU_GAP;
    return y;
}

static void menu_toggle(void)
{
    popup_open = 0;
    ui_submenu = -1;
    menu_open = !menu_open;
    log_str(menu_open ? "browser: menu open" : "browser: menu close", "");
    render_screen();
}

static void gfx_draw_submenu(void)
{
    if (ui_submenu < 0) return;
    int n = 3;
    int w = 170, h = n * GFX_MENU_ROW + 8;
    int x = GFX_MENU_X - w - 2;
    int y = gfx_menu_row_y(ui_submenu == 0 ? 5 : 6);
    if (y + h > GFX_H - 4) y = GFX_H - 4 - h;
    int dark = gfx_theme_dark();
    uint32_t mbg = dark ? 0x2d2d2d : 0xffffff;
    uint32_t mbd = dark ? 0x4a4a4a : 0xcfcfcf;
    uint32_t mink = dark ? 0xf0f0f0 : 0x1a1a1a;
    uint32_t mdim = dark ? 0x9a9a9a : 0x5a5a5a;
    gf_rrect_fill(x + 3, y + 4, w, h, 8, dark ? 0x0b0b0b : 0xc9ced4);
    gf_rrect_fill(x, y, w, h, 8, mbg);
    gf_rrect_border(x, y, w, h, 8, 1, mbd);
    for (int i = 0; i < n; i++) {
        int ry = y + 4 + i * GFX_MENU_ROW;
        const char *lab = gfx_sub_label[ui_submenu][i];
        gf_draw_text(x + 12, ry + 5, lab, slen(lab), 1, mink, 0, 0, 0);
        const char *k = gfx_sub_key[ui_submenu][i];
        if (k[0]) {
            int kw = gf_text_w(k, slen(k), 0, 0);
            gf_draw_text(x + w - 10 - kw, ry + 5, k, slen(k), 0, mdim, 0, 0, 0);
        }
    }
}

static void gfx_draw_menu(void)
{
    gf_clip_reset();
    int x = GFX_MENU_X, y = GFX_MENU_Y, w = GFX_MENU_W, h = GFX_MENU_H;
    int dark = gfx_theme_dark();
    uint32_t mbg = dark ? 0x2b2b2b : 0xffffff;
    uint32_t mbd = dark ? 0x4a4a4a : 0xcfcfcf;
    uint32_t mink = dark ? 0xf0f0f0 : 0x1a1a1a;
    uint32_t mdim = dark ? 0x9a9a9a : 0x5a5a5a;
    uint32_t macc = dark ? 0x9ad8ff : 0x0f6cbd;
    uint32_t mwarn = dark ? 0xfbbf24 : 0xb45309;
    uint32_t msymbg = dark ? 0x3a3a3a : 0xedf1f5;
    uint32_t msym = dark ? 0xd0d0d0 : 0x333333;
    uint32_t msep = dark ? 0x3f3f3f : 0xe5e5e5;
    gf_rrect_fill(x + 3, y + 4, w, h, 8, dark ? 0x0b0b0b : 0xc9ced4);
    gf_rrect_fill(x, y, w, h, 8, mbg);
    gf_rrect_border(x, y, w, h, 8, 1, mbd);
    for (int i = 0; i < GFX_MENU_N; i++) {
        int ry = gfx_menu_row_y(i);
        const char *label = gfx_menu_label[i];
        int col = mink;
        if (i == 1 && fav_page) col = macc;
        if (i == 4 && cookie_site[0] && cookie_blocked(cookie_site)) col = mwarn;
        if (i == 5 || i == 6) col = ui_submenu >= 0 ? macc : mink;
        gf_rrect_fill(x + 12, ry + 4, 14, 14, 4, msymbg);
        gf_draw_text(x + 16, ry + 5, gfx_menu_symbol[i], 1, 0, msym, 1, 0, 0);
        gf_draw_text(x + 34, ry + 5, label, slen(label), 1, col, 0, 0, 0);
        const char *k = gfx_menu_key[i];
        if (k[0]) {
            int kw = gf_text_w(k, slen(k), 0, 0);
            gf_draw_text(x + w - 12 - kw, ry + 5, k, slen(k), 0, mdim, 0, 0, 0);
        } else if (i == 5 || i == 6) {
            const char *arrow = ">";
            gf_draw_text(x + w - 18, ry + 5, arrow, 1, 0, mdim, 0, 0, 0);
        }
        if (i == 0 || i == 4) {
            int sy = ry + GFX_MENU_ROW - 1;
            gf_fill(x + 10, sy, w - 20, 1, msep);
        }
    }
    gfx_draw_submenu();
}

static int gfx_submenu_click(int x, int y)
{
    if (ui_submenu < 0) return 0;
    int n = 3;
    int w = 170, h = n * GFX_MENU_ROW + 8;
    int sx = GFX_MENU_X - w - 2;
    int sy = gfx_menu_row_y(ui_submenu == 0 ? 5 : 6);
    if (sy + h > GFX_H - 4) sy = GFX_H - 4 - h;
    int idx = -1;
    if (x >= sx && x < sx + w && y >= sy + 4 && y < sy + 4 + n * GFX_MENU_ROW)
        idx = (y - (sy + 4)) / GFX_MENU_ROW;
    if (idx < 0) return 0;
    /* keep menu_open so another entry can be picked; close after action */
    {
        char lb[80];
        unsigned m = wc_app_str(lb, 0, "browser: menu sub click ");
        m = wc_app_dec(lb, m, (unsigned long)(ui_submenu * 10 + idx + 1));
        lb[m++] = '\n';
        wc_write(STDOUT_FILENO, lb, m);
    }
    int which = ui_submenu;
    ui_submenu = -1;
    menu_open = 0;
    if (which == 0) {
        if (idx == 0) zoom_step(1);
        else if (idx == 1) zoom_step(-1);
        else zoom_step(0);
    } else {
        if (idx == 0) reader_toggle();
        else if (idx == 1) fullscreen_toggle();
        else version_page();
    }
    render_screen();
    return 1;
}

static int gfx_menu_click(int x, int y)
{
    if (!menu_open) return 0;
    if (ui_submenu >= 0) {
        if (gfx_submenu_click(x, y)) return 1;
        /* click outside the submenu: only close the submenu when outside the
         * main panel too, otherwise let the main row handler run */
        int inside = (x >= GFX_MENU_X && x < GFX_MENU_X + GFX_MENU_W &&
                      y >= GFX_MENU_Y + 4 && y < GFX_MENU_Y + 6 + GFX_MENU_H - 8);
        if (!inside) { ui_submenu = -1; }
    }
    int idx = -1;
    if (x >= GFX_MENU_X && x < GFX_MENU_X + GFX_MENU_W) {
        for (int i = 0; i < GFX_MENU_N; i++) {
            int ry = gfx_menu_row_y(i);
            if (y >= ry && y < ry + GFX_MENU_ROW) { idx = i; break; }
        }
    }
    if (idx == 5 || idx == 6) {
        ui_submenu = idx == 5 ? 0 : 1;
        log_str("browser: menu submenu open", "");
        render_screen();
        return 1;
    }
    menu_open = 0;
    if (idx < 0) {
        ui_submenu = -1;
        log_str("browser: menu close", "");
        render_screen();
        return 1;
    }
    {
        char lb[64];
        unsigned n = app(lb, 0, "browser: menu click ", sizeof lb);
        n = app_dec(lb, n, (unsigned long)(idx + 1), sizeof lb);
        lb[n++] = '\n';
        wc_write(STDOUT_FILENO, lb, n);
    }
    if (idx == 0) tab_new();
    else if (idx == 1) fav_page_open();
    else if (idx == 2) history_page();
    else if (idx == 3) dl_toggle();
    else if (idx == 4) cookie_page();
    render_screen();
    return 1;
}

#define POPUP_W 196
#define POPUP_ROW 18
static int popup_sel = -1;   /* ligne survolee ou choisie au clavier */
static int popup_hover_x = -1, popup_hover_y = -1;
static int gfx_popup_rows(void) { return popup_kind == 1 ? 5 : (popup_kind == 3 ? 5 : 3); }
static int gfx_popup_height(void) { return gfx_popup_rows() * POPUP_ROW + 8; }
static const char *gfx_popup_name(void)
{
    return popup_kind == 1 ? "tab" : "address";
}
static int gfx_popup_sep_after(int i)
{
    if (popup_kind == 1) return i == 0 || i == 3;
    if (popup_kind == 3) return i == 2;
    return i == 0;
}

static const char *gfx_popup_label(int i)
{
    if (popup_kind == 1) {
        static const char *const tab_labels[5] = {
            "Nouvel onglet", "Couper le son", "Épingler l'onglet",
            "Fermer les autres onglets", "Fermer l'onglet"
        };
        if (i == 1) return tab_muted[popup_tab] ? "Rétablir le son" : "Couper le son";
        if (i == 2) return tab_pinned[popup_tab] ? "Désépingler l'onglet" : "Épingler l'onglet";
        return tab_labels[i];
    }
    if (popup_kind == 3) {
        static const char *const page_labels[5] = {
            "Précédent", "Suivant", "Actualiser", "Enregistrer la page", "Cookies du site"
        };
        return page_labels[i];
    }
    static const char *const addr_labels[3] = {
        "Coller et aller", "Copier l'adresse", "Effacer l'adresse"
    };
    return addr_labels[i];
}

static void gfx_popup_open(int kind, int tab, int x, int y)
{
    popup_open = 1;
    popup_kind = kind;
    popup_tab = tab;
    popup_x = x;
    popup_y = y;
    popup_sel = -1;
    popup_hover_x = -1; popup_hover_y = -1;
    if (popup_x + POPUP_W > GFX_W - 2) popup_x = GFX_W - 2 - POPUP_W;
    if (popup_y + gfx_popup_height() > GFX_H - 2) popup_y = GFX_H - 2 - gfx_popup_height();
    if (popup_x < 2) popup_x = 2;
    if (popup_y < 2) popup_y = 2;
}

static void gfx_draw_popup(void)
{
    gf_clip_reset();
    int dark = gfx_theme_dark();
    int x = popup_x, y = popup_y, w = POPUP_W, h = gfx_popup_height();
    uint32_t pbg = dark ? 0x232a36 : 0xffffff;
    uint32_t pbd = dark ? 0x4b5568 : 0xcfcfcf;
    uint32_t psel = dark ? 0x35506b : 0xe8f1fb;
    uint32_t pink = dark ? CH_TEXT : 0x1a1a1a;
    uint32_t psep = dark ? 0x3f4a5c : 0xe5e5e5;
    gf_rrect_fill(x + 3, y + 4, w, h, 8, dark ? 0x0b0f16 : 0xc9ced4);
    gf_rrect_fill(x, y, w, h, 8, pbg);
    gf_rrect_border(x, y, w, h, 8, 1, pbd);
    int n = gfx_popup_rows();
    for (int i = 0; i < n; i++) {
        int ry = y + 4 + i * POPUP_ROW;
        const char *label = gfx_popup_label(i);
        int on = (i == popup_sel);
        if (on)
            gf_rrect_fill(x + 4, ry, w - 8, POPUP_ROW - 2, 4, psel);
        gf_draw_text(x + 12, ry + 4, label, slen(label), 1,
                     on ? (dark ? 0xffffff : 0x0f3d66) : pink, 0, 0, 0);
        if (i + 1 < n && gfx_popup_sep_after(i))
            gf_fill(x + 10, ry + POPUP_ROW - 1, w - 20, 1, psep);
    }
}

static void gfx_popup_hover(int x, int y)
{
    if (!popup_open) return;
    if (x == popup_hover_x && y == popup_hover_y) return;
    popup_hover_x = x; popup_hover_y = y;
    int n = gfx_popup_rows();
    int idx = -1;
    if (x >= popup_x && x < popup_x + POPUP_W &&
        y >= popup_y + 4 && y < popup_y + 4 + n * POPUP_ROW)
        idx = (y - (popup_y + 4)) / POPUP_ROW;
    if (idx == popup_sel) return;
    popup_sel = idx;
    if (idx >= 0) {
        char msg[64];
        unsigned k = wc_app_str(msg, 0, "browser: ");
        k = wc_app_str(msg, k, gfx_popup_name());
        k = wc_app_str(msg, k, " menu hover ");
        k = wc_app_dec(msg, k, (unsigned long)(idx + 1));
        msg[k++] = '\n';
        wc_write(STDOUT_FILENO, msg, k);
    }
    render_screen();
}

static void gfx_popup_move(int delta)
{
    if (!popup_open) return;
    int n = gfx_popup_rows();
    if (popup_sel < 0) popup_sel = delta > 0 ? 0 : n - 1;
    else popup_sel = (popup_sel + delta + n) % n;
    char msg[72];
    unsigned k = wc_app_str(msg, 0, "browser: ");
    k = wc_app_str(msg, k, gfx_popup_name());
    k = wc_app_str(msg, k, " menu key ");
    k = wc_app_dec(msg, k, (unsigned long)(popup_sel + 1));
    msg[k++] = '\n';
    wc_write(STDOUT_FILENO, msg, k);
    render_screen();
}

static int gfx_popup_activate(int idx)
{
    if (!popup_open) return 0;
    int n = gfx_popup_rows();
    int kind = popup_kind;
    int t = popup_tab;
    popup_open = 0;
    popup_sel = -1;
    if (idx < 0 || idx >= n) {
        log_str(kind == 1 ? "browser: tab menu close" : (kind == 3 ? "browser: page menu close" : "browser: address menu close"), "");
        render_screen();
        return 1;
    }
    {
        char lb[80];
        unsigned m = wc_app_str(lb, 0, kind == 1 ? "browser: tab menu action " : "browser: address menu action ");
        m = wc_app_dec(lb, m, (unsigned long)(idx + 1));
        lb[m++] = '\n';
        wc_write(STDOUT_FILENO, lb, m);
    }
    if (kind == 3) {
        if (idx == 0) hist_back();
        else if (idx == 1) hist_forward();
        else if (idx == 2) browser_reload();
        else if (idx == 3) {
            const char *u = current_url[0] ? current_url : addr;
            if (u[0]) {
                save_fetched_to_dir(u, "/Telechargements/", 1);
                say_url("browser: page save ", u);
            }
        } else if (idx == 4) cookie_page();
        render_screen();
        return 1;
    }
    if (kind == 1) {
        if (idx == 0) {
            tab_new();
        } else if (idx == 1) {
            toggle_tab_mute(t);
        } else if (idx == 2) {
            tab_pin_toggle(t);
        } else if (idx == 3) {
            int target = t;
            while (tab_count > 1) {
                int other = target == 0 ? 1 : 0;
                if (other < target) target--;
                tab_close_at(other);
            }
            if (target >= 0 && target < tab_count && tab_idx != target) tab_switch(target);
        } else if (idx == 4) {
            if (t == tab_idx) tab_close();
            else tab_close_at(t);
        }
    } else {
        if (idx == 0) {
            char buf[BR_URL_MAX];
            long got = wc_clipboard_get(buf, sizeof buf - 1);
            if (got > 0) {
                int len = 0;
                for (long i = 0; i < got && len < BR_URL_MAX - 1; i++) {
                    if (buf[i] == '\n' || buf[i] == '\r') break;
                    buf[len++] = buf[i];
                }
                buf[len] = '\0';
                if (len > 0) {
                    scopy(addr, sizeof addr, buf);
                    addr_len = len;
                    addr_edit = 1;
                    page_mode = 0;
                    log_str("browser: address menu paste", addr);
                    fetch_url(addr, 0);
                }
            } else {
                log_str("browser: address menu paste empty", "");
            }
        } else if (idx == 1) {
            wc_clipboard_set(addr, (unsigned long)slen(addr));
            log_str("browser: address menu copy", addr);
        } else if (idx == 2) {
            addr_len = 0;
            addr[0] = '\0';
            addr_edit = 1;
            page_mode = 0;
            scopy(status, sizeof status, "MODE ADRESSE - NOUVELLE URL");
            log_str("browser: address menu clear", "");
        }
    }
    render_screen();
    return 1;
}

static int gfx_popup_click(int x, int y)
{
    if (!popup_open) return 0;
    int n = gfx_popup_rows();
    int idx = -1;
    if (x >= popup_x && x < popup_x + POPUP_W &&
        y >= popup_y + 4 && y < popup_y + 4 + n * POPUP_ROW)
        idx = (y - (popup_y + 4)) / POPUP_ROW;
    return gfx_popup_activate(idx);
}

static void gfx_popup_key_activate(void)
{
    if (!popup_open) return;
    int idx = popup_sel < 0 ? 0 : popup_sel;
    gfx_popup_activate(idx);
}

/* --- Edge sidebar, new-tab page and theme ------------------------------ */
static int gfx_theme_dark(void)
{
    static int loaded, val;
    if (loaded) return val;
    loaded = 1;
    val = 0;                     /* clair par defaut, comme le bureau */
    long fd = wc_open("/settings.ini");
    if (fd < 0) return val;
    char b[512];
    long n = wc_read(fd, b, sizeof b - 1);
    wc_close(fd);
    if (n <= 0) return val;
    b[n] = '\0';
    for (long i = 0; i + 7 < n; i++) {
        if ((i == 0 || b[i - 1] == '\n') && seq(b + i, "theme=1")) { val = 1; break; }
        if ((i == 0 || b[i - 1] == '\n') && seq(b + i, "theme=0")) { val = 0; break; }
    }
    return val;
}

static int gfx_sidebar_dl_rows;   /* drives the click mapping for downloads */

static void gfx_draw_sidebar(void)
{
    /* Icon rail on the left edge of the page area: Rechercher, Collections,
     * Historique, Telechargements. A panel opens to the right of the rail,
     * over the page, so the page itself is neither reloaded nor reflowed. */
    int y0 = GFX_BODY_Y;
    gf_fill(0, y0, 34, GFX_BODY_H, 0x262626);
    gf_fill(34, y0, 1, GFX_BODY_H, 0x3a3a3a);
    static const char *const tips[4] = { "Rechercher", "Collections", "Historique", "Telechargements" };
    (void)tips;
    for (int i = 0; i < 4; i++) {
        int iy = y0 + 8 + i * 34;
        int on = ui_sidebar == i + 1;
        if (on) gf_rrect_fill(3, iy, 28, 28, 6, 0x3d3d3d);
        if (on) gf_fill(0, iy + 6, 2, 16, 0x4cc2ff);
        uint32_t col = on ? 0xffffff : 0xc8c8c8;
        if (i == 0) gfx_icon(9, iy + 6, BI_SEARCH, col);
        else if (i == 1) gfx_icon(9, iy + 6, BI_COLLECTIONS, col);
        else if (i == 2) gfx_icon(9, iy + 6, BI_HISTORY, col);
        else gfx_icon(9, iy + 6, BI_DOWNLOAD, col);
    }
    if (!ui_sidebar) return;
    int px = 35, pw = 214;
    int dark = gfx_theme_dark();
    uint32_t bg = dark ? 0x252525 : 0xffffff;
    uint32_t ink = dark ? 0xf0f0f0 : 0x1a1a1a;
    uint32_t dim = dark ? 0x9a9a9a : 0x5a5a5a;
    gf_fill(px, y0, pw, GFX_BODY_H, bg);
    gf_fill(px + pw - 1, y0, 1, GFX_BODY_H, 0x4a4a4a);
    gfx_draw_caption_btn(px + pw - 28, 2, 0);
    const char *title = ui_sidebar == 1 ? "Rechercher" :
                        ui_sidebar == 2 ? "Collections" :
                        ui_sidebar == 3 ? "Historique" : "Téléchargements";
    gf_draw_text(px + 12, y0 + 10, title, slen(title), 1, ink, 1, 0, 0);
    int ly = y0 + 46;
    if (ui_sidebar == 1) {
        gf_rrect_fill(px + 10, ly, pw - 20, 26, 8, dark ? 0x3b3b3b : 0xf0f0f0);
        gfx_icon_s(px + 17, ly + 7, BI_SEARCH, 12, dim);
        const char *h = "Rechercher dans la barre";
        gf_draw_text(px + 32, ly + 8, h, slen(h), 0, dim, 0, 0, 0);
        gf_draw_text(px + 12, ly + 38, "Tapez Ctrl+L puis votre recherche.", 34, 1, dim, 0, 0, 0);
        char line[80];
        for (int i = 0; i < recent_n && i < 6; i++) {
            int ry = ly + 66 + i * 22;
            int n = 0;
            for (int q = 0; q < 14 && recent_title[i][q]; q++) line[n++] = recent_title[i][q];
            if (n == 0) { const char *u = recent_url[i]; for (int q = 0; u[q] && q < 14; q++) line[n++] = u[q]; }
            line[n] = 0;
            gf_draw_text(px + 12, ry, line, n, 1, ink, 0, 1, 0);
        }
    } else if (ui_sidebar == 2) {
        if (fav_n == 0) gf_draw_text(px + 12, ly, "Aucun favori - Ctrl+D", 21, 1, dim, 0, 1, 0);
        for (int i = 0; i < fav_n && i < 8; i++) {
            int ry = ly + i * 24;
            gf_rrect_fill(px + 8, ry, 18, 18, 5, 0x4cc2ff);
            const char *tt = fav_title[i][0] ? fav_title[i] : favs[i];
            gfx_text_clip(px + 32, ry + 1, tt, 1, ink, pw - 42);
        }
    } else if (ui_sidebar == 3) {
        if (recent_n == 0) gf_draw_text(px + 12, ly, "Historique vide", 15, 1, dim, 0, 1, 0);
        for (int i = 0; i < recent_n && i < 9; i++) {
            int ry = ly + i * 24;
            gfx_icon_s(px + 10, ry + 4, BI_HISTORY, 9, dim);
            const char *tt = recent_title[i][0] ? recent_title[i] : recent_url[i];
            gfx_text_clip(px + 26, ry + 1, tt, 1, ink, pw - 36);
        }
    } else {
        gfx_sidebar_dl_rows = dl_n;
        if (dl_n == 0) gf_draw_text(px + 12, ly, "Aucun telechargement", 20, 1, dim, 0, 1, 0);
        for (int i = 0; i < dl_n && i < 9; i++) {
            int ry = ly + i * 24;
            gfx_icon_s(px + 10, ry + 4, BI_DOWNLOAD, 9, dim);
            gfx_text_clip(px + 26, ry + 1, dl_name[i], 1, ink, pw - 36);
            char sb[24]; int sn = 0;
            unsigned long v = dl_size[i];
            char d[16]; int dn = 0;
            if (v == 0) d[dn++] = '0';
            while (v > 0 && dn < 15) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) sb[sn++] = d[--dn];
            sb[sn++] = ' '; sb[sn++] = 'o'; sb[sn] = 0;
            gf_draw_text(px + 12, ry + 12, sb, sn, 0, dim, 0, 0, 0);
        }
    }
}

static int gfx_sidebar_click(int x, int y)
{
    int y0 = GFX_BODY_Y;
    if (y < y0 || y >= GFX_H) return 0;
    if (x < 34) {
        int i = (y - (y0 + 8)) / 34;
        if (i < 0 || i > 3) return 1;
        int which = i + 1;
        if (ui_sidebar == which) {
            ui_sidebar = 0;
            log_str("browser: sidebar close", "");
        } else {
            ui_sidebar = which;
            char lb[64];
            unsigned n = wc_app_str(lb, 0, "browser: sidebar open ");
            n = wc_app_dec(lb, n, (unsigned long)which);
            lb[n++] = '\n';
            wc_write(STDOUT_FILENO, lb, n);
        }
        render_screen();
        return 1;
    }
    if (!ui_sidebar) return 0;
    int px = 35, pw = 214;
    if (x >= px + pw - 30 && x < px + pw && y >= y0 && y < y0 + 32) {
        ui_sidebar = 0;
        log_str("browser: sidebar close", "");
        render_screen();
        return 1;
    }
    if (x < px || x >= px + pw) return 0;
    int ly = y0 + 46;
    if (ui_sidebar == 2) {
        int idx = (y - ly) / 24;
        if (idx >= 0 && idx < fav_n && idx < 8) {
            char u[BR_URL_MAX];
            scopy(u, sizeof u, favs[idx]);
            ui_sidebar = 0;
            say_url("browser: favorites page click ", u);
            fetch_url(u, 0);
        }
    } else if (ui_sidebar == 3) {
        int idx = (y - ly) / 24;
        if (idx >= 0 && idx < recent_n && idx < 9) {
            char u[BR_URL_MAX];
            scopy(u, sizeof u, recent_url[idx]);
            ui_sidebar = 0;
            fetch_url(u, 0);
        }
    } else if (ui_sidebar == 4) {
        int idx = (y - ly) / 24;
        if (idx >= 0 && idx < dl_n && idx < 9) {
            ui_sidebar = 0;
            dl_sel = idx;
            dl_open_entry(idx);
        }
    } else if (ui_sidebar == 1) {
        ui_sidebar = 0;
        addr_edit = 1;
        page_mode = 0;
        addr_len = 0;
        addr[0] = '\0';
        log_str("browser: address click", "");
        render_screen();
    }
    return 1;
}

struct gfx_nt_item { const char *url; const char *title; };
static struct gfx_nt_item gfx_nt_items[8];
static int gfx_nt_n;

static int gfx_nt_build(void)
{
    int n = 0;
    for (int pass = 0; pass < 2 && n < 8; pass++) {
        int cnt = pass ? recent_n : fav_n;
        for (int i = 0; i < cnt && n < 8; i++) {
            const char *u = pass ? recent_url[i] : favs[i];
            const char *t = pass ? recent_title[i] : fav_title[i];
            if (!u[0]) continue;
            int dup = 0;
            for (int k = 0; k < n; k++) if (seq(gfx_nt_items[k].url, u)) { dup = 1; break; }
            if (dup) continue;
            gfx_nt_items[n].url = u;
            gfx_nt_items[n].title = (t && t[0]) ? t : u;
            n++;
        }
    }
    gfx_nt_n = n;
    return n;
}

static void gfx_draw_newtab(void)
{
    static int last_theme = -1;
    int dark = gfx_theme_dark();
    if (dark != last_theme) {
        last_theme = dark;
        log_str(dark ? "browser: newtab theme dark" : "browser: newtab theme light", "");
    }
    int y0 = GFX_BODY_Y;
    uint32_t bg = dark ? 0x1f1f1f : 0xf3f3f3;
    uint32_t card = dark ? 0x2d2d2d : 0xffffff;
    uint32_t border = dark ? 0x3d3d3d : 0xd6d6d6;
    uint32_t ink = dark ? 0xf2f2f2 : 0x1a1a1a;
    uint32_t dim = dark ? 0x9c9c9c : 0x5a5a5a;
    gf_fill(0, y0, GFX_W, GFX_BODY_H, bg);
    /* Edge-style gradient banner */
    if (dark) gf_grad_fill(0, y0, GFX_W, 62, 0, 0x0b3d66, 0x1f6f9c, 135);
    else gf_grad_fill(0, y0, GFX_W, 62, 0, 0x0f6cbd, 0x3aa0d8, 135);
    gf_draw_text(48, y0 + 14, "Nouvel onglet", 13, 2, 0xffffff, 1, 0, 0);
    gf_draw_text(48, y0 + 36, "WindClone Edge", 14, 0, 0xdcefff, 0, 0, 0);
    /* Big centred search field */
    int sx = 124, sy = y0 + 78, sw = 400, sh = 32;
    int focus = addr_edit && addr[0];
    gf_rrect_fill(sx + 2, sy + 3, sw, sh, 16, dark ? 0x141414 : 0xd0d6dd);
    gf_rrect_fill(sx, sy, sw, sh, 16, dark ? 0x2d2d2d : 0xffffff);
    gf_rrect_border(sx, sy, sw, sh, 16, 1, focus ? 0x0f6cbd : border);
    gfx_icon(sx + 10, sy + 8, BI_SEARCH, dim);
    if (addr[0]) {
        gfx_text_clip(sx + 28, sy + 8, addr, 1, ink, sw - 44);
        int tw = gf_text_w(addr, slen(addr), 1, 0);
        if (tw < sw - 48) gf_fill(sx + 28 + tw + 1, sy + 8, 1, 15, 0x0f6cbd);
    } else {
        const char *ph = "Rechercher sur le Web";
        gf_draw_text(sx + 28, sy + 8, ph, slen(ph), 1, dim, 0, 0, 0);
    }
    /* Shortcut grid with vignettes (4 x 2) */
    int n = gfx_nt_build();
    int gx = 129, gy = y0 + 124, tw = 88, th = 64, gap = 12;
    static const char *const def_t[8] = {
        "Ajouter un favori", "Actualites", "Meteo", "Sports",
        "Jeux", "Courrier", "Cartes", "Traduction"
    };
    static const uint32_t pal[8] = {
        0x2563eb, 0x0f766e, 0x7c3aed, 0xb45309,
        0xbe123c, 0x0369a1, 0x4d7c0f, 0x6d28d9
    };
    for (int i = 0; i < 8; i++) {
        int cx = gx + (i % 4) * (tw + gap);
        int cy = gy + (i / 4) * (th + 10);
        gf_rrect_fill(cx + 1, cy + 2, tw, th, 8, dark ? 0x151515 : 0xdfe3e8);
        gf_rrect_fill(cx, cy, tw, th, 8, card);
        gf_rrect_border(cx, cy, tw, th, 8, 1, border);
        if (i < n) {
            const char *tt = gfx_nt_items[i].title;
            unsigned h = 2166136261u;
            for (const char *q = gfx_nt_items[i].url; *q; q++) h = (h ^ (unsigned char)*q) * 16777619u;
            uint32_t c = pal[h & 7];
            gf_rrect_fill(cx + 29, cy + 7, 30, 30, 9, c);
            char ch[2];
            ch[0] = tt[0] ? tt[0] : 'W';
            if (ch[0] >= 'a' && ch[0] <= 'z') ch[0] = (char)(ch[0] - 32);
            ch[1] = 0;
            gf_draw_text(cx + 40, cy + 12, ch, 1, 2, 0xffffff, 1, 0, 0);
            gfx_text_clip(cx + 5, cy + 44, tt, 0, ink, tw - 10);
        } else if (i == n) {
            gfx_icon(cx + 37, cy + 10, BI_PLUS, dim);
            const char *ad = "Ajouter un favori";
            gf_draw_text(cx + 5, cy + 46, ad, slen(ad), 0, dim, 0, 0, 0);
        } else if (n == 0 && i < 8) {
            uint32_t c = pal[i & 7];
            gf_rrect_fill(cx + 29, cy + 7, 30, 30, 9, c);
            char ch[2]; ch[0] = def_t[i][0]; ch[1] = 0;
            gf_draw_text(cx + 41, cy + 13, ch, 1, 1, 0xffffff, 1, 0, 0);
            char tl[16]; int tn = 0;
            for (const char *q = def_t[i]; *q && tn < 15; q++) tl[tn++] = *q;
            tl[tn] = 0;
            gfx_text_clip(cx + 5, cy + 44, tl, 0, ink, tw - 10);
        }
    }
    const char *hint = "Ctrl+T nouvel onglet  -  Ctrl+L adresse  -  Ctrl+D favori  -  F5 actualiser";
    gf_draw_text(44, GFX_H - 24, hint, slen(hint), 0, dim, 0, 0, 0);
}

static int gfx_newtab_click(int x, int y)
{
    if (!ui_newtab) return 0;
    int y0 = GFX_BODY_Y;
    /* search field */
    if (x >= 124 && x < 524 && y >= y0 + 78 && y < y0 + 110) {
        addr_edit = 1;
        page_mode = 0;
        log_str("browser: newtab search click", "");
        render_screen();
        return 1;
    }
    int gx = 129, gy = y0 + 124, tw = 88, th = 64, gap = 12;
    for (int i = 0; i < 8; i++) {
        int cx = gx + (i % 4) * (tw + gap);
        int cy = gy + (i / 4) * (th + 10);
        if (x >= cx && x < cx + tw && y >= cy && y < cy + th) {
            if (i < gfx_nt_n) {
                char u[BR_URL_MAX];
                scopy(u, sizeof u, gfx_nt_items[i].url);
                ui_newtab = 0;
                ui_sidebar = 0;
                addr_edit = 0;
                page_mode = 1;
                say_url("browser: newtab shortcut click ", u);
                fetch_url(u, 0);
            }
            return 1;
        }
    }
    return 1;                    /* clicks on the new-tab page never fall to suggestions */
}

/* --- <input type=file> picker --------------------------------------- */
static void gfx_file_pick_load(const char *dir)
{
    if (!dir || !dir[0]) dir = "/";
    scopy(g_file_pick_dir, sizeof g_file_pick_dir, dir);
    g_file_pick_n = 0;
    struct wc_dirent de;
    for (int i = 0; i < 128 && g_file_pick_n < 32; i++) {
        if (wc_readdir(g_file_pick_dir, (unsigned long)i, &de) != 0) break;
        if (!de.name[0]) continue;
        if (de.name[0] == '.' && de.name[1] == '\0') continue;
        scopy(g_file_pick_names[g_file_pick_n], 48, de.name);
        g_file_pick_is_dir[g_file_pick_n] = (de.flags & 1) ? 1 : 0;
        g_file_pick_n++;
    }
    /* Files first, then directories, alphabetical within each group: a single
     * file at the root stays visible in the small dialog without scrolling. */
    for (int i = 1; i < g_file_pick_n; i++) {
        char nm[48];
        uint8_t dr = g_file_pick_is_dir[i];
        scopy(nm, sizeof nm, g_file_pick_names[i]);
        int j = i;
        while (j > 0) {
            int before = dr < g_file_pick_is_dir[j - 1];
            if (dr == g_file_pick_is_dir[j - 1]) {
                const char *a = nm, *b = g_file_pick_names[j - 1];
                before = 0;
                while (*a && *b && *a == *b) { a++; b++; }
                before = *a < *b;
            }
            if (!before) break;
            scopy(g_file_pick_names[j], 48, g_file_pick_names[j - 1]);
            g_file_pick_is_dir[j] = g_file_pick_is_dir[j - 1];
            j--;
        }
        scopy(g_file_pick_names[j], 48, nm);
        g_file_pick_is_dir[j] = dr;
    }
}

static void gfx_file_pick_geom(int *x, int *y, int *w, int *h)
{
    int bw = 360, bh = 220;
    if (bw > GFX_W - 16) bw = GFX_W - 16;
    if (bh > GFX_H - GFX_BODY_Y - 12) bh = GFX_H - GFX_BODY_Y - 12;
    *w = bw; *h = bh;
    *x = (GFX_W - bw) / 2;
    *y = GFX_BODY_Y + 6;
}

static void gfx_draw_file_picker(void)
{
    int x, y, w, h;
    gfx_file_pick_geom(&x, &y, &w, &h);
    gf_fill(0, GFX_BODY_Y, GFX_W, GFX_H - GFX_BODY_Y, 0x20242c);
    gf_rrect_fill(x, y, w, h, 6, 0xffffff);
    gf_rrect_border(x, y, w, h, 6, 1, 0x0969da);
    gf_draw_text(x + 10, y + 8, "Choisir un fichier", 18, 1, 0x1f2328, 0, 0, 0);
    gfx_text_clip(x + 10, y + 24, g_file_pick_dir[0] ? g_file_pick_dir : "/", 1, 0x57606a, w - 20);
    int ly = y + 40;
    int rows = (h - 52) / 16;
    if (rows < 1) rows = 1;
    int shown = 0;
    int pathlen = slen(g_file_pick_dir);
    int at_root = pathlen <= 1;
    if (!at_root && shown < rows) {
        gf_fill(x + 6, ly, w - 12, 15, 0xeef2f6);
        gfx_text_clip(x + 12, ly + 1, "..", 1, 0x1f2328, w - 24);
        shown++;
    }
    for (int i = 0; i < g_file_pick_n && shown < rows; i++, shown++) {
        int ry = ly + shown * 16;
        if (g_file_pick_is_dir[i]) gf_fill(x + 6, ry, w - 12, 15, 0xf6f8fa);
        char line[64];
        int ln = 0;
        for (int k = 0; g_file_pick_names[i][k] && ln < 58; k++) line[ln++] = g_file_pick_names[i][k];
        if (g_file_pick_is_dir[i] && ln < 60) line[ln++] = '/';
        line[ln] = '\0';
        gfx_text_clip(x + 12, ry + 1, line, 1, g_file_pick_is_dir[i] ? 0x0969da : 0x1f2328, w - 24);
    }
    if (g_file_pick_n == 0 && at_root)
        gf_draw_text(x + 12, ly + 2, "(dossier vide)", 14, 1, 0x8c959f, 0, 0, 0);
}

static int gfx_file_pick_click(int x, int y)
{
    int px, py, pw, ph;
    gfx_file_pick_geom(&px, &py, &pw, &ph);
    if (g_file_pick_fi < 0 || g_file_pick_fi >= g_fields_n) { g_file_pick_fi = -1; return 1; }
    struct gf_field *f = &g_fields[g_file_pick_fi];
    if (x < px || x >= px + pw || y < py || y >= py + ph) {
        g_file_pick_fi = -1;
        g_dirty = 1;
        render_screen();
        return 1;
    }
    int ly = py + 40;
    if (y < ly) return 1;
    int row = (y - ly) / 16;
    int at_root = slen(g_file_pick_dir) <= 1;
    if (!at_root) {
        if (row == 0) {
            char up[96];
            int n = 0;
            for (int k = 0; g_file_pick_dir[k] && n < 90; k++) up[n++] = g_file_pick_dir[k];
            up[n] = '\0';
            while (n > 1 && up[n - 1] == '/') up[--n] = '\0';
            int p = n;
            while (p > 0 && up[p - 1] != '/') p--;
            if (p == 0) { up[0] = '/'; up[1] = '\0'; }
            else { up[p - 1] = '\0'; }
            gfx_file_pick_load(up);
            g_dirty = 1;
            render_screen();
            return 1;
        }
        row--;
    }
    if (row < 0 || row >= g_file_pick_n) return 1;
    char path[160];
    int n = 0;
    for (int k = 0; g_file_pick_dir[k] && n < 150; k++) path[n++] = g_file_pick_dir[k];
    if (n > 0 && path[n - 1] != '/' && n < 150) path[n++] = '/';
    for (int k = 0; g_file_pick_names[row][k] && n < 156; k++) path[n++] = g_file_pick_names[row][k];
    path[n] = '\0';
    if (g_file_pick_is_dir[row]) {
        gfx_file_pick_load(path);
    } else {
        scopy(f->fname, sizeof f->fname, path);
        gf_validate_field(g_file_pick_fi);
        char lb[192];
        int ln = gf_cat(lb, 0, "browser: file pick ", sizeof lb);
        ln = gf_cat(lb, ln, path, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, (unsigned)ln);
        g_file_pick_fi = -1;
    }
    g_dirty = 1;
    render_screen();
    return 1;
}

/* --- real <select> dropdown ------------------------------------------- */
/* The list shows at most GF_SELECT_ROWS options; a longer list scrolls with
 * the mouse wheel and follows the keyboard selection. */
#define GF_SELECT_ROWS 10

static void gfx_select_geom(int *px, int *py, int *pw, int *rows, int *top)
{
    struct gf_field *f = &g_fields[g_select_fi];
    int n = f->opt_n;
    int vis = n > GF_SELECT_ROWS ? GF_SELECT_ROWS : n;
    int t = g_select_top;
    if (t > n - vis) t = n - vis;
    if (t < 0) t = 0;
    int h = vis * 18 + 4;
    int y = g_select_y + 26;
    if (y + h > GFX_H - 2 && g_select_y - h - 2 >= GFX_BODY_Y)
        y = g_select_y - h - 2;
    *px = g_select_x; *py = y; *pw = g_select_w; *rows = vis; *top = t;
}

static void gfx_select_reveal(struct gf_field *f)
{
    int vis = f->opt_n > GF_SELECT_ROWS ? GF_SELECT_ROWS : f->opt_n;
    if (vis <= 0) { g_select_top = 0; return; }
    if (f->selected < g_select_top) g_select_top = f->selected;
    if (f->selected >= g_select_top + vis) g_select_top = f->selected - vis + 1;
    if (g_select_top > f->opt_n - vis) g_select_top = f->opt_n - vis;
    if (g_select_top < 0) g_select_top = 0;
}

static void gfx_select_log_open(void)
{
    struct gf_field *f = &g_fields[g_select_fi];
    int px, py, pw, rows, top;
    gfx_select_geom(&px, &py, &pw, &rows, &top);
    char lb[160];
    int ln = 0;
    const char *pre = "browser: select open name=";
    while (*pre && ln < 140) lb[ln++] = *pre++;
    for (int k = 0; f->name[k] && ln < 140; k++) lb[ln++] = f->name[k];
    unsigned wn = (unsigned)ln;
    wn = app(lb, wn, " x=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)px, sizeof lb);
    wn = app(lb, wn, " y=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)py, sizeof lb);
    wn = app(lb, wn, " w=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)pw, sizeof lb);
    wn = app(lb, wn, " rows=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)rows, sizeof lb);
    wn = app(lb, wn, " top=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)top, sizeof lb);
    wn = app(lb, wn, " cur=", sizeof lb);
    wn = app_dec(lb, wn, (unsigned long)f->selected, sizeof lb);
    lb[wn++] = '\n';
    wc_write(STDOUT_FILENO, lb, wn);
}

static void gfx_select_open(int fi, int x, int y, int w)
{
    if (fi < 0 || fi >= g_fields_n) return;
    struct gf_field *f = &g_fields[fi];
    if (f->opt_n <= 0) return;
    g_select_fi = fi;
    g_select_x = x; g_select_y = y; g_select_w = w;
    int vis = f->opt_n > GF_SELECT_ROWS ? GF_SELECT_ROWS : f->opt_n;
    int top = 0;
    if (f->opt_n > vis && f->selected > vis / 2) top = f->selected - vis / 2;
    if (top > f->opt_n - vis) top = f->opt_n - vis;
    if (top < 0) top = 0;
    g_select_top = top;
    gfx_select_log_open();
    g_dirty = 1;
    render_screen();
}

static void gfx_select_open_field(int fi)
{
    if (fi < 0 || fi >= g_fields_n) return;
    struct g_field_box *b = &g_field_box[fi];
    if (!b->valid) return;
    gfx_select_open(fi, GFX_PAGE_X + b->x, GFX_BODY_Y - scroll * 11 + b->y, b->w);
}

static int gfx_select_pick(int fi)
{
    if (fi < 0 || fi >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[fi];
    if (f->opt_n <= 0) return 0;
    if (!f->multi) {
        f->opt_sel = (uint16_t)(1u << f->selected);
        scopy(f->value, sizeof f->value, f->opt_val[f->selected]);
    }
    gf_validate_field(fi);
    g_select_fi = -1;
    char lb[128];
    int ln = 0;
    const char *pre = "browser: select pick name=";
    while (*pre && ln < 100) lb[ln++] = *pre++;
    for (int k = 0; f->name[k] && ln < 108; k++) lb[ln++] = f->name[k];
    pre = " value=";
    while (*pre && ln < 116) lb[ln++] = *pre++;
    for (int k = 0; f->opt_val[f->selected][k] && ln < 122; k++) lb[ln++] = f->opt_val[f->selected][k];
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)ln);
    g_dirty = 1;
    render_screen();
    return 1;
}

static void gfx_select_close(int fi)
{
    if (fi < 0 || fi >= g_fields_n) return;
    struct gf_field *f = &g_fields[fi];
    g_select_fi = -1;
    char lb[112];
    int ln = 0;
    const char *pre = "browser: select close name=";
    while (*pre && ln < 100) lb[ln++] = *pre++;
    for (int k = 0; f->name[k] && ln < 108; k++) lb[ln++] = f->name[k];
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)ln);
    g_dirty = 1;
    render_screen();
}

static int gfx_select_move(int fi, int d)
{
    if (fi < 0 || fi >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[fi];
    if (f->opt_n <= 1) return 0;
    int nsel = (f->selected + d + f->opt_n) % f->opt_n;
    if (nsel == f->selected) return 0;
    f->selected = (uint8_t)nsel;
    if (!f->multi) {
        f->opt_sel = (uint16_t)(1u << f->selected);
        scopy(f->value, sizeof f->value, f->opt_val[f->selected]);
        gf_validate_field(fi);
    }
    if (g_select_fi == fi) gfx_select_reveal(f);
    char lb[128];
    int ln = 0;
    const char *pre = "browser: select move name=";
    while (*pre && ln < 100) lb[ln++] = *pre++;
    for (int k = 0; f->name[k] && ln < 108; k++) lb[ln++] = f->name[k];
    pre = " value=";
    while (*pre && ln < 116) lb[ln++] = *pre++;
    for (int k = 0; f->opt_val[f->selected][k] && ln < 122; k++) lb[ln++] = f->opt_val[f->selected][k];
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, (unsigned)ln);
    g_dirty = 1;
    render_screen();
    return 1;
}

/* Dropdown keyboard: what 0 up, 1 down, 2 enter/space pick, 3 escape close. */
static int gfx_select_key(int what)
{
    if (g_select_fi < 0 || g_select_fi >= g_fields_n) return 0;
    int fi = g_select_fi;
    if (what == 0) return gfx_select_move(fi, -1);
    if (what == 1) return gfx_select_move(fi, 1);
    if (what == 3) { gfx_select_close(fi); return 1; }
    return gfx_select_pick(fi);
}

static int gfx_select_wheel(int delta)
{
    if (g_select_fi < 0 || g_select_fi >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[g_select_fi];
    int n = f->opt_n;
    int vis = n > GF_SELECT_ROWS ? GF_SELECT_ROWS : n;
    int top = g_select_top + (delta < 0 ? 1 : -1);
    if (top > n - vis) top = n - vis;
    if (top < 0) top = 0;
    if (top == g_select_top) return 1;
    g_select_top = top;
    char wl[112];
    int ln = 0;
    const char *pre = "browser: select scroll name=";
    while (*pre && ln < 90) wl[ln++] = *pre++;
    for (int k = 0; f->name[k] && ln < 92; k++) wl[ln++] = f->name[k];
    unsigned wn = (unsigned)ln;
    wn = app(wl, wn, " top=", sizeof wl);
    wn = app_dec(wl, wn, (unsigned long)top, sizeof wl);
    wn = app(wl, wn, " vis=", sizeof wl);
    wn = app_dec(wl, wn, (unsigned long)vis, sizeof wl);
    wl[wn++] = '\n';
    wc_write(STDOUT_FILENO, wl, wn);
    g_dirty = 1;
    render_screen();
    return 1;
}

static void gfx_draw_select(void)
{
    if (g_select_fi < 0 || g_select_fi >= g_fields_n) return;
    struct gf_field *f = &g_fields[g_select_fi];
    int x, y, w, rows, top;
    if (f->opt_n <= 0) return;
    gfx_select_geom(&x, &y, &w, &rows, &top);
    int h = rows * 18 + 4;
    gf_rrect_fill(x + 2, y + 3, w, h, 5, 0x0b0f16);
    gf_rrect_fill(x, y, w, h, 5, 0xffffff);
    gf_rrect_border(x, y, w, h, 5, 1, 0x0969da);
    for (int r = 0; r < rows; r++) {
        int i = top + r;
        int ry = y + 2 + r * 18;
        if (i == f->selected)
            gf_rrect_fill(x + 2, ry, w - 4, 17, 3, 0xdbeafe);
        gfx_text_clip(x + 7, ry + 2, f->opt_txt[i], 1, 0x1f2328, w - 14);
    }
    if (f->opt_n > rows) {
        int track = h - 8;
        int thumb = track * rows / f->opt_n;
        if (thumb < 12) thumb = 12;
        int pos = track > thumb ? (track - thumb) * top / (f->opt_n - rows) : 0;
        gf_rrect_fill(x + w - 7, y + 4 + pos, 4, thumb, 2, 0x94a3b8);
    }
}

/* Partial frame state: the last full frame is a valid base when it was a
 * plain scrolled page with no overlay, and the next frame is the same page
 * moved by a small vertical offset. Then only the exposed strip and the
 * scrollbar are painted and sent as RS 'P' patches. */
static int g_part_valid, g_part_sp, g_part_w, g_part_h, g_part_page_h, g_part_len;
static unsigned long g_part_digest;

static int g_gfx_seen;

/* Scroll the page so the current Ctrl+F match is visible, centered when
 * possible. GI_TEXT items keep layout pixel positions, while the shared page
 * scroll is counted in 11 px lines; this bridges the two in the graphical
 * renderer (the text renderer keeps its own line-based scroll). */
static void gfx_find_scroll_current(void)
{
    if (!g_gfx_seen || !find_open || find_len <= 0) return;
    if (!page_mode || fav_page || dl_open || img_mode) return;
    gfx_build_if_needed();
    gfx_find_scan();
    if (g_find_total <= 0) return;
    int want = find_idx % g_find_total;
    int ord = 0, py = -1, ph = 12;
    for (int k = 0; k < g_items_n && py < 0; k++) {
        struct g_item *it = &g_items[k];
        if (it->type != GI_TEXT || !it->len || it->off + it->len > g_pool_n) continue;
        const char *s = &g_pool[it->off];
        int j = 0;
        while (j + find_len <= it->len) {
            if (g_find_match_at(s, it->len, j)) {
                if (ord == want) {
                    py = it->y;
                    ph = it->h > 0 ? it->h : 12;
                    break;
                }
                ord++;
                j += find_len;
            } else {
                j++;
            }
        }
    }
    if (py < 0) return;
    int target = py - (GFX_BODY_H - ph) / 2;
    int maxs = g_page_h - GFX_BODY_H;
    if (maxs < 0) maxs = 0;
    if (target < 0) target = 0;
    if (target > maxs) target = maxs;
    scroll = (target + 5) / 11;
    char lb[128];
    unsigned ln = app(lb, 0, "browser: find current ", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)(want + 1), sizeof lb);
    ln = app(lb, ln, "/", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)g_find_total, sizeof lb);
    ln = app(lb, ln, " y=", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)py, sizeof lb);
    ln = app(lb, ln, " scroll=", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)scroll, sizeof lb);
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, ln);
}

static void gfx_draw_print(void)
{
    gf_fill(0, 0, GFX_W, GFX_H, 0x4b5563);
    gf_fill(0, 0, GFX_W, 26, 0x1f2937);
    const char *head = "Apercu d'impression";
    gf_draw_text(12, 8, head, slen(head), 1, 0xffffff, 1, 0, 0);
    char info[96];
    int n = 0;
    n = (int)app_dec(info, 0, (unsigned long)(print_page + 1), (unsigned)sizeof info);
    n = (int)app(info, (unsigned)n, " / ", (unsigned)sizeof info);
    n = (int)app_dec(info, (unsigned)n, (unsigned long)print_pages, (unsigned)sizeof info);
    n = (int)app(info, (unsigned)n, " pages A4", (unsigned)sizeof info);
    info[n] = '\0';
    int iw = gf_text_w(info, n, 0, 0);
    gf_draw_text(GFX_W - 12 - iw, 8, info, n, 0, 0xe5e7eb, 0, 0, 0);

    int sx = 198, sy = 26, sw = 216, sh = 306;
    gf_rrect_fill(sx + 3, sy + 4, sw, sh, 2, 0x2b3038);
    gf_fill(sx, sy, sw, sh, 0xffffff);
    gf_rrect_border(sx, sy, sw, sh, 2, 1, 0x9aa3af);
    const char *pt = title[0] ? title : "Page";
    gfx_text_clip(sx + 10, sy + 5, pt, 1, 0x111827, sw - 20);
    const char *pu = current_url[0] ? current_url : addr;
    gfx_text_clip(sx + 10, sy + 16, pu, 0, 0x6b7280, sw - 20);
    gf_fill(sx + 10, sy + 26, sw - 20, 1, 0xd1d5db);
    int ty = sy + 29;
    for (int row = 0; row < PRINT_ROWS; row++) {
        int idx = print_page * PRINT_ROWS + row;
        if (idx >= print_lines_n) break;
        const char *ln = print_txt[idx];
        int ll = slen(ln);
        if (ll > 0) gf_draw_text(sx + 10, ty + row * 8, ln, ll, 0, 0x111827, 0, 0, 0);
    }
    gf_rrect_fill(PRINT_PREV_X, PRINT_BTN_Y, 84, 20, 4,
                  (print_pages > 1 && print_page > 0) ? 0x374151 : 0x6b7280);
    gf_draw_text(PRINT_PREV_X + 10, PRINT_BTN_Y + 6, "< Precedent", 11, 0, 0xffffff, 0, 0, 0);
    gf_rrect_fill(PRINT_SAVE_X, PRINT_BTN_Y, PRINT_SAVE_W, 20, 4, 0x0f6cbd);
    const char *sl = print_saved ? "Enregistre dans /Documents" : "Enregistrer dans /Documents";
    int slw = gf_text_w(sl, slen(sl), 0, 0);
    gf_draw_text(PRINT_SAVE_X + (PRINT_SAVE_W - slw) / 2, PRINT_BTN_Y + 6,
                 sl, slen(sl), 0, 0xffffff, 0, 0, 0);
    gf_rrect_fill(PRINT_NEXT_X, PRINT_BTN_Y, 84, 20, 4,
                  (print_pages > 1 && print_page + 1 < print_pages) ? 0x374151 : 0x6b7280);
    gf_draw_text(PRINT_NEXT_X + 12, PRINT_BTN_Y + 6, "Suivant >", 9, 0, 0xffffff, 0, 0, 0);
    gf_rrect_fill(PRINT_CLOSE_X, PRINT_BTN_Y, 78, 20, 4, 0x374151);
    int clw = gf_text_w("Fermer", 6, 0, 0);
    gf_draw_text(PRINT_CLOSE_X + (78 - clw) / 2, PRINT_BTN_Y + 6, "Fermer", 6, 0, 0xffffff, 0, 0, 0);
}

static int gfx_present(void)
{
    if (img_mode && img_loaded) return 0;
    if (!gfx_win_ok()) return 0;
    g_gfx_seen = 1;
    if (print_open) {
        gf_clip_reset();
        gf_fill(0, 0, GFX_W, GFX_H, 0x4b5563);
        gfx_draw_print();
        gf_clip_set(0, 0, GFX_W, GFX_H);
        gfx_emit_frame();
        return 1;
    }
    unsigned long pp0 = wc_ticks();
    int was_dirty = g_dirty;
    gfx_build_if_needed();
    unsigned long pp1 = wc_ticks();
    gfx_find_scan();
    int sp = scroll * 11;
    if (page_mode && !fav_page && !dl_open) {
        int maxs = g_page_h - GFX_BODY_H;
        if (maxs < 0) maxs = 0;
        if (sp > maxs) sp = maxs;
        if (sp < 0) sp = 0;
    }
    int plain = page_mode && !fav_page && !dl_open && !ui_newtab && !img_mode &&
                !addr_edit && !field_active && !g_site_kind && g_select_fi < 0 &&
                g_file_pick_fi < 0 && !menu_open && !popup_open && !find_open &&
                !ui_hover_url[0] && g_hover_node < 0 && g_form_error[0] == '\0' &&
                g_scrolls_n == 0 && g_n_sticky == 0 && g_n_fixed == 0 &&
                (g_img_fail_n + g_css_err_n + br_js_error_count()) == 0;
    int dpx = sp - g_part_sp;
    if (g_part_valid && plain && !was_dirty && !g_dirty && dpx != 0 &&
        dpx > -GFX_BODY_H && dpx < GFX_BODY_H &&
        g_part_w == GFX_W && g_part_h == GFX_H && g_part_page_h == g_page_h &&
        g_part_len == g_built_len && g_part_digest == digest) {
        unsigned long c0 = wc_ticks();
        int strip_y0, strip_h;
        if (dpx > 0) {
            /* Content moved up: new row y holds the old row y+dpx. */
            strip_y0 = GFX_H - dpx;
            strip_h = dpx;
            for (int yy = GFX_BODY_Y; yy < GFX_H - dpx; yy++) {
                uint32_t *d = &gfx_fb[yy * GFX_MAX_W];
                uint32_t *s = &gfx_fb[(yy + dpx) * GFX_MAX_W];
                for (int xx = GFX_PAGE_X; xx < GFX_W; xx++) d[xx] = s[xx];
            }
        } else {
            /* Content moved down: new row y holds the old row y-|dpx|. */
            int ad = -dpx;
            strip_y0 = GFX_BODY_Y;
            strip_h = ad;
            for (int yy = GFX_H - 1; yy >= GFX_BODY_Y + ad; yy--) {
                uint32_t *d = &gfx_fb[yy * GFX_MAX_W];
                uint32_t *s = &gfx_fb[(yy - ad) * GFX_MAX_W];
                for (int xx = GFX_PAGE_X; xx < GFX_W; xx++) d[xx] = s[xx];
            }
        }
        unsigned long cS = wc_ticks();
        /* Paint only the newly exposed strip of the page. */
        gf_clip_set(GFX_PAGE_X, strip_y0, GFX_W, strip_y0 + strip_h);
        gf_ox = 0;
        gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, g_page_bg);
        g_paint_items(GFX_PAGE_X, GFX_BODY_Y - sp, sp);
        if (g_page_h > GFX_BODY_H) {
            gf_clip_set(GFX_W - 10, GFX_BODY_Y, GFX_W, GFX_H);
            gf_fill(GFX_W - 10, GFX_BODY_Y, 10, GFX_BODY_H, g_page_bg);
            gfx_draw_scrollbar();
        }
        gf_clip_reset();
        g_page_scroll = sp;
        g_part_sp = sp;
        unsigned long cP = wc_ticks();
        gfx_emit_partial(GFX_PAGE_X, strip_y0, GFX_W - GFX_PAGE_X, strip_h);
        int nrect = 1;
        if (g_page_h > GFX_BODY_H) {
            gfx_emit_partial(GFX_W - 10, GFX_BODY_Y, 10, GFX_BODY_H);
            nrect++;
        }
        unsigned long c1 = wc_ticks();
        char lb[72];
        unsigned ln = 0;
        ln = wc_app_str(lb, 0, "browser: trame partielle dy=");
        ln = wc_app_dec(lb, ln, (unsigned long)(dpx < 0 ? -dpx : dpx));
        ln = wc_app_str(lb, ln, " rects=");
        ln = wc_app_dec(lb, ln, (unsigned long)nrect);
        ln = wc_app_str(lb, ln, " sh=");
        ln = wc_app_dec(lb, ln, (unsigned long)((cS - c0) * 10));
        ln = wc_app_str(lb, ln, " pt=");
        ln = wc_app_dec(lb, ln, (unsigned long)((cP - cS) * 10));
        ln = wc_app_str(lb, ln, " em=");
        ln = wc_app_dec(lb, ln, (unsigned long)((c1 - cP) * 10));
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        (void)pp1;
        return 1;
    }
    g_part_valid = 0;
    g_page_scroll = sp;
    gf_clip_reset();
    gf_fill(0, 0, GFX_W, GFX_H, CH_BG);
    if (!g_fullscreen) gfx_draw_chrome();
    gf_clip_set(0, GFX_BODY_Y, GFX_W, GFX_H);
    if (ui_newtab && !img_mode && !dl_open && !fav_page) {
        gfx_draw_newtab();
        if (addr_edit && addr[0]) gfx_draw_suggest();
    } else if (dl_open) {
        gfx_draw_downloads();
    } else if (fav_page && page_mode) {
        gfx_draw_favorites();
    } else if (page_mode) {
        gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, g_page_bg);
        if (g_site_kind == 1 || g_site_kind == 2) {
            gf_ox = GFX_PAGE_X;
            if (g_site_kind == 1) gfx_site_paint_custom(GFX_BODY_Y - sp);
            else {
                gfx_site_paint_blob_header(GFX_BODY_Y - sp);
                gf_ox = 0;
                g_paint_items(GFX_PAGE_X, GFX_BODY_Y - sp + g_body_shift, sp);
                gf_ox = GFX_PAGE_X;
            }
            gf_ox = 0;
        } else {
            g_paint_items(GFX_PAGE_X, GFX_BODY_Y - sp, sp);
            gfx_draw_scrollboxes(GFX_PAGE_X, GFX_BODY_Y - sp);
            if (g_items_n == 0 && last_html[0] == '\0') {
                gf_draw_text(20, GFX_BODY_Y + 20, "Page vide", 9, 1, 0x6e7781, 0, 1, 0);
            }
        }
        gfx_draw_scrollbar();
        gfx_draw_find_box();
        if (page_mode && !fav_page && !dl_open) {
            int lines = BR_BODY + (g_page_h > GFX_BODY_H ? (g_page_h - GFX_BODY_H + 10) / 11 : 0);
            if (lines < BR_BODY) lines = BR_BODY;
            nlines = lines;
        }
    } else {
        gfx_draw_suggest();
    }
    if (!img_mode && !g_fullscreen) gfx_draw_sidebar();
    if (g_select_fi >= 0) gfx_draw_select();
    if (g_file_pick_fi >= 0) gfx_draw_file_picker();
    if (g_form_error[0] && page_mode && !fav_page && !dl_open) {
        /* Validation banner at the top of the page area. */
        int tw = gf_text_w(g_form_error, slen(g_form_error), 1, 1);
        int bw = tw + 20;
        if (bw > GFX_W - 20) bw = GFX_W - 20;
        int bx = (GFX_W - bw) / 2, by = GFX_BODY_Y + 4;
        gf_rrect_fill(bx, by, bw, 20, 4, 0xcf222e);
        gfx_text_clip(bx + 10, by + 4, g_form_error, 1, 0xffffff, bw - 20);
    }
    /* Discreet page health note: a page that parsed with JS errors, rejected
     * CSS rules or broken images shows what it can and carries a small amber
     * chip at the bottom right; the detail goes to the serial log. */
    if (page_mode && !fav_page && !dl_open && !img_mode && g_select_fi < 0) {
        int issues = g_img_fail_n + g_css_err_n + br_js_error_count();
        if (issues > 0) {
            if (issues != g_page_issues_logged) {
                char lb[96];
                unsigned ln = 0;
                ln = wc_app_str(lb, ln, "browser: page degradee js=");
                ln = wc_app_dec(lb, ln, (unsigned long)br_js_error_count());
                ln = wc_app_str(lb, ln, " css=");
                ln = wc_app_dec(lb, ln, (unsigned long)g_css_err_n);
                ln = wc_app_str(lb, ln, " img=");
                ln = wc_app_dec(lb, ln, (unsigned long)g_img_fail_n);
                lb[ln++] = '\n';
                wc_write(STDOUT_FILENO, lb, ln);
                g_page_issues_logged = issues;
            }
            char ib[24];
            unsigned k = wc_app_dec(ib, 0, (unsigned long)issues);
            k = wc_app_str(ib, k, issues > 1 ? " alertes" : " alerte");
            ib[k] = '\0';
            int tw = gf_text_w(ib, (int)k, 1, 1);
            int bw = tw + 14;
            int bx = GFX_W - bw - 8, by = GFX_H - 19;
            gf_clip_set(0, 0, GFX_W, GFX_H);
            gf_rrect_fill(bx, by, bw, 14, 7, 0x4a3208);
            gf_rrect_border(bx, by, bw, 14, 7, 1, 0xb45309);
            gfx_text_clip(bx + 7, by + 2, ib, 1, 0xfcd34d, bw - 14);
        }
    }
    if (ui_hover_url[0] && !menu_open && !popup_open && page_mode && !addr_edit) {
        char tip[72];
        int tn = 0;
        for (int q = 0; ui_hover_url[q] && tn < 69; q++) tip[tn++] = ui_hover_url[q];
        tip[tn] = 0;
        int tw = gf_text_w(tip, tn, 0, 0);
        if (tw > 360) tw = 360;
        gf_rrect_fill(6, GFX_H - 22, tw + 16, 18, 5, 0x1f1f1f);
        gf_rrect_border(6, GFX_H - 22, tw + 16, 18, 5, 1, 0x5a5a5a);
        gfx_text_clip(14, GFX_H - 20, tip, 0, 0xf0f0f0, tw);
        gf_clip_set(0, 0, GFX_W, GFX_H);
    }
    if (gfx_toast[0] && wc_ticks() < gfx_toast_until) {
        int tw = gf_text_w(gfx_toast, slen(gfx_toast), 1, 1);
        int bw = tw + 28;
        if (bw > GFX_W - 16) bw = GFX_W - 16;
        int bx = (GFX_W - bw) / 2, by = GFX_H - 42;
        gf_clip_set(0, 0, GFX_W, GFX_H);
        gf_rrect_fill(bx + 2, by + 2, bw, 24, 6, 0x333333);
        gf_rrect_fill(bx, by, bw, 24, 6, 0x1f2937);
        gf_rrect_border(bx, by, bw, 24, 6, 1, 0x4cc2ff);
        gfx_text_clip(bx + 14, by + 5, gfx_toast, 1, 0xffffff, bw - 28);
    }
    if (menu_open) gfx_draw_menu();
    if (popup_open) gfx_draw_popup();
    gf_clip_set(0, 0, GFX_W, GFX_H);
    unsigned long pp2 = wc_ticks();
    gfx_emit_frame();
    unsigned long pp3 = wc_ticks();
    g_part_valid = plain;
    g_part_sp = sp;
    g_part_w = GFX_W;
    g_part_h = GFX_H;
    g_part_page_h = g_page_h;
    g_part_len = g_built_len;
    g_part_digest = digest;
    if (g_perf_rebuilt) {
        g_perf_rebuilt = 0;
        /* wc_app_* caps a line at 56 bytes: log two short atomic lines. */
        char lb[64];
        unsigned ln = 0;
        ln = wc_app_str(lb, 0, "browser: perf build dom=");
        ln = wc_app_dec(lb, ln, (unsigned long)g_perf_dom_ms);
        ln = wc_app_str(lb, ln, " css=");
        ln = wc_app_dec(lb, ln, (unsigned long)g_perf_css_ms);
        ln = wc_app_str(lb, ln, " layout=");
        ln = wc_app_dec(lb, ln, (unsigned long)g_perf_layout_ms);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        ln = wc_app_str(lb, 0, "browser: perf frame paint=");
        ln = wc_app_dec(lb, ln, (unsigned long)((pp2 - pp1) * 10));
        ln = wc_app_str(lb, ln, " emit=");
        ln = wc_app_dec(lb, ln, (unsigned long)((pp3 - pp2) * 10));
        ln = wc_app_str(lb, ln, " total=");
        ln = wc_app_dec(lb, ln, (unsigned long)((pp3 - pp0) * 10));
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
    }
    return 1;
}

/* --- hover / transitions ---------------------------------------------- */
static int g_hover_last_x = -1000, g_hover_last_y = -1000;
static unsigned long g_hover_start_ms;
static int g_hover_anim_ticks;

static void gfx_hover_log(const char *tag, int node, int trans, int t)
{
    char line[96];
    char *p = line;
    while (*tag) *p++ = *tag++;
    if (node >= 0) {
        const char *s = " node=";
        while (*s) *p++ = *s++;
        p = g_log_int(p, node);
    }
    if (trans >= 0) {
        const char *s = " trans=";
        while (*s) *p++ = *s++;
        p = g_log_int(p, trans);
    }
    if (t >= 0) {
        const char *s = " t=";
        while (*s) *p++ = *s++;
        p = g_log_int(p, t);
    }
    *p++ = '\n';
    wc_write(STDOUT_FILENO, line, (unsigned)(p - line));
}

static int gfx_link_at_screen(int x, int y, char *out, int cap);

static void gfx_hover_update(const struct wc_pointer_info *pi)
{
    if (print_open) return;
    if (!page_mode || fav_page || dl_open || addr_edit || img_mode || g_site_kind || field_active) {
        if (g_hover_node != -1 && page_mode) {
            g_hover_node = -1;
            ui_hover_url[0] = '\0';
            g_hover_progress = 256;
            g_hover_anim_ticks = 0;
            g_hover_last_x = g_hover_last_y = -1000;
            g_dirty = 1;
            render_screen();
            gfx_hover_log("browser: gfx hover off", -1, -1, -1);
        }
        return;
    }
    int sp = scroll * 11;
    int y = pi->y;
    int inside = (y >= GFX_BODY_Y && y < GFX_H && pi->x >= GFX_PAGE_X && pi->x < GFX_W);
    int py = y - GFX_BODY_Y + sp;
    if (pi->x != g_hover_last_x || y != g_hover_last_y) {
        g_hover_last_x = pi->x;
        g_hover_last_y = y;
        int nh = inside ? g_hover_at(pi->x - GFX_PAGE_X, py) : -1;
        int had_url = ui_hover_url[0] != '\0';
        ui_hover_url[0] = '\0';
        if (inside) {
            char hu[BR_URL_MAX];
            if (gfx_link_at_screen(pi->x, pi->y, hu, sizeof hu))
                scopy(ui_hover_url, sizeof ui_hover_url, hu);
        }
        int has_url = ui_hover_url[0] != '\0';
        if (has_url != had_url) {
            g_dirty = 1;
            render_screen();
            g_hover_last_x = pi->x;
            g_hover_last_y = y;
            return;
        }
        if (nh != g_hover_node) {
            g_hover_node = nh;
            g_hover_progress = 0;
            g_hover_anim_ticks = 0;
            g_dirty = 1;
            render_screen();
            if (g_hover_node != -1 && g_hover_trans_ms > 0) {
                g_hover_anim_ticks = (g_hover_trans_ms + 9) / 10;
                if (g_hover_anim_ticks < 1) g_hover_anim_ticks = 1;
                g_hover_start_ms = wc_ticks();
            }
            if (g_hover_node >= 0)
                gfx_hover_log("browser: gfx hover on", g_hover_node, g_hover_trans_ms, -1);
            else
                gfx_hover_log("browser: gfx hover off", -1, -1, -1);
            return;
        }
    }
    if (g_hover_node != -1 && g_hover_anim_ticks > 0) {
        int t = (int)((wc_ticks() - g_hover_start_ms) * 256UL / (unsigned long)g_hover_anim_ticks);
        if (t < 0) t = 0;
        if (t > 256) t = 256;
        if (t != g_hover_progress) {
            g_hover_progress = t;
            g_dirty = 1;
            render_screen();
        }
        if (t >= 256) {
            g_hover_anim_ticks = 0;
            gfx_hover_log("browser: gfx hover settled", g_hover_node, g_hover_trans_ms, 256);
        }
    }
}

/* --- interaction ------------------------------------------------------ */
/* Link hit test in page coordinates: returns 1 and copies the href when
 * (x, qy) falls inside a link hit rectangle. Shared by the left click below
 * and by the middle click that opens a link in a background tab. */
static int g_hit_link_dl;
static int gfx_hit_link(int x, int qy, char *out, int cap)
{
    g_hit_link_dl = 0;
    if (x < 0 || x >= GFX_PAGE_W) return 0;
    for (int i = g_hits_n - 1; i >= 0; i--) {
        struct g_hit *h = &g_hits[i];
        if (h->link >= g_hrefs_n) continue;
        int mx = x, my = qy;
        if (h->clip && !g_clip_map(h->clip, x, qy, &mx, &my)) continue;
        int hy = h->y;
        if (h->sticky && h->sticky_top >= 0) {
            if (h->clip) {
                int rx0, ry0, rx1, ry1, offx, offy;
                if (!g_clip_geometry(h->clip, &rx0, &ry0, &rx1, &ry1, &offx, &offy))
                    continue;
                (void)rx0; (void)rx1; (void)ry1; (void)offx;
                int vis = hy - offy;
                int miny = ry0 + h->sticky_top;
                if (vis < miny) {
                    int dy = miny - vis;
                    if (h->sticky_bot > 0) {
                        int maxdy = (h->sticky_bot - offy) - (vis + h->h);
                        if (dy > maxdy) dy = maxdy;
                        if (dy < 0) dy = 0;
                    }
                    hy += dy;
                }
            } else {
                int miny = g_page_scroll + h->sticky_top;
                if (hy < miny) {
                    int dy = miny - hy;
                    if (h->sticky_bot > 0) {
                        int maxdy = h->sticky_bot - (hy + h->h);
                        if (dy > maxdy) dy = maxdy;
                        if (dy < 0) dy = 0;
                    }
                    hy += dy;
                }
            }
        }
        if (mx >= h->x && mx < h->x + h->w && my >= hy && my < hy + h->h) {
            if (out && cap > 0) scopy(out, cap, g_hrefs[h->link]);
            g_hit_link_dl = g_href_dl[h->link];
            return 1;
        }
    }
    return 0;
}

/* Screen point (content coordinates) -> link URL. Uses the same scroll
 * mapping as gfx_click so a middle click hits exactly the link under the
 * pointer that a left click would follow. */
static int gfx_link_at_screen(int x, int y, char *out, int cap)
{
    if (img_mode || addr_edit || !page_mode) return 0;
    if (x < GFX_PAGE_X || y < GFX_BODY_Y || x >= GFX_W || y >= GFX_H) return 0;
    if (dl_open || fav_page || g_site_kind) return 0;
    if (g_dirty) gfx_build_if_needed();
    int sp = scroll * 11;
    int oy = GFX_BODY_Y - sp;
    int qy = y - oy - g_body_shift;
    return gfx_hit_link(x - GFX_PAGE_X, qy, out, cap);
}

static int gfx_select_option_at(int x, int y)
{
    if (g_select_fi < 0 || g_select_fi >= g_fields_n) return 0;
    struct gf_field *f = &g_fields[g_select_fi];
    int px, py, pw, rows, top;
    if (f->opt_n <= 0) return 0;
    gfx_select_geom(&px, &py, &pw, &rows, &top);
    if (x < px || x >= px + pw) return 0;
    int ly = py + 2;
    if (y < ly || y >= ly + rows * 18) return 0;
    int idx = top + (y - ly) / 18;
    if (idx >= 0 && idx < f->opt_n) {
        f->selected = (uint8_t)idx;
        return gfx_select_pick(g_select_fi);
    }
    return 0;
}

/* Inner scrollbars of overflow:auto boxes: geometry, hit test, keyboard and
 * drag. The thumb is drawn by gfx_draw_scrollboxes() with the same track and
 * thumb math, so the pixels and the mouse agree. */
static void gfx_scrollbox_geom(int sb, int *track, int *thumb)
{
    struct g_scroll_box *sc = &g_scrolls[sb];
    int tr = sc->h - 4;
    if (tr < 8) tr = 8;
    int th = tr * sc->h / (sc->content_h > 0 ? sc->content_h : sc->h);
    if (th < 18) th = 18;
    if (th > tr) th = tr;
    *track = tr; *thumb = th;
}

/* Keyboard scroll of the focused box: 0 up, 1 down, 2 page up, 3 page down,
 * 4 home, 5 end. Returns 1 and journals the move when a box is focused. */
static int gfx_scrollbox_key(int what)
{
    if (g_scroll_focus < 0 || g_scroll_focus >= g_scrolls_n) return 0;
    int sb = g_scroll_focus;
    struct g_scroll_box *sc = &g_scrolls[sb];
    int maxsy = sc->content_h - sc->h;
    if (maxsy < 0) maxsy = 0;
    int sy = sc->sy;
    int step = 22;
    int page = sc->h > 32 ? sc->h - 24 : step;
    if (what == 0) sy -= step;
    else if (what == 1) sy += step;
    else if (what == 2) sy -= page;
    else if (what == 3) sy += page;
    else if (what == 4) sy = 0;
    else if (what == 5) sy = maxsy;
    g_scrollbox_set(sb, sy);
    g_n_scrollkey++;
    g_scrollbox_log(sb, "key");
    return 1;
}

static void gfx_scrollbox_drag_begin(int sb, int qy, int by)
{
    struct g_scroll_box *sc = &g_scrolls[sb];
    int track, thumb;
    gfx_scrollbox_geom(sb, &track, &thumb);
    int maxsy = sc->content_h - sc->h;
    if (maxsy < 0) maxsy = 0;
    int pos = maxsy > 0 ? sc->sy * (track - thumb) / maxsy : 0;
    int ty = qy - by - 2;
    if (ty >= pos && ty < pos + thumb) {
        g_sb_drag = sb;
        g_sb_grab = ty - pos;
    } else {
        g_scrollbox_set(sb, sc->sy + (ty < pos ? -(sc->h / 2) : (sc->h / 2)));
        g_scrollbox_log(sb, "page");
    }
}

static void gfx_scrollbox_drag(int x, int y)
{
    (void)x;
    if (g_sb_drag < 0 || g_sb_drag >= g_scrolls_n) { g_sb_drag = -1; return; }
    if (!page_mode || img_mode || addr_edit) { g_sb_drag = -1; return; }
    int sb = g_sb_drag;
    struct g_scroll_box *sc = &g_scrolls[sb];
    int track, thumb;
    gfx_scrollbox_geom(sb, &track, &thumb);
    int rx0, ry0, rx1, ry1, offx, offy;
    if (!g_clip_geometry(sb + 1, &rx0, &ry0, &rx1, &ry1, &offx, &offy)) {
        g_sb_drag = -1;
        return;
    }
    (void)rx0; (void)ry0; (void)rx1; (void)ry1; (void)offx;
    int sp = scroll * 11;
    int ly = y - (GFX_BODY_Y - sp);
    int by = sc->y - (offy - sc->sy);
    int pos = ly - g_sb_grab - (by + 2);
    if (pos < 0) pos = 0;
    if (pos > track - thumb) pos = track - thumb;
    int maxsy = sc->content_h - sc->h;
    if (maxsy < 0) maxsy = 0;
    int sy = track > thumb ? pos * maxsy / (track - thumb) : 0;
    if (sy != sc->sy) {
        g_scrollbox_set(sb, sy);
        g_n_scrolldrag++;
        g_scrollbox_log(sb, "drag");
    }
}

static void gfx_scrollbox_drag_end(void) { g_sb_drag = -1; }

static int gfx_click(int x, int y)
{
    int raw_x = x, raw_y = y;
    if (img_mode) return 0;
    if (g_file_pick_fi >= 0) return gfx_file_pick_click(x, y);
    if (g_select_fi >= 0) {
        if (gfx_select_option_at(x, y)) return 1;
        g_select_fi = -1;
        g_dirty = 1;
        render_screen();
        return 1;
    }
    if (addr_edit)
        return (x >= 0 && x < GFX_W && y >= GFX_BODY_Y && y < GFX_H) ? gfx_sug_click(x, y) : 0;
    if (!page_mode) return 0;
    if (x < 0 || y < GFX_BODY_Y || x >= GFX_W || y >= GFX_H) return 0;
    if (dl_open) {
        int row = (y - GFX_BODY_Y) / 11;
        if (row >= 0 && row < dl_n) {
            dl_sel = row;
            if (x >= GFX_W - 64) { dl_delete_entry(row); return 1; }
            dl_open_entry(row);
            return 1;
        }
        return 0;
    }
    if (fav_page) {
        if (y < GFX_BODY_Y + 11) return 0;
        int row = (y - GFX_BODY_Y - 11) / 11;
        if (row >= 0 && row < fav_n) {
            /* Columns 46..58 hold [<][>][R][X]; each is 6 px wide. */
            if (x >= 330) { fav_sel = row; fav_remove(row); return 1; }
            if (x >= 312) { fav_sel = row; fav_rename_start(); return 1; }
            if (x >= 294) { fav_sel = row; fav_move(1); return 1; }
            if (x >= 276) { fav_sel = row; fav_move(-1); return 1; }
            fav_sel = row;
            char u[BR_URL_MAX];
            scopy(u, sizeof u, favs[row]);
            say_url("browser: favorites page click ", u);
            say_url("browser: favorite open ", u);
            fetch_url(u, 0);
            return 1;
        }
        return 0;
    }
    if (g_dirty) gfx_build_if_needed();
    if (x < GFX_PAGE_X) return 0;
    x -= GFX_PAGE_X;
    int sp = scroll * 11;
    int oy = GFX_BODY_Y - sp;
    int py = y - oy;
    if (g_site_kind) {
        int by = y - GFX_BODY_Y + sp;
        if (gfx_site_click_custom(x, by)) return 1;
        if (g_site_kind == 1) return 1;
    }
    int qy = py - g_body_shift;
    int psx = x, psy = qy;   /* screen-page point before box scroll */
    /* Overflow boxes scroll on their own. The innermost box under the point
     * maps it to its scrolled content; a click on a bar pages that box. */
    int qx = x;
    int scroll_clip = 0;
    for (int sb = 0; sb < g_scrolls_n; sb++) {
        struct g_scroll_box *sc = &g_scrolls[sb];
        int rx0, ry0, rx1, ry1, offx, offy;
        g_clip_geometry(sb + 1, &rx0, &ry0, &rx1, &ry1, &offx, &offy);
        int bx = sc->x - (offx - sc->sx), by = sc->y - (offy - sc->sy);
        if (sc->bars_y && x >= bx + sc->w - 8 && x < bx + sc->w && qy >= by && qy < by + sc->h) {
            g_scroll_focus = sb;
            gfx_scrollbox_drag_begin(sb, qy, by);
            render_screen();
            return 1;
        }
        if (sc->bars_x && qy >= by + sc->h - 8 && qy < by + sc->h && x >= bx && x < bx + sc->w - (sc->bars_y ? 8 : 0)) {
            int maxsx = sc->content_w - sc->w;
            int sx = sc->sx + (x < bx + sc->w / 2 ? -sc->w / 2 : sc->w / 2);
            if (sx < 0) sx = 0;
            if (sx > maxsx) sx = maxsx;
            sc->sx = sx;
            g_scroll_sx[sb] = sx;
            char wl[96];
            unsigned wn = app(wl, 0, "browser: scrollbox ", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)(sb + 1), sizeof wl);
            wn = app(wl, wn, " hscroll=", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)sx, sizeof wl);
            wn = app(wl, wn, " max=", sizeof wl);
            wn = app_dec(wl, wn, (unsigned long)maxsx, sizeof wl);
            wl[wn++] = '\n';
            wc_write(STDOUT_FILENO, wl, wn);
            render_screen();
            return 1;
        }
        int mx, my;
        if (!g_clip_map(sb + 1, x, qy, &mx, &my)) continue;
        g_scroll_focus = sb;
        qx = mx;
        qy = my;
        scroll_clip = sb + 1;
        break;
    }
    (void)psy;
    /* <details><summary> click toggles the open state. */
    for (int i = g_det_hits_n - 1; i >= 0; i--) {
        struct g_det_hit *dh = &g_det_hits[i];
        if (qx < dh->x || qx >= dh->x + dh->w || qy < dh->y || qy >= dh->y + dh->h) continue;
        int sp = gd[dh->node].parent;
        if (sp < 0 || !gd_tag_is(sp, "details")) continue;
        int now = g_details_toggle_bit(sp);
        char lb[96];
        unsigned ln = app(lb, 0, "browser: details toggle open=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)(now ? 1 : 0), sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        g_dirty = 1;
        render_screen();
        return 1;
    }
    /* form fields / buttons */
    for (int i = 0; i < g_items_n; i++) {
        struct g_item *it = &g_items[i];
        if (it->type != GI_FIELD) continue;
        if (scroll_clip && it->clip != scroll_clip) continue;
        if (!scroll_clip && it->clip) continue;
        if (qx < it->x || qx >= it->x + it->w || qy < it->y || qy >= it->y + it->h) continue;
        int fi = it->field;
        if (fi < 0 || fi >= g_fields_n) return 1;
        struct gf_field *f = &g_fields[fi];
        if (f->kind == GFK_CHECKBOX || f->kind == GFK_RADIO) {
            field_focus = fi;
            field_active = 1;
            addr_edit = 0;
            if (f->kind == GFK_CHECKBOX) {
                f->checked = !f->checked;
            } else {
                f->checked = 1;
                for (int k = 0; k < g_fields_n; k++)
                    if (k != fi && g_fields[k].kind == GFK_RADIO &&
                        g_fields[k].form == f->form && seq(g_fields[k].name, f->name))
                        g_fields[k].checked = 0;
            }
            {
                char lb[96];
                unsigned ln = 0;
                ln = wc_app_str(lb, ln, "browser: checked field=");
                for (int k = 0; f->name[k] && ln < 80; k++) lb[ln++] = f->name[k];
                ln = wc_app_str(lb, ln, " value=");
                ln = wc_app_dec(lb, ln, (unsigned long)(f->checked ? 1 : 0));
                lb[ln++] = '\n';
                wc_write(STDOUT_FILENO, lb, ln);
            }
            g_dirty = 1;
            render_screen();
            return 1;
        }
        if (f->kind == GFK_SELECT && f->multi) {
            field_focus = fi;
            field_active = 1;
            addr_edit = 0;
            int ly = it->y + 4;
            int row = (qy - ly) / 14;
            if (qy >= ly && row >= 0 && row < f->opt_n) {
                if (click_mods & 1) f->opt_sel ^= (uint16_t)(1u << row);
                else if (click_mods & 2) {
                    int a = f->selected, b = row;
                    if (a > b) { int t = a; a = b; b = t; }
                    f->opt_sel = 0;
                    for (int k = a; k <= b && k < 16; k++) f->opt_sel |= (uint16_t)(1u << k);
                } else {
                    f->opt_sel = (uint16_t)(1u << row);
                }
                f->selected = (uint8_t)row;
                gf_validate_field(fi);
                char lb[96];
                int ln = 0;
                const char *pre = "browser: select multi ";
                while (*pre && ln < 90) lb[ln++] = *pre++;
                for (int k = 0; f->name[k] && ln < 90; k++) lb[ln++] = f->name[k];
                lb[ln++] = ' ';
                int cnt = 0;
                for (int k = 0; k < f->opt_n && k < 16; k++) if ((f->opt_sel >> k) & 1) cnt++;
                lb[ln++] = (char)('0' + (cnt % 10));
                lb[ln++] = '\n';
                wc_write(STDOUT_FILENO, lb, (unsigned)ln);
            }
            g_dirty = 1;
            render_screen();
            return 1;
        }
        if (f->kind == GFK_SELECT) {
            field_focus = fi;
            field_active = 1;
            addr_edit = 0;
            gfx_select_open(fi, GFX_PAGE_X + it->x, oy + it->y, it->w);
            return 1;
        }
        if (f->kind == GFK_FILE) {
            field_focus = fi;
            field_active = 1;
            addr_edit = 0;
            g_file_pick_fi = fi;
            gfx_file_pick_load(g_file_pick_dir[0] ? g_file_pick_dir : "/");
            g_dirty = 1;
            render_screen();
            return 1;
        }
        if (f->kind == GFK_SUBMIT || f->kind == GFK_BUTTON || f->kind == GFK_RESET) {
            if (f->kind == GFK_BUTTON) { field_focus = fi; field_active = 1; return 1; }
            if (f->kind == GFK_RESET) {
                g_forms_reset_pending = 1;
                g_dirty = 1;
                render_screen();
                return 1;
            }
            gfx_submit_form(fi, 1);
            return 1;
        }
        if (f->kind == GFK_HIDDEN) return 1;
        field_focus = fi;
        field_active = 1;
        addr_edit = 0;
        if (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD || f->kind == GFK_TEXTAREA) {
            int oldcur = f->cur;
            int ta = (f->kind == GFK_TEXTAREA);
            f->cur = (int16_t)gf_caret_at(f, (qx - it->x) - 7, (qy - it->y) - (ta ? 4 : 0), ta);
            if (click_mods & 2) { if (f->sel < 0) f->sel = (int16_t)oldcur; }
            else f->sel = -1;
            g_field_drag_fi = fi;
            g_field_drag_anchor = f->sel >= 0 ? f->sel : f->cur;
            g_field_drag_x = raw_x; g_field_drag_y = raw_y; g_field_drag_moved = 0;
        } else {
            g_field_drag_fi = -1;
        }
        scopy(status, sizeof status, "CHAMP ACTIF - ENTREE POUR VALIDER");
        g_dirty = 1;
        render_screen();
        return 1;
    }
    /* labels activate their field: for=id or a control inside the label */
    if (scroll_clip == 0) {
        for (int i = g_lbl_n - 1; i >= 0; i--) {
            struct g_lbl_hit *lh = &g_lbl_hits[i];
            if (qx < lh->x || qx >= lh->x + lh->w || qy < lh->y || qy >= lh->y + lh->h) continue;
            int fi = gf_label_field(lh->node);
            if (fi < 0) continue;
            struct gf_field *f = &g_fields[fi];
            field_focus = fi;
            field_active = 1;
            addr_edit = 0;
            g_field_drag_fi = -1;
            if (f->kind == GFK_CHECKBOX) f->checked = !f->checked;
            else if (f->kind == GFK_RADIO) {
                f->checked = 1;
                for (int k = 0; k < g_fields_n; k++)
                    if (k != fi && g_fields[k].kind == GFK_RADIO &&
                        g_fields[k].form == f->form && seq(g_fields[k].name, f->name))
                        g_fields[k].checked = 0;
            } else if (f->kind == GFK_TEXT || f->kind == GFK_PASSWORD || f->kind == GFK_TEXTAREA) {
                f->cur = (int16_t)slen(f->value);
                f->sel = -1;
            }
            char lb[96];
            int ln = 0;
            const char *pre = "browser: label click field=";
            while (*pre && ln < 90) lb[ln++] = *pre++;
            for (int k = 0; f->name[k] && ln < 90; k++) lb[ln++] = f->name[k];
            lb[ln++] = '\n';
            wc_write(STDOUT_FILENO, lb, (unsigned)ln);
            g_dirty = 1;
            if (f->kind == GFK_SELECT && !f->multi && g_field_box[fi].valid)
                gfx_select_open(fi, GFX_PAGE_X + g_field_box[fi].x,
                                oy + g_field_box[fi].y, g_field_box[fi].w);
            else
                render_screen();
            return 1;
        }
    }
    /* links (topmost first) */
    {
        char u[BR_URL_MAX];
        if (gfx_hit_link(psx, psy, u, sizeof u)) {
            if (g_hit_link_dl) {
                say_url("browser: link download ", u);
                download_url(u);
                return 1;
            }
            int nav = (starts(u, "http://") || starts(u, "https://") || starts(u, "ytq:") ||
                       starts(u, "ytsearch:") || starts(u, "about:"));
            int ulen = slen(u);
#define GFX_TAIL(t) (ulen >= (int)sizeof(t) - 1 && seq(u + ulen - ((int)sizeof(t) - 1), t))
            if (GFX_TAIL("about:vider")) {
                history_clear_all();
                return 1;
            }
            if (starts(u, "about:historique-del:")) {
                int idx = 0;
                for (const char *q = u + 21; *q >= '0' && *q <= '9'; q++)
                    idx = idx * 10 + (*q - '0');
                history_delete_idx(idx);
                return 1;
            }
            if (GFX_TAIL("about:cookie-block")) { cookie_block_action(1); return 1; }
            if (GFX_TAIL("about:cookie-unblock")) { cookie_block_action(0); return 1; }
            if (GFX_TAIL("about:cookie-clear")) { cookie_clear_action(); return 1; }
            {
                const char *tag = "about:cookie-del:";
                int tl = 17;
                for (int k = 0; k + tl <= ulen; k++) {
                    if (starts(u + k, tag)) {
                        int idx = 0;
                        for (const char *q = u + k + tl; *q >= '0' && *q <= '9'; q++)
                            idx = idx * 10 + (*q - '0');
                        cookie_delete_action(idx);
                        return 1;
                    }
                }
            }
            if (nav && ((click_mods & 3) == 3)) {
                say_url("browser: link ctrlshift ", u);
                tab_new();
                fetch_url(u, 0);
                return 1;
            }
            if (edge_error_active && seq(u, edge_error_url))
                say_url("browser: retry ", u);
            say_url("browser: link click ", u);
            if (nav && (click_mods & 1)) {
                say_url("browser: link ctrl ", u);
                tab_open_background(u);
                return 1;
            }
            if (nav && (click_mods & 2)) {
                say_url("browser: link shift ", u);
                browser_open_new_window(u);
                return 1;
            }
            if (nav)
                fetch_url(u, 0);
            return 1;
        }
    }
    /* video box */
    for (int i = 0; i < g_items_n; i++) {
        struct g_item *it = &g_items[i];
        if (it->type != GI_VIDEO) continue;
        if (x < it->x || x >= it->x + it->w || qy < it->y || qy >= it->y + it->h) continue;
        char vurl[YT_URL_MAX];
        vurl[0] = '\0';
        if (video_url[0]) scopy(vurl, sizeof vurl, video_url);
        else if (yt_stream[0]) scopy(vurl, sizeof vurl, yt_stream);
        if (vurl[0]) {
            say_url("browser: video click ", vurl);
            gfx_pump_images_pause();
            browser_play_inline(vurl, yt_audio_url);
            gfx_pump_images_resume();
        }
        return 1;
    }
    return 0;
}

/* Mouse drag inside the focused text field extends the selection from the
 * anchor set by the click (used by the main loop while the left button is
 * held). Returns 1 when the point is over the field. */
static int gfx_field_drag(int sx, int sy)
{
    if (!page_mode || addr_edit || img_mode || !field_active) return 0;
    if (g_field_drag_fi < 0 || g_field_drag_fi != field_focus || g_field_drag_fi >= g_fields_n) return 0;
    if (!g_field_drag_moved) {
        int dx = sx - g_field_drag_x, dy = sy - g_field_drag_y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx <= 2 && dy <= 2) return 1;
        g_field_drag_moved = 1;
    }
    int fi = g_field_drag_fi;
    struct gf_field *f = &g_fields[fi];
    if (f->kind != GFK_TEXT && f->kind != GFK_PASSWORD && f->kind != GFK_TEXTAREA) return 0;
    struct g_field_box *b = &g_field_box[fi];
    if (!b->valid) return 0;
    int qx = sx - GFX_PAGE_X;
    int qy = sy - (GFX_BODY_Y - g_page_scroll) - g_body_shift;
    if (qy < b->y || qy >= b->y + b->h || qx < b->x || qx >= b->x + b->w) return 0;
    int ta = (f->kind == GFK_TEXTAREA);
    int idx = gf_caret_at(f, qx - b->x - 7, qy - b->y - (ta ? 4 : 0), ta);
    if (idx != f->cur || f->sel != g_field_drag_anchor) {
        f->sel = g_field_drag_anchor;
        f->cur = (int16_t)idx;
        g_dirty = 1;
        render_screen();
    }
    return 1;
}

/* --- lazy image pump -------------------------------------------------- */
static int g_img_paused;

static void gfx_pump_images_pause(void) { g_img_paused = 1; }
static void gfx_pump_images_resume(void) { g_img_paused = 0; }

static void gfx_pump_images(void)
{
    if (g_img_paused || img_mode) return;
    if (!page_mode || fav_page || dl_open || addr_edit) return;
    if (g_pending_n <= 0) return;
    if (g_img_loads >= 24) return;
    /* Batch every pending image (within the 24-image budget) before the
     * next rebuild: one rebuild per batch instead of one per image. */
    int loaded = 0;
    int fails_before = g_img_fail_n;
    while (g_pending_n > 0 && g_img_loads < 24) {
        struct g_pending_img p = g_pending[0];
        /* drop the pending entry before loading so a failure is not retried forever */
        for (int i = 1; i < g_pending_n; i++) g_pending[i - 1] = g_pending[i];
        g_pending_n--;
        g_img_loads++;
        if (gfx_img_lookup(p.url) >= 0 || gfx_img_failed(p.url)) continue;
        if (gfx_img_load(p.url, p.maxw, p.maxh)) loaded++;
    }
    if (loaded > 0) {
        g_dirty = 1;
        render_screen();
    } else if (g_img_fail_n != fails_before) {
        render_screen(); /* repaint so the health note and log update */
    }
}

