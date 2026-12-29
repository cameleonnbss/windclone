/* WindClone — To Do.
 *
 * Listes (Aujourd'hui, Travail, Courses), tâches cochables avec échéance
 * (Aujourd'hui, Demain, date), ajout au clavier. Tout est persisté dans
 * /Users/<user>/todo.txt.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "todo.h"
#include "contacts.h"
#include "win11.h"
#include "gfx.h"
#include "serial.h"
#include "state.h"
#include "rtc.h"
#include "desktop.h"
#include "string.h"

#define TODO_MAX 48
#define TODO_LISTS 3

struct todo_task {
    char title[64];
    int list;
    int done;
    char due[11];          /* YYYY-MM-DD */
    char time[6];          /* HH:MM, vide si echeance sans heure */
    int reminded;          /* rappel deja envoye (runtime) */
};

static struct todo_task tasks[TODO_MAX];
static int task_n;
static int active;
static int active_list;
static int selected;
static int input_active;
static char input[64];
static int input_len;
static int sort_due;          /* tri par echeance, persiste dans todo.ini */
static int sort_loaded;
static int due_edit;          /* saisie explicite AAAA-MM-JJ */
static int due_edit_idx = -1;
static char due_buf[20];
static int due_len;
static int key_seq, key_num;
static int tasks_loaded;

static const char *const list_names[TODO_LISTS] = { "Aujourd'hui", "Travail", "Courses" };
static const char *const list_short[TODO_LISTS] = { "today", "travail", "courses" };

static void txt(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static void bold(int x, int y, const char *s, uint32_t c) { gfx_text_ui_bold(x, y, s, c); }

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int slen(const char *s) { int n = 0; while (s && s[n]) n++; return n; }

static void dec(char *out, int *o, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) v = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 11) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) out[(*o)++] = t[--n];
}

static int leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}
static int month_days(int y, int m)
{
    static const int md[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (m < 1 || m > 12) return 30;
    int d = md[m - 1];
    if (m == 2 && leap(y)) d = 29;
    return d;
}
static void today_ymd(int *y, int *m, int *d)
{
    int dd = 1, mm = 1, yy = 2026;
    rtc_today(&dd, &mm, &yy);
    *y = yy; *m = mm; *d = dd;
}
static void fmt_hm(char *out, int hh, int mm)
{
    out[0] = (char)('0' + (hh / 10) % 10);
    out[1] = (char)('0' + hh % 10);
    out[2] = ':';
    out[3] = (char)('0' + (mm / 10) % 10);
    out[4] = (char)('0' + mm % 10);
    out[5] = '\0';
}
static int parse_hm(const char *s, int *hh, int *mm)
{
    if (!s || slen(s) != 5 || s[2] != ':') return 0;
    for (int i = 0; i < 5; i++) {
        if (i == 2) continue;
        if (s[i] < '0' || s[i] > '9') return 0;
    }
    int h = (s[0] - '0') * 10 + (s[1] - '0');
    int m = (s[3] - '0') * 10 + (s[4] - '0');
    if (h > 23 || m > 59) return 0;
    *hh = h; *mm = m;
    return 1;
}
static void fmt_ymd(char *out, int y, int m, int d)
{
    int o = 0;
    out[o++] = (char)('0' + (y / 1000) % 10);
    out[o++] = (char)('0' + (y / 100) % 10);
    out[o++] = (char)('0' + (y / 10) % 10);
    out[o++] = (char)('0' + y % 10);
    out[o++] = '-';
    out[o++] = (char)('0' + (m / 10) % 10);
    out[o++] = (char)('0' + m % 10);
    out[o++] = '-';
    out[o++] = (char)('0' + (d / 10) % 10);
    out[o++] = (char)('0' + d % 10);
    out[o] = '\0';
}
static void add_days_ymd(int *y, int *m, int *d, int delta)
{
    for (int k = 0; k < delta; k++) {
        (*d)++;
        if (*d > month_days(*y, *m)) {
            *d = 1;
            (*m)++;
            if (*m > 12) { *m = 1; (*y)++; }
        }
    }
}
static int parse_ymd(const char *s, int *y, int *m, int *d)
{
    int n = 0;
    for (; s[n]; n++) if (n >= 10) return 0;
    if (n != 10 || s[4] != '-' || s[7] != '-') return 0;
    int v[10];
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) continue;
        if (s[i] < '0' || s[i] > '9') return 0;
        v[i] = s[i] - '0';
    }
    *y = v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3];
    *m = v[5] * 10 + v[6];
    *d = v[8] * 10 + v[9];
    return 1;
}
static void due_advance(char *due, int delta)
{
    int y = 0, m = 0, d = 0;
    if (!parse_ymd(due, &y, &m, &d)) {
        today_ymd(&y, &m, &d);
    }
    add_days_ymd(&y, &m, &d, delta);
    fmt_ymd(due, y, m, d);
}
/* tiny local strcmp to avoid extra include */
static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* 1 si l'echeance date+heure est passee (ou la date seule est passee). */
static int task_overdue(const struct todo_task *t,
                        const char *today, const char *nowhm)
{
    if (t->done || !t->due[0]) return 0;
    int c = 0;
    while (t->due[c] && today[c] && t->due[c] == today[c]) c++;
    if (t->due[c] < today[c]) return 1;
    if (t->due[c] > today[c]) return 0;
    if (!t->time[0]) return 0;
    for (int i = 0; t->time[i] && nowhm[i]; i++) {
        if (t->time[i] < nowhm[i]) return 1;
        if (t->time[i] > nowhm[i]) return 0;
    }
    return 0;
}

static void due_label(const char *due, char *out, int cap)
{
    int ty = 0, tm = 0, td = 0, y = 0, m = 0, d = 0;
    today_ymd(&ty, &tm, &td);
    if (parse_ymd(due, &y, &m, &d)) {
        char today[11], tomorrow[11];
        fmt_ymd(today, ty, tm, td);
        if (str_eq(due, today)) { scopy(out, cap, "Aujourd'hui"); return; }
        int ny = ty, nm = tm, nd = td;
        add_days_ymd(&ny, &nm, &nd, 1);
        fmt_ymd(tomorrow, ny, nm, nd);
        if (str_eq(due, tomorrow)) { scopy(out, cap, "Demain"); return; }
        int o = 0;
        out[o++] = (char)('0' + d / 10);
        out[o++] = (char)('0' + d % 10);
        out[o++] = '/';
        out[o++] = (char)('0' + m / 10);
        out[o++] = (char)('0' + m % 10);
        out[o] = '\0';
        (void)cap;
        return;
    }
    scopy(out, cap, "Sans date");
}

static void todo_path(char *out, int cap)
{
    contacts_user_path(out, cap, "todo.txt");
}

static void due_cmp_tasks(const struct todo_task *a, const struct todo_task *b, int *r)
{
    const char *da = a->due, *db = b->due;
    int ae = !da[0], be = !db[0];
    if (ae && be) { *r = 0; return; }
    if (ae) { *r = 1; return; }
    if (be) { *r = -1; return; }
    int i = 0;
    while (da[i] || db[i]) {
        unsigned char ca = (unsigned char)da[i], cb = (unsigned char)db[i];
        if (ca != cb) { *r = ca < cb ? -1 : 1; return; }
        i++;
    }
    const char *ta = a->time, *tb = b->time;
    for (i = 0; ta[i] || tb[i]; i++) {
        unsigned char ca = (unsigned char)ta[i], cb = (unsigned char)tb[i];
        if (ca != cb) { *r = ca < cb ? -1 : 1; return; }
    }
    *r = 0;
}

static void todo_ini_load(void)
{
    if (sort_loaded) return;
    sort_loaded = 1;
    sort_due = 0;
    char path[96];
    contacts_user_path(path, (int)sizeof path, "todo.ini");
    char buf[128];
    int n = state_load(path, buf, (int)sizeof buf - 1);
    if (n > 0) {
        buf[n] = '\0';
        for (int i = 0; i + 8 <= n; i++) {
            if (strncmp(buf + i, "sort=due", 8) == 0) { sort_due = 1; break; }
        }
    }
}

static void todo_ini_save(void)
{
    char path[96];
    contacts_user_path(path, (int)sizeof path, "todo.ini");
    state_save(path, sort_due ? "sort=due\n" : "sort=none\n", sort_due ? 9 : 10);
}

static void todo_log_saved(void)
{
    char path[96];
    todo_path(path, (int)sizeof path);
    serial_write("todo: saved ");
    serial_write_dec((uint64_t)task_n);
    serial_write(" tasks in ");
    serial_write(path);
    serial_write("\n");
}

static void todo_save(void)
{
    char buf[3072];
    int o = 0;
    for (int i = 0; i < task_n; i++) {
        dec(buf, &o, tasks[i].list);
        if (o < 3060) buf[o++] = '|';
        dec(buf, &o, tasks[i].done ? 1 : 0);
        if (o < 3060) buf[o++] = '|';
        for (int k = 0; tasks[i].due[k] && o < 3060; k++) buf[o++] = tasks[i].due[k];
        if (o < 3060) buf[o++] = '|';
        for (int k = 0; tasks[i].time[k] && o < 3060; k++) buf[o++] = tasks[i].time[k];
        if (o < 3060) buf[o++] = '|';
        for (int k = 0; tasks[i].title[k] && o < 3060; k++) buf[o++] = tasks[i].title[k];
        if (o < 3060) buf[o++] = '\n';
    }
    buf[o] = '\0';
    char path[96];
    todo_path(path, (int)sizeof path);
    if (state_save(path, buf, o) == 0)
        todo_log_saved();
    else
        serial_write("todo: save failed\n");
}

static void todo_log_task(int i)
{
    serial_write("todo: task ");
    serial_write_dec((uint64_t)i);
    serial_write(" list=");
    serial_write(list_short[tasks[i].list >= 0 && tasks[i].list < TODO_LISTS ? tasks[i].list : 0]);
    serial_write(" done=");
    serial_write_dec((uint64_t)(tasks[i].done ? 1 : 0));
    serial_write(" due=");
    serial_write(tasks[i].due);
    serial_write(" title=");
    serial_write(tasks[i].title);
    if (tasks[i].time[0]) {
        serial_write(" time=");
        serial_write(tasks[i].time);
    }
    serial_write("\n");
}

static void todo_seed(void)
{
    int y = 0, m = 0, d = 0;
    today_ymd(&y, &m, &d);
    char t0[11], t1[11], t2[11];
    fmt_ymd(t0, y, m, d);
    int y1 = y, m1 = m, d1 = d, y2 = y, m2 = m, d2 = d;
    add_days_ymd(&y1, &m1, &d1, 1);
    add_days_ymd(&y2, &m2, &d2, 2);
    fmt_ymd(t1, y1, m1, d1);
    fmt_ymd(t2, y2, m2, d2);
    static const struct { const char *title; int list; int done; } defs[4] = {
        { "Préparer la démo WindClone", 0, 0 },
        { "Relire les notes de version", 0, 1 },
        { "Envoyer le rapport hebdo", 1, 0 },
        { "Acheter du café", 2, 0 },
    };
    const char *dues[4] = { t0, t0, t1, t2 };
    task_n = 4;
    for (int i = 0; i < task_n; i++) {
        scopy(tasks[i].title, (int)sizeof tasks[i].title, defs[i].title);
        tasks[i].list = defs[i].list;
        tasks[i].done = defs[i].done;
        scopy(tasks[i].due, (int)sizeof tasks[i].due, dues[i]);
        tasks[i].time[0] = '\0';
        tasks[i].reminded = 1;
    }
}

static void todo_load(void)
{
    task_n = 0;
    tasks_loaded = 1;
    char path[96];
    todo_path(path, (int)sizeof path);
    char buf[3072];
    int n = state_load(path, buf, (int)sizeof buf);
    if (n > 0) {
        int i = 0;
        while (i < n && task_n < TODO_MAX) {
            struct todo_task t;
            t.list = 0; t.done = 0; t.title[0] = '\0'; t.due[0] = '\0';
            t.time[0] = '\0'; t.reminded = 1;
            char f3[64], f4[64]; f3[0] = '\0'; f4[0] = '\0';
            int f = 0, o = 0;
            while (i <= n) {
                char c = i < n ? buf[i] : '\n';
                if (c == '\n' || c == '|') {
                    if (f == 0) t.list = o;
                    else if (f == 1) t.done = o ? 1 : 0;
                    else if (f == 2) t.due[o < 10 ? o : 10] = '\0';
                    else if (f == 3) f3[o < 63 ? o : 63] = '\0';
                    else if (f == 4) f4[o < 63 ? o : 63] = '\0';
                    o = 0;
                    f++;
                    if (c == '\n') { i++; break; }
                } else {
                    if (f == 0) {
                        if (c >= '0' && c <= '9' && o < 8) o = o * 10 + (c - '0');
                    } else if (f == 1) {
                        o = (c == '1');
                    } else if (f == 2) {
                        if (o < 10) t.due[o++] = c;
                    } else if (f == 3) {
                        if (o < 63) f3[o++] = c;
                    } else if (f == 4) {
                        if (o < 63) f4[o++] = c;
                    }
                }
                i++;
            }
            if (f >= 5) {
                scopy(t.time, (int)sizeof t.time, f3);
                scopy(t.title, (int)sizeof t.title, f4);
            } else {
                scopy(t.title, (int)sizeof t.title, f3);
            }
            int th = 0, tm2 = 0;
            if (t.time[0] && !parse_hm(t.time, &th, &tm2)) t.time[0] = '\0';
            if (!t.done && t.due[0] && t.time[0]) {
                int ty = 0, tm = 0, td = 0, nh = 0, nm = 0, ns = 0;
                char today[11], nowhm[6];
                today_ymd(&ty, &tm, &td);
                rtc_now(&nh, &nm, &ns);
                fmt_ymd(today, ty, tm, td);
                fmt_hm(nowhm, nh, nm);
                /* Au chargement, une echeance deja atteinte ne renotifie pas
                 * (catch-up seulement pour une tache en cours de session). */
                if (task_overdue(&t, today, nowhm)) t.reminded = 1;
                else t.reminded = 0;
            }
            if (t.list < 0 || t.list >= TODO_LISTS) t.list = 0;
            if (t.title[0]) tasks[task_n++] = t;
        }
    }
    if (task_n <= 0) {
        todo_seed();
        todo_save();
        serial_write("todo: seeded 4 tasks in ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    serial_write("todo: loaded ");
    serial_write_dec((uint64_t)task_n);
    serial_write(" tasks from ");
    serial_write(path);
    serial_write("\n");
    for (int i = 0; i < task_n; i++) todo_log_task(i);
}

void todowin_open(void)
{
    active = 1;
    active_list = 0;
    selected = -1;
    input_active = 0;
    input_len = 0;
    input[0] = '\0';
    due_edit = 0;
    due_edit_idx = -1;
    key_seq = 0;
    sort_loaded = 0;
    todo_ini_load();
    serial_write("todo: opened\n");
    serial_write(sort_due ? "todo: sort due\n" : "todo: sort none\n");
    todo_load();
}

int todowin_active(void) { return active; }

void todowin_close(void)
{
    if (!active) return;
    input_active = 0;
    active = 0;
    serial_write("todo: closed\n");
}

static int list_count(int li)
{
    int n = 0;
    for (int i = 0; i < task_n; i++) if (tasks[i].list == li) n++;
    return n;
}
static int list_done(int li)
{
    int n = 0;
    for (int i = 0; i < task_n; i++) if (tasks[i].list == li && tasks[i].done) n++;
    return n;
}
static int task_at(int li, int k)
{
    if (!sort_due) {
        int n = 0;
        for (int i = 0; i < task_n; i++) {
            if (tasks[i].list != li) continue;
            if (n == k) return i;
            n++;
        }
        return -1;
    }
    static unsigned char used[TODO_MAX];
    for (int i = 0; i < TODO_MAX; i++) used[i] = 0;
    int found = -1;
    for (int n = 0; n <= k; n++) {
        int best = -1;
        for (int i = 0; i < task_n; i++) {
            if (tasks[i].list != li || used[i]) continue;
            if (best < 0) { best = i; continue; }
        int cr = 0;
        due_cmp_tasks(&tasks[i], &tasks[best], &cr);
        if (cr < 0) best = i;
        }
        if (best < 0) return -1;
        used[best] = 1;
        found = best;
    }
    return found;
}

static void todo_add(const char *title)
{
    if (task_n >= TODO_MAX) { serial_write("todo: list full\n"); return; }
    int n = 0;
    while (title[n] == ' ') n++;
    int len = slen(title + n);
    while (len > 0 && title[n + len - 1] == ' ') len--;
    if (len <= 0) return;
    struct todo_task *t = &tasks[task_n++];
    int c = 0;
    for (; c < len && c < 63; c++) t->title[c] = title[n + c];
    t->title[c] = '\0';
    t->list = active_list;
    t->done = 0;
    int y = 0, m = 0, d = 0;
    today_ymd(&y, &m, &d);
    fmt_ymd(t->due, y, m, d);
    t->time[0] = '\0';
    t->reminded = 1;
    selected = task_n - 1;
    todo_save();
    serial_write("todo: added ");
    serial_write(t->title);
    serial_write(" list=");
    serial_write(list_short[active_list]);
    serial_write(" due=");
    serial_write(t->due);
    serial_write(" tasks=");
    serial_write_dec((uint64_t)task_n);
    serial_write("\n");
}

static void todo_toggle(int i)
{
    if (i < 0 || i >= task_n) return;
    tasks[i].done = !tasks[i].done;
    todo_save();
    serial_write("todo: toggle ");
    serial_write(tasks[i].title);
    serial_write(" done=");
    serial_write_dec((uint64_t)(tasks[i].done ? 1 : 0));
    serial_write("\n");
}

static void todo_due_cycle(int i)
{
    if (i < 0 || i >= task_n) return;
    due_advance(tasks[i].due, 1);
    tasks[i].reminded = tasks[i].done ? 1 : 0;
    todo_save();
    serial_write("todo: due ");
    serial_write(tasks[i].title);
    serial_write(" ");
    serial_write(tasks[i].due);
    if (tasks[i].time[0]) {
        serial_write(" ");
        serial_write(tasks[i].time);
    }
    serial_write("\n");
}

static void todo_sort_toggle(void)
{
    sort_due = !sort_due;
    todo_ini_save();
    selected = -1;
    serial_write(sort_due ? "todo: sort due\n" : "todo: sort none\n");
    int k = 0;
    for (int i = 0; i < 8; i++) {
        int ti = task_at(active_list, i);
        if (ti < 0) break;
        serial_write("todo: order ");
        serial_write_dec((uint64_t)k++);
        serial_write(" due=");
        serial_write(tasks[ti].due);
        serial_write(" title=");
        serial_write(tasks[ti].title);
        serial_write("\n");
    }
}

static void todo_delete(int i)
{
    if (i < 0 || i >= task_n) return;
    char title[64];
    scopy(title, (int)sizeof title, tasks[i].title);
    for (int k = i; k + 1 < task_n; k++) tasks[k] = tasks[k + 1];
    task_n--;
    if (selected >= task_n) selected = task_n - 1;
    if (selected < 0) selected = -1;
    todo_save();
    serial_write("todo: delete ");
    serial_write(title);
    serial_write(" tasks=");
    serial_write_dec((uint64_t)task_n);
    serial_write("\n");
}

static void due_edit_start(int i)
{
    if (i < 0 || i >= task_n) {
        int ti = task_at(active_list, 0);
        if (ti < 0) return;
        i = ti;
    }
    due_edit = 1;
    due_edit_idx = i;
    due_len = 0;
    due_buf[0] = '\0';
    input_active = 0;
    serial_write("todo: due edit " );
    serial_write(tasks[i].title);
    serial_write(" current=");
    serial_write(tasks[i].due);
    if (tasks[i].time[0]) {
        serial_write(" ");
        serial_write(tasks[i].time);
    }
    serial_write("\n");
}

static int valid_date_str(const char *s)
{
    int y = 0, m = 0, d = 0;
    if (!parse_ymd(s, &y, &m, &d)) return 0;
    if (y < 1970 || y > 2100 || m < 1 || m > 12) return 0;
    if (d < 1 || d > month_days(y, m)) return 0;
    return 1;
}

static void due_edit_commit(void)
{
    due_buf[due_len] = '\0';
    if (due_edit_idx < 0 || due_edit_idx >= task_n) { due_edit = 0; return; }
    char ds[12];
    while (due_len > 0 && due_buf[due_len - 1] == ' ') due_buf[--due_len] = '\0';
    int sp = -1;
    for (int i = 0; due_buf[i]; i++) if (due_buf[i] == ' ') { sp = i; break; }
    if (sp >= 0) {
        if (sp != 10 || slen(due_buf + sp + 1) != 5) {
            serial_write("todo: due invalid ");
            serial_write(due_buf);
            serial_write("\n");
            return;
        }
        for (int i = 0; i < 10; i++) ds[i] = due_buf[i];
        ds[10] = '\0';
        int hh = 0, mm = 0;
        if (!parse_hm(due_buf + sp + 1, &hh, &mm)) {
            serial_write("todo: due invalid ");
            serial_write(due_buf);
            serial_write("\n");
            return;
        }
        if (!valid_date_str(ds)) {
            serial_write("todo: due invalid ");
            serial_write(due_buf);
            serial_write("\n");
            return;
        }
        scopy(tasks[due_edit_idx].due, (int)sizeof tasks[due_edit_idx].due, ds);
        scopy(tasks[due_edit_idx].time, (int)sizeof tasks[due_edit_idx].time, due_buf + sp + 1);
    } else {
        if (!valid_date_str(due_buf)) {
            serial_write("todo: due invalid ");
            serial_write(due_buf);
            serial_write("\n");
            return;
        }
        scopy(tasks[due_edit_idx].due, (int)sizeof tasks[due_edit_idx].due, due_buf);
    }
    tasks[due_edit_idx].reminded = tasks[due_edit_idx].done ? 1 : 0;
    todo_save();
    serial_write("todo: due ");
    serial_write(tasks[due_edit_idx].title);
    serial_write(" ");
    serial_write(tasks[due_edit_idx].due);
    if (tasks[due_edit_idx].time[0]) {
        serial_write(" ");
        serial_write(tasks[due_edit_idx].time);
    }
    serial_write("\n");
    due_edit = 0;
    due_edit_idx = -1;
}

int todowin_tick(void)
{
    if (!tasks_loaded || task_n <= 0) return 0;
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    today_ymd(&y, &m, &d);
    rtc_now(&hh, &mm, &ss);
    char today[11], nowhm[6];
    fmt_ymd(today, y, m, d);
    fmt_hm(nowhm, hh, mm);
    int fired = 0;
    for (int i = 0; i < task_n; i++) {
        struct todo_task *t = &tasks[i];
        if (t->done || t->reminded || !t->due[0] || !t->time[0]) continue;
        if (!task_overdue(t, today, nowhm)) continue;
        t->reminded = 1;
        serial_write("todo: reminder ");
        serial_write(t->title);
        serial_write(" ");
        serial_write(t->due);
        serial_write(" ");
        serial_write(t->time);
        serial_write("\n");
        char msg[80]; int n = 0;
        const char *pre = "Echeance ";
        while (*pre && n < 70) msg[n++] = *pre++;
        for (int k = 0; t->time[k] && n < 76; k++) msg[n++] = t->time[k];
        const char *mid = " - ";
        while (*mid && n < 77) msg[n++] = *mid++;
        for (int k = 0; t->title[k] && n < 78; k++) msg[n++] = t->title[k];
        msg[n] = '\0';
        desktop_notify("To Do", msg, -1);
        fired = 1;
    }
    return fired;
}

static void todo_focus_input(void)
{
    if (!input_active) {
        input_active = 1;
        input_len = 0;
        input[0] = '\0';
        serial_write("todo: add focus\n");
    }
}

static void todo_commit_input(void)
{
    input[input_len] = '\0';
    if (input_len > 0)
        todo_add(input);
    input_active = 0;
    input_len = 0;
    input[0] = '\0';
}

/* --- geometry shared by draw and hit tests --- */
static int gh_list_y(int y, int i) { return y + 72 + i * 46; }
static int gh_main_x(int x) { return x + 228; }
static int gh_main_w(int w) { return w - 248; }
static int gh_add_x(int x, int w) { return x + w - 136; }
static int gh_input_x(int x) { return x + 246; }
static int gh_input_w(int w) { return w - 384; }
static int gh_input_y(int y, int h) { return y + h - 68; }
static int gh_task_y(int y, int k) { return y + 82 + k * 58; }

void todowin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, w11_bg());
    int sw = 210;
    gfx_fill(x, y, sw, h, w11_side());
    gfx_fill(x + sw, y, 1, h, w11_border());
    bold(x + 18, y + 16, "To Do", w11_ink());
    int ty = 0, tm = 0, td = 0;
    today_ymd(&ty, &tm, &td);
    char ds[16];
    int o = 0;
    ds[o++] = (char)('0' + td / 10);
    ds[o++] = (char)('0' + td % 10);
    ds[o++] = '/';
    ds[o++] = (char)('0' + tm / 10);
    ds[o++] = (char)('0' + tm % 10);
    ds[o++] = '/';
    dec(ds, &o, ty);
    ds[o] = '\0';
    txt(x + 18, y + 38, ds, w11_muted());
    txt(x + 18, y + 58, "Mes listes", w11_muted());
    for (int i = 0; i < TODO_LISTS; i++) {
        int ly = gh_list_y(y, i);
        if (i == active_list)
            w11_box(x + 8, ly, sw - 16, 40, 6, w11_accent_soft(), w11_border());
        if (i == active_list)
            gfx_round_rect(x + 8, ly + 8, 3, 24, 1, w11_accent());
        gfx_text_ui_bold(x + 24, ly + 13, list_names[i], w11_ink());
        char cb[12];
        int co = 0;
        dec(cb, &co, list_count(i));
        cb[co] = '\0';
        txt(x + sw - 18 - gfx_text_ui_width(cb), ly + 13, cb, w11_muted());
    }
    txt(x + 18, y + h - 24, "N : nouvelle tâche", w11_muted());
    txt(x + 18, y + h - 42, "Espace : cocher", w11_muted());

    int mx = gh_main_x(x), mw = gh_main_w(w);
    gfx_text_ui_big(mx + 18, y + 18, list_names[active_list], w11_ink());
    int done = list_done(active_list), total = list_count(active_list);
    char pb[48];
    int po = 0;
    dec(pb, &po, done);
    const char *p1 = " sur ";
    for (int i = 0; p1[i]; i++) pb[po++] = p1[i];
    dec(pb, &po, total);
    const char *p2 = " tâches terminées";
    for (int i = 0; p2[i]; i++) pb[po++] = p2[i];
    pb[po] = '\0';
    txt(mx + 18, y + 44, pb, w11_muted());
    w11_button(gh_add_x(x, w), y + 18, 112, 32, "+ Ajouter", 0, 1, 1);
    w11_button(gh_add_x(x, w) - 124, y + 18, 116, 32,
               sort_due ? "Tri : échéance" : "Tri : défaut", 0, sort_due, 1);
    w11_separator(mx + 18, y + 66, mw - 36);

    int rx = mx + 18, rw = mw - 36;
    int shown = 0;
    for (int k = 0; k < 8; k++) {
        int ti = task_at(active_list, k);
        if (ti < 0) break;
        int ry = gh_task_y(y, k);
        if (ry + 52 > gh_input_y(y, h) - 10) break;
        struct todo_task *t = &tasks[ti];
        w11_box(rx, ry, rw, 52, 8, ti == selected ? w11_accent_soft() : w11_card(),
                ti == selected ? w11_accent() : w11_border());
        int bx = rx + 14, by = ry + 14;
        if (t->done) {
            gfx_round_rect(bx, by, 22, 22, 5, w11_accent());
            /* coche blanche en escalier */
            gfx_fill(bx + 5, by + 11, 4, 2, w11_white());
            gfx_fill(bx + 8, by + 13, 3, 2, w11_white());
            gfx_fill(bx + 10, by + 10, 3, 3, w11_white());
            gfx_fill(bx + 12, by + 6, 5, 3, w11_white());
        } else {
            w11_box(bx, by, 22, 22, 5, w11_field(), w11_border_strong());
        }
        if (t->done)
            txt(rx + 48, ry + 16, t->title, w11_muted());
        else
            gfx_text_ui_bold(rx + 48, ry + 16, t->title, w11_ink());
        char dl[32];
        due_label(t->due, dl, (int)sizeof dl);
        if (t->time[0]) {
            int l = slen(dl);
            if (l < 26) dl[l++] = ' ';
            for (int k = 0; t->time[k] && l < 30; k++) dl[l++] = t->time[k];
            dl[l] = '\0';
        }
        char today_s[11], nowhm_s[6];
        fmt_ymd(today_s, ty, tm, td);
        int nh = 0, nm = 0, ns = 0;
        rtc_now(&nh, &nm, &ns);
        fmt_hm(nowhm_s, nh, nm);
        int overdue = task_overdue(t, today_s, nowhm_s);
        int dw = gfx_text_ui_width(dl);
        int dbx = rx + rw - 172, dby = ry + 13;
        w11_box(dbx, dby, 128, 26, 6, t->done ? w11_layer() : w11_accent_soft(),
                overdue ? gfx_rgb(0xE8, 0x11, 0x23) : w11_border());
        txt(dbx + (128 - dw) / 2, dby + 6, dl,
            overdue ? gfx_rgb(0xC4, 0x2B, 0x1C) : (t->done ? w11_muted() : w11_accent()));
        w11_button(rx + rw - 34, ry + 12, 26, 28, "x", 0, 0, 1);
        shown++;
    }
    if (shown == 0)
        txt(rx + 8, y + 92, "Aucune tâche dans cette liste. Ajoutez-en une.", w11_muted());
    if (due_edit) {
        int ey = gh_input_y(y, h) - 104;
        if (ey < y + 74) ey = y + 74;
        w11_panel(rx, ey, rw, 56, 8);
        bold(rx + 14, ey + 8, "Échéance (AAAA-MM-JJ HH:MM)", w11_ink());
        w11_box(rx + 14, ey + 26, 168, 24, 5, w11_field(), w11_accent());
        txt(rx + 22, ey + 31, due_buf[0] ? due_buf : "2026-12-31", due_buf[0] ? w11_ink() : w11_muted());
        txt(rx + 194, ey + 31, "Entrée : valider   Échap : annuler", w11_muted());
    }

    /* Champ d'ajout */
    int fx = gh_input_x(x), fy = gh_input_y(y, h), fw = gh_input_w(w);
    if (input_active) w11_focus(fx, fy, fw, 36, 6);
    else w11_box(fx, fy, fw, 36, 6, w11_field(), w11_border());
    gfx_round_rect(fx + 2, fy + 2, fw - 4, 32, 5, input_active ? w11_card() : w11_field());
    if (input_len > 0) {
        txt(fx + 10, fy + 10, input, w11_ink());
        int cw = gfx_text_ui_width(input);
        gfx_fill(fx + 10 + cw + 2, fy + 8, 1, 20, w11_ink());
    } else {
        txt(fx + 10, fy + 10, "Nouvelle tâche... (Entrée pour ajouter)", w11_muted());
    }
    w11_button(fx + fw + 10, fy, 100, 36, "Ajouter", 0, input_active, 1);
    txt(x + w - 330, y + h - 18, "N : ajouter  L : liste  D : échéance  E : date  T : tri  X : supprimer", w11_muted());
}

void todowin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    int sw = 210;
    if (mx >= x && mx < x + sw) {
        for (int i = 0; i < TODO_LISTS; i++) {
            int ly = gh_list_y(y, i);
            if (my >= ly && my < ly + 40) {
                active_list = i;
                selected = -1;
                input_active = 0;
                serial_write("todo: list ");
                serial_write(list_short[i]);
                serial_write("\n");
                return;
            }
        }
        return;
    }
    /* Bouton + Ajouter (en-tête) et tri par echeance */
    int ax = gh_add_x(x, w);
    if (mx >= ax && mx < ax + 112 && my >= y + 18 && my < y + 50) {
        todo_focus_input();
        return;
    }
    if (mx >= ax - 124 && mx < ax - 8 && my >= y + 18 && my < y + 50) {
        todo_sort_toggle();
        return;
    }
    if (due_edit) return;
    /* Champ d'ajout et bouton Ajouter */
    int fx = gh_input_x(x), fy = gh_input_y(y, h), fw = gh_input_w(w);
    if (my >= fy && my < fy + 36) {
        if (mx >= fx && mx < fx + fw) {
            todo_focus_input();
            return;
        }
        if (mx >= fx + fw + 10 && mx < fx + fw + 110) {
            todo_focus_input();
            todo_commit_input();
            return;
        }
    }
    /* Lignes de tâches */
    int rx = gh_main_x(x) + 18, rw = gh_main_w(w) - 36;
    for (int k = 0; k < 8; k++) {
        int ti = task_at(active_list, k);
        if (ti < 0) break;
        int ry = gh_task_y(y, k);
        if (ry + 52 > gh_input_y(y, h) - 10) break;
        if (mx < rx || mx >= rx + rw || my < ry || my >= ry + 52) continue;
        /* Case à cocher */
        if (mx >= rx + 10 && mx < rx + 42 && my >= ry + 10 && my < ry + 42) {
            todo_toggle(ti);
            return;
        }
        /* Pastille d'échéance */
        int dbx = rx + rw - 172;
        if (mx >= dbx && mx < dbx + 128 && my >= ry + 10 && my < ry + 44) {
            todo_due_cycle(ti);
            return;
        }
        /* Bouton supprimer de la ligne */
        if (mx >= rx + rw - 36 && mx < rx + rw - 6 && my >= ry + 10 && my < ry + 44) {
            todo_delete(ti);
            return;
        }
        selected = ti;
        serial_write("todo: select ");
        serial_write(tasks[ti].title);
        serial_write("\n");
        return;
    }
}

void todowin_key(int ch)
{
    if (!active) return;
    if (input_active) {
        if (ch == '\n' || ch == '\r') {
            todo_commit_input();
        } else if (ch == 27) {
            input_active = 0;
            input_len = 0;
            input[0] = '\0';
            serial_write("todo: add cancel\n");
        } else if (ch == 8 || ch == 127) {
            if (input_len > 0) input[--input_len] = '\0';
        } else if (ch >= 32 && ch < 127) {
            if (input_len < (int)sizeof input - 1) {
                input[input_len++] = (char)ch;
                input[input_len] = '\0';
            }
        }
        return;
    }
    if (due_edit) {
        if (ch == '\n' || ch == '\r') {
            due_edit_commit();
        } else if (ch == 27) {
            due_edit = 0;
            due_edit_idx = -1;
            serial_write("todo: due cancel\n");
        } else if (ch == 8 || ch == 127) {
            if (due_len > 0) due_buf[--due_len] = '\0';
        } else if (((ch >= '0' && ch <= '9') || ch == '-' || ch == ' ' || ch == ':') && due_len < 16) {
            due_buf[due_len++] = (char)ch;
            due_buf[due_len] = '\0';
        }
        return;
    }
    if (key_seq == 1) {
        if (ch == '[') { key_seq = 2; key_num = 0; return; }
        key_seq = 0;
    } else if (key_seq == 2) {
        if (ch >= '0' && ch <= '9') { key_seq = 3; key_num = ch - '0'; return; }
        key_seq = 0;
    } else if (key_seq == 3) {
        if (ch >= '0' && ch <= '9') { key_num = key_num * 10 + (ch - '0'); return; }
        key_seq = 0;
        if (ch == '~' && key_num == 3) {
            int ti = selected;
            if (ti < 0 || ti >= task_n || tasks[ti].list != active_list) ti = task_at(active_list, 0);
            if (ti >= 0) todo_delete(ti);
            return;
        }
    }
    if (ch == 27) { key_seq = 1; return; }
    if (ch == 'x' || ch == 'X') {
        int ti = selected;
        if (ti < 0 || ti >= task_n || tasks[ti].list != active_list) ti = task_at(active_list, 0);
        if (ti >= 0) todo_delete(ti);
    } else if (ch == 'e' || ch == 'E') {
        due_edit_start(selected);
    } else if (ch == 't' || ch == 'T') {
        todo_sort_toggle();
    } else if (ch == 'n' || ch == 'N') {
        todo_focus_input();
    } else if (ch == 'l' || ch == 'L') {
        active_list = (active_list + 1) % TODO_LISTS;
        selected = -1;
        serial_write("todo: list ");
        serial_write(list_short[active_list]);
        serial_write("\n");
    } else if (ch >= '1' && ch <= '3') {
        int li = ch - '1';
        active_list = li;
        selected = -1;
        serial_write("todo: list ");
        serial_write(list_short[li]);
        serial_write("\n");
    } else if (ch == ' ') {
        if (selected >= 0 && selected < task_n && tasks[selected].list == active_list)
            todo_toggle(selected);
        else {
            int ti = task_at(active_list, 0);
            if (ti >= 0) { selected = ti; todo_toggle(ti); }
        }
    } else if (ch == 'd' || ch == 'D') {
        int ti = selected;
        if (ti < 0 || ti >= task_n || tasks[ti].list != active_list)
            ti = task_at(active_list, 0);
        if (ti >= 0) todo_due_cycle(ti);
    }
}
