/* WindClone — Tetris: a falling-block puzzle game in a Windows 11 window.
 *
 * 10 x 20 board, the 7 tetrominoes, 7-bag randomiser, soft drop, hard drop,
 * line clears with score and levels, pause, restart. Keys come from the raw
 * make/break ring of keyboard.c (keyboard_take_raw), the same path DOOM uses,
 * so taps are never lost between two desktop frames; the board repaints on
 * its own 20 Hz clock while a piece falls.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "tetris.h"
#include "gfx.h"
#include "keyboard.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "win11.h"
#include "vfs.h"
#include "wcabi.h"
#include "disk.h"

#define BW 10
#define BH 20
#define PIECES 7

static int active;
static int state;                 /* 0 playing, 1 paused, 2 game over */
static uint8_t board[BH][BW];     /* 0 empty, 1..7 piece colour */
static int px, py, prot, ptype, pnext;
static int score, lines, level;
static int best_score, best_lines;   /* persisted in /tetris.save */
static int save_loaded;
static uint32_t rng = 0x1234567u;
static uint64_t last_drop;
static int frame_mark = -1;
static int dirty;
static int bag[PIECES], bag_n;

/* cells of every piece in its 4x4 box, rotation 0: 4 (x, y) pairs */
static const int8_t shape[PIECES][8] = {
    { 0, 1, 1, 1, 2, 1, 3, 1 },   /* I */
    { 1, 0, 2, 0, 1, 1, 2, 1 },   /* O */
    { 1, 0, 0, 1, 1, 1, 2, 1 },   /* T */
    { 1, 0, 2, 0, 0, 1, 1, 1 },   /* S */
    { 0, 0, 1, 0, 1, 1, 2, 1 },   /* Z */
    { 0, 0, 0, 1, 1, 1, 2, 1 },   /* J */
    { 2, 0, 0, 1, 1, 1, 2, 1 },   /* L */
};

static const uint32_t pcol[PIECES] = {
    0x00B8D4,   /* I cyan */
    0xF5C518,   /* O yellow */
    0x9B4DCA,   /* T purple */
    0x3DB44A,   /* S green */
    0xE53935,   /* Z red */
    0x2F6FE0,   /* J blue */
    0xF57C00,   /* L orange */
};

static void tlog(const char *msg)
{
    serial_write("tetris: ");
    serial_write(msg);
    serial_write("\n");
}

/* ---- disk save: /tetris.save (v0.1.592) --------------------------------- */
static int save_num(char *b, int n, int v)
{
    char t[12];
    int k = 0;
    if (v < 0) v = 0;
    if (v == 0) t[k++] = '0';
    while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[n++] = t[--k];
    return n;
}

static int save_find(const char *buf, const char *key)
{
    int kl = 0;
    while (key[kl]) kl++;
    for (int pos = 0; buf[pos]; ) {
        int st = pos;
        while (buf[pos] && buf[pos] != '\n') pos++;
        int ok = 1;
        for (int i = 0; i < kl; i++)
            if (st + i >= pos || buf[st + i] != key[i]) { ok = 0; break; }
        if (ok) {
            int v = 0, any = 0, i = st + kl;
            while (i < pos && buf[i] >= '0' && buf[i] <= '9') {
                v = v * 10 + (buf[i++] - '0');
                any = 1;
            }
            if (any) return v;
        }
        if (buf[pos] == '\n') pos++;
    }
    return -1;
}

static void tetris_load_save(void)
{
    if (save_loaded)
        return;
    save_loaded = 1;
    best_score = 0;
    best_lines = 0;
    int fd = vfs_open("/tetris.save");
    if (fd >= 0) {
        char buf[128];
        int got = (int)vfs_read(fd, buf, sizeof buf - 1);
        vfs_close(fd);
        if (got > 0) {
            buf[got] = 0;
            int v = save_find(buf, "best=");
            if (v >= 0) best_score = v;
            v = save_find(buf, "lines=");
            if (v >= 0) best_lines = v;
        }
    }
    serial_write("tetris: save loaded best=");
    serial_write_dec((uint64_t)best_score);
    serial_write(" lines=");
    serial_write_dec((uint64_t)best_lines);
    serial_write("\n");
}

static void tetris_save(const char *why)
{
    int fd = vfs_open_flags("/tetris.save",
                            WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        char b[96];
        int n = 0;
        b[n++] = 'b'; b[n++] = 'e'; b[n++] = 's'; b[n++] = 't'; b[n++] = '=';
        n = save_num(b, n, best_score);
        b[n++] = '\n';
        b[n++] = 'l'; b[n++] = 'i'; b[n++] = 'n'; b[n++] = 'e'; b[n++] = 's'; b[n++] = '=';
        n = save_num(b, n, best_lines);
        b[n++] = '\n';
        vfs_write(fd, b, (uint64_t)n);
        vfs_close(fd);
        disk_save();
    }
    serial_write("tetris: save best=");
    serial_write_dec((uint64_t)best_score);
    serial_write(" lines=");
    serial_write_dec((uint64_t)best_lines);
    if (why != NULL) {
        serial_write(" on ");
        serial_write(why);
    }
    serial_write("\n");
}

static uint32_t next_rand(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static int next_from_bag(void)
{
    if (bag_n <= 0) {
        for (int i = 0; i < PIECES; i++) bag[i] = i;
        for (int i = PIECES - 1; i > 0; i--) {
            int j = (int)(next_rand() % (uint32_t)(i + 1));
            int t = bag[i];
            bag[i] = bag[j];
            bag[j] = t;
        }
        bag_n = PIECES;
    }
    return bag[--bag_n];
}

static void cell_xy(int type, int rot, int i, int *cx, int *cy)
{
    int x = shape[type][i * 2], y = shape[type][i * 2 + 1];
    if (type != 1) {                 /* O never rotates */
        for (int r = 0; r < rot; r++) {
            int nx = 3 - y;
            y = x;
            x = nx;
        }
    }
    *cx = x;
    *cy = y;
}

static int collides(int type, int rot, int x0, int y0)
{
    for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell_xy(type, rot, i, &cx, &cy);
        int bx = x0 + cx, by = y0 + cy;
        if (bx < 0 || bx >= BW || by >= BH) return 1;
        if (by >= 0 && board[by][bx]) return 1;
    }
    return 0;
}

static void spawn(void)
{
    ptype = pnext;
    pnext = next_from_bag();
    prot = 0;
    px = 3;
    py = 0;
    if (collides(ptype, prot, px, py)) {
        state = 2;
        if (score > best_score) { best_score = score; best_lines = lines; }
        serial_write("tetris: game over score=");
        serial_write_dec((uint64_t)score);
        serial_write(" lines=");
        serial_write_dec((uint64_t)lines);
        serial_write("\n");
        tetris_save("game over");
    } else {
        int gy = py;
        while (!collides(ptype, prot, px, gy + 1)) gy++;
        serial_write("tetris: ghost row=");
        serial_write_dec((uint64_t)gy);
        serial_write("\n");
    }
    dirty = 1;
}

static void lock_piece(void)
{
    for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell_xy(ptype, prot, i, &cx, &cy);
        int bx = px + cx, by = py + cy;
        if (by >= 0 && by < BH && bx >= 0 && bx < BW) board[by][bx] = (uint8_t)(ptype + 1);
    }
    int cleared = 0;
    for (int y = BH - 1; y >= 0; y--) {
        int full = 1;
        for (int x = 0; x < BW; x++) if (!board[y][x]) { full = 0; break; }
        if (!full) continue;
        cleared++;
        for (int yy = y; yy > 0; yy--)
            for (int x = 0; x < BW; x++) board[yy][x] = board[yy - 1][x];
        for (int x = 0; x < BW; x++) board[0][x] = 0;
        y++;
    }
    if (cleared) {
        static const int pts[5] = { 0, 100, 300, 500, 800 };
        score += pts[cleared] * level;
        lines += cleared;
        int nl = 1 + lines / 10;
        serial_write("tetris: clear ");
        serial_write_dec((uint64_t)cleared);
        serial_write(" lines=");
        serial_write_dec((uint64_t)lines);
        serial_write(" score=");
        serial_write_dec((uint64_t)score);
        serial_write("\n");
        if (nl != level) {
            level = nl;
            serial_write("tetris: level ");
            serial_write_dec((uint64_t)level);
            serial_write("\n");
        }
    }
    if (score > best_score) { best_score = score; best_lines = lines; }
    serial_write("tetris: lock score=");
    serial_write_dec((uint64_t)score);
    serial_write(" lines=");
    serial_write_dec((uint64_t)lines);
    serial_write(" best=");
    serial_write_dec((uint64_t)best_score);
    serial_write("\n");
    spawn();
}

static int drop_ticks(void)
{
    int t = 100 - (level - 1) * 8;   /* 100 Hz timer: 1 s at level 1 */
    return t < 8 ? 8 : t;
}

static void step_down(void)
{
    if (collides(ptype, prot, px, py + 1)) lock_piece();
    else py++;
    dirty = 1;
}

static void try_move(int dx)
{
    if (!collides(ptype, prot, px + dx, py)) px += dx;
    dirty = 1;
}

static void try_rotate(void)
{
    int nr = (prot + 1) & 3;
    if (!collides(ptype, nr, px, py)) prot = nr;
    else if (!collides(ptype, nr, px - 1, py)) { px--; prot = nr; }
    else if (!collides(ptype, nr, px + 1, py)) { px++; prot = nr; }
    dirty = 1;
}

static void hard_drop(void)
{
    int dist = 0;
    while (!collides(ptype, prot, px, py + 1)) { py++; dist++; }
    score += dist * 2;              /* hard drop: 2 points per cell */
    lock_piece();
}

static void reset_game(void)
{
    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++) board[y][x] = 0;
    score = 0;
    lines = 0;
    level = 1;
    state = 0;
    bag_n = 0;
    rng = (uint32_t)timer_ticks() * 2654435761u + 0x9E3779B9u;
    pnext = next_from_bag();
    spawn();
    last_drop = timer_ticks();
    dirty = 1;
    tlog("started");
}

/* ---- public API ---------------------------------------------------------- */
void tetris_open(void)
{
    active = 1;
    frame_mark = -1;
    while (keyboard_take_raw() >= 0) { }   /* drop keys typed before */
    tetris_load_save();
    tlog("opened");
    reset_game();
}

int tetris_active(void) { return active; }

void tetris_close(void)
{
    if (!active) return;
    if (score > best_score) { best_score = score; best_lines = lines; }
    tetris_save("close");
    active = 0;
    tlog("closed");
}

int tetris_captures_mouse(void) { return 0; }

void tetris_focus_lost(void)
{
    if (!active) return;
    while (keyboard_take_raw() >= 0) { }
    if (state == 0) {
        state = 1;
        dirty = 1;
        tlog("focus lost paused");
    } else {
        tlog("focus lost");
    }
}

void tetris_key(int ch)
{
    /* Every key is read from the raw scancode ring in tetris_frame(); the
     * decoded character path only has to swallow the bytes. */
    (void)ch;
}

static void handle_scancode(int base, int ext)
{
    if (state == 2) {
        if (base == 0x13 || base == 0x1C) {       /* R or Enter: restart */
            reset_game();
            serial_write("tetris: restart score=0\n");
        }
        return;
    }
    if (base == 0x19 || base == 0x01) {           /* P or Esc: pause */
        state = state ? 0 : 1;
        last_drop = timer_ticks();
        tlog(state ? "paused" : "resumed");
        dirty = 1;
        return;
    }
    if (state == 1) {
        if (base == 0x1C) { state = 0; last_drop = timer_ticks(); tlog("resumed"); dirty = 1; }
        return;
    }
    if (base == 0x13) { reset_game(); serial_write("tetris: restart score=0\n"); return; }
    if (base == 0x39) { hard_drop(); return; }                   /* Space */
    if (base == 0x48 || base == 0x2C || base == 0x11) { try_rotate(); return; }   /* Up, Z, W */
    if (base == 0x4B || base == 0x10 || base == 0x1E) { try_move(-1); return; }   /* Left, Q, A */
    if (base == 0x4D || base == 0x20) { try_move(1); return; }   /* Right, D */
    if (base == 0x50 || base == 0x1F) { score += 1; step_down(); return; }   /* Down, S: soft drop +1 */
    (void)ext;
}

int tetris_frame(void)
{
    if (!active) return 0;
    int ev;
    while ((ev = keyboard_take_raw()) >= 0) {
        int sc = ev & 0xFF;
        int down = (ev >> 8) & 1;
        if (!down) continue;                     /* make codes only */
        if (sc & 0x80) handle_scancode(sc & 0x7F, 1);
        else handle_scancode(sc, 0);
    }
    if (state == 0) {
        uint64_t now = timer_ticks();
        uint64_t dt = (uint64_t)drop_ticks();
        if (now - last_drop > 300) last_drop = now - dt;   /* after a long pause */
        while (now - last_drop >= dt && state == 0) {
            last_drop += dt;
            step_down();
        }
    }
    return 1;
}

int tetris_wants_frame(void)
{
    if (!active) return 0;
    int t = (int)(timer_ticks() / 5);            /* 20 Hz repaint while open */
    if (dirty || t != frame_mark) {
        frame_mark = t;
        dirty = 0;
        return 1;
    }
    return 0;
}

void tetris_click(int mx, int my, int button, int wx, int wy, int ww, int wh)
{
    (void)mx; (void)my; (void)button; (void)wx; (void)wy; (void)ww; (void)wh;
}

/* ---- drawing ------------------------------------------------------------- */
static int ch_add(int c, int d) { int v = c + d; return v > 255 ? 255 : v; }

static void draw_cell(int x, int y, int s, uint32_t rgb)
{
    int r = (int)((rgb >> 16) & 0xFF), g = (int)((rgb >> 8) & 0xFF), b = (int)(rgb & 0xFF);
    uint32_t hi = gfx_rgb((uint8_t)ch_add(r, 60), (uint8_t)ch_add(g, 60), (uint8_t)ch_add(b, 60));
    uint32_t lo = gfx_rgb((uint8_t)(r / 2), (uint8_t)(g / 2), (uint8_t)(b / 2));
    gfx_fill(x, y, s, s, rgb);
    gfx_fill(x, y, s, 2, hi);
    gfx_fill(x, y, 2, s, hi);
    gfx_fill(x, y + s - 2, s, 2, lo);
    gfx_fill(x + s - 2, y, 2, s, lo);
    gfx_frame(x, y, s, s, lo);
}

static void num_str(char *b, int v)
{
    char t[12];
    int n = 0, k = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) b[k++] = t[--n];
    b[k] = 0;
}

static void draw_piece_preview(int x, int y, int s, int type)
{
    int minx = 4, maxx = -1, miny = 4, maxy = -1;
    int cx[4], cy[4];
    for (int i = 0; i < 4; i++) {
        cell_xy(type, 0, i, &cx[i], &cy[i]);
        if (cx[i] < minx) minx = cx[i];
        if (cx[i] > maxx) maxx = cx[i];
        if (cy[i] < miny) miny = cy[i];
        if (cy[i] > maxy) maxy = cy[i];
    }
    int ox = x - (minx + maxx) * s / 2 + s / 2, oy = y - (miny + maxy) * s / 2 + s / 2;
    for (int i = 0; i < 4; i++)
        draw_cell(ox + cx[i] * s, oy + cy[i] * s, s, pcol[type]);
}

void tetris_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, w11_bg());

    int cell = (h - 24) / BH;
    if ((w - 150) / BW < cell) cell = (w - 150) / BW;
    if (cell < 8) cell = 8;
    int bw = cell * BW, bh = cell * BH;
    int bx = x + 14, by = y + 12 + (h - 20 - bh) / 2;
    int panel_x = bx + bw + 10;
    int panel_w = x + w - 8 - panel_x;

    /* board well */
    w11_box(bx - 4, by - 4, bw + 8, bh + 8, 6, gfx_rgb(0x16, 0x18, 0x22), w11_border_strong());
    for (int yy = 0; yy < BH; yy++)
        for (int xx = 0; xx < BW; xx++)
            if (board[yy][xx])
                draw_cell(bx + xx * cell, by + yy * cell, cell, pcol[board[yy][xx] - 1]);
    /* grid lines */
    for (int xx = 1; xx < BW; xx++)
        gfx_fill(bx + xx * cell, by, 1, bh, gfx_rgb(0x24, 0x28, 0x36));
    for (int yy = 1; yy < BH; yy++)
        gfx_fill(bx, by + yy * cell, bw, 1, gfx_rgb(0x24, 0x28, 0x36));

    /* falling piece and ghost piece where a hard drop lands */
    if (state != 2) {
        int gy0 = py;
        while (!collides(ptype, prot, px, gy0 + 1)) gy0++;
        if (gy0 > py) {
            for (int i = 0; i < 4; i++) {
                int cx, cy;
                cell_xy(ptype, prot, i, &cx, &cy);
                int gx = px + cx, gy = gy0 + cy;
                if (gy >= 0) {
                    gfx_blend_rect(bx + gx * cell + 1, by + gy * cell + 1,
                                   cell - 2, cell - 2, pcol[ptype], 70);
                    gfx_frame(bx + gx * cell + 1, by + gy * cell + 1,
                              cell - 2, cell - 2, pcol[ptype]);
                }
            }
        }
        for (int i = 0; i < 4; i++) {
            int cx, cy;
            cell_xy(ptype, prot, i, &cx, &cy);
            int gx = px + cx, gy = py + cy;
            if (gy >= 0) draw_cell(bx + gx * cell, by + gy * cell, cell, pcol[ptype]);
        }
    }

    /* side panel: next piece, score, level, lines, help */
    w11_panel(panel_x, by - 4, panel_w, 92, 8);
    gfx_text_ui(panel_x + 10, by + 4, "Suivant", w11_muted());
    draw_piece_preview(panel_x + panel_w / 2, by + 56, cell > 14 ? 14 : cell, pnext);

    w11_panel(panel_x, by + 94, panel_w, 192, 8);
    char num[24];
    gfx_text_ui(panel_x + 10, by + 102, "Score", w11_muted());
    num_str(num, score);
    gfx_text_ui_bold(panel_x + 10, by + 120, num, w11_ink());
    gfx_text_ui(panel_x + 10, by + 150, "Niveau", w11_muted());
    num_str(num, level);
    gfx_text_ui_bold(panel_x + 10, by + 168, num, w11_ink());
    gfx_text_ui(panel_x + 10, by + 196, "Lignes", w11_muted());
    num_str(num, lines);
    gfx_text_ui_bold(panel_x + 10, by + 214, num, w11_ink());
    gfx_text_ui(panel_x + 10, by + 242, "Record", w11_muted());
    num_str(num, best_score);
    gfx_text_ui_bold(panel_x + 10, by + 260, num, w11_ink());

    int hy = by + 302;
    gfx_text_ui(panel_x, hy, "Fleches", w11_muted());
    gfx_text_ui(panel_x, hy + 20, "deplacer", w11_ink());
    gfx_text_ui(panel_x, hy + 44, "Haut/Z", w11_muted());
    gfx_text_ui(panel_x, hy + 64, "tourner", w11_ink());
    gfx_text_ui(panel_x, hy + 88, "Espace", w11_muted());
    gfx_text_ui(panel_x, hy + 108, "chute", w11_ink());
    gfx_text_ui(panel_x, hy + 132, "P/Echap", w11_muted());
    gfx_text_ui(panel_x, hy + 152, "pause", w11_ink());
    gfx_text_ui(panel_x, hy + 176, "R", w11_muted());
    gfx_text_ui(panel_x, hy + 196, "recommencer", w11_ink());

    /* overlays */
    if (state == 1 || state == 2) {
        gfx_blend_rect(bx, by, bw, bh, gfx_rgb(0, 0, 0), 150);
        const char *t1 = state == 1 ? "Pause" : "Fin de partie";
        const char *t2 = state == 1 ? "P pour reprendre" : "R pour rejouer";
        int t1w = gfx_text_ui_big_width(t1);
        gfx_text_ui_big(bx + (bw - t1w) / 2, by + bh / 2 - 24, t1, w11_white());
        int t2w = gfx_text_ui_width(t2);
        gfx_text_ui(bx + (bw - t2w) / 2, by + bh / 2 + 8, t2, w11_white());
    }
}
