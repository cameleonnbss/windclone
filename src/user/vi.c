/* WindClone — /bin/vi: a small full-screen modal editor.
 *
 * Usage: vi [file]
 *
 * Modes: command (the default), insert (i, a, I, A, o, O), visual (v, V),
 * and the one-line prompt for :commands and / or ? regex search.  ESC
 * returns to command mode; tui.h decodes arrows, Home/End/PageUp/PageDown,
 * Delete and a bare ESC.
 *
 * Command mode: h j k l and arrows, 0 ^ $ Home End, w b, g/G, PgUp/PgDn,
 * i a I A o O, x X D C r<char>, dd yy p P, "a.."z named registers (append
 * with "A.."Z, "_ black hole), u undo and Ctrl-R redo (8 levels), v/V/Ctrl-V
 * visual mode (character, line, block: d, y, c, o, p), q{reg} / @{reg}
 * macros, / and ? regex search, n/N next/previous, :w [:file],
 * :q, :q!, :wq, :x, :N (line number), :e[!] [file], :[%]s/pat/repl/[g],
 * :set number|nonumber|ignorecase|noignorecase.
 * Insert mode: printable text, Enter, Backspace, Delete, arrows, ESC.
 *
 * Patterns use the shared basic regex engine (src/user/uregex.h): ., *,
 * ^, $, [...], \(...\), \1, \+ \? \{m,n\}, \|.  A line longer than
 * VI_SEARCH_LINE is searched on its first VI_SEARCH_LINE bytes.
 *
 * Rendering uses the terminal's in-band escapes: a form feed clears the
 * screen, one '\n' ends a row, and the cursor cell is painted with the
 * FS+palette escape (shell.c's COLOR_ESC 0x1C) because this terminal has no
 * cursor-addressing escape.  TUI_PLAIN in the environment disables that
 * highlight (the host tests use it).
 *
 * Limits: buffer up to 256 KiB; 8 undo levels; 26 named registers of
 * VI_REG_MAX bytes plus the unnamed register; block visual supports
 * d/x/y/c/p/I/A but not o (corners) or text drawn outside the block; macros
 * nest up to 8 levels and keep arrows/Home/End/PgUp/PgDn as keys; :set has
 * number and ignorecase only.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tui.h"
#include "uregex.h"

#define VI_DOC_MAX    (256 * 1024)
#define VI_REG_MAX    4096
#define VI_REG_COUNT  27         /* 0 unnamed, 1..26 = a..z */
#define VI_UNDO_LEVELS 8
#define VI_SEARCH_LINE 1024
#define VI_SUB_LINE   8192
#define VI_SUB_OUT    16384
#define VI_STATUS_MAX 200
#define VI_MSG_MAX    160
#define VI_OUT_MAX    24576
#define VI_COLOR_ESC  0x1c

static char doc[VI_DOC_MAX];
static int dlen, dpos;
static char undo_docs[VI_UNDO_LEVELS][VI_DOC_MAX];
static int undo_len[VI_UNDO_LEVELS], undo_pos[VI_UNDO_LEVELS];
static int undo_head, undo_count;
static char redo_docs[VI_UNDO_LEVELS][VI_DOC_MAX];
static int redo_len[VI_UNDO_LEVELS], redo_pos[VI_UNDO_LEVELS];
static int redo_head, redo_count;
static char vpath[UT_PATH_MAX];
static int dirty;
static char msg[VI_MSG_MAX];

static int vcols = 62, vrows = 17, body_rows = 15;
static int top_line, left_col;
static int mode_ins;
static int plain;

static char cmdline[256];
static int cmd_active;           /* 0 none, 1 ':', 2 '/', 3 '?' */
static char last_search[256];
static int search_valid, search_dir;

struct vreg {
    char data[VI_REG_MAX];
    int len;
    int line;
    int valid;
};
static struct vreg regs[VI_REG_COUNT];
static int reg_sel;              /* 0 unnamed, 1..26, -1 black hole */
static int reg_append;
static int pending_quote;

static int vismode;               /* 0 none, 1 char, 2 line, 3 block */
static int vis_anchor;
static int blk_l1, blk_c1, blk_l2, blk_c2;
static int opt_number, opt_ignorecase;

static int macro_rec;             /* 0 none, 1..26 = recording into a..z */
static int macro_last;            /* last @ register, 1..26, 0 = none */
#define VI_MACRO_DEPTH 8
struct macro_frame {
    unsigned char buf[VI_REG_MAX];
    int len, pos;
};
static struct macro_frame macro_frames[VI_MACRO_DEPTH];
static int macro_depth;           /* 0 not playing; >0 frames on the stack */

/* Block insert/append (I/A in visual block) state. */
static int blk_ins_active;
static int blk_ins_l1, blk_ins_l2, blk_ins_col, blk_ins_n;

static char pending_cmd;

static char vout[VI_OUT_MAX];
static int volen;

/* --- output buffer ---------------------------------------------------- */

static void vo_reset(void)
{
    volen = 0;
}

static void vo_putc(char c)
{
    if (volen < VI_OUT_MAX - 1)
        vout[volen++] = c;
}

static void vo_puts(const char *s)
{
    for (int i = 0; s[i] != '\0'; i++)
        vo_putc(s[i]);
}

static void vo_flush(void)
{
    vo_putc('\0');
    (void)ut_write_all(STDOUT_FILENO, vout, volen - 1);
    volen = 0;
}

static void vi_msg(const char *a, const char *b, const char *c)
{
    int n = 0;
    const char *parts[3] = { a, b, c };
    for (int p = 0; p < 3; p++) {
        if (parts[p] == NULL)
            continue;
        for (int i = 0; parts[p][i] != '\0' && n < VI_MSG_MAX - 1; i++)
            msg[n++] = parts[p][i];
    }
    msg[n] = '\0';
}

static void vi_msg_num(int v, const char *suffix)
{
    char nb[16];
    int nn = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (v < 0)
        nb[nn++] = '-';
    char rev[16];
    int rn = 0;
    if (u == 0)
        rev[rn++] = '0';
    while (u > 0 && rn < 14) {
        rev[rn++] = (char)('0' + u % 10);
        u /= 10;
    }
    while (rn > 0 && nn < 15)
        nb[nn++] = rev[--rn];
    nb[nn] = '\0';
    vi_msg(nb, suffix, NULL);
}

/* --- buffer primitives ------------------------------------------------ */

static void vi_copy(char *dst, const char *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = src[i];
}

static int vi_line_start(int p)
{
    while (p > 0 && doc[p - 1] != '\n')
        p--;
    return p;
}

static int vi_line_end(int p)
{
    while (p < dlen && doc[p] != '\n')
        p++;
    return p;
}

static int vi_line_count(void)
{
    int n = 0;
    for (int i = 0; i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    if (dlen == 0)
        return 1;
    if (doc[dlen - 1] != '\n')
        n++;
    return n < 1 ? 1 : n;
}

static int vi_line_start_n(int want)
{
    int line = 0, i = 0;
    while (line < want) {
        while (i < dlen && doc[i] != '\n')
            i++;
        if (i >= dlen)
            break;
        i++;
        line++;
    }
    return i;
}

static int vi_line_of_pos(int p)
{
    int n = 0, lines = vi_line_count();
    if (p > dlen)
        p = dlen;
    for (int i = 0; i < p; i++)
        if (doc[i] == '\n')
            n++;
    if (n >= lines)
        n = lines - 1;
    if (n < 0)
        n = 0;
    return n;
}

static int vi_cursor_line(void)
{
    return vi_line_of_pos(dpos);
}

/* Push the current buffer on the ring of undo levels (no redo clearing). */
static void vi_undo_push_raw(void)
{
    vi_copy(undo_docs[undo_head], doc, dlen);
    undo_len[undo_head] = dlen;
    undo_pos[undo_head] = dpos;
    undo_head = (undo_head + 1) % VI_UNDO_LEVELS;
    if (undo_count < VI_UNDO_LEVELS)
        undo_count++;
}

/* A new change: save the previous state and forget any redo states. */
static void vi_snapshot(void)
{
    redo_head = 0;
    redo_count = 0;
    vi_undo_push_raw();
}

static void vi_redo_push_raw(void)
{
    vi_copy(redo_docs[redo_head], doc, dlen);
    redo_len[redo_head] = dlen;
    redo_pos[redo_head] = dpos;
    redo_head = (redo_head + 1) % VI_UNDO_LEVELS;
    if (redo_count < VI_UNDO_LEVELS)
        redo_count++;
}

static void vi_undo_clear(void)
{
    undo_head = 0;
    undo_count = 0;
    redo_head = 0;
    redo_count = 0;
}

static void vi_insert_at(int at, const char *s, int n)
{
    if (at < 0)
        at = 0;
    if (at > dlen)
        at = dlen;
    if (n <= 0)
        return;
    if (dlen + n > VI_DOC_MAX - 1) {
        vi_msg("E: buffer full", NULL, NULL);
        return;
    }
    for (int i = dlen - 1; i >= at; i--)
        doc[i + n] = doc[i];
    for (int i = 0; i < n; i++)
        doc[at + i] = s[i];
    dlen += n;
}

static void vi_delete_at(int a, int b)
{
    if (a < 0)
        a = 0;
    if (b > dlen)
        b = dlen;
    if (a >= b)
        return;
    int n = b - a;
    for (int i = a; i + n < dlen; i++)
        doc[i] = doc[i + n];
    dlen -= n;
}

static void vi_clamp_cursor(void)
{
    if (dpos > dlen)
        dpos = dlen;
    if (dpos < 0)
        dpos = 0;
    if (dlen == 0) {
        dpos = 0;
        return;
    }
    if (mode_ins == 0) {
        if (dpos >= dlen)
            dpos = vi_line_start(dlen - 1);
        else {
            int le = vi_line_end(dpos);
            if (dpos > le)
                dpos = le;
            if (dpos < dlen && doc[dpos] == '\n' &&
                dpos > vi_line_start(dpos))
                dpos--;
        }
    }
}

/* --- registers -------------------------------------------------------- */

static int vi_take_reg(void)
{
    int r = reg_sel;
    reg_sel = 0;
    return r;
}

static void vi_reg_clear(void)
{
    reg_sel = 0;
    reg_append = 0;
}

/* Store data in register r (0 unnamed, 1..26 a..z, -1 black hole).  An
 * uppercase selection sets reg_append and appends to the lowercase register. */
static void vi_reg_store(int r, const char *data, int n, int linewise)
{
    if (r < 0) {
        reg_append = 0;
        return;
    }
    if (r >= VI_REG_COUNT)
        r = 0;
    if (n < 0)
        n = 0;
    if (n > VI_REG_MAX - 1)
        n = VI_REG_MAX - 1;
    struct vreg *v = &regs[r];
    if (r > 0 && reg_append && v->valid) {
        if (v->line && linewise && v->len < VI_REG_MAX - 1) {
            v->data[v->len++] = '\n';
        }
        int room = VI_REG_MAX - 1 - v->len;
        if (room > 0) {
            int add = n < room ? n : room;
            for (int i = 0; i < add; i++)
                v->data[v->len + i] = data[i];
            v->len += add;
        }
        v->line = v->line && linewise;
    } else {
        for (int i = 0; i < n; i++)
            v->data[i] = data[i];
        v->len = n;
        v->valid = 1;
        v->line = linewise;
    }
    reg_append = 0;
    if (r != 0)
        regs[0] = regs[r];
}

/* --- movement --------------------------------------------------------- */

/* UTF-8 helpers: a multi-byte character counts as one cursor step and one
 * display cell. */
static int vi_cp_len_at(int pos)
{
    if (pos < 0 || pos >= dlen)
        return 1;
    unsigned char c = (unsigned char)doc[pos];
    int l = 1;
    if ((c & 0xE0) == 0xC0) l = 2;
    else if ((c & 0xF0) == 0xE0) l = 3;
    else if ((c & 0xF8) == 0xF0) l = 4;
    if (pos + l > dlen)
        return 1;
    for (int k = 1; k < l; k++)
        if (((unsigned char)doc[pos + k] & 0xC0) != 0x80)
            return 1;
    return l;
}

static int vi_prev_cp(int pos)
{
    if (pos <= 0)
        return 0;
    int p = pos - 1;
    while (p > 0 && ((unsigned char)doc[p] & 0xC0) == 0x80)
        p--;
    return p;
}

static int vi_next_cp(int pos)
{
    if (pos >= dlen)
        return dlen;
    int n = pos + vi_cp_len_at(pos);
    return n > dlen ? dlen : n;
}

static void vi_move_h(void)
{
    int ls = vi_line_start(dpos);
    if (dpos > ls) {
        int p = vi_prev_cp(dpos);
        dpos = p < ls ? ls : p;
    }
}

static void vi_move_l(void)
{
    int le = vi_line_end(dpos);
    if (dpos < le) {
        int p = vi_next_cp(dpos);
        dpos = p > le ? le : p;
    }
}

static void vi_move_vertical(int dir)
{
    int lines = vi_line_count();
    int cur = vi_cursor_line();
    int ls = vi_line_start(dpos);
    int col = dpos - ls;
    int target = cur + dir;
    if (target < 0 || target >= lines)
        return;
    int ns = vi_line_start_n(target);
    int ne = vi_line_end(ns);
    if (col > ne - ns)
        col = ne - ns;
    dpos = ns + col;
}

static int vi_is_word(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c >= 128;
}

static int vi_is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static void vi_move_w(void)
{
    int p = dpos;
    if (p < dlen && !vi_is_space((unsigned char)doc[p])) {
        if (vi_is_word((unsigned char)doc[p])) {
            while (p < dlen && vi_is_word((unsigned char)doc[p]))
                p++;
        } else {
            while (p < dlen && !vi_is_space((unsigned char)doc[p]) &&
                   !vi_is_word((unsigned char)doc[p]))
                p++;
        }
    }
    while (p < dlen && vi_is_space((unsigned char)doc[p]))
        p++;
    if (p >= dlen) {
        int lines = vi_line_count();
        dpos = vi_line_start_n(lines - 1);
    } else {
        dpos = p;
    }
}

static void vi_move_b(void)
{
    int p = dpos;
    if (p > 0)
        p--;
    while (p > 0 && vi_is_space((unsigned char)doc[p]))
        p--;
    while (p > 0) {
        int prev = (unsigned char)doc[p - 1];
        int cur = (unsigned char)doc[p];
        if (vi_is_space(prev))
            break;
        if (vi_is_word(prev) != vi_is_word(cur))
            break;
        p--;
    }
    dpos = p;
}

static void vi_goto_last_line(void)
{
    int lines = vi_line_count();
    dpos = vi_line_start_n(lines - 1);
}

/* Navigation shared by command and visual modes. Returns 1 if c was a
 * motion key. */
static int vi_motion(int c)
{
    switch (c) {
    case 'h':
    case TUI_LEFT:
        vi_move_h();
        return 1;
    case 'l':
    case TUI_RIGHT:
        vi_move_l();
        return 1;
    case 'j':
    case TUI_DOWN:
        vi_move_vertical(1);
        return 1;
    case 'k':
    case TUI_UP:
        vi_move_vertical(-1);
        return 1;
    case '0':
    case TUI_HOME:
        dpos = vi_line_start(dpos);
        return 1;
    case '^': {
        int p = vi_line_start(dpos);
        int le = vi_line_end(p);
        while (p < le && (doc[p] == ' ' || doc[p] == '\t'))
            p++;
        dpos = p;
        return 1;
    }
    case '$':
    case TUI_END: {
        int ls = vi_line_start(dpos);
        int le = vi_line_end(ls);
        dpos = le > ls ? le - 1 : ls;
        return 1;
    }
    case 'w':
        vi_move_w();
        return 1;
    case 'b':
        vi_move_b();
        return 1;
    case 'G':
        vi_goto_last_line();
        return 1;
    case TUI_PGUP:
        for (int i = 0; i < body_rows; i++)
            vi_move_vertical(-1);
        return 1;
    case TUI_PGDN:
        for (int i = 0; i < body_rows; i++)
            vi_move_vertical(1);
        return 1;
    default:
        return 0;
    }
}

/* --- file I/O --------------------------------------------------------- */

static int vi_write_to(const char *path)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        vi_msg("E: cannot write ", ut_base(path), NULL);
        return -1;
    }
    int off = 0;
    while (off < dlen) {
        long r = wc_write(fd, doc + off, (unsigned long)(dlen - off));
        if (r <= 0) {
            wc_close(fd);
            vi_msg("E: write failed", NULL, NULL);
            return -1;
        }
        off += (int)r;
    }
    if (dlen > 0 && doc[dlen - 1] != '\n') {
        long r = wc_write(fd, "\n", 1);
        if (r != 1) {
            wc_close(fd);
            vi_msg("E: write failed", NULL, NULL);
            return -1;
        }
    }
    wc_close(fd);
    return 0;
}

static int vi_path_eq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static void vi_copy_path(const char *src)
{
    int n = 0;
    while (src[n] != '\0' && n < UT_PATH_MAX - 1) {
        vpath[n] = src[n];
        n++;
    }
    vpath[n] = '\0';
}

/* Write the current buffer. `to` empty means vpath. */
static int vi_save(const char *to)
{
    while (to != NULL && *to == ' ')
        to++;
    const char *path = (to != NULL && *to != '\0') ? to : vpath;
    if (path[0] == '\0') {
        vi_msg("E32: No file name", NULL, NULL);
        return -1;
    }
    if (vi_write_to(path) != 0)
        return -1;
    if (vpath[0] == '\0')
        vi_copy_path(path);
    if (vi_path_eq(path, vpath))
        dirty = 0;
    vi_msg("\"", ut_base(path), "\" written");
    return 0;
}

static int vi_load(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0) {
        dlen = 0;
        dpos = 0;
        return 0;                /* new file */
    }
    int n = 0;
    while (n < VI_DOC_MAX - 1) {
        long r = wc_read(fd, doc + n, (unsigned long)(VI_DOC_MAX - 1 - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    if (n == VI_DOC_MAX - 1) {
        char extra[16];
        if (wc_read(fd, extra, sizeof extra) > 0) {
            wc_close(fd);
            vi_msg("E: file too large (256 KiB max)", NULL, NULL);
            return -1;
        }
    }
    wc_close(fd);
    dlen = n;
    dpos = 0;
    return 0;
}

/* --- visual selection -------------------------------------------------- */

static void vi_vis_range(int *a, int *b)
{
    if (vismode == 2) {
        int l1 = vi_line_of_pos(vis_anchor);
        int l2 = vi_line_of_pos(dpos);
        if (l1 > l2) {
            int t = l1;
            l1 = l2;
            l2 = t;
        }
        int s = vi_line_start_n(l1);
        int e = vi_line_end(vi_line_start_n(l2));
        if (e < dlen)
            e++;
        *a = s;
        *b = e;
    } else {
        int x = vis_anchor, y = dpos;
        if (x > y) {
            int t = x;
            x = y;
            y = t;
        }
        int e = y + 1;
        if (e > dlen)
            e = dlen;
        *a = x;
        *b = e;
    }
}

static void vi_vis_delete(int to_insert)
{
    int r = vi_take_reg();
    int a, b;
    vi_vis_range(&a, &b);
    int linewise = vismode == 2;
    int n = b - a;
    if (linewise && n > 0 && doc[a + n - 1] == '\n')
        n--;
    vi_snapshot();
    vi_reg_store(r, doc + a, n, linewise);
    vi_delete_at(a, b);
    dpos = a;
    dirty = 1;
    vismode = 0;
    if (to_insert) {
        mode_ins = 1;
    } else {
        vi_clamp_cursor();
    }
}

static void vi_vis_yank(void)
{
    int r = vi_take_reg();
    int a, b;
    vi_vis_range(&a, &b);
    int linewise = vismode == 2;
    int n = b - a;
    if (linewise && n > 0 && doc[a + n - 1] == '\n')
        n--;
    vi_reg_store(r, doc + a, n, linewise);
    dpos = a;
    vismode = 0;
    vi_clamp_cursor();
    vi_msg("yanked", NULL, NULL);
}

static void vi_vis_paste(void)
{
    int r = vi_take_reg();
    reg_append = 0;
    struct vreg *v = &regs[r < 0 ? 0 : r];
    if (!v->valid) {
        vismode = 0;
        vi_msg("E: register is empty", NULL, NULL);
        return;
    }
    /* Replace the selection with the register contents. */
    int a, b;
    vi_vis_range(&a, &b);
    vi_snapshot();
    vi_delete_at(a, b);
    vi_insert_at(a, v->data, v->len);
    dpos = a;
    dirty = 1;
    vismode = 0;
    vi_clamp_cursor();
}

/* --- block visual mode (Ctrl-V) --------------------------------------- */

static void vi_block_bounds(void)
{
    int al = vi_line_of_pos(vis_anchor);
    int ac = vis_anchor - vi_line_start(vis_anchor);
    int cl = vi_line_of_pos(dpos);
    int cc = dpos - vi_line_start(dpos);
    if (al > cl) {
        int t = al;
        al = cl;
        cl = t;
    }
    if (ac > cc) {
        int t = ac;
        ac = cc;
        cc = t;
    }
    blk_l1 = al;
    blk_l2 = cl;
    blk_c1 = ac;
    blk_c2 = cc;
}

/* Copy the rectangle into out as text, one line per selected row. */
static int vi_block_extract(char *out, int cap)
{
    int on = 0;
    for (int li = blk_l1; li <= blk_l2; li++) {
        int ls = vi_line_start_n(li);
        int le = vi_line_end(ls);
        int len = le - ls;
        int a = blk_c1 > len ? len : blk_c1;
        int b = blk_c2 >= len ? len - 1 : blk_c2;
        for (int k = a; k <= b && k < len; k++) {
            if (on < cap - 1)
                out[on++] = doc[ls + k];
        }
        if (li < blk_l2 && on < cap - 1)
            out[on++] = '\n';
    }
    out[on] = '\0';
    return on;
}

static void vi_block_delete(int to_insert)
{
    int r = vi_take_reg();
    vi_block_bounds();
    char tmp[VI_REG_MAX];
    int tn = vi_block_extract(tmp, (int)sizeof tmp);
    vi_snapshot();
    vi_reg_store(r, tmp, tn, 0);
    for (int li = blk_l2; li >= blk_l1; li--) {
        int ls = vi_line_start_n(li);
        int le = vi_line_end(ls);
        int len = le - ls;
        int a = blk_c1 > len ? len : blk_c1;
        int b = blk_c2 + 1;
        if (b > len)
            b = len;
        if (a < b)
            vi_delete_at(ls + a, ls + b);
    }
    int ls = vi_line_start_n(blk_l1);
    int le = vi_line_end(ls);
    int off = blk_c1 > le - ls ? le - ls : blk_c1;
    dpos = ls + off;
    dirty = 1;
    vismode = 0;
    if (to_insert) {
        mode_ins = 1;
    } else {
        vi_clamp_cursor();
    }
}

static void vi_block_yank(void)
{
    int r = vi_take_reg();
    vi_block_bounds();
    char tmp[VI_REG_MAX];
    int tn = vi_block_extract(tmp, (int)sizeof tmp);
    vi_reg_store(r, tmp, tn, 0);
    int ls = vi_line_start_n(blk_l1);
    int le = vi_line_end(ls);
    dpos = ls + (blk_c1 > le - ls ? le - ls : blk_c1);
    vismode = 0;
    vi_clamp_cursor();
    vi_msg("yanked block", NULL, NULL);
}

/* Paste the register as a rectangle over the selected block: the block is
 * removed and each register line is inserted at the block's left column,
 * starting on the block's first row. Missing rows are created. */
static void vi_block_paste(void)
{
    int r = vi_take_reg();
    reg_append = 0;
    struct vreg *v = &regs[r < 0 ? 0 : r];
    if (!v->valid || v->len <= 0) {
        vismode = 0;
        vi_msg("E: register is empty", NULL, NULL);
        return;
    }
    vi_block_bounds();
    int l1 = blk_l1, l2 = blk_l2, c1 = blk_c1, c2 = blk_c2;
    char data[VI_REG_MAX];
    int rn = v->len;
    if (rn > (int)sizeof data)
        rn = (int)sizeof data;
    vi_copy(data, v->data, rn);
    vi_snapshot();
    for (int li = l2; li >= l1; li--) {
        int ls = vi_line_start_n(li);
        int le = vi_line_end(ls);
        int len = le - ls;
        int a = c1 > len ? len : c1;
        int b = c2 + 1;
        if (b > len)
            b = len;
        if (a < b)
            vi_delete_at(ls + a, ls + b);
    }
    int li = l1;
    int p = 0;
    while (p <= rn && li - l1 <= VI_REG_MAX) {
        int e = p;
        while (e < rn && data[e] != '\n')
            e++;
        int seg = e - p;
        if (li >= vi_line_count()) {
            if (dlen > 0 && doc[dlen - 1] != '\n')
                vi_insert_at(dlen, "\n", 1);
        }
        int ls = vi_line_start_n(li);
        int le = vi_line_end(ls);
        int len = le - ls;
        int at = c1 > len ? len : c1;
        if (seg > 0)
            vi_insert_at(ls + at, data + p, seg);
        li++;
        if (e >= rn)
            break;
        p = e + 1;
    }
    int ls = vi_line_start_n(l1);
    int le = vi_line_end(ls);
    dpos = ls + (c1 > le - ls ? le - ls : c1);
    dirty = 1;
    vismode = 0;
    vi_clamp_cursor();
}

/* I (append=0) inserts at the block's left column on every selected row;
 * A (append=1) inserts just after the block's right column. Typed text is
 * applied to all rows live and ESC ends the insert. */
static void vi_block_insert_begin(int append)
{
    vi_block_bounds();
    vi_snapshot();
    blk_ins_active = 1;
    blk_ins_l1 = blk_l1;
    blk_ins_l2 = blk_l2;
    blk_ins_col = append ? blk_c2 + 1 : blk_c1;
    blk_ins_n = 0;
    int ls = vi_line_start_n(blk_ins_l1);
    int le = vi_line_end(ls);
    dpos = ls + (blk_ins_col > le - ls ? le - ls : blk_ins_col);
    vismode = 0;
    mode_ins = 1;
}

/* --- editing commands -------------------------------------------------- */

static void vi_enter_insert(void)
{
    mode_ins = 1;
}

static void vi_open_line_below(void)
{
    int le = vi_line_end(dpos);
    vi_snapshot();
    if (le < dlen) {
        vi_insert_at(le, "\n", 1);
    } else {
        vi_insert_at(le, "\n\n", 2);
    }
    dpos = le + 1;
    dirty = 1;
    vi_enter_insert();
}

static void vi_open_line_above(void)
{
    int ls = vi_line_start(dpos);
    vi_snapshot();
    vi_insert_at(ls, "\n", 1);
    dpos = ls;
    dirty = 1;
    vi_enter_insert();
}

static void vi_delete_char(void)
{
    int le = vi_line_end(dpos);
    if (dpos >= le) {
        vi_reg_clear();
        return;
    }
    int n = vi_cp_len_at(dpos);
    if (dpos + n > le)
        n = le - dpos;
    int r = vi_take_reg();
    vi_snapshot();
    vi_reg_store(r, doc + dpos, n, 0);
    vi_delete_at(dpos, dpos + n);
    dirty = 1;
    int ls = vi_line_start(dpos);
    if (dpos < dlen && doc[dpos] == '\n' && dpos > ls)
        dpos = vi_prev_cp(dpos);
    vi_clamp_cursor();
}

static void vi_delete_before(void)
{
    int ls = vi_line_start(dpos);
    if (dpos <= ls) {
        vi_reg_clear();
        return;
    }
    int p = vi_prev_cp(dpos);
    if (p < ls)
        p = ls;
    int r = vi_take_reg();
    vi_snapshot();
    vi_reg_store(r, doc + p, dpos - p, 0);
    vi_delete_at(p, dpos);
    dpos = p;
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_delete_to_end(void)
{
    int le = vi_line_end(dpos);
    if (dpos >= le) {
        vi_reg_clear();
        return;
    }
    int r = vi_take_reg();
    vi_snapshot();
    vi_reg_store(r, doc + dpos, le - dpos, 0);
    vi_delete_at(dpos, le);
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_yank_line(int r)
{
    int ls = vi_line_start(dpos);
    int le = vi_line_end(ls);
    vi_reg_store(r, doc + ls, le - ls, 1);
    vi_msg("\"", NULL, "yanked line");
}

static void vi_delete_line(void)
{
    int r = vi_take_reg();
    int ls = vi_line_start(dpos);
    int le = vi_line_end(ls);
    vi_snapshot();
    vi_reg_store(r, doc + ls, le - ls, 1);
    int a = ls, b = le;
    if (b < dlen) {
        b++;                     /* the terminating newline */
    } else if (a > 0) {
        a--;                     /* last line: remove the newline before it */
    }
    vi_delete_at(a, b);
    dpos = a;
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_paste(int before)
{
    int r = vi_take_reg();
    reg_append = 0;
    struct vreg *v = &regs[r < 0 ? 0 : r];
    if (!v->valid || v->len <= 0) {
        vi_msg("E: register is empty", NULL, NULL);
        return;
    }
    vi_snapshot();
    if (v->line) {
        if (before) {
            int ls = vi_line_start(dpos);
            vi_insert_at(ls, v->data, v->len);
            vi_insert_at(ls + v->len, "\n", 1);
            dpos = ls;
        } else {
            int le = vi_line_end(dpos);
            if (le < dlen) {
                int at = le + 1;     /* after the line's newline */
                vi_insert_at(at, v->data, v->len);
                vi_insert_at(at + v->len, "\n", 1);
                dpos = at;
            } else {
                vi_insert_at(le, "\n", 1);
                vi_insert_at(le + 1, v->data, v->len);
                dpos = le + 1;
            }
        }
    } else {
        int at;
        if (before)
            at = dpos;
        else
            at = (dpos < dlen) ? dpos + 1 : dlen;
        vi_insert_at(at, v->data, v->len);
        dpos = at;
    }
    dirty = 1;
}

static void vi_replace_char(char ch)
{
    int le = vi_line_end(dpos);
    if (dpos >= le)
        return;
    vi_snapshot();
    doc[dpos] = ch;
    dirty = 1;
}

static void vi_undo(void)
{
    if (undo_count <= 0) {
        vi_msg("Already at oldest change", NULL, NULL);
        return;
    }
    vi_redo_push_raw();
    int slot = (undo_head - 1 + VI_UNDO_LEVELS) % VI_UNDO_LEVELS;
    undo_head = slot;
    undo_count--;
    int n = undo_len[slot];
    vi_copy(doc, undo_docs[slot], n);
    dlen = n;
    dpos = undo_pos[slot];
    dirty = 1;
    vismode = 0;
    vi_clamp_cursor();
    vi_msg("undo", NULL, NULL);
}

static void vi_redo(void)
{
    if (redo_count <= 0) {
        vi_msg("Already at newest change", NULL, NULL);
        return;
    }
    int slot = (redo_head - 1 + VI_UNDO_LEVELS) % VI_UNDO_LEVELS;
    redo_head = slot;
    redo_count--;
    vi_undo_push_raw();
    int n = redo_len[slot];
    vi_copy(doc, redo_docs[slot], n);
    dlen = n;
    dpos = redo_pos[slot];
    dirty = 1;
    vismode = 0;
    vi_clamp_cursor();
    vi_msg("redo", NULL, NULL);
}

/* --- search (basic regular expressions through uregex.h) -------------- */

static int vi_line_matches(int li, const char *pat, int from, int dir,
                           int *col, int *mlen)
{
    int ls = vi_line_start_n(li);
    int le = vi_line_end(ls);
    int len = le - ls;
    char lb[VI_SEARCH_LINE];
    if (len > VI_SEARCH_LINE - 1)
        len = VI_SEARCH_LINE - 1;
    for (int i = 0; i < len; i++)
        lb[i] = doc[ls + i];
    lb[len] = '\0';
    int ms = 0, me = 0;
    if (dir > 0) {
        if (from > len)
            from = len;
        if (!ur_bre_search(lb, pat, opt_ignorecase, from, &ms, &me))
            return 0;
    } else {
        int best = -1, beste = -1, st = 0;
        for (;;) {
            if (!ur_bre_search(lb, pat, opt_ignorecase, st, &ms, &me))
                break;
            if (ms < from) {
                best = ms;
                beste = me;
            } else {
                break;
            }
            if (me == ms) {
                if (ms >= len)
                    break;
                st = ms + 1;
            } else {
                st = me;
            }
            if (st > len)
                break;
        }
        if (best < 0)
            return 0;
        ms = best;
        me = beste;
    }
    *col = ms;
    *mlen = me - ms;
    return 1;
}

/* Search in direction dir (1 forward, -1 backward).  When save is 1 the
 * pattern becomes the last search (used by / and ?). */
static int vi_search(const char *pat, int dir, int save)
{
    if (pat == NULL || pat[0] == '\0')
        return -1;
    if (save) {
        int n = 0;
        while (pat[n] != '\0' && n < (int)sizeof last_search - 1) {
            last_search[n] = pat[n];
            n++;
        }
        last_search[n] = '\0';
        search_valid = 1;
        search_dir = dir;
    }
    int lines = vi_line_count();
    int cur = vi_cursor_line();
    int ls = vi_line_start(dpos);
    int col = dpos - ls;
    for (int k = 0; k < lines; k++) {
        int li;
        if (dir > 0)
            li = (cur + k) % lines;
        else
            li = ((cur - k) % lines + lines) % lines;
        int from;
        if (k == 0)
            from = dir > 0 ? col + 1 : col;
        else
            from = dir > 0 ? 0 : 1000000;
        int mc = 0, ml = 0;
        if (vi_line_matches(li, last_search, from, dir, &mc, &ml)) {
            int ns = vi_line_start_n(li);
            int ne = vi_line_end(ns);
            int p = ns + mc;
            if (p >= ne && ne > ns)
                p = ne - 1;
            if (p < ns)
                p = ns;
            dpos = p;
            vi_clamp_cursor();
            return 0;
        }
    }
    vi_msg("E486: Pattern not found: ", last_search, NULL);
    return -1;
}

/* --- :s substitution --------------------------------------------------- */

static int vi_parse_subst(const char *c, int *all, char *pat, int pcap,
                          char *rep, int rcap, int *global)
{
    *all = 0;
    *global = 0;
    if (*c == '%') {
        *all = 1;
        c++;
    }
    if (*c != 's')
        return 0;
    c++;
    if (*c == '\0')
        return 0;
    char d = *c++;
    int pn = 0, rn = 0;
    while (*c != '\0' && *c != d) {
        if (*c == '\\' && c[1] != '\0') {
            if (c[1] == d) {
                if (pn < pcap - 1)
                    pat[pn++] = d;
                c += 2;
                continue;
            }
            if (pn < pcap - 2) {
                pat[pn++] = '\\';
                pat[pn++] = c[1];
            }
            c += 2;
            continue;
        }
        if (pn < pcap - 1)
            pat[pn++] = *c;
        c++;
    }
    pat[pn] = '\0';
    if (*c == d)
        c++;
    while (*c != '\0' && *c != d) {
        if (*c == '\\' && c[1] != '\0') {
            if (c[1] == d) {
                if (rn < rcap - 1)
                    rep[rn++] = d;
                c += 2;
                continue;
            }
            if (rn < rcap - 2) {
                rep[rn++] = '\\';
                rep[rn++] = c[1];
            }
            c += 2;
            continue;
        }
        if (rn < rcap - 1)
            rep[rn++] = *c;
        c++;
    }
    rep[rn] = '\0';
    if (*c == d)
        c++;
    while (*c != '\0') {
        if (*c == 'g')
            *global = 1;
        else if (*c != ' ')
            return 0;
        c++;
    }
    if (pn == 0)
        return 0;
    return 1;
}

static void vi_sub_expand(char *out, int cap, int *on, const char *rep,
                          const char *line, int ms, int me, int caps[10][2])
{
    for (int i = 0; rep[i] != '\0'; i++) {
        char rc = rep[i];
        if (rc == '&') {
            for (int k = ms; k < me && *on < cap - 1; k++)
                out[(*on)++] = line[k];
        } else if (rc == '\\' && rep[i + 1] != '\0') {
            char nx = rep[++i];
            if (nx >= '1' && nx <= '9') {
                int g = nx - '0';
                if (caps[g][0] >= 0) {
                    for (int k = caps[g][0];
                         k < caps[g][1] && *on < cap - 1; k++)
                        out[(*on)++] = line[k];
                }
            } else {
                if (*on < cap - 1)
                    out[(*on)++] = nx;
            }
        } else {
            if (*on < cap - 1)
                out[(*on)++] = rc;
        }
    }
}

/* Substitute on one line into out; returns match count, 0 for no match,
 * -1 when the line is too long. */
static int vi_sub_line(int li, const char *pat, const char *rep, int global,
                       char *out, int *outn)
{
    int ls = vi_line_start_n(li);
    int le = vi_line_end(ls);
    int len = le - ls;
    if (len > VI_SEARCH_LINE - 1)
        return -1;
    char line[VI_SEARCH_LINE];
    for (int i = 0; i < len; i++)
        line[i] = doc[ls + i];
    line[len] = '\0';
    int on = 0, pos = 0, count = 0;
    for (;;) {
        int ms = 0, me = 0;
        int caps[10][2];
        if (!ur_bre_search_cap(line, pat, opt_ignorecase, pos, &ms, &me, caps))
            break;
        if (ms < pos)
            break;
        for (int k = pos; k < ms && on < VI_SUB_OUT - 1; k++)
            out[on++] = line[k];
        vi_sub_expand(out, VI_SUB_OUT, &on, rep, line, ms, me, caps);
        count++;
        if (!global) {
            pos = me;
            break;
        }
        if (me == ms) {
            if (ms >= len) {
                pos = len;
                break;
            }
            if (on < VI_SUB_OUT - 1)
                out[on++] = line[ms];
            pos = ms + 1;
        } else {
            pos = me;
        }
    }
    if (count == 0)
        return 0;
    for (int k = pos; k < len && on < VI_SUB_OUT - 1; k++)
        out[on++] = line[k];
    out[on] = '\0';
    *outn = on;
    return count;
}

static int vi_do_subst(int all, const char *pat, const char *rep, int global)
{
    static char out[VI_SUB_OUT];
    int lines = vi_line_count();
    int first = all ? 0 : vi_cursor_line();
    int last = all ? lines - 1 : first;
    int start_line = vi_cursor_line();
    int total = 0, snapped = 0;
    for (int li = first; li <= last; li++) {
        int on = 0;
        int r = vi_sub_line(li, pat, rep, global, out, &on);
        if (r < 0) {
            vi_msg("E: line too long for :s", NULL, NULL);
            return -1;
        }
        if (r == 0)
            continue;
        if (!snapped) {
            vi_snapshot();
            snapped = 1;
        }
        int ls = vi_line_start_n(li);
        int le = vi_line_end(ls);
        vi_delete_at(ls, le);
        vi_insert_at(ls, out, on);
        total += r;
        dirty = 1;
    }
    if (total == 0) {
        vi_msg("E486: Pattern not found: ", pat, NULL);
        return 0;
    }
    dpos = vi_line_start_n(start_line);
    vi_clamp_cursor();
    vi_msg_num(total, " substitutions");
    return total;
}

/* --- colon commands --------------------------------------------------- */

static int vi_starts(const char *s, const char *pre)
{
    while (*pre != '\0') {
        if (*s != *pre)
            return 0;
        s++;
        pre++;
    }
    return 1;
}

/* :e[!] [file] — reload or switch files. */
static void vi_edit_cmd(const char *c)
{
    int bang = 0;
    const char *arg = c + 1;
    if (*arg == '!') {
        bang = 1;
        arg++;
    }
    if (*arg != '\0' && *arg != ' ') {
        vi_msg("E: unknown command", NULL, NULL);
        return;
    }
    while (*arg == ' ')
        arg++;
    if (!bang && dirty) {
        vi_msg("E37: No write since last change (add ! to override)",
               NULL, NULL);
        return;
    }
    if (*arg == '\0') {
        if (vpath[0] == '\0') {
            vi_msg("E32: No file name", NULL, NULL);
            return;
        }
        if (vi_load(vpath) != 0)
            return;
    } else {
        const char *old = vpath;
        char target[UT_PATH_MAX];
        int n = 0;
        while (arg[n] != '\0' && arg[n] != ' ' && n < UT_PATH_MAX - 1) {
            target[n] = arg[n];
            n++;
        }
        target[n] = '\0';
        (void)old;
        if (vi_load(target) != 0)
            return;
        vi_copy_path(target);
    }
    dirty = 0;
    vismode = 0;
    mode_ins = 0;
    top_line = 0;
    left_col = 0;
    vi_undo_clear();
    vi_msg("\"", ut_base(vpath), "\" loaded");
}

static void vi_set_cmd(const char *arg)
{
    while (*arg == ' ' || *arg == '\t')
        arg++;
    if (*arg == '\0') {
        if (opt_number && opt_ignorecase)
            vi_msg("number ignorecase", NULL, NULL);
        else if (opt_number)
            vi_msg("number", NULL, NULL);
        else if (opt_ignorecase)
            vi_msg("ignorecase", NULL, NULL);
        else
            vi_msg("no options", NULL, NULL);
        return;
    }
    char tok[32];
    while (*arg != '\0') {
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0')
            break;
        int n = 0;
        while (*arg != '\0' && *arg != ' ' && *arg != '\t' && n < 31)
            tok[n++] = *arg++;
        tok[n] = '\0';
        if (wc_streq(tok, "number") || wc_streq(tok, "nu")) {
            opt_number = 1;
        } else if (wc_streq(tok, "nonumber") || wc_streq(tok, "nonu")) {
            opt_number = 0;
        } else if (wc_streq(tok, "ignorecase") || wc_streq(tok, "ic")) {
            opt_ignorecase = 1;
        } else if (wc_streq(tok, "noignorecase") || wc_streq(tok, "noic")) {
            opt_ignorecase = 0;
        } else {
            vi_msg("E518: Unknown option: ", tok, NULL);
            return;
        }
    }
    vi_msg("set", NULL, NULL);
}

static void vi_run_colon(const char *input)
{
    const char *c = input;
    while (*c == ' ')
        c++;
    if (*c == '\0') {
        vi_msg("E: empty command", NULL, NULL);
        return;
    }
    if (vi_starts(c, "set") && (c[3] == '\0' || c[3] == ' ' || c[3] == '\t')) {
        vi_set_cmd(c + 3);
        return;
    }
    int is_sub = 0;
    if (c[0] == '%' && c[1] == 's')
        is_sub = 1;
    else if (c[0] == 's' && c[1] != '\0' && c[1] != ' ' &&
             !(c[1] >= 'a' && c[1] <= 'z') &&
             !(c[1] >= 'A' && c[1] <= 'Z'))
        is_sub = 1;
    if (is_sub) {
        char pat[256], rep[256];
        int all = 0, global = 0;
        if (!vi_parse_subst(c, &all, pat, sizeof pat, rep, sizeof rep,
                            &global)) {
            vi_msg("E: bad substitute", NULL, NULL);
            return;
        }
        (void)vi_do_subst(all, pat, rep, global);
        return;
    }
    if (c[0] >= '0' && c[0] <= '9') {
        int v = 0;
        for (int i = 0; c[i] >= '0' && c[i] <= '9'; i++)
            if (v < 1000000)
                v = v * 10 + (c[i] - '0');
        int lines = vi_line_count();
        if (v < 1)
            v = 1;
        if (v > lines)
            v = lines;
        dpos = vi_line_start_n(v - 1);
        return;
    }
    if (vi_starts(c, "q!")) {
        wc_exit(0);
    }
    if (vi_starts(c, "q") && c[1] == '\0') {
        if (dirty) {
            vi_msg("E37: No write since last change (add ! to override)",
                   NULL, NULL);
            return;
        }
        wc_exit(0);
    }
    if ((vi_starts(c, "wq!") && c[3] == '\0') ||
        (vi_starts(c, "wq") && c[2] == '\0') ||
        (vi_starts(c, "x") && c[1] == '\0')) {
        if ((c[0] == 'x' && !dirty) || vi_save(NULL) == 0)
            wc_exit(0);
        return;
    }
    if (c[0] == 'e' && (c[1] == '\0' || c[1] == '!' || c[1] == ' ')) {
        vi_edit_cmd(c);
        return;
    }
    if (vi_starts(c, "w")) {
        const char *arg = c + 1;
        int bang = 0;
        if (*arg == '!') {
            bang = 1;
            arg++;
        }
        (void)bang;
        if (*arg == '\0' || *arg == ' ') {
            while (*arg == ' ')
                arg++;
            if (vi_save(arg) == 0)
                return;
        } else {
            vi_msg("E: unknown command", NULL, NULL);
        }
        return;
    }
    vi_msg("E: unknown command", NULL, NULL);
}

/* --- rendering -------------------------------------------------------- */

static int vi_display_col(int ls, int pos)
{
    int col = 0;
    for (int i = ls; i < pos && i < dlen && doc[i] != '\n'; i++) {
        unsigned char c = (unsigned char)doc[i];
        if (c == '\t')
            col += 8 - (col % 8);
        else if (c != '\r' && (c & 0xC0) != 0x80)
            col++;
    }
    return col;
}

static void vo_color(char digit)
{
    vo_putc((char)VI_COLOR_ESC);
    vo_putc(digit);
}

static void vi_render_line(int li, int cursor_line, int sel_a, int sel_b,
                           int width)
{
    int ls = vi_line_start_n(li);
    int le = vi_line_end(ls);
    int cursor_on = (li == cursor_line);
    int at_end = cursor_on && dpos >= le;
    int ccol = cursor_on ? vi_display_col(ls, dpos) : -1;
    int col = 0;
    int outn = 0;
    for (int i = ls; i < le;) {
        unsigned char c = (unsigned char)doc[i];
        int cells = 1;
        int bytes = 1;
        char ch;
        if (c == '\t') {
            cells = 8 - (col % 8);
            ch = ' ';
        } else if (c == '\r') {
            i++;
            continue;
        } else if (c >= 0x80) {
            bytes = vi_cp_len_at(i);
            if (i + bytes > le)
                bytes = 1;
            ch = (char)c;
        } else {
            ch = (c < 32 || c == 127) ? '?' : (char)c;
        }
        int selected;
        if (vismode == 3) {
            selected = !plain && li >= blk_l1 && li <= blk_l2 &&
                       (i - ls) >= blk_c1 && (i - ls) <= blk_c2;
        } else {
            selected = (vismode != 0 && i >= sel_a && i < sel_b && !plain);
        }
        for (int k = 0; k < cells; k++) {
            int cc = col + k;
            if (cc >= left_col && outn < width) {
                int is_cursor = !plain && cursor_on && !at_end && cc == ccol;
                if (is_cursor)
                    vo_color('4');
                else if (selected)
                    vo_color('2');
                if (cells == 1 && bytes > 1) {
                    for (int b = 0; b < bytes; b++)
                        vo_putc(doc[i + b]);
                } else {
                    vo_putc(ch);
                }
                if (is_cursor || selected)
                    vo_color('0');
                outn++;
            }
        }
        col += cells;
        i += bytes;
    }
    if (cursor_on && at_end && ccol >= left_col && ccol < left_col + width) {
        while (outn < ccol - left_col && outn < width) {
            vo_putc(' ');
            outn++;
        }
        if (outn == ccol - left_col && outn < width) {
            if (!plain)
                vo_color('4');
            vo_putc(' ');
            if (!plain)
                vo_color('0');
        }
    }
}

static int st_add(char *line, int n, int w, char c)
{
    if (n < w && n < VI_STATUS_MAX - 1) {
        line[n] = c;
        return n + 1;
    }
    return n;
}

static int st_str(char *line, int n, int w, const char *s)
{
    for (int i = 0; s[i] != '\0'; i++)
        n = st_add(line, n, w, s[i]);
    return n;
}

static int st_num(char *line, int n, int w, int v)
{
    char nb[16];
    int nn = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (v < 0)
        n = st_add(line, n, w, '-');
    if (u == 0)
        nb[nn++] = '0';
    while (u > 0 && nn < 15) {
        nb[nn++] = (char)('0' + u % 10);
        u /= 10;
    }
    while (nn > 0)
        n = st_add(line, n, w, nb[--nn]);
    return n;
}

static void vi_render(void)
{
    int lines = vi_line_count();
    if (!mode_ins)
        vi_clamp_cursor();
    int cur = vi_cursor_line();
    if (cur < top_line)
        top_line = cur;
    if (cur >= top_line + body_rows)
        top_line = cur - body_rows + 1;
    if (top_line < 0)
        top_line = 0;

    int prefix = opt_number ? 6 : 0;
    int width = vcols - prefix;
    if (width < 8)
        width = 8;
    int ls = vi_line_start(dpos);
    int ccol = vi_display_col(ls, dpos);
    if (ccol < left_col)
        left_col = ccol;
    if (ccol >= left_col + width)
        left_col = ccol - width + 1;
    if (left_col < 0)
        left_col = 0;

    int sel_a = -1, sel_b = -1;
    if (vismode == 3)
        vi_block_bounds();
    else if (vismode != 0)
        vi_vis_range(&sel_a, &sel_b);

    vo_reset();
    vo_putc('\f');
    for (int r = 0; r < body_rows; r++) {
        int li = top_line + r;
        if (li < lines) {
            if (opt_number) {
                char nb[8];
                int nn = 0, v = li + 1;
                while (v > 0 && nn < 5) {
                    nb[nn++] = (char)('0' + v % 10);
                    v /= 10;
                }
                for (int pad = 5 - nn; pad > 0; pad--)
                    vo_putc(' ');
                while (nn > 0)
                    vo_putc(nb[--nn]);
                vo_putc(' ');
            }
            vi_render_line(li, cur, sel_a, sel_b, width);
        } else {
            if (opt_number)
                vo_puts("      ");
            vo_putc('~');
        }
        vo_putc('\n');
    }

    char status[VI_STATUS_MAX];
    int n = 0;
    if (vpath[0] != '\0')
        n = st_str(status, n, vcols, ut_base(vpath));
    else
        n = st_str(status, n, vcols, "[No Name]");
    if (dirty)
        n = st_str(status, n, vcols, " [+]");
    n = st_str(status, n, vcols, "  line ");
    n = st_num(status, n, vcols, cur + 1);
    n = st_add(status, n, vcols, '/');
    n = st_num(status, n, vcols, lines);
    n = st_str(status, n, vcols, " col ");
    n = st_num(status, n, vcols, dpos - ls + 1);
    if (mode_ins)
        n = st_str(status, n, vcols, "  INSERT");
    else if (vismode == 1)
        n = st_str(status, n, vcols, "  VISUAL");
    else if (vismode == 2)
        n = st_str(status, n, vcols, "  VISUAL LINE");
    else if (vismode == 3)
        n = st_str(status, n, vcols, "  VISUAL BLOCK");
    for (int i = 0; i < n; i++)
        vo_putc(status[i]);
    vo_putc('\n');

    if (cmd_active) {
        vo_putc(cmd_active == 1 ? ':' : (cmd_active == 2 ? '/' : '?'));
        vo_puts(cmdline);
    } else if (msg[0] != '\0') {
        vo_puts(msg);
    } else if (mode_ins) {
        vo_puts("-- INSERT --");
    } else if (vismode == 1) {
        vo_puts("-- VISUAL --");
    } else if (vismode == 2) {
        vo_puts("-- VISUAL LINE --");
    } else if (vismode == 3) {
        vo_puts("-- VISUAL BLOCK --");
    }
    vo_flush();
}

/* --- key handling ----------------------------------------------------- */

static void vi_visual_key(int c)
{
    if (pending_cmd == 'g') {
        pending_cmd = 0;
        if (c == 'g') {
            dpos = 0;
            vi_clamp_cursor();
        }
        return;
    }
    if (c == TUI_ESC || c == 3 || c == 'v' || c == 'V' || c == 22) {
        vismode = 0;
        return;
    }
    if (c == 'o') {
        int t = vis_anchor;
        vis_anchor = dpos;
        dpos = t;
        return;
    }
    if (vi_motion(c)) {
        vi_clamp_cursor();
        return;
    }
    if (c == 'g') {
        pending_cmd = 'g';
        return;
    }
    if (vismode == 3) {
        if (c == 'd' || c == 'x')
            vi_block_delete(0);
        else if (c == 'y')
            vi_block_yank();
        else if (c == 'c')
            vi_block_delete(1);
        else if (c == 'p' || c == 'P')
            vi_block_paste();
        else if (c == 'I')
            vi_block_insert_begin(0);
        else if (c == 'A')
            vi_block_insert_begin(1);
        return;
    }
    if (c == 'd' || c == 'x')
        vi_vis_delete(0);
    else if (c == 'y')
        vi_vis_yank();
    else if (c == 'c')
        vi_vis_delete(1);
    else if (c == 'p')
        vi_vis_paste();
}

static void vi_cmd_key(int c)
{
    if (pending_quote) {
        pending_quote = 0;
        reg_append = 0;
        if (c == '"') {
            reg_sel = 0;
        } else if (c >= 'a' && c <= 'z') {
            reg_sel = c - 'a' + 1;
        } else if (c >= 'A' && c <= 'Z') {
            reg_sel = c - 'A' + 1;
            reg_append = 1;
        } else if (c == '_') {
            reg_sel = -1;
        } else {
            reg_sel = 0;
        }
        return;
    }
    if (pending_cmd != 0) {
        char p = pending_cmd;
        pending_cmd = 0;
        if (p == 'd') {
            if (c == 'd')
                vi_delete_line();
            else
                vi_reg_clear();
            return;
        }
        if (p == 'y') {
            if (c == 'y') {
                int r = vi_take_reg();
                vi_yank_line(r);
            } else {
                vi_reg_clear();
            }
            return;
        }
        if (p == 'g') {
            if (c == 'g')
                dpos = 0;
            vi_reg_clear();
            return;
        }
        if (p == 'r') {
            if (c >= 32 && c < 127)
                vi_replace_char((char)c);
            vi_reg_clear();
            return;
        }
        if (p == 'q') {
            if (c >= 'a' && c <= 'z') {
                int r = c - 'a' + 1;
                macro_rec = r;
                macro_last = r;
                regs[r].len = 0;
                regs[r].line = 0;
                regs[r].valid = 1;
                char rb[2];
                rb[0] = (char)c;
                rb[1] = '\0';
                vi_msg("recording @", rb, NULL);
            } else {
                vi_msg("E: invalid register", NULL, NULL);
            }
            vi_reg_clear();
            return;
        }
        if (p == '@') {
            int r = 0;
            if (c == '@') {
                r = macro_last;
            } else if (c >= 'a' && c <= 'z') {
                r = c - 'a' + 1;
                macro_last = r;
            }
            if (r <= 0 || !regs[r].valid || regs[r].len <= 0) {
                vi_msg("E: macro is empty", NULL, NULL);
            } else if (macro_depth >= VI_MACRO_DEPTH) {
                vi_msg("E: macro nesting too deep", NULL, NULL);
            } else {
                struct macro_frame *f = &macro_frames[macro_depth];
                int n = regs[r].len;
                if (n > VI_REG_MAX)
                    n = VI_REG_MAX;
                for (int i = 0; i < n; i++)
                    f->buf[i] = (unsigned char)regs[r].data[i];
                f->len = n;
                f->pos = 0;
                macro_depth++;
            }
            vi_reg_clear();
            return;
        }
        vi_reg_clear();
        return;
    }

    if (vi_motion(c)) {
        vi_clamp_cursor();
        vi_reg_clear();
        return;
    }

    switch (c) {
    case 22:                     /* Ctrl-V: block visual mode */
        if (vismode == 3) {
            vismode = 0;
        } else {
            vismode = 3;
            vis_anchor = dpos;
        }
        vi_reg_clear();
        break;
    case 'V':
        if (vismode == 2) {
            vismode = 0;
        } else {
            vismode = 2;
            vis_anchor = vi_line_start(dpos);
        }
        vi_reg_clear();
        break;
    case 'v':
        if (vismode == 1) {
            vismode = 0;
        } else {
            vismode = 1;
            vis_anchor = dpos;
        }
        vi_reg_clear();
        break;
    case 'g':
        pending_cmd = 'g';
        break;
    case 'i':
        vi_reg_clear();
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'a': {
        int le = vi_line_end(dpos);
        if (dpos < le)
            dpos++;
        vi_reg_clear();
        vi_snapshot();
        vi_enter_insert();
        break;
    }
    case 'I':
        dpos = vi_line_start(dpos);
        vi_reg_clear();
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'A':
        dpos = vi_line_end(dpos);
        vi_reg_clear();
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'o':
        vi_reg_clear();
        vi_open_line_below();
        break;
    case 'O':
        vi_reg_clear();
        vi_open_line_above();
        break;
    case 'x':
        vi_delete_char();
        break;
    case 'X':
        vi_delete_before();
        break;
    case 'D':
        vi_delete_to_end();
        break;
    case 'C': {
        int le = vi_line_end(dpos);
        int r = vi_take_reg();
        if (dpos < le) {
            vi_snapshot();
            vi_reg_store(r, doc + dpos, le - dpos, 0);
            vi_delete_at(dpos, le);
            dirty = 1;
        } else {
            vi_reg_clear();
        }
        vi_enter_insert();
        break;
    }
    case 'd':
        pending_cmd = 'd';
        break;
    case 'y':
        pending_cmd = 'y';
        break;
    case 'r':
        pending_cmd = 'r';
        break;
    case 'p':
        vi_paste(0);
        break;
    case 'P':
        vi_paste(1);
        break;
    case 'u':
        vi_reg_clear();
        vi_undo();
        break;
    case 18:                     /* Ctrl-R: redo */
        vi_reg_clear();
        vi_redo();
        break;
    case 'q':
        vi_reg_clear();
        pending_cmd = 'q';
        break;
    case '@':
        vi_reg_clear();
        pending_cmd = '@';
        break;
    case 'n':
        vi_reg_clear();
        if (!search_valid) {
            vi_msg("No previous search", NULL, NULL);
        } else {
            (void)vi_search(last_search, search_dir, 0);
        }
        break;
    case 'N':
        vi_reg_clear();
        if (!search_valid) {
            vi_msg("No previous search", NULL, NULL);
        } else {
            vi_search(last_search, -search_dir, 0);
        }
        break;
    case '"':
        pending_quote = 1;
        break;
    case ':':
        vi_reg_clear();
        cmd_active = 1;
        cmdline[0] = '\0';
        break;
    case '/':
        vi_reg_clear();
        cmd_active = 2;
        cmdline[0] = '\0';
        break;
    case '?':
        vi_reg_clear();
        cmd_active = 3;
        cmdline[0] = '\0';
        break;
    case TUI_ESC:
    case 3:
        pending_cmd = 0;
        vismode = 0;
        vi_reg_clear();
        break;
    case 12:                     /* Ctrl+L: redraw */
        vi_reg_clear();
        break;
    default:
        vi_reg_clear();
        break;
    }
}

static void vi_insert_key(int c)
{
    if (blk_ins_active) {
        if (c == TUI_ESC || c == 3) {
            blk_ins_active = 0;
            mode_ins = 0;
            vi_clamp_cursor();
            return;
        }
        if (c == TUI_BS || c == 8) {
            if (blk_ins_n > 0) {
                for (int li = blk_ins_l2; li >= blk_ins_l1; li--) {
                    int ls = vi_line_start_n(li);
                    int le = vi_line_end(ls);
                    int at = blk_ins_col + blk_ins_n - 1;
                    if (at >= le - ls)
                        at = le - ls - 1;
                    if (at >= 0)
                        vi_delete_at(ls + at, ls + at + 1);
                }
                blk_ins_n--;
                dirty = 1;
                int ls = vi_line_start_n(blk_ins_l1);
                int le = vi_line_end(ls);
                int at = blk_ins_col + blk_ins_n;
                if (at > le - ls)
                    at = le - ls;
                dpos = ls + at;
            }
            return;
        }
        if (c == '\n' || c == '\r')
            return;              /* block insert is one line of text per row */
        if (c == '\t' || (c >= 32 && c < 127) || c >= 128) {
            char ch = (char)c;
            for (int li = blk_ins_l1; li <= blk_ins_l2; li++) {
                int ls = vi_line_start_n(li);
                int le = vi_line_end(ls);
                int at = blk_ins_col + blk_ins_n;
                if (at > le - ls)
                    at = le - ls;
                vi_insert_at(ls + at, &ch, 1);
            }
            blk_ins_n++;
            dirty = 1;
            int ls = vi_line_start_n(blk_ins_l1);
            int le = vi_line_end(ls);
            int at = blk_ins_col + blk_ins_n;
            if (at > le - ls)
                at = le - ls;
            dpos = ls + at;
        }
        return;
    }
    if (c == TUI_ESC || c == 3) {
        mode_ins = 0;
        int ls = vi_line_start(dpos);
        if (dpos > ls) {
            int p = vi_prev_cp(dpos);
            dpos = p < ls ? ls : p;
        }
        vi_clamp_cursor();
        return;
    }
    if (c == '\n' || c == '\r') {
        char nl = '\n';
        vi_insert_at(dpos, &nl, 1);
        dpos++;
        dirty = 1;
        return;
    }
    if (c == TUI_BS || c == 8) {
        if (dpos > 0) {
            int p = vi_prev_cp(dpos);
            vi_delete_at(p, dpos);
            dpos = p;
            dirty = 1;
        }
        return;
    }
    if (c == TUI_DEL) {
        if (dpos < dlen && doc[dpos] != '\n') {
            int n = vi_cp_len_at(dpos);
            vi_delete_at(dpos, dpos + n);
            dirty = 1;
        }
        return;
    }
    if (c == TUI_LEFT) {
        if (dpos > 0)
            dpos = vi_prev_cp(dpos);
        return;
    }
    if (c == TUI_RIGHT) {
        if (dpos < dlen)
            dpos = vi_next_cp(dpos);
        return;
    }
    if (c == TUI_UP) {
        vi_move_vertical(-1);
        return;
    }
    if (c == TUI_DOWN) {
        vi_move_vertical(1);
        return;
    }
    if (c == TUI_HOME) {
        dpos = vi_line_start(dpos);
        return;
    }
    if (c == TUI_END) {
        dpos = vi_line_end(dpos);
        return;
    }
    if (c == '\t' || (c >= 32 && c < 127) || c >= 128) {
        char ch = (char)c;
        vi_insert_at(dpos, &ch, 1);
        dpos++;
        dirty = 1;
    }
}

static void vi_prompt_key(int c)
{
    if (c == '\n' || c == '\r') {
        int mode = cmd_active;
        cmd_active = 0;
        if (mode == 1)
            vi_run_colon(cmdline);
        else
            (void)vi_search(cmdline, mode == 2 ? 1 : -1, 1);
        cmdline[0] = '\0';
        return;
    }
    if (c == TUI_ESC || c == 3) {
        cmd_active = 0;
        cmdline[0] = '\0';
        return;
    }
    if (c == TUI_BS || c == 8) {
        int n = 0;
        while (cmdline[n] != '\0')
            n++;
        if (n > 0)
            cmdline[n - 1] = '\0';
        return;
    }
    if (c >= 32 && c < 127) {
        int n = 0;
        while (cmdline[n] != '\0')
            n++;
        if (n < (int)sizeof cmdline - 1) {
            cmdline[n] = (char)c;
            cmdline[n + 1] = '\0';
        }
    }
}

void _start(int argc, char **argv)
{
    static const char plain_name[] = "TUI_PLAIN";
    char pbuf[8];
    plain = wc_getenv(plain_name, pbuf, sizeof pbuf) == 0 && pbuf[0] != '\0';
    vcols = tui_env_int("COLUMNS", 62, 16, 240);
    vrows = tui_env_int("LINES", 17, 3, 80);
    body_rows = vrows - 2;
    if (body_rows < 1)
        body_rows = 1;

    const char *file = NULL;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "--")) {
            if (i + 1 < argc)
                file = argv[i + 1];
            break;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0')
            continue;
        file = argv[i];
        break;
    }
    dlen = 0;
    dpos = 0;
    dirty = 0;
    vismode = 0;
    reg_sel = 0;
    reg_append = 0;
    pending_quote = 0;
    pending_cmd = 0;
    macro_rec = 0;
    macro_last = 0;
    macro_depth = 0;
    blk_ins_active = 0;
    blk_ins_n = 0;
    opt_number = 0;
    opt_ignorecase = 0;
    vi_undo_clear();
    if (file != NULL) {
        vi_copy_path(file);
        if (vi_load(file) != 0) {
            ut_err("vi: ");
            ut_err(msg);
            ut_err("\n");
            wc_exit(1);
        }
    }

    for (;;) {
        vi_render();
        int c = 0;
        int from_macro = macro_depth > 0;
        if (from_macro) {
            for (;;) {
                struct macro_frame *f = &macro_frames[macro_depth - 1];
                if (f->pos >= f->len) {
                    macro_depth--;
                    if (macro_depth == 0) {
                        from_macro = 0;
                        break;
                    }
                    continue;
                }
                unsigned b = f->buf[f->pos++];
                if (b == 0) {
                    if (f->pos + 2 > f->len) {
                        macro_depth--;
                        if (macro_depth == 0) {
                            from_macro = 0;
                            break;
                        }
                        continue;
                    }
                    int hi = f->buf[f->pos++];
                    int lo = f->buf[f->pos++];
                    c = (hi << 8) | lo;
                } else {
                    c = (int)b;
                }
                break;
            }
        }
        if (!from_macro)
            c = tui_getc();
        if (c < 0)
            break;
        msg[0] = '\0';
        if (macro_rec != 0 && !from_macro) {
            if (cmd_active == 0 && mode_ins == 0 && vismode == 0 &&
                pending_cmd == 0 && pending_quote == 0 && c == 'q') {
                macro_rec = 0;
                vi_msg("macro recorded", NULL, NULL);
                continue;
            }
            struct vreg *mr = &regs[macro_rec];
            int need = (c >= 0 && c < 256) ? 1 : 3;
            if (mr->len <= VI_REG_MAX - 1 - need) {
                if (need == 1) {
                    mr->data[mr->len++] = (char)c;
                } else {
                    mr->data[mr->len++] = 0;
                    mr->data[mr->len++] = (char)((c >> 8) & 0xff);
                    mr->data[mr->len++] = (char)(c & 0xff);
                }
            } else {
                macro_rec = 0;
                vi_msg("E: macro full", NULL, NULL);
            }
        }
        if (cmd_active)
            vi_prompt_key(c);
        else if (mode_ins)
            vi_insert_key(c);
        else if (vismode != 0)
            vi_visual_key(c);
        else
            vi_cmd_key(c);
    }
    wc_exit(0);
}
