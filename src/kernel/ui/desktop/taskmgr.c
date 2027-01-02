/* WindClone — Gestionnaire des tâches (Windows 11, lot 0.1.958).
 *
 * Fenêtre réelle branchée sur le noyau : liste des processus (proc_list),
 * groupes Applications / Processus d'arrière-plan repliables, tri par en-tête,
 * heure au choix (1 s ou 2 s), fin de tâche réelle avec refus des processus
 * critiques, Performances (UC 60 s, mémoire, disques, réseau), Démarrage
 * persistant (/startup.ini) et Utilisateurs (session courante).
 */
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
#include "win11.h"
#include "taskmgr_model.h"
#include "startup.h"
#include "disk.h"
#include "net.h"
#include "e1000.h"

#define TM_BG w11_bg()
#define TM_PANEL w11_layer()
#define TM_INK w11_ink()
#define TM_MUTED w11_muted()
#define TM_EDGE w11_border()
#define TM_FIELD w11_field()
#define TM_BTN w11_control()
#define TM_SEL w11_accent_soft()

#define TM_SW      172
#define TM_HEAD    48
#define TM_COL_H   30
#define TM_ROW_H   30
#define TM_FOOT    44
#define TM_HIST    60
#define TM_USERS_MAX 8
#define TM_MSG_TICKS 300

static int tm_append_num(char *buf, int p, uint64_t v)
{
    char t[24]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    else { while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } }
    while (ti > 0) buf[p++] = t[--ti];
    return p;
}

static int tm_cat(char *buf, int p, const char *s, int cap)
{
    int i = 0;
    while (s && s[i] && p < cap - 1) { buf[p++] = s[i]; i++; }
    buf[p] = '\0';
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
static int proc_sort_col = 0;   /* 0 naturel, 1 nom, 2 cpu, 3 pid, 4 etat, 5 memoire, 6 utilisateur */
static int proc_sort_asc = 1;
static int detail_sort_col = 0;   /* 0 name, 1 pid, 2 mem, 3 prio, 4 cpu */
static int detail_sort_asc = 1;
static int refresh_secs = 1;
static int proc_scroll = 0;
static int detail_scroll = 0;
static int start_scroll = 0;
static int apps_collapsed = 0;
static int bg_collapsed = 0;
static int tm_dirty = 1;
static int tm_win_w = 760, tm_win_h = 520;
static char tm_msg[96];
static uint64_t tm_msg_until = 0;
static int tm_prio_menu = 0;      /* 0 aucun, 1 priorites (Details), 2 menu processus */
static int tm_prio_x = 0, tm_prio_y = 0;
static int tm_prio_pid = -1;
static int tm_users_n = 0;
static char tm_users[TM_USERS_MAX][32];
static int cpu_hist[TM_HIST];
static int mem_hist[TM_HIST];
static int hist_n = 0;
static int hist_head = 0;
static int startup_sel = 0;
static int tm_add_mode = 0;
static char tm_add_buf[48];
static int tm_add_len = 0;

static void putnum(uint64_t v);
static void do_refresh(void);
static void log_users(void);
static void log_rows(void);
static void log_details_rows(void);
static void log_view(void);
static void print_selected(void);

static void tm_set_msg(const char *s)
{
    int i = 0;
    while (s && s[i] && i < (int)sizeof tm_msg - 1) { tm_msg[i] = s[i]; i++; }
    tm_msg[i] = '\0';
    tm_msg_until = timer_ticks() + TM_MSG_TICKS;
    tm_dirty = 1;
}

static const char *tm_state_label(int st)
{
    if (st == PROC_READY) return "Prêt";
    if (st == PROC_RUNNING) return "Actif";
    if (st == PROC_BLOCKED) return "Bloqué";
    if (st == PROC_EXITED) return "Terminé";
    if (st == PROC_STOPPED) return "Arrêté";
    if (st == PROC_KERNEL) return "Noyau";
    return "Inconnu";
}

static const char *tm_state_log(int st)
{
    return st == PROC_READY ? "ready" : st == PROC_RUNNING ? "running" :
           st == PROC_BLOCKED ? "blocked" : st == PROC_EXITED ? "exited" :
           st == PROC_STOPPED ? "stopped" : st == PROC_KERNEL ? "kernel" : "unknown";
}

static void tm_user_str(int pid, char *out, int cap)
{
    uint32_t uid = proc_uid_of_pid(pid);
    const char *u = NULL;
    if (pid > 0 && uid != 0) u = tmpfs_current_user();
    if (!u || !u[0]) u = (pid > 0 && uid == 0) ? "SYSTEM" : "user";
    int i = 0;
    while (u[i] && i < cap - 1) { out[i] = u[i]; i++; }
    out[i] = '\0';
}

static int tm_is_app(int i)
{
    if (i < 0 || i >= tm_count) return 0;
    if (tm_procs[i].pid <= 0) return 0;
    return desktop_pid_has_window(tm_procs[i].pid) ? 1 : 0;
}

/* Build the visible process rows: two collapsible group headers, Applications
 * first (processes that own an open window), then background processes. */
static int tm_build_disp(int *kind, int *idx, int *n)
{
    int appn = 0, bgn = 0, k = 0;
    for (int i = 0; i < tm_count; i++) {
        if (tm_is_app(i)) appn++; else bgn++;
    }
    kind[k] = 10; idx[k] = appn; k++;
    if (!apps_collapsed) {
        for (int i = 0; i < tm_count; i++)
            if (tm_is_app(i)) { kind[k] = 1; idx[k] = i; k++; }
    }
    kind[k] = 11; idx[k] = bgn; k++;
    if (!bg_collapsed) {
        for (int i = 0; i < tm_count; i++)
            if (!tm_is_app(i)) { kind[k] = 1; idx[k] = i; k++; }
    }
    if (n) *n = k;
    return k;
}

static int tm_disp_pos(int target)
{
    int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
    tm_build_disp(kind, idx, &n);
    for (int i = 0; i < n; i++)
        if (kind[i] == 1 && idx[i] == target) return i;
    return -1;
}

static int tm_rows_vis(void)
{
    int rows_y = TM_HEAD + TM_COL_H;
    int bottom = tm_win_h - TM_FOOT - 4;
    int rows = (bottom - rows_y) / TM_ROW_H;
    if (rows < 1) rows = 1;
    return rows;
}

static void tm_clamp_proc_scroll(void)
{
    int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
    tm_build_disp(kind, idx, &n);
    int rows = tm_rows_vis();
    int maxs = n - rows;
    if (maxs < 0) maxs = 0;
    if (proc_scroll > maxs) proc_scroll = maxs;
    if (proc_scroll < 0) proc_scroll = 0;
}

static void tm_ensure_visible(int target)
{
    int pos = tm_disp_pos(target);
    if (pos < 0) return;
    int rows = tm_rows_vis();
    if (pos < proc_scroll) proc_scroll = pos;
    if (pos >= proc_scroll + rows) proc_scroll = pos - rows + 1;
    tm_clamp_proc_scroll();
}

static void tm_sort_proc(void)
{
    if (proc_sort_col == 0 || tm_count <= 1) return;
    int keep_pid = (sel >= 0 && sel < tm_count) ? tm_procs[sel].pid : -9999;
    /* Tri stable par echanges adjacents : le gestionnaire ne compte que
     * quelques dizaines de taches, et l'ordre des PID egaux reste stable. */
    for (int i = 0; i < tm_count; i++) {
        for (int j = 0; j + 1 < tm_count - i; j++) {
            int a = j, b = j + 1;
            int less = 0, gt = 0;
            if (proc_sort_col == 1) {
                int c = strcmp(tm_procs[a].name, tm_procs[b].name);
                less = c < 0; gt = c > 0;
            } else if (proc_sort_col == 2) {
                less = cpu_pct[a] < cpu_pct[b]; gt = cpu_pct[a] > cpu_pct[b];
            } else if (proc_sort_col == 3) {
                less = tm_procs[a].pid < tm_procs[b].pid; gt = tm_procs[a].pid > tm_procs[b].pid;
            } else if (proc_sort_col == 4) {
                less = tm_procs[a].state < tm_procs[b].state; gt = tm_procs[a].state > tm_procs[b].state;
            } else if (proc_sort_col == 5) {
                less = tm_procs[a].mem_bytes < tm_procs[b].mem_bytes;
                gt = tm_procs[a].mem_bytes > tm_procs[b].mem_bytes;
            } else if (proc_sort_col == 6) {
                uint32_t ua = proc_uid_of_pid(tm_procs[a].pid);
                uint32_t ub = proc_uid_of_pid(tm_procs[b].pid);
                less = ua < ub; gt = ua > ub;
            }
            int swap = proc_sort_asc ? gt : less;
            if (!swap && less == gt) {
                int c = tm_procs[a].pid - tm_procs[b].pid;
                swap = proc_sort_asc ? c > 0 : c < 0;
            }
            if (swap) {
                struct proc_info tp = tm_procs[a]; tm_procs[a] = tm_procs[b]; tm_procs[b] = tp;
                int tc = cpu_pct[a]; cpu_pct[a] = cpu_pct[b]; cpu_pct[b] = tc;
            }
        }
    }
    for (int i = 0; i < tm_count; i++)
        if (tm_procs[i].pid == keep_pid) { sel = i; break; }
    if (sel < 0 || sel >= tm_count) sel = 0;
}

static void tm_load_keep(int keep_pid)
{
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (keep_pid != -9999) {
        for (int i = 0; i < tm_count; i++)
            if (tm_procs[i].pid == keep_pid) { sel = i; break; }
    }
    if (sel < 0) sel = 0;
    if (sel >= tm_count) sel = tm_count > 0 ? tm_count - 1 : 0;
    if (tab == TM_TAB_PROC) tm_sort_proc();
}

static void tm_load(void)
{
    int keep = (tm_count > 0 && sel >= 0 && sel < tm_count) ? tm_procs[sel].pid : -9999;
    tm_load_keep(keep);
}

static const char *proc_sort_key(void)
{
    return proc_sort_col == 1 ? "name" : proc_sort_col == 2 ? "cpu" :
           proc_sort_col == 3 ? "pid" : proc_sort_col == 4 ? "state" :
           proc_sort_col == 5 ? "mem" : proc_sort_col == 6 ? "user" : "none";
}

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
    mem_hist[hist_head] = 100 - free_pct_now();
    if (mem_hist[hist_head] < 0) mem_hist[hist_head] = 0;
    if (mem_hist[hist_head] > 100) mem_hist[hist_head] = 100;
    hist_head = (hist_head + 1) % TM_HIST;
    if (hist_n < TM_HIST) hist_n++;
}

static void tm_ip_str(const uint8_t *a, char *out)
{
    int p = 0;
    for (int k = 0; k < 4; k++) {
        p = tm_append_num(out, p, a ? a[k] : 0);
        if (k < 3) out[p++] = '.';
    }
    out[p] = '\0';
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
    {
        int nh = disk_hw_count();
        if (nh <= 0) serial_write("taskmgr: perf disk none\n");
        for (int i = 0; i < nh; i++) {
            struct wc_disk_info d;
            if (disk_hw_get(i, &d) != 0) continue;
            serial_write("taskmgr: perf disk name=");
            serial_write(d.name);
            serial_write(" sectors=");
            putnum(d.sectors);
            serial_write(" mb=");
            putnum((d.sectors * 512ULL) / (1024ULL * 1024ULL));
            serial_write(" model=");
            serial_write(d.model[0] ? d.model : "disque");
            serial_write("\n");
        }
        int nv = volume_count();
        for (int i = 0; i < nv; i++) {
            struct wc_volume_info v;
            if (volume_get(i, &v) != 0) continue;
            serial_write("taskmgr: perf volume ");
            char l[3]; l[0] = v.letter; l[1] = ':'; l[2] = '\0';
            serial_write(l);
            serial_write(" total=");
            putnum(v.total_bytes / (1024ULL * 1024ULL));
            serial_write("MB free=");
            putnum(v.free_bytes / (1024ULL * 1024ULL));
            serial_write("MB fstype=");
            serial_write(v.fstype[0] ? v.fstype : "store");
            serial_write("\n");
        }
    }
    {
        uint64_t txf = 0, rxf = 0, txb = 0, rxb = 0;
        e1000_stats(&txf, &rxf, &txb, &rxb);
        char ip[20], gw[20], mac[20];
        const uint8_t *le = net_lease_ip();
        const uint8_t *ga = net_lease_gateway();
        uint8_t m[6];
        tm_ip_str(le, ip);
        tm_ip_str(ga, gw);
        e1000_mac(m);
        int p = 0;
        for (int k = 0; k < 6; k++) {
            const char *hex = "0123456789abcdef";
            if (k) mac[p++] = ':';
            mac[p++] = hex[(m[k] >> 4) & 15];
            mac[p++] = hex[m[k] & 15];
        }
        mac[p] = '\0';
        serial_write("taskmgr: perf net link=");
        putnum((uint64_t)(net_link_up() ? 1 : 0));
        serial_write(" dhcp=");
        putnum((uint64_t)(net_dhcp_enabled() ? 1 : 0));
        serial_write(" lease=");
        putnum((uint64_t)(net_lease_valid() ? 1 : 0));
        serial_write(" ip=");
        serial_write(ip);
        serial_write(" gw=");
        serial_write(gw);
        serial_write(" mac=");
        serial_write(mac);
        serial_write(" rxframes=");
        putnum(rxf);
        serial_write(" txframes=");
        putnum(txf);
        serial_write(" rxbytes=");
        putnum(rxb);
        serial_write(" txbytes=");
        putnum(txb);
        serial_write("\n");
    }
}

static void startup_clamp(void)
{
    int n = startup_count();
    if (startup_sel >= n) startup_sel = n > 0 ? n - 1 : 0;
    if (startup_sel < 0) startup_sel = 0;
}

static void log_startup(void)
{
    int n = startup_count();
    startup_clamp();
    serial_write("taskmgr: startup ");
    putnum((uint64_t)n);
    serial_write(" entries\n");
    for (int i = 0; i < n; i++) {
        serial_write("taskmgr: startup_row name ");
        serial_write(startup_name(i));
        serial_write(" state ");
        serial_write(startup_is_enabled(i) ? "active" : "desactive");
        serial_write(" source /startup.ini\n");
    }
    for (int i = 0; i < tm_count; i++) {
        if (!(tm_procs[i].parent == 0 || tm_procs[i].state == PROC_KERNEL)) continue;
        serial_write("taskmgr: startup_row pid ");
        putnum((uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        serial_write(" name ");
        serial_write(tm_procs[i].name);
        serial_write(" state ");
        serial_write(tm_state_log(tm_procs[i].state));
        serial_write("\n");
    }
}

static void startup_toggle_sel(void)
{
    int n = startup_count();
    startup_clamp();
    if (n <= 0) {
        serial_write("taskmgr: startup none\n");
        tm_set_msg("Aucun programme de démarrage");
        return;
    }
    int now = startup_is_enabled(startup_sel);
    const char *name = startup_name(startup_sel);
    char copy[48];
    int k = 0;
    while (name[k] && k < 47) { copy[k] = name[k]; k++; }
    copy[k] = '\0';
    startup_set_enabled(startup_sel, !now);
    serial_write("taskmgr: startup toggle ");
    serial_write(copy);
    serial_write(!now ? " enabled\n" : " disabled\n");
    tm_set_msg(!now ? "Démarrage activé (enregistré)" : "Démarrage désactivé (enregistré)");
    log_startup();
    tm_dirty = 1;
}

static void startup_start_add(void)
{
    tm_add_mode = 1;
    tm_add_len = 0;
    tm_add_buf[0] = '\0';
    serial_write("taskmgr: startup add prompt\n");
    tm_dirty = 1;
}

static void startup_finish_add(void)
{
    tm_add_buf[tm_add_len] = '\0';
    int r = (tm_add_len > 0) ? startup_add(tm_add_buf) : -1;
    serial_write("taskmgr: startup add ");
    serial_write(tm_add_buf);
    serial_write(r >= 0 ? " ok\n" : " refuse\n");
    if (r >= 0) {
        startup_sel = r;
        startup_clamp();
        log_startup();
        tm_set_msg("Programme de démarrage ajouté");
    } else {
        tm_set_msg("Commande de démarrage refusée");
    }
    tm_add_mode = 0;
    tm_add_len = 0;
    tm_add_buf[0] = '\0';
    tm_dirty = 1;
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
                pct = wc_task_cpu_pct(prev_ticks[k], ct, dt);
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
    if (tab == TM_TAB_PROC) {
        uint64_t totalf = pmm_total_frames();
        uint64_t freef = pmm_free_frames();
        uint64_t used = totalf > freef ? totalf - freef : 0;
        serial_write("taskmgr: sample cpu=");
        putnum((uint64_t)total_cpu_pct);
        serial_write("% mem=");
        putnum((used * 4096ULL) / (1024ULL * 1024ULL));
        serial_write("MB procs=");
        putnum((uint64_t)tm_count);
        serial_write("\n");
        for (int i = 0; i < tm_count; i++) {
            serial_write("taskmgr: metric pid ");
            putnum((uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
            serial_write(" name ");
            serial_write(tm_procs[i].name);
            serial_write(" cpu ");
            putnum((uint64_t)cpu_pct[i]);
            serial_write("% mem ");
            putnum(tm_procs[i].mem_bytes / 1024);
            serial_write("K state ");
            serial_write(tm_state_log(tm_procs[i].state));
            serial_write("\n");
        }
    }
    prev_n = tm_count;
    for (int i = 0; i < tm_count && i < PROC_MAX; i++) {
        prev_pid[i] = tm_procs[i].pid;
        prev_ticks[i] = tm_procs[i].cpu_ticks;
    }
    prev_total_ticks = total;
    prev_sample_tick = now;
    tm_dirty = 1;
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
        uint64_t sz = tmpfs_size(idx);
        char buf[2048];
        if (sz > 0 && sz < sizeof buf && tmpfs_read(idx, 0, buf, sz) == (int64_t)sz) {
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
        int activeu = (strcmp(tm_users[i], cur) == 0);
        serial_write("taskmgr: user ");
        serial_write(tm_users[i]);
        serial_write(" session 1 state ");
        serial_write(activeu ? "connected" : "disconnected");
        serial_write(" mem ");
        putnum(tm_used_mb());
        serial_write("MB active=");
        serial_write(activeu ? "1" : "0");
        serial_write("\n");
    }
    serial_write("taskmgr: current session user ");
    serial_write(cur);
    serial_write(" session=1\n");
}

static void tm_fill_rows(struct wc_task_row *rows)
{
    for (int i = 0; i < tm_count; i++) {
        const char *nm = tm_procs[i].name;
        int k = 0;
        while (nm[k] && k < 23) { rows[i].name[k] = nm[k]; k++; }
        rows[i].name[k] = '\0';
        rows[i].pid = tm_procs[i].pid;
        rows[i].mem_bytes = tm_procs[i].mem_bytes;
        rows[i].priority = tm_procs[i].priority;
        rows[i].cpu_pct = cpu_pct[i];
    }
}

static void tm_apply_order(const int *order, int n)
{
    static struct proc_info tprocs[PROC_MAX];
    static int tprev_pid[PROC_MAX];
    static uint64_t tprev_ticks[PROC_MAX];
    static int tcpu_pct[PROC_MAX];
    if (n < 0) n = 0;
    if (n > PROC_MAX) n = PROC_MAX;
    for (int i = 0; i < n; i++) {
        int s = order[i];
        tprocs[i] = tm_procs[s];
        tprev_pid[i] = prev_pid[s];
        tprev_ticks[i] = prev_ticks[s];
        tcpu_pct[i] = cpu_pct[s];
    }
    for (int i = 0; i < n; i++) {
        tm_procs[i] = tprocs[i];
        prev_pid[i] = tprev_pid[i];
        prev_ticks[i] = tprev_ticks[i];
        cpu_pct[i] = tcpu_pct[i];
    }
}

/* C++ TaskModel: column comparator + stable adjacent-exchange sort. */
static void detail_sort_now(void)
{
    if (tm_count <= 0) return;
    struct wc_task_row rows[PROC_MAX];
    int order[PROC_MAX];
    tm_fill_rows(rows);
    wc_task_sort(order, rows, tm_count, detail_sort_col, detail_sort_asc);
    tm_apply_order(order, tm_count);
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
    detail_scroll = 0;
    serial_write("taskmgr: details sort ");
    serial_write(detail_sort_key());
    serial_write(detail_sort_asc ? " asc\n" : " desc\n");
    print_selected();
    log_rows();
    log_details_rows();
    tm_dirty = 1;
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

static void log_view(void)
{
    if (tab != TM_TAB_PROC) return;
    int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
    tm_build_disp(kind, idx, &n);
    int appn = 0, bgn = 0;
    for (int i = 0; i < n; i++) {
        if (kind[i] == 10) appn = idx[i];
        if (kind[i] == 11) bgn = idx[i];
    }
    serial_write("taskmgr: view group apps count ");
    putnum((uint64_t)appn);
    serial_write(" collapsed ");
    putnum((uint64_t)apps_collapsed);
    serial_write("\n");
    serial_write("taskmgr: view group background count ");
    putnum((uint64_t)bgn);
    serial_write(" collapsed ");
    putnum((uint64_t)bg_collapsed);
    serial_write("\n");
    for (int i = 0; i < n; i++) {
        serial_write("taskmgr: view_row ");
        putnum((uint64_t)i);
        if (kind[i] == 10) {
            serial_write(" group apps\n");
        } else if (kind[i] == 11) {
            serial_write(" group background\n");
        } else {
            int p = idx[i];
            serial_write(" pid ");
            putnum((uint64_t)(tm_procs[p].pid < 0 ? 0 : tm_procs[p].pid));
            serial_write(" name ");
            serial_write(tm_procs[p].name);
            serial_write(" group ");
            serial_write(tm_is_app(p) ? "apps" : "background");
            serial_write(" cpu ");
            putnum((uint64_t)cpu_pct[p]);
            serial_write(" mem ");
            putnum(tm_procs[p].mem_bytes / 1024);
            serial_write("K user ");
            char ub[32]; tm_user_str(tm_procs[p].pid, ub, sizeof ub);
            serial_write(ub);
            serial_write(" state ");
            serial_write(tm_state_log(tm_procs[p].state));
            serial_write(" selected ");
            putnum((uint64_t)(p == sel ? 1 : 0));
            serial_write("\n");
        }
    }
}

static void do_refresh(void) {
    int keep_pid = (sel >= 0 && sel < tm_count) ? tm_procs[sel].pid : -9999;
    tm_load_keep(keep_pid);
    if (tab == TM_TAB_DETAILS && tm_count > 0) {
        /* C++ TaskModel::refresh: sort rows and keep selection on keep_pid. */
        struct wc_task_row rows[PROC_MAX];
        int order[PROC_MAX];
        int nsel = sel;
        tm_fill_rows(rows);
        wc_task_refresh(order, rows, tm_count, detail_sort_col, detail_sort_asc,
                        keep_pid, sel, &nsel);
        tm_apply_order(order, tm_count);
        sel = nsel;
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
    sel = wc_task_clamp(sel, tm_count);
    print_selected();
    log_rows();
    log_view();
    tm_dirty = 1;
}

static void set_tab(int t)
{
    if (t < 0 || t > 4) return;
    tm_prio_menu = 0;
    tab = t;
    tm_load();
    if (tab == TM_TAB_DETAILS) detail_sort_now();
    if (tab == TM_TAB_PROC) tm_clamp_proc_scroll();
    serial_write("taskmgr: tab ");
    serial_write(tab == TM_TAB_PROC ? "process" : tab == TM_TAB_START ? "startup" :
                 tab == TM_TAB_PERF ? "performance" : tab == TM_TAB_USERS ? "users" : "details");
    serial_write("\n");
    if (tab == TM_TAB_PERF) log_perf("tab");
    if (tab == TM_TAB_START) log_startup();
    if (tab == TM_TAB_USERS) log_users();
    if (tab == TM_TAB_DETAILS && tm_count > 0) {
        print_selected();
        log_rows();
        log_details_rows();
    }
    log_view();
    tm_dirty = 1;
}

void taskmgr_open(void) {
    active = 1;
    tab = TM_TAB_PROC;
    sel = 0;
    startup_sel = 0;
    tm_add_mode = 0;
    tm_add_len = 0;
    tm_add_buf[0] = '\0';
    esc_state = 0;
    tm_prev_left = 0;
    tm_prio_menu = 0;
    proc_scroll = 0;
    detail_scroll = 0;
    start_scroll = 0;
    apps_collapsed = 0;
    bg_collapsed = 0;
    tm_msg[0] = '\0';
    tm_msg_until = 0;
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
    cpu_hist[0] = 0; mem_hist[0] = 100 - free_pct_now();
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
    tm_dirty = 1;
    serial_write("taskmgr: opened\n");
    log_listing();
    print_selected();
    log_rows();
    log_view();
}

int taskmgr_active(void) { return active; }

void taskmgr_close(void) {
    if (!active) return;
    active = 0;
    tm_prio_menu = 0;
    tm_dirty = 0;
    serial_write("taskmgr: closed\n");
}

int taskmgr_dirty_take(void)
{
    int d = tm_dirty;
    tm_dirty = 0;
    return d;
}

static void proc_set_sort(int col)
{
    if (col < 1 || col > 6) return;
    if (proc_sort_col == col) proc_sort_asc = !proc_sort_asc;
    else { proc_sort_col = col; proc_sort_asc = 1; }
    tm_sort_proc();
    proc_scroll = 0;
    if (tm_count > 0) tm_ensure_visible(sel);
    serial_write("taskmgr: sort ");
    serial_write(proc_sort_key());
    serial_write(proc_sort_asc ? " asc\n" : " desc\n");
    if (tab == TM_TAB_PROC) log_rows();
    print_selected();
    log_view();
    tm_dirty = 1;
}

static void do_kill_selected(void) {
    if (tab != TM_TAB_PROC) {
        serial_write("taskmgr: cannot end this task\n");
        tm_set_msg("Fin de tâche indisponible sur cet onglet");
        return;
    }
    if (tm_count <= 0) return;
    if (sel >= tm_count) sel = tm_count - 1;
    if (sel < 0) sel = 0;
    int pid = tm_procs[sel].pid;
    char name[PROC_NAME_MAX];
    int ni = 0;
    for (; tm_procs[sel].name[ni] && ni < PROC_NAME_MAX - 1; ni++) name[ni] = tm_procs[sel].name[ni];
    name[ni] = '\0';
    if (pid <= 0 || tm_procs[sel].state == PROC_KERNEL || pid == proc_shell_pid()) {
        serial_write("taskmgr: cannot end this task\n");
        serial_write("taskmgr: critical process ");
        serial_write(name);
        serial_write(" pid ");
        putnum((uint64_t)(pid < 0 ? 0 : pid));
        serial_write(" refused\n");
        tm_set_msg("Processus système critique : refusé");
        return;
    }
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
    tm_set_msg("Tâche terminée");
    tm_count = proc_list(tm_procs, PROC_MAX);
    if (tm_count < 0) tm_count = 0;
    if (sel >= tm_count) sel = tm_count > 0 ? tm_count - 1 : 0;
    if (sel < 0) sel = 0;
    if (tab == TM_TAB_PROC) tm_sort_proc();
    tm_clamp_proc_scroll();
    if (tm_count > 0) { tm_saved_pid = tm_procs[sel].pid; taskmgr_save(); }
    log_listing();
    print_selected();
    log_rows();
    log_view();
    tm_dirty = 1;
}

static void list_click(int row) {
    tm_load();
    if (row >= 0 && row < tm_count) {
        sel = row;
        tm_saved_pid = tm_procs[sel].pid;
        taskmgr_save();
        print_selected();
        tm_ensure_visible(sel);
        log_view();
        tm_dirty = 1;
    }
}

static void toggle_group(int which)
{
    if (which == 0) {
        apps_collapsed = !apps_collapsed;
        serial_write(apps_collapsed ? "taskmgr: group apps collapsed\n" : "taskmgr: group apps expanded\n");
    } else {
        bg_collapsed = !bg_collapsed;
        serial_write(bg_collapsed ? "taskmgr: group background collapsed\n" : "taskmgr: group background expanded\n");
    }
    tm_clamp_proc_scroll();
    int pos = tm_disp_pos(sel);
    if (pos < 0) {
        int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
        tm_build_disp(kind, idx, &n);
        for (int i = 0; i < n; i++)
            if (kind[i] == 1) { sel = idx[i]; break; }
    }
    log_view();
    tm_dirty = 1;
}

void taskmgr_key(int ch) {
    if (!active) return;
    tm_load();

    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; return; }
        esc_state = 0;
        if (ch == 27) { if (tm_add_mode) { tm_add_mode = 0; tm_dirty = 1; return; } taskmgr_close(); return; }
    } else if (esc_state == 2) {
        if (ch == 'A' || ch == 'B') {
            esc_state = 0;
            if (tab == TM_TAB_START) {
                int n = startup_count();
                if (ch == 'A' && startup_sel > 0) { startup_sel--; start_scroll = startup_sel; log_startup(); }
                else if (ch == 'B' && startup_sel < n - 1) { startup_sel++; start_scroll = startup_sel; log_startup(); }
                tm_dirty = 1;
                return;
            }
            if (ch == 'A' && sel > 0) { sel--; print_selected(); tm_ensure_visible(sel); log_view(); }
            else if (ch == 'B' && sel < tm_count - 1) { sel++; print_selected(); tm_ensure_visible(sel); log_view(); }
            tm_dirty = 1;
            return;
        }
        if ((ch >= '0' && ch <= '9') || ch == ';') {
            if (ch == '5' || ch == '6') {
                int rows = tm_rows_vis();
                if (tab == TM_TAB_PROC) {
                    proc_scroll += (ch == '6' ? rows : -rows);
                    tm_clamp_proc_scroll();
                    tm_dirty = 1;
                } else if (tab == TM_TAB_DETAILS) {
                    detail_scroll += (ch == '6' ? rows : -rows);
                    if (detail_scroll < 0) detail_scroll = 0;
                    int maxs = tm_count - rows; if (maxs < 0) maxs = 0;
                    if (detail_scroll > maxs) detail_scroll = maxs;
                    tm_dirty = 1;
                }
            }
            return;
        }
        esc_state = 0;
        return;
    }
    if (tm_add_mode) {
        if (ch == '\n' || ch == '\r') { startup_finish_add(); return; }
        if (ch == 8 || ch == 127) { if (tm_add_len > 0) tm_add_len--; tm_dirty = 1; return; }
        if (ch >= 32 && ch < 127 && tm_add_len < 47) { tm_add_buf[tm_add_len++] = (char)ch; tm_dirty = 1; return; }
        return;
    }
    if (ch == 27) { esc_state = 1; esc_tick = timer_ticks(); return; }
    if (ch == 't' || ch == 'T') { set_tab((tab + 1) % 5); return; }
    if (ch == '1') { set_tab(TM_TAB_PROC); return; }
    if (ch == '2') { set_tab(TM_TAB_START); return; }
    if (ch == '3') { set_tab(TM_TAB_PERF); return; }
    if (ch == '4') { set_tab(TM_TAB_USERS); return; }
    if (ch == '5') { set_tab(TM_TAB_DETAILS); return; }
    if (tab == TM_TAB_START) {
        if (ch == 'q' || ch == 'Q') { taskmgr_close(); return; }
        if (ch == 'a' || ch == 'A') { startup_start_add(); return; }
        if (ch == 'd' || ch == 'D' || ch == '\n' || ch == ' ') { startup_toggle_sel(); return; }
        if (ch == 'j' || ch == 'J') { if (startup_sel < startup_count() - 1) { startup_sel++; log_startup(); tm_dirty = 1; } return; }
        if (ch == 'k' || ch == 'K') { if (startup_sel > 0) { startup_sel--; log_startup(); tm_dirty = 1; } return; }
        if (ch == 'r' || ch == 'R') { startup_reload(); log_startup(); tm_dirty = 1; return; }
        return;
    }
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
    if (tab == TM_TAB_START) return;
    if (ch == 'k' || ch == 'K' || ch == 'A') { if (sel > 0) { sel--; print_selected(); tm_ensure_visible(sel); log_view(); tm_dirty = 1; } return; }
    if (ch == 'j' || ch == 'J' || ch == 'B') { if (sel < tm_count - 1) { sel++; print_selected(); tm_ensure_visible(sel); log_view(); tm_dirty = 1; } return; }
    if (ch == '\n' || ch == ' ') { do_kill_selected(); return; }
}

/* Column x positions shared by the Processus and Details tables. */
static void proc_cols(int x, int w, int *name_x, int *name_w, int *cpu_x,
                      int *mem_x, int *user_x, int *pid_x, int *state_x)
{
    int cx = x + TM_SW;
    *state_x = x + w - 14 - 70;
    *pid_x = *state_x - 12 - 42;
    *user_x = *pid_x - 12 - 68;
    *mem_x = *user_x - 10 - 64;
    *cpu_x = *mem_x - 10 - 54;
    *name_x = cx + 14;
    *name_w = *cpu_x - *name_x - 10;
    if (*name_w < 40) *name_w = 40;
}

static void detail_cols(int x, int w, int *name_x, int *pid_x, int *mem_x,
                        int *prio_x, int *cpu_x)
{
    int cx = x + TM_SW;
    int cw = w - TM_SW;
    *name_x = cx + 14;
    *pid_x = cx + cw * 28 / 100;
    *mem_x = cx + cw * 44 / 100;
    *prio_x = cx + cw * 62 / 100;
    *cpu_x = cx + cw * 82 / 100;
}

static int tm_footer_y(int y, int h) { return y + h - TM_FOOT; }
static int tm_fin_x(int x, int w) { return x + w - 10 - 108; }
static int tm_act_x(int x, int w) { return tm_fin_x(x, w) - 8 - 92; }
static int tm_int_x(int x, int w) { return tm_act_x(x, w) - 8 - 42; }

static void tm_click_tab(int which)
{
    int id = which == 0 ? TM_TAB_PROC : which == 1 ? TM_TAB_PERF :
             which == 2 ? TM_TAB_START : which == 3 ? TM_TAB_USERS : TM_TAB_DETAILS;
    set_tab(id);
}

void taskmgr_click(int mx, int my, int x, int y, int w, int h) {
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    tm_win_w = w; tm_win_h = h;
    tm_load();
    if (tab == TM_TAB_DETAILS) detail_sort_now();
    if (tm_prio_menu) {
        int items = (tm_prio_menu == 2) ? 5 : 4;
        int mw = 170, ih = (tm_prio_menu == 2) ? 24 : 22;
        int mh = items * ih + 8;
        int rx = mx - x, ry = my - y;
        if (rx >= tm_prio_x && rx < tm_prio_x + mw &&
            ry >= tm_prio_y && ry < tm_prio_y + mh) {
            int it = (ry - (tm_prio_y + 4)) / ih;
            if (it >= 0 && it < items) {
                if (tm_prio_menu == 2) {
                    if (it == 0) {
                        tm_prio_menu = 0;
                        do_kill_selected();
                        return;
                    }
                    static const int vals[4] = { -5, 0, 5, 7 };
                    apply_priority(tm_prio_pid, vals[it - 1]);
                } else {
                    static const int dvals[4] = { -5, 0, 5, 7 };
                    apply_priority(tm_prio_pid, dvals[it]);
                }
            }
            tm_prio_menu = 0;
            tm_dirty = 1;
            return;
        }
        tm_prio_menu = 0;
        tm_dirty = 1;
        return;
    }
    /* Sidebar navigation. */
    if (mx >= x && mx < x + TM_SW) {
        int ny = y + 64;
        for (int i = 0; i < 5; i++) {
            if (my >= ny + i * 38 && my < ny + (i + 1) * 38) {
                tm_click_tab(i);
                return;
            }
        }
        return;
    }
    int fy = tm_footer_y(y, h);
    if (my >= fy && my < y + h) {
        int by = fy + (TM_FOOT - 28) / 2;
        if (my >= by && my < by + 28) {
            int finx = tm_fin_x(x, w);
            int actx = tm_act_x(x, w);
            int intx = tm_int_x(x, w);
            if (mx >= finx && mx < finx + 108) { do_kill_selected(); return; }
            if (mx >= actx && mx < actx + 92) { do_refresh(); return; }
            if (mx >= intx && mx < intx + 42) {
                refresh_secs = (refresh_secs == 1) ? 2 : 1;
                serial_write("taskmgr: interval ");
                putnum((uint64_t)refresh_secs);
                serial_write("s\n");
                tm_dirty = 1;
                return;
            }
        }
        return;
    }
    int hy = y + TM_HEAD;
    if (tab == TM_TAB_START) {
        if (my >= hy && my < hy + TM_COL_H) {
            int togx = x + w - 10 - 108;
            int addx = togx - 8 - 88;
            if (mx >= addx && mx < addx + 88) { startup_start_add(); return; }
            if (mx >= togx && mx < togx + 108) { startup_toggle_sel(); return; }
        }
        int ry0 = hy + TM_COL_H;
        int rows = (fy - 4 - ry0) / TM_ROW_H;
        if (rows < 1) rows = 1;
        if (my >= ry0 && my < fy - 4) {
            int row = start_scroll + (my - ry0) / TM_ROW_H;
            int sn = startup_count();
            if (row >= 0 && row < sn) {
                startup_sel = row;
                if (mx >= x + w - 10 - 108 - 8 - 88 && my < hy + TM_COL_H) return;
                int togx = x + w - 10 - 108;
                if (mx >= togx && mx < togx + 108) { startup_toggle_sel(); return; }
                log_startup();
                tm_dirty = 1;
            }
            return;
        }
        return;
    }
    if (tab == TM_TAB_PROC) {
        int nx, nw, cx0, mx0, ux, px, sx;
        proc_cols(x, w, &nx, &nw, &cx0, &mx0, &ux, &px, &sx);
        if (my >= hy && my < hy + TM_COL_H) {
            if (mx >= nx && mx < cx0) proc_set_sort(1);
            else if (mx >= cx0 && mx < mx0) proc_set_sort(2);
            else if (mx >= mx0 && mx < ux) proc_set_sort(5);
            else if (mx >= ux && mx < px) proc_set_sort(6);
            else if (mx >= px && mx < sx) proc_set_sort(3);
            else if (mx >= sx && mx < x + w - 8) proc_set_sort(4);
            return;
        }
        int ry0 = hy + TM_COL_H;
        if (my >= ry0 && my < fy - 4) {
            int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
            tm_build_disp(kind, idx, &n);
            int rows = (fy - 4 - ry0) / TM_ROW_H;
            if (rows < 1) rows = 1;
            int pos = proc_scroll + (my - ry0) / TM_ROW_H;
            if (pos >= 0 && pos < n && pos < proc_scroll + rows) {
                if (kind[pos] == 10) { toggle_group(0); return; }
                if (kind[pos] == 11) { toggle_group(1); return; }
                list_click(idx[pos]);
            }
            return;
        }
        return;
    }
    if (tab == TM_TAB_DETAILS) {
        int nx, px, mx0, prx, cx0;
        detail_cols(x, w, &nx, &px, &mx0, &prx, &cx0);
        if (my >= hy && my < hy + TM_COL_H) {
            if (mx >= nx && mx < px) { detail_set_sort(0); return; }
            if (mx >= px && mx < mx0) { detail_set_sort(1); return; }
            if (mx >= mx0 && mx < prx) { detail_set_sort(2); return; }
            if (mx >= prx && mx < cx0) { detail_set_sort(3); return; }
            if (mx >= cx0 && mx < x + w - 8) { detail_set_sort(4); return; }
            return;
        }
        int ry0 = hy + TM_COL_H;
        if (my >= ry0 && my < fy - 4) {
            int rows = (fy - 4 - ry0) / TM_ROW_H;
            if (rows < 1) rows = 1;
            int row = detail_scroll + (my - ry0) / TM_ROW_H;
            if (row >= 0 && row < tm_count) list_click(row);
            return;
        }
        return;
    }
}

void taskmgr_right_click(int mx, int my, int x, int y, int w, int h) {
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    tm_win_w = w; tm_win_h = h;
    if (mx < x + TM_SW || mx >= x + w) { tm_prio_menu = 0; return; }
    if (tab == TM_TAB_PROC) {
        tm_load();
        int hy = y + TM_HEAD + TM_COL_H;
        int fy = tm_footer_y(y, h);
        if (my >= hy && my < fy - 4) {
            int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
            tm_build_disp(kind, idx, &n);
            int rows = (fy - 4 - hy) / TM_ROW_H;
            if (rows < 1) rows = 1;
            int pos = proc_scroll + (my - hy) / TM_ROW_H;
            if (pos >= 0 && pos < n && pos < proc_scroll + rows && kind[pos] == 1) {
                list_click(idx[pos]);
                tm_prio_pid = tm_procs[sel].pid;
                int mw = 170, mh = 5 * 24 + 8;
                tm_prio_x = mx - x;
                tm_prio_y = my - y;
                if (tm_prio_x + mw > w - 4) tm_prio_x = w - mw - 4;
                if (tm_prio_y + mh > h - 4) tm_prio_y = h - mh - 4;
                if (tm_prio_x < 4) tm_prio_x = 4;
                if (tm_prio_y < 4) tm_prio_y = 4;
                tm_prio_menu = 2;
                serial_write("taskmgr: process menu pid ");
                putnum((uint64_t)(tm_prio_pid < 0 ? 0 : tm_prio_pid));
                serial_write("\n");
                tm_dirty = 1;
            }
        }
        return;
    }
    if (tab != TM_TAB_DETAILS) { tm_prio_menu = 0; return; }
    tm_load();
    detail_sort_now();
    int hy = y + TM_HEAD + TM_COL_H;
    int fy = tm_footer_y(y, h);
    if (mx >= x + TM_SW + 4 && mx < x + w - 4 && my >= hy && my < fy - 4) {
        int rows = (fy - 4 - hy) / TM_ROW_H;
        if (rows < 1) rows = 1;
        int row = detail_scroll + (my - hy) / TM_ROW_H;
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
            tm_dirty = 1;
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
    if (timer_ticks() - prev_sample_tick >= (uint64_t)refresh_secs * 100) {
        int keep_pid = (sel >= 0 && sel < tm_count) ? tm_procs[sel].pid : -9999;
        tm_load_keep(keep_pid);
        if (tab == TM_TAB_DETAILS && tm_count > 0) {
            struct wc_task_row rows[PROC_MAX];
            int order[PROC_MAX];
            int nsel = sel;
            tm_fill_rows(rows);
            wc_task_refresh(order, rows, tm_count, detail_sort_col,
                            detail_sort_asc, keep_pid, sel, &nsel);
            tm_apply_order(order, tm_count);
            sel = nsel;
        } else {
            sel = wc_task_clamp(sel, tm_count);
        }
        if (tab == TM_TAB_PROC) tm_clamp_proc_scroll();
        sample_cpu();
    }
}

int taskmgr_wants_frame(void)
{
    return active && (timer_ticks() - prev_sample_tick >= (uint64_t)refresh_secs * 100);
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
        int slot = TM_HIST - hist_n + i;
        int px = x0 + (slot * (gw - 2)) / (TM_HIST - 1);
        int py = y0 + gh - 2 - (v * (gh - 4)) / 100;
        if (prev_x >= 0) {
            int a = prev_y < py ? prev_y : py;
            int b = prev_y > py ? prev_y : py;
            if (px > prev_x) gfx_fill(prev_x, a, px - prev_x + 1, b - a + 1, color);
            else gfx_fill(prev_x, a, 2, b - a + 1, color);
        } else {
            gfx_fill(px - 1, py - 1, 3, 3, color);
        }
        gfx_fill(px, py - 1, 3, 3, color);
        prev_x = px; prev_y = py;
    }
}

static void draw_sidebar(int x, int y, int w, int h)
{
    (void)w;
    gfx_fill(x, y, TM_SW, h, w11_side());
    gfx_fill(x + TM_SW - 1, y, 1, h, TM_EDGE);
    gfx_text_ui_bold(x + 16, y + 16, "Gestionnaire", TM_INK);
    gfx_text_ui_bold(x + 16, y + 32, "des tâches", TM_INK);
    static const char *labels[5] = { "Processus", "Performances", "Démarrage", "Utilisateurs", "Détails" };
    int mx = mouse_x(), my = mouse_y();
    int ny = y + 64;
    for (int i = 0; i < 5; i++) {
        int id = i == 0 ? TM_TAB_PROC : i == 1 ? TM_TAB_PERF :
                 i == 2 ? TM_TAB_START : i == 3 ? TM_TAB_USERS : TM_TAB_DETAILS;
        int iy = ny + i * 38;
        int on = (tab == id);
        int hot = mx >= x + 8 && mx < x + TM_SW - 8 && my >= iy && my < iy + 34;
        if (on) {
            gfx_round_rect(x + 8, iy, TM_SW - 20, 34, 6, w11_accent_soft());
            gfx_round_rect(x + 8, iy + 7, 3, 20, 1, w11_accent());
        } else if (hot) {
            gfx_round_rect(x + 8, iy, TM_SW - 20, 34, 6, w11_hover());
        }
        /* Small Fluent-like glyph: a 10x10 outline + inner block. */
        uint32_t ic = on ? w11_accent() : TM_MUTED;
        gfx_round_rect(x + 20, iy + 11, 12, 12, 3, ic);
        gfx_round_rect(x + 23, iy + 14, 6, 6, 1, w11_side());
        gfx_text_ui_bold(x + 40, iy + 9, labels[i], on ? w11_accent() : TM_INK);
    }
}

static void draw_header(int x, int y, int w, int tab_id)
{
    int cx = x + TM_SW;
    const char *title = tab_id == TM_TAB_PROC ? "Processus" : tab_id == TM_TAB_PERF ? "Performances" :
                        tab_id == TM_TAB_START ? "Démarrage" : tab_id == TM_TAB_USERS ? "Utilisateurs" : "Détails";
    gfx_fill(cx + 1, y, w - TM_SW - 1, TM_HEAD, TM_BG);
    gfx_text_ui_big(cx + 16, y + 14, title, TM_INK);
    gfx_fill(cx + 1, y + TM_HEAD - 1, w - TM_SW - 1, 1, TM_EDGE);
}

static void draw_process_tab(int x, int y, int w, int h)
{
    int fx = tm_fin_x(x, w), fy = tm_footer_y(y, h);
    int cx = x + TM_SW;
    int hy = y + TM_HEAD;
    int nx, nw, cpx, mpx, ux, px, sx;
    proc_cols(x, w, &nx, &nw, &cpx, &mpx, &ux, &px, &sx);
    gfx_fill(cx + 1, hy, w - TM_SW - 1, TM_COL_H, TM_PANEL);
    gfx_fill(cx + 1, hy + TM_COL_H - 1, w - TM_SW - 1, 1, TM_EDGE);
    gfx_text_ui(cx + 14, hy + 8, "Nom", TM_MUTED);
    gfx_text_ui(cpx, hy + 8, "Processeur", TM_MUTED);
    gfx_text_ui(mpx, hy + 8, "Mémoire", TM_MUTED);
    gfx_text_ui(ux, hy + 8, "Utilisateur", TM_MUTED);
    gfx_text_ui(px, hy + 8, "PID", TM_MUTED);
    gfx_text_ui(sx, hy + 8, "État", TM_MUTED);
    if (proc_sort_col) {
        int ax = proc_sort_col == 1 ? nx + 34 : proc_sort_col == 2 ? cpx + 64 :
                 proc_sort_col == 5 ? mpx + 50 : proc_sort_col == 6 ? ux + 62 :
                 proc_sort_col == 3 ? px + 26 : sx + 34;
        gfx_text_ui(ax, hy + 8, proc_sort_asc ? "^" : "v", w11_accent());
    }

    int kind[PROC_MAX + 4], idx[PROC_MAX + 4], n = 0;
    tm_build_disp(kind, idx, &n);
    int ry0 = hy + TM_COL_H;
    int rows = (fy - 4 - ry0) / TM_ROW_H;
    if (rows < 1) rows = 1;
    tm_clamp_proc_scroll();
    int mx = mouse_x(), my = mouse_y();
    for (int k = 0; k < rows; k++) {
        int pos = proc_scroll + k;
        if (pos >= n) break;
        int ry = ry0 + k * TM_ROW_H;
        if (kind[pos] == 10 || kind[pos] == 11) {
            int collapsed = kind[pos] == 10 ? apps_collapsed : bg_collapsed;
            int hot = mx >= cx + 4 && mx < x + w - 4 && my >= ry && my < ry + TM_ROW_H;
            if (hot) gfx_round_rect(cx + 4, ry, w - TM_SW - 8, TM_ROW_H, 5, w11_hover());
            gfx_text_ui_bold(cx + 14, ry + 8, collapsed ? ">" : "v", w11_accent());
            char lbl[64]; int p = 0;
            p = tm_cat(lbl, p, kind[pos] == 10 ? "Applications" : "Processus d'arrière-plan", 60);
            p = tm_cat(lbl, p, " (", 60);
            p = tm_append_num(lbl, p, (uint64_t)idx[pos]);
            tm_cat(lbl, p, ")", 60);
            gfx_text_ui_bold(cx + 34, ry + 8, lbl, TM_INK);
            continue;
        }
        int i = idx[pos];
        if (i < 0 || i >= tm_count) continue;
        int selected = (i == sel);
        int hot = mx >= cx + 4 && mx < x + w - 4 && my >= ry && my < ry + TM_ROW_H;
        if (selected) {
            gfx_round_rect(cx + 4, ry + 1, w - TM_SW - 8, TM_ROW_H - 2, 5, TM_SEL);
            gfx_round_rect(cx + 6, ry + 5, 3, TM_ROW_H - 10, 1, w11_accent());
        } else if (hot) {
            gfx_round_rect(cx + 4, ry + 1, w - TM_SW - 8, TM_ROW_H - 2, 5, w11_hover());
        }
        uint32_t dot = tm_is_app(i) ? w11_accent() : TM_MUTED;
        gfx_round_rect(cx + 20, ry + 10, 10, 10, 3, dot);
        gfx_text_ui_ellipsis(cx + 38, ry + 8, tm_procs[i].name, nw - 24, TM_INK);
        char nb[24]; int p = 0;
        p = tm_append_num(nb, p, (uint64_t)cpu_pct[i]);
        nb[p++] = '%'; nb[p] = '\0';
        gfx_text_ui(cpx, ry + 8, nb, TM_INK);
        char mb[24]; p = 0;
        uint64_t kb = tm_procs[i].mem_bytes / 1024;
        if (kb >= 10000) {
            p = tm_append_num(mb, p, kb / 1024);
            mb[p++] = ' '; mb[p++] = 'M'; mb[p++] = 'o'; mb[p] = '\0';
        } else {
            p = tm_append_num(mb, p, kb);
            mb[p++] = ' '; mb[p++] = 'K'; mb[p] = '\0';
        }
        gfx_text_ui(mpx, ry + 8, mb, TM_INK);
        char ub[32]; tm_user_str(tm_procs[i].pid, ub, sizeof ub);
        gfx_text_ui_ellipsis(ux, ry + 8, ub, 66, TM_MUTED);
        char pb[16]; p = 0;
        p = tm_append_num(pb, p, (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        pb[p] = '\0';
        gfx_text_ui(px, ry + 8, pb, TM_INK);
        gfx_text_ui_ellipsis(sx, ry + 8, tm_state_label(tm_procs[i].state), 68, TM_INK);
    }
    if (n == 0 || tm_count == 0)
        gfx_text_ui(cx + 18, ry0 + 16, tr("none"), TM_MUTED);
    (void)fx;
}

static void draw_startup_tab(int x, int y, int w, int h)
{
    int cx = x + TM_SW;
    int hy = y + TM_HEAD;
    int fy = tm_footer_y(y, h);
    gfx_fill(cx + 1, hy, w - TM_SW - 1, TM_COL_H, TM_PANEL);
    gfx_fill(cx + 1, hy + TM_COL_H - 1, w - TM_SW - 1, 1, TM_EDGE);
    gfx_text_ui(cx + 14, hy + 8, "Application", TM_MUTED);
    gfx_text_ui(cx + 250, hy + 8, "État", TM_MUTED);
    gfx_text_ui(cx + 370, hy + 8, "Source", TM_MUTED);
    int mx = mouse_x(), my = mouse_y();
    int togx = x + w - 10 - 108;
    int addx = togx - 8 - 88;
    int sn = startup_count();
    startup_clamp();
    if (sn > 0) {
        const char *lbl = startup_is_enabled(startup_sel) ? "Désactiver" : "Activer";
        int hotb = mx >= togx && mx < togx + 108 && my >= hy + 4 && my < hy + TM_COL_H - 4;
        w11_button(togx, hy + 4, 108, TM_COL_H - 8, lbl, hotb, 0, 1);
    }
    int hota = mx >= addx && mx < addx + 88 && my >= hy + 4 && my < hy + TM_COL_H - 4;
    w11_button(addx, hy + 4, 88, TM_COL_H - 8, "Ajouter", hota, 0, 1);
    int ry0 = hy + TM_COL_H;
    int rows = (fy - 4 - ry0) / TM_ROW_H;
    if (rows < 1) rows = 1;
    int maxs = sn - rows;
    if (maxs < 0) maxs = 0;
    if (start_scroll > maxs) start_scroll = maxs;
    if (start_scroll < 0) start_scroll = 0;
    if (startup_sel < start_scroll) start_scroll = startup_sel;
    if (startup_sel >= start_scroll + rows) start_scroll = startup_sel - rows + 1;
    for (int k = 0; k < rows; k++) {
        int i = start_scroll + k;
        if (i >= sn) break;
        int ry = ry0 + k * TM_ROW_H;
        int on = startup_is_enabled(i);
        if (i == startup_sel) {
            gfx_round_rect(cx + 4, ry + 1, w - TM_SW - 8, TM_ROW_H - 2, 5, TM_SEL);
            gfx_round_rect(cx + 6, ry + 5, 3, TM_ROW_H - 10, 1, w11_accent());
        }
        gfx_round_rect(cx + 20, ry + 10, 10, 10, 3, on ? w11_accent() : TM_MUTED);
        gfx_text_ui_ellipsis(cx + 38, ry + 8, startup_name(i), 200, TM_INK);
        w11_toggle(cx + 245, ry + 5, on);
        gfx_text_ui(cx + 295, ry + 8, on ? "Activé" : "Désactivé", on ? TM_INK : TM_MUTED);
        gfx_text_ui(cx + 370, ry + 8, "/startup.ini", TM_MUTED);
        int tog = (startup_sel == i);
        if (!tog) { /* row itself only selects */ }
    }
    if (sn == 0)
        gfx_text_ui(cx + 18, ry0 + 16, "Aucune application de démarrage", TM_MUTED);
    if (tm_add_mode) {
        gfx_text_ui(cx + 14, fy - 26, "Commande :", TM_INK);
        char ib[64]; int ii = 0;
        for (int k = 0; k < tm_add_len && ii < 50; k++) ib[ii++] = tm_add_buf[k];
        ib[ii++] = '_'; ib[ii] = '\0';
        gfx_text_ui(cx + 104, fy - 26, ib, TM_INK);
    } else {
        gfx_text_ui(cx + 14, fy - 26, "A pour ajouter, D ou Entrée pour activer/désactiver", TM_MUTED);
    }
}

static void draw_perf_tab(int x, int y, int w, int h)
{
    int cx = x + TM_SW;
    int cw = w - TM_SW;
    int fy = tm_footer_y(y, h);
    int top = y + TM_HEAD + 8;
    int avail_h = fy - 10 - top;
    int gap = 10;
    int card_w = (cw - 28 - gap) / 2;
    int card_h = (avail_h - gap) / 2;
    if (card_h < 70) card_h = 70;
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    uint64_t totalmb = (total * 4096ULL) / (1024ULL * 1024ULL);
    uint64_t usedmb = (used * 4096ULL) / (1024ULL * 1024ULL);
    uint64_t freemb = (freef * 4096ULL) / (1024ULL * 1024ULL);
    int lx = cx + 14, rx = cx + 14 + card_w + gap;
    int ty = top, by = top + card_h + gap;

    /* --- CPU card --- */
    w11_panel(lx, ty, card_w, card_h, 8);
    gfx_text_ui_bold(lx + 12, ty + 10, "Processeur", TM_INK);
    {
        char big[32]; int p = 0;
        p = tm_append_num(big, p, (uint64_t)total_cpu_pct);
        big[p++] = ' '; big[p++] = '%'; big[p] = '\0';
        gfx_text_ui_big(lx + 12, ty + 28, big, w11_accent());
        char sub[48]; p = 0;
        p = tm_cat(sub, p, "Processus : ", 46);
        p = tm_append_num(sub, p, (uint64_t)tm_count);
        tm_cat(sub, p, "   |   60 s", 46);
        gfx_text_ui(lx + 12, ty + 56, sub, TM_MUTED);
    }
    {
        int gx = lx + 12, gy = ty + 78, gw = card_w - 24, gh = card_h - 90;
        if (gh < 24) gh = 24;
        gfx_fill(gx, gy, gw, gh, TM_FIELD);
        gfx_frame(gx, gy, gw, gh, TM_EDGE);
        for (int k = 1; k < 4; k++)
            gfx_fill(gx + 1, gy + (gh * k) / 4, gw - 2, 1, TM_PANEL);
        draw_curve(gx + 2, gy + 2, gw - 4, gh - 4, cpu_hist, w11_accent());
        gfx_text_ui(gx + 6, gy + 4, "0-100 %", TM_MUTED);
    }

    /* --- Memory card --- */
    w11_panel(rx, ty, card_w, card_h, 8);
    gfx_text_ui_bold(rx + 12, ty + 10, "Mémoire", TM_INK);
    {
        char big[48]; int p = 0;
        p = tm_append_num(big, p, usedmb);
        p = tm_cat(big, p, " / ", 46);
        p = tm_append_num(big, p, totalmb);
        tm_cat(big, p, " Mo", 46);
        gfx_text_ui_big(rx + 12, ty + 28, big, w11_accent());
        char sub[64]; p = 0;
        p = tm_cat(sub, p, "Utilisée ", 60);
        p = tm_append_num(sub, p, usedmb);
        p = tm_cat(sub, p, " Mo   Libre ", 60);
        p = tm_append_num(sub, p, freemb);
        p = tm_cat(sub, p, " Mo", 60);
        gfx_text_ui(rx + 12, ty + 56, sub, TM_MUTED);
    }
    {
        int gx = rx + 12, gy = ty + 78, gw = card_w - 24, gh = card_h - 90;
        if (gh < 24) gh = 24;
        gfx_fill(gx, gy, gw, gh, TM_FIELD);
        gfx_frame(gx, gy, gw, gh, TM_EDGE);
        gfx_fill(gx + 2, gy + gh - 8, gw - 4, 3, w11_track());
        int uf = total ? (int)((used * (uint64_t)(gw - 4)) / total) : 0;
        if (uf > 0) gfx_fill(gx + 2, gy + gh - 8, uf, 3, w11_accent());
        draw_curve(gx + 2, gy + 2, gw - 4, gh - 14, mem_hist, gfx_rgb(0x2E, 0x9E, 0x44));
        gfx_text_ui(gx + 6, gy + 4, "Mémoire utilisée %", gfx_rgb(0x2E, 0x9E, 0x44));
    }

    /* --- Disks card --- */
    w11_panel(lx, by, card_w, card_h, 8);
    gfx_text_ui_bold(lx + 12, by + 10, "Disques", TM_INK);
    {
        int ln = by + 32;
        int nh = disk_hw_count();
        if (nh == 0) {
            gfx_text_ui(lx + 12, ln, "Aucun disque matériel", TM_MUTED);
            ln += 18;
        }
        for (int i = 0; i < nh && ln < by + card_h - 20; i++) {
            struct wc_disk_info d;
            if (disk_hw_get(i, &d) != 0) continue;
            char line[64]; int p = 0;
            p = tm_cat(line, p, d.name, 60);
            p = tm_cat(line, p, "  ", 60);
            uint64_t mb = (d.sectors * 512ULL) / (1024ULL * 1024ULL);
            if (mb >= 1024) { p = tm_append_num(line, p, mb / 1024); p = tm_cat(line, p, " Go", 60); }
            else { p = tm_append_num(line, p, mb); p = tm_cat(line, p, " Mo", 60); }
            gfx_text_ui_ellipsis(lx + 12, ln, line, card_w - 24, TM_INK);
            ln += 17;
            if (d.model[0] && ln < by + card_h - 16) {
                gfx_text_ui_ellipsis(lx + 22, ln, d.model, card_w - 34, TM_MUTED);
                ln += 17;
            }
        }
        int nv = volume_count();
        for (int i = 0; i < nv && ln < by + card_h - 16; i++) {
            struct wc_volume_info v;
            if (volume_get(i, &v) != 0) continue;
            char line[80]; int p = 0;
            line[p++] = v.letter; line[p++] = ':';
            p = tm_cat(line, p, "  ", 78);
            p = tm_append_num(line, p, v.free_bytes / (1024ULL * 1024ULL));
            p = tm_cat(line, p, " Mo libres / ", 78);
            p = tm_append_num(line, p, v.total_bytes / (1024ULL * 1024ULL));
            p = tm_cat(line, p, " Mo", 78);
            gfx_text_ui_ellipsis(lx + 22, ln, line, card_w - 34, TM_MUTED);
            ln += 17;
        }
        int np = disk_part_count();
        if (np > 0 && ln < by + card_h - 16) {
            char line[48]; int p = 0;
            p = tm_append_num(line, p, (uint64_t)np);
            tm_cat(line, p, " partition(s)", 46);
            gfx_text_ui(lx + 12, ln, line, TM_MUTED);
        }
    }

    /* --- Network card --- */
    w11_panel(rx, by, card_w, card_h, 8);
    gfx_text_ui_bold(rx + 12, by + 10, "Réseau", TM_INK);
    {
        uint64_t txf = 0, rxf = 0, txb = 0, rxb = 0;
        e1000_stats(&txf, &rxf, &txb, &rxb);
        char line[80]; int p = 0;
        int link = net_link_up();
        p = tm_cat(line, p, link ? "Connecté" : "Déconnecté", 78);
        if (!net_card_enabled()) p = tm_cat(line, p, " (carte désactivée)", 78);
        gfx_text_ui(rx + 12, by + 32, line, link ? gfx_rgb(0x10, 0x7C, 0x10) : TM_MUTED);
        p = 0;
        p = tm_cat(line, p, net_dhcp_enabled() ? "DHCP" : "IP fixe", 78);
        gfx_text_ui(rx + 12, by + 49, line, TM_MUTED);
        char ip[20], gw[20], mac[20];
        tm_ip_str(net_lease_ip(), ip);
        tm_ip_str(net_lease_gateway(), gw);
        uint8_t m[6]; e1000_mac(m);
        const char *hex = "0123456789abcdef";
        p = 0;
        for (int k = 0; k < 6; k++) {
            if (k) mac[p++] = ':';
            mac[p++] = hex[(m[k] >> 4) & 15];
            mac[p++] = hex[m[k] & 15];
        }
        mac[p] = '\0';
        p = 0; p = tm_cat(line, p, "IP ", 78); p = tm_cat(line, p, ip, 78);
        gfx_text_ui(rx + 12, by + 66, line, TM_INK);
        p = 0; p = tm_cat(line, p, "Passerelle ", 78); p = tm_cat(line, p, gw, 78);
        gfx_text_ui(rx + 12, by + 83, line, TM_MUTED);
        p = 0; p = tm_cat(line, p, "MAC ", 78); p = tm_cat(line, p, mac, 78);
        gfx_text_ui_ellipsis(rx + 12, by + 100, line, card_w - 24, TM_MUTED);
        p = 0; p = tm_cat(line, p, "Reçu ", 78);
        p = tm_append_num(line, p, rxb / 1024);
        p = tm_cat(line, p, " Ko / Émis ", 78);
        p = tm_append_num(line, p, txb / 1024);
        p = tm_cat(line, p, " Ko", 78);
        gfx_text_ui_ellipsis(rx + 12, by + 117, line, card_w - 24, TM_MUTED);
        p = 0; p = tm_cat(line, p, "Trames ", 78);
        p = tm_append_num(line, p, rxf);
        p = tm_cat(line, p, " / ", 78);
        p = tm_append_num(line, p, txf);
        gfx_text_ui_ellipsis(rx + 12, by + 134, line, card_w - 24, TM_MUTED);
    }
}

static void draw_users_tab(int x, int y, int w, int h)
{
    int cx = x + TM_SW;
    int hy = y + TM_HEAD;
    int fy = tm_footer_y(y, h);
    gfx_fill(cx + 1, hy, w - TM_SW - 1, TM_COL_H, TM_PANEL);
    gfx_fill(cx + 1, hy + TM_COL_H - 1, w - TM_SW - 1, 1, TM_EDGE);
    gfx_text_ui(cx + 14, hy + 8, "Utilisateur", TM_MUTED);
    gfx_text_ui(cx + 150, hy + 8, "Session", TM_MUTED);
    gfx_text_ui(cx + 230, hy + 8, "État", TM_MUTED);
    gfx_text_ui(cx + 350, hy + 8, "Mémoire", TM_MUTED);
    tm_users_load();
    const char *cur = tmpfs_current_user();
    if (!cur || !cur[0]) cur = "user";
    int ry0 = hy + TM_COL_H;
    int rows = (fy - 4 - ry0) / TM_ROW_H;
    if (rows < 1) rows = 1;
    for (int i = 0; i < tm_users_n && i < rows; i++) {
        int ry = ry0 + i * TM_ROW_H;
        int on = (strcmp(tm_users[i], cur) == 0);
        if (on) {
            gfx_round_rect(cx + 4, ry + 1, w - TM_SW - 8, TM_ROW_H - 2, 5, TM_SEL);
            gfx_round_rect(cx + 6, ry + 5, 3, TM_ROW_H - 10, 1, w11_accent());
        }
        gfx_round_rect(cx + 20, ry + 8, 14, 14, 7, on ? w11_accent() : TM_MUTED);
        gfx_text_ui_ellipsis(cx + 42, ry + 8, tm_users[i], 96, TM_INK);
        gfx_text_ui(cx + 150, ry + 8, "Session 1", TM_INK);
        gfx_text_ui(cx + 230, ry + 8, on ? "Connecté" : "Déconnecté",
                     on ? gfx_rgb(0x10, 0x7C, 0x10) : TM_MUTED);
        char mem[32]; int ml = 0;
        ml = tm_append_num(mem, ml, tm_used_mb());
        tm_cat(mem, ml, " Mo", 30);
        gfx_text_ui(cx + 350, ry + 8, mem, TM_INK);
    }
    if (tm_users_n == 0)
        gfx_text_ui(cx + 18, ry0 + 16, "Aucun compte", TM_MUTED);
    {
        char line[96]; int p = 0;
        p = tm_cat(line, p, "Session courante : ", 94);
        p = tm_cat(line, p, cur, 94);
        p = tm_cat(line, p, "   |   Session 1   |   ", 94);
        p = tm_cat(line, p, tm_used_mb() ? "Connecté" : "Connecté", 94);
        gfx_text_ui(cx + 14, fy - 26, line, TM_MUTED);
    }
}

static void draw_details_tab(int x, int y, int w, int h)
{
    int cx = x + TM_SW;
    int hy = y + TM_HEAD;
    int fy = tm_footer_y(y, h);
    int nx, px, mx0, prx, cpx;
    detail_cols(x, w, &nx, &px, &mx0, &prx, &cpx);
    gfx_fill(cx + 1, hy, w - TM_SW - 1, TM_COL_H, TM_PANEL);
    gfx_fill(cx + 1, hy + TM_COL_H - 1, w - TM_SW - 1, 1, TM_EDGE);
    gfx_text_ui(nx, hy + 8, "Nom", TM_MUTED);
    gfx_text_ui(px, hy + 8, "PID", TM_MUTED);
    gfx_text_ui(mx0, hy + 8, "Mémoire", TM_MUTED);
    gfx_text_ui(prx, hy + 8, "Priorité", TM_MUTED);
    gfx_text_ui(cpx, hy + 8, "Processeur", TM_MUTED);
    if (detail_sort_col >= 0) {
        int ax = detail_sort_col == 0 ? nx + 34 : detail_sort_col == 1 ? px + 26 :
                 detail_sort_col == 2 ? mx0 + 58 : detail_sort_col == 3 ? prx + 58 : cpx + 66;
        gfx_text_ui(ax, hy + 8, detail_sort_asc ? "^" : "v", w11_accent());
    }
    int ry0 = hy + TM_COL_H;
    int rows = (fy - 4 - ry0) / TM_ROW_H;
    if (rows < 1) rows = 1;
    int maxs = tm_count - rows;
    if (maxs < 0) maxs = 0;
    if (detail_scroll > maxs) detail_scroll = maxs;
    if (detail_scroll < 0) detail_scroll = 0;
    if (sel >= 0 && sel < tm_count) {
        if (sel < detail_scroll) detail_scroll = sel;
        if (sel >= detail_scroll + rows) detail_scroll = sel - rows + 1;
    }
    for (int k = 0; k < rows; k++) {
        int i = detail_scroll + k;
        if (i >= tm_count) break;
        int ry = ry0 + k * TM_ROW_H;
        if (i == sel) {
            gfx_round_rect(cx + 4, ry + 1, w - TM_SW - 8, TM_ROW_H - 2, 5, TM_SEL);
            gfx_round_rect(cx + 6, ry + 5, 3, TM_ROW_H - 10, 1, w11_accent());
        }
        gfx_text_ui_ellipsis(nx, ry + 8, tm_procs[i].name, px - nx - 8, TM_INK);
        char pb[16]; int p = 0;
        p = tm_append_num(pb, p, (uint64_t)(tm_procs[i].pid < 0 ? 0 : tm_procs[i].pid));
        pb[p] = '\0';
        gfx_text_ui(px, ry + 8, pb, TM_INK);
        char mb[32]; p = 0;
        p = tm_append_num(mb, p, tm_procs[i].mem_bytes / 1024);
        tm_cat(mb, p, " K", 30);
        gfx_text_ui(mx0, ry + 8, mb, TM_INK);
        char pr[32]; p = 0;
        int pv = tm_procs[i].priority;
        if (pv < 0) { pr[p++] = '-'; pv = -pv; }
        p = tm_append_num(pr, p, (uint64_t)pv);
        p = tm_cat(pr, p, "  ", 30);
        p = tm_cat(pr, p, tm_procs[i].priority <= -5 ? "Basse" :
                   tm_procs[i].priority == 0 ? "Normale" :
                   tm_procs[i].priority >= 5 ? "Haute" : "", 30);
        gfx_text_ui(prx, ry + 8, pr, TM_INK);
        char cb[16]; p = 0;
        p = tm_append_num(cb, p, (uint64_t)cpu_pct[i]);
        cb[p++] = '%'; cb[p] = '\0';
        gfx_text_ui(cpx, ry + 8, cb, TM_INK);
    }
    if (tm_count == 0)
        gfx_text_ui(cx + 18, ry0 + 16, tr("none"), TM_MUTED);
}

static void draw_footer(int x, int y, int w, int h)
{
    int cx = x + TM_SW;
    int fy = tm_footer_y(y, h);
    gfx_fill(cx, fy, w - TM_SW, 1, TM_EDGE);
    gfx_fill(cx, fy + 1, w - TM_SW, TM_FOOT - 1, TM_PANEL);
    uint64_t total = pmm_total_frames();
    uint64_t freef = pmm_free_frames();
    uint64_t used = (total > freef) ? total - freef : 0;
    int mempct = total ? (int)((used * 100ULL) / total) : 0;
    char st[96]; int p = 0;
    if (tm_msg[0] && timer_ticks() < tm_msg_until) {
        p = tm_cat(st, p, tm_msg, 94);
    } else {
        p = tm_cat(st, p, "Processus : ", 94);
        p = tm_append_num(st, p, (uint64_t)tm_count);
        p = tm_cat(st, p, "    UC : ", 94);
        p = tm_append_num(st, p, (uint64_t)total_cpu_pct);
        p = tm_cat(st, p, " %    Mémoire : ", 94);
        p = tm_append_num(st, p, (uint64_t)mempct);
        p = tm_cat(st, p, " %", 94);
    }
    int intx = tm_int_x(x, w), actx = tm_act_x(x, w), finx = tm_fin_x(x, w);
    gfx_text_ui_ellipsis(cx + 14, fy + 15, st, intx - cx - 22, TM_MUTED);
    int by = fy + (TM_FOOT - 28) / 2;
    int mx = mouse_x(), my = mouse_y();
    int hot = mx >= intx && mx < intx + 42 && my >= by && my < by + 28;
    char il[8]; il[0] = (char)('0' + refresh_secs); il[1] = ' '; il[2] = 's'; il[3] = '\0';
    w11_button(intx, by, 42, 28, il, hot, 0, 1);
    hot = mx >= actx && mx < actx + 92 && my >= by && my < by + 28;
    w11_button(actx, by, 92, 28, "Actualiser", hot, 0, 1);
    hot = mx >= finx && mx < finx + 108 && my >= by && my < by + 28;
    w11_button(finx, by, 108, 28, "Fin de tâche", hot, tab == TM_TAB_PROC, tab == TM_TAB_PROC);
}

void taskmgr_draw(int x, int y, int w, int h) {
    if (!active) return;
    tm_win_w = w; tm_win_h = h;
    tm_load();
    if (tm_count == 0) {
        sel = 0;
    } else {
        if (sel >= tm_count) sel = tm_count - 1;
        if (sel < 0) sel = 0;
    }
    gfx_fill(x, y, w, h, TM_BG);
    draw_sidebar(x, y, w, h);
    draw_header(x, y, w, tab);
    if (tab == TM_TAB_START) draw_startup_tab(x, y, w, h);
    else if (tab == TM_TAB_PERF) draw_perf_tab(x, y, w, h);
    else if (tab == TM_TAB_USERS) draw_users_tab(x, y, w, h);
    else if (tab == TM_TAB_DETAILS) draw_details_tab(x, y, w, h);
    else draw_process_tab(x, y, w, h);
    draw_footer(x, y, w, h);

    if (tm_prio_menu) {
        int items = (tm_prio_menu == 2) ? 5 : 4;
        int ih = (tm_prio_menu == 2) ? 24 : 22;
        int mw = 170, mh = items * ih + 8;
        int px = x + tm_prio_x, py = y + tm_prio_y;
        int mx = mouse_x(), my = mouse_y();
        gfx_round_rect(px + 3, py + 4, mw, mh, 8, gfx_rgb(0x40, 0x40, 0x40));
        w11_panel(px, py, mw, mh, 8);
        static const char *plabels[4] = { "Basse (-5)", "Normale (0)", "Haute (5)", "Temps réel (7)" };
        for (int i = 0; i < items; i++) {
            int iy = py + 4 + i * ih;
            int hot = mx >= px + 4 && mx < px + mw - 4 && my >= iy && my < iy + ih;
            if (hot) gfx_round_rect(px + 4, iy, mw - 8, ih, 4, w11_hover());
            if (i > 0 && !(tm_prio_menu == 2 && i == 1))
                gfx_fill(px + 6, iy - 1, mw - 12, 1, TM_EDGE);
            if (tm_prio_menu == 2) {
                if (i == 0) gfx_text_ui_bold(px + 12, iy + (ih - 14) / 2, "Fin de tâche", TM_INK);
                else gfx_text_ui(px + 12, iy + (ih - 14) / 2, plabels[i - 1], TM_INK);
            } else {
                gfx_text_ui(px + 12, iy + 4, plabels[i], TM_INK);
            }
        }
    }
}
