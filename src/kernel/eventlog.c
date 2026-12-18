/* eventlog.c - simple event log window (Windows-like) */
#include <stdint.h>
#include <stddef.h>
#include "eventlog.h"
#include "desktop.h"
#include "gfx.h"
#include "uifont.h"
#include "timer.h"
#include "string.h"

#define MAX_EVENTS 64
#define EVENT_TEXT 80

static char ev_texts[MAX_EVENTS][EVENT_TEXT];
static int ev_count = 0;
static int ev_active = 0;
static int ev_scroll = 0;

void eventlog_open(void) {
    ev_active = 1;
    ev_scroll = 0;
}

int eventlog_active(void) { return ev_active; }

void eventlog_close(void) { ev_active = 0; }

void eventlog_add(const char *text) {
    if (ev_count < MAX_EVENTS) {
        memcpy(ev_texts[ev_count], text, strlen(text) + 1); if (strlen(text) >= EVENT_TEXT) ev_texts[ev_count][EVENT_TEXT-1] = 0;
        ev_texts[ev_count][EVENT_TEXT - 1] = '\0';
        ev_count++;
    } else {
        /* shift */
        for (int i = 1; i < MAX_EVENTS; i++)
            memcpy(ev_texts[i-1], ev_texts[i], EVENT_TEXT);
        memcpy(ev_texts[MAX_EVENTS-1], text, strlen(text) + 1); if (strlen(text) >= EVENT_TEXT) ev_texts[MAX_EVENTS-1][EVENT_TEXT-1] = 0;
        ev_texts[MAX_EVENTS-1][EVENT_TEXT - 1] = '\0';
    }
}

void eventlog_key(int ch) {
    if (ch == 27) { eventlog_close(); return; }
    if (ch == 'q' || ch == 'Q') { eventlog_close(); return; }
}

void eventlog_draw(int x, int y, int w, int h) {
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    /* header */
    gfx_fill(x, y, w, 24, gfx_rgb(0xE8, 0xE8, 0xE8));
    gfx_text_ui(x + 8, y + 6, "Journal d'evenements", gfx_rgb(0x20, 0x20, 0x20));
    /* list */
    int row_h = 16;
    int visible = (h - 24) / row_h;
    int start = ev_count - visible - ev_scroll;
    if (start < 0) start = 0;
    for (int i = 0; i < visible && (start + i) < ev_count; i++) {
        int idx = start + i;
        gfx_text_ui(x + 8, y + 24 + i * row_h + 2, ev_texts[idx], gfx_rgb(0x30, 0x30, 0x30));
    }
    if (ev_count == 0) {
        gfx_text_ui(x + 8, y + 40, "Aucun evenement.", gfx_rgb(0x80, 0x80, 0x80));
    }
}

void eventlog_click(int mx, int my, int x, int y, int w, int h) {
    (void)mx; (void)my; (void)x; (void)y; (void)w; (void)h;
}

void eventlog_frame(int mx, int my, int left) {
    (void)mx; (void)my; (void)left;
}
