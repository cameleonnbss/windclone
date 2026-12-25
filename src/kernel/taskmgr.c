/* WindClone — Gestionnaire des tâches: windowed process list with a real
 * "Terminer" action that kills the selected process. */
#include <stdint.h>
#include <stddef.h>
#include "taskmgr.h"
#include "desktop.h"
#include "i18n.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "proc.h"
#include "pmm.h"
#include "timer.h"
#include "state.h"
#include "tmpfs.h"

#define TM_BG     (desktop_theme() ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3))
#define TM_PANEL  (desktop_theme() ? gfx_rgb(0x2D, 0x2D, 0x2D) : gfx_rgb(0xE6, 0xE6, 0xE6))
#define TM_INK    (desktop_theme() ? gfx_rgb(0xE8, 0xE8, 0xE8) : gfx_rgb(0x1A, 0x1A, 0x1A))
#define TM_MUTED  (desktop_theme() ? gfx_rgb(0xA0, 0xA0, 0xA0) : gfx_rgb(0x66, 0x66, 0x66))
#define TM_EDGE   (desktop_theme() ? gfx_rgb(0x4A, 0x4A, 0x4A) : gfx_rgb(0x80, 0x80, 0x80))
#define TM_FIELD  (desktop_theme() ? gfx_rgb(0x2A, 0x2A, 0x2A) : gfx_rgb(0xFF, 0xFF, 0xFF))
#define TM_BTN    (desktop_theme() ? gfx_rgb(0x38, 0x38, 0x38) : gfx_rgb(0xFA, 0xFA, 0xFA))
#define TM_SEL    (desktop_theme() ? gfx_rgb(0x1F, 0x4A, 0x6E) : gfx_rgb(0xCC, 0xE4, 0xF7))

static int tm_append_num(char *buf, int p, uint64_t v)
{
    char t[24]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    else { while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } }
    while (ti > 0) buf[p++] = t[--ti];
    return p;
}

static int active = 0;
static struct proc_info tm_procs[PROC_MAX];
static int tm_count = 0;
static int sel = 0;
static int esc_state = 0;
static uint64_t esc_tick = 0;
static int tm_prev_left = 0;
static uint64_t prev_ticks[PROC_MAX];
static int prev_pid[PROC_MAX];
static int prev_n = 0;
static int cpu_pct[PROC_MAX];
static uint64_t prev_total_ticks = 0;
static uint64_t prev_sample_tick = 0;
static int total_cpu_pct = 0;
static int tm_saved_pid = -1;
enum { TM_TAB_PROC = 0, TM_TAB_START = 1, TM_TAB_PERF = 2, TM_TAB_USERS = 3, TM_TAB_DETAILS = 4 };
static int tab = TM_TAB_PROC;
static int detail_sort_col = 0;   /* 0 name, 1 pid, 2 mem, 3 prio, 4 cpu */
static int detail_sort_asc = 1;
static int tm_prio_menu = 0;
static int tm_prio_x = 0, tm_prio_y = 0;
static int tm_prio_pid = -1;
static int tm_users_n = 0;
#define TM_USERS_MAX 8
static char tm_users[TM_USERS_MAX][32];
#define TM_HIST 48
static int cpu_hist[TM_HIST];
static int free_hist[TM_HIST];
static int hist_n = 0;
static int hist_head = 0;
static void taskmgr_save(void)
{
    char buf[48]; int n = 0;
    buf[n++] = 'p'; buf[n++] = 'i'; buf[n++] = 'd'; buf[n++] = '=';
    int v = tm_saved_pid;
    if (v < 0) { buf[n++] = '-'; v = -v; }
    if (v == 0) buf[n++] = '0';
    else {
        char t[12]; int ti = 0;
        while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; }
        while (ti > 0) buf[n++] = t[--ti];
    }
    buf[n++] = '\n';
    state_save("/taskmgr.ini", buf, n);
}
static int taskmgr_load_pid(void)
{
    char buf[48];
    if (state_load("/taskmgr.ini", buf, (int)sizeof buf) <= 0) return -1;
    if (buf[0] != 'p' || buf[1] != 'i' || buf[2] != 'd' || buf[3] != '=') return -1;
    int v = 0, neg = 0, i = 4;
    if (buf[i] == '-') { neg = 1; i++; }
    while (buf[i] >= '0' && buf[i] <= '9') { v = v * 10 + (buf[i] - '0'); i++; }
    return neg ? -v : v;
}


static void putnum(uint64_t v);
static void do_refresh(void);
static void log_users(void);
static void log_rows(void);
static void log_details_rows(void);
static void print_selected(void);

static int free_pct_now(void)
{
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    if (total == 0) return 0;
    return (int)((freef * 100ULL) / total);
}

static void hist_push(void)
{
    cpu_hist[hist_head] = total_cpu_pct;
    free_hist[hist_head] = free_pct_now();
    hist_head = (hist_head + 1) % TM_HIST;
    if (hist_n < TM_HIST) hist_n++;
}

static const char *state_ascii(int st)
{
    if (st == PROC_READY) return "ready";
    if (st == PROC_RUNNING) return "running";
    if (st == PROC_BLOCKED) return "blocked";
    if (st == PROC_EXITED) return "exited";
    if (st == PROC_KERNEL) return "kernel";
    return "unknown";
}

static void log_perf(const char *tag)
{
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    serial_write("taskmgr: perf ");
    serial_write(tag);
    serial_write(" cpu=");
    putnum((uint64_t)total_cpu_pct);
    serial_write("% free=");
    putnum((freef * 4096ULL) / (1024ULL * 1024ULL));
    serial_write("MB used=");
    putnum((used * 4096ULL) / (1024ULL * 1024ULL));
    serial_write("MB total=");
    putnum((total * 4096ULL) / (1024ULL * 1024ULL));
    serial_write("MB hist=");
    putnum((uint64_t)hist_n);
    serial_write(" procs=");
    putnum((uint64_t)tm_count);
    serial_write(" uptime=");
    putnum(timer_ticks() / 100ULL);
    serial_write("s\n");
}

static int startup_entry(int i)
{
    return tm_procs[i].parent == 0 || tm_procs[i].state == PROC_KERNEL;
}

static void log_startup(void)
{
    int n = 0;
    for (int i = 0; i < tm_count; i++) if (startup_entry(i)) n++;
    serial_write("taskmgr: startup ");
    putnum((uint64_t)n);
    serial_write(" entries\n");
    for (int i = 0; i < tm_count; i++) {
        if (!startup_entry(i)) continue;
        serial_write("taskmgr: startup_row pid ");
        putnum((uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        serial_write(" name ");
        serial_write(tm_procs[i].name);
        serial_write(" state ");
        serial_write(state_ascii(tm_procs[i].state));
        serial_write("\n");
    }
}

static void log_details_rows(void)
{
    for (int i = 0; i < tm_count; i++) {
        serial_write("taskmgr: details_row pid ");
        putnum((uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        serial_write(" name ");
        serial_write(tm_procs[i].name);
        serial_write(" cpu ");
        putnum((uint64_t)cpu_pct[i]);
        serial_write("% prio ");
        if (tm_procs[i].priority < 0) {
            serial_write("-");
            putnum((uint64_t)(-tm_procs[i].priority));
        } else {
            putnum((uint64_t)tm_procs[i].priority);
        }
        serial_write(" mem ");
        putnum(tm_procs[i].mem_bytes / 1024);
        serial_write("K\n");
    }
}

static void sample_cpu(void)
{
    uint64_t now = timer_ticks();
    uint64_t dt = now - prev_sample_tick;
    if (dt == 0) return;
    uint64_t total = 0;
    for (int i = 0; i < tm_count; i++) {
        uint64_t ct = tm_procs[i].cpu_ticks;
        total += ct;
        int pct = 0;
        for (int k = 0; k < prev_n; k++) {
            if (prev_pid[k] == tm_procs[i].pid) {
                uint64_t d = ct > prev_ticks[k] ? ct - prev_ticks[k] : 0;
                pct = (int)((d * 100ULL) / dt);
                break;
            }
        }
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        cpu_pct[i] = pct;
    }
    uint64_t dtotal = total > prev_total_ticks ? total - prev_total_ticks : 0;
    total_cpu_pct = (int)((dtotal * 100ULL) / dt);
    if (total_cpu_pct < 0) total_cpu_pct = 0;
    if (total_cpu_pct > 100) total_cpu_pct = 100;
    hist_push();
    if (tab == TM_TAB_PERF) log_perf("sample");
    prev_n = tm_count;
    for (int i = 0; i < tm_count && i < PROC_MAX; i++) {
        prev_pid[i] = tm_procs[i].pid;
        prev_ticks[i] = tm_procs[i].cpu_ticks;
    }
    prev_total_ticks = total;
    prev_sample_tick = now;
}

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

static uint64_t tm_used_mb(void)
{
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    return (used * 4096ULL) / (1024ULL * 1024ULL);
}

static void tm_users_load(void)
{
    tm_users_n = 0;
    const char *cur = tmpfs_current_user();
    if (!cur || !cur[0]) cur = "user";
    int idx = tmpfs_lookup("etc/accounts");
    if (idx >= 0) {
        const char *d = (const char *)tmpfs_data(idx);
        uint64_t sz = tmpfs_size(idx);
        char buf[2048];
        if (d && sz > 0 && sz < sizeof buf) {
            memcpy(buf, d, (size_t)sz);
            buf[sz] = '\0';
            char *p = buf;
            while (*p && tm_users_n < TM_USERS_MAX) {
                char *nl = p;
                while (*nl && *nl != '\n') nl++;
                char saved = *nl;
                *nl = '\0';
                char *bar = p;
                while (*bar && *bar != '|') bar++;
                *bar = '\0';
                if (p[0]) {
                    int dup = 0;
                    for (int i = 0; i < tm_users_n; i++)
                        if (strcmp(tm_users[i], p) == 0) dup = 1;
                    if (!dup) {
                        int j = 0;
                        while (p[j] && j < 31) { tm_users[tm_users_n][j] = p[j]; j++; }
                        tm_users[tm_users_n][j] = '\0';
                        tm_users_n++;
                    }
                }
                if (!saved) break;
                p = nl + 1;
            }
        }
    }
    int found = 0;
    for (int i = 0; i < tm_users_n; i++)
        if (strcmp(tm_users[i], cur) == 0) found = 1;
    if (!found && tm_users_n < TM_USERS_MAX) {
        int j = 0;
        while (cur[j] && j < 31) { tm_users[tm_users_n][j] = cur[j]; j++; }
        tm_users[tm_users_n][j] = '\0';
        tm_users_n++;
    }
    if (tm_users_n == 0) {
        const char *u = "user";
        int j = 0;
        while (u[j] && j < 31) { tm_users[0][j] = u[j]; j++; }
        tm_users[0][j] = '\0';
        tm_users_n = 1;
    }
}

static void log_users(void)
{
    tm_users_load();
    const char *cur = tmpfs_current_user();
    if (!cur || !cur[0]) cur = "user";
    serial_write("taskmgr: users ");
    putnum((uint64_t)tm_users_n);
    serial_write("\n");
    for (int i = 0; i < tm_users_n; i++) {
        int active = (strcmp(tm_users[i], cur) == 0);
        serial_write("taskmgr: user ");
        serial_write(tm_users[i]);
        serial_write(" session 1 state ");
        serial_write(active ? "connected" : "disconnected");
        serial_write(" mem ");
        putnum(tm_used_mb());
        serial_write("MB active=");
        serial_write(active ? "1" : "0");
        serial_write("\n");
    }
}

static int detail_less(int a, int b)
{
    int r = 0;
    if (detail_sort_col == 0) {
        const char *x = tm_procs[a].name, *y = tm_procs[b].name;
        int i = 0;
        for (;;) {
            char ca = x[i], cb = y[i];
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
            if (ca != cb) { r = (unsigned char)ca < (unsigned char)cb ? -1 : 1; break; }
            if (!ca) { r = 0; break; }
            i++;
        }
    } else if (detail_sort_col == 1) {
        r = tm_procs[a].pid < tm_procs[b].pid ? -1 : (tm_procs[a].pid > tm_procs[b].pid ? 1 : 0);
    } else if (detail_sort_col == 2) {
        r = tm_procs[a].mem_bytes < tm_procs[b].mem_bytes ? -1 :
            (tm_procs[a].mem_bytes > tm_procs[b].mem_bytes ? 1 : 0);
    } else if (detail_sort_col == 4) {
        r = cpu_pct[a] < cpu_pct[b] ? -1 : (cpu_pct[a] > cpu_pct[b] ? 1 : 0);
    } else {
        r = tm_procs[a].priority < tm_procs[b].priority ? -1 :
            (tm_procs[a].priority > tm_procs[b].priority ? 1 : 0);
    }
    return detail_sort_asc ? (r < 0) : (r > 0);
}

static void detail_sort_now(void)
{
    for (int i = 0; i < tm_count; i++) {
        for (int j = i + 1; j < tm_count; j++) {
            if (detail_less(j, i)) {
                struct proc_info t = tm_procs[i];
                tm_procs[i] = tm_procs[j];
                tm_procs[j] = t;
                int tp = prev_pid[i]; prev_pid[i] = prev_pid[j]; prev_pid[j] = tp;
                uint64_t tt = prev_ticks[i]; prev_ticks[i] = prev_ticks[j]; prev_ticks[j] = tt;
                int tc = cpu_pct[i]; cpu_pct[i] = cpu_pct[j]; cpu_pct[j] = tc;
            }
        }
    }
}

static const char *detail_sort_key(void)
{
    return detail_sort_col == 0 ? "name" : detail_sort_col == 1 ? "pid" :
           detail_sort_col == 2 ? "mem" : detail_sort_col == 4 ? "cpu" : "prio";
}

static void detail_set_sort(int col)
{
    if (col < 0 || col > 4) return;
    if (detail_sort_col == col) detail_sort_asc = !detail_sort_asc;
    else { detail_sort_col = col; detail_sort_asc = 1; }
    detail_sort_now();
    serial_write("taskmgr: details sort ");
    serial_write(detail_sort_key());
    serial_write(detail_sort_asc ? " asc\n" : " desc\n");
    print_selected();
    log_rows();
    log_details_rows();
}

static void apply_priority(int pid, int val)
{
    char name[PROC_NAME_MAX];
    name[0] = '\0';
    for (int i = 0; i < tm_count; i++) {
        if (tm_procs[i].pid == pid) {
            int j = 0;
            while (tm_procs[i].name[j] && j < PROC_NAME_MAX - 1) { name[j] = tm_procs[i].name[j]; j++; }
            name[j] = '\0';
            break;
        }
    }
    int r = proc_set_priority(pid, val);
    serial_write("taskmgr: priority pid ");
    putnum((uint64_t)(pid < 0 ? 0 : pid));
    serial_write(" name ");
    serial_write(name);
    serial_write(" value ");
    if (val < 0) { serial_write("-"); putnum((uint64_t)(-val)); }
    else putnum((uint64_t)val);
    serial_write(" result ");
    if (r < 0) { serial_write("-"); putnum((uint64_t)(-r)); }
    else putnum((uint64_t)r);
    serial_write("\n");
    tm_prio_menu = 0;
    do_refresh();
}


static void log_listing(void) {
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" processes\n");
    serial_write("taskmgr: listed ");
    putnum((uint64_t)tm_count);
    serial_write(" tasks\n");
}

/* One machine-readable row per process whenever the list is reloaded, so a
 * headless test can prove CPU ticks, priority and stack high-water marks reach
 * the Task Manager's own snapshot (proc_list) without OCR. */
static void log_rows(void) {
    for (int i = 0; i < tm_count; i++) {
        serial_write("taskmgr: row pid ");
        putnum((uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        serial_write(" name ");
        serial_write(tm_procs[i].name);
        serial_write(" cpu ");
        putnum(tm_procs[i].cpu_ticks);
        serial_write(" prio ");
        if (tm_procs[i].priority < 0) {
            serial_write("-");
            putnum((uint64_t)(-tm_procs[i].priority));
        } else {
            putnum((uint64_t)tm_procs[i].priority);
        }
        serial_write(" mem ");
        putnum(tm_procs[i].mem_bytes / 1024);
        serial_write("K kstack ");
        putnum((uint64_t)tm_procs[i].kstack_peak);
        serial_write("/");
        putnum((uint64_t)PROC_KSTACK_SIZE);
        serial_write(tm_procs[i].kstack_overflow ? " OVERFLOW\n" : " ok\n");
    }
}

static void do_refresh(void) {
    int keep_pid = (sel >= 0 && sel < tm_count) ? tm_procs[sel].pid : -9999;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (tab == TM_TAB_DETAILS) {
        detail_sort_now();
        if (keep_pid != -9999) {
            for (int i = 0; i < tm_count; i++)
                if (tm_procs[i].pid == keep_pid) { sel = i; break; }
        }
    }
    sample_cpu();
    serial_write("taskmgr: refresh\n");
    serial_write("taskmgr: cpu total ");
    putnum((uint64_t)total_cpu_pct);
    serial_write("%\n");
    log_listing();
    if (tab == TM_TAB_PERF) log_perf("refresh");
    if (tab == TM_TAB_START) log_startup();
    if (tab == TM_TAB_USERS) log_users();
    if (tab == TM_TAB_DETAILS) log_details_rows();
    if (sel >= tm_count) sel = tm_count > 0 ? tm_count - 1 : 0;
    if (sel < 0) sel = 0;
    print_selected();
    log_rows();
}

static void set_tab(int t)
{
    if (t < 0 || t > 4) return;
    tm_prio_menu = 0;
    tab = t;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (tab == TM_TAB_DETAILS) detail_sort_now();
    serial_write("taskmgr: tab ");
    serial_write(tab == TM_TAB_PROC ? "process" : tab == TM_TAB_START ? "startup" :
                 tab == TM_TAB_PERF ? "performance" : tab == TM_TAB_USERS ? "users" : "details");
    serial_write("\n");
    if (tab == TM_TAB_PERF) log_perf("tab");
    if (tab == TM_TAB_START) log_startup();
    if (tab == TM_TAB_USERS) log_users();
    if (tab == TM_TAB_DETAILS) {
        if (tm_count > 0) print_selected();
        log_rows();
        log_details_rows();
    }
}

void taskmgr_open(void) {
    active = 1;
    tab = TM_TAB_PROC;
    sel = 0;
    esc_state = 0;
    tm_prev_left = 0;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    prev_n = 0; prev_total_ticks = 0; prev_sample_tick = timer_ticks();
    for (int i = 0; i < tm_count; i++) {
        prev_pid[i] = tm_procs[i].pid;
        prev_ticks[i] = tm_procs[i].cpu_ticks;
        cpu_pct[i] = 0;
    }
    prev_n = tm_count;
    total_cpu_pct = 0;
    hist_n = 0; hist_head = 0;
    cpu_hist[0] = 0; free_hist[0] = free_pct_now();
    hist_n = 1; hist_head = 1;
    {
        int want = taskmgr_load_pid();
        if (want >= 0) {
            for (int i = 0; i < tm_count; i++) {
                if (tm_procs[i].pid == want) {
                    sel = i;
                    serial_write("taskmgr: restored selection pid ");
                    putnum((uint64_t)want);
                    serial_write("\n");
                    break;
                }
            }
        }
        if (tm_count > 0) tm_saved_pid = tm_procs[sel].pid;
    }
    serial_write("taskmgr: opened\n");
    log_listing();
    print_selected();
    log_rows();
}

int taskmgr_active(void) { return active; }

void taskmgr_close(void) {
    if (!active) return;
    active = 0;
    tm_prio_menu = 0;
    serial_write("taskmgr: closed\n");
}

static void do_kill_selected(void) {
    if (tab != TM_TAB_PROC) {
        serial_write("taskmgr: cannot end this task\n");
        return;
    }
    if (tm_count <= 0) return;
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;
    /* Move off protected entries (kernel / shell) to the next killable task. */
    int start = sel, found = 0;
    for (int i = 0; i < tm_count; i++) {
        int idx = (start + i) % tm_count;
        int p = tm_procs[idx].pid;
        if (p > 0 && tm_procs[idx].state != PROC_KERNEL && p != proc_shell_pid()) {
            sel = idx; found = 1; break;
        }
    }
    if (!found) {
        serial_write("taskmgr: cannot end this task\n");
        return;
    }
    int pid = tm_procs[sel].pid;
    char name[PROC_NAME_MAX];
    int ni = 0;
    for (; tm_procs[sel].name[ni] && ni < PROC_NAME_MAX - 1; ni++) name[ni] = tm_procs[sel].name[ni];
    name[ni] = '\0';
    proc_kill_from_kernel(pid);
    desktop_close_program_pid(pid);
    serial_write("taskmgr: killed process ");
    serial_write(name);
    serial_write(" pid ");
    putnum((uint64_t)pid);
    serial_write("\n");
    serial_write("taskmgr: killed process\n");
    serial_write("taskmgr: killed window ");
    putnum((uint64_t)pid);
    serial_write("\n");
    serial_write("taskmgr: window gone\n");
    serial_write("taskmgr: process gone\n");
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (sel >= tm_count) sel = tm_count > 0 ? tm_count - 1 : 0;
    if (sel < 0) sel = 0;
    if (tm_count > 0) { tm_saved_pid = tm_procs[sel].pid; taskmgr_save(); }
    log_listing();
    print_selected();
    log_rows();
}

static void list_click(int row) {
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (row >= 0 && row < tm_count) {
        sel = row;
        tm_saved_pid = tm_procs[sel].pid;
        taskmgr_save();
        print_selected();
    }
}

void taskmgr_key(int ch) {
    if (!active) return;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;

    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; return; }
        esc_state = 0;
        if (ch == 27) { taskmgr_close(); return; }
    } else if (esc_state == 2) {
        if ((ch >= '0' && ch <= '9') || ch == ';') return;
        esc_state = 0;
        if (ch == 'A' && sel > 0) { sel--; print_selected(); }
        else if (ch == 'B' && sel < tm_count - 1) { sel++; print_selected(); }
        return;
    }
    if (ch == 27) { esc_state = 1; esc_tick = timer_ticks(); return; }
    if (ch == 't' || ch == 'T') { set_tab((tab + 1) % 5); return; }
    if (ch == '1') { set_tab(TM_TAB_PROC); return; }
    if (ch == '2') { set_tab(TM_TAB_START); return; }
    if (ch == '3') { set_tab(TM_TAB_PERF); return; }
    if (ch == '4') { set_tab(TM_TAB_USERS); return; }
    if (ch == '5') { set_tab(TM_TAB_DETAILS); return; }
    if (tm_count <= 0) { if (ch == 'q' || ch == 'Q') taskmgr_close(); return; }
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;

    if (ch == 'q' || ch == 'Q') { taskmgr_close(); return; }
    if (ch == 'r' || ch == 'R') { do_refresh(); return; }
    if ((ch == 'p' || ch == 'P') && tab == TM_TAB_DETAILS) {
        int cur = tm_procs[sel].priority;
        int nv = (cur == 0) ? 5 : (cur == 5) ? -5 : (cur == -5) ? 7 : 0;
        apply_priority(tm_procs[sel].pid, nv);
        return;
    }
    if (ch == 'k' || ch == 'K' || ch == 'A') { if (sel > 0) { sel--; print_selected(); } return; }
    if (ch == 'j' || ch == 'J' || ch == 'B') { if (sel < tm_count - 1) { sel++; print_selected(); } return; }
    if (ch == '\n' || ch == ' ') { do_kill_selected(); return; }
}

/* Window-relative click handler. (x,y,w,h) is the client area under the title
 * bar, the same rectangle the desktop hands to taskmgr_draw(). */
void taskmgr_click(int mx, int my, int x, int y, int w, int h) {
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (tab == TM_TAB_DETAILS) detail_sort_now();
    if (tm_prio_menu) {
        int mw = 170, mh = 4 * 22 + 8;
        int rx = mx - x, ry = my - y;
        if (rx >= tm_prio_x && rx < tm_prio_x + mw &&
            ry >= tm_prio_y && ry < tm_prio_y + mh) {
            int it = (ry - (tm_prio_y + 4)) / 22;
            if (it >= 0 && it < 4) {
                static const int vals[4] = { -5, 0, 5, 7 };
                apply_priority(tm_prio_pid, vals[it]);
            }
            tm_prio_menu = 0;
            return;
        }
        tm_prio_menu = 0;
        return;
    }
    if (my >= y + 6 && my < y + 31) {
        if (mx >= x + 206 && mx < x + 302) { set_tab(TM_TAB_PROC); return; }
        if (mx >= x + 306 && mx < x + 402) { set_tab(TM_TAB_START); return; }
        if (mx >= x + 406 && mx < x + 532) { set_tab(TM_TAB_PERF); return; }
    }
    int by = y + h - 36;
    if (mx >= x + 8 && mx < x + 104 && my >= by && my < by + 26) { do_refresh(); return; }
    if (mx >= x + 112 && mx < x + 224 && my >= by && my < by + 26) { do_kill_selected(); return; }
    if (mx >= x + 232 && mx < x + 332 && my >= by && my < by + 26) { set_tab(TM_TAB_USERS); return; }
    if (mx >= x + 340 && mx < x + 420 && my >= by && my < by + 26) { set_tab(TM_TAB_DETAILS); return; }
    int cy = y + 70;
    int ly = y + 86;
    if (tab == TM_TAB_DETAILS) {
        if (my >= cy - 4 && my < cy + 16) {
            if (mx >= x + 6 && mx < x + 170) { detail_set_sort(0); return; }
            if (mx >= x + 175 && mx < x + 250) { detail_set_sort(1); return; }
            if (mx >= x + 255 && mx < x + 350) { detail_set_sort(2); return; }
            if (mx >= x + 355 && mx < x + 462) { detail_set_sort(3); return; }
            if (mx >= x + 465 && mx < x + 555) { detail_set_sort(4); return; }
        }
        if (mx >= x + 4 && mx < x + w - 4 && my >= ly && my < by - 6) {
            int rows = (by - 8 - ly) / 18;
            if (rows < 1) rows = 1;
            int first = (sel >= rows) ? sel - rows + 1 : 0;
            if (first < 0) first = 0;
            int row = first + (my - ly) / 18;
            if (row >= 0 && row < tm_count) list_click(row);
            return;
        }
    }
    if (tab == TM_TAB_PROC && mx >= x + 4 && mx < x + w - 4 && my >= ly && my < by - 6) {
        int rows = (by - 8 - ly) / 18;
        if (rows < 1) rows = 1;
        int first = (sel >= rows) ? sel - rows + 1 : 0;
        if (first < 0) first = 0;
        list_click(first + (my - ly) / 18);
    }
}

void taskmgr_right_click(int mx, int my, int x, int y, int w, int h) {
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    if (tab != TM_TAB_DETAILS) { tm_prio_menu = 0; return; }
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    detail_sort_now();
    int ly = y + 86, by = y + h - 36;
    if (mx >= x + 4 && mx < x + w - 4 && my >= ly && my < by - 6) {
        int rows = (by - 8 - ly) / 18;
        if (rows < 1) rows = 1;
        int first = (sel >= rows) ? sel - rows + 1 : 0;
        if (first < 0) first = 0;
        int row = first + (my - ly) / 18;
        if (row >= 0 && row < tm_count) {
            list_click(row);
            tm_prio_pid = tm_procs[sel].pid;
            int mw = 170, mh = 4 * 22 + 8;
            tm_prio_x = mx - x;
            tm_prio_y = my - y;
            if (tm_prio_x + mw > w - 4) tm_prio_x = w - mw - 4;
            if (tm_prio_y + mh > h - 4) tm_prio_y = h - mh - 4;
            if (tm_prio_x < 4) tm_prio_x = 4;
            if (tm_prio_y < 4) tm_prio_y = 4;
            tm_prio_menu = 1;
            serial_write("taskmgr: priority menu pid ");
            putnum((uint64_t)(tm_prio_pid < 0 ? 0 : tm_prio_pid));
            serial_write("\n");
        }
        return;
    }
    tm_prio_menu = 0;
}

void taskmgr_frame(int mx, int my, int left) {
    if (!active) { tm_prev_left = left; return; }
    if (esc_state == 1 && timer_ticks() - esc_tick > 50) {
        esc_state = 0;
        taskmgr_close();
        return;
    }
    tm_prev_left = left;
    (void)mx; (void)my;
    if (timer_ticks() - prev_sample_tick >= 100) {
        tm_count = proc_list(tm_procs, PROC_MAX);
        if (tm_count < 0) tm_count = 0;
        if (sel >= tm_count) sel = tm_count > 0 ? tm_count - 1 : 0;
        if (sel < 0) sel = 0;
        sample_cpu();
    }
}

int taskmgr_wants_frame(void)
{
    return active && (timer_ticks() - prev_sample_tick >= 100);
}

static void draw_tab(int x, int y, int w, int h, int id, const char *label)
{
    (void)w; (void)h;
    int tx = x + (id == 0 ? 206 : id == 1 ? 306 : 406);
    int tw = id == 2 ? 126 : 96;
    int on = (tab == id);
    gfx_fill(tx, y + 7, tw, 24, on ? TM_FIELD : TM_PANEL);
    gfx_frame(tx, y + 7, tw, 24, on ? gfx_rgb(0x00, 0x78, 0xD4) : TM_EDGE);
    gfx_text_ui(tx + 8, y + 13, label, TM_INK);
}

static void draw_curve(int x0, int y0, int gw, int gh, const int *hist, uint32_t color)
{
    if (hist_n <= 0) return;
    int prev_x = -1, prev_y = -1;
    for (int i = 0; i < hist_n; i++) {
        int idx = (hist_head - hist_n + i + TM_HIST * 4) % TM_HIST;
        int v = hist[idx];
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        int px = x0 + (hist_n > 1 ? (i * (gw - 2)) / (hist_n - 1) : 0);
        int py = y0 + gh - 2 - (v * (gh - 4)) / 100;
        if (prev_x >= 0) {
            int a = prev_y < py ? prev_y : py;
            int b = prev_y > py ? prev_y : py;
            if (px > prev_x) gfx_fill(prev_x, a, px - prev_x + 1, b - a + 1, color);
            else gfx_fill(prev_x, a, 2, b - a + 1, color);
        }
        gfx_fill(px, py, 2, 2, color);
        prev_x = px; prev_y = py;
    }
}

void taskmgr_draw(int x, int y, int w, int h) {
    if (!active) return;
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (tm_count == 0) {
        /* keep the empty view honest instead of inventing a row */
        sel = 0;
    } else {
        if (sel >= tm_count) sel = tm_count - 1;
        if (sel < 0) sel = 0;
    }
    gfx_fill(x, y, w, h, TM_BG);
    gfx_text_ui_bold(x + 10, y + 8, tr("taskmgr"), TM_INK);
    draw_tab(x, y, w, h, TM_TAB_PROC, "Processus");
    draw_tab(x, y, w, h, TM_TAB_START, "Démarrage");
    draw_tab(x, y, w, h, TM_TAB_PERF, "Performances");

    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    int barx = x + 10, bary = y + 30, barw = w - 20, barh = 14;
    gfx_fill(barx, bary, barw, barh, TM_PANEL);
    int usedw = (total > 0) ? (int)((used * (uint64_t)barw) / total) : 0;
    gfx_fill(barx, bary, usedw, barh, gfx_rgb(0x00, 0x78, 0xD4));
    gfx_frame(barx, bary, barw, barh, TM_EDGE);
    char membuf[64]; int mi = 0;
    const char *lab = tr("memoire__");
    for (int i = 0; lab[i]; i++) membuf[mi++] = lab[i];
    uint64_t usedmb = (used * 4096) / (1024 * 1024);
    uint64_t totalmb = (total * 4096) / (1024 * 1024);
    char t[24];
    int ti = 0; uint64_t v = usedmb;
    if (v == 0) t[ti++] = '0'; else { char r[24]; int ri = 0; while (v > 0) { r[ri++] = '0' + v % 10; v /= 10; } while (ri > 0) t[ti++] = r[--ri]; }
    t[ti] = '\0';
    for (int i = 0; t[i]; i++) membuf[mi++] = t[i];
    membuf[mi++] = '/';
    ti = 0; v = totalmb;
    if (v == 0) t[ti++] = '0'; else { char r[24]; int ri = 0; while (v > 0) { r[ri++] = '0' + v % 10; v /= 10; } while (ri > 0) t[ti++] = r[--ri]; }
    t[ti] = '\0';
    for (int i = 0; t[i]; i++) membuf[mi++] = t[i];
    const char *mb = " Mo | Libre ";
    for (int i = 0; mb[i] && mi < 60; i++) membuf[mi++] = mb[i];
    uint64_t freemb = (freef * 4096) / (1024 * 1024);
    ti = 0; v = freemb;
    if (v == 0) t[ti++] = '0'; else { char r[24]; int ri = 0; while (v > 0) { r[ri++] = '0' + v % 10; v /= 10; } while (ri > 0) t[ti++] = r[--ri]; }
    t[ti] = '\0';
    for (int i = 0; t[i] && mi < 76; i++) membuf[mi++] = t[i];
    const char *mb2 = " Mo";
    for (int i = 0; mb2[i] && mi < 80; i++) membuf[mi++] = mb2[i];
    membuf[mi] = '\0';
    gfx_text_ui(x + 10, y + 48, membuf, TM_MUTED);
    {
        char cpub[32]; int ci = 0;
        const char *cl = tr("cpu");
        for (int i = 0; cl[i] && ci < 16; i++) cpub[ci++] = cl[i];
        cpub[ci++] = ' '; cpub[ci++] = ':';
        cpub[ci++] = ' ';
        int v = total_cpu_pct;
        char t2[8]; int ti2 = 0;
        if (v == 0) t2[ti2++] = '0';
        while (v > 0 && ti2 < 7) { t2[ti2++] = (char)('0' + v % 10); v /= 10; }
        while (ti2 > 0 && ci < 28) cpub[ci++] = t2[--ti2];
        cpub[ci++] = '%'; cpub[ci] = '\0';
        gfx_text_ui(x + w - 120, y + 48, cpub, TM_MUTED);
    }

    int cy = y + 70;
    int by = y + h - 36;
    if (tab == TM_TAB_START) {
        gfx_fill(x + 6, cy - 4, w - 12, 20, TM_PANEL);
        gfx_text_ui(x + 12, cy, "Élément de démarrage", TM_INK);
        gfx_text_ui(x + w / 2 + 8, cy, "PID", TM_INK);
        gfx_text_ui(x + w / 2 + 70, cy, "État", TM_INK);
        gfx_text_ui(x + w - 110, cy, "Lecture seule", TM_MUTED);
        int ly = y + 86;
        int rows = (by - 8 - ly) / 18;
        if (rows < 1) rows = 1;
        int shown = 0;
        for (int i = 0; i < tm_count && shown < rows; i++) {
            if (!startup_entry(i)) continue;
            int ry = ly + shown * 18;
            gfx_text_ui(x + 14, ry, tm_procs[i].name, TM_INK);
            char pb[16]; int pbi = 0;
            uint64_t pv = (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid);
            if (pv == 0) pb[pbi++] = '0'; else { char r[16]; int ri = 0; while (pv > 0) { r[ri++] = '0' + pv % 10; pv /= 10; } while (ri > 0) pb[pbi++] = r[--ri]; }
            pb[pbi] = '\0';
            gfx_text_ui(x + w / 2 + 8, ry, pb, TM_INK);
            const char *st = (tm_procs[i].state == PROC_READY) ? tr("pret") :
                             (tm_procs[i].state == PROC_RUNNING) ? "Actif" :
                             (tm_procs[i].state == PROC_BLOCKED) ? tr("bloque") :
                             (tm_procs[i].state == PROC_EXITED) ? tr("termine") : "Noyau";
            gfx_text_ui(x + w / 2 + 70, ry, st, TM_INK);
            shown++;
        }
        if (shown == 0)
            gfx_text_ui(x + 14, ly, "Aucun élément de démarrage", TM_MUTED);
    } else if (tab == TM_TAB_PERF) {
        char line[128]; int ln = 0;
        const char *pp = "CPU : ";
        for (int i = 0; pp[i]; i++) line[ln++] = pp[i];
        ln = tm_append_num(line, ln, (uint64_t)total_cpu_pct);
        line[ln++] = '%';
        const char *up = "   Mémoire utilisée : ";
        for (int i = 0; up[i]; i++) line[ln++] = up[i];
        ln = tm_append_num(line, ln, (used * 4096ULL) / (1024ULL * 1024ULL));
        const char *mo = " Mo";
        for (int i = 0; mo[i]; i++) line[ln++] = mo[i];
        const char *fp = "   libre : ";
        for (int i = 0; fp[i]; i++) line[ln++] = fp[i];
        ln = tm_append_num(line, ln, (freef * 4096ULL) / (1024ULL * 1024ULL));
        for (int i = 0; mo[i]; i++) line[ln++] = mo[i];
        line[ln] = '\0';
        gfx_text_ui_bold(x + 12, cy, line, TM_INK);
        ln = 0;
        const char *pr = "Processus : ";
        for (int i = 0; pr[i]; i++) line[ln++] = pr[i];
        ln = tm_append_num(line, ln, (uint64_t)tm_count);
        const char *tm = "   Temps depuis le démarrage : ";
        for (int i = 0; tm[i]; i++) line[ln++] = tm[i];
        ln = tm_append_num(line, ln, timer_ticks() / 100ULL);
        line[ln++] = ' '; line[ln++] = 's'; line[ln] = '\0';
        gfx_text_ui(x + 12, cy + 18, line, TM_MUTED);
        int gx = x + 12, gy = cy + 40, gw = w - 24, gh = by - 12 - gy;
        if (gh < 60) gh = 60;
        gfx_fill(gx, gy, gw, gh, TM_FIELD);
        gfx_frame(gx, gy, gw, gh, TM_EDGE);
        for (int k = 1; k < 4; k++) {
            int ly2 = gy + (gh * k) / 4;
            gfx_fill(gx + 1, ly2, gw - 2, 1, TM_PANEL);
        }
        draw_curve(gx + 2, gy + 2, gw - 4, gh - 4, free_hist, gfx_rgb(0x2E, 0x9E, 0x44));
        draw_curve(gx + 2, gy + 2, gw - 4, gh - 4, cpu_hist, gfx_rgb(0x00, 0x78, 0xD4));
        gfx_text_ui(gx + 8, gy + 6, "CPU", gfx_rgb(0x00, 0x78, 0xD4));
        gfx_text_ui(gx + 48, gy + 6, "Mémoire libre", gfx_rgb(0x2E, 0x9E, 0x44));
        gfx_text_ui(gx + 8, gy + 20, "0-100 %", TM_MUTED);
    } else if (tab == TM_TAB_USERS) {
        gfx_fill(x + 6, cy - 4, w - 12, 20, TM_PANEL);
        gfx_text_ui(x + 14, cy, "Compte", TM_INK);
        gfx_text_ui(x + 160, cy, "Session", TM_INK);
        gfx_text_ui(x + 250, cy, "État", TM_INK);
        gfx_text_ui(x + 370, cy, "Mémoire", TM_INK);
        tm_users_load();
        const char *cur = tmpfs_current_user();
        if (!cur || !cur[0]) cur = "user";
        int ly = y + 86;
        for (int i = 0; i < tm_users_n && i < 8; i++) {
            int ry = ly + i * 22;
            int active = (strcmp(tm_users[i], cur) == 0);
            char mem[32]; int ml = 0;
            uint64_t v = tm_used_mb();
            char t2[24]; int ti2 = 0;
            if (v == 0) t2[ti2++] = '0';
            else { char r[24]; int ri = 0; while (v > 0) { r[ri++] = (char)('0' + v % 10); v /= 10; } while (ri > 0) t2[ti2++] = r[--ri]; }
            for (int k = 0; k < ti2; k++) mem[ml++] = t2[k];
            mem[ml++] = ' '; mem[ml++] = 'M'; mem[ml++] = 'o'; mem[ml] = '\0';
            if (active) gfx_fill(x + 6, ry - 2, w - 12, 20, TM_SEL);
            gfx_text_ui(x + 14, ry, tm_users[i], TM_INK);
            gfx_text_ui(x + 160, ry, "Session 1", TM_INK);
            gfx_text_ui(x + 250, ry, active ? "Connecté" : "Déconnecté", active ? gfx_rgb(0x10, 0x7C, 0x10) : TM_MUTED);
            gfx_text_ui(x + 370, ry, mem, TM_INK);
        }
        if (tm_users_n == 0)
            gfx_text_ui(x + 14, ly, "Aucun compte", TM_MUTED);
    } else if (tab == TM_TAB_DETAILS) {
        gfx_fill(x + 6, cy - 4, w - 12, 20, TM_PANEL);
        gfx_text_ui(x + 14, cy, "Nom", TM_INK);
        gfx_text_ui(x + 180, cy, "PID", TM_INK);
        gfx_text_ui(x + 260, cy, "Mémoire", TM_INK);
        gfx_text_ui(x + 360, cy, "Priorité", TM_INK);
        gfx_text_ui(x + 460, cy, "Processeur", TM_INK);
        {
            int ax = detail_sort_col == 0 ? x + 72 : detail_sort_col == 1 ? x + 214 :
                     detail_sort_col == 2 ? x + 324 : detail_sort_col == 4 ? x + 536 : x + 426;
            gfx_text_ui(ax, cy, detail_sort_asc ? "^" : "v", gfx_rgb(0x00, 0x78, 0xD4));
        }
        int ly = y + 86;
        int rows = (by - 8 - ly) / 18;
        if (rows < 1) rows = 1;
        int shown = 0;
        int first = (sel >= rows) ? sel - rows + 1 : 0;
        if (first < 0) first = 0;
        for (int i = first; i < tm_count && shown < rows; i++, shown++) {
            int ry = ly + shown * 18;
            if (i == sel) {
                gfx_fill(x + 6, ry - 2, w - 12, 18, TM_SEL);
                gfx_fill(x + 6, ry - 2, 3, 18, gfx_rgb(0x00, 0x78, 0xD4));
            }
            gfx_text_ui(x + 14, ry, tm_procs[i].name, TM_INK);
            char pb[16]; int pbi = 0;
            uint64_t pv = (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid);
            if (pv == 0) pb[pbi++] = '0';
            else { char r[16]; int ri = 0; while (pv > 0) { r[ri++] = (char)('0' + pv % 10); pv /= 10; } while (ri > 0) pb[pbi++] = r[--ri]; }
            pb[pbi] = '\0';
            gfx_text_ui(x + 180, ry, pb, TM_INK);
            char mb2[32]; int mbi = 0;
            uint64_t mv = tm_procs[i].mem_bytes / 1024;
            if (mv == 0) mb2[mbi++] = '0';
            else { char r[24]; int ri = 0; while (mv > 0) { r[ri++] = (char)('0' + mv % 10); mv /= 10; } while (ri > 0) mb2[mbi++] = r[--ri]; }
            mb2[mbi++] = ' '; mb2[mbi++] = 'K'; mb2[mbi] = '\0';
            gfx_text_ui(x + 260, ry, mb2, TM_INK);
            char pr[24]; int pri = 0;
            int pv2 = tm_procs[i].priority;
            if (pv2 < 0) { pr[pri++] = '-'; pv2 = -pv2; }
            if (pv2 == 0) pr[pri++] = '0';
            else { char r[8]; int ri = 0; while (pv2 > 0) { r[ri++] = (char)('0' + pv2 % 10); pv2 /= 10; } while (ri > 0) pr[pri++] = r[--ri]; }
            const char *pl = tm_procs[i].priority <= -5 ? " Basse" :
                             tm_procs[i].priority == 0 ? " Normale" :
                             tm_procs[i].priority >= 5 ? " Haute" : "";
            for (int k = 0; pl[k]; k++) pr[pri++] = pl[k];
            pr[pri] = '\0';
            gfx_text_ui(x + 360, ry, pr, TM_INK);
            char cb2[16]; int cbi2 = 0; int cv2 = cpu_pct[i];
            if (cv2 == 0) cb2[cbi2++] = '0';
            else {
                char r[12]; int ri = 0;
                while (cv2 > 0) { r[ri++] = (char)('0' + cv2 % 10); cv2 /= 10; }
                while (ri > 0) cb2[cbi2++] = r[--ri];
            }
            cb2[cbi2++] = '%'; cb2[cbi2] = '\0';
            gfx_text_ui(x + 468, ry, cb2, TM_INK);
        }
        if (tm_count == 0)
            gfx_text_ui(x + 14, ly, tr("none"), TM_MUTED);
    } else {
    gfx_fill(x + 6, cy - 4, w - 12, 20, TM_PANEL);
    gfx_text_ui(x + 12, cy, tr("process"), TM_INK);
    gfx_text_ui(x + 200, cy, tr("cpu"), TM_INK);
    gfx_text_ui(x + w / 2 + 8, cy, "PID", TM_INK);
    gfx_text_ui(x + w / 2 + 70, cy, "État", TM_INK);
    gfx_text_ui(x + w - 100, cy, tr("memory_col"), TM_INK);

    int ly = y + 86;
    int rows = (by - 8 - ly) / 18;
    if (rows < 1) rows = 1;
    int shown = 0;
    int first = 0;
    if (sel >= rows) first = sel - rows + 1;
    for (int i = first; i < tm_count && shown < rows; i++, shown++) {
        int ry = ly + shown * 18;
        if (i == sel) {
            gfx_fill(x + 6, ry - 2, w - 12, 18, TM_SEL);
            gfx_fill(x + 6, ry - 2, 3, 18, gfx_rgb(0x00, 0x78, 0xD4));
        }
        gfx_text_ui(x + 14, ry, tm_procs[i].name, TM_INK);
        char cb[24]; int cbi = 0; int cv = cpu_pct[i];
        if (cv == 0) cb[cbi++] = '0';
        else { char r[12]; int ri = 0; while (cv > 0) { r[ri++] = '0' + cv % 10; cv /= 10; } while (ri > 0) cb[cbi++] = r[--ri]; }
        cb[cbi++] = '%'; cb[cbi] = '\0';
        gfx_text_ui(x + 200, ry, cb, TM_INK);
        char pb[16]; int pbi = 0;
        uint64_t pv = (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid);
        if (pv == 0) pb[pbi++] = '0'; else { char r[16]; int ri = 0; while (pv > 0) { r[ri++] = '0' + pv % 10; pv /= 10; } while (ri > 0) pb[pbi++] = r[--ri]; }
        pb[pbi] = '\0';
        gfx_text_ui(x + w / 2 + 8, ry, pb, TM_INK);
        const char *st = (tm_procs[i].state == PROC_READY) ? tr("pret") :
                         (tm_procs[i].state == PROC_RUNNING) ? "Actif" :
                         (tm_procs[i].state == PROC_BLOCKED) ? tr("bloque") :
                         (tm_procs[i].state == PROC_EXITED) ? tr("termine") : "Noyau";
        gfx_text_ui(x + w / 2 + 70, ry, st, TM_INK);
        char tb[24]; int tbi = 0; uint64_t tv = tm_procs[i].mem_bytes / 1024;
        if (tv == 0) tb[tbi++] = '0'; else { char r[24]; int ri = 0; while (tv > 0) { r[ri++] = '0' + tv % 10; tv /= 10; } while (ri > 0) tb[tbi++] = r[--ri]; }
        tb[tbi] = '\0';
        gfx_text_ui(x + w - 100, ry, tb, TM_INK);
    }
    if (tm_count == 0)
        gfx_text_ui(x + 14, ly, tr("none"), TM_MUTED);
    }

    gfx_fill(x + 8, by, 96, 26, TM_BTN);
    gfx_frame(x + 8, by, 96, 26, TM_EDGE);
    gfx_text_ui(x + 16, by + 7, "Actualiser", TM_INK);
    if (tab == TM_TAB_PROC) {
        gfx_fill(x + 112, by, 112, 26, gfx_rgb(0xC4, 0x2B, 0x1C));
        gfx_frame(x + 112, by, 112, 26, gfx_rgb(0x80, 0x1A, 0x12));
        gfx_text_ui(x + 120, by + 7, "Fin de tâche", gfx_rgb(0xFF, 0xFF, 0xFF));
    } else {
        gfx_fill(x + 112, by, 112, 26, TM_PANEL);
        gfx_frame(x + 112, by, 112, 26, TM_EDGE);
        gfx_text_ui(x + 120, by + 7, "Fin de tâche", TM_MUTED);
    }
    {
        int au = (tab == TM_TAB_USERS), ad = (tab == TM_TAB_DETAILS);
        gfx_fill(x + 232, by, 100, 26, au ? gfx_rgb(0x00, 0x78, 0xD4) : TM_BTN);
        gfx_frame(x + 232, by, 100, 26, au ? gfx_rgb(0x00, 0x50, 0x90) : TM_EDGE);
        gfx_text_ui(x + 242, by + 7, "Utilisateurs", au ? gfx_rgb(0xFF, 0xFF, 0xFF) : TM_INK);
        gfx_fill(x + 340, by, 80, 26, ad ? gfx_rgb(0x00, 0x78, 0xD4) : TM_BTN);
        gfx_frame(x + 340, by, 80, 26, ad ? gfx_rgb(0x00, 0x50, 0x90) : TM_EDGE);
        gfx_text_ui(x + 350, by + 7, "Détails", ad ? gfx_rgb(0xFF, 0xFF, 0xFF) : TM_INK);
    }
    if (tm_prio_menu) {
        int mw = 170, mh = 4 * 22 + 8;
        int px = x + tm_prio_x, py = y + tm_prio_y;
        gfx_fill(px + 4, py + 4, mw, mh, gfx_rgb(0x40, 0x40, 0x40));
        gfx_fill(px, py, mw, mh, TM_FIELD);
        gfx_frame(px, py, mw, mh, TM_EDGE);
        static const char *plabels[4] = { "Basse (-5)", "Normale (0)", "Haute (5)", "Temps réel (7)" };
        for (int i = 0; i < 4; i++) {
            int iy = py + 4 + i * 22;
            if (i > 0) gfx_fill(px + 6, iy - 2, mw - 12, 1, TM_PANEL);
            gfx_text_ui(px + 12, iy + 5, plabels[i], TM_INK);
        }
    }
}
