/* WindClone — Horloge (application Horloge de Windows 11).
 *
 * Rail de navigation a gauche (Alarmes, Horloge mondiale, Minuteur,
 * Chronometre, Concentration), cartes arrondies, accent systeme et theme clair/sombre
 * synchronise avec le bureau. Tout est reel et persistant :
 *   - /horloge.ini : alarmes (heure, nom, jours de repetition, activation)
 *     et villes de l'horloge mondiale ;
 *   - les alarmes sonnent (bip SB16 + notification du centre de
 *     notifications) sur la minute choisie et le jour coche, avec report de
 *     5 minutes ; le minuteur utilise le chronometre 100 Hz du noyau ;
 *   - l'heure vient de la RTC (rtc_now/rtc_today/rtc_weekday).
 *
 * Journal serie : les marqueurs existants (clock: opened, clock: tab world,
 * clock: stopwatch ..., clock: timer ..., clock: alarm beep, clock: timer
 * done) sont conserves ; les nouveaux commencent tous par "clock: ".
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "clockwin.h"
#include "gfx.h"
#include "icons.h"
#include "serial.h"
#include "rtc.h"
#include "timer.h"
#include "audio.h"
#include "state.h"
#include "desktop.h"

/* --- etat de l'application ------------------------------------------- */

#define TAB_ALARM 0
#define TAB_WORLD 1
#define TAB_TIMER 2
#define TAB_STOP  3
#define TAB_FOCUS 4

#define AL_MAX   8
#define CITY_MAX 6
#define CITY_POOL_N 14
#define AL_NAME_MAX 24
#define HORLOGE_INI "/horloge.ini"

struct alarm {
    int h, m, on, days;      /* days: bit0 lundi .. bit6 dimanche, 0 = une fois */
    char name[AL_NAME_MAX];
    long last_key;           /* jour*1440 + minute : evite deux declenchements */
};
static struct alarm alarms[AL_MAX];
static int alarm_n;

struct city { const char *name; int off; };
static const struct city city_pool[CITY_POOL_N] = {
    { "Paris", 0 }, { "Londres", -1 }, { "New York", -6 }, { "Tokyo", 9 },
    { "Sydney", 10 }, { "Moscou", 3 }, { "Los Angeles", -9 }, { "Pékin", 8 },
    { "Berlin", 1 }, { "Le Caire", 2 }, { "Dubaï", 4 }, { "New Delhi", 5 },
    { "São Paulo", -3 }, { "Auckland", 12 },
};
static int cities[CITY_MAX];
static int city_n;

static int active;
static int tab;
static int loaded_once;

/* Formulaire de nouvelle alarme. */
static int add_open, add_h, add_m, add_days, typed_n;
static char typed[4];
static char add_name[AL_NAME_MAX];
static int name_mode;

/* Sonnerie d'alarme. */
static int ringing, ring_h, ring_m, ring_force;
static char ring_name[AL_NAME_MAX];
static int snooze_on, snooze_h, snooze_m;
static long snooze_last_key;

/* Selecteur de ville. */
static int picker_open;

/* Chronometre, en ticks de 100 Hz (1 tick = 1 centieme). */
static int sw_running;
static uint64_t sw_start, sw_acc;
static uint64_t sw_laps[6];
static int sw_lap_n;

/* Minuteur. */
static int tm_running, tm_done;
static uint64_t tm_end, tm_rem_cs, tm_total_cs;

/* Session de concentration : duree choisie, temps restant, etat et nombre
 * de sessions terminees, tous persistes dans /horloge.ini. */
static int fo_dur = 900;
static uint64_t fo_rem_cs = 90000;
static int fo_running, fo_done, fo_paused;
static uint64_t fo_end;
static int fo_sessions;

/* Palette courante (remplie par palette() a chaque dessin). */
static uint32_t C_BG, C_RAIL, C_CARD, C_INK, C_MUTED, C_EDGE;
static uint32_t C_ACCENT, C_ON_ACCENT, C_ACCENT_SOFT, C_SOFT, C_TRACK, C_DANGER;

/* --- petits utilitaires texte ----------------------------------------- */

static void pstr(char *d, int cap, int *n, const char *s)
{
    while (s && *s && *n < cap - 1) d[(*n)++] = *s++;
    d[*n] = '\0';
}

static void pint(char *d, int cap, int *n, int v)
{
    char t[12]; int k = 0;
    if (v < 0) { pstr(d, cap, n, "-"); v = -v; }
    if (v == 0) t[k++] = '0';
    while (v > 0 && k < 11) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) {
        char c[2]; c[0] = t[--k]; c[1] = '\0';
        pstr(d, cap, n, c);
    }
}

static void copy_str(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int starts_with(const char *s, const char *p)
{
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

static void put2(char *d, int v)
{
    d[0] = (char)('0' + (v / 10) % 10);
    d[1] = (char)('0' + v % 10);
}

static void fmt_hms(char *o, int h, int m, int s)
{
    put2(o, h); o[2] = ':'; put2(o + 3, m); o[5] = ':'; put2(o + 6, s); o[8] = '\0';
}

static void fmt_hm(char *o, int h, int m)
{
    put2(o, h); o[2] = ':'; put2(o + 3, m); o[5] = '\0';
}

static void fmt_sw(char *out, uint64_t ticks)
{
    uint64_t sec = ticks / 100;
    uint64_t cs = ticks % 100;
    int mm = (int)((sec / 60) % 100);
    int ss = (int)(sec % 60);
    put2(out, mm); out[2] = ':'; put2(out + 3, ss); out[5] = '.';
    put2(out + 6, (int)cs); out[8] = '\0';
}

static void fmt_timer(char *out, uint64_t cs)
{
    uint64_t sec = (cs + 99) / 100;
    int mm = (int)((sec / 60) % 100);
    int ss = (int)(sec % 60);
    put2(out, mm); out[2] = ':'; put2(out + 3, ss); out[5] = '\0';
}

static void ser_hm(int h, int m)
{
    char b[8]; fmt_hm(b, h, m); serial_write(b);
}

static void log_now_alarm(void)
{
    int h = 0, m = 0, s = 0;
    rtc_now(&h, &m, &s);
    if (h < 0 || m < 0 || s < 0) return;
    char b[10]; fmt_hms(b, h, m, s);
    serial_write("clock: alarm now ");
    serial_write(b);
    serial_write("\n");
}

/* --- palette clair / sombre / contraste eleve ------------------------- */

static void palette(void)
{
    if (gfx_contrast_on()) {
        C_BG = gfx_rgb(0x00, 0x00, 0x00); C_RAIL = gfx_rgb(0x00, 0x00, 0x00);
        C_CARD = gfx_rgb(0x00, 0x00, 0x00); C_INK = gfx_rgb(0xFF, 0xFF, 0xFF);
        C_MUTED = gfx_rgb(0xFF, 0xFF, 0x00); C_EDGE = gfx_rgb(0xFF, 0xFF, 0xFF);
        C_ACCENT = gfx_rgb(0xFF, 0xD7, 0x00); C_ON_ACCENT = gfx_rgb(0x00, 0x00, 0x00);
        C_ACCENT_SOFT = gfx_rgb(0x33, 0x33, 0x00); C_SOFT = gfx_rgb(0x00, 0x00, 0x00);
        C_TRACK = gfx_rgb(0x66, 0x66, 0x66); C_DANGER = gfx_rgb(0xFF, 0x66, 0x66);
    } else if (desktop_theme()) {
        C_BG = gfx_rgb(0x20, 0x20, 0x20); C_RAIL = gfx_rgb(0x27, 0x27, 0x27);
        C_CARD = gfx_rgb(0x2D, 0x2D, 0x2D); C_INK = gfx_rgb(0xFF, 0xFF, 0xFF);
        C_MUTED = gfx_rgb(0xB8, 0xB8, 0xB8); C_EDGE = gfx_rgb(0x3D, 0x3D, 0x3D);
        C_ACCENT = gfx_rgb(0x60, 0xCD, 0xFF); C_ON_ACCENT = gfx_rgb(0x00, 0x00, 0x00);
        C_ACCENT_SOFT = gfx_rgb(0x1E, 0x3A, 0x4D); C_SOFT = gfx_rgb(0x2A, 0x2A, 0x2A);
        C_TRACK = gfx_rgb(0x4A, 0x4A, 0x4A); C_DANGER = gfx_rgb(0xFF, 0x99, 0x99);
    } else {
        C_BG = gfx_rgb(0xF3, 0xF3, 0xF3); C_RAIL = gfx_rgb(0xEA, 0xEA, 0xEA);
        C_CARD = gfx_rgb(0xFF, 0xFF, 0xFF); C_INK = gfx_rgb(0x1A, 0x1A, 0x1A);
        C_MUTED = gfx_rgb(0x5C, 0x5C, 0x5C); C_EDGE = gfx_rgb(0xE0, 0xE0, 0xE0);
        C_ACCENT = gfx_rgb(0x00, 0x67, 0xC0); C_ON_ACCENT = gfx_rgb(0xFF, 0xFF, 0xFF);
        C_ACCENT_SOFT = gfx_rgb(0xD6, 0xE7, 0xF5); C_SOFT = gfx_rgb(0xF7, 0xF7, 0xF7);
        C_TRACK = gfx_rgb(0xD0, 0xD0, 0xD0); C_DANGER = gfx_rgb(0xC4, 0x2B, 0x1C);
    }
}

/* --- persistance /horloge.ini ----------------------------------------- */

static void cities_default(void)
{
    city_n = 4;
    cities[0] = 0; cities[1] = 1; cities[2] = 2; cities[3] = 3;
}

static void alarm_save(void)
{
    char buf[2048];
    int n = 0;
    buf[0] = '\0';
    pstr(buf, (int)sizeof buf, &n, "n=");
    pint(buf, (int)sizeof buf, &n, alarm_n);
    pstr(buf, (int)sizeof buf, &n, "\n");
    for (int i = 0; i < alarm_n; i++) {
        pstr(buf, (int)sizeof buf, &n, "alarm");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, ".h="); pint(buf, (int)sizeof buf, &n, alarms[i].h);
        pstr(buf, (int)sizeof buf, &n, "\n");
        pstr(buf, (int)sizeof buf, &n, "alarm");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, ".m="); pint(buf, (int)sizeof buf, &n, alarms[i].m);
        pstr(buf, (int)sizeof buf, &n, "\n");
        pstr(buf, (int)sizeof buf, &n, "alarm");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, ".on="); pint(buf, (int)sizeof buf, &n, alarms[i].on);
        pstr(buf, (int)sizeof buf, &n, "\n");
        pstr(buf, (int)sizeof buf, &n, "alarm");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, ".days="); pint(buf, (int)sizeof buf, &n, alarms[i].days);
        pstr(buf, (int)sizeof buf, &n, "\n");
        pstr(buf, (int)sizeof buf, &n, "alarm");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, ".name=");
        pstr(buf, (int)sizeof buf, &n, alarms[i].name);
        pstr(buf, (int)sizeof buf, &n, "\n");
    }
    pstr(buf, (int)sizeof buf, &n, "nc=");
    pint(buf, (int)sizeof buf, &n, city_n);
    pstr(buf, (int)sizeof buf, &n, "\n");
    for (int i = 0; i < city_n; i++) {
        pstr(buf, (int)sizeof buf, &n, "city");
        pint(buf, (int)sizeof buf, &n, i);
        pstr(buf, (int)sizeof buf, &n, "=");
        pint(buf, (int)sizeof buf, &n, cities[i]);
        pstr(buf, (int)sizeof buf, &n, "\n");
    }
    uint64_t frem = fo_running ? (fo_end > timer_ticks() ? fo_end - timer_ticks() : 0) : fo_rem_cs;
    int fstate = fo_running ? 1 : (fo_done ? 3 : (fo_paused ? 2 : 0));
    pstr(buf, (int)sizeof buf, &n, "focus.dur="); pint(buf, (int)sizeof buf, &n, fo_dur);
    pstr(buf, (int)sizeof buf, &n, "\n");
    pstr(buf, (int)sizeof buf, &n, "focus.rem_cs="); pint(buf, (int)sizeof buf, &n, (int)frem);
    pstr(buf, (int)sizeof buf, &n, "\n");
    pstr(buf, (int)sizeof buf, &n, "focus.state="); pint(buf, (int)sizeof buf, &n, fstate);
    pstr(buf, (int)sizeof buf, &n, "\n");
    pstr(buf, (int)sizeof buf, &n, "focus.sessions="); pint(buf, (int)sizeof buf, &n, fo_sessions);
    pstr(buf, (int)sizeof buf, &n, "\n");
    state_save(HORLOGE_INI, buf, n);
}

static int parse_int(const char *s, int *out)
{
    int v = 0, any = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; any = 1; }
    if (!any) return -1;
    *out = v;
    return 0;
}

static void alarm_load(void)
{
    char buf[2048];
    alarm_n = 0;
    city_n = 0;
    int cities_seen = 0;
    int rc = state_load(HORLOGE_INI, buf, (int)sizeof buf);
    if (rc > 0) {
        char *p = buf;
        while (*p) {
            char *line = p;
            while (*p && *p != '\n') p++;
            if (*p == '\n') { *p = '\0'; p++; }
            char *eq = line;
            while (*eq && *eq != '=') eq++;
            if (*eq != '=') continue;
            *eq = '\0';
            const char *key = line, *val = eq + 1;
            if (starts_with(key, "alarm")) {
                const char *k = key + 5;
                int idx = 0, any = 0;
                while (*k >= '0' && *k <= '9') { idx = idx * 10 + (*k - '0'); k++; any = 1; }
                if (!any || *k != '.' || idx >= AL_MAX) continue;
                k++;
                if (idx >= alarm_n) {
                    for (int z = alarm_n; z <= idx; z++) {
                        alarms[z].h = 0; alarms[z].m = 0; alarms[z].on = 0;
                        alarms[z].days = 0; alarms[z].name[0] = '\0'; alarms[z].last_key = 0;
                    }
                    alarm_n = idx + 1;
                }
                if (starts_with(k, "h=")) {
                    int v; if (parse_int(val, &v) == 0 && v >= 0 && v < 24) alarms[idx].h = v;
                } else if (starts_with(k, "m=")) {
                    int v; if (parse_int(val, &v) == 0 && v >= 0 && v < 60) alarms[idx].m = v;
                } else if (starts_with(k, "on=")) {
                    int v; if (parse_int(val, &v) == 0) alarms[idx].on = v ? 1 : 0;
                } else if (starts_with(k, "days=")) {
                    int v; if (parse_int(val, &v) == 0) alarms[idx].days = v & 0x7F;
                } else if (starts_with(k, "name=")) {
                    copy_str(alarms[idx].name, AL_NAME_MAX, val);
                }
            } else if (starts_with(key, "focus.")) {
                int v = 0;
                if (parse_int(val, &v) != 0) continue;
                if (starts_with(key + 6, "dur") && v >= 60 && v <= 7200) fo_dur = v;
                else if (starts_with(key + 6, "rem_cs") && v >= 0) fo_rem_cs = (uint64_t)v;
                else if (starts_with(key + 6, "state")) {
                    fo_running = 0;
                    fo_done = (v == 3);
                    fo_paused = (v == 1 || v == 2);
                    if (fo_done) fo_rem_cs = 0;
                } else if (starts_with(key + 6, "sessions") && v >= 0) fo_sessions = v;
            } else if (starts_with(key, "city")) {
                const char *k = key + 4;
                int idx = 0, any = 0, v = 0;
                while (*k >= '0' && *k <= '9') { idx = idx * 10 + (*k - '0'); k++; any = 1; }
                if (!any || *k || idx >= CITY_MAX) continue;
                if (parse_int(val, &v) == 0 && v >= 0 && v < CITY_POOL_N) {
                    cities[idx] = v;
                    if (idx >= city_n) city_n = idx + 1;
                    cities_seen = 1;
                }
            }
        }
    }
    if (alarm_n > AL_MAX) alarm_n = AL_MAX;
    if (city_n > CITY_MAX) city_n = CITY_MAX;
    if (!cities_seen || city_n == 0) cities_default();
    if (fo_rem_cs > (uint64_t)fo_dur * 100) fo_rem_cs = (uint64_t)fo_dur * 100;
    if (fo_running) { fo_running = 0; fo_paused = 1; }
    serial_write("clock: focus loaded dur=");
    serial_write_dec((uint64_t)fo_dur);
    serial_write(" rem=");
    serial_write_dec(fo_rem_cs / 100);
    serial_write(" state=");
    serial_write_dec((uint64_t)(fo_running ? 1 : (fo_done ? 3 : (fo_paused ? 2 : 0))));
    serial_write(" sessions=");
    serial_write_dec((uint64_t)fo_sessions);
    serial_write("\n");
}

/* --- logique des alarmes ---------------------------------------------- */

static const char *const day_short[7] = { "Lun", "Mar", "Mer", "Jeu", "Ven", "Sam", "Dim" };
static const char *const day_one[7]   = { "L", "M", "M", "J", "V", "S", "D" };

static void days_summary(int mask, char *out, int cap)
{
    if (mask == 0) { copy_str(out, cap, "Une fois"); return; }
    if (mask == 0x7F) { copy_str(out, cap, "Tous les jours"); return; }
    int n = 0;
    out[0] = '\0';
    for (int i = 0; i < 7; i++) {
        if (!(mask & (1 << i))) continue;
        if (n) pstr(out, cap, &n, ", ");
        pstr(out, cap, &n, day_short[i]);
    }
}

static void alarm_add(void)
{
    if (alarm_n >= AL_MAX) {
        serial_write("clock: alarm full\n");
        return;
    }
    struct alarm *a = &alarms[alarm_n];
    a->h = add_h; a->m = add_m; a->on = 1; a->days = add_days & 0x7F;
    a->last_key = 0;
    copy_str(a->name, AL_NAME_MAX, add_name);
    alarm_n++;
    add_open = 0;
    name_mode = 0;
    serial_write("clock: alarm added ");
    ser_hm(a->h, a->m);
    serial_write("\n");
    alarm_save();
}

static void alarm_toggle(int i)
{
    if (i < 0 || i >= alarm_n) return;
    alarms[i].on = !alarms[i].on;
    alarms[i].last_key = 0;
    serial_write(alarms[i].on ? "clock: alarm on " : "clock: alarm off ");
    ser_hm(alarms[i].h, alarms[i].m);
    serial_write("\n");
    alarm_save();
}

static void alarm_delete(int i)
{
    if (i < 0 || i >= alarm_n) return;
    serial_write("clock: alarm delete ");
    ser_hm(alarms[i].h, alarms[i].m);
    serial_write("\n");
    for (int k = i; k + 1 < alarm_n; k++) alarms[k] = alarms[k + 1];
    alarm_n--;
    alarm_save();
}

static void ring_start(int h, int m, const char *name)
{
    ringing = 1;
    ring_h = h; ring_m = m;
    copy_str(ring_name, AL_NAME_MAX, name);
    ring_force = 1;
    audio_ui_beep(880, 250);
    serial_write("clock: alarm beep\n");
    serial_write("clock: alarm triggered ");
    ser_hm(h, m);
    serial_write("\n");
    char msg[32];
    int n = 0;
    pstr(msg, (int)sizeof msg, &n, "Alarme ");
    char hm[8]; fmt_hm(hm, h, m);
    pstr(msg, (int)sizeof msg, &n, hm);
    desktop_notify("Horloge", msg, -1);
}

/* --- logique des villes ----------------------------------------------- */

static int city_present(int idx)
{
    for (int i = 0; i < city_n; i++) if (cities[i] == idx) return 1;
    return 0;
}

static void city_add(int idx)
{
    if (idx < 0 || idx >= CITY_POOL_N) return;
    if (city_present(idx)) return;
    if (city_n >= CITY_MAX) { serial_write("clock: city full\n"); return; }
    cities[city_n++] = idx;
    serial_write("clock: city add ");
    serial_write(city_pool[idx].name);
    serial_write("\n");
    alarm_save();
}

static void city_remove(int slot)
{
    if (slot < 0 || slot >= city_n) return;
    serial_write("clock: city remove ");
    serial_write(city_pool[cities[slot]].name);
    serial_write("\n");
    for (int k = slot; k + 1 < city_n; k++) cities[k] = cities[k + 1];
    city_n--;
    if (city_n == 0) cities_default();
    alarm_save();
}

/* --- cycle de vie ----------------------------------------------------- */

void clockwin_open(void)
{
    active = 1;
    tab = TAB_ALARM;
    add_open = 0; name_mode = 0; typed_n = 0;
    picker_open = 0;
    sw_running = 0; sw_acc = 0; sw_start = 0; sw_lap_n = 0;
    tm_running = 0; tm_rem_cs = 0; tm_total_cs = 0; tm_done = 0;
    fo_running = 0;
    /* Toujours relire /horloge.ini : fermer puis rouvrir l'application
     * relit ce qui vient d'etre sauvegarde, exactement comme au demarrage. */
    alarm_load();
    loaded_once = 1;
    serial_write("clock: opened\n");
    serial_write("clock: alarms loaded ");
    serial_write_dec((uint64_t)alarm_n);
    serial_write(" cities ");
    serial_write_dec((uint64_t)city_n);
    serial_write("\n");
}

int clockwin_active(void) { return active; }

void clockwin_close(void)
{
    if (!active) return;
    active = 0;
    sw_running = 0;
    tm_running = 0;
    add_open = 0;
    picker_open = 0;
    serial_write("clock: closed\n");
}

/* --- chronometre ------------------------------------------------------ */

static uint64_t sw_elapsed(void)
{
    return sw_acc + (sw_running ? timer_ticks() - sw_start : 0);
}

static void sw_toggle(void)
{
    if (sw_running) {
        sw_acc += timer_ticks() - sw_start;
        sw_running = 0;
        char b[12]; fmt_sw(b, sw_acc);
        serial_write("clock: stopwatch stop ");
        serial_write(b);
        serial_write("\n");
    } else {
        sw_start = timer_ticks();
        sw_running = 1;
        serial_write("clock: stopwatch start\n");
    }
}

static void sw_lap(void)
{
    if (!sw_running) return;
    uint64_t e = sw_elapsed();
    uint64_t prev = sw_lap_n > 0 ? sw_laps[sw_lap_n - 1] : 0;
    if (sw_lap_n < 6) sw_laps[sw_lap_n++] = e;
    char a[12], b[12];
    fmt_sw(a, e - prev);
    fmt_sw(b, e);
    serial_write("clock: stopwatch lap ");
    serial_write_dec((uint64_t)sw_lap_n);
    serial_write(" ");
    serial_write(a);
    serial_write(" total ");
    serial_write(b);
    serial_write("\n");
}

static void sw_reset(void)
{
    sw_running = 0;
    sw_acc = 0;
    sw_lap_n = 0;
    serial_write("clock: stopwatch reset\n");
}

/* --- minuteur --------------------------------------------------------- */

static void tm_reset(void)
{
    tm_running = 0; tm_rem_cs = 0; tm_total_cs = 0; tm_done = 0;
    serial_write("clock: timer reset\n");
}

static void tm_preset(int seconds)
{
    if (tm_running) return;
    tm_rem_cs = (uint64_t)seconds * 100;
    tm_total_cs = tm_rem_cs;
    tm_done = 0;
    serial_write("clock: timer preset ");
    serial_write_dec((uint64_t)seconds);
    serial_write("\n");
}

static void tm_adjust(int ticks_cs, int label)
{
    if (tm_running) return;
    tm_rem_cs += (uint64_t)ticks_cs;
    tm_total_cs += (uint64_t)ticks_cs;
    if (tm_rem_cs == 0) tm_total_cs = 0;
    tm_done = 0;
    serial_write("clock: timer plus ");
    serial_write_dec((uint64_t)label);
    serial_write("\n");
}

static void tm_start_stop(void)
{
    if (tm_running) {
        uint64_t now = timer_ticks();
        tm_rem_cs = tm_end > now ? (tm_end - now) : 0;
        tm_running = 0;
        serial_write("clock: timer paused\n");
    } else {
        if (tm_rem_cs == 0) {
            serial_write("clock: timer empty\n");
            return;
        }
        tm_done = 0;
        if (tm_total_cs < tm_rem_cs) tm_total_cs = tm_rem_cs;
        tm_end = timer_ticks() + tm_rem_cs;
        tm_running = 1;
        serial_write("clock: timer start ");
        serial_write_dec(tm_rem_cs / 100);
        serial_write(" s\n");
    }
}

/* --- horloge : boucle de tick ----------------------------------------- */

/* --- sessions de concentration ---------------------------------------- */

static void focus_preset(int sec)
{
    if (fo_running) { fo_running = 0; }
    fo_dur = sec;
    fo_rem_cs = (uint64_t)sec * 100;
    fo_done = 0;
    fo_paused = 0;
    alarm_save();
    serial_write("clock: focus preset ");
    serial_write_dec((uint64_t)sec);
    serial_write("\n");
}

static void focus_reset(void)
{
    fo_running = 0;
    fo_done = 0;
    fo_paused = 0;
    fo_rem_cs = (uint64_t)fo_dur * 100;
    alarm_save();
    serial_write("clock: focus reset\n");
}

static void focus_start_pause(void)
{
    if (fo_running) {
        uint64_t now = timer_ticks();
        fo_rem_cs = fo_end > now ? fo_end - now : 0;
        fo_running = 0;
        fo_paused = fo_rem_cs > 0;
        if (fo_rem_cs == 0) fo_done = 1;
        alarm_save();
        serial_write("clock: focus pause rem=");
        serial_write_dec(fo_rem_cs / 100);
        serial_write("\n");
        return;
    }
    if (fo_done || fo_rem_cs == 0) {
        fo_rem_cs = (uint64_t)fo_dur * 100;
        fo_done = 0;
    }
    fo_paused = 0;
    fo_end = timer_ticks() + fo_rem_cs;
    fo_running = 1;
    alarm_save();
    serial_write("clock: focus start dur=");
    serial_write_dec((uint64_t)fo_dur);
    serial_write(" rem=");
    serial_write_dec(fo_rem_cs / 100);
    serial_write("\n");
}

static void focus_tick_done(void)
{
    fo_running = 0;
    fo_paused = 0;
    fo_done = 1;
    fo_rem_cs = 0;
    fo_sessions++;
    audio_ui_beep(880, 250);
    serial_write("clock: alarm beep\n");
    serial_write("clock: focus done sessions=");
    serial_write_dec((uint64_t)fo_sessions);
    serial_write("\n");
    desktop_notify("Horloge", "Session de concentration terminée", -1);
    alarm_save();
}

static int weekday_monday0(void)
{
    int d = 1, mo = 1, y = 2026;
    rtc_today(&d, &mo, &y);
    int wd = rtc_weekday(y, mo, d);
    if (wd < 0) return -1;
    return (wd + 6) % 7;
}

/* Verification des alarmes, active meme fenetre fermee : le bureau appelle
 * clockwin_tick() a chaque trame, donc une alarme sonne et notifie comme dans
 * Windows. Une verification par seconde suffit (last_check) et last_key
 * empeche un second declenchement dans la meme minute. Renvoie 1 quand une
 * alarme vient de sonner (pour forcer un repaint). */
static int alarm_check(void)
{
    int force = 0;
    static uint64_t last_check;
    uint64_t tk = timer_ticks();
    if (tk - last_check < 100) return 0;
    last_check = tk;
    int h = 0, m = 0, s = 0, d = 1, mo = 1, y = 2026;
    rtc_now(&h, &m, &s);
    rtc_today(&d, &mo, &y);
    int wd = weekday_monday0();
    if (h < 0 || m < 0) return 0;
    if (snooze_on) {
        long sk = (long)(y * 372 + mo * 31 + d) * 1440L + h * 60 + m;
        if (h == snooze_h && m == snooze_m && sk != snooze_last_key) {
            snooze_on = 0;
            char nm[AL_NAME_MAX];
            copy_str(nm, AL_NAME_MAX, "Report");
            ring_start(h, m, nm);
            force = 1;
        }
    } else if (!ringing && wd >= 0) {
        for (int i = 0; i < alarm_n; i++) {
            struct alarm *a = &alarms[i];
            if (!a->on || a->h != h || a->m != m) continue;
            if (a->days != 0 && !(a->days & (1 << wd))) continue;
            long key = (long)(y * 372 + mo * 31 + d) * 1440L + h * 60 + m;
            if (a->last_key == key) continue;
            a->last_key = key;
            ring_start(a->h, a->m, a->name[0] ? a->name : "Alarme");
            force = 1;
            break;
        }
    }
    return force;
}

int clockwin_tick(void)
{
    if (!loaded_once) { alarm_load(); loaded_once = 1; }
    int force = alarm_check();
    if (!active) {
        ring_force = 0;
        return force;
    }
    ring_force = 0;
    if (fo_running && timer_ticks() >= fo_end) {
        focus_tick_done();
        return 1;
    }
    if (tm_running && timer_ticks() >= tm_end) {
        tm_running = 0;
        tm_rem_cs = 0;
        tm_done = 1;
        audio_ui_beep(880, 250);
        serial_write("clock: alarm beep\n");
        serial_write("clock: timer done\n");
        desktop_notify("Horloge", "Minuteur terminé", -1);
        return 1;
    }
    return sw_running || tm_running || force;
}

/* --- dessin : primitives de l'application ----------------------------- */

static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static void text_b(int x, int y, const char *s, uint32_t c) { gfx_text_ui_bold(x, y, s, c); }

static void card(int x, int y, int w, int h)
{
    gfx_round_rect(x, y, w, h, 8, C_EDGE);
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 7, C_CARD);
}

static void button(int x, int y, int w, int h, const char *label, int primary)
{
    if (primary) {
        gfx_round_rect(x, y, w, h, 6, C_ACCENT);
        int tw = gfx_text_ui_bold_width(label);
        gfx_text_ui_bold(x + (w - tw) / 2, y + (h - 14) / 2, label, C_ON_ACCENT);
    } else {
        gfx_round_rect(x, y, w, h, 6, C_EDGE);
        gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 5, C_CARD);
        int tw = gfx_text_ui_width(label);
        text(x + (w - tw) / 2, y + (h - 14) / 2, label, C_INK);
    }
}

static void icon_tinted(enum wc_icon id, int size, int x, int y, uint32_t col)
{
    if (wc_icon_is_mask(id)) gfx_blit_icon_tint(id, size, x, y, col);
    else gfx_blit_icon(id, size, x, y);
}

static void toggle_switch(int x, int y, int on)
{
    gfx_round_rect(x, y, 38, 20, 10, on ? C_ACCENT : C_TRACK);
    gfx_round_rect(x + (on ? 20 : 2), y + 2, 16, 16, 8, C_ON_ACCENT);
}

/* --- dessin : rail de navigation -------------------------------------- */

#define RAIL_W 150

static void draw_rail(int x, int y, int h)
{
    static const char *const labels[5] = {
        "Alarmes", "Horloge mondiale", "Minuteur", "Chronomètre", "Concentration"
    };
    static const enum wc_icon icons[5] = {
        WC_ICON_TRAY_BELL, WC_ICON_NETWORK_GLOBE, WC_ICON_CLOCK, WC_ICON_CALENDAR, WC_ICON_CLOCK
    };
    gfx_fill(x, y, RAIL_W, h, C_RAIL);
    gfx_fill(x + RAIL_W - 1, y, 1, h, C_EDGE);
    icon_tinted(WC_ICON_CLOCK, 24, x + 14, y + 14, C_INK);
    text_b(x + 46, y + 20, "Horloge", C_INK);
    for (int i = 0; i < 5; i++) {
        int ry = y + 74 + i * 44;
        int sel = tab == i;
        if (sel) {
            gfx_round_rect(x + 8, ry, RAIL_W - 16, 40, 6, C_ACCENT_SOFT);
            gfx_round_rect(x + 6, ry + 11, 3, 18, 1, C_ACCENT);
        }
        icon_tinted(icons[i], 16, x + 14, ry + 12, sel ? C_ACCENT : C_INK);
        if (sel) gfx_text_ui_bold(x + 34, ry + 13, labels[i], C_INK);
        else gfx_text_ui_ellipsis(x + 34, ry + 13, labels[i], RAIL_W - 38, C_INK);
    }
}

/* --- dessin : page Alarmes -------------------------------------------- */

static void draw_alarm_form(int x, int y)
{
    card(x, y, 420, 160);
    text_b(x + 16, y + 12, "Nouvelle alarme", C_INK);
    /* Apercu de l'heure saisie. */
    char tb[8];
    fmt_hm(tb, add_h, add_m);
    gfx_text_ui_big_scaled(x + 16, y + 34, tb, C_ACCENT, 160);
    int tdots = typed_n < 4 ? 4 - typed_n : 0;
    if (tdots > 0) {
        char hint[24]; int n = 0;
        hint[0] = '\0';
        pstr(hint, (int)sizeof hint, &n, "Saisissez HHMM");
        text(x + 150, y + 52, hint, C_MUTED);
    }
    /* Jours de repetition. */
    for (int i = 0; i < 7; i++) {
        int bx = x + 16 + i * 34, by = y + 72;
        int on = (add_days & (1 << i)) != 0;
        gfx_round_rect(bx, by, 28, 28, 14, on ? C_ACCENT : C_EDGE);
        if (!on) gfx_round_rect(bx + 1, by + 1, 26, 26, 13, C_CARD);
        int tw = gfx_text_ui_width(day_one[i]);
        text(bx + (28 - tw) / 2, by + 7, day_one[i], on ? C_ON_ACCENT : C_INK);
    }
    /* Champ nom. */
    int nx = x + 16, ny = y + 110;
    gfx_round_rect(nx, ny, 210, 26, 5, name_mode ? C_ACCENT : C_EDGE);
    gfx_round_rect(nx + 1, ny + 1, 208, 24, 4, C_CARD);
    if (add_name[0]) text(nx + 8, ny + 7, add_name, C_INK);
    else text(nx + 8, ny + 7, "Nom (optionnel)", C_MUTED);
    if (name_mode) gfx_fill(nx + 10 + gfx_text_ui_width(add_name), ny + 6, 1, 14, C_INK);
    button(x + 256, y + 110, 70, 26, "Annuler", 0);
    button(x + 334, y + 110, 70, 26, "Ajouter", 1);
    text(x + 16, y + 141, "Chiffres : heure   N : nom   Entrée : ajouter   Échap : annuler", C_MUTED);
}

static void draw_alarm_row(int x, int y, int i, const struct alarm *a)
{
    card(x, y, 420, 52);
    char tb[8], sub[48];
    fmt_hm(tb, a->h, a->m);
    int sn = 0; sub[0] = '\0';
    pstr(sub, (int)sizeof sub, &sn, a->name[0] ? a->name : "Alarme");
    pstr(sub, (int)sizeof sub, &sn, "  ·  ");
    char ds[40];
    days_summary(a->days, ds, (int)sizeof ds);
    pstr(sub, (int)sizeof sub, &sn, ds);
    gfx_text_ui_big(x + 16, y + 4, tb, a->on ? C_INK : C_MUTED);
    gfx_text_ui_ellipsis(x + 98, y + 9, sub, 220, C_MUTED);
    gfx_text_ui_ellipsis(x + 98, y + 27, a->on ? "Activée" : "Désactivée", 200,
                         a->on ? C_ACCENT : C_MUTED);
    toggle_switch(x + 344, y + 16, a->on);
    icon_tinted(WC_ICON_DELETE, 16, x + 396, y + 18, C_MUTED);
    (void)i;
}

static void draw_alarm_ring(int x, int y)
{
    gfx_round_rect(x, y, 420, 112, 10, C_ACCENT);
    gfx_round_rect(x + 1, y + 1, 418, 110, 9, C_CARD);
    char tb[16]; int n = 0;
    tb[0] = '\0';
    pstr(tb, (int)sizeof tb, &n, "Alarme ");
    char hm[8]; fmt_hm(hm, ring_h, ring_m);
    pstr(tb, (int)sizeof tb, &n, hm);
    gfx_text_ui_big(x + 18, y + 12, tb, C_INK);
    text(x + 18, y + 42, ring_name[0] ? ring_name : "Alarme", C_MUTED);
    button(x + 16, y + 70, 140, 28, "Reporter 5 min", 0);
    button(x + 168, y + 70, 90, 28, "Arrêter", 1);
}

static void draw_alarms(int x, int y, int w, int h)
{
    text_b(x, y + 20, "Alarmes", C_INK);
    text(x, y + 44, "Réveillez-vous en musique", C_MUTED);
    button(x + w - 140, y + 18, 140, 34, "+ Nouvelle alarme", 1);

    if (add_open) {
        draw_alarm_form(x, y + 64);
        int ry = y + 232;
        for (int i = 0; i < alarm_n && i < 3; i++, ry += 56) {
            if (ry + 50 > y + h - 8) break;
            draw_alarm_row(x, ry, i, &alarms[i]);
        }
        return;
    }
    int ry = y + 68;
    if (alarm_n == 0) {
        card(x, ry, w, 120);
        icon_tinted(WC_ICON_TRAY_BELL, 32, x + (w - 32) / 2, ry + 18, C_MUTED);
        int tw = gfx_text_ui_bold_width("Aucune alarme");
        text_b(x + (w - tw) / 2, ry + 60, "Aucune alarme", C_INK);
        const char *sub = "Cliquez sur « Nouvelle alarme » pour en ajouter une.";
        tw = gfx_text_ui_width(sub);
        text(x + (w - tw) / 2, ry + 82, sub, C_MUTED);
    } else {
        for (int i = 0; i < alarm_n && i < 6; i++, ry += 58) {
            if (ry + 52 > y + h - 26) break;
            draw_alarm_row(x, ry, i, &alarms[i]);
        }
    }
    text(x, y + h - 22, "A : nouvelle alarme   Q : fermer", C_MUTED);
}

/* --- dessin : page Horloge mondiale ----------------------------------- */

/* Aiguilles du cadran analogique : directions entieres (1000 = rayon),
 * 0 = midi, sens horaire, interpolees depuis les 12 directions de 30 deg. */
static void dial_dir(int i, int *dx, int *dy)
{
    static const int tx[12] = { 0, 500, 866, 1000, 866, 500, 0, -500, -866, -1000, -866, -500 };
    static const int ty[12] = { -1000, -866, -500, 0, 500, 866, 1000, 866, 500, 0, -500, -866 };
    i %= 60;
    if (i < 0) i += 60;
    int q = i / 5, r = i % 5, q2 = (q + 1) % 12;
    *dx = (tx[q] * (5 - r) + tx[q2] * r) / 5;
    *dy = (ty[q] * (5 - r) + ty[q2] * r) / 5;
}

static void dial_line(int cx, int cy, int idx, int len, int thick, uint32_t col)
{
    int dx, dy;
    dial_dir(idx, &dx, &dy);
    int ex = cx + dx * len / 1000, ey = cy + dy * len / 1000;
    int steps = len < 4 ? 4 : len * 2;
    for (int s = 0; s <= steps; s++) {
        int px = cx + (ex - cx) * s / steps;
        int py = cy + (ey - cy) * s / steps;
        gfx_fill(px - thick / 2, py - thick / 2, thick, thick, col);
    }
}

static void draw_dial(int cx, int cy, int r, int hh, int mm, int ss)
{
    /* Cadran : bord, 60 graduations (12 heures renforcees), chiffres cardinaux. */
    gfx_round_rect(cx - r - 2, cy - r - 2, 2 * r + 4, 2 * r + 4, r + 2, C_EDGE);
    gfx_round_rect(cx - r, cy - r, 2 * r, 2 * r, r, C_CARD);
    for (int i = 0; i < 60; i++) {
        int dx, dy;
        dial_dir(i, &dx, &dy);
        int major = (i % 5) == 0;
        int r1 = r - 3, r0 = major ? r - 9 : r - 6;
        int x0 = cx + dx * r0 / 1000, y0 = cy + dy * r0 / 1000;
        int x1 = cx + dx * r1 / 1000, y1 = cy + dy * r1 / 1000;
        if (major) gfx_fill(x0 - 1, y0 - 1, 3, 3, C_INK);
        else gfx_fill(x0, y0, 1, 1, C_MUTED);
        (void)x1; (void)y1;
    }
    static const char *const nums[4] = { "12", "3", "6", "9" };
    for (int k = 0; k < 4; k++) {
        int dx, dy;
        dial_dir(k * 15, &dx, &dy);
        int nx = cx + dx * (r - 16) / 1000, ny = cy + dy * (r - 16) / 1000;
        int tw = gfx_text_ui_width(nums[k]);
        text(nx - tw / 2, ny - 7, nums[k], C_MUTED);
    }
    int ha = ((hh % 12) * 60 + mm) % 720;      /* 0..719 demi-degres */
    int hi = ha / 12;                            /* index 0..59 (6 deg) */
    dial_line(cx, cy, hi, r - 18, 3, C_INK);
    dial_line(cx, cy, mm, r - 11, 2, C_INK);
    dial_line(cx, cy, ss, r - 7, 1, C_ACCENT);
    gfx_round_rect(cx - 3, cy - 3, 6, 6, 3, C_ACCENT);
}

static void draw_world(int x, int y, int w, int h)
{
    text_b(x, y + 20, "Horloge mondiale", C_INK);
    text(x, y + 44, "Votre heure et celles du monde", C_MUTED);
    int hot_add = 0;
    button(x + w - 36, y + 18, 36, 34, "+", 1);
    (void)hot_add;

    int hh = 0, mm = 0, ss = 0, dd = 1, mo = 1, yy = 2026;
    rtc_now(&hh, &mm, &ss);
    rtc_today(&dd, &mo, &yy);
    if (hh < 0) { hh = 0; mm = 0; ss = 0; }
    static const char *const months[12] = {
        "janvier", "février", "mars", "avril", "mai", "juin",
        "juillet", "août", "septembre", "octobre", "novembre", "décembre"
    };
    static const char *const wdays[7] = {
        "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"
    };

    card(x, y + 64, w, 84);
    char tb[12]; fmt_hms(tb, hh, mm, ss);
    gfx_text_ui_big_scaled(x + 16, y + 74, tb, C_INK, 200);
    /* Cadran analogique RTC dans la carte de l'heure locale. */
    {
        int dr = 36;
        int dcx = x + w - 16 - dr, dcy = y + 64 + 42;
        draw_dial(dcx, dcy, dr, hh, mm, ss);
        static int dial_last = -1;
        int ds = hh * 3600 + mm * 60 + ss;
        if (ds != dial_last) {
            dial_last = ds;
            serial_write("clock: dial time=");
            serial_write(tb);
            serial_write(" hour_deg=");
            serial_write_dec((uint64_t)((hh % 12) * 30 + mm / 2));
            serial_write(" minute_deg=");
            serial_write_dec((uint64_t)(mm * 6));
            serial_write(" second_deg=");
            serial_write_dec((uint64_t)(ss * 6));
            serial_write("\n");
        }
    }
    char date[64]; int dn = 0; date[0] = '\0';
    int wd = rtc_weekday(yy, mo, dd);
    if (wd >= 0 && wd < 7) { pstr(date, (int)sizeof date, &dn, wdays[wd]); pstr(date, (int)sizeof date, &dn, " "); }
    pint(date, (int)sizeof date, &dn, dd);
    pstr(date, (int)sizeof date, &dn, " ");
    if (mo >= 1 && mo <= 12) pstr(date, (int)sizeof date, &dn, months[mo - 1]);
    pstr(date, (int)sizeof date, &dn, " ");
    pint(date, (int)sizeof date, &dn, yy);
    text(x + 16, y + 122, date, C_MUTED);

    int ry = y + 162;
    for (int i = 0; i < city_n && i < 6; i++, ry += 45) {
        const struct city *c = &city_pool[cities[i]];
        card(x, ry, w, 40);
        text_b(x + 16, ry + 12, c->name, C_INK);
        int t = hh + c->off, day = 0;
        while (t < 0) { t += 24; day--; }
        while (t >= 24) { t -= 24; day++; }
        char hb[8]; fmt_hm(hb, t, mm);
        text_b(x + 242, ry + 12, hb, C_INK);
        char zb[12]; int zn = 0; zb[0] = '\0';
        if (c->off >= 0) pstr(zb, (int)sizeof zb, &zn, "+");
        pint(zb, (int)sizeof zb, &zn, c->off);
        pstr(zb, (int)sizeof zb, &zn, "h");
        text(x + 300, ry + 12, zb, C_MUTED);
        if (day != 0) text(x + 348, ry + 12, day > 0 ? "+1j" : "-1j", C_ACCENT);
        icon_tinted(WC_ICON_DELETE, 16, x + 392, ry + 12, C_MUTED);
    }

    if (picker_open) {
        card(x, y + 64, w, 360);
        text_b(x + 16, y + 78, "Ajouter une ville", C_INK);
        int j = 0;
        for (int i = 0; i < CITY_POOL_N && j < 8; i++) {
            if (city_present(i)) continue;
            int py = y + 108 + j * 38;
            if (py + 34 > y + 418) break;
            gfx_round_rect(x + 12, py, w - 24, 34, 5, C_SOFT);
            text(x + 24, py + 10, city_pool[i].name, C_INK);
            j++;
        }
        button(x + w - 96, y + 74, 80, 24, "Fermer", 0);
    } else {
        text(x, y + h - 22, "A : ajouter une ville   Q : fermer", C_MUTED);
    }
}

/* --- dessin : page Minuteur ------------------------------------------- */

static void draw_timer(int x, int y, int w, int h)
{
    text_b(x, y + 20, "Minuteur", C_INK);
    uint64_t rem = tm_running ? (tm_end > timer_ticks() ? tm_end - timer_ticks() : 0) : tm_rem_cs;
    char b[12]; fmt_timer(b, rem);
    const int pct = 260;
    int tw = gfx_text_ui_big_scaled_width(b, pct);
    gfx_text_ui_big_scaled(x + (w - tw) / 2, y + 66, b, tm_done ? C_ACCENT : C_INK, pct);

    /* Barre de progression arrondie. */
    gfx_round_rect(x, y + 146, w, 8, 4, C_TRACK);
    uint64_t tot = tm_total_cs ? tm_total_cs : rem;
    int fill = 0;
    if (tot > 0) {
        uint64_t done = tot > rem ? tot - rem : 0;
        fill = (int)((done * (uint64_t)w) / tot);
        if (tm_done) fill = w;
    }
    if (fill > 0) {
        if (fill < 8) fill = 8;
        gfx_round_rect(x, y + 146, fill, 8, 4, C_ACCENT);
    }
    const char *st = tm_done ? "Temps écoulé !" : (tm_running ? "En cours" : (tm_rem_cs ? "En pause" : "Prêt"));
    int sw = gfx_text_ui_width(st);
    text(x + (w - sw) / 2, y + 162, st, tm_done ? C_ACCENT : C_MUTED);

    static const char *const pnames[4] = { "1 min", "3 min", "5 min", "10 min" };
    static const int psecs[4] = { 60, 180, 300, 600 };
    for (int i = 0; i < 4; i++) {
        int bx = x + i * 107;
        button(bx, y + 186, 99, 36, pnames[i], 0);
        (void)psecs;
    }
    button(x, y + 234, 100, 34, "+1 min", 0);
    button(x + 108, y + 234, 96, 34, "+10 s", 0);
    button(x + 212, y + 234, 90, 34, "+5 s", 0);
    button(x + 310, y + 234, 110, 34, "RAZ", 0);
    button(x, y + 282, w, 42, tm_running ? "Pause" : "Démarrer", 1);
    text(x, y + h - 22, "Espace : démarrer/pause   R : RAZ   Q : fermer", C_MUTED);
}

/* --- dessin : page Chronometre ---------------------------------------- */

static void draw_stopwatch(int x, int y, int w, int h)
{
    text_b(x, y + 20, "Chronomètre", C_INK);
    char b[12]; fmt_sw(b, sw_elapsed());
    const int pct = 240;
    int tw = gfx_text_ui_big_scaled_width(b, pct);
    gfx_text_ui_big_scaled(x + (w - tw) / 2, y + 72, b, C_INK, pct);
    button(x, y + 144, 140, 40, sw_running ? "Arrêter" : "Démarrer", sw_running);
    button(x + 150, y + 144, 120, 40, "Tour", 0);
    button(x + 280, y + 144, 130, 40, "RAZ", 0);
    text(x, y + 204, "Tours", C_MUTED);
    uint64_t prev = 0;
    for (int i = 0; i < sw_lap_n && i < 6; i++) {
        card(x, y + 226 + i * 30, w, 26);
        char lap[12], tot[12];
        fmt_sw(lap, sw_laps[i] - prev);
        fmt_sw(tot, sw_laps[i]);
        prev = sw_laps[i];
        char lab[16]; int ln = 0; lab[0] = '\0';
        pstr(lab, (int)sizeof lab, &ln, "Tour ");
        pint(lab, (int)sizeof lab, &ln, i + 1);
        text(x + 12, y + 232 + i * 30, lab, C_INK);
        text_b(x + 150, y + 232 + i * 30, lap, C_INK);
        text(x + 270, y + 232 + i * 30, tot, C_MUTED);
    }
    if (sw_lap_n == 0) text(x, y + 232, "Aucun tour pour le moment.", C_MUTED);
    text(x, y + h - 22, "Espace : démarrer/arrêter   L : tour   R : RAZ   Q : fermer", C_MUTED);
}

/* --- dessin : page Concentration -------------------------------------- */

static void draw_focus(int x, int y, int w, int h)
{
    text_b(x, y + 20, "Concentration", C_INK);
    uint64_t rem = fo_running ? (fo_end > timer_ticks() ? fo_end - timer_ticks() : 0) : fo_rem_cs;
    char b[12]; fmt_timer(b, rem);
    const int pct = 260;
    int tw = gfx_text_ui_big_scaled_width(b, pct);
    gfx_text_ui_big_scaled(x + (w - tw) / 2, y + 62, b, fo_done ? C_ACCENT : C_INK, pct);
    gfx_round_rect(x, y + 136, w, 8, 4, C_TRACK);
    uint64_t tot = (uint64_t)fo_dur * 100;
    int fill = 0;
    if (tot > 0) {
        uint64_t done = tot > rem ? tot - rem : 0;
        fill = (int)((done * (uint64_t)w) / tot);
        if (fo_done) fill = w;
    }
    if (fill > 0) {
        if (fill < 8) fill = 8;
        gfx_round_rect(x, y + 136, fill, 8, 4, C_ACCENT);
    }
    const char *st = fo_done ? "Session terminée !" : (fo_running ? "En cours" : (fo_paused ? "En pause" : "Prêt"));
    int sw = gfx_text_ui_width(st);
    text(x + (w - sw) / 2, y + 152, st, fo_done ? C_ACCENT : C_MUTED);
    char sb[48]; int sn = 0; sb[0] = '\0';
    pstr(sb, (int)sizeof sb, &sn, "Sessions terminées : ");
    pint(sb, (int)sizeof sb, &sn, fo_sessions);
    text(x + (w - gfx_text_ui_width(sb)) / 2, y + 172, sb, C_MUTED);

    static const char *const pnames[3] = { "15 min", "25 min", "45 min" };
    static const int psecs[3] = { 900, 1500, 2700 };
    for (int i = 0; i < 3; i++) {
        int bx = x + i * 146;
        button(bx, y + 202, 136, 34, pnames[i], 0);
        (void)psecs;
    }
    button(x, y + 250, w, 42, fo_running ? "Pause" : (fo_paused ? "Reprendre" : "Démarrer"), 1);
    button(x, y + 304, 110, 34, "RAZ", 0);
    text(x, y + h - 22, "Espace : démarrer/pause   R : RAZ   Q : fermer", C_MUTED);
}

/* --- point d'entree dessin -------------------------------------------- */

void clockwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    palette();
    gfx_fill(x, y, w, h, C_BG);
    draw_rail(x, y, h);
    int cx = x + RAIL_W + 24;
    int cw = w - RAIL_W - 48;
    if (cw < 200) cw = w - RAIL_W - 16;
    int ch = h;
    switch (tab) {
        case TAB_WORLD: draw_world(cx, y, cw, ch); break;
        case TAB_TIMER: draw_timer(cx, y, cw, ch); break;
        case TAB_STOP:  draw_stopwatch(cx, y, cw, ch); break;
        case TAB_FOCUS: draw_focus(cx, y, cw, ch); break;
        default:        draw_alarms(cx, y, cw, ch); break;
    }
    if (ringing) draw_alarm_ring(cx, y + 60);
}

/* --- souris ----------------------------------------------------------- */

static int in_rect(int px, int py, int rx, int ry, int rw, int rh)
{
    return px >= rx && px < rx + rw && py >= ry && py < ry + rh;
}

static void select_tab(int t)
{
    if (tab == t) return;
    tab = t;
    add_open = 0;
    name_mode = 0;
    picker_open = 0;
    if (t == TAB_ALARM) {
        serial_write("clock: tab alarms\n");
        log_now_alarm();
    } else if (t == TAB_WORLD) serial_write("clock: tab world\n");
    else if (t == TAB_TIMER) serial_write("clock: tab timer\n");
    else if (t == TAB_STOP) serial_write("clock: tab stopwatch\n");
    else if (t == TAB_FOCUS) serial_write("clock: tab focus\n");
}

static void open_add_form(void)
{
    add_open = 1;
    add_h = 7; add_m = 0; add_days = 0; typed_n = 0;
    add_name[0] = '\0';
    name_mode = 0;
    serial_write("clock: alarm new\n");
    log_now_alarm();
}

void clockwin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    (void)w;
    int cx = mx - x, cy = my - y;
    int rx = RAIL_W + 24;          /* debut de la colonne de contenu */
    int cw = 420;
    int right = rx + cw;

    /* Sonnerie : les deux boutons sont au-dessus de tout le reste. */
    if (ringing) {
        if (in_rect(cx, cy, rx + 16, 130, 140, 28)) {
            int hh = 0, mm = 0, ss = 0;
            rtc_now(&hh, &mm, &ss);
            if (hh < 0) hh = 0;
            if (mm < 0) mm = 0;
            int t = hh * 60 + mm + 5;
            t %= 1440;
            snooze_h = t / 60; snooze_m = t % 60;
            snooze_on = 1;
            snooze_last_key = -1;
            ringing = 0;
            serial_write("clock: alarm snooze 5 ");
            ser_hm(snooze_h, snooze_m);
            serial_write("\n");
            return;
        }
        if (in_rect(cx, cy, rx + 168, 130, 90, 28)) {
            ringing = 0;
            serial_write("clock: alarm stop\n");
            return;
        }
        return;
    }

    /* Rail de navigation. */
    if (cx < RAIL_W) {
        for (int i = 0; i < 5; i++) {
            if (in_rect(cx, cy, 8, 74 + i * 44, RAIL_W - 16, 40)) {
                select_tab(i);
                return;
            }
        }
        return;
    }

    if (cx < rx - 8 || cx > right + 8) return;

    if (tab == TAB_ALARM) {
        if (add_open) {
            int fy = 64;
            for (int i = 0; i < 7; i++) {
                if (in_rect(cx, cy, rx + 16 + i * 34, fy + 72, 28, 28)) {
                    add_days ^= (1 << i);
                    serial_write("clock: alarm days ");
                    serial_write_dec((uint64_t)add_days);
                    serial_write("\n");
                    return;
                }
            }
            if (in_rect(cx, cy, rx + 16, fy + 110, 210, 26)) {
                name_mode = 1;
                return;
            }
            if (in_rect(cx, cy, rx + 256, fy + 110, 70, 26)) {
                add_open = 0; name_mode = 0;
                serial_write("clock: alarm cancel\n");
                return;
            }
            if (in_rect(cx, cy, rx + 334, fy + 110, 70, 26)) {
                if (typed_n == 4 && add_h >= 0 && add_h < 24 && add_m >= 0 && add_m < 60) alarm_add();
                else serial_write("clock: alarm invalid\n");
                return;
            }
            return;
        }
        if (in_rect(cx, cy, right - 140, 18, 140, 34)) { open_add_form(); return; }
        int ry = 68;
        for (int i = 0; i < alarm_n && i < 6; i++, ry += 58) {
            if (ry + 52 > h - 26) break;
            if (in_rect(cx, cy, rx + 344, ry + 16, 38, 20) ||
                in_rect(cx, cy, rx, ry, 340, 52)) {
                alarm_toggle(i);
                return;
            }
            if (in_rect(cx, cy, rx + 388, ry + 10, 28, 32)) {
                alarm_delete(i);
                return;
            }
        }
        return;
    }

    if (tab == TAB_WORLD) {
        if (picker_open) {
            if (in_rect(cx, cy, right - 96, 74, 80, 24)) { picker_open = 0; return; }
            int j = 0;
            for (int i = 0; i < CITY_POOL_N && j < 8; i++) {
                if (city_present(i)) continue;
                int py = 108 + j * 38;
                if (py + 34 > 418) break;
                if (in_rect(cx, cy, rx + 12, py, cw - 24, 34)) {
                    picker_open = 0;
                    city_add(i);
                    return;
                }
                j++;
            }
            return;
        }
        if (in_rect(cx, cy, right - 36, 18, 36, 34)) {
            picker_open = 1;
            serial_write("clock: city picker open\n");
            return;
        }
        int ry = 162;
        for (int i = 0; i < city_n && i < 6; i++, ry += 45) {
            if (in_rect(cx, cy, rx + 384, ry + 6, 32, 32)) {
                city_remove(i);
                return;
            }
        }
        return;
    }

    if (tab == TAB_TIMER) {
        for (int i = 0; i < 4; i++) {
            if (in_rect(cx, cy, rx + i * 107, 186, 99, 36)) {
                static const int psecs[4] = { 60, 180, 300, 600 };
                tm_preset(psecs[i]);
                return;
            }
        }
        if (in_rect(cx, cy, rx, 234, 100, 34)) { tm_adjust(6000, 60); return; }
        if (in_rect(cx, cy, rx + 108, 234, 96, 34)) { tm_adjust(1000, 10); return; }
        if (in_rect(cx, cy, rx + 212, 234, 90, 34)) { tm_adjust(500, 5); return; }
        if (in_rect(cx, cy, rx + 310, 234, 110, 34)) { tm_reset(); return; }
        if (in_rect(cx, cy, rx, 282, cw, 42)) { tm_start_stop(); return; }
        return;
    }

    if (tab == TAB_STOP) {
        if (in_rect(cx, cy, rx, 144, 140, 40)) { sw_toggle(); return; }
        if (in_rect(cx, cy, rx + 150, 144, 120, 40)) { sw_lap(); return; }
        if (in_rect(cx, cy, rx + 280, 144, 130, 40)) { sw_reset(); return; }
        return;
    }

    if (tab == TAB_FOCUS) {
        static const int fsecs[3] = { 900, 1500, 2700 };
        for (int i = 0; i < 3; i++) {
            if (in_rect(cx, cy, rx + i * 146, 202, 136, 34)) { focus_preset(fsecs[i]); return; }
        }
        if (in_rect(cx, cy, rx, 250, cw, 42)) { focus_start_pause(); return; }
        if (in_rect(cx, cy, rx, 304, 110, 34)) { focus_reset(); return; }
        return;
    }
}

/* --- clavier ---------------------------------------------------------- */

static int is_enter(int ch) { return ch == 13 || ch == 10 || ch == '\r' || ch == '\n'; }
static int is_back(int ch) { return ch == 8 || ch == 127; }

static void add_update_time(void)
{
    int h = 0, m = 0;
    if (typed_n >= 1) h = typed[0] - '0';
    if (typed_n >= 2) h = h * 10 + (typed[1] - '0');
    if (typed_n >= 3) m = typed[2] - '0';
    if (typed_n >= 4) m = m * 10 + (typed[3] - '0');
    if (h < 24) add_h = h;
    if (m < 60) add_m = m;
}

void clockwin_key(int ch)
{
    if (!active) return;

    if (add_open) {
        if (name_mode) {
            if (is_enter(ch)) { name_mode = 0; return; }
            if (ch == 27) { name_mode = 0; return; }
            if (is_back(ch)) {
                int n = 0;
                while (add_name[n]) n++;
                if (n > 0) add_name[n - 1] = '\0';
                return;
            }
            int n = 0;
            while (add_name[n]) n++;
            if (n < AL_NAME_MAX - 1 && ch >= 32 && ch < 127) {
                add_name[n] = (char)ch;
                add_name[n + 1] = '\0';
            }
            return;
        }
        if (ch >= '0' && ch <= '9') {
            if (typed_n < 4) {
                typed[typed_n++] = (char)ch;
                add_update_time();
            }
            return;
        }
        if (is_back(ch)) {
            if (typed_n > 0) typed_n--;
            /* Retaper l'heure depuis un etat partiel reste lisible. */
            if (typed_n < 2) add_h = 0;
            if (typed_n < 4) add_m = 0;
            if (typed_n >= 1) add_update_time();
            return;
        }
        if (ch == 'n' || ch == 'N') { name_mode = 1; return; }
        if (ch == 27) {
            add_open = 0; name_mode = 0;
            serial_write("clock: alarm cancel\n");
            return;
        }
        if (is_enter(ch)) {
            if (typed_n == 4 && add_h >= 0 && add_h < 24 && add_m >= 0 && add_m < 60) alarm_add();
            else serial_write("clock: alarm invalid\n");
            return;
        }
        return;
    }

    if (ch == 'q' || ch == 'Q') { clockwin_close(); return; }
    if (ch == '1') { select_tab(TAB_ALARM); return; }
    if (ch == '2') { select_tab(TAB_WORLD); return; }
    if (ch == '3') { select_tab(TAB_TIMER); return; }
    if (ch == '4') { select_tab(TAB_STOP); return; }
    if (ch == '5') { select_tab(TAB_FOCUS); return; }

    if (tab == TAB_ALARM) {
        if (ch == 'a' || ch == 'A') open_add_form();
        return;
    }
    if (tab == TAB_WORLD) {
        if (ch == 'a' || ch == 'A') {
            picker_open = 1;
            serial_write("clock: city picker open\n");
        } else if (ch == 27) picker_open = 0;
        return;
    }
    if (tab == TAB_TIMER) {
        if (ch == ' ') tm_start_stop();
        else if (ch == 'r' || ch == 'R') tm_reset();
        else if (ch == '+') tm_adjust(6000, 60);
        else if (ch == '-') {
            if (!tm_running && tm_rem_cs >= 1000) { tm_rem_cs -= 1000; }
        }
        return;
    }
    if (tab == TAB_STOP) {
        if (ch == ' ') sw_toggle();
        else if (ch == 'l' || ch == 'L') sw_lap();
        else if (ch == 'r' || ch == 'R') sw_reset();
        return;
    }
    if (tab == TAB_FOCUS) {
        if (ch == ' ') focus_start_pause();
        else if (ch == 'r' || ch == 'R') focus_reset();
        return;
    }
}
