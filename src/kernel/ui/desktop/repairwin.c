/* WindClone — Reparation du disque depuis les Parametres (page SYSTEME).
 * Verification et reparation du systeme de fichiers du magasin (meme operation
 * que la touche F de la console de recuperation), resultat affiche et journalise.
 * Voir repairwin.h. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "repairwin.h"
#include "gfx.h"
#include "disk.h"
#include "serial.h"

static int rp_result = 0;   /* 0 idle, 1 result shown */
static int rp_kept = 0;     /* files kept, -1 on failure */

static int rp_box(int mx, int my, int bx, int by, int bw, int bh)
{
    return mx >= bx && mx < bx + bw && my >= by && my < by + bh;
}

void repairwin_reset(void)
{
    rp_result = 0;
}

static void rp_run(void)
{
    serial_write("repair: start device=store\n");
    int kept = disk_recovery_fsck();
    rp_kept = kept;
    if (kept < 0) {
        serial_write("repair: result status=error files=0\n");
    } else {
        serial_write("repair: result status=ok files=");
        serial_write_dec((uint64_t)kept);
        serial_write("\n");
    }
    rp_result = 1;
}

static void rp_button(int bx, int by, int bw, int bh, const char *label,
                      int primary)
{
    gfx_round_rect(bx, by, bw, bh, 6,
                   primary ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xE6, 0xE6, 0xE6));
    gfx_text_ui(bx + (bw - gfx_text_ui_width(label)) / 2, by + 8, label,
                primary ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
}

static void rp_str(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void rp_append_num(char *d, int cap, int v)
{
    int n = 0;
    while (n < cap - 1 && d[n]) n++;
    char t[16];
    int ti = 0;
    if (v < 0) { if (n < cap - 1) d[n++] = '-'; v = -v; }
    if (v == 0) t[ti++] = '0';
    while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && n < cap - 1) d[n++] = t[--ti];
    d[n] = '\0';
}

void repairwin_draw(int x, int y, int w, int h)
{
    if (!rp_result) {
        int bw = 190, bh = 28;
        int bx = x + w - 210 - 20 - bw - 10, by = y + h - 46;
        rp_button(bx, by, bw, bh, "Reparer le disque", 0);
        return;
    }
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    int pw = 460, px = x + (w - pw) / 2;
    int py = y + 40;
    gfx_text_ui_bold(px, py, "Reparation du disque", gfx_rgb(0x1A, 0x1A, 0x1A));
    char msg[96];
    if (rp_kept < 0) {
        rp_str(msg, sizeof msg, "Echec : aucun disque ou magasin trouve.");
        gfx_text_ui(px, py + 34, msg, gfx_rgb(0xB0, 0x20, 0x20));
    } else {
        rp_str(msg, sizeof msg, "Systeme de fichiers verifie et repare. Fichiers valides : ");
        rp_append_num(msg, sizeof msg, rp_kept);
        gfx_text_ui(px, py + 34, msg, gfx_rgb(0x10, 0x7C, 0x10));
        gfx_text_ui(px, py + 58, "Entrees corrompues retirees ou index reecrit proprement.", gfx_rgb(0x44, 0x44, 0x44));
    }
    gfx_text_ui(px, py + 86, "Resultat journalise sous repair: result.", gfx_rgb(0x66, 0x66, 0x66));
    rp_button(px, py + 130, 130, 34, "Fermer", 1);
}

int repairwin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!rp_result) {
        int bw = 190, bh = 28;
        int bx = x + w - 210 - 20 - bw - 10, by = y + h - 46;
        if (!rp_box(mx, my, bx, by, bw, bh)) return 0;
        rp_run();
        return 1;
    }
    int pw = 460, px = x + (w - pw) / 2;
    int py = y + 40;
    if (rp_box(mx, my, px, py + 130, 130, 34)) {
        rp_result = 0;
        serial_write("repair: dialog closed\n");
        return 1;
    }
    return 1;
}

int repairwin_key(int ch)
{
    if (!rp_result) return 0;
    if (ch == 27 || ch == 'q' || ch == 'Q' || ch == '\n' || ch == ' ') {
        rp_result = 0;
        serial_write("repair: dialog closed\n");
        return 1;
    }
    return 1;
}
