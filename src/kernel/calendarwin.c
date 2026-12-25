/* WindClone — Calendrier.
 *
 * Month grid driven by the RTC, event list per day, inline add form with
 * title / date / time and a reminder pushed to the notification centre when
 * the event's minute arrives. Events persist in /Calendar/events.txt.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "calendarwin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "rtc.h"
#include "vfs.h"
#include "state.h"
#include "desktop.h"

#define CAL_MAX 40
struct cal_event {
    char date[11];   /* YYYY-MM-DD */
    char time[6];    /* HH:MM */
    char title[44];
    int reminded;
};
static struct cal_event evs[CAL_MAX];
static int ev_count;
static int loaded;

static int active;
static int vy, vm;               /* viewed month */
static int sy, sm, sd;           /* selected day */
static int add_open;
static int field;                /* 0 title, 1 date, 2 time */
static char f_title[44];
static char f_date[11];
static char f_time[6];
static char note[96];

#define C_INK    gfx_rgb(0x1A, 0x1A, 0x1A)
#define C_MUTED  gfx_rgb(0x5C, 0x5C, 0x5C)
#define C_ACCENT gfx_rgb(0x00, 0x67, 0xC0)
#define C_CARD   gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_EDGE   gfx_rgb(0xDD, 0xE1, 0xE6)
#define C_SOFT   gfx_rgb(0xF3, 0xF6, 0xFA)

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void dc2(char *b, int v) { b[0] = (char)('0' + (v / 10) % 10); b[1] = (char)('0' + v % 10); }
static void dc4(char *b, int v)
{
    b[0] = (char)('0' + (v / 1000) % 10); b[1] = (char)('0' + (v / 100) % 10);
    b[2] = (char)('0' + (v / 10) % 10); b[3] = (char)('0' + v % 10);
}
static void fmt_date(char *out, int y, int m, int d)
{
    dc4(out, y); out[4] = '-'; dc2(out + 5, m); out[7] = '-'; dc2(out + 8, d); out[10] = '\0';
}
static void today(int *y, int *m, int *d)
{
    int dd = 1, mo = 1, yy = 2026;
    rtc_today(&dd, &mo, &yy);
    *y = yy; *m = mo; *d = dd;
}

static void cal_save(void)
{
    char buf[4096];
    int o = 0;
    for (int i = 0; i < ev_count; i++) {
        const char *parts[3] = { evs[i].date, evs[i].time, evs[i].title };
        for (int p = 0; p < 3; p++) {
            if (p) { if (o < 4090) buf[o++] = '|'; }
            for (int k = 0; parts[p][k] && o < 4090; k++) buf[o++] = parts[p][k];
        }
        if (o < 4090) buf[o++] = '\n';
    }
    buf[o] = '\0';
    vfs_mkdir("/Calendar");
    if (state_save("/Calendar/events.txt", buf, o) == 0) {
        serial_write("calendar: saved ");
        serial_write_dec((uint64_t)ev_count);
        serial_write(" events\n");
    } else {
        serial_write("calendar: save failed\n");
    }
}

static void cal_load(void)
{
    if (loaded) return;
    loaded = 1;
    char buf[4096];
    int n = state_load("/Calendar/events.txt", buf, (int)sizeof buf);
    if (n <= 0) return;
    int i = 0;
    while (i < n && ev_count < CAL_MAX) {
        char line[128]; int l = 0;
        while (i < n && buf[i] != '\n' && l < 120) line[l++] = buf[i++];
        if (i < n && buf[i] == '\n') i++;
        line[l] = '\0';
        char *p1 = NULL, *p2 = NULL;
        for (int k = 0; k < l; k++) {
            if (line[k] == '|' && !p1) { p1 = &line[k]; line[k] = '\0'; }
            else if (line[k] == '|' && !p2) { p2 = &line[k]; line[k] = '\0'; }
        }
        if (!p1 || !p2) continue;
        struct cal_event *e = &evs[ev_count];
        scopy(e->date, (int)sizeof e->date, line);
        scopy(e->time, (int)sizeof e->time, p1 + 1);
        scopy(e->title, (int)sizeof e->title, p2 + 1);
        e->reminded = 0;
        ev_count++;
    }
    if (ev_count) {
        serial_write("calendar: loaded ");
        serial_write_dec((uint64_t)ev_count);
        serial_write(" events\n");
    }
}

void calendarwin_open(void)
{
    active = 1;
    add_open = 0;
    field = 0;
    note[0] = '\0';
    today(&sy, &sm, &sd);
    vy = sy; vm = sm;
    cal_load();
    serial_write("calendar: opened\n");
}
int calendarwin_active(void) { return active; }
void calendarwin_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("calendar: closed\n");
}

static int days_in_month(int y, int m)
{
    int d = rtc_month_days(y, m);
    if (d < 28 || d > 31) {
        static const int md[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
        d = md[(m - 1) % 12];
        if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) d = 29;
    }
    return d;
}

static void month_move(int delta)
{
    vm += delta;
    if (vm < 1) { vm = 12; vy--; }
    if (vm > 12) { vm = 1; vy++; }
    serial_write("calendar: month ");
    serial_write_dec((uint64_t)vm);
    serial_write(" ");
    serial_write_dec((uint64_t)vy);
    serial_write("\n");
}

static int day_has_event(int y, int m, int d)
{
    char ds[11]; fmt_date(ds, y, m, d);
    for (int i = 0; i < ev_count; i++)
        if (strcmp(evs[i].date, ds) == 0) return 1;
    return 0;
}

static void add_event(void)
{
    if (!f_title[0] || strlen(f_date) != 10 || strlen(f_time) != 5) {
        serial_write("calendar: invalid event\n");
        scopy(note, (int)sizeof note, "Titre, date AAAA-MM-JJ et heure HH:MM requis.");
        return;
    }
    if (ev_count >= CAL_MAX) {
        serial_write("calendar: invalid event full\n");
        return;
    }
    struct cal_event *e = &evs[ev_count++];
    scopy(e->date, (int)sizeof e->date, f_date);
    scopy(e->time, (int)sizeof e->time, f_time);
    scopy(e->title, (int)sizeof e->title, f_title);
    e->reminded = 0;
    serial_write("calendar: event added ");
    serial_write(e->title);
    serial_write(" ");
    serial_write(e->date);
    serial_write(" ");
    serial_write(e->time);
    serial_write("\n");
    scopy(note, (int)sizeof note, "Evenement ajoute.");
    add_open = 0;
    cal_save();
}

static void open_form(void)
{
    add_open = 1;
    field = 0;
    f_title[0] = '\0';
    fmt_date(f_date, sy, sm, sd);
    int hh = 0, mm = 0, ss = 0;
    rtc_now(&hh, &mm, &ss);
    dc2(f_time, hh); f_time[2] = ':'; dc2(f_time + 3, mm); f_time[5] = '\0';
    serial_write("calendar: add form\n");
}

int calendarwin_tick(void)
{
    if (!active) return 0;
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    today(&y, &m, &d);
    rtc_now(&hh, &mm, &ss);
    char ds[11], ts[6];
    fmt_date(ds, y, m, d);
    dc2(ts, hh); ts[2] = ':'; dc2(ts + 3, mm); ts[5] = '\0';
    int notify = 0;
    for (int i = 0; i < ev_count; i++) {
        if (evs[i].reminded) continue;
        /* Fire at the event's minute, or catch up if the UI was still busy
         * when that minute rolled over. */
        if (strcmp(evs[i].date, ds) == 0 && strcmp(evs[i].time, ts) <= 0) {
            evs[i].reminded = 1;
            serial_write("calendar: reminder ");
            serial_write(evs[i].title);
            serial_write(" ");
            serial_write(evs[i].date);
            serial_write(" ");
            serial_write(evs[i].time);
            serial_write("\n");
            char msg[64]; int n = 0;
            const char *pre = "Evenement a ";
            while (*pre && n < 50) msg[n++] = *pre++;
            for (int k = 0; evs[i].time[k] && n < 60; k++) msg[n++] = evs[i].time[k];
            msg[n++] = ' '; msg[n++] = '-'; msg[n++] = ' ';
            for (int k = 0; evs[i].title[k] && n < 62; k++) msg[n++] = evs[i].title[k];
            msg[n] = '\0';
            desktop_notify("Calendrier", msg, -1);
            notify = 1;
        }
    }
    return notify;
}

static const char *const month_names[12] = {
    "Janvier", "Fevrier", "Mars", "Avril", "Mai", "Juin",
    "Juillet", "Aout", "Septembre", "Octobre", "Novembre", "Decembre"
};

static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }

static int in_rect(int px, int py, int rx, int ry, int rw, int rh)
{
    return px >= rx && px < rx + rw && py >= ry && py < ry + rh;
}

void calendarwin_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w; (void)h;
    if (!active) return;
    int cx = mx - x, cy = my - y;
    if (add_open) {
        if (in_rect(cx, cy, 24, 330, 300, 32)) { field = 0; return; }
        if (in_rect(cx, cy, 336, 330, 120, 32)) { field = 1; return; }
        if (in_rect(cx, cy, 468, 330, 124, 32)) { field = 2; return; }
        if (in_rect(cx, cy, 24, 374, 140, 34)) { add_event(); return; }
        if (in_rect(cx, cy, 176, 374, 100, 34)) {
            add_open = 0;
            serial_write("calendar: add cancelled\n");
            return;
        }
        return;
    }
    if (in_rect(cx, cy, 400, 32, 36, 30)) { month_move(-1); return; }
    if (in_rect(cx, cy, 442, 32, 36, 30)) { month_move(1); return; }
    if (in_rect(cx, cy, 486, 32, 120, 30)) { open_form(); return; }
    /* Day grid: 7 columns, 6 rows, starting at (24, 84). */
    if (in_rect(cx, cy, 24, 84, 560, 240)) {
        int col = (cx - 24) / 80;
        int row = (cy - 84) / 40;
        if (col >= 0 && col < 7 && row >= 0 && row < 6) {
            int first = rtc_weekday(vy, vm, 1);
            if (first < 0 || first > 6) first = 0;
            int day = row * 7 + col - first + 1;
            int dim = days_in_month(vy, vm);
            if (day >= 1 && day <= dim) {
                sy = vy; sm = vm; sd = day;
                char ds[11]; fmt_date(ds, sy, sm, sd);
                serial_write("calendar: selected ");
                serial_write(ds);
                serial_write("\n");
            }
        }
    }
}

void calendarwin_key(int ch)
{
    if (!active) return;
    if (add_open) {
        if (ch == 27) { add_open = 0; serial_write("calendar: add cancelled\n"); return; }
        if (ch == '\t') { field = (field + 1) % 3; return; }
        if (ch == '\n' || ch == '\r') { add_event(); return; }
        if (ch == '\b' || ch == 127) {
            char *f = field == 0 ? f_title : (field == 1 ? f_date : f_time);
            int n = (int)strlen(f);
            if (n > 0) f[n - 1] = '\0';
            return;
        }
        if (ch >= 32 && ch < 127) {
            char *f = field == 0 ? f_title : (field == 1 ? f_date : f_time);
            int cap = field == 0 ? (int)sizeof f_title : (field == 1 ? (int)sizeof f_date : (int)sizeof f_time);
            int n = (int)strlen(f);
            if (n < cap - 1) { f[n] = (char)ch; f[n + 1] = '\0'; }
        }
        return;
    }
    if (ch == 'q' || ch == 'Q') { calendarwin_close(); return; }
    if (ch == 'n' || ch == 'N') { month_move(1); return; }
    if (ch == 'p' || ch == 'P') { month_move(-1); return; }
    if (ch == 'a' || ch == 'A') { open_form(); return; }
    if (ch == 't' || ch == 'T') {
        today(&sy, &sm, &sd);
        vy = sy; vm = sm;
        serial_write("calendar: today\n");
    }
}

void calendarwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, C_SOFT);
    text(x + 24, y + 10, "Calendrier", C_INK);
    text(x + 24, y + 30, month_names[(vm - 1) % 12], C_INK);
    char yr[8]; dc4(yr, vy); yr[4] = '\0';
    int mw = gfx_text_ui_width(month_names[(vm - 1) % 12]);
    text(x + 30 + mw, y + 30, yr, C_MUTED);

    gfx_round_rect(x + 400, y + 28, 36, 30, 6, C_CARD);
    gfx_round_rect(x + 400, y + 28, 36, 30, 6, C_EDGE);
    text(x + 413, y + 35, "<", C_INK);
    gfx_round_rect(x + 442, y + 28, 36, 30, 6, C_CARD);
    gfx_round_rect(x + 442, y + 28, 36, 30, 6, C_EDGE);
    text(x + 455, y + 35, ">", C_INK);
    gfx_round_rect(x + 486, y + 28, 120, 30, 6, C_ACCENT);
    text(x + 498, y + 35, "+ Ajouter", gfx_rgb(0xFF, 0xFF, 0xFF));

    static const char *const wd[7] = { "D", "L", "M", "M", "J", "V", "S" };
    for (int c = 0; c < 7; c++) text(x + 24 + c * 80 + 36, y + 64, wd[c], C_MUTED);

    int first = rtc_weekday(vy, vm, 1);
    if (first < 0 || first > 6) first = 0;
    int dim = days_in_month(vy, vm);
    int ty = 0, tm = 0, td = 0;
    today(&ty, &tm, &td);
    for (int row = 0; row < 6; row++) {
        for (int col = 0; col < 7; col++) {
            int day = row * 7 + col - first + 1;
            if (day < 1 || day > dim) continue;
            int bx = x + 24 + col * 80, by = y + 84 + row * 40;
            int sel = (vy == sy && vm == sm && day == sd);
            int is_today = (vy == ty && vm == tm && day == td);
            gfx_round_rect(bx + 2, by + 2, 76, 36, 8, sel ? C_ACCENT : C_CARD);
            gfx_round_rect(bx + 2, by + 2, 76, 36, 8, sel ? C_ACCENT : C_EDGE);
            gfx_round_rect(bx + 3, by + 3, 74, 34, 7, sel ? C_ACCENT : C_CARD);
            char db[4]; int n = 0;
            if (day >= 10) db[n++] = (char)('0' + day / 10);
            db[n++] = (char)('0' + day % 10);
            db[n] = '\0';
            text(bx + 12, by + 12, db, sel ? gfx_rgb(0xFF, 0xFF, 0xFF) : (is_today ? C_ACCENT : C_INK));
            if (day_has_event(vy, vm, day))
                gfx_fill(bx + 58, by + 18, 6, 6, sel ? gfx_rgb(0xFF, 0xFF, 0xFF) : C_ACCENT);
        }
    }

    if (add_open) {
        text(x + 24, y + 310, "Nouvel evenement (Entree : enregistrer, Echap : annuler, Tab : champ)", C_MUTED);
        int fx[3] = { 24, 336, 468 }, fw[3] = { 300, 120, 124 };
        const char *fv[3] = { f_title, f_date, f_time };
        const char *ph[3] = { "Titre", "AAAA-MM-JJ", "HH:MM" };
        for (int i = 0; i < 3; i++) {
            gfx_round_rect(x + fx[i], y + 330, fw[i], 32, 6, C_CARD);
            gfx_round_rect(x + fx[i], y + 330, fw[i], 32, 6, field == i ? C_ACCENT : C_EDGE);
            gfx_round_rect(x + fx[i] + 1, y + 331, fw[i] - 2, 30, 5, C_CARD);
            text(x + fx[i] + 8, y + 339, fv[i][0] ? fv[i] : ph[i], fv[i][0] ? C_INK : C_MUTED);
        }
        gfx_round_rect(x + 24, y + 370, 140, 34, 6, C_ACCENT);
        text(x + 56, y + 380, "Enregistrer", gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_round_rect(x + 176, y + 370, 100, 34, 6, C_CARD);
        gfx_round_rect(x + 176, y + 370, 100, 34, 6, C_EDGE);
        text(x + 196, y + 380, "Annuler", C_INK);
    }

    int ly = y + 428;
    char ds[11]; fmt_date(ds, sy, sm, sd);
    text(x + 24, ly, "Evenements du ", C_MUTED);
    int off = 24 + gfx_text_ui_width("Evenements du ");
    text(x + off, ly, ds, C_INK);
    int shown = 0;
    for (int i = 0; i < ev_count && shown < 3; i++) {
        if (strcmp(evs[i].date, ds) != 0) continue;
        char line[80]; int n = 0;
        for (int k = 0; evs[i].time[k]; k++) line[n++] = evs[i].time[k];
        line[n++] = ' '; line[n++] = '-'; line[n++] = ' ';
        for (int k = 0; evs[i].title[k] && n < 76; k++) line[n++] = evs[i].title[k];
        line[n] = '\0';
        text(x + 24, ly + 18 + shown * 18, line, C_INK);
        shown++;
    }
    if (shown == 0) text(x + 24, ly + 18, "Aucun evenement ce jour.", C_MUTED);
    if (note[0]) text(x + 330, ly, note, C_ACCENT);
    text(x + 24, y + h - 24, "Clic : selectionner un jour  P/N : mois  A : ajouter  T : aujourd'hui  Q : fermer", C_MUTED);
}
