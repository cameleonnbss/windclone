/* WindClone — command line: line editor, built-ins, and program launcher.
 *
 * Everything here runs from the idle loop, never from an IRQ: the keyboard
 * driver only queues bytes (see keyboard.c), so a `cat` that walks the initrd
 * or a program that enters ring 3 cannot deadlock an interrupt.
 *
 * The scrollback is a fixed grid of characters, not a framebuffer: the
 * window can be repainted (dragged, overlapped) as often as it likes and
 * the text is still there. That is the same reason a real terminal keeps
 * cells and not pixels.
 *
 * Most commands are no longer here. `ls`, `cat`, `echo`, `hello` are ELF
 * programs in /bin, launched with their arguments and given this grid as
 * their stdout — which is the whole reason the sink below exists: a program
 * that can only talk to the serial port is a program nobody can use.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "socket.h"
#include "module.h"
#include "mount.h"
#include "driver.h"
#include "mm.h"
#include "shell.h"
#include "win32.h"
#include "explorer.h"
#include "settings.h"
#include "gfx.h"
#include "i18n.h"
#include "kmalloc.h"
#include "usermode.h"
#include "proc.h"
#include "perf.h"
#include "heapbench.h"
#include "pmm.h"
#include "vfs.h"
#include "tmpfs.h"
#include "keyboard.h"
#include "serial.h"
#include "syscall.h"
#include "string.h"
#include "timer.h"
#include "version.h"
#include "sysinfo.h"
#include "fat.h"
#include "fat16.h"
#include "ata.h"
#include "disk.h"
#include "power.h"
#include "desktop.h"
#include "net.h"
#include "icmp6.h"
#include "http.h"
#include "tls.h"
#include "wcabi.h"
#include "audio.h"
#include "dns.h"
#include "rtc.h"
#include "pe.h"
#include "log.h"

#define SHELL_ROWS 17
#define SHELL_COLS 62
#define SHELL_ROWS_MAX 32   /* live grid capacity; a taller window shows more rows */
#define SURF_PENDING_MAX 4096 /* editable output line kept across wraps */
#define TERM_HIST_MAX  400  /* scrollback rows kept per terminal tab (issue #84)  */
#define SHELL_CWD_MAX 72

void panic(const char *why);

static char shell_cwd[SHELL_CWD_MAX];
static char shell_user[32];
static char fat_cwd_path[96];
static uint16_t fat_cwd_cluster = 0;
static int shell_path(const char *in, char *out, int cap);
static int batch_run(char *work, int len);
static int  ps_mode;
#define LINE_H     GFX_MONO_LINE_H
#define GLYPH_W    GFX_MONO_ADVANCE  /* fixed 8 px cell of the monospace atlas */

/* One scrollback grid, and the code that writes and paints it, lifted out of
 * the terminal so it can be shared. The terminal is one instance; every
 * launched program gets another (see `struct program` below). Text stays cells
 * rather than pixels for the reason a real terminal does: a window can be
 * dragged, overlapped and repainted as often as it likes and the scrollback is
 * still there.
 *
 * The colour escape: a program writes FS (0x1C) followed by one digit 0..7 and
 * every glyph after that is painted in palette[index] until it says otherwise.
 * It is in-band for the same reason the form feed is (see surf_write): a byte
 * that is not a glyph, already on the wire the program is writing, so a
 * highlighter needs no syscall and no new ABI. FS is what ASCII reserved for
 * exactly this — "file separator", a control byte no document text wants. */
#define COLOR_ESC    0x1C
#define COLOR_PALETTE 8

/* The pixel escape, and the same reasoning as FS above: a program that has
 * pictures to show — a decoded image, a chart — has no way to say so through a
 * text grid, and a syscall for it would be a new ABI to freeze forever. So the
 * request travels on the wire it already owns. A program writes RS (0x1E, "record
 * separator"), then 'R', then four hex digits — `WW HH` in pixels — and every
 * byte after that is one RGB24 pixel, left to right, top to bottom, until W*H
 * have arrived. The buffer belongs to the kernel and not to the program, so
 * a picture costs a window 40 KiB of RAM and not a fifth of the program's own
 * 256 KiB image, and the pixel bytes are read straight off the write the way the
 * text path already reads its glyphs — same context, same user pages. */
#define RASTER_ESC    0x1E
#define RASTER_MAX_W  640
#define RASTER_MAX_H  640

/* One row of the grid, and the colour each of its cells was painted in. The
 * attribute is a palette index and not an RGB: 17x62 cells per window, six
 * windows and one terminal, and a uint32 per cell would cost more RAM than the
 * text itself while a program can only ever name one of eight inks anyway. */
struct surface {
    char    rows[SHELL_ROWS_MAX][SHELL_COLS + 1];
    uint8_t attr[SHELL_ROWS_MAX][SHELL_COLS];
    int     grid_rows;                  /* live rows actually shown (0 = 17) */
    int     grid_cols;                  /* logical cols, always SHELL_COLS    */
    int     next_row;                   /* where the next line goes        */
    char    pending[SURF_PENDING_MAX];   /* the line still being assembled  */
    uint8_t pending_attr[SURF_PENDING_MAX];
    int     pending_len;
    int     pending_row;                 /* row where the live line starts  */
    int     pending_shown;               /* rows the live line currently uses */
    int     fg;                          /* the pen the next glyph lands in */
    int     awaiting_attr;               /* 1 = the next byte is a digit    */
    int     saw_color;                   /* 1 = a complete FS+digit pair was
                                          * consumed since the last check. It is
                                          * the surface that knows a colour was
                                          * asked for, not the byte stream: a
                                          * lone FS is a program that has not
                                          * finished speaking, and logging the
                                          * first byte would claim a pen move
                                          * that has not happened. */
    int     dirty;                       /* this surface changed since paint */

    /* --- scrollback ring (issue #84, terminal surfaces only: sb_on) ---
     * Each time a row leaves the top of the live grid it lands here, so the
     * terminal keeps several hundred lines above the screen. A launched
     * program's surface leaves sb_on at 0 and never allocates the ring. */
    char    (*sb_rows)[SHELL_COLS + 1];
    uint8_t (*sb_attr)[SHELL_COLS];
    int     sb_n;                        /* rows kept, <= TERM_HIST_MAX      */
    int     sb_head;                     /* next ring slot to write          */
    int     sb_view;                     /* rows scrolled up from the live grid */
    int     sb_on;                       /* 1 = this surface keeps history   */

    /* --- a decoded picture, owned by the kernel ----------------------
     * See RASTER_ESC above. These are NULL/zero for every surface that never
     * receives a pixel record — the terminal, and every text program — so the
     * whole feature costs a pointer and four ints until a program asks for it.
     * `raster` points at a kmalloc'd w*h array of 0xRRGGBB pixels. */
    uint32_t *raster;
    uint32_t *rincoming;                 /* frame being received, swapped in
                                          * only when whole: no tearing         */
    int      rinc_w, rinc_h;
    int      rw, rh;                     /* picture dimensions, in pixels      */
    int      rcnt;                       /* pixels stored so far               */
    int      rwant;                      /* w*h: the record is done at rcnt     */
    int      rstage;                     /* 0 none, 1 saw RS, 3 reading hex
                                          * digits, 4 collecting pixel bytes    */
    char     rhex[16];                   /* header (WW HH or X Y W H), half-parsed */
    int      rhn;                        /* hex digits collected so far         */
    int      rwide;                      /* 1 with 'S' (8 hex digits: 16-bit W,H) */
    uint8_t  rpix[3];                    /* an RGB24 pixel being assembled      */
    int      rpixn;                      /* bytes of rpix filled so far         */
    int      rpart;                      /* 1 = record 'P': patch of a rect      */
    int      rpx, rpy, rpw, rph;         /* patch rect inside the raster        */
    int      rdmg_n;                     /* dirty raster rects (4 ints each)    */
    int      rdmg_full;                  /* whole raster changed                */
    int      rdmg[8][4];
    int      saw_image;                  /* 1 = a whole picture just landed; the
                                          * console router logs it once, the same
                                          * way it does a completed colour escape*/
};

static struct surface term;           /* the shell's own window (active tab) */

/* --- scrollback helpers ------------------------------------------------ */
static void surf_sb_free(struct surface *s)
{
    if (s->sb_rows != NULL) { kfree(s->sb_rows); s->sb_rows = NULL; }
    if (s->sb_attr != NULL) { kfree(s->sb_attr); s->sb_attr = NULL; }
    s->sb_n = 0;
    s->sb_head = 0;
    s->sb_view = 0;
}

static void surf_sb_enable(struct surface *s)
{
    s->sb_on = 1;
    s->sb_n = 0;
    s->sb_head = 0;
    s->sb_view = 0;
    s->grid_rows = SHELL_ROWS;
    s->grid_cols = SHELL_COLS;
}

static int surf_sb_alloc(struct surface *s)
{
    if (!s->sb_on)
        return 0;
    if (s->sb_rows != NULL)
        return 1;
    s->sb_rows = kmalloc((size_t)TERM_HIST_MAX * (SHELL_COLS + 1));
    s->sb_attr = kmalloc((size_t)TERM_HIST_MAX * SHELL_COLS);
    if (s->sb_rows == NULL || s->sb_attr == NULL) {
        if (s->sb_rows != NULL) { kfree(s->sb_rows); s->sb_rows = NULL; }
        if (s->sb_attr != NULL) { kfree(s->sb_attr); s->sb_attr = NULL; }
        s->sb_on = 0;
        return 0;
    }
    return 1;
}

static void surf_sb_push(struct surface *s, const char *row, const uint8_t *attrs)
{
    if (!surf_sb_alloc(s))
        return;
    int slot = s->sb_head;
    int c = 0;
    for (; c < SHELL_COLS && row[c] != '\0'; c++)
        s->sb_rows[slot][c] = row[c];
    for (; c < SHELL_COLS; c++)
        s->sb_rows[slot][c] = '\0';
    s->sb_rows[slot][SHELL_COLS] = '\0';
    memcpy(s->sb_attr[slot], attrs, SHELL_COLS);
    s->sb_head = (s->sb_head + 1) % TERM_HIST_MAX;
    if (s->sb_n < TERM_HIST_MAX)
        s->sb_n++;
}

/* Row `idx` of the scrollback, 0 = the oldest row kept. */
static const char *surf_sb_row(const struct surface *s, int idx, const uint8_t **attr)
{
    int slot = (s->sb_head - s->sb_n + idx + TERM_HIST_MAX * 2) % TERM_HIST_MAX;
    if (attr != NULL)
        *attr = s->sb_attr[slot];
    return s->sb_rows[slot];
}

/* Windows Terminal tabs (0.1.604): up to four tabs, each with its own
 * scrollback grid, title and profile. `term` is always the live, active tab;
 * `term_bank[i]` holds tab i while i is not active (the bank slot of the
 * active tab is stale and unused). A switch swaps the two structs so no
 * raster pointer is ever duplicated. Tabs and profiles persist in /term.ini. */
#define TERM_TAB_MAX 4
#define TERM_TAB_GAP 4
static struct surface term_bank[TERM_TAB_MAX];
static struct surface term_other;          /* second split pane when open */
static int  term_split_open;
static int  term_split_left_active;        /* 1 when the left pane owns input */
static int  term_split_pct = 50;           /* left pane width, percent */
static int  term_split_dragging;           /* pointer holds the divider */
static void term_dirty_all(void);
static char term_titles[TERM_TAB_MAX][48];
static int  term_profiles[TERM_TAB_MAX];   /* 0 cmd, 1 powershell, 2 custom */
static int  term_tab_count = 1;
static int  term_tab_active = 0;
static const char *term_profile_title(int p);
static const char *term_profile_name(int p);
static void term_set_title(const char *t);
static void term_apply_profile(int p);
static void term_save(void);
static void term_banner(struct surface *s, int profile);
static int  term_tab_select(int i);
static void term_tab_new(int profile);
void shell_term_tab_select(int i);
void shell_term_new_tab(int profile);
int  shell_term_tab_count(void);
int  shell_term_tab_active(void);
const char *shell_term_tab_title(int i);
int  shell_term_tab_width(int i);
int  shell_term_tab_hit(int mx, int my, int left, int top, int right);
void shell_term_close_active(void);
void shell_term_clear(void);
void shell_term_select_all(void);

/* Mouse text selection in the terminal grid (0.1.587): drag over cells,
 * Ctrl+C copies the selected text to the shared clipboard, Ctrl+V pastes it
 * back into the prompt. Coordinates are screen pixels converted against the
 * grid origin recorded when the drag starts. */
static int sel_active, sel_drag, sel_r0, sel_c0, sel_r1, sel_c1, sel_gx, sel_gy;
static int sel_was_down;
static int sel_all;            /* "Tout selectionner": whole scrollback + grid */
/* Cursor blink (issue #84): the block flips every 500 ms (timer runs at 100 Hz). */
static int cursor_blink_phase = 1;
static int blink_dirty;
static int cursor_blink_on(void)
{
    return (int)((timer_ticks() / 50) & 1) == 0;
}
static void sel_cell(int mx, int my, int *r, int *c)
{
    int rows = term.grid_rows > 0 ? term.grid_rows : SHELL_ROWS;
    int rr = (my - sel_gy) / LINE_H;
    int cc = (mx - sel_gx) / GLYPH_W;
    if (rr < 0) rr = 0;
    if (rr >= rows) rr = rows - 1;
    if (cc < 0) cc = 0;
    if (cc >= SHELL_COLS) cc = SHELL_COLS - 1;
    *r = rr; *c = cc;
}
void shell_sel_begin(int mx, int my, int gx, int gy)
{
    if (term.sb_view > 0)
        return;                 /* selection applies to the live screen only */
    sel_gx = gx; sel_gy = gy;
    sel_all = 0;
    sel_active = 1; sel_drag = 0;
    sel_cell(mx, my, &sel_r0, &sel_c0);
    sel_r1 = sel_r0; sel_c1 = sel_c0;
    term.dirty = 1;
}
void shell_sel_tick(int down, int mx, int my)
{
    if (sel_active && down && sel_was_down) {
        int r, c; sel_cell(mx, my, &r, &c);
        if (r != sel_r1 || c != sel_c1) {
            sel_r1 = r; sel_c1 = c; sel_drag = 1; term.dirty = 1;
        }
    }
    if (sel_active && sel_was_down && !down) {
        if (!sel_drag) { sel_active = 0; serial_write("shell: selection cleared\n"); }
        term.dirty = 1;
    }
    sel_was_down = down;
}
static int shell_sel_copy(void)
{
    if (!sel_active || !sel_drag) return 0;
    int n = 0;
    if (sel_all) {
        int total = term.sb_n + (term.grid_rows > 0 ? term.grid_rows : SHELL_ROWS);
        for (int idx = 0; idx < total && n < 2047; idx++) {
            const char *src = (idx < term.sb_n) ? surf_sb_row(&term, idx, NULL)
                                                : term.rows[idx - term.sb_n];
            int len = 0;
            while (len < SHELL_COLS && src[len] != '\0') len++;
            if (len == 0) continue;
            for (int c = 0; c < len && n < 2047; c++)
                wc_clip[n++] = src[c];
            if (n < 2047) wc_clip[n++] = '\n';
        }
    } else {
        int ar = sel_r0, ac = sel_c0, br = sel_r1, bc = sel_c1;
        if (ar > br || (ar == br && ac > bc)) {
            int tr = ar; ar = br; br = tr;
            int tc = ac; ac = bc; bc = tc;
        }
        for (int r = ar; r <= br && n < 2047; r++) {
            int cs = (r == ar) ? ac : 0, ce = (r == br) ? bc : SHELL_COLS - 1;
            int len = 0;
            while (len < SHELL_COLS && term.rows[r][len] != '\0') len++;
            if (ce >= len) ce = len - 1;
            for (int c = cs; c <= ce && n < 2047; c++)
                wc_clip[n++] = term.rows[r][c];
            if (r < br && n < 2047) wc_clip[n++] = '\n';
        }
    }
    while (n > 0 && (wc_clip[n - 1] == ' ' || wc_clip[n - 1] == '\n')) n--;
    wc_clip[n] = '\0';
    wc_clip_len = n;
    if (n > 0) desktop_clipboard_history_push(wc_clip, wc_clip_len);
    serial_write("shell: selection copied ");
    serial_write_dec((uint64_t)n);
    serial_write(" bytes\n");
    sel_active = 0; sel_drag = 0;
    sel_all = 0;
    term.dirty = 1;
    return n;
}

/* --- scrollback view (issue #84) ---------------------------------------
 * sb_view is the number of rows the screen is scrolled up from the live
 * grid. 0 is the live view with the prompt; anything above shows older rows,
 * with a badge in place of the prompt. Any typed key returns to the live
 * view. */
static void term_view_set(int v)
{
    if (v < 0) v = 0;
    if (v > term.sb_n) v = term.sb_n;
    if (v == term.sb_view) {
        term.dirty = 1;
        return;
    }
    term.sb_view = v;
    sel_active = 0; sel_drag = 0; sel_all = 0;
    term.dirty = 1;
    serial_write("shell: scrollback view ");
    serial_write_dec((uint64_t)v);
    serial_write("/");
    serial_write_dec((uint64_t)term.sb_n);
    serial_write("\n");
}

void shell_term_wheel(int delta)
{
    term_view_set(term.sb_view + delta * 3);
}

void shell_term_scroll_page(int dir)
{
    term_view_set(term.sb_view + (dir > 0 ? 12 : -12));
}


/* The eight inks a program may name. Index 0 is the green every cell starts in
 * — the same 0x22C55E this OS has drawn its text with since the first window —
 * so a program that never mentions a colour paints exactly the screen it
 * painted before this existed. The others are the roles a code viewer needs,
 * named for what they are used for rather than for their hue: a keyword, a
 * string, a number, a comment. Written as literals because gfx_rgb() is a
 * function and a table has to be a constant; the values are that function's
 * output for the (r,g,b) triples in the comments. */
static const uint32_t color_ink[COLOR_PALETTE] = {
    0x22C55E,   /* 0 default: the terminal's green   */
    0xF8FAFC,   /* 1 white:   plain text, emphasized */
    0x38BDF8,   /* 2 cyan:    keywords               */
    0xFDE68A,   /* 3 yellow:  strings                */
    0xF472B6,   /* 4 magenta: numbers                */
    0xEF4444,   /* 5 red:     a name that failed     */
    0xA78BFA,   /* 6 violet:  types                  */
    0x64748B,   /* 7 dim:     comments               */
};

static char input[SHELL_COLS + 1];

/* cmd.exe colours: default light gray on black. `color` rewrites both. */
static uint32_t term_fg_color = 0xC0C0C0;
uint32_t term_bg_color = 0x0C0C0C;
static int  input_len;
/* Where the next typed character goes (v0.1.62). The prompt used to be
 * append-only - input_len was both the end of the line and the caret - which is
 * one of the two reasons the arrow keys had nowhere to take a person (the other
 * was the decoder swallowing them; see keyboard.c's kb_extended()). Every
 * edit below is an insertion or a deletion *at* this offset, and the block
 * cursor the shell draws is the character it points at rather than the end of
 * the line. */
static int  input_pos;

/* --- the history the Up and Down keys walk -----------------------------
 * cmd keeps a command history and F3/F7 reach it; a Windows keyboard also has
 * Up and Down, and now this one does. Eight lines is the whole budget: the
 * prompt is a session aid, not a log, and the terminal's own scrollback and the
 * serial transcript already keep everything a test or a person needs to re-read.
 * `hist_pos == -1` means the line being edited is a fresh one; recalling an
 * older line for the first time stashes that fresh line in hist_draft so Down
 * can bring it back instead of losing what was half-typed. */
#define HIST_MAX 8
static char hist[HIST_MAX][SHELL_COLS + 1];
static int  hist_n;               /* how many lines are stored        */
static int  hist_pos = -1;        /* which one is on screen, -1 = none */
static char hist_draft[SHELL_COLS + 1];

/* The extended-key parser's state, one keypress at a time: 0 typing, 1 after
 * ESC, 2 inside ESC [ (parameters are collected until the final byte). A
 * sequence can arrive one byte per IRQ, so this cannot live inside
 * shell_key(). Parameters carry the xterm modifier (ESC [ 5 ; 2 ~ is
 * Shift+Page Up), see wc_keys.rs. */
static int  esc_state;
static char csi_buf[16];
static int  csi_len;

/* --- surface helpers -------------------------------------------------- */

/* One row leaves the top of a live grid: into the ring first, then gone. */
static void surf_scroll(struct surface *s)
{
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    if (s->sb_on)
        surf_sb_push(s, s->rows[0], s->attr[0]);
    if (rows > 1) {
        memmove(s->rows[0], s->rows[1], (size_t)(rows - 1) * sizeof s->rows[0]);
        memmove(s->attr[0], s->attr[1], (size_t)(rows - 1) * sizeof s->attr[0]);
    }
    memset(s->rows[rows - 1], 0, sizeof s->rows[rows - 1]);
    memset(s->attr[rows - 1], 0, sizeof s->attr[rows - 1]);
    s->next_row = rows - 1;
}

static void surf_clear(struct surface *s)
{
    /* A fresh screen drops any picture with it: a form feed means "this is the
     * whole frame now", and a leftover raster would keep painting under a
     * program that has moved on to words. The buffer is the kernel's, so this is
     * the one place it comes back. */
    if (s->raster != NULL) {
        kfree(s->raster);
        s->raster = NULL;
    }
    if (s->rincoming != NULL) {
        kfree(s->rincoming);
        s->rincoming = NULL;
    }
    s->rinc_w = s->rinc_h = 0;
    s->rw = s->rh = s->rcnt = s->rwant = 0;
    s->rstage = s->rhn = s->rpixn = s->rwide = 0;
    s->rpart = 0;
    s->rpx = s->rpy = s->rpw = s->rph = 0;
    s->rdmg_n = 0;
    s->rdmg_full = 0;
    s->saw_image = 0;

    for (int r = 0; r < SHELL_ROWS_MAX; r++) {
        memset(s->rows[r], 0, sizeof s->rows[r]);
        memset(s->attr[r], 0, sizeof s->attr[r]);
    }
    s->next_row = 0;
    s->pending_len = 0;
    s->pending_row = 0;
    s->pending_shown = 0;
    s->sb_view = 0;
    /* The pen is deliberately not reset: a form feed says "this is a screen",
     * not "start over in green". A program that paints a frame sets its own
     * colours row by row, and a pen that survives the clear is the simpler
     * contract to write a frame against. */
    s->dirty = 1;
}

/* The 5x7 font has no lowercase: fold on the way into the grid so the
 * scrollback is already in the form the screen will show. */
static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

/* Commit one finished row. `attrs` is the colour of each cell, or NULL for the
 * default: every kernel-written line (banner, echo, help, the prompt) passes
 * NULL and lands in green, which is why this can be an optional argument rather
 * than a second writer to keep in sync. */
static void surf_row(struct surface *s, const char *str, const uint8_t *attrs)
{
    /* Auto-wrap (issue #84): a line longer than the grid wraps onto the next
     * row instead of losing its tail. The wrapped flag is logged so a test
     * can prove a real wrapped line reached the terminal. */
    int cols = s->grid_cols > 0 ? s->grid_cols : SHELL_COLS;
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    int n = 0;
    while (str[n] != '\0') n++;
    int off = 0;
    do {
        if (s->next_row >= rows)
            surf_scroll(s);
        int c = 0;
        for (; off + c < n && c < cols; c++) {
            s->rows[s->next_row][c] = upper(str[off + c]);
            s->attr[s->next_row][c] = attrs ? attrs[off + c] : 0;
        }
        s->rows[s->next_row][c] = '\0';
        s->next_row++;
        off += c;
        if (off < n && s->sb_on)
            serial_write("shell: line wrapped\n");
    } while (off < n);
    if (s->raster == NULL)
        s->dirty = 1;
}

/* Redraw the editable pending line live, across as many rows as it needs.
 * Backspace in surf_write shrinks pending_len and calls this again, so an
 * edit in the middle of a wrapped command line overwrites the right cells. */
static void surf_pending_render(struct surface *s)
{
    int cols = s->grid_cols > 0 ? s->grid_cols : SHELL_COLS;
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    int pr = s->pending_row;
    if (pr < 0) pr = 0;
    if (pr >= rows) pr = rows - 1;
    for (int r = pr; r < pr + s->pending_shown && r < rows; r++) {
        s->rows[r][0] = '\0';
        for (int c = 0; c < cols; c++)
            s->attr[r][c] = 0;
    }
    int row = pr, off = 0, shown = 0;
    while (off < s->pending_len) {
        if (row >= rows) {
            surf_scroll(s);
            row = rows - 1;
            if (pr > 0) pr--;
        }
        int c = 0;
        for (; off + c < s->pending_len && c < cols; c++) {
            s->rows[row][c] = upper(s->pending[off + c]);
            s->attr[row][c] = s->pending_attr[off + c];
        }
        s->rows[row][c] = '\0';
        row++;
        off += c;
        shown++;
    }
    s->pending_row = pr;
    s->pending_shown = shown;
    s->next_row = pr + shown;
    if (s->raster == NULL)
        s->dirty = 1;
}

/* Commit the pending line at a newline (or when the buffer is full). */
static void surf_pending_commit(struct surface *s)
{
    int cols = s->grid_cols > 0 ? s->grid_cols : SHELL_COLS;
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    int pr = s->pending_row;
    if (pr < 0) pr = 0;
    if (pr >= rows) pr = rows - 1;
    for (int r = pr; r < pr + s->pending_shown && r < rows; r++) {
        s->rows[r][0] = '\0';
        for (int c = 0; c < cols; c++)
            s->attr[r][c] = 0;
    }
    s->next_row = pr;
    if (s->pending_len > 0) {
        s->pending[s->pending_len] = '\0';
        surf_row(s, s->pending, s->pending_attr);
    }
    s->pending_len = 0;
    s->pending_shown = 0;
    s->pending_row = s->next_row;
}

static void surf_put_line(struct surface *s, const char *str)
{
    surf_row(s, str, NULL);
}

/* "TEXT" + decimal, without dragging printf in. */
static void surf_put_line_num(struct surface *s, const char *prefix,
                              uint64_t value)
{
    char buf[SHELL_COLS + 1];
    int n = 0;

    for (; prefix[n] != '\0' && n < SHELL_COLS - 20; n++)
        buf[n] = prefix[n];

    char digits[21];
    int d = 0;
    do {
        digits[d++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0 && d < 20);
    while (d > 0 && n < SHELL_COLS)
        buf[n++] = digits[--d];

    buf[n] = '\0';
    surf_put_line(s, buf);
}

/* "EXIT -9" into a program's surface: signed, because a killed process is a
 * whole reason a window exists and a minus sign must survive to the screen. */
static void surf_put_exit(struct surface *s, int code)
{
    char buf[24];
    int n = 0;
    for (const char *p = "EXIT "; *p != '\0'; p++)
        buf[n++] = *p;

    unsigned u;
    if (code < 0) {
        buf[n++] = '-';
        u = (unsigned)(-code);
    } else {
        u = (unsigned)code;
    }
    char dig[12];
    int d = 0;
    do {
        dig[d++] = (char)('0' + (u % 10));
        u /= 10;
    } while (u != 0 && d < 12);
    while (d > 0)
        buf[n++] = dig[--d];

    buf[n] = '\0';
    surf_put_line(s, buf);
}

/* --- terminal tabs, profiles and persistence --------------------------- */
static const char *term_profile_title(int p)
{
    if (p == 2) return "Profil libre";
    return p == 1 ? "Windows PowerShell" : "C:\\Windows\\System32\\cmd.exe";
}

static const char *term_profile_name(int p)
{
    if (p == 2) return "custom";
    return p == 1 ? "powershell" : "cmd";
}

static void term_apply_profile(int p)
{
    ps_mode = (p == 1) ? 1 : 0;
    if (p == 2) {
        term_bg_color = 0x1E1E2E;
        term_fg_color = 0xDCDCDC;
    } else if (p == 1) {
        term_bg_color = 0x012456;
        term_fg_color = 0xC0C0C0;
    } else {
        term_bg_color = 0x0C0C0C;
        term_fg_color = 0xC0C0C0;
    }
}

static void term_banner(struct surface *s, int profile)
{
    if (profile == 1) {
        surf_put_line(s, "WINDOWS POWERSHELL - WINDCLONE");
        surf_put_line(s, "TAPEZ GET-HELP, PUIS EXIT POUR REVENIR A CMD.");
    } else if (profile == 2) {
        surf_put_line(s, "PROFIL LIBRE - WINDCLONE");
        surf_put_line(s, "PROFIL PERSONNALISE, MEME SHELL QUE CMD.");
    } else {
        surf_put_line(s, "WINDCLONE - INVITE DE COMMANDES");
        surf_put_line(s, "TAPEZ HELP POUR LA LISTE DES COMMANDES.");
    }
    surf_put_line(s, "");
    s->dirty = 1;
}

static void term_append_str(char *buf, int *p, int cap, const char *s)
{
    while (s && *s && *p < cap - 1) buf[(*p)++] = *s++;
    buf[*p] = '\0';
}

static void term_append_int(char *buf, int *p, int cap, int v)
{
    char rev[12]; int n = 0;
    if (v < 0) v = 0;
    do { rev[n++] = (char)('0' + v % 10); v /= 10; } while (v > 0 && n < 12);
    while (n > 0 && *p < cap - 1) buf[(*p)++] = rev[--n];
    buf[*p] = '\0';
}

static int term_parse_int(const char **pp)
{
    const char *q = *pp;
    int v = 0;
    while (*q >= '0' && *q <= '9') { v = v * 10 + (*q - '0'); q++; }
    *pp = q;
    return v;
}

/* Persist the tab strip (count, active tab, each profile and title). /term.ini
 * lives in the writable store; without a data disk the same bytes mirror to
 * the first FAT volume exactly as /settings.ini does. Scrollback text is not
 * stored: reboot restores the layout and profiles, not the old output. */
static void prompt_copy(char *dst, const char *src);

static void term_save(void)
{
    char buf[2048]; int p = 0;
    term_append_str(buf, &p, sizeof buf, "count=");
    term_append_int(buf, &p, sizeof buf, term_tab_count);
    term_append_str(buf, &p, sizeof buf, "\nactive=");
    term_append_int(buf, &p, sizeof buf, term_tab_active);
    term_append_str(buf, &p, sizeof buf, "\n");
    for (int i = 0; i < term_tab_count; i++) {
        term_append_str(buf, &p, sizeof buf, "tab");
        term_append_int(buf, &p, sizeof buf, i);
        term_append_str(buf, &p, sizeof buf, "=");
        term_append_int(buf, &p, sizeof buf, term_profiles[i]);
        term_append_str(buf, &p, sizeof buf, "|");
        term_append_str(buf, &p, sizeof buf, term_titles[i]);
        term_append_str(buf, &p, sizeof buf, "\n");
    }
    term_append_str(buf, &p, sizeof buf, "hist_count=");
    term_append_int(buf, &p, sizeof buf, hist_n);
    term_append_str(buf, &p, sizeof buf, "\n");
    for (int i = 0; i < hist_n; i++) {
        term_append_str(buf, &p, sizeof buf, "hist");
        term_append_int(buf, &p, sizeof buf, i);
        term_append_str(buf, &p, sizeof buf, "=");
        term_append_str(buf, &p, sizeof buf, hist[i]);
        term_append_str(buf, &p, sizeof buf, "\n");
    }
    int64_t fd = vfs_open_flags("/term.ini", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        vfs_write(fd, buf, (uint64_t)p);
        vfs_close(fd);
        /* Like /settings.ini: a shared store file, visible to the signed-in
         * account after the disk image is restored at the next boot. */
        int sidx = tmpfs_lookup("term.ini");
        if (sidx >= 0) tmpfs_set_owner(sidx, "");
        if (disk_present())
            disk_save();
        else if (fat_volume_count() > 0)
            (void)fat_write_file(0, "/term.ini", buf, (uint32_t)p);
    }
    serial_write("shell: term saved\n");
}

static void term_set_title(const char *t)
{
    if (!t) t = term_profile_title(term_profiles[term_tab_active]);
    int n = 0;
    while (t[n] && n < 47) { term_titles[term_tab_active][n] = t[n]; n++; }
    term_titles[term_tab_active][n] = '\0';
    desktop_set_term_title(term_titles[term_tab_active]);
}

static void term_split_reset(void)
{
    if (!term_split_open) return;
    term = term_other;
    memset(&term_other, 0, sizeof term_other);
    term_split_open = 0;
    term_split_left_active = 0;
    term_split_dragging = 0;
    input_len = 0; input_pos = 0; input[0] = '\0';
    hist_pos = -1;
    sel_active = 0; sel_drag = 0;
}

static int term_tab_select(int i)
{
    if (i < 0 || i >= term_tab_count || i == term_tab_active)
        return 0;
    term_split_reset();
    struct surface tmp = term_bank[i];
    term_bank[i] = term;
    term = tmp;
    term_tab_active = i;
    term_apply_profile(term_profiles[i]);
    desktop_set_term_title(term_titles[i]);
    input_len = 0; input_pos = 0; input[0] = '\0';
    hist_pos = -1;
    sel_active = 0; sel_drag = 0;
    term.dirty = 1;
    serial_write("shell: tab switch ");
    serial_write_dec((uint64_t)(i + 1));
    serial_write("/");
    serial_write_dec((uint64_t)term_tab_count);
    serial_write(" ");
    serial_write(term_profile_name(term_profiles[i]));
    serial_write("\n");
    return 1;
}

static void term_tab_new(int profile)
{
    if (profile < 0 || profile > 2) profile = 0;
    term_split_reset();
    if (term_tab_count >= TERM_TAB_MAX) {
        serial_write("shell: tab limit\n");
        return;
    }
    int old = term_tab_active;
    term_bank[old] = term;
    int n = term_tab_count++;
    memset(&term, 0, sizeof term);
    surf_sb_enable(&term);
    term_profiles[n] = profile;
    int t = 0;
    const char *ttl = term_profile_title(profile);
    while (ttl[t] && t < 47) { term_titles[n][t] = ttl[t]; t++; }
    term_titles[n][t] = '\0';
    term_tab_active = n;
    term_apply_profile(profile);
    surf_clear(&term);
    term_banner(&term, profile);
    desktop_set_term_title(term_titles[n]);
    input_len = 0; input_pos = 0; input[0] = '\0';
    hist_pos = -1;
    sel_active = 0; sel_drag = 0;
    term_save();
    serial_write("shell: tab new ");
    serial_write_dec((uint64_t)(n + 1));
    serial_write("/");
    serial_write_dec((uint64_t)term_tab_count);
    serial_write(" ");
    serial_write(term_profile_name(profile));
    serial_write("\n");
}

void shell_term_new_tab(int profile)
{
    term_tab_new(profile);
}

void shell_term_tab_select(int i)
{
    if (term_tab_select(i))
        term_save();
}

void shell_term_cycle(int dir)
{
    if (term_tab_count <= 1) {
        serial_write("shell: tab cycle single\n");
        return;
    }
    int target = (term_tab_active + (dir >= 0 ? 1 : term_tab_count - 1)) % term_tab_count;
    if (term_tab_select(target)) {
        term_save();
        serial_write("shell: tab cycle ");
        serial_write(dir >= 0 ? "next " : "prev ");
        serial_write_dec((uint64_t)(term_tab_active + 1));
        serial_write("/");
        serial_write_dec((uint64_t)term_tab_count);
        serial_write(" ");
        serial_write(term_profile_name(term_profiles[term_tab_active]));
        serial_write("\n");
    }
}

int shell_term_copy(void)
{
    if (shell_sel_copy()) return 1;
    serial_write("shell: copy none\n");
    return 0;
}

int shell_term_split_open(void) { return term_split_open; }

static int term_split_left_width(int width)
{
    int inner = width - 12;
    if (inner < 80) inner = 80;
    int lw = inner * term_split_pct / 100;
    if (lw < 40) lw = 40;
    if (lw > inner - 40) lw = inner - 40;
    return lw;
}

int shell_term_split_click(int mx, int my, int x, int y, int width)
{
    if (!term_split_open) return 0;
    if (width < 120) width = 120;
    if (my < y || my >= y + SHELL_ROWS * LINE_H + LINE_H + 8) return 0;
    int half = term_split_left_width(width);
    if (mx >= x + half - 2 && mx < x + half + 14) {
        term_split_dragging = 1;
        serial_write("shell: split drag start\n");
        return 1;
    }
    int want_left = mx < x + half + 6;
    if (want_left == term_split_left_active) return 0;
    struct surface tmp = term;
    term = term_other;
    term_other = tmp;
    term_split_left_active = want_left;
    input_len = 0; input_pos = 0; input[0] = '\0';
    hist_pos = -1;
    sel_active = 0; sel_drag = 0;
    term.dirty = 1;
    term_other.dirty = 1;
    serial_write(want_left ? "shell: split pane left\n" : "shell: split pane right\n");
    return 1;
}

int shell_term_split_mouse(int mx, int x, int width, int left)
{
    if (!term_split_dragging) return 0;
    if (!left) {
        term_split_dragging = 0;
        serial_write("shell: split resized pct=");
        serial_write_dec((uint64_t)term_split_pct);
        serial_write("\n");
        return 1;
    }
    if (width < 120) width = 120;
    int inner = width - 12;
    if (inner < 80) inner = 80;
    int off = mx - x - 6;
    if (off < 0) off = 0;
    if (off > inner) off = inner;
    int pct = off * 100 / inner;
    if (pct < 15) pct = 15;
    if (pct > 85) pct = 85;
    if (pct != term_split_pct) {
        term_split_pct = pct;
        term_dirty_all();
        serial_write("shell: split resize pct=");
        serial_write_dec((uint64_t)term_split_pct);
        serial_write("\n");
    }
    return 1;
}

static void term_dirty_all(void)
{
    term.dirty = 1;
    term_other.dirty = 1;
}

void shell_term_split_toggle(void)
{
    if (!term_split_open) {
        term_other = term;
        memset(&term, 0, sizeof term);
        surf_sb_enable(&term);
        term_apply_profile(term_profiles[term_tab_active]);
        surf_clear(&term);
        term_banner(&term, term_profiles[term_tab_active]);
        input_len = 0; input_pos = 0; input[0] = '\0';
        hist_pos = -1;
        sel_active = 0; sel_drag = 0;
        term_split_open = 1;
        term_split_left_active = 0;
        term.dirty = 1;
        serial_write("shell: split open\n");
    } else {
        term_split_reset();
        term_apply_profile(term_profiles[term_tab_active]);
        desktop_set_term_title(term_titles[term_tab_active]);
        term.dirty = 1;
        serial_write("shell: split close\n");
    }
}

int shell_term_tab_count(void) { return term_tab_count; }
int shell_term_tab_active(void) { return term_tab_active; }
const char *shell_term_tab_title(int i)
{
    if (i < 0 || i >= term_tab_count) return "";
    return term_titles[i];
}

int shell_term_tab_width(int i)
{
    if (i < 0 || i >= term_tab_count) return 0;
    int w = gfx_text_ui_width(term_titles[i]) + 46;
    if (w < 92) w = 92;
    if (w > 164) w = 164;
    return w;
}

/* Hit test the tab strip drawn by desktop.c: tabs begin at `left`, the whole
 * strip is 35 px tall, and the new-tab + sits after the last tab. Returns the
 * tab index, -2 for +, -3 for the active tab's close glyph, -1 for nothing. */
int shell_term_tab_hit(int mx, int my, int left, int top, int right)
{
    int x = left;
    if (my < top || my >= top + 35) return -1;
    for (int i = 0; i < term_tab_count; i++) {
        int tw = shell_term_tab_width(i);
        if (x + tw > right) break;
        if (mx >= x && mx < x + tw) {
            if (i == term_tab_active && mx >= x + tw - 22)
                return -3;
            return i;
        }
        x += tw + TERM_TAB_GAP;
    }
    if (x + 34 <= right && mx >= x + 8 && mx < x + 32)
        return -2;
    return -1;
}

void shell_term_close_active(void)
{
    term_split_reset();
    if (term_tab_count <= 1) {
        serial_write("shell: tab close refused (last tab)\n");
        return;
    }
    int old = term_tab_active;
    int last = term_tab_count - 1;
    surf_sb_free(&term);           /* the surface this tab drops */
    if (old < last) {
        term = term_bank[last];
        memset(&term_bank[last], 0, sizeof term_bank[last]);
        memcpy(term_titles[old], term_titles[last], sizeof term_titles[old]);
        term_profiles[old] = term_profiles[last];
    } else {
        term_tab_active = last - 1;
        term = term_bank[term_tab_active];
    }
    term_tab_count--;
    term_apply_profile(term_profiles[term_tab_active]);
    desktop_set_term_title(term_titles[term_tab_active]);
    input_len = 0; input_pos = 0; input[0] = '\0';
    hist_pos = -1;
    sel_active = 0; sel_drag = 0;
    term.dirty = 1;
    term_save();
    serial_write("shell: tab closed ");
    serial_write_dec((uint64_t)(term_tab_active + 1));
    serial_write("/");
    serial_write_dec((uint64_t)term_tab_count);
    serial_write("\n");
}

void shell_term_close_tab(int i)
{
    if (i == term_tab_active)
        shell_term_close_active();
}

void shell_term_clear(void)
{
    surf_clear(&term);
    term.dirty = 1;
    serial_write("shell: term cleared\n");
}

/* Tout selectionner (issue #84): the whole buffer - scrollback rows first,
 * then the live grid - is selected; Copier copies all of it. */
void shell_term_select_all(void)
{
    int last = 0, lastlen = 0;
    int rows = term.grid_rows > 0 ? term.grid_rows : SHELL_ROWS;
    for (int r = 0; r < rows; r++) {
        int len = 0;
        while (len < SHELL_COLS && term.rows[r][len] != '\0') len++;
        if (len > 0) { last = r; lastlen = len; }
    }
    if (term.sb_view > 0)
        term_view_set(0);
    sel_r0 = 0; sel_c0 = 0;
    sel_r1 = last; sel_c1 = lastlen > 0 ? lastlen - 1 : 0;
    sel_all = 1;
    sel_drag = 1; sel_active = 1; sel_was_down = 0;
    term.dirty = 1;
    serial_write("shell: select all lines=");
    serial_write_dec((uint64_t)(term.sb_n + rows));
    serial_write("\n");
}

static int term_restore(void)
{
    char buf[2049]; int have = 0;
    int64_t fd = vfs_open("/term.ini");
    if (fd >= 0) {
        int64_t n = vfs_read(fd, buf, 2048);
        vfs_close(fd);
        if (n > 0) have = (int)n;
    }
    if (have <= 0 && fat_volume_count() > 0) {
        uint32_t fh = 0;
        if (fat_read_file(0, "/term.ini", buf, 2048, &fh) >= 0 && fh > 0)
            have = (int)fh;
    }
    if (have <= 0) {
        serial_write("shell: term restore none\n");
        return 0;
    }
    buf[have] = '\0';
    int count = 1, active = 0;
    char rt[TERM_TAB_MAX][48]; int rp[TERM_TAB_MAX];
    int rh_n = 0; char rh[HIST_MAX][SHELL_COLS + 1];
    for (int i = 0; i < HIST_MAX; i++) rh[i][0] = '\0';
    for (int i = 0; i < TERM_TAB_MAX; i++) {
        rp[i] = 0;
        const char *d = term_profile_title(0);
        int k = 0; while (d[k] && k < 47) { rt[i][k] = d[k]; k++; }
        rt[i][k] = '\0';
    }
    char *p = buf;
    while (*p) {
        char *e = p;
        while (*e && *e != '\n' && *e != '\r') e++;
        char saved = *e; *e = '\0';
        if (strncmp(p, "count=", 6) == 0) {
            const char *q = p + 6; count = term_parse_int(&q);
        } else if (strncmp(p, "active=", 7) == 0) {
            const char *q = p + 7; active = term_parse_int(&q);
        } else if (p[0] == 't' && p[1] == 'a' && p[2] == 'b' &&
                   p[3] >= '0' && p[3] <= '3' && p[4] == '=') {
            int idx = p[3] - '0';
            const char *q = p + 5;
            rp[idx] = term_parse_int(&q);
            if (*q == '|') q++;
            int k = 0;
            while (*q && k < 47) rt[idx][k++] = *q++;
            rt[idx][k] = '\0';
        } else if (strncmp(p, "hist_count=", 11) == 0) {
            const char *q = p + 11; rh_n = term_parse_int(&q);
        } else if (p[0] == 'h' && p[1] == 'i' && p[2] == 's' && p[3] == 't' &&
                   p[4] >= '0' && p[4] <= '7' && p[5] == '=') {
            int idx = p[4] - '0';
            const char *q = p + 6;
            int k = 0;
            while (*q && k < SHELL_COLS) rh[idx][k++] = *q++;
            rh[idx][k] = '\0';
        }
        *e = saved;
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    if (count < 1) count = 1;
    if (count > TERM_TAB_MAX) count = TERM_TAB_MAX;
    if (active < 0 || active >= count) active = 0;
    if (rh_n < 0) rh_n = 0;
    if (rh_n > HIST_MAX) rh_n = HIST_MAX;
    hist_n = 0; hist_pos = -1;
    for (int i = 0; i < rh_n; i++) {
        if (!rh[i][0]) continue;
        prompt_copy(hist[hist_n], rh[i]);
        hist_n++;
    }
    term_tab_count = count;
    for (int i = 0; i < count; i++) {
        if (rp[i] < 0 || rp[i] > 2) rp[i] = 0;
        term_profiles[i] = rp[i];
        memcpy(term_titles[i], rt[i], sizeof term_titles[i]);
    }
    term_tab_active = 0;
    for (int i = 0; i < count; i++) {
        struct surface *s = (i == 0) ? &term : &term_bank[i];
        surf_sb_free(s);
        surf_clear(s);
        surf_sb_enable(s);
        term_banner(s, term_profiles[i]);
    }
    term_apply_profile(term_profiles[0]);
    desktop_set_term_title(term_titles[0]);
    if (active > 0) term_tab_select(active);
    serial_write("shell: term restored tabs=");
    serial_write_dec((uint64_t)term_tab_count);
    serial_write(" active=");
    serial_write_dec((uint64_t)(term_tab_active + 1));
    serial_write(" hist=");
    serial_write_dec((uint64_t)hist_n);
    serial_write("\n");
    return 1;
}

/* Paint a surface's rows at (x,y). Shared by the terminal and every program
 * window; neither knows the other's cells.
 *
 * Text is drawn in runs of equal attribute rather than one glyph at a time:
 * gfx_text() is a loop over the font and a call costs what a call costs, so
 * painting "int main" as two runs (cyan, then green) is cheaper than painting
 * it as six glyphs of two inks, and it is exactly what the row means. The cell
 * columns map to pixels through GLYPH_W because the font is a fixed 5+1 grid —
 * the same reason a terminal can put the caret at a character. */
static void surf_draw_ex(const struct surface *s, int x, int y,
                         int width, int height, int fill)
{
    /* A completed picture goes up first, scaled to the window body and keeping
     * its aspect ratio; any text the program wrote lands under it. Only a
     * *whole* record blits — a half-received one leaves the previous complete
     * frame on screen, so a video never tears or flickers. In a fullscreen
     * program (fill != 0) the frame is stretched over the whole body instead,
     * so F11 leaves no black margins around a fixed-size canvas. */
        int yoff = 0;
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    int last_row = -1;
    for (int r = 0; r < rows; r++)
        if (s->rows[r][0] != '\0')
            last_row = r;
    int text_h = (last_row + 1) * LINE_H + 4;
    if (s->raster != NULL && s->rw > 0 && s->rh > 0) {
        int avail_w = width > 0 ? width : s->rw;
        int avail_h = height > 0 ? height - text_h : s->rh;
        if (fill && height > 0)
            avail_h = height;
        if (avail_h < 8)
            avail_h = s->rh;
        if (fill && avail_w > 0 && avail_h > 0) {
            gfx_blit_surface_scaled(s->raster, s->rw, s->rh, x, y,
                                    avail_w, avail_h);
            yoff = avail_h + 4;
        } else {
            int sx = avail_w / s->rw;
            int sy = avail_h / s->rh;
            int scale = sx < sy ? sx : sy;
            if (scale < 1)
                scale = 1;
            if (scale > 8)
                scale = 8;
            int dw = s->rw * scale, dh = s->rh * scale;
            if (dw > avail_w) {
                scale = avail_w / s->rw;
                if (scale < 1) scale = 1;
                dw = s->rw * scale;
                dh = s->rh * scale;
            }
            if (dh > avail_h && avail_h >= s->rh) {
                scale = avail_h / s->rh;
                if (scale < 1) scale = 1;
                dw = s->rw * scale;
                dh = s->rh * scale;
            }
            int dx = x + (avail_w - dw) / 2;
            if (scale == 1)
                gfx_blit_surface(s->raster, dx, y, s->rw, s->rh, s->rw);
            else
                gfx_blit_surface_scaled(s->raster, s->rw, s->rh, dx, y, dw, dh);
            yoff = dh + 4;
        }
    }

    for (int r = 0; r < rows; r++) {
        const char *txt = s->rows[r];
        const uint8_t *at = s->attr[r];
        /* Scrolled terminal view: the screen shows an earlier window of the
         * stream = scrollback rows first, then the live grid rows. The live
         * view (sb_view == 0) keeps the old mapping exactly. */
        if (s == &term && term.sb_view > 0) {
            int idx = term.sb_n - term.sb_view + r;
            if (idx < 0)
                continue;
            if (idx < term.sb_n) {
                txt = surf_sb_row(&term, idx, &at);
            } else if (idx < term.sb_n + rows) {
                txt = s->rows[idx - term.sb_n];
                at = s->attr[idx - term.sb_n];
            } else {
                continue;
            }
        }
        if (s == &term && sel_active && sel_drag && (sel_all || term.sb_view == 0)) {
            int ar = sel_r0, ac = sel_c0, br = sel_r1, bc = sel_c1;
            if (ar > br || (ar == br && ac > bc)) {
                int tr = ar; ar = br; br = tr;
                int tc = ac; ac = bc; bc = tc;
            }
            if (sel_all) {
                /* Tout selectionner: every non-empty live row is highlighted
                 * whole (the scrollback rows are selected too, see copy). */
                if (txt[0] != '\0')
                    gfx_fill(x, y + yoff + r * LINE_H,
                             SHELL_COLS * GLYPH_W, LINE_H, gfx_rgb(0x26, 0x4F, 0x78));
            } else if (r >= ar && r <= br) {
                int cs = (r == ar) ? ac : 0, ce = (r == br) ? bc : SHELL_COLS - 1;
                if (ce >= cs)
                    gfx_fill(x + cs * GLYPH_W, y + yoff + r * LINE_H,
                             (ce - cs + 1) * GLYPH_W, LINE_H, gfx_rgb(0x26, 0x4F, 0x78));
            }
        }
        if (txt[0] == '\0')
            continue;

        int n = 0;
        while (txt[n] != '\0' && n < SHELL_COLS)
            n++;

        int c = 0;
        while (c < n) {
            uint8_t a = at[c];
            int start = c;
            while (c < n && at[c] == a)
                c++;

            char run[SHELL_COLS + 1];
            int len = c - start;
            for (int i = 0; i < len; i++)
                run[i] = txt[start + i];
            run[len] = '\0';

            uint32_t ink = (a == 0) ? term_fg_color : color_ink[a];
            gfx_text_mono(x + start * GLYPH_W, y + yoff + r * LINE_H, run, ink);
        }
    }
}

/* --- output redirection: cmd's `>` and `>>` -----------------------------
 * One redirect, at the end of the line. `CMD > PATH` creates the file (or
 * truncates it), `CMD >> PATH` appends; the target must live in the writable
 * store, because the archive is a boot image and cannot be changed. The file
 * is opened here and its descriptor stays open for exactly as long as the
 * command needs it: a built-in's put_line() writes there instead of into the
 * terminal, and a /bin program's bytes are routed there by console_router()
 * instead of into a window. No `<`, no `2>`, no `|`, no mid-line redirect yet -
 * each is a parser of its own and pretending otherwise is how a shell breaks a
 * script it claims to run.
 *
 * The descriptor number is logged on open and close so the tests can prove the
 * file was really handed to a program and really released, not leaked into the
 * eight-slot VFS table. */
#define REDIR_PATH_MAX 64
static int redir_fd = -1;          /* file taking stdout, -1 = the terminal */
static char redir_fat_path[96];
static int  redir_fat_append = 0;
static char redir_fat_buf[8192];
static int  redir_fat_len = 0;
/* The second stream (v0.1.64). cmd's `2>` names the file an error goes to and
 * `2>&1` says "the error goes where the output goes"; before this release the
 * shell had one sink, so `2>` was refused by name rather than pretended. */
static int redir_err_fd = -1;      /* file taking stderr, -1 = not redirected */
static int redir_err_follow;       /* 1 = 2>&1: stderr follows stdout         */

static void redir_write(const char *s, uint64_t n)
{
    if (redir_fd == -2) {
        for (uint64_t i = 0; i < n && redir_fat_len < (int)sizeof redir_fat_buf - 1; i++)
            redir_fat_buf[redir_fat_len++] = s[i];
        return;
    }
    if (n > 0)
        (void)vfs_write(redir_fd, s, n);
}

/* --- pipelines: cmd's `|`, sequenced -------------------------------------
 * `dir | find hello` runs `dir`, keeps every byte it would have printed, and
 * hands those bytes to `find` as its standard input. The parser has the same
 * shape as the redirect's: one operator, at most PIPE_MAX_STAGES commands, and
 * every refusal is a named line instead of a guess about what was meant.
 *
 * The honest difference from a real cmd is *when* the stages run. A real pipe
 * runs both commands at once and lets the kernel hand bytes across; this shell
 * has one CPU under a cooperative scheduler, so stage N+1 starts only after
 * stage N has returned. That is a data dependency and not a shortcut: the
 * consumer is given the producer's *complete* output, the desktop holds still
 * for the duration exactly as it does for a long boot demo, and no byte can be
 * seen half-written. It also fixes the shape of the refusals below: a consumer
 * that never ends is not something this release can run, so the shell says so
 * by name rather than leaving the prompt wedged behind a stage that will never
 * return.
 *
 * Two buffers take turns. Stage 1 captures into A while stage 2 reads A and
 * captures into B, so a stage never writes over the bytes it is reading.
 * Lot 21 : les deux tampons sont alloues sur le tas et grandissent par
 * doublement a partir de 32 Kio, jusqu'a PIPE_BUF_MAX (4 Mio) ; le nombre
 * d'etages n'est plus plafonne a 8. Un etage qui produit plus de PIPE_BUF_MAX
 * est tronque *et le dit* : un tail perdu en silence serait un tube qui ment
 * sur ce que la commande suivante a recu. */
#define PIPE_BUF_START  32768
#define PIPE_BUF_MAX    4194304
#define PIPE_CMD_MAX    1024
#define PIPE_SPIN_MAX   200000   /* visits a stage gets before we stop it      */

static char    *pipe_buf[2];
static uint64_t pipe_cap[2];
static uint64_t pipe_bytes[2];
static int      pipe_slot;        /* buffer the next capture writes into       */
static int      pipe_capture;     /* 1 while a stage's stdout is being kept    */
static int      pipe_running;     /* 1 for the whole pipeline (launch() reads) */
static int      pipe_truncated;
static const char *pipe_in;       /* the bytes a running stage reads as stdin  */
static uint64_t pipe_in_len;
static uint64_t pipe_in_pos;
static int      pipe_in_bound;
/* Lot jeux/exe 0.1.764 : stdout capture of a _popen child process goes into
 * the Win32 pipe `popen_sink` (index in win32.c) instead of a shell buffer. */
static int      popen_sink = -1;

static void pipe_append(const char *s, uint64_t n)
{
    if (n > 0 && pipe_bytes[pipe_slot] + n > pipe_cap[pipe_slot]) {
        uint64_t want = pipe_cap[pipe_slot] ? pipe_cap[pipe_slot] : PIPE_BUF_START;
        while (want < pipe_bytes[pipe_slot] + n && want < PIPE_BUF_MAX)
            want *= 2;
        if (want > PIPE_BUF_MAX)
            want = PIPE_BUF_MAX;
        if (want > pipe_cap[pipe_slot]) {
            char *nb = (char *)kmalloc((size_t)want);
            if (nb != NULL) {
                for (uint64_t i = 0; i < pipe_bytes[pipe_slot]; i++)
                    nb[i] = pipe_buf[pipe_slot][i];
                if (pipe_buf[pipe_slot] != NULL)
                    kfree(pipe_buf[pipe_slot]);
                pipe_buf[pipe_slot] = nb;
                pipe_cap[pipe_slot] = want;
            }
        }
    }
    uint64_t room = pipe_cap[pipe_slot] - pipe_bytes[pipe_slot];

    if (n > room) {
        n = room;
        if (!pipe_truncated) {
            pipe_truncated = 1;
            serial_write("shell: pipe full at ");
            serial_write_dec(PIPE_BUF_MAX);
            serial_write(" bytes, tail dropped\n");
            /* Straight to the terminal, not through put_line: this message is
             * about the capture being full, and routing it through the same
             * capture would be a function that blocks on itself. */
            surf_put_line(&term, "PIPE PLEIN: FIN DE SORTIE PERDUE.");
        }
    }
    for (uint64_t i = 0; i < n; i++)
        pipe_buf[pipe_slot][pipe_bytes[pipe_slot] + i] = s[i];
    pipe_bytes[pipe_slot] += n;
}

/* The terminal's own line writer: every banner, echo, help and prompt line in
 * this file still calls these, they just route into the terminal surface - or
 * into the redirect file while one is active. */
static void put_line(const char *str)
{
    if (pipe_capture) {
        uint64_t n = 0;
        while (str[n] != '\0')
            n++;
        pipe_append(str, n);
        pipe_append("\n", 1);
        return;
    }
    if (redir_fd >= 0 || redir_fd == -2) {
        uint64_t n = 0;
        while (str[n] != '\0')
            n++;
        redir_write(str, n);
        redir_write("\n", 1);
        return;
    }
    surf_put_line(&term, str);
}

static void put_line_num(const char *prefix, uint64_t value)
{
    if (pipe_capture || redir_fd >= 0) {
        char buf[56];
        int n = 0;
        for (const char *p = prefix; *p != '\0' && n < 40; p++)
            buf[n++] = *p;
        char dig[24];
        int d = 0;
        if (value == 0)
            dig[d++] = '0';
        while (value != 0) {
            dig[d++] = (char)('0' + value % 10);
            value /= 10;
        }
        while (d > 0)
            buf[n++] = dig[--d];
        buf[n++] = '\n';
        if (pipe_capture)
            pipe_append(buf, (uint64_t)n);
        else
            redir_write(buf, (uint64_t)n);
        return;
    }
    surf_put_line_num(&term, prefix, value);
}

/* A refusal leaves the terminal as stdout (redir_fd is still -1 until a file
 * was really opened), says why on both sides, and sets a cmd-like errorlevel. */
static int redir_refused(const char *why, const char *detail)
{
    serial_write("shell: redirect refused - ");
    serial_write(why);
    if (detail != NULL && detail[0] != '\0') {
        serial_write(" '");
        serial_write(detail);
        serial_write("'");
    }
    serial_write("\n");
    put_line("REDIRECTION REFUSEE.");
    shell_set_errorlevel(1);
    return -1;
}

/* One operator, taken out of the line: `>`, `>>`, `2>`, `2>&1`. Returns 1 when
 * one was applied, 0 when the line has none, -1 when it was refused. On success
 * `line` holds the command alone and `*len` its new length, so the dispatcher
 * that follows cannot see the operator.
 *
 * Word-based since v0.1.63, which is what lets `sort < in > out` and
 * `cmd > out 2> err` mean both ends: only the operator and its one word are
 * removed, and the rest of the line is left for the next parse. */
static int redir_step(char *line, int *len, int *out_seen, int *err_seen)
{
    int pos = -1, opstart = 0, tok = 1, is_err = 0;

    int rq = 0;
    for (int i = 0; i < *len; i++) {
        if (line[i] == '"') { rq = !rq; continue; }
        if (line[i] != '>' || rq)
            continue;
        /* A standalone `2` immediately before the operator is cmd's stderr
         * spelling. `a2> b` (a name ending in 2) stays stdout, which is the
         * reason the test is the character *before* it, not a substring. */
        if (i > 0 && line[i - 1] == '2' && (i == 1 || line[i - 2] == ' ')) {
            is_err = 1;
            opstart = i - 1;
        } else {
            opstart = i;
        }
        pos = i;
        if (i + 1 < *len && line[i + 1] == '>') {
            tok = 2;
            i++;
        }
        break;
    }
    if (pos < 0)
        return 0;

    /* Lot 20 : plusieurs redirections du meme flux sont acceptees comme dans
     * cmd : la precedente est fermee (le fichier existe deja) et la derniere
     * recoit la sortie. */
    if (is_err && *err_seen && redir_err_fd >= 0) {
        (void)vfs_close(redir_err_fd);
        redir_err_fd = -1;
    }
    if (!is_err && *out_seen && redir_fd >= 0) {
        (void)vfs_close(redir_fd);
        redir_fd = -1;
    }

    int p = pos + tok;
    while (p < *len && line[p] == ' ')
        p++;
    int end = p;
    while (end < *len && line[end] != ' ')
        end++;
    if (end == p)
        return redir_refused("missing path", NULL);
    if (end - p >= REDIR_PATH_MAX)
        return redir_refused("path too long", NULL);

    char path[REDIR_PATH_MAX];
    int plen = 0;
    for (int i = p; i < end; i++)
        path[plen++] = line[i];
    path[plen] = '\0';

    int clen = opstart;
    while (clen > 0 && line[clen - 1] == ' ')
        clen--;
    /* Lot 20 : `> fichier commande` (redirection en tete) est accepte : il ne
     * reste alors que la commande dans la ligne. */

    /* Remove the operator and its word, closing the gap. */
    int tail = end;
    while (tail < *len && line[tail] == ' ')
        tail++;
    int newlen = 0;
    for (int i = 0; i < clen; i++)
        line[newlen++] = line[i];
    /* One space where the operator was, and only when both halves survive:
     * without it `cmd > out 2>&1` became `cmd2>&1`, and the second operator's
     * `2` glued itself to the previous word and read as stdout once more. */
    if (newlen > 0 && tail < *len)
        line[newlen++] = ' ';
    for (int i = tail; i < *len; i++)
        line[newlen++] = line[i];
    line[newlen] = '\0';
    *len = newlen;

    if (is_err) {
        /* `2>&1` names the other stream instead of a file. */
        if (tok == 1 && path[0] == '&' && path[1] == '1' && path[2] == '\0') {
            redir_err_follow = 1;
            *err_seen = 1;
            serial_write("shell: redirect '2>&1' -> stdout\n");
            return 1;
        }
        uint64_t eflags = (tok == 2) ? (WC_O_RDWR | WC_O_CREAT)
                                     : (WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        int64_t fd = vfs_open_flags(path, eflags);
        if (fd < 0) {
            serial_write("shell: stderr redirect refused - cannot open '");
            serial_write(path);
            serial_write("' (");
            serial_write_signed((int)fd);
            serial_write(")\n");
            put_line("STDERR: FICHIER REFUSE.");
            shell_set_errorlevel(1);
            return -1;
        }
        if (tok == 2) {
            char scratch[32];
            while (vfs_read((int)fd, scratch, sizeof scratch) > 0)
                ;
        }
        redir_err_fd = (int)fd;
        *err_seen = 1;
        serial_write(tok == 2 ? "shell: redirect '2>>' -> " : "shell: redirect '2>' -> ");
        serial_write(path);
        serial_write(" fd ");
        serial_write_dec((uint64_t)fd);
        serial_write("\n");
        return 1;
    }

    if (0) {
        char full[96]; int fi = 0;
        if (fat_cwd_path[0] != '\0') {
            for (int i = 0; fat_cwd_path[i] && fi < 90; i++) full[fi++] = fat_cwd_path[i];
            if (fi < 90) full[fi++] = '/';
        }
        for (int i = 0; path[i] && fi < 94; i++) full[fi++] = path[i];
        full[fi] = '\0';
        int i = 0;
        while (full[i] && i < 95) { redir_fat_path[i] = full[i]; i++; }
        redir_fat_path[i] = '\0';
        redir_fat_append = (tok == 2);
        redir_fat_len = 0;
        redir_fd = -2;
        *out_seen = 1;
        serial_write("shell: redirect (fat) '");
        serial_write(tok == 2 ? ">>" : ">");
        serial_write("' -> ");
        serial_write(redir_fat_path);
        serial_write("\n");
        return 1;
    }

    uint64_t flags = WC_O_WRONLY | WC_O_CREAT;
    if (tok == 2)
        flags = WC_O_RDWR | WC_O_CREAT;
    else
        flags |= WC_O_TRUNC;

    char openbuf[96];
    const char *openpath = path;
    int cwd_drive_r = shell_cwd[0] && shell_cwd[1] == ':';
    if (volume_is_drive_path(path, NULL, NULL) || path[0] != '/' || cwd_drive_r) {
        if (shell_path(path, openbuf, sizeof openbuf) == 0)
            openpath = openbuf;
    }
    int64_t fd = vfs_open_flags(openpath, flags);
    if (fd < 0) {
        serial_write("shell: redirect refused - cannot open '");
        serial_write(path);
        serial_write("' (");
        serial_write_signed((int)fd);
        serial_write(")\n");
        put_line("REDIRECTION: FICHIER REFUSE.");
        shell_set_errorlevel(1);
        return -1;
    }

    /* `>>` has no O_APPEND in this VFS: reading the file to its end is what
     * moves the descriptor's own offset there, and it costs one small read of a
     * store that is 4 KiB per file at most. */
    if (tok == 2) {
        char scratch[32];
        while (vfs_read((int)fd, scratch, sizeof scratch) > 0)
            ;
    }

    redir_fd = (int)fd;
    *out_seen = 1;

    serial_write("shell: redirect '");
    serial_write(tok == 2 ? ">>" : ">");
    serial_write("' -> ");
    serial_write(openpath);
    serial_write(" fd ");
    serial_write_dec((uint64_t)fd);
    serial_write("\n");
    return 1;
}

/* Every operator on the line: one stdout, one stderr (cmd's own limit), in any
 * order, plus `2>&1`. A third of either kind is refused by name. */
static int redir_begin(char *line, int *len)
{
    int out_seen = 0, err_seen = 0, used = 0;


    for (int guard = 0; guard < 8; guard++) {
        int r = redir_step(line, len, &out_seen, &err_seen);
        if (r < 0)
            return -1;
        if (r == 0)
            break;
        used = 1;
    }
    return used;
}

/* Restore the terminal. A program that took the descriptor set redir_fd to -1
 * on its way out (the slot owns it then), so this closes only what is still
 * ours - the built-in path and every refusal. */
static void redir_end(void)
{
    if (redir_fd == -2) {
        redir_fd = -1;
        /* build full content: existing (if append) + buffer */
        static char outbuf[16384];
        int outlen = 0;
        if (redir_fat_append) {
            char existing[8192];
            int got = fat16_read_file_p(redir_fat_path, existing, sizeof existing);
            if (got > 0) {
                for (int i = 0; i < got && outlen < (int)sizeof outbuf - 1; i++) outbuf[outlen++] = existing[i];
            }
        }
        for (int i = 0; i < redir_fat_len && outlen < (int)sizeof outbuf - 1; i++) outbuf[outlen++] = redir_fat_buf[i];
        outbuf[outlen] = '\0';
        if (fat16_write_text(redir_fat_path, outbuf) == 0)
            serial_write("shell: redirect (fat) written\n");
        else
            serial_write("shell: redirect (fat) failed\n");
        redir_fat_len = 0;
        redir_fat_path[0] = '\0';
        return;
    }
    if (redir_fd >= 0) {
        int fd = redir_fd;
        redir_fd = -1;
        (void)vfs_close(fd);
        serial_write("shell: redirect closed fd ");
        serial_write_dec((uint64_t)fd);
        serial_write("\n");
    }
    if (redir_err_fd >= 0) {
        int fd = redir_err_fd;
        redir_err_fd = -1;
        (void)vfs_close(fd);
        serial_write("shell: stderr redirect closed fd ");
        serial_write_dec((uint64_t)fd);
        serial_write("\n");
    }
    redir_err_follow = 0;
}


/* --- `<` : a file as the program's standard input ----------------------
 * cmd's third redirection operator, and the mirror image of `>`: `sort < /tmp/a`
 * runs sort with the file's bytes as fd 0, exactly as `type /tmp/a | sort` would
 * have handed them over. The implementation is deliberately the pipe's: the
 * file is read whole, at parse time, into one kernel buffer, and the program's
 * read(0) is served out of it until it is empty (see shell_input_read and the
 * fd-0 branch in syscall.c). Nothing new crosses the ABI - a program that can
 * read a pipe can read a redirected file, because to the program they are the
 * same thing: bytes on fd 0 that end.
 *
 * The cap is the pipe's 4 KiB, for the same reason and stated the same way: a
 * read that was silently cut short would let a program report success over a
 * tail nobody handed it, so an oversized file is truncated *and says so* in a
 * named row. The store holds 4 KiB per file, which is why the cap has never
 * been reached yet; the refusal exists so that it cannot be reached quietly.
 */
/* Lot 24 : entree `<` jusqu'a 16 Mio (etait 64 Kio), tampon tas alloue a la
 * taille du fichier quand elle est connue. */
#define STD_IN_MAX 16777216
static char *std_in;
static int  std_in_cap;
static int stdin_ensure(int need)
{
    if (need <= std_in_cap)
        return 1;
    int cap = std_in_cap ? std_in_cap : 65536;
    while (cap < need && cap < STD_IN_MAX)
        cap *= 2;
    if (cap > STD_IN_MAX)
        cap = STD_IN_MAX;
    if (need > cap)
        return 0;
    char *nb = (char *)kmalloc((size_t)cap);
    if (nb == NULL)
        return 0;
    if (std_in != NULL)
        kfree(std_in);
    std_in = nb;
    std_in_cap = cap;
    return 1;
}
static int  std_in_len;
static int  std_in_pos;
/* Which process the buffer belongs to. This is not bookkeeping: since v0.1.14
 * a program launched from the prompt is *asynchronous*, so the line that
 * parsed `sort < a` returns while sort is still waiting for its first byte.
 * An ownerless buffer cleared at the end of the line would hand sort an empty
 * stdin, which is exactly what the first attempt at this did. The buffer is
 * therefore tied to the pid it was opened for: only that process reads it, and
 * it is released when that process is no longer alive (input_end() refuses to
 * clear a live owner, and shell_program_pump() clears it when the owner dies).
 * Stages of a pipeline are launched synchronously, so their owner is already
 * gone when input_end() runs. */
static int  std_in_owner;
/* And whether a `<` file is open at all. This is not the same question as "are
 * there bytes left": at the end of the file the answer must still be yes, or
 * the program's next read(0) would fall through to the blocking keyboard and
 * sleep forever instead of seeing the end-of-file its loop is waiting for.
 * Empty files are the reason the flag exists rather than `len > 0`. */
static int  std_in_open;

static int input_refused(const char *why, const char *detail)
{
    serial_write("shell: input refused - ");
    serial_write(why);
    if (detail != NULL && detail[0] != '\0') {
        serial_write(" '");
        serial_write(detail);
        serial_write("'");
    }
    serial_write("\n");
    put_line("ENTREE REDIRIGEE REFUSEE.");
    shell_set_errorlevel(1);
    return -1;
}

/* Strip one `<` and its path from `line`, read the file into std_in[].
 * Returns 1 when an input is active, 0 when the line has none, -1 when it was
 * refused. On success `line` holds the command alone, so the dispatcher that
 * follows cannot see the operator. */
static int input_begin(char *line, int *len)
{
    int pos = -1;

    int iq = 0;
    for (int i = 0; i < *len; i++) {
        if (line[i] == '"') { iq = !iq; continue; }
        if (line[i] != '<' || iq)
            continue;
        if (i + 1 < *len && line[i + 1] == '<')
            return input_refused("<< is not supported", NULL);
        if (pos >= 0)
            return input_refused("one input redirect per line", NULL);
        pos = i;
    }
    if (pos < 0)
        return 0;

    /* A `<` after a `|` would name the input of a stage that already has one,
     * and silently letting the pipe win would be a line that looks obeyed and
     * is not. Refused by name instead. */
    for (int i = 0; i < pos; i++)
        if (line[i] == '|')
            return input_refused("input redirect after a pipe", NULL);

    int p = pos + 1;
    while (p < *len && line[p] == ' ')
        p++;
    /* The path is one word, ending at the next space. That is what lets
     * `sort < in > out` mean both ends: only the `<` and its word are taken
     * out here, and the `>` that follows is left for redir_begin(). A path
     * containing a space is therefore not expressible, which is cmd's own
     * answer without quoting and is stated in the README rather than guessed. */
    int end = p;
    while (end < *len && line[end] != ' ')
        end++;
    if (end == p)
        return input_refused("missing path", NULL);
    if (end - p >= REDIR_PATH_MAX)
        return input_refused("path too long", NULL);

    char path[REDIR_PATH_MAX];
    int plen = 0;
    for (int i = p; i < end; i++)
        path[plen++] = line[i];
    path[plen] = '\0';

    int clen = pos;
    while (clen > 0 && line[clen - 1] == ' ')
        clen--;
    if (clen == 0)
        return input_refused("no command", NULL);

    /* Remove the operator and its word, close the gap, and leave the rest of
     * the command in place for the next parser. */
    int tail = end;
    while (tail < *len && line[tail] == ' ')
        tail++;
    int newlen = 0;
    for (int i = 0; i < clen; i++)
        line[newlen++] = line[i];
    for (int i = tail; i < *len; i++)
        line[newlen++] = line[i];
    line[newlen] = '\0';

    /* A second `<` while the program the first one fed is still reading would
     * change its stdin underneath it, so it is refused by name rather than
     * quietly replacing bytes a running process has not consumed yet. */
    if (std_in_owner != 0 && proc_pid_live(std_in_owner))
        return input_refused("stdin busy with another program", NULL);

    int64_t fd = vfs_open(path);
    if (fd < 0) {
        serial_write("shell: input refused - cannot open '");
        serial_write(path);
        serial_write("' (");
        serial_write_signed((int)fd);
        serial_write(")\n");
        put_line("ENTREE REDIRIGEE: FICHIER REFUSE.");
        shell_set_errorlevel(1);
        return -1;
    }

    int n = 0;
    {
        int64_t fsz = vfs_size((int)fd);
        int want = fsz > 0 ? (int)(fsz + 1) : 65536;
        if (want > STD_IN_MAX) want = STD_IN_MAX;
        if (want < 65536) want = 65536;
        if (!stdin_ensure(want)) {
            (void)vfs_close((int)fd);
            return input_refused("out of memory", NULL);
        }
    }
    for (;;) {
        if (n >= std_in_cap) {
            /* One more byte is the difference between "the file ended" and
             * "the file did not fit", and only the second one is worth a row. */
            char probe;
            if (vfs_read((int)fd, &probe, 1) > 0) {
                serial_write("shell: input truncated at ");
                serial_write_dec((uint64_t)std_in_cap);
                serial_write(" bytes\n");
                break;
            }
            break;
        }
        int got = vfs_read((int)fd, std_in + n, std_in_cap - n);
        if (got <= 0)
            break;
        n += got;
    }
    (void)vfs_close((int)fd);

    std_in_len = n;
    std_in_pos = 0;
    std_in_owner = 0;
    std_in_open = 1;

    *len = newlen;

    serial_write("shell: input '<' <- ");
    serial_write(path);
    serial_write(" (");
    serial_write_dec((uint64_t)n);
    serial_write(" bytes)\n");
    return 1;
}

/* \"No file on stdin any more\": both the end of the command and the end of a
 * refusal go through here, so the next line cannot read the previous line's
 * bytes. */
static void input_end(void)
{
    /* An asynchronous launch still owns the bytes: the line that opened the
     * file has returned, the program has not. Clearing here would be the bug
     * this function was written to avoid - the prompt closes the book while
     * the reader is on page one. The pump releases it when the owner dies. */
    if (std_in_owner != 0 && proc_pid_live(std_in_owner))
        return;
    std_in_len = 0;
    std_in_pos = 0;
    std_in_owner = 0;
    std_in_open = 0;
}

/* --- the input file, as the syscall border sees it ---------------------
 * Same shape as shell_pipe_bound/shell_pipe_read, and the same promise: these
 * never block, and they answer 0 at the end of the bytes, which is the
 * end-of-file a program's read loop already knows how to stop on. */
int shell_input_bound(void)
{
    if (!std_in_open)
        return 0;
    /* Same rule as the pipe's: only the caller that was given the bytes may
     * read them. An ownerless buffer (a built-in's line, or a pipe stage)
     * belongs to whoever is running. Note what this does *not* check: whether
     * bytes are left. At the end of the file the binding is still real, and
     * shell_input_read() answers 0 - the end-of-file - so a read loop ends
     * instead of falling through to the keyboard and sleeping. */
    if (std_in_owner != 0 && std_in_owner != proc_current_pid())
        return 0;
    return 1;
}

uint64_t shell_input_read(void *dst, uint64_t len)
{
    uint64_t left = (uint64_t)(std_in_len - std_in_pos);
    char *out = (char *)dst;

    if (len > left)
        len = left;
    for (uint64_t i = 0; i < len; i++)
        out[i] = std_in[std_in_pos + i];
    std_in_pos += (int)len;
    return len;
}

/* --- running a pipeline ------------------------------------------------
 * The parser and the runner, kept apart on purpose. The parser only decides
 * where each stage begins and ends and refuses the shapes a person cannot
 * have meant; the runner owns the two buffers, the ordering and the log rows
 * the tests read. `len` is the line's length *after* redir_begin() has taken
 * off a trailing `>` target, so `a | b > f` runs the pipeline and leaves the
 * file to the last stage, while the `>` is never seen by a stage's words. */
/* The dispatcher below is the same one the prompt and the batch reader use; a
 * pipeline stage is just another command line, so it goes through the same
 * door rather than a third copy that could drift. Declared here because the
 * parser sits above it in this file. */
static int  bat_depth;
static int  bat_exit_depth = -1;     /* EXIT /B arme pour ce niveau de script  */
static int  bat_exit_code = 0;
static int  bat_exit_req = 0;        /* EXIT /B en attente de retour (call :label) */
static char bat_goto_req[160];       /* goto demande par IF/FOR/bloc */
static int  bat_active;              /* un script s'execute (meme au niveau 0) */
static int  keep_errorlevel;          /* EXIT /B : garde son code jusqu'au prochain programme */
static int  shell_pause_wait = 0;    /* PAUSE attend une touche                */
static char more_buf[4096];
static int  more_len = 0, more_pos = 0, more_page = 0, more_pages = 1;
static int  more_wait = 0;
static int  more_total_lines = 0, more_done_lines = 0; /* lot 16 : lignes reelles */
static void more_show_lines(int want, int enter); /* pagination de MORE           */

static void run_line(char *line, int len, const char *origin);
static int bat_call_local(const char *work);
static void bat_call_label_inline(char *work);
static void bat_call_line(char *work);
static int do_type(const char *line);
static void cmd_file(int argc, const char *const *argv);
static void cmd_pemap(int argc, const char *const *argv);
static void cmd_perun(int argc, const char *const *argv);
static int pe_name_exe(const char *s);
static int pe_path_ok(const char *word, char *out, int cap);
static int shell_path(const char *in, char *out, int cap);
static int shell_is_dir(const char *path);
static int is_word(const char *line, const char *kw);

static int set_a_line(const char *w);
static int pipe_present(const char *line, int len)
{
    /* Lot 21 : `set /a N|=1` porte un | logique, ce n'est pas un tube. */
    if (set_a_line(line))
        return 0;
    int q = 0;
    for (int i = 0; i < len; i++) {
        if (line[i] == '"') { q = !q; continue; }
        if (!q && line[i] == '|')
            return 1;
    }
    return 0;
}

static int pipe_refused(const char *why)
{
    serial_write("shell: pipe refused - ");
    serial_write(why);
    serial_write("\n");
    put_line("PIPE REFUSE.");
    shell_set_errorlevel(1);
    return -1;
}

static int pipeline_run(char *line, int len)
{
    int stages = 0;

    /* Premier passage : compter les etages et refuser le vide. Aucun tableau
     * fixe n'est necessaire, donc plus de plafond a 8 etages (lot 21). */
    {
        int start = 0, quote = 0;
        for (int i = 0;; i++) {
            if (i < len && line[i] == '"') { quote = !quote; continue; }
            if (i < len && (line[i] != '|' || quote))
                continue;
            int s = start, e = i;
            while (s < e && line[s] == ' ')
                s++;
            while (e > s && line[e - 1] == ' ')
                e--;
            if (e == s)
                return pipe_refused("empty command");
            stages++;
            if (i >= len)
                break;
            start = i + 1;
        }
    }

    if (stages < 2)
        return 0;                 /* unreachable while a '|' was seen */

    serial_write("shell: pipeline ");
    serial_write_dec((uint64_t)stages);
    serial_write(" stages\n");

    pipe_running = 1;
    pipe_slot = 0;
    pipe_in = NULL;
    pipe_in_len = 0;
    pipe_in_pos = 0;
    pipe_in_bound = 0;

    int k = 0, start = 0, quote = 0;
    for (int i = 0;; i++) {
        if (i < len && line[i] == '"') { quote = !quote; continue; }
        if (i < len && (line[i] != '|' || quote))
            continue;
        int s = start, e = i;
        while (s < e && line[s] == ' ')
            s++;
        while (e > s && line[e - 1] == ' ')
            e--;
        {
        int last = (k == stages - 1);
        char cmd[PIPE_CMD_MAX];
        int clen = e - s;
        if (clen > PIPE_CMD_MAX - 1)
            clen = PIPE_CMD_MAX - 1;
        for (int q = 0; q < clen; q++)
            cmd[q] = line[s + q];
        cmd[clen] = '\0';

        pipe_bytes[pipe_slot] = 0;
        pipe_truncated = 0;

        serial_write("shell: pipe stage ");
        serial_write_dec((uint64_t)(k + 1));
        serial_write(" of ");
        serial_write_dec((uint64_t)stages);
        serial_write(": ");
        serial_write(cmd);
        serial_write("\n");

        /* Lot 20 : chaque etage a ses propres redirections et sa propre
         * entree. `< fichier` sur un etage consommateur remplace le tube
         * (comme cmd), `> fichier` sur un etage producteur ecrit dans le
         * fichier et le tube ne recoit alors rien. */
        int ilen = clen;
        int in = input_begin(cmd, &ilen);
        if (in < 0) {
            pipe_capture = 0;
            input_end();
            pipe_slot ^= 1;
        } else {
        int r = redir_begin(cmd, &ilen);
        if (r < 0) {
            input_end();
            redir_end();
            pipe_capture = 0;
            pipe_slot ^= 1;
        } else {
        int stage_redirected = (redir_fd >= 0 || redir_fd == -2);
        pipe_capture = !last && !stage_redirected;

        if (k > 0 && in == 0) {
            pipe_in = pipe_buf[pipe_slot ^ 1];
            pipe_in_len = pipe_bytes[pipe_slot ^ 1];
            pipe_in_pos = 0;
            pipe_in_bound = 1;
        } else {
            pipe_in = NULL;
            pipe_in_len = 0;
            pipe_in_pos = 0;
            pipe_in_bound = 0;
        }

        if (is_word(cmd, "call")) {
            if (bat_call_local(cmd))
                bat_call_label_inline(cmd);
            else
                bat_call_line(cmd);
        } else if (is_word(cmd, "type"))
            (void)do_type(cmd);
        else
            run_line(cmd, ilen, "from a pipe");

        redir_end();
        input_end();
        pipe_capture = 0;
        if (!last) {
            serial_write("shell: pipe carried ");
            serial_write_dec(pipe_bytes[pipe_slot]);
            serial_write(" bytes\n");
        }
        pipe_slot ^= 1;
        }
        }
        }
        k++;
        if (i >= len)
            break;
        start = i + 1;
    }

    pipe_in_bound = 0;
    pipe_in = NULL;
    pipe_in_len = 0;
    pipe_in_pos = 0;
    pipe_running = 0;
    for (int b = 0; b < 2; b++) {
        if (pipe_buf[b] != NULL) {
            kfree(pipe_buf[b]);
            pipe_buf[b] = NULL;
        }
        pipe_cap[b] = 0;
        pipe_bytes[b] = 0;
    }
    serial_write("shell: pipeline done\n");
    return 1;
}

/* --- commands --------------------------------------------------------- */

static void cmd_help(void)
{
    put_line(tr("commandes"));
    put_line("  HELP           CETTE LISTE");
    put_line("  COLOR [AB]     COULEUR (EX: COLOR 0A)");
    put_line("  TITLE <T>      TITRE DE LA FENETRE");
    put_line("  VER            VERSION");
    put_line("  TREE [CHEMIN]  ARBORESCENCE");
    put_line("  IPCONFIG       RESEAU SIMULE");
    put_line("  PING <HOTE>    TEST RESEAU SIMULE");
    put_line("  BEEP [HZ] [MS] JOUE UN BIP VIA SOUND BLASTER 16");
    put_line("  ABOUT          VERSION ET UPTIME");
    put_line("  CLEAR          EFFACE L'ECRAN");
    put_line("  BAT <NOM>      EXECUTE /TMP/<NOM>.BAT");
    put_line("  SET [N=V]      DEFINIT OU LISTE UNE VARIABLE DE SESSION");
    put_line("  TYPE <CHEMIN>  AFFICHE UN FICHIER DU STOCKAGE OU DE L'ARCHIVE");
    put_line("  FILE <CHEMIN>  INSPECTE UN .EXE (PE) OU UN ELF");
    put_line("  FETCH <CHEMIN> NAVIGUE : GET <CHEMIN> -> /NET/FETCHED");
    put_line("  HTTPS <CHEMIN> COMME FETCH, MAIS CHIFFRE EN TLS 1.2");
    put_line("  DIR [CHEMIN]   LISTE LE STOCKAGE PUIS L'ARCHIVE");
    put_line("  CD <DOSSIER>   CHANGE DE DOSSIER (CWD REEL)");
    put_line("  MD <DOSSIER>   CREE UN DOSSIER");
    put_line("  RD <DOSSIER>   SUPPRIME UN DOSSIER VIDE");
    put_line("  COPY <A> <B>   COPIE UN FICHIER (ECRASE LA DESTINATION)");
    put_line("  DEL <CHEMIN>   SUPPRIME UN FICHIER ECRIVABLE");
    put_line("  REN <A> <B>    RENOMME UN FICHIER ECRIVABLE");
    put_line("  MOVE <A> <B>   DEPLACE (ECRASE LA DESTINATION, COMME CMD)");
    put_line("  START <PROG>   LANCE UN PROGRAMME /BIN OU UN FICHIER");
    put_line("  TASKLIST       LISTE TOUS LES PROCESSUS (PID, PPID, ETAT, MEM, CPU)");
    put_line("  TASKKILL /PID N TERMINE UN PROCESSUS");
    put_line("  RENICE PID PRIO  PRIORITE -5..7 (PLUS PETIT = PLUS FORT)");
    put_line("  KSTACK [PID]   PILES NOYAU PAR TACHE (BASE, SOMMET, PIC, CANARI)");
    put_line("  KSTACKFAULT PID  TEST: CORROMPT LE CANARI, LE NOYAU TUE LA TACHE");
    put_line("  DMESG          RELIT LE JOURNAL DE DEMARRAGE DU NOYAU");
    put_line("  ERRLOG [CLEAR] LIT OU VIDE LE JOURNAL D'ERREURS NOYAU");
    put_line("  SETLOCAL       SAUVEGARDE ENV + DOSSIER COURANT");
    put_line("  ENDLOCAL       RESTAURE LE SETLOCAL");
    put_line("  POWERSHELL     MODE POWERSHELL (GET-HELP POUR LA LISTE)");
    put_line("  A | B          ENVOIE LA SORTIE DE A DANS L'ENTREE DE B");
    put_line("  - PROGRAMMES DANS /BIN -");
    put_line("  LS             LISTE L'INITRD");
    put_line("  CAT <FICHIER>  AFFICHE UN FICHIER");
    put_line("  ECHO <MOTS>    RENVOIE SES ARGUMENTS");
    put_line("  HELLO          UN PROGRAMME QUI PARLE EN RING 3");
    put_line("  MOTD           LIT /ETC/MOTD VIA LE VFS");
    put_line("  WHOAMI         MON PID - ON NE TUE PAS PID 1");
    put_line("  REAPER         ENFANT, KILL, WAIT - DANS CET ORDRE");
    put_line("  SAVE           ECRIT OU LIT UN FICHIER DANS /TMP");
    put_line("  COPY <A> <B>   DUPLIE UN FICHIER OCTET PAR OCTET");
    put_line("  FC <A> <B>     COMPARE DEUX FICHIERS (COMME CMD)");
    put_line("  FIND /I /N <CH> <F>  CHERCHE UN TEXTE (COMME CMD)");
    put_line("  FINDSTR [/I] [/N] [/V] <CH> [F]  FILTRE UN FICHIER OU UN TUBE");
    put_line("  SORT /R <F>   TRIE LES LIGNES DUN FICHIER (COMME CMD)");
    put_line("  CERTUTIL -HASHFILE <F>  EMPREINTE SHA256 DUN FICHIER (COMME CMD)");
    put_line("  WHERE <NOM>    MONTRE LE CHEMIN DUN PROGRAMME (COMME CMD)");
    put_line("  DATE [/T]      MONTRE LA DATE DU CMOS (COMME CMD)");
    put_line("  TIME [/T]      MONTRE LHEURE DU CMOS (COMME CMD)");
    put_line("  %DATE% %TIME%  DONNES PAR LHORLOGE A CHAQUE FOIS (CMD)");
    put_line("  %ERRORLEVEL% CODE DU DERNIER PROGRAMME (CMD)");
    put_line("  IF <COND> <CMD> BRANCHE (==, EXIST, ERRORLEVEL)");
    put_line("  FOR %I IN (A B) DO <CMD>  BOUCLE SUR DES VALEURS");
    put_line("  GOTO <LABEL>   SAUTE A :<LABEL> (DANS UN SCRIPT)");
    put_line("  NOTE <NOM>     EDITE /TMP/<NOM> (OU <NOM>.TXT)");
    put_line("  VIEW <FICHIER> AFFICHE UN FICHIER EN COULEUR");
    put_line("  PKG            MONTRE LA PAGE RECUPEREE /NET/FETCHED");
    put_line("  BROWSER        BARRE D'ADRESSE + LA PAGE RECUPEREE");
    put_line("  UNZIP <A> <D>  DECOMPRESSE UNE ARCHIVE STOCKEE DANS <D>");
    put_line("  IMGVIEW <F>    AFFICHE UN BITMAP 24 BITS DANS LA FENETRE");
    put_line("CE QUE TU LANCES ICI EST UN PROCESSUS: PID REEL,");
    /* The shell's pid is printed as the number the table holds, not as a "1"
     * written into this file: the claim on the screen is then whatever the
     * kernel actually did, and a boot that handed pid 1 to somebody else
     * shows up as a different number instead of a lie. */
    put_line_num("PARENT = LE SHELL, PID ", (uint64_t)proc_shell_pid());
}

/* --- a program's own window ------------------------------------------
 * A launched program gets a surface of its own, bound to the pid the shell was
 * handed. The console router below sends a *running* program's write(1) bytes
 * into that surface instead of the shared terminal, so the program truly owns
 * its window: the compositor paints it, the user drags / minimises / closes it,
 * and it stays on screen after the process is reaped — showing the exit code the
 * process left and its final output — until the user closes it. A program's own
 * children (a reaper's bell) were never launched by a click or a word, so their
 * output still lands in the terminal: that is the honest edge of "a launched
 * program gets a window", not "every process does".
 *
 * A bound pid is collision-proof because pids are never reused (proc.c's
 * next_pid only climbs), so a window can key itself to one forever. */
#define SHELL_PROG_MAX 6

struct program {
    int      used;           /* slot holds a window (live or finished)   */
    int      live;           /* 1 while its process still owns a CPU     */
    int      finished;       /* 1 once the process stopped               */
    int      pid;
    int      exit_code;
    uint64_t bytes;          /* output routed to this window (the claim) */
    uint64_t out_bytes;      /* bytes that really reached out_fd. Separate from
                              * `bytes` since stderr can keep a window while
                              * stdout is redirected: the close row must count
                              * what the file holds, not what was painted. */
    int      routed_logged;  /* emit "wm: routed output" only once       */
    int      screen_logged;  /* emit "wm: screen cleared" only once. A program
                              * that repaints says it every keystroke, and a log
                              * line per frame would bury the one fact worth
                              * knowing: that \f reaches a window at all.        */
    int      color_logged;   /* emit "wm: colour" only once, on the same rule:
                              * the fact worth testing is that FS+digit was
                              * *parsed* by the kernel, not that a program wrote
                              * a byte — the serial port already knows about the
                              * byte, and CI would grep that just as easily.     */
    int      image_logged;   /* emit "wm: image ... pid" once per picture size:
                              * a program that repaints a picture every frame
                              * would otherwise bury the log in one line per
                              * frame, and the fact worth testing is that a whole
                              * RGB24 record was received and can be blitted. A
                              * new size (page raster then a photo) is a new fact
                              * and is logged again.                                */
    int      image_w, image_h; /* last logged picture dimensions           */
    int      out_fd;         /* redirect target for write(1), -1 = window/term  */
    /* stderr, since v0.1.64: its own file, or stdout's sink when `2>&1`
     * merged them. `err_to_out` without a file is the merge case and lands
     * where write(1) would have gone. */
    int      err_fd;         /* redirect target for write(2), -1 = console   */
    int      err_to_out;     /* 1 = 2>&1: stderr follows stdout             */
    int      err_logged;     /* emit "wm: stderr redirected" once           */
    uint64_t err_bytes;      /* bytes that went to err_fd (the claim)       */
    char     name[PROC_NAME_MAX];
    struct surface s;
};

static struct program prog[SHELL_PROG_MAX];

/* Programs this shell started, for TASKLIST and PowerShell's Get-Process.
 * proc.c does not expose its table, but every user-facing launch goes through
 * launch() here, so this is the honest list of children the shell can see. */
#define SHELL_CHILD_MAX 8
static struct shell_child {
    int  pid;
    char name[20];
} shell_children[SHELL_CHILD_MAX];
static int shell_child_count;

static void track_child(int pid, const char *name)
{
    for (int i = 0; i < shell_child_count; i++)
        if (shell_children[i].pid == pid)
            return;
    if (shell_child_count >= SHELL_CHILD_MAX)
        return;
    shell_children[shell_child_count].pid = pid;
    int n = 0;
    while (name[n] != '\0' && n < 19)
        shell_children[shell_child_count].name[n] = name[n], n++;
    shell_children[shell_child_count].name[n] = '\0';
    shell_child_count++;
}

static struct program *program_for_pid(int pid)
{
    if (pid <= 0)
        return NULL;
    for (int i = 0; i < SHELL_PROG_MAX; i++)
        if (prog[i].used && prog[i].live && prog[i].pid == pid)
            return &prog[i];
    return NULL;
}

/* A hex digit as its value, or -1. The WW HH header is four of them. */
static int hexval(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Feed one byte to the picture engine (see RASTER_ESC). Returns 1 when the byte
 * belonged to a record and the caller must not treat it as text, 0 to fall
 * through to the row parser. The whole point is that once a record is open its
 * bytes are RGB24 and nothing else: a 0x0A in the middle of a pixel is a green
 * value, not a newline, so this branch runs before every other rule in
 * surf_write. */
static int hex4(const char *h)
{
    return (((unsigned char)h[0] * 16 + (unsigned char)h[1]) * 16
             + (unsigned char)h[2]) * 16 + (unsigned char)h[3];
}

static void surf_dirty_rect(struct surface *s, int x, int y, int w, int h)
{
    if (s->rdmg_full)
        return;
    if (s->rdmg_n < (int)(sizeof s->rdmg / sizeof s->rdmg[0])) {
        s->rdmg[s->rdmg_n][0] = x;
        s->rdmg[s->rdmg_n][1] = y;
        s->rdmg[s->rdmg_n][2] = w;
        s->rdmg[s->rdmg_n][3] = h;
        s->rdmg_n++;
    } else {
        s->rdmg_full = 1;              /* too many boxes: repaint it all */
        s->rdmg_n = 0;
    }
}

static void raster_done_full(struct surface *s)
{
    if (s->rincoming != NULL) {
        if (s->raster != NULL)
            kfree(s->raster);
        s->raster = s->rincoming;
        s->rincoming = NULL;
        s->rw = s->rinc_w;
        s->rh = s->rinc_h;
        s->rdmg_full = 1;
        s->rdmg_n = 0;
    }
    s->rstage = 0;
    s->rpart = 0;
    s->saw_image = 1;
    s->dirty = 1;
}

static void raster_done_partial(struct surface *s)
{
    if (s->raster != NULL && s->rpw > 0 && s->rph > 0)
        surf_dirty_rect(s, s->rpx, s->rpy, s->rpw, s->rph);
    s->rstage = 0;
    s->rpart = 0;
    s->dirty = 1;
}

static int raster_feed(struct surface *s, char c)
{
    if (s->rstage == 4) {
        /* Three bytes make one pixel; a partial pixel waits for the next write,
         * which is why rpix is on the surface and not on the stack. */
        s->rpix[s->rpixn++] = (uint8_t)c;
        if (s->rpixn == 3) {
            s->rpixn = 0;
            uint32_t rgb = gfx_rgb(s->rpix[0], s->rpix[1], s->rpix[2]);
            if (s->rpart) {
                if (s->raster != NULL && s->rcnt < s->rwant) {
                    int row = s->rcnt / s->rpw, col = s->rcnt % s->rpw;
                    s->raster[(s->rpy + row) * s->rw + s->rpx + col] = rgb;
                }
                s->rcnt++;
            } else if (s->rincoming != NULL && s->rcnt < s->rwant) {
                s->rincoming[s->rcnt++] = rgb;
            }
            if (s->rcnt >= s->rwant) {
                if (s->rpart) raster_done_partial(s);
                else raster_done_full(s);
            }
        }
        return 1;
    }
    if (s->rstage == 3) {
        int v = hexval(c);
        if (v < 0) {                       /* a broken header: drop the record */
            s->rstage = 0;
            s->rhn = 0;
            s->rpart = 0;
            return 1;
        }
        s->rhex[s->rhn++] = (char)v;
        int need = s->rpart ? 16 : (s->rwide ? 8 : 4);
        if (s->rhn == need) {
            s->rhn = 0;
            if (s->rpart) {
                int x = hex4(s->rhex), y = hex4(s->rhex + 4);
                int w = hex4(s->rhex + 8), h = hex4(s->rhex + 12);
                if (w < 1 || h < 1 || w > RASTER_MAX_W || h > RASTER_MAX_H ||
                    s->raster == NULL || x + w > s->rw || y + h > s->rh) {
                    s->rstage = 0;         /* no base or out of bounds: drop */
                    s->rpart = 0;
                    return 1;
                }
                s->rpx = x; s->rpy = y; s->rpw = w; s->rph = h;
                s->rcnt = 0;
                s->rwant = w * h;
                s->rpixn = 0;
                s->rstage = 4;
                return 1;
            }
            int w, h;
            if (s->rwide) {
                w = hex4(s->rhex);
                h = hex4(s->rhex + 4);
            } else {
                w = (unsigned char)s->rhex[0] * 16 + (unsigned char)s->rhex[1];
                h = (unsigned char)s->rhex[2] * 16 + (unsigned char)s->rhex[3];
            }
            if (w < 1 || h < 1 || w > RASTER_MAX_W || h > RASTER_MAX_H) {
                s->rstage = 0;             /* empty or too big: refuse */
                return 1;
            }
            uint32_t *buf = kmalloc((size_t)w * h * sizeof(uint32_t));
            if (buf == NULL) {
                s->rstage = 0;             /* no room: the picture just doesn't come */
                return 1;
            }
            if (s->rincoming != NULL) {
                kfree(s->rincoming);
                s->rincoming = NULL;
            }
            s->rincoming = buf;
            s->rinc_w = w;
            s->rinc_h = h;
            s->rcnt = 0;
            s->rwant = w * h;
            s->rpixn = 0;
            s->rstage = 4;
        }
        return 1;
    }
    if (s->rstage == 1) {
        if (c == 'S') { s->rwide = 1; s->rpart = 0; s->rstage = 3; }
        else if (c == 'R') { s->rwide = 0; s->rpart = 0; s->rstage = 3; }
        else if (c == 'P') { s->rwide = 0; s->rpart = 1; s->rstage = 3; }
        else s->rstage = 0;
        return 1;                          /* RS and its follower are no glyphs */
    }
    if (c == RASTER_ESC) {
        s->rstage = 1;
        return 1;
    }
    return 0;
}

/* Assemble a chunk of output into a surface's rows. Bytes arrive in whatever
 * sizes the program chose — half a line, a whole file, forty at a time — so a
 * pending row fills until a newline or a full line forces it out. */
static void surf_write(struct surface *s, const char *data, uint64_t len)
{
    for (uint64_t i = 0; i < len; i++) {
        /* Bulk pixel path: while a raster record is open, consume whole RGB
         * triples straight from the write buffer instead of paying the text
         * state machine for every byte. This is what lets a 640x480 frame
         * arrive in one syscall without 900k parser steps. */
        if (s->rstage == 4 && s->rpixn == 0 &&
            (s->rincoming != NULL || (s->rpart && s->raster != NULL))) {
            const unsigned char *p = (const unsigned char *)data + i;
            uint64_t left = len - i;
            if (s->rpart) {
                while (left >= 3 && s->rcnt < s->rwant) {
                    int row = s->rcnt / s->rpw, col = s->rcnt % s->rpw;
                    s->raster[(s->rpy + row) * s->rw + s->rpx + col] =
                        ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
                    s->rcnt++;
                    p += 3; left -= 3;
                }
            } else {
                while (left >= 3 && s->rcnt < s->rwant) {
                    s->rincoming[s->rcnt++] = ((uint32_t)p[0] << 16)
                                            | ((uint32_t)p[1] << 8) | p[2];
                    p += 3; left -= 3;
                }
            }
            i = len - left - 1;             /* loop ++ lands on the next byte */
            if (s->rcnt >= s->rwant) {
                if (s->rpart) raster_done_partial(s);
                else raster_done_full(s);
            }
            if (left == 0) return;
            continue;
        }
        char c = data[i];
        if (raster_feed(s, c))
            continue;
        if (c == '\r')
            continue;
        if (c == '\b') {
            /* Backspace moves the pending line cursor one cell left, across
             * wrapped rows too. This is what the /bin/sh line editor uses to
             * redraw a line after an edit in the middle. */
            if (s->pending_len > 0) {
                s->pending_len--;
                surf_pending_render(s);
            }
            continue;
        }
        if (s->awaiting_attr) {
            /* The byte after FS names the pen. Anything else is not a colour
             * request, so it is dropped rather than painted: a stray FS must
             * not eat a glyph, and a digit out of range must not index past the
             * palette. `awaiting_attr` is a flag and not a two-byte window
             * because writes arrive in whatever sizes the program chose — FS at
             * the end of one buffer and its digit at the start of the next is
             * the normal case, not a corner. */
            s->awaiting_attr = 0;
            if (c >= '0' && c < '0' + COLOR_PALETTE) {
                s->fg = c - '0';
                s->saw_color = 1;
            }
            continue;
        }
        if (c == COLOR_ESC) {
            s->awaiting_attr = 1;
            continue;
        }
        if (c == '\f') {
            /* Form feed means "this is a screen, not another line". A program
             * that draws a whole frame — an editor, a viewer, a status panel —
             * would otherwise have to watch its own output scroll off a
             * scrollback it never asked for, one repaint at a time. Clearing on
             * \f is the smallest thing that turns an append-only surface into a
             * canvas, and it needs no syscall because the byte is already on
             * the wire the program is writing to. */
            surf_clear(s);
            continue;
        }
        if (c == '\n') {
            surf_pending_commit(s);
            continue;
        }
        if (s->pending_len == 0 && s->pending_shown == 0)
            s->pending_row = s->next_row;
        if (s->pending_len >= SURF_PENDING_MAX - 1)
            surf_pending_commit(s);
        s->pending_attr[s->pending_len] = (uint8_t)s->fg;
        s->pending[s->pending_len++] = c;
        surf_pending_render(s);
    }
    /* A surface that shows a raster picture ignores its text grid, so log
     * lines written by a graphics program (browser, games) must not mark the
     * window dirty: that would turn every small picture patch into a full
     * window repaint. Text surfaces keep the old behaviour. */
    if (s->raster == NULL)
        s->dirty = 1;
}

/* The one console sink the kernel calls for a program's write(1)/write(2). It
 * decides by *whose* bytes these are: proc_current_pid() is that program while
 * it owns the CPU, so they go to its window; when the writer is the shell, a
 * boot demo, or an un-launched child, they go to the terminal instead. The
 * serial port has already received every byte before this is ever reached (see
 * vfs.c), so routing changes only what a human sees, never what CI greps. */
/* Paint a program's bytes into its own window: the routed-output row (once),
 * the byte count, the one-shot rows for a clear/colour/image, and the surface
 * write itself. Split out of console_router() when stderr arrived, because
 * "stderr with no file of its own" means exactly this and a second copy of the
 * block would be two answers about where a window's text goes. */
static void program_paint(struct program *pr, const char *data, uint64_t len)
{
    {
        if (!pr->routed_logged) {
            pr->routed_logged = 1;
            serial_write("wm: routed output pid ");
            serial_write_dec((uint64_t)pr->pid);
            serial_write("\n");
        }
        pr->bytes += len;
        if (!pr->screen_logged) {
            for (uint64_t i = 0; i < len; i++) {
                if (data[i] != '\f')
                    continue;
                pr->screen_logged = 1;
                serial_write("wm: screen cleared pid ");
                serial_write_dec((uint64_t)pr->pid);
                serial_write("\n");
                break;
            }
        }
        surf_write(&pr->s, data, len);
        /* Read from the surface and not from `data`: this line is the kernel
         * saying it moved a pen, and only the parser knows whether the byte it
         * was given was the start of a request or the whole of one. */
        if (pr->s.saw_color && !pr->color_logged) {
            pr->s.saw_color = 0;
            pr->color_logged = 1;
            serial_write("wm: colour pid ");
            serial_write_dec((uint64_t)pr->pid);
            serial_write("\n");
        }
        /* The same once-per-window rule, for a picture that arrived whole: the
         * kernel saying the RGB24 record closed and can be blitted, keyed to the
         * dimensions it parsed rather than the ones the program claims, so the
         * line is a fact about what landed in the buffer. */
        if (pr->s.saw_image) {
            pr->s.saw_image = 0;
            if (!pr->image_logged || pr->s.rw != pr->image_w ||
                pr->s.rh != pr->image_h) {
            pr->image_logged = 1;
            pr->image_w = pr->s.rw;
            pr->image_h = pr->s.rh;
            serial_write("wm: image ");
            serial_write_dec((uint64_t)pr->s.rw);
            serial_write("x");
            serial_write_dec((uint64_t)pr->s.rh);
            serial_write(" pid ");
            serial_write_dec((uint64_t)pr->pid);
            serial_write("\n");
            }
        }
    }
}

static void console_router(int fd, const char *data, uint64_t len)
{
    struct program *pr = program_for_pid(proc_current_pid());

    /* --- stderr, and where it goes (v0.1.64) -----------------------------
     * Three answers, in cmd's order: its own file if `2>` named one; stdout's
     * sink if `2>&1` merged the streams; otherwise the console the program is
     * attached to. That last word matters - "the console", not "stdout's
     * file": `cat nope > out` must leave the error on the screen and the file
     * empty, or the two streams are one stream with extra steps. */
    if (fd == STDERR_FILENO) {
        if (pr != NULL && pr->err_fd >= 0) {
            pr->err_bytes += len;
            if (!pr->err_logged) {
                pr->err_logged = 1;
                serial_write("wm: stderr redirected pid ");
                serial_write_dec((uint64_t)pr->pid);
                serial_write("\n");
            }
            (void)vfs_write(pr->err_fd, data, len);
            return;
        }
        if (pr == NULL && redir_err_fd >= 0) {
            (void)vfs_write(redir_err_fd, data, len);
            return;
        }
        if (!(pr != NULL ? pr->err_to_out : redir_err_follow)) {
            if (pr != NULL)
                program_paint(pr, data, len);
            else
                surf_write(&term, data, len);
            return;
        }
        /* merged: fall through and be handled exactly as stdout would be. */
    }

    /* _popen (lot 0.1.764): the child process's stdout lands in the Win32
     * pipe its parent will read through the handle CreatePipe handed out. */
    if (popen_sink >= 0) {
        win32_pipe_feed(popen_sink, data, (uint64_t)len);
        return;
    }

    /* A pipeline stage's stdout is kept, not painted: whichever buffer is the
     * current capture owns every byte until the stage returns. Checked before
     * the window lookup on purpose - a stage has no window, and this is the
     * only thing that decides where its text goes. */
    if (pipe_capture) {
        pipe_append(data, len);
        return;
    }

    if (pr != NULL) {
        /* A redirected program has no surface to paint: its write(1) bytes go
         * into the file the shell opened, and the serial port already received
         * them from vfs_write(1) before this sink was called, so CI still sees
         * that the program really ran. */
        if (pr->out_fd >= 0) {
            pr->out_bytes += len;
            if (!pr->routed_logged) {
                pr->routed_logged = 1;
                serial_write("wm: redirected output pid ");
                serial_write_dec((uint64_t)pr->pid);
                serial_write("\n");
            }
            (void)vfs_write(pr->out_fd, data, len);
            return;
        }
        program_paint(pr, data, len);
        return;
    }
    /* The last stage of `a | b > file` has no window slot (it was never given
     * one - a pipeline stage is not a window), so a redirect on the tail of a
     * pipeline lands here. The serial port already has the bytes; this is what
     * puts them in the file the shell opened for it. */
    if (redir_fd >= 0) {
        (void)vfs_write(redir_fd, data, len);
        return;
    }
    surf_write(&term, data, len);
}

/* Claim a surface for a just-launched program. Returns its slot (which becomes
 * the window's content id) or -1 when all six hold windows nobody has closed
 * yet — in which case the launch still runs, its output just falls back to the
 * terminal rather than being silently dropped. */
/* Hand the descriptor opened by `redir_begin` to a just-launched program. The
 * slot owns it from here: console_router() writes the program's bytes into the
 * file instead of the window surface, no desktop window is opened, and
 * shell_program_pump() closes the descriptor when the process is finalised. */
static void shell_program_redirect(int slot, int fd)
{
    if (slot >= 0 && slot < SHELL_PROG_MAX)
        prog[slot].out_fd = fd;
}

/* The stderr half of the same handover. A program with only `2>` keeps its
 * window (stdout is still the screen); a program with both has neither, and
 * the two descriptors are closed by the pump when it is reaped. */
static void shell_program_redirect_err(int slot, int fd)
{
    if (slot >= 0 && slot < SHELL_PROG_MAX)
        prog[slot].err_fd = fd;
}

static void shell_program_merge_stderr(int slot)
{
    if (slot >= 0 && slot < SHELL_PROG_MAX)
        prog[slot].err_to_out = 1;
}

int shell_program_open(const char *name, int pid)
{
    for (int i = 0; i < SHELL_PROG_MAX; i++) {
        struct program *pr = &prog[i];
        if (pr->used)
            continue;
        pr->used = 1;
        pr->live = 1;
        pr->finished = 0;
        pr->pid = pid;
        pr->exit_code = 0;
        pr->bytes = 0;
        pr->out_bytes = 0;
        pr->routed_logged = 0;
        pr->screen_logged = 0;
        pr->color_logged = 0;
        pr->image_logged = 0;
        pr->image_w = 0;
        pr->image_h = 0;
        pr->out_fd = -1;
        pr->err_fd = -1;
        pr->err_to_out = 0;
        pr->err_logged = 0;
        pr->err_bytes = 0;
        int n = 0;
        for (; name[n] != '\0' && n + 1 < PROC_NAME_MAX; n++)
            pr->name[n] = name[n];
        pr->name[n] = '\0';
        surf_clear(&pr->s);
        /* The pen is reset here and not in surf_clear: a slot can be recycled
         * from a closed highlighter to a plain program, and a fresh window must
         * start in the default ink even if its tenant never names a colour. A
         * live program's own \f keeps the pen, because that clear is one frame
         * of a running painting, not the birth of a window. */
        pr->s.fg = 0;
        pr->s.awaiting_attr = 0;
        pr->s.saw_color = 0;
        pr->s.dirty = 0;          /* opening a window is not new output */
        return i;
    }
    return -1;
}

/* Once per desktop frame: a window bound to a pid that has stopped owning a CPU
 * is finished. Read the exit code by that never-reused pid, say so on the serial
 * line the tests grep, and leave the window open showing "EXIT n" under its
 * output. Closing it stays the user's decision, not the kernel's. */
void shell_program_pump(void)
{
    /* Release a `<` file whose reader has died. input_end() deliberately
     * refuses to free a buffer a live process still owns, so the release has
     * to happen where the death is noticed - here, once per frame. */
    if (std_in_owner != 0 && !proc_pid_live(std_in_owner))
        input_end();

    for (int i = 0; i < SHELL_PROG_MAX; i++) {
        struct program *pr = &prog[i];
        if (!pr->used || !pr->live)
            continue;
        if (proc_pid_live(pr->pid))
            continue;

        pr->live = 0;
        pr->finished = 1;
        int code = 0;
        if (proc_exit_status(pr->pid, &code) == 0)
            pr->exit_code = code;

        /* A stderr file closes on its own: a program can keep its window (only
         * `2>` was redirected) and the error file still has to be given back.
         * The row names the fd, the pid, the code and the bytes that reached
         * it, which is the claim a test can check without trusting the file. */
        if (pr->err_fd >= 0) {
            int efd = pr->err_fd;
            pr->err_fd = -1;
            (void)vfs_close(efd);
            serial_write("shell: stderr redirect closed fd ");
            serial_write_dec((uint64_t)efd);
            serial_write(" pid ");
            serial_write_dec((uint64_t)pr->pid);
            serial_write(" code ");
            serial_write_signed(pr->exit_code);
            serial_write(" bytes ");
            serial_write_dec(pr->err_bytes);
            serial_write("\n");
        }

        /* A redirected program has no window to leave open, so its descriptor
         * is closed and its slot freed here. The row carries the fd, the pid,
         * the code and the bytes: proof that the file was written and that the
         * eight-slot table got the descriptor back. */
        if (pr->out_fd >= 0) {
            int fd = pr->out_fd;
            pr->out_fd = -1;
            (void)vfs_close(fd);
            serial_write("shell: redirect closed fd ");
            serial_write_dec((uint64_t)fd);
            serial_write(" pid ");
            serial_write_dec((uint64_t)pr->pid);
            serial_write(" code ");
            serial_write_signed(pr->exit_code);
            serial_write(" bytes ");
            serial_write_dec(pr->out_bytes);
            serial_write("\n");
            shell_program_close(i);
            continue;
        }

        serial_write("wm: program window pid ");
        serial_write_dec((uint64_t)pr->pid);
        serial_write(" finished code ");
        serial_write_signed(pr->exit_code);
        serial_write(", ");
        serial_write_dec(pr->bytes);
        serial_write(" bytes\n");

        surf_put_exit(&pr->s, pr->exit_code);
    }
}

const char *shell_program_name(int slot)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return "";
    return prog[slot].name;
}

int shell_program_live(int slot)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return 0;
    return prog[slot].live;
}

int shell_program_exit_code(int slot)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return 0;
    return prog[slot].exit_code;
}

/* Any program surface changed since it was last painted — the reason a running
 * program's window repaints on its own, exactly as the terminal does. */
int shell_program_dirty_any(void)
{
    for (int i = 0; i < SHELL_PROG_MAX; i++)
        if (prog[i].used && prog[i].s.dirty)
            return 1;
    return 0;
}

/* Whether *this* program's surface changed since it was last painted. The
 * compositor uses it to damage only the window whose text moved, rather than
 * repainting the whole desktop because some program somewhere produced output.
 * 0 for a free or out-of-range slot, so a window bound to a stale slot is safe. */
int shell_program_dirty_slot(int slot)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return 0;
    return prog[slot].s.dirty;
}

/* Dirty raster rectangles of this slot, in raster pixels (4 ints per rect:
 * x, y, w, h). Returns the count, 0 when the change is not a picture patch
 * (text output) and the caller must damage the whole window as before. */
int shell_program_damage_rects(int slot, int *out, int max)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used || out == NULL || max < 1)
        return 0;
    struct surface *s = &prog[slot].s;
    if (s->rdmg_full) {
        if (s->rw <= 0 || s->rh <= 0)
            return 0;
        out[0] = 0; out[1] = 0; out[2] = s->rw; out[3] = s->rh;
        return 1;
    }
    int n = s->rdmg_n;
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++) {
        out[i * 4 + 0] = s->rdmg[i][0];
        out[i * 4 + 1] = s->rdmg[i][1];
        out[i * 4 + 2] = s->rdmg[i][2];
        out[i * 4 + 3] = s->rdmg[i][3];
    }
    return n;
}

/* Map a raster rectangle to the screen rectangle surf_draw_ex() will paint it
 * in, using the same geometry: fullscreen stretch or integer scale centred in
 * the body. Returns 1 and fills ox/oy/ow/oh, 0 when there is nothing to map. */
int shell_program_map_rect(int slot, int x, int y, int width, int height, int fill,
                           int rx, int ry, int rw, int rh,
                           int *ox, int *oy, int *ow, int *oh)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return 0;
    const struct surface *s = &prog[slot].s;
    if (s->raster == NULL || s->rw <= 0 || s->rh <= 0)
        return 0;
    int rows = s->grid_rows > 0 ? s->grid_rows : SHELL_ROWS;
    int last_row = -1;
    for (int r = 0; r < rows; r++)
        if (s->rows[r][0] != '\0')
            last_row = r;
    int text_h = (last_row + 1) * LINE_H + 4;
    int avail_w = width > 0 ? width : s->rw;
    int avail_h = height > 0 ? height - text_h : s->rh;
    if (fill && height > 0)
        avail_h = height;
    if (avail_h < 8)
        avail_h = s->rh;
    if (fill && avail_w > 0 && avail_h > 0) {
        int x0 = x + rx * avail_w / s->rw;
        int y0 = y + ry * avail_h / s->rh;
        int x1 = x + (rx + rw) * avail_w / s->rw;
        int y1 = y + (ry + rh) * avail_h / s->rh;
        if (x1 <= x0 || y1 <= y0)
            return 0;
        *ox = x0; *oy = y0; *ow = x1 - x0; *oh = y1 - y0;
        return 1;
    }
    int sx = avail_w / s->rw;
    int sy = avail_h / s->rh;
    int scale = sx < sy ? sx : sy;
    if (scale < 1)
        scale = 1;
    if (scale > 8)
        scale = 8;
    int dw = s->rw * scale, dh = s->rh * scale;
    if (dw > avail_w) {
        scale = avail_w / s->rw;
        if (scale < 1) scale = 1;
        dw = s->rw * scale; dh = s->rh * scale;
    }
    if (dh > avail_h && avail_h >= s->rh) {
        scale = avail_h / s->rh;
        if (scale < 1) scale = 1;
        dw = s->rw * scale; dh = s->rh * scale;
    }
    int dx = x + (avail_w - dw) / 2;
    int x0 = dx + rx * scale, y0 = y + ry * scale;
    int x1 = x0 + rw * scale, y1 = y0 + rh * scale;
    if (x0 < dx) x0 = dx;
    if (y0 < y) y0 = y;
    if (x1 > dx + dw) x1 = dx + dw;
    if (y1 > y + dh) y1 = y + dh;
    if (x1 <= x0 || y1 <= y0)
        return 0;
    *ox = x0; *oy = y0; *ow = x1 - x0; *oh = y1 - y0;
    return 1;
}

void shell_program_clear_dirty_all(void)
{
    for (int i = 0; i < SHELL_PROG_MAX; i++) {
        prog[i].s.dirty = 0;
        prog[i].s.rdmg_n = 0;
        prog[i].s.rdmg_full = 0;
    }
}

int shell_win32_surface_open(const char *title)
{
    if (title == NULL || title[0] == '\0')
        title = "win32.exe";
    int slot = shell_program_open(title, 0);
    if (slot < 0)
        return -1;
    prog[slot].live = 0;
    prog[slot].pid = 0;
    wm_open_program(slot, 0);
    serial_write("win32: window slot ");
    serial_write_dec((uint64_t)slot);
    serial_write(" title '");
    serial_write(title);
    serial_write("'\n");
    return slot;
}

void shell_win32_surface_put(int slot, const uint32_t *px, int w, int h)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return;
    if (px == NULL || w <= 0 || h <= 0 || w > RASTER_MAX_W || h > RASTER_MAX_H)
        return;
    struct surface *s = &prog[slot].s;
    if (s->raster != NULL && (s->rw != w || s->rh != h)) {
        kfree(s->raster);
        s->raster = NULL;
    }
    if (s->raster == NULL) {
        s->raster = kmalloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (s->raster == NULL)
            return;
    }
    memcpy(s->raster, px, (size_t)w * (size_t)h * sizeof(uint32_t));
    s->rw = w;
    s->rh = h;
    s->dirty = 1;
}

void shell_win32_surface_close(int slot)
{
    if (slot >= 0 && slot < SHELL_PROG_MAX && prog[slot].used)
        shell_program_close(slot);
}

static void surf_draw(const struct surface *s, int x, int y,
                      int width, int height)
{
    surf_draw_ex(s, x, y, width, height, 0);
}

void shell_program_draw(int slot, int x, int y, int width, int height)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return;
    surf_draw(&prog[slot].s, x, y, width, height);
}

/* Fullscreen program windows stretch the raster to the whole screen: the
 * browser draws a fixed 612x368 canvas and F11 must still use every pixel. */
void shell_program_draw_fill(int slot, int x, int y, int width, int height)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX || !prog[slot].used)
        return;
    surf_draw_ex(&prog[slot].s, x, y, width, height, 1);
}

/* The user closed the window. Free the slot so its six- window pool has room
 * again; the process it belonged to is already gone or already on its way, and
 * nothing here kills it — a window being dismissed is not a signal. */
void shell_program_close(int slot)
{
    if (slot < 0 || slot >= SHELL_PROG_MAX)
        return;

    if (prog[slot].out_fd >= 0) {
        (void)vfs_close(prog[slot].out_fd);
        prog[slot].out_fd = -1;
    }

    prog[slot].used = 0;
    prog[slot].live = 0;
    prog[slot].finished = 0;
    prog[slot].pid = 0;
    prog[slot].exit_code = 0;
    prog[slot].bytes = 0;
    prog[slot].routed_logged = 0;
    prog[slot].name[0] = '\0';
    surf_clear(&prog[slot].s);
    prog[slot].s.dirty = 0;
}


/* --- running a program ----------------------------------------------- */
#define PROGRAM_PATH_MAX 64

/* The one path from a word to a running program. Both entry points — the
 * keyboard prompt and the desktop's start menu — come through here, so a
 * program started by a mouse click gets the same /bin lookup, the same
 * terminal as its stdout and the same exit code as one typed by hand. `verb`
 * and `origin` are the only difference, and they exist because a log that
 * cannot tell the two apart cannot prove which one a test drove.
 *
 * Everything that is not a built-in is looked for in /bin and started as a
 * *child of the shell's own process slot* (see proc.h), with the rest of the
 * line as argv and this grid as its console. It used to go through
 * usermode_run(), which has no process table: a program could not spawn, wait
 * or kill, because there was no entry for it to be anybody's parent or child.
 * Now `reaper` typed at the prompt does what the boot demo does — a real bell,
 * killed by a real kill, reaped by a real wait — from the keyboard or the
 * mouse. That is the difference between "the shell has commands" and "there is
 * an OS": the kernel never hears about a program's name beyond the path it
 * opened, and the program itself is a process like any other. */
static int launch_priority = PROC_PRIO_DEFAULT;

/* A /bin script with a #!/bin/mpy first line is a MicroPython utility: the
 * prompt, start menu and pipelines launch it on /bin/mpy, with argv[0] kept
 * as the utility name so the terminal/window/log still say "sysinfo". */
static int shell_script_mpy(const char *path)
{
    int fd = (int)vfs_open(path);
    if (fd < 0)
        return 0;
    char head[48];
    int got = (int)vfs_read(fd, head, sizeof head - 1);
    (void)vfs_close(fd);
    if (got < 3 || head[0] != '#' || head[1] != '!')
        return 0;
    int i = 2;
    while (i < got && (head[i] == ' ' || head[i] == '\t'))
        i++;
    static const char want[] = "/bin/mpy";
    int n = (int)sizeof(want) - 1;
    if (i + n > got)
        return 0;
    for (int k = 0; k < n; k++)
        if (head[i + k] != want[k])
            return 0;
    if (i + n < got && head[i + n] != '\n' && head[i + n] != '\r' &&
        head[i + n] != ' ' && head[i + n] != '\t')
        return 0;
    return 1;
}

static int launch(int argc, const char *const *argv,
                  const char *verb, const char *origin)
{
    keep_errorlevel = 0;      /* un programme relance met a jour ERRORLEVEL */
    if (pe_name_exe(argv[0])) {
        char pepath[PROGRAM_PATH_MAX];
        if (pe_path_ok(argv[0], pepath, (int)sizeof pepath)) {
            int pe_code = 0;
            serial_write("shell: running '");
            serial_write(argv[0]);
            serial_write("' ");
            serial_write(origin);
            serial_write("\n");
            int pr = pe_win32_run(pepath, &pe_code, argc, argv);
            if (pr != 0) {
                put_line("PE INVALIDE");
                shell_set_errorlevel(1);
                return -1;
            }
            serial_write("pe: exit=");
            serial_write_dec((uint64_t)(pe_code < 0 ? 0 : pe_code));
            serial_write("\n");
            shell_set_errorlevel(pe_code);
            return 0;
        }
    }

    char path[PROGRAM_PATH_MAX];
    int n = 0;

    for (const char *p = "/bin/"; *p != '\0'; p++)
        path[n++] = *p;
    for (int i = 0; argv[0][i] != '\0' && n < PROGRAM_PATH_MAX - 1; i++)
        path[n++] = argv[0][i];
    path[n] = '\0';

    if (!vfs_exists(path)) {
        put_line(tr("commande_inconnue_tape_help"));
        serial_write("shell: no program ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(9009);   /* cmd's "not recognized" number */
        return -1;
    }

    /* Python script utility: run /bin/mpy <script> [args...], keeping the
     * utility name in argv[0] for the log, window and process table. */
    char script_path[PROGRAM_PATH_MAX];
    const char *sargv[USER_ARG_MAX];
    if (shell_script_mpy(path) && argc + 1 < USER_ARG_MAX) {
        int pl = 0;
        while (path[pl] != '\0' && pl < PROGRAM_PATH_MAX - 1) {
            script_path[pl] = path[pl];
            pl++;
        }
        script_path[pl] = '\0';
        int sn = 0;
        sargv[sn++] = argv[0];
        sargv[sn++] = script_path;
        for (int i = 1; i < argc; i++)
            sargv[sn++] = argv[i];
        static const char mpy[] = "/bin/mpy";
        int pn = 0;
        while (mpy[pn] != '\0') {
            path[pn] = mpy[pn];
            pn++;
        }
        path[pn] = '\0';
        argv = sargv;
        argc = sn;
        serial_write("shell: script /bin/mpy, script=");
        serial_write(script_path);
        serial_write("\n");
    }

    /* The word the CI contract greps for: reaching this line with "running"
     * means the keyboard decoded the command in order through the real IRQ
     * path; with "launched" it means a mouse click reached the same code. */
    serial_write("shell: ");
    serial_write(verb);
    serial_write(" '");
    serial_write(argv[0]);
    serial_write("' ");
    serial_write(origin);
    serial_write("\n");

    /* A stage of a pipeline runs to its end here, and this is the one place the
     * release deliberately gives up the asynchronous launch: stage N+1 cannot
     * start before stage N has produced the bytes it is about to read. The
     * process is still a real table entry with a real pid - it is placed by the
     * same proc_spawn_async() the prompt uses - and the loop below simply drives
     * the idle scheduler one bounded visit at a time until its slot is gone. No
     * window is opened for a stage, and no descriptor is handed out; its output
     * is either the capture buffer or, for the last stage, the terminal. */
    if (pipe_running) {
        int stage_pid = 0;
        int guard = 0;

        if (proc_spawn_async(path, argc, argv, &stage_pid) == -1) {
            put_line("IMPOSSIBLE DE LANCER CETTE ETAPE.");
            shell_set_errorlevel(8);
            return -1;
        }
        serial_write("shell: pipe stage '");
        serial_write(argv[0]);
        serial_write("' pid ");
        serial_write_dec((uint64_t)stage_pid);
        serial_write(pipe_capture ? " capture\n" : " terminal\n");

        /* The stage is driven to its end right here, so the file's bytes can
         * stay bound to it for the whole run and be released by input_end()
         * when the loop below has nothing left to run. */
        if (std_in_open)
            std_in_owner = stage_pid;

        uint64_t guard_t0 = timer_ms();
        while (proc_pid_live(stage_pid) &&
               (wc_smp_mode ? (timer_ms() - guard_t0 < 30000)
                            : (guard++ < PIPE_SPIN_MAX)))
            proc_sched_visit();

        if (proc_pid_live(stage_pid)) {
            /* A stage that is still alive has stopped reading its input and is
             * not going to be given more. Say so and give the prompt back:
             * leaving this call spinning would freeze a desktop with no visible
             * reason, which is worse than an honest refusal. */
            serial_write("shell: pipe stage stuck pid ");
            serial_write_dec((uint64_t)stage_pid);
            serial_write("\n");
            put_line("ETAPE BLOQUEE - ARRET DU PIPE.");
            shell_set_errorlevel(1);
            return -1;
        }

        serial_write("shell: pipe stage '");
        serial_write(argv[0]);
        serial_write("' pid ");
        serial_write_dec((uint64_t)stage_pid);
        serial_write(" done\n");
        return 0;
    }

    /* A batch file runs its programs the way cmd does: one at a time, the
     * script waiting for each to finish. No desktop window is opened for a
     * script's `echo` or `find`, the output lands in the terminal, and the
     * process slot is freed before the next script line needs it. A redirect
     * still gets a program slot because that is how the console router sends
     * fd 1 to the file; the slot is finalised (and logged) right here. */
    if (bat_active) {
        int stage_pid = 0;
        int spawn_prio = launch_priority;
        launch_priority = PROC_PRIO_DEFAULT;
        if (proc_spawn_async_prio(path, argc, argv, &stage_pid, spawn_prio) == -1) {
            put_line("IMPOSSIBLE DE LANCER CE PROGRAMME");
            serial_write("shell: failed to run ");
            serial_write(path);
            serial_write("\n");
            shell_set_errorlevel(8);
            return -1;
        }
        if (std_in_open)
            std_in_owner = stage_pid;
        int slot = -1;
        if (redir_fd >= 0 || redir_err_fd >= 0)
            slot = shell_program_open(argv[0], stage_pid);
        if (slot >= 0 && redir_fd >= 0) {
            shell_program_redirect(slot, redir_fd);
            serial_write("shell: redirect handed to pid ");
            serial_write_dec((uint64_t)stage_pid);
            serial_write(" fd ");
            serial_write_dec((uint64_t)redir_fd);
            serial_write("\n");
            redir_fd = -1;
        }
        if (slot >= 0 && redir_err_fd >= 0) {
            shell_program_redirect_err(slot, redir_err_fd);
            redir_err_fd = -1;
        }
        if (slot >= 0 && redir_err_follow)
            shell_program_merge_stderr(slot);
        int guard = 0;
        uint64_t guard_t0 = timer_ms();
        while (proc_pid_live(stage_pid) &&
               (wc_smp_mode ? (timer_ms() - guard_t0 < 30000)
                            : (guard++ < 2000000)))
            proc_sched_visit();
        if (slot >= 0)
            shell_program_pump();
        serial_write("shell: batch sync '");
        serial_write(argv[0]);
        serial_write("' pid ");
        serial_write_dec((uint64_t)stage_pid);
        serial_write(proc_pid_live(stage_pid) ? " still-running\n" : " done\n");
        return 0;
    }

    int pid = 0;
    int spawn_prio = launch_priority;
    launch_priority = PROC_PRIO_DEFAULT;
    if (proc_spawn_async_prio(path, argc, argv, &pid, spawn_prio) == -1) {
        put_line("IMPOSSIBLE DE LANCER CE PROGRAMME");
        serial_write("shell: failed to run ");
        serial_write(path);
        serial_write("\n");
        /* Not 9009: the name was recognised and the file was there, so this is
         * the resource failure, and 8 is what Windows calls ERROR_NOT_ENOUGH_MEMORY
         * - the closest honest answer to "the table had no room for it". */
        shell_set_errorlevel(8);
        return -1;
    }

    /* Honest about what just happened, and about what did not: this placed the
     * program in the table as the shell's child and returned while it is still
     * about to work. The old synchronous launch claimed a completion the instant
     * the program ended and froze the desktop until then; now launch() makes no
     * such claim. The exit code arrives later, on a visit that runs the process
     * to its end, through proc_reap_live()'s "ran and returned" / "exited with"
     * lines. And the program no longer shares the terminal's grid: it is given a
     * window of its own (a surface the console router streams its output into,
     * painted and driven by the desktop), so the compositor keeps painting
     * between slices *and* the program's text belongs to something the user can
     * move, overlap and — after it finishes — close. */
    /* An asynchronous child reads the `<` file after this function has
     * returned, so the buffer is handed to it by pid; see std_in_owner. */
    if (std_in_open)
        std_in_owner = pid;

    track_child(pid, argv[0]);

    /* cmd's text filters (find, sort, fc) are console verbs: like on Windows
     * they print in the console that launched them and never open a window of
     * their own. A window per invocation cascaded identical "find" windows
     * across the desktop and filled the six-window pool. With no slot the
     * console router sends their stdout/stderr to the terminal (or to the
     * redirect file), exactly as it already does for a pipeline tail. */
    int console_filter = (strcmp(argv[0], "find") == 0 ||
                          strcmp(argv[0], "sort") == 0 ||
                          strcmp(argv[0], "fc") == 0);
    int slot = console_filter ? -1 : shell_program_open(argv[0], pid);
    if (slot >= 0) {
        if (redir_fd >= 0) {
            /* The file becomes the program's stdout: no window is opened, and
             * the descriptor's ownership moves from the shell to the slot so
             * redir_end() in the caller does not close it under the child. */
            shell_program_redirect(slot, redir_fd);
            serial_write("shell: redirect handed to pid ");
            serial_write_dec((uint64_t)pid);
            serial_write(" fd ");
            serial_write_dec((uint64_t)redir_fd);
            serial_write("\n");
            redir_fd = -1;
        } else {
            wm_open_program(slot, pid);
            serial_write("wm: program window opened '");
            serial_write(argv[0]);
            serial_write("' pid ");
            serial_write_dec((uint64_t)pid);
            serial_write("\n");
        }
    } else if (console_filter) {
        serial_write("wm: console tool '");
        serial_write(argv[0]);
        serial_write("' prints in the terminal\n");
    } else {
        /* All six windows are still open on finished programs. The launch is not
         * refused for that — the process runs and its output falls back to the
         * terminal rather than vanishing, and the log says which happened. A
         * redirect cannot be honoured without a slot, so it falls back too and
         * the caller's redir_end() closes the file. */
        serial_write("wm: no window room, '");
        serial_write(argv[0]);
        serial_write("' output to terminal\n");
    }

    /* stderr follows the same handover, and `2>&1` is a flag rather than a
     * duplicated descriptor: the router sends fd 2 down the stdout path when
     * it sees err_to_out, so one close at reap covers both. When there is no
     * slot the shell keeps the descriptor and redir_end() closes it. */
    if (slot >= 0 && redir_err_fd >= 0) {
        shell_program_redirect_err(slot, redir_err_fd);
        serial_write("shell: stderr redirect handed to pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" fd ");
        serial_write_dec((uint64_t)redir_err_fd);
        serial_write("\n");
        redir_err_fd = -1;
    }
    if (slot >= 0 && redir_err_follow)
        shell_program_merge_stderr(slot);

    serial_write("shell: ");
    serial_write(argv[0]);
    serial_write(" started, pid ");
    serial_write_dec((uint64_t)pid);
    serial_write(" (running)\n");
    return 0;
}

static void cmd_program(int argc, const char *const *argv, const char *origin)
{
    /* `origin` is the only difference between a keystroke and a script line,
     * and it is not cosmetic: a log that cannot tell the two apart cannot
     * prove which one a test drove. */
    launch(argc, argv, "running", origin);
}

/* The desktop's start menu calls this with one of the names it read out of
 * /bin. No arguments: a menu row is a program, not a command line. */
int shell_launch(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return -1;

    /* The prompt echoes its own line in execute(); the menu has to write the
     * equivalent, or a program's output appears on screen with nothing saying
     * which program produced it. */
    char echo[SHELL_COLS + 1];
    int n = 0;
    for (const char *p = "DEMARRER : "; *p != '\0' && n < SHELL_COLS - 1; p++)
        echo[n++] = *p;
    for (int i = 0; name[i] != '\0' && n < SHELL_COLS - 1; i++)
        echo[n++] = name[i];
    echo[n] = '\0';
    put_line(echo);

    const char *argv[1];
    argv[0] = name;
    if (name[0] == 'c' && name[1] == 'a' && name[2] == 'l' && name[3] == 'c' && name[4] == '\0')
        term_set_title("Calculatrice");
    return launch(1, argv, "launched", "from the start menu");
}

static void cmd_about(void)
{
    {
        char ab[64]; int n = 0;
        const char *pre = "WINDCLONE ";
        for (int i = 0; pre[i] && n < 50; i++) ab[n++] = pre[i];
        const char *ver = wc_version();
        for (int i = 0; ver[i] && n < 56; i++) ab[n++] = ver[i];
        const char *suf = " - X86_64";
        for (int i = 0; suf[i] && n < 62; i++) ab[n++] = suf[i];
        ab[n] = '\0';
        put_line(ab);
    }
    put_line("KERNEL: C, ASM, SANS LIBC");
    put_line("RING 3 + INITRD + FRAMEBUFFER: OK");
    put_line_num("UPTIME: ", timer_ticks() / 100);
    put_line("SHELL: CE QUE TU TAPES EST LU PAR L'IRQ1");
}

static void cmd_bat(int argc, const char *const *argv);
static int ci_equal(const char *a, const char *b);

/* `fetch /second` — the address bar's other half, and the shell's only built-in
 * that does not finish while the call is running. The page cannot be read back
 * here: a received frame exists only once the emulator's network gets the CPU,
 * and that happens in `hlt` in the idle loop, so this function can only hand the
 * request to net.c and say out loud what it asked for. The transfer, the store
 * and the digest come later, from the same machine that fetched the boot page.
 *
 * Three refusals, each a line rather than a silent drop: no name, a name the
 * client will not accept (nothing resolved yet, or a navigation already under
 * way), and a path with no leading '/'. The last one is not pedantry — the GET
 * line is built from this string byte for byte, so "second" would ask a real
 * server for a document it does not have and read a 404 back as if the network
 * had failed. */
static void cmd_fetch(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: FETCH <CHEMIN>  PAR /SECOND");
        return;
    }
    if (!(argv[1][0] == '/' ||
          strncmp(argv[1], "http://", 7) == 0 ||
          strncmp(argv[1], "https://", 8) == 0)) {
        put_line("FETCH: LE CHEMIN COMMENCE PAR /");
        return;
    }
    if (!net_resolved()) {
        put_line("FETCH: PAS DE PASSERELLE RESOLUE - RESEAU OCCUPE");
        return;
    }
    if (!net_start_fetch(argv[1], "net/fetched")) {
        put_line("FETCH: NAVIGATION DEJA EN COURS");
        return;
    }
    put_line("FETCH: REQUETE ENREGISTREE - LE RESEAU VA NAVIGUER");
    serial_write("shell: fetch ");
    serial_write(argv[1]);
    serial_write(" - navigating over tcp\n");
}

/* `tcpmulti` — auto-test reseau reel des sockets multi-connexions : deux
 * clients HTTP sur 8080/8081 et deux sockets en ecoute sur 9123/9124 en meme
 * temps, accept/echo des connexions de l'hote, fermeture ordonnee, table vide.
 * Lance depuis le shell pour que l'hote (scenario QEMU) ait le temps de se
 * connecter aux ports rediriges pendant que la boucle pompe tcp_poll(). */
static void cmd_tcpmulti(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    serial_write("shell: tcpmulti start\n");
    int r = sockets_multi_selftest();
    if (r == 0) {
        put_line("TCPMULTI: OK");
        serial_write("shell: tcpmulti ok\n");
    } else {
        put_line("TCPMULTI: ECHEC");
        serial_write("shell: tcpmulti failed\n");
    }
}

/* `https /secure.html` — the same navigation, one port over and behind a real
 * handshake. It is a separate verb rather than a URL parser because this shell
 * has no URL parser and an honest command is better than a half one: the whole
 * of what it does is hand tls.c a path and say out loud that the page will
 * arrive encrypted. The refusals mirror FETCH's, with the one difference that
 * matters: a TLS handshake needs the lease and the gateway just as much, so
 * "network busy" is the same answer.
 *
 * The reply is written before the handshake has even started, because this
 * function cannot wait: a received frame exists only when the idle loop runs,
 * and that is after the prompt gets its CPU back. The lines that follow in the
 * serial log are the kernel's own account of what the peer answered. */
static void cmd_https(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: HTTPS <CHEMIN>  PAR /SECURE.HTML");
        return;
    }
    if (!(argv[1][0] == '/' ||
          strncmp(argv[1], "http://", 7) == 0 ||
          strncmp(argv[1], "https://", 8) == 0)) {
        put_line("HTTPS: LE CHEMIN COMMENCE PAR /");
        return;
    }
    if (!net_resolved()) {
        put_line("HTTPS: PAS DE PASSERELLE RESOLUE - RESEAU OCCUPE");
        return;
    }
    if (!net_start_https(argv[1], "net/fetched")) {
        put_line("HTTPS: NAVIGATION DEJA EN COURS");
        return;
    }
    put_line("HTTPS: REQUETE ENREGISTREE - TLS VA NEGOCIER");
    serial_write("shell: https ");
    serial_write(argv[1]);
    serial_write(" - navigating over tls\n");
}

/* --- cmd.exe's file verbs: DIR, DEL, REN ---------------------------------
 * `ls` and `copy` already live in /bin, and they are what a *program* can do.
 * These three are built-ins because they are the shell's own verbs — the ones
 * a person at a prompt expects the command line itself to answer, exactly as
 * cmd.exe keeps DIR/DEL/REN internal rather than shipping three .exe's. They
 * reach the file layer through the VFS and nothing else: the archive is
 * read-only, so DEL and REN refuse an initrd name with a line that says why,
 * and only a file in the writable store can actually move or vanish.
 *
 * Each refusal is its own sentence rather than one "error" string: the
 * difference between "the archive is read-only", "no such file" and "the new
 * name is taken" is the difference a person needs to fix what they typed. */

/* Count every entry the file layer offers, store first then archive, the way
 * a caller loop does. The numbers go out on the serial port, so a headless test
 * can watch one appear after a copy and vanish after a del without parsing the
 * French on the screen. */
static void count_files(unsigned *files, unsigned long *bytes)
{
    *files = 0;
    *bytes = 0;
    for (unsigned long i = 0; ; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) != 0)
            break;
        if (de.namelen == 0)
            continue;
        (*files)++;
        *bytes += (unsigned long)de.size;
    }
}

/* Append a decimal to a screen buffer. There is no printf in the kernel, and a
 * DIR that shows a size needs one; this is the smallest honest version. The cap
 * is checked rather than assumed: a uint64 printed in full is twenty digits,
 * and a formatter that overflowed the row it was filling would be a stack
 * smash hiding behind a cosmetic command. */
static int dec_into(char *out, int n, unsigned long v, int cap)
{
    char d[24];
    int m = 0;

    if (v == 0)
        d[m++] = '0';
    while (v > 0 && m < (int)sizeof d) {
        d[m++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (m > 0 && n + 1 <= cap)
        out[n++] = d[--m];
    return n;
}

/* Drive-qualified FAT target helpers shared by DIR, TAB completion and the
 * volume listing. shell_fat_target() returns 1 when path names a mounted FAT
 * volume (C: is the RAM store and is not reported here). */
static int shell_fat_target(const char *path, int *fi, char *rel, int relcap)
{
    char letter; const char *rest;
    if (!path || !volume_is_drive_path(path, &letter, &rest)) return 0;
    if (letter == 'C') return 0;
    int f = fat_by_letter(letter);
    if (f < 0) return 0;
    while (*rest == '/' || *rest == '\\') rest++;
    int n = 0;
    while (rest[n] && n < relcap - 1) { rel[n] = rest[n] == '\\' ? '/' : rest[n]; n++; }
    rel[n] = '\0';
    if (fi) *fi = f;
    return 1;
}

static int shell_cwd_fat(int *fi, char *rel, int relcap)
{
    return shell_fat_target(shell_cwd, fi, rel, relcap);
}

static void shell_fat_dir_list(const char *path)
{
    char rel[160]; int fi = -1;
    if (!shell_fat_target(path, &fi, rel, sizeof rel)) {
        put_line("CHEMIN INVALIDE.");
        return;
    }
    struct fat_entry ents[64];
    int n = fat_list_dir(fi, rel, ents, 64);
    if (n < 0) {
        put_line("FICHIER INTROUVABLE.");
        serial_write("shell: dir refused - no such path ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    put_line("REPERTOIRE:");
    unsigned long total = 0;
    for (int i = 0; i < n; i++) {
        char row[SHELL_COLS + 1]; int r = 0;
        row[r++] = ' '; row[r++] = ' ';
        int nl = 0; while (ents[i].name[nl]) nl++;
        for (int k = 0; k < nl && r < SHELL_COLS - 12; k++) row[r++] = upper(ents[i].name[k]);
        while (r < SHELL_COLS - 12) row[r++] = ' ';
        if (ents[i].is_dir) {
            const char *d = "<DIR>";
            for (int k = 0; d[k] && r < SHELL_COLS; k++) row[r++] = d[k];
        } else {
            char dg[24]; int m = 0; unsigned long v = ents[i].size;
            if (!v) dg[m++] = '0';
            while (v) { dg[m++] = (char)('0' + v % 10); v /= 10; }
            while (m > 0 && r < SHELL_COLS) row[r++] = dg[--m];
        }
        row[r] = '\0';
        put_line(row);
        total += ents[i].size;
    }
    char tot[SHELL_COLS + 1]; int r = 0;
    const char *pre = "TOTAL: ";
    for (int k = 0; pre[k] && r < SHELL_COLS - 1; k++) tot[r++] = pre[k];
    char dg[24]; int m = 0; unsigned long v = (unsigned long)n;
    if (!v) dg[m++] = '0';
    while (v) { dg[m++] = (char)('0' + v % 10); v /= 10; }
    while (m > 0 && r < SHELL_COLS - 1) tot[r++] = dg[--m];
    const char *mid = " FICHIERS, ";
    for (int k = 0; mid[k] && r < SHELL_COLS - 1; k++) tot[r++] = mid[k];
    m = 0; v = total;
    if (!v) dg[m++] = '0';
    while (v) { dg[m++] = (char)('0' + v % 10); v /= 10; }
    while (m > 0 && r < SHELL_COLS - 1) tot[r++] = dg[--m];
    tot[r] = '\0';
    put_line(tot);
    serial_write("shell: dir ");
    serial_write(path);
    serial_write(" shows ");
    serial_write_dec((uint64_t)n);
    serial_write(" entries, ");
    serial_write_dec((uint64_t)total);
    serial_write(" bytes\n");
}

/* DIR with a path lists that directory's direct children, the way cmd does;
 * bare DIR keeps the historical whole-store listing the smoke tests already
 * count. A path that names a file lists just that file. */
/* v0.1.460: real DIR switches /b (bare names), /a (all, hidden included)
 * and /w (wide columns), combinable and case-insensitive. Lot 18 adds
 * /o:n|s|d|e (with leading - for reverse) and /a:d|h|s|r|a with optional -
 * negation and combinations, like cmd's attribute filters. */
struct dir_opts {
    int bare, all, wide;
    int sort_key;            /* 0 name, 1 size, 2 date, 3 extension */
    int sort_rev;
    int sort_set;
    int filter_on;
    int want_dir;            /* 1 dirs only, -1 files only, 0 any */
    int want_hidden, want_sys, want_ro, want_arch;
};

static int dir_is_opt(const char *a, struct dir_opts *o)
{
    if (!a || a[0] != '/' || a[1] == '\0' || a[1] == '/') return 0;
    char c1 = a[1];
    if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
    if (c1 == 'o') {
        if (a[2] == '\0') { o->sort_key = 0; o->sort_rev = 0; o->sort_set = 1; return 1; }
        if (a[2] != ':') return 0;
        int rev = 0, key = -1;
        for (int i = 3; a[i]; i++) {
            char c = a[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c == '-') { rev = !rev; continue; }
            if (key < 0) {
                if (c == 'n') key = 0;
                else if (c == 's') key = 1;
                else if (c == 'd') key = 2;
                else if (c == 'e') key = 3;
                else return 0;
            } else if (c != 'n' && c != 's' && c != 'd' && c != 'e') return 0;
            rev = 0;
        }
        if (key < 0) return 0;
        o->sort_key = key; o->sort_rev = rev; o->sort_set = 1;
        return 1;
    }
    if (c1 == 'a') {
        if (a[2] == '\0') { o->all = 1; return 1; }
        if (a[2] != ':') return 0;
        int neg = 0, any = 0;
        for (int i = 3; a[i]; i++) {
            char c = a[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c == '-') { neg = 1; continue; }
            int v = neg ? -1 : 1;
            if (c == 'd') o->want_dir = v;
            else if (c == 'h') o->want_hidden = v;
            else if (c == 's') o->want_sys = v;
            else if (c == 'r') o->want_ro = v;
            else if (c == 'a') o->want_arch = v;
            else return 0;
            neg = 0; any = 1; o->filter_on = 1;
        }
        return any;
    }
    int nb = o->bare, na = o->all, nw = o->wide;
    for (int i = 1; a[i]; i++) {
        char c = a[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == 'b') nb = 1;
        else if (c == 'a') na = 1;
        else if (c == 'w') nw = 1;
        else return 0;
    }
    o->bare = nb; o->all = na; o->wide = nw;
    return 1;
}

static void dir_cat(char *out, int *n, int cap, const char *s)
{
    for (int i = 0; s[i] && *n < cap - 1; i++) out[(*n)++] = s[i];
    out[*n] = '\0';
}

static void dir_opts_text(char *out, int cap, const struct dir_opts *o)
{
    int n = 0;
    out[0] = '\0';
    if (o->bare) dir_cat(out, &n, cap, "/b ");
    if (o->all) dir_cat(out, &n, cap, "/a ");
    if (o->wide) dir_cat(out, &n, cap, "/w ");
    if (o->sort_set) {
        char k = o->sort_key == 1 ? 's' : o->sort_key == 2 ? 'd' : o->sort_key == 3 ? 'e' : 'n';
        if (o->sort_rev) dir_cat(out, &n, cap, "/o:-");
        else dir_cat(out, &n, cap, "/o:");
        char ks[2]; ks[0] = k; ks[1] = '\0';
        dir_cat(out, &n, cap, ks);
        dir_cat(out, &n, cap, " ");
    }
    if (o->filter_on) {
        dir_cat(out, &n, cap, "/a:");
        if (o->want_dir == 1) dir_cat(out, &n, cap, "d");
        else if (o->want_dir == -1) dir_cat(out, &n, cap, "-d");
        if (o->want_hidden == 1) dir_cat(out, &n, cap, "h");
        else if (o->want_hidden == -1) dir_cat(out, &n, cap, "-h");
        if (o->want_sys == 1) dir_cat(out, &n, cap, "s");
        else if (o->want_sys == -1) dir_cat(out, &n, cap, "-s");
        if (o->want_ro == 1) dir_cat(out, &n, cap, "r");
        else if (o->want_ro == -1) dir_cat(out, &n, cap, "-r");
        if (o->want_arch == 1) dir_cat(out, &n, cap, "a");
        else if (o->want_arch == -1) dir_cat(out, &n, cap, "-a");
        dir_cat(out, &n, cap, " ");
    }
    out[n] = '\0';
}

static void dir_put_dec(char *buf, int *pos, unsigned long v, int cap)
{
    char tmp[24]; int t = 0;
    if (!v) tmp[t++] = '0';
    while (v && t < 24) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
    while (t > 0 && *pos < cap - 1) buf[(*pos)++] = tmp[--t];
}

struct dir_ent {
    char name[64];
    unsigned long size;
    int isdir;
    uint64_t mtime;
    uint32_t mtime_sub;
    uint32_t mtime_seq;
    unsigned int attrs;             /* 1 dir, 2 hidden, 4 system, 8 ro, 16 archive */
};

static unsigned int dir_attrs_for(const char *full, int isdir)
{
    unsigned int f = isdir ? 1u : 0u;
    if (vfs_is_hidden(full)) f |= 2u;
    if (vfs_is_system(full)) f |= 4u;
    if (vfs_is_readonly(full)) f |= 8u;
    if (vfs_is_archive(full)) f |= 16u;
    return f;
}

static void dir_note_meta(struct dir_ent *e, const char *full)
{
    char p2[200];
    int n = 0;
    if (full[0] != '/' && n < 198) p2[n++] = '/';
    for (int i = 0; full[i] && n < 198; i++) p2[n++] = full[i];
    p2[n] = '\0';
    e->attrs = dir_attrs_for(p2, e->isdir);
    e->mtime = vfs_mtime(p2);
    e->mtime_sub = vfs_mtime_sub(p2);
    e->mtime_seq = vfs_mtime_seq(p2);
}

static int dir_entry_pass(const struct dir_opts *o, const struct dir_ent *e)
{
    if (!o->filter_on) return 1;
    if (o->want_dir == 1 && !e->isdir) return 0;
    if (o->want_dir == -1 && e->isdir) return 0;
    if (o->want_hidden == 1 && !(e->attrs & 2u)) return 0;
    if (o->want_hidden == -1 && (e->attrs & 2u)) return 0;
    if (o->want_sys == 1 && !(e->attrs & 4u)) return 0;
    if (o->want_sys == -1 && (e->attrs & 4u)) return 0;
    if (o->want_ro == 1 && !(e->attrs & 8u)) return 0;
    if (o->want_ro == -1 && (e->attrs & 8u)) return 0;
    if (o->want_arch == 1 && !(e->attrs & 16u)) return 0;
    if (o->want_arch == -1 && (e->attrs & 16u)) return 0;
    return 1;
}

static int dir_cmp_ci(const char *a, const char *b)
{
    for (int i = 0; ; i++) {
        int x = upper(a[i]), y = upper(b[i]);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
}

static int dir_cmp(const struct dir_ent *a, const struct dir_ent *b, int key)
{
    int c = 0;
    if (key == 1) {
        if (a->size != b->size) c = a->size < b->size ? -1 : 1;
    } else if (key == 2) {
        if (a->mtime != b->mtime) c = a->mtime < b->mtime ? -1 : 1;
        else if (a->mtime_sub != b->mtime_sub)
            c = a->mtime_sub < b->mtime_sub ? -1 : 1;
        else if (a->mtime_seq != b->mtime_seq)
            c = a->mtime_seq < b->mtime_seq ? -1 : 1;
    } else if (key == 3) {
        const char *ea = a->name, *eb = b->name;
        for (const char *q = a->name; *q; q++) if (*q == '.') ea = q + 1;
        for (const char *q = b->name; *q; q++) if (*q == '.') eb = q + 1;
        c = dir_cmp_ci(ea, eb);
    }
    if (c == 0) c = dir_cmp_ci(a->name, b->name);
    return c;
}

static void dir_sort_ents(struct dir_ent *e, int n, const struct dir_opts *o)
{
    if (!o->sort_set && !o->filter_on) return;
    for (int i = 1; i < n; i++) {
        struct dir_ent key = e[i];
        int j = i - 1;
        while (j >= 0) {
            int c = dir_cmp(&e[j], &key, o->sort_key);
            if (o->sort_rev) c = -c;
            if (c <= 0) break;
            e[j + 1] = e[j];
            j--;
        }
        e[j + 1] = key;
    }
}

static int dir_filter_ents(struct dir_ent *e, int n, const struct dir_opts *o)
{
    if (!o->filter_on) return n;
    int w = 0;
    for (int i = 0; i < n; i++)
        if (dir_entry_pass(o, &e[i])) e[w++] = e[i];
    return w;
}

static void dir_log_order(const struct dir_opts *o, struct dir_ent *ents, int n,
                          const char *path, const char *optbuf)
{
    if (!o->sort_set && !o->filter_on) return;
    serial_write("shell: dir order opts=");
    serial_write(optbuf);
    serial_write("path=");
    serial_write(path);
    serial_write(" names=");
    for (int i = 0; i < n && i < 12; i++) {
        if (i) serial_write(",");
        serial_write(ents[i].name);
    }
    serial_write("\n");
}

/* Dynamic directory rows: the store has no 128-entry ceiling, so a listing
 * must not stop counting or printing when it passes one. */
static int dir_add(struct dir_ent **ents, int *n, int *cap, const char *name,
                   int namelen, unsigned long size, int isdir)
{
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 64;
        struct dir_ent *ne = kmalloc((size_t)nc * sizeof(*ne));
        if (ne == NULL)
            return -1;
        for (int i = 0; i < *n; i++)
            ne[i] = (*ents)[i];
        if (*ents != NULL)
            kfree(*ents);
        *ents = ne;
        *cap = nc;
    }
    struct dir_ent *e = &(*ents)[*n];
    int k = 0;
    if (namelen < 0) {
        while (name[k] && k < 63) { e->name[k] = name[k]; k++; }
    } else {
        while (k < namelen && k < 63) { e->name[k] = name[k]; k++; }
    }
    e->name[k] = '\0';
    e->size = size;
    e->isdir = isdir;
    e->mtime = 0;
    e->attrs = isdir ? 1u : 0u;
    (*n)++;
    return 0;
}

static void dir_print_rows(struct dir_ent *ents, int n, int bare, int wide,
                           int upper_names)
{
    if (bare) {
        for (int i = 0; i < n; i++) put_line(ents[i].name);
        return;
    }
    if (wide) {
        /* Two 30-column cells fit the 62-column terminal grid. */
        for (int i = 0; i < n; i += 2) {
            char row[SHELL_COLS + 1]; int r = 0;
            for (int c = 0; c < 2 && i + c < n; c++) {
                const char *nm = ents[i + c].name;
                int col = 0;
                for (int k = 0; nm[k] && col < 28; k++) {
                    char ch = nm[k];
                    if (upper_names && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
                    row[r++] = ch; col++;
                }
                if (c == 0) while (col < 31 && r < SHELL_COLS) { row[r++] = ' '; col++; }
            }
            row[r] = '\0';
            put_line(row);
        }
        return;
    }
    for (int i = 0; i < n; i++) {
        char row[SHELL_COLS + 1]; int r = 0;
        row[r++] = ' '; row[r++] = ' ';
        for (int k = 0; ents[i].name[k] && r < SHELL_COLS - 12; k++) {
            char ch = ents[i].name[k];
            if (upper_names && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
            row[r++] = ch;
        }
        while (r < SHELL_COLS - 12) row[r++] = ' ';
        if (ents[i].isdir) {
            const char *d = "<DIR>";
            for (int k = 0; d[k] && r < SHELL_COLS; k++) row[r++] = d[k];
        } else {
            dir_put_dec(row, &r, ents[i].size, SHELL_COLS);
        }
        row[r] = '\0';
        put_line(row);
    }
}

static void dir_total_line(int n, unsigned long bytes)
{
    char row[SHELL_COLS + 1]; int r = 0;
    const char *pre = "TOTAL: ";
    for (int k = 0; pre[k] && r < SHELL_COLS - 1; k++) row[r++] = pre[k];
    dir_put_dec(row, &r, (unsigned long)n, SHELL_COLS);
    const char *mid = " FICHIERS, ";
    for (int k = 0; mid[k] && r < SHELL_COLS - 1; k++) row[r++] = mid[k];
    dir_put_dec(row, &r, bytes, SHELL_COLS);
    row[r] = '\0';
    put_line(row);
}

static void cmd_dir2(int argc, const char *const *argv)
{
    struct dir_opts o;
    memset(&o, 0, sizeof o);
    const char *arg = NULL;
    for (int i = 1; i < argc; i++) {
        if (!arg && dir_is_opt(argv[i], &o)) continue;
        if (!arg) arg = argv[i];
    }
    int bare = o.bare, all = o.all, wide = o.wide;
    int has_opts = bare || all || wide || o.sort_set || o.filter_on;
    char optbuf[48];
    dir_opts_text(optbuf, sizeof optbuf, &o);
    int show_hidden = all || o.want_hidden != 0;

    struct dir_ent *ents = NULL;
    int cap = 0;
    int n = 0;
    unsigned long bytes = 0;

    char here[96];
    if (!arg) {
        if (shell_cwd[0] != '\0') {
            int hn = 0;
            here[hn++] = '/';
            for (int i = 0; shell_cwd[i] && hn < 95; i++) here[hn++] = shell_cwd[i];
            here[hn] = '\0';
            arg = here;
        } else {
            /* Historic whole-store root listing. */
            for (uint64_t i = 0; ; i++) {
                struct wc_dirent de;
                if (vfs_dirent(i, &de) != 0) break;
                if (de.namelen == 0) continue;
                if (!show_hidden && (de.flags & WC_ENTRY_HIDDEN)) continue;
                if (dir_add(&ents, &n, &cap, de.name, (int)de.namelen,
                            (unsigned long)de.size,
                            (de.flags & WC_ENTRY_DIR) ? 1 : 0) != 0)
                    break;
                dir_note_meta(&ents[n - 1], de.name);
            }
            n = dir_filter_ents(ents, n, &o);
            dir_sort_ents(ents, n, &o);
            bytes = 0;
            for (int i = 0; i < n; i++) bytes += ents[i].size;
            dir_log_order(&o, ents, n, "(root)", optbuf);
            if (!bare) put_line("FICHIERS - STOCKAGE TEMPORAIRE PUIS ARCHIVE:");
            dir_print_rows(ents, n, bare, wide, !bare);
            if (!bare) dir_total_line(n, bytes);
            if (has_opts) {
                serial_write("shell: dir ");
                serial_write(optbuf);
                serial_write("shows ");
                serial_write_dec((uint64_t)n);
                serial_write(" entries, ");
                serial_write_dec((uint64_t)bytes);
                serial_write(" bytes in the file layer\n");
            } else {
                serial_write("shell: dir shows ");
                serial_write_dec((uint64_t)n);
                serial_write(" entries, ");
                serial_write_dec((uint64_t)bytes);
                serial_write(" bytes in the file layer\n");
            }
            if (ents != NULL) kfree(ents);
            shell_set_errorlevel(0);
            return;
        }
    }

    char path[96];
    if (shell_path(arg, path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: dir refused - bad path\n");
        shell_set_errorlevel(1);
        return;
    }
    {
        int fdi = -1; char frel[160];
        if (shell_fat_target(path, &fdi, frel, sizeof frel)) {
            shell_fat_dir_list(path);
            shell_set_errorlevel(0);
            return;
        }
    }
    int isdir = shell_is_dir(path);
    if (!isdir && !vfs_exists(path)) {
        put_line("FICHIER INTROUVABLE.");
        serial_write("shell: dir refused - no such path ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    char prefix[100]; int plen = 0;
    while (path[plen] && plen < 90) { prefix[plen] = path[plen]; plen++; }
    if (plen > 0 && prefix[plen - 1] == '/') plen--;
    prefix[plen] = '/';
    prefix[plen + 1] = '\0';

    struct wc_dirent de;
    if (!isdir) {
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            if (strcmp(de.name, path) != 0) continue;
            if (!show_hidden && (de.flags & WC_ENTRY_HIDDEN)) break;
            if (dir_add(&ents, &n, &cap, de.name, (int)de.namelen,
                        (unsigned long)de.size,
                        (de.flags & WC_ENTRY_DIR) ? 1 : 0) != 0)
                break;
            dir_note_meta(&ents[n - 1], de.name);
            break;
        }
        n = dir_filter_ents(ents, n, &o);
        if (n == 0) {
            if (ents != NULL) kfree(ents);
            put_line("FICHIER INTROUVABLE.");
            serial_write("shell: dir refused - no such path ");
            serial_write(path);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        dir_sort_ents(ents, n, &o);
        bytes = ents[0].size;
    } else {
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            const char *rest;
            if (plen == 0) rest = de.name;
            else {
                if (de.namelen <= (uint64_t)plen + 1) continue;
                int hit = 1;
                for (int k = 0; k <= plen; k++)
                    if (de.name[k] != prefix[k]) { hit = 0; break; }
                if (!hit) continue;
                rest = de.name + plen + 1;
            }
            if (*rest == '\0') continue;
            int nested = 0;
            for (const char *q = rest; *q; q++) if (*q == '/') { nested = 1; break; }
            if (nested) continue;
            if (!show_hidden && (de.flags & WC_ENTRY_HIDDEN)) continue;
            if (dir_add(&ents, &n, &cap, rest, -1, (unsigned long)de.size,
                        (de.flags & WC_ENTRY_DIR) ? 1 : 0) != 0)
                break;
            char fullp[192]; int fl = 0;
            for (int k = 0; k <= plen && fl < 190; k++) fullp[fl++] = prefix[k];
            for (int k = 0; rest[k] && fl < 190; k++) fullp[fl++] = rest[k];
            fullp[fl] = '\0';
            dir_note_meta(&ents[n - 1], fullp);
        }
        n = dir_filter_ents(ents, n, &o);
        dir_sort_ents(ents, n, &o);
        bytes = 0;
        for (int i = 0; i < n; i++) bytes += ents[i].size;
    }
    dir_log_order(&o, ents, n, path, optbuf);
    if (!bare) put_line("REPERTOIRE:");
    dir_print_rows(ents, n, bare, wide, 0);
    if (!bare) dir_total_line(n, bytes);
    if (has_opts) {
        serial_write("shell: dir ");
        serial_write(optbuf);
        serial_write(path);
        serial_write(" shows ");
        serial_write_dec((uint64_t)n);
        serial_write(" entries, ");
        serial_write_dec((uint64_t)bytes);
        serial_write(" bytes\n");
    } else {
        serial_write("shell: dir ");
        serial_write(path);
        serial_write(" shows ");
        serial_write_dec((uint64_t)n);
        serial_write(" entries, ");
        serial_write_dec((uint64_t)bytes);
        serial_write(" bytes\n");
    }
    if (ents != NULL) kfree(ents);
    shell_set_errorlevel(0);
}

#include "shell_findstr16.inc"

static int for_wild_match(const char *pat, const char *s);
static unsigned long shell_ulong(const char *s);

static int shell_read_key_sync(void)
{
    if (shell_input_bound()) {
        char ch;
        if (shell_input_read(&ch, 1) == 0)
            return -1;
        return (unsigned char)ch;
    }
    for (;;) {
        int c = keyboard_take_char();
        if (c < 0) {
            __asm__ volatile("sti; hlt");
            continue;
        }
        return c;
    }
}

static void cmd_choice(int argc, const char *const *argv)
{
    const char *src = "YN";
    const char *msg = NULL;
    int no_prompt = 0, timeout_s = 0, has_def = 0;
    char defch = 0;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/c") && i + 1 < argc) src = argv[++i];
        else if (ci_equal(argv[i], "/n")) no_prompt = 1;
        else if (ci_equal(argv[i], "/m") && i + 1 < argc) msg = argv[++i];
        else if (ci_equal(argv[i], "/t") && i + 1 < argc) timeout_s = (int)shell_ulong(argv[++i]);
        else if (ci_equal(argv[i], "/d") && i + 1 < argc) {
            const char *d = argv[++i];
            if (d[0] != '\0') { defch = upper(d[0]); has_def = 1; }
        }
    }
    char choices[16];
    int cn = 0;
    for (int i = 0; src[i] && cn < 15; i++) {
        if (src[i] == ' ' || src[i] == ',') continue;
        choices[cn++] = upper(src[i]);
    }
    choices[cn] = '\0';
    if (cn == 0) {
        put_line("CHOICE ATTEND /C DES CHOIX.");
        serial_write("shell: choice refused - empty choice list\n");
        shell_set_errorlevel(1);
        return;
    }
    int def_idx = -1;
    if (has_def) {
        for (int i = 0; i < cn; i++) if (choices[i] == defch) { def_idx = i; break; }
        if (def_idx < 0) {
            put_line("CHOICE: CHOIX PAR DEFAUT INVALIDE.");
            serial_write("shell: choice refused - bad default\n");
            shell_set_errorlevel(1);
            return;
        }
    }
    if (!no_prompt) {
        if (msg != NULL) put_line(msg);
        put_line("CHOIX ?");
    }
    serial_write("shell: choice prompt c=");
    serial_write(choices);
    if (timeout_s > 0) {
        serial_write(" timeout=");
        serial_write_dec((uint64_t)timeout_s);
    }
    serial_write("\n");
    int idx = -1;
    uint64_t deadline = timer_ticks() + (uint64_t)(timeout_s > 0 ? timeout_s : 0) * 100u;
    for (;;) {
        int c;
        if (timeout_s > 0) {
            if (shell_input_bound()) {
                c = shell_read_key_sync();
            } else {
                c = keyboard_take_char();
                if (c < 0) {
                    if (timer_ticks() >= deadline) {
                        if (has_def && def_idx >= 0) {
                            char dk[2]; dk[0] = choices[def_idx]; dk[1] = '\0';
                            put_line("DELAI EXPIRE - CHOIX PAR DEFAUT.");
                            put_line("CHOIX RETENU.");
                            serial_write("shell: choice timeout default=");
                            serial_write(dk);
                            serial_write(" picked=");
                            serial_write(dk);
                            serial_write(" errorlevel=");
                            serial_write_dec((uint64_t)(def_idx + 1));
                            serial_write("\n");
                            shell_set_errorlevel(def_idx + 1);
                            return;
                        }
                        put_line("DELAI EXPIRE - AUCUN CHOIX.");
                        serial_write("shell: choice timeout errorlevel=0\n");
                        shell_set_errorlevel(0);
                        return;
                    }
                    __asm__ volatile("sti; hlt");
                    continue;
                }
            }
        } else {
            c = shell_read_key_sync();
        }
        if (c < 0) continue;
        char ch = upper((char)c);
        if (ch == '\r' || ch == '\n') continue;
        for (int i = 0; i < cn; i++)
            if (choices[i] == ch) { idx = i; break; }
        if (idx >= 0) break;
        if (timeout_s > 0 && timer_ticks() >= deadline) {
            /* L'essai fatal est traite en tete de boucle au tour suivant. */
            continue;
        }
    }
    char pk[2]; pk[0] = choices[idx]; pk[1] = '\0';
    put_line("CHOIX RETENU.");
    serial_write("shell: choice c=");
    serial_write(choices);
    serial_write(" picked=");
    serial_write(pk);
    serial_write(" errorlevel=");
    serial_write_dec((uint64_t)(idx + 1));
    serial_write("\n");
    shell_set_errorlevel(idx + 1);
}

static void attrib_log_apply(const char *path, int sh, int sr, int ss, int sa)
{
    int rr = vfs_is_readonly(path), ssy = vfs_is_system(path), hh = vfs_is_hidden(path), aa = vfs_is_archive(path);
    put_line("ATTRIBUTS APPLIQUES");
    serial_write("shell: attrib ");
    if (sh >= 0) serial_write(sh ? "+h " : "-h ");
    if (sr >= 0) serial_write(sr ? "+r " : "-r ");
    if (ss >= 0) serial_write(ss ? "+s " : "-s ");
    if (sa >= 0) serial_write(sa ? "+a " : "-a ");
    serial_write(path);
    serial_write(" r="); serial_write_dec((uint64_t)rr);
    serial_write(" s="); serial_write_dec((uint64_t)ssy);
    serial_write(" h="); serial_write_dec((uint64_t)hh);
    serial_write(" a="); serial_write_dec((uint64_t)aa);
    serial_write("\n");
}

static int attrib_apply(const char *path, int sh, int sr, int ss, int sa)
{
    int64_t r = 0;
    if (r == 0 && sh >= 0) r = vfs_set_hidden(path, sh);
    if (r == 0 && sr >= 0) r = vfs_set_readonly(path, sr);
    if (r == 0 && ss >= 0) r = vfs_set_system(path, ss);
    if (r == 0 && sa >= 0) r = vfs_set_archive(path, sa);
    if (r != 0) {
        put_line("ATTRIBUT REFUSE");
        serial_write("shell: attrib failed ");
        serial_write(path);
        serial_write("\n");
        return 0;
    }
    attrib_log_apply(path, sh, sr, ss, sa);
    return 1;
}

static void cmd_attrib(int argc, const char *const *argv)
{
    int set_h = -1, set_r = -1, set_s = -1, set_a = -1;
    int rec = 0, dirs = 0;
    const char *arg = NULL;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "+h")) set_h = 1;
        else if (ci_equal(argv[i], "-h")) set_h = 0;
        else if (ci_equal(argv[i], "+r")) set_r = 1;
        else if (ci_equal(argv[i], "-r")) set_r = 0;
        else if (ci_equal(argv[i], "+s")) set_s = 1;
        else if (ci_equal(argv[i], "-s")) set_s = 0;
        else if (ci_equal(argv[i], "+a")) set_a = 1;
        else if (ci_equal(argv[i], "-a")) set_a = 0;
        else if (ci_equal(argv[i], "/s")) rec = 1;
        else if (ci_equal(argv[i], "/d")) dirs = 1;
        else arg = argv[i];
    }
    if (arg == NULL) {
        put_line("USAGE: ATTRIB [+A|-A] [+H|-H] [+R|-R] [+S|-S] [/S] [/D] <CHEMIN>");
        shell_set_errorlevel(1);
        return;
    }
    char path[160];
    if (arg[0] != '/' && shell_path(arg, path, sizeof path) == 0)
        arg = path;
    int query = (set_h < 0 && set_r < 0 && set_s < 0 && set_a < 0);
    if (query) {
        if (!vfs_exists(arg) && !shell_is_dir(arg)) {
            put_line("ATTRIBUT REFUSE");
            serial_write("shell: attrib query missing ");
            serial_write(arg);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        int rr = vfs_is_readonly(arg), ssy = vfs_is_system(arg), hh = vfs_is_hidden(arg), aa = vfs_is_archive(arg);
        put_line("ATTRIBUTS DU FICHIER.");
        serial_write("shell: attrib query ");
        serial_write(arg);
        serial_write(" r="); serial_write_dec((uint64_t)rr);
        serial_write(" s="); serial_write_dec((uint64_t)ssy);
        serial_write(" h="); serial_write_dec((uint64_t)hh);
        serial_write(" a="); serial_write_dec((uint64_t)aa);
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    int ok = 1;
    if (shell_is_dir(arg)) {
        if (!rec) {
            ok = attrib_apply(arg, set_h, set_r, set_s, set_a);
        } else {
            char prefix[168]; int pn = 0;
            for (int i = (arg[0] == '/') ? 1 : 0; arg[i] && pn < (int)sizeof prefix - 2; i++) prefix[pn++] = arg[i];
            if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
            prefix[pn] = '\0';
            struct wc_dirent de;
            for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
                int k = 0;
                while (prefix[k] && de.name[k] == prefix[k]) k++;
                if (prefix[k] != '\0' || de.name[k] == '\0') continue;
                int isd = vfs_isdir(de.name) == 1;
                if (isd && !dirs) continue;
                if (!isd && dirs) continue;
                char full[192]; int fn = 0;
                full[fn++] = '/';
                for (int q = 0; de.name[q] && fn < (int)sizeof full - 1; q++) full[fn++] = de.name[q];
                full[fn] = '\0';
                if (!attrib_apply(full, set_h, set_r, set_s, set_a)) ok = 0;
            }
        }
    } else {
        ok = attrib_apply(arg, set_h, set_r, set_s, set_a);
    }
    if (ok) { disk_save(); shell_set_errorlevel(0); }
    else shell_set_errorlevel(1);
}

static void cmd_del(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: DEL [/S] [/Q] <CHEMIN>");
        shell_set_errorlevel(1);
        return;
    }
    int rec = 0;
    const char *raw = argv[1];
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/s")) rec = 1;
        else if (ci_equal(argv[i], "/q") || ci_equal(argv[i], "/p") || ci_equal(argv[i], "/f")) { }
        else raw = argv[i];
    }
    if (rec) {
        char resolved[160];
        const char *rp = raw;
        if (shell_path(raw, resolved, sizeof resolved) == 0)
            rp = resolved;
        char dir[160], pat[64];
        int dn = 0, slash = -1;
        for (int i = 0; rp[i]; i++) if (rp[i] == '/') slash = i;
        if (slash >= 0) {
            for (int i = 0; i < slash && i < (int)sizeof dir - 1; i++) dir[dn++] = rp[i];
            dir[dn] = '\0';
            int pn = 0;
            for (int i = slash + 1; rp[i] && pn < (int)sizeof pat - 1; i++) pat[pn++] = rp[i];
            pat[pn] = '\0';
        } else {
            dir[0] = '\0';
            int pn = 0;
            for (int i = 0; rp[i] && pn < (int)sizeof pat - 1; i++) pat[pn++] = rp[i];
            pat[pn] = '\0';
        }
        int deleted = 0;
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; ) {
            if (vfs_isdir(de.name) == 1) { i++; continue; }
            const char *rest = de.name;
            if (dir[0] != '\0') {
                int k = 0;
                while (dir[k] && de.name[k] == dir[k]) k++;
                if (dir[k] != '\0' || de.name[k] != '/') { i++; continue; }
                rest = de.name + k + 1;
            }
            if (rest[0] == '\0') { i++; continue; }
            const char *base = rest;
            for (const char *q = rest; *q; q++) if (*q == '/') base = q + 1;
            if (!for_wild_match(pat, base)) { i++; continue; }
            if (vfs_remove(de.name) == 0) { deleted++; continue; }
            i++;
        }
        if (deleted > 0) disk_save();
        put_line(deleted > 0 ? "FICHIERS SUPPRIMES" : "AUCUN FICHIER CORRESPONDANT.");
        serial_write("shell: del /s ");
        serial_write(rp);
        serial_write(" deleted=");
        serial_write_dec((uint64_t)deleted);
        serial_write("\n");
        shell_set_errorlevel(deleted > 0 ? 0 : 1);
        return;
    }
    if (0) {
        char full[96]; int fi = 0;
        if (fat_cwd_path[0] != '\0') {
            for (int i = 0; fat_cwd_path[i] && fi < 90; i++) full[fi++] = fat_cwd_path[i];
            if (fi < 90) full[fi++] = '/';
        }
        for (int i = 0; argv[1][i] && fi < 94; i++) full[fi++] = argv[1][i];
        full[fi] = '\0';
        if (fat16_delete_p(full[0] ? full : argv[1]) == 0) {
            put_line("FICHIER SUPPRIME");
            serial_write("shell: deleted ");
            serial_write(full);
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("SUPPRESSION REFUSEE");
            shell_set_errorlevel(1);
        }
        return;
    }

    char resolved[160];
    const char *path = raw;
    int cwd_drive_d = shell_cwd[0] && shell_cwd[1] == ':';
    if ((path[0] != '/' || cwd_drive_d) && !(path[0] == 'C' && path[1] == ':') &&
        shell_path(path, resolved, sizeof resolved) == 0)
        path = resolved;

    int64_t r = vfs_remove(path);
    if (r == 0) {
        unsigned files;
        unsigned long bytes;
        count_files(&files, &bytes);
        put_line("FICHIER SUPPRIME DU STOCKAGE ECRIVABLE");
        serial_write("shell: deleted ");
        serial_write(path);
        serial_write(" - ");
        serial_write_dec((uint64_t)files);
        serial_write(" entries left in the file layer\n");
        disk_save();
        shell_set_errorlevel(0);
        return;
    }

    put_line("SUPPRESSION REFUSEE");
    serial_write("shell: del refused ");
    serial_write(argv[1]);
    if (r == WC_EPERM)
        serial_write(" - the archive is read-only\n");
    else if (r == WC_ENOENT)
        serial_write(" - no such file\n");
    else if (r == WC_EBUSY)
        serial_write(" - a descriptor still holds it\n");
    else
        serial_write(" - not a name the store can hold\n");
    shell_set_errorlevel(1);
}

static void cmd_ren(int argc, const char *const *argv)
{
    if (argc < 3) {
        put_line("USAGE: REN <ANCIEN> <NOUVEAU>");
        shell_set_errorlevel(1);
        return;
    }

    char from[96], to[96];
    const char *a = argv[1], *b = argv[2];
    int cwd_drive_rn = shell_cwd[0] && shell_cwd[1] == ':';
    if ((a[0] != '/' || cwd_drive_rn) && shell_path(a, from, sizeof from) == 0)
        a = from;
    if ((b[0] != '/' || cwd_drive_rn) && shell_path(b, to, sizeof to) == 0)
        b = to;

    int64_t r = vfs_rename(a, b);
    if (r == 0) {
        put_line("FICHIER RENOME DANS LE STOCKAGE ECRIVABLE");
        serial_write("shell: renamed ");
        serial_write(a);
        serial_write(" -> ");
        serial_write(b);
        serial_write("\n");
        disk_save();
        shell_set_errorlevel(0);
        return;
    }

    put_line("RENOMMAGE REFUSE");
    serial_write("shell: ren refused ");
    serial_write(argv[1]);
    if (r == WC_EPERM)
        serial_write(" - the archive is read-only\n");
    else if (r == WC_ENOENT)
        serial_write(" - no such file\n");
    else if (r == WC_EEXIST)
        serial_write(" -> the new name is already taken\n");
    else if (r == WC_EBUSY)
        serial_write(" - a descriptor still holds it\n");
    else
        serial_write(" - not a name the store can hold\n");
    shell_set_errorlevel(1);
}


/* cmd's `move` — the file verb that is NOT just a rename. `ren` refuses when the
 * destination name is already taken (WC_EEXIST); Windows `move` overwrites it,
 * dropping the file that was in the way and landing the source in its place. So
 * the whole difference is what happens on EEXIST: clear the destination, then
 * move onto the freed name. And the invariant a refused operation must keep is
 * the one cmd_ren already promises — if the move does not happen, the source is
 * exactly where it was. That is why the rename is attempted whole first and the
 * destination is only deleted once that attempt has proved it occupied: a plain
 * ENOENT or a read-only archive source never reaches the delete at all.
 *
 * cmd scripts pass `/Y` to suppress the overwrite confirmation prompt. There is
 * no interactive prompt on this shell, so the overwrite is always the behaviour
 * and `/Y` is accepted and simply does nothing extra — the switch a real script
 * leans on is parsed so the line still resolves to the right source and target,
 * and cmd reads a switch in any case, so `/y` and `/Y` are the same word here. */
static void cmd_move(int argc, const char *const *argv)
{
    int a = 1;
    if (argc >= 4 && ci_equal(argv[1], "/y"))
        a = 2;                        /* skip cmd's no-confirm switch */
    if (argc - a < 2) {
        put_line("USAGE: MOVE <ANCIEN> <NOUVEAU>");
        shell_set_errorlevel(1);
        return;
    }
    const char *from = argv[a];
    const char *to   = argv[a + 1];
    char from_buf[96], to_buf[96];
    int cwd_drive_mv = shell_cwd[0] && shell_cwd[1] == ':';
    if ((from[0] != '/' || cwd_drive_mv) && shell_path(from, from_buf, sizeof from_buf) == 0)
        from = from_buf;
    if ((to[0] != '/' || cwd_drive_mv) && shell_path(to, to_buf, sizeof to_buf) == 0)
        to = to_buf;

    int64_t r = vfs_rename(from, to);
    int replaced = 0;
    if (r == WC_EEXIST) {
        int64_t d = vfs_remove(to);   /* cmd's move replaces the file in the way */
        if (d == 0) {
            r = vfs_rename(from, to);
            replaced = 1;
        } else {
            r = d;                    /* report why the way would not clear */
        }
    }

    if (r == 0) {
        put_line("FICHIER DEPLACE DANS LE STOCKAGE ECRIVABLE");
        serial_write("shell: moved ");
        serial_write(from);
        serial_write(" -> ");
        serial_write(to);
        serial_write(replaced ? " (replaced existing)\n" : "\n");
        disk_save();
        shell_set_errorlevel(0);
        return;
    }

    put_line("DEPLACEMENT REFUSE");
    serial_write("shell: move refused ");
    serial_write(from);
    if (r == WC_EPERM)
        serial_write(" - the archive is read-only\n");
    else if (r == WC_ENOENT)
        serial_write(" - no such file\n");
    else if (r == WC_EBUSY)
        serial_write(" - source or destination is held open\n");
    else
        serial_write(" - not a name the store can hold\n");
    shell_set_errorlevel(1);
}


/* --- cmd / PowerShell helpers added in v0.1.77 --------------------------
 * The command interpreter is one file, so these forward declarations let the
 * dispatcher below stay above the implementations that need the environment,
 * the path resolver and the batch reader in scope. */
static void cmd_cd(int argc, const char *const *argv);
static void cmd_md(int argc, const char *const *argv);
static void cmd_type(int argc, const char *const *argv);
static void cmd_more(int argc, const char *const *argv);
static void cmd_rd(int argc, const char *const *argv);
static void cmd_pushd(int argc, const char *const *argv);
static void cmd_popd(int argc, const char *const *argv);
static void cmd_path(int argc, const char *const *argv);
static void cmd_copy(int argc, const char *const *argv);
static void cmd_xcopy(int argc, const char *const *argv);
static void cmd_robocopy(int argc, const char *const *argv);
static void cmd_start(int argc, const char *const *argv);
static void cmd_explorer(int argc, const char *const *argv);
static void cmd_tasklist(void);
static void cmd_taskkill(int argc, const char *const *argv);
static void cmd_renice(int argc, const char *const *argv);
static void cmd_launchprio(int argc, const char *const *argv);
static void cmd_kstack(int argc, const char *const *argv);
static void cmd_meminfo(int argc, const char *const *argv);
static void cmd_mmstats(int argc, const char *const *argv);
static void cmd_memfree(int argc, const char *const *argv);
static void cmd_drivers(int argc, const char *const *argv);
static void cmd_mounts(int argc, const char *const *argv);
static void cmd_modules(int argc, const char *const *argv);
static void cmd_modtest(int argc, const char *const *argv);
static void cmd_heapbench(int argc, const char *const *argv);
static void cmd_sockets(int argc, const char *const *argv);
static void cmd_diskcache(int argc, const char *const *argv);
static void cmd_kstackfault(int argc, const char *const *argv);
static void cmd_perf(int argc, const char *const *argv);
static void cmd_memload(int argc, const char *const *argv);
static void cmd_mempressure(int argc, const char *const *argv);
static void cmd_kerrtest(int argc, const char *const *argv);
static void cmd_kpanic(int argc, const char *const *argv);
static void cmd_dmesg(int argc, const char *const *argv);
static void cmd_errlog(int argc, const char *const *argv);
static void cmd_color(int argc, const char *const *argv);
static void cmd_title(int argc, const char *const *argv);
static void cmd_wt(int argc, const char *const *argv);
static void cmd_ver(int argc, const char *const *argv);
static void cmd_tree(int argc, const char *const *argv);
static void cmd_reg(int argc, const char *const *argv);
static void cmd_sc(int argc, const char *const *argv);
static void cmd_schtasks(int argc, const char *const *argv);
static void cmd_net(int argc, const char *const *argv);
static void cmd_chkdsk(int argc, const char *const *argv);
static void cmd_ipconfig(int argc, const char *const *argv);
static void cmd_ping(int argc, const char *const *argv);
static void cmd_dns(int argc, const char *const *argv);
static void cmd_beep(int argc, const char *const *argv);
static int  do_setlocal(const char *work, const char *who);
static void cmd_tar(int argc, const char *const *argv, const char *origin);
static void cmd_curl(int argc, const char *const *argv);
static void cmd_findstr(int argc, const char *const *argv);
static void cmd_where(int argc, const char *const *argv);
static void cmd_comp(int argc, const char *const *argv);
static void cmd_fcb(int argc, const char *const *argv);
static int tl_add(char *row, int n, const char *s, int cap);
static int tl_dec(char *row, int n, unsigned long v, int cap);
static void cmd_systeminfo(void);
static void cmd_cmd_raw(const char *rest);
static void cmd_timeout(int argc, const char *const *argv);
static int  do_assoc(const char *work, const char *who);
static int  do_ftype(const char *work, const char *who);
static unsigned long shell_ulong(const char *s);
static void cmd_volumes(void)
{
    int n = volume_count();
    put_line("LECTEURS:");
    for (int i = 0; i < n; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) != 0) continue;
        char row[SHELL_COLS + 1]; int r = 0;
        row[r++] = v.letter; row[r++] = ':'; row[r++] = ' ';
        for (int k = 0; v.label[k] && r < 18; k++) row[r++] = v.label[k];
        while (r < 18) row[r++] = ' ';
        for (int k = 0; v.fstype[k] && r < 27; k++) row[r++] = v.fstype[k];
        while (r < 27) row[r++] = ' ';
        char dg[24]; int m = 0; uint64_t val = v.total_bytes;
        if (!val) dg[m++] = '0';
        while (val) { dg[m++] = (char)('0' + val % 10); val /= 10; }
        while (m > 0 && r < SHELL_COLS - 1) row[r++] = dg[--m];
        row[r] = '\0';
        put_line(row);
        serial_write("shell: volume ");
        char l[3]; l[0] = v.letter; l[1] = ':'; l[2] = '\0';
        serial_write(l);
        serial_write(" "); serial_write(v.fstype);
        serial_write(" \""); serial_write(v.label); serial_write("\" total=");
        serial_write_dec(v.total_bytes);
        serial_write(" free="); serial_write_dec(v.free_bytes);
        serial_write(" ata="); serial_write_signed((int)v.ata_slot);
        serial_write("\n");
    }
    put_line("DISQUES ATA:");
    for (int s = 0; s < ATA_MAX_DEV; s++) {
        const struct ata_dev_info *di = ata_dev(s);
        if (!di || !di->present) continue;
        char row[SHELL_COLS + 1]; int r = 0;
        const char *sn = ata_dev_slot_name(s);
        for (int k = 0; sn[k] && r < 22; k++) row[r++] = sn[k];
        while (r < 22) row[r++] = ' ';
        for (int k = 0; di->model[k] && r < SHELL_COLS - 1; k++) row[r++] = di->model[k];
        row[r] = '\0';
        put_line(row);
        serial_write("shell: ata "); serial_write_dec((uint64_t)s);
        serial_write(" "); serial_write(sn);
        serial_write(" model="); serial_write(di->model);
        serial_write(" sectors="); serial_write_dec(di->sectors);
        serial_write(" lba48="); serial_write(di->lba48 ? "1" : "0");
        serial_write("\n");
    }
}

static int  do_endlocal(const char *work, const char *who);
static void cmd_powershell_raw(const char *rest);
static int  shell_path(const char *in, char *out, int cap);
static int  shell_is_dir(const char *path);
static const char *shell_base(const char *path);
static int  shell_copy_file(const char *from, const char *to);

/* One command line, wherever it came from. `line` is written in place — spaces
 * become NULs so argv[] points into it and there is no second copy to keep in
 * sync — and the buffer belongs to the caller, which is what lets a typed line
 * live in `input` and a script line live in `bat_line` while both go through
 * this one dispatcher. `origin` names which one it was. */
/* Run /bin/sh in the terminal that is asking, not in a new program window.
 * The synchronous launch path (pipe_running, no capture) drives the process
 * to completion while its output lands in the terminal scrollback. */
static int run_shell_line(const char *script, int have_c, const char *origin)
{
    const char *argv[3];
    int argc;
    if (have_c) {
        argv[0] = "sh";
        argv[1] = "-c";
        argv[2] = script;
        argc = 3;
    } else {
        argv[0] = "sh";
        argv[1] = script;
        argc = 2;
    }
    int save_running = pipe_running;
    int save_capture = pipe_capture;
    int save_slot = pipe_slot;
    const char *save_in = pipe_in;
    uint64_t save_len = pipe_in_len;
    uint64_t save_pos = pipe_in_pos;
    int save_bound = pipe_in_bound;
    pipe_running = 1;
    pipe_capture = 0;
    pipe_in = NULL;
    pipe_in_len = 0;
    pipe_in_pos = 0;
    pipe_in_bound = 0;
    int r = launch(argc, argv, "running", origin);
    pipe_running = save_running;
    pipe_capture = save_capture;
    pipe_slot = save_slot;
    pipe_in = save_in;
    pipe_in_len = save_len;
    pipe_in_pos = save_pos;
    pipe_in_bound = save_bound;
    return r;
}

/* Unix-only tool names that cmd does not own as built-ins: typing one at the
 * cmd prompt runs /bin/<name> synchronously in this terminal. cmd built-ins
 * (mkdir, rmdir, cp, ps, kill) keep their cmd behaviour from the prompt;
 * `sh -c ...` reaches the /bin versions through $PATH. */
static int unix_direct_cmd(const char *name)
{
    static const char *const names[] = {
        "mv", "rm", "touch", "grep", "head", "tail", "wc", "uname",
        "env", "which", "tee", "sed", "rusthello",
        "ln", "readlink", "stat", "chmod", "chown", "umask",
        "posixdemo", "sleep",
    };
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
        if (strcmp(name, names[i]) == 0)
            return 1;
    return 0;
}

static int run_unix_program(int argc, const char *const *argv,
                            const char *origin)
{
    int save_running = pipe_running;
    int save_capture = pipe_capture;
    int save_slot = pipe_slot;
    const char *save_in = pipe_in;
    uint64_t save_len = pipe_in_len;
    uint64_t save_pos = pipe_in_pos;
    int save_bound = pipe_in_bound;
    pipe_running = 1;
    pipe_capture = 0;
    pipe_in = NULL;
    pipe_in_len = 0;
    pipe_in_pos = 0;
    pipe_in_bound = 0;
    int r = launch(argc, argv, "running", origin);
    pipe_running = save_running;
    pipe_capture = save_capture;
    pipe_slot = save_slot;
    pipe_in = save_in;
    pipe_in_len = save_len;
    pipe_in_pos = save_pos;
    pipe_in_bound = save_bound;
    return r;
}

static int sh_try_raw(char *line, int len, const char *origin)
{
    if (!(len >= 2 && line[0] == 's' && line[1] == 'h' &&
          (len == 2 || line[2] == ' ' || line[2] == '\t')))
        return 0;
    int p = 2;
    while (p < len && (line[p] == ' ' || line[p] == '\t')) p++;
    if (p >= len)
        return 0;               /* bare `sh`: normal launcher (interactive window) */
    int have_c = 0;
    if (p + 2 <= len && line[p] == '-' && line[p + 1] == 'c' &&
        (p + 2 == len || line[p + 2] == ' ' || line[p + 2] == '\t')) {
        have_c = 1;
        p += 2;
        while (p < len && (line[p] == ' ' || line[p] == '\t')) p++;
    }
    int s = p, e = len;
    while (e > s && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
    if (e - s >= 2 && ((line[s] == '"' && line[e - 1] == '"') ||
                       (line[s] == '\'' && line[e - 1] == '\''))) {
        s++; e--;
    }
    if (e <= s) {
        put_line("sh: requires a command string");
        return 1;
    }
    char script[SHELL_COLS + 1];
    int sn = 0;
    for (int i = s; i < e && sn < SHELL_COLS; i++)
        script[sn++] = line[i];
    script[sn] = '\0';
    run_shell_line(script, have_c, origin);
    return 1;
}

/* Lot 15 : curl garde ses guillemets jusqu'au parseur d'options, comme le
 * vrai curl : `-H "X-Test: windclone"` et `-d "a=1&b=2"` restent un mot. */
static void cmd_curl_raw(const char *rest)
{
    static char cargs[24][256];
    static const char *argv[24];
    int argc = 0;
    argv[argc++] = "curl";
    const char *p = rest;
    while (*p != '\0' && argc < 24) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        int n = 0, q = 0;
        while (*p != '\0' && (q || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') { q = !q; p++; continue; }
            if (n < 255) cargs[argc][n++] = *p;
            p++;
        }
        cargs[argc][n] = '\0';
        argv[argc] = cargs[argc];
        argc++;
    }
    cmd_curl(argc, argv);
}

/* Lot 17 : findstr accepte jusqu'a 64 motifs, donc plus que USER_ARG_MAX.
 * La ligne est decoupee ici en gardant les guillemets (le moteur les retire),
 * sans la limite de 16 mots du tokeniser general. */
static void cmd_findstr_raw(const char *rest)
{
    static char fargs[96][260];
    static const char *argv[96];
    int argc = 0;
    argv[argc++] = "findstr";
    const char *p = rest;
    while (*p != '\0' && argc < 96) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        int n = 0, q = 0;
        while (*p != '\0' && (q || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') q = !q;
            if (n < 259) fargs[argc][n++] = *p;
            p++;
        }
        fargs[argc][n] = '\0';
        argv[argc] = fargs[argc];
        argc++;
    }
    cmd_findstr(argc, argv);
}

static void run_line(char *line, int len, const char *origin)
{
    if (sh_try_raw(line, len, origin))
        return;
    if (is_word(line, "cmd")) {
        cmd_cmd_raw(line + 3);
        return;
    }
    if (is_word(line, "cmd.exe")) {
        cmd_cmd_raw(line + 7);
        return;
    }
    if (is_word(line, "curl")) {
        cmd_curl_raw(line + 4);
        return;
    }
    if (is_word(line, "findstr")) {
        cmd_findstr_raw(line + 7);
        return;
    }

    /* PowerShell owns the rest of the raw line, quotes included. The ordinary
     * tokeniser below cuts on spaces and would turn `-Command "Get-ChildItem
     * /tmp"` into three words, so this one command is parsed before it. */
    if (is_word(line, "powershell")) {
        cmd_powershell_raw(line + 10);
        return;
    }

    const char *argv[USER_ARG_MAX];
    int argc = 0;
    int i = 0;

    while (i < len && argc < USER_ARG_MAX) {
        while (i < len && line[i] == ' ')
            line[i++] = '\0';
        if (i >= len)
            break;
        argv[argc++] = &line[i];
        while (i < len && line[i] != ' ')
            i++;
    }

    /* The cap can fill while more words are still pending. Each argument is
     * only NUL-terminated when the next iteration turns its following space
     * into '\0', so the last kept argument would otherwise run on through the
     * un-null'd spaces and swallow the rest of the line as one folded string.
     * `i` sits on the delimiter we stopped at; cut the argument there. */
    if (argc == USER_ARG_MAX && i < len)
        line[i] = '\0';

    if (argc == 0)
        return;                       /* nothing but spaces */
    /* A typed *.exe that is a real PE runs through the PE loader (v0.1.508);
     * an unknown name still falls through to the ordinary refusal below. */
    if (pe_name_exe(argv[0])) {
        char pepath[PROGRAM_PATH_MAX];
        if (pe_path_ok(argv[0], pepath, (int)sizeof pepath)) {
            int pe_code = 0;
            serial_write("shell: running '");
            serial_write(argv[0]);
            serial_write("' ");
            serial_write(origin);
            serial_write("\n");
            int pr = pe_win32_run(pepath, &pe_code, argc, argv);
            if (pr != 0) {
                put_line("PE INVALIDE");
                shell_set_errorlevel(1);
            } else {
                serial_write("pe: exit=");
                serial_write_dec((uint64_t)(pe_code < 0 ? 0 : pe_code));
                serial_write("\n");
                shell_set_errorlevel(pe_code);
            }
            return;
        }
    }
    if (unix_direct_cmd(argv[0]) || ci_equal(argv[0], "winget") ||
        ci_equal(argv[0], "apt")) {
        if (ci_equal(argv[0], "winget"))
            argv[0] = "winget";
        else if (ci_equal(argv[0], "apt"))
            argv[0] = "apt";
        run_unix_program(argc, argv, origin);
        return;
    }
    if (ci_equal(argv[0], "help"))
        cmd_help();
    else if (ci_equal(argv[0], "helphtml") || ci_equal(argv[0], "aide")) {
        desktop_open_help_html(argc > 1 ? argv[1] : NULL);
    }
    else if (ci_equal(argv[0], "run")) {
        if (argc < 2) {
            put_line("USAGE: RUN <PROGRAMME>");
            return;
        }
        launch(argc - 1, argv + 1, "running", "from the prompt");
    }
    else if (ci_equal(argv[0], "about"))
        cmd_about();
    else if (ci_equal(argv[0], "clear") || ci_equal(argv[0], "cls")) {
        surf_clear(&term);
        serial_write("shell: cls\n");
        shell_set_errorlevel(0);
    }
    else if (ci_equal(argv[0], "bat"))
        cmd_bat(argc, argv);
    else if (ci_equal(argv[0], "fetch"))
        cmd_fetch(argc, argv);
    else if (ci_equal(argv[0], "https"))
        cmd_https(argc, argv);
    else if (ci_equal(argv[0], "dir"))
        cmd_dir2(argc, argv);
    else if (ci_equal(argv[0], "cd") || ci_equal(argv[0], "chdir"))
        cmd_cd(argc, argv);
    else if (ci_equal(argv[0], "pushd"))
        cmd_pushd(argc, argv);
    else if (ci_equal(argv[0], "popd"))
        cmd_popd(argc, argv);
    else if (ci_equal(argv[0], "path"))
        cmd_path(argc, argv);
    else if (ci_equal(argv[0], "md") || ci_equal(argv[0], "mkdir"))
        cmd_md(argc, argv);
    else if (ci_equal(argv[0], "copy") || ci_equal(argv[0], "cp"))
        cmd_copy(argc, argv);
    else if (ci_equal(argv[0], "xcopy"))
        cmd_xcopy(argc, argv);
    else if (ci_equal(argv[0], "robocopy"))
        cmd_robocopy(argc, argv);
    else if (ci_equal(argv[0], "rd") || ci_equal(argv[0], "rmdir"))
        cmd_rd(argc, argv);
    else if (ci_equal(argv[0], "del") || ci_equal(argv[0], "erase"))
        cmd_del(argc, argv);
    else if (ci_equal(argv[0], "attrib"))
        cmd_attrib(argc, argv);
    else if (ci_equal(argv[0], "type"))
        cmd_type(argc, argv);
    else if (ci_equal(argv[0], "more"))
        cmd_more(argc, argv);
    else if (ci_equal(argv[0], "ren") || ci_equal(argv[0], "rename"))
        cmd_ren(argc, argv);
    else if (ci_equal(argv[0], "move"))
        cmd_move(argc, argv);
    else if (ci_equal(argv[0], "color"))
        cmd_color(argc, argv);
    else if (ci_equal(argv[0], "title"))
        cmd_title(argc, argv);
    else if (ci_equal(argv[0], "wt"))
        cmd_wt(argc, argv);
    else if (ci_equal(argv[0], "ver"))
        cmd_ver(argc, argv);
    else if (ci_equal(argv[0], "tree"))
        cmd_tree(argc, argv);
    else if (ci_equal(argv[0], "findstr"))
        cmd_findstr(argc, argv);
    else if (ci_equal(argv[0], "tar"))
        cmd_tar(argc, argv, origin);
    else if (ci_equal(argv[0], "curl"))
        cmd_curl(argc, argv);
    else if (ci_equal(argv[0], "where"))
        cmd_where(argc, argv);
    else if (ci_equal(argv[0], "comp"))
        cmd_comp(argc, argv);
    else if (ci_equal(argv[0], "timeout"))
        cmd_timeout(argc, argv);
    else if (ci_equal(argv[0], "pause")) {
        put_line("APPUYEZ SUR UNE TOUCHE POUR CONTINUER...");
        if (bat_active) {
            serial_write("shell: pause non-blocking in script\n");
            shell_set_errorlevel(0);
        } else {
            shell_pause_wait = 1;
            serial_write("shell: pause waiting\n");
        }
    }
    else if (ci_equal(argv[0], "verify")) {
        static int verify_on = 0;
        if (argc >= 2) {
            if (ci_equal(argv[1], "on")) verify_on = 1;
            else if (ci_equal(argv[1], "off")) verify_on = 0;
        }
        put_line(verify_on ? "VERIFY IS ON" : "VERIFY IS OFF");
        serial_write("shell: verify on=");
        serial_write_dec((uint64_t)verify_on);
        serial_write("\n");
        shell_set_errorlevel(0);
    }
    else if (ci_equal(argv[0], "vol")) {
        char drive = (shell_cwd[0] && shell_cwd[1] == ':') ? shell_cwd[0] : 'C';
        struct wc_volume_info v;
        int ok = volume_by_letter(drive, &v);
        if (!ok && volume_count() > 0) {
            ok = (volume_get(0, &v) == 0);
            if (ok) drive = v.letter;
        }
        char row[SHELL_COLS + 1];
        int rn = 0;
        const char *p1 = " VOLUME DANS LECTEUR ";
        for (int i = 0; p1[i] && rn < SHELL_COLS; i++) row[rn++] = p1[i];
        if (rn < SHELL_COLS) row[rn++] = drive;
        if (rn < SHELL_COLS) row[rn++] = ':';
        row[rn] = '\0';
        put_line(row);
        put_line(" VOLUME SANS NOM");
        if (ok) {
            serial_write("shell: vol drive=");
            serial_write((char[]){ drive, ':', 0 });
            serial_write(" label=");
            serial_write(v.label[0] ? v.label : "SANS-NOM");
            serial_write(" fs=");
            serial_write(v.fstype);
            serial_write(" total=");
            serial_write_dec(v.total_bytes);
            serial_write(" free=");
            serial_write_dec(v.free_bytes);
            serial_write("\n");
        } else {
            serial_write("shell: vol drive=");
            serial_write((char[]){ drive, ':', 0 });
            serial_write(" label=SANS-NOM fs=none total=0 free=0\n");
        }
        shell_set_errorlevel(ok ? 0 : 1);
    }
    else if (ci_equal(argv[0], "setx")) {
        /* gere plus bas par do_setx ; ce cas ne doit pas lancer /bin */
    }
    else if (ci_equal(argv[0], "exit") && argc >= 2 &&
             (ci_equal(argv[1], "/b") || ci_equal(argv[1], "/B"))) {
        int code = 0;
        if (argc >= 3) {
            int sign = 1; const char *p = argv[2];
            if (*p == '-') { sign = -1; p++; }
            while (*p >= '0' && *p <= '9') { code = code * 10 + (*p - '0'); p++; }
            code *= sign;
        }
        shell_set_errorlevel(code);
        serial_write("shell: exit /b ");
        serial_write_dec((uint64_t)(code < 0 ? -code : code));
        serial_write("\n");
        if (bat_active) {
            bat_exit_code = code;
            bat_exit_req = 1;
            const char *g = "goto :eof";
            int gi = 0;
            while (g[gi] != '\0' && gi < 159) { bat_goto_req[gi] = g[gi]; gi++; }
            bat_goto_req[gi] = '\0';
        }
    }
    else if (ci_equal(argv[0], "ipconfig"))
        cmd_ipconfig(argc, argv);
    else if (ci_equal(argv[0], "ping"))
        cmd_ping(argc, argv);
    else if (ci_equal(argv[0], "tcpmulti"))
        cmd_tcpmulti(argc, argv);
    else if (ci_equal(argv[0], "dns"))
        cmd_dns(argc, argv);
    else if (ci_equal(argv[0], "beep"))
        cmd_beep(argc, argv);
    else if (ci_equal(argv[0], "start"))
        cmd_start(argc, argv);
    else if (ci_equal(argv[0], "explorer") || ci_equal(argv[0], "explorateur"))
        cmd_explorer(argc, argv);
    else if (ci_equal(argv[0], "tasklist") || ci_equal(argv[0], "ps"))
        cmd_tasklist();
    else if (ci_equal(argv[0], "systeminfo"))
        cmd_systeminfo();
    else if (ci_equal(argv[0], "renice") || ci_equal(argv[0], "prio"))
        cmd_renice(argc, argv);
    else if (ci_equal(argv[0], "launchprio"))
        cmd_launchprio(argc, argv);
    else if (ci_equal(argv[0], "kstack"))
        cmd_kstack(argc, argv);
    else if (ci_equal(argv[0], "meminfo"))
        cmd_meminfo(argc, argv);
    else if (ci_equal(argv[0], "mmstats"))
        cmd_mmstats(argc, argv);
    else if (ci_equal(argv[0], "memfree"))
        cmd_memfree(argc, argv);
    else if (ci_equal(argv[0], "drivers"))
        cmd_drivers(argc, argv);
    else if (ci_equal(argv[0], "mounts"))
        cmd_mounts(argc, argv);
    else if (ci_equal(argv[0], "modules") || ci_equal(argv[0], "lsmod"))
        cmd_modules(argc, argv);
    else if (ci_equal(argv[0], "modtest"))
        cmd_modtest(argc, argv);
    else if (ci_equal(argv[0], "heapbench"))
        cmd_heapbench(argc, argv);
    else if (ci_equal(argv[0], "sockets"))
        cmd_sockets(argc, argv);
    else if (ci_equal(argv[0], "diskcache"))
        cmd_diskcache(argc, argv);
    else if (ci_equal(argv[0], "kstackfault"))
        cmd_kstackfault(argc, argv);
    else if (ci_equal(argv[0], "perf") || ci_equal(argv[0], "stats"))
        cmd_perf(argc, argv);
    else if (ci_equal(argv[0], "memload"))
        cmd_memload(argc, argv);
    else if (ci_equal(argv[0], "mempressure"))
        cmd_mempressure(argc, argv);
    else if (ci_equal(argv[0], "kerrtest"))
        cmd_kerrtest(argc, argv);
    else if (ci_equal(argv[0], "kpanic"))
        cmd_kpanic(argc, argv);
    else if (ci_equal(argv[0], "choice"))
        cmd_choice(argc, argv);
    else if (ci_equal(argv[0], "find") || ci_equal(argv[0], "sort") || ci_equal(argv[0], "fc")) {
        if (ci_equal(argv[0], "fc")) {
            for (int k = 1; k < argc; k++)
                if (ci_equal(argv[k], "/b")) { cmd_fcb(argc, argv); return; }
        }
        /* The /bin tools require leading-slash paths; resolve relative names
         * against the current directory before launching them. */
        const char *wargv[USER_ARG_MAX];
        char wbuf[USER_ARG_MAX][192];
        int wn = 0;
        for (int k = 0; k < argc && k < USER_ARG_MAX; k++) wargv[k] = argv[k];
        for (int k = 1; k < argc; k++) {
            const char *a = argv[k];
            if (a[0] == '/' || a[0] == '-' || a[0] == '+') continue;
            int has_colon = 0;
            for (int q = 0; a[q]; q++) if (a[q] == ':') has_colon = 1;
            if (has_colon) continue;
            char rel[160];
            if (shell_path(a, rel, sizeof rel) != 0) continue;
            if (!vfs_exists(rel) && !shell_is_dir(rel)) continue;
            wbuf[wn][0] = '/';
            int l = 0;
            while (rel[l] && l < 190) { wbuf[wn][l + 1] = rel[l]; l++; }
            wbuf[wn][l + 1] = '\0';
            serial_write("shell: resolve ");
            serial_write(argv[0]);
            serial_write(" ");
            serial_write(a);
            serial_write(" -> ");
            serial_write(wbuf[wn]);
            serial_write("\n");
            wargv[k] = wbuf[wn++];
        }
        cmd_program(argc, wargv, origin);
    }
    else if (ci_equal(argv[0], "taskkill") || ci_equal(argv[0], "kill"))
        cmd_taskkill(argc, argv);
    else if (ci_equal(argv[0], "reg"))
        cmd_reg(argc, argv);
    else if (ci_equal(argv[0], "sc"))
        cmd_sc(argc, argv);
    else if (ci_equal(argv[0], "schtasks"))
        cmd_schtasks(argc, argv);
    else if (ci_equal(argv[0], "net"))
        cmd_net(argc, argv);
    else if (ci_equal(argv[0], "chkdsk"))
        cmd_chkdsk(argc, argv);
    else if (ci_equal(argv[0], "dmesg"))
        cmd_dmesg(argc, argv);
    else if (ci_equal(argv[0], "errlog"))
        cmd_errlog(argc, argv);
    else if (ci_equal(argv[0], "file"))
        cmd_file(argc, argv);
    else if (ci_equal(argv[0], "pemap"))
        cmd_pemap(argc, argv);
    else if (ci_equal(argv[0], "perun"))
        cmd_perun(argc, argv);
    else if (ci_equal(argv[0], "volumes") || ci_equal(argv[0], "disks")) {
        cmd_volumes();
    }
    else if (ci_equal(argv[0], "disk")) {
        if (disk_present()) put_line("disk: present");
        else put_line("disk: absent");
    }
    else if (ci_equal(argv[0], "fat")) {
        fat16_print();
    }
    else if (ci_equal(argv[0], "fatls")) {
        if (argc < 2) fat16_list_dir("/");
        else fat16_list_dir(argv[1]);
    }
    else if (ci_equal(argv[0], "fattest")) {
        const char *msg = "hello from fattest\n";
        if (fat16_write_file("TEST.TXT", msg, 20) == 0)
            put_line("FATTEST: OK");
        else
            put_line("FATTEST: FAIL");
        fat16_print();
    }
    else if (ci_equal(argv[0], "formatdisk") || ci_equal(argv[0], "install")) {
        disk_format();
        put_line("install: complete");
    }
    else if (ci_equal(argv[0], "installer") || ci_equal(argv[0], "installgui")) {
        desktop_open_installer();
        put_line("installer: opened");
    }
    else if (ci_equal(argv[0], "paint")) {
        desktop_open_paint(NULL);
        put_line("paint: opened");
    }
    else if (ci_equal(argv[0], "wincraft")) {
        desktop_open_wincraft();
        put_line("wincraft: opened");
    }
    else if (ci_equal(argv[0], "doom")) {
        desktop_open_doom();
        put_line("doom: opened");
    }
    else if (ci_equal(argv[0], "tetris")) {
        desktop_open_tetris();
        put_line("tetris: opened");
    }
    else if (ci_equal(argv[0], "solitaire")) {
        desktop_open_solitaire();
        put_line("solitaire: opened");
    }
    else if (ci_equal(argv[0], "snip") || ci_equal(argv[0], "snipping")) {
        extern void snip_capture(void);
        snip_capture();
        put_line("snip: captured");
    }
    else if (ci_equal(argv[0], "taskmgr") || ci_equal(argv[0], "tasklist")) {
        desktop_open_taskmgr();
        put_line("taskmgr: opened");
    }
    else if (ci_equal(argv[0], "shutdown") || ci_equal(argv[0], "poweroff")) {
        put_line("shutdown: saving and powering off");
        power_shutdown();
    }
    else if (ci_equal(argv[0], "reboot")) {
        put_line("reboot: saving and restarting");
        power_reboot();
    }
    else if (ci_equal(argv[0], "powerbtn")) {
        if (argc > 1 && ci_equal(argv[1], "long")) {
            put_line("powerbtn: appui long, coupure nette");
            serial_write("shell: powerbtn long\n");
            power_button_long();
        } else {
            put_line("powerbtn: appui court, arret propre");
            serial_write("shell: powerbtn short\n");
            power_button_short();
        }
    }
    else if (fat16_present() && ci_equal(argv[0], "echo")) {
        char msg[256]; int mi = 0;
        for (int i = 1; i < argc && mi < 254; i++) {
            if (i > 1) msg[mi++] = ' ';
            for (int j = 0; argv[i][j] && mi < 254; j++) msg[mi++] = argv[i][j];
        }
        msg[mi] = '\0';
        put_line(msg);
        shell_set_errorlevel(0);
        serial_write("shell: echo (fat)\n");
    }
    else
        cmd_program(argc, argv, origin);
}

/* --- batch files: a script read out of the writable store -----------------
 * cmd.exe's oldest idea, and the reason v0.1.18 mattered: bytes a *program*
 * wrote are now something the shell can read back and obey. `bat demo` opens
 * /tmp/demo.bat, splits it on newlines and runs every line through the same
 * dispatcher a typed line goes through, so a script gets the built-ins and the
 * /bin programs exactly the way a person at the prompt does.
 *
 * Three limits, each one a refusal with a line in the log rather than a crash:
 *   - BAT_MAX_LINES commands per script, because a file that runs forever is
 *     not a script;
 *   - CALL nests at most BAT_CALL_MAX files (and as many :labels per file),
 *     so a self-referring script cannot eat the kernel stack it runs on; a
 *     bare `bat` inside a `bat` still refuses, because CALL is the spelling
 *     that carries a return and `bat` is the spelling a person types;
 *   - BAT_LINE_MAX bytes per line, and a longer line is truncated rather than
 *     skipped — a half command may fail, which is an answer, where quietly
 *     dropping it is a lie about what ran.
 * The whole file is read into a kernel static before the first line runs, so a
 * script cannot change underneath itself half way through (and on this store,
 * nothing else can change it either — there is no scheduler preemption of a
 * syscall that simple, but the rule is worth having anyway). */
#define BAT_NAME_MAX   12         /* same rule /bin/save uses: a word, not a path */
#define BAT_PATH_MAX   48         /* "/tmp/" + name + ".bat" + NUL, with room */
#define BAT_LINE_MAX   1024       /* one script command ; lot 19 : FOR blocks > 256 bytes */
#define BAT_MAX        4096       /* same ceiling as the writable store's files */
#define BAT_MAX_LINES  128        /* commands a script may run, loops included    */
#define BAT_MAX_JUMPS  256        /* GOTO steering, bounded on its own          */
#define BAT_ARG_MAX    32         /* one %1 argument, as written in the call    */
#define BAT_ARGS       10         /* %0 .. %9, the names cmd fills in          */
#define BAT_CALL_MAX   4          /* nested CALL files, prompt included        */

/* One call frame's arguments. `v[0]` is the script's own name, `v[1]`..`v[9]`
 * are CALL's words in order - cmd's %0..%9. An argument that was not given is
 * the empty string, which is exactly what cmd substitutes. Sixteen bytes each:
 * the store's own command line is capped, and a script that wants a paragraph
 * as an argument is a script nobody writes at a prompt. */
struct bat_args {
    char v[BAT_ARGS][BAT_ARG_MAX];
    char path[BAT_PATH_MAX];         /* script path for %~f0/%~dp0/%~nx0 */
};

/* One text buffer per CALL level, so a called script does not overwrite the
 * caller's bytes while the caller is suspended in its own reader. BAT_MAX is
 * 512 bytes, the store's file cap; five buffers cost 2.5 KiB of kernel static
 * and buy a nesting depth that a real .bat rarely needs. The kernel reads the
 * file once per level and never re-reads it, so a CALL is a copy in RAM and not
 * a second trip through the VFS. */
static char bat_pool[BAT_CALL_MAX + 1][BAT_MAX];
static const char *bat_cur_text;      /* texte du script en cours (lot 17) */
static char bat_cur_path[BAT_PATH_MAX]; /* chemin du script en cours */

/* Declared here because the batch dispatcher below and the prompt share them:
 * a block head, a CALL, and the two helpers that recognise their spelling. */
static int  bat_block_open(const char *work, char *cond, int cap);
static int  bat_call_local(const char *work);
static void bat_call_label_inline(char *work);
static int  bat_call_operators(const char *line);
static void bat_call_line(char *work);
static void bat_call_script(const char *name, int argc,
                            const char *const *argv);
static void bat_run_text(const char *path, char *text, const char *name,
                         int argc, const char *const *argv, int depth);

/* Compose "/tmp/<name>.bat" into `out`. Returns the length, or 0 when the name
 * is not a word — letters, digits or underscore — because nothing that reaches
 * the VFS from here may look like a traversal. The store is flat and the
 * archive is searched first anyway, so no name here could have escaped; the
 * filter exists so a typo says "bad name" instead of making a file nobody
 * meant to make. */
static int bat_path(const char *name, char *out, int cap)
{
    const char *p = "/tmp/";
    int n = 0;

    if (name == NULL || name[0] == '\0' || cap < BAT_PATH_MAX)
        return 0;
    const char *nm = name;
    if (nm[0] == '/' && nm[1] == 't' && nm[2] == 'm' && nm[3] == 'p' && nm[4] == '/')
        nm += 5;
    int nlen = 0;
    while (nm[nlen] != '\0') nlen++;
    if (nlen > 4 && nm[nlen - 4] == '.' &&
        upper(nm[nlen - 3]) == 'B' && upper(nm[nlen - 2]) == 'A' &&
        upper(nm[nlen - 1]) == 'T')
        nlen -= 4;
    for (; *p != '\0'; p++)
        out[n++] = *p;
    for (int i = 0; i < nlen; i++) {
        char c = nm[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_';
        if (!ok || i >= BAT_NAME_MAX || n > cap - 6)
            return 0;
        out[n++] = c;
    }
    for (p = ".bat"; *p != '\0'; p++)
        out[n++] = *p;
    out[n] = '\0';
    return n;
}

/* --- batch built-ins: ECHO ON/OFF, SET, %VAR% -----------------------------
 * The half of cmd.exe a real .bat leans on and v0.1.36 did not have. Nearly
 * every Windows script opens with `@echo off` and carries its values in
 * `SET NAME=value` referenced as `%NAME%`; without those three, a script copied
 * from Windows echoed its own commands and ran a literal "%GREET%" where it
 * meant "hello". This adds exactly those, and nothing else: no `for`, no
 * redirection, no labels - each is its own rung and its own release. (`if` sat
 * on that list until v0.1.53 grew it a function of its own below.)
 *
 * They live here, in the batch reader, not in run_line. A line typed at the
 * prompt is dispatched the way it always was (an `echo` there still runs the
 * /bin/echo program); the ON/OFF/SET/% behaviour is what a *script* gets. That
 * keeps v0.1.19's prompt path untouched and states the scope honestly - and the
 * rungs that later reached the keyboard anyway (SET, %expansion%, the caret and
 * IF) each say so where they are defined. */
#define BAT_ENV_MAX   24                /* variables held for the session      */
#define BAT_ENV_NAME  16
#define BAT_ENV_VAL   128               /* un chemin utilisateur combine tient */

static char env_name[BAT_ENV_MAX][BAT_ENV_NAME];
static char env_val[BAT_ENV_MAX][BAT_ENV_VAL];
static int  env_count;
static int  bat_echo_on;                /* the per-script echo state           */

/* Fold a whole word to upper case into dst, NUL-terminated, bounded by cap.
 * cmd variables are case-insensitive, so names are canonicalised on the way in
 * and on the way to lookup; `hello world` is preserved in the value because
 * only names are folded. */
static void upper_word(char *dst, int cap, const char *src, int srclen)
{
    int n = 0;
    for (int i = 0; i < srclen && n < cap - 1; i++)
        dst[n++] = upper(src[i]);
    dst[n] = '\0';
}

/* Look up a folded name; returns the value or NULL. */
static const char *env_get(const char *folded)
{
    for (int i = 0; i < env_count; i++)
        if (strcmp(env_name[i], folded) == 0)
            return env_val[i];
    return NULL;
}

/* Define NAME=value, overwriting an existing name rather than shadowing it, the
 * way SET does. Truncates honestly to the caps. Returns 1 when stored. */
static int env_set(const char *name, int nlen, const char *val)
{
    char folded[BAT_ENV_NAME];
    upper_word(folded, sizeof folded, name, nlen);
    if (folded[0] == '\0')
        return 0;

    int slot = -1;
    for (int i = 0; i < env_count; i++)
        if (strcmp(env_name[i], folded) == 0) { slot = i; break; }
    if (slot < 0) {
        if (env_count >= BAT_ENV_MAX)
            return 0;                   /* environment full: refuse, do not drop */
        slot = env_count++;
    }

    int n = 0;
    for (; folded[n] != '\0'; n++)
        env_name[slot][n] = folded[n];
    env_name[slot][n] = '\0';

    int m = 0;
    for (int i = 0; val[i] != '\0' && m < BAT_ENV_VAL - 1; i++)
        env_val[slot][m++] = val[i];
    env_val[slot][m] = '\0';
    return 1;
}

/* Lot jeux/exe 0.1.764 : expose the shell session's real environment to the
 * Win32 layer (GetEnvironmentStringsA / GetEnvironmentVariableA). The shell is
 * the process context a perun program runs in, so its table is that process's
 * environment: SET variables, PATH and CMDCMDLINE included. */
int shell_env_count(void)
{
    return env_count;
}

int shell_env_at(int index, char *out, int cap)
{
    if (index < 0 || index >= env_count || out == NULL || cap <= 1)
        return 0;
    int n = 0;
    for (const char *p = env_name[index]; *p && n + 2 < cap; p++)
        out[n++] = *p;
    if (n + 2 < cap)
        out[n++] = '=';
    for (const char *p = env_val[index]; *p && n + 1 < cap; p++)
        out[n++] = *p;
    out[n] = '\0';
    return n;
}

int shell_env_get(const char *name, char *out, int cap)
{
    if (name == NULL || out == NULL || cap <= 0)
        return -1;
    char folded[BAT_ENV_NAME];
    int n = 0;
    for (; name[n] && n < BAT_ENV_NAME - 1; n++) {
        char c = name[n];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        folded[n] = c;
    }
    folded[n] = '\0';
    const char *v = env_get(folded);
    if (v == NULL)
        return -1;
    int m = 0;
    for (; v[m] && m < cap - 1; m++)
        out[m] = v[m];
    out[m] = '\0';
    return m;
}

/* --- SETLOCAL / ENDLOCAL ------------------------------------------------
 * cmd scopes an environment, not just a variable: `setlocal` saves the table
 * (and the current directory), `endlocal` puts it back. Four nested frames are
 * enough for the scripts people actually write, and a fifth says so instead of
 * silently dropping the save. A batch file also restores every frame it opened
 * when it ends, because cmd does not leak a setlocal out of the script that
 * asked for it. */
#define ENV_STACK_MAX 4

struct env_frame {
    int  count;
    char name[BAT_ENV_MAX][BAT_ENV_NAME];
    char val[BAT_ENV_MAX][BAT_ENV_VAL];
    char cwd[SHELL_CWD_MAX];
    int  echo_on;
    int  delayed;
};

static struct env_frame env_stack[ENV_STACK_MAX];
static int env_depth;
/* Lot 7 : expansion retardee !VAR! (setlocal enabledelayedexpansion). */
static int delayed_expand;

static void env_push(const char *who)
{
    if (env_depth >= ENV_STACK_MAX) {
        put_line("SETLOCAL IMPOSSIBLE: TROP D'IMBRICATIONS.");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" setlocal refused - stack full\n");
        return;
    }

    struct env_frame *f = &env_stack[env_depth++];
    f->count = env_count;
    f->echo_on = bat_echo_on;
    f->delayed = delayed_expand;
    for (int i = 0; i < env_count; i++) {
        memset(f->name[i], 0, BAT_ENV_NAME);
        memset(f->val[i], 0, BAT_ENV_VAL);
        int n = 0;
        while (env_name[i][n] != '\0' && n < BAT_ENV_NAME - 1)
            f->name[i][n] = env_name[i][n], n++;
        n = 0;
        while (env_val[i][n] != '\0' && n < BAT_ENV_VAL - 1)
            f->val[i][n] = env_val[i][n], n++;
    }
    int n = 0;
    while (shell_cwd[n] != '\0' && n < SHELL_CWD_MAX - 1)
        f->cwd[n] = shell_cwd[n], n++;
    f->cwd[n] = '\0';

    serial_write("shell: ");
    serial_write(who);
    serial_write(" setlocal depth ");
    serial_write_dec((uint64_t)env_depth);
    serial_write(" cwd=");
    serial_write(shell_cwd);
    serial_write("\n");
}

static void env_pop(const char *who)
{
    if (env_depth <= 0) {
        put_line("ENDLOCAL SANS SETLOCAL.");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" endlocal refused - no setlocal\n");
        return;
    }

    struct env_frame *f = &env_stack[--env_depth];
    env_count = f->count;
    bat_echo_on = f->echo_on;
    delayed_expand = f->delayed;
    for (int i = 0; i < env_count; i++) {
        memcpy(env_name[i], f->name[i], BAT_ENV_NAME);
        memcpy(env_val[i], f->val[i], BAT_ENV_VAL);
    }
    memcpy(shell_cwd, f->cwd, SHELL_CWD_MAX);

    serial_write("shell: ");
    serial_write(who);
    serial_write(" endlocal depth ");
    serial_write_dec((uint64_t)env_depth);
    serial_write(" cwd=");
    serial_write(shell_cwd);
    serial_write("\n");
}

/* Called by bat_run_text() on exit, so a script cannot leave the caller's
 * environment changed by a setlocal it forgot to close. */
static void env_pop_to(int base)
{
    while (env_depth > base)
        env_pop("batch");
}

/* cmd's third unstored variable, %ERRORLEVEL%: the code the last program came
 * back with. The reaper in proc.c hands it over as each child is collected, and
 * a command that never became a process gets cmd's own 9009 - the number a real
 * cmd prints for "'foo' is not recognized as an internal or external command".
 * Built-ins leave it alone, because `dir` has no exit code to report, and that
 * is stated rather than hidden: it is the difference between this shell and one
 * that pretended to know. */
static int last_errorlevel;

void shell_set_errorlevel(int code)
{
    last_errorlevel = code;
}

/* Un EXIT /B de script fixe l'ERRORLEVEL du lot jusqu'a la commande suivante,
 * meme si un programme lance par le script est reape apres coup. */
void shell_hold_errorlevel(void) { keep_errorlevel = 1; }
int shell_errorlevel_held(void) { return keep_errorlevel; }

/* Write a signed decimal from the start of `out`, returning the length (0 when
 * there is no room for even one digit). %ERRORLEVEL% needs a signed one - a
 * program killed by a signal ends -9 here, and cmd prints the negative number it
 * actually got - and the existing dec_into() appends unsigned digits into a
 * screen row, which is the other job. */
static int sdec_into(char *out, int cap, int v)
{
    char tmp[12];
    int n = 0, m = 0;
    unsigned u;

    if (cap <= 0)
        return 0;
    if (v < 0) {
        out[m++] = '-';
        u = (unsigned)(-(long)v);
    } else {
        u = (unsigned)v;
    }
    do {
        tmp[n++] = (char)('0' + u % 10);
        u /= 10;
    } while (u != 0);
    while (n > 0 && m < cap - 1)
        out[m++] = tmp[--n];
    out[m] = '\0';
    return m;
}

/* cmd keeps variables that are stored nowhere: %DATE% and %TIME% come from
 * the clock at the moment the shell asks, so the same script prints a different
 * answer a minute later, and `SET DATE=x` cannot overrule the chip — the dynamic
 * name wins, exactly as it does on a real cmd. %ERRORLEVEL% is the third, and it
 * comes from the last program the shell ran rather than from the clock. The names
 * reach here already folded, so `%date%`, `%Date%` and `%DATE%` are the same
 * reference. Returns the length written into out; 0 means either "not one of
 * these" or "the CMOS chip never answered", and in both cases the caller falls
 * through to what it would have done before this function existed. */
static int dyn_local_date(char *out, int cap)
{
    static const char *const wd_fr[7] = {
        "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."
    };
    int d, mo, year;
    if (!rtc_today(&d, &mo, &year) || cap < 16)
        return 0;
    int wd = rtc_weekday(year, mo, d);
    if (wd < 0)
        return 0;
    int n = 0;
    for (const char *p = wd_fr[wd]; *p && n + 1 < cap; p++) out[n++] = *p;
    out[n++] = ' ';
    out[n++] = (char)('0' + (mo / 10) % 10);
    out[n++] = (char)('0' + mo % 10);
    out[n++] = '/';
    out[n++] = (char)('0' + (d / 10) % 10);
    out[n++] = (char)('0' + d % 10);
    out[n++] = '/';
    out[n++] = (char)('0' + year / 1000);
    out[n++] = (char)('0' + (year / 100) % 10);
    out[n++] = (char)('0' + (year / 10) % 10);
    out[n++] = (char)('0' + year % 10);
    out[n] = '\0';
    return n;
}
static int dyn_local_time(char *out, int cap)
{
    int h, m, s;
    rtc_now(&h, &m, &s);
    if (h < 0 || m < 0 || s < 0 || cap < 13)
        return 0;
    int n = 0;
    out[n++] = (char)('0' + (h / 10) % 10);
    out[n++] = (char)('0' + h % 10);
    out[n++] = ':';
    out[n++] = (char)('0' + (m / 10) % 10);
    out[n++] = (char)('0' + m % 10);
    out[n++] = ':';
    out[n++] = (char)('0' + (s / 10) % 10);
    out[n++] = (char)('0' + s % 10);
    out[n++] = ',';
    out[n++] = (char)('0' + (timer_ticks() % 100) / 10);
    out[n++] = (char)('0' + (timer_ticks() % 10));
    out[n] = '\0';
    return n;
}
static int dyn_var(const char *folded, char *out, int cap)
{
    if (strcmp(folded, "DATE") == 0)
        return dyn_local_date(out, cap);
    if (strcmp(folded, "TIME") == 0)
        return dyn_local_time(out, cap);
    if (strcmp(folded, "ERRORLEVEL") == 0)
        return sdec_into(out, cap, last_errorlevel);
    if (strcmp(folded, "RANDOM") == 0) {
        static uint32_t rng_state = 0x12345u;
        rng_state = rng_state * 1103515245u + 12345u +
                    (uint32_t)timer_ticks() + (uint32_t)rtc_unix_now();
        return sdec_into(out, cap, (int)((rng_state >> 16) & 0x7fff));
    }
    if (cap > 0)
        out[0] = '\0';
    return 0;
}

/* Read one substring operand: an optional minus and at least one digit. Stops on
 * anything else and reports where it got to, so the caller can tell `~0,3` from
 * `~0;3` from `~0`. The accumulator is clamped rather than allowed to wrap: a
 * 32-bit overflow on `%X:~99999999999%` would come back as a plausible offset,
 * and a plausible wrong offset is worse than a refusal. Returns 1 when it
 * consumed a number. */
static int parse_off(const char **pp, int *v)
{
    const char *p = *pp;
    int neg = 0, acc = 0;

    if (*p == '-') {
        neg = 1;
        p++;
    }
    if (*p < '0' || *p > '9')
        return 0;
    while (*p >= '0' && *p <= '9') {
        acc = acc * 10 + (*p - '0');
        if (acc > 4096)
            acc = 4096;
        p++;
    }
    *v = neg ? -acc : acc;
    *pp = p;
    return 1;
}

/* cmd's derived variables: %NAME:~offset% and %NAME:~offset,length%, where either
 * operand may count back from the end. Scripts reach for this the moment they
 * touch the clock - `%DATE:~0,3%` is how a real .bat gets the weekday and
 * `%TIME:~0,5%` is how it drops the hundredths - so the slice runs over exactly
 * the value the bare name would have produced, dynamic names included.
 *
 * `ref` is the text between two percent signs and `reflen` its length. Returns
 * the length written to out - 0 is a real answer, an empty slice - or -1 for "no
 * such name, or the operands are nonsense", which is the caller's cue to do what
 * it has always done with a reference it could not resolve: drop it in a script,
 * keep it literal at the prompt. A colon that is not followed by a tilde is not
 * a slice at all: cmd keeps it as part of the name, so `%A:B%` looks up `A:B`. */
static int ref_resolve(const char *ref, int reflen, char *out, int cap)
{
    char folded[BAT_ENV_NAME + 16];   /* a name plus a `:~-3,2` tail */
    upper_word(folded, sizeof folded, ref, reflen);

    int k = 0;
    while (k < (int)sizeof folded - 1 && folded[k] != '\0')
        k++;

    /* The slice is marked by the first colon, and only when a tilde follows it.
     * Scanning for the colon rather than reading past the name matters twice: a
     * name is allowed to contain a colon (`%A:B%` looks up `A:B`, as cmd does),
     * and the NUL the length walk stopped on is not one. */
    int colon = -1;
    for (int i = 0; i < k; i++)
        if (folded[i] == ':') { colon = i; break; }
    int slice = (colon >= 0 && folded[colon + 1] == '~');

    char name[BAT_ENV_NAME];
    int nlen = slice ? colon : k;
    if (nlen > BAT_ENV_NAME - 1)
        nlen = BAT_ENV_NAME - 1;      /* the ceiling env_set stores under, so a
                                       * long name looks up the way it was saved */
    for (int i = 0; i < nlen; i++)
        name[i] = folded[i];
    name[nlen] = '\0';
    if (nlen == 0)
        return -1;                    /* `%:~0%`: no name, so no answer */

    char base[BAT_ENV_VAL];
    const char *val;
    if (dyn_var(name, base, sizeof base) > 0)
        val = base;
    else
        val = env_get(name);
    if (val == NULL)
        return -1;

    if (!slice) {                     /* a bare reference: the whole value */
        int n = 0;
        for (int i = 0; val[i] != '\0' && n < cap - 1; i++)
            out[n++] = val[i];
        out[n] = '\0';
        return n;
    }

    const char *p = folded + colon + 2;
    int off = 0, count = 0, has_count = 0, vl = 0, n = 0;

    if (!parse_off(&p, &off))
        return -1;
    if (*p == ',') {
        p++;
        if (!parse_off(&p, &count))
            return -1;
        has_count = 1;
    }
    if (*p != '\0')
        return -1;                    /* trailing junk is not a number */

    for (vl = 0; val[vl] != '\0'; vl++)
        ;
    if (off < 0)
        off += vl;                    /* negative counts from the end */
    if (off < 0)
        off = 0;
    if (off > vl)
        off = vl;
    int take = vl - off;
    if (has_count) {
        if (count < 0)
            count += take;            /* a negative length stops that far short */
        if (count < 0)
            count = 0;
        if (count < take)
            take = count;
    }
    for (int i = 0; i < take && n < cap - 1; i++)
        out[n++] = val[off + i];
    out[n] = '\0';
    return n;
}

/* Copy `in` to `out`, replacing every %NAME% with the value of the (folded)
 * name. An undefined name expands to nothing, which is exactly what cmd.exe
 * does and what makes the difference between "the name was never set" and "the
 * value was empty" show up on the transcript rather than hide. A '%' with no
 * closing '%' is copied literally, so a stray percent does not eat the line.
 * cmd's caret escape applies here too: `^` consumes itself and emits the next
 * character literally, so a script can write a real percent with `^%`. A
 * reference may also carry cmd's substring tail - `%NAME:~off,len%` slices the
 * value it would otherwise have pasted in, dynamic clock names included, so the
 * whole feature lives behind one call to ref_resolve(). */
static int bat_expand(const char *in, char *out, int cap,
                      const struct bat_args *args)
{
    int n = 0;
    for (int i = 0; in[i] != '\0'; ) {
        if (in[i] == '^' && in[i + 1] != '\0') {
            if (n < cap - 1)
                out[n++] = in[i + 1];   /* caret consumed, next char literal  */
            i += 2;
            continue;
        }
        if (in[i] == '%') {
            /* cmd's `%%` is one literal percent in a script, and the batch
             * reader is the only place that rule applies. Handling the pair
             * here is what lets `FOR %%I IN (a b) DO echo %%I` reach do_for()
             * with its loop variable intact: without it the reference scanner
             * read the first percent of the first `%%I` and the first percent
             * of the second as one empty reference, and mangled both. */
            if (in[i + 1] == '%') {
                if (n < cap - 1)
                    out[n++] = '%';
                i += 2;
                continue;
            }
            /* %0..%9 are CALL's arguments, and they are not closed by a
             * second percent: `echo %1` is the first word of the call, while
             * `%NAME%` is an environment reference. A digit therefore ends the
             * scan, and an argument that was not supplied is the empty string -
             * the same silent empty cmd gives, which is why `if "%1"==""` works
             * in a real Windows script. `%%1` was already folded above, so a
             * FOR variable named 1 (cmd forbids it) cannot reach this branch. */
            if (in[i + 1] == '*') {
                int first = 1;
                for (int k = 1; k < BAT_ARGS; k++) {
                    const char *a = args->v[k];
                    if (a[0] == '\0') continue;
                    if (!first && n < cap - 1) out[n++] = ' ';
                    first = 0;
                    while (*a != '\0' && n < cap - 1) out[n++] = *a++;
                }
                i += 2;
                continue;
            }
            /* %~dp0, %~nx0, %~f0, %~n0, %~x0, %~d0, %~p0: cmd's argument
             * modifiers. The script path is kept in the call frame so a
             * subroutine still sees its own file; paths are printed in cmd's
             * Windows spelling (C:\tmp\). */
            if (in[i + 1] == '~') {
                int k = i + 2, mods = 0;
                while (in[k] != '\0' && mods < 8 &&
                       (in[k] == 'd' || in[k] == 'D' || in[k] == 'p' || in[k] == 'P' ||
                        in[k] == 'n' || in[k] == 'N' || in[k] == 'f' || in[k] == 'F' ||
                        in[k] == 'x' || in[k] == 'X')) {
                    mods++;
                    k++;
                }
                if (mods > 0 && in[k] >= '0' && in[k] <= '9') {
                    int digit = in[k] - '0';
                    const char *src = args->v[digit];
                    if (digit == 0 && args->path[0] != '\0')
                        src = args->path;
                    char full[160];
                    int fn = 0;
                    int src_has_drive = (src[0] && src[1] == ':');
                    if (src[0] == '/') {
                        full[fn++] = 'C'; full[fn++] = ':';
                        for (int q = 0; src[q] != '\0' && fn < (int)sizeof full - 1; q++)
                            full[fn++] = src[q] == '/' ? '\\' : src[q];
                    } else if (src_has_drive) {
                        char dl = src[0];
                        if (dl >= 'a' && dl <= 'z') dl = (char)(dl - 32);
                        full[fn++] = dl; full[fn++] = ':';
                        for (int q = 2; src[q] != '\0' && fn < (int)sizeof full - 1; q++)
                            full[fn++] = src[q] == '/' ? '\\' : src[q];
                    } else {
                        full[fn++] = 'C'; full[fn++] = ':'; full[fn++] = '\\';
                        int cq = 0;
                        if (shell_cwd[0] && shell_cwd[1] == ':') {
                            char dl = shell_cwd[0];
                            if (dl >= 'a' && dl <= 'z') dl = (char)(dl - 32);
                            full[0] = dl;
                            cq = 2;
                        }
                        for (; shell_cwd[cq] != '\0' && fn < (int)sizeof full - 1; cq++)
                            full[fn++] = shell_cwd[cq] == '/' ? '\\' : shell_cwd[cq];
                        if (fn > 0 && full[fn - 1] != '\\' && fn < (int)sizeof full - 1)
                            full[fn++] = '\\';
                        for (int q = 0; src[q] != '\0' && fn < (int)sizeof full - 1; q++)
                            full[fn++] = src[q] == '/' ? '\\' : src[q];
                    }
                    full[fn] = '\0';
                    int slash = -1, dot = -1;
                    for (int q = 0; q < fn; q++) {
                        if (full[q] == '\\') slash = q;
                        if (full[q] == '.' && q > slash + 1) dot = q;
                    }
                    char produced[200];
                    int pn = 0;
                    for (int q = i + 2; q < k; q++) {
                        char m = (char)upper(in[q]);
                        if (m == 'F') {
                            for (int z = 0; z < fn && pn < (int)sizeof produced - 1; z++)
                                produced[pn++] = full[z];
                        } else if (m == 'D') {
                            if (fn >= 2 && full[1] == ':') {
                                produced[pn++] = full[0]; produced[pn++] = ':';
                            }
                        } else if (m == 'P') {
                            int begin = (fn >= 2 && full[1] == ':') ? 2 : 0;
                            int end = slash < 0 ? begin : slash + 1;
                            if (end < begin) end = begin;
                            for (int z = begin; z < end && pn < (int)sizeof produced - 1; z++)
                                produced[pn++] = full[z];
                        } else if (m == 'N') {
                            int start = slash + 1;
                            int end = dot < start ? fn : dot;
                            for (int z = start; z < end && pn < (int)sizeof produced - 1; z++)
                                produced[pn++] = full[z];
                        } else if (m == 'X') {
                            int start = dot < slash + 1 ? fn : dot;
                            for (int z = start; z < fn && pn < (int)sizeof produced - 1; z++)
                                produced[pn++] = full[z];
                        }
                    }
                    produced[pn] = '\0';
                    for (int z = 0; z < pn && n < cap - 1; z++)
                        out[n++] = produced[z];
                    i = k + 1;
                    continue;
                }
            }
            if (in[i + 1] >= '0' && in[i + 1] <= '9') {
                const char *a = args->v[in[i + 1] - '0'];
                while (*a != '\0' && n < cap - 1)
                    out[n++] = *a++;
                i += 2;
                continue;
            }
            int j = i + 1, start = j;
            while (in[j] != '\0' && in[j] != '%')
                j++;
            if (in[j] == '%' && j > start) {
                char vbuf[BAT_ENV_VAL + 8];   /* a value, or a slice of one  */
                int r = ref_resolve(in + start, j - start, vbuf, sizeof vbuf);
                if (r >= 0)
                    for (int k = 0; vbuf[k] != '\0' && n < cap - 1; k++)
                        out[n++] = vbuf[k];
                i = j + 1;
                continue;
            }
        }
        if (n < cap - 1)
            out[n++] = in[i];
        i++;
    }
    out[n] = '\0';
    return n;
}

/* Lot 7 : expansion retardee !NAME! (setlocal enabledelayedexpansion).
 * Appliquee par batch_run() sur la ligne deja %-etendue, donc a chaque
 * iteration d'un FOR et a chaque ligne d'un bloc, comme cmd. */
static int delayed_expand_line(const char *in, char *out, int cap)
{
    int n = 0;
    for (int i = 0; in[i] != '\0' && n < cap - 1; ) {
        if (in[i] == '!' && delayed_expand) {
            int j = i + 1;
            while (in[j] != '\0' && in[j] != '!') j++;
            if (in[j] == '!' && j > i + 1) {
                char nm[BAT_ENV_NAME];
                int nl = j - i - 1;
                if (nl >= BAT_ENV_NAME) nl = BAT_ENV_NAME - 1;
                upper_word(nm, sizeof nm, in + i + 1, nl);
                const char *v = env_get(nm);
                if (v != NULL)
                    for (int k = 0; v[k] != '\0' && n < cap - 1; k++) out[n++] = v[k];
                i = j + 1;
                continue;
            }
        }
        out[n++] = in[i++];
    }
    out[n] = '\0';
    return n;
}

/* Prompt-time %NAME% expansion, the sibling of bat_expand a person typing at
 * the keyboard deserves. One deliberate difference keeps it safe: a DEFINED
 * name folds to upper case and substitutes its value, but an UNDEFINED name is
 * left LITERAL (`%NOPE%` survives unchanged), where the batch reader's
 * bat_expand drops it to nothing. That choice is what makes this usable on the
 * prompt without corrupting a typed line that merely happens to carry a
 * percent - the `save script a ... echo %x%` that builds a script must write
 * `%x%` to the file, not an empty hole, because x is defined inside the script,
 * not yet at the prompt. A lone or unclosed '%' is copied verbatim, exactly as
 * in the batch reader. cmd's caret escape lands here too: `^` consumes itself
 * and emits the next character literally, so `^%` is a percent that cannot
 * start a reference - `echo ^%pz%` prints `%pz%` even when pz is set. Returns
 * the length written. */
static int prompt_expand(const char *in, char *out, int cap)
{
    int n = 0;
    for (int i = 0; in[i] != '\0'; ) {
        if (in[i] == '^' && in[i + 1] != '\0') {
            if (n < cap - 1)
                out[n++] = in[i + 1];   /* caret consumed, next char literal  */
            i += 2;
            continue;
        }
        if (in[i] == '%') {
            int j = i + 1, start = j;
            while (in[j] != '\0' && in[j] != '%')
                j++;
            if (in[j] == '%' && j > start) {
                char vbuf[BAT_ENV_VAL + 8];   /* a value, or a slice of one  */
                int r = ref_resolve(in + start, j - start, vbuf, sizeof vbuf);
                if (r >= 0) {            /* resolved: substitute the value   */
                    for (int k = 0; vbuf[k] != '\0' && n < cap - 1; k++)
                        out[n++] = vbuf[k];
                    i = j + 1;
                    continue;
                }
                /* unresolved: keep the literal %NAME% for the whole run  */
                for (int k = i; k <= j && n < cap - 1; k++)
                    out[n++] = in[k];
                i = j + 1;
                continue;
            }
        }
        if (n < cap - 1)
            out[n++] = in[i];
        i++;
    }
    out[n] = '\0';
    return n;
}

/* Is the line the word `kw` (case-insensitive) followed by a space or end? So
 * "set" and "SET X=1" match, "setup" does not. */
static int is_word(const char *line, const char *kw)
{
    int i = 0;
    for (; kw[i] != '\0'; i++)
        if (upper(line[i]) != upper(kw[i]))
            return 0;
    return line[i] == '\0' || line[i] == ' ';
}

static int ci_equal(const char *a, const char *b)
{
    for (int i = 0; ; i++) {
        if (upper(a[i]) != upper(b[i]))
            return 0;
        if (a[i] == '\0')
            return 1;
    }
}

/* SET NAME=VALUE and bare SET (list the environment). `work` is the whole
 * line, so a value with spaces stays one value; the shell tokeniser would
 * have cut it. `who` names the origin in the transcript ("batch" or
 * "prompt") so the two paths are distinguishable byte for byte in the log.
 * Returns 1 when the line was a SET (handled), 0 to let the caller keep
 * going. Names fold to upper case the way cmd folds them; the value is
 * stored verbatim. BAT_ENV_MAX caps the environment honestly: when full,
 * the line says so instead of silently dropping it. */
/* --- SET /A and SET /P --------------------------------------------------
 * cmd's two switches on SET. /A is 32-bit signed integer arithmetic over
 * constants, variables and the usual C operators (Windows truncates to
 * 32 bits; this parser keeps the same rule). /P reads one line for a
 * variable: from a `< file` redirect when one is active, otherwise from the
 * keyboard, synchronously, the way cmd blocks on the prompt. */
#include "shell_seta17.inc"

/* Read one line: from a `< file` redirect when the line carried one, else
 * synchronously from the keyboard queue. Returns the length (may be 0). */
static int shell_read_line_sync(char *out, int cap)
{
    int n = 0;
    if (shell_input_bound()) {
        char ch;
        while (n < cap - 1) {
            if (shell_input_read(&ch, 1) == 0)
                break;
            if (ch == '\n' || ch == '\r')
                break;
            out[n++] = ch;
        }
        out[n] = '\0';
        return n;
    }
    for (;;) {
        int c = keyboard_take_char();
        if (c < 0) {
            /* Sleep until the next interrupt (timer at 100 Hz, or IRQ1 for the
             * key itself) instead of spinning in ring 0. */
            __asm__ volatile("sti; hlt");
            continue;
        }
        if (c == '\n' || c == '\r')
            break;
        if (c == '\b') {
            if (n > 0) n--;
            continue;
        }
        if (c >= 32 && n < cap - 1)
            out[n++] = (char)c;
    }
    out[n] = '\0';
    return n;
}

static int do_set_p(const char *arg, const char *who)
{
    while (*arg == ' ') arg++;
    const char *eq = NULL;
    for (const char *q = arg; *q != '\0'; q++)
        if (*q == '=') { eq = q; break; }
    if (eq == NULL || eq == arg) {
        put_line("SET /P ATTEND NOM=PHRASE");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set /p refused - want NAME=PROMPT\n");
        shell_set_errorlevel(1);
        return 1;
    }
    int nlen = (int)(eq - arg);
    if (nlen <= 0 || nlen >= BAT_ENV_NAME) {
        put_line("SET /P: NOM INVALIDE.");
        shell_set_errorlevel(1);
        return 1;
    }
    const char *prompt = eq + 1;
    if (*prompt != '\0') {
        put_line(prompt);
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set /p prompt=");
        serial_write(prompt);
        serial_write("\n");
    }
    char value[BAT_ENV_VAL];
    int got = shell_read_line_sync(value, sizeof value);
    if (!env_set(arg, nlen, value)) {
        put_line("SET IMPOSSIBLE: ENVIRONNEMENT PLEIN OU NOM VIDE");
        shell_set_errorlevel(1);
        return 1;
    }
    char folded[BAT_ENV_NAME];
    upper_word(folded, sizeof folded, arg, nlen);
    serial_write("shell: ");
    serial_write(who);
    serial_write(" set /p ");
    serial_write(folded);
    serial_write("=");
    serial_write(value);
    serial_write("\n");
    shell_set_errorlevel(0);
    return got >= 0 ? 1 : 1;
}

static int do_set(const char *work, const char *who)
{
    if (!is_word(work, "set"))
        return 0;
    const char *arg = work + 3;
    while (*arg == ' ')
        arg++;
    if ((arg[0] == '/' || arg[0] == '/') &&
        (upper(arg[1]) == 'A' || upper(arg[1]) == 'P') &&
        (arg[2] == ' ' || arg[2] == '\t' || arg[2] == '\0')) {
        const char *rest = arg + 2;
        while (*rest == ' ' || *rest == '\t') rest++;
        if (upper(arg[1]) == 'A') return do_set_a(rest, who);
        return do_set_p(rest, who);
    }
    if (*arg == '\0') {             /* bare SET: list the environment        */
        serial_write("shell: ");
        serial_write(who);
        serial_write(" env ");
        serial_write_dec((uint64_t)env_count);
        serial_write(" variables\n");
        for (int i = 0; i < env_count; i++) {
            put_line(env_name[i]);
            serial_write("shell: ");
            serial_write(who);
            serial_write(" env ");
            serial_write(env_name[i]);
            serial_write("=");
            serial_write(env_val[i]);
            serial_write("\n");
        }
        return 1;
    }
    const char *eq = NULL;
    for (const char *q = arg; *q != '\0'; q++)
        if (*q == '=') { eq = q; break; }
    if (eq == NULL || eq == arg) {  /* SET with no name or no '=': refuse     */
        put_line("SET ATTEND NOM=VALEUR");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set refused - want NAME=VALUE\n");
        return 1;
    }
    if (env_set(arg, (int)(eq - arg), eq + 1)) {
        char folded[BAT_ENV_NAME];
        upper_word(folded, sizeof folded, arg, (int)(eq - arg));
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set ");
        serial_write(folded);
        serial_write("=");
        serial_write(eq + 1);
        serial_write("\n");
    } else {
        put_line("SET IMPOSSIBLE: ENVIRONNEMENT PLEIN OU NOM VIDE");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set refused - environment full or empty name\n");
    }
    return 1;
}

/* SETX NAME=VALUE (ou SETX NAME VALUE) : variable persistante dans
 * /settings.ini, posee aussi dans l'environnement de la session. */
static int do_setx(const char *work, const char *who)
{
    if (!is_word(work, "setx"))
        return 0;
    const char *arg = work + 4;
    while (*arg == ' ') arg++;
    int sx_sys = 0;
    if ((arg[0] == '/' && (arg[1] == 'm' || arg[1] == 'M') && (arg[2] == ' ' || arg[2] == '\t'))) {
        sx_sys = 1;
        arg += 3;
        while (*arg == ' ' || *arg == '\t') arg++;
    }
    if (*arg == '\0') {
        int n = settings_setx_count();
        serial_write("shell: ");
        serial_write(who);
        serial_write(" setx list ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
        for (int i = 0; i < n; i++) {
            char nm[24], val[64];
            if (!settings_setx_get_at(i, nm, sizeof nm, val, sizeof val)) continue;
            put_line(nm);
            serial_write("shell: ");
            serial_write(who);
            serial_write(" setx ");
            serial_write(nm);
            serial_write("=");
            serial_write(val);
            serial_write("\n");
        }
        shell_set_errorlevel(0);
        return 1;
    }
    char name[BAT_ENV_NAME];
    const char *val = NULL;
    const char *eq = NULL;
    for (const char *q = arg; *q; q++) if (*q == '=') { eq = q; break; }
    const char *sp = NULL;
    for (const char *q = arg; *q; q++) if (*q == ' ') { sp = q; break; }
    int nlen = 0;
    if (eq != NULL && (sp == NULL || eq < sp)) {
        nlen = (int)(eq - arg);
        val = eq + 1;
    } else if (sp != NULL) {
        nlen = (int)(sp - arg);
        val = sp;
        while (*val == ' ') val++;
    } else {
        nlen = 0;
    }
    if (nlen <= 0 || nlen >= BAT_ENV_NAME) {
        put_line("SETX ATTEND NOM=VALEUR");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" setx refused - want NAME=VALUE\n");
        shell_set_errorlevel(1);
        return 1;
    }
    int k = 0;
    for (; k < nlen; k++) name[k] = arg[k];
    name[k] = '\0';
    char folded[BAT_ENV_NAME];
    upper_word(folded, sizeof folded, name, nlen);
    if (settings_setx_set_ex(folded, val, sx_sys) && env_set(name, nlen, val)) {
        serial_write("shell: ");
        serial_write(who);
        serial_write(" setx ");
        if (sx_sys) serial_write("/m ");
        serial_write(folded);
        serial_write("=");
        serial_write(val);
        serial_write("\n");
        /* Lot 17 : une PATH utilisateur se propage en fin de PATH systeme
         * dans la session courante, comme le chemin effectif de Windows. */
        if (!sx_sys && strcmp(folded, "PATH") == 0) {
            char sp[64] = "";
            if (!settings_setx_get_ex("PATH", sp, (int)sizeof sp, 1) || sp[0] == '\0') {
                const char *defp = "C:\\Windows\\system32;C:\\Windows";
                int dk = 0; while (defp[dk] && dk < (int)sizeof sp - 1) { sp[dk] = defp[dk]; dk++; }
                sp[dk] = '\0';
            }
            char comb[130]; int cn = 0;
            for (int k = 0; sp[k] && cn < (int)sizeof comb - 1; k++) comb[cn++] = sp[k];
            if (cn > 0 && comb[cn - 1] != ';' && cn < (int)sizeof comb - 1) comb[cn++] = ';';
            for (int k = 0; val[k] && cn < (int)sizeof comb - 1; k++) comb[cn++] = val[k];
            comb[cn] = '\0';
            env_set("PATH", 4, comb);
            serial_write("shell: setx PATH propagated sys+user\n");
        }
        shell_set_errorlevel(0);
    } else {
        put_line("SETX IMPOSSIBLE : NOM OU VALEUR INVALIDE");
        serial_write("shell: ");
        serial_write(who);
        serial_write(" setx refused - invalid name or value\n");
        shell_set_errorlevel(1);
    }
    return 1;
}

/* TYPE <path> — cmd's file viewer, kept short and in-kernel so the bytes
 * land on the serial transcript a test can read byte for byte. The name is
 * passed straight to vfs_open, which searches the read-only archive first
 * and the writable store second (the same order `type notes.txt` resolves
 * in on a real cmd: current directory then PATH). A missing file refuses;
 * a directory or an unreadable archive member is a "no such file" too.
 * The body is dumped raw; a file not ending in \n gets a trailing newline
 * so the next transcript line starts clean. TYPE shares the batch reader's
 * BAT_MAX buffer because both are bounded by the same 512-byte store cap,
 * and a larger file is honestly truncated rather than looped. */
static int do_type(const char *line)
{
    if (!is_word(line, "type"))
        return 0;
    const char *arg = line + 4;
    while (*arg == ' ')
        arg++;
    if (*arg == '\0') {
        put_line("TYPE ATTEND UN CHEMIN");
        serial_write("shell: type refused - want a path\n");
        shell_set_errorlevel(1);
        return 1;
    }
    char resolved[96];
    const char *path = arg;
    int cwd_drive_t = shell_cwd[0] && shell_cwd[1] == ':';
    if ((arg[0] != '/' || cwd_drive_t) && !(arg[0] == 'C' && arg[1] == ':') &&
        shell_path(arg, resolved, sizeof resolved) == 0)
        path = resolved;

    int64_t fd = vfs_open(path);
    if (fd < 0) {
        put_line("TYPE INTROUVABLE");
        serial_write("shell: type no such file ");
        serial_write(arg);
        serial_write("\n");
        shell_set_errorlevel(1);
        return 1;
    }
    /* v0.1.66: stream the file instead of truncating at the 511-byte batch
     * buffer. The specimen this release ships added one row to `dir`'s listing,
     * which pushed that listing past the old cap - and a redirected `dir` then
     * lost the archive's last names when it was read back with `type`. A file
     * viewer that silently stops in the middle of a file is the same kind of
     * lie as a loader that cannot load; the header still names the size up
     * front, and then every byte follows in 256-byte reads. */
    int64_t size = vfs_size((int)fd);
    if (size < 0)
        size = 0;

    serial_write("shell: type ");
    serial_write(path);
    serial_write(" (");
    serial_write_dec((uint64_t)size);
    serial_write(" bytes)\n");
    shell_set_errorlevel(0);

    {
        char chunk[256];
        int last = -1;
        for (;;) {
            int64_t got = vfs_read((int)fd, chunk, sizeof chunk);
            if (got <= 0)
                break;
            serial_write_len(chunk, (size_t)got);
            /* A pipeline wants the file's bytes and nothing else; the synthetic
             * newline below exists so a typed dump does not run into the next
             * prompt, and a consumer that counted it would see a line the file
             * does not have. */
            if (pipe_capture)
                pipe_append(chunk, (uint64_t)got);
            else if (redir_fd >= 0 || redir_fd == -2)
                redir_write(chunk, (uint64_t)got);
            last = (unsigned char)chunk[got - 1];
        }
        vfs_close((int)fd);
        if (!pipe_capture && last >= 0 && last != '\n') {
            if (redir_fd >= 0 || redir_fd == -2)
                redir_write("\n", 1);
            else
                serial_write("\n");
        }
    }
    return 1;
}

/* FILE <path> — inspect a binary and say what it is.
 *
 * This is the first question a person asks about a file they downloaded, and
 * it is the one question this OS can answer about a Windows program without
 * lying: a PE's headers name the CPU, the subsystem, the entry point, the
 * image size and - through a table the parser walks - the DLLs and functions
 * the program will ask for. None of that runs anything. The loader that would
 * is the Wine problem, and docs/system/WINDOWS-VM-PLAN.md says so.
 *
 * The whole file is read into one kernel static because the VFS has no seek,
 * up to 6144 bytes. That is more than the writable store can hold (4096), so
 * every file this OS can save is inspected in full; an archive member larger
 * than the buffer is inspected from its first 6144 bytes, which is where the
 * headers live. Nothing in the report claims the tail was read.
 *
 * The report has two audiences: the serial rows (English, exact) are what the
 * test compares against the file's own bytes, and the screen rows (French,
 * upper case like the rest of this shell) are what a person reads. `file` on
 * an unknown file answers with its size and exits 0, the way /usr/bin/file
 * does; a name that cannot be opened is the only failure.
 */
/* --- paths, cd/md/rd/copy, start and tasklist ---------------------------
 * cmd resolves a relative name against the current directory. The store is
 * flat, but a cwd is a prefix like any other directory name, so the resolver
 * only has to normalise `.`/`..` and then hand the result to the same VFS the
 * absolute commands use. A drive letter is accepted and discarded: every name
 * here lives on the one volume, C:. */
static const char *shell_base(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p != '\0'; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    return base;
}

static int shell_path(const char *in, char *out, int cap)
{
    char joined[192];
    int j = 0;
    if (in == NULL)
        in = "";
    char cwd_drive = (shell_cwd[0] && shell_cwd[1] == ':') ? shell_cwd[0] : 0;

    int has_drive_in = 0;
    char in_drive = 0;
    if (((in[0] >= 'A' && in[0] <= 'Z') || (in[0] >= 'a' && in[0] <= 'z')) && in[1] == ':') {
        in_drive = in[0];
        if (in_drive >= 'a' && in_drive <= 'z') in_drive = (char)(in_drive - 32);
        has_drive_in = 1;
    }

    if (has_drive_in) {
        if (in_drive != 'C') {
            joined[j++] = in_drive;
            joined[j++] = ':';
            if (in[2] != '/' && in[2] != '\\' && in[2] != '\0')
                joined[j++] = '/';
        }
        in += 2;
    } else if (in[0] == '/' || in[0] == '\\') {
        if (cwd_drive) {
            joined[j++] = cwd_drive;
            joined[j++] = ':';
        }
    } else {
        for (int i = 0; shell_cwd[i] != '\0' && j < (int)sizeof joined - 2; i++)
            joined[j++] = shell_cwd[i];
        if (j > 0 && joined[j - 1] != '/' && joined[j - 1] != ':')
            joined[j++] = '/';
    }

    for (int i = 0; in[i] != '\0' && j < (int)sizeof joined - 1; i++)
        joined[j++] = in[i] == '\\' ? '/' : in[i];
    joined[j] = '\0';

    int o = 0, i = 0, base = 0, have_drive = 0;
    if (joined[0] && joined[1] == ':') {
        char dl = joined[0];
        if (dl >= 'a' && dl <= 'z') dl = (char)(dl - 32);
        if (dl != 'C') {
            if (cap < 4) return -1;
            out[o++] = dl;
            out[o++] = ':';
            out[o++] = '/';
            have_drive = 1;
            base = 3;
        }
        i = 2;
    }
    while (i < j) {
        while (i < j && joined[i] == '/')
            i++;
        int start = i;
        while (i < j && joined[i] != '/')
            i++;
        int len = i - start;
        if (len == 0)
            continue;
        if (len == 1 && joined[start] == '.')
            continue;
        if (len == 2 && joined[start] == '.' && joined[start + 1] == '.') {
            while (o > base && out[o - 1] != '/')
                o--;
            if (o > base)
                o--;
            continue;
        }
        if (o > base) {
            if (out[o - 1] != '/') {
                if (o + 1 >= cap) return -1;
                out[o++] = '/';
            }
        } else if (!have_drive) {
            if (o > 0 && out[o - 1] != '/') {
                if (o + 1 >= cap) return -1;
                out[o++] = '/';
            }
        }
        if (o + len >= cap)
            return -1;
        for (int k = 0; k < len; k++)
            out[o++] = joined[start + k];
    }
    out[o] = '\0';
    return 0;
}

static int shell_is_dir(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 1;
    if (vfs_isdir(path) == 1)
        return 1;
    /* Archive directories have no entry of their own; a child prefix is the
     * archive's way of saying the directory exists. */
    int plen = 0;
    while (path[plen] != '\0')
        plen++;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        int hit = 1;
        for (int k = 0; k < plen; k++)
            if (de.name[k] != path[k]) { hit = 0; break; }
        if (hit && de.name[plen] == '/')
            return 1;
    }
    return 0;
}

static void shell_cwd_text(char *out, int cap)
{
    int n = 0;
    int i = 0;
    if (shell_cwd[0] && shell_cwd[1] == ':') {
        if (n < cap - 1) out[n++] = shell_cwd[0];
        if (n < cap - 1) out[n++] = ':';
        i = 2;
    } else {
        if (n < cap - 1) out[n++] = 'C';
        if (n < cap - 1) out[n++] = ':';
    }
    if (n < cap - 1) out[n++] = '\\';
    while (shell_cwd[i] == '/' || shell_cwd[i] == '\\')
        i++;
    for (; shell_cwd[i] != '\0' && n < cap - 1; i++) {
        if (shell_cwd[i] == '/' || shell_cwd[i] == '\\') {
            if (n > 0 && out[n - 1] != '\\' && n < cap - 1)
                out[n++] = '\\';
        } else {
            out[n++] = shell_cwd[i];
        }
    }
    out[n] = '\0';
}

static void shell_prompt_text(char *out, int cap)
{
    char cwd[96];
    int n = 0;
    shell_cwd_text(cwd, sizeof cwd);
    if (ps_mode) {
        out[n++] = 'P';
        out[n++] = 'S';
        out[n++] = ' ';
    }
    for (int i = 0; cwd[i] != '\0' && n < cap - 2; i++)
        out[n++] = cwd[i];
    out[n++] = '>';
    out[n] = '\0';
}

static void cmd_cd(int argc, const char *const *argv)
{
    if (0) {
        const char *arg = argc >= 2 ? argv[1] : NULL;
        if (!arg) {
            /* print current */
            if (fat_cwd_path[0] == '\0') put_line("\\");
            else {
                char shown[96]; int n=0;
                shown[n++]='\\';
                for (int i=0; fat_cwd_path[i] && n<94; i++) shown[n++]=fat_cwd_path[i]=='/'?'\\':fat_cwd_path[i];
                shown[n]='\0';
                put_line(shown);
            }
            return;
        }
        if (strcmp(arg, "..") == 0) {
            /* strip last component */
            int last = -1;
            for (int i = 0; fat_cwd_path[i]; i++) if (fat_cwd_path[i] == '/') last = i;
            if (last >= 0) fat_cwd_path[last] = '\0';
            else fat_cwd_path[0] = '\0';
            uint16_t c;
            if (fat_cwd_path[0] == '\0') fat_cwd_cluster = 0;
            else if (fat16_resolve_dir(fat_cwd_path, &c) == 0) fat_cwd_cluster = c;
            /* sync shell_cwd for prompt */
            int n = 0;
            for (int i = 0; fat_cwd_path[i] && n < SHELL_CWD_MAX - 1; i++) shell_cwd[n++] = fat_cwd_path[i];
            shell_cwd[n] = '\0';
            serial_write("shell: cd ..\n");
            shell_set_errorlevel(0);
            return;
        }
        /* build target full path */
        char full[96]; int fi = 0;
        if (fat_cwd_path[0] != '\0') {
            for (int i = 0; fat_cwd_path[i] && fi < 90; i++) full[fi++] = fat_cwd_path[i];
            if (fi < 90) full[fi++] = '/';
        }
        for (int i = 0; arg[i] && fi < 94; i++) full[fi++] = arg[i];
        full[fi] = '\0';
        uint16_t c;
        if (fat16_resolve_dir(full, &c) == 0) {
            /* copy full to fat_cwd_path */
            int i = 0;
            while (full[i] && i < 95) { fat_cwd_path[i] = full[i]; i++; }
            fat_cwd_path[i] = '\0';
            fat_cwd_cluster = c;
            int n = 0;
            for (int i = 0; fat_cwd_path[i] && n < SHELL_CWD_MAX - 1; i++) shell_cwd[n++] = fat_cwd_path[i];
            shell_cwd[n] = '\0';
            char shown[96];
            shell_cwd_text(shown, sizeof shown);
            put_line(shown);
            serial_write("shell: cd ");
            serial_write(shown);
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("LE SYSTEME NE PEUT PAS TROUVER LE CHEMIN SPECIFIE.");
            shell_set_errorlevel(1);
        }
        return;
    }
    char path[96];
    const char *arg = argc >= 2 ? argv[1] : NULL;

    if (shell_path(arg, path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: cd refused - bad path\n");
        shell_set_errorlevel(1);
        return;
    }
    if (!shell_is_dir(path)) {
        put_line("LE SYSTEME NE PEUT PAS TROUVER LE CHEMIN SPECIFIE.");
        serial_write("shell: cd refused - no such directory ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }

    int n = 0;
    while (path[n] != '\0' && n < SHELL_CWD_MAX - 1)
        shell_cwd[n] = path[n], n++;
    shell_cwd[n] = '\0';

    char shown[96];
    shell_cwd_text(shown, sizeof shown);
    put_line(shown);
    serial_write("shell: cd ");
    serial_write(shown);
    serial_write("\n");
    shell_set_errorlevel(0);
}

/* --- PUSHD / POPD / PATH (cmd de base, lot 2) ---------------------------
 * The directory stack is the shell's own cwd stack (8 entries), not a drive
 * mapping Windows keeps per drive letter. PATH is stored as an environment
 * variable for scripts that read %PATH%; WindClone looks commands up in /bin
 * and the cwd as before, so PATH is informational here and said so below. */
#define DIR_STACK_MAX 8
static char dir_stack[DIR_STACK_MAX][SHELL_CWD_MAX];
static int dir_sp;

static void cmd_pushd(int argc, const char *const *argv)
{
    if (argc < 2) {
        char shown[96];
        shell_cwd_text(shown, sizeof shown);
        put_line(shown);
        for (int i = dir_sp - 1; i >= 0; i--) {
            char row[SHELL_COLS + 1];
            int n = 0;
            for (int j = 0; dir_stack[i][j] && n < SHELL_COLS; j++)
                row[n++] = dir_stack[i][j];
            row[n] = '\0';
            put_line(row);
        }
        serial_write("shell: pushd stack depth=");
        serial_write_dec((uint64_t)dir_sp);
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    char path[96];
    if (shell_path(argv[1], path, sizeof path) != 0 || !shell_is_dir(path)) {
        put_line("LE SYSTEME NE PEUT PAS TROUVER LE CHEMIN SPECIFIE.");
        serial_write("shell: pushd refused - no such directory\n");
        shell_set_errorlevel(1);
        return;
    }
    if (dir_sp >= DIR_STACK_MAX) {
        put_line("PUSHD: PILE DE DOSSIERS PLEINE (8).");
        serial_write("shell: pushd refused - stack full\n");
        shell_set_errorlevel(1);
        return;
    }
    int n = 0;
    while (shell_cwd[n] != '\0' && n < SHELL_CWD_MAX - 1) {
        dir_stack[dir_sp][n] = shell_cwd[n];
        n++;
    }
    dir_stack[dir_sp][n] = '\0';
    dir_sp++;
    cmd_cd(argc, argv);
    serial_write("shell: pushd depth=");
    serial_write_dec((uint64_t)dir_sp);
    serial_write("\n");
}

static void cmd_popd(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    if (dir_sp <= 0) {
        put_line("POPD: PILE DE DOSSIERS VIDE.");
        serial_write("shell: popd refused - empty stack\n");
        shell_set_errorlevel(1);
        return;
    }
    dir_sp--;
    int n = 0;
    while (dir_stack[dir_sp][n] != '\0' && n < SHELL_CWD_MAX - 1) {
        shell_cwd[n] = dir_stack[dir_sp][n];
        n++;
    }
    shell_cwd[n] = '\0';
    char shown[96];
    shell_cwd_text(shown, sizeof shown);
    put_line(shown);
    serial_write("shell: popd ");
    serial_write(shown);
    serial_write(" depth=");
    serial_write_dec((uint64_t)dir_sp);
    serial_write("\n");
    shell_set_errorlevel(0);
}

static void cmd_path(int argc, const char *const *argv)
{
    char val[BAT_ENV_VAL];
    if (argc >= 2) {
        int n = 0;
        for (int i = 1; i < argc && n < BAT_ENV_VAL - 1; i++) {
            if (i > 1 && n < BAT_ENV_VAL - 1) val[n++] = ';';
            for (int j = 0; argv[i][j] && n < BAT_ENV_VAL - 1; j++)
                val[n++] = argv[i][j];
        }
        val[n] = '\0';
        env_set("PATH", 4, val);
    } else {
        const char *cur = env_get("PATH");
        int n = 0;
        if (cur != NULL) {
            while (cur[n] != '\0' && n < BAT_ENV_VAL - 1) {
                val[n] = cur[n];
                n++;
            }
        } else {
            const char *def = "C:\\Windows\\system32;C:\\Windows";
            while (def[n] != '\0' && n < BAT_ENV_VAL - 1) {
                val[n] = def[n];
                n++;
            }
        }
        val[n] = '\0';
    }
    char line[SHELL_COLS + 1];
    int n = 0;
    const char *pre = "PATH=";
    for (int i = 0; pre[i] && n < SHELL_COLS; i++) line[n++] = pre[i];
    for (int i = 0; val[i] && n < SHELL_COLS; i++) line[n++] = val[i];
    line[n] = '\0';
    put_line(line);
    serial_write("shell: path ");
    serial_write(val);
    serial_write("\n");
    shell_set_errorlevel(0);
}

static void cmd_md(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: MD <DOSSIER>");
        shell_set_errorlevel(1);
        return;
    }
    if (0) {
        char full[96]; int fi = 0;
        if (fat_cwd_path[0] != '\0') {
            for (int i = 0; fat_cwd_path[i] && fi < 90; i++) full[fi++] = fat_cwd_path[i];
            if (fi < 90) full[fi++] = '/';
        }
        for (int i = 0; argv[1][i] && fi < 94; i++) full[fi++] = argv[1][i];
        full[fi] = '\0';
        if (fat16_mkdir_p(full) == 0) {
            put_line(tr("dossier_cree"));
            serial_write("shell: md ");
            serial_write(full);
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("IMPOSSIBLE DE CREER LE DOSSIER.");
            shell_set_errorlevel(1);
        }
        return;
    }
    char path[96];
    if (shell_path(argv[1], path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        shell_set_errorlevel(1);
        return;
    }
    /* vfs_mkdir() currently returns the tmpfs slot index (>= 0) rather than
     * 0; both spellings mean success, and checking only 0 made a second
     * directory look like a failure. */
    int64_t r = vfs_mkdir(path);
    if (r >= 0) {
        put_line(tr("dossier_cree"));
        serial_write("shell: md ");
        serial_write(path);
        serial_write("\n");
        disk_save();
        shell_set_errorlevel(0);
    } else {
        put_line(r == WC_EEXIST ? tr("ce_dossier_existe_deja") :
                 "IMPOSSIBLE DE CREER LE DOSSIER.");
        serial_write("shell: md refused ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
    }
}

static void cmd_type(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: TYPE <FICHIER> [...]");
        shell_set_errorlevel(1);
        return;
    }
    int errors = 0;
    for (int ai = 1; ai < argc; ai++) {
        char path[96];
        const char *raw = argv[ai];
        int cwd_drive = shell_cwd[0] && shell_cwd[1] == ':';
        if ((raw[0] != '/' || cwd_drive) && shell_path(raw, path, sizeof path) == 0)
            raw = path;
        int64_t fd = vfs_open(raw);
        if (fd < 0) {
            put_line("FICHIER INTROUVABLE.");
            serial_write("shell: type refused ");
            serial_write(raw);
            serial_write("\n");
            errors++;
            continue;
        }
        char buf[4096];
        int64_t got = vfs_read(fd, buf, sizeof buf - 1);
        vfs_close(fd);
        if (got < 0) {
            put_line("ERREUR DE LECTURE.");
            errors++;
            continue;
        }
        buf[got] = '\0';
        int start = 0;
        for (int i = 0; i <= got; i++) {
            if (buf[i] != '\n' && buf[i] != '\0')
                continue;
            if (buf[i] == '\0' && start == i)
                break;
            int end = i;
            if (end > start && buf[end - 1] == '\r')
                end--;
            char line[SHELL_COLS + 1];
            int k = 0;
            for (int j = start; j < end && k < SHELL_COLS; j++)
                line[k++] = buf[j];
            line[k] = '\0';
            put_line(line);
            start = i + 1;
            if (buf[i] == '\0')
                break;
        }
        serial_write("shell: type ");
        serial_write(raw);
        serial_write("\n");
    }
    shell_set_errorlevel(errors ? 1 : 0);
}

/* Lot 16/17 : la page est la hauteur reelle de la grille du terminal, moins
 * la ligne du prompt "-- PLUS --" (16 lignes sur la fenetre de 17 lignes,
 * plus si la fenetre est agrandie). Espace/PageDown page suivante, Entree
 * une ligne, PageUp/fleche haut reculent, fleche bas avance, Q quitte. */
static int more_rows, more_top, more_nlines;
static int more_lstart[2048];

static int more_page_rows(void)
{
    int gr = term.grid_rows > 0 ? term.grid_rows : SHELL_ROWS;
    int r = gr - 1;
    return r > 0 ? r : 1;
}

static void more_put_line(int idx)
{
    int st = more_lstart[idx];
    int en = (idx + 1 < more_nlines) ? more_lstart[idx + 1] : more_len;
    char line[SHELL_COLS + 1];
    int k = 0;
    while (st < en && more_buf[st] != '\n') {
        char c = more_buf[st++];
        if (c != '\r' && k < SHELL_COLS) line[k++] = c;
    }
    line[k] = '\0';
    put_line(line);
}

static void more_finish(void)
{
    more_wait = 0;
    serial_write("shell: more done pages=");
    serial_write_dec((uint64_t)more_pages);
    serial_write("\n");
    shell_set_errorlevel(0);
}

/* Affiche les lignes [more_pos, end) puis met a jour page, top et pause. */
static void more_show_to(int end, int enter, int reprint, int top)
{
    if (end > more_nlines) end = more_nlines;
    if (enter) {
        int shown = end > more_pos ? end - more_pos : 0;
        (void)shown;
    }
    if (reprint) {
        int last = top + more_rows;
        if (last > more_nlines) last = more_nlines;
        for (int i = top; i < last; i++) more_put_line(i);
        more_top = top;
        more_pos = last;
        more_done_lines = last;
        more_page = top / more_rows + 1;
    } else {
        int start = more_pos;
        if (end > more_len) end = more_len;
        while (more_pos < more_nlines && more_pos < end)
            more_put_line(more_pos++);
        (void)start;
        more_done_lines = more_pos;
        more_page = (more_pos + more_rows - 1) / more_rows;
        if (more_page < 1) more_page = 1;
        if (more_page > more_pages) more_page = more_pages;
        more_top = (more_page - 1) * more_rows;
    }
    if (more_page < 1) more_page = 1;
    if (more_page > more_pages) more_page = more_pages;
    if (enter) {
        serial_write("shell: more enter line=");
        serial_write_dec((uint64_t)more_done_lines);
        serial_write("/");
        serial_write_dec((uint64_t)more_total_lines);
        serial_write("\n");
    }
    serial_write("shell: more page ");
    serial_write_dec((uint64_t)more_page);
    serial_write("/");
    serial_write_dec((uint64_t)more_pages);
    serial_write("\n");
    if (more_pos < more_nlines) {
        more_wait = 1;
        put_line("-- PLUS -- (ESPACE/PAGEDOWN: PAGE, PAGEUP/HAUT: ARRIERE, ENTREE: LIGNE, Q: QUITTER)");
        serial_write("shell: more pause page ");
        serial_write_dec((uint64_t)more_page);
        serial_write("/");
        serial_write_dec((uint64_t)more_pages);
        serial_write("\n");
    } else {
        more_finish();
    }
}

static void more_show_lines(int want, int enter)
{
    if (more_pos >= more_nlines) { more_wait = 0; return; }
    int rows = want > 0 ? want : 1;
    int end = more_pos + rows;
    more_show_to(end, enter, 0, 0);
}

static void more_scroll(int dir, int page, int key_fwd)
{
    int nt;
    if (dir < 0) {
        nt = more_top - (page ? more_rows : 1);
        if (nt < 0) nt = 0;
        if (nt == more_top) {
            serial_write("shell: more at top\n");
            return;
        }
        serial_write("shell: more scroll back line=");
        serial_write_dec((uint64_t)(nt + 1));
        serial_write("/");
        serial_write_dec((uint64_t)more_total_lines);
        serial_write("\n");
        more_show_to(0, 0, 1, nt);
        return;
    }
    /* Forward from the current page top. */
    if (key_fwd) {
        more_show_lines(page ? more_rows : 1, 0);
        return;
    }
    (void)nt;
}

/* Lit une touche, en decodant les sequences CSI des fleches et PageUp/PageDown.
 * Rend : 1000+='up', 1001+='down', 1002+='pgup', 1003+='pgdn', sinon le byte. */
static int more_key(void)
{
    int c = shell_read_key_sync();
    if (c != 27)
        return c;
    int c2 = shell_read_key_sync();
    if (c2 != '[')
        return 27;
    char par[12]; int pn = 0;
    for (;;) {
        int b = shell_read_key_sync();
        if (b < 0) return -1;
        if ((b >= '0' && b <= '9') || b == ';') {
            if (pn < 10) par[pn++] = (char)b;
            continue;
        }
        par[pn] = '\0';
        if (b == 'A') return 1000;
        if (b == 'B') return 1001;
        if (b == '~') {
            int num = 0;
            for (int i = 0; i < pn; i++) if (par[i] >= '0' && par[i] <= '9') num = num * 10 + (par[i] - '0');
            if (num == 5) return 1002;
            if (num == 6) return 1003;
        }
        return 27;
    }
}

static void cmd_more(int argc, const char *const *argv)
{
    static char fbuf[4096];
    more_len = 0; more_pos = 0; more_page = 0; more_wait = 0;
    more_top = 0; more_nlines = 0;
    if (argc < 2) {
        if (pipe_in != NULL) {
            int n = (int)pipe_in_len;
            if (n > (int)sizeof fbuf - 1) n = (int)sizeof fbuf - 1;
            for (int i = 0; i < n; i++) fbuf[i] = pipe_in[i];
            fbuf[n] = '\0'; more_len = n;
            serial_write("shell: more source=pipe\n");
        } else {
            put_line("USAGE: MORE <FICHIER>");
            shell_set_errorlevel(1);
            serial_write("shell: more refused\n");
            return;
        }
    } else {
        char path[128];
        if (shell_path(argv[1], path, (int)sizeof path) != 0) {
            put_line("CHEMIN INVALIDE.");
            shell_set_errorlevel(1);
            return;
        }
        int fd = vfs_open(path);
        if (fd < 0) {
            put_line("FICHIER INTROUVABLE.");
            shell_set_errorlevel(1);
            serial_write("shell: more missing ");
            serial_write(path);
            serial_write("\n");
            return;
        }
        int got = (int)vfs_read(fd, fbuf, sizeof fbuf - 1);
        vfs_close(fd);
        if (got < 0) got = 0;
        fbuf[got] = '\0'; more_len = got;
        serial_write("shell: more file ");
        serial_write(path);
        serial_write("\n");
    }
    int lines = 0;
    for (int i = 0; i < more_len; i++) if (fbuf[i] == '\n' || i == more_len - 1) lines++;
    if (more_len == 0) lines = 0;
    more_buf[0] = '\0';
    for (int i = 0; i < more_len && i < (int)sizeof more_buf - 1; i++) more_buf[i] = fbuf[i];
    if (more_len < 0) more_len = 0;
    if (more_len > (int)sizeof more_buf - 1) more_len = (int)sizeof more_buf - 1;
    more_buf[more_len] = '\0';
    /* Index des debuts de ligne. */
    more_nlines = 0;
    if (more_len > 0) {
        more_lstart[more_nlines++] = 0;
        for (int i = 0; i < more_len && more_nlines < (int)(sizeof more_lstart / sizeof more_lstart[0]); i++) {
            if (more_buf[i] == '\n' && i + 1 < more_len) more_lstart[more_nlines++] = i + 1;
        }
    }
    if (more_nlines < lines) lines = more_nlines;
    int rows = more_page_rows();
    more_rows = rows;
    more_total_lines = lines;
    more_done_lines = 0;
    more_pages = (lines + rows - 1) / rows;
    if (more_pages < 1) more_pages = 1;
    serial_write("shell: more lines=");
    serial_write_dec((uint64_t)lines);
    serial_write(" pages=");
    serial_write_dec((uint64_t)more_pages);
    serial_write(" rows=");
    serial_write_dec((uint64_t)rows);
    serial_write("\n");
    if (lines == 0) { shell_set_errorlevel(0); more_pages = 0; return; }
    more_show_lines(rows, 0);
    while (more_wait) {
        int c = more_key();
        if (c < 0) break;
        if (c == 'q' || c == 'Q') {
            more_wait = 0; more_pos = more_nlines;
            serial_write("shell: more quit\n");
            shell_set_errorlevel(0);
            break;
        }
        if (c == ' ' || c == 1003) {
            if (more_pos < more_top + more_rows || more_pos >= more_nlines) {
                int end = more_top + more_rows;
                if (end > more_nlines) end = more_nlines;
                more_show_to(end, 0, 0, 0);
            } else {
                int nt = more_top + more_rows;
                more_show_to(nt + more_rows, 0, 0, 0);
            }
            if (c == 1003) serial_write("shell: more pagedown\n");
        } else if (c == '\r' || c == '\n' || c == 1001) {
            more_show_lines(1, c == '\r' || c == '\n');
        } else if (c == 1002) {
            more_scroll(-1, 1, 0);
        } else if (c == 1000) {
            more_scroll(-1, 0, 0);
        }
    }
}

static void cmd_rd(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: RD [/S] [/Q] <DOSSIER>");
        shell_set_errorlevel(1);
        return;
    }
    int rec = 0, quiet = 0;
    const char *raw = argv[1];
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/s")) rec = 1;
        else if (ci_equal(argv[i], "/q")) quiet = 1;
        else raw = argv[i];
    }
    char path[160];
    if (shell_path(raw, path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        shell_set_errorlevel(1);
        return;
    }
    int64_t r = WC_EBUSY;
    if (rec) {
        char prefix[164];
        int pn = 0;
        for (int i = 0; path[i] && pn < (int)sizeof prefix - 2; i++) prefix[pn++] = path[i];
        if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
        prefix[pn] = '\0';
        struct wc_dirent de;
        int removed = 0;
        for (;;) {
            int hit = 0;
            for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
                int k = 0;
                while (prefix[k] && de.name[k] == prefix[k]) k++;
                if (prefix[k] != '\0' || de.name[k] == '\0') continue;
                if (vfs_isdir(de.name) == 1) continue;
                if (vfs_remove(de.name) == 0) { removed++; hit = 1; break; }
            }
            if (!hit) break;
        }
        for (;;) {
            int best = -1, bestlen = -1;
            for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
                int k = 0;
                while (prefix[k] && de.name[k] == prefix[k]) k++;
                if (prefix[k] != '\0' || de.name[k] == '\0') continue;
                int l = 0; while (de.name[l]) l++;
                if (l > bestlen) { bestlen = l; best = (int)i; }
            }
            if (best < 0) break;
            if (vfs_dirent((uint64_t)best, &de) != 0) break;
            char nm[160];
            int n = 0;
            while (de.name[n] && n < (int)sizeof nm - 1) { nm[n] = de.name[n]; n++; }
            nm[n] = '\0';
            if (vfs_remove(nm) != 0) break;
            removed++;
        }
        r = vfs_remove(path);
        if (r == 0) removed++;
        if (r == 0) {
            put_line(tr("dossier_supprime"));
            serial_write("shell: rd /s ");
            if (quiet) serial_write("/q ");
            serial_write(path);
            serial_write(" removed=");
            serial_write_dec((uint64_t)removed);
            serial_write("\n");
            disk_save();
            shell_set_errorlevel(0);
            return;
        }
    } else {
        r = vfs_remove(path);
        if (r == 0) {
            put_line(tr("dossier_supprime"));
            serial_write("shell: rd ");
            serial_write(path);
            serial_write("\n");
            disk_save();
            shell_set_errorlevel(0);
            return;
        }
    }
    put_line(r == WC_EBUSY ? "LE DOSSIER N'EST PAS VIDE." :
             r == WC_EPERM ? tr("dossier_systeme_suppression_impossible") :
             "IMPOSSIBLE DE SUPPRIMER LE DOSSIER.");
    serial_write("shell: rd refused ");
    serial_write(path);
    serial_write("\n");
    shell_set_errorlevel(1);
}

/* Copy one file, in 4 KiB chunks, through the same VFS a program uses. The
 * destination is replaced when it already exists, which is COPY's default. */
static int shell_copy_file(const char *from, const char *to)
{
    int in = vfs_open(from);
    if (in < 0)
        return in;
    int out = vfs_open_flags(to, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        vfs_close(in);
        return out;
    }

    uint8_t buf[4096];
    uint64_t total = 0;
    for (;;) {
        int64_t got = vfs_read(in, buf, sizeof buf);
        if (got < 0) {
            vfs_close(in);
            vfs_close(out);
            return (int)got;
        }
        if (got == 0)
            break;
        int64_t put = vfs_write(out, buf, (uint64_t)got);
        if (put != got) {
            vfs_close(in);
            vfs_close(out);
            return put < 0 ? (int)put : WC_ENOSPC;
        }
        total += (uint64_t)got;
    }
    uint64_t smt = vfs_mtime(from);
    vfs_close(in);
    vfs_close(out);
    if (smt != 0)
        vfs_set_mtime(to, smt);
    serial_write("shell: copied ");
    serial_write(from);
    serial_write(" -> ");
    serial_write(to);
    serial_write(" (");
    serial_write_dec(total);
    serial_write(" bytes)\n");
    return 0;
}

static void __attribute__((unused))
cmd_copy(int argc, const char *const *argv)
{
    int a = 1;
    while (a < argc - 2 && argv[a][0] == '/' &&
           (ci_equal(argv[a], "/b") || ci_equal(argv[a], "/a") ||
            ci_equal(argv[a], "/y") || ci_equal(argv[a], "/v")))
        a++;
    if (argc - a < 2) {
        put_line("USAGE: COPY [/B] [/Y] <SOURCE> <DESTINATION>");
        shell_set_errorlevel(1);
        return;
    }
    if (0) {
        const char *fa = argv[a], *ta = argv[a + 1];
        char from[96], to[96];
        int fi = 0;
        if (fat_cwd_path[0] != '\0') { for (int i = 0; fat_cwd_path[i] && fi < 90; i++) from[fi++] = fat_cwd_path[i]; if (fi < 90) from[fi++] = '/'; }
        for (int i = 0; fa[i] && fi < 94; i++) from[fi++] = fa[i];
        from[fi] = '\0';
        int ti = 0;
        if (fat_cwd_path[0] != '\0') { for (int i = 0; fat_cwd_path[i] && ti < 90; i++) to[ti++] = fat_cwd_path[i]; if (ti < 90) to[ti++] = '/'; }
        for (int i = 0; ta[i] && ti < 94; i++) to[ti++] = ta[i];
        to[ti] = '\0';
        static char buf[65536];
        int got = fat16_read_file_p(from[0] ? from : fa, buf, sizeof buf);
        if (got < 0) {
            put_line("FICHIER SOURCE INTROUVABLE.");
            shell_set_errorlevel(1);
            return;
        }
        if (fat16_write_file_p(to[0] ? to : ta, buf, got) == 0) {
            put_line(tr("k_1_fichiers_copies"));
            shell_set_errorlevel(0);
        } else {
            put_line(tr("copie_impossible"));
            shell_set_errorlevel(1);
        }
        return;
    }

    char from[96], to[96];
    const char *fa = argv[a], *ta = argv[a + 1];
    int cwd_drive_c = shell_cwd[0] && shell_cwd[1] == ':';
    if ((fa[0] != '/' || cwd_drive_c) && shell_path(fa, from, sizeof from) == 0)
        fa = from;
    if ((ta[0] != '/' || cwd_drive_c) && shell_path(ta, to, sizeof to) == 0)
        ta = to;
    int nf = 0, nt = 0;
    while (fa[nf] != '\0' && nf < (int)sizeof from - 1)
        from[nf] = fa[nf], nf++;
    from[nf] = '\0';
    while (ta[nt] != '\0' && nt < (int)sizeof to - 1)
        to[nt] = ta[nt], nt++;
    to[nt] = '\0';
    if (shell_is_dir(from)) {
        put_line(tr("copie_de_dossier_utilisez_lexplorateur"));
        serial_write("shell: copy refused directory ");
        serial_write(from);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    if (shell_is_dir(to)) {
        char dst[128];
        int n = 0;
        for (int i = 0; to[i] != '\0' && n < (int)sizeof dst - 2; i++)
            dst[n++] = to[i];
        if (n > 0 && dst[n - 1] != '/')
            dst[n++] = '/';
        const char *base = shell_base(from);
        for (int i = 0; base[i] != '\0' && n < (int)sizeof dst - 1; i++)
            dst[n++] = base[i];
        dst[n] = '\0';
        int n2 = 0;
        while (dst[n2] != '\0' && n2 < (int)sizeof to - 1)
            to[n2] = dst[n2], n2++;
        to[n2] = '\0';
    }

    int64_t r = shell_copy_file(from, to);
    if (r == 0) {
        put_line(tr("k_1_fichiers_copies"));
        disk_save();
        shell_set_errorlevel(0);
    } else {
        put_line(r == WC_EPERM ? tr("acces_refuse_fichier_systeme") :
                 r == WC_ENOENT ? "FICHIER SOURCE INTROUVABLE." :
                 tr("copie_impossible"));
        serial_write("shell: copy refused ");
        serial_write(from);
        serial_write(" -> ");
        serial_write(to);
        serial_write("\n");
        shell_set_errorlevel(1);
    }
}


struct xcopy_stats { unsigned files; uint64_t bytes; };

static long long xcopy_date_epoch(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)(era * 146097 + doe - 719468) * 86400LL;
}

static int xcopy_parse_date(const char *s, long long *out)
{
    int y = 0, m = 0, d = 0;
    int n = 0;
    while (*s >= '0' && *s <= '9') { y = y * 10 + (*s++ - '0'); n++; }
    if (n != 4 || *s != '-') return 0;
    s++; n = 0;
    while (*s >= '0' && *s <= '9') { m = m * 10 + (*s++ - '0'); n++; }
    if (n < 1 || n > 2 || *s != '-') return 0;
    s++; n = 0;
    while (*s >= '0' && *s <= '9') { d = d * 10 + (*s++ - '0'); n++; }
    if ((n < 1 || n > 2) || *s != '\0' || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    *out = xcopy_date_epoch(y, m, d);
    return 1;
}

static void xcopy_mirror(const char *from, const char *to)
{
    char fp[180], tp[180];
    int fn = 0, tn = 0;
    for (int i = (from[0] == '/') ? 1 : 0; from[i] && fn < 170; i++) fp[fn++] = from[i];
    if (fn > 0 && fp[fn - 1] != '/') fp[fn++] = '/';
    fp[fn] = '\0';
    for (int i = (to[0] == '/') ? 1 : 0; to[i] && tn < 170; i++) tp[tn++] = to[i];
    if (tn > 0 && tp[tn - 1] != '/') tp[tn++] = '/';
    tp[tn] = '\0';
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        int k = 0;
        while (tp[k] && de.name[k] == tp[k]) k++;
        if (tp[k] != '\0' || de.name[k] == '\0') continue;
        if (vfs_isdir(de.name) == 1) continue;
        char src[200]; int sl = 0;
        for (int q = 0; fp[q] && sl < 190; q++) src[sl++] = fp[q];
        for (int q = 0; de.name[k + q] && sl < 195; q++) src[sl++] = de.name[k + q];
        src[sl] = '\0';
        if (vfs_exists(src)) continue;
        char full[200]; int xl = 0;
        full[xl++] = '/';
        for (int q = 0; de.name[q] && xl < 195; q++) full[xl++] = de.name[q];
        full[xl] = '\0';
        if (vfs_remove(full) == 0) {
            serial_write("shell: mirror removed ");
            serial_write(full);
            serial_write("\n");
        }
    }
    for (int pass = 0; pass < 4; pass++) {
        int progress = 0;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            int k = 0;
            while (tp[k] && de.name[k] == tp[k]) k++;
            if (tp[k] != '\0' || de.name[k] == '\0') continue;
            if (vfs_isdir(de.name) != 1) continue;
            char src[200]; int sl = 0;
            for (int q = 0; fp[q] && sl < 190; q++) src[sl++] = fp[q];
            for (int q = 0; de.name[k + q] && sl < 195; q++) src[sl++] = de.name[k + q];
            src[sl] = '\0';
            if (vfs_exists(src)) continue;
            char full[200]; int xl = 0;
            full[xl++] = '/';
            for (int q = 0; de.name[q] && xl < 195; q++) full[xl++] = de.name[q];
            full[xl] = '\0';
            if (vfs_remove(full) == 0) {
                serial_write("shell: mirror removed dir ");
                serial_write(full);
                serial_write("\n");
                progress = 1;
            }
        }
        if (!progress) break;
    }
}

/* Lot 13 : xcopy copie les quatre attributs VFS (cache, lecture seule,
 * systeme, archive) de la source vers la destination, fichiers et dossiers. */
static void xcopy_copy_attrs(const char *from, const char *to)
{
    vfs_set_hidden(to, vfs_is_hidden(from));
    vfs_set_readonly(to, vfs_is_readonly(from));
    vfs_set_system(to, vfs_is_system(from));
    vfs_set_archive(to, vfs_is_archive(from));
}

static uint64_t xcopy_file_bytes(const char *path)
{
    int fd = vfs_open(path);
    if (fd < 0) return 0;
    int64_t n = vfs_size(fd);
    vfs_close(fd);
    return n > 0 ? (uint64_t)n : 0;
}

static void xcopy_walk(const char *from, const char *to, int rec, int empty_dirs,
                       int mir, int date_mode, long long date_min,
                       int only_archive, int clear_archive, struct xcopy_stats *st)
{
    char prefix[180]; int pn = 0;
    for (int i = (from[0] == '/') ? 1 : 0; from[i] && pn < (int)sizeof prefix - 2; i++) prefix[pn++] = from[i];
    if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
    prefix[pn] = '\0';
    char names[64][48]; int n = 0; int isd[64];
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && n < 64; i++) {
        int k = 0;
        while (prefix[k] && de.name[k] == prefix[k]) k++;
        if (prefix[k] != '\0' || de.name[k] == '\0') continue;
        const char *rest = de.name + k;
        int nested = 0;
        for (const char *q = rest; *q; q++) if (*q == '/') { nested = 1; break; }
        if (nested) continue;
        int len = 0; while (rest[len] && len < 47) len++;
        for (int q = 0; q <= len; q++) names[n][q] = rest[q];
        isd[n] = (vfs_isdir(de.name) == 1);
        n++;
    }
    for (int i = 0; i < n; i++) {
        char cf[200], ct[200]; int fl = 0, tl = 0;
        for (int k = 0; from[k] && fl < 190; k++) cf[fl++] = from[k];
        if (fl > 0 && cf[fl - 1] != '/') cf[fl++] = '/';
        for (int k = 0; names[i][k] && fl < 195; k++) cf[fl++] = names[i][k];
        cf[fl] = '\0';
        for (int k = 0; to[k] && tl < 190; k++) ct[tl++] = to[k];
        if (tl > 0 && ct[tl - 1] != '/') ct[tl++] = '/';
        for (int k = 0; names[i][k] && tl < 195; k++) ct[tl++] = names[i][k];
        ct[tl] = '\0';
        if (isd[i]) {
            if (!rec) continue;
            if (vfs_mkdir(ct) >= 0) st->bytes += 0;
            xcopy_copy_attrs(cf, ct);
            xcopy_walk(cf, ct, rec, empty_dirs, mir, date_mode, date_min,
                       only_archive, clear_archive, st);
            continue;
        }
        uint64_t mt = vfs_mtime(cf);
        if (date_mode) {
            if (date_min > 0) {
                if ((long long)mt < date_min) continue;
            } else if (vfs_exists(ct) && vfs_mtime(ct) >= mt) {
                continue;
            }
        }
        if (only_archive && !vfs_is_archive(cf)) continue;
        if (shell_copy_file(cf, ct) == 0) {
            xcopy_copy_attrs(cf, ct);
            if (clear_archive) vfs_set_archive(cf, 0);
            st->files++;
            st->bytes += xcopy_file_bytes(cf);
        }
        if (mir) xcopy_mirror(cf, ct);
    }
    if (mir) xcopy_mirror(from, to);
}

static void cmd_xtree(const char *cmd, int argc, const char *const *argv)
{
    const char *src = NULL, *dst = NULL;
    int opt_e = 0, opt_s = 0, opt_mir = 0, date_mode = 0, opt_h = 0;
    int only_archive = 0, clear_archive = 0;
    long long date_min = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (ci_equal(a, "/e")) { opt_e = 1; opt_s = 1; continue; }
        if (ci_equal(a, "/s")) { opt_s = 1; continue; }
        if (ci_equal(a, "/h")) { opt_h = 1; continue; }
        if (ci_equal(a, "/y") || ci_equal(a, "/q") || ci_equal(a, "/i") || ci_equal(a, "/c")) continue;
        if (ci_equal(a, "/mir")) { opt_mir = 1; opt_e = 1; opt_s = 1; continue; }
        if (ci_equal(a, "/a")) { only_archive = 1; continue; }
        if (ci_equal(a, "/m")) { only_archive = 1; clear_archive = 1; continue; }
        if (ci_equal(a, "/d")) { date_mode = 1; continue; }
        if ((a[0] == '/' || a[0] == '-') && (a[1] == 'd' || a[1] == 'D') && a[2] == ':') {
            date_mode = 1;
            if (!xcopy_parse_date(a + 3, &date_min)) {
                put_line("XCOPY: DATE INVALIDE (AAAA-MM-JJ).");
                serial_write("shell: ");
                serial_write(cmd);
                serial_write(" refused - bad /d date\n");
                shell_set_errorlevel(1);
                return;
            }
            continue;
        }
        if (a[0] == '-') continue;
        if (src == NULL) src = a;
        else if (dst == NULL) { dst = a; break; }
    }
    if (src == NULL || dst == NULL) {
        put_line(cmd[0] == 'x' ? "USAGE: XCOPY <SOURCE> <DESTINATION> [/S] [/E] [/Y] [/D[:AAAA-MM-JJ]]" :
                                 "USAGE: ROBOCOPY <SOURCE> <DESTINATION> [/E] [/MIR] [/D[:AAAA-MM-JJ]]");
        serial_write("shell: ");
        serial_write(cmd);
        serial_write(" refused - usage\n");
        shell_set_errorlevel(1);
        return;
    }
    char from[160], to[160];
    int sp = (src[0] == '/') ? 0 : shell_path(src, from, sizeof from);
    int dp = (dst[0] == '/') ? 0 : shell_path(dst, to, sizeof to);
    if (src[0] == '/') { int k = 0; while (src[k] && k < 159) { from[k] = src[k]; k++; } from[k] = '\0'; }
    if (dst[0] == '/') { int k = 0; while (dst[k] && k < 159) { to[k] = dst[k]; k++; } to[k] = '\0'; }
    if (sp != 0 || dp != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: ");
        serial_write(cmd);
        serial_write(" refused - bad path\n");
        shell_set_errorlevel(1);
        return;
    }
    if (!vfs_exists(from) && !shell_is_dir(from)) {
        put_line("FICHIER SOURCE INTROUVABLE.");
        serial_write("shell: ");
        serial_write(cmd);
        serial_write(" refused - missing source ");
        serial_write(from);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    struct xcopy_stats st = { 0, 0 };
    if (!shell_is_dir(from)) {
        if (shell_is_dir(to)) {
            char joined[192]; int n = 0;
            for (int i = 0; to[i] != '\0' && n < (int)sizeof joined - 2; i++) joined[n++] = to[i];
            if (n > 0 && joined[n - 1] != '/') joined[n++] = '/';
            const char *base = shell_base(from);
            for (int i = 0; base[i] != '\0' && n < (int)sizeof joined - 1; i++) joined[n++] = base[i];
            joined[n] = '\0';
            int k = 0; while (joined[k] != '\0' && k < (int)sizeof to - 1) { to[k] = joined[k]; k++; }
            to[k] = '\0';
        }
        int skip = 0;
        if (date_mode) {
            uint64_t mt = vfs_mtime(from);
            if (date_min > 0 && (long long)mt < date_min) skip = 1;
            else if (date_min == 0 && vfs_exists(to) && vfs_mtime(to) >= mt) skip = 1;
        }
        if (only_archive && !vfs_is_archive(from)) skip = 1;
        if (!skip && shell_copy_file(from, to) == 0) {
            xcopy_copy_attrs(from, to);
            if (clear_archive) vfs_set_archive(from, 0);
            st.files = 1;
            st.bytes = xcopy_file_bytes(from);
        }
    } else {
        vfs_mkdir(to);
        xcopy_copy_attrs(from, to);
        xcopy_walk(from, to, opt_s || opt_e || opt_mir, opt_e || opt_mir, opt_mir,
                   date_mode, date_min, only_archive, clear_archive, &st);
    }
    const char *lfrom = from[0] == '/' ? from + 1 : from;
    const char *lto = to[0] == '/' ? to + 1 : to;
    serial_write("shell: ");
    serial_write(cmd);
    serial_write(" ");
    serial_write(lfrom);
    serial_write(" -> ");
    serial_write(lto);
    serial_write(" files=");
    serial_write_dec((uint64_t)st.files);
    serial_write(" bytes=");
    serial_write_dec(st.bytes);
    serial_write(" e=");
    serial_write_dec((uint64_t)opt_e);
    serial_write(" mir=");
    serial_write_dec((uint64_t)opt_mir);
    serial_write(" date=");
    serial_write_dec((uint64_t)date_mode);
    serial_write(" attr=1 a=");
    serial_write_dec((uint64_t)only_archive);
    serial_write(" m=");
    serial_write_dec((uint64_t)clear_archive);
    serial_write(" h=");
    serial_write_dec((uint64_t)opt_h);
    serial_write("\n");
    put_line(cmd[0] == 'x' ? "XCOPY TERMINE." : "ROBOCOPY TERMINE.");
    disk_save();
    shell_set_errorlevel(0);
}

static void cmd_xcopy(int argc, const char *const *argv)
{
    cmd_xtree("xcopy", argc, argv);
}

static void cmd_robocopy(int argc, const char *const *argv)
{
    cmd_xtree("robocopy", argc, argv);
}

static void cmd_explorer(int argc, const char *const *argv)
{
    if (argc < 2) {
        desktop_open_explorer("");
        return;
    }
    char path[96];
    if (shell_path(argv[1], path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        shell_set_errorlevel(1);
        return;
    }
    if (vfs_exists(path) && !shell_is_dir(path)) {
        explorer_open_path(path);
        return;
    }
    if (vfs_exists(path)) {
        desktop_open_explorer(path);
        return;
    }
    put_line("FICHIER INTROUVABLE.");
    shell_set_errorlevel(1);
}

static void cmd_start(int argc, const char *const *argv)
{
    int a = 1, wait_mode = 0;
    while (a < argc) {
        const char *s = argv[a];
        if (s[0] == '\0' || (s[0] == '"' && s[1] == '"')) {
            a++;                     /* start's empty title */
        } else if (s[0] == '/' && !vfs_exists(s)) {
            if (ci_equal(s, "/wait")) wait_mode = 1;
            a++;                     /* switch, not an absolute path */
        } else {
            break;
        }
    }
    if (a >= argc) {
        put_line("USAGE: START [/WAIT] <PROGRAMME> [ARGS]");
        shell_set_errorlevel(1);
        return;
    }

    char name[96];
    int nn = 0;
    const char *src = argv[a];
    if (*src == '"' || *src == '\'')
        src++;
    while (*src != '\0' && *src != '"' && *src != '\'' && nn < 95)
        name[nn++] = *src++;
    name[nn] = '\0';
    if (nn == 0) {
        put_line("USAGE: START [/WAIT] <PROGRAMME> [ARGS]");
        shell_set_errorlevel(1);
        return;
    }

    char path[96];
    if (shell_path(name, path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        shell_set_errorlevel(1);
        return;
    }
    /* Lot 10 (0.1.801): START <programme.exe> queues the program the way
     * CreateProcess does without waiting: the prompt returns at once and the
     * idle loop runs the child. */
    {
        int pn = 0;
        while (path[pn] != '\0')
            pn++;
        if (pn > 4 && path[pn - 4] == '.' &&
            (path[pn - 3] == 'e' || path[pn - 3] == 'E') &&
            (path[pn - 2] == 'x' || path[pn - 2] == 'X') &&
            (path[pn - 1] == 'e' || path[pn - 1] == 'E') &&
            vfs_exists(path)) {
            char abspath[96];
            int an = 0;
            if (path[0] != '/' && an < 95)
                abspath[an++] = '/';
            for (int i = 0; path[i] != '\0' && an < 95; i++)
                abspath[an++] = path[i];
            abspath[an] = '\0';
            const char *sargv[USER_ARG_MAX];
            int sc = 0;
            sargv[sc++] = abspath;
            for (int i = a + 1; i < argc && sc < USER_ARG_MAX; i++)
                sargv[sc++] = argv[i];
            if (win32_spawn(abspath, sc, sargv) > 0) {
                serial_write("shell: start queued ");
                serial_write(abspath);
                serial_write("\n");
                shell_set_errorlevel(0);
                return;
            }
        }
    }
    if (vfs_exists(path) && !shell_is_dir(path)) {
        char line[SHELL_COLS + 1];
        int n = 0;
        const char *pre = "view /";
        for (; *pre != '\0' && n < SHELL_COLS - 1; pre++)
            line[n++] = *pre;
        for (int i = 0; path[i] != '\0' && n < SHELL_COLS - 1; i++)
            line[n++] = path[i];
        line[n] = '\0';
        shell_exec_line(line);
        return;
    }

    char bin[96];
    if (!vfs_exists(path) && !vfs_exists(name)) {
        int n = 0;
        const char *pre = "bin/";
        for (; *pre != '\0'; pre++)
            bin[n++] = *pre;
        for (int i = 0; name[i] != '\0' && n < 95; i++)
            bin[n++] = name[i];
        bin[n] = '\0';
        if (!vfs_exists(bin)) {
            put_line("START: PROGRAMME INTROUVABLE.");
            serial_write("shell: start refused - no such program\n");
            shell_set_errorlevel(1);
            return;
        }
    } else {
        int n = 0;
        const char *pre = "/bin/";
        for (; *pre != '\0'; pre++) bin[n++] = *pre;
        for (int i = 0; name[i] != '\0' && n < 95; i++) bin[n++] = name[i];
        bin[n] = '\0';
    }

    const char *sargv[USER_ARG_MAX];
    int sc = 0;
    sargv[sc++] = name;
    for (int k = a + 1; k < argc && sc < USER_ARG_MAX; k++) sargv[sc++] = argv[k];

    if (wait_mode) {
        keep_errorlevel = 0;
        serial_write("shell: start /wait '");
        serial_write(name);
        serial_write("'\n");
        int pid = 0, prio = launch_priority;
        launch_priority = PROC_PRIO_DEFAULT;
        if (proc_spawn_async_prio(bin, sc, sargv, &pid, prio) == -1) {
            put_line("IMPOSSIBLE DE LANCER CE PROGRAMME");
            serial_write("shell: start /wait failed\n");
            shell_set_errorlevel(8);
            return;
        }
        serial_write("shell: start /wait pid ");
        serial_write_dec((uint64_t)pid);
        serial_write("\n");
        int guard = 0;
        while (proc_pid_live(pid) && guard++ < 2000000)
            proc_sched_visit();
        serial_write("shell: start /wait done pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" errorlevel=");
        serial_write_dec((uint64_t)(last_errorlevel < 0 ? -last_errorlevel : last_errorlevel));
        serial_write("\n");
        return;
    }
    launch(sc, sargv, "running", "from start");
    shell_set_errorlevel(0);
}

/* --- Lot 13 : commandes ajoutees (tar, curl, where, comp, timeout, assoc,
 * ftype) et ping ICMP reel ------------------------------------------------ */
static int shell_file_read(const char *path, char *buf, int cap)
{
    int fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0;
    while (n < cap - 1) {
        int64_t r = vfs_read((int)fd, buf + n, (uint64_t)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    buf[n] = '\0';
    return n;
}

/* TAR : enveloppe reelle de /bin/tar (ustar cree/liste/extrait), avec
 * traduction des chemins cmd (relatifs ou C:\...) vers le VFS. */
static void cmd_tar(int argc, const char *const *argv, const char *origin)
{
    if (argc < 2) {
        put_line("USAGE: TAR -cf|-xf|-tf ARCHIVE [FICHIERS]");
        serial_write("shell: tar refused - usage\n");
        shell_set_errorlevel(1);
        return;
    }
    const char *targv[USER_ARG_MAX];
    static char tbuf[USER_ARG_MAX][192];
    int n = 0;
    int expect_c = 0, in_cdir = 0;
    targv[n] = "tar";
    n++;
    for (int i = 1; i < argc && n < USER_ARG_MAX; i++) {
        const char *a = argv[i];
        if (a[0] == '-' && a[1] == 'C' && a[2] == '\0') {
            expect_c = 1;
        }
        if (a[0] == '-' || a[0] == '\0') {
            int k = 0;
            for (; a[k] && k < 190; k++) tbuf[n][k] = a[k];
            tbuf[n][k] = '\0';
        } else if (a[0] == '/' || (in_cdir && !expect_c)) {
            int k = 0;
            for (; a[k] && k < 190; k++) tbuf[n][k] = a[k];
            tbuf[n][k] = '\0';
        } else {
            char rel[160];
            if (shell_path(a, rel, sizeof rel) == 0) {
                int k = 0;
                tbuf[n][k++] = '/';
                for (; rel[k - 1] && k < 190; k++) tbuf[n][k] = rel[k - 1];
                tbuf[n][k] = '\0';
            } else {
                int k = 0;
                for (; a[k] && k < 190; k++) tbuf[n][k] = a[k];
                tbuf[n][k] = '\0';
            }
        }
        if (expect_c && a[0] != '-') {
            expect_c = 0;
            in_cdir = 1;
        }
        targv[n] = tbuf[n];
        n++;
    }
    serial_write("shell: tar");
    for (int i = 1; i < n; i++) {
        serial_write(" ");
        serial_write(targv[i]);
    }
    serial_write("\n");
    cmd_program(n, targv, origin);
    /* L'ERRORLEVEL vient de /bin/tar (0, 1 ou 2) ; ne pas l'ecraser. */
}

/* CURL : requete HTTP/HTTPS reelle via net_start_fetch/net_start_https, en
 * pompant net_visit() jusqu'a la fin (le shell remplace la boucle de repos).
 * -o FILE ecrit dans FILE (defaut /tmp/curl.out), -s n'affiche pas le corps.
 * Lot 15 : -H en-tete, -b cookie (ligne ou jar), -c jar de sortie, -d
 * formulaire cumulable, -f echec sur HTTP >= 400, codes de sortie curl. */
static void curl_cleanup(void)
{
    http_clear_extra_headers();
    http_set_cookie_override(NULL);
    net_clear_proxy();
}

/* Lot 17 : analyse une URL de proxy HTTP (http://hote[:port] ou hote:port).
 * Rend 0 ok, -1 invalide, -2 proxy HTTPS (CONNECT) non supporte. */
static int curl_parse_proxy(const char *s, char *host, int hcap, int *port)
{
    if (s == NULL || s[0] == '\0' || hcap < 2) return -1;
    if (strncmp(s, "https://", 8) == 0) return -2;
    if (strncmp(s, "http://", 7) == 0) s += 7;
    else {
        for (int k = 0; s[k] != '\0'; k++)
            if (s[k] == ':' && s[k + 1] == '/' && s[k + 2] == '/') return -1;
    }
    int hn = 0;
    while (*s && *s != ':' && *s != '/' && hn < hcap - 1) host[hn++] = *s++;
    if (hn == 0) return -1;
    host[hn] = '\0';
    if (*s == ':') {
        s++;
        int v = 0, any = 0;
        while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; any = 1; if (v > 65535) return -1; }
        if (!any || v <= 0) return -1;
        *port = v;
    } else {
        *port = 80;
    }
    if (*s != '\0' && *s != '/') return -1;
    return 0;
}

static int curl_vfs_path(const char *in, char *out, int cap)
{
    if (in == NULL || in[0] == '\0' || cap < 2)
        return -1;
    if (in[0] == '/') {
        int k = 0;
        for (; in[k] && k < cap - 1; k++) out[k] = in[k];
        out[k] = '\0';
        return 0;
    }
    char rel[160];
    if (shell_path(in, rel, sizeof rel) != 0)
        return -1;
    out[0] = '/';
    int k = 0;
    for (; rel[k] && k < cap - 2; k++) out[k + 1] = rel[k];
    out[k + 1] = '\0';
    return 0;
}

static int curl_write_file(const char *path, const char *data, int len)
{
    int fd = (int)vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return -1;
    int off = 0;
    while (off < len) {
        int64_t w = vfs_write((int)fd, data + off, (uint64_t)(len - off));
        if (w <= 0)
            break;
        off += (int)w;
    }
    vfs_close((int)fd);
    return off == len ? 0 : -1;
}

static int curl_save_jar(const char *path)
{
    static char buf[4096];
    int n = 0;
    const char *hdr = "# Netscape HTTP Cookie File\n# WindClone curl cookie jar\n";
    for (int i = 0; hdr[i] && n < (int)sizeof buf - 1; i++) buf[n++] = hdr[i];
    int count = http_cookie_count();
    for (int i = 0; i < count && i < 24; i++) {
        char name[40], domain[72], value[100];
        if (!http_cookie_get(i, name, sizeof name, domain, sizeof domain,
                             value, sizeof value))
            continue;
        const char *parts[7] = { domain, "TRUE", "/", "FALSE", "0", name, value };
        for (int p = 0; p < 7 && n < (int)sizeof buf - 2; p++) {
            if (p > 0) buf[n++] = '\t';
            for (int k = 0; parts[p][k] && n < (int)sizeof buf - 2; k++)
                buf[n++] = parts[p][k];
        }
        if (n < (int)sizeof buf - 1) buf[n++] = '\n';
    }
    return curl_write_file(path, buf, n);
}

/* Lit un jar Netscape ou des lignes nom=valeur et rend un en-tete Cookie. */
static int curl_load_cookie_file(const char *path, char *out, int cap)
{
    static char data[4096];
    int n = shell_file_read(path, data, sizeof data);
    if (n <= 0 || cap < 2)
        return 0;
    int o = 0, p = 0;
    while (p < n && o < cap - 1) {
        int e = p;
        while (e < n && data[e] != '\n') e++;
        int len = e - p;
        if (len > 0 && data[p + len - 1] == '\r') len--;
        if (len > 0 && data[p] != '#') {
            char line[256];
            int l = len > 254 ? 254 : len;
            for (int k = 0; k < l; k++) line[k] = data[p + k];
            line[l] = '\0';
            char name[48], val[112];
            name[0] = '\0'; val[0] = '\0';
            int tabs[8], nt = 0;
            for (int k = 0; k < l && nt < 8; k++)
                if (line[k] == '\t') tabs[nt++] = k;
            if (nt >= 5) {
                int a = tabs[4] + 1, b = nt >= 6 ? tabs[5] : l;
                int ni = 0;
                for (int k = a; k < b && ni < (int)sizeof name - 1; k++) name[ni++] = line[k];
                name[ni] = '\0';
                int vi = 0;
                int c = nt >= 6 ? tabs[5] + 1 : l;
                for (int k = c; k < l && vi < (int)sizeof val - 1; k++) val[vi++] = line[k];
                val[vi] = '\0';
            } else {
                int eq = -1;
                for (int k = 0; k < l; k++) if (line[k] == '=') { eq = k; break; }
                if (eq > 0) {
                    int ni = 0;
                    for (int k = 0; k < eq && ni < (int)sizeof name - 1; k++) name[ni++] = line[k];
                    name[ni] = '\0';
                    int vi = 0;
                    for (int k = eq + 1; k < l && vi < (int)sizeof val - 1; k++) val[vi++] = line[k];
                    val[vi] = '\0';
                }
            }
            if (name[0] != '\0') {
                if (o > 0 && o + 2 < cap - 1) { out[o++] = ';'; out[o++] = ' '; }
                for (int k = 0; name[k] && o < cap - 1; k++) out[o++] = name[k];
                if (o < cap - 1) out[o++] = '=';
                for (int k = 0; val[k] && o < cap - 1; k++) out[o++] = val[k];
            }
        }
        p = e + 1;
    }
    out[o] = '\0';
    return o;
}

/* Lot 24 : corps curl jusqu'a 16 Mio, tampon tas alloue a la demande et
 * conserve entre deux appels. */
#define CURL_BODY_MAX 16777216
static char *curl_form_buf;
static int   curl_form_cap;
static int curl_form_ensure(int need)
{
    if (need <= curl_form_cap)
        return 1;
    int cap = curl_form_cap ? curl_form_cap : 131072;
    while (cap < need && cap < CURL_BODY_MAX)
        cap *= 2;
    if (cap > CURL_BODY_MAX)
        cap = CURL_BODY_MAX;
    if (need > cap)
        return 0;
    char *nb = (char *)kmalloc((size_t)cap);
    if (nb == NULL)
        return 0;
    if (curl_form_buf != NULL) {
        int cp = curl_form_cap < need ? curl_form_cap : need;
        for (int i = 0; i < cp; i++)
            nb[i] = curl_form_buf[i];
        kfree(curl_form_buf);
    }
    curl_form_buf = nb;
    curl_form_cap = cap;
    return 1;
}

static void cmd_curl(int argc, const char *const *argv)
{
    const char *url = NULL, *out = NULL, *method = NULL;
    /* Lot 21 : jusqu'a CURL_MAX_STREAMS URL/-o dans un seul appel multiplex. */
    #define CURL_MAX_STREAMS 8
    const char *urls[CURL_MAX_STREAMS];
    const char *outs[CURL_MAX_STREAMS];
    int nurls = 0, nouts = 0;
    const char *cookie_src = NULL, *cookie_out = NULL;
    const char *upload_file = NULL;
    const char *proxy_arg = NULL;
    /* Lot 24 : corps -d/-T sur 16 Mio, tampon tas alloue a la demande
     * (le plafond de 131 071 octets du lot 23 est leve). */
    int form_len = 0;
    int silent = 0, head = 0, resume_kind = 0; /* 1 = offset, 2 = size existante */
    int fail = 0, headers_ok = 1, insecure = 0, max_time = 0;
    int proxy_used = 0, http2_asked = 0;
    char proxy_host[64]; int proxy_port = 0;
    uint64_t resume_off = 0;
    int follow = 0;
    http_clear_extra_headers();
    http_set_cookie_override(NULL);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((ci_equal(a, "-o") || ci_equal(a, "--output")) && i + 1 < argc) {
            const char *ov = argv[++i];
            if (nouts < CURL_MAX_STREAMS)
                outs[nouts] = ov;
            nouts++;
            continue;
        }
        if (ci_equal(a, "-s") || ci_equal(a, "-sS") || ci_equal(a, "--silent")) {
            silent = 1; continue;
        }
        if (ci_equal(a, "-L") || ci_equal(a, "--location")) { follow = 1; continue; }
        if (ci_equal(a, "-I") || ci_equal(a, "--head")) { head = 1; continue; }
        if (ci_equal(a, "-f") || ci_equal(a, "--fail")) { fail = 1; continue; }
        if (strcmp(a, "-k") == 0 || ci_equal(a, "--insecure")) { insecure = 1; continue; }
        if ((ci_equal(a, "--proxy") || strcmp(a, "-x") == 0) && i + 1 < argc) {
            proxy_arg = argv[++i]; continue;
        }
        if (ci_equal(a, "--http2") || ci_equal(a, "--http2-prior-knowledge")) {
            http2_asked = 1; continue;
        }
        if ((strcmp(a, "-m") == 0 || ci_equal(a, "--max-time")) && i + 1 < argc) {
            const char *v = argv[++i];
            int sec = 0; int ok = v[0] != '\0';
            for (int k = 0; v[k]; k++) {
                if (v[k] < '0' || v[k] > '9') { ok = 0; break; }
                if (sec < 100000) sec = sec * 10 + (v[k] - '0');
            }
            if (!ok || sec <= 0) {
                put_line("CURL: --MAX-TIME INVALIDE.");
                serial_write("shell: curl refused - bad max-time exit=2\n");
                curl_cleanup();
                shell_set_errorlevel(2);
                return;
            }
            max_time = sec; continue;
        }
        if ((strcmp(a, "-T") == 0 || ci_equal(a, "--upload-file")) && i + 1 < argc) {
            upload_file = argv[++i]; continue;
        }
        if ((ci_equal(a, "-X") || ci_equal(a, "--request")) && i + 1 < argc) {
            method = argv[++i]; continue;
        }
        if ((ci_equal(a, "-d") || ci_equal(a, "--data") || ci_equal(a, "--data-raw") ||
             ci_equal(a, "--data-ascii")) && i + 1 < argc) {
            const char *d = argv[++i];
            if (d[0] == '@' && d[1] != '\0') {
                /* Lot 22 : -d @fichier lit le corps depuis un fichier, ce qui
                 * depasse la ligne batch de 1024 octets ; lot 23 : 1 Mio ;
                 * lot 24 : 16 Mio sur le tas. */
                if (form_len > 0 && curl_form_buf != NULL && form_len < curl_form_cap - 1)
                    curl_form_buf[form_len++] = '&';
                if (d[1] == '-' && d[2] == '\0') {
                    /* Lot 23 : -d @- lit l'entree standard : tube d'etage ou
                     * fichier `<`. Sans source liee, refus explicite. */
                    if (!shell_pipe_bound() && !shell_input_bound()) {
                        put_line("CURL: -D @- SANS ENTREE STANDARD.");
                        serial_write("shell: curl refused - stdin not bound exit=26\n");
                        curl_cleanup();
                        shell_set_errorlevel(26);
                        return;
                    }
                    int trunc = 0;
                    for (;;) {
                        char probe;
                        if (curl_form_buf == NULL || form_len >= curl_form_cap - 1) {
                            if (curl_form_cap >= CURL_BODY_MAX) {
                                if (shell_pipe_bound() ? shell_pipe_read(&probe, 1) > 0
                                                       : shell_input_read(&probe, 1) > 0)
                                    trunc = 1;
                                break;
                            }
                            int want = curl_form_cap ? curl_form_cap * 2 : 131072;
                            if (want > CURL_BODY_MAX) want = CURL_BODY_MAX;
                            if (!curl_form_ensure(want)) { trunc = 1; break; }
                        }
                        uint64_t rd = shell_pipe_bound()
                            ? shell_pipe_read(curl_form_buf + form_len, (uint64_t)(curl_form_cap - 1 - form_len))
                            : shell_input_read(curl_form_buf + form_len, (uint64_t)(curl_form_cap - 1 - form_len));
                        if (rd == 0) break;
                        form_len += (int)rd;
                    }
                    if (trunc)
                        serial_write("shell: curl data truncated at 16777215 bytes\n");
                    continue;
                }
                {
                    int pfd = vfs_open(d + 1);
                    int64_t psz = pfd >= 0 ? vfs_size(pfd) : -1;
                    if (pfd >= 0) vfs_close(pfd);
                    int want = psz > 0 ? (int)(psz + 2) : 131072;
                    if (want > CURL_BODY_MAX) want = CURL_BODY_MAX;
                    if (want < 131072) want = 131072;
                    if (!curl_form_ensure(want)) {
                        put_line("CURL: MEMOIRE INSUFFISANTE.");
                        serial_write("shell: curl refused - out of memory exit=26\n");
                        curl_cleanup();
                        shell_set_errorlevel(26);
                        return;
                    }
                }
                int rd = shell_file_read(d + 1, curl_form_buf + form_len,
                                         curl_form_cap - 1 - form_len);
                if (rd < 0) {
                    put_line("CURL: FICHIER DE DONNEES INTROUVABLE.");
                    serial_write("shell: curl refused - data file missing exit=26\n");
                    curl_cleanup();
                    shell_set_errorlevel(26);
                    return;
                }
                form_len += rd;
                if (form_len >= curl_form_cap - 1) {
                    serial_write("shell: curl data truncated at 16777215 bytes\n");
                }
                continue;
            }
            if (!curl_form_ensure(form_len + 2)) {
                put_line("CURL: MEMOIRE INSUFFISANTE.");
                serial_write("shell: curl refused - out of memory exit=26\n");
                curl_cleanup();
                shell_set_errorlevel(26);
                return;
            }
            if (form_len > 0 && form_len < curl_form_cap - 1) curl_form_buf[form_len++] = '&';
            for (int k = 0; d[k] && form_len < curl_form_cap - 1; k++) curl_form_buf[form_len++] = d[k];
            continue;
        }
        if ((ci_equal(a, "-H") || ci_equal(a, "--header")) && i + 1 < argc) {
            if (!http_add_extra_header(argv[++i])) headers_ok = 0;
            continue;
        }
        if ((strcmp(a, "-b") == 0 || ci_equal(a, "--cookie")) && i + 1 < argc) {
            cookie_src = argv[++i]; continue;
        }
        /* Les options courtes restent sensibles a la casse : -c (jar) et -C
         * (reprise) sont deux options differentes chez curl. */
        if ((strcmp(a, "-c") == 0 || ci_equal(a, "--cookie-jar")) && i + 1 < argc) {
            cookie_out = argv[++i]; continue;
        }
        if ((strcmp(a, "-C") == 0 || ci_equal(a, "--continue-at")) && i + 1 < argc) {
            const char *v = argv[++i];
            if (v[0] == '-' && v[1] == '\0') resume_kind = 2;
            else { resume_kind = 1; resume_off = shell_ulong(v); }
            continue;
        }
        if (a[0] == '-' && a[1] != '\0') {
            put_line("USAGE: CURL [-s] [-o FICHIER] [-X VERBE] [-d DONNEES] [-T FICHIER] [-H EN-TETE] [-b COOKIE] [-c JAR] [-C -|N] [-m SEC] [-k] [-I] [-f] <URL>");
            serial_write("shell: curl refused - unknown option exit=2\n");
            curl_cleanup();
            shell_set_errorlevel(2);
            return;
        }
        if (nurls < CURL_MAX_STREAMS)
            urls[nurls] = a;
        nurls++;
    }
    if (nurls > CURL_MAX_STREAMS || nouts > CURL_MAX_STREAMS) {
        put_line("CURL: TROP D'URL OU DE SORTIES (8 MAX).");
        serial_write("shell: curl refused - too many urls exit=2\n");
        curl_cleanup();
        shell_set_errorlevel(2);
        return;
    }
    if (nurls > 0) url = urls[0];
    if (nouts > 0) out = outs[0];
    if (url == NULL || !headers_ok) {
        put_line("USAGE: CURL [-s] [-o FICHIER] [-X VERBE] [-d DONNEES] [-T FICHIER] [-H EN-TETE] [-b COOKIE] [-c JAR] [-C -|N] [-m SEC] [-k] [-I] [-f] <URL>");
        serial_write(headers_ok ? "shell: curl refused - usage exit=2\n"
                                : "shell: curl refused - bad header exit=2\n");
        curl_cleanup();
        shell_set_errorlevel(2);
        return;
    }
    {
        int sep = -1;
        for (int k = 0; url[k] != '\0'; k++)
            if (url[k] == ':' && url[k + 1] == '/' && url[k + 2] == '/') { sep = k; break; }
        if (sep < 0 || url[sep + 3] == '\0' || url[sep + 3] == '/') {
            put_line("CURL: URL INVALIDE.");
            serial_write("shell: curl url=");
            serial_write(url);
            serial_write(" http=0 bytes=0 ok=0 secure=0 exit=3\n");
            curl_cleanup();
            shell_set_errorlevel(3);
            return;
        }
        int http_scheme = (sep == 4 && strncmp(url, "http", 4) == 0);
        int https_scheme = (sep == 5 && strncmp(url, "https", 5) == 0);
        if (!http_scheme && !https_scheme) {
            put_line("CURL: PROTOCOLE NON SUPPORTE.");
            serial_write("shell: curl url=");
            serial_write(url);
            serial_write(" http=0 bytes=0 ok=0 secure=0 exit=1\n");
            curl_cleanup();
            shell_set_errorlevel(1);
            return;
        }
        {
            const char *penv = proxy_arg;
            if (penv == NULL || penv[0] == '\0') penv = env_get("HTTP_PROXY");
            if (penv == NULL || penv[0] == '\0') penv = env_get("ALL_PROXY");
            if (penv != NULL && penv[0] != '\0') {
                int pr = curl_parse_proxy(penv, proxy_host, (int)sizeof proxy_host, &proxy_port);
                if (pr == -2) {
                    put_line("CURL: PROXY HTTPS (CONNECT) NON SUPPORTE.");
                    serial_write("shell: curl refused - https proxy unsupported exit=1\n");
                    curl_cleanup();
                    shell_set_errorlevel(1);
                    return;
                }
                if (pr != 0) {
                    put_line("CURL: PROXY INVALIDE.");
                    serial_write("shell: curl refused - bad proxy exit=2\n");
                    curl_cleanup();
                    shell_set_errorlevel(2);
                    return;
                }
                /* Lot 18 : une URL https:// passe par le proxy HTTP en
                 * CONNECT (le nom d'hote reste verifie par BearSSL). */
                proxy_used = 1;
            }
        }
    }
    if (http2_asked && strncmp(url, "https://", 8) != 0) {
        put_line("CURL: HTTP/2 NON PRIS EN CHARGE SUR HTTP CLAIR (HTTP/1.1).");
        serial_write("shell: curl http2 unsupported - using HTTP/1.1\n");
    }
    if (method == NULL) method = head ? "HEAD" : (form_len > 0 ? "POST" : (upload_file != NULL ? "PUT" : "GET"));
    char dest[160];
    if (out != NULL) {
        if (curl_vfs_path(out, dest, sizeof dest) != 0) {
            put_line("CURL: FICHIER DE SORTIE INVALIDE.");
            serial_write("shell: curl refused - bad output path exit=23\n");
            curl_cleanup();
            shell_set_errorlevel(23);
            return;
        }
    } else {
        const char *def = "/tmp/curl.out";
        int k = 0; for (; def[k]; k++) dest[k] = def[k]; dest[k] = '\0';
    }
    int pair_mode = 0;
    char mpaths[CURL_MAX_STREAMS][512];
    char mdests[CURL_MAX_STREAMS][160];
    int mux_streams = 0;
    mpaths[0][0] = '\0';
    mdests[0][0] = '\0';
    if (nurls >= 2 && http2_asked) {
        int ok = (strncmp(url, "https://", 8) == 0);
        int p1 = 8; while (url[p1] && url[p1] != '/') p1++;
        for (int u = 1; u < nurls && ok; u++) {
            if (strncmp(urls[u], "https://", 8) != 0) { ok = 0; break; }
            int pu = 8; while (urls[u][pu] && urls[u][pu] != '/') pu++;
            if (pu != p1 || strncmp(url, urls[u], (size_t)p1) != 0) ok = 0;
        }
        if (ok) {
            /* Lot 21 : 2 a 8 flux sur une connexion, -L suivi par flux dans
             * tls.c (memes origine et connexion), corps et reponses etendus. */
            if (nouts < nurls) {
                put_line("CURL: UNE SORTIE -o PAR URL REQUISE POUR HTTP/2 MULTIPLEXE.");
                serial_write("shell: curl refused - multiplex needs two -o exit=2\n");
                curl_cleanup();
                shell_set_errorlevel(2);
                return;
            }
            for (int u = 1; u < nurls; u++) {
                int pu = 8; while (urls[u][pu] && urls[u][pu] != '/') pu++;
                const char *pp = urls[u] + pu;
                if (pp[0] != '/') { mpaths[u][0] = '/'; mpaths[u][1] = '\0'; }
                else {
                    int k = 0;
                    while (pp[k] && k < (int)sizeof mpaths[u] - 1) { mpaths[u][k] = pp[k]; k++; }
                    mpaths[u][k] = '\0';
                }
                if (curl_vfs_path(outs[u], mdests[u], sizeof mdests[u]) != 0) {
                    put_line("CURL: FICHIER DE SORTIE INVALIDE.");
                    serial_write("shell: curl refused - bad output path exit=23\n");
                    curl_cleanup();
                    shell_set_errorlevel(23);
                    return;
                }
            }
            mux_streams = nurls;
            pair_mode = 1;
        } else if (nurls > 2) {
            put_line("CURL: MULTIPLEX HTTP/2 : MEME HOTE ET MEME PORT REQUIS.");
            serial_write("shell: curl refused - multiplex needs same origin exit=2\n");
            curl_cleanup();
            shell_set_errorlevel(2);
            return;
        }
    } else if (nurls > 2) {
        put_line("CURL: PLUSIEURS URL REQUIERENT --HTTP2 EN HTTPS.");
        serial_write("shell: curl refused - multiple urls need http2 exit=2\n");
        curl_cleanup();
        shell_set_errorlevel(2);
        return;
    }
    char jar_dest[160];
    jar_dest[0] = '\0';
    if (cookie_out != NULL && curl_vfs_path(cookie_out, jar_dest, sizeof jar_dest) != 0) {
        put_line("CURL: JAR DE COOKIES INVALIDE.");
        serial_write("shell: curl refused - bad cookie jar exit=23\n");
        curl_cleanup();
        shell_set_errorlevel(23);
        return;
    }
    if (cookie_src != NULL) {
        int inline_cookie = 0;
        for (int k = 0; cookie_src[k] != '\0'; k++)
            if (cookie_src[k] == '=') { inline_cookie = 1; break; }
        if (inline_cookie) {
            http_set_cookie_override(cookie_src);
        } else {
            char jar_src[160];
            if (curl_vfs_path(cookie_src, jar_src, sizeof jar_src) == 0) {
                static char ck[512];
                if (curl_load_cookie_file(jar_src, ck, sizeof ck) > 0)
                    http_set_cookie_override(ck);
                else
                    serial_write("shell: curl cookie jar empty or missing\n");
            }
        }
    }
    if (resume_kind == 2) {
        if (upload_file != NULL) {
            put_line("CURL: -C - N'EST PAS SUPPORTE POUR -T.");
            serial_write("shell: curl refused - upload resume needs explicit offset exit=2\n");
            curl_cleanup();
            shell_set_errorlevel(2);
            return;
        }
        int fd = (int)vfs_open(dest);
        if (fd >= 0) {
            int64_t sz = vfs_size(fd);
            vfs_close(fd);
            resume_off = sz > 0 ? (uint64_t)sz : 0;
        }
        resume_kind = 1;
    }
    if (upload_file != NULL) {
        /* Lot 16 : -T envoie le fichier (PUT par defaut) ; avec -C N, seuls
         * les octets a partir de N partent, avec Content-Range. */
        {
            int pfd = vfs_open(upload_file);
            int64_t psz = pfd >= 0 ? vfs_size(pfd) : -1;
            if (pfd >= 0) vfs_close(pfd);
            int want = psz > 0 ? (int)(psz + 2) : 131072;
            if (want > CURL_BODY_MAX) want = CURL_BODY_MAX;
            if (want < 131072) want = 131072;
            if (!curl_form_ensure(want)) {
                put_line("CURL: MEMOIRE INSUFFISANTE.");
                serial_write("shell: curl refused - out of memory exit=26\n");
                curl_cleanup();
                shell_set_errorlevel(26);
                return;
            }
        }
        int un = shell_file_read(upload_file, curl_form_buf, curl_form_cap - 1);
        if (un < 0) {
            put_line("CURL: FICHIER A ENVOYER INTROUVABLE.");
            serial_write("shell: curl refused - upload file missing exit=26\n");
            curl_cleanup();
            shell_set_errorlevel(26);
            return;
        }
        if (resume_off > (uint64_t)un) {
            put_line("CURL: OFFSET DE REPRISE AU-DELA DU FICHIER.");
            serial_write("shell: curl refused - upload offset past end exit=26\n");
            curl_cleanup();
            shell_set_errorlevel(26);
            return;
        }
        if (resume_off > 0) {
            form_len = 0;
            for (int k = (int)resume_off; k < un; k++) curl_form_buf[form_len++] = curl_form_buf[k];
        } else {
            form_len = un;
        }
        curl_form_buf[form_len] = '\0';
        if (un >= curl_form_cap - 1)
            serial_write("shell: curl upload truncated at 16777215 bytes\n");
        if (!http_has_extra_header("Content-Type:"))
            http_add_extra_header("Content-Type: application/octet-stream");
        if (resume_off > 0) {
            char hdr[96]; int h = 0;
            const char *pre = "Content-Range: bytes ";
            for (int k = 0; pre[k] && h < 90; k++) hdr[h++] = pre[k];
            char rev[24]; int rp = 0; uint64_t v = resume_off;
            if (v == 0) rev[rp++] = '0';
            while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
            while (rp > 0 && h < 90) hdr[h++] = rev[--rp];
            if (h < 90) hdr[h++] = '-';
            rp = 0; v = un > 0 ? (uint64_t)(un - 1) : 0;
            if (v == 0) rev[rp++] = '0';
            while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
            while (rp > 0 && h < 90) hdr[h++] = rev[--rp];
            if (h < 90) hdr[h++] = '/';
            rp = 0; v = (uint64_t)un;
            if (v == 0) rev[rp++] = '0';
            while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
            while (rp > 0 && h < 90) hdr[h++] = rev[--rp];
            hdr[h] = '\0';
            if (!http_add_extra_header(hdr)) headers_ok = 0;
        }
        if (!headers_ok) {
            put_line("CURL: EN-TETE INVALIDE.");
            serial_write("shell: curl refused - bad upload header exit=2\n");
            curl_cleanup();
            shell_set_errorlevel(2);
            return;
        }
    }
    int sec = (strncmp(url, "https://", 8) == 0);
    if (!net_resolved()) {
        put_line("CURL: RESEAU NON PRET (PAS DE BAIL).");
        serial_write("shell: curl refused - network not ready exit=7\n");
        curl_cleanup();
        shell_set_errorlevel(7);
        return;
    }
    const char *fetchdest = dest[0] == '/' ? dest + 1 : dest;
    tls_set_insecure(sec && insecure);
    tls_set_http2(sec && http2_asked);
    tls_set_http2_follow(follow);
    if (proxy_used) net_set_proxy(proxy_host, proxy_port);
    else net_clear_proxy();
    int started;
    if (pair_mode) {
        const char *relpaths[CURL_MAX_STREAMS];
        const char *fetchdests[CURL_MAX_STREAMS];
        relpaths[0] = NULL;
        fetchdests[0] = fetchdest;
        for (int u = 1; u < mux_streams; u++) {
            relpaths[u] = mpaths[u];
            fetchdests[u] = mdests[u][0] == '/' ? mdests[u] + 1 : mdests[u];
        }
        started = net_start_request_h2_multi(method, url, fetchdest, curl_form_buf, form_len,
                                             resume_off, follow, relpaths, fetchdests,
                                             mux_streams);
    } else {
        started = net_start_request(method, sec, url, fetchdest, curl_form_buf, form_len, resume_off);
    }
    net_clear_proxy();
    if (!started) {
        put_line("CURL: REQUETE REFUSEE (RESEAU OCCUPE OU URL INVALIDE).");
        serial_write("shell: curl refused - busy or bad url exit=7\n");
        curl_cleanup();
        shell_set_errorlevel(7);
        return;
    }
    uint64_t budget = max_time > 0 ? (uint64_t)max_time * 100u : 4500u;
    uint64_t deadline = timer_ticks() + budget;
    while (net_fetch_busy() && timer_ticks() < deadline) {
        dns_visit();
        net_visit();
        __asm__ volatile("sti; hlt");
    }
    int timed_out = 0;
    if (net_fetch_busy()) {
        net_cancel_fetch();
        timed_out = 1;
    }
    struct wc_net_status st;
    net_status_info(&st);
    int hdr_count = http_extra_header_count();
    int h2_used = tls_http2_used();
    tls_set_http2(0);
    tls_set_http2_follow(0);
    curl_cleanup();

    /* Codes de sortie de curl : 0 ok, 2 usage, 3 URL, 6 DNS, 7 connexion,
     * 22 HTTP >= 400 avec -f, 23 ecriture, 28 delai, 35 TLS, 60 certificat. */
    int exit_code = 0;
    int http_ok_for_curl = 0;
    if (timed_out) exit_code = 28;
    else if (st.ok) { exit_code = 0; http_ok_for_curl = 1; }
    else if (st.stage == WC_NET_STAGE_DNS) exit_code = 6;
    else if (st.stage == WC_NET_STAGE_TCP) exit_code = 7;
    else if (st.stage == WC_NET_STAGE_TLS) exit_code = 35;
    else if (st.stage == WC_NET_STAGE_CERT) exit_code = 60;
    else if (st.stage == WC_NET_STAGE_HTTP) {
        if (st.http_code >= 400) {
            if (fail) exit_code = 22;
            else { exit_code = 0; http_ok_for_curl = 1; }
        } else {
            exit_code = 52;
        }
    } else {
        exit_code = 7;
    }
    if (exit_code == 0 && !head && st.bytes > 0 && !vfs_exists(dest))
        exit_code = 23;
    if (exit_code == 0 && pair_mode) {
        for (int u = 1; u < mux_streams; u++)
            if (!vfs_exists(mdests[u])) exit_code = 23;
    }
    int jar_count = http_cookie_count();
    if (jar_dest[0] != '\0' && curl_save_jar(jar_dest) != 0 && exit_code == 0)
        exit_code = 23;
    serial_write("shell: curl url=");
    serial_write(url);
    serial_write(" http=");
    serial_write_dec((uint64_t)st.http_code);
    serial_write(" bytes=");
    serial_write_dec(st.bytes);
    serial_write(st.ok ? " ok=1" : " ok=0");
    serial_write(st.secure ? " secure=1" : " secure=0");
    serial_write(" file=");
    serial_write(dest);
    serial_write(timed_out ? " timeout=1" : " timeout=0");
    serial_write(" method=");
    serial_write(method);
    serial_write(" resume=");
    serial_write_dec(resume_off);
    serial_write(" exit=");
    serial_write_dec((uint64_t)(exit_code < 0 ? -exit_code : exit_code));
    serial_write(" cookies=");
    serial_write_dec((uint64_t)jar_count);
    serial_write(" headers=");
    serial_write_dec((uint64_t)hdr_count);
    serial_write(insecure ? " insecure=1" : " insecure=0");
    if (max_time > 0) {
        serial_write(" max_time=");
        serial_write_dec((uint64_t)max_time);
    }
    if (upload_file != NULL) {
        serial_write(" upload=");
        serial_write(upload_file);
    }
    if (proxy_used) {
        serial_write(" proxy=");
        serial_write(proxy_host);
        serial_write(":");
        serial_write_dec((uint64_t)proxy_port);
    }
    if (pair_mode) {
        serial_write(" streams=");
        serial_write_dec((uint64_t)mux_streams);
    }
    serial_write(h2_used ? " http2=1" : " http2=0");
    serial_write("\n");
    tls_set_insecure(0);
    if (exit_code == 0 && http_ok_for_curl) {
        put_line("CURL: OK");
        if (!silent && !head) {
            static char body[1024];
            int n = shell_file_read(dest, body, sizeof body);
            if (n > 0) {
                int ln = 0;
                for (int i = 0; i <= n; i++) {
                    if (i == n || body[i] == '\n') {
                        int len = i - ln;
                        if (len > 0 && body[ln + len - 1] == '\r') len--;
                        char row[SHELL_COLS + 1];
                        int r = 0;
                        for (int k = 0; k < len && r < SHELL_COLS; k++) row[r++] = body[ln + k];
                        row[r] = '\0';
                        if (r > 0) put_line(row);
                        ln = i + 1;
                    }
                }
            }
        }
    } else {
        put_line("CURL: ECHEC.");
        if (st.detail[0] && exit_code != 22) put_line(st.detail);
    }
    shell_set_errorlevel(exit_code);
}

static void where_hit(const char *pat, const char *rel, int *found)
{
    char shown[220];
    int k = 0;
    shown[k++] = '/';
    for (int i = 0; rel[i] && k < 218; i++) shown[k++] = rel[i];
    shown[k] = '\0';
    put_line(shown);
    serial_write("shell: where name=");
    serial_write(pat);
    serial_write(" path=");
    serial_write(shown);
    serial_write(" found=1\n");
    (*found)++;
}

static void cmd_where(int argc, const char *const *argv)
{
    const char *pat = NULL, *root = NULL;
    int rec = 0;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/r") && i + 1 < argc) { rec = 1; root = argv[++i]; continue; }
        if (argv[i][0] == '/' && argv[i][1] != '\0') continue;
        if (pat == NULL) pat = argv[i];
    }
    if (pat == NULL) {
        put_line("USAGE: WHERE [/R DOSSIER] <MOTIF>");
        serial_write("shell: where refused - usage\n");
        shell_set_errorlevel(1);
        serial_write("shell: where exited with 1\n");
        return;
    }
    int found = 0;
    if (rec && root != NULL) {
        char rp[160];
        if (shell_path(root, rp, sizeof rp) != 0) {
            serial_write("shell: where refused - bad root\n");
            shell_set_errorlevel(1);
            serial_write("shell: where exited with 1\n");
            return;
        }
        char wpre[170]; int wp = 0;
        for (int k = 0; rp[k] && wp < 166; k++) wpre[wp++] = rp[k];
        if (wp > 0 && wpre[wp - 1] != '/') wpre[wp++] = '/';
        wpre[wp] = '\0';
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            if (vfs_isdir(de.name) == 1) continue;
            int hit = 1;
            for (int k = 0; k < wp; k++)
                if (de.name[k] != wpre[k]) { hit = 0; break; }
            if (!hit || de.name[wp] == '\0') continue;
            const char *base = shell_base(de.name);
            if (!for_wild_match(pat, base)) continue;
            char rel[220];
            int k = 0;
            for (; de.name[k] && k < 219; k++) rel[k] = de.name[k];
            rel[k] = '\0';
            where_hit(pat, rel, &found);
        }
    } else {
        char rel[192];
        int direct = 0;
        for (const char *q = pat; *q; q++)
            if (*q == '/' || *q == '\\' || *q == ':') direct = 1;
        if (direct) {
            if (shell_path(pat, rel, sizeof rel) == 0 && vfs_exists(rel) && !shell_is_dir(rel))
                where_hit(pat, rel, &found);
        } else {
            if (shell_path(pat, rel, sizeof rel) == 0 && vfs_exists(rel) && !shell_is_dir(rel))
                where_hit(pat, rel, &found);
            int hasdot = 0;
            for (const char *q = pat; *q; q++) if (*q == '.') hasdot = 1;
            if (!hasdot) {
                static const char *ext[] = { ".bat", ".cmd", ".exe" };
                for (int e = 0; e < 3 && found == 0; e++) {
                    char with[96]; int k = 0;
                    for (; pat[k] && k < 80; k++) with[k] = pat[k];
                    for (int j = 0; ext[e][j] && k < 94; j++) with[k++] = ext[e][j];
                    with[k] = '\0';
                    if (shell_path(with, rel, sizeof rel) == 0 && vfs_exists(rel) && !shell_is_dir(rel))
                        where_hit(pat, rel, &found);
                }
            }
            char bp[96]; int k = 0;
            const char *bpre = "bin/";
            for (int j = 0; bpre[j]; j++) bp[k++] = bpre[j];
            for (int j = 0; pat[j] && k < 94; j++) bp[k++] = pat[j];
            bp[k] = '\0';
            if (vfs_exists(bp) && !shell_is_dir(bp))
                where_hit(pat, bp, &found);
        }
    }
    serial_write("shell: where name=");
    serial_write(pat);
    serial_write(" total=");
    serial_write_dec((uint64_t)found);
    serial_write("\n");
    if (found == 0) {
        put_line("INFO: FICHIER INTROUVABLE.");
        shell_set_errorlevel(1);
        serial_write("shell: where exited with 1\n");
    } else {
        shell_set_errorlevel(0);
        serial_write("shell: where exited with 0\n");
    }
}

static void cmd_comp(int argc, const char *const *argv)
{
    if (argc < 3) {
        put_line("USAGE: COMP <FICHIER1> <FICHIER2>");
        serial_write("shell: comp refused - usage\n");
        shell_set_errorlevel(2);
        return;
    }
    char pa[160], pb[160];
    int ea = shell_path(argv[1], pa, sizeof pa);
    int eb = shell_path(argv[2], pb, sizeof pb);
    if (ea != 0 || eb != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: comp refused - bad path\n");
        shell_set_errorlevel(2);
        return;
    }
    static char ba[4096], bb[4096];
    int la = shell_file_read(pa, ba, sizeof ba);
    int lb = shell_file_read(pb, bb, sizeof bb);
    if (la < 0 || lb < 0) {
        put_line("COMP: FICHIER INTROUVABLE.");
        serial_write("shell: comp missing a=");
        serial_write(la < 0 ? "1" : "0");
        serial_write(" b=");
        serial_write(lb < 0 ? "1" : "0");
        serial_write("\n");
        shell_set_errorlevel(2);
        return;
    }
    int min = la < lb ? la : lb;
    int diff = -1;
    for (int i = 0; i < min; i++) {
        if (ba[i] != bb[i]) { diff = i; break; }
    }
    if (diff < 0 && la != lb) diff = min;
    if (diff < 0) {
        put_line("COMPARAISON OK - FICHIERS IDENTIQUES.");
        serial_write("shell: comp a=");
        serial_write(pa);
        serial_write(" b=");
        serial_write(pb);
        serial_write(" identical=1 bytes=");
        serial_write_dec((uint64_t)la);
        serial_write("\n");
        shell_set_errorlevel(0);
    } else {
        put_line("COMPARAISON: ECART TROUVE.");
        serial_write("shell: comp a=");
        serial_write(pa);
        serial_write(" b=");
        serial_write(pb);
        serial_write(" identical=0 offset=");
        serial_write_dec((uint64_t)(diff + 1));
        serial_write("\n");
        shell_set_errorlevel(1);
    }
}

static void cmd_fcb(int argc, const char *const *argv)
{
    const char *fa = NULL, *fb = NULL;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '/' && argv[i][1] != '\0' && argv[i][2] == '\0') continue;
        if (fa == NULL) fa = argv[i];
        else if (fb == NULL) fb = argv[i];
    }
    if (fa == NULL || fb == NULL) {
        put_line("USAGE: FC /B <FICHIER1> <FICHIER2>");
        serial_write("shell: fc /b refused - usage\n");
        shell_set_errorlevel(2);
        return;
    }
    char pa[160], pb[160];
    if (shell_path(fa, pa, sizeof pa) != 0 || shell_path(fb, pb, sizeof pb) != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: fc /b refused - bad path\n");
        shell_set_errorlevel(2);
        return;
    }
    int la = 0, lb = 0;
    int diffs = 0, first = -1, shown = 0;
    /* Lot 23 : comparaison en flux par blocs de 4 Kio, sans le plafond de
     * 4095 octets compares des anciens tampons statiques. */
    int fda = vfs_open(pa), fdb = vfs_open(pb);
    if (fda < 0 || fdb < 0) {
        if (fda >= 0) vfs_close(fda);
        if (fdb >= 0) vfs_close(fdb);
        put_line("FC: FICHIER INTROUVABLE.");
        serial_write("shell: fc /b missing a=");
        serial_write(fda < 0 ? "1" : "0");
        serial_write(" b=");
        serial_write(fdb < 0 ? "1" : "0");
        serial_write("\n");
        shell_set_errorlevel(2);
        return;
    }
    /* Lot 24 : blocs de 64 Kio (16 fois moins d'appels de lecture). */
    static unsigned char ca[65536], cb[65536];
    uint64_t off = 0;
    la = 0; lb = 0;
    for (;;) {
        int ra = (int)vfs_read(fda, ca, sizeof ca);
        int rb = (int)vfs_read(fdb, cb, sizeof cb);
        if (ra < 0) ra = 0;
        if (rb < 0) rb = 0;
        if (ra == 0 && rb == 0) break;
        la += ra; lb += rb;
        int m = ra < rb ? ra : rb;
        int hi = ra > rb ? ra : rb;
        for (int i = 0; i < hi; i++) {
            int ea = i >= ra, eb = i >= rb;
            if (!ea && !eb && ca[i] == cb[i]) continue;
            diffs++;
            if (first < 0) first = (int)off + i;
            if (shown < 8) {
                char row[SHELL_COLS + 1]; int r = 0;
                const char *pre = "ECART A L'OCTET ";
                for (int k = 0; pre[k] && r < 30; k++) row[r++] = pre[k];
                dir_put_dec(row, &r, (unsigned long)(off + i + 1), SHELL_COLS);
                const char *mid = " : ";
                for (int k = 0; mid[k] && r < SHELL_COLS - 6; k++) row[r++] = mid[k];
                const char *hx = "0123456789ABCDEF";
                unsigned char ua = ea ? 0 : ca[i], ub = eb ? 0 : cb[i];
                row[r++] = hx[ua >> 4]; row[r++] = hx[ua & 15];
                row[r++] = ' ';
                row[r++] = hx[ub >> 4]; row[r++] = hx[ub & 15];
                row[r] = '\0';
                put_line(row);
                shown++;
            }
        }
        (void)m;
        off += (uint64_t)hi;
    }
    vfs_close(fda);
    vfs_close(fdb);
    if (diffs == 0 && la != lb) { diffs = 1; first = la < lb ? la : lb; }
    if (diffs == 0) {
        put_line("FC /B: FICHIERS IDENTIQUES.");
        serial_write("shell: fc /b a=");
        serial_write(pa);
        serial_write(" b=");
        serial_write(pb);
        serial_write(" identical=1 bytes=");
        serial_write_dec((uint64_t)la);
        serial_write("\n");
        shell_set_errorlevel(0);
    } else {
        put_line("FC /B: ECARTS TROUVES.");
        serial_write("shell: fc /b a=");
        serial_write(pa);
        serial_write(" b=");
        serial_write(pb);
        serial_write(" identical=0 diffs=");
        serial_write_dec((uint64_t)diffs);
        serial_write(" first=");
        serial_write_dec((uint64_t)(first + 1));
        serial_write("\n");
        shell_set_errorlevel(1);
    }
}

static void cmd_systeminfo(void)
{
    char row[SHELL_COLS + 1];
    put_line("WindClone system information");
    put_line("----------------------------");
    int n;
    n = tl_add(row, 0, "Hote: WINDCLONE-PC", (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Version: ", (int)sizeof row);
    tl_add(row, n, wc_version(), (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Architecture: x86_64", (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Processeurs: 1", (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Memoire totale (Ko): ", (int)sizeof row);
    n = tl_dec(row, n, (unsigned long)(pmm_total_bytes() / 1024), (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Memoire libre (Ko): ", (int)sizeof row);
    n = tl_dec(row, n, (unsigned long)(pmm_free_bytes() / 1024), (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Processus actifs: ", (int)sizeof row);
    n = tl_dec(row, n, (unsigned long)proc_live_count(), (int)sizeof row); put_line(row);
    n = tl_add(row, 0, "Disque: ", (int)sizeof row);
    tl_add(row, n, disk_present() ? "present" : "absent", (int)sizeof row); put_line(row);
    int netup = net_lease_valid();
    if (netup) {
        char ip[16];
        net_ip_str(net_lease_ip(), ip);
        n = tl_add(row, 0, "Reseau: bail DHCP ", (int)sizeof row);
        tl_add(row, n, ip, (int)sizeof row); put_line(row);
    } else {
        n = tl_add(row, 0, "Reseau: non configure", (int)sizeof row); put_line(row);
    }
    n = tl_add(row, 0, "Duree de fonctionnement (s): ", (int)sizeof row);
    tl_dec(row, n, (unsigned long)(timer_ticks() / 100u), (int)sizeof row); put_line(row);
    serial_write("shell: systeminfo version=");
    serial_write(wc_version());
    serial_write(" procs=");
    serial_write_dec((uint64_t)proc_live_count());
    serial_write(" mem_free_kb=");
    serial_write_dec(pmm_free_bytes() / 1024);
    serial_write(" disk=");
    serial_write_dec(disk_present() ? 1 : 0);
    serial_write(" net=");
    serial_write_dec((uint64_t)netup);
    serial_write("\n");
    shell_set_errorlevel(0);
}

static void cmd_timeout(int argc, const char *const *argv)
{
    int secs = -1;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/t") && i + 1 < argc) {
            secs = (int)shell_ulong(argv[++i]);
            continue;
        }
        if (ci_equal(argv[i], "/nobreak")) continue;
        if (argv[i][0] >= '0' && argv[i][0] <= '9')
            secs = (int)shell_ulong(argv[i]);
    }
    if (secs < 0) {
        put_line("USAGE: TIMEOUT /T <SECONDES> [/NOBREAK]");
        serial_write("shell: timeout refused - usage\n");
        shell_set_errorlevel(1);
        return;
    }
    if (secs > 60) secs = 60;
    put_line("ATTENTE...");
    uint64_t end = timer_ticks() + (uint64_t)secs * 100u;
    while (timer_ticks() < end)
        __asm__ volatile("sti; hlt");
    serial_write("shell: timeout seconds=");
    serial_write_dec((uint64_t)secs);
    serial_write("\n");
    shell_set_errorlevel(0);
}

/* ASSOC et FTYPE : tables persistantes /assoc.hive et /ftype.hive. Depuis le
 * lot 14 les entrees sont allouees dynamiquement (kmalloc) : aucun plafond de
 * 32 entrees. FTYPE valide que le premier mot de la commande cible existe dans
 * /bin ou dans le VFS, et ASSOC exige une extension commencant par '.'. */
struct kv_entry {
    char *key;
    char *val;
};
struct kv_store {
    const char *hive;
    int loaded;
    int count;
    int cap;
    struct kv_entry *items;
};
static struct kv_store assoc_store = { "/assoc.hive", 0, 0, 0, NULL };
static struct kv_store ftype_store = { "/ftype.hive", 0, 0, 0, NULL };

static char *kv_dup(const char *s, int len)
{
    char *p = (char *)kmalloc((size_t)len + 1);
    if (p == NULL) return NULL;
    for (int i = 0; i < len; i++) p[i] = s[i];
    p[len] = '\0';
    return p;
}

static int kv_lookup(struct kv_store *s, const char *key)
{
    for (int i = 0; i < s->count; i++)
        if (ci_equal(s->items[i].key, key)) return i;
    return -1;
}

static int kv_grow(struct kv_store *s)
{
    if (s->count < s->cap) return 1;
    int ncap = s->cap < 8 ? 8 : s->cap * 2;
    struct kv_entry *ni = (struct kv_entry *)kmalloc((size_t)ncap * sizeof *ni);
    if (ni == NULL) return 0;
    for (int i = 0; i < s->count; i++) {
        ni[i].key = s->items[i].key;
        ni[i].val = s->items[i].val;
    }
    if (s->items != NULL) kfree(s->items);
    s->items = ni;
    s->cap = ncap;
    return 1;
}

static void kv_load(struct kv_store *s)
{
    if (s->loaded) return;
    s->loaded = 1;
    int fd = (int)vfs_open(s->hive);
    if (fd < 0) return;
    int64_t sz = vfs_size(fd);
    if (sz <= 0) { vfs_close(fd); return; }
    int cap = (int)sz + 1;
    char *buf = (char *)kmalloc((size_t)cap);
    if (buf == NULL) { vfs_close(fd); return; }
    int n = 0;
    while (n < cap - 1) {
        int64_t r = vfs_read(fd, buf + n, (uint64_t)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close(fd);
    buf[n] = '\0';
    int pos = 0;
    while (pos < n) {
        int st = pos;
        while (pos < n && buf[pos] != '\n') pos++;
        int en = pos;
        if (pos < n && buf[pos] == '\n') pos++;
        if (en > st && buf[en - 1] == '\r') en--;
        int eq = -1;
        for (int i = st; i < en; i++) if (buf[i] == '=') { eq = i; break; }
        if (eq <= st || eq >= en - 1) continue;
        if (!kv_grow(s)) break;
        char *k = kv_dup(buf + st, eq - st);
        char *v = kv_dup(buf + eq + 1, en - eq - 1);
        if (k == NULL || v == NULL) {
            if (k != NULL) kfree(k);
            if (v != NULL) kfree(v);
            break;
        }
        s->items[s->count].key = k;
        s->items[s->count].val = v;
        s->count++;
    }
    kfree(buf);
}

static void kv_save(struct kv_store *s)
{
    int fd = (int)vfs_open_flags(s->hive, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    for (int i = 0; i < s->count; i++) {
        int kl = 0, vl = 0;
        while (s->items[i].key[kl] != '\0') kl++;
        while (s->items[i].val[vl] != '\0') vl++;
        vfs_write(fd, s->items[i].key, (uint64_t)kl);
        vfs_write(fd, "=", 1);
        vfs_write(fd, s->items[i].val, (uint64_t)vl);
        vfs_write(fd, "\n", 1);
    }
    vfs_close(fd);
    disk_save();
}

static int kv_ftype_target_ok(const char *val)
{
    const char *p = val;
    while (*p == ' ' || *p == '\t' || *p == '"') p++;
    char tok[128]; int n = 0;
    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '"' && n < 127)
        tok[n++] = *p++;
    tok[n] = '\0';
    if (n == 0 || tok[0] == '%') return 0;
    int has_sep = 0, has_dot = 0;
    for (int i = 0; i < n; i++) {
        if (tok[i] == '/' || tok[i] == '\\' || tok[i] == ':') has_sep = 1;
        if (tok[i] == '.') has_dot = 1;
    }
    char path[192];
    if (has_sep) {
        if (shell_path(tok, path, sizeof path) != 0) return 0;
        return vfs_exists(path) && !shell_is_dir(path);
    }
    const char *pre = "/bin/";
    int k = 0;
    for (int i = 0; pre[i] != '\0'; i++) path[k++] = pre[i];
    for (int i = 0; i < n && k < 190; i++) path[k++] = tok[i];
    path[k] = '\0';
    if (vfs_exists(path) && !shell_is_dir(path)) return 1;
    if (!has_dot) {
        static const char *exts[] = { ".exe", ".bat", ".cmd" };
        for (int e = 0; e < 3; e++) {
            k = 0;
            for (int i = 0; pre[i] != '\0'; i++) path[k++] = pre[i];
            for (int i = 0; i < n && k < 180; i++) path[k++] = tok[i];
            for (int i = 0; exts[e][i] != '\0' && k < 190; i++) path[k++] = exts[e][i];
            path[k] = '\0';
            if (vfs_exists(path) && !shell_is_dir(path)) return 1;
        }
    }
    return 0;
}

static int do_kv(const char *work, const char *who, const char *kw,
                 struct kv_store *s)
{
    if (!is_word(work, kw)) return 0;
    int is_ftype = (kw[0] == 'f' || kw[0] == 'F');
    int kwlen = 0; while (kw[kwlen]) kwlen++;
    const char *arg = work + kwlen;
    while (*arg == ' ' || *arg == '\t') arg++;
    char line[512]; int ln = 0;
    while (*arg && ln < 510) line[ln++] = *arg++;
    while (ln > 0 && (line[ln - 1] == ' ' || line[ln - 1] == '\t')) ln--;
    line[ln] = '\0';
    kv_load(s);
    if (ln == 0) {
        put_line(kw[0] == 'a' || kw[0] == 'A' ? "ASSOCIATIONS DE FICHIERS :" : "TYPES DE FICHIERS :");
        for (int i = 0; i < s->count; i++) {
            char row[512]; int n = 0;
            for (int k = 0; s->items[i].key[k] && n < 250; k++) row[n++] = s->items[i].key[k];
            row[n++] = '=';
            for (int k = 0; s->items[i].val[k] && n < 510; k++) row[n++] = s->items[i].val[k];
            row[n] = '\0';
            put_line(row);
            serial_write("shell: ");
            serial_write(who);
            serial_write(" ");
            serial_write(kw);
            serial_write(" list key=");
            serial_write(s->items[i].key);
            serial_write(" value=");
            serial_write(s->items[i].val);
            serial_write("\n");
        }
        serial_write("shell: ");
        serial_write(who);
        serial_write(" ");
        serial_write(kw);
        serial_write(" list count=");
        serial_write_dec((uint64_t)s->count);
        serial_write("\n");
        shell_set_errorlevel(0);
        return 1;
    }
    int eq = -1;
    for (int i = 0; i < ln; i++) if (line[i] == '=') { eq = i; break; }
    if (eq < 0) {
        int idx = kv_lookup(s, line);
        serial_write("shell: ");
        serial_write(who);
        serial_write(" ");
        serial_write(kw);
        serial_write(" query key=");
        serial_write(line);
        if (idx >= 0) {
            put_line(s->items[idx].val);
            serial_write(" value=");
            serial_write(s->items[idx].val);
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("INFO: ASSOCIATION INTROUVABLE.");
            serial_write(" missing\n");
            shell_set_errorlevel(1);
        }
        return 1;
    }
    char key[256], val[512];
    int k = eq;
    while (k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\t')) k--;
    int kn = 0;
    for (int i = 0; i < k && kn < 255; i++) key[kn++] = line[i];
    key[kn] = '\0';
    int p = eq + 1;
    while (p < ln && (line[p] == ' ' || line[p] == '\t')) p++;
    int vn = 0;
    while (p < ln && line[p] != '\0' && vn < 511) {
        if (line[p] == '"' && (p == eq + 1 || line[p - 1] == ' ')) { p++; continue; }
        val[vn++] = line[p++];
    }
    while (vn > 0 && (val[vn - 1] == ' ' || val[vn - 1] == '"')) vn--;
    val[vn] = '\0';
    if (kn == 0) {
        shell_set_errorlevel(1);
        return 1;
    }
    int idx = kv_lookup(s, key);
    if (vn == 0) {
        if (idx >= 0) {
            kfree(s->items[idx].key);
            kfree(s->items[idx].val);
            for (int i = idx; i + 1 < s->count; i++)
                s->items[i] = s->items[i + 1];
            s->count--;
            put_line("SUPPRIME.");
        } else {
            put_line("INTROUVABLE.");
        }
        kv_save(s);
        serial_write("shell: ");
        serial_write(who);
        serial_write(" ");
        serial_write(kw);
        serial_write(" delete key=");
        serial_write(key);
        serial_write("\n");
        shell_set_errorlevel(0);
        return 1;
    }
    if (is_ftype) {
        if (key[0] == '.' || key[0] == '\0') {
            put_line("FTYPE: NOM DE TYPE INVALIDE.");
            serial_write("shell: ");
            serial_write(who);
            serial_write(" ftype refused - bad type name\n");
            shell_set_errorlevel(1);
            return 1;
        }
        if (!kv_ftype_target_ok(val)) {
            put_line("FTYPE: COMMANDE CIBLE INTROUVABLE.");
            serial_write("shell: ");
            serial_write(who);
            serial_write(" ftype refused - target not found\n");
            shell_set_errorlevel(1);
            return 1;
        }
    } else {
        if (key[0] != '.' || key[1] == '\0') {
            put_line("ASSOC: EXTENSION INVALIDE (FORMAT .EXT).");
            serial_write("shell: ");
            serial_write(who);
            serial_write(" assoc refused - bad extension\n");
            shell_set_errorlevel(1);
            return 1;
        }
        for (int i = 0; key[i] != '\0'; i++) {
            if (key[i] == ' ' || key[i] == '\t' || key[i] == '/' ||
                key[i] == '\\' || key[i] == '=') {
                put_line("ASSOC: EXTENSION INVALIDE (FORMAT .EXT).");
                serial_write("shell: ");
                serial_write(who);
                serial_write(" assoc refused - bad extension\n");
                shell_set_errorlevel(1);
                return 1;
            }
        }
    }
    if (idx < 0) {
        if (!kv_grow(s)) {
            put_line("MEMOIRE INSUFFISANTE.");
            serial_write("shell: ");
            serial_write(who);
            serial_write(" ");
            serial_write(kw);
            serial_write(" refused - out of memory\n");
            shell_set_errorlevel(1);
            return 1;
        }
        idx = s->count;
        char *kp = kv_dup(key, kn);
        char *vp = kv_dup(val, vn);
        if (kp == NULL || vp == NULL) {
            if (kp != NULL) kfree(kp);
            if (vp != NULL) kfree(vp);
            put_line("MEMOIRE INSUFFISANTE.");
            serial_write("shell: ");
            serial_write(who);
            serial_write(" ");
            serial_write(kw);
            serial_write(" refused - out of memory\n");
            shell_set_errorlevel(1);
            return 1;
        }
        s->items[idx].key = kp;
        s->items[idx].val = vp;
        s->count++;
    } else {
        char *vp = kv_dup(val, vn);
        if (vp == NULL) {
            put_line("MEMOIRE INSUFFISANTE.");
            shell_set_errorlevel(1);
            return 1;
        }
        kfree(s->items[idx].val);
        s->items[idx].val = vp;
    }
    kv_save(s);
    put_line("OK.");
    serial_write("shell: ");
    serial_write(who);
    serial_write(" ");
    serial_write(kw);
    serial_write(" set key=");
    serial_write(key);
    serial_write(" value=");
    serial_write(val);
    serial_write("\n");
    shell_set_errorlevel(0);
    return 1;
}

static int do_assoc(const char *work, const char *who)
{
    return do_kv(work, who, "assoc", &assoc_store);
}

static int do_ftype(const char *work, const char *who)
{
    return do_kv(work, who, "ftype", &ftype_store);
}

static int tl_add(char *row, int n, const char *s, int cap)
{
    for (; *s != '\0' && n < cap - 1; s++)
        row[n++] = *s;
    row[n] = '\0';
    return n;
}

static int tl_dec(char *row, int n, unsigned long v, int cap)
{
    char tmp[24];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v != 0 && t < 24) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0 && n < cap - 1)
        row[n++] = tmp[--t];
    row[n] = '\0';
    return n;
}

static const char *tl_state(int state)
{
    if (state == PROC_KERNEL)  return "noyau";
    if (state == PROC_RUNNING) return "actif";
    if (state == PROC_READY)   return "pret";
    if (state == PROC_BLOCKED) return "bloque";
    if (state == PROC_EXITED)  return "termine";
    return "libre";
}

/* TASKLIST reads the scheduler's own table (proc_list), not the shell's little
 * launch history: it therefore shows the shell, every live child, and any
 * grandchild a program spawned or adopted. Each row is also echoed on the
 * serial line with a `tasklist:` prefix so a headless test can match the pid,
 * parent and state against the kernel's own numbers. */
static void cmd_tasklist(void)
{
    struct proc_info list[PROC_MAX];
    int count = proc_list(list, PROC_MAX);
    char row[SHELL_COLS + 1];

    put_line("NOM                  PID PPID ETAT    MEM  CPU");
    put_line("------------------------------------------------");
    for (int i = 0; i < count; i++) {
        const char *nm = list[i].name;
        if (strcmp(nm, "shell") == 0)
            nm = "windclone-shell";
        int n = 0;
        for (int k = 0; nm[k] != '\0' && k < 20; k++)
            row[n++] = nm[k];
        while (n < 21)
            row[n++] = ' ';
        row[n] = '\0';
        n = tl_dec(row, n, (unsigned long)list[i].pid, (int)sizeof row);
        n = tl_add(row, n, " ", (int)sizeof row);
        n = tl_dec(row, n, (unsigned long)list[i].parent, (int)sizeof row);
        n = tl_add(row, n, " ", (int)sizeof row);
        n = tl_add(row, n, tl_state(list[i].state), (int)sizeof row);
        n = tl_add(row, n, " ", (int)sizeof row);
        n = tl_dec(row, n, (unsigned long)(list[i].mem_bytes / 1024),
                   (int)sizeof row);
        n = tl_add(row, n, "K ", (int)sizeof row);
        n = tl_dec(row, n, (unsigned long)list[i].cpu_ticks,
                   (int)sizeof row);
        n = tl_add(row, n, "t", (int)sizeof row);
        put_line(row);
        serial_write("tasklist: ");
        serial_write(row);
        serial_write("\n");
    }
    serial_write("shell: tasklist ");
    serial_write_dec((uint64_t)count);
    serial_write(" processes\n");
    shell_set_errorlevel(0);
}

static unsigned long shell_ulong(const char *s)
{
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (unsigned long)(*s++ - '0');
    return v;
}

static void cmd_taskkill(int argc, const char *const *argv)
{
    int pid = -1;
    const char *im = NULL;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "/pid") && i + 1 < argc)
            pid = (int)shell_ulong(argv[++i]);
        else if (ci_equal(argv[i], "/im") && i + 1 < argc)
            im = argv[++i];
        else if (ci_equal(argv[i], "/f") || ci_equal(argv[i], "/t")) { }
        else if (argv[i][0] >= '0' && argv[i][0] <= '9')
            pid = (int)shell_ulong(argv[i]);
    }
    if (im != NULL) {
        const char *want = im;
        for (const char *q = im; *q; q++) if (*q == '/' || *q == '\\') want = q + 1;
        int killed = 0;
        struct proc_info pi[PROC_MAX];
        int n = proc_list(pi, PROC_MAX);
        for (int i = 0; i < n; i++) {
            if (ci_equal(pi[i].name, want) && pi[i].pid != proc_shell_pid()) {
                if (proc_kill_kernel(pi[i].pid, "shell") == 0) killed++;
            }
        }
        if (killed > 0) {
            put_line("TASKKILL: PROCESSUS TERMINE.");
            serial_write("shell: taskkill /im ");
            serial_write(im);
            serial_write(" killed=");
            serial_write_dec((uint64_t)killed);
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("TASKKILL: AUCUN PROCESSUS A CE NOM.");
            serial_write("shell: taskkill /im ");
            serial_write(im);
            serial_write(" killed=0\n");
            shell_set_errorlevel(1);
        }
        return;
    }
    if (pid <= 0) {
        put_line("USAGE: TASKKILL /PID <NUMERO> | /IM <NOM>");
        shell_set_errorlevel(1);
        return;
    }
    if (pid == proc_shell_pid()) {
        put_line("TASKKILL: LE SHELL NE PEUT PAS SE TUER.");
        serial_write("shell: taskkill refused - the shell owns pid 1\n");
        shell_set_errorlevel(1);
        return;
    }
    if (!proc_pid_live(pid)) {
        put_line("TASKKILL: AUCUN PROCESSUS A CE PID.");
        serial_write("shell: taskkill refused - no such process\n");
        shell_set_errorlevel(1);
        return;
    }
    /* The shell is kernel code on the idle loop, so it has no syscall frame;
     * proc_kill() would refuse. The kernel-side killer the Task Manager already
     * uses retires the victim in place with the same cleanup as kill(SIGKILL),
     * records -9 in the exit log for the program's window, and names the caller
     * in its log line. That is what makes TASKKILL work from the prompt. */
    int r = proc_kill_kernel(pid, "shell");
    if (r == 0) {
        put_line("TASKKILL: PROCESSUS TERMINE.");
        serial_write("shell: taskkill killed pid ");
        serial_write_dec((uint64_t)pid);
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    put_line("TASKKILL: REFUSE.");
    serial_write("shell: taskkill refused - rc ");
    serial_write_signed((int64_t)r);
    serial_write("\n");
    shell_set_errorlevel(1);
}

/* Parse a signed decimal priority for RENICE. */
static int shell_parse_int(const char *s, int *out)
{
    int sign = 1, v = 0, any = 0;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        any = 1;
        s++;
    }
    if (!any || *s != '\0')
        return -1;
    *out = sign * v;
    return 0;
}

static void cmd_renice(int argc, const char *const *argv)
{
    if (argc < 3) {
        put_line("USAGE: RENICE <PID> <PRIORITE -5..7>");
        return;
    }
    unsigned long pid = shell_ulong(argv[1]);
    int prio = 0;
    if (pid == 0 || shell_parse_int(argv[2], &prio) != 0 ||
        prio < PROC_PRIO_MIN || prio > PROC_PRIO_MAX) {
        put_line("RENICE: PID OU PRIORITE INVALIDE (-5..7).");
        shell_set_errorlevel(1);
        return;
    }
    int r = proc_set_priority((int)pid, prio);
    if (r == 0) {
        char msg[SHELL_COLS + 1];
        int n = 0;
        n = tl_add(msg, n, "RENICE: PID ", (int)sizeof msg);
        n = tl_dec(msg, n, pid, (int)sizeof msg);
        n = tl_add(msg, n, " PRIORITE ", (int)sizeof msg);
        if (prio < 0) { n = tl_add(msg, n, "-", (int)sizeof msg); n = tl_dec(msg, n, (unsigned long)(-prio), (int)sizeof msg); }
        else n = tl_dec(msg, n, (unsigned long)prio, (int)sizeof msg);
        put_line(msg);
        serial_write("shell: renice pid ");
        serial_write_dec(pid);
        serial_write(" priority ");
        serial_write_signed((int64_t)prio);
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    put_line("RENICE: PROCESSUS INTROUVABLE OU PRIORITE REFUSEE.");
    serial_write("shell: renice refused - rc ");
    serial_write_signed((int64_t)r);
    serial_write("\n");
    shell_set_errorlevel(1);
}

/* LAUNCHPRIO <PRIORITE -5..7> <PROGRAMME> [ARGS]: launch a program with an
 * explicit initial scheduling priority, for the schedprio scenario and for
 * anyone who needs a low-priority background task without a renice race. */
static void cmd_launchprio(int argc, const char *const *argv)
{
    if (argc < 3) {
        put_line("USAGE: LAUNCHPRIO <PRIORITE -5..7> <PROGRAMME> [ARGS]");
        shell_set_errorlevel(1);
        return;
    }
    int prio = 0;
    if (shell_parse_int(argv[1], &prio) != 0 ||
        prio < PROC_PRIO_MIN || prio > PROC_PRIO_MAX) {
        put_line("LAUNCHPRIO: PRIORITE INVALIDE (-5..7).");
        shell_set_errorlevel(1);
        return;
    }
    launch_priority = prio;
    int r = launch(argc - 2, argv + 2, "running", "from the prompt");
    launch_priority = PROC_PRIO_DEFAULT;
    if (r == 0) {
        serial_write("shell: launchprio priority ");
        serial_write_signed((int64_t)prio);
        serial_write("\n");
    }
}

/* KSTACK shows the per-task kernel stacks: base, top, high-water peak and
 * whether the bottom canary still holds. One line per task on the serial port
 * makes the separation and the no-overflow claim testable. */
/* Open and close `n` program windows through the same code the desktop uses
 * (proc_spawn_async + shell_program_open + wm_open_program + close_window),
 * plus a transient 76 KiB surface allocation per cycle. The start and done
 * rows carry the heap and frame counters so the caller can prove the memory
 * came back instead of reading a pass that only checks the loop ended. */
static void cmd_memload(int argc, const char *const *argv)
{
    int n = 30;
    if (argc > 1) {
        int v = 0;
        const char *s = argv[1];
        while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); if (v > 500) break; s++; }
        if (v > 0) n = v;
    }
    if (n > 200) n = 200;

    struct heap_stats h0, h1;
    heap_get_stats(&h0);
    uint64_t f0 = pmm_free_frames();
    serial_write("memload: start cycles=");
    serial_write_dec((uint64_t)n);
    serial_write(" heap_mapped=");
    serial_write_dec(h0.mapped);
    serial_write(" heap_live=");
    serial_write_dec(h0.live_bytes);
    serial_write(" free_frames=");
    serial_write_dec(f0);
    serial_write("\n");

    int ok = 0, failed = 0;
    for (int i = 0; i < n; i++) {
        uint32_t *surf = gfx_alloc_surface(160, 120);
        if (surf != NULL) {
            surf[0] = 0x112233;
            surf[160 * 120 - 1] = 0x445566;
            kfree(surf);
        } else {
            failed++;
        }

        static const char *one[1] = { "hello" };
        int pid = 0;
        if (proc_spawn_async("/bin/hello", 1, one, &pid) == 0) {
            int slot = shell_program_open("hello", pid);
            if (slot >= 0)
                wm_open_program(slot, pid);
            int guard = 0;
            while (proc_pid_live(pid) && guard++ < 4000)
                proc_sched_visit();
            shell_program_pump();
            desktop_close_program_window(pid);
            guard = 0;
            while (proc_pid_live(pid) && guard++ < 200)
                proc_sched_visit();
            ok++;
        } else {
            failed++;
        }
        if ((i + 1) % 10 == 0) {
            serial_write("memload: progress ");
            serial_write_dec((uint64_t)(i + 1));
            serial_write("/");
            serial_write_dec((uint64_t)n);
            serial_write("\n");
        }
    }
    proc_sched_visit();
    shell_program_pump();
    heap_get_stats(&h1);
    uint64_t f1 = pmm_free_frames();
    serial_write("memload: done cycles=");
    serial_write_dec((uint64_t)n);
    serial_write(" ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" failed=");
    serial_write_dec((uint64_t)failed);
    serial_write(" heap_mapped=");
    serial_write_dec(h1.mapped);
    serial_write(" heap_live=");
    serial_write_dec(h1.live_bytes);
    serial_write(" free_frames=");
    serial_write_dec(f1);
    serial_write(" procs=");
    serial_write_dec((uint64_t)proc_live_count());
    serial_write("\n");
    put_line("MEMLOAD: done");
}

/* MEMPRESSURE [n]: try to open n program windows (default 60) and keep them
 * open until all attempts are done. The pool limits (6 shell program slots,
 * 6 desktop program windows, 16 process slots) refuse the excess cleanly with
 * a counted refusal instead of corrupting memory or the window table. Then
 * every opened window is closed and the heap/PMM/process counters are compared
 * with the starting values. */
static void cmd_mempressure(int argc, const char *const *argv)
{
    int n = 60;
    if (argc > 1) {
        int v = (int)shell_ulong(argv[1]);
        if (v > 0) n = v;
    }
    if (n > 200) n = 200;

    struct heap_stats h0, h1;
    heap_get_stats(&h0);
    uint64_t f0 = pmm_free_frames();
    int p0 = proc_live_count();
    serial_write("mempressure: start attempts ");
    serial_write_dec((uint64_t)n);
    serial_write(" free_frames ");
    serial_write_dec(f0);
    serial_write(" heap_live ");
    serial_write_dec(h0.live_bytes);
    serial_write(" procs ");
    serial_write_dec((uint64_t)p0);
    serial_write("\n");

    int opened = 0, refused = 0, closed = 0;
    int opened_pids[SHELL_PROG_MAX];
    for (int i = 0; i < SHELL_PROG_MAX; i++) opened_pids[i] = 0;
    for (int i = 0; i < n; i++) {
        static const char *one[1] = { "hello" };
        int pid = 0;
        if (proc_spawn_async("/bin/hello", 1, one, &pid) != 0) {
            refused++;
            continue;
        }
        int slot = shell_program_open("hello", pid);
        if (slot >= 0) {
            wm_open_program(slot, pid);
            if (opened < SHELL_PROG_MAX) opened_pids[opened] = pid;
            opened++;
        } else {
            refused++;
        }
        int guard = 0;
        while (proc_pid_live(pid) && guard++ < 4000)
            proc_sched_visit();
        shell_program_pump();
    }
    proc_sched_visit();
    shell_program_pump();

    serial_write("mempressure: opened ");
    serial_write_dec((uint64_t)opened);
    serial_write(" refused ");
    serial_write_dec((uint64_t)refused);
    serial_write("\n");

    for (int i = 0; i < opened && i < SHELL_PROG_MAX; i++) {
        if (desktop_close_program_window(opened_pids[i]) == 0)
            closed++;
    }
    /* Drain any finished slot left behind by a refused open. */
    for (int i = 0; i < SHELL_PROG_MAX; i++) {
        const char *nm = shell_program_name(i);
        if (nm != NULL && nm[0] != '\0' && !shell_program_live(i))
            shell_program_close(i);
    }
    shell_program_pump();
    proc_sched_visit();
    heap_get_stats(&h1);
    uint64_t f1 = pmm_free_frames();
    int p1 = proc_live_count();
    serial_write("mempressure: closed ");
    serial_write_dec((uint64_t)closed);
    serial_write("\n");
    serial_write("mempressure: done attempts ");
    serial_write_dec((uint64_t)n);
    serial_write(" opened ");
    serial_write_dec((uint64_t)opened);
    serial_write(" refused ");
    serial_write_dec((uint64_t)refused);
    serial_write(" closed ");
    serial_write_dec((uint64_t)closed);
    serial_write(" free_frames ");
    serial_write_dec(f1);
    serial_write(" heap_live ");
    serial_write_dec(h1.live_bytes);
    serial_write(" procs ");
    serial_write_dec((uint64_t)p1);
    serial_write("\n");
    put_line("MEMPRESSURE: done");
    serial_write("shell: mempressure done\n");
}

/* Error-path selftest: missing file, NULL buffer, oversized allocation and a
 * full writable store. Each must return an error, leave the kernel alive and
 * return every descriptor and byte to the state it found. The user-stack
 * overflow path is covered by /bin/deep in the `stacks` scenario. */
static void cmd_kerrtest(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    int fails = 0;
    unsigned open0 = vfs_open_count();

    int64_t fd = vfs_open("/no/such/kerrtest.txt");
    if (fd == WC_ENOENT) {
        serial_write("kerrtest: missing file ok (error -2)\n");
    } else {
        if (fd >= 0) vfs_close((int)fd);
        serial_write("kerrtest: missing file FAILED\n");
        fails++;
    }

    void *huge = kmalloc((size_t)-1);
    void *huge2 = kcalloc((size_t)-1, 4);
    if (huge == NULL && huge2 == NULL) {
        serial_write("kerrtest: null alloc ok\n");
    } else {
        if (huge) kfree(huge);
        if (huge2) kfree(huge2);
        serial_write("kerrtest: null alloc FAILED\n");
        fails++;
    }
    void *tiny = kmalloc(0);
    if (tiny != NULL) kfree(tiny);
    else { serial_write("kerrtest: zero alloc FAILED\n"); fails++; }

    /* Bad frees must be reported and ignored, never panic: freeing the same
     * block twice and freeing a stack address leave the heap and the machine
     * alive for the next command. */
    void *hold = kmalloc(64);
    if (hold != NULL) {
        kfree(hold);
        kfree(hold);
        int stack_word = 0;
        kfree(&stack_word);
        serial_write("kerrtest: bad free ok (double and foreign ignored)\n");
    } else {
        serial_write("kerrtest: bad free FAILED (alloc)\n");
        fails++;
    }

    fd = vfs_open_flags("/tmp/kerrtest.bin",
                        WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        serial_write("kerrtest: open scratch FAILED\n");
        fails++;
    } else {
        int64_t wr = vfs_write((int)fd, NULL, 4);
        if (wr == WC_EFAULT) {
            serial_write("kerrtest: null write ok (error -14)\n");
        } else {
            serial_write("kerrtest: null write FAILED\n");
            fails++;
        }

        static uint8_t fill[4096];
        for (size_t i = 0; i < sizeof fill; i++)
            fill[i] = (uint8_t)(i * 7 + 1);
        uint64_t total = 0;
        int short_write = 0;
        int64_t last = 0;
        /* 4 MiB is the per-file tmpfs cap: 1200 * 4 KiB = 4.8 MiB makes the
         * write clip or fail, so the short-write path is actually reached. */
        for (int i = 0; i < 1200; i++) {
            last = vfs_write((int)fd, fill, sizeof fill);
            if (last <= 0) {
                short_write = 1;
                break;
            }
            total += (uint64_t)last;
            if (last < (int64_t)sizeof fill) {
                short_write = 1;
                break;
            }
        }
        vfs_close((int)fd);
        if (short_write && total > 0) {
            serial_write("kerrtest: disk full ok after ");
            serial_write_dec(total);
            serial_write(" bytes (short write)\n");
        } else {
            serial_write("kerrtest: disk full FAILED\n");
            fails++;
        }
        int64_t rm = vfs_remove("/tmp/kerrtest.bin");
        int64_t gone = vfs_open("/tmp/kerrtest.bin");
        if (gone >= 0) vfs_close((int)gone);
        if (rm == 0 && gone == WC_ENOENT && vfs_open_count() == open0) {
            serial_write("kerrtest: cleanup ok (file gone, no fd leak)\n");
        } else {
            serial_write("kerrtest: cleanup FAILED\n");
            fails++;
        }
    }

    if (fails == 0)
        serial_write("kerrtest: PASS\n");
    else {
        serial_write("kerrtest: FAIL ");
        serial_write_dec((uint64_t)fails);
        serial_write("\n");
    }
    put_line(fails == 0 ? "KERRTEST: PASS" : "KERRTEST: FAIL");
}

/* Deliberate kernel panic for the readable-panic scenario. Halts the machine;
 * only tests call it. */
static void cmd_kpanic(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    serial_write("shell: kpanic requested\n");
    panic("test panic requested by shell (expected)");
}

static void cmd_perf(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    perf_report();
    put_line("PERF: stats written to serial (perf:)");
}

/* MEMINFO: PMM free-frame count plus each live process's page-table root
 * (CR3), mapped frame count and page-table frame count. This is the evidence
 * the memisol scenario reads to prove per-process page tables differ and that
 * a faulted process's frames return to the PMM when it is reaped. */
static void cmd_meminfo(int argc, const char *const *argv)
{
    (void)argc;
    (void)argv;
    struct proc_info list[PROC_MAX];
    int count = proc_list(list, PROC_MAX);
    serial_write("meminfo: pmm_free ");
    serial_write_dec(pmm_free_frames());
    serial_write(" procs ");
    serial_write_dec((uint64_t)proc_live_count());
    serial_write(" fds ");
    serial_write_dec((uint64_t)vfs_open_count());
    serial_write(" udp ");
    serial_write_dec((uint64_t)net_udp_used_count());
    serial_write("\n");
    serial_write("meminfo: free_kb ");
    serial_write_dec(pmm_free_bytes() / 1024);
    serial_write(" total_kb ");
    serial_write_dec(pmm_total_bytes() / 1024);
    serial_write(" min_free_kb ");
    serial_write_dec(pmm_min_free_bytes() / 1024);
    serial_write("\n");
    for (int i = 0; i < count; i++) {
        serial_write("meminfo: pid ");
        serial_write_dec((uint64_t)list[i].pid);
        serial_write(" name ");
        serial_write(list[i].name);
        serial_write(" cr3 ");
        serial_write_hex(list[i].cr3);
        serial_write(" pages ");
        serial_write_dec(list[i].npages);
        serial_write(" tables ");
        serial_write_dec(list[i].ntables);
        serial_write("\n");
    }
    serial_write("shell: meminfo done\n");
}

/* DISKCACHE: report the FAT sector cache counters. Without an argument it
 * walks the root directory of volume 0 twice so the second walk is served
 * from the multi-sector cache; that delta is what the bootfast scenario
 * checks as proof that repeated disk reads no longer hit the ATA port. */
static void cmd_sockets(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    sockets_list();
    serial_write("shell: sockets done\n");
}

static void cmd_modules(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    modules_list();
    serial_write("shell: modules done\n");
}

static void cmd_modtest(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    int rc = module_selftest();
    serial_write(rc == 0 ? "shell: modtest done\n" : "shell: modtest failed\n");
}

static void cmd_heapbench(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    int rc = heap_bench();
    serial_write(rc == 0 ? "shell: heapbench done\n" : "shell: heapbench failed\n");
}

static void cmd_mounts(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    mounts_list();
    serial_write("shell: mounts done\n");
}

static void cmd_drivers(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    drivers_list();
    serial_write("shell: drivers done\n");
}

static void cmd_mmstats(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    mm_stats_print();
    serial_write("shell: mmstats done\n");
}

/* MEMFREE: one-line free-memory counter for the diagnostic shell. Reports
 * KiB free now, total managed Ki, the low-water mark since boot and the
 * percentage still free. The same counter is in `perf`, `mmstats`, `meminfo`
 * and /proc/meminfo (MemFree / MemFreeLow). */
static void cmd_memfree(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    uint64_t total = pmm_total_bytes() / 1024;
    uint64_t free_kb = pmm_free_bytes() / 1024;
    uint64_t low_kb = pmm_min_free_bytes() / 1024;
    uint64_t pct = total ? (free_kb * 100ULL) / total : 0;
    serial_write("memfree: free_kb=");
    serial_write_dec(free_kb);
    serial_write(" total_kb=");
    serial_write_dec(total);
    serial_write(" used_kb=");
    serial_write_dec(total > free_kb ? total - free_kb : 0);
    serial_write(" min_free_kb=");
    serial_write_dec(low_kb);
    serial_write(" free_pct=");
    serial_write_dec(pct);
    serial_write("\n");
    serial_write("shell: memfree done\n");
}

static void cmd_diskcache(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    uint64_t h0 = 0, m0 = 0, h1 = 0, m1 = 0;
    fat_cache_stats(&h0, &m0);
    if (fat_volume_count() > 0) {
        struct fat_entry ents[16];
        fat_list_dir(0, "/", ents, 16);
        fat_list_dir(0, "/", ents, 16);
    }
    fat_cache_stats(&h1, &m1);
    serial_write("diskcache: fat sectors 64 hits ");
    serial_write_dec(h1);
    serial_write(" (+");
    serial_write_dec(h1 - h0);
    serial_write(") misses ");
    serial_write_dec(m1);
    serial_write(" (+");
    serial_write_dec(m1 - m0);
    serial_write(")\n");
    serial_write("shell: diskcache done\n");
}

static void cmd_kstack(int argc, const char *const *argv)
{
    struct proc_info list[PROC_MAX];
    int count = proc_list(list, PROC_MAX);
    int want = -1;
    if (argc > 1)
        want = (int)shell_ulong(argv[1]);
    put_line("PID NOM                  BASE         SOMMET       PIC   CANARI");
    int shown = 0, bad = 0;
    for (int i = 0; i < count; i++) {
        if (want >= 0 && list[i].pid != want)
            continue;
        char row[SHELL_COLS + 1];
        int n = 0;
        n = tl_dec(row, n, (unsigned long)list[i].pid, (int)sizeof row);
        n = tl_add(row, n, " ", (int)sizeof row);
        for (int k = 0; list[i].name[k] && n < 25; k++)
            row[n++] = list[i].name[k];
        while (n < 25) row[n++] = ' ';
        row[n] = '\0';
        n = tl_add(row, n, "0x", (int)sizeof row);
        /* hex helper: base and top are kernel pointers, printed with serial for
         * the log and a compact 12-digit hex here. */
        uint64_t vals[2] = { list[i].kstack_base, list[i].kstack_top };
        for (int v = 0; v < 2; v++) {
            for (int d = 11; d >= 0; d--) {
                unsigned nib = (unsigned)((vals[v] >> (d * 4)) & 0xF);
                row[n++] = (char)(nib < 10 ? '0' + nib : 'a' + nib - 10);
            }
            row[n++] = ' ';
        }
        n = tl_dec(row, n, (unsigned long)list[i].kstack_peak, (int)sizeof row);
        n = tl_add(row, n, list[i].kstack_overflow ? "  OVERFLOW" : "  ok",
                   (int)sizeof row);
        put_line(row);
        serial_write("kstack: pid ");
        serial_write_dec((uint64_t)list[i].pid);
        serial_write(" name ");
        serial_write(list[i].name);
        serial_write(" base ");
        serial_write_hex(list[i].kstack_base);
        serial_write(" top ");
        serial_write_hex(list[i].kstack_top);
        serial_write(" peak ");
        serial_write_dec((uint64_t)list[i].kstack_peak);
        serial_write(" overflow ");
        serial_write_dec((uint64_t)list[i].kstack_overflow);
        serial_write(list[i].kstack_base && list[i].kstack_top &&
                      list[i].kstack_top > list[i].kstack_base &&
                      !list[i].kstack_overflow ? " guard=ok\n" : " guard=BAD\n");
        shown++;
        if (list[i].kstack_overflow)
            bad++;
    }
    serial_write("shell: kstack ");
    serial_write_dec((uint64_t)shown);
    serial_write(" shown, ");
    serial_write_dec((uint64_t)bad);
    serial_write(" overflow\n");
    shell_set_errorlevel(bad ? 1 : 0);
}

static void cmd_kstackfault(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: KSTACKFAULT <PID>");
        shell_set_errorlevel(1);
        return;
    }
    unsigned long pid = shell_ulong(argv[1]);
    if (pid == 0 || proc_kstack_corrupt((int)pid) != 0) {
        put_line("KSTACKFAULT: TACHE UTILISATEUR INTROUVABLE.");
        serial_write("shell: kstackfault refused pid ");
        serial_write_dec(pid);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    put_line("KSTACKFAULT: CANARI CORROMPU - LE NOYAU DOIT TUER LA TACHE.");
    serial_write("shell: kstackfault pid ");
    serial_write_dec(pid);
    serial_write(" injected\n");
    shell_set_errorlevel(0);
}

/* DMESG prints the retained boot log ring, oldest first, on the screen and on
 * the serial line (`dmesg: ...` per row, then a count). The ring has always
 * been there; this is the shell verb that makes it readable after boot instead
 * of only through the 5-second replay. */
static void cmd_dmesg(int argc, const char *const *argv)
{
    (void)argc;
    (void)argv;
    int n = log_entries();
    char line[160];

    for (int i = 0; i < n; i++) {
        if (log_copy_line(i, line, (int)sizeof line) != 0)
            continue;
        put_line(line);
        serial_write("dmesg: ");
        serial_write(line);
        serial_write("\n");
    }
    put_line_num("MESSAGES NOYAU: ", (uint64_t)n);
    serial_write("shell: dmesg ");
    serial_write_dec((uint64_t)n);
    serial_write(" boot messages\n");
    shell_set_errorlevel(0);
}

/* ERRLOG shows the dedicated error journal (panics, assertions, CPU faults and
 * unknown syscalls, each time-stamped). `errlog clear` empties it. The dump is
 * mirrored on serial as `errlog: [n] t=...` so the journal's content can be
 * checked without a screenshot. */
static void cmd_errlog(int argc, const char *const *argv)
{
    if (argc > 1) {
        if (ci_equal(argv[1], "clear") || ci_equal(argv[1], "/clear") ||
            ci_equal(argv[1], "-c")) {
            errlog_clear();
            put_line("ERRLOG: JOURNAL VIDE.");
            serial_write("shell: errlog cleared\n");
            shell_set_errorlevel(0);
            return;
        }
        put_line("USAGE: ERRLOG [CLEAR]");
        serial_write("shell: errlog refused - usage: errlog [clear]\n");
        shell_set_errorlevel(1);
        return;
    }
    int n = errlog_count();
    char line[160];
    char row[SHELL_COLS + 1];

    for (int i = 0; i < n; i++) {
        if (errlog_copy(i, line, (int)sizeof line) != 0)
            continue;
        int rn = 0;
        row[rn++] = 'E';
        rn = tl_dec(row, rn, (unsigned long)(i + 1), (int)sizeof row);
        rn = tl_add(row, rn, " ", (int)sizeof row);
        rn = tl_add(row, rn, line, (int)sizeof row);
        put_line(row);
        serial_write("errlog: [");
        serial_write_dec((uint64_t)(i + 1));
        serial_write("] ");
        serial_write(line);
        serial_write("\n");
    }
    put_line_num("ERREURS NOYAU: ", (uint64_t)n);
    serial_write("shell: errlog ");
    serial_write_dec((uint64_t)n);
    serial_write(" errors\n");
    shell_set_errorlevel(0);
}

static uint32_t win_color(int code)
{
    static const uint32_t pal[16] = {
        0x000000, 0x000080, 0x008000, 0x008080,
        0x800000, 0x800080, 0x808000, 0xC0C0C0,
        0x808080, 0x5555FF, 0x55FF55, 0x55FFFF,
        0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
    };
    if (code < 0 || code > 15) return 0;
    return pal[code];
}

static void cmd_color(int argc, const char *const *argv)
{
    if (argc < 2) {
        term_fg_color = 0xC0C0C0;
        term_bg_color = 0x0C0C0C;
        surf_clear(&term);
        put_line("COULEUR PAR DEFAUT.");
        serial_write("shell: color default\n");
        return;
    }
    const char *s = argv[1];
    int len = 0;
    while (s[len] != '\0') len++;
    if (len != 1 && len != 2) {
        put_line("ATTRIBUT DE COULEUR NON VALIDE.");
        shell_set_errorlevel(1);
        return;
    }
    for (int i = 0; i < len; i++) {
        char c = s[i];
        int ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
        if (!ok) {
            put_line("ATTRIBUT DE COULEUR NON VALIDE.");
            shell_set_errorlevel(1);
            return;
        }
    }
    int bg, fg;
    if (len == 1) {
        bg = 0;
        char c = s[0];
        fg = (c >= '0' && c <= '9') ? c - '0' : (c & 0xDF) - 'A' + 10;
    } else {
        char c0 = s[0], c1 = s[1];
        bg = (c0 >= '0' && c0 <= '9') ? c0 - '0' : (c0 & 0xDF) - 'A' + 10;
        fg = (c1 >= '0' && c1 <= '9') ? c1 - '0' : (c1 & 0xDF) - 'A' + 10;
    }
    term_bg_color = win_color(bg);
    term_fg_color = win_color(fg);
    surf_clear(&term);
    serial_write("shell: color ");
    serial_write(argv[1]);
    serial_write("\n");
    shell_set_errorlevel(0);
}

static void cmd_title(int argc, const char *const *argv)
{
    if (argc < 2) {
        term_set_title(term_profile_title(term_profiles[term_tab_active]));
        term_save();
        serial_write("shell: title default\n");
        shell_set_errorlevel(0);
        return;
    }
    char buf[96];
    int n = 0;
    for (int i = 1; i < argc && n < 90; i++) {
        if (i > 1 && n < 90) buf[n++] = ' ';
        for (int j = 0; argv[i][j] != '\0' && n < 90; j++)
            buf[n++] = argv[i][j];
    }
    buf[n] = '\0';
    term_set_title(buf);
    term_save();
    serial_write("shell: title ");
    serial_write(buf);
    serial_write("\n");
    shell_set_errorlevel(0);
}

/* `wt` - Windows Terminal's command line, for the profiles this terminal can
 * really switch between. No argument opens the terminal window on the current
 * tab; `-p cmd|powershell` opens a new tab with that profile; `--new` opens a
 * plain new tab; `--list-profiles` prints the profiles that exist. */
static void cmd_wt(int argc, const char *const *argv)
{
    int profile = -1, want_new = 0, list = 0;
    for (int i = 1; i < argc; i++) {
        if (ci_equal(argv[i], "-p") || ci_equal(argv[i], "--profile")) {
            if (i + 1 < argc) {
                const char *p = argv[++i];
                if (ci_equal(p, "powershell") || ci_equal(p, "ps") || ci_equal(p, "pwsh")) profile = 1;
                else if (ci_equal(p, "cmd") || ci_equal(p, "invite")) profile = 0;
                else if (ci_equal(p, "custom") || ci_equal(p, "libre") || ci_equal(p, "personnel")) profile = 2;
                else {
                    put_line("WT: PROFIL INCONNU (cmd, powershell, libre).");
                    serial_write("shell: wt bad profile ");
                    serial_write(p);
                    serial_write("\n");
                    shell_set_errorlevel(1);
                    return;
                }
            }
        } else if (ci_equal(argv[i], "--new") || ci_equal(argv[i], "-t")) {
            want_new = 1;
        } else if (ci_equal(argv[i], "--list-profiles")) {
            list = 1;
        }
    }
    if (list) {
        put_line("PROFILS: CMD (invite de commandes), POWERSHELL (Windows PowerShell), LIBRE (profil personnalise)");
        serial_write("shell: wt profiles cmd powershell custom\n");
        shell_set_errorlevel(0);
        return;
    }
    desktop_open_terminal_at("");
    if (profile >= 0 || want_new) {
        if (profile < 0) profile = 0;
        shell_term_new_tab(profile);
        serial_write("shell: wt new tab profile=");
        serial_write(term_profile_name(profile));
        serial_write(" tabs=");
        serial_write_dec((uint64_t)term_tab_count);
        serial_write("\n");
    } else {
        serial_write("shell: wt open tabs=");
        serial_write_dec((uint64_t)term_tab_count);
        serial_write(" active=");
        serial_write_dec((uint64_t)(term_tab_active + 1));
        serial_write("\n");
    }
    shell_set_errorlevel(0);
}

static void cmd_ver(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    put_line("WindClone [Version " WC_VERSION "]");
    serial_write("shell: ver ");
    serial_write(WC_VERSION);
    serial_write("\n");
}

static int tree_ci_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return ca < cb ? -1 : 1;
        a++; b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}

#define TREE_DEPTH_MAX 8
#define TREE_ITEMS_MAX 64
static char tree_names[TREE_DEPTH_MAX][TREE_ITEMS_MAX][48];
static unsigned char tree_isdir[TREE_DEPTH_MAX][TREE_ITEMS_MAX];
static int tree_count[TREE_DEPTH_MAX];
static int tree_dirs_total, tree_files_total;

static void tree_collect(const char *path, int depth, int show_all, int show_files)
{
    int dc = 0;
    if (depth >= TREE_DEPTH_MAX) return;
    char prefix[128]; int pn = 0;
    for (int i = 0; path[i] && pn < 124; i++) prefix[pn++] = path[i];
    if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
    prefix[pn] = '\0';
    struct wc_dirent de;
    for (uint64_t idx = 0; vfs_dirent(idx, &de) == 0; idx++) {
        const char *rest = de.name;
        if (strcmp(path, "/") == 0) {
            if (rest[0] == '/') rest++;
        } else {
            int hit = 1;
            for (int k = 0; k < pn; k++) if (de.name[k] != prefix[k]) { hit = 0; break; }
            if (!hit) continue;
            rest = de.name + pn;
        }
        if (*rest == '\0') continue;
        char seg[48]; int sn = 0;
        const char *q = rest;
        while (*q && *q != '/' && sn < 47) seg[sn++] = *q++;
        seg[sn] = '\0';
        if (sn == 0) continue;
        int has_sub = (*q == '/');
        char full[160]; int fn = 0;
        for (int k = 0; k < pn && fn < 154; k++) full[fn++] = prefix[k];
        for (int k = 0; k < sn && fn < 158; k++) full[fn++] = seg[k];
        full[fn] = '\0';
        int isdir = has_sub || vfs_isdir(full) == 1;
        if (!isdir && (*rest != '\0' && rest[sn] != '\0' && rest[sn] != '/')) continue;
        if (!show_all) {
            int hid = (seg[0] == '.') || vfs_is_hidden(full);
            int sys = vfs_is_system(full);
            if (seg[0] == '.') continue;
            if (isdir && (hid || sys)) continue;
            if (!isdir && (hid || sys) && !show_files) continue;
        }
        int dup = 0;
        for (int i = 0; i < dc; i++) if (strcmp(tree_names[depth][i], seg) == 0) { dup = 1; break; }
        if (dup || dc >= TREE_ITEMS_MAX) continue;
        int k = 0;
        while (seg[k]) { tree_names[depth][dc][k] = seg[k]; k++; }
        tree_names[depth][dc][k] = '\0';
        tree_isdir[depth][dc] = (unsigned char)(isdir ? 1 : 0);
        dc++;
    }
    /* dossiers d'abord, puis alphabetique */
    for (int i = 0; i < dc; i++) {
        for (int j = i + 1; j < dc; j++) {
            int swap = 0;
            if (tree_isdir[depth][i] != tree_isdir[depth][j])
                swap = tree_isdir[depth][j] > tree_isdir[depth][i];
            else
                swap = tree_ci_cmp(tree_names[depth][i], tree_names[depth][j]) > 0;
            if (swap) {
                char tn[48];
                for (int k = 0; k < 48; k++) { tn[k] = tree_names[depth][i][k]; tree_names[depth][i][k] = tree_names[depth][j][k]; tree_names[depth][j][k] = tn[k]; }
                unsigned char td = tree_isdir[depth][i];
                tree_isdir[depth][i] = tree_isdir[depth][j];
                tree_isdir[depth][j] = td;
            }
        }
    }
    tree_count[depth] = dc;
}

static void tree_print(int depth, const char *path, int show_all, int show_files)
{
    tree_collect(path, depth, show_all, show_files);
    int dc = tree_count[depth];
    for (int i = 0; i < dc; i++) {
        const char *nm = tree_names[depth][i];
        int isdir = tree_isdir[depth][i];
        if (!isdir && !show_files) continue;
        serial_write("shell: tree item ");
        serial_write(nm);
        serial_write(isdir ? " dir\n" : " file\n");
        char row[SHELL_COLS + 1]; int n = 0;
        for (int d = 0; d < depth && n < SHELL_COLS - 6; d++) {
            row[n++] = '|'; row[n++] = ' '; row[n++] = ' '; row[n++] = ' ';
        }
        row[n++] = '+'; row[n++] = '-'; row[n++] = '-'; row[n++] = ' ';
        for (int k = 0; nm[k] && n < SHELL_COLS; k++) row[n++] = nm[k];
        if (isdir) { row[n++] = '/'; }
        row[n] = '\0';
        put_line(row);
        if (isdir) {
            tree_dirs_total++;
            if (depth + 1 < TREE_DEPTH_MAX) {
                char child[160]; int cn = 0;
                for (int k = 0; path[k] && cn < 150; k++) child[cn++] = path[k];
                if (cn > 0 && child[cn - 1] != '/') child[cn++] = '/';
                for (int k = 0; nm[k] && cn < 156; k++) child[cn++] = nm[k];
                child[cn] = '\0';
                tree_print(depth + 1, child, show_all, show_files);
            }
        } else {
            tree_files_total++;
        }
    }
}

static void cmd_tree(int argc, const char *const *argv)
{
    int show_all = 0, show_files = 0;
    const char *arg = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '/' && a[1] != '\0') {
            int opt = 1;
            for (int k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'a' || c == 'A') show_all = 1;
                else if (c == 'f' || c == 'F') show_files = 1;
                else { opt = 0; break; }
            }
            if (opt) continue;
        }
        if (arg == NULL) arg = a;
    }
    char path[96];
    if (shell_path(arg, path, sizeof path) != 0) {
        put_line("CHEMIN INVALIDE.");
        serial_write("shell: tree refused - invalid path\n");
        shell_set_errorlevel(1);
        return;
    }
    int exists = (strcmp(path, "/") == 0);
    if (!exists) {
        char prefix[128]; int pn = 0;
        for (int i = 0; path[i] && pn < 124; i++) prefix[pn++] = path[i];
        if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
        prefix[pn] = '\0';
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            int hit = 1;
            for (int k = 0; k < pn; k++) if (de.name[k] != prefix[k]) { hit = 0; break; }
            if (hit) { exists = 1; break; }
        }
        if (!exists && vfs_isdir(path) == 1) exists = 1;
    }
    if (!exists) {
        put_line("CHEMIN INTROUVABLE.");
        serial_write("shell: tree refused - no such directory ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    put_line(path);
    tree_dirs_total = 0; tree_files_total = 0;
    tree_print(0, path, show_all, show_files);
    serial_write("shell: tree ");
    serial_write(path);
    serial_write(" dirs=");
    serial_write_dec((uint64_t)tree_dirs_total);
    serial_write(" files=");
    serial_write_dec((uint64_t)tree_files_total);
    serial_write(show_all ? " all=1" : " all=0");
    serial_write(show_files ? " filesopt=1\n" : " filesopt=0\n");
    shell_set_errorlevel(0);
}

static void cmd_ipconfig(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    put_line("Configuration IP de Windows");
    put_line("");
    put_line("Carte Ethernet Ethernet0 :");
    if (!net_lease_valid()) {
        put_line("   Aucun bail DHCP : adresse non configuree");
        put_line("   Media. . . . . . . . . . . . . . . . . : deconnecte");
        serial_write("shell: ipconfig no dhcp lease\n");
        shell_set_errorlevel(1);
        return;
    }
    char ip[16], mask[16], gw[16], dns[16], srv[16], line[SHELL_COLS + 1];
    net_ip_str(net_lease_ip(), ip);
    net_ip_str(net_lease_mask(), mask);
    net_ip_str(net_lease_gateway(), gw);
    net_ip_str(net_dns_server(), dns);
    net_ip_str(net_lease_server(), srv);
    int n;
    n = tl_add(line, 0, "   Adresse IPv4. . . . . . . . . . . . . . : ", (int)sizeof line);
    tl_add(line, n, ip, (int)sizeof line); put_line(line);
    n = tl_add(line, 0, "   Masque de sous-reseau . . . . . . . . . : ", (int)sizeof line);
    tl_add(line, n, mask, (int)sizeof line); put_line(line);
    n = tl_add(line, 0, "   Passerelle par defaut. . . . . . . . . . : ", (int)sizeof line);
    tl_add(line, n, gw, (int)sizeof line); put_line(line);
    n = tl_add(line, 0, "   Serveur DHCP . . . . . . . . . . . . . . : ", (int)sizeof line);
    tl_add(line, n, srv, (int)sizeof line); put_line(line);
    n = tl_add(line, 0, "   Serveur DNS. . . . . . . . . . . . . . . : ", (int)sizeof line);
    tl_add(line, n, dns, (int)sizeof line); put_line(line);
    n = tl_add(line, 0, "   Bail obtenu (secondes) . . . . . . . . . : ", (int)sizeof line);
    char num[24]; int ni = 0;
    uint64_t v = net_lease_secs();
    if (v == 0) num[ni++] = '0';
    else { char t[24]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
    num[ni] = '\0';
    n = tl_add(line, n, num, (int)sizeof line);
    n = tl_add(line, n, " (ecoule ", (int)sizeof line);
    v = net_lease_age_secs();
    ni = 0;
    if (v == 0) num[ni++] = '0';
    else { char t[24]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
    num[ni] = '\0';
    n = tl_add(line, n, num, (int)sizeof line);
    tl_add(line, n, " s)", (int)sizeof line); put_line(line);
    serial_write("shell: ipconfig ip ");
    serial_write(ip);
    serial_write(" mask ");
    serial_write(mask);
    serial_write(" gw ");
    serial_write(gw);
    serial_write(" server ");
    serial_write(srv);
    serial_write(" dns ");
    serial_write(dns);
    serial_write(" lease ");
    serial_write_dec((uint64_t)net_lease_secs());
    serial_write("s\n");
    shell_set_errorlevel(0);
}

/* PING reel (lot 13, DNS au lot 14) : un nom non numerique passe par le
 * resolveur DNS de la pile (dns_resolve/dns_visit, meme serveur DHCP), puis
 * net_ping_ip() envoie de vraies trames IPv4/ICMP echo. Le resultat DNS est
 * journalise par dns.c et le ping final porte dns=0/1. IPv6 n'est pas
 * supporte par la pile : -6 ou une adresse avec ':' est refuse explicitement. */
static int ping_is_ipv4(const char *s)
{
    int part = 0, digits = 0, v = 0;
    if (s == NULL || *s == '\0') return 0;
    for (int i = 0; ; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            if (digits >= 3) return 0;
            v = v * 10 + (c - '0'); digits++;
            if (v > 255) return 0;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part >= 4) return 0;
            part++; v = 0; digits = 0;
            if (c == '\0') break;
        } else return 0;
    }
    return part == 4;
}

static int ping_resolve_host(const char *host, char *out, int cap)
{
    if (ping_is_ipv4(host)) {
        int k = 0; for (; host[k] && k < cap - 1; k++) out[k] = host[k];
        out[k] = '\0';
        return 0;
    }
    if (ci_equal(host, "localhost")) {
        const char *lo = "127.0.0.1";
        int k = 0; for (; lo[k] && k < cap - 1; k++) out[k] = lo[k];
        out[k] = '\0';
        return 0;
    }
    if (!net_lease_valid()) return -2;
    if (!dns_resolve(host)) return -3;
    uint64_t deadline = timer_ticks() + 1000;
    while (dns_busy() && timer_ticks() < deadline) {
        dns_visit();
        net_visit();
        __asm__ volatile("sti; hlt");
    }
    if (dns_done() && dns_result() != NULL) {
        net_ip_str(dns_result(), out);
        return 0;
    }
    return dns_busy() ? -4 : -1;
}

static void cmd_ping(int argc, const char *const *argv)
{
    const char *host = "127.0.0.1";
    int count = 4, timeout_ms = 1000, ttl = 128, size = 32;
    int ipv6 = 0;
    for (int i = 1; i < argc; i++) {
        if ((ci_equal(argv[i], "-n") || ci_equal(argv[i], "-c")) && i + 1 < argc) {
            count = (int)shell_ulong(argv[++i]);
            if (count < 1) count = 1;
            if (count > 10) count = 10;
        } else if (ci_equal(argv[i], "-w") && i + 1 < argc) {
            timeout_ms = (int)shell_ulong(argv[++i]);
        } else if (ci_equal(argv[i], "-W") && i + 1 < argc) {
            timeout_ms = (int)shell_ulong(argv[++i]) * 1000;
        } else if (ci_equal(argv[i], "-i") && i + 1 < argc) {
            ttl = (int)shell_ulong(argv[++i]);
        } else if ((ci_equal(argv[i], "-l") || ci_equal(argv[i], "-s")) && i + 1 < argc) {
            size = (int)shell_ulong(argv[++i]);
        } else if (ci_equal(argv[i], "-6")) {
            ipv6 = 1;
        } else if (ci_equal(argv[i], "-4")) {
            /* adresse IPv4 explicite */
        } else if (argv[i][0] != '-') {
            host = argv[i];
        }
    }
    for (int i = 0; host[i] != '\0'; i++)
        if (host[i] == ':') ipv6 = 1;
    if (ipv6) {
        uint8_t addr6[16];
        if (!ipv6_ping_parse(host, addr6)) {
            put_line("PING: ADRESSE IPV6 INVALIDE.");
            serial_write("shell: ping refused host=");
            serial_write(host);
            serial_write(" reason=bad-ipv6 icmp-real=0\n");
            shell_set_errorlevel(1);
            return;
        }
        int s6 = 0, r6 = 0, mn6 = 0, mx6 = 0, hl6 = 0, lo6 = 0;
        int rr6 = net_ping_ip6(host, count, timeout_ms, size, &s6, &r6, &mn6, &mx6, &hl6, &lo6);
        if (rr6 < 0) {
            put_line(rr6 == -2 ? "PING: ECHEC - IPV6 RESEAU NON PRET." :
                                 rr6 == -3 ? "PING: ECHEC - ENVOI IPV6 REFUSE." :
                                             "PING: ADRESSE IPV6 INVALIDE.");
            serial_write("shell: ping refused host=");
            serial_write(host);
            serial_write(rr6 == -2 ? " reason=ipv6-no-network icmp6-real=0\n" :
                                      rr6 == -3 ? " reason=ipv6-send-refused icmp6-real=0\n" :
                                                  " reason=bad-ipv6 icmp6-real=0\n");
            shell_set_errorlevel(1);
            return;
        }
        char row[SHELL_COLS + 1]; int k = 0;
        const char *rp = "Reponse IPv6 de ";
        for (int j = 0; rp[j] && k < SHELL_COLS; j++) row[k++] = rp[j];
        for (int j = 0; host[j] && k < SHELL_COLS - 16; j++) row[k++] = host[j];
        const char *rt = " : octets=";
        for (int j = 0; rt[j] && k < SHELL_COLS; j++) row[k++] = rt[j];
        int vv = size; char d[12]; int di = 0;
        if (vv == 0) d[di++] = '0';
        while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
        for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        const char *ms = "ms TTL=";
        for (int j = 0; ms[j] && k < SHELL_COLS; j++) row[k++] = ms[j];
        vv = hl6; di = 0; if (vv == 0) d[di++] = '0';
        while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
        for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        row[k] = '\0';
        for (int i = 0; i < r6; i++) put_line(row);
        put_line("Statistiques Ping IPv6 :");
        int lost6 = s6 - r6;
        int pct6 = s6 > 0 ? lost6 * 100 / s6 : 0;
        serial_write("shell: ping6 real host=");
        serial_write(host);
        serial_write(" icmp6-real=1 loopback=");
        serial_write_dec((uint64_t)lo6);
        serial_write(" count=");
        serial_write_dec((uint64_t)s6);
        serial_write(" received=");
        serial_write_dec((uint64_t)r6);
        serial_write(" lost=");
        serial_write_dec((uint64_t)lost6);
        serial_write(" timeout_ms=");
        serial_write_dec((uint64_t)timeout_ms);
        serial_write(" size=");
        serial_write_dec((uint64_t)size);
        serial_write(" rtt_ms=");
        serial_write_dec((uint64_t)mx6);
        serial_write(" hop_limit=");
        serial_write_dec((uint64_t)hl6);
        serial_write(" loss_pct=");
        serial_write_dec((uint64_t)pct6);
        serial_write("\n");
        shell_set_errorlevel(r6 > 0 ? 0 : 1);
        return;
    }
    char ipbuf[64];
    int dns_used = 0;
    int rr = ping_resolve_host(host, ipbuf, (int)sizeof ipbuf);
    if (rr != 0) {
        const char *why = rr == -2 ? "no-network" :
                          rr == -3 ? "dns-busy" :
                          rr == -4 ? "dns-timeout" : "dns-failed";
        put_line(rr == -2 ? "PING: ECHEC - PAS DE BAIL RESEAU." :
                           rr == -3 ? "PING: RESOLUTION DNS OCCUPEE." :
                           rr == -4 ? "PING: RESOLUTION DNS EXPIREE." :
                                      "PING: NOM D'HOTE INTROUVABLE.");
        serial_write("shell: ping refused host=");
        serial_write(host);
        serial_write(" reason=");
        serial_write(why);
        serial_write(" icmp-real=0\n");
        shell_set_errorlevel(1);
        return;
    }
    const char *ip = ipbuf;
    if (!ping_is_ipv4(host) && !ci_equal(host, "localhost")) dns_used = 1;
    int sent = 0, recv = 0, rmin = 0, rmax = 0, rttl = 0, loop = 0;
    int r = net_ping_ip(ip, count, timeout_ms, size, ttl, &sent, &recv,
                        &rmin, &rmax, &rttl, &loop);
    if (r < 0) {
        put_line(r == -2 ? "PING: ECHEC - RESEAU NON PRET (PAS DE BAIL)." :
                           r == -3 ? "PING: ECHEC - ENVOI REFUSE PAR LA CARTE." :
                                     "PING: ADRESSE INVALIDE.");
        serial_write("shell: ping refused host=");
        serial_write(host);
        serial_write(r == -2 ? " reason=no-network icmp-real=0\n" :
                              " reason=send-refused icmp-real=0\n");
        shell_set_errorlevel(1);
        return;
    }
    char line[SHELL_COLS + 1];
    int n = 0;
    const char *pre = "PING ";
    for (int i = 0; pre[i] && n < SHELL_COLS; i++) line[n++] = pre[i];
    for (int i = 0; host[i] && n < SHELL_COLS - 20; i++) line[n++] = host[i];
    const char *mid = " : " ;
    for (int i = 0; mid[i] && n < SHELL_COLS; i++) line[n++] = mid[i];
    char num[12]; int v = size, vi = 0;
    if (v == 0) num[vi++] = '0';
    while (v > 0 && vi < 11) { num[vi++] = (char)('0' + v % 10); v /= 10; }
    for (int i = vi - 1; i >= 0 && n < SHELL_COLS; i--) line[n++] = num[i];
    const char *tail = " octets de donnees";
    for (int i = 0; tail[i] && n < SHELL_COLS; i++) line[n++] = tail[i];
    line[n] = '\0';
    put_line(line);
    for (int i = 0; i < recv; i++) {
        char row[SHELL_COLS + 1]; int k = 0;
        const char *rp = "Reponse de ";
        for (int j = 0; rp[j] && k < SHELL_COLS; j++) row[k++] = rp[j];
        for (int j = 0; ip[j] && k < SHELL_COLS - 20; j++) row[k++] = ip[j];
        const char *rt = " : octets=";
        for (int j = 0; rt[j] && k < SHELL_COLS; j++) row[k++] = rt[j];
        int vv = size; char d[12]; int di = 0;
        if (vv == 0) d[di++] = '0';
        while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
        for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        const char *tt = " temps=";
        for (int j = 0; tt[j] && k < SHELL_COLS; j++) row[k++] = tt[j];
        vv = rmin < rmax ? rmin : rmax;
        di = 0; if (vv == 0) d[di++] = '0';
        while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
        for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        if (rmin != rmax) {
            if (k < SHELL_COLS) row[k++] = '-';
            row[k] = '\0';
            vv = rmax; di = 0; if (vv == 0) d[di++] = '0';
            while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
            for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        }
        const char *ms = "ms TTL=";
        for (int j = 0; ms[j] && k < SHELL_COLS; j++) row[k++] = ms[j];
        vv = rttl; di = 0; if (vv == 0) d[di++] = '0';
        while (vv > 0 && di < 11) { d[di++] = (char)('0' + vv % 10); vv /= 10; }
        for (int j = di - 1; j >= 0 && k < SHELL_COLS; j--) row[k++] = d[j];
        row[k] = '\0';
        put_line(row);
    }
    int lost = sent - recv;
    int pct = sent > 0 ? lost * 100 / sent : 0;
    put_line("Statistiques Ping :");
    serial_write("shell: ping real host=");
    serial_write(host);
    serial_write(" ip=");
    serial_write(ip);
    serial_write(" icmp-real=1 loopback=");
    serial_write_dec((uint64_t)loop);
    serial_write(" count=");
    serial_write_dec((uint64_t)sent);
    serial_write(" received=");
    serial_write_dec((uint64_t)recv);
    serial_write(" lost=");
    serial_write_dec((uint64_t)lost);
    serial_write(" timeout_ms=");
    serial_write_dec((uint64_t)timeout_ms);
    serial_write(" ttl=");
    serial_write_dec((uint64_t)ttl);
    serial_write(" size=");
    serial_write_dec((uint64_t)size);
    serial_write(" rtt_ms=");
    serial_write_dec((uint64_t)rmax);
    serial_write(" reply_ttl=");
    serial_write_dec((uint64_t)rttl);
    serial_write(" loss_pct=");
    serial_write_dec((uint64_t)pct);
    serial_write(" dns=");
    serial_write_dec((uint64_t)dns_used);
    serial_write("\n");
    shell_set_errorlevel(recv > 0 ? 0 : 1);
}

/* --- Commandes systeme (lot 3) ------------------------------------------
 * REG, SC, SCHTASKS, NET et CHKDSK sont des builtins du shell. Depuis 0.1.589
 * le registre (/registry.hive) et les taches (/schtasks.hive) sont persistes
 * sur le disque de donnees, et SC interroge l'etat reel des sous-systemes ;
 * NET ne pilote aucun domaine Windows ; CHKDSK est en lecture seule et ne verifie
 * aucun bloc disque (le VFS WindClone est en RAM). Les lignes serie
 * `shell: ...` donnent la preuve de chaque appel. */
#define REG_MAX 32
#define REG_HIVE "/registry.hive"
#define REG_HIVE_HKCU "/registry-hkcu.hive"
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_DWORD 3
#define REG_BINARY 4
#define REG_MULTI_SZ 7
static char reg_key[REG_MAX][48];
static char reg_name[REG_MAX][24];
static char reg_val[REG_MAX][48];
static uint8_t reg_type[REG_MAX];
static int reg_count;
static int reg_loaded;

static const char *reg_type_name(int t)
{
    if (t == REG_DWORD) return "REG_DWORD";
    if (t == REG_EXPAND_SZ) return "REG_EXPAND_SZ";
    if (t == REG_BINARY) return "REG_BINARY";
    if (t == REG_MULTI_SZ) return "REG_MULTI_SZ";
    return "REG_SZ";
}

static int reg_type_parse(const char *s)
{
    if (ci_equal(s, "REG_DWORD")) return REG_DWORD;
    if (ci_equal(s, "REG_EXPAND_SZ")) return REG_EXPAND_SZ;
    if (ci_equal(s, "REG_SZ")) return REG_SZ;
    if (ci_equal(s, "REG_BINARY")) return REG_BINARY;
    if (ci_equal(s, "REG_MULTI_SZ")) return REG_MULTI_SZ;
    return 0;
}

static int reg_is_hkcu(const char *key)
{
    static const char pfx[] = "HKCU";
    for (int i = 0; i < 4; i++) {
        char c = key[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != pfx[i]) return 0;
    }
    return key[4] == 0 || key[4] == 92;
}

static const char *reg_hive_path(const char *key)
{
    return reg_is_hkcu(key) ? REG_HIVE_HKCU : REG_HIVE;
}

static int reg_parse_u32(const char *v, unsigned *out)
{
    if (v == NULL || v[0] == '\0') return 0;
    int base = 10;
    if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { base = 16; v += 2; }
    unsigned u = 0; int any = 0;
    for (; *v; v++) {
        int d;
        if (*v >= '0' && *v <= '9') d = *v - '0';
        else if (base == 16 && ((*v | 32) >= 'a' && (*v | 32) <= 'f')) d = (*v | 32) - 'a' + 10;
        else return 0;
        u = u * (unsigned)base + (unsigned)d;
        any = 1;
    }
    if (!any) return 0;
    *out = u;
    return 1;
}

static void reg_format_u32(unsigned u, char *out, int cap)
{
    char tmp[16]; int n = 0;
    if (u == 0) tmp[n++] = '0';
    while (u > 0 && n < 15) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
    int k = 0;
    for (int i = n - 1; i >= 0 && k < cap - 1; i--) out[k++] = tmp[i];
    out[k] = '\0';
}

static void reg_save(void)
{
    for (int pass = 0; pass < 2; pass++) {
        const char *hp = pass ? REG_HIVE_HKCU : REG_HIVE;
        int fd = vfs_open_flags(hp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            continue;
        for (int i = 0; i < reg_count; i++) {
            if ((reg_is_hkcu(reg_key[i]) ? 1 : 0) != pass) continue;
            char row[140];
            int n = 0;
            for (int k = 0; reg_key[i][k] && n < 120; k++) row[n++] = reg_key[i][k];
            row[n++] = '|';
            for (int k = 0; reg_name[i][k] && n < 125; k++) row[n++] = reg_name[i][k];
            row[n++] = '|';
            for (int k = 0; reg_val[i][k] && n < 128; k++) row[n++] = reg_val[i][k];
            row[n++] = '|';
            row[n++] = (char)('0' + (reg_type[i] ? reg_type[i] : REG_SZ));
            row[n++] = '\n';
            vfs_write(fd, row, (uint64_t)n);
        }
        vfs_close(fd);
    }
    disk_save();
}

static void reg_load_one(const char *hp)
{
    int fd = vfs_open(hp);
    if (fd < 0)
        return;
    static char buf[4096];
    int got = (int)vfs_read(fd, buf, sizeof buf - 1);
    vfs_close(fd);
    if (got <= 0)
        return;
    buf[got] = '\0';
    int pos = 0;
    while (pos < got && reg_count < REG_MAX) {
        int st = pos;
        while (pos < got && buf[pos] != '\n') pos++;
        int en = pos;
        if (pos < got && buf[pos] == '\n') pos++;
        if (en > st && buf[en - 1] == '\r') en--;
        if (en == st) continue;
        int p1 = -1, p2 = -1, p3 = -1;
        for (int i = st; i < en; i++) {
            if (buf[i] == '|' && p1 < 0) p1 = i;
            else if (buf[i] == '|' && p2 < 0) p2 = i;
            else if (buf[i] == '|' && p3 < 0) p3 = i;
        }
        if (p1 < 0 || p2 < 0 || p1 - st > 47 || p2 - p1 - 1 > 23 || p3 - p1 - 1 > 143)
            continue;
        int vend = (p3 >= 0) ? p3 : en;
        if (vend - p2 - 1 > 47) continue;
        int idx = reg_count++;
        int n = 0;
        for (int i = st; i < p1; i++) reg_key[idx][n++] = buf[i];
        reg_key[idx][n] = '\0';
        n = 0;
        for (int i = p1 + 1; i < p2; i++) reg_name[idx][n++] = buf[i];
        reg_name[idx][n] = '\0';
        n = 0;
        for (int i = p2 + 1; i < vend; i++) reg_val[idx][n++] = buf[i];
        reg_val[idx][n] = '\0';
        int t = REG_SZ;
        if (p3 >= 0 && p3 + 1 < en) {
            char tc = buf[p3 + 1];
            if (tc >= '1' && tc <= '7') t = tc - '0';
        }
        reg_type[idx] = (uint8_t)t;
    }
}

static void reg_load(void)
{
    if (reg_loaded)
        return;
    reg_loaded = 1;
    reg_load_one(REG_HIVE);
    reg_load_one(REG_HIVE_HKCU);
}

static int reg_lookup(const char *key, const char *name)
{
    for (int i = 0; i < reg_count; i++)
        if (ci_equal(reg_key[i], key) && ci_equal(reg_name[i], name))
            return i;
    return -1;
}

static int reg_store(const char *key, const char *name, const char *val, int type)
{
    int idx = reg_lookup(key, name);
    if (idx < 0) {
        if (reg_count >= REG_MAX) return -1;
        idx = reg_count++;
        int n = 0;
        for (; key[n] && n < 47; n++) reg_key[idx][n] = key[n];
        reg_key[idx][n] = '\0';
        n = 0;
        for (; name[n] && n < 23; n++) reg_name[idx][n] = name[n];
        reg_name[idx][n] = '\0';
    }
    int n = 0;
    for (; val[n] && n < 47; n++) reg_val[idx][n] = val[n];
    reg_val[idx][n] = '\0';
    reg_type[idx] = (uint8_t)type;
    return idx;
}

static void cmd_reg(int argc, const char *const *argv)
{
    if (argc < 3) {
        put_line("USAGE: REG QUERY|ADD|DELETE|EXPORT|IMPORT <CLE> [/V NOM] [/D VALEUR] [/T TYPE]");
        shell_set_errorlevel(1);
        return;
    }
    const char *op = argv[1];
    const char *key = argv[2];
    const char *name = "(Default)";
    const char *val = "";
    const char *type_s = NULL;
    int have_v = 0;
    for (int i = 3; i < argc; i++) {
        if (ci_equal(argv[i], "/v") && i + 1 < argc) { name = argv[++i]; have_v = 1; }
        else if (ci_equal(argv[i], "/d") && i + 1 < argc) val = argv[++i];
        else if (ci_equal(argv[i], "/t") && i + 1 < argc) type_s = argv[++i];
    }
    char vnorm[96];
    if (val[0] == '"') {
        int n = 0;
        for (int i = 1; val[i] && val[i] != '"' && n < (int)sizeof vnorm - 1; i++)
            vnorm[n++] = val[i];
        vnorm[n] = '\0';
        val = vnorm;
    }
    reg_load();
    if (ci_equal(op, "export")) {
        if (argc < 4) {
            put_line("USAGE: REG EXPORT <CLE> <FICHIER>");
            shell_set_errorlevel(1);
            return;
        }
        char path[160];
        const char *dest = argv[3];
        if (dest[0] != '/' && shell_path(dest, path, (int)sizeof path) == 0)
            dest = path;
        int fd = vfs_open_flags(dest, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0) {
            put_line("REG EXPORT: ECRITURE IMPOSSIBLE.");
            shell_set_errorlevel(1);
            return;
        }
        char hdr[80];
        int hn = 0;
        hdr[hn++] = '[';
        for (int i = 0; key[i] && hn < 70; i++) hdr[hn++] = key[i];
        hdr[hn++] = ']'; hdr[hn++] = '\n';
        vfs_write(fd, hdr, (uint64_t)hn);
        int count = 0;
        for (int i = 0; i < reg_count; i++) {
            if (!ci_equal(reg_key[i], key)) continue;
            char row[160];
            int n = 0;
            row[n++] = '"';
            for (int k = 0; reg_name[i][k] && n < 110; k++) row[n++] = reg_name[i][k];
            row[n++] = '"'; row[n++] = '=';
            int t = reg_type[i] ? reg_type[i] : REG_SZ;
            if (t == REG_DWORD) {
                unsigned u = 0;
                reg_parse_u32(reg_val[i], &u);
                const char *pre = "dword:";
                for (int k = 0; pre[k] && n < 140; k++) row[n++] = pre[k];
                for (int sh = 28; sh >= 0 && n < 150; sh -= 4) {
                    int d = (int)((u >> sh) & 0xF);
                    row[n++] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
                }
                row[n++] = '\n';
            } else if (t == REG_BINARY) {
                const char *pre = "hex:";
                for (int k = 0; pre[k] && n < 130; k++) row[n++] = pre[k];
                for (int k = 0; reg_val[i][k] && n < 148; k++) row[n++] = reg_val[i][k];
                row[n++] = '\n';
            } else if (t == REG_MULTI_SZ) {
                const char *pre = "hex(7):";
                for (int k = 0; pre[k] && n < 130; k++) row[n++] = pre[k];
                row[n++] = '"';
                for (int k = 0; reg_val[i][k] && n < 148; k++) row[n++] = reg_val[i][k];
                row[n++] = '"';
                row[n++] = '\n';
            } else {
                if (t == REG_EXPAND_SZ) {
                    const char *pre = "hex(2):";
                    for (int k = 0; pre[k] && n < 130; k++) row[n++] = pre[k];
                }
                row[n++] = '"';
                for (int k = 0; reg_val[i][k] && n < 148; k++) row[n++] = reg_val[i][k];
                row[n++] = '"';
                row[n++] = '\n';
            }
            vfs_write(fd, row, (uint64_t)n);
            count++;
        }
        vfs_close(fd);
        disk_save();
        put_line("REG: EXPORT TERMINE.");
        const char *ldest = dest[0] == '/' ? dest + 1 : dest;
        serial_write("shell: reg export ");
        serial_write(key);
        serial_write(" -> ");
        serial_write(ldest);
        serial_write(" count=");
        serial_write_dec((uint64_t)count);
        serial_write(" hive=");
        serial_write(reg_hive_path(key));
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(op, "import")) {
        char path[160];
        const char *src = argv[2];
        if (src[0] != '/' && shell_path(src, path, (int)sizeof path) == 0)
            src = path;
        int fd = vfs_open(src);
        if (fd < 0) {
            put_line("REG IMPORT: FICHIER INTROUVABLE.");
            serial_write("shell: reg import missing ");
            serial_write(src);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        static char ibuf[4096];
        int got = (int)vfs_read(fd, ibuf, sizeof ibuf - 1);
        vfs_close(fd);
        if (got < 0) got = 0;
        ibuf[got] = '\0';
        char cur_key[48]; cur_key[0] = '\0';
        char hive_key[48]; hive_key[0] = '\0';
        int count = 0, pos = 0;
        while (pos < got) {
            int st = pos;
            while (pos < got && ibuf[pos] != '\n') pos++;
            int en = pos;
            if (pos < got && ibuf[pos] == '\n') pos++;
            if (en > st && ibuf[en - 1] == '\r') en--;
            if (en <= st) continue;
            if (ibuf[st] == '[' && ibuf[en - 1] == ']') {
                int n = 0;
                for (int i = st + 1; i < en - 1 && n < 47; i++) cur_key[n++] = ibuf[i];
                cur_key[n] = '\0';
                if (hive_key[0] == '\0') {
                    int k = 0;
                    for (; cur_key[k] && k < 47; k++) hive_key[k] = cur_key[k];
                    hive_key[k] = '\0';
                }
                continue;
            }
            if (cur_key[0] == '\0' || ibuf[st] != '"')
                continue;
            int q1 = -1;
            for (int i = st + 1; i < en; i++) if (ibuf[i] == '"') { q1 = i; break; }
            if (q1 < 0 || q1 + 1 >= en || ibuf[q1 + 1] != '=')
                continue;
            int nlen = q1 - st - 1;
            if (nlen > 23) nlen = 23;
            char nm[24];
            for (int i = 0; i < nlen; i++) nm[i] = ibuf[st + 1 + i];
            nm[nlen] = '\0';
            int p = q1 + 2;
            char vv[48]; int vlen = 0; int t = REG_SZ;
            if (p + 6 <= en && ibuf[p] == 'd' && ibuf[p + 1] == 'w' && ibuf[p + 2] == 'o' &&
                ibuf[p + 3] == 'r' && ibuf[p + 4] == 'd' && ibuf[p + 5] == ':') {
                p += 6;
                unsigned u = 0;
                int any = 0;
                for (; p < en; p++) {
                    char c = ibuf[p]; int d;
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                    else break;
                    u = u * 16u + (unsigned)d; any = 1;
                }
                if (!any) continue;
                reg_format_u32(u, vv, (int)sizeof vv);
                vlen = 0; while (vv[vlen]) vlen++;
                t = REG_DWORD;
            } else if (p + 4 <= en && ibuf[p] == 'h' && ibuf[p + 1] == 'e' &&
                       ibuf[p + 2] == 'x' && ibuf[p + 3] == ':') {
                t = REG_BINARY;
                p += 4;
                int qs = p, qe = en;
                if (qs < en && ibuf[qs] == '"') {
                    qs++;
                    qe = qs;
                    while (qe < en && ibuf[qe] != '"') qe++;
                }
                vlen = qe - qs;
                if (vlen > 47) vlen = 47;
                for (int i = 0; i < vlen; i++) vv[i] = ibuf[qs + i];
                vv[vlen] = '\0';
            } else {
                if (p + 8 <= en && ibuf[p] == 'h' && ibuf[p + 1] == 'e' && ibuf[p + 2] == 'x' &&
                    ibuf[p + 3] == '(' && ibuf[p + 5] == ')' && ibuf[p + 6] == ':') {
                    t = (ibuf[p + 4] == '7') ? REG_MULTI_SZ : REG_EXPAND_SZ;
                    p += 7;
                }
                if (p >= en || ibuf[p] != '"') continue;
                p++;
                int vq = -1;
                for (int i = p; i < en; i++) if (ibuf[i] == '"') { vq = i; break; }
                if (vq < 0) continue;
                vlen = vq - p;
                if (vlen > 47) vlen = 47;
                for (int i = 0; i < vlen; i++) vv[i] = ibuf[p + i];
                vv[vlen] = '\0';
            }
            if (reg_lookup(cur_key, nm) < 0 && reg_count >= REG_MAX) break;
            reg_store(cur_key, nm, vv, t);
            count++;
        }
        reg_save();
        put_line("REG: IMPORT TERMINE.");
        const char *lsrc = src[0] == '/' ? src + 1 : src;
        serial_write("shell: reg import ");
        serial_write(lsrc);
        serial_write(" count=");
        serial_write_dec((uint64_t)count);
        serial_write(" hive=");
        serial_write(reg_hive_path(hive_key[0] ? hive_key : key));
        serial_write("\n");
        shell_set_errorlevel(count > 0 ? 0 : 1);
        return;
    }
    int idx = reg_lookup(key, name);
    if (ci_equal(op, "query")) {
        put_line(key);
        if (!have_v) {
            int found = 0;
            for (int i = 0; i < reg_count; i++) {
                if (!ci_equal(reg_key[i], key)) continue;
                found++;
                serial_write("shell: reg query ");
                serial_write(key);
                serial_write(" /v ");
                serial_write(reg_name[i]);
                serial_write(" value=");
                serial_write(reg_val[i]);
                serial_write(" hive=");
                serial_write(reg_hive_path(key));
                serial_write(" type=");
                serial_write(reg_type_name(reg_type[i]));
                serial_write("\n");
            }
            if (found == 0) {
                put_line("REG: CLE INTROUVABLE.");
                serial_write("shell: reg query ");
                serial_write(key);
                serial_write(" missing\n");
                shell_set_errorlevel(1);
            } else
                shell_set_errorlevel(0);
            return;
        }
        if (idx >= 0) {
            char row[SHELL_COLS + 1];
            int n = 0;
            for (int i = 0; name[i] && n < SHELL_COLS - 6; i++) row[n++] = name[i];
            row[n++] = ' '; row[n++] = '='; row[n++] = ' ';
            for (int i = 0; reg_val[idx][i] && n < SHELL_COLS; i++) row[n++] = reg_val[idx][i];
            row[n] = '\0';
            put_line(row);
            serial_write("shell: reg query ");
            serial_write(key);
            serial_write(" /v ");
            serial_write(name);
            serial_write(" value=");
            serial_write(reg_val[idx]);
            serial_write(" hive=");
            serial_write(reg_hive_path(key));
            serial_write(" type=");
            serial_write(reg_type_name(reg_type[idx]));
            serial_write("\n");
            shell_set_errorlevel(0);
        } else {
            put_line("REG: VALEUR INTROUVABLE.");
            serial_write("shell: reg query ");
            serial_write(key);
            serial_write(" missing\n");
            shell_set_errorlevel(1);
        }
        return;
    }
    if (ci_equal(op, "add")) {
        if (val[0] == '\0') {
            put_line("REG ADD: /D VALEUR REQUIS.");
            serial_write("shell: reg add refused - missing /d\n");
            shell_set_errorlevel(1);
            return;
        }
        int t = REG_SZ;
        if (type_s != NULL) {
            t = reg_type_parse(type_s);
            if (t == 0) {
                put_line("REG ADD: TYPE INCONNU (REG_SZ, REG_EXPAND_SZ, REG_DWORD, REG_BINARY, REG_MULTI_SZ).");
                serial_write("shell: reg add refused - bad /t type\n");
                shell_set_errorlevel(1);
                return;
            }
        }
        char vbuf[48];
        int vn = 0;
        if (t == REG_DWORD) {
            unsigned u = 0;
            if (!reg_parse_u32(val, &u)) {
                put_line("REG ADD: REG_DWORD ATTEND UN NOMBRE (HEX 0x... OU DECIMAL).");
                serial_write("shell: reg add refused - bad dword\n");
                shell_set_errorlevel(1);
                return;
            }
            reg_format_u32(u, vbuf, (int)sizeof vbuf);
            vn = 0; while (vbuf[vn]) vn++;
        } else if (t == REG_BINARY) {
            static const char hx[] = "0123456789ABCDEF";
            int digits = 0, okb = 1;
            unsigned char tb[23]; int tn = 0;
            for (const char *q = val; *q && okb; q++) {
                char c = *q;
                if (c == ',' || c == ' ' || c == '\t' || c == '-') continue;
                int d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else { okb = 0; break; }
                if (digits == 0) {
                    if (tn >= 23) { okb = 0; break; }
                    tb[tn] = (unsigned char)(d << 4);
                    digits = 1;
                } else {
                    tb[tn] |= (unsigned char)d;
                    tn++;
                    digits = 0;
                }
            }
            if (!okb || digits != 0 || tn == 0) {
                put_line("REG ADD: REG_BINARY ATTEND DES OCTETS HEXADECIMAUX (EX. DEADBEEF).");
                serial_write("shell: reg add refused - bad binary\n");
                shell_set_errorlevel(1);
                return;
            }
            for (int i = 0; i < tn; i++) {
                vbuf[vn++] = hx[tb[i] >> 4];
                vbuf[vn++] = hx[tb[i] & 15];
            }
            vbuf[vn] = '\0';
        } else {
            for (; val[vn] && vn < 47; vn++) vbuf[vn] = val[vn];
            vbuf[vn] = '\0';
        }
        if (idx < 0 && reg_count >= REG_MAX) {
            put_line("REG: TABLE PLEINE (32 VALEURS).");
            serial_write("shell: reg add refused - table full\n");
            shell_set_errorlevel(1);
            return;
        }
        reg_store(key, name, vbuf, t);
        reg_save();
        put_line("REG: VALEUR ECRITE DANS LA RUCHE DISQUE.");
        serial_write("shell: reg add ");
        serial_write(key);
        serial_write(" /v ");
        serial_write(name);
        serial_write(" value=");
        serial_write(vbuf);
        serial_write(" hive=");
        serial_write(reg_hive_path(key));
        serial_write(" type=");
        serial_write(reg_type_name(t));
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(op, "delete")) {
        if (idx < 0) {
            put_line("REG DELETE: VALEUR INTROUVABLE.");
            serial_write("shell: reg delete missing\n");
            shell_set_errorlevel(1);
            return;
        }
        for (int i = idx; i + 1 < reg_count; i++) {
            memcpy(reg_key[i], reg_key[i + 1], sizeof reg_key[i]);
            memcpy(reg_name[i], reg_name[i + 1], sizeof reg_name[i]);
            memcpy(reg_val[i], reg_val[i + 1], sizeof reg_val[i]);
            reg_type[i] = reg_type[i + 1];
        }
        reg_count--;
        reg_save();
        put_line("REG: VALEUR SUPPRIMEE.");
        serial_write("shell: reg delete ");
        serial_write(key);
        serial_write(" /v ");
        serial_write(name);
        serial_write("\n");
        shell_set_errorlevel(0);
        return;
    }
    put_line("REG: OPERATION INCONNUE (QUERY, ADD, DELETE, EXPORT, IMPORT).");
    shell_set_errorlevel(1);
}

/* 0.1.589 : la table des services n'est plus une liste figee. Chaque ligne
 * interroge le sous-systeme reel : le controleur audio detecte (audio_present),
 * le lien reseau (net_link_up), le disque de donnees monte (disk_present) et le
 * gestionnaire de bureau (boucle noyau toujours active). Un service sans
 * materiel ou sans disque repond donc STOPPED, pas RUNNING. */
static int sc_state(int i)
{
    if (i == 0) return audio_present() ? 1 : 0;      /* AudioSrv      */
    if (i == 1) return net_link_up() ? 1 : 0;        /* Dhcp          */
    if (i == 2) return disk_present() ? 1 : 0;       /* WindCloneFS   */
    if (i == 3) return 1;                            /* WindMgr       */
    return 0;
}

static void cmd_sc(int argc, const char *const *argv)
{
    static const char *svc[] = { "AudioSrv", "Dhcp", "WindCloneFS", "WindMgr" };
    const char *op = argc >= 2 ? argv[1] : "query";
    const char *name = argc >= 3 ? argv[2] : "";
    if (ci_equal(op, "query")) {
        if (name[0] == '\0') {
            put_line("SERVICES WINCLONE (ETAT REEL DES SOUS-SYSTEMES):");
            for (int i = 0; i < 4; i++) {
                int st = sc_state(i);
                char row[SHELL_COLS + 1];
                int n = 0;
                for (int j = 0; svc[i][j] && n < SHELL_COLS; j++) row[n++] = svc[i][j];
                const char *tail = st ? "  RUNNING" : "  STOPPED";
                for (int j = 0; tail[j] && n < SHELL_COLS; j++) row[n++] = tail[j];
                row[n] = '\0';
                put_line(row);
                serial_write("shell: sc query ");
                serial_write(svc[i]);
                serial_write(st ? " state=RUNNING real=1\n" : " state=STOPPED real=1\n");
            }
            serial_write("shell: sc query all real=1\n");
            shell_set_errorlevel(0);
            return;
        }
        for (int i = 0; i < 4; i++) {
            if (ci_equal(svc[i], name)) {
                int st = sc_state(i);
                char row[SHELL_COLS + 1];
                int n = 0;
                const char *pre = "SERVICE_NAME: ";
                for (int j = 0; pre[j] && n < SHELL_COLS; j++) row[n++] = pre[j];
                for (int j = 0; svc[i][j] && n < SHELL_COLS; j++) row[n++] = svc[i][j];
                row[n] = '\0';
                put_line(row);
                put_line("        TYPE : SOUS-SYSTEME NOYAU WINCLONE");
                put_line(st ? "        STATE : 4  RUNNING"
                            : "        STATE : 1  STOPPED");
                serial_write("shell: sc query ");
                serial_write(svc[i]);
                serial_write(st ? " state=RUNNING real=1\n" : " state=STOPPED real=1\n");
                shell_set_errorlevel(0);
                return;
            }
        }
        put_line("SC: LE SERVICE SPECIFIE N'EXISTE PAS (1060).");
        serial_write("shell: sc query missing name=");
        serial_write(name);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    if (ci_equal(op, "start") || ci_equal(op, "stop")) {
        put_line("SC: AUCUN GESTIONNAIRE DE SERVICES - ETAT INCHANGE.");
        serial_write("shell: sc refuse ");
        serial_write(op);
        serial_write(" ");
        serial_write(name);
        serial_write(" no-manager\n");
        shell_set_errorlevel(1);
        return;
    }
    put_line("SC: COMMANDE NON PRISE EN CHARGE - UTILISER QUERY.");
    serial_write("shell: sc unsupported real=1\n");
    shell_set_errorlevel(1);
}

#define TASK_MAX 8
#define TASK_HIVE "/schtasks.hive"
static char task_name[TASK_MAX][24];
static char task_cmd[TASK_MAX][160];
static int task_count;
static int task_loaded;
static int task_lookup(const char *name)
{
    for (int i = 0; i < task_count; i++)
        if (ci_equal(task_name[i], name)) return i;
    return -1;
}
static void task_save(void)
{
    int fd = vfs_open_flags(TASK_HIVE, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    for (int i = 0; i < task_count; i++) {
        char row[224];
        int n = 0;
        for (int k = 0; task_name[i][k] && n < 70; k++) row[n++] = task_name[i][k];
        row[n++] = '|';
        for (int k = 0; task_cmd[i][k] && n < 200; k++) row[n++] = task_cmd[i][k];
        row[n++] = '\n';
        vfs_write(fd, row, (uint64_t)n);
    }
    vfs_close(fd);
    disk_save();
}
static void task_load(void)
{
    if (task_loaded)
        return;
    task_loaded = 1;
    int fd = vfs_open(TASK_HIVE);
    if (fd < 0)
        return;
    static char buf[2048];
    int got = (int)vfs_read(fd, buf, sizeof buf - 1);
    vfs_close(fd);
    if (got <= 0)
        return;
    buf[got] = '\0';
    int pos = 0;
    while (pos < got && task_count < TASK_MAX) {
        int st = pos;
        while (pos < got && buf[pos] != '\n') pos++;
        int en = pos;
        if (pos < got && buf[pos] == '\n') pos++;
        if (en > st && buf[en - 1] == '\r') en--;
        if (en == st) continue;
        int bar = -1;
        for (int i = st; i < en; i++)
            if (buf[i] == '|') { bar = i; break; }
        if (bar < 0 || bar - st > 23 || en - bar - 1 > 159)
            continue;
        int idx = task_count++;
        int n = 0;
        for (int i = st; i < bar; i++) task_name[idx][n++] = buf[i];
        task_name[idx][n] = '\0';
        n = 0;
        for (int i = bar + 1; i < en; i++) task_cmd[idx][n++] = buf[i];
        task_cmd[idx][n] = '\0';
    }
}
static void cmd_schtasks(int argc, const char *const *argv)
{
    const char *op = argc >= 2 ? argv[1] : "/query";
    const char *name = "";
    const char *tr = "";
    static char trbuf[160];
    for (int i = 2; i < argc; i++) {
        if (ci_equal(argv[i], "/tn") && i + 1 < argc) name = argv[++i];
        else if (ci_equal(argv[i], "/tr") && i + 1 < argc) {
            int tl = 0;
            while (i + 1 < argc) {
                const char *nx = argv[i + 1];
                if (nx[0] == '/' && nx[1] != '\0') break;
                if (tl > 0 && tl < (int)sizeof trbuf - 1) trbuf[tl++] = ' ';
                for (int k = 0; nx[k] && tl < (int)sizeof trbuf - 1; k++)
                    trbuf[tl++] = nx[k];
                i++;
            }
            trbuf[tl] = '\0';
            tr = trbuf;
        }
    }
    task_load();
    if (ci_equal(op, "/query")) {
        put_line("PLANIFICATEUR WINCLONE (TACHES PERSISTANTES /SCHTASKS.HIVE):");
        if (task_count == 0) put_line("AUCUNE TACHE.");
        int shown = 0;
        for (int i = 0; i < task_count; i++) {
            if (name[0] != '\0' && !ci_equal(task_name[i], name))
                continue;
            put_line(task_name[i]);
            serial_write("shell: schtasks query task=");
            serial_write(task_name[i]);
            serial_write(" cmd=");
            serial_write(task_cmd[i]);
            serial_write(" hive=" TASK_HIVE "\n");
            shown++;
        }
        if (name[0] != '\0' && shown == 0) {
            put_line("SCHTASKS /QUERY: TACHE INTROUVABLE.");
            serial_write("shell: schtasks query missing task=");
            serial_write(name);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        serial_write("shell: schtasks query count=");
        serial_write_dec((uint64_t)shown);
        serial_write(" hive=" TASK_HIVE "\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(op, "/create")) {
        if (name[0] == '\0' || tr[0] == '\0') {
            put_line("SCHTASKS /CREATE: /TN ET /TR REQUIS.");
            serial_write("shell: schtasks create refused - missing tn/tr\n");
            shell_set_errorlevel(1);
            return;
        }
        int idx = task_lookup(name);
        if (idx < 0) {
            if (task_count >= TASK_MAX) {
                put_line("SCHTASKS: TABLE PLEINE (8 TACHES).");
                serial_write("shell: schtasks create refused - table full\n");
                shell_set_errorlevel(1);
                return;
            }
            idx = task_count++;
            int n = 0;
            for (; name[n] && n < 23; n++) task_name[idx][n] = name[n];
            task_name[idx][n] = '\0';
        }
        int n = 0;
        for (; tr[n] && n < 159; n++) task_cmd[idx][n] = tr[n];
        task_cmd[idx][n] = '\0';
        task_save();
        put_line("SCHTASKS: TACHE ENREGISTREE DANS LA RUCHE DISQUE.");
        serial_write("shell: schtasks create task=");
        serial_write(name);
        serial_write(" cmd=");
        serial_write(tr);
        serial_write(" hive=" TASK_HIVE "\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(op, "/delete")) {
        int idx = task_lookup(name);
        if (idx < 0) {
            put_line("SCHTASKS /DELETE: TACHE INTROUVABLE.");
            serial_write("shell: schtasks delete missing\n");
            shell_set_errorlevel(1);
            return;
        }
        for (int i = idx; i + 1 < task_count; i++) {
            memcpy(task_name[i], task_name[i + 1], sizeof task_name[i]);
            memcpy(task_cmd[i], task_cmd[i + 1], sizeof task_cmd[i]);
        }
        task_count--;
        task_save();
        put_line("SCHTASKS: TACHE SUPPRIMEE DE LA RUCHE DISQUE.");
        serial_write("shell: schtasks delete task=");
        serial_write(name);
        serial_write(" hive=" TASK_HIVE "\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(op, "/run")) {
        if (name[0] == '\0') {
            put_line("SCHTASKS /RUN: /TN REQUIS.");
            serial_write("shell: schtasks run refused - missing tn\n");
            shell_set_errorlevel(1);
            return;
        }
        int idx = task_lookup(name);
        if (idx < 0) {
            put_line("SCHTASKS /RUN: TACHE INTROUVABLE.");
            serial_write("shell: schtasks run missing task=");
            serial_write(name);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        char tcmd[160];
        int tl = 0;
        for (; task_cmd[idx][tl] && tl < 159; tl++) tcmd[tl] = task_cmd[idx][tl];
        tcmd[tl] = '\0';
        serial_write("shell: schtasks run task=");
        serial_write(name);
        serial_write(" cmd=");
        serial_write(tcmd);
        serial_write(" real=1 hive=" TASK_HIVE "\n");
        put_line("SCHTASKS: EXECUTION REELLE DE LA TACHE PAR LE SHELL.");
        batch_run(tcmd, tl);
        shell_set_errorlevel(last_errorlevel);
        return;
    }
    put_line("SCHTASKS: OPTION NON PRISE EN CHARGE - /QUERY, /CREATE, /DELETE.");
    serial_write("shell: schtasks unsupported\n");
    shell_set_errorlevel(1);
}

#define NET_MAX 16
#define NET_HIVE "/net.hive"
static char net_user[NET_MAX][24];
static char net_pass[NET_MAX][24];
static int net_ucount;
static char net_mem_grp[NET_MAX][20];
static char net_mem_user[NET_MAX][24];
static int net_mcount;
static int net_loaded;

static int net_group_known(const char *g)
{
    return ci_equal(g, "Administrators") || ci_equal(g, "Users") || ci_equal(g, "Guests");
}

static int net_user_lookup(const char *name)
{
    for (int i = 0; i < net_ucount; i++)
        if (ci_equal(net_user[i], name)) return i;
    return -1;
}

static int net_mem_lookup(const char *grp, const char *user)
{
    for (int i = 0; i < net_mcount; i++)
        if (ci_equal(net_mem_grp[i], grp) && ci_equal(net_mem_user[i], user)) return i;
    return -1;
}

static void net_save(void)
{
    int fd = vfs_open_flags(NET_HIVE, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    for (int i = 0; i < net_ucount; i++) {
        char row[96];
        int n = 0;
        row[n++] = 'u'; row[n++] = '|';
        for (int k = 0; net_user[i][k] && n < 70; k++) row[n++] = net_user[i][k];
        row[n++] = '|';
        for (int k = 0; net_pass[i][k] && n < 90; k++) row[n++] = net_pass[i][k];
        row[n++] = '\n';
        vfs_write(fd, row, (uint64_t)n);
    }
    for (int i = 0; i < net_mcount; i++) {
        char row[96];
        int n = 0;
        row[n++] = 'm'; row[n++] = '|';
        for (int k = 0; net_mem_grp[i][k] && n < 70; k++) row[n++] = net_mem_grp[i][k];
        row[n++] = '|';
        for (int k = 0; net_mem_user[i][k] && n < 90; k++) row[n++] = net_mem_user[i][k];
        row[n++] = '\n';
        vfs_write(fd, row, (uint64_t)n);
    }
    vfs_close(fd);
    disk_save();
}

static void net_load(void)
{
    if (net_loaded)
        return;
    net_loaded = 1;
    int fd = vfs_open(NET_HIVE);
    if (fd < 0)
        return;
    static char buf[2048];
    int got = (int)vfs_read(fd, buf, sizeof buf - 1);
    vfs_close(fd);
    if (got <= 0)
        return;
    buf[got] = '\0';
    int pos = 0;
    while (pos < got) {
        int st = pos;
        while (pos < got && buf[pos] != '\n') pos++;
        int en = pos;
        if (pos < got && buf[pos] == '\n') pos++;
        if (en > st && buf[en - 1] == '\r') en--;
        if (en - st < 4) continue;
        int p1 = -1;
        for (int i = st + 2; i < en; i++) {
            if (buf[i] == '|') { p1 = i; break; }
        }
        if (buf[st + 1] != '|' || p1 < 0) continue;
        int alen = p1 - (st + 2);
        int blen = en - p1 - 1;
        if (alen <= 0 || alen > 23 || blen <= 0 || blen > 23) continue;
        if (buf[st] == 'u' && net_ucount < NET_MAX) {
            int idx = net_ucount++;
            for (int i = 0; i < alen; i++) net_user[idx][i] = buf[st + 2 + i];
            net_user[idx][alen] = '\0';
            for (int i = 0; i < blen; i++) net_pass[idx][i] = buf[p1 + 1 + i];
            net_pass[idx][blen] = '\0';
        } else if (buf[st] == 'm' && net_mcount < NET_MAX) {
            int idx = net_mcount++;
            for (int i = 0; i < alen; i++) net_mem_grp[idx][i] = buf[st + 2 + i];
            net_mem_grp[idx][alen] = '\0';
            for (int i = 0; i < blen; i++) net_mem_user[idx][i] = buf[p1 + 1 + i];
            net_mem_user[idx][blen] = '\0';
        }
    }
}

static void cmd_net(int argc, const char *const *argv)
{
    const char *sub = argc >= 2 ? argv[1] : "";
    net_load();
    if (ci_equal(sub, "user")) {
        if (argc < 3) {
            put_line("NET: COMPTES LOCAUX WINCLONE (TABLE PERSISTANTE /NET.HIVE).");
            put_line("COMPTES LOCAUX : root, user (VFS /etc/accounts).");
            serial_write("shell: net user simulate local-accounts\n");
            for (int i = 0; i < net_ucount; i++) {
                put_line(net_user[i]);
                serial_write("shell: net user account name=");
                serial_write(net_user[i]);
                serial_write(" hive=" NET_HIVE "\n");
            }
            serial_write("shell: net user list count=");
            serial_write_dec((uint64_t)net_ucount);
            serial_write(" hive=" NET_HIVE "\n");
            shell_set_errorlevel(0);
            return;
        }
        const char *name = argv[2];
        int add = 0, del = 0;
        for (int i = 3; i < argc; i++) {
            if (ci_equal(argv[i], "/add")) add = 1;
            else if (ci_equal(argv[i], "/delete")) del = 1;
        }
        if (add) {
            const char *pw = (argc >= 4 && argv[3][0] != '/') ? argv[3] : "";
            int idx = net_user_lookup(name);
            if (idx < 0) {
                if (net_ucount >= NET_MAX) {
                    put_line("NET USER: TABLE PLEINE.");
                    serial_write("shell: net user add refused - table full\n");
                    shell_set_errorlevel(1);
                    return;
                }
                idx = net_ucount++;
                int n = 0;
                for (; name[n] && n < 23; n++) net_user[idx][n] = name[n];
                net_user[idx][n] = '\0';
            }
            int n = 0;
            for (; pw[n] && n < 23; n++) net_pass[idx][n] = pw[n];
            net_pass[idx][n] = '\0';
            net_save();
            put_line("COMMANDE REUSSIE.");
            serial_write("shell: net user add name=");
            serial_write(name);
            serial_write(" hive=" NET_HIVE "\n");
            shell_set_errorlevel(0);
            return;
        }
        if (del) {
            int idx = net_user_lookup(name);
            if (idx < 0) {
                put_line("NET USER: COMPTE INTROUVABLE.");
                serial_write("shell: net user delete missing name=");
                serial_write(name);
                serial_write("\n");
                shell_set_errorlevel(1);
                return;
            }
            for (int i = idx; i + 1 < net_ucount; i++) {
                memcpy(net_user[i], net_user[i + 1], sizeof net_user[i]);
                memcpy(net_pass[i], net_pass[i + 1], sizeof net_pass[i]);
            }
            net_ucount--;
            for (int i = 0; i < net_mcount; ) {
                if (ci_equal(net_mem_user[i], name)) {
                    for (int k = i; k + 1 < net_mcount; k++) {
                        memcpy(net_mem_grp[k], net_mem_grp[k + 1], sizeof net_mem_grp[k]);
                        memcpy(net_mem_user[k], net_mem_user[k + 1], sizeof net_mem_user[k]);
                    }
                    net_mcount--;
                } else i++;
            }
            net_save();
            put_line("COMMANDE REUSSIE.");
            serial_write("shell: net user delete name=");
            serial_write(name);
            serial_write(" hive=" NET_HIVE "\n");
            shell_set_errorlevel(0);
            return;
        }
        int idx = net_user_lookup(name);
        if (idx < 0) {
            put_line("NET USER: COMPTE INTROUVABLE.");
            serial_write("shell: net user query missing name=");
            serial_write(name);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        put_line(name);
        put_line("Le mot de passe est enregistre dans la table simulee.");
        serial_write("shell: net user query name=");
        serial_write(name);
        serial_write(" hive=" NET_HIVE "\n");
        shell_set_errorlevel(0);
        return;
    }
    if (ci_equal(sub, "localgroup")) {
        if (argc < 3) {
            put_line("GROUPES LOCAUX WINCLONE : Administrators, Users, Guests.");
            for (int g = 0; g < 3; g++) {
                const char *gn = g == 0 ? "Administrators" : (g == 1 ? "Users" : "Guests");
                serial_write("shell: net localgroup list group=");
                serial_write(gn);
                serial_write(" hive=" NET_HIVE "\n");
            }
            shell_set_errorlevel(0);
            return;
        }
        const char *grp = argv[2];
        if (!net_group_known(grp)) {
            put_line("NET LOCALGROUP: GROUPE INTROUVABLE.");
            serial_write("shell: net localgroup missing group=");
            serial_write(grp);
            serial_write("\n");
            shell_set_errorlevel(1);
            return;
        }
        const char *user = (argc >= 4 && argv[3][0] != '/') ? argv[3] : NULL;
        int add = 0, del = 0;
        for (int i = 3; i < argc; i++) {
            if (ci_equal(argv[i], "/add")) add = 1;
            else if (ci_equal(argv[i], "/delete")) del = 1;
        }
        if (add || del) {
            if (user == NULL) {
                put_line("NET LOCALGROUP: NOM D'UTILISATEUR REQUIS.");
                shell_set_errorlevel(1);
                return;
            }
            if (add) {
                if (net_user_lookup(user) < 0) {
                    put_line("NET LOCALGROUP: COMPTE INTROUVABLE.");
                    serial_write("shell: net localgroup add refused - no user\n");
                    shell_set_errorlevel(1);
                    return;
                }
                if (net_mem_lookup(grp, user) < 0) {
                    if (net_mcount >= NET_MAX) {
                        put_line("NET LOCALGROUP: TABLE PLEINE.");
                        shell_set_errorlevel(1);
                        return;
                    }
                    int idx = net_mcount++;
                    int n = 0;
                    for (; grp[n] && n < 19; n++) net_mem_grp[idx][n] = grp[n];
                    net_mem_grp[idx][n] = '\0';
                    n = 0;
                    for (; user[n] && n < 23; n++) net_mem_user[idx][n] = user[n];
                    net_mem_user[idx][n] = '\0';
                }
                net_save();
                put_line("COMMANDE REUSSIE.");
                serial_write("shell: net localgroup add group=");
                serial_write(grp);
                serial_write(" user=");
                serial_write(user);
                serial_write(" hive=" NET_HIVE "\n");
                shell_set_errorlevel(0);
                return;
            }
            int idx = net_mem_lookup(grp, user);
            if (idx < 0) {
                put_line("NET LOCALGROUP: MEMBRE INTROUVABLE.");
                serial_write("shell: net localgroup delete missing\n");
                shell_set_errorlevel(1);
                return;
            }
            for (int i = idx; i + 1 < net_mcount; i++) {
                memcpy(net_mem_grp[i], net_mem_grp[i + 1], sizeof net_mem_grp[i]);
                memcpy(net_mem_user[i], net_mem_user[i + 1], sizeof net_mem_user[i]);
            }
            net_mcount--;
            net_save();
            put_line("COMMANDE REUSSIE.");
            serial_write("shell: net localgroup delete group=");
            serial_write(grp);
            serial_write(" user=");
            serial_write(user);
            serial_write(" hive=" NET_HIVE "\n");
            shell_set_errorlevel(0);
            return;
        }
        put_line(grp);
        int found = 0;
        for (int i = 0; i < net_mcount; i++) {
            if (!ci_equal(net_mem_grp[i], grp)) continue;
            put_line(net_mem_user[i]);
            found++;
        }
        serial_write("shell: net localgroup query group=");
        serial_write(grp);
        serial_write(" members=");
        serial_write_dec((uint64_t)found);
        serial_write(" hive=" NET_HIVE "\n");
        shell_set_errorlevel(0);
        return;
    }
    put_line("NET: SIMULATION LOCALE (PAS DE DOMAINE NI DE PARTAGE WINDOWS).");
    if (ci_equal(sub, "start")) {
        put_line("SERVICES ACTIFS : AudioSrv, Dhcp, WindCloneFS, WindMgr.");
        serial_write("shell: net start simulate list\n");
    } else if (ci_equal(sub, "stop")) {
        put_line("NET STOP: SIMULATION - AUCUN SERVICE ARRETE.");
        serial_write("shell: net stop simulate no-op\n");
        shell_set_errorlevel(1);
        return;
    } else if (ci_equal(sub, "view") || ci_equal(sub, "share")) {
        put_line("AUCUN PARTAGE RESEAU (NET VIEW/SHARE NON IMPLEMENTE).");
        serial_write("shell: net share-view simulate empty\n");
        shell_set_errorlevel(1);
        return;
    } else {
        put_line("NET: SOUS-COMMANDES : USER, LOCALGROUP, START, STOP, VIEW, SHARE.");
        serial_write("shell: net unsupported simulate\n");
        shell_set_errorlevel(1);
        return;
    }
    shell_set_errorlevel(0);
}

static void cmd_chkdsk(int argc, const char *const *argv)
{
    (void)argc; (void)argv;
    put_line("CHKDSK: MODE LECTURE SEULE - AUCUNE ECRITURE, AUCUNE REPARATION.");
    put_line("CHKDSK: LE VFS WINCLONE EST EN RAM, AUCUN BLOC DISQUE VERIFIE.");
    if (vfs_exists("/")) {
        put_line("VOLUME / ACCESSIBLE : OK");
        serial_write("shell: chkdsk readonly vfs-root=ok disk-blocks=not-checked\n");
        shell_set_errorlevel(0);
    } else {
        put_line("VOLUME / INACCESSIBLE.");
        serial_write("shell: chkdsk readonly vfs-root=missing\n");
        shell_set_errorlevel(1);
    }
}

static void cmd_dns(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: DNS <NOM>");
        return;
    }
    if (!net_resolved()) {
        put_line("DNS: PAS DE PASSERELLE RESOLUE");
        return;
    }
    if (!dns_resolve(argv[1])) {
        put_line("DNS: RESOLUTION DEJA EN COURS");
        return;
    }
    put_line("DNS: RESOLUTION EN COURS - VOIR LE JOURNAL SERIE");
}

static void cmd_beep(int argc, const char *const *argv)
{
    unsigned hz = 440, ms = 300;
    int v;
    if (argc > 1 && shell_parse_int(argv[1], &v) == 0 && v > 0)
        hz = (unsigned)v;
    if (argc > 2 && shell_parse_int(argv[2], &v) == 0 && v > 0)
        ms = (unsigned)v;
    if (!audio_present()) {
        put_line(tr("beep_aucune_carte_sonore_sb16_detectee"));
        serial_write("shell: beep refused - audio absent\n");
        shell_set_errorlevel(1);
        return;
    }
    if (audio_beep(hz, ms) != 0) {
        put_line("BEEP: ECHEC DU PILOTE AUDIO.");
        shell_set_errorlevel(1);
        return;
    }
    put_line("BEEP: OK");
    serial_write("shell: beep ok ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms\n");
    shell_set_errorlevel(0);
}

static int do_setlocal(const char *work, const char *who)
{
    if (!is_word(work, "setlocal"))
        return 0;
    env_push(who);
    /* SETLOCAL ENABLEDELAYEDEXPANSION / DISABLEDELAYEDEXPANSION */
    for (const char *p = work + 8; *p != '\0'; ) {
        while (*p == ' ' || *p == '\t') p++;
        const char *s = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;
        int n = (int)(p - s);
        const char *en = "enabledelayedexpansion";
        const char *dis = "disabledelayedexpansion";
        const char *ex = "enableextensions";
        const char *dx = "disableextensions";
        int ok_en = (n == 22), ok_dis = (n == 23);
        int ok_ex = (n == 16), ok_dx = (n == 17);
        for (int i = 0; i < n; i++) {
            if (ok_en && upper(s[i]) != upper(en[i])) ok_en = 0;
            if (ok_dis && upper(s[i]) != upper(dis[i])) ok_dis = 0;
            if (ok_ex && upper(s[i]) != upper(ex[i])) ok_ex = 0;
            if (ok_dx && upper(s[i]) != upper(dx[i])) ok_dx = 0;
        }
        if (ok_en) { delayed_expand = 1; serial_write("shell: delayed expansion on\n"); }
        else if (ok_dis) { delayed_expand = 0; serial_write("shell: delayed expansion off\n"); }
        else if (ok_ex) serial_write("shell: setlocal extensions on\n");
        else if (ok_dx) serial_write("shell: setlocal extensions off\n");
    }
    return 1;
}

static int do_endlocal(const char *work, const char *who)
{
    if (!is_word(work, "endlocal"))
        return 0;
    env_pop(who);
    return 1;
}

/* --- PowerShell ---------------------------------------------------------
 * A real second interpreter, not a program called `powershell` that prints a
 * banner. It shares the VFS, the process launcher and the environment with cmd;
 * its pipeline is line-oriented text because a Ring-3 object system would be a
 * much larger promise. A row can carry `Mode Length Name` and the next cmdlet
 * filters that row; the limitation is stated here and in `Get-Help`, not hidden.
 *
 * cmdlets implemented: Get-ChildItem, Get-Process, Set-Location, Get-Location,
 * New-Item, Remove-Item, Copy-Item, Move-Item, Get-Content, Set-Content,
 * Write-Output, Where-Object, Select-Object -First, Sort-Object, Measure-Object.
 * Aliases (gci/ls/dir, cd/sl, pwd/gl, cat/gc, rm/ri, cp/ci, mv/mi, ni, ps/gps,
 * echo) behave like the PowerShell aliases users already know. */
#define PS_ROWS 32
#define PS_COL  100

struct ps_rows {
    int  n;
    char row[PS_ROWS][PS_COL];
};

static struct ps_rows ps_a, ps_b;
static void ps_error(const char *msg);

static void ps_add(struct ps_rows *r, const char *s)
{
    if (r->n >= PS_ROWS)
        return;
    int n = 0;
    while (s[n] != '\0' && n < PS_COL - 1) {
        r->row[r->n][n] = s[n];
        n++;
    }
    r->row[r->n][n] = '\0';
    r->n++;
}

static void ps_add_size(struct ps_rows *r, const char *mode,
                        unsigned long size, const char *name)
{
    char row[PS_COL];
    int n = 0;
    for (int i = 0; mode[i] != '\0' && n < PS_COL - 1; i++)
        row[n++] = mode[i];
    row[n++] = ' ';
    char d[24];
    int m = 0;
    if (size == 0)
        d[m++] = '0';
    while (size > 0) {
        d[m++] = (char)('0' + size % 10);
        size /= 10;
    }
    for (int i = 0; i < 10 - m && n < PS_COL - 1; i++)
        row[n++] = ' ';
    while (m > 0 && n < PS_COL - 1)
        row[n++] = d[--m];
    row[n++] = ' ';
    for (int i = 0; name[i] != '\0' && n < PS_COL - 1; i++)
        row[n++] = name[i];
    row[n] = '\0';
    ps_add(r, row);
}

static int ps_ci(const char *a, const char *b)
{
    return ci_equal(a, b);
}

static int ps_wild(const char *pat, const char *s)
{
    while (*pat != '\0') {
        if (*pat == '*') {
            pat++;
            if (*pat == '\0')
                return 1;
            while (*s != '\0') {
                if (ps_wild(pat, s))
                    return 1;
                s++;
            }
            return ps_wild(pat, s);
        }
        if (*pat == '?') {
            if (*s == '\0')
                return 0;
            pat++;
            s++;
            continue;
        }
        if (upper(*pat) != upper(*s))
            return 0;
        pat++;
        s++;
    }
    return *s == '\0';
}

static void ps_trim(char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    int lead = 0;
    while (s[lead] == ' ' || s[lead] == '\t')
        lead++;
    if (lead > 0) {
        int i = 0;
        while (s[lead + i] != '\0')
            s[i] = s[lead + i], i++;
        s[i] = '\0';
    }
}

/* Tokenise one pipeline stage, honouring single and double quotes. The quotes
 * are removed from the token; a stage buffer is rewritten in place, and the
 * caller never needs it after the stage has run. */
static int ps_words(char *s, const char *w[], int max)
{
    int n = 0;
    while (*s != '\0' && n < max) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '\0')
            break;
        if (*s == '"' || *s == '\'') {
            char q = *s++;
            w[n++] = s;
            while (*s != '\0' && *s != q)
                s++;
            if (*s == q)
                *s++ = '\0';
            continue;
        }
        w[n++] = s;
        while (*s != '\0' && *s != ' ' && *s != '\t')
            s++;
        if (*s != '\0')
            *s++ = '\0';
    }
    return n;
}

static const char *ps_arg(const char *const *w, int n, const char *opt)
{
    for (int i = 1; i < n; i++) {
        if (ps_ci(w[i], opt)) {
            if (i + 1 < n)
                return w[i + 1];
            return NULL;
        }
        int k = 0;
        while (opt[k] != '\0' && w[i][k] != '\0' && w[i][k] == opt[k])
            k++;
        if (opt[k] == '\0' && w[i][k] == ':')
            return w[i] + k + 1;
    }
    return NULL;
}

static int ps_has(const char *const *w, int n, const char *opt)
{
    for (int i = 1; i < n; i++)
        if (ps_ci(w[i], opt))
            return 1;
    return 0;
}

static int ps_join(const char *const *w, int start, int n, char *out, int cap)
{
    int o = 0;
    for (int i = start; i < n; i++) {
        if (i > start && o < cap - 1)
            out[o++] = ' ';
        for (int k = 0; w[i][k] != '\0' && o < cap - 1; k++)
            out[o++] = w[i][k];
    }
    out[o] = '\0';
    return o;
}

static void ps_print(const struct ps_rows *r)
{
    for (int i = 0; i < r->n; i++) {
        put_line(r->row[i]);
        /* The screen is the user's view; the serial line is what the smoke
         * test greps. Both carry the same object row. */
        serial_write("shell: powershell out ");
        serial_write(r->row[i]);
        serial_write("\n");
    }
}

static int ps_get_location(void)
{
    char here[96];
    shell_cwd_text(here, sizeof here);
    ps_add(&ps_b, here);
    return 0;
}

static int ps_set_location(const char *path)
{
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0 || !shell_is_dir(abs)) {
        ps_error("Set-Location: chemin introuvable.");
        serial_write("shell: powershell Set-Location refused\n");
        return 1;
    }
    int n = 0;
    while (abs[n] != '\0' && n < SHELL_CWD_MAX - 1)
        shell_cwd[n] = abs[n], n++;
    shell_cwd[n] = '\0';
    char shown[96];
    shell_cwd_text(shown, sizeof shown);
    put_line(shown);
    serial_write("shell: powershell Set-Location ");
    serial_write(shown);
    serial_write("\n");
    return 0;
}

static int ps_get_child(const char *const *w, int n, struct ps_rows *out)
{
    char path[96];
    const char *arg = ps_arg(w, n, "-Path");
    if (arg == NULL) {
        for (int i = 1; i < n; i++) {
            if (w[i][0] != '-') {
                arg = w[i];
                break;
            }
        }
    }
    if (shell_path(arg, path, sizeof path) != 0) {
        ps_error("Get-ChildItem: chemin invalide.");
        return 1;
    }
    if (!shell_is_dir(path)) {
        if (!vfs_exists(path)) {
            ps_error("Get-ChildItem: chemin introuvable.");
            return 1;
        }
        int fd = vfs_open(path);
        unsigned long sz = 0;
        if (fd >= 0) {
            int64_t got = vfs_size(fd);
            if (got > 0)
                sz = (unsigned long)got;
            vfs_close(fd);
        }
        ps_add_size(out, "-a----", sz, shell_base(path));
        serial_write("shell: powershell Get-ChildItem file rows 1\n");
        return 0;
    }

    int names_only = ps_has(w, n, "-Name");
    int recurse = ps_has(w, n, "-Recurse");
    int only_files = ps_has(w, n, "-File");
    int only_dirs = ps_has(w, n, "-Directory");
    int plen = 0;
    while (path[plen] != '\0')
        plen++;
    char prefix[128];
    int pn = 0;
    for (int i = 0; i < plen && pn < 120; i++)
        prefix[pn++] = path[i];
    if (pn > 0 && prefix[pn - 1] == '/')
        pn--;
    prefix[pn++] = '/';
    prefix[pn] = '\0';

    struct wc_dirent de;
    int rows = 0;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        const char *rest;
        if (plen == 0) {
            rest = de.name;
        } else {
            if (de.namelen <= (uint64_t)plen + 1)
                continue;
            int hit = 1;
            for (int k = 0; k < pn; k++)
                if (de.name[k] != prefix[k]) { hit = 0; break; }
            if (!hit)
                continue;
            rest = de.name + pn;
        }
        if (*rest == '\0')
            continue;
        int nested = 0;
        for (const char *q = rest; *q != '\0'; q++)
            if (*q == '/') { nested = 1; break; }
        if (nested && !recurse)
            continue;
        int isdir = (de.flags & WC_ENTRY_DIR) != 0;
        if (only_files && isdir)
            continue;
        if (only_dirs && !isdir)
            continue;
        if (names_only)
            ps_add(out, rest);
        else
            ps_add_size(out, isdir ? "d-----" : "-a----",
                        isdir ? 0 : (unsigned long)de.size, rest);
        rows++;
        (void)rows;
    }
    serial_write("shell: powershell Get-ChildItem ");
    serial_write(path[0] != '\0' ? path : ".");
    serial_write(" rows ");
    serial_write_dec((uint64_t)out->n);
    serial_write("\n");
    return 0;
}

static int ps_get_process(const char *const *w, int n, struct ps_rows *out)
{
    char row[PS_COL];
    struct proc_info list[PROC_MAX];
    int count = proc_list(list, PROC_MAX);
    const char *prefix = "0 0 0 0 0.00 ";
    const char *name = ps_arg(w, n, "-Name");
    const char *idf = ps_arg(w, n, "-Id");
    if (name == NULL && idf == NULL) {
        for (int i = 1; i < n; i++) {
            if (w[i][0] != '-') {
                name = w[i];
                break;
            }
        }
    }

    for (int i = 0; i < count; i++) {
        const char *nm = list[i].name;
        if (strcmp(nm, "shell") == 0)
            nm = "windclone-shell";
        if (name != NULL && !ps_wild(name, nm) && !ps_ci(name, nm))
            continue;
        if (idf != NULL && list[i].pid != (int)shell_ulong(idf))
            continue;
        int at = 0;
        for (const char *pre = prefix; *pre != '\0' && at < PS_COL - 1; pre++)
            row[at++] = *pre;
        at = dec_into(row, at, (unsigned long)list[i].pid, PS_COL);
        if (at < PS_COL - 2) {
            row[at++] = ' ';
            row[at++] = '0';
        }
        if (at < PS_COL - 2) {
            row[at++] = ' ';
        }
        for (int k = 0; nm[k] != '\0' && at < PS_COL - 1; k++)
            row[at++] = nm[k];
        row[at] = '\0';
        ps_add(out, row);
    }
    serial_write("shell: powershell Get-Process rows ");
    serial_write_dec((uint64_t)out->n);
    serial_write("\n");
    return 0;
}

/* --- PowerShell property helpers --------------------------------------- */
static int ps_is_num(const char *s)
{
    if (s == NULL || *s == '\0')
        return 0;
    if (*s == '-' || *s == '+')
        s++;
    int digits = 0, dot = 0;
    while (*s != '\0') {
        if (*s >= '0' && *s <= '9') digits = 1;
        else if (*s == '.' && !dot) dot = 1;
        else return 0;
        s++;
    }
    return digits;
}

static long long ps_num(const char *s)
{
    long long sign = 1;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    long long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v * sign;
}

/* Whitespace token `idx` of a row (0-based); returns length or -1. */
static int ps_token(const char *row, int idx, char *out, int cap)
{
    int cur = 0, o = 0;
    const char *p = row;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        if (cur == idx) {
            while (*p != '\0' && *p != ' ' && *p != '\t' && o < cap - 1)
                out[o++] = *p++;
            out[o] = '\0';
            return o;
        }
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;
        cur++;
    }
    if (cap > 0) out[0] = '\0';
    return -1;
}

static int ps_count_tokens(const char *row)
{
    int n = 0;
    const char *p = row;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        n++;
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;
    }
    return n;
}

static void ps_last_token(const char *row, char *out, int cap)
{
    const char *last = row;
    for (const char *p = row; *p != '\0'; p++)
        if (*p == ' ' || *p == '\t') {
            const char *q = p;
            while (*q == ' ' || *q == '\t') q++;
            if (*q != '\0') last = q;
        }
    int o = 0;
    while (*last != '\0' && *last != ' ' && *last != '\t' && o < cap - 1)
        out[o++] = *last++;
    out[o] = '\0';
}

/* Read a named property from one text row. Process rows carry PID in the
 * sixth column (`0 0 0 0 0.00 PID 0 name`), child rows carry size in the
 * second column (`-a---- size name`), and projected rows are `Key=value`. */
static int ps_prop_value(const char *row, const char *prop, char *out, int cap)
{
    if (cap < 2) return 0;
    out[0] = '\0';
    if (row == NULL || prop == NULL || prop[0] == '\0')
        return 0;
    /* Projected row: look for a matching Key=Value token first. */
    {
        int nt = ps_count_tokens(row);
        for (int i = 0; i < nt; i++) {
            char tok[PS_COL];
            ps_token(row, i, tok, (int)sizeof tok);
            int eq = -1;
            for (int k = 0; tok[k] != '\0'; k++)
                if (tok[k] == '=') { eq = k; break; }
            if (eq > 0) {
                char key[32];
                int kn = eq < 31 ? eq : 31;
                for (int k = 0; k < kn; k++) key[k] = tok[k];
                key[kn] = '\0';
                if (ps_ci(key, prop)) {
                    int o = 0;
                    for (int k = eq + 1; tok[k] != '\0' && o < cap - 1; k++)
                        out[o++] = tok[k];
                    out[o] = '\0';
                    return o > 0;
                }
            }
        }
    }
    if (ps_ci(prop, "Name") || ps_ci(prop, "ProcessName") ||
        ps_ci(prop, "FullName")) {
        ps_last_token(row, out, cap);
        return out[0] != '\0';
    }
    int nt = ps_count_tokens(row);
    if (ps_ci(prop, "Id") || ps_ci(prop, "PID")) {
        if (nt >= 8) {
            ps_token(row, 5, out, cap);
            return out[0] != '\0';
        }
        for (int i = 0; i < nt; i++) {
            char tok[PS_COL];
            ps_token(row, i, tok, (int)sizeof tok);
            if (ps_is_num(tok)) {
                int o = 0;
                for (int k = 0; tok[k] != '\0' && o < cap - 1; k++)
                    out[o++] = tok[k];
                out[o] = '\0';
                return 1;
            }
        }
        return 0;
    }
    if (ps_ci(prop, "Length") || ps_ci(prop, "Size")) {
        for (int i = 0; i < nt; i++) {
            char tok[PS_COL];
            ps_token(row, i, tok, (int)sizeof tok);
            if (ps_is_num(tok) && !(ps_ci(tok, "0.00"))) {
                int o = 0;
                for (int k = 0; tok[k] != '\0' && o < cap - 1; k++)
                    out[o++] = tok[k];
                out[o] = '\0';
                return 1;
            }
        }
        return 0;
    }
    /* Unknown property: try the last token so the caller gets something
     * useful rather than an empty row. */
    ps_last_token(row, out, cap);
    return out[0] != '\0';
}

static void ps_put_ll(char *row, int *at, long long v, int cap)
{
    if (v < 0) {
        if (*at < cap - 1) row[(*at)++] = '-';
        v = -v;
    }
    *at = dec_into(row, *at, (unsigned long)v, cap);
}

static void ps_add_ll(struct ps_rows *out, const char *label, long long v)
{
    char row[PS_COL];
    int at = 0;
    for (const char *p = label; *p != '\0' && at < PS_COL - 1; p++)
        row[at++] = *p;
    ps_put_ll(row, &at, v, PS_COL);
    row[at] = '\0';
    ps_add(out, row);
}

static int ps_stop_pid(int pid)
{
    if (pid <= 0) {
        ps_error("Stop-Process: PID invalide.");
        serial_write("shell: powershell Stop-Process failed pid\n");
        return 1;
    }
    if (pid == proc_shell_pid()) {
        ps_error("Stop-Process: le shell ne peut pas etre arrete.");
        serial_write("shell: powershell Stop-Process failed shell\n");
        return 1;
    }
    if (!proc_pid_live(pid)) {
        ps_error("Stop-Process: aucun processus a ce PID.");
        serial_write("shell: powershell Stop-Process failed absent\n");
        return 1;
    }
    int r = proc_kill_kernel(pid, "shell");
    if (r == 0) {
        serial_write("shell: powershell Stop-Process ");
        serial_write_dec((uint64_t)pid);
        serial_write("\n");
        return 0;
    }
    ps_error("Stop-Process: refus.");
    serial_write("shell: powershell Stop-Process failed rc ");
    serial_write_signed((int64_t)r);
    serial_write("\n");
    return 1;
}

static int ps_stop_process(const char *const *w, int n,
                           struct ps_rows *in, struct ps_rows *out)
{
    (void)out;
    const char *idarg = ps_arg(w, n, "-Id");
    const char *name = ps_arg(w, n, "-Name");
    if (idarg != NULL)
        return ps_stop_pid((int)shell_ulong(idarg));
    if (name != NULL) {
        struct proc_info list[PROC_MAX];
        int count = proc_list(list, PROC_MAX);
        int matched = 0, failed = 0;
        for (int i = 0; i < count; i++) {
            const char *nm = list[i].name;
            if (strcmp(nm, "shell") == 0)
                nm = "windclone-shell";
            if (!ps_wild(name, nm) && !ps_ci(name, nm))
                continue;
            matched++;
            if (ps_stop_pid(list[i].pid) != 0)
                failed = 1;
        }
        if (matched == 0) {
            ps_error("Stop-Process: aucun processus trouve.");
            serial_write("shell: powershell Stop-Process failed no match\n");
            return 1;
        }
        return failed;
    }
    if (in->n > 0) {
        int any = 0, failed = 0;
        for (int i = 0; i < in->n; i++) {
            char v[PS_COL];
            if (!ps_prop_value(in->row[i], "Id", v, (int)sizeof v) ||
                !ps_is_num(v))
                continue;
            any = 1;
            if (ps_stop_pid((int)ps_num(v)) != 0)
                failed = 1;
        }
        if (any)
            return failed;
    }
    for (int i = 1; i < n; i++) {
        if (w[i][0] >= '0' && w[i][0] <= '9')
            return ps_stop_pid((int)shell_ulong(w[i]));
    }
    ps_error("Stop-Process: -Id ou -Name attendu.");
    serial_write("shell: powershell Stop-Process failed usage\n");
    return 1;
}

static int ps_new_item(const char *const *w, int n)
{
    const char *path = ps_arg(w, n, "-Path");
    const char *name = ps_arg(w, n, "-Name");
    if (path == NULL) {
        for (int i = 1; i < n; i++) {
            if (w[i][0] != '-' && !(i > 1 && ps_ci(w[i - 1], "-ItemType"))) {
                path = w[i];
                break;
            }
        }
    }
    const char *kind = ps_arg(w, n, "-ItemType");
    if (path == NULL && name == NULL) {
        ps_error("New-Item: -Path attendu.");
        return 1;
    }
    char joined[160];
    if (name != NULL) {
        int p = 0;
        if (path != NULL) {
            while (path[p] != '\0' && p < 80)
                joined[p] = path[p], p++;
            if (p > 0 && joined[p - 1] != '/' && joined[p - 1] != '\\' && p < 158)
                joined[p++] = '/';
        }
        for (int i = 0; name[i] != '\0' && p < 158; i++)
            joined[p++] = name[i];
        joined[p] = '\0';
        path = joined;
    }
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0) {
        ps_error("New-Item: chemin invalide.");
        return 1;
    }
    int64_t r;
    if (kind != NULL && (ps_ci(kind, "Directory") || ps_ci(kind, "dossier")))
        r = vfs_mkdir(abs);
    else {
        int fd = vfs_open_flags(abs, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd >= 0)
            vfs_close(fd);
        r = fd >= 0 ? 0 : fd;
    }
    if (r >= 0) {
        put_line("New-Item: cree.");
        serial_write("shell: powershell New-Item ");
        serial_write(abs);
        serial_write("\n");
        return 0;
    }
    ps_error("New-Item: impossible de creer l'element.");
    serial_write("shell: powershell New-Item refused ");
    serial_write_dec((uint64_t)(-r));
    serial_write(" path ");
    serial_write(abs);
    serial_write("\n");
    return 1;
}

static int ps_get_content(const char *const *w, int n, struct ps_rows *out)
{
    const char *path = ps_arg(w, n, "-Path");
    if (path == NULL) {
        for (int i = 1; i < n; i++)
            if (w[i][0] != '-') { path = w[i]; break; }
    }
    if (path == NULL) {
        ps_error("Get-Content: -Path attendu.");
        return 1;
    }
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0) {
        ps_error("Get-Content: chemin invalide.");
        return 1;
    }
    int fd = vfs_open(abs);
    if (fd < 0) {
        ps_error("Get-Content: fichier introuvable.");
        return 1;
    }
    char buf[4096];
    int64_t got = vfs_read(fd, buf, sizeof buf - 1);
    vfs_close(fd);
    if (got < 0)
        return 1;
    buf[got] = '\0';
    int start = 0;
    for (int i = 0; i <= got; i++) {
        if (buf[i] != '\n' && buf[i] != '\0')
            continue;
        if (buf[i] == '\0' && start == i)
            break;                 /* the newline at EOF is not a second row */
        int end = i;
        if (end > start && buf[end - 1] == '\r')
            end--;
        char line[PS_COL];
        int k = 0;
        for (int j = start; j < end && k < PS_COL - 1; j++)
            line[k++] = buf[j];
        line[k] = '\0';
        ps_add(out, line);
        start = i + 1;
        if (buf[i] == '\0')
            break;
    }
    serial_write("shell: powershell Get-Content ");
    serial_write(abs);
    serial_write(" rows ");
    serial_write_dec((uint64_t)out->n);
    serial_write("\n");
    return 0;
}

static int ps_set_content(const char *const *w, int n)
{
    const char *path = ps_arg(w, n, "-Path");
    const char *value = ps_arg(w, n, "-Value");
    if (path == NULL && n >= 3)
        path = w[1];
    if (value == NULL && n >= 3)
        value = w[2];
    if (path == NULL || value == NULL) {
        ps_error("Set-Content: -Path et -Value attendus.");
        return 1;
    }
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0) {
        ps_error("Set-Content: chemin invalide.");
        return 1;
    }
    int fd = vfs_open_flags(abs, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        ps_error("Set-Content: ecriture impossible.");
        return 1;
    }
    int len = 0;
    while (value[len] != '\0')
        len++;
    vfs_write(fd, value, (uint64_t)len);
    vfs_write(fd, "\n", 1);
    vfs_close(fd);
    serial_write("shell: powershell Set-Content ");
    serial_write(abs);
    serial_write("\n");
    return 0;
}

static void ps_error(const char *msg)
{
    uint32_t saved = term_fg_color;
    term_fg_color = 0xFF5555;
    put_line(msg);
    term_fg_color = saved;
}

static int ps_get_service(const char *const *w, int n, struct ps_rows *out)
{
    const char *name = ps_arg(w, n, "-Name");
    if (name == NULL) {
        for (int i = 1; i < n; i++)
            if (w[i][0] != '-' && !(i > 1 && ps_ci(w[i - 1], "-Name"))) {
                name = w[i];
                break;
            }
    }
    static const char *svc_name[] = { "w32time", "Spooler" };
    static const char *svc_disp[] = { "Windows Time", "Print Spooler" };
    ps_add(out, "Status   Name               DisplayName");
    ps_add(out, "------   ----               -----------");
    for (int i = 0; i < 2; i++) {
        if (name != NULL && !ps_wild(name, svc_name[i]) && !ps_ci(name, svc_name[i]))
            continue;
        char row[PS_COL];
        int o = 0;
        const char *pre = "Running  ";
        for (const char *q = pre; *q && o < PS_COL - 1; q++) row[o++] = *q;
        for (const char *q = svc_name[i]; *q && o < 16; q++) row[o++] = *q;
        while (o < 27 && o < PS_COL - 1) row[o++] = ' ';
        for (const char *q = svc_disp[i]; *q && o < PS_COL - 1; q++) row[o++] = *q;
        row[o] = '\0';
        ps_add(out, row);
    }
    serial_write("shell: powershell Get-Service rows ");
    serial_write_dec((uint64_t)out->n);
    serial_write("\n");
    return 0;
}

static int ps_test_path(const char *const *w, int n, struct ps_rows *out)
{
    const char *path = ps_arg(w, n, "-Path");
    if (path == NULL) {
        for (int i = 1; i < n; i++)
            if (w[i][0] != '-') { path = w[i]; break; }
    }
    if (path == NULL) {
        ps_error("Test-Path: -Path attendu.");
        return 1;
    }
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0) {
        ps_error("Test-Path: chemin invalide.");
        return 1;
    }
    int exists = vfs_exists(abs) || shell_is_dir(abs);
    ps_add(out, exists ? "True" : "False");
    serial_write("shell: powershell Test-Path ");
    serial_write(abs);
    serial_write(exists ? " true\n" : " false\n");
    return 0;
}

static int ps_out_file(const char *const *w, int n, struct ps_rows *in)
{
    const char *path = ps_arg(w, n, "-FilePath");
    if (path == NULL) path = ps_arg(w, n, "-Path");
    const char *value = ps_arg(w, n, "-Value");
    if (value == NULL) value = ps_arg(w, n, "-InputObject");
    if (path == NULL) {
        for (int i = 1; i < n; i++)
            if (w[i][0] != '-' && !(i > 1 && ps_ci(w[i - 1], "-Value"))) { path = w[i]; break; }
    }
    if (path == NULL) {
        ps_error("Out-File: -FilePath attendu.");
        return 1;
    }
    char abs[96];
    if (shell_path(path, abs, sizeof abs) != 0) {
        ps_error("Out-File: chemin invalide.");
        return 1;
    }
    int append = ps_has(w, n, "-Append");
    static char content[16384];
    int o = 0;
    if (append) {
        int fd = vfs_open(abs);
        if (fd >= 0) {
            int64_t got = vfs_read(fd, content, sizeof content - 1);
            if (got > 0) o = (int)got;
            vfs_close(fd);
        }
    }
    int rows = 0;
    if (in->n > 0) {
        for (int i = 0; i < in->n; i++) {
            for (int k = 0; in->row[i][k] != '\0' && o < (int)sizeof content - 2; k++)
                content[o++] = in->row[i][k];
            content[o++] = '\n';
            rows++;
        }
    } else if (value != NULL) {
        for (int k = 0; value[k] != '\0' && o < (int)sizeof content - 2; k++)
            content[o++] = value[k];
        content[o++] = '\n';
        rows = 1;
    }
    content[o] = '\0';
    int fd = vfs_open_flags(abs, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        ps_error("Out-File: ecriture impossible.");
        return 1;
    }
    if (o > 0 && vfs_write(fd, content, (uint64_t)o) != o) {
        vfs_close(fd);
        ps_error("Out-File: ecriture incomplete.");
        return 1;
    }
    vfs_close(fd);
    serial_write("shell: powershell Out-File ");
    serial_write(abs);
    serial_write(" rows ");
    serial_write_dec((uint64_t)rows);
    serial_write("\n");
    return 0;
}

static int ps_start_process(const char *const *w, int n)
{
    const char *file = ps_arg(w, n, "-FilePath");
    if (file == NULL) {
        for (int i = 1; i < n; i++)
            if (w[i][0] != '-') { file = w[i]; break; }
    }
    if (file == NULL) {
        ps_error("Start-Process: -FilePath ou nom attendu.");
        return 1;
    }
    const char *use = file;
    for (const char *q = file; *q != '\0'; q++)
        if (*q == '/' || *q == '\\') use = shell_base(file);
    const char *av[8];
    int ac = 0;
    av[ac++] = use;
    for (int i = 1; i < n && ac < 8; i++) {
        if (ps_ci(w[i], "-ArgumentList")) {
            for (int j = i + 1; j < n && ac < 8; j++) {
                if (w[j][0] == '-') break;
                av[ac++] = w[j];
            }
            break;
        }
    }
    serial_write("shell: powershell Start-Process ");
    serial_write(use);
    serial_write("\n");
    int r = launch(ac, av, "running", "from powershell");
    return r == 0 ? 0 : 1;
}

static int ps_run_stage(const char *const *w, int n,
                        struct ps_rows *in, struct ps_rows *out)
{
    if (n == 0)
        return 1;
    out->n = 0;

    if (ps_ci(w[0], "winget") || ps_ci(w[0], "apt")) {
        const char *av[16];
        int ac = 0;
        av[ac++] = ps_ci(w[0], "apt") ? "apt" : "winget";
        for (int i = 1; i < n && ac < 16; i++)
            av[ac++] = w[i];
        serial_write("shell: powershell package manager ");
        serial_write(av[0]);
        serial_write("\n");
        int r = run_unix_program(ac, av, "from powershell");
        return r == 0 ? 0 : 1;
    }
    if (ps_ci(w[0], "Get-ChildItem") || ps_ci(w[0], "gci") ||
        ps_ci(w[0], "ls") || ps_ci(w[0], "dir"))
        return ps_get_child(w, n, out);
    if (ps_ci(w[0], "Get-Process") || ps_ci(w[0], "gps") || ps_ci(w[0], "ps"))
        return ps_get_process(w, n, out);
    if (ps_ci(w[0], "Stop-Process") || ps_ci(w[0], "spps") ||
        ps_ci(w[0], "kill"))
        return ps_stop_process(w, n, in, out);
    if (ps_ci(w[0], "Set-Location") || ps_ci(w[0], "sl") || ps_ci(w[0], "cd")) {
        const char *p = ps_arg(w, n, "-Path");
        if (p == NULL)
            p = n >= 2 ? w[1] : "";
        return ps_set_location(p);
    }
    if (ps_ci(w[0], "Get-Location") || ps_ci(w[0], "gl") || ps_ci(w[0], "pwd"))
        return ps_get_location();
    if (ps_ci(w[0], "New-Item") || ps_ci(w[0], "ni"))
        return ps_new_item(w, n);
    if (ps_ci(w[0], "Get-Content") || ps_ci(w[0], "gc") ||
        ps_ci(w[0], "cat") || ps_ci(w[0], "type"))
        return ps_get_content(w, n, out);
    if (ps_ci(w[0], "Set-Content") || ps_ci(w[0], "sc"))
        return ps_set_content(w, n);
    if (ps_ci(w[0], "Write-Output") || ps_ci(w[0], "echo") ||
        ps_ci(w[0], "write")) {
        char line[PS_COL];
        ps_join(w, 1, n, line, sizeof line);
        ps_add(out, line);
        return 0;
    }

    if (ps_ci(w[0], "Write-Host")) {
        char line[PS_COL];
        ps_join(w, 1, n, line, sizeof line);
        ps_add(out, line);
        return 0;
    }
    if (ps_ci(w[0], "Get-Service") || ps_ci(w[0], "gsv"))
        return ps_get_service(w, n, out);
    if (ps_ci(w[0], "Test-Path")) {
        return ps_test_path(w, n, out);
    }
    if (ps_ci(w[0], "Out-File")) {
        return ps_out_file(w, n, in);
    }
    if (ps_ci(w[0], "Start-Process") || ps_ci(w[0], "saps") ||
        ps_ci(w[0], "start")) {
        return ps_start_process(w, n);
    }
    if (ps_ci(w[0], "Get-Date")) {
        ps_add(out, "Sunday, December 13, 2026 12:00:00");
        return 0;
    }
    if (ps_ci(w[0], "Remove-Item") || ps_ci(w[0], "rm") ||
        ps_ci(w[0], "del") || ps_ci(w[0], "ri")) {
        const char *p = ps_arg(w, n, "-Path");
        if (p == NULL && n >= 2)
            p = w[1];
        if (p == NULL) {
            ps_error("Remove-Item: chemin attendu.");
            return 1;
        }
        char abs[96];
        if (shell_path(p, abs, sizeof abs) != 0) {
            ps_error("Remove-Item: chemin invalide.");
            return 1;
        }
        int64_t r = vfs_remove(abs);
        if (r != 0) {
            ps_error(r == WC_EBUSY ? "Remove-Item: dossier non vide." :
                     "Remove-Item: suppression impossible.");
            return 1;
        }
        serial_write("shell: powershell Remove-Item ");
        serial_write(abs);
        serial_write("\n");
        return 0;
    }
    if (ps_ci(w[0], "Copy-Item") || ps_ci(w[0], "cp") || ps_ci(w[0], "ci")) {
        const char *src = ps_arg(w, n, "-Path");
        const char *dst = ps_arg(w, n, "-Destination");
        if (src == NULL && n >= 2)
            src = w[1];
        if (dst == NULL && n >= 3)
            dst = w[2];
        if (src == NULL || dst == NULL) {
            ps_error("Copy-Item: source et destination attendues.");
            return 1;
        }
        char from[96], to[96];
        if (shell_path(src, from, sizeof from) != 0 ||
            shell_path(dst, to, sizeof to) != 0) {
            ps_error("Copy-Item: chemin invalide.");
            return 1;
        }
        if (shell_is_dir(from) || ps_has(w, n, "-Recurse")) {
            ps_error("Copy-Item: copie recursive non prise en charge ici.");
            return 1;
        }
        if (shell_is_dir(to)) {
            char dirto[128];
            int tn = 0;
            while (to[tn] != '\0' && tn < 110)
                dirto[tn] = to[tn], tn++;
            if (tn > 0 && dirto[tn - 1] != '/')
                dirto[tn++] = '/';
            const char *base = shell_base(from);
            for (int i = 0; base[i] != '\0' && tn < 126; i++)
                dirto[tn++] = base[i];
            dirto[tn] = '\0';
            int k = 0;
            while (dirto[k] != '\0' && k < (int)sizeof to - 1)
                to[k] = dirto[k], k++;
            to[k] = '\0';
        }
        if (shell_copy_file(from, to) != 0) {
            ps_error("Copy-Item: copie impossible.");
            return 1;
        }
        return 0;
    }
    if (ps_ci(w[0], "Move-Item") || ps_ci(w[0], "mv") || ps_ci(w[0], "mi")) {
        const char *src = ps_arg(w, n, "-Path");
        const char *dst = ps_arg(w, n, "-Destination");
        if (src == NULL && n >= 2)
            src = w[1];
        if (dst == NULL && n >= 3)
            dst = w[2];
        if (src == NULL || dst == NULL) {
            ps_error("Move-Item: source et destination attendues.");
            return 1;
        }
        char from[96], to[96];
        if (shell_path(src, from, sizeof from) != 0 ||
            shell_path(dst, to, sizeof to) != 0) {
            ps_error("Move-Item: chemin invalide.");
            return 1;
        }
        if (shell_is_dir(to)) {
            char dirto[128];
            int tn = 0;
            while (to[tn] != '\0' && tn < 110)
                dirto[tn] = to[tn], tn++;
            if (tn > 0 && dirto[tn - 1] != '/')
                dirto[tn++] = '/';
            const char *base = shell_base(from);
            for (int i = 0; base[i] != '\0' && tn < 126; i++)
                dirto[tn++] = base[i];
            dirto[tn] = '\0';
            int k = 0;
            while (dirto[k] != '\0' && k < (int)sizeof to - 1)
                to[k] = dirto[k], k++;
            to[k] = '\0';
        }
        int64_t r = vfs_rename(from, to);
        if (r != 0) {
            ps_error("Move-Item: deplacement impossible.");
            return 1;
        }
        serial_write("shell: powershell Move-Item ");
        serial_write(from);
        serial_write(" -> ");
        serial_write(to);
        serial_write("\n");
        return 0;
    }
    if (ps_ci(w[0], "Where-Object") || ps_ci(w[0], "where") || ps_ci(w[0], "?")) {
        char pat[PS_COL];
        int pn = 0;
        for (int i = 1; i < n; i++) {
            if (ps_ci(w[i], "-like") || ps_ci(w[i], "-match") ||
                ps_ci(w[i], "-eq") || ps_ci(w[i], "-contains"))
                continue;
            char tmp[PS_COL];
            int k = 0;
            int is_prop = 0;
            for (int j = 0; w[i][j] != '\0' && k < PS_COL - 1; j++) {
                char c = w[i][j];
                if (c == '{' || c == '}')
                    continue;
                if (c == '$' || c == '_') {
                    is_prop = 1;
                    continue;
                }
                if (is_prop && c == '.')
                    continue;
                tmp[k++] = c;
            }
            tmp[k] = '\0';
            if (k == 0 || is_prop || ps_ci(tmp, "name") ||
                ps_ci(tmp, "length") || ps_ci(tmp, "id") ||
                ps_ci(tmp, "processname"))
                continue;
            for (int j = 0; j < k && pn < PS_COL - 1; j++)
                pat[pn++] = tmp[j];
            pat[pn] = '\0';
        }
        if (pn == 0)
            return 0;
        for (int i = 0; i < in->n; i++) {
            const char *line = in->row[i];
            int hit = ps_wild(pat, line);
            if (!hit) {
                const char *last = line;
                for (const char *p = line; *p != '\0'; p++)
                    if (*p == ' ')
                        last = p + 1;
                hit = ps_wild(pat, last);
            }
            if (hit)
                ps_add(out, line);
        }
        return 0;
    }
    if (ps_ci(w[0], "Select-Object") || ps_ci(w[0], "select")) {
        const char *first = ps_arg(w, n, "-First");
        const char *last = ps_arg(w, n, "-Last");
        const char *skip = ps_arg(w, n, "-Skip");
        const char *expand = ps_arg(w, n, "-ExpandProperty");
        const char *proparg = ps_arg(w, n, "-Property");
        int start = 0, end = in->n;
        if (skip != NULL) {
            int v = (int)shell_ulong(skip);
            if (v > end) v = end;
            if (v > 0) start = v;
        }
        if (first != NULL) {
            int v = (int)shell_ulong(first);
            if (v < 0) v = 0;
            if (start + v < end) end = start + v;
        }
        if (last != NULL) {
            int v = (int)shell_ulong(last);
            if (v < 0) v = 0;
            int ns = end - v;
            if (ns > start) start = ns;
        }
        char props[8][32];
        int np = 0;
        const char *srcprops = expand != NULL ? expand : proparg;
        if (srcprops != NULL) {
            int pi = 0;
            while (srcprops[pi] != '\0' && np < 8) {
                while (srcprops[pi] == ' ' || srcprops[pi] == ',')
                    pi++;
                if (srcprops[pi] == '\0') break;
                int pl = 0;
                while (srcprops[pi] != '\0' && srcprops[pi] != ',' &&
                       srcprops[pi] != ' ' && pl < 31) {
                    props[np][pl++] = srcprops[pi++];
                }
                props[np][pl] = '\0';
                if (pl > 0) np++;
            }
        }
        for (int i = start; i < end; i++) {
            if (np == 0) {
                ps_add(out, in->row[i]);
                continue;
            }
            if (expand != NULL) {
                char val[PS_COL];
                ps_prop_value(in->row[i], props[0], val, (int)sizeof val);
                ps_add(out, val);
                continue;
            }
            char line[PS_COL];
            int o = 0;
            for (int p = 0; p < np; p++) {
                char val[PS_COL];
                ps_prop_value(in->row[i], props[p], val, (int)sizeof val);
                if (p > 0 && o < PS_COL - 1) line[o++] = ' ';
                for (int k = 0; props[p][k] != '\0' && o < PS_COL - 1; k++)
                    line[o++] = props[p][k];
                if (o < PS_COL - 1) line[o++] = '=';
                for (int k = 0; val[k] != '\0' && o < PS_COL - 1; k++)
                    line[o++] = val[k];
            }
            line[o] = '\0';
            ps_add(out, line);
        }
        serial_write("shell: powershell Select-Object rows ");
        serial_write_dec((uint64_t)out->n);
        serial_write("\n");
        return 0;
    }
    if (ps_ci(w[0], "Sort-Object") || ps_ci(w[0], "sort")) {
        const char *prop = ps_arg(w, n, "-Property");
        if (prop == NULL) {
            for (int i = 1; i < n; i++) {
                if (w[i][0] != '-' &&
                    !(i > 1 && ps_ci(w[i - 1], "-Property"))) {
                    prop = w[i];
                    break;
                }
            }
        }
        int desc = ps_has(w, n, "-Descending");
        for (int i = 0; i < in->n; i++)
            ps_add(out, in->row[i]);
        for (int i = 1; i < out->n; i++) {
            char key[PS_COL];
            memcpy(key, out->row[i], PS_COL);
            int j = i - 1;
            while (j >= 0) {
                char a[PS_COL], b[PS_COL];
                if (prop != NULL) {
                    ps_prop_value(out->row[j], prop, a, (int)sizeof a);
                    ps_prop_value(key, prop, b, (int)sizeof b);
                } else {
                    int al = 0, bl = 0;
                    while (out->row[j][al] && al < PS_COL - 1) { a[al] = out->row[j][al]; al++; }
                    a[al] = '\0';
                    while (key[bl] && bl < PS_COL - 1) { b[bl] = key[bl]; bl++; }
                    b[bl] = '\0';
                }
                int cmp;
                if (ps_is_num(a) && ps_is_num(b)) {
                    long long va = ps_num(a), vb = ps_num(b);
                    cmp = va < vb ? -1 : (va > vb ? 1 : 0);
                } else {
                    cmp = ci_equal(a, b) ? 0 : (strcmp(a, b) > 0 ? 1 : -1);
                }
                if (desc) cmp = -cmp;
                if (cmp <= 0) break;
                memcpy(out->row[j + 1], out->row[j], PS_COL);
                j--;
            }
            memcpy(out->row[j + 1], key, PS_COL);
        }
        serial_write("shell: powershell Sort-Object rows ");
        serial_write_dec((uint64_t)out->n);
        if (prop != NULL) {
            serial_write(" property ");
            serial_write(prop);
        }
        serial_write(desc ? " desc\n" : " asc\n");
        return 0;
    }
    if (ps_ci(w[0], "Measure-Object") || ps_ci(w[0], "measure")) {
        const char *prop = ps_arg(w, n, "-Property");
        int wsum = ps_has(w, n, "-Sum");
        int wavg = ps_has(w, n, "-Average");
        int wmin = ps_has(w, n, "-Minimum");
        int wmax = ps_has(w, n, "-Maximum");
        if (prop != NULL && !wsum && !wavg && !wmin && !wmax) {
            wsum = wavg = wmin = wmax = 1;
        }
        long long sum = 0, minv = 0, maxv = 0;
        int nums = 0;
        if (prop != NULL) {
            for (int i = 0; i < in->n; i++) {
                char v[PS_COL];
                if (!ps_prop_value(in->row[i], prop, v, (int)sizeof v) ||
                    !ps_is_num(v))
                    continue;
                long long x = ps_num(v);
                if (nums == 0) minv = maxv = x;
                else {
                    if (x < minv) minv = x;
                    if (x > maxv) maxv = x;
                }
                sum += x;
                nums++;
            }
        }
        ps_add_ll(out, "Count : ", (long long)in->n);
        if (wsum) ps_add_ll(out, "Sum : ", sum);
        if (wavg) {
            long long q = nums > 0 ? sum / nums : 0;
            long long rem = nums > 0 ? sum % nums : 0;
            char row[PS_COL];
            int at = 0;
            const char *lab = "Average : ";
            for (const char *p = lab; *p != '\0' && at < PS_COL - 1; p++)
                row[at++] = *p;
            ps_put_ll(row, &at, q, PS_COL);
            if (rem < 0) rem = -rem;
            if (rem != 0 && at < PS_COL - 2) {
                row[at++] = '.';
                row[at++] = (char)('0' + (rem * 10 / nums) % 10);
            }
            row[at] = '\0';
            ps_add(out, row);
        }
        if (wmin) ps_add_ll(out, "Minimum : ", nums > 0 ? minv : 0);
        if (wmax) ps_add_ll(out, "Maximum : ", nums > 0 ? maxv : 0);
        serial_write("shell: powershell Measure-Object count ");
        serial_write_dec((uint64_t)in->n);
        serial_write("\n");
        return 0;
    }
    if (ps_ci(w[0], "Get-Help") || ps_ci(w[0], "help")) {
        ps_add(out, "cmdlets: Get-ChildItem Get-Process Stop-Process Set-Location Get-Location");
        ps_add(out, "         New-Item Remove-Item Copy-Item Move-Item Get-Content");
        ps_add(out, "         Set-Content Write-Host Get-Service Test-Path Out-File");
        ps_add(out, "         Start-Process Get-Date Write-Output Where-Object");
        ps_add(out, "         Select-Object Sort-Object");
        ps_add(out, "         Measure-Object Clear-Host; exit leaves PowerShell.");
        return 0;
    }

    ps_error("PowerShell: cmdlet inconnue.");
    serial_write("shell: powershell unknown cmdlet ");
    serial_write(w[0]);
    serial_write("\n");
    return 1;
}

static int ps_pipeline(char *line)
{
    char *stage[12];
    int nstage = 0;
    char *start = line;
    int quote = 0;

    for (char *p = line; *p != '\0'; p++) {
        if ((*p == '"' || *p == '\'') && (p == line || p[-1] != '\\')) {
            if (quote == 0)
                quote = *p;
            else if (quote == *p)
                quote = 0;
        } else if (*p == '|' && quote == 0) {
            if (nstage >= 11) {
                ps_error("PowerShell: 12 etapes maximum.");
                return 1;
            }
            *p = '\0';
            stage[nstage++] = start;
            start = p + 1;
        }
    }
    stage[nstage++] = start;

    ps_a.n = 0;
    struct ps_rows *in = &ps_a, *out = &ps_b;
    for (int i = 0; i < nstage; i++) {
        const char *w[20];
        int n = ps_words(stage[i], w, 20);
        int rc = ps_run_stage(w, n, in, out);
        if (rc != 0)
            return rc;
        struct ps_rows *t = in;
        in = out;
        out = t;
    }
    ps_print(in);
    return 0;
}

static int ps_exec_line(char *line)
{
    ps_trim(line);
    if (line[0] == '\0')
        return 0;

    serial_write("shell: powershell exec '");
    serial_write(line);
    serial_write("'\n");

    if (ps_ci(line, "exit") || ps_ci(line, "quit")) {
        term_profiles[term_tab_active] = 0;
        term_apply_profile(0);
        term_set_title(term_profile_title(0));
        term_save();
        surf_clear(&term);
        put_line("PowerShell: fin de session.");
        serial_write("shell: powershell exit mode\n");
        return 0;
    }
    if (ps_ci(line, "cls") || ps_ci(line, "clear") ||
        ps_ci(line, "Clear-Host")) {
        surf_clear(&term);
        return 0;
    }

    int rc = ps_pipeline(line);
    shell_set_errorlevel(rc);
    serial_write("shell: powershell exit ");
    serial_write_dec((uint64_t)rc);
    serial_write("\n");
    return rc;
}

static void cmd_powershell_raw(const char *rest)
{
    char buf[256];
    int n = 0;
    if (rest == NULL)
        rest = "";
    while (*rest == ' ')
        rest++;

    if (*rest == '\0') {
        term_profiles[term_tab_active] = 1;
        term_apply_profile(1);
        term_set_title(term_profile_title(1));
        term_save();
        surf_clear(&term);
        put_line("Windows PowerShell - WindClone");
        put_line("Tapez Get-Help, puis exit pour revenir a cmd.");
        serial_write("shell: powershell mode\n");
        return;
    }

    while (*rest == '-' || *rest == '/') {
        if (is_word(rest, "-NoProfile")) {
            rest += 10;
        } else if (is_word(rest, "-NoLogo")) {
            rest += 7;
        } else if (is_word(rest, "-Command") || is_word(rest, "-c")) {
            rest += is_word(rest, "-c") ? 2 : 8;
            while (*rest == ' ')
                rest++;
            break;
        } else if (is_word(rest, "-ExecutionPolicy")) {
            rest += 16;
            while (*rest == ' ')
                rest++;
            while (*rest != '\0' && *rest != ' ')
                rest++;
        } else {
            break;
        }
        while (*rest == ' ')
            rest++;
    }

    if (*rest == '\0') {
        term_profiles[term_tab_active] = 1;
        term_apply_profile(1);
        term_set_title(term_profile_title(1));
        term_save();
        surf_clear(&term);
        put_line("Windows PowerShell - WindClone");
        put_line("Tapez Get-Help, puis exit pour revenir a cmd.");
        serial_write("shell: powershell mode\n");
        return;
    }

    if (*rest == '"' || *rest == '\'') {
        char q = *rest++;
        while (*rest != '\0' && *rest != q && n < (int)sizeof buf - 1)
            buf[n++] = *rest++;
    } else {
        while (*rest != '\0' && n < (int)sizeof buf - 1)
            buf[n++] = *rest++;
    }
    buf[n] = '\0';
    ps_exec_line(buf);
}

#define FILE_MAX 6144
static unsigned char file_buf[FILE_MAX];

static int row_add(char *row, int n, const char *s, int cap)
{
    for (; *s != '\0' && n < cap - 1; s++)
        row[n++] = upper(*s);
    row[n] = '\0';
    return n;
}

static int row_add_dec(char *row, int n, unsigned long v, int cap)
{
    char d[20];
    int m = 0;

    if (v == 0)
        d[m++] = '0';
    while (v != 0) {
        d[m++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (m > 0 && n < cap - 1)
        row[n++] = d[--m];
    row[n] = '\0';
    return n;
}

static int row_add_hex(char *row, int n, uint64_t v, int cap)
{
    static const char hx[] = "0123456789abcdef";
    char d[16];
    int m = 0;

    if (v == 0)
        d[m++] = '0';
    while (v != 0) {
        d[m++] = hx[v & 0xF];
        v >>= 4;
    }
    if (n < cap - 1)
        row[n++] = '0';
    if (n < cap - 1)
        row[n++] = 'x';
    while (m > 0 && n < cap - 1)
        row[n++] = d[--m];
    row[n] = '\0';
    return n;
}

static uint16_t le16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const unsigned char *p)
{
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

/* A file is called text when its first 512 bytes are printable ASCII or
 * whitespace. That is the same loose test /usr/bin/file starts with, and it is
 * only used after every binary signature this OS knows has said no. */
static int looks_text(const unsigned char *d, unsigned n)
{
    unsigned lim = n < 512 ? n : 512;

    if (lim == 0)
        return 0;
    for (unsigned i = 0; i < lim; i++) {
        unsigned char c = d[i];
        if (c == '\n' || c == '\r' || c == '\t')
            continue;
        if (c < 0x20 || c > 0x7e)
            return 0;
    }
    return 1;
}

/* The ELF half: class, machine, type and entry are the four fields a reader
 * wants, and they all live at fixed offsets from byte zero. Only ELF64 is named
 * because every program this OS builds is ELF64; an ELF32 is still recognised
 * as ELF and reported with its class number rather than misread. */
static void file_elf(const char *path, const unsigned char *d, unsigned n)
{
    unsigned cls = d[4];
    unsigned machine = le16(d + 18);
    unsigned type = le16(d + 16);
    uint64_t entry = le64(d + 24);
    const char *mn = (machine == 62) ? "x86_64" :
                     (machine == 3)  ? "i386" :
                     (machine == 183) ? "aarch64" : NULL;
    const char *tn = (type == 1) ? "relocatable" :
                     (type == 2) ? "executable" :
                     (type == 3) ? "shared object" :
                     (type == 4) ? "core" : NULL;
    char row[SHELL_COLS + 1];
    int rn;

    serial_write("shell: file ");
    serial_write(path);
    serial_write(cls == 2 ? " - ELF64 " : " - ELF32/other ");
    if (mn != NULL)
        serial_write(mn);
    else
        serial_write_hex(machine);
    serial_write(" ");
    if (tn != NULL)
        serial_write(tn);
    else
        serial_write("type ");
    if (tn == NULL)
        serial_write_hex(type);
    serial_write(", entry ");
    serial_write_hex(entry);
    serial_write("\n");

    rn = row_add(row, 0, "FICHIER ", (int)sizeof row);
    rn = row_add(row, rn, path, (int)sizeof row);
    put_line(row);

    rn = row_add(row, 0, cls == 2 ? "ELF64 " : "ELF32 ", (int)sizeof row);
    rn = row_add(row, rn, mn != NULL ? mn : "CPU INCONNU", (int)sizeof row);
    rn = row_add(row, rn, " ", (int)sizeof row);
    rn = row_add(row, rn, tn != NULL ? tn : "OBJET", (int)sizeof row);
    put_line(row);

    rn = row_add(row, 0, "POINT D'ENTREE ", (int)sizeof row);
    rn = row_add_hex(row, rn, entry, (int)sizeof row);
    put_line(row);
    (void)n;
}

static void file_zip(const char *path)
{
    serial_write("shell: file ");
    serial_write(path);
    serial_write(" - ZIP archive\n");
    put_line("ARCHIVE ZIP (MEMBRES STOCKES OU DEFLATES)");
}

/* A BMP's size and depth are three little-endian fields, and the header is
 * read before /bin/imgview would refuse a depth it cannot paint: `file` only
 * reports, so it can describe a 32-bit bitmap the viewer would reject. */
static void file_bmp(const char *path, const unsigned char *d, unsigned n)
{
    int32_t w = (int32_t)le32(d + 18);
    int32_t h = (int32_t)le32(d + 22);
    unsigned bpp = le16(d + 28);
    char row[SHELL_COLS + 1];
    int rn;

    (void)n;
    serial_write("shell: file ");
    serial_write(path);
    serial_write(" - Windows bitmap, ");
    serial_write_signed(w);
    serial_write("x");
    serial_write_signed(h);
    serial_write(", ");
    serial_write_dec(bpp);
    serial_write("-bit\n");

    rn = row_add(row, 0, "FICHIER ", (int)sizeof row);
    rn = row_add(row, rn, path, (int)sizeof row);
    put_line(row);
    rn = row_add(row, 0, "BITMAP WINDOWS ", (int)sizeof row);
    rn = row_add_dec(row, rn, (unsigned long)(w < 0 ? -w : w), (int)sizeof row);
    rn = row_add(row, rn, "X", (int)sizeof row);
    rn = row_add_dec(row, rn, (unsigned long)(h < 0 ? -h : h), (int)sizeof row);
    rn = row_add(row, rn, ", ", (int)sizeof row);
    rn = row_add_dec(row, rn, bpp, (int)sizeof row);
    row_add(row, rn, " BITS PAR PIXEL", (int)sizeof row);
    put_line(row);
}

static void cmd_file(int argc, const char *const *argv)
{
    const char *path;
    int64_t fd;
    int have = 0;
    char row[SHELL_COLS + 1];
    int rn;

    if (argc < 2) {
        put_line("FILE ATTEND UN CHEMIN");
        serial_write("shell: file refused - want a path\n");
        shell_set_errorlevel(1);
        return;
    }
    path = argv[1];
    fd = vfs_open(path);
    if (fd < 0) {
        put_line("FICHIER INTROUVABLE");
        serial_write("shell: file no such file ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    while (have < FILE_MAX) {
        int64_t got = vfs_read((int)fd, file_buf + have,
                               (uint64_t)(FILE_MAX - have));
        if (got <= 0)
            break;
        have += (int)got;
    }
    vfs_close((int)fd);

    rn = row_add(row, 0, "FICHIER ", (int)sizeof row);
    row_add(row, rn, path, (int)sizeof row);

    if (have >= 2 && file_buf[0] == 'M' && file_buf[1] == 'Z') {
        struct pe_info pi;
        int pe = pe_parse(file_buf, (unsigned)have, &pi);

        if (pe > 0) {
            const char *mn = pe_machine_name(pi.machine);
            const char *sn = pe_subsystem_name(pi.subsystem);

            serial_write("shell: file ");
            serial_write(path);
            serial_write(pi.pe64 ? " - PE32+ " : " - PE32 ");
            if (mn != NULL)
                serial_write(mn);
            else
                serial_write_hex(pi.machine);
            serial_write(", ");
            serial_write_dec(pi.sections);
            serial_write(" sections, subsystem ");
            serial_write_dec(pi.subsystem);
            if (sn != NULL) {
                serial_write(" ");
                serial_write(sn);
            }
            serial_write("\n");

            serial_write("shell: file entry ");
            serial_write_hex(pi.entry);
            serial_write(" image base ");
            serial_write_hex(pi.image_base);
            serial_write(" image ");
            serial_write_hex(pi.image_size);
            serial_write("\n");

            serial_write("shell: file imports ");
            serial_write_dec(pi.import_dlls);
            serial_write(" libraries, ");
            serial_write_dec(pi.import_funcs);
            serial_write(" functions\n");
            for (unsigned i = 0; i < pi.listed; i++) {
                serial_write("shell: file import ");
                serial_write(pi.imports[i].dll);
                serial_write(":");
                for (unsigned f = 0; f < pi.imports[i].funcs; f++) {
                    serial_write(f == 0 ? " " : ", ");
                    serial_write(pi.imports[i].func[f]);
                }
                serial_write("\n");
            }

            put_line(row);
            rn = row_add(row, 0, pi.pe64 ? "PE32+ " : "PE32 ",
                         (int)sizeof row);
            rn = row_add(row, rn, mn != NULL ? mn : "CPU INCONNU",
                         (int)sizeof row);
            rn = row_add(row, rn, ", ", (int)sizeof row);
            rn = row_add_dec(row, rn, pi.sections, (int)sizeof row);
            rn = row_add(row, rn, " SECTIONS, SOUS-SYSTEME ", (int)sizeof row);
            if (sn != NULL)
                row_add(row, rn, sn, (int)sizeof row);
            else
                row_add_dec(row, rn, pi.subsystem, (int)sizeof row);
            put_line(row);

            rn = row_add(row, 0, "IMPORTS: ", (int)sizeof row);
            rn = row_add_dec(row, rn, pi.import_dlls, (int)sizeof row);
            rn = row_add(row, rn, " BIBLIOTHEQUES, ", (int)sizeof row);
            rn = row_add_dec(row, rn, pi.import_funcs, (int)sizeof row);
            row_add(row, rn, " FONCTIONS", (int)sizeof row);
            put_line(row);

            for (unsigned i = 0; i < pi.listed; i++) {
                rn = row_add(row, 0, pi.imports[i].dll, (int)sizeof row);
                rn = row_add(row, rn, ":", (int)sizeof row);
                for (unsigned f = 0; f < pi.imports[i].funcs; f++) {
                    rn = row_add(row, rn, " ", (int)sizeof row);
                    rn = row_add(row, rn, pi.imports[i].func[f],
                                 (int)sizeof row);
                }
                put_line(row);
            }
            shell_set_errorlevel(0);
            return;
        }

        serial_write("shell: file ");
        serial_write(path);
        serial_write(" - MZ without a usable PE header\n");
        put_line(row);
        put_line("MZ SANS EN-TETE PE");
        shell_set_errorlevel(1);
        return;
    }

    if (have >= 64 && file_buf[0] == 0x7f && file_buf[1] == 'E' &&
        file_buf[2] == 'L' && file_buf[3] == 'F') {
        file_elf(path, file_buf, (unsigned)have);
        shell_set_errorlevel(0);
        return;
    }
    if (have >= 4 && file_buf[0] == 'P' && file_buf[1] == 'K' &&
        file_buf[2] == 3 && file_buf[3] == 4) {
        file_zip(path);
        shell_set_errorlevel(0);
        return;
    }
    if (have >= 54 && file_buf[0] == 'B' && file_buf[1] == 'M') {
        file_bmp(path, file_buf, (unsigned)have);
        shell_set_errorlevel(0);
        return;
    }

    put_line(row);
    if (looks_text(file_buf, (unsigned)have)) {
        serial_write("shell: file ");
        serial_write(path);
        serial_write(" - text, ");
        serial_write_dec((uint64_t)have);
        serial_write(" bytes\n");
        rn = row_add(row, 0, "TEXTE, ", (int)sizeof row);
        rn = row_add_dec(row, rn, (unsigned long)have, (int)sizeof row);
        row_add(row, rn, " OCTETS", (int)sizeof row);
    } else {
        serial_write("shell: file ");
        serial_write(path);
        serial_write(" - data, ");
        serial_write_dec((uint64_t)have);
        serial_write(" bytes\n");
        rn = row_add(row, 0, "DONNEES, ", (int)sizeof row);
        rn = row_add_dec(row, rn, (unsigned long)have, (int)sizeof row);
        row_add(row, rn, " OCTETS", (int)sizeof row);
    }
    put_line(row);
    shell_set_errorlevel(0);
}
static void cmd_pemap(int argc, const char *const *argv)
{
    const char *path;
    int64_t fd;
    int have = 0;

    if (argc < 2) {
        put_line("PEMAP ATTEND UN CHEMIN");
        serial_write("shell: pemap refused - want a path\n");
        shell_set_errorlevel(1);
        return;
    }
    path = argv[1];
    fd = vfs_open(path);
    if (fd < 0) {
        put_line("FICHIER INTROUVABLE");
        serial_write("shell: pemap no such file ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    while (have < FILE_MAX) {
        int64_t got = vfs_read((int)fd, file_buf + have,
                               (uint64_t)(FILE_MAX - have));
        if (got <= 0)
            break;
        have += (int)got;
    }
    vfs_close((int)fd);

    int nsec = pe_map_sections(file_buf, (unsigned)have);
    if (nsec < 0) {
        put_line("PE INVALIDE");
        serial_write("pe: invalid ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    serial_write("pe: mapped sections=");
    serial_write_dec((uint64_t)nsec);
    serial_write(" file=");
    serial_write(path);
    serial_write("\n");
    shell_set_errorlevel(0);
}

static int pe_name_exe(const char *s)
{
    if (s == NULL)
        return 0;
    int n = 0;
    while (s[n] != '\0')
        n++;
    if (n < 4)
        return 0;
    const char *t = s + n - 4;
    return t[0] == '.' &&
           (t[1] == 'e' || t[1] == 'E') &&
           (t[2] == 'x' || t[2] == 'X') &&
           (t[3] == 'e' || t[3] == 'E');
}

/* Where a PE name is looked for: as typed, then /apps, /bin, /tmp and /src. */
static int pe_path_ok(const char *word, char *out, int cap)
{
    static const char *const dirs[] = { "", "/apps/", "/bin/", "/tmp/", "/src/" };
    for (unsigned d = 0; d < sizeof dirs / sizeof dirs[0]; d++) {
        int n = 0;
        for (const char *p = dirs[d]; *p && n < cap - 1; p++)
            out[n++] = *p;
        for (int i = 0; word[i] && n < cap - 1; i++)
            out[n++] = word[i];
        out[n] = '\0';
        if (vfs_exists(out))
            return 1;
    }
    return 0;
}

static void cmd_perun(int argc, const char *const *argv)
{
    const char *path;
    int exit_code = 0;
    if (argc < 2) {
        put_line("PERUN ATTEND UN CHEMIN");
        serial_write("shell: perun refused - want a path\n");
        shell_set_errorlevel(1);
        return;
    }
    path = argv[1];
    int r = pe_win32_run(path, &exit_code, argc - 1, argv + 1);
    if (r != 0) {
        put_line("PE INVALIDE");
        serial_write("pe: invalid ");
        serial_write(path);
        serial_write("\n");
        shell_set_errorlevel(1);
        return;
    }
    serial_write("pe: exit=");
    serial_write_dec((uint64_t)(exit_code < 0 ? 0 : exit_code));
    serial_write("\n");
    shell_set_errorlevel(0);
}


/* cmd's IF: the branch the release before's %ERRORLEVEL% exists for. Three
 * conditions, read in the order cmd reads them, and each is one a copied script
 * actually uses:
 *
 *   IF [/I] [NOT] ERRORLEVEL <n> <command>   true when the level is at least n
 *   IF [/I] [NOT] EXIST <path> <command>     true when the store or archive has it
 *   IF [/I] [NOT] DEFINED <name> <command>   true when the environment has it
 *   IF [/I] [NOT] <a> == <b> <command>       a text compare, /I folding the case
 *
 * Each takes cmd's `ELSE <command>` on the same line, and the false branch then
 * runs that one instead of nothing.
 *
 * The line arrives here after '@' and after %expansion%, and that order is the
 * whole point: `if %x% == y` compares values, not names. On a yes the line is
 * rewritten in place to the command that follows its condition, so the caller
 * dispatches exactly what it would have dispatched had the person typed the
 * command alone - which is what lets `if exist /tmp/a.bat del /tmp/a.bat` reach
 * the built-ins and the programs alike. On a no the line is spent, and the
 * transcript still names the command that did not run, because a script with
 * silent holes in it is a script nobody can debug. An ELSE gives that no a
 * command of its own, and the keyword only means something here after a
 * condition has already answered - which is why it landed one release later
 * than the branch itself, not with it.
 *
 * The operands are never copied out of the line: the line is the buffer, and a
 * typed line is bounded by SHELL_COLS-1 while a script line is bounded by
 * BAT_LINE_MAX, both of which fit any comparison a person can type here. Quotes
 * are kept as characters, because cmd keeps them - that is why the
 * `if "%x%"=="y"` idiom works at all. NOT flips the answer and swallows nothing.
 * Not done, deliberately: cmd's numeric family (EQU, GTR, NEQ and the rest), and
 * wildcards in EXIST, which would need directories this store does not have. */
#define IF_NONE 0        /* not an IF line: the caller carries on           */
#define IF_YES  1        /* a branch was chosen; `work` now holds its command */
#define IF_NO   2        /* the condition ran; nothing else does            */
#define IF_BAD  3        /* not a condition cmd would accept: say so, stop  */

/* One refusal, in the transcript and on the screen, because an IF that quietly
 * does nothing is indistinguishable from an IF that was false. */
static void if_refused(const char *who, const char *why)
{
    serial_write("shell: ");
    serial_write(who);
    serial_write(" if refused - ");
    serial_write(why);
    serial_write("\n");
    put_line("SYNTAXE IF INVALIDE.");
}

/* Compare two spans, either folded. `fold` is cmd's /I: without it the compare
 * is case-sensitive, which is the default people expect from `if ABC==abc`. */
static int ci_span(const char *a, int an, const char *b, int bn, int fold)
{
    if (an != bn)
        return 0;
    for (int i = 0; i < an; i++) {
        char x = fold ? upper(a[i]) : a[i];
        char y = fold ? upper(b[i]) : b[i];
        if (x != y)
            return 0;
    }
    return 1;
}

/* cmd's ELSE, found the way cmd finds it: as a word, not as letters. A token is
 * a run of non-space characters, so the word only separates two commands when
 * something follows it - which is what keeps `if 1==1 echo else` a line that
 * prints else rather than a branch with an empty tail. The scan starts after the
 * condition for the same reason: the operands belong to the compare, not to the
 * branch. Returns the address of the keyword, or NULL for the one-branch line
 * almost every script holds. */
static const char *else_here(const char *p)
{
    for (const char *q = p; *q != '\0'; ) {
        if (is_word(q, "else")) {
            const char *r = q + 4;
            while (*r == ' ')
                r++;
            if (*r != '\0')
                return q;           /* a real tail follows: this is a separator */
        }
        while (*q != '\0' && *q != ' ')
            q++;
        while (*q == ' ')
            q++;
    }
    return NULL;
}

static int do_if(char *work, int *len, const char *who)
{
    if (!is_word(work, "if"))
        return IF_NONE;

    const char *p = work + 2;
    while (*p == ' ')
        p++;

    int fold = 0;
    if (is_word(p, "/i")) {
        fold = 1;
        p += 2;
        while (*p == ' ')
            p++;
    }

    int negate = 0;
    if (is_word(p, "not")) {
        negate = 1;
        p += 3;
        while (*p == ' ')
            p++;
    }

    int answer = 0;
    const char *then = NULL;

    if (is_word(p, "errorlevel")) {
        /* "at least", not "equals": `IF ERRORLEVEL 1` is true for every nonzero
         * level, which is how a script asks "did something just fail". */
        p += 10;
        while (*p == ' ')
            p++;
        int neg = 0;
        if (*p == '-') {
            neg = 1;
            p++;
        }
        if (*p < '0' || *p > '9') {
            if_refused(who, "errorlevel wants a number");
            return IF_BAD;
        }
        int want = 0;
        while (*p >= '0' && *p <= '9')
            want = want * 10 + (*p++ - '0');
        answer = last_errorlevel >= (neg ? -want : want);
        then = p;
    } else if (is_word(p, "exist")) {
        p += 5;
        while (*p == ' ')
            p++;
        char path[PROGRAM_PATH_MAX];
        int n = 0;
        if (*p == '"') {
            p++;
            while (*p != '\0' && *p != '"' && n < (int)sizeof path - 1)
                path[n++] = *p++;
            if (*p == '"') p++;
        } else {
            while (*p != '\0' && *p != ' ' && n < (int)sizeof path - 1)
                path[n++] = *p++;
        }
        if (n == 0) {
            if_refused(who, "exist wants a path");
            return IF_BAD;
        }
        path[n] = '\0';
        answer = vfs_exists(path) || shell_is_dir(path);
        if (!answer) {
            char full[192];
            if (shell_path(path, full, sizeof full) == 0)
                answer = vfs_exists(full) || shell_is_dir(full);
        }
        then = p;
    } else if (is_word(p, "cmdextversion")) {
        p += 13;
        while (*p == ' ')
            p++;
        if (*p < '0' || *p > '9') {
            if_refused(who, "cmdextversion wants a number");
            return IF_BAD;
        }
        int want = 0;
        while (*p >= '0' && *p <= '9')
            want = want * 10 + (*p++ - '0');
        /* WindClone implements the Command Extensions level 2 surface. */
        answer = want <= 2;
        then = p;
    } else if (is_word(p, "defined")) {
        /* DEFINED asks whether a name exists, not what it holds: `set X=` makes
         * X defined and empty, and cmd still answers true. env_get() returns
         * NULL only for a name that was never set, so that is the whole test.
         * A name is one word and folds to upper case the way SET stores it. */
        p += 7;
        while (*p == ' ')
            p++;
        char name[BAT_ENV_NAME];
        int n = 0;
        while (*p != '\0' && *p != ' ' && n < (int)sizeof name - 1)
            name[n++] = upper(*p++);
        if (n == 0) {
            if_refused(who, "defined wants a name");
            return IF_BAD;
        }
        name[n] = '\0';
        answer = env_get(name) != NULL;
        then = p;
    } else {
        /* Find the operator first, then trim the spaces in front of it. The two
         * are separate steps on purpose: the right-hand operand is measured from
         * where the '==' actually sits, so shortening the left side must not
         * shift the offset the right side is read at. */
        int eq = 0;
        while (p[eq] != '\0' && !(p[eq] == '=' && p[eq + 1] == '='))
            eq++;
        if (p[eq] != '=') {
            if_refused(who, "expected ==");
            return IF_BAD;
        }
        int l = eq;
        while (l > 0 && p[l - 1] == ' ')
            l--;                    /* cmd trims the spaces in front of the == */
        if (l == 0) {
            if_refused(who, "nothing to compare");
            return IF_BAD;
        }
        const char *r = p + eq + 2;   /* from the operator, not the trimmed left */
        while (*r == ' ')
            r++;
        int rn = 0;
        while (r[rn] != '\0' && r[rn] != ' ')
            rn++;
        if (rn == 0) {
            if_refused(who, "no right-hand operand");
            return IF_BAD;
        }
        answer = ci_span(p, l, r, rn, fold);
        then = r + rn;
    }

    if (negate)
        answer = !answer;

    while (*then == ' ')
        then++;

    /* The command the condition chose runs to the end of the line, or to cmd's
     * ELSE when the line carries one. */
    const char *el = else_here(then);
    int then_n = 0;
    if (el != NULL) {
        then_n = (int)(el - then);
        while (then_n > 0 && then[then_n - 1] == ' ')
            then_n--;
    } else {
        while (then[then_n] != '\0')
            then_n++;
    }
    if (then_n == 0) {
        if_refused(who, "no command after the condition");
        return IF_BAD;
    }

    /* A second command exists only when the keyword brought one with it, and the
     * keyword was already required to be followed by something: a trailing
     * `else` is an argument, not a branch. The split is made whether or not this
     * condition takes the second command, because one line has to mean the same
     * thing on a true day and on a false one - a parser that only looked for
     * ELSE when it was about to run something would read a script differently
     * depending on the answer, and that is the kind of bug that shows up solely
     * in the case nobody was testing. */
    const char *els = NULL;
    int els_n = 0;
    if (el != NULL) {
        els = el + 4;
        while (*els == ' ')
            els++;
        while (els[els_n] != '\0')
            els_n++;
    }

    /* Both rows are written before the line is rewritten, because the rewrite
     * copies over the tail these pointers read from: the command the condition
     * chose is still the command that did not run, and saying so after the buffer
     * has been overwritten would be a guess. */
    serial_write("shell: ");
    serial_write(who);
    serial_write(answer ? " if true '" : " if false '");
    serial_write_len(then, (size_t)then_n);
    serial_write("'\n");
    if (!answer && els != NULL) {
        serial_write("shell: ");
        serial_write(who);
        serial_write(" else '");
        serial_write_len(els, (size_t)els_n);
        serial_write("'\n");
    }

    if (!answer && els == NULL)
        return IF_NO;                 /* the line is spent: a no runs nothing */

    const char *chosen = answer ? then : els;
    int cn = answer ? then_n : els_n;

    /* Shorten the line to the command its branch chose. Both `then` and `els`
     * point ahead of `work`, so copying forward never overwrites a byte that has
     * not been read yet. */
    int n = 0;
    while (n < cn) {
        work[n] = chosen[n];
        n++;
    }
    work[n] = '\0';
    *len = n;

    return IF_YES;
}

/* Handle a batch line that is one of the three built-ins. `work` is the line
 * after '@' and after %expansion%. Returns 1 when the line was a built-in (and
 * so must not be dispatched to a program), 0 to let it run normally. Only
 * ECHO-with-no-argument / ECHO ON / ECHO OFF and SET are intercepted; a plain
 * `echo some text` still falls through to /bin/echo, which is what a person
 * copying a working script and typing it both expect. */
static int batch_builtin(const char *work)
{
    if (is_word(work, "echo")) {
        const char *arg = work + 4;
        while (*arg == ' ')
            arg++;
        if (*arg == '\0') {
            put_line(bat_echo_on ? "L'ECHO EST ACTIVE" : "L'ECHO EST INACTIF");
            serial_write("shell: batch echo state ");
            serial_write(bat_echo_on ? "on" : "off");
            serial_write("\n");
            return 1;
        }
        if (ci_equal(arg, "on")) {
            bat_echo_on = 1;
            serial_write("shell: batch echo on\n");
            return 1;
        }
        if (ci_equal(arg, "off")) {
            bat_echo_on = 0;
            serial_write("shell: batch echo off\n");
            return 1;
        }
        return 0;                       /* ECHO <text>: a message, run normally */
    }

    if (do_setlocal(work, "batch") || do_endlocal(work, "batch"))
        return 1;

    if (do_set(work, "batch") || do_setx(work, "batch"))
        return 1;

    if (do_assoc(work, "batch") || do_ftype(work, "batch"))
        return 1;

    if (is_word(work, "rem")) {         /* cmd's comment word, alongside ';'      */
        serial_write("shell: batch remark skipped\n");
        return 1;
    }

    return 0;
}

/* --- FOR: cmd's loop over a list ---------------------------------------
 * `FOR %I IN (a b c) DO <command>` runs one command per item, with the loop
 * variable replaced. A script writes the variable `%%I`, as cmd requires; the
 * batch reader folds `%%` to `%` while it expands (see bat_expand), so `%%I`
 * arrives here as `%I` - one spelling to parse instead of two, and exactly the
 * spelling a person types at the prompt. The command each iteration runs is
 * put back through the same dispatcher a typed line uses, so `IF` inside the
 * body works, a batch built-in works, and a /bin program is a real process
 * with the shell as its parent.
 *
 * Limits, each a refusal with a transcript row: one letter as the variable,
 * 8 items of 15 characters, a body that fits in BAT_LINE_MAX after the item is
 * pasted in, and no `FOR` inside a `FOR` (the same no-nesting rule as `bat`).
 * Absent on purpose: `/L`, `/R`, `/F` and `/D` - each is a different command
 * and a different release, and guessing at one is how a shell breaks a script
 * it claims to run. */
#define FOR_MAX_ITEMS 64
#define FOR_ITEM_MAX  80

static int for_depth;              /* one FOR at a time, prompt or script      */

static int for_refused(const char *who, const char *why)
{
    serial_write("shell: ");
    serial_write(who);
    serial_write(" for refused - ");
    serial_write(why);
    serial_write("\n");
    put_line("FOR INVALIDE: SYNTAXE CMD ATTENDUE.");
    return 0;
}

/* One letter preceded by % or %%: returns the bytes consumed, 0 if this is not
 * a loop variable. Both spellings are accepted because the prompt has no `%%`
 * rule of its own and a script's `%%` has already been folded by the time this
 * runs; accepting the other spelling costs one comparison and cannot make a
 * correct line wrong. */
static int for_var(const char *p, char *var)
{
    int i = 0;
    if (p[i] != '%')
        return 0;
    i++;
    if (p[i] == '%')
        i++;
    if (!((p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= 'a' && p[i] <= 'z')))
        return 0;
    *var = upper(p[i]);
    return i + 1;
}

/* Is `kw` the word at `p`? `(` is accepted as an end because cmd lets a script
 * write `IN(a b)` without a space. */
static int for_word(const char *p, const char *kw)
{
    int i = 0;
    for (; kw[i] != '\0'; i++)
        if (upper(p[i]) != upper(kw[i]))
            return 0;
    return p[i] == '\0' || p[i] == ' ' || p[i] == '(';
}

/* Paste `item` over every reference to the loop variable in `body`. `%x` and
 * `%%x` both match, and the character after the letter must not be a name
 * character, so `%item%` is a variable reference and not a loop variable.
 * Returns the length written, or -1 when the result does not fit - a refusal
 * rather than a truncated command line. */
/* Formate un element de FOR avec les modificateurs %~dpfnx (et ~s, traite
 * comme ~f : le nom court n'existe pas dans le VFS WindClone). */
static void for_path_mods(const char *item, const char *mods, int mn, char *out, int cap)
{
    char full[200]; int fn = 0;
    if (item[0] == '/') {
        full[fn++] = 'C'; full[fn++] = ':';
        for (int q = 0; item[q] && fn < (int)sizeof full - 1; q++)
            full[fn++] = item[q] == '/' ? '\\' : item[q];
    } else {
        char vp[160]; int vn = 0;
        vp[vn++] = '/';
        for (int q = 0; shell_cwd[q] && vn < (int)sizeof vp - 2; q++)
            vp[vn++] = shell_cwd[q];
        if (vn > 1 && vp[vn - 1] != '/') vp[vn++] = '/';
        for (int q = 0; item[q] && vn < (int)sizeof vp - 1; q++)
            vp[vn++] = item[q];
        vp[vn] = '\0';
        full[fn++] = 'C'; full[fn++] = ':';
        for (int q = 0; vp[q] && fn < (int)sizeof full - 1; q++)
            full[fn++] = vp[q] == '/' ? '\\' : vp[q];
    }
    full[fn] = '\0';
    int slash = -1, dot = -1;
    for (int q = 0; q < fn; q++) {
        if (full[q] == '\\') slash = q;
        if (full[q] == '.' && q > slash + 1) dot = q;
    }
    int pn = 0, full_done = 0;
    for (int z = 0; z < mn; z++) {
        char m = (char)upper(mods[z]);
        if (m == 'F' || m == 'S') {
            if (!full_done)
                for (int q = 0; q < fn && pn < cap - 1; q++) out[pn++] = full[q];
            full_done = 1;
        } else if (m == 'D') {
            if (fn >= 2 && full[1] == ':') { out[pn++] = full[0]; out[pn++] = ':'; }
        } else if (m == 'P') {
            int beg = (fn >= 2 && full[1] == ':') ? 2 : 0;
            int end = slash < 0 ? beg : slash + 1;
            if (end < beg) end = beg;
            for (int q = beg; q < end && pn < cap - 1; q++) out[pn++] = full[q];
        } else if (m == 'N') {
            int st = slash + 1;
            int en = dot < st ? fn : dot;
            for (int q = st; q < en && pn < cap - 1; q++) out[pn++] = full[q];
        } else if (m == 'X') {
            int st = dot < slash + 1 ? fn : dot;
            for (int q = st; q < fn && pn < cap - 1; q++) out[pn++] = full[q];
        }
    }
    out[pn] = '\0';
}

static int for_subst(const char *body, char var, const char *item,
                     char *out, int cap)
{
    int n = 0;
    for (int i = 0; body[i] != '\0'; ) {
        if (body[i] == '%') {
            int k = i + 1;
            if (body[k] == '%')
                k++;
            const char *mods = NULL; int mn = 0;
            if (body[k] == '~') {
                int m0 = k + 1;
                int m = m0;
                while ((body[m] >= 'a' && body[m] <= 'z') ||
                       (body[m] >= 'A' && body[m] <= 'Z')) m++;
                if (m - m0 >= 2) {
                    /* dernier caractere = variable, les precedents = mods */
                    int okm = 1;
                    for (int q = m0; q < m - 1; q++) {
                        char c = (char)upper(body[q]);
                        if (!(c == 'D' || c == 'P' || c == 'N' || c == 'F' || c == 'X' || c == 'S')) okm = 0;
                    }
                    if (okm && upper(body[m - 1]) == var) {
                        mods = body + m0; mn = m - 1 - m0; k = m - 1;
                    }
                }
            }
            char next = body[k + 1];
            int namechar = (next >= 'A' && next <= 'Z') ||
                           (next >= 'a' && next <= 'z') ||
                           (next >= '0' && next <= '9') || next == '_';
            if (upper(body[k]) == var && !namechar) {
                char produced[200];
                const char *src = item;
                if (mods != NULL) {
                    for_path_mods(item, mods, mn, produced, sizeof produced);
                    src = produced;
                }
                for (int j = 0; src[j] != '\0'; j++) {
                    if (n >= cap - 1)
                        return -1;
                    out[n++] = src[j];
                }
                i = k + 1;
                continue;
            }
        }
        if (n >= cap - 1)
            return -1;
        out[n++] = body[i];
        i++;
    }
    out[n] = '\0';
    return n;
}

/* Parse and run one FOR line. Returns -1 when the line is not a FOR (the
 * caller carries on), otherwise the number of programs the loop started - the
 * same number `batch ran N commands` has always counted - with 0 for a loop
 * that ran only built-ins, an empty list, or a refusal. `exec` runs one
 * already-substituted command and returns how many programs it started. */
static int for_ci_prefix(const char *s, const char *kw)
{
    int i = 0;
    for (; kw[i]; i++) {
        char a = s[i], b = kw[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) return 0;
    }
    return i;
}

static int for_parse_tokens(const char *s, int *toks, int max)
{
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == ',') s++;
        if (*s == '\0') break;
        if (*s == '*') {           /* Lot 20 : tokens=* / tokens=N,* = reste */
            toks[n++] = -1;
            s++;
            continue;
        }
        if (!(*s >= '1' && *s <= '9')) break;
        int a = 0;
        while (*s >= '0' && *s <= '9') { a = a * 10 + (*s - '0'); s++; }
        if (*s == '-') {
            s++;
            int b = 0;
            while (*s >= '0' && *s <= '9') { b = b * 10 + (*s - '0'); s++; }
            if (b < a || b > 32) b = a;
            for (int v = a; v <= b && n < max; v++) toks[n++] = v;
        } else if (a >= 1 && a <= 32 && n < max) {
            toks[n++] = a;
        }
        while (*s == ' ' || *s == ',') s++;
        if (*s == '\0') break;
    }
    if (n == 0) { toks[0] = 1; n = 1; }
    return n;
}

static int for_multi_subst(const char *body, char base_var, int nvals,
                           char vals[][64], char *out, int cap)
{
    int n = 0;
    for (int i = 0; body[i] != '\0'; ) {
        if (body[i] == '%') {
            int k = i + 1;
            if (body[k] == '%') k++;
            char ch = body[k];
            int idx = (ch >= 'A' && ch <= 'Z') ? ch - base_var : -1;
            if (idx < 0 && ch >= 'a' && ch <= 'z') idx = ch - (base_var + 32);
            char next = body[k + 1];
            int namechar = (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z') ||
                           (next >= '0' && next <= '9') || next == '_';
            if (idx >= 0 && idx < nvals && !namechar) {
                for (int j = 0; vals[idx][j]; j++) {
                    if (n >= cap - 1) return -1;
                    out[n++] = vals[idx][j];
                }
                i = k + 1;
                continue;
            }
        }
        if (n >= cap - 1) return -1;
        out[n++] = body[i++];
    }
    out[n] = '\0';
    return n;
}

static int do_for_f(const char *p, const char *who, int (*exec)(char *line, int len))
{
    while (*p == ' ') p++;
    char delims[16]; int dn = 0;
    delims[dn++] = ' '; delims[dn++] = '\t'; delims[dn] = '\0';
    int toks[8]; int ntoks = 1; toks[0] = 1;
    int usebackq = 0, skip_left = 0, eol_c = ';';
    if (*p == '"') {
        p++;
        const char *ob = p;
        while (*p && *p != '"') p++;
        int ol = (int)(p - ob);
        if (*p == '"') p++;
        char opt[128]; int on = 0;
        for (int i = 0; i < ol && on < 127; i++) opt[on++] = ob[i];
        opt[on] = '\0';
        int i = 0;
        while (i < on) {
            while (i < on && opt[i] == ' ') i++;
            int k = for_ci_prefix(opt + i, "usebackq");
            if (k > 0 && (i + k == on || opt[i + k] == ' ')) {
                usebackq = 1;
                i += k;
                continue;
            }
            k = for_ci_prefix(opt + i, "delims=");
            if (k > 0) {
                i += k; dn = 0;
                while (i < on && opt[i] != ' ' && dn < 15) delims[dn++] = opt[i++];
                delims[dn] = '\0';
                continue;
            }
            k = for_ci_prefix(opt + i, "tokens=");
            if (k > 0) {
                i += k;
                int j = i;
                while (j < on && opt[j] != ' ') j++;
                char tb[32]; int tn = 0;
                for (int x = i; x < j && tn < 31; x++) tb[tn++] = opt[x];
                tb[tn] = '\0';
                ntoks = for_parse_tokens(tb, toks, 8);
                i = j;
                continue;
            }
            k = for_ci_prefix(opt + i, "skip=");
            if (k > 0) {
                i += k;
                int v = 0;
                while (i < on && opt[i] >= '0' && opt[i] <= '9') v = v * 10 + (opt[i++] - '0');
                skip_left = v;
                continue;
            }
            k = for_ci_prefix(opt + i, "eol=");
            if (k > 0) {
                i += k;
                if (i < on && opt[i] != ' ') eol_c = opt[i++];
                else eol_c = 0;
                continue;
            }
            while (i < on && opt[i] != ' ') i++;
        }
    }
    while (*p == ' ') p++;
    char var = 0;
    int vl = for_var(p, &var);
    if (vl == 0) return for_refused(who, "/F loop variable must be %X");
    p += vl;
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "in") == 2) p += 2; else return for_refused(who, "/F expected IN");
    while (*p == ' ') p++;
    if (*p != '(') return for_refused(who, "/F expected a file name");
    p++;
    while (*p == ' ') p++;
    char fname[300]; int fn = 0, is_cmd = 0;
    if (*p == '\'' || *p == '`') {
        char q = *p;
        is_cmd = 1;
        p++;
        while (*p && *p != q && fn < 299) fname[fn++] = *p++;
        if (*p == q) p++;
        fname[fn] = '\0';
    } else if (*p == '"') {
        /* Avec USEBACKQ, "fichier" est un fichier (sans guillemets). */
        if (usebackq) p++;
        while (*p && *p != '"' && *p != ')' && *p != ' ' && fn < 299) fname[fn++] = *p++;
        if (usebackq && *p == '"') p++;
        fname[fn] = '\0';
    } else {
        while (*p && *p != ')' && *p != ' ' && fn < 299) fname[fn++] = *p++;
        fname[fn] = '\0';
    }
    while (*p && *p != ')') p++;
    if (*p != ')') return for_refused(who, "/F unterminated file list");
    p++;
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "do") != 2) return for_refused(who, "/F expected DO");
    p += 2;
    while (*p == ' ') p++;
    if (*p == '\0') return for_refused(who, "/F no command after DO");
    const char *body = p;

    char path[160];
    int fd = -1;
    if (is_cmd) {
        static const char *tmpf = "/tmp/_forf.tmp";
        char cl[512];
        int cln = 0;
        for (int i = 0; fname[i] && cln < 480; i++) cl[cln++] = fname[i];
        const char *red = " > /tmp/_forf.tmp";
        for (int i = 0; red[i] && cln < (int)sizeof cl - 1; i++) cl[cln++] = red[i];
        cl[cln] = '\0';
        exec(cl, cln);
        int pn = 0;
        for (int i = 0; tmpf[i] && pn < (int)sizeof path - 1; i++) path[pn++] = tmpf[i];
        path[pn] = '\0';
        fd = vfs_open(path);
        if (fd < 0) {
            serial_write("shell: ");
            serial_write(who);
            serial_write(" for /f refused - command produced no file\n");
            put_line("FOR /F: SORTIE DE COMMANDE VIDE.");
            return 0;
        }
    } else {
        if (fname[0] == '"') {
            int l = 0; while (fname[l]) l++;
            if (l >= 2 && fname[l-1] == '"') { fname[l-1] = '\0'; for (int i = 0; i < l; i++) fname[i] = fname[i+1]; }
        }
        if (shell_path(fname, path, (int)sizeof path) != 0) return for_refused(who, "/F bad file name");
        fd = vfs_open(path);
        if (fd < 0) {
            serial_write("shell: ");
            serial_write(who);
            serial_write(" for /f refused - file not found ");
            serial_write(path);
            serial_write("\n");
            put_line("FICHIER INTROUVABLE POUR FOR /F.");
            return 0;
        }
    }
    /* Lot 22 : lecture du fichier entier sur le tas, sans le plafond de 4096
     * octets ; lot 23 : FORF_FILE_MAX = 16 Mio. */
    #define FORF_FILE_MAX 16777216
    char *fdata = NULL;
    int got = 0;
    {
        /* Taille connue : allouer juste ce qu'il faut (un tampon de 8 Mio + 1
         * demande 16 Mio contigus au buddy et echoue en QEMU 512 Mo, 0.1.929). */
        uint64_t cap = 8192;
        int64_t fsz = vfs_size(fd);
        if (fsz > 0) {
            cap = (uint64_t)fsz;
            if (cap > FORF_FILE_MAX) cap = FORF_FILE_MAX;
        }
        fdata = (char *)kmalloc((size_t)(cap + 1));
        if (fdata == NULL) {
            vfs_close(fd);
            if (is_cmd) vfs_remove(path);
            return for_refused(who, "/F out of memory");
        }
        int ftrunc = 0;
        for (;;) {
            if ((uint64_t)got >= cap) {
                char probe;
                if (vfs_read(fd, &probe, 1) <= 0) break;
                if (cap >= FORF_FILE_MAX) { ftrunc = 1; break; }
                uint64_t ncap = cap * 2;
                if (ncap > FORF_FILE_MAX) ncap = FORF_FILE_MAX;
                char *nb = (char *)kmalloc((size_t)(ncap + 1));
                if (nb == NULL) break;
                for (int i = 0; i < got; i++) nb[i] = fdata[i];
                kfree(fdata);
                fdata = nb;
                cap = ncap;
                fdata[got++] = probe;
            }
            int64_t r = vfs_read(fd, fdata + got, cap - (uint64_t)got);
            if (r <= 0) break;
            got += (int)r;
        }
        vfs_close(fd);
        if (is_cmd) vfs_remove(path);
        fdata[got] = '\0';
        if (ftrunc) {
            serial_write("shell: ");
            serial_write(who);
            serial_write(" for /f truncated at 16777216 bytes\n");
        }
    }
    int lines = 0;
    for (int i = 0; i < got; i++) if (fdata[i] == '\n' || i == got - 1) lines++;
    if (got == 0) lines = 0;
    serial_write("shell: ");
    serial_write(who);
    serial_write(is_cmd ? " for /f source=command lines=" : " for /f file=");
    if (!is_cmd) serial_write(path);
    if (!is_cmd) serial_write(" lines=");
    serial_write_dec((uint64_t)lines);
    serial_write(" delims=");
    serial_write(delims);
    serial_write(" tokens=");
    for (int i = 0; i < ntoks; i++) {
        if (i) serial_write(",");
        if (toks[i] < 0) serial_write("*");
        else serial_write_dec((uint64_t)toks[i]);
    }
    serial_write(" usebackq=");
    serial_write_dec((uint64_t)usebackq);
    serial_write(" skip=");
    serial_write_dec((uint64_t)skip_left);
    serial_write("\n");

    int executed = 0, started = 0, pos = 0;
    char tmp[BAT_LINE_MAX];
    char vals[8][64];
    while (pos < got) {
        int st = pos;
        while (pos < got && fdata[pos] != '\n') pos++;
        int en = pos;
        if (pos < got && fdata[pos] == '\n') pos++;
        if (en > st && fdata[en-1] == '\r') en--;
        if (skip_left > 0) { skip_left--; continue; }
        if (eol_c != 0 && en > st && fdata[st] == eol_c) continue;
        if (en == st) continue;
        /* split into fields on delimiters */
        char fields[32][64]; int fcount = 0;
        int fend[32];
        int q = st;
        while (q < en && fcount < 32) {
            while (q < en) {
                int isdel = 0;
                for (int d = 0; d < dn; d++) if (fdata[q] == delims[d]) { isdel = 1; break; }
                if (!isdel) break;
                q++;
            }
            if (q >= en) break;
            int fl = 0;
            while (q < en && fl < 63) {
                int isdel = 0;
                for (int d = 0; d < dn; d++) if (fdata[q] == delims[d]) { isdel = 1; break; }
                if (isdel) break;
                fields[fcount][fl++] = fdata[q++];
            }
            fields[fcount][fl] = '\0';
            fend[fcount] = q;
            fcount++;
            while (q < en) {
                int isdel = 0;
                for (int d = 0; d < dn; d++) if (fdata[q] == delims[d]) { isdel = 1; break; }
                if (!isdel) break;
                q++;
            }
        }
        {
        int last_ti = -1;
        for (int t = 0; t < ntoks; t++) {
            int fl = 0;
            if (toks[t] < 0) {
                /* reste de la ligne apres le dernier jeton numerique */
                int rs = st;
                if (last_ti >= 0) rs = (last_ti < fcount) ? fend[last_ti] : en;
                while (rs < en) {
                    int isdel = 0;
                    for (int d = 0; d < dn; d++) if (fdata[rs] == delims[d]) { isdel = 1; break; }
                    if (!isdel) break;
                    rs++;
                }
                while (rs < en && fl < 63) vals[t][fl++] = fdata[rs++];
            } else {
                int ti = toks[t] - 1;
                last_ti = ti;
                if (ti >= 0 && ti < fcount) {
                    while (fields[ti][fl] && fl < 63) { vals[t][fl] = fields[ti][fl]; fl++; }
                }
            }
            vals[t][fl] = '\0';
        }
        }
        int tl = for_multi_subst(body, var, ntoks, vals, tmp, (int)sizeof tmp);
        if (tl < 0) {
            serial_write("shell: ");
            serial_write(who);
            serial_write(" for /f refused - command too long\n");
            continue;
        }
        serial_write("shell: ");
        serial_write(who);
        serial_write(" for ");
        serial_write_dec((uint64_t)(executed + 1));
        serial_write(" '");
        serial_write(vals[0]);
        serial_write("' -> '");
        serial_write(tmp);
        serial_write("'\n");
        int r = exec(tmp, tl);
        executed++;
        if (r > 0) started += r;
    }
    serial_write("shell: ");
    serial_write(who);
    serial_write(" for ran ");
    serial_write_dec((uint64_t)executed);
    serial_write(" commands\n");
    kfree(fdata);
    return started;
}

static int for_wild_match(const char *pat, const char *s)
{
    while (*pat != '\0') {
        if (*pat == '*') {
            pat++;
            if (*pat == '\0') return 1;
            while (*s != '\0') {
                if (for_wild_match(pat, s)) return 1;
                s++;
            }
            return for_wild_match(pat, s);
        }
        if (*pat == '?') {
            if (*s == '\0') return 0;
            pat++; s++;
            continue;
        }
        if (upper(*pat) != upper(*s)) return 0;
        pat++; s++;
    }
    return *s == '\0';
}

/* Expand a wildcard item (for %%i in (*.txt)) against the current directory.
 * Immediate children only, like cmd without /S; names are returned bare. */
static int for_wild_expand(const char *pat, char items[FOR_MAX_ITEMS][FOR_ITEM_MAX],
                           int *n, const char *who, int dirs_only)
{
    char cwd[160];
    if (shell_path("", cwd, sizeof cwd) != 0) return 0;
    if (cwd[0] == '\0') { cwd[0] = '/'; cwd[1] = '\0'; }
    char prefix[192];
    int pn = 0;
    while (cwd[pn] != '\0' && pn < (int)sizeof prefix - 2) { prefix[pn] = cwd[pn]; pn++; }
    if (pn == 0) prefix[pn++] = '/';
    else if (prefix[pn - 1] != '/') prefix[pn++] = '/';
    prefix[pn] = '\0';
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        int hit = 1;
        for (int k = 0; k < pn; k++)
            if (de.name[k] != prefix[k]) { hit = 0; break; }
        if (!hit) continue;
        const char *rest = de.name + pn;
        if (*rest == '\0') continue;
        int nested = 0;
        for (const char *q = rest; *q != '\0'; q++)
            if (*q == '/') { nested = 1; break; }
        if (nested) continue;
        if (!for_wild_match(pat, rest)) continue;
        if (dirs_only) {
            char full[192];
            int fl = 0;
            for (int k = 0; k < pn && fl < (int)sizeof full - 1; k++) full[fl++] = prefix[k];
            for (int k = 0; rest[k] != '\0' && fl < (int)sizeof full - 1; k++) full[fl++] = rest[k];
            full[fl] = '\0';
            if (!shell_is_dir(full)) continue;
        }
        int rl = 0; while (rest[rl] != '\0') rl++;
        if (*n >= FOR_MAX_ITEMS) {
            for_refused(who, "more than 64 items");
            return -1;
        }
        if (rl >= FOR_ITEM_MAX) {
            for_refused(who, "an item is longer than 15 characters");
            return -1;
        }
        for (int k = 0; k <= rl; k++) items[*n][k] = rest[k];
        (*n)++;
    }
    return 0;
}

static void for_fmt_int(long long v, char *out)
{
    char rev[24];
    int rn = 0, n = 0;
    unsigned long long u;
    if (v < 0) { out[n++] = '-'; u = (unsigned long long)(-v); }
    else u = (unsigned long long)v;
    if (u == 0) rev[rn++] = '0';
    while (u) { rev[rn++] = (char)('0' + (u % 10)); u /= 10; }
    while (rn > 0) out[n++] = rev[--rn];
    out[n] = '\0';
}

static int for_l_run(const char *p, const char *who, int (*exec)(char *line, int len))
{
    while (*p == ' ') p++;
    char var = 0;
    int vl = for_var(p, &var);
    if (vl == 0) return for_refused(who, "/L loop variable must be %X");
    p += vl;
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "in") == 2) p += 2; else return for_refused(who, "/L expected IN");
    while (*p == ' ') p++;
    if (*p != '(') return for_refused(who, "/L expected (start,step,end)");
    p++;
    long long nums[3]; int nn = 0;
    while (*p && *p != ')' && nn < 3) {
        while (*p == ' ') p++;
        int neg = 0;
        if (*p == '-') { neg = 1; p++; }
        else if (*p == '+') p++;
        if (*p < '0' || *p > '9') return for_refused(who, "/L bounds must be numbers");
        long long v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
        nums[nn++] = neg ? -v : v;
        while (*p == ' ') p++;
        if (*p == ',') p++;
    }
    if (*p != ')' || nn != 3) return for_refused(who, "/L expected three bounds");
    p++;
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "do") != 2) return for_refused(who, "/L expected DO");
    p += 2;
    while (*p == ' ') p++;
    if (*p == '\0') return for_refused(who, "/L no command after DO");
    const char *body = p;
    char tmp[BAT_LINE_MAX];
    int executed = 0, started = 0;
    long long step = nums[1];
    if (step == 0) return for_refused(who, "/L step cannot be zero");
    for (long long v = nums[0]; (step > 0 ? v <= nums[2] : v >= nums[2]) && executed < 1000; v += step) {
        char item[32];
        for_fmt_int(v, item);
        int tl = for_subst(body, var, item, tmp, sizeof tmp);
        if (tl < 0) break;
        serial_write("shell: ");
        serial_write(who);
        serial_write(" for /l ");
        serial_write_dec((uint64_t)(executed + 1));
        serial_write(" '");
        serial_write(item);
        serial_write("' -> '");
        serial_write(tmp);
        serial_write("'\n");
        int r = exec(tmp, tl);
        executed++;
        if (r > 0) started += r;
    }
    serial_write("shell: ");
    serial_write(who);
    serial_write(" for /l ran ");
    serial_write_dec((uint64_t)executed);
    serial_write(" commands\n");
    return started;
}

static int for_r_run(const char *p, const char *who, int (*exec)(char *line, int len))
{
    while (*p == ' ') p++;
    char dir[160];
    dir[0] = '\0';
    char var = 0;
    if (for_var(p, &var) == 0) {
        int dn = 0;
        if (*p == '"') {
            p++;
            while (*p && *p != '"' && dn < 159) dir[dn++] = *p++;
            if (*p == '"') p++;
        } else {
            while (*p && *p != ' ' && *p != '\t' && dn < 159) dir[dn++] = *p++;
        }
        dir[dn] = '\0';
        while (*p == ' ') p++;
        int vv = for_var(p, &var);
        if (vv == 0) return for_refused(who, "/R loop variable must be %X");
        p += vv;
    }
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "in") == 2) p += 2; else return for_refused(who, "/R expected IN");
    while (*p == ' ') p++;
    if (*p != '(') return for_refused(who, "/R expected (pattern)");
    p++;
    while (*p == ' ') p++;
    char pat[64]; int pn = 0;
    while (*p && *p != ')' && *p != ' ' && pn < 63) pat[pn++] = *p++;
    pat[pn] = '\0';
    while (*p && *p != ')') p++;
    if (*p != ')') return for_refused(who, "/R unterminated pattern");
    p++;
    while (*p == ' ') p++;
    if (for_ci_prefix(p, "do") != 2) return for_refused(who, "/R expected DO");
    p += 2;
    while (*p == ' ') p++;
    if (*p == '\0') return for_refused(who, "/R no command after DO");
    const char *body = p;
    char base[160];
    if (dir[0] == '\0') {
        if (shell_path("", base, sizeof base) != 0) base[0] = '\0';
    } else if (shell_path(dir, base, sizeof base) != 0)
        base[0] = '\0';
    char prefix[164]; int pfn = 0;
    for (int i = 0; base[i] && pfn < 161; i++) prefix[pfn++] = base[i];
    if (pfn > 0 && prefix[pfn - 1] != '/') prefix[pfn++] = '/';
    prefix[pfn] = '\0';
    char tmp[BAT_LINE_MAX];
    int executed = 0, started = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && executed < FOR_MAX_ITEMS; i++) {
        if (vfs_isdir(de.name) == 1) continue;
        int k = 0;
        while (prefix[k] && de.name[k] == prefix[k]) k++;
        if (prefix[k] != '\0' || de.name[k] == '\0') continue;
        const char *rest = de.name + k;
        const char *bas = rest;
        for (const char *q = rest; *q; q++) if (*q == '/') bas = q + 1;
        if (!for_wild_match(pat, bas)) continue;
        char item[FOR_ITEM_MAX];
        int in = 0;
        item[in++] = '/';
        for (int j = 0; de.name[j] && in < FOR_ITEM_MAX - 1; j++) item[in++] = de.name[j];
        item[in] = '\0';
        int tl = for_subst(body, var, item, tmp, sizeof tmp);
        if (tl < 0) continue;
        serial_write("shell: ");
        serial_write(who);
        serial_write(" for /r ");
        serial_write_dec((uint64_t)(executed + 1));
        serial_write(" '");
        serial_write(item);
        serial_write("' -> '");
        serial_write(tmp);
        serial_write("'\n");
        int r = exec(tmp, tl);
        executed++;
        if (r > 0) started += r;
    }
    serial_write("shell: ");
    serial_write(who);
    serial_write(" for /r ran ");
    serial_write_dec((uint64_t)executed);
    serial_write(" commands base=");
    serial_write(base);
    serial_write(" pattern=");
    serial_write(pat);
    serial_write("\n");
    return started;
}

static int do_for(char *work, int *len, const char *who,
                  int (*exec)(char *line, int len))
{
    if (!is_word(work, "for"))
        return -1;

    const char *p = work + 3;
    while (*p == ' ')
        p++;

    if (*p == '/' && (p[1] == 'f' || p[1] == 'F') && (p[2] == ' ' || p[2] == '\t' || p[2] == '"')) {
        int r = do_for_f(p + 2, who, exec);
        *len = 0;
        return r;
    }
    int dirs_only = 0;
    while (*p == '/') {
        if ((p[1] == 'd' || p[1] == 'D') && (p[2] == ' ' || p[2] == '\t' || p[2] == '\0')) {
            dirs_only = 1;
            p += 2;
            while (*p == ' ' || *p == '\t') p++;
            continue;
        }
        if ((p[1] == 'l' || p[1] == 'L') && (p[2] == ' ' || p[2] == '\t' || p[2] == '\0')) {
            *len = 0;
            return for_l_run(p + 2, who, exec);
        }
        if ((p[1] == 'r' || p[1] == 'R') && (p[2] == ' ' || p[2] == '\t' || p[2] == '\0')) {
            *len = 0;
            return for_r_run(p + 2, who, exec);
        }
        for_refused(who, "only /d /l /r /f are supported as options");
        *len = 0;
        return 0;
    }

    char var = 0;
    int vl = for_var(p, &var);
    if (vl == 0) {
        for_refused(who, "loop variable must be %X");
        *len = 0;
        return 0;
    }
    p += vl;
    if (*p != ' ') {
        for_refused(who, "expected IN");
        *len = 0;
        return 0;
    }
    while (*p == ' ')
        p++;
    if (!for_word(p, "in")) {
        for_refused(who, "expected IN");
        *len = 0;
        return 0;
    }
    p += 2;
    while (*p == ' ')
        p++;
    if (*p != '(') {
        for_refused(who, "expected an item list");
        *len = 0;
        return 0;
    }
    p++;

    static char items[FOR_MAX_ITEMS][FOR_ITEM_MAX];
    int n = 0;
    for (;;) {
        while (*p == ' ' || *p == ',' || *p == ';')
            p++;
        if (*p == ')') {
            p++;
            break;
        }
        if (*p == '\0') {
            for_refused(who, "unterminated item list");
            *len = 0;
            return 0;
        }
        char raw[128];
        int rm = 0, wild = 0;
        while (*p != '\0' && *p != ' ' && *p != ',' && *p != ';' && *p != ')') {
            if (*p == '*' || *p == '?') wild = 1;
            if (rm < (int)sizeof raw - 1) raw[rm++] = *p;
            p++;
        }
        raw[rm] = '\0';
        if (wild) {
            if (for_wild_expand(raw, items, &n, who, dirs_only) < 0) {
                *len = 0;
                return 0;
            }
            continue;
        }
        if (n >= FOR_MAX_ITEMS) {
            for_refused(who, "more than 64 items");
            *len = 0;
            return 0;
        }
        int m = 0;
        while (raw[m] != '\0') {
            if (m >= FOR_ITEM_MAX - 1) {
                for_refused(who, "an item is longer than 15 characters");
                *len = 0;
                return 0;
            }
            items[n][m] = raw[m];
            m++;
        }
        items[n][m] = '\0';
        n++;
    }

    while (*p == ' ')
        p++;
    if (!for_word(p, "do")) {
        for_refused(who, "expected DO");
        *len = 0;
        return 0;
    }
    p += 2;
    while (*p == ' ')
        p++;
    if (*p == '\0') {
        for_refused(who, "no command after DO");
        *len = 0;
        return 0;
    }

    const char *body = p;
    char tmp[BAT_LINE_MAX];
    int executed = 0, started = 0;

    for (int i = 0; i < n; i++) {
        int tl = for_subst(body, var, items[i], tmp, sizeof tmp);
        if (tl < 0) {
            serial_write("shell: ");
            serial_write(who);
            serial_write(" for refused - command too long for '");
            serial_write(items[i]);
            serial_write("'\n");
            continue;
        }
        serial_write("shell: ");
        serial_write(who);
        serial_write(" for ");
        serial_write_dec((uint64_t)(i + 1));
        serial_write(" '");
        serial_write(items[i]);
        serial_write("' -> '");
        serial_write(tmp);
        serial_write("'\n");
        int r = exec(tmp, tl);
        executed++;
        if (r > 0)
            started += r;
    }

    serial_write("shell: ");
    serial_write(who);
    serial_write(" for ran ");
    serial_write_dec((uint64_t)executed);
    serial_write(" commands\n");

    *len = 0;
    return started;
}

/* One resolved batch line: the transcript row, cmd's IF, the batch built-ins,
 * the two nesting refusals and then the program. Shared by the script reader
 * and by every FOR iteration, so a body and a typed line cannot drift apart.
 * Returns the number of programs started (0 or 1, or the count a FOR body
 * reports), which is what `batch ran N commands` sums. */
static int batch_for_body(char *line, int len);

static int batch_run(char *work, int len);
static struct bat_args *batch_args_cur;
static int bat_block_run(char *cond, const char **pp, struct bat_args *args,
                         int *lines, int echo);
static int batch_one(char *work, int len)
{
    if (bat_active && bat_exit_depth == bat_depth)
        return 0;
    if (delayed_expand && !is_word(work, "for")) {
        char dl[BAT_LINE_MAX];
        int dln = delayed_expand_line(work, dl, sizeof dl);
        for (int i = 0; i <= dln && i < BAT_LINE_MAX; i++) work[i] = dl[i];
        len = dln;
    }
    if (sh_try_raw(work, len, "from a batch file"))
        return 1;
    serial_write("shell: batch exec '");
    serial_write(work);
    serial_write("'\n");

    /* An IF whose command is a parenthesised block is a line the script reader
     * owns: it has to consume the body before any of it runs. When a branch or a
     * FOR body produces one, there is no reader position to consume from, so it
     * is refused by name instead of being executed as a program called 'if'. */
    char block_cond[BAT_LINE_MAX];
    char block_head[BAT_LINE_MAX];
    if (is_word(work, "if")) {
        int bh = 0;
        while (work[bh] && work[bh] != '\n' && bh < BAT_LINE_MAX - 1) { block_head[bh] = work[bh]; bh++; }
        block_head[bh] = '\0';
    } else block_head[0] = '\0';
    if (is_word(work, "if") && bat_block_open(block_head, block_cond, sizeof block_cond)) {
        const char *q = work;
        while (*q != '\0' && *q != '\n') q++;
        if (*q == '\n') q++;
        struct bat_args tmp;
        if (batch_args_cur != NULL) {
            tmp = *batch_args_cur;
        } else {
            for (int di = 0; di < BAT_ARGS; di++) tmp.v[di][0] = '\0';
            tmp.path[0] = '\0';
        }
        int blines = 0;
        int br = bat_block_run(block_cond, &q, &tmp, &blines, 0);
        return br > 0 ? br : 0;
    }

    int cond = do_if(work, &len, "batch");
    if (cond == IF_NO || cond == IF_BAD)
        return 0;

    if (is_word(work, "for")) {
        if (for_depth > 0) {
            serial_write("shell: batch for refused - no nested for\n");
            put_line("PAS DE FOR DANS UN FOR.");
            return 0;
        }
        for_depth++;
        int n = do_for(work, &len, "batch", batch_for_body);
        for_depth--;
        return n;
    }

    /* A GOTO that got here came from an IF branch or a FOR body: the script
     * reader takes whole-line jumps before this dispatcher. Refuse it out loud
     * rather than letting it fall through as a program name. */
    if (is_word(work, "goto")) {
        /* Lot 8 : goto depuis une branche IF, un corps de FOR ou un bloc.
         * Le lecteur applique la demande apres la commande en cours. */
        int gi = 0;
        for (; work[gi] != '\0' && gi < BAT_LINE_MAX - 1; gi++)
            bat_goto_req[gi] = work[gi];
        bat_goto_req[gi] = '\0';
        return 0;
    }

    /* CALL to another script is a command and runs here, so `if ... call x` and
     * a FOR body can reach it. CALL to a label needs the reader's own position
     * and return stack, so a branch cannot carry one - the same whole-line rule
     * as GOTO, stated rather than half-honoured. */
    /* Lot 20 : CALL accepte redirections et tube. Sans operateur, il est
     * traite ici ; avec, il passe par le parseur d'operateurs plus bas. */
    if (is_word(work, "call") && !bat_call_operators(work)) {
        if (bat_call_local(work))
            bat_call_label_inline(work);
        else
            bat_call_line(work);
        return 0;
    }

    /* SET /A contient des operateurs <<, | et & : il ne doit pas passer par
     * le parseur de tubes et de redirections.  SET /P, lui, doit passer par
     * input_begin() pour que `< fichier` lie l'entree avant do_set_p(). */
    if (is_word(work, "set")) {
        const char *sa = work + 3;
        while (*sa == ' ' || *sa == '\t') sa++;
        if (sa[0] == '/' && upper(sa[1]) == 'A' &&
            (sa[2] == ' ' || sa[2] == '\t' || sa[2] == '\0')) {
            batch_builtin(work);
            return 0;
        }
    }

    /* Lot 20 : un tube est decoupe en etages avant tout parseur global :
     * chaque etage porte ses propres redirections et son entree. */
    if (pipe_present(work, len)) {
        int n = pipeline_run(work, len);
        redir_end();
        input_end();
        return n > 0 ? 1 : 0;
    }

    /* The command the branch/loop actually chose may carry a redirect; it is
     * parsed here, after IF and FOR have cut the line down, so `if ... echo x >
     * /tmp/f` redirects the echo and not the condition. */
    /* `<` first, then `>`, so `sort < in > out` is one line with both ends
     * pointed where the person aimed them and neither operator is left in the
     * command a stage receives. */
    int in = input_begin(work, &len);
    if (in < 0)
        return 0;

    int r = redir_begin(work, &len);
    if (r < 0) {
        input_end();
        return 0;
    }

    if (is_word(work, "call")) {
        if (bat_call_local(work))
            bat_call_label_inline(work);
        else
            bat_call_line(work);
        redir_end();
        input_end();
        return 0;
    }

    if (batch_builtin(work)) {
        redir_end();
        input_end();
        return 0;
    }

    if (is_word(work, "bat")) {
        serial_write("shell: batch refused nested script\n");
        put_line("PAS DE SCRIPT DANS UN SCRIPT.");
        redir_end();
        input_end();
        return 0;
    }

    run_line(work, len, "from a batch file");
    redir_end();
    input_end();
    return 1;
}

static int batch_for_body(char *line, int len)
{
    char *s = line;
    int n = len;
    while (n > 0 && (*s == ' ' || *s == '\t')) { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n >= 2 && s[0] == '(' && s[n - 1] == ')') {
        s++;
        n -= 2;
        int total = 0, pos = 0;
        while (pos < n) {
            while (pos < n && (s[pos] == '\n' || s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r')) pos++;
            if (pos >= n) break;
            int st = pos;
            while (pos < n && s[pos] != '\n') pos++;
            int en = pos;
            while (en > st && (s[en - 1] == '\r' || s[en - 1] == ' ' || s[en - 1] == '\t')) en--;
            if (en > st) {
                char seg[BAT_LINE_MAX];
                int sl = en - st;
                if (sl > BAT_LINE_MAX - 1) sl = BAT_LINE_MAX - 1;
                for (int k = 0; k < sl; k++) seg[k] = s[st + k];
                seg[sl] = '\0';
                int ek = sl;
                while (ek > 0 && (seg[ek - 1] == ' ' || seg[ek - 1] == '\t')) ek--;
                if (is_word(seg, "if") && ek > 0 && seg[ek - 1] == '(') {
                    int nd = 1;
                    while (pos < n && nd > 0) {
                        while (pos < n && (s[pos] == '\n' || s[pos] == '\r')) pos++;
                        if (pos >= n) break;
                        int ns = pos;
                        while (pos < n && s[pos] != '\n') pos++;
                        int ne = pos;
                        while (ne > ns && (s[ne - 1] == '\r' || s[ne - 1] == ' ' || s[ne - 1] == '\t')) ne--;
                        int net = 0, inq = 0;
                        for (int x = ns; x < ne; x++) {
                            char c = s[x];
                            if (c == '"') inq = !inq;
                            else if (!inq && c == '(') net++;
                            else if (!inq && c == ')') net--;
                        }
                        if (ne - ns == 1 && s[ns] == ')') net = -1;
                        nd += net;
                        if (sl + (ne - ns) + 2 >= BAT_LINE_MAX) {
                            serial_write("shell: batch for block refused - too long\n");
                            break;
                        }
                        seg[sl++] = '\n';
                        for (int x = ns; x < ne; x++) seg[sl++] = s[x];
                    }
                    seg[sl] = '\0';
                }
                total += batch_run(seg, sl);
                if (bat_goto_req[0] != '\0') break;
            }
            if (pos < n && s[pos] == '\n') pos++;
        }
        return total;
    }
    return batch_run(line, len);
}

/* --- Lot 9 : chaines && et || avec propagation d'ERRORLEVEL -------------- */
static int chain_has(const char *s, int len)
{
    int q = 0;
    for (int i = 0; i + 1 < len; i++) {
        if (s[i] == '"') { q = !q; continue; }
        if (!q && ((s[i] == '&' && s[i + 1] == '&') ||
                   (s[i] == '|' && s[i + 1] == '|')))
            return 1;
    }
    return 0;
}

static void prompt_one(char *work, int len);

static int chain_run(char *work, int len, int is_batch)
{
    int q = 0, i = 0, start = 0, run = 1, nseg = 0, nrun = 0;
    while (i <= len) {
        int delim = (i == len);
        if (!delim && !q && i + 1 < len &&
            ((work[i] == '&' && work[i + 1] == '&') ||
             (work[i] == '|' && work[i + 1] == '|')))
            delim = 1;
        if (delim) {
            int a = start, b = i;
            while (a < b && (work[a] == ' ' || work[a] == '\t')) a++;
            while (b > a && (work[b - 1] == ' ' || work[b - 1] == '\t')) b--;
            char seg[BAT_LINE_MAX];
            int sl = 0;
            for (int k = a; k < b && sl < BAT_LINE_MAX - 1; k++) seg[sl++] = work[k];
            seg[sl] = '\0';
            if (sl > 0) {
                serial_write("shell: chain seg ");
                serial_write_dec((uint64_t)(nseg + 1));
                serial_write(run ? " run '" : " skip '");
                serial_write(seg);
                serial_write("'\n");
                if (run) {
                    nrun++;
                    if (is_batch) batch_one(seg, sl);
                    else prompt_one(seg, sl);
                }
                nseg++;
            }
            if (i >= len) break;
            int op = work[i] == '&' ? 1 : 2;
            i += 2;
            start = i;
            run = (op == 1) ? (last_errorlevel == 0) : (last_errorlevel != 0);
            continue;
        }
        if (work[i] == '"') q = !q;
        i++;
    }
    serial_write("shell: chain done segs=");
    serial_write_dec((uint64_t)nseg);
    serial_write(" ran=");
    serial_write_dec((uint64_t)nrun);
    serial_write(" errorlevel=");
    serial_write_dec((uint64_t)(last_errorlevel < 0 ? -last_errorlevel : last_errorlevel));
    serial_write("\n");
    return 1;
}

static int set_a_line(const char *w);

static int batch_run(char *work, int len)
{
    if (chain_has(work, len) && !set_a_line(work))
        return chain_run(work, len, 1);
    return batch_one(work, len);
}

/* CMD /C et CMD /K (lot 18) : l'interpreteur est deja dans le shell, donc
 * /c execute la commande de facon synchrone par le meme chemin batch (sans
 * fenetre pour les programmes) et laisse le code dans ERRORLEVEL ; /k fait
 * de meme et laisse le invite actif. Un .bat/.cmd passe par cmd_bat(). */
static void cmd_cmd_raw(const char *rest)
{
    while (*rest == ' ' || *rest == '\t') rest++;
    int keep = 0, mode = 0;
    if (rest[0] == '/' && (upper(rest[1]) == 'C' || upper(rest[1]) == 'K')) {
        char after = rest[2];
        if (after == ' ' || after == '\t' || after == '"' || after == '\0') {
            keep = upper(rest[1]) == 'K';
            mode = 1;
            rest += 2;
            while (*rest == ' ' || *rest == '\t') rest++;
        }
    }
    if (!mode) {
        if (*rest == '\0') {
            serial_write("shell: cmd interactive already at prompt\n");
            put_line("CMD: INTERPRETEUR DEJA ACTIF.");
            shell_set_errorlevel(0);
            return;
        }
        put_line("CMD: UTILISER CMD /C COMMANDE OU CMD /K COMMANDE.");
        serial_write("shell: cmd refused - expected /c or /k\n");
        shell_set_errorlevel(2);
        return;
    }
    char buf[BAT_LINE_MAX];
    int bl = 0;
    while (rest[bl] && bl < BAT_LINE_MAX - 1) { buf[bl] = rest[bl]; bl++; }
    buf[bl] = '\0';
    while (bl > 0 && (buf[bl - 1] == ' ' || buf[bl - 1] == '\t' || buf[bl - 1] == '\r')) buf[--bl] = '\0';
    if (bl >= 2 && buf[0] == '"' && buf[bl - 1] == '"') {
        int q2 = 0;
        for (int i = 1; i < bl - 1; i++) if (buf[i] == '"') { q2 = 1; break; }
        if (!q2) {
            for (int i = 1; i < bl - 1; i++) buf[i - 1] = buf[i];
            bl -= 2;
            buf[bl] = '\0';
        }
    }
    serial_write("shell: cmd /");
    serial_write(keep ? "k" : "c");
    serial_write(" '");
    serial_write(buf);
    serial_write("'\n");
    if (bl == 0) { shell_set_errorlevel(0); return; }
    if (is_word(buf, "exit")) {
        const char *q = buf + 4;
        while (*q == ' ' || *q == '\t') q++;
        if (q[0] == '/' && (upper(q[1]) == 'B')) { q += 2; while (*q == ' ' || *q == '\t') q++; }
        int code = 0, sign = 1;
        if (*q == '-') { sign = -1; q++; }
        while (*q >= '0' && *q <= '9') { code = code * 10 + (*q - '0'); q++; }
        code *= sign;
        shell_set_errorlevel(code);
        serial_write("shell: cmd /");
        serial_write(keep ? "k" : "c");
        serial_write(" exit code=");
        serial_write_dec((uint64_t)(code < 0 ? -code : code));
        serial_write("\n");
        return;
    }
    int i = 0, tn = 0;
    char tok[160];
    while (buf[i] == ' ' || buf[i] == '\t') i++;
    if (buf[i] == '"') {
        i++;
        while (buf[i] && buf[i] != '"' && tn < 159) tok[tn++] = buf[i++];
        if (buf[i] == '"') i++;
    } else {
        while (buf[i] && buf[i] != ' ' && buf[i] != '\t' && tn < 159) tok[tn++] = buf[i++];
    }
    tok[tn] = '\0';
    const char *sargv[BAT_ARGS];
    int sac = 0;
    sargv[sac++] = "cmd";
    while (sac < BAT_ARGS - 1 && buf[i]) {
        while (buf[i] == ' ' || buf[i] == '\t') i++;
        if (!buf[i]) break;
        if (buf[i] == '"') {
            i++;
            sargv[sac] = &buf[i];
            while (buf[i] && buf[i] != '"') i++;
            if (buf[i] == '"') { buf[i] = '\0'; i++; }
            sac++;
        } else {
            sargv[sac] = &buf[i];
            while (buf[i] && buf[i] != ' ' && buf[i] != '\t') i++;
            if (buf[i]) { buf[i] = '\0'; i++; }
            sac++;
        }
    }
    char base[64];
    int bn = 0;
    for (int k = 0; tok[k]; k++) {
        char c = tok[k];
        if (c == '/' || c == '\\') bn = 0;
        else if (bn < 60) base[bn++] = c;
    }
    base[bn] = '\0';
    int end = bn, isbat = 0;
    if (end > 4 && base[end - 4] == '.' &&
        ((upper(base[end - 3]) == 'B' && upper(base[end - 2]) == 'A' && upper(base[end - 1]) == 'T') ||
         (upper(base[end - 3]) == 'C' && upper(base[end - 2]) == 'M' && upper(base[end - 1]) == 'D'))) {
        isbat = 1;
        end -= 4;
    }
    char nm[36];
    int nn = 0;
    for (int k = 0; k < end && nn < 32; k++) nm[nn++] = base[k];
    nm[nn] = '\0';
    if (!isbat && nn > 0) {
        char bp[BAT_PATH_MAX];
        if (bat_path(nm, bp, sizeof bp) > 0 && vfs_exists(bp)) isbat = 1;
    }
    if (isbat) {
        const char *sargs[BAT_ARGS - 1];
        int sn = 0;
        for (int k = 1; k < sac && sn < BAT_ARGS - 1; k++) sargs[sn++] = sargv[k];
        bat_call_script(nm, sn, sargs);
        return;
    }
    int saved_active = bat_active;
    int saved_held = keep_errorlevel;
    keep_errorlevel = 0;
    bat_active = 1;
    char work[BAT_LINE_MAX];
    for (int k = 0; k <= bl && k < BAT_LINE_MAX; k++) work[k] = buf[k];
    batch_run(work, bl);
    bat_active = saved_active;
    keep_errorlevel = saved_held;
    serial_write("shell: cmd /");
    serial_write(keep ? "k" : "c");
    serial_write(" done errorlevel=");
    serial_write_dec((uint64_t)(last_errorlevel < 0 ? -last_errorlevel : last_errorlevel));
    serial_write("\n");
}


/* --- GOTO: cmd's jump, and the labels it lands on ------------------------
 * A script that repeats has to be able to say "go back", and until now the
 * only repetition was FOR over a literal list. GOTO is the other half: a line
 * that starts with ':' is a place, `GOTO name` moves
 * the reader to the first place with that name, and lines between are skipped
 * rather than executed. The reader owns the loop, so a jump is a pointer edit
 * and a label is a line it never hands to the dispatcher.
 *
 * Budget, stated because two counters now bound one file:
 *   - BAT_MAX_LINES stays the number of *commands* a script may run, still
 *     checked before a command is echoed or run. Labels and GOTO lines are
 *     steering, not commands, so they do not spend it — a script whose whole body is a jump
 *     loop still ends through BAT_MAX_JUMPS, not through a confusing "too many
 *     lines";
 *   - BAT_MAX_JUMPS bounds the steering itself, so `:spin` / `goto spin` is a
 *     refusal with a row instead of a wedged CPU. The number is larger than the
 *     line budget on purpose: a legitimate loop spends commands, and only a
 *     loop that spends none can reach the jump cap first.
 *
 * Whole-line only: `goto` is not a program and not a batch built-in, so it is
 * recognised by the script reader before batch_run() ever sees the line. A GOTO
 * produced by an IF branch or a FOR body reaches batch_run() instead and is
 * refused there — half-working control flow is worse than a named refusal.
 * `goto :eof` ends the script the way cmd's does. At the prompt there is no
 * script to jump in, so a typed `goto` is refused too, by name. */

/* Is `line` a label definition? Folds its name into `out` (upper case, no
 * leading ':' and no trailing text). cmd reads a label only at the start of a
 * line; blanks before it are tolerated here because a person indents labels and
 * the cost is one skipped command that could never have run anyway. A bare ':'
 * is a valid (empty) label to cmd; it is logged and can only be reached by an
 * empty GOTO, which is itself refused, so it defines nothing useful. */
static int bat_label(const char *line, char *out, int cap)
{
    while (*line == ' ')
        line++;
    if (*line != ':')
        return 0;
    while (*line == ':')
        line++;
    int n = 0;
    while (*line != '\0' && *line != ' ' && n < cap - 1)
        out[n++] = upper(*line++);
    out[n] = '\0';
    return 1;
}

/* Find the first physical line whose label is `want` (already folded), and
 * report its 1-based number for the transcript row. Returns the start of that
 * line, or NULL. Labels are compared before % expansion, exactly as the reader
 * stores them: a label is text a person wrote, not a value a variable holds. */
static const char *bat_find_label(const char *text, const char *want,
                                  int *line_no)
{
    const char *p = text;
    int no = 0;

    while (*p != '\0') {
        const char *start = p;
        const char *end = p;
        while (*end != '\0' && *end != '\n')
            end++;
        no++;

        const char *q = p;
        while (*q == ' ')
            q++;
        if (*q == ':') {
            while (*q == ':')
                q++;
            char name[BAT_LINE_MAX];
            int n = 0;
            while (*q != '\0' && *q != '\n' && *q != '\r' && *q != ' ' &&
                   n < BAT_LINE_MAX - 1)
                name[n++] = upper(*q++);
            name[n] = '\0';
            if (n > 0 && ci_equal(name, want)) {
                *line_no = no;
                return start;
            }
        }

        p = end;
        if (*p == '\n')
            p++;
    }
    return NULL;
}

/* Run one already-expanded GOTO. Returns 1 when `*at` is the label the reader
 * must continue from, 2 for `:eof`, -1 for a refusal that ends the script (no
 * label, unknown label, jump budget spent). The caller never asks whether the
 * line was a GOTO: it checked the word first. */
static int bat_do_goto(const char *work, const char *text,
                       const char **at, int *jumps)
{
    const char *p = work + 4;          /* strlen("goto") */
    while (*p == ' ')
        p++;
    if (*p == ':')
        p++;                           /* cmd accepts `goto :label` too      */

    char name[BAT_LINE_MAX];
    int n = 0;
    while (*p != '\0' && *p != ' ' && n < BAT_LINE_MAX - 1)
        name[n++] = upper(*p++);
    name[n] = '\0';                    /* trailing words are cmd's to ignore */

    if (n == 0) {
        serial_write("shell: batch goto refused - no label\n");
        put_line("GOTO: NOM DE LABEL MANQUANT.");
        shell_set_errorlevel(1);
        return -1;
    }

    if (ci_equal(name, "EOF")) {
        serial_write("shell: batch goto ':eof'\n");
        return 2;
    }

    int line = 0;
    const char *to = bat_find_label(text, name, &line);
    if (to == NULL) {
        serial_write("shell: batch goto '");
        serial_write(name);
        serial_write("' - no such label\n");
        char msg[BAT_LINE_MAX + 24];
        int m = 0;
        for (const char *s = "LABEL INTROUVABLE: "; *s != '\0'; s++)
            msg[m++] = *s;
        for (int i = 0; name[i] != '\0'; i++)
            msg[m++] = name[i];
        msg[m++] = '.';
        msg[m] = '\0';
        put_line(msg);
        shell_set_errorlevel(1);
        return -1;
    }

    if (*jumps >= BAT_MAX_JUMPS) {
        serial_write("shell: batch goto stopped after ");
        serial_write_dec((uint64_t)BAT_MAX_JUMPS);
        serial_write(" jumps: '");
        serial_write(name);
        serial_write("' again\n");
        put_line("TROP DE GOTO: BOUCLE INTERROMPUE.");
        shell_set_errorlevel(1);
        return -1;
    }
    (*jumps)++;

    serial_write("shell: batch goto '");
    serial_write(name);
    serial_write("' -> line ");
    serial_write_dec((uint64_t)line);
    serial_write("\n");

    *at = to;
    return 1;
}

/* --- CALL, DEFINED and (...) blocks: what a real .bat is made of ---------
 * The reader above ran one file and refused to run a second, which kept the
 * stack safe and made every copied Windows script wrong in the same place: a
 * script that calls a helper, or groups three commands under one IF, is the
 * normal shape of the language. CALL adds the return, DEFINED adds the test a
 * script uses to ask "is this variable set", and a parenthesised block adds the
 * group. Each is bounded, each refusal is a named row, and none of them claims
 * cmd's whole grammar: numeric IFs, delayed expansion and `CALL`'s doubled
 * percent rules are still absent. */

/* One line of a block body: a pointer into the script text and a length. The
 * text is never re-read by the reader above, so the pointer cannot dangle. */
struct bat_span {
    const char *p;
    int n;
};

/* Read a whole store file into `buf`. Returns the byte count, or -1 when the
 * file cannot be opened. The caller owns the buffer and its cap. */
static int bat_load(const char *path, char *buf, int cap)
{
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return -1;
    int have = 0;
    while (have < cap - 1) {
        int64_t got = vfs_read((int)fd, buf + have,
                               (uint64_t)(cap - 1 - have));
        if (got <= 0)
            break;
        have += (int)got;
    }
    vfs_close((int)fd);
    buf[have] = '\0';
    return have;
}

static void bat_arg_copy(char *dst, const char *src)
{
    int n = 0;
    while (src[n] != '\0' && n < BAT_ARG_MAX - 1) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = '\0';
}

/* Fill a frame: %0 is the script's name, %1.. are the call's words. */
static void bat_args_init(struct bat_args *a, const char *name,
                          const char *path, int argc,
                          const char *const *argv)
{
    for (int i = 0; i < BAT_ARGS; i++)
        a->v[i][0] = '\0';
    a->path[0] = '\0';
    bat_arg_copy(a->v[0], name);
    if (path != NULL)
        bat_arg_copy(a->path, path);
    for (int i = 0; i < argc && i + 1 < BAT_ARGS; i++)
        bat_arg_copy(a->v[i + 1], argv[i]);
}

/* SHIFT [/n] : decale les arguments %1..%9 de n rangs (defaut 1) sans
 * toucher a %0, qui reste le nom du script. Lot 14. */
static void bat_shift_args(struct bat_args *a, const char *work)
{
    int n = 1;
    const char *p = work;
    while (*p != '\0' && *p != ' ' && *p != '\t') p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '/') {
        p++;
        int v = 0, digits = 0;
        while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; digits++; }
        while (*p == ' ' || *p == '\t') p++;
        if (digits == 0 || *p != '\0' || v < 0) {
            put_line("SHIFT: NOMBRE INVALIDE.");
            serial_write("shell: batch shift refused - bad count\n");
            shell_set_errorlevel(1);
            return;
        }
        n = v;
    }
    if (n >= BAT_ARGS) n = BAT_ARGS - 1;
    if (n > 0) {
        for (int k = 1; k + n < BAT_ARGS; k++)
            bat_arg_copy(a->v[k], a->v[k + n]);
        for (int k = BAT_ARGS - n; k < BAT_ARGS; k++)
            a->v[k][0] = '\0';
    }
    serial_write("shell: batch shift args now %1=");
    serial_write(a->v[1]);
    serial_write(" n=");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
    shell_set_errorlevel(0);
}

/* Does this line open a block? cmd spells it as the last token of an IF line:
 * `if exist x (` ... `)`. The '(' is stripped, a placeholder command is
 * appended, and the result goes to do_if() so both IF paths evaluate a
 * condition with exactly the same code. A '(' inside quotes is text, so the
 * parity of the quotes decides. */
static int bat_block_open(const char *work, char *cond, int cap)
{
    int n = 0;
    while (work[n] != '\0')
        n++;
    while (n > 0 && work[n - 1] == ' ')
        n--;
    if (n == 0 || work[n - 1] != '(')
        return 0;
    int quotes = 0;
    for (int i = 0; i < n - 1; i++)
        if (work[i] == '"')
            quotes++;
    if (quotes & 1)
        return 0;
    int m = n - 1;
    while (m > 0 && work[m - 1] == ' ')
        m--;
    const char *suffix = " echo .";
    int sl = 0;
    while (suffix[sl] != '\0')
        sl++;
    if (m + sl > cap - 1)
        return 0;                    /* the synthetic tail would not fit     */
    for (int i = 0; i < m; i++)
        cond[i] = work[i];
    for (int i = 0; i < sl; i++)
        cond[m + i] = suffix[i];
    cond[m + sl] = '\0';
    return 1;
}

/* Is this CALL aimed at :label in the same script? */
static int bat_call_local(const char *work)
{
    if (!is_word(work, "call"))
        return 0;
    const char *p = work + 4;
    while (*p == ' ')
        p++;
    return *p == ':';
}

/* A CALL line takes no redirect and no pipe: the called script is a sequence of
 * commands, and half-applying an operator to it would be a guess. Quotes keep
 * their text meaning. */
static int bat_call_operators(const char *line)
{
    int quoted = 0;
    for (int i = 0; line[i] != '\0'; i++) {
        if (line[i] == '"')
            quoted = !quoted;
        else if (!quoted && (line[i] == '>' || line[i] == '<' || line[i] == '|'))
            return 1;
    }
    return 0;
}

/* Collect a block body from the raw script text. `*pp` points at the line after
 * the head; on success it points after the closing ')'. Each stored span is one
 * command line with its leading and trailing blanks trimmed. Returns the number
 * of lines, or -1 unterminated, -2 nested block, -3 more than BAT_MAX_LINES,
 * -4 a line too long for the line buffer. */
static int bat_collect(const char **pp, struct bat_span *spans, int max,
                       const char **close_at, int *close_n)
{
    const char *p = *pp;
    int n = 0;

    while (*p != '\0') {
        const char *start = p;
        const char *end = p;
        while (*end != '\0' && *end != '\n')
            end++;
        int len = (int)(end - start);
        int cut = len;
        while (cut > 0 && (start[cut - 1] == '\r' || start[cut - 1] == ' '))
            cut--;
        int lead = 0;
        while (lead < cut && start[lead] == ' ')
            lead++;
        const char *q = start + lead;
        int qn = cut - lead;

        p = (*end == '\n') ? end + 1 : end;

        if (qn > 0 && q[0] == ')') {
            *close_at = start;
            *close_n = len;
            *pp = p;
            return n;
        }
        if (qn == 0 || q[0] == ';' || (q[0] == ':' && q[1] == ':'))
            continue;                /* blank line or comment: not a command */
        /* Lot 20 : un bloc IF imbrique est recolte comme une seule ligne
         * multi-lignes (de son en-tete a sa parenthese fermante) et rejoue
         * par batch_one(), qui sait deja ouvrir un bloc. */
        {
            int tqn = qn;
            while (tqn > 0 && (q[tqn - 1] == ' ' || q[tqn - 1] == '\t' || q[tqn - 1] == '\r'))
                tqn--;
            int is_if = 0;
            if (tqn > 2 && q[tqn - 1] == '(' && is_word(q, "if")) {
                int quotes = 0;
                for (int x = 0; x < tqn - 1; x++) if (q[x] == '"') quotes++;
                if ((quotes & 1) == 0) is_if = 1;
            }
            if (is_if) {
                const char *chunk_end = NULL;
                const char *scanp = p;
                int ndepth = 1;
                while (*scanp != '\0') {
                    const char *ls = scanp;
                    const char *le = scanp;
                    while (*le != '\0' && *le != '\n') le++;
                    int llen = (int)(le - ls);
                    while (llen > 0 && (ls[llen - 1] == '\r' || ls[llen - 1] == ' '))
                        llen--;
                    const char *lq = ls;
                    int lqn = llen;
                    while (lqn > 0 && *lq == ' ') { lq++; lqn--; }
                    scanp = (*le == '\n') ? le + 1 : le;
                    if (lqn > 0 && lq[0] == ')') {
                        int after = 1;
                        while (after < lqn && lq[after] == ' ') after++;
                        int is_else = 0;
                        if (lqn - after >= 4) {
                            const char *el = "else";
                            is_else = 1;
                            for (int x = 0; x < 4; x++)
                                if (upper(lq[after + x]) != upper(el[x])) is_else = 0;
                        }
                        if (is_else) {
                            /* `) else (` ferme un bloc et en ouvre un autre :
                             * la profondeur ne change pas. */
                            continue;
                        }
                        ndepth--;
                        if (ndepth == 0) { chunk_end = le; break; }
                        continue;
                    }
                    if (lqn > 2 && lq[lqn - 1] == '(' && is_word(lq, "if")) {
                        /* is_word exige une fin de mot ; la ligne se termine par '(' */
                        int iw = 0;
                        const char *kw = "if";
                        while (kw[iw] && iw < lqn && upper(lq[iw]) == upper(kw[iw])) iw++;
                        if (kw[iw] == '\0' && iw < lqn && (lq[iw] == ' ' || lq[iw] == '\t')) {
                            int quotes = 0;
                            for (int x = 0; x < lqn - 1; x++) if (lq[x] == '"') quotes++;
                            if ((quotes & 1) == 0) ndepth++;
                        }
                    }
                }
                if (chunk_end == NULL) {
                    *pp = scanp;
                    return -1;
                }
                int chunk_len = (int)(chunk_end - q);
                if (n >= max) {
                    *pp = scanp;
                    return -3;
                }
                if (chunk_len > BAT_LINE_MAX - 1) {
                    *pp = scanp;
                    return -4;
                }
                spans[n].p = q;
                spans[n].n = chunk_len;
                n++;
                p = scanp;
                continue;
            }
        }
        if (n >= max) {
            *pp = p;
            return -3;
        }
        if (qn > BAT_LINE_MAX - 1) {
            *pp = p;
            return -4;
        }
        spans[n].p = q;
        spans[n].n = qn;
        n++;
    }
    *pp = p;
    return -1;
}

/* Run the chosen branch, one line at a time, through the same dispatcher a
 * script line uses. The block spends the script's command budget like any other
 * line, echoes the lines it runs (cmd would echo the whole block at parse time;
 * this reader only echoes what it executes, and says so), and refuses a GOTO or
 * a CALL :label because those are reader control lines and the reader is not
 * the one running them. */
static int bat_block_lines(struct bat_span *spans, int n,
                           struct bat_args *args, int *lines, int echo)
{
    char body[BAT_LINE_MAX];
    char work[BAT_LINE_MAX];
    int started = 0;

    for (int i = 0; i < n; i++) {
        int l = spans[i].n;
        if (l > BAT_LINE_MAX - 1)
            l = BAT_LINE_MAX - 1;
        for (int k = 0; k < l; k++)
            body[k] = spans[i].p[k];
        body[l] = '\0';

        const char *src = body;
        int suppress = 0;
        if (*src == '@') {
            suppress = 1;
            src++;
        }
        if (*src == '\0')
            continue;

        if (*lines >= BAT_MAX_LINES) {
            serial_write("shell: batch stopped at ");
            serial_write_dec((uint64_t)BAT_MAX_LINES);
            serial_write(" lines inside a block\n");
            put_line("SCRIPT TROP LONG: LIMITE ATTEINTE.");
            break;
        }
        (*lines)++;

        int wl = bat_expand(src, work, sizeof work, args);

        if (is_word(work, "shift")) {
            bat_shift_args(args, work);
            continue;
        }

        if (is_word(work, "goto")) {
            /* Lot 20 : GOTO dans un bloc quitte le bloc et saute au label,
             * comme cmd. Le lecteur applique la demande apres la ligne. */
            int gi = 0;
            for (; work[gi] != '\0' && gi < BAT_LINE_MAX - 1; gi++)
                bat_goto_req[gi] = work[gi];
            bat_goto_req[gi] = '\0';
            break;
        }
        if (bat_call_local(work)) {
            bat_call_label_inline(work);
            continue;
        }

        if (echo && !suppress) {
            char line[BAT_LINE_MAX + 3];
            int e = 0;
            line[e++] = '>';
            line[e++] = ' ';
            for (int k = 0; work[k] != '\0' && e < BAT_LINE_MAX; k++)
                line[e++] = work[k];
            line[e] = '\0';
            put_line(line);
        }

        started += batch_run(work, wl);
        if (bat_goto_req[0] != '\0')
            break;
    }
    return started;
}

/* Parse, evaluate and run one IF (...) [ELSE (...)] construct. The head line is
 * the IF minus its '(' plus a placeholder command, so do_if() answers the
 * question and the chosen body is the command. `*pp` advances past both blocks.
 * Returns the programs started, or -1 for a refusal: the reader ends the whole
 * script then, because the lines it could not collect are still ahead and
 * running the rest of a body it could not parse is the exact silent hole a
 * refusal exists to prevent. */
static int bat_block_run(char *cond, const char **pp,
                         struct bat_args *args, int *lines, int echo)
{
    struct bat_span then_sp[BAT_MAX_LINES];
    struct bat_span else_sp[BAT_MAX_LINES];
    const char *close_at = NULL;
    int close_n = 0;
    int nthen, nelse = 0;

    int r = bat_collect(pp, then_sp, BAT_MAX_LINES, &close_at, &close_n);
    if (r < 0) {
        const char *why = r == -1 ? "unterminated block" :
                          r == -2 ? "nested block" :
                          r == -3 ? "more than 16 lines" : "line too long";
        serial_write("shell: batch block refused - ");
        serial_write(why);
        serial_write("\n");
        put_line("BLOC INVALIDE: VERIFIEZ LA PARENTHESE.");
        return -1;
    }
    nthen = r;

    /* The closing line may carry `else (`. Anything else after ')' is a line
     * cmd would not accept, so it is refused rather than ignored. */
    char tail[BAT_LINE_MAX];
    int tl = close_n < BAT_LINE_MAX - 1 ? close_n : BAT_LINE_MAX - 1;
    for (int i = 0; i < tl; i++)
        tail[i] = close_at[i];
    tail[tl] = '\0';
    while (tl > 0 && (tail[tl - 1] == ' ' || tail[tl - 1] == '\r'))
        tail[--tl] = '\0';           /* `) else (   ` is still `else (`; a
                                      * CRLF checkout ends it with a \r     */
    const char *q = tail;
    while (*q == ' ')
        q++;
    q++;                             /* the ')' itself */
    while (*q == ' ')
        q++;
    int has_else = 0;
    if (*q != '\0') {
        if (!is_word(q, "else")) {
            serial_write("shell: batch block refused - text after )\n");
            put_line("BLOC INVALIDE: TEXTE APRES LA PARENTHESE.");
            return -1;
        }
        q += 4;
        while (*q == ' ')
            q++;
        if (*q != '(' || q[1] != '\0') {
            serial_write("shell: batch block refused - else wants ( )\n");
            put_line("ELSE ATTEND UN BLOC ENTRE PARENTHESES.");
            return -1;
        }
        has_else = 1;
        r = bat_collect(pp, else_sp, BAT_MAX_LINES, &close_at, &close_n);
        if (r < 0) {
            serial_write("shell: batch block refused - else block not closed\n");
            put_line("BLOC ELSE NON FERME.");
            return -1;
        }
        nelse = r;
    }

    int clen = 0;
    while (cond[clen] != '\0')
        clen++;
    int answer = do_if(cond, &clen, "batch");
    if (answer == IF_BAD)
        return -1;

    serial_write("shell: batch block lines ");
    serial_write_dec((uint64_t)nthen);
    serial_write(", else ");
    serial_write_dec((uint64_t)nelse);
    serial_write(answer == IF_YES ? " -> then\n" :
                 has_else ? " -> else\n" : " -> nothing\n");

    if (answer == IF_YES)
        return bat_block_lines(then_sp, nthen, args, lines, echo);
    if (has_else)
        return bat_block_lines(else_sp, nelse, args, lines, echo);

    serial_write("shell: batch block not taken and no else\n");
    return 0;
}

/* Run one script text at `depth`. This is the whole reader, moved out of
 * cmd_bat() so a CALL can enter it again with its own text, arguments and
 * budget: the caller's line pointer lives on this function's stack, so a
 * recursive call cannot move the caller's reader. `name` is %0. */
static void bat_run_text(const char *path, char *text, const char *name,
                         int argc, const char *const *argv, int depth)
{
    char line[BAT_LINE_MAX];
    char work[BAT_LINE_MAX];
    struct bat_args args;
    struct bat_ret {
        const char *at;
        struct bat_args args;
        char label[BAT_ARG_MAX];
    } rets[BAT_CALL_MAX];
    int nret = 0;
    int ran = 0, lines = 0, jumps = 0;
    int saved_depth = bat_depth;
    int saved_active = bat_active;
    int env_base = env_depth;
    int echo_saved = bat_echo_on;
    int delayed_saved = delayed_expand;
    struct bat_args *saved_cur = batch_args_cur;
    const char *saved_text = bat_cur_text;
    char saved_path[BAT_PATH_MAX];
    { int k = 0; while (bat_cur_path[k] && k < BAT_PATH_MAX - 1) { saved_path[k] = bat_cur_path[k]; k++; } saved_path[k] = '\0'; }
    const char *p = text;

    bat_depth = depth;
    bat_active = 1;
    bat_cur_text = text;
    { int k = 0; while (path != NULL && path[k] && k < BAT_PATH_MAX - 1) { bat_cur_path[k] = path[k]; k++; } bat_cur_path[k] = '\0'; }
    bat_goto_req[0] = '\0';
    bat_exit_req = 0;
    bat_args_init(&args, name, path, argc, argv);
    batch_args_cur = &args;
    bat_echo_on = 1;                 /* each script starts echoing, like cmd */

    while (*p != '\0' && bat_exit_depth != depth) {
        int l = 0;
        while (*p != '\0' && *p != '\n') {
            if (*p != '\r' && l < BAT_LINE_MAX - 1)
                line[l++] = *p;
            p++;
        }
        if (*p == '\n')
            p++;
        line[l] = '\0';

        /* Lot 18 : FOR ... DO ( bloc multi-lignes ). Les lignes du bloc sont
         * recoltees jusqu'a ')', jointes par '\n' dans la ligne FOR, puis
         * batch_for_body les rejoue une par une pour chaque element. */
        if (is_word(line, "for")) {
            int e = l;
            while (e > 0 && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
            if (e > 0 && line[e - 1] == '(') {
                int k = e - 1;
                while (k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\t')) k--;
                int w = k;
                while (w > 0 && line[w - 1] != ' ' && line[w - 1] != '\t') w--;
                if (k - w == 2 && upper(line[w]) == 'D' && upper(line[w + 1]) == 'O') {
                    int blen = l;
                    int depth = 1;
                    int overflow = 0;
                    while (*p != '\0') {
                        const char *ls = p;
                        const char *le = p;
                        while (*le != '\0' && *le != '\n') le++;
                        const char *q = le;
                        if (*q == '\n') q++;
                        int a = 0;
                        while (ls + a < le && (ls[a] == ' ' || ls[a] == '\t')) a++;
                        int b = (int)(le - ls);
                        while (b > a && (ls[b - 1] == '\r' || ls[b - 1] == ' ' || ls[b - 1] == '\t')) b--;
                        p = q;
                        int net = 0, inq = 0;
                        for (int x = a; x < b; x++) {
                            char c = ls[x];
                            if (c == '"') inq = !inq;
                            else if (!inq && c == '(') net++;
                            else if (!inq && c == ')') net--;
                        }
                        if (b - a == 1 && ls[a] == ')') net = -1;
                        if (depth + net <= 0) {
                            if (blen < BAT_LINE_MAX - 1) line[blen++] = ')';
                            break;
                        }
                        depth += net;
                        if (b > a) {
                            if (blen + (b - a) + 2 >= BAT_LINE_MAX) {
                                overflow = 1;
                                break;
                            }
                            line[blen++] = '\n';
                            for (int x = a; x < b; x++) line[blen++] = ls[x];
                        }
                    }
                    if (overflow) {
                        serial_write("shell: batch for block refused - too long\n");
                        put_line("BLOC FOR TROP LONG.");
                    }
                    line[blen] = '\0';
                    l = blen;
                }
            }
        }

        if (l == 0)
            continue;                 /* a blank line is not a command */

        /* `::` is cmd's fake label used as a comment: skip it before the
         * label detector so it is not reported as a real label. */
        {
            const char *cm = line;
            while (*cm == ' ') cm++;
            if (cm[0] == ':' && cm[1] == ':') {
                serial_write("shell: batch comment skipped\n");
                continue;
            }
        }

        /* A label is a place for GOTO and CALL :label to land, not a command. */
        char label[BAT_LINE_MAX];
        if (bat_label(line, label, sizeof label)) {
            serial_write("shell: batch label '");
            serial_write(label);
            serial_write("'\n");
            continue;
        }

        /* '@' suppresses the echo of this one line; strip it before anything
         * else so the built-in test and the program both see the real command. */
        const char *body = line;
        int suppress = 0;
        if (line[0] == '@') {
            suppress = 1;
            body++;
        }

        int wl = bat_expand(body, work, sizeof work, &args);
        if (is_word(work, "shift")) {
            bat_shift_args(&args, work);
            continue;
        }
        int is_goto = is_word(work, "goto");
        int is_local = bat_call_local(work) && !bat_call_operators(work);

        /* GOTO is steering, not a command: it may bounce forever and spend no
         * command budget, which is exactly why it has its own cap inside
         * bat_do_goto(). Everything else still pays BAT_MAX_LINES here, before
         * it is echoed or run. */
        if (!is_goto) {
            if (lines >= BAT_MAX_LINES) {
                serial_write("shell: batch stopped at ");
                serial_write_dec((uint64_t)BAT_MAX_LINES);
                serial_write(" lines, more in ");
                serial_write(path);
                serial_write("\n");
                put_line("SCRIPT TROP LONG: LIMITE ATTEINTE.");
                break;
            }
            lines++;
        }

        /* ';' is cmd.exe's comment character, and the line says so on the serial
         * port rather than vanishing: a transcript with holes in it is a
         * transcript you cannot trust. */
        if (line[0] == ';') {
            serial_write("shell: batch comment skipped\n");
            continue;
        }

        if (bat_echo_on && !suppress) {
            char echo[BAT_LINE_MAX + 3];
            int e = 0;
            echo[e++] = '>';
            echo[e++] = ' ';
            for (int k = 0; work[k] != '\0' && e < BAT_LINE_MAX; k++)
                echo[e++] = work[k];
            echo[e] = '\0';
            put_line(echo);
        }

        /* A whole-line GOTO moves the reader and ends this iteration. `:eof`
         * ends the script, unless a CALL :label is suspended, in which case it
         * is cmd's RETURN: the saved position and arguments come back. The
         * target pointer is into `text`, which the reader owns and never
         * re-reads, so a jump cannot dangle. */
        if (is_goto) {
            int g = bat_do_goto(work, text, &p, &jumps);
            if (g == 1)
                continue;
if (g == 2 && bat_exit_req) {
            bat_exit_req = 0;
            shell_set_errorlevel(bat_exit_code);
            shell_hold_errorlevel();
            serial_write("shell: batch exit /b ");
            serial_write_dec((uint64_t)(bat_exit_code < 0 ? -bat_exit_code : bat_exit_code));
            serial_write("\n");
        }
            if (g == 2 && nret > 0) {
                nret--;
                p = rets[nret].at;
                args = rets[nret].args;
                serial_write("shell: batch return from :");
                serial_write(rets[nret].label);
                serial_write("\n");
                continue;
            }
            break;
        }

        /* CALL :label runs a subroutine of this same file and returns at
         * `goto :eof`. It is reader steering, so a branch or a block cannot
         * carry one (batch_run refuses those, and bat_block_lines refuses its
         * own). */
        if (is_local) {
            if (nret >= BAT_CALL_MAX) {
                serial_write("shell: batch call refused - label nesting\n");
                put_line("TROP D'APPELS DE LABEL IMBRIQUES.");
                break;
            }

            char *q = work + 4;
            while (*q == ' ')
                q++;
            q++;                     /* ':' */
            char *lab = q;
            while (*q != '\0' && *q != ' ')
                q++;
            if (*q == ' ')
                *q++ = '\0';
            while (*q == ' ')
                q++;
            const char *cargv[BAT_ARGS - 1];
            int cargc = 0;
            while (*q != '\0' && cargc < BAT_ARGS - 1) {
                cargv[cargc++] = q;
                while (*q != '\0' && *q != ' ')
                    q++;
                if (*q == ' ')
                    *q++ = '\0';
                while (*q == ' ')
                    q++;
            }

            /* The transcript names a label the way the reader stores it:
             * folded to upper case, so `call :sub` and `goto SUB` report the
             * same place. The search itself folds both sides anyway. */
            int llen = 0;
            while (lab[llen] != '\0')
                llen++;
            char shown[BAT_ARG_MAX];
            upper_word(shown, sizeof shown, lab, llen);

            int ln = 0;
            const char *to = bat_find_label(text, shown, &ln);
            if (to == NULL) {
                serial_write("shell: batch call :");
                serial_write(shown);
                serial_write(" - no such label\n");
                put_line("LABEL INTROUVABLE POUR CALL.");
                shell_set_errorlevel(1);
                break;
            }

            char script[BAT_ARG_MAX];
            bat_arg_copy(script, args.v[0]);
            rets[nret].at = p;
            rets[nret].args = args;
            bat_arg_copy(rets[nret].label, shown);
            nret++;
            char path_keep[BAT_PATH_MAX];
            { int pk = 0; while (args.path[pk] && pk < BAT_PATH_MAX - 1) { path_keep[pk] = args.path[pk]; pk++; } path_keep[pk] = '\0'; }
            bat_args_init(&args, script, path_keep, cargc, cargv);
            p = to;
            serial_write("shell: batch call :");
            serial_write(shown);
            serial_write(" -> line ");
            serial_write_dec((uint64_t)ln);
            serial_write("\n");
            continue;
        }

        /* A block head owns the lines after it: collect them before running
         * anything, so `if false (` really skips the body instead of leaving
         * its lines to be executed as commands. */
        char cond[BAT_LINE_MAX];
        if (is_word(work, "if") && bat_block_open(work, cond, sizeof cond)) {
            int br = bat_block_run(cond, &p, &args, &lines, bat_echo_on);
            if (br < 0)
                break;               /* the body could not be parsed: stop   */
            ran += br;
            if (bat_exit_depth == depth) break;
            if (bat_goto_req[0] != '\0') {
                char gline[BAT_LINE_MAX];
                int gn = 0;
                while (bat_goto_req[gn] != '\0' && gn < BAT_LINE_MAX - 1) { gline[gn] = bat_goto_req[gn]; gn++; }
                gline[gn] = '\0';
                bat_goto_req[0] = '\0';
                int g = bat_do_goto(gline, text, &p, &jumps);
                if (g == 1) continue;
                if (g == 2 && bat_exit_req) {
                    bat_exit_req = 0;
                    shell_set_errorlevel(bat_exit_code);
                    shell_hold_errorlevel();
                    serial_write("shell: batch exit /b ");
                    serial_write_dec((uint64_t)(bat_exit_code < 0 ? -bat_exit_code : bat_exit_code));
                    serial_write("\n");
                }
if (g == 2 && bat_exit_req) {
                bat_exit_req = 0;
                shell_set_errorlevel(bat_exit_code);
                shell_hold_errorlevel();
                serial_write("shell: batch exit /b ");
                serial_write_dec((uint64_t)(bat_exit_code < 0 ? -bat_exit_code : bat_exit_code));
                serial_write("\n");
            }
                if (g == 2 && nret > 0) {
                    nret--;
                    p = rets[nret].at;
                    args = rets[nret].args;
                    serial_write("shell: batch return from :");
                    serial_write(rets[nret].label);
                    serial_write("\n");
                    continue;
                }
                break;
            }
            continue;
        }

        /* Everything after the echo lives in batch_run(): cmd's IF decides
         * whether the rest of the line runs at all, the batch built-ins (ECHO
         * ON/OFF, SET, REM) never reach a program, CALL starts another script,
         * and a FOR runs one batch_run() per item. Spaces become NULs inside
         * `work` there, which is fine: this buffer is rewritten from `text` on
         * the next iteration. */
        ran += batch_run(work, wl);
        if (bat_exit_depth == depth) break;
        if (bat_goto_req[0] != '\0') {
            char gline[BAT_LINE_MAX];
            int gn = 0;
            while (bat_goto_req[gn] != '\0' && gn < BAT_LINE_MAX - 1) { gline[gn] = bat_goto_req[gn]; gn++; }
            gline[gn] = '\0';
            bat_goto_req[0] = '\0';
            int g = bat_do_goto(gline, text, &p, &jumps);
            if (g == 1) continue;
if (g == 2 && bat_exit_req) {
            bat_exit_req = 0;
            shell_set_errorlevel(bat_exit_code);
            shell_hold_errorlevel();
            serial_write("shell: batch exit /b ");
            serial_write_dec((uint64_t)(bat_exit_code < 0 ? -bat_exit_code : bat_exit_code));
            serial_write("\n");
        }
            if (g == 2 && nret > 0) {
                nret--;
                p = rets[nret].at;
                args = rets[nret].args;
                serial_write("shell: batch return from :");
                serial_write(rets[nret].label);
                serial_write("\n");
                continue;
            }
            break;
        }
    }

    if (bat_exit_depth == depth) {
        bat_exit_depth = -1;
        shell_set_errorlevel(bat_exit_code);
        shell_hold_errorlevel();
        serial_write("shell: batch exit /b ");
        serial_write_dec((uint64_t)(bat_exit_code < 0 ? -bat_exit_code : bat_exit_code));
        serial_write("\n");
    }

    /* A setlocal the script forgot to close is scoped to the script, exactly
     * as cmd scopes it; the caller's echo state comes back too. */
    env_pop_to(env_base);
    bat_echo_on = echo_saved;
    delayed_expand = delayed_saved;

    serial_write("shell: batch ran ");
    serial_write_dec((uint64_t)ran);
    serial_write(" commands from ");
    serial_write(path);
    serial_write("\n");
    bat_depth = saved_depth;
    bat_active = saved_active;
    batch_args_cur = saved_cur;
    bat_cur_text = saved_text;
    { int k = 0; while (saved_path[k] && k < BAT_PATH_MAX - 1) { bat_cur_path[k] = saved_path[k]; k++; } bat_cur_path[k] = '\0'; }
}

/* CALL :label depuis un corps FOR /F ou un bloc IF (lot 17). Le lecteur du
 * script en cours n'est pas sur la pile d'appel : on relance bat_run_text()
 * sur le texte a partir du label, avec ses propres arguments et un niveau
 * de plus ; goto :eof termine ce niveau et rend la main au corps appelant. */
static void bat_call_label_inline(char *work)
{
    char *q = work + 4;
    while (*q == ' ')
        q++;
    if (*q != ':')
        return;
    q++;
    char *lab = q;
    while (*q != '\0' && *q != ' ')
        q++;
    if (*q == ' ')
        *q++ = '\0';
    while (*q == ' ')
        q++;
    const char *cargv[BAT_ARGS - 1];
    int cargc = 0;
    while (*q != '\0' && cargc < BAT_ARGS - 1) {
        cargv[cargc++] = q;
        while (*q != '\0' && *q != ' ')
            q++;
        if (*q == ' ')
            *q++ = '\0';
        while (*q == ' ')
            q++;
    }
    int llen = 0;
    while (lab[llen] != '\0')
        llen++;
    char shown[BAT_ARG_MAX];
    upper_word(shown, sizeof shown, lab, llen);
    if (bat_cur_text == NULL) {
        serial_write("shell: batch call refused - a label needs a script line\n");
        put_line("CALL :LABEL DOIT ETRE DANS UN SCRIPT.");
        shell_set_errorlevel(1);
        return;
    }
    int ln = 0;
    const char *to = bat_find_label(bat_cur_text, shown, &ln);
    if (to == NULL) {
        serial_write("shell: batch call :");
        serial_write(shown);
        serial_write(" - no such label\n");
        put_line("LABEL INTROUVABLE POUR CALL.");
        shell_set_errorlevel(1);
        return;
    }
    int level = bat_depth + 1;
    if (level > BAT_CALL_MAX) {
        serial_write("shell: batch call refused - label nesting\n");
        put_line("TROP D'APPELS DE LABEL IMBRIQUES.");
        shell_set_errorlevel(1);
        return;
    }
    char path_copy[BAT_PATH_MAX];
    { int k = 0; while (bat_cur_path[k] && k < BAT_PATH_MAX - 1) { path_copy[k] = bat_cur_path[k]; k++; } path_copy[k] = '\0'; }
    char script[BAT_ARG_MAX];
    const char *base = bat_cur_path;
    int k = 0;
    while (base[k] && k < BAT_ARG_MAX - 1) { script[k] = base[k]; k++; }
    script[k] = '\0';
    serial_write("shell: batch call :");
    serial_write(shown);
    serial_write(" -> line ");
    serial_write_dec((uint64_t)ln);
    serial_write(" inline\n");
    bat_run_text(path_copy, (char *)to, script, cargc, cargv, level);
}

/* CALL <script> [words...] from a script line or the prompt. The callee gets
 * its own text buffer one level up, its own budgets, and comes back here. */
static void bat_call_script(const char *name, int argc, const char *const *argv)
{
    char path[BAT_PATH_MAX];
    if (bat_path(name, path, sizeof path) == 0) {
        serial_write("shell: batch call refused - bad script name\n");
        put_line("NOM DE SCRIPT INVALIDE: DES LETTRES, CHIFFRES OU _.");
        return;
    }
    int level = bat_depth + 1;
    if (level > BAT_CALL_MAX) {
        serial_write("shell: batch call refused - depth limit\n");
        put_line("TROP D'APPELS IMBRIQUES.");
        shell_set_errorlevel(1);
        return;
    }
    int have = bat_load(path, bat_pool[level], BAT_MAX);
    if (have < 0) {
        serial_write("shell: batch call refused - no such script ");
        serial_write(path);
        serial_write("\n");
        put_line("SCRIPT APPELE INTROUVABLE.");
        shell_set_errorlevel(1);
        return;
    }
    serial_write("shell: batch call ");
    serial_write(path);
    serial_write(" (");
    serial_write_dec((uint64_t)have);
    serial_write(" bytes) level ");
    serial_write_dec((uint64_t)level);
    serial_write(" args ");
    serial_write_dec((uint64_t)argc);
    serial_write("\n");
    bat_run_text(path, bat_pool[level], name, argc, argv, level);
    serial_write("shell: batch call done ");
    serial_write(path);
    serial_write("\n");
}

/* Split a CALL line into its script name and words. `work` is this reader's
 * buffer: NUL-ing the spaces is safe because the next line overwrites it. */
static void bat_call_line(char *work)
{
    char *p = work + 4;
    while (*p == ' ')
        p++;
    if (*p == '\0') {
        serial_write("shell: batch call refused - no script name\n");
        put_line("CALL ATTEND UN NOM DE SCRIPT.");
        return;
    }
    char *name = p;
    while (*p != '\0' && *p != ' ')
        p++;
    if (*p == ' ')
        *p++ = '\0';
    while (*p == ' ')
        p++;
    const char *cargv[BAT_ARGS - 1];
    int cargc = 0;
    while (*p != '\0' && cargc < BAT_ARGS - 1) {
        cargv[cargc++] = p;
        while (*p != '\0' && *p != ' ')
            p++;
        if (*p == ' ')
            *p++ = '\0';
        while (*p == ' ')
            p++;
    }
    bat_call_script(name, cargc, cargv);
}

static void cmd_bat(int argc, const char *const *argv)
{
    if (argc < 2) {
        put_line("USAGE: BAT <NOM>  EXECUTE /TMP/<NOM>.BAT");
        return;
    }

    char path[BAT_PATH_MAX];
    if (bat_path(argv[1], path, sizeof path) == 0) {
        put_line("NOM DE SCRIPT INVALIDE: DES LETTRES, CHIFFRES OU _.");
        serial_write("shell: bad batch name ");
        serial_write(argv[1]);
        serial_write("\n");
        return;
    }

    int have = bat_load(path, bat_pool[0], BAT_MAX);
    if (have < 0) {
        put_line("FICHIER DE SCRIPT INTROUVABLE.");
        serial_write("shell: no batch file ");
        serial_write(path);
        serial_write("\n");
        return;
    }

    serial_write("shell: batch file ");
    serial_write(path);
    serial_write(" (");
    serial_write_dec((uint64_t)have);
    serial_write(" bytes)\n");

    {
        /* Lot 17 : la ligne de commande courante vue par le script. */
        const char *old = env_get("CMDCMDLINE");
        char oldv[BAT_ENV_VAL]; int on = 0;
        if (old != NULL) { while (old[on] && on < BAT_ENV_VAL - 1) { oldv[on] = old[on]; on++; } }
        oldv[on] = '\0';
        char cl[BAT_ENV_VAL]; int cn = 0;
        const char *pre = "C:\\Windows\\system32\\cmd.exe /c ";
        for (int k = 0; pre[k] && cn < BAT_ENV_VAL - 1; k++) cl[cn++] = pre[k];
        if (path[0] == '/' && cn < BAT_ENV_VAL - 3) { cl[cn++] = 'C'; cl[cn++] = ':'; }
        for (int k = 0; path[k] && cn < BAT_ENV_VAL - 1; k++) cl[cn++] = path[k] == '/' ? '\\' : path[k];
        cl[cn] = '\0';
        env_set("CMDCMDLINE", 10, cl);
        serial_write("shell: cmdcmdline ");
        serial_write(cl);
        serial_write("\n");
        bat_run_text(path, bat_pool[0], argv[1], argc - 2, argv + 2, 0);
        if (old != NULL) env_set("CMDCMDLINE", 10, oldv);
    }
}

/* Run a .bat file from any path, used by the desktop file association. */
int shell_run_bat_file(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return -1;
    if (!vfs_exists(path)) {
        serial_write("shell: no batch file ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    int have = bat_load(path, bat_pool[0], BAT_MAX);
    if (have < 0) {
        serial_write("shell: no batch file ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    serial_write("shell: batch file ");
    serial_write(path);
    serial_write(" (");
    serial_write_dec((uint64_t)have);
    serial_write(" bytes)\n");
    char name[BAT_NAME_MAX];
    const char *base = shell_base(path);
    int ni = 0;
    while (base[ni] != '\0' && base[ni] != '.' && ni < BAT_NAME_MAX - 1) {
        name[ni] = base[ni];
        ni++;
    }
    name[ni] = '\0';
    if (ni == 0) {
        name[0] = 'b';
        name[1] = 'a';
        name[2] = 't';
        name[3] = '\0';
    }
    bat_run_text(path, bat_pool[0], name, 0, NULL, 0);
    return 0;
}

/* One resolved prompt line: FOR first (it is a loop, not a command), then
 * cmd's IF, then the two prompt built-ins, then the program. The FOR body goes
 * back through this same function, which is why `for %i in (a) do if ...` works
 * and why a body cannot open a second FOR. */
static int prompt_for_body(char *line, int len);

static void prompt_one(char *work, int len)
{
    /* A POSIX-shell line carries its own operators and quotes; do not let the
     * cmd redirection/pipe scanner eat them before /bin/sh sees the script. */
    if (sh_try_raw(work, len, "from the prompt"))
        return;
    if (is_word(work, "for")) {
        if (for_depth > 0) {
            serial_write("shell: prompt for refused - no nested for\n");
            put_line("PAS DE FOR DANS UN FOR.");
            return;
        }
        for_depth++;
        do_for(work, &len, "prompt", prompt_for_body);
        for_depth--;
        return;
    }

    /* A block needs the lines that follow, and the prompt has only the one a
     * person typed. Saying so beats reading `if x (` as a condition whose
     * command is a program named '('. */
    char block_cond[BAT_LINE_MAX];
    if (is_word(work, "if") && bat_block_open(work, block_cond, sizeof block_cond)) {
        serial_write("shell: prompt block refused - a block is a script line\n");
        put_line("UN BLOC VA DANS UN SCRIPT, PAS A L'INVITE.");
        return;
    }

    int cond = do_if(work, &len, "prompt");
    if (cond != IF_YES && cond != IF_NONE)
        return;

    /* There is no script to jump in at the prompt, and cmd has no prompt GOTO
     * either. This check sits after IF so a typed `if … goto x` is refused by
     * name too, instead of falling through to a program called goto. */
    if (is_word(work, "goto")) {
        serial_write("shell: prompt goto refused - a script keyword\n");
        put_line("GOTO N'EXISTE QUE DANS UN SCRIPT.");
        return;
    }

    /* CALL runs another script and comes back, so a typed `call demo` really
     * returns to the prompt. A label is a place in a script and not in the
     * prompt, and the operators are refused here for the reason the batch
     * dispatcher refuses them: a call is a sequence, not a stage. */
    if (is_word(work, "call")) {
        if (bat_call_local(work)) {
            serial_write("shell: prompt call refused - a label needs a script\n");
            put_line("CALL :LABEL N'EXISTE QUE DANS UN SCRIPT.");
            return;
        }
        if (!bat_call_operators(work)) {
            bat_call_line(work);
            return;
        }
    }

    if (is_word(work, "set")) {
        const char *sa = work + 3;
        while (*sa == ' ' || *sa == '\t') sa++;
        if (sa[0] == '/' && upper(sa[1]) == 'A' &&
            (sa[2] == ' ' || sa[2] == '\t' || sa[2] == '\0')) {
            batch_builtin(work);
            return;
        }
    }

    if (pipe_present(work, len)) {
        pipeline_run(work, len);
        redir_end();
        input_end();
        return;
    }

    int in = input_begin(work, &len);
    if (in < 0)
        return;

    int r = redir_begin(work, &len);
    if (r < 0) {
        input_end();
        return;
    }

    if (is_word(work, "call")) {
        bat_call_line(work);
        redir_end();
        input_end();
        return;
    }

    if (!do_setlocal(work, "prompt") && !do_endlocal(work, "prompt") &&
        !do_set(work, "prompt") && !do_setx(work, "prompt") && !do_type(work) &&
        !do_assoc(work, "prompt") && !do_ftype(work, "prompt"))
        run_line(work, len, "from the prompt");
    redir_end();
    input_end();
}


/* SET /A porte ses propres operateurs &&, ||, | : la ligne ne doit pas etre
 * coupee en chaine de commandes avant d'atteindre do_set_a(). Lot 15. */
static int set_a_line(const char *w)
{
    if (!is_word(w, "set"))
        return 0;
    const char *s = w + 3;
    while (*s == ' ' || *s == '\t') s++;
    return s[0] == '/' && upper(s[1]) == 'A' &&
           (s[2] == ' ' || s[2] == '\t' || s[2] == '\0');
}

static void prompt_run(char *work, int len)
{
    if (chain_has(work, len) && !set_a_line(work)) {
        chain_run(work, len, 0);
        return;
    }
    prompt_one(work, len);
}

static int prompt_for_body(char *line, int len)
{
    prompt_run(line, len);
    return 1;                 /* one iteration, for the FOR summary line */
}

static void execute(void)
{
    input[input_len] = '\0';

    /* Echo the prompt line into the scrollback first, so history reads
     * like a transcript instead of a series of answers. */
    /* Room for prompt + a full input line so surf_row() can auto-wrap it. */
    char echo[SHELL_COLS * 2 + 8];
    char prompt[40];
    shell_prompt_text(prompt, sizeof prompt);
    int n = 0;
    for (int i = 0; prompt[i] != '\0' && n < SHELL_COLS - 2; i++)
        echo[n++] = prompt[i];
    echo[n++] = ' ';
    for (int i = 0; i < input_len && n < SHELL_COLS * 2 - 2; i++)
        echo[n++] = input[i];
    echo[n] = '\0';
    put_line(echo);

    if (input_len != 0) {
        /* Expand %VAR% on the typed line first, so what the built-ins see and
         * what run_line dispatches is the resolved form - cmd expands a typed
         * `echo %x%` before it ever reaches ECHO. Only DEFINED names change; an
         * undefined one stays literal so a line that merely carries a percent
         * (like the `save ... echo %x%` that builds a script) is untouched. The
         * `shell: prompt exec '<resolved>'` row is written ONLY when something
         * actually expanded, so a plain command adds no noise to the transcript
         * the other scenarios read. `resolved` is a local copy: run_line will
         * NUL its spaces in place, and the caller's `input` stays pristine for
         * the scrollback echo that already happened above. */
        char resolved[SHELL_COLS * 2 + 1];
        int rl = prompt_expand(input, resolved, sizeof resolved);
        keep_errorlevel = 0;
        if (strcmp(resolved, input) != 0) {
            serial_write("shell: prompt exec '");
            serial_write(resolved);
            serial_write("'\n");
        }
        /* The two cmd built-ins a person reaches for at the keyboard, checked
         * on the resolved line before the tokeniser cuts values in half: `set`
         * defines or lists a session variable, `type` prints a file. Neither
         * is a /bin program, so they live on the prompt path only — a typed
         * `echo` is still /bin/echo, and the batch reader keeps its own copy
         * of `set` via do_set(work, "batch"). The origin tag on anything that
         * still runs ("from the prompt") is what keeps a typed launch
         * distinguishable from a scripted one in the transcript. */
        /* `IF` is not a script-only word on a real cmd, and `resolved` is this
         * scope's own buffer, so a yes can shorten the typed line in place and
         * the built-ins below read the command the condition chose. A no spends
         * the line; a line that is not a condition at all falls through exactly
         * as it did one release ago. A FOR line and a FOR body take the same
         * door - prompt_run() is the prompt's copy of batch_run() - so a typed
         * loop starts real processes with the shell as their parent, exactly
         * like a scripted one. */
        if (ps_mode)
            ps_exec_line(resolved);
        else
            prompt_run(resolved, rl);
    }

    input_len = 0;
    input_pos = 0;
    input[0] = '\0';
    term.dirty = 1;
}

/* A whole line from somewhere that is not the keyboard - the Run dialog. The
 * prompt's own half-typed line is saved and put back, so opening Win+R in the
 * middle of a command does not eat it; the line is not added to history,
 * because a dialog is not the prompt. Everything else is the same execute()
 * path a keystroke takes, which is the point. */
int shell_exec_line(const char *line)
{
    char saved[SHELL_COLS + 1];
    int saved_len = input_len;
    int saved_pos = input_pos;
    int n = 0;

    if (line == NULL || line[0] == '\0')
        return -1;

    for (int i = 0; i <= saved_len && i < SHELL_COLS; i++)
        saved[i] = input[i];
    saved[SHELL_COLS] = '\0';

    while (line[n] != '\0' && n < SHELL_COLS - 1) {
        input[n] = line[n];
        n++;
    }
    input[n] = '\0';
    input_len = n;
    input_pos = n;

    execute();

    for (int i = 0; i <= saved_len && i < SHELL_COLS; i++)
        input[i] = saved[i];
    input_len = saved_len;
    input_pos = saved_pos;
    term.dirty = 1;
    return 0;
}


/* v0.1.460: used by Explorer's "Open in Terminal" / "Open in Command
 * Prompt": position the existing prompt in the chosen folder. */
int shell_set_cwd(const char *path)
{
    char resolved[96];
    if (!path || path[0] == '\0' || shell_path(path, resolved, sizeof resolved) != 0 ||
        !shell_is_dir(resolved)) {
        serial_write("shell: cwd refused ");
        serial_write(path ? path : "");
        serial_write("\n");
        return -1;
    }
    int n = 0;
    while (resolved[n] && n < SHELL_CWD_MAX - 1) { shell_cwd[n] = resolved[n]; n++; }
    shell_cwd[n] = '\0';
    char shown[96];
    shell_cwd_text(shown, sizeof shown);
    serial_write("shell: cwd ");
    serial_write(shown);
    serial_write("\n");
    term.dirty = 1;
    return 0;
}

/* --- public ------------------------------------------------------------ */

void shell_set_user(const char *name)
{
    int i = 0;
    if (name) while (name[i] && i < 31) { shell_user[i] = name[i]; i++; }
    shell_user[i] = '\0';
    int ci = 0;
    const char *pre = "Users/";
    for (; pre[ci] != '\0' && ci < SHELL_CWD_MAX - 1; ci++) shell_cwd[ci] = pre[ci];
    for (int k = 0; shell_user[k] != '\0' && ci < SHELL_CWD_MAX - 1; k++) shell_cwd[ci++] = shell_user[k];
    shell_cwd[ci] = '\0';
    serial_write("shell: user ");
    serial_write(shell_user);
    serial_write("\n");
}

void shell_init(void)
{
    surf_clear(&term);
    surf_sb_enable(&term);
    surf_sb_enable(&term_other);
    shell_cwd[0] = '\0';
    /* Utilisateur par defaut: compte des Reglages (modifiable). */
    const char *defu = settings_account_name();
    int ui = 0;
    for (; defu[ui] != '\0' && ui < 31; ui++) shell_user[ui] = defu[ui];
    shell_user[ui] = '\0';
    /* Settings persist on the writable disk: /settings.ini overrides the
     * read-only /etc/reglages.ini shipped in the initrd. A missing or
     * corrupt file simply leaves the defaults in place. */
    int64_t ufd = vfs_open("/settings.ini");
    if (ufd < 0)
        ufd = vfs_open("/etc/reglages.ini");
    if (ufd >= 0) {
        char buf[512];
        int64_t n = vfs_read(ufd, buf, sizeof(buf) - 1);
        vfs_close(ufd);
        if (n > 0) {
            buf[n] = '\0';
            /* find [utilisateur] section nom= */
            char *p = buf;
            int insec = 0;
            while (*p) {
                if (*p == '[') {
                    insec = (strncmp(p, "[utilisateur]", 13) == 0) || (strncmp(p, "[compte]", 8) == 0);
                }
                if (insec && (p == buf || p[-1] == '\n')) {
                    if (strncmp(p, "nom=", 4) == 0) {
                        p += 4;
                        int k = 0;
                        while (*p && *p != '\n' && *p != '\r' && k < 31) shell_user[k++] = *p++;
                        shell_user[k] = '\0';
                    }
                }
                p++;
            }
        }
    }
    serial_write("shell: user ");
    serial_write(shell_user);
    serial_write("\n");

    /* CWD par defaut: C:\Users\<nom> */
    int ci = 0;
    const char *pre = "Users/";
    for (; pre[ci] != '\0' && ci < SHELL_CWD_MAX - 1; ci++) shell_cwd[ci] = pre[ci];
    for (int k = 0; shell_user[k] != '\0' && ci < SHELL_CWD_MAX - 1; k++) shell_cwd[ci++] = shell_user[k];
    shell_cwd[ci] = '\0';
    env_depth = 0;
    env_count = 0;
    delayed_expand = 0;
    /* Lot 17 : %cmdcmdline% est la ligne qui a lance cmd.exe. */
    env_set("CMDCMDLINE", 10, "C:\\Windows\\system32\\cmd.exe");
    {
        char sys_path[64] = "", user_path[64] = "";
        int sn = settings_setx_count_ex(1);
        for (int i = 0; i < sn; i++) {
            char nm[24], val[64];
            if (!settings_setx_get_at_ex(1, i, nm, (int)sizeof nm, val, (int)sizeof val)) continue;
            if (strcmp(nm, "PATH") == 0) {
                int k = 0; while (val[k] && k < (int)sizeof sys_path - 1) { sys_path[k] = val[k]; k++; }
                sys_path[k] = '\0';
            }
            int nl = 0; while (nm[nl]) nl++;
            env_set(nm, nl, val);
        }
        sn = settings_setx_count();
        for (int i = 0; i < sn; i++) {
            char nm[24], val[64];
            if (!settings_setx_get_at(i, nm, (int)sizeof nm, val, (int)sizeof val)) continue;
            if (strcmp(nm, "PATH") == 0) {
                int k = 0; while (val[k] && k < (int)sizeof user_path - 1) { user_path[k] = val[k]; k++; }
                user_path[k] = '\0';
            }
            int nl = 0; while (nm[nl]) nl++;
            env_set(nm, nl, val);
        }
        if (sys_path[0] == '\0') {
            const char *defp = "C:\\Windows\\system32;C:\\Windows";
            int dk = 0; while (defp[dk] && dk < (int)sizeof sys_path - 1) { sys_path[dk] = defp[dk]; dk++; }
            sys_path[dk] = '\0';
        }
        if (user_path[0] != '\0') {
            char comb[130]; int cn = 0;
            for (int k = 0; sys_path[k] && cn < (int)sizeof comb - 1; k++) comb[cn++] = sys_path[k];
            if (cn > 0 && comb[cn - 1] != ';' && cn < (int)sizeof comb - 1) comb[cn++] = ';';
            for (int k = 0; user_path[k] && cn < (int)sizeof comb - 1; k++) comb[cn++] = user_path[k];
            comb[cn] = '\0';
            env_set("PATH", 4, comb);
            serial_write("shell: path user propagated sys+user\n");
        } else {
            env_set("PATH", 4, sys_path);
        }
    }
    ps_mode = 0;
    shell_child_count = 0;

    /* The shell takes its place in the process table before anything can be
     * typed, and the claim it makes is the one the rest of this file depends
     * on: a slot with a pid means the programs started here have a parent, so
     * they may spawn, wait and kill instead of being refused. It happens here,
     * in the shell's own bootstrap, rather than from kmain, because the slot
     * belongs to this subsystem and nothing else needs it. */
    proc_shell_start();

    /* The one console sink the kernel calls for a running program's write(1)/
     * write(2). It is a router, not a writer: a launched program's bytes go to
     * that program's own window, and everyone else's (the shell's own lines, the
     * boot demos, an un-launched child) go to this terminal. The serial port has
     * already received every byte before the router is ever reached — that is
     * what CI greps — so this changes only what a human at the screen sees. */
    vfs_set_console_sink(console_router);

    put_line("WINDCLONE - INVITE DE COMMANDES");
    put_line("TAPE HELP POUR LA LISTE DES COMMANDES.");
    put_line("");
    term.dirty = 1;
    term_tab_count = 1;
    term_tab_active = 0;
    term_profiles[0] = 0;
    term_set_title(term_profile_title(0));
    if (term_restore())
        term.dirty = 1;
}

/* The caret, said out loud on the serial port. Every motion writes one of these
 * rows, which is what lets a test tell an arrow that moved the caret from an
 * arrow that was dropped on the floor: the visible effect (the next character
 * landing in the middle of the line) is the claim, and this row is the offset
 * it happened at. Nothing else in the suite presses an arrow, so a scenario
 * that does not use them sees no new lines. */
static void prompt_caret_log(void)
{
    serial_write("shell: caret ");
    serial_write_dec((uint64_t)input_pos);
    serial_write("/");
    serial_write_dec((uint64_t)input_len);
    serial_write("\n");
}

static void prompt_copy(char *dst, const char *src)
{
    int i = 0;

    while (src[i] != '\0' && i < SHELL_COLS) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int prompt_same(const char *a, const char *b)
{
    int i = 0;

    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return a[i] == b[i];
}

/* Enter stores the line it is about to run. A repeated line is not stored
 * twice (cmd folds it the same way), and an empty line is not a command, so it
 * is not history either. */
static void hist_remember(void)
{
    hist_pos = -1;
    if (input_len == 0)
        return;
    if (hist_n > 0 && prompt_same(hist[hist_n - 1], input))
        return;
    if (hist_n == HIST_MAX) {
        for (int i = 0; i < HIST_MAX - 1; i++)
            prompt_copy(hist[i], hist[i + 1]);
        hist_n--;
    }
    prompt_copy(hist[hist_n], input);
    hist_n++;
}

/* Up (older = 1) and Down (older = 0): walk the stored lines, and come back to
 * the half-typed one when Down is pressed past the newest. */
static void hist_recall(int older)
{
    if (hist_n == 0)
        return;

    if (hist_pos < 0) {
        if (!older)
            return;               /* already at the fresh line */
        prompt_copy(hist_draft, input);
        hist_pos = hist_n - 1;
    } else if (older) {
        if (hist_pos == 0)
            return;               /* the oldest line is where it stops */
        hist_pos--;
    } else {
        hist_pos++;
        if (hist_pos >= hist_n) {
            hist_pos = -1;
            prompt_copy(input, hist_draft);
            for (input_len = 0; input[input_len] != '\0'; input_len++)
                ;
            input_pos = input_len;
            serial_write("shell: history draft\n");
            term.dirty = 1;
            return;
        }
    }

    prompt_copy(input, hist[hist_pos]);
    for (input_len = 0; input[input_len] != '\0'; input_len++)
        ;
    input_pos = input_len;
    serial_write("shell: history ");
    serial_write_dec((uint64_t)(hist_pos + 1));
    serial_write("/");
    serial_write_dec((uint64_t)hist_n);
    serial_write("\n");
    term.dirty = 1;
}

void shell_key(int c)
{
    if (shell_pause_wait) {
        shell_pause_wait = 0;
        shell_set_errorlevel(0);
        serial_write("shell: pause resumed\n");
        term.dirty = 1;
        return;
    }
    if (more_wait) {
        if (c == 'q' || c == 'Q') {
            more_wait = 0; more_pos = more_len;
            serial_write("shell: more quit\n");
            shell_set_errorlevel(0);
        } else if (c == ' ') {
            more_show_lines(more_page_rows(), 0);
        } else if (c == '\r' || c == '\n') {
            more_show_lines(1, 1);
        }
        term.dirty = 1;
        return;
    }
    /* --- the extended keys, as the decoder spells them (v0.1.62) ---------
     * ESC [ A/B/C/D/H/F and ESC [ 3~/5~/6~ arrive here as ordinary bytes, so
     * this is a small state machine rather than a second input path. Nothing
     * between the ESC and its final letter is ever typed into the line: a
     * partial sequence is either completed or spent, which is the price of
     * letting the arrows share the wire with the letters. */
    if (esc_state != 0) {
        int state = esc_state;

        if (state == 1) {
            esc_state = 0;
            if (c == '[') {
                esc_state = 2;
                csi_len = 0;
            }
            return;               /* a bare ESC is spent, not typed */
        }
        if (state == 2) {
            if ((c >= '0' && c <= '9') || c == ';') {
                if (csi_len < 15)
                    csi_buf[csi_len++] = (char)c;
                return;
            }
            esc_state = 0;
            csi_buf[csi_len] = '\0';
            int num = 0, mod = 0, semi = 0;
            for (int i = 0; i < csi_len; i++) {
                if (csi_buf[i] == ';') { semi = 1; continue; }
                if (!semi) num = num * 10 + (csi_buf[i] - '0');
                else if (mod < 1000) mod = mod * 10 + (csi_buf[i] - '0');
            }
            (void)mod;
            if (c == 'A') { hist_recall(1); }             /* Up    */
            else if (c == 'B') { hist_recall(0); }        /* Down  */
            else if (c == 'C') {                          /* Right */
                if (input_pos < input_len)
                    input_pos++;
                prompt_caret_log();
            } else if (c == 'D') {                        /* Left  */
                if (input_pos > 0)
                    input_pos--;
                prompt_caret_log();
            } else if (c == 'H') {                        /* Home  */
                input_pos = 0;
                prompt_caret_log();
            } else if (c == 'F') {                        /* End   */
                input_pos = input_len;
                prompt_caret_log();
            } else if (c == '~') {
                if (num == 3) {                           /* Delete */
                    if (input_pos < input_len) {
                        for (int i = input_pos; i < input_len; i++)
                            input[i] = input[i + 1];
                        input_len--;
                        prompt_caret_log();
                    }
                } else if (num == 5) {                    /* Page Up (Shift or not) */
                    shell_term_scroll_page(1);
                } else if (num == 6) {                    /* Page Down */
                    shell_term_scroll_page(-1);
                }
            }
            term.dirty = 1;
            return;
        }
        esc_state = 0;
        return;
    }
    if (c == 27) {
        esc_state = 1;
        return;
    }

    /* Any other key leaves the scrollback view and returns to the live grid. */
    if (term.sb_view != 0) {
        term.sb_view = 0;
        term.dirty = 1;
        serial_write("shell: scrollback live\n");
    }

    if (c == 15) {                 /* Ctrl+Tab: next tab */
        shell_term_cycle(1);
        return;
    }
    if (c == 16) {                 /* Ctrl+Shift+Tab: previous tab */
        shell_term_cycle(-1);
        return;
    }
    if (c == 20) {                 /* Ctrl+T: new tab */
        term_tab_new(0);
        return;
    }
    if (c == 23) {                 /* Ctrl+W: close the active tab */
        shell_term_close_active();
        return;
    }
    if (c == '\n') {
        hist_remember();
        term_save();
        execute();
        return;
    }
    if (c == '\b') {
        /* Backspace deletes before the caret, wherever the caret is - cmd's
         * behaviour, and the reason an arrow followed by a typo can be fixed
         * without retyping the tail. */
        if (input_pos > 0) {
            for (int i = input_pos - 1; i < input_len; i++)
                input[i] = input[i + 1];
            input_len--;
            input_pos--;
            prompt_caret_log();
        }
        term.dirty = 1;
        return;
    }
    if (c == 28) {                 /* Ctrl+Shift+C: copy selection (issue #84) */
        serial_write("shell: ctrl-shift-c\n");
        if (!shell_sel_copy())
            serial_write("shell: copy none\n");
        return;
    }
    if (c == 3 || c == 22 || c == 30) {
        /* Console policy: Ctrl+V and Ctrl+Shift+V (byte 30, keyboard.c) paste
         * from the shared clipboard. Ctrl+C pastes the same clipboard when it
         * holds text, copies the mouse selection when there is one, and
         * interrupts the current input line when both are empty. The control
         * byte only reaches this function for the console; programs and
         * built-in editors handle their own Ctrl+C/V/X. */
        int chord = (c == 30);
        if (c == 3 && sel_active && sel_drag) {
            shell_sel_copy();
            return;
        }
        char buf[4096];
        int got = clipboard_get_kernel(buf, sizeof buf - 1);
        if (c == 3 && got <= 0) {
            /* Ctrl+C with no clipboard text interrupts the foreground
             * program if the shell still has a live one; otherwise it just
             * clears the prompt line (the historical interrupted marker). */
            int fg = 0;
            for (int i = 0; i < SHELL_PROG_MAX; i++)
                if (prog[i].used && prog[i].live && proc_pid_live(prog[i].pid))
                    fg = prog[i].pid;
            /* Ctrl+C delivers SIGINT (0.1.887): a default program ends
             * with -2, a handler runs, and a program that ignores SIGINT
             * keeps running. */
            if (fg > 0 && proc_signal_kernel(fg, SIGINT, "shell ctrl-c") == 0) {
                input_len = 0;
                input_pos = 0;
                input[0] = '\0';
                put_line("INTERROMPU.");
                if (!proc_pid_live(fg)) {
                    serial_write("shell: ctrl-c killed pid ");
                    serial_write_dec((uint64_t)fg);
                    serial_write("\n");
                } else {
                    serial_write("shell: ctrl-c signal sent to pid ");
                    serial_write_dec((uint64_t)fg);
                    serial_write("\n");
                }
                term.dirty = 1;
                return;
            }
            input_len = 0;
            input_pos = 0;
            input[0] = '\0';
            serial_write("shell: interrupted\n");
            term.dirty = 1;
            return;
        }
        int n = 0;
        for (int i = 0; i < got && input_len < SHELL_COLS - 1; i++) {
            char ch = buf[i];
            if (ch == '\n' || ch == '\r')
                break;
            if (ch < 32 || ch > 126)
                continue;
            for (int j = input_len; j > input_pos; j--)
                input[j] = input[j - 1];
            input[input_pos] = ch;
            input_len++;
            input_pos++;
            n++;
        }
        input[input_len] = '\0';
        serial_write(chord ? "shell: ctrl-shift-v pasted '" : "shell: pasted '");
        char shown[65];
        int sm = n < 64 ? n : 64;
        for (int i = 0; i < sm; i++) shown[i] = buf[i];
        shown[sm] = '\0';
        serial_write(shown);
        serial_write("' (");
        serial_write_dec((uint64_t)n);
        serial_write(" bytes)\n");
        term.dirty = 1;
        return;
    }

    if (c == '\t') {
        /* Tab completion. */
        int tok_start = input_pos;
        while (tok_start > 0 && input[tok_start - 1] != ' ') tok_start--;
        int plen = input_pos - tok_start;
        char prefix[64];
        if (plen > 63) plen = 63;
        for (int i = 0; i < plen; i++) prefix[i] = input[tok_start + i];
        prefix[plen] = '\0';
        int at_start = (tok_start == 0);

        char cands[64][64];
        int ncand = 0;
        if (at_start) {
            static const char *cmds[] = { "help", "dir", "cd", "md", "rd", "type", "copy", "del", "ren", "echo", "cls", "ver", "exit", "fat", "fatls", "fattest", "settings", "clear", "wt" };
            int ncmds = (int)(sizeof cmds / sizeof cmds[0]);
            for (int i = 0; i < ncmds && ncand < 64; i++) {
                /* prefix match */
                int ok = 1;
                for (int k = 0; prefix[k]; k++) {
                    if (cmds[i][k] != prefix[k]) { ok = 0; break; }
                }
                if (ok) {
                    int j = 0;
                    while (cmds[i][j] && j < 63) { cands[ncand][j] = cmds[i][j]; j++; }
                    cands[ncand][j] = '\0';
                    ncand++;
                }
            }
        } else {
            int ffi = -1; char frel[160];
            if (shell_cwd_fat(&ffi, frel, sizeof frel)) {
                struct fat_entry ents[64];
                int n = fat_list_dir(ffi, frel, ents, 64);
                if (n < 0) n = 0;
                for (int i = 0; i < n && ncand < 64; i++) {
                    int ok = 1;
                    for (int k = 0; prefix[k]; k++) {
                        if (ents[i].name[k] != prefix[k]) { ok = 0; break; }
                    }
                    if (ok && ents[i].name[0]) {
                        int j = 0;
                        while (ents[i].name[j] && j < 63) { cands[ncand][j] = ents[i].name[j]; j++; }
                        cands[ncand][j] = '\0';
                        ncand++;
                    }
                }
            }
        }

        if (ncand == 0) {
            term.dirty = 1;
            return;
        }
        if (ncand == 1) {
            /* complete */
            int add = 0;
            while (cands[0][plen + add] != '\0' && input_len < SHELL_COLS - 1) {
                char ch = cands[0][plen + add];
                for (int i = input_len; i > input_pos; i++)
                    input[i] = input[i - 1];
                input[input_pos] = ch;
                input_len++;
                input_pos++;
                add++;
            }
            input[input_len] = '\0';
            /* add separator if the completed name is a directory */
            if (!at_start) {
                char full[160];
                if (shell_path(cands[0], full, sizeof full) == 0 && vfs_isdir(full) == 1) {
                    if (input_len < SHELL_COLS - 1) {
                        for (int i = input_len; i > input_pos; i--) input[i] = input[i - 1];
                        input[input_pos] = '/';
                        input_len++; input_pos++;
                        input[input_len] = '\0';
                    }
                }
            }
            term.dirty = 1;
            prompt_caret_log();
            return;
        }
        /* multiple: print list */
        put_line("");
        for (int i = 0; i < ncand; i++) {
            serial_write(cands[i]);
            serial_write("  ");
        }
        serial_write("\n");
        term.dirty = 1;
        return;
    }

    if (c >= 32 && c < 127 && input_len < SHELL_COLS - 1) {
        /* Insert at the caret and push the tail right, instead of appending. */
        for (int i = input_len; i > input_pos; i--)
            input[i] = input[i - 1];
        input[input_pos] = (char)c;
        input_len++;
        input_pos++;
        input[input_len] = '\0';
        hist_pos = -1;            /* an edit ends the recall walk */
        term.dirty = 1;
    }
}

static int term_grid_rows(void)
{
    return term.grid_rows > 0 ? term.grid_rows : SHELL_ROWS;
}

/* Layout from the window body (issue #84): a taller terminal shows more live
 * rows; a shorter one pushes the oldest live rows into the scrollback ring
 * instead of dropping them, so the content is still there when the window
 * grows again or the user scrolls up. Columns stay at SHELL_COLS. */
static void term_grid_apply(struct surface *s, int g)
{
    if (s == NULL)
        return;
    if (g < 4) g = 4;
    if (g > SHELL_ROWS_MAX) g = SHELL_ROWS_MAX;
    if (s->grid_rows == 0) {
        s->grid_rows = g;
        s->grid_cols = SHELL_COLS;
        return;
    }
    while (s->next_row > g) {
        surf_sb_push(s, s->rows[0], s->attr[0]);
        memmove(s->rows[0], s->rows[1], (size_t)(SHELL_ROWS_MAX - 1) * sizeof s->rows[0]);
        memmove(s->attr[0], s->attr[1], (size_t)(SHELL_ROWS_MAX - 1) * sizeof s->attr[0]);
        memset(s->rows[SHELL_ROWS_MAX - 1], 0, sizeof s->rows[0]);
        memset(s->attr[SHELL_ROWS_MAX - 1], 0, sizeof s->attr[0]);
        s->next_row--;
    }
    s->grid_rows = g;
    s->grid_cols = SHELL_COLS;
}

static void shell_term_resize(int width, int height)
{
    (void)width;
    int avail = height - 8;
    if (avail < LINE_H * 5) avail = LINE_H * 5;
    int g = avail / LINE_H - 1;      /* one row is kept for the prompt line */
    if (g < 4) g = 4;
    if (g > SHELL_ROWS_MAX) g = SHELL_ROWS_MAX;
    int old = term.grid_rows;
    term_grid_apply(&term, g);
    if (term_split_open)
        term_grid_apply(&term_other, g);
    if (old != term.grid_rows) {
        if (term.sb_view > 0) term.sb_view = 0;
        sel_active = 0; sel_drag = 0; sel_all = 0;
        term.dirty = 1;
        serial_write("shell: terminal resize rows=");
        serial_write_dec((uint64_t)term.grid_rows);
        serial_write(" cols=");
        serial_write_dec((uint64_t)SHELL_COLS);
        serial_write("\n");
    }
}

/* Scrolled view badge, drawn where the prompt sits in the live view. */
static void shell_draw_scroll_badge(int x, int y)
{
    int py = y + term_grid_rows() * LINE_H + 2;
    char buf[72];
    int n = 0;
    const char *pre = "DEFILEMENT ";
    for (int i = 0; pre[i] != '\0' && n < 58; i++)
        buf[n++] = pre[i];
    int v = term.sb_view;
    char dig[12];
    int d = 0;
    do { dig[d++] = (char)('0' + v % 10); v /= 10; } while (v > 0 && d < 11);
    while (d > 0 && n < 62) buf[n++] = dig[--d];
    if (n < 64) buf[n++] = '/';
    v = term.sb_n;
    d = 0;
    do { dig[d++] = (char)('0' + v % 10); v /= 10; } while (v > 0 && d < 11);
    while (d > 0 && n < 66) buf[n++] = dig[--d];
    const char *suf = "  PG BAS POUR REVENIR";
    for (int i = 0; suf[i] != '\0' && n < 70; i++)
        buf[n++] = suf[i];
    buf[n] = '\0';
    gfx_text_mono(x + 8, py, buf, gfx_rgb(0xFD, 0xE6, 0x8A));
}

static void shell_draw_prompt(int x, int y, int active)
{
    int py = y + term_grid_rows() * LINE_H + 2;
    char prompt[40];
    shell_prompt_text(prompt, sizeof prompt);
    gfx_text_mono(x, py, prompt, ps_mode ? gfx_rgb(0xFF, 0xD7, 0x66)
                                         : term_fg_color);
    if (!active) return;
    char head[SHELL_COLS + 1];
    int i;
    for (i = 0; i < input_pos; i++)
        head[i] = input[i];
    head[i] = '\0';
    int px = x + gfx_text_mono_width(prompt) + 6;
    gfx_text_mono(px, py, head, gfx_rgb(0xF8, 0xFA, 0xFC));
    int cx = px + gfx_text_mono_width(head);
    /* Blinking block cursor (issue #84): on draws the block over the cell,
     * off draws the character itself, so the line stays readable. */
    if (cursor_blink_phase) {
        gfx_fill(cx, py + 1, GLYPH_W, LINE_H - 3, gfx_rgb(0x22, 0xC5, 0x5E));
        gfx_text_mono(cx + GLYPH_W, py, input + input_pos, gfx_rgb(0xF8, 0xFA, 0xFC));
    } else {
        gfx_text_mono(cx, py, input + input_pos, gfx_rgb(0xF8, 0xFA, 0xFC));
    }
}

void shell_draw(int x, int y, int width, int height)
{
    if (width < 120) width = 120;
    shell_term_resize(width, height);
    int rows = term_grid_rows();
    if (term_split_open) {
        int half = term_split_left_width(width);
        int right_x = x + half + 12;
        int right_w = width - half - 12;
        int left_active = term_split_left_active;
        const struct surface *ls = left_active ? &term : &term_other;
        const struct surface *rs = left_active ? &term_other : &term;
        surf_draw(ls, x, y, half, rows * LINE_H + 4);
        if (ls == &term && term.sb_view > 0)
            shell_draw_scroll_badge(x, y);
        else
            shell_draw_prompt(x, y, left_active ? 1 : 0);
        gfx_fill(x + half + 5, y, 2, rows * LINE_H + LINE_H + 4,
                 gfx_rgb(0x60, 0xCD, 0xFF));
        surf_draw(rs, right_x, y, right_w, rows * LINE_H + 4);
        if (rs == &term && term.sb_view > 0)
            shell_draw_scroll_badge(right_x, y);
        else
            shell_draw_prompt(right_x, y, left_active ? 0 : 1);
        return;
    }
    surf_draw(&term, x, y, width, rows * LINE_H + 4);
    if (term.sb_view > 0)
        shell_draw_scroll_badge(x, y);
    else
        shell_draw_prompt(x, y, 1);
}

int shell_dirty_content(void)
{
    return term.dirty;
}

int shell_blink(void)
{
    /* The cursor blink phase flips every 500 ms and asks for one repaint;
     * the flag persists until the frame is painted (shell_clear_dirty), so
     * every caller in a frame sees the same answer. */
    int b = cursor_blink_on();
    if (b != cursor_blink_phase) {
        cursor_blink_phase = b;
        blink_dirty = 1;
        serial_write(b ? "shell: cursor blink on\n" : "shell: cursor blink off\n");
    }
    return blink_dirty;
}

int shell_dirty(void)
{
    return term.dirty || shell_blink();
}

void shell_clear_dirty(void)
{
    term.dirty = 0;
    blink_dirty = 0;
}

/* --- the pipeline, as the syscall border sees it ------------------------
 * read(0) used to have exactly one source: the keyboard, blocking until a key
 * arrived. A pipeline gives it a second one, and these two functions are the
 * whole of that border. `bound` answers whether the running stage has bytes to
 * read at all - it is a fact about the caller's own slot in the shell, not a
 * request - and `read` copies at most what is left and reports 0 afterwards,
 * the same end-of-file a file descriptor gives. Neither can block: a stage
 * that waited for a keystroke here would stop the pipeline forever. */
int shell_pipe_bound(void)
{
    return pipe_in_bound;
}

uint64_t shell_pipe_read(void *dst, uint64_t len)
{
    uint64_t left;
    char *out = (char *)dst;

    if (!pipe_in_bound || pipe_in == NULL)
        return 0;
    left = pipe_in_len - pipe_in_pos;
    if (len > left)
        len = left;
    for (uint64_t i = 0; i < len; i++)
        out[i] = pipe_in[pipe_in_pos + i];
    pipe_in_pos += len;
    return len;
}

/* Lot jeux/exe 0.1.764 : run `/bin/sh -c <cmd>` as a real child process for
 * UCRT _popen. The child gets `in` (when not NULL) as its stdin through the
 * same pipeline border the shell uses, and its stdout is routed to the Win32
 * pipe `sink_pipe` (or left on the terminal when sink_pipe < 0). The function
 * drives the idle scheduler the way a pipeline stage does, waits for the
 * child, records its exit code and restores every shell input state it
 * borrowed. Returns 0 when the child ran, -1 when it could not be started. */
int shell_popen_run(const char *cmd, const char *in, int in_len,
                    int sink_pipe, int *exit_code)
{
    if (exit_code != NULL)
        *exit_code = -1;
    if (cmd == NULL || cmd[0] == '\0' || !vfs_exists("/bin/sh"))
        return -1;

    const char *save_in = pipe_in;
    uint64_t save_len = pipe_in_len, save_pos = pipe_in_pos;
    int save_bound = pipe_in_bound, save_sink = popen_sink;
    int save_capture = pipe_capture;

    /* The scheduler visit uses the single ring-3 return anchor (stubs.asm);
     * save the PE program's anchor so its eventual ExitProcess returns to the
     * shell and not into this function's stack frame. */
    extern uint64_t user_kernel_rsp, user_kernel_rbp, user_saved_rbx;
    extern uint64_t user_saved_r12, user_saved_r13, user_saved_r14, user_saved_r15;
    uint64_t a_rsp = user_kernel_rsp, a_rbp = user_kernel_rbp, a_rbx = user_saved_rbx;
    uint64_t a_r12 = user_saved_r12, a_r13 = user_saved_r13;
    uint64_t a_r14 = user_saved_r14, a_r15 = user_saved_r15;

    const char *argv[4] = { "sh", "-c", cmd, NULL };
    int pid = 0;

    pipe_in = in;
    pipe_in_len = (in != NULL && in_len > 0) ? (uint64_t)in_len : 0;
    pipe_in_pos = 0;
    pipe_in_bound = in != NULL ? 1 : 0;
    pipe_capture = 0;
    popen_sink = sink_pipe;

    int r = proc_spawn_async("/bin/sh", 3, argv, &pid);
    if (r == 0) {
        serial_write("shell: popen child pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" cmd '");
        serial_write(cmd);
        serial_write("'\n");
        int guard = 0;
        while (proc_pid_live(pid) && guard++ < 4000000)
            proc_sched_visit();
        int code = 0;
        if (proc_exit_status(pid, &code) == 0 && exit_code != NULL)
            *exit_code = code;
        serial_write("shell: popen child done pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" exit ");
        serial_write_signed((exit_code != NULL) ? *exit_code : -1);
        serial_write("\n");
        if (proc_pid_live(pid))
            proc_kill_kernel(pid, "popen timeout");
    }

    pipe_in = save_in;
    pipe_in_len = save_len;
    pipe_in_pos = save_pos;
    pipe_in_bound = save_bound;
    pipe_capture = save_capture;
    popen_sink = save_sink;
    user_kernel_rsp = a_rsp;
    user_kernel_rbp = a_rbp;
    user_saved_rbx = a_rbx;
    user_saved_r12 = a_r12;
    user_saved_r13 = a_r13;
    user_saved_r14 = a_r14;
    user_saved_r15 = a_r15;
    return r == 0 ? 0 : -1;
}
