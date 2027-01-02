/* tasksch.c — Planificateur de taches Windows 11 (0.1.941).
 *
 * Cree des taches (programme, heure, repetition), les execute vraiment en
 * lancant le programme par le lanceur du bureau, tient un journal des
 * executions et permet de desactiver, reactiver et supprimer une tache.
 * Les taches sont conservees dans /tasksched.ini (state_save).
 *
 * Heure : "HH:MM" (prochaine occurrence, horloge de demarrage) ou "+Ns"
 * (delai en secondes apres la creation / le chargement).
 * Repetition : "once" (une fois), "10s" (toutes les 10 s), "daily" (24 h).
 */
#include <stdint.h>
#include "tasksch.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "state.h"
#include "desktop.h"

#define TS_MAX 8
#define TS_STATE "/tasksched.ini"

struct ts_task {
    int id;
    char prog[24];
    char time[16];
    char repeat[8];
    int enabled;
    int runs;
    uint64_t next_tick;
};

static struct ts_task tasks[TS_MAX];
static int ntasks;
static int next_id = 1;
static int active;
static int sel;
static int top;
static int loaded;
static int dirty;
static uint64_t last_draw;
static char logbuf[6][64];
static int nlog;

/* Formulaire de creation. */
static int form;        /* 0 ferme, 1 programme, 2 heure, 3 repetition */
static char fprog[24];
static int fprog_n;
static char ftime[16];
static int ftime_n;
static int frep;        /* 0 once, 1 10s, 2 daily */
static const char *rep_names[3] = { "once", "10s", "daily" };
static const char *rep_labels[3] = { "Une fois", "Toutes les 10 s", "Quotidienne" };

static void tscopy(char *d, const char *s, int cap)
{
    int i = 0;
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = '\0';
}

static void ts_log(const char *line)
{
    if (nlog >= 6) {
        for (int i = 1; i < 6; i++) tscopy(logbuf[i - 1], logbuf[i], 64);
        nlog = 5;
    }
    tscopy(logbuf[nlog++], line, 64);
}

static void ts_num(char *b, int cap, int *n, int v)
{
    char r[12]; int ri = 0;
    if (v == 0) r[ri++] = '0';
    while (v > 0 && ri < 12) { r[ri++] = (char)('0' + (v % 10)); v /= 10; }
    while (ri > 0 && *n < cap - 1) b[(*n)++] = r[--ri];
    b[*n] = '\0';
}

static uint64_t ts_parse_delay(const char *t, int *is_delay)
{
    *is_delay = 0;
    if (!t[0]) return 0;
    int has_colon = 0;
    for (int i = 0; t[i]; i++) if (t[i] == ':') has_colon = 1;
    if (t[0] == '+' || !has_colon) {
        int v = 0;
        for (int i = (t[0] == '+' ? 1 : 0); t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + (t[i] - '0');
        if (v <= 0) v = 1;
        *is_delay = 1;
        return (uint64_t)v * 100ULL;
    }
    /* HH:MM -> secondes du jour, prochaine occurrence sur l'horloge de boot. */
    int hh = 0, mm = 0, i = 0;
    for (; t[i] >= '0' && t[i] <= '9'; i++) hh = hh * 10 + (t[i] - '0');
    if (t[i] == ':') i++;
    for (; t[i] >= '0' && t[i] <= '9'; i++) mm = mm * 10 + (t[i] - '0');
    int target = hh * 3600 + mm * 60;
    uint64_t now = timer_ticks() / 100ULL;
    uint64_t day = 86400ULL;
    uint64_t cur = now % day;
    uint64_t delta = (uint64_t)target >= cur ? (uint64_t)target - cur : day - cur + (uint64_t)target;
    if (delta == 0) delta = day;
    return delta * 100ULL;
}

static void tasksch_save(void)
{
    char buf[1024];
    int n = 0;
    for (int i = 0; i < ntasks && n < 980; i++) {
        ts_num(buf, sizeof buf, &n, tasks[i].id);
        buf[n++] = '|';
        for (int j = 0; tasks[i].prog[j] && n < 990; j++) buf[n++] = tasks[i].prog[j];
        buf[n++] = '|';
        for (int j = 0; tasks[i].time[j] && n < 990; j++) buf[n++] = tasks[i].time[j];
        buf[n++] = '|';
        for (int j = 0; tasks[i].repeat[j] && n < 990; j++) buf[n++] = tasks[i].repeat[j];
        buf[n++] = '|';
        buf[n++] = tasks[i].enabled ? '1' : '0';
        buf[n++] = '|';
        ts_num(buf, sizeof buf, &n, tasks[i].runs);
        buf[n++] = '\n';
    }
    buf[n] = '\0';
    state_save(TS_STATE, buf, n);
}

static void tasksch_load(void)
{
    loaded = 1;
    char buf[1024];
    int got = state_load(TS_STATE, buf, sizeof buf);
    if (got <= 0) {
        ntasks = 0;
        return;
    }
    int p = 0;
    while (buf[p] && ntasks < TS_MAX) {
        char line[160]; int li = 0;
        while (buf[p] && buf[p] != '\n' && buf[p] != '\r' && li < 159) line[li++] = buf[p++];
        while (buf[p] == '\n' || buf[p] == '\r') p++;
        line[li] = '\0';
        if (!line[0]) continue;
        struct ts_task t;
        for (int i = 0; i < (int)sizeof t; i++) ((char *)&t)[i] = 0;
        int f = 0; int i = 0;
        char fields[6][32]; int fl[6]; int fn[6];
        for (int k = 0; k < 6; k++) { fields[k][0] = '\0'; fl[k] = 0; fn[k] = 0; }
        while (line[i] && f < 6) {
            if (line[i] == '|') { fields[f][fl[f]] = '\0'; f++; i++; continue; }
            if (fl[f] < 31) fields[f][fl[f]++] = line[i];
            i++;
        }
        fields[f][fl[f]] = '\0';
        if (f < 5) continue;
        int v = 0;
        for (int j = 0; fields[0][j]; j++) v = v * 10 + (fields[0][j] - '0');
        t.id = v;
        if (t.id >= next_id) next_id = t.id + 1;
        tscopy(t.prog, fields[1], sizeof t.prog);
        tscopy(t.time, fields[2], sizeof t.time);
        tscopy(t.repeat, fields[3], sizeof t.repeat);
        t.enabled = fields[4][0] == '1';
        int r = 0;
        for (int j = 0; fields[5][j]; j++) r = r * 10 + (fields[5][j] - '0');
        t.runs = r;
        if (t.enabled) {
            int is_delay = 0;
            uint64_t d = ts_parse_delay(t.time, &is_delay);
            t.next_tick = timer_ticks() + (is_delay ? d : 0);
            if (!is_delay) t.next_tick = timer_ticks() + d;
        }
        tasks[ntasks++] = t;
        (void)fn;
    }
}

static void ts_format_line(char *out, int cap, struct ts_task *t)
{
    int n = 0;
    int id = t->id;
    char r[12]; int ri = 0;
    out[n++] = '#';
    if (id == 0) r[ri++] = '0';
    while (id > 0 && ri < 12) { r[ri++] = (char)('0' + (id % 10)); id /= 10; }
    while (ri > 0 && n < cap - 1) out[n++] = r[--ri];
    out[n++] = ' '; out[n] = '\0';
    for (int i = 0; t->prog[i] && n < cap - 8; i++) out[n++] = t->prog[i];
    out[n++] = ' ';
    for (int i = 0; t->time[i] && n < cap - 8; i++) out[n++] = t->time[i];
    out[n++] = ' ';
    for (int i = 0; t->repeat[i] && n < cap - 8; i++) out[n++] = t->repeat[i];
    out[n++] = ' ';
    const char *st = t->enabled ? "active" : "desactivee";
    for (int i = 0; st[i] && n < cap - 12; i++) out[n++] = st[i];
    out[n++] = ' ';
    out[n] = '\0';
    const char *rn = "runs=";
    for (int i = 0; rn[i] && n < cap - 2; i++) out[n++] = rn[i];
    ts_num(out, cap, &n, t->runs);
    out[n] = '\0';
}

static void ts_create(void)
{
    if (ntasks >= TS_MAX) {
        serial_write("tasksch: full\n");
        ts_log("Liste pleine (8 taches maximum)");
        return;
    }
    if (fprog_n == 0 || ftime_n == 0) {
        serial_write("tasksch: create invalid\n");
        ts_log("Programme et heure obligatoires");
        return;
    }
    struct ts_task *t = &tasks[ntasks];
    for (int i = 0; i < (int)sizeof *t; i++) ((char *)t)[i] = 0;
    t->id = next_id++;
    tscopy(t->prog, fprog, sizeof t->prog);
    tscopy(t->time, ftime, sizeof t->time);
    tscopy(t->repeat, rep_names[frep], sizeof t->repeat);
    t->enabled = 1;
    int is_delay = 0;
    uint64_t d = ts_parse_delay(t->time, &is_delay);
    t->next_tick = timer_ticks() + d;
    ntasks++;
    sel = ntasks - 1;
    dirty = 1;
    serial_write("tasksch: created id=");
    serial_write_dec((uint64_t)t->id);
    serial_write(" program=");
    serial_write(t->prog);
    serial_write(" time=");
    serial_write(t->time);
    serial_write(" repeat=");
    serial_write(t->repeat);
    serial_write(" enabled=1\n");
    char msg[64]; tscopy(msg, "Tache #", sizeof msg);
    int n = 0; while (msg[n]) n++;
    ts_num(msg, sizeof msg, &n, t->id);
    tscopy(msg + n, " creee", (int)sizeof msg - n);
    ts_log(msg);
    tasksch_save();
}

static void ts_run(struct ts_task *t)
{
    serial_write("tasksch: run id=");
    serial_write_dec((uint64_t)t->id);
    serial_write(" program=");
    serial_write(t->prog);
    serial_write(" repeat=");
    serial_write(t->repeat);
    serial_write("\n");
    int r = desktop_launch_program(t->prog);
    desktop_focus_tasksch();
    t->runs++;
    uint64_t now = timer_ticks();
    if (t->repeat[0] == '1') t->next_tick = now + 1000ULL;
    else if (t->repeat[0] == 'd') t->next_tick = now + 8640000ULL;
    else { t->enabled = 0; t->next_tick = 0; }
    serial_write("tasksch: exec id=");
    serial_write_dec((uint64_t)t->id);
    serial_write(" program=");
    serial_write(t->prog);
    serial_write(" result=");
    serial_write_dec((uint64_t)(r == 0 ? 0 : r));
    serial_write(" runs=");
    serial_write_dec((uint64_t)t->runs);
    serial_write("\n");
    char msg[64]; tscopy(msg, "Execution #", sizeof msg);
    int n = 0; while (msg[n]) n++;
    ts_num(msg, sizeof msg, &n, t->id);
    tscopy(msg + n, " -> ", (int)sizeof msg - n);
    int m = 0; while (msg[m]) m++;
    for (int i = 0; t->prog[i] && m < 63; i++) msg[m++] = t->prog[i];
    msg[m] = '\0';
    ts_log(msg);
    tasksch_save();
}

void tasksch_tick(void)
{
    if (!loaded) tasksch_load();
    uint64_t now = timer_ticks();
    for (int i = 0; i < ntasks; i++) {
        struct ts_task *t = &tasks[i];
        if (!t->enabled || t->next_tick == 0) continue;
        if (now >= t->next_tick) {
            ts_run(t);
            dirty = 1;
        }
    }
}

int tasksch_wants_frame(void)
{
    if (!active) return 0;
    uint64_t now = timer_ticks();
    if (dirty) return 1;
    return now - last_draw >= 10;
}

void tasksch_open(void)
{
    if (!loaded) tasksch_load();
    active = 1;
    form = 0;
    last_draw = timer_ticks();
    dirty = 1;
    serial_write("tasksch: opened tasks=");
    serial_write_dec((uint64_t)ntasks);
    serial_write("\n");
}

int tasksch_active(void) { return active; }

void tasksch_close(void)
{
    if (!active) return;
    active = 0;
    form = 0;
    serial_write("tasksch: closed\n");
}

static void ts_toggle(void)
{
    if (sel < 0 || sel >= ntasks) return;
    struct ts_task *t = &tasks[sel];
    if (t->enabled) {
        t->enabled = 0;
        serial_write("tasksch: disabled id=");
        serial_write_dec((uint64_t)t->id);
        serial_write("\n");
        ts_log("Tache desactivee");
    } else {
        t->enabled = 1;
        int is_delay = 0;
        uint64_t d = ts_parse_delay(t->time, &is_delay);
        t->next_tick = timer_ticks() + (d > 0 ? d : 100ULL);
        serial_write("tasksch: enabled id=");
        serial_write_dec((uint64_t)t->id);
        serial_write("\n");
        ts_log("Tache reactivee");
    }
    tasksch_save();
}

static void ts_remove(void)
{
    if (sel < 0 || sel >= ntasks) return;
    int id = tasks[sel].id;
    for (int i = sel; i < ntasks - 1; i++) tasks[i] = tasks[i + 1];
    ntasks--;
    if (sel >= ntasks) sel = ntasks - 1;
    if (sel < 0) sel = 0;
    serial_write("tasksch: removed id=");
    serial_write_dec((uint64_t)id);
    serial_write("\n");
    ts_log("Tache supprimee");
    tasksch_save();
}

void tasksch_key(int ch)
{
    if (!active) return;
    if (form) {
        if (ch == 27) {
            form = 0;
            serial_write("tasksch: create cancelled\n");
            return;
        }
        if (ch == '\n' || ch == '\r') {
            if (form == 1) {
                if (fprog_n == 0) { serial_write("tasksch: form empty program\n"); return; }
                form = 2;
            } else if (form == 2) {
                if (ftime_n == 0) { serial_write("tasksch: form empty time\n"); return; }
                form = 3;
            } else {
                ts_create();
                form = 0;
            }
            return;
        }
        if (form == 1) {
            if (ch == 8 || ch == 127) { if (fprog_n > 0) fprog[--fprog_n] = '\0'; return; }
            if (fprog_n < (int)sizeof fprog - 1 &&
                ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                 (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')) {
                fprog[fprog_n++] = (char)ch;
                fprog[fprog_n] = '\0';
            }
        } else if (form == 2) {
            if (ch == 8 || ch == 127) { if (ftime_n > 0) ftime[--ftime_n] = '\0'; return; }
            if (ftime_n < (int)sizeof ftime - 1 &&
                ((ch >= '0' && ch <= '9') || ch == ':' || ch == '+')) {
                ftime[ftime_n++] = (char)ch;
                ftime[ftime_n] = '\0';
            }
        } else {
            if (ch == 'r' || ch == 'R') {
                frep = (frep + 1) % 3;
                serial_write("tasksch: form repeat ");
                serial_write(rep_names[frep]);
                serial_write("\n");
            }
        }
        return;
    }
    if (ch == 27 || ch == 'q' || ch == 'Q') { tasksch_close(); return; }
    if (ch == 'n' || ch == 'N') {
        form = 1;
        fprog[0] = '\0'; fprog_n = 0;
        ftime[0] = '\0'; ftime_n = 0;
        frep = 0;
        serial_write("tasksch: create form program\n");
        return;
    }
    if (ch == 'j' || ch == 'J') {
        if (sel < ntasks - 1) sel++;
        return;
    }
    if (ch == 'k' || ch == 'K') {
        if (sel > 0) sel--;
        return;
    }
    if (ch == 't' || ch == 'T') { ts_toggle(); return; }
    if (ch == 's' || ch == 'S') { ts_remove(); return; }
}

void tasksch_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w;
    if (!active || form) return;
    int vis = (h - 150) / 22;
    if (vis < 1) vis = 1;
    for (int row = 0; row < vis; row++) {
        int i = top + row;
        if (i >= ntasks) break;
        int ry = y + 54 + row * 22;
        if (mx >= x && mx < x + 360 && my >= ry && my < ry + 20) { sel = i; return; }
    }
    int by = y + 54 + vis * 22 + 8;
    if (mx >= x + 14 && mx < x + 110 && my >= by && my < by + 28) {
        form = 1;
        fprog[0] = '\0'; fprog_n = 0;
        ftime[0] = '\0'; ftime_n = 0;
        frep = 0;
        serial_write("tasksch: create form program\n");
        return;
    }
    if (mx >= x + 120 && mx < x + 230 && my >= by && my < by + 28) { ts_toggle(); return; }
    if (mx >= x + 240 && mx < x + 340 && my >= by && my < by + 28) { ts_remove(); return; }
}

static void ts_text_num(int x, int y, const char *label, int v, uint32_t color)
{
    char b[80]; int n = 0;
    for (int i = 0; label[i] && n < 70; i++) b[n++] = label[i];
    ts_num(b, sizeof b, &n, v);
    gfx_text_ui(x, y, b, color);
}

void tasksch_draw(int x, int y, int w, int h)
{
    if (!active) return;
    tasksch_tick();
    last_draw = timer_ticks();
    dirty = 0;
    const uint32_t BG = 0x00F3F3F3, BAR = 0x00E8E8E8, PANEL = 0x00FFFFFF;
    const uint32_t EDGE = 0x00C8CCD2, INK = 0x001A1A1A, MUTED = 0x00666666;
    const uint32_t ACC = 0x000078D4, OK = 0x000F7B0F, OFF = 0x008A6D00;
    gfx_fill(x, y, w, h, BG);
    gfx_fill(x, y, w, 30, BAR);
    gfx_text_ui_bold(x + 10, y + 9, "Planificateur de taches", INK);
    gfx_text_ui(x + 10, y + 36, "Taches programmees", MUTED);

    int vis = (h - 150) / 22;
    if (vis < 1) vis = 1;
    if (sel < top) top = sel;
    if (sel >= top + vis) top = sel - vis + 1;
    if (top < 0) top = 0;
    gfx_fill(x + 10, y + 54, w - 20, vis * 22 + 4, PANEL);
    gfx_frame(x + 10, y + 54, w - 20, vis * 22 + 4, EDGE);
    if (ntasks == 0) {
        gfx_text_ui(x + 22, y + 64, "Aucune tache. Touche N pour en creer une.", MUTED);
    }
    for (int row = 0; row < vis; row++) {
        int i = top + row;
        if (i >= ntasks) break;
        int ry = y + 54 + row * 22;
        if (i == sel) {
            gfx_fill(x + 12, ry + 1, w - 24, 20, 0x00DCE9F8);
            gfx_fill(x + 12, ry + 1, 3, 20, ACC);
        }
        char line[80];
        ts_format_line(line, sizeof line, &tasks[i]);
        gfx_text_ui(x + 20, ry + 4, line, tasks[i].enabled ? INK : OFF);
    }

    int by = y + 54 + vis * 22 + 8;
    gfx_round_rect(x + 14, by, 96, 28, 4, ACC);
    gfx_text_ui_bold(x + 26, by + 8, "Nouvelle", 0x00FFFFFF);
    gfx_round_rect(x + 120, by, 110, 28, 4, 0x00E8E8E8);
    gfx_text_ui_bold(x + 132, by + 8, "Activer/Desact.", INK);
    gfx_round_rect(x + 240, by, 100, 28, 4, 0x00E8E8E8);
    gfx_text_ui_bold(x + 256, by + 8, "Supprimer", INK);

    int fy = by + 40;
    if (form) {
        gfx_fill(x + 10, fy, w - 20, 84, 0x00FFF8E1);
        gfx_frame(x + 10, fy, w - 20, 84, ACC);
        gfx_text_ui_bold(x + 20, fy + 8, "Nouvelle tache", INK);
        gfx_text_ui(x + 20, fy + 28, "Programme :", MUTED);
        gfx_text_ui(x + 120, fy + 28, fprog_n ? fprog : "(ex. calc)", form == 1 ? ACC : INK);
        gfx_text_ui(x + 20, fy + 48, "Heure :", MUTED);
        gfx_text_ui(x + 120, fy + 48, ftime_n ? ftime : "(HH:MM ou secondes)", form == 2 ? ACC : INK);
        gfx_text_ui(x + 260, fy + 48, "Repetition :", MUTED);
        gfx_text_ui(x + 360, fy + 48, rep_labels[frep], form == 3 ? ACC : INK);
        gfx_text_ui(x + 20, fy + 67, "Entree : valider le champ ; R : repetition ; Echap : annuler", MUTED);
    } else {
        gfx_text_ui(x + 14, fy + 4, "Nouvelle tache (N) : programme, heure HH:MM ou +Ns, repetition R.", MUTED);
    }

    int ly = fy + 100;
    gfx_text_ui_bold(x + 14, ly, "Journal des executions", INK);
    for (int i = 0; i < nlog; i++)
        gfx_text_ui(x + 20, ly + 18 + i * 16, logbuf[i], i == nlog - 1 ? OK : MUTED);
    gfx_text_ui(x + 14, y + h - 24, "J/K : selection   T : activer/desactiver   S : supprimer   Q : fermer", MUTED);
    ts_text_num(x + w - 150, y + 36, "Taches : ", ntasks, MUTED);
}
