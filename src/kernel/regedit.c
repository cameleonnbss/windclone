/* WindClone — Éditeur de registre.
 * Real window over the system configuration store /settings.ini: a tree of
 * keys on the left, values on the right, keyboard editing, key/value add and
 * delete, and a path box. Every change is written to /settings.ini through
 * state_save and applied with settings_load(). */
#include <stdint.h>
#include "regedit.h"
#include "settings.h"
#include "gfx.h"
#include "state.h"
#include "serial.h"
#include "string.h"

#define RG_MAXSEC 16
#define RG_MAXVAL 24
#define RG_W 780
#define RG_H 520
#define RG_TREE 220

struct rg_val { char key[32]; char val[64]; };
struct rg_sec { char name[32]; int n; struct rg_val vals[RG_MAXVAL]; };

static int active = 0;
static struct rg_sec secs[RG_MAXSEC];
static int nsec = 0;
static int sel_sec = 0, sel_val = 0;
static int mode = 0; /* 0 normal, 1 edit value, 2 path input */
static char edit_buf[96];
static int edit_len = 0;
static char path_buf[96];
static int path_len = 0;
static char raw[4096];
static char wbuf[4096];

static void cpyn(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void catn(char *d, int *n, int cap, const char *s)
{
    for (int i = 0; s && s[i] && *n < cap - 1; i++) d[(*n)++] = s[i];
    d[*n] = '\0';
}
static int ceq(const char *a, const char *b)
{
    int i = 0;
    for (;; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}
static int find_sec(const char *name)
{
    for (int i = 0; i < nsec; i++) if (ceq(secs[i].name, name)) return i;
    return -1;
}
static int find_val(int si, const char *key)
{
    if (si < 0 || si >= nsec) return -1;
    for (int i = 0; i < secs[si].n; i++) if (ceq(secs[si].vals[i].key, key)) return i;
    return -1;
}
static void log_path(const char *what, int si, int vi)
{
    serial_write("regedit: ");
    serial_write(what);
    serial_write(" ");
    if (si >= 0 && si < nsec) {
        serial_write(secs[si].name);
        if (vi >= 0 && vi < secs[si].n) {
            serial_write("\\");
            serial_write(secs[si].vals[vi].key);
        }
    }
    serial_write("\n");
}
static void load_reg(void)
{
    nsec = 0;
    int got = state_load("/settings.ini", raw, (int)sizeof raw);
    if (got <= 0) {
        settings_sync_file();
        got = state_load("/settings.ini", raw, (int)sizeof raw);
    }
    if (got <= 0) return;
    if (got >= (int)sizeof raw) got = (int)sizeof raw - 1;
    raw[got] = '\0';
    int p = 0, cur = -1;
    while (raw[p]) {
        while (raw[p] == '\n' || raw[p] == '\r') p++;
        int e = p;
        while (raw[e] && raw[e] != '\n' && raw[e] != '\r') e++;
        if (e == p) break;
        char line[160];
        int l = e - p; if (l < 0) l = 0; if (l > 159) l = 159;
        for (int i = 0; i < l; i++) line[i] = raw[p + i];
        line[l] = '\0';
        if (line[0] == '[') {
            char nm[32]; int k = 0;
            for (int i = 1; i < l && line[i] != ']' && k < 31; i++) nm[k++] = line[i];
            nm[k] = '\0';
            if (k > 0 && nsec < RG_MAXSEC) {
                cpyn(secs[nsec].name, 32, nm);
                secs[nsec].n = 0;
                nsec++;
                cur = nsec - 1;
            }
        } else if (cur >= 0) {
            int eq = -1;
            for (int i = 0; i < l; i++) if (line[i] == '=') { eq = i; break; }
            if (eq > 0 && secs[cur].n < RG_MAXVAL) {
                struct rg_val *v = &secs[cur].vals[secs[cur].n];
                int k = 0;
                for (int i = 0; i < eq && k < 31; i++) v->key[k++] = line[i];
                v->key[k] = '\0';
                k = 0;
                for (int i = eq + 1; i < l && k < 63; i++) v->val[k++] = line[i];
                v->val[k] = '\0';
                secs[cur].n++;
            }
        }
        p = e;
        if (raw[p] == '\r') p++;
        if (raw[p] == '\n') p++;
    }
}
static void write_reg(void)
{
    int n = 0;
    for (int s = 0; s < nsec; s++) {
        catn(wbuf, &n, (int)sizeof wbuf, "[");
        catn(wbuf, &n, (int)sizeof wbuf, secs[s].name);
        catn(wbuf, &n, (int)sizeof wbuf, "]\n");
        for (int v = 0; v < secs[s].n; v++) {
            catn(wbuf, &n, (int)sizeof wbuf, secs[s].vals[v].key);
            catn(wbuf, &n, (int)sizeof wbuf, "=");
            catn(wbuf, &n, (int)sizeof wbuf, secs[s].vals[v].val);
            catn(wbuf, &n, (int)sizeof wbuf, "\n");
        }
    }
    int r = state_save("/settings.ini", wbuf, n);
    settings_load();
    serial_write("regedit: saved ");
    serial_write_dec((uint64_t)n);
    serial_write(r == 0 ? " bytes applied\n" : " failed\n");
}
static void clamp_sel(void)
{
    if (nsec <= 0) { nsec = 0; sel_sec = 0; sel_val = 0; return; }
    if (sel_sec >= nsec) sel_sec = nsec - 1;
    if (sel_sec < 0) sel_sec = 0;
    if (secs[sel_sec].n <= 0) { sel_val = 0; return; }
    if (sel_val >= secs[sel_sec].n) sel_val = secs[sel_sec].n - 1;
    if (sel_val < 0) sel_val = 0;
}
static void begin_edit(void)
{
    if (nsec <= 0 || secs[sel_sec].n <= 0) return;
    cpyn(edit_buf, (int)sizeof edit_buf, secs[sel_sec].vals[sel_val].val);
    edit_len = (int)strlen(edit_buf);
    mode = 1;
    log_path("editing", sel_sec, sel_val);
}
static void commit_edit(void)
{
    if (nsec > 0 && secs[sel_sec].n > 0) {
        cpyn(secs[sel_sec].vals[sel_val].val, 64, edit_buf);
        log_path("set", sel_sec, sel_val);
        serial_write("regedit: value=");
        serial_write(edit_buf);
        serial_write("\n");
        write_reg();
    }
    mode = 0;
}
static void add_value(void)
{
    if (nsec <= 0) return;
    if (secs[sel_sec].n >= RG_MAXVAL) { serial_write("regedit: value limit\n"); return; }
    char key[32];
    cpyn(key, 32, "nouvelle");
    for (int n = 2; find_val(sel_sec, key) >= 0 && n < 99; n++) {
        key[0] = 'n'; key[1] = 'o'; key[2] = 'u'; key[3] = 'v'; key[4] = 'e'; key[5] = 'l'; key[6] = 'l'; key[7] = 'e';
        key[8] = (char)('0' + n / 10); key[9] = (char)('0' + n % 10); key[10] = '\0';
    }
    int vi = secs[sel_sec].n;
    cpyn(secs[sel_sec].vals[vi].key, 32, key);
    secs[sel_sec].vals[vi].val[0] = '\0';
    secs[sel_sec].n++;
    sel_val = vi;
    log_path("added value", sel_sec, sel_val);
    write_reg();
    begin_edit();
}
static void del_value(void)
{
    if (nsec <= 0 || secs[sel_sec].n <= 0) return;
    log_path("deleted value", sel_sec, sel_val);
    for (int i = sel_val; i < secs[sel_sec].n - 1; i++) secs[sel_sec].vals[i] = secs[sel_sec].vals[i + 1];
    secs[sel_sec].n--;
    clamp_sel();
    write_reg();
}
static void add_key(void)
{
    if (nsec >= RG_MAXSEC) { serial_write("regedit: key limit\n"); return; }
    char nm[32];
    cpyn(nm, 32, "CLE");
    for (int n = 1; find_sec(nm) >= 0 && n < 99; n++) {
        nm[0] = 'C'; nm[1] = 'L'; nm[2] = 'E';
        nm[3] = (char)('0' + n / 10); nm[4] = (char)('0' + n % 10); nm[5] = '\0';
    }
    cpyn(secs[nsec].name, 32, nm);
    secs[nsec].n = 0;
    sel_sec = nsec;
    sel_val = 0;
    nsec++;
    log_path("added key", sel_sec, -1);
    write_reg();
}
static void del_key(void)
{
    if (nsec <= 0) return;
    log_path("deleted key", sel_sec, -1);
    for (int i = sel_sec; i < nsec - 1; i++) secs[i] = secs[i + 1];
    nsec--;
    clamp_sel();
    write_reg();
}
static void begin_path(void)
{
    mode = 2;
    path_len = 0;
    path_buf[0] = '\0';
    serial_write("regedit: path edit\n");
}
static void commit_path(void)
{
    char secname[32], valname[32];
    secname[0] = '\0'; valname[0] = '\0';
    int part = 0, k = 0;
    for (int i = 0; path_buf[i]; i++) {
        char c = path_buf[i];
        if (c == '\\' || c == '/') { if (part == 0) { secname[k] = '\0'; part = 1; k = 0; } continue; }
        if (part == 0) { if (k < 31) secname[k++] = c; }
        else { if (k < 31) valname[k++] = c; }
    }
    if (part == 0) { secname[k] = '\0'; valname[0] = '\0'; }
    else valname[k] = '\0';
    if (ceq(secname, "ORDINATEUR")) {
        /* root alone: keep current key, jump home */
        sel_sec = 0; sel_val = 0;
        clamp_sel();
        serial_write("regedit: jumped ORDINATEUR\n");
        mode = 0;
        return;
    }
    int si = find_sec(secname);
    if (si < 0) {
        serial_write("regedit: jump failed ");
        serial_write(path_buf);
        serial_write("\n");
        mode = 0;
        return;
    }
    sel_sec = si;
    sel_val = 0;
    if (valname[0]) {
        int vi = find_val(si, valname);
        if (vi >= 0) sel_val = vi;
    }
    clamp_sel();
    serial_write("regedit: jumped ");
    serial_write(secs[sel_sec].name);
    if (valname[0] && find_val(si, valname) >= 0) {
        serial_write("\\");
        serial_write(secs[sel_sec].vals[sel_val].key);
    }
    serial_write("\n");
    mode = 0;
}

void regedit_open(void)
{
    active = 1;
    load_reg();
    sel_sec = 0; sel_val = 0; mode = 0;
    serial_write("regedit: opened ");
    serial_write_dec((uint64_t)nsec);
    serial_write(" keys\n");
    if (nsec > 0) log_path("key", sel_sec, -1);
}
int regedit_active(void) { return active; }
void regedit_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("regedit: closed\n");
}
void regedit_key(int ch)
{
    if (!active) return;
    if (mode == 1 || mode == 2) {
        if (ch == 27) { mode = 0; return; }
        if (ch == '\n') {
            if (mode == 1) commit_edit(); else commit_path();
            return;
        }
        if (ch == '\b' || ch == 127) {
            char *b = (mode == 1) ? edit_buf : path_buf;
            int *l = (mode == 1) ? &edit_len : &path_len;
            if (*l > 0) { (*l)--; b[*l] = '\0'; }
            return;
        }
        if (ch >= 32 && ch < 127) {
            char *b = (mode == 1) ? edit_buf : path_buf;
            int *l = (mode == 1) ? &edit_len : &path_len;
            int cap = (mode == 1) ? 96 : 96;
            if (*l < cap - 1) { b[(*l)++] = (char)ch; b[*l] = '\0'; }
        }
        return;
    }
    if (ch == 'q' || ch == 'Q' || ch == 27) { regedit_close(); return; }
    if (ch == 'j' || ch == 'J') { sel_val++; clamp_sel(); log_path("key", sel_sec, sel_val); return; }
    if (ch == 'k' || ch == 'K') { sel_val--; clamp_sel(); log_path("key", sel_sec, sel_val); return; }
    if (ch == 'l' || ch == 'L') { sel_sec++; clamp_sel(); log_path("key", sel_sec, -1); return; }
    if (ch == 'h' || ch == 'H') { sel_sec--; clamp_sel(); log_path("key", sel_sec, -1); return; }
    if (ch == '\n' || ch == 'e' || ch == 'E') { begin_edit(); return; }
    if (ch == 'n' || ch == 'N' || ch == 'a' || ch == 'A') { add_value(); return; }
    if (ch == 'd' || ch == 'D') { del_value(); return; }
    if (ch == 'c' || ch == 'C') { add_key(); return; }
    if (ch == 'x' || ch == 'X') { del_key(); return; }
    if (ch == '/' || ch == 'g' || ch == 'G') { begin_path(); return; }
}
void regedit_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    if (my < y + 36) { begin_path(); return; }
    if (mx < x + RG_TREE) {
        if (my >= y + 62) {
            int idx = (my - (y + 62)) / 26;
            if (idx >= 0 && idx < nsec) { sel_sec = idx; sel_val = 0; clamp_sel(); log_path("key", sel_sec, -1); }
        }
        return;
    }
    if (my >= y + 62 && my < y + h - 46) {
        int idx = (my - (y + 62)) / 26;
        if (nsec > 0 && idx >= 0 && idx < secs[sel_sec].n) {
            sel_val = idx; log_path("key", sel_sec, sel_val);
        }
    }
}
static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }

void regedit_draw(int x, int y, int w, int h)
{
    if (!active) return;
    (void)w;
    gfx_fill(x, y, w, h, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_fill(x, y, w, 36, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x + RG_TREE - 1, y + 36, 1, h - 36, gfx_rgb(0xDD, 0xDD, 0xDD));
    text(x + 12, y + 11, "Chemin :", gfx_rgb(0x33, 0x33, 0x33));
    if (mode == 2) {
        text(x + 90, y + 11, path_buf, gfx_rgb(0x00, 0x67, 0xC0));
        gfx_fill(x + 90 + gfx_text_ui_width(path_buf), y + 10, 2, 14, gfx_rgb(0x00, 0x67, 0xC0));
    } else {
        char pth[80]; cpyn(pth, sizeof pth, "ORDINATEUR");
        if (nsec > 0) {
            catn(pth, (int[]){ (int)strlen(pth) }, (int)sizeof pth, "\\");
            cpyn(pth + strlen(pth), (int)sizeof pth - (int)strlen(pth), secs[sel_sec].name);
        }
        text(x + 90, y + 11, pth, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    text(x + 12, y + 44, "ORDINATEUR", gfx_rgb(0x1A, 0x1A, 0x1A));
    for (int i = 0; i < nsec; i++) {
        int ry = y + 62 + i * 26;
        if (i == sel_sec) gfx_fill(x + 6, ry, RG_TREE - 12, 24, gfx_rgb(0xDC, 0xE9, 0xF8));
        text(x + 28, ry + 6, secs[i].name, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    int rx = x + RG_TREE + 12;
    if (nsec > 0) {
        text(rx, y + 46, secs[sel_sec].name, gfx_rgb(0x00, 0x67, 0xC0));
        for (int i = 0; i < secs[sel_sec].n; i++) {
            int ry = y + 62 + i * 26;
            if (i == sel_val) gfx_fill(x + RG_TREE + 6, ry, w - RG_TREE - 12, 24, gfx_rgb(0xDC, 0xE9, 0xF8));
            char line[160]; int n = 0;
            catn(line, &n, sizeof line, secs[sel_sec].vals[i].key);
            catn(line, &n, sizeof line, " = ");
            if (i == sel_val && mode == 1) text(rx, ry + 6, line, gfx_rgb(0x1A, 0x1A, 0x1A));
            else {
                catn(line, &n, sizeof line, secs[sel_sec].vals[i].val);
                text(rx, ry + 6, line, gfx_rgb(0x1A, 0x1A, 0x1A));
            }
        }
        if (mode == 1) {
            int k = 0; char buf[110];
            for (int i = 0; secs[sel_sec].vals[sel_val].key[i] && k < 100; i++) buf[k++] = secs[sel_sec].vals[sel_val].key[i];
            buf[k++] = ' '; buf[k++] = '='; buf[k++] = ' ';
            for (int i = 0; edit_buf[i] && k < 108; i++) buf[k++] = edit_buf[i];
            buf[k] = '\0';
            gfx_fill(rx - 4, y + 62 + sel_val * 26, w - RG_TREE - 4, 24, gfx_rgb(0xFF, 0xFF, 0xFF));
            text(rx, y + 62 + sel_val * 26 + 6, buf, gfx_rgb(0x00, 0x00, 0x00));
            gfx_fill(rx + gfx_text_ui_width(buf), y + 66 + sel_val * 26, 2, 14, gfx_rgb(0x00, 0x67, 0xC0));
        }
    } else {
        text(rx, y + 46, "Aucune cle", gfx_rgb(0x66, 0x66, 0x66));
    }
    text(x + 12, y + h - 28, "J/K valeur  H/L cle  Entree editer  N nouvelle valeur  D suppr  C nouvelle cle  X suppr cle  / chemin  Q fermer",
         gfx_rgb(0x66, 0x66, 0x66));
}
