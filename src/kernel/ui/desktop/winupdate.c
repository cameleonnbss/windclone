/* WindClone — ecran plein ecran Mise a jour Windows.
 * SPDX-License-Identifier: MIT */
#include "winupdate.h"
#include "winupdate_internal.h"
#include "gfx.h"
#include "keyboard.h"
#include "serial.h"
#include "io.h"
#include "power.h"
#include "sysinfo.h"

static int slen(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void ap(char *d, int cap, const char *s)
{
    int n = slen(d);
    while (s && *s && n < cap - 1) d[n++] = *s++;
    d[n] = '\0';
}
static void apdec(char *d, int cap, unsigned long v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && slen(d) < cap - 1) { int l = slen(d); d[l] = t[--n]; d[l + 1] = '\0'; }
}

const char *wu_state_label(int st)
{
    switch (st) {
    case ST_APPLYING: return "en cours";
    case ST_INSTALLED: return "installe";
    case ST_FAILED: return "echec";
    default: return "disponible";
    }
}

void wu_draw(void)
{
    int W = gfx_width(), H = gfx_height();
    uint32_t bg = gfx_rgb(0x0B, 0x1B, 0x33);
    uint32_t ink = gfx_rgb(0xFF, 0xFF, 0xFF);
    uint32_t mut = gfx_rgb(0xB8, 0xC8, 0xE0);
    uint32_t grn = gfx_rgb(0x9C, 0xE8, 0x9C);
    uint32_t red = gfx_rgb(0xFF, 0x80, 0x80);
    uint32_t yel = gfx_rgb(0xFF, 0xE0, 0x80);
    gfx_fill(0, 0, W, H, bg);
    gfx_text_ui_big(48, 36, "Mise a jour Windows", ink);
    char line[160];
    line[0] = '\0';
    ap(line, (int)sizeof line, "Version installee : ");
    ap(line, (int)sizeof line, wc_version());
    gfx_text_ui(48, 88, line, grn);

    if (wu_show_notes) {
        wu_notes_load_current();
        gfx_text_ui_bold(48, 132, "Notes de version livrees avec le paquet", ink);
        int y = 168, s = 0, ln = 0;
        for (int i = 0; i <= wu_nlen && y < H - 110; i++) {
            if (i == wu_nlen || wu_notes_buf[i] == '\n') {
                int n = 0; char l[150];
                int j = s;
                while (j < i && n < 148) l[n++] = wu_notes_buf[j++];
                l[n] = '\0';
                if (n > 0) { gfx_text_ui(48, y, l, mut); y += 24; ln++; }
                s = i + 1;
            }
        }
        if (ln == 0) gfx_text_ui(48, 168, "Aucune note de version pour cette version.", mut);
        if (wu_status[0]) {
            uint32_t c = wu_status_kind == 0 ? grn : wu_status_kind == 1 ? red : yel;
            gfx_text_ui_bold(48, H - 96, wu_status, c);
        }
        gfx_text_ui_bold(48, H - 64, "N = retour aux paquets   R = redemarrer   Echap = continuer", ink);
        gfx_flip();
        return;
    }

    if (wu_show_journal) {
        gfx_text_ui_bold(48, 132, "Journal des mises a jour (/var/log/update.log)", ink);
        int y = 168;
        int start = 0, nlines = 0;
        for (int i = 0; i < wu_jlen; i++) if (wu_jbuf[i] == '\n') nlines++;
        int skip = nlines > 18 ? nlines - 18 : 0;
        int seen = 0;
        for (int i = 0; i <= wu_jlen && y < H - 90; i++) {
            if (i == wu_jlen || wu_jbuf[i] == '\n') {
                if (seen++ >= skip) {
                    int n = 0; char l[150];
                    int j = start;
                    while (j < i && n < 148) l[n++] = wu_jbuf[j++];
                    l[n] = '\0';
                    gfx_text_ui(48, y, l[0] ? l : " ", mut);
                    y += 24;
                }
                start = i + 1;
            }
        }
        gfx_text_ui_bold(48, H - 64, "J = retour aux paquets   R = redemarrer   Echap = continuer", ink);
        gfx_flip();
        return;
    }

    line[0] = '\0';
    ap(line, (int)sizeof line, "Paquets disponibles (");
    apdec(line, (int)sizeof line, (unsigned long)wu_npkgs);
    ap(line, (int)sizeof line, ") - Tab = choisir, Entree = installer");
    gfx_text_ui(48, 122, line, mut);

    if (wu_npkgs == 0) {
        gfx_text_ui(48, 168, "Aucun paquet : telechargez update.wcup dans /updates/ (curl).", mut);
    }
    for (int i = 0; i < wu_npkgs; i++) {
        int y = 164 + i * 46;
        if (i == wu_sel) gfx_round_rect(40, y - 6, W - 80, 38, 5, gfx_rgb(0x18, 0x3A, 0x6B));
        gfx_text_ui_bold(56, y, wu_pkgs[i].name, ink);
        char info[160];
        info[0] = '\0';
        ap(info, (int)sizeof info, "version ");
        ap(info, (int)sizeof info, wu_pkgs[i].ver[0] ? wu_pkgs[i].ver : "?");
        ap(info, (int)sizeof info, "   ");
        apdec(info, (int)sizeof info, (unsigned long)(wu_pkgs[i].bytes / 1024));
        ap(info, (int)sizeof info, " Ko   etat : ");
        ap(info, (int)sizeof info, wu_state_label(wu_pkgs[i].state));
        uint32_t c = wu_pkgs[i].state == ST_INSTALLED ? grn :
                     wu_pkgs[i].state == ST_FAILED ? red :
                     wu_pkgs[i].state == ST_APPLYING ? yel : mut;
        gfx_text_ui(56, y + 20, info, c);
    }

    int jy = 164 + (wu_npkgs > 4 ? wu_npkgs : 4) * 46 + 8;
    gfx_text_ui_bold(48, jy, "Journal des mises a jour (/var/log/update.log)", ink);
    wu_journal_load();
    int lines = 0;
    int starts[64];
    for (int i = 0; i < wu_jlen && lines < 64; i++)
        if (i == 0 || wu_jbuf[i - 1] == '\n') starts[lines++] = i;
    int first = lines > 5 ? lines - 5 : 0;
    if (lines == 0) gfx_text_ui(56, jy + 26, "Aucune mise a jour journalisee.", mut);
    for (int k = first; k < lines && jy + 26 + (k - first) * 22 < H - 86; k++) {
        int s = starts[k], n = 0; char l[140];
        while (s + n < wu_jlen && wu_jbuf[s + n] != '\n' && n < 136) { l[n] = wu_jbuf[s + n]; n++; }
        l[n] = '\0';
        gfx_text_ui(56, jy + 26 + (k - first) * 22, l, mut);
    }
    if (wu_status[0]) {
        uint32_t c = wu_status_kind == 0 ? grn : wu_status_kind == 1 ? red : yel;
        gfx_text_ui_bold(48, H - 96, wu_status, c);
    }
    gfx_text_ui_bold(48, H - 64, "Entree=installer P=point T=restaurer U=desinstaller J=journal N=notes R=redemarrer E=continuer", ink);
    gfx_flip();
}

void winupdate_ui_run(void)
{
    wu_status[0] = '\0';
    wu_status_kind = 2;
    wu_sel = 0;
    wu_show_journal = 0;
    wu_show_notes = 0;
    wu_journal_load();
    wu_scan_packages();
    serial_write("winupdate: screen opened installed=");
    serial_write(wc_version());
    serial_write(" packages=");
    serial_write_dec((uint64_t)wu_npkgs);
    serial_write(" journal_bytes=");
    serial_write_dec((uint64_t)wu_jlen);
    serial_write("\n");
    wu_draw();
    for (;;) {
        int ch = keyboard_take_char();
        if (ch < 0) { hlt(); continue; }
        if (ch == 27 || ch == 'e' || ch == 'E') {
            serial_write("winupdate: continue to desktop\n");
            return;
        }
        if (ch == 'r' || ch == 'R') {
            serial_write("winupdate: rebooting\n");
            power_reboot();
        }
        if (ch == 'j' || ch == 'J') {
            wu_show_journal = !wu_show_journal;
            if (wu_show_journal) {
                wu_dump_journal();
                wu_journal_load();
            }
            wu_draw();
            continue;
        }
        if (ch == 'n' || ch == 'N') {
            wu_show_notes = !wu_show_notes;
            if (wu_show_notes) wu_notes_dump();
            wu_draw();
            continue;
        }
        if (wu_show_journal || wu_show_notes) continue;
        if (ch == 'p' || ch == 'P') {
            wr_create_point();
            continue;
        }
        if (ch == 't' || ch == 'T') {
            wr_restore_point();
            continue;
        }
        if (ch == 'u' || ch == 'U') {
            wr_uninstall();
            continue;
        }
        if (ch == '\t' || ch == 256 + 2 || ch == 's' || ch == 'S') {
            if (wu_npkgs > 0) wu_sel = (wu_sel + 1) % wu_npkgs;
            wu_draw();
            continue;
        }
        if (ch == 256 + 1 || ch == 'z' || ch == 'Z') {
            if (wu_npkgs > 0) wu_sel = (wu_sel + wu_npkgs - 1) % wu_npkgs;
            wu_draw();
            continue;
        }
        if (ch == '\n' || ch == ' ') wu_apply_selected();
    }
}
