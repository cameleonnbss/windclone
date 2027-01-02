/* WindClone - Win32 GUI layer (lot 0.1.782).
 *
 * Included by win32.c after the legacy helpers. Adds window classes W,
 * child controls (BUTTON, STATIC, EDIT, SysTabControl32, msctls_statusbar32),
 * menus, a real mouse/keyboard message pump, default control procedures,
 * subclassing and a few GDI/media helpers for real Windows programs.
 *
 * SPDX-License-Identifier: MIT
 */
#define GUI_MENU_BASE 0x61000000ULL

extern uint64_t win32_math_wcstod(const uint16_t *chars, int maxc, int *used);
extern void win32_math_sincos_bits(uint64_t xb, uint64_t *sb, uint64_t *cb);
extern void win32_math_set_xmm0(uint64_t bits);

static int gui_wide = 0;

char gui_tab_labels[WIN32_MAX_WINDOWS][8][24];

struct win32_menu *gui_menu_for(uint64_t h)
{
    if ((h & 0xFFFF0000ULL) != GUI_MENU_BASE)
        return NULL;
    unsigned idx = (unsigned)(h & 0xFFFF);
    if (idx == 0 || idx > WIN32_MAX_MENUS || !st.menus[idx - 1].used)
        return NULL;
    return &st.menus[idx - 1];
}

static int gui_menu_alloc(int popup)
{
    for (unsigned i = 0; i < WIN32_MAX_MENUS; i++) {
        if (!st.menus[i].used) {
            memset(&st.menus[i], 0, sizeof st.menus[i]);
            st.menus[i].used = 1;
            st.menus[i].is_popup = popup;
            return (int)i;
        }
    }
    return -1;
}

static struct win32_edit *gui_edit_for(struct win32_window *w)
{
    if (w == NULL || w->edit < 0 || w->edit >= WIN32_MAX_EDITS)
        return NULL;
    struct win32_edit *e = &st.edits[w->edit];
    return e->used ? e : NULL;
}

static struct win32_combo *gui_combo_for(struct win32_window *w)
{
    if (w == NULL || w->combo < 0 || w->combo >= WIN32_MAX_COMBOS)
        return NULL;
    struct win32_combo *cb = &st.combos[w->combo];
    return cb->used ? cb : NULL;
}

static void gui_str_to_wtext(const char *src, uint16_t *out, unsigned cap)
{
    ascii_to_wtext(src, out, cap);
}

static void gui_wtext_to_str(const uint16_t *src, char *out, unsigned cap)
{
    wtext_to_ascii(src, out, cap);
}

/* Decode a user string argument (wide or ascii) into both buffers. */
static int gui_read_text(uint64_t ptr, int wide, char *out, unsigned cap,
                         uint16_t *wout, unsigned wcap)
{
    if (ptr == 0) {
        out[0] = '\0';
        if (wout != NULL && wcap > 0) wout[0] = 0;
        return 0;
    }
    if (wide) {
        uint16_t tmp[256];
        if (u_wstr_exact(ptr, tmp, sizeof tmp / 2) < 0) {
            out[0] = '\0';
            if (wout && wcap) wout[0] = 0;
            return -1;
        }
        wtext_to_ascii(tmp, out, cap);
        if (wout && wcap) {
            unsigned i = 0;
            for (; tmp[i] && i + 1 < wcap; i++) wout[i] = tmp[i];
            wout[i] = 0;
        }
        return 0;
    }
    if (u_cstr(ptr, out, cap) < 0) {
        out[0] = '\0';
        if (wout && wcap) wout[0] = 0;
        return -1;
    }
    if (wout && wcap) ascii_to_wtext(out, wout, wcap);
    return 0;
}

/* --- small raw raster helpers for controls and menus ------------------ */
static void gui_px(struct win32_window *w, int x, int y, uint32_t rgb)
{
    if (x >= 0 && y >= 0 && x < w->w && y < w->h)
        wraster()[y * w->w + x] = rgb;
}

static void gui_fill(struct win32_window *w, int x0, int y0, int x1, int y1,
                     uint32_t rgb)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w->w) x1 = w->w;
    if (y1 > w->h) y1 = w->h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            wraster()[y * w->w + x] = rgb;
}

static void gui_frame(struct win32_window *w, int x0, int y0, int x1, int y1,
                      uint32_t rgb)
{
    for (int x = x0; x <= x1; x++) {
        gui_px(w, x, y0, rgb);
        gui_px(w, x, y1, rgb);
    }
    for (int y = y0; y <= y1; y++) {
        gui_px(w, x0, y, rgb);
        gui_px(w, x1, y, rgb);
    }
}

static int gui_text_len(const char *s)
{
    int n = 0;
    for (; *s; s++) if (*s != '&') n++;
    return n;
}

static void gui_text_at(struct win32_window *w, int x, int y, const char *s,
                        uint32_t rgb, int sc, int clipx1)
{
    for (; *s; s++) {
        if (*s == '&') continue;
        const uint8_t *rows = wc_font8[(unsigned char)*s];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = rows[row];
            for (int col = 0; col < 8; col++) {
                if (!(bits & (1u << col))) continue;
                for (int sy = 0; sy < sc; sy++)
                    for (int sx = 0; sx < sc; sx++) {
                        int px = x + col * sc + sx;
                        if (px < clipx1)
                            gui_px(w, px, y + row * sc + sy, rgb);
                    }
            }
        }
        x += 8 * sc;
    }
}

static uint16_t *gui_edit_buf(struct win32_window *w, int *lenp, int *selp)
{
    struct win32_edit *e = gui_edit_for(w);
    if (e == NULL) return NULL;
    if (lenp) *lenp = e->len;
    if (selp) *selp = e->sel;
    return e->text;
}

static void gui_edit_to_str(struct win32_window *w, char *out, unsigned cap)
{
    unsigned o = 0;
    uint16_t *b = gui_edit_buf(w, NULL, NULL);
    if (b != NULL) {
        for (int i = 0; b[i] && o + 1 < cap; i++) {
            uint16_t ch = b[i];
            if (ch == '\r' || ch == '\n') out[o++] = '\n';
            else if (ch < 0x80) out[o++] = (char)ch;
            else out[o++] = '?';
        }
    }
    out[o] = '\0';
}

/* --- menu rendering --------------------------------------------------- */
static void gui_menu_layout(struct win32_window *w)
{
    st.menu_n = 0;
    struct win32_menu *m = gui_menu_for(w->menu);
    if (m == NULL) return;
    int x = 8;
    for (int i = 0; i < m->n && st.menu_n < 16; i++) {
        int tw = gui_text_len(m->items[i].label) * 8 + 12;
        st.menu_title_x[st.menu_n] = x;
        st.menu_title_w[st.menu_n] = tw;
        st.menu_title_idx[st.menu_n] = i;
        st.menu_n++;
        x += tw + 2;
    }
}

static void gui_draw_menubar(struct win32_window *w)
{
    if (w->client_dy <= 0) return;
    gui_fill(w, 0, 0, w->w, w->client_dy, 0xE8E8E8);
    gui_fill(w, 0, w->client_dy - 1, w->w, w->client_dy, 0xA0A0A0);
    gui_menu_layout(w);
    struct win32_menu *m = gui_menu_for(w->menu);
    if (m == NULL) return;
    for (int k = 0; k < st.menu_n; k++) {
        int i = st.menu_title_idx[k];
        int x = st.menu_title_x[k], tw = st.menu_title_w[k];
        if (i == st.open_menu)
            gui_fill(w, x - 2, 2, x + tw - 4, w->client_dy - 2, 0xCCE4F7);
        gui_text_at(w, x + 2, (w->client_dy - 8) / 2, m->items[i].label,
                    0x000000, 1, w->w);
    }
}

static void gui_draw_popup(struct win32_window *w)
{
    if (st.open_menu < 0 || st.open_menu >= st.menu_n) return;
    struct win32_menu *bar = gui_menu_for(w->menu);
    if (bar == NULL) return;
    int idx = st.menu_title_idx[st.open_menu];
    if (idx < 0 || idx >= bar->n) return;
    struct win32_menu *pm = gui_menu_for((uint64_t)(unsigned)bar->items[idx].popup);
    if (pm == NULL) return;
    int bw = 120;
    for (int i = 0; i < pm->n; i++) {
        int tw = gui_text_len(pm->items[i].label) * 8 + 34;
        if (tw > bw) bw = tw;
    }
    if (bw > w->w - 8) bw = w->w - 8;
    int bh = 4;
    for (int i = 0; i < pm->n; i++)
        bh += pm->items[i].sep ? 6 : 16;
    int px = st.menu_title_x[st.open_menu] - 2;
    if (px + bw > w->w) px = w->w - bw;
    if (px < 0) px = 0;
    int py = w->client_dy;
    if (py + bh > w->h) py = w->h - bh;
    st.popup_x = px; st.popup_y = py; st.popup_w = bw; st.popup_h = bh;
    st.popup_menu = (int)(unsigned)bar->items[idx].popup;
    gui_fill(w, px, py, px + bw, py + bh, 0xFFFFFF);
    gui_frame(w, px, py, px + bw - 1, py + bh - 1, 0x808080);
    int y = py + 2;
    for (int i = 0; i < pm->n; i++) {
        struct win32_menu_item *it = &pm->items[i];
        if (it->sep) {
            gui_fill(w, px + 4, y + 2, px + bw - 4, y + 3, 0xC0C0C0);
            y += 6;
            continue;
        }
        if (st.mouse_y >= y && st.mouse_y < y + 16 &&
            st.mouse_x >= px && st.mouse_x < px + bw)
            gui_fill(w, px + 2, y, px + bw - 2, y + 16, 0xCCE4F7);
        gui_text_at(w, px + 22, y + 4, it->label, 0x000000, 1, px + bw - 4);
        y += 16;
    }
}

/* --- control rendering ------------------------------------------------ */
static void gui_tab_geom(struct win32_window *c, int i, int *x, int *y,
                         int *tw, int *th)
{
    int n = c->tab_n > 0 ? c->tab_n : 1;
    int avail = c->w - 4;
    int ww = avail / n;
    if (ww > 120) ww = 120;
    if (ww < 32) ww = 32;
    *x = 2 + i * ww;
    *y = 2;
    *tw = ww - 2;
    *th = 22;
}

static void gui_draw_control(struct win32_window *top, struct win32_window *c)
{
    int ox = c->x, oy = c->y + top->client_dy;
    int x0 = ox, y0 = oy, x1 = ox + c->w, y1 = oy + c->h;
    if (c->w <= 0 || c->h <= 0) return;
    if (c->ctrl == 1) { /* BUTTON */
        uint32_t bs = c->style & 0xFu;
        int checkable = (bs == 2 || bs == 3 || bs == 4 || bs == 5 ||
                         bs == 6 || bs == 9);
        char lab[128];
        gui_wtext_to_str(c->wtext, lab, sizeof lab);
        uint32_t fg = c->enabled ? 0x000000u : 0x808080u;
        if (checkable) {
            gui_fill(top, x0, y0, x1, y1, 0xF0F0F0);
            int radio = (bs == 4 || bs == 9);
            int bh = 13, bx = x0 + 6, by = y0 + (c->h - bh) / 2;
            gui_fill(top, bx, by, bx + bh, by + bh, 0xFFFFFF);
            gui_frame(top, bx, by, bx + bh - 1, by + bh - 1,
                      c->enabled ? 0x404040u : 0xA0A0A0u);
            if (radio) {
                gui_px(top, bx, by, 0xFFFFFF);
                gui_px(top, bx + bh - 1, by, 0xFFFFFF);
                gui_px(top, bx, by + bh - 1, 0xFFFFFF);
                gui_px(top, bx + bh - 1, by + bh - 1, 0xFFFFFF);
                if (c->check == 1) {
                    gui_fill(top, bx + 3, by + 4, bx + bh - 3, by + bh - 4, fg);
                    gui_fill(top, bx + 4, by + 3, bx + bh - 4, by + bh - 3, fg);
                }
            } else if (c->check == 1 || c->check == 2) {
                for (int k = 0; k < 6; k++) {
                    gui_px(top, bx + 3 + k, by + 5 + k, fg);
                    gui_px(top, bx + 4 + k, by + 5 + k, fg);
                }
                for (int k = 0; k < 3; k++) {
                    gui_px(top, bx + 9 - k, by + 10 - k, fg);
                    gui_px(top, bx + 10 - k, by + 10 - k, fg);
                }
            }
            if (c->check == 2)
                gui_fill(top, bx + 4, by + 6, bx + bh - 4, by + 7, fg);
            int tx = x0 + 24;
            int ty = y0 + (c->h - 8) / 2;
            gui_text_at(top, tx, ty, lab, fg, 1, x1 - 2);
            if (st.focus_hwnd == c->hwnd)
                gui_frame(top, tx - 3, ty - 2, x1 - 2, ty + 10, 0x3A7BD5u);
        } else {
            int pr = c->pressed ? 1 : 0;
            uint32_t face = c->enabled ? (pr ? 0xBDB9B0u : 0xD4D0C8u) : 0xD4D0C8u;
            gui_fill(top, x0, y0, x1, y1, face);
            gui_fill(top, x0, y0, x1, y0 + 1, 0xFFFFFF);
            gui_fill(top, x0, y0, x0 + 1, y1, 0xFFFFFF);
            gui_fill(top, x1 - 2, y0, x1, y1, 0x404040);
            gui_fill(top, x0, y1 - 1, x1, y1, 0x808080);
            gui_fill(top, x1 - 1, y0, x1, y1, 0x808080);
            int len = gui_text_len(lab);
            int sc = (len * 16 <= c->w - 8 && c->h >= 26) ? 2 : 1;
            int tx = x0 + (c->w - len * 8 * sc) / 2 + pr;
            int ty = y0 + (c->h - 8 * sc) / 2 + pr;
            gui_text_at(top, tx, ty, lab, fg, sc, x1 - 2);
            if (st.focus_hwnd == c->hwnd)
                gui_frame(top, x0 + 3, y0 + 3, x1 - 4, y1 - 4, 0x606060u);
        }
    } else if (c->ctrl == 2) { /* STATIC */
        gui_fill(top, x0, y0, x1, y1, 0xFFFFFF);
        char lab[256];
        gui_wtext_to_str(c->wtext, lab, sizeof lab);
        int len = gui_text_len(lab);
        uint32_t stl = c->style;
        int center = (stl & 1u) != 0;
        int right = (stl & 2u) != 0;
        int vcenter = (stl & 0x200u) != 0;
        int lendiff = 0;
        for (char *p = lab; *p; p++) if (*p == '\n' || *p == '\r') lendiff = 1;
        int sc = (len * 16 <= c->w - 8 && c->h >= 24 && !lendiff) ? 2 : 1;
        int tw = len * 8 * sc;
        int tx = x0 + 4;
        if (center) tx = x0 + (c->w - tw) / 2;
        if (right) tx = x1 - tw - 4;
        int ty = y0 + 3;
        if (vcenter || c->h > 40) ty = y0 + (c->h - 8 * sc) / 2;
        gui_text_at(top, tx, ty, lab, c->enabled ? 0x000000u : 0x808080u,
                    sc, x1 - 2);
    } else if (c->ctrl == 3) { /* EDIT */
        gui_fill(top, x0, y0, x1, y1, 0xFFFFFF);
        gui_frame(top, x0, y0, x1 - 1, y1 - 1,
                  st.focus_hwnd == c->hwnd ? 0x3A7BD5u : 0x808080u);
        char txt[WIN32_EDIT_MAX + 1];
        gui_edit_to_str(c, txt, sizeof txt);
        int fh = c->gdi_font_h >= 16 ? 14 : 10;
        int ty = y0 + 2;
        unsigned i = 0;
        int line_start = 1;
        while (txt[i] && ty + 8 < y1) {
            char line[160];
            unsigned n = 0;
            while (txt[i] && txt[i] != '\n' && n + 1 < sizeof line) line[n++] = txt[i++];
            line[n] = '\0';
            if (txt[i] == '\n') i++;
            if (line_start && n > 0) {
                gui_text_at(top, x0 + 3, ty, line, 0x000000, 1, x1 - 3);
            }
            ty += fh;
            line_start = (line_start || n > 0);
            if (n == 0 && txt[i] == '\0') break;
        }
        if (st.focus_hwnd == c->hwnd) {
            struct win32_edit *e = gui_edit_for(c);
            if (e) {
                int end = e->sel;
                char head[WIN32_EDIT_MAX + 1];
                gui_edit_to_str(c, head, sizeof head);
                if (end > (int)strlen(head)) end = (int)strlen(head);
                int col = 0, row = 0;
                for (int k = 0; k < end; k++) {
                    if (head[k] == '\n') { row++; col = 0; } else col++;
                }
                int cx = x0 + 3 + col * 8;
                int cy = y0 + 2 + row * fh;
                if (cx < x1 - 2 && cy + 9 < y1)
                    gui_fill(top, cx, cy, cx + 1, cy + 9, 0x000000);
            }
        }
    } else if (c->ctrl == 9) { /* COMBOBOX */
        struct win32_combo *cb = gui_combo_for(c);
        uint32_t fg = c->enabled ? 0x000000u : 0x808080u;
        gui_fill(top, x0, y0, x1, y1, c->enabled ? 0xFFFFFFu : 0xF0F0F0u);
        gui_frame(top, x0, y0, x1 - 1, y1 - 1,
                  st.focus_hwnd == c->hwnd ? 0x3A7BD5u : 0x808080u);
        int ab = 18;
        if (ab > c->w / 2) ab = c->w / 2;
        gui_fill(top, x1 - ab, y0 + 1, x1 - 1, y1 - 1,
                 c->enabled ? 0xD4D0C8u : 0xE8E8E8u);
        gui_fill(top, x1 - ab, y0 + 1, x1 - ab + 1, y1 - 1, 0x808080u);
        int ax = x1 - ab / 2, ay = y0 + c->h / 2;
        for (int k = 0; k < 4; k++)
            gui_fill(top, ax - k, ay - 3 + k, ax + k + 1, ay - 2 + k,
                     c->enabled ? 0x202020u : 0x808080u);
        if (cb != NULL && cb->sel >= 0 && cb->sel < cb->n)
            gui_text_at(top, x0 + 5, y0 + (c->h - 8) / 2, cb->items[cb->sel],
                        fg, 1, x1 - ab - 2);
    } else if (c->ctrl == 4) { /* TAB */
        gui_fill(top, x0, y0, x1, y1, 0xF0F0F0);
        for (int i = 0; i < c->tab_n; i++) {
            int tx, ty, tw, th;
            gui_tab_geom(c, i, &tx, &ty, &tw, &th);
            int sel = i == c->tab_sel;
            gui_fill(top, x0 + tx, y0 + ty, x0 + tx + tw, y0 + ty + th,
                     sel ? 0xFFFFFFu : 0xDCDCDCu);
            gui_frame(top, x0 + tx, y0 + ty, x0 + tx + tw, y0 + ty + th,
                      0x909090);
            gui_text_at(top, x0 + tx + 6, y0 + ty + 7,
                        gui_tab_labels[(c->hwnd - 1) % WIN32_MAX_WINDOWS][i],
                        0x000000, 1, x0 + tx + tw - 2);
        }
        gui_frame(top, x0, y0, x1 - 1, y1 - 1, 0x909090);
    } else if (c->ctrl == 5) { /* STATUS */
        gui_fill(top, x0, y0, x1, y1, 0xF0F0F0);
        gui_fill(top, x0, y0, x1, y0 + 1, 0xA0A0A0);
        char a[128], b[128];
        gui_wtext_to_str(c->wtext, a, sizeof a);
        gui_wtext_to_str(c->wtext2, b, sizeof b);
        gui_text_at(top, x0 + 5, y0 + (c->h - 8) / 2, a, 0x202020, 1, x1 - 2);
        int bx = x0 + c->w * 3 / 5;
        gui_fill(top, bx - 1, y0 + 3, bx, y1 - 2, 0xC0C0C0);
        gui_text_at(top, bx + 5, y0 + (c->h - 8) / 2, b, 0x202020, 1, x1 - 2);
    } else if (c->ctrl == 7) { /* LISTBOX reel (0.1.890) */
        gui_fill(top, x0, y0, x1, y1, 0xFFFFFF);
        gui_frame(top, x0, y0, x1 - 1, y1 - 1, 0x808080);
        struct win32_lbox *lb = (c->lb >= 0 && c->lb < WIN32_MAX_LBOXES &&
                                 st.lboxes[c->lb].used) ? &st.lboxes[c->lb] : NULL;
        int rowh = 16;
        int vis = (c->h - 4) / rowh;
        if (vis < 1) vis = 1;
        int barw = (lb && lb->n > vis) ? 12 : 0;
        if (lb != NULL) {
            for (int i = 0; i < vis; i++) {
                int idx = lb->top + i;
                if (idx >= lb->n) break;
                int ry = y0 + 2 + i * rowh;
                int selected = idx == lb->sel;
                if (selected)
                    gui_fill(top, x0 + 1, ry, x1 - 1 - barw, ry + rowh, 0x3399FF);
                gui_text_at(top, x0 + 4, ry + 4, lb->items[idx],
                            selected ? 0xFFFFFFu : 0x000000u, 1, x1 - 2 - barw);
            }
            if (barw > 0) {
                int bx0 = x1 - barw;
                gui_fill(top, bx0, y0 + 1, x1 - 1, y1 - 1, 0xE0E0E0);
                int track = c->h - 4;
                int thumb = track * vis / lb->n;
                if (thumb < 8) thumb = 8;
                int tpos = (lb->n > vis)
                               ? (track - thumb) * lb->top / (lb->n - vis) : 0;
                gui_fill(top, bx0 + 1, y0 + 2 + tpos, x1 - 2,
                         y0 + 2 + tpos + thumb, 0x909090);
            }
        }
    } else if (c->ctrl == 8) { /* LISTVIEW reel, vue rapport (0.1.890) */
        gui_fill(top, x0, y0, x1, y1, 0xFFFFFF);
        gui_frame(top, x0, y0, x1 - 1, y1 - 1, 0x808080);
        struct win32_lview *lv = (c->lv >= 0 && c->lv < WIN32_MAX_LVIEWS &&
                                  st.lviews[c->lv].used) ? &st.lviews[c->lv] : NULL;
        if (lv != NULL) {
            int hh = 20;
            gui_fill(top, x0 + 1, y0 + 1, x1 - 1, y0 + hh, 0xE8E8E8);
            gui_fill(top, x0 + 1, y0 + hh, x1 - 1, y0 + hh + 1, 0xA0A0A0);
            int cx0 = x0 + 1;
            for (int col = 0; col < lv->ncols && col < 4; col++) {
                int cw = lv->colw[col] > 0 ? lv->colw[col] : 100;
                gui_text_at(top, cx0 + 4, y0 + 6, lv->cols[col], 0x000000, 1, cx0 + cw);
                gui_fill(top, cx0 + cw, y0 + 1, cx0 + cw + 1, y1 - 1, 0xC0C0C0);
                cx0 += cw;
            }
            int rowh = 18;
            for (int r = 0; r < lv->nrows; r++) {
                int ry = y0 + hh + 2 + r * rowh;
                if (ry + rowh > y1 - 1) break;
                int selected = r == lv->sel;
                if (selected)
                    gui_fill(top, x0 + 1, ry, x1 - 1, ry + rowh, 0x3399FF);
                int cx = x0 + 1;
                for (int col = 0; col < lv->ncols && col < 4; col++) {
                    int cw = lv->colw[col] > 0 ? lv->colw[col] : 100;
                    gui_text_at(top, cx + 4, ry + 5, lv->cells[r][col],
                                selected ? 0xFFFFFFu : 0x000000u, 1, cx + cw);
                    cx += cw;
                }
            }
        }
    }
}

static void gui_draw_combo_drop(struct win32_window *top, struct win32_window *c)
{
    struct win32_combo *cb = gui_combo_for(c);
    if (cb == NULL || !cb->dropped || cb->n <= 0)
        return;
    int ox = c->x, oy = c->y + top->client_dy + c->h;
    int cw = c->w, ch = cb->n * 16 + 2;
    gui_fill(top, ox, oy, ox + cw, oy + ch, 0xFFFFFF);
    gui_frame(top, ox, oy, ox + cw - 1, oy + ch - 1, 0x404040);
    for (int i = 0; i < cb->n; i++) {
        int ry = oy + 1 + i * 16;
        int sel = i == cb->sel;
        if (sel)
            gui_fill(top, ox + 1, ry, ox + cw - 1, ry + 16, 0x3399FF);
        gui_text_at(top, ox + 5, ry + 4, cb->items[i],
                    sel ? 0xFFFFFFu : 0x000000u, 1, ox + cw - 2);
    }
}

static void gui_render_overlays(struct win32_window *w)
{
    if (!w->used || w->is_child || w->slot < 0)
        return;
    gui_draw_menubar(w);
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->parent != w->hwnd || !c->visible)
            continue;
        gui_draw_control(w, c);
    }
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->parent != w->hwnd || !c->visible)
            continue;
        if (c->ctrl == 9)
            gui_draw_combo_drop(w, c);
    }
    if (w->menu != 0 && st.open_menu >= 0)
        gui_draw_popup(w);
    /* barre de defilement verticale de la fenetre (0.1.890) */
    if (w->sb_show && w->sb_max > w->sb_min) {
        int bx = w->w - 14;
        if (bx > 0) {
            gui_fill(w, bx, w->client_dy, w->w, w->h, 0xE0E0E0);
            int track = w->h - w->client_dy;
            int span = w->sb_max - w->sb_min;
            int thumb = w->sb_page > 0 ? track * w->sb_page / (span + w->sb_page)
                                       : track / 8;
            if (thumb < 12) thumb = 12;
            if (thumb > track) thumb = track;
            int pos = w->sb_pos - w->sb_min;
            int tpos = span > 0 ? (track - thumb) * pos / span : 0;
            if (tpos < 0) tpos = 0;
            if (tpos > track - thumb) tpos = track - thumb;
            gui_fill(w, bx + 2, w->client_dy + tpos, w->w - 2,
                     w->client_dy + tpos + thumb, 0x909090);
        }
    }
}

/* --- messages --------------------------------------------------------- */
static int gui_post_message(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp)
{
    if (msg == WM_QUIT) {
        st.quit_posted = 1;
        return 1;
    }
    if (st.msg_count >= WIN32_MAX_MSGS)
        return 0;
    struct win32_pmsg *m = &st.msgs[st.msg_count++];
    m->hwnd = hwnd;
    m->msg = msg;
    m->wparam = wp;
    m->lparam = lp;
    return 1;
}

static void gui_destroy_window(struct win32_window *w);
static int64_t gui_def_window_proc(struct win32_window *w, uint32_t msg,
                                   uint64_t wp, uint64_t lp)
{
    (void)wp; (void)lp;
    if (w == NULL) return 0;
    switch (msg) {
    case WM_CLOSE:
        if (w->is_child) {
            gui_destroy_window(w);
        } else {
            gui_destroy_window(w);
            if (!w->is_child)
                st.quit_posted = 1;
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
    case WM_MOVE:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
        return 0;
    default:
        return 0;
    }
}

static void gui_show_window(struct win32_window *w, int cmd)
{
    if (w == NULL) return;
    if (w->is_child) {
        w->visible = cmd != 0;
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
        return;
    }
    w->visible = cmd != 0 ? 1 : 0;
    if (w->visible) {
        gui_fill(w, 0, w->client_dy, w->w, w->h, w->bg);
        present_window(w);
    }
}

static void gui_destroy_window(struct win32_window *w)
{
    if (w == NULL) return;
    if (w->is_child) {
        uint64_t par = w->parent;
        if (w->edit >= 0 && w->edit < WIN32_MAX_EDITS && st.edits[w->edit].used) {
            if (st.edits[w->edit].text) kfree(st.edits[w->edit].text);
            memset(&st.edits[w->edit], 0, sizeof st.edits[w->edit]);
        }
        if (w->ctrl == 7 && w->lb >= 0 && w->lb < WIN32_MAX_LBOXES)
            st.lboxes[w->lb].used = 0;
        if (w->ctrl == 8 && w->lv >= 0 && w->lv < WIN32_MAX_LVIEWS)
            st.lviews[w->lv].used = 0;
        if (w->ctrl == 9 && w->combo >= 0 && w->combo < WIN32_MAX_COMBOS)
            st.combos[w->combo].used = 0;
        if (st.focus_hwnd == w->hwnd) st.focus_hwnd = 0;
        w->used = 0;
        struct win32_window *p = win_for(par);
        if (p) present_window(p);
        return;
    }
    if (w->slot >= 0) {
        shell_win32_surface_close(w->slot);
        w->slot = -1;
    }
    w->used = 0;
    st.open_menu = -1;
    st.mouse_valid = 0;
}

static void gui_end(void)
{
    for (unsigned i = 0; i < WIN32_MAX_EDITS; i++) {
        if (st.edits[i].used && st.edits[i].text)
            kfree(st.edits[i].text);
        memset(&st.edits[i], 0, sizeof st.edits[i]);
    }
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used && !st.wins[i].is_child && st.wins[i].slot >= 0)
            shell_win32_surface_close(st.wins[i].slot);
    }
}

static void gui_set_window_text(struct win32_window *w, uint64_t ptr, int wide)
{
    if (w == NULL) return;
    char txt[256];
    uint16_t wt[256];
    gui_read_text(ptr, wide, txt, sizeof txt, wt, 256);
    copy_str(w->title, sizeof w->title, txt);
    memcpy(w->wtext, wt, sizeof wt);
    struct win32_edit *e = gui_edit_for(w);
    if (e != NULL) {
        int n = 0;
        while (wt[n] && n + 1 < e->cap) n++;
        if (n >= e->limit) n = e->limit;
        for (int i = 0; i < n; i++) e->text[i] = wt[i];
        e->text[n] = 0;
        e->len = n;
        e->sel = n;
        e->sel_end = n;
    }
    if (w->is_child) {
        if (w->ctrl == 2 || w->ctrl == 3 || w->ctrl == 1) {
            serial_write("win32: SetWindowText child hwnd ");
            serial_write_hex(w->hwnd);
            serial_write(" '");
            serial_write(txt);
            serial_write("'\n");
        }
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
    } else if (w->slot >= 0) {
        present_window(w);
    }
}

static int gui_window_text_length(struct win32_window *w)
{
    if (w == NULL) return 0;
    struct win32_edit *e = gui_edit_for(w);
    if (e != NULL) return e->len;
    int n = 0;
    while (w->wtext[n]) n++;
    return n;
}

static int64_t gui_get_window_text(struct win32_window *w, uint64_t buf, uint64_t cap, int wide)
{
    if (w == NULL || buf == 0 || cap == 0) return 0;
    struct win32_edit *e = gui_edit_for(w);
    if (e != NULL) {
        int n = e->len;
        if (n > (int)cap - 1) n = (int)cap - 1;
        for (int i = 0; i < n; i++) {
            if (wide) {
                uint16_t ch = e->text[i];
                if (!u_write(buf + (uint64_t)i * 2, &ch, 2)) return 0;
            } else {
                uint16_t ch = e->text[i];
                char c = ch < 0x80 ? (char)ch : '?';
                if (!u_write(buf + (uint64_t)i, &c, 1)) return 0;
            }
        }
        if (wide) {
            uint16_t z = 0;
            if (!u_write(buf + (uint64_t)n * 2, &z, 2)) return 0;
        } else {
            char z = '\0';
            if (!u_write(buf + (uint64_t)n, &z, 1)) return 0;
        }
        return n;
    }
    int n = 0;
    while (w->wtext[n]) n++;
    if (n > (int)cap - 1) n = (int)cap - 1;
    for (int i = 0; i < n; i++) {
        if (wide) {
            uint16_t ch = w->wtext[i];
            if (!u_write(buf + (uint64_t)i * 2, &ch, 2)) return 0;
        } else {
            char c = w->title[i];
            if (!u_write(buf + (uint64_t)i, &c, 1)) return 0;
        }
    }
    if (wide) {
        uint16_t z = 0;
        if (!u_write(buf + (uint64_t)n * 2, &z, 2)) return 0;
    } else {
        char z = '\0';
        if (!u_write(buf + (uint64_t)n, &z, 1)) return 0;
    }
    return n;
}

static void gui_move_window(struct win32_window *w, int x, int y, int nw, int nh,
                            int repaint)
{
    if (w == NULL) return;
    w->x = x;
    w->y = y;
    if (nw > 0 && nw <= WIN32_MAX_W) w->w = nw;
    if (nh > 0 && nh <= WIN32_MAX_H) w->h = nh;
    if (w->is_child) {
        struct win32_window *p = win_for(w->parent);
        if (p && repaint) present_window(p);
    } else if (repaint && w->visible) {
        present_window(w);
    }
}

/* --- EDIT control ----------------------------------------------------- */
static void gui_edit_notify(struct win32_window *c, uint32_t code)
{
    if (c->parent != 0) {
        struct win32_window *p = win_for(c->parent);
        if (p) present_window(p);
        gui_post_message(c->parent, WM_COMMAND,
                         (c->ctrl_id & 0xFFFF) | ((uint64_t)code << 16), c->hwnd);
    }
}

static void gui_edit_insert(struct win32_window *c, struct win32_edit *e,
                            const uint16_t *ins, int n, int replace_sel)
{
    if (e == NULL) return;
    int a = e->sel, b = e->sel_end;
    if (a > b) { int t = a; a = b; b = t; }
    if (!replace_sel) { a = b = e->sel; }
    if (a < 0) a = 0;
    if (b > e->len) b = e->len;
    int limit = e->limit > 0 && e->limit < e->cap - 1 ? e->limit : e->cap - 1;
    int room = limit - (e->len - (b - a));
    if (room < 0) room = 0;
    if (n > room) n = room;
    if (n < 0) n = 0;
    for (int i = e->len - 1; i >= b; i--)
        e->text[i + n] = e->text[i];
    for (int i = 0; i < n; i++)
        e->text[a + i] = ins[i];
    e->len = e->len - (b - a) + n;
    e->text[e->len] = 0;
    e->sel = a + n;
    e->sel_end = e->sel;
    serial_write("win32: EDIT insert hwnd ");
    serial_write_hex(c->hwnd);
    serial_write(" len ");
    serial_write_dec((uint64_t)e->len);
    serial_write("\n");
    gui_edit_notify(c, 0x300); /* EN_CHANGE */
}

static void gui_edit_ascii_insert(struct win32_window *c, struct win32_edit *e,
                                  const char *s, int n)
{
    uint16_t tmp[512];
    if (n > 511) n = 511;
    for (int i = 0; i < n; i++) tmp[i] = (uint8_t)s[i];
    gui_edit_insert(c, e, tmp, n, 1);
}

static int64_t gui_edit_proc(struct win32_window *w, uint32_t msg, uint64_t wp,
                             uint64_t lp)
{
    struct win32_edit *e = gui_edit_for(w);
    if (e == NULL) return 0;
    int wide = gui_wide;
    switch (msg) {
    case WM_CHAR: {
        int ch = (int)(wp & 0xFFFF);
        if (ch == '\b') {
            int a = e->sel, b = e->sel_end;
            if (a > b) { int t = a; a = b; b = t; }
            if (a == b && a > 0) { a--; b++; b--; b = e->sel; }
            if (a != e->sel_end || b != e->sel) {
                e->sel = a; e->sel_end = b;
            }
            if (b > a) {
                for (int i = b; i < e->len; i++) e->text[a + i - b] = e->text[i];
                e->len -= (b - a);
                e->text[e->len] = 0;
                e->sel = e->sel_end = a;
                gui_edit_notify(w, 0x300);
            } else if (e->sel > 0) {
                int a2 = e->sel - 1, b2 = e->sel;
                for (int i = b2; i < e->len; i++) e->text[a2 + i - b2] = e->text[i];
                e->len--;
                e->text[e->len] = 0;
                e->sel = e->sel_end = a2;
                gui_edit_notify(w, 0x300);
            }
            return 0;
        }
        if (ch == '\r') {
            uint16_t nl[2] = { '\r', '\n' };
            gui_edit_insert(w, e, nl, 2, 1);
            return 0;
        }
        if (ch == '\t') {
            uint16_t sp[2] = { ' ', ' ' };
            gui_edit_insert(w, e, sp, 2, 1);
            return 0;
        }
        if (ch >= 0x20 && ch != 0x7F) {
            uint16_t chw = (uint16_t)ch;
            gui_edit_insert(w, e, &chw, 1, 1);
        }
        return 0;
    }
    case 0x00B1: { /* EM_SETSEL */
        int a = (int32_t)wp, b = (int32_t)lp;
        if (a == -1) a = e->len;
        if (b == -1) b = e->len;
        if (a < 0) a = 0;
        if (b < 0) b = 0;
        if (a > e->len) a = e->len;
        if (b > e->len) b = e->len;
        e->sel = a; e->sel_end = b;
        return 0;
    }
    case 0x00B0: { /* EM_GETSEL */
        int a = e->sel, b = e->sel_end;
        if (wp) { uint32_t v = (uint32_t)a; u_write(wp, &v, 4); }
        if (lp) { uint32_t v = (uint32_t)b; u_write(lp, &v, 4); }
        return (int64_t)((uint32_t)a | ((uint32_t)b << 16));
    }
    case 0x00C9: { /* EM_LINEFROMCHAR */
        int pos = wp == (uint64_t)(int64_t)-1 ? e->sel : (int)wp;
        if (pos < 0) pos = 0;
        if (pos > e->len) pos = e->len;
        int line = 0;
        for (int i = 0; i < pos; i++) if (e->text[i] == '\n') line++;
        return line;
    }
    case 0x00BB: { /* EM_LINEINDEX */
        int line = (int)wp;
        if (line < 0) return e->sel;
        int pos = 0, cur = 0;
        while (cur < line && pos < e->len) {
            if (e->text[pos] == '\n') cur++;
            pos++;
        }
        return pos <= e->len ? pos : -1;
    }
    case 0x00C4: { /* EM_GETLINE */
        int line = (int)wp;
        int pos = 0, cur = 0;
        while (cur < line && pos < e->len) {
            if (e->text[pos] == '\n') cur++;
            pos++;
        }
        int n = 0;
        while (pos + n < e->len && e->text[pos + n] != '\r' &&
               e->text[pos + n] != '\n' && n < 510)
            n++;
        for (int i = 0; i < n; i++) {
            if (wide) { uint16_t ch = e->text[pos + i]; if (!u_write(lp + (uint64_t)i * 2, &ch, 2)) break; }
            else { char c = (char)(e->text[pos + i] & 0xFF); if (!u_write(lp + (uint64_t)i, &c, 1)) break; }
        }
        if (wide) { uint16_t z = 0; u_write(lp + (uint64_t)n * 2, &z, 2); }
        else { char z = 0; u_write(lp + (uint64_t)n, &z, 1); }
        return n;
    }
    case 0x00C2: { /* EM_REPLACESEL */
        if (wide) {
            uint16_t tmp[512];
            int n = 0;
            if (lp) {
                while (n < 511) {
                    uint16_t ch = 0;
                    if (!u_read(lp + (uint64_t)n * 2, &ch, 2) || ch == 0) break;
                    tmp[n++] = ch;
                }
            }
            gui_edit_insert(w, e, tmp, n, 1);
        } else {
            char tmp[512];
            int n = 0;
            if (lp && u_cstr(lp, tmp, sizeof tmp) >= 0) n = (int)strlen(tmp);
            gui_edit_ascii_insert(w, e, tmp, n);
        }
        return 1;
    }
    case 0x00B7: /* EM_SCROLLCARET */
    case 0x00D3: /* EM_SETMARGINS */
        return 0;
    case 0x00C5: /* EM_SETLIMITTEXT */
        if ((int)wp > 0) e->limit = (int)wp < e->cap ? (int)wp : e->cap - 1;
        return 0;
    case 0x00D5: /* EM_GETLIMITTEXT */
        return e->limit;
    case 0x00BA: { /* EM_GETLINECOUNT */
        int lines = 1;
        for (int i = 0; i < e->len; i++) if (e->text[i] == '\n') lines++;
        return lines;
    }
    case 0x0434: { /* EM_EXGETSEL */
        int32_t cr[2] = { e->sel, e->sel_end };
        u_write(lp, cr, 8);
        return 0;
    }
    case 0x0437: { /* EM_EXSETSEL */
        int32_t cr[2] = { 0, 0 };
        if (lp && u_read(lp, cr, 8)) {
            int a = cr[0], b = cr[1];
            if (a < 0) a = 0;
            if (b < 0) b = 0;
            if (a > e->len) a = e->len;
            if (b > e->len) b = e->len;
            e->sel = a; e->sel_end = b;
        }
        return 0;
    }
    case 0x00B8: return 0; /* EM_GETMODIFY */
    case 0x00B9: return 0; /* EM_SETMODIFY */
    case 0x00C6: return 0; /* EM_CANUNDO */
    case 0x00C7: return 0; /* EM_UNDO */
    case 0x00CD: return 0; /* EM_EMPTYUNDOBUFFER */
    case 0x0301: { /* WM_COPY */
        int a = e->sel, b = e->sel_end;
        if (a > b) { int t = a; a = b; b = t; }
        if (b > e->len) b = e->len;
        if (a < 0) a = 0;
        return 0;
    }
    case 0x0300: /* WM_CUT */
    case 0x0303: /* WM_CLEAR */
    case 0x0302: /* WM_PASTE */
        return 0;
    case WM_LBUTTONDOWN:
        st.focus_hwnd = w->hwnd;
        return 0;
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
        return 0;
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        return 0;
    }
}

/* --- TAB control ------------------------------------------------------ */
static int64_t gui_tab_proc(struct win32_window *w, uint32_t msg, uint64_t wp,
                            uint64_t lp)
{
    int wide = gui_wide;
    switch (msg) {
    case 0x1304: return w->tab_n;                 /* TCM_GETITEMCOUNT */
    case 0x130B: return w->tab_sel;               /* TCM_GETCURSEL */
    case 0x130C: {                                /* TCM_SETCURSEL */
        int old = w->tab_sel;
        w->tab_sel = (int)wp;
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
        return old;
    }
    case 0x1305: {                                /* TCM_GETITEMW */
        int idx = (int)wp;
        if (idx < 0 || idx >= w->tab_n || lp == 0) return 0;
        uint64_t ptr = 0;
        u_read(lp + 16, &ptr, 8);
        if (ptr != 0) {
            char lab[32];
            gui_wtext_to_str(w->wtext, lab, sizeof lab);
            (void)lab;
        }
        return 1;
    }
    case 0x133E:                                  /* TCM_INSERTITEMW */
    case 0x1307: {                                /* TCM_INSERTITEMA */
        int is_w = (msg == 0x133E);
        int idx = (int)wp;
        if (idx < 0 || idx > w->tab_n || w->tab_n >= 8) return -1;
        char lab[32] = "";
        uint16_t wl[32];
        gui_str_to_wtext("", wl, 32);
        if (lp != 0) {
            if (is_w) {
                uint64_t ptr = 0;
                u_read(lp + 16, &ptr, 8);
                if (ptr == (uint64_t)(int64_t)-1) {
                    gui_str_to_wtext("Note", wl, 32);
                    wtext_to_ascii(wl, lab, sizeof lab);
                } else if (ptr != 0) {
                    uint16_t tmp[260];
                    if (u_wstr_exact(ptr, tmp, 260) >= 0) {
                        wtext_to_ascii(tmp, lab, sizeof lab);
                    }
                }
            } else {
                uint64_t ptr = 0;
                u_read(lp + 12, &ptr, 8);
                if (ptr != 0 && ptr != (uint64_t)(intptr_t)-1) {
                    u_cstr(ptr, lab, sizeof lab);
                } else if (ptr == (uint64_t)(intptr_t)-1) {
                    copy_str(lab, sizeof lab, "Note");
                }
            }
        }
        /* store the tab label in a per-window slot table */
        for (int i = w->tab_n; i > idx; i--)
            for (int k = 0; k < 24; k++)
                gui_tab_labels[w->hwnd - 1][i][k] = gui_tab_labels[w->hwnd - 1][i - 1][k];
        for (int k = 0; k < 23 && lab[k]; k++)
            gui_tab_labels[w->hwnd - 1][idx][k] = lab[k];
        gui_tab_labels[w->hwnd - 1][idx][23] = '\0';
        w->tab_n++;
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
        return idx;
    }
    case 0x133D:                                  /* TCM_SETITEMW */
    case 0x1306: {                                /* TCM_SETITEMA */
        int idx = (int)wp;
        if (idx < 0 || idx >= w->tab_n || lp == 0) return 0;
        char lab[32] = "";
        if (msg == 0x133D) {
            uint64_t ptr = 0;
            u_read(lp + 16, &ptr, 8);
            if (ptr != 0 && ptr != (uint64_t)(int64_t)-1) {
                uint16_t tmp[260];
                if (u_wstr_exact(ptr, tmp, 260) >= 0) wtext_to_ascii(tmp, lab, sizeof lab);
            }
        } else {
            uint64_t ptr = 0;
            u_read(lp + 12, &ptr, 8);
            if (ptr != 0) u_cstr(ptr, lab, sizeof lab);
        }
        for (int k = 0; k < 23 && lab[k]; k++) gui_tab_labels[w->hwnd - 1][idx][k] = lab[k];
        gui_tab_labels[w->hwnd - 1][idx][23] = '\0';
        return 1;
    }
    case 0x1308: {                                /* TCM_DELETEITEM */
        int idx = (int)wp;
        if (idx < 0 || idx >= w->tab_n) return 0;
        for (int i = idx; i < w->tab_n - 1; i++)
            for (int k = 0; k < 24; k++)
                gui_tab_labels[w->hwnd - 1][i][k] = gui_tab_labels[w->hwnd - 1][i + 1][k];
        w->tab_n--;
        return 1;
    }
    case 0x1309:                                  /* TCM_DELETEALLITEMS */
        w->tab_n = 0;
        w->tab_sel = 0;
        return 1;
    case 0x130A: {                                /* TCM_GETITEMRECT */
        int idx = (int)wp;
        if (idx < 0 || idx >= w->tab_n || lp == 0) return 0;
        int tx, ty, tw, th;
        gui_tab_geom(w, idx, &tx, &ty, &tw, &th);
        int32_t r[4] = { tx, ty, tx + tw, ty + th };
        return u_write(lp, r, 16);
    }
    case 0x130D: {                                /* TCM_HITTEST */
        if (lp == 0) return -1;
        int32_t pt[2] = { 0, 0 };
        u_read(lp, pt, 8);
        for (int i = 0; i < w->tab_n; i++) {
            int tx, ty, tw, th;
            gui_tab_geom(w, i, &tx, &ty, &tw, &th);
            if (pt[0] >= tx && pt[0] < tx + tw && pt[1] >= ty && pt[1] < ty + th) {
                uint32_t flags = 1;
                u_write(lp + 8, &flags, 4);
                return i;
            }
        }
        return -1;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        (void)wide;
        return 0;
    }
}

/* --- STATUS bar ------------------------------------------------------- */
static int64_t gui_status_proc(struct win32_window *w, uint32_t msg, uint64_t wp,
                               uint64_t lp)
{
    int wide = gui_wide;
    switch (msg) {
    case 0x040B: /* SB_SETTEXTW */
    case 0x0401: { /* SB_SETTEXT (A) */
        int part = (int)(wp & 0xFF);
        uint16_t tmp[128];
        char txt[128];
        if (msg == 0x040B)
            gui_read_text(lp, 1, txt, sizeof txt, tmp, 128);
        else
            gui_read_text(lp, 0, txt, sizeof txt, tmp, 128);
        if (part == 0) memcpy(w->wtext, tmp, sizeof w->wtext);
        else memcpy(w->wtext2, tmp, 128);
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
        return 1;
    }
    case 0x0404: /* SB_SETPARTS */
        return 1;
    case 0x040D: /* SB_GETTEXTW */
    case 0x0403: { /* SB_GETTEXT (A) */
        int part = (int)(wp & 0xFF);
        uint16_t *src = part == 0 ? w->wtext : w->wtext2;
        if (lp == 0) return 0;
        if (msg == 0x040D) {
            for (int i = 0; i < 127; i++) {
                uint16_t ch = src[i];
                u_write(lp + (uint64_t)i * 2, &ch, 2);
                if (!ch) break;
            }
        } else {
            for (int i = 0; i < 127; i++) {
                char ch = src[i] < 0x80 ? (char)src[i] : '?';
                u_write(lp + (uint64_t)i, &ch, 1);
                if (!ch) break;
            }
        }
        return 1;
    }
    case 0x040C: /* SB_GETTEXTLENGTHW */
    case 0x0402: { /* SB_GETTEXTLENGTHA */
        uint16_t *src = (wp & 1) ? w->wtext2 : w->wtext;
        int n = 0;
        while (src[n] && n < 127) n++;
        return (int64_t)((uint32_t)n | (0u << 16));
    }
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        (void)wide;
        return 0;
    }
}

/* --- LISTBOX et LISTVIEW reels (0.1.890) ----------------------------- */
static struct win32_lbox *gui_lbox_for(struct win32_window *w)
{
    if (w == NULL || w->lb < 0 || w->lb >= WIN32_MAX_LBOXES ||
        !st.lboxes[w->lb].used)
        return NULL;
    return &st.lboxes[w->lb];
}

static struct win32_lview *gui_lview_for(struct win32_window *w)
{
    if (w == NULL || w->lv < 0 || w->lv >= WIN32_MAX_LVIEWS ||
        !st.lviews[w->lv].used)
        return NULL;
    return &st.lviews[w->lv];
}

static void gui_child_repaint(struct win32_window *w)
{
    if (w != NULL && w->parent != 0) {
        struct win32_window *p = win_for(w->parent);
        if (p) present_window(p);
    }
}

static void gui_lbox_select(struct win32_window *w, struct win32_lbox *lb,
                            int idx, int notify)
{
    if (w == NULL || lb == NULL || idx < 0 || idx >= lb->n)
        return;
    lb->sel = idx;
    int vis = (w->h - 4) / 16;
    if (vis < 1) vis = 1;
    if (idx < lb->top) lb->top = idx;
    if (idx >= lb->top + vis) lb->top = idx - vis + 1;
    if (lb->top < 0) lb->top = 0;
    serial_write("win32: listbox select hwnd ");
    serial_write_hex(w->hwnd);
    serial_write(" idx ");
    serial_write_dec((uint64_t)idx);
    serial_write(" text '");
    serial_write(lb->items[idx]);
    serial_write("'\n");
    gui_child_repaint(w);
    if (notify && w->parent != 0)
        gui_post_message(w->parent, WM_COMMAND,
                         (w->ctrl_id & 0xFFFF) | ((uint64_t)1 << 16), w->hwnd);
}

static int64_t gui_lbox_proc(struct win32_window *w, uint32_t msg, uint64_t wp,
                             uint64_t lp)
{
    struct win32_lbox *lb = gui_lbox_for(w);
    if (lb == NULL) return 0;
    int wide = gui_wide;
    switch (msg) {
    case 0x0180: /* LB_ADDSTRING */
    case 0x0181: { /* LB_INSERTSTRING */
        char txt[128];
        if (gui_read_text(lp, wide, txt, sizeof txt, NULL, 0) < 0)
            return -1;
        int at = (msg == 0x0181 && (int)wp >= 0) ? (int)wp : lb->n;
        if (at > lb->n) at = lb->n;
        if (at < 0) at = 0;
        if (lb->n >= 32) return -1;
        for (int i = lb->n; i > at; i--)
            memcpy(lb->items[i], lb->items[i - 1], sizeof lb->items[i]);
        copy_str(lb->items[at], sizeof lb->items[at], txt);
        lb->n++;
        if (lb->sel >= at) lb->sel++;
        gui_child_repaint(w);
        return at;
    }
    case 0x0182: { /* LB_DELETESTRING */
        int idx = (int)wp;
        if (idx < 0 || idx >= lb->n) return -1;
        for (int i = idx; i + 1 < lb->n; i++)
            memcpy(lb->items[i], lb->items[i + 1], sizeof lb->items[i]);
        lb->n--;
        if (lb->sel == idx) lb->sel = -1;
        else if (lb->sel > idx) lb->sel--;
        gui_child_repaint(w);
        return lb->n;
    }
    case 0x0184: /* LB_RESETCONTENT */
        lb->n = 0; lb->sel = -1; lb->top = 0;
        gui_child_repaint(w);
        return 0;
    case 0x0186: { /* LB_SETCURSEL */
        int old = lb->sel;
        if ((int)wp < 0) lb->sel = -1;
        else if ((int)wp < lb->n) {
            lb->sel = (int)wp;
            int vis = (w->h - 4) / 16;
            if (vis < 1) vis = 1;
            if (lb->sel < lb->top) lb->top = lb->sel;
            if (lb->sel >= lb->top + vis) lb->top = lb->sel - vis + 1;
        }
        gui_child_repaint(w);
        return old;
    }
    case 0x0188: /* LB_GETCURSEL */
        return lb->sel;
    case 0x018B: /* LB_GETCOUNT */
        return lb->n;
    case 0x018A: { /* LB_GETTEXTLEN */
        int idx = (int)wp;
        if (idx < 0 || idx >= lb->n) return -1;
        return (int64_t)strlen(lb->items[idx]);
    }
    case 0x0189: { /* LB_GETTEXT */
        int idx = (int)wp;
        if (idx < 0 || idx >= lb->n || lp == 0) return -1;
        const char *s = lb->items[idx];
        if (wide) {
            for (unsigned i = 0; s[i]; i++) {
                uint16_t ch = (uint8_t)s[i];
                if (!u_write(lp + (uint64_t)i * 2, &ch, 2)) return -1;
            }
            uint16_t z = 0;
            u_write(lp + (uint64_t)strlen(s) * 2, &z, 2);
        } else {
            u_write(lp, s, strlen(s) + 1);
        }
        return (int64_t)strlen(s);
    }
    case 0x0197: /* LB_SETTOPINDEX */
        lb->top = (int)wp < 0 ? 0 : (int)wp;
        if (lb->top > lb->n - 1) lb->top = lb->n > 0 ? lb->n - 1 : 0;
        gui_child_repaint(w);
        return 0;
    case 0x018E: /* LB_GETTOPINDEX */
        return lb->top;
    case 0x0185: { /* LB_SETSEL */
        int idx = (int)lp;
        if (idx >= 0 && idx < lb->n) {
            if ((int)wp == 1) lb->sel = idx;
            else if (lb->sel == idx) lb->sel = -1;
        }
        return 1;
    }
    case 0x0187: /* LB_GETSEL */
        return (int)wp == lb->sel ? 1 : 0;
    case WM_LBUTTONDOWN: {
        st.focus_hwnd = w->hwnd;
        int ly = (int)((lp >> 16) & 0xFFFF);
        int idx = lb->top + (ly - 2) / 16;
        if (ly >= 2 && idx >= 0 && idx < lb->n)
            gui_lbox_select(w, lb, idx, 1);
        return 0;
    }
    case WM_KEYDOWN: {
        int vk = (int)wp;
        if (vk == 0x28 || vk == 0x26) { /* VK_DOWN / VK_UP */
            int idx = lb->sel;
            if (idx < 0) idx = vk == 0x28 ? 0 : lb->n - 1;
            else idx += vk == 0x28 ? 1 : -1;
            if (idx >= 0 && idx < lb->n)
                gui_lbox_select(w, lb, idx, 1);
        }
        return 0;
    }
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        return 0;
    }
}

static int64_t gui_lview_proc(struct win32_window *w, uint32_t msg, uint64_t wp,
                              uint64_t lp)
{
    struct win32_lview *lv = gui_lview_for(w);
    if (lv == NULL) return 0;
    int wide = gui_wide;
    switch (msg) {
    case 0x101B: /* LVM_INSERTCOLUMNA */
    case 0x1061: { /* LVM_INSERTCOLUMNW */
        if (lv->ncols >= 4) return -1;
        int col = lv->ncols;
        if (lp != 0) {
            int32_t cx = 0;
            uint64_t txt = 0;
            uint32_t mask = 0;
            u_read(lp, &mask, 4);
            u_read(lp + 8, &cx, 4);
            u_read(lp + 16, &txt, 8);
            lv->colw[col] = (cx > 8 && cx < 600) ? cx : 100;
            if (txt != 0)
                gui_read_text(txt, (msg == 0x1061) ? 1 : wide,
                              lv->cols[col], sizeof lv->cols[col], NULL, 0);
            else
                lv->cols[col][0] = '\0';
        }
        lv->ncols++;
        gui_child_repaint(w);
        return col;
    }
    case 0x1007: /* LVM_INSERTITEMA */
    case 0x104D: { /* LVM_INSERTITEMW */
        int row = lv->nrows;
        int sub = 0;
        uint64_t txt = 0;
        if (lp != 0) {
            int32_t it = 0, si = 0;
            u_read(lp + 4, &it, 4);
            u_read(lp + 8, &si, 4);
            u_read(lp + 24, &txt, 8);
            if (it >= 0 && it < 32) row = it;
            sub = si >= 0 && si < 4 ? si : 0;
        }
        if (row >= 32) return -1;
        if (row >= lv->nrows) lv->nrows = row + 1;
        if (lv->ncols < 1) lv->ncols = 1;
        if (lv->colw[0] <= 0) lv->colw[0] = 100;
        if (txt != 0)
            gui_read_text(txt, (msg == 0x104D) ? 1 : wide,
                          lv->cells[row][sub], sizeof lv->cells[row][sub], NULL, 0);
        gui_child_repaint(w);
        return row;
    }
    case 0x102E: /* LVM_SETITEMTEXTA */
    case 0x1074: { /* LVM_SETITEMTEXTW */
        int row = (int)wp;
        int sub = 0;
        uint64_t txt = 0;
        if (lp != 0) {
            int32_t si = 0;
            u_read(lp + 8, &si, 4);
            u_read(lp + 24, &txt, 8);
            sub = si >= 0 && si < 4 ? si : 0;
        }
        if (row < 0 || row > lv->nrows) return 0;
        if (row == lv->nrows) lv->nrows++;
        if (txt != 0)
            gui_read_text(txt, (msg == 0x1074) ? 1 : wide,
                          lv->cells[row][sub], sizeof lv->cells[row][sub], NULL, 0);
        gui_child_repaint(w);
        return 1;
    }
    case 0x102D: /* LVM_GETITEMTEXTA */
    case 0x1073: { /* LVM_GETITEMTEXTW */
        int row = (int)wp;
        int sub = 0;
        uint64_t txt = 0;
        int32_t cap = 0;
        if (lp == 0 || row < 0 || row >= lv->nrows) return 0;
        u_read(lp + 8, &sub, 4);
        u_read(lp + 24, &txt, 8);
        u_read(lp + 32, &cap, 4);
        if (sub < 0 || sub >= 4) sub = 0;
        const char *s = lv->cells[row][sub];
        int n = (int)strlen(s);
        if (txt == 0) return 0;
        if (msg == 0x1073) {
            if (cap <= 0 || cap > 256) cap = 256;
            if (n > cap - 1) n = (int)cap - 1;
            for (int i = 0; i < n; i++) {
                uint16_t ch = (uint8_t)s[i];
                u_write(txt + (uint64_t)i * 2, &ch, 2);
            }
            uint16_t z = 0;
            u_write(txt + (uint64_t)n * 2, &z, 2);
        } else {
            if (cap <= 0 || cap > 256) cap = 256;
            if (n > cap - 1) n = (int)cap - 1;
            u_write(txt, s, (uint64_t)n);
            char z = 0;
            u_write(txt + (uint64_t)n, &z, 1);
        }
        return n;
    }
    case 0x1004: /* LVM_GETITEMCOUNT */
        return lv->nrows;
    case 0x1009: /* LVM_DELETEALLITEMS */
        lv->nrows = 0; lv->sel = -1;
        gui_child_repaint(w);
        return 1;
    case 0x100C: { /* LVM_GETNEXTITEM */
        uint32_t flags = (uint32_t)lp;
        int start = (int32_t)wp;
        if ((flags & 2) && lv->sel > start) return lv->sel; /* LVNI_SELECTED */
        return -1;
    }
    case 0x1032: /* LVM_GETSELECTEDCOUNT */
        return lv->sel >= 0 ? 1 : 0;
    case 0x102B: { /* LVM_SETITEMSTATE */
        int row = (int)wp;
        uint32_t state = 0, mask = 0;
        if (lp != 0) {
            u_read(lp + 12, &state, 4);
            u_read(lp + 16, &mask, 4);
        }
        if (row >= 0 && row < lv->nrows && (mask & 2)) {
            if (state & 2) lv->sel = row;
            else if (lv->sel == row) lv->sel = -1;
        }
        return 1;
    }
    case 0x102C: { /* LVM_GETITEMSTATE */
        int row = (int)wp;
        uint32_t mask = (uint32_t)lp;
        return (mask & 2) && row == lv->sel ? 2 : 0;
    }
    case 0x1036: /* LVM_SETEXTENDEDLISTVIEWSTYLE */
        return 1;
    case WM_LBUTTONDOWN: {
        st.focus_hwnd = w->hwnd;
        int ly = (int)((lp >> 16) & 0xFFFF);
        int row = (ly - 22) / 18;
        if (ly >= 22 && row >= 0 && row < lv->nrows) {
            lv->sel = row;
            serial_write("win32: listview select hwnd ");
            serial_write_hex(w->hwnd);
            serial_write(" row ");
            serial_write_dec((uint64_t)row);
            serial_write(" text '");
            serial_write(lv->cells[row][0]);
            serial_write("'\n");
            gui_child_repaint(w);
        }
        return 0;
    }
    case WM_KEYDOWN: {
        int vk = (int)wp;
        if (vk == 0x28 || vk == 0x26) {
            int row = lv->sel;
            if (row < 0) row = vk == 0x28 ? 0 : lv->nrows - 1;
            else row += vk == 0x28 ? 1 : -1;
            if (row >= 0 && row < lv->nrows) {
                lv->sel = row;
                serial_write("win32: listview select hwnd ");
                serial_write_hex(w->hwnd);
                serial_write(" row ");
                serial_write_dec((uint64_t)row);
                serial_write(" text '");
                serial_write(lv->cells[row][0]);
                serial_write("'\n");
                gui_child_repaint(w);
            }
        }
        return 0;
    }
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        return 0;
    }
}

static void gui_combo_notify(struct win32_window *w, uint32_t code)
{
    if (w == NULL || w->parent == 0)
        return;
    struct win32_window *p = win_for(w->parent);
    if (p) present_window(p);
    uint64_t id = w->ctrl_id & 0xFFFF;
    serial_write("win32: combobox command id ");
    serial_write_dec(id);
    serial_write(" code ");
    serial_write_dec(code);
    serial_write("\n");
    gui_post_message(w->parent, WM_COMMAND,
                     id | ((uint64_t)code << 16), w->hwnd);
}

static int64_t gui_combo_proc(struct win32_window *w, uint32_t msg,
                              uint64_t wp, uint64_t lp)
{
    struct win32_combo *cb = gui_combo_for(w);
    if (cb == NULL)
        return 0;
    switch (msg) {
    case 0x0143: { /* CB_ADDSTRING */
        if (cb->n >= 32)
            return -1;
        char txt[64];
        if (gui_read_text(lp, gui_wide, txt, sizeof txt, NULL, 0) < 0)
            return -1;
        copy_str(cb->items[cb->n], 64, txt);
        cb->n++;
        serial_write("win32: combobox add hwnd ");
        serial_write_hex(w->hwnd);
        serial_write(" index ");
        serial_write_dec((uint64_t)(cb->n - 1));
        serial_write(" '");
        serial_write(txt);
        serial_write("'\n");
        gui_child_repaint(w);
        return cb->n - 1;
    }
    case 0x0146: /* CB_GETCOUNT */
        return cb->n;
    case 0x0147: /* CB_GETCURSEL */
        return cb->sel;
    case 0x0148: { /* CB_GETLBTEXT */
        int i = (int)wp;
        if (i < 0 || i >= cb->n || lp == 0)
            return -1;
        const char *item = cb->items[i];
        int n = 0;
        while (item[n]) n++;
        if (gui_wide) {
            for (int k = 0; k < n; k++) {
                uint16_t ch = (uint8_t)item[k];
                u_write(lp + (uint64_t)k * 2, &ch, 2);
            }
            uint16_t z = 0;
            u_write(lp + (uint64_t)n * 2, &z, 2);
        } else {
            u_write(lp, item, (uint64_t)n + 1);
        }
        return n;
    }
    case 0x0149: { /* CB_GETLBTEXTLEN */
        int i = (int)wp;
        if (i < 0 || i >= cb->n)
            return -1;
        int n = 0;
        while (cb->items[i][n]) n++;
        return n;
    }
    case 0x014B: /* CB_RESETCONTENT */
        cb->n = 0;
        cb->sel = -1;
        cb->dropped = 0;
        gui_child_repaint(w);
        return 0;
    case 0x014E: { /* CB_SETCURSEL */
        int i = (int32_t)wp;
        if (i == -1) {
            cb->sel = -1;
            gui_child_repaint(w);
            return 0;
        }
        if (i < 0 || i >= cb->n)
            return -1;
        cb->sel = i;
        serial_write("win32: combobox setcursel hwnd ");
        serial_write_hex(w->hwnd);
        serial_write(" sel ");
        serial_write_dec((uint64_t)i);
        serial_write("\n");
        gui_child_repaint(w);
        return i;
    }
    case 0x014F: /* CB_SHOWDROPDOWN */
        cb->dropped = wp != 0;
        gui_child_repaint(w);
        return 0;
    case 0x0157: /* CB_GETDROPPEDSTATE */
        return cb->dropped;
    case WM_LBUTTONDOWN:
        if (!w->enabled)
            return 0;
        cb->dropped = cb->dropped ? 0 : 1;
        serial_write("win32: combobox toggle id ");
        serial_write_dec(w->ctrl_id & 0xFFFF);
        serial_write(" dropped ");
        serial_write_dec((uint64_t)(cb->dropped ? 1 : 0));
        serial_write("\n");
        gui_child_repaint(w);
        return 0;
    case WM_KEYDOWN: {
        int vk = (int)wp;
        if (!w->enabled)
            return 0;
        if (vk == 0x28 || vk == 0x26) {
            if (cb->n > 0) {
                int idx = cb->sel;
                if (idx < 0)
                    idx = vk == 0x28 ? 0 : cb->n - 1;
                else
                    idx += vk == 0x28 ? 1 : -1;
                if (idx < 0) idx = 0;
                if (idx >= cb->n) idx = cb->n - 1;
                if (idx != cb->sel) {
                    cb->sel = idx;
                    gui_combo_notify(w, 1);
                }
            }
            return 0;
        }
        if (vk == 0x0D || vk == 0x20) {
            cb->dropped = 0;
            if (cb->sel < 0 && cb->n > 0) {
                cb->sel = 0;
                gui_combo_notify(w, 1);
            } else {
                gui_child_repaint(w);
            }
            return 0;
        }
        return 0;
    }
    case WM_PAINT:
    case WM_ERASEBKGND:
        return 1;
    default:
        return 0;
    }
}

static void gui_ctl_activate(struct win32_window *w)
{
    if (w == NULL || !w->enabled || w->parent == 0)
        return;
    uint32_t bs = w->style & 0xFu;
    if (bs == 2 || bs == 3 || bs == 5 || bs == 6) {
        if (bs == 2 || bs == 3)
            w->check = w->check == 1 ? 0 : 1;
        else
            w->check = (w->check + 1) % 3;
    } else if (bs == 4 || bs == 9) {
        w->check = 1;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            struct win32_window *s = &st.wins[i];
            if (s == w || !s->used || !s->is_child || s->parent != w->parent ||
                s->ctrl != 1 || s->hwnd == w->hwnd)
                continue;
            uint32_t sb = s->style & 0xFu;
            if (sb == 4 || sb == 9)
                s->check = 0;
        }
    }
    uint64_t id = w->ctrl_id & 0xFFFF;
    serial_write("win32: button click id ");
    serial_write_dec(id);
    serial_write("\n");
    gui_post_message(w->parent, WM_COMMAND, id, w->hwnd);
    struct win32_window *p = win_for(w->parent);
    if (p) present_window(p);
}

static int gui_combo_drop_click(struct win32_window *top, int cx, int cy)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->parent != top->hwnd ||
            !c->visible || c->ctrl != 9)
            continue;
        struct win32_combo *cb = gui_combo_for(c);
        if (cb == NULL || !cb->dropped || cb->n <= 0)
            continue;
        int top_y = c->y + c->h;
        if (cx >= c->x && cx < c->x + c->w && cy >= top_y &&
            cy < top_y + cb->n * 16) {
            int idx = (cy - top_y) / 16;
            if (idx >= 0 && idx < cb->n) {
                cb->sel = idx;
                cb->dropped = 0;
                serial_write("win32: combobox select id ");
                serial_write_dec(c->ctrl_id & 0xFFFF);
                serial_write(" row ");
                serial_write_dec((uint64_t)idx);
                serial_write("\n");
                gui_combo_notify(c, 1);
            }
            return 1;
        }
    }
    int any = 0;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->parent != top->hwnd ||
            c->ctrl != 9)
            continue;
        struct win32_combo *cb = gui_combo_for(c);
        if (cb != NULL && cb->dropped) {
            cb->dropped = 0;
            any = 1;
        }
    }
    if (any) {
        present_window(top);
        return 1;
    }
    return 0;
}

static int gui_ctl_key(uint32_t vk, int shift, int down)
{
    if (!down)
        return 0;
    struct win32_window *top = NULL;
    if (st.last_win >= 0 && st.last_win < WIN32_MAX_WINDOWS &&
        st.wins[st.last_win].used && !st.wins[st.last_win].is_child)
        top = &st.wins[st.last_win];
    if (top == NULL)
        return 0;
    if (vk == 0x09) { /* Tab : cycle le focus entre les controles actifs */
        struct win32_window *list[WIN32_MAX_WINDOWS];
        int n = 0, cur = -1;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            struct win32_window *c = &st.wins[i];
            if (!c->used || !c->is_child || c->parent != top->hwnd ||
                !c->visible || !c->enabled)
                continue;
            if (c->ctrl != 1 && c->ctrl != 3 && c->ctrl != 9)
                continue;
            if (c->hwnd == st.focus_hwnd)
                cur = n;
            list[n++] = c;
        }
        if (n == 0)
            return 0;
        int next;
        if (cur < 0)
            next = shift ? n - 1 : 0;
        else
            next = shift ? (cur + n - 1) % n : (cur + 1) % n;
        struct win32_window *c = list[next];
        st.focus_hwnd = c->hwnd;
        serial_write("win32: focus hwnd ");
        serial_write_hex(c->hwnd);
        serial_write(" ctrl ");
        serial_write_dec((uint64_t)c->ctrl);
        serial_write(" id ");
        serial_write_dec(c->ctrl_id & 0xFFFF);
        serial_write("\n");
        present_window(top);
        return 1;
    }
    if (vk == 0x20) { /* Espace active le bouton qui a le focus */
        struct win32_window *w = win_for(st.focus_hwnd);
        if (w != NULL && w->is_child && w->ctrl == 1) {
            if (w->enabled)
                gui_ctl_activate(w);
            return 1;
        }
    }
    return 0;
}

static int64_t gui_control_proc(struct win32_window *w, uint32_t msg,
                                uint64_t wp, uint64_t lp)
{
    if (w == NULL) return 0;
    if (w->ctrl == 3) return gui_edit_proc(w, msg, wp, lp);
    if (w->ctrl == 4) return gui_tab_proc(w, msg, wp, lp);
    if (w->ctrl == 5) return gui_status_proc(w, msg, wp, lp);
    if (w->ctrl == 7) return gui_lbox_proc(w, msg, wp, lp);
    if (w->ctrl == 8) return gui_lview_proc(w, msg, wp, lp);
    if (w->ctrl == 9) return gui_combo_proc(w, msg, wp, lp);
    if (w->ctrl == 1) { /* BUTTON */
        if (msg == 0x00F1) { /* BM_SETCHECK */
            int stv = (int)(wp & 3);
            uint32_t bs = w->style & 0xFu;
            if (bs == 4 || bs == 9) {
                if (stv) {
                    w->check = 1;
                    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
                        struct win32_window *s = &st.wins[i];
                        if (s == w || !s->used || !s->is_child ||
                            s->parent != w->parent || s->ctrl != 1)
                            continue;
                        uint32_t sb = s->style & 0xFu;
                        if (sb == 4 || sb == 9)
                            s->check = 0;
                    }
                } else {
                    w->check = 0;
                }
            } else {
                w->check = stv;
            }
            serial_write("win32: BM_SETCHECK hwnd ");
            serial_write_hex(w->hwnd);
            serial_write(" state ");
            serial_write_dec((uint64_t)w->check);
            serial_write("\n");
            gui_child_repaint(w);
            return 0;
        }
        if (msg == 0x00F0) /* BM_GETCHECK */
            return w->check & 3;
        if (msg == 0x00F5) { /* BM_CLICK */
            if (!w->enabled)
                return 0;
            gui_ctl_activate(w);
            return 1;
        }
        if (msg == WM_LBUTTONDOWN) {
            if (!w->enabled)
                return 0;
            w->pressed = 1;
            struct win32_window *p = win_for(w->parent);
            if (p) present_window(p);
            return 0;
        }
        if (msg == WM_LBUTTONUP) {
            int was = w->pressed;
            w->pressed = 0;
            struct win32_window *p = win_for(w->parent);
            if (p) present_window(p);
            if (was && w->enabled && w->parent != 0)
                gui_ctl_activate(w);
            return 0;
        }
        if (msg == WM_PAINT || msg == WM_ERASEBKGND) return 1;
        return 0;
    }
    if (msg == WM_PAINT || msg == WM_ERASEBKGND) return 1;
    if (msg == WM_LBUTTONDOWN) {
        if (w->ctrl == 2) return 0;
    }
    return 0;
}

/* --- window creation -------------------------------------------------- */
static int gui_builtin_ctrl(const char *cls)
{
    if (lcase_eq(cls, "button")) return 1;
    if (lcase_eq(cls, "static")) return 2;
    if (lcase_eq(cls, "edit")) return 3;
    if (lcase_eq(cls, "systabcontrol32")) return 4;
    if (lcase_eq(cls, "msctls_statusbar32")) return 5;
    if (lcase_eq(cls, "statusclassname")) return 5;
    if (lcase_eq(cls, "listbox")) return 7;
    if (lcase_eq(cls, "syslistview32")) return 8;
    if (lcase_eq(cls, "combobox")) return 9;
    return 0;
}

static uint64_t gui_create_window(struct syscall_frame *f, uint64_t exstyle,
                                  uint64_t classarg, uint64_t titlearg,
                                  uint32_t style, int x, int y, int64_t w,
                                  int64_t h, uint64_t parent, uint64_t menu,
                                  int wide, int unused, const char *apiname,
                                  int *upcalled)
{
    (void)unused;
    char clsname[64];
    struct win32_class *cl = NULL;
    struct win32_window *par = win_for(parent);
    int ctrl = 0;
    if (classarg != 0 && classarg < 0x10000) {
        cl = class_for(classarg);
        if (cl != NULL) {
            copy_str(clsname, sizeof clsname, cl->name);
            ctrl = gui_builtin_ctrl(clsname);
        }
    } else {
        if (wide) {
            char tmp[256];
            if (u_wstr_ascii(classarg, tmp, sizeof tmp) < 0)
                return 0;
            copy_str(clsname, sizeof clsname, tmp);
        } else {
            if (u_cstr(classarg, clsname, sizeof clsname) < 0)
                return 0;
        }
        ctrl = gui_builtin_ctrl(clsname);
        if (ctrl == 0) {
            for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++)
                if (st.classes[i].used && lcase_eq(st.classes[i].name, clsname))
                    cl = &st.classes[i];
        }
    }
    int is_child = par != NULL;
    if (!is_child && cl == NULL)
        return 0;

    char title[256];
    uint16_t wt[256];
    gui_read_text(titlearg, wide, title, sizeof title, wt, 256);

    if ((int32_t)w == (int32_t)0x80000000u) w = 520;
    else if (w <= 0 || w > WIN32_MAX_W) {
        if (is_child && w == 0) w = 0;
        else w = w > 0 && w <= WIN32_MAX_W ? w : (is_child ? 0 : WIN32_MAX_W);
    }
    if ((int32_t)h == (int32_t)0x80000000u) h = 616;
    else if (h <= 0 || h > WIN32_MAX_H) {
        if (is_child && h == 0) h = 0;
        else h = h > 0 && h <= WIN32_MAX_H ? h : (is_child ? 0 : WIN32_MAX_H);
    }
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used)
            continue;
        struct win32_window *win = &st.wins[i];
        memset(win, 0, sizeof *win);
        win->used = 1;
        win->hwnd = i + 1;
        win->x = x; win->y = y;
        win->w = (int)w; win->h = (int)h;
        win->style = style;
        win->exstyle = exstyle;
        win->slot = -1;
        win->edit = -1;
        win->lb = -1;
        win->lv = -1;
        win->combo = -1;
        win->sb_enabled = 1;
        win->sb_min = 0; win->sb_max = 100; win->sb_page = 10; win->sb_pos = 0;
        win->sb_show = (style & 0x00200000u) != 0;
        win->gdi_brush = 0;
        win->gdi_pen = 0xFFFFFF;
        win->gdi_text = 0xFFFFFF;
        win->gdi_bk = 0;
        win->gdi_bkmode = 2;
        win->enabled = 1;
        copy_str(win->title, sizeof win->title, title);
        memcpy(win->wtext, wt, sizeof wt);

        if (is_child) {
            win->is_child = 1;
            win->parent = parent;
            win->ctrl_id = menu;
            /* user child control: class proc when not a builtin */
            if (ctrl == 0 && cl != NULL) {
                win->proc = cl->proc;
                win->ctrl = 6;
            } else {
                win->ctrl = ctrl;
                win->proc = 0;
            }
            win->visible = (style & 0x10000000u) != 0;
            if (ctrl == 3) {
                for (unsigned e = 0; e < WIN32_MAX_EDITS; e++) {
                    if (!st.edits[e].used) {
                        uint16_t *buf = (uint16_t *)kmalloc(WIN32_EDIT_MAX * 2);
                        if (buf == NULL) break;
                        memset(buf, 0, WIN32_EDIT_MAX * 2);
                        st.edits[e].used = 1;
                        st.edits[e].hwnd = win->hwnd;
                        st.edits[e].text = buf;
                        st.edits[e].cap = WIN32_EDIT_MAX;
                        st.edits[e].limit = WIN32_EDIT_MAX - 1;
                        int n = 0;
                        while (wt[n] && n + 1 < WIN32_EDIT_MAX) {
                            uint16_t ch = wt[n];
                            if (ch == '\n') { buf[n++] = '\r'; if (n + 1 < WIN32_EDIT_MAX) buf[n++] = '\n'; }
                            else buf[n++] = ch;
                        }
                        buf[n] = 0;
                        st.edits[e].len = n;
                        st.edits[e].sel = n;
                        st.edits[e].sel_end = n;
                        win->edit = (int)e;
                        break;
                    }
                }
            }
            if (ctrl == 7) {
                for (unsigned e = 0; e < WIN32_MAX_LBOXES; e++) {
                    if (!st.lboxes[e].used) {
                        memset(&st.lboxes[e], 0, sizeof st.lboxes[e]);
                        st.lboxes[e].used = 1;
                        st.lboxes[e].sel = -1;
                        win->lb = (int)e;
                        break;
                    }
                }
            }
            if (ctrl == 8) {
                for (unsigned e = 0; e < WIN32_MAX_LVIEWS; e++) {
                    if (!st.lviews[e].used) {
                        memset(&st.lviews[e], 0, sizeof st.lviews[e]);
                        st.lviews[e].used = 1;
                        st.lviews[e].sel = -1;
                        win->lv = (int)e;
                        break;
                    }
                }
            }
            if (ctrl == 9) {
                for (unsigned e = 0; e < WIN32_MAX_COMBOS; e++) {
                    if (!st.combos[e].used) {
                        memset(&st.combos[e], 0, sizeof st.combos[e]);
                        st.combos[e].used = 1;
                        st.combos[e].sel = -1;
                        win->combo = (int)e;
                        break;
                    }
                }
            }
            if (par) present_window(par);
            serial_write("win32: child hwnd ");
            serial_write_hex(win->hwnd);
            serial_write(" ctrl ");
            serial_write_dec((uint64_t)win->ctrl);
            serial_write("\n");
            return win->hwnd;
        }

        if (cl == NULL)
            cl = &st.classes[0];
        win->proc = cl->proc;
        uint32_t brush = cl->brush;
        uint32_t bg = 0x0B1220u;
        if ((brush & 0xFF000000u) == 0x01000000u)
            bg = colorref_to_rgb(brush);
        else if (brush >= 1 && brush <= 28)
            bg = win32_syscolor(brush - 1);
        win->bg = bg;
        win->menu = menu;
        win->client_dy = menu != 0 ? 20 : 0;
        if (style & 0x10000000u)
            win->visible = 1;
        win->slot = shell_win32_surface_open(title);
        st.last_win = (int)i;
        st.focus_hwnd = win->hwnd;
        st.interactive = 1;
        st.open_menu = -1;
        st.mouse_valid = 0;
        raster_fill(win, 0, 0, win->w, win->h, win->bg);
        present_window(win);
        while (keyboard_take_raw() >= 0) { }
        serial_write("win32: ");
        serial_write(apiname);
        serial_write(" hwnd ");
        serial_write_hex(win->hwnd);
        serial_write(" ");
        serial_write_dec((uint64_t)win->w);
        serial_write("x");
        serial_write_dec((uint64_t)win->h);
        serial_write(" title '");
        serial_write(title);
        serial_write("'\n");
        if (win->proc != 0) {
            st.cb_ret = win->hwnd;
            if (prepare_upcall(f, win->proc, win->hwnd, WM_CREATE, 0, 0, CB_CREATE)) {
                *upcalled = 1;
            }
        }
        return win->hwnd;
    }
    return 0;
}

/* --- send / post / dispatch / translate ------------------------------- */
static int64_t gui_send_message(struct syscall_frame *f, uint64_t hwnd,
                                uint32_t msg, uint64_t wp, uint64_t lp, int wide,
                                int *upcalled)
{
    struct win32_window *w = win_for(hwnd);
    if (w == NULL) return 0;
    if (msg == WM_SETTEXT) {
        gui_set_window_text(w, lp, wide);
        return 1;
    }
    if (msg == WM_GETTEXT)
        return gui_get_window_text(w, lp, wp, wide);
    if (msg == WM_GETTEXTLENGTH)
        return gui_window_text_length(w);
    if (msg == WM_SETFONT)
        return 0;
    if (w->is_child && w->ctrl != 0) {
        int save = gui_wide;
        gui_wide = wide ? 1 : 0;
        int64_t r = gui_control_proc(w, msg, wp, lp);
        gui_wide = save;
        return r;
    }
    if (w->proc != 0) {
        if (prepare_upcall(f, w->proc, w->hwnd, msg, wp, lp, CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    return gui_def_window_proc(w, msg, wp, lp);
}

static int64_t gui_dispatch_message(struct syscall_frame *f, uint64_t ptr,
                                    int wide, int *upcalled)
{
    uint8_t msg[48];
    if (ptr == 0 || !u_read(ptr, msg, sizeof msg))
        return 0;
    uint64_t hwnd = 0, wparam = 0, lparam = 0;
    uint32_t message = 0;
    memcpy(&hwnd, msg, 8);
    memcpy(&message, msg + 8, 4);
    memcpy(&wparam, msg + 16, 8);
    memcpy(&lparam, msg + 24, 8);
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    if (message == WM_PAINT) {
        serial_write("win32: WM_PAINT hwnd ");
        serial_write_hex(hwnd);
        serial_write("\n");
    }
    if (w->is_child && w->ctrl != 0 && w->proc == 0) {
        int save = gui_wide;
        gui_wide = wide ? 1 : 0;
        int64_t r = gui_control_proc(w, message, wparam, lparam);
        gui_wide = save;
        if (w->ctrl == 0 || r != 0)
            return r;
        return r;
    }
    if (w->proc != 0) {
        if (prepare_upcall(f, w->proc, w->hwnd, message, wparam, lparam, CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
    }
    return gui_def_window_proc(w, message, wparam, lparam);
}

static uint16_t gui_vk_char(uint32_t vk)
{
    int shift = (st.kbd_shift || keyboard_shift_down()) ? 1 : 0;
    if (vk >= 'A' && vk <= 'Z') return (uint16_t)(shift ? vk : vk + 32);
    if (vk >= '0' && vk <= '9') {
        static const char sh[] = ")!@#$%^&*(";
        return (uint16_t)(shift ? sh[vk - '0'] : (char)vk);
    }
    if (vk >= 0x60 && vk <= 0x69) return (uint16_t)('0' + (vk - 0x60));
    switch (vk) {
    case 0x08: return '\b';
    case 0x09: return '\t';
    case 0x0D: return '\r';
    case 0x1B: return 0x1B;
    case 0x20: return ' ';
    case 0x6A: return '*';
    case 0x6B: return '+';
    case 0x6D: return '-';
    case 0x6E: return '.';
    case 0x6F: return '/';
    case 0xBA: return shift ? ':' : ';';
    case 0xBB: return shift ? '+' : '=';
    case 0xBC: return shift ? '<' : ',';
    case 0xBD: return shift ? '_' : '-';
    case 0xBE: return shift ? '>' : '.';
    case 0xBF: return shift ? '?' : '/';
    case 0xC0: return shift ? '~' : '`';
    case 0xDB: return shift ? '{' : '[';
    case 0xDC: return shift ? '|' : '\\';
    case 0xDD: return shift ? '}' : ']';
    case 0xDE: return shift ? '"' : '\'';
    default: return 0;
    }
}

static int gui_translate_message(uint64_t ptr)
{
    uint8_t msg[48];
    if (ptr == 0 || !u_read(ptr, msg, sizeof msg))
        return 0;
    uint64_t hwnd = 0, wparam = 0, lparam = 0;
    uint32_t message = 0;
    memcpy(&hwnd, msg, 8);
    memcpy(&message, msg + 8, 4);
    memcpy(&wparam, msg + 16, 8);
    memcpy(&lparam, msg + 24, 8);
    if (message != WM_KEYDOWN && message != 0x0104)
        return 0;
    int saved_shift = st.kbd_shift;
    if ((lparam >> 29) & 1) st.kbd_shift = 1;
    uint16_t ch = gui_vk_char((uint32_t)wparam);
    st.kbd_shift = saved_shift;
    if (ch == 0)
        return 0;
    if (!gui_post_message(hwnd, WM_CHAR, ch, 1))
        return 0;
    return 1;
}

/* --- mouse pump ------------------------------------------------------- */
static struct win32_window *gui_hit_child(struct win32_window *top, int cx, int cy,
                                          uint64_t *out_hwnd)
{
    for (int i = WIN32_MAX_WINDOWS - 1; i >= 0; i--) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->parent != top->hwnd || !c->visible)
            continue;
        if (cx >= c->x && cx < c->x + c->w && cy >= c->y && cy < c->y + c->h) {
            if (out_hwnd) *out_hwnd = c->hwnd;
            return c;
        }
    }
    if (out_hwnd) *out_hwnd = top->hwnd;
    return top;
}

static void gui_queue_mouse(uint64_t hwnd, uint32_t msg, int x, int y)
{
    if (st.msg_count >= WIN32_MAX_MSGS)
        return;
    struct win32_pmsg *m = &st.msgs[st.msg_count++];
    m->hwnd = hwnd;
    m->msg = msg;
    m->wparam = 0;
    m->lparam = ((uint64_t)(uint16_t)y << 16) | (uint16_t)x;
}

static void gui_menu_click(struct win32_window *top, int x, int y, int pressed)
{
    if (!pressed) return;
    struct win32_menu *bar = gui_menu_for(top->menu);
    if (bar == NULL) return;
    if (y < top->client_dy) {
        gui_menu_layout(top);
        for (int k = 0; k < st.menu_n; k++) {
            if (x >= st.menu_title_x[k] - 2 &&
                x < st.menu_title_x[k] + st.menu_title_w[k] - 2) {
                int idx = st.menu_title_idx[k];
                st.open_menu = (st.open_menu == idx) ? -1 : idx;
                present_window(top);
                return;
            }
        }
        st.open_menu = -1;
        present_window(top);
        return;
    }
    if (st.open_menu >= 0 && st.popup_menu != 0) {
        struct win32_menu *pm = gui_menu_for((uint64_t)(unsigned)st.popup_menu);
        if (pm != NULL && x >= st.popup_x && x < st.popup_x + st.popup_w &&
            y >= st.popup_y && y < st.popup_y + st.popup_h) {
            int iy = st.popup_y + 2;
            for (int i = 0; i < pm->n; i++) {
                struct win32_menu_item *it = &pm->items[i];
                int ih = it->sep ? 6 : 16;
                if (y >= iy && y < iy + ih) {
                    if (!it->sep && it->popup == 0 && it->id != 0) {
                        serial_write("win32: menu command ");
                        serial_write_dec((uint64_t)it->id);
                        serial_write("\n");
                        gui_post_message(top->hwnd, WM_COMMAND,
                                         (uint64_t)(uint32_t)it->id, 0);
                    }
                    break;
                }
                iy += ih;
            }
            st.open_menu = -1;
            present_window(top);
            return;
        }
    }
    st.open_menu = -1;
    present_window(top);
}

static void gui_pump_mouse(void)
{
    if (st.last_win < 0 || st.last_win >= WIN32_MAX_WINDOWS)
        return;
    struct win32_window *top = &st.wins[st.last_win];
    if (!top->used || top->is_child || top->slot < 0)
        return;
    struct wc_pointer_info pi;
    if (desktop_win32_pointer(top->slot, &pi) != 0)
        return;
    int x = pi.x, y = pi.y;
    int left = pi.left ? 1 : 0;
    if (!st.mouse_valid) {
        st.mouse_valid = 1;
        st.mouse_x = x; st.mouse_y = y; st.mouse_left = left;
        st.mouse_rleft = 0;
        return;
    }
    int moved = (x != st.mouse_x || y != st.mouse_y);
    int inside = x >= 0 && y >= 0 && x < top->w && y < top->h;
    int cx = x, cy = y - top->client_dy;
    if (moved && inside) {
        if (top->menu != 0 && (y < top->client_dy || st.open_menu >= 0)) {
            st.mouse_x = x; st.mouse_y = y;
            present_window(top);
        } else {
            uint64_t th = 0;
            struct win32_window *tc = gui_hit_child(top, cx, cy, &th);
            if (tc != top) {
                int lx = cx - tc->x, ly = cy - tc->y;
                if (st.mouse_hover != tc->hwnd) {
                    st.mouse_hover = tc->hwnd;
                    gui_queue_mouse(tc->hwnd, WM_MOUSEMOVE, lx, ly);
                } else if ((x & 3) == 0) {
                    gui_queue_mouse(tc->hwnd, WM_MOUSEMOVE, lx, ly);
                }
            } else {
                st.mouse_hover = top->hwnd;
                gui_queue_mouse(top->hwnd, WM_MOUSEMOVE, cx, cy);
            }
        }
    }
    if (left && !st.mouse_left) {
        if (top->menu != 0 && (y < top->client_dy || st.open_menu >= 0)) {
            gui_menu_click(top, x, y, 1);
        } else if (inside) {
            if (gui_combo_drop_click(top, cx, cy)) {
                st.mouse_x = x; st.mouse_y = y; st.mouse_left = left;
                return;
            }
            uint64_t th = 0;
            struct win32_window *tc = gui_hit_child(top, cx, cy, &th);
            int lx = cx - (tc == top ? 0 : tc->x);
            int ly = cy - (tc == top ? 0 : tc->y);
            st.mouse_down_hwnd = tc->hwnd;
            serial_write("win32: WM_LBUTTONDOWN hwnd ");
            serial_write_hex(tc->hwnd);
            serial_write(" x ");
            serial_write_dec((uint64_t)(uint32_t)lx);
            serial_write(" y ");
            serial_write_dec((uint64_t)(uint32_t)ly);
            serial_write("\n");
            if (tc == top) {
                st.focus_hwnd = top->hwnd;
            } else if (tc->ctrl != 0 && tc->enabled) {
                st.focus_hwnd = tc->hwnd;
            }
            gui_queue_mouse(tc->hwnd, WM_LBUTTONDOWN, lx, ly);
        }
    }
    if (!left && st.mouse_left) {
        if (st.mouse_down_hwnd != 0) {
            struct win32_window *tc = win_for(st.mouse_down_hwnd);
            if (tc != NULL) {
                int lx = cx - (tc == top ? 0 : tc->x);
                int ly = cy - (tc == top ? 0 : tc->y);
                serial_write("win32: WM_LBUTTONUP hwnd ");
                serial_write_hex(tc->hwnd);
                serial_write(" x ");
                serial_write_dec((uint64_t)(uint32_t)lx);
                serial_write(" y ");
                serial_write_dec((uint64_t)(uint32_t)ly);
                serial_write("\n");
                gui_queue_mouse(tc->hwnd, WM_LBUTTONUP, lx, ly);
            }
            st.mouse_down_hwnd = 0;
        }
    }
    st.mouse_x = x; st.mouse_y = y; st.mouse_left = left;
}

/* --- GET / PEEK message ----------------------------------------------- */
static void gui_alt_f4(void)
{
    int sysk;
    while ((sysk = keyboard_take_syskey()) != WC_SYS_NONE) {
        if (sysk == WC_SYS_CLOSE && st.last_win >= 0 &&
            st.last_win < WIN32_MAX_WINDOWS && st.wins[st.last_win].used &&
            st.msg_count < WIN32_MAX_MSGS) {
            struct win32_pmsg *cm = &st.msgs[st.msg_count++];
            cm->hwnd = st.wins[st.last_win].hwnd;
            cm->msg = WM_CLOSE;
            cm->wparam = 0;
            cm->lparam = 0;
            serial_write("win32: WM_CLOSE hwnd ");
            serial_write_hex(cm->hwnd);
            serial_write("\n");
        }
    }
}

static int gui_surface_gone(struct win32_window *w)
{
    if (!w->used || w->is_child || w->slot < 0)
        return 1;
    struct wc_pointer_info pi;
    return desktop_win32_pointer(w->slot, &pi) != 0;
}

static int gui_get_message(struct syscall_frame *f, uint64_t ptr, int wide)
{
    (void)f; (void)wide;
    uint8_t msg[48];
    if (ptr == 0 || !u_ok(ptr, sizeof msg, 1))
        return -1;
    struct win32_pmsg m;
    uint64_t idle_since = timer_ticks();
    for (;;) {
        memset(&m, 0, sizeof m);
        gui_alt_f4();
        win32_pump_keys();
        gui_pump_mouse();
        if (win32_pop_msg(&m, 1)) {
            msg_to_user(msg, &m);
            if (!u_write(ptr, msg, sizeof msg))
                return -1;
            return 1;
        }
        if (st.quit_posted)
            break;
        if (st.interactive && st.last_win >= 0 &&
            st.wins[st.last_win].used && gui_surface_gone(&st.wins[st.last_win])) {
            st.quit_posted = 1;
            break;
        }
        uint64_t t0 = timer_ticks();
        unsigned long fl;
        __asm__ volatile("pushfq; pop %0" : "=r"(fl));
        __asm__ volatile("sti");
        while (timer_ticks() == t0)
            __asm__ volatile("pause");
        if (!(fl & 0x200))
            __asm__ volatile("cli");
        shell_program_pump();
        if (desktop_wants_frame() || shell_program_dirty_any()) {
            desktop_frame();
            shell_program_clear_dirty_all();
        }
        int timers_active = 0;
        for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
            if (st.timers[i].used)
                timers_active = 1;
        /* Legacy apps without timer nor child control (hello_window,
         * hello_dynamic) keep the old contract: one WM_PAINT then WM_QUIT
         * after an idle second. Apps with controls or timers stay alive. */
        int has_children = 0;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
            if (st.wins[i].used && st.wins[i].is_child)
                has_children = 1;
        if (!timers_active && !has_children &&
            timer_ticks() - idle_since >= 100)
            break;
    }
    memset(msg, 0, sizeof msg);
    uint32_t message = WM_QUIT;
    memcpy(msg + 8, &message, 4);
    if (!u_write(ptr, msg, sizeof msg))
        return -1;
    return 0;
}

static int gui_peek_message(struct syscall_frame *f, uint64_t ptr, int remove, int wide)
{
    (void)f; (void)wide;
    uint8_t msg[48];
    struct win32_pmsg m;
    if (ptr == 0)
        return 0;
    gui_alt_f4();
    win32_pump_keys();
    gui_pump_mouse();
    if (!win32_pop_msg(&m, remove ? 1 : 0)) {
        if (!remove)
            return 0;
        uint64_t t0 = timer_ticks();
        unsigned long fl;
        __asm__ volatile("pushfq; pop %0" : "=r"(fl));
        __asm__ volatile("sti");
        while (timer_ticks() == t0)
            __asm__ volatile("pause");
        if (!(fl & 0x200))
            __asm__ volatile("cli");
        win32_pump_desktop();
        win32_pump_keys();
        gui_pump_mouse();
        if (!win32_pop_msg(&m, 1))
            return 0;
    }
    msg_to_user(msg, &m);
    if (!u_write(ptr, msg, sizeof msg))
        return 0;
    return 1;
}

/* --- CallWindowProc / subclassing ------------------------------------- */
static int64_t gui_call_window_proc(struct syscall_frame *f, uint64_t oldproc,
                                    uint64_t hwnd, uint32_t msg, uint64_t wp,
                                    uint64_t lp, int wide, int *upcalled)
{
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    if (oldproc != 0 && oldproc != w->proc) {
        if (prepare_upcall(f, oldproc, hwnd, msg, wp, lp, CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    if (w->is_child && w->ctrl != 0) {
        int save = gui_wide;
        gui_wide = wide ? 1 : 0;
        int64_t r = gui_control_proc(w, msg, wp, lp);
        gui_wide = save;
        return r;
    }
    return gui_def_window_proc(w, msg, wp, lp);
}

static int64_t gui_get_window_long(struct win32_window *w, int idx)
{
    if (w == NULL) return 0;
    switch (idx) {
    case -4: return (int64_t)w->proc;      /* GWLP_WNDPROC */
    case -6: return 0;                     /* GWLP_HINSTANCE */
    case -12: return (int64_t)w->ctrl_id;  /* GWLP_ID */
    case -16: return (int64_t)w->style;    /* GWL_STYLE */
    case -20: return (int64_t)w->exstyle;  /* GWL_EXSTYLE */
    case -21: return (int64_t)w->userdata; /* GWLP_USERDATA */
    case -8: return (int64_t)w->parent;    /* GWLP_HWNDPARENT */
    default: return 0;
    }
}

static int64_t gui_set_window_long(struct win32_window *w, int idx, uint64_t val)
{
    if (w == NULL) return 0;
    switch (idx) {
    case -4: {
        uint64_t old = w->proc;
        w->proc = val;
        return (int64_t)old;
    }
    case -12: {
        uint64_t old = w->ctrl_id;
        w->ctrl_id = val;
        return (int64_t)old;
    }
    case -16: w->style = (uint32_t)val; return 0;
    case -20: w->exstyle = (uint32_t)val; return 0;
    case -21: {
        uint64_t old = w->userdata;
        w->userdata = val;
        return (int64_t)old;
    }
    default: return 0;
    }
}

/* --- register W classes ----------------------------------------------- */
static int64_t gui_register_class(uint64_t ptr, int wide, int ex, const char *tag)
{
    uint8_t wc[80];
    if (ptr == 0 || !u_read(ptr, wc, ex ? 80 : 72))
        return 0;
    uint64_t proc = 0;
    uint32_t brush = 0;
    uint64_t nameptr = 0;
    memcpy(&proc, wc + 8, 8);
    memcpy(&brush, wc + 48, 4);
    memcpy(&nameptr, wc + 64, 8);
    char name[64];
    if (wide) {
        if (u_wstr_ascii(nameptr, name, sizeof name) < 0)
            return 0;
    } else {
        if (u_cstr(nameptr, name, sizeof name) < 0)
            return 0;
    }
    for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++) {
        if (!st.classes[i].used) {
            st.classes[i].used = 1;
            st.classes[i].proc = proc;
            st.classes[i].brush = brush;
            st.classes[i].is_wide = wide;
            copy_str(st.classes[i].name, sizeof st.classes[i].name, name);
            serial_write("win32: ");
            serial_write(tag);
            serial_write(" ");
            serial_write(name);
            serial_write("\n");
            return 0xC001 + (int64_t)i;
        }
    }
    return 0;
}

/* --- combobox/listbox minimal ----------------------------------------- */
static void gui_shortcut_defaults(void)
{
    if (st.open_menu == 0 && st.menu_n == 0) st.open_menu = -1;
}

/* --- waveOut -> audio_queue_pcm16 ------------------------------------- */
struct gui_wave_hdr {
    uint64_t data, buffer_length, bytes_recorded;
    uint64_t user;
    uint32_t flags, loops;
    uint64_t reserved;
};
static int gui_wave_rate = 22050;

/* --- main dispatcher for APIs 515..730 -------------------------------- */

/* ---- real in-kernel Win32 registry (lot 0.1.801) ------------------------- */
#define W32_REG_MAX_KEYS 64
#define W32_REG_MAX_VALS 24
#define W32_REG_VAL_MAX  256
#define W32_REG_KEY_BASE 0x7000

struct w32_reg_value {
    int used;
    char name[64];
    uint32_t type;
    uint32_t size;
    uint8_t data[W32_REG_VAL_MAX];
};

struct w32_reg_key {
    int used;
    char path[192];
    struct w32_reg_value vals[W32_REG_MAX_VALS];
};

static struct w32_reg_key w32_reg[W32_REG_MAX_KEYS];

static unsigned w32_reg_len(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static void w32_reg_copy(char *dst, unsigned cap, const char *src)
{
    unsigned i = 0;
    if (cap == 0) return;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static const char *w32_reg_root_name(uint64_t h)
{
    /* HKEY_* constants are sign-extended from 32 bits on amd64. */
    uint32_t hv = (uint32_t)h;
    switch (hv) {
    case 0x80000000u: return "HKEY_CLASSES_ROOT";
    case 0x80000001u: return "HKEY_CURRENT_USER";
    case 0x80000002u: return "HKEY_LOCAL_MACHINE";
    case 0x80000003u: return "HKEY_USERS";
    default: return NULL;
    }
}

static int w32_reg_key_index(uint64_t h)
{
    if (h >= W32_REG_KEY_BASE && h < W32_REG_KEY_BASE + W32_REG_MAX_KEYS) {
        int i = (int)(h - W32_REG_KEY_BASE);
        if (w32_reg[i].used) return i;
    }
    return -1;
}

static int w32_reg_find(const char *path)
{
    for (int i = 0; i < W32_REG_MAX_KEYS; i++)
        if (w32_reg[i].used && lcase_eq(w32_reg[i].path, path))
            return i;
    return -1;
}

static int w32_reg_ensure(const char *path, int *created)
{
    int i = w32_reg_find(path);
    if (i >= 0) { if (created) *created = 0; return i; }
    for (i = 0; i < W32_REG_MAX_KEYS; i++) {
        if (!w32_reg[i].used) {
            memset(&w32_reg[i], 0, sizeof w32_reg[i]);
            w32_reg[i].used = 1;
            w32_reg_copy(w32_reg[i].path, sizeof w32_reg[i].path, path);
            if (created) *created = 1;
            return i;
        }
    }
    return -1;
}

static int w32_reg_resolve(uint64_t h, uint64_t subkey, int wide,
                           char *out, unsigned cap)
{
    char base[192];
    const char *root = w32_reg_root_name(h);
    if (root != NULL) {
        w32_reg_copy(base, sizeof base, root);
        w32_reg_ensure(base, NULL);
    } else {
        int i = w32_reg_key_index(h);
        if (i < 0) return -1;
        w32_reg_copy(base, sizeof base, w32_reg[i].path);
    }
    char sub[160];
    sub[0] = 0;
    if (subkey != 0) {
        if (wide) {
            if (u_wstr_ascii(subkey, sub, sizeof sub) < 0) return -1;
        } else {
            if (u_cstr(subkey, sub, sizeof sub) < 0) return -1;
        }
    }
    unsigned bl = w32_reg_len(base), sl = 0;
    while (sub[sl] == '\\' || sub[sl] == '/') sl++;
    if (sub[sl] == 0) {
        if (bl + 1 > cap) return -1;
        w32_reg_copy(out, cap, base);
        return 0;
    }
    if (bl + 1 + w32_reg_len(sub + sl) + 1 > cap) return -1;
    w32_reg_copy(out, cap, base);
    out[bl] = '\\';
    w32_reg_copy(out + bl + 1, cap - bl - 1, sub + sl);
    return 0;
}

static int w32_reg_val_find(int ki, const char *name)
{
    for (int v = 0; v < W32_REG_MAX_VALS; v++)
        if (w32_reg[ki].vals[v].used && lcase_eq(w32_reg[ki].vals[v].name, name))
            return v;
    return -1;
}

/* --- lot 0.1.890 : dialogues modaux, controles et GDI etendus -------- */
static void gui_modal_tick(void)
{
    if (desktop_wants_frame() || shell_program_dirty_any()) {
        desktop_frame();
        shell_program_clear_dirty_all();
    }
    uint64_t t0 = timer_ticks();
    unsigned long fl;
    __asm__ volatile("pushfq; pop %0" : "=r"(fl));
    __asm__ volatile("sti");
    while (timer_ticks() == t0)
        __asm__ volatile("pause");
    if (!(fl & 0x200))
        __asm__ volatile("cli");
}

static int gui_modal_key(int *out_vk, int *out_ch)
{
    int ev;
    while ((ev = keyboard_take_raw()) >= 0) {
        int down = (ev & 0x100) != 0;
        uint8_t sc = (uint8_t)(ev & 0xFF);
        if (sc == 0x2A || sc == 0x36) {
            st.kbd_shift = down;
            continue;
        }
        if (!down)
            continue;
        uint32_t vk = win32_vk_from_scancode(sc);
        if (vk == 0)
            continue;
        *out_vk = (int)vk;
        *out_ch = (int)gui_vk_char(vk);
        return 1;
    }
    return 0;
}

/* Ouvre une fenetre modale simple (surface bureau, pas de wndproc). */
static int gui_modal_open(const char *title, int w, int h, uint64_t proc)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used)
            continue;
        struct win32_window *win = &st.wins[i];
        memset(win, 0, sizeof *win);
        win->used = 1;
        win->hwnd = i + 1;
        win->proc = proc;
        win->x = 60; win->y = 60;
        win->w = w; win->h = h;
        win->slot = shell_win32_surface_open(title);
        win->bg = 0xF0F0F0;
        win->visible = 1;
        win->enabled = 1;
        win->edit = -1;
        win->lb = -1;
        win->lv = -1;
        win->sb_enabled = 1;
        win->gdi_text = 0x000000;
        win->gdi_bk = 0xFFFFFF;
        copy_str(win->title, sizeof win->title, title);
        st.dlg_prev_last = st.last_win;
        st.last_win = (int)i;
        st.focus_hwnd = win->hwnd;
        st.interactive = 1;
        raster_fill(win, 0, 0, w, h, 0xF0F0F0);
        present_window(win);
        /* Les frappes qui ont lance le programme (ou tape avant l'ouverture)
         * ne doivent pas entrer dans le dialogue modal. */
        while (keyboard_take_raw() >= 0) { }
        return (int)i;
    }
    return -1;
}

static void gui_modal_close(int idx)
{
    if (idx < 0 || idx >= WIN32_MAX_WINDOWS)
        return;
    struct win32_window *w = &st.wins[idx];
    if (!w->used)
        return;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (c->used && c->is_child && c->parent == w->hwnd)
            gui_destroy_window(c);
    }
    if (w->slot >= 0) {
        shell_win32_surface_close(w->slot);
        w->slot = -1;
    }
    w->used = 0;
    st.last_win = st.dlg_prev_last;
    /* Les touches saisies dans le dialogue ne doivent pas rester dans les
     * files clavier du shell apres sa fermeture. */
    while (keyboard_take_raw() >= 0) { }
    while (keyboard_take_char() >= 0) { }
}

/* Dialogue commun Ouvrir/Enregistrer sous : liste le dossier, saisie au
 * clavier (Entree valide, Echap annule), clic sur une entree. */
static int gui_file_dialog(uint64_t ofnptr, int save, int wide)
{
    if (ofnptr == 0)
        return 0;
    uint64_t fptr = 0, dirptr = 0, titleptr = 0;
    uint32_t nmax = 0;
    if (!u_read(ofnptr + 48, &fptr, 8) || !u_read(ofnptr + 56, &nmax, 4) ||
        fptr == 0 || nmax == 0)
        return 0;
    u_read(ofnptr + 80, &dirptr, 8);
    u_read(ofnptr + 88, &titleptr, 8);
    char dir[160], title[64], name[160];
    dir[0] = 0;
    title[0] = 0;
    if (dirptr == 0 || (wide ? u_wstr_ascii(dirptr, dir, sizeof dir)
                             : u_cstr(dirptr, dir, sizeof dir)) < 0)
        dir[0] = 0;
    if (titleptr == 0 || (wide ? u_wstr_ascii(titleptr, title, sizeof title)
                               : u_cstr(titleptr, title, sizeof title)) < 0 ||
        title[0] == 0)
        copy_str(title, sizeof title, save ? "Enregistrer sous" : "Ouvrir");
    if (dir[0] == 0)
        copy_str(dir, sizeof dir, st.cwd[0] ? st.cwd : "/");
    char names[16][64];
    int n = 0;
    for (uint64_t idx = 0; n < 16; idx++) {
        struct wc_dirent de;
        memset(&de, 0, sizeof de);
        if (vfs_readdir(dir, idx, &de) != 0 || de.name[0] == 0)
            break;
        if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
            continue;
        copy_str(names[n], sizeof names[n], de.name);
        n++;
    }
    int idx = gui_modal_open(title, 420, 260, 0);
    if (idx < 0)
        return 0;
    struct win32_window *w = &st.wins[idx];
    name[0] = 0;
    if (wide) {
        uint16_t tmp[160];
        int i = 0;
        for (; i < 159; i++) {
            uint16_t ch = 0;
            if (!u_read(fptr + (uint64_t)i * 2, &ch, 2) || ch == 0)
                break;
            tmp[i] = ch;
        }
        tmp[i] = 0;
        wtext_to_ascii(tmp, name, sizeof name);
    } else {
        u_cstr(fptr, name, sizeof name);
    }
    int namelen = (int)strlen(name);
    int sel = -1, prev_left = 0, done = 0, accepted = 0;
    serial_write("win32: ");
    serial_write(save ? "GetSaveFileName" : "GetOpenFileName");
    serial_write(wide ? "W" : "A");
    serial_write(" open '");
    serial_write(title);
    serial_write("' dir '");
    serial_write(dir);
    serial_write("'\n");
    while (!done) {
        raster_fill(w, 0, 0, w->w, w->h, 0xF0F0F0);
        gui_text_at(w, 10, 8, title, 0x000000, 1, w->w - 10);
        gui_text_at(w, 10, 24, dir, 0x202020, 1, w->w - 10);
        gui_fill(w, 10, 40, w->w - 10, 200, 0xFFFFFF);
        gui_frame(w, 10, 40, w->w - 11, 199, 0x808080);
        for (int i = 0; i < n; i++) {
            int yy = 44 + i * 18;
            if (yy + 18 > 199)
                break;
            if (i == sel)
                gui_fill(w, 11, yy, w->w - 11, yy + 17, 0x3399FF);
            gui_text_at(w, 16, yy + 5, names[i], i == sel ? 0xFFFFFFu : 0x000000u,
                        1, w->w - 16);
        }
        gui_fill(w, 10, 212, w->w - 10, 236, 0xFFFFFF);
        gui_frame(w, 10, 212, w->w - 11, 235, 0x3A7BD5);
        gui_text_at(w, 14, 219, name, 0x000000, 1, w->w - 20);
        gui_text_at(w, 10, 242, "Entree = valider, Echap = annuler", 0x606060,
                    1, w->w - 10);
        present_window(w);
        int vk = 0, ch = 0;
        if (gui_modal_key(&vk, &ch)) {
            if (vk == 0x0D) {
                if (namelen > 0) {
                    done = 1;
                    accepted = 1;
                }
            } else if (vk == 0x1B) {
                done = 1;
            } else if (vk == 0x08) {
                if (namelen > 0)
                    name[--namelen] = '\0';
            } else if (ch >= 0x20 && ch < 0x7F && namelen < 150) {
                name[namelen++] = (char)ch;
                name[namelen] = '\0';
            }
            continue;
        }
        struct wc_pointer_info pi;
        if (desktop_win32_pointer(w->slot, &pi) == 0) {
            if (pi.left && !prev_left) {
                prev_left = 1;
                if (pi.y >= 44 && pi.y < 199 && pi.x >= 10 && pi.x < w->w - 10) {
                    int r = (pi.y - 44) / 18;
                    if (r >= 0 && r < n) {
                        sel = r;
                        copy_str(name, sizeof name, names[r]);
                        namelen = (int)strlen(name);
                    }
                }
            } else if (!pi.left) {
                prev_left = 0;
            }
        } else {
            prev_left = 0;
        }
        gui_modal_tick();
    }
    int ret = 0;
    if (accepted) {
        char full[256];
        if (name[0] == '/' || (name[0] != '\0' && name[1] == ':')) {
            copy_str(full, sizeof full, name);
        } else {
            unsigned o = 0;
            for (unsigned k = 0; dir[k] && o + 80 < sizeof full; k++)
                full[o++] = dir[k];
            if (o == 0 || full[o - 1] != '/')
                full[o++] = '/';
            for (unsigned k = 0; name[k] && o + 80 < sizeof full; k++)
                full[o++] = name[k];
            full[o] = '\0';
        }
        if (wide) {
            uint16_t tmp[256];
            ascii_to_wtext(full, tmp, 256);
            unsigned len = 0;
            while (full[len] && len + 1 < nmax)
                len++;
            for (unsigned i = 0; i < len; i++)
                u_write(fptr + (uint64_t)i * 2, &tmp[i], 2);
            uint16_t z = 0;
            u_write(fptr + (uint64_t)len * 2, &z, 2);
        } else {
            unsigned len = 0;
            while (full[len] && len + 1 < nmax)
                len++;
            u_write(fptr, full, len);
            char z = 0;
            u_write(fptr + len, &z, 1);
        }
        serial_write("win32: ");
        serial_write(save ? "GetSaveFileName" : "GetOpenFileName");
        serial_write(wide ? "W" : "A");
        serial_write(" result '");
        serial_write(full);
        serial_write("'\n");
        ret = 1;
    } else {
        serial_write("win32: ");
        serial_write(save ? "GetSaveFileName" : "GetOpenFileName");
        serial_write(wide ? "W" : "A");
        serial_write(" cancel\n");
    }
    gui_modal_close(idx);
    return ret;
}

static const uint32_t gui_palette[8] = {
    0x000000, 0x800000, 0x008000, 0x000080,
    0xFF0000, 0xFF8000, 0xFFFF00, 0xFFFFFF
};

static int gui_choose_color(uint64_t ccptr, int wide)
{
    if (ccptr == 0)
        return 0;
    int idx = gui_modal_open("Choisir une couleur", 380, 190, 0);
    if (idx < 0)
        return 0;
    struct win32_window *w = &st.wins[idx];
    int sel = 0, done = 0, accepted = 0;
    serial_write("win32: ChooseColor");
    serial_write(wide ? "W" : "A");
    serial_write(" open\n");
    while (!done) {
        raster_fill(w, 0, 0, w->w, w->h, 0xF0F0F0);
        gui_text_at(w, 10, 8, "Choisir une couleur (1-8, Entree)", 0x000000,
                    1, w->w - 10);
        for (int i = 0; i < 8; i++) {
            int bx = 16 + i * 43;
            gui_fill(w, bx, 40, bx + 36, 100, gui_palette[i]);
            gui_frame(w, bx, 40, bx + 36, 100,
                      i == sel ? 0x000000u : 0x808080u);
            if (i == sel) {
                gui_frame(w, bx - 2, 38, bx + 38, 102, 0x3399FF);
            }
            char num[2] = { (char)('1' + i), 0 };
            gui_text_at(w, bx + 12, 112, num, 0x000000, 1, w->w - 10);
        }
        gui_text_at(w, 10, 140, "Entree = valider, Echap = annuler", 0x606060,
                    1, w->w - 10);
        present_window(w);
        int vk = 0, ch = 0;
        if (gui_modal_key(&vk, &ch)) {
            if (vk == 0x0D) {
                done = 1;
                accepted = 1;
            } else if (vk == 0x1B) {
                done = 1;
            } else if (ch >= '1' && ch <= '8') {
                sel = ch - '1';
            }
            continue;
        }
        gui_modal_tick();
    }
    int ret = 0;
    if (accepted) {
        uint32_t rgb = gui_palette[sel];
        uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
        uint32_t cr = r | (g << 8) | (b << 16);
        u_write(ccptr + 24, &cr, 4);
        serial_write("win32: ChooseColor rgb=");
        serial_write_hex(rgb);
        serial_write("\n");
        ret = 1;
    } else {
        serial_write("win32: ChooseColor cancel\n");
    }
    gui_modal_close(idx);
    return ret;
}

static const int gui_font_sizes[8] = { 8, 10, 12, 14, 16, 18, 24, 32 };

static int gui_choose_font(uint64_t cfptr, int wide)
{
    if (cfptr == 0)
        return 0;
    uint64_t lfptr = 0;
    u_read(cfptr + 24, &lfptr, 8);
    int idx = gui_modal_open("Choisir une police", 340, 300, 0);
    if (idx < 0)
        return 0;
    struct win32_window *w = &st.wins[idx];
    int sel = 3, done = 0, accepted = 0;
    serial_write("win32: ChooseFont");
    serial_write(wide ? "W" : "A");
    serial_write(" open\n");
    while (!done) {
        raster_fill(w, 0, 0, w->w, w->h, 0xF0F0F0);
        gui_text_at(w, 10, 8, "Choisir une taille (1-8, Entree)", 0x000000,
                    1, w->w - 10);
        for (int i = 0; i < 8; i++) {
            int yy = 32 + i * 24;
            if (i == sel)
                gui_fill(w, 10, yy, w->w - 10, yy + 22, 0x3399FF);
            char lab[32];
            int p = 0;
            lab[p++] = (char)('1' + i);
            lab[p++] = ' ';
            lab[p++] = '-'; lab[p++] = ' ';
            int v = gui_font_sizes[i];
            if (v >= 10) lab[p++] = (char)('0' + v / 10);
            lab[p++] = (char)('0' + v % 10);
            lab[p++] = ' '; lab[p++] = 'p'; lab[p++] = 't';
            lab[p] = '\0';
            gui_text_at(w, 18, yy + 7, lab, i == sel ? 0xFFFFFFu : 0x000000u,
                        1, w->w - 18);
        }
        present_window(w);
        int vk = 0, ch = 0;
        if (gui_modal_key(&vk, &ch)) {
            if (vk == 0x0D) {
                done = 1;
                accepted = 1;
            } else if (vk == 0x1B) {
                done = 1;
            } else if (vk == 0x28 && sel < 7) {
                sel++;
            } else if (vk == 0x26 && sel > 0) {
                sel--;
            } else if (ch >= '1' && ch <= '8') {
                sel = ch - '1';
            }
            continue;
        }
        gui_modal_tick();
    }
    int ret = 0;
    if (accepted) {
        int32_t h = -gui_font_sizes[sel];
        int32_t pt10 = gui_font_sizes[sel] * 10;
        if (lfptr != 0)
            u_write(lfptr, &h, 4);
        u_write(cfptr + 32, &pt10, 4);
        serial_write("win32: ChooseFont height ");
        serial_write_dec((uint64_t)(uint32_t)(-h));
        serial_write("\n");
        ret = 1;
    } else {
        serial_write("win32: ChooseFont cancel\n");
    }
    gui_modal_close(idx);
    return ret;
}

/* --- DialogBoxIndirectParamA/W : modele DLGTEMPLATE, controles enfants --- */
static int gui_dlg_string(uint64_t *pp, uint64_t end, char *out, unsigned cap)
{
    uint16_t w = 0;
    if (*pp + 2 > end || !u_read(*pp, &w, 2))
        return -1;
    *pp += 2;
    if (w == 0) {
        if (cap) out[0] = '\0';
        return 0;
    }
    if (w == 0xFFFF) {
        uint16_t ord = 0;
        if (*pp + 2 > end || !u_read(*pp, &ord, 2))
            return -1;
        *pp += 2;
        if (cap) out[0] = '\0';
        return (int)ord;
    }
    unsigned o = 0;
    for (;;) {
        if (w == 0)
            break;
        if (cap && o + 1 < cap)
            out[o++] = w < 0x80 ? (char)w : '?';
        if (*pp + 2 > end || !u_read(*pp, &w, 2)) {
            if (cap) out[o < cap ? o : cap - 1] = '\0';
            return -2;
        }
        *pp += 2;
    }
    if (cap) out[o < cap ? o : cap - 1] = '\0';
    return 0;
}

static uint64_t gui_dialog_add_child(struct win32_window *dlg, int ctrl,
                                     int id, int x, int y, int w, int h,
                                     const char *text, uint32_t style)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used)
            continue;
        struct win32_window *win = &st.wins[i];
        memset(win, 0, sizeof *win);
        win->used = 1;
        win->hwnd = i + 1;
        win->is_child = 1;
        win->parent = dlg->hwnd;
        win->ctrl_id = (uint64_t)id;
        win->ctrl = ctrl;
        win->proc = 0;
        win->style = style;
        win->x = x; win->y = y;
        win->w = w; win->h = h;
        win->visible = 1;
        win->enabled = 1;
        win->edit = -1;
        win->lb = -1;
        win->lv = -1;
        win->sb_enabled = 1;
        win->gdi_text = 0x000000;
        ascii_to_wtext(text, win->wtext, 256);
        copy_str(win->title, sizeof win->title, text);
        if (ctrl == 3) {
            for (unsigned e = 0; e < WIN32_MAX_EDITS; e++) {
                if (!st.edits[e].used) {
                    uint16_t *buf = (uint16_t *)kmalloc(WIN32_EDIT_MAX * 2);
                    if (buf == NULL)
                        break;
                    memset(buf, 0, WIN32_EDIT_MAX * 2);
                    st.edits[e].used = 1;
                    st.edits[e].hwnd = win->hwnd;
                    st.edits[e].text = buf;
                    st.edits[e].cap = WIN32_EDIT_MAX;
                    st.edits[e].limit = WIN32_EDIT_MAX - 1;
                    ascii_to_wtext(text, buf, WIN32_EDIT_MAX);
                    int len = 0;
                    while (buf[len])
                        len++;
                    st.edits[e].len = len;
                    st.edits[e].sel = len;
                    st.edits[e].sel_end = len;
                    win->edit = (int)e;
                    break;
                }
            }
        }
        serial_write("win32: dialog control id ");
        serial_write_dec((uint64_t)id);
        serial_write(" ctrl ");
        serial_write_dec((uint64_t)ctrl);
        serial_write(" hwnd ");
        serial_write_hex(win->hwnd);
        serial_write(" text '");
        serial_write(text);
        serial_write("'\n");
        return win->hwnd;
    }
    return 0;
}

static int64_t gui_dialog_begin(struct syscall_frame *f, uint64_t tmpl,
                                uint64_t dlgproc, uint64_t initparam,
                                int *upcalled)
{
    if (tmpl == 0 || dlgproc == 0)
        return 0;
    uint64_t end = tmpl + 2048;
    uint16_t hdr[9];
    if (!u_read(tmpl, hdr, sizeof hdr))
        return 0;
    uint32_t style = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 16);
    uint16_t cdit = hdr[4];
    int16_t dcx = (int16_t)hdr[7], dcy = (int16_t)hdr[8];
    uint64_t p = tmpl + 18;
    char tmp[128];
    gui_dlg_string(&p, end, tmp, sizeof tmp);       /* menu */
    gui_dlg_string(&p, end, tmp, sizeof tmp);       /* classe */
    char title[64];
    gui_dlg_string(&p, end, title, sizeof title);
    int ww = dcx * 2;
    int hh = dcy * 2;
    if (ww < 200) ww = 320;
    if (ww > 800) ww = 800;
    if (hh < 100) hh = 180;
    if (hh > WIN32_MAX_H) hh = WIN32_MAX_H;
    int idx = gui_modal_open(title, ww, hh, dlgproc);
    if (idx < 0)
        return 0;
    struct win32_window *dlg = &st.wins[idx];
    dlg->style = style;
    st.dlg_hwnd = (int)dlg->hwnd;
    st.dlg_done = 0;
    st.dlg_result = 0;
    serial_write("win32: DialogBoxIndirectParam hwnd ");
    serial_write_hex(dlg->hwnd);
    serial_write(" title '");
    serial_write(title);
    serial_write("' items ");
    serial_write_dec((uint64_t)cdit);
    serial_write("\n");
    for (uint16_t it = 0; it < cdit && p + 18 <= end; it++) {
        p = (p + 3) & ~3ULL;
        uint16_t ih[9];
        if (!u_read(p, ih, sizeof ih))
            break;
        uint32_t istyle = (uint32_t)ih[0] | ((uint32_t)ih[1] << 16);
        int16_t ix = (int16_t)ih[4], iy = (int16_t)ih[5];
        int16_t icx = (int16_t)ih[6], icy = (int16_t)ih[7];
        int id = (int)ih[8];
        p += 18;
        char cls[32];
        cls[0] = '\0';
        uint64_t cp = p;
        uint16_t cw = 0;
        if (!u_read(cp, &cw, 2)) break;
        int ctrl = 2;
        if (cw == 0xFFFF) {
            uint16_t ord = 0;
            u_read(cp + 2, &ord, 2);
            p = cp + 4;
            unsigned low = ord & 0xFF;
            if (low == 0x80) ctrl = 1;
            else if (low == 0x81) ctrl = 3;
            else if (low == 0x82) ctrl = 2;
            else if (low == 0x83) ctrl = 7;
        } else {
            gui_dlg_string(&p, end, cls, sizeof cls);
            if (lcase_eq(cls, "button")) ctrl = 1;
            else if (lcase_eq(cls, "edit")) ctrl = 3;
            else if (lcase_eq(cls, "listbox")) ctrl = 7;
            else ctrl = 2;
        }
        char text[128];
        gui_dlg_string(&p, end, text, sizeof text);
        uint16_t extra = 0;
        if (p + 2 <= end)
            u_read(p, &extra, 2);
        p += 2 + (uint64_t)extra;
        int cw_px = icx * 2;
        int ch_px = icy * 2;
        if (cw_px < 16) cw_px = 16;
        if (ch_px < 12) ch_px = 12;
        gui_dialog_add_child(dlg, ctrl, id, ix * 2 + 8, iy * 2 + 8,
                             cw_px, ch_px, text, istyle);
    }
    present_window(dlg);
    if (!prepare_upcall(f, dlgproc, dlg->hwnd, 0x0110, 0, initparam, CB_DIALOG)) {
        gui_modal_close(idx);
        st.dlg_hwnd = 0;
        return 0;
    }
    *upcalled = 1;
    return 0;
}

static void gui_dialog_cleanup(void)
{
    struct win32_window *dlg = win_for((uint64_t)st.dlg_hwnd);
    if (dlg != NULL) {
        int idx = (int)(dlg - st.wins);
        gui_modal_close(idx);
    }
    st.dlg_hwnd = 0;
    st.dlg_done = 0;
}

/* Pompe de messages du dialogue modal: clavier/souris puis file de messages.
 * Rend 1 quand un upcall vers la procedure de dialogue est prepare dans nf. */
static int gui_dialog_step(struct syscall_frame *nf)
{
    win32_pump_keys();
    gui_pump_mouse();
    for (unsigned guard = 0; guard < 32; guard++) {
        struct win32_pmsg m;
        if (!win32_pop_msg(&m, 1))
            return 0;
        if (m.msg == WM_PAINT || m.msg == WM_ERASEBKGND || m.msg == WM_QUIT)
            continue;
        struct win32_window *tw = win_for(m.hwnd);
        if (tw == NULL)
            continue;
        if (tw->is_child && tw->ctrl != 0) {
            int save = gui_wide;
            gui_wide = 1;
            gui_control_proc(tw, m.msg, m.wparam, m.lparam);
            gui_wide = save;
            if (st.dlg_done)
                return 0;
            continue;
        }
        if (m.msg == WM_CLOSE) {
            st.dlg_done = 1;
            st.dlg_result = 2;
            return 0;
        }
        if (m.msg == WM_COMMAND) {
            int id = (int)(m.wparam & 0xFFFF);
            if (id == 1) { st.dlg_done = 1; st.dlg_result = 1; return 0; }
            if (id == 2) { st.dlg_done = 1; st.dlg_result = 2; return 0; }
        }
        if (m.msg == WM_KEYDOWN) {
            if (m.wparam == 0x0D) { st.dlg_done = 1; st.dlg_result = 1; return 0; }
            if (m.wparam == 0x1B) { st.dlg_done = 1; st.dlg_result = 2; return 0; }
        }
        if (tw->proc != 0 &&
            prepare_upcall(nf, tw->proc, m.hwnd, m.msg, m.wparam, m.lparam,
                           CB_DIALOG))
            return 1;
    }
    return 0;
}

/* --- GDI etendu 0.1.890 : copie/etirement/fusion entre DC reels --------- */
static int gui_gdi_blit(uint64_t dst_dc, int xd, int yd, int dw, int dh,
                        uint64_t src_dc, int xs, int ys, int sw, int sh,
                        int mode, uint32_t alpha, uint32_t transp, uint32_t rop)
{
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
        return 0;
    struct gdi_t ts, td;
    if (!gdi_begin_dc(src_dc, &ts) || !gdi_begin_dc(dst_dc, &td))
        return 0;
    int same = (src_dc == dst_dc);
    uint32_t *tmp = NULL;
    if (same) {
        tmp = (uint32_t *)kmalloc((size_t)dw * (size_t)dh * 4);
        if (tmp == NULL)
            return 0;
    }
    for (int y = 0; y < dh; y++) {
        int sy = ys + (int)((long long)y * sh / dh);
        if (sy < 0) sy = 0;
        if (sy >= ts.hpx) sy = ts.hpx - 1;
        for (int x = 0; x < dw; x++) {
            int sx = xs + (int)((long long)x * sw / dw);
            if (sx < 0) sx = 0;
            if (sx >= ts.wpx) sx = ts.wpx - 1;
            uint32_t sp = gt_get(&ts, sx, sy) & 0xFFFFFFu;
            if (mode == 3 && (sp & 0xFFFFFFu) == (transp & 0xFFFFFFu))
                continue;
            if (mode == 1 || mode == 3) {
                if (rop == 0x00330008u) /* NOTSRCCOPY */
                    sp = (~sp) & 0xFFFFFFu;
                else if (rop == 0x42u) /* BLACKNESS */
                    sp = 0;
                else if (rop == 0xFF0062u) /* WHITENESS */
                    sp = 0xFFFFFFu;
            }
            uint32_t out = sp;
            if (mode == 2 && alpha > 0 && alpha < 255) {
                uint32_t dp = same ? 0 : (gt_get(&td, xd + x, yd + y) & 0xFFFFFFu);
                uint32_t sr = (sp >> 16) & 0xFF, sg = (sp >> 8) & 0xFF, sb = sp & 0xFF;
                uint32_t dr = (dp >> 16) & 0xFF, dg = (dp >> 8) & 0xFF, db = dp & 0xFF;
                uint32_t orr = (dr * (255 - alpha) + sr * alpha) / 255;
                uint32_t og = (dg * (255 - alpha) + sg * alpha) / 255;
                uint32_t ob = (db * (255 - alpha) + sb * alpha) / 255;
                out = (orr << 16) | (og << 8) | ob;
            }
            if (same)
                tmp[y * dw + x] = out;
            else
                gt_px(&td, xd + x, yd + y, out);
        }
    }
    if (same) {
        for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw; x++)
                gt_px(&td, xd + x, yd + y, tmp[y * dw + x]);
        kfree(tmp);
    }
    return 1;
}

static int64_t win32_gui_call(struct syscall_frame *f, unsigned id,
                              uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                              int *upcalled)
{
    gui_shortcut_defaults();
    switch (id) {
    case WIN32_API_RegisterClassW:
        return gui_register_class(a1, 1, 0, "RegisterClassW");
    case WIN32_API_RegisterClassExW:
        return gui_register_class(a1, 1, 1, "RegisterClassExW");
    case WIN32_API_CreateWindowExW:
        return gui_create_window(f, a1, a2, a3, (uint32_t)a4,
                                 (int32_t)arg_on_stack(f, 5),
                                 (int32_t)arg_on_stack(f, 6),
                                 (int32_t)arg_on_stack(f, 7),
                                 (int32_t)arg_on_stack(f, 8),
                                 arg_on_stack(f, 9), arg_on_stack(f, 10),
                                 1, 0, "CreateWindowExW", upcalled);
    case WIN32_API_DefWindowProcW:
        return gui_def_window_proc(win_for(a1), (uint32_t)a2, a3, a4);
    case WIN32_API_GetMessageW:
        return gui_get_message(f, a1, 1);
    case WIN32_API_PeekMessageW:
        return gui_peek_message(f, a1, (int)arg_on_stack(f, 5) == 1, 1);
    case WIN32_API_DispatchMessageW:
        return gui_dispatch_message(f, a1, 1, upcalled);
    case WIN32_API_PostMessageW:
        return gui_post_message(a1, (uint32_t)a2, a3, a4);
    case WIN32_API_SendMessageW:
        return gui_send_message(f, a1, (uint32_t)a2, a3, a4, 1, upcalled);
    case WIN32_API_LoadCursorW:
    case WIN32_API_LoadIconW:
    case WIN32_API_LoadImageW:
        return 1;
    case WIN32_API_SetWindowTextW:
        gui_set_window_text(win_for(a1), a2, 1);
        return 1;
    case WIN32_API_GetWindowTextW: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        return gui_get_window_text(w, a2, a3, 1);
    }
    case WIN32_API_GetWindowTextLengthW:
        return gui_window_text_length(win_for(a1));
    case WIN32_API_GetWindowTextLengthA:
        return gui_window_text_length(win_for(a1));
    case WIN32_API_GetWindowLongW:
    case WIN32_API_GetWindowLongPtrW:
    case WIN32_API_GetWindowLongA:
    case WIN32_API_GetWindowLongPtrA:
        return gui_get_window_long(win_for(a1), (int)(int32_t)a2);
    case WIN32_API_SetWindowLongW:
    case WIN32_API_SetWindowLongPtrW:
    case WIN32_API_SetWindowLongA:
    case WIN32_API_SetWindowLongPtrA:
        return gui_set_window_long(win_for(a1), (int)(int32_t)a2, a3);
    case WIN32_API_CallWindowProcW:
        return gui_call_window_proc(f, a1, a2, (uint32_t)a3, a4,
                                    arg_on_stack(f, 5), 1, upcalled);
    case WIN32_API_CallWindowProcA:
        return gui_call_window_proc(f, a1, a2, (uint32_t)a3, a4,
                                    arg_on_stack(f, 5), 0, upcalled);
    case WIN32_API_FindWindowW:
    case WIN32_API_FindWindowA: {
        char cls[64] = "", title[64] = "";
        int wide = (id == WIN32_API_FindWindowW);
        if (a1 != 0) {
            if (wide) u_wstr_ascii(a1, cls, sizeof cls);
            else u_cstr(a1, cls, sizeof cls);
        }
        if (a2 != 0) {
            if (wide) u_wstr_ascii(a2, title, sizeof title);
            else u_cstr(a2, title, sizeof title);
        }
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            struct win32_window *w = &st.wins[i];
            if (!w->used || w->is_child) continue;
            if (cls[0] != '\0') {
                /* match class name of the window if recorded */
                int match = 0;
                for (unsigned k = 0; k < WIN32_MAX_WINDOWS; k++) { (void)k; }
                (void)match;
            }
            if (title[0] == '\0' || lcase_eq(w->title, title))
                return (int64_t)w->hwnd;
        }
        return 0;
    }
    case WIN32_API_GetDlgItem: {
        struct win32_window *p = win_for(a1);
        if (p == NULL) return 0;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
            if (st.wins[i].used && st.wins[i].is_child &&
                st.wins[i].parent == p->hwnd &&
                st.wins[i].ctrl_id == a2)
                return (int64_t)st.wins[i].hwnd;
        return 0;
    }
    case WIN32_API_GetParent: {
        struct win32_window *w = win_for(a1);
        return w ? (int64_t)w->parent : 0;
    }
    case WIN32_API_MessageBoxW: {
        char text[128], caption[64];
        gui_read_text(a2, 1, text, sizeof text, NULL, 0);
        gui_read_text(a3, 1, caption, sizeof caption, NULL, 0);
        serial_write("win32: MessageBoxW '");
        serial_write(text);
        serial_write("' caption '");
        serial_write(caption);
        serial_write("'\n");
        return 1;
    }
    case WIN32_API_DialogBoxIndirectParamW:
    case WIN32_API_DialogBoxIndirectParamA:
        /* modele DLGTEMPLATE en memoire, controles enfants et boucle modale */
        return gui_dialog_begin(f, a2, a4, arg_on_stack(f, 5), upcalled);
    case WIN32_API_DialogBoxParamW:
        return 0;                  /* modele de ressource : encore non traite */
    case WIN32_API_EndDialog: {
        st.dlg_done = 1;
        st.dlg_result = (int64_t)(int32_t)a2;
        serial_write("win32: EndDialog ");
        serial_write_dec((uint64_t)(uint32_t)a2);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_GetDlgItemTextW:
    case WIN32_API_GetDlgItemTextA: {
        int wide = (id == WIN32_API_GetDlgItemTextW);
        struct win32_window *p = win_for(a1);
        if (p == NULL) return 0;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            struct win32_window *c = &st.wins[i];
            if (c->used && c->is_child && c->parent == p->hwnd &&
                c->ctrl_id == a2)
                return gui_get_window_text(c, a3, a4, wide);
        }
        return 0;
    }
    case WIN32_API_SetDlgItemTextW:
    case WIN32_API_SetDlgItemTextA: {
        int wide = (id == WIN32_API_SetDlgItemTextW);
        struct win32_window *p = win_for(a1);
        if (p == NULL) return 0;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            struct win32_window *c = &st.wins[i];
            if (c->used && c->is_child && c->parent == p->hwnd &&
                c->ctrl_id == a2) {
                gui_set_window_text(c, a3, wide);
                return 1;
            }
        }
        return 0;
    }
    case WIN32_API_GetDlgItemInt:
        return 0;
    case WIN32_API_SetDlgItemInt:
        return 1;
    case WIN32_API_CreateAcceleratorTableW:
        return 1;
    case WIN32_API_TranslateAcceleratorW:
        return 0;
    case WIN32_API_GetKeyNameTextW:
        return 0;
    case WIN32_API_MapVirtualKeyW:
        return 0;
    case WIN32_API_RegisterWindowMessageW:
    case WIN32_API_RegisterWindowMessageA:
        return 0xC000;
    case WIN32_API_IsCharAlphaNumericW:
        return (a1 < 128 && ((a1 >= '0' && a1 <= '9') ||
                (a1 >= 'a' && a1 <= 'z') || (a1 >= 'A' && a1 <= 'Z'))) ? 1 : 0;
    case WIN32_API_RegisterHotKey:
    case WIN32_API_UnregisterHotKey:
        return 1;
    case WIN32_API_SetWindowsHookExW:
        return 0x7001;
    case WIN32_API_UnhookWindowsHookEx:
    case WIN32_API_CallNextHookEx:
        return 0;
    case WIN32_API_AttachThreadInput:
        return 1;
    case WIN32_API_GetWindowThreadProcessId:
        if (a2 != 0) {
            uint32_t pid = 0;
            u_write(a2, &pid, 4);
        }
        return 1;
    case WIN32_API_SystemParametersInfoW:
    case WIN32_API_SystemParametersInfoA:
        return 0;
    case WIN32_API_wsprintfW: {
        char out[512];
        unsigned o = 0;
        uint64_t p = a3;
        for (int i = 0; o + 1 < sizeof out; i++) {
            uint16_t ch = 0;
            if (!u_read(a2 + (uint64_t)i * 2, &ch, 2) || ch == 0) break;
            if (ch == '%' && i + 1 < 510) {
                uint16_t nx = 0;
                u_read(a2 + (uint64_t)(i + 1) * 2, &nx, 2);
                if (nx == 's') {
                    char tmp[128];
                    gui_read_text(p, 1, tmp, sizeof tmp, NULL, 0);
                    p += 8;
                    for (unsigned k = 0; tmp[k] && o + 1 < sizeof out; k++)
                        out[o++] = tmp[k];
                    i++;
                    continue;
                }
                if (nx == 'd' || nx == 'u' || nx == 'l') {
                    if (nx == 'l') { uint16_t nx2 = 0; u_read(a2 + (uint64_t)(i + 2) * 2, &nx2, 2); if (nx2 == 'd' || nx2 == 'u') i++; }
                    int64_t v = (int64_t)p;
                    p += 8;
                    char num[24];
                    int neg = v < 0;
                    uint64_t uv = neg ? (uint64_t)(-v) : (uint64_t)v;
                    int n = 0;
                    if (uv == 0) num[n++] = '0';
                    while (uv > 0 && n < 20) { num[n++] = (char)('0' + uv % 10); uv /= 10; }
                    if (neg && o + 1 < sizeof out) out[o++] = '-';
                    while (n > 0 && o + 1 < sizeof out) out[o++] = num[--n];
                    i++;
                    continue;
                }
                if (nx == '%') { out[o++] = '%'; i++; continue; }
            }
            out[o++] = ch < 0x80 ? (char)ch : '?';
        }
        out[o] = '\0';
        uint16_t wout[512];
        ascii_to_wtext(out, wout, 512);
        if (!u_write(a1, wout, (uint64_t)(o + 1) * 2) &&
            !u_write(a1, wout, (uint64_t)o * 2)) {
            /* fall back: nothing */
        }
        return (int64_t)o;
    }
    case WIN32_API_ClientToScreen:
    case WIN32_API_ScreenToClient: {
        struct win32_window *w = win_for(a1);
        int32_t pt[2] = { 0, 0 };
        if (a2 == 0 || !u_read(a2, pt, 8)) return 0;
        if (w != NULL && !w->is_child) {
            pt[0] += w->x;
            pt[1] += w->y + w->client_dy;
        } else if (w != NULL) {
            pt[0] += w->x;
            pt[1] += w->y;
        }
        return u_write(a2, pt, 8);
    }
    case WIN32_API_DrawTextW: {
        char text[512];
        gui_read_text(a2, 1, text, sizeof text, NULL, 0);
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int32_t rc[4] = { 0, 0, 0, 0 };
        if (a4 != 0) u_read(a4, rc, 16);
        uint32_t flags = (uint32_t)arg_on_stack(f, 5);
        int sc = t.font_h >= 16 ? 2 : 1;
        int cw = 8 * sc, lh = 8 * sc;
        int tw = 0;
        for (const char *p = text; *p; p++) tw += cw;
        int x = rc[0], y = rc[1];
        if (flags & 1) x = (rc[0] + rc[2] - tw) / 2;
        if (flags & 2) x = rc[2] - tw;
        if (flags & 4) y = (rc[1] + rc[3] - lh) / 2;
        if (text[0] != '\0')
            gt_text(&t, x, y, text, t.text);
        return lh;
    }
    case WIN32_API_GetTextExtentPoint32W:
    case WIN32_API_GetTextExtentPoint32A: {
        int wide = (id == WIN32_API_GetTextExtentPoint32W);
        char text[256];
        if (wide) gui_read_text(a2, 1, text, sizeof text, NULL, 0);
        else gui_read_text(a2, 0, text, sizeof text, NULL, 0);
        int32_t n = (int32_t)a3;
        if (n < 0) n = (int32_t)strlen(text);
        if (n > (int32_t)strlen(text)) n = (int32_t)strlen(text);
        int32_t sz[2];
        struct gdi_t t;
        int sc = 1;
        if (gdi_begin_dc(a1, &t)) sc = t.font_h >= 16 ? 2 : 1;
        sz[0] = n * 8 * sc;
        sz[1] = 8 * sc;
        return u_write(a4, sz, 8);
    }
    case WIN32_API_GetTextFaceA: {
        int32_t n = (int32_t)a2;
        if (a3 != 0 && n > 8) {
            const char *fname = "Segoe UI";
            u_write(a3, fname, 9);
        }
        return 8;
    }
    case WIN32_API_GetTextMetricsW: {
        if (a2 != 0) {
            uint8_t tm[60];
            memset(tm, 0, sizeof tm);
            int32_t h = 16;
            memcpy(tm, &h, 4);
            u_write(a2, tm, 60);
        }
        return 1;
    }
    case WIN32_API_GetWindowPlacement:
        return 0;
    case WIN32_API_SetWindowPlacement:
        return 1;
    case WIN32_API_IsWindowVisible: {
        struct win32_window *w = win_for(a1);
        return w ? w->visible : 0;
    }
    case WIN32_API_IsIconic:
    case WIN32_API_BringWindowToTop:
        return 1;
    /* --- menus -------------------------------------------------------- */
    case WIN32_API_CreateMenu:
    case WIN32_API_CreatePopupMenu: {
        int i = gui_menu_alloc(id == WIN32_API_CreatePopupMenu);
        return i < 0 ? 0 : (int64_t)(GUI_MENU_BASE | (uint64_t)(i + 1));
    }
    case WIN32_API_AppendMenuW:
    case WIN32_API_AppendMenuA: {
        struct win32_menu *m = gui_menu_for(a1);
        if (m == NULL || m->n >= WIN32_MAX_MENU_ITEMS) return 0;
        struct win32_menu_item *it = &m->items[m->n];
        memset(it, 0, sizeof *it);
        uint32_t flags = (uint32_t)a2;
        if (flags & 0x800u) {
            it->sep = 1;
        } else {
            it->id = (int)(uint32_t)a3;
            if (flags & 0x10u) it->popup = (int)(uint32_t)a3;
            gui_read_text(a4, id == WIN32_API_AppendMenuW, it->label,
                          sizeof it->label, NULL, 0);
        }
        m->n++;
        return 1;
    }
    case WIN32_API_InsertMenuW: {
        struct win32_menu *m = gui_menu_for(a1);
        if (m == NULL) return 0;
        return 1;
    }
    case WIN32_API_ModifyMenuW:
    case WIN32_API_DeleteMenu:
    case WIN32_API_RemoveMenu:
        return 1;
    case WIN32_API_DestroyMenu:
        if ((a1 & 0xFFFF0000ULL) == GUI_MENU_BASE) {
            unsigned idx = (unsigned)(a1 & 0xFFFF);
            if (idx >= 1 && idx <= WIN32_MAX_MENUS)
                st.menus[idx - 1].used = 0;
        }
        return 1;
    case WIN32_API_GetMenu: {
        struct win32_window *w = win_for(a1);
        return w ? (int64_t)w->menu : 0;
    }
    case WIN32_API_GetSubMenu:
    case WIN32_API_CheckMenuItem:
    case WIN32_API_EnableMenuItem:
    case WIN32_API_GetSystemMenu:
        return 0;
    case WIN32_API_TrackPopupMenu:
    case WIN32_API_TrackPopupMenuEx:
        return 0;
    case WIN32_API_SetMenu: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        w->menu = a2;
        w->client_dy = a2 != 0 ? 20 : 0;
        return 1;
    }
    case WIN32_API_DrawMenuBar: {
        struct win32_window *w = win_for(a1);
        if (w) present_window(w);
        return 1;
    }
    case WIN32_API_ExtCreatePen: {
        uint32_t color = 0;
        if (a3 != 0) {
            /* LOGBRUSH: lbStyle (4 bytes), lbColor (4 bytes) */
            u_read(a3 + 4, &color, 4);
        }
        return (int64_t)(0x02000000ULL | (color & 0xFFFFFFULL));
    }
    /* --- common dialogs (0.1.890) ------------------------------------- */
    case WIN32_API_GetOpenFileNameW:
    case WIN32_API_GetOpenFileNameA:
        return gui_file_dialog(a1, 0, id == WIN32_API_GetOpenFileNameW);
    case WIN32_API_GetSaveFileNameW:
    case WIN32_API_GetSaveFileNameA:
        return gui_file_dialog(a1, 1, id == WIN32_API_GetSaveFileNameW);
    case WIN32_API_CommDlgExtendedError:
        return 0;
    case WIN32_API_ChooseColorW:
    case WIN32_API_ChooseColorA:
        return gui_choose_color(a1, id == WIN32_API_ChooseColorW);
    case WIN32_API_ChooseFontW:
    case WIN32_API_ChooseFontA:
        return gui_choose_font(a1, id == WIN32_API_ChooseFontW);
    /* --- barres de defilement (0.1.890) ------------------------------- */
    case WIN32_API_SetScrollInfo: {
        struct win32_window *w = win_for(a1);
        if (w == NULL || a3 == 0) return 0;
        uint32_t si[7];
        if (!u_read(a3, si, sizeof si)) return 0;
        int prev = w->sb_pos;
        if (si[1] & 1) { w->sb_min = (int32_t)si[2]; w->sb_max = (int32_t)si[3]; }
        if (si[1] & 2) w->sb_page = (int32_t)si[4];
        if (si[1] & 4) w->sb_pos = (int32_t)si[5];
        if (w->sb_pos < w->sb_min) w->sb_pos = w->sb_min;
        if (w->sb_max > w->sb_min && w->sb_pos > w->sb_max) w->sb_pos = w->sb_max;
        serial_write("win32: SetScrollInfo hwnd ");
        serial_write_hex(w->hwnd);
        serial_write(" bar ");
        serial_write_dec(a2);
        serial_write(" pos ");
        serial_write_dec((uint64_t)w->sb_pos);
        serial_write(" page ");
        serial_write_dec((uint64_t)w->sb_page);
        serial_write(" range ");
        serial_write_dec((uint64_t)w->sb_min);
        serial_write("..");
        serial_write_dec((uint64_t)w->sb_max);
        serial_write("\n");
        present_window(w);
        return prev;
    }
    case WIN32_API_GetScrollInfo: {
        struct win32_window *w = win_for(a1);
        if (w == NULL || a3 == 0) return 0;
        uint32_t si[7];
        if (!u_read(a3, si, sizeof si)) return 0;
        uint32_t mask = si[1];
        if (mask & 1) { si[2] = (uint32_t)w->sb_min; si[3] = (uint32_t)w->sb_max; }
        if (mask & 2) si[4] = (uint32_t)w->sb_page;
        if (mask & 4) si[5] = (uint32_t)w->sb_pos;
        if (mask & 8) si[6] = (uint32_t)w->sb_pos;
        si[0] = (uint32_t)sizeof si;
        return u_write(a3, si, sizeof si) ? 1 : 0;
    }
    case WIN32_API_SetScrollPos: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        int old = w->sb_pos;
        w->sb_pos = (int32_t)a3;
        serial_write("win32: SetScrollPos ");
        serial_write_dec((uint64_t)(uint32_t)w->sb_pos);
        serial_write("\n");
        if (a4) present_window(w);
        return old;
    }
    case WIN32_API_GetScrollPos: {
        struct win32_window *w = win_for(a1);
        return w ? (int64_t)w->sb_pos : 0;
    }
    case WIN32_API_SetScrollRange: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        w->sb_min = (int32_t)a3;
        w->sb_max = (int32_t)a4;
        return 1;
    }
    case WIN32_API_GetScrollRange: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        int32_t mn = w->sb_min, mx = w->sb_max;
        if (a3) u_write(a3, &mn, 4);
        if (a4) u_write(a4, &mx, 4);
        return 1;
    }
    case WIN32_API_ShowScrollBar: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        w->sb_show = a3 != 0;
        present_window(w);
        return 1;
    }
    case WIN32_API_EnableScrollBar: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        w->sb_enabled = (a3 == 0);
        serial_write("win32: EnableScrollBar flags ");
        serial_write_dec(a3);
        serial_write("\n");
        present_window(w);
        return 1;
    }
    /* --- GDI ---------------------------------------------------------- */
    case WIN32_API_CreateFontW:
    case WIN32_API_CreateFontIndirectW:
    case WIN32_API_CreateFontIndirectA: {
        int h = 12;
        if (id == WIN32_API_CreateFontW)
            h = (int)(int32_t)a1;
        else if (a1 != 0) {
            int32_t hh = 0;
            u_read(a1, &hh, 4);
            h = hh;
        }
        if (h < 0) h = -h;
        if (h > 255) h = 255;
        return (int64_t)(0x04000000ULL | ((uint64_t)(unsigned)h << 8));
    }
    case WIN32_API_GetCurrentObject: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        if ((uint32_t)a2 == 13) return (int64_t)(0x04000000ULL | ((uint64_t)(unsigned)t.font_h << 8));
        if ((uint32_t)a2 == 6) return (int64_t)(0x02000000ULL | t.pen);
        if ((uint32_t)a2 == 7) return (int64_t)(0x01000000ULL | t.brush);
        return 0;
    }
    case WIN32_API_GetObjectW:
    case WIN32_API_GetObjectA: {
        if (a3 != 0 && (int)a2 > 0) {
            uint8_t z[64];
            int n = (int)a2 < 64 ? (int)a2 : 64;
            memset(z, 0, sizeof z);
            int32_t hh = 14;
            if (n >= 4) memcpy(z, &hh, 4);
            u_write(a3, z, (uint64_t)n);
        }
        return (int)(a2) < 64 ? (int)(a2) : 64;
    }
    case WIN32_API_GetDIBits:
        return 0;
    case WIN32_API_StretchBlt: {
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        uint64_t src = arg_on_stack(f, 6);
        int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
        int ws = (int32_t)arg_on_stack(f, 9), hs = (int32_t)arg_on_stack(f, 10);
        uint32_t rop = (uint32_t)arg_on_stack(f, 11);
        int ok = gui_gdi_blit(a1, xd, yd, wd, hd, src, xs, ys, ws, hs,
                              1, 0, 0, rop);
        serial_write("win32: StretchBlt ");
        serial_write_dec((uint64_t)ws);
        serial_write("x");
        serial_write_dec((uint64_t)hs);
        serial_write(" -> ");
        serial_write_dec((uint64_t)wd);
        serial_write("x");
        serial_write_dec((uint64_t)hd);
        serial_write("\n");
        struct win32_window *dw = win_for_dc(a1);
        if (dw && dw->slot >= 0) present_window(dw);
        return ok;
    }
    case WIN32_API_AlphaBlend: {
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        uint64_t src = arg_on_stack(f, 6);
        int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
        int ws = (int32_t)arg_on_stack(f, 9), hs = (int32_t)arg_on_stack(f, 10);
        uint32_t blend = (uint32_t)arg_on_stack(f, 11);
        uint32_t alpha = (blend >> 16) & 0xFF;
        int ok = gui_gdi_blit(a1, xd, yd, wd, hd, src, xs, ys, ws, hs,
                              2, alpha, 0, 0x00CC0020u);
        serial_write("win32: AlphaBlend alpha ");
        serial_write_dec(alpha);
        serial_write("\n");
        struct win32_window *dw = win_for_dc(a1);
        if (dw && dw->slot >= 0) present_window(dw);
        return ok;
    }
    case WIN32_API_TransparentBlt: {
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        uint64_t src = arg_on_stack(f, 6);
        int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
        int ws = (int32_t)arg_on_stack(f, 9), hs = (int32_t)arg_on_stack(f, 10);
        uint32_t key = colorref_to_rgb(arg_on_stack(f, 11));
        int ok = gui_gdi_blit(a1, xd, yd, wd, hd, src, xs, ys, ws, hs,
                              3, 0, key, 0x00CC0020u);
        serial_write("win32: TransparentBlt key ");
        serial_write_hex(key);
        serial_write("\n");
        struct win32_window *dw = win_for_dc(a1);
        if (dw && dw->slot >= 0) present_window(dw);
        return ok;
    }
    case WIN32_API_SetStretchBltMode:
    case WIN32_API_SetBrushOrgEx:
    case WIN32_API_SetGraphicsMode:
    case WIN32_API_SetPolyFillMode:
    case WIN32_API_SetTextAlign:
        return 1;
    case WIN32_API_SaveDC: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            if (md->nsave >= 4) return 0;
            int k = md->nsave++;
            md->sv_brush[k] = md->brush; md->sv_pen[k] = md->pen;
            md->sv_text[k] = md->text; md->sv_bk[k] = md->bk;
            md->sv_bkmode[k] = md->bkmode; md->sv_font_h[k] = md->font_h;
            md->sv_dib[k] = md->dib;
            serial_write("win32: SaveDC memdc level ");
            serial_write_dec((uint64_t)md->nsave);
            serial_write("\n");
            return 1;
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        w->sv_brush = w->gdi_brush; w->sv_pen = w->gdi_pen;
        w->sv_text = w->gdi_text; w->sv_bk = w->gdi_bk;
        w->sv_bkmode = w->gdi_bkmode; w->sv_font_h = w->gdi_font_h;
        w->sv_n = 1;
        return 1;
    }
    case WIN32_API_RestoreDC: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            if (md->nsave <= 0) return 0;
            int k = md->nsave - 1;
            md->brush = md->sv_brush[k]; md->pen = md->sv_pen[k];
            md->text = md->sv_text[k]; md->bk = md->sv_bk[k];
            md->bkmode = md->sv_bkmode[k]; md->font_h = md->sv_font_h[k];
            md->dib = md->sv_dib[k];
            md->nsave = k;
            serial_write("win32: RestoreDC memdc level ");
            serial_write_dec((uint64_t)md->nsave);
            serial_write("\n");
            return 1;
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL || !w->sv_n) return 0;
        w->gdi_brush = w->sv_brush; w->gdi_pen = w->sv_pen;
        w->gdi_text = w->sv_text; w->gdi_bk = w->sv_bk;
        w->gdi_bkmode = w->sv_bkmode; w->gdi_font_h = w->sv_font_h;
        w->sv_n = 0;
        return 1;
    }
    case WIN32_API_BeginPath:
    case WIN32_API_EndPath:
    case WIN32_API_FillPath:
    case WIN32_API_StrokePath:
    case WIN32_API_StrokeAndFillPath:
    case WIN32_API_CloseFigure:
    case WIN32_API_PolyBezierTo:
    case WIN32_API_SelectClipPath:
    case WIN32_API_SelectClipRgn:
    case WIN32_API_IntersectClipRect:
    case WIN32_API_CreateRectRgn:
    case WIN32_API_GetFontData:
    case WIN32_API_AddFontMemResourceEx:
    case WIN32_API_RemoveFontMemResourceEx:
    case WIN32_API_GdiFlush:
        return 1;
    case WIN32_API_Arc:
    case WIN32_API_Polyline: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        if (id == WIN32_API_Polyline) {
            int n = (int)a3;
            int32_t *pts = NULL;
            if (a2 != 0 && n > 1) {
                int32_t buf[64];
                int nn = n < 32 ? n : 32;
                if (u_read(a2, buf, (uint64_t)nn * 8)) {
                    for (int i = 0; i + 1 < nn; i++)
                        gt_line(&t, buf[i * 2], buf[i * 2 + 1],
                                buf[(i + 1) * 2], buf[(i + 1) * 2 + 1], t.pen);
                }
                (void)pts;
            }
        }
        return 1;
    }
    /* --- multimedia audio (waveOut) ----------------------------------- */
    case WIN32_API_waveOutOpen: {
        if (a1 != 0 && u_ok(a1, 4, 1)) {
            uint32_t h = 1;
            u_write(a1, &h, 4);
        }
        return 0;
    }
    case WIN32_API_waveOutClose:
    case WIN32_API_waveOutReset:
    case WIN32_API_waveOutPause:
    case WIN32_API_waveOutRestart:
    case WIN32_API_waveOutPrepareHeader:
    case WIN32_API_waveOutUnprepareHeader:
        return 0;
    case WIN32_API_waveOutWrite: {
        if (a2 != 0) {
            uint64_t data = 0, len = 0;
            u_read(a2, &data, 8);
            u_read(a2 + 8, &len, 8);
            if (data != 0 && len > 0 && len < 0x200000) {
                int cap = (int)(len / 2);
                if (cap > 65536) cap = 65536;
                int16_t *pcm = (int16_t *)kmalloc((size_t)cap * 2);
                if (pcm != NULL) {
                    if (u_read(data, pcm, (uint64_t)cap * 2)) {
                        audio_queue_pcm16(pcm, (uint32_t)(cap * 2), (uint32_t)gui_wave_rate);
                        serial_write("win32: waveOutWrite ");
                        serial_write_dec(len);
                        serial_write(" bytes\n");
                    }
                    kfree(pcm);
                }
                uint64_t done = len;
                u_write(a2 + 16, &done, 8);
                uint32_t flags = 0x11; /* WHDR_PREPARED|WHDR_DONE */
                u_write(a2 + 32, &flags, 4);
            }
        }
        return 0;
    }
    case WIN32_API_waveOutGetNumDevs:
        return 1;
    case WIN32_API_waveOutGetDevCapsA: {
        if (a1 != 0 && a2 >= 44) {
            uint8_t caps[48];
            memset(caps, 0, sizeof caps);
            u_write(a1, caps, 44);
        }
        return 0;
    }
    case WIN32_API_waveOutGetPosition:
        return 0;
    /* --- kernel32 extras ---------------------------------------------- */
    case WIN32_API_GetPrivateProfileStringA:
        return 0;
    case WIN32_API_WritePrivateProfileStringA:
        return 1;
    case WIN32_API_GlobalMemoryStatus: {
        if (a1 != 0 && u_ok(a1, 32, 1)) {
            uint8_t m[32];
            memset(m, 0, sizeof m);
            uint32_t total = 512u * 1024u * 1024u, avail = 384u * 1024u * 1024u;
            memcpy(m + 0, &total, 4);
            memcpy(m + 4, &avail, 4);
            memcpy(m + 8, &total, 8);
            memcpy(m + 16, &avail, 8);
            memcpy(m + 24, &total, 8);
            memcpy(m + 28, &avail, 4);
            u_write(a1, m, 32);
        }
        return 1;
    }
    case WIN32_API_GetDateFormatW:
    case WIN32_API_GetTimeFormatW: {
        const char *s = "12/29/2026";
        if (id == WIN32_API_GetTimeFormatW) s = "12:00:00";
        uint16_t out[64];
        ascii_to_wtext(s, out, 64);
        unsigned n = 0;
        while (out[n]) n++;
        uint64_t buf = arg_on_stack(f, 5);
        uint64_t cap = arg_on_stack(f, 6);
        if (buf != 0 && cap > n) u_write(buf, out, (n + 1) * 2);
        return (int64_t)n;
    }
    case WIN32_API_MulDiv: {
        int64_t n = (int32_t)a1, num = (int32_t)a2, den = (int32_t)a3;
        if (den == 0) return 0;
        return (n * num + (den < 0 ? -den / 2 : den / 2)) / den;
    }
    case WIN32_API_lstrlenW: {
        int n = 0;
        if (a1 != 0) {
            for (int i = 0; i < 4096; i++) {
                uint16_t ch = 0;
                if (!u_read(a1 + (uint64_t)i * 2, &ch, 2) || ch == 0) break;
                n++;
            }
        }
        return n;
    }
    case WIN32_API_lstrcpynW: {
        if (a1 == 0 || a2 == 0 || (int)a3 <= 0) return a1;
        int i = 0;
        for (; i < (int)a3 - 1; i++) {
            uint16_t ch = 0;
            if (!u_read(a2 + (uint64_t)i * 2, &ch, 2)) ch = 0;
            u_write(a1 + (uint64_t)i * 2, &ch, 2);
            if (ch == 0) return a1;
        }
        uint16_t z = 0;
        u_write(a1 + (uint64_t)i * 2, &z, 2);
        return a1;
    }
    case WIN32_API_lstrcmpW:
    case WIN32_API_lstrcmpiW: {
        char x[256], y[256];
        u_wstr_ascii(a1, x, sizeof x);
        u_wstr_ascii(a2, y, sizeof y);
        if (id == WIN32_API_lstrcmpiW) return (int64_t)(uint32_t)(int32_t)(lcase_eq(x, y) ? 0 : 1);
        return (int64_t)(uint32_t)(int32_t)strcmp(x, y);
    }
    case WIN32_API_lstrcpyW: {
        if (a1 == 0 || a2 == 0) return 0;
        for (int i = 0; i < 4096; i++) {
            uint16_t ch = 0;
            if (!u_read(a2 + (uint64_t)i * 2, &ch, 2)) ch = 0;
            u_write(a1 + (uint64_t)i * 2, &ch, 2);
            if (ch == 0) break;
        }
        return a1;
    }
    case WIN32_API_lstrcatW: {
        if (a1 == 0 || a2 == 0) return 0;
        int n = (int)win32_gui_call(f, WIN32_API_lstrlenW, a1, 0, 0, 0, upcalled);
        win32_gui_call(f, WIN32_API_lstrcpyW, a1 + (uint64_t)n * 2, a2, 0, 0, upcalled);
        return a1;
    }
    case WIN32_API_SetProcessWorkingSetSize:
    case WIN32_API_SetProcessDPIAware:
    case WIN32_API_DwmSetWindowAttribute:
    case WIN32_API_OpenProcessToken:
    case WIN32_API_GetTokenInformation:
    case WIN32_API_GetSidSubAuthority:
    case WIN32_API_GetSidSubAuthorityCount:
        return 1;
    case WIN32_API_CreateMutexW: {
        char name[64];
        name[0] = '\0';
        if (a3 != 0)
            u_wstr_ascii(a3, name, sizeof name);
        uint64_t h = ws_create(WS_MUTEX, 1, 0, 0, a2 != 0 ? wt_oid() : 0, name);
        if (h == 0 && a1 != 0) *upcalled = *upcalled;
        return (int64_t)h;
    }
    case WIN32_API_MoveFileExW: {
        char src[256], dst[256];
        u_wstr_ascii(a1, src, sizeof src);
        u_wstr_ascii(a2, dst, sizeof dst);
        char ns[320], nd[320];
        if (win32_normalize_path(src, ns, sizeof ns) != 0) return 0;
        if (win32_normalize_path(dst, nd, sizeof nd) != 0) return 0;
        return vfs_rename(ns, nd) == 0 ? 1 : 0;
    }
    case WIN32_API_GetModuleHandleW: {
        if (a1 == 0) return (int64_t)st.exe_base;
        char raw[128];
        if (u_wcstr(a1, raw, sizeof raw) < 0) { st.last_error = 87; return 0; }
        uint64_t m = pe_lookup_module(raw, st.exe_base);
        if (m != 0) return (int64_t)m;
        st.last_error = 126;
        return 0;
    }
    case WIN32_API_GetStartupInfoW:
    case WIN32_API_GetStartupInfoA: {
        if (a1 != 0 && u_ok(a1, 104, 1)) {
            uint8_t si[104];
            memset(si, 0, sizeof si);
            uint32_t cb = 104;
            memcpy(si, &cb, 4);
            u_write(a1, si, 104);
        }
        return 0;
    }
    /* --- shell32 ------------------------------------------------------ */
    case WIN32_API_SHChangeNotify:
    case WIN32_API_DragAcceptFiles:
    case WIN32_API_DragFinish:
    case WIN32_API_Shell_NotifyIconW:
    case WIN32_API_Shell_NotifyIconA:
        return 1;
    case WIN32_API_DragQueryFileA:
    case WIN32_API_DragQueryFileW:
        return 0;
    case WIN32_API_ShellExecuteA:
    case WIN32_API_ShellExecuteW:
        return 33;
    case WIN32_API_ShellExecuteExA:
        return 1;
    /* --- clipboard ---------------------------------------------------- */
    case WIN32_API_OpenClipboard:
    case WIN32_API_EmptyClipboard:
    case WIN32_API_CloseClipboard:
        return 1;
    case WIN32_API_GetClipboardData:
    case WIN32_API_SetClipboardData:
        return 0;
    case WIN32_API_IsClipboardFormatAvailable:
        return 0;
    /* --- real registry (lot 0.1.801) ---------------------------------- */
    case WIN32_API_RegOpenKeyExW:
    case WIN32_API_RegOpenKeyExA: {
        int wide = id == WIN32_API_RegOpenKeyExW;
        char path[192];
        if (w32_reg_resolve(a1, a2, wide, path, sizeof path) != 0) return 2;
        int ki = w32_reg_find(path);
        if (ki < 0) return 2;
        uint64_t ph = arg_on_stack(f, 5);
        uint64_t h = (uint64_t)(W32_REG_KEY_BASE + ki);
        if (ph == 0 || !u_write(ph, &h, 8)) return 87;
        return 0;
    }
    case WIN32_API_RegCreateKeyExA:
    case WIN32_API_RegCreateKeyExW: {
        int wide = id == WIN32_API_RegCreateKeyExW;
        char path[192];
        if (w32_reg_resolve(a1, a2, wide, path, sizeof path) != 0) return 87;
        int created = 0;
        int ki = w32_reg_ensure(path, &created);
        if (ki < 0) return 8;
        uint64_t ph = arg_on_stack(f, 8);
        uint64_t disp = arg_on_stack(f, 9);
        uint64_t h = (uint64_t)(W32_REG_KEY_BASE + ki);
        uint32_t d = created ? 1u : 2u;
        if (ph == 0 || !u_write(ph, &h, 8)) return 87;
        if (disp != 0) u_write(disp, &d, 4);
        return 0;
    }
    case WIN32_API_RegQueryValueExW:
    case WIN32_API_RegQueryValueExA: {
        int wide = id == WIN32_API_RegQueryValueExW;
        int ki = w32_reg_key_index(a1);
        if (ki < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        int vi = w32_reg_val_find(ki, name);
        if (vi < 0) return 2;
        struct w32_reg_value *v = &w32_reg[ki].vals[vi];
        if (a4 != 0) { uint32_t ty = v->type; u_write(a4, &ty, 4); }
        uint64_t data = arg_on_stack(f, 5);
        uint64_t szp = arg_on_stack(f, 6);
        if (wide && v->type == 1) {
            uint16_t wbuf[128];
            unsigned n = v->size > 0 ? v->size - 1 : 0;
            if (n > 126) n = 126;
            for (unsigned i = 0; i < n; i++) wbuf[i] = (uint16_t)v->data[i];
            wbuf[n] = 0;
            uint32_t need = (uint32_t)((n + 1) * 2);
            if (data != 0) {
                uint32_t cap = 0;
                if (szp == 0 || !u_read(szp, &cap, 4)) return 87;
                if (cap < need) {
                    u_write(szp, &need, 4);
                    return 234;
                }
                if (!u_write(data, wbuf, need)) return 87;
            }
            if (szp != 0) u_write(szp, &need, 4);
            return 0;
        }
        if (data != 0) {
            uint32_t cap = 0;
            if (szp == 0 || !u_read(szp, &cap, 4)) return 87;
            if (cap < v->size) {
                u_write(szp, &v->size, 4);
                return 234;
            }
            if (v->size != 0 && !u_write(data, v->data, v->size)) return 87;
        }
        if (szp != 0) u_write(szp, &v->size, 4);
        return 0;
    }
    case WIN32_API_RegSetValueExW:
    case WIN32_API_RegSetValueExA: {
        int wide = id == WIN32_API_RegSetValueExW;
        int ki = w32_reg_key_index(a1);
        if (ki < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        uint32_t type = (uint32_t)a4;
        uint64_t data = arg_on_stack(f, 5);
        uint32_t cb = (uint32_t)arg_on_stack(f, 6);
        uint8_t tmp[W32_REG_VAL_MAX];
        uint32_t len = cb;
        if (wide && type == 1) {
            char ascii[128];
            if (data == 0 || u_wstr_ascii(data, ascii, sizeof ascii) < 0) return 87;
            unsigned n = w32_reg_len(ascii);
            if (n + 1 > sizeof tmp) n = sizeof tmp - 1;
            for (unsigned i = 0; i < n; i++) tmp[i] = (uint8_t)ascii[i];
            tmp[n] = 0;
            len = n + 1;
        } else {
            if (len > sizeof tmp) return 8;
            if (len != 0 && (data == 0 || !u_read(data, tmp, len))) return 87;
        }
        int vi = w32_reg_val_find(ki, name);
        if (vi < 0) {
            for (vi = 0; vi < W32_REG_MAX_VALS; vi++)
                if (!w32_reg[ki].vals[vi].used) break;
            if (vi >= W32_REG_MAX_VALS) return 8;
            memset(&w32_reg[ki].vals[vi], 0, sizeof w32_reg[ki].vals[vi]);
            w32_reg[ki].vals[vi].used = 1;
            w32_reg_copy(w32_reg[ki].vals[vi].name,
                         sizeof w32_reg[ki].vals[vi].name, name);
        }
        struct w32_reg_value *v = &w32_reg[ki].vals[vi];
        v->type = type;
        v->size = len;
        if (len) memcpy(v->data, tmp, len);
        return 0;
    }
    case WIN32_API_RegDeleteValueW:
    case WIN32_API_RegDeleteValueA: {
        int wide = id == WIN32_API_RegDeleteValueW;
        int ki = w32_reg_key_index(a1);
        if (ki < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        int vi = w32_reg_val_find(ki, name);
        if (vi < 0) return 2;
        memset(&w32_reg[ki].vals[vi], 0, sizeof w32_reg[ki].vals[vi]);
        return 0;
    }
    case WIN32_API_RegDeleteKeyA:
    case WIN32_API_RegDeleteKeyW: {
        int wide = id == WIN32_API_RegDeleteKeyW;
        char path[192];
        if (w32_reg_resolve(a1, a2, wide, path, sizeof path) != 0) return 2;
        int ki = w32_reg_find(path);
        if (ki < 0) return 2;
        unsigned pl = w32_reg_len(path);
        for (int i = 0; i < W32_REG_MAX_KEYS; i++) {
            if (!w32_reg[i].used) continue;
            int match = lcase_eq(w32_reg[i].path, path);
            if (!match && w32_reg_len(w32_reg[i].path) > pl &&
                w32_reg[i].path[pl] == '\\') {
                int ok = 1;
                for (unsigned k = 0; k < pl; k++) {
                    char a = w32_reg[i].path[k], b = path[k];
                    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
                    if (a != b) { ok = 0; break; }
                }
                match = ok;
            }
            if (match) memset(&w32_reg[i], 0, sizeof w32_reg[i]);
        }
        return 0;
    }
    case WIN32_API_RegCloseKey:
        return 0;
    case WIN32_API_RegEnumKeyExA:
    case WIN32_API_RegEnumKeyExW: {
        int wide = id == WIN32_API_RegEnumKeyExW;
        int ki = w32_reg_key_index(a1);
        if (ki < 0) return 6;
        const char *base = w32_reg[ki].path;
        unsigned bl = w32_reg_len(base);
        uint32_t want = (uint32_t)a2, seen = 0;
        for (int i = 0; i < W32_REG_MAX_KEYS; i++) {
            if (!w32_reg[i].used) continue;
            const char *p = w32_reg[i].path;
            unsigned pl = w32_reg_len(p);
            if (pl <= bl + 1 || p[bl] != '\\') continue;
            int ok = 1;
            for (unsigned k = 0; k < bl; k++) {
                char x = p[k], y = base[k];
                if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
                if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
                if (x != y) { ok = 0; break; }
            }
            if (!ok) continue;
            const char *child = p + bl + 1;
            int direct = 1;
            for (const char *q = child; *q; q++) if (*q == '\\') { direct = 0; break; }
            if (!direct) continue;
            if (seen++ != want) continue;
            unsigned cl = w32_reg_len(child);
            uint32_t cap = 0;
            if (a4 != 0) u_read(a4, &cap, 4);
            if (cap == 0) return 87;
            if (cap < cl + 1) {
                uint32_t need = cl + 1;
                if (a4 != 0) u_write(a4, &need, 4);
                return 234;
            }
            if (wide) {
                uint16_t wname[64];
                for (unsigned k = 0; k < cl && k < 63; k++) wname[k] = (uint16_t)child[k];
                wname[cl < 63 ? cl : 63] = 0;
                if (!u_write(a3, wname, (cl + 1) * 2)) return 87;
            } else {
                if (!u_write(a3, child, cl + 1)) return 87;
            }
            if (a4 != 0) { uint32_t got = cl; u_write(a4, &got, 4); }
            uint64_t classptr = arg_on_stack(f, 5);
            uint64_t classlen = arg_on_stack(f, 6);
            if (classptr != 0 && classlen != 0) {
                uint32_t z = 0;
                u_write(classptr, &z, 1);
                u_write(classlen, &z, 4);
            }
            return 0;
        }
        return 259;
    }
    case WIN32_API_InitCommonControlsEx:
        return 1;
    case WIN32_API_GlobalLock:
        return (int64_t)a1;
    case WIN32_API_GlobalUnlock:
        return 1;
    /* --- UCRT extras (701..725) --------------------------------------- */
    case WIN32_API_wcstod: {
        if (a1 == 0) return 0;
        uint16_t tmp[256];
        int n = 0;
        while (n < 255) {
            uint16_t ch = 0;
            if (!u_read(a1 + (uint64_t)n * 2, &ch, 2)) break;
            tmp[n++] = ch;
            if (ch == 0) break;
        }
        int used = 0;
        uint64_t bits = win32_math_wcstod(tmp, n, &used);
        if (a2 != 0) {
            uint64_t end = a1 + (uint64_t)used * 2;
            u_write(a2, &end, 8);
        }
        win32_math_set_xmm0(bits);
        return (int64_t)bits;
    }
    case WIN32_API_strnlen: {
        int n = 0;
        while (n < (int)a2) {
            uint8_t ch = 0;
            if (!u_read(a1 + (uint64_t)n, &ch, 1) || ch == 0) break;
            n++;
        }
        return n;
    }
    case WIN32_API_wcsnlen: {
        int n = 0;
        while (n < (int)a2) {
            uint16_t ch = 0;
            if (!u_read(a1 + (uint64_t)n * 2, &ch, 2) || ch == 0) break;
            n++;
        }
        return n;
    }
    case WIN32_API__configthreadlocale:
        return 0;
    case WIN32_API___p__wcmdln: {
        static uint64_t cell = 0;
        if (cell == 0) {
            uint64_t pw = 0;
            if (st.cmdline_w == 0) {
                uint64_t p = heap_alloc_user(2048 * 2, 1);
                if (p != 0) {
                    char c = 0;
                    int n = 0;
                    for (uint64_t i = 0; n < 2000; i++) {
                        if (!u_read(st.cmdline + i, &c, 1) || c == 0) break;
                        uint16_t w = (uint16_t)(unsigned char)c;
                        u_write(p + (uint64_t)n * 2, &w, 2);
                        n++;
                    }
                    uint16_t z = 0;
                    u_write(p + (uint64_t)n * 2, &z, 2);
                    st.cmdline_w = p;
                }
            }
            pw = st.cmdline_w;
            cell = heap_alloc_user(8, 1);
            if (cell != 0) u_write(cell, &pw, 8);
        }
        return (int64_t)cell;
    }
    case WIN32_API_fputwc:
        return (int64_t)(uint32_t)a1;
    case WIN32_API_setvbuf:
        return 0;
    case WIN32_API__initterm_e:
        return 0;
    case WIN32_API__wtoi:
    case WIN32_API__atoi64: {
        int i = 0, sign = 1, v = 0;
        if (id == WIN32_API__wtoi) {
            uint16_t ch = 0;
            while (u_read(a1 + (uint64_t)i * 2, &ch, 2) && (ch == ' ' || ch == '\t')) i++;
            if (ch == '-') { sign = -1; i++; } else if (ch == '+') i++;
            while (u_read(a1 + (uint64_t)i * 2, &ch, 2) && ch >= '0' && ch <= '9') {
                v = v * 10 + (ch - '0'); i++;
            }
        } else {
            uint8_t ch = 0;
            while (u_read(a1 + (uint64_t)i, &ch, 1) && (ch == ' ' || ch == '\t')) i++;
            if (ch == '-') { sign = -1; i++; } else if (ch == '+') i++;
            while (u_read(a1 + (uint64_t)i, &ch, 1) && ch >= '0' && ch <= '9') {
                v = v * 10 + (ch - '0'); i++;
            }
        }
        return sign * v;
    }
    case WIN32_API__wtof: {
        if (a1 == 0) return 0;
        uint16_t tmp[256];
        int n = 0;
        while (n < 255) {
            uint16_t ch = 0;
            if (!u_read(a1 + (uint64_t)n * 2, &ch, 2)) break;
            tmp[n++] = ch;
            if (ch == 0) break;
        }
        int used = 0;
        uint64_t bits = win32_math_wcstod(tmp, n, &used);
        win32_math_set_xmm0(bits);
        return (int64_t)bits;
    }
    case WIN32_API__wcsicmp:
    case WIN32_API_wcsicmp: {
        char x[256], y[256];
        u_wstr_ascii(a1, x, sizeof x);
        u_wstr_ascii(a2, y, sizeof y);
        return (int64_t)(uint32_t)(int32_t)(lcase_eq(x, y) ? 0 : 1);
    }
    case WIN32_API_wcsstr: {
        uint16_t hay[1024], needle[256];
        if (u_wstr_exact(a1, hay, 1024) < 0) return 0;
        if (u_wstr_exact(a2, needle, 256) < 0) return 0;
        int hn = 0, nn = 0;
        while (hay[hn] && hn < 1023) hn++;
        while (needle[nn] && nn < 255) nn++;
        if (nn == 0) return (int64_t)a1;
        for (int i = 0; i + nn <= hn; i++) {
            int k = 0;
            while (k < nn && hay[i + k] == needle[k]) k++;
            if (k == nn) return (int64_t)(a1 + (uint64_t)i * 2);
        }
        return 0;
    }
    case WIN32_API_wcsncpy: {
        for (unsigned i = 0; i < (unsigned)a3; i++) {
            uint16_t ch = 0;
            if (a2 != 0) u_read(a2 + (uint64_t)i * 2, &ch, 2);
            u_write(a1 + (uint64_t)i * 2, &ch, 2);
            if (ch == 0) {
                for (unsigned j = i + 1; j < (unsigned)a3; j++) {
                    uint16_t z = 0;
                    u_write(a1 + (uint64_t)j * 2, &z, 2);
                }
                break;
            }
        }
        return (int64_t)a1;
    }
    case WIN32_API_wcsrchr: {
        if (a1 == 0) return 0;
        uint16_t target = (uint16_t)a2;
        int last = -1;
        for (int i = 0; i < 4096; i++) {
            uint16_t ch = 0;
            if (!u_read(a1 + (uint64_t)i * 2, &ch, 2)) break;
            if (ch == target) last = i;
            if (ch == 0) break;
        }
        return last < 0 ? 0 : (int64_t)(a1 + (uint64_t)last * 2);
    }
    case WIN32_API_wcscpy:
        return win32_gui_call(f, WIN32_API_lstrcpyW, a1, a2, a3, a4, upcalled);
    case WIN32_API_wcschr: {
        if (a1 == 0) return 0;
        uint16_t target = (uint16_t)a2;
        for (int i = 0; i < 4096; i++) {
            uint16_t ch = 0;
            if (!u_read(a1 + (uint64_t)i * 2, &ch, 2)) break;
            if (ch == target) return (int64_t)(a1 + (uint64_t)i * 2);
            if (ch == 0) break;
        }
        return 0;
    }
    case WIN32_API_sincos: {
        uint64_t sb = 0, cb = 0;
        win32_math_sincos_bits(a1, &sb, &cb);
        if (a3 != 0) u_write((uint64_t)(uintptr_t)a3, &sb, 8);
        if (a4 != 0) u_write((uint64_t)(uintptr_t)a4, &cb, 8);
        return 0;
    }
    case WIN32_API___mingw_vsnprintf:
    case WIN32_API___mingw_vsscanf:
    case WIN32_API_sscanf:
    case WIN32_API_snprintf:
        return 0;
    case WIN32_API__stricmp:
    case WIN32_API_wcsncmp:
        return 0;
    default:
        return 0;
    }
}
