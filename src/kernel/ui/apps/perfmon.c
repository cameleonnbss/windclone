/* perfmon.c — Moniteur de performance reel.
 *
 * Fenetre dediee avec trois courbes calculees a partir de mesures noyau :
 *  - CPU : somme des cpu_ticks des processus (proc_list) entre deux echantillons,
 *    rapportee aux ticks ecoules (PIT 100 Hz), bornee a 100 %.
 *  - Memoire : pmm_total_bytes() / pmm_free_bytes(), pourcentage utilise.
 *  - Stockage : volumes FAT montes (fat_volume_count / fat_volume_at), clusters
 *    utilises * cluster_bytes par rapport a total_bytes ; a defaut le disque
 *    ATA 0 via ata_dev_sectors().
 * Un echantillon est pris toutes les 100 ms d'affichage (tick timer), la courbe
 * garde 120 points et un journal serial est ecrit une fois par seconde.
 */
#include <stdint.h>
#include <stddef.h>
#include "perfmon.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "perf.h"
#include "proc.h"
#include "pmm.h"
#include "fat.h"
#include "ata.h"

#define PM_HIST 120
#define PM_MAXPROC 64
#define PM_SAMPLE_TICKS 10   /* 100 ms a 100 Hz */
#define PM_LOG_TICKS 100     /* 1 s */

static int pm_active;
static int pm_hist[3][PM_HIST];
static int pm_head;
static int pm_count;
static uint64_t pm_prev_tick;
static uint64_t pm_prev_cpu;
static uint64_t pm_prev_tsc;
static uint64_t pm_prev_frame;
static uint64_t pm_log_tick;
static int pm_cpu;
static int pm_mem;
static int pm_disk;
static uint64_t pm_mem_used_mb, pm_mem_total_mb, pm_mem_free_mb;
static uint64_t pm_disk_used_mb, pm_disk_total_mb;
static int pm_procs;
static int pm_samples_logged;

static const uint32_t PM_BG    = 0x00F3F3F3;
static const uint32_t PM_BAR   = 0x00E8E8E8;
static const uint32_t PM_PANEL = 0x00FFFFFF;
static const uint32_t PM_EDGE  = 0x00C8CCD2;
static const uint32_t PM_INK   = 0x001A1A1A;
static const uint32_t PM_MUTED = 0x00666666;
static const uint32_t PM_CPU   = 0x000078D4;
static const uint32_t PM_MEMC  = 0x002E9E44;
static const uint32_t PM_DISKC = 0x00C45A00;

static void pm_putnum(char *b, int *n, int cap, uint64_t v)
{
    char r[24]; int ri = 0;
    if (v == 0) r[ri++] = '0';
    while (v > 0 && ri < 24) { r[ri++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (ri > 0 && *n < cap - 1) b[(*n)++] = r[--ri];
}
static void pm_puts(char *b, int *n, int cap, const char *s)
{
    for (int i = 0; s[i] && *n < cap - 1; i++) b[(*n)++] = s[i];
}
static void pm_putln(char *b, int *n, int cap, const char *s)
{
    pm_puts(b, n, cap, s);
    if (*n < cap - 1) b[(*n)++] = '\n';
    b[*n] = '\0';
}
static void pm_putdec_ln(const char *label, uint64_t v)
{
    serial_write(label);
    serial_write_dec(v);
    serial_write("\n");
}

static uint64_t pm_cpu_total_ticks(int *count)
{
    static struct proc_info pl[PM_MAXPROC];
    int n = proc_list(pl, PM_MAXPROC);
    if (n < 0) n = 0;
    uint64_t total = 0;
    for (int i = 0; i < n; i++) total += pl[i].cpu_ticks;
    if (count) *count = n;
    return total;
}

static void pm_storage(uint64_t *used_mb, uint64_t *total_mb)
{
    uint64_t used = 0, total = 0;
    int nv = fat_volume_count();
    for (int i = 0; i < nv; i++) {
        struct fat_vol *v = fat_volume_at(i);
        if (!v) continue;
        total += v->total_bytes;
        uint64_t u = (uint64_t)v->used_clusters * (uint64_t)v->cluster_bytes;
        if (u > v->total_bytes) u = v->total_bytes;
        used += u;
    }
    if (total == 0) {
        uint64_t sec = ata_dev_sectors(0);
        total = sec * 512ULL;
    }
    *used_mb = used / (1024ULL * 1024ULL);
    *total_mb = total / (1024ULL * 1024ULL);
}

static void pm_sample(void)
{
    uint64_t now = timer_ticks();
    if (now - pm_prev_tick < PM_SAMPLE_TICKS) return;
    int nproc = 0;
    uint64_t ct = pm_cpu_total_ticks(&nproc);
    uint64_t dt = now - pm_prev_tick;
    uint64_t tsc = perf_rdtsc();
    uint64_t frames = perf_frame_cycles();
    if (dt > 0) {
        uint64_t dc = ct > pm_prev_cpu ? ct - pm_prev_cpu : 0;
        uint64_t pct = (dc * 100ULL) / dt;
        uint64_t dtsc = tsc > pm_prev_tsc ? tsc - pm_prev_tsc : 0;
        uint64_t dfr = frames > pm_prev_frame ? frames - pm_prev_frame : 0;
        uint64_t fpct = dtsc ? (dfr * 100ULL) / dtsc : 0;
        if (fpct > pct) pct = fpct;
        if (pct > 100) pct = 100;
        pm_cpu = (int)pct;
    }
    pm_prev_tick = now;
    pm_prev_cpu = ct;
    pm_prev_tsc = tsc;
    pm_prev_frame = frames;
    pm_procs = nproc;

    uint64_t total = pmm_total_bytes();
    uint64_t freeb = pmm_free_bytes();
    if (freeb > total) freeb = total;
    uint64_t usedb = total - freeb;
    pm_mem_total_mb = total / (1024ULL * 1024ULL);
    pm_mem_free_mb = freeb / (1024ULL * 1024ULL);
    pm_mem_used_mb = usedb / (1024ULL * 1024ULL);
    pm_mem = total ? (int)((usedb * 100ULL) / total) : 0;

    pm_storage(&pm_disk_used_mb, &pm_disk_total_mb);
    pm_disk = pm_disk_total_mb ? (int)((pm_disk_used_mb * 100ULL) / pm_disk_total_mb) : 0;
    if (pm_disk > 100) pm_disk = 100;

    pm_hist[0][pm_head] = pm_cpu;
    pm_hist[1][pm_head] = pm_mem;
    pm_hist[2][pm_head] = pm_disk;
    pm_head = (pm_head + 1) % PM_HIST;
    if (pm_count < PM_HIST) pm_count++;

    if (now - pm_log_tick >= PM_LOG_TICKS) {
        pm_log_tick = now;
        pm_samples_logged++;
        char b[224]; int n = 0;
        pm_puts(b, &n, sizeof b, "perfmon: sample cpu=");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_cpu);
        pm_puts(b, &n, sizeof b, "% mem=");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_mem);
        pm_puts(b, &n, sizeof b, "% mem_used=");
        pm_putnum(b, &n, sizeof b, pm_mem_used_mb);
        pm_puts(b, &n, sizeof b, "MB mem_free=");
        pm_putnum(b, &n, sizeof b, pm_mem_free_mb);
        pm_puts(b, &n, sizeof b, "MB mem_total=");
        pm_putnum(b, &n, sizeof b, pm_mem_total_mb);
        pm_puts(b, &n, sizeof b, "MB disk=");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_disk);
        pm_puts(b, &n, sizeof b, "% disk_used=");
        pm_putnum(b, &n, sizeof b, pm_disk_used_mb);
        pm_puts(b, &n, sizeof b, "MB disk_total=");
        pm_putnum(b, &n, sizeof b, pm_disk_total_mb);
        pm_puts(b, &n, sizeof b, "MB hist=");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_count);
        pm_puts(b, &n, sizeof b, " procs=");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_procs);
        pm_putln(b, &n, sizeof b, "");
        serial_write(b);
    }
}

void perfmon_open(void)
{
    pm_active = 1;
    pm_head = 0; pm_count = 0;
    pm_cpu = 0; pm_mem = 0; pm_disk = 0;
    pm_samples_logged = 0;
    pm_prev_tick = timer_ticks();
    pm_log_tick = pm_prev_tick;
    pm_prev_cpu = pm_cpu_total_ticks(&pm_procs);
    pm_prev_tsc = perf_rdtsc();
    pm_prev_frame = perf_frame_cycles();
    /* premier echantillon immediat : memoire et stockage reels des l'ouverture */
    uint64_t total = pmm_total_bytes();
    uint64_t freeb = pmm_free_bytes();
    if (freeb > total) freeb = total;
    uint64_t usedb = total - freeb;
    pm_mem_total_mb = total / (1024ULL * 1024ULL);
    pm_mem_free_mb = freeb / (1024ULL * 1024ULL);
    pm_mem_used_mb = usedb / (1024ULL * 1024ULL);
    pm_mem = total ? (int)((usedb * 100ULL) / total) : 0;
    pm_storage(&pm_disk_used_mb, &pm_disk_total_mb);
    pm_disk = pm_disk_total_mb ? (int)((pm_disk_used_mb * 100ULL) / pm_disk_total_mb) : 0;
    if (pm_disk > 100) pm_disk = 100;
    pm_hist[0][0] = 0; pm_hist[1][0] = pm_mem; pm_hist[2][0] = pm_disk;
    pm_head = 1; pm_count = 1;
    serial_write("perfmon: opened\n");
    pm_putdec_ln("perfmon: memory used MB=", pm_mem_used_mb);
    pm_putdec_ln("perfmon: memory free MB=", pm_mem_free_mb);
    pm_putdec_ln("perfmon: memory total MB=", pm_mem_total_mb);
    pm_putdec_ln("perfmon: storage used MB=", pm_disk_used_mb);
    pm_putdec_ln("perfmon: storage total MB=", pm_disk_total_mb);
    pm_putdec_ln("perfmon: processes=", (uint64_t)pm_procs);
}

void perfmon_close(void)
{
    if (!pm_active) return;
    pm_active = 0;
    serial_write("perfmon: closed samples=");
    serial_write_dec((uint64_t)pm_samples_logged);
    serial_write("\n");
}

int perfmon_active(void) { return pm_active; }
int perfmon_wants_frame(void)
{
    return pm_active && (timer_ticks() - pm_prev_tick >= PM_SAMPLE_TICKS);
}

void perfmon_key(int ch)
{
    if (!pm_active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) perfmon_close();
    else if (ch == 'c' || ch == 'C') {
        for (int i = 0; i < 3; i++) pm_hist[i][0] = 0;
    }
}

void perfmon_click(int mx, int my, int x, int y, int w, int h)
{
    (void)mx; (void)my; (void)x; (void)y; (void)w; (void)h;
}

static void pm_curve(int x0, int y0, int gw, int gh, int which, uint32_t color)
{
    if (pm_count <= 0) return;
    int px0 = -1, py0 = -1;
    for (int i = 0; i < pm_count; i++) {
        int idx = (pm_head - pm_count + i + PM_HIST * 4) % PM_HIST;
        int v = pm_hist[which][idx];
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        int px = x0 + (pm_count > 1 ? (i * (gw - 2)) / (pm_count - 1) : 0);
        int py = y0 + gh - 2 - (v * (gh - 4)) / 100;
        if (px0 >= 0) {
            int a = py0 < py ? py0 : py;
            int b = py0 > py ? py0 : py;
            if (px > px0) gfx_fill(px0, a, px - px0 + 1, b - a + 1, color);
            else gfx_fill(px0, a, 2, b - a + 1, color);
        }
        gfx_fill(px, py, 2, 2, color);
        px0 = px; py0 = py;
    }
}

static void pm_card(int x, int y, int w, int h, const char *title,
                    const char *value, uint32_t color, int which,
                    const char *sub1, const char *sub2)
{
    gfx_fill(x, y, w, h, PM_PANEL);
    gfx_frame(x, y, w, h, PM_EDGE);
    gfx_fill(x + 1, y + 1, 4, h - 2, color);
    gfx_text_ui_bold(x + 14, y + 8, title, PM_INK);
    gfx_text_ui_bold(x + 14, y + 26, value, color);
    gfx_text_ui(x + 14, y + 46, sub1, PM_MUTED);
    gfx_text_ui(x + 14, y + 62, sub2, PM_MUTED);
    int gx = x + w - 280, gy = y + 10, gw = 270, gh = h - 20;
    if (gw < 80) { gw = w - 28; gx = x + 14; gy = y + 80; gh = h - 90; }
    if (gh < 30) return;
    gfx_fill(gx, gy, gw, gh, 0x00F7F9FC);
    gfx_frame(gx, gy, gw, gh, PM_EDGE);
    for (int k = 1; k < 4; k++) gfx_fill(gx + 1, gy + (gh * k) / 4, gw - 2, 1, 0x00E8ECF2);
    pm_curve(gx + 2, gy + 2, gw - 4, gh - 4, which, color);
}

void perfmon_draw(int x, int y, int w, int h)
{
    if (!pm_active) return;
    pm_sample();
    gfx_fill(x, y, w, h, PM_BG);
    gfx_fill(x, y, w, 26, PM_BAR);
    gfx_text_ui_bold(x + 10, y + 7, "Moniteur de performance", PM_INK);
    {
        char b[96]; int n = 0;
        pm_puts(b, &n, sizeof b, "Processus : ");
        pm_putnum(b, &n, sizeof b, (uint64_t)pm_procs);
        pm_puts(b, &n, sizeof b, "   Duree : ");
        pm_putnum(b, &n, sizeof b, timer_ticks() / 100ULL);
        pm_puts(b, &n, sizeof b, " s   Echantillons : ");
        pm_putnum(b, &n, sizeof b, (uint64_t)(pm_count > 0 ? pm_count - 1 : 0));
        b[n] = '\0';
        gfx_text_ui(x + 10, y + 34, b, PM_MUTED);
    }
    int top = y + 54;
    int usable = h - 54 - 24;
    int gap = 8;
    int ch = (usable - 2 * gap) / 3;
    if (ch < 90) ch = 90;
    int cw = w - 20;
    char v1[48], s1[64], s2[64]; int n;
    /* CPU */
    n = 0; pm_puts(v1, &n, sizeof v1, ""); pm_putnum(v1, &n, sizeof v1, (uint64_t)pm_cpu); pm_puts(v1, &n, sizeof v1, " %"); v1[n] = '\0';
    n = 0; pm_puts(s1, &n, sizeof s1, "Utilisation processeur (ticks reels)"); s1[n] = '\0';
    n = 0; pm_puts(s2, &n, sizeof s2, "Processus actifs : "); pm_putnum(s2, &n, sizeof s2, (uint64_t)pm_procs); s2[n] = '\0';
    pm_card(x + 10, top, cw, ch, "Processeur", v1, PM_CPU, 0, s1, s2);
    /* Memoire */
    n = 0; pm_putnum(v1, &n, sizeof v1, (uint64_t)pm_mem); pm_puts(v1, &n, sizeof v1, " %"); v1[n] = '\0';
    n = 0; pm_puts(s1, &n, sizeof s1, "Utilisee : "); pm_putnum(s1, &n, sizeof s1, pm_mem_used_mb);
    pm_puts(s1, &n, sizeof s1, " Mo / "); pm_putnum(s1, &n, sizeof s1, pm_mem_total_mb); pm_puts(s1, &n, sizeof s1, " Mo"); s1[n] = '\0';
    n = 0; pm_puts(s2, &n, sizeof s2, "Libre : "); pm_putnum(s2, &n, sizeof s2, pm_mem_free_mb); pm_puts(s2, &n, sizeof s2, " Mo"); s2[n] = '\0';
    pm_card(x + 10, top + ch + gap, cw, ch, "Memoire", v1, PM_MEMC, 1, s1, s2);
    /* Stockage */
    n = 0; pm_putnum(v1, &n, sizeof v1, (uint64_t)pm_disk); pm_puts(v1, &n, sizeof v1, " %"); v1[n] = '\0';
    n = 0; pm_puts(s1, &n, sizeof s1, "Utilise : "); pm_putnum(s1, &n, sizeof s1, pm_disk_used_mb);
    pm_puts(s1, &n, sizeof s1, " Mo / "); pm_putnum(s1, &n, sizeof s1, pm_disk_total_mb); pm_puts(s1, &n, sizeof s1, " Mo"); s1[n] = '\0';
    n = 0; pm_puts(s2, &n, sizeof s2, "Volumes FAT montes"); s2[n] = '\0';
    pm_card(x + 10, top + 2 * (ch + gap), cw, ch, "Stockage", v1, PM_DISKC, 2, s1, s2);
    gfx_text_ui(x + 10, y + h - 20, "Q ou Echap : fermer   C : reinitialiser les courbes", PM_MUTED);
}
