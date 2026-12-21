/* WindClone — Panneau de configuration.
 * Real window with clickable categories, live system information and one
 * persistent action per page (all through /settings.ini). */
#include <stdint.h>
#include "controlwin.h"
#include "desktop.h"
#include "settings.h"
#include "net.h"
#include "gfx.h"
#include "rtc.h"
#include "pmm.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "version.h"

#define CP_W 780
#define CP_H 520
#define CP_SIDE 200

static int active = 0;
static int page = 0;
static const char *const cats[8] = {
    "SYSTEME", "AFFICHAGE", "SON", "RESEAU",
    "DATE ET HEURE", "COMPTES", "APPLICATIONS", "MISE A JOUR"
};
static const char *const ids[8] = {
    "systeme", "affichage", "son", "reseau",
    "date", "comptes", "applications", "mise_a_jour"
};
static const char *const actions[8] = {
    "Basculer le theme", "Changer le fond", "Volume +10",
    "Activer / desactiver", "Ajouter 1 heure", "Renommer le compte",
    "Basculer les animations", "Verifier les mises a jour"
};

static void s_write(const char *s) { serial_write(s); }
static void s_num(uint64_t v) { serial_write_dec(v); }
static void s_line(const char *label, const char *val)
{
    s_write(label); s_write(": "); s_write(val); s_write("\n");
}
static void cp_log_action(void)
{
    s_write("control: action "); s_write(ids[page]); s_write("\n");
}
static void cp_log_page(void)
{
    s_write("control: page "); s_write(ids[page]); s_write("\n");
    if (page == 3) {
        s_write("control: net ");
        s_write(settings_net_enabled() ? "actif" : "desactive");
        s_write(" ip=");
        if (!settings_net_enabled()) s_write("desactivee");
        else if (net_lease_valid()) {
            char ip[16]; net_ip_str(net_lease_ip(), ip); s_write(ip);
        } else s_write("non attribuee");
        s_write("\n");
    }
}
static int count_bin(void)
{
    int n = 0;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        if (de.namelen > 4 && strncmp(de.name, "bin/", 4) == 0 && de.namelen > 4) n++;
    }
    return n;
}
static void cp_action(void)
{
    cp_log_action();
    if (page == 0) settings_toggle_theme();
    else if (page == 1) settings_cycle_wall();
    else if (page == 2) {
        int v = settings_volume() + 10;
        if (v > 100) v = 0;
        settings_set_volume(v);
        serial_write("control: volume "); s_num((uint64_t)v); s_write("%\n");
    } else if (page == 3) {
        settings_toggle_net();
        serial_write("control: network ");
        s_write(settings_net_enabled() ? "on\n" : "off\n");
    }
    else if (page == 4) settings_adjust_time(3600);
    else if (page == 5) { settings_cycle_name(); s_line("control: account", settings_account_name()); }
    else if (page == 6) settings_toggle_anim();
    else if (page == 7) settings_check_updates();
}

void controlwin_open(void)
{
    active = 1;
    page = 0;
    s_write("control: opened\n");
    cp_log_page();
}
int controlwin_active(void) { return active; }
void controlwin_close(void)
{
    if (!active) return;
    active = 0;
    s_write("control: closed\n");
}

void controlwin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    if (mx >= x && mx < x + CP_SIDE) {
        for (int i = 0; i < 8; i++) {
            int ry = y + 54 + i * 42;
            if (my >= ry && my < ry + 38) {
                page = i;
                cp_log_page();
                return;
            }
        }
        return;
    }
    int cx = x + CP_SIDE + 24;
    if (mx >= cx && mx < cx + 240 && my >= y + 342 && my < y + 378)
        cp_action();
}

void controlwin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) { controlwin_close(); return; }
    if (ch >= '1' && ch <= '8') {
        page = ch - '1';
        cp_log_page();
        return;
    }
    if (ch == 'a' || ch == 'A' || ch == '\n' || ch == ' ') cp_action();
}

static void put_line(int x, int y, const char *label, const char *val, uint32_t col)
{
    gfx_text_ui_bold(x, y, label, gfx_rgb(0x33, 0x33, 0x33));
    gfx_text_ui(x + 170, y, val, col);
}

void controlwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_fill(x, y, CP_SIDE, h, gfx_rgb(0xEE, 0xF1, 0xF5));
    gfx_fill(x + CP_SIDE - 1, y, 1, h, gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_text_ui_bold(x + 14, y + 14, "PANNEAU DE CONFIGURATION", gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_text_ui(x + 14, y + 34, "Categories", gfx_rgb(0x66, 0x66, 0x66));
    for (int i = 0; i < 8; i++) {
        int ry = y + 54 + i * 42;
        uint32_t bg = (i == page) ? gfx_rgb(0xDC, 0xE9, 0xF8) : gfx_rgb(0xEE, 0xF1, 0xF5);
        gfx_fill(x + 6, ry, CP_SIDE - 12, 36, bg);
        if (i == page) gfx_fill(x + 6, ry, 4, 36, gfx_rgb(0x00, 0x67, 0xC0));
        gfx_text_ui(x + 18, ry + 11, cats[i], gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    int cx = x + CP_SIDE + 24;
    int cy = y + 24;
    gfx_text_ui_bold(cx, cy, cats[page], gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_fill(cx, cy + 26, 8, 2, gfx_rgb(0x00, 0x67, 0xC0));
    char buf[64];
    int ly = cy + 48;
    if (page == 0) {
        put_line(cx, ly, "Version noyau", WC_VERSION, gfx_rgb(0x1A, 0x1A, 0x1A));
        uint64_t total = pmm_total_frames(), freem = pmm_free_frames();
        uint64_t usedmb = ((total > freem ? total - freem : 0) * 4096) / (1024 * 1024);
        uint64_t totmb = (total * 4096) / (1024 * 1024);
        int n = 0; const char *pre = "RAM utilisee : "; while (pre[n]) { buf[n] = pre[n]; n++; }
        char t[24]; int ti = 0; uint64_t v = usedmb;
        if (!v) t[ti++] = '0'; else { char r[24]; int ri = 0; while (v) { r[ri++] = (char)('0' + v % 10); v /= 10; } while (ri) t[ti++] = r[--ri]; }
        for (int i = ti - 1; i >= 0; i--) buf[n++] = t[i];
        const char *mid = " / "; for (int i = 0; mid[i]; i++) buf[n++] = mid[i];
        ti = 0; v = totmb;
        if (!v) t[ti++] = '0'; else { char r[24]; int ri = 0; while (v) { r[ri++] = (char)('0' + v % 10); v /= 10; } while (ri) t[ti++] = r[--ri]; }
        for (int i = ti - 1; i >= 0; i--) buf[n++] = t[i];
        buf[n++] = ' '; buf[n++] = 'M'; buf[n++] = 'o'; buf[n] = '\0';
        put_line(cx, ly + 28, "Memoire", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 56, "Theme", desktop_theme() ? "sombre" : "clair", gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (page == 1) {
        char res[32]; int n = 0;
        uint64_t v = (uint64_t)gfx_width();
        char t[12]; int ti = 0; if (!v) t[ti++] = '0'; while (v) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti) res[n++] = t[--ti];
        res[n++] = 'x';
        v = (uint64_t)gfx_height(); ti = 0; if (!v) t[ti++] = '0'; while (v) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti) res[n++] = t[--ti];
        res[n] = '\0';
        put_line(cx, ly, "Resolution", res, gfx_rgb(0x1A, 0x1A, 0x1A));
        int wall = desktop_wall_style();
        buf[0] = (char)('0' + (wall < 0 ? 0 : (wall % 10))); buf[1] = '\0';
        put_line(cx, ly + 28, "Fond d ecran", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (page == 2) {
        int vol = settings_volume();
        int n = 0;
        if (vol >= 100) { buf[n++] = '1'; buf[n++] = '0'; buf[n++] = '0'; }
        else { if (vol >= 10) buf[n++] = (char)('0' + vol / 10); buf[n++] = (char)('0' + vol % 10); }
        buf[n++] = '%'; buf[n] = '\0';
        put_line(cx, ly, "Volume", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 28, "Peripherique", "SB16 / sortie audio", gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (page == 3) {
        int net_on = settings_net_enabled();
        put_line(cx, ly, "Interface", "Ethernet e1000", gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 28, "Etat", net_on ? "Connectee" : "Desactivee",
                 net_on ? gfx_rgb(0x10, 0x7C, 0x10) : gfx_rgb(0xB0, 0x20, 0x20));
        if (!net_on) {
            put_line(cx, ly + 56, "Adresse IP", "desactivee", gfx_rgb(0x66, 0x66, 0x66));
            put_line(cx, ly + 84, "Passerelle", "-", gfx_rgb(0x66, 0x66, 0x66));
            put_line(cx, ly + 112, "DNS", "-", gfx_rgb(0x66, 0x66, 0x66));
        } else if (net_lease_valid()) {
            char ip[16], gw[16], dns[16];
            net_ip_str(net_lease_ip(), ip);
            net_ip_str(net_lease_gateway(), gw);
            net_ip_str(net_lease_dns(), dns);
            put_line(cx, ly + 56, "Adresse IP", ip, gfx_rgb(0x1A, 0x1A, 0x1A));
            put_line(cx, ly + 84, "Passerelle", gw, gfx_rgb(0x1A, 0x1A, 0x1A));
            put_line(cx, ly + 112, "DNS", dns, gfx_rgb(0x1A, 0x1A, 0x1A));
        } else {
            put_line(cx, ly + 56, "Adresse IP", "attente DHCP", gfx_rgb(0xB0, 0x60, 0x00));
            put_line(cx, ly + 84, "Passerelle", "-", gfx_rgb(0x66, 0x66, 0x66));
            put_line(cx, ly + 112, "DNS", "-", gfx_rgb(0x66, 0x66, 0x66));
        }
    } else if (page == 4) {
        int d = 0, mo = 0, yr = 0, hh = 0, mm = 0, ss = 0;
        rtc_today(&d, &mo, &yr); rtc_now(&hh, &mm, &ss);
        buf[0] = (char)('0' + d / 10); buf[1] = (char)('0' + d % 10); buf[2] = '/';
        buf[3] = (char)('0' + mo / 10); buf[4] = (char)('0' + mo % 10); buf[5] = '/';
        buf[6] = (char)('0' + (yr / 1000) % 10); buf[7] = (char)('0' + (yr / 100) % 10);
        buf[8] = (char)('0' + (yr / 10) % 10); buf[9] = (char)('0' + yr % 10); buf[10] = '\0';
        put_line(cx, ly, "Date", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        buf[0] = (char)('0' + hh / 10); buf[1] = (char)('0' + hh % 10); buf[2] = ':';
        buf[3] = (char)('0' + mm / 10); buf[4] = (char)('0' + mm % 10); buf[5] = ':';
        buf[6] = (char)('0' + ss / 10); buf[7] = (char)('0' + ss % 10); buf[8] = '\0';
        put_line(cx, ly + 28, "Heure", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (page == 5) {
        put_line(cx, ly, "Compte", settings_account_name(), gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 28, "Profil", "/Users", gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 56, "Type", "Compte local", gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (page == 6) {
        buf[0] = '\0';
        int n = count_bin();
        int bn = 0; char t[8]; if (!n) t[bn++] = '0'; while (n) { t[bn++] = (char)('0' + n % 10); n /= 10; }
        int k = 0; while (bn) buf[k++] = t[--bn]; buf[k] = '\0';
        put_line(cx, ly, "Programmes dans /bin", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 28, "Animations", settings_anim() ? "actives" : "desactivees", gfx_rgb(0x1A, 0x1A, 0x1A));
    } else {
        put_line(cx, ly, "Version installee", WC_VERSION, gfx_rgb(0x1A, 0x1A, 0x1A));
        if (settings_upd_hour() >= 0) {
            buf[0] = (char)('0' + settings_upd_hour() / 10); buf[1] = (char)('0' + settings_upd_hour() % 10); buf[2] = ':';
            buf[3] = (char)('0' + settings_upd_minute() / 10); buf[4] = (char)('0' + settings_upd_minute() % 10); buf[5] = '\0';
            put_line(cx, ly + 28, "Derniere verification", buf, gfx_rgb(0x1A, 0x1A, 0x1A));
        } else {
            put_line(cx, ly + 28, "Derniere verification", "jamais", gfx_rgb(0x1A, 0x1A, 0x1A));
        }
        put_line(cx, ly + 56, "Etat", "A jour", gfx_rgb(0x10, 0x7C, 0x10));
    }
    gfx_round_rect(cx, y + 342, 240, 36, 5, gfx_rgb(0x00, 0x67, 0xC0));
    gfx_text_ui(cx + (240 - gfx_text_ui_width(actions[page])) / 2, y + 354,
                actions[page], gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui(cx, y + 396, "Clavier : 1-8 pages, A action, Q fermer", gfx_rgb(0x66, 0x66, 0x66));
}
