/* WindClone — Bloc-notes: a graphical notepad window. */
#include <stdint.h>
#include <stddef.h>
#include "notewin.h"
#include "notewin_layout.h"
#include "desktop.h"
#include "i18n.h"
#include "kmalloc.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "disk.h"
#include "fat.h"
#include "timer.h"
#include "state.h"
#include "rtc.h"
#include "pdfout.h"
#include "printpreview.h"
#include "rust_text.h"
#include "mouse.h"
#include "win11.h"

#define N_BG     w11_bg()
#define N_BAR    w11_layer()
#define N_BTN    w11_control()
#define N_FIELD  w11_field()
#define N_INK    w11_ink()
#define N_MUTED  w11_muted()
#define N_EDGE   w11_border()
#define N_DIALOG w11_card()
#define N_SEL    w11_accent_soft()
#define N_TAB    (w11_is_dark() ? gfx_rgb(0x26, 0x26, 0x26) : gfx_rgb(0xEC, 0xEC, 0xEC))

#define BUF_MAX 4096
#define DOC_MAX (4*1024*1024)
#define LINE_MAX 256

static int active = 0;
static char *buf = NULL;
static int buf_cap = 0;
static int buf_len = 0;
static int caret = 0;
static int scroll = 0;
static int dirty = 0;
static int close_dirty = 0;
static char filename[128];
static int has_file = 0;
static int wrap = 1;
static int vstart[512];
static int vlen[512];
static int vcount = 0;
static int vcols = 40;
static unsigned caret_show_until = 0;
static int find_match = -1;
static int esc_state = 0;
static int esc_p1 = 0, esc_p2 = 0, esc_semi = 0;
static uint64_t esc_tick = 0;
static int sel_anchor = -1;

static int page_lines = 18;

/* Typeface and zoom for the document. The chosen typeface is stored in the
 * session file so it survives a reboot like the tabs do. */
static int font_sel = 0;   /* 0 Selawik, 1 Grande, 2 Gras */
static int font_menu = 0;
static int format_menu = 0;
static int status_logged = 0;
static uint64_t note_auto_last = 0;
static int status_last_line = -1, status_last_col = -1;
static int status_last_lines = -1, status_last_words = -1, status_last_chars = -1;
static int zoom_pct = 100;
static const int zoom_levels[6] = { 75, 100, 125, 150, 175, 200 };
static int zoom_idx = 1;
static const char *const font_names[3] = { "Selawik", "Grande", "Gras" };
static int printer_sel = 0;
static const char *const printer_names[3] = {
    "Imprimante PDF WindClone", "Microsoft Print to PDF", "Imprimante Bureau"
};
static int print_preview = 0;
static int preview_page = 0;
static int preview_pages = 1;

static int n_line_h(void)
{
    return wc_note_line_height(font_sel, zoom_pct);
}

static int n_text_w(const char *s)
{
    if (font_sel == 1) return gfx_text_ui_big_scaled_width(s, zoom_pct);
    if (font_sel == 2) return gfx_text_ui_bold_scaled_width(s, zoom_pct);
    return gfx_text_ui_scaled_width(s, zoom_pct);
}

static int n_char_w(char c)
{
    char s[2];
    s[0] = c;
    s[1] = '\0';
    return n_text_w(s);
}

static void n_draw_text(int x, int y, const char *s, uint32_t rgb)
{
    if (font_sel == 1) gfx_text_ui_big_scaled(x, y, s, rgb, zoom_pct);
    else if (font_sel == 2) gfx_text_ui_bold_scaled(x, y, s, rgb, zoom_pct);
    else gfx_text_ui_scaled(x, y, s, rgb, zoom_pct);
}

static void note_status_caret(int *line, int *col)
{
    int l = 1, c = 1;
    for (int i = 0; i < caret && i < buf_len; i++) {
        if (buf[i] == '\n') { l++; c = 1; }
        else if (buf[i] != '\r') c++;
    }
    if (line) *line = l;
    if (col) *col = c;
}

static void note_stats(int *lines, int *words, int *chars)
{
    int l = 1, w = 0, c = 0, inw = 0;
    for (int i = 0; i < buf_len; i++) {
        char ch = buf[i];
        if (ch == '\r') continue;
        c++;
        if (ch == '\n') { l++; inw = 0; }
        else if (ch == ' ' || ch == '\t') { inw = 0; }
        else if (!inw) { w++; inw = 1; }
    }
    if (lines) *lines = l;
    if (words) *words = w;
    if (chars) *chars = c;
}

static int sb_put(char *b, int n, const char *s, int cap)
{
    while (*s && n < cap - 1) b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int sb_num(char *b, int n, int v, int cap)
{
    char t[12]; int k = 0;
    if (v < 0) v = 0;
    if (v == 0) t[k++] = '0';
    while (v > 0 && k < 12) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && n < cap - 1) b[n++] = t[--k];
    b[n] = '\0';
    return n;
}

/* Multi-document tabs: the active document lives in the globals above and is
 * snapshotted into tabs[curtab] whenever the user switches, opens or closes a
 * tab. Four tabs keep the static footprint small (4 x 4 KiB). */
#define NTABS 8
struct ntab {
    char *buf;
    int buf_cap;
    int buf_len, caret, scroll, dirty, has_file, sel_anchor, find_match;
    int enc;
    char filename[128];
};
static struct ntab tabs[NTABS];
static int ntab = 1;
static int curtab = 0;
static int tab_close_pending = 0;
static int close_focus = 0;     /* bouton du dialogue de fermeture : 0 Enregistrer, 1 Ne pas enregistrer, 2 Annuler */
static int drop_pending = 0;
static char drop_path[128];

/* dialogs */
enum { DLG_NONE, DLG_OPEN, DLG_SAVEAS, DLG_CLOSE, DLG_FIND, DLG_REPLACE, DLG_GOTO };
static int dlg = DLG_NONE;
static char dlg_path[128];
static int dlg_len = 0;
static char dlg_dir[128];
static char dlg_entry_name[16][64];
static char dlg_entry_full[16][128];
static int dlg_entry_dir[16];
static int dlg_count = 0;
static int dlg_sel = 0;
static int dlg_overwrite = 0;
static char dlg_overwrite_target[128];
/* File dialog extras: a folder tree on the left of the list, an editable
 * address bar at the top and type filters above the file list. */
#define NOTE_FILTER_N 4
static const char *const note_filter_label[NOTE_FILTER_N] = {
    "Tous", "Texte (.txt)", "Markdown (.md)", "Donnees"
};
static int note_filter = 0;
static int dlg_place = 0; /* 0 listing, 1 Ce PC, 2 Voisinage réseau */
#define NOTE_TREE_MAX 14
static char note_tree_name[NOTE_TREE_MAX][40];
static char note_tree_full[NOTE_TREE_MAX][128];
static int note_tree_count = 0;
/* 0 UTF-8, 1 ANSI, 2 UTF-8 avec BOM, 3 UTF-16 LE */

static int save_ansi = 0;
static int save_crlf = 1;
static int doc_enc = 0;
static const char *note_enc_name(int e) {
    return e == 1 ? "ANSI" : e == 2 ? "UTF-8 BOM" : e == 3 ? "UTF-16 LE" : "UTF-8";
}
static char saved_msg[32];
static uint64_t saved_msg_until = 0;
static char find_text[64];
static int find_len = 0;
static char repl_text[64];
static int repl_len = 0;
static int find_focus = 0; /* 0=find,1=replace */
static int find_match_case = 0;
static int find_whole_word = 0;
static int repl_count = 0;
static char goto_buf[12];
static int goto_len = 0;

#define UNDO_MAX 200
typedef enum { OP_INS, OP_DEL } op_type;
typedef struct { op_type type; int pos; int len; char *text; uint64_t time; } undo_op;
static undo_op undo_ops[UNDO_MAX];
static int undo_count = 0;
static undo_op redo_ops[UNDO_MAX];
static int redo_count = 0;

#define NOTE_STATE "/notewin.session"
static void tab_save(void);
static void tab_load(int idx);
static char note_sbuf[40000];
static int note_sp;
static void ns_put(const char *t){ while(t && *t && note_sp < (int)sizeof note_sbuf - 1) note_sbuf[note_sp++] = *t++; }
static void ns_num(const char *label, int v){
    ns_put(label);
    char tmp[16]; int ti = 0;
    if (v == 0) tmp[ti++] = '0';
    while (v > 0 && ti < 15) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && note_sp < (int)sizeof note_sbuf - 1) note_sbuf[note_sp++] = tmp[--ti];
    ns_put("\n");
}
static void note_state_save(void){
    tab_save();
    note_sp = 0;
    ns_num("tabs=", ntab);
    ns_num("cur=", curtab);
    ns_num("font=", font_sel);
    for (int i = 0; i < ntab; i++) {
        struct ntab *t = &tabs[i];
        char lab[16];
        const char *keys[6] = { "dirty=", "hasfile=", "caret=", "scroll=", "len=", "enc=" };
        int vals[6] = { t->dirty, t->has_file, t->caret, t->scroll, t->buf_len, t->enc };
        for (int k = 0; k < 6; k++) {
            lab[0] = (char)('0' + i); lab[1] = '\0';
            int x = 0; char buf[16];
            while (lab[x]) { buf[x] = lab[x]; x++; }
            const char *kk = keys[k];
            for (int q = 0; kk[q]; q++) buf[x++] = kk[q];
            buf[x] = '\0';
            ns_num(buf, vals[k]);
        }
        char fl[16]; fl[0] = (char)('0' + i); fl[1] = '\0';
        int x = 0; char fb[32]; while (fl[x]) { fb[x] = fl[x]; x++; }
        const char *fk = "file="; for (int q = 0; fk[q]; q++) fb[x++] = fk[q]; fb[x] = '\0';
        ns_put(fb); ns_put(t->filename); ns_put("\n");
        char bl[16]; bl[0] = (char)('0' + i); bl[1] = '\0';
        x = 0; char bb[24]; while (bl[x]) { bb[x] = bl[x]; x++; }
        const char *bk = "buf="; for (int q = 0; bk[q]; q++) bb[x++] = bk[q]; bb[x] = '\0';
        ns_num(bb, t->buf_len);
        for (int q = 0; q < t->buf_len && note_sp < (int)sizeof note_sbuf - 1; q++) note_sbuf[note_sp++] = t->buf[q];
        ns_put("\n");
    }
    if (state_save(NOTE_STATE, note_sbuf, note_sp) == 0) {
        serial_write("notewin: session saved ");
        serial_write_dec((uint64_t)ntab);
        serial_write(" tabs\n");
    }
}
/* Enregistrement automatique : toutes les 2 s, tant qu'un onglet a des
 * modifications non enregistrees, l'etat complet (onglets, textes, curseur,
 * chemin) est reecrit dans /notewin.session via state_save(), qui ecrit un
 * fichier temporaire, le renomme et synchronise le disque de donnees. Un
 * arret brutal (coupure, reset) ne perd donc que les 2 dernieres secondes. */
static void note_autosave_tick(void){
    if(!active) return;
    uint64_t now = timer_ticks();
    if(now - note_auto_last < 200) return;
    note_auto_last = now;
    int any_dirty = dirty ? 1 : 0;
    for(int i=0;i<ntab;i++) if(tabs[i].dirty) any_dirty = 1;
    if(!any_dirty) return;
    note_state_save();
    int total = 0;
    for(int i=0;i<ntab;i++) total += tabs[i].buf_len;
    serial_write("notewin: autosave saved bytes=");
    serial_write_dec((uint64_t)total);
    serial_write(" tabs=");
    serial_write_dec((uint64_t)ntab);
    serial_write("\n");
}

static int ns_read_int(const char *line, const char *key, int *out){
    int k = 0; while (key[k]) k++;
    if (strncmp(line, key, k) != 0) return 0;
    int v = 0, neg = 0; const char *p = line + k;
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    *out = neg ? -v : v;
    return 1;
}
static int note_state_load(void){
    static char rbuf[40000];
    int n = state_load(NOTE_STATE, rbuf, (int)sizeof rbuf);
    if (n <= 0) return 0;
    int p = 0, loaded = 0;
    int saved_cur = 0;
    int loaded_font = 0;
    ntab = 1; curtab = 0;
    for (int i = 0; i < NTABS; i++) { if (tabs[i].buf) kfree(tabs[i].buf); tabs[i].buf = NULL; tabs[i].buf_cap = 0; tabs[i].buf_len = 0; tabs[i].caret = tabs[i].scroll = 0; tabs[i].dirty = tabs[i].has_file = 0; tabs[i].sel_anchor = tabs[i].find_match = -1; tabs[i].filename[0] = '\0'; }
    while (p < n) {
        int e = p; while (e < n && rbuf[e] != '\n') e++;
        char line[160]; int len = e - p; if (len > (int)sizeof line - 1) len = (int)sizeof line - 1;
        for (int i = 0; i < len; i++) line[i] = rbuf[p + i];
        line[len] = '\0';
        int v = 0;
        if (ns_read_int(line, "tabs=", &v)) { if (v < 1) v = 1; if (v > NTABS) v = NTABS; ntab = v; }
        else if (ns_read_int(line, "cur=", &v)) { saved_cur = v; }
        else if (ns_read_int(line, "font=", &v)) { if (v < 0 || v > 2) v = 0; font_sel = v; loaded_font = 1; }
        else if (line[0] >= '0' && line[0] <= '7' && line[1] == 'b' && line[2] == 'u' && line[3] == 'f' && line[4] == '=') {
            int ti = line[0] - '0';
            const char *num = line + 5;
            int blen = 0; while (*num >= '0' && *num <= '9') { blen = blen * 10 + (*num - '0'); num++; }
            if (blen > DOC_MAX) blen = DOC_MAX;
            if (!tabs[ti].buf || tabs[ti].buf_cap < blen + 1) {
                if (tabs[ti].buf) kfree(tabs[ti].buf);
                tabs[ti].buf_cap = blen + 1 > 4096 ? blen + 1 : 4096;
                tabs[ti].buf = kmalloc(tabs[ti].buf_cap);
                if (!tabs[ti].buf) { tabs[ti].buf_cap = 0; blen = 0; }
            }
            p = e + 1;
            for (int q = 0; q < blen && p < n; q++) tabs[ti].buf[q] = rbuf[p++];
            tabs[ti].buf[blen] = '\0'; tabs[ti].buf_len = blen;
            if (p < n && rbuf[p] == '\n') p++;
            loaded = 1;
            continue;
        } else if (line[0] >= '0' && line[0] <= '7') {
            int ti = line[0] - '0';
            if (ns_read_int(line + 1, "dirty=", &v)) tabs[ti].dirty = v;
            else if (ns_read_int(line + 1, "hasfile=", &v)) tabs[ti].has_file = v;
            else if (ns_read_int(line + 1, "caret=", &v)) { tabs[ti].caret = v; }
            else if (ns_read_int(line + 1, "scroll=", &v)) tabs[ti].scroll = v;
            else if (ns_read_int(line + 1, "enc=", &v)) { if (v < 0 || v > 3) v = 0; tabs[ti].enc = v; }
            else if (strncmp(line + 1, "file=", 5) == 0) {
                const char *f = line + 6; int q = 0;
                while (f[q] && q < 127) { tabs[ti].filename[q] = f[q]; q++; }
                tabs[ti].filename[q] = '\0';
            }
        }
        p = e + 1;
    }
    if (!loaded) return 0;
    if (saved_cur < 0 || saved_cur >= ntab) saved_cur = 0;
    curtab = saved_cur;
    tab_load(curtab);
    serial_write("notewin: session restored ");
    serial_write_dec((uint64_t)ntab);
    serial_write(" tabs ");
    serial_write_dec((uint64_t)buf_len);
    serial_write(" bytes\n");
    serial_write("notewin: session restored active tab ");
    serial_write_dec((uint64_t)(curtab + 1));
    serial_write("\n");
    if (loaded_font) {
        serial_write("notewin: font restored ");
        serial_write_dec((uint64_t)font_sel);
        serial_write("\n");
    }
    int rec_dirty = 0, rec_bytes = 0;
    for (int i = 0; i < ntab; i++) { if (tabs[i].dirty) rec_dirty = 1; rec_bytes += tabs[i].buf_len; }
    serial_write("notewin: autosave recovered dirty=");
    serial_write_dec((uint64_t)rec_dirty);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)rec_bytes);
    serial_write("\n");
    note_auto_last = timer_ticks();
    return 1;
}

static void undo_reset(void);

static int buf_ensure(int need){
    if (need < 1) need = 1;
    if (need <= buf_cap) return 1;
    if (need > DOC_MAX) return 0;
    int newcap = buf_cap ? buf_cap : 4096;
    while (newcap < need) {
        if (newcap > DOC_MAX / 2) { newcap = DOC_MAX; break; }
        newcap *= 2;
    }
    if (newcap > DOC_MAX) newcap = DOC_MAX;
    if (newcap < need) return 0;
    char *nb = kmalloc(newcap);
    if (!nb) return 0;
    if (buf) {
        for (int i = 0; i <= buf_len && i < newcap; i++) nb[i] = buf[i];
        if (buf_len >= newcap) buf_len = newcap - 1;
        nb[buf_len] = '\0';
        kfree(buf);
    } else {
        nb[0] = '\0';
        buf_len = 0;
    }
    buf = nb; buf_cap = newcap;
    return 1;
}

static void reset_doc(void){
    doc_enc = 0;
    if (!buf) buf_ensure(4096);
    buf_len=0; if (buf) buf[0]='\0'; caret=0; scroll=0; dirty=0;
    sel_anchor=-1; find_match=-1; vcount=0;
    undo_reset();
}

static void undo_reset(void){
    for (int i = 0; i < undo_count; i++) if (undo_ops[i].text) kfree(undo_ops[i].text);
    for (int i = 0; i < redo_count; i++) if (redo_ops[i].text) kfree(redo_ops[i].text);
    undo_count = 0; redo_count = 0;
}

static void push_undo(op_type type, int pos, const char *text, int len){
    /* clear redo */
    for (int i = 0; i < redo_count; i++) if (redo_ops[i].text) kfree(redo_ops[i].text);
    redo_count = 0;
    /* coalesce */
    if (undo_count > 0) {
        undo_op *o = &undo_ops[undo_count - 1];
        if (o->type == type && (timer_ticks() - o->time) < 50) {
            if (type == OP_INS && o->pos + o->len == pos) {
                /* append */
                char *nt = kmalloc(o->len + len + 1);
                for (int i = 0; i < o->len; i++) nt[i] = o->text[i];
                for (int i = 0; i < len; i++) nt[o->len + i] = text[i];
                nt[o->len + len] = '\0';
                kfree(o->text);
                o->text = nt;
                o->len += len;
                o->time = timer_ticks();
                return;
            }
            if (type == OP_DEL && o->pos == pos + len) {
                /* backspace coalesce: new delete is just before */
                char *nt = kmalloc(o->len + len + 1);
                for (int i = 0; i < len; i++) nt[i] = text[i];
                for (int i = 0; i < o->len; i++) nt[len + i] = o->text[i];
                nt[o->len + len] = '\0';
                kfree(o->text);
                o->text = nt;
                o->pos = pos;
                o->len += len;
                o->time = timer_ticks();
                return;
            }
            if (type == OP_DEL && o->pos == pos) {
                /* forward delete coalesce */
                char *nt = kmalloc(o->len + len + 1);
                for (int i = 0; i < o->len; i++) nt[i] = o->text[i];
                for (int i = 0; i < len; i++) nt[o->len + i] = text[i];
                nt[o->len + len] = '\0';
                kfree(o->text);
                o->text = nt;
                o->len += len;
                o->time = timer_ticks();
                return;
            }
        }
    }
    /* new op */
    if (undo_count == UNDO_MAX) {
        if (undo_ops[0].text) kfree(undo_ops[0].text);
        for (int i = 1; i < UNDO_MAX; i++) undo_ops[i - 1] = undo_ops[i];
        undo_count--;
    }
    undo_ops[undo_count].type = type;
    undo_ops[undo_count].pos = pos;
    undo_ops[undo_count].len = len;
    undo_ops[undo_count].time = timer_ticks();
    undo_ops[undo_count].text = kmalloc(len + 1);
    for (int i = 0; i < len; i++) undo_ops[undo_count].text[i] = text[i];
    undo_ops[undo_count].text[len] = '\0';
    undo_count++;
}

static void do_undo(void){
    if (undo_count <= 0){ serial_write("notewin: nothing to undo\n"); return; }
    undo_count--;
    undo_op *o = &undo_ops[undo_count];
    /* push to redo (copy) */
    if (redo_count == UNDO_MAX) {
        if (redo_ops[0].text) kfree(redo_ops[0].text);
        for (int i = 1; i < UNDO_MAX; i++) redo_ops[i - 1] = redo_ops[i];
        redo_count--;
    }
    redo_ops[redo_count].type = o->type;
    redo_ops[redo_count].pos = o->pos;
    redo_ops[redo_count].len = o->len;
    redo_ops[redo_count].time = o->time;
    redo_ops[redo_count].text = kmalloc(o->len + 1);
    for (int i = 0; i < o->len; i++) redo_ops[redo_count].text[i] = o->text[i];
    redo_ops[redo_count].text[o->len] = '\0';
    redo_count++;
    /* apply reverse */
    if (o->type == OP_INS) {
        /* remove inserted text */
        for (int i = o->pos; i + o->len <= buf_len; i++) buf[i] = buf[i + o->len];
        buf_len -= o->len;
        if (buf_len < 0) buf_len = 0;
        buf[buf_len] = '\0';
        caret = o->pos;
    } else {
        /* re-insert deleted text */
        if (buf_len + o->len < DOC_MAX && buf_ensure(buf_len + o->len + 1)) {
            for (int i = buf_len; i >= o->pos; i--) buf[i + o->len] = buf[i];
            for (int i = 0; i < o->len; i++) buf[o->pos + i] = o->text[i];
            buf_len += o->len;
            buf[buf_len] = '\0';
        }
        caret = o->pos + o->len;
    }
    sel_anchor = -1;
    dirty = 1; vcount = 0;
    kfree(o->text);
    o->text = NULL;
    serial_write("notewin: undo\n");
}

static void do_redo(void){
    if (redo_count <= 0){ serial_write("notewin: nothing to redo\n"); return; }
    redo_count--;
    undo_op *o = &redo_ops[redo_count];
    /* push back to undo (copy) */
    if (undo_count == UNDO_MAX) {
        if (undo_ops[0].text) kfree(undo_ops[0].text);
        for (int i = 1; i < UNDO_MAX; i++) undo_ops[i - 1] = undo_ops[i];
        undo_count--;
    }
    undo_ops[undo_count].type = o->type;
    undo_ops[undo_count].pos = o->pos;
    undo_ops[undo_count].len = o->len;
    undo_ops[undo_count].time = o->time;
    undo_ops[undo_count].text = kmalloc(o->len + 1);
    for (int i = 0; i < o->len; i++) undo_ops[undo_count].text[i] = o->text[i];
    undo_ops[undo_count].text[o->len] = '\0';
    undo_count++;
    /* apply forward */
    if (o->type == OP_INS) {
        if (buf_len + o->len < DOC_MAX && buf_ensure(buf_len + o->len + 1)) {
            for (int i = buf_len; i >= o->pos; i--) buf[i + o->len] = buf[i];
            for (int i = 0; i < o->len; i++) buf[o->pos + i] = o->text[i];
            buf_len += o->len;
            buf[buf_len] = '\0';
        }
        caret = o->pos + o->len;
    } else {
        for (int i = o->pos; i + o->len <= buf_len; i++) buf[i] = buf[i + o->len];
        buf_len -= o->len;
        if (buf_len < 0) buf_len = 0;
        buf[buf_len] = '\0';
        caret = o->pos;
    }
    sel_anchor = -1;
    dirty = 1; vcount = 0;
    kfree(o->text);
    o->text = NULL;
    serial_write("notewin: redo\n");
}

static void rebuild_vlines(int w){
    int cw = n_text_w("a");
    if(cw < 1) cw = 1;
    vcols = wc_note_wrap_cols(w, cw);
    if(!wrap) vcols = 100000;
    vcount = 0;
    int i = 0;
    while(i <= buf_len && vcount < 511){
        vstart[vcount] = i;
        int end = i;
        int col = 0;
        while(end < buf_len && buf[end] != '\n' && col < vcols){
            end++; col++;
        }
        if(end < buf_len && buf[end] != '\n' && !wrap){
            /* shouldn't happen */
        }
        if(end == i && i < buf_len && buf[i] == '\n'){
            /* empty visual line before newline */
        }
        vlen[vcount] = end - vstart[vcount];
        vcount++;
        if(end < buf_len && buf[end] == '\n') end++;
        if(end == vstart[vcount-1]){
            /* force progress */
            i++;
            if(i > buf_len) break;
        } else {
            i = end;
        }
        if(i > buf_len) break;
    }
    if(vcount == 0){ vstart[0]=0; vlen[0]=0; vcount=1; }
}

static void set_filename(const char *p){
    int i=0; while(p[i]&&i<127){filename[i]=p[i];i++;} filename[i]='\0'; has_file=1;
}

static void ensure_visible(int winh){
    int lines_per_page = (winh - 32)/n_line_h();
    if(lines_per_page<1) lines_per_page=1;
    if(vcount==0) rebuild_vlines(600);
    int cl = 0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) cl=k;
    if(cl < scroll) scroll = cl;
    if(cl >= scroll + lines_per_page) scroll = cl - lines_per_page + 1;
    if(scroll<0) scroll=0;
    if(scroll > vcount-1) scroll = vcount-1;
    if(scroll<0) scroll=0;
}

static int sel_start(void){
    if(sel_anchor<0) return -1;
    int a=sel_anchor, c=caret;
    if(a>c){ int t=a; a=c; c=t; }
    return a;
}
static int sel_end(void){
    if(sel_anchor<0) return -1;
    int a=sel_anchor, c=caret;
    if(a>c){ int t=a; a=c; c=t; }
    return c;
}
static int has_sel(void){
    return sel_anchor>=0 && sel_anchor!=caret;
}
static int delete_selection_raw(void){
    if(!has_sel()) return 0;
    int s=sel_start(), e=sel_end();
    int n=e-s;
    for(int i=e;i<=buf_len;i++) buf[i-n]=buf[i];
    buf_len-=n; caret=s; sel_anchor=-1; dirty=1;
    return n;
}
static void log_sel(const char *tag){
    serial_write("notewin: ");
    serial_write(tag);
    serial_write(" ");
    serial_write_dec((uint64_t)caret);
    serial_write("\n");
}

static void insert_char(char c){
    if(has_sel()){
        int s=sel_start(), e=sel_end(), n=e-s;
        char *tmp = kmalloc(n+1);
        if (tmp){
            for(int i=0;i<n;i++) tmp[i]=buf[s+i];
            tmp[n]='\0';
            push_undo(OP_DEL, s, tmp, n);
            kfree(tmp);
        }
        delete_selection_raw();
    }
    if (!buf_ensure(buf_len + 2)) return;
    if (buf_len + 1 >= DOC_MAX) return;
    char t[2]={c,'\0'};
    push_undo(OP_INS, caret, t, 1);
    for(int i=buf_len;i>caret;i--) buf[i]=buf[i-1];
    buf[caret++]=c; buf_len++; buf[buf_len]='\0'; dirty=1;
}

static void goto_apply(void){
    if(goto_len==0){ serial_write("notewin: goto aucun numero\n"); return; }
    int want=0;
    for(int i=0;i<goto_len;i++) want=want*10+(goto_buf[i]-'0');
    int lines=0, words=0, chars=0;
    note_stats(&lines,&words,&chars);
    if(lines<1) lines=1;
    if(want<1) want=1;
    if(want>lines) want=lines;
    int line=1, pos=0;
    while(line<want && pos<buf_len){
        if(buf[pos]=='\n') line++;
        pos++;
    }
    if(pos>buf_len) pos=buf_len;
    caret=pos; sel_anchor=-1; vcount=0;
    dlg=DLG_NONE;
    serial_write("notewin: goto line ");
    serial_write_dec((uint64_t)want);
    serial_write(" pos ");
    serial_write_dec((uint64_t)pos);
    serial_write(" cursor ");
    serial_write_dec((uint64_t)caret);
    serial_write("\n");
    status_logged=0;
}

static void insert_datetime(void)
{
    int d = 0, mo = 0, y = 0, hh = -1, mm = -1, ss = 0;
    rtc_now(&hh, &mm, &ss);
    if (rtc_today(&d, &mo, &y) == 0) {
        rtc_date(&d, &mo, &y);
        if (y >= 0 && y < 100) y += 2000;
    }
    if (hh < 0 || mm < 0 || d <= 0 || mo <= 0 || y <= 0) {
        serial_write("notewin: datetime unavailable\n");
        return;
    }
    char s[32]; int n = 0;
    s[n++] = (char)('0' + (d / 10) % 10);
    s[n++] = (char)('0' + d % 10);
    s[n++] = '/';
    s[n++] = (char)('0' + (mo / 10) % 10);
    s[n++] = (char)('0' + mo % 10);
    s[n++] = '/';
    s[n++] = (char)('0' + (y / 1000) % 10);
    s[n++] = (char)('0' + (y / 100) % 10);
    s[n++] = (char)('0' + (y / 10) % 10);
    s[n++] = (char)('0' + y % 10);
    s[n++] = ' ';
    s[n++] = (char)('0' + (hh / 10) % 10);
    s[n++] = (char)('0' + hh % 10);
    s[n++] = ':';
    s[n++] = (char)('0' + (mm / 10) % 10);
    s[n++] = (char)('0' + mm % 10);
    s[n] = '\0';
    for (int i = 0; i < n; i++) insert_char(s[i]);
    vcount = 0;
    serial_write("notewin: datetime ");
    serial_write(s);
    serial_write("\n");
}

static void backspace(void){
    if(has_sel()){
        int s=sel_start(), e=sel_end(), n=e-s;
        char *tmp = kmalloc(n+1);
        if (tmp){ for(int i=0;i<n;i++) tmp[i]=buf[s+i]; tmp[n]='\0'; push_undo(OP_DEL, s, tmp, n); kfree(tmp); }
        int nn=delete_selection_raw();
        serial_write("notewin: deleted selection "); serial_write_dec((uint64_t)nn); serial_write("\n");
        return;
    }
    if(caret>0){
        char t[2]={buf[caret-1],'\0'};
        push_undo(OP_DEL, caret-1, t, 1);
        caret--; for(int i=caret;i<buf_len;i++) buf[i]=buf[i+1]; buf_len--; buf[buf_len]='\0'; dirty=1;
    }
}

static void delete_char(void){
    if(has_sel()){
        int s=sel_start(), e=sel_end(), n=e-s;
        char *tmp = kmalloc(n+1);
        if (tmp){ for(int i=0;i<n;i++) tmp[i]=buf[s+i]; tmp[n]='\0'; push_undo(OP_DEL, s, tmp, n); kfree(tmp); }
        int nn=delete_selection_raw();
        serial_write("notewin: deleted selection "); serial_write_dec((uint64_t)nn); serial_write("\n");
        return;
    }
    if(caret<buf_len){
        char t[2]={buf[caret],'\0'};
        push_undo(OP_DEL, caret, t, 1);
        for(int i=caret;i<buf_len;i++) buf[i]=buf[i+1];
        buf_len--; buf[buf_len]='\0'; dirty=1;
    }
}

static void move_left(void){ if(caret>0) caret--; }
static void move_right(void){ if(caret<buf_len) caret++; }
static void move_up(void){
    if(vcount==0) rebuild_vlines(600);
    int idx=0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) idx=k;
    if(idx<=0) return;
    int col = caret - vstart[idx];
    int plen = vlen[idx-1];
    if(col>plen) col=plen;
    caret = vstart[idx-1] + col;
    if(caret>buf_len) caret=buf_len;
}
static void move_down(void){
    if(vcount==0) rebuild_vlines(600);
    int idx=0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) idx=k;
    if(idx>=vcount-1) return;
    int col = caret - vstart[idx];
    int nlen = vlen[idx+1];
    if(col>nlen) col=nlen;
    caret = vstart[idx+1] + col;
    if(caret>buf_len) caret=buf_len;
}
static void move_home(void){ while(caret>0 && buf[caret-1]!='\n') caret--; }
static void move_end(void){ while(caret<buf_len && buf[caret]!='\n') caret++; }

/* file dialog */
static void dlg_add_entry(const char *name, const char *full, int isdir){
    if(dlg_count>=16) return;
    int j=0; while(name[j] && j<63){ dlg_entry_name[dlg_count][j]=name[j]; j++; }
    dlg_entry_name[dlg_count][j]='\0';
    j=0; while(full[j] && j<127){ dlg_entry_full[dlg_count][j]=full[j]; j++; }
    dlg_entry_full[dlg_count][j]='\0';
    dlg_entry_dir[dlg_count]=isdir;
    dlg_count++;
}

static void dlg_join(char *out, int cap, const char *dir, const char *name){
    int n=0;
    for(int i=0; dir[i] && n<cap-1; i++) out[n++]=dir[i];
    if(n>0 && out[n-1]!='/' && out[n-1]!=':' && n<cap-1) out[n++]='/';
    if(n>0 && out[n-1]==':' && n<cap-1) out[n++]='/';
    for(int i=0; name[i] && n<cap-1; i++) out[n++]=name[i];
    out[n]='\0';
}

static void dlg_parent(const char *dir, char *out, int cap){
    if(dir[0]=='\0' || (dir[0]=='/' && dir[1]=='\0')){ out[0]='/'; out[1]='\0'; return; }
    if(dir[1]==':' && (dir[2]=='\0' || (dir[2]=='/' && dir[3]=='\0'))){ out[0]='/'; out[1]='\0'; return; }
    int n=0; while(dir[n] && n<cap-1){ out[n]=dir[n]; n++; }
    out[n]='\0';
    while(n>1 && out[n-1]=='/') out[--n]='\0';
    while(n>0 && out[n-1]!='/' && out[n-1]!=':') n--;
    if(n<=0){ out[0]='/'; out[1]='\0'; return; }
    if(n==2 && out[1]==':'){ out[2]='\0'; return; }
    out[n-1]='\0';
    if(out[0]=='\0'){ out[0]='/'; out[1]='\0'; }
}

static int note_ends_with_ci(const char *s, const char *suf){
    int sl=0; while(s[sl]) sl++;
    int fl=0; while(suf[fl]) fl++;
    if(fl>sl) return 0;
    for(int i=0;i<fl;i++){
        char a=s[sl-fl+i], b=suf[i];
        if(a>='A'&&a<='Z') a=(char)(a-'A'+'a');
        if(b>='A'&&b<='Z') b=(char)(b-'A'+'a');
        if(a!=b) return 0;
    }
    return 1;
}

static int note_filter_ok(const char *name){
    if(note_filter==1) return note_ends_with_ci(name,".txt");
    if(note_filter==2) return note_ends_with_ci(name,".md");
    if(note_filter==3)
        return note_ends_with_ci(name,".csv") || note_ends_with_ci(name,".log") ||
               note_ends_with_ci(name,".ini") || note_ends_with_ci(name,".json") ||
               note_ends_with_ci(name,".xml");
    return 1;
}

static int note_dir_exists(const char *full){
    if(!full || !full[0]) return 0;
    if(full[0]=='/' && full[1]=='\0') return 1;
    const char *d=full; while(*d=='/') d++;
    if(*d=='\0') return 1;
    char pre[120]; int n=0;
    while(d[n] && n<110){ pre[n]=d[n]; n++; }
    pre[n++]='/'; pre[n]='\0';
    if(vfs_isdir(full)==1) return 1;
    struct wc_dirent de;
    for(uint64_t i=0; vfs_dirent(i,&de)==0; i++){
        if(de.namelen>(uint64_t)n && strncmp(de.name,pre,(size_t)n)==0) return 1;
    }
    return 0;
}

static void note_tree_add(const char *name, const char *full){
    if(note_tree_count>=NOTE_TREE_MAX) return;
    int j=0; while(name[j] && j<39){ note_tree_name[note_tree_count][j]=name[j]; j++; }
    note_tree_name[note_tree_count][j]='\0';
    j=0; while(full[j] && j<127){ note_tree_full[note_tree_count][j]=full[j]; j++; }
    note_tree_full[note_tree_count][j]='\0';
    note_tree_count++;
}

static void note_places_add(void);
static void note_tree_build(void){
    note_tree_count=0;
    note_tree_add("/", "/");
    note_places_add();
    static const char *const dirs[] = { "Bureau", "docs", "Images", "tmp", "Users", "Users/user", "src" };
    for(int i=0;i<(int)(sizeof dirs/sizeof dirs[0]);i++){
        char full[128]; full[0]='/'; int o=1;
        for(int k=0; dirs[i][k] && o<127; k++) full[o++]=dirs[i][k];
        full[o]='\0';
        if(note_dir_exists(full)){
            char label[40]; int li=0;
            if(dirs[i][0]=='U' && dirs[i][5]=='/') { label[li++]=' '; label[li++]=' '; }
            else { label[li++]=' '; }
            for(int k=0; dirs[i][k] && li<38; k++) label[li++]=(dirs[i][k]=='/'?'/':dirs[i][k]);
            label[li]='\0';
            note_tree_add(label, full);
        }
    }
    /* Any other top-level folder present in the store joins the tree. */
    char letter; const char *rest;
    if(!(volume_is_drive_path(dlg_dir,&letter,&rest) && letter!='C' && letter!='c')){
        struct wc_dirent de;
        for(uint64_t i=0; vfs_dirent(i,&de)==0 && note_tree_count<NOTE_TREE_MAX; i++){
            const char *slash=de.name; while(*slash && *slash!='/') slash++;
            if(*slash!='/') continue;
            int dl=(int)(slash-de.name); if(dl<=0||dl>30) continue;
            char dn[32]; for(int k=0;k<dl;k++) dn[k]=de.name[k]; dn[dl]='\0';
            int seen=0;
            for(int k=0;k<note_tree_count;k++){
                char cmp[40]; int c=0; const char *t=note_tree_name[k];
                while(*t==' ') t++;
                while(t[c] && c<39){ cmp[c]=t[c]; c++; } cmp[c]='\0';
                if(strcmp(cmp,dn)==0) seen=1;
            }
            if(seen) continue;
            char full[128]; full[0]='/'; int o=1;
            for(int k=0;k<dl && o<127;k++) full[o++]=dn[k];
            full[o]='\0';
            char label[40]; label[0]=' '; int li=1;
            for(int k=0;k<dl && li<38;k++) label[li++]=dn[k];
            label[li]='\0';
            note_tree_add(label, full);
        }
    }
}

static const char *note_kind_label(const char *name, int is_dir)
{
    if (is_dir) {
        int n = 0; while (name[n]) n++;
        if (n > 0 && name[n - 1] == ':') return tr("dlg_kind_drive");
        return tr("dlg_kind_folder");
    }
    const char *dot = NULL;
    for (int i = 0; name[i]; i++) if (name[i] == '.') dot = &name[i];
    if (dot) {
        if (strcmp(dot, ".txt") == 0 || strcmp(dot, ".TXT") == 0) return tr("dlg_kind_txt");
        if (strcmp(dot, ".md") == 0 || strcmp(dot, ".MD") == 0) return tr("dlg_kind_md");
        if (strcmp(dot, ".png") == 0 || strcmp(dot, ".PNG") == 0) return tr("dlg_kind_png");
        if (strcmp(dot, ".bmp") == 0 || strcmp(dot, ".BMP") == 0) return tr("dlg_kind_bmp");
        if (strcmp(dot, ".rtf") == 0 || strcmp(dot, ".RTF") == 0) return tr("dlg_kind_rtf");
    }
    return tr("dlg_kind_file");
}

static void note_places_add(void)
{
    if (note_tree_count + 2 > NOTE_TREE_MAX) return;
    char lab[40]; int o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *pc = tr("dlg_nav_pc");
    for (int i = 0; pc[i] && o < 38; i++) lab[o++] = pc[i];
    lab[o] = '\0';
    note_tree_add(lab, "@pc");
    o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *net = tr("dlg_nav_network");
    for (int i = 0; net[i] && o < 38; i++) lab[o++] = net[i];
    lab[o] = '\0';
    note_tree_add(lab, "@net");
}

static void note_size_str(const char *full, int is_dir, char *out, int cap)
{
    out[0] = '\0';
    if (is_dir) return;
    struct wc_stat st;
    if (vfs_stat(full, &st) < 0) return;
    char num[24]; int ni = 0; uint64_t v = st.size;
    if (v == 0) num[ni++] = '0';
    while (v > 0 && ni < 20) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    int o = 0;
    while (ni > 0 && o < cap - 4) out[o++] = num[--ni];
    const char *u = " o";
    for (int i = 0; u[i] && o < cap - 1; i++) out[o++] = u[i];
    out[o] = '\0';
}

static void dlg_refresh(void){
    dlg_count=0; dlg_sel=0;
    for(int i=0;i<16;i++){ dlg_entry_name[i][0]='\0'; dlg_entry_full[i][0]='\0'; dlg_entry_dir[i]=0; }
    int plen=0; while(dlg_dir[plen]) plen++;
    while(plen>1 && dlg_dir[plen-1]=='/'){ dlg_dir[--plen]='\0'; }
    if(dlg_dir[0]=='\0'){ dlg_dir[0]='/'; dlg_dir[1]='\0'; plen=1; }

    char letter; const char *rest;
    int fat_fi = -1;
    if(volume_is_drive_path(dlg_dir, &letter, &rest) && letter != 'C' && letter != 'c'){
        fat_fi = fat_by_letter(letter);
    }
    if(fat_fi >= 0){
        char rel[160]; int rl=0;
        while(*rest=='/' || *rest=='\\') rest++;
        while(*rest && rl<159){ rel[rl++]=(*rest=='\\')?'/':*rest; rest++; }
        rel[rl]='\0';
        char parent[128]; dlg_parent(dlg_dir, parent, sizeof parent);
        dlg_add_entry("..", parent, 1);
        struct fat_entry ents[16];
        int fn = fat_list_dir(fat_fi, rel, ents, 16);
        for(int i=0; i<fn && dlg_count<16; i++){
            char full[128]; int o=0;
            full[o++]=letter; full[o++]=':';
            if(rel[0]){ full[o++]='/'; for(int k=0; rel[k] && o<110; k++) full[o++]=rel[k]; }
            full[o++]='/'; for(int k=0; ents[i].name[k] && o<126; k++) full[o++]=ents[i].name[k];
            full[o]='\0';
            if(!ents[i].is_dir && !note_filter_ok(ents[i].name)) continue;
            dlg_add_entry(ents[i].name, full, ents[i].is_dir);
        }
    } else {
        /* VFS directories: root-relative names without a leading slash. */
        const char *d = dlg_dir;
        if(d[0]=='/') d++;
        if(d[0]=='C' || d[0]=='c'){ if(d[1]==':' ){ d+=2; while(*d=='/') d++; } }
        char prefix[160]; int pi=0;
        while(d[pi] && pi<150){ prefix[pi]=d[pi]; pi++; }
        if(pi>0){ prefix[pi++]='/'; }
        prefix[pi]='\0';
        if(!(dlg_dir[0]=='/' && dlg_dir[1]=='\0')){
            char par[128]; dlg_parent(dlg_dir, par, sizeof par);
            dlg_add_entry("..", par, 1);
        }
        struct wc_dirent de;
        for(uint64_t i=0; vfs_dirent(i,&de)==0 && dlg_count<16; i++){
            const char *name=de.name;
            if(pi==0){
                const char *slash=name; while(*slash && *slash!='/') slash++;
                if(*slash=='/') {
                    char dn[64]; int dl=0;
                    while(name+dl<slash && dl<63){ dn[dl]=name[dl]; dl++; }
                    dn[dl]='\0';
                    int seen=0;
                    for(int k=0;k<dlg_count;k++) if(strcmp(dlg_entry_name[k],dn)==0) seen=1;
                    if(!seen && dl>0){
                        char full[128]; full[0]='/'; int o=1;
                        for(int k=0;k<dl && o<127;k++) full[o++]=dn[k];
                        full[o]='\0';
                        dlg_add_entry(dn, full, 1);
                    }
                }
            } else {
                int ok=1;
                for(int j=0;j<pi;j++) if(name[j]!=prefix[j]){ ok=0; break; }
                if(!ok) continue;
                const char *r=name+pi;
                if(*r=='\0') continue;
                const char *slash=r; while(*slash && *slash!='/') slash++;
                if(*slash=='/'){
                    char dn[64]; int dl=0;
                    while(r+dl<slash && dl<63){ dn[dl]=r[dl]; dl++; }
                    dn[dl]='\0';
                    int seen=0;
                    for(int k=0;k<dlg_count;k++) if(strcmp(dlg_entry_name[k],dn)==0) seen=1;
                    if(!seen && dl>0){
                        char full[128]; int o=0; full[o++]='/';
                        for(int k=0;k<pi && o<120;k++) full[o++]=prefix[k];
                        for(int k=0;k<dl && o<127;k++) full[o++]=dn[k];
                        full[o]='\0';
                        dlg_add_entry(dn, full, 1);
                    }
                } else {
                    char full[128]; int o=0; full[o++]='/';
                    for(int k=0;k<pi && o<120;k++) full[o++]=prefix[k];
                    for(int k=0; r[k] && o<127;k++) full[o++]=r[k];
                    full[o]='\0';
                    int isdir = (vfs_isdir(full)==1) || ((de.flags & WC_ENTRY_DIR)!=0);
                    if(!isdir && !note_filter_ok(r)) continue;
                    dlg_add_entry(r, full, isdir);
                }
            }
        }
    }

    /* Mounted drives/volumes are always reachable from the dialog. */
    int nv = volume_count();
    for(int i=0; i<nv && dlg_count<16; i++){
        struct wc_volume_info v;
        if(volume_get(i,&v)!=0) continue;
        char name[64]; int n=0;
        name[n++]=v.letter; name[n++]=':'; name[n++]=' ';
        for(int k=0; v.label[k] && n<24; k++) name[n++]=v.label[k];
        if(v.fstype[0]){ name[n++]=' '; for(int k=0; v.fstype[k] && n<62; k++) name[n++]=v.fstype[k]; }
        name[n]='\0';
        char full[8]; full[0]=v.letter; full[1]=':'; full[2]=(v.kind==0)?'/':'\0'; full[3]='\0';
        dlg_add_entry(name, full, 1);
    }
    note_tree_build();
}

static void log_dlg_dir(void){
    serial_write("wm: notewin dialog ");
    serial_write(dlg_dir);
    serial_write(" ");
    serial_write_dec((uint64_t)dlg_count);
    serial_write(" entries\n");
}

static void log_dlg_features(void){
    serial_write("notewin: dialog tree=");
    serial_write_dec((uint64_t)note_tree_count);
    serial_write(" filter=");
    serial_write_dec((uint64_t)note_filter);
    serial_write(" address=");
    serial_write(dlg_dir);
    serial_write("\n");
}

static void dlg_goto(const char *dir){
    dlg_place=0;
    int i=0;
    if(dir[0]=='C' || dir[0]=='c'){ if(dir[1]==':'){ if(dir[2]=='\0' || dir[2]=='/'){ dlg_dir[0]='/'; dlg_dir[1]='\0'; i=1; } } }
    if(!i){ i=0; while(dir[i] && i<127){ dlg_dir[i]=dir[i]; i++; } dlg_dir[i]='\0'; }
    dlg_path[0]='\0'; dlg_len=0;
    dlg_refresh();
    log_dlg_dir();
    serial_write("notewin: dialog address ");
    serial_write(dlg_dir);
    serial_write("\n");
}

static void open_dialog(int kind,const char *dir){
    dlg=kind; dlg_path[0]='\0'; dlg_len=0; dlg_place=0;
    dlg_dir[0]='/'; dlg_dir[1]='\0';
    if(dir && dir[0]){ int i=0; while(dir[i] && i<127){ dlg_dir[i]=dir[i]; i++; } dlg_dir[i]='\0'; }
    dlg_refresh();
    log_dlg_dir();
    log_dlg_features();
    if(kind==DLG_SAVEAS){
        serial_write("notewin: saveas encoding=");
        serial_write(note_enc_name(save_ansi));
        serial_write(" eol=");
        serial_write(save_crlf?"CRLF":"LF");
        serial_write("\n");
    }
    serial_write("notewin: dialog labels title=");
    serial_write(kind==DLG_OPEN?tr("dlg_open"):tr("dlg_save_as"));
    serial_write(" col1="); serial_write(tr("dlg_col_name"));
    serial_write(" col2="); serial_write(tr("dlg_col_type"));
    serial_write(" col3="); serial_write(tr("dlg_col_size"));
    serial_write(" nav_pc="); serial_write(tr("dlg_nav_pc"));
    serial_write(" nav_net="); serial_write(tr("dlg_nav_network"));
    serial_write("\n");
}

static void tab_save(void){
    if(curtab<0 || curtab>=NTABS) return;
    struct ntab *t=&tabs[curtab];
    if (!t->buf || t->buf_cap < buf_len + 1) {
        if (t->buf) kfree(t->buf);
        t->buf_cap = buf_len + 1 > 4096 ? buf_len + 1 : 4096;
        t->buf = kmalloc(t->buf_cap);
        if (!t->buf) { t->buf_cap = 0; return; }
    }
    for (int i = 0; i <= buf_len; i++) t->buf[i] = buf[i];
    t->buf_len=buf_len; t->caret=caret; t->scroll=scroll; t->dirty=dirty;
    t->has_file=has_file; t->sel_anchor=sel_anchor; t->find_match=find_match;
    int i=0; while(filename[i] && i<127){ t->filename[i]=filename[i]; i++; } t->filename[i]='\0';
}
static void tab_load(int idx){
    if(idx<0 || idx>=ntab) return;
    struct ntab *t=&tabs[idx];
    if (!buf_ensure(t->buf_len + 1)) return;
    for (int i = 0; i <= t->buf_len; i++) buf[i] = t->buf ? t->buf[i] : 0;
    buf_len=t->buf_len; caret=t->caret; scroll=t->scroll; dirty=t->dirty;
    has_file=t->has_file; sel_anchor=t->sel_anchor; find_match=t->find_match;
    doc_enc=t->enc; save_ansi=t->enc;
    vcount=0;
    undo_reset();
    int i=0; while(t->filename[i] && i<127){ filename[i]=t->filename[i]; i++; } filename[i]='\0';
}
static void tab_switch(int idx){
    if(idx<0 || idx>=ntab || idx==curtab) return;
    tab_save(); curtab=idx; tab_load(curtab);
    note_state_save();
    serial_write("notewin: tab switch "); serial_write_dec((uint64_t)(curtab+1)); serial_write("\n");
}
static void tab_new(void){
    tab_save();
    if(ntab>=NTABS){
        serial_write("notewin: tab limit\n");
        return;
    }
    curtab=ntab++;
    reset_doc(); has_file=0; filename[0]='\0';
    tab_save();
    note_state_save();
    serial_write("notewin: tab new "); serial_write_dec((uint64_t)(curtab+1)); serial_write("\n");
}
static void tab_close(void){
    if(ntab<=1){
        reset_doc(); has_file=0; filename[0]='\0'; tab_save();
        note_state_save();
        serial_write("notewin: tab cleared 1\n");
        return;
    }
    if (tabs[curtab].buf) { kfree(tabs[curtab].buf); tabs[curtab].buf = NULL; }
    for(int i=curtab;i<ntab-1;i++) tabs[i]=tabs[i+1];
    ntab--;
    if (tabs[ntab].buf) tabs[ntab].buf = NULL;
    tabs[ntab].buf_cap = tabs[ntab].buf_len = 0;
    tabs[ntab].caret = tabs[ntab].scroll = tabs[ntab].dirty = tabs[ntab].has_file = 0;
    tabs[ntab].filename[0] = '\0';
    if(curtab>=ntab) curtab=ntab-1;
    tab_load(curtab);
    note_state_save();
    serial_write("notewin: tab closed "); serial_write_dec((uint64_t)ntab); serial_write("\n");
}

static void note_base_name(const char *p, char *out, int cap)
{
    const char *b = p ? p : "";
    for (const char *q = b; *q; q++)
        if (*q == '/' || *q == '\\' || *q == ':') b = q + 1;
    int i = 0;
    while (b[i] && i < cap - 1) { out[i] = b[i]; i++; }
    out[i] = '\0';
}
static void tab_label(int i, char *out, int cap)
{
    char base[64];
    const char *fn = "";
    int hf = 0, dty = 0;
    if (i == curtab) { fn = filename; hf = has_file; dty = dirty; }
    else if (i >= 0 && i < NTABS) { fn = tabs[i].filename; hf = tabs[i].has_file; dty = tabs[i].dirty; }
    if (hf && fn[0]) note_base_name(fn, base, sizeof base);
    else { const char *u = "Sans titre"; int k = 0; while (u[k] && k < 63) { base[k] = u[k]; k++; } base[k] = '\0'; }
    int n = 0;
    while (base[n] && n < cap - 2) { out[n] = base[n]; n++; }
    if (dty && n < cap - 1) out[n++] = '*';
    out[n] = '\0';
}
static void tab_close_request(int idx)
{
    if (idx < 0 || idx >= ntab) return;
    if (idx != curtab) tab_switch(idx);
    if (dirty) {
        note_state_save();
        tab_close_pending = 1;
        dlg = DLG_CLOSE;
        serial_write("notewin: tab close confirm\n");
        return;
    }
    tab_close();
}
static void do_new(void){ reset_doc(); doc_enc=0; save_ansi=0; has_file=0; filename[0]='\0'; tab_save(); note_state_save(); }
static int note_is_utf8_valid(const unsigned char *b, int n)
{
    /* Rust wc_text module (src/kernel/rust/wc_text.rs): strict RFC 3629 validation,
     * including overlong forms, surrogates and the U+10FFFF ceiling. */
    return rust_utf8_is_valid(b, n);
}

static unsigned note_cp1252(unsigned c)
{
    switch (c) {
    case 0x80: return 0x20AC; case 0x82: return 0x201A; case 0x83: return 0x0192;
    case 0x84: return 0x201E; case 0x85: return 0x2026; case 0x86: return 0x2020;
    case 0x87: return 0x2021; case 0x88: return 0x02C6; case 0x89: return 0x2030;
    case 0x8A: return 0x0160; case 0x8B: return 0x2039; case 0x8C: return 0x0152;
    case 0x8E: return 0x017D; case 0x91: return 0x2018; case 0x92: return 0x2019;
    case 0x93: return 0x201C; case 0x94: return 0x201D; case 0x95: return 0x2022;
    case 0x96: return 0x2013; case 0x97: return 0x2014; case 0x98: return 0x02DC;
    case 0x99: return 0x2122; case 0x9A: return 0x0161; case 0x9B: return 0x203A;
    case 0x9C: return 0x0153; case 0x9E: return 0x017E; case 0x9F: return 0x0178;
    default: return c;
    }
}

static int note_put_utf8(char *out, int cap, int o, unsigned cp)
{
    if (cp < 0x80) {
        if (o < cap) out[o++] = (char)cp;
    } else if (cp < 0x800) {
        if (o + 1 < cap) { out[o++] = (char)(0xC0 | (cp >> 6)); out[o++] = (char)(0x80 | (cp & 0x3F)); }
    } else {
        if (o + 2 < cap) {
            out[o++] = (char)(0xE0 | (cp >> 12));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    return o;
}

static void do_open_path(const char *p){
    int fd = vfs_open(p);
    if(fd<0) return;
    reset_doc();
    char chunk[4096];
    int total = 0;
    int too_big = 0;
    while (1) {
        int r = vfs_read(fd, chunk, sizeof(chunk));
        if (r <= 0) break;
        if (total + r > DOC_MAX) { r = DOC_MAX - total; too_big = 1; }
        if (r <= 0) { too_big = 1; break; }
        if (!buf_ensure(total + r + 1)) { too_big = 1; break; }
        for (int i = 0; i < r; i++) buf[total + i] = chunk[i];
        total += r;
        if (too_big) break;
    }
    vfs_close(fd);
    int raw_total = total;
    int enc = 0;
    unsigned char *raw = (unsigned char *)buf;
    if (total >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) {
        enc = 2;
        for (int i = 3; i < total; i++) buf[i - 3] = buf[i];
        total -= 3;
    } else if (total >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
        enc = 3;
        int in = 2;
        int outlen = 0;
        int cap = (total - 2) * 2 + 4;
        if (cap > DOC_MAX) cap = DOC_MAX;
        char *tmp = (char *)kmalloc(cap);
        if (tmp) {
            while (in + 1 < total && outlen < cap - 4) {
                unsigned lo = raw[in], hi = raw[in + 1];
                in += 2;
                unsigned cp = lo | (hi << 8);
                if (cp >= 0xD800 && cp <= 0xDBFF && in + 1 < total) {
                    unsigned lo2 = raw[in], hi2 = raw[in + 1];
                    unsigned cp2 = lo2 | (hi2 << 8);
                    if (cp2 >= 0xDC00 && cp2 <= 0xDFFF) {
                        in += 2;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (cp2 - 0xDC00);
                    }
                }
                if (cp < 0x80) {
                    if (outlen < cap) tmp[outlen++] = (char)cp;
                } else if (cp < 0x800) {
                    tmp[outlen++] = (char)(0xC0 | (cp >> 6));
                    tmp[outlen++] = (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    tmp[outlen++] = (char)(0xE0 | (cp >> 12));
                    tmp[outlen++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    tmp[outlen++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    tmp[outlen++] = (char)(0xF0 | (cp >> 18));
                    tmp[outlen++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                    tmp[outlen++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    tmp[outlen++] = (char)(0x80 | (cp & 0x3F));
                }
            }
            if (buf_ensure(outlen + 1)) {
                for (int i = 0; i < outlen; i++) buf[i] = tmp[i];
                buf_len = outlen;
            } else buf_len = 0;
            kfree(tmp);
        } else buf_len = 0;
        total = buf_len;
    } else if (!note_is_utf8_valid(raw, total)) {
        enc = 1;
        int outlen = 0;
        int cap = total * 2 + 4;
        if (cap > DOC_MAX) cap = DOC_MAX;
        char *tmp = (char *)kmalloc(cap);
        if (tmp) {
            for (int i = 0; i < total && outlen < cap - 4; i++) {
                unsigned cp = raw[i] < 0x80 ? raw[i] : note_cp1252(raw[i]);
                outlen = note_put_utf8(tmp, cap, outlen, cp);
            }
            if (buf_ensure(outlen + 1)) {
                for (int i = 0; i < outlen; i++) buf[i] = tmp[i];
                buf_len = outlen;
            } else buf_len = 0;
            kfree(tmp);
        } else buf_len = 0;
        total = buf_len;
    }
    buf_len = total;
    if (buf && buf_cap > 0) buf[buf_len] = '\0';
    caret = 0; dirty = 0;
    undo_reset();
    doc_enc = enc;
    save_ansi = enc;
    if (too_big) serial_write("notewin: file too large, truncated at limit\n");
    set_filename(p); has_file = 1;
    desktop_note_recent(p);
    tab_save();
    note_state_save();
    serial_write("notewin: opened encoding ");
    serial_write(note_enc_name(enc));
    serial_write("\n");
    serial_write("wm: notewin opened ");
    serial_write(p);
    serial_write(" ");
    serial_write_dec((uint64_t)raw_total);
    serial_write(" bytes encoding=");
    serial_write(note_enc_name(enc));
    serial_write("\n");
}

void notewin_drop_file(const char *path)
{
    if (!active || !path || !path[0]) return;
    int pl = (int)strlen(path);
    if (pl < 4 || !(path[pl-1] == 't' || path[pl-1] == 'T') ||
        !(path[pl-2] == 'x' || path[pl-2] == 'X') ||
        !(path[pl-3] == 't' || path[pl-3] == 'T') || path[pl-4] != '.') {
        serial_write("notewin: drop refused ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    if (dirty) {
        drop_pending = 1;
        int i = 0;
        while (path[i] && i < 127) { drop_path[i] = path[i]; i++; }
        drop_path[i] = '\0';
        serial_write("notewin: drop confirm ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    serial_write("notewin: drop open ");
    serial_write(path);
    serial_write("\n");
    do_open_path(path);
}

static int ansi_byte(unsigned cp)
{
    switch (cp) {
    case 0x20AC: return 0x80; case 0x201A: return 0x82; case 0x0192: return 0x83;
    case 0x201E: return 0x84; case 0x2026: return 0x85; case 0x2020: return 0x86;
    case 0x2021: return 0x87; case 0x02C6: return 0x88; case 0x2030: return 0x89;
    case 0x0160: return 0x8A; case 0x2039: return 0x8B; case 0x0152: return 0x8C;
    case 0x017D: return 0x8E; case 0x2018: return 0x91; case 0x2019: return 0x92;
    case 0x201C: return 0x93; case 0x201D: return 0x94; case 0x2022: return 0x95;
    case 0x2013: return 0x96; case 0x2014: return 0x97; case 0x02DC: return 0x98;
    case 0x2122: return 0x99; case 0x0161: return 0x9A; case 0x203A: return 0x9B;
    case 0x0153: return 0x9C; case 0x017E: return 0x9E; case 0x0178: return 0x9F;
    case 0x00A0: return 0xA0; case 0x00AB: return 0xAB; case 0x00BB: return 0xBB;
    default:
        if (cp <= 0x7F) return (int)cp;
        if (cp >= 0xA0 && cp <= 0xFF) return (int)cp;
        return '?';
    }
}

static int saved_flush(int fd, unsigned char *out, int *on, int *total)
{
    if (*on <= 0) return 0;
    if (vfs_write(fd, out, (uint64_t)*on) != *on) return -1;
    *total += *on;
    *on = 0;
    return 0;
}

static int saved_cp(int fd, unsigned char *out, int *on, int *total, unsigned cp, int enc)
{
    if (enc == 3) {
        if (*on >= 508) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        if (cp <= 0xFFFF) {
            out[(*on)++] = (unsigned char)(cp & 0xFF);
            out[(*on)++] = (unsigned char)((cp >> 8) & 0xFF);
        } else {
            cp -= 0x10000;
            unsigned hi = 0xD800 + (cp >> 10);
            unsigned lo = 0xDC00 + (cp & 0x3FF);
            out[(*on)++] = (unsigned char)(hi & 0xFF); out[(*on)++] = (unsigned char)(hi >> 8);
            out[(*on)++] = (unsigned char)(lo & 0xFF); out[(*on)++] = (unsigned char)(lo >> 8);
        }
        return 0;
    }
    if (enc == 1) {
        if (*on >= 511) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        out[(*on)++] = (unsigned char)ansi_byte(cp);
        return 0;
    }
    if (cp < 0x80) {
        if (*on >= 511) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        out[(*on)++] = (unsigned char)cp;
    } else if (cp < 0x800) {
        if (*on >= 510) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        out[(*on)++] = (unsigned char)(0xC0 | (cp >> 6));
        out[(*on)++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        if (*on >= 509) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        out[(*on)++] = (unsigned char)(0xE0 | (cp >> 12));
        out[(*on)++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*on)++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else {
        if (*on >= 508) { if (saved_flush(fd, out, on, total) < 0) return -1; }
        out[(*on)++] = (unsigned char)(0xF0 | (cp >> 18));
        out[(*on)++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        out[(*on)++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*on)++] = (unsigned char)(0x80 | (cp & 0x3F));
    }
    return 0;
}

static int write_saved_text(int fd)
{
    unsigned char out[512];
    int on = 0, total = 0;
    if (save_ansi == 2) {
        out[on++] = 0xEF; out[on++] = 0xBB; out[on++] = 0xBF;
    } else if (save_ansi == 3) {
        out[on++] = 0xFF; out[on++] = 0xFE;
    }
    int i = 0;
    while (i < buf_len) {
        unsigned char c = (unsigned char)buf[i++];
        if (c == '\r') continue;
        unsigned cp = c;
        if (c >= 0xC0) {
            if ((c & 0xE0) == 0xC0 && i < buf_len && ((unsigned char)buf[i] & 0xC0) == 0x80) {
                cp = ((unsigned)(c & 0x1F) << 6) | ((unsigned char)buf[i] & 0x3F);
                i++;
            } else if ((c & 0xF0) == 0xE0 && i + 1 < buf_len &&
                       ((unsigned char)buf[i] & 0xC0) == 0x80 &&
                       ((unsigned char)buf[i + 1] & 0xC0) == 0x80) {
                cp = ((unsigned)(c & 0x0F) << 12) |
                     ((unsigned)((unsigned char)buf[i] & 0x3F) << 6) |
                     ((unsigned char)buf[i + 1] & 0x3F);
                i += 2;
            } else if ((c & 0xF8) == 0xF0 && i + 2 < buf_len &&
                       ((unsigned char)buf[i] & 0xC0) == 0x80 &&
                       ((unsigned char)buf[i + 1] & 0xC0) == 0x80 &&
                       ((unsigned char)buf[i + 2] & 0xC0) == 0x80) {
                cp = ((unsigned)(c & 0x07) << 18) |
                     ((unsigned)((unsigned char)buf[i] & 0x3F) << 12) |
                     ((unsigned)((unsigned char)buf[i + 1] & 0x3F) << 6) |
                     ((unsigned char)buf[i + 2] & 0x3F);
                i += 3;
            }
        }
        if (cp == '\n' && save_crlf) {
            if (saved_cp(fd, out, &on, &total, '\r', save_ansi) < 0) return -1;
        }
        if (saved_cp(fd, out, &on, &total, cp, save_ansi) < 0) return -1;
    }
    if (saved_flush(fd, out, &on, &total) < 0) return -1;
    return total;
}

static void do_save(void){
    const char *p = has_file ? filename : "/tmp/sans_titre.txt";
    if(!has_file){ set_filename(p); }
    int fd = vfs_open_flags(p, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    /* A file taken from the read-only boot archive cannot be overwritten:
     * fall back to a writable copy under /tmp so the edit is not lost. */
    char tmpname[128];
    if (fd < 0) {
        const char *base = p;
        const char *slash = p;
        while (*slash) { if (*slash == '/') base = slash + 1; slash++; }
        int n = 0;
        const char *pre = "tmp/";
        while (*pre && n + 1 < (int)sizeof tmpname) tmpname[n++] = *pre++;
        while (*base && n + 1 < (int)sizeof tmpname) tmpname[n++] = *base++;
        tmpname[n] = '\0';
        fd = vfs_open_flags(tmpname, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd >= 0) {
            set_filename(tmpname);
            p = filename;
        }
    }
    if(fd>=0){
        int written = write_saved_text((int)fd);
        vfs_close(fd);
        if(written < 0) written = 0;
        dirty=0;
        doc_enc = save_ansi;
        disk_save();
        serial_write("wm: notewin saved ");
        serial_write(p);
        serial_write(" encoding=");
        serial_write(note_enc_name(save_ansi));
        serial_write(" eol=");
        serial_write(save_crlf ? "CRLF" : "LF");
        serial_write(" bytes=");
        serial_write_dec((uint64_t)written);
        serial_write("\n");
        if(!has_file) set_filename(p);
        desktop_note_recent(p);
        { const char *m = "Enregistré"; int k=0; while(m[k] && k<31){ saved_msg[k]=m[k]; k++; } saved_msg[k]='\0'; }
        saved_msg_until = timer_ticks() + 300;
        serial_write("notewin: status Enregistré\n");
    }
    note_state_save();
}

static void n_pad2(char *out, int v){
    if(v<0) v=0;
    out[0]=(char)('0'+(v/10)%10);
    out[1]=(char)('0'+v%10);
}

static void n_uint(char *out, int *n, unsigned v){
    char t[12]; int ti=0;
    if(v==0) t[ti++]='0';
    while(v>0 && ti<11){ t[ti++]=(char)('0'+v%10); v/=10; }
    while(ti>0) out[(*n)++]=t[--ti];
}

static void do_pdf_export(void){
    const char *src = (has_file && filename[0]) ? filename : "sans_titre.txt";
    const char *base = src;
    for(const char *p=src; *p; p++) if(*p=='/' || *p=='\\') base=p+1;
    int stem_n=0;
    char stem[64];
    for(int i=0; base[i] && base[i]!='.' && stem_n<56; i++){
        char c=base[i];
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-') stem[stem_n++]=c;
        else stem[stem_n++]='_';
    }
    if(stem_n==0){ const char *d="sans_titre"; while(d[stem_n]){ stem[stem_n]=d[stem_n]; stem_n++; } }
    stem[stem_n]='\0';
    int dd=1, mo=1, yy=2026, hh=0, mi=0, ss=0;
    rtc_today(&dd,&mo,&yy);
    rtc_now(&hh,&mi,&ss);
    char date_f[40]; int dn=0;
    n_pad2(date_f+dn,dd); dn+=2; date_f[dn++]='/';
    n_pad2(date_f+dn,mo); dn+=2; date_f[dn++]='/';
    n_uint(date_f,&dn,(unsigned)yy);
    date_f[dn++]=' '; n_pad2(date_f+dn,hh); dn+=2; date_f[dn++]=':'; n_pad2(date_f+dn,mi); dn+=2; date_f[dn]='\0';
    char date_fn[32]; int fn=0;
    n_uint(date_fn,&fn,(unsigned)yy); date_fn[fn++]='-'; n_pad2(date_fn+fn,mo); fn+=2; date_fn[fn++]='-'; n_pad2(date_fn+fn,dd); fn+=2; date_fn[fn]='\0';
    char path[160]; int pn=0;
    const char *pre="/docs/";
    while(*pre) path[pn++]=*pre++;
    for(int i=0; stem[i] && pn<100; i++) path[pn++]=stem[i];
    path[pn++]='-'; for(int i=0; date_fn[i]; i++) path[pn++]=date_fn[i];
    const char *ext=".pdf"; for(int i=0; ext[i]; i++) path[pn++]=ext[i];
    path[pn]='\0';
    char hname[96]; int hn=0;
    for(int i=0; base[i] && hn<80 && base[i]!='.'; i++) hname[hn++]=base[i];
    const char *hext=".txt"; if(hn+4<(int)sizeof hname){ for(int i=0; hext[i]; i++) hname[hn++]=hext[i]; }
    hname[hn]='\0';
    int bytes=0, pages=0, lines=0;
    int r = pdfout_write_text(path, hname, date_f, buf ? buf : "", buf_len, &bytes, &pages, &lines);
    if(r==0){
        serial_write("notewin: pdf export "); serial_write(path); serial_write("\n");
        serial_write("notewin: pdf "); serial_write(path);
        serial_write(" bytes="); serial_write_dec((uint64_t)bytes);
        serial_write(" pages="); serial_write_dec((uint64_t)pages);
        serial_write(" lines="); serial_write_dec((uint64_t)lines);
        serial_write("\n");
        disk_save();
        desktop_note_recent(path);
        { const char *m="PDF enregistré"; int k=0; while(m[k] && k<31){ saved_msg[k]=m[k]; k++; } saved_msg[k]='\0'; }
        saved_msg_until = timer_ticks() + 300;
    } else {
        serial_write("notewin: pdf failed "); serial_write(path); serial_write("\n");
    }
}


static void note_date_str(char *out, int cap)
{
    int d=1, mo=1, yr=2026, hh=0, mi=0, ss=0;
    rtc_today(&d,&mo,&yr); rtc_now(&hh,&mi,&ss);
    int n=0;
    if(n<cap-1) out[n++]=(char)('0'+(d/10)%10);
    if(n<cap-1) out[n++]=(char)('0'+d%10);
    if(n<cap-1) out[n++]='/';
    if(n<cap-1) out[n++]=(char)('0'+(mo/10)%10);
    if(n<cap-1) out[n++]=(char)('0'+mo%10);
    if(n<cap-1) out[n++]='/';
    int y=yr;
    char ds[8]; int dn=0;
    if(y==0) ds[dn++]='0';
    while(y>0 && dn<6){ ds[dn++]=(char)('0'+y%10); y/=10; }
    while(dn>0 && n<cap-1) out[n++]=ds[--dn];
    if(n<cap-1) out[n++]=' ';
    if(n<cap-1) out[n++]=(char)('0'+(hh/10)%10);
    if(n<cap-1) out[n++]=(char)('0'+hh%10);
    if(n<cap-1) out[n++]=':';
    if(n<cap-1) out[n++]=(char)('0'+(mi/10)%10);
    if(n<cap-1) out[n++]=(char)('0'+mi%10);
    if (n < cap) out[n]='\0';
}

static void note_append(char *out, int *n, int cap, const char *t)
{
    for (int i=0; t && t[i] && *n < cap-1; i++) out[(*n)++]=t[i];
}
static void note_append_num(char *out, int *n, int cap, int v)
{
    char t[12]; int ti=0;
    if(v==0) t[ti++]='0';
    while(v>0 && ti<11){ t[ti++]=(char)('0'+v%10); v/=10; }
    while(ti>0 && *n<cap-1) out[(*n)++]=t[--ti];
}

/* Split the document into wrapped printable lines. */
static int note_print_lines(int *starts, int *lens, int max)
{
    int n=0, i=0;
    while (i <= buf_len && n < max) {
        int st=i, col=0;
        while (i < buf_len && buf[i] != '\n' && col < 68) { i++; col++; }
        starts[n]=st; lens[n]=i-st; n++;
        if (i < buf_len && buf[i]=='\n') i++;
        else if (i == st && i < buf_len) i++;
        if (i >= buf_len) break;
    }
    if (n==0) { starts[0]=0; lens[0]=0; n=1; }
    return n;
}

static int note_build_pages(char *out, int cap, int *pages_out)
{
    static int pstart[512], plen[512];
    int nl = note_print_lines(pstart, plen, 512);
    int body_lines = 16;
    int pages = (nl + body_lines - 1) / body_lines;
    if (pages < 1) pages = 1;
    if (pages > 64) pages = 64;
    char date[40]; note_date_str(date, sizeof date);
    const char *name = (has_file && filename[0]) ? filename : "sans_titre.txt";
    int n=0;
    for (int p=0; p<pages; p++) {
        note_append(out,&n,cap,"WindClone - Bloc-notes\nDocument: ");
        note_append(out,&n,cap,name);
        note_append(out,&n,cap,"\nDate: ");
        note_append(out,&n,cap,date);
        note_append(out,&n,cap,"\n\n");
        int first = p*body_lines, last = first+body_lines;
        if (last > nl) last = nl;
        for (int li=first; li<last; li++) {
            for (int k=0; k<plen[li] && n<cap-2; k++) {
                char c = buf[pstart[li]+k];
                out[n++] = (c=='\t') ? ' ' : c;
            }
            if (n<cap-1) out[n++]='\n';
        }
        note_append(out,&n,cap,"\nPage ");
        note_append_num(out,&n,cap,p+1);
        note_append(out,&n,cap,"/");
        note_append_num(out,&n,cap,pages);
        note_append(out,&n,cap," - ");
        note_append(out,&n,cap,date);
        note_append(out,&n,cap,"\n");
        if (p+1<pages) { note_append(out,&n,cap,"\f\n"); }
    }
    if (pages_out) *pages_out = pages;
    return n;
}

static void do_print_real(void)
{
    static char pb[32768];
    int pages=1;
    int n = note_build_pages(pb, (int)sizeof pb, &pages);
    char path[160]; int bytes=0;
    if (printpreview_emit("notepad", has_file ? filename : "sans_titre.txt", pb, n,
                          path, (int)sizeof path, &bytes) == 0) {
        serial_write("notewin: printer ");
        serial_write(printer_names[printer_sel]);
        serial_write("\n");
        serial_write("notewin: print ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)bytes);
        serial_write(" pages=");
        serial_write_dec((uint64_t)pages);
        serial_write(" header=date footer=page,date\n");
        { const char *m="Imprime"; int k=0; while(m[k] && k<31){ saved_msg[k]=m[k]; k++; } saved_msg[k]='\0'; }
        saved_msg_until = timer_ticks() + 300;
        serial_write("notewin: status Imprime\n");
    } else {
        serial_write("notewin: print failed\n");
    }
}

static void note_preview_open(void)
{
    int pages=1;
    note_build_pages((char *)0, 0, &pages);
    preview_pages = pages;
    preview_page = 0;
    print_preview = 1;
    serial_write("notewin: preview open pages=");
    serial_write_dec((uint64_t)pages);
    serial_write("\n");
    serial_write("notewin: preview page 1/");
    serial_write_dec((uint64_t)pages);
    serial_write("\n");
}

static void note_preview_close(void)
{
    if (!print_preview) return;
    print_preview = 0;
    serial_write("notewin: preview close\n");
}

static void note_preview_step(int d)
{
    if (!print_preview) return;
    int np = preview_page + d;
    if (np < 0) np = 0;
    if (np >= preview_pages) np = preview_pages - 1;
    if (np == preview_page) return;
    preview_page = np;
    serial_write("notewin: preview page ");
    serial_write_dec((uint64_t)(preview_page+1));
    serial_write("/");
    serial_write_dec((uint64_t)preview_pages);
    serial_write("\n");
}

static void note_printer_cycle(void)
{
    printer_sel = (printer_sel + 1) % 3;
    char pb[96]; int n=0;
    note_append(pb,&n,(int)sizeof pb,"printer=");
    note_append(pb,&n,(int)sizeof pb,printer_names[printer_sel]);
    note_append(pb,&n,(int)sizeof pb,"\n");
    state_save("/printer.ini", pb, n);
    serial_write("notewin: printer set ");
    serial_write(printer_names[printer_sel]);
    serial_write("\n");
    serial_write("notewin: default printer ");
    serial_write(printer_names[printer_sel]);
    serial_write("\n");
}

void notewin_save_direct(void){
    if(!active) return;
    const char *prev = (has_file && filename[0]) ? filename : "sans_titre.txt";
    char dir[128]; int di=0, slash=-1;
    for(int i=0; prev[i] && i<127; i++) if(prev[i]=='/') slash=i;
    if(slash>0){ for(int i=0;i<slash && di<127;i++) dir[di++]=prev[i]; }
    else if(slash==0) dir[di++]='/';
    else { const char *dd="/tmp"; while(dd[di]){ dir[di]=dd[di]; di++; } }
    dir[di]='\0';
    const char *base = slash>=0 ? prev+slash+1 : prev;
    open_dialog(DLG_SAVEAS, dir);
    int bl=0; while(base[bl] && bl<127){ dlg_path[bl]=base[bl]; bl++; }
    dlg_path[bl]='\0'; dlg_len=bl;
    serial_write("notewin: saveas propose ");
    serial_write(base);
    serial_write(" dir ");
    serial_write(dlg_dir);
    serial_write("\n");
}

void notewin_wheel(int delta){
    if(!active || delta == 0) return;
    int ni = zoom_idx + (delta > 0 ? 1 : -1);
    if(ni < 0) ni = 0;
    if(ni > 5) ni = 5;
    if(ni == zoom_idx) return;
    zoom_idx = ni;
    zoom_pct = zoom_levels[zoom_idx];
    vcount = 0;
    serial_write("notewin: zoom ");
    serial_write_dec((uint64_t)zoom_pct);
    serial_write("%\n");
}

void notewin_open(const char *path){
    active=1;
    ntab=1; curtab=0;
    note_auto_last=0;
    font_sel=0; font_menu=0; format_menu=0; zoom_idx=1; zoom_pct=100;
    print_preview=0;
    { char pb[96]; int pl=state_load("/printer.ini", pb, (int)sizeof pb - 1);
      if (pl > 8) { pb[pl]='\0'; for (int pi=0; pi<3; pi++) {
          const char *nm=printer_names[pi]; int k=0, ok=1;
          while (nm[k]) { if (pb[8+k]!=nm[k]) { ok=0; break; } k++; }
          if (ok && (pb[8+k]=='\n' || pb[8+k]=='\0' || pb[8+k]=='\r')) printer_sel=pi;
      } } }
    status_logged=0; status_last_line=-1; status_last_col=-1;
    status_last_lines=-1; status_last_words=-1; status_last_chars=-1;
    reset_doc(); has_file=0; filename[0]='\0';
    tab_save();
    if(path){ do_open_path(path); }
    else { note_state_load(); }
    serial_write(wrap ? "notewin: wrap on\n" : "notewin: wrap off\n");
}

int notewin_active(void){ return active; }
void notewin_session_save(void){ if(active) note_state_save(); }
void notewin_close(void){
    if(!active) return;
    int changed = close_dirty || dirty;
    int still_dirty = dirty;
    close_dirty = 0;
    note_state_save();
    active=0; dlg=DLG_NONE; sel_anchor=-1; tab_close_pending=0;
    if (changed)
        desktop_notify_note_closed(still_dirty);
}
int notewin_request_close(void){
    if(!active) return 0;
    note_state_save();
    if(dirty){ close_dirty = 1; tab_close_pending=0; close_focus=0; dlg=DLG_CLOSE; serial_write("notewin: close confirm\n"); return 1; }
    active=0; return 0;
}

/* find */
static int note_word_ch(char c){
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';
}
static char note_lower_ch(char c){ return (c>='A'&&c<='Z') ? (char)(c+32) : c; }
static int note_match_at(int i){
    if(i<0 || i+find_len>buf_len) return 0;
    if(find_whole_word){
        if(i>0 && note_word_ch(buf[i-1])) return 0;
        if(i+find_len<buf_len && note_word_ch(buf[i+find_len])) return 0;
    }
    for(int j=0;j<find_len;j++){
        char a=buf[i+j], b=find_text[j];
        if(!find_match_case){ a=note_lower_ch(a); b=note_lower_ch(b); }
        if(a!=b) return 0;
    }
    return 1;
}
static int find_next(int from){
    if(find_len==0) return -1;
    if(from<0) from=0;
    for(int i=from;i+find_len<=buf_len;i++){
        if(note_match_at(i)) return i;
    }
    return -1;
}

static int find_count(void){
    if(find_len==0) return 0;
    int n=0, pos=0;
    while((pos=find_next(pos))>=0){ n++; pos+=find_len; }
    return n;
}

static void do_find(void){
    if(find_len==0){ find_match=-1; serial_write("notewin: find none\n"); return; }
    int total = find_count();
    int start = caret;
    if (find_match >= 0 && caret >= find_match && caret <= find_match + find_len)
        start = find_match + find_len;
    int pos = find_next(start);
    if(pos<0 && start>0) pos = find_next(0);
    if(pos>=0){
        /* Leave the caret right after the found occurrence. */
        caret=pos + find_len; find_match=pos;
        serial_write("notewin: find "); serial_write(find_text);
        serial_write(" at "); serial_write_dec((uint64_t)pos);
        serial_write(" ("); serial_write_dec((uint64_t)total); serial_write(" occurrences)\n");
        serial_write("notewin: find caret "); serial_write_dec((uint64_t)caret); serial_write("\n");
    } else {
        find_match=-1;
        serial_write("notewin: find none ("); serial_write_dec((uint64_t)total); serial_write(" occurrences)\n");
    }
}

void notewin_find_next(void){ if(active) do_find(); }

static void do_replace_one(void){
    if(find_len==0){ serial_write("notewin: replace none\n"); return; }
    /* Replace the current occurrence shown by the last search, else find one
     * from the caret. */
    int pos = (find_match >= 0 && note_match_at(find_match)) ? find_match : find_next(caret);
    if(pos<0){ serial_write("notewin: replace none\n"); return; }
    int delta = repl_len - find_len;
    if (buf_len + delta > DOC_MAX) return;
    if (!buf_ensure(buf_len + delta + 1)) return;
    /* record deleted */
    char del[BUF_MAX];
    for(int i=0;i<find_len && i<BUF_MAX-1;i++) del[i]=buf[pos+i];
    del[find_len<BUF_MAX?find_len:BUF_MAX-1]='\0';
    push_undo(OP_DEL, pos, del, find_len);
    if(delta>0){
        for(int i=buf_len;i>=pos+find_len;i--) buf[i+delta]=buf[i];
    } else if(delta<0){
        for(int i=pos+find_len;i<=buf_len;i++) buf[i+delta]=buf[i];
    }
    for(int j=0;j<repl_len;j++) buf[pos+j]=repl_text[j];
    buf_len += delta; buf[buf_len]='\0';
    /* Leave the caret right after the replaced occurrence. */
    caret = pos + repl_len;
    find_match = -1;
    dirty=1;
    /* record inserted */
    push_undo(OP_INS, pos, repl_text, repl_len);
    repl_count++;
    serial_write("notewin: replace one at "); serial_write_dec((uint64_t)pos);
    serial_write(" ("); serial_write_dec((uint64_t)find_count()); serial_write(" restantes)\n");
    serial_write("notewin: replace count "); serial_write_dec((uint64_t)repl_count); serial_write("\n");
    serial_write("notewin: replace caret "); serial_write_dec((uint64_t)caret); serial_write("\n");
}

static void do_replace_all(void){
    if(find_len==0){ serial_write("notewin: replace none\n"); return; }
    int replaced = 0;
    int oldlen = buf_len;
    char *oldbuf = kmalloc(oldlen + 1);
    if (!oldbuf) { serial_write("notewin: out of memory\n"); return; }
    for (int i = 0; i <= oldlen; i++) oldbuf[i] = buf[i];
    int pos = 0;
    int last_end = caret;
    while ((pos = find_next(pos)) >= 0) {
        int delta = repl_len - find_len;
        if (buf_len + delta > DOC_MAX) break;
        if (!buf_ensure(buf_len + delta + 1)) break;
        if (delta > 0) for (int i = buf_len; i >= pos + find_len; i--) buf[i + delta] = buf[i];
        else if (delta < 0) for (int i = pos + find_len; i <= buf_len; i++) buf[i + delta] = buf[i];
        for (int j = 0; j < repl_len; j++) buf[pos + j] = repl_text[j];
        buf_len += delta; buf[buf_len] = '\0';
        last_end = pos + repl_len;
        pos += repl_len > 0 ? repl_len : 1;
        replaced++;
        dirty = 1;
    }
    repl_count += replaced;
    serial_write("notewin: replace all "); serial_write_dec((uint64_t)replaced);
    serial_write(" occurrences\n");
    serial_write("notewin: replace count "); serial_write_dec((uint64_t)repl_count); serial_write("\n");
    if (replaced) caret = last_end;
    find_match = -1;
    serial_write("notewin: replace caret "); serial_write_dec((uint64_t)caret); serial_write("\n");
    /* record as one delete (old) + one insert (new) */
    push_undo(OP_DEL, 0, oldbuf, oldlen);
    push_undo(OP_INS, 0, buf, buf_len);
    kfree(oldbuf);
}

static void note_close_find_dialog(void){
    if(dlg==DLG_FIND) serial_write("notewin: find closed\n");
    else if(dlg==DLG_REPLACE) serial_write("notewin: replace closed\n");
    dlg=DLG_NONE;
}

static void esc_timeout_check(void){
    if(esc_state==1 && timer_ticks()-esc_tick > 40){
        esc_state=0;
        if(dlg!=DLG_NONE) dlg=DLG_NONE;
        else if(has_sel()){ sel_anchor=-1; serial_write("notewin: selection cleared\n"); }
    }
}


static int dialog_is_dir(const char *path){
    if(vfs_isdir(path)==1) return 1;
    /* Implicit VFS folders stay folders even while empty (a fresh /tmp has no
     * dirent yet, but typing its name in the dialog must still navigate). */
    if(strcmp(path,"/tmp")==0 || strcmp(path,"tmp")==0 ||
       strcmp(path,"/docs")==0 || strcmp(path,"docs")==0 ||
       strcmp(path,"/src")==0 || strcmp(path,"src")==0 ||
       strcmp(path,"/bin")==0 || strcmp(path,"bin")==0 ||
       strcmp(path,"/etc")==0 || strcmp(path,"etc")==0 ||
       strcmp(path,"/net")==0 || strcmp(path,"net")==0) return 1;
    const char *p=path;
    if(p[0]=='/') p++;
    if(p[0]=='\0') return 1;
    char pre[128]; int n=0;
    while(p[n] && n<120){ pre[n]=p[n]; n++; }
    pre[n++]='/'; pre[n]='\0';
    struct wc_dirent de;
    for(uint64_t i=0; vfs_dirent(i,&de)==0; i++){
        if(de.namelen>(uint64_t)n && strncmp(de.name,pre,(size_t)n)==0) return 1;
    }
    return 0;
}

static void dlg_new_folder(void){
    const char *base = "Nouveau dossier";
    char name[64]; int ni = 0; while(base[ni] && ni < 63){ name[ni]=base[ni]; ni++; } name[ni]='\0';
    char full[128];
    for(int attempt=0; attempt<100; attempt++){
        if(attempt>0){
            int j=0; while(base[j] && j<63){ name[j]=base[j]; j++; }
            name[j]='\0';
            char suffix[16]; int si=0; suffix[si++]=' '; suffix[si++]='(';
            int v=attempt+1; char tmp[8]; int ti=0; if(v>=10) tmp[ti++]= (char)('0'+v/10); tmp[ti++]= (char)('0'+v%10); tmp[ti]='\0';
            for(int k=0; tmp[k] && si<14; k++) suffix[si++]=tmp[k];
            suffix[si++]=')'; suffix[si]='\0';
            int ln=0; while(name[ln]) ln++;
            for(int k=0; suffix[k] && ln<63; k++) name[ln++]=suffix[k];
            name[ln]='\0';
        }
        dlg_join(full, (int)sizeof full, dlg_dir, name);
        if(!vfs_exists(full)) break;
    }
    serial_write("wm: notewin dialog new folder\n");
    int64_t r = vfs_mkdir(full);
    if(r==0){
        serial_write("wm: notewin mkdir "); serial_write(full); serial_write("\n");
        disk_save();
        dlg_goto(dlg_dir);
    } else {
        serial_write("wm: notewin mkdir fail\n");
    }
}

static void dlg_accept(void){
    if(dlg_path[0]=='\0'){
        if(dlg_sel>=0 && dlg_sel<dlg_count){
            if(dlg_entry_dir[dlg_sel]){ dlg_goto(dlg_entry_full[dlg_sel]); return; }
            int j=0; while(dlg_entry_full[dlg_sel][j] && j<127){ dlg_path[j]=dlg_entry_full[dlg_sel][j]; j++; }
            dlg_path[j]='\0'; dlg_len=j;
        }
    }
    if(dlg_path[0]=='\0') return;
    char target[128];
    int absolute = (dlg_path[0]=='/' || dlg_path[0]=='\\' || dlg_path[1]==':');
    if(absolute){ int i=0; while(dlg_path[i] && i<127){ target[i]=dlg_path[i]; i++; } target[i]='\0'; }
    else dlg_join(target, (int)sizeof target, dlg_dir, dlg_path);
    if((target[0]=='C' || target[0]=='c') && target[1]==':' &&
       (target[2]=='\0' || (target[2]=='/' && target[3]=='\0'))){
        dlg_goto("/"); return;
    }
    if(dialog_is_dir(target)){
        dlg_goto(target); return;
    }
    serial_write("wm: notewin dialog accept ");
    serial_write(target);
    serial_write("\n");
    if(dlg==DLG_OPEN) { do_open_path(target); dlg=DLG_NONE; }
    else {
        if (vfs_exists(target)) {
            dlg_overwrite = 1;
            int i=0; while(target[i] && i<127){ dlg_overwrite_target[i]=target[i]; i++; }
            dlg_overwrite_target[i]='\0';
            serial_write("wm: notewin overwrite confirm\n");
            return;
        }
        set_filename(target); do_save(); dlg=DLG_NONE;
    }
}

static void dlg_select_row(int row){
    if(row<0 || row>=dlg_count) return;
    dlg_sel=row;
    if(dlg_entry_dir[row]){ dlg_path[0]='\0'; dlg_len=0; }
    else {
        int j=0; while(dlg_entry_full[row][j] && j<127){ dlg_path[j]=dlg_entry_full[row][j]; j++; }
        dlg_path[j]='\0'; dlg_len=j;
    }
}

static void do_copy(void){
    if(!has_sel()){
        wc_clip_len = 0;
        wc_clip[0] = '\0';
        serial_write("notewin: copied 0\n");
        return;
    }
    int s=sel_start(), e=sel_end();
    int n=e-s; if(n>2047) n=2047;
    for(int i=0;i<n;i++) wc_clip[i]=buf[s+i];
    wc_clip[n]='\0';
    wc_clip_len=n;
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    serial_write("notewin: copied ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}
static void do_cut(void){
    if(!has_sel()){ serial_write("notewin: cut 0\n"); return; }
    int s=sel_start(), e=sel_end(), n=e-s;
    char *tmp = kmalloc(n+1);
    if (tmp){ for(int i=0;i<n;i++) tmp[i]=buf[s+i]; tmp[n]='\0'; push_undo(OP_DEL, s, tmp, n); kfree(tmp); }
    do_copy();
    int nn=delete_selection_raw();
    serial_write("notewin: cut ");
    serial_write_dec((uint64_t)nn);
    serial_write("\n");
}
static void do_paste(void){
    if(wc_clip_len<=0){ serial_write("notewin: pasted 0\n"); return; }
    if(has_sel()){
        int s=sel_start(), e=sel_end(), nn=e-s;
        char *tmp = kmalloc(nn+1);
        if (tmp){ for(int i=0;i<nn;i++) tmp[i]=buf[s+i]; tmp[nn]='\0'; push_undo(OP_DEL, s, tmp, nn); kfree(tmp); }
        delete_selection_raw();
    }
    int n=wc_clip_len;
    if (!buf_ensure(buf_len + n + 1)) { serial_write("notewin: out of memory\n"); return; }
    if (buf_len + n > DOC_MAX) n = DOC_MAX - buf_len;
    if(n<=0) return;
    char *tmp = kmalloc(n+1);
    if (!tmp) { serial_write("notewin: out of memory\n"); return; }
    for(int i=0;i<n;i++) tmp[i]=wc_clip[i];
    tmp[n]='\0';
    push_undo(OP_INS, caret, tmp, n);
    kfree(tmp);
    for(int i=buf_len;i>=caret;i--) buf[i+n]=buf[i];
    for(int i=0;i<n;i++) buf[caret+i]=wc_clip[i];
    buf_len+=n; caret+=n; buf[buf_len]='\0'; dirty=1;
    serial_write("notewin: pasted ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}

int notewin_ctx_allowed(void){
    return active && dlg==DLG_NONE && !print_preview && !format_menu && !font_menu;
}

void notewin_ctx_action(int action){
    if(!active) return;
    if(action==0) do_cut();
    else if(action==1) do_copy();
    else if(action==2) do_paste();
    else if(action==3){
        if(buf_len>0){ sel_anchor=0; caret=buf_len; }
        else sel_anchor=-1;
        serial_write("notewin: selected all ");
        serial_write_dec((uint64_t)buf_len);
        serial_write("\n");
    }
    vcount=0;
    serial_write("notewin: context action ");
    serial_write_dec((uint64_t)action);
    serial_write("\n");
}

static void log_selection_state(void){
    if(has_sel()){
        serial_write("notewin: selection ");
        serial_write_dec((uint64_t)sel_start());
        serial_write("-");
        serial_write_dec((uint64_t)sel_end());
        serial_write("\n");
    } else {
        serial_write("notewin: selection none\n");
    }
}

static void nav_key(int which,int shift){
    if(shift){ if(sel_anchor<0) sel_anchor=caret; }
    else sel_anchor=-1;
    if(which==0) move_up();
    else if(which==1) move_down();
    else if(which==2) move_left();
    else if(which==3) move_right();
    else if(which==4) move_home();
    else if(which==5) move_end();
    if(shift) log_selection_state();
    else { log_sel("caret"); }
}

static void page_move(int dir){
    if(vcount==0) rebuild_vlines(600);
    int idx=0;
    for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) idx=k;
    int t=idx+dir*page_lines;
    if(t<0) t=0;
    if(t>=vcount) t=vcount-1;
    int col=caret-vstart[idx];
    if(col>vlen[t]) col=vlen[t];
    caret=vstart[t]+col;
    if(caret>buf_len) caret=buf_len;
    sel_anchor=-1;
    log_sel("caret");
}

void notewin_key(int ch){
    if(!active) return;
    if(print_preview){
        if(ch==27){ note_preview_close(); return; }
        if(ch=='p'||ch=='P'||ch==10||ch=='\n'){ note_preview_close(); do_print_real(); return; }
        if(ch==6 || ch==3){ note_preview_step(1); return; } /* PageDown sequence? handled below too */
        return;
    }
    if(drop_pending){
        if(ch=='y'||ch=='Y'||ch=='o'||ch=='O'||ch=='\n'){
            drop_pending=0;
            serial_write("notewin: drop replace ");
            serial_write(drop_path);
            serial_write("\n");
            do_open_path(drop_path);
        } else if(ch=='n'||ch=='N'||ch==27){
            drop_pending=0;
            serial_write("notewin: drop cancel\n");
        }
        return;
    }
    esc_timeout_check();
    if(font_menu){
        if(ch==27){ font_menu=0; return; }
        font_menu=0;
    }
    if(format_menu){
        if(ch==27){ format_menu=0; return; }
        format_menu=0;
    }
    caret_show_until = (unsigned)timer_ticks() + 500;
    if (ch == 1001) {
        if (dlg == DLG_NONE) insert_datetime();
        return;
    }
    /* Ctrl+plus / Ctrl+mieux : zoom par paliers (1002 = plus, 1003 = moins). */
    if (ch == 1002 || ch == 1003) {
        int ni = zoom_idx + (ch == 1002 ? 1 : -1);
        if (ni < 0) ni = 0;
        if (ni > 5) ni = 5;
        if (ni != zoom_idx) {
            zoom_idx = ni;
            zoom_pct = zoom_levels[zoom_idx];
            vcount = 0;
            note_state_save();
        }
        serial_write("notewin: zoom ctrl+plus/minus ");
        serial_write_dec((uint64_t)zoom_pct);
        serial_write("\n");
        return;
    }
    /* escape sequences: arrows, Home/End, Delete, PageUp/PageDown */
    if(esc_state==1){
        if(ch=='['){ esc_state=2; esc_p1=0; esc_p2=0; esc_semi=0; return; }
        esc_state=0;
        if(ch==27){
            if(dlg==DLG_FIND||dlg==DLG_REPLACE){ note_close_find_dialog(); return; }
            if(dlg!=DLG_NONE){ dlg=DLG_NONE; return; }
            if(has_sel()){ sel_anchor=-1; serial_write("notewin: selection cleared\n"); }
            return;
        }
    } else if(esc_state==2){
        if(ch>='0'&&ch<='9'){
            if(esc_semi) esc_p2=esc_p2*10+(ch-'0');
            else esc_p1=esc_p1*10+(ch-'0');
            return;
        }
        if(ch==';'){ esc_semi=1; esc_p2=0; return; }
        esc_state=0;
        int shift = esc_semi && esc_p2>0 && (((esc_p2-1)&1)!=0);
        if(print_preview){
            if(ch=='~' && esc_p1==6) note_preview_step(1);
            else if(ch=='~' && esc_p1==5) note_preview_step(-1);
            return;
        }
        if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
            if(ch=='A'){ if(dlg_sel>0) dlg_select_row(dlg_sel-1); }
            else if(ch=='B'){ if(dlg_sel<dlg_count-1) dlg_select_row(dlg_sel+1); }
            else if(ch=='H'){ if(dlg_count>0) dlg_select_row(0); }
            else if(ch=='F'){ if(dlg_count>0) dlg_select_row(dlg_count-1); }
            return;
        }
        if(ch=='A') nav_key(0,shift);
        else if(ch=='B') nav_key(1,shift);
        else if(ch=='C') nav_key(3,shift);
        else if(ch=='D') nav_key(2,shift);
        else if(ch=='H') nav_key(4,shift);
        else if(ch=='F') nav_key(5,shift);
        else if(ch=='~'){
            int code=esc_p1;
            if(code==3){ delete_char(); }
            else if(code==5){ page_move(-1); }
            else if(code==6){ page_move(1); }
            else if(code==1||code==7) nav_key(4,shift);
            else if(code==4||code==8) nav_key(5,shift);
        }
        return;
    }
    if(ch==27){
        /* A single Escape cancels an open dialog at once; only inside the
         * document does it start a CSI key sequence. */
        if(dlg==DLG_CLOSE){ serial_write(tab_close_pending ? "notewin: tab close cancel\n" : "notewin: close cancel\n"); if(!tab_close_pending) close_dirty=0; tab_close_pending=0; dlg=DLG_NONE; return; }
        if(dlg==DLG_FIND||dlg==DLG_REPLACE){ note_close_find_dialog(); return; }
        if(dlg==DLG_OPEN||dlg==DLG_SAVEAS||dlg==DLG_GOTO){ dlg=DLG_NONE; return; }
        esc_state=1; esc_tick=timer_ticks(); return;
    }

if(dlg==DLG_CLOSE){
    if(ch=='\t'){ close_focus = (close_focus + 1) % 3; return; }
    int act = (ch=='\n') ? close_focus : (ch=='y'||ch=='Y') ? 0 : (ch=='n'||ch=='N') ? 1 : (ch==27) ? 2 : -1;
    if(act < 0) return;
    close_focus = 0;
    if(tab_close_pending){
        if(act==0){ serial_write("notewin: tab close save\n"); do_save(); dlg=DLG_NONE; tab_close_pending=0; tab_close(); return; }
        if(act==1){ serial_write("notewin: tab close discard\n"); dlg=DLG_NONE; tab_close_pending=0; tab_close(); return; }
        serial_write("notewin: tab close cancel\n"); dlg=DLG_NONE; tab_close_pending=0; return;
    }
    if(act==0){ serial_write("notewin: close save\n"); do_save(); dlg=DLG_NONE; notewin_close(); return; }
    if(act==1){ serial_write("notewin: close discard\n"); dlg=DLG_NONE; notewin_close(); return; }
    serial_write("notewin: close cancel\n"); close_dirty=0; dlg=DLG_NONE; return;
}
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        if(dlg_overwrite){
            if(ch=='y'||ch=='Y'||ch=='o'||ch=='O'||ch=='\n'||ch==19){
                dlg_overwrite=0;
                set_filename(dlg_overwrite_target);
                do_save();
                dlg=DLG_NONE;
            } else if(ch=='n'||ch=='N'||ch==27){
                dlg_overwrite=0;
            }
            return;
        }
        if(ch==14){ dlg_new_folder(); return; }
        if(ch==27){ dlg=DLG_NONE; return; }
        if(ch=='\n' || (ch==19 && dlg==DLG_SAVEAS)){ dlg_accept(); return; }
        if(ch=='\b'){
            if(dlg_len>0){ dlg_len--; dlg_path[dlg_len]='\0'; }
            else { char par[128]; dlg_parent(dlg_dir, par, sizeof par); dlg_goto(par); }
            return;
        }
        if(ch>=32 && ch<127 && dlg_len<127){
            dlg_path[dlg_len++]=(char)ch;
            dlg_path[dlg_len]='\0';
        }
        return;
    }
    if(dlg==DLG_GOTO){
        if(ch==27){ dlg=DLG_NONE; return; }
        if(ch=='\n'){ goto_apply(); return; }
        if(ch=='\b'){ if(goto_len>0){ goto_len--; goto_buf[goto_len]='\0'; } return; }
        if(ch>='0'&&ch<='9' && goto_len<8){ goto_buf[goto_len++]=(char)ch; goto_buf[goto_len]='\0'; }
        return;
    }
    if(dlg==DLG_FIND||dlg==DLG_REPLACE){
        if(ch==27){ note_close_find_dialog(); return; }
        if(ch==6){ dlg=DLG_FIND; find_focus=0; serial_write("notewin: find dialog opened\n"); return; }
        if(ch==8){ dlg=DLG_REPLACE; find_focus=0; serial_write("notewin: replace dialog opened\n"); return; }
        if(ch=='\n'){ if(dlg==DLG_FIND) do_find(); else if(find_focus==1) do_replace_one(); else do_find(); return; }
        if(find_focus==0){
            if(ch=='\b'){ if(find_len>0){find_len--;find_text[find_len]='\0';} }
            else if(ch>=32&&ch<127 && find_len<63){ find_text[find_len++]=ch; find_text[find_len]='\0'; }
        } else {
            if(ch=='\b'){ if(repl_len>0){repl_len--;repl_text[repl_len]='\0';} }
            else if(ch>=32&&ch<127 && repl_len<63){ repl_text[repl_len++]=ch; repl_text[repl_len]='\0'; }
        }
        if(ch=='\t') find_focus = find_focus?0:1;
        return;
    }
    /* Ctrl shortcuts (keyboard driver sends 1..26) */
    if(ch==1){ /* Ctrl+A select all */
        if(buf_len>0){ sel_anchor=0; caret=buf_len; }
        else sel_anchor=-1;
        serial_write("notewin: selected all ");
        serial_write_dec((uint64_t)buf_len);
        serial_write("\n");
        return;
    }
    if(ch==3){ /* Ctrl+C copy */
        do_copy(); return;
    }
    if(ch==24){ /* Ctrl+X cut */
        do_cut(); return;
    }
    if(ch==22){ /* Ctrl+V paste */
        do_paste(); return;
    }
    if(ch==14){ /* Ctrl+N new */ do_new(); return; }
    if(ch==16){ /* Ctrl+P print */ do_print_real(); return; }
    if(ch==15){ /* Ctrl+O open */ open_dialog(DLG_OPEN,"/"); return; }
    if(ch==19){ /* Ctrl+S save */
        if(!has_file){ open_dialog(DLG_SAVEAS,"/tmp"); }
        else do_save();
        return;
    }
    if(ch==26){ /* Ctrl+Z undo */
        do_undo(); return;
    }
    if(ch==25){ /* Ctrl+Y redo */
        do_redo(); return;
    }
    if(ch==6){ /* Ctrl+F find */ dlg=DLG_FIND; find_focus=0; repl_count=0; serial_write("notewin: find dialog opened\n"); return; }
    if(ch==7){ /* Ctrl+G aller a la ligne */
        dlg=DLG_GOTO; goto_len=0; goto_buf[0]='\0';
        serial_write("notewin: goto dialog opened\n");
        return;
    }
    if(ch==8){ /* Ctrl+H replace */ dlg=DLG_REPLACE; find_focus=0; repl_count=0; serial_write("notewin: replace dialog opened\n"); return; }
    if(ch==20){ /* Ctrl+T new tab */ tab_new(); return; }
    if(ch==23){ /* Ctrl+W close tab */ tab_close_request(curtab); return; }
    if(ch==17){ /* Ctrl+Q quit */ tab_close_pending=0; if(dirty){ close_dirty=1; close_focus=0; note_state_save(); dlg=DLG_CLOSE; } else notewin_close(); return; }
    if(ch=='\b'){ backspace(); return; }
    if(ch==127){ delete_char(); return; }
    if(ch=='\n'){ insert_char('\n'); return; }
    if(ch=='\t'){ insert_char(' '); insert_char(' '); insert_char(' '); insert_char(' '); return; }
    if(ch>=32 && ch<127){ insert_char((char)ch); return; }
}

void notewin_click(int mx,int my,int wx,int wy,int ww,int wh){
    (void)ww;(void)wh;
    if(!active) return;
    /* menu bar buttons at top: y in [wy, wy+24) */
    if(print_preview){
        int dx=wx+30, dy=wy+36, dw=ww-60, dh=wh-72;
        int by=dy+dh-34;
        if(mx>=dx+dw-430 && mx<dx+dw-310 && my>=by && my<by+24){ note_printer_cycle(); return; }
        if(mx>=dx+dw-300 && mx<dx+dw-190 && my>=by && my<by+24){ note_preview_close(); do_print_real(); return; }
        if(mx>=dx+dw-180 && mx<dx+dw-80 && my>=by && my<by+24){ note_preview_close(); return; }
        if(mx>=dx+10 && mx<dx+70 && my>=by && my<by+24){ note_preview_step(-1); return; }
        if(mx>=dx+80 && mx<dx+140 && my>=by && my<by+24){ note_preview_step(1); return; }
        return;
    }
    if(format_menu){
        if(wc_note_format_menu_hit(wx, wy, mx, my)){
            wrap = !wrap;
            format_menu = 0;
            vcount = 0;
            serial_write(wrap ? "notewin: wrap on\n" : "notewin: wrap off\n");
            serial_write(wrap ? "notewin: format wrap on\n" : "notewin: format wrap off\n");
            return;
        }
        format_menu=0;
    }
    if(font_menu){
        int idx = wc_note_font_menu_hit(wx, wy, mx, my);
        if(idx>=0){
            if(idx<3){
                font_sel=idx;
                font_menu=0;
                vcount=0;
                serial_write("notewin: font set ");
                serial_write_dec((uint64_t)font_sel);
                serial_write("\n");
                note_state_save();
            }
            return;
        }
        font_menu=0;
    }
    if(my >= wy && my < wy+24){
        int i = wc_note_ribbon_hit(wx, wy, mx, my);
        if(i>=0){
            if(i==0) do_new();
            else if(i==1){ open_dialog(DLG_OPEN,"/"); }
            else if(i==2){ if(!has_file){ open_dialog(DLG_SAVEAS,"/tmp"); } else do_save(); }
            else if(i==3){ do_undo(); }
            else if(i==4){ do_redo(); }
            else if(i==5){ dlg=DLG_FIND; find_focus=0; }
            else if(i==6){ font_menu=!font_menu; format_menu=0; }
            else if(i==7){ format_menu=!format_menu; font_menu=0; }
            else if(i==8){ tab_close_pending=0; if(dirty){ close_dirty=1; close_focus=0; note_state_save(); dlg=DLG_CLOSE; } else notewin_close(); }
            else if(i==9){ do_pdf_export(); }
            else if(i==10){ do_print_real(); }
            else if(i==11){ note_preview_open(); }
        }
        return;
    }
    /* dialog buttons and list clicks */
    if(dlg==DLG_CLOSE){
        int dw=460, dh=170;
        int dx=wx+(ww-dw)/2, dy=wy+(wh-dh)/2;
        if(dx<wx+4) dx=wx+4;
        if(dy<wy+4) dy=wy+4;
        int by=dy+dh-42, bx=dx+dw-12-372;
        if(my>=by && my<by+30 && mx>=bx){
            if(mx<bx+100){
                close_focus=0;
                if(tab_close_pending){ serial_write("notewin: tab close save\n"); do_save(); dlg=DLG_NONE; tab_close_pending=0; tab_close(); }
                else { serial_write("notewin: close save\n"); do_save(); dlg=DLG_NONE; notewin_close(); }
                return;
            }
            if(mx>=bx+108 && mx<bx+272){
                close_focus=0;
                if(tab_close_pending){ serial_write("notewin: tab close discard\n"); dlg=DLG_NONE; tab_close_pending=0; tab_close(); }
                else { serial_write("notewin: close discard\n"); dlg=DLG_NONE; notewin_close(); }
                return;
            }
            if(mx>=bx+280 && mx<bx+372){
                close_focus=0;
                if(tab_close_pending){ serial_write("notewin: tab close cancel\n"); dlg=DLG_NONE; tab_close_pending=0; }
                else { serial_write("notewin: close cancel\n"); close_dirty=0; dlg=DLG_NONE; }
                return;
            }
        }
        return;
    }
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        int dx=wx+10, dy=wy+30, dw=ww-20, dh=wh-40;
        if(mx>=dx+8 && mx<dx+8+84 && my>=dy+52 && my<dy+52+22){
            char par[128]; dlg_parent(dlg_dir, par, sizeof par); dlg_goto(par);
            return;
        }
        if(mx>=dx+96 && mx<dx+96+120 && my>=dy+52 && my<dy+52+22){
            dlg_new_folder();
            return;
        }
        if(dlg==DLG_SAVEAS && my>=dy+52 && my<dy+52+22){
            if(mx>=dx+230 && mx<dx+290){ save_ansi=0; doc_enc=0; serial_write("notewin: encoding UTF-8\n"); return; }
            if(mx>=dx+294 && mx<dx+344){ save_ansi=1; doc_enc=1; serial_write("notewin: encoding ANSI\n"); return; }
            if(mx>=dx+356 && mx<dx+412){ save_crlf=1; serial_write("notewin: eol CRLF\n"); return; }
            if(mx>=dx+416 && mx<dx+460){ save_crlf=0; serial_write("notewin: eol LF\n"); return; }
            if(mx>=dx+470 && mx<dx+542){ save_ansi=2; doc_enc=2; serial_write("notewin: encoding UTF-8 BOM\n"); return; }
            if(mx>=dx+546 && mx<dx+618){ save_ansi=3; doc_enc=3; serial_write("notewin: encoding UTF-16 LE\n"); return; }
        }
        /* Type filter chips above the list. */
        if(my>=dy+76 && my<dy+76+18 && mx>=dx+52){
            int fi=(mx-(dx+52))/116;
            if(fi>=0 && fi<NOTE_FILTER_N){
                note_filter=fi;
                dlg_refresh();
                serial_write("notewin: dialog filter ");
                serial_write_dec((uint64_t)note_filter);
                serial_write(" ");
                serial_write(note_filter_label[note_filter]);
                serial_write("\n");
                log_dlg_dir();
                log_dlg_features();
                return;
            }
        }
        /* Folder tree on the left: click a row to navigate there. */
        if(mx>=dx+8 && mx<dx+140){
            int th=dy+118;
            for(int i=0;i<note_tree_count;i++){
                int ry=th+i*14;
                if(my>=ry && my<ry+14){
                    if(note_tree_full[i][0]=='@'){
                        if(note_tree_full[i][1]=='n'){
                            dlg_place=2;
                            serial_write("notewin: dialog nav network shares=0\n");
                            return;
                        }
                        dlg_goto("/");
                        dlg_place=1;
                        serial_write("notewin: dialog nav pc /\n");
                        return;
                    }
                    dlg_goto(note_tree_full[i]);
                    serial_write("notewin: dialog tree ");
                    serial_write(note_tree_full[i]);
                    serial_write("\n");
                    return;
                }
            }
        }
        int by=dy+dh-28;
        int okx=dx+dw-176, cx=dx+dw-88;
        if(mx>=okx && mx<okx+82 && my>=by && my<by+22){ dlg_accept(); return; }
        if(mx>=cx && mx<cx+82 && my>=by && my<by+22){ dlg=DLG_NONE; return; }
        int ly=dy+118;
        int maxrows=(dh-118-48)/14; if(maxrows<1) maxrows=1;
        for(int i=0;i<dlg_count && i<maxrows;i++){
            int ry=ly+i*14;
            if(mx>=dx+146 && mx<dx+dw-8 && my>=ry && my<ry+14){
                dlg_select_row(i);
                if(dlg_entry_dir[i]){
                    if((dlg_entry_full[i][0]=='C' || dlg_entry_full[i][0]=='c') && dlg_entry_full[i][1]==':'){
                        dlg_goto("/");
                    } else dlg_goto(dlg_entry_full[i]);
                } else {
                    int j=0;
                    while(dlg_entry_name[i][j] && j<127){ dlg_path[j]=dlg_entry_name[i][j]; j++; }
                    dlg_path[j]='\0'; dlg_len=j;
                    serial_write("notewin: dialog select ");
                    serial_write(dlg_entry_name[i]);
                    serial_write("\n");
                }
                return;
            }
        }
        return;
    }

    if(dlg==DLG_GOTO){
        int dx=wx+10, dy=wy+30;
        int by=dy+82, bh=24;
        if(mx>=dx+8 && mx<dx+88 && my>=by && my<by+bh){ goto_apply(); return; }
        if(mx>=dx+96 && mx<dx+176 && my>=by && my<by+bh){ dlg=DLG_NONE; return; }
        return;
    }
    if(dlg==DLG_FIND||dlg==DLG_REPLACE){
        int dx=wx+10, dy=wy+30, dw=ww-20;
        if(mx>=dx+80 && mx<dx+dw-10 && my>=dy+26 && my<dy+44){ find_focus=0; return; }
        if(dlg==DLG_REPLACE && mx>=dx+80 && mx<dx+dw-10 && my>=dy+48 && my<dy+66){ find_focus=1; return; }
        if(my>=dy+112 && my<dy+132){
            if(mx>=dx+4 && mx<dx+170){
                find_match_case=!find_match_case;
                serial_write("notewin: find case "); serial_write_dec((uint64_t)find_match_case); serial_write("\n");
                return;
            }
            if(mx>=dx+178 && mx<dx+320){
                find_whole_word=!find_whole_word;
                serial_write("notewin: find word "); serial_write_dec((uint64_t)find_whole_word); serial_write("\n");
                return;
            }
        }
        int by=dy+82, bh=24;
        if(dlg==DLG_FIND){
            if(mx>=dx+8 && mx<dx+118 && my>=by && my<by+bh){ do_find(); return; }
            if(mx>=dx+126 && mx<dx+206 && my>=by && my<by+bh){ note_close_find_dialog(); return; }
        } else {
            if(mx>=dx+8 && mx<dx+98 && my>=by && my<by+bh){ do_replace_one(); return; }
            if(mx>=dx+106 && mx<dx+226 && my>=by && my<by+bh){ do_replace_all(); return; }
            if(mx>=dx+234 && mx<dx+314 && my>=by && my<by+bh){ note_close_find_dialog(); return; }
        }
        return;
    }

    /* tab bar click: tab label switches, the x closes, the + opens one. */
    if(my >= wy+24 && my < wy+46){
        int h = wc_note_tab_hit(wx, wy, ww, ntab, mx, my);
        if(h>=0) tab_switch(h);
        else if(h==WC_NOTE_TAB_PLUS) tab_new();
        else if(h<=WC_NOTE_TAB_CLOSE_BASE) tab_close_request(WC_NOTE_TAB_CLOSE_BASE - h);
        return;
    }
    /* text area click -> place caret */
    if(my >= wy+wh-22) return;
    rebuild_vlines(ww-8);
    int line_h=n_line_h();
    int y0 = wy+50;
    int clicked_vline = (my - y0)/line_h + scroll;
    if(clicked_vline<0) clicked_vline=0;
    if(clicked_vline >= vcount) clicked_vline = vcount-1;
    /* column by measured width (C++ layout engine, scaled font measure) */
    int col = wc_note_caret_col(buf + vstart[clicked_vline], vlen[clicked_vline],
                                mx - (wx+6), font_sel, zoom_pct);
    caret = vstart[clicked_vline] + col;
    if(caret > buf_len) caret = buf_len;
    sel_anchor = -1;
    caret_show_until = (unsigned)timer_ticks() + 500;
}

void notewin_draw(int x,int y,int w,int h){
    if(!active) return;
    note_autosave_tick();
    esc_timeout_check();
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x,y,w,h,N_BG);
    /* Menu bar: Fluent compact row with rounded hover and accent underline.
     * Geometry and hit zones come from the C++ layout engine. */
    int by=y+2;
    gfx_fill(x,by,w,22,N_BAR);
    for(int i=0;i<wc_note_ribbon_count();i++){
        struct wc_note_rect r;
        if(!wc_note_ribbon_rect(x,y,i,&r)) continue;
        int hot = mx>=r.x && mx<r.x+r.w && my>=r.y && my<r.y+r.h;
        int opened = (i==6 && font_menu) || (i==7 && format_menu);
        if (opened) gfx_round_rect(r.x,r.y+1,r.w,20,4,w11_accent_soft());
        else if (hot) gfx_round_rect(r.x,r.y+1,r.w,20,4,w11_hover());
        gfx_text_ui(r.x+4,r.y+4,wc_note_ribbon_label(i),opened?w11_accent():N_INK);
        if (opened) gfx_fill(r.x+6,r.y+20,r.w-12,2,w11_accent());
    }
    w11_separator(x,by+22,w);
    /* Tab strip: rounded tabs, active card lifted on the Mica bar. */
    gfx_fill(x,y+24,w,22,N_TAB);
    {
        for(int i=0;i<ntab;i++){
            struct wc_note_rect r;
            if(!wc_note_tab_rect(x,y,w,ntab,i,&r)) continue;
            int active_tab=(i==curtab);
            int hot = mx>=r.x && mx<r.x+r.w && my>=y+24 && my<y+46;
            if (active_tab) w11_box(r.x,r.y,r.w,r.h,6,N_FIELD,N_EDGE);
            else if (hot) gfx_round_rect(r.x,r.y,r.w,r.h,6,w11_hover());
            if (active_tab) gfx_fill(r.x+2,r.y,r.w-4,2,w11_accent());
            char tl[64];
            tab_label(i,tl,sizeof tl);
            gfx_text_ui_ellipsis(r.x+8,r.y+4,tl,r.w-26,active_tab?N_INK:w11_muted());
            gfx_text_ui(r.x+r.w-14,r.y+4,"\xC3\x97",active_tab?N_INK:N_MUTED);
        }
        struct wc_note_rect pr;
        if(wc_note_plus_fits(x,y,w,ntab) && wc_note_plus_rect(x,y,w,ntab,&pr)){
            int hot = mx>=pr.x && mx<pr.x+pr.w && my>=pr.y && my<pr.y+pr.h;
            if (hot) gfx_round_rect(pr.x,pr.y,pr.w,pr.h,5,w11_hover());
            gfx_text_ui(pr.x+9,pr.y+4,"+",w11_accent());
        }
    }
    /* Editor surface: rounded field with Fluent border. */
    int tx=x+4, ty=y+50, tw=w-8, th=h-54-22;
    if (th < 10) th = 10;
    w11_box(tx,ty,tw,th,6,N_FIELD,N_EDGE);
    int line_h=n_line_h();
    int lines_per_page = th/line_h;
    rebuild_vlines(tw-4);
    ensure_visible(th);
    int yy=ty+2;
    int drawn=0;
    int show_caret = (timer_ticks() < caret_show_until) || ((timer_ticks()/40)%2==0);
    int sel_s = sel_start(), sel_e = sel_end();
    int has_s = sel_anchor>=0 && sel_anchor!=caret;
    for(int vi=scroll; vi<vcount && drawn<lines_per_page; vi++){
        int start=vstart[vi];
        int len=vlen[vi];
        int xx=tx+2;
        for(int k=0;k<len;k++){
            int idx=start+k;
            char c=buf[idx];
            /* highlight find match */
            int ismatch = (find_match>=0 && idx>=find_match && idx<find_match+find_len);
            int insel = has_s && idx>=sel_s && idx<sel_e;
            char s[2]={c>=32?c:' ',0};
            int cw = n_char_w(c);
            if(insel){ gfx_fill(xx,yy,cw,line_h,gfx_rgb(0x99,0xC8,0xF0)); }
            else if(ismatch){ gfx_fill(xx,yy,cw,line_h,gfx_rgb(0xFF,0xEB,0x3B)); }
            if(c>=32) n_draw_text(xx,yy,s,N_INK);
            xx+=cw;
        }
        /* caret */
        /* caret visual line */
        int caret_vi=0; for(int k=0;k<vcount;k++) if(vstart[k]<=caret && caret<=vstart[k]+vlen[k]) caret_vi=k;
        if(show_caret && caret>=start && caret<=start+len && vi==caret_vi){
            /* compute x position of caret */
            int cx=tx+2;
            for(int k=0;k<caret-start;k++){
                char c=buf[start+k];
                cx += n_char_w(c);
            }
            gfx_fill(cx,yy,2,line_h,N_INK);
        }
        yy+=line_h; drawn++;
    }
    (void)0;
    if(print_preview){
        int dx=x+30, dy=y+36, dw=w-60, dh=h-72;
        if(dx<x+4) dx=x+4;
        if(dy<y+4) dy=y+4;
        gfx_fill(dx,dy,dw,dh,gfx_rgb(0xE8,0xE8,0xE8));
        gfx_frame(dx,dy,dw,dh,N_EDGE);
        gfx_fill(dx,dy,dw,24,gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(dx+8,dy+6,"Apercu avant impression",gfx_rgb(0xFF,0xFF,0xFF));
        /* page sheet */
        int sx=dx+24, sy=dy+38, sw=dw-48, sh=dh-82;
        if(sw<100) sw=100;
        gfx_fill(sx,sy,sw,sh,gfx_rgb(0xFF,0xFF,0xFF));
        gfx_frame(sx,sy,sw,sh,N_EDGE);
        char date[40]; note_date_str(date,sizeof date);
        char hdr[160]; int hn=0;
        note_append(hdr,&hn,(int)sizeof hdr,"WindClone - Bloc-notes | ");
        note_append(hdr,&hn,(int)sizeof hdr,has_file && filename[0] ? filename : "sans_titre.txt");
        note_append(hdr,&hn,(int)sizeof hdr," | ");
        note_append(hdr,&hn,(int)sizeof hdr,date);
        hdr[hn]='\0';
        gfx_text_ui_ellipsis(sx+8,sy+8,hdr,sw-16,gfx_rgb(0x55,0x55,0x55));
        gfx_fill(sx+8,sy+24,sw-16,1,N_EDGE);
        static int ps[512], pl[512];
        int nl = note_print_lines(ps,pl,512);
        int first = preview_page*16, last = first+16;
        if(last>nl) last=nl;
        int yy2=sy+32;
        for(int li=first; li<last; li++){
            char line[80]; int ln2=0;
            for(int k=0;k<pl[li] && ln2<78;k++){ char c=buf[ps[li]+k]; line[ln2++]=(c=='\t')?' ':c; }
            line[ln2]='\0';
            gfx_text_ui_ellipsis(sx+8,yy2,line,sw-16,N_INK);
            yy2+=14;
        }
        gfx_fill(sx+8,sy+sh-22,sw-16,1,N_EDGE);
        char ftr[96]; int fn2=0;
        note_append(ftr,&fn2,(int)sizeof ftr,"Page ");
        note_append_num(ftr,&fn2,(int)sizeof ftr,preview_page+1);
        note_append(ftr,&fn2,(int)sizeof ftr,"/");
        note_append_num(ftr,&fn2,(int)sizeof ftr,preview_pages);
        note_append(ftr,&fn2,(int)sizeof ftr," - ");
        note_append(ftr,&fn2,(int)sizeof ftr,date);
        ftr[fn2]='\0';
        gfx_text_ui_ellipsis(sx+8,sy+sh-18,ftr,sw-16,gfx_rgb(0x55,0x55,0x55));
        char pr[160]; int pn2=0;
        note_append(pr,&pn2,(int)sizeof pr,"Imprimante par defaut : ");
        note_append(pr,&pn2,(int)sizeof pr,printer_names[printer_sel]);
        pr[pn2]='\0';
        gfx_text_ui_ellipsis(dx+10,dy+dh-58,pr,dw-20,N_INK);
        int by=dy+dh-34;
        gfx_fill(dx+10,by,60,24,N_BTN); gfx_frame(dx+10,by,60,24,N_EDGE);
        gfx_text_ui(dx+18,by+6,"<",N_INK);
        gfx_fill(dx+80,by,60,24,N_BTN); gfx_frame(dx+80,by,60,24,N_EDGE);
        gfx_text_ui(dx+88,by+6,">",N_INK);
        gfx_fill(dx+dw-430,by,120,24,N_BTN); gfx_frame(dx+dw-430,by,120,24,N_EDGE);
        gfx_text_ui(dx+dw-420,by+6,"Imprimante",N_INK);
        gfx_fill(dx+dw-300,by,110,24,gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(dx+dw-288,by+6,"Imprimer",gfx_rgb(0xFF,0xFF,0xFF));
        gfx_fill(dx+dw-180,by,100,24,N_BTN); gfx_frame(dx+dw-180,by,100,24,N_EDGE);
        gfx_text_ui(dx+dw-160,by+6,"Fermer",N_INK);
        return;
    }
    /* dialogs */
    if(dlg==DLG_CLOSE){
        int dw=460, dh=170;
        int dx=x+(w-dw)/2, dy=y+(h-dh)/2;
        if(dx<x+4) dx=x+4;
        if(dy<y+4) dy=y+4;
        gfx_blend_rect(x,y,w,h,gfx_rgb(0,0,0),70);
        w11_dialog(dx,dy,dw,dh,8,N_DIALOG,N_EDGE);
        gfx_text_ui_bold(dx+18,dy+18,tr("dlg_save_changes"),N_INK);
        gfx_text_ui_ellipsis(dx+18,dy+48,
            tab_close_pending?tr("dlg_close_modified_tab"):tr("dlg_changes_lost"),
            dw-36,N_INK);
        int by=dy+dh-42, bx=dx+dw-12-372;
        int bh=(my>=by && my<by+30);
        w11_button_focus(bx,by,100,30,tr("dlg_save"),bh && mx>=bx && mx<bx+100,1,1,close_focus==0);
        w11_button_focus(bx+108,by,164,30,tr("dlg_dont_save"),bh && mx>=bx+108 && mx<bx+272,0,1,close_focus==1);
        w11_button_focus(bx+280,by,92,30,tr("cancel"),bh && mx>=bx+280 && mx<bx+372,0,1,close_focus==2);
    }
    if(dlg==DLG_OPEN||dlg==DLG_SAVEAS){
        int dx=x+10, dy=y+30, dw=w-20, dh=h-40;
        uint32_t acc=gfx_rgb(0x00,0x78,0xD4);
        gfx_fill(dx,dy,dw,dh,N_DIALOG);
        gfx_frame(dx,dy,dw,dh,N_EDGE);
        gfx_text_ui(dx+8,dy+8, dlg==DLG_OPEN?tr("dlg_open"):tr("dlg_save_as"), N_INK);
        if(dlg_overwrite) gfx_text_ui(dx+dw-168,dy+8,"Remplacer ? (O/N)",gfx_rgb(0xC0,0x00,0x00));
        /* Address bar: shows the current folder, or what the user typed. */
        gfx_fill(dx+8,dy+28,dw-16,20,N_FIELD);
        gfx_frame(dx+8,dy+28,dw-16,20,dlg_path[0]?acc:N_EDGE);
        gfx_text_ui(dx+12,dy+31,tr("dlg_address"),N_MUTED);
        {
            const char *aval=dlg_path[0]?dlg_path:dlg_dir;
            uint32_t acol=dlg_path[0]?N_INK:acc;
            gfx_text_ui(dx+58,dy+31,aval,acol);
            if(dlg_path[0]) gfx_fill(dx+58+gfx_text_ui_width(dlg_path),dy+30,1,16,N_INK);
        }
        /* Remonter button */
        gfx_fill(dx+8,dy+52,84,22,N_BTN);
        gfx_frame(dx+8,dy+52,84,22,N_EDGE);
        gfx_text_ui(dx+16,dy+57,tr("dlg_up"),N_INK);
        /* Nouveau dossier button */
        gfx_fill(dx+96,dy+52,120,22,N_BTN);
        gfx_frame(dx+96,dy+52,120,22,N_EDGE);
        gfx_text_ui(dx+102,dy+57,tr("dlg_new_folder"),N_INK);
        if(dlg==DLG_SAVEAS){
            gfx_fill(dx+230,dy+52,60,22,save_ansi==0?acc:N_BTN);
            gfx_frame(dx+230,dy+52,60,22,N_EDGE);
            gfx_text_ui(dx+240,dy+57,"UTF-8",save_ansi==0?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
            gfx_fill(dx+294,dy+52,50,22,save_ansi==1?acc:N_BTN);
            gfx_frame(dx+294,dy+52,50,22,N_EDGE);
            gfx_text_ui(dx+303,dy+57,"ANSI",save_ansi==1?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
            gfx_fill(dx+356,dy+52,56,22,save_crlf?acc:N_BTN);
            gfx_frame(dx+356,dy+52,56,22,N_EDGE);
            gfx_text_ui(dx+365,dy+57,"CRLF",save_crlf?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
            gfx_fill(dx+416,dy+52,44,22,save_crlf?N_BTN:acc);
            gfx_frame(dx+416,dy+52,44,22,N_EDGE);
            gfx_text_ui(dx+427,dy+57,"LF",save_crlf?N_INK:gfx_rgb(0xFF,0xFF,0xFF));
            gfx_fill(dx+470,dy+52,72,22,save_ansi==2?acc:N_BTN);
            gfx_frame(dx+470,dy+52,72,22,N_EDGE);
            gfx_text_ui(dx+476,dy+57,"UTF-8 BOM",save_ansi==2?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
            gfx_fill(dx+546,dy+52,72,22,save_ansi==3?acc:N_BTN);
            gfx_frame(dx+546,dy+52,72,22,N_EDGE);
            gfx_text_ui(dx+553,dy+57,"UTF-16 LE",save_ansi==3?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
        } else {
            gfx_text_ui(dx+230,dy+57,tr("dlg_places"),N_MUTED);
        }
        /* Type filters */
        gfx_text_ui(dx+8,dy+79,tr("dlg_type"),N_MUTED);
        for(int i=0;i<NOTE_FILTER_N;i++){
            int fx=dx+52+i*116;
            int on=(i==note_filter);
            gfx_fill(fx,dy+76,112,18,on?acc:N_BTN);
            gfx_frame(fx,dy+76,112,18,N_EDGE);
            gfx_text_ui(fx+6,dy+79,note_filter_label[i],on?gfx_rgb(0xFF,0xFF,0xFF):N_INK);
        }
        /* Folder tree and file list side by side. */
        int ly=dy+102;
        int maxrows=(dh-102-48-18)/14; if(maxrows<1) maxrows=1;
        gfx_fill(dx+6,ly-2,134,maxrows*14+22,N_FIELD);
        gfx_frame(dx+6,ly-2,134,maxrows*14+22,N_EDGE);
        gfx_text_ui(dx+12,ly+2,tr("dlg_nav_tree"),N_MUTED);
        int th=ly+18;
        for(int i=0;i<note_tree_count && i<maxrows;i++){
            int ry=th+i*14;
            if(note_tree_full[i][0]!='@' && strcmp(note_tree_full[i],dlg_dir)==0) gfx_fill(dx+8,ry-1,130,14,N_SEL);
            gfx_text_ui(dx+12,ry,note_tree_name[i],N_INK);
        }
        gfx_fill(dx+144,ly-2,dw-150,maxrows*14+22,N_FIELD);
        gfx_frame(dx+144,ly-2,dw-150,maxrows*14+22,N_EDGE);
        int lw=dw-150, lx=dx+144;
        int have_cols=(lw>420);
        int ctype=lx+(have_cols?210:lw);
        int csize=dx+dw-10;
        gfx_text_ui(dx+150,ly+2,tr("dlg_col_name"),N_MUTED);
        if(have_cols){
            gfx_text_ui(ctype,ly+2,tr("dlg_col_type"),N_MUTED);
            int szw=gfx_text_ui_width(tr("dlg_col_size"));
            gfx_text_ui(csize-szw,ly+2,tr("dlg_col_size"),N_MUTED);
        }
        for(int i=0;i<dlg_count && i<maxrows;i++){
            int ry=th+i*14;
            if(i==dlg_sel) gfx_fill(dx+146,ry-1,dw-154,14,N_SEL);
            char label[80]; int li=0;
            if(dlg_entry_dir[i]){ label[li++]='['; }
            for(int k=0;dlg_entry_name[i][k]&&li<76;k++) label[li++]=dlg_entry_name[i][k];
            if(dlg_entry_dir[i]){ label[li++]=']'; }
            label[li]='\0';
            if(have_cols){
                gfx_text_ui_ellipsis(dx+150,ry,label,ctype-dx-156,N_INK);
                gfx_text_ui_ellipsis(ctype,ry,note_kind_label(dlg_entry_name[i],dlg_entry_dir[i]),csize-gfx_text_ui_width(tr("dlg_col_size"))-ctype-6,N_MUTED);
                char sz[24]; note_size_str(dlg_entry_full[i],dlg_entry_dir[i],sz,sizeof sz);
                if(sz[0]) gfx_text_ui(csize-gfx_text_ui_width(sz),ry,sz,N_MUTED);
            } else {
                gfx_text_ui(dx+150,ry,label,N_INK);
            }
        }
        if(dlg_count==0) gfx_text_ui(dx+150,th,tr("dlg_empty"),N_MUTED);
        if(dlg_place==2){
            const char *nv=tr("dlg_nav_network");
            const char *nd=tr("dlg_nav_network_desc");
            int nx=dx+8;
            gfx_text_ui(nx,dy+dh-43,nv,N_INK);
            nx+=gfx_text_ui_width(nv)+6;
            gfx_text_ui_ellipsis(nx,dy+dh-43,nd,dw-16-(nx-dx),N_MUTED);
        } else {
            gfx_text_ui(dx+8,dy+dh-43,tr("dlg_hint"),N_MUTED);
        }
        int by=dy+dh-28;
        int okx=dx+dw-176, cx=dx+dw-88;
        gfx_fill(okx,by,82,22,acc);
        gfx_text_ui(okx+12,by+5,dlg==DLG_OPEN?tr("dlg_open"):tr("dlg_save"),gfx_rgb(0xFF,0xFF,0xFF));
        gfx_fill(cx,by,82,22,N_BTN); gfx_frame(cx,by,82,22,N_EDGE);
        gfx_text_ui(cx+16,by+5,tr("cancel"),N_INK);
    }
    if(dlg==DLG_GOTO){
        int dx=x+10, dy=y+30, dw=w-20, dh=124;
        gfx_fill(dx,dy,dw,dh,N_DIALOG);
        gfx_frame(dx,dy,dw,dh,N_EDGE);
        gfx_text_ui(dx+8,dy+8,"Aller a la ligne",N_INK);
        int cl,cc; note_status_caret(&cl,&cc);
        int tl=0,tw=0,tc=0; note_stats(&tl,&tw,&tc);
        char info[64]; int ii=0;
        const char *p1="Ligne actuelle : "; for(int k=0;p1[k];k++) info[ii++]=p1[k];
        ii=sb_num(info,ii,cl,(int)sizeof info);
        const char *p2=" / "; for(int k=0;p2[k];k++) info[ii++]=p2[k];
        ii=sb_num(info,ii,tl,(int)sizeof info); info[ii]='\0';
        gfx_text_ui(dx+dw-14-gfx_text_ui_width(info),dy+8,info,N_MUTED);
        gfx_text_ui(dx+8,dy+28,"Numero de ligne :",N_INK);
        gfx_fill(dx+138,dy+26,dw-148,18,gfx_rgb(0xFF,0xFF,0xFF));
        gfx_frame(dx+138,dy+26,dw-148,18,gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(dx+142,dy+28,goto_buf,N_INK);
        gfx_fill(dx+142+gfx_text_ui_width(goto_buf),dy+28,1,14,N_INK);
        int by=dy+82;
        gfx_fill(dx+8,by,80,24,gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(dx+26,by+6,"Aller",gfx_rgb(0xFF,0xFF,0xFF));
        gfx_fill(dx+96,by,80,24,N_BTN); gfx_frame(dx+96,by,80,24,N_EDGE);
        gfx_text_ui(dx+106,by+6,"Annuler",N_INK);
        gfx_text_ui(dx+8,dy+dh-20,"Entree: aller a la ligne  Esc: fermer",N_MUTED);
    }
    if(dlg==DLG_FIND||dlg==DLG_REPLACE){
        int dx=x+10, dy=y+30, dw=w-20, dh=176;
        gfx_fill(dx,dy,dw,dh,N_DIALOG);
        gfx_frame(dx,dy,dw,dh,N_EDGE);
        gfx_text_ui(dx+8,dy+8, dlg==DLG_FIND?"Rechercher":"Remplacer", N_INK);
        int occ = find_count();
        char cnt[48]; int ci=0;
        if(occ==0){ const char *z="0 occurrence"; while(z[ci]){cnt[ci]=z[ci];ci++;} }
        else {
            char t[16]; int ti=0, v=occ;
            if(v==0) t[ti++]='0';
            while(v>0){ t[ti++]=(char)('0'+v%10); v/=10; }
            while(ti>0) cnt[ci++]=t[--ti];
            const char *suf=occ>1?" occurrences":" occurrence";
            for(int k=0;suf[k];k++) cnt[ci++]=suf[k];
        }
        cnt[ci]='\0';
        gfx_text_ui(dx+dw-14-gfx_text_ui_width(cnt),dy+8,cnt,gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(dx+8,dy+28,"Chercher:",N_INK);
        gfx_fill(dx+80,dy+26,dw-90,18,find_focus==0?gfx_rgb(0xFF,0xFF,0xFF):N_FIELD);
        gfx_frame(dx+80,dy+26,dw-90,18,find_focus==0?gfx_rgb(0x00,0x78,0xD4):N_EDGE);
        gfx_text_ui(dx+84,dy+28,find_text,N_INK);
        if(dlg==DLG_REPLACE){
            gfx_text_ui(dx+8,dy+50,"Remplacer:",N_INK);
            gfx_fill(dx+80,dy+48,dw-90,18,find_focus==1?gfx_rgb(0xFF,0xFF,0xFF):N_FIELD);
            gfx_frame(dx+80,dy+48,dw-90,18,find_focus==1?gfx_rgb(0x00,0x78,0xD4):N_EDGE);
            gfx_text_ui(dx+84,dy+50,repl_text,N_INK);
        }
        int by=dy+82;
        if(dlg==DLG_FIND){
            gfx_fill(dx+8,by,110,24,gfx_rgb(0x00,0x78,0xD4));
            gfx_text_ui(dx+14,by+6,"Rechercher suivant",gfx_rgb(0xFF,0xFF,0xFF));
            gfx_fill(dx+126,by,80,24,N_BTN); gfx_frame(dx+126,by,80,24,N_EDGE);
            gfx_text_ui(dx+136,by+6,"Fermer",N_INK);
        } else {
            gfx_fill(dx+8,by,90,24,gfx_rgb(0x00,0x78,0xD4));
            gfx_text_ui(dx+16,by+6,"Remplacer",gfx_rgb(0xFF,0xFF,0xFF));
            gfx_fill(dx+106,by,120,24,N_BTN); gfx_frame(dx+106,by,120,24,N_EDGE);
            gfx_text_ui(dx+114,by+6,"Remplacer tout",N_INK);
            gfx_fill(dx+234,by,80,24,N_BTN); gfx_frame(dx+234,by,80,24,N_EDGE);
            gfx_text_ui(dx+246,by+6,"Fermer",N_INK);
        }
        /* Options: respect de la casse et mot entier. */
        int oy=dy+114;
        gfx_fill(dx+8,oy,14,14,N_FIELD); gfx_frame(dx+8,oy,14,14,N_EDGE);
        if(find_match_case) gfx_fill(dx+11,oy+3,8,8,N_INK);
        gfx_text_ui(dx+28,oy,"Respecter la casse",N_INK);
        gfx_fill(dx+182,oy,14,14,N_FIELD); gfx_frame(dx+182,oy,14,14,N_EDGE);
        if(find_whole_word) gfx_fill(dx+185,oy+3,8,8,N_INK);
        gfx_text_ui(dx+202,oy,"Mot entier",N_INK);
        if(dlg==DLG_REPLACE){
            char rc[40]; int ri=0;
            const char *rp="Remplacements : ";
            for(int k=0;rp[k];k++) rc[ri++]=rp[k];
            char t[16]; int ti=0, v=repl_count;
            if(v==0) t[ti++]='0';
            while(v>0){ t[ti++]=(char)('0'+v%10); v/=10; }
            while(ti>0) rc[ri++]=t[--ti];
            rc[ri]='\0';
            gfx_text_ui(dx+8,dy+136,rc,gfx_rgb(0x00,0x78,0xD4));
        }
        gfx_text_ui(dx+8,dy+dh-20,"Entree: suivant/remplacer  Tab: champ  Esc: fermer",N_MUTED);
    }
    if(font_menu){
        struct wc_note_rect mr;
        wc_note_font_menu_rect(x,y,&mr);
        w11_panel(mr.x,mr.y,mr.w,mr.h,8);
        for(int i=0;i<3;i++){
            int iy=mr.y+4+i*24;
            if(i==font_sel) gfx_round_rect(mr.x+4,iy,mr.w-8,22,4,N_SEL);
            gfx_text_ui(mr.x+12,iy+5,font_names[i],i==font_sel?w11_accent():N_INK);
        }
    }
    if(format_menu){
        struct wc_note_rect mr;
        wc_note_format_menu_rect(x,y,&mr);
        w11_panel(mr.x,mr.y,mr.w,mr.h,8);
        w11_box(mr.x+10,mr.y+9,14,14,3,N_FIELD,N_EDGE);
        if(wrap) gfx_round_rect(mr.x+13,mr.y+12,8,8,2,w11_accent());
        gfx_text_ui(mr.x+32,mr.y+9,"Retour automatique a la ligne",N_INK);
    }
    /* Status bar: line, column and encoding of the caret. */
    {
        int sy = y + h - 22;
        gfx_fill(x, sy, w, 22, N_BAR);
        w11_separator(x, sy, w);
        gfx_round_rect(x + 4, sy, 3, 22, 1, w11_accent_soft());
        int ln, col;
        note_status_caret(&ln, &col);
        if (!status_logged || ln != status_last_line || col != status_last_col) {
            status_logged = 1;
            status_last_line = ln;
            status_last_col = col;
            serial_write("notewin: status line ");
            serial_write_dec((uint64_t)ln);
            serial_write(" col ");
            serial_write_dec((uint64_t)col);
            serial_write(" encoding UTF-8\n");
        }
        int slines, swords, schars;
        note_stats(&slines, &swords, &schars);
        if (!status_logged || slines != status_last_lines ||
            swords != status_last_words || schars != status_last_chars) {
            status_last_lines = slines;
            status_last_words = swords;
            status_last_chars = schars;
            serial_write("notewin: stats lines=");
            serial_write_dec((uint64_t)slines);
            serial_write(" words=");
            serial_write_dec((uint64_t)swords);
            serial_write(" chars=");
            serial_write_dec((uint64_t)schars);
            serial_write("\n");
        }
        char sb[160]; int sn = 0;
        sn = sb_put(sb, sn, "Ligne ", (int)sizeof sb);
        sn = sb_num(sb, sn, ln, (int)sizeof sb);
        sn = sb_put(sb, sn, ", Col ", (int)sizeof sb);
        sn = sb_num(sb, sn, col, (int)sizeof sb);
        sn = sb_put(sb, sn, " | Lignes ", (int)sizeof sb);
        sn = sb_num(sb, sn, slines, (int)sizeof sb);
        sn = sb_put(sb, sn, ", Mots ", (int)sizeof sb);
        sn = sb_num(sb, sn, swords, (int)sizeof sb);
        sn = sb_put(sb, sn, ", Caracteres ", (int)sizeof sb);
        sn = sb_num(sb, sn, schars, (int)sizeof sb);
        gfx_text_ui(x + 8, sy + 4, sb, N_INK);
        if(saved_msg[0] && timer_ticks() < saved_msg_until)
            gfx_text_ui(x + w/2 - gfx_text_ui_width(saved_msg)/2, sy + 4, saved_msg, gfx_rgb(0x10,0x7C,0x10));
        char encbuf[48]; int en = 0;
        const char *epre = "Encodage : ";
        while (*epre && en < 40) encbuf[en++] = *epre++;
        const char *enm = note_enc_name(doc_enc);
        while (*enm && en < 46) encbuf[en++] = *enm++;
        encbuf[en] = '\0';
        gfx_text_ui(x + w - 8 - gfx_text_ui_width(encbuf), sy + 4, encbuf, N_MUTED);
    }
    if (drop_pending) {
        int dx = x + w/4, dy = y + h/3, dw = w/2, dh = 98;
        if (dw < 260) dw = 260;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00), 70);
        gfx_fill(dx, dy, dw, dh, N_DIALOG);
        gfx_frame(dx, dy, dw, dh, N_EDGE);
        gfx_text_ui(dx+8, dy+8, "Remplacer le document non enregistre ?", N_INK);
        gfx_text_ui(dx+8, dy+30, drop_path, N_MUTED);
        gfx_text_ui(dx+8, dy+58, "O/N : remplacer le document ouvert", N_INK);
    }
}
