/* WindClone — Outil Capture d'écran Fluent.
 *
 * Choisit une zone (rectangle, fenêtre active ou plein écran), capture vers
 * /Users/user/Pictures puis relit le PNG enregistré pour afficher un aperçu.
 */
#include <stdint.h>
#include <stddef.h>
#include "snipwin.h"
#include "gfx.h"
#include "icons.h"
#include "mouse.h"
#include "photowin.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "desktop.h"
#include "win11.h"

static int active;
static int mode;          /* 0 rectangle, 1 fenetre active, 2 plein ecran */
static int delay_on;
static int counting;
static uint64_t countdown_end;
static int saved_count;
static char status[128];

#define PREV_MAX_W 320
#define PREV_MAX_H 240
static uint32_t preview_px[PREV_MAX_W * PREV_MAX_H];
static int prev_w, prev_h;
static int have_preview;
static int saved_w, saved_h;
static char preview_name[80];

static const char *mode_name(int m)
{
    return m == 0 ? "rectangle" : (m == 1 ? "active" : "fullscreen");
}

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int app_str(char *b, int n, int cap, const char *s)
{
    for (int i = 0; s && s[i] && n < cap - 1; i++) b[n++] = s[i];
    b[n] = '\0';
    return n;
}

static int app_int(char *b, int n, int cap, int v)
{
    char t[16]; int ti = 0;
    if (v < 0) v = 0;
    if (v == 0) t[ti++] = '0';
    while (v > 0 && ti < 15) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && n < cap - 1) b[n++] = t[--ti];
    b[n] = '\0';
    return n;
}

static void launch_capture(void)
{
    if (counting) return;
    if (delay_on) {
        counting = 1;
        countdown_end = timer_ticks() + 300;   /* 100 Hz timer: 3 s */
        serial_write("snipwin: countdown 3 mode=");
        serial_write(mode_name(mode));
        serial_write("\n");
        return;
    }
    serial_write("snipwin: capture mode=");
    serial_write(mode_name(mode));
    serial_write(" delay=0\n");
    desktop_snip_begin(mode);
}

void snipwin_open(void)
{
    active = 1;
    counting = 0;
    status[0] = '\0';
    serial_write("snipwin: opened\n");
}

int snipwin_active(void) { return active; }
void snipwin_close(void)
{
    if (!active) return;
    active = 0;
    counting = 0;
    serial_write("snipwin: closed\n");
}

void snipwin_saved(const char *path, int w, int h)
{
    saved_count++;
    saved_w = w;
    saved_h = h;
    status[0] = '\0';
    app_str(status, 0, (int)sizeof status, "Capture enregistrée");
    preview_name[0] = '\0';
    if (path) {
        const char *base = path;
        for (const char *p = path; *p; p++)
            if (*p == '/') base = p + 1;
        scopy(preview_name, (int)sizeof preview_name, base);
    }
    serial_write("snipwin: saved ");
    serial_write(path ? path : "");
    serial_write(" ");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write(" (copie presse-papiers)\n");

    /* Relire le PNG depuis le disque et preparer un apercu 4:3. */
    have_preview = 0;
    prev_w = prev_h = 0;
    int sw = 0, sh = 0;
    const uint8_t *rgb = photowin_decode_file(path, &sw, &sh);
    if (rgb && sw > 0 && sh > 0) {
        int dw = sw, dh = sh;
        if (dw > PREV_MAX_W) { dh = dh * PREV_MAX_W / dw; dw = PREV_MAX_W; }
        if (dh > PREV_MAX_H) { dw = dw * PREV_MAX_H / dh; dh = PREV_MAX_H; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        for (int i = 0; i < PREV_MAX_W * PREV_MAX_H; i++)
            preview_px[i] = 0xFF14171Cu;
        int ox = (PREV_MAX_W - dw) / 2;
        int oy = (PREV_MAX_H - dh) / 2;
        for (int y = 0; y < dh; y++) {
            int sy = (int)((long long)y * sh / dh);
            for (int x = 0; x < dw; x++) {
                int sx = (int)((long long)x * sw / dw);
                const uint8_t *p = rgb + ((size_t)sy * sw + sx) * 3;
                preview_px[(oy + y) * PREV_MAX_W + ox + x] =
                    0xFF000000u | ((uint32_t)p[0] << 16) |
                    ((uint32_t)p[1] << 8) | p[2];
            }
        }
        prev_w = dw;
        prev_h = dh;
        have_preview = 1;
        serial_write("snipwin: preview ");
        serial_write_dec((uint64_t)dw);
        serial_write("x");
        serial_write_dec((uint64_t)dh);
        serial_write(" from ");
        serial_write(path);
        serial_write("\n");
    } else {
        serial_write("snipwin: preview failed ");
        serial_write_dec((uint64_t)w);
        serial_write("x");
        serial_write_dec((uint64_t)h);
        serial_write("\n");
    }
}

int snipwin_tick(void)
{
    if (!active) return 0;
    if (counting) {
        if (timer_ticks() >= countdown_end) {
            counting = 0;
            serial_write("snipwin: countdown done\n");
            serial_write("snipwin: capture mode=");
            serial_write(mode_name(mode));
            serial_write(" delay=3\n");
            desktop_snip_begin(mode);
        }
        return 1;
    }
    return 0;
}

int snipwin_wants_frame(void)
{
    return active && counting;
}

static int in_rect(int px, int py, int rx, int ry, int rw, int rh)
{
    return px >= rx && px < rx + rw && py >= ry && py < ry + rh;
}

void snipwin_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w; (void)h;
    if (!active) return;
    int cx = mx - x, cy = my - y;
    for (int i = 0; i < 3; i++) {
        if (in_rect(cx, cy, 20, 52 + i * 48, 250, 42)) {
            mode = i;
            counting = 0;
            serial_write("snipwin: mode ");
            serial_write(mode_name(mode));
            serial_write("\n");
            return;
        }
    }
    if (in_rect(cx, cy, 20, 198, 250, 32)) {
        delay_on = !delay_on;
        serial_write(delay_on ? "snipwin: delay on\n" : "snipwin: delay off\n");
        return;
    }
    if (in_rect(cx, cy, 20, 238, 250, 42)) launch_capture();
}

void snipwin_key(int ch)
{
    if (!active) return;
    if (ch == 27) {
        if (counting) { counting = 0; serial_write("snipwin: countdown cancelled\n"); return; }
        snipwin_close();
        return;
    }
    if (ch == 'q' || ch == 'Q') { snipwin_close(); return; }
    if (ch == 'r' || ch == 'R') { mode = 0; counting = 0; serial_write("snipwin: mode rectangle\n"); return; }
    if (ch == 'w' || ch == 'W' || ch == 'a' || ch == 'A') {
        mode = 1; counting = 0; serial_write("snipwin: mode active\n"); return;
    }
    if (ch == 'f' || ch == 'F') { mode = 2; counting = 0; serial_write("snipwin: mode fullscreen\n"); return; }
    if (ch == 'd' || ch == 'D') {
        delay_on = !delay_on;
        serial_write(delay_on ? "snipwin: delay on\n" : "snipwin: delay off\n");
        return;
    }
    if (ch == '\n' || ch == ' ') launch_capture();
}

void snipwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, w, h, w11_bg());

    /* Panneau gauche : modes, delai, bouton principal. */
    gfx_text_ui_bold(x + 20, y + 12, "Capture d'écran", w11_ink());
    gfx_text_ui_ellipsis(x + 20, y + 30,
                         "Les images vont dans /Users/user/Pictures.",
                         250, w11_muted());

    static const char *const labels[3] = { "Rectangle", "Fenêtre active", "Plein écran" };
    static const char *const descs[3] = {
        "Glisser une zone à capturer",
        "Capturer la fenêtre active",
        "Capturer tout l'écran"
    };
    for (int i = 0; i < 3; i++) {
        int bx = x + 20, by = y + 52 + i * 48, bw = 250, bh = 42;
        int sel = (mode == i);
        int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
        uint32_t fill = sel ? w11_accent_soft() : (hot ? w11_hover() : w11_card());
        uint32_t edge = sel ? w11_accent() : w11_border();
        w11_box(bx, by, bw, bh, 6, fill, edge);
        w11_box(bx + 10, by + 15, 10, 10, 5,
                sel ? w11_accent() : w11_card(),
                sel ? w11_accent() : w11_border_strong());
        gfx_text_ui_bold(bx + 28, by + 7, labels[i], w11_ink());
        gfx_text_ui(bx + 28, by + 23, descs[i], w11_muted());
    }

    int dbx = x + 20, dby = y + 198, dbw = 250, dbh = 32;
    int dhot = mx >= dbx && mx < dbx + dbw && my >= dby && my < dby + dbh;
    w11_button(dbx, dby, dbw, dbh,
               delay_on ? "Délai 3 s : activé" : "Délai 3 s : désactivé",
               dhot, delay_on, 1);

    int cbx = x + 20, cby = y + 238, cbw = 250, cbh = 42;
    int chot = mx >= cbx && mx < cbx + cbw && my >= cby && my < cby + cbh;
    w11_button(cbx, cby, cbw, cbh,
               counting ? "Capture programmée..." : "Capturer",
               chot, 1, 1);

    int sy = y + 292;
    if (counting) {
        uint64_t now = timer_ticks();
        int left_s = now >= countdown_end ? 0 : (int)((countdown_end - now + 99) / 100);
        char line[64]; int n = 0;
        n = app_str(line, n, (int)sizeof line, "Capture dans ");
        n = app_int(line, n, (int)sizeof line, left_s);
        app_str(line, n, (int)sizeof line, " s... (Échap pour annuler)");
        gfx_text_ui_ellipsis(cbx, sy, line, 250, w11_accent());
    } else {
        gfx_text_ui_ellipsis(cbx, sy,
                             status[0] ? status : "Aucune capture pour le moment.",
                             250, status[0] ? w11_ink() : w11_muted());
    }
    if (saved_count > 0) {
        char c[48]; int n = 0;
        n = app_str(c, n, (int)sizeof c, "Captures enregistrées : ");
        app_int(c, n, (int)sizeof c, saved_count);
        gfx_text_ui_ellipsis(cbx, sy + 18, c, 250, w11_muted());
    }

    /* Panneau droit : apercu de la derniere capture relue depuis le PNG. */
    int px = x + 288, py = y + 52;
    int pw = w - 308; if (pw < 180) pw = 180;
    int ph = h - 88;  if (ph < 180) ph = 180;
    w11_panel(px, py, pw, ph, 8);
    gfx_text_ui_bold(px + 12, py + 10, "Aperçu", w11_ink());
    w11_separator(px + 12, py + 30, pw - 24);
    int ax = px + 12, ay = py + 38, aw = pw - 24, ah = ph - 94;
    if (aw < 40) aw = 40;
    if (ah < 60) ah = 60;
    gfx_round_rect(ax, ay, aw, ah, 6, gfx_rgb(0x14, 0x17, 0x1C));
    if (have_preview && prev_w > 0 && prev_h > 0) {
        int dw = aw, dh = dw * 3 / 4;
        if (dh > ah) { dh = ah; dw = dh * 4 / 3; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int dx = ax + (aw - dw) / 2;
        int dy = ay + (ah - dh) / 2;
        gfx_blit_surface_scaled(preview_px, PREV_MAX_W, PREV_MAX_H, dx, dy, dw, dh);
    } else {
        gfx_blit_icon_tint(WC_ICON_SNIP_APP, 48, ax + (aw - 48) / 2,
                           ay + ah / 2 - 32, gfx_rgb(0x8A, 0x93, 0xA0));
        const char *empty = "Aucune capture";
        int ew = gfx_text_ui_width(empty);
        gfx_text_ui(ax + (aw - ew) / 2, ay + ah / 2 + 24, empty,
                    gfx_rgb(0xC0, 0xC8, 0xD2));
    }
    int ty = ay + ah + 8;
    if (have_preview) {
        gfx_text_ui_ellipsis(ax, ty, preview_name[0] ? preview_name : "Capture",
                             aw, w11_ink());
        char dims[48]; int n = 0;
        n = app_int(dims, n, (int)sizeof dims, saved_w);
        n = app_str(dims, n, (int)sizeof dims, " x ");
        n = app_int(dims, n, (int)sizeof dims, saved_h);
        app_str(dims, n, (int)sizeof dims, " pixels");
        gfx_text_ui(ax, ty + 16, dims, w11_muted());
    } else {
        gfx_text_ui(ax, ty + 2, "Aucune image", w11_muted());
    }

    gfx_text_ui_ellipsis(x + 20, y + h - 22,
                         "R : rectangle  W : fenêtre active  F : plein écran  D : délai  Entrée : capturer",
                         w - 40, w11_muted());
}
