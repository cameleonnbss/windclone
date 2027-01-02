/* WindClone — Page Systeme facon Windows 11. Voir systempage.h.
 * Separee de settings.c (trop lourd pour l'API) : nom de l'appareil et
 * renommage, specifications reelles (processeur cpuid, memoire, affichage,
 * version, stockage) et licence. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "systempage.h"
#include "gfx.h"
#include "settings.h"
#include "pmm.h"
#include "timer.h"
#include "version.h"
#include "sysinfo.h"
#include "serial.h"
#include "string.h"

#define SP_NAME_MAX 32

static int sp_editing;
static char sp_buf[SP_NAME_MAX];
static int sp_len;

static void sp_copy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int sp_strlen(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

static void sp_begin_edit(void)
{
    sp_buf[0] = '\0';
    sp_len = 0;
    sp_editing = 1;
    serial_write("system: rename begin device=");
    serial_write(settings_device_name());
    serial_write("\n");
}

static void sp_commit_edit(void)
{
    sp_buf[sp_len] = '\0';
    sp_editing = 0;
    settings_set_device_name(sp_buf);
    serial_write("system: renamed device=");
    serial_write(settings_device_name());
    serial_write("\n");
}

void systempage_shown(void)
{
    sp_editing = 0;
    serial_write("system: page shown device=");
    serial_write(settings_device_name());
    serial_write(" version=");
    serial_write(wc_version());
    serial_write(" licence=MIT\n");
}

void systempage_closed(void)
{
    sp_editing = 0;
}

static void sp_row(int x, int y, int w, const char *label, const char *val)
{
    gfx_text_ui(x, y, label, gfx_rgb(0x66, 0x66, 0x66));
    gfx_text_ui(x + 150, y, val, gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_fill(x, y + 18, w, 1, gfx_rgb(0xE3, 0xE3, 0xE3));
}

static void sp_num_mb(char *out, uint64_t frames)
{
    uint64_t mb = (frames * 4096) / (1024 * 1024);
    char t[24];
    int n = 0;
    if (mb == 0) t[n++] = '0';
    while (mb > 0) { t[n++] = (char)('0' + (mb % 10)); mb /= 10; }
    int o = 0;
    while (n > 0) out[o++] = t[--n];
    out[o++] = ' '; out[o++] = 'M'; out[o++] = 'o'; out[o] = '\0';
}

void systempage_draw(int x, int y, int w)
{
    /* Appareil : nom courant ou champ de renommage + bouton. */
    gfx_round_rect(x, y, w, 78, 8, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(x, y, w, 78, 8, gfx_rgb(0xE0, 0xE0, 0xE0));
    gfx_text_ui(x + 14, y + 12, "Nom de l'appareil", gfx_rgb(0x66, 0x66, 0x66));
    if (sp_editing) {
        gfx_fill(x + 12, y + 34, 260, 24, gfx_rgb(0xF3, 0xF3, 0xF3));
        gfx_fill(x + 12, y + 57, 260, 1, gfx_rgb(0x00, 0x67, 0xC0));
        gfx_text_ui(x + 18, y + 39, sp_buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(x + 14, y + 62, "Entree pour valider, Echap pour annuler", gfx_rgb(0x66, 0x66, 0x66));
    } else {
        gfx_text_ui_bold(x + 14, y + 36, settings_device_name(), gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(x + 14, y + 58, "Nom affiche dans le systeme et sur le reseau", gfx_rgb(0x66, 0x66, 0x66));
    }
    {
        int bx = x + w - 118, by = y + 40;
        gfx_round_rect(bx, by, 104, 26, 4, gfx_rgb(0x00, 0x67, 0xC0));
        gfx_text_ui(bx + (104 - gfx_text_ui_width(sp_editing ? "Valider" : "Renommer")) / 2,
                    by + 7, sp_editing ? "Valider" : "Renommer", gfx_rgb(0xFF, 0xFF, 0xFF));
    }

    /* Specifications de l'appareil. */
    int sy = y + 94;
    gfx_text_ui_bold(x, sy, "Specifications de l'appareil", gfx_rgb(0x1A, 0x1A, 0x1A));
    char vend[16];
    {
        unsigned int eax, ebx, ecx, edx;
        __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0));
        const char *vp = "GenuineIntel";
        (void)eax; (void)ecx; (void)edx;
        vend[0] = (char)(ebx); vend[1] = (char)(ebx >> 8);
        vend[2] = (char)(ebx >> 16); vend[3] = (char)(ebx >> 24);
        vend[4] = (char)(edx); vend[5] = (char)(edx >> 8);
        vend[6] = (char)(edx >> 16); vend[7] = (char)(edx >> 24);
        vend[8] = (char)(ecx); vend[9] = (char)(ecx >> 8);
        vend[10] = (char)(ecx >> 16); vend[11] = (char)(ecx >> 24);
        vend[12] = '\0';
        int ok = 1;
        for (int i = 0; i < 12; i++)
            if ((unsigned char)vend[i] < 32 || (unsigned char)vend[i] > 126) ok = 0;
        if (!ok) sp_copy(vend, (int)sizeof vend, vp);
    }
    sp_row(x, sy + 24, w, "Processeur", vend);
    char mem[32];
    {
        uint64_t total = pmm_total_frames();
        uint64_t used = total > pmm_free_frames() ? total - pmm_free_frames() : 0;
        char t[16];
        sp_num_mb(t, total);
        sp_copy(mem, (int)sizeof mem, t);
        int n = sp_strlen(mem);
        const char *mid = " (";
        for (int i = 0; mid[i] && n < 25; i++) mem[n++] = mid[i];
        char u[16];
        sp_num_mb(u, used);
        for (int i = 0; u[i] && n < 29; i++) mem[n++] = u[i];
        mem[n++] = ')'; mem[n] = '\0';
    }
    sp_row(x, sy + 48, w, "Memoire RAM", mem);
    char disp[32];
    {
        char t[16];
        int n = 0;
        int rw = gfx_width();
        if (rw >= 1000) { t[n++] = (char)('0' + rw / 1000); rw %= 1000; }
        t[n++] = (char)('0' + rw / 100); rw %= 100;
        t[n++] = (char)('0' + rw / 10); rw %= 10;
        t[n++] = (char)('0' + rw);
        t[n++] = ' '; t[n++] = 'x'; t[n++] = ' ';
        rw = gfx_height();
        if (rw >= 1000) { t[n++] = (char)('0' + rw / 1000); rw %= 1000; }
        t[n++] = (char)('0' + rw / 100); rw %= 100;
        t[n++] = (char)('0' + rw / 10); rw %= 10;
        t[n++] = (char)('0' + rw);
        t[n] = '\0';
        sp_copy(disp, (int)sizeof disp, t);
    }
    sp_row(x, sy + 72, w, "Affichage", disp);
    char ver[48];
    {
        sp_copy(ver, (int)sizeof ver, "WindClone ");
        int n = sp_strlen(ver);
        const char *v = wc_version();
        for (int i = 0; v[i] && n < 46; i++) ver[n++] = v[i];
        ver[n] = '\0';
    }
    sp_row(x, sy + 96, w, "Version du systeme", ver);
    sp_row(x, sy + 120, w, "Stockage", "Magasin persistant sur disque dur (128 Mio)");

    /* Licence. */
    int ly = sy + 152;
    gfx_text_ui_bold(x, ly, "Licence", gfx_rgb(0x1A, 0x1A, 0x1A));
    sp_row(x, ly + 24, w, "Edition", ver);
    sp_row(x, ly + 48, w, "Licence du systeme", "MIT (logiciel libre)");
    sp_row(x, ly + 72, w, "Mises a jour", "Canal public des versions WindClone");
}

int systempage_click(int mx, int my, int x, int y, int w)
{
    if (sp_editing) {
        int bx = x + w - 118, by = y + 40;
        if (mx >= bx && mx < bx + 104 && my >= by && my < by + 26) {
            sp_commit_edit();
            return 1;
        }
        return 1;
    }
    {
        int bx = x + w - 118, by = y + 40;
        if (mx >= bx && mx < bx + 104 && my >= by && my < by + 26) {
            sp_begin_edit();
            return 1;
        }
    }
    return 0;
}

int systempage_key(int ch)
{
    if (!sp_editing) return 0;
    if (ch == 27) {
        sp_editing = 0;
        serial_write("system: rename cancel\n");
        return 1;
    }
    if (ch == '\n' || ch == '\r') {
        sp_commit_edit();
        return 1;
    }
    if (ch == '\b' || ch == 127) {
        if (sp_len > 0) { sp_len--; sp_buf[sp_len] = '\0'; }
        return 1;
    }
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') {
        if (sp_len < SP_NAME_MAX - 1) {
            sp_buf[sp_len++] = (char)ch;
            sp_buf[sp_len] = '\0';
        }
        return 1;
    }
    return 1;
}
