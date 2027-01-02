/* WindClone — Paint: a windowed drawing canvas with mouse strokes, tools,
 * PNG/BMP/PAINT saving and a navigable file dialog. */
#include <stdint.h>
#include <stddef.h>
#include "paint.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "state.h"
#include "disk.h"
#include "fat.h"
#include "keyboard.h"
#include "timer.h"
#include "i18n.h"
#include "desktop.h"
#include "rtc.h"
#include "pdfout.h"
#include "win11.h"
#include "user/inflate.h"

#define P_BG w11_bg()
#define P_TOOLBAR w11_layer()
#define P_BTN w11_control()
#define P_INK w11_ink()
#define P_MUTED w11_muted()
#define P_EDGE w11_border()
#define P_FIELD w11_field()
#define P_DIALOG w11_card()
#define P_SEL w11_accent_soft()

/* Full-screen captures (1024x768) open at their exact size in Paint. */
#define CW 1024
#define CH 768
#define TOOLBAR 60
#define DLG_MAX 48

static int active = 0;
static uint32_t canvas[CW * CH];
static int img_w = CW, img_h = CH;
static int zoom_pct = 100;
static int size_dlg = 0;
static int size_field = 0;
static char size_buf[2][8];
static int size_len[2];
static int size_fresh[2];
static int size_keep = 1;      /* keep aspect ratio while resizing */
static int size_last_field = 0;
static int color_idx = 0;
static int brush = 2;
static int eraser = 0;
static int tool = 0;   /* 0 pencil 1 line 2 rect 3 circle 4 fill 5 select 6 text 7 pipette */
static int clip_valid = 0;
static int clip_x0, clip_y0, clip_w, clip_h;
static int clip_data_valid = 0;
static int clip_data_x0, clip_data_y0, clip_data_w, clip_data_h;
static int sel_x1, sel_y1, sel_dragging = 0;
static int sel_resizing = 0, sel_rz_handle = -1;
static int sel_moving = 0, sel_move_dx = 0, sel_move_dy = 0;
static int sel_src_x0 = 0, sel_src_y0 = 0;
static uint32_t clip_buf[CW * CH];
static int text_edit = 0;
static int text_x, text_y;
static char text_buf[64];
static int text_len = 0;
static int prev_x = -1, prev_y = -1;
static int was_left = 0;
static int stroke_pixels = 0;
static int paint_dirty = 0;
static int drop_pending = 0;
static int close_pending = 0;
static int close_focus = 0;     /* bouton du dialogue de fermeture : 0 Enregistrer, 1 Ne pas enregistrer, 2 Annuler */
static int close_after_save = 0;
static char drop_path[160];
static int stroking = 0;
static int shape_x0, shape_y0;
static uint32_t shape_backup[CW * CH];
#define UNDO_MAX 4
static uint32_t undo_buf[UNDO_MAX][CW * CH];
static int undo_w[UNDO_MAX], undo_h[UNDO_MAX];
static uint32_t redo_buf[UNDO_MAX][CW * CH];
static int redo_w[UNDO_MAX], redo_h[UNDO_MAX];
static int undo_n = 0;
static int redo_n = 0;
static uint32_t sample_color = 0;
static int color_sampled = 0;
static const uint32_t COLORS[8] = {
    0x000000, 0xFF0000, 0x00AA00, 0x0000FF,
    0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFFFFFF
};
static uint32_t cur_color(void) {
    return color_sampled ? sample_color : COLORS[color_idx];
}
static const char *tool_name(int t) {
    return t == 1 ? "line" : t == 2 ? "rect" : t == 3 ? "circle" :
           t == 4 ? "fill" : t == 5 ? "select" : t == 6 ? "text" :
           t == 7 ? "pipette" : "pencil";
}
static void undo_push(void) {
    if (tool == 0 && eraser) { /* eraser stroke still gets an undo slot */ }
    int us = undo_n % UNDO_MAX;
    for (int i = 0; i < CW * CH; i++) undo_buf[us][i] = canvas[i];
    undo_w[us] = img_w; undo_h[us] = img_h;
    undo_n++;
    if (undo_n > 100000) undo_n = UNDO_MAX;
    redo_n = 0;   /* a new edit discards the redo branch */
}
static void undo_apply(void) {
    if (undo_n <= 0) { serial_write("paint: undo empty\n"); return; }
    int rs = redo_n % UNDO_MAX;
    for (int i = 0; i < CW * CH; i++) redo_buf[rs][i] = canvas[i];
    redo_w[rs] = img_w; redo_h[rs] = img_h;
    redo_n++;
    if (redo_n > 100000) redo_n = UNDO_MAX;
    undo_n--;
    int us = undo_n % UNDO_MAX;
    for (int i = 0; i < CW * CH; i++) canvas[i] = undo_buf[us][i];
    img_w = undo_w[us]; img_h = undo_h[us];
    serial_write("paint: undo remaining ");
    serial_write_dec((uint64_t)undo_n);
    serial_write("\n");
    serial_write("paint: undo " );
    serial_write_dec((uint64_t)undo_n);
    serial_write(" left\n");
}
static void redo_apply(void) {
    if (redo_n <= 0) { serial_write("paint: redo empty\n"); return; }
    redo_n--;
    int rs = redo_n % UNDO_MAX;
    int us = undo_n % UNDO_MAX;
    for (int i = 0; i < CW * CH; i++) undo_buf[us][i] = canvas[i];
    undo_w[us] = img_w; undo_h[us] = img_h;
    undo_n++;
    if (undo_n > 100000) undo_n = UNDO_MAX;
    for (int i = 0; i < CW * CH; i++) canvas[i] = redo_buf[rs][i];
    img_w = redo_w[rs]; img_h = redo_h[rs];
    serial_write("paint: redo remaining ");
    serial_write_dec((uint64_t)redo_n);
    serial_write("\n");
    serial_write("paint: redo ");
    serial_write_dec((uint64_t)redo_n);
    serial_write(" left\n");
}
static void flood_fill(int x, int y) {
    if (x < 0 || y < 0 || x >= img_w || y >= img_h) return;
    uint32_t target = canvas[y * CW + x];
    uint32_t col = eraser ? 0xFFFFFF : cur_color();
    if (target == col) { serial_write("paint: fill 0 pixels\n"); return; }
    static int stx[CW * CH], sty[CW * CH];
    int sp = 0;
    stx[sp] = x; sty[sp] = y; sp++;
    int changed = 0;
    while (sp > 0) {
        sp--;
        int px = stx[sp], py = sty[sp];
        if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
        if (canvas[py * CW + px] != target) continue;
        canvas[py * CW + px] = col;
        changed++;
        if (sp + 4 < CW * CH) {
            stx[sp] = px + 1; sty[sp] = py; sp++;
            stx[sp] = px - 1; sty[sp] = py; sp++;
            stx[sp] = px; sty[sp] = py + 1; sp++;
            stx[sp] = px; sty[sp] = py - 1; sp++;
        }
    }
    serial_write("paint: fill ");
    serial_write_dec((uint64_t)changed);
    serial_write(" pixels\n");
}
static void tool_select(int t) {
    if (t < 0 || t > 7) return;
    if (t != 6) text_edit = 0;
    tool = t;
    if (t == 0 || t == 4) { /* keep eraser state for pencil/fill */ }
    serial_write("paint: tool ");
    serial_write(tool_name(t));
    serial_write("\n");
}

/* file state */
static char filename[128];
static int  filename_len = 0;
static int  has_file = 0;

/* file dialog: 0=none 1=saveas 2=open */
static int dialog = 0;
static int dlg_overwrite = 0;
static char dlg_overwrite_target[160];
static char dlg_dir[128] = "/Users/user";
static char dlg_buf[128];
static int  dlg_len = 0;
static int  dlg_sel = 0;
static int  dlg_place = 0; /* 1 Ce PC, 2 Voisinage réseau */
static int  dlg_count = 0;
static char dlg_names[DLG_MAX][64];
static char dlg_full[DLG_MAX][128];
static int  dlg_isdir[DLG_MAX];
#define PNT_FILTER_N 4
static const char *const pnt_filter_label[PNT_FILTER_N] = { "Images", "PNG", "BMP", "Tous" };
static int pnt_filter = 0;
#define PNT_TREE_MAX 14
static char pnt_tree_name[PNT_TREE_MAX][40];
static char pnt_tree_full[PNT_TREE_MAX][128];
static int pnt_tree_count = 0;

static int  esc_state = 0, esc_num = 0, esc_mod = 0;
static uint64_t esc_tick = 0;

static void canvas_clear(void) {
    for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
}

static void img_clear_outside(void) {
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++)
            if (x >= img_w || y >= img_h) canvas[y * CW + x] = 0xFFFFFF;
}

/* Rogner sur la selection : la zone selectionnee devient toute l'image. */
static void crop_to_selection(void)
{
    if (!clip_valid || clip_w <= 0 || clip_h <= 0) { serial_write("paint: crop empty\n"); return; }
    int sx = clip_x0, sy = clip_y0, sw = clip_w, sh = clip_h;
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > img_w) sw = img_w - sx;
    if (sy + sh > img_h) sh = img_h - sy;
    if (sw <= 0 || sh <= 0) { serial_write("paint: crop empty\n"); return; }
    undo_push();
    for (int i = 0; i < CW * CH; i++) shape_backup[i] = 0xFFFFFF;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++)
            shape_backup[y * CW + x] = canvas[(sy + y) * CW + sx + x];
    for (int i = 0; i < CW * CH; i++) canvas[i] = shape_backup[i];
    img_w = sw; img_h = sh;
    img_clear_outside();
    clip_valid = 0; sel_dragging = 0; sel_moving = 0; sel_resizing = 0;
    paint_dirty = 1;
    serial_write("paint: crop ");
    serial_write_dec((uint64_t)sw);
    serial_write("x");
    serial_write_dec((uint64_t)sh);
    serial_write(" at ");
    serial_write_dec((uint64_t)sx);
    serial_write(",");
    serial_write_dec((uint64_t)sy);
    serial_write("\n");
    serial_write("paint: image size ");
    serial_write_dec((uint64_t)img_w);
    serial_write("x");
    serial_write_dec((uint64_t)img_h);
    serial_write("\n");
    serial_write("paint: changed\n");
}

/* Retourner l'image horizontalement ou verticalement. */
static void flip_canvas(int horizontal)
{
    undo_push();
    for (int i = 0; i < CW * CH; i++) shape_backup[i] = 0xFFFFFF;
    if (horizontal) {
        for (int y = 0; y < img_h; y++)
            for (int x = 0; x < img_w; x++)
                shape_backup[y * CW + x] = canvas[y * CW + (img_w - 1 - x)];
    } else {
        for (int y = 0; y < img_h; y++)
            for (int x = 0; x < img_w; x++)
                shape_backup[y * CW + x] = canvas[(img_h - 1 - y) * CW + x];
    }
    for (int i = 0; i < CW * CH; i++) canvas[i] = shape_backup[i];
    img_clear_outside();
    /* The selection follows the pixels: flip its rectangle instead of
     * dropping it, so a second edit (crop, move) stays where the user left it. */
    if (clip_valid && clip_w > 0 && clip_h > 0) {
        if (horizontal) clip_x0 = img_w - (clip_x0 + clip_w);
        else clip_y0 = img_h - (clip_y0 + clip_h);
        if (clip_x0 < 0) clip_x0 = 0;
        if (clip_y0 < 0) clip_y0 = 0;
        shape_x0 = clip_x0; shape_y0 = clip_y0;
        sel_x1 = clip_x0 + clip_w - 1; sel_y1 = clip_y0 + clip_h - 1;
        serial_write("paint: selection preserved ");
        serial_write_dec((uint64_t)clip_w);
        serial_write("x");
        serial_write_dec((uint64_t)clip_h);
        serial_write(" at ");
        serial_write_dec((uint64_t)clip_x0);
        serial_write(",");
        serial_write_dec((uint64_t)clip_y0);
        serial_write("\n");
    } else {
        clip_valid = 0;
    }
    sel_dragging = 0; sel_moving = 0; sel_resizing = 0;
    paint_dirty = 1;
    serial_write(horizontal ? "paint: flip horizontal\n" : "paint: flip vertical\n");
    serial_write("paint: changed\n");
}

static void size_field_set(int f, int v) {
    char t[8]; int ti = 0;
    if (v <= 0) t[ti++] = '0';
    else { while (v > 0 && ti < 7) { t[ti++] = (char)('0' + v % 10); v /= 10; } }
    int n = 0;
    while (ti > 0 && n < 7) size_buf[f][n++] = t[--ti];
    size_buf[f][n] = '\0';
    size_len[f] = n;
    size_fresh[f] = 1;
}

static int size_field_val(int f) {
    int v = 0;
    for (int i = 0; i < size_len[f]; i++)
        if (size_buf[f][i] >= '0' && size_buf[f][i] <= '9') v = v * 10 + (size_buf[f][i] - '0');
    return v;
}

static int size_clamp_dim(int f, int v) {
    int lo = 16, hi = f ? CH : CW;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

static void size_sync_other(int f) {
    if (!size_keep) return;
    int base_w = img_w, base_h = img_h;
    if (base_w <= 0 || base_h <= 0) return;
    int v = size_field_val(f);
    if (v < 16) return;
    int o = f ? 0 : 1;
    int ov;
    if (f == 0) ov = (v * base_h + base_w / 2) / base_w;
    else ov = (v * base_w + base_h / 2) / base_h;
    ov = size_clamp_dim(o, ov);
    int before = size_field_val(o);
    if (ov != before) {
        size_field_set(o, ov);
        serial_write(o ? "paint: size height auto=" : "paint: size width auto=");
        serial_write_dec((uint64_t)ov);
        serial_write("\n");
    }
}

static void size_dialog_open(void) {
    size_dlg = 1; size_field = 0; size_last_field = 0;
    size_field_set(0, img_w);
    size_field_set(1, img_h);
    serial_write("paint: size dialog open width=");
    serial_write_dec((uint64_t)img_w);
    serial_write(" height=");
    serial_write_dec((uint64_t)img_h);
    serial_write("\n");
}

static void size_dialog_apply(void) {
    int old_w = img_w, old_h = img_h;
    int w = size_clamp_dim(0, size_field_val(0));
    int h = size_clamp_dim(1, size_field_val(1));
    if (size_keep && old_w > 0 && old_h > 0) {
        if (size_last_field == 1) {
            h = size_clamp_dim(1, h);
            w = size_clamp_dim(0, (h * old_w + old_h / 2) / old_h);
        } else {
            w = size_clamp_dim(0, w);
            h = size_clamp_dim(1, (w * old_h + old_w / 2) / old_w);
        }
    }
    for (int i = 0; i < CW * CH; i++) shape_backup[i] = canvas[i];
    for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
    for (int y = 0; y < h; y++) {
        int sy = old_h > 0 ? (y * old_h) / h : 0;
        if (sy >= old_h) sy = old_h - 1;
        if (sy < 0) sy = 0;
        for (int x = 0; x < w; x++) {
            int sx = old_w > 0 ? (x * old_w) / w : 0;
            if (sx >= old_w) sx = old_w - 1;
            if (sx < 0) sx = 0;
            canvas[y * CW + x] = shape_backup[sy * CW + sx];
        }
    }
    img_w = w; img_h = h;
    img_clear_outside();
    clip_valid = 0;
    size_dlg = 0;
    serial_write("paint: size keep ratio ");
    serial_write_dec((uint64_t)(size_keep ? 1 : 0));
    serial_write("\n");
    serial_write("paint: image size ");
    serial_write_dec((uint64_t)img_w);
    serial_write("x");
    serial_write_dec((uint64_t)img_h);
    serial_write("\n");
    serial_write("paint: image scaled from ");
    serial_write_dec((uint64_t)old_w);
    serial_write("x");
    serial_write_dec((uint64_t)old_h);
    serial_write("\n");
    paint_dirty = 1; serial_write("paint: changed\n");
}

static void zoom_set(int pct) {
    if (pct != 100 && pct != 200 && pct != 400) return;
    zoom_pct = pct;
    int vw = img_w * zoom_pct / 100, vh = img_h * zoom_pct / 100;
    serial_write("paint: zoom ");
    serial_write_dec((uint64_t)zoom_pct);
    serial_write(" display=");
    serial_write_dec((uint64_t)vw);
    serial_write("x");
    serial_write_dec((uint64_t)vh);
    serial_write("\n");
}

static void size_dialog_key(int ch) {
    if (ch == 27) {
        size_dlg = 0;
        serial_write("paint: size dialog cancelled\n");
        return;
    }
    if (ch == '\n' || ch == '\r') { size_dialog_apply(); return; }
    int f = size_field;
    size_last_field = f;
    if (ch == '\b' || ch == 127) {
        if (size_len[f] > 0) { size_len[f]--; size_buf[f][size_len[f]] = '\0'; }
        size_fresh[f] = 0;
        size_sync_other(f);
        return;
    }
    if (ch >= '0' && ch <= '9') {
        if (size_fresh[f]) { size_len[f] = 0; size_buf[f][0] = '\0'; size_fresh[f] = 0; }
        if (size_len[f] < 5) { size_buf[f][size_len[f]++] = (char)ch; size_buf[f][size_len[f]] = '\0'; }
        size_sync_other(f);
    }
}

static void copy_n(char *dst, const char *src, int cap) {
    int i = 0; while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; } dst[i] = '\0';
}

static int ends_with(const char *s, const char *suf) {
    int ls = (int)strlen(s), lu = (int)strlen(suf);
    if (lu > ls) return 0;
    for (int i = 0; i < lu; i++) if (s[ls - lu + i] != suf[i]) return 0;
    return 1;
}

static int has_ext(const char *s) {
    for (int i = 0; s[i]; i++) if (s[i] == '.' && s[i + 1]) return 1;
    return 0;
}

/* ---- path helpers ---- */
static void path_join(char *out, int cap, const char *dir, const char *name) {
    int n = 0;
    if (name[0] == '/' || (name[0] && name[1] == ':') || name[0] == '\\') {
        copy_n(out, name, cap);
        return;
    }
    if (dir[0] == '\0') { copy_n(out, name, cap); return; }
    copy_n(out, dir, cap);
    n = (int)strlen(out);
    if (n > 0 && out[n - 1] != '/' && n < cap - 1) out[n++] = '/';
    int i = 0;
    while (name[i] && n < cap - 1) out[n++] = name[i++];
    out[n] = '\0';
}

static void path_parent(const char *dir, char *out, int cap) {
    if (dir[0] == '\0' || (dir[0] == '/' && dir[1] == '\0')) { copy_n(out, "/", cap); return; }
    if (dir[1] == ':' && (dir[2] == '\0' || (dir[2] == '/' && dir[3] == '\0'))) {
        copy_n(out, "/", cap);
        return;
    }
    copy_n(out, dir, cap);
    int n = (int)strlen(out);
    while (n > 0 && out[n - 1] == '/') out[--n] = '\0';
    while (n > 0 && out[n - 1] != '/' && out[n - 1] != ':') n--;
    if (n <= 0) { copy_n(out, "/", cap); return; }
    if (n == 2 && out[1] == ':') { out[2] = '\0'; return; }
    out[n - 1] = '\0';
    if (out[0] == '\0') copy_n(out, "/", cap);
}

static const char *log_path(const char *p) {
    return (p[0] == '/' && p[1] != '\0') ? p + 1 : p;
}

/* ---- dialog listing ---- */
static int pnt_filter_ok(const char *name) {
    if (pnt_filter == 0)
        return ends_with(name, ".png") || ends_with(name, ".PNG") || ends_with(name, ".bmp") ||
               ends_with(name, ".BMP") || ends_with(name, ".paint");
    if (pnt_filter == 1) return ends_with(name, ".png") || ends_with(name, ".PNG");
    if (pnt_filter == 2) return ends_with(name, ".bmp") || ends_with(name, ".BMP");
    return 1;
}

static int pnt_dir_exists(const char *full) {
    if (!full || !full[0]) return 0;
    if (full[0] == '/' && full[1] == '\0') return 1;
    const char *d = full; while (*d == '/') d++;
    if (*d == '\0') return 1;
    char pre[120]; int n = 0;
    while (d[n] && n < 110) { pre[n] = d[n]; n++; }
    pre[n++] = '/'; pre[n] = '\0';
    if (vfs_isdir(full) == 1) return 1;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++)
        if (de.namelen > (uint64_t)n && strncmp(de.name, pre, (size_t)n) == 0) return 1;
    return 0;
}

static void pnt_tree_add(const char *name, const char *full) {
    if (pnt_tree_count >= PNT_TREE_MAX) return;
    copy_n(pnt_tree_name[pnt_tree_count], name, 40);
    copy_n(pnt_tree_full[pnt_tree_count], full, 128);
    pnt_tree_count++;
}

static void pnt_places_add(void);
static void pnt_tree_build(void) {
    pnt_tree_count = 0;
    pnt_tree_add("/", "/");
    pnt_places_add();
    static const char *const dirs[] = { "Bureau", "docs", "Images", "tmp", "Users", "Users/user", "src" };
    for (int i = 0; i < (int)(sizeof dirs / sizeof dirs[0]); i++) {
        char full[128]; full[0] = '/'; int o = 1;
        for (int k = 0; dirs[i][k] && o < 127; k++) full[o++] = dirs[i][k];
        full[o] = '\0';
        if (!pnt_dir_exists(full)) continue;
        char label[40]; int li = 0;
        label[li++] = ' ';
        if (dirs[i][0] == 'U' && dirs[i][5] == '/') label[li++] = ' ';
        for (int k = 0; dirs[i][k] && li < 38; k++) label[li++] = dirs[i][k];
        label[li] = '\0';
        pnt_tree_add(label, full);
    }
    char letter; const char *rest;
    if (!(volume_is_drive_path(dlg_dir, &letter, &rest) && letter != 'C' && letter != 'c')) {
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && pnt_tree_count < PNT_TREE_MAX; i++) {
            const char *slash = de.name; while (*slash && *slash != '/') slash++;
            if (*slash != '/') continue;
            int dl = (int)(slash - de.name); if (dl <= 0 || dl > 30) continue;
            char dn[32]; for (int k = 0; k < dl; k++) dn[k] = de.name[k]; dn[dl] = '\0';
            int seen = 0;
            for (int k = 0; k < pnt_tree_count; k++) {
                char cmp[40]; int c = 0; const char *t = pnt_tree_name[k];
                while (*t == ' ') t++;
                while (t[c] && c < 39) { cmp[c] = t[c]; c++; }
                cmp[c] = '\0';
                if (strcmp(cmp, dn) == 0) seen = 1;
            }
            if (seen) continue;
            char full[128]; full[0] = '/'; int o = 1;
            for (int k = 0; k < dl && o < 127; k++) full[o++] = dn[k];
            full[o] = '\0';
            char label[40]; label[0] = ' '; int li = 1;
            for (int k = 0; k < dl && li < 38; k++) label[li++] = dn[k];
            label[li] = '\0';
            pnt_tree_add(label, full);
        }
    }
}

static const char *pnt_kind_label(const char *name, int is_dir)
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

static void pnt_places_add(void)
{
    if (pnt_tree_count + 2 > PNT_TREE_MAX) return;
    char lab[40]; int o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *pc = tr("dlg_nav_pc");
    for (int i = 0; pc[i] && o < 38; i++) lab[o++] = pc[i];
    lab[o] = '\0';
    pnt_tree_add(lab, "@pc");
    o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *net = tr("dlg_nav_network");
    for (int i = 0; net[i] && o < 38; i++) lab[o++] = net[i];
    lab[o] = '\0';
    pnt_tree_add(lab, "@net");
}

static void pnt_size_str(const char *full, int is_dir, char *out, int cap)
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

static void dlg_add(const char *name, const char *full, int isdir) {
    if (dlg_count >= DLG_MAX) return;
    copy_n(dlg_names[dlg_count], name, 64);
    copy_n(dlg_full[dlg_count], full, 128);
    dlg_isdir[dlg_count] = isdir;
    dlg_count++;
}

static void dlg_refresh(void) {
    dlg_count = 0;
    int n = (int)strlen(dlg_dir);
    while (n > 1 && dlg_dir[n - 1] == '/') dlg_dir[--n] = '\0';
    if (dlg_dir[0] == '\0') copy_n(dlg_dir, "/", sizeof dlg_dir);

    char letter = 0;
    const char *rest = NULL;
    int fat_fi = -1;
    if (volume_is_drive_path(dlg_dir, &letter, &rest) && letter != 'C' && letter != 'c')
        fat_fi = fat_by_letter(letter);
    if (fat_fi >= 0) {
        char rel[160]; int rl = 0;
        while (*rest == '/' || *rest == '\\') rest++;
        while (*rest && rl < 159) { rel[rl++] = (*rest == '\\') ? '/' : *rest; rest++; }
        rel[rl] = '\0';
        char parent[128];
        if (rel[0]) {
            int cut = -1; for (int i = 0; rel[i]; i++) if (rel[i] == '/') cut = i;
            parent[0] = letter; parent[1] = ':'; parent[2] = '\0';
            if (cut > 0) {
                parent[2] = '/'; int o = 3;
                for (int i = 0; i < cut && o < 126; i++) parent[o++] = rel[i];
                parent[o] = '\0';
            }
        } else {
            parent[0] = '/'; parent[1] = '\0';
        }
        dlg_add("..", parent, 1);
        struct fat_entry ents[32];
        int fn = fat_list_dir(fat_fi, rel, ents, 32);
        for (int i = 0; i < fn && dlg_count < DLG_MAX; i++) {
            char full[128]; int o = 0;
            full[o++] = letter; full[o++] = ':';
            if (rel[0]) {
                full[o++] = '/';
                for (int k = 0; rel[k] && o < 100; k++) full[o++] = rel[k];
            }
            full[o++] = '/';
            for (int k = 0; ents[i].name[k] && o < 126; k++) full[o++] = ents[i].name[k];
            full[o] = '\0';
            if (!ents[i].is_dir && !pnt_filter_ok(ents[i].name)) continue;
            dlg_add(ents[i].name, full, ents[i].is_dir);
        }
    } else {
        /* VFS tree: names are root-relative ("docs/foo.txt"). */
        const char *d = dlg_dir;
        if (d[0] == '/') d++;
        if ((d[0] == 'C' || d[0] == 'c') && d[1] == ':') {
            d += 2;
            while (*d == '/') d++;
        }
        char prefix[160]; int pi = 0;
        while (d[pi] && pi < 150) { prefix[pi] = d[pi]; pi++; }
        if (pi > 0) prefix[pi++] = '/';
        prefix[pi] = '\0';
        if (!(dlg_dir[0] == '/' && dlg_dir[1] == '\0')) {
            char par[128]; path_parent(dlg_dir, par, sizeof par);
            dlg_add("..", par, 1);
        }
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && dlg_count < DLG_MAX; i++) {
            const char *name = de.name;
            if (pi == 0) {
                const char *slash = name;
                while (*slash && *slash != '/') slash++;
                if (*slash == '/') {
                    char dn[64]; int dl = 0;
                    while (name + dl < slash && dl < 63) { dn[dl] = name[dl]; dl++; }
                    dn[dl] = '\0';
                    int seen = 0;
                    for (int k = 0; k < dlg_count; k++) if (strcmp(dlg_names[k], dn) == 0) seen = 1;
                    if (!seen && dl > 0) {
                        char full[128]; full[0] = '/'; int o = 1;
                        for (int k = 0; k < dl && o < 127; k++) full[o++] = dn[k];
                        full[o] = '\0';
                        dlg_add(dn, full, 1);
                    }
                } else if (name[0]) {
                    char full[128]; full[0] = '/'; int o = 1;
                    const char *nn = name;
                    while (*nn && o < 127) full[o++] = *nn++;
                    full[o] = '\0';
                    int isdir = vfs_isdir(full) == 1;
                    if (!isdir && !pnt_filter_ok(full + 1)) continue;
                    dlg_add(full + 1, full, isdir);
                }
                continue;
            }
            int ok = 1;
            for (int j = 0; j < pi; j++) if (name[j] != prefix[j]) { ok = 0; break; }
            if (!ok) continue;
            const char *r = name + pi;
            if (*r == '\0') continue;
            const char *slash = r;
            while (*slash && *slash != '/') slash++;
            char full[128]; int o = 0; full[o++] = '/';
            for (int k = 0; k < pi && o < 110; k++) full[o++] = prefix[k];
            if (*slash == '/') {
                char dn[64]; int dl = 0;
                while (r + dl < slash && dl < 63) { dn[dl] = r[dl]; dl++; }
                dn[dl] = '\0';
                int seen = 0;
                for (int k = 0; k < dlg_count; k++) if (strcmp(dlg_names[k], dn) == 0) seen = 1;
                if (!seen && dl > 0) {
                    for (int k = 0; k < dl && o < 127; k++) full[o++] = dn[k];
                    full[o] = '\0';
                    dlg_add(dn, full, 1);
                }
            } else {
                for (int k = 0; r[k] && o < 127; k++) full[o++] = r[k];
                full[o] = '\0';
                int isdir = (vfs_isdir(full) == 1) || ((de.flags & WC_ENTRY_DIR) != 0);
                if (!isdir && !pnt_filter_ok(r)) continue;
                dlg_add(r, full, isdir);
            }
        }
    }
    /* Mounted drives are always reachable. */
    int nv = volume_count();
    for (int i = 0; i < nv && dlg_count < DLG_MAX; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) != 0) continue;
        char name[64]; int n2 = 0;
        name[n2++] = v.letter; name[n2++] = ':'; name[n2++] = ' ';
        for (int k = 0; v.label[k] && n2 < 24; k++) name[n2++] = v.label[k];
        if (v.fstype[0]) { name[n2++] = ' '; for (int k = 0; v.fstype[k] && n2 < 62; k++) name[n2++] = v.fstype[k]; }
        name[n2] = '\0';
        char full[8]; full[0] = v.letter; full[1] = ':'; full[2] = (v.kind == 0) ? '/' : '\0'; full[3] = '\0';
        dlg_add(name, full, 1);
    }
    pnt_tree_build();
    if (dlg_sel >= dlg_count) dlg_sel = dlg_count - 1;
    if (dlg_sel < 0) dlg_sel = 0;
}

static void log_pnt_features(void) {
    serial_write("paint: dialog tree=");
    serial_write_dec((uint64_t)pnt_tree_count);
    serial_write(" filter=");
    serial_write_dec((uint64_t)pnt_filter);
    serial_write(" address=");
    serial_write(dlg_dir);
    serial_write("\n");
}

static void dlg_goto(const char *dir) {
    dlg_place = 0;
    copy_n(dlg_dir, dir, sizeof dlg_dir);
    dlg_buf[0] = '\0'; dlg_len = 0;
    dlg_refresh();
    serial_write("paint: dialog dir ");
    serial_write(dlg_dir);
    serial_write(" (");
    serial_write_dec((uint64_t)dlg_count);
    serial_write(" entrees)\n");
    serial_write("paint: dialog address ");
    serial_write(dlg_dir);
    serial_write("\n");
}

static void dlg_open(int kind, const char *dir) {
    dialog = kind;
    dlg_place = 0;
    if (dir && dir[0]) copy_n(dlg_dir, dir, sizeof dlg_dir);
    else copy_n(dlg_dir, "/Users/user", sizeof dlg_dir);
    dlg_buf[0] = '\0'; dlg_len = 0; dlg_sel = 0;
    dlg_refresh();
    if (kind == 1) serial_write("paint: save as (type name, Enter)\n");
    else serial_write("paint: open dialog\n");
    log_pnt_features();
    serial_write("paint: dialog labels title=");
    serial_write(kind == 1 ? tr("dlg_save_as") : tr("dlg_open"));
    serial_write(" col1="); serial_write(tr("dlg_col_name"));
    serial_write(" col2="); serial_write(tr("dlg_col_type"));
    serial_write(" col3="); serial_write(tr("dlg_col_size"));
    serial_write(" nav_pc="); serial_write(tr("dlg_nav_pc"));
    serial_write(" nav_net="); serial_write(tr("dlg_nav_network"));
    serial_write("\n");
}

static void dlg_close(void) {
    dialog = 0; dlg_buf[0] = '\0'; dlg_len = 0;
}

/* ---- image encoding/decoding ---- */
static uint32_t crc32_update(uint32_t crc, const uint8_t *p, int n) {
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc;
}

static uint8_t png_raw[(CW * 3 + 1) * CH];
static uint8_t png_zbuf[(CW * 3 + 1) * CH + 128];

static uint32_t png_pal[256];
static int png_pal_n = 0;
static int png_pal_exact = 1;

static int png_pal_find(uint32_t c) {
    for (int i = 0; i < png_pal_n; i++) if (png_pal[i] == c) return i;
    return -1;
}

static void png_build_palette(void) {
    png_pal_n = 0;
    png_pal_exact = 1;
    for (int y = 0; y < img_h; y++) {
        for (int x = 0; x < img_w; x++) {
        uint32_t c = canvas[y * CW + x];
        if (png_pal_find(c) >= 0) continue;
        if (png_pal_n < 256) { png_pal[png_pal_n++] = c; }
        else { png_pal_exact = 0; break; }
        }
        if (!png_pal_exact) break;
    }
    if (!png_pal_exact) {
        /* Web-safe RGB332 fallback for imported photos with >256 colours. */
        png_pal_n = 256;
        for (int i = 0; i < 256; i++) {
            int r = (i >> 5) & 7, g = (i >> 2) & 7, b = i & 3;
            uint32_t rr = (uint32_t)((r * 255) / 7);
            uint32_t gg = (uint32_t)((g * 255) / 7);
            uint32_t bb = (uint32_t)((b * 255) / 3);
            png_pal[i] = (rr << 16) | (gg << 8) | bb;
        }
    }
}

static int png_build(uint8_t *out, int cap) {
    png_build_palette();
    int rawlen = 0;
    for (int y = 0; y < img_h; y++) {
        png_raw[rawlen++] = 0;
        for (int x = 0; x < img_w; x++) {
            uint32_t p = canvas[y * CW + x];
            int idx;
            if (png_pal_exact) idx = png_pal_find(p);
            else {
                int r = (int)((p >> 16) & 0xFF), g = (int)((p >> 8) & 0xFF), b = (int)(p & 0xFF);
                idx = ((r >> 5) << 5) | ((g >> 5) << 2) | (b >> 6);
            }
            png_raw[rawlen++] = (uint8_t)idx;
        }
    }
    int zpos = 0;
    png_zbuf[zpos++] = 0x78; png_zbuf[zpos++] = 0x01;
    int remaining = rawlen, roff = 0;
    while (remaining > 0) {
        int chunk = remaining > 65535 ? 65535 : remaining;
        int last = (remaining == chunk) ? 1 : 0;
        png_zbuf[zpos++] = (uint8_t)last;
        png_zbuf[zpos++] = chunk & 0xFF;
        png_zbuf[zpos++] = (chunk >> 8) & 0xFF;
        png_zbuf[zpos++] = (~chunk) & 0xFF;
        png_zbuf[zpos++] = ((~chunk) >> 8) & 0xFF;
        for (int i = 0; i < chunk; i++) png_zbuf[zpos++] = png_raw[roff + i];
        roff += chunk; remaining -= chunk;
    }
    uint32_t a = 1, b = 0;
    for (int i = 0; i < rawlen; i++) { a = (a + png_raw[i]) % 65521; b = (b + a) % 65521; }
    uint32_t adler = (b << 16) | a;
    png_zbuf[zpos++] = (adler >> 24) & 0xFF;
    png_zbuf[zpos++] = (adler >> 16) & 0xFF;
    png_zbuf[zpos++] = (adler >> 8) & 0xFF;
    png_zbuf[zpos++] = adler & 0xFF;
    int idat_len = zpos;
    int plte_len = png_pal_n * 3;

    int o = 0;
    if (cap < 8 + 25 + 12 + plte_len + 12 + idat_len + 12) return -1;
    uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (int i = 0; i < 8; i++) out[o++] = sig[i];
    /* IHDR: 8-bit indexed colour (palette) */
    out[o++] = 0; out[o++] = 0; out[o++] = 0; out[o++] = 13;
    uint8_t ihdr[13] = {
        (img_w >> 24) & 0xFF, (img_w >> 16) & 0xFF, (img_w >> 8) & 0xFF, img_w & 0xFF,
        (img_h >> 24) & 0xFF, (img_h >> 16) & 0xFF, (img_h >> 8) & 0xFF, img_h & 0xFF,
        8, 3, 0, 0, 0
    };
    uint8_t type_ihdr[4] = {'I', 'H', 'D', 'R'};
    for (int i = 0; i < 4; i++) out[o++] = type_ihdr[i];
    for (int i = 0; i < 13; i++) out[o++] = ihdr[i];
    uint32_t crc = crc32_update(0xFFFFFFFFu, type_ihdr, 4);
    crc = crc32_update(crc, ihdr, 13) ^ 0xFFFFFFFFu;
    out[o++] = (crc >> 24) & 0xFF; out[o++] = (crc >> 16) & 0xFF;
    out[o++] = (crc >> 8) & 0xFF; out[o++] = crc & 0xFF;
    /* PLTE */
    out[o++] = (plte_len >> 24) & 0xFF; out[o++] = (plte_len >> 16) & 0xFF;
    out[o++] = (plte_len >> 8) & 0xFF; out[o++] = plte_len & 0xFF;
    uint8_t type_plte[4] = {'P', 'L', 'T', 'E'};
    for (int i = 0; i < 4; i++) out[o++] = type_plte[i];
    int plte_start = o;
    for (int i = 0; i < png_pal_n; i++) {
        out[o++] = (png_pal[i] >> 16) & 0xFF;
        out[o++] = (png_pal[i] >> 8) & 0xFF;
        out[o++] = png_pal[i] & 0xFF;
    }
    crc = crc32_update(0xFFFFFFFFu, type_plte, 4);
    crc = crc32_update(crc, out + plte_start, plte_len) ^ 0xFFFFFFFFu;
    out[o++] = (crc >> 24) & 0xFF; out[o++] = (crc >> 16) & 0xFF;
    out[o++] = (crc >> 8) & 0xFF; out[o++] = crc & 0xFF;
    /* IDAT */
    out[o++] = (idat_len >> 24) & 0xFF; out[o++] = (idat_len >> 16) & 0xFF;
    out[o++] = (idat_len >> 8) & 0xFF; out[o++] = idat_len & 0xFF;
    uint8_t type_idat[4] = {'I', 'D', 'A', 'T'};
    for (int i = 0; i < 4; i++) out[o++] = type_idat[i];
    for (int i = 0; i < idat_len; i++) out[o++] = png_zbuf[i];
    crc = crc32_update(0xFFFFFFFFu, type_idat, 4);
    crc = crc32_update(crc, png_zbuf, idat_len) ^ 0xFFFFFFFFu;
    out[o++] = (crc >> 24) & 0xFF; out[o++] = (crc >> 16) & 0xFF;
    out[o++] = (crc >> 8) & 0xFF; out[o++] = crc & 0xFF;
    /* IEND */
    out[o++] = 0; out[o++] = 0; out[o++] = 0; out[o++] = 0;
    uint8_t type_iend[4] = {'I', 'E', 'N', 'D'};
    for (int i = 0; i < 4; i++) out[o++] = type_iend[i];
    crc = crc32_update(0xFFFFFFFFu, type_iend, 4) ^ 0xFFFFFFFFu;
    out[o++] = (crc >> 24) & 0xFF; out[o++] = (crc >> 16) & 0xFF;
    out[o++] = (crc >> 8) & 0xFF; out[o++] = crc & 0xFF;
    return o;
}

static int vfs_write_all(const char *path, const uint8_t *data, int len) {
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    int64_t w = vfs_write(fd, data, (uint64_t)len);
    vfs_close((int)fd);
    return (w == len) ? 0 : -1;
}

static int vfs_read_all(const char *path, uint8_t *data, int cap, int *out_len) {
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0, r;
    while (n < cap && (r = (int)vfs_read((int)fd, data + n, (uint64_t)(cap - n))) > 0) n += r;
    vfs_close((int)fd);
    *out_len = n;
    return 0;
}

static uint8_t save_buf[(CW * 3 + 1) * CH + 256];

static void log_painted(const char *prefix, const char *path) {
    serial_write(prefix);
    serial_write(log_path(path));
    serial_write(" (");
    char buf[16]; int bi = 0; int v = 0;
    for (int y = 0; y < img_h; y++)
        for (int x = 0; x < img_w; x++) if (canvas[y * CW + x] != 0xFFFFFF) v++;
    if (v == 0) buf[bi++] = '0';
    else { char t[12]; int ti = 0; while (v > 0) { t[ti++] = '0' + v % 10; v /= 10; } while (ti > 0) buf[bi++] = t[--ti]; }
    buf[bi] = '\0';
    serial_write(buf);
    serial_write(" painted pixels)\n");
}

/* FNV-1a over the visible RGB canvas: identical before save and after load
 * proves the round trip through the VFS kept every pixel. */
static void log_canvas_sum(const char *tag) {
    uint32_t h = 2166136261u;
    for (int y = 0; y < img_h; y++)
        for (int x = 0; x < img_w; x++) {
            uint32_t c = canvas[y * CW + x] & 0xFFFFFFu;
            h ^= (c >> 16) & 0xFFu; h *= 16777619u;
            h ^= (c >> 8) & 0xFFu; h *= 16777619u;
            h ^= c & 0xFFu; h *= 16777619u;
        }
    serial_write(tag);
    static const char hx[] = "0123456789abcdef";
    char out[9];
    for (int i = 7; i >= 0; i--) { out[i] = hx[h & 15u]; h >>= 4; }
    out[8] = '\0';
    serial_write(out);
    serial_write("\n");
}

static void p_pad2(char *out, int v){
    if(v<0) v=0;
    out[0]=(char)('0'+(v/10)%10);
    out[1]=(char)('0'+v%10);
}

static void p_uint(char *out, int *n, unsigned v){
    char t[12]; int ti=0;
    if(v==0) t[ti++]='0';
    while(v>0 && ti<11){ t[ti++]=(char)('0'+v%10); v/=10; }
    while(ti>0) out[(*n)++]=t[--ti];
}

static void paint_export_pdf(void){
    const char *src = (has_file && filename[0]) ? filename : "dessin";
    const char *base = src;
    for(const char *p=src; *p; p++) if(*p=='/' || *p=='\\') base=p+1;
    int stem_n=0;
    char stem[64];
    for(int i=0; base[i] && base[i]!='.' && stem_n<56; i++){
        char c=base[i];
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-') stem[stem_n++]=c;
        else stem[stem_n++]='_';
    }
    if(stem_n==0){ const char *d="dessin"; while(d[stem_n]){ stem[stem_n]=d[stem_n]; stem_n++; } }
    stem[stem_n]='\0';
    int dd=1, mo=1, yy=2026, hh=0, mi=0, ss=0;
    rtc_today(&dd,&mo,&yy);
    rtc_now(&hh,&mi,&ss);
    char date_f[40]; int dn=0;
    p_pad2(date_f+dn,dd); dn+=2; date_f[dn++]='/';
    p_pad2(date_f+dn,mo); dn+=2; date_f[dn++]='/';
    p_uint(date_f,&dn,(unsigned)yy);
    date_f[dn++]=' '; p_pad2(date_f+dn,hh); dn+=2; date_f[dn++]=':'; p_pad2(date_f+dn,mi); dn+=2; date_f[dn]='\0';
    char date_fn[32]; int fn=0;
    p_uint(date_fn,&fn,(unsigned)yy); date_fn[fn++]='-'; p_pad2(date_fn+fn,mo); fn+=2; date_fn[fn++]='-'; p_pad2(date_fn+fn,dd); fn+=2; date_fn[fn]='\0';
    char path[160]; int pn=0;
    const char *pre="/docs/";
    while(*pre) path[pn++]=*pre++;
    for(int i=0; stem[i] && pn<100; i++) path[pn++]=stem[i];
    path[pn++]='-'; for(int i=0; date_fn[i]; i++) path[pn++]=date_fn[i];
    const char *ext=".pdf"; for(int i=0; ext[i]; i++) path[pn++]=ext[i];
    path[pn]='\0';
    char hname[96]; int hn=0;
    for(int i=0; base[i] && hn<80 && base[i]!='.'; i++) hname[hn++]=base[i];
    const char *hext=" (Paint)"; if(hn+8<(int)sizeof hname){ for(int i=0; hext[i]; i++) hname[hn++]=hext[i]; }
    hname[hn]='\0';
    int bytes=0;
    int r = pdfout_write_image(path, hname, date_f, canvas, CW, img_w, img_h, &bytes);
    if(r==0){
        serial_write("paint: pdf export "); serial_write(log_path(path)); serial_write("\n");
        serial_write("paint: pdf "); serial_write(log_path(path));
        serial_write(" bytes="); serial_write_dec((uint64_t)bytes);
        serial_write(" size="); serial_write_dec((uint64_t)img_w);
        serial_write("x"); serial_write_dec((uint64_t)img_h);
        serial_write("\n");
        disk_save();
    } else {
        serial_write("paint: pdf failed "); serial_write(log_path(path)); serial_write("\n");
    }
}

static void save_paint_path(const char *path) {
    int len = 0;
    if (ends_with(path, ".bmp")) {
        int row_bytes = ((img_w * 3 + 3) / 4) * 4;
        int img_size = row_bytes * img_h;
        int file_size = 54 + img_size;
        uint8_t *f = save_buf;
        for (int i = 0; i < 54; i++) f[i] = 0;
        f[0] = 'B'; f[1] = 'M';
        f[2] = file_size & 0xFF; f[3] = (file_size >> 8) & 0xFF;
        f[4] = (file_size >> 16) & 0xFF; f[5] = (file_size >> 24) & 0xFF;
        f[10] = 54; f[14] = 40;
        f[18] = img_w & 0xFF; f[19] = (img_w >> 8) & 0xFF;
        f[22] = img_h & 0xFF; f[23] = (img_h >> 8) & 0xFF;
        f[26] = 1; f[28] = 24;
        f[34] = img_size & 0xFF; f[35] = (img_size >> 8) & 0xFF;
        f[36] = (img_size >> 16) & 0xFF; f[37] = (img_size >> 24) & 0xFF;
        int off = 54;
        for (int y = img_h - 1; y >= 0; y--) {
            uint8_t *row = f + off;
            int bi = 0;
            for (int x = 0; x < img_w; x++) {
                uint32_t p = canvas[y * CW + x];
                row[bi++] = p & 0xFF; row[bi++] = (p >> 8) & 0xFF; row[bi++] = (p >> 16) & 0xFF;
            }
            while (bi < row_bytes) row[bi++] = 0;
            off += row_bytes;
        }
        len = file_size;
        if (vfs_write_all(path, f, len) != 0) { serial_write("paint: save failed\n"); return; }
        serial_write("paint: saved ");
        serial_write(log_path(path)); serial_write(" (bmp)\n");
    } else if (ends_with(path, ".png")) {
        len = png_build(save_buf, (int)sizeof save_buf);
        if (len < 0 || vfs_write_all(path, save_buf, len) != 0) {
            serial_write("paint: save failed\n");
            return;
        }
        /* Read the file back and decode its palette + stored deflate. */
        int got = 0, ok = 0, ptype = -1;
        uint32_t ppix = 0;
        if (vfs_read_all(path, png_zbuf, (int)sizeof png_zbuf, &got) == 0 && got > 33 &&
            png_zbuf[0] == 137 && png_zbuf[1] == 'P') {
            int w = (png_zbuf[16] << 24) | (png_zbuf[17] << 16) | (png_zbuf[18] << 8) | png_zbuf[19];
            int h = (png_zbuf[20] << 24) | (png_zbuf[21] << 16) | (png_zbuf[22] << 8) | png_zbuf[23];
            ptype = png_zbuf[25];
            if (w == img_w && h == img_h && ptype == 3) {
                int off = 8;
                uint8_t vpal[768]; int vpal_n = 0;
                int rawlen = 0;
                while (off + 12 <= got) {
                    int clen = (png_zbuf[off] << 24) | (png_zbuf[off + 1] << 16) | (png_zbuf[off + 2] << 8) | png_zbuf[off + 3];
                    if (clen < 0 || off + 12 + clen > got) break;
                    if (png_zbuf[off + 4] == 'P' && png_zbuf[off + 5] == 'L' && png_zbuf[off + 6] == 'T' && png_zbuf[off + 7] == 'E') {
                        int n = clen / 3; if (n > 256) n = 256;
                        vpal_n = n;
                        for (int i = 0; i < clen && i < 768; i++) vpal[i] = png_zbuf[off + 8 + i];
                    } else if (png_zbuf[off + 4] == 'I' && png_zbuf[off + 5] == 'D' && png_zbuf[off + 6] == 'A' && png_zbuf[off + 7] == 'T') {
                        int z = off + 8 + 2;
                        int zend = off + 8 + clen;
                        while (z + 5 <= zend) {
                            uint8_t fl = png_zbuf[z];
                            int blen = png_zbuf[z + 1] | (png_zbuf[z + 2] << 8);
                            z += 5;
                            if (z + blen > zend) blen = zend - z;
                            for (int i = 0; i < blen && rawlen < (int)sizeof png_raw; i++) png_raw[rawlen++] = png_zbuf[z + i];
                            z += blen;
                            if (fl & 1) break;
                        }
                    }
                    off += 12 + clen;
                }
                int stride = img_w + 1;
                int poff = 10 * stride + 1 + 10;
                if (img_w > 10 && img_h > 10 && poff < rawlen && vpal_n > 0) {
                    int idx = png_raw[poff];
                    if (idx < vpal_n) {
                        ppix = ((uint32_t)vpal[idx * 3] << 16) | ((uint32_t)vpal[idx * 3 + 1] << 8) | vpal[idx * 3 + 2];
                        ok = (ppix == canvas[10 * CW + 10]);
                    }
                }
                if (ok) {
                    char hx[8]; const char *hex = "0123456789abcdef";
                    hx[0] = hex[(ppix >> 20) & 15]; hx[1] = hex[(ppix >> 16) & 15];
                    hx[2] = hex[(ppix >> 12) & 15]; hx[3] = hex[(ppix >> 8) & 15];
                    hx[4] = hex[(ppix >> 4) & 15]; hx[5] = hex[ppix & 15]; hx[6] = '\0';
                    serial_write("paint: png verified sig=89504e47 size=");
                    serial_write_dec((uint64_t)got);
                    serial_write(" pixel(10,10)=");
                    serial_write(hx);
                    serial_write("\n");
                }
            }
        }
        (void)ptype;
        if (!ok) serial_write("paint: png verify failed\n");
        serial_write("paint: saved ");
        serial_write(log_path(path)); serial_write(" (png)\n");
    } else {
        /* PAINT2 RLE */
        int o = 0;
        const char *magic = "PAINT2\n";
        while (magic[o]) { save_buf[o] = (uint8_t)magic[o]; o++; }
        save_buf[o++] = img_w & 0xFF; save_buf[o++] = (img_w >> 8) & 0xFF; save_buf[o++] = 0; save_buf[o++] = 0;
        save_buf[o++] = img_h & 0xFF; save_buf[o++] = (img_h >> 8) & 0xFF; save_buf[o++] = 0; save_buf[o++] = 0;
        for (int y = 0; y < img_h; y++) {
            int x = 0;
            while (x < img_w) {
                uint32_t col = canvas[y * CW + x];
                int xe = x + 1;
                while (xe < img_w && canvas[y * CW + xe] == col && xe - x < 65535) xe++;
                int cnt = xe - x;
                save_buf[o++] = cnt & 0xFF; save_buf[o++] = (cnt >> 8) & 0xFF;
                save_buf[o++] = (col >> 16) & 0xFF; save_buf[o++] = (col >> 8) & 0xFF; save_buf[o++] = col & 0xFF;
                x = xe;
            }
        }
        len = o;
        if (vfs_write_all(path, save_buf, len) != 0) { serial_write("paint: save failed\n"); return; }
        serial_write("paint: saved ");
        serial_write(log_path(path)); serial_write(" (paint)\n");
    }
    copy_n(filename, path, sizeof filename);
    filename_len = (int)strlen(filename);
    has_file = 1;
    paint_dirty = 0;
    log_painted("paint: painted ", path);
    log_canvas_sum("paint: saved checksum ");
    disk_save();
}

static void load_paint_path(const char *path) {
    int sz = 0;
    if (vfs_read_all(path, png_zbuf, (int)sizeof png_zbuf, &sz) != 0 || sz < 8) {
        serial_write("paint: file not found\n");
        return;
    }
    const uint8_t *data = png_zbuf;
    if (data[0] == 'B' && data[1] == 'M' && sz > 54) {
        int w = data[18] | (data[19] << 8) | (data[20] << 16) | (data[21] << 24);
        int h = data[22] | (data[23] << 8) | (data[24] << 16) | (data[25] << 24);
        int topdown = h < 0;
        if (topdown) h = -h;
        int off = data[10] | (data[11] << 8) | (data[12] << 16) | (data[13] << 24);
        int row_bytes = ((w * 3 + 3) / 4) * 4;
        for (int y = 0; y < CH; y++) {
            for (int x = 0; x < CW; x++) {
                if (x >= w || y >= h) { canvas[y * CW + x] = 0xFFFFFF; continue; }
                int src_y = topdown ? y : (h - 1 - y);
                int p = off + src_y * row_bytes + x * 3;
                if (p + 2 >= sz) { canvas[y * CW + x] = 0xFFFFFF; continue; }
                uint8_t b = data[p], g = data[p + 1], r = data[p + 2];
                canvas[y * CW + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            }
        }
        if (w < 16) w = 16;
        if (w > CW) w = CW;
        if (h < 16) h = 16;
        if (h > CH) h = CH;
        img_w = w; img_h = h;
    } else if (data[0] == 137 && data[1] == 80 && data[2] == 78 && data[3] == 71) {
        int w = 0, h = 0, depth = 8, ctype = 2, interlace = 0, off = 8, idn = 0, have = 0;
        uint8_t pal[768]; int pal_n = 0;
        for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
        while (off + 12 <= sz) {
            uint32_t clen = ((uint32_t)data[off] << 24) | ((uint32_t)data[off + 1] << 16) |
                            ((uint32_t)data[off + 2] << 8) | data[off + 3];
            if (clen > (uint32_t)(sz - off - 12)) break;
            if (data[off + 4] == 'I' && data[off + 5] == 'H' && data[off + 6] == 'D' && data[off + 7] == 'R') {
                w = (data[off + 8] << 24) | (data[off + 9] << 16) | (data[off + 10] << 8) | data[off + 11];
                h = (data[off + 12] << 24) | (data[off + 13] << 16) | (data[off + 14] << 8) | data[off + 15];
                depth = data[off + 16];
                ctype = data[off + 17];
                interlace = data[off + 20];
                have = 1;
            } else if (data[off + 4] == 'P' && data[off + 5] == 'L' && data[off + 6] == 'T' && data[off + 7] == 'E') {
                pal_n = (int)clen / 3; if (pal_n > 256) pal_n = 256;
                for (int i = 0; i < (int)clen && i < 768; i++) pal[i] = data[off + 8 + i];
            } else if (data[off + 4] == 'I' && data[off + 5] == 'D' && data[off + 6] == 'A' && data[off + 7] == 'T') {
                for (int i = 0; i < (int)clen && idn < (int)sizeof save_buf; i++)
                    save_buf[idn++] = data[off + 8 + i];
            }
            off += 12 + (int)clen;
        }
        if (!have || w < 1 || h < 1 || depth != 8 || interlace != 0 || idn < 6 ||
            (save_buf[0] & 0x0F) != 8 ||
            ctype == 1 || ctype == 5) {
            serial_write("paint: png unsupported format\n");
            return;
        }
        if (w > CW) w = CW;
        if (h > CH) h = CH;
        int channels = (ctype == 0) ? 1 : (ctype == 2) ? 3 : (ctype == 3) ? 1 :
                       (ctype == 4) ? 2 : 4;
        unsigned long need = (unsigned long)h * ((unsigned long)w * channels + 1UL);
        unsigned long produced = 0;
        int ir = inflate_bytes(save_buf + 2, (unsigned long)(idn - 6), png_raw,
                               sizeof png_raw, &produced);
        if (ir != INFLATE_OK || produced < need) {
            serial_write("paint: png decode failed\n");
            return;
        }
        /* Undo the per-row PNG filters in place, then map to RGB pixels. */
        int bpp = channels;
        unsigned long rp = 0;
        uint8_t *prev = 0;
        for (int y = 0; y < h; y++) {
            uint8_t ft = png_raw[rp++];
            uint8_t *cur = &png_raw[rp];
            for (int i = 0; i < w * channels; i++) {
                uint8_t a = i >= bpp ? cur[i - bpp] : 0;
                uint8_t b = prev ? prev[i] : 0;
                uint8_t c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                if (ft == 1) cur[i] = (uint8_t)(cur[i] + a);
                else if (ft == 2) cur[i] = (uint8_t)(cur[i] + b);
                else if (ft == 3) cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1));
                else if (ft == 4) {
                    int pa = (int)b - (int)c, pb = (int)a - (int)c, pc = pa + pb;
                    if (pa < 0) pa = -pa;
                    if (pb < 0) pb = -pb;
                    if (pc < 0) pc = -pc;
                    int pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                    cur[i] = (uint8_t)(cur[i] + pr);
                }
            }
            for (int x = 0; x < w; x++) {
                uint8_t r = 0, g = 0, bl = 0;
                const uint8_t *p = &cur[x * channels];
                if (ctype == 0 || ctype == 4) r = g = bl = p[0];
                else if (ctype == 2 || ctype == 6) { r = p[0]; g = p[1]; bl = p[2]; }
                else {
                    int idx = p[0];
                    if (idx < pal_n) { r = pal[idx * 3]; g = pal[idx * 3 + 1]; bl = pal[idx * 3 + 2]; }
                }
                canvas[y * CW + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | bl;
            }
            prev = cur;
            rp += (unsigned long)w * channels;
        }
        img_w = w; img_h = h;
        serial_write("paint: png decoded " );
        serial_write_dec((uint64_t)w);
        serial_write("x");
        serial_write_dec((uint64_t)h);
        serial_write(" type=");
        serial_write_dec((uint64_t)ctype);
        serial_write("\n");
    } else if (data[0] == 'P' && data[1] == 'A' && data[5] == '2' && sz > 15) {
        for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
        int rw = data[7] | (data[8] << 8);
        int rh = data[11] | (data[12] << 8);
        if (rw < 16) rw = 16;
        if (rw > CW) rw = CW;
        if (rh < 16) rh = 16;
        if (rh > CH) rh = CH;
        img_w = rw; img_h = rh;
        int off = 15, pos = 0, total = rw * rh;
        while (off + 5 <= sz && pos < total) {
            int cnt = data[off] | (data[off + 1] << 8);
            uint32_t col = ((uint32_t)data[off + 2] << 16) | ((uint32_t)data[off + 3] << 8) | data[off + 4];
            for (int k = 0; k < cnt && pos < total; k++) {
                int y = pos / rw, x = pos % rw;
                canvas[y * CW + x] = col;
                pos++;
            }
            off += 5;
        }
    } else {
        serial_write("paint: unsupported image\n");
        return;
    }
    copy_n(filename, path, sizeof filename);
    filename_len = (int)strlen(filename);
    has_file = 1;
    paint_dirty = 0;
    log_painted("paint: loaded ", path);
    log_canvas_sum("paint: loaded checksum ");
}

#define PAINT_AUTOSAVE "/paint.autosave"
#define PAINT_META "/paint.meta"
static void paint_meta_save(void) {
    char buf[512]; int n = 0;
    const char *pre = "file="; for (int i = 0; pre[i]; i++) buf[n++] = pre[i];
    for (int i = 0; filename[i] && n < 400; i++) buf[n++] = filename[i];
    const char *m = "\nhasfile="; for (int i = 0; m[i]; i++) buf[n++] = m[i];
    buf[n++] = has_file ? '1' : '0';
    const char *k = "\ncolor="; for (int i = 0; k[i]; i++) buf[n++] = k[i];
    buf[n++] = (char)('0' + color_idx);
    const char *b = "\nbrush="; for (int i = 0; b[i]; i++) buf[n++] = b[i];
    buf[n++] = (char)('0' + brush);
    const char *t = "\ntool="; for (int i = 0; t[i]; i++) buf[n++] = t[i];
    buf[n++] = (char)('0' + tool);
    buf[n++] = '\n';
    state_save(PAINT_META, buf, n);
}
static void paint_autosave(void) {
    save_paint_path(PAINT_AUTOSAVE);
    paint_meta_save();
    serial_write("paint: autosaved\n");
}
static void paint_restore(void) {
    char buf[512];
    if (state_load(PAINT_META, buf, (int)sizeof buf) <= 0) return;
    if (vfs_exists(PAINT_AUTOSAVE)) {
        load_paint_path(PAINT_AUTOSAVE);
        char savedname[128]; int sl = 0, save_has = 0;
        for (int i = 0; i < (int)sizeof savedname - 1; i++) savedname[i] = '\0';
        int p = 0;
        while (buf[p]) {
            int e = p; while (buf[e] && buf[e] != '\n') e++;
            char line[160]; int l = e - p; if (l > 159) l = 159;
            for (int i = 0; i < l; i++) line[i] = buf[p + i];
            line[l] = '\0';
            if (strncmp(line, "file=", 5) == 0) {
                sl = 0; while (line[5 + sl] && sl < 127) { savedname[sl] = line[5 + sl]; sl++; }
                savedname[sl] = '\0';
            } else if (strncmp(line, "hasfile=", 8) == 0) save_has = (line[8] == '1');
            else if (strncmp(line, "color=", 6) == 0) { int c = line[6] - '0'; if (c >= 0 && c < 8) { color_idx = c; color_sampled = 0; } }
            else if (strncmp(line, "brush=", 6) == 0) { int b = line[6] - '0'; if (b >= 1 && b <= 8) brush = b; }
            else if (strncmp(line, "tool=", 5) == 0) { int t = line[5] - '0'; if (t >= 0 && t <= 6) tool = t; }
            p = e; if (buf[p] == '\n') p++;
        }
        copy_n(filename, savedname, sizeof filename);
        filename_len = (int)strlen(filename);
        has_file = save_has;
        log_painted("paint: restored autosave ", PAINT_AUTOSAVE);
    }
}

static void sel_normalize(int *x0, int *y0, int *w, int *h) {
    int ax = shape_x0, ay = shape_y0, bx = sel_x1, by = sel_y1;
    if (bx < ax) { int t = ax; ax = bx; bx = t; }
    if (by < ay) { int t = ay; ay = by; by = t; }
    if (ax < 0) ax = 0;
    if (ay < 0) ay = 0;
    if (bx >= CW) bx = CW - 1;
    if (by >= CH) by = CH - 1;
    *x0 = ax; *y0 = ay; *w = bx - ax + 1; *h = by - ay + 1;
}

static void sel_move_apply(int nx, int ny) {
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx + clip_w > CW) nx = CW - clip_w;
    if (ny + clip_h > CH) ny = CH - clip_h;
    for (int i = 0; i < CW * CH; i++) canvas[i] = shape_backup[i];
    for (int y = 0; y < clip_h; y++)
        for (int x = 0; x < clip_w; x++)
            canvas[(sel_src_y0 + y) * CW + sel_src_x0 + x] = 0xFFFFFFu;
    for (int y = 0; y < clip_h; y++)
        for (int x = 0; x < clip_w; x++)
            canvas[(ny + y) * CW + nx + x] = clip_buf[y * clip_w + x];
    clip_x0 = nx; clip_y0 = ny;
    sel_x1 = nx + clip_w - 1; sel_y1 = ny + clip_h - 1;
}

static void sel_copy(void) {
    if (!clip_valid || clip_w <= 0 || clip_h <= 0) { serial_write("paint: copy empty\n"); return; }
    for (int y = 0; y < clip_h; y++)
        for (int x = 0; x < clip_w; x++)
            clip_buf[y * clip_w + x] = canvas[(clip_y0 + y) * CW + clip_x0 + x];
    clip_data_valid = 1;
    clip_data_x0 = clip_x0; clip_data_y0 = clip_y0;
    clip_data_w = clip_w; clip_data_h = clip_h;
    serial_write("paint: copy ");
    serial_write_dec((uint64_t)clip_w);
    serial_write("x");
    serial_write_dec((uint64_t)clip_h);
    serial_write(" at ");
    serial_write_dec((uint64_t)clip_x0);
    serial_write(",");
    serial_write_dec((uint64_t)clip_y0);
    serial_write("\n");
}

static void sel_cut(void) {
    if (!clip_valid || clip_w <= 0 || clip_h <= 0) { serial_write("paint: cut empty\n"); return; }
    for (int y = 0; y < clip_h; y++)
        for (int x = 0; x < clip_w; x++)
            clip_buf[y * clip_w + x] = canvas[(clip_y0 + y) * CW + clip_x0 + x];
    clip_data_valid = 1;
    clip_data_x0 = clip_x0; clip_data_y0 = clip_y0;
    clip_data_w = clip_w; clip_data_h = clip_h;
    undo_push();
    for (int y = 0; y < clip_h; y++)
        for (int x = 0; x < clip_w; x++) {
            int dx = clip_x0 + x, dy = clip_y0 + y;
            if (dx < 0 || dy < 0 || dx >= CW || dy >= CH) continue;
            canvas[dy * CW + dx] = 0xFFFFFF;
        }
    serial_write("paint: cut ");
    serial_write_dec((uint64_t)clip_w);
    serial_write("x");
    serial_write_dec((uint64_t)clip_h);
    serial_write(" at ");
    serial_write_dec((uint64_t)clip_x0);
    serial_write(",");
    serial_write_dec((uint64_t)clip_y0);
    serial_write("\n");
    paint_dirty = 1; serial_write("paint: changed\n");
}

static void sel_paste(void) {
    if (!clip_data_valid || clip_data_w <= 0 || clip_data_h <= 0) { serial_write("paint: paste empty\n"); return; }
    int w = clip_data_w, h = clip_data_h;
    int px = clip_data_x0 + 8, py = clip_data_y0 + 8;
    if (px + w > CW) px = CW - w;
    if (py + h > CH) py = CH - h;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    undo_push();
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int dx = px + x, dy = py + y;
            if (dx < 0 || dy < 0 || dx >= CW || dy >= CH) continue;
            canvas[dy * CW + dx] = clip_buf[y * clip_data_w + x];
        }
    }
    clip_x0 = px; clip_y0 = py; clip_w = w; clip_h = h;
    shape_x0 = px; shape_y0 = py;
    sel_x1 = px + w - 1; sel_y1 = py + h - 1;
    clip_valid = 1;
    serial_write("paint: paste ");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write(" at ");
    serial_write_dec((uint64_t)px);
    serial_write(",");
    serial_write_dec((uint64_t)py);
    serial_write("\n");
    paint_dirty = 1; serial_write("paint: changed\n");
}

static void text_begin(int cx, int cy) {
    text_edit = 1;
    text_len = 0;
    text_buf[0] = '\0';
    text_x = cx; text_y = cy;
    serial_write("paint: text at ");
    serial_write_dec((uint64_t)cx);
    serial_write(",");
    serial_write_dec((uint64_t)cy);
    serial_write("\n");
}

static void text_commit(void) {
    if (!text_edit) return;
    if (text_len > 0) {
        int cp[4];
        gfx_get_clip(&cp[0], &cp[1], &cp[2], &cp[3]);
        undo_push();
        uint32_t col = eraser ? 0xFFFFFF : cur_color();
        gfx_set_target(canvas, CW, CH);
        gfx_reset_clip();
        gfx_text_ui(text_x, text_y, text_buf, col);
        gfx_set_target(0, 0, 0);
        gfx_set_clip(cp[0], cp[1], cp[2], cp[3]);
        serial_write("paint: text \"");
        serial_write(text_buf);
        serial_write("\" at ");
        serial_write_dec((uint64_t)text_x);
        serial_write(",");
        serial_write_dec((uint64_t)text_y);
        serial_write("\n");
        paint_dirty = 1; serial_write("paint: changed\n");
    }
    text_edit = 0;
    text_len = 0;
    text_buf[0] = '\0';
}

void paint_drop_file(const char *path)
{
    if (!active || !path || !path[0]) return;
    int pl = (int)strlen(path);
    int ok = 0;
    if (pl > 4 && path[pl-4] == '.') {
        const char *e = path + pl - 3;
        if ((e[0]=='p'||e[0]=='P') && (e[1]=='n'||e[1]=='N') && (e[2]=='g'||e[2]=='G')) ok = 1;
        if ((e[0]=='b'||e[0]=='B') && (e[1]=='m'||e[1]=='M') && (e[2]=='p'||e[2]=='P')) ok = 1;
    }
    if (!ok) {
        serial_write("paint: drop refused ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    if (paint_dirty) {
        drop_pending = 1;
        int i = 0;
        while (path[i] && i < 159) { drop_path[i] = path[i]; i++; }
        drop_path[i] = '\0';
        serial_write("paint: drop confirm ");
        serial_write(path);
        serial_write("\n");
        return;
    }
    serial_write("paint: drop open ");
    serial_write(path);
    serial_write("\n");
    load_paint_path(path);
    paint_dirty = 0;
}

/* ---- drawing helpers ---- */
void paint_open(void) {
    active = 1;
    img_w = CW; img_h = CH; zoom_pct = 100; size_dlg = 0; clip_data_valid = 0;
    canvas_clear();
    filename[0] = '\0'; filename_len = 0; has_file = 0;
    dialog = 0; dlg_buf[0] = '\0'; dlg_len = 0; dlg_sel = 0;
    vfs_mkdir("/Users/user");
    copy_n(dlg_dir, "/Users/user", sizeof dlg_dir);
    color_idx = 0; brush = 2; eraser = 0; tool = 0;
    sample_color = 0; color_sampled = 0;
    clip_valid = 0; sel_dragging = 0; sel_moving = 0; text_edit = 0; text_len = 0; text_buf[0] = '\0';
    undo_n = 0;
    redo_n = 0;
    prev_x = -1; prev_y = -1; was_left = 0; stroke_pixels = 0; stroking = 0;
    esc_state = 0;
    close_pending = 0; close_after_save = 0;
    paint_restore();
    paint_dirty = 0;
    drop_pending = 0;
    serial_write("paint: opened\n");
    serial_write("paint: dossier enregistrement /Users/user\n");
}
void paint_open_file(const char *path) {
    paint_open();
    if (path && path[0])
        load_paint_path(path);
}
int paint_active(void) { return active; }
int paint_capturing(void) { return active && (stroking || was_left); }
void paint_close(void) { if (!active) return; close_pending = 0; close_after_save = 0; paint_autosave(); active = 0; stroking = 0; dialog = 0; size_dlg = 0; text_edit = 0; sel_dragging = 0; serial_write("paint: closed\n"); }
static void paint_close_discard(void) {
    if (!active) return;
    close_pending = 0; close_after_save = 0; paint_dirty = 0;
    vfs_remove(PAINT_AUTOSAVE);
    vfs_remove(PAINT_META);
    active = 0; stroking = 0; dialog = 0; size_dlg = 0; text_edit = 0; sel_dragging = 0;
    serial_write("paint: closed\n");
}
static void paint_close_choose(int act) {
    close_focus = 0;
    if (act == 0) {
        close_pending = 0;
        serial_write("paint: close save\n");
        if (has_file) {
            save_paint_path(filename);
            paint_close();
        } else {
            close_after_save = 1;
            dlg_open(1, dlg_dir);
        }
    } else if (act == 1) {
        close_pending = 0;
        serial_write("paint: close discard\n");
        paint_close_discard();
    } else {
        close_pending = 0;
        close_after_save = 0;
        serial_write("paint: close cancel\n");
    }
}
int paint_request_close(void) {
    if (!active) return 0;
    if (paint_dirty) {
        close_focus = 0;
        close_pending = 1;
        serial_write("paint: close confirm\n");
        return 1;
    }
    return 0;
}


static int dialog_is_dir(const char *path) {
    if (vfs_isdir(path) == 1) return 1;
    const char *p = path;
    if (p[0] == '/') p++;
    if (p[0] == '\0') return 1;
    char pre[128]; int n = 0;
    while (p[n] && n < 120) { pre[n] = p[n]; n++; }
    pre[n++] = '/'; pre[n] = '\0';
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if (de.namelen > (uint64_t)n && strncmp(de.name, pre, (size_t)n) == 0) return 1;
    }
    return 0;
}

static void dlg_new_folder(void) {
    const char *base = "Nouveau dossier";
    char name[64]; int ni = 0; while (base[ni] && ni < 63) { name[ni] = base[ni]; ni++; } name[ni] = '\0';
    char full[160];
    for (int attempt = 0; attempt < 100; attempt++) {
        if (attempt > 0) {
            int j = 0; while (base[j] && j < 63) { name[j] = base[j]; j++; } name[j] = '\0';
            char suffix[16]; int si = 0; suffix[si++] = ' '; suffix[si++] = '(';
            int v = attempt + 1; char tmp[8]; int ti = 0;
            if (v >= 10) tmp[ti++] = (char)('0' + v / 10);
            tmp[ti++] = (char)('0' + v % 10); tmp[ti] = '\0';
            for (int k = 0; tmp[k] && si < 14; k++) suffix[si++] = tmp[k];
            suffix[si++] = ')'; suffix[si] = '\0';
            int ln = 0; while (name[ln]) ln++;
            for (int k = 0; suffix[k] && ln < 63; k++) name[ln++] = suffix[k];
            name[ln] = '\0';
        }
        path_join(full, sizeof full, dlg_dir, name);
        if (!vfs_exists(full)) break;
    }
    serial_write("paint: dialog new folder\n");
    int64_t r = vfs_mkdir(full);
    if (r == 0) {
        serial_write("paint: mkdir "); serial_write(full); serial_write("\n");
        disk_save();
        dlg_goto(dlg_dir);
    } else {
        serial_write("paint: mkdir fail\n");
    }
}

static void dlg_accept(void) {
    if (dlg_buf[0] == '\0') {
        if (dlg_sel >= 0 && dlg_sel < dlg_count && dlg_isdir[dlg_sel]) {
            dlg_goto(dlg_full[dlg_sel]);
            return;
        }
        if (dlg_sel >= 0 && dlg_sel < dlg_count) copy_n(dlg_buf, dlg_full[dlg_sel], sizeof dlg_buf);
        dlg_len = (int)strlen(dlg_buf);
    }
    if (dlg_buf[0] == '\0') return;
    char target[160];
    path_join(target, sizeof target, dlg_dir, dlg_buf);
    if (dialog_is_dir(target)) {
        dlg_goto(target);
        return;
    }
    serial_write("paint: dialog accept ");
    serial_write(target);
    serial_write("\n");
    if (dialog == 1) {
        if (!has_ext(target)) {
            int n = (int)strlen(target);
            if (n + 5 < (int)sizeof target) {
                const char *ext = ".png";
                if (target[n - 1] != '.') { for (int i = 0; ext[i]; i++) target[n++] = ext[i]; }
                target[n] = '\0';
            }
        }
        if (vfs_exists(target)) {
            dlg_overwrite = 1;
            int i = 0; while (target[i] && i < 159) { dlg_overwrite_target[i] = target[i]; i++; }
            dlg_overwrite_target[i] = '\0';
            serial_write("paint: overwrite confirm\n");
            return;
        }
        save_paint_path(target);
        dlg_close();
        if (close_after_save) { close_after_save = 0; paint_close(); }
    } else if (dialog == 2) {
        load_paint_path(target);
        dlg_close();
    }
}

static void dlg_key(int ch) {
    if (dlg_overwrite) {
        if (ch == 'y' || ch == 'Y' || ch == 'o' || ch == 'O' || ch == '\n') {
            dlg_overwrite = 0;
            save_paint_path(dlg_overwrite_target);
            dlg_close();
            if (close_after_save) { close_after_save = 0; paint_close(); }
        } else if (ch == 'n' || ch == 'N' || ch == 27) {
            dlg_overwrite = 0;
        }
        return;
    }
    if (ch == 14) { dlg_new_folder(); return; }
    if (ch == 27) { close_after_save = 0; dlg_close(); return; }
    if (ch == '\n') { dlg_accept(); return; }
    if (ch == '\b') {
        if (dlg_len > 0) { dlg_len--; dlg_buf[dlg_len] = '\0'; }
        else {
            char par[128]; path_parent(dlg_dir, par, sizeof par);
            dlg_goto(par);
        }
        return;
    }
    if (ch == '\t') {
        if (dlg_count > 0) { dlg_sel = (dlg_sel + 1) % dlg_count; return; }
    }
    if (ch >= 32 && ch < 127 && dlg_len < 120) {
        dlg_buf[dlg_len++] = (char)ch; dlg_buf[dlg_len] = '\0';
    }
}

void paint_key(int ch) {
    if (!active) return;
    if (close_pending) {
        if (ch == '\t') { close_focus = (close_focus + 1) % 3; return; }
        int act = (ch == '\n') ? close_focus : (ch == 'y' || ch == 'Y') ? 0 : (ch == 'n' || ch == 'N') ? 1 : (ch == 27) ? 2 : -1;
        if (act >= 0) paint_close_choose(act);
        return;
    }
    if (drop_pending) {
        if (ch == 'y' || ch == 'Y' || ch == 'o' || ch == 'O' || ch == '\n') {
            drop_pending = 0;
            serial_write("paint: drop replace ");
            serial_write(drop_path);
            serial_write("\n");
            load_paint_path(drop_path);
            paint_dirty = 0;
        } else if (ch == 'n' || ch == 'N' || ch == 27) {
            drop_pending = 0;
            serial_write("paint: drop cancel\n");
        }
        return;
    }
    if (size_dlg) { size_dialog_key(ch); return; }
    if (text_edit) {
        if (ch == 27) {
            serial_write("paint: text cancel\n");
            text_edit = 0; text_len = 0; text_buf[0] = '\0';
            return;
        }
        if (ch == '\n' || ch == '\r') { text_commit(); return; }
        if (ch == '\b' || ch == 127) {
            if (text_len > 0) { text_len--; text_buf[text_len] = '\0'; }
            return;
        }
        if (ch >= 32 && ch < 127 && text_len < 40) {
            text_buf[text_len++] = (char)ch;
            text_buf[text_len] = '\0';
        }
        return;
    }
    /* Arrow key escape sequences (ESC [ A/B/C/D, optionally prefixed by params). */
    if (esc_state == 1 && timer_ticks() - esc_tick > 40) {
        esc_state = 0;
        if (dialog) { dlg_close(); return; }
    }
    if (esc_state) {
        if (esc_state == 1) {
            if (ch == '[') { esc_state = 2; esc_num = 0; esc_mod = 0; return; }
            esc_state = 0;
            if (ch == 27) {
                if (dialog) dlg_close(); else paint_close();
                return;
            }
        } else if (esc_state == 2) {
            if (ch >= '0' && ch <= '9') { esc_num = esc_num * 10 + (ch - '0'); return; }
            if (ch == ';') { esc_mod = 0; return; }
            esc_state = 0;
            if (dialog) {
                if (ch == 'A' && dlg_sel > 0) dlg_sel--;
                else if (ch == 'B' && dlg_sel < dlg_count - 1) dlg_sel++;
                else if (ch == 'C' || ch == 'D') { /* keep list */ }
                return;
            }
            return;
        }
    }
    if (ch == 27) { esc_state = 1; esc_tick = timer_ticks(); return; }
    if (dialog) { dlg_key(ch); return; }

    /* normal mode */
    if (ch == 'q' || ch == 'Q') { paint_close(); return; }
    if (ch == '1' || ch == 'b' || ch == 'B') { tool_select(0); return; }
    if (ch == '2' || ch == 'l' || ch == 'L') { tool_select(1); return; }
    if (ch == '3' || ch == 'r' || ch == 'R') { tool_select(2); return; }
    if (ch == '4' || ch == 'k' || ch == 'K') { tool_select(3); return; }
    if (ch == '5' || ch == 'f' || ch == 'F') { tool_select(4); return; }
    if (ch == '6' || ch == 'm' || ch == 'M') { tool_select(5); return; }
    if (ch == '7' || ch == 't' || ch == 'T') { tool_select(6); return; }
    if (ch == '8' || ch == 'i' || ch == 'I') { tool_select(7); return; }
    if (ch == 3 || ch == 'y' || ch == 'Y') { sel_copy(); return; }
    if (ch == 22 || ch == 'v' || ch == 'V') { sel_paste(); return; }
    if (ch == 24) { sel_cut(); return; }
    if (ch == 26 || ch == 'u' || ch == 'U' || ch == 'z' || ch == 'Z') { undo_apply(); paint_dirty = 1; serial_write("paint: changed\n"); return; }
    if (ch == 25 || ch == 'j' || ch == 'J') { redo_apply(); paint_dirty = 1; serial_write("paint: changed\n"); return; }
    if (ch == 'h' || ch == 'H') { flip_canvas(1); return; }
    if (ch == 'p' || ch == 'P') { flip_canvas(0); return; }
    if (ch == 'g' || ch == 'G') { crop_to_selection(); return; }
    if (ch == 'n' || ch == 'N') {
        canvas_clear(); img_w = CW; img_h = CH;
        undo_n = 0; redo_n = 0; clip_valid = 0; stroking = 0;
        prev_x = -1; prev_y = -1;
        filename[0] = '\0'; filename_len = 0; has_file = 0; paint_dirty = 0;
        serial_write("paint: new\n"); return;
    }
    if (ch == 'o' || ch == 'O') { dlg_open(2, dlg_dir); return; }
    if (ch == 19 || ch == 's' || ch == 'S') {
        if (ch == 19) serial_write("paint: shortcut Ctrl+S\n");
        if (has_file) save_paint_path(filename);
        else dlg_open(1, dlg_dir);
        return;
    }
    if (ch == 'a' || ch == 'A') { dlg_open(1, dlg_dir); return; }
    if (ch == 'c' || ch == 'C') { color_idx = (color_idx + 1) % 8; color_sampled = 0; eraser = 0; serial_write("paint: color "); serial_write_dec((uint64_t)color_idx); serial_write("\n"); return; }
    if (ch == '+' || ch == '=') { if (brush < 8) brush++; serial_write("paint: brush "); serial_write_dec((uint64_t)brush); serial_write("\n"); return; }
    if (ch == '-' || ch == '_') { if (brush > 1) brush--; serial_write("paint: brush "); serial_write_dec((uint64_t)brush); serial_write("\n"); return; }
    if (ch == 'e' || ch == 'E') { eraser = !eraser; serial_write(eraser ? "paint: eraser on\n" : "paint: eraser off\n"); return; }
    if (ch == 'x' || ch == 'X') { undo_push(); canvas_clear(); paint_dirty = 1; serial_write("paint: cleared\n"); return; }
}

static void stamp(int x, int y) {
    uint32_t col = eraser ? 0xFFFFFF : cur_color();
    int r = brush;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int px = x + dx, py = y + dy;
            if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
            if (dx * dx + dy * dy > r * r + r) continue;
            if (canvas[py * CW + px] != col) {
                canvas[py * CW + px] = col;
                stroke_pixels++;
            }
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1) {
    int dx = (x1 > x0) ? x1 - x0 : x0 - x1;
    int dy = (y1 > y0) ? y1 - y0 : y0 - y1;
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    while (1) {
        stamp(x0, y0);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void shape_line(int x0, int y0, int x1, int y1) {
    int dx = (x1 > x0) ? x1 - x0 : x0 - x1;
    int dy = (y1 > y0) ? y1 - y0 : y0 - y1;
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    while (1) {
        stamp(x0, y0);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void shape_rect(int x0, int y0, int x1, int y1) {
    shape_line(x0, y0, x1, y0);
    shape_line(x1, y0, x1, y1);
    shape_line(x1, y1, x0, y1);
    shape_line(x0, y1, x0, y0);
}

static void shape_circle(int x0, int y0, int x1, int y1) {
    int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    int rx = (x1 > x0 ? x1 - x0 : x0 - x1) / 2;
    int ry = (y1 > y0 ? y1 - y0 : y0 - y1) / 2;
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    /* Midpoint ellipse, stamped with the current brush. */
    long long a2 = (long long)rx * rx;
    long long b2 = (long long)ry * ry;
    int x = 0, y = ry;
    /* Region 1 */
    long long d1 = b2 - a2 * ry + a2 / 4;
    while (2 * (long long)x * b2 < 2 * (long long)y * a2) {
        stamp(cx + x, cy + y);
        stamp(cx - x, cy + y);
        stamp(cx + x, cy - y);
        stamp(cx - x, cy - y);
        if (d1 < 0) {
            x++;
            d1 += 2 * (long long)b2 * x + b2;
        } else {
            x++; y--;
            d1 += 2 * (long long)b2 * x - 2 * (long long)a2 * y + b2;
        }
    }
    /* Region 2 */
    /* scale to avoid fractions: use 4*p2 */
    long long P2 = (long long)b2 * (2 * x + 1) * (2 * x + 1) +
                   4 * (long long)a2 * (y - 1) * (y - 1) - 4 * (long long)a2 * b2;
    while (y >= 0) {
        stamp(cx + x, cy + y);
        stamp(cx - x, cy + y);
        stamp(cx + x, cy - y);
        stamp(cx - x, cy - y);
        if (P2 > 0) {
            y--;
            P2 -= 4 * (long long)a2 * (2 * y - 1);
        } else {
            x++;
            y--;
            P2 += 4 * (long long)b2 * (2 * x + 1) - 4 * (long long)a2 * (2 * y - 1);
        }
        if (x > rx) break;
    }
}

static void shape_preview(int cx, int cy) {
    for (int i = 0; i < CW * CH; i++) canvas[i] = shape_backup[i];
    stroke_pixels = 0;
    if (tool == 1) shape_line(shape_x0, shape_y0, cx, cy);
    else if (tool == 2) shape_rect(shape_x0, shape_y0, cx, cy);
    else if (tool == 3) shape_circle(shape_x0, shape_y0, cx, cy);
}

static void view_dims(int *vw, int *vh) {
    *vw = img_w * zoom_pct / 100;
    *vh = img_h * zoom_pct / 100;
    if (*vw < 1) *vw = 1;
    if (*vh < 1) *vh = 1;
}

static void canvas_origin(int wx, int wy, int ww, int wh, int *ox, int *oy) {
    int vw, vh;
    view_dims(&vw, &vh);
    int x = wx + (ww - vw) / 2;
    int y = wy + TOOLBAR + (wh - TOOLBAR - vh) / 2;
    if (x < wx + 116) x = wx + 116;
    if (y < wy + TOOLBAR + 4) y = wy + TOOLBAR + 4;
    *ox = x; *oy = y;
}

static void size_dlg_geometry(int wx, int wy, int ww, int wh, int *dx, int *dy) {
    int dw = 320, dh = 196;
    int x = wx + (ww - dw) / 2, y = wy + (wh - dh) / 2;
    if (x < wx + 4) x = wx + 4;
    if (y < wy + 4) y = wy + 4;
    *dx = x; *dy = y;
}

/* Returns 1 when this frame changed paint content and needs a repaint. */
int paint_frame(int mx, int my, int left, int wx, int wy, int ww, int wh) {
    if (!active) return 0;
    int press = left && !was_left;
    if (press && size_dlg) {
        int dx, dy;
        size_dlg_geometry(wx, wy, ww, wh, &dx, &dy);
        if (mx >= dx + 116 && mx < dx + 200 && my >= dy + 52 && my < dy + 76) {
            size_field = 0; size_last_field = 0; size_fresh[0] = 1; was_left = left; return 1;
        }
        if (mx >= dx + 116 && mx < dx + 200 && my >= dy + 86 && my < dy + 110) {
            size_field = 1; size_last_field = 1; size_fresh[1] = 1; was_left = left; return 1;
        }
        if (mx >= dx + 14 && mx < dx + 220 && my >= dy + 112 && my < dy + 138) {
            size_keep = !size_keep;
            serial_write("paint: size keep ratio ");
            serial_write_dec((uint64_t)(size_keep ? 1 : 0));
            serial_write("\n");
            if (size_keep) size_sync_other(size_last_field);
            was_left = left; return 1;
        }
        int f = (my >= dy + 52 && my < dy + 76) ? 0 : ((my >= dy + 86 && my < dy + 110) ? 1 : -1);
        if (f >= 0 && my >= (f ? dy + 86 : dy + 52) && my < (f ? dy + 110 : dy + 76)) {
            if (mx >= dx + 206 && mx < dx + 230) {
                size_last_field = f;
                int v = size_field_val(f);
                if (v <= 0) v = f ? img_h : img_w;
                v -= 8;
                v = size_clamp_dim(f, v);
                size_field_set(f, v);
                serial_write(f ? "paint: size height " : "paint: size width ");
                serial_write_dec((uint64_t)v);
                serial_write("\n");
                size_sync_other(f);
            }
            if (mx >= dx + 234 && mx < dx + 258) {
                size_last_field = f;
                int v = size_field_val(f);
                if (v <= 0) v = f ? img_h : img_w;
                v += 8;
                v = size_clamp_dim(f, v);
                size_field_set(f, v);
                serial_write(f ? "paint: size height " : "paint: size width ");
                serial_write_dec((uint64_t)v);
                serial_write("\n");
                size_sync_other(f);
            }
        }
        if (mx >= dx + 116 && mx < dx + 200 && my >= dy + 140 && my < dy + 166) {
            size_dialog_apply();
            was_left = left; return 1;
        }
        if (mx >= dx + 208 && mx < dx + 292 && my >= dy + 140 && my < dy + 166) {
            size_dlg = 0;
            serial_write("paint: size dialog cancelled\n");
            was_left = left; return 1;
        }
        was_left = left; return 1;
    }
    if (press && close_pending) {
        int dw = 460, dh = 170;
        int dx = wx + (ww - dw) / 2, dy = wy + (wh - dh) / 2;
        if (dx < wx + 4) dx = wx + 4;
        if (dy < wy + 4) dy = wy + 4;
        int by = dy + dh - 42, bx = dx + dw - 12 - 372;
        if (my >= by && my < by + 30 && mx >= bx) {
            if (mx < bx + 100) { paint_close_choose(0); was_left = left; return 1; }
            if (mx >= bx + 108 && mx < bx + 272) { paint_close_choose(1); was_left = left; return 1; }
            if (mx >= bx + 280 && mx < bx + 372) { paint_close_choose(2); was_left = left; return 1; }
        }
        was_left = left; return 1;
    }
    if (press && dialog) {
        int dx = wx + 16, dy = wy + 14, dw = ww - 32, dh = wh - 28;
        int okx = dx + dw - 190, cx = dx + dw - 98, by = dy + dh - 34;
        int up_x = dx + 10, up_y = dy + 52;
        if (mx >= up_x && mx < up_x + 74 && my >= up_y && my < up_y + 24) {
            char par[128]; path_parent(dlg_dir, par, sizeof par); dlg_goto(par);
            was_left = left; return 1;
        }
        /* Type filter chips. */
        if (my >= dy + 52 && my < dy + 76 && mx >= dx + 140) {
            int fi = (mx - (dx + 140)) / 110;
            if (fi >= 0 && fi < PNT_FILTER_N) {
                pnt_filter = fi;
                dlg_refresh();
                serial_write("paint: dialog filter ");
                serial_write_dec((uint64_t)pnt_filter);
                serial_write(" ");
                serial_write(pnt_filter_label[pnt_filter]);
                serial_write("\n");
                log_pnt_features();
                was_left = left; return 1;
            }
        }
        if (mx >= okx && mx < okx + 84 && my >= by && my < by + 28) { dlg_accept(); was_left = left; return 1; }
        if (mx >= cx && mx < cx + 84 && my >= by && my < by + 28) { dlg_close(); was_left = left; return 1; }
        int ly = dy + 114 + 18;
        int rows = (dh - 114 - 42 - 20) / 18; if (rows > 16) rows = 16; if (rows < 1) rows = 1;
        if (mx >= dx + 8 && mx < dx + 140) {
            for (int i = 0; i < pnt_tree_count && i < rows; i++) {
                int ry = ly + i * 18;
                if (my >= ry - 2 && my < ry + 16) {
                    if (pnt_tree_full[i][0] == '@') {
                        if (pnt_tree_full[i][1] == 'n') {
                            dlg_place = 2;
                            serial_write("paint: dialog nav network shares=0\n");
                            was_left = left; return 1;
                        }
                        dlg_goto("/");
                        dlg_place = 1;
                        serial_write("paint: dialog nav pc /\n");
                        was_left = left; return 1;
                    }
                    dlg_goto(pnt_tree_full[i]);
                    serial_write("paint: dialog tree ");
                    serial_write(pnt_tree_full[i]);
                    serial_write("\n");
                    was_left = left; return 1;
                }
            }
        }
        for (int i = 0; i < dlg_count && i < rows; i++) {
            int ry = ly + i * 18;
            if (mx >= dx + 146 && mx < dx + dw - 8 && my >= ry - 2 && my < ry + 16) {
                dlg_sel = i;
                if (dlg_isdir[i]) {
                    dlg_goto(dlg_full[i]);
                } else {
                    copy_n(dlg_buf, dlg_names[i], sizeof dlg_buf);
                    dlg_len = (int)strlen(dlg_buf);
                    serial_write("paint: dialog select ");
                    serial_write(dlg_names[i]);
                    serial_write("\n");
                }
                was_left = left; return 1;
            }
        }
        was_left = left; return 1;
    }
    if (press && dialog == 0 && mx >= wx && mx < wx + ww && my >= wy && my < wy + 36) {
        if (mx >= wx + 4 && mx < wx + 52) {
            canvas_clear(); img_w = CW; img_h = CH;
            undo_n = 0; redo_n = 0; clip_valid = 0; stroking = 0;
            prev_x = -1; prev_y = -1;
            filename[0] = '\0'; filename_len = 0; has_file = 0;
            serial_write("paint: new\n");
        } else if (mx >= wx + 56 && mx < wx + 104) {
            dlg_open(2, dlg_dir);
        } else if (mx >= wx + 108 && mx < wx + 156) {
            if (has_file) save_paint_path(filename); else dlg_open(1, dlg_dir);
        } else if (mx >= wx + 160 && mx < wx + 224) {
            dlg_open(1, dlg_dir);
        } else if (mx >= wx + 224 && mx < wx + 258) {
            paint_export_pdf();
        } else {
            int base = wx + 268;
            for (int i = 0; i < 8; i++) {
                int x = base + i * 24;
                if (mx >= x && mx < x + 20) { color_idx = i; color_sampled = 0; eraser = 0; serial_write("paint: color "); serial_write_dec((uint64_t)color_idx); serial_write("\n"); }
            }
            if (mx >= base + 8 * 24 + 8 && mx < base + 8 * 24 + 28) { if (brush > 1) brush--; serial_write("paint: brush "); serial_write_dec((uint64_t)brush); serial_write("\n"); }
            if (mx >= base + 8 * 24 + 32 && mx < base + 8 * 24 + 52) { if (brush < 8) brush++; serial_write("paint: brush "); serial_write_dec((uint64_t)brush); serial_write("\n"); }
            if (mx >= base + 8 * 24 + 60 && mx < base + 8 * 24 + 108) { eraser = !eraser; serial_write(eraser ? "paint: eraser on\n" : "paint: eraser off\n"); }
            if (mx >= base + 8 * 24 + 112 && mx < base + 8 * 24 + 160) {
                canvas_clear(); serial_write("paint: cleared\n");
            }
        }
        was_left = left;
        return 1;
    }

    /* Action toolbar row (Retablir, Retour H, Retour V, Rogner): a real second
     * toolbar row under the main one, no longer squeezed into the status bar. */
    if (press && dialog == 0) {
        static const int aw[4] = { 58, 58, 58, 52 };
        int bx = wx + ww - 273, by = wy + 40;
        for (int i = 0; i < 4; i++) {
            if (mx >= bx && mx < bx + aw[i] && my >= by && my < by + 17) {
                if (i == 0) { redo_apply(); paint_dirty = 1; serial_write("paint: changed\n"); }
                else if (i == 1) flip_canvas(1);
                else if (i == 2) flip_canvas(0);
                else crop_to_selection();
                was_left = left; return 1;
            }
            bx += aw[i] + 3;
        }
    }

    /* Bottom-left controls: image size dialog and zoom 100/200/400 %. */
    if (press && dialog == 0) {
        int ctl_y = wy + TOOLBAR + 12 + 10 * 32 + 22;
        if (mx >= wx + 12 && mx < wx + 108 && my >= ctl_y && my < ctl_y + 24) {
            size_dialog_open();
            was_left = left; return 1;
        }
        static const int zvals[3] = { 100, 200, 400 };
        for (int i = 0; i < 3; i++) {
            int zx = wx + 12 + i * 32;
            if (mx >= zx && mx < zx + 30 && my >= ctl_y + 28 && my < ctl_y + 50) {
                zoom_set(zvals[i]);
                was_left = left; return 1;
            }
        }
    }

    /* Left tool sidebar (outside the canvas, so the canvas origin is unchanged). */
    if (press && dialog == 0 && mx >= wx + 8 && mx < wx + 120 &&
        my >= wy + TOOLBAR + 8 && my < wy + TOOLBAR + 8 + 10 * 32) {
        int ti = (my - (wy + TOOLBAR + 8)) / 32;
        if (ti < 5) tool_select(ti);
        else if (ti == 5) { eraser = !eraser; tool = 0; serial_write(eraser ? "paint: eraser on\n" : "paint: eraser off\n"); }
        else if (ti == 6) { undo_apply(); paint_dirty = 1; serial_write("paint: changed\n"); }
        else if (ti == 7) tool_select(5);
        else if (ti == 8) tool_select(6);
        else if (ti == 9) tool_select(7);
        was_left = left;
        return 1;
    }

    int ox, oy, vw, vh;
    canvas_origin(wx, wy, ww, wh, &ox, &oy);
    view_dims(&vw, &vh);
    int cx = ((mx - ox) * 100) / zoom_pct;
    int cy = ((my - oy) * 100) / zoom_pct;
    int in_view = mx >= ox && mx < ox + vw && my >= oy && my < oy + vh;
    if (press) {
        if (dialog == 0 && in_view && cx >= 0 && cy >= 0 && cx < img_w && cy < img_h) {
            if (tool != 7) paint_dirty = 1;
            if (tool == 7) {
                uint32_t pix = canvas[cy * CW + cx] & 0xFFFFFFu;
                sample_color = pix;
                color_sampled = 1;
                eraser = 0;
                char line[64]; int n = 0;
                const char *pre = "paint: pipette ";
                while (*pre) line[n++] = *pre++;
                char tmp[12]; int ti = 0; int v = cx;
                if (v == 0) tmp[ti++] = '0';
                else { char t2[12]; int t3 = 0; while (v > 0) { t2[t3++] = (char)('0' + v % 10); v /= 10; } while (t3 > 0) tmp[ti++] = t2[--t3]; }
                for (int k = 0; k < ti; k++) line[n++] = tmp[k];
                line[n++] = ',';
                ti = 0; v = cy;
                if (v == 0) tmp[ti++] = '0';
                else { char t2[12]; int t3 = 0; while (v > 0) { t2[t3++] = (char)('0' + v % 10); v /= 10; } while (t3 > 0) tmp[ti++] = t2[--t3]; }
                for (int k = 0; k < ti; k++) line[n++] = tmp[k];
                const char *mid = " color=";
                while (*mid) line[n++] = *mid++;
                const char *hex = "0123456789abcdef";
                for (int sh = 20; sh >= 0; sh -= 4) line[n++] = hex[(pix >> sh) & 15];
                line[n++] = '\n'; line[n] = '\0';
                serial_write(line);
                tool_select(0);
                was_left = left;
                return 1;
            }
            if (tool == 6) {
                text_begin(cx, cy);
                was_left = left;
                return 1;
            }
            if (tool == 5) {
                if (clip_valid && clip_w > 0 && clip_h > 0) {
                    int hx0 = clip_x0, hy0 = clip_y0;
                    int hx1 = clip_x0 + clip_w - 1, hy1 = clip_y0 + clip_h - 1;
                    int hxs[8] = { hx0, (hx0 + hx1) / 2, hx1, hx1, hx1, (hx0 + hx1) / 2, hx0, hx0 };
                    int hys[8] = { hy0, hy0, hy0, (hy0 + hy1) / 2, hy1, hy1, hy1, (hy0 + hy1) / 2 };
                    for (int hi = 0; hi < 8; hi++) {
                        if (cx >= hxs[hi] - 4 && cx <= hxs[hi] + 4 &&
                            cy >= hys[hi] - 4 && cy <= hys[hi] + 4) {
                            undo_push();
                            sel_rz_handle = hi;
                            sel_resizing = 1;
                            sel_moving = 0;
                            sel_dragging = 0;
                            stroking = 1;
                            was_left = left;
                            return 1;
                        }
                    }
                }
                if (clip_valid && cx >= clip_x0 && cx < clip_x0 + clip_w &&
                    cy >= clip_y0 && cy < clip_y0 + clip_h) {
                    undo_push();
                    for (int i = 0; i < CW * CH; i++) shape_backup[i] = canvas[i];
                    for (int y = 0; y < clip_h; y++)
                        for (int x = 0; x < clip_w; x++)
                            clip_buf[y * clip_w + x] = canvas[(clip_y0 + y) * CW + clip_x0 + x];
                    sel_src_x0 = clip_x0; sel_src_y0 = clip_y0;
                    sel_move_dx = cx - clip_x0; sel_move_dy = cy - clip_y0;
                    sel_moving = 1; sel_dragging = 0; stroking = 1;
                    sel_move_apply(clip_x0, clip_y0);
                    was_left = left;
                    return 1;
                }
                clip_valid = 0; sel_moving = 0;
                shape_x0 = cx; shape_y0 = cy;
                sel_x1 = cx; sel_y1 = cy;
                sel_dragging = 1;
                stroking = 1;
                was_left = left;
                return 1;
            }
            if (tool == 4) {
                undo_push();
                flood_fill(cx, cy);
                was_left = left;
                return 1;
            }
            if (tool >= 1 && tool <= 3) {
                undo_push();
                for (int i = 0; i < CW * CH; i++) shape_backup[i] = canvas[i];
                shape_x0 = cx; shape_y0 = cy;
                stroking = 1;
                stroke_pixels = 0;
                prev_x = cx; prev_y = cy;
                was_left = left;
                return 1;
            }
            undo_push();
            stroking = 1;
            stroke_pixels = 0;
            prev_x = cx; prev_y = cy;
            stamp(cx, cy);
            was_left = left;
            return 1;
        }
    } else if (left && stroking) {
        if (tool == 5) {
            if (sel_resizing) {
                if (cx < 0) cx = 0;
                if (cx >= img_w) cx = img_w - 1;
                if (cy < 0) cy = 0;
                if (cy >= img_h) cy = img_h - 1;
                int x0 = clip_x0, y0 = clip_y0;
                int x1 = clip_x0 + clip_w - 1, y1 = clip_y0 + clip_h - 1;
                if (sel_rz_handle == 0 || sel_rz_handle == 6 || sel_rz_handle == 7) x0 = cx;
                if (sel_rz_handle == 2 || sel_rz_handle == 3 || sel_rz_handle == 4) x1 = cx;
                if (sel_rz_handle == 0 || sel_rz_handle == 1 || sel_rz_handle == 2) y0 = cy;
                if (sel_rz_handle == 4 || sel_rz_handle == 5 || sel_rz_handle == 6) y1 = cy;
                if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
                if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
                if (x1 - x0 + 1 > CW) x1 = x0 + CW - 1;
                if (y1 - y0 + 1 > CH) y1 = y0 + CH - 1;
                shape_x0 = x0; shape_y0 = y0;
                sel_x1 = x1; sel_y1 = y1;
                clip_x0 = x0; clip_y0 = y0;
                clip_w = x1 - x0 + 1; clip_h = y1 - y0 + 1;
                sel_x1 = x1; sel_y1 = y1;
                was_left = left;
                return 1;
            }
            if (sel_moving) {
                sel_move_apply(cx - sel_move_dx, cy - sel_move_dy);
                was_left = left;
                return 1;
            }
            if (cx < 0) cx = 0;
            if (cx >= img_w) cx = img_w - 1;
            if (cy < 0) cy = 0;
            if (cy >= img_h) cy = img_h - 1;
            sel_x1 = cx; sel_y1 = cy;
            was_left = left;
            return 1;
        }
        if (cx < 0) cx = 0;
        if (cx >= img_w) cx = img_w - 1;
        if (cy < 0) cy = 0;
        if (cy >= img_h) cy = img_h - 1;
        if (tool >= 1 && tool <= 3) {
            shape_preview(cx, cy);
        } else {
            if (prev_x >= 0) draw_line(prev_x, prev_y, cx, cy);
        }
        prev_x = cx; prev_y = cy;
        was_left = left;
        return 1;
    } else if (!left && was_left && stroking) {
        if (tool == 5) {
            if (sel_resizing) {
                sel_resizing = 0; sel_rz_handle = -1;
                stroking = 0; sel_dragging = 0;
                serial_write("paint: select resized ");
                serial_write_dec((uint64_t)clip_w);
                serial_write("x");
                serial_write_dec((uint64_t)clip_h);
                serial_write(" at ");
                serial_write_dec((uint64_t)clip_x0);
                serial_write(",");
                serial_write_dec((uint64_t)clip_y0);
                serial_write("\n");
                prev_x = -1; prev_y = -1; was_left = 0;
                return 1;
            }
            if (sel_moving) {
                sel_moving = 0; sel_dragging = 0; stroking = 0;
                serial_write("paint: move ");
                serial_write_dec((uint64_t)clip_w);
                serial_write("x");
                serial_write_dec((uint64_t)clip_h);
                serial_write(" to ");
                serial_write_dec((uint64_t)clip_x0);
                serial_write(",");
                serial_write_dec((uint64_t)clip_y0);
                serial_write("\n");
                prev_x = -1; prev_y = -1; was_left = 0;
                return 1;
            }
            int sx, sy, sw, sh;
            sel_normalize(&sx, &sy, &sw, &sh);
            clip_x0 = sx; clip_y0 = sy; clip_w = sw; clip_h = sh; clip_valid = 1;
            sel_dragging = 0;
            stroking = 0;
            serial_write("paint: select ");
            serial_write_dec((uint64_t)sw);
            serial_write("x");
            serial_write_dec((uint64_t)sh);
            serial_write(" at ");
            serial_write_dec((uint64_t)sx);
            serial_write(",");
            serial_write_dec((uint64_t)sy);
            serial_write("\n");
            prev_x = -1; prev_y = -1; was_left = 0;
            return 1;
        }
        if (tool >= 1 && tool <= 3) {
            serial_write("paint: shape ");
            serial_write(tool_name(tool));
            serial_write(" ");
            serial_write_dec((uint64_t)stroke_pixels);
            serial_write(" pixels\n");
        } else {
            serial_write("paint: stroke ");
            serial_write_dec((uint64_t)stroke_pixels);
            serial_write(" pixels\n");
        }
        prev_x = -1; prev_y = -1; stroking = 0;
        was_left = 0;
        return 1;
    }
    was_left = left;
    return 0;
}

void paint_draw(int x, int y, int w, int h) {
    if (!active) return;
    if (esc_state == 1 && timer_ticks() - esc_tick > 40) {
        esc_state = 0;
        if (dialog) dlg_close();
    }
    int W = w;
    int mx = mouse_x(), my = mouse_y();
    gfx_fill(x, y, w, h, P_BG);
    /* Fluent command bar: ghost buttons with hover pills, palette swatches. */
    gfx_fill(x, y, w, TOOLBAR, P_TOOLBAR);
    w11_separator(x, y + TOOLBAR - 1, w);
    const char *labels[5] = {"Nouveau", "Ouvrir", "Enreg.", "Enreg. sous", "PDF"};
    int bx[5] = {4, 56, 108, 160, 224};
    int bw[5] = {48, 48, 48, 64, 34};
    for (int i = 0; i < 5; i++) {
        int hot = mx >= x + bx[i] && mx < x + bx[i] + bw[i] && my >= y + 4 && my < y + 32;
        w11_button(x + bx[i], y + 4, bw[i], 28, labels[i], hot, i == 2, 1);
    }
    int base = x + 268;
    for (int i = 0; i < 8; i++) {
        int sx = base + i * 24;
        uint32_t col = gfx_rgb((COLORS[i] >> 16) & 0xFF, (COLORS[i] >> 8) & 0xFF, COLORS[i] & 0xFF);
        if (i == color_idx && !eraser) gfx_round_rect(sx - 2, y + 6, 24, 24, 6, w11_accent());
        gfx_round_rect(sx, y + 8, 20, 20, 4, col);
        if (!(i == color_idx && !eraser)) gfx_frame(sx, y + 8, 20, 20, P_EDGE);
    }
    int tx = base + 8 * 24 + 8;
    int hot = mx >= tx && mx < tx + 20 && my >= y + 8 && my < y + 28;
    w11_button(tx, y + 8, 20, 20, "-", hot, 0, 1);
    tx += 24;
    hot = mx >= tx && mx < tx + 20 && my >= y + 8 && my < y + 28;
    w11_button(tx, y + 8, 20, 20, "+", hot, 0, 1);
    tx += 28;
    hot = mx >= tx && mx < tx + 48 && my >= y + 8 && my < y + 28;
    w11_button(tx, y + 8, 48, 20, "Gomme", hot, eraser, 1);
    tx += 52;
    hot = mx >= tx && mx < tx + 48 && my >= y + 8 && my < y + 28;
    w11_button(tx, y + 8, 48, 20, "Effacer", hot, 0, 1);

    /* Action toolbar row: same four buttons as before, moved out of the status
     * bar into a real row under the main toolbar. */
    {
        gfx_fill(x, y + 36, w, 24, P_TOOLBAR);
        w11_separator(x, y + 36, w);
        static const char *const alab[4] = { "Retablir", "Retour H", "Retour V", "Rogner" };
        static const int aw[4] = { 58, 58, 58, 52 };
        int abx = x + w - 273, aby = y + 40;
        for (int i = 0; i < 4; i++) {
            int en = i == 0 ? redo_n > 0 : (i == 3 ? clip_valid : 1);
            int hot = en && mx >= abx && mx < abx + aw[i] && my >= aby && my < aby + 17;
            gfx_round_rect(abx, aby, aw[i], 17, 4, hot ? w11_hover() : P_BTN);
            gfx_frame(abx, aby, aw[i], 17, P_EDGE);
            int lw = gfx_text_ui_width(alab[i]);
            gfx_text_ui(abx + (aw[i] - lw) / 2, aby + 2, alab[i], en ? P_INK : P_MUTED);
            abx += aw[i] + 3;
        }
    }

    /* left tool sidebar */
    const char *tlabels[10] = { tr("paint_tool_pencil"), tr("paint_tool_line"),
                                tr("paint_tool_rect"), tr("paint_tool_circle"),
                                tr("paint_tool_fill"), tr("paint_tool_eraser"),
                                tr("paint_tool_undo"), "Selection", "Texte", "Pipette" };
    int tbx = x + 12, tby = y + TOOLBAR + 12;
    for (int i = 0; i < 10; i++) {
        int ty = tby + i * 32;
        int sel = (i < 5 && tool == i && !eraser) || (i == 5 && eraser && tool == 0) ||
                  (i == 7 && tool == 5) || (i == 8 && tool == 6) ||
                  (i == 9 && tool == 7);
        int hot = mx >= tbx && mx < tbx + 96 && my >= ty && my < ty + 28;
        if (sel) {
            gfx_round_rect(tbx, ty, 96, 28, 6, w11_accent_soft());
            gfx_round_rect(tbx, ty + 4, 3, 20, 1, w11_accent());
            gfx_text_ui_bold(tbx + 10, ty + 8, tlabels[i], P_INK);
        } else {
            if (hot) gfx_round_rect(tbx, ty, 96, 28, 6, w11_hover());
            gfx_text_ui(tbx + 10, ty + 8, tlabels[i], P_INK);
        }
    }
    gfx_text_ui(tbx, tby + 10 * 32 + 4, "1-8 E U I  Y/V", P_MUTED);

    /* image size and zoom controls under the tool column */
    int ctl_y = y + TOOLBAR + 12 + 10 * 32 + 22;
    w11_button(x + 12, ctl_y, 96, 24, "Taille...", mx >= x + 12 && mx < x + 108 && my >= ctl_y && my < ctl_y + 24, size_dlg, 1);
    static const int zvals[3] = { 100, 200, 400 };
    static const char *const zlabels[3] = { "100%", "200%", "400%" };
    for (int i = 0; i < 3; i++) {
        int zx = x + 12 + i * 32;
        w11_button(zx, ctl_y + 28, 30, 22, zlabels[i], mx >= zx && mx < zx + 30 && my >= ctl_y + 28 && my < ctl_y + 50, zoom_pct == zvals[i], 1);
    }

    /* canvas */
    int ox, oy, vw, vh;
    view_dims(&vw, &vh);
    canvas_origin(x, y, w, h, &ox, &oy);
    gfx_round_rect(ox - 3, oy - 3, vw + 6, vh + 6, 6, w11_is_dark() ? gfx_rgb(0x15, 0x15, 0x15) : gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_round_rect(ox - 1, oy - 1, vw + 2, vh + 2, 3, w11_border_strong());
    int cp[4]; gfx_get_clip(&cp[0], &cp[1], &cp[2], &cp[3]);
    int cx0 = ox, cy0 = oy, cx1 = ox + vw, cy1 = oy + vh;
    if (cp[0] > cx0) cx0 = cp[0];
    if (cp[1] > cy0) cy0 = cp[1];
    if (cp[0] + cp[2] < cx1) cx1 = cp[0] + cp[2];
    if (cp[1] + cp[3] < cy1) cy1 = cp[1] + cp[3];
    if (cy1 > y + h - 24) cy1 = y + h - 24;
    if (cx1 < cx0) cx1 = cx0;
    if (cy1 < cy0) cy1 = cy0;
    gfx_set_clip(cx0, cy0, cx1 - cx0, cy1 - cy0);
    if (zoom_pct == 100) {
        gfx_blit_surface(canvas, ox, oy, img_w, img_h, CW);
    } else {
        for (int cy = 0; cy < img_h; cy++) {
            int sy0 = (cy * zoom_pct) / 100;
            int sy1 = ((cy + 1) * zoom_pct) / 100;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            int cx = 0;
            while (cx < img_w) {
                uint32_t col = canvas[cy * CW + cx];
                int run = cx + 1;
                while (run < img_w && canvas[cy * CW + run] == col) run++;
                int sx0 = (cx * zoom_pct) / 100;
                int sx1 = (run * zoom_pct) / 100;
                if (sx1 <= sx0) sx1 = sx0 + 1;
                gfx_fill(ox + sx0, oy + sy0, sx1 - sx0, sy1 - sy0, col);
                cx = run;
            }
        }
    }
    gfx_set_clip(cp[0], cp[1], cp[2], cp[3]);
    if (clip_valid || sel_dragging) {
        int sx, sy, sw, sh;
        sel_normalize(&sx, &sy, &sw, &sh);
        int rx = ox + sx * zoom_pct / 100, ry = oy + sy * zoom_pct / 100;
        int rw2 = sw * zoom_pct / 100, rh2 = sh * zoom_pct / 100;
        if (rw2 < 1) rw2 = 1;
        if (rh2 < 1) rh2 = 1;
        gfx_frame(rx, ry, rw2, rh2, gfx_rgb(0x00, 0x60, 0xC0));
        gfx_frame(rx + 1, ry + 1, rw2, rh2, gfx_rgb(0x80, 0xC0, 0xFF));
        if (clip_valid) {
            int hxs[8] = { rx, rx + rw2 / 2, rx + rw2 - 1, rx + rw2 - 1,
                           rx + rw2 - 1, rx + rw2 / 2, rx, rx };
            int hys[8] = { ry, ry, ry, ry + rh2 / 2,
                           ry + rh2 - 1, ry + rh2 - 1, ry + rh2 - 1, ry + rh2 / 2 };
            for (int hi = 0; hi < 8; hi++) {
                gfx_round_rect(hxs[hi] - 3, hys[hi] - 3, 7, 7, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
                gfx_frame(hxs[hi] - 3, hys[hi] - 3, 7, 7, gfx_rgb(0x00, 0x60, 0xC0));
            }
        }
    }
    if (text_edit) {
        int tx2 = ox + text_x * zoom_pct / 100, ty2 = oy + text_y * zoom_pct / 100;
        gfx_text_ui(tx2, ty2, text_buf, cur_color());
        gfx_fill(tx2 + gfx_text_ui_width(text_buf), ty2, 1, 14, gfx_rgb(0, 0, 0));
    }

    /* status line at the bottom */
    char status[160]; int si = 0;
    const char *fn = has_file && filename[0] ? filename : "Sans titre";
    for (int i = 0; fn[i] && si < 70; i++) status[si++] = fn[i];
    const char *rest = "  -  ";
    for (int i = 0; rest[i]; i++) status[si++] = rest[i];
    const char *tn = tool_name(eraser ? 0 : tool);
    for (int i = 0; tn[i]; i++) status[si++] = tn[i];
    status[si++] = ' ';
    status[si++] = (char)('0' + brush);
    status[si++] = ' '; status[si++] = '-'; status[si++] = ' ';
    { int v = img_w; char t[8]; int ti = 0; do { t[ti++] = (char)('0' + v % 10); v /= 10; } while (v > 0); while (ti > 0 && si < 150) status[si++] = t[--ti]; }
    status[si++] = 'x';
    { int v = img_h; char t[8]; int ti = 0; do { t[ti++] = (char)('0' + v % 10); v /= 10; } while (v > 0); while (ti > 0 && si < 150) status[si++] = t[--ti]; }
    status[si++] = ' '; status[si++] = '-'; status[si++] = ' ';
    { int v = zoom_pct; char t[8]; int ti = 0; do { t[ti++] = (char)('0' + v % 10); v /= 10; } while (v > 0); while (ti > 0 && si < 150) status[si++] = t[--ti]; }
    status[si++] = '%';
    status[si] = '\0';
    int sy = y + h - 20;
    gfx_fill(x, sy - 3, w, 23, P_TOOLBAR);
    w11_separator(x, sy - 3, w);
    gfx_text_ui(x + 12, sy + 2, status, P_MUTED);
    gfx_round_rect(x + w - 30, sy + 2, 14, 14, 3, cur_color());
    gfx_frame(x + w - 30, sy + 2, 14, 14, P_EDGE);
    (void)W;

    /* file dialog */
    if (dialog) {
        int dx = x + 16, dy = y + 14, dw = w - 32, dh = h - 28;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00), 60);
        gfx_fill(dx, dy, dw, dh, P_DIALOG);
        gfx_frame(dx, dy, dw, dh, P_EDGE);
        gfx_text_ui(dx + 12, dy + 8, dialog == 1 ? tr("dlg_save_as") : tr("dlg_open"), P_INK);
        if (dlg_overwrite) gfx_text_ui(dx + dw - 168, dy + 8, "Remplacer ? (O/N)", gfx_rgb(0xC0, 0x00, 0x00));
        /* address bar */
        gfx_fill(dx + 10, dy + 24, dw - 20, 22, P_FIELD);
        gfx_frame(dx + 10, dy + 24, dw - 20, 22, P_EDGE);
        gfx_text_ui(dx + 14, dy + 28, tr("dlg_address"), P_MUTED);
        gfx_text_ui(dx + 60, dy + 28, dlg_dir, w11_accent());
        /* up button + type filters */
        gfx_fill(dx + 10, dy + 52, 74, 24, P_BTN);
        gfx_frame(dx + 10, dy + 52, 74, 24, P_EDGE);
        gfx_text_ui(dx + 18, dy + 58, tr("dlg_up"), P_INK);
        gfx_text_ui(dx + 92, dy + 58, tr("dlg_type"), P_MUTED);
        for (int i = 0; i < PNT_FILTER_N; i++) {
            int fx = dx + 140 + i * 110;
            int on = (i == pnt_filter);
            gfx_fill(fx, dy + 52, 106, 24, on ? w11_accent() : P_BTN);
            gfx_frame(fx, dy + 52, 106, 24, P_EDGE);
            gfx_text_ui(fx + 8, dy + 58, pnt_filter_label[i], on ? gfx_rgb(0xFF, 0xFF, 0xFF) : P_INK);
        }
        /* file name field */
        gfx_text_ui(dx + 12, dy + 87, tr("dlg_name"), P_MUTED);
        gfx_fill(dx + 56, dy + 82, dw - 66, 24, P_FIELD);
        gfx_frame(dx + 56, dy + 82, dw - 66, 24, P_EDGE);
        gfx_text_ui(dx + 62, dy + 87, dlg_buf, P_INK);
        gfx_fill(dx + 62 + gfx_text_ui_width(dlg_buf), dy + 86, 1, 14, P_INK);
        /* folder tree and file list */
        int ly = dy + 114;
        int rows = (dh - 114 - 42 - 20) / 18; if (rows > 16) rows = 16; if (rows < 1) rows = 1;
        gfx_fill(dx + 6, ly - 2, 134, rows * 18 + 24, P_FIELD);
        gfx_frame(dx + 6, ly - 2, 134, rows * 18 + 24, P_EDGE);
        gfx_text_ui(dx + 12, ly + 2, tr("dlg_nav_tree"), P_MUTED);
        int ty = ly + 22;
        for (int i = 0; i < pnt_tree_count && i < rows; i++) {
            int ry = ty + i * 18;
            if (strcmp(pnt_tree_full[i], dlg_dir) == 0) gfx_fill(dx + 8, ry - 2, 130, 18, P_SEL);
            gfx_text_ui(dx + 12, ry, pnt_tree_name[i], P_INK);
        }
        gfx_fill(dx + 144, ly - 2, dw - 150, rows * 18 + 24, P_FIELD);
        gfx_frame(dx + 144, ly - 2, dw - 150, rows * 18 + 24, P_EDGE);
        int lw = dw - 150, lx = dx + 144;
        int have_cols = (lw > 380);
        int ctype = lx + (lw * 45) / 100;
        int csize = dx + dw - 10;
        int szw = gfx_text_ui_width(tr("dlg_col_size"));
        gfx_text_ui(dx + 150, ly + 2, tr("dlg_col_name"), P_MUTED);
        if (have_cols) {
            gfx_text_ui(ctype, ly + 2, tr("dlg_col_type"), P_MUTED);
            gfx_text_ui(csize - szw, ly + 2, tr("dlg_col_size"), P_MUTED);
        }
        for (int i = 0; i < dlg_count && i < rows; i++) {
            int ry = ty + i * 18;
            if (i == dlg_sel) gfx_fill(dx + 146, ry - 2, dw - 154, 18, P_SEL);
            char label[96]; int li = 0;
            if (dlg_isdir[i]) label[li++] = '[';
            for (int k = 0; dlg_names[i][k] && li < 92; k++) label[li++] = dlg_names[i][k];
            if (dlg_isdir[i]) label[li++] = ']';
            label[li] = '\0';
            if (have_cols) {
                gfx_text_ui_ellipsis(dx + 150, ry, label, ctype - dx - 156, P_INK);
                gfx_text_ui_ellipsis(ctype, ry, pnt_kind_label(dlg_names[i], dlg_isdir[i]), csize - szw - ctype - 6, P_MUTED);
                char sz[24]; pnt_size_str(dlg_full[i], dlg_isdir[i], sz, sizeof sz);
                if (sz[0]) gfx_text_ui(csize - gfx_text_ui_width(sz), ry, sz, P_MUTED);
            } else {
                gfx_text_ui(dx + 150, ry, label, P_INK);
            }
        }
        if (dlg_count == 0) gfx_text_ui(dx + 150, ty, tr("dlg_empty"), P_MUTED);
        if (dlg_place == 2) {
            const char *nv = tr("dlg_nav_network");
            const char *nd = tr("dlg_nav_network_desc");
            int nx = dx + 8;
            gfx_text_ui(nx, dy + dh - 48, nv, P_INK);
            nx += gfx_text_ui_width(nv) + 6;
            gfx_text_ui_ellipsis(nx, dy + dh - 48, nd, dw - 16 - (nx - dx), P_MUTED);
        } else {
            gfx_text_ui(dx + 8, dy + dh - 48, tr("dlg_hint"), P_MUTED);
        }
        int okx = dx + dw - 190, cx = dx + dw - 98, by = dy + dh - 34;
        gfx_fill(okx, by, 84, 28, w11_accent());
        gfx_text_ui(okx + 14, by + 8, dialog == 1 ? tr("dlg_save") : tr("dlg_open"), gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(cx, by, 84, 28, P_BTN); gfx_frame(cx, by, 84, 28, P_EDGE);
        gfx_text_ui(cx + 18, by + 8, tr("cancel"), P_INK);
    }

    /* image size dialog */
    if (size_dlg) {
        int dx, dy;
        size_dlg_geometry(x, y, w, h, &dx, &dy);
        gfx_blend_rect(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00), 60);
        gfx_fill(dx, dy, 320, 196, P_DIALOG);
        gfx_frame(dx, dy, 320, 196, P_EDGE);
        gfx_text_ui(dx + 14, dy + 12, "Taille de l'image", P_INK);
        gfx_fill(dx + 14, dy + 34, 292, 1, P_EDGE);
        gfx_text_ui(dx + 14, dy + 58, "Largeur (px)", P_INK);
        gfx_text_ui(dx + 14, dy + 92, "Hauteur (px)", P_INK);
        gfx_fill(dx + 116, dy + 52, 84, 24, P_FIELD);
        gfx_frame(dx + 116, dy + 52, 84, 24, size_field == 0 ? w11_accent() : P_EDGE);
        gfx_text_ui(dx + 122, dy + 57, size_buf[0], P_INK);
        gfx_fill(dx + 116, dy + 86, 84, 24, P_FIELD);
        gfx_frame(dx + 116, dy + 86, 84, 24, size_field == 1 ? w11_accent() : P_EDGE);
        gfx_text_ui(dx + 122, dy + 91, size_buf[1], P_INK);
        gfx_fill(dx + 206, dy + 52, 24, 24, P_BTN); gfx_frame(dx + 206, dy + 52, 24, 24, P_EDGE);
        gfx_text_ui(dx + 214, dy + 56, "-", P_INK);
        gfx_fill(dx + 234, dy + 52, 24, 24, P_BTN); gfx_frame(dx + 234, dy + 52, 24, 24, P_EDGE);
        gfx_text_ui(dx + 241, dy + 55, "+", P_INK);
        gfx_fill(dx + 206, dy + 86, 24, 24, P_BTN); gfx_frame(dx + 206, dy + 86, 24, 24, P_EDGE);
        gfx_text_ui(dx + 214, dy + 90, "-", P_INK);
        gfx_fill(dx + 234, dy + 86, 24, 24, P_BTN); gfx_frame(dx + 234, dy + 86, 24, 24, P_EDGE);
        gfx_text_ui(dx + 241, dy + 89, "+", P_INK);
        gfx_fill(dx + 14, dy + 116, 14, 14, P_FIELD);
        gfx_frame(dx + 14, dy + 116, 14, 14, P_EDGE);
        if (size_keep) gfx_fill(dx + 18, dy + 120, 6, 6, w11_accent());
        gfx_text_ui(dx + 34, dy + 117, "Conserver les proportions", P_INK);
        gfx_fill(dx + 116, dy + 140, 84, 26, w11_accent());
        gfx_text_ui(dx + 142, dy + 146, "Appliquer", gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(dx + 208, dy + 140, 84, 26, P_BTN); gfx_frame(dx + 208, dy + 140, 84, 26, P_EDGE);
        gfx_text_ui(dx + 232, dy + 146, "Annuler", P_INK);
    }
    if (drop_pending) {
        int dx = x + (w - 320) / 2, dy = y + (h - 100) / 2;
        if (dx < x + 4) dx = x + 4;
        if (dy < y + 4) dy = y + 4;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00), 70);
        gfx_fill(dx, dy, 320, 100, P_DIALOG);
        gfx_frame(dx, dy, 320, 100, P_EDGE);
        gfx_text_ui(dx + 12, dy + 10, "Remplacer le document non enregistre ?", P_INK);
        gfx_text_ui(dx + 12, dy + 32, drop_path, P_MUTED);
        gfx_text_ui(dx + 12, dy + 60, "O/N : remplacer l'image ouverte", P_INK);
    }
    if (close_pending) {
        int dw = 460, dh = 170;
        int dx = x + (w - dw) / 2, dy = y + (h - dh) / 2;
        if (dx < x + 4) dx = x + 4;
        if (dy < y + 4) dy = y + 4;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00), 70);
        w11_dialog(dx, dy, dw, dh, 8, P_DIALOG, P_EDGE);
        gfx_text_ui_bold(dx + 18, dy + 18, tr("dlg_save_changes"), P_INK);
        gfx_text_ui_ellipsis(dx + 18, dy + 48, tr("dlg_changes_lost"), dw - 36, P_INK);
        int by = dy + dh - 42, bx = dx + dw - 12 - 372;
        int bh = (my >= by && my < by + 30);
        w11_button_focus(bx, by, 100, 30, tr("dlg_save"), bh && mx >= bx && mx < bx + 100, 1, 1, close_focus == 0);
        w11_button_focus(bx + 108, by, 164, 30, tr("dlg_dont_save"), bh && mx >= bx + 108 && mx < bx + 272, 0, 1, close_focus == 1);
        w11_button_focus(bx + 280, by, 92, 30, tr("cancel"), bh && mx >= bx + 280 && mx < bx + 372, 0, 1, close_focus == 2);
    }
}
