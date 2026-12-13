/* WindClone — Task Manager: full-screen list of open windows. */
#include <stdint.h>
#include <stddef.h>
#include "taskmgr.h"
#include "desktop.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "pmm.h"
#include "timer.h"

#define TM_W 640
#define TM_H 400

static int active = 0;
static int sel = 0;
static int last_count = 0;
static int esc_state = 0;
static uint64_t esc_tick = 0;

/* helper to print a number */
static void putnum(uint64_t v) {
    char buf[24]; int bi = 0;
    if (v == 0) buf[bi++] = '0';
    else { char t[24]; int ti = 0; while (v > 0) { t[ti++] = '0' + v % 10; v /= 10; } while (ti > 0) buf[bi++] = t[--ti]; }
    buf[bi] = '\0';
    serial_write(buf);
}

void taskmgr_open(void) {
    active = 1;
    sel = 0;
    last_count = desktop_task_count();
    serial_write("taskmgr: opened\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)last_count);
    serial_write(" tasks\n");
}

int taskmgr_active(void) { return active; }

void taskmgr_close(void) {
    active = 0;
    serial_write("taskmgr: closed\n");
}

void taskmgr_key(int ch) {
    if (!active) return;

    /* Escape-sequence state machine for arrow keys (ESC [ A/B). */
    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; return; }
        esc_state = 0;
        if (ch == 27) { taskmgr_close(); return; }
        /* fall through to handle ch normally */
    } else if (esc_state == 2) {
        esc_state = 0;
        if (ch == 'A') { if (sel > 0) sel--; return; }
        if (ch == 'B') { int c = desktop_task_count(); if (sel < c - 1) sel++; return; }
        return;
    }

    if (ch == 27) { esc_state = 1; esc_tick = timer_ticks(); return; }

    int cnt = desktop_task_count();
    if (cnt <= 0) cnt = 1;
    if (sel >= cnt) sel = cnt - 1;
    if (sel < 0) sel = 0;

    if (ch == 27) { taskmgr_close(); return; }
    if (ch == 'r' || ch == 'R') {
        last_count = desktop_task_count();
        serial_write("taskmgr: listed ");
        putnum((uint64_t)last_count);
        serial_write(" tasks\n");
        return;
    }
    /* arrow keys: QEMU sends 'up'/'down' as special? We handle char codes. */
    if (ch == 'u' || ch == 'U' || ch == 0x1B) {
        /* ignore lone escape already handled; treat 'k' as up */
    }
    if (ch == 'k' || ch == 'K') { if (sel > 0) sel--; return; }
    if (ch == 'j' || ch == 'J') { if (sel < cnt - 1) sel++; return; }
    /* arrow up/down may arrive as special sequences; handle common: */
    if (ch == -1) { /* placeholder */ }

    if (ch == '\n') {
        /* get selected window id */
        int id = -1;
        char name[64]; int state = 0; uint64_t ticks = 0;
        if (desktop_task_info(sel, &id, name, 64, &state, &ticks) == 0) {
            if (id == 0) {
                serial_write("taskmgr: cannot end this task\n");
                return;
            }
            desktop_task_kill(id);
            serial_write("taskmgr: window gone\n");
            /* clamp selection */
            cnt = desktop_task_count();
            if (sel >= cnt) sel = cnt - 1;
            if (sel < 0) sel = 0;
            last_count = cnt;
            serial_write("taskmgr: listed ");
            putnum((uint64_t)cnt);
            serial_write(" tasks\n");
        }
        return;
    }
}

void taskmgr_frame(int mx, int my, int left) {
    if (!active) return;
    /* Lone Esc timeout: close if no '[' followed. */
    if (esc_state == 1 && timer_ticks() - esc_tick > 5) {
        esc_state = 0;
        taskmgr_close();
        return;
    }
    /* simple: clicking on list selects; clicking End button kills */
    int cnt = desktop_task_count();
    if (cnt <= 0) return;
    /* list area: y from 80, each row 18px */
    if (left) {
        /* End task button region: bottom area */
        /* We'll handle button clicks by region: x in [W-120, W-20], y in [H-60, H-30] */
        /* For simplicity, no-op here; keyboard drives. */
    }
    (void)mx; (void)my; (void)left;
}

void taskmgr_draw(int W, int H) {
    if (!active) return;
    /* background */
    gfx_fill(0, 0, W, H, gfx_rgb(0xF3, 0xF3, 0xF3));
    /* title */
    gfx_fill(0, 0, W, 32, gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_text_ui(8, 10, "Gestionnaire des taches", gfx_rgb(0,0,0));

    /* memory bar */
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    int barx = 8, bary = 40, barw = W - 16, barh = 16;
    gfx_fill(barx, bary, barw, barh, gfx_rgb(0xDD, 0xDD, 0xDD));
    int usedw = (total > 0) ? (int)((used * (uint64_t)barw) / total) : 0;
    gfx_fill(barx, bary, usedw, barh, gfx_rgb(0x00, 0x78, 0xD4));
    gfx_frame(barx, bary, barw, barh, gfx_rgb(0x80, 0x80, 0x80));
    char membuf[64];
    /* build a simple label */
    int mi = 0;
    const char *lab = "Memoire: ";
    for (int i = 0; lab[i]; i++) membuf[mi++] = lab[i];
    /* used MB */
    uint64_t usedmb = (used * 4096) / (1024*1024);
    uint64_t totalmb = (total * 4096) / (1024*1024);
    /* append numbers manually */
    char t[16]; int ti = 0; uint64_t v = usedmb;
    if (v == 0) t[ti++] = '0'; else { char r[16]; int ri=0; while(v>0){r[ri++]='0'+v%10;v/=10;} while(ri>0) t[ti++]=r[--ri]; }
    t[ti]='\0';
    for (int i = 0; t[i]; i++) membuf[mi++] = t[i];
    membuf[mi++] = '/';
    v = totalmb; ti = 0;
    if (v == 0) t[ti++] = '0'; else { char r[16]; int ri=0; while(v>0){r[ri++]='0'+v%10;v/=10;} while(ri>0) t[ti++]=r[--ri]; }
    t[ti]='\0';
    for (int i = 0; t[i]; i++) membuf[mi++] = t[i];
    const char *mb = " Mo";
    for (int i = 0; mb[i]; i++) membuf[mi++] = mb[i];
    membuf[mi] = '\0';
    gfx_text_ui(8, 34, membuf, gfx_rgb(0,0,0));

    /* list header */
    gfx_text_ui(8, 64, "Nom", gfx_rgb(0,0,0));
    gfx_text_ui(W/2, 64, "Etat", gfx_rgb(0,0,0));
    gfx_text_ui(W - 120, 64, "CPU (ticks)", gfx_rgb(0,0,0));
    gfx_fill(8, 78, W - 16, 1, gfx_rgb(0x80,0x80,0x80));

    /* list */
    int y = 82;
    int cnt = desktop_task_count();
    if (sel >= cnt) sel = cnt - 1;
    if (sel < 0) sel = 0;
    for (int i = 0; i < cnt; i++) {
        int id = -1; char name[64]; int state = 0; uint64_t ticks = 0;
        if (desktop_task_info(i, &id, name, 64, &state, &ticks) != 0) continue;
        if (i == sel) gfx_fill(4, y - 2, W - 8, 16, gfx_rgb(0xDD, 0xDD, 0xFF));
        gfx_text_ui(8, y, name, gfx_rgb(0,0,0));
        const char *st = (state == 1) ? "Minimise" : (state == 2) ? "Maximise" : "Actif";
        gfx_text_ui(W/2, y, st, gfx_rgb(0,0,0));
        /* print ticks */
        char tb[16]; int tbi = 0; uint64_t tv = ticks;
        if (tv == 0) tb[tbi++] = '0'; else { char r[16]; int ri=0; while(tv>0){r[ri++]='0'+tv%10;tv/=10;} while(ri>0) tb[tbi++]=r[--ri]; }
        tb[tbi]='\0';
        gfx_text_ui(W - 120, y, tb, gfx_rgb(0,0,0));
        y += 18;
        if (y > H - 80) break;
    }

    /* buttons */
    int by = H - 40;
    gfx_fill(8, by, 96, 24, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(8, by, 96, 24, gfx_rgb(0x80,0x80,0x80));
    gfx_text_ui(12, by + 6, "Actualiser", gfx_rgb(0,0,0));
    gfx_fill(112, by, 96, 24, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(112, by, 96, 24, gfx_rgb(0x80,0x80,0x80));
    gfx_text_ui(116, by + 6, "Terminer", gfx_rgb(0,0,0));
    gfx_text_ui(220, by + 6, "Entree=terminer  Esc=fermer  r=refresh  j/k=naviguer", gfx_rgb(0x80,0x80,0x80));
}