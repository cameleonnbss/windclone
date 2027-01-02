/* WindClone — Paramètres. See settings.h.
 *
 * The rail is the point: Windows 11 does not put every setting on one card, it
 * gives each subject a page and leaves the rail in place. The pages below are
 * small, but each one is real - the wallpaper tiles repaint the cached
 * background, the accent dots rewrite the palette, the animation switch stops
 * the compositor's transitions, and the system page reads the version the
 * kernel reports.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "desktop.h"
#include "explorer.h"
#include "disk.h"
#include "fat.h"
#include "fat16.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "initrd.h"
#include "audio.h"
#include "log.h"
#include "mouse.h"
#include "net.h"
#include "rust_json.h"
#include "rust_css.h"
#include "htmlui.h"
#include "http.h"
#include "pmm.h"
#include "procfs.h"
#include "power.h"
#include "rtc.h"
#include "settings.h"
#include "win11.h"
#include "serial.h"
#include "state.h"
#include "version.h"
#include "vfs.h"
#include "wcabi.h"
#include "string.h"
#include "tmpfs.h"
#include "photowin.h"
#include "wallpaper_data.h"
#include "update.h"
#include "sha256.h"
#include "sysinfo.h"

#define C_INK_S w11_ink()
#define C_MUTED_S w11_muted()
#define C_BORDER_S w11_border()
#define C_WHITE_S w11_white()
#define C_ACCENT_S w11_accent()
#define C_CARD_S w11_card()
#define C_BG_S w11_bg()
#define C_SIDE_S w11_side()
#define C_HOVER_S w11_hover()
#define C_HOT_S w11_hover()
#define C_FIELD_S    (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (desktop_theme() ? gfx_rgb(0x2A, 0x2A, 0x2A) : gfx_rgb(0xFF, 0xFF, 0xFF)))

#define SIDE_W  228

static int page = 1;
static int scroll;              /* unused today, kept for long pages */

/* Add-account form on the Accounts page. */
static char add_name[32];
static char add_pw[32];
static int add_name_len;
static int add_pw_len;
static int add_focus;           /* 0 none, 1 name, 2 password */
static char add_status[64];

/* Password change form on the Accounts page. */
static char pw_old[32], pw_new[32], pw_confirm[32];
static int pw_len[3];
static int pw_focus;             /* 0 none, 1 old, 2 new, 3 confirm */
static char pw_status[64];

/* Options de connexion : code PIN a 4 chiffres du compte courant. */
static char pin_buf[8];
static int pin_len;
static int pin_focus;
static char pin_status[64];

/* Manual DNS field on the Network page. */
static int dns_edit;
static char dns_buf[16];
static int dns_len;
static int net_test_active;
static char net_test_status[40];
static void settings_dns_commit(void);
static void settings_lockmsg_commit(void);
static void upd_hist_load(void);
static void bt_devices_log(void);
#define UPD_HIST_MAX 5
static char upd_hist[UPD_HIST_MAX][96];
static int upd_hist_n = 0;

/* Simulated Wi-Fi adapter: deterministic detected networks, a password
 * check and one remembered network restored at boot. */
struct s_wifi_net { const char *ssid; const char *pw; int signal; };
static const struct s_wifi_net wifi_nets[3] = {
    { "WindNet", "windclone", 4 },
    { "WindClone-5G", "windclone5g", 3 },
    { "CafeLibre", "cafe123", 2 },
};
#define WIFI_N 3
static int wifi_sel = -1;
static int wifi_connected = -1;
static int wifi_edit;
static char wifi_pw[32];
static int wifi_pw_len;
static char wifi_status[72];
static char setting_wifi_ssid[32];
static char setting_wifi_pw[32];
static int setting_wifi_on = 1;
static int setting_bt_on = 0;
static int bt_paired_mask = 7; /* bit i : appareil Bluetooth i associe */
static int setting_airplane = 0;
static int setting_saver = 0;
static int setting_accessibility = 0;
static int setting_project = 0;
static int setting_brightness = 100;
static int setting_night_light = 0;
static char setting_device[32] = "WINDCLONE-PC";
static int dev_editing = 0;
static char dev_buf[32];
static int dev_len = 0, dev_fresh = 0;

static void set_copy(char *dst, const char *src, int cap);
static void settings_save(void);
static void settings_datetime_commit(void);
static void page_datetime(int x, int y, int w, int h, int mx, int my);

static int setting_wall = 1;
static char setting_wall_image[96];
static int setting_tz = 0;
#define TZ_COUNT 8
static const int tz_offsets[TZ_COUNT] = { 0, 60, 0, -300, 540, 60, -480, 480 };
static const char *const tz_names[TZ_COUNT] = {
    "UTC", "Europe/Paris", "Europe/London", "America/New_York",
    "Asia/Tokyo", "Europe/Berlin", "America/Los_Angeles", "Asia/Singapore"
};
static const char *const tz_labels[TZ_COUNT] = {
    "UTC (UTC+0)", "Europe/Paris (UTC+1)", "Europe/London (UTC+0)",
    "America/New_York (UTC-5)", "Asia/Tokyo (UTC+9)", "Europe/Berlin (UTC+1)",
    "America/Los_Angeles (UTC-8)", "Asia/Singapore (UTC+8)"
};
#define WALL_IMG_MAX 4
static char wall_imgs[WALL_IMG_MAX][64];
static int wall_img_n = 0;
static int setting_accent = 0;
static int setting_blur = 4;     /* Gauss blur radius 2..10 (default 4) */
static int setting_blur_scope = 0;    /* UI scope: 0 all, 1 terminal, 2 explorer, 3 settings */
static int setting_blur_terminal = 0; /* 0 = inherit global setting_blur */
static int setting_blur_explorer = 0;
static int setting_blur_settings = 0;
static const char *const blur_scope_keys[4] = { "toutes", "terminal", "explorer", "settings" };
static const char *const blur_scope_labels[4] = { "Toutes", "Terminal", "Explorateur", "Paramètres" };

static int blur_scope_radius(int scope)
{
    int v = scope == 1 ? setting_blur_terminal
          : scope == 2 ? setting_blur_explorer
          : scope == 3 ? setting_blur_settings : 0;
    return v > 0 ? v : setting_blur;
}

int settings_blur_radius_for(const char *app)
{
    if (app != NULL && app[0] != '\0') {
        if (strcmp(app, "terminal") == 0 && setting_blur_terminal > 0)
            return setting_blur_terminal;
        if (strcmp(app, "explorer") == 0 && setting_blur_explorer > 0)
            return setting_blur_explorer;
        if (strcmp(app, "settings") == 0 && setting_blur_settings > 0)
            return setting_blur_settings;
    }
    return setting_blur;
}
static int setting_anim = 1;
static int setting_theme = 0;   /* 0 clair, 1 sombre */
static int setting_size = 0;    /* 0 normal, 1 grand */
static int setting_text_scale = 0; /* 0=100%, 1=125%, 2=150% */
static int setting_contrast = 0;   /* high contrast mode */
static int setting_volume = 54; /* 0..100 */
static int setting_sound = 1; /* 1 enabled, 0 muted */
#define APP_VOL_N 5
static const char *const app_vol_keys[APP_VOL_N] = {
    "calc", "notepad", "browser", "media", "system"
};
static const char *const app_vol_labels[APP_VOL_N] = {
    "Calculatrice", "Bloc-notes", "Navigateur", "Lecteur multimedia", "Systeme"
};
static int setting_app_vol[APP_VOL_N] = { 100, 100, 100, 100, 100 };
static int setting_audio_out = 0; /* 0 haut-parleurs, 1 casque */
static int setting_audio_in = 0;  /* 0 microphone, 1 ligne */
static int setting_startup_sound = 1;
static int setting_notif_sound = 1;
static long setting_offset = 0;  /* RTC adjustment, seconds */
static char setting_name[32] = "user";
static int setting_lang = 1;   /* 0 français, 1 anglais */
static int setting_time24 = 1; /* 1 = 24 h, 0 = 12 h (AM/PM) */
static int setting_dst_auto = 0; /* 1 = automatic daylight saving */
static int dt_focus = 0;       /* 1 heure, 2 date */
static int dt_fresh = 0;
static char dt_time_buf[16];
static char dt_date_buf[16];
static int setting_first_day = 0; /* 0 lundi, 1 dimanche */
static int setting_app_txt = 0; /* 0 Bloc-notes, 1 WordPad */
static int setting_app_png = 0; /* 0 Paint, 1 Photos */
static int setting_app_mp4 = 0; /* 0 Lecteur video, 1 Lecteur multimedia */
static int setting_app_md = 0;  /* 0 Bloc-notes, 1 WordPad */
static int setting_app_csv = 0; /* 0 Bloc-notes, 1 WordPad */
static int setting_app_jpg = 0; /* 0 Paint, 1 Photos */
static int setting_app_bmp = 0; /* 0 Paint, 1 Photos */
static int setting_app_pdf = 0; /* 0 Visionneuse PDF, 1 Navigateur */
static int setting_app_zip = 0; /* 0 Decompresseur, 1 Explorateur */
static int setting_app_html = 0; /* 0 Navigateur, 1 Bloc-notes */
static int setting_cookies = 1; /* privacy: autoriser les cookies du navigateur */
static int setting_ss_min = 5; /* screensaver timeout minutes */
static char setting_lock_msg[64] = "Bienvenue sur WindClone";
static int setting_lock_min = 0; /* 0 jamais, 1/5/10 minutes */
static int lockmsg_editing = 0, lockmsg_len = 0, lockmsg_fresh = 0;
static char lockmsg_buf[64];
static int setting_taskbar_auto = 0; /* taskbar auto-hide */
static int setting_mt_snap = 1;      /* Snap Layouts */
static int setting_mt_alttab = 1;    /* Alt+Tab thumbnails */
static int setting_mt_vdesk = 1;     /* virtual desktops */
static int setting_screen_off = 5;   /* screen off delay in minutes, 0 never */
static int setting_sleep = 10;       /* sleep delay in minutes, 0 never */
static int setting_res = 0; /* 0=800x600,1=1024x768,2=1280x720,3=1280x1024 */
static int setting_mon2_pos = 0;   /* 0 = second screen right, 1 = left */
static int setting_mon2_res = 0;   /* 0=800x600, 1=1024x768, 2=1280x720 */
static int setting_mon_primary = 0; /* 0 = screen 0 primary, 1 = screen 1 primary */
static int setting_net_enabled = 1; /* carte réseau active */
static int setting_net_dhcp = 1;
static char setting_net_ip[16] = "10.0.2.15";
static char setting_net_mask[16] = "255.255.255.0";
static char setting_net_gw[16] = "10.0.2.2";
static char setting_net_dns[16] = "10.0.2.3";
static void set_copy(char *d, const char *s, int cap)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void set_copy_line(char *d, const char *s, int cap)
{
    int i = 0;
    while (s && s[i] && s[i] != '\n' && s[i] != '\r' && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static int setting_upd_h = -1, setting_upd_m = -1, setting_upd_found = 0;
static char startpin_names[24][24];
static int  startpin_sizes[24];
static int  startpin_n = 0;
static int  startpin_init = 0;
static int  setting_dnd_on = 0;
static int  setting_dnd_start = 22;
static int  setting_dnd_end = 7;
/* Variables SETX persistantes : lignes setx_<NOM>=<valeur> dans /settings.ini. */
#define SETX_MAX 16
#define SETX_NAME 24
#define SETX_VAL 64
static int  setx_n = 0;
static char setx_names[SETX_MAX][SETX_NAME];
static char setx_vals[SETX_MAX][SETX_VAL];
/* Variables SETX /M (systeme) : lignes setxsys_<NOM>=<valeur>, separees. */
static int  setx_sys_n = 0;
static char setx_sys_names[SETX_MAX][SETX_NAME];
static char setx_sys_vals[SETX_MAX][SETX_VAL];
/* Lot 30: per-application notification switches, persisted in [reseau]. */
static const char *const notif_app_keys[5] = {
    "note", "wordpad", "browser", "download", "calendar"
};
static const char *const notif_app_labels[5] = {
    "Bloc-notes", "WordPad", "Navigateur", "Telechargements", "Calendrier"
};
static int setting_notif_app[5] = { 1, 1, 1, 1, 1 };
static void settings_save(void);
static int  name_editing = 0;
static char name_buf[32];
static int  name_len = 0;
static int  name_fresh = 0;   /* prefilled name: first key replaces it */
static int  disp_editing = 0;
static char disp_buf[32];
static int  disp_len = 0;
static int  disp_fresh = 0;
static char setting_display_name[32];
static int  setting_account_type = 0;   /* 0 administrateur, 1 standard */
static char setting_account_photo[96];
static char privacy_status[48];
static char setting_weather_city[48] = "Lille";
static int setting_weather_city_chosen = 0;
static char sec_last[24];
static int  sec_files = 0;
static int  sec_threats = 0;
static int  sec_rt = 1;            /* protection en temps reel */
static char sec_def_date[12];      /* date de la base de signatures */
#define SEC_DEF_VERSION 1
#define SEC_HIST_MAX 8
static char sec_hist[SEC_HIST_MAX][128];
static int  sec_hist_n = 0;
static void sec_hist_load(void);
static void sec_hist_save(void);
static void sec_ensure_def(void);
static char upd_last[24];
static char upd_result[128];
static int  upd_pending = 0;
static int  upd_retries = 0;     /* retries after an unreadable API reply */
static int  upd_fallback = 0;    /* API answered 403: releases.atom tried */
static int  upd_available = 0;   /* a newer version was found online */
static int  upd_dl_pending = 0;  /* update package download in flight */
static int  upd_staged = 0;      /* package staged in /update/staged.pkg */
static char upd_remote[24];
static char upd_pkg_url[192];
static char upd_sha_url[200];
static char upd_source[12];      /* "github" or "server" */
static char upd_ver_url[192];    /* URL used for the version check */
static int  upd_dl_stage = 0;    /* 1 = package, 2 = checksum file */
static int  upd_pct = 0;          /* download progress 0..100 */
static int  upd_pkg_have = 0;
static uint8_t upd_pkg_buf[128 * 1024];
static int  city_editing = 0;
static char city_buf[48];
static int  city_len = 0;
static int  city_fresh = 0;

static const struct {
    const char *key;
    enum wc_icon icon;
} nav[] = {
    { "system",          WC_ICON_SYSTEM },
    { "personalization", WC_ICON_PERSONALIZATION },
    { "network",           WC_ICON_NETWORK },
    { "accounts",          WC_ICON_USER },
    { "applications",     WC_ICON_STORE },
    { "about",            WC_ICON_INFO },
    { "display",          WC_ICON_PC },
    { "time_language",    WC_ICON_CLOCK },
    { "sound",            WC_ICON_TRAY_VOLUME },
    { "applications_par_defaut", WC_ICON_STORE },
    { "accessibilite",    WC_ICON_SETTINGS },
    { "Confidentialité",  WC_ICON_NETWORK_GLOBE },
    { "securite",         WC_ICON_WARNING },
    { "mise_a_jour",      WC_ICON_UPDATE },
    { "notifications",    WC_ICON_INFO },
    { "bluetooth_et_appareils", WC_ICON_BLUETOOTH },
    { "ecran_de_verrouillage", WC_ICON_SCREENSAVER },
    { "reinitialiser", WC_ICON_WARNING },
};
#define NAV_N ((int)(sizeof nav / sizeof nav[0]))
/* Pages fixes hors rail : 15 stockage, 16 alimentation, 17 date/heure. Les
 * trois entrees ajoutees du rail ouvrent les pages 18, 19 et 20. */
static int nav_page(int i) { return i == 15 ? 18 : (i == 16 ? 19 : (i == 17 ? 20 : i)); }
static int search_page_id(int id)
{
    if (id < 15) return id;
    if (id == 15) return 18;
    if (id == 16) return 19;
    if (id == 17) return 15;
    if (id == 18) return 16;
    if (id == 19) return 17;
    return 20;
}

static int nav_y(int y, int i)
{
    return y + 104 + i * 29;
}

/* ---- Recherche de parametres (champ en haut du rail) ---- */
#define SEARCH_PAGES 21
#define SEARCH_MAX 8
static int search_focus = 0;
static char search_buf[32];
static int search_len = 0;
static const char *const search_keywords[SEARCH_PAGES] = {
    "systeme system memoire processeur volume langue icones",
    "personnalisation personalization fond ecran wallpaper couleur theme accent barre des taches",
    "reseau network wifi dns ip carte",
    "comptes accounts compte utilisateur mot de passe pin photo",
    "applications apps desinstaller programmes",
    "a propos about version windclone",
    "affichage display ecran resolution echelle",
    "heure et langue time language date fuseau horaire",
    "son sound volume micro haut-parleurs audio",
    "applications par defaut default apps associations fichiers",
    "accessibilite accessibility contraste texte",
    "confidentialite privacy vie privee",
    "securite security protection analyse antivirus",
    "mise a jour update windows",
    "notifications alertes ne pas deranger",
    "bluetooth et appareils devices souris clavier casque imprimante manette associer connecter",
    "ecran de verrouillage lock screen message accueil verrouillage automatique inactivite code pin mot de passe",
    "stockage storage disque espace",
    "alimentation power batterie veille ecran",
    "date et heure date_heure horloge",
    "reinitialiser reset usine effacer reglages fichiers utilisateur redemarrer"
};
static const char *const search_extra_labels[4] = { "Stockage", "Alimentation", "Date et heure", "Reinitialiser" };

static char search_lc(char c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}
static const char *search_page_key(int id)
{
    if (id < NAV_N) return nav[id].key;
    return id == 17 ? "stockage" : (id == 18 ? "alimentation" :
           (id == 19 ? "date_heure" : "reinitialiser"));
}
static void search_label(int id, char *out, int cap)
{
    const char *s = id < NAV_N ? tr(nav[id].key) : tr(search_extra_labels[id - NAV_N]);
    int i = 0;
    while (s && s[i] && i < cap - 1) { out[i] = s[i]; i++; }
    out[i] = '\0';
}
static int search_has(const char *hay, const char *q)
{
    int ql = 0; while (q[ql]) ql++;
    if (ql == 0) return 0;
    for (int i = 0; hay && hay[i]; i++) {
        int j = 0;
        while (j < ql && hay[i + j] && search_lc(hay[i + j]) == search_lc(q[j])) j++;
        if (j == ql) return 1;
    }
    return 0;
}
static int search_fill(const char *q, int *ids, int max, int *total)
{
    int n = 0, tot = 0;
    if (!q || !q[0]) { if (total) *total = 0; return 0; }
    for (int id = 0; id < SEARCH_PAGES; id++) {
        char lbl[64];
        search_label(id, lbl, (int)sizeof lbl);
        if (search_has(lbl, q) || search_has(search_page_key(id), q) || search_has(search_keywords[id], q)) {
            tot++;
            if (n < max) ids[n++] = id;
        }
    }
    if (total) *total = tot;
    return n;
}
static void settings_search_log(void)
{
    int ids[SEARCH_MAX]; int tot = 0;
    search_fill(search_buf, ids, SEARCH_MAX, &tot);
    serial_write("settings: search ");
    serial_write(search_buf[0] ? search_buf : "(vide)");
    serial_write(" matches ");
    serial_write_dec((uint64_t)tot);
    serial_write("\n");
}
static void settings_search_open(int id)
{
    search_focus = 0; search_len = 0; search_buf[0] = '\0';
    int p = search_page_id(id);
    settings_open_page(p);
    if (p == 15) serial_write("settings: page stockage\n");
    if (p == 16) serial_write("settings: page power\n");
}

/* A section heading with the Windows 11 spacing: 20 px semibold, muted
 * subheading, then a 20 px gap before the first control. */
static void heading(int x, int y, const char *title, const char *sub)
{
    gfx_text_ui_big(x, y, title, C_INK_S);
    if (sub != NULL)
        gfx_text_ui(x, y + 30, sub, C_MUTED_S);
}

static void card(int x, int y, int w, int h)
{
    /* Windows 11 settings card: 8 px corners, hairline border, soft lower edge. */
    gfx_round_rect(x, y + 1, w, h, 8, w11_is_dark() ? gfx_rgb(0x18, 0x18, 0x18) : gfx_rgb(0xEC, 0xEC, 0xEC));
    gfx_round_rect(x, y, w, h, 8, C_BORDER_S);
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 7, C_CARD_S);
}

static void row(int x, int y, int w, const char *label, const char *value)
{
    gfx_text_ui(x, y, label, C_MUTED_S);
    gfx_text_ui(x + w - gfx_text_ui_width(value), y, value, C_INK_S);
}

/* The wallpaper's own 1024x768 bytes, sampled into a thumbnail. Nearest is
 * enough at 150x86 and costs one division per pixel. */
static void wall_thumb(int x, int y, int w, int h)
{
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int sx = col * wallpaper_w / w;
            int sy = row * wallpaper_h / h;
            if (sx >= wallpaper_w) sx = wallpaper_w - 1;
            if (sy >= wallpaper_h) sy = wallpaper_h - 1;
            const uint8_t *p = wallpaper_rgb + (sy * wallpaper_w + sx) * 3;
            gfx_pixel(x + col, y + row, gfx_rgb(p[0], p[1], p[2]));
        }
    }
}

static int wall_img_ext(const char *name)
{
    int n = 0; while (name[n]) n++;
    if (n > 4) {
        const char *e = name + n - 4;
        if ((e[0] == '.' && (e[1] == 'p' || e[1] == 'P') && (e[2] == 'n' || e[2] == 'N') && (e[3] == 'g' || e[3] == 'G'))) return 1;
        if ((e[0] == '.' && (e[1] == 'j' || e[1] == 'J') && (e[2] == 'p' || e[2] == 'P') && (e[3] == 'g' || e[3] == 'G'))) return 1;
        if ((e[0] == '.' && (e[1] == 'b' || e[1] == 'B') && (e[2] == 'm' || e[2] == 'M') && (e[3] == 'p' || e[3] == 'P'))) return 1;
    }
    if (n > 5) {
        const char *e = name + n - 5;
        if ((e[0] == '.' && (e[1] == 'j' || e[1] == 'J') && (e[2] == 'p' || e[2] == 'P') && (e[3] == 'e' || e[3] == 'E') && (e[4] == 'g' || e[4] == 'G'))) return 1;
    }
    return 0;
}

static void wall_images_scan(void)
{
    wall_img_n = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; wall_img_n < WALL_IMG_MAX && vfs_dirent(i, &de) == 0; i++) {
        if (de.flags & WC_ENTRY_DIR) continue;
        const char *name = de.name;
        if (name[0] == '/') name++;
        if (strncmp(name, "Images/", 7) != 0) continue;
        const char *base = name + 7;
        if (base[0] == '\0') continue;
        int nested = 0;
        for (int z = 0; base[z]; z++) if (base[z] == '/') { nested = 1; break; }
        if (nested) continue;
        if (!wall_img_ext(base)) continue;
        int k = 0;
        while (base[k] && k < 63) { wall_imgs[wall_img_n][k] = base[k]; k++; }
        wall_imgs[wall_img_n][k] = '\0';
        wall_img_n++;
    }
    for (int i = 1; i < wall_img_n; i++) {
        char tmp[64]; int k = 0;
        while (wall_imgs[i][k]) { tmp[k] = wall_imgs[i][k]; k++; }
        tmp[k] = '\0';
        int j = i - 1;
        while (j >= 0 && strcmp(wall_imgs[j], tmp) > 0) {
            k = 0; while (wall_imgs[j][k]) { wall_imgs[j + 1][k] = wall_imgs[j][k]; k++; }
            wall_imgs[j + 1][k] = '\0';
            j--;
        }
        k = 0; while (tmp[k]) { wall_imgs[j + 1][k] = tmp[k]; k++; }
        wall_imgs[j + 1][k] = '\0';
    }
}

static void wall_img_thumb(const char *path, int tx, int ty, int tw, int th)
{
    gfx_fill(tx, ty, tw, th, C_CARD_S);
    int iw = 0, ih = 0;
    const uint8_t *src = photowin_decode_file(path, &iw, &ih);
    if (src == NULL || iw <= 0 || ih <= 0) return;
    int sx = 0, sy = 0;
    if (iw * th > ih * tw) sx = (iw - ih * tw / th) / 2;
    else sy = (ih - iw * th / tw) / 2;
    for (int row = 0; row < th; row++) {
        for (int col = 0; col < tw; col++) {
            int px = sx + col * iw / tw;
            int py = sy + row * ih / th;
            if (px >= iw) px = iw - 1;
            if (py >= ih) py = ih - 1;
            const uint8_t *p = src + (py * iw + px) * 3;
            gfx_pixel(tx + col, ty + row, gfx_rgb(p[0], p[1], p[2]));
        }
    }
}

static void mt_toggle(int x, int y, int w, const char *label, const char *desc, int on)
{
    gfx_round_rect(x, y, w, 24, 8, C_CARD_S);
    gfx_round_rect(x, y, w, 24, 8, C_BORDER_S);
    gfx_text_ui(x + 12, y + 5, label, C_INK_S);
    int dw = gfx_text_ui_width(desc);
    if (dw < w - 92) gfx_text_ui(x + w - 64 - dw, y + 5, desc, C_MUTED_S);
    int tx = x + w - 54, ty = y + 2;
    gfx_round_rect(tx, ty, 44, 20, 10, on ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(tx + (on ? 24 : 2), ty + 2, 16, 16, 8, C_WHITE_S);
}

static void page_system(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    (void)mx;
    (void)my;
    heading(x, y, tr("system"), tr("about_pc"));
    card(x, y + 48, w, 136);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_PC, 48), 48, x + 22, y + 60);
    if (dev_editing) {
        gfx_round_rect(x + 82, y + 56, 214, 22, 4, C_FIELD_S);
        gfx_round_rect(x + 82, y + 56, 214, 22, 4, C_ACCENT_S);
        gfx_text_ui_ellipsis(x + 88, y + 60, dev_buf, 202, C_INK_S);
        int dcx = x + 88 + gfx_text_ui_width(dev_buf);
        if (dcx > x + 290) dcx = x + 290;
        gfx_fill(dcx, y + 60, 1, 14, C_INK_S);
    } else {
        gfx_text_ui_bold(x + 86, y + 64, setting_device, C_INK_S);
    }
    gfx_text_ui(x + 86, y + 84, dev_editing ?
                tr("tapez_le_nom_entree_pour_valider_echap_pour_annuler") :
                tr("device_name_hint"), C_MUTED_S);
    {
        int rbx = x + w - 104, rby = y + 58;
        const char *rbtn = tr(dev_editing ? "valider" : "rename");
        gfx_round_rect(rbx, rby, 80, 24, 4, C_ACCENT_S);
        gfx_text_ui(rbx + (80 - gfx_text_ui_width(rbtn)) / 2, rby + 6, rbtn, C_WHITE_S);
    }
    int colw = (w - 44) / 2;
    row(x + 22, y + 110, colw - 12, tr("processor"), tr("x86_64, 1 cœur"));
    row(x + 22 + colw, y + 110, colw - 12, tr("memory"), tr("512 Mo"));
    row(x + 22, y + 132, colw - 12, tr("kernel"), tr("Monolithique, ring 0/3"));
    row(x + 22 + colw, y + 132, colw - 12, tr("graphics"), tr("Logicielle (framebuffer)"));
    {
        char vb[48]; int vn = 0;
        const char *vp = "WindClone ";
        for (int i = 0; vp[i] && vn < 46; i++) vb[vn++] = vp[i];
        const char *vv = wc_version();
        for (int i = 0; vv[i] && vn < 47; i++) vb[vn++] = vv[i];
        vb[vn] = '\0';
        row(x + 22, y + 154, colw - 12, tr("edition"), vb);
    }

    gfx_text_ui_bold(x, y + 196, tr("specifications_de_lappareil"), C_INK_S);
    gfx_text_ui(x, y + 216, tr("aucun_disque_dur__le_systeme_demarre_du_dvd"), C_MUTED_S);
    gfx_text_ui(x, y + 232, tr("les_fichiers_sont_en_memoire_et_disparaissent_a_larret"), C_MUTED_S);

    /* Display section: read-only resolution fixed by the bootloader. */
    int ry = y + 254;
    gfx_fill(x, ry - 6, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, ry, tr("display"), C_INK_S);
    char rbuf[32];
    int rw = gfx_width();
    int rp = 0;
    if (rw >= 1000) { rbuf[rp++] = (char)('0' + rw / 1000); rw %= 1000; }
    rbuf[rp++] = (char)('0' + rw / 100); rw %= 100;
    rbuf[rp++] = (char)('0' + rw / 10); rw %= 10;
    rbuf[rp++] = (char)('0' + rw);
    rbuf[rp++] = ' '; rbuf[rp++] = 'x'; rbuf[rp++] = ' ';
    rw = gfx_height();
    if (rw >= 1000) { rbuf[rp++] = (char)('0' + rw / 1000); rw %= 1000; }
    rbuf[rp++] = (char)('0' + rw / 100); rw %= 100;
    rbuf[rp++] = (char)('0' + rw / 10); rw %= 10;
    rbuf[rp++] = (char)('0' + rw);
    rbuf[rp] = 0;
    gfx_text_ui(x, ry + 20, tr("resolution"), C_MUTED_S);
    gfx_text_ui(x + 130, ry + 20, rbuf, C_INK_S);
    gfx_text_ui(x + 300, ry + 20, tr("bootloader_fixed"), C_MUTED_S);

    /* Real controls for the clock and the volume. */
    int cy = y + 296;
    gfx_fill(x, cy - 8, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, cy, tr("time_volume"), C_INK_S);
    int hh = -1, mm = -1;
    rtc_now(&hh, &mm, 0);
    char tbuf[8];
    if (hh >= 0 && mm >= 0) {
        tbuf[0] = (char)('0' + hh / 10); tbuf[1] = (char)('0' + hh % 10);
        tbuf[2] = ':';
        tbuf[3] = (char)('0' + mm / 10); tbuf[4] = (char)('0' + mm % 10);
        tbuf[5] = '\0';
    } else {
        tbuf[0] = '-'; tbuf[1] = '-'; tbuf[2] = ':'; tbuf[3] = '-'; tbuf[4] = '-';
        tbuf[5] = '\0';
    }
    gfx_text_ui(x, cy + 22, tr("system_time"), C_MUTED_S);
    gfx_text_ui(x + 130, cy + 22, tbuf, C_INK_S);
    static const char *const tlabels[4] = { "-1 h", "+1 h", "-5 min", "+5 min" };
    for (int i = 0; i < 4; i++) {
        int bx = x + 220 + i * 68;
        gfx_round_rect(bx, cy + 16, 62, 24, 4, C_CARD_S);
        gfx_round_rect(bx, cy + 16, 62, 24, 4, C_BORDER_S);
        gfx_text_ui(bx + (62 - gfx_text_ui_width(tlabels[i])) / 2, cy + 22,
                    tlabels[i], C_INK_S);
    }
    /* Volume and brightness: two real sliders on the same row, each in its
     * half of the page; a click sets the value and repaints the desktop. */
    int halfw = w / 2;
    gfx_text_ui(x, cy + 52, tr("volume"), C_MUTED_S);
    int vx = x + 70, vw = halfw - 70 - 46;
    if (vw < 40) vw = 40;
    gfx_round_rect(vx, cy + 57, vw, 8, 4, gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_round_rect(vx, cy + 57, vw * setting_volume / 100, 8, 4, C_ACCENT_S);
    gfx_round_rect(vx + vw * setting_volume / 100 - 6, cy + 52, 12, 12, 6, C_ACCENT_S);
    char pbuf[8];
    int pv = setting_volume, pn = 0;
    if (pv >= 100) { pbuf[pn++] = '1'; pbuf[pn++] = '0'; pbuf[pn++] = '0'; }
    else { if (pv >= 10) pbuf[pn++] = (char)('0' + pv / 10); pbuf[pn++] = (char)('0' + pv % 10); }
    pbuf[pn++] = ' '; pbuf[pn++] = '%'; pbuf[pn] = '\0';
    gfx_text_ui(x + halfw - 8 - gfx_text_ui_width(pbuf), cy + 52, pbuf, C_INK_S);
    int bx0 = x + halfw + 10;
    gfx_text_ui(bx0, cy + 52, tr("brightness"), C_MUTED_S);
    int bsx = x + halfw + 84, bsw = w - halfw - 130;
    if (bsw < 40) bsw = 40;
    gfx_round_rect(bsx, cy + 57, bsw, 8, 4, gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_round_rect(bsx, cy + 57, bsw * setting_brightness / 100, 8, 4, C_ACCENT_S);
    gfx_round_rect(bsx + bsw * setting_brightness / 100 - 6, cy + 52, 12, 12, 6, C_ACCENT_S);
    char bbuf[8];
    int bv = setting_brightness, bn = 0;
    if (bv >= 100) { bbuf[bn++] = '1'; bbuf[bn++] = '0'; bbuf[bn++] = '0'; }
    else { if (bv >= 10) bbuf[bn++] = (char)('0' + bv / 10); bbuf[bn++] = (char)('0' + bv % 10); }
    bbuf[bn++] = ' '; bbuf[bn++] = '%'; bbuf[bn] = '\0';
    gfx_text_ui(x + w - gfx_text_ui_width(bbuf), cy + 52, bbuf, C_INK_S);

    /* Language and desktop icon size share one compact band. */
    int ly = cy + 108;
    gfx_fill(x, ly - 8, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, ly, tr("language"), C_INK_S);
    static const char *const llabels[2] = { "Français", "English" };
    for (int i = 0; i < 2; i++) {
        int bx = x + i * 100;
        uint32_t bg = (i == setting_lang) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == setting_lang) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, ly + 22, 90, 24, 4, bg);
        if (i != setting_lang) gfx_round_rect(bx, ly + 22, 90, 24, 4, C_BORDER_S);
        gfx_text_ui(bx + (90 - gfx_text_ui_width(llabels[i])) / 2, ly + 28, llabels[i], fg);
    }
    gfx_text_ui(x, ly + 54, tr("restart_needed"), C_MUTED_S);
    int ix = x + 250;
    gfx_text_ui_bold(ix, ly, tr("Taille des icones du bureau"), C_INK_S);
    static const char *const isz_labels[3] = { "Petites", "Moyennes", "Grandes" };
    for (int i = 0; i < 3; i++) {
        int bx = ix + i * 96;
        uint32_t bg = (i == desktop_icon_size) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == desktop_icon_size) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, ly + 22, 88, 24, 4, bg);
        if (i != desktop_icon_size) gfx_round_rect(bx, ly + 22, 88, 24, 4, C_BORDER_S);
        gfx_text_ui(bx + (88 - gfx_text_ui_width(tr(isz_labels[i]))) / 2, ly + 28, tr(isz_labels[i]), fg);
    }

    /* Multitasking: Snap Layouts, Alt+Tab thumbnails and virtual desktops. */
    int my2 = y + 476;
    gfx_fill(x, my2 - 8, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, my2, tr("Multitache"), C_INK_S);
    mt_toggle(x, my2 + 24, w, tr("Snap Layouts"), tr("Alignement des fenetres"), setting_mt_snap);
    mt_toggle(x, my2 + 50, w, tr("Alt+Tab (vignettes)"), tr("Apercu des fenetres"), setting_mt_alttab);
    mt_toggle(x, my2 + 76, w, tr("Bureaux virtuels"), tr("Bureau supplementaire"), setting_mt_vdesk);
}

static void page_personalisation(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    heading(x, y, tr("personalization"), tr("fond_decran_couleur_et_effets"));

    gfx_text_ui_bold(x, y + 64, tr("wallpaper"), C_INK_S);
    int tw = (w - 24) / 3;
    if (tw > 170) tw = 170;
    int th = tw * 9 / 16;
    for (int i = 0; i < 3; i++) {
        int tx = x + i * (tw + 12);
        int ty = y + 90;
        int hot = mx >= tx && mx < tx + tw && my >= ty && my < ty + th;
        int selected = (setting_wall_image[0] == '\0' && i + 1 == desktop_wall_style());
        gfx_round_rect(tx - 2, ty - 2, tw + 4, th + 4, 7,
                       selected ? C_ACCENT_S :
                       hot ? gfx_rgb(0x8A, 0x8A, 0x8A) : C_BORDER_S);
        if (i == 0) {
            wall_thumb(tx, ty, tw, th);
        } else if (i == 1) {
            gfx_gradient_v(tx, ty, tw, th, gfx_rgb(0x10, 0x50, 0x60),
                           gfx_rgb(0x05, 0x18, 0x2C));
            gfx_round_rect(tx + tw / 3, ty + th / 4, tw / 3, th / 2, th / 5,
                           gfx_rgb(0x30, 0xC8, 0xB4));
            gfx_round_rect(tx + tw / 2 - tw / 8, ty + th / 2 - th / 8,
                           tw / 4, th / 4, th / 6, gfx_rgb(0x8A, 0x5C, 0xF0));
        } else {
            gfx_gradient_v(tx, ty, tw, th, gfx_rgb(0x0A, 0x14, 0x28),
                           gfx_rgb(0x01, 0x03, 0x08));
            gfx_round_rect(tx + tw / 3, ty + th / 3, tw / 3, th / 3, th / 5,
                           gfx_rgb(0x1B, 0x4F, 0x96));
        }
        const char *name = i == 0 ? tr("Photo") : i == 1 ? tr("Aurore") : tr("Nuit");
        gfx_text_ui(tx, ty + th + 8, name,
                    selected ? C_ACCENT_S : C_MUTED_S);
    }

    int ay = y + 90 + th + 40;
    gfx_text_ui_bold(x, ay, tr("Couleur d'accent"), C_INK_S);
    for (int i = 0; i < 5; i++) {
        int cx = x + 22 + i * 38, cy = ay + 36;
        uint32_t col = i == 0 ? gfx_rgb(0x00, 0x78, 0xD4)
                     : i == 1 ? gfx_rgb(0x10, 0x7C, 0x10)
                     : i == 2 ? gfx_rgb(0x71, 0x4C, 0xB0)
                     : i == 3 ? gfx_rgb(0xC2, 0x4B, 0x0C)
                              : gfx_rgb(0xD1, 0x34, 0x38);
        if (i == desktop_accent_index())
            gfx_round_rect(cx - 14, cy - 14, 28, 28, 14, C_INK_S);
        gfx_round_rect(cx - 11, cy - 11, 22, 22, 11, col);
    }

    /* Desktop icon size: 32, 44 or 56 px (index 0, 1, 2). */
    gfx_text_ui_bold(x + 220, ay, tr("Taille des icones"), C_INK_S);
    static const char *const isz_px[3] = { "32", "44", "56" };
    for (int i = 0; i < 3; i++) {
        int bx = x + 220 + i * 78;
        int by = ay + 30;
        uint32_t bg = (i == desktop_icon_size) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == desktop_icon_size) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 70, 28, 4, bg);
        if (i != desktop_icon_size) gfx_round_rect(bx, by, 70, 28, 4, C_BORDER_S);
        gfx_text_ui(bx + (70 - gfx_text_ui_width(isz_px[i])) / 2, by + 7,
                    isz_px[i], fg);
    }

    int ey = ay + 80;
    gfx_text_ui_bold(x, ey, tr("Effets"), C_INK_S);
    gfx_text_ui(x, ey + 24, tr("animations_des_fenetres_et_des_menus"), C_MUTED_S);
    int tgx = x + w - 52, tgy = ey + 18;
    gfx_round_rect(tgx, tgy, 44, 24, 12, ui_anim ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(tgx + (ui_anim ? 22 : 2), tgy + 2, 20, 20, 10, C_WHITE_S);
    /* Rayon du flou gaussien Mica/Acrylique : presets cliquables. */
    gfx_text_ui_bold(x + 250, ey, tr("Flou Mica (gaussien)"), C_INK_S);
    {
        static const int bl_opts[5] = { 2, 4, 6, 8, 10 };
        static const char *const bl_lbl[5] = { "2", "4", "6", "8", "10" };
        int cur_blur = blur_scope_radius(setting_blur_scope);
        for (int i = 0; i < 5; i++) {
            int bx = x + 250 + i * 38, by = ey + 22;
            uint32_t bg = (cur_blur == bl_opts[i]) ? C_ACCENT_S : C_CARD_S;
            uint32_t fg = (cur_blur == bl_opts[i]) ? C_WHITE_S : C_INK_S;
            gfx_round_rect(bx, by, 34, 26, 4, bg);
            if (cur_blur != bl_opts[i]) gfx_round_rect(bx, by, 34, 26, 4, C_BORDER_S);
            gfx_text_ui(bx + (34 - gfx_text_ui_width(bl_lbl[i])) / 2, by + 6, bl_lbl[i], fg);
        }
    }

    int ty = ey + 60;
    gfx_text_ui_bold(x, ty, tr("theme"), C_INK_S);
    gfx_text_ui(x, ty + 24, setting_theme ? tr("Sombre") : tr("Clair"), C_MUTED_S);
    for (int i = 0; i < 2; i++) {
        int bx = x + 150 + i * 84, by = ty + 14;
        const char *lbl = i ? tr("Sombre") : tr("Clair");
        uint32_t bg = (setting_theme == i) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (setting_theme == i) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 76, 28, 4, bg);
        if (setting_theme != i) gfx_frame(bx, by, 76, 28, C_BORDER_S);
        gfx_text_ui(bx + (76 - gfx_text_ui_width(lbl)) / 2, by + 7, lbl, fg);
    }
    int thx = x + w - 52, thy = ty + 18;
    gfx_round_rect(thx, thy, 44, 24, 12, setting_theme ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(thx + (setting_theme ? 22 : 2), thy + 2, 20, 20, 10, C_WHITE_S);
    /* Per-app blur scope: the chip cycles Toutes / Terminal / Explorateur /
     * Parametres and routes the five radius presets above to that app. */
    {
        int sbx = x + 334, sby = ty + 14, sbw = 136, sbh = 28;
        int hov = mx >= sbx && mx < sbx + sbw && my >= sby && my < sby + sbh;
        gfx_round_rect(sbx, sby, sbw, sbh, 4, setting_blur_scope ? C_CARD_S : C_ACCENT_S);
        gfx_round_rect(sbx, sby, sbw, sbh, 4,
                       hov || !setting_blur_scope ? C_ACCENT_S : C_BORDER_S);
        char sbuf[48]; int sn = 0;
        const char *pre = "Flou : ";
        while (pre[sn]) { sbuf[sn] = pre[sn]; sn++; }
        const char *lab = blur_scope_labels[setting_blur_scope];
        for (int k = 0; lab[k]; k++) sbuf[sn++] = lab[k];
        sbuf[sn] = '\0';
        gfx_text_ui(sbx + (sbw - gfx_text_ui_width(sbuf)) / 2, sby + 7, sbuf,
                    setting_blur_scope ? C_INK_S : C_WHITE_S);
    }

    int sy = ty + 60;
    gfx_text_ui_bold(x, sy, tr("Taille de l'interface"), C_INK_S);
    gfx_text_ui(x, sy + 24, setting_size ? tr("Grande") : tr("Normale"), C_MUTED_S);
    int tsx = x + w - 52, tsy = sy + 18;
    gfx_round_rect(tsx, tsy, 44, 24, 12, setting_size ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(tsx + (setting_size ? 22 : 2), tsy + 2, 20, 20, 10, C_WHITE_S);

    gfx_text_ui_bold(x + 200, sy, tr("Écran de veille"), C_INK_S);
    {
        static const int ss_opts[3] = { 1, 5, 10 };
        static const char *const ss_lbl[3] = { "1 min", "5 min", "10 min" };
        for (int i = 0; i < 3; i++) {
            int bx = x + 310 + i * 58, by = sy + 14;
            uint32_t bg = (settings_ss_min() == ss_opts[i]) ? C_ACCENT_S : C_CARD_S;
            uint32_t fg = (settings_ss_min() == ss_opts[i]) ? C_WHITE_S : C_INK_S;
            gfx_round_rect(bx, by, 54, 28, 4, bg);
            if (settings_ss_min() != ss_opts[i]) gfx_frame(bx, by, 54, 28, C_BORDER_S);
            gfx_text_ui(bx + (54 - gfx_text_ui_width(ss_lbl[i])) / 2, by + 7, ss_lbl[i], fg);
        }
    }

    /* Images de /Images : vignettes reelles decodees depuis le dossier. */
    wall_images_scan();
    int iy = sy + 58;
    gfx_text_ui_bold(x, iy, tr("Images de /Images"), C_INK_S);
    int iw = 116, ih = 44, gap = 10;
    for (int i = 0; i < wall_img_n && i < WALL_IMG_MAX; i++) {
        int tx = x + i * (iw + gap), ty2 = iy + 22;
        char path[128]; int pi = 0;
        const char *pre = "/Images/";
        while (pre[pi]) { path[pi] = pre[pi]; pi++; }
        for (int k = 0; wall_imgs[i][k] && pi < 127; k++) path[pi++] = wall_imgs[i][k];
        path[pi] = '\0';
        int sel = setting_wall_image[0] != '\0' && strcmp(setting_wall_image, path) == 0;
        gfx_round_rect(tx - 2, ty2 - 2, iw + 4, ih + 4, 5, sel ? C_ACCENT_S : C_BORDER_S);
        wall_img_thumb(path, tx, ty2, iw, ih);
        gfx_text_ui_ellipsis(tx, ty2 + ih + 5, wall_imgs[i], iw,
                             sel ? C_ACCENT_S : C_MUTED_S);
    }
    if (wall_img_n == 0) gfx_text_ui(x, iy + 26, tr("Aucune image dans /Images"), C_MUTED_S);

    /* Auto-hide taskbar switch, persisted in /settings.ini. */
    int tgax = x + w - 52, tgay = y + 4;
    gfx_text_ui_bold(tgax - 170, tgay + 4, tr("Masquer la barre des taches"), C_INK_S);
    gfx_round_rect(tgax, tgay, 44, 24, 12, setting_taskbar_auto ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(tgax + (setting_taskbar_auto ? 22 : 2), tgay + 2, 20, 20, 10, C_WHITE_S);
}

#define APPS_MAX 256
static char app_names[APPS_MAX][32];
static uint32_t app_sizes[APPS_MAX];
static int app_count = 0;
static int app_page = 0;
static int uninstall_confirm = 0;
static char uninstall_name[32];

static char app_uninstalled[APPS_MAX][32];
static int app_uninstalled_n = 0;
static unsigned apps_gen = 1;
unsigned settings_apps_gen(void) { return apps_gen; }
static int app_uninstalled_loaded = 0;

int settings_app_is_system(const char *name)
{
    static const char *const sys[] = {
        "note", "calc", "browser", "view", "imgview", "pkg"
    };
    if (!name) return 0;
    for (int i = 0; i < (int)(sizeof sys / sizeof sys[0]); i++)
        if (strcmp(name, sys[i]) == 0) return 1;
    return 0;
}

static void app_uninst_load(void)
{
    if (app_uninstalled_loaded) return;
    app_uninstalled_loaded = 1;
    app_uninstalled_n = 0;
    apps_gen++;
    char buf[2048];
    int n = state_load("/uninstalled.ini", buf, (int)sizeof buf);
    if (n <= 0) return;
    char *p = buf;
    while (*p && app_uninstalled_n < APPS_MAX) {
        while (*p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (strncmp(p, "app=", 4) == 0) {
            p += 4;
            int l = 0;
            while (p[l] && p[l] != '\n' && p[l] != '\r' && l < 31) {
                app_uninstalled[app_uninstalled_n][l] = p[l];
                l++;
            }
            app_uninstalled[app_uninstalled_n][l] = '\0';
            if (l > 0) {
                /* Masque aussi le fichier de l'archive : l'appli reste
                 * reellement absente de /bin apres redemarrage. */
                char hp[48]; int hn = 0;
                const char *pre = "/bin/";
                for (int k = 0; pre[k]; k++) hp[hn++] = pre[k];
                for (int k = 0; app_uninstalled[app_uninstalled_n][k] && hn < 47; k++)
                    hp[hn++] = app_uninstalled[app_uninstalled_n][k];
                hp[hn] = '\0';
                initrd_hide(hp);
                serial_write("settings: app whiteout ");
                serial_write(hp);
                serial_write("\n");
                app_uninstalled_n++;
            }
        }
        while (*p && *p != '\n') p++;
    }
}

static void app_uninst_save(void)
{
    static char buf[APPS_MAX * 40 + 16];
    int p = 0;
    for (int i = 0; i < app_uninstalled_n; i++) {
        const char *pre = "app=";
        for (int k = 0; pre[k]; k++) buf[p++] = pre[k];
        for (int k = 0; app_uninstalled[i][k] && p < (int)sizeof buf - 2; k++)
            buf[p++] = app_uninstalled[i][k];
        buf[p++] = '\n';
    }
    state_save("/uninstalled.ini", buf, p);
}

int settings_app_is_uninstalled(const char *name)
{
    if (!name) return 0;
    app_uninst_load();
    for (int i = 0; i < app_uninstalled_n; i++)
        if (strcmp(app_uninstalled[i], name) == 0) return 1;
    return 0;
}

int settings_app_uninstall(const char *name)
{
    if (!name || !name[0] || settings_app_is_system(name)) return -1;
    app_uninst_load();
    if (settings_app_is_uninstalled(name)) return 0;
    if (app_uninstalled_n >= APPS_MAX) return 0;
    int l = 0;
    while (name[l] && l < 31) { app_uninstalled[app_uninstalled_n][l] = name[l]; l++; }
    app_uninstalled[app_uninstalled_n][l] = '\0';
    app_uninstalled_n++;
    apps_gen++;
    app_uninst_save();
    /* Desinstallation reelle : le fichier de l'appli quitte /bin (suppression
     * dans le magasin inscriptible, ou masquage de l'entree de l'archive) et
     * l'entree du menu Demarrer disparait via /uninstalled.ini. */
    char path[48]; int pn = 0;
    const char *pre = "/bin/";
    for (int k = 0; pre[k]; k++) path[pn++] = pre[k];
    for (int k = 0; name[k] && pn < 47; k++) path[pn++] = name[k];
    path[pn] = '\0';
    const char *iname = name;
    if (initrd_find(iname) != NULL || initrd_find(path) != NULL) {
        initrd_hide(path);
        serial_write("settings: app files hidden ");
        serial_write(path);
        serial_write(" initrd=1\n");
        klog("settings: app files hidden %s", path);
    } else if (vfs_remove(path) == 0) {
        serial_write("settings: app files removed ");
        serial_write(path);
        serial_write("\n");
        klog("settings: app files removed %s", path);
    } else if (vfs_exists(path)) {
        initrd_hide(path);
        serial_write("settings: app files hidden ");
        serial_write(path);
        serial_write(" initrd=1\n");
        klog("settings: app files hidden %s", path);
    }
    serial_write("settings: app menu entry removed ");
    serial_write(name);
    serial_write("\n");
    return 1;
}

static int app_has(const char *name)
{
    for (int i = 0; i < app_count; i++)
        if (strcmp(app_names[i], name) == 0) return 1;
    return 0;
}

static void app_add(const char *name, uint32_t size)
{
    if (app_count >= APPS_MAX || name[0] == '\0' || app_has(name)) return;
    int i = 0;
    while (name[i] && i < 31) { app_names[app_count][i] = name[i]; i++; }
    app_names[app_count][i] = '\0';
    app_sizes[app_count] = size;
    app_count++;
}

static void apps_build(void)
{
    app_count = 0;
    /* Charge la liste des applis desinstallees avant de parcourir /bin :
     * la lecture du magasin ne doit pas changer le nombre d'entrees en
     * cours d'enumeration. */
    app_uninst_load();
    static char all[APPS_MAX][32]; static uint32_t all_sizes[APPS_MAX]; int nall = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if (de.namelen <= 4 || de.name[0] != 'b' || de.name[1] != 'i' ||
            de.name[2] != 'n' || de.name[3] != '/')
            continue;
        const char *nm = de.name + 4;
        int ln = 0, ok = 1;
        while (nm[ln]) {
            if (nm[ln] == '/' || ln >= 31) { ok = 0; break; }
            ln++;
        }
        if (!ok || ln == 0 || nall >= APPS_MAX) continue;
        if (settings_app_is_uninstalled(nm)) continue;
        for (int k = 0; k < ln; k++) all[nall][k] = nm[k];
        all[nall][ln] = '\0';
        all_sizes[nall] = de.size;
        nall++;
    }
    static const char *const first[] = {
        "note", "calc", "browser", "view", "imgview",
        "audiotest", "vidplay", "pkg", "procinfo"
    };
    for (int i = 0; i < (int)(sizeof first / sizeof first[0]); i++)
        for (int k = 0; k < nall; k++)
            if (strcmp(all[k], first[i]) == 0) { app_add(all[k], all_sizes[k]); break; }
    for (int k = 0; k < nall; k++) app_add(all[k], all_sizes[k]);
}

static int app_u64(char *out, uint64_t v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    int o = 0;
    while (n > 0) out[o++] = t[--n];
    return o;
}

static void app_cat_unit(char *out, int *o, const char *key)
{
    const char *u = tr(key);
    out[(*o)++] = ' ';
    while (u && *u && *o < 22) out[(*o)++] = *u++;
    out[*o] = '\0';
}

static void app_fmt_size(uint64_t v, char *out)
{
    int o = app_u64(out, v);
    if (v < 1024) app_cat_unit(out, &o, "unite_octets");
    else if (v < 1024ull * 1024ull) {
        o = app_u64(out, (v + 1023) / 1024);
        app_cat_unit(out, &o, "unite_ko");
    } else {
        uint64_t t = (v * 10ull + 524288ull) / 1048576ull;
        o = app_u64(out, t / 10);
        out[o++] = '.';
        out[o++] = (char)('0' + (int)(t % 10));
        app_cat_unit(out, &o, "unite_mo");
    }
    out[o] = '\0';
}

static void apps_log_list(void)
{
    apps_build();
    serial_write("settings: apps count=");
    serial_write_dec((uint64_t)app_count);
    serial_write("\n");
    for (int i = 0; i < app_count; i++) {
        serial_write("settings: app ");
        serial_write(app_names[i]);
        serial_write(" size=");
        serial_write_dec((uint64_t)app_sizes[i]);
        serial_write(" system=");
        serial_write_dec((uint64_t)settings_app_is_system(app_names[i]));
        serial_write("\n");
    }
    uint64_t totsz = 0;
    for (int i = 0; i < app_count; i++) totsz += app_sizes[i];
    serial_write("settings: apps total size=");
    serial_write_dec(totsz);
    serial_write("\n");
}

static enum wc_icon app_icon(const char *name)
{
    if (strcmp(name, "note") == 0) return WC_ICON_NOTEPAD;
    if (strcmp(name, "calc") == 0) return WC_ICON_CALC_APP;
    if (strcmp(name, "browser") == 0) return WC_ICON_BROWSER;
    if (strcmp(name, "view") == 0 || strcmp(name, "imgview") == 0) return WC_ICON_PHOTOS;
    if (strcmp(name, "audiotest") == 0) return WC_ICON_FILE_AUDIO;
    if (strcmp(name, "vidplay") == 0) return WC_ICON_FILE_VIDEO;
    if (strcmp(name, "pkg") == 0) return WC_ICON_STORE;
    if (strcmp(name, "ls") == 0 || strcmp(name, "cat") == 0 ||
        strcmp(name, "find") == 0 || strcmp(name, "grep") == 0) return WC_ICON_TERMINAL;
    return WC_ICON_FILE_EXE;
}

struct storage_stats {
    uint64_t total, used, free;
};

struct storage_bigfile {
    char name[64];
    uint64_t size;
};
static struct storage_bigfile storage_big[5];
static int storage_big_n;

static void storage_scan(struct storage_stats *s)
{
    s->total = 0; s->used = 0; s->free = 0;
    struct wc_volume_info vi;
    if (volume_get(0, &vi) == 0 && vi.total_bytes > 0) {
        s->total = vi.total_bytes;
        s->free = vi.free_bytes;
        if (s->free > s->total) s->free = s->total;
        s->used = s->total - s->free;
    }
    if (s->total == 0) {
        uint64_t tb = 0; unsigned slots = 0;
        tmpfs_stats(&tb, &slots);
        s->total = TMPFS_POOL_BYTES;
        s->used = tb;
        s->free = s->used < s->total ? s->total - s->used : 0;
    }

    /* Biggest files in the writable store (the user's real files). */
    storage_big_n = 0;
    unsigned nstore = tmpfs_count();
    struct wc_dirent de;
    for (uint64_t i = 0; i < nstore && vfs_dirent(i, &de) == 0; i++) {
        if (de.flags & WC_ENTRY_DIR) continue;
        if (de.size == 0) continue;
        int pos = storage_big_n;
        if (pos > 5) pos = 5;
        while (pos > 0 && storage_big[pos - 1].size < de.size) pos--;
        if (pos >= 5) continue;
        int lim = storage_big_n < 5 ? storage_big_n : 4;
        for (int k = lim; k > pos; k--) storage_big[k] = storage_big[k - 1];
        const char *nm = de.name;
        if (*nm == '/') nm++;
        int j = 0;
        while (nm[j] && j < 56) { storage_big[pos].name[j] = nm[j]; j++; }
        storage_big[pos].name[j] = '\0';
        storage_big[pos].size = de.size;
        if (storage_big_n < 5) storage_big_n++;
    }
}

static void storage_log(void)
{
    struct storage_stats s;
    storage_scan(&s);
    serial_write("settings: storage total="); serial_write_dec(s.total);
    serial_write(" used="); serial_write_dec(s.used);
    serial_write(" free="); serial_write_dec(s.free);
    serial_write("\n");
    int nv = volume_count();
    for (int i = 0; i < nv; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) != 0) continue;
        uint64_t used = v.total_bytes >= v.free_bytes ? v.total_bytes - v.free_bytes : 0;
        serial_write("settings: storage disk ");
        serial_write_dec((uint64_t)i);
        serial_write(" letter=");
        char lt[2] = { v.letter, 0 }; serial_write(lt);
        serial_write(" label="); serial_write(v.label);
        serial_write(" kind="); serial_write_dec((uint64_t)v.kind);
        serial_write(" total="); serial_write_dec(v.total_bytes);
        serial_write(" used="); serial_write_dec(used);
        serial_write(" free="); serial_write_dec(v.free_bytes);
        serial_write("\n");
    }
    for (int i = 0; i < storage_big_n; i++) {
        serial_write("settings: storage big ");
        serial_write_dec((uint64_t)i);
        serial_write(" name="); serial_write(storage_big[i].name);
        serial_write(" size="); serial_write_dec(storage_big[i].size);
        serial_write("\n");
    }
}

static void page_storage(int x, int y, int w, int h)
{
    (void)h;
    heading(x, y, tr("stockage"), "Espace utilisé et libre par disque");
    struct storage_stats s;
    storage_scan(&s);
    int nv = volume_count();
    if (nv < 1) nv = 1;
    if (nv > 4) nv = 4;
    int top = y + 64;
    int cardh = 30 + nv * 54;
    card(x, top, w, cardh);
    for (int i = 0; i < nv; i++) {
        struct wc_volume_info v;
        int ok = (volume_get(i, &v) == 0);
        uint64_t total = ok ? v.total_bytes : s.total;
        uint64_t freeb = ok ? v.free_bytes : s.free;
        if (freeb > total) freeb = total;
        uint64_t used = total - freeb;
        int ry = top + 16 + i * 54;
        char label[48]; int ln = 0;
        if (ok) {
            label[ln++] = v.letter; label[ln++] = ':'; label[ln++] = ' ';
            for (int k = 0; v.label[k] && ln < 43; k++) label[ln++] = v.label[k];
        } else {
            const char *c = "C: WindClone";
            while (*c && ln < 46) label[ln++] = *c++;
        }
        label[ln] = '\0';
        char val[64]; int vn = 0;
        char a[24], b[24];
        app_fmt_size(used, a); app_fmt_size(freeb, b);
        for (int k = 0; a[k] && vn < 30; k++) val[vn++] = a[k];
        const char *mid = " ";
        while (*mid && vn < 46) val[vn++] = *mid++;
        for (int k = 0; b[k] && vn < 60; k++) val[vn++] = b[k];
        val[vn] = '\0';
        row(x + 20, ry, w - 40, label, val);
        int bx = x + 20, bw = w - 40, by = ry + 24;
        gfx_round_rect(bx, by, bw, 10, 5, gfx_rgb(0xDD, 0xDD, 0xDD));
        int uw = total > 0 ? (int)((used * (uint64_t)bw) / total) : 0;
        if (uw > bw) uw = bw;
        if (uw > 0) gfx_round_rect(bx, by, uw, 10, 5, C_ACCENT_S);
    }

    int by = top + cardh + 12;
    int bh = 204;
    card(x, by, w, bh);
    gfx_text_ui_bold(x + 20, by + 16, "Gros fichiers", C_INK_S);
    if (storage_big_n == 0) {
        gfx_text_ui(x + 20, by + 48, "Aucun fichier utilisateur", C_MUTED_S);
    } else {
        for (int i = 0; i < storage_big_n; i++) {
            int ry = by + 44 + i * 30;
            char sz[24]; app_fmt_size(storage_big[i].size, sz);
            row(x + 20, ry, w - 40, storage_big[i].name, sz);
        }
    }
}

static void page_apps(int x, int y, int w, int h)
{
    (void)h;
    apps_build();
    if (app_page < 0) app_page = 0;
    int pages = (app_count + 25) / 26;
    if (pages < 1) pages = 1;
    if (app_page >= pages) app_page = pages - 1;
    heading(x, y, tr("applications_installees"), tr("programmes_et_fonctionnalites"));

    char line[64]; int o = 0;
    const char *p = tr("programmes_installes__");
    while (*p && o < 56) line[o++] = *p++;
    char num[12]; int nn = 0;
    int v = app_count;
    if (v == 0) num[nn++] = '0';
    while (v > 0) { num[nn++] = (char)('0' + v % 10); v /= 10; }
    while (nn > 0 && o < 62) line[o++] = num[--nn];
    line[o] = '\0';
    gfx_text_ui(x, y + 62, line, C_MUTED_S);
    {
        uint64_t totsz = 0;
        for (int i = 0; i < app_count; i++) totsz += app_sizes[i];
        char tb[48]; int tn = 0;
        const char *tt = tr("taille_totale___");
        while (tt && *tt && tn < 30) tb[tn++] = *tt++;
        char sz[24]; app_fmt_size(totsz, sz);
        for (int i = 0; sz[i] && tn < 46; i++) tb[tn++] = sz[i];
        tb[tn] = '\0';
        gfx_text_ui(x + 210, y + 62, tb, C_MUTED_S);
    }

    card(x, y + 92, w, 360);
    int colw = (w - 16) / 2;
    int start = app_page * 26;
    for (int pos = 0; pos < 26 && start + pos < app_count; pos++) {
        int idx = start + pos;
        int col = pos / 13, row = pos % 13;
        int rx = x + 12 + col * colw;
        int ry = y + 100 + row * 26;
        gfx_blit_icon((int)app_icon(app_names[idx]), 20, rx, ry - 1);
        char disp[26]; int dl = 0;
        while (app_names[idx][dl] && dl < 10) { disp[dl] = app_names[idx][dl]; dl++; }
        disp[dl] = '\0';
        gfx_text_ui(rx + 26, ry + 3, disp, C_INK_S);
        char sz[24]; app_fmt_size(app_sizes[idx], sz);
        gfx_text_ui(rx + 92, ry + 3, sz, C_MUTED_S);
        int aw = 108;
        int bx = rx + colw - 8 - aw;
        if (settings_app_is_system(app_names[idx])) {
            gfx_text_ui_ellipsis(bx, ry + 4, tr("non_desinstallable"), aw, C_MUTED_S);
        } else {
            gfx_round_rect(bx, ry + 1, aw, 22, 4, C_CARD_S);
            gfx_round_rect(bx, ry + 1, aw, 22, 4, C_BORDER_S);
            const char *ul = tr("desinstaller");
            gfx_text_ui(bx + (aw - gfx_text_ui_width(ul)) / 2, ry + 6, ul, C_ACCENT_S);
        }
    }
    if (app_count == 0) gfx_text_ui(x + 16, y + 104, tr("aucun_programme_"), C_MUTED_S);

    const char *pl = tr("precedent");
    const char *nx = tr("suivant");
    gfx_round_rect(x, y + 464, 96, 28, 4, C_CARD_S);
    gfx_round_rect(x, y + 464, 96, 28, 4, C_BORDER_S);
    gfx_text_ui(x + (96 - gfx_text_ui_width(pl)) / 2, y + 472, pl, C_INK_S);
    gfx_round_rect(x + w - 96, y + 464, 96, 28, 4, C_CARD_S);
    gfx_round_rect(x + w - 96, y + 464, 96, 28, 4, C_BORDER_S);
    gfx_text_ui(x + w - 96 + (96 - gfx_text_ui_width(nx)) / 2, y + 472, nx, C_INK_S);
    char pg[24]; int pn = 0;
    const char *pk = tr("page_");
    while (pk && *pk && pn < 16) pg[pn++] = *pk++;
    pg[pn++] = ' ';
    pn += app_u64(pg + pn, (uint64_t)(app_page + 1));
    pg[pn++] = '/';
    pn += app_u64(pg + pn, (uint64_t)pages);
    pg[pn] = '\0';
    gfx_text_ui(x + (w - gfx_text_ui_width(pg)) / 2, y + 472, pg, C_MUTED_S);
}

static void page_sound(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    heading(x, y, tr("sound"), tr("Volume, applications, peripheriques et sons"));
    card(x, y + 64, w, 230);
    gfx_text_ui_bold(x + 20, y + 86, tr("volume"), C_INK_S);
    int vx = x + 20, vw = w - 40 - 72;
    if (vw < 60) vw = 60;
    gfx_round_rect(vx, y + 124, vw, 8, 4, gfx_rgb(0xDD, 0xDD, 0xDD));
    if (setting_sound)
        gfx_round_rect(vx, y + 124, vw * setting_volume / 100, 8, 4, C_ACCENT_S);
    gfx_round_rect(vx + vw * setting_volume / 100 - 6, y + 118, 12, 20, 6, C_ACCENT_S);
    char pbuf[8]; int pn = 0; int pv = setting_volume;
    if (pv >= 100) { pbuf[pn++] = '1'; pbuf[pn++] = '0'; pbuf[pn++] = '0'; }
    else { if (pv >= 10) pbuf[pn++] = (char)('0' + pv / 10); pbuf[pn++] = (char)('0' + pv % 10); }
    pbuf[pn++] = ' '; pbuf[pn++] = '%'; pbuf[pn] = '\0';
    gfx_text_ui(x + w - 20 - gfx_text_ui_width(pbuf), y + 118, pbuf, C_INK_S);
    gfx_text_ui(x + 20, y + 156, setting_sound ? tr("Sortie audio active") : tr("Sortie audio coupee (muet)"),
                setting_sound ? C_INK_S : C_ACCENT_S);
    gfx_text_ui(x + 20, y + 180, tr("Le volume agit sur le lecteur audio du systeme."), C_MUTED_S);
    gfx_fill(x + 20, y + 208, w - 40, 1, C_BORDER_S);
    gfx_text_ui_bold(x + 20, y + 226, tr("Muet"), C_INK_S);
    gfx_text_ui(x + 20, y + 248, setting_sound ? tr("Cliquez pour couper le son") : tr("Cliquez pour retablir le son"),
                C_MUTED_S);
    int bx = x + w - 52, by = y + 222;
    gfx_round_rect(bx, by, 28, 28, 4, setting_sound ? C_CARD_S : C_ACCENT_S);
    gfx_round_rect(bx, by, 28, 28, 4, setting_sound ? C_BORDER_S : C_ACCENT_S);
    if (!setting_sound) {
        gfx_fill(bx + 7, by + 8, 3, 12, C_WHITE_S);
        gfx_fill(bx + 10, by + 12, 3, 8, C_WHITE_S);
        gfx_fill(bx + 13, by + 10, 3, 12, C_WHITE_S);
    }

    /* Volume par application. */
    gfx_text_ui_bold(x + 14, y + 302, tr("Volume par application"), C_INK_S);
    for (int i = 0; i < APP_VOL_N; i++) {
        int ry = y + 324 + i * 20;
        int track_x = x + 158, track_w = 220;
        int nv = setting_app_vol[i];
        char vb[8]; int vn = 0;
        if (nv >= 100) { vb[vn++] = '1'; vb[vn++] = '0'; vb[vn++] = '0'; }
        else { if (nv >= 10) vb[vn++] = (char)('0' + nv / 10); vb[vn++] = (char)('0' + nv % 10); }
        vb[vn++] = '%'; vb[vn] = '\0';
        gfx_text_ui(x + 14, ry + 4, tr(app_vol_labels[i]), C_INK_S);
        gfx_round_rect(track_x, ry + 7, track_w, 6, 3, gfx_rgb(0xDD, 0xDD, 0xDD));
        gfx_round_rect(track_x, ry + 7, track_w * nv / 100, 6, 3, C_ACCENT_S);
        gfx_round_rect(track_x + track_w * nv / 100 - 4, ry + 3, 8, 14, 4, C_ACCENT_S);
        gfx_text_ui(x + 436, ry + 4, vb, C_INK_S);
        int mbx = x + 470, pbx = x + 494;
        gfx_round_rect(mbx, ry + 1, 20, 18, 3, C_CARD_S);
        gfx_round_rect(mbx, ry + 1, 20, 18, 3, C_BORDER_S);
        gfx_text_ui(mbx + 7, ry + 5, "-", C_INK_S);
        gfx_round_rect(pbx, ry + 1, 20, 18, 3, C_CARD_S);
        gfx_round_rect(pbx, ry + 1, 20, 18, 3, C_BORDER_S);
        gfx_text_ui(pbx + 6, ry + 5, "+", C_INK_S);
    }

    /* Entrees et sorties. */
    gfx_text_ui_bold(x + 14, y + 432, tr("Sortie"), C_INK_S);
    gfx_text_ui_bold(x + 274, y + 432, tr("Entree"), C_INK_S);
    static const char *const outs[2] = { "Haut-parleurs (SB16)", "Casque" };
    static const char *const ins[2] = { "Microphone (SB16)", "Ligne (SB16)" };
    for (int i = 0; i < 2; i++) {
        int oy = y + 454 + i * 24;
        int osel = setting_audio_out == i;
        gfx_round_rect(x + 14, oy, 240, 22, 4, osel ? C_ACCENT_S : C_CARD_S);
        if (!osel) gfx_round_rect(x + 14, oy, 240, 22, 4, C_BORDER_S);
        gfx_text_ui(x + 24, oy + 7, tr(outs[i]), osel ? C_WHITE_S : C_INK_S);
        int isel = setting_audio_in == i;
        gfx_round_rect(x + 274, oy, 240, 22, 4, isel ? C_ACCENT_S : C_CARD_S);
        if (!isel) gfx_round_rect(x + 274, oy, 240, 22, 4, C_BORDER_S);
        gfx_text_ui(x + 284, oy + 7, tr(ins[i]), isel ? C_WHITE_S : C_INK_S);
    }

    /* Test et interrupteurs de sons systeme. */
    int ty = y + 524;
    gfx_round_rect(x + 14, ty, 80, 26, 4, C_ACCENT_S);
    gfx_text_ui(x + 14 + (80 - gfx_text_ui_width(tr("Tester"))) / 2, ty + 8, tr("Tester"), C_WHITE_S);
    int sbx = x + 104;
    gfx_round_rect(sbx, ty, 160, 26, 4, setting_startup_sound ? C_ACCENT_S : C_CARD_S);
    if (!setting_startup_sound) gfx_round_rect(sbx, ty, 160, 26, 4, C_BORDER_S);
    gfx_text_ui(sbx + 8, ty + 8, setting_startup_sound ? tr("Sons demarrage : ON") : tr("Sons demarrage : OFF"),
                setting_startup_sound ? C_WHITE_S : C_INK_S);
    int nbx = x + 272;
    gfx_round_rect(nbx, ty, 170, 26, 4, setting_notif_sound ? C_ACCENT_S : C_CARD_S);
    if (!setting_notif_sound) gfx_round_rect(nbx, ty, 170, 26, 4, C_BORDER_S);
    gfx_text_ui(nbx + 8, ty + 8, setting_notif_sound ? tr("Sons notification : ON") : tr("Sons notification : OFF"),
                setting_notif_sound ? C_WHITE_S : C_INK_S);
    (void)mx; (void)my;
}

/* Initiale du compte : avatar de repli quand aucune photo n'est choisie. */
static char account_initial(void)
{
    const char *s = settings_display_name();
    char c = 0;
    for (int pass = 0; pass < 2 && !c; pass++) {
        if (pass == 1) s = setting_name;
        if (!s) continue;
        for (int i = 0; s[i]; i++) {
            char ch = s[i];
            if (ch == ' ' || ch == '@' || ch == '.' || ch == '-' || ch == '_') continue;
            c = ch;
            break;
        }
    }
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c < 'A' || c > 'Z') c = 'U';
    return c;
}

static void settings_account_state_log(void)
{
    serial_write("settings: account state name=");
    serial_write(setting_name);
    serial_write(" display=");
    serial_write(settings_display_name());
    serial_write(" type=");
    serial_write(setting_account_type ? "standard" : "administrateur");
    serial_write(" photo=");
    serial_write(setting_account_photo[0] ? setting_account_photo : "none");
    serial_write(" avatar=");
    if (setting_account_photo[0]) serial_write("photo");
    else { char ini[2]; ini[0] = account_initial(); ini[1] = '\0'; serial_write("initial:"); serial_write(ini); }
    serial_write("\n");
}

static void page_accounts(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    wall_images_scan();
    heading(x, y, tr("accounts"), tr("vos_informations"));
    card(x, y + 64, w, 120);
    if (setting_account_photo[0]) {
        wall_img_thumb(setting_account_photo, x + 20, y + 82, 56, 56);
        gfx_frame(x + 20, y + 82, 56, 56, C_ACCENT_S);
    } else {
        gfx_round_rect(x + 20, y + 82, 56, 56, 28, w11_accent_soft());
        char ini[2]; ini[0] = account_initial(); ini[1] = '\0';
        gfx_text_ui_big(x + 20 + (56 - gfx_text_ui_big_width(ini)) / 2,
                        y + 82 + 17, ini, C_ACCENT_S);
    }
    gfx_text_ui_ellipsis(x + 92, y + 82, settings_display_name(), 200, C_INK_S);
    {
        char sub[80]; int n = 0;
        const char *pre = "@";
        while (*pre && n < 70) sub[n++] = *pre++;
        for (int i = 0; setting_name[i] && n < 72; i++) sub[n++] = setting_name[i];
        const char *mid = " - ";
        while (*mid && n < 74) sub[n++] = *mid++;
        const char *ty = setting_account_type ? tr("standard") : tr("administrateur");
        while (*ty && n < 78) sub[n++] = *ty++;
        sub[n] = '\0';
        gfx_text_ui(x + 92, y + 104, sub, C_MUTED_S);
    }
    gfx_text_ui(x + 92, y + 126,
                desktop_account_has_password() ? tr("mot_de_passe_defini_session") :
                                                 tr("aucun_mot_de_passe"), C_MUTED_S);
    gfx_text_ui(x + 92, y + 146, setting_account_photo[0] ?
                setting_account_photo : tr("aucune_photo_de_profil"), C_MUTED_S);
    gfx_text_ui_bold(x + 300, y + 82, tr("type_de_compte"), C_INK_S);
    for (int i = 0; i < 2; i++) {
        int bx = x + 300 + i * 114, by = y + 102;
        int sel = setting_account_type == i;
        gfx_round_rect(bx, by, 110, 26, 4, sel ? C_ACCENT_S : C_CARD_S);
        if (!sel) gfx_round_rect(bx, by, 110, 26, 4, C_BORDER_S);
        const char *lbl = i == 0 ? tr("administrateur") : tr("standard");
        gfx_text_ui(bx + (110 - gfx_text_ui_width(lbl)) / 2, by + 7,
                    lbl, sel ? C_WHITE_S : C_INK_S);
    }

    /* Options de connexion : code PIN a quatre chiffres. */
    gfx_text_ui_bold(x + 300, y + 134, tr("options_de_connexion"), C_INK_S);
    gfx_round_rect(x + 300, y + 150, 64, 20, 4, C_FIELD_S);
    gfx_round_rect(x + 300, y + 150, 64, 20, 4, pin_focus ? C_ACCENT_S : C_BORDER_S);
    if (pin_len > 0) {
        char pmask[8]; int pk = 0;
        while (pk < pin_len && pk < 4) { pmask[pk] = '*'; pk++; }
        pmask[pk] = '\0';
        gfx_text_ui(x + 306, y + 154, pmask, C_INK_S);
    } else {
        gfx_text_ui(x + 306, y + 154, "PIN", C_MUTED_S);
    }
    gfx_round_rect(x + 368, y + 150, 66, 20, 4, C_ACCENT_S);
    gfx_text_ui(x + 368 + (66 - gfx_text_ui_width(tr("definir"))) / 2, y + 154, tr("definir"), C_WHITE_S);
    gfx_round_rect(x + 438, y + 150, 66, 20, 4, C_CARD_S);
    gfx_round_rect(x + 438, y + 150, 66, 20, 4, C_BORDER_S);
    gfx_text_ui(x + 438 + (66 - gfx_text_ui_width(tr("effacer"))) / 2, y + 154, tr("effacer"), C_INK_S);
    const char *pstat = pin_status[0] ? tr(pin_status) :
                        (desktop_account_has_pin() ? tr("pin_actif__4_chiffres_") : tr("aucun_pin"));
    gfx_text_ui_ellipsis(x + 300, y + 172, pstat, w - 304, C_MUTED_S);

    gfx_text_ui_bold(x, y + 194, tr("photo_de_profil__images_"), C_INK_S);
    int item_y = y + 212, item_w = 98, item_h = 50;
    for (int i = 0; i <= wall_img_n; i++) {
        int ix = x + i * (item_w + 6);
        if (i < wall_img_n) {
            char ppath[96]; int pn = 0;
            const char *pre = "/Images/";
            while (*pre) ppath[pn++] = *pre++;
            for (int k = 0; wall_imgs[i][k] && pn < 94; k++) ppath[pn++] = wall_imgs[i][k];
            ppath[pn] = '\0';
            int sel = strcmp(setting_account_photo, ppath) == 0;
            gfx_round_rect(ix, item_y, item_w, item_h, 4, C_CARD_S);
            gfx_round_rect(ix, item_y, item_w, item_h, 4, sel ? C_ACCENT_S : C_BORDER_S);
            wall_img_thumb(ppath, ix + 6, item_y + 9, 32, 32);
            gfx_text_ui_ellipsis(ix + 43, item_y + 18, wall_imgs[i], 52, C_INK_S);
        } else {
            int sel = setting_account_photo[0] == '\0';
            gfx_round_rect(ix, item_y, item_w, item_h, 4, sel ? C_ACCENT_S : C_CARD_S);
            if (!sel) gfx_round_rect(ix, item_y, item_w, item_h, 4, C_BORDER_S);
            gfx_text_ui(ix + (item_w - gfx_text_ui_width(tr("aucune"))) / 2, item_y + 18,
                        tr("aucune"), sel ? C_WHITE_S : C_INK_S);
        }
    }

    gfx_text_ui_bold(x, y + 272, tr("account_name"), C_INK_S);
    gfx_text_ui_bold(x + 266, y + 272, tr("nom_affiche__menu_demarrer_"), C_INK_S);
    /* Editable fields: account name on the left, display name on the right. */
    int fx = x, fy = y + 290, fw = 254, fh = 26;
    gfx_round_rect(fx, fy, fw, fh, 4, C_FIELD_S);
    gfx_round_rect(fx, fy, fw, fh, 4, name_editing ? C_ACCENT_S : C_BORDER_S);
    const char *shown = name_editing ? name_buf : setting_name;
    gfx_text_ui(fx + 8, fy + 6, shown, C_INK_S);
    if (name_editing) {
        int cxp = fx + 8 + gfx_text_ui_width(shown);
        gfx_fill(cxp, fy + 4, 1, fh - 8, C_INK_S);
    }
    int fx2 = x + 266, fw2 = 254;
    gfx_round_rect(fx2, fy, fw2, fh, 4, C_FIELD_S);
    gfx_round_rect(fx2, fy, fw2, fh, 4, disp_editing ? C_ACCENT_S : C_BORDER_S);
    const char *shown2 = disp_editing ? disp_buf : settings_display_name();
    gfx_text_ui_ellipsis(fx2 + 8, fy + 6, shown2, fw2 - 16, C_INK_S);
    if (disp_editing) {
        int cxp = fx2 + 8 + gfx_text_ui_width(shown2);
        gfx_fill(cxp, fy + 4, 1, fh - 8, C_INK_S);
    }
    gfx_text_ui(x, y + 322, (name_editing || disp_editing) ?
                tr("tapez_le_nom_entree_pour_valider_echap_pour_annuler") :
                tr("cliquez_sur_un_champ_pour_modifier"), C_MUTED_S);
    gfx_round_rect(x, y + 348, 160, 30, 4, C_ACCENT_S);
    gfx_text_ui(x + (160 - gfx_text_ui_width(name_editing ? tr("valider") : tr("changer_le_nom"))) / 2, y + 356,
                name_editing ? tr("valider") : tr("changer_le_nom"), C_WHITE_S);
    gfx_round_rect(x + 176, y + 348, 180, 30, 4, C_ACCENT_S);
    gfx_text_ui(x + 176 + (180 - gfx_text_ui_width(disp_editing ? tr("valider") : tr("changer_laffichage"))) / 2, y + 356,
                disp_editing ? tr("valider") : tr("changer_laffichage"), C_WHITE_S);

    /* Add-account form: name plus optional password (left column). */
    gfx_text_ui_bold(x, y + 392, tr("ajouter_un_compte"), C_INK_S);
    int nfx = x, nfy = y + 416, nfw = 254, nfh = 24;
    gfx_round_rect(nfx, nfy, nfw, nfh, 4, C_FIELD_S);
    gfx_round_rect(nfx, nfy, nfw, nfh, 4, add_focus == 1 ? C_ACCENT_S : C_BORDER_S);
    if (add_name_len > 0) gfx_text_ui(nfx + 8, nfy + 5, add_name, C_INK_S);
    else gfx_text_ui(nfx + 8, nfy + 5, tr("nom_du_compte"), C_MUTED_S);
    if (add_focus == 1) gfx_fill(nfx + 8 + gfx_text_ui_width(add_name), nfy + 3, 1, nfh - 6, C_INK_S);
    int pfx = x, pfy = y + 446, pfw = w - 40, pfh = 24;
    gfx_round_rect(pfx, pfy, pfw, pfh, 4, C_FIELD_S);
    gfx_round_rect(pfx, pfy, pfw, pfh, 4, add_focus == 2 ? C_ACCENT_S : C_BORDER_S);
    if (add_focus == 2) {
        char mask[40]; int i = 0;
        while (i < add_pw_len && i < 39) { mask[i] = '*'; i++; }
        mask[i] = '\0';
        gfx_text_ui(pfx + 8, pfy + 5, mask, C_INK_S);
        gfx_fill(pfx + 8 + gfx_text_ui_width(mask), pfy + 3, 1, pfh - 6, C_INK_S);
    } else if (add_pw_len > 0) {
        char mask[40]; int i = 0;
        while (i < add_pw_len && i < 39) { mask[i] = '*'; i++; }
        mask[i] = '\0';
        gfx_text_ui(pfx + 8, pfy + 5, mask, C_INK_S);
    } else {
        gfx_text_ui(pfx + 8, pfy + 5, tr("mot_de_passe__facultatif_"), C_MUTED_S);
    }
    gfx_round_rect(x, y + 478, 160, 28, 4, C_ACCENT_S);
    gfx_text_ui(x + (160 - gfx_text_ui_width(tr("ajouter_un_compte"))) / 2, y + 505 - 20,
                tr("ajouter_un_compte"), C_WHITE_S);
    if (add_status[0]) gfx_text_ui(x, y + 538, tr(add_status), C_MUTED_S);

    /* Password change form (right column). */
    gfx_text_ui_bold(x + 266, y + 392, tr("changer_le_mot_de_passe"), C_INK_S);
    const char *plabels[3] = { tr("ancien_mot_de_passe"), tr("nouveau_mot_de_passe"), tr("confirmer_le_nouveau") };
    char *pbufs[3] = { pw_old, pw_new, pw_confirm };
    for (int i = 0; i < 3; i++) {
        int fx = x + 266, fy = y + 416 + i * 30, fw = 234, fh = 24;
        gfx_round_rect(fx, fy, fw, fh, 4, C_FIELD_S);
        gfx_round_rect(fx, fy, fw, fh, 4, pw_focus == i + 1 ? C_ACCENT_S : C_BORDER_S);
        if (pw_len[i] > 0) {
            char mask[32]; int k = 0;
            while (k < pw_len[i] && k < 31) { mask[k] = '*'; k++; }
            mask[k] = '\0';
            gfx_text_ui(fx + 8, fy + 5, mask, C_INK_S);
            if (pw_focus == i + 1) gfx_fill(fx + 8 + gfx_text_ui_width(mask), fy + 3, 1, fh - 6, C_INK_S);
        } else {
            gfx_text_ui(fx + 8, fy + 5, plabels[i], C_MUTED_S);
            if (pw_focus == i + 1) gfx_fill(fx + 8, fy + 3, 1, fh - 6, C_INK_S);
        }
        (void)pbufs;
    }
    gfx_round_rect(x + 266, y + 506, 180, 26, 4, C_ACCENT_S);
    gfx_text_ui(x + 266 + (180 - gfx_text_ui_width(tr("changer_le_mot_de_passe"))) / 2, y + 513,
                tr("changer_le_mot_de_passe"), C_WHITE_S);
    if (pw_status[0]) gfx_text_ui(x + 266, y + 538, tr(pw_status), C_MUTED_S);
}

static void ip_to_str(const uint8_t *a, char *out)
{
    int o = 0;
    for (int i = 0; i < 4; i++) {
        int v = a[i];
        char tmp[4]; int ti = 0;
        if (v == 0) tmp[ti++] = '0';
        else { while (v > 0) { tmp[ti++] = (char)('0' + v % 10); v /= 10; } }
        while (ti > 0) out[o++] = tmp[--ti];
        if (i < 3) out[o++] = '.';
    }
    out[o] = '\0';
}

static void settings_net_poll(void)
{
    if (!net_test_active) return;
    if (net_fetch_busy()) return;
    net_test_active = 0;
    int code = http_last_code();
    if (code >= 200 && code < 400) {
        const char *s = tr("connexion_ok");
        int i = 0; while (s[i] && i < 39) { net_test_status[i] = s[i]; i++; }
        net_test_status[i] = '\0';
        serial_write("settings: network test ok code=");
        serial_write_dec((uint64_t)code);
        serial_write("\n");
    } else {
        const char *s = tr("echec_de_la_connexion");
        int i = 0; while (s[i] && i < 39) { net_test_status[i] = s[i]; i++; }
        net_test_status[i] = '\0';
        serial_write("settings: network test failed code=");
        serial_write_dec((uint64_t)code);
        serial_write("\n");
    }
}

static void wifi_status_set(const char *s)
{
    int i = 0;
    while (s && s[i] && i < (int)sizeof wifi_status - 1) { wifi_status[i] = s[i]; i++; }
    wifi_status[i] = '\0';
}

static void settings_wifi_reconnect_boot(void)
{
    if (!setting_wifi_ssid[0]) return;
    for (int i = 0; i < WIFI_N; i++) {
        if (strcmp(wifi_nets[i].ssid, setting_wifi_ssid) == 0 &&
            strcmp(wifi_nets[i].pw, setting_wifi_pw) == 0) {
            wifi_sel = i;
            wifi_connected = i;
            set_copy(wifi_status, tr("connecte_a___"), (int)sizeof wifi_status);
            int l = 0; while (wifi_status[l]) l++;
            set_copy(wifi_status + l, wifi_nets[i].ssid, (int)sizeof wifi_status - l);
            serial_write("wifi: reconnected "); serial_write(wifi_nets[i].ssid); serial_write("\n");
            serial_write("settings: wifi reconnecte "); serial_write(wifi_nets[i].ssid); serial_write("\n");
            return;
        }
    }
    wifi_status_set(tr("reseau_memorise_indisponible"));
    serial_write("wifi: reconnect failed "); serial_write(setting_wifi_ssid); serial_write("\n");
}

static void settings_wifi_commit(void)
{
    if (wifi_sel < 0 || wifi_sel >= WIFI_N) {
        wifi_status_set(tr("selectionnez_un_reseau"));
        serial_write("settings: wifi no selection\n");
        wifi_edit = 0;
        return;
    }
    wifi_pw[wifi_pw_len] = '\0';
    wifi_edit = 0;
    int pw_ok = (strcmp(wifi_pw, wifi_nets[wifi_sel].pw) == 0);
    wifi_pw_len = 0;
    wifi_pw[0] = '\0';
    if (!pw_ok) {
        wifi_status_set(tr("mot_de_passe_incorrect"));
        wifi_connected = -1;
        serial_write("wifi: password wrong "); serial_write(wifi_nets[wifi_sel].ssid); serial_write("\n");
        serial_write("settings: wifi password wrong "); serial_write(wifi_nets[wifi_sel].ssid); serial_write("\n");
        return;
    }
    wifi_connected = wifi_sel;
    set_copy(setting_wifi_ssid, wifi_nets[wifi_sel].ssid, (int)sizeof setting_wifi_ssid);
    set_copy(setting_wifi_pw, wifi_nets[wifi_sel].pw, (int)sizeof setting_wifi_pw);
    set_copy(wifi_status, tr("connecte_a___"), (int)sizeof wifi_status);
    int l = 0; while (wifi_status[l]) l++;
    set_copy(wifi_status + l, wifi_nets[wifi_sel].ssid, (int)sizeof wifi_status - l);
    settings_save();
    serial_write("wifi: connected "); serial_write(wifi_nets[wifi_sel].ssid); serial_write("\n");
    serial_write("settings: wifi connected "); serial_write(wifi_nets[wifi_sel].ssid); serial_write("\n");
}

static void settings_net_status_log(const char *ip, const char *mask,
                                    const char *gw, const char *dns)
{
    static char last[128];
    char cur[128]; int n = 0;
    const char *parts[8] = { "settings: network status ip=", ip, " mask=", mask,
                             " gw=", gw, " dns=", dns };
    for (int i = 0; i < 8; i++) {
        for (int j = 0; parts[i][j] && n < 126; j++) cur[n++] = parts[i][j];
    }
    cur[n] = '\0';
    if (strcmp(cur, last) != 0) {
        int i = 0; while (last[i]) i++;
        last[0] = '\0';
        i = 0; while (cur[i] && i < (int)sizeof last - 1) { last[i] = cur[i]; i++; }
        last[i] = '\0';
        serial_write(cur);
        serial_write("\n");
    }
}

static void settings_net_renew(void)
{
    if (dns_edit) settings_dns_commit();
    if (!(setting_net_enabled && !setting_airplane)) {
        const char *s = tr("reseau_desactive_court");
        int k = 0; while (s[k] && k < 39) { net_test_status[k] = s[k]; k++; }
        net_test_status[k] = '\0';
        serial_write("settings: network renew skipped disabled\n");
        return;
    }
    int r = net_renew();
    if (r == 0 && net_lease_valid()) {
        char ip[16], mask[16], gw[16], dns[16];
        ip_to_str(net_lease_ip(), ip);
        ip_to_str(net_lease_mask(), mask);
        ip_to_str(net_lease_gateway(), gw);
        ip_to_str(net_dns_server(), dns);
        serial_write("settings: network renew ip="); serial_write(ip);
        serial_write(" mask="); serial_write(mask);
        serial_write(" gw="); serial_write(gw);
        serial_write(" dns="); serial_write(dns);
        serial_write("\n");
        const char *pre = tr("nouvelle_adresse___");
        int k = 0; while (pre[k] && k < 39) { net_test_status[k] = pre[k]; k++; }
        int j = 0; while (ip[j] && k < 39) net_test_status[k++] = ip[j++];
        net_test_status[k] = '\0';
    } else {
        const char *s = tr("renouvellement_impossible");
        int k = 0; while (s[k] && k < 39) { net_test_status[k] = s[k]; k++; }
        net_test_status[k] = '\0';
        serial_write("settings: network renew failed\n");
    }
}

/* Etat reseau reel, journalise une seule fois par changement : la page ne
 * montre que ce que le noyau sait (carte active, lien, bail, adressage). */
static void settings_net_state_log(void)
{
    int enabled = setting_net_enabled && !setting_airplane;
    int link = net_link_up();
    int lease = net_lease_valid();
    char cur[96]; int n = 0;
    const char *parts[10] = {
        "settings: network state enabled=", enabled ? "1" : "0",
        " link=", link ? "up" : "down",
        " lease=", lease ? "valid" : "none",
        " mode=", setting_net_dhcp ? "dhcp" : "static"
    };
    for (int i = 0; i < 10 && n < 94; i++) {
        const char *s = parts[i];
        while (s && *s && n < 94) cur[n++] = *s++;
    }
    cur[n] = '\0';
    static char last[96];
    if (strcmp(cur, last) != 0) {
        int i = 0; while (cur[i] && i < 95) { last[i] = cur[i]; i++; }
        last[i] = '\0';
        serial_write(cur);
        serial_write("\n");
    }
}

/* Journal d'etat d'une page ouverte (rail ou appel externe). */
static void settings_log_page_state(int p)
{
    if (p == 0) {
        serial_write("settings: system state device=");
        serial_write(setting_device);
        serial_write(" volume=");
        serial_write_dec((uint64_t)setting_volume);
        serial_write(" brightness=");
        serial_write_dec((uint64_t)setting_brightness);
        serial_write("\n");
    }
    if (p == 2) settings_net_state_log();
    if (p == 3) settings_account_state_log();
    if (p == 13) {
        serial_write("settings: update history n=");
        serial_write_dec((uint64_t)upd_hist_n);
        serial_write("\n");
        for (int i = 0; i < upd_hist_n && i < UPD_HIST_MAX; i++) {
            serial_write("settings: update history ");
            serial_write(upd_hist[i]);
            serial_write("\n");
        }
    }
    if (p == 18) bt_devices_log();
    if (p == 19) {
        serial_write("settings: lock state welcome=");
        serial_write(setting_lock_msg);
        serial_write(" auto=");
        serial_write_dec((uint64_t)setting_lock_min);
        serial_write(" code_required=1\n");
    }
    if (p == 7) {
        serial_write("settings: time_language state time24=");
        serial_write(setting_time24 ? "24" : "12");
        serial_write(" lang=");
        serial_write(setting_lang ? "en" : "fr");
        serial_write(" tz=");
        serial_write_dec((uint64_t)setting_tz);
        serial_write(" firstday=");
        serial_write(setting_first_day ? "sun\n" : "mon\n");
    }
}

static void page_network(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    settings_net_poll();
    settings_net_state_log();
    int enabled = setting_net_enabled && !setting_airplane;
    int linked = net_link_up();
    int leased = net_lease_valid();
    heading(x, y, tr("reseau_et_internet"), tr("etat_de_la_connexion"));
    card(x, y + 64, w, 156);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_NETWORK_GLOBE, 48), 48, x + 22, y + 84);
    const char *st_title, *st_sub;
    if (!enabled) { st_title = tr("deconnecte"); st_sub = tr("carte_reseau_desactivee"); }
    else if (leased) { st_title = tr("connecte"); st_sub = tr("ethernet__windclone_reseau"); }
    else { st_title = tr("non_connecte"); st_sub = tr("aucun_bail_dhcp"); }
    gfx_text_ui_bold(x + 86, y + 84, st_title, enabled ? C_INK_S : gfx_rgb(0xC4, 0x2B, 0x1C));
    gfx_text_ui(x + 86, y + 104, st_sub, C_MUTED_S);
    {
        char lb[72]; int n = 0;
        const char *parts[8] = { tr("lien___"), linked ? tr("actif") : tr("inactif"),
                                 "  -  ", tr("adressage___"),
                                 setting_net_dhcp ? "DHCP" : tr("statique") };
        for (int i = 0; i < 6 && n < 68; i++) {
            const char *s = parts[i];
            while (s && *s && n < 68) lb[n++] = *s++;
        }
        lb[n] = '\0';
        gfx_text_ui(x + 86, y + 126, lb, C_MUTED_S);
    }
    /* Bascule reelle de la carte : le libelle dit l'etat, le clic agit. */
    {
        int tx = x + 86, ty = y + 156, tw = 190, th = 30;
        int hot = mx >= tx && mx < tx + tw && my >= ty && my < ty + th;
        const char *tl = enabled ? tr("desactiver_le_reseau") : tr("activer_le_reseau");
        gfx_round_rect(tx, ty, tw, th, 5, hot ? C_HOVER_S : C_CARD_S);
        gfx_round_rect(tx, ty, tw, th, 5, enabled ? C_BORDER_S : C_ACCENT_S);
        gfx_text_ui(tx + (tw - gfx_text_ui_width(tl)) / 2, ty + 8, tl, enabled ? C_INK_S : C_ACCENT_S);
    }
    char ip[16] = "-", mask[16] = "-", gw[16] = "-", dns[16] = "-";
    if (enabled && net_lease_valid()) {
        ip_to_str(net_lease_ip(), ip);
        ip_to_str(net_lease_mask(), mask);
        ip_to_str(net_lease_gateway(), gw);
        ip_to_str(net_dns_server(), dns);
    } else if (enabled) {
        set_copy(ip, setting_net_ip, 16);
        set_copy(mask, setting_net_mask, 16);
        set_copy(gw, setting_net_gw, 16);
        set_copy(dns, setting_net_dns, 16);
    }
    settings_net_status_log(ip, mask, gw, dns);
    int ry = y + 84;
    gfx_text_ui(x + w - 250, ry, tr("adresse_ip"), C_MUTED_S);
    gfx_text_ui_bold(x + w - 150, ry, ip, C_INK_S);
    ry += 24;
    gfx_text_ui(x + w - 250, ry, tr("masque"), C_MUTED_S);
    gfx_text_ui_bold(x + w - 150, ry, mask, C_INK_S);
    ry += 24;
    gfx_text_ui(x + w - 250, ry, tr("passerelle"), C_MUTED_S);
    gfx_text_ui_bold(x + w - 150, ry, gw, C_INK_S);
    ry += 24;
    gfx_text_ui(x + w - 250, ry, "DNS", C_MUTED_S);
    gfx_text_ui_bold(x + w - 150, ry, dns, C_INK_S);

    gfx_text_ui_bold(x, y + 236, tr("dns_manuel"), C_INK_S);
    gfx_text_ui(x + 110, y + 238, tr("laisser_vide_pour_revenir_au_dns_dhcp"), C_MUTED_S);
    int fx = x, fy = y + 262, fw = w - 40, fh = 28;
    gfx_round_rect(fx, fy, fw, fh, 4, C_FIELD_S);
    gfx_round_rect(fx, fy, fw, fh, 4, dns_edit ? C_ACCENT_S : C_BORDER_S);
    const char *shown = dns_edit ? dns_buf : setting_net_dns;
    gfx_text_ui(fx + 8, fy + 7, shown, C_INK_S);
    if (dns_edit) gfx_fill(fx + 8 + gfx_text_ui_width(shown), fy + 5, 1, fh - 10, C_INK_S);
    gfx_round_rect(x, y + 304, 170, 32, 4, C_ACCENT_S);
    gfx_text_ui(x + (170 - gfx_text_ui_width(tr("appliquer_le_dns"))) / 2, y + 313,
                tr("appliquer_le_dns"), C_WHITE_S);
    gfx_round_rect(x + 182, y + 304, 200, 32, 4, C_ACCENT_S);
    gfx_text_ui(x + 182 + (200 - gfx_text_ui_width(tr("tester_la_connexion"))) / 2, y + 313,
                tr("tester_la_connexion"), C_WHITE_S);
    gfx_round_rect(x + 394, y + 304, 150, 32, 4, C_ACCENT_S);
    gfx_text_ui(x + 394 + (150 - gfx_text_ui_width(tr("renouveler"))) / 2, y + 313,
                tr("renouveler"), C_WHITE_S);
    if (net_test_status[0])
        gfx_text_ui(x, y + 350, net_test_status, C_MUTED_S);
    else if (dns_edit)
        gfx_text_ui(x, y + 350, tr("entree_pour_appliquer__echap_pour_annuler"), C_MUTED_S);

    /* Wi-Fi: detected networks, password and connection state. */
    gfx_fill(x, y + 372, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 384, tr("wifi"), C_INK_S);
    gfx_text_ui(x + 54, y + 386, tr("reseaux_detectes"), C_MUTED_S);
    for (int i = 0; i < WIFI_N; i++) {
        int ry = y + 408 + i * 28;
        int sel = (wifi_sel == i), conn = (wifi_connected == i);
        gfx_round_rect(x, ry, w, 26, 4, sel ? C_HOVER_S : C_CARD_S);
        gfx_round_rect(x, ry, w, 26, 4, sel ? C_ACCENT_S : C_BORDER_S);
        gfx_text_ui_bold(x + 12, ry + 6, wifi_nets[i].ssid, C_INK_S);
        char sig[24]; int sn = 0;
        const char *s1 = tr("Signal ");
        for (int k = 0; s1[k]; k++) sig[sn++] = s1[k];
        sig[sn++] = (char)('0' + wifi_nets[i].signal); sig[sn++] = '/'; sig[sn++] = '4';
        sig[sn] = '\0';
        gfx_text_ui(x + w - 110, ry + 6, sig, C_MUTED_S);
        if (conn) gfx_text_ui(x + w - 42, ry + 6, "OK", gfx_rgb(0x10, 0x7C, 0x10));
        else if (strcmp(setting_wifi_ssid, wifi_nets[i].ssid) == 0)
            gfx_text_ui(x + w - 78, ry + 6, tr("memorise"), C_MUTED_S);
    }
    int wfy = y + 500, wfw = 250, wfh = 28;
    gfx_round_rect(x, wfy, wfw, wfh, 4, C_FIELD_S);
    gfx_round_rect(x, wfy, wfw, wfh, 4, wifi_edit ? C_ACCENT_S : C_BORDER_S);
    if (wifi_pw_len > 0) {
        char masked[32];
        for (int i = 0; i < wifi_pw_len; i++) masked[i] = '*';
        masked[wifi_pw_len] = '\0';
        gfx_text_ui(x + 8, wfy + 7, masked, C_INK_S);
    } else if (!wifi_edit) {
        gfx_text_ui(x + 8, wfy + 7, tr("mot_de_passe_wifi"), C_MUTED_S);
    }
    if (wifi_edit)
        gfx_fill(x + 8 + wifi_pw_len * 7, wfy + 5, 1, wfh - 10, C_INK_S);
    gfx_round_rect(x + 262, wfy, 132, 28, 4, C_ACCENT_S);
    gfx_text_ui(x + 262 + (132 - gfx_text_ui_width(tr("se_connecter"))) / 2, wfy + 8,
                tr("se_connecter"), C_WHITE_S);
    if (wifi_status[0]) {
        uint32_t col = C_MUTED_S;
        const char *bad = tr("mot_de_passe_incorrect");
        const char *okp = tr("connecte_a___");
        if (strncmp(wifi_status, bad, strlen(bad)) == 0) col = gfx_rgb(0xC4, 0x2B, 0x1C);
        else if (strncmp(wifi_status, okp, strlen(okp)) == 0) col = gfx_rgb(0x10, 0x7C, 0x10);
        gfx_text_ui(x, y + 538, tr(wifi_status), col);
    } else {
        gfx_text_ui(x, y + 538, tr("choisissez_un_reseau_puis_saisissez_son_mot_de_passe_"), C_MUTED_S);
    }
}

static const int display_res_w[4] = { 800, 1024, 1280, 1280 };
static const int display_res_h[4] = { 600, 768, 720, 1024 };
static const char *const display_res_lbl[4] = { "800 x 600", "1024 x 768", "1280 x 720", "1280 x 1024" };
static const int second_res_w_dummy[3] = { 800, 1024, 1280 };

static void page_display(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    heading(x, y, tr("display"), tr("Resolution, densite et echelle du texte"));

    {
        /* Multi-screen configuration: second physical screen resolution,
         * position relative to the primary one, and which screen is primary.
         * Fits in the top card so the existing lower controls keep their
         * coordinates. */
        int mon2 = gfx_second_present();
        int sx = 0, sy = 0, sw = 0, sh = 0;
        gfx_screen_rect(0, &sx, &sy, &sw, &sh);
        char info[64]; int ip = 0;
        const char *a = "Ecran 1: "; for (int k = 0; a[k]; k++) info[ip++] = a[k];
        char nb[8]; int ni = 0; int vv = sw;
        if (vv == 0) nb[ni++] = '0';
        else { char t[8]; int ti = 0; while (vv > 0) { t[ti++] = (char)('0' + vv % 10); vv /= 10; } while (ti > 0) nb[ni++] = t[--ti]; }
        for (int k = 0; k < ni; k++) info[ip++] = nb[k];
        info[ip++] = 'x'; ni = 0; vv = sh;
        if (vv == 0) nb[ni++] = '0';
        else { char t[8]; int ti = 0; while (vv > 0) { t[ti++] = (char)('0' + vv % 10); vv /= 10; } while (ti > 0) nb[ni++] = t[--ti]; }
        for (int k = 0; k < ni; k++) info[ip++] = nb[k];
        const char *b = mon2 ? "   Ecran 2: actif" : "   Ecran 2: absent";
        for (int k = 0; b[k]; k++) info[ip++] = b[k];
        info[ip] = '\0';
        card(x, y + 64, w, 132);
        gfx_text_ui(x + 18, y + 70, info, C_INK_S);
        /* Resolution of the second screen. */
        gfx_text_ui(x + 18, y + 94, tr("Resolution ecran 2"), C_MUTED_S);
        static const char *const mres_lbl[3] = { "800x600", "1024x768", "1280x720" };
        for (int i = 0; i < 3; i++) {
            int bx = x + 160 + i * 96, by = y + 88;
            uint32_t bg = (i == setting_mon2_res) ? C_ACCENT_S : C_CARD_S;
            uint32_t fg = (i == setting_mon2_res) ? C_WHITE_S : C_INK_S;
            gfx_round_rect(bx, by, 90, 22, 4, bg);
            if (i != setting_mon2_res) gfx_round_rect(bx, by, 90, 22, 4, C_BORDER_S);
            gfx_text_ui(bx + (90 - gfx_text_ui_width(mres_lbl[i])) / 2, by + 4, mres_lbl[i], fg);
        }
        /* Position: second screen left or right of the primary. */
        gfx_text_ui(x + 18, y + 122, tr("Position ecran 2"), C_MUTED_S);
        static const char *const pos_lbl[2] = { "Droite", "Gauche" };
        for (int i = 0; i < 2; i++) {
            int bx = x + 160 + i * 96, by = y + 116;
            uint32_t bg = (i == setting_mon2_pos) ? C_ACCENT_S : C_CARD_S;
            uint32_t fg = (i == setting_mon2_pos) ? C_WHITE_S : C_INK_S;
            gfx_round_rect(bx, by, 90, 22, 4, bg);
            if (i != setting_mon2_pos) gfx_round_rect(bx, by, 90, 22, 4, C_BORDER_S);
            gfx_text_ui(bx + (90 - gfx_text_ui_width(pos_lbl[i])) / 2, by + 4, pos_lbl[i], fg);
        }
        /* Primary screen. */
        gfx_text_ui(x + 18, y + 150, tr("Ecran principal"), C_MUTED_S);
        static const char *const prim_lbl[2] = { "Ecran 1", "Ecran 2" };
        for (int i = 0; i < 2; i++) {
            int bx = x + 160 + i * 96, by = y + 144;
            uint32_t bg = (i == setting_mon_primary) ? C_ACCENT_S : C_CARD_S;
            uint32_t fg = (i == setting_mon_primary) ? C_WHITE_S : C_INK_S;
            gfx_round_rect(bx, by, 90, 22, 4, bg);
            if (i != setting_mon_primary) gfx_round_rect(bx, by, 90, 22, 4, C_BORDER_S);
            gfx_text_ui(bx + (90 - gfx_text_ui_width(prim_lbl[i])) / 2, by + 4, prim_lbl[i], fg);
        }
    }

    gfx_text_ui_bold(x, y + 204, tr("Densite de l'interface"), C_INK_S);
    gfx_text_ui(x, y + 228,
                tr("Le changement s'applique tout de suite au bureau"), C_MUTED_S);
    static const char *const dlabels[2] = { "Normale", "Grande" };
    for (int i = 0; i < 2; i++) {
        int bx = x + i * 150, by = y + 256;
        uint32_t bg = (i == setting_size) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == setting_size) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 136, 32, 4, bg);
        if (i != setting_size) gfx_round_rect(bx, by, 136, 32, 4, C_BORDER_S);
        gfx_text_ui(bx + (136 - gfx_text_ui_width(tr(dlabels[i]))) / 2, by + 9,
                    tr(dlabels[i]), fg);
    }
    gfx_text_ui(x, y + 304,
                setting_size ? tr("Densite active : Grande") : tr("Densite active : Normale"),
                C_MUTED_S);

    /* Proposed resolutions, selected one kept in /settings.ini. */
    gfx_fill(x, y + 332, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 348, tr("Resolutions proposees"), C_INK_S);
    gfx_text_ui(x, y + 372, tr("Choisissez la resolution logique du bureau"), C_MUTED_S);
    for (int i = 0; i < 4; i++) {
        int bx = x + (i % 2) * 248, by = y + 396 + (i / 2) * 44;
        uint32_t bg = (i == setting_res) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == setting_res) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 232, 34, 4, bg);
        if (i != setting_res) gfx_round_rect(bx, by, 232, 34, 4, C_BORDER_S);
        gfx_text_ui(bx + (232 - gfx_text_ui_width(display_res_lbl[i])) / 2, by + 10,
                    display_res_lbl[i], fg);
    }

    /* Text scale, really applied through gfx_set_text_scale(). */
    gfx_fill(x, y + 482, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 496, tr("Echelle du texte"), C_INK_S);
    gfx_text_ui(x, y + 520, tr("Echelle appliquee au texte de l'interface"), C_MUTED_S);
    static const char *const slabels[3] = { "100 %", "125 %", "150 %" };
    for (int i = 0; i < 3; i++) {
        int bx = x + i * 150, by = y + 544;
        uint32_t bg = (i == setting_text_scale) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == setting_text_scale) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 136, 34, 4, bg);
        if (i != setting_text_scale) gfx_round_rect(bx, by, 136, 34, 4, C_BORDER_S);
        gfx_text_ui(bx + (136 - gfx_text_ui_width(slabels[i])) / 2, by + 10,
                    slabels[i], fg);
    }
}

static void notif_switch_draw(int bx, int by, int on, int mxx, int myy)
{
    int hov = mxx >= bx && mxx < bx + 120 && myy >= by && myy < by + 32;
    gfx_round_rect(bx, by, 120, 32, 5, on ? C_ACCENT_S : (hov ? C_HOVER_S : C_CARD_S));
    if (!on) gfx_round_rect(bx, by, 120, 32, 5, C_BORDER_S);
    gfx_text_ui(bx + (120 - gfx_text_ui_width(on ? "ON" : "OFF")) / 2, by + 9,
                on ? "ON" : "OFF", on ? C_WHITE_S : C_INK_S);
}

static void page_notifications(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    heading(x, y, tr("Notifications"), tr("Alertes des applications et Ne pas deranger"));

    card(x, y + 64, w, 70);
    gfx_text_ui_bold(x + 16, y + 78, tr("Ne pas deranger"), C_INK_S);
    {
        int st = setting_dnd_start, en = setting_dnd_end;
        char range[24]; int n = 0;
        const char *pre = tr("Plage : ");
        while (*pre && n < 20) range[n++] = *pre++;
        range[n++] = (char)('0' + st / 10);
        range[n++] = (char)('0' + st % 10);
        range[n++] = 'h'; range[n++] = '-';
        range[n++] = (char)('0' + en / 10);
        range[n++] = (char)('0' + en % 10);
        range[n++] = 'h';
        const char *suf = setting_dnd_on ? tr(" (actif)") : tr(" (inactif)");
        for (int i = 0; suf[i] && n < 23; i++) range[n++] = suf[i];
        range[n] = '\0';
        gfx_text_ui(x + 16, y + 104, range, C_MUTED_S);
    }
    notif_switch_draw(x + w - 138, y + 82, setting_dnd_on, mx, my);

    card(x, y + 148, w, 316);
    gfx_text_ui_bold(x + 16, y + 160, tr("Applications"), C_INK_S);
    for (int i = 0; i < 5; i++) {
        int ry = y + 184 + i * 58;
        gfx_text_ui_bold(x + 16, ry + 12, tr(notif_app_labels[i]), C_INK_S);
        gfx_text_ui(x + 16, ry + 30, setting_notif_app[i] ? tr("Notifications autorisees") : tr("Notifications bloquees"),
                    C_MUTED_S);
        notif_switch_draw(x + w - 138, ry + 9, setting_notif_app[i], mx, my);
    }
}

static void page_power(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    static const int popts[5] = { 1, 5, 10, 30, 0 };
    static const char *const plbl[5] = { "1 min", "5 min", "10 min", "30 min", "Jamais" };
    heading(x, y, tr("Alimentation"), tr("Extinction de l'ecran et mise en veille"));

    gfx_text_ui_bold(x, y + 64, tr("Extinction de l'ecran"), C_INK_S);
    gfx_text_ui(x, y + 88, tr("Delai d'inactivite avant extinction de l'ecran"), C_MUTED_S);
    for (int i = 0; i < 5; i++) {
        int bx = x + i * 104, by = y + 112;
        int sel = (setting_screen_off == popts[i]);
        uint32_t bg = sel ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = sel ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 96, 32, 4, bg);
        if (!sel) gfx_round_rect(bx, by, 96, 32, 4, C_BORDER_S);
        gfx_text_ui(bx + (96 - gfx_text_ui_width(tr(plbl[i]))) / 2, by + 9, tr(plbl[i]), fg);
    }

    gfx_fill(x, y + 174, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 194, tr("Mise en veille"), C_INK_S);
    gfx_text_ui(x, y + 218, tr("Delai d'inactivite avant mise en veille de l'ordinateur"), C_MUTED_S);
    for (int i = 0; i < 5; i++) {
        int bx = x + i * 104, by = y + 242;
        int sel = (setting_sleep == popts[i]);
        uint32_t bg = sel ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = sel ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 96, 32, 4, bg);
        if (!sel) gfx_round_rect(bx, by, 96, 32, 4, C_BORDER_S);
        gfx_text_ui(bx + (96 - gfx_text_ui_width(tr(plbl[i]))) / 2, by + 9, tr(plbl[i]), fg);
    }

    char info[128]; int n = 0;
    const char *pre = tr("Valeurs enregistrees : ecran ");
    while (*pre && n < 90) info[n++] = *pre++;
    const char *sv = setting_screen_off == 0 ? tr("Jamais") : NULL;
    char snum[16]; int sl = 0;
    if (sv == NULL) {
        int v = setting_screen_off;
        if (v >= 10) { snum[sl++] = (char)('0' + (v / 10) % 10); }
        snum[sl++] = (char)('0' + v % 10);
        const char *u = " min";
        for (int i = 0; u[i]; i++) snum[sl++] = u[i];
        snum[sl] = '\0';
        sv = snum;
    }
    while (*sv && n < 100) info[n++] = *sv++;
    const char *mid = tr(", veille ");
    while (*mid && n < 105) info[n++] = *mid++;
    const char *lv = setting_sleep == 0 ? tr("Jamais") : NULL;
    char lnum[16]; int ll = 0;
    if (lv == NULL) {
        int v = setting_sleep;
        if (v >= 10) { lnum[ll++] = (char)('0' + (v / 10) % 10); }
        lnum[ll++] = (char)('0' + v % 10);
        const char *u = " min";
        for (int i = 0; u[i]; i++) lnum[ll++] = u[i];
        lnum[ll] = '\0';
        lv = lnum;
    }
    while (*lv && n < 118) info[n++] = *lv++;
    info[n] = '\0';
    gfx_text_ui(x, y + 304, info, C_MUTED_S);
}

/* ---- manual date/time page (opened by the taskbar clock menu) ---------- */
static void dt_put2(char *b, int *n, int v)
{
    b[(*n)++] = (char)('0' + (v / 10) % 10);
    b[(*n)++] = (char)('0' + v % 10);
}

static void dt_current_values(int *hh, int *mm, int *d, int *mo, int *y)
{
    int h = -1, m = -1, s = -1, dd = -1, mmo = -1, yy = 0;
    rtc_now(&h, &m, &s);
    if (!rtc_today(&dd, &mmo, &yy)) { dd = -1; mmo = -1; yy = -1; }
    *hh = h; *mm = m; *d = dd; *mo = mmo; *y = yy;
}

static void dt_format(int hh, int mm, int d, int mo, int y, char *tb, char *db)
{
    if (tb != NULL) {
        if (hh < 0 || mm < 0) { tb[0] = '-'; tb[1] = '-'; tb[2] = ':'; tb[3] = '-'; tb[4] = '-'; tb[5] = '\0'; }
        else { int n = 0; dt_put2(tb, &n, hh); tb[n++] = ':'; dt_put2(tb, &n, mm); tb[n] = '\0'; }
    }
    if (db != NULL) {
        if (d < 0 || mo < 0 || y < 0) {
            db[0] = '-'; db[1] = '-'; db[2] = '/'; db[3] = '-'; db[4] = '-'; db[5] = '/'; db[6] = '-'; db[7] = '-'; db[8] = '-'; db[9] = '-'; db[10] = '\0';
        } else {
            int n = 0; dt_put2(db, &n, d); db[n++] = '/'; dt_put2(db, &n, mo); db[n++] = '/';
            db[n++] = (char)('0' + (y / 1000) % 10); db[n++] = (char)('0' + (y / 100) % 10);
            db[n++] = (char)('0' + (y / 10) % 10); db[n++] = (char)('0' + y % 10); db[n] = '\0';
        }
    }
}

static void dt_log_now(void)
{
    int hh, mm, d, mo, y;
    dt_current_values(&hh, &mm, &d, &mo, &y);
    char tb[16], db[16];
    dt_format(hh, mm, d, mo, y, tb, db);
    serial_write("settings: datetime now ");
    serial_write(db); serial_write(" "); serial_write(tb); serial_write("\n");
}

static void settings_datetime_commit(void)
{
    int ch, cm, cd, cmo, cy;
    dt_current_values(&ch, &cm, &cd, &cmo, &cy);
    int hh = ch, mm = cm, d = cd, mo = cmo, y = cy;
    int tdig[16], tn = 0;
    for (int i = 0; dt_time_buf[i] && tn < 16; i++)
        if (dt_time_buf[i] >= '0' && dt_time_buf[i] <= '9') tdig[tn++] = dt_time_buf[i] - '0';
    if (tn > 0) {
        if (tn == 3) { hh = tdig[0]; mm = tdig[1] * 10 + tdig[2]; }
        else if (tn == 4) { hh = tdig[0] * 10 + tdig[1]; mm = tdig[2] * 10 + tdig[3]; }
        else {
            serial_write("settings: datetime invalid\n");
            return;
        }
    }
    int ddig[16], dn = 0;
    for (int i = 0; dt_date_buf[i] && dn < 16; i++)
        if (dt_date_buf[i] >= '0' && dt_date_buf[i] <= '9') ddig[dn++] = dt_date_buf[i] - '0';
    if (dn > 0) {
        if (dn != 8) {
            serial_write("settings: datetime invalid\n");
            return;
        }
        d = ddig[0] * 10 + ddig[1];
        mo = ddig[2] * 10 + ddig[3];
        y = ddig[4] * 1000 + ddig[5] * 100 + ddig[6] * 10 + ddig[7];
    }
    if (rtc_set_local_datetime(y, mo, d, hh, mm) != 0) {
        serial_write("settings: datetime invalid\n");
        return;
    }
    setting_offset = rtc_get_offset();
    dt_focus = 0;
    dt_fresh = 0;
    dt_time_buf[0] = '\0';
    dt_date_buf[0] = '\0';
    settings_save();
    char tb[16], db[16];
    dt_format(hh, mm, d, mo, y, tb, db);
    serial_write("settings: datetime set ");
    serial_write(db); serial_write(" "); serial_write(tb); serial_write("\n");
    serial_write("settings: time adjusted\n");
    dt_log_now();
    desktop_request_paint();
}

static void dt_shift(long seconds)
{
    rtc_adjust_time((int)seconds);
    setting_offset = rtc_get_offset();
    settings_save();
    serial_write("settings: time adjusted\n");
    dt_log_now();
    desktop_request_paint();
}

int settings_dst_auto(void) { return setting_dst_auto; }

static void page_datetime(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    heading(x, y, tr("Date et heure"), tr("Heure et date manuelles, fuseau horaire et heure d'ete automatique"));
    int hh, mm, d, mo, yy;
    dt_current_values(&hh, &mm, &d, &mo, &yy);
    char curT[16], curD[16];
    dt_format(hh, mm, d, mo, yy, curT, curD);

    gfx_text_ui_bold(x, y + 58, tr("Heure (HH:MM)"), C_INK_S);
    gfx_text_ui_bold(x + 166, y + 58, tr("Date (JJ/MM/AAAA)"), C_INK_S);
    gfx_round_rect(x, y + 82, 150, 34, 4, C_FIELD_S);
    gfx_round_rect(x, y + 82, 150, 34, 4, dt_focus == 1 ? C_ACCENT_S : C_BORDER_S);
    if (dt_focus == 1) {
        char b[20]; int bn = 0;
        for (int i = 0; dt_time_buf[i] && bn < 16; i++) b[bn++] = dt_time_buf[i];
        b[bn++] = '_'; b[bn] = '\0';
        gfx_text_ui(x + 10, y + 91, b, C_INK_S);
    } else gfx_text_ui(x + 10, y + 91, curT, C_INK_S);
    gfx_round_rect(x + 166, y + 82, 180, 34, 4, C_FIELD_S);
    gfx_round_rect(x + 166, y + 82, 180, 34, 4, dt_focus == 2 ? C_ACCENT_S : C_BORDER_S);
    if (dt_focus == 2) {
        char b[20]; int bn = 0;
        for (int i = 0; dt_date_buf[i] && bn < 16; i++) b[bn++] = dt_date_buf[i];
        b[bn++] = '_'; b[bn] = '\0';
        gfx_text_ui(x + 176, y + 91, b, C_INK_S);
    } else gfx_text_ui(x + 176, y + 91, curD, C_INK_S);
    gfx_round_rect(x + 360, y + 82, 140, 34, 4, C_ACCENT_S);
    gfx_text_ui(x + 360 + (140 - gfx_text_ui_width(tr("Appliquer"))) / 2, y + 91, tr("Appliquer"), C_WHITE_S);

    static const char *const qlabels[4] = { "-1 h", "+1 h", "-1 j", "+1 j" };
    for (int i = 0; i < 4; i++) {
        int qx = x + i * 86, qy = y + 128;
        gfx_round_rect(qx, qy, 80, 28, 4, C_CARD_S);
        gfx_round_rect(qx, qy, 80, 28, 4, C_BORDER_S);
        gfx_text_ui(qx + (80 - gfx_text_ui_width(tr(qlabels[i]))) / 2, qy + 7, tr(qlabels[i]), C_INK_S);
    }
    char pv[80]; int pn = 0;
    const char *pre = tr("Apercu : ");
    for (int i = 0; pre[i]; i++) pv[pn++] = pre[i];
    for (int i = 0; curD[i] && pn < 60; i++) pv[pn++] = curD[i];
    pv[pn++] = ' ';
    for (int i = 0; curT[i] && pn < 74; i++) pv[pn++] = curT[i];
    pv[pn] = '\0';
    gfx_text_ui(x, y + 170, pv, C_MUTED_S);

    gfx_fill(x, y + 198, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 208, tr("Fuseau horaire"), C_INK_S);
    for (int i = 0; i < TZ_COUNT; i++) {
        int bx = x + (i % 2) * 268;
        int by = y + 232 + (i / 2) * 32;
        int sel = (i == setting_tz);
        gfx_round_rect(bx, by, 260, 28, 4, sel ? C_ACCENT_S : C_CARD_S);
        if (!sel) gfx_round_rect(bx, by, 260, 28, 4, C_BORDER_S);
        gfx_text_ui(bx + 10, by + 7, tz_labels[i], sel ? C_WHITE_S : C_INK_S);
    }

    gfx_fill(x, y + 376, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 386, tr("Heure d'ete automatique"), C_INK_S);
    int on = setting_dst_auto;
    gfx_round_rect(x, y + 410, 300, 34, 4, on ? C_ACCENT_S : C_CARD_S);
    if (!on) gfx_round_rect(x, y + 410, 300, 34, 4, C_BORDER_S);
    gfx_text_ui(x + 12, y + 419, on ? tr("Heure d'ete automatique : Oui") : tr("Heure d'ete automatique : Non"),
                on ? C_WHITE_S : C_INK_S);
    gfx_text_ui(x, y + 452, tr("La date, l'heure et le fuseau s'appliquent tout de suite et restent dans /settings.ini."),
                C_MUTED_S);
}

static void page_time_language(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    heading(x, y, tr("time_language"), tr("format_de_lheure_fuseau_premier_jour_et_langue"));

    gfx_text_ui_bold(x, y + 56, tr("format_de_lheure"), C_INK_S);
    static const char *const tlabels[2] = { "24 h", "12 h" };
    for (int i = 0; i < 2; i++) {
        int bx = x + i * 124, by = y + 78;
        int sel = (i == 0) ? setting_time24 : !setting_time24;
        uint32_t bg = sel ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = sel ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 110, 30, 4, bg);
        if (!sel) gfx_round_rect(bx, by, 110, 30, 4, C_BORDER_S);
        gfx_text_ui(bx + (110 - gfx_text_ui_width(tlabels[i])) / 2, by + 8,
                    tlabels[i], fg);
    }
    int hh = 0, mm = 0, ss = 0;
    rtc_now(&hh, &mm, &ss);
    char pv[32]; int pn = 0;
    const char *pre = tr("apercu___");
    for (int i = 0; pre[i] && pn < 20; i++) pv[pn++] = pre[i];
    if (hh >= 0 && mm >= 0) {
        char tv[20];
        settings_format_time(hh, mm, setting_time24, tv, (int)sizeof tv);
        for (int i = 0; tv[i] && pn < 30; i++) pv[pn++] = tv[i];
    } else {
        const char *nd = "--:--";
        for (int i = 0; nd[i]; i++) pv[pn++] = nd[i];
    }
    pv[pn] = '\0';
    gfx_text_ui(x, y + 116, pv, C_MUTED_S);

    gfx_text_ui_bold(x, y + 142, tr("language"), C_INK_S);
    static const char *const llabels[2] = { "Français", "English" };
    for (int i = 0; i < 2; i++) {
        int bx = x + i * 132, by = y + 164;
        uint32_t bg = (i == setting_lang) ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = (i == setting_lang) ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 120, 30, 4, bg);
        if (i != setting_lang) gfx_round_rect(bx, by, 120, 30, 4, C_BORDER_S);
        gfx_text_ui(bx + (120 - gfx_text_ui_width(llabels[i])) / 2, by + 8,
                    llabels[i], fg);
    }
    gfx_text_ui_ellipsis(x, y + 198, tr("la_langue_sapplique_tout_de_suite_a_linterface_et_aux_dates"), w, C_MUTED_S);

    gfx_fill(x, y + 216, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 228, tr("fuseau_horaire"), C_INK_S);
    for (int i = 0; i < TZ_COUNT; i++) {
        int bx = x + (i % 2) * 268;
        int by = y + 252 + (i / 2) * 32;
        int sel = (i == setting_tz);
        gfx_round_rect(bx, by, 260, 28, 4, sel ? C_ACCENT_S : C_CARD_S);
        if (!sel) gfx_round_rect(bx, by, 260, 28, 4, C_BORDER_S);
        gfx_text_ui(bx + 10, by + 7, tz_labels[i], sel ? C_WHITE_S : C_INK_S);
    }
    gfx_text_ui_ellipsis(x, y + 382, tr("le_fuseau_et_le_format_sappliquent_tout_de_suite_a_la_barre_des_taches_au_calendrier_et_aux_fichiers"), w, C_MUTED_S);

    gfx_fill(x, y + 400, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 412, tr("premier_jour_de_la_semaine"), C_INK_S);
    static const char *const fdlabels_fr[2] = { "Lundi", "Dimanche" };
    static const char *const fdlabels_en[2] = { "Monday", "Sunday" };
    for (int i = 0; i < 2; i++) {
        int bx = x + i * 132, by = y + 434;
        int sel = (i == setting_first_day);
        uint32_t bg = sel ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = sel ? C_WHITE_S : C_INK_S;
        const char *lab = setting_lang ? fdlabels_en[i] : fdlabels_fr[i];
        gfx_round_rect(bx, by, 120, 30, 4, bg);
        if (!sel) gfx_round_rect(bx, by, 120, 30, 4, C_BORDER_S);
        gfx_text_ui(bx + (120 - gfx_text_ui_width(lab)) / 2, by + 8, lab, fg);
    }

    /* City used by the Weather window (Open-Meteo geocoding). */
    gfx_fill(x, y + 478, w, 1, C_BORDER_S);
    gfx_text_ui_bold(x, y + 488, tr("ville_pour_la_meteo"), C_INK_S);
    int fy = y + 512;
    gfx_round_rect(x, fy, 320, 32, 4, C_CARD_S);
    gfx_round_rect(x, fy, 320, 32, 4, C_BORDER_S);
    if (city_editing) {
        char cb[56]; int cn = 0;
        for (int i = 0; i < city_len && cn < 50; i++) cb[cn++] = city_buf[i];
        cb[cn++] = '_'; cb[cn] = '\0';
        gfx_text_ui(x + 12, fy + 9, cb, C_INK_S);
    } else {
        gfx_text_ui(x + 12, fy + 9, setting_weather_city, C_INK_S);
    }
    gfx_text_ui(x + 334, fy + 9, tr("cliquer_pour_changer_de_ville"), C_MUTED_S);
}

static void fmt_u64_mo(uint64_t mb, char *out, int cap)
{
    char t[20]; int ti = 0;
    if (!mb) t[ti++] = '0';
    else { char r[20]; int ri = 0; while (mb) { r[ri++] = (char)('0' + mb % 10); mb /= 10; } while (ri) t[ti++] = r[--ri]; }
    int o = 0;
    for (int i = 0; i < ti && o < cap - 1; i++) out[o++] = t[i];
    if (o < cap - 2) { out[o++] = ' '; out[o++] = 'M'; }
    if (o < cap - 1) out[o++] = 'o';
    out[o] = '\0';
}

static void settings_log_about(void)
{
    uint64_t total = pmm_total_frames();
    uint64_t totmb = (total * 4096) / (1024 * 1024);
    serial_write("settings: about name=WindClone version=");
    serial_write(wc_version());
    serial_write(" build=");
    serial_write(__DATE__);
    serial_write(" mem=");
    serial_write_dec(totmb);
    serial_write(" Mo\n");
}

static void page_about(int x, int y, int w, int h)
{
    (void)h;
    heading(x, y, tr("A propos"), tr("Informations sur WindClone"));
    uint64_t total = pmm_total_frames();
    uint64_t freem = pmm_free_frames();
    uint64_t totmb = (total * 4096) / (1024 * 1024);
    uint64_t usedmb = ((total > freem ? total - freem : 0) * 4096) / (1024 * 1024);
    char mbuf[32], ubuf[32];
    fmt_u64_mo(totmb, mbuf, sizeof mbuf);
    fmt_u64_mo(usedmb, ubuf, sizeof ubuf);
    /* Page A propos rendue depuis /System/ui/about.html (HTML/CSS, lot 7). */
    static char ahtml[1024], acss[2048];
    int hn = wc_html_read_file("/System/ui/about.html", ahtml, (int)sizeof ahtml);
    int cn = wc_html_read_file("/etc/theme.css", acss, (int)sizeof acss);
    static const char about_en[] =
        "<div class=\"card\" style=\"padding: 14px; border-color: #dcdcdc\">\n"
        "<h2>About</h2>\n"
        "<p>WindClone - desktop computer</p>\n"
        "<p class=\"muted\">User: {{user}}</p>\n"
        "<p class=\"muted\">Version: {{version}}</p>\n"
        "<p class=\"muted\">Built on: {{date}}</p>\n"
        "<p class=\"muted\">Memory: {{used}} MiB used of {{total}} MiB</p>\n"
        "</div>\n";
    if (hn > 0 && i18n_lang == 1) {
        hn = (int)sizeof about_en - 1;
        for (int i = 0; i < hn; i++) ahtml[i] = about_en[i];
        ahtml[hn] = '\0';
    }
    if (hn > 0) {
        const char *names[5] = { "user", "version", "date", "used", "total" };
        const char *vals[5] = { setting_name[0] ? setting_name : "user",
                                wc_version(), __DATE__, ubuf, mbuf };
        wc_html_draw(ahtml, hn, acss, cn, x, y + 64, w, names, vals, 5);
    } else {
        card(x, y + 64, w, 160);
        row(x + 22, y + 84, w - 44, tr("Nom de l'utilisateur"), setting_name);
        row(x + 22, y + 108, w - 44, tr("Numero de version"), wc_version());
    }
    gfx_round_rect(x, y + 380, 180, 30, 4, C_ACCENT_S);
    gfx_text_ui(x + (180 - gfx_text_ui_width(tr("Rechercher des mises a jour"))) / 2, y + 388,
                tr("Rechercher des mises a jour"), C_WHITE_S);
}

static int default_apps_exts(char exts[][16], int max)
{
    static const char *const known[4] = { "txt", "png", "jpg", "bmp" };
    int n = 0;
    for (int i = 0; i < 4 && n < max; i++) {
        int k = 0; while (known[i][k] && k < 15) { exts[n][k] = known[i][k]; k++; }
        exts[n][k] = '\0'; n++;
    }
    for (int i = 0; i < 16 && n < max; i++) {
        char ext[16]; int app = 0;
        if (explorer_assoc_entry(i, ext, (int)sizeof ext, &app) != 0) break;
        int dup = 0;
        for (int k = 0; k < n; k++) if (strcmp(exts[k], ext) == 0) { dup = 1; break; }
        if (dup) continue;
        int k = 0; while (ext[k] && k < 15) { exts[n][k] = ext[k]; k++; }
        exts[n][k] = '\0'; n++;
    }
    return n;
}

static const char *const default_apps_short[4] = {
    "Bloc-notes", "Paint", "Photos", "Terminal"
};

static void page_default_apps(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    heading(x, y, tr("applications_par_defaut"), "Programme qui ouvre chaque type de fichier");
    char exts[8][16];
    int n = default_apps_exts(exts, 8);
    for (int r = 0; r < n; r++) {
        int ry = y + 70 + r * 48;
        card(x, ry, w, 42);
        char label[18]; label[0] = '.'; int l = 1;
        for (int k = 0; exts[r][k] && l < 17; k++) label[l++] = exts[r][k];
        label[l] = '\0';
        gfx_text_ui_bold(x + 16, ry + 13, label, C_INK_S);
        int app = explorer_assoc_effective(exts[r]);
        for (int a = 0; a < 4; a++) {
            int bx = x + 104 + a * 104, by = ry + 7;
            int sel = app == a;
            int hot = mx >= bx && mx < bx + 98 && my >= by && my < by + 28;
            gfx_round_rect(bx, by, 98, 28, 4, sel ? C_ACCENT_S : (hot ? C_HOVER_S : C_CARD_S));
            if (!sel) gfx_frame(bx, by, 98, 28, C_BORDER_S);
            gfx_text_ui(bx + (98 - gfx_text_ui_width(default_apps_short[a])) / 2, by + 7,
                        default_apps_short[a], sel ? C_WHITE_S : C_INK_S);
        }
    }
    int by = y + 70 + n * 48 + 10;
    gfx_round_rect(x, by, 170, 32, 4, C_ACCENT_S);
    gfx_text_ui(x + (170 - gfx_text_ui_width("Réinitialiser")) / 2, by + 8,
                "Réinitialiser", C_WHITE_S);
    gfx_text_ui(x, by + 46, "Le choix est enregistre dans /assoc.ini et s'applique au double-clic.",
                C_MUTED_S);
    (void)mx; (void)my;
}

void settings_check_updates(void)
{
    int hh = 0, mm = 0;
    rtc_now(&hh, &mm, 0);
    setting_upd_h = hh; setting_upd_m = mm;
    setting_upd_found = (vfs_exists("/updates/update.pkg") != 0);
    settings_save();
    serial_write("settings: update checked ");
    if (hh < 10) serial_write("0");
    serial_write_dec((uint64_t)hh);
    serial_write(":");
    if (mm < 10) serial_write("0");
    serial_write_dec((uint64_t)mm);
    serial_write(setting_upd_found ? " WindClone " : " WindClone ");
    serial_write(wc_version());
    serial_write(setting_upd_found ? " update package found\n" : " up to date\n");
}

static void rail_row(int x, int ry, enum wc_icon icon, const char *label,
                     int active, int hot)
{
    int rx = x + 10, rw = SIDE_W - 20;
    if (active) {
        gfx_round_rect(rx, ry + 1, rw, 34, 8, w11_is_dark() ? gfx_rgb(0x18, 0x18, 0x18) : gfx_rgb(0xE6, 0xE6, 0xE6));
        w11_box(rx, ry, rw, 34, 8, C_CARD_S, C_BORDER_S);
        gfx_round_rect(x + 12, ry + 7, 3, 20, 1, C_ACCENT_S);
        gfx_round_rect(x + 24, ry + 5, 24, 24, 6, w11_accent_soft());
    } else if (hot) {
        gfx_round_rect(rx, ry, rw, 34, 8, C_HOT_S);
    }
    gfx_blit_argb(wc_icon_pixels(icon, 16), 16, x + 28, ry + 9);
    if (active) gfx_text_ui_bold(x + 56, ry + 10, label, C_INK_S);
    else gfx_text_ui_ellipsis(x + 56, ry + 10, label, SIDE_W - 68, C_INK_S);
}

static void draw_rail(int x, int y, int w, int h, int mx, int my)
{
    (void)w;
    gfx_blend_rect(x, y, SIDE_W, h, C_SIDE_S, 170);
    gfx_fill(x + SIDE_W - 1, y, 1, h, C_BORDER_S);

    /* Win11 account card under the search box. */
    w11_box(x + 8, y + 32, SIDE_W - 16, 50, 8, C_CARD_S, C_BORDER_S);
    {
        int pbx = x + SIDE_W - 44, pby = y + 37;
        int phot = mx >= pbx && mx < pbx + 28 && my >= pby && my < pby + 28;
        if (page == 16) gfx_round_rect(pbx, pby, 28, 28, 6, C_HOVER_S);
        else if (phot) gfx_round_rect(pbx, pby, 28, 28, 6, C_HOT_S);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_POWER, 16), 16, pbx + 6, pby + 6, C_INK_S);
    }
    if (setting_account_photo[0]) {
        wall_img_thumb(setting_account_photo, x + 15, y + 38, 38, 38);
        gfx_frame(x + 15, y + 38, 38, 38, C_ACCENT_S);
    } else {
        gfx_round_rect(x + 15, y + 38, 38, 38, 19, w11_accent_soft());
        char ini[2]; ini[0] = account_initial(); ini[1] = '\0';
        gfx_text_ui_bold(x + 15 + (38 - gfx_text_ui_bold_width(ini)) / 2, y + 49, ini, C_ACCENT_S);
    }
    gfx_text_ui_ellipsis(x + 62, y + 43, settings_display_name(), SIDE_W - 108, C_INK_S);
    gfx_text_ui(x + 62, y + 63, setting_account_type ? tr("Standard") : tr("Administrateur"), C_MUTED_S);

    rail_row(x, y + 72, WC_ICON_DRIVE, tr("stockage"), page == 15,
             mx >= x + 8 && mx < x + SIDE_W - 8 && my >= y + 72 && my < y + 108);
    gfx_fill(x + 22, y + 106, SIDE_W - 44, 1, C_BORDER_S);
    for (int i = 0; i < NAV_N; i++) {
        int ry = nav_y(y, i);
        int hot = mx >= x + 8 && mx < x + SIDE_W - 8 && my >= ry && my < ry + 30;
        rail_row(x, ry, nav[i].icon, tr(nav[i].key), nav_page(i) == page, hot);
    }

    /* Champ de recherche en haut du rail et liste des resultats filtres. */
    {
        int sx = x + 10, sy = y + 4, sw = SIDE_W - 20, sh = 26;
        gfx_round_rect(sx, sy, sw, sh, 6, search_focus ? C_ACCENT_S : C_BORDER_S);
        gfx_round_rect(sx + 1, sy + 1, sw - 2, sh - 2, 5, C_FIELD_S);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_SEARCH, 16), 16, sx + 6, sy + 5, C_MUTED_S);
        int tx = sx + 28;
        if (search_buf[0]) {
            gfx_text_ui(tx, sy + 6, search_buf, C_INK_S);
            if (search_focus) gfx_fill(tx + gfx_text_ui_width(search_buf), sy + 5, 1, 15, C_INK_S);
        } else if (search_focus) {
            gfx_text_ui(tx, sy + 6, tr("Rechercher un paramètre"), C_MUTED_S);
            gfx_fill(tx, sy + 5, 1, 15, C_INK_S);
        } else {
            gfx_text_ui_ellipsis(tx, sy + 6, tr("Rechercher un paramètre"), sx + sw - 6 - tx, C_MUTED_S);
        }
        if (search_focus && search_len > 0) {
            int ids[SEARCH_MAX]; int tot = 0;
            int n = search_fill(search_buf, ids, SEARCH_MAX, &tot);
            int rows = n > 0 ? n : 1;
            int px = x + 8, py = y + 34, pw = SIDE_W - 16;
            int phh = rows * 32 + 8 + (tot > n ? 22 : 0);
            gfx_round_rect(px, py, pw, phh, 8, C_CARD_S);
            gfx_frame(px, py, pw, phh, C_BORDER_S);
            if (n == 0) {
                gfx_text_ui(px + 12, py + 12, tr("Aucun résultat"), C_MUTED_S);
            } else {
                for (int i = 0; i < n; i++) {
                    int ry = py + 4 + i * 32;
                    int hot = mx >= px && mx < px + pw && my >= ry && my < ry + 30;
                    if (hot) gfx_round_rect(px + 2, ry, pw - 4, 30, 5, C_HOT_S);
                    int id = ids[i];
                    enum wc_icon ic = id < NAV_N ? nav[id].icon
                        : (id == 17 ? WC_ICON_DRIVE : (id == 18 ? WC_ICON_POWER :
                           (id == 19 ? WC_ICON_CLOCK : WC_ICON_WARNING)));
                    gfx_blit_argb(wc_icon_pixels(ic, 16), 16, px + 8, ry + 7);
                    char lbl[48];
                    search_label(id, lbl, (int)sizeof lbl);
                    gfx_text_ui_ellipsis(px + 32, ry + 8, tr(lbl), pw - 40, C_INK_S);
                }
                if (tot > n) {
                    char more[48]; int mn = 0;
                    const char *p = tr("Autres résultats : ");
                    while (p[mn]) { more[mn] = p[mn]; mn++; }
                    int v = tot - n, ti = 0; char tmp[12];
                    if (v == 0) tmp[ti++] = '0';
                    while (v > 0) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
                    while (ti > 0 && mn < 46) more[mn++] = tmp[--ti];
                    more[mn] = '\0';
                    gfx_text_ui(px + 12, py + 8 + rows * 32, more, C_MUTED_S);
                }
            }
        }
    }
}

static void settings_append(char *buf, int *p, const char *s)
{
    while (*s && *p < 4000) buf[(*p)++] = *s++;
}

static void settings_ensure_profile(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return;
    /* Make sure the Users root and this user's folder exist in the writable
     * store. Names are flat in tmpfs, so a slash is just part of the name. */
    vfs_mkdir("/Users");
    int uidx = tmpfs_lookup("Users");
    if (uidx >= 0) tmpfs_set_owner(uidx, "");
    char path[64];
    int pi = 0;
    const char *prefix = "/Users/";
    for (int i = 0; prefix[i] && pi < 60; i++) path[pi++] = prefix[i];
    for (int i = 0; name[i] && pi < 60; i++) path[pi++] = name[i];
    path[pi] = '\0';
    vfs_mkdir(path);
    char flat[64];
    {
        int k = 0;
        for (int i = 0; path[i] && k < 62; i++)
            if (path[i] != '/') flat[k++] = path[i];
        flat[k] = '\0';
    }
    int didx = tmpfs_lookup(flat);
    if (didx >= 0) tmpfs_set_owner(didx, name);

    /* A small welcome file makes the profile visible in Explorer. */
    char file[80];
    int fi = 0;
    for (int i = 0; path[i] && fi < 70; i++) file[fi++] = path[i];
    const char *suffix = "/readme.txt";
    for (int i = 0; suffix[i] && fi < 78; i++) file[fi++] = suffix[i];
    file[fi] = '\0';
    int64_t fd = vfs_open_flags(file, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        char buf[64];
        int bi = 0;
        const char *greet = "Bienvenue, ";
        for (int i = 0; greet[i]; i++) buf[bi++] = greet[i];
        for (int i = 0; name[i] && bi < 60; i++) buf[bi++] = name[i];
        buf[bi++] = '.'; buf[bi++] = '\n'; buf[bi] = '\0';
        vfs_write(fd, buf, (uint64_t)bi);
        vfs_close(fd);
    }
    {
        char rflat[80]; int rk = 0;
        for (int i = 0; file[i] && rk < 78; i++)
            if (file[i] != '/') rflat[rk++] = file[i];
        rflat[rk] = '\0';
        int ridx = tmpfs_lookup(rflat);
        if (ridx >= 0) tmpfs_set_owner(ridx, name);
    }
    serial_write("profile: /users/");
    serial_write(name);
    serial_write("\n");
}

static void settings_append_int(char *buf, int *p, long v)
{
    char tmp[24];
    int n = 0;
    unsigned long u;
    if (v < 0) {
        settings_append(buf, p, "-");
        u = (unsigned long)(-v);
    } else {
        u = (unsigned long)v;
    }
    if (u == 0)
        tmp[n++] = '0';
    while (u > 0 && n < 23) {
        tmp[n++] = (char)('0' + (u % 10));
        u /= 10;
    }
    while (n > 0)
        settings_append(buf, p, (char[]){ tmp[--n], '\0' });
}

static void settings_save(void)
{
    settings_ensure_profile(setting_name);
    vfs_remove("/settings.tmp");
    int64_t fd = vfs_open_flags("/settings.tmp", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    char buf[4096];
    int p = 0;
    settings_append(buf, &p, "[utilisateur]\nnom=");
    settings_append(buf, &p, setting_name);
    settings_append(buf, &p, "\naffiche=");
    settings_append(buf, &p, setting_display_name);
    settings_append(buf, &p, "\ntype=");
    settings_append_int(buf, &p, setting_account_type);
    settings_append(buf, &p, "\nphoto=");
    settings_append(buf, &p, setting_account_photo);
    settings_append(buf, &p, "\n[bureau]\nfond=");
    char nbuf[8]; int ni=0;
    int v = setting_wall;
    if (v == 0) nbuf[ni++] = '0';
    else { char t[8]; int ti=0; int x=v; while (x>0){t[ti++]='0'+(x%10);x/=10;} while (ti>0) nbuf[ni++]=t[--ti]; }
    nbuf[ni]='\0';
    settings_append(buf, &p, nbuf);
    settings_append(buf, &p, "\nimage=");
    settings_append(buf, &p, setting_wall_image);
    settings_append(buf, &p, "\ntz=");
    settings_append_int(buf, &p, setting_tz);
    settings_append(buf, &p, "\nville=");
    settings_append(buf, &p, setting_weather_city);
    settings_append(buf, &p, "\nville_choisie=");
    settings_append_int(buf, &p, setting_weather_city_chosen);
    settings_append(buf, &p, "\nsec_last=");
    settings_append(buf, &p, sec_last);
    settings_append(buf, &p, "\nsec_files=");
    settings_append_int(buf, &p, sec_files);
    settings_append(buf, &p, "\nsec_threats=");
    settings_append_int(buf, &p, sec_threats);
    settings_append(buf, &p, "\nsec_rt=");
    settings_append_int(buf, &p, sec_rt);
    settings_append(buf, &p, "\nsec_def=");
    settings_append(buf, &p, sec_def_date);
    settings_append(buf, &p, "\napp_txt=");
    settings_append_int(buf, &p, setting_app_txt);
    settings_append(buf, &p, "\napp_png=");
    settings_append_int(buf, &p, setting_app_png);
    settings_append(buf, &p, "\napp_mp4=");
    settings_append_int(buf, &p, setting_app_mp4);
    settings_append(buf, &p, "\napp_md=");
    settings_append_int(buf, &p, setting_app_md);
    settings_append(buf, &p, "\napp_csv=");
    settings_append_int(buf, &p, setting_app_csv);
    settings_append(buf, &p, "\napp_jpg=");
    settings_append_int(buf, &p, setting_app_jpg);
    settings_append(buf, &p, "\napp_bmp=");
    settings_append_int(buf, &p, setting_app_bmp);
    settings_append(buf, &p, "\napp_pdf=");
    settings_append_int(buf, &p, setting_app_pdf);
    settings_append(buf, &p, "\napp_zip=");
    settings_append_int(buf, &p, setting_app_zip);
    settings_append(buf, &p, "\napp_html=");
    settings_append_int(buf, &p, setting_app_html);
    settings_append(buf, &p, "\naccent=");
    ni=0; v=setting_accent;
    if (v == 0) nbuf[ni++] = '0';
    else { char t[8]; int ti=0; int x=v; while (x>0){t[ti++]='0'+(x%10);x/=10;} while (ti>0) nbuf[ni++]=t[--ti]; }
    nbuf[ni]='\0';
    settings_append(buf, &p, nbuf);
    settings_append(buf, &p, "\nflou=");
    settings_append_int(buf, &p, setting_blur);
    settings_append(buf, &p, "\nflou_terminal=");
    settings_append_int(buf, &p, setting_blur_terminal);
    settings_append(buf, &p, "\nflou_explorer=");
    settings_append_int(buf, &p, setting_blur_explorer);
    settings_append(buf, &p, "\nflou_settings=");
    settings_append_int(buf, &p, setting_blur_settings);
    settings_append(buf, &p, "\nanimations=");
    ni=0; v=setting_anim;
    if (v == 0) nbuf[ni++] = '0';
    else { char t[8]; int ti=0; int x=v; while (x>0){t[ti++]='0'+(x%10);x/=10;} while (ti>0) nbuf[ni++]=t[--ti]; }
    nbuf[ni]='\0';
    settings_append(buf, &p, nbuf);
    settings_append(buf, &p, "\ntheme=");
    ni=0; v=setting_theme;
    if (v == 0) nbuf[ni++] = '0';
    else { char t[8]; int ti=0; int x=v; while (x>0){t[ti++]='0'+(x%10);x/=10;} while (ti>0) nbuf[ni++]=t[--ti]; }
    nbuf[ni]='\0';
    settings_append(buf, &p, nbuf);
    settings_append(buf, &p, "\ntaille=");
    ni=0; v=setting_size;
    if (v == 0) nbuf[ni++] = '0';
    else { char t[8]; int ti=0; int x=v; while (x>0){t[ti++]='0'+(x%10);x/=10;} while (ti>0) nbuf[ni++]=t[--ti]; }
    nbuf[ni]='\0';
    settings_append(buf, &p, nbuf);
    settings_append(buf, &p, "\ntextechelle=");
    settings_append_int(buf, &p, setting_text_scale);
    settings_append(buf, &p, "\ncontraste=");
    settings_append_int(buf, &p, setting_contrast);
    settings_append(buf, &p, "\niconsize=");
    settings_append_int(buf, &p, desktop_icon_size);
    settings_append(buf, &p, "\nvolume=");
    settings_append_int(buf, &p, setting_volume);
    settings_append(buf, &p, "\nsound=");
    settings_append_int(buf, &p, setting_sound);
    for (int i = 0; i < APP_VOL_N; i++) {
        settings_append(buf, &p, "\nappvol_");
        settings_append(buf, &p, app_vol_keys[i]);
        settings_append(buf, &p, "=");
        settings_append_int(buf, &p, setting_app_vol[i]);
    }
    settings_append(buf, &p, "\naudio_out=");
    settings_append_int(buf, &p, setting_audio_out);
    settings_append(buf, &p, "\naudio_in=");
    settings_append_int(buf, &p, setting_audio_in);
    settings_append(buf, &p, "\nstartup_sound=");
    settings_append_int(buf, &p, setting_startup_sound);
    settings_append(buf, &p, "\nnotif_sound=");
    settings_append_int(buf, &p, setting_notif_sound);
    settings_append(buf, &p, "\nssmin=");
    settings_append_int(buf, &p, setting_ss_min);
    settings_append(buf, &p, "\nlock_min=");
    settings_append_int(buf, &p, setting_lock_min);
    settings_append(buf, &p, "\nlock_msg=");
    settings_append(buf, &p, setting_lock_msg);
    settings_append(buf, &p, "\npower_screen=");
    settings_append_int(buf, &p, setting_screen_off);
    settings_append(buf, &p, "\npower_sleep=");
    settings_append_int(buf, &p, setting_sleep);
    settings_append(buf, &p, "\ntaskbar_auto=");
    settings_append_int(buf, &p, setting_taskbar_auto);
    settings_append(buf, &p, "\nmultitache_snap=");
    settings_append_int(buf, &p, setting_mt_snap);
    settings_append(buf, &p, "\nmultitache_alttab=");
    settings_append_int(buf, &p, setting_mt_alttab);
    settings_append(buf, &p, "\nmultitache_vdesk=");
    settings_append_int(buf, &p, setting_mt_vdesk);
    settings_append(buf, &p, "\nres=");
    settings_append_int(buf, &p, setting_res);
    settings_append(buf, &p, "\nmon2_pos=");
    settings_append_int(buf, &p, setting_mon2_pos);
    settings_append(buf, &p, "\nmon2_res=");
    settings_append_int(buf, &p, setting_mon2_res);
    settings_append(buf, &p, "\nmon_primary=");
    settings_append_int(buf, &p, setting_mon_primary);
    settings_append(buf, &p, "\nlang=");
    settings_append_int(buf, &p, setting_lang);
    settings_append(buf, &p, "\ndevice=");
    settings_append(buf, &p, setting_device);
    settings_append(buf, &p, "\nheure=");
    settings_append_int(buf, &p, setting_time24 ? 24 : 12);
    settings_append(buf, &p, "\nfirstday=");
    settings_append_int(buf, &p, setting_first_day);
    settings_append(buf, &p, "\ndecalage=");
    settings_append_int(buf, &p, rtc_get_offset());
    settings_append(buf, &p, "\ndst_auto=");
    settings_append_int(buf, &p, setting_dst_auto);
    settings_append(buf, &p, "\nupd_h=");
    settings_append_int(buf, &p, setting_upd_h);
    settings_append(buf, &p, "\nupd_m=");
    settings_append_int(buf, &p, setting_upd_m);
    settings_append(buf, &p, "\nupd_found=");
    settings_append_int(buf, &p, setting_upd_found);
    settings_append(buf, &p, "\nupd_last=");
    settings_append(buf, &p, upd_last);
    settings_append(buf, &p, "\nupd_result=");
    settings_append(buf, &p, upd_result);
    settings_append(buf, &p, "\n[reseau]\nactif=");
    settings_append_int(buf, &p, setting_net_enabled);
    settings_append(buf, &p, "\ndhcp=");
    settings_append_int(buf, &p, setting_net_dhcp);
    settings_append(buf, &p, "\nip=");
    settings_append(buf, &p, setting_net_ip);
    settings_append(buf, &p, "\nmask=");
    settings_append(buf, &p, setting_net_mask);
    settings_append(buf, &p, "\ngw=");
    settings_append(buf, &p, setting_net_gw);
    settings_append(buf, &p, "\ndns=");
    settings_append(buf, &p, setting_net_dns);
    settings_append(buf, &p, "\nwifi=");
    settings_append(buf, &p, setting_wifi_ssid);
    settings_append(buf, &p, "\nwifi_pw=");
    settings_append(buf, &p, setting_wifi_pw);
    settings_append(buf, &p, "\nwifi_on=");
    settings_append_int(buf, &p, setting_wifi_on ? 1 : 0);
    settings_append(buf, &p, "\nbt=");
    settings_append_int(buf, &p, setting_bt_on ? 1 : 0);
    settings_append(buf, &p, "\nbt_paired=");
    settings_append_int(buf, &p, bt_paired_mask);
    settings_append(buf, &p, "\nairplane=");
    settings_append_int(buf, &p, setting_airplane ? 1 : 0);
    settings_append(buf, &p, "\nsaver=");
    settings_append_int(buf, &p, setting_saver ? 1 : 0);
    settings_append(buf, &p, "\naccessibility=");
    settings_append_int(buf, &p, setting_accessibility ? 1 : 0);
    settings_append(buf, &p, "\nprojection=");
    settings_append_int(buf, &p, setting_project);
    settings_append(buf, &p, "\nbrightness=");
    settings_append_int(buf, &p, setting_brightness);
    settings_append(buf, &p, "\nnightlight=");
    settings_append_int(buf, &p, setting_night_light ? 1 : 0);
    settings_append(buf, &p, "\ndnd=");
    settings_append_int(buf, &p, setting_dnd_on ? 1 : 0);
    settings_append(buf, &p, "\ndnd_start=");
    settings_append_int(buf, &p, setting_dnd_start);
    settings_append(buf, &p, "\ndnd_end=");
    settings_append_int(buf, &p, setting_dnd_end);
    for (int i = 0; i < 5; i++) {
        settings_append(buf, &p, "\nnotif_");
        settings_append(buf, &p, notif_app_keys[i]);
        settings_append(buf, &p, "=");
        settings_append_int(buf, &p, setting_notif_app[i] ? 1 : 0);
    }
    settings_append(buf, &p, "\nstartpins=");
    settings_append_int(buf, &p, startpin_init ? 1 : 0);
    for (int i = 0; i < startpin_n; i++) {
        char sb[40]; int si = 0;
        const char *pre = "\nstartpin=";
        while (*pre && si < 30) sb[si++] = *pre++;
        const char *nm = startpin_names[i];
        while (*nm && si < 36) sb[si++] = *nm++;
        if (si < 38) sb[si++] = ':';
        if (si < 39) sb[si++] = (char)('0' + (startpin_sizes[i] & 3));
        sb[si] = '\0';
        settings_append(buf, &p, sb);
    }
    for (int i = 0; i < setx_n; i++) {
        settings_append(buf, &p, "\nsetx_");
        settings_append(buf, &p, setx_names[i]);
        settings_append(buf, &p, "=");
        settings_append(buf, &p, setx_vals[i]);
    }
    for (int i = 0; i < setx_sys_n; i++) {
        settings_append(buf, &p, "\nsetxsys_");
        settings_append(buf, &p, setx_sys_names[i]);
        settings_append(buf, &p, "=");
        settings_append(buf, &p, setx_sys_vals[i]);
    }
    settings_append(buf, &p, "\n");
    buf[p] = '\0';
    vfs_write(fd, buf, (uint64_t)p);
    vfs_close(fd);
    vfs_remove("/settings.ini");
    vfs_rename("/settings.tmp", "/settings.ini");
    int sidx = tmpfs_lookup("settings.ini");
    if (sidx >= 0) tmpfs_set_owner(sidx, "");
    /* Privacy switch in its own tiny marker file: keeps /settings.ini byte
     * layout untouched while persisting the cookie choice across reboots. */
    vfs_remove("/privacy_cookies_off");
    if (!setting_cookies) {
        int64_t pf = vfs_open_flags("/privacy_cookies_off", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (pf >= 0) { vfs_write(pf, "1\n", 2); vfs_close(pf); }
        int midx = tmpfs_lookup("privacy_cookies_off");
        if (midx >= 0) tmpfs_set_owner(midx, "");
    }
    disk_save();
    /* No WindClone data disk: mirror settings on the first FAT volume so a
     * plain FAT disk still keeps the account name across reboots. */
    if (!disk_present() && fat_volume_count() > 0) {
        int fr = fat_write_file(0, "/settings.ini", buf, (uint32_t)p);
        if (fr == FAT_OK)
            serial_write("settings: saved (fat)\n");
        else
            serial_write("settings: fat write failed\n");
        return;
    }
    serial_write("settings: saved\n");
}

static int settings_first_boot = 0;

int settings_is_first_boot(void) { return settings_first_boot; }

/* Theme CSS (/etc/theme.css): read with the Rust wc_css parser and apply the
 * body background (light/dark) and heading accent to the live state. */
static void settings_apply_theme_css(void)
{
    int64_t tfd = vfs_open("/etc/theme.css");
    if (tfd < 0) return;
    static char tcss[2048];
    int tn = 0;
    while (tn < (int)sizeof tcss - 1) {
        int64_t got = vfs_read(tfd, tcss + tn, (uint64_t)(sizeof tcss - 1 - tn));
        if (got <= 0) break;
        tn += (int)got;
    }
    tcss[tn] = '\0';
    vfs_close(tfd);
    char cv[32];
    if (tn > 0 && rust_css_match(tcss, tn, "body", "", "", "background", cv, (int)sizeof cv)) {
        int rgb = rust_css_color(cv);
        if (rgb >= 0) {
            int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
            setting_theme = (r + g + b < 0x180) ? 1 : 0;
        }
    }
    if (tn > 0 && rust_css_match(tcss, tn, "h1", "", "", "color", cv, (int)sizeof cv)) {
        int rgb = rust_css_color(cv);
        static const uint32_t palette[5] = {
            0x0078D4, 0x107C10, 0x714CB0, 0xC24B0C, 0xD13438
        };
        for (int pi = 0; pi < 5; pi++)
            if (rgb >= 0 && (uint32_t)rgb == palette[pi]) setting_accent = pi;
    }
    serial_write("settings: theme.css parsed by Rust wc_css\n");
}

void settings_load(void)
{
    uninstall_confirm = 0;
    uninstall_name[0] = '\0';
    app_uninstalled_loaded = 0;
    app_uninstalled_n = 0;
    lockmsg_editing = 0; lockmsg_len = 0; lockmsg_fresh = 0; lockmsg_buf[0] = '\0';
    set_copy(setting_lock_msg, "Bienvenue sur WindClone", (int)sizeof setting_lock_msg);
    setting_lock_min = 0;
    setting_wall = 1;
    setting_wall_image[0] = '\0';
    setting_tz = 0;
    rtc_set_tz_offset(0);
    rtc_set_dst_offset(0);
    setting_accent = 0;
    setting_anim = 1;
    setting_theme = 0;
    setting_size = 0;
    setting_text_scale = 0;
    setting_contrast = 0;
    setting_taskbar_auto = 0;
    setting_mt_snap = 1;
    setting_mt_alttab = 1;
    setting_mt_vdesk = 1;
    setting_screen_off = 5;
    setting_sleep = 10;
    setting_volume = 54;
    setting_sound = 1;
    for (int ai = 0; ai < APP_VOL_N; ai++) setting_app_vol[ai] = 100;
    setting_audio_out = 0;
    setting_audio_in = 0;
    setting_startup_sound = 1;
    setting_notif_sound = 1;
    setting_cookies = 1;
    setting_lang = 1;
    setting_time24 = 1;
    setting_dst_auto = 0;
    dt_focus = 0;
    dt_fresh = 0;
    dt_time_buf[0] = '\0';
    dt_date_buf[0] = '\0';
    setting_first_day = 0;
    setting_app_txt = 0;
    setting_app_png = 0;
    setting_app_mp4 = 0;
    setting_app_md = 0;
    setting_app_csv = 0;
    setting_app_jpg = 0;
    setting_app_bmp = 0;
    setting_app_pdf = 0;
    setting_app_zip = 0;
    setting_app_html = 0;
    setting_offset = 0;
    setting_net_enabled = 1;
    setting_net_dhcp = 1;
    set_copy(setting_net_ip, "10.0.2.15", 16);
    set_copy(setting_net_mask, "255.255.255.0", 16);
    set_copy(setting_net_gw, "10.0.2.2", 16);
    set_copy(setting_net_dns, "10.0.2.3", 16);
    setting_wifi_ssid[0] = '\0';
    setting_wifi_pw[0] = '\0';
    setting_wifi_on = 1;
    setting_bt_on = 0;
    bt_paired_mask = 7;
    setting_airplane = 0;
    setting_saver = 0;
    setting_accessibility = 0;
    setting_project = 0;
    setting_brightness = 100;
    setting_night_light = 0;
    set_copy(setting_device, "WINDCLONE-PC", 32);
    dev_editing = 0; dev_len = 0; dev_fresh = 0; dev_buf[0] = '\0';
    wifi_sel = -1;
    wifi_connected = -1;
    wifi_status[0] = '\0';
    wifi_edit = 0;
    wifi_pw_len = 0;
    wifi_pw[0] = '\0';
    int i = 0;
    const char *d = "user";
    while (d[i] && i < 31) { setting_name[i] = d[i]; i++; }
    setting_name[i] = '\0';
    setting_display_name[0] = '\0';
    setting_account_type = 0;
    setting_account_photo[0] = '\0';
    set_copy(setting_weather_city, "Lille", (int)sizeof setting_weather_city);
    setting_weather_city_chosen = 0;
    sec_last[0] = '\0';
    sec_files = 0;
    sec_threats = 0;
    sec_rt = 1;
    sec_def_date[0] = '\0';
    sec_hist_n = 0;
    upd_last[0] = '\0';
    upd_result[0] = '\0';
    upd_pending = 0;
    upd_retries = 0;
    upd_fallback = 0;
    startpin_n = 0;
    startpin_init = 0;
    setting_dnd_on = 0;
    setting_dnd_start = 22;
    setting_dnd_end = 7;
    setx_n = 0;
    setx_sys_n = 0;
    for (int ai = 0; ai < 5; ai++) setting_notif_app[ai] = 1;
    upd_available = 0;
    upd_dl_pending = 0;
    upd_remote[0] = '\0';
    upd_pkg_url[0] = '\0';
    upd_sha_url[0] = '\0';
    upd_source[0] = '\0';
    upd_ver_url[0] = '\0';
    upd_dl_stage = 0;
    upd_pct = 0;
    upd_pkg_have = 0;
    upd_staged = (vfs_exists("/update/staged.pkg") != 0);

    char buf[4096];
    buf[0] = '\0';
    int have = 0;
    if (!fat16_present())
        serial_write("settings: warning: no FAT disk, using RAM store\n");
    int64_t fd = vfs_open("/settings.ini");
    int from_settings_ini = (fd >= 0);
    if (fd < 0) fd = vfs_open("/etc/reglages.ini");
    if (fd >= 0) {
        while (have < 4095) {
            int64_t got = vfs_read(fd, buf + have, 4095 - have);
            if (got <= 0) break;
            have += (int)got;
        }
        buf[have] = '\0';
        vfs_close(fd);
        if (have > 0) {
            serial_write("settings: loaded\n");
        }
    }
    int from_fat = 0;
    if (fat_volume_count() > 0) {
        uint32_t fat_have = 0;
        char fat_buf[4096];
        int r = fat_read_file(0, "/settings.ini", fat_buf, 4095, &fat_have);
        if (r >= 0 && fat_have > 0) {
            fat_buf[fat_have] = '\0';
            /* FAT settings override initrd default */
            for (int i = 0; i <= (int)fat_have; i++) buf[i] = fat_buf[i];
            have = (int)fat_have;
            from_fat = 1;
            from_settings_ini = 0;
            serial_write("settings: loaded (fat)\n");
        }
    }
    if (have == 0) {
        serial_write("settings: no settings file\n");
        settings_first_boot = 1;
        settings_apply_theme_css();
        /* Apply the defaults even with no file, so the desktop (wallpaper
         * included) starts from the same state as a first boot. */
        desktop_wall_set(setting_wall);
        desktop_accent_set(setting_accent);
        desktop_set_anim(setting_anim);
        desktop_set_theme(setting_theme);
        desktop_set_ui_scale(setting_size);
        desktop_volume_set(setting_volume);
        procfs_sethostname(setting_device);
    } else if (!from_settings_ini && !from_fat) {
        serial_write("settings: using initrd default, first boot\n");
        settings_first_boot = 1;
        settings_apply_theme_css();
        /* apply defaults already set */
        desktop_wall_set(setting_wall);
        desktop_accent_set(setting_accent);
        desktop_set_anim(setting_anim);
        desktop_set_theme(setting_theme);
        desktop_set_ui_scale(setting_size);
        desktop_volume_set(setting_volume);
        procfs_sethostname(setting_device);
        rtc_set_offset(0);
        net_set_enabled(setting_net_enabled);
        net_config_set(1, setting_net_ip, setting_net_mask, setting_net_gw, setting_net_dns);
        settings_ensure_profile(setting_name);
        sec_hist_load();
        sec_ensure_def();
        serial_write("settings: weather city=");
    serial_write(setting_weather_city);
    serial_write(" security protection=active last=");
    serial_write(sec_last[0] ? sec_last : "none");
    serial_write(" files=");
    serial_write_dec((uint64_t)sec_files);
    serial_write(" rt=");
    serial_write(sec_rt ? "on" : "off");
    serial_write(" threats=");
    serial_write_dec((uint64_t)sec_threats);
    serial_write(" base=");
    serial_write(sec_def_date[0] ? sec_def_date : "none");
    serial_write(" hist=");
    serial_write_dec((uint64_t)sec_hist_n);
    serial_write("\n");
    serial_write("settings: update last=");
    serial_write(upd_last[0] ? upd_last : "none");
    serial_write(" result=");
    serial_write(upd_result[0] ? upd_result : "none");
    serial_write("\n");
    serial_write("settings: profile display=");
    serial_write(settings_display_name());
    serial_write(" type=");
    serial_write_dec((uint64_t)setting_account_type);
    serial_write(" photo=");
    serial_write(setting_account_photo[0] ? setting_account_photo : "none");
    serial_write("\n");
    /* Le fichier par defaut dit langue=fr : l'interface doit suivre l'etat
     * affiche, sinon la page Heure et langue ment sur la langue active. */
    for (char *lq = buf; *lq; lq++) {
        if (strncmp(lq, "langue=fr", 9) == 0) { setting_lang = 0; break; }
    }
    i18n_set_lang(setting_lang);
    desktop_lang_changed();
    procfs_sethostname(setting_device);
    serial_write("settings: values iconsize=");
        serial_write_dec((uint64_t)desktop_icon_size);
        serial_write(" timeformat=");
        serial_write_dec((uint64_t)(setting_time24 ? 24 : 12));
        serial_write(" accent=");
        serial_write_dec((uint64_t)setting_accent);
        serial_write(" blur=");
        serial_write_dec((uint64_t)setting_blur);
        serial_write(" lang=");
        serial_write_dec((uint64_t)setting_lang);
        serial_write(" privacy_cookies=");
        serial_write_dec((uint64_t)(setting_cookies ? 1 : 0));
        serial_write("\n");
        gfx_apply_screens(setting_mon2_res, setting_mon2_pos, setting_mon_primary);
        serial_write("settings: screens pos=");
        serial_write(setting_mon2_pos ? "left" : "right");
        serial_write(" res=");
        serial_write_dec((uint64_t)setting_mon2_res);
        serial_write(" primary=");
        serial_write_dec((uint64_t)setting_mon_primary);
        serial_write("\n");
        return;
    }

    /* CSS defaults are the fallback for values the saved file does not set;
     * apply them before the INI parse so a saved accent/theme always wins. */
    settings_apply_theme_css();
    char *q = buf;
    int in_user = 0, in_bureau = 0, in_reseau = 0;
    while (*q) {
        if (*q == '[') {
            in_user = (strncmp(q, "[compte]", 8) == 0) || (strncmp(q, "[utilisateur]", 13) == 0);
            in_bureau = (strncmp(q, "[bureau]", 8) == 0);
            in_reseau = (strncmp(q, "[reseau]", 8) == 0);
        }
        if ((q == buf || q[-1] == '\n') && in_reseau) {
            if (strncmp(q, "dnd=", 4) == 0) setting_dnd_on = (q[4] == '1') ? 1 : 0;
            else if (strncmp(q, "dnd_start=", 10) == 0) {
                int v = 0; const char *r = q + 10;
                while (*r >= '0' && *r <= '9') { v = v * 10 + (*r - '0'); r++; }
                if (v < 0) v = 0;
                if (v > 23) v = 23;
                setting_dnd_start = v;
            } else if (strncmp(q, "dnd_end=", 8) == 0) {
                int v = 0; const char *r = q + 8;
                while (*r >= '0' && *r <= '9') { v = v * 10 + (*r - '0'); r++; }
                if (v < 0) v = 0;
                if (v > 23) v = 23;
                setting_dnd_end = v;
            } else if (strncmp(q, "notif_note=", 11) == 0) setting_notif_app[0] = (q[11] == '1') ? 1 : 0;
            else if (strncmp(q, "notif_wordpad=", 14) == 0) setting_notif_app[1] = (q[14] == '1') ? 1 : 0;
            else if (strncmp(q, "notif_browser=", 14) == 0) setting_notif_app[2] = (q[14] == '1') ? 1 : 0;
            else if (strncmp(q, "notif_download=", 15) == 0) setting_notif_app[3] = (q[15] == '1') ? 1 : 0;
            else if (strncmp(q, "notif_calendar=", 15) == 0) setting_notif_app[4] = (q[15] == '1') ? 1 : 0;
            else if (strncmp(q, "startpins=", 10) == 0) {
                startpin_init = (q[10] == '1') ? 1 : 0;
            } else if (strncmp(q, "startpin=", 9) == 0) {
                const char *r = q + 9;
                if (startpin_n < 24) {
                    int k = 0;
                    while (*r && *r != ':' && *r != '\n' && *r != '\r' && k < 23)
                        startpin_names[startpin_n][k++] = *r++;
                    startpin_names[startpin_n][k] = '\0';
                    int sz = 1;
                    if (*r == ':') { r++; if (*r >= '0' && *r <= '2') sz = *r - '0'; }
                    startpin_sizes[startpin_n] = sz;
                    if (k > 0) startpin_n++;
                }
            } else if (strncmp(q, "actif=", 6) == 0) setting_net_enabled = (q[6] == '1') ? 1 : 0;
            else if (strncmp(q, "dhcp=", 5) == 0) setting_net_dhcp = (q[5] == '1') ? 1 : 0;
            else if (strncmp(q, "ip=", 3) == 0) set_copy_line(setting_net_ip, q + 3, 16);
            else if (strncmp(q, "mask=", 5) == 0) set_copy_line(setting_net_mask, q + 5, 16);
            else if (strncmp(q, "gw=", 3) == 0) set_copy_line(setting_net_gw, q + 3, 16);
            else if (strncmp(q, "dns=", 4) == 0) set_copy_line(setting_net_dns, q + 4, 16);
            else if (strncmp(q, "wifi=", 5) == 0) set_copy_line(setting_wifi_ssid, q + 5, (int)sizeof setting_wifi_ssid);
            else if (strncmp(q, "wifi_pw=", 8) == 0) set_copy_line(setting_wifi_pw, q + 8, (int)sizeof setting_wifi_pw);
            else if (strncmp(q, "wifi_on=", 8) == 0) setting_wifi_on = (q[8] == '1') ? 1 : 0;
            else if (strncmp(q, "bt_paired=", 10) == 0) {
                int v = 0;
                for (const char *r = q + 10; *r >= '0' && *r <= '9'; r++) v = v * 10 + (*r - '0');
                bt_paired_mask = v & 31;
            }
            else if (strncmp(q, "bt=", 3) == 0) setting_bt_on = (q[3] == '1') ? 1 : 0;
            else if (strncmp(q, "airplane=", 9) == 0) setting_airplane = (q[9] == '1') ? 1 : 0;
            else if (strncmp(q, "saver=", 6) == 0) setting_saver = (q[6] == '1') ? 1 : 0;
            else if (strncmp(q, "accessibility=", 14) == 0) setting_accessibility = (q[14] == '1') ? 1 : 0;
            else if (strncmp(q, "projection=", 11) == 0) {
                setting_project = q[11] - '0';
                if (setting_project < 0 || setting_project > 3) setting_project = 0;
            } else if (strncmp(q, "brightness=", 11) == 0) {
                setting_brightness = 0;
                const char *r = q + 11;
                while (*r >= '0' && *r <= '9') { setting_brightness = setting_brightness * 10 + (*r - '0'); r++; }
                if (setting_brightness < 0) setting_brightness = 0;
                if (setting_brightness > 100) setting_brightness = 100;
            } else if (strncmp(q, "nightlight=", 11) == 0) setting_night_light = (q[11] == '1') ? 1 : 0;
        }
        if ((q == buf || q[-1] == '\n') && in_user) {
            if (strncmp(q, "nom=", 4) == 0) {
                q += 4;
                int k = 0;
                while (*q && *q != '\n' && *q != '\r' && k < 31) setting_name[k++] = *q++;
                setting_name[k] = '\0';
            } else if (strncmp(q, "affiche=", 8) == 0) {
                q += 8;
                int k = 0;
                while (*q && *q != '\n' && *q != '\r' && k < 31) setting_display_name[k++] = *q++;
                setting_display_name[k] = '\0';
            } else if (strncmp(q, "type=", 5) == 0) {
                setting_account_type = (q[5] == '1') ? 1 : 0;
            } else if (strncmp(q, "photo=", 6) == 0) {
                set_copy_line(setting_account_photo, q + 6, (int)sizeof setting_account_photo);
            }
        }
        if ((q == buf || q[-1] == '\n') && in_bureau) {
            if (strncmp(q, "fond=", 5) == 0) {
                q += 5; setting_wall = 0;
                while (*q >= '0' && *q <= '9') { setting_wall = setting_wall * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "image=", 6) == 0) {
                set_copy_line(setting_wall_image, q + 6, (int)sizeof setting_wall_image);
            } else if (strncmp(q, "tz=", 3) == 0) {
                q += 3; setting_tz = 0;
                while (*q >= '0' && *q <= '9') { setting_tz = setting_tz * 10 + (*q - '0'); q++; }
                if (setting_tz < 0 || setting_tz >= TZ_COUNT) setting_tz = 0;
            } else if (strncmp(q, "ville=", 6) == 0) {
                set_copy_line(setting_weather_city, q + 6, (int)sizeof setting_weather_city);
                if (setting_weather_city[0] == '\0') set_copy(setting_weather_city, "Lille", (int)sizeof setting_weather_city);
            } else if (strncmp(q, "ville_choisie=", 14) == 0) {
                setting_weather_city_chosen = (q[14] == '1') ? 1 : 0;
            } else if (strncmp(q, "sec_last=", 9) == 0) {
                set_copy_line(sec_last, q + 9, (int)sizeof sec_last);
            } else if (strncmp(q, "sec_files=", 10) == 0) {
                q += 10; sec_files = 0;
                while (*q >= '0' && *q <= '9') { sec_files = sec_files * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "sec_threats=", 12) == 0) {
                q += 12; sec_threats = 0;
                while (*q >= '0' && *q <= '9') { sec_threats = sec_threats * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "sec_rt=", 7) == 0) {
                sec_rt = (q[7] == '1') ? 1 : 0;
            } else if (strncmp(q, "sec_def=", 8) == 0) {
                set_copy_line(sec_def_date, q + 8, (int)sizeof sec_def_date);
            } else if (strncmp(q, "app_txt=", 8) == 0) {
                q += 8; setting_app_txt = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_png=", 8) == 0) {
                q += 8; setting_app_png = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_mp4=", 8) == 0) {
                q += 8; setting_app_mp4 = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_md=", 7) == 0) {
                q += 7; setting_app_md = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_csv=", 8) == 0) {
                q += 8; setting_app_csv = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_jpg=", 8) == 0) {
                q += 8; setting_app_jpg = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_bmp=", 8) == 0) {
                q += 8; setting_app_bmp = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_pdf=", 8) == 0) {
                q += 8; setting_app_pdf = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_zip=", 8) == 0) {
                q += 8; setting_app_zip = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "app_html=", 9) == 0) {
                q += 9; setting_app_html = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "accent=", 7) == 0) {
                q += 7; setting_accent = 0;
                while (*q >= '0' && *q <= '9') { setting_accent = setting_accent * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "flou=", 5) == 0) {
                q += 5; setting_blur = 0;
                while (*q >= '0' && *q <= '9') { setting_blur = setting_blur * 10 + (*q - '0'); q++; }
                if (setting_blur < 1) setting_blur = 1;
                if (setting_blur > 12) setting_blur = 12;
            } else if (strncmp(q, "flou_terminal=", 14) == 0) {
                q += 14; setting_blur_terminal = 0;
                while (*q >= '0' && *q <= '9') { setting_blur_terminal = setting_blur_terminal * 10 + (*q - '0'); q++; }
                if (setting_blur_terminal > 12) setting_blur_terminal = 12;
            } else if (strncmp(q, "flou_explorer=", 14) == 0) {
                q += 14; setting_blur_explorer = 0;
                while (*q >= '0' && *q <= '9') { setting_blur_explorer = setting_blur_explorer * 10 + (*q - '0'); q++; }
                if (setting_blur_explorer > 12) setting_blur_explorer = 12;
            } else if (strncmp(q, "flou_settings=", 14) == 0) {
                q += 14; setting_blur_settings = 0;
                while (*q >= '0' && *q <= '9') { setting_blur_settings = setting_blur_settings * 10 + (*q - '0'); q++; }
                if (setting_blur_settings > 12) setting_blur_settings = 12;
            } else if (strncmp(q, "animations=", 11) == 0) {
                q += 11; setting_anim = 0;
                while (*q >= '0' && *q <= '9') { setting_anim = setting_anim * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "theme=", 6) == 0) {
                q += 6; setting_theme = 0;
                while (*q >= '0' && *q <= '9') { setting_theme = setting_theme * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "taille=", 7) == 0) {
                q += 7; setting_size = 0;
                while (*q >= '0' && *q <= '9') { setting_size = setting_size * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "textechelle=", 12) == 0) {
                q += 12; setting_text_scale = 0;
                while (*q >= '0' && *q <= '9') { setting_text_scale = setting_text_scale * 10 + (*q - '0'); q++; }
                if (setting_text_scale > 2) setting_text_scale = 0;
            } else if (strncmp(q, "contraste=", 10) == 0) {
                q += 10; setting_contrast = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "iconsize=", 9) == 0) {
                q += 9; desktop_icon_size = 0;
                while (*q >= '0' && *q <= '9') { desktop_icon_size = desktop_icon_size * 10 + (*q - '0'); q++; }
                if (desktop_icon_size < 0 || desktop_icon_size > 2) desktop_icon_size = 1;
            } else if (strncmp(q, "volume=", 7) == 0) {
                q += 7; setting_volume = 0;
                while (*q >= '0' && *q <= '9') { setting_volume = setting_volume * 10 + (*q - '0'); q++; }
                if (setting_volume > 100) setting_volume = 100;
            } else if (strncmp(q, "sound=", 6) == 0) {
                q += 6; setting_sound = 0;
                while (*q >= '0' && *q <= '9') { setting_sound = setting_sound * 10 + (*q - '0'); q++; }
                if (setting_sound > 1) setting_sound = 1;
            } else if (strncmp(q, "appvol_", 7) == 0) {
                const char *r = q + 7;
                for (int ai = 0; ai < APP_VOL_N; ai++) {
                    int kl = 0; while (app_vol_keys[ai][kl]) kl++;
                    if (strncmp(r, app_vol_keys[ai], kl) == 0 && r[kl] == '=') {
                        r += kl + 1; int v = 0;
                        while (*r >= '0' && *r <= '9') { v = v * 10 + (*r - '0'); r++; }
                        if (v < 0) v = 0;
                        if (v > 100) v = 100;
                        setting_app_vol[ai] = v;
                        break;
                    }
                }
            } else if (strncmp(q, "audio_out=", 10) == 0) {
                q += 10; setting_audio_out = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "audio_in=", 9) == 0) {
                q += 9; setting_audio_in = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "startup_sound=", 14) == 0) {
                q += 14; setting_startup_sound = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "notif_sound=", 12) == 0) {
                q += 12; setting_notif_sound = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "ssmin=", 6) == 0) {
                q += 6; setting_ss_min = 0;
                while (*q >= '0' && *q <= '9') { setting_ss_min = setting_ss_min * 10 + (*q - '0'); q++; }
                if (setting_ss_min != 1 && setting_ss_min != 5 && setting_ss_min != 10) setting_ss_min = 5;
            } else if (strncmp(q, "lock_min=", 9) == 0) {
                q += 9; setting_lock_min = 0;
                while (*q >= '0' && *q <= '9') { setting_lock_min = setting_lock_min * 10 + (*q - '0'); q++; }
                if (setting_lock_min != 0 && setting_lock_min != 1 && setting_lock_min != 5 && setting_lock_min != 10) setting_lock_min = 0;
            } else if (strncmp(q, "lock_msg=", 9) == 0) {
                set_copy_line(setting_lock_msg, q + 9, (int)sizeof setting_lock_msg);
                if (setting_lock_msg[0] == '\0') set_copy(setting_lock_msg, "Bienvenue sur WindClone", (int)sizeof setting_lock_msg);
            } else if (strncmp(q, "power_screen=", 13) == 0) {
                q += 13; setting_screen_off = 0;
                while (*q >= '0' && *q <= '9') { setting_screen_off = setting_screen_off * 10 + (*q - '0'); q++; }
                if (setting_screen_off != 0 && setting_screen_off != 1 && setting_screen_off != 5 && setting_screen_off != 10 && setting_screen_off != 30) setting_screen_off = 5;
            } else if (strncmp(q, "power_sleep=", 12) == 0) {
                q += 12; setting_sleep = 0;
                while (*q >= '0' && *q <= '9') { setting_sleep = setting_sleep * 10 + (*q - '0'); q++; }
                if (setting_sleep != 0 && setting_sleep != 1 && setting_sleep != 5 && setting_sleep != 10 && setting_sleep != 30) setting_sleep = 10;
            } else if (strncmp(q, "taskbar_auto=", 13) == 0) {
                q += 13; setting_taskbar_auto = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "multitache_snap=", 16) == 0) {
                q += 16; setting_mt_snap = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "multitache_alttab=", 18) == 0) {
                q += 18; setting_mt_alttab = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "multitache_vdesk=", 17) == 0) {
                q += 17; setting_mt_vdesk = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "res=", 4) == 0) {
                q += 4; setting_res = 0;
                while (*q >= '0' && *q <= '9') { setting_res = setting_res * 10 + (*q - '0'); q++; }
                if (setting_res < 0 || setting_res > 3) setting_res = 0;
            } else if (strncmp(q, "mon2_pos=", 9) == 0) {
                q += 9; setting_mon2_pos = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "mon2_res=", 9) == 0) {
                q += 9; setting_mon2_res = 0;
                while (*q >= '0' && *q <= '9') { setting_mon2_res = setting_mon2_res * 10 + (*q - '0'); q++; }
                if (setting_mon2_res < 0 || setting_mon2_res > 2) setting_mon2_res = 0;
            } else if (strncmp(q, "mon_primary=", 12) == 0) {
                q += 12; setting_mon_primary = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "lang=", 5) == 0) {
                q += 5; setting_lang = 0;
                while (*q >= '0' && *q <= '9') { setting_lang = setting_lang * 10 + (*q - '0'); q++; }
                if (setting_lang > 1) setting_lang = 1;
            } else if (strncmp(q, "device=", 7) == 0) {
                set_copy_line(setting_device, q + 7, (int)sizeof setting_device);
                if (setting_device[0] == '\0') set_copy(setting_device, "WINDCLONE-PC", 32);
            } else if (strncmp(q, "heure=", 6) == 0) {
                q += 6; int tv = 0;
                while (*q >= '0' && *q <= '9') { tv = tv * 10 + (*q - '0'); q++; }
                setting_time24 = (tv == 12) ? 0 : 1;
            } else if (strncmp(q, "firstday=", 9) == 0) {
                q += 9; setting_first_day = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "decalage=", 9) == 0) {
                int neg = 0;
                q += 9;
                if (*q == '-') { neg = 1; q++; }
                setting_offset = 0;
                while (*q >= '0' && *q <= '9') { setting_offset = setting_offset * 10 + (*q - '0'); q++; }
                if (neg) setting_offset = -setting_offset;
            } else if (strncmp(q, "dst_auto=", 9) == 0) {
                q += 9; setting_dst_auto = (*q == '1') ? 1 : 0;
            } else if (strncmp(q, "upd_h=", 6) == 0) {
                int neg = 0;
                q += 6;
                if (*q == '-') { neg = 1; q++; }
                setting_upd_h = 0;
                while (*q >= '0' && *q <= '9') { setting_upd_h = setting_upd_h * 10 + (*q - '0'); q++; }
                if (neg) setting_upd_h = -setting_upd_h;
            } else if (strncmp(q, "upd_m=", 6) == 0) {
                q += 6; setting_upd_m = 0;
                while (*q >= '0' && *q <= '9') { setting_upd_m = setting_upd_m * 10 + (*q - '0'); q++; }
            } else if (strncmp(q, "upd_found=", 10) == 0) {
                q += 10; setting_upd_found = (*q == '1');
            } else if (strncmp(q, "upd_last=", 9) == 0) {
                set_copy_line(upd_last, q + 9, (int)sizeof upd_last);
            } else if (strncmp(q, "upd_result=", 11) == 0) {
                set_copy_line(upd_result, q + 11, (int)sizeof upd_result);
            }
        }
        if (q == buf || q[-1] == '\n') {
            int sysv = 0;
            const char *r = NULL;
            if (strncmp(q, "setxsys_", 8) == 0) { sysv = 1; r = q + 8; }
            else if (strncmp(q, "setx_", 5) == 0) { r = q + 5; }
            if (r != NULL) {
                char nm[SETX_NAME]; int nk = 0;
                while (*r && *r != '=' && *r != '\n' && *r != '\r' && nk < SETX_NAME - 1) {
                    char c = *r++;
                    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
                    nm[nk++] = c;
                }
                nm[nk] = '\0';
                if (*r == '=' && nk > 0) {
                    r++;
                    int *cn = sysv ? &setx_sys_n : &setx_n;
                    char (*names)[SETX_NAME] = sysv ? setx_sys_names : setx_names;
                    char (*vals)[SETX_VAL] = sysv ? setx_sys_vals : setx_vals;
                    int slot = -1;
                    for (int i = 0; i < *cn; i++)
                        if (strcmp(names[i], nm) == 0) { slot = i; break; }
                    if (slot < 0 && *cn < SETX_MAX) slot = (*cn)++;
                    if (slot >= 0) {
                        int vk = 0;
                        while (*r && *r != '\n' && *r != '\r' && vk < SETX_VAL - 1)
                            vals[slot][vk++] = *r++;
                        vals[slot][vk] = '\0';
                        for (int k = 0; k <= nk && k < SETX_NAME; k++) names[slot][k] = nm[k];
                    }
                }
            }
        }
        q++;
    }

    /* Rust config reader: INI/TOML lookup now backs these Settings values. */
    {
        char cfgv[48];
        if (rust_cfg_get(buf, have, "bureau", "theme", cfgv, (int)sizeof cfgv)) {
            int v = 0, ok = cfgv[0] != '\0';
            for (int k = 0; cfgv[k]; k++) {
                if (cfgv[k] < '0' || cfgv[k] > '9') { ok = 0; break; }
                v = v * 10 + (cfgv[k] - '0');
            }
            if (ok && v <= 1) setting_theme = v;
        }
        if (rust_cfg_get(buf, have, "bureau", "iconsize", cfgv, (int)sizeof cfgv)) {
            int v = 0, ok = cfgv[0] != '\0';
            for (int k = 0; cfgv[k]; k++) {
                if (cfgv[k] < '0' || cfgv[k] > '9') { ok = 0; break; }
                v = v * 10 + (cfgv[k] - '0');
            }
            if (ok && v >= 0 && v <= 2) desktop_icon_size = v;
        }
    }

    if (setting_wall_image[0] != '\0')
        desktop_wall_image_set(setting_wall_image);
    else
        desktop_wall_set(setting_wall);
    desktop_accent_set(setting_accent);
    gfx_blur_set_radius(setting_blur);
    desktop_set_anim(setting_anim);
    desktop_set_theme(setting_theme);
    desktop_set_ui_scale(setting_size);
    gfx_set_text_scale(100 + setting_text_scale * 25);
    gfx_apply_screens(setting_mon2_res, setting_mon2_pos, setting_mon_primary);
    serial_write("settings: screens pos=");
    serial_write(setting_mon2_pos ? "left" : "right");
    serial_write(" res=");
    serial_write_dec((uint64_t)setting_mon2_res);
    serial_write(" primary=");
    serial_write_dec((uint64_t)setting_mon_primary);
    serial_write("\n");
    desktop_taskbar_set_autohide(setting_taskbar_auto);
    gfx_set_contrast(setting_contrast);
    desktop_volume_set(setting_sound ? setting_volume : 0);
    audio_set_ui_enabled(setting_sound);
    for (int ai = 0; ai < APP_VOL_N; ai++)
        audio_app_volume_set(app_vol_keys[ai], setting_app_vol[ai]);
    audio_set_startup_enabled(setting_startup_sound);
    audio_set_notify_enabled(setting_notif_sound);
    serial_write("settings: audio devices out=");
    serial_write(setting_audio_out ? "headphones" : "speakers");
    serial_write(" in=");
    serial_write(setting_audio_in ? "line" : "mic");
    serial_write(" startup=");
    serial_write_dec((uint64_t)setting_startup_sound);
    serial_write(" notif=");
    serial_write_dec((uint64_t)setting_notif_sound);
    serial_write("\n");
    serial_write("settings: sound volume=");
    serial_write_dec((uint64_t)setting_volume);
    serial_write(setting_sound ? " muted=0\n" : " muted=1\n");
    i18n_set_lang(setting_lang);
    desktop_lang_changed();
    rtc_set_offset(setting_offset);
    rtc_set_tz_offset((long)tz_offsets[setting_tz] * 60L);
    rtc_apply_dst(setting_dst_auto);
    serial_write("settings: timezone ");
    serial_write_dec((uint64_t)setting_tz);
    serial_write(" offset ");
    serial_write_dec((uint64_t)tz_offsets[setting_tz]);
    serial_write(" name=");
    serial_write(tz_names[setting_tz]);
    serial_write(" firstday=");
    serial_write(setting_first_day ? "sun" : "mon");
    serial_write(" time24=");
    serial_write_dec((uint64_t)(setting_time24 ? 24 : 12));
    serial_write(" dst_auto=");
    serial_write(setting_dst_auto ? "on" : "off");
    serial_write(" dst_offset=");
    serial_write_dec((uint64_t)rtc_get_dst_offset());
    serial_write(" lang=");
    serial_write(setting_lang ? "en\n" : "fr\n");
    if (setting_airplane) { setting_wifi_on = 0; setting_net_enabled = 0; }
    net_set_enabled(setting_net_enabled);
    if (net_config_set(setting_net_dhcp, setting_net_ip, setting_net_mask,
                       setting_net_gw, setting_net_dns) < 0) {
        setting_net_dhcp = 1;
        net_config_set(1, setting_net_ip, setting_net_mask, setting_net_gw, setting_net_dns);
    }
    if (net_set_dns_manual(setting_net_dns) < 0) net_set_dns_manual("");
    /* Do not recreate /Users here: before sign-in current_user is empty and
     * an owner-visible profile would be duplicated. OOBE and sign-in call
     * settings_set_name(), which creates it with the right owner. */
    serial_write("settings: clock offset ");
    if (setting_offset < 0) {
        serial_write("-");
        serial_write_dec((uint64_t)(-setting_offset));
    } else {
        serial_write_dec((uint64_t)setting_offset);
    }
    serial_write("\n");
    if (setting_upd_h >= 0) {
        serial_write("settings: last update check ");
        if (setting_upd_h < 10) serial_write("0");
        serial_write_dec((uint64_t)setting_upd_h);
        serial_write(":");
        if (setting_upd_m < 10) serial_write("0");
        serial_write_dec((uint64_t)setting_upd_m);
        serial_write(setting_upd_found ? " (update found)\n" : " (up to date)\n");
    }
    sec_hist_load();
    sec_ensure_def();
    serial_write("settings: weather city=");
    serial_write(setting_weather_city);
    serial_write(" security protection=active last=");
    serial_write(sec_last[0] ? sec_last : "none");
    serial_write(" files=");
    serial_write_dec((uint64_t)sec_files);
    serial_write(" rt=");
    serial_write(sec_rt ? "on" : "off");
    serial_write(" threats=");
    serial_write_dec((uint64_t)sec_threats);
    serial_write(" base=");
    serial_write(sec_def_date[0] ? sec_def_date : "none");
    serial_write(" hist=");
    serial_write_dec((uint64_t)sec_hist_n);
    serial_write("\n");
    serial_write("settings: update last=");
    serial_write(upd_last[0] ? upd_last : "none");
    serial_write(" result=");
    serial_write(upd_result[0] ? upd_result : "none");
    serial_write("\n");
    serial_write("settings: profile display=");
    serial_write(settings_display_name());
    serial_write(" type=");
    serial_write_dec((uint64_t)setting_account_type);
    serial_write(" photo=");
    serial_write(setting_account_photo[0] ? setting_account_photo : "none");
    serial_write("\n");
    setting_cookies = tmpfs_lookup("privacy_cookies_off") >= 0 ? 0 : 1;
    serial_write("settings: blur app terminal=");
    serial_write_dec((uint64_t)setting_blur_terminal);
    serial_write(" explorer=");
    serial_write_dec((uint64_t)setting_blur_explorer);
    serial_write(" settings=");
    serial_write_dec((uint64_t)setting_blur_settings);
    serial_write("\n");
    serial_write("settings: values iconsize=");
    serial_write_dec((uint64_t)desktop_icon_size);
    serial_write(" timeformat=");
    serial_write_dec((uint64_t)(setting_time24 ? 24 : 12));
    serial_write(" accent=");
    serial_write_dec((uint64_t)setting_accent);
    serial_write(" lang=");
    serial_write_dec((uint64_t)setting_lang);
    serial_write(" privacy_cookies=");
    serial_write_dec((uint64_t)(setting_cookies ? 1 : 0));
    serial_write(" theme=");
    serial_write(setting_theme ? "dark" : "light");
    serial_write(" wall=");
    serial_write_dec((uint64_t)setting_wall);
    serial_write(" tz=");
    serial_write_dec((uint64_t)setting_tz);
    if (setting_wall_image[0]) {
        serial_write(" image=");
        serial_write(setting_wall_image);
    }
    serial_write(" def_txt=");
    serial_write_dec((uint64_t)setting_app_txt);
    serial_write(" def_png=");
    serial_write_dec((uint64_t)setting_app_png);
    serial_write(" def_mp4=");
    serial_write_dec((uint64_t)setting_app_mp4);
    serial_write(" def_md=");
    serial_write_dec((uint64_t)setting_app_md);
    serial_write(" def_csv=");
    serial_write_dec((uint64_t)setting_app_csv);
    serial_write(" def_jpg=");
    serial_write_dec((uint64_t)setting_app_jpg);
    serial_write(" def_bmp=");
    serial_write_dec((uint64_t)setting_app_bmp);
    serial_write(" def_pdf=");
    serial_write_dec((uint64_t)setting_app_pdf);
    serial_write(" def_zip=");
    serial_write_dec((uint64_t)setting_app_zip);
    serial_write(" def_html=");
    serial_write_dec((uint64_t)setting_app_html);
    serial_write(" access=");
    serial_write_dec((uint64_t)(100 + setting_text_scale * 25));
    serial_write(" contrast=");
    serial_write(setting_contrast ? "high" : "off");
    serial_write("\n");
    serial_write("settings: startpins ");
    serial_write_dec((uint64_t)startpin_n);
    serial_write(" initialized=");
    serial_write_dec((uint64_t)(startpin_init ? 1 : 0));
    serial_write(" dnd=");
    serial_write_dec((uint64_t)(setting_dnd_on ? 1 : 0));
    serial_write(" ");
    serial_write_dec((uint64_t)setting_dnd_start);
    serial_write("-");
    serial_write_dec((uint64_t)setting_dnd_end);
    serial_write("\n");
    serial_write("settings: notif apps note=");
    serial_write_dec((uint64_t)setting_notif_app[0]);
    serial_write(" wordpad=");
    serial_write_dec((uint64_t)setting_notif_app[1]);
    serial_write(" browser=");
    serial_write_dec((uint64_t)setting_notif_app[2]);
    serial_write(" download=");
    serial_write_dec((uint64_t)setting_notif_app[3]);
    serial_write(" calendar=");
    serial_write_dec((uint64_t)setting_notif_app[4]);
    serial_write("\n");
    serial_write("settings: power screen=");
    serial_write_dec((uint64_t)setting_screen_off);
    serial_write(" sleep=");
    serial_write_dec((uint64_t)setting_sleep);
    serial_write(" taskbar_auto=");
    serial_write_dec((uint64_t)setting_taskbar_auto);
    serial_write("\n");
    serial_write("settings: multitask snap=");
    serial_write_dec((uint64_t)setting_mt_snap);
    serial_write(" alt_tab=");
    serial_write_dec((uint64_t)setting_mt_alttab);
    serial_write(" vdesk=");
    serial_write_dec((uint64_t)setting_mt_vdesk);
    serial_write("\n");
    if (setting_wifi_on && !setting_airplane && setting_net_enabled)
        settings_wifi_reconnect_boot();
    else {
        wifi_connected = -1;
        wifi_status_set(setting_airplane ? tr("Mode avion") : tr("Desactive"));
        serial_write(setting_airplane ? "wifi: radio off (mode avion)\n" : "wifi: radio off\n");
    }
    serial_write("settings: quickset wifi=");
    serial_write((setting_wifi_on && !setting_airplane) ? "on" : "off");
    serial_write(" bt=");
    serial_write(setting_bt_on ? "on" : "off");
    serial_write(" airplane=");
    serial_write(setting_airplane ? "on" : "off");
    serial_write(" saver=");
    serial_write(setting_saver ? "on" : "off");
    serial_write(" accessibility=");
    serial_write(setting_accessibility ? "on" : "off");
    serial_write(" projection=");
    serial_write_dec((uint64_t)setting_project);
    serial_write(" brightness=");
    serial_write_dec((uint64_t)setting_brightness);
    serial_write(" nightlight=");
    serial_write(setting_night_light ? "on" : "off");
    serial_write(" dnd=");
    serial_write_dec((uint64_t)(setting_dnd_on ? 1 : 0));
    serial_write("\n");
    app_uninst_load();
    upd_hist_load();
    sec_hist_load();
    sec_ensure_def();
    serial_write("settings: lock loaded welcome=");
    serial_write(setting_lock_msg);
    serial_write(" auto=");
    serial_write_dec((uint64_t)setting_lock_min);
    serial_write("\n");
    serial_write("settings: update history restored n=");
    serial_write_dec((uint64_t)upd_hist_n);
    serial_write("\n");
    serial_write("settings: loaded\n");
}

static void settings_dns_commit(void)
{
    dns_buf[dns_len] = '\0';
    if (net_set_dns_manual(dns_buf) < 0) {
        serial_write("settings: dns invalide\n");
        return;
    }
    set_copy(setting_net_dns, dns_buf, 16);
    settings_save();
    serial_write("settings: dns manuel ");
    serial_write(dns_buf[0] ? dns_buf : "auto");
    serial_write("\n");
    dns_edit = 0;
}

static void settings_net_test(void)
{
    if (dns_edit) settings_dns_commit();
    net_test_status[0] = '\0';
    if (!(setting_net_enabled && !setting_airplane)) {
        const char *s = tr("reseau_desactive_court");
        int i = 0; while (s[i] && i < 39) { net_test_status[i] = s[i]; i++; }
        net_test_status[i] = '\0';
        serial_write("settings: network test skipped disabled\n");
        return;
    }
    char ip[16] = "-", gw[16] = "-", dns[16] = "-";
    if (net_lease_valid()) {
        ip_to_str(net_lease_ip(), ip);
        ip_to_str(net_lease_gateway(), gw);
        ip_to_str(net_dns_server(), dns);
    }
    serial_write("settings: network test ip=");
    serial_write(ip);
    serial_write(" gw=");
    serial_write(gw);
    serial_write(" dns=");
    serial_write(dns);
    serial_write("\n");
    if (!net_resolved() || !net_start_fetch("/", "net/test")) {
        const char *s = tr("Echec de la connexion");
        int i = 0; while (s[i] && i < 39) { net_test_status[i] = s[i]; i++; }
        net_test_status[i] = '\0';
        serial_write("settings: network test failed\n");
        return;
    }
    net_test_active = 1;
    const char *s = tr("Test en cours...");
    int i = 0; while (s[i] && i < 39) { net_test_status[i] = s[i]; i++; }
    net_test_status[i] = '\0';
    serial_write("settings: network test started\n");
}

static void settings_add_submit(void)
{
    add_name[add_name_len] = '\0';
    add_pw[add_pw_len] = '\0';
    if (add_name_len == 0) {
        const char *s = tr("Nom requis");
        int i = 0; while (s[i] && i < 63) { add_status[i] = s[i]; i++; }
        add_status[i] = '\0';
        serial_write("settings: account add refused empty\n");
        return;
    }
    int r = desktop_account_add(add_name, add_pw);
    if (r == 0) {
        const char *s = tr("Compte ajoute");
        int i = 0; while (s[i] && i < 63) { add_status[i] = s[i]; i++; }
        add_status[i] = '\0';
        serial_write("settings: account added ");
        serial_write(add_name);
        serial_write("\n");
        add_name_len = 0; add_name[0] = '\0';
        add_pw_len = 0; add_pw[0] = '\0';
        add_focus = 0;
    } else {
        const char *s = r == -2 ? tr("Ce compte existe deja") : r == -3 ? tr("Compte refuse") : tr("Erreur");
        int i = 0; while (s[i] && i < 63) { add_status[i] = s[i]; i++; }
        add_status[i] = '\0';
        serial_write("settings: account add refused ");
        serial_write_dec((uint64_t)(-r));
        serial_write("\n");
    }
}

static void settings_pw_submit(void)
{
    pw_old[pw_len[0]] = '\0'; pw_new[pw_len[1]] = '\0'; pw_confirm[pw_len[2]] = '\0';
    const char *msg = NULL;
    if (pw_len[1] == 0) {
        msg = tr("Nouveau mot de passe requis");
        serial_write("account: password refused empty\n");
    } else if (strcmp(pw_new, pw_confirm) != 0) {
        msg = tr("Les mots de passe ne correspondent pas");
        serial_write("account: password refused mismatch\n");
    } else {
        int r = desktop_account_change_password(pw_old, pw_new);
        if (r == -1) {
            msg = tr("Ancien mot de passe incorrect");
        } else if (r == 0) {
            msg = tr("Mot de passe change");
        } else {
            msg = r == -2 ? tr("Nouveau mot de passe requis") : tr("Mot de passe refuse");
        }
    }
    pw_len[0] = pw_len[1] = pw_len[2] = 0;
    pw_old[0] = pw_new[0] = pw_confirm[0] = '\0';
    pw_focus = 0;
    int n = 0; while (msg && msg[n] && n < 63) { pw_status[n] = msg[n]; n++; }
    pw_status[n] = '\0';
    if (msg) { serial_write("settings: password status "); serial_write(msg); serial_write("\n"); }
}

static void settings_pin_submit(void)
{
    pin_buf[pin_len] = '\0';
    int r = desktop_account_set_pin(pin_buf);
    const char *msg;
    if (r == 0) {
        msg = tr("PIN defini");
        serial_write("settings: pin status PIN defini\n");
    } else {
        msg = tr("PIN refuse : 4 chiffres requis");
        serial_write("account: pin refused\n");
        serial_write("settings: pin status PIN refuse : 4 chiffres requis\n");
    }
    pin_len = 0;
    pin_buf[0] = '\0';
    pin_focus = 0;
    int n = 0;
    while (msg && msg[n] && n < 63) { pin_status[n] = msg[n]; n++; }
    pin_status[n] = '\0';
}

static void settings_device_commit(void)
{
    char nb[32]; int o = 0;
    for (int i = 0; i < dev_len && o < 31; i++) {
        char c = dev_buf[i];
        if (c == ' ' || c == '\t') continue;
        nb[o++] = c;
    }
    nb[o] = '\0';
    if (o == 0) {
        const char *d = "WINDCLONE-PC";
        for (o = 0; d[o] && o < 31; o++) nb[o] = d[o];
        nb[o] = '\0';
    }
    dev_editing = 0;
    settings_set_device_name(nb);
}

int settings_typing(void)
{
    return search_focus || dt_focus != 0 || name_editing || disp_editing || city_editing || add_focus != 0 || pw_focus != 0 || pin_focus != 0 || dns_edit || wifi_edit || dev_editing || lockmsg_editing;
}

int settings_key(int ch)
{
    if (lockmsg_editing) {
        if (ch == 27) {
            lockmsg_editing = 0;
            lockmsg_fresh = 0;
            serial_write("settings: lock message edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_lockmsg_commit();
            return 1;
        }
        if (ch == '\b') {
            if (lockmsg_fresh) { lockmsg_fresh = 0; lockmsg_len = 0; lockmsg_buf[0] = '\0'; }
            else if (lockmsg_len > 0) { lockmsg_len--; lockmsg_buf[lockmsg_len] = '\0'; }
            return 1;
        }
        if (ch >= 32 && ch < 127 && lockmsg_len < 63) {
            if (lockmsg_fresh) { lockmsg_fresh = 0; lockmsg_len = 0; lockmsg_buf[0] = '\0'; }
            lockmsg_buf[lockmsg_len++] = (char)ch;
            lockmsg_buf[lockmsg_len] = '\0';
        }
        return 1;
    }
    if (dev_editing) {
        if (ch == 27) {
            dev_editing = 0;
            serial_write("settings: device edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_device_commit();
            return 1;
        }
        if (ch == '\b') {
            if (dev_fresh) { dev_fresh = 0; dev_len = 0; dev_buf[0] = '\0'; }
            else if (dev_len > 0) { dev_len--; dev_buf[dev_len] = '\0'; }
            return 1;
        }
        if (ch >= 32 && ch < 127 && dev_len < 31) {
            if (dev_fresh) { dev_fresh = 0; dev_len = 0; dev_buf[0] = '\0'; }
            dev_buf[dev_len++] = (char)ch;
            dev_buf[dev_len] = '\0';
        }
        return 1;
    }
    if (search_focus) {
        if (ch == 27) {
            search_focus = 0; search_len = 0; search_buf[0] = '\0';
            serial_write("settings: search cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            int ids[SEARCH_MAX]; int tot = 0;
            int n = search_fill(search_buf, ids, SEARCH_MAX, &tot);
            if (n > 0) {
                serial_write("settings: search open ");
                serial_write(search_page_key(ids[0]));
                serial_write("\n");
                settings_search_open(ids[0]);
            } else {
                serial_write("settings: search no match\n");
            }
            return 1;
        }
        if (ch == '\b' || ch == 127) {
            if (search_len > 0) search_len--;
            search_buf[search_len] = '\0';
            settings_search_log();
            return 1;
        }
        if (ch >= 32 && ch < 127) {
            if (search_len < (int)sizeof search_buf - 1) {
                search_buf[search_len++] = (char)ch;
                search_buf[search_len] = '\0';
            }
            settings_search_log();
            return 1;
        }
        return 1;
    }
    if (dt_focus) {
        char *buf = dt_focus == 1 ? dt_time_buf : dt_date_buf;
        if (ch == 27) {
            dt_focus = 0; dt_fresh = 0;
            serial_write("settings: datetime edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_datetime_commit();
            return 1;
        }
        if (ch == '\b') {
            if (dt_fresh) { dt_fresh = 0; buf[0] = '\0'; }
            else {
                int l = 0; while (buf[l]) l++;
                if (l > 0) buf[l - 1] = '\0';
            }
            return 1;
        }
        if (ch >= 32 && ch < 127) {
            int l = 0; while (buf[l]) l++;
            int max = dt_focus == 1 ? 5 : 10;
            if (dt_fresh) { dt_fresh = 0; l = 0; buf[0] = '\0'; }
            if (l < max) { buf[l++] = (char)ch; buf[l] = '\0'; }
        }
        return 1;
    }
    if (wifi_edit) {
        if (ch == 27) {
            wifi_edit = 0;
            serial_write("settings: wifi edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_wifi_commit();
            return 1;
        }
        if (ch == '\b') {
            if (wifi_pw_len > 0) { wifi_pw_len--; wifi_pw[wifi_pw_len] = '\0'; }
            return 1;
        }
        if (ch >= 32 && ch < 127 && wifi_pw_len < (int)sizeof wifi_pw - 1) {
            wifi_pw[wifi_pw_len++] = (char)ch;
            wifi_pw[wifi_pw_len] = '\0';
        }
        return 1;
    }
    if (dns_edit) {
        if (ch == 27) {
            dns_edit = 0;
            serial_write("settings: dns edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_dns_commit();
            return 1;
        }
        if (ch == '\b') {
            if (dns_len > 0) dns_buf[--dns_len] = '\0';
            return 1;
        }
        if (ch >= 32 && ch < 127 && dns_len < (int)sizeof dns_buf - 1) {
            dns_buf[dns_len++] = (char)ch;
            dns_buf[dns_len] = '\0';
        }
        return 1;
    }
    if (city_editing) {
        if (ch == 27) {
            city_editing = 0;
            serial_write("settings: weather city cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            if (city_len > 0) {
                int i = 0;
                while (city_buf[i] && i < (int)sizeof setting_weather_city - 1) { setting_weather_city[i] = city_buf[i]; i++; }
                setting_weather_city[i] = '\0';
            } else {
                set_copy(setting_weather_city, "Lille", (int)sizeof setting_weather_city);
            }
            city_editing = 0;
            setting_weather_city_chosen = 1;
            settings_save();
            serial_write("settings: weather city ");
            serial_write(setting_weather_city);
            serial_write("\n");
            return 1;
        }
        if (ch == '\b') {
            if (city_fresh) { city_fresh = 0; city_len = 0; city_buf[0] = '\0'; }
            else if (city_len > 0) { city_len--; city_buf[city_len] = '\0'; }
            return 1;
        }
        if (ch >= 32 && ch < 127 && city_len < (int)sizeof city_buf - 1) {
            if (city_fresh) { city_fresh = 0; city_len = 0; city_buf[0] = '\0'; }
            city_buf[city_len++] = (char)ch;
            city_buf[city_len] = '\0';
            return 1;
        }
        return 1;
    }
    if (disp_editing) {
        if (ch == 27) {
            disp_editing = 0;
            serial_write("settings: display name edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            if (disp_len > 0) {
                int i = 0;
                while (i < disp_len && i < 31) { setting_display_name[i] = disp_buf[i]; i++; }
                setting_display_name[i] = '\0';
            } else {
                setting_display_name[0] = '\0';
            }
            disp_editing = 0;
            settings_save();
            serial_write("settings: display name ");
            serial_write(settings_display_name());
            serial_write("\n");
            return 1;
        }
        if (ch == '\b') {
            if (disp_fresh) { disp_fresh = 0; disp_len = 0; disp_buf[0] = '\0'; }
            else if (disp_len > 0) { disp_len--; disp_buf[disp_len] = '\0'; }
            return 1;
        }
        if (ch >= 32 && ch < 127 && disp_len < 31) {
            if (disp_fresh) { disp_fresh = 0; disp_len = 0; disp_buf[0] = '\0'; }
            disp_buf[disp_len++] = (char)ch;
            disp_buf[disp_len] = '\0';
            return 1;
        }
        return 1;
    }
    if (pin_focus != 0) {
        if (ch == 27) {
            pin_focus = 0;
            pin_len = 0; pin_buf[0] = '\0';
            serial_write("settings: pin edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            settings_pin_submit();
            return 1;
        }
        if (ch == '\b') {
            if (pin_len > 0) pin_buf[--pin_len] = '\0';
            return 1;
        }
        if (ch >= '0' && ch <= '9' && pin_len < 4) {
            pin_buf[pin_len++] = (char)ch;
            pin_buf[pin_len] = '\0';
            return 1;
        }
        return 1;
    }
    if (pw_focus != 0) {
        char *bufs[3] = { pw_old, pw_new, pw_confirm };
        char *buf = bufs[pw_focus - 1];
        int *len = &pw_len[pw_focus - 1];
        if (ch == 27) {
            pw_focus = 0;
            serial_write("settings: password edit cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            pw_focus = 0;
            return 1;
        }
        if (ch == '\b') {
            if (*len > 0) buf[--(*len)] = '\0';
            return 1;
        }
        if (ch >= 32 && ch < 127 && *len < 31) {
            buf[(*len)++] = (char)ch;
            buf[*len] = '\0';
        }
        return 1;
    }
    if (add_focus != 0) {
        char *buf = add_focus == 1 ? add_name : add_pw;
        int *len = add_focus == 1 ? &add_name_len : &add_pw_len;
        int cap = 31;
        if (ch == 27) {
            add_focus = 0;
            serial_write("settings: account add cancelled\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            if (add_focus == 1 && add_name_len > 0) {
                add_focus = 2;
            } else {
                settings_add_submit();
            }
            return 1;
        }
        if (ch == '\b') {
            if (*len > 0) buf[--(*len)] = '\0';
            return 1;
        }
        if (ch >= 32 && ch < 127 && *len < cap) {
            buf[(*len)++] = (char)ch;
            buf[*len] = '\0';
        }
        return 1;
    }
    if (!name_editing) return 0;
    if (ch == 27) { /* cancel */
        name_editing = 0;
        serial_write("settings: name edit cancelled\n");
        return 1;
    }
    if (ch == '\n' || ch == '\r') {
        if (name_len > 0) {
            int i = 0;
            while (i < name_len && i < 31) { setting_name[i] = name_buf[i]; i++; }
            setting_name[i] = '\0';
        }
        name_editing = 0;
        settings_save();
        desktop_account_set_name(setting_name);
        serial_write("settings: account name ");
        serial_write(setting_name);
        serial_write("\n");
        return 1;
    }
    if (ch == '\b') {
        if (name_fresh) {
            name_fresh = 0;
            name_len = 0;
            name_buf[0] = '\0';
        } else if (name_len > 0) {
            name_len--;
            name_buf[name_len] = '\0';
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && name_len < 31) {
        if (name_fresh) {
            name_fresh = 0;
            name_len = 0;
            name_buf[0] = '\0';
        }
        name_buf[name_len++] = (char)ch;
        name_buf[name_len] = '\0';
        return 1;
    }
    return 1;
}

static void page_access(int x, int y, int w, int h, int mx, int my)
{
    (void)w; (void)h; (void)mx; (void)my;
    heading(x, y, tr("accessibilite"), tr("Taille du texte et contraste eleve"));
    gfx_text_ui_bold(x, y + 64, tr("Taille du texte"), C_INK_S);
    gfx_text_ui(x, y + 88, tr("Menus et titres de fenetres : 100 %, 125 % ou 150 %"), C_MUTED_S);
    static const char *const labels[3] = { "100 %", "125 %", "150 %" };
    for (int i = 0; i < 3; i++) {
        int bx = x + i * 124, by = y + 112;
        int sel = (i == setting_text_scale);
        uint32_t bg = sel ? C_ACCENT_S : C_CARD_S;
        uint32_t fg = sel ? C_WHITE_S : C_INK_S;
        gfx_round_rect(bx, by, 110, 34, 4, bg);
        if (!sel) {
            gfx_round_rect(bx, by, 110, 34, 4, C_BORDER_S);
            gfx_round_rect(bx + 1, by + 1, 108, 32, 3, bg);
        }
        gfx_text_ui(bx + (110 - gfx_text_ui_width(labels[i])) / 2, by + 9,
                    labels[i], fg);
    }
    gfx_text_ui_bold(x, y + 170, tr("Contraste eleve"), C_INK_S);
    gfx_text_ui(x, y + 194, tr("Fonds sombres, texte blanc et jaune, bordures nettes"), C_MUTED_S);
    int by = y + 222;
    int on = setting_contrast;
    gfx_round_rect(x, by, 260, 36, 4, on ? C_ACCENT_S : C_CARD_S);
    if (!on) {
        gfx_round_rect(x, by, 260, 36, 4, C_BORDER_S);
        gfx_round_rect(x + 1, by + 1, 258, 34, 3, C_CARD_S);
    }
    gfx_text_ui(x + 14, by + 10, on ? tr("Contraste eleve : active") : tr("Contraste eleve : desactive"),
                on ? C_WHITE_S : C_INK_S);
    char info[64]; int n = 0;
    const char *pre = tr("Taille appliquee : ");
    while (*pre && n < 50) info[n++] = *pre++;
    const char *val = labels[setting_text_scale];
    while (*val && n < 60) info[n++] = *val++;
    info[n] = '\0';
    gfx_text_ui(x, y + 278, info, C_MUTED_S);
}

static void page_privacy(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    heading(x, y, tr("Confidentialité"), tr("Cookies, suivi et données du navigateur"));
    int n = http_cookie_count();
    char cnt[64]; int cn = 0;
    const char *pre = tr("Cookies enregistres : ");
    while (*pre && cn < 50) cnt[cn++] = *pre++;
    char num[12]; int ni = 0;
    int v = n;
    if (v == 0) num[ni++] = '0';
    else { char rv[12]; int ri = 0; while (v > 0) { rv[ri++] = (char)('0' + v % 10); v /= 10; } while (ri > 0) num[ni++] = rv[--ri]; }
    for (int i = 0; i < ni && cn < 62; i++) cnt[cn++] = num[i];
    cnt[cn] = '\0';
    card(x, y + 64, w, 74);
    gfx_text_ui_bold(x + 18, y + 78, cnt, C_INK_S);
    gfx_text_ui(x + 18, y + 102, tr("Cookies persistants dans /Users/<utilisateur>/cookies.txt"), C_MUTED_S);

    /* Real privacy switch: blocking cookies stops Set-Cookie storage and
     * removes the Cookie request header immediately, and persists through
     * /privacy_cookies_off across reboots. */
    card(x, y + 150, w, 52);
    mt_toggle(x + 12, y + 163, w - 24, tr("Enregistrer les cookies"),
              setting_cookies ? tr("Autorise") : tr("Bloque"), setting_cookies);

    card(x, y + 220, w, 240);
    if (n == 0) {
        gfx_text_ui(x + 18, y + 242, tr("Aucun cookie enregistre."), C_MUTED_S);
    } else {
        for (int i = 0; i < n && i < 9; i++) {
            char name[40], domain[72], value[100];
            if (!http_cookie_get(i, name, (int)sizeof name, domain, (int)sizeof domain,
                                 value, (int)sizeof value)) continue;
            int ry = y + 236 + i * 25;
            char line[160]; int ln = 0;
            for (int k = 0; name[k] && ln < 45; k++) line[ln++] = name[k];
            if (ln < 50) line[ln++] = '=';
            for (int k = 0; value[k] && ln < 145; k++) line[ln++] = value[k];
            line[ln] = '\0';
            gfx_text_ui_ellipsis(x + 18, ry, line, w - 210, C_INK_S);
            gfx_text_ui_ellipsis(x + w - 180, ry, domain, 162, C_MUTED_S);
        }
        if (n > 9) gfx_text_ui(x + 18, y + 438, tr("... et d'autres cookies"), C_MUTED_S);
    }
    gfx_round_rect(x, y + 480, 200, 32, 4, C_ACCENT_S);
    gfx_text_ui(x + (200 - gfx_text_ui_width(tr("Effacer les cookies"))) / 2, y + 489,
                tr("Effacer les cookies"), C_WHITE_S);
    if (privacy_status[0]) gfx_text_ui(x + 216, y + 489, tr(privacy_status), C_MUTED_S);
}

static void sec_stamp_now(char *out)
{
    int hh = -1, mm = -1, dd = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, NULL);
    if (rtc_today(&dd, &mo, &yr) && hh >= 0 && mm >= 0) {
        int n = 0;
        out[n++] = (char)('0' + (yr / 1000) % 10);
        out[n++] = (char)('0' + (yr / 100) % 10);
        out[n++] = (char)('0' + (yr / 10) % 10);
        out[n++] = (char)('0' + yr % 10);
        out[n++] = '-';
        out[n++] = (char)('0' + (mo / 10) % 10);
        out[n++] = (char)('0' + mo % 10);
        out[n++] = '-';
        out[n++] = (char)('0' + (dd / 10) % 10);
        out[n++] = (char)('0' + dd % 10);
        out[n++] = ' ';
        out[n++] = (char)('0' + (hh / 10) % 10);
        out[n++] = (char)('0' + hh % 10);
        out[n++] = ':';
        out[n++] = (char)('0' + (mm / 10) % 10);
        out[n++] = (char)('0' + mm % 10);
        out[n] = '\0';
    } else {
        set_copy(out, tr("date inconnue"), 24);
    }
}

static void sec_ensure_def(void)
{
    if (sec_def_date[0]) return;
    char st[24];
    sec_stamp_now(st);
    int n = 0;
    while (st[n] && st[n] != ' ' && n < 11) { sec_def_date[n] = st[n]; n++; }
    sec_def_date[n] = '\0';
    if (n == 0) set_copy(sec_def_date, "inconnue", (int)sizeof sec_def_date);
    serial_write("security: definitions version=");
    serial_write_dec((uint64_t)SEC_DEF_VERSION);
    serial_write(" date=");
    serial_write(sec_def_date);
    serial_write(" status=up-to-date\n");
}

static void sec_hist_load(void)
{
    sec_hist_n = 0;
    char buf[SEC_HIST_MAX * 136 + 16];
    int n = state_load("/security_history.ini", buf, (int)sizeof buf);
    if (n <= 0) return;
    char *p = buf;
    while (*p && sec_hist_n < SEC_HIST_MAX) {
        while (*p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (strncmp(p, "entry=", 6) == 0) {
            p += 6;
            int l = 0;
            while (p[l] && p[l] != '\n' && p[l] != '\r' && l < 127) {
                sec_hist[sec_hist_n][l] = p[l];
                l++;
            }
            sec_hist[sec_hist_n][l] = '\0';
            if (l > 0) sec_hist_n++;
        }
        while (*p && *p != '\n') p++;
    }
}

static void sec_hist_save(void)
{
    char buf[SEC_HIST_MAX * 136 + 16];
    int p = 0;
    for (int i = 0; i < sec_hist_n; i++) {
        const char *pre = "entry=";
        for (int k = 0; pre[k]; k++) buf[p++] = pre[k];
        for (int k = 0; sec_hist[i][k] && p < (int)sizeof buf - 2; k++)
            buf[p++] = sec_hist[i][k];
        buf[p++] = '\n';
    }
    state_save("/security_history.ini", buf, p);
}

static void sec_hist_add(const char *stamp, const char *threat, const char *name)
{
    for (int i = SEC_HIST_MAX - 1; i > 0; i--) {
        for (int k = 0; k < 128; k++) sec_hist[i][k] = sec_hist[i - 1][k];
    }
    char line[128]; int l = 0;
    const char *parts[5] = { stamp && stamp[0] ? stamp : "date inconnue", " - ",
                             threat, " - /", name };
    for (int i = 0; i < 5; i++)
        for (int k = 0; parts[i][k] && l < 127; k++) line[l++] = parts[i][k];
    line[l] = '\0';
    for (int k = 0; k <= l && k < 128; k++) sec_hist[0][k] = line[k];
    if (sec_hist_n < SEC_HIST_MAX) sec_hist_n++;
    sec_hist_save();
    serial_write("security: detection history add ");
    serial_write(sec_hist[0]);
    serial_write("\n");
    klog("security: detection %s", sec_hist[0]);
}

static const char *const sec_sig_names[2] = {
    "EICAR-Test-File", "Winclone.Test.Threat"
};
static const char *const sec_sig_patterns[2] = {
    "EICAR-STANDARD-ANTIVIRUS-TEST-FILE", "WINCLONE-TEST-THREAT"
};

static int sec_buf_has(const char *buf, int len, const char *pat)
{
    int pl = 0; while (pat[pl]) pl++;
    for (int i = 0; i + pl <= len; i++) {
        int k = 0;
        while (k < pl && buf[i + k] == pat[k]) k++;
        if (k == pl) return 1;
    }
    return 0;
}

static const char *sec_scan_file(const char *name)
{
    static char fbuf[8193];
    char path[160]; int pn = 0;
    path[pn++] = '/';
    for (int i = 0; name[i] && pn < 158; i++) path[pn++] = name[i];
    path[pn] = '\0';
    int64_t fd = vfs_open(path);
    if (fd < 0) return NULL;
    int have = 0;
    while (have < 8192) {
        int64_t got = vfs_read(fd, fbuf + have, (uint64_t)(8192 - have));
        if (got <= 0) break;
        have += (int)got;
    }
    vfs_close(fd);
    for (int i = 0; i < 2; i++)
        if (sec_buf_has(fbuf, have, sec_sig_patterns[i])) return sec_sig_names[i];
    return NULL;
}

static void sec_scan_collect(const char *prefix, const char *label,
                             const char *stamp, int *files, int *threats)
{
    struct wc_dirent de;
    int f = 0, t = 0;
    int plen = 0; while (prefix[plen]) plen++;
    for (unsigned long i = 0; vfs_dirent(i, &de) == 0; i++) {
        if (de.flags & WC_ENTRY_DIR) continue;
        int ok = 1;
        for (int k = 0; k < plen; k++) if (de.name[k] != prefix[k]) { ok = 0; break; }
        if (!ok) continue;
        f++;
        const char *th = sec_scan_file(de.name);
        if (th) {
            t++;
            serial_write("security: threat ");
            serial_write(de.name);
            serial_write(" signature=");
            serial_write(th);
            serial_write("\n");
            sec_hist_add(stamp, th, de.name);
        }
    }
    *files = f; *threats = t;
    serial_write("security: scan folder ");
    serial_write(label);
    serial_write(" files=");
    serial_write_dec((uint64_t)f);
    serial_write(" threats=");
    serial_write_dec((uint64_t)t);
    serial_write("\n");
}

static void security_scan(void)
{
    serial_write("security: scan start\n");
    sec_ensure_def();
    sec_stamp_now(sec_last);
    static const char *const pref[7] = {
        "Bureau/", "docs/", "Users/", "Telechargements/", "Images/", "Musique/", "Videos/"
    };
    static const char *const pn[7] = {
        "Bureau", "Documents", "Utilisateur", "Telechargements", "Images", "Musique", "Videos"
    };
    int files = 0, threats = 0;
    for (int i = 0; i < 7; i++) {
        int f = 0, t = 0;
        sec_scan_collect(pref[i], pn[i], sec_last, &f, &t);
        files += f; threats += t;
    }
    sec_files = files;
    sec_threats = threats;
    settings_save();
    serial_write("security: scan done files=");
    serial_write_dec((uint64_t)files);
    serial_write(" threats=");
    serial_write_dec((uint64_t)threats);
    serial_write("\n");
    serial_write("settings: security scan done files=");
    serial_write_dec((uint64_t)files);
    serial_write(" threats=");
    serial_write_dec((uint64_t)threats);
    serial_write("\n");
    klog("settings: security scan done %d files %d threats", files, threats);
}

static void security_scan_folder(const char *prefix, const char *label)
{
    serial_write("security: scan start\n");
    sec_ensure_def();
    sec_stamp_now(sec_last);
    int files = 0, threats = 0;
    sec_scan_collect(prefix, label, sec_last, &files, &threats);
    sec_files = files;
    sec_threats = threats;
    settings_save();
    serial_write("security: scan done files=");
    serial_write_dec((uint64_t)files);
    serial_write(" threats=");
    serial_write_dec((uint64_t)threats);
    serial_write("\n");
    serial_write("settings: security scan done files=");
    serial_write_dec((uint64_t)files);
    serial_write(" threats=");
    serial_write_dec((uint64_t)threats);
    serial_write("\n");
    klog("settings: security scan %s %d files %d threats", label, files, threats);
}
static void upd_stamp_now(char *out, int cap)
{
    int hh = -1, mm = -1, dd = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, NULL);
    if (rtc_today(&dd, &mo, &yr) && hh >= 0 && mm >= 0) {
        int n = 0;
        const int vals[5] = { yr, mo, dd, hh, mm };
        const int wids[5] = { 4, 2, 2, 2, 2 };
        const char seps[5] = { '-', '-', ' ', ':', 0 };
        for (int k = 0; k < 5 && n + 6 < cap; k++) {
            int v = vals[k], w = wids[k];
            int div = 1;
            for (int q = 1; q < w; q++) div *= 10;
            for (int q = 0; q < w; q++) {
                out[n++] = (char)('0' + (v / div) % 10);
                div /= 10;
            }
            if (seps[k]) out[n++] = seps[k];
        }
        out[n] = '\0';
    } else {
        set_copy(out, tr("date inconnue"), cap);
    }
}

static void upd_hist_load(void)
{
    upd_hist_n = 0;
    char buf[1024];
    int n = state_load("/update_history.ini", buf, (int)sizeof buf);
    if (n <= 0) return;
    char *p = buf;
    while (*p && upd_hist_n < UPD_HIST_MAX) {
        while (*p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (strncmp(p, "entry=", 6) == 0) {
            p += 6;
            int l = 0;
            while (p[l] && p[l] != '\n' && p[l] != '\r' && l < 95) {
                upd_hist[upd_hist_n][l] = p[l];
                l++;
            }
            upd_hist[upd_hist_n][l] = '\0';
            if (l > 0) upd_hist_n++;
        }
        while (*p && *p != '\n') p++;
    }
}

static void upd_hist_save(void)
{
    char buf[UPD_HIST_MAX * 104 + 16];
    int p = 0;
    for (int i = 0; i < upd_hist_n; i++) {
        const char *pre = "entry=";
        for (int k = 0; pre[k]; k++) buf[p++] = pre[k];
        for (int k = 0; upd_hist[i][k] && p < (int)sizeof buf - 2; k++)
            buf[p++] = upd_hist[i][k];
        buf[p++] = '\n';
    }
    state_save("/update_history.ini", buf, p);
}

static void upd_hist_add(const char *stamp, const char *result)
{
    for (int i = UPD_HIST_MAX - 1; i > 0; i--) {
        for (int k = 0; k < 96; k++) upd_hist[i][k] = upd_hist[i - 1][k];
    }
    int l = 0;
    const char *parts[3] = { stamp && stamp[0] ? stamp : "date inconnue", " - ", result && result[0] ? result : "resultat inconnu" };
    for (int i = 0; i < 3; i++)
        for (int k = 0; parts[i][k] && l < 95; k++) upd_hist[0][l++] = parts[i][k];
    upd_hist[0][l] = '\0';
    if (upd_hist_n < UPD_HIST_MAX) upd_hist_n++;
    upd_hist_save();
    serial_write("settings: update history add ");
    serial_write(upd_hist[0]);
    serial_write("\n");
    klog("settings: update journal %s", upd_hist[0]);
}

static int upd_extract_ver(const char *buf, char *out, int cap)
{
    const char *p = buf;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (strncmp(p, "version=", 8) == 0) p += 8;
    while (*p == ' ' || *p == '\t' || *p == '=' || *p == ':') p++;
    int n = 0;
    while ((*p >= '0' && *p <= '9') || *p == '.') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    return n > 0;
}

static int upd_ver_cmp(const char *a, const char *b)
{
    while (*a || *b) {
        int va = 0, vb = 0;
        while (*a >= '0' && *a <= '9') { va = va * 10 + (*a - '0'); a++; }
        while (*b >= '0' && *b <= '9') { vb = vb * 10 + (*b - '0'); b++; }
        if (va != vb) return va < vb ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
        if (!*a && !*b) break;
    }
    return 0;
}

/* Public update channel: the GitHub Releases API of the repository.
 * A local file /update.url (or /maj.url) still overrides it so tests and a
 * private mirror can point at another version.txt. */
#define UPD_PUBLIC_API_URL "https://api.github.com/repos/cameleonnbss/windclone/releases?per_page=10"
#define UPD_PUBLIC_FALLBACK_URL "https://github.com/cameleonnbss/windclone/releases.atom"
#define UPD_PUBLIC_REPO_URL "https://github.com/cameleonnbss/windclone/releases/download"

static void upd_read_url(char *out, int cap, char *source, int src_cap)
{
    set_copy(out, UPD_PUBLIC_API_URL, cap);
    set_copy(source, "github", src_cap);
    int64_t fd = vfs_open("/update.url");
    if (fd < 0) fd = vfs_open("/maj.url");
    if (fd < 0) return;
    char buf[200];
    int have = 0;
    while (have < 199) {
        int64_t got = vfs_read(fd, buf + have, 199 - have);
        if (got <= 0) break;
        have += (int)got;
    }
    buf[have] = '\0';
    vfs_close(fd);
    int i = 0;
    while (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n' || buf[i] == '\r') i++;
    char tmp[192];
    int n = 0;
    while (buf[i] && buf[i] != '\n' && buf[i] != '\r' && buf[i] != ' ' && n + 1 < (int)sizeof tmp)
        tmp[n++] = buf[i++];
    tmp[n] = '\0';
    if (n == 0) return;
    set_copy(out, tmp, cap);
    set_copy(source, "server", src_cap);
}

static const char *upd_find(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return NULL;
    for (int i = 0; hay[i]; i++) {
        int k = 0;
        while (needle[k] && hay[i + k] == needle[k]) k++;
        if (!needle[k]) return hay + i;
    }
    return NULL;
}

/* Parse every `tag_name` field in the GitHub releases-list JSON response
 * (draft, prerelease or stable) and keep the highest version. The API order
 * is not trusted: comparing tags guarantees an older release is never chosen
 * over a newer one, and a prerelease newer than the installed version counts. */
static int upd_extract_github_tag(const char *buf, char *out, int cap)
{
    int blen = 0;
    while (buf[blen]) blen++;
    if (rust_json_release_tag(buf, blen, out, cap) == 1)
        return 1;
    const char *scan = buf;
    char best[32];
    int found = 0;
    best[0] = '\0';
    while (scan && *scan) {
        const char *p = upd_find(scan, "\"tag_name\"");
        if (!p) break;
        scan = p + 10;
        while (*scan && *scan != ':' && *scan != '"' && *scan != '}' && *scan != ',') scan++;
        if (*scan != ':') continue;
        scan++;
        while (*scan == ' ' || *scan == '\t' || *scan == '\r' || *scan == '\n') scan++;
        if (*scan != '"') continue;
        scan++;
        const char *q = scan;
        while (*q && *q != '"' && *q != '\n' && *q != '\r') q++;
        if (*q != '"') continue;
        const char *v = scan;
        if (*v == 'v' || *v == 'V') v++;
        char ver[32];
        int n = 0, digits = 0;
        while (v < q && ((*v >= '0' && *v <= '9') || *v == '.')) {
            if (*v >= '0' && *v <= '9') digits++;
            if (n + 1 < (int)sizeof ver) ver[n++] = *v;
            v++;
        }
        ver[n] = '\0';
        scan = q + 1;
        if (n == 0 || digits == 0) continue;
        if (!found || upd_ver_cmp(ver, best) > 0) {
            int k = 0;
            while (ver[k] != '\0' && k < (int)sizeof best - 1) { best[k] = ver[k]; k++; }
            best[k] = '\0';
            found = 1;
        }
    }
    if (!found) {
        /* GitHub's Atom feed is not subject to the unauthenticated API rate
         * limit; its entries link to /releases/tag/vX.Y.Z. */
        const char *tag = "/releases/tag/v";
        int taglen = 0;
        while (tag[taglen]) taglen++;
        scan = buf;
        while (scan && *scan) {
            const char *p = upd_find(scan, tag);
            if (!p) break;
            const char *v = p + taglen;
            char ver[32];
            int n = 0, digits = 0;
            while ((*v >= '0' && *v <= '9') || *v == '.') {
                if (*v >= '0' && *v <= '9') digits++;
                if (n + 1 < (int)sizeof ver) ver[n++] = *v;
                v++;
            }
            ver[n] = '\0';
            scan = p + taglen;
            if (n == 0 || digits == 0) continue;
            if (!found || upd_ver_cmp(ver, best) > 0) {
                int k = 0;
                while (ver[k] != '\0' && k < (int)sizeof best - 1) { best[k] = ver[k]; k++; }
                best[k] = '\0';
                found = 1;
            }
        }
    }
    if (!found) return 0;
    int k = 0;
    while (best[k] != '\0' && k < cap - 1) { out[k] = best[k]; k++; }
    out[k] = '\0';
    return 1;
}

static void settings_update_fail(const char *why, int code)
{
    set_copy(upd_result, "Réseau indisponible : vérification impossible", (int)sizeof upd_result);
    if (upd_last[0] == '\0') upd_stamp_now(upd_last, (int)sizeof upd_last);
    upd_pending = 0;
    settings_save();
    serial_write("settings: update online failed network=unreachable code=");
    serial_write_dec((uint64_t)(code < 0 ? 0 : code));
    serial_write(" detail=");
    serial_write(why ? why : "reseau");
    serial_write("\n");
    serial_write("settings: update last=");
    serial_write(upd_last);
    serial_write(" result=");
    serial_write(upd_result);
    serial_write("\n");
    upd_hist_add(upd_last, upd_result);
    klog("settings: update check failed");
    desktop_request_paint();
}

/* Package URL: for the public GitHub channel it is the release asset of the
 * announced tag (update.wcup); for a mirror it is sibling to version.txt.
 * append_sha picks the detached checksum file instead of the package. */
static void upd_build_pkg_url(const char *ver_url, const char *remote, int github,
                              int append_sha, char *out, int cap)
{
    int n = 0;
    if (github) {
        const char *pre = UPD_PUBLIC_REPO_URL "/v";
        while (pre[n] && n < cap - 1) { out[n] = pre[n]; n++; }
        for (int i = 0; remote[i] && n < cap - 1; i++) out[n++] = remote[i];
        const char *suf = append_sha ? "/update.wcup.sha256" : "/update.wcup";
        for (int i = 0; suf[i] && n < cap - 1; i++) out[n++] = suf[i];
        out[n] = '\0';
        return;
    }
    int last = -1;
    for (int i = 0; ver_url && ver_url[i]; i++)
        if (ver_url[i] == '/') last = i;
    if (last >= 0) {
        for (int i = 0; i <= last && n < cap - 1; i++) out[n++] = ver_url[i];
    }
    const char *name = append_sha ? "update.wcup.sha256" : "update.wcup";
    for (int i = 0; name[i] && n < cap - 1; i++) out[n++] = name[i];
    out[n] = '\0';
}

static void upd_stage_result(int sha_checked, const char *pver)
{
    /* Persist the verified package in the store; update_boot applies it on
     * the next boot. A fresh ISO has no empty /update directory in the
     * initrd, so create it before staging the package. */
    if (!vfs_exists("/update")) vfs_mkdir("/update");
    int64_t sf = vfs_open_flags("/update/staged.pkg", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    int wrote = 0;
    if (sf >= 0) {
        if (upd_pkg_have > 0 && vfs_write(sf, upd_pkg_buf, (uint64_t)upd_pkg_have) == upd_pkg_have)
            wrote = 1;
        vfs_close(sf);
    }
    if (!wrote) {
        vfs_remove("/update/staged.pkg");
        set_copy(upd_result, "Impossible d'enregistrer la mise à jour", (int)sizeof upd_result);
        serial_write("settings: update download failed stage=1\n");
        desktop_request_paint();
        return;
    }
    int sidx = tmpfs_lookup("update/staged.pkg");
    if (sidx >= 0) tmpfs_set_owner(sidx, "");
    disk_save();
    upd_staged = 1;
    upd_available = 0;
    char msg[160];
    int ml = 0;
    const char *pre = tr("Mise à jour téléchargée et vérifiée - prête pour redémarrage ");
    for (int i = 0; pre[i] && ml < (int)sizeof msg - 2; i++) msg[ml++] = pre[i];
    for (int i = 0; pver[i] && ml < (int)sizeof msg - 1; i++) msg[ml++] = pver[i];
    msg[ml] = '\0';
    set_copy(upd_result, msg, (int)sizeof upd_result);
    upd_pct = 100;
    serial_write("settings: update progress pct=100\n");
    serial_write("settings: update download ok version=");
    serial_write(pver);
    serial_write(" verified=1 sha256=ok");
    serial_write(sha_checked ? " source=checksum-file" : " source=package-header");
    serial_write(" staged=1 path=/update/staged.pkg\n");
    serial_write("settings: update staged for reboot\n");
    desktop_notify_update(pver, 1);
    desktop_request_paint();
}

static void settings_update_download_start(void)
{
    if (upd_dl_pending) return;
    if (upd_staged) {
        set_copy(upd_result, "Mise à jour déjà prête : redémarrer pour mettre à jour", (int)sizeof upd_result);
        serial_write("settings: update already staged\n");
        return;
    }
    if (!upd_available || !upd_remote[0]) {
        set_copy(upd_result, "Vérifiez d'abord les mises à jour", (int)sizeof upd_result);
        serial_write("settings: update download refused no update available\n");
        return;
    }
    int github = upd_source[0] == 'g';
    upd_build_pkg_url(upd_ver_url, upd_remote, github, 0, upd_pkg_url, (int)sizeof upd_pkg_url);
    upd_build_pkg_url(upd_ver_url, upd_remote, github, 1, upd_sha_url, (int)sizeof upd_sha_url);
    vfs_remove("/net/updpkg");
    vfs_remove("/net/updsha");
    set_copy(upd_result, "Téléchargement de la mise à jour...", (int)sizeof upd_result);
    upd_pct = 0;
    serial_write("settings: update progress pct=0\n");
    serial_write("settings: update download start ");
    serial_write(upd_pkg_url);
    serial_write(" source=");
    serial_write(upd_source[0] ? upd_source : "server");
    serial_write("\n");
    if (!net_start_fetch(upd_pkg_url, "net/updpkg")) {
        set_copy(upd_result, "Réseau indisponible : téléchargement impossible", (int)sizeof upd_result);
        serial_write("settings: update download failed network=unreachable\n");
        desktop_request_paint();
        return;
    }
    upd_dl_pending = 1;
    upd_dl_stage = 1;
    desktop_request_paint();
}

static int upd_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void settings_update_download_poll(void)
{
    if (!upd_dl_pending) return;
    if (net_fetch_busy()) {
        if (upd_dl_stage == 1) {
            int got = http_progress_bytes();
            int tot = http_progress_total();
            int pct = tot > 0 ? (got * 100) / tot : 0;
            if (pct < 0) pct = 0;
            if (pct > 99) pct = 99;
            if (pct != upd_pct) {
                upd_pct = pct;
                serial_write("settings: update progress pct=");
                serial_write_dec((uint64_t)pct);
                serial_write("\n");
                desktop_request_paint();
            }
        }
        return;
    }
    upd_dl_pending = 0;
    int code = http_last_code();
    if (upd_dl_stage == 1) {
        if (code < 200 || code >= 400) {
            set_copy(upd_result, "Réseau indisponible : téléchargement impossible", (int)sizeof upd_result);
            serial_write("settings: update download failed network=unreachable code=");
            serial_write_dec((uint64_t)(code < 0 ? 0 : code));
            serial_write("\n");
            desktop_request_paint();
            return;
        }
        int64_t fd = vfs_open("/net/updpkg");
        if (fd < 0) {
            set_copy(upd_result, "Paquet de mise à jour introuvable", (int)sizeof upd_result);
            serial_write("settings: update download failed empty\n");
            desktop_request_paint();
            return;
        }
        int have = 0;
        while (have < (int)sizeof upd_pkg_buf) {
            int64_t got = vfs_read(fd, upd_pkg_buf + have, (uint64_t)(sizeof upd_pkg_buf - have));
            if (got <= 0) break;
            have += (int)got;
        }
        vfs_close(fd);
        upd_pkg_have = have;
        char pver[32];
        int poff = 0, plen = 0;
        int r = update_verify_package(upd_pkg_buf, have, pver, (int)sizeof pver, &poff, &plen);
        if (r != UPDATE_VERIFY_OK) {
            set_copy(upd_result, r == UPDATE_VERIFY_HASH ? "Échec de vérification : empreinte incorrecte"
                                                         : "Paquet de mise à jour invalide", (int)sizeof upd_result);
            serial_write(r == UPDATE_VERIFY_HASH ? "settings: update verify failed sha256 mismatch source=package-header\n"
                                                 : "settings: update verify failed invalid package\n");
            serial_write("settings: update download failed verify=1\n");
            desktop_request_paint();
            return;
        }
        if (upd_remote[0] && strcmp(pver, upd_remote) != 0) {
            set_copy(upd_result, "Paquet incohérent : version différente", (int)sizeof upd_result);
            serial_write("settings: update verify failed version mismatch\n");
            desktop_request_paint();
            return;
        }
        if (upd_ver_cmp(pver, wc_version()) <= 0) {
            set_copy(upd_result, "Paquet déjà installé (aucune mise à jour)", (int)sizeof upd_result);
            serial_write("settings: update download failed not newer\n");
            desktop_request_paint();
            return;
        }
        /* Second step: check the published SHA-256 of the whole package. */
        vfs_remove("/net/updsha");
        serial_write("settings: update checksum fetch ");
        serial_write(upd_sha_url);
        serial_write("\n");
        if (!net_start_fetch(upd_sha_url, "net/updsha")) {
            upd_stage_result(0, pver);
            return;
        }
        upd_dl_pending = 1;
        upd_dl_stage = 2;
        desktop_request_paint();
        return;
    }

    /* Stage 2: detached checksum file. A missing file (404) falls back to
     * the package's own header hash, already verified above. */
    char pver[32];
    int poff = 0, plen = 0;
    update_verify_package(upd_pkg_buf, upd_pkg_have, pver, (int)sizeof pver, &poff, &plen);
    if (code == 404) {
        serial_write("settings: update sha256 skipped absent\n");
        upd_stage_result(0, pver);
        return;
    }
    if (code < 200 || code >= 400) {
        set_copy(upd_result, "Réseau indisponible : vérification impossible", (int)sizeof upd_result);
        serial_write("settings: update verify failed checksum network=unreachable code=");
        serial_write_dec((uint64_t)(code < 0 ? 0 : code));
        serial_write("\n");
        desktop_request_paint();
        return;
    }
    char sbuf[160];
    int shave = 0;
    int64_t sfd = vfs_open("/net/updsha");
    if (sfd >= 0) {
        while (shave < (int)sizeof sbuf - 1) {
            int64_t got = vfs_read(sfd, sbuf + shave, (uint64_t)(sizeof sbuf - 1 - shave));
            if (got <= 0) break;
            shave += (int)got;
        }
        vfs_close(sfd);
    }
    sbuf[shave] = '\0';
    int expect[32];
    int hex = 0;
    for (int i = 0; sbuf[i] && hex < 64; i++) {
        int v = upd_hexval(sbuf[i]);
        if (v < 0) {
            if (hex == 0) continue;          /* skip spaces / leading text */
            break;
        }
        if (hex < 64) {
            if ((hex & 1) == 0) expect[hex / 2] = v << 4;
            else expect[hex / 2] |= v;
        }
        hex++;
    }
    if (hex != 64) {
        set_copy(upd_result, "Échec de vérification : empreinte incorrecte", (int)sizeof upd_result);
        serial_write("settings: update verify failed malformed checksum file\n");
        serial_write("settings: update download failed verify=1\n");
        desktop_request_paint();
        return;
    }
    uint8_t digest[32];
    sha256_hash(upd_pkg_buf, (size_t)upd_pkg_have, digest);
    int same = 1;
    for (int i = 0; i < 32; i++)
        if (digest[i] != (uint8_t)expect[i]) { same = 0; break; }
    if (!same) {
        set_copy(upd_result, "Échec de vérification : empreinte incorrecte", (int)sizeof upd_result);
        serial_write("settings: update verify failed sha256 mismatch source=checksum-file\n");
        serial_write("settings: update download failed verify=1\n");
        desktop_request_paint();
        return;
    }
    upd_stage_result(1, pver);
}

static void settings_update_poll(void)
{
    if (!upd_pending) return;
    if (net_fetch_busy()) return;
    int code = http_last_code();
    if (code >= 200 && code < 400) {
        static char buf[65536];
        buf[0] = '\0';
        int64_t fd = vfs_open("/net/updver");
        if (fd >= 0) {
            int have = 0;
            while (have < (int)sizeof buf - 1) {
                int64_t got = vfs_read(fd, buf + have, (uint64_t)(sizeof buf - 1 - have));
                if (got <= 0) break;
                have += (int)got;
            }
            buf[have] = '\0';
            vfs_close(fd);
        }
        char remote[32];
        int github = upd_source[0] == 'g';
        int parsed;
        if (github || upd_find(buf, "\"tag_name\""))
            parsed = upd_extract_github_tag(buf, remote, (int)sizeof remote);
        else
            parsed = upd_extract_ver(buf, remote, (int)sizeof remote);
        if (!parsed) {
            if (github && code >= 200 && code < 300 && upd_retries < 5) {
                upd_retries++;
                serial_write("settings: update online retry ");
                serial_write_dec((uint64_t)upd_retries);
                serial_write("\n");
                vfs_remove("/net/updver");
                if (net_start_fetch(upd_ver_url, "net/updver"))
                    return;
            }
            settings_update_fail(github ? tr("reponse API releases illisible")
                                        : tr("fichier de version illisible"), code);
            return;
        }
        serial_write("settings: update channel=");
        serial_write(github ? "github" : "server");
        serial_write(" remote=");
        serial_write(remote);
        serial_write("\n");
        upd_stamp_now(upd_last, (int)sizeof upd_last);
        upd_pending = 0;
        int cmp = upd_ver_cmp(remote, wc_version());
        if (cmp > 0) {
            set_copy(upd_result, "Mise à jour disponible : ", (int)sizeof upd_result);
            int l = 26;
            for (int i = 0; remote[i] && l + 1 < (int)sizeof upd_result; i++) upd_result[l++] = remote[i];
            upd_result[l] = '\0';
            set_copy(upd_remote, remote, (int)sizeof upd_remote);
            upd_available = 1;
            serial_write("settings: update online ok installed=");
            serial_write(wc_version());
            serial_write(" remote=");
            serial_write(remote);
            serial_write(" available=1 source=");
            serial_write(upd_source[0] ? upd_source : "server");
            serial_write("\n");
            desktop_notify_update(remote, 0);
        } else if (cmp == 0) {
            set_copy(upd_result, "À jour", (int)sizeof upd_result);
            upd_available = 0;
            serial_write("settings: update online ok installed=");
            serial_write(wc_version());
            serial_write(" remote=");
            serial_write(remote);
            serial_write(" up_to_date=1 source=");
            serial_write(upd_source[0] ? upd_source : "server");
            serial_write("\n");
        } else {
            set_copy(upd_result, "Version en ligne plus ancienne : ", (int)sizeof upd_result);
            int l = 33;
            for (int i = 0; remote[i] && l + 1 < (int)sizeof upd_result; i++) upd_result[l++] = remote[i];
            upd_result[l] = '\0';
            upd_available = 0;
            serial_write("settings: update online ok installed=");
            serial_write(wc_version());
            serial_write(" remote=");
            serial_write(remote);
            serial_write(" newer_installed=1 source=");
            serial_write(upd_source[0] ? upd_source : "server");
            serial_write("\n");
        }
        {
            char js[384]; int jn = 0;
            const char *kpre = "{\"installed\":";
            for (int i = 0; kpre[i] && jn < 380; i++) js[jn++] = kpre[i];
            int en = rust_json_escape(wc_version(), (int)strlen(wc_version()), js + jn, (int)sizeof js - jn);
            if (en > 0) jn += en;
            const char *rpre = ",\"remote\":";
            for (int i = 0; rpre[i] && jn < 380; i++) js[jn++] = rpre[i];
            en = rust_json_escape(remote, (int)strlen(remote), js + jn, (int)sizeof js - jn);
            if (en > 0) jn += en;
            const char *spre = ",\"source\":";
            for (int i = 0; spre[i] && jn < 380; i++) js[jn++] = spre[i];
            en = rust_json_escape(upd_source, (int)strlen(upd_source), js + jn, (int)sizeof js - jn);
            if (en > 0) jn += en;
            const char *tpre = ",\"result\":";
            for (int i = 0; tpre[i] && jn < 380; i++) js[jn++] = tpre[i];
            en = rust_json_escape(upd_result, (int)strlen(upd_result), js + jn, (int)sizeof js - jn);
            if (en > 0) jn += en;
            if (jn < 379) js[jn++] = '}';
            state_save("/tmp/update-status.json", js, jn);
        }
        settings_save();
        serial_write("settings: update last=");
        serial_write(upd_last);
        serial_write(" result=");
        serial_write(upd_result);
        serial_write("\n");
        upd_hist_add(upd_last, upd_result);
        klog("settings: update check done");
        desktop_request_paint();
        return;
    }
    if (code == 403 && upd_source[0] == 'g' && !upd_fallback) {
        upd_fallback = 1;
        serial_write("settings: update online api 403 - fallback releases.atom\n");
        vfs_remove("/net/updver");
        if (net_start_fetch(UPD_PUBLIC_FALLBACK_URL, "net/updver"))
            return;
    }
    settings_update_fail(http_last_error(), code);
}

static void settings_update_start(void)
{
    if (upd_pending) return;
    char url[192];
    upd_read_url(url, (int)sizeof url, upd_source, (int)sizeof upd_source);
    set_copy(upd_ver_url, url, (int)sizeof upd_ver_url);
    upd_retries = 0;
    upd_fallback = 0;
    vfs_remove("/net/updver");
    set_copy(upd_result, "Vérification en cours...", (int)sizeof upd_result);
    serial_write("settings: update online start ");
    serial_write(url);
    serial_write("\n");
    klog("settings: update search started");
    if (!net_start_fetch(url, "net/updver")) {
        settings_update_fail(tr("reseau non pret"), 0);
        return;
    }
    upd_pending = 1;
    desktop_request_paint();
}

void settings_tick(void)
{
    settings_update_poll();
    settings_update_download_poll();
}

static const char *upd_result_show(void)
{
    static char buf[160];
    const char *s = upd_result[0] ? upd_result : tr("Aucune vérification effectuée");
    {
        const char *av = "Mise à jour disponible : ";
        int al = 0; while (av[al]) al++;
        int k = 0; while (k < al && s[k] == av[k]) k++;
        if (k == al && strcmp(s + al, wc_version()) == 0)
            return tr("À jour");
    }
    static const char *const prefixes[] = {
        "Réseau indisponible : vérification impossible",
        "Impossible d'enregistrer la mise à jour",
        "Mise à jour téléchargée et vérifiée - prête pour redémarrage ",
        "Mise à jour déjà prête : redémarrer pour mettre à jour",
        "Vérifiez d'abord les mises à jour",
        "Téléchargement de la mise à jour...",
        "Réseau indisponible : téléchargement impossible",
        "Paquet de mise à jour introuvable",
        "Échec de vérification : empreinte incorrecte",
        "Paquet de mise à jour invalide",
        "Paquet incohérent : version différente",
        "Paquet déjà installé (aucune mise à jour)",
        "Mise à jour disponible : ",
        "À jour",
        "Version en ligne plus ancienne : ",
        "Vérification en cours...",
        "fichier de version illisible",
        "reponse API releases illisible",
        "reseau non pret",
    };
    for (int i = 0; i < (int)(sizeof prefixes / sizeof prefixes[0]); i++) {
        int l = 0;
        while (prefixes[i][l]) l++;
        int k = 0;
        while (k < l && s[k] == prefixes[i][k]) k++;
        if (k == l) {
            const char *t = tr(prefixes[i]);
            int n = 0;
            while (t[n] && n < 158) { buf[n] = t[n]; n++; }
            const char *rest = s + l;
            while (*rest && n < 158) buf[n++] = *rest++;
            buf[n] = '\0';
            return buf;
        }
    }
    return tr(s);
}

static void page_update(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    settings_update_poll();
    settings_update_download_poll();
    static int page_logged;
    if (!page_logged) {
        page_logged = 1;
        serial_write("settings: update page installed=");
        serial_write(wc_version());
        serial_write(" build=");
        serial_write(__DATE__);
        serial_write(" ");
        serial_write(__TIME__);
        serial_write("\n");
    }
    heading(x, y, tr("Mise à jour Windows"), tr("Version installee et recherche de la derniere version en ligne"));
    card(x, y + 64, w, 176);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_UPDATE, 48), 48, x + 22, y + 84);
    gfx_text_ui_bold(x + 86, y + 84, "WindClone", C_INK_S);
    char vline[80]; int vn = 0;
    const char *vpre = tr("Version installee : ");
    for (int i = 0; vpre[i] && vn < 75; i++) vline[vn++] = vpre[i];
    const char *ver = wc_version();
    for (int i = 0; ver[i] && vn < 78; i++) vline[vn++] = ver[i];
    vline[vn] = '\0';
    gfx_text_ui(x + 86, y + 106, vline, C_INK_S);
    char bline[96]; int bn = 0;
    const char *bpre = tr("Date de build : ");
    for (int i = 0; bpre[i] && bn < 60; i++) bline[bn++] = bpre[i];
    const char *bd = __DATE__ " " __TIME__;
    for (int i = 0; bd[i] && bn < 94; i++) bline[bn++] = bd[i];
    bline[bn] = '\0';
    gfx_text_ui(x + 86, y + 128, bline, C_MUTED_S);
    char lastline[80];
    int ln = 0;
    const char *pre = tr("Dernière vérification : ");
    for (int i = 0; pre[i]; i++) lastline[ln++] = pre[i];
    const char *lv = tr(upd_last[0] ? upd_last : "jamais");
    for (int i = 0; lv[i] && ln < 78; i++) lastline[ln++] = lv[i];
    lastline[ln] = '\0';
    gfx_text_ui(x + 86, y + 150, lastline, C_MUTED_S);
    gfx_text_ui_bold(x + 22, y + 194, tr("État :"), C_INK_S);
    gfx_text_ui_ellipsis(x + 90, y + 194, upd_result_show(), w - 112,
                         upd_result[0] ? C_INK_S : C_MUTED_S);
    if (upd_dl_pending || upd_staged) {
        int pct = upd_staged ? 100 : upd_pct;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        char pb[12]; int pn = 0;
        if (pct >= 100) { pb[pn++] = '1'; pb[pn++] = '0'; pb[pn++] = '0'; }
        else { if (pct >= 10) pb[pn++] = (char)('0' + pct / 10); pb[pn++] = (char)('0' + pct % 10); }
        pb[pn++] = ' '; pb[pn++] = '%'; pb[pn++] = '\0';
        gfx_text_ui(x + w - gfx_text_ui_width(pb), y + 194, pb, C_ACCENT_S);
        gfx_round_rect(x, y + 222, w, 8, 4, C_BORDER_S);
        if (pct > 0) gfx_round_rect(x, y + 222, w * pct / 100, 8, 4, C_ACCENT_S);
    }
    gfx_round_rect(x, y + 244, 270, 36, 5, C_ACCENT_S);
    const char *btn = tr("Rechercher des mises à jour");
    gfx_text_ui(x + (270 - gfx_text_ui_width(btn)) / 2, y + 253, btn, C_WHITE_S);
    /* The package download is a real command of this page again: the
     * updater still verifies the header hash and the detached SHA-256, but
     * without this button the only way to stage an update was gone. */
    int can_dl = (upd_available && !upd_staged) || upd_dl_pending;
    int dx = x + 282;
    gfx_round_rect(dx, y + 244, 300, 36, 5, can_dl ? C_ACCENT_S : C_BORDER_S);
    const char *dl_label = upd_staged ? tr("Redémarrer pour mettre à jour") :
                           upd_dl_pending ? tr("Téléchargement en cours...") :
                           tr("Télécharger la mise à jour");
    gfx_text_ui(dx + (300 - gfx_text_ui_width(dl_label)) / 2, y + 253,
                dl_label, (can_dl || upd_staged) ? C_WHITE_S : C_MUTED_S);
    gfx_text_ui(x, y + 300, tr("Vérifie la dernière version en ligne (GitHub ou serveur configuré)."), C_MUTED_S);
    gfx_text_ui(x, y + 324, upd_staged ? tr("La mise à jour vérifiée s'installe au redémarrage.") :
                                          tr("Téléchargez la mise à jour, puis redémarrez pour l'installer."), C_MUTED_S);
    /* Historique des recherches de mises a jour (journal persistant). */
    gfx_text_ui_bold(x, y + 364, tr("Historique des mises à jour"), C_INK_S);
    int hn = upd_hist_n > 4 ? 4 : upd_hist_n;
    if (hn == 0) {
        gfx_text_ui(x, y + 390, tr("Aucune recherche enregistrée."), C_MUTED_S);
    } else {
        for (int i = 0; i < hn; i++)
            gfx_text_ui_ellipsis(x, y + 390 + i * 24, upd_hist[i], w, C_MUTED_S);
    }
}

static void sec_uiappend(char *buf, int *p, const char *s, int cap)
{
    for (int i = 0; s && s[i] && *p < cap - 1; i++) buf[(*p)++] = s[i];
    buf[*p] = '\0';
}

static void page_security(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    sec_ensure_def();
    heading(x, y, tr("Securite"), tr("Antivirus, protection en temps reel et analyse rapide"));

    /* Carte 1 : etat reel de l'antivirus et protection en temps reel. */
    card(x, y + 64, w, 112);
    gfx_text_ui_bold(x + 18, y + 80, tr("Antivirus WindClone"), C_INK_S);
    char line[192]; int p = 0;
    sec_uiappend(line, &p, tr("Base de signatures : a jour (version "), 192);
    char num[16]; int ni = 0; int v = SEC_DEF_VERSION;
    { char rv[16]; int ri = 0; while (v > 0) { rv[ri++] = (char)('0' + v % 10); v /= 10; } while (ri > 0) num[ni++] = rv[--ri]; if (ni == 0) num[ni++] = '0'; }
    num[ni] = '\0';
    sec_uiappend(line, &p, num, 192);
    sec_uiappend(line, &p, tr(", date "), 192);
    sec_uiappend(line, &p, sec_def_date[0] ? sec_def_date : tr("inconnue"), 192);
    sec_uiappend(line, &p, ")", 192);
    gfx_text_ui(x + 18, y + 104, line, C_MUTED_S);
    p = 0;
    sec_uiappend(line, &p, tr("Protection en temps reel : "), 192);
    sec_uiappend(line, &p, sec_rt ? tr("Activee") : tr("Desactivee"), 192);
    gfx_text_ui(x + 18, y + 130, line, sec_rt ? C_INK_S : C_MUTED_S);
    int tx = x + w - 190, ty = y + 84, tw = 172, th = 34;
    int thot = mx >= tx && mx < tx + tw && my >= ty && my < ty + th;
    gfx_round_rect(tx, ty, tw, th, 6, sec_rt ? (thot ? C_ACCENT_S : C_ACCENT_S) : (thot ? C_HOVER_S : C_CARD_S));
    const char *tlab = sec_rt ? tr("Desactiver") : tr("Activer");
    gfx_text_ui_bold(tx + (tw - gfx_text_ui_width(tlab)) / 2, ty + 10, tlab,
                     sec_rt ? C_WHITE_S : C_INK_S);

    /* Carte 2 : derniere analyse reelle. */
    card(x, y + 184, w, 120);
    gfx_text_ui_bold(x + 18, y + 200, tr("Derniere analyse"), C_INK_S);
    gfx_text_ui(x + 18, y + 224, sec_last[0] ? tr(sec_last) : tr("Aucune analyse"), C_INK_S);
    p = 0;
    sec_uiappend(line, &p, tr("Fichiers analyses : "), 192);
    v = sec_files; ni = 0;
    if (v == 0) num[ni++] = '0';
    else { char rv[16]; int ri = 0; while (v > 0) { rv[ri++] = (char)('0' + v % 10); v /= 10; } while (ri > 0) num[ni++] = rv[--ri]; }
    num[ni] = '\0';
    sec_uiappend(line, &p, num, 192);
    sec_uiappend(line, &p, tr("  Menaces : "), 192);
    v = sec_threats; ni = 0;
    if (v == 0) num[ni++] = '0';
    else { char rv[16]; int ri = 0; while (v > 0) { rv[ri++] = (char)('0' + v % 10); v /= 10; } while (ri > 0) num[ni++] = rv[--ri]; }
    num[ni] = '\0';
    sec_uiappend(line, &p, num, 192);
    gfx_text_ui(x + 18, y + 248, line, sec_threats ? C_INK_S : C_MUTED_S);
    gfx_text_ui(x + 18, y + 272, sec_last[0] ? tr("Analyse precedente conservee apres redemarrage.") : tr("Lancez une analyse rapide pour verifier les fichiers."), C_MUTED_S);

    /* Boutons : analyse rapide de tous les dossiers utilisateur ou d'un dossier. */
    int by = y + 316;
    gfx_round_rect(x, by, 210, 36, 5, C_ACCENT_S);
    gfx_text_ui(x + (210 - gfx_text_ui_width(tr("Analyse rapide"))) / 2, by + 9, tr("Analyse rapide"), C_WHITE_S);
    const char *bl2 = tr("Analyser Bureau");
    int b2x = x + 220;
    int h2 = mx >= b2x && mx < b2x + 150 && my >= by && my < by + 36;
    gfx_round_rect(b2x, by, 150, 36, 5, h2 ? C_HOVER_S : C_CARD_S);
    gfx_text_ui_bold(b2x + (150 - gfx_text_ui_width(bl2)) / 2, by + 10, bl2, C_INK_S);
    const char *bl3 = tr("Analyser Images");
    int b3x = x + 380;
    int h3 = mx >= b3x && mx < b3x + 150 && my >= by && my < by + 36;
    gfx_round_rect(b3x, by, 150, 36, 5, h3 ? C_HOVER_S : C_CARD_S);
    gfx_text_ui_bold(b3x + (150 - gfx_text_ui_width(bl3)) / 2, by + 10, bl3, C_INK_S);

    /* Carte 3 : historique des detections, conserve sur disque. */
    card(x, y + 368, w, 190);
    gfx_text_ui_bold(x + 18, y + 384, tr("Historique des detections"), C_INK_S);
    if (sec_hist_n == 0) {
        gfx_text_ui(x + 18, y + 410, tr("Aucune detection"), C_MUTED_S);
    } else {
        for (int i = 0; i < sec_hist_n && i < 6; i++) {
            char row[96]; int rn = 0;
            for (int k = 0; sec_hist[i][k] && rn < 84; k++) row[rn++] = sec_hist[i][k];
            row[rn] = '\0';
            gfx_text_ui(x + 18, y + 410 + i * 22, row, i == 0 ? C_INK_S : C_MUTED_S);
        }
    }
}

static const char *bt_dev_name(int i)
{
    static const char *const names[5] = {
        "Souris sans fil", "Clavier Bluetooth", "Casque WH-1000",
        "Manette WindPad", "Imprimante Bureau"
    };
    return names[i];
}

static int bt_dev_paired(int i) { return (bt_paired_mask >> i) & 1; }

static void bt_devices_log(void)
{
    int on = settings_bt();
    int paired = 0, connected = 0;
    for (int i = 0; i < 5; i++) if (bt_dev_paired(i)) paired++;
    if (on) {
        if (bt_dev_paired(0)) connected++;
        if (bt_dev_paired(1)) connected++;
    }
    serial_write("settings: bluetooth state on=");
    serial_write(on ? "1" : "0");
    serial_write(" devices=5 paired=");
    serial_write_dec((uint64_t)paired);
    serial_write(" connected=");
    serial_write_dec((uint64_t)connected);
    serial_write("\n");
    for (int i = 0; i < 5; i++) {
        serial_write("settings: bluetooth device ");
        serial_write(bt_dev_name(i));
        serial_write(" status=");
        if (!bt_dev_paired(i)) serial_write("disponible\n");
        else if (!on) serial_write("deconnecte\n");
        else if (i < 2) serial_write("connecte\n");
        else serial_write("associe\n");
    }
    klog("settings: bluetooth devices on=%d paired=%d connected=%d", on, paired, connected);
}

static void bt_pair_dev(int i)
{
    if (i < 0 || i >= 5) return;
    if (!settings_bt()) {
        serial_write("settings: bluetooth pair refused off ");
        serial_write(bt_dev_name(i));
        serial_write("\n");
        return;
    }
    if (!bt_dev_paired(i)) {
        bt_paired_mask |= (1 << i);
        settings_save();
        serial_write("settings: bluetooth paired ");
        serial_write(bt_dev_name(i));
        serial_write("\n");
        klog("settings: bluetooth paired %s", bt_dev_name(i));
    }
    bt_devices_log();
}

static void bt_remove_dev(int i)
{
    if (i < 0 || i >= 5) return;
    if (bt_dev_paired(i)) {
        bt_paired_mask &= ~(1 << i);
        settings_save();
        serial_write("settings: bluetooth removed ");
        serial_write(bt_dev_name(i));
        serial_write("\n");
        klog("settings: bluetooth removed %s", bt_dev_name(i));
    }
    bt_devices_log();
}

static void page_bluetooth(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    int on = settings_bt();
    int paired = 0;
    for (int i = 0; i < 5; i++) if (bt_dev_paired(i)) paired++;
    heading(x, y, tr("bluetooth_et_appareils"), tr("appareils_associes_et_actifs"));
    card(x, y + 64, w, 72);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_BLUETOOTH, 32), 32, x + 20, y + 84);
    gfx_text_ui_bold(x + 68, y + 80, tr("Bluetooth"), C_INK_S);
    char sub[64]; int sn = 0;
    const char *pre = on ? tr("Actif - ") : tr("Desactive");
    while (*pre && sn < 50) sub[sn++] = *pre++;
    if (on) {
        char num[12]; int nn = 0; int v = paired;
        if (v == 0) num[nn++] = '0';
        while (v > 0) { num[nn++] = (char)('0' + v % 10); v /= 10; }
        while (nn > 0 && sn < 52) sub[sn++] = num[--nn];
        const char *suf = tr(" appareils associes");
        while (*suf && sn < 62) sub[sn++] = *suf++;
    }
    sub[sn] = '\0';
    gfx_text_ui(x + 68, y + 102, sub, C_MUTED_S);
    int sx = x + w - 64, sy = y + 88;
    gfx_round_rect(sx, sy, 44, 24, 12, on ? C_ACCENT_S : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_round_rect(sx + (on ? 22 : 2), sy + 2, 20, 20, 10, C_WHITE_S);

    gfx_text_ui_bold(x, y + 152, tr("Appareils"), C_INK_S);
    card(x, y + 176, w, 260);
    for (int i = 0; i < 5; i++) {
        int ry = y + 186 + i * 48;
        if (i > 0) gfx_fill(x + 16, ry - 2, w - 32, 1, C_BORDER_S);
        static const enum wc_icon dev_ic[5] = {
            WC_ICON_BLUETOOTH, WC_ICON_PERSONALIZATION, WC_ICON_TRAY_VOLUME,
            WC_ICON_WINCRAFT_APP, WC_ICON_DOCUMENTS
        };
        enum wc_icon ic = dev_ic[i];
        gfx_blit_argb(wc_icon_pixels(ic, 24), 24, x + 20, ry + 10);
        gfx_text_ui_bold(x + 58, ry + 7, bt_dev_name(i), C_INK_S);
        int pr = bt_dev_paired(i);
        const char *st = !pr ? tr("disponible") : (!on ? tr("deconnecte") : (i < 2 ? tr("connecte") : tr("associe")));
        gfx_text_ui(x + 58, ry + 25, st, C_MUTED_S);
        if (on && pr && i < 2)
            gfx_text_ui(x + w - 190, ry + 15, i == 0 ? "82 %" : "64 %", C_MUTED_S);
        int bw = 92, bx = x + w - bw - 12, by = ry + 11;
        int bhot = mx >= bx && mx < bx + bw && my >= by && my < by + 24;
        gfx_round_rect(bx, by, bw, 24, 4, bhot ? C_HOVER_S : C_CARD_S);
        gfx_frame(bx, by, bw, 24, pr ? C_BORDER_S : C_ACCENT_S);
        const char *bl = pr ? tr("Retirer") : tr("Associer");
        gfx_text_ui(bx + (bw - gfx_text_ui_width(bl)) / 2, by + 6, bl,
                    pr ? C_INK_S : C_ACCENT_S);
    }
    gfx_text_ui(x, y + 456, on ? tr("Les appareils associes se connectent automatiquement.")
                               : tr("Activez le Bluetooth pour associer un appareil."), C_MUTED_S);
}

static void settings_lockmsg_commit(void)
{
    if (!lockmsg_editing) return;
    lockmsg_buf[lockmsg_len] = '\0';
    settings_set_lock_msg(lockmsg_buf);
    lockmsg_editing = 0;
    lockmsg_fresh = 0;
}

static void settings_lockmsg_start(void)
{
    lockmsg_editing = 1;
    lockmsg_fresh = 1;
    int l = 0;
    const char *cur = settings_lock_msg();
    while (cur[l] && l < 63) { lockmsg_buf[l] = cur[l]; l++; }
    lockmsg_buf[l] = '\0';
    lockmsg_len = l;
    serial_write("settings: lock message edit\n");
}

static const int lock_min_opts[4] = { 0, 1, 5, 10 };

static void page_lock(int x, int y, int w, int h, int mx, int my)
{
    (void)h; (void)mx; (void)my;
    heading(x, y, tr("ecran_de_verrouillage"), tr("message_d_accueil_et_verrouillage_automatique"));
    card(x, y + 64, w, 152);
    gfx_text_ui_bold(x + 18, y + 80, tr("Message d'accueil"), C_INK_S);
    gfx_round_rect(x + 18, y + 100, w - 36, 28, 4, C_FIELD_S);
    gfx_round_rect(x + 18, y + 100, w - 36, 28, 4, lockmsg_editing ? C_ACCENT_S : C_BORDER_S);
    const char *shown = lockmsg_editing ? lockmsg_buf : settings_lock_msg();
    gfx_text_ui(x + 26, y + 107, shown, C_INK_S);
    if (lockmsg_editing)
        gfx_fill(x + 26 + gfx_text_ui_width(shown), y + 105, 1, 18, C_INK_S);
    gfx_round_rect(x + 18, y + 140, 140, 28, 4, C_ACCENT_S);
    const char *bl = lockmsg_editing ? tr("Enregistrer") : tr("Modifier le message");
    gfx_text_ui(x + 18 + (140 - gfx_text_ui_width(bl)) / 2, y + 148, bl, C_WHITE_S);
    gfx_text_ui(x + 172, y + 148, lockmsg_editing ? tr("Entree pour valider, Echap pour annuler.")
                                                   : tr("Affiche sur l'ecran de verrouillage."), C_MUTED_S);

    card(x, y + 232, w, 172);
    gfx_text_ui_bold(x + 18, y + 248, tr("Verrouillage automatique apres inactivite"), C_INK_S);
    gfx_text_ui(x + 18, y + 270, tr("Un mot de passe ou un code a 4 chiffres est obligatoire pour deverrouiller."), C_MUTED_S);
    for (int i = 0; i < 4; i++) {
        int bx = x + 18 + i * 106, by = y + 298;
        int sel = settings_lock_min() == lock_min_opts[i];
        gfx_round_rect(bx, by, 100, 30, 5, sel ? C_ACCENT_S : C_CARD_S);
        if (!sel) gfx_round_rect(bx, by, 100, 30, 5, C_BORDER_S);
        const char *lbl = lock_min_opts[i] == 0 ? tr("Jamais") :
                          (lock_min_opts[i] == 1 ? tr("1 minute") :
                          (lock_min_opts[i] == 5 ? tr("5 minutes") : tr("10 minutes")));
        gfx_text_ui(bx + (100 - gfx_text_ui_width(lbl)) / 2, by + 8, lbl, sel ? C_WHITE_S : C_INK_S);
    }
    int m = settings_lock_min();
    if (m == 0) gfx_text_ui(x + 18, y + 342, tr("Verrouillage automatique : desactive"), C_MUTED_S);
    else {
        char sb[64]; int sn = 0;
        const char *pre = tr("Verrouillage automatique : ");
        while (pre[sn]) { sb[sn] = pre[sn]; sn++; }
        if (m >= 10) sb[sn++] = '1';
        if (m >= 10) sb[sn++] = '0';
        else sb[sn++] = (char)('0' + m);
        const char *suf = " min";
        for (int k = 0; suf[k]; k++) sb[sn++] = suf[k];
        sb[sn] = '\0';
        gfx_text_ui(x + 18, y + 342, sb, C_MUTED_S);
    }
    gfx_round_rect(x + 18, y + 372, 190, 30, 5, C_ACCENT_S);
    gfx_text_ui(x + 18 + (190 - gfx_text_ui_width(tr("Verrouiller maintenant"))) / 2, y + 380,
                tr("Verrouiller maintenant"), C_WHITE_S);
}

static int settings_reset_erase(void)
{
    int removed = 0;
    for (int pass = 0; pass < 64; pass++) {
        unsigned n = tmpfs_count();
        int progress = 0;
        for (unsigned i = 0; i < n; i++) {
            struct wc_dirent de;
            if (vfs_dirent(i, &de) != 0) continue;
            char path[96];
            int pn = 0;
            path[pn++] = '/';
            for (int k = 0; de.name[k] && pn < 94; k++) path[pn++] = de.name[k];
            path[pn] = '\0';
            int r = (de.flags & WC_ENTRY_DIR) ? (int)vfs_remove_tree(path) : (int)vfs_remove(path);
            if (r == 0) { removed++; progress++; }
        }
        if (progress == 0) break;
    }
    /* Make sure /settings.ini cannot survive in the store. */
    if (vfs_remove("/settings.ini") == 0) removed++;
    if (fat_volume_count() > 0) {
        fat_delete(0, "/settings.ini");
        fat_delete(0, "/privacy_cookies_off");
    }
    disk_save();
    return removed;
}

static void page_reset(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    heading(x, y, "Réinitialiser", "Effacer les réglages et les fichiers utilisateur");
    card(x, y + 64, w, 136);
    gfx_text_ui_bold(x + 20, y + 82, "Réinitialiser ce PC", C_INK_S);
    gfx_text_ui(x + 20, y + 112, "Tous les réglages, applications par défaut et fichiers", C_MUTED_S);
    gfx_text_ui(x + 20, y + 134, "utilisateur seront effacés. La machine redémarre ensuite", C_MUTED_S);
    gfx_text_ui(x + 20, y + 156, "sur une session propre.", C_MUTED_S);
    int bx = x, by = y + 220, bw = 300, bh = 40;
    int hot = mx >= bx && mx < bx + bw && my >= by && my < by + bh;
    gfx_round_rect(bx, by, bw, bh, 6, hot ? gfx_rgb(0xB0, 0x20, 0x20) : gfx_rgb(0xC4, 0x2B, 0x1C));
    gfx_text_ui_bold(bx + (bw - gfx_text_ui_width("Réinitialiser ce PC")) / 2, by + 12,
                     "Réinitialiser ce PC", C_WHITE_S);
    gfx_text_ui(x, y + 280, "Les fichiers du système et les applications ne sont pas touchés.", C_MUTED_S);
}

void settings_draw(int x, int y, int w, int h)
{
    int mx = mouse_x();
    int my = mouse_y();

    gfx_blend_rect(x, y, w, h, C_BG_S, 80);
    draw_rail(x, y, w, h, mx, my);

    int cx = x + SIDE_W + 28;
    int cw = w - SIDE_W - 56;
    if (page == 0) page_system(cx, y + 24, cw, h, mx, my);
    else if (page == 1) page_personalisation(cx, y + 24, cw, h, mx, my);
    else if (page == 2) page_network(cx, y + 24, cw, h, mx, my);
    else if (page == 3) page_accounts(cx, y + 24, cw, h, mx, my);
    else if (page == 4) page_apps(cx, y + 24, cw, h);
    else if (page == 5) page_about(cx, y + 24, cw, h);
    else if (page == 6) page_display(cx, y + 24, cw, h, mx, my);
    else if (page == 7) page_time_language(cx, y + 24, cw, h, mx, my);
    else if (page == 8) page_sound(cx, y + 24, cw, h, mx, my);
    else if (page == 9) page_default_apps(cx, y + 24, cw, h, mx, my);
    else if (page == 10) page_access(cx, y + 24, cw, h, mx, my);
    else if (page == 11) page_privacy(cx, y + 24, cw, h, mx, my);
    else if (page == 12) page_security(cx, y + 24, cw, h, mx, my);
    else if (page == 13) page_update(cx, y + 24, cw, h, mx, my);
    else if (page == 14) page_notifications(cx, y + 24, cw, h, mx, my);
    else if (page == 15) page_storage(cx, y + 24, cw, h);
    else if (page == 16) page_power(cx, y + 24, cw, h, mx, my);
    else if (page == 17) page_datetime(cx, y + 24, cw, h, mx, my);
    else if (page == 18) page_bluetooth(cx, y + 24, cw, h, mx, my);
    else if (page == 19) page_lock(cx, y + 24, cw, h, mx, my);
    else page_reset(cx, y + 24, cw, h, mx, my);

    if (uninstall_confirm && page == 4) {
        int mw = 380, mh = 160;
        int mx0 = cx + (cw - mw) / 2;
        int my0 = y + 24 + 190;
        gfx_blend_rect(cx, y + 24, cw, h - 24, gfx_rgb(0, 0, 0), 90);
        gfx_round_rect(mx0, my0, mw, mh, 8, C_CARD_S);
        gfx_round_rect(mx0, my0, mw, mh, 8, C_BORDER_S);
        gfx_text_ui_bold(mx0 + 20, my0 + 18, tr("Desinstaller cette application ?"), C_INK_S);
        gfx_text_ui_ellipsis(mx0 + 20, my0 + 48, uninstall_name, mw - 40, C_INK_S);
        gfx_text_ui(mx0 + 20, my0 + 70, tr("L'application et ses fichiers seront supprimes."), C_MUTED_S);
        int by = my0 + mh - 48;
        int hov = mx >= mx0 + 24 && mx < mx0 + 24 + 130 && my >= by && my < by + 30;
        gfx_round_rect(mx0 + 24, by, 130, 30, 5, hov ? C_HOVER_S : C_CARD_S);
        gfx_round_rect(mx0 + 24, by, 130, 30, 5, C_BORDER_S);
        const char *cl = tr("Annuler");
        gfx_text_ui(mx0 + 24 + (130 - gfx_text_ui_width(cl)) / 2, by + 8, cl, C_INK_S);
        int bx2 = mx0 + mw - 24 - 150;
        int hov2 = mx >= bx2 && mx < bx2 + 150 && my >= by && my < by + 30;
        gfx_round_rect(bx2, by, 150, 30, 5, C_ACCENT_S);
        const char *ul = tr("desinstaller");
        gfx_text_ui(bx2 + (150 - gfx_text_ui_width(ul)) / 2, by + 8, ul, C_WHITE_S);
        (void)hov2;
    }
}

int settings_click(int x, int y, int w, int h, int mx, int my)
{
    (void)h;
    int cx0 = x + SIDE_W + 28;
    int cw0 = w - SIDE_W - 56;
    if (uninstall_confirm) {
        int mw = 380, mh = 160;
        int mx0 = cx0 + (cw0 - mw) / 2;
        int my0 = y + 24 + 190;
        int by = my0 + mh - 48;
        int bx2 = mx0 + mw - 24 - 150;
        if (mx >= bx2 && mx < bx2 + 150 && my >= by && my < by + 30) {
            char nm[32]; int l = 0;
            while (uninstall_name[l] && l < 31) { nm[l] = uninstall_name[l]; l++; }
            nm[l] = '\0';
            serial_write("settings: uninstall confirmed ");
            serial_write(nm); serial_write("\n");
            int r = settings_app_uninstall(nm);
            if (r == 1) {
                serial_write("settings: app uninstalled ");
                serial_write(nm); serial_write("\n");
                serial_write("settings: uninstalled ");
                serial_write(nm); serial_write("\n");
                klog("settings: app uninstalled %s", nm);
            } else if (r < 0) {
                serial_write("settings: app system ");
                serial_write(nm); serial_write(" non desinstallable\n");
            }
            uninstall_confirm = 0;
            uninstall_name[0] = '\0';
            apps_build();
            return 1;
        }
        serial_write("settings: uninstall cancelled ");
        serial_write(uninstall_name); serial_write("\n");
        uninstall_confirm = 0;
        uninstall_name[0] = '\0';
        return 1;
    }
    if (mx >= x && mx < x + SIDE_W && my >= y) {
        /* Search field focus and result list clicks. */
        if (mx >= x + 8 && mx < x + SIDE_W - 8 && my >= y + 4 && my < y + 32) {
            search_focus = 1;
            serial_write("settings: search focus\n");
            return 1;
        }
        if (search_focus && search_len > 0) {
            int ids[SEARCH_MAX]; int tot = 0;
            int n = search_fill(search_buf, ids, SEARCH_MAX, &tot);
            if (my >= y + 34) {
                int rows = n > 0 ? n : 1;
                int phh = rows * 32 + 8 + (tot > n ? 22 : 0);
                if (my < y + 34 + phh) {
                    if (n > 0 && my >= y + 38) {
                        int idx = (my - (y + 38)) / 32;
                        if (idx >= 0 && idx < n) {
                            serial_write("settings: search open ");
                            serial_write(search_page_key(ids[idx]));
                            serial_write("\n");
                            settings_search_open(ids[idx]);
                        }
                    }
                    return 1;
                }
            }
        }
        search_focus = 0; search_len = 0; search_buf[0] = '\0';
        int pbx = x + SIDE_W - 44, pby = y + 37;
        if (mx >= pbx && mx < pbx + 28 && my >= pby && my < pby + 28) {
            page = 16;
            scroll = 0;
            uninstall_confirm = 0;
            klog("wm: settings page %d", 16);
            serial_write("settings: page power\n");
            return 1;
        }
        int sy = y + 72;
        if (my >= sy && my < sy + 36) {
            page = 15;
            scroll = 0;
            uninstall_confirm = 0;
            klog("wm: settings page %d", 15);
            serial_write("settings: page stockage\n");
            storage_log();
            return 1;
        }
        for (int i = 0; i < NAV_N; i++) {
            int ry = nav_y(y, i);
            if (my >= ry && my < ry + 36) {
                page = nav_page(i);
                scroll = 0;
                uninstall_confirm = 0;
                dev_editing = 0;
                lockmsg_editing = 0;
                dt_focus = 0;
                klog("wm: settings page %d", page);
                serial_write("settings: page ");
                serial_write(nav[i].key);
                serial_write("\n");
                if (i == 5) settings_log_about();
                if (i == 4) apps_log_list();
                settings_log_page_state(page);
                return 1;
            }
        }
        return 1;
    }

    search_focus = 0; search_len = 0; search_buf[0] = '\0';
    int cx = x + SIDE_W + 28;
    int cw = w - SIDE_W - 56;

    if (page == 0) {
        int py = y + 24;
        int cy = py + 296;
        /* Device name: click the name or its button to edit in place. */
        int rbx = cx + cw - 104, rby = py + 58;
        int name_hit = (mx >= cx + 82 && mx < cx + 300 && my >= py + 54 && my < py + 80);
        if ((mx >= rbx && mx < rbx + 80 && my >= rby && my < rby + 24) || name_hit) {
            if (dev_editing) {
                settings_device_commit();
            } else {
                dev_editing = 1; dev_fresh = 1; dev_len = 0;
                for (int i = 0; setting_device[i] && i < 31; i++) {
                    dev_buf[i] = setting_device[i]; dev_len++;
                }
                dev_buf[dev_len] = '\0';
                serial_write("settings: device edit\n");
            }
            return 1;
        }
        static const int tdelta[4] = { -3600, 3600, -300, 300 };
        for (int i = 0; i < 4; i++) {
            int bx = cx + 220 + i * 68;
            if (mx >= bx && mx < bx + 62 && my >= cy + 16 && my < cy + 40) {
                rtc_adjust_time(tdelta[i]);
                setting_offset = rtc_get_offset();
                settings_save();
                serial_write("settings: time adjusted\n");
                return 1;
            }
        }
        int halfw = cw / 2;
        int vx = cx + 70, vw = halfw - 70 - 46;
        if (vw < 40) vw = 40;
        if (mx >= vx && mx < vx + vw && my >= cy + 50 && my < cy + 72) {
            int v = (mx - vx) * 100 / vw;
            settings_set_volume(v);
            serial_write("settings: volume set\n");
            return 1;
        }
        int bsx = cx + halfw + 84, bsw = cw - halfw - 130;
        if (bsw < 40) bsw = 40;
        if (mx >= bsx && mx < bsx + bsw && my >= cy + 50 && my < cy + 72) {
            int v = (mx - bsx) * 100 / bsw;
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            settings_set_brightness(v);
            desktop_request_paint();
            klog("wm: brightness %d", v);
            serial_write("settings: brightness set\n");
            return 1;
        }
        int ly = cy + 108;
        for (int i = 0; i < 2; i++) {
            int bx = cx + i * 100;
            if (mx >= bx && mx < bx + 90 && my >= ly + 22 && my < ly + 46) {
                setting_lang = i;
                i18n_set_lang(i);
                desktop_lang_changed();
                settings_save();
                serial_write("settings: lang set\n");
                return 1;
            }
        }
        int ix = cx + 250;
        for (int i = 0; i < 3; i++) {
            int bx = ix + i * 96;
            if (mx >= bx && mx < bx + 88 && my >= ly + 22 && my < ly + 46) {
                desktop_set_icon_size(i);
                settings_save();
                serial_write("settings: icon size ");
                serial_write_dec((uint64_t)i);
                serial_write("\n");
                return 1;
            }
        }
        int my2 = py + 476;
        int rows[3] = { my2 + 24, my2 + 50, my2 + 76 };
        for (int i = 0; i < 3; i++) {
            if (mx >= cx && mx < cx + cw && my >= rows[i] && my < rows[i] + 24) {
                int on;
                if (i == 0) { setting_mt_snap = !setting_mt_snap; on = setting_mt_snap; }
                else if (i == 1) { setting_mt_alttab = !setting_mt_alttab; on = setting_mt_alttab; }
                else { setting_mt_vdesk = !setting_mt_vdesk; on = setting_mt_vdesk; }
                settings_save();
                serial_write("settings: multitask ");
                serial_write(i == 0 ? "snap_layouts " : (i == 1 ? "alt_tab " : "virtual_desktops "));
                serial_write_dec((uint64_t)on);
                serial_write("\n");
                return 1;
            }
        }
    }

    if (page == 4) {
        apps_build();
        int pages = (app_count + 25) / 26; if (pages < 1) pages = 1;
        if (app_page < 0) app_page = 0;
        if (app_page >= pages) app_page = pages - 1;
        int py = y + 24;
        if (mx >= cx && mx < cx + 96 && my >= py + 464 && my < py + 492) {
            if (app_page > 0) app_page--;
            serial_write("settings: app page "); serial_write_dec((uint64_t)app_page); serial_write("\n");
            return 1;
        }
        if (mx >= cx + cw - 96 && mx < cx + cw && my >= py + 464 && my < py + 492) {
            if (app_page + 1 < pages) app_page++;
            serial_write("settings: app page "); serial_write_dec((uint64_t)app_page); serial_write("\n");
            return 1;
        }
        int colw = (cw - 16) / 2;
        int start = app_page * 26;
        for (int pos = 0; pos < 26 && start + pos < app_count; pos++) {
            int col = pos / 13, row = pos % 13;
            int rx = cx + 12 + col * colw;
            int ry = py + 100 + row * 26;
            int aw = 108;
            int bx = rx + colw - 8 - aw;
            if (mx >= bx && mx < bx + aw && my >= ry + 1 && my < ry + 25) {
                const char *nm = app_names[start + pos];
                if (settings_app_is_system(nm)) {
                    serial_write("settings: app system "); serial_write(nm);
                    serial_write(" non desinstallable\n");
                    return 1;
                }
                int l = 0;
                while (nm[l] && l < 31) { uninstall_name[l] = nm[l]; l++; }
                uninstall_name[l] = '\0';
                uninstall_confirm = 1;
                serial_write("settings: uninstall requested "); serial_write(nm); serial_write("\n");
                serial_write("settings: uninstall confirm "); serial_write(nm); serial_write("\n");
                return 1;
            }
            if (mx >= rx && mx < rx + colw - 4 && my >= ry && my < ry + 26) {
                const char *nm = app_names[start + pos];
                serial_write("settings: app launch "); serial_write(nm); serial_write("\n");
                desktop_launch_app(nm);
                return 1;
            }
        }
        return 1;
    }

    if (page == 8) {
        int py = y + 24;
        int vx = cx + 20, vw = cw - 40 - 72; if (vw < 60) vw = 60;
        if (mx >= vx && mx < vx + vw && my >= py + 112 && my < py + 146) {
            int v = (mx - vx) * 100 / vw;
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            settings_set_volume(v);
            serial_write("settings: sound volume "); serial_write_dec((uint64_t)v); serial_write("\n");
            return 1;
        }
        int bx = cx + cw - 52, by = py + 222;
        if (mx >= bx - 12 && mx < bx + 40 && my >= by - 12 && my < by + 40) {
            settings_set_sound(!setting_sound);
            return 1;
        }
        /* Volumes par application. */
        for (int i = 0; i < APP_VOL_N; i++) {
            int ry = py + 324 + i * 20;
            if (my >= ry && my < ry + 20) {
                int tx = cx + 158, tw = 220;
                if (mx >= tx && mx < tx + tw) {
                    int v = (mx - tx) * 100 / tw;
                    settings_set_app_volume(i, v);
                    return 1;
                }
                int mbx = cx + 470, pbx = cx + 494;
                if (mx >= mbx && mx < mbx + 20 && my >= ry + 1 && my < ry + 19) {
                    settings_set_app_volume(i, setting_app_vol[i] - 10);
                    return 1;
                }
                if (mx >= pbx && mx < pbx + 20 && my >= ry + 1 && my < ry + 19) {
                    settings_set_app_volume(i, setting_app_vol[i] + 10);
                    return 1;
                }
            }
        }
        /* Sortie audio. */
        for (int i = 0; i < 2; i++) {
            int oy = py + 454 + i * 24;
            if (mx >= cx + 14 && mx < cx + 254 && my >= oy && my < oy + 22) {
                setting_audio_out = i;
                settings_save();
                serial_write("settings: audio output ");
                serial_write(i == 0 ? "speakers\n" : "headphones\n");
                return 1;
            }
            if (mx >= cx + 274 && mx < cx + 514 && my >= oy && my < oy + 22) {
                setting_audio_in = i;
                settings_save();
                serial_write("settings: audio input ");
                serial_write(i == 0 ? "mic\n" : "line\n");
                return 1;
            }
        }
        /* Test, sons de demarrage et de notification. */
        int ty = py + 524;
        if (mx >= cx + 14 && mx < cx + 94 && my >= ty && my < ty + 26) {
            serial_write("settings: sound test 440 Hz 120 ms\n");
            if (audio_tone(440, 120) < 0)
                serial_write("audio: test tone unavailable (no card)\n");
            return 1;
        }
        if (mx >= cx + 104 && mx < cx + 264 && my >= ty && my < ty + 26) {
            setting_startup_sound = setting_startup_sound ? 0 : 1;
            audio_set_startup_enabled(setting_startup_sound);
            settings_save();
            serial_write("settings: startup sound ");
            serial_write_dec((uint64_t)setting_startup_sound);
            serial_write("\n");
            return 1;
        }
        if (mx >= cx + 272 && mx < cx + 442 && my >= ty && my < ty + 26) {
            setting_notif_sound = setting_notif_sound ? 0 : 1;
            audio_set_notify_enabled(setting_notif_sound);
            settings_save();
            serial_write("settings: notif sound ");
            serial_write_dec((uint64_t)setting_notif_sound);
            serial_write("\n");
            return 1;
        }
        return 1;
    }

    if (page == 9) {
        int py = y + 24;
        char exts[8][16];
        int n = default_apps_exts(exts, 8);
        for (int r = 0; r < n; r++) {
            int ry = py + 70 + r * 48;
            for (int a = 0; a < 4; a++) {
                int bx = cx + 104 + a * 104, by = ry + 7;
                if (mx >= bx && mx < bx + 98 && my >= by && my < by + 28) {
                    explorer_assoc_set(exts[r], a);
                    serial_write("settings: default app ");
                    serial_write(exts[r]);
                    serial_write(" ");
                    serial_write(explorer_assoc_key(a));
                    serial_write("\n");
                    klog("settings: default app %s %s", exts[r], explorer_assoc_key(a));
                    settings_save();
                    return 1;
                }
            }
        }
        int by = py + 70 + n * 48 + 10;
        if (mx >= cx && mx < cx + 170 && my >= by && my < by + 32) {
            explorer_assoc_reset();
            setting_app_txt = setting_app_png = setting_app_mp4 = 0;
            setting_app_md = setting_app_csv = setting_app_jpg = 0;
            setting_app_bmp = setting_app_pdf = setting_app_zip = setting_app_html = 0;
            settings_save();
            serial_write("settings: default apps reset\n");
            klog("settings: default apps reset");
            return 1;
        }
        return 1;
    }

    if (page == 10) {
        int py = y + 24;
        for (int i = 0; i < 3; i++) {
            int bx = cx + i * 124, by = py + 112;
            if (mx >= bx && mx < bx + 110 && my >= by && my < by + 34) {
                setting_text_scale = i;
                gfx_set_text_scale(100 + i * 25);
                desktop_request_paint();
                settings_save();
                serial_write("settings: text size ");
                serial_write_dec((uint64_t)(100 + i * 25));
                serial_write("\n");
                return 1;
            }
        }
        int by = py + 222;
        if (mx >= cx && mx < cx + 260 && my >= by && my < by + 36) {
            setting_contrast = !setting_contrast;
            gfx_set_contrast(setting_contrast);
            desktop_request_paint();
            settings_save();
            serial_write(setting_contrast ? "settings: contrast high\n"
                                          : "settings: contrast off\n");
            return 1;
        }
        return 1;
    }

    if (page == 11) {
        int py = y + 24;
        if (mx >= cx && mx < cx + cw && my >= py + 163 && my < py + 187) {
            setting_cookies = !setting_cookies;
            if (!setting_cookies) http_cookie_clear_all();
            settings_save();
            serial_write(setting_cookies ? "settings: cookies allowed\n"
                                         : "settings: cookies blocked\n");
            klog("settings: cookies %s", setting_cookies ? "allowed" : "blocked");
            return 1;
        }
        int bx = cx, by = py + 480;
        if (mx >= bx && mx < bx + 200 && my >= by && my < by + 32) {
            privacy_status[0] = '\0';
            http_cookie_clear_all();
            serial_write("settings: cookies cleared\n");
            klog("settings: cookies cleared");
            const char *st = tr("Cookies effaces");
            int i = 0; while (st[i] && i < 47) { privacy_status[i] = st[i]; i++; }
            privacy_status[i] = '\0';
            return 1;
        }
        return 1;
    }

    if (page == 12) {
        int bx = cx, by = y + 24 + 316;
        int tx = cx + cw - 190, ty = y + 24 + 84;
        if (mx >= tx && mx < tx + 172 && my >= ty && my < ty + 34) {
            sec_rt = !sec_rt;
            settings_save();
            serial_write(sec_rt ? "security: realtime on\n" : "security: realtime off\n");
            return 1;
        }
        if (mx >= bx && mx < bx + 210 && my >= by && my < by + 36) {
            security_scan();
            return 1;
        }
        if (mx >= bx + 220 && mx < bx + 220 + 150 && my >= by && my < by + 36) {
            security_scan_folder("Bureau/", "Bureau");
            return 1;
        }
        if (mx >= bx + 380 && mx < bx + 380 + 150 && my >= by && my < by + 36) {
            security_scan_folder("Images/", "Images");
            return 1;
        }
        return 1;
    }

    if (page == 18) {
        int cy = y + 24;
        for (int i = 0; i < 5; i++) {
            int ry = cy + 186 + i * 48;
            int bw = 92, bx = cx + cw - bw - 12, by = ry + 11;
            if (mx >= bx && mx < bx + bw && my >= by && my < by + 24) {
                if (bt_dev_paired(i)) bt_remove_dev(i);
                else bt_pair_dev(i);
                return 1;
            }
        }
        if (mx >= cx && mx < cx + cw && my >= cy + 64 && my < cy + 136) {
            settings_set_bt(!settings_bt());
            bt_devices_log();
            return 1;
        }
        return 1;
    }

    if (page == 19) {
        int cy = y + 24;
        if (my >= cy + 100 && my < cy + 128 && mx >= cx + 18 && mx < cx + cw - 18) {
            if (lockmsg_editing) settings_lockmsg_commit();
            else settings_lockmsg_start();
            return 1;
        }
        if (my >= cy + 140 && my < cy + 168 && mx >= cx + 18 && mx < cx + 158) {
            if (lockmsg_editing) settings_lockmsg_commit();
            else settings_lockmsg_start();
            return 1;
        }
        for (int i = 0; i < 4; i++) {
            int bx = cx + 18 + i * 106, by = cy + 298;
            if (mx >= bx && mx < bx + 100 && my >= by && my < by + 30) {
                settings_set_lock_min(lock_min_opts[i]);
                return 1;
            }
        }
        if (mx >= cx + 18 && mx < cx + 208 && my >= cy + 372 && my < cy + 402) {
            serial_write("settings: lock now requested\n");
            klog("settings: lock now requested");
            desktop_lock_now();
            return 1;
        }
        return 1;
    }

    if (page == 20) {
        int by = y + 24 + 220;
        if (mx >= cx && mx < cx + 300 && my >= by && my < by + 40) {
            serial_write("settings: reset requested\n");
            klog("settings: reset requested");
            int removed = settings_reset_erase();
            serial_write("settings: reset erased ");
            serial_write_dec((uint64_t)removed);
            serial_write("\n");
            serial_write("settings: reset done\n");
            power_reboot();
            return 1;
        }
        return 1;
    }

    if (page == 13) {
        int bx = cx, by = y + 24 + 244;
        if (mx >= bx && mx < bx + 270 && my >= by && my < by + 36) {
            settings_update_start();
            return 1;
        }
        int dx = cx + 282;
        if (mx >= dx && mx < dx + 300 && my >= by && my < by + 36) {
            if (upd_staged || upd_dl_pending) {
                if (upd_staged) {
                    serial_write("settings: update apply requested\n");
                    serial_write("settings: update reboot requested\n");
                    klog("settings: update reboot for staged package");
                    power_reboot();
                }
            } else {
                settings_update_download_start();
            }
            return 1;
        }
        return 1;
    }

    if (page == 5) {
        int bx = cx, by = y + 24 + 380;
        if (mx >= bx && mx < bx + 180 && my >= by && my < by + 30) {
            settings_check_updates();
            return 1;
        }
    }

    if (page == 1) {
        int tw = (cw - 24) / 3;
        if (tw > 170) tw = 170;
        int th = tw * 9 / 16;
        for (int i = 0; i < 3; i++) {
            int tx = cx + i * (tw + 12);
            int ty = y + 24 + 90;
            if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) {
                setting_wall_image[0] = '\0';
                setting_wall = i + 1;
                desktop_wall_set(i + 1);
                settings_save();
                serial_write("settings: wallpaper ");
                serial_write_dec((uint64_t)(i + 1));
                serial_write("\n");
                return 1;
            }
        }
        wall_images_scan();
        int imgty = y + 24 + 410 + th;
        for (int i = 0; i < wall_img_n && i < WALL_IMG_MAX; i++) {
            int tx = cx + i * (116 + 10);
            if (mx >= tx && mx < tx + 116 && my >= imgty && my < imgty + 44) {
                int pi = 0;
                const char *pre = "/Images/";
                while (pre[pi] && pi < 95) { setting_wall_image[pi] = pre[pi]; pi++; }
                for (int k = 0; wall_imgs[i][k] && pi < 95; k++) setting_wall_image[pi++] = wall_imgs[i][k];
                setting_wall_image[pi] = '\0';
                desktop_wall_image_set(setting_wall_image);
                settings_save();
                serial_write("settings: wallpaper image ");
                serial_write(setting_wall_image);
                serial_write("\n");
                return 1;
            }
        }
        int ay = y + 24 + 90 + th + 40;
        for (int i = 0; i < 5; i++) {
            int ox = cx + 22 + i * 38, oy = ay + 36;
            int dx = mx - ox, dy = my - oy;
            if (dx * dx + dy * dy <= 144) {
                setting_accent = i;
                desktop_accent_set(i);
                settings_save();
                serial_write("settings: accent ");
                serial_write_dec((uint64_t)i);
                serial_write("\n");
                return 1;
            }
        }
        /* Desktop icon size buttons (32 / 44 / 56 px). */
        for (int i = 0; i < 3; i++) {
            int ibx = cx + 220 + i * 78;
            int iby = ay + 30;
            if (mx >= ibx && mx < ibx + 70 && my >= iby && my < iby + 28) {
                desktop_set_icon_size(i);
                settings_save();
                serial_write("settings: icon size ");
                serial_write_dec((uint64_t)i);
                serial_write("\n");
                return 1;
            }
        }
        int ey = ay + 80;
        if (mx >= cx + cw - 56 && mx <= cx + cw - 6 && my >= ey + 14 && my <= ey + 46) {
            setting_anim = ui_anim ? 0 : 1;
            desktop_set_anim(!ui_anim);
            settings_save();
            return 1;
        }
        {
            static const int bl_opts[5] = { 2, 4, 6, 8, 10 };
            for (int i = 0; i < 5; i++) {
                int bx = cx + 250 + i * 38, by = ey + 22;
                if (mx >= bx && mx < bx + 34 && my >= by && my < by + 26) {
                    if (setting_blur_scope == 0) {
                        setting_blur = bl_opts[i];
                        gfx_blur_set_radius(setting_blur);
                        settings_save();
                        serial_write("settings: blur radius ");
                        serial_write_dec((uint64_t)setting_blur);
                        serial_write(" gaussian\n");
                    } else {
                        if (setting_blur_scope == 1) setting_blur_terminal = bl_opts[i];
                        else if (setting_blur_scope == 2) setting_blur_explorer = bl_opts[i];
                        else setting_blur_settings = bl_opts[i];
                        settings_save();
                        serial_write("settings: blur radius ");
                        serial_write_dec((uint64_t)bl_opts[i]);
                        serial_write(" gaussian app=");
                        serial_write(blur_scope_keys[setting_blur_scope]);
                        serial_write("\n");
                    }
                    return 1;
                }
            }
        }
        int ty = ey + 60;
        {
            int sbx = cx + 334, sby = ty + 14, sbw = 136, sbh = 28;
            if (mx >= sbx && mx < sbx + sbw && my >= sby && my < sby + sbh) {
                setting_blur_scope = (setting_blur_scope + 1) & 3;
                serial_write("settings: blur scope ");
                serial_write(blur_scope_keys[setting_blur_scope]);
                serial_write("\n");
                return 1;
            }
        }
        for (int i = 0; i < 2; i++) {
            int bx = cx + 150 + i * 84, by = ty + 14;
            if (mx >= bx && mx < bx + 76 && my >= by && my < by + 28) {
                setting_theme = i;
                desktop_set_theme(setting_theme);
                settings_save();
                serial_write("settings: theme ");
                serial_write(setting_theme ? "dark\n" : "light\n");
                serial_write("settings: theme choice ");
                serial_write(setting_theme ? "sombre\n" : "clair\n");
                return 1;
            }
        }
        if (mx >= cx + cw - 56 && mx <= cx + cw - 6 && my >= ty + 14 && my <= ty + 46) {
            setting_theme = setting_theme ? 0 : 1;
            desktop_set_theme(setting_theme);
            settings_save();
            serial_write("settings: theme ");
            serial_write(setting_theme ? "dark\n" : "light\n");
            return 1;
        }
        int sy = ty + 60;
        if (mx >= cx + cw - 56 && mx <= cx + cw - 6 && my >= sy + 14 && my <= sy + 46) {
            setting_size = setting_size ? 0 : 1;
            desktop_set_ui_scale(setting_size);
            settings_save();
            serial_write("settings: size ");
            serial_write(setting_size ? "large\n" : "normal\n");
            return 1;
        }
        {
            static const int ss_opts[3] = { 1, 5, 10 };
            for (int i = 0; i < 3; i++) {
                int bx = cx + 310 + i * 58, by = sy + 14;
                if (mx >= bx && mx < bx + 54 && my >= by && my < by + 28) {
                    settings_set_ss_min(ss_opts[i]);
                    return 1;
                }
            }
        }
        /* Auto-hide taskbar toggle. */
        int agx = cx + cw - 52, agy = y + 24 + 4;
        if (mx >= agx && mx < agx + 44 && my >= agy && my < agy + 24) {
            setting_taskbar_auto = setting_taskbar_auto ? 0 : 1;
            desktop_taskbar_set_autohide(setting_taskbar_auto);
            settings_save();
            serial_write("settings: taskbar auto ");
            serial_write_dec((uint64_t)setting_taskbar_auto);
            serial_write("\n");
            return 1;
        }
    }

    if (page == 6) {
        for (int i = 0; i < 3; i++) {
            int bx = cx + 160 + i * 96, mby = y + 24 + 88;
            if (mx >= bx && mx < bx + 90 && my >= mby && my < mby + 22) {
                setting_mon2_res = i;
                gfx_apply_screens(setting_mon2_res, setting_mon2_pos, setting_mon_primary);
                desktop_request_paint();
                settings_save();
                serial_write("settings: screen resolution ");
                serial_write_dec((uint64_t)second_res_w_dummy[i]);
                serial_write("\n");
                return 1;
            }
        }
        for (int i = 0; i < 2; i++) {
            int bx = cx + 160 + i * 96, pby = y + 24 + 116;
            if (mx >= bx && mx < bx + 90 && my >= pby && my < pby + 22) {
                setting_mon2_pos = i;
                gfx_apply_screens(setting_mon2_res, setting_mon2_pos, setting_mon_primary);
                desktop_request_paint();
                settings_save();
                serial_write("settings: screen position ");
                serial_write(setting_mon2_pos ? "left\n" : "right\n");
                return 1;
            }
        }
        for (int i = 0; i < 2; i++) {
            int bx = cx + 160 + i * 96, pby = y + 24 + 144;
            if (mx >= bx && mx < bx + 90 && my >= pby && my < pby + 22) {
                setting_mon_primary = i;
                gfx_apply_screens(setting_mon2_res, setting_mon2_pos, setting_mon_primary);
                desktop_request_paint();
                settings_save();
                serial_write("settings: screen primary ");
                serial_write_dec((uint64_t)setting_mon_primary);
                serial_write("\n");
                return 1;
            }
        }
        int by = y + 24 + 256;
        for (int i = 0; i < 2; i++) {
            int bx = cx + i * 150;
            if (mx >= bx && mx < bx + 136 && my >= by && my < by + 32) {
                setting_size = i;
                desktop_set_ui_scale(i);
                settings_save();
                serial_write("settings: display density ");
                serial_write(i ? "large\n" : "normal\n");
                serial_write("settings: size ");
                serial_write(i ? "large\n" : "normal\n");
                return 1;
            }
        }
        for (int i = 0; i < 4; i++) {
            int bx = cx + (i % 2) * 248, rby = y + 24 + 396 + (i / 2) * 44;
            if (mx >= bx && mx < bx + 232 && my >= rby && my < rby + 34) {
                setting_res = i;
                settings_save();
                serial_write("settings: resolution ");
                serial_write_dec((uint64_t)display_res_w[i]);
                serial_write("x");
                serial_write_dec((uint64_t)display_res_h[i]);
                serial_write("\n");
                return 1;
            }
        }
        for (int i = 0; i < 3; i++) {
            int bx = cx + i * 150, sby = y + 24 + 544;
            if (mx >= bx && mx < bx + 136 && my >= sby && my < sby + 34) {
                setting_text_scale = i;
                gfx_set_text_scale(100 + i * 25);
                settings_save();
                serial_write("settings: text size ");
                serial_write_dec((uint64_t)(100 + i * 25));
                serial_write("\n");
                return 1;
            }
        }
        return 1;
    }

    if (page == 14) {
        int py = y + 24;
        int bx = cx + cw - 138, by = py + 82;
        if (mx >= bx && mx < bx + 120 && my >= by && my < by + 32) {
            setting_dnd_on = setting_dnd_on ? 0 : 1;
            settings_save();
            serial_write("settings: notif dnd ");
            serial_write(setting_dnd_on ? "on " : "off ");
            serial_write_dec((uint64_t)setting_dnd_start);
            serial_write("-");
            serial_write_dec((uint64_t)setting_dnd_end);
            serial_write("\n");
            return 1;
        }
        for (int i = 0; i < 5; i++) {
            int ry = py + 184 + i * 58;
            bx = cx + cw - 138; by = ry + 9;
            if (mx >= bx && mx < bx + 120 && my >= by && my < by + 32) {
                setting_notif_app[i] = setting_notif_app[i] ? 0 : 1;
                settings_save();
                serial_write("settings: notif app ");
                serial_write(notif_app_keys[i]);
                serial_write(setting_notif_app[i] ? " on\n" : " off\n");
                return 1;
            }
        }
        return 1;
    }

    if (page == 16) {
        static const int popts2[5] = { 1, 5, 10, 30, 0 };
        int pby = y + 24 + 112;
        for (int i = 0; i < 5; i++) {
            int bx = cx + i * 104;
            if (mx >= bx && mx < bx + 96 && my >= pby && my < pby + 32) {
                setting_screen_off = popts2[i];
                settings_save();
                serial_write("settings: screen off ");
                serial_write_dec((uint64_t)setting_screen_off);
                serial_write("\n");
                return 1;
            }
        }
        int lby = y + 24 + 242;
        for (int i = 0; i < 5; i++) {
            int bx = cx + i * 104;
            if (mx >= bx && mx < bx + 96 && my >= lby && my < lby + 32) {
                setting_sleep = popts2[i];
                settings_save();
                serial_write("settings: sleep ");
                serial_write_dec((uint64_t)setting_sleep);
                serial_write("\n");
                return 1;
            }
        }
        return 1;
    }

    if (page == 17) {
        int py = y + 24;
        if (mx >= cx && mx < cx + 150 && my >= py + 82 && my < py + 116) {
            dt_focus = 1; dt_fresh = 1; dt_time_buf[0] = '\0';
            serial_write("settings: editing datetime time\n");
            return 1;
        }
        if (mx >= cx + 166 && mx < cx + 346 && my >= py + 82 && my < py + 116) {
            dt_focus = 2; dt_fresh = 1; dt_date_buf[0] = '\0';
            serial_write("settings: editing datetime date\n");
            return 1;
        }
        if (mx >= cx + 360 && mx < cx + 500 && my >= py + 82 && my < py + 116) {
            settings_datetime_commit();
            return 1;
        }
        static const int qdelta[4] = { -3600, 3600, -86400, 86400 };
        for (int i = 0; i < 4; i++) {
            int qx = cx + i * 86, qy = py + 128;
            if (mx >= qx && mx < qx + 80 && my >= qy && my < qy + 28) {
                dt_focus = 0;
                dt_shift(qdelta[i]);
                return 1;
            }
        }
        int tzy = py + 232;
        for (int i = 0; i < TZ_COUNT; i++) {
            int bx = cx + (i % 2) * 268;
            int by = tzy + (i / 2) * 32;
            if (mx >= bx && mx < bx + 260 && my >= by && my < by + 28) {
                setting_tz = i;
                rtc_set_tz_offset((long)tz_offsets[i] * 60L);
                int active = rtc_apply_dst(setting_dst_auto);
                settings_save();
                serial_write("settings: timezone ");
                serial_write_dec((uint64_t)i);
                serial_write(" offset ");
                serial_write_dec((uint64_t)tz_offsets[i]);
                serial_write(" name=");
                serial_write(tz_names[i]);
                serial_write("\n");
                serial_write("settings: dst auto ");
                serial_write(setting_dst_auto ? "on" : "off");
                serial_write(" active="); serial_write_dec((uint64_t)active);
                serial_write(" offset="); serial_write_dec((uint64_t)rtc_get_dst_offset());
                serial_write("\n");
                desktop_request_paint();
                return 1;
            }
        }
        if (mx >= cx && mx < cx + 300 && my >= py + 410 && my < py + 444) {
            setting_dst_auto = setting_dst_auto ? 0 : 1;
            int active = rtc_apply_dst(setting_dst_auto);
            settings_save();
            serial_write("settings: dst auto ");
            serial_write(setting_dst_auto ? "on" : "off");
            serial_write(" active="); serial_write_dec((uint64_t)active);
            serial_write(" offset="); serial_write_dec((uint64_t)rtc_get_dst_offset());
            serial_write("\n");
            dt_log_now();
            desktop_request_paint();
            return 1;
        }
        return 1;
    }

    if (page == 7) {
        int tzy = y + 24 + 252;
        for (int i = 0; i < TZ_COUNT; i++) {
            int bx = cx + (i % 2) * 268;
            int by = tzy + (i / 2) * 32;
            if (mx >= bx && mx < bx + 260 && my >= by && my < by + 28) {
                setting_tz = i;
                rtc_set_tz_offset((long)tz_offsets[i] * 60L);
                settings_save();
                serial_write("settings: timezone ");
                serial_write_dec((uint64_t)i);
                serial_write(" offset ");
                serial_write_dec((uint64_t)tz_offsets[i]);
                serial_write(" name=");
                serial_write(tz_names[i]);
                serial_write("\n");
                desktop_request_paint();
                return 1;
            }
        }
        int fy = y + 24 + 78;
        for (int i = 0; i < 2; i++) {
            int bx = cx + i * 124;
            if (mx >= bx && mx < bx + 110 && my >= fy && my < fy + 30) {
                setting_time24 = (i == 0) ? 1 : 0;
                settings_save();
                serial_write("settings: time24 ");
                serial_write(setting_time24 ? "24\n" : "12\n");
                serial_write("settings: time format ");
                serial_write(setting_time24 ? "24\n" : "12\n");
                desktop_request_paint();
                return 1;
            }
        }
        int ly = y + 24 + 164;
        for (int i = 0; i < 2; i++) {
            int bx = cx + i * 132;
            if (mx >= bx && mx < bx + 120 && my >= ly && my < ly + 30) {
                setting_lang = i;
                i18n_set_lang(i);
                desktop_lang_changed();
                settings_save();
                serial_write("settings: language ");
                serial_write(i ? "en\n" : "fr\n");
                desktop_request_paint();
                return 1;
            }
        }
        int fdy = y + 24 + 434;
        for (int i = 0; i < 2; i++) {
            int bx = cx + i * 132;
            if (mx >= bx && mx < bx + 120 && my >= fdy && my < fdy + 30) {
                setting_first_day = i;
                settings_save();
                serial_write("settings: firstday ");
                serial_write(i ? "sun\n" : "mon\n");
                desktop_request_paint();
                return 1;
            }
        }
        int wy = y + 24 + 512;
        if (mx >= cx && mx < cx + 320 && my >= wy && my < wy + 32) {
            city_editing = 1;
            city_len = 0;
            const char *src = setting_weather_city;
            while (src[city_len] && city_len < (int)sizeof city_buf - 1) { city_buf[city_len] = src[city_len]; city_len++; }
            city_buf[city_len] = '\0';
            city_fresh = 1;
            serial_write("settings: editing weather city\n");
            return 1;
        }
    }

    if (page == 2) {
        int py = y + 24;
        /* Bascule de la carte reseau : le clic change l'etat reel. */
        int tbx = cx + 86, tby = py + 156;
        if (mx >= tbx && mx < tbx + 190 && my >= tby && my < tby + 30) {
            settings_toggle_net();
            net_test_status[0] = '\0';
            serial_write("settings: network toggle\n");
            return 1;
        }
        int fx = cx, fy = py + 262, fw = cw - 40, fh = 28;
        if (mx >= fx && mx < fx + fw && my >= fy && my < fy + fh) {
            dns_edit = 1;
            dns_len = 0;
            dns_buf[0] = '\0';
            net_test_status[0] = '\0';
            serial_write("settings: editing dns\n");
            return 1;
        }
        int ay = py + 304;
        if (mx >= cx && mx < cx + 170 && my >= ay && my < ay + 32) {
            if (dns_edit) settings_dns_commit();
            else {
                net_set_dns_manual(setting_net_dns);
                settings_save();
                serial_write("settings: dns manuel ");
                serial_write(setting_net_dns[0] ? setting_net_dns : "auto");
                serial_write("\n");
            }
            return 1;
        }
        if (mx >= cx + 182 && mx < cx + 382 && my >= ay && my < ay + 32) {
            settings_net_test();
            return 1;
        }
        if (mx >= cx + 394 && mx < cx + 544 && my >= ay && my < ay + 32) {
            settings_net_renew();
            return 1;
        }
        for (int i = 0; i < WIFI_N; i++) {
            int ry = py + 408 + i * 28;
            if (mx >= cx && mx < cx + cw && my >= ry && my < ry + 26) {
                wifi_sel = i;
                wifi_edit = 0;
                wifi_pw_len = 0;
                wifi_pw[0] = '\0';
                wifi_status_set(tr("Selectionne : "));
                int l = 0; while (wifi_status[l]) l++;
                set_copy(wifi_status + l, wifi_nets[i].ssid, (int)sizeof wifi_status - l);
                serial_write("settings: wifi select "); serial_write(wifi_nets[i].ssid); serial_write("\n");
                return 1;
            }
        }
        if (mx >= cx && mx < cx + 250 && my >= py + 500 && my < py + 528) {
            wifi_edit = 1;
            net_test_status[0] = '\0';
            serial_write("settings: editing wifi password\n");
            return 1;
        }
        if (mx >= cx + 262 && mx < cx + 394 && my >= py + 500 && my < py + 528) {
            if (dns_edit) settings_dns_commit();
            settings_wifi_commit();
            return 1;
        }
        return 1;
    }

    if (page == 3) {
        int py = y + 24;
        wall_images_scan();
        /* Options de connexion : saisie du PIN, Definition, Effacement. */
        if (mx >= cx + 300 && mx < cx + 364 && my >= py + 150 && my < py + 170) {
            pin_focus = 1;
            pin_len = 0; pin_buf[0] = '\0';
            name_editing = 0; disp_editing = 0; add_focus = 0; pw_focus = 0;
            pin_status[0] = '\0';
            serial_write("settings: editing pin\n");
            return 1;
        }
        if (mx >= cx + 368 && mx < cx + 434 && my >= py + 150 && my < py + 170) {
            name_editing = 0; disp_editing = 0; add_focus = 0; pw_focus = 0;
            settings_pin_submit();
            return 1;
        }
        if (mx >= cx + 438 && mx < cx + 504 && my >= py + 150 && my < py + 170) {
            pin_focus = 0;
            int had = desktop_account_has_pin();
            desktop_account_clear_pin();
            const char *msg = had ? tr("PIN supprime") : tr("Aucun PIN");
            int n = 0; while (msg[n] && n < 63) { pin_status[n] = msg[n]; n++; }
            pin_status[n] = '\0';
            serial_write("settings: pin status ");
            serial_write(msg);
            serial_write("\n");
            return 1;
        }
        /* Profile photo choices plus "Aucune". */
        int item_y = py + 212, item_w = 98, item_h = 50;
        for (int i = 0; i <= wall_img_n; i++) {
            int ix = cx + i * (item_w + 6);
            if (mx >= ix && mx < ix + item_w && my >= item_y && my < item_y + item_h) {
                if (i < wall_img_n) {
                    char ppath[96]; int pn = 0;
                    const char *pre = "/Images/";
                    while (*pre) ppath[pn++] = *pre++;
                    for (int k = 0; wall_imgs[i][k] && pn < 94; k++) ppath[pn++] = wall_imgs[i][k];
                    ppath[pn] = '\0';
                    set_copy(setting_account_photo, ppath, (int)sizeof setting_account_photo);
                } else {
                    setting_account_photo[0] = '\0';
                }
                settings_save();
                serial_write("settings: account photo ");
                serial_write(setting_account_photo[0] ? setting_account_photo : "none");
                serial_write("\n");
                return 1;
            }
        }
        /* Account type buttons. */
        for (int i = 0; i < 2; i++) {
            int bx = cx + 300 + i * 114, by = py + 102;
            if (mx >= bx && mx < bx + 110 && my >= by && my < by + 26) {
                setting_account_type = i;
                settings_save();
                serial_write("settings: account type ");
                serial_write(i ? "standard\n" : "administrateur\n");
                return 1;
            }
        }
        /* Password change fields and button (right column). */
        for (int i = 0; i < 3; i++) {
            int pfx2 = cx + 266, pfy2 = py + 416 + i * 30, pfw2 = 234, pfh2 = 24;
            if (mx >= pfx2 && mx < pfx2 + pfw2 && my >= pfy2 && my < pfy2 + pfh2) {
                pw_focus = i + 1;
                name_editing = 0; disp_editing = 0; add_focus = 0;
                pw_status[0] = '\0';
                serial_write(i == 0 ? "settings: editing password old\n" :
                             i == 1 ? "settings: editing password new\n" :
                                      "settings: editing password confirm\n");
                return 1;
            }
        }
        if (mx >= cx + 266 && mx < cx + 446 && my >= py + 506 && my < py + 532) {
            settings_pw_submit();
            return 1;
        }
        /* Add-account fields and button (coordinates kept stable). */
        int nfx = cx, nfy = py + 416, nfw = 254, nfh = 24;
        if (mx >= nfx && mx < nfx + nfw && my >= nfy && my < nfy + nfh) {
            add_focus = 1;
            name_editing = 0; disp_editing = 0; pw_focus = 0;
            add_status[0] = '\0';
            serial_write("settings: editing new account name\n");
            return 1;
        }
        int pfx = cx, pfy = py + 446;
        if (mx >= pfx && mx < pfx + nfw && my >= pfy && my < pfy + nfh) {
            add_focus = 2;
            name_editing = 0; disp_editing = 0; pw_focus = 0;
            add_status[0] = '\0';
            serial_write("settings: editing new account password\n");
            return 1;
        }
        int aby = py + 478;
        if (mx >= cx && mx < cx + 160 && my >= aby && my < aby + 28) {
            pw_focus = 0;
            settings_add_submit();
            return 1;
        }
        /* Display name field on the right. */
        int fx2 = cx + 266, fw2 = 254, fy = py + 290, fh = 26;
        if (mx >= fx2 && mx < fx2 + fw2 && my >= fy && my < fy + fh) {
            disp_editing = 1;
            name_editing = 0; add_focus = 0; pw_focus = 0;
            disp_len = 0;
            const char *src = settings_display_name();
            int i = 0;
            while (src[i] && i < 31) { disp_buf[i] = src[i]; i++; }
            disp_buf[i] = '\0';
            disp_len = i;
            disp_fresh = 1;
            serial_write("settings: editing display name\n");
            return 1;
        }
        /* Display name button on the right. */
        int b2y = py + 348;
        if (mx >= cx + 176 && mx < cx + 356 && my >= b2y && my < b2y + 30) {
            if (disp_editing) {
                if (disp_len > 0) {
                    int i = 0;
                    while (i < disp_len && i < 31) { setting_display_name[i] = disp_buf[i]; i++; }
                    setting_display_name[i] = '\0';
                } else {
                    setting_display_name[0] = '\0';
                }
                disp_editing = 0;
                settings_save();
                serial_write("settings: display name ");
                serial_write(settings_display_name());
                serial_write("\n");
            } else {
                disp_editing = 1;
                name_editing = 0;
                disp_len = 0;
                const char *src = settings_display_name();
                int i = 0;
                while (src[i] && i < 31) { disp_buf[i] = src[i]; i++; }
                disp_buf[i] = '\0';
                disp_len = i;
                disp_fresh = 1;
                serial_write("settings: editing display name\n");
            }
            return 1;
        }
        /* Account name field on the left. */
        int fx = cx, fw = 254;
        if (mx >= fx && mx < fx + fw && my >= fy && my < fy + fh) {
            name_editing = 1;
            disp_editing = 0; add_focus = 0; pw_focus = 0;
            name_len = 0;
            int i = 0;
            while (setting_name[i] && i < 31) { name_buf[i] = setting_name[i]; i++; }
            name_buf[i] = '\0';
            name_len = i;
            name_fresh = 1;
            serial_write("settings: editing account name\n");
            return 1;
        }
        int by = py + 348;
        if (mx >= cx && mx <= cx + 160 && my >= by && my <= by + 30) {
            if (name_editing) {
                if (name_len > 0) {
                    int i = 0;
                    while (i < name_len && i < 31) { setting_name[i] = name_buf[i]; i++; }
                    setting_name[i] = '\0';
                }
                name_editing = 0;
                settings_save();
                desktop_account_set_name(setting_name);
                serial_write("settings: account name ");
                serial_write(setting_name);
                serial_write("\n");
            } else {
                name_editing = 1;
                disp_editing = 0;
                name_len = 0;
                int i = 0;
                while (setting_name[i] && i < 31) { name_buf[i] = setting_name[i]; i++; }
                name_buf[i] = '\0';
                name_len = i;
                name_fresh = 1;
                serial_write("settings: editing account name\n");
            }
            return 1;
        }
    }

    return 1;
}

void settings_open_page(int p)
{
    search_focus = 0; search_len = 0; search_buf[0] = '\0';
    if (p < 0) p = 0;
    if (p > 20) p = 13;
    page = p;
    scroll = 0;
    uninstall_confirm = 0;
    dt_focus = 0;
    lockmsg_editing = 0;
    klog("wm: settings page %d", p);
    if (p < 15) {
        serial_write("settings: page ");
        serial_write(nav[p].key);
        serial_write("\n");
    } else if (p == 18) {
        serial_write("settings: page bluetooth_et_appareils\n");
    } else if (p == 19) {
        serial_write("settings: page ecran_de_verrouillage\n");
    } else if (p == 20) {
        serial_write("settings: page reinitialiser\n");
    }
    if (p == 5) settings_log_about();
    if (p == 4) apps_log_list();
    if (p == 15) storage_log();
    settings_log_page_state(p);
    if (p == 17) {
        serial_write("settings: page date_heure\n");
        serial_write("settings: datetime opened\n");
    }
}

/* Open the manual date/time page from the taskbar clock context menu. */
void settings_open_datetime(void)
{
    search_focus = 0; search_len = 0; search_buf[0] = '\0';
    page = 17;
    scroll = 0;
    uninstall_confirm = 0;
    dt_focus = 0;
    dt_fresh = 0;
    dt_time_buf[0] = '\0';
    dt_date_buf[0] = '\0';
    klog("wm: settings page 17");
    serial_write("settings: page date_heure\n");
    serial_write("settings: datetime opened\n");
}

const char *settings_account_name(void)
{
    if (setting_name[0] == '\0') return "user";
    return setting_name;
}

const char *settings_display_name(void)
{
    if (setting_display_name[0] != '\0') return setting_display_name;
    return settings_account_name();
}

int settings_account_type(void)
{
    return setting_account_type;
}

const char *settings_account_photo(void)
{
    return setting_account_photo;
}

const char *settings_weather_city(void)
{
    if (setting_weather_city[0] == '\0') return "Lille";
    return setting_weather_city;
}

int settings_weather_city_chosen(void)
{
    return setting_weather_city_chosen;
}

void settings_set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    setting_volume = v;
    desktop_volume_set(setting_sound ? v : 0);
    settings_save();
}

void settings_ensure_account_profile(const char *name)
{
    settings_ensure_profile(name);
}

void settings_set_name(const char *name)
{
    int i = 0;
    while (name[i] && i < 31) { setting_name[i] = name[i]; i++; }
    setting_name[i] = '\0';
    settings_ensure_profile(setting_name);
    settings_save();
    serial_write("settings: name set to ");
    serial_write(setting_name);
    serial_write("\n");
}

int settings_volume(void)
{
    return setting_volume;
}
int settings_sound(void) { return setting_sound; }
void settings_set_sound(int v)
{
    setting_sound = v ? 1 : 0;
    audio_set_ui_enabled(setting_sound);
    if (setting_sound) desktop_volume_set(setting_volume);
    else audio_set_volume(0);
    settings_save();
    if (setting_sound) serial_write("settings: sound unmuted\n");
    else serial_write("settings: sound muted\n");
}
int settings_app_volume(int idx)
{
    if (idx < 0 || idx >= APP_VOL_N) return 100;
    return setting_app_vol[idx];
}
void settings_set_app_volume(int idx, int v)
{
    if (idx < 0 || idx >= APP_VOL_N) return;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    setting_app_vol[idx] = v;
    audio_app_volume_set(app_vol_keys[idx], v);
    settings_save();
    serial_write("settings: app volume ");
    serial_write(app_vol_keys[idx]);
    serial_write(" ");
    serial_write_dec((uint64_t)v);
    serial_write("\n");
}
int settings_audio_output(void) { return setting_audio_out; }
int settings_audio_input(void) { return setting_audio_in; }
int settings_startup_sound(void) { return setting_startup_sound; }
int settings_notif_sound(void) { return setting_notif_sound; }
int  settings_ss_min(void) { return setting_ss_min; }
void settings_set_ss_min(int v)
{
    if (v != 1 && v != 5 && v != 10) v = 5;
    setting_ss_min = v;
    settings_save();
    serial_write("settings: screensaver delay ");
    serial_write_dec((uint64_t)v);
    serial_write("\n");
}
const char *settings_lock_msg(void) { return setting_lock_msg; }
void settings_set_lock_msg(const char *msg)
{
    if (msg == NULL || msg[0] == '\0') set_copy(setting_lock_msg, "Bienvenue sur WindClone", (int)sizeof setting_lock_msg);
    else set_copy(setting_lock_msg, msg, (int)sizeof setting_lock_msg);
    settings_save();
    serial_write("settings: lock message ");
    serial_write(setting_lock_msg);
    serial_write("\n");
    klog("settings: lock message %s", setting_lock_msg);
}
int  settings_lock_min(void) { return setting_lock_min; }
void settings_set_lock_min(int v)
{
    if (v != 0 && v != 1 && v != 5 && v != 10) v = 0;
    setting_lock_min = v;
    settings_save();
    serial_write("settings: lock auto ");
    serial_write_dec((uint64_t)v);
    serial_write(v == 0 ? " min (off)\n" : " min\n");
    klog("settings: lock auto %d min", v);
}
int  settings_res(void) { return setting_res; }
void settings_set_res(int v) { if (v < 0 || v > 3) v = 0; setting_res = v; settings_save(); }

void settings_toggle_theme(void)
{
    setting_theme = setting_theme ? 0 : 1;
    desktop_set_theme(setting_theme);
    settings_save();
    serial_write("settings: theme ");
    serial_write(setting_theme ? "dark\n" : "light\n");
}
void settings_toggle_anim(void)
{
    setting_anim = ui_anim ? 0 : 1;
    desktop_set_anim(!ui_anim);
    settings_save();
    serial_write("settings: animations ");
    serial_write(setting_anim ? "on\n" : "off\n");
}
void settings_cycle_wall(void)
{
    setting_wall_image[0] = '\0';
    setting_wall = (setting_wall % 3) + 1;
    desktop_wall_set(setting_wall);
    settings_save();
    serial_write("settings: wallpaper ");
    serial_write_dec((uint64_t)setting_wall);
    serial_write("\n");
}
void settings_store_wall(int style)
{
    if (style < 1) style = 1;
    if (style > 3) style = 3;
    setting_wall_image[0] = '\0';
    setting_wall = style;
    settings_save();
    serial_write("settings: wallpaper ");
    serial_write_dec((uint64_t)setting_wall);
    serial_write("\n");
}
void settings_wall_image_set(const char *path)
{
    if (!path || !path[0]) return;
    int i = 0;
    while (path[i] && i < (int)sizeof setting_wall_image - 1) { setting_wall_image[i] = path[i]; i++; }
    setting_wall_image[i] = '\0';
    desktop_wall_image_set(setting_wall_image);
    settings_save();
    serial_write("settings: wallpaper image ");
    serial_write(setting_wall_image);
    serial_write("\n");
}
void settings_toggle_lang(void)
{
    setting_lang = setting_lang ? 0 : 1;
    i18n_set_lang(setting_lang);
    desktop_lang_changed();
    settings_save();
    serial_write("settings: lang ");
    serial_write(setting_lang ? "en\n" : "fr\n");
}
void settings_adjust_time(int minutes)
{
    rtc_adjust_time(minutes);
    setting_offset = rtc_get_offset();
    settings_save();
    serial_write("settings: time adjusted\n");
}
void settings_cycle_name(void)
{
    const char *cur = settings_account_name();
    if (cur[0] == 'u' && cur[1] == 's' && cur[2] == 'e' && cur[3] == 'r' && cur[4] == '\0')
        settings_set_name("userPC");
    else
        settings_set_name("user");
}
void settings_toggle_net(void)
{
    setting_net_enabled = setting_net_enabled ? 0 : 1;
    if (setting_net_enabled) setting_airplane = 0;
    net_set_enabled(setting_net_enabled);
    settings_save();
    serial_write("settings: reseau ");
    serial_write(setting_net_enabled ? "actif\n" : "desactive\n");
    settings_net_state_log();
}

int settings_wifi_enabled(void) { return setting_wifi_on && !setting_airplane; }
int settings_wifi_connected(void) { return wifi_connected >= 0 && settings_wifi_enabled(); }
const char *settings_wifi_current(void)
{
    if (!settings_wifi_connected()) return "";
    return wifi_nets[wifi_connected].ssid;
}
void settings_set_wifi_on(int on)
{
    if (on) {
        if (setting_airplane) {
            setting_airplane = 0;
            setting_net_enabled = 1;
            net_set_enabled(1);
            serial_write("settings: airplane off\n");
            serial_write("settings: reseau actif\n");
        }
        setting_wifi_on = 1;
        serial_write("wifi: radio on\n");
        if (wifi_connected < 0) {
            settings_wifi_reconnect_boot();
            if (wifi_connected < 0) wifi_status_set(tr("desactive"));
        }
    } else {
        setting_wifi_on = 0;
        wifi_connected = -1;
        wifi_status_set(tr("desactive"));
        serial_write("wifi: radio off\n");
    }
    settings_save();
    serial_write("settings: wifi ");
    serial_write(setting_wifi_on ? "on\n" : "off\n");
    serial_write("settings: saved\n");
}
int settings_airplane(void) { return setting_airplane; }
void settings_set_airplane(int on)
{
    setting_airplane = on ? 1 : 0;
    if (on) {
        setting_net_enabled = 0;
        setting_wifi_on = 0;
        setting_bt_on = 0;
        wifi_connected = -1;
        wifi_status_set(tr("Mode avion"));
        net_set_enabled(0);
        serial_write("wifi: radio off\n");
        serial_write("settings: reseau desactive\n");
        serial_write("settings: airplane on\n");
    } else {
        setting_net_enabled = 1;
        setting_wifi_on = 1;
        net_set_enabled(1);
        serial_write("settings: airplane off\n");
        serial_write("settings: reseau actif\n");
        serial_write("wifi: radio on\n");
        settings_wifi_reconnect_boot();
        if (wifi_connected < 0) wifi_status_set(tr("Desactive"));
    }
    settings_save();
    serial_write("settings: saved\n");
}
int settings_bt(void) { return setting_bt_on && !setting_airplane; }
void settings_set_bt(int on)
{
    setting_bt_on = on ? 1 : 0;
    settings_save();
    serial_write("settings: bluetooth ");
    serial_write(on ? "on\n" : "off\n");
}
int settings_saver(void) { return setting_saver; }
void settings_set_saver(int on)
{
    setting_saver = on ? 1 : 0;
    settings_save();
    serial_write("settings: saver ");
    serial_write(on ? "on\n" : "off\n");
}
int settings_accessibility(void) { return setting_accessibility; }
void settings_set_accessibility(int on)
{
    setting_accessibility = on ? 1 : 0;
    settings_save();
    serial_write("settings: accessibility ");
    serial_write(on ? "on\n" : "off\n");
}
int settings_project(void) { return setting_project; }
void settings_set_project(int mode)
{
    if (mode < 0 || mode > 3) mode = 0;
    setting_project = mode;
    settings_save();
    serial_write("settings: projection ");
    serial_write_dec((uint64_t)mode);
    serial_write("\n");
}
int settings_brightness(void) { return setting_brightness; }
void settings_set_brightness(int v)
{
    if (v < 0) v = 0;
    if (v >100) v = 100;
    setting_brightness = v;
    settings_save();
    serial_write("settings: brightness ");
    serial_write_dec((uint64_t)v);
    serial_write("\n");
}
const char *settings_device_name(void) { return setting_device; }
void settings_set_device_name(const char *name)
{
    int o = 0;
    if (name != NULL) {
        for (int i = 0; name[i] && o < 31; i++) {
            char c = name[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            setting_device[o++] = c;
        }
    }
    if (o == 0) {
        const char *d = "WINDCLONE-PC";
        for (o = 0; d[o] && o < 31; o++) setting_device[o] = d[o];
    }
    setting_device[o] = '\0';
    procfs_sethostname(setting_device);
    settings_save();
    serial_write("settings: device name ");
    serial_write(setting_device);
    serial_write("\n");
    klog("settings: device name %s", setting_device);
}
int settings_night_light(void) { return setting_night_light; }
void settings_set_night_light(int on)
{
    setting_night_light = on ? 1 : 0;
    settings_save();
    serial_write("settings: nightlight ");
    serial_write(on ? "on\n" : "off\n");
}
int settings_net_enabled(void) { return setting_net_enabled; }
int settings_net_dhcp(void) { return setting_net_dhcp; }
const char *settings_net_ip(void) { return setting_net_ip; }
const char *settings_net_mask(void) { return setting_net_mask; }
const char *settings_net_gw(void) { return setting_net_gw; }
const char *settings_net_dns(void) { return setting_net_dns; }
int settings_net_apply(int dhcp, const char *ip, const char *mask,
                       const char *gw, const char *dns)
{
    int r = net_config_set(dhcp, ip, mask, gw, dns);
    if (r < 0) {
        serial_write("settings: reseau invalide\n");
        return r;
    }
    setting_net_dhcp = dhcp ? 1 : 0;
    set_copy(setting_net_ip, ip, 16);
    set_copy(setting_net_mask, mask, 16);
    set_copy(setting_net_gw, gw, 16);
    set_copy(setting_net_dns, dns, 16);
    if (net_set_dns_manual(dns) < 0) net_set_dns_manual("");
    settings_save();
    serial_write("settings: reseau mode ");
    serial_write(setting_net_dhcp ? "dhcp" : "manuel");
    serial_write("\n");
    return 0;
}
int settings_lang(void) { return setting_lang; }
int settings_time_24(void) { return setting_time24; }
int settings_tz(void) { return setting_tz; }
const char *settings_tz_name(void) { return tz_names[setting_tz]; }
const char *settings_tz_label(void) { return tz_labels[setting_tz]; }
long settings_tz_offset_min(void) { return (long)tz_offsets[setting_tz]; }
int settings_first_day(void) { return setting_first_day; }
void settings_set_first_day(int v) {
    setting_first_day = v ? 1 : 0;
    settings_save();
    serial_write("settings: firstday ");
    serial_write(setting_first_day ? "sun\n" : "mon\n");
}
void settings_set_timezone(int idx) {
    if (idx < 0 || idx >= TZ_COUNT) idx = 0;
    setting_tz = idx;
    rtc_set_tz_offset((long)tz_offsets[idx] * 60L);
    settings_save();
    serial_write("settings: timezone ");
    serial_write_dec((uint64_t)idx);
    serial_write(" offset ");
    serial_write_dec((uint64_t)tz_offsets[idx]);
    serial_write(" name=");
    serial_write(tz_names[idx]);
    serial_write("\n");
}
void settings_format_time(int hh, int mm, int time24, char *out, int cap)
{
    if (!out || cap < 2) return;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) {
        int n = 0; const char *nd = "--:--";
        while (nd[n] && n < cap - 1) { out[n] = nd[n]; n++; }
        out[n] = '\0';
        return;
    }
    int n = 0;
    if (time24) {
        out[n++] = (char)('0' + hh / 10);
        out[n++] = (char)('0' + hh % 10);
    } else {
        int dh = hh % 12; if (dh == 0) dh = 12;
        if (dh >= 10) out[n++] = (char)('0' + dh / 10);
        out[n++] = (char)('0' + dh % 10);
    }
    if (n < cap - 1) out[n++] = ':';
    if (n < cap - 1) out[n++] = (char)('0' + mm / 10);
    if (n < cap - 1) out[n++] = (char)('0' + mm % 10);
    if (!time24) {
        const char *ap = hh >= 12 ? " PM" : " AM";
        for (int i = 0; ap[i] && n < cap - 1; i++) out[n++] = ap[i];
    }
    out[n] = '\0';
}
const char *settings_day_name(int wd)
{
    static const char *const fr[7] = { "dimanche", "lundi", "mardi", "mercredi",
                                       "jeudi", "vendredi", "samedi" };
    static const char *const en[7] = { "Sunday", "Monday", "Tuesday", "Wednesday",
                                       "Thursday", "Friday", "Saturday" };
    if (wd < 0 || wd > 6) return "";
    return setting_lang ? en[wd] : fr[wd];
}
const char *settings_month_name(int mo)
{
    static const char *const fr[12] = { "janvier", "fevrier", "mars", "avril",
        "mai", "juin", "juillet", "aout", "septembre", "octobre", "novembre", "decembre" };
    static const char *const en[12] = { "January", "February", "March", "April",
        "May", "June", "July", "August", "September", "October", "November", "December" };
    if (mo < 1 || mo > 12) return "";
    return setting_lang ? en[mo - 1] : fr[mo - 1];
}
void settings_format_date(int yr, int mo, int d, char *out, int cap)
{
    if (!out || cap < 2) return;
    if (yr < 0 || mo < 1 || mo > 12 || d < 1 || d > 31) {
        out[0] = '-'; out[1] = '\0'; return;
    }
    int n = 0;
    if (!setting_lang) { /* FR: JJ/MM/AAAA */
        out[n++] = (char)('0' + d / 10); out[n++] = (char)('0' + d % 10);
        if (n < cap - 1) out[n++] = '/';
        if (n < cap - 1) out[n++] = (char)('0' + mo / 10);
        if (n < cap - 1) out[n++] = (char)('0' + mo % 10);
    } else { /* EN: MM/DD/YYYY */
        out[n++] = (char)('0' + mo / 10); out[n++] = (char)('0' + mo % 10);
        if (n < cap - 1) out[n++] = '/';
        if (n < cap - 1) out[n++] = (char)('0' + d / 10);
        if (n < cap - 1) out[n++] = (char)('0' + d % 10);
    }
    if (n < cap - 1) out[n++] = '/';
    if (n < cap - 1) out[n++] = (char)('0' + (yr / 1000) % 10);
    if (n < cap - 1) out[n++] = (char)('0' + (yr / 100) % 10);
    if (n < cap - 1) out[n++] = (char)('0' + (yr / 10) % 10);
    if (n < cap - 1) out[n++] = (char)('0' + yr % 10);
    out[n] = '\0';
}
static void settings_epoch_parts(uint64_t epoch, int *yr, int *mo, int *d,
                                 int *hh, int *mm)
{
    long tz = rtc_get_tz_offset();
    long long t = (long long)epoch + tz;
    if (t < 0) t = 0;
    unsigned days = (unsigned)(t / 86400LL);
    unsigned sec = (unsigned)(t % 86400LL);
    unsigned z = days + 719468;
    unsigned era = z / 146097;
    unsigned doe = z - era * 146097;
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned y = yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    if (yr) *yr = (int)y;
    if (mo) *mo = (int)m;
    if (d) *d = (int)dd;
    if (hh) *hh = (int)(sec / 3600);
    if (mm) *mm = (int)((sec % 3600) / 60);
}
void settings_format_date_from_epoch(uint64_t epoch, char *out, int cap)
{
    if (!out || cap < 2) return;
    if (epoch == 0) { out[0] = '-'; out[1] = '\0'; return; }
    int y, mo, d, hh, mm;
    settings_epoch_parts(epoch, &y, &mo, &d, &hh, &mm);
    settings_format_date(y, mo, d, out, cap);
}
void settings_format_datetime_from_epoch(uint64_t epoch, char *out, int cap)
{
    if (!out || cap < 2) return;
    if (epoch == 0) { out[0] = '-'; out[1] = '\0'; return; }
    int y, mo, d, hh, mm;
    settings_epoch_parts(epoch, &y, &mo, &d, &hh, &mm);
    char db[24];
    settings_format_date(y, mo, d, db, (int)sizeof db);
    int n = 0;
    for (int i = 0; db[i] && n < cap - 1; i++) out[n++] = db[i];
    if (n < cap - 1) out[n++] = ' ';
    char tb[20];
    settings_format_time(hh, mm, setting_time24, tb, (int)sizeof tb);
    for (int i = 0; tb[i] && n < cap - 1; i++) out[n++] = tb[i];
    out[n] = '\0';
}
void settings_set_time_24(int on) {
    setting_time24 = on ? 1 : 0;
    settings_save();
    serial_write("settings: time format ");
    serial_write(setting_time24 ? "24\n" : "12\n");
}
int settings_mt_snap(void) { return setting_mt_snap; }
int settings_mt_alttab(void) { return setting_mt_alttab; }
int settings_mt_vdesk(void) { return setting_mt_vdesk; }
void settings_set_mt_snap(int on) { setting_mt_snap = on ? 1 : 0; }
void settings_set_mt_alttab(int on) { setting_mt_alttab = on ? 1 : 0; }
void settings_set_mt_vdesk(int on) { setting_mt_vdesk = on ? 1 : 0; }
int settings_anim(void) { return setting_anim; }
int settings_upd_hour(void) { return setting_upd_h; }
int settings_upd_minute(void) { return setting_upd_m; }

void settings_sync_file(void) { settings_save(); }
int settings_default_app(int kind)
{
    if (kind == 0) return setting_app_txt;
    if (kind == 1) return setting_app_png;
    if (kind == 2) return setting_app_mp4;
    if (kind == 3) return setting_app_md;
    if (kind == 4) return setting_app_csv;
    if (kind == 5) return setting_app_jpg;
    if (kind == 6) return setting_app_bmp;
    if (kind == 7) return setting_app_pdf;
    if (kind == 8) return setting_app_zip;
    if (kind == 9) return setting_app_html;
    return 0;
}

int settings_default_app_kind(const char *ext)
{
    if (!ext) return -1;
    if (ext[0] == '.') ext++;
    if (strcmp(ext, "txt") == 0) return 0;
    if (strcmp(ext, "png") == 0) return 1;
    if (strcmp(ext, "mp4") == 0) return 2;
    if (strcmp(ext, "md") == 0) return 3;
    if (strcmp(ext, "csv") == 0) return 4;
    if (strcmp(ext, "jpg") == 0) return 5;
    if (strcmp(ext, "bmp") == 0) return 6;
    if (strcmp(ext, "pdf") == 0) return 7;
    if (strcmp(ext, "zip") == 0) return 8;
    if (strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0) return 9;
    return -1;
}

int settings_startpins_get(char names[][24], int *sizes, int max)
{
    if (!startpin_init) return -1;
    int n = startpin_n < max ? startpin_n : max;
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (startpin_names[i][k] && k < 23) { names[i][k] = startpin_names[i][k]; k++; }
        names[i][k] = '\0';
        sizes[i] = startpin_sizes[i] & 3;
    }
    return n;
}

void settings_startpins_set(char names[][24], const int *sizes, int n)
{
    if (n < 0) n = 0;
    if (n > 24) n = 24;
    startpin_n = n;
    startpin_init = 1;
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (names[i][k] && k < 23) { startpin_names[i][k] = names[i][k]; k++; }
        startpin_names[i][k] = '\0';
        int sz = sizes[i];
        if (sz < 0 || sz > 2) sz = 1;
        startpin_sizes[i] = sz;
    }
    settings_save();
}

int settings_notif_app(int idx)
{
    if (idx < 0 || idx > 4) return 1;
    return setting_notif_app[idx];
}
int settings_notif_app_enabled(int idx) { return settings_notif_app(idx); }
int settings_dnd(void) { return setting_dnd_on; }
int settings_dnd_start_h(void) { return setting_dnd_start; }
int settings_dnd_end_h(void) { return setting_dnd_end; }
void settings_dnd_set(int on, int start_h, int end_h)
{
    setting_dnd_on = on ? 1 : 0;
    if (start_h < 0) start_h = 0;
    if (start_h > 23) start_h = 23;
    if (end_h < 0) end_h = 0;
    if (end_h > 23) end_h = 23;
    setting_dnd_start = start_h;
    setting_dnd_end = end_h;
    settings_save();
}


static int *setx_nptr(int sys) { return sys ? &setx_sys_n : &setx_n; }
static char (*setx_names_ptr(int sys))[SETX_NAME] { return sys ? setx_sys_names : setx_names; }
static char (*setx_vals_ptr(int sys))[SETX_VAL] { return sys ? setx_sys_vals : setx_vals; }

int settings_setx_count_ex(int sys) { return *setx_nptr(sys); }
int settings_setx_count(void) { return setx_n; }

int settings_setx_get_at_ex(int sys, int idx, char *name, int ncap, char *val, int vcap)
{
    int cn = *setx_nptr(sys);
    char (*names)[SETX_NAME] = setx_names_ptr(sys);
    char (*vals)[SETX_VAL] = setx_vals_ptr(sys);
    if (idx < 0 || idx >= cn) return 0;
    if (name && ncap > 0) {
        int k = 0;
        while (names[idx][k] && k < ncap - 1) { name[k] = names[idx][k]; k++; }
        name[k] = '\0';
    }
    if (val && vcap > 0) {
        int k = 0;
        while (vals[idx][k] && k < vcap - 1) { val[k] = vals[idx][k]; k++; }
        val[k] = '\0';
    }
    return 1;
}

int settings_setx_get_at(int idx, char *name, int ncap, char *val, int vcap)
{
    return settings_setx_get_at_ex(0, idx, name, ncap, val, vcap);
}

int settings_setx_get_ex(const char *name, char *val, int cap, int sys)
{
    if (!name || !name[0]) return 0;
    char nm[SETX_NAME]; int k = 0;
    while (name[k] && k < SETX_NAME - 1) {
        char c = name[k];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        nm[k] = c; k++;
    }
    nm[k] = '\0';
    int cn = *setx_nptr(sys);
    char (*names)[SETX_NAME] = setx_names_ptr(sys);
    char (*vals)[SETX_VAL] = setx_vals_ptr(sys);
    for (int i = 0; i < cn; i++) {
        if (strcmp(names[i], nm) == 0) {
            if (val && cap > 0) {
                int j = 0;
                while (vals[i][j] && j < cap - 1) { val[j] = vals[i][j]; j++; }
                val[j] = '\0';
            }
            return 1;
        }
    }
    return 0;
}

int settings_setx_get(const char *name, char *val, int cap)
{
    return settings_setx_get_ex(name, val, cap, 0);
}

int settings_setx_set_ex(const char *name, const char *value, int sys)
{
    if (!name || !name[0]) return 0;
    char nm[SETX_NAME]; int k = 0;
    while (name[k] && k < SETX_NAME - 1) {
        char c = name[k];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return 0;
        nm[k] = c; k++;
    }
    nm[k] = '\0';
    if (k == 0) return 0;
    int *cn = setx_nptr(sys);
    char (*names)[SETX_NAME] = setx_names_ptr(sys);
    char (*vals)[SETX_VAL] = setx_vals_ptr(sys);
    int slot = -1;
    for (int i = 0; i < *cn; i++)
        if (strcmp(names[i], nm) == 0) { slot = i; break; }
    if (slot < 0) {
        if (*cn >= SETX_MAX) return 0;
        slot = (*cn)++;
    }
    for (int i = 0; i <= k && i < SETX_NAME; i++) names[slot][i] = nm[i];
    const char *v = value ? value : "";
    int j = 0;
    while (v[j] && j < SETX_VAL - 1) { vals[slot][j] = v[j]; j++; }
    vals[slot][j] = '\0';
    settings_save();
    serial_write("settings: setx ");
    if (sys) serial_write("/m ");
    serial_write(nm);
    serial_write("=");
    serial_write(vals[slot]);
    serial_write("\n");
    return 1;
}

int settings_setx_set(const char *name, const char *value)
{
    return settings_setx_set_ex(name, value, 0);
}

/* Privacy: when disabled, HTTP cookies are neither stored nor sent. */
int settings_cookies_enabled(void)
{
    return setting_cookies;
}
