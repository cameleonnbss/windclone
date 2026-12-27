/* Site-specific graphical layouts for the WindClone browser.
 * Included from browser.c after browser_gfx_ui.c. It draws GitHub, YouTube
 * and the Google sign-in card with the primitives from browser_gfx.c while
 * the classic text pipeline keeps its links and logs for compatibility. */

enum {
    SITE_NONE = 0, SITE_YT_HOME, SITE_YT_WATCH, SITE_GOOGLE,
    SITE_GH_HOME, SITE_GH_REPO, SITE_GH_BLOB, SITE_GH_ISSUES, SITE_GH_RELEASES
};

/* Custom layouts use the page width: the left 34px rail is reserved. */
#define SITE_W GFX_PAGE_W
#define SITE_HIT_MAX 56
#define SITE_YT_MAX 9
#define SITE_GH_MAX 36

struct site_hit { int x, y, w, h, action, aux; char url[BR_URL_MAX]; };
static struct site_hit s_hits[SITE_HIT_MAX];
static int s_hits_n;
static int s_oy;
static int s_page_kind;
static char s_last_url[BR_URL_MAX];
static char s_yt_query[120];
static int s_yt_qlen;
static int s_yt_search_open;

struct site_vid {
    char vid[16];
    char thumb[BR_URL_MAX];
    char title[120];
    char chan[80];
};
static struct site_vid s_vids[SITE_YT_MAX];
static int s_vid_n;

struct site_row {
    char label[80];
    char url[BR_URL_MAX];
    char extra[24];
    int dir;
};
static struct site_row s_gh_files[SITE_GH_MAX];
static int s_gh_file_n;
static struct site_row s_gh_items[SITE_GH_MAX];
static int s_gh_item_n;
static char s_owner[64], s_reponame[64], s_repo[140];
static char s_base[BR_URL_MAX], s_filepath[120];

struct site_gfield { char label[80]; int pass; int field; };
static struct site_gfield s_gfields[4];
static int s_gfield_n;
static char s_g_error[180];
static char s_g_btn[80];
static char s_g_link[BR_URL_MAX];
static int s_g_card_y, s_g_card_h;

/* --- small text and string helpers ------------------------------------ */
static int site_contains(const char *s, const char *w)
{
    int wl = slen(w);
    if (wl <= 0) return 1;
    for (; *s; s++) {
        int k = 0;
        while (k < wl && s[k] == w[k]) k++;
        if (k == wl) return 1;
    }
    return 0;
}

static int site_icontains(const char *s, const char *w)
{
    int wl = slen(w);
    if (wl <= 0) return 1;
    for (; *s; s++) {
        int k = 0;
        while (k < wl) {
            char a = s[k], b = w[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            k++;
        }
        if (k == wl) return 1;
    }
    return 0;
}

static void site_cat(char *d, int cap, const char *s)
{
    int n = slen(d);
    int i = 0;
    while (s[i] && n < cap - 1) d[n++] = s[i++];
    d[n] = '\0';
}

static void site_trim(char *s)
{
    int n = slen(s), a = 0, b = n;
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    int o = 0;
    while (a < b) s[o++] = s[a++];
    s[o] = '\0';
}

static void site_fit_ellip(int x, int y, int maxw, const char *s, int font,
                           uint32_t color, int bold)
{
    int n = slen(s);
    int fit = 0;
    for (int i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        int adv = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + adv > n) break;
        if (gf_text_w(s, i + adv, font, bold) > maxw) break;
        fit = i + adv;
        i += adv;
    }
    if (fit >= n) {
        gf_draw_text(x, y, s, n, font, color, bold, 0, 0);
        return;
    }
    char buf[260];
    int dotw = gf_text_w("...", 3, font, bold);
    int f2 = 0;
    for (int i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        int adv = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + adv > n) break;
        if (gf_text_w(s, i + adv, font, bold) > maxw - dotw) break;
        f2 = i + adv;
        i += adv;
    }
    if (f2 > 250) f2 = 250;
    for (int i = 0; i < f2; i++) buf[i] = s[i];
    buf[f2] = '.'; buf[f2 + 1] = '.'; buf[f2 + 2] = '.';
    gf_draw_text(x, y, buf, f2 + 3, font, color, bold, 0, 0);
}

static void site_draw_lines(int x, int y, int maxw, const char *s, int max_lines,
                            int font, uint32_t color, int bold, int lh)
{
    int n = slen(s), pos = 0;
    for (int l = 0; l < max_lines && pos < n; l++) {
        while (pos < n && (s[pos] == ' ' || s[pos] == '\n' || s[pos] == '\r' || s[pos] == '\t')) pos++;
        if (pos >= n) break;
        if (l == max_lines - 1) {
            site_fit_ellip(x, y, maxw, s + pos, font, color, bold);
            return;
        }
        int fit = 0;
        for (int i = pos; i < n;) {
            unsigned char c = (unsigned char)s[i];
            int adv = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            if (i + adv > n) break;
            if (gf_text_w(s + pos, i + adv - pos, font, bold) > maxw) break;
            fit = i + adv - pos;
            i += adv;
        }
        if (fit <= 0) break;
        if (pos + fit < n) {
            int sp = fit;
            while (sp > 0 && s[pos + sp - 1] != ' ') sp--;
            if (sp > 4) fit = sp;
        }
        while (fit > 0 && s[pos + fit - 1] == ' ') fit--;
        if (fit <= 0) break;
        gf_draw_text(x, y, s + pos, fit, font, color, bold, 0, 0);
        pos += fit;
        y += lh;
    }
}

static void site_fit_center(int y, int maxw, const char *s, int font,
                            uint32_t color, int bold)
{
    int n = slen(s);
    int fit = 0;
    for (int i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        int adv = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + adv > n) break;
        if (gf_text_w(s, i + adv, font, bold) > maxw) break;
        fit = i + adv;
        i += adv;
    }
    if (fit <= 0) return;
    if (fit < n) {
        char buf[180];
        int keep = fit > 170 ? 170 : fit;
        for (int i = 0; i < keep; i++) buf[i] = s[i];
        buf[keep] = '.'; buf[keep + 1] = '.'; buf[keep + 2] = '.';
        int tw = gf_text_w(buf, keep + 3, font, bold);
        int x = (SITE_W - tw) / 2;
        if (x < 4) x = 4;
        gf_draw_text(x, y, buf, keep + 3, font, color, bold, 0, 0);
        return;
    }
    int tw = gf_text_w(s, fit, font, bold);
    int x = (SITE_W - tw) / 2;
    if (x < 4) x = 4;
    gf_draw_text(x, y, s, fit, font, color, bold, 0, 0);
}

static void site_hit_add(int x, int ys, int w, int h, int action, int aux, const char *url)
{
    if (s_hits_n >= SITE_HIT_MAX) return;
    struct site_hit *hh = &s_hits[s_hits_n++];
    hh->x = x; hh->y = ys - s_oy; hh->w = w; hh->h = h;
    hh->action = action; hh->aux = aux;
    hh->url[0] = '\0';
    if (url && url[0]) scopy(hh->url, sizeof hh->url, url);
}

/* --- DOM text and link extraction ------------------------------------- */
static void site_collect_text(int ni, char *out, int cap, int *on, int skip)
{
    if (ni < 0 || ni >= gd_n || ni == skip) return;
    if (gd[ni].type == 3) {
        const char *t = &gd_txt[gd[ni].toff];
        int tl = gd[ni].tlen;
        for (int i = 0; i < tl; i++) {
            char c = t[i];
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            if (c == ' ') {
                if (*on == 0 || out[*on - 1] == ' ') continue;
            }
            if (*on + 1 < cap) out[(*on)++] = c;
        }
        return;
    }
    for (int c = gd[ni].first; c >= 0; c = gd[c].next)
        site_collect_text(c, out, cap, on, skip);
}

static int site_find_a_watch(int ni)
{
    if (ni < 0 || ni >= gd_n) return -1;
    if (gd[ni].type == 1 && gd_tag_is(ni, "a")) {
        char h[BR_URL_MAX];
        if (gd_get_attr(ni, "href", h, sizeof h) && site_contains(h, "/watch") &&
            site_contains(h, "v="))
            return ni;
    }
    if (gd[ni].type == 1)
        for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
            int r = site_find_a_watch(c);
            if (r >= 0) return r;
        }
    return -1;
}

static int site_find_tag(int ni, const char *tag)
{
    if (ni < 0 || ni >= gd_n) return -1;
    if (gd[ni].type == 1 && gd_tag_is(ni, tag)) return ni;
    if (gd[ni].type == 1)
        for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
            int r = site_find_tag(c, tag);
            if (r >= 0) return r;
        }
    return -1;
}

static int site_extract_vid(const char *href, char *out, int cap)
{
    const char *p = href;
    while (*p) {
        if (p[0] == 'v' && p[1] == '=') {
            p += 2;
            int n = 0;
            while (*p && n < cap - 1) {
                char c = *p;
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_' || c == '-')) break;
                out[n++] = c;
                p++;
            }
            out[n] = '\0';
            return n >= 6;
        }
        p++;
    }
    return 0;
}

static void site_make_thumb(char *out, int cap, const char *vid)
{
    scopy(out, cap, "https://i.ytimg.com/vi/");
    site_cat(out, cap, vid);
    site_cat(out, cap, "/hqdefault.jpg");
}

static void site_split_owner_repo(const char *url)
{
    s_owner[0] = s_reponame[0] = s_repo[0] = s_base[0] = s_filepath[0] = '\0';
    const char *p = url;
    while (*p && *p != ':') p++;
    if (*p == ':') {
        p++;
        if (*p == '/') p++;
        if (*p == '/') p++;
    }
    while (*p && *p != '/') p++;
    while (*p == '/') p++;
    int n = 0;
    while (*p && *p != '/' && n < 63) s_owner[n++] = *p++;
    s_owner[n] = '\0';
    if (*p == '/') p++;
    n = 0;
    while (*p && *p != '/' && n < 63) s_reponame[n++] = *p++;
    s_reponame[n] = '\0';
    if (s_owner[0] && s_reponame[0]) {
        scopy(s_repo, sizeof s_repo, s_owner);
        site_cat(s_repo, sizeof s_repo, "/");
        site_cat(s_repo, sizeof s_repo, s_reponame);
        scopy(s_base, sizeof s_base, "https://github.com/");
        site_cat(s_base, sizeof s_base, s_repo);
    }
    const char *b = 0;
    for (const char *q = url; *q; q++)
        if (q[0] == '/' && q[1] == 'b' && q[2] == 'l' && q[3] == 'o' && q[4] == 'b' && q[5] == '/') b = q + 6;
    if (b) {
        while (*b && *b != '/') b++;
        if (*b == '/') b++;
        scopy(s_filepath, sizeof s_filepath, b);
    }
}

/* --- images ----------------------------------------------------------- */
static void site_blit_cover(int sl, int x, int y, int w, int h)
{
    if (sl < 0 || sl >= GIMG_SLOTS || !g_img_slots[sl].used || g_img_slots[sl].state != 1) return;
    struct g_img_slot *g = &g_img_slots[sl];
    const uint8_t *px = g_img_pool + g->off;
    int sw = g->w, sh = g->h;
    if (sw <= 0 || sh <= 0 || w <= 0 || h <= 0) return;
    int crw = sw, crh = sh, cx0 = 0, cy0 = 0;
    if ((long)sw * h > (long)w * sh) {
        crw = sh * w / h;
        if (crw < 1) crw = 1;
        if (crw > sw) crw = sw;
        cx0 = (sw - crw) / 2;
    } else {
        crh = sw * h / w;
        if (crh < 1) crh = 1;
        if (crh > sh) crh = sh;
        cy0 = (sh - crh) / 2;
    }
    for (int yy = 0; yy < h; yy++) {
        int sy = cy0 + yy * crh / h;
        if (sy >= sh) sy = sh - 1;
        for (int xx = 0; xx < w; xx++) {
            int sx = cx0 + xx * crw / w;
            if (sx >= sw) sx = sw - 1;
            const uint8_t *p = px + ((unsigned long)sy * (unsigned long)sw + (unsigned long)sx) * 3UL;
            gf_blend_px(x + xx, y + yy, gf_rgb(p[0], p[1], p[2]), 255);
        }
    }
}

static int site_img_ready(const char *url, int mw, int mh)
{
    int sl = gfx_img_lookup(url);
    if (sl >= 0) return sl;
    if (!gfx_img_failed(url)) gfx_img_pending_add(url, mw, mh);
    return -1;
}

static void site_play_badge(int cx, int cy, int scale)
{
    int bw = 26 * scale, bh = 18 * scale;
    gf_rrect_fill(cx - bw / 2, cy - bh / 2, bw, bh, 5 * scale, 0xff0033);
    int th = 11 * scale, tw = 9 * scale;
    for (int r = 0; r < th; r++) {
        int dist = r < th / 2 ? r : th - 1 - r;
        int ww = (dist + 1) * tw / (th / 2 + 1);
        if (ww > 0) gf_fill(cx - tw / 2 + 1, cy - th / 2 + r, ww, 1, 0xffffff);
    }
}

static void site_circle(int cx, int cy, int r, uint32_t color)
{
    gf_rrect_fill(cx - r, cy - r, 2 * r, 2 * r, r, color);
}

/* --- YouTube ---------------------------------------------------------- */
static void site_yt_header(int oy, int hits)
{
    gf_fill(0, oy, SITE_W, 38, 0xffffff);
    gf_fill(0, oy + 38, SITE_W, 1, 0xe5e5e5);
    gf_fill(12, oy + 12, 16, 2, 0x0f0f0f);
    gf_fill(12, oy + 19, 16, 2, 0x0f0f0f);
    gf_fill(12, oy + 26, 16, 2, 0x0f0f0f);
    gf_rrect_fill(40, oy + 9, 28, 20, 5, 0xff0033);
    for (int r = 0; r < 9; r++) {
        int dist = r < 4 ? r : 8 - r;
        int ww = (dist + 1) * 7 / 5;
        if (ww > 0) gf_fill(51, oy + 14 + r, ww, 1, 0xffffff);
    }
    gf_draw_text(74, oy + 11, "YouTube", 7, 2, 0x0f0f0f, 1, 0, 0);
    gf_rrect_fill(198, oy + 7, 190, 24, 12, 0xffffff);
    gf_rrect_border(198, oy + 7, 190, 24, 12, 1, 0xc6c6c6);
    if (s_yt_search_open) {
        char shown[38];
        int sn = s_yt_qlen < 36 ? s_yt_qlen : 36;
        for (int i = 0; i < sn; i++) shown[i] = s_yt_query[i];
        shown[sn] = '\0';
        gf_draw_text(206, oy + 12, shown, sn, 0, 0x0f0f0f, 0, 0, 0);
        int tw = gf_text_w(shown, sn, 0, 0);
        gf_fill(207 + tw, oy + 10, 1, 18, 0x065fd4);
    } else if (s_yt_query[0]) {
        char shown[32];
        int sn = 0;
        while (s_yt_query[sn] && sn < 28) { shown[sn] = s_yt_query[sn]; sn++; }
        shown[sn] = '\0';
        gf_draw_text(206, oy + 12, shown, sn, 0, 0x0f0f0f, 0, 0, 0);
    } else {
        gf_draw_text(212, oy + 12, "Rechercher", 10, 0, 0x8a8a8a, 0, 0, 0);
    }
    gf_rrect_fill(386, oy + 7, 38, 24, 0, 0xf2f2f2);
    gf_rrect_border(386, oy + 7, 38, 24, 12, 1, 0xc6c6c6);
    gf_rrect_fill(388, oy + 10, 34, 18, 0, 0xf8f8f8);
    gf_rrect_border(402, oy + 13, 7, 7, 3, 1, 0x606060);
    gf_fill(408, oy + 20, 4, 2, 0x606060);
    site_circle(450, oy + 19, 12, 0xf2f2f2);
    gf_rrect_fill(447, oy + 14, 6, 10, 3, 0x606060);
    gf_rrect_fill(448, oy + 23, 4, 2, 1, 0x606060);
    gf_rrect_fill(474, oy + 7, 126, 24, 12, 0xffffff);
    gf_rrect_border(474, oy + 7, 126, 24, 12, 1, 0x065fd4);
    site_circle(490, oy + 15, 4, 0x065fd4);
    gf_rrect_fill(485, oy + 20, 10, 6, 3, 0x065fd4);
    gf_draw_text(501, oy + 12, "Se connecter", 12, 1, 0x065fd4, 1, 0, 0);
    if (hits) {
        site_hit_add(198, oy + 7, 190, 24, 4, 0, "");
        site_hit_add(386, oy + 7, 38, 24, 4, 0, "");
        site_hit_add(470, oy + 4, 136, 30, 0, 0,
                     "https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fwww.youtube.com%2F");
    }
}

static void site_yt_extract(void)
{
    s_vid_n = 0;
    for (int k = 0; k < gd_n && s_vid_n < SITE_YT_MAX; k++) {
        if (gd[k].type != 1 || !gd_tag_is(k, "p")) continue;
        int a = site_find_a_watch(k);
        if (a < 0) continue;
        char href[BR_URL_MAX], vid[20];
        gd_get_attr(a, "href", href, sizeof href);
        if (!site_extract_vid(href, vid, sizeof vid)) continue;
        int dup = 0;
        for (int i = 0; i < s_vid_n; i++)
            if (seq(s_vids[i].vid, vid)) { dup = 1; break; }
        if (dup) continue;
        struct site_vid *v = &s_vids[s_vid_n];
        scopy(v->vid, sizeof v->vid, vid);
        site_make_thumb(v->thumb, sizeof v->thumb, vid);
        char tb[240];
        int tn = 0;
        tb[0] = '\0';
        site_collect_text(a, tb, sizeof tb, &tn, -1);
        tb[tn] = '\0';
        site_trim(tb);
        if (tb[0] == '\0') scopy(tb, sizeof tb, "Video YouTube");
        scopy(v->title, sizeof v->title, tb);
        char cb[160];
        int cn = 0;
        cb[0] = '\0';
        site_collect_text(k, cb, sizeof cb, &cn, a);
        cb[cn] = '\0';
        site_trim(cb);
        char *p = cb;
        while (*p == ' ' || *p == '-') p++;
        if (site_icontains(p, "chaine")) {
            p += 6;
            while (*p == ' ' || *p == ':') p++;
        }
        site_trim(p);
        scopy(v->chan, sizeof v->chan, p[0] ? p : "YouTube");
        s_vid_n++;
    }
}

static void site_yt_home_paint(int oy)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xffffff);
    site_yt_header(oy, 1);
    static const char *chips[5] = { "Tous", "Musique", "Jeux", "Actualites", "En direct" };
    int cx = 12;
    for (int i = 0; i < 5; i++) {
        int tw = gf_text_w(chips[i], slen(chips[i]), 0, i == 0);
        int w = tw + 22;
        gf_rrect_fill(cx, oy + 42, w, 22, 7, i == 0 ? 0x0f0f0f : 0xf2f2f2);
        gf_draw_text(cx + 11, oy + 46, chips[i], slen(chips[i]), 0,
                     i == 0 ? 0xffffff : 0x0f0f0f, i == 0, 0, 0);
        cx += w + 8;
    }
    int big = s_vid_n <= 4;
    int cols = big ? 2 : 3;
    for (int i = 0; i < s_vid_n; i++) {
        int col = i % cols, row = i / cols;
        int x, gy, tw, th;
        if (big) {
            x = 18 + col * 296;
            gy = 70 + row * 198;
            tw = 280; th = 158;
        } else {
            x = 25 + col * 192;
            gy = 70 + row * 140;
            tw = 176; th = 99;
        }
        int ys = oy + gy;
        int sl = site_img_ready(s_vids[i].thumb, big ? 320 : 160, big ? 180 : 120);
        if (sl >= 0) {
            site_blit_cover(sl, x, ys, tw, th);
        } else {
            gf_rrect_fill(x, ys, tw, th, 8, 0x202124);
            site_play_badge(x + tw / 2, ys + th / 2, big ? 2 : 1);
        }
        site_fit_ellip(x, ys + th + 4, tw, s_vids[i].title, 1, 0x0f0f0f, 1);
        site_fit_ellip(x, ys + th + 22, tw, s_vids[i].chan, 0, 0x606060, 0);
        char wu[BR_URL_MAX];
        scopy(wu, sizeof wu, "https://www.youtube.com/watch?v=");
        site_cat(wu, sizeof wu, s_vids[i].vid);
        site_hit_add(x, ys, tw, th + 36, 0, 0, wu);
    }
    if (s_vid_n == 0)
        gf_draw_text(25, oy + 80, "Aucune video dans cette page YouTube.", 34, 1, 0x606060, 0, 0, 0);
}

static void site_yt_watch_paint(int oy)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xffffff);
    site_yt_header(oy, 1);
    int py = oy + 40, ph = 210;
    gf_fill(0, py, SITE_W, ph, 0x0f0f0f);
    char thumb[BR_URL_MAX];
    const char *vid = yt_last_vid[0] ? yt_last_vid : (yt_id[0] ? yt_id : "");
    if (vid[0]) {
        site_make_thumb(thumb, sizeof thumb, vid);
        int sl = site_img_ready(thumb, 480, 270);
        if (sl >= 0) site_blit_cover(sl, 0, py, SITE_W, ph);
        else site_play_badge(SITE_W / 2, py + ph / 2, 2);
        site_hit_add(0, py, SITE_W, ph, 1, 0, "");
    } else {
        site_play_badge(SITE_W / 2, py + ph / 2, 2);
    }
    /* control bar */
    gf_fill(0, py + ph - 28, SITE_W, 28, 0x181818);
    gf_fill(12, py + ph - 28, SITE_W - 24, 2, 0x717171);
    gf_fill(12, py + ph - 28, 48, 2, 0xff0033);
    site_circle(60, py + ph - 27, 4, 0xff0033);
    for (int r = 0; r < 8; r++) {
        int dist = r < 4 ? r : 7 - r;
        int ww = (dist + 1) * 2;
        gf_fill(18, py + ph - 18 + r, ww, 1, 0xffffff);
    }
    gf_rrect_fill(34, py + ph - 15, 4, 7, 1, 0xffffff);
    for (int r = 0; r < 7; r++) {
        int dist = r < 4 ? r : 6 - r;
        int ww = (dist + 1) * 2;
        gf_fill(38, py + ph - 17 + r, ww, 1, 0xffffff);
    }
    gf_draw_text(58, py + ph - 18, "0:00", 4, 0, 0xffffff, 0, 0, 0);
    /* fullscreen corners */
    gf_fill(578, py + ph - 18, 8, 1, 0xe5e5e5);
    gf_fill(578, py + ph - 18, 1, 8, 0xe5e5e5);
    gf_fill(586, py + ph - 18, 1, 8, 0xe5e5e5);
    gf_fill(586, py + ph - 11, 8, 1, 0xe5e5e5);
    gf_fill(578, py + ph - 11, 1, 8, 0xe5e5e5);
    gf_fill(586, py + ph - 11, 8, 1, 0xe5e5e5);
    gf_fill(578, py + ph - 18, 1, 8, 0xe5e5e5);
    gf_fill(578, py + ph - 11, 9, 1, 0xe5e5e5);
    gf_fill(586, py + ph - 18, 1, 8, 0xe5e5e5);

    /* title and channel below the player */
    char t[BR_TITLE_MAX];
    scopy(t, sizeof t, title[0] ? title : "Video YouTube");
    site_draw_lines(14, oy + 260, 580, t, 2, 2, 0x0f0f0f, 1, 22);
    int ry = oy + 310;
    int hash = 0;
    for (const char *q = yt_last_author; *q; q++) hash = (hash * 31 + (unsigned char)*q) & 0xffff;
    static const uint32_t avc[6] = { 0xd93025, 0x1a73e8, 0x188038, 0xf29900, 0x8430ce, 0x00897b };
    site_circle(30, ry + 14, 15, avc[hash % 6]);
    char init[2];
    init[0] = yt_last_author[0] ? yt_last_author[0] : 'Y';
    if (init[0] >= 'a' && init[0] <= 'z') init[0] = (char)(init[0] - 32);
    init[1] = '\0';
    gf_draw_text(30 - gf_text_w(init, 1, 1, 1) / 2, ry + 6, init, 1, 1, 0xffffff, 1, 0, 0);
    site_fit_ellip(54, ry + 5, 360, yt_last_author[0] ? yt_last_author : "Chaine YouTube", 1, 0x0f0f0f, 1);
    gf_draw_text(54, ry + 21, "Chaine YouTube", 14, 0, 0x606060, 0, 0, 0);
    gf_rrect_fill(492, ry + 2, 106, 28, 14, 0x0f0f0f);
    gf_draw_text(492 + (106 - gf_text_w("S'abonner", 9, 1, 1)) / 2, ry + 7, "S'abonner", 9, 1, 0xffffff, 1, 0, 0);
    /* description card */
    gf_rrect_fill(12, oy + 354, 588, 70, 10, 0xf2f2f2);
    char dl[150];
    scopy(dl, sizeof dl, "Chaine: ");
    site_cat(dl, sizeof dl, yt_last_author[0] ? yt_last_author : "YouTube");
    site_fit_ellip(28, oy + 363, 556, dl, 1, 0x0f0f0f, 1);
    gf_draw_text(28, oy + 381, "Cliquez sur la video pour lancer la lecture dans WindClone.", 54, 0, 0x606060, 0, 0, 0);
    if (yt_sel_kind)
        gf_draw_text(28, oy + 397, "Flux video detecte - pret a lire.", 33, 0, 0x606060, 0, 0, 0);
    else
        gf_draw_text(28, oy + 397, "Lecture dans le lecteur integre.", 33, 0, 0x606060, 0, 0, 0);
}

/* --- Google sign-in card ---------------------------------------------- */
static void site_google_logo(int cx, int y, int font)
{
    static const char letters[] = "Google";
    static const uint32_t cols[6] = {
        0x4285f4, 0xea4335, 0xfbbc05, 0x4285f4, 0x34a853, 0xea4335
    };
    int tw = 0;
    for (int i = 0; i < 6; i++) tw += gf_text_w(&letters[i], 1, font, 1);
    int x = cx - tw / 2;
    for (int i = 0; i < 6; i++) {
        gf_draw_text(x, y, &letters[i], 1, font, cols[i], 1, 0, 0);
        x += gf_text_w(&letters[i], 1, font, 1);
    }
}

static int site_google_layout(int draw, int card_y, int card_h)
{
    int x = (SITE_W - 360) / 2;
    int y = card_y;
    if (draw) {
        gf_rrect_fill(x, card_y, 360, card_h, 24, 0xffffff);
        gf_rrect_border(x, card_y, 360, card_h, 24, 1, 0xdadce0);
    }
    y += 16;
    if (draw) site_google_logo(SITE_W / 2, y, 4);
    y += 38;
    if (draw) gf_draw_text(x + 32, y, "Connexion", 9, 3, 0x1f1f1f, 0, 0, 0);
    y += 28;
    if (draw) gf_draw_text(x + 32, y, "Utilisez votre compte Google", 27, 1, 0x444746, 0, 0, 0);
    y += 22;
    if (s_g_error[0]) {
        if (draw) site_draw_lines(x + 32, y, 296, s_g_error, 2, 0, 0xd93025, 0, 14);
        y += 30;
    }
    for (int i = 0; i < s_gfield_n; i++) {
        y += 4;
        if (draw) {
            int fy = y;
            int fi = s_gfields[i].field;
            int focused = fi >= 0 && fi < BR_FIELD_MAX && field_focus == fi && field_active;
            gf_rrect_fill(x + 32, fy, 296, 40, 6, 0xffffff);
            gf_rrect_border(x + 32, fy, 296, 40, 6, focused ? 2 : 1,
                            focused ? 0x1a73e8 : 0x747775);
            int has_val = fi >= 0 && fi < BR_FIELD_MAX && field_val[fi][0] != '\0';
            if (has_val) {
                if (s_gfields[i].pass) {
                    char stars[16];
                    int vl = slen(field_val[fi]);
                    if (vl > 12) vl = 12;
                    for (int k = 0; k < vl; k++) stars[k] = '*';
                    stars[vl] = '\0';
                    gf_draw_text(x + 44, fy + 12, stars, vl, 1, 0x1f1f1f, 0, 0, 0);
                    if (focused) gf_fill(x + 44 + gf_text_w(stars, vl, 1, 0) + 1, fy + 11, 1, 17, 0x1a73e8);
                } else {
                    gf_draw_text(x + 44, fy + 12, field_val[fi], slen(field_val[fi]), 1, 0x1f1f1f, 0, 0, 0);
                    if (focused) gf_fill(x + 44 + gf_text_w(field_val[fi], slen(field_val[fi]), 1, 0) + 1, fy + 11, 1, 17, 0x1a73e8);
                }
            } else {
                gf_draw_text(x + 44, fy + 12, s_gfields[i].label, slen(s_gfields[i].label), 1, 0x5f6368, 0, 0, 0);
                if (focused) gf_fill(x + 44, fy + 11, 1, 17, 0x1a73e8);
            }
            site_hit_add(x + 32, fy, 296, 40, 2, fi, "");
        }
        y += 40;
    }
    y += 2;
    if (draw) {
        gf_rrect_fill(x + 32, y, 296, 36, 18, 0x1a73e8);
        const char *bl = s_g_btn[0] ? s_g_btn : "Suivant";
        int tw = gf_text_w(bl, slen(bl), 1, 1);
        gf_draw_text(x + 32 + (296 - tw) / 2, y + 9, bl, slen(bl), 1, 0xffffff, 1, 0, 0);
        site_hit_add(x + 32, y, 296, 36, 3, 0, "");
    }
    y += 36 + 10;
    if (draw)
        site_draw_lines(x + 32, y, 296, "Session conservee par les cookies persistants de WindClone.", 2, 0, 0x5f6368, 0, 14);
    y += 30;
    if (s_g_link[0]) {
        if (draw) {
            gf_draw_text(x + 32, y, "Retour a YouTube", 16, 1, 0x1a73e8, 1, 0, 0);
            site_hit_add(x + 32, y - 2, 140, 22, 0, 0, s_g_link);
        }
        y += 26;
    }
    y += 10;
    return y - card_y;
}

/* --- GitHub ----------------------------------------------------------- */
static const char *const ico_gh[] = {
    "..##.....##..",
    ".####...####.",
    ".###########.",
    "#############",
    "###..###..###",
    "###..###..###",
    "#############",
    "#############",
    ".###########.",
    "..####.####..",
    "...#######...",
    "....#####...."
};

static void site_gh_top(int oy, int hits)
{
    gf_fill(0, oy, SITE_W, 36, 0x010409);
    gfx_mask(12, oy + 12, ico_gh, 12, 0xffffff);
    gf_rrect_fill(38, oy + 7, 208, 22, 6, 0x0d1117);
    gf_rrect_border(38, oy + 7, 208, 22, 6, 1, 0x30363d);
    gf_rrect_border(47, oy + 12, 8, 8, 4, 1, 0x8b949e);
    gf_fill(54, oy + 19, 2, 2, 0x8b949e);
    gf_draw_text(64, oy + 11, "Rechercher", 10, 0, 0x8b949e, 0, 0, 0);
    gf_draw_text(472, oy + 10, "Sign in", 7, 1, 0xe6edf3, 0, 0, 0);
    gf_rrect_fill(532, oy + 7, 68, 22, 6, 0x238636);
    int tw = gf_text_w("Sign up", 7, 0, 1);
    gf_draw_text(532 + (68 - tw) / 2, oy + 11, "Sign up", 7, 0, 0xffffff, 1, 0, 0);
    if (hits) {
        site_hit_add(462, oy + 4, 62, 28, 0, 0, "https://github.com/login");
        site_hit_add(526, oy + 4, 78, 28, 0, 0, "https://github.com/signup");
    }
}

static void site_gh_tabs_url(int idx, char *out)
{
    scopy(out, BR_URL_MAX, s_base);
    if (idx == 1) site_cat(out, BR_URL_MAX, "/issues");
    else if (idx == 2) site_cat(out, BR_URL_MAX, "/pulls");
    else if (idx == 3) site_cat(out, BR_URL_MAX, "/releases");
}

static void site_gh_repo_header(int oy, int active, const char *file_label, int hits)
{
    gf_fill(0, oy + 36, SITE_W, 58, 0xffffff);
    gf_fill(0, oy + 36, SITE_W, 1, 0x30363d);
    gf_rrect_border(16, oy + 44, 12, 15, 2, 1, 0x59636e);
    gf_fill(19, oy + 48, 1, 8, 0x59636e);
    int x = 36, y = oy + 40;
    gf_draw_text(x, y, s_owner[0] ? s_owner : "github", slen(s_owner[0] ? s_owner : "github"), 2, 0x0969da, 0, 0, 0);
    x += gf_text_w(s_owner[0] ? s_owner : "github", slen(s_owner[0] ? s_owner : "github"), 2, 0);
    gf_draw_text(x, y, " / ", 3, 2, 0x59636e, 0, 0, 0);
    x += gf_text_w(" / ", 3, 2, 0);
    const char *rn = s_reponame[0] ? s_reponame : "repository";
    site_fit_ellip(x, y, 400, rn, 2, 0x1f2328, 1);
    int pw = gf_text_w("Public", 6, 0, 0) + 16;
    gf_rrect_border(SITE_W - 12 - pw, oy + 45, pw, 20, 10, 1, 0xd0d7de);
    gf_draw_text(SITE_W - 12 - pw + 8, oy + 49, "Public", 6, 0, 0x59636e, 0, 0, 0);
    static const char *tabs[4] = { "Code", "Issues", "Pull requests", "Releases" };
    int tx = 18;
    for (int i = 0; i < 4; i++) {
        int tw = gf_text_w(tabs[i], slen(tabs[i]), 1, active == i);
        gf_draw_text(tx, oy + 69, tabs[i], slen(tabs[i]), 1,
                     active == i ? 0x1f2328 : 0x59636e, active == i, 0, 0);
        if (active == i) gf_rrect_fill(tx, oy + 89, tw, 3, 1, 0xfd8c73);
        if (hits) {
            char tu[BR_URL_MAX];
            site_gh_tabs_url(i, tu);
            site_hit_add(tx - 8, oy + 64, tw + 16, 28, 0, 0, tu);
        }
        tx += tw + 24;
    }
    gf_fill(0, oy + 93, SITE_W, 1, 0xd0d7de);
    if (file_label && file_label[0]) {
        gf_fill(0, oy + 94, SITE_W, 26, 0xffffff);
        gf_rrect_border(16, oy + 100, 11, 14, 2, 1, 0x59636e);
        gf_fill(19, oy + 104, 5, 1, 0x59636e);
        gf_fill(19, oy + 107, 5, 1, 0x59636e);
        site_fit_ellip(34, oy + 100, 550, file_label, 1, 0x1f2328, 1);
        gf_fill(0, oy + 119, SITE_W, 1, 0xd0d7de);
    }
}

static void site_html_decode_simple(char *s)
{
    static const char *ents[4][2] = {
        { "&#39;", "'" }, { "&#x27;", "'" }, { "&quot;", "\"" }, { "&amp;", "&" }
    };
    for (int e = 0; e < 4; e++) {
        int el = slen(ents[e][0]);
        char *p = s;
        while (*p) {
            int k = 0;
            while (k < el && p[k] == ents[e][0][k]) k++;
            if (k == el) {
                *p = ents[e][1][0];
                int rest = slen(p + el);
                for (int i = 0; i <= rest; i++) p[1 + i] = p[el + i];
                p++;
            } else p++;
        }
    }
}

static void site_gh_headline(char *l1, int c1, char *l2, int c2)
{
    char t[BR_TITLE_MAX];
    scopy(t, sizeof t, title[0] ? title : "GitHub");
    site_html_decode_simple(t);
    site_trim(t);
    /* some pages repeat the site suffix in the title tag */
    for (int round = 0; round < 3; round++) {
        int n = slen(t);
        const char *suf = " \xC2\xB7 GitHub";
        int sl = slen(suf);
        if (n > sl && seq(t + n - sl, suf)) { t[n - sl] = '\0'; site_trim(t); }
        else break;
    }
    char *p = t;
    if (starts(p, "GitHub")) {
        const char *q = p + 6;
        while (*q == ' ') q++;
        unsigned char c0 = (unsigned char)q[0];
        if (c0 == '-' || c0 == '|' || c0 == ':' || c0 == 0xC2 || c0 == 0xE2) {
            if (c0 == 0xC2 && (unsigned char)q[1] == 0xB7) q += 2;
            else if (c0 == 0xE2 && q[1] && q[2]) q += 3;
            else q++;
            while (*q == ' ') q++;
            if (*q) p = (char *)q;
        }
    }
    char *dot = 0;
    for (char *q = p; *q; q++) {
        if (q[0] == '.' && q[1] == ' ' && q[2]) { dot = q; break; }
    }
    if (dot && dot - p > 8 && slen(dot + 2) > 8) {
        int n = (int)(dot - p + 1);
        if (n >= c1) n = c1 - 1;
        for (int i = 0; i < n; i++) l1[i] = p[i];
        l1[n] = '\0';
        scopy(l2, c2, dot + 2);
    } else {
        scopy(l1, c1, p);
        l2[0] = '\0';
    }
}

static void site_gh_home_paint(int oy)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0x0d1117);
    site_gh_top(oy, 1);
    char l1[90], l2[90];
    site_gh_headline(l1, sizeof l1, l2, sizeof l2);
    int y = oy + 50;
    if (l1[0]) { site_fit_center(y, 572, l1, 4, 0xf0f6fc, 1); y += 35; }
    if (l2[0]) { site_fit_center(y, 572, l2, 4, 0xf0f6fc, 1); y += 35; }
    char sub[200];
    if (meta_desc[0]) scopy(sub, sizeof sub, meta_desc);
    else scopy(sub, sizeof sub, "The complete platform for building, shipping and scaling software.");
    site_html_decode_simple(sub);
    /* keep the subtitle on one line: stop at a clause boundary if it is long */
    if (slen(sub) > 92) {
        for (int z = 60; z < 92 && sub[z]; z++)
            if ((sub[z] == '.' || sub[z] == ',') && sub[z + 1] == ' ') { sub[z + 1] = '\0'; break; }
    }
    y += 4;
    site_fit_center(y, 572, sub, 1, 0x8b949e, 0);
    y += 26;
    /* call to action buttons */
    int w1 = 172, w2 = 158, gap = 12;
    int bx = (SITE_W - w1 - w2 - gap) / 2;
    gf_rrect_fill(bx, y, w1, 32, 6, 0x238636);
    gf_draw_text(bx + (w1 - gf_text_w("Sign up for GitHub", 18, 1, 1)) / 2, y + 8,
                 "Sign up for GitHub", 18, 1, 0xffffff, 1, 0, 0);
    site_hit_add(bx, y, w1, 32, 0, 0, "https://github.com/signup");
    gf_rrect_fill(bx + w1 + gap, y, w2, 32, 6, 0x21262d);
    gf_rrect_border(bx + w1 + gap, y, w2, 32, 6, 1, 0x30363d);
    gf_draw_text(bx + w1 + gap + (w2 - gf_text_w("Try GitHub Copilot", 18, 1, 0)) / 2, y + 8,
                 "Try GitHub Copilot", 18, 1, 0xf0f6fc, 0, 0, 0);
    site_hit_add(bx + w1 + gap, y, w2, 32, 0, 0, "https://github.com/features/copilot");
    y += 32 + 10;
    site_fit_center(y, 500, "Trusted by 100M+ developers around the world", 0, 0x8b949e, 0);
    y += 22;
    /* feature cards */
    static const char *ctitle[3] = { "GitHub Copilot", "Code review", "Automate" };
    static const char *cdesc[3] = {
        "AI pair programmer in your editor and on GitHub.",
        "Review, comment and merge with pull requests.",
        "Build, test and ship with GitHub Actions."
    };
    static const uint32_t ccol[3] = { 0x3fb950, 0x58a6ff, 0xbc8cff };
    static const char *curl[3] = {
        "https://github.com/features/copilot",
        "https://github.com/features/code-review",
        "https://github.com/features/actions"
    };
    int cw = 184, cg = 14;
    int cx0 = (SITE_W - 3 * cw - 2 * cg) / 2;
    for (int i = 0; i < 3; i++) {
        int cx = cx0 + i * (cw + cg);
        gf_rrect_fill(cx, y, cw, 112, 8, 0x161b22);
        gf_rrect_border(cx, y, cw, 112, 8, 1, 0x30363d);
        gf_rrect_fill(cx + 14, y + 12, 26, 26, 6, ccol[i]);
        gf_fill(cx + 20, y + 23, 14, 3, 0x0d1117);
        gf_fill(cx + 25, y + 18, 4, 13, 0x0d1117);
        site_fit_ellip(cx + 46, y + 17, cw - 56, ctitle[i], 1, 0xf0f6fc, 1);
        site_draw_lines(cx + 14, y + 50, cw - 28, cdesc[i], 3, 0, 0x8b949e, 0, 15);
        site_hit_add(cx, y, cw, 112, 0, 0, curl[i]);
    }
    if (y + 112 + 14 < GFX_BODY_H)
        site_fit_center(oy + y + 112 + 10, 300, "GitHub, Inc.", 0, 0x6e7681, 0);
}

static void site_gh_repo_paint(int oy)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xffffff);
    site_gh_top(oy, 1);
    site_gh_repo_header(oy, 0, 0, 1);
    int top = oy + 104;
    int x = 14, w = 584;
    int rows = s_gh_file_n > 0 ? s_gh_file_n : 1;
    int card_h = 34 + rows * 27;
    gf_rrect_fill(x, top, w, card_h, 6, 0xffffff);
    gf_rrect_border(x, top, w, card_h, 6, 1, 0xd0d7de);
    gf_rrect_fill(x + 1, top + 1, w - 2, 33, 5, 0xf6f8fa);
    gf_fill(x + 1, top + 18, w - 2, 15, 0xf6f8fa);
    gf_fill(x, top + 34, w, 1, 0xd0d7de);
    gf_rrect_fill(x + 10, top + 6, 74, 22, 6, 0xf6f8fa);
    gf_rrect_border(x + 10, top + 6, 74, 22, 6, 1, 0xd0d7de);
    gf_fill(x + 20, top + 15, 8, 1, 0x59636e);
    gf_fill(x + 23, top + 18, 1, 1, 0x59636e);
    gf_draw_text(x + 34, top + 10, "main", 4, 1, 0x1f2328, 1, 0, 0);
    gf_draw_text(x + 104, top + 12, "Go to file", 10, 0, 0x59636e, 0, 0, 0);
    int cw = 86;
    int cbx = x + w - 10 - cw;
    gf_rrect_fill(cbx, top + 5, cw, 24, 6, 0x1f883d);
    int ctw = gf_text_w("<> Code", 7, 0, 1);
    gf_draw_text(cbx + (cw - ctw) / 2, top + 10, "<> Code", 7, 0, 0xffffff, 1, 0, 0);
    for (int i = 0; i < s_gh_file_n; i++) {
        int ry = top + 34 + i * 27;
        if (i > 0) gf_fill(x, ry, w, 1, 0xd0d7de);
        if (s_gh_files[i].dir) {
            gf_rrect_fill(x + 16, ry + 8, 13, 10, 2, 0x54aeff);
            gf_rrect_fill(x + 16, ry + 6, 6, 4, 1, 0x54aeff);
        } else {
            gf_rrect_border(x + 16, ry + 7, 11, 13, 2, 1, 0x59636e);
            gf_fill(x + 19, ry + 11, 5, 1, 0x59636e);
            gf_fill(x + 19, ry + 14, 5, 1, 0x59636e);
        }
        site_fit_ellip(x + 36, ry + 6, 510, s_gh_files[i].label, 1, 0x1f2328, 0);
        site_hit_add(x, ry, w, 27, 0, 0, s_gh_files[i].url);
    }
    if (s_gh_file_n == 0)
        gf_draw_text(x + 18, top + 43, "Aucun fichier liste dans ce depot.", 37, 1, 0x59636e, 0, 0, 0);
    int rtop = top + card_h + 14;
    int rh = 92;
    gf_rrect_fill(x, rtop, w, rh, 6, 0xffffff);
    gf_rrect_border(x, rtop, w, rh, 6, 1, 0xd0d7de);
    gf_rrect_fill(x + 1, rtop + 1, w - 2, 29, 5, 0xf6f8fa);
    gf_fill(x + 1, rtop + 16, w - 2, 14, 0xf6f8fa);
    gf_fill(x, rtop + 30, w, 1, 0xd0d7de);
    gf_rrect_border(x + 16, rtop + 8, 10, 13, 2, 1, 0x59636e);
    gf_fill(x + 19, rtop + 12, 4, 1, 0x59636e);
    gf_fill(x + 19, rtop + 15, 4, 1, 0x59636e);
    gf_draw_text(x + 34, rtop + 8, "README.md", 9, 1, 0x1f2328, 0, 0, 0);
    site_fit_ellip(x + 16, rtop + 40, w - 32, s_repo[0] ? s_repo : "GitHub", 2, 0x1f2328, 1);
    char rm[140];
    scopy(rm, sizeof rm, "Depot GitHub - ");
    if (s_repo[0]) site_cat(rm, sizeof rm, s_repo);
    site_fit_ellip(x + 16, rtop + 66, w - 32, rm, 1, 0x59636e, 0);
}

static void site_gh_list_paint(int oy, int kind)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xffffff);
    site_gh_top(oy, 1);
    site_gh_repo_header(oy, kind == SITE_GH_ISSUES ? 1 : 3, 0, 1);
    int top = oy + 104;
    if (s_gh_item_n == 0) {
        gf_rrect_fill(14, top, 584, 60, 6, 0xf6f8fa);
        gf_rrect_border(14, top, 584, 60, 6, 1, 0xd0d7de);
        gf_draw_text(28, top + 22,
                     kind == SITE_GH_ISSUES ? "Aucune issue ouverte dans ce depot."
                                            : "Aucune release publiee pour ce depot.",
                     37, 1, 0x59636e, 0, 0, 0);
        return;
    }
    for (int i = 0; i < s_gh_item_n; i++) {
        int ry = top + i * 54;
        gf_rrect_fill(14, ry, 584, 46, 6, 0xffffff);
        gf_rrect_border(14, ry, 584, 46, 6, 1, 0xd0d7de);
        if (kind == SITE_GH_ISSUES) {
            gf_rrect_border(26, ry + 14, 15, 15, 7, 1, 0x1a7f37);
            site_circle(33, ry + 21, 2, 0x1a7f37);
        } else {
            gf_rrect_fill(26, ry + 16, 14, 12, 3, 0x8250df);
            site_circle(30, ry + 20, 2, 0xffffff);
        }
        site_fit_ellip(50, ry + 8, 440, s_gh_items[i].label, 1, 0x1f2328, 1);
        if (kind == SITE_GH_ISSUES) {
            char nb[24];
            scopy(nb, sizeof nb, "#");
            site_cat(nb, sizeof nb, s_gh_items[i].extra);
            int nw = gf_text_w(nb, slen(nb), 0, 0);
            gf_draw_text(584 - 12 - nw, ry + 16, nb, slen(nb), 0, 0x59636e, 0, 0, 0);
            gf_draw_text(50, ry + 26, "Issue ouverte", 13, 0, 0x59636e, 0, 0, 0);
        } else {
            const char *tag = "Release";
            int nw = gf_text_w(tag, slen(tag), 0, 0);
            gf_draw_text(584 - 12 - nw, ry + 16, tag, slen(tag), 0, 0x59636e, 0, 0, 0);
            gf_draw_text(50, ry + 26, "Tag publie", 10, 0, 0x59636e, 0, 0, 0);
        }
        site_hit_add(14, ry, 584, 46, 0, 0, s_gh_items[i].url);
    }
}

static const char *site_gh_blob_css(void)
{
    return "html,body{background:#ffffff;color:#1f2328}"
           "body{padding:8px 20px 20px 20px}"
           "h1{font-size:22px;color:#1f2328;border-bottom:1px solid #d0d7de;padding-bottom:6px;margin-top:8px;margin-bottom:8px}"
           "h2{font-size:22px;color:#1f2328;border-bottom:1px solid #d0d7de;padding-bottom:6px;margin-top:14px;margin-bottom:8px}"
           "h3{font-size:17px;color:#1f2328;margin-top:12px;margin-bottom:6px}"
           "h4{font-size:13px;color:#1f2328;margin-top:10px;margin-bottom:4px}"
           "p{font-size:13px;color:#1f2328;margin-top:6px;margin-bottom:8px}"
           "a{color:#0969da;text-decoration:none}"
           "li{font-size:13px;color:#1f2328;margin-bottom:3px}"
           "ul,ol{padding-left:24px;margin-top:4px;margin-bottom:8px}"
           "code{font-family:monospace;background:#f6f8fa;color:#1f2328;font-size:12px}"
           "pre{font-family:monospace;background:#f6f8fa;border:1px solid #d0d7de;padding:10px;margin-top:8px;margin-bottom:8px;color:#1f2328}"
           "blockquote{border-left:3px solid #d0d7de;padding-left:12px;color:#59636e;margin-top:8px;margin-bottom:8px}"
           "table{border:1px solid #d0d7de}"
           "th,td{border:1px solid #d0d7de;padding:5px}"
           "th{background:#f6f8fa;font-weight:bold}"
           "strong,b{font-weight:bold}"
           "em,i{font-style:italic}";
}

static void site_google_paint(int oy)
{
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xf0f4f9);
    site_google_layout(1, oy + s_g_card_y, s_g_card_h);
}

/* --- hit testing ------------------------------------------------------ */
static int site_click_action(int act, int aux, const char *url)
{
    if (act == 1) {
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
    if (act == 2) {
        if (aux >= 0 && aux < BR_FIELD_MAX) {
            field_focus = aux;
            field_active = 1;
            addr_edit = 0;
            scopy(status, sizeof status, "CHAMP ACTIF - ENTREE POUR VALIDER");
            render_screen();
        }
        return 1;
    }
    if (act == 3) {
        submit_form();
        return 1;
    }
    if (act == 4) {
        s_yt_search_open = 1;
        s_yt_query[0] = '\0';
        s_yt_qlen = 0;
        scopy(status, sizeof status, "RECHERCHE YOUTUBE - ENTREE POUR CHERCHER");
        log_str("browser: youtube search open", "");
        render_screen();
        return 1;
    }
    if (url && url[0]) {
        say_url("browser: link click ", url);
        if (starts(url, "http://") || starts(url, "https://") || starts(url, "ytq:") ||
            starts(url, "ytsearch:") || starts(url, "about:"))
            fetch_url(url, 0);
    }
    return 1;
}

static int gfx_site_click_custom(int x, int by)
{
    if (s_page_kind == SITE_NONE) return 0;
    for (int i = s_hits_n - 1; i >= 0; i--) {
        struct site_hit *h = &s_hits[i];
        if (x < h->x || x >= h->x + h->w || by < h->y || by >= h->y + h->h) continue;
        return site_click_action(h->action, h->aux, h->url);
    }
    return 0;
}

/* Typing in the YouTube search box painted by site_yt_header. Returns 1 when
 * the key was consumed by the search box (the caller skips its own handling). */
static int gfx_site_yt_key(unsigned char c)
{
    if (!s_yt_search_open || s_page_kind != SITE_YT_HOME) return 0;
    if (c == 27) {
        s_yt_search_open = 0;
        render_screen();
        return 1;
    }
    if (c == '\n' || c == '\r') {
        if (s_yt_qlen > 0) {
            char q[120];
            scopy(q, sizeof q, s_yt_query);
            char url[BR_URL_MAX];
            scopy(url, sizeof url, "https://www.youtube.com/results?search_query=");
            unsigned long ul = slen(url);
            for (int i = 0; s_yt_query[i] && ul + 4 < sizeof url; i++) {
                unsigned char ch = (unsigned char)s_yt_query[i];
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
                    url[ul++] = (char)ch;
                else if (ch == ' ') url[ul++] = '+';
                else {
                    static const char hx[] = "0123456789ABCDEF";
                    url[ul++] = '%'; url[ul++] = hx[ch >> 4]; url[ul++] = hx[ch & 15];
                }
            }
            url[ul] = '\0';
            s_yt_search_open = 0;
            say_url("browser: youtube search ", q);
            fetch_url(url, 0);
        }
        return 1;
    }
    if (c == 8 || c == 127) {
        if (s_yt_qlen > 0) {
            s_yt_query[--s_yt_qlen] = '\0';
            render_screen();
        }
        return 1;
    }
    if (c >= 32 && c < 127) {
        if (s_yt_qlen < 90) {
            s_yt_query[s_yt_qlen++] = (char)c;
            s_yt_query[s_yt_qlen] = '\0';
            render_screen();
        }
        return 1;
    }
    return 0;
}

/* --- page preparation -------------------------------------------------- */
static int gfx_site_detect(void)
{
    const char *u = current_url[0] ? current_url : addr;
    if (!u[0] || fav_page || dl_open || !page_mode) return SITE_NONE;
    if (google_login_mode) return SITE_GOOGLE;
    if (starts(u, "https://github.com") || starts(u, "http://github.com") ||
        starts(u, "https://www.github.com")) {
        const char *p = u;
        while (*p && *p != ':') p++;
        if (*p == ':') {
            p++;
            if (*p == '/') p++;
            if (*p == '/') p++;
        }
        while (*p && *p != '/') p++;
        if (*p == '\0' || (p[0] == '/' && p[1] == '\0'))
            return github_clean_mode ? SITE_GH_REPO : SITE_GH_HOME;
        if (site_contains(p, "/issues")) return SITE_GH_ISSUES;
        if (site_contains(p, "/releases")) return SITE_GH_RELEASES;
        if (site_contains(p, "/blob/")) return SITE_GH_BLOB;
        if (github_clean_mode) return SITE_GH_REPO;
        return SITE_NONE;
    }
    if (starts(u, "https://www.youtube.com") || starts(u, "https://youtube.com") ||
        starts(u, "http://www.youtube.com") || starts(u, "http://youtube.com")) {
        if (site_contains(u, "/results") && title[0] && site_contains(title, "YouTube"))
            return SITE_YT_HOME;
        if (site_contains(u, "/watch") || yt_last_vid[0]) return SITE_YT_WATCH;
        if (title[0] && site_contains(title, "YouTube")) return SITE_YT_HOME;
        return SITE_NONE;
    }
    return SITE_NONE;
}

static void site_gh_extract_files(int files_p)
{
    s_gh_file_n = 0;
    if (files_p >= 0) {
        for (int c = gd[files_p].first; c >= 0 && s_gh_file_n < SITE_GH_MAX; c = gd[c].next) {
            if (gd[c].type != 1 || !gd_tag_is(c, "a")) continue;
            char href[BR_URL_MAX], res[BR_URL_MAX];
            if (!gd_get_attr(c, "href", href, sizeof href) || !href[0]) continue;
            char lb[80];
            int ln = 0;
            lb[0] = '\0';
            site_collect_text(c, lb, sizeof lb, &ln, -1);
            lb[ln] = '\0';
            site_trim(lb);
            if (!lb[0]) continue;
            resolve_link(href, res);
            int dup = 0;
            for (int i = 0; i < s_gh_file_n; i++)
                if (seq(s_gh_files[i].url, res)) { dup = 1; break; }
            if (dup) continue;
            struct site_row *r = &s_gh_files[s_gh_file_n];
            scopy(r->label, sizeof r->label, lb);
            scopy(r->url, sizeof r->url, res);
            r->dir = (lb[slen(lb) - 1] == '/' || site_contains(res, "/tree/")) ? 1 : 0;
            s_gh_file_n++;
        }
    }
    if (s_gh_file_n == 0) {
        for (int k = 0; k < gd_n && s_gh_file_n < SITE_GH_MAX; k++) {
            if (gd[k].type != 1 || !gd_tag_is(k, "a")) continue;
            char href[BR_URL_MAX], res[BR_URL_MAX];
            if (!gd_get_attr(k, "href", href, sizeof href) || !href[0]) continue;
            if (!site_contains(href, "/tree/") && !site_contains(href, "/blob/")) continue;
            if (site_contains(href, "#readme")) continue;
            char lb[80];
            int ln = 0;
            lb[0] = '\0';
            site_collect_text(k, lb, sizeof lb, &ln, -1);
            lb[ln] = '\0';
            site_trim(lb);
            if (!lb[0]) continue;
            resolve_link(href, res);
            int dup = 0;
            for (int i = 0; i < s_gh_file_n; i++)
                if (seq(s_gh_files[i].url, res)) { dup = 1; break; }
            if (dup) continue;
            struct site_row *r = &s_gh_files[s_gh_file_n];
            scopy(r->label, sizeof r->label, lb);
            scopy(r->url, sizeof r->url, res);
            r->dir = (lb[slen(lb) - 1] == '/' || site_contains(res, "/tree/")) ? 1 : 0;
            s_gh_file_n++;
        }
    }
}

static void site_gh_extract_items(int kind)
{
    s_gh_item_n = 0;
    for (int k = 0; k < gd_n && s_gh_item_n < SITE_GH_MAX; k++) {
        if (gd[k].type != 1 || !gd_tag_is(k, "a")) continue;
        char href[BR_URL_MAX], res[BR_URL_MAX];
        if (!gd_get_attr(k, "href", href, sizeof href) || !href[0]) continue;
        resolve_link(href, res);
        const char *key = kind == SITE_GH_ISSUES ? "/issues/" : "/releases/tag/";
        if (!site_contains(res, key)) continue;
        if (kind == SITE_GH_ISSUES) {
            const char *q = res;
            while (*q && !(q[0] == '/' && q[1] == 'i' && q[2] == 's' && q[3] == 's' &&
                           q[4] == 'u' && q[5] == 'e' && q[6] == 's' && q[7] == '/')) q++;
            if (!*q) continue;
            q += 8;
            char num[20];
            int nn = 0;
            while (*q >= '0' && *q <= '9' && nn < 19) num[nn++] = *q++;
            num[nn] = '\0';
            if (nn == 0) continue;
            int dup = 0;
            for (int i = 0; i < s_gh_item_n; i++)
                if (seq(s_gh_items[i].url, res)) { dup = 1; break; }
            if (dup) continue;
            char lb[80];
            int ln = 0;
            lb[0] = '\0';
            site_collect_text(k, lb, sizeof lb, &ln, -1);
            lb[ln] = '\0';
            site_trim(lb);
            /* strip the " (issue N)" suffix added by the clean rewrite */
            for (int z = 0; lb[z]; z++) {
                if (lb[z] == ' ' && lb[z + 1] == '(') { lb[z] = '\0'; break; }
            }
            site_trim(lb);
            if (!lb[0]) {
                scopy(lb, sizeof lb, "Issue ");
                site_cat(lb, sizeof lb, num);
            }
            struct site_row *r = &s_gh_items[s_gh_item_n];
            scopy(r->label, sizeof r->label, lb);
            scopy(r->url, sizeof r->url, res);
            scopy(r->extra, sizeof r->extra, num);
            r->dir = 0;
            s_gh_item_n++;
        } else {
            const char *q = res;
            const char *tagp = 0;
            while (*q) {
                if (q[0] == '/' && q[1] == 'r' && q[2] == 'e' && q[3] == 'l' && q[4] == 'e' &&
                    q[5] == 'a' && q[6] == 's' && q[7] == 'e' && q[8] == 's' &&
                    q[9] == '/' && q[10] == 't' && q[11] == 'a' && q[12] == 'g' && q[13] == '/') {
                    tagp = q + 14;
                    break;
                }
                q++;
            }
            if (!tagp || !*tagp) continue;
            int dup = 0;
            for (int i = 0; i < s_gh_item_n; i++)
                if (seq(s_gh_items[i].url, res)) { dup = 1; break; }
            if (dup) continue;
            char lb[80];
            int ln = 0;
            lb[0] = '\0';
            site_collect_text(k, lb, sizeof lb, &ln, -1);
            lb[ln] = '\0';
            site_trim(lb);
            if (!lb[0]) scopy(lb, sizeof lb, tagp);
            struct site_row *r = &s_gh_items[s_gh_item_n];
            scopy(r->label, sizeof r->label, lb);
            scopy(r->url, sizeof r->url, res);
            scopy(r->extra, sizeof r->extra, "Release");
            r->dir = 0;
            s_gh_item_n++;
        }
    }
}

static void site_gh_extract_repo_files(void)
{
    int files_p = -1;
    for (int k = 0; k < gd_n; k++) {
        if (gd[k].type != 1 || !gd_tag_is(k, "p")) continue;
        char tmp[40];
        int tn = 0;
        tmp[0] = '\0';
        site_collect_text(k, tmp, sizeof tmp, &tn, -1);
        tmp[tn] = '\0';
        site_trim(tmp);
        if (seq(tmp, "Fichiers:")) {
            int nx = gd[k].next;
            if (nx >= 0 && gd[nx].type == 1 && gd_tag_is(nx, "p")) files_p = nx;
            break;
        }
    }
    site_gh_extract_files(files_p);
}

static void site_google_extract(void)
{
    s_gfield_n = 0;
    s_g_error[0] = '\0';
    s_g_btn[0] = '\0';
    s_g_link[0] = '\0';
    for (int k = 0; k < gd_n; k++) {
        if (gd[k].type != 1) continue;
        if (gd_tag_is(k, "input")) {
            char type[20], name[40], val[BR_FIELD_VAL], ph[90];
            type[0] = name[0] = val[0] = ph[0] = '\0';
            gd_get_attr(k, "type", type, sizeof type);
            gd_get_attr(k, "name", name, sizeof name);
            gd_get_attr(k, "value", val, sizeof val);
            char aria[90];
            aria[0] = '\0';
            gd_get_attr(k, "placeholder", ph, sizeof ph);
            gd_get_attr(k, "aria-label", aria, sizeof aria);
            if (site_icontains(type, "hidden")) continue;
            if (site_icontains(type, "submit") || site_icontains(type, "button")) {
                if (!s_g_btn[0]) {
                    int alpha = 0;
                    for (const char *q = val; *q; q++)
                        if ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z')) { alpha = 1; break; }
                    scopy(s_g_btn, sizeof s_g_btn, alpha ? val : "Suivant");
                }
                continue;
            }
            if (site_icontains(type, "reset") || site_icontains(type, "checkbox") ||
                site_icontains(type, "radio") || site_icontains(type, "file"))
                continue;
            if (s_gfield_n < 4) {
                struct site_gfield *g = &s_gfields[s_gfield_n];
                const char *lab = aria[0] ? aria : (ph[0] ? ph : name);
                if (!lab[0]) lab = "Champ";
                scopy(g->label, sizeof g->label, lab);
                g->pass = site_icontains(type, "password") ? 1 : 0;
                g->field = gd[k].field;
                s_gfield_n++;
            }
        } else if (gd_tag_is(k, "p")) {
            if (!s_g_error[0]) {
                char tmp[240];
                int tn = 0;
                tmp[0] = '\0';
                site_collect_text(k, tmp, sizeof tmp, &tn, -1);
                tmp[tn] = '\0';
                if (site_icontains(tmp, "refus") || site_icontains(tmp, "incorrect"))
                    scopy(s_g_error, sizeof s_g_error, tmp);
            }
        } else if (gd_tag_is(k, "a")) {
            char href[BR_URL_MAX], res[BR_URL_MAX];
            if (gd_get_attr(k, "href", href, sizeof href) && href[0]) {
                resolve_link(href, res);
                if (site_contains(res, "youtube.com") && !s_g_link[0])
                    scopy(s_g_link, sizeof s_g_link, res);
            }
        }
    }
    if (!s_g_btn[0]) scopy(s_g_btn, sizeof s_g_btn, "Suivant");
    s_g_card_h = site_google_layout(0, 0, 0);
    if (s_g_card_h > 348) s_g_card_y = 8;
    else s_g_card_y = (368 - s_g_card_h) / 2;
    if (s_g_card_y < 6) s_g_card_y = 6;
}

static int gfx_site_prepare(void)
{
    int kind = gfx_site_detect();
    s_page_kind = kind;
    g_body_shift = 0;
    g_extra_css = 0;
    if (kind == SITE_NONE) return 0;
    if (!seq(s_last_url, current_url)) {
        scopy(s_last_url, sizeof s_last_url, current_url);
        g_img_loads = 0;
    }
    s_hits_n = 0;
    int len = (int)last_html_len;
    if (len > 200000) len = 200000;
    if (len < 0) len = 0;

    if (kind == SITE_YT_HOME) {
        g_frame_reset();
        g_build_dom(last_html, len);
        site_yt_extract();
        if (s_vid_n == 0) { s_page_kind = SITE_NONE; return 0; }
        g_page_bg = 0xffffff;
        if (s_vid_n <= 4) {
            int rows = (s_vid_n + 1) / 2;
            g_page_h = 70 + rows * 198 + 6;
            for (int i = 0; i < s_vid_n; i++) site_img_ready(s_vids[i].thumb, 320, 180);
        } else {
            int rows = (s_vid_n + 2) / 3;
            g_page_h = 70 + rows * 140 + 6;
            for (int i = 0; i < s_vid_n; i++) site_img_ready(s_vids[i].thumb, 160, 120);
        }
        return 1;
    }
    if (kind == SITE_YT_WATCH) {
        g_page_bg = 0xffffff;
        g_page_h = 438;
        const char *vid = yt_last_vid[0] ? yt_last_vid : (yt_id[0] ? yt_id : "");
        if (vid[0]) {
            char thumb[BR_URL_MAX];
            site_make_thumb(thumb, sizeof thumb, vid);
            site_img_ready(thumb, 480, 270);
        }
        return 1;
    }
    if (kind == SITE_GOOGLE) {
        g_frame_reset();
        g_build_dom(last_html, len);
        site_google_extract();
        g_page_bg = 0xf0f4f9;
        g_page_h = s_g_card_y + s_g_card_h + 14;
        if (g_page_h < GFX_BODY_H) g_page_h = GFX_BODY_H;
        return 1;
    }
    if (kind == SITE_GH_HOME) {
        g_page_bg = 0x0d1117;
        g_page_h = GFX_BODY_H;
        return 1;
    }
    site_split_owner_repo(current_url);
    if (kind == SITE_GH_BLOB) {
        g_page_bg = 0xffffff;
        g_body_shift = 120;
        g_extra_css = site_gh_blob_css();
        return 2;
    }
    g_frame_reset();
    g_build_dom(last_html, len);
    if (kind == SITE_GH_REPO) {
        site_gh_extract_repo_files();
        int rows = s_gh_file_n > 0 ? s_gh_file_n : 1;
        int card_h = 34 + rows * 27;
        g_page_h = 94 + 10 + card_h + 14 + 92 + 14;
        g_page_bg = 0xffffff;
        return 1;
    }
    if (kind == SITE_GH_ISSUES || kind == SITE_GH_RELEASES) {
        site_gh_extract_items(kind);
        g_page_h = 94 + 10 + (s_gh_item_n > 0 ? s_gh_item_n * 54 : 60) + 14;
        if (g_page_h < GFX_BODY_H) g_page_h = GFX_BODY_H;
        g_page_bg = 0xffffff;
        return 1;
    }
    s_page_kind = SITE_NONE;
    return 0;
}

static void gfx_site_paint_custom(int oy)
{
    s_oy = oy;
    s_hits_n = 0;
    switch (s_page_kind) {
    case SITE_YT_HOME: site_yt_home_paint(oy); break;
    case SITE_YT_WATCH: site_yt_watch_paint(oy); break;
    case SITE_GOOGLE: site_google_paint(oy); break;
    case SITE_GH_HOME: site_gh_home_paint(oy); break;
    case SITE_GH_REPO: site_gh_repo_paint(oy); break;
    case SITE_GH_ISSUES: site_gh_list_paint(oy, SITE_GH_ISSUES); break;
    case SITE_GH_RELEASES: site_gh_list_paint(oy, SITE_GH_RELEASES); break;
    default: break;
    }
}

static void gfx_site_paint_blob_header(int oy)
{
    s_oy = oy;
    s_hits_n = 0;
    gf_fill(0, oy, SITE_W, GFX_BODY_H, 0xffffff);
    site_gh_top(oy, 1);
    site_gh_repo_header(oy, 0, s_filepath[0] ? s_filepath : "README.md", 1);
}
