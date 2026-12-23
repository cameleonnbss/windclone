/* WindClone — Horloge : heure mondiale, chronometre et minuteur.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "clockwin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "rtc.h"
#include "timer.h"
#include "audio.h"
#include "desktop.h"

static int active;
static int tab;                 /* 0 world, 1 stopwatch, 2 timer */

/* Stopwatch, in 100 Hz timer ticks (1 tick = 1 centisecond). */
static int sw_running;
static uint64_t sw_start, sw_acc;
static uint64_t sw_laps[6];
static int sw_lap_n;

/* Timer. */
static int tm_running;
static uint64_t tm_end;
static uint64_t tm_rem_cs;
static int tm_done;

#define C_INK    gfx_rgb(0x1A, 0x1A, 0x1A)
#define C_MUTED  gfx_rgb(0x5C, 0x5C, 0x5C)
#define C_ACCENT gfx_rgb(0x00, 0x67, 0xC0)
#define C_CARD   gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_EDGE   gfx_rgb(0xDD, 0xE1, 0xE6)
#define C_SOFT   gfx_rgb(0xF3, 0xF6, 0xFA)

static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }

static void put2(char *d, int v) { d[0] = (char)('0' + (v / 10) % 10); d[1] = (char)('0' + v % 10); }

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
    int mm = (int)(sec / 60);
    int ss = (int)(sec % 60);
    put2(out, mm); out[2] = ':'; put2(out + 3, ss); out[5] = '\0';
}

void clockwin_open(void)
{
    active = 1;
    tab = 0;
    sw_running = 0; sw_acc = 0; sw_start = 0; sw_lap_n = 0;
    tm_running = 0; tm_rem_cs = 0; tm_done = 0;
    serial_write("clock: opened\n");
}
int clockwin_active(void) { return active; }
void clockwin_close(void)
{
    if (!active) return;
    active = 0;
    sw_running = 0;
    tm_running = 0;
    serial_write("clock: closed\n");
}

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
        tm_end = timer_ticks() + tm_rem_cs;
        tm_running = 1;
        serial_write("clock: timer start ");
        serial_write_dec(tm_rem_cs / 100);
        serial_write(" s\n");
    }
}

int clockwin_tick(void)
{
    if (!active) return 0;
    if (tm_running && timer_ticks() >= tm_end) {
        tm_running = 0;
        tm_rem_cs = 0;
        tm_done = 1;
        audio_ui_beep(880, 250);
        serial_write("clock: alarm beep\n");
        serial_write("clock: timer done\n");
        desktop_notify("Horloge", "Minuteur termine", -1);
        return 1;
    }
    return sw_running || tm_running;
}

static int in_rect(int px, int py, int rx, int ry, int rw, int rh)
{
    return px >= rx && px < rx + rw && py >= ry && py < ry + rh;
}

void clockwin_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w; (void)h;
    if (!active) return;
    int cx = mx - x, cy = my - y;
    if (cy >= 16 && cy < 52) {
        int t = -1;
        if (in_rect(cx, cy, 24, 16, 160, 36)) t = 0;
        else if (in_rect(cx, cy, 204, 16, 160, 36)) t = 1;
        else if (in_rect(cx, cy, 384, 16, 160, 36)) t = 2;
        if (t >= 0) {
            tab = t;
            serial_write(t == 0 ? "clock: tab world\n" : (t == 1 ? "clock: tab stopwatch\n" : "clock: tab timer\n"));
            return;
        }
        return;
    }
    if (tab == 1) {
        if (in_rect(cx, cy, 24, 150, 150, 40)) sw_toggle();
        else if (in_rect(cx, cy, 190, 150, 130, 40)) sw_lap();
        else if (in_rect(cx, cy, 336, 150, 130, 40)) sw_reset();
    } else if (tab == 2) {
        if (in_rect(cx, cy, 24, 160, 100, 40)) {
            if (!tm_running) tm_rem_cs += 6000;
            serial_write("clock: timer plus 60\n");
        } else if (in_rect(cx, cy, 134, 160, 100, 40)) {
            if (!tm_running) tm_rem_cs += 1000;
            serial_write("clock: timer plus 10\n");
        } else if (in_rect(cx, cy, 244, 160, 90, 40)) {
            if (!tm_running) tm_rem_cs += 500;
            serial_write("clock: timer plus 5\n");
        } else if (in_rect(cx, cy, 344, 160, 140, 40)) {
            tm_start_stop();
        } else if (in_rect(cx, cy, 494, 160, 100, 40)) {
            tm_running = 0; tm_rem_cs = 0; tm_done = 0;
            serial_write("clock: timer reset\n");
        }
    }
}

void clockwin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q') { clockwin_close(); return; }
    if (ch == '1') { tab = 0; serial_write("clock: tab world\n"); return; }
    if (ch == '2') { tab = 1; serial_write("clock: tab stopwatch\n"); return; }
    if (ch == '3') { tab = 2; serial_write("clock: tab timer\n"); return; }
    if (ch == ' ') {
        if (tab == 1) sw_toggle();
        else if (tab == 2) tm_start_stop();
        return;
    }
    if (ch == 'l' || ch == 'L') { if (tab == 1) sw_lap(); return; }
    if (ch == 'r' || ch == 'R') {
        if (tab == 1) sw_reset();
        else if (tab == 2) { tm_running = 0; tm_rem_cs = 0; tm_done = 0; serial_write("clock: timer reset\n"); }
        return;
    }
}

static void button(int x, int y, int w, int h, const char *label, int primary)
{
    gfx_round_rect(x, y, w, h, 8, primary ? C_ACCENT : C_EDGE);
    if (!primary) gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 7, C_CARD);
    int tw = gfx_text_ui_width(label);
    text(x + (w - tw) / 2, y + (h - 14) / 2, label, primary ? gfx_rgb(0xFF, 0xFF, 0xFF) : C_INK);
}

void clockwin_draw(int x, int y, int w, int h)
{
    static const char *const tabs[3] = { "Horloge mondiale", "Chronometre", "Minuteur" };
    static const char *const cities[8] = {
        "Paris", "Londres", "New York", "Tokyo", "Sydney", "Moscou", "Los Angeles", "Pekin"
    };
    static const int offs[8] = { 0, -1, -6, 8, 10, 3, -9, 8 };
    if (!active) return;
    gfx_fill(x, y, w, h, C_SOFT);
    for (int i = 0; i < 3; i++) {
        int tx = x + 24 + i * 180;
        int sel = tab == i;
        gfx_round_rect(tx, y + 16, 160, 36, 8, sel ? C_ACCENT : C_EDGE);
        if (!sel) gfx_round_rect(tx + 1, y + 17, 158, 34, 7, C_CARD);
        int tw = gfx_text_ui_width(tabs[i]);
        text(tx + (160 - tw) / 2, y + 27, tabs[i], sel ? gfx_rgb(0xFF, 0xFF, 0xFF) : C_INK);
    }

    int hh = 0, mm = 0, ss = 0;
    rtc_now(&hh, &mm, &ss);

    if (tab == 0) {
        for (int i = 0; i < 8; i++) {
            int ry = y + 70 + i * 44;
            gfx_round_rect(x + 24, ry, 570, 38, 8, C_EDGE);
            gfx_round_rect(x + 25, ry + 1, 568, 36, 7, C_CARD);
            text(x + 40, ry + 12, cities[i], C_INK);
            int t = hh + offs[i];
            int day = 0;
            while (t < 0) { t += 24; day--; }
            while (t >= 24) { t -= 24; day++; }
            char tb[16]; int n = 0;
            if (t < 10) tb[n++] = '0';
            if (t >= 10) tb[n++] = (char)('0' + t / 10);
            tb[n++] = (char)('0' + t % 10);
            tb[n++] = ':';
            tb[n++] = (char)('0' + mm / 10);
            tb[n++] = (char)('0' + mm % 10);
            tb[n++] = ':';
            tb[n++] = (char)('0' + ss / 10);
            tb[n++] = (char)('0' + ss % 10);
            tb[n] = '\0';
            text(x + 394, ry + 12, tb, C_INK);
            char zb[16]; int m = 0;
            if (offs[i] >= 0) zb[m++] = '+'; else { zb[m++] = '-'; int a = -offs[i]; zb[m++] = (char)('0' + a); }
            if (offs[i] >= 0) zb[m++] = (char)('0' + offs[i]);
            zb[m++] = 'h';
            zb[m] = '\0';
            text(x + 500, ry + 12, zb, C_MUTED);
            if (day != 0) text(x + 548, ry + 12, day > 0 ? "+1j" : "-1j", C_ACCENT);
        }
        text(x + 24, y + h - 24, "1 : mondiale  2 : chronometre  3 : minuteur  Q : fermer", C_MUTED);
        return;
    }

    if (tab == 1) {
        char b[12]; fmt_sw(b, sw_elapsed());
        gfx_text_ui_big(x + 24, y + 86, b, C_INK);
        button(x + 24, y + 150, 150, 40, sw_running ? "Arreter" : "Demarrer", sw_running);
        button(x + 190, y + 150, 130, 40, "Tour", 0);
        button(x + 336, y + 150, 130, 40, "RAZ", 0);
        text(x + 24, y + 208, "Tours", C_MUTED);
        uint64_t prev = 0;
        for (int i = 0; i < sw_lap_n && i < 6; i++) {
            char lap[12], tot[12];
            fmt_sw(lap, sw_laps[i] - prev);
            fmt_sw(tot, sw_laps[i]);
            prev = sw_laps[i];
            char line[48]; int n = 0;
            const char *pre = "Tour "; while (*pre) line[n++] = *pre++;
            line[n++] = (char)('1' + i);
            line[n++] = ' '; line[n++] = ' '; line[n++] = ' ';
            for (int k = 0; lap[k]; k++) line[n++] = lap[k];
            const char *mid = "   total "; while (*mid) line[n++] = *mid++;
            for (int k = 0; tot[k]; k++) line[n++] = tot[k];
            line[n] = '\0';
            text(x + 24, y + 230 + i * 22, line, C_INK);
        }
        if (sw_lap_n == 0) text(x + 24, y + 230, "Aucun tour.", C_MUTED);
        text(x + 24, y + h - 24, "Espace : demarrer/arreter  L : tour  R : RAZ  Q : fermer", C_MUTED);
        return;
    }

    uint64_t rem = tm_running ? (tm_end > timer_ticks() ? tm_end - timer_ticks() : 0) : tm_rem_cs;
    char b[12]; fmt_timer(b, rem);
    gfx_text_ui_big(x + 24, y + 88, b, tm_done ? C_ACCENT : C_INK);
    if (tm_done) text(x + 24, y + 132, "Temps ecoule !", C_ACCENT);
    button(x + 24, y + 160, 100, 40, "+1 min", 0);
    button(x + 134, y + 160, 100, 40, "+10 s", 0);
    button(x + 244, y + 160, 90, 40, "+5 s", 0);
    button(x + 344, y + 160, 140, 40, tm_running ? "Pause" : "Demarrer", 1);
    button(x + 494, y + 160, 100, 40, "RAZ", 0);
    text(x + 24, y + 226, "Le minuteur declenche une alarme sonore et une notification.", C_MUTED);
    text(x + 24, y + h - 24, "Espace : demarrer/pause  R : RAZ  Q : fermer", C_MUTED);
}
