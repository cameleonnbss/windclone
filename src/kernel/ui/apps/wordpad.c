/* WindClone — WordPad.
 *
 * A real text editor window: typing, selection (Shift+arrows, Ctrl+A),
 * clipboard (Ctrl+C/X/V), word wrap toggle, visible caret, open .txt/.rtf,
 * save .txt and save simple RTF ({\rtf1\ansi ... \par ...}).
 */
#include <stdint.h>
#include <stddef.h>
#include "wordpad.h"
#include "desktop.h"
#include "gfx.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "disk.h"
#include "fat.h"
#include "keyboard.h"
#include "timer.h"
#include "photowin.h"
#include "printpreview.h"
#include "mouse.h"
#include "win11.h"

#define WP_MAX 65536
#define WP_LINES 65536
#define WP_PREV_LINES 24

static int active;
static char buf[WP_MAX];
static int len;
static uint8_t wp_fmt[WP_MAX];
static uint8_t wp_size[WP_MAX];
static uint8_t wp_align[WP_MAX];
static uint8_t wp_list[WP_MAX];   /* 0 none, 1 bullet, 2 numbered */
static uint8_t wp_indent[WP_MAX]; /* first-line indent flag */
static uint8_t cur_fmt = 0;
static uint8_t cur_size = 1;
static uint8_t cur_align = 0;
static uint8_t cur_list = 0;
static uint8_t cur_indent = 0;
static int caret;
static int sel_anchor = -1;
static int wrap = 1;
static int dirty;
static int has_file;
static char filename[128];

static int scroll;
static char status[128];

static int vstart[WP_LINES];
static int vlen[WP_LINES];
static int vcount;
static int vcols = 80;

static int dl;                 /* 0 none, 1 save, 2 open, 3 close confirm, 4 image, 5 page setup */
static int close_focus = 0;    /* bouton du dialogue de fermeture : 0 Enregistrer, 1 Ne pas enregistrer, 2 Annuler */
static int page_paper;         /* 0 A4, 1 Letter */
static int page_land;          /* 0 portrait, 1 paysage */
static int page_margin = 20;   /* millimetres: 10, 20 or 30 */
static int dlg_paper, dlg_land, dlg_margin;
static int preview_mode;
static int preview_page;
static int preview_pages = 1;

/* Inserted image: decoded RGB copy, path, dimensions and chosen size mode
 * (0 petite, 1 moyenne, 2 originale). Persisted in RTF documents. */
#define WP_IMG_MAXW 640
#define WP_IMG_MAXH 480
static char wp_img_path[128];
static int  wp_img_w = 0, wp_img_h = 0;
static int  wp_img_mode = 1;
static uint8_t wp_img_rgb[WP_IMG_MAXW * WP_IMG_MAXH * 3];
static int wp_img_btn_x, wp_img_btn_y;
/* Simple table: rows x cols, persisted as {\wctbl R C}. */
static int wp_tbl_rows = 0, wp_tbl_cols = 0;
static int wp_tbl_btn_x = 0, wp_tbl_btn_y = 0;
static int fdlg;               /* 0 none, 1 find, 2 replace */
static char find_text[64]; static int find_len = 0;
static char repl_text[64]; static int repl_len = 0;
static int find_focus = 0;     /* 0 find, 1 replace */
static int find_match = -1;
static char dlg_path[128];
static int dlg_len;
static int dlg_mode;           /* for save: 0 txt, 1 rtf */
/* Full save/open dialog: folder tree, address bar, type filters, file list. */
static char dlg_dir[128] = "/";
#define WP_DLG_FILTER_N 4
static const char *const wp_filter_label[WP_DLG_FILTER_N] = {
    "Tous", "Texte (.txt)", "RTF (.rtf)", "Markdown"
};
static const char *const wp_img_filter_label[WP_DLG_FILTER_N] = {
    "Images", "PNG", "BMP", "Tous"
};
static int wp_filter = 0;
#define WP_DLG_MAX 32
static char wp_dlg_names[WP_DLG_MAX][64];
static char wp_dlg_full[WP_DLG_MAX][128];
static int wp_dlg_isdir[WP_DLG_MAX];
static int wp_dlg_count = 0;
static int wp_dlg_sel = 0;
static int wp_dlg_place = 0; /* 1 Ce PC, 2 Voisinage réseau */
#define WP_TREE_MAX 14
static char wp_tree_name[WP_TREE_MAX][40];
static char wp_tree_full[WP_TREE_MAX][128];
static int wp_tree_count = 0;
static int esc_state;
static int esc_tick;
static int esc_p1, esc_p2, esc_semi;


static void rebuild(void);
static void log_sel(void);
static void wp_sync_state(void);
static void wp_page_dims(int *pw, int *ph)
{
    int w = page_paper ? 12240 : 11906;
    int h = page_paper ? 15840 : 16838;
    if (page_land) { int t = w; w = h; h = t; }
    *pw = w; *ph = h;
}

static void wp_page_log(const char *tag)
{
    serial_write("wordpad: page setup ");
    serial_write(tag);
    serial_write(" paper=");
    serial_write(page_paper ? "letter" : "a4");
    serial_write(" orientation=");
    serial_write(page_land ? "paysage" : "portrait");
    serial_write(" margin=");
    serial_write_dec((uint64_t)page_margin);
    serial_write("\n");
}

static void wp_page_defaults(void)
{
    page_paper = 0; page_land = 0; page_margin = 20;
}

static void wp_page_apply(void)
{
    page_paper = dlg_paper ? 1 : 0;
    page_land = dlg_land ? 1 : 0;
    page_margin = dlg_margin == 10 || dlg_margin == 30 ? dlg_margin : 20;
    dl = 0;
    dirty = 1;
    wp_page_log("applied");
    rebuild();
}

static void wcopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void slog(const char *tag, int v)
{
    serial_write("wordpad: ");
    serial_write(tag);
    serial_write(" ");
    serial_write_dec((uint64_t)(v < 0 ? 0 : v));
    serial_write("\n");
}

static void log_path(const char *tag, const char *p, int n)
{
    serial_write("wordpad: ");
    serial_write(tag);
    serial_write(" ");
    serial_write(p);
    serial_write(" (");
    serial_write_dec((uint64_t)n);
    serial_write(" bytes)\n");
}

static void rebuild(void);

static int wp_para_start(int pos)
{
    if (pos < 0) pos = 0;
    if (pos > len) pos = len;
    while (pos > 0 && buf[pos - 1] != '\n') pos--;
    return pos;
}

static int wp_para_end(int start)
{
    int e = start;
    while (e < len && buf[e] != '\n') e++;
    return e;
}

static void wp_log_format(const char *tag)
{
    int bullet = 0, number = 0, justify = 0, indent = 0;
    int p = 0;
    while (p < len) {
        int e = wp_para_end(p);
        if (e > p) {
            if (wp_list[p] == 1) bullet++;
            else if (wp_list[p] == 2) number++;
            if (wp_align[p] == 3) justify++;
            if (wp_indent[p]) indent++;
        }
        p = e < len ? e + 1 : len;
    }
    serial_write("wordpad: format ");
    serial_write(tag);
    serial_write(" bullet="); serial_write_dec((uint64_t)bullet);
    serial_write(" number="); serial_write_dec((uint64_t)number);
    serial_write(" justify="); serial_write_dec((uint64_t)justify);
    serial_write(" indent="); serial_write_dec((uint64_t)indent);
    serial_write("\n");
}

static int wp_app(char *o, int cap, int n, const char *t)
{
    while (t && *t && n < cap - 1) o[n++] = *t++;
    o[n] = '\0';
    return n;
}

static int wp_appnum(char *o, int cap, int n, int v)
{
    char tmp[16]; int t = 0;
    if (v == 0) tmp[t++] = '0';
    while (v > 0 && t < 14) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
    while (t > 0 && n < cap - 1) o[n++] = tmp[--t];
    o[n] = '\0';
    return n;
}

static void wp_log_prev_page(void)
{
    serial_write("wordpad: preview page ");
    serial_write_dec((uint64_t)(preview_page + 1));
    serial_write("/");
    serial_write_dec((uint64_t)preview_pages);
    serial_write("\n");
}

static void wp_prev_open(void)
{
    rebuild();
    preview_pages = (vcount + WP_PREV_LINES - 1) / WP_PREV_LINES;
    if (preview_pages < 1) preview_pages = 1;
    preview_page = 0;
    preview_mode = 1;
    serial_write("wordpad: preview open pages=");
    serial_write_dec((uint64_t)preview_pages);
    serial_write("\n");
    wp_log_prev_page();
}

static void wp_prev_close(void)
{
    if (!preview_mode) return;
    preview_mode = 0;
    serial_write("wordpad: preview close\n");
}

static void wp_prev_step(int d)
{
    if (!preview_mode) return;
    int np = preview_page + d;
    if (np < 0) np = 0;
    if (np >= preview_pages) np = preview_pages - 1;
    if (np == preview_page) return;
    preview_page = np;
    wp_log_prev_page();
}

static void wp_prev_print(void)
{
    static char pb[WP_MAX + 4096];
    rebuild();
    int n = 0;
    n = wp_app(pb, (int)sizeof pb, n, "WindClone - Impression WordPad\nDocument: ");
    n = wp_app(pb, (int)sizeof pb, n, has_file ? filename : "document");
    for (int p = 0; p < preview_pages; p++) {
        n = wp_app(pb, (int)sizeof pb, n, "\nPage ");
        n = wp_appnum(pb, (int)sizeof pb, n, p + 1);
        n = wp_app(pb, (int)sizeof pb, n, "/");
        n = wp_appnum(pb, (int)sizeof pb, n, preview_pages);
        n = wp_app(pb, (int)sizeof pb, n, "\n\n");
        int first = p * WP_PREV_LINES;
        int last = first + WP_PREV_LINES;
        if (last > vcount) last = vcount;
        for (int li = first; li < last; li++) {
            int st = vstart[li], ln = vlen[li];
            for (int k = 0; k < ln && n < (int)sizeof pb - 4; k++) {
                char c = buf[st + k];
                pb[n++] = (c == '\t') ? ' ' : c;
            }
            pb[n++] = '\n';
            pb[n] = '\0';
        }
        if (p + 1 < preview_pages && n < (int)sizeof pb - 4) {
            pb[n++] = '\f'; pb[n++] = '\n'; pb[n] = '\0';
        }
    }
    char path[160]; int bytes = 0;
    if (printpreview_emit("wordpad", has_file ? filename : "document", pb, n,
                          path, (int)sizeof path, &bytes) == 0) {
        serial_write("wordpad: print ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)bytes);
        serial_write("\n");
        wcopy(status, (int)sizeof status, "Imprime");
    } else {
        serial_write("wordpad: print failed\n");
    }
}

static void rebuild(void)
{
    int cols = vcols;
    if (cols < 8) cols = 8;
    if (!wrap) cols = 100000;
    vcount = 0;
    int i = 0;
    while (i <= len && vcount < WP_LINES) {
        vstart[vcount] = i;
        int end = i;
        int col = 0;
        while (end < len && buf[end] != '\n' && col < cols) {
            end++; col++;
        }
        /* Prefer breaking at the last space when wrapping a long line. */
        if (wrap && end < len && buf[end] != '\n' && cols > 4) {
            int brk = end;
            while (brk > i && buf[brk] != ' ') brk--;
            if (brk > i) { end = brk; }
        }
        vlen[vcount] = end - i;
        vcount++;
        if (end < len && buf[end] == '\n') end++;
        if (end == i) end++;
        i = end;
        if (!wrap && i <= len && vcount >= WP_LINES) break;
    }
    if (vcount == 0) { vstart[0] = 0; vlen[0] = 0; vcount = 1; }
}

static int has_sel(void) { return sel_anchor >= 0 && sel_anchor != caret; }
static int sel_lo(void) { return sel_anchor < caret ? sel_anchor : caret; }
static int sel_hi(void) { return sel_anchor < caret ? caret : sel_anchor; }

/* Font size classes stored per character: 0 petite, 1 moyenne, 2 grande. */
static int wp_size_pct(uint8_t s)
{
    return s == 0 ? 80 : (s == 2 ? 140 : 100);
}

static int wp_state_logged;
static uint8_t wp_lf, wp_ls, wp_la;
static int wp_lsel, wp_lslo, wp_lshi;

/* Keep the format controls on the real state of the selection (or of the
 * character at the caret when nothing is selected), then log it once per
 * change. Every draw calls this before painting the toolbar. */
static void wp_sync_state(void)
{
    if (has_sel()) {
        int lo = sel_lo(), hi = sel_hi();
        uint8_t f = 7;
        for (int i = lo; i < hi; i++) f &= wp_fmt[i];
        cur_fmt = f;
        cur_size = wp_size[lo];
        cur_align = wp_align[lo];
        cur_list = wp_list[lo];
        cur_indent = wp_indent[lo];
    } else if (caret >= 0 && caret < len) {
        cur_fmt = wp_fmt[caret];
        cur_size = wp_size[caret];
        cur_align = wp_align[caret];
        cur_list = wp_list[caret];
        cur_indent = wp_indent[caret];
    }
    int hs = has_sel() ? 1 : 0;
    int slo = hs ? sel_lo() : -1, shi = hs ? sel_hi() : -1;
    if (!wp_state_logged || cur_fmt != wp_lf || cur_size != wp_ls || cur_align != wp_la ||
        hs != wp_lsel || slo != wp_lslo || shi != wp_lshi) {
        wp_lf = cur_fmt; wp_ls = cur_size; wp_la = cur_align;
        wp_lsel = hs; wp_lslo = slo; wp_lshi = shi;
        wp_state_logged = 1;
        serial_write("wordpad: state bold=");
        serial_write_dec((uint64_t)((cur_fmt & 1) ? 1 : 0));
        serial_write(" italic=");
        serial_write_dec((uint64_t)((cur_fmt & 2) ? 2 : 0) / 2);
        serial_write(" underline=");
        serial_write_dec((uint64_t)((cur_fmt & 4) ? 1 : 0));
        serial_write(" size=");
        serial_write_dec((uint64_t)cur_size);
        serial_write(" align=");
        serial_write_dec((uint64_t)cur_align);
        serial_write("\n");
    }
}

static int wp_chunk_w(const char *t, int n, uint8_t f, uint8_t z)
{
    char tmp[512];
    if (n > 511) n = 511;
    for (int i = 0; i < n; i++) tmp[i] = (t[i] == '\t') ? ' ' : t[i];
    tmp[n] = '\0';
    int pct = wp_size_pct(z);
    int w = (f & 2) ? gfx_text_ui_italic_width(tmp, pct) : gfx_text_ui_scaled_width(tmp, pct);
    if (f & 1) w += 1;
    return w;
}

static int wp_range_w(int s, int a, int b)
{
    int w = 0;
    int i = a;
    while (i < b) {
        uint8_t f = wp_fmt[s + i], z = wp_size[s + i];
        int j = i;
        char tmp[512]; int tn = 0;
        while (j < b && wp_fmt[s + j] == f && wp_size[s + j] == z && tn < 511) {
            tmp[tn++] = (buf[s + j] == '\t') ? ' ' : buf[s + j];
            j++;
        }
        w += wp_chunk_w(tmp, tn, f, z);
        i = j;
    }
    return w;
}

static void wp_draw_chunk(int x, int y, const char *t, int n, uint8_t f, uint8_t z, uint32_t rgb)
{
    if (n <= 0) return;
    char tmp[512];
    if (n > 511) n = 511;
    for (int i = 0; i < n; i++) tmp[i] = (t[i] == '\t') ? ' ' : t[i];
    tmp[n] = '\0';
    int pct = wp_size_pct(z);
    int bold = (f & 1) != 0;
    if (f & 2) {
        gfx_text_ui_italic(x, y, tmp, rgb, pct);
        if (bold) gfx_text_ui_italic(x + 1, y, tmp, rgb, pct);
    } else {
        gfx_text_ui_scaled(x, y, tmp, rgb, pct);
        if (bold) gfx_text_ui_scaled(x + 1, y, tmp, rgb, pct);
    }
    if (f & 4) {
        int w = wp_chunk_w(tmp, n, f, z);
        int uy = y + (12 * pct) / 100;
        gfx_fill(x, uy, w, pct >= 120 ? 2 : 1, rgb);
    }
}


static int delete_sel(void)
{
    if (!has_sel()) return 0;
    int s = sel_lo(), e = sel_hi(), n = e - s;
    for (int i = e; i <= len; i++) buf[i - n] = buf[i];
    for (int i = e; i <= len; i++) { wp_fmt[i - n] = wp_fmt[i]; wp_size[i - n] = wp_size[i]; wp_align[i - n] = wp_align[i]; wp_list[i - n] = wp_list[i]; wp_indent[i - n] = wp_indent[i]; }
    len -= n; caret = s; sel_anchor = -1; dirty = 1;
    return n;
}

static void insert_ch(char c)
{
    if (has_sel()) delete_sel();
    if (len + 1 >= WP_MAX) return;
    for (int i = len; i > caret; i--) { buf[i] = buf[i - 1]; wp_fmt[i] = wp_fmt[i-1]; wp_size[i] = wp_size[i-1]; wp_align[i] = wp_align[i-1]; wp_list[i] = wp_list[i-1]; wp_indent[i] = wp_indent[i-1]; }
    buf[caret] = c; wp_fmt[caret] = cur_fmt; wp_size[caret] = cur_size; wp_align[caret] = cur_align; wp_list[caret] = cur_list; wp_indent[caret] = cur_indent; caret++; len++; buf[len] = '\0'; dirty = 1;
}

static int vs_line_of_caret(void)
{
    int k = 0;
    for (int i = 0; i < vcount; i++)
        if (vstart[i] <= caret && (caret <= vstart[i] + vlen[i] || i == vcount - 1)) k = i;
    return k;
}

static void move_vert(int dir)
{
    rebuild();
    int idx = vs_line_of_caret();
    int t = idx + dir;
    if (t < 0) t = 0;
    if (t >= vcount) t = vcount - 1;
    int col = caret - vstart[idx];
    if (col > vlen[t]) col = vlen[t];
    caret = vstart[t] + col;
    if (caret > len) caret = len;
}

static void move_home(void)
{
    while (caret > 0 && buf[caret - 1] != '\n') caret--;
}
static void move_end(void)
{
    while (caret < len && buf[caret] != '\n') caret++;
}

static int write_all(const char *path, const char *data, int n)
{
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    int64_t w = vfs_write(fd, data, (uint64_t)n);
    vfs_close((int)fd);
    return (w == n) ? 0 : -1;
}

static int ends_ci(const char *s, const char *suf)
{
    int ls = (int)strlen(s), lu = (int)strlen(suf);
    if (lu > ls) return 0;
    for (int i = 0; i < lu; i++) {
        char a = s[ls - lu + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static int wp_is_image_ext(const char *p)
{
    return ends_ci(p, ".bmp") || ends_ci(p, ".png");
}

static void wp_image_clear(void)
{
    wp_img_path[0] = '\0';
    wp_img_w = wp_img_h = 0;
    wp_img_mode = 1;
}

static void wp_table_clear(void)
{
    wp_tbl_rows = 0;
    wp_tbl_cols = 0;
}

static void wp_table_log(const char *op)
{
    serial_write("wordpad: table ");
    serial_write(op);
    serial_write(" ");
    serial_write_dec((uint64_t)wp_tbl_rows);
    serial_write("x");
    serial_write_dec((uint64_t)wp_tbl_cols);
    serial_write("\n");
}

static void wp_table_insert(void)
{
    wp_tbl_rows = 2;
    wp_tbl_cols = 2;
    wp_table_log("inserted");
    dirty = 1;
    wcopy(status, (int)sizeof status, "Tableau 2x2 insere");
}

static void wp_table_add_row(void)
{
    if (wp_tbl_rows <= 0) return;
    if (wp_tbl_rows < 8) wp_tbl_rows++;
    wp_table_log("add row");
    dirty = 1;
}
static void wp_table_del_row(void)
{
    if (wp_tbl_rows <= 0) return;
    if (wp_tbl_rows > 1) wp_tbl_rows--;
    wp_table_log("del row");
    dirty = 1;
}
static void wp_table_add_col(void)
{
    if (wp_tbl_cols <= 0) return;
    if (wp_tbl_cols < 8) wp_tbl_cols++;
    wp_table_log("add col");
    dirty = 1;
}
static void wp_table_del_col(void)
{
    if (wp_tbl_cols <= 0) return;
    if (wp_tbl_cols > 1) wp_tbl_cols--;
    wp_table_log("del col");
    dirty = 1;
}

static int wp_load_image(const char *path)
{
    if (!wp_is_image_ext(path)) return 0;
    int w = 0, h = 0;
    const uint8_t *src = photowin_decode_file(path, &w, &h);
    if (!src || w < 1 || h < 1 || w > WP_IMG_MAXW || h > WP_IMG_MAXH) return 0;
    for (int i = 0; i < w * h * 3; i++) wp_img_rgb[i] = src[i];
    wcopy(wp_img_path, sizeof wp_img_path, path);
    wp_img_w = w;
    wp_img_h = h;
    return 1;
}

static void wp_log_image(const char *tag, const char *path, int w, int h, int mode)
{
    serial_write("wordpad: image ");
    serial_write(tag);
    serial_write(" ");
    serial_write(path);
    serial_write(" ");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write(" size=");
    serial_write_dec((uint64_t)mode);
    serial_write("\n");
}

static void wp_insert_image(const char *path)
{
    if (!wp_is_image_ext(path)) {
        serial_write("wordpad: image refused ");
        serial_write(path);
        serial_write("\n");
        wcopy(status, (int)sizeof status, "Image .bmp ou .png attendue");
        return;
    }
    if (!wp_load_image(path)) {
        serial_write("wordpad: image failed ");
        serial_write(path);
        serial_write("\n");
        wcopy(status, (int)sizeof status, "Image illisible");
        return;
    }
    wp_img_mode = 1;
    dirty = 1;
    wcopy(status, (int)sizeof status, "Image inseree");
    wp_log_image("inserted", wp_img_path, wp_img_w, wp_img_h, wp_img_mode);
}

/* Build a simple RTF document from the plain text. */
static int build_rtf(char *out, int cap)
{
    int o = 0;
    o = wp_app(out, cap, o, "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Calibri;}}");
    int pwi, phi; wp_page_dims(&pwi, &phi);
    int mtw = page_margin * 567 / 10;
    o = wp_app(out, cap, o, "\\paperw"); o = wp_appnum(out, cap, o, pwi);
    o = wp_app(out, cap, o, "\\paperh"); o = wp_appnum(out, cap, o, phi);
    o = wp_app(out, cap, o, "\\margl"); o = wp_appnum(out, cap, o, mtw);
    o = wp_app(out, cap, o, "\\margr"); o = wp_appnum(out, cap, o, mtw);
    o = wp_app(out, cap, o, "\\margt"); o = wp_appnum(out, cap, o, mtw);
    o = wp_app(out, cap, o, "\\margb"); o = wp_appnum(out, cap, o, mtw);
    o = wp_app(out, cap, o, "\\fs24 ");
    uint8_t curf = 0, curs = 1, cura = 0;
    int para_start = 1;
    for (int i = 0; i < len && o < cap - 8; i++) {
        /* emit alignment at the start of each paragraph */
        if (para_start && buf[i] != '\n') {
            if (wp_align[i] != cura) {
                cura = wp_align[i];
                if (cura == 1) { out[o++]='\\'; out[o++]='q'; out[o++]='c'; out[o++]=' '; }
                else if (cura == 2) { out[o++]='\\'; out[o++]='q'; out[o++]='r'; out[o++]=' '; }
                else if (cura == 3) { out[o++]='\\'; out[o++]='q'; out[o++]='j'; out[o++]=' '; }
                else { out[o++]='\\'; out[o++]='q'; out[o++]='l'; out[o++]=' '; }
            }
            out[o++]='\\'; out[o++]='w'; out[o++]='c'; out[o++]='l'; out[o++]='i'; out[o++]='s'; out[o++]='t';
            out[o++]=(char)('0' + (wp_list[i] <= 2 ? wp_list[i] : 0));
            out[o++]=' ';
            if (wp_indent[i]) { out[o++]='\\'; out[o++]='f'; out[o++]='i'; out[o++]='3'; out[o++]='6'; out[o++]='0'; out[o++]=' '; }
            else { out[o++]='\\'; out[o++]='f'; out[o++]='i'; out[o++]='0'; out[o++]=' '; }
            para_start = 0;
        }
        /* emit format changes */
        if (wp_fmt[i] != curf) {
            curf = wp_fmt[i];
            if (curf & 1) { out[o++]='\\'; out[o++]='b'; out[o++]=' '; }
            else { out[o++]='\\'; out[o++]='b'; out[o++]='0'; out[o++]=' '; }
            if (curf & 2) { out[o++]='\\'; out[o++]='i'; out[o++]=' '; }
            else { out[o++]='\\'; out[o++]='i'; out[o++]='0'; out[o++]=' '; }
            if (curf & 4) { out[o++]='\\'; out[o++]='u'; out[o++]='l'; out[o++]=' '; }
            else { out[o++]='\\'; out[o++]='u'; out[o++]='l'; out[o++]='0'; out[o++]=' '; }
        }
        if (wp_size[i] != curs) {
            curs = wp_size[i];
            int fs = (curs==0)?16:(curs==2)?32:24;
            out[o++]='\\'; out[o++]='f'; out[o++]='s';
            char num[8]; int ni=0, v=fs;
            if (v==0) num[ni++]='0'; else { char t[8]; int tn=0; while(v){t[tn++]=(char)('0'+v%10);v/=10;} while(tn) num[ni++]=t[--tn]; }
            num[ni]='\0';
            for (int k=0; num[k] && o<cap-8; k++) out[o++]=num[k];
            out[o++]=' ';
        }
        char c = buf[i];
        if (c == '\n') {
            out[o++] = '\\'; out[o++] = 'p'; out[o++] = 'a'; out[o++] = 'r';
            out[o++] = '\n';
            para_start = 1;
        } else if (c == '\\' || c == '{' || c == '}') {
            out[o++] = '\\'; out[o++] = c;
        } else if (c == '\r') {
            continue;
        } else {
            out[o++] = c;
        }
    }
    if (wp_img_path[0]) {
        const char *pre = "{\\pict\\wcimg ";
        for (int k = 0; pre[k] && o < cap - 16; k++) out[o++] = pre[k];
        for (int k = 0; wp_img_path[k] && o < cap - 16; k++) out[o++] = wp_img_path[k];
        const char *mid = " \\wcsize ";
        for (int k = 0; mid[k] && o < cap - 8; k++) out[o++] = mid[k];
        out[o++] = (char)('0' + (wp_img_mode & 3));
        out[o++] = '}';
    }
    if (wp_tbl_rows > 0 && wp_tbl_cols > 0) {
        const char *tp = "{\\wctbl ";
        for (int k = 0; tp[k] && o < cap - 12; k++) out[o++] = tp[k];
        out[o++] = (char)('0' + (wp_tbl_rows % 10));
        out[o++] = ' ';
        out[o++] = (char)('0' + (wp_tbl_cols % 10));
        out[o++] = '}';
    }
    out[o++] = '}';
    out[o] = '\0';
    return o;
}

/* Count the rich attributes of the document (printable characters only)
 * and the alignment of each non-empty paragraph. */
static void wp_log_rich(const char *tag)
{
    int bold = 0, ital = 0, und = 0, small = 0, medium = 0, large = 0;
    int alef = 0, acen = 0, arig = 0, ajust = 0;
    for (int i = 0; i < len; i++) {
        if (buf[i] == '\n') continue;
        if (wp_fmt[i] & 1) bold++;
        if (wp_fmt[i] & 2) ital++;
        if (wp_fmt[i] & 4) und++;
        if (wp_size[i] == 0) small++;
        else if (wp_size[i] == 2) large++;
        else medium++;
    }
    int p = 0;
    while (p < len) {
        int e = wp_para_end(p);
        if (e > p) {
            if (wp_align[p] == 0) alef++;
            else if (wp_align[p] == 1) acen++;
            else if (wp_align[p] == 2) arig++;
            else ajust++;
        }
        p = e < len ? e + 1 : len;
    }
    serial_write("wordpad: rich ");
    serial_write(tag);
    serial_write(" bold="); serial_write_dec((uint64_t)bold);
    serial_write(" italic="); serial_write_dec((uint64_t)ital);
    serial_write(" underline="); serial_write_dec((uint64_t)und);
    serial_write(" size_small="); serial_write_dec((uint64_t)small);
    serial_write(" size_medium="); serial_write_dec((uint64_t)medium);
    serial_write(" size_large="); serial_write_dec((uint64_t)large);
    serial_write(" align_left="); serial_write_dec((uint64_t)alef);
    serial_write(" align_center="); serial_write_dec((uint64_t)acen);
    serial_write(" align_right="); serial_write_dec((uint64_t)arig);
    serial_write(" align_justify="); serial_write_dec((uint64_t)ajust);
    serial_write("\n");
}

static void save_to(const char *path, int rtf)
{
    char target[160];
    int n = 0;
    for (int i = 0; path[i] && n < 150; i++) target[n++] = path[i];
    target[n] = '\0';
    if (!rtf && !ends_ci(target, ".rtf") && !ends_ci(target, ".txt")) {
        const char *ext = ".txt";
        for (int i = 0; ext[i] && n < 158; i++) target[n++] = ext[i];
        target[n] = '\0';
    }
    int r;
    if (ends_ci(target, ".rtf")) {
        static char rb[WP_MAX * 2 + 256];
        int rn = build_rtf(rb, (int)sizeof rb);
        r = write_all(target, rb, rn);
        if (r == 0) {
            log_path("saved", target, rn);
            serial_write("wordpad: format rtf\n");
            wp_log_format("saved");
            wp_log_rich("saved");
            wp_page_log("saved");
        }
    } else {
        r = write_all(target, buf, len);
        if (r == 0) log_path("saved", target, len);
    }
    if (r != 0) {
        serial_write("wordpad: save failed ");
        serial_write(target);
        serial_write("\n");
        wcopy(status, (int)sizeof status, tr("wordpad_save_failed"));
        return;
    }
    disk_save();
    wcopy(filename, sizeof filename, target);
    has_file = 1;
    dirty = 0;
    wcopy(status, (int)sizeof status, tr("wordpad_saved"));
}

/* Decode the simple RTF subset we write: groups, \par, escaped punctuation. */
static int load_rtf(const char *data, int n)
{
    uint8_t cfmt = 0, csize = 1, calign = 0;
    uint8_t clist = 0, cindent = 0;
    int o = 0, i = 0;
    int r_pw = 0, r_ph = 0, r_ml = 0, r_mr = 0, r_mt = 0, r_mb = 0;
    int r_seen = 0;
    while (i < n && o < WP_MAX - 1) {
        char ch = data[i];
        if (ch == '{') {
            i++;
            /* Our table marker group: {\wctbl R C}. */
            if (i + 6 < n && data[i] == '\\' && data[i+1] == 'w' &&
                data[i+2] == 'c' && data[i+3] == 't' &&
                data[i+4] == 'b' && data[i+5] == 'l') {
                int endg = i;
                while (endg < n && data[endg] != '}') endg++;
                int q = i + 6, rr = 0, cc = 0;
                while (q < endg && data[q] == ' ') q++;
                while (q < endg && data[q] >= '0' && data[q] <= '9') { rr = rr * 10 + (data[q] - '0'); q++; }
                while (q < endg && data[q] == ' ') q++;
                while (q < endg && data[q] >= '0' && data[q] <= '9') { cc = cc * 10 + (data[q] - '0'); q++; }
                if (rr >= 1 && cc >= 1) {
                    if (rr > 8) rr = 8;
                    if (cc > 8) cc = 8;
                    wp_tbl_rows = rr;
                    wp_tbl_cols = cc;
                    wp_table_log("loaded");
                }
                i = endg < n ? endg + 1 : n;
                continue;
            }
            /* Our image marker group: {\pict\wcimg <path> \wcsize N}. */
            if (i + 5 < n && data[i] == '\\' && data[i+1] == 'p' &&
                data[i+2] == 'i' && data[i+3] == 'c' && data[i+4] == 't') {
                int endg = i;
                while (endg < n && data[endg] != '}') endg++;
                char grp[256]; int gl = 0;
                for (int k = i; k < endg && gl < 250; k++) grp[gl++] = data[k];
                grp[gl] = '\0';
                char ipath[128]; ipath[0] = '\0';
                for (int k = 0; k + 7 < gl; k++) {
                    if (grp[k] == '\\' && grp[k+1] == 'w' && grp[k+2] == 'c' &&
                        grp[k+3] == 'i' && grp[k+4] == 'm' && grp[k+5] == 'g') {
                        int q = k + 6;
                        while (q < gl && grp[q] == ' ') q++;
                        int oo = 0;
                        while (q < gl && grp[q] != ' ' && grp[q] != '}' && oo < 127)
                            ipath[oo++] = grp[q++];
                        ipath[oo] = '\0';
                        break;
                    }
                }
                int mode = 1;
                for (int k = 0; k + 8 < gl; k++) {
                    if (grp[k] == '\\' && grp[k+1] == 'w' && grp[k+2] == 'c' &&
                        grp[k+3] == 's' && grp[k+4] == 'i' && grp[k+5] == 'z' &&
                        grp[k+6] == 'e') {
                        int q = k + 7;
                        while (q < gl && (grp[q] == ' ' || grp[q] == '\\')) q++;
                        if (q < gl && grp[q] >= '0' && grp[q] <= '2') mode = grp[q] - '0';
                        break;
                    }
                }
                if (ipath[0] && wp_load_image(ipath)) {
                    int w = wp_img_w, h = wp_img_h;
                    wp_img_mode = mode;
                    wp_log_image("loaded", wp_img_path, w, h, mode);
                }
                i = endg < n ? endg + 1 : n;
                continue;
            }
            /* Skip the font table group completely. */
            if (i + 8 < n && data[i] == '\\' && data[i + 1] == 'f' &&
                data[i + 2] == 'o' && data[i + 3] == 'n' && data[i + 4] == 't') {
                int depth = 1;
                while (i < n && depth > 0) {
                    if (data[i] == '{') depth++;
                    else if (data[i] == '}') depth--;
                    i++;
                }
            }
            continue;
        }
        if (ch == '}') { i++; continue; }
        if (ch == '\\') {
            i++;
            if (i >= n) break;
            char nx = data[i];
            if (nx == '\\' || nx == '{' || nx == '}') {
                buf[o] = nx; wp_fmt[o] = cfmt; wp_size[o] = csize; wp_align[o] = calign; wp_list[o] = clist; wp_indent[o] = cindent; o++;
                i++;
            } else if (nx == '\n' || nx == '\r') {
                buf[o] = '\n'; wp_fmt[o] = cfmt; wp_size[o] = csize; wp_align[o] = calign; wp_list[o] = clist; wp_indent[o] = cindent; o++;
                i++;
            } else if ((nx >= 'a' && nx <= 'z') || (nx >= 'A' && nx <= 'Z')) {
                char word[24]; int wl = 0;
                while (i < n && ((data[i] >= 'a' && data[i] <= 'z') ||
                                 (data[i] >= 'A' && data[i] <= 'Z')) && wl < 23)
                    word[wl++] = data[i++];
                word[wl] = '\0';
                /* parse optional numeric argument */
                int val = 0, has = 0;
                while (i < n && data[i] >= '0' && data[i] <= '9') { has = 1; val = val * 10 + (data[i] - '0'); i++; }
                if (i < n && data[i] == ' ') i++;
                if (strcmp(word, "par") == 0 || strcmp(word, "line") == 0) {
                    if (o < WP_MAX - 1) { buf[o] = '\n'; wp_fmt[o] = cfmt; wp_size[o] = csize; wp_align[o] = calign; wp_list[o] = clist; wp_indent[o] = cindent; o++; }
                } else if (strcmp(word, "tab") == 0) {
                    if (o < WP_MAX - 1) { buf[o] = '\t'; wp_fmt[o] = cfmt; wp_size[o] = csize; wp_align[o] = calign; wp_list[o] = clist; wp_indent[o] = cindent; o++; }
                } else if (strcmp(word, "wclist") == 0 && has) {
                    clist = (val >= 0 && val <= 2) ? (uint8_t)val : 0;
                } else if (strcmp(word, "fi") == 0 && has) {
                    cindent = (val > 0) ? 1 : 0;
                } else if (strcmp(word, "b") == 0) {
                    if (has && val == 0) cfmt &= ~1; else cfmt |= 1;
                } else if (strcmp(word, "b0") == 0) {
                    cfmt &= ~1;
                } else if (strcmp(word, "i") == 0) {
                    if (has && val == 0) cfmt &= ~2; else cfmt |= 2;
                } else if (strcmp(word, "i0") == 0) {
                    cfmt &= ~2;
                } else if (strcmp(word, "ul") == 0) {
                    if (has && val == 0) cfmt &= ~4; else cfmt |= 4;
                } else if (strcmp(word, "ul0") == 0) {
                    cfmt &= ~4;
                } else if (strcmp(word, "fs") == 0 && has) {
                    if (val <= 16) csize = 0;
                    else if (val >= 32) csize = 2;
                    else csize = 1;
                } else if (strcmp(word, "ql") == 0) {
                    calign = 0;
                } else if (strcmp(word, "qc") == 0) {
                    calign = 1;
                } else if (strcmp(word, "qr") == 0) {
                    calign = 2;
                } else if (strcmp(word, "qj") == 0) {
                    calign = 3;
                } else if (strcmp(word, "paperw") == 0 && has) {
                    r_pw = val; r_seen = 1;
                } else if (strcmp(word, "paperh") == 0 && has) {
                    r_ph = val; r_seen = 1;
                } else if (strcmp(word, "margl") == 0 && has) {
                    r_ml = val; r_seen = 1;
                } else if (strcmp(word, "margr") == 0 && has) {
                    r_mr = val; r_seen = 1;
                } else if (strcmp(word, "margt") == 0 && has) {
                    r_mt = val; r_seen = 1;
                } else if (strcmp(word, "margb") == 0 && has) {
                    r_mb = val; r_seen = 1;
                }
            } else {
                i++;
            }
            continue;
        }
        if (ch == '\r') { i++; continue; }
        if (ch == '\n') { i++; continue; }
        buf[o] = ch; wp_fmt[o] = cfmt; wp_size[o] = csize; wp_align[o] = calign; wp_list[o] = clist; wp_indent[o] = cindent; o++;
        i++;
    }
    buf[o] = '\0';
    if (r_seen) {
        int w = r_pw ? r_pw : 11906, h = r_ph ? r_ph : 16838;
        page_land = w > h;
        int shortw = w < h ? w : h;
        page_paper = (shortw >= 12200) ? 1 : 0;
        int ml = r_ml ? r_ml : (r_mr ? r_mr : 1134);
        int mt = r_mt ? r_mt : (r_mb ? r_mb : 1134);
        int mtw = ml > mt ? ml : mt;
        if (mtw <= 800) page_margin = 10;
        else if (mtw >= 1400) page_margin = 30;
        else page_margin = 20;
        wp_page_log("loaded");
    }
    return o;
}

static void open_path(const char *path)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) {
        serial_write("wordpad: open failed ");
        serial_write(path);
        serial_write("\n");
        wcopy(status, (int)sizeof status, tr("wordpad_open_failed"));
        return;
    }
    static char tmp[WP_MAX * 2];
    int n = 0;
    for (;;) {
        if (n >= (int)sizeof tmp - 1) break;
        int64_t r = vfs_read((int)fd, tmp + n, (uint64_t)(sizeof tmp - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    tmp[n] = '\0';
    wp_image_clear();
    wp_table_clear();
    wp_page_defaults();
    /* UTF-16LE with BOM is converted to plain text. */
    if (n >= 2 && (unsigned char)tmp[0] == 0xFF && (unsigned char)tmp[1] == 0xFE) {
        int o = 0;
        for (int i = 2; i + 1 < n && o < WP_MAX - 1; i += 2) {
            unsigned ch = (unsigned char)tmp[i] | ((unsigned char)tmp[i + 1] << 8);
            buf[o++] = (ch < 128) ? (char)ch : '?';
        }
        len = o; buf[len] = '\0';
    } else if (ends_ci(path, ".rtf") || (n > 5 && tmp[0] == '{' && tmp[1] == '\\' &&
               tmp[2] == 'r' && tmp[3] == 't' && tmp[4] == 'f')) {
        len = load_rtf(tmp, n);
        wp_log_format("loaded");
        wp_log_rich("loaded");
    } else {
        len = n < WP_MAX - 1 ? n : WP_MAX - 1;
        for (int i = 0; i < len; i++) buf[i] = tmp[i];
        buf[len] = '\0';
    }
    caret = 0;
    sel_anchor = -1;
    scroll = 0;
    dirty = 0;
    has_file = 1;
    wcopy(filename, sizeof filename, path);
    rebuild();
    serial_write("wordpad: opened ");
    serial_write(path);
    serial_write(" ");
    serial_write_dec((uint64_t)len);
    serial_write(" chars\n");
    wcopy(status, (int)sizeof status, tr("wordpad_ready"));
    serial_write("wordpad: caret 0\n");
}

void wordpad_open(const char *path)
{
    active = 1;
    len = 0; caret = 0; sel_anchor = -1; wrap = 1; dirty = 0; has_file = 0;
    cur_fmt = 0; cur_size = 1; cur_align = 0; cur_list = 0; cur_indent = 0;
    filename[0] = '\0';
    wc_clip_len = 0;
    scroll = 0;
    dl = 0;
    preview_mode = 0;
    preview_page = 0;
    preview_pages = 1;
    esc_state = 0;
    wp_state_logged = 0;
    wp_page_defaults();
    wp_image_clear();
    wp_table_clear();
    buf[0] = '\0';
    wcopy(status, (int)sizeof status, tr("wordpad_ready"));
    if (path && path[0]) open_path(path);
    else {
        rebuild();
        serial_write("wordpad: opened new\n");
    }
}

int wordpad_active(void) { return active; }
int wordpad_request_close(void) { if (!active) return 0; if (dirty) { close_focus = 0; dl = 3; serial_write("wordpad: close confirm\n"); return 1; } return 0; }
void wordpad_close(void)
{
    if (!active) return;
    preview_mode = 0;
    active = 0;
    serial_write("wordpad: closed\n");
}

static int wp_dlg_filter_ok(const char *name)
{
    if (dl == 4) {
        if (wp_filter == 0) return ends_ci(name, ".png") || ends_ci(name, ".bmp") || ends_ci(name, ".jpg") || ends_ci(name, ".jpeg");
        if (wp_filter == 1) return ends_ci(name, ".png");
        if (wp_filter == 2) return ends_ci(name, ".bmp");
        return 1;
    }
    if (wp_filter == 1) return ends_ci(name, ".txt");
    if (wp_filter == 2) return ends_ci(name, ".rtf");
    if (wp_filter == 3) return ends_ci(name, ".md");
    return 1;
}

static int wp_dir_exists(const char *full)
{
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

static void wp_tree_add(const char *name, const char *full)
{
    if (wp_tree_count >= WP_TREE_MAX) return;
    wcopy(wp_tree_name[wp_tree_count], 40, name);
    wcopy(wp_tree_full[wp_tree_count], 128, full);
    wp_tree_count++;
}

static void wp_places_add(void);
static void wp_tree_build(void)
{
    wp_tree_count = 0;
    wp_tree_add("/", "/");
    wp_places_add();
    static const char *const dirs[] = { "Bureau", "docs", "Images", "tmp", "Users", "Users/user", "src" };
    for (int i = 0; i < (int)(sizeof dirs / sizeof dirs[0]); i++) {
        char full[128]; full[0] = '/'; int o = 1;
        for (int k = 0; dirs[i][k] && o < 127; k++) full[o++] = dirs[i][k];
        full[o] = '\0';
        if (!wp_dir_exists(full)) continue;
        char label[40]; int li = 0;
        label[li++] = ' ';
        if (dirs[i][0] == 'U' && dirs[i][5] == '/') label[li++] = ' ';
        for (int k = 0; dirs[i][k] && li < 38; k++) label[li++] = dirs[i][k];
        label[li] = '\0';
        wp_tree_add(label, full);
    }
    char letter; const char *rest;
    if (!(volume_is_drive_path(dlg_dir, &letter, &rest) && letter != 'C' && letter != 'c')) {
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && wp_tree_count < WP_TREE_MAX; i++) {
            const char *slash = de.name; while (*slash && *slash != '/') slash++;
            if (*slash != '/') continue;
            int dl2 = (int)(slash - de.name); if (dl2 <= 0 || dl2 > 30) continue;
            char dn[32]; for (int k = 0; k < dl2; k++) dn[k] = de.name[k]; dn[dl2] = '\0';
            int seen = 0;
            for (int k = 0; k < wp_tree_count; k++) {
                char cmp[40]; int c = 0; const char *t = wp_tree_name[k];
                while (*t == ' ') t++;
                while (t[c] && c < 39) { cmp[c] = t[c]; c++; }
                cmp[c] = '\0';
                if (strcmp(cmp, dn) == 0) seen = 1;
            }
            if (seen) continue;
            char full[128]; full[0] = '/'; int o = 1;
            for (int k = 0; k < dl2 && o < 127; k++) full[o++] = dn[k];
            full[o] = '\0';
            char label[40]; label[0] = ' '; int li = 1;
            for (int k = 0; k < dl2 && li < 38; k++) label[li++] = dn[k];
            label[li] = '\0';
            wp_tree_add(label, full);
        }
    }
}

static const char *wp_kind_label(const char *name, int is_dir)
{
    if (is_dir) {
        int n = 0; while (name[n]) n++;
        if (n > 0 && name[n - 1] == ':') return tr("dlg_kind_drive");
        return tr("dlg_kind_folder");
    }
    const char *dot = NULL;
    for (int i = 0; name[i]; i++) if (name[i] == '.') dot = &name[i];
    if (dot) {
        if (ends_ci(dot, ".txt")) return tr("dlg_kind_txt");
        if (ends_ci(dot, ".md")) return tr("dlg_kind_md");
        if (ends_ci(dot, ".png")) return tr("dlg_kind_png");
        if (ends_ci(dot, ".bmp")) return tr("dlg_kind_bmp");
        if (ends_ci(dot, ".rtf")) return tr("dlg_kind_rtf");
    }
    return tr("dlg_kind_file");
}

static void wp_places_add(void)
{
    if (wp_tree_count + 2 > WP_TREE_MAX) return;
    char lab[40]; int o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *pc = tr("dlg_nav_pc");
    for (int i = 0; pc[i] && o < 38; i++) lab[o++] = pc[i];
    lab[o] = '\0';
    wp_tree_add(lab, "@pc");
    o = 0;
    lab[o++] = ' '; lab[o++] = ' ';
    const char *net = tr("dlg_nav_network");
    for (int i = 0; net[i] && o < 38; i++) lab[o++] = net[i];
    lab[o] = '\0';
    wp_tree_add(lab, "@net");
}

static void wp_size_str(const char *full, int is_dir, char *out, int cap)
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

static void wp_dlg_add(const char *name, const char *full, int isdir)
{
    if (wp_dlg_count >= WP_DLG_MAX) return;
    wcopy(wp_dlg_names[wp_dlg_count], 64, name);
    wcopy(wp_dlg_full[wp_dlg_count], 128, full);
    wp_dlg_isdir[wp_dlg_count] = isdir;
    wp_dlg_count++;
}

static void wp_dlg_refresh(void)
{
    wp_dlg_count = 0;
    int n = (int)strlen(dlg_dir);
    while (n > 1 && dlg_dir[n - 1] == '/') dlg_dir[--n] = '\0';
    if (dlg_dir[0] == '\0') wcopy(dlg_dir, sizeof dlg_dir, "/");
    char letter; const char *rest;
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
        } else { parent[0] = '/'; parent[1] = '\0'; }
        wp_dlg_add("..", parent, 1);
        struct fat_entry ents[32];
        int fn = fat_list_dir(fat_fi, rel, ents, 32);
        for (int i = 0; i < fn && wp_dlg_count < WP_DLG_MAX; i++) {
            char full[128]; int o = 0;
            full[o++] = letter; full[o++] = ':';
            if (rel[0]) { full[o++] = '/'; for (int k = 0; rel[k] && o < 100; k++) full[o++] = rel[k]; }
            full[o++] = '/'; for (int k = 0; ents[i].name[k] && o < 126; k++) full[o++] = ents[i].name[k];
            full[o] = '\0';
            if (!ents[i].is_dir && !wp_dlg_filter_ok(ents[i].name)) continue;
            wp_dlg_add(ents[i].name, full, ents[i].is_dir);
        }
    } else {
        const char *d = dlg_dir;
        if (d[0] == '/') d++;
        if ((d[0] == 'C' || d[0] == 'c') && d[1] == ':') { d += 2; while (*d == '/') d++; }
        char prefix[160]; int pi = 0;
        while (d[pi] && pi < 150) { prefix[pi] = d[pi]; pi++; }
        if (pi > 0) prefix[pi++] = '/';
        prefix[pi] = '\0';
        if (!(dlg_dir[0] == '/' && dlg_dir[1] == '\0')) {
            char par[128]; int cut = -1;
            for (int i = 0; dlg_dir[i]; i++) if (dlg_dir[i] == '/') cut = i;
            if (cut <= 0) wcopy(par, sizeof par, "/");
            else { int o = 0; for (int i = 0; i < cut && o < 126; i++) par[o++] = dlg_dir[i]; par[o] = '\0'; }
            wp_dlg_add("..", par, 1);
        }
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && wp_dlg_count < WP_DLG_MAX; i++) {
            const char *name = de.name;
            if (pi == 0) {
                const char *slash = name; while (*slash && *slash != '/') slash++;
                if (*slash == '/') {
                    char dn[64]; int dl2 = 0;
                    while (name + dl2 < slash && dl2 < 63) { dn[dl2] = name[dl2]; dl2++; }
                    dn[dl2] = '\0';
                    int seen = 0;
                    for (int k = 0; k < wp_dlg_count; k++) if (strcmp(wp_dlg_names[k], dn) == 0) seen = 1;
                    if (!seen && dl2 > 0) {
                        char full[128]; full[0] = '/'; int o = 1;
                        for (int k = 0; k < dl2 && o < 127; k++) full[o++] = dn[k];
                        full[o] = '\0';
                        wp_dlg_add(dn, full, 1);
                    }
                } else if (name[0]) {
                    char full[128]; full[0] = '/'; int o = 1;
                    const char *nn = name; while (*nn && o < 127) full[o++] = *nn++;
                    full[o] = '\0';
                    int isdir = vfs_isdir(full) == 1;
                    if (!isdir && !wp_dlg_filter_ok(full + 1)) continue;
                    wp_dlg_add(full + 1, full, isdir);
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
                char dn[64]; int dl2 = 0;
                while (r + dl2 < slash && dl2 < 63) { dn[dl2] = r[dl2]; dl2++; }
                dn[dl2] = '\0';
                int seen = 0;
                for (int k = 0; k < wp_dlg_count; k++) if (strcmp(wp_dlg_names[k], dn) == 0) seen = 1;
                if (!seen && dl2 > 0) {
                    for (int k = 0; k < dl2 && o < 127; k++) full[o++] = dn[k];
                    full[o] = '\0';
                    wp_dlg_add(dn, full, 1);
                }
            } else {
                for (int k = 0; r[k] && o < 127; k++) full[o++] = r[k];
                full[o] = '\0';
                int isdir = (vfs_isdir(full) == 1) || ((de.flags & WC_ENTRY_DIR) != 0);
                if (!isdir && !wp_dlg_filter_ok(r)) continue;
                wp_dlg_add(r, full, isdir);
            }
        }
    }
    int nv = volume_count();
    for (int i = 0; i < nv && wp_dlg_count < WP_DLG_MAX; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) != 0) continue;
        char name[64]; int n2 = 0;
        name[n2++] = v.letter; name[n2++] = ':'; name[n2++] = ' ';
        for (int k = 0; v.label[k] && n2 < 24; k++) name[n2++] = v.label[k];
        if (v.fstype[0]) { name[n2++] = ' '; for (int k = 0; v.fstype[k] && n2 < 62; k++) name[n2++] = v.fstype[k]; }
        name[n2] = '\0';
        char full[8]; full[0] = v.letter; full[1] = ':'; full[2] = (v.kind == 0) ? '/' : '\0'; full[3] = '\0';
        wp_dlg_add(name, full, 1);
    }
    wp_tree_build();
    if (wp_dlg_sel >= wp_dlg_count) wp_dlg_sel = wp_dlg_count - 1;
    if (wp_dlg_sel < 0) wp_dlg_sel = 0;
}

static void wp_dlg_log_features(void)
{
    serial_write("wordpad: dialog tree=");
    serial_write_dec((uint64_t)wp_tree_count);
    serial_write(" filter=");
    serial_write_dec((uint64_t)wp_filter);
    serial_write(" address=");
    serial_write(dlg_dir);
    serial_write("\n");
}

static void wp_dlg_goto(const char *dir)
{
    wp_dlg_place = 0;
    wcopy(dlg_dir, sizeof dlg_dir, dir);
    wp_dlg_refresh();
    serial_write("wordpad: dialog address ");
    serial_write(dlg_dir);
    serial_write(" (");
    serial_write_dec((uint64_t)wp_dlg_count);
    serial_write(" entrees)\n");
}

static void dlg_open(int mode)
{
    dl = mode;
    wp_dlg_place = 0;
    dlg_mode = mode == 1 ? 0 : 0;
    dlg_path[0] = '\0';
    dlg_len = 0;
    wcopy(dlg_dir, sizeof dlg_dir, "/");
    if (mode == 1 && filename[0]) {
        wcopy(dlg_path, sizeof dlg_path, filename);
        dlg_len = (int)strlen(dlg_path);
        int cut = -1;
        for (int i = 0; filename[i]; i++) if (filename[i] == '/') cut = i;
        if (cut > 0) { int o = 0; for (int i = 0; i < cut && o < 126; i++) dlg_dir[o++] = filename[i]; dlg_dir[o] = '\0'; }
    }
    wp_dlg_sel = 0;
    wp_filter = 0;
    wp_dlg_refresh();
    if (mode == 4) serial_write("wordpad: image dialog\n");
    else serial_write(mode == 1 ? "wordpad: save dialog\n" : "wordpad: open dialog\n");
    wp_dlg_log_features();
    serial_write("wordpad: dialog labels title=");
    serial_write(mode == 1 ? tr("dlg_save_as") : tr("dlg_open"));
    serial_write(" col1="); serial_write(tr("dlg_col_name"));
    serial_write(" col2="); serial_write(tr("dlg_col_type"));
    serial_write(" col3="); serial_write(tr("dlg_col_size"));
    serial_write(" nav_pc="); serial_write(tr("dlg_nav_pc"));
    serial_write(" nav_net="); serial_write(tr("dlg_nav_network"));
    serial_write("\n");
}

static void dlg_accept(void)
{
    char typed[160];
    wcopy(typed, sizeof typed, dlg_path);
    if (typed[0] == '\0') {
        if (wp_dlg_sel < wp_dlg_count && !wp_dlg_isdir[wp_dlg_sel]) wcopy(typed, sizeof typed, wp_dlg_full[wp_dlg_sel]);
        else { dl = 0; return; }
    }
    char target[160];
    if (typed[0] == '/' || (typed[1] == ':' && ((typed[0] >= 'A' && typed[0] <= 'Z') || (typed[0] >= 'a' && typed[0] <= 'z')))) {
        wcopy(target, sizeof target, typed);
    } else {
        int o = 0;
        for (int i = 0; dlg_dir[i] && o < 120; i++) target[o++] = dlg_dir[i];
        if (o == 0 || target[o - 1] != '/') target[o++] = '/';
        for (int i = 0; typed[i] && o < 158; i++) target[o++] = typed[i];
        target[o] = '\0';
    }
    if (wp_dir_exists(target)) { wp_dlg_goto(target); return; }
    if (dl == 1) {
        int rtf = ends_ci(target, ".rtf") || dlg_mode == 1;
        save_to(target, rtf);
    } else if (dl == 4) {
        wp_insert_image(target);
    } else {
        open_path(target);
    }
    dl = 0;
}

static void copy_selection(void)
{
    if (!has_sel()) { wc_clip_len = 0; wc_clip[0] = '\0'; serial_write("wordpad: copied 0\n"); return; }
    int s = sel_lo(), e = sel_hi();
    wc_clip_len = e - s;
    if (wc_clip_len > 2047) wc_clip_len = 2047;
    for (int i = 0; i < wc_clip_len; i++) wc_clip[i] = buf[s + i];
    wc_clip[wc_clip_len] = '\0';
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    slog("copied", wc_clip_len);
}

static void paste_clip(void)
{
    if (wc_clip_len <= 0) { serial_write("wordpad: pasted 0\n"); return; }
    if (has_sel()) delete_sel();
    int n = wc_clip_len;
    if (len + n >= WP_MAX) n = WP_MAX - 1 - len;
    if (n <= 0) return;
    for (int i = len; i >= caret; i--) buf[i + n] = buf[i];
    for (int i = len; i >= caret; i--) { wp_fmt[i + n] = wp_fmt[i]; wp_size[i + n] = wp_size[i]; wp_align[i + n] = wp_align[i]; wp_list[i + n] = wp_list[i]; wp_indent[i + n] = wp_indent[i]; }
    for (int i = 0; i < n; i++) { buf[caret + i] = wc_clip[i]; wp_fmt[caret + i] = cur_fmt; wp_size[caret + i] = cur_size; wp_align[caret + i] = cur_align; wp_list[caret + i] = cur_list; wp_indent[caret + i] = cur_indent; }
    len += n; caret += n; buf[len] = '\0'; dirty = 1;
    slog("pasted", n);
}

int wordpad_ctx_allowed(void)
{
    return active && dl == 0 && fdlg == 0 && !preview_mode;
}

void wordpad_ctx_action(int action)
{
    if (!active) return;
    if (action == 0) {
        if (has_sel()) {
            copy_selection();
            int n = delete_sel();
            slog("cut", n);
            rebuild();
        } else serial_write("wordpad: cut 0\n");
    } else if (action == 1) {
        copy_selection();
    } else if (action == 2) {
        paste_clip(); rebuild();
    } else if (action == 3) {
        sel_anchor = 0; caret = len;
        log_sel();
    }
    serial_write("wordpad: context action ");
    serial_write_dec((uint64_t)action);
    serial_write("\n");
}

static void log_sel(void)
{
    wp_sync_state();
    if (has_sel()) {
        serial_write("wordpad: selection ");
        serial_write_dec((uint64_t)sel_lo());
        serial_write("-");
        serial_write_dec((uint64_t)sel_hi());
        serial_write("\n");
    } else {
        slog("caret", caret);
    }
}

/* find helpers */
static int find_next_wp(int from)
{
    if (find_len == 0) return -1;
    for (int i = from; i + find_len <= len; i++) {
        int ok = 1;
        for (int j = 0; j < find_len; j++) if (buf[i + j] != find_text[j]) { ok = 0; break; }
        if (ok) return i;
    }
    return -1;
}

static void do_find_wp(void)
{
    if (find_len == 0) { find_match = -1; serial_write("wordpad: find none\n"); return; }
    int start = caret;
    if (find_match >= 0 && caret <= find_match + find_len) start = find_match + 1;
    int pos = find_next_wp(start);
    if (pos < 0 && start > 0) pos = find_next_wp(0);
    if (pos >= 0) {
        caret = pos; find_match = pos;
        serial_write("wordpad: find "); serial_write(find_text);
        serial_write(" at "); serial_write_dec((uint64_t)pos); serial_write("\n");
    } else {
        find_match = -1;
        serial_write("wordpad: find none\n");
    }
    rebuild();
}

void wordpad_find_next(void) { if (active) do_find_wp(); }

static void do_replace_one_wp(void)
{
    if (find_len == 0) return;
    int pos = find_next_wp(caret);
    if (pos < 0) { serial_write("wordpad: find none\n"); return; }
    sel_anchor = pos; caret = pos + find_len;
    delete_sel();
    for (int i = 0; i < repl_len; i++) insert_ch(repl_text[i]);
    caret = pos + repl_len;
    find_match = pos;
    dirty = 1;
    rebuild();
    serial_write("wordpad: replaced 1\n");
}

static void do_replace_all_wp(void)
{
    int pos = 0;
    int count = 0;
    while ((pos = find_next_wp(pos)) >= 0) {
        sel_anchor = pos; caret = pos + find_len;
        delete_sel();
        for (int i = 0; i < repl_len; i++) insert_ch(repl_text[i]);
        pos = pos + (repl_len > 0 ? repl_len : 1);
        count++;
        if (count > 1000) break;
    }
    caret = 0; sel_anchor = -1;
    dirty = 1;
    rebuild();
    serial_write("wordpad: replaced all\n");
}

static void wp_toggle_list(int kind)
{
    int first, last;
    if (has_sel()) {
        int lo = sel_lo(), hi = sel_hi();
        first = wp_para_start(lo);
        last = wp_para_start(hi > lo ? hi - 1 : hi);
    } else {
        first = wp_para_start(caret);
        last = first;
    }
    int all = 1, count = 0;
    int p = first;
    for (;;) {
        int e = wp_para_end(p);
        if (e > p && wp_list[p] != kind) all = 0;
        count++;
        if (p >= last || e >= len) break;
        p = e + 1;
    }
    int nv = all ? 0 : kind;
    p = first;
    for (;;) {
        int e = wp_para_end(p);
        for (int i = p; i < e; i++) wp_list[i] = (uint8_t)nv;
        if (e < len) wp_list[e] = (uint8_t)nv;
        if (p >= last || e >= len) break;
        p = e + 1;
    }
    cur_list = (uint8_t)nv;
    dirty = 1;
    rebuild();
    serial_write("wordpad: list ");
    serial_write(kind == 1 ? "bullet " : "number ");
    serial_write(nv ? "on" : "off");
    serial_write(" paragraphs=");
    serial_write_dec((uint64_t)count);
    serial_write("\n");
    wcopy(status, (int)sizeof status, nv ? (kind == 1 ? "Liste a puces" : "Liste numerotee") : "Liste retiree");
}

static void wp_toggle_indent(void)
{
    int first, last;
    if (has_sel()) {
        int lo = sel_lo(), hi = sel_hi();
        first = wp_para_start(lo);
        last = wp_para_start(hi > lo ? hi - 1 : hi);
    } else {
        first = wp_para_start(caret);
        last = first;
    }
    int all = 1, count = 0;
    int p = first;
    for (;;) {
        int e = wp_para_end(p);
        if (e > p && !wp_indent[p]) all = 0;
        count++;
        if (p >= last || e >= len) break;
        p = e + 1;
    }
    int nv = all ? 0 : 1;
    p = first;
    for (;;) {
        int e = wp_para_end(p);
        for (int i = p; i < e; i++) wp_indent[i] = (uint8_t)nv;
        if (e < len) wp_indent[e] = (uint8_t)nv;
        if (p >= last || e >= len) break;
        p = e + 1;
    }
    cur_indent = (uint8_t)nv;
    dirty = 1;
    rebuild();
    serial_write("wordpad: indent ");
    serial_write(nv ? "on" : "off");
    serial_write(" paragraphs=");
    serial_write_dec((uint64_t)count);
    serial_write("\n");
    wcopy(status, (int)sizeof status, nv ? "Retrait premiere ligne" : "Retrait retire");
}

static void wp_list_prefix(int s, char *out, int cap)
{
    int o = 0;
    int ps = wp_para_start(s);
    if (ps >= len) { out[0] = '\0'; return; }
    if (wp_list[ps] == 1) {
        out[o++] = (char)0xE2; out[o++] = (char)0x80; out[o++] = (char)0xA2;
        out[o++] = ' ';
    } else if (wp_list[ps] == 2) {
        int num = 1;
        int p = ps;
        while (p > 0) {
            int pe = p - 1;
            if (pe < 0 || buf[pe] != '\n') break;
            int prev = wp_para_start(pe);
            if (prev < len && wp_list[prev] == 2) { num++; p = prev; }
            else break;
        }
        char tmp[12]; int tn = 0;
        int v = num;
        if (v == 0) tmp[tn++] = '0';
        while (v > 0 && tn < 10) { tmp[tn++] = (char)('0' + v % 10); v /= 10; }
        while (tn > 0 && o < cap - 3) out[o++] = tmp[--tn];
        out[o++] = '.'; out[o++] = ' ';
    }
    out[o] = '\0';
}

void wordpad_key(int ch)
{
    if (!active) return;
    if (preview_mode) {
        if (ch == 27) wp_prev_close();
        return;
    }
    if (fdlg) {
        if (ch == 27) { fdlg = 0; return; }
        if (ch == '\n') {
            if (fdlg == 1) do_find_wp(); else do_replace_one_wp();
            fdlg = 0; return;
        }
        if ((ch == 'a' || ch == 'A') && fdlg == 2) { do_replace_all_wp(); fdlg = 0; return; }
        if (find_focus == 0) {
            if (ch == '\b') { if (find_len > 0) { find_len--; find_text[find_len] = '\0'; } }
            else if (ch >= 32 && ch < 127 && find_len < 63) { find_text[find_len++] = (char)ch; find_text[find_len] = '\0'; }
        } else {
            if (ch == '\b') { if (repl_len > 0) { repl_len--; repl_text[repl_len] = '\0'; } }
            else if (ch >= 32 && ch < 127 && repl_len < 63) { repl_text[repl_len++] = (char)ch; repl_text[repl_len] = '\0'; }
        }
        if (ch == '\t') find_focus = find_focus ? 0 : 1;
        return;
    }
    if (esc_state == 1 && (unsigned)(timer_ticks() - (unsigned)esc_tick) > 40) {
        esc_state = 0;
        if (dl) dl = 0;
    }
    if (dl == 5) {
        if (ch == 27) { dl = 0; serial_write("wordpad: page setup annule\n"); return; }
        if (ch == '\n' || ch == '\r') { wp_page_apply(); return; }
        return;
    }
    if (dl == 3) {
        if (ch == '\t') { close_focus = (close_focus + 1) % 3; return; }
        int act = (ch == '\n' || ch == '\r') ? close_focus : (ch == 'y' || ch == 'Y') ? 0 : (ch == 'n' || ch == 'N') ? 1 : (ch == 27) ? 2 : -1;
        if (act < 0) return;
        close_focus = 0;
        if (act == 0) { serial_write("wordpad: close save\n"); if (has_file) save_to(filename, ends_ci(filename, ".rtf")); dl = 0; active = 0; return; }
        if (act == 1) { serial_write("wordpad: close discard\n"); dl = 0; active = 0; return; }
        serial_write("wordpad: close cancel\n"); dl = 0; return;
    }
    if (dl) {
        if (ch == 27) { dl = 0; return; }
        if (ch == '\n') { dlg_accept(); return; }
        if (ch == '\b') { if (dlg_len > 0) dlg_path[--dlg_len] = '\0'; return; }
        if (ch >= 32 && ch < 127 && dlg_len < 120) {
            dlg_path[dlg_len++] = (char)ch;
            dlg_path[dlg_len] = '\0';
        }
        return;
    }
    /* Escape sequences: arrows, Home/End, Delete */
    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; esc_p1 = esc_p2 = esc_semi = 0; return; }
        esc_state = 0;
        if (ch == 27) { sel_anchor = -1; wp_sync_state(); return; }
    } else if (esc_state == 2) {
        if (ch >= '0' && ch <= '9') {
            if (esc_semi) esc_p2 = esc_p2 * 10 + (ch - '0');
            else esc_p1 = esc_p1 * 10 + (ch - '0');
            return;
        }
        if (ch == ';') { esc_semi = 1; return; }
        esc_state = 0;
        int shift = esc_semi && esc_p2 > 0 && (((esc_p2 - 1) & 1) != 0); /* xterm: 1;2C */
        if (shift) { if (sel_anchor < 0) sel_anchor = caret; }
        else sel_anchor = -1;
        rebuild();
        if (ch == 'A') move_vert(-1);
        else if (ch == 'B') move_vert(1);
        else if (ch == 'C') { if (caret < len) caret++; }
        else if (ch == 'D') { if (caret > 0) caret--; }
        else if (ch == 'H') move_home();
        else if (ch == 'F') move_end();
        else if (ch == '~') {
            if (caret < len) {
                for (int i = caret; i < len; i++) buf[i] = buf[i + 1];
                for (int i = caret; i < len; i++) { wp_fmt[i] = wp_fmt[i+1]; wp_size[i] = wp_size[i+1]; wp_align[i] = wp_align[i+1]; wp_list[i] = wp_list[i+1]; wp_indent[i] = wp_indent[i+1]; }
                len--; dirty = 1;
            }
        }
        log_sel();
        return;
    }
    if (ch == 27) { esc_state = 1; esc_tick = (int)timer_ticks(); return; }
    /* Control characters from keyboard driver: 1=A,3=C,22=V,24=X,19=S,15=O */
    if (ch == 1) { /* Ctrl+A */
        sel_anchor = 0; caret = len;
        log_sel();
        return;
    }
    if (ch == 3) { copy_selection(); return; }  /* Ctrl+C */
    if (ch == 24) {                            /* Ctrl+X */
        if (has_sel()) {
            copy_selection();
            int n = delete_sel();
            slog("cut", n);
            rebuild();
        } else serial_write("wordpad: cut 0\n");
        return;
    }
    if (ch == 22) { paste_clip(); rebuild(); return; } /* Ctrl+V */
    if (ch == 2 || ch == 21) {                /* Ctrl+B bold, Ctrl+U underline */
        int idx = ch == 2 ? 0 : 2;
        wp_sync_state();
        int on = (cur_fmt & (1 << idx)) == 0;
        if (on) cur_fmt |= (uint8_t)(1 << idx); else cur_fmt &= (uint8_t)~(1 << idx);
        if (has_sel()) {
            int lo = sel_lo(), hi = sel_hi();
            for (int i = lo; i < hi; i++) {
                if (on) wp_fmt[i] |= (uint8_t)(1 << idx);
                else wp_fmt[i] &= (uint8_t)~(1 << idx);
            }
            dirty = 1;
        }
        serial_write("wordpad: fmt toggle\n");
        wp_sync_state();
        return;
    }
    if (ch == 9) { dlg_open(4); return; }     /* Ctrl+I / Tab: image */
    if (ch == 19) { /* Ctrl+S */
        if (has_file) save_to(filename, ends_ci(filename, ".rtf"));
        else dlg_open(1);
        return;
    }
    if (ch == 15) { dlg_open(2); return; }     /* Ctrl+O */
    if (ch == 6) { fdlg = 1; find_focus = 0; return; }   /* Ctrl+F find */
    if (ch == 7) { do_find_wp(); return; }              /* Ctrl+G find next */
    if (ch == 8) { fdlg = 2; find_focus = 0; return; }   /* Ctrl+H replace */
    if (ch == 8 || ch == 127) {
        if (has_sel()) {
            int n = delete_sel();
            slog("deleted selection", n);
        } else if (ch == 8) {
            if (caret > 0) {
                caret--;
                for (int i = caret; i < len; i++) buf[i] = buf[i + 1];
                for (int i = caret; i < len; i++) { wp_fmt[i] = wp_fmt[i+1]; wp_size[i] = wp_size[i+1]; wp_align[i] = wp_align[i+1]; wp_list[i] = wp_list[i+1]; wp_indent[i] = wp_indent[i+1]; }
                len--; dirty = 1;
            }
        } else if (caret < len) {
            for (int i = caret; i < len; i++) buf[i] = buf[i + 1];
            for (int i = caret; i < len; i++) { wp_fmt[i] = wp_fmt[i+1]; wp_size[i] = wp_size[i+1]; wp_align[i] = wp_align[i+1]; wp_list[i] = wp_list[i+1]; wp_indent[i] = wp_indent[i+1]; }
            len--; dirty = 1;
        }
        rebuild(); slog("caret", caret);
        return;
    }
    if (ch == '\n' || ch == '\r') { insert_ch('\n'); rebuild(); slog("caret", caret); return; }
    if (ch == '\t') { insert_ch(' '); insert_ch(' '); insert_ch(' '); insert_ch(' '); rebuild(); return; }
    if (ch >= 32 && ch < 127) {
        insert_ch((char)ch);
        rebuild();
        slog("caret", caret);
    }
}

void wordpad_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    wp_sync_state();
    if (preview_mode) {
        (void)wh;
        int rx = mx - wx, ry = my - wy;
        if (ry >= 8 && ry < 36) {
            if (rx >= 12 && rx < 142) { wp_prev_step(-1); return; }
            if (rx >= 148 && rx < 278) { wp_prev_step(1); return; }
            if (rx >= 294 && rx < 382) { wp_prev_print(); return; }
            if (rx >= 390 && rx < 470) { wp_prev_close(); return; }
        }
        return;
    }
    if (dl == 5) {
        int dw = 420, dh = 230;
        int dx = wx + (ww - dw) / 2, dy = wy + 120;
        if (my >= dy + 40 && my < dy + 66) {
            if (mx >= dx + 90 && mx < dx + 176) { dlg_paper = 0; return; }
            if (mx >= dx + 186 && mx < dx + 272) { dlg_paper = 1; return; }
        }
        if (my >= dy + 76 && my < dy + 102) {
            if (mx >= dx + 90 && mx < dx + 190) { dlg_land = 0; return; }
            if (mx >= dx + 200 && mx < dx + 300) { dlg_land = 1; return; }
        }
        if (my >= dy + 112 && my < dy + 138) {
            if (mx >= dx + 90 && mx < dx + 172) { dlg_margin = 10; return; }
            if (mx >= dx + 180 && mx < dx + 262) { dlg_margin = 20; return; }
            if (mx >= dx + 270 && mx < dx + 352) { dlg_margin = 30; return; }
        }
        int by = dy + dh - 38;
        if (my >= by && my < by + 26) {
            if (mx >= dx + dw - 200 && mx < dx + dw - 110) { wp_page_apply(); return; }
            if (mx >= dx + dw - 100 && mx < dx + dw - 12) {
                dl = 0;
                serial_write("wordpad: page setup annule\n");
                return;
            }
        }
        return;
    }
    if (dl == 3) {
        int dw = 460, dh = 170;
        int dx = wx + (ww - dw) / 2, dy = wy + (wh - dh) / 2;
        if (dx < wx + 4) dx = wx + 4;
        if (dy < wy + 4) dy = wy + 4;
        int by = dy + dh - 42, bx = dx + dw - 12 - 372;
        if (my >= by && my < by + 30 && mx >= bx) {
            if (mx < bx + 100) { serial_write("wordpad: close save\n"); if (has_file) save_to(filename, ends_ci(filename, ".rtf")); dl = 0; active = 0; return; }
            if (mx >= bx + 108 && mx < bx + 272) { serial_write("wordpad: close discard\n"); dl = 0; active = 0; return; }
            if (mx >= bx + 280 && mx < bx + 372) { serial_write("wordpad: close cancel\n"); dl = 0; return; }
        }
        return;
    }
    if (dl) {
        /* Full save/open dialog centred in the window. */
        int dw = 560, dh = 440;
        int dx = wx + (ww - dw) / 2, dy = wy + (wh - dh) / 2;
        int by = dy + dh - 38;
        if (my >= by && my < by + 26) {
            if (mx >= dx + dw - 200 && mx < dx + dw - 110) { dlg_accept(); return; }
            if (mx >= dx + dw - 100 && mx < dx + dw - 12) { dl = 0; return; }
        }
        /* Up button. */
        if (mx >= dx + 10 && mx < dx + 84 && my >= dy + 56 && my < dy + 80) {
            char par[128]; int cut = -1;
            for (int i = 0; dlg_dir[i]; i++) if (dlg_dir[i] == '/') cut = i;
            if (cut <= 0) wcopy(par, sizeof par, "/");
            else { int o = 0; for (int i = 0; i < cut && o < 126; i++) par[o++] = dlg_dir[i]; par[o] = '\0'; }
            wp_dlg_goto(par);
            return;
        }
        /* Type filter chips. */
        if (my >= dy + 56 && my < dy + 80 && mx >= dx + 140 && mx < dx + 140 + WP_DLG_FILTER_N * 96) {
            int fi = (mx - (dx + 140)) / 96;
            if (fi >= 0 && fi < WP_DLG_FILTER_N) {
                wp_filter = fi;
                wp_dlg_refresh();
                const char *lab = dl == 4 ? wp_img_filter_label[wp_filter] : wp_filter_label[wp_filter];
                serial_write("wordpad: dialog filter ");
                serial_write_dec((uint64_t)wp_filter);
                serial_write(" ");
                serial_write(lab);
                serial_write("\n");
                wp_dlg_log_features();
                return;
            }
        }
        /* Name field: focus is already there. */
        if (mx >= dx + 10 && mx < dx + dw - 10 && my >= dy + 126 && my < dy + 150) return;
        int ly = dy + 160;
        int rows = (dh - 160 - 48 - 24) / 18; if (rows < 1) rows = 1;
        int ty = ly + 22;
        if (mx >= dx + 8 && mx < dx + 140) {
            for (int i = 0; i < wp_tree_count && i < rows; i++) {
                int ry = ty + i * 18;
                if (my >= ry - 2 && my < ry + 16) {
                    if (wp_tree_full[i][0] == '@') {
                        if (wp_tree_full[i][1] == 'n') {
                            wp_dlg_place = 2;
                            serial_write("wordpad: dialog nav network shares=0\n");
                            return;
                        }
                        wp_dlg_goto("/");
                        wp_dlg_place = 1;
                        serial_write("wordpad: dialog nav pc /\n");
                        return;
                    }
                    wp_dlg_goto(wp_tree_full[i]);
                    serial_write("wordpad: dialog tree ");
                    serial_write(wp_tree_full[i]);
                    serial_write("\n");
                    return;
                }
            }
        }
        for (int i = 0; i < wp_dlg_count && i < rows; i++) {
            int ry = ty + i * 18;
            if (mx >= dx + 146 && mx < dx + dw - 8 && my >= ry - 2 && my < ry + 16) {
                wp_dlg_sel = i;
                if (wp_dlg_isdir[i]) {
                    wp_dlg_goto(wp_dlg_full[i]);
                } else {
                    wcopy(dlg_path, sizeof dlg_path, wp_dlg_names[i]);
                    dlg_len = (int)strlen(dlg_path);
                    serial_write("wordpad: dialog select ");
                    serial_write(wp_dlg_names[i]);
                    serial_write("\n");
                }
                return;
            }
        }
        return;
    }
    if (my >= wy + 8 && my < wy + 38) {
        int bx = wx + 10;
        if (mx >= bx && mx < bx + 78) {
            len = 0; caret = 0; sel_anchor = -1; dirty = 0; has_file = 0;
            cur_fmt = 0; cur_size = 1; cur_align = 0; cur_list = 0; cur_indent = 0;
            filename[0] = '\0'; buf[0] = '\0'; scroll = 0;
            wp_image_clear();
            wp_table_clear();
            rebuild();
            serial_write("wordpad: new\n");
            return;
        }
        bx += 84;
        if (mx >= bx && mx < bx + 78) { dlg_open(2); return; }
        bx += 84;
        if (mx >= bx && mx < bx + 88) {
            if (has_file) save_to(filename, ends_ci(filename, ".rtf")); else dlg_open(1);
            return;
        }
        bx += 94;
        if (mx >= bx && mx < bx + 74) {
            char target[160];
            int n = 0;
            if (has_file) {
                wcopy(target, sizeof target, filename);
                n = (int)strlen(target);
            } else {
                const char *def = "docs/document";
                while (*def) target[n++] = *def++;
                target[n] = '\0';
            }
            /* Force the .rtf extension. */
            int dot = -1;
            for (int i = 0; i < n; i++) if (target[i] == '.') dot = i;
            if (dot >= 0) n = dot;
            const char *ext = ".rtf";
            for (int i = 0; ext[i]; i++) target[n++] = ext[i];
            target[n] = '\0';
            save_to(target, 1);
            return;
        }
        bx += 80;
        if (mx >= bx && mx < bx + 64) {
            wrap = !wrap;
            rebuild();
            serial_write(wrap ? "wordpad: wrap on\n" : "wordpad: wrap off\n");
            wcopy(status, (int)sizeof status, wrap ? tr("wordpad_wrap_on") : tr("wordpad_wrap_off"));
            return;
        }
        bx += 70;
        if (mx >= bx && mx < bx + 64) { dlg_open(4); return; }
    }
    /* Format toolbar clicks. */
    if (my >= wy + 8 && my < wy + 38 && mx >= wx + 490) {
        int rel = mx - (wx + 490);
        if (rel < 90) {
            int idx = rel / 30;
            if (idx >= 0 && idx < 3) {
                int on = (cur_fmt & (1 << idx)) == 0;
                if (on) cur_fmt |= (uint8_t)(1 << idx);
                else cur_fmt &= (uint8_t)~(1 << idx);
                if (has_sel()) {
                    int lo = sel_lo(), hi = sel_hi();
                    for (int i = lo; i < hi; i++) {
                        if (on) wp_fmt[i] |= (uint8_t)(1 << idx);
                        else wp_fmt[i] &= (uint8_t)~(1 << idx);
                    }
                    dirty = 1;
                }
                serial_write("wordpad: fmt toggle\n");
                wp_sync_state();
                return;
            }
        } else if (rel >= 94 && rel < 172) {
            int idx = (rel - 94) / 26;
            if (idx >= 0 && idx < 3) {
                cur_size = (uint8_t)idx;
                if (has_sel()) {
                    int lo = sel_lo(), hi = sel_hi();
                    for (int i = lo; i < hi; i++) wp_size[i] = cur_size;
                    dirty = 1;
                }
                serial_write("wordpad: size change\n");
                wp_sync_state();
                return;
            }
        } else if (rel >= 178 && rel < 254) {
            int idx = (rel - 178) / 19;
            if (idx >= 0 && idx < 4) {
                cur_align = (uint8_t)idx;
                int first, last;
                if (has_sel()) {
                    int lo = sel_lo(), hi = sel_hi();
                    first = wp_para_start(lo);
                    last = wp_para_start(hi > lo ? hi - 1 : hi);
                } else {
                    first = wp_para_start(caret);
                    last = first;
                }
                int p = first;
                for (;;) {
                    int e = wp_para_end(p);
                    for (int i = p; i < e; i++) wp_align[i] = cur_align;
                    if (e < len) wp_align[e] = cur_align;
                    if (p >= last || e >= len) break;
                    p = e + 1;
                }
                dirty = 1;
                serial_write("wordpad: align change\n");
                serial_write("wordpad: align value ");
                serial_write_dec((uint64_t)cur_align);
                serial_write("\n");
                wp_sync_state();
                return;
            }
        }
    }
    /* List, numbering and first-line indent buttons, bottom left. */
    {
        int fby = wy + wh - 62;
        int fbx = wx + 10;
        if (my >= fby && my < fby + 26) {
            if (mx >= fbx && mx < fbx + 70) { wp_toggle_list(1); return; }
            if (mx >= fbx + 76 && mx < fbx + 146) { wp_toggle_list(2); return; }
            if (mx >= fbx + 152 && mx < fbx + 222) { wp_toggle_indent(); return; }
            if (mx >= fbx + 230 && mx < fbx + 330) {
                dl = 5;
                dlg_paper = page_paper; dlg_land = page_land; dlg_margin = page_margin;
                serial_write("wordpad: page setup dialog\n");
                return;
            }
        }
    }
    /* Table and print-preview buttons: bottom right above status bar. */
    {
        int ax0 = wx + 10, aw0 = ww - 20;
        int tbx = ax0 + aw0 - 100, tby = wy + wh - 62;
        int abx = tbx - 94;
        if (mx >= abx && mx < abx + 86 && my >= tby && my < tby + 26) {
            wp_prev_open();
            return;
        }
        if (mx >= tbx && mx < tbx + 86 && my >= tby && my < tby + 26) {
            wp_table_insert();
            return;
        }
    }
    /* Table controls under the table: +L, -L, +C, -C, X. */
    if (wp_tbl_rows > 0 && wp_tbl_cols > 0 &&
        my >= wp_tbl_btn_y && my < wp_tbl_btn_y + 20 &&
        mx >= wp_tbl_btn_x && mx < wp_tbl_btn_x + 5 * 32) {
        int b = (mx - wp_tbl_btn_x) / 32;
        if (b == 0) wp_table_add_row();
        else if (b == 1) wp_table_del_row();
        else if (b == 2) wp_table_add_col();
        else if (b == 3) wp_table_del_col();
        else if (b == 4) { wp_table_clear(); dirty = 1; serial_write("wordpad: table removed\n"); }
        return;
    }
    /* Image size buttons: petite, moyenne, originale. */
    if (wp_img_w > 0 && my >= wp_img_btn_y && my < wp_img_btn_y + 20 &&
        mx >= wp_img_btn_x && mx < wp_img_btn_x + 3 * 32) {
        int mode = (mx - wp_img_btn_x) / 32;
        if (mode >= 0 && mode < 3) {
            wp_img_mode = mode;
            dirty = 1;
            serial_write("wordpad: image size ");
            serial_write_dec((uint64_t)mode);
            serial_write(" ");
            serial_write(wp_img_path);
            serial_write("\n");
            wcopy(status, (int)sizeof status, mode == 0 ? "Image petite" : (mode == 1 ? "Image moyenne" : "Image originale"));
            return;
        }
    }
    /* Click in text area moves the caret to the nearest visual line. */
    int ty = wy + 52;
    if (my >= ty && mx >= wx + 12 && mx < wx + ww - 12) {
        rebuild();
        int row = scroll + (my - ty) / 16;
        if (row < 0) row = 0;
        if (row >= vcount) row = vcount - 1;
        int col = (mx - wx - 16) / 7;
        if (col < 0) col = 0;
        if (col > vlen[row]) col = vlen[row];
        caret = vstart[row] + col;
        if (caret > len) caret = len;
        sel_anchor = -1;
        wp_sync_state();
        slog("caret", caret);
    }
}

static void wp_draw_preview(int x, int y, int w, int h)
{
    gfx_fill(x, y, w, h, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    struct { int bx, bw; const char *label; } pb[] = {
        { 12, 130, "Page precedente" },
        { 148, 130, "Page suivante" },
        { 294, 88, "Imprimer" },
        { 390, 80, "Fermer" },
    };
    for (int i = 0; i < 4; i++) {
        gfx_fill(x + pb[i].bx, y + 8, pb[i].bw, 28, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + pb[i].bx, y + 8, pb[i].bw, 28, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(x + pb[i].bx + 8, y + 15, pb[i].label, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    char pg[48]; int pn = 0;
    pg[pn++] = 'P'; pg[pn++] = 'a'; pg[pn++] = 'g'; pg[pn++] = 'e'; pg[pn++] = ' ';
    int v = preview_page + 1;
    char num[12]; int nl = 0;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && pn < 40) pg[pn++] = num[--nl];
    pg[pn++] = ' '; pg[pn++] = '/'; pg[pn++] = ' ';
    v = preview_pages; nl = 0;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && pn < 46) pg[pn++] = num[--nl];
    pg[pn] = '\0';
    gfx_text_ui(x + 486, y + 15, pg, gfx_rgb(0x1A, 0x1A, 0x1A));

    int aw = w - 32, ah = h - 56 - 16;
    if (aw < 80) aw = 80;
    if (ah < 80) ah = 80;
    int pwi, phi; wp_page_dims(&pwi, &phi);
    int pw = 440, phh = 440 * phi / pwi;
    if (phh > 640) phh = 640;
    if (phh < 240) phh = 240;
    int dw = aw, dh = ah;
    if (dw * phh > dh * pw) dw = dh * pw / phh;
    else dh = dw * phh / pw;
    if (dw < 40) dw = 40;
    if (dh < 40) dh = 40;
    int dx = x + (w - dw) / 2;
    int dy = y + 56 + (h - 56 - 16 - dh) / 2;
    gfx_fill(dx + 4, dy + 4, dw, dh, gfx_rgb(0xB8, 0xBC, 0xC4));
    gfx_fill(dx, dy, dw, dh, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(dx, dy, dw, dh, gfx_rgb(0x90, 0x94, 0x9C));
    int paper_w_mm = page_paper ? (page_land ? 279 : 216) : (page_land ? 297 : 210);
    int paper_h_mm = page_paper ? (page_land ? 216 : 279) : (page_land ? 210 : 297);
    int mgx = dw * page_margin / paper_w_mm;
    int mgy = dh * page_margin / paper_h_mm;
    if (mgx < 6) mgx = 6;
    if (mgy < 6) mgy = 6;
    gfx_frame(dx + mgx, dy + mgy, dw - 2 * mgx, dh - 2 * mgy, gfx_rgb(0xDC, 0xE0, 0xE6));
    rebuild();
    char setup[64]; int sn = 0;
    const char *pnm = page_paper ? "Letter" : "A4";
    for (int i = 0; pnm[i]; i++) setup[sn++] = pnm[i];
    setup[sn++] = ' '; setup[sn++] = '-'; setup[sn++] = ' ';
    const char *onm = page_land ? "Paysage" : "Portrait";
    for (int i = 0; onm[i]; i++) setup[sn++] = onm[i];
    const char *ms = " - marges ";
    for (int i = 0; ms[i]; i++) setup[sn++] = ms[i];
    int mv = page_margin, md[4], mdc = 0;
    if (mv == 0) md[mdc++] = 0;
    while (mv > 0 && mdc < 4) { md[mdc++] = mv % 10; mv /= 10; }
    while (mdc > 0 && sn < 58) setup[sn++] = (char)('0' + md[--mdc]);
    setup[sn++] = ' '; setup[sn++] = 'm'; setup[sn++] = 'm'; setup[sn] = '\0';
    const char *title = has_file ? filename : "Sans titre";
    gfx_text_ui_ellipsis(dx + mgx + 4, dy + 8, title, dw - 2 * mgx - 8, gfx_rgb(0x5C, 0x5C, 0x5C));
    gfx_text_ui(dx + mgx + 4, dy + 22, setup, gfx_rgb(0x00, 0x67, 0xC0));
    int lh = (dh - 2 * mgy - 16) / WP_PREV_LINES;
    if (lh < 8) lh = 8;
    if (lh > 16) lh = 16;
    int first = preview_page * WP_PREV_LINES;
    int last = first + WP_PREV_LINES;
    if (last > vcount) last = vcount;
    int ly = dy + mgy + 4;
    char tmp[512];
    int maxc = (dw - 2 * mgx - 12) / 7;
    if (maxc > 510) maxc = 510;
    if (maxc < 4) maxc = 4;
    for (int li = first; li < last && ly + lh <= dy + dh - mgy; li++, ly += lh) {
        int st = vstart[li], ln = vlen[li];
        int n = ln < maxc ? ln : maxc;
        for (int k = 0; k < n; k++) {
            char c = buf[st + k];
            tmp[k] = (c == '\t') ? ' ' : c;
        }
        tmp[n] = '\0';
        gfx_text_ui_ellipsis(dx + mgx + 4, ly, tmp, dw - 2 * mgx - 8, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    gfx_text_ui(dx + (dw - gfx_text_ui_width(pg)) / 2, dy + dh - 16, pg,
                gfx_rgb(0x5C, 0x5C, 0x5C));
}

void wordpad_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (preview_mode) { wp_draw_preview(x, y, w, h); return; }
    wp_sync_state();
    int paper_ratio = 1000;
    if (page_paper) paper_ratio = page_land ? 1331 : 1028;
    else paper_ratio = page_land ? 1414 : 1000;
    int moff = (20 - page_margin) * 2;
    int content_w = (w - 28 + moff) * paper_ratio / 1000;
    if (content_w < 56) content_w = 56;
    int newcols = content_w / 7;
    if (newcols < 8) newcols = 8;
    if (newcols != vcols) {
        vcols = newcols;
        rebuild();
    }
    gfx_fill(x, y, w, h, w11_bg());
    /* Toolbar */
    gfx_fill(x, y, w, 46, w11_layer());
    w11_separator(x, y + 45, w);
    struct { int bx, bw; const char *label; } btns[] = {
        { 10, 78, tr("wordpad_new") },
        { 94, 78, tr("wordpad_open") },
        { 178, 88, tr("wordpad_save") },
        { 272, 74, tr("wordpad_rtf") },
        { 352, 64, wrap ? tr("wordpad_unwrap") : tr("wordpad_wrap") },
        { 422, 64, "Image" },
    };
    int mx = mouse_x(), my = mouse_y();
    for (int i = 0; i < 6; i++) {
        if (btns[i].bx + 20 > w) break;
        int bw = btns[i].bw;
        if (btns[i].bx + bw > w - 6) bw = w - 6 - btns[i].bx;
        int hot = mx >= x + btns[i].bx && mx < x + btns[i].bx + bw && my >= y + 8 && my < y + 38;
        w11_button(x + btns[i].bx, y + 8, bw, 30, btns[i].label, hot, 0, 1);
    }
    /* Format toolbar: Bold/Italic/Underline + size. */
    int fx = x + 490;
    const char *fmtlabels[3] = { "G", "I", "S" };
    for (int i = 0; i < 3; i++) {
        int on = (cur_fmt & (1<<i)) != 0;
        w11_button(fx + i*30, y+8, 28, 30, fmtlabels[i], 0, on, 1);
    }
    /* list / numbering / indent buttons, bottom left */
    {
        int fby = y + h - 62;
        int fbx = x + 10;
        struct { int dx, bw; const char *label; int on; } fb[3] = {
            { 0, 70, "Puce", cur_list == 1 },
            { 76, 70, "Num", cur_list == 2 },
            { 152, 70, "Retrait", cur_indent != 0 },
        };
        for (int i = 0; i < 3; i++) {
            int hot = mx >= fbx + fb[i].dx && mx < fbx + fb[i].dx + fb[i].bw && my >= fby && my < fby + 26;
            w11_button(fbx + fb[i].dx, fby, fb[i].bw, 26, fb[i].label, hot, fb[i].on, 1);
        }
    }
    /* Mise en page button, between list controls and the right-hand buttons. */
    {
        int pgbx = x + 10 + 230, pgby = y + h - 62;
        int hot = mx >= pgbx && mx < pgbx + 100 && my >= pgby && my < pgby + 26;
        w11_button(pgbx, pgby, 100, 26, "Mise en page", hot, 0, 1);
    }
    /* size selector */
    const char *sizes[3] = { "P", "M", "G" };
    for (int i = 0; i < 3; i++)
        w11_button(fx + 94 + i*26, y+8, 23, 30, sizes[i], 0, cur_size == i, 1);
    /* align selector: left, center, right, justify */
    const char *aligns[4] = { "G", "C", "D", "J" };
    for (int i = 0; i < 4; i++)
        w11_button(fx + 178 + i*19, y+8, 18, 30, aligns[i], 0, cur_align == i, 1);

    int ax = x + 10, ay = y + 52, aw = w - 20, ah = h - 52 - 30;
    if (aw < 1) aw = 1;
    if (ah < 1) ah = 1;
    gfx_round_rect(ax, ay, aw, ah, 8, w11_border());
    gfx_round_rect(ax + 1, ay + 1, aw - 2, ah - 2, 7, gfx_rgb(0xFF, 0xFF, 0xFF));
    {
        int gx = ax + 8 + (page_margin - 20);
        if (gx < ax + 2) gx = ax + 2;
        int gr = ax + aw - 8 - (page_margin - 20);
        if (gr > ax + aw - 2) gr = ax + aw - 2;
        if (gr <= gx + 20) gr = gx + 20;
        gfx_fill(gx, ay + 3, 1, ah - 6, gfx_rgb(0xD8, 0xDC, 0xE2));
        gfx_fill(gr, ay + 3, 1, ah - 6, gfx_rgb(0xD8, 0xDC, 0xE2));
        if (page_margin != 20) {
            int gy = ay + 6 + (page_margin - 20) / 2;
            if (gy > ay + ah - 4) gy = ay + ah - 4;
            gfx_fill(gx, gy, gr - gx, 1, gfx_rgb(0xE4, 0xE7, 0xEC));
        }
    }
    rebuild();
    int lines_per_page = (ah - 12) / 16;
    if (lines_per_page < 1) lines_per_page = 1;
    int cl = vs_line_of_caret();
    if (cl < scroll) scroll = cl;
    if (cl >= scroll + lines_per_page) scroll = cl - lines_per_page + 1;
    if (scroll < 0) scroll = 0;
    int slo = has_sel() ? sel_lo() : -1, shi = has_sel() ? sel_hi() : -1;
    for (int r = 0; r < lines_per_page && scroll + r < vcount; r++) {
        int li = scroll + r;
        int s = vstart[li], l = vlen[li];
        int ly = ay + 6 + r * 16;
        int para_ps = wp_para_start(s);
        int list_kind = (para_ps < len) ? wp_list[para_ps] : 0;
        int first_line = (s == para_ps);
        int area_x = ax + 8;
        if (first_line && s < WP_MAX && wp_indent[s]) area_x += 24;
        if (list_kind && first_line) {
            char pfx[16];
            wp_list_prefix(s, pfx, (int)sizeof pfx);
            int pfxw = gfx_text_ui_width(pfx);
            gfx_text_ui(area_x, ly, pfx, gfx_rgb(0x1A, 0x1A, 0x1A));
            area_x += pfxw;
        } else if (list_kind && !first_line) {
            area_x += 16;
        }
        if (area_x > ax + aw - 40) area_x = ax + aw - 40;
        int area_w = (ax + aw - 8) - area_x;
        if (area_w < 20) area_w = 20;
        int align = (s < len) ? wp_align[s] : 0;
        if (l > 0) {
            int tw = wp_range_w(s, 0, l);
            int tx = area_x;
            if (align == 1 && tw < area_w) tx = area_x + (area_w - tw) / 2;
            else if (align == 2 && tw < area_w) tx = area_x + area_w - tw;
            if (slo >= 0 && shi > slo && s < shi && s + l > slo) {
                int hs = slo > s ? slo - s : 0;
                int he = shi < s + l ? shi - s : l;
                int x0 = tx + wp_range_w(s, 0, hs);
                int x1 = tx + wp_range_w(s, 0, he);
                gfx_fill(x0, ly - 2, x1 - x0 > 0 ? x1 - x0 : 1, 15, gfx_rgb(0xCC, 0xE4, 0xF7));
            }
            int cx = tx;
            int i = 0;
            while (i < l) {
                uint8_t f = (s + i < len) ? wp_fmt[s + i] : 0;
                uint8_t z = (s + i < len) ? wp_size[s + i] : 1;
                int j = i;
                char tmp[512]; int tn = 0;
                while (j < l && (s + j >= len ||
                       (wp_fmt[s + j] == f && wp_size[s + j] == z)) && tn < 511) {
                    tmp[tn++] = (buf[s + j] == '\t') ? ' ' : buf[s + j];
                    j++;
                }
                wp_draw_chunk(cx, ly, tmp, tn, f, z, gfx_rgb(0x1A, 0x1A, 0x1A));
                cx += wp_chunk_w(tmp, tn, f, z);
                i = j;
            }
        }
        if (cl == li) {
            int col = caret - s;
            if (col < 0) col = 0;
            if (col > l) col = l;
            int lw = wp_range_w(s, 0, l);
            int tx = area_x;
            if (align == 1 && lw < area_w) tx = area_x + (area_w - lw) / 2;
            else if (align == 2 && lw < area_w) tx = area_x + area_w - lw;
            int cx = tx + wp_range_w(s, 0, col);
            gfx_fill(cx, ly - 1, 1, 14, gfx_rgb(0x00, 0x00, 0x00));
        }
    }

    /* Inserted image, drawn after the text. */
    /* Apercu and Tableau buttons bottom right above status bar. */
    {
        int tbx = ax + aw - 100, tby = y + h - 62;
        int abx = tbx - 94;
        gfx_fill(abx, tby, 86, 26, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(abx, tby, 86, 26, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(abx + 16, tby + 6, "Apercu", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_fill(tbx, tby, 86, 26, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(tbx, tby, 86, 26, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(tbx + 14, tby + 6, "Tableau", gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (wp_img_w > 0 && wp_img_h > 0) {
        int dw, dh;
        if (wp_img_mode == 0) dw = 160;
        else if (wp_img_mode == 1) dw = 320;
        else dw = wp_img_w;
        dh = wp_img_h * dw / wp_img_w;
        if (dw > aw - 16) { dh = dh * (aw - 16) / dw; dw = aw - 16; }
        int iy = ay + 6 + (vcount - scroll) * 16;
        if (iy > ay + 60) iy = ay + 60;
        int maxh = (ay + ah - 44) - iy;
        if (maxh < 30) maxh = 30;
        if (dh > maxh) { dw = dw * maxh / dh; dh = maxh; }
        if (dw < 8) dw = 8;
        if (dh < 8) dh = 8;
        int ix = ax + 8;
        gfx_fill(ix - 1, iy - 1, dw + 2, dh + 2, gfx_rgb(0xD0, 0xD0, 0xD0));
        for (int row = 0; row < dh; row++) {
            int sy = row * wp_img_h / dh;
            for (int col = 0; col < dw; col++) {
                int sx = col * wp_img_w / dw;
                const uint8_t *q = &wp_img_rgb[(sy * wp_img_w + sx) * 3];
                gfx_pixel(ix + col, iy + row, gfx_rgb(q[0], q[1], q[2]));
            }
        }
        gfx_frame(ix - 1, iy - 1, dw + 2, dh + 2, gfx_rgb(0x70, 0x70, 0x70));
        wp_img_btn_x = ax + 8;
        wp_img_btn_y = iy + dh + 6;
        const char *sizes2[3] = { "P", "M", "O" };
        for (int i = 0; i < 3; i++) {
            uint32_t bg = (wp_img_mode == i) ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xFA, 0xFA, 0xFA);
            uint32_t fg = (wp_img_mode == i) ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
            gfx_fill(wp_img_btn_x + i * 32, wp_img_btn_y, 28, 20, bg);
            gfx_frame(wp_img_btn_x + i * 32, wp_img_btn_y, 28, 20, gfx_rgb(0x80, 0x80, 0x80));
            gfx_text_ui(wp_img_btn_x + i * 32 + 10, wp_img_btn_y + 3, sizes2[i], fg);
        }
        gfx_text_ui(wp_img_btn_x + 104, wp_img_btn_y + 3,
                    wp_img_mode == 0 ? "Petite" : (wp_img_mode == 1 ? "Moyenne" : "Originale"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
    }

    /* Simple table grid, drawn under the text. */
    if (wp_tbl_rows > 0 && wp_tbl_cols > 0) {
        int tx = ax + 8;
        int ty = ay + 6 + (vcount > 0 ? vcount : 1) * 16;
        if (wp_img_w > 0) ty = ay + 70;
        if (ty > y + h - 120) ty = y + h - 120;
        int cw = 90, rh = 24;
        for (int r = 0; r < wp_tbl_rows; r++) {
            for (int c = 0; c < wp_tbl_cols; c++) {
                int cxx = tx + c * cw, cyy = ty + r * rh;
                gfx_fill(cxx, cyy, cw, rh, gfx_rgb(0xFF, 0xFF, 0xFF));
                gfx_frame(cxx, cyy, cw, rh, gfx_rgb(0x60, 0x60, 0x60));
            }
        }
        wp_tbl_btn_x = tx;
        wp_tbl_btn_y = ty + wp_tbl_rows * rh + 6;
        const char *tl[5] = { "+L", "-L", "+C", "-C", "X" };
        for (int i = 0; i < 5; i++) {
            int bx = wp_tbl_btn_x + i * 32;
            gfx_fill(bx, wp_tbl_btn_y, 28, 20, gfx_rgb(0xFA, 0xFA, 0xFA));
            gfx_frame(bx, wp_tbl_btn_y, 28, 20, gfx_rgb(0x80, 0x80, 0x80));
            gfx_text_ui(bx + 7, wp_tbl_btn_y + 3, tl[i], gfx_rgb(0x1A, 0x1A, 0x1A));
        }
        char tn[32]; int tnl = 0;
        const char *tp = "Tableau ";
        for (int i = 0; tp[i]; i++) tn[tnl++] = tp[i];
        tn[tnl++] = (char)('0' + wp_tbl_rows);
        tn[tnl++] = 'x';
        tn[tnl++] = (char)('0' + wp_tbl_cols);
        tn[tnl] = '\0';
        gfx_text_ui(wp_tbl_btn_x + 5 * 32 + 8, wp_tbl_btn_y + 3, tn, gfx_rgb(0x5C, 0x5C, 0x5C));
    }

    /* Status bar */
    gfx_fill(x, y + h - 30, w, 30, w11_layer());
    w11_separator(x, y + h - 30, w);
    char line[160]; int n = 0;
    const char *fn = has_file ? filename : tr("wordpad_untitled");
    for (int i = 0; fn[i] && n < 90; i++) line[n++] = fn[i];
    if (dirty) { line[n++] = ' '; line[n++] = '*'; }
    line[n] = '\0';
    gfx_text_ui(ax + 2, y + h - 22, line, gfx_rgb(0x1A, 0x1A, 0x1A));
    {
        char pl[48]; int pn = 0;
        const char *pp = page_paper ? "Letter" : "A4";
        for (int i = 0; pp[i]; i++) pl[pn++] = pp[i];
        pl[pn++] = ' ';
        const char *oo = page_land ? "Paysage" : "Portrait";
        for (int i = 0; oo[i]; i++) pl[pn++] = oo[i];
        const char *mm = " mm";
        for (int i = 0; mm[i]; i++) pl[pn++] = mm[i];
        pl[pn] = '\0';
        char ml[48]; int mn = 0;
        const char *mp = "Marges ";
        for (int i = 0; mp[i]; i++) ml[mn++] = mp[i];
        int mv = page_margin, mdig[4], md = 0;
        if (mv == 0) mdig[md++] = 0;
        while (mv > 0 && md < 4) { mdig[md++] = mv % 10; mv /= 10; }
        while (md > 0 && mn < 40) ml[mn++] = (char)('0' + mdig[--md]);
        for (int i = 0; mm[i]; i++) ml[mn++] = mm[i];
        ml[mn] = '\0';
        gfx_text_ui(ax + aw - 330, y + h - 22, pl, gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_text_ui(ax + aw - 220, y + h - 22, ml, gfx_rgb(0x5C, 0x5C, 0x5C));
    }
    gfx_text_ui(ax + aw - 110, y + h - 22, status, w11_muted());

    /* Dialog */
    if (dl == 5) {
        int dw = 420, dh = 230;
        int dx = x + (w - dw) / 2, dy = y + 120;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 50);
        gfx_fill(dx, dy, dw, dh, gfx_rgb(0xF6, 0xF7, 0xF9));
        gfx_frame(dx, dy, dw, dh, gfx_rgb(0x40, 0x40, 0x40));
        gfx_text_ui_bold(dx + 14, dy + 12, "Mise en page", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(dx + 14, dy + 48, "Papier", gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_text_ui(dx + 14, dy + 84, "Orientation", gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_text_ui(dx + 14, dy + 120, "Marges", gfx_rgb(0x5C, 0x5C, 0x5C));
        struct { int x, y, w, on; const char *lab; } pb[7] = {
            { 90, 40, 86, dlg_paper == 0, "A4" },
            { 186, 40, 86, dlg_paper == 1, "Letter" },
            { 90, 76, 100, dlg_land == 0, "Portrait" },
            { 200, 76, 100, dlg_land == 1, "Paysage" },
            { 90, 112, 82, dlg_margin == 10, "Etroite" },
            { 180, 112, 82, dlg_margin == 20, "Normale" },
            { 270, 112, 82, dlg_margin == 30, "Large" },
        };
        for (int i = 0; i < 7; i++) {
            int bx = dx + pb[i].x, by = dy + pb[i].y;
            gfx_fill(bx, by, pb[i].w, 26, pb[i].on ? gfx_rgb(0x00, 0x67, 0xC0) : gfx_rgb(0xFA, 0xFA, 0xFA));
            gfx_frame(bx, by, pb[i].w, 26, gfx_rgb(0x80, 0x80, 0x80));
            int lw = gfx_text_ui_width(pb[i].lab);
            gfx_text_ui(bx + (pb[i].w - lw) / 2, by + 7, pb[i].lab,
                        pb[i].on ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
        }
        int by = dy + dh - 38;
        gfx_fill(dx + dw - 200, by, 90, 26, gfx_rgb(0x00, 0x78, 0xD4));
        gfx_text_ui(dx + dw - 188, by + 5, tr("ok"), gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(dx + dw - 100, by, 88, 26, gfx_rgb(0xEA, 0xEA, 0xEA));
        gfx_frame(dx + dw - 100, by, 88, 26, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(dx + dw - 84, by + 5, tr("cancel"), gfx_rgb(0x1A, 0x1A, 0x1A));
    } else if (dl == 1 || dl == 2 || dl == 4) {
        int dw = 560, dh = 440;
        int dx = x + (w - dw) / 2, dy = y + (h - dh) / 2;
        uint32_t acc = gfx_rgb(0x00, 0x78, 0xD4);
        uint32_t ink = gfx_rgb(0x1A, 0x1A, 0x1A);
        uint32_t muted = gfx_rgb(0x5C, 0x5C, 0x5C);
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 50);
        gfx_fill(dx, dy, dw, dh, gfx_rgb(0xF6, 0xF7, 0xF9));
        gfx_frame(dx, dy, dw, dh, gfx_rgb(0x40, 0x40, 0x40));
        gfx_text_ui_bold(dx + 12, dy + 8, dl == 1 ? tr("wordpad_save_as") :
                         (dl == 4 ? "Insérer une image (.bmp/.png)" : tr("wordpad_open_title")), ink);
        /* Address bar. */
        gfx_fill(dx + 10, dy + 28, dw - 20, 22, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(dx + 10, dy + 28, dw - 20, 22, gfx_rgb(0xB0, 0xB0, 0xB0));
        gfx_text_ui(dx + 14, dy + 32, tr("dlg_address"), muted);
        gfx_text_ui(dx + 60, dy + 32, dlg_dir, acc);
        /* Up button and type filters. */
        gfx_fill(dx + 10, dy + 56, 74, 24, gfx_rgb(0xEA, 0xEA, 0xEA));
        gfx_frame(dx + 10, dy + 56, 74, 24, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(dx + 18, dy + 62, tr("dlg_up"), ink);
        gfx_text_ui(dx + 92, dy + 62, tr("dlg_type"), muted);
        for (int i = 0; i < WP_DLG_FILTER_N; i++) {
            int fx = dx + 140 + i * 96;
            int on = (i == wp_filter);
            const char *lab = dl == 4 ? wp_img_filter_label[i] : wp_filter_label[i];
            gfx_fill(fx, dy + 56, 92, 24, on ? acc : gfx_rgb(0xEA, 0xEA, 0xEA));
            gfx_frame(fx, dy + 56, 92, 24, gfx_rgb(0x80, 0x80, 0x80));
            gfx_text_ui(fx + 6, dy + 62, lab, on ? gfx_rgb(0xFF, 0xFF, 0xFF) : ink);
        }
        /* Name field. */
        gfx_text_ui(dx + 10, dy + 131, tr("dlg_name"), muted);
        gfx_fill(dx + 56, dy + 126, dw - 66, 24, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(dx + 56, dy + 126, dw - 66, 24, acc);
        gfx_text_ui(dx + 62, dy + 131, dlg_path, ink);
        gfx_fill(dx + 62 + gfx_text_ui_width(dlg_path), dy + 130, 1, 15, ink);
        /* Folder tree and file list. */
        int ly = dy + 160;
        int rows = (dh - 160 - 48 - 24) / 18; if (rows < 1) rows = 1;
        gfx_fill(dx + 6, ly - 2, 134, rows * 18 + 24, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(dx + 6, ly - 2, 134, rows * 18 + 24, gfx_rgb(0xB0, 0xB0, 0xB0));
        gfx_text_ui(dx + 12, ly + 2, tr("dlg_nav_tree"), muted);
        int ty = ly + 22;
        for (int i = 0; i < wp_tree_count && i < rows; i++) {
            int ry = ty + i * 18;
            if (wp_tree_full[i][0] != '@' && strcmp(wp_tree_full[i], dlg_dir) == 0) gfx_fill(dx + 8, ry - 2, 130, 18, gfx_rgb(0xCC, 0xE4, 0xF7));
            gfx_text_ui(dx + 12, ry, wp_tree_name[i], ink);
        }
        gfx_fill(dx + 144, ly - 2, dw - 150, rows * 18 + 24, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(dx + 144, ly - 2, dw - 150, rows * 18 + 24, gfx_rgb(0xB0, 0xB0, 0xB0));
        int lw = dw - 150, lx = dx + 144;
        int have_cols = (lw > 380);
        int ctype = lx + (lw * 48) / 100;
        int csize = dx + dw - 10;
        int szw = gfx_text_ui_width(tr("dlg_col_size"));
        gfx_text_ui(dx + 150, ly + 2, tr("dlg_col_name"), muted);
        if (have_cols) {
            gfx_text_ui(ctype, ly + 2, tr("dlg_col_type"), muted);
            gfx_text_ui(csize - szw, ly + 2, tr("dlg_col_size"), muted);
        }
        for (int i = 0; i < wp_dlg_count && i < rows; i++) {
            int ry = ty + i * 18;
            if (i == wp_dlg_sel) gfx_fill(dx + 146, ry - 2, dw - 154, 18, gfx_rgb(0xCC, 0xE4, 0xF7));
            char label[96]; int li = 0;
            if (wp_dlg_isdir[i]) label[li++] = '[';
            for (int k = 0; wp_dlg_names[i][k] && li < 92; k++) label[li++] = wp_dlg_names[i][k];
            if (wp_dlg_isdir[i]) label[li++] = ']';
            label[li] = '\0';
            if (have_cols) {
                gfx_text_ui_ellipsis(dx + 150, ry, label, ctype - dx - 156, ink);
                gfx_text_ui_ellipsis(ctype, ry, wp_kind_label(wp_dlg_names[i], wp_dlg_isdir[i]), csize - szw - ctype - 6, muted);
                char sz[24]; wp_size_str(wp_dlg_full[i], wp_dlg_isdir[i], sz, sizeof sz);
                if (sz[0]) gfx_text_ui(csize - gfx_text_ui_width(sz), ry, sz, muted);
            } else {
                gfx_text_ui(dx + 150, ry, label, ink);
            }
        }
        if (wp_dlg_count == 0) gfx_text_ui(dx + 150, ty, tr("dlg_empty"), muted);
        if (wp_dlg_place == 2) {
            const char *nv = tr("dlg_nav_network");
            const char *nd = tr("dlg_nav_network_desc");
            int nx = dx + 8;
            gfx_text_ui(nx, dy + dh - 52, nv, ink);
            nx += gfx_text_ui_width(nv) + 6;
            gfx_text_ui_ellipsis(nx, dy + dh - 52, nd, dw - 16 - (nx - dx), muted);
        } else {
            gfx_text_ui(dx + 8, dy + dh - 52, tr("dlg_hint"), muted);
        }
        int by = dy + dh - 38;
        gfx_fill(dx + dw - 200, by, 90, 26, acc);
        gfx_text_ui(dx + dw - 188, by + 5, tr("ok"), gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(dx + dw - 100, by, 88, 26, gfx_rgb(0xEA, 0xEA, 0xEA));
        gfx_frame(dx + dw - 100, by, 88, 26, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(dx + dw - 84, by + 5, tr("cancel"), ink);
    }
    if (fdlg) {
        int dw = 420, dh = fdlg == 2 ? 150 : 120;
        int dx = x + (w - dw) / 2, dy = y + 120;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 50);
        gfx_fill(dx, dy, dw, dh, gfx_rgb(0xF6, 0xF7, 0xF9));
        gfx_frame(dx, dy, dw, dh, gfx_rgb(0x40, 0x40, 0x40));
        gfx_text_ui_bold(dx + 14, dy + 12, fdlg == 1 ? "Rechercher" : "Remplacer", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(dx + 14, dy + 32, "Chercher:", gfx_rgb(0x5C, 0x5C, 0x5C));
        gfx_fill(dx + 90, dy + 30, dw - 104, 20, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(dx + 90, dy + 30, dw - 104, 20, gfx_rgb(0x00, 0x78, 0xD4));
        gfx_text_ui(dx + 94, dy + 33, find_text, gfx_rgb(0x1A, 0x1A, 0x1A));
        if (fdlg == 2) {
            gfx_text_ui(dx + 14, dy + 58, "Remplacer:", gfx_rgb(0x5C, 0x5C, 0x5C));
            gfx_fill(dx + 90, dy + 56, dw - 104, 20, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(dx + 90, dy + 56, dw - 104, 20, gfx_rgb(0x00, 0x78, 0xD4));
            gfx_text_ui(dx + 94, dy + 59, repl_text, gfx_rgb(0x1A, 0x1A, 0x1A));
        }
        gfx_text_ui(dx + 14, dy + dh - 18, "Entree: OK  Tab: champ  Esc: annuler", gfx_rgb(0x5C, 0x5C, 0x5C));
    }
    if (dl == 3) {
        int dw = 460, dh = 170;
        int dx = x + (w - dw) / 2, dy = y + (h - dh) / 2;
        if (dx < x + 4) dx = x + 4;
        if (dy < y + 4) dy = y + 4;
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 70);
        w11_dialog(dx, dy, dw, dh, 8, w11_card(), w11_border());
        gfx_text_ui_bold(dx + 18, dy + 18, tr("dlg_save_changes"), w11_ink());
        gfx_text_ui_ellipsis(dx + 18, dy + 48, tr("dlg_changes_lost"), dw - 36, w11_ink());
        int by = dy + dh - 42, bx = dx + dw - 12 - 372;
        int bh = (my >= by && my < by + 30);
        w11_button_focus(bx, by, 100, 30, tr("dlg_save"), bh && mx >= bx && mx < bx + 100, 1, 1, close_focus == 0);
        w11_button_focus(bx + 108, by, 164, 30, tr("dlg_dont_save"), bh && mx >= bx + 108 && mx < bx + 272, 0, 1, close_focus == 1);
        w11_button_focus(bx + 280, by, 92, 30, tr("cancel"), bh && mx >= bx + 280 && mx < bx + 372, 0, 1, close_focus == 2);
    }
}
