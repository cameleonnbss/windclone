/* WindClone — Reinitialisation de Windows (Conserver mes fichiers / Tout
 * supprimer) : choix, confirmation, progression reelle et redemarrage propre.
 * Voir resetwin.h. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "resetwin.h"
#include "gfx.h"
#include "vfs.h"
#include "tmpfs.h"
#include "serial.h"
#include "power.h"
#include "disk.h"
#include "state.h"
#include "string.h"

#define RW_IDLE 0
#define RW_CHOICE 1
#define RW_CONFIRM 2
#define RW_PROGRESS 3

static int rw_state = RW_IDLE;
static int rw_mode = 0; /* 0 keep files, 1 erase all */
static int rw_total = 0;
static int rw_done = 0;
static int rw_tick = 0;
static int rw_removed = 0;

static int rw_starts(const char *s, const char *p)
{
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

/* Files kept by "Conserver mes fichiers": user data only. */
static int rw_keep_name(const char *n)
{
    static const char *const keep[] = {
        "Users/", "Users", "Documents", "Pictures", "Music", "Videos",
        "Downloads", "Desktop"
    };
    for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++)
        if (rw_starts(n, keep[i])) return 1;
    return 0;
}

static int rw_deletable(const char *name)
{
    if (name[0] == '\0') return 0;
    for (const char *p = name; *p; p++)
        if (*p == '/') return 0; /* nested: removed with its parent tree */
    if (rw_mode == 0 && rw_keep_name(name)) return 0;
    return 1;
}

static int rw_scan_deletable(void)
{
    int n = 0;
    for (unsigned i = 0; i < 512; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) != 0) break;
        if (rw_deletable(de.name)) n++;
    }
    return n;
}

static void rw_start(int mode)
{
    rw_mode = mode;
    rw_done = 0;
    rw_removed = 0;
    rw_tick = 0;
    rw_total = rw_scan_deletable();
    rw_state = RW_PROGRESS;
    serial_write("reset: progress start mode=");
    serial_write(mode ? "erase" : "keep");
    serial_write(" items=");
    serial_write_dec((uint64_t)rw_total);
    serial_write("\n");
}

/* One deletion step; returns 1 when the reset is complete. */
static int rw_step(void)
{
    for (unsigned i = 0; i < 512; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) != 0) break;
        if (!rw_deletable(de.name)) continue;
        char path[96];
        int pn = 0;
        path[pn++] = '/';
        for (int k = 0; de.name[k] && pn < 94; k++) path[pn++] = de.name[k];
        path[pn] = '\0';
        int r = (de.flags & WC_ENTRY_DIR) ? (int)vfs_remove_tree(path)
                                          : (int)vfs_remove(path);
        if (r == 0) {
            rw_removed++;
            rw_done++;
        }
        break;
    }
    if (rw_done > rw_total) rw_done = rw_total;
    return rw_done >= rw_total;
}

static void rw_finish(void)
{
    /* Make sure the settings file cannot survive a reset in either mode. */
    if (rw_mode == 0) {
        if (vfs_remove("/settings.ini") == 0) rw_removed++;
        state_save("/settings.ini", "", 0);
    }
    disk_save();
    serial_write("reset: progress ");
    serial_write_dec((uint64_t)rw_done);
    serial_write("/");
    serial_write_dec((uint64_t)rw_total);
    serial_write(" mode=");
    serial_write(rw_mode ? "erase" : "keep");
    serial_write("\n");
    serial_write("reset: done mode=");
    serial_write(rw_mode ? "erase" : "keep");
    serial_write(" removed=");
    serial_write_dec((uint64_t)rw_removed);
    serial_write(" kept=");
    serial_write_dec((uint64_t)(rw_total - rw_done));
    serial_write(" reboot=now\n");
    rw_state = RW_IDLE;
    serial_write("reset: reboot\n");
    power_reboot();
}

static void rw_button(int bx, int by, int bw, int bh, const char *label,
                      int primary)
{
    gfx_round_rect(bx, by, bw, bh, 6,
                   primary ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xE6, 0xE6, 0xE6));
    gfx_text_ui(bx + (bw - gfx_text_ui_width(label)) / 2, by + 8, label,
                primary ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
}

static int rw_box(int mx, int my, int bx, int by, int bw, int bh)
{
    return mx >= bx && mx < bx + bw && my >= by && my < by + bh;
}

void resetwin_reset(void)
{
    rw_state = RW_IDLE;
}

void resetwin_open(void)
{
    rw_state = RW_CHOICE;
    rw_mode = 0;
    serial_write("reset: dialog opened\n");
}

int resetwin_active(void) { return rw_state != RW_IDLE; }

void resetwin_draw(int x, int y, int w, int h)
{
    if (rw_state == RW_IDLE) {
        int bw = 210, bh = 28;
        int bx = x + w - bw - 20, by = y + h - 46;
        rw_button(bx, by, bw, bh, "Reinitialiser ce PC", 0);
        return;
    }
    /* Full-window scrim over the content page. */
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    int pw = 460, px = x + (w - pw) / 2;
    int py = y + 40;
    if (rw_state == RW_CHOICE) {
        gfx_text_ui_bold(px, py, "Reinitialiser ce PC", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px, py + 26, "Choisissez comment reinitialiser le PC installe.",
                    gfx_rgb(0x44, 0x44, 0x44));
        gfx_round_rect(px, py + 60, pw, 74, 8, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_text_ui_bold(px + 14, py + 72, "Conserver mes fichiers", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 14, py + 96, "Retire les reglages et applications, garde vos fichiers.",
                    gfx_rgb(0x66, 0x66, 0x66));
        gfx_round_rect(px, py + 150, pw, 74, 8, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_text_ui_bold(px + 14, py + 162, "Tout supprimer", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 14, py + 186, "Efface tous les fichiers et reglages du magasin.",
                    gfx_rgb(0x66, 0x66, 0x66));
        rw_button(px, py + 250, 110, 32, "Annuler", 0);
    } else if (rw_state == RW_CONFIRM) {
        gfx_text_ui_bold(px, py, rw_mode ? "Tout supprimer ?" : "Conserver mes fichiers ?",
                         gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px, py + 30,
                    rw_mode ? "Tous les fichiers du magasin seront effaces."
                            : "Les reglages seront remis a zero, vos fichiers restent.",
                    gfx_rgb(0x44, 0x44, 0x44));
        gfx_text_ui(px, py + 56, "Le PC redemarre automatiquement a la fin.",
                    gfx_rgb(0x44, 0x44, 0x44));
        rw_button(px, py + 120, 150, 34, "Reinitialiser", 1);
        rw_button(px + 170, py + 120, 110, 34, "Annuler", 0);
    } else {
        gfx_text_ui_bold(px, py, "Reinitialisation en cours", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px, py + 28, rw_mode ? "Mode : Tout supprimer" : "Mode : Conserver mes fichiers",
                    gfx_rgb(0x00, 0x67, 0xC0));
        int bw = pw, bh = 14;
        int fill = rw_total > 0 ? (bw * rw_done) / rw_total : bw;
        if (fill > bw) fill = bw;
        gfx_round_rect(px, py + 70, bw, bh, 4, gfx_rgb(0xDD, 0xDD, 0xDD));
        if (fill > 0) gfx_round_rect(px, py + 70, fill, bh, 4, gfx_rgb(0x00, 0x67, 0xC0));
        char prog[32];
        int n = 0;
        for (const char *p = "Progression : "; *p; p++) prog[n++] = *p;
        char t[16]; int ti = 0; int v = rw_done;
        if (!v) t[ti++] = '0';
        while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
        while (ti > 0) prog[n++] = t[--ti];
        prog[n++] = '/';
        ti = 0; v = rw_total;
        if (!v) t[ti++] = '0';
        while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
        while (ti > 0) prog[n++] = t[--ti];
        prog[n] = '\0';
        gfx_text_ui(px, py + 96, prog, gfx_rgb(0x44, 0x44, 0x44));
        gfx_text_ui(px, py + 124, "Ne mettez pas le PC hors tension.", gfx_rgb(0x66, 0x66, 0x66));
        /* Advance the real deletion work a few frames at a time. */
        if (++rw_tick >= 6) {
            rw_tick = 0;
            if (rw_step()) {
                rw_finish();
                return;
            }
            serial_write("reset: progress ");
            serial_write_dec((uint64_t)rw_done);
            serial_write("/");
            serial_write_dec((uint64_t)rw_total);
            serial_write(" mode=");
            serial_write(rw_mode ? "erase" : "keep");
            serial_write("\n");
        }
    }
}

int resetwin_click(int mx, int my, int x, int y, int w, int h)
{
    if (rw_state == RW_IDLE) {
        int bw = 210, bh = 28;
        int bx = x + w - bw - 20, by = y + h - 46;
        if (!rw_box(mx, my, bx, by, bw, bh)) return 0;
        if (my < y + 24 || my >= y + h) return 0;
        /* The action bar at y+342 keeps priority only outside the button. */
        resetwin_open();
        return 1;
    }
    int pw = 460, px = x + (w - pw) / 2;
    int py = y + 40;
    if (rw_state == RW_CHOICE) {
        if (rw_box(mx, my, px, py + 60, pw, 74)) {
            rw_mode = 0;
            rw_state = RW_CONFIRM;
            serial_write("reset: choose keep\n");
            return 1;
        }
        if (rw_box(mx, my, px, py + 150, pw, 74)) {
            rw_mode = 1;
            rw_state = RW_CONFIRM;
            serial_write("reset: choose erase\n");
            return 1;
        }
        if (rw_box(mx, my, px, py + 250, 110, 32)) {
            rw_state = RW_IDLE;
            serial_write("reset: cancel\n");
            return 1;
        }
        return 1;
    }
    if (rw_state == RW_CONFIRM) {
        if (rw_box(mx, my, px, py + 120, 150, 34)) {
            serial_write("reset: confirm mode=");
            serial_write(rw_mode ? "erase" : "keep");
            serial_write("\n");
            rw_start(rw_mode);
            return 1;
        }
        if (rw_box(mx, my, px + 170, py + 120, 110, 34)) {
            rw_state = RW_CHOICE;
            serial_write("reset: back\n");
            return 1;
        }
        return 1;
    }
    return 1;
}

int resetwin_key(int ch)
{
    if (rw_state == RW_IDLE) return 0;
    if (rw_state == RW_CHOICE && (ch == 27 || ch == 'q' || ch == 'Q')) {
        rw_state = RW_IDLE;
        serial_write("reset: cancel\n");
        return 1;
    }
    if (rw_state == RW_CONFIRM && (ch == 27 || ch == 'q' || ch == 'Q')) {
        rw_state = RW_CHOICE;
        serial_write("reset: back\n");
        return 1;
    }
    return 1; /* modal: no other key reaches the page */
}
