/* WindClone — Panneau de configuration.
 * Real window with clickable categories, live system information and one
 * persistent action per page (all through /settings.ini). */
#include <stdint.h>
#include "controlwin.h"
#include "timer.h"
#include "desktop.h"
#include "settings.h"
#include "state.h"
#include "audio.h"
#include "net.h"
#include "gfx.h"
#include "rtc.h"
#include "pmm.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "version.h"
#include "sysinfo.h"
#include "repairwin.h"

#define CP_W 780
#define CP_H 520
#define CP_SIDE 200

static int active = 0;
static int page = 0;
static int uac_pending_page = -1;
static int uac_pending_exec = 0;
static int net_edit_field = -1; /* 0 ip, 1 mask, 2 gw, 3 dns */
static int cp_upd_pending = 0;
static char cp_upd_latest[32];
static int cp_upd_done = 0;
static char net_buf[20];
static int net_len = 0;
static char net_err[48];
static int net_err_set = 0;
static void net_copy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void net_begin_edit(int f)
{
    const char *v = f == 0 ? settings_net_ip() : f == 1 ? settings_net_mask() :
                    f == 2 ? settings_net_gw() : settings_net_dns();
    net_copy(net_buf, (int)sizeof net_buf, v);
    net_len = (int)strlen(net_buf);
    net_edit_field = f;
    net_err_set = 0;
    serial_write("control: net edit ");
    static const char *const nm[4] = { "ip", "mask", "gw", "dns" };
    serial_write(nm[f]);
    serial_write("\n");
}
static void net_toggle_mode(void)
{
    if (settings_net_dhcp()) {
        int r = settings_net_apply(0, settings_net_ip(), settings_net_mask(),
                                   settings_net_gw(), settings_net_dns());
        if (r < 0) { net_copy(net_err, (int)sizeof net_err, "Configuration invalide"); net_err_set = 1; return; }
        serial_write("control: network mode manual\n");
    } else {
        settings_net_apply(1, settings_net_ip(), settings_net_mask(),
                           settings_net_gw(), settings_net_dns());
        serial_write("control: network mode dhcp\n");
    }
    net_err_set = 0;
    net_edit_field = -1;
}
static void net_commit_field(void)
{
    static const char *const nm[4] = { "ip", "mask", "gw", "dns" };
    char vals[4][16];
    net_copy(vals[0], 16, settings_net_ip());
    net_copy(vals[1], 16, settings_net_mask());
    net_copy(vals[2], 16, settings_net_gw());
    net_copy(vals[3], 16, settings_net_dns());
    if (net_edit_field >= 0 && net_edit_field < 4)
        net_copy(vals[net_edit_field], 16, net_buf);
    int r = settings_net_apply(0, vals[0], vals[1], vals[2], vals[3]);
    if (r < 0) {
        serial_write("control: net invalid ");
        serial_write(nm[net_edit_field >= 0 && net_edit_field < 4 ? net_edit_field : 0]);
        serial_write("\n");
        net_copy(net_err, (int)sizeof net_err, "Valeur invalide - non appliquee");
        net_err_set = 1;
        return;
    }
    serial_write("control: net apply ip="); serial_write(vals[0]);
    serial_write(" mask="); serial_write(vals[1]);
    serial_write(" gw="); serial_write(vals[2]);
    serial_write(" dns="); serial_write(vals[3]);
    serial_write("\n");
    net_err_set = 0;
    net_edit_field = -1;
}
static const char *const cats[8] = {
    "SYSTEME", "AFFICHAGE", "SON", "RESEAU",
    "DATE ET HEURE", "COMPTES", "APPLICATIONS", "MISE A JOUR"
};
static const char *const ids[8] = {
    "systeme", "affichage", "son", "reseau",
    "dateheure", "comptes", "applications", "mise_a_jour"
};
static const char *const actions[8] = {
    "Basculer le theme", "Changer le fond", "Volume +10",
    "Activer / desactiver", "Ajouter 1 heure", "Renommer le compte",
    "Options par defaut", "Verifier les mises a jour"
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
        s_write(settings_net_dhcp() ? " dhcp" : " manuel");
        s_write(" ip=");
        if (!settings_net_enabled()) s_write("desactivee");
        else if (net_lease_valid()) {
            char ip[16]; net_ip_str(net_lease_ip(), ip); s_write(ip);
        } else s_write("non attribuee");
        s_write(" cfg=");
        s_write(settings_net_ip()); s_write("/"); s_write(settings_net_mask());
        s_write(" gw="); s_write(settings_net_gw());
        s_write(" dns="); s_write(settings_net_dns());
        s_write("\n");
    }
}
static void cp_action(void)
{
    if (!uac_pending_exec && (page == 0 || page == 5)) {
        uac_pending_page = page;
        desktop_uac_request("control", 2);
        return;
    }
    cp_log_action();
    if (page == 0) settings_toggle_theme();
    else if (page == 1) settings_cycle_wall();
    else if (page == 2) {
        int v = settings_volume() + 10;
        if (v > 100) v = 0;
        settings_set_volume(v);
        audio_ui_beep(880, 60);
        serial_write("control: volume "); s_num((uint64_t)v); s_write("%\n");
    } else if (page == 3) {
        settings_toggle_net();
        serial_write("control: network ");
        s_write(settings_net_enabled() ? "on\n" : "off\n");
    }
    else if (page == 4) settings_adjust_time(3600);
    else if (page == 5) { settings_cycle_name(); s_line("control: account", settings_account_name()); }
    else if (page == 6) serial_write("control: default apps shown\n");
    else if (page == 7) { cp_upd_pending = 1; cp_upd_done = 0; cp_upd_latest[0] = '\0'; net_start_fetch("https://api.github.com/repos/cameleonnbss/windclone/releases/latest", "tmp/update.json"); serial_write("control: update check\n"); }
}

void controlwin_open(void)
{
    /* load taskbar settings */
    char buf[64]; int len = state_load("/taskbar.ini", buf, sizeof buf);
    if (len > 0) {
        buf[len] = '\0';
        taskbar_seconds = (buf[0] == '1');
        if (len > 2) taskbar_small_icons = (buf[2] == '1');
        if (len > 4) taskbar_at_top = (buf[4] == '1');
    }
    active = 1;
    page = 0;
    net_edit_field = -1;
    net_err_set = 0;
    s_write("control: opened\n");
    cp_log_page();
}
void controlwin_open_page(int p)
{
    active = 1;
    page = p;
    net_edit_field = -1;
    net_err_set = 0;
    s_write("control: opened page\n");
    cp_log_page();
}
int controlwin_active(void) { return active; }
void controlwin_close(void)
{
    if (!active) return;
    active = 0;
    repairwin_reset();
    s_write("control: closed\n");
}

void controlwin_uac_accepted(void)
{
    if (uac_pending_page < 0) return;
    int p = uac_pending_page;
    uac_pending_page = -1;
    uac_pending_exec = 1;
    page = p;
    cp_action();
    uac_pending_exec = 0;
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

    if (page == 0) {
        int ly = y + 72;
        if (repairwin_click(mx, my, x, y, w, h))
            return;
        if (mx >= cx && mx < cx + 120 && my >= ly + 172 && my < ly + 196) {
            serial_write("control: about WindClone ");
            serial_write(wc_version());
            serial_write("\n");
            return;
        }
    }

    if (page == 1) {
        int ly = y + 72;
        for (int i = 0; i < 4; i++) {
            int bx = cx + 170 + i * 90;
            if (mx >= bx && mx < bx + 80 && my >= ly - 4 && my < ly + 18) {
                settings_set_res(i);
                return;
            }
        }
        const int ss_opts[3] = { 1, 5, 10 };
        for (int i = 0; i < 3; i++) {
            int bx = cx + 170 + i * 60;
            if (mx >= bx && mx < bx + 50 && my >= ly + 28 && my < ly + 50) {
                settings_set_ss_min(ss_opts[i]);
                return;
            }
        }
        /* taskbar options toggles */
        if (mx >= cx && mx < cx + 260) {
            if (my >= ly + 56 && my < ly + 72) { taskbar_seconds = !taskbar_seconds; char b[8]; b[0]=taskbar_seconds?'1':'0'; b[1]=' '; b[2]=taskbar_small_icons?'1':'0'; b[3]=' '; b[4]=taskbar_at_top?'1':'0'; b[5]='\n'; b[6]='\0'; state_save("/taskbar.ini", b, 6); return; }
            if (my >= ly + 76 && my < ly + 92) { taskbar_small_icons = !taskbar_small_icons; char b[8]; b[0]=taskbar_seconds?'1':'0'; b[1]=' '; b[2]=taskbar_small_icons?'1':'0'; b[3]=' '; b[4]=taskbar_at_top?'1':'0'; b[5]='\n'; b[6]='\0'; state_save("/taskbar.ini", b, 6); return; }
            if (my >= ly + 96 && my < ly + 112) { taskbar_at_top = !taskbar_at_top; char b[8]; b[0]=taskbar_seconds?'1':'0'; b[1]=' '; b[2]=taskbar_small_icons?'1':'0'; b[3]=' '; b[4]=taskbar_at_top?'1':'0'; b[5]='\n'; b[6]='\0'; state_save("/taskbar.ini", b, 6); return; }
        }
    }
    if (page == 2) {
        int ly = y + 72;
        int cbx = cx, cby = ly + 60;
        if (mx >= cbx && mx < cbx + 18 && my >= cby && my < cby + 18) {
            settings_set_sound(!settings_sound());
            audio_set_ui_enabled(settings_sound());
            return;
        }
    }
    if (page == 3) {
        int ly = y + 72;
        if (mx >= cx + 165 && mx < cx + 435) {
            if (my >= ly + 46 && my < ly + 70) { net_toggle_mode(); return; }
            for (int f = 0; f < 4; f++) {
                int fyy = ly + 84 + f * 28;
                if (my >= fyy - 6 && my < fyy + 22) { net_begin_edit(f); return; }
            }
        }
    }
    if (mx >= cx && mx < cx + 240 && my >= y + 342 && my < y + 378)
        cp_action();
}

void controlwin_key(int ch)
{
    if (!active) return;
    if (repairwin_key(ch)) return;
    if (net_edit_field >= 0) {
        if (ch == 27) { net_edit_field = -1; net_err_set = 0; serial_write("control: net edit cancel\n"); return; }
        if (ch == '\n') { net_commit_field(); return; }
        if (ch == '\b' || ch == 127) {
            if (net_len > 0) { net_len--; net_buf[net_len] = '\0'; }
            return;
        }
        if ((ch >= '0' && ch <= '9') || ch == '.') {
            if (net_len < 15) { net_buf[net_len++] = (char)ch; net_buf[net_len] = '\0'; }
            return;
        }
        return;
    }
    if (ch == 'q' || ch == 'Q' || ch == 27) { controlwin_close(); return; }
    if (ch >= '1' && ch <= '8') {
        page = ch - '1';
        cp_log_page();
        return;
    }
    if (page == 3) {
        if (ch == 'm' || ch == 'M') { net_toggle_mode(); return; }
        if (ch == 'i' || ch == 'I') { net_begin_edit(0); return; }
        if (ch == 's' || ch == 'S') { net_begin_edit(1); return; }
        if (ch == 'g' || ch == 'G') { net_begin_edit(2); return; }
        if (ch == 'd' || ch == 'D') { net_begin_edit(3); return; }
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
    if (cp_upd_pending && !net_fetch_busy() && !cp_upd_done) {
        /* fetch finished; read result */
        char buf[2048];
        int len = state_load("tmp/update.json", buf, sizeof buf);
        if (len > 0) {
            buf[len] = '\0';
            /* parse tag_name */
            /* find tag_name manually */
            char *p = buf;
            char *found = 0;
            while (*p) {
                if (p[0] == '"' && p[1] == 't' && p[2] == 'a' && p[3] == 'g' &&
                    p[4] == '_' && p[5] == 'n' && p[6] == 'a' && p[7] == 'm' &&
                    p[8] == 'e' && p[9] == '"') { found = p; break; }
                p++;
            }
            if (found) {
                p = found;
                while (*p && *p != ':') p++;
                if (*p == ':') {
                    p++;
                    while (*p == ' ' || *p == '"') p++;
                    int i = 0;
                    while (*p && *p != '"' && *p != ',' && *p != '}' && i < 31) cp_upd_latest[i++] = *p++;
                    cp_upd_latest[i] = '\0';
                }
            }
            if (cp_upd_latest[0]) cp_upd_done = 1;
            else cp_upd_pending = 0;
        } else {
            cp_upd_pending = 0; /* network failed */
        }
    }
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
        put_line(cx, ly, "Version noyau", wc_version(), gfx_rgb(0x1A, 0x1A, 0x1A));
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
        /* free memory */
        uint64_t freemb = (pmm_free_frames() * 4096) / (1024 * 1024);
        char fbuf[32]; int fn = 0; const char *fp = "RAM libre : "; while (fp[fn]) { fbuf[fn] = fp[fn]; fn++; }
        char ft[24]; int fti = 0; uint64_t fv = freemb;
        if (!fv) ft[fti++] = '0'; else { char r[24]; int ri = 0; while (fv) { r[ri++] = (char)('0' + fv % 10); fv /= 10; } while (ri) ft[fti++] = r[--ri]; }
        for (int i = fti - 1; i >= 0; i--) fbuf[fn++] = ft[i];
        fbuf[fn++] = ' '; fbuf[fn++] = 'M'; fbuf[fn++] = 'o'; fbuf[fn] = '\0';
        put_line(cx, ly + 56, "Memoire libre", fbuf, gfx_rgb(0x1A, 0x1A, 0x1A));
        /* uptime */
        uint64_t secs = timer_ticks() / 100;
        uint64_t mins = secs / 60; uint64_t hrs = mins / 60;
        char ubuf[32]; int un = 0;
        /* simple "Xh Ym Zs" */
        char unum[12]; int ui = 0;
        /* hours */
        uint64_t h = hrs; if (!h) unum[ui++] = '0'; else { char r[12]; int ri=0; while(h){r[ri++]=(char)('0'+h%10);h/=10;} while(ri) unum[ui++]=r[--ri]; }
        for (int i=0;i<ui;i++) { ubuf[un++]=unum[i]; } ubuf[un++]='h'; ubuf[un++]=' ';
        uint64_t m = mins % 60; ui=0;
        if (!m) unum[ui++]='0'; else { char r[12]; int ri=0; while(m){r[ri++]=(char)('0'+m%10);m/=10;} while(ri) unum[ui++]=r[--ri]; }
        for (int i=0;i<ui;i++) { ubuf[un++]=unum[i]; } ubuf[un++]='m'; ubuf[un++]=' ';
        uint64_t s = secs % 60; ui=0;
        if (!s) unum[ui++]='0'; else { char r[12]; int ri=0; while(s){r[ri++]=(char)('0'+s%10);s/=10;} while(ri) unum[ui++]=r[--ri]; }
        for (int i=0;i<ui;i++) { ubuf[un++]=unum[i]; } ubuf[un++]='s'; ubuf[un]='\0';
        put_line(cx, ly + 84, "Temps demarrage", ubuf, gfx_rgb(0x1A, 0x1A, 0x1A));
        /* computer name */
        put_line(cx, ly + 112, "Ordinateur", settings_account_name(), gfx_rgb(0x1A, 0x1A, 0x1A));
        /* CPU via cpuid */
        /* vendor */
        unsigned int eax,ebx,ecx,edx;
        __asm__ volatile("cpuid" : "=a"(eax),"=b"(ebx),"=c"(ecx),"=d"(edx) : "a"(0));
        char vend[13]; vend[0]=(char)(ebx);vend[1]=(char)(ebx>>8);vend[2]=(char)(ebx>>16);vend[3]=(char)(ebx>>24);
        vend[4]=(char)(edx);vend[5]=(char)(edx>>8);vend[6]=(char)(edx>>16);vend[7]=(char)(edx>>24);
        vend[8]=(char)(ecx);vend[9]=(char)(ecx>>8);vend[10]=(char)(ecx>>16);vend[11]=(char)(ecx>>24);vend[12]=0;
        put_line(cx, ly + 140, "Processeur", vend, gfx_rgb(0x1A, 0x1A, 0x1A));
        /* about button */
        gfx_round_rect(cx, ly + 172, 120, 24, 4, gfx_rgb(0x00,0x67,0xC0));
        gfx_text_ui(cx + 24, ly + 176, "A propos", gfx_rgb(0xFF,0xFF,0xFF));
    } else if (page == 1) {
        char res[32]; int n = 0;
        uint64_t v = (uint64_t)gfx_width();
        char t[12]; int ti = 0; if (!v) t[ti++] = '0'; while (v) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti) res[n++] = t[--ti];
        res[n++] = 'x';
        v = (uint64_t)gfx_height(); ti = 0; if (!v) t[ti++] = '0'; while (v) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti) res[n++] = t[--ti];
        res[n] = '\0';
        (void)res;
        const char *res_opts[4] = { "800x600", "1024x768", "1280x720", "1280x1024" };
        gfx_text_ui_bold(cx, ly, "Resolution", gfx_rgb(0x33, 0x33, 0x33));
        for (int i = 0; i < 4; i++) {
            int bx = cx + 170 + i * 90;
            uint32_t bg = (i == settings_res()) ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xEE, 0xEE, 0xEE);
            uint32_t fg = (i == settings_res()) ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
            gfx_round_rect(bx, ly - 4, 80, 22, 4, bg);
            gfx_text_ui(bx + 6, ly, res_opts[i], fg);
        }
        /* screensaver timeout */
        gfx_text_ui_bold(cx, ly + 32, "Economiseur (min)", gfx_rgb(0x33, 0x33, 0x33));
        const int ss_opts[3] = { 1, 5, 10 };
        for (int i = 0; i < 3; i++) {
            int bx = cx + 170 + i * 60;
            uint32_t bg = (ss_opts[i] == settings_ss_min()) ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xEE, 0xEE, 0xEE);
            uint32_t fg = (ss_opts[i] == settings_ss_min()) ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
            char lbl[4]; lbl[0] = (char)('0' + ss_opts[i]); lbl[1] = '\0';
            if (ss_opts[i] >= 10) { lbl[0] = '1'; lbl[1] = '0'; lbl[2] = '\0'; }
            gfx_round_rect(bx, ly + 28, 50, 22, 4, bg);
            gfx_text_ui(bx + 16, ly + 32, lbl, fg);
        }
        gfx_text_ui(cx, ly + 56, taskbar_seconds ? "Secondes horloge : oui" : "Secondes horloge : non", gfx_rgb(0x1A,0x1A,0x1A));
        gfx_text_ui(cx, ly + 76, taskbar_small_icons ? "Icones : petites" : "Icones : grandes", gfx_rgb(0x1A,0x1A,0x1A));
        gfx_text_ui(cx, ly + 96, taskbar_at_top ? "Position : haut" : "Position : bas", gfx_rgb(0x1A,0x1A,0x1A));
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
        /* mute checkbox */
        int cbx = cx, cby = ly + 60;
        gfx_round_rect(cbx, cby, 18, 18, 4, settings_sound() ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xEE, 0xEE, 0xEE));
        gfx_text_ui(cbx + 24, cby + 2, "Sons systeme", gfx_rgb(0x1A, 0x1A, 0x1A));
        if (settings_sound()) gfx_text_ui(cbx + 4, cby + 1, "X", gfx_rgb(0xFF, 0xFF, 0xFF));
    } else if (page == 3) {
        int net_on = settings_net_enabled();
        put_line(cx, ly, "Interface", "Ethernet e1000", gfx_rgb(0x1A, 0x1A, 0x1A));
        put_line(cx, ly + 28, "Etat", net_on ? "Connectee" : "Desactivee",
                 net_on ? gfx_rgb(0x10, 0x7C, 0x10) : gfx_rgb(0xB0, 0x20, 0x20));
        {
            int mrow = ly + 56;
            gfx_text_ui_bold(cx, mrow, "Mode", gfx_rgb(0x33, 0x33, 0x33));
            gfx_round_rect(cx + 170, mrow - 4, 130, 24, 4, gfx_rgb(0xDC, 0xE9, 0xF8));
            gfx_frame(cx + 170, mrow - 4, 130, 24, gfx_rgb(0x00, 0x67, 0xC0));
            gfx_text_ui(cx + 180, mrow, settings_net_dhcp() ? "DHCP (auto)" : "Manuel (fixe)", gfx_rgb(0x00, 0x40, 0x80));
            gfx_text_ui(cx + 310, mrow, "M / clic", gfx_rgb(0x66, 0x66, 0x66));
        }
        const char *labels[4] = { "Adresse IP", "Masque", "Passerelle", "DNS" };
        int shown_any = 0;
        for (int f = 0; f < 4; f++) {
            int fyy = ly + 84 + f * 28;
            gfx_text_ui_bold(cx, fyy, labels[f], gfx_rgb(0x33, 0x33, 0x33));
            int vx = cx + 170, vw = 260;
            int editing = (net_edit_field == f);
            gfx_round_rect(vx, fyy - 4, vw, 24, 4, editing ? gfx_rgb(0xE8, 0xF2, 0xFF) : gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(vx, fyy - 4, vw, 24, editing ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xDD, 0xDD, 0xDD));
            const char *v = f == 0 ? settings_net_ip() : f == 1 ? settings_net_mask() :
                            f == 2 ? settings_net_gw() : settings_net_dns();
            if (editing) {
                gfx_text_ui(vx + 8, fyy, net_buf, gfx_rgb(0x1A, 0x1A, 0x1A));
                gfx_fill(vx + 8 + gfx_text_ui_width(net_buf), fyy - 1, 1, 16, gfx_rgb(0x00, 0x67, 0xC0));
            } else if (net_on && f == 0 && net_lease_valid()) {
                char ip[16]; net_ip_str(net_lease_ip(), ip);
                gfx_text_ui(vx + 8, fyy, settings_net_dhcp() ? ip : v, gfx_rgb(0x1A, 0x1A, 0x1A));
                if (settings_net_dhcp()) shown_any = 1;
            } else {
                gfx_text_ui(vx + 8, fyy, v, net_on ? gfx_rgb(0x1A, 0x1A, 0x1A) : gfx_rgb(0x88, 0x88, 0x88));
            }
        }
        (void)shown_any;
        if (net_err_set)
            gfx_text_ui(cx, ly + 200, net_err, gfx_rgb(0xB0, 0x20, 0x20));
        else
            gfx_text_ui(cx, ly + 200, "I IP  S masque  G passerelle  D DNS  M mode  Entree applique", gfx_rgb(0x66, 0x66, 0x66));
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
        /* List real programs in /bin. */
        int row = 0;
        for (uint64_t i = 0; ; i++) {
            struct wc_dirent de;
            if (vfs_dirent(i, &de) < 0) break;
            if (de.namelen < 5 || strncmp(de.name, "bin/", 4) != 0) continue;
            char name[32]; int ni = 0;
            const char *p = de.name + 4;
            while (*p && ni < 31) name[ni++] = *p++;
            name[ni] = '\0';
            gfx_text_ui(cx, ly + row * 18, name, gfx_rgb(0x1A, 0x1A, 0x1A));
            row++;
            if (row > 12) break;
        }
        gfx_text_ui(cx, ly + 14 * 18, "Options par defaut : voir /assoc.ini", gfx_rgb(0x66, 0x66, 0x66));
    } else {
        put_line(cx, ly, "Version installee", wc_version(), gfx_rgb(0x1A, 0x1A, 0x1A));
        if (cp_upd_pending && net_fetch_busy()) {
            put_line(cx, ly + 28, "Derniere version", "chargement...", gfx_rgb(0x66, 0x66, 0x66));
            put_line(cx, ly + 56, "Etat", "Requete en cours", gfx_rgb(0x99, 0x66, 0x00));
        } else if (cp_upd_done) {
            put_line(cx, ly + 28, "Derniere version", cp_upd_latest, gfx_rgb(0x1A, 0x1A, 0x1A));
            int same = (strcmp(cp_upd_latest, wc_version()) == 0);
            put_line(cx, ly + 56, "Etat", same ? "A jour" : "Nouvelle version disponible", same ? gfx_rgb(0x10, 0x7C, 0x10) : gfx_rgb(0xC0, 0x00, 0x00));
        } else if (cp_upd_pending) {
            put_line(cx, ly + 28, "Derniere version", "echec reseau", gfx_rgb(0xC0, 0x00, 0x00));
            put_line(cx, ly + 56, "Etat", "Reseau non disponible", gfx_rgb(0xC0, 0x00, 0x00));
        } else {
            put_line(cx, ly + 28, "Derniere version", "non verifiee", gfx_rgb(0x66, 0x66, 0x66));
            put_line(cx, ly + 56, "Etat", "Cliquez pour verifier", gfx_rgb(0x66, 0x66, 0x66));
        }
        put_line(cx, ly + 84, "Lien", "github.com/cameleonnbss/windclone", gfx_rgb(0x00, 0x67, 0xC0));
    }
    gfx_round_rect(cx, y + 342, 240, 36, 5, gfx_rgb(0x00, 0x67, 0xC0));
    gfx_text_ui(cx + (240 - gfx_text_ui_width(actions[page])) / 2, y + 354,
                actions[page], gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui(cx, y + 396, "Clavier : 1-8 pages, A action, Q fermer", gfx_rgb(0x66, 0x66, 0x66));
    if (page == 0)
        repairwin_draw(x, y, w, h);
}
