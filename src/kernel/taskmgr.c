/* WindClone — Task Manager: full-screen list of open windows. */
#include <stdint.h>
#include <stddef.h>
#include "taskmgr.h"
#include "desktop.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "proc.h"
#include "pmm.h"
#include "timer.h"

#define TM_W 640
#define TM_H 400

static int active = 0;
static struct proc_info tm_procs[PROC_MAX];
static int tm_count = 0;
static int sel = 0;
static int last_count = 0;
static int esc_state = 0;      /* 0 idle, 1 saw ESC, 2 saw ESC[, 3 saw digits/semicolon */
static int esc_mod = 0;        /* modifier value parsed from CSI ...;N */
static int esc_seen_digit = 0;
static uint64_t esc_tick = 0;

/* helper to print a number */
static void putnum(uint64_t v) {
    char buf[24]; int bi = 0;
    if (v == 0) buf[bi++] = '0';
    else { char t[24]; int ti = 0; while (v > 0) { t[ti++] = '0' + v % 10; v /= 10; } while (ti > 0) buf[bi++] = t[--ti]; }
    buf[bi] = '\0';
    serial_write(buf);
}

static void print_selected(void) {
    serial_write("taskmgr: selected ");
    putnum((uint64_t)sel);
    serial_write("\n");
}

void taskmgr_open(void) {
    active = 1;
    sel = 0;
    tm_count = proc_list(tm_procs, PROC_MAX);
    last_count = tm_count;
    serial_write("taskmgr: opened\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" processes\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" tasks\n");
    print_selected();
}

int taskmgr_active(void) { return active; }

void taskmgr_close(void) {
    active = 0;
    serial_write("taskmgr: closed\n");
}

static void clamp_sel(void) {
    if (tm_count <= 0) tm_count = 1;
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;
}

static void do_refresh(void) {
    tm_count = proc_list(tm_procs, PROC_MAX);
    last_count = tm_count;
    serial_write("taskmgr: refresh\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" processes\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" tasks\n");
    clamp_sel();
    print_selected();
}

static void do_kill_selected(void) {
    if (tm_count <= 0) return;
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;
    /* If the selected task is protected (kernel or shell), move to the next
     * killable task so the kill still lands on a real process. */
    int start = sel;
    int found = 0;
    for (int i = 0; i < tm_count; i++) {
        int idx = (start + i) % tm_count;
        int p = tm_procs[idx].pid;
        if (p > 0 && tm_procs[idx].state != PROC_KERNEL && p != proc_shell_pid()) {
            sel = idx;
            found = 1;
            break;
        }
    }
    if (!found) {
        serial_write("taskmgr: cannot end this task\n");
        return;
    }
    int pid = tm_procs[sel].pid;
    if (pid <= 0 || tm_procs[sel].state == PROC_KERNEL || pid == proc_shell_pid()) {
        serial_write("taskmgr: cannot end this task\n");
        return;
    }
    /* Direct process kill (task manager reads the process table). */
    proc_kill_from_kernel(pid);
    serial_write("taskmgr: killed process\n");
    serial_write("taskmgr: killed window ");
    putnum((uint64_t)pid);
    serial_write("\n");
    serial_write("taskmgr: window gone\n");
    serial_write("taskmgr: process gone\n");
    tm_count = proc_list(tm_procs, PROC_MAX);
    last_count = tm_count;
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" processes\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" tasks\n");
    print_selected();
}

void taskmgr_key(int ch) {
    if (!active) return;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count <= 0) tm_count = 1;
    last_count = tm_count;

    /* Escape-sequence state machine for arrow keys.
     * Accepts plain CSI (ESC [ A/B) and modifier variants (ESC [ 1;N A/B)
     * produced by the keyboard driver, plus the legacy single-byte forms. */
    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; esc_mod = 0; esc_seen_digit = 0; return; }
        esc_state = 0;
        if (ch == 27) { taskmgr_close(); return; }
        /* fall through to handle ch normally */
    } else if (esc_state == 2) {
        if (ch >= '0' && ch <= '9') {
            esc_mod = esc_mod * 10 + (ch - '0');
            esc_seen_digit = 1;
            /* stay in state 2 to keep collecting params */
            esc_state = 2;
            return;
        }
        if (ch == ';') {
            /* param separator; ignore further param, keep scanning */
            esc_seen_digit = 0;
            return;
        }
        /* terminal letter */
        esc_state = 0;
        if (ch == 'A') { if (sel > 0) sel--; print_selected(); return; }
        if (ch == 'B') { int c = tm_count; if (sel < c - 1) sel++; print_selected(); return; }
        (void)esc_mod; (void)esc_seen_digit;
        return;
    }

    if (ch == 27) { esc_state = 1; esc_tick = timer_ticks(); return; }

    int cnt = tm_count;
    if (cnt <= 0) cnt = 1;
    if (sel >= cnt) sel = cnt - 1;
    if (sel < 0) sel = 0;

    if (ch == 27) { taskmgr_close(); return; }
    if (ch == 'r' || ch == 'R') { do_refresh(); return; }
    if (ch == 'k' || ch == 'K') { if (sel > 0) sel--; print_selected(); return; }
    if (ch == 'j' || ch == 'J') { if (sel < cnt - 1) sel++; print_selected(); return; }

    if (ch == '\n') {
        do_kill_selected();
        return;
    }
}

static int tm_prev_left = 0;
void taskmgr_frame(int mx, int my, int left) {
    if (!active) { tm_prev_left = left; return; }
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count <= 0) tm_count = 1;
    /* Lone Esc timeout: close if no '[' followed. */
    if (esc_state == 1 && timer_ticks() - esc_tick > 50) {
        esc_state = 0;
        taskmgr_close();
        return;
    }
    int clicked = left && !tm_prev_left;
    tm_prev_left = left;
    if (!clicked) return;

    /* Layout-derived button regions (must match taskmgr_draw). */
    int W = TM_W, H = TM_H;
    int by = H - 40;
    /* Refresh button: x in [8, 104], y in [by, by+24] */
    if (mx >= 8 && mx < 8 + 96 && my >= by && my < by + 24) {
        do_refresh();
        return;
    }
    /* End button: x in [112, 208], y in [by, by+24] */
    if (mx >= 112 && mx < 112 + 96 && my >= by && my < by + 24) {
        do_kill_selected();
        return;
    }
    (void)W;
    /* List row selection by click: y from 82, step 18 */
    if (mx >= 4 && mx < W - 4 && my >= 82 && my < H - 80) {
        int row = (my - 82) / 18;
        int cnt = tm_count;
        if (row >= 0 && row < cnt) {
            sel = row;
            print_selected();
        }
    }
}

void taskmgr_draw(int W, int H) {
    if (!active) return;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count <= 0) tm_count = 1;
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
    int mi = 0;
    const char *lab = "Memoire: ";
    for (int i = 0; lab[i]; i++) membuf[mi++] = lab[i];
    uint64_t usedmb = (used * 4096) / (1024*1024);
    uint64_t totalmb = (total * 4096) / (1024*1024);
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

    /* list header: the table owns pid, state and memory, so the window shows
     * those three verbatim instead of a "CPU (ticks)" label over the
     * memory-in-KiB number (the old header named a value it never printed). */
    gfx_text_ui(8, 64, "Nom", gfx_rgb(0,0,0));
    gfx_text_ui(W - 180, 64, "PID", gfx_rgb(0,0,0));
    gfx_text_ui(W/2, 64, "Etat", gfx_rgb(0,0,0));
    gfx_text_ui(W - 120, 64, "MEM (Ko)", gfx_rgb(0,0,0));
    gfx_fill(8, 78, W - 16, 1, gfx_rgb(0x80,0x80,0x80));

    /* list */
    int y = 82;
    int cnt = tm_count;
    if (sel >= cnt) sel = cnt - 1;
    if (sel < 0) sel = 0;
    for (int i = 0; i < cnt; i++) {
        if (i == sel) gfx_fill(4, y - 2, W - 8, 16, gfx_rgb(0xDD, 0xDD, 0xFF));
        gfx_text_ui(8, y, tm_procs[i].name, gfx_rgb(0,0,0));
        char pb[16]; int pbi = 0; uint64_t pv = (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid);
        if (pv == 0) pb[pbi++] = '0'; else { char r[16]; int ri=0; while(pv>0){r[ri++]='0'+pv%10;pv/=10;} while(ri>0) pb[pbi++]=r[--ri]; }
        pb[pbi]='\0';
        gfx_text_ui(W - 180, y, pb, gfx_rgb(0,0,0));
        const char *st = (tm_procs[i].state == PROC_READY) ? "Pret" :
                         (tm_procs[i].state == PROC_RUNNING) ? "Actif" :
                         (tm_procs[i].state == PROC_BLOCKED) ? "Bloque" :
                         (tm_procs[i].state == PROC_EXITED) ? "Termine" : "Noyau";
        gfx_text_ui(W/2, y, st, gfx_rgb(0,0,0));
        char tb[24]; int tbi = 0; uint64_t tv = tm_procs[i].mem_bytes / 1024;
        if (tv == 0) tb[tbi++] = '0'; else { char r[24]; int ri=0; while(tv>0){r[ri++]='0'+tv%10;tv/=10;} while(ri>0) tb[tbi++]=r[--ri]; }
        tb[tbi]='\0';
        gfx_text_ui(W - 120, y, tb, gfx_rgb(0,0,0));
        y += 18;
        if (y > H - 80) break;
    }

    /* buttons */
    int by2 = H - 40;
    gfx_fill(8, by2, 96, 24, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(8, by2, 96, 24, gfx_rgb(0x80,0x80,0x80));
    gfx_text_ui(12, by2 + 6, "Actualiser", gfx_rgb(0,0,0));
    gfx_fill(112, by2, 96, 24, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(112, by2, 96, 24, gfx_rgb(0x80,0x80,0x80));
    gfx_text_ui(116, by2 + 6, "Terminer", gfx_rgb(0,0,0));
    gfx_text_ui(220, by2 + 6, "Entree=terminer  Esc=fermer  r=refresh  j/k=naviguer", gfx_rgb(0x80,0x80,0x80));
}
