/* WindClone — Solitaire: Klondike patience in a Windows 11 window.
 *
 * 52-card deck, 7 tableau columns, 4 foundations, stock that turns one card
 * at a time to the waste (recyclable). Click a card to pick it up (a whole
 * face-up run for the tableau), click a column or a foundation to drop it;
 * click the stock to draw. N deals a new game, Escape drops the selection.
 * Rules are plain C, the face is drawn with the w11 palette helpers.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "solitaire.h"
#include "gfx.h"
#include "keyboard.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "win11.h"

#define CW 64                      /* card width  */
#define CH 88                      /* card height */
#define GX 12                      /* column gap  */
#define MX 50                      /* left margin (7*64 + 6*12 = 520) */
#define TOPY 16
#define TABY 132
#define DOWN_DY 14                 /* overlap of a face-down card  */
#define UP_DY 24                   /* overlap of a face-up card    */
#define MAXCOL 24

static int active;
static uint8_t stock[52];
static int stock_n;
static uint8_t waste[52];
static int waste_n;
static uint8_t found[4];           /* top rank per suit (0 = empty) */
static uint8_t tcol[7][MAXCOL];
static int tn[7];
static int tdown[7];               /* face-down cards at the bottom of a column */

static int sel_kind;               /* 0 none, 1 waste, 2..8 tableau column + 2 */
static int sel_idx;
static int won;
static uint32_t rng;

/* card byte: suit * 13 + (rank - 1); suit 0 spade, 1 heart, 2 diamond, 3 club */
static int card_rank(uint8_t c) { return (c % 13) + 1; }
static int card_suit(uint8_t c) { return c / 13; }
static int suit_red(int s) { return s == 1 || s == 2; }
static const char *suit_letter(int s)
{
    static const char *const l[4] = { "P", "C", "D", "T" };   /* pique, coeur, carreau, trefle */
    return l[s];
}

static void slog(const char *msg)
{
    serial_write("solitaire: ");
    serial_write(msg);
    serial_write("\n");
}

static uint32_t srand_next(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static void deal(void)
{
    for (int i = 0; i < 52; i++) stock[i] = (uint8_t)i;
    for (int i = 51; i > 0; i--) {
        int j = (int)(srand_next() % (uint32_t)(i + 1));
        uint8_t t = stock[i];
        stock[i] = stock[j];
        stock[j] = t;
    }
    stock_n = 52;
    waste_n = 0;
    for (int s = 0; s < 4; s++) found[s] = 0;
    for (int c = 0; c < 7; c++) { tn[c] = 0; tdown[c] = 0; }
    for (int c = 0; c < 7; c++) {
        for (int k = 0; k <= c; k++) tcol[c][tn[c]++] = stock[--stock_n];
        tdown[c] = c;
    }
    sel_kind = 0;
    sel_idx = 0;
    won = 0;
    serial_write("solitaire: dealt stock=");
    serial_write_dec((uint64_t)stock_n);
    serial_write("\n");
}

/* after cards left column c: a face-down card now on top turns over */
static void after_remove(int c)
{
    if (tn[c] == 0) tdown[c] = 0;
    else if (tdown[c] > tn[c]) tdown[c] = tn[c];
    else if (tdown[c] == tn[c]) tdown[c]--;
}

static int check_win(void)
{
    for (int s = 0; s < 4; s++) if (found[s] != 13) return 0;
    if (won) return 1;
    won = 1;
    serial_write("solitaire: won score=52\n");
    return 1;
}

static void draw_from_stock(void)
{
    if (stock_n > 0) {
        waste[waste_n++] = stock[--stock_n];
        serial_write("solitaire: draw waste=");
        serial_write_dec((uint64_t)waste_n);
        serial_write(" stock=");
        serial_write_dec((uint64_t)stock_n);
        serial_write("\n");
    } else if (waste_n > 0) {
        while (waste_n > 0) stock[stock_n++] = waste[--waste_n];
        serial_write("solitaire: recycle stock=");
        serial_write_dec((uint64_t)stock_n);
        serial_write("\n");
    }
}

/* can the card run starting at (kind, idx) drop on column c? */
static int can_drop_col(int kind, int idx, int c)
{
    uint8_t first;
    if (kind == 1) first = waste[waste_n - 1];
    else if (kind >= 2) first = tcol[kind - 2][idx];
    else return 0;
    if (tn[c] == 0) return card_rank(first) == 13;
    uint8_t top = tcol[c][tn[c] - 1];
    if (c == kind - 2) return 0;
    return suit_red(card_suit(top)) != suit_red(card_suit(first)) &&
           card_rank(top) == card_rank(first) + 1;
}

static int can_drop_foundation(int kind, int idx)
{
    if (kind == 1) {
        if (waste_n <= 0) return 0;
        uint8_t c = waste[waste_n - 1];
        return card_rank(c) == found[card_suit(c)] + 1;
    }
    if (kind >= 2) {
        int col = kind - 2;
        if (idx != tn[col] - 1) return 0;      /* only a single top card */
        uint8_t c = tcol[col][idx];
        return card_rank(c) == found[card_suit(c)] + 1;
    }
    return 0;
}

static void move_to_col(int c)
{
    int kind = sel_kind, idx = sel_idx;
    int count = 0;
    if (kind == 1) {
        tcol[c][tn[c]++] = waste[--waste_n];
        count = 1;
    } else {
        int from = kind - 2;
        while (idx < tn[from]) tcol[c][tn[c]++] = tcol[from][idx++];
        count = idx - sel_idx;
        tn[from] = sel_idx;
        after_remove(from);
    }
    sel_kind = 0;
    serial_write("solitaire: move ");
    serial_write_dec((uint64_t)count);
    serial_write(" col=");
    serial_write_dec((uint64_t)c);
    serial_write("\n");
}

static void move_to_foundation(void)
{
    int kind = sel_kind, idx = sel_idx;
    if (kind == 1) {
        uint8_t c = waste[--waste_n];
        found[card_suit(c)] = (uint8_t)card_rank(c);
        serial_write("solitaire: foundation ");
        serial_write_dec((uint64_t)found[card_suit(c)]);
        serial_write("\n");
    } else {
        int from = kind - 2;
        uint8_t c = tcol[from][--tn[from]];
        after_remove(from);
        found[card_suit(c)] = (uint8_t)card_rank(c);
        (void)idx;
        serial_write("solitaire: foundation ");
        serial_write_dec((uint64_t)found[card_suit(c)]);
        serial_write("\n");
    }
    sel_kind = 0;
    check_win();
}

/* ---- geometry ------------------------------------------------------------ */
static int col_x(int c) { return MX + c * (CW + GX); }
static int tab_y(int c, int i)
{
    int y = TABY;
    for (int k = 0; k < i; k++)
        y += k < tdown[c] ? DOWN_DY : UP_DY;
    return y;
}

/* encoded hit: column * 32 + card index, or column * 32 + 31 for an empty
 * column's slot; -1 when nothing is under the pointer. */
static int hit_column(int lx, int ly)
{
    if (ly < TABY - 6) return -1;
    for (int c = 0; c < 7; c++) {
        if (lx < col_x(c) || lx >= col_x(c) + CW) continue;
        if (tn[c] == 0) return c * 32 + 31;
        for (int i = tn[c] - 1; i >= 0; i--)
            if (ly >= tab_y(c, i)) return c * 32 + i;
        return -1;
    }
    return -1;
}

void solitaire_click(int mx, int my, int button, int wx, int wy, int ww, int wh)
{
    if (!active || won) return;
    (void)button; (void)ww; (void)wh;
    int lx = mx - wx, ly = my - wy;
    if (ly < TABY - 6) {
        /* top row: stock (0), waste (1), foundations (3..6) */
        int k = -1;
        for (int c = 0; c < 7; c++)
            if (lx >= col_x(c) && lx < col_x(c) + CW) k = c;
        if (k < 0) return;
        if (k == 0) { draw_from_stock(); sel_kind = 0; return; }
        if (k == 1) {
            if (waste_n <= 0) return;
            if (sel_kind == 1) { sel_kind = 0; slog("deselect"); }
            else { sel_kind = 1; sel_idx = waste_n - 1; slog("select waste"); }
            return;
        }
        if (k >= 3 && sel_kind) {
            if (can_drop_foundation(sel_kind, sel_idx)) { move_to_foundation(); return; }
            sel_kind = 0;
            slog("deselect");
        }
        return;
    }
    int h = hit_column(lx, ly);
    if (h < 0) { if (sel_kind) { sel_kind = 0; slog("deselect"); } return; }
    int c = h / 32, i = h % 32;            /* i == 31: empty column slot */
    if (sel_kind) {
        if (sel_kind == c + 2) {
            /* same column: a face-up card lower down re-selects from there */
            if (i != 31 && i > sel_idx && i >= tdown[c]) {
                sel_idx = i;
                serial_write("solitaire: select ");
                serial_write_dec((uint64_t)(tn[c] - i));
                serial_write("\n");
            } else {
                sel_kind = 0;
                slog("deselect");
            }
            return;
        }
        if (can_drop_col(sel_kind, sel_idx, c)) { move_to_col(c); return; }
        sel_kind = 0;
        slog("deselect");
        return;
    }
    if (i != 31 && i >= tdown[c]) {
        sel_kind = c + 2;
        sel_idx = i;
        serial_write("solitaire: select ");
        serial_write_dec((uint64_t)(tn[c] - i));
        serial_write("\n");
    }
}

void solitaire_key(int ch)
{
    if (!active) return;
    if (ch == 'n' || ch == 'N') {
        rng = (uint32_t)timer_ticks() * 2654435761u + 0x9E3779B9u;
        deal();
        return;
    }
    if (ch == 27 || ch == 'z' || ch == 'Z') {
        if (sel_kind) { sel_kind = 0; slog("deselect"); }
        return;
    }
}

/* ---- drawing ------------------------------------------------------------- */
static void draw_card_back(int x, int y)
{
    gfx_round_rect(x, y, CW, CH, 6, w11_accent_deep());
    w11_box(x, y, CW, CH, 6, w11_accent_deep(), w11_border_strong());
    /* simple lattice pattern */
    for (int i = 8; i < CW - 8; i += 8)
        gfx_fill(x + i, y + 8, 2, CH - 16, w11_accent());
    for (int j = 10; j < CH - 8; j += 10)
        gfx_fill(x + 8, y + j, CW - 16, 1, w11_accent());
}

static void draw_card_face(int x, int y, uint8_t card, int selected)
{
    int rank = card_rank(card), suit = card_suit(card);
    uint32_t ink = suit_red(suit) ? gfx_rgb(0xD0, 0x20, 0x20) : gfx_rgb(0x20, 0x20, 0x28);
    gfx_round_rect(x, y, CW, CH, 6, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(x, y, CW, CH, selected ? w11_accent() : gfx_rgb(0xB0, 0xB4, 0xBE));
    if (selected) gfx_frame(x + 1, y + 1, CW - 2, CH - 2, w11_accent());
    char rk[4];
    int n = 0;
    if (rank == 10) { rk[n++] = '1'; rk[n++] = '0'; }
    else if (rank == 1) rk[n++] = 'A';
    else if (rank == 11) rk[n++] = 'V';
    else if (rank == 12) rk[n++] = 'D';
    else if (rank == 13) rk[n++] = 'R';
    else rk[n++] = (char)('0' + rank);
    rk[n] = 0;
    gfx_text_ui_bold(x + 5, y + 4, rk, ink);
    gfx_text_ui(x + 5 + (rank == 10 ? 22 : 12), y + 4, suit_letter(suit), ink);
    int sw = gfx_text_ui_big_width(suit_letter(suit));
    gfx_text_ui_big(x + (CW - sw) / 2, y + CH / 2 - 12, suit_letter(suit), ink);
}

static void draw_slot(int x, int y)
{
    w11_box(x, y, CW, CH, 6, w11_layer(), w11_border());
}

void solitaire_draw(int x, int y, int w, int h)
{
    if (!active) return;
    (void)w; (void)h;
    gfx_fill(x, y, w, h, w11_bg());

    /* stock and waste */
    int sx = x + col_x(0), sy = y + TOPY;
    if (stock_n > 0) {
        draw_card_back(sx, sy);
        if (stock_n > 1) {
            gfx_frame(sx + 2, sy - 2, CW, CH, w11_border_strong());
        }
        char nb[8];
        int k = 0, v = stock_n;
        char t[8];
        int n = 0;
        while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
        while (n > 0) nb[k++] = t[--n];
        nb[k] = 0;
        gfx_text_ui(x + col_x(0) + 4, sy + CH - 14, nb, w11_white());
    } else {
        draw_slot(sx, sy);
        gfx_text_ui(x + col_x(0) + 22, sy + 34, "Vide", w11_muted());
    }
    int wx = x + col_x(1);
    if (waste_n > 0) {
        if (waste_n > 1) {
            gfx_round_rect(wx - 3, sy - 3, CW, CH, 6, gfx_rgb(0xDD, 0xE1, 0xE8));
            gfx_frame(wx - 3, sy - 3, CW, CH, gfx_rgb(0xB0, 0xB4, 0xBE));
        }
        draw_card_face(wx, sy, waste[waste_n - 1], sel_kind == 1);
    } else {
        draw_slot(wx, sy);
        gfx_text_ui(wx + 22, sy + 34, "Vide", w11_muted());
    }
    /* label under stock/waste */
    gfx_text_ui(x + col_x(0), sy + CH + 4, "Pioche", w11_muted());

    /* foundations */
    for (int s = 0; s < 4; s++) {
        int fx = x + col_x(3 + s);
        draw_slot(fx, sy);
        if (found[s] > 0) {
            draw_card_face(fx, sy, (uint8_t)(s * 13 + found[s] - 1), 0);
        } else {
            gfx_text_ui(fx + 22, sy + 34, suit_letter(s), w11_muted());
        }
    }

    /* tableau */
    for (int c = 0; c < 7; c++) {
        int cx = x + col_x(c);
        if (tn[c] == 0) {
            draw_slot(cx, y + TABY);
            continue;
        }
        for (int i = 0; i < tn[c]; i++) {
            int cy = y + tab_y(c, i);
            if (i < tdown[c]) draw_card_back(cx, cy);
            else {
                int sel = sel_kind == c + 2 && i >= sel_idx;
                draw_card_face(cx, cy, tcol[c][i], sel);
            }
        }
    }

    if (won) {
        gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 140);
        int tw = gfx_text_ui_big_width("Gagne !");
        gfx_text_ui_big(x + (w - tw) / 2, y + h / 2 - 20, "Gagne !", w11_white());
        int tw2 = gfx_text_ui_width("N pour une nouvelle partie");
        gfx_text_ui(x + (w - tw2) / 2, y + h / 2 + 10, "N pour une nouvelle partie", w11_white());
    }
}

/* ---- public API ---------------------------------------------------------- */
void solitaire_open(void)
{
    active = 1;
    rng = (uint32_t)timer_ticks() * 2654435761u + 0x9E3779B9u;
    deal();
    slog("opened");
}

int solitaire_active(void) { return active; }

void solitaire_close(void)
{
    if (!active) return;
    active = 0;
    slog("closed");
}

void solitaire_focus_lost(void)
{
    if (!active) return;
    while (keyboard_take_raw() >= 0) { }
    sel_kind = 0;
    slog("focus lost");
}
