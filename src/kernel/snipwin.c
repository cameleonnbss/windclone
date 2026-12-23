/* WindClone — Outil Capture d'écran.
 *
 * A real window around the region capturer: choose Rectangle, Fenêtre active
 * or Plein écran, optionally wait 3 seconds, then capture. Images are written
 * as PNG under /Images/Captures by snip_save_region() and the saved path is
 * copied to the shared text clipboard.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "snipwin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "desktop.h"

static int active;
static int mode;          /* 0 rectangle, 1 fenetre active, 2 plein ecran */
static int delay_on;
static int counting;
static uint64_t countdown_end;
static int saved_count;
static char status[128];

#define C_INK    gfx_rgb(0x1A, 0x1A, 0x1A)
#define C_MUTED  gfx_rgb(0x5C, 0x5C, 0x5C)
#define C_ACCENT gfx_rgb(0x00, 0x67, 0xC0)
#define C_CARD   gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_EDGE   gfx_rgb(0xDD, 0xE1, 0xE6)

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
    char b[110];
    int n = 0;
    const char *pre = "Enregistre : ";
    for (int i = 0; pre[i] && n < 100; i++) b[n++] = pre[i];
    for (int i = 0; path && path[i] && n < 124; i++) b[n++] = path[i];
    b[n] = '\0';
    scopy(status, (int)sizeof status, b);
    serial_write("snipwin: saved ");
    serial_write(path ? path : "");
    serial_write(" ");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write(" (copie presse-papiers)\n");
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
    if (in_rect(cx, cy, 24, 44, 164, 44)) {
        mode = 0; counting = 0;
        serial_write("snipwin: mode rectangle\n");
        return;
    }
    if (in_rect(cx, cy, 198, 44, 164, 44)) {
        mode = 1; counting = 0;
        serial_write("snipwin: mode active\n");
        return;
    }
    if (in_rect(cx, cy, 372, 44, 164, 44)) {
        mode = 2; counting = 0;
        serial_write("snipwin: mode fullscreen\n");
        return;
    }
    if (in_rect(cx, cy, 24, 104, 164, 36)) {
        delay_on = !delay_on;
        serial_write(delay_on ? "snipwin: delay on\n" : "snipwin: delay off\n");
        return;
    }
    if (in_rect(cx, cy, 24, 156, 512, 48)) launch_capture();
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

static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }

void snipwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF6, 0xFA));

    text(x + 24, y + 4, "Outil Capture d'écran", C_INK);
    text(x + 24, y + 20, "Choisissez une zone, puis capturez. Les images vont dans /Images/Captures.", C_MUTED);

    static const char *const labels[3] = { "Rectangle", "Fenêtre active", "Plein écran" };
    static const char *const descs[3] = { "Glisser une zone", "Cliquer une fenêtre", "Tout l'écran" };
    for (int i = 0; i < 3; i++) {
        int bx = x + 24 + i * 174;
        int by = y + 44;
        int sel = (mode == i);
        gfx_round_rect(bx, by, 164, 44, 6, sel ? gfx_rgb(0xDC, 0xE9, 0xF8) : C_CARD);
        gfx_round_rect(bx, by, 164, 44, 6, sel ? C_ACCENT : C_EDGE);
        gfx_round_rect(bx + 1, by + 1, 162, 42, 5, sel ? gfx_rgb(0xDC, 0xE9, 0xF8) : C_CARD);
        text(bx + 10, by + 8, labels[i], sel ? gfx_rgb(0x00, 0x40, 0x80) : C_INK);
        text(bx + 10, by + 24, descs[i], C_MUTED);
    }

    int dx = x + 24, dy = y + 104;
    gfx_round_rect(dx, dy, 164, 36, 6, delay_on ? gfx_rgb(0xDC, 0xE9, 0xF8) : C_CARD);
    gfx_round_rect(dx, dy, 164, 36, 6, delay_on ? C_ACCENT : C_EDGE);
    gfx_round_rect(dx + 1, dy + 1, 162, 34, 5, delay_on ? gfx_rgb(0xDC, 0xE9, 0xF8) : C_CARD);
    text(dx + 12, dy + 11, delay_on ? "Délai 3 s : OUI" : "Délai 3 s : NON",
         delay_on ? gfx_rgb(0x00, 0x40, 0x80) : C_INK);

    int bx = x + 24, by = y + 156;
    gfx_round_rect(bx, by, 512, 48, 8, C_ACCENT);
    const char *bl = counting ? "Capture programmée..." : "Capturer";
    text(bx + (512 - gfx_text_ui_width(bl)) / 2, by + 16, bl, gfx_rgb(0xFF, 0xFF, 0xFF));

    int sy = y + 224;
    if (counting) {
        uint64_t now = timer_ticks();
        int left_s = now >= countdown_end ? 0 : (int)((countdown_end - now + 99) / 100);
        char line[64];
        int n = 0;
        const char *p = "Capture dans ";
        while (*p) line[n++] = *p++;
        line[n++] = (char)('0' + (left_s > 9 ? 9 : left_s));
        const char *q = " s... (Echap pour annuler)";
        while (*q) line[n++] = *q++;
        line[n] = '\0';
        text(x + 24, sy, line, C_ACCENT);
    } else {
        text(x + 24, sy, status[0] ? status : "Aucune capture pour le moment.", status[0] ? C_INK : C_MUTED);
    }
    if (saved_count > 0) {
        char c[40]; int n = 0;
        const char *p = "Captures enregistrées : ";
        while (*p) c[n++] = *p++;
        c[n++] = (char)('0' + saved_count % 10);
        c[n] = '\0';
        text(x + 24, sy + 22, c, C_MUTED);
    }
    text(x + 24, y + h - 30,
         "R : rectangle  W : fenêtre active  F : plein écran  D : délai  Entrée : capturer  Q : fermer",
         C_MUTED);
}
