/* WindClone — Paramètres.
 *
 * A Windows 11 style settings window: a navigation rail on the left, one page
 * at a time on the right, and controls that change the compositor instead of
 * describing it. Its state is local; the effects go through three wrappers
 * declared in desktop.h so the wallpaper cache and the accent stay owned by
 * the window manager.
 */
#ifndef WINDCLONE_SETTINGS_H
#define WINDCLONE_SETTINGS_H

#include <stdint.h>

void settings_draw(int x, int y, int w, int h);
void settings_tick(void);
void settings_load(void);
int settings_is_first_boot(void);
int  settings_click(int x, int y, int w, int h, int mx, int my);
int  settings_typing(void);
int  settings_key(int ch);

/* Open a page from outside (the start menu's gear, the quick settings panel).
 * 0 Système, 1 Personnalisation, 2 Applications, 3 Comptes, 4 Réseau,
 * 5 Mises à jour. */
void settings_open_page(int page);
int  settings_search_query(const char *q, int *pages, int max);
void settings_page_label(int page, char *out, int cap);
/* Open the manual date/time page (taskbar clock right-click > Ajuster). */
void settings_open_datetime(void);
int  settings_dst_auto(void);

/* Current account name (never hardcoded at call sites). */
const char *settings_account_name(void);
const char *settings_display_name(void);
int  settings_account_type(void);      /* 0 administrateur, 1 standard */
const char *settings_account_photo(void);
const char *settings_weather_city(void);
int settings_weather_city_chosen(void);

/* Volume 0..100: applies to the compositor and is written to /settings.ini. */
void settings_set_volume(int v);
void settings_set_name(const char *name);
void settings_ensure_account_profile(const char *name);
int  settings_volume(void);
int  settings_sound(void);
void settings_set_sound(int v);
int  settings_app_volume(int idx);
void settings_set_app_volume(int idx, int v);
int  settings_audio_output(void);
int  settings_audio_input(void);
int  settings_startup_sound(void);
int  settings_notif_sound(void);
int  settings_ss_min(void);
void settings_set_ss_min(int v);
/* Ecran de verrouillage : message d'accueil et delai de verrouillage auto
 * (0 = jamais, sinon minutes). */
const char *settings_lock_msg(void);
void settings_set_lock_msg(const char *msg);
int  settings_lock_min(void);
void settings_set_lock_min(int v);
/* Per-application Gaussian blur radius. app is "terminal", "explorer" or
 * "settings"; an app without an override inherits the global radius. */
int  settings_blur_radius_for(const char *app);
int  settings_res(void);
void settings_set_res(int v);
void settings_toggle_theme(void);
void settings_toggle_anim(void);
void settings_cycle_wall(void);
void settings_store_wall(int style);
/* Set a picture file as the desktop background and save it in /settings.ini
 * (Photos > Arriere-plan). */
void settings_wall_image_set(const char *path);
void settings_toggle_lang(void);
void settings_adjust_time(int minutes);
void settings_cycle_name(void);
void settings_check_updates(void);
void settings_sync_file(void);
void settings_toggle_net(void);
int  settings_net_enabled(void);
int  settings_wifi_enabled(void);
int  settings_wifi_connected(void);
const char *settings_wifi_current(void);
void settings_set_wifi_on(int on);
int  settings_airplane(void);
void settings_set_airplane(int on);
int  settings_bt(void);
void settings_set_bt(int on);
int  settings_saver(void);
void settings_set_saver(int on);
int  settings_accessibility(void);
void settings_set_accessibility(int on);
int  settings_project(void);
void settings_set_project(int mode);
int  settings_brightness(void);
void settings_set_brightness(int v);
const char *settings_device_name(void);
void settings_set_device_name(const char *name);
int  settings_night_light(void);
void settings_set_night_light(int on);
int  settings_net_dhcp(void);
const char *settings_net_ip(void);
const char *settings_net_mask(void);
const char *settings_net_gw(void);
const char *settings_net_dns(void);
int  settings_net_apply(int dhcp, const char *ip, const char *mask,
                        const char *gw, const char *dns);
int  settings_lang(void);
int  settings_time_24(void);
void settings_set_time_24(int on);
int  settings_tz(void);
const char *settings_tz_name(void);
const char *settings_tz_label(void);
long settings_tz_offset_min(void);
void settings_set_timezone(int idx);
int  settings_first_day(void);
void settings_set_first_day(int v);
void settings_format_time(int hh, int mm, int time24, char *out, int cap);
const char *settings_day_name(int wd);
const char *settings_month_name(int mo);
void settings_format_date(int yr, int mo, int d, char *out, int cap);
void settings_format_date_from_epoch(uint64_t epoch, char *out, int cap);
void settings_format_datetime_from_epoch(uint64_t epoch, char *out, int cap);
int  settings_mt_snap(void);
int  settings_mt_alttab(void);
int  settings_mt_vdesk(void);
void settings_set_mt_snap(int on);
void settings_set_mt_alttab(int on);
void settings_set_mt_vdesk(int on);
int  settings_anim(void);
int  settings_upd_hour(void);
int  settings_upd_minute(void);
int  settings_default_app(int kind); /* 0 .txt, 1 .png, 2 .mp4, 3 .md, 4 .csv, 5 .jpg, 6 .bmp, 7 .pdf, 8 .zip, 9 .html */
int  settings_default_app_kind(const char *ext); /* extension (with or without dot) -> kind, -1 if unknown */

/* Applications: system status and uninstall list (persisted in /uninstalled.ini). */
int  settings_app_is_system(const char *name);
int  settings_app_is_uninstalled(const char *name);
unsigned settings_apps_gen(void);
int  settings_app_uninstall(const char *name);

/* Start menu pinned tiles and their sizes (0 petite, 1 moyenne, 2 grande),
 * persisted in /settings.ini. get returns -1 when no list was saved yet. */
int  settings_startpins_get(char names[][24], int *sizes, int max);
void settings_startpins_set(char names[][24], const int *sizes, int n);

/* Confidentialite : enregistrement des cookies du navigateur. */
int  settings_cookies_enabled(void);

/* Notification quiet hours ("Ne pas deranger"). */
int  settings_notif_app(int idx);
int  settings_notif_app_enabled(int idx);
int  settings_dnd(void);
int  settings_dnd_start_h(void);
int  settings_dnd_end_h(void);
void settings_dnd_set(int on, int start_h, int end_h);

/* Variables d'environnement persistantes (SETX), stockees dans /settings.ini. */
int  settings_setx_count(void);
int  settings_setx_get(const char *name, char *val, int cap);
int  settings_setx_get_at(int idx, char *name, int ncap, char *val, int vcap);
int  settings_setx_set(const char *name, const char *value);
int  settings_setx_count_ex(int sys);
int  settings_setx_get_ex(const char *name, char *val, int cap, int sys);
int  settings_setx_get_at_ex(int sys, int idx, char *name, int ncap, char *val, int vcap);
int  settings_setx_set_ex(const char *name, const char *value, int sys);

#endif
