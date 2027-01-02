/* WindClone — page Systeme complete et reelle.
 *
 * Toutes les valeurs viennent du systeme en cours : /etc/version pour la
 * version, /var/log/update.log pour la date de la derniere mise a jour,
 * volume_get / pmm pour l'espace disque et la memoire, settings.ini pour le
 * nom de la machine. Le bouton Verifier les mises a jour ouvre l'ecran de
 * mise a jour reel (winupdate_ui_run).
 * SPDX-License-Identifier: MIT */
#include "windist.h"
#include "winupdate.h"
#include "winupdate_internal.h"
#include "gfx.h"
#include "keyboard.h"
#include "mouse.h"
#include "serial.h"
#include "io.h"
#include "disk.h"
#include "pmm.h"
#include "state.h"
#include "sysinfo.h"

static int ws_len(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void ws_cp(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void ws_ap(char *d, int cap, const char *s)
{
    int n = ws_len(d);
    while (s && *s && n < cap - 1) d[n++] = *s++;
    d[n] = '\0';
}
static void ws_dec(char *d, int cap, unsigned long v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && ws_len(d) < cap - 1) { int l = ws_len(d); d[l] = t[--n]; d[l + 1] = '\0'; }
}
static void ws_size(char *out, int cap, unsigned long long bytes)
{
    out[0] = '\0';
    if (bytes >= 1024ULL * 1024ULL) {
        unsigned long long mo = bytes / (1024ULL * 1024ULL);
        ws_dec(out, cap, (unsigned long)mo);
        ws_ap(out, cap, " Mo");
    } else {
        ws_dec(out, cap, (unsigned long)(bytes / 1024ULL));
        ws_ap(out, cap, " Ko");
    }
}

int winsys_version(char *out, int cap)
{
    char b[48];
    int n = wu_store_read("etc/version", (uint8_t *)b, (int)sizeof b - 1);
    int src = 0;
    if (n > 0) {
        b[n] = '\0';
        while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) b[--n] = '\0';
        if (n > 0) src = 1;
    }
    if (src) ws_cp(out, cap, b);
    else ws_cp(out, cap, wc_version());
    return src;
}

int winsys_machine_name(char *out, int cap)
{
    static char b[1024];
    int n = wu_store_read("settings.ini", (uint8_t *)b, (int)sizeof b - 1);
    if (n > 0) {
        b[n] = '\0';
        int i = 0;
        while (i < n) {
            int j = i;
            while (j < n && b[j] != '\n' && b[j] != '\r') j++;
            if (j - i > 7 && b[i] == 'd' && b[i + 1] == 'e' && b[i + 2] == 'v' &&
                b[i + 3] == 'i' && b[i + 4] == 'c' && b[i + 5] == 'e' && b[i + 6] == '=') {
                int k = i + 7, o = 0;
                while (k < j && o < cap - 1) out[o++] = b[k++];
                out[o] = '\0';
                if (o > 0) return o;
            }
            i = j + 1;
        }
    }
    ws_cp(out, cap, "WINDCLONE-PC");
    return ws_len(out);
}

/* Derniere date [AAAA-MM-JJ HH:MM] trouvee dans /var/log/update.log. */
int winsys_last_update(char *out, int cap)
{
    wu_journal_load();
    int found = -1;
    for (int i = 0; i + 19 <= wu_jlen; i++) {
        const char *p = wu_jbuf + i;
        if (p[0] == '[' && p[5] == '-' && p[8] == '-' && p[11] == ' ' &&
            p[14] == ':' && p[17] == ']' &&
            p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9' &&
            p[3] >= '0' && p[3] <= '9' && p[4] >= '0' && p[4] <= '9' &&
            p[6] >= '0' && p[6] <= '9' && p[7] >= '0' && p[7] <= '9' &&
            p[9] >= '0' && p[9] <= '9' && p[10] >= '0' && p[10] <= '9' &&
            p[12] >= '0' && p[12] <= '9' && p[13] >= '0' && p[13] <= '9' &&
            p[15] >= '0' && p[15] <= '9' && p[16] >= '0' && p[16] <= '9')
            found = i;
    }
    if (found < 0) { ws_cp(out, cap, "aucune"); return 0; }
    int o = 0;
    for (int k = 1; k < 17 && o < cap - 1; k++) out[o++] = wu_jbuf[found + k];
    out[o] = '\0';
    return 1;
}

void winsys_check_updates(void)
{
    serial_write("winsys: bouton Verifier les mises a jour -> ecran Mise a jour reel\n");
    winupdate_ui_run();
}

static uint32_t ws_bg(void) { return gfx_rgb(0x0B, 0x1B, 0x33); }

void winsys_page(int x, int y, int w, int h, int mx, int my)
{
    static int logged;
    uint32_t ink = gfx_rgb(0xFF, 0xFF, 0xFF);
    uint32_t mut = gfx_rgb(0xB8, 0xC8, 0xE0);
    uint32_t grn = gfx_rgb(0x9C, 0xE8, 0x9C);
    char ver[40], dev[48], upd[32], line[192], a[32], b[32], c[32];
    int vsrc = winsys_version(ver, (int)sizeof ver);
    int usrc = winsys_last_update(upd, (int)sizeof upd);
    winsys_machine_name(dev, (int)sizeof dev);
    unsigned long long dtot = 0, dfree = 0;
    int nv = volume_count();
    for (int i = 0; i < nv && i < 8; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) == 0) {
            dtot += v.total_bytes;
            dfree += v.free_bytes;
        }
    }
    if (dfree > dtot) dfree = dtot;
    unsigned long long dused = dtot - dfree;
    unsigned long long mtot = pmm_total_bytes();
    unsigned long long mfree = pmm_free_bytes();
    if (mfree > mtot) mfree = mtot;
    unsigned long long mused = mtot - mfree;
    if (!logged || 1) {
        logged = 1;
        serial_write("winsys: page systeme version=");
        serial_write(ver);
        serial_write(" source=");
        serial_write(vsrc ? "etc/version" : "compilee");
        serial_write(" device=");
        serial_write(dev);
        serial_write(" derniere_maj=");
        serial_write(upd);
        serial_write(" maj_source=");
        serial_write(usrc ? "var/log/update.log" : "aucune");
        serial_write(" disque_total=");
        serial_write_dec(dtot);
        serial_write(" disque_libre=");
        serial_write_dec(dfree);
        serial_write(" disque_utilise=");
        serial_write_dec(dused);
        serial_write(" disques=");
        serial_write_dec((uint64_t)nv);
        serial_write(" memoire_totale=");
        serial_write_dec(mtot);
        serial_write(" memoire_libre=");
        serial_write_dec(mfree);
        serial_write(" memoire_utilisee=");
        serial_write_dec(mused);
        serial_write("\n");
    }
    (void)h;
    gfx_fill(x - 28, y - 24, w + 56, 900, ws_bg());
    gfx_text_ui_big(x, y, "Systeme", ink);
    gfx_text_ui(x, y + 46, "WindClone — informations reelles du systeme et de la distribution", mut);

    int cy = y + 88;
    gfx_round_rect(x, cy, w, 310, 8, gfx_rgb(0x12, 0x2A, 0x4E));
    gfx_round_rect(x, cy, w, 310, 8, gfx_rgb(0x2A, 0x4A, 0x78));
    char nl[128];
    ws_cp(nl, (int)sizeof nl, "Nom de la machine (settings.ini) : ");
    ws_ap(nl, (int)sizeof nl, dev);
    gfx_text_ui_bold(x + 22, cy + 20, nl, ink);

    ws_cp(line, (int)sizeof line, "Version du noyau (/etc/version) : ");
    ws_ap(line, (int)sizeof line, ver);
    if (!vsrc) ws_ap(line, (int)sizeof line, " (compilee)");
    gfx_text_ui(x + 22, cy + 52, line, grn);

    ws_cp(line, (int)sizeof line, "Derniere mise a jour (/var/log/update.log) : ");
    ws_ap(line, (int)sizeof line, upd);
    gfx_text_ui(x + 22, cy + 80, line, usrc ? ink : mut);

    ws_size(a, (int)sizeof a, dused);
    ws_size(b, (int)sizeof b, dfree);
    ws_size(c, (int)sizeof c, dtot);
    ws_cp(line, (int)sizeof line, "Espace disque reel : ");
    ws_ap(line, (int)sizeof line, a);
    ws_ap(line, (int)sizeof line, " utilises, ");
    ws_ap(line, (int)sizeof line, b);
    ws_ap(line, (int)sizeof line, " libres sur ");
    ws_ap(line, (int)sizeof line, c);
    gfx_text_ui(x + 22, cy + 108, line, ink);

    ws_size(a, (int)sizeof a, mused);
    ws_size(b, (int)sizeof b, mfree);
    ws_size(c, (int)sizeof c, mtot);
    ws_cp(line, (int)sizeof line, "Memoire reelle : ");
    ws_ap(line, (int)sizeof line, a);
    ws_ap(line, (int)sizeof line, " utilisee, ");
    ws_ap(line, (int)sizeof line, b);
    ws_ap(line, (int)sizeof line, " libre sur ");
    ws_ap(line, (int)sizeof line, c);
    gfx_text_ui(x + 22, cy + 136, line, ink);

    ws_cp(line, (int)sizeof line, "Volumes detectes : ");
    ws_dec(line, (int)sizeof line, (unsigned long)nv);
    ws_ap(line, (int)sizeof line, "   Mode : distribution WindClone");
    gfx_text_ui(x + 22, cy + 164, line, mut);

    int bx = x + 22, by = cy + 226, bw = 310, bh = 40;
    int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
    gfx_round_rect(bx, by, bw, bh, 6, hot ? gfx_rgb(0x3A, 0x8A, 0xD8) : gfx_rgb(0x2A, 0x6A, 0xB0));
    const char *bt = "Verifier les mises a jour";
    gfx_text_ui_bold(bx + (bw - gfx_text_ui_width(bt)) / 2, by + 12, bt, ink);
    gfx_text_ui(x + 22, cy + 280,
                "Le bouton ouvre l'ecran Mise a jour Windows (reel) ; touche V au clavier.",
                mut);

    gfx_text_ui(x, y + 420,
                "Etat de la distribution : option noyau windistui (points restore/, paquets appliques).",
                mut);
}

int winsys_settings_click(int x, int y, int w, int mx, int my)
{
    int cy = y + 88;
    int bx = x + 22, by = cy + 226, bw = 310, bh = 40;
    (void)w;
    if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
        serial_write("winsys: clic bouton Verifier les mises a jour\n");
        winsys_check_updates();
        return 1;
    }
    return 0;
}

void winsys_ui_run(void)
{
    int W = gfx_width(), H = gfx_height();
    serial_write("winsys: ecran Systeme ouvert\n");
    winsys_page(48, 36, W - 96, H - 72, -1, -1);
    gfx_text_ui_bold(48, H - 42,
        "V = verifier les mises a jour   Clic = bouton   Echap/E = continuer", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_flip();
    for (;;) {
        int ch = keyboard_take_char();
        if (mouse_take_press()) {
            int mx = mouse_x(), my = mouse_y();
            if (winsys_settings_click(48, 36, W - 96, mx, my)) {
                winsys_page(48, 36, W - 96, H - 72, mx, my);
                gfx_text_ui_bold(48, H - 42,
                    "V = verifier les mises a jour   Clic = bouton   Echap/E = continuer",
                    gfx_rgb(0xFF, 0xFF, 0xFF));
                gfx_flip();
            }
            continue;
        }
        if (ch < 0) { hlt(); continue; }
        if (ch == 27 || ch == 'e' || ch == 'E') {
            serial_write("winsys: continuer vers le bureau\n");
            return;
        }
        if (ch == 'v' || ch == 'V') {
            wu_status[0] = '\0';
            winsys_check_updates();
            winsys_page(48, 36, W - 96, H - 72, -1, -1);
            gfx_text_ui_bold(48, H - 42,
                "V = verifier les mises a jour   Clic = bouton   Echap/E = continuer",
                gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_flip();
        }
    }
}
