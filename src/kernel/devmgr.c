/* WindClone — Gestionnaire de périphériques.
 *
 * A windowed device list grouped by category, with a properties panel
 * (name, driver, state) and disable/enable actions. Disabling the network
 * card really cuts the network, disabling the audio controller really mutes
 * the mixer, and disabling the display applies the high-contrast mode.
 */
#include <stdint.h>
#include "devmgr.h"
#include "gfx.h"
#include "serial.h"
#include "settings.h"
#include "string.h"

#define DM_SIDE 240

enum { DS_OK = 0, DS_OFF = 1, DS_ERR = 2 };
enum { FX_NONE = 0, FX_DISPLAY, FX_NET, FX_AUDIO };

struct dm_dev {
    const char *id;
    const char *name;
    const char *cat;
    const char *driver;
    int state;
    int fx;
    int row_y;      /* top of the row relative to client y */
};

static struct dm_dev devs[] = {
    { "display-main", "Ecran principal",      "Affichage", "windclone-gfx 1.0", DS_OK,  FX_DISPLAY, 52  },
    { "keyboard-ps2", "Clavier PS/2",         "Clavier",   "ps2kbd 1.0",        DS_OK,  FX_NONE,    102 },
    { "mouse-ps2",    "Souris PS/2",          "Clavier",   "ps2mouse 1.0",      DS_OK,  FX_NONE,    126 },
    { "net-e1000",    "Carte reseau e1000",   "Reseau",    "e1000 2.1",         DS_OK,  FX_NET,     178 },
    { "storage-ahci", "Disque AHCI",          "Stockage",  "ahci 1.0",          DS_OK,  FX_NONE,    230 },
    { "storage-usb",  "Disque amovible USB",  "Stockage",  "usb-storage 1.0",   DS_OK,  FX_NONE,    254 },
    { "audio-hda",    "Controleur audio HD",  "Audio",     "hdaudio 1.0",       DS_OK,  FX_AUDIO,   306 },
    { "usb-audio",    "Haut-parleurs USB",    "Audio",     "usb-audio absent",  DS_ERR, FX_NONE,    330 }
};
#define DM_NDEV ((int)(sizeof devs / sizeof devs[0]))

static int active;
static int sel;
static int prev_volume = 70;
static int opened_once;

static const char *state_token(int st)
{
    return st == DS_OK ? "ok" : (st == DS_OFF ? "disabled" : "error");
}

static const char *state_label(int st)
{
    return st == DS_OK ? "Fonctionne correctement" :
           (st == DS_OFF ? "Desactive" : "Erreur (code 10)");
}

static uint32_t state_color(int st)
{
    return st == DS_OK ? gfx_rgb(0x0F, 0x7B, 0x0F) :
           (st == DS_OFF ? gfx_rgb(0x8A, 0x6D, 0x00) : gfx_rgb(0xC4, 0x2B, 0x1C));
}

static void dm_props_log(void)
{
    if (sel < 0 || sel >= DM_NDEV) return;
    struct dm_dev *d = &devs[sel];
    serial_write("devmgr: properties id=");
    serial_write(d->id);
    serial_write(" name=");
    serial_write(d->name);
    serial_write(" driver=");
    serial_write(d->driver);
    serial_write(" state=");
    serial_write(state_token(d->state));
    serial_write("\n");
    if (d->state == DS_ERR) {
        serial_write("devmgr: error ");
        serial_write(d->id);
        serial_write("\n");
    }
}

static void dm_select(int i)
{
    if (i < 0 || i >= DM_NDEV) return;
    sel = i;
    serial_write("devmgr: select ");
    serial_write(devs[sel].id);
    serial_write("\n");
    dm_props_log();
}

static void dm_disable(int i)
{
    struct dm_dev *d = &devs[i];
    if (d->state == DS_OFF) return;
    d->state = DS_OFF;
    serial_write("devmgr: disable ");
    serial_write(d->id);
    serial_write("\n");
    if (d->fx == FX_NET) {
        if (settings_net_enabled()) settings_toggle_net();
        serial_write("devmgr: effect net off\n");
    } else if (d->fx == FX_AUDIO) {
        int v = settings_volume();
        if (v > 0) prev_volume = v;
        settings_set_volume(0);
        serial_write("devmgr: effect audio muted\n");
    } else if (d->fx == FX_DISPLAY) {
        gfx_set_contrast(1);
        serial_write("devmgr: effect display contrast on\n");
    }
    dm_props_log();
}

static void dm_enable(int i)
{
    struct dm_dev *d = &devs[i];
    if (d->state == DS_OK) return;
    d->state = DS_OK;
    serial_write("devmgr: enable ");
    serial_write(d->id);
    serial_write("\n");
    if (d->fx == FX_NET) {
        if (!settings_net_enabled()) settings_toggle_net();
        serial_write("devmgr: effect net on\n");
    } else if (d->fx == FX_AUDIO) {
        settings_set_volume(prev_volume > 0 ? prev_volume : 70);
        serial_write("devmgr: effect audio restored\n");
    } else if (d->fx == FX_DISPLAY) {
        gfx_set_contrast(0);
        serial_write("devmgr: effect display contrast off\n");
    }
    dm_props_log();
}

void devmgr_open(void)
{
    active = 1;
    if (!opened_once) {
        opened_once = 1;
        int errs = 0;
        for (int i = 0; i < DM_NDEV; i++) if (devs[i].state == DS_ERR) errs++;
        serial_write("devmgr: devices ");
        serial_write_dec((uint64_t)DM_NDEV);
        serial_write(" errors=");
        serial_write_dec((uint64_t)errs);
        serial_write("\n");
    }
    serial_write("devmgr: opened\n");
    if (sel < 0 || sel >= DM_NDEV) sel = 0;
    dm_props_log();
}

int devmgr_active(void) { return active; }

void devmgr_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("devmgr: closed\n");
}

void devmgr_tick(void) {}

void devmgr_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_fill(x, y, DM_SIDE, h, gfx_rgb(0xEC, 0xF0, 0xF5));
    gfx_fill(x + DM_SIDE - 1, y, 1, h, gfx_rgb(0xDD, 0xDD, 0xDD));

    gfx_text_ui_bold(x + 14, y + 12, "Gestionnaire de peripheriques", gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_text_ui(x + 14, y + 30, "Categories et appareils", gfx_rgb(0x66, 0x66, 0x66));

    /* Category headings. */
    static const struct { const char *name; int dy; } cats[] = {
        { "Affichage", 34 }, { "Clavier", 84 }, { "Reseau", 160 },
        { "Stockage", 212 }, { "Audio", 288 }
    };
    for (int c = 0; c < 5; c++)
        gfx_text_ui_bold(x + 14, y + cats[c].dy, cats[c].name, gfx_rgb(0x4A, 0x4A, 0x4A));

    for (int i = 0; i < DM_NDEV; i++) {
        int ry = y + devs[i].row_y;
        uint32_t bg = (i == sel) ? gfx_rgb(0xDC, 0xE9, 0xF8) :
                      (i == sel ? gfx_rgb(0xE3, 0xEE, 0xFA) : gfx_rgb(0xEC, 0xF0, 0xF5));
        if (i == sel) {
            gfx_round_rect(x + 6, ry, DM_SIDE - 12, 22, 3, bg);
            gfx_fill(x + 6, ry, 3, 22, gfx_rgb(0x00, 0x67, 0xC0));
        }
        uint32_t fg = devs[i].state == DS_OFF ? gfx_rgb(0x88, 0x88, 0x88) :
                      (devs[i].state == DS_ERR ? gfx_rgb(0xB0, 0x1E, 0x12) : gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui_ellipsis(x + 14, ry + 4, devs[i].name, DM_SIDE - 44, fg);
        if (devs[i].state == DS_ERR)
            gfx_text_ui_bold(x + DM_SIDE - 26, ry + 4, "!", gfx_rgb(0xC4, 0x2B, 0x1C));
        else if (devs[i].state == DS_OFF)
            gfx_text_ui_bold(x + DM_SIDE - 26, ry + 4, "-", gfx_rgb(0x8A, 0x6D, 0x00));
    }

    int px = x + DM_SIDE + 20;
    int pw = w - DM_SIDE - 40;
    if (pw < 260) pw = 260;
    gfx_text_ui_bold(px, y + 14, "Proprietes du peripherique", gfx_rgb(0x1A, 0x1A, 0x1A));

    if (sel >= 0 && sel < DM_NDEV) {
        struct dm_dev *d = &devs[sel];
        gfx_round_rect(px, y + 44, pw, 190, 6, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_round_rect(px, y + 44, pw, 190, 6, gfx_rgb(0xDD, 0xDD, 0xDD));
        gfx_text_ui(px + 16, y + 58, "Nom", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_bold(px + 130, y + 58, d->name, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 86, "Categorie", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui(px + 130, y + 86, d->cat, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 114, "Pilote", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui(px + 130, y + 114, d->driver, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 142, "Etat", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_bold(px + 130, y + 142, state_label(d->state), state_color(d->state));
        if (d->state == DS_ERR)
            gfx_text_ui(px + 16, y + 176,
                        "Ce peripherique signale une erreur. Desactivez-le puis reactivez-le.",
                        gfx_rgb(0xB0, 0x1E, 0x12));
        else if (d->state == DS_OFF)
            gfx_text_ui(px + 16, y + 176,
                        "Peripherique desactive : aucune fonction n'est assuree.",
                        gfx_rgb(0x8A, 0x6D, 0x00));
        else
            gfx_text_ui(px + 16, y + 176,
                        "Le peripherique fonctionne et repond aux commandes.",
                        gfx_rgb(0x0F, 0x7B, 0x0F));

        int bx = px, by = y + 254, bw = 150, bh = 34;
        uint32_t bbg = (d->state == DS_OFF) ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xE8, 0xE8, 0xE8);
        uint32_t bfg = (d->state == DS_OFF) ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
        gfx_round_rect(bx, by, bw, bh, 4, bbg);
        if (d->state != DS_OFF) gfx_round_rect(bx, by, bw, bh, 4, gfx_rgb(0x99, 0x99, 0x99));
        gfx_text_ui_bold(bx + 22, by + 9, d->state == DS_OFF ? "Reactiver" : "Desactiver", bfg);

        gfx_text_ui(px, y + 312, "Effet reel : Reseau = coupe/retablit le reseau ; Audio = muet/restaure le volume ; Affichage = contraste eleve.",
                    gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui(px, y + 336, "Selectionnez un peripherique a gauche, puis Desactiver ou Reactiver.",
                    gfx_rgb(0x66, 0x66, 0x66));
    }
}

void devmgr_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)ww; (void)wh;
    if (!active) return;
    int x = wx, y = wy;
    if (mx >= x && mx < x + DM_SIDE) {
        for (int i = 0; i < DM_NDEV; i++) {
            int ry = y + devs[i].row_y;
            if (my >= ry && my < ry + 22) { dm_select(i); return; }
        }
    }
    if (sel < 0 || sel >= DM_NDEV) return;
    int px = x + DM_SIDE + 20;
    int by = y + 254;
    if (mx >= px && mx < px + 150 && my >= by && my < by + 34) {
        if (devs[sel].state == DS_OFF) dm_enable(sel);
        else dm_disable(sel);
    }
}

void devmgr_key(int ch)
{
    if (!active) return;
    if (ch == 27 || ch == 'q' || ch == 'Q') { devmgr_close(); return; }
    if (ch == 'd' || ch == 'D') {
        if (sel >= 0 && sel < DM_NDEV) {
            if (devs[sel].state == DS_OFF) dm_enable(sel); else dm_disable(sel);
        }
    }
}
