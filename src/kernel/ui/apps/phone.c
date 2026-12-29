/* WindClone — Téléphone.
 *
 * Liste des contacts (annuaire partagé avec Contacts), favoris réels
 * (ajout, retrait, ordre, persistés dans /Users/<user>/phone.ini), appel
 * simulé avec chronomètre et journal d'appels persistant dans
 * /Users/<user>/calls.txt. Un clic sur un favori appelle directement.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "phone.h"
#include "contacts.h"
#include "win11.h"
#include "gfx.h"
#include "serial.h"
#include "state.h"
#include "timer.h"
#include "string.h"

#define PHONE_FAV_MAX 12

static int active;
static int selected;
static int calling;
static uint64_t call_start;
static int last_duration;
static int has_last;

static int fav_idx[PHONE_FAV_MAX];
static int fav_n;
static int fav_sel;
static int fav_loaded;

static void txt(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static void bold(int x, int y, const char *s, uint32_t c) { gfx_text_ui_bold(x, y, s, c); }

static void pscopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void fmt_mmss(char *out, int secs)
{
    if (secs < 0) secs = 0;
    int m = secs / 60, s = secs % 60;
    out[0] = (char)('0' + (m / 10) % 10);
    out[1] = (char)('0' + m % 10);
    out[2] = ':';
    out[3] = (char)('0' + s / 10);
    out[4] = (char)('0' + s % 10);
    out[5] = '\0';
}

static void draw_avatar(int x, int y, int size, const char *name, uint32_t bg, uint32_t ink)
{
    gfx_round_rect(x, y, size, size, size / 2, bg);
    char in[3];
    int n = 0;
    for (int i = 0; name[i] && n < 2; i++) {
        if (name[i] == ' ') continue;
        if (name[i] >= 'a' && name[i] <= 'z' && n == 0) in[n++] = (char)(name[i] - 'a' + 'A');
        else if (name[i] != ' ') {
            if (i > 0 && name[i - 1] != ' ') continue;
            in[n++] = name[i];
        }
    }
    in[n] = '\0';
    int tw = gfx_text_ui_bold_width(in);
    gfx_text_ui_bold(x + (size - tw) / 2, y + (size - 14) / 2, in, ink);
}

/* --- favoris persistants ---------------------------------------------- */
static int fav_find_contact(int ci)
{
    for (int i = 0; i < fav_n; i++) if (fav_idx[i] == ci) return i;
    return -1;
}

static void fav_log_list(const char *prefix)
{
    serial_write(prefix);
    for (int i = 0; i < fav_n; i++) {
        if (i) serial_write(", ");
        serial_write(contacts_store_name(fav_idx[i]));
    }
    serial_write("\n");
}

static void fav_save(void)
{
    char buf[768];
    int o = 0;
    for (int i = 0; i < fav_n; i++) {
        const char *k = "fav=";
        while (*k && o < 740) buf[o++] = *k++;
        const char *nm = contacts_store_name(fav_idx[i]);
        for (int j = 0; nm[j] && o < 750; j++) buf[o++] = nm[j];
        if (o < 760) buf[o++] = '\n';
    }
    buf[o] = '\0';
    char path[96];
    contacts_user_path(path, (int)sizeof path, "phone.ini");
    state_save(path, buf, o);
}

static void fav_load(void)
{
    if (fav_loaded) return;
    fav_loaded = 1;
    fav_n = 0;
    fav_sel = 0;
    contacts_store_load();
    char path[96];
    contacts_user_path(path, (int)sizeof path, "phone.ini");
    char buf[768];
    int n = state_load(path, buf, (int)sizeof buf);
    if (n > 0) {
        int p = 0;
        while (p < n && fav_n < PHONE_FAV_MAX) {
            int e = p;
            while (e < n && buf[e] != '\n') e++;
            if (e - p > 4 && strncmp(buf + p, "fav=", 4) == 0) {
                char nm[40];
                int l = e - p - 4;
                if (l > 39) l = 39;
                for (int i = 0; i < l; i++) nm[i] = buf[p + 4 + i];
                nm[l] = '\0';
                int cn = contacts_store_count();
                for (int c = 0; c < cn; c++) {
                    if (strcmp(contacts_store_name(c), nm) == 0) {
                        if (fav_find_contact(c) < 0) fav_idx[fav_n++] = c;
                        break;
                    }
                }
            }
            p = e;
            while (p < n && (buf[p] == '\r' || buf[p] == '\n')) p++;
        }
    }
    serial_write("phone: favorites loaded ");
    serial_write_dec((uint64_t)fav_n);
    serial_write("\n");
    if (fav_n) fav_log_list("phone: favorites ");
}

static void fav_add(int ci)
{
    contacts_store_load();
    int n = contacts_store_count();
    if (ci < 0 || ci >= n) return;
    if (fav_find_contact(ci) >= 0) {
        serial_write("phone: favorite already ");
        serial_write(contacts_store_name(ci));
        serial_write("\n");
        return;
    }
    if (fav_n >= PHONE_FAV_MAX) {
        serial_write("phone: favorites full\n");
        return;
    }
    fav_idx[fav_n++] = ci;
    fav_sel = fav_n - 1;
    fav_save();
    serial_write("phone: favorite add ");
    serial_write(contacts_store_name(ci));
    serial_write(" n=");
    serial_write_dec((uint64_t)fav_n);
    serial_write("\n");
    fav_log_list("phone: favorites ");
}

static void fav_remove_contact(int ci)
{
    int f = fav_find_contact(ci);
    if (f < 0) {
        serial_write("phone: favorite absent\n");
        return;
    }
    char nm[32];
    pscopy(nm, (int)sizeof nm, contacts_store_name(ci));
    for (int i = f; i + 1 < fav_n; i++) fav_idx[i] = fav_idx[i + 1];
    fav_n--;
    if (fav_sel >= fav_n) fav_sel = fav_n > 0 ? fav_n - 1 : 0;
    if (fav_sel < 0) fav_sel = 0;
    fav_save();
    serial_write("phone: favorite remove ");
    serial_write(nm);
    serial_write(" n=");
    serial_write_dec((uint64_t)fav_n);
    serial_write("\n");
    fav_log_list("phone: favorites ");
}

static void fav_move(int dir)
{
    if (fav_n <= 1) {
        serial_write("phone: favorite move noop n=");
        serial_write_dec((uint64_t)fav_n);
        serial_write("\n");
        return;
    }
    if (fav_sel < 0 || fav_sel >= fav_n) fav_sel = 0;
    int to = fav_sel + dir;
    if (to < 0 || to >= fav_n) {
        serial_write("phone: favorite move edge\n");
        return;
    }
    int t = fav_idx[fav_sel];
    fav_idx[fav_sel] = fav_idx[to];
    fav_idx[to] = t;
    fav_sel = to;
    fav_save();
    serial_write("phone: favorite move ");
    serial_write(contacts_store_name(fav_idx[to]));
    serial_write(dir < 0 ? " up pos=" : " down pos=");
    serial_write_dec((uint64_t)(to + 1));
    serial_write(" n=");
    serial_write_dec((uint64_t)fav_n);
    serial_write("\n");
    fav_log_list("phone: favorites ");
}

static void phone_favorite_call(int ci)
{
    if (ci < 0 || ci >= contacts_store_count()) return;
    selected = ci;
    serial_write("phone: favorite call ");
    serial_write(contacts_store_name(ci));
    serial_write("\n");
    if (!calling) {
        calling = 1;
        call_start = timer_ticks();
        has_last = 0;
        serial_write("phone: calling ");
        serial_write(contacts_store_name(ci));
        serial_write(" ");
        serial_write(contacts_store_phone(ci));
        serial_write("\n");
    }
}

void phonewin_open(void)
{
    active = 1;
    calling = 0;
    has_last = 0;
    fav_loaded = 0;
    contacts_store_load();
    calls_store_load();
    fav_load();
    int n = contacts_store_count();
    if (selected < 0 || selected >= n) selected = 0;
    serial_write("phone: opened\n");
    serial_write("phone: journal ");
    serial_write_dec((uint64_t)calls_store_count());
    serial_write(" calls\n");
}

int phonewin_active(void) { return active; }

void phonewin_close(void)
{
    if (!active) return;
    if (calling) {
        calling = 0;
        serial_write("phone: call cancelled\n");
    }
    active = 0;
    serial_write("phone: closed\n");
}

int phonewin_tick(void)
{
    return active && calling;
}

static int list_y(int y, int i) { return y + 56 + i * 56; }
static int btn_x(int x, int w) { (void)w; return x + 258; }
static int btn_y(int y) { return y + 188; }
static int fav_y(int y) { return y + 16 + 236 + 8; }
#define FAV_H 76

static void phone_select(int i)
{
    int n = contacts_store_count();
    if (i < 0 || i >= n) return;
    selected = i;
    serial_write("phone: select ");
    serial_write(contacts_store_name(i));
    serial_write("\n");
}

static void phone_toggle_call(void)
{
    contacts_store_load();
    calls_store_load();
    int n = contacts_store_count();
    if (n <= 0) return;
    if (selected < 0 || selected >= n) selected = 0;
    if (!calling) {
        calling = 1;
        call_start = timer_ticks();
        has_last = 0;
        serial_write("phone: calling ");
        serial_write(contacts_store_name(selected));
        serial_write(" ");
        serial_write(contacts_store_phone(selected));
        serial_write("\n");
    } else {
        int dur = (int)((timer_ticks() - call_start) / 100);
        if (dur < 1) dur = 1;
        calling = 0;
        last_duration = dur;
        has_last = 1;
        const char *nm = contacts_store_name(selected);
        const char *num = contacts_store_phone(selected);
        serial_write("phone: call ended ");
        serial_write(nm);
        serial_write(" duration=");
        serial_write_dec((uint64_t)dur);
        serial_write("s\n");
        calls_store_add(nm, num, dur, 1);
        serial_write("phone: journal ");
        serial_write_dec((uint64_t)calls_store_count());
        serial_write(" calls\n");
    }
}

void phonewin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    contacts_store_load();
    calls_store_load();
    fav_load();
    gfx_fill(x, y, w, h, w11_bg());
    int sw = 232;
    gfx_fill(x, y, sw, h, w11_side());
    gfx_fill(x + sw, y, 1, h, w11_border());
    bold(x + 18, y + 16, "Téléphone", w11_ink());
    int n = contacts_store_count();
    for (int i = 0; i < n; i++) {
        int ry = list_y(y, i);
        if (ry + 52 > y + h - 4) break;
        if (i == selected)
            w11_box(x + 8, ry, sw - 16, 52, 6, w11_accent_soft(), w11_border());
        draw_avatar(x + 16, ry + 8, 36, contacts_store_name(i),
                    i == selected ? w11_accent() : w11_card(),
                    i == selected ? w11_white() : w11_accent());
        gfx_text_ui_ellipsis(x + 60, ry + 9, contacts_store_name(i), sw - 70, w11_ink());
        txt(x + 60, ry + 27, contacts_store_phone(i), w11_muted());
    }

    int rx = x + sw + 18, rw = w - sw - 36;
    /* Carte d'appel */
    int cy = y + 16, chh = 236;
    w11_panel(rx, cy, rw, chh, 10);
    if (selected >= 0 && selected < n) {
        draw_avatar(rx + 22, cy + 22, 64, contacts_store_name(selected), w11_accent(), w11_white());
        gfx_text_ui_big(rx + 102, cy + 26, contacts_store_name(selected), w11_ink());
        txt(rx + 102, cy + 54, contacts_store_phone(selected), w11_muted());
        if (fav_find_contact(selected) >= 0)
            txt(rx + 102, cy + 72, "Favori", w11_accent_deep());
        char st[64];
        int o = 0;
        const char *p;
        if (calling) {
            int secs = (int)((timer_ticks() - call_start) / 100);
            char tb[8];
            fmt_mmss(tb, secs);
            p = "Appel en cours ";
            for (int i = 0; p[i]; i++) st[o++] = p[i];
            for (int i = 0; tb[i]; i++) st[o++] = tb[i];
            st[o] = '\0';
            gfx_round_rect(rx + 22, cy + chh - 92, 8, 8, 4, gfx_rgb(0x2E, 0x9E, 0x4F));
            txt(rx + 38, cy + chh - 96, st, gfx_rgb(0x1E, 0x7A, 0x38));
        } else if (has_last) {
            char db[8];
            fmt_mmss(db, last_duration);
            p = "Appel terminé - ";
            for (int i = 0; p[i] && o < 40; i++) st[o++] = p[i];
            for (int i = 0; db[i]; i++) st[o++] = db[i];
            st[o] = '\0';
            txt(rx + 24, cy + chh - 96, st, w11_muted());
        } else {
            txt(rx + 24, cy + chh - 96, "Prêt à appeler", w11_muted());
        }
        int bx = btn_x(x, w), by = btn_y(y);
        if (calling) {
            w11_box(bx, by, 186, 40, 6, gfx_rgb(0xC4, 0x2B, 0x1C), gfx_rgb(0xC4, 0x2B, 0x1C));
            int lw = gfx_text_ui_width("Raccrocher");
            txt(bx + (186 - lw) / 2, by + 13, "Raccrocher", w11_white());
        } else {
            w11_button(bx, by, 186, 40, "Appeler", 0, 1, 1);
        }
        txt(bx + 200, by + 13, calling ? "Appel simulé en cours" : "Appel simulé, journal persistant", w11_muted());
    } else {
        txt(rx + 24, cy + 28, "Aucun contact", w11_muted());
    }

    /* Bande de favoris : chips cliquables (appel direct), ajout/retrait, ordre */
    int fy = fav_y(y);
    w11_panel(rx, fy, rw, FAV_H, 10);
    bold(rx + 12, fy + 8, "Favoris", w11_ink());
    if (fav_n == 0) {
        txt(rx + 74, fy + 8, "Aucun favori - F pour ajouter le contact", w11_muted());
    } else {
        if (fav_sel < 0 || fav_sel >= fav_n) fav_sel = 0;
        int start = 0;
        if (fav_n > 3) {
            start = fav_sel - 1;
            if (start < 0) start = 0;
            if (start > fav_n - 3) start = fav_n - 3;
        }
        for (int k = 0; k < 3 && start + k < fav_n; k++) {
            int fi = start + k;
            int cx = rx + 74 + k * 104;
            int on = (fav_idx[fi] == selected);
            w11_box(cx, fy + 4, 98, 26, 13, on ? w11_accent() : w11_control(),
                    on ? w11_accent_deep() : w11_border_strong());
            gfx_text_ui_ellipsis(cx + 8, fy + 10, contacts_store_name(fav_idx[fi]), 82,
                                 on ? w11_white() : w11_ink());
        }
        if (fav_n > 3) {
            char nb[16];
            int no = 0;
            nb[no++] = '+'; nb[no++] = (char)('0' + (fav_n > 9 ? 9 : fav_n - 3)); nb[no] = '\0';
            txt(rx + 386, fy + 10, nb, w11_muted());
        }
    }
    int sel_fav = fav_find_contact(selected) >= 0;
    w11_button(rx + 12, fy + 40, 110, 26, sel_fav ? "★ Retirer" : "★ Ajouter", 0, 0, 1);
    w11_button(rx + 130, fy + 40, 74, 26, "Monter", 0, 0, 1);
    w11_button(rx + 212, fy + 40, 86, 26, "Descendre", 0, 0, 1);
    txt(rx + 308, fy + 46, "F : favori   < > : ordre", w11_muted());

    /* Journal d'appels */
    int jy = fy + FAV_H + 10, jh = h - (jy - y) - 12;
    w11_panel(rx, jy, rw, jh, 10);
    bold(rx + 16, jy + 10, "Journal d'appels", w11_ink());
    char cb[24];
    int o = 0;
    int cn = calls_store_count();
    char tmp[8];
    int tn = 0;
    if (cn == 0) tmp[tn++] = '0';
    while (cn > 0 && tn < 7) { tmp[tn++] = (char)('0' + cn % 10); cn /= 10; }
    while (tn > 0) cb[o++] = tmp[--tn];
    const char *suf = " appels";
    for (int i = 0; suf[i]; i++) cb[o++] = suf[i];
    cb[o] = '\0';
    txt(rx + rw - 16 - gfx_text_ui_width(cb), jy + 11, cb, w11_muted());
    w11_separator(rx + 16, jy + 30, rw - 32);
    int total = calls_store_count();
    if (total == 0) {
        txt(rx + 16, jy + 44, "Aucun appel pour le moment.", w11_muted());
    }
    int row = 40;
    int maxrows = (jh - 36) / row;
    for (int k = 0; k < maxrows && k < total; k++) {
        int i = total - 1 - k;
        int ry = jy + 36 + k * row;
        if (k) w11_separator(rx + 16, ry - 4, rw - 32);
        const char *nm = calls_store_name(i);
        int outg = calls_store_outgoing(i);
        draw_avatar(rx + 16, ry + 3, 28, nm, w11_layer(), w11_accent());
        gfx_text_ui_bold(rx + 54, ry + 1, nm, w11_ink());
        txt(rx + 54, ry + 15, calls_store_number(i), w11_muted());
        const char *dir = outg ? "Sortant" : "Entrant";
        txt(rx + rw - 16 - gfx_text_ui_width(dir), ry + 1, dir, w11_muted());
        char db[16];
        int q = 0;
        const char *wh = calls_store_when(i);
        for (int x2 = 0; wh[x2]; x2++) db[q++] = wh[x2];
        db[q++] = ' '; db[q++] = '-'; db[q++] = ' ';
        char ds[8];
        fmt_mmss(ds, calls_store_duration(i));
        for (int x2 = 0; ds[x2]; x2++) db[q++] = ds[x2];
        db[q] = '\0';
        txt(rx + rw - 16 - gfx_text_ui_width(db), ry + 15, db, w11_muted());
    }
    txt(x + 14, y + h - 16, "Clic : contact   F : favori   C : appeler / raccrocher   Tab : suivant", w11_muted());
}

void phonewin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    contacts_store_load();
    fav_load();
    (void)h;
    int sw = 232;
    if (mx >= x && mx < x + sw) {
        int n = contacts_store_count();
        for (int i = 0; i < n; i++) {
            int ry = list_y(y, i);
            if (my >= ry && my < ry + 52) {
                phone_select(i);
                return;
            }
        }
        return;
    }
    int rx = x + sw + 18, rw = w - sw - 36;
    int fy = fav_y(y);
    if (mx >= rx && mx < rx + rw && my >= fy && my < fy + FAV_H) {
        if (fav_n > 0 && my >= fy + 4 && my < fy + 32) {
            int start = 0;
            if (fav_n > 3) {
                if (fav_sel < 0 || fav_sel >= fav_n) fav_sel = 0;
                start = fav_sel - 1;
                if (start < 0) start = 0;
                if (start > fav_n - 3) start = fav_n - 3;
            }
            for (int k = 0; k < 3 && start + k < fav_n; k++) {
                int cx = rx + 74 + k * 104;
                if (mx >= cx && mx < cx + 98) {
                    fav_sel = start + k;
                    phone_favorite_call(fav_idx[fav_sel]);
                    return;
                }
            }
        }
        int by = fy + 40;
        if (my >= by && my < by + 26) {
            if (mx >= rx + 12 && mx < rx + 122) {
                if (selected >= 0 && selected < contacts_store_count()) {
                    if (fav_find_contact(selected) >= 0) fav_remove_contact(selected);
                    else fav_add(selected);
                }
                return;
            }
            if (mx >= rx + 130 && mx < rx + 204) { fav_move(-1); return; }
            if (mx >= rx + 212 && mx < rx + 298) { fav_move(1); return; }
        }
        return;
    }
    int bx = btn_x(x, w), by = btn_y(y);
    if (mx >= bx && mx < bx + 186 && my >= by && my < by + 40) {
        phone_toggle_call();
        return;
    }
}

void phonewin_key(int ch)
{
    if (!active) return;
    contacts_store_load();
    fav_load();
    int n = contacts_store_count();
    if (ch == 'c' || ch == 'C' || ch == ' ') {
        phone_toggle_call();
    } else if (ch == '\t' || ch == 'n' || ch == 'N') {
        if (n > 0) phone_select((selected + 1) % n);
    } else if (ch == 'f' || ch == 'F') {
        if (selected >= 0 && selected < n) {
            if (fav_find_contact(selected) >= 0) fav_remove_contact(selected);
            else fav_add(selected);
        }
    } else if (ch == '[' || ch == '<') {
        fav_move(-1);
    } else if (ch == ']' || ch == '>') {
        fav_move(1);
    } else if (ch >= '1' && ch <= '9') {
        int i = ch - '1';
        if (i < n) phone_select(i);
    } else if (ch == 27 && calling) {
        phone_toggle_call();
    }
}
