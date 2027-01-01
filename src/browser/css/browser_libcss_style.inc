/* WindClone — libcss bridge, part 2: sheets, styles and style application.
 * Included by browser_gfx.c right after browser_libcss_select.inc. */
static void g_lcss_frame_reset(void)
{
    if (lcss_styles && lcss_res && lcss_composed) {
        for (int i = 0; i < lcss_ncache; i++) {
            if (lcss_composed[i] && lcss_styles[i]) css_computed_style_destroy(lcss_styles[i]);
        }
        for (int i = 0; i < lcss_ncache; i++) {
            if (lcss_res[i]) css_select_results_destroy(lcss_res[i]);
        }
    }
    if (lcss_ctx) { css_select_ctx_destroy(lcss_ctx); lcss_ctx = NULL; }
    for (int i = 0; i < lcss_nsheets; i++) {
        if (lcss_sheet_list[i]) css_stylesheet_destroy(lcss_sheet_list[i]);
    }
    if (lcss_empty_import) { css_stylesheet_destroy(lcss_empty_import); lcss_empty_import = NULL; }
    wc_lcss_arena_reset();
    wc_lwapcaplet_reset();
    lcss_nsheets = 0;
    lcss_ncache = 0;
    lcss_ctx = NULL;
    lcss_pool_n = 0;
    lcss_nblk = 0;
    lcss_active = 0;
    lcss_sheets = 0;
    lcss_selected = 0;
    lcss_failed = 0;
    lcss_ctx = NULL;
    lcss_ncache = 0;
    lcss_styles = NULL;
    lcss_res = NULL;
    lcss_composed = NULL;
    memset(lcss_slot, 0, sizeof lcss_slot);
    wc_lcss_reset();
}

static int lcss_has_var_kw(const char *s, int len)
{
    for (int i = 0; i + 3 < len; i++)
        if ((s[i] == 'v' || s[i] == 'V') && gf_ci_eq_n(s + i, "var(", 4)) return 1;
    return 0;
}

static void lcss_blank(char *s, int len)
{
    for (int i = 0; i < len; i++) if (s[i] != '\n' && s[i] != '\r') s[i] = ' ';
}

static void g_lcss_src_add(const char *css, int len, int ua)
{
    if (!css || len <= 0) return;
    if (lcss_failed) return;
    if (lcss_nblk >= LCSS_BLKS || lcss_pool_n + len + 1 > LCSS_POOL_CAP) {
        lcss_failed = 1;
        return;
    }
    int off = lcss_pool_n, n = 0, k = 0;
    int seg = -1, pd = 0;
    char q = 0;
    while (k < len) {
        /* libcss applies author @media blocks whatever the viewport: they are
         * evaluated by g_media_match in browser_gfx.c and re-applied after the
         * libcss bridge, so keep them out of the libcss sheets. */
        if (css[k] == '@' && k + 6 <= len && gf_ci_eq_n(css + k + 1, "media", 5) &&
            (css[k + 6] == ' ' || css[k + 6] == '\t' || css[k + 6] == '(' || css[k + 6] == '\n')) {
            int qq = k + 6;
            while (qq < len && css[qq] != '{' && css[qq] != ';') qq++;
            if (qq < len && css[qq] == '{') {
                int d = 1;
                qq++;
                while (qq < len && d > 0) {
                    if (css[qq] == '{') d++;
                    else if (css[qq] == '}') d--;
                    qq++;
                }
            } else if (qq < len) {
                qq++;
            }
            k = qq;
            seg = -1;
            pd = 0;
            q = 0;
            continue;
        }
        if (css[k] == '@' && k + 6 <= len && gf_ci_eq_n(css + k + 1, "layer", 5) &&
            (css[k + 6] == ' ' || css[k + 6] == '\t' || css[k + 6] == '(' || css[k + 6] == '\n' || css[k + 6] == '{')) {
            /* @layer is handled by the WindClone cascade: keep it out of
             * libcss, which treats unwrapped rules as unlayered. */
            int qq = k + 6;
            while (qq < len && css[qq] != '{' && css[qq] != ';') qq++;
            if (qq < len && css[qq] == '{') {
                int d = 1;
                qq++;
                while (qq < len && d > 0) {
                    if (css[qq] == '{') d++;
                    else if (css[qq] == '}') d--;
                    qq++;
                }
            } else if (qq < len) qq++;
            k = qq;
            seg = -1;
            pd = 0;
            q = 0;
            continue;
        }
        char c = css[k++];
        if (q) {
            lcss_pool[off + n++] = c;
            if (c == '\\' && k < len) { lcss_pool[off + n++] = css[k++]; continue; }
            if (c == q) q = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            q = c;
            lcss_pool[off + n++] = c;
            continue;
        }
        if (c == '/' && k < len && css[k] == '*') {
            lcss_pool[off + n++] = c;
            lcss_pool[off + n++] = css[k++];
            while (k < len) {
                char d = css[k++];
                lcss_pool[off + n++] = d;
                if (d == '*' && k < len && css[k] == '/') { lcss_pool[off + n++] = css[k++]; break; }
            }
            continue;
        }
        if (c == '(') pd++;
        else if (c == ')' && pd > 0) pd--;
        if (pd == 0 && (c == '{' || c == ';' || c == '}')) {
            /* libcss has no CSS custom properties: drop declarations that use
             * var() here; the WindClone cascade expands them itself. */
            if (c != '{' && seg >= 0 && lcss_has_var_kw(lcss_pool + seg, (off + n) - seg))
                lcss_blank(lcss_pool + seg, (off + n) - seg);
            lcss_pool[off + n++] = c;
            seg = off + n;
            continue;
        }
        lcss_pool[off + n++] = c;
    }
    lcss_pool_n += n;
    lcss_blk[lcss_nblk].off = off;
    lcss_blk[lcss_nblk].len = n;
    lcss_blk[lcss_nblk].ua = ua;
    lcss_nblk++;
}

static void g_lcss_build(void)
{
    wc_lcss_reset();
    lcss_active = 0;
    lcss_selected = 0;
    lcss_ncache = 0;
    memset(lcss_slot, 0, sizeof lcss_slot);
    lcss_ctx = NULL;
    lcss_sheets = 0;
    lcss_styles = NULL;
    lcss_res = NULL;
    lcss_composed = NULL;
    if (lcss_failed) return;
    int cap = gd_n > 0 ? gd_n : 1;
    if (cap > LCSS_MAX_NODES) cap = LCSS_MAX_NODES;
    lcss_styles = (css_computed_style **)wc_lcss_malloc((size_t)cap * sizeof *lcss_styles);
    lcss_res = (css_select_results **)wc_lcss_malloc((size_t)cap * sizeof *lcss_res);
    lcss_composed = (uint8_t *)wc_lcss_malloc((size_t)cap * sizeof *lcss_composed);
    if (!lcss_styles || !lcss_res || !lcss_composed) {
        lcss_styles = NULL; lcss_res = NULL; lcss_composed = NULL;
        return;
    }
    lcss_handler_init();
    memset(&lcss_media, 0, sizeof lcss_media);
    lcss_media.type = CSS_MEDIA_SCREEN;
    lcss_media.width = GFX_W;
    lcss_media.height = GFX_H;
    memset(&lcss_uctx, 0, sizeof lcss_uctx);
    lcss_uctx.viewport_width = GFX_W;
    lcss_uctx.viewport_height = GFX_H;
    lcss_uctx.font_size_default = 13 << CSS_RADIX_POINT;
    lcss_uctx.font_size_minimum = 6 << CSS_RADIX_POINT;
    if (css_select_ctx_create(&lcss_ctx) != CSS_OK || !lcss_ctx) { lcss_ctx = NULL; return; }
    lcss_nsheets = 0;
    int nblocks = lcss_nblk;
    /* Built-in UA sheet first. */
    {
        css_stylesheet_params p;
        css_stylesheet *sheet = NULL;
        memset(&p, 0, sizeof p);
        p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
        p.level = CSS_LEVEL_3;
        p.charset = "UTF-8";
        p.url = "wc:ua.css";
        p.title = "wc-ua";
        p.resolve = lc_resolve;
        css_error e1 = css_stylesheet_create(&p, &sheet);
        if (e1 == CSS_OK && sheet && lcss_nsheets < LCSS_BLKS + 2) lcss_sheet_list[lcss_nsheets++] = sheet;
        css_error e2 = e1 == CSS_OK ? css_stylesheet_append_data(sheet, (const uint8_t *)lcss_ua_css, sizeof lcss_ua_css - 1) : e1;
        css_error e3 = (e2 == CSS_OK || e2 == CSS_NEEDDATA) ? css_stylesheet_data_done(sheet) : e2;
        css_error e4 = e3 == CSS_OK ? css_select_ctx_append_sheet(lcss_ctx, sheet, CSS_ORIGIN_UA, NULL) : e3;
        if (e4 == CSS_OK) lcss_sheets++;
    }
    for (int i = 0; i < nblocks; i++) {
        css_stylesheet_params p;
        css_stylesheet *sheet = NULL;
        memset(&p, 0, sizeof p);
        p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
        p.level = CSS_LEVEL_3;
        p.charset = "UTF-8";
        p.url = "wc:page.css";
        p.title = "wc-page";
        p.resolve = lc_resolve;
        css_error e = css_stylesheet_create(&p, &sheet);
        if (e != CSS_OK || !sheet) continue;
        if (lcss_nsheets < LCSS_BLKS + 2) lcss_sheet_list[lcss_nsheets++] = sheet;
        const char *css = lcss_pool + lcss_blk[i].off;
        int len = lcss_blk[i].len;
        /* The sheet borrows/copies data; it stays in our static pool. */
        int chunk = 32768;
        for (int off = 0; off < len && (e == CSS_OK || e == CSS_NEEDDATA); off += chunk) {
            int n = len - off < chunk ? len - off : chunk;
            e = css_stylesheet_append_data(sheet, (const uint8_t *)(css + off), (size_t)n);
        }
        if (e == CSS_OK || e == CSS_NEEDDATA) e = css_stylesheet_data_done(sheet);
        if (e == CSS_IMPORTS_PENDING) {
            /* @import rules stay out of libcss: the page parser fetches and
             * registers the imported sheet separately. Register an empty
             * child for each pending import so the parent sheet is valid. */
            if (!lcss_empty_import) {
                css_stylesheet_params ep;
                memset(&ep, 0, sizeof ep);
                ep.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
                ep.level = CSS_LEVEL_3;
                ep.charset = "UTF-8";
                ep.url = "wc:empty.css";
                ep.title = "wc-empty";
                ep.resolve = lc_resolve;
                if (css_stylesheet_create(&ep, &lcss_empty_import) != CSS_OK)
                    lcss_empty_import = NULL;
                else if (css_stylesheet_data_done(lcss_empty_import) != CSS_OK) {
                    css_stylesheet_destroy(lcss_empty_import);
                    lcss_empty_import = NULL;
                }
            }
            if (lcss_empty_import) {
                lwc_string *iu = NULL;
                while (css_stylesheet_next_pending_import(sheet, &iu) == CSS_OK) {
                    if (iu) { lwc_string_unref(iu); iu = NULL; }
                    css_stylesheet_register_import(sheet, lcss_empty_import);
                }
                e = CSS_OK;
            }
        }
        if (e == CSS_OK &&
            css_select_ctx_append_sheet(lcss_ctx, sheet,
                lcss_blk[i].ua ? CSS_ORIGIN_AUTHOR : CSS_ORIGIN_AUTHOR, NULL) == CSS_OK)
            lcss_sheets++;
    }
    lcss_active = lcss_sheets > 0;
}

static css_computed_style *g_lcss_style(int ni, int depth)
{
    if (!lcss_active || ni < 0 || ni >= gd_n || gd[ni].type != 1 || ni == gd_root ||
        depth > 64)
        return NULL;
    if (lcss_slot[ni]) return lcss_styles[lcss_slot[ni] - 1];
    if (lcss_ncache >= LCSS_MAX_NODES) return NULL;
    css_computed_style *pst = NULL;
    int p = gd[ni].parent;
    while (p >= 0 && p != gd_root && gd[p].type != 1) p = gd[p].parent;
    if (p >= 0 && p != gd_root) pst = g_lcss_style(p, depth + 1);
    css_select_results *res = NULL;
    css_error e = css_select_style(lcss_ctx, lc_node(ni), &lcss_uctx, &lcss_media,
                                   NULL, &lcss_handler, NULL, &res);
    if (e != CSS_OK || !res || !res->styles[CSS_PSEUDO_ELEMENT_NONE]) {
        if (res) css_select_results_destroy(res);
        return NULL;
    }
    css_computed_style *raw = res->styles[CSS_PSEUDO_ELEMENT_NONE];
    css_computed_style *out = raw;
    int composed = 0;
    if (pst) {
        css_computed_style *comp = NULL;
        if (css_computed_style_compose(pst, raw, &lcss_uctx, &comp) == CSS_OK && comp) {
            out = comp;
            composed = 1;
        }
    }
    if (composed) {
        /* The composed style owns copies of every property: release the raw
         * selection result now instead of keeping one per node until the
         * next render. */
        css_select_results_destroy(res);
        res = NULL;
    }
    int slot = lcss_ncache++;
    lcss_styles[slot] = out;
    lcss_res[slot] = res;
    lcss_composed[slot] = (uint8_t)composed;
    lcss_slot[ni] = (uint16_t)(slot + 1);
    lcss_selected++;
    return out;
}

static int lc_px(css_fixed v, css_unit u)
{
    if (u != CSS_UNIT_PX) return -1;
    return (int)((v + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
}

static int lc_clamp16(int v)
{
    if (v < -30000) v = -30000;
    if (v > 30000) v = 30000;
    return v;
}

static uint32_t lc_rgb(css_color c) { return (uint32_t)(c & 0xffffffu); }

static int lc_ci_has(const char *hay, const char *needle)
{
    int nl = (int)strlen(needle);
    if (nl <= 0) return 0;
    for (const char *p = hay; *p; p++) {
        int ok = 1;
        for (int k = 0; k < nl; k++) {
            char a = p[k];
            if (!a) { ok = 0; break; }
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (a != needle[k]) { ok = 0; break; }
        }
        if (ok) return 1;
    }
    return 0;
}

/* Colour of one border side when libcss resolved it to a real colour. */
static int lc_border_color_side(css_computed_style *cs, int side, uint32_t *out)
{
    css_color bc = 0;
    uint8_t t;
    switch (side) {
    case 0: t = css_computed_border_top_color(cs, &bc); break;
    case 1: t = css_computed_border_right_color(cs, &bc); break;
    case 2: t = css_computed_border_bottom_color(cs, &bc); break;
    default: t = css_computed_border_left_color(cs, &bc); break;
    }
    if (t == CSS_BORDER_COLOR_COLOR && (bc >> 24)) { *out = lc_rgb(bc); return 1; }
    return 0;
}

/* Style code of one border side: 0 solid, 1 dashed, 2 dotted. */
static uint8_t lc_border_style_code(css_computed_style *cs, int side)
{
    uint8_t sty;
    switch (side) {
    case 0: sty = css_computed_border_top_style(cs); break;
    case 1: sty = css_computed_border_right_style(cs); break;
    case 2: sty = css_computed_border_bottom_style(cs); break;
    default: sty = css_computed_border_left_style(cs); break;
    }
    if (sty == CSS_BORDER_STYLE_DASHED) return 1;
    if (sty == CSS_BORDER_STYLE_DOTTED) return 2;
    return 0;
}

/* Width in pixels of one border side, 0 when the side is none or hidden. */
static int lc_border_side(css_computed_style *cs, int side)
{
    css_fixed lv = 0;
    css_unit lu = CSS_UNIT_PX;
    uint8_t sty, w;
    switch (side) {
    case 0: sty = css_computed_border_top_style(cs); w = css_computed_border_top_width(cs, &lv, &lu); break;
    case 1: sty = css_computed_border_right_style(cs); w = css_computed_border_right_width(cs, &lv, &lu); break;
    case 2: sty = css_computed_border_bottom_style(cs); w = css_computed_border_bottom_width(cs, &lv, &lu); break;
    default: sty = css_computed_border_left_style(cs); w = css_computed_border_left_width(cs, &lv, &lu); break;
    }
    if (sty == CSS_BORDER_STYLE_NONE || sty == CSS_BORDER_STYLE_HIDDEN) return 0;
    if (w == CSS_BORDER_WIDTH_WIDTH) { int px = lc_px(lv, lu); return px > 0 ? g_z(px) : 0; }
    if (w == CSS_BORDER_WIDTH_THIN) return g_z(1);
    if (w == CSS_BORDER_WIDTH_MEDIUM) return g_z(3);
    if (w == CSS_BORDER_WIDTH_THICK) return g_z(5);
    return 0;
}

static void g_lcss_apply(int ni, const struct g_style *parent, struct g_style *st)
{
    if (!lcss_active || ni == gd_root) return;
    css_computed_style *cs = g_lcss_style(ni, 0);
    if (!cs) return;

    /* display */
    uint8_t d = css_computed_display(cs, gd[ni].parent == gd_root);
    switch (d) {
    case CSS_DISPLAY_INLINE: st->display = GD_INLINE; break;
    case CSS_DISPLAY_BLOCK: st->display = GD_BLOCK; break;
    case CSS_DISPLAY_LIST_ITEM: st->display = GD_LI; break;
    case CSS_DISPLAY_INLINE_BLOCK: st->display = GD_IBLOCK; break;
    case CSS_DISPLAY_TABLE: case CSS_DISPLAY_INLINE_TABLE: st->display = GD_TABLE; break;
    case CSS_DISPLAY_TABLE_ROW: st->display = GD_ROW; break;
    case CSS_DISPLAY_TABLE_CELL: st->display = GD_CELL; break;
    case CSS_DISPLAY_NONE: st->display = GD_NONE; break;
    case CSS_DISPLAY_FLEX: case CSS_DISPLAY_INLINE_FLEX: st->display = GD_FLEX; break;
    case CSS_DISPLAY_GRID: case CSS_DISPLAY_INLINE_GRID: st->display = GD_GRID; break;
    case CSS_DISPLAY_INLINE_TABLE + 100: break;
    default: break;
    }
    if (d == CSS_DISPLAY_TABLE_ROW_GROUP || d == CSS_DISPLAY_TABLE_HEADER_GROUP ||
        d == CSS_DISPLAY_TABLE_FOOTER_GROUP || d == CSS_DISPLAY_TABLE_CAPTION)
        st->display = GD_BLOCK;

    /* colours */
    css_color col = 0;
    if (css_computed_color(cs, &col) == CSS_COLOR_COLOR && (col >> 24)) {
        uint32_t c = lc_rgb(col);
        if (!parent || c != parent->color) st->color = c;
    }
    css_color bg = 0;
    if (css_computed_background_color(cs, &bg) == CSS_BACKGROUND_COLOR_COLOR && (bg >> 24)) {
        uint32_t c = lc_rgb(bg);
        if (st->has_bg || !parent || c != parent->eff_bg) {
            st->bg = c;
            st->has_bg = 1;
        }
    }

    /* font */
    css_fixed fl = 0;
    css_unit fu = CSS_UNIT_PX;
    uint8_t ft = css_computed_font_size(cs, &fl, &fu);
    if (ft == CSS_FONT_SIZE_DIMENSION) {
        int px = lc_px(fl, fu);
        if (px > 0) {
            int zpx = g_z(px);
            int ppx = parent ? parent->fpx : 0;
            if (zpx != ppx && zpx >= 6 && zpx <= 96) st->fpx = (int16_t)zpx;
        }
    }
    uint8_t fw = css_computed_font_weight(cs);
    int bold = (fw == CSS_FONT_WEIGHT_BOLD || fw == CSS_FONT_WEIGHT_BOLDER ||
                fw >= CSS_FONT_WEIGHT_600);
    if (fw != CSS_FONT_WEIGHT_INHERIT && bold != (parent ? parent->bold : 0))
        st->bold = (uint8_t)bold;
    uint8_t fs = css_computed_font_style(cs);
    int ital = (fs == CSS_FONT_STYLE_ITALIC || fs == CSS_FONT_STYLE_OBLIQUE);
    if (fs != CSS_FONT_STYLE_INHERIT && ital != (parent ? parent->italic : 0))
        st->italic = (uint8_t)ital;
    uint8_t td = css_computed_text_decoration(cs);
    int ul = (td & CSS_TEXT_DECORATION_UNDERLINE) != 0;
    if (td != CSS_TEXT_DECORATION_NONE && ul != (parent ? parent->underline : 0))
        st->underline = (uint8_t)ul;

    /* text alignment / transform / white-space */
    uint8_t ta = css_computed_text_align(cs);
    if (ta == CSS_TEXT_ALIGN_CENTER || ta == CSS_TEXT_ALIGN_LIBCSS_CENTER) st->align = 1;
    else if (ta == CSS_TEXT_ALIGN_RIGHT || ta == CSS_TEXT_ALIGN_LIBCSS_RIGHT) st->align = 2;
    else if (ta == CSS_TEXT_ALIGN_LEFT || ta == CSS_TEXT_ALIGN_LIBCSS_LEFT ||
             ta == CSS_TEXT_ALIGN_JUSTIFY || ta == CSS_TEXT_ALIGN_DEFAULT) st->align = 0;
    uint8_t tt = css_computed_text_transform(cs);
    if (tt == CSS_TEXT_TRANSFORM_UPPERCASE) st->upper = 1;
    else if (tt == CSS_TEXT_TRANSFORM_NONE && st->upper) st->upper = 0;
    uint8_t ws = css_computed_white_space(cs);
    if (ws == CSS_WHITE_SPACE_PRE) { st->ws_mode = 1; st->pre = 1; }
    else if (ws == CSS_WHITE_SPACE_PRE_WRAP) { st->ws_mode = 2; st->pre = 1; }
    else if (ws == CSS_WHITE_SPACE_NOWRAP) { st->ws_mode = 3; st->pre = 0; }
    else if (ws == CSS_WHITE_SPACE_PRE_LINE) { st->ws_mode = 4; st->pre = 0; }
    else if (ws == CSS_WHITE_SPACE_NORMAL) { st->ws_mode = 0; st->pre = 0; }

    /* font-family: map generics and named families to the embedded faces
     * (sans Selawik, serif Crimson Text, mono JetBrains Mono) and to
     * @font-face families. INHERIT keeps the family copied from the parent. */
    lwc_string **fams = NULL;
    uint8_t ff = css_computed_font_family(cs, &fams);
    if (ff != CSS_FONT_FAMILY_INHERIT) {
        /* libcss keeps only the names declared before the first generic
         * family ("TestSerif", serif -> fams=["TestSerif"], ff=SERIF), so
         * the named list is tried first and the generic is the fallback. */
        int fam = -1;
        for (int k = 0; fams && fams[k] && k < 8; k++) {
            char fn[48];
            lc_copy_lwc(fams[k], fn, sizeof fn, 1);
            int r = g_fam_for_name(fn, slen(fn));
            if (r >= 0) { fam = r; break; }
        }
        if (fam < 0) {
            if (ff == CSS_FONT_FAMILY_MONOSPACE) fam = GF_FAM_MONO;
            else if (ff == CSS_FONT_FAMILY_SERIF || ff == CSS_FONT_FAMILY_CURSIVE ||
                     ff == CSS_FONT_FAMILY_FANTASY) fam = GF_FAM_SERIF;
            else fam = GF_FAM_SANS;
        }
        st->family = (uint8_t)fam;
        st->mono = (uint8_t)(fam == GF_FAM_MONO);
    }

    /* margins */
    css_fixed v = 0;
    css_unit u = CSS_UNIT_PX;
    uint8_t m = css_computed_margin_top(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) st->mt = (int16_t)lc_clamp16(g_z(px)); }
    else if (m == CSS_MARGIN_AUTO) st->mt = 0;
    m = css_computed_margin_right(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) { st->mr = (int16_t)lc_clamp16(g_z(px)); st->mr_auto = 0; } }
    else if (m == CSS_MARGIN_AUTO) { st->mr = 0; st->mr_auto = 1; }
    m = css_computed_margin_bottom(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) st->mb = (int16_t)lc_clamp16(g_z(px)); }
    else if (m == CSS_MARGIN_AUTO) st->mb = 0;
    m = css_computed_margin_left(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) { st->ml = (int16_t)lc_clamp16(g_z(px)); st->ml_auto = 0; } }
    else if (m == CSS_MARGIN_AUTO) { st->ml = 0; st->ml_auto = 1; }

    /* paddings */
    m = css_computed_padding_top(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pt = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_right(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pr = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_bottom(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pb = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_left(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pl = (int16_t)lc_clamp16(g_z(px)); }

    /* borders: libcss computed style is authoritative, side by side (width,
     * style, colour); the background ring fields keep the widest width and
     * the first resolved colour for the fields that still read them. */
    {
        int any_border = 0;
        uint32_t first_c = 0;
        int have_first = 0;
        for (int side = 0; side < 4; side++) {
            int sw = lc_border_side(cs, side);
            st->bw_set |= (uint8_t)(1u << side);
            st->bw_s[side] = (int16_t)sw;
            st->bs_s[side] = sw > 0 ? lc_border_style_code(cs, side) : 0;
            if (sw > any_border) any_border = sw;
            uint32_t sc = 0;
            if (lc_border_color_side(cs, side, &sc)) {
                st->bc_set |= (uint8_t)(1u << side);
                st->bc_s[side] = sc;
                if (!have_first) { first_c = sc; have_first = 1; }
            }
        }
        if (any_border > 0 || have_first) {
            st->border_w = (int16_t)any_border;
            st->has_border = (uint8_t)(any_border > 0);
            if (have_first) st->border_c = first_c;
        }
    }

    /* explicit size */
    uint8_t wt = css_computed_width(cs, &v, &u);
    if (wt == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) { st->width_px = (int16_t)lc_clamp16(g_z(lc_px(v, u))); st->width_pct = -1; }
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->width_pct = (int16_t)pc; }
    }
    uint8_t ht = css_computed_height(cs, &v, &u);
    if (ht == CSS_HEIGHT_SET) {
        if (u == CSS_UNIT_PX && v > 0) { st->height_px = (int16_t)lc_clamp16(g_z(lc_px(v, u))); st->height_pct = -1; }
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->height_pct = (int16_t)pc; }
    }
    uint8_t mw = css_computed_min_width(cs, &v, &u);
    if (mw == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) st->min_w = (int16_t)lc_clamp16(g_z(lc_px(v, u)));
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->min_w_pct = (int16_t)pc; }
    } else if (mw == CSS_WIDTH_AUTO) { st->min_w = -1; st->min_w_pct = -1; }
    mw = css_computed_max_width(cs, &v, &u);
    if (mw == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) st->max_w = (int16_t)lc_clamp16(g_z(lc_px(v, u)));
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->max_w_pct = (int16_t)pc; }
    } else if (mw == CSS_WIDTH_AUTO) { st->max_w = -1; st->max_w_pct = -1; }
    uint8_t flt = css_computed_float(cs);
    if (flt == CSS_FLOAT_LEFT) st->flt = 1;
    else if (flt == CSS_FLOAT_RIGHT) st->flt = 2;
    else if (flt == CSS_FLOAT_NONE) st->flt = 0;
    uint8_t clr = css_computed_clear(cs);
    if (clr == CSS_CLEAR_LEFT) st->clr = 1;
    else if (clr == CSS_CLEAR_RIGHT) st->clr = 2;
    else if (clr == CSS_CLEAR_BOTH) st->clr = 3;
    else if (clr == CSS_CLEAR_NONE) st->clr = 0;

    /* min-height: raise only, never clear the value parsed by the built-in parser */
    uint8_t mh = css_computed_min_height(cs, &v, &u);
    if (mh == CSS_MIN_HEIGHT_SET) {
        int px = lc_px(v, u);
        if (px > 0) {
            int zpx = lc_clamp16(g_z(px));
            if (zpx > st->min_h) st->min_h = (int16_t)zpx;
        }
    }

    /* positioning */
    uint8_t pos = css_computed_position(cs);
    if (pos == CSS_POSITION_RELATIVE) st->pos = GP_REL;
    else if (pos == CSS_POSITION_ABSOLUTE) st->pos = GP_ABS;
    else if (pos == CSS_POSITION_FIXED) st->pos = GP_FIXED;
    else if (pos == CSS_POSITION_STICKY) st->pos = GP_STICKY;
    else if (pos == CSS_POSITION_STATIC) st->pos = GP_STATIC;
    uint8_t ot;
    ot = css_computed_top(cs, &v, &u);
    /* Keep the legacy parser's `top` when libcss reports auto: libcss drops
     * offsets it considers inapplicable to sticky boxes, and clearing the
     * value here made nested sticky table headers stick at 0 instead of
     * their CSS offset (overlapping the sticky section header). */
    if (ot == CSS_TOP_SET) {
        int px = lc_px(v, u);
        if (px != -100000 && px >= 0) {
            st->pos_top = (int16_t)lc_clamp16(g_z(px));
            st->has_top = 1;
        }
    }
    ot = css_computed_left(cs, &v, &u);
    if (ot == CSS_LEFT_SET) { int px = lc_px(v, u); if (px != -100000) { st->pos_left = (int16_t)lc_clamp16(g_z(px)); st->has_left = 1; } }
    else if (ot == CSS_LEFT_AUTO) st->has_left = 0;
    int32_t zi = 0;
    if (css_computed_z_index(cs, &zi) == CSS_Z_INDEX_SET) {
        if (zi > 20) zi = 20;
        if (zi < -10) zi = -10;
        st->z_index = (int8_t)zi;
    }
    uint8_t lst = css_computed_list_style_type(cs);
    if (lst == CSS_LIST_STYLE_TYPE_NONE) st->list_none = 1;
    else if (lst != CSS_LIST_STYLE_TYPE_INHERIT && st->list_none) st->list_none = 0;

    /* box-sizing, column-gap / row-gap (grid and flex gap) */
    /* border-box is the browser default; an explicit content-box is parsed
     * by the home cascade and libcss's own default does not clear it. */
    uint8_t bsz = css_computed_box_sizing(cs);
    if (bsz == CSS_BOX_SIZING_BORDER_BOX) st->box_sizing = 1;
    {
        uint8_t gt = css_computed_column_gap(cs, &v, &u);
        if (gt == CSS_COLUMN_GAP_SET) {
            if (u == CSS_UNIT_PCT) {
                int pc = (int)((v + (1 << 9)) >> 10);
                if (pc >= 0) { if (pc > 100) pc = 100; st->gap_pct = (int16_t)pc; st->gap = 0; }
            } else {
                int px = lc_px(v, u);
                if (px >= 0) { if (px > 120) px = 120; st->gap = (int16_t)px; st->gap_pct = 0; }
            }
        }
        gt = css_computed_row_gap(cs, &v, &u);
        if (gt == CSS_ROW_GAP_SET) {
            if (u == CSS_UNIT_PCT) {
                int pc = (int)((v + (1 << 9)) >> 10);
                if (pc >= 0) { if (pc > 100) pc = 100; st->row_gap_pct = (int16_t)pc; st->row_gap = 0; }
            } else {
                int px = lc_px(v, u);
                if (px >= 0) { if (px > 120) px = 120; st->row_gap = (int16_t)px; st->row_gap_pct = 0; }
            }
        }
    }

    /* line-height, opacity, overflow */
    uint8_t lh = css_computed_line_height(cs, &v, &u);
    if (lh == CSS_LINE_HEIGHT_NUMBER) {
        int px = (int)((v * st->fpx + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
        if (px > 0) st->line_h = (int16_t)lc_clamp16(g_z(px));
    } else if (lh == CSS_LINE_HEIGHT_DIMENSION) {
        int px = lc_px(v, u);
        if (px <= 0 && u == CSS_UNIT_PCT) {
            int pc = (int)((v + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
            if (pc > 0) px = st->fpx * pc / 100;
        }
        if (px > 0) st->line_h = (int16_t)lc_clamp16(g_z(px));
    }
    css_fixed op = 0;
    if (css_computed_opacity(cs, &op) == CSS_OPACITY_SET) {
        int o = (int)((op * 255 + (1 << 9)) >> CSS_RADIX_POINT);
        if (o < 0) o = 0;
        if (o > 255) o = 255;
        st->opacity = (uint8_t)o;
    }
    uint8_t ox = css_computed_overflow_x(cs);
    uint8_t oy = css_computed_overflow_y(cs);
    if (ox == CSS_OVERFLOW_HIDDEN || ox == CSS_OVERFLOW_SCROLL || ox == CSS_OVERFLOW_AUTO)
        st->over_x = (uint8_t)((ox == CSS_OVERFLOW_HIDDEN) ? 1 : 2);
    else if (ox == CSS_OVERFLOW_VISIBLE) st->over_x = 0;
    if (oy == CSS_OVERFLOW_HIDDEN || oy == CSS_OVERFLOW_SCROLL || oy == CSS_OVERFLOW_AUTO)
        st->over_y = (uint8_t)((oy == CSS_OVERFLOW_HIDDEN) ? 1 : 2);
    else if (oy == CSS_OVERFLOW_VISIBLE) st->over_y = 0;

    /* visibility is left to the home cascade: libcss does not receive the
     * inline style attribute, so its computed VISIBLE would clear an inline
     * visibility:hidden. g_style_for() turns vis_hidden into display:none. */

    (void)v;
}
