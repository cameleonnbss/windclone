/* WindClone — Store.
 *
 * The Microsoft Store window of WindClone: a menu bar (Fichier, Affichage,
 * Aide) with real drop-down menus, a navigation rail, a search field and a
 * catalogue of the Windows 11 applications built into the kernel. Each entry
 * carries its real Windows icon from resources/icons/ and an "Ouvrir" button
 * that launches the application through the shared desktop launcher.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "storewin.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "log.h"
#include "string.h"
#include "timer.h"
#include "mouse.h"
#include "win11.h"
#include "desktop.h"
#include "version.h"

#define ST_MENU_H   30
#define ST_RAIL_W   180
#define ST_DETAIL_H 76
#define ST_QUERY_MAX 32
#define ST_CARD_H   68
#define ST_CARD_GAP 8

struct st_app {
    const char *bin;
    const char *label_key;
    enum wc_icon icon;
    int cat;        /* 1 applications, 2 jeux */
    int featured;   /* shown on the Accueil page */
    const char *desc_key;
};

static const struct st_app st_apps[] = {
    { "note",     "app_note",      WC_ICON_NOTEPAD,      1, 1, "store_desc_note" },
    { "paint",    "app_paint",     WC_ICON_PAINT_APP,    1, 1, "store_desc_paint" },
    { "calc",     "app_calc",      WC_ICON_CALC_APP,     1, 1, "store_desc_calc" },
    { "settings", "parametres",    WC_ICON_SETTINGS,     1, 1, "store_desc_settings" },
    { "imgview",  "app_photos",    WC_ICON_PHOTOS,       1, 1, "store_desc_photos" },
    { "media",    "app_media",     WC_ICON_MEDIA_APP,    1, 1, "store_desc_media" },
    { "terminal", "app_terminal",  WC_ICON_TERMINAL,     1, 1, "store_desc_terminal" },
    { "tasklist", "app_taskmgr",   WC_ICON_TASKMGR_APP,  1, 1, "store_desc_taskmgr" },
    { "wordpad",  "app_wordpad",   WC_ICON_WORDPAD_APP,  1, 1, "store_desc_wordpad" },
    { "weather",  "app_weather",   WC_ICON_WEATHER_APP,  1, 1, "store_desc_weather" },
    { "recorder", "app_recorder",  WC_ICON_RECORDER_APP, 1, 0, "store_desc_recorder" },
    { "wincraft", "app_wincraft",  WC_ICON_WINCRAFT_APP, 2, 1, "store_desc_wincraft" },
    { "doom",     "app_doom",      WC_ICON_DOOM_APP,     2, 0, "store_desc_doom" },
    { "tetris",   "app_tetris",    WC_ICON_TETRIS_APP,   2, 0, "store_desc_tetris" },
    { "solitaire","app_solitaire", WC_ICON_SOLITAIRE_APP,2, 0, "store_desc_solitaire" },
};
#define ST_N ((int)(sizeof st_apps / sizeof st_apps[0]))

static int active;
static int close_req;
static int menu_open;      /* 0 none, 1 Fichier, 2 Affichage, 3 Aide */
static int tab;            /* 0 Accueil, 1 Applications, 2 Jeux */
static int sel;
static int search_mode;
static char query[ST_QUERY_MAX];
static int query_len;
static int about_open;
static int last_click_idx;
static uint64_t last_click_tick;

static const char *const st_menu_names[3] = { "Fichier", "Affichage", "Aide" };
static const char *const st_tab_names[3] = { "Accueil", "Applications", "Jeux" };
static const char *const st_menu_keys[3] = { "store_fichier", "store_affichage", "store_aide" };
static const char *const st_tab_keys[3] = { "store_accueil", "store_applications", "store_jeux" };

static const char *st_menu_label(int m) { return tr(st_menu_keys[m]); }
static const char *st_tab_label(int t) { return tr(st_tab_keys[t]); }

static int st_fold(const char *src, char *out, int cap)
{
    int o = 0;
    for (int i = 0; src[i] && o < cap - 1; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == 0xC3 && src[i + 1]) {
            unsigned char d = (unsigned char)src[++i];
            char base = 0;
            if (d == 0x89 || d == 0xA9 || d == 0x88 || d == 0xA8 || d == 0x8A || d == 0xAA || d == 0x8B || d == 0xAB) base = 'e';
            else if (d == 0x80 || d == 0xA0 || d == 0x82 || d == 0xA2 || d == 0x84 || d == 0xA4) base = 'a';
            else if (d == 0x87 || d == 0xA7) base = 'c';
            else if (d == 0x8E || d == 0xAE || d == 0x8F || d == 0xAF) base = 'i';
            else if (d == 0x94 || d == 0xB4 || d == 0x96 || d == 0xB6) base = 'o';
            else if (d == 0x99 || d == 0xB9 || d == 0x9B || d == 0xBB || d == 0x9C || d == 0xBC) base = 'u';
            if (base) { out[o++] = base; continue; }
            c = d;
        }
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return o;
}

static int st_match_query(const struct st_app *a)
{
    if (query_len <= 0) return 1;
    char fq[ST_QUERY_MAX + 4];
    st_fold(query, fq, (int)sizeof fq);
    if (!fq[0]) return 1;
    char lab[96], fb[64];
    st_fold(tr(a->label_key), lab, (int)sizeof lab);
    st_fold(a->bin, fb, (int)sizeof fb);
    const char *hay[2];
    hay[0] = lab; hay[1] = fb;
    for (int h = 0; h < 2; h++) {
        const char *s = hay[h];
        int sl = 0;
        while (s[sl]) sl++;
        int ql = 0;
        while (fq[ql]) ql++;
        if (ql > sl) continue;
        for (int i = 0; i + ql <= sl; i++) {
            int k = 0;
            while (k < ql && s[i + k] == fq[k]) k++;
            if (k == ql) return 1;
        }
    }
    return 0;
}

static int st_visible(int *out)
{
    int n = 0;
    for (int i = 0; i < ST_N; i++) {
        const struct st_app *a = &st_apps[i];
        int show;
        if (query_len > 0)
            show = st_match_query(a);
        else if (tab == 0)
            show = a->featured;
        else if (tab == 1)
            show = a->cat == 1;
        else
            show = a->cat == 2;
        if (show && n < ST_N) out[n++] = i;
    }
    return n;
}

static void st_ensure_sel(const int *vis, int n)
{
    for (int i = 0; i < n; i++)
        if (vis[i] == sel) return;
    sel = n > 0 ? vis[0] : -1;
}

static int st_menu_x(int m)
{
    if (m == 0) return 34;
    if (m == 1) return 104;
    return 184;
}

static int st_menu_w(int m)
{
    if (m == 0) return 70;
    if (m == 1) return 80;
    return 58;
}

static int st_menu_items(int m)
{
    if (m == 0) return 2;
    if (m == 1) return 3;
    return 1;
}

static int st_drop_w(void) { return 196; }

static int st_item_y(int y, int m, int i)
{
    int yy = y + ST_MENU_H + 4 + i * 28;
    if (m == 0 && i >= 1) yy += 6;
    return yy;
}

static int st_drop_h(int m)
{
    return 8 + st_menu_items(m) * 28 + (m == 0 ? 6 : 0);
}

static void st_log(const char *a, const char *b)
{
    serial_write("store: ");
    serial_write(a);
    if (b) { serial_write(" "); serial_write(b); }
    serial_write("\n");
}

static void st_launch(int idx)
{
    if (idx < 0 || idx >= ST_N) return;
    const char *bin = st_apps[idx].bin;
    serial_write("store: launch ");
    serial_write(bin);
    serial_write("\n");
    klog("store: launch %s", bin);
    desktop_launch_app(bin);
}

static void st_select_tab(int t, const char *why)
{
    if (t < 0 || t > 2) return;
    tab = t;
    menu_open = 0;
    st_log("tab", st_tab_names[tab]);
    if (why) { serial_write("store: "); serial_write(why); serial_write("\n"); }
    int vis[ST_N];
    int n = st_visible(vis);
    st_ensure_sel(vis, n);
}

static void st_log_search(void)
{
    int vis[ST_N];
    int n = st_visible(vis);
    st_ensure_sel(vis, n);
    serial_write("store: search query='");
    serial_write(query);
    serial_write("' matches=");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}

static void st_log_select(void)
{
    if (sel < 0 || sel >= ST_N) return;
    serial_write("store: select ");
    serial_write(st_apps[sel].bin);
    serial_write("\n");
}

/* Grid geometry inside the content rectangle [x, y, w, h]. */
static void st_grid(int w, int h, int *gx, int *gy, int *cw, int *rows)
{
    int avail = w - ST_RAIL_W - 36;
    *gx = ST_RAIL_W + 18;
    *gy = 84;
    *cw = (avail - 2 * ST_CARD_GAP) / 3;
    if (*cw < 40) *cw = 40;
    int gh = (h - 84 - ST_DETAIL_H - 4) + ST_CARD_GAP;
    int r = gh / (ST_CARD_H + ST_CARD_GAP);
    if (r < 1) r = 1;
    if (r > 4) r = 4;
    *rows = r;
}

static int st_search_rect(int w, int *sx, int *sw)
{
    *sx = ST_RAIL_W + 18;
    *sw = w - *sx - 18;
    if (*sw < 60) *sw = 60;
    return 42;
}

static void st_do_menu_item(int m, int item)
{
    if (m == 0) {
        if (item == 0) {
            int vis[ST_N];
            int n = st_visible(vis);
            serial_write("store: refresh rows=");
            serial_write_dec((uint64_t)n);
            serial_write("\n");
            klog("store: refresh");
        } else {
            serial_write("store: menu fermer\n");
            close_req = 1;
        }
    } else if (m == 1) {
        if (item == 0) st_select_tab(0, "menu affichage");
        else if (item == 1) st_select_tab(1, "menu affichage");
        else if (item == 2) st_select_tab(2, "menu affichage");
    } else if (m == 2) {
        about_open = 1;
        st_log("about", NULL);
        klog("store: about");
    }
    menu_open = 0;
}

void storewin_open(void)
{
    active = 1;
    close_req = 0;
    menu_open = 0;
    about_open = 0;
    search_mode = 0;
    query[0] = '\0';
    query_len = 0;
    tab = 0;
    sel = 0;
    last_click_idx = -1;
    int vis[ST_N];
    int n = st_visible(vis);
    st_ensure_sel(vis, n);
    serial_write("store: opened\n");
    klog("store: opened");
}

void storewin_close(void)
{
    if (active)
        serial_write("store: closed\n");
    active = 0;
    close_req = 0;
    menu_open = 0;
    about_open = 0;
    search_mode = 0;
}

int storewin_active(void) { return active; }
int storewin_take_close(void) { return close_req; }

static void st_draw_menubar(int x, int y, int w)
{
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, w, ST_MENU_H, w11_layer());
    gfx_fill(x, y + ST_MENU_H - 1, w, 1, w11_border());
    gfx_blit_icon(WC_ICON_STORE, 16, x + 9, y + 7);
    for (int m = 0; m < 3; m++) {
        int rx = x + st_menu_x(m), rw = st_menu_w(m), rh = ST_MENU_H - 2;
        int hot = mx >= rx && mx < rx + rw && my >= y && my < y + rh;
        if (menu_open == m + 1)
            gfx_round_rect(rx, y + 2, rw, rh - 2, 4, w11_hover());
        else if (hot)
            gfx_round_rect(rx, y + 2, rw, rh - 2, 4, w11_hover());
        uint32_t ink = menu_open == m + 1 ? w11_accent_deep() : w11_ink();
        const char *ml = st_menu_label(m);
        gfx_text_ui_bold(rx + (rw - gfx_text_ui_bold_width(ml)) / 2,
                         y + 8, ml, ink);
        if (menu_open == m + 1)
            gfx_fill(rx + 12, y + ST_MENU_H - 3, rw - 24, 2, w11_accent());
    }
    if (query_len == 0 && menu_open == 0) {
        const char *hint = tr("store_tagline");
        int hw = gfx_text_ui_width(hint);
        if (x + w - 14 - hw > x + 250)
            gfx_text_ui(x + w - 14 - hw, y + 8, hint, w11_muted());
    }
}

static void st_draw_dropdown(int x, int y, int w, int h)
{
    (void)h;
    if (!menu_open) return;
    int m = menu_open - 1;
    int dx = x + st_menu_x(m);
    int dw = st_drop_w();
    if (dx + dw > x + w - 4) dx = x + w - 4 - dw;
    if (dx < x + 4) dx = x + 4;
    int dy = y + ST_MENU_H;
    int dh = st_drop_h(m);
    gfx_shadow_round(dx, dy, dw, dh, 7, 16, 5, 120);
    w11_box(dx, dy, dw, dh, 7, w11_card(), w11_border());
    int mx = mouse_x(), my = mouse_y();
    int n = st_menu_items(m);
    for (int i = 0; i < n; i++) {
        int iy = st_item_y(y, m, i);
        int hot = mx >= dx + 4 && mx < dx + dw - 4 && my >= iy && my < iy + 28;
        if (hot) gfx_round_rect(dx + 4, iy, dw - 8, 28, 4, w11_hover());
        const char *lbl = "";
        if (m == 0) lbl = i == 0 ? tr("store_actualiser") : tr("store_fermer");
        else if (m == 1) lbl = st_tab_label(i);
        else lbl = tr("store_about");
        uint32_t ink = w11_ink();
        if (m == 0 && i == 1) ink = w11_ink();
        gfx_text_ui(dx + 14, iy + 7, lbl, ink);
    }
    if (m == 0 && n >= 2)
        gfx_fill(dx + 8, st_item_y(y, m, 1) - 3, dw - 16, 1, w11_border());
}

static void st_draw_about(int x, int y, int w, int h)
{
    if (!about_open) return;
    gfx_blend_rect(x, y + ST_MENU_H, w, h - ST_MENU_H, gfx_rgb(0, 0, 0), 90);
    int pw = 420, ph = 206;
    if (pw > w - 24) pw = w - 24;
    if (ph > h - 24) ph = h - 24;
    int cx = x + (w - pw) / 2, cy = y + (h - ph) / 2;
    gfx_shadow_round(cx, cy, pw, ph, 10, 18, 6, 140);
    w11_box(cx, cy, pw, ph, 10, w11_card(), w11_border());
    gfx_blit_icon(WC_ICON_STORE, 48, cx + 24, cy + 24);
    gfx_text_ui_bold(cx + 86, cy + 26, "Store", w11_ink());
    gfx_text_ui(cx + 86, cy + 46, "WindClone " WC_VERSION, w11_muted());
    gfx_text_ui(cx + 24, cy + 90, tr("store_about_line1"), w11_ink());
    gfx_text_ui(cx + 24, cy + 108, tr("store_about_line2"), w11_muted());
    gfx_text_ui(cx + 24, cy + 124, tr("store_about_line3"), w11_muted());
    gfx_text_ui(cx + 24, cy + 140, tr("store_about_line4"), w11_muted());
    int bw = 96, bh = 30;
    int bx = cx + (pw - bw) / 2, by = cy + ph - 46;
    int mx = mouse_x(), my = mouse_y();
    int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
    w11_button(bx, by, bw, bh, "OK", hot, 1, 1);
}

static void st_draw_rail(int x, int y, int w, int h)
{
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, ST_RAIL_W, h, w11_side());
    gfx_fill(x + ST_RAIL_W, y, 1, h, w11_border());
    gfx_blit_icon(WC_ICON_STORE, 32, x + 16, y + 42);
    gfx_text_ui_bold(x + 56, y + 44, "Store", w11_ink());
    gfx_text_ui(x + 56, y + 62, "WindClone", w11_muted());
    for (int i = 0; i < 3; i++) {
        int rx = x + 10, rw = ST_RAIL_W - 20, ry = y + 108 + i * 42, rh = 36;
        int hot = mx >= rx && mx < rx + rw && my >= ry && my < ry + rh;
        if (tab == i) {
            gfx_round_rect(rx, ry, rw, rh, 5, w11_accent_soft());
            gfx_round_rect(rx, ry + 8, 3, rh - 16, 1, w11_accent());
        } else if (hot) {
            gfx_round_rect(rx, ry, rw, rh, 5, w11_hover());
        }
        uint32_t ink = tab == i ? w11_accent_deep() : (hot ? w11_ink() : w11_muted());
        const char *tl = st_tab_label(i);
        if (tab == i) gfx_text_ui_bold(rx + 16, ry + 10, tl, ink);
        else gfx_text_ui(rx + 16, ry + 10, tl, ink);
    }
    if (query_len > 0) {
        gfx_text_ui(x + 16, y + h - 46, tr("store_search_caption"), w11_muted());
        gfx_text_ui_ellipsis(x + 16, y + h - 28, query, ST_RAIL_W - 32, w11_ink());
    }
    (void)w;
}

static void st_draw_content(int x, int y, int w, int h)
{
    int cxp = x + ST_RAIL_W, cw_all = w - ST_RAIL_W;
    int mx = mouse_x(), my = mouse_y();
    int vis[ST_N];
    int n = st_visible(vis);
    st_ensure_sel(vis, n);

    int sx, sw;
    int sy = st_search_rect(w, &sx, &sw);
    gfx_text_ui_big(cxp + 18, y + 12, st_tab_label(tab), w11_ink());

    int sgy = sy;
    int sxg = sx + 18;
    int swg = sw - 18;
    int sfocus = search_mode;
    w11_box(sxg, sgy, swg, 30, 6, w11_field(), sfocus ? w11_accent() : w11_border());
    gfx_blit_icon(WC_ICON_SEARCH, 16, sxg + 8, sgy + 7);
    if (query_len > 0) {
        gfx_text_ui(sxg + 30, sgy + 8, query, w11_ink());
        if (sfocus) {
            int qw = gfx_text_ui_width(query);
            gfx_fill(sxg + 30 + qw + 1, sgy + 7, 1, 16, w11_ink());
        }
    } else {
        gfx_text_ui(sxg + 30, sgy + 8, sfocus ? "" : tr("store_search"),
                    w11_muted());
        if (sfocus) gfx_fill(sxg + 30, sgy + 7, 1, 16, w11_ink());
    }

    int gx, gy, cw, rows;
    st_grid(w, h, &gx, &gy, &cw, &rows);
    int max_cards = rows * 3;
    for (int i = 0; i < n && i < max_cards; i++) {
        int idx = vis[i];
        const struct st_app *a = &st_apps[idx];
        int col = i % 3, row = i / 3;
        int rx = x + gx + col * (cw + ST_CARD_GAP);
        int ry = y + gy + row * (ST_CARD_H + ST_CARD_GAP);
        int hot = mx >= rx && mx < rx + cw && my >= ry && my < ry + ST_CARD_H;
        int chosen = idx == sel;
        if (chosen)
            w11_box(rx, ry, cw, ST_CARD_H, 7, w11_accent_soft(), w11_accent());
        else if (hot)
            w11_box(rx, ry, cw, ST_CARD_H, 7, w11_hover(), w11_border_strong());
        else
            w11_box(rx, ry, cw, ST_CARD_H, 7, w11_card(), w11_border());
        gfx_blit_icon((int)a->icon, 32, rx + 10, ry + 10);
        gfx_text_ui_ellipsis(rx + 50, ry + 10, tr(a->label_key), cw - 58, w11_ink());
        gfx_text_ui(rx + 50, ry + 27, tr("store_installed"), w11_muted());
        gfx_text_ui_ellipsis(rx + 50, ry + 45, tr(a->desc_key), cw - 58, w11_muted());
    }
    if (n == 0) {
        gfx_text_ui(x + gx + 4, y + gy + 18, tr("store_no_results"), w11_muted());
    }

    /* Detail pane pinned at the bottom of the content. */
    int dy = y + h - ST_DETAIL_H;
    gfx_fill(x + ST_RAIL_W, dy, cw_all, ST_DETAIL_H, w11_layer());
    gfx_fill(x + ST_RAIL_W, dy, cw_all, 1, w11_border());
    if (n > 0 && sel >= 0) {
        const struct st_app *a = &st_apps[sel];
        gfx_blit_icon((int)a->icon, 32, x + ST_RAIL_W + 18, dy + 22);
        gfx_text_ui_bold(x + ST_RAIL_W + 62, dy + 18, tr(a->label_key), w11_ink());
        gfx_text_ui_ellipsis(x + ST_RAIL_W + 62, dy + 38, tr(a->desc_key), cw_all - 62 - 126, w11_muted());
        gfx_text_ui(x + ST_RAIL_W + 62, dy + 54, tr("store_installed"), w11_muted());
        int bw = 96, bh = 30;
        int bx = x + w - 18 - bw, by = dy + (ST_DETAIL_H - bh) / 2;
        int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
        w11_button(bx, by, bw, bh, tr("store_open"), hot, 1, 1);
    } else {
        gfx_text_ui(x + ST_RAIL_W + 18, dy + 30, tr("store_no_results"), w11_muted());
    }
}

void storewin_draw(int x, int y, int w, int h)
{
    if (!active || w < 120 || h < 120) return;
    gfx_fill(x, y, w, h, w11_bg());
    st_draw_rail(x, y + ST_MENU_H, w, h - ST_MENU_H);
    st_draw_content(x, y + ST_MENU_H, w, h - ST_MENU_H);
    st_draw_menubar(x, y, w);
    st_draw_dropdown(x, y, w, h);
    st_draw_about(x, y, w, h);
}

static int st_card_at(int x, int y, int w, int h, int mx, int my, int *vis, int *vn)
{
    int gx, gy, cw, rows;
    st_grid(w, h, &gx, &gy, &cw, &rows);
    int n = st_visible(vis);
    *vn = n;
    int max_cards = rows * 3;
    for (int i = 0; i < n && i < max_cards; i++) {
        int col = i % 3, row = i / 3;
        int rx = x + gx + col * (cw + ST_CARD_GAP);
        int ry = y + gy + row * (ST_CARD_H + ST_CARD_GAP);
        if (mx >= rx && mx < rx + cw && my >= ry && my < ry + ST_CARD_H)
            return i;
    }
    return -1;
}

void storewin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    int sx = mx - x, sy = my - y;

    if (about_open) {
        about_open = 0;
        serial_write("store: about closed\n");
        return;
    }

    /* Menu bar clicks switch or close the open drop-down. */
    if (sy >= 0 && sy < ST_MENU_H) {
        for (int m = 0; m < 3; m++) {
            int rx = st_menu_x(m), rw = st_menu_w(m);
            if (sx >= rx && sx < rx + rw) {
                if (menu_open == m + 1) {
                    menu_open = 0;
                    serial_write("store: menu closed\n");
                } else {
                    menu_open = m + 1;
                    serial_write("store: menu ");
                    serial_write(st_menu_names[m]);
                    serial_write("\n");
                    klog("store: menu %s", st_menu_names[m]);
                }
                return;
            }
        }
        menu_open = 0;
        return;
    }

    if (menu_open) {
        int m = menu_open - 1;
        int dx = x + st_menu_x(m);
        int dw = st_drop_w();
        if (dx + dw > x + w - 4) dx = x + w - 4 - dw;
        if (dx < x + 4) dx = x + 4;
        int dy = y + ST_MENU_H;
        int dh = st_drop_h(m);
        if (mx >= dx && mx < dx + dw && my >= dy && my < dy + dh) {
            int n = st_menu_items(m);
            for (int i = 0; i < n; i++) {
                int iy = st_item_y(y, m, i);
                if (my >= iy && my < iy + 28) {
                    st_do_menu_item(m, i);
                    return;
                }
            }
            return;
        }
        menu_open = 0;
        serial_write("store: menu closed\n");
        return;
    }

    int ly = y + ST_MENU_H;  /* content origin in screen coordinates */
    int cy = my - ly;

    /* Left rail navigation. */
    if (mx >= x && mx < x + ST_RAIL_W && cy >= 108 && cy < 108 + 3 * 42) {
        int i = (cy - 108) / 42;
        st_select_tab(i, NULL);
        return;
    }

    /* Search field. */
    int sqx, sqw;
    int sqy = st_search_rect(w, &sqx, &sqw);
    int sxg = x + sqx + 18, swg = sqw - 18, syg = ly + sqy;
    if (mx >= sxg && mx < sxg + swg && my >= syg && my < syg + 30) {
        search_mode = 1;
        serial_write("store: search focus\n");
        return;
    }
    search_mode = 0;

    /* Application cards. */
    int vis[ST_N], vn = 0;
    int ci = st_card_at(x, ly, w, h - ST_MENU_H, mx, my, vis, &vn);
    if (ci >= 0) {
        int idx = vis[ci];
        uint64_t now = timer_ticks();
        int dbl = (idx == last_click_idx && now - last_click_tick < 60);
        last_click_idx = idx;
        last_click_tick = now;
        sel = idx;
        st_log_select();
        if (dbl) st_launch(idx);
        return;
    }

    /* "Ouvrir" button in the detail pane. */
    int dy = ly + (h - ST_MENU_H) - ST_DETAIL_H;
    int bw = 96, bh = 30;
    int bx = x + w - 18 - bw, by = dy + (ST_DETAIL_H - bh) / 2;
    if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
        if (sel >= 0 && sel < ST_N) st_launch(sel);
        return;
    }
}

void storewin_right_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    if (about_open) { about_open = 0; return; }
    if (menu_open) { menu_open = 0; serial_write("store: menu closed\n"); return; }
    int vis[ST_N], vn = 0;
    int ci = st_card_at(x, y + ST_MENU_H, w, h - ST_MENU_H, mx, my, vis, &vn);
    if (ci >= 0) {
        sel = vis[ci];
        st_log_select();
        int idx = vis[ci];
        uint64_t now = timer_ticks();
        int dbl = (idx == last_click_idx && now - last_click_tick < 60);
        last_click_idx = idx;
        last_click_tick = now;
        if (dbl) st_launch(idx);
    }
}

void storewin_key(int ch)
{
    if (!active) return;
    if (ch == 27) {
        if (about_open) {
            about_open = 0;
            serial_write("store: about closed\n");
            return;
        }
        if (menu_open) {
            menu_open = 0;
            serial_write("store: menu closed\n");
            return;
        }
        if (search_mode && query_len > 0) {
            query[0] = '\0';
            query_len = 0;
            st_log_search();
            return;
        }
        if (search_mode) { search_mode = 0; return; }
        active = 0;
        serial_write("store: closed\n");
        klog("store: closed");
        return;
    }
    if (ch == '\t') {
        menu_open = 0;
        about_open = 0;
        search_mode = 0;
        st_select_tab((tab + 1) % 3, "tab key");
        return;
    }
    if (about_open) {
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            about_open = 0;
            serial_write("store: about closed\n");
        }
        return;
    }
    if (menu_open) {
        if (ch == '\n' || ch == '\r') {
            st_do_menu_item(menu_open - 1, 0);
        }
        return;
    }
    if (ch == '\b' || ch == 127) {
        search_mode = 1;
        if (query_len > 0) {
            query_len--;
            query[query_len] = '\0';
        }
        st_log_search();
        return;
    }
    if (ch >= 32 && ch < 127) {
        search_mode = 1;
        if (query_len < ST_QUERY_MAX - 1) {
            query[query_len++] = (char)ch;
            query[query_len] = '\0';
        }
        st_log_search();
        return;
    }

    int vis[ST_N];
    int n = st_visible(vis);
    if (n <= 0) return;
    st_ensure_sel(vis, n);
    int pos = 0;
    for (int i = 0; i < n; i++)
        if (vis[i] == sel) { pos = i; break; }
    int np = pos;
    if (ch == 0x1C) np = pos - 1;          /* left */
    else if (ch == 0x1D) np = pos + 1;     /* right */
    else if (ch == 0x1E) np = pos - 3;     /* up */
    else if (ch == 0x1F) np = pos + 3;     /* down */
    else if (ch == '\n' || ch == '\r' || ch == ' ') {
        st_launch(sel);
        return;
    } else {
        return;
    }
    if (np >= 0 && np < n && np != pos) {
        sel = vis[np];
        st_log_select();
    }
}
