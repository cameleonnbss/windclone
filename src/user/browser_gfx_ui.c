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
    char out[4095];
    unsigned on = 0;
    for (int i = 0; i < GFX_W * GFX_H; i++) {
        uint32_t c = gfx_fb[i];
        out[on++] = (char)((c >> 16) & 255);
        out[on++] = (char)((c >> 8) & 255);
        out[on++] = (char)(c & 255);
        if (on >= sizeof out - 3) {
            long w = wc_write(STDOUT_FILENO, out, on);
            if (w <= 0) return;
            on = 0;
        }
    }
    if (on > 0) wc_write(STDOUT_FILENO, out, on);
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
        gfx_fb[y * GFX_W + x] = c;
}

static void gfx_mask(int x, int y, const char *const *rows, int n, uint32_t color)
{
    for (int r = 0; r < n; r++) {
        const char *s = rows[r];
        for (int c = 0; s[c]; c++)
            if (s[c] == '#') gf_px(x + c, y + r, color);
    }
}

static const char *const ico_back[] = {
    "....##...", "...##....", "..##.....", ".##......", "##.......",
    "##.......", ".##......", "..##.....", "...##...."
};
static const char *const ico_fwd[] = {
    "...##....", "....##...", ".....##..", "......##.", ".......##",
    ".......##", "......##.", ".....##..", "....##..."
};
static const char *const ico_reload[] = {
    "..#####..", ".##...##.", "##.....##", "##.......", "##....##.",
    ".##...##.", "..#####..", "....##...", "...##...."
};
static const char *const ico_stop[] = {
    "##.....##", ".##...##.", "..##.##..", "...###...",
    "..##.##..", ".##...##.", "##.....##"
};
static const char *const ico_star[] = {
    "....#....", "...###...", "#########", ".#######.", "..#####..",
    "..##.##..", ".##...##.", ".#.....#."
};
static const char *const ico_dl[] = {
    "....#....", "....#....", ".#######.", "..#####..", "...###...",
    "....#....", ".........", "#########"
};
static const char *const ico_list[] = {
    "###.###..", "###.###..", "###.###..", ".........", "###.###..",
    "###.###..", ".........", "###.###.."
};
static const char *const ico_home[] = {
    "....##....", "...####...", "..######..", ".########.", "##########",
    "##########", "##......##", "##..##..##", "##..##..##"
};
static const char *const ico_lock[] = {
    "..###....", ".#...#...", ".#...#...", "#######..", "###.###..",
    "###.###..", "###.###..", "#######.."
};
static const char *const ico_page[] = {
    "#######..", "##...##..", "####.##..", "##...##..", "##..... .",
    "##...##..", "##...##..", "#######.."
};
static const char *const ico_play[] = {
    "##.......", "####.....", "######...", "########.", "######...",
    "####.....", "##.......", "........."
};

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
#define BR_TABP_W 28
static int tab_drag_from = -1, tab_drag_start_x, tab_drag_x, tab_drag_active;

static int tab_slot(int t, int *px, int *pw)
{
    int x = 0;
    for (int i = 0; i < t && i < tab_count; i++)
        x += tab_pinned[i] ? BR_TABP_W : 90;
    if (px) *px = x;
    int w = (t >= 0 && t < tab_count && tab_pinned[t]) ? BR_TABP_W : 90;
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
#define GFX_SUG_Y0 (GFX_BODY_Y + 22)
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
        gfx_mask(x + 1, y + 1, ico_page, 8, 0xf8fafc);
    }
}

static void gfx_draw_chrome(void)
{
    /* Tab strip: y 0..10. Pinned tabs are 28px icon slots at the left, the
     * regular tabs 90px wide with icon, title and a pin button on the active
     * one; a clickable "+" button follows the last tab. */
    gf_fill(0, 0, GFX_W, 11, 0x181c24);
    {
        int nx = 0;
        for (int t = 0; t < tab_count && t < BR_TAB_MAX; t++) {
            int x, w;
            tab_slot(t, &x, &w);
            nx = x + w;
            int active = t == tab_idx;
            gf_rrect_fill(x + 1, active ? 1 : 2, w - 2, active ? 11 : 10, 4,
                          active ? 0x343b4a : 0x222733);
            const char *tu = tab_url[t][0] ? tab_url[t] : (tab_saved[t] ? tab_store[t].url : "");
            if (tab_pinned[t]) {
                gfx_tab_icon(x + 4, 2, tu, active);
                gfx_pin_icon(x + 16, 3, active ? 0xf8fafc : 0xb6c2d4);
                if (tab_muted[t]) gf_fill(x + 11, 8, 2, 2, 0xf59e0b);
                if (active) gf_fill(x + 5, 10, w - 10, 1, CH_ACCENT);
            } else {
                gfx_tab_icon(x + 5, 2, tu, active);
                const char *tt = gfx_tab_title(t);
                int tw = w - 18 - (active ? 17 : 9);
                gfx_text_clip(x + 18, -1, tt, 0, active ? 0xf8fafc : 0xb6c2d4,
                              tw < 20 ? 20 : tw);
                if (tab_muted[t]) {
                    gf_fill(x + w - 21, 3, 3, 6, 0xf59e0b);
                    gf_fill(x + w - 16, 3, 2, 6, 0xf59e0b);
                }
                if (active) {
                    gf_fill(x + 8, 10, w - 26, 1, CH_ACCENT);
                    /* pin button at the right end of the active tab */
                    gf_rrect_fill(x + w - 15, 2, 13, 8, 3, 0x475569);
                    gfx_pin_icon(x + w - 12, 3, 0xf8fafc);
                }
            }
            /* Per-tab loading indicator: a blue segment that slides along a
             * track at the bottom of the tab while its page is in flight. */
            if (tab_loading[t] || (active && nav_loading)) {
                int bx = x + 4, bw = w - 8;
                if (bw < 6) bw = 6;
                int seg = bw / 3;
                if (seg < 4) seg = 4;
                unsigned ph = (unsigned)(wc_ticks() / 2) % 10u;
                int off = (int)(ph * (unsigned)(bw - seg) / 9u);
                gf_fill(bx, 9, bw, 1, 0x31415a);
                gf_fill(bx + off, 9, seg, 1, 0x60a5fa);
            }
        }
        /* "+" new-tab button right after the last tab */
        gf_rrect_fill(nx + 2, 2, 16, 9, 3, 0x2b3240);
        gf_fill(nx + 5, 6, 10, 1, CH_DIM);
        gf_fill(nx + 9, 3, 2, 7, CH_DIM);
        /* drag insertion marker at the slot boundary the tab would take */
        if (tab_drag_active && tab_drag_from >= 0) {
            int to = tab_drop_index(tab_drag_x, tab_drag_from);
            int tx, tw2;
            tab_slot(to, &tx, &tw2);
            if (tab_drag_x > tx + tw2 / 2) tx += tw2;
            gf_fill(tx - 1, 1, 2, 9, CH_ACCENT);
        }
    }
    /* right side of the tab strip: new-tab hint / zoom */
    if (tab_count < 4) gfx_text_clip(390, -1, "Ctrl+T nouvel onglet", 0, 0x64748b, 170);
    /* Edge-style "..." menu button at the right end of the tab strip */
    if (menu_open) gf_rrect_fill(580, 1, 28, 10, 4, 0x343b4a);
    gf_rrect_fill(586, 4, 3, 3, 1, menu_open ? CH_TEXT : 0xcbd5e1);
    gf_rrect_fill(592, 4, 3, 3, 1, menu_open ? CH_TEXT : 0xcbd5e1);
    gf_rrect_fill(598, 4, 3, 3, 1, menu_open ? CH_TEXT : 0xcbd5e1);

    /* Toolbar: y 11..21 (buttons), y 22..32 (address + favorite button). */
    gf_fill(0, 11, GFX_W, 22, CH_BG2);
    gf_fill(0, 10, GFX_W, 1, CH_LINE);
    {
        int ti = (tab_idx >= 0 && tab_idx < BR_TAB_MAX) ? tab_idx : 0;
        int can_back = hist_pos[ti] > 0;
        int can_fwd = hist_pos[ti] + 1 < hist_n[ti];
        int can_reload = !nav_loading && (current_url[0] != '\0' || addr[0] != '\0');
        uint32_t grey = 0x4b5563;
        gfx_mask(5, 12, ico_back, 9, can_back ? CH_TEXT : grey);
        gfx_mask(33, 12, ico_fwd, 9, can_fwd ? CH_TEXT : grey);
        gfx_mask(62, 12, ico_reload, 9, can_reload ? CH_TEXT : grey);
        gfx_mask(78, 13, ico_stop, 7, nav_loading ? 0xf87171 : grey);
    }
    gfx_mask(102, 12, ico_star, 8, fav_bar ? CH_ACCENT : CH_DIM);
    gfx_mask(133, 12, ico_dl, 8, dl_open ? 0xf59e0b : CH_DIM);
    gfx_mask(166, 12, ico_list, 8, fav_page ? 0xf59e0b : CH_TEXT);
    gf_draw_text(178, 11, "Favoris", 7, 0, CH_TEXT, 0, 0, 0);
    gfx_mask(220, 12, ico_home, 9, CH_TEXT);
    /* status strip on the right of the toolbar row */
    {
        char s[96];
        int sn = 0;
        if (dl_busy) {
            const char *t = "Téléchargement en cours";
            for (int i = 0; t[i] && sn < 90; i++) s[sn++] = t[i];
        } else if (fetch_done && page_mode) {
            const char *k = "HTTP";
            if (current_secure) k = "HTTPS";
            for (int i = 0; k[i]; i++) s[sn++] = k[i];
            if (!fetch_ok) s[sn++] = ' ';
            if (!fetch_ok) s[sn++] = '!';
            if (fetch_code > 0) {
                char d[12]; int dn = 0, v = fetch_code;
                if (v == 0) d[dn++] = '0';
                while (v > 0 && dn < 11) { d[dn++] = (char)('0' + v % 10); v /= 10; }
                s[sn++] = ' ';
                while (dn > 0) s[sn++] = d[--dn];
            }
            if (fetch_ok) {
                unsigned long kb = (fetch_bytes + 512) / 1024;
                char d[16]; int dn = 0;
                if (kb == 0) d[dn++] = '0';
                while (kb > 0 && dn < 15) { d[dn++] = (char)('0' + kb % 10); kb /= 10; }
                s[sn++] = ' '; s[sn++] = ' '; /* sep */
                s[sn++] = ' ';
                while (dn > 0) s[sn++] = d[--dn];
                s[sn++] = 'k';
                s[sn++] = 'o';
                if (fetch_ms > 0) {
                    char t[16]; int tn = 0; unsigned long ms = fetch_ms;
                    while (ms > 0 && tn < 15) { t[tn++] = (char)('0' + ms % 10); ms /= 10; }
                    s[sn++] = ' ';
                    while (tn > 0) s[sn++] = t[--tn];
                    s[sn++] = 'm'; s[sn++] = 's';
                }
            } else if (fetch_stage) {
                const char *sl = stage_label(fetch_stage);
                s[sn++] = ' ';
                for (int i = 0; sl[i] && sn < 90; i++) s[sn++] = sl[i];
            }
        } else if (status[0]) {
            for (int i = 0; status[i] && sn < 90; i++) s[sn++] = status[i];
        } else {
            const char *h = current_secure ? "Connexion chiffree" : "WindClone";
            for (int i = 0; h[i]; i++) s[sn++] = h[i];
        }
        s[sn] = '\0';
        gfx_text_clip(244, 11, s, 0, current_secure ? 0x86efac : CH_DIM, 362);
    }
    /* address pill */
    gf_rrect_fill(4, 22, 326, 11, 5, 0x11151d);
    gf_rrect_border(4, 22, 326, 11, 5, 1, addr_edit ? CH_ACCENT : 0x3a4354);
    gfx_mask(10, 23, current_secure ? ico_lock : ico_page, 8,
             current_secure ? 0x86efac : CH_DIM);
    {
        const char *u = addr;
        if (!addr[0] && current_url[0]) u = current_url;
        if (!u[0]) u = "about:home";
        int ul = slen(u);
        int maxw = 282;
        if (addr_edit) {
            /* show tail so the caret is always visible */
            int start = 0;
            while (start < ul && gf_text_w(u + start, ul - start, 0, 0) > maxw - 8) start++;
            gf_draw_text(24, 21, u + start, ul - start, 0, 0xf8fafc, 0, 0, 0);
            int cw = gf_text_w(u + start, ul - start, 0, 0);
            gf_fill(24 + cw + 1, 23, 1, 9, CH_ACCENT);
        } else {
            gfx_text_clip(24, 21, u, 0, 0xe2e8f0, maxw);
        }
    }
    /* favourite action area (legacy click zone starts at x=336) */
    gf_rrect_fill(338, 22, 84, 11, 5, 0x343b4a);
    gf_rrect_border(338, 22, 84, 11, 5, 1, 0x465066);
    gfx_mask(345, 24, ico_star, 8, 0xfbbf24);
    gf_draw_text(358, 21, "Favori", 6, 0, CH_TEXT, 0, 0, 0);
    /* zoom indicator on the right */
    {
        char zb[20]; int zn = 0;
        int v = zoom_pct;
        char d[8]; int dn = 0;
        if (v == 0) d[dn++] = '0';
        while (v > 0 && dn < 7) { d[dn++] = (char)('0' + v % 10); v /= 10; }
        while (dn > 0) zb[zn++] = d[--dn];
        zb[zn++] = '%';
        gf_draw_text(GFX_W - 14 - zn * 6, 21, zb, zn, 0, CH_DIM, 0, 0, 0);
    }

    /* Status strip: y 33..43 */
    gf_fill(0, 33, GFX_W, 11, 0x222731);
    if (dl_open) {
        char dh[96]; int dn = 0;
        const char *ds = "Téléchargements";
        for (int i = 0; ds[i]; i++) dh[dn++] = ds[i];
        dh[dn++] = ' '; dh[dn++] = '-'; dh[dn++] = ' ';
        dn = (int)app_dec(dh, (unsigned)dn, (unsigned long)dl_n, sizeof dh);
        const char *hint = " fichier(s)  -  clic: ouvrir  -  J / Échap: fermer";
        for (int i = 0; hint[i] && dn < 90; i++) dh[dn++] = hint[i];
        dh[dn] = '\0';
        gfx_text_clip(8, 32, dh, 0, 0xfbbf24, 560);
    } else if (find_open) {
        gf_rrect_fill(380, 34, 224, 9, 4, 0x11151d);
        char fb[96]; int fn2 = 0;
        const char *pre = "Trouver: ";
        for (int i = 0; pre[i]; i++) fb[fn2++] = pre[i];
        for (int i = 0; find_query[i] && fn2 < 70; i++) fb[fn2++] = find_query[i];
        if (find_count > 0) {
            fb[fn2++] = ' '; fb[fn2++] = ' ';
            char d[10]; int dn = 0, v = find_idx + 1;
            while (v > 0 && dn < 9) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) fb[fn2++] = d[--dn];
            fb[fn2++] = '/';
            dn = 0; v = find_count;
            while (v > 0 && dn < 9) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) fb[fn2++] = d[--dn];
        }
        fb[fn2] = '\0';
        gfx_text_clip(386, 32, fb, 0, 0xfbbf24, 212);
    } else if (dl_busy) {
        const char *st = status[0] ? status : "Téléchargement";
        gfx_text_clip(8, 32, st, 0, dl_paused ? 0xfbbf24 : 0x94a3b8, 230);
        gf_rrect_fill(242, 34, 62, 10, 3, dl_paused ? 0x16a34a : 0xf59e0b);
        const char *pl = dl_paused ? "REPRISE" : "PAUSE";
        int plw = (int)slen(pl);
        gf_draw_text(242 + (62 - plw * 6) / 2, 33, pl, plw, 0, 0xffffff, 1, 0, 0);
        gf_rrect_fill(306, 34, 64, 10, 3, 0xdc2626);
        gf_draw_text(306 + (64 - 7 * 6) / 2, 33, "ANNULER", 7, 0, 0xffffff, 1, 0, 0);
    } else {
        const char *st = status[0] ? status : "PAGE CHARGEE";
        gfx_text_clip(8, 32, st, 0, 0x94a3b8, 330);
        if (g_page_h > GFX_BODY_H && page_mode) {
            /* scroll position hint */
            char sb[40]; int sn = 0;
            const char *l = "Défilement ";
            for (int i = 0; l[i]; i++) sb[sn++] = l[i];
            char d[10]; int dn = 0; int v = scroll * 11 + GFX_BODY_H;
            if (v > g_page_h) v = g_page_h;
            if (v == 0) d[dn++] = '0';
            while (v > 0 && dn < 9) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) sb[sn++] = d[--dn];
            sb[sn++] = '/';
            dn = 0; v = g_page_h;
            while (v > 0 && dn < 9) { d[dn++] = (char)('0' + v % 10); v /= 10; }
            while (dn > 0) sb[sn++] = d[--dn];
            sb[sn++] = ' ';
            sb[sn++] = 'p'; sb[sn++] = 'x';
            gf_draw_text(440, 32, sb, sn, 0, 0x64748b, 0, 0, 0);
        }
    }

    /* Favourites bar: y 44..54 */
    gf_fill(0, 44, GFX_W, 11, 0x1f242d);
    gf_fill(0, 43, GFX_W, 1, CH_LINE);
    if (fav_bar) {
        if (fav_n == 0) {
            gf_draw_text(8, 43, "Aucun favori - Ctrl+D pour ajouter cette page", 46, 0, 0x64748b, 0, 0, 0);
        } else {
            for (int i = 0; i < fav_n && i < 4; i++) {
                int x = i * 90 + 2;
                gf_rrect_fill(x, 45, 86, 9, 3, 0x2a303c);
                gf_rrect_fill(x + 4, 48, 4, 4, 1, CH_ACCENT);
                const char *tt = fav_title[i][0] ? fav_title[i] : favs[i];
                gfx_text_clip(x + 11, 43, tt, 0, 0xcbd5e1, 70);
            }
        }
    }
    gf_fill(0, 54, GFX_W, 1, CH_LINE);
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
        gf_draw_text(14, GFX_BODY_Y, tb, tn, 1, 0x1f2328, 1, 0, 0);
        int bx = 14, by = GFX_BODY_Y + 16, bw = 250, bh = 8;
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
        gf_rrect_fill(14, GFX_BODY_Y + 28, 62, 11, 4, dl_paused ? 0x16a34a : 0xf59e0b);
        const char *pl2 = dl_paused ? "REPRISE" : "PAUSE";
        int pl2w = (int)slen(pl2);
        gf_draw_text(14 + (62 - pl2w * 6) / 2, GFX_BODY_Y + 28, pl2, pl2w, 0, 0xffffff, 1, 0, 0);
        gf_rrect_fill(84, GFX_BODY_Y + 28, 64, 11, 4, 0xdc2626);
        gf_draw_text(84 + (64 - 7 * 6) / 2, GFX_BODY_Y + 28, "ANNULER", 7, 0, 0xffffff, 1, 0, 0);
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
        gf_rrect_fill(6, y + 1, 28, 9, 3, 0xe0e7ef);
        gf_draw_text(9, y - 1, "Ouvrir", 6, 0, 0x0969da, 0, 0, 0);
        char nb[48];
        int nn = 0;
        const char *nm = dl_name[i];
        for (int k = 0; nm[k] && k < 34; k++) nb[nn++] = nm[k];
        nb[nn] = '\0';
        gf_draw_text(42, y - 1, nb, nn, 1, 0x1f2328, 1, 0, 0);
        char sz[24]; int sn = 0;
        unsigned long v = dl_size[i];
        char d[20]; int dn = 0;
        if (v == 0) d[dn++] = '0';
        while (v > 0 && dn < 19) { d[dn++] = (char)('0' + v % 10); v /= 10; }
        while (dn > 0) sz[sn++] = d[--dn];
        sz[sn++] = ' '; sz[sn++] = 'o';
        gf_draw_text(280, y - 1, sz, sn, 0, 0x57606a, 0, 0, 0);
        if (dl_date[i][0]) gf_draw_text(340, y - 1, dl_date[i], slen(dl_date[i]), 0, 0x6e7781, 0, 0, 0);
        if (dl_size[i] > 0) gf_draw_text(474, y - 1, "TERMINE", 7, 0, 0x1a7f37, 1, 0, 0);
        else gf_draw_text(474, y - 1, "VIDE", 4, 0, 0xb45309, 1, 0, 0);
        gf_rrect_fill(GFX_W - 60, y + 1, 54, 9, 3, 0xfde8e8);
        gf_draw_text(GFX_W - 55, y - 1, "Supprimer", 9, 0, 0xcf222e, 1, 0, 0);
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
        char r[24]; int rn = 0;
        rn = (int)app_dec(r, 0, (unsigned long)find_count, sizeof r);
        rn = (int)app(r, (unsigned)rn, " résultat(s)", (unsigned)sizeof r);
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
    gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, 0x11151d);
    struct gfx_sug s[GFX_SUG_MAX];
    int n = gfx_sug_build(s, GFX_SUG_MAX);
    gf_draw_text(16, GFX_BODY_Y + 5, "Suggestions", 11, 0, 0x94a3b8, 0, 0, 0);
    for (int i = 0; i < n; i++) {
        int y = GFX_SUG_Y0 + i * GFX_SUG_H;
        if (i == 0) {
            gf_rrect_fill(12, y, GFX_W - 24, 20, 6, 0x27364d);
            gf_rrect_border(12, y, GFX_W - 24, 20, 6, 1, CH_ACCENT);
        } else {
            gf_fill(20, y + 20, GFX_W - 40, 1, 0x222b3a);
        }
        gfx_mask(22, y + 6, ico_page, 8, i == 0 ? 0x93c5fd : 0x64748b);
        gfx_text_clip(38, y + 2, s[i].title, 1, i == 0 ? 0xf8fafc : 0xcbd5e1, 282);
        gfx_text_clip(332, y + 4, s[i].url, 0, i == 0 ? 0x93c5fd : 0x64748b, 270);
    }
    if (n == 0) {
        const char *msg = "Aucune suggestion - Entree pour charger l'adresse.";
        gf_draw_text(20, GFX_BODY_Y + 34, msg, slen(msg), 1, 0x64748b, 0, 0, 0);
    }
    const char *hint = "Clic: ouvrir une suggestion  -  Entree: charger  -  Tab: revenir a la page  -  Echap: page";
    gf_draw_text(16, GFX_H - 22, hint, slen(hint), 0, 0x64748b, 0, 0, 0);
}

static int gfx_sug_click(int x, int y)
{
    struct gfx_sug s[GFX_SUG_MAX];
    int n = gfx_sug_build(s, GFX_SUG_MAX);
    if (x < 12 || x >= GFX_W - 12 || y < GFX_SUG_Y0) return 0;
    int idx = (y - GFX_SUG_Y0) / GFX_SUG_H;
    if (idx < 0 || idx >= n) return 0;
    char u[BR_URL_MAX];
    scopy(u, sizeof u, s[idx].url);
    addr_edit = 0;
    page_mode = 1;
    dl_open = 0;
    scopy(addr, sizeof addr, u);
    addr_len = slen(addr);
    say_url("browser: suggestion click ", u);
    fetch_url(u, 0);
    return 1;
}

#define GFX_MENU_W 196
#define GFX_MENU_X (GFX_W - GFX_MENU_W - 8)
#define GFX_MENU_Y 12
#define GFX_MENU_ROW 21
#define GFX_MENU_N 9
#define GFX_MENU_H (GFX_MENU_N * GFX_MENU_ROW + 8)
static const char *const gfx_menu_label[GFX_MENU_N] = {
    "Nouvel onglet", "Favoris", "Historique", "Telechargements",
    "Mode lecture", "Zoom +", "Zoom -", "Plein ecran", "Cookies"
};
static const char *const gfx_menu_key[GFX_MENU_N] = {
    "Ctrl+T", "", "", "Ctrl+J", "F9", "Ctrl++", "Ctrl+-", "F11", ""
};

static void menu_toggle(void)
{
    popup_open = 0;
    menu_open = !menu_open;
    log_str(menu_open ? "browser: menu open" : "browser: menu close", "");
    render_screen();
}

static void gfx_draw_menu(void)
{
    gf_clip_reset();
    int x = GFX_MENU_X, y = GFX_MENU_Y, w = GFX_MENU_W, h = GFX_MENU_H;
    gf_rrect_fill(x + 3, y + 4, w, h, 8, 0x0b0f16);
    gf_rrect_fill(x, y, w, h, 8, 0x232a36);
    gf_rrect_border(x, y, w, h, 8, 1, 0x4b5568);
    for (int i = 0; i < GFX_MENU_N; i++) {
        int ry = y + 4 + i * GFX_MENU_ROW;
        const char *label = gfx_menu_label[i];
        int col = CH_TEXT;
        if (i == 4 && reader_mode) { label = "Quitter lecture"; col = 0xfbbf24; }
        gf_draw_text(x + 12, ry + 6, label, slen(label), 1, col, 0, 0, 0);
        const char *k = gfx_menu_key[i];
        if (k[0]) {
            int kw = gf_text_w(k, slen(k), 0, 0);
            gf_draw_text(x + w - 12 - kw, ry + 6, k, slen(k), 0, 0x7c8aa0, 0, 0, 0);
        }
        if (i + 1 < GFX_MENU_N) gf_fill(x + 10, ry + GFX_MENU_ROW - 1, w - 20, 1, 0x30394a);
    }
}

static int gfx_menu_click(int x, int y)
{
    if (!menu_open) return 0;
    int idx = -1;
    if (x >= GFX_MENU_X && x < GFX_MENU_X + GFX_MENU_W &&
        y >= GFX_MENU_Y + 4 && y < GFX_MENU_Y + 4 + GFX_MENU_N * GFX_MENU_ROW)
        idx = (y - (GFX_MENU_Y + 4)) / GFX_MENU_ROW;
    menu_open = 0;
    if (idx < 0) {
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
    else if (idx == 4) reader_toggle();
    else if (idx == 5) zoom_step(1);
    else if (idx == 6) zoom_step(-1);
    else if (idx == 7) fullscreen_toggle();
    else if (idx == 8) cookie_page();
    render_screen();
    return 1;
}

#define POPUP_W 176
#define POPUP_ROW 16
static int gfx_popup_rows(void) { return popup_kind == 1 ? 5 : 3; }
static int gfx_popup_height(void) { return gfx_popup_rows() * POPUP_ROW + 8; }

static const char *gfx_popup_label(int i)
{
    if (popup_kind == 1) {
        static const char *const tab_labels[5] = {
            "Nouvel onglet", "Couper le son", "Epingler l'onglet",
            "Fermer les autres onglets", "Fermer l'onglet"
        };
        if (i == 1) return tab_muted[popup_tab] ? "Retablir le son" : "Couper le son";
        if (i == 2) return tab_pinned[popup_tab] ? "Desepingler l'onglet" : "Epingler l'onglet";
        return tab_labels[i];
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
    if (popup_x + POPUP_W > GFX_W - 2) popup_x = GFX_W - 2 - POPUP_W;
    if (popup_y + gfx_popup_height() > GFX_H - 2) popup_y = GFX_H - 2 - gfx_popup_height();
    if (popup_x < 2) popup_x = 2;
    if (popup_y < 2) popup_y = 2;
}

static void gfx_draw_popup(void)
{
    gf_clip_reset();
    int x = popup_x, y = popup_y, w = POPUP_W, h = gfx_popup_height();
    gf_rrect_fill(x + 3, y + 4, w, h, 6, 0x0b0f16);
    gf_rrect_fill(x, y, w, h, 6, 0x232a36);
    gf_rrect_border(x, y, w, h, 6, 1, 0x4b5568);
    int n = gfx_popup_rows();
    for (int i = 0; i < n; i++) {
        int ry = y + 4 + i * POPUP_ROW;
        const char *label = gfx_popup_label(i);
        gf_draw_text(x + 10, ry + 3, label, slen(label), 1, CH_TEXT, 0, 0, 0);
        if (i + 1 < n) gf_fill(x + 8, ry + POPUP_ROW - 1, w - 16, 1, 0x30394a);
    }
}

static int gfx_popup_click(int x, int y)
{
    if (!popup_open) return 0;
    int n = gfx_popup_rows();
    int idx = -1;
    if (x >= popup_x && x < popup_x + POPUP_W &&
        y >= popup_y + 4 && y < popup_y + 4 + n * POPUP_ROW)
        idx = (y - (popup_y + 4)) / POPUP_ROW;
    int kind = popup_kind;
    int t = popup_tab;
    popup_open = 0;
    if (idx < 0) {
        log_str(kind == 1 ? "browser: tab menu close" : "browser: address menu close", "");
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

static int gfx_present(void)
{
    if (img_mode && img_loaded) return 0;
    if (!gfx_win_ok()) return 0;
    gfx_build_if_needed();
    gf_clip_reset();
    gf_fill(0, 0, GFX_W, GFX_H, CH_BG);
    gfx_draw_chrome();
    int sp = scroll * 11;
    if (page_mode && !fav_page && !dl_open) {
        int maxs = g_page_h - GFX_BODY_H;
        if (maxs < 0) maxs = 0;
        if (sp > maxs) sp = maxs;
        if (sp < 0) sp = 0;
    }
    gf_clip_set(0, GFX_BODY_Y, GFX_W, GFX_H);
    if (dl_open) {
        gfx_draw_downloads();
    } else if (fav_page && page_mode) {
        gfx_draw_favorites();
    } else if (page_mode) {
        gf_fill(0, GFX_BODY_Y, GFX_W, GFX_BODY_H, g_page_bg);
        if (g_site_kind == 1) {
            gfx_site_paint_custom(GFX_BODY_Y - sp);
        } else if (g_site_kind == 2) {
            gfx_site_paint_blob_header(GFX_BODY_Y - sp);
            g_paint_items(0, GFX_BODY_Y - sp + g_body_shift, sp);
        } else {
            g_paint_items(0, GFX_BODY_Y - sp, sp);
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
    if (menu_open) gfx_draw_menu();
    if (popup_open) gfx_draw_popup();
    gf_clip_set(0, 0, GFX_W, GFX_H);
    gfx_emit_frame();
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

static void gfx_hover_update(const struct wc_pointer_info *pi)
{
    if (!page_mode || fav_page || dl_open || addr_edit || img_mode || g_site_kind || field_active) {
        if (g_hover_node != -1 && page_mode) {
            g_hover_node = -1;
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
    int inside = (y >= GFX_BODY_Y && y < GFX_H && pi->x >= 0 && pi->x < GFX_W);
    int py = y - GFX_BODY_Y + sp;
    if (pi->x != g_hover_last_x || y != g_hover_last_y) {
        g_hover_last_x = pi->x;
        g_hover_last_y = y;
        int nh = inside ? g_hover_at(pi->x, py) : -1;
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
static int gfx_hit_link(int x, int qy, char *out, int cap)
{
    if (x < 0 || x >= GFX_W) return 0;
    for (int i = g_hits_n - 1; i >= 0; i--) {
        struct g_hit *h = &g_hits[i];
        if (h->link >= g_hrefs_n) continue;
        if (x >= h->x && x < h->x + h->w && qy >= h->y && qy < h->y + h->h) {
            if (out && cap > 0) scopy(out, cap, g_hrefs[h->link]);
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
    if (x < 0 || y < GFX_BODY_Y || x >= GFX_W || y >= GFX_H) return 0;
    if (dl_open || fav_page || g_site_kind) return 0;
    if (g_dirty) gfx_build_if_needed();
    int sp = scroll * 11;
    int oy = GFX_BODY_Y - sp;
    int qy = y - oy - g_body_shift;
    return gfx_hit_link(x, qy, out, cap);
}

static int gfx_click(int x, int y)
{
    if (img_mode) return 0;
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
            /* the legacy remove zone starts at column 56 (x=336); the red
               Retirer button sits there so the visual and the zone agree. */
            if (x >= 336) { fav_remove(row); return 1; }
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
    int sp = scroll * 11;
    int oy = GFX_BODY_Y - sp;
    int py = y - oy;
    if (g_site_kind) {
        int by = y - GFX_BODY_Y + sp;
        if (gfx_site_click_custom(x, by)) return 1;
        if (g_site_kind == 1) return 1;
    }
    int qy = py - g_body_shift;
    /* form fields / buttons */
    for (int i = 0; i < g_items_n; i++) {
        struct g_item *it = &g_items[i];
        if (it->type != GI_FIELD) continue;
        if (x < it->x || x >= it->x + it->w || qy < it->y || qy >= it->y + it->h) continue;
        int kind = it->flags;
        if (kind == 0) {
            int fi = it->field;
            if (fi < 0xFFF0 && fi >= 0 && fi < BR_FIELD_MAX) {
                field_focus = fi;
                field_active = 1;
                addr_edit = 0;
                scopy(status, sizeof status, "CHAMP ACTIF - ENTREE POUR VALIDER");
                render_screen();
            }
            return 1;
        }
        if (kind == 10 || kind == 11 || kind == 14 || kind == 15) {
            if (kind == 14 || kind == 15) return 1;
            submit_form();
            return 1;
        }
        return 1;
    }
    /* links (topmost first) */
    {
        char u[BR_URL_MAX];
        if (gfx_hit_link(x, qy, u, sizeof u)) {
            int nav = (starts(u, "http://") || starts(u, "https://") || starts(u, "ytq:") ||
                       starts(u, "ytsearch:") || starts(u, "about:"));
            int ulen = slen(u);
#define GFX_TAIL(t) (ulen >= (int)sizeof(t) - 1 && seq(u + ulen - ((int)sizeof(t) - 1), t))
            if (GFX_TAIL("about:vider")) {
                recent_n = 0;
                ini_save();
                log_str("browser: history page ", "0");
                history_page();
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

/* --- lazy image pump -------------------------------------------------- */
static int g_img_paused;

static void gfx_pump_images_pause(void) { g_img_paused = 1; }
static void gfx_pump_images_resume(void) { g_img_paused = 0; }

static void gfx_pump_images(void)
{
    if (g_img_paused || img_mode) return;
    if (!page_mode || fav_page || dl_open || addr_edit) return;
    if (g_pending_n <= 0) return;
    if (g_img_loads >= 12) return;
    struct g_pending_img p;
    p = g_pending[0];
    /* drop the pending entry before loading so a failure is not retried forever */
    for (int i = 1; i < g_pending_n; i++) g_pending[i - 1] = g_pending[i];
    g_pending_n--;
    if (gfx_img_lookup(p.url) >= 0 || gfx_img_failed(p.url)) return;
    gfx_img_load(p.url, p.maxw, p.maxh);
    g_img_loads++;
    g_dirty = 1;
    render_screen();
}

