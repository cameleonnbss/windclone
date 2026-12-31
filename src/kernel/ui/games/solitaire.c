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
#include "wccards.h"
#include "vfs.h"
#include "wcabi.h"
#include "disk.h"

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
/* Keyboard cursor (Windows Solitaire style): kb_kind 0 = stock, 1 = waste,
 * 2..5 = foundation 0..3, 6..12 = tableau column 0..6. kb_idx selects a
 * face-up card inside a column (31 = the empty slot). */
static int kb_on, kb_kind, kb_idx;
static int csi, csi_tick;
static uint32_t last_click_tick;
static int last_click_kind, last_click_idx;
#define DBLCLICK_TICKS 30             /* 300 ms at 100 Hz */
static uint32_t rng;
static int score, best_score;       /* persisted in /solitaire.save */
static int games, wins;
static int save_loaded;
static int resumed;

#define UNDO_MAX 32
typedef struct {
    uint8_t stock[52];
    int stock_n;
    uint8_t waste[52];
    int waste_n;
    uint8_t found[4];
    uint8_t tcol[7][MAXCOL];
    int tn[7];
    int tdown[7];
    int score;
    int won;
} SolSnap;
static SolSnap undo_stack[UNDO_MAX];
static int undo_n;

/* card byte: suit * 13 + (rank - 1); suit 0 spade, 1 heart, 2 diamond, 3 club */
static int card_rank(uint8_t c) { return wc_card_rank(c); }
static int card_suit(uint8_t c) { return wc_card_suit(c); }
static int suit_red(int s) { return wc_suit_red(s); }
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

/* ---- disk save: /solitaire.save (v0.1.592) ------------------------------ */
static int ssave_num(char *b, int n, int v)
{
    char t[12];
    int k = 0;
    if (v < 0) v = 0;
    if (v == 0) t[k++] = '0';
    while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[n++] = t[--k];
    return n;
}

static int ssave_find(const char *buf, const char *key)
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

static int board_pack(uint8_t *b)
{
    int k = 0;
    b[k++] = (uint8_t)stock_n;
    b[k++] = (uint8_t)waste_n;
    for (int s = 0; s < 4; s++) b[k++] = found[s];
    for (int c = 0; c < 7; c++) b[k++] = (uint8_t)tn[c];
    for (int c = 0; c < 7; c++) b[k++] = (uint8_t)tdown[c];
    b[k++] = (uint8_t)(won ? 1 : 0);
    for (int i = 0; i < stock_n; i++) b[k++] = stock[i];
    for (int i = 0; i < waste_n; i++) b[k++] = waste[i];
    for (int c = 0; c < 7; c++)
        for (int i = 0; i < tn[c]; i++) b[k++] = tcol[c][i];
    return k;
}

static int board_unpack(const uint8_t *b, int len)
{
    int k = 0;
    if (len < 2 + 4 + 7 + 7 + 1) return 0;
    int sn = b[k++], wn = b[k++];
    if (sn < 0 || sn > 52 || wn < 0 || wn > 52) return 0;
    uint8_t fd[4];
    for (int s = 0; s < 4; s++) { fd[s] = b[k++]; if (fd[s] > 13) return 0; }
    int tna[7], tda[7];
    for (int c = 0; c < 7; c++) {
        tna[c] = b[k++];
        if (tna[c] < 0 || tna[c] > MAXCOL) return 0;
    }
    for (int c = 0; c < 7; c++) {
        tda[c] = b[k++];
        if (tda[c] < 0 || tda[c] > tna[c]) return 0;
    }
    int wv = b[k++];
    int total = k + sn + wn;
    for (int c = 0; c < 7; c++) total += tna[c];
    if (total != len) return 0;
    stock_n = sn;
    waste_n = wn;
    for (int s = 0; s < 4; s++) found[s] = fd[s];
    for (int c = 0; c < 7; c++) { tn[c] = tna[c]; tdown[c] = tda[c]; }
    won = wv ? 1 : 0;
    for (int i = 0; i < sn; i++) stock[i] = b[k++];
    for (int i = 0; i < wn; i++) waste[i] = b[k++];
    for (int c = 0; c < 7; c++)
        for (int i = 0; i < tna[c]; i++) tcol[c][i] = b[k++];
    return 1;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int ssave_board_find(const char *buf, uint8_t *out, int cap)
{
    for (int pos = 0; buf[pos]; ) {
        int st = pos;
        while (buf[pos] && buf[pos] != '\n') pos++;
        int ok = 1;
        const char *key = "board=";
        for (int i = 0; i < 6; i++)
            if (st + i >= pos || buf[st + i] != key[i]) { ok = 0; break; }
        if (ok) {
            int n = 0, i = st + 6;
            while (i + 1 < pos && n < cap) {
                int hi = hexval(buf[i]), lo = hexval(buf[i + 1]);
                if (hi < 0 || lo < 0) return -1;
                out[n++] = (uint8_t)((hi << 4) | lo);
                i += 2;
            }
            return (i == pos) ? n : -1;
        }
        if (buf[pos] == '\n') pos++;
    }
    return -1;
}

static void solitaire_load_save(void)
{
    if (save_loaded)
        return;
    save_loaded = 1;
    best_score = 0;
    games = 0;
    wins = 0;
    resumed = 0;
    int fd = vfs_open("/solitaire.save");
    if (fd >= 0) {
        char buf[320];
        int got = (int)vfs_read(fd, buf, sizeof buf - 1);
        vfs_close(fd);
        if (got > 0) {
            buf[got] = 0;
            int saved_score = -1;
            int v = ssave_find(buf, "score=");
            if (v >= 0) saved_score = v;
            v = ssave_find(buf, "best=");
            if (v >= 0) best_score = v;
            v = ssave_find(buf, "games=");
            if (v >= 0) games = v;
            v = ssave_find(buf, "wins=");
            if (v >= 0) wins = v;
            uint8_t sb[96];
            int bn = ssave_board_find(buf, sb, sizeof sb);
            if (bn > 0 && board_unpack(sb, bn)) {
                resumed = 1;
                if (saved_score >= 0) score = saved_score;
            }
        }
    }
    serial_write("solitaire: save loaded best=");
    serial_write_dec((uint64_t)best_score);
    serial_write(" games=");
    serial_write_dec((uint64_t)games);
    serial_write(" wins=");
    serial_write_dec((uint64_t)wins);
    serial_write("\n");
}

static void solitaire_save(const char *why)
{
    int fd = vfs_open_flags("/solitaire.save",
                            WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        char b[320];
        int n = 0;
        b[n++] = 's'; b[n++] = 'c'; b[n++] = 'o'; b[n++] = 'r'; b[n++] = 'e'; b[n++] = '=';
        n = ssave_num(b, n, score);
        b[n++] = '\n';
        b[n++] = 'b'; b[n++] = 'e'; b[n++] = 's'; b[n++] = 't'; b[n++] = '=';
        n = ssave_num(b, n, best_score);
        b[n++] = '\n';
        b[n++] = 'g'; b[n++] = 'a'; b[n++] = 'm'; b[n++] = 'e'; b[n++] = 's'; b[n++] = '=';
        n = ssave_num(b, n, games);
        b[n++] = '\n';
        b[n++] = 'w'; b[n++] = 'i'; b[n++] = 'n'; b[n++] = 's'; b[n++] = '=';
        n = ssave_num(b, n, wins);
        b[n++] = '\n';
        b[n++] = 'b'; b[n++] = 'o'; b[n++] = 'a'; b[n++] = 'r'; b[n++] = 'd'; b[n++] = '=';
        uint8_t pk[96];
        int pn = board_pack(pk);
        for (int i = 0; i < pn; i++) {
            static const char hx[] = "0123456789abcdef";
            b[n++] = hx[(pk[i] >> 4) & 15];
            b[n++] = hx[pk[i] & 15];
        }
        b[n++] = '\n';
        vfs_write(fd, b, (uint64_t)n);
        vfs_close(fd);
        disk_save();
    }
    serial_write("solitaire: save score=");
    serial_write_dec((uint64_t)score);
    serial_write(" best=");
    serial_write_dec((uint64_t)best_score);
    serial_write(" games=");
    serial_write_dec((uint64_t)games);
    serial_write(" wins=");
    serial_write_dec((uint64_t)wins);
    if (why != NULL) {
        serial_write(" on ");
        serial_write(why);
    }
    serial_write("\n");
}

static uint32_t srand_next(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static void deal(void)
{
    games++;
    score = 0;
    undo_n = 0;
    resumed = 0;
    wc_deck_fill(stock);
    wc_deck_shuffle(stock, srand_next);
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
    kb_on = 1; kb_kind = 0; kb_idx = 31;
    csi = 0;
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

/* ---- keyboard cursor ---------------------------------------------------- */
static void draw_from_stock(void);
static int can_drop_col(int kind, int idx, int c);
static int can_drop_foundation(int kind, int idx);
static void move_to_col(int c);
static void move_to_foundation(void);

static int col_top_idx(int c)
{
    return tn[c] > 0 ? tn[c] - 1 : 31;
}

static void kb_enter_col(int c)
{
    if (c < 0) c = 0;
    if (c > 6) c = 6;
    kb_kind = 6 + c;
    kb_idx = col_top_idx(c);
}

/* Left/right in the top row walks stock, waste, then the four foundations. */
static int top_next(int kind, int dir)
{
    static const int order[6] = { 0, 1, 2, 3, 4, 5 };
    int p = 0;
    for (int i = 0; i < 6; i++) if (order[i] == kind) p = i;
    p += dir;
    if (p < 0) p = 0;
    if (p > 5) p = 5;
    return order[p];
}

static void kb_move(int dir)
{
    kb_on = 1;
    if (kb_kind < 6) {
        if (dir == 'C') { kb_kind = top_next(kb_kind, 1); return; }
        if (dir == 'D') { kb_kind = top_next(kb_kind, -1); return; }
        if (dir == 'B') {                    /* down: same screen column */
            if (kb_kind == 0) kb_enter_col(0);
            else if (kb_kind == 1) kb_enter_col(1);
            else kb_enter_col(kb_kind + 1);  /* foundation 0..3 -> col 3..6 */
        }
        return;
    }
    {
        int c = kb_kind - 6;
        if (dir == 'C') { kb_enter_col(c + 1); return; }
        if (dir == 'D') { kb_enter_col(c - 1); return; }
        if (dir == 'A') {                    /* up: card above, then top row */
            if (tn[c] > 0 && kb_idx > tdown[c] && kb_idx > 0) {
                kb_idx--;
                return;
            }
            if (c == 0) kb_kind = 0;
            else if (c == 1) kb_kind = 1;
            else if (c >= 3) kb_kind = c - 1;   /* col 3..6 -> foundation 2..5 */
            return;
        }
        if (dir == 'B') {                    /* down: next face-up card */
            if (tn[c] > 0 && kb_idx < tn[c] - 1) { kb_idx++; return; }
            return;
        }
    }
}

/* Enter/Space: does what a mouse click on the highlighted target does. */
static void kb_activate(void)
{
    if (!kb_on) { kb_on = 1; return; }
    if (kb_kind == 0) {
        draw_from_stock();
        sel_kind = 0;
        return;
    }
    if (kb_kind == 1) {
        if (waste_n <= 0) return;
        if (sel_kind == 1) { sel_kind = 0; slog("deselect"); }
        else { sel_kind = 1; sel_idx = waste_n - 1; slog("select waste"); }
        return;
    }
    if (kb_kind >= 2 && kb_kind <= 5) {
        if (sel_kind && can_drop_foundation(sel_kind, sel_idx)) { move_to_foundation(); return; }
        if (sel_kind) { sel_kind = 0; slog("deselect"); }
        return;
    }
    {
        int c = kb_kind - 6;
        if (tn[c] == 0) {
            if (sel_kind && can_drop_col(sel_kind, sel_idx, c)) move_to_col(c);
            else if (sel_kind) { sel_kind = 0; slog("deselect"); }
            return;
        }
        int i = kb_idx;
        if (i >= tn[c]) i = tn[c] - 1;
        if (i < tdown[c]) i = tdown[c];
        if (i > tn[c] - 1) i = tn[c] - 1;
        if (sel_kind == c + 2) {
            if (i > sel_idx) {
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
        if (sel_kind) {
            if (can_drop_col(sel_kind, sel_idx, c)) move_to_col(c);
            else { sel_kind = 0; slog("deselect"); }
            return;
        }
        sel_kind = c + 2;
        sel_idx = i;
        serial_write("solitaire: select ");
        serial_write_dec((uint64_t)(tn[c] - i));
        serial_write("\n");
    }
}

/* Try to send the current selection (or the card under the cursor) to its
 * foundation, like F on Windows Solitaire. */
static void kb_to_foundation(void)
{
    if (!sel_kind && kb_on) {
        if (kb_kind == 1 && waste_n > 0) { sel_kind = 1; sel_idx = waste_n - 1; }
        else if (kb_kind >= 6) {
            int c = kb_kind - 6;
            if (tn[c] > 0) { sel_kind = c + 2; sel_idx = tn[c] - 1; }
        }
    }
    if (sel_kind && can_drop_foundation(sel_kind, sel_idx)) { move_to_foundation(); return; }
    if (sel_kind) { sel_kind = 0; slog("deselect"); }
}

static int check_win(void)
{
    for (int s = 0; s < 4; s++) if (found[s] != 13) return 0;
    if (won) return 1;
    won = 1;
    wins++;
    if (score > best_score) best_score = score;
    serial_write("solitaire: won score=");
    serial_write_dec((uint64_t)score);
    serial_write(" games=");
    serial_write_dec((uint64_t)games);
    serial_write(" wins=");
    serial_write_dec((uint64_t)wins);
    serial_write("\n");
    solitaire_save("win");
    return 1;
}

static void snap_push(void)
{
    if (undo_n >= UNDO_MAX) {
        for (int i = 0; i < UNDO_MAX - 1; i++) undo_stack[i] = undo_stack[i + 1];
        undo_n = UNDO_MAX - 1;
    }
    SolSnap *s = &undo_stack[undo_n++];
    s->stock_n = stock_n;
    s->waste_n = waste_n;
    for (int i = 0; i < 52; i++) { s->stock[i] = stock[i]; s->waste[i] = waste[i]; }
    for (int i = 0; i < 4; i++) s->found[i] = found[i];
    for (int c = 0; c < 7; c++) {
        s->tn[c] = tn[c];
        s->tdown[c] = tdown[c];
        for (int i = 0; i < tn[c]; i++) s->tcol[c][i] = tcol[c][i];
    }
    s->score = score;
    s->won = won;
}

static void solitaire_undo(void)
{
    if (undo_n <= 0) { slog("undo empty"); return; }
    SolSnap *s = &undo_stack[--undo_n];
    stock_n = s->stock_n;
    waste_n = s->waste_n;
    for (int i = 0; i < 52; i++) { stock[i] = s->stock[i]; waste[i] = s->waste[i]; }
    for (int i = 0; i < 4; i++) found[i] = s->found[i];
    for (int c = 0; c < 7; c++) {
        tn[c] = s->tn[c];
        tdown[c] = s->tdown[c];
        for (int i = 0; i < tn[c]; i++) tcol[c][i] = s->tcol[c][i];
    }
    score = s->score;
    won = s->won;
    sel_kind = 0;
    serial_write("solitaire: undo score=");
    serial_write_dec((uint64_t)score);
    serial_write(" stock=");
    serial_write_dec((uint64_t)stock_n);
    serial_write(" waste=");
    serial_write_dec((uint64_t)waste_n);
    serial_write("\n");
}

static void draw_from_stock(void)
{
    if (stock_n > 0) {
        snap_push();
        waste[waste_n++] = stock[--stock_n];
        score += 1;                       /* +1 per card turned from stock */
        serial_write("solitaire: draw waste=");
        serial_write_dec((uint64_t)waste_n);
        serial_write(" stock=");
        serial_write_dec((uint64_t)stock_n);
        serial_write("\n");
    } else if (waste_n > 0) {
        snap_push();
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
    if (c == kind - 2) return 0;
    return wc_card_to_tableau(first, tn[c] ? tcol[c][tn[c] - 1] : 0,
                              tn[c] == 0);
}

static int can_drop_foundation(int kind, int idx)
{
    if (kind == 1) {
        if (waste_n <= 0) return 0;
        uint8_t c = waste[waste_n - 1];
        return wc_card_to_foundation(c, found[card_suit(c)]);
    }
    if (kind >= 2) {
        int col = kind - 2;
        if (idx != tn[col] - 1) return 0;      /* only a single top card */
        uint8_t c = tcol[col][idx];
        return wc_card_to_foundation(c, found[card_suit(c)]);
    }
    return 0;
}

static void move_to_col(int c)
{
    snap_push();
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
    score += 5;                           /* +5 per card moved to tableau */
    serial_write("solitaire: move ");
    serial_write_dec((uint64_t)count);
    serial_write(" col=");
    serial_write_dec((uint64_t)c);
    serial_write("\n");
}

static void move_to_foundation(void)
{
    snap_push();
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
    score += 10;                          /* +10 per card to foundation */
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
            /* Double click on the waste: send it to its foundation. */
            uint32_t now = timer_ticks();
            if (sel_kind == 1 && last_click_kind == 1 && now - last_click_tick <= DBLCLICK_TICKS) {
                last_click_kind = 0;
                if (can_drop_foundation(1, waste_n - 1)) { move_to_foundation(); return; }
            }
            last_click_tick = now; last_click_kind = 1; last_click_idx = waste_n - 1;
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
            /* Double click on the selected top card: straight to foundation. */
            uint32_t dnow = timer_ticks();
            if (i != 31 && i == tn[c] - 1 && last_click_kind == c + 2 &&
                last_click_idx == i && dnow - last_click_tick <= DBLCLICK_TICKS &&
                can_drop_foundation(c + 2, i)) {
                last_click_kind = 0;
                move_to_foundation();
                return;
            }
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
        uint32_t now = timer_ticks();
        /* Double click on a single top card: straight to its foundation. */
        if (i == tn[c] - 1 && last_click_kind == c + 2 && last_click_idx == i &&
            now - last_click_tick <= DBLCLICK_TICKS) {
            last_click_kind = 0;
            if (can_drop_foundation(c + 2, i)) { sel_kind = c + 2; sel_idx = i; move_to_foundation(); return; }
        }
        last_click_tick = now; last_click_kind = c + 2; last_click_idx = i;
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
        kb_on = 1; kb_kind = 0; kb_idx = 31;
        return;
    }
    /* Arrow keys arrive as ESC [ A..D (CSI), like every other game here. */
    if (csi == 1) {
        csi = 0;
        if (ch == '[') { csi = 2; csi_tick = (int)timer_ticks(); return; }
    } else if (csi == 2) {
        csi = 0;
        if (ch >= 'A' && ch <= 'D') {
            kb_move(ch);
            serial_write("solitaire: kb cursor ");
            serial_write_dec((uint64_t)kb_kind);
            serial_write(" ");
            serial_write_dec((uint64_t)kb_idx);
            serial_write("\n");
            return;
        }
        return;
    }
    if (csi == 1 && (int)timer_ticks() - csi_tick > 30)
        csi = 0;
    if (ch == 27) {
        if (sel_kind) { sel_kind = 0; slog("deselect"); }
        csi = 1;
        csi_tick = (int)timer_ticks();
        return;
    }
    if (ch == 'z' || ch == 'Z') {
        if (sel_kind) { sel_kind = 0; slog("deselect"); }
        return;
    }
    if (ch == 'u' || ch == 'U') {
        solitaire_undo();
        return;
    }
    if (!won) {
        if (ch == '\r' || ch == '\n' || ch == ' ') { kb_activate(); return; }
        if (ch == 'd' || ch == 'D') { draw_from_stock(); sel_kind = 0; return; }
        if (ch == 'f' || ch == 'F') { kb_to_foundation(); return; }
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
        if (kb_on && kb_kind == c + 6 && tn[c] > 0) {
            int ki = kb_idx;
            if (ki >= tn[c]) ki = tn[c] - 1;
            if (ki < tdown[c]) ki = tdown[c];
            gfx_frame(cx - 2, y + tab_y(c, ki) - 2, CW + 4, CH + 4, w11_accent());
        }
    }
    if (kb_on && kb_kind < 6) {
        int kap;    /* top-row screen column of the keyboard cursor */
        if (kb_kind == 0) kap = 0; else if (kb_kind == 1) kap = 1; else kap = kb_kind + 1;
        gfx_frame(x + col_x(kap) - 2, sy - 2, CW + 4, CH + 4, w11_accent());
    }

    /* score and persisted record along the bottom edge */
    char sb[64];
    int n = 0;
    const char *p1 = "Score ";
    for (int i = 0; p1[i]; i++) sb[n++] = p1[i];
    n = ssave_num(sb, n, score);
    sb[n] = 0;
    gfx_text_ui_bold(x + MX, y + h - 26, sb, w11_ink());
    n = 0;
    const char *p2 = "Record ";
    for (int i = 0; p2[i]; i++) sb[n++] = p2[i];
    n = ssave_num(sb, n, best_score);
    sb[n] = 0;
    gfx_text_ui(x + MX + 150, y + h - 26, sb, w11_muted());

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
    solitaire_load_save();
    rng = (uint32_t)timer_ticks() * 2654435761u + 0x9E3779B9u;
    if (resumed) {
        sel_kind = 0;
        serial_write("solitaire: resumed stock=");
        serial_write_dec((uint64_t)stock_n);
        serial_write(" waste=");
        serial_write_dec((uint64_t)waste_n);
        serial_write(" score=");
        serial_write_dec((uint64_t)score);
        serial_write("\n");
    } else {
        deal();
    }
    slog("opened");
}

int solitaire_active(void) { return active; }

void solitaire_close(void)
{
    if (!active) return;
    if (score > best_score) best_score = score;
    solitaire_save("close");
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
