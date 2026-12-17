/* WindClone — graphical installer, full-screen, keyboard-driven. */
#include <stdint.h>
#include <stddef.h>
#include "installer.h"
#include "gfx.h"
#include "icons.h"
#include "keyboard.h"
#include "serial.h"
#include "string.h"
#include "ata.h"
#include "disk.h"
#include "tmpfs.h"
#include "power.h"
#include "timer.h"
#include "sha256.h"

#define C_BG    gfx_rgb(0x00,0x5A,0x9E)
#define C_WHITE gfx_rgb(0xFF,0xFF,0xFF)
#define C_INK   gfx_rgb(0x1A,0x1A,0x1A)
#define C_GREY  gfx_rgb(0x80,0x80,0x80)
#define C_BTN   gfx_rgb(0x00,0x78,0xD4)
#define C_RED   gfx_rgb(0xFF,0x80,0x80)

static int active = 0;
static int screen = 0;
static int lang = 0;
static int kbd = 0;
static int focus = 0;

static char username[32];
static int  username_len = 0;
static char pcname[32];
static int  pcname_len = 0;
static char pw1[32];
static int  pw1_len = 0;
static char pw2[32];
static int  pw2_len = 0;

static char status[64];
static int  status_len = 0;
static int  progress = 0;

static void cpy(char *dst, const char *src) {
    int i = 0;
    while (src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void field_draw(int x, int y, int w, const char *label, const char *val, int masked, int focused) {
    gfx_text_ui(x, y, label, C_WHITE);
    /* box */
    gfx_round_rect(x, y+16, w, 24, 4, C_WHITE);
    if (focused) gfx_round_rect(x-1, y+15, w+2, 26, 5, C_BTN);
    gfx_round_rect(x+1, y+17, w-2, 22, 3, gfx_rgb(0xF0,0xF0,0xF0));
    char buf[40];
    int n = 0;
    int i = 0;
    while (val[i] && n < 38) {
        buf[n++] = masked ? '*' : val[i];
        i++;
    }
    buf[n] = '\0';
    gfx_text_ui(x+6, y+22, buf, C_INK);
}

static void draw_centered(int y, const char *s) {
    int w = gfx_text_ui_width(s);
    gfx_text_ui_bold((gfx_width()-w)/2, y, s, C_WHITE);
}

void installer_open(void) {
    active = 1;
    screen = 0;
    lang = 0;
    kbd = 0;
    focus = 0;
    username[0]=pcname[0]=pw1[0]=pw2[0]='\0';
    username_len=pcname_len=pw1_len=pw2_len=0;
    status[0]='\0';
    status_len = 0;
    progress = 0;
    serial_write("installer: opened\n");
}

int installer_active(void) { return active; }

void installer_close(void) { active = 0; }

void installer_key(int ch) {
    if (!active) return;
    if (ch == 27) { installer_close(); return; }

    if (ch == '\n') {
        if (screen == 0) { screen = 1; return; }
        if (screen == 2) {
            if (username_len == 0) { cpy(status, lang? "Username required" : "Nom d'utilisateur requis"); return; }
            if (pw1_len == 0 || strcmp(pw1, pw2) != 0) {
                cpy(status, lang? "Passwords do not match" : "Les mots de passe ne correspondent pas");
                return;
            }
            serial_write("installer: account ok\n");
            screen = 3;
            return;
        }
        if (screen == 3) { serial_write("installer: installing\n"); screen = 4; progress = 0; return; }
        if (screen == 5) { serial_write("installer: rebooting\n"); power_reboot(); return; }
        return;
    }

    if (screen == 0) {
        if (ch == '\t') { kbd = !kbd; }
        else if (ch == 'f' || ch == 'F') { lang = 0; }
        else if (ch == 'e' || ch == 'E') { lang = 1; }
        else if (ch == 'a' || ch == 'A') { kbd = 0; }
        else if (ch == 'q' || ch == 'Q') { kbd = 1; }
        return;
    }

    if (screen == 1) {
        if (ch == 'y' || ch == 'Y' || ch == 'o' || ch == 'O') {
            disk_format();
            serial_write("installer: disk confirmed\n");
            screen = 2;
        }
        return;
    }

    if (screen == 2) {
        if (ch == '\t') { focus = (focus + 1) % 4; return; }
        char *bufs[4] = { username, pcname, pw1, pw2 };
        int *lens[4] = { &username_len, &pcname_len, &pw1_len, &pw2_len };
        int *l = lens[focus];
        char *b = bufs[focus];
        if (ch == '\b') {
            if (*l > 0) { (*l)--; b[*l] = '\0'; }
            return;
        }
        if (ch >= 32 && ch < 127 && *l < 31) {
            b[*l] = (char)ch; (*l)++; b[*l] = '\0';
            status[0] = '\0';
        }
        return;
    }
}

void installer_draw(int W, int H) {
    gfx_fill(0, 0, W, H, C_BG);

    if (screen == 0) {
        draw_centered(H/2 - 80, lang? "Install WindClone" : "Installer WindClone");
        /* language */
        char lbuf[40];
        cpy(lbuf, lang? "Language: F=French  E=English (current: " : "Langue : F=Francais  E=Anglais (actuel : ");
        /* append current */
        int li = strlen(lbuf);
        const char *cur = lang? "English" : "Francais";
        int ci = 0;
        while (cur[ci]) { lbuf[li+ci] = cur[ci]; ci++; }
        lbuf[li+ci] = ')'; lbuf[li+ci+1] = '\0';
        gfx_text_ui(40, H/2 - 40, lbuf, C_WHITE);
        gfx_text_ui(40, H/2, lang? "Keyboard: A=AZERTY  Q=QWERTY" : "Clavier : A=AZERTY  Q=QWERTY", C_WHITE);
        char kbuf[40];
        cpy(kbuf, lang? "Current: " : "Actuel : ");
        int ki = strlen(kbuf);
        const char *kcur = kbd? "QWERTY" : "AZERTY";
        int kc = 0;
        while (kcur[kc]) { kbuf[ki+kc] = kcur[kc]; kc++; }
        kbuf[ki+kc] = '\0';
        gfx_text_ui(40, H/2 + 20, kbuf, C_WHITE);
        gfx_text_ui(40, H - 60, lang? "Press Enter to continue" : "Appuyez sur Entree pour continuer", C_WHITE);
        return;
    }

    if (screen == 1) {
        draw_centered(40, lang? "Choose a disk" : "Choisir un disque");
        int shown = 0;
        int chosen = disk_data_slot();
        for (int slot = 0; slot < ATA_MAX_DEV; slot++) {
            const struct ata_dev_info *di = ata_dev(slot);
            if (!di || !di->present) continue;
            char info[96]; int ii = 0;
            const char *pre = lang ? "Disk " : "Disque ";
            while (*pre) info[ii++] = *pre++;
            info[ii++] = (char)('1' + shown);
            info[ii++] = ' '; info[ii++] = '(';
            const char *sn = ata_dev_slot_name(slot);
            for (int k = 0; sn[k] && ii < 40; k++) info[ii++] = sn[k];
            info[ii++] = ')'; info[ii++] = ' ';
            for (int k = 0; di->model[k] && ii < 66; k++) info[ii++] = di->model[k];
            info[ii++] = ' ';
            unsigned long long s = di->sectors;
            char num[24]; int ni = 0;
            if (s == 0) num[ni++] = '0';
            else {
                char tmp[24]; int ti = 0;
                unsigned long long v = s;
                while (v > 0) { tmp[ti++] = '0' + (v % 10); v /= 10; }
                while (ti > 0) num[ni++] = tmp[--ti];
            }
            for (int k = 0; k < ni && ii < 92; k++) info[ii++] = num[k];
            const char *suf = lang ? " sectors" : " secteurs";
            for (int k = 0; suf[k] && ii < 95; k++) info[ii++] = suf[k];
            info[ii] = '\0';
            gfx_text_ui(40, 76 + shown * 22, info, C_WHITE);
            if (slot == chosen || (chosen < 0 && shown == 0))
                gfx_text_ui(40, 76 + shown * 22 + 10, lang ? "  <- selected" : "  <- selectionne", C_WHITE);
            shown++;
        }
        if (shown == 0) {
            gfx_text_ui(40, 80, lang? "No disk detected" : "Aucun disque detecte", C_WHITE);
        }
        gfx_text_ui(40, H-120, lang? "WARNING: the selected disk will be ERASED." : "ATTENTION : le disque choisi sera EFFACE.", C_RED);
        gfx_text_ui(40, H-90, lang? "Type Y to confirm and continue" : "Tapez O pour confirmer et continuer", C_WHITE);
        return;
    }

    if (screen == 2) {
        draw_centered(40, lang? "Create your account" : "Creer votre compte");
        int x = W/2 - 180;
        int y = 90;
        field_draw(x, y, 360, lang? "Username" : "Nom d'utilisateur", username, 0, focus==0);
        field_draw(x, y+50, 360, lang? "PC name" : "Nom du PC", pcname, 0, focus==1);
        field_draw(x, y+100, 360, lang? "Password" : "Mot de passe", pw1, 1, focus==2);
        field_draw(x, y+150, 360, lang? "Confirm password" : "Confirmer le mot de passe", pw2, 1, focus==3);
        if (status[0]) gfx_text_ui(x, y+200, status, C_RED);
        gfx_text_ui(x, y+230, lang? "Tab = next field, Enter = continue" : "Tab = champ suivant, Entree = continuer", C_WHITE);
        return;
    }

    if (screen == 3) {
        draw_centered(40, lang? "Summary" : "Resume");
        char buf[80];
        cpy(buf, lang? "Language: " : "Langue : ");
        int bi = strlen(buf);
        const char *lv = lang? "English" : "Francais";
        int j=0; while(lv[j]){buf[bi+j]=lv[j];j++;} buf[bi+j]='\0';
        gfx_text_ui(40, 80, buf, C_WHITE);
        cpy(buf, lang? "Keyboard: " : "Clavier : ");
        bi = strlen(buf);
        const char *kv = kbd? "QWERTY" : "AZERTY";
        j=0; while(kv[j]){buf[bi+j]=kv[j];j++;} buf[bi+j]='\0';
        gfx_text_ui(40, 100, buf, C_WHITE);
        cpy(buf, lang? "Username: " : "Utilisateur : ");
        bi = strlen(buf);
        j=0; while(username[j]){buf[bi+j]=username[j];j++;} buf[bi+j]='\0';
        gfx_text_ui(40, 120, buf, C_WHITE);
        cpy(buf, lang? "PC name: " : "Nom du PC : ");
        bi = strlen(buf);
        j=0; while(pcname[j]){buf[bi+j]=pcname[j];j++;} buf[bi+j]='\0';
        gfx_text_ui(40, 140, buf, C_WHITE);
        gfx_text_ui(40, H-80, lang? "Press Enter to install" : "Appuyez sur Entree pour installer", C_WHITE);
        return;
    }

    if (screen == 4) {
        draw_centered(40, lang? "Installing..." : "Installation...");
        if (progress == 0) {
            disk_format();
            progress = 33;
        } else if (progress == 33) {
            int idx;
            idx = tmpfs_create("etc/hostname");
            if (idx >= 0) { tmpfs_truncate(idx); tmpfs_write(idx, 0, pcname, strlen(pcname)); }
            idx = tmpfs_create("etc/username");
            if (idx >= 0) { tmpfs_truncate(idx); tmpfs_write(idx, 0, username, strlen(username)); }
            /* salted hash, never plaintext */
            uint8_t salt[16];
            for (int i = 0; i < 16; i++) salt[i] = (uint8_t)(timer_ticks() + i * 37);
            idx = tmpfs_create("etc/salt");
            if (idx >= 0) { tmpfs_truncate(idx); tmpfs_write(idx, 0, salt, 16); }
            uint8_t h[32];
            sha256_ctx c; sha256_init(&c);
            sha256_update(&c, salt, 16);
            sha256_update(&c, pw1, strlen(pw1));
            sha256_final(&c, h);
            idx = tmpfs_create("etc/password");
            if (idx >= 0) { tmpfs_truncate(idx); tmpfs_write(idx, 0, h, 32); }
            idx = tmpfs_create("etc/keyboard");
            if (idx >= 0) { tmpfs_truncate(idx); const char *k = kbd? "qwerty" : "azerty"; tmpfs_write(idx, 0, k, strlen(k)); }
            progress = 66;
        } else if (progress == 66) {
            disk_sync_all();
            progress = 100;
        }
        int bw = W - 80;
        gfx_round_rect(40, H/2, bw, 24, 4, C_WHITE);
        gfx_round_rect(41, H/2+1, (bw-2)*progress/100, 22, 3, C_BTN);
        char pbuf[16];
        /* progress number */
        int pi = 0;
        int v = progress;
        char t[8]; int ti = 0;
        if (v == 0) t[ti++] = '0';
        else { while (v > 0) { t[ti++] = '0' + (v % 10); v /= 10; } }
        while (ti > 0) pbuf[pi++] = t[--ti];
        pbuf[pi++] = '%'; pbuf[pi] = '\0';
        gfx_text_ui(W/2 - 10, H/2 + 6, pbuf, C_WHITE);
        if (progress >= 100) {
            serial_write("installer: complete\n");
            screen = 5;
        }
        return;
    }

    if (screen == 5) {
        draw_centered(H/2 - 20, lang? "Installation complete" : "Installation terminee");
        draw_centered(H/2 + 20, lang? "Press Enter to reboot" : "Appuyez sur Entree pour redemarrer");
        return;
    }
}
