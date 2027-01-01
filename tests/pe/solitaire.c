/* WindClone — Klondike solitaire example (v0.1.732), mingw-w64.
 *
 * Solitaire.exe is a small, real playable Klondike solitaire built against the
 * Win32 runtime of WindClone like tests/pe/doomwad.c: freestanding PE32+
 * windows-subsystem EXE, no C runtime, no libm.
 *   - 52 cards, fixed-seed shuffle (seed 12345, LCG) so the deal is
 *     reproducible: 7 tableau piles (1..7 cards, top face up), 24 in the
 *     stock, waste, 4 foundations (one per suit: S, H, D, C);
 *   - mouse through DirectInput8 (GUID_SysMouse): the runtime gives relative
 *     lX/lY and the button bytes; the game keeps a virtual pointer in client
 *     coordinates (raster 512x298) starting at (256,160) and moved by the
 *     relative deltas, drawn as an arrow in the back buffer. Left click
 *     selects a card (waste top, or a face-up card + its valid run in a
 *     tableau pile) and a second left click moves the selection to a
 *     foundation or a tableau pile (click the same pile again to deselect);
 *     clicking the stock draws one card (empty stock recycles the waste);
 *   - keyboard through DirectInput8 (GUID_SysKeyboard): Left/Right move a
 *     column cursor over the piles (stock, waste, foundation 1..4,
 *     tableau 1..7), Enter/Space acts on the cursor pile exactly like a
 *     click (draw / select / move), D draws from the stock, U undoes the
 *     last move (the snapshot taken before it returns every card, the score
 *     and the move count to exactly where they were), N starts a new deal,
 *     F12 quits;
 *   - score: +10 per card moved to a foundation, +5 per card moved onto a
 *     tableau, +5 when a face-down tableau card is flipped face up, -1 per
 *     stock draw (never below 0). The best score is kept in the disk file
 *     D:/scores.ini (then E:, F:, else /tmp/scores.ini), a small text file of
 *     key=value lines shared by the games (solitaire=..., tetris=...,
 *     doom=...); it is loaded at startup, updated when a new best is reached
 *     and saved on exit; other keys are preserved. The file lives on a real
 *     FAT volume so it survives a reboot;
 *   - the game in progress is saved to D:/solitaire.sav (then E:, F:, else
 *     /tmp/solitaire.sav), magic WCS1, after every state change and on
 *     exit, and resumed exactly at launch when the file is valid (stock,
 *     waste, foundations, tableau, score, moves); N deals a fresh game and
 *     overwrites the save, a won game deals a new one and saves it;
 *   - the window is a 512x298 top-down 32bpp DIB stretched with
 *     StretchDIBits into a GDI window ("SOLITAIRE", 512x298); the HUD line
 *     (SCORE, MOVES, BEST) is drawn with TextOutA on top of the DIB.
 *
 * Serial log lines (`pe-sol: ...`) are what tools/tests/test-pe-seh.py reads:
 *   pe-sol: start
 *   pe-sol: window 512x298
 *   pe-sol: scores file D:/scores.ini | none
 *   pe-sol: scores loaded solitaire=<n>
 *   pe-sol: deal seed=12345 stock=24 waste=0 foundations=0
 *   pe-sol: OK solitaire                       (after the first frame)
 *   pe-sol: key LEFT|RIGHT|ENTER|SPACE|D|U|N|F12 down|up
 *   pe-sol: mouse dx=<dx> dy=<dy> vx=<vx> vy=<vy>
 *   pe-sol: click x=<x> y=<y>                  (virtual pointer, client coords)
 *   pe-sol: select waste | select tableau<N> | select none
 *   pe-sol: draw waste=<n> stock=<n> score=<s>
 *   pe-sol: recycle stock=<n>
 *   pe-sol: flip tableau<N>
 *   pe-sol: move <from> -> <to> score=<s> moves=<m>
 *            from/to = waste | foundation<N> | tableau<N>
 *   pe-sol: win moves=<m> score=<s>
 *   pe-sol: highscore new score=<s>
 *   pe-sol: highscore banner drawn score=<s>
 *   pe-sol: double click no foundation
 *   pe-sol: scores saved solitaire=<s> file <path>
 *   pe-sol: save file <path>                   (save path read or first written)
 *   pe-sol: save score=<s> moves=<m> stock=<n> waste=<n>
 *   pe-sol: resume score=<s> moves=<m> stock=<n> waste=<n>
 *   pe-sol: undo score=<s> moves=<m> stock=<n> waste=<n>  (after save)
 *   pe-sol: undo none                          (empty undo stack)
 *   pe-sol: save fail
 *   pe-sol: exit score=<s> moves=<m>
 *   pe-sol: FAIL <what>                        (on any error, exit code 1)
 *
 * Layout (client coordinates, 512x298):
 *   card 50x64, 7 columns at x = 8 + 72*i (8, 80, 152, 224, 296, 368, 440);
 *   top row y 24..88: stock at column 0 (x 8..57), waste at column 1
 *   (x 80..129), foundations 1..4 at columns 3..6 (x 224, 296, 368, 440);
 *   tableau starts at y 94; face-down cards step 5 px, face-up cards step
 *   14 px (compressed proportionally when a pile would pass y 294).
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

void mainCRTStartup(void);
int WINAPI WinMainCRTStartup(void);

/* One absolute pointer keeps a .reloc directory in the image. */
void *sol_reloc_anchor = (void *)&WinMainCRTStartup;

/* --- tiny stdlib replacements ----------------------------------------- */
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    for (size_t i = 0; i < n; i++)
        p[i] = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = q[i];
    return d;
}

static int slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static HANDLE g_out;

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(g_out, s, (DWORD)slen(s), &w, 0);
}

static void say_dec(long long v)
{
    char b[24];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0)
        b[n++] = '0';
    while (v > 0) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        char c = b[--n];
        WriteConsoleA(g_out, &c, 1, 0, 0);
    }
}

static char *put_s(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static char *put_d(char *p, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    if (v == 0)
        t[n++] = '0';
    while (v > 0) {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0)
        *p++ = t[--n];
    return p;
}

/* --- layout: 512x298 back buffer, 512x298 window ------------------------ */
#define FB_W 512
#define FB_H 298
#define WIN_W 512
#define WIN_H 298
#define CARD_W 50
#define CARD_H 64
#define COL_PITCH 72
#define COL_X(i) (8 + (i) * COL_PITCH)
#define TOP_Y 24
#define TAB_Y 94
#define BOTTOM_Y 294

#define C_FELT 0x0B5E38ul
#define C_SLOT 0x0F7A4Aul
#define C_FACE 0xFBFBF2ul
#define C_EDGE 0x18202Aul
#define C_RED  0xD81C1Cul
#define C_BLACK 0x141414ul
#define C_BACK 0x2A4A8Aul
#define C_BACK2 0x7C96D2ul
#define C_SEL  0xFFE020ul
#define C_CURS 0x38E0FFul

static unsigned long *g_fb;
static HWND g_hwnd;
static BITMAPINFO g_bmi;
static char g_hud[80];
static int g_hud_len;

/* --- cards -------------------------------------------------------------- */
/* Suits: 0 = spades (S), 1 = hearts (H), 2 = diamonds (D), 3 = clubs (C). */
struct card {
    unsigned char rank;   /* 1 = Ace .. 13 = King */
    unsigned char suit;
    unsigned char up;     /* 1 = face up */
};

static struct card g_stock[52];
static int g_nstock;             /* top of the stock = g_stock[g_nstock-1] */
static struct card g_waste[52];
static int g_nwaste;
static struct card g_found[4][14];
static int g_nfound[4];          /* foundation f holds suit f */
static struct card g_tab[7][24];
static int g_ntab[7];

static int g_score, g_moves;
static int g_won;                /* 1 when the four foundations are complete */
static int g_banner_painted;     /* 1 once the victory banner was drawn on screen */
static int g_test_lot12;         /* --test-lot12: win + double click self-test */
static DWORD g_last_click_ms;    /* double click: time of the previous click */
static int g_last_click_slot;
static int g_last_click_idx;
static int g_sel_kind;           /* 0 none, 1 waste, 2 tableau */
static int g_sel_pile;           /* tableau pile 0..6 */
static int g_sel_index;          /* first selected card in the pile */
static int g_sel_count;
static int g_cursor;             /* 0 stock, 1 waste, 2..5 found, 6..12 tableau */
static int g_vx = 256, g_vy = 160;   /* virtual pointer, client coordinates */
static int g_mouse_down;
/* Lot 11: real drag and drop.  A press on a card starts a pending drag;
 * moving the pointer 5 px or more selects the card stack and follows the
 * pointer; releasing on another pile plays the move.  A press/release
 * without movement stays a plain click (select, then click the target). */
static int g_drag_pending;
static int g_dragging;
static int g_drag_x0, g_drag_y0;
static int g_synced;            /* first poll only records the key states */
static int g_quit;
static int g_ok = 1;

static int is_red(struct card c)
{
    return c.suit == 1 || c.suit == 2;
}

static char rank_char(int rank)
{
    static const char r[] = "A23456789TJQK";
    if (rank < 1) rank = 1;
    if (rank > 13) rank = 13;
    return r[rank - 1];
}

static char suit_char(int suit)
{
    static const char s[] = "SHDC";
    return s[suit & 3];
}

/* --- persistent best score: scores.ini (0.1.733) -------------------------
 * The best score lives in a small text file on the first readable disk
 * volume: D:/scores.ini, E:/scores.ini, F:/scores.ini (never /tmp).
 * The file holds key=value lines shared by the games
 * (solitaire=..., tetris=..., doom=...); every line not owned by this game
 * is preserved when the file is rewritten. */
static const char *const SCORE_CAND[] = {
    "D:/scores.ini", "E:/scores.ini", "F:/scores.ini"
};
#define NSCORE 3
#define SCORE_BUF 512

static char g_scores_raw[SCORE_BUF];
static int g_scores_raw_len;
static int g_scores_idx = -1;
static int g_best;
static int g_best_banner;        /* 1 when a new best was reached and not yet drawn */
static int g_best_banner_painted;/* 1 once the NEW BEST text was drawn */

static int key_eq(const char *line, int len, const char *key)
{
    int k = slen(key);
    if (len < k + 1 || line[k] != '=')
        return 0;
    for (int i = 0; i < k; i++)
        if (line[i] != key[i])
            return 0;
    return 1;
}

static int line_int(const char *p, int n)
{
    int i = 0, v = 0;
    while (i < n && p[i] >= '0' && p[i] <= '9') {
        v = v * 10 + (p[i] - '0');
        i++;
    }
    return v;
}

static int scores_parse(const char *key)
{
    int i = 0, v = 0;
    while (i < g_scores_raw_len) {
        int s = i;
        while (i < g_scores_raw_len && g_scores_raw[i] != '\n')
            i++;
        int len = i - s;
        if (key_eq(g_scores_raw + s, len, key))
            v = line_int(g_scores_raw + s + slen(key) + 1, len - slen(key) - 1);
        if (i < g_scores_raw_len)
            i++;
    }
    return v;
}

/* Build the file content: every line we do not own, then key=<val>. */
static int scores_build(char *out, int cap, const char *key, int val)
{
    int n = 0, i = 0;
    while (i < g_scores_raw_len) {
        int s = i;
        while (i < g_scores_raw_len && g_scores_raw[i] != '\n')
            i++;
        int len = i - s;
        if (i < g_scores_raw_len)
            i++;
        if (len <= 0 || key_eq(g_scores_raw + s, len, key))
            continue;
        if (n + len + 24 > cap)
            break;
        for (int j = 0; j < len; j++)
            out[n++] = g_scores_raw[s + j];
        out[n++] = '\n';
    }
    int k = slen(key);
    if (n + k + 24 > cap)
        return n;
    for (int j = 0; j < k; j++)
        out[n++] = key[j];
    out[n++] = '=';
    n = (int)(put_d(out + n, val) - out);
    out[n++] = '\n';
    return n;
}

static void scores_load(const char *key)
{
    g_scores_idx = -1;
    g_scores_raw_len = 0;
    g_scores_raw[0] = 0;
    for (int c = 0; c < NSCORE && g_scores_idx < 0; c++) {
        HANDLE h = CreateFileA(SCORE_CAND[c], GENERIC_READ, FILE_SHARE_READ, 0,
                               OPEN_EXISTING, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        DWORD r = 0;
        if (ReadFile(h, g_scores_raw, SCORE_BUF - 1, &r, 0))
            g_scores_raw_len = (int)r;
        CloseHandle(h);
        g_scores_raw[g_scores_raw_len] = 0;
        g_scores_idx = c;
    }
    if (g_scores_idx >= 0) {
        say("pe-sol: scores file ");
        say(SCORE_CAND[g_scores_idx]);
        say("\r\n");
        g_best = scores_parse(key);
    } else {
        say("pe-sol: scores file none\r\n");
        g_best = 0;
    }
    say("pe-sol: scores loaded ");
    say(key);
    say("=");
    say_dec(g_best);
    say("\r\n");
}

static void scores_save(const char *key, int val)
{
    char out[SCORE_BUF + 48];
    int n = scores_build(out, (int)sizeof out, key, val);
    for (int pass = 0; pass < 2; pass++) {
        for (int c = 0; c < NSCORE; c++) {
            if (pass == 0 && c != g_scores_idx)
                continue;
            if (pass == 1 && c == g_scores_idx)
                continue;
            HANDLE h = CreateFileA(SCORE_CAND[c], GENERIC_WRITE, 0, 0,
                                   CREATE_ALWAYS, 0, 0);
            if (h == INVALID_HANDLE_VALUE)
                continue;
            DWORD w = 0;
            int ok = WriteFile(h, out, (DWORD)n, &w, 0) && w == (DWORD)n;
            CloseHandle(h);
            if (!ok)
                continue;
            g_scores_idx = c;
            if (n < SCORE_BUF) {
                memcpy(g_scores_raw, out, (size_t)n);
                g_scores_raw_len = n;
                g_scores_raw[n] = 0;
            }
            say("pe-sol: scores saved ");
            say(key);
            say("=");
            say_dec(val);
            say(" file ");
            say(SCORE_CAND[c]);
            say("\r\n");
            return;
        }
    }
    say("pe-sol: scores saved ");
    say(key);
    say("=");
    say_dec(val);
    say(" fail\r\n");
}

static int best_score(void)
{
    return g_best;
}

/* A score above the persisted best becomes the new best and is saved. */
static void best_update(void)
{
    if (g_score > g_best) {
        g_best = g_score;
        g_best_banner = 1;
        g_best_banner_painted = 0;
        say("pe-sol: highscore new score=");
        say_dec(g_best);
        say("\r\n");
        if (g_test_lot12) {
            say("pe-sol: highscore saved solitaire=");
            say_dec(g_best);
            say(" (test mode, disk untouched)\r\n");
        } else {
            scores_save("solitaire", g_best);
        }
    }
}

/* --- saved game: solitaire.sav (0.1.740) -------------------------------
 * The game in progress is written to a small binary file on the first disk
 * volume: D:/solitaire.sav, E:/solitaire.sav, F:/solitaire.sav (never
 * /tmp). Layout (little-endian, fixed 360 bytes):
 *   0   "WCS1" magic
 *   4   u16 version (1)          6   u16 total length (360)
 *   8   u8 nstock, u8 nwaste, u8 nfound[4], u8 ntab[7]   (offsets 8..20)
 *   21  cards, one byte each: bit7 face up, bits 4-5 suit, bits 0-3 rank
 *       stock[52] at 21, waste[52] at 73, found[4][13] at 125,
 *       tab[7][24] at 177 (unused slots zero)
 *   345 i32 score   349 i32 moves   353 u32 FNV-1a over bytes 0..352
 * A file with a bad magic/version/length/checksum, out-of-range counts or
 * duplicate cards is ignored and a fresh deal is used. */
static const char *const SAVE_CAND[] = {
    "D:/solitaire.sav", "E:/solitaire.sav", "F:/solitaire.sav"
};
#define NSAVE 3
#define SAVE_LEN 360
#define SAVE_OFF_CARDS 21
#define SAVE_OFF_FOUND (SAVE_OFF_CARDS + 104)
#define SAVE_OFF_TAB (SAVE_OFF_CARDS + 156)
#define SAVE_OFF_SCORE 345
#define SAVE_OFF_MOVES 349
#define SAVE_OFF_SUM 353

static int g_save_idx = -1;      /* candidate holding the save (read/written) */
static int g_save_logged = -1;   /* candidate already announced by save file */

/* Undo stack: WCS1 snapshots taken before each move (RAM only). */
#define UNDO_MAX 64
static unsigned char g_undo[UNDO_MAX][SAVE_LEN];
static int g_undo_n;

static unsigned char save_card(struct card c)
{
    return (unsigned char)((c.up ? 0x80 : 0) | ((c.suit & 3) << 4) |
                           (c.rank & 15));
}

static struct card load_card(unsigned char b)
{
    struct card c;
    c.rank = (unsigned char)(b & 15);
    c.suit = (unsigned char)((b >> 4) & 3);
    c.up = (unsigned char)((b >> 7) & 1);
    return c;
}

static void put_u16(unsigned char *p, int v)
{
    p[0] = (unsigned char)(v & 255);
    p[1] = (unsigned char)((v >> 8) & 255);
}

static void put_u32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 255);
    p[1] = (unsigned char)((v >> 8) & 255);
    p[2] = (unsigned char)((v >> 16) & 255);
    p[3] = (unsigned char)((v >> 24) & 255);
}

static unsigned int get_u16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int get_u32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned int save_sum(const unsigned char *p, int n)
{
    unsigned int h = 2166136261u;
    for (int i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void save_build(unsigned char *b)
{
    memset(b, 0, SAVE_LEN);
    b[0] = 'W';
    b[1] = 'C';
    b[2] = 'S';
    b[3] = '1';
    put_u16(b + 4, 1);
    put_u16(b + 6, SAVE_LEN);
    b[8] = (unsigned char)g_nstock;
    b[9] = (unsigned char)g_nwaste;
    for (int f = 0; f < 4; f++)
        b[10 + f] = (unsigned char)g_nfound[f];
    for (int p = 0; p < 7; p++)
        b[14 + p] = (unsigned char)g_ntab[p];
    for (int i = 0; i < g_nstock && i < 52; i++)
        b[SAVE_OFF_CARDS + i] = save_card(g_stock[i]);
    for (int i = 0; i < g_nwaste && i < 52; i++)
        b[SAVE_OFF_CARDS + 52 + i] = save_card(g_waste[i]);
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < g_nfound[f] && i < 13; i++)
            b[SAVE_OFF_FOUND + f * 13 + i] = save_card(g_found[f][i]);
    for (int p = 0; p < 7; p++)
        for (int i = 0; i < g_ntab[p] && i < 24; i++)
            b[SAVE_OFF_TAB + p * 24 + i] = save_card(g_tab[p][i]);
    put_u32(b + SAVE_OFF_SCORE, (unsigned int)g_score);
    put_u32(b + SAVE_OFF_MOVES, (unsigned int)g_moves);
    put_u32(b + SAVE_OFF_SUM, save_sum(b, SAVE_OFF_SUM));
}

static int save_take(unsigned char byte, unsigned long long *seen)
{
    unsigned int r = byte & 15, su = (byte >> 4) & 3;
    if (r < 1 || r > 13)
        return 0;
    unsigned long long bit = 1ULL << (su * 13 + r - 1);
    if (*seen & bit)
        return 0;
    *seen |= bit;
    return 1;
}

static int save_valid(const unsigned char *b)
{
    if (b[0] != 'W' || b[1] != 'C' || b[2] != 'S' || b[3] != '1')
        return 0;
    if (get_u16(b + 4) != 1 || get_u16(b + 6) != SAVE_LEN)
        return 0;
    if (get_u32(b + SAVE_OFF_SUM) != save_sum(b, SAVE_OFF_SUM))
        return 0;
    int ns = b[8], nw = b[9];
    if (ns > 52 || nw > 52)
        return 0;
    int total = ns + nw;
    for (int f = 0; f < 4; f++) {
        if (b[10 + f] > 13)
            return 0;
        total += b[10 + f];
    }
    for (int p = 0; p < 7; p++) {
        if (b[14 + p] > 24)
            return 0;
        total += b[14 + p];
    }
    if (total != 52)
        return 0;
    unsigned long long seen = 0;
    for (int i = 0; i < ns; i++)
        if (!save_take(b[SAVE_OFF_CARDS + i], &seen))
            return 0;
    for (int i = 0; i < nw; i++)
        if (!save_take(b[SAVE_OFF_CARDS + 52 + i], &seen))
            return 0;
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < b[10 + f]; i++)
            if (!save_take(b[SAVE_OFF_FOUND + f * 13 + i], &seen))
                return 0;
    for (int p = 0; p < 7; p++)
        for (int i = 0; i < b[14 + p]; i++)
            if (!save_take(b[SAVE_OFF_TAB + p * 24 + i], &seen))
                return 0;
    return seen == 0xFFFFFFFFFFFFFULL;
}

static int load_game(void)
{
    unsigned char b[SAVE_LEN + 1];
    for (int c = 0; c < NSAVE; c++) {
        HANDLE h = CreateFileA(SAVE_CAND[c], GENERIC_READ, FILE_SHARE_READ, 0,
                               OPEN_EXISTING, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        DWORD r = 0;
        int got = ReadFile(h, b, SAVE_LEN + 1, &r, 0) ? 1 : 0;
        CloseHandle(h);
        if (!got || r != SAVE_LEN || !save_valid(b))
            continue;
        g_nstock = b[8];
        g_nwaste = b[9];
        for (int f = 0; f < 4; f++)
            g_nfound[f] = b[10 + f];
        for (int p = 0; p < 7; p++)
            g_ntab[p] = b[14 + p];
        for (int i = 0; i < g_nstock; i++)
            g_stock[i] = load_card(b[SAVE_OFF_CARDS + i]);
        for (int i = 0; i < g_nwaste; i++)
            g_waste[i] = load_card(b[SAVE_OFF_CARDS + 52 + i]);
        for (int f = 0; f < 4; f++)
            for (int i = 0; i < g_nfound[f]; i++)
                g_found[f][i] = load_card(b[SAVE_OFF_FOUND + f * 13 + i]);
        for (int p = 0; p < 7; p++)
            for (int i = 0; i < g_ntab[p]; i++)
                g_tab[p][i] = load_card(b[SAVE_OFF_TAB + p * 24 + i]);
        g_score = (int)get_u32(b + SAVE_OFF_SCORE);
        g_moves = (int)get_u32(b + SAVE_OFF_MOVES);
        g_sel_kind = 0;
        g_cursor = 0;
        g_undo_n = 0;
        g_save_idx = c;
        g_save_logged = c;
        say("pe-sol: save file ");
        say(SAVE_CAND[c]);
        say("\r\n");
        say("pe-sol: resume score=");
        say_dec(g_score);
        say(" moves=");
        say_dec(g_moves);
        say(" stock=");
        say_dec(g_nstock);
        say(" waste=");
        say_dec(g_nwaste);
        say("\r\n");
        return 1;
    }
    return 0;
}

static void save_game(void)
{
    unsigned char b[SAVE_LEN];
    if (g_test_lot12) {
        say("pe-sol: test mode, save skipped\r\n");
        return;
    }
    save_build(b);
    for (int pass = 0; pass < 2; pass++) {
        for (int c = 0; c < NSAVE; c++) {
            if (pass == 0 && c != g_save_idx)
                continue;
            if (pass == 1 && c == g_save_idx)
                continue;
            HANDLE h = CreateFileA(SAVE_CAND[c], GENERIC_WRITE, 0, 0,
                                   CREATE_ALWAYS, 0, 0);
            if (h == INVALID_HANDLE_VALUE)
                continue;
            DWORD w = 0;
            int ok = WriteFile(h, b, (DWORD)SAVE_LEN, &w, 0) &&
                     w == (DWORD)SAVE_LEN;
            CloseHandle(h);
            if (!ok)
                continue;
            g_save_idx = c;
            if (g_save_logged != c) {
                g_save_logged = c;
                say("pe-sol: save file ");
                say(SAVE_CAND[c]);
                say("\r\n");
            }
            say("pe-sol: save score=");
            say_dec(g_score);
            say(" moves=");
            say_dec(g_moves);
            say(" stock=");
            say_dec(g_nstock);
            say(" waste=");
            say_dec(g_nwaste);
            say("\r\n");
            return;
        }
    }
    say("pe-sol: save fail\r\n");
}

/* --- undo stack (v0.1.778) ----------------------------------------------
 * Before each state-changing move (draw, recycle, move to foundation or
 * tableau) the 360-byte WCS1 image of the position is pushed here. U pops
 * the last snapshot and restores it exactly: cards, face-up flags, score and
 * moves go back to their values before the move. The stack lives in RAM only
 * (cleared by a new deal and by a resume from disk). */
static void snap_push(void)
{
    if (g_undo_n >= UNDO_MAX) {
        for (int i = 0; i + 1 < UNDO_MAX; i++)
            memcpy(g_undo[i], g_undo[i + 1], SAVE_LEN);
        g_undo_n = UNDO_MAX - 1;
    }
    save_build(g_undo[g_undo_n]);
    g_undo_n++;
}

static void snap_restore(const unsigned char *b)
{
    g_nstock = b[8];
    g_nwaste = b[9];
    for (int f = 0; f < 4; f++)
        g_nfound[f] = b[10 + f];
    for (int p = 0; p < 7; p++)
        g_ntab[p] = b[14 + p];
    for (int i = 0; i < g_nstock; i++)
        g_stock[i] = load_card(b[SAVE_OFF_CARDS + i]);
    for (int i = 0; i < g_nwaste; i++)
        g_waste[i] = load_card(b[SAVE_OFF_CARDS + 52 + i]);
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < g_nfound[f]; i++)
            g_found[f][i] = load_card(b[SAVE_OFF_FOUND + f * 13 + i]);
    for (int p = 0; p < 7; p++)
        for (int i = 0; i < g_ntab[p]; i++)
            g_tab[p][i] = load_card(b[SAVE_OFF_TAB + p * 24 + i]);
    g_score = (int)get_u32(b + SAVE_OFF_SCORE);
    g_moves = (int)get_u32(b + SAVE_OFF_MOVES);
    g_sel_kind = 0;
    g_sel_count = 0;
    g_sel_index = 0;
    g_sel_pile = 0;
}

static void do_undo(void)
{
    if (g_undo_n <= 0) {
        say("pe-sol: undo none\r\n");
        return;
    }
    g_undo_n--;
    snap_restore(g_undo[g_undo_n]);
    save_game();
    say("pe-sol: undo score=");
    say_dec(g_score);
    say(" moves=");
    say_dec(g_moves);
    say(" stock=");
    say_dec(g_nstock);
    say(" waste=");
    say_dec(g_nwaste);
    say("\r\n");
}

/* --- deal (fixed-seed LCG, seed 12345) ---------------------------------- */
static void deal_game(void)
{
    struct card deck[52];
    unsigned rng = 12345u;
    int n = 0;
    for (int s = 0; s < 4; s++)
        for (int r = 1; r <= 13; r++) {
            deck[n].rank = (unsigned char)r;
            deck[n].suit = (unsigned char)s;
            deck[n].up = 0;
            n++;
        }
    for (int i = 51; i > 0; i--) {
        rng = rng * 1103515245u + 12345u;
        int j = (int)((rng >> 16) & 0x7FFF) % (i + 1);
        struct card t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
    g_nstock = 0;
    g_nwaste = 0;
    for (int f = 0; f < 4; f++)
        g_nfound[f] = 0;
    g_score = 0;
    g_moves = 0;
    g_sel_kind = 0;
    g_cursor = 0;
    g_undo_n = 0;
    g_won = 0;
    g_banner_painted = 0;
    g_best_banner = 0;
    g_best_banner_painted = 0;
    g_last_click_ms = 0;
    g_last_click_slot = -1;
    int d = 0;
    for (int p = 0; p < 7; p++) {
        g_ntab[p] = 0;
        for (int k = 0; k <= p; k++) {
            struct card c = deck[d++];
            c.up = (unsigned char)(k == p);
            g_tab[p][g_ntab[p]++] = c;
        }
    }
    while (d < 52) {
        struct card c = deck[d++];
        c.up = 0;
        g_stock[g_nstock++] = c;
    }
    say("pe-sol: deal seed=12345 stock=");
    say_dec(g_nstock);
    say(" waste=0 foundations=0\r\n");
    save_game();
}

/* --- pile geometry ------------------------------------------------------- */
static void pile_offsets(int p, int *dn, int *up)
{
    int nd = 0, nu = 0;
    for (int k = 0; k < g_ntab[p]; k++) {
        if (g_tab[p][k].up)
            nu++;
        else
            nd++;
    }
    int slots = nd * 5 + (nu > 0 ? (nu - 1) * 14 : 0);
    *dn = 5;
    *up = 14;
    if (slots > 136) {                 /* BOTTOM_Y - TAB_Y - CARD_H */
        *dn = 5 * 136 / slots;
        if (*dn < 2)
            *dn = 2;
        *up = 14 * 136 / slots;
        if (*up < 5)
            *up = 5;
    }
}

static int card_y(int p, int k)
{
    int dn = 5, up = 14;
    pile_offsets(p, &dn, &up);
    int y = TAB_Y;
    for (int j = 0; j < k; j++)
        y += g_tab[p][j].up ? up : dn;
    return y;
}

/* --- drawing ------------------------------------------------------------- */
static void px(int x, int y, unsigned long rgb)
{
    if (x < 0 || x >= FB_W || y < 0 || y >= FB_H)
        return;
    g_fb[y * FB_W + x] = rgb;
}

static void fill_rect(int x, int y, int w, int h, unsigned long rgb)
{
    for (int yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= FB_H)
            continue;
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= FB_W)
                continue;
            g_fb[yy * FB_W + xx] = rgb;
        }
    }
}

static void frame_rect(int x, int y, int w, int h, unsigned long rgb)
{
    for (int xx = x; xx < x + w; xx++) {
        px(xx, y, rgb);
        px(xx, y + h - 1, rgb);
    }
    for (int yy = y; yy < y + h; yy++) {
        px(x, yy, rgb);
        px(x + w - 1, yy, rgb);
    }
}

struct glyph {
    char ch;
    unsigned char row[7];   /* 5 bits per row, bit 4 = leftmost */
};

static const struct glyph g_glyphs[] = {
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } },
    { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
    { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
};

static void draw_glyph(char ch, int x, int y, int scale, unsigned long rgb)
{
    for (unsigned i = 0; i < sizeof g_glyphs / sizeof g_glyphs[0]; i++) {
        if (g_glyphs[i].ch != ch)
            continue;
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (g_glyphs[i].row[r] & (1u << (4 - c)))
                    fill_rect(x + c * scale, y + r * scale, scale, scale, rgb);
        return;
    }
}

static void draw_card(int x, int y, struct card c)
{
    if (!c.up) {
        fill_rect(x, y, CARD_W, CARD_H, C_BACK);
        frame_rect(x, y, CARD_W, CARD_H, 0xF0F0F0ul);
        for (int yy = 4; yy < CARD_H - 4; yy += 4)
            for (int xx = 4; xx < CARD_W - 4; xx++)
                if (((xx + yy) & 3) == 0)
                    px(x + xx, y + yy, C_BACK2);
        return;
    }
    fill_rect(x, y, CARD_W, CARD_H, C_FACE);
    frame_rect(x, y, CARD_W, CARD_H, C_EDGE);
    unsigned long ink = is_red(c) ? C_RED : C_BLACK;
    draw_glyph(rank_char(c.rank), x + 4, y + 3, 2, ink);
    draw_glyph(suit_char(c.suit), x + 4, y + 22, 2, ink);
}

static void highlight(int x, int y, int w, int h, unsigned long rgb)
{
    frame_rect(x - 2, y - 2, w + 4, h + 4, rgb);
    frame_rect(x - 1, y - 1, w + 2, h + 2, rgb);
}

/* A small arrow at the virtual pointer: black shadow then white shape. */
static const unsigned char g_ptr_rows[11] = {
    0x40, 0x60, 0x70, 0x78, 0x7C, 0x7E, 0x7F, 0x78, 0x6C, 0x4C, 0x06
};

static void draw_pointer(int x, int y)
{
    for (int pass = 0; pass < 2; pass++) {
        unsigned long rgb = pass == 0 ? 0x00000000ul : 0xFFFFFFul;
        for (int r = 0; r < 11; r++)
            for (int b = 0; b < 7; b++)
                if (g_ptr_rows[r] & (1u << (6 - b))) {
                    if (pass == 0)
                        fill_rect(x + b - 1, y + r - 1, 3, 3, rgb);
                    else
                        px(x + b, y + r, rgb);
                }
    }
}

static void render_frame(void)
{
    fill_rect(0, 0, FB_W, FB_H, C_FELT);
    /* top row: stock, waste, 4 foundations */
    frame_rect(COL_X(0), TOP_Y, CARD_W, CARD_H, C_SLOT);
    frame_rect(COL_X(1), TOP_Y, CARD_W, CARD_H, C_SLOT);
    for (int f = 0; f < 4; f++) {
        int x = COL_X(3 + f);
        frame_rect(x, TOP_Y, CARD_W, CARD_H, C_SLOT);
        if (g_nfound[f] == 0)
            draw_glyph(suit_char(f), x + 20, TOP_Y + 25, 2, C_SLOT);
        else
            draw_card(x, TOP_Y, g_found[f][g_nfound[f] - 1]);
    }
    if (g_nstock > 0) {
        struct card b = g_stock[g_nstock - 1];
        b.up = 0;
        draw_card(COL_X(0), TOP_Y, b);
    }
    if (g_nwaste > 0)
        draw_card(COL_X(1), TOP_Y, g_waste[g_nwaste - 1]);
    /* tableau */
    for (int p = 0; p < 7; p++) {
        int x = COL_X(p);
        if (g_ntab[p] == 0) {
            frame_rect(x, TAB_Y, CARD_W, CARD_H, C_SLOT);
            continue;
        }
        for (int k = 0; k < g_ntab[p]; k++)
            draw_card(x, card_y(p, k), g_tab[p][k]);
    }
    /* selection */
    if (g_sel_kind == 1)
        highlight(COL_X(1), TOP_Y, CARD_W, CARD_H, C_SEL);
    if (g_sel_kind == 2 && g_sel_pile >= 0 && g_sel_pile < 7) {
        int y0 = card_y(g_sel_pile, g_sel_index);
        int y1 = card_y(g_sel_pile, g_ntab[g_sel_pile] - 1) + CARD_H;
        highlight(COL_X(g_sel_pile), y0, CARD_W, y1 - y0, C_SEL);
    }
    /* keyboard cursor */
    int cx, cy;
    if (g_cursor == 0) {
        cx = COL_X(0);
        cy = TOP_Y;
    } else if (g_cursor == 1) {
        cx = COL_X(1);
        cy = TOP_Y;
    } else if (g_cursor <= 5) {
        cx = COL_X(3 + g_cursor - 2);
        cy = TOP_Y;
    } else {
        int p = g_cursor - 6;
        cx = COL_X(p);
        cy = g_ntab[p] ? card_y(p, g_ntab[p] - 1) : TAB_Y;
    }
    frame_rect(cx - 2, cy - 2, CARD_W + 4, CARD_H + 4, C_CURS);
    frame_rect(cx - 1, cy - 1, CARD_W + 2, CARD_H + 2, C_CURS);
    /* Victory banner behind the GDI "YOU WIN!" text (see draw_victory_text). */
    if (g_won) {
        fill_rect(100, 168, 312, 72, 0x102030ul);
        frame_rect(99, 167, 314, 74, C_SEL);
        frame_rect(100, 168, 312, 72, C_SEL);
    }
    /* NEW BEST banner behind the GDI best-score text (see draw_best_text). */
    if (g_best_banner) {
        fill_rect(150, 250, 212, 30, 0x102030ul);
        frame_rect(149, 249, 214, 32, C_SEL);
        frame_rect(150, 250, 212, 30, C_SEL);
    }
    /* HUD updated in the same pass */
    {
        char *h = g_hud;
        h = put_s(h, "SCORE ");
        h = put_d(h, g_score);
        h = put_s(h, "  MOVES ");
        h = put_d(h, g_moves);
        h = put_s(h, "  BEST ");
        h = put_d(h, best_score());
        if (g_won)
            h = put_s(h, "  YOU WIN");
        g_hud_len = (int)(h - g_hud);
    }
    if (g_dragging && g_sel_kind) {
        struct card dc;
        if (g_sel_kind == 1)
            dc = g_waste[g_nwaste - 1];
        else if (g_sel_pile >= 0 && g_sel_pile < 7 && g_sel_index >= 0 &&
                 g_sel_index < g_ntab[g_sel_pile])
            dc = g_tab[g_sel_pile][g_sel_index];
        else
            dc = g_waste[0];
        draw_card(g_vx - CARD_W / 2, g_vy - 12, dc);
    }
    draw_pointer(g_vx, g_vy);
}

/* --- rules --------------------------------------------------------------- */
static struct card sel_first(void)
{
    if (g_sel_kind == 1)
        return g_waste[g_nwaste - 1];
    return g_tab[g_sel_pile][g_sel_index];
}

static int found_can(int f, struct card c)
{
    return c.suit == f && c.rank == g_nfound[f] + 1;
}

static int tab_can(int p, struct card c)
{
    if (g_ntab[p] == 0)
        return c.rank == 13;
    struct card top = g_tab[p][g_ntab[p] - 1];
    if (!top.up)
        return 0;
    return is_red(c) != is_red(top) && c.rank + 1 == top.rank;
}

static int valid_run(int p, int k)
{
    for (int i = k; i < g_ntab[p]; i++) {
        if (!g_tab[p][i].up)
            return 0;
        if (i > k) {
            struct card a = g_tab[p][i - 1], b = g_tab[p][i];
            if (is_red(a) == is_red(b) || b.rank + 1 != a.rank)
                return 0;
        }
    }
    return 1;
}

static int total_found(void)
{
    int t = 0;
    for (int f = 0; f < 4; f++)
        t += g_nfound[f];
    return t;
}

/* Returns 1 when the game is won: the four foundations hold all 52 cards.
 * The board stays on screen with the YOU WIN message, the best score is
 * recorded, and N deals a fresh game. */
static int check_win(void)
{
    if (total_found() == 52) {
        g_won = 1;
        g_sel_kind = 0;
        say("pe-sol: win moves=");
        say_dec(g_moves);
        say(" score=");
        say_dec(g_score);
        say("\r\n");
        best_update();
        say("pe-sol: win message YOU WIN\r\n");
        return 1;
    }
    return 0;
}

static void say_pile(int kind, int idx)
{
    if (kind == 1) {
        say("waste");
    } else if (kind == 2) {
        say("foundation");
        say_dec(idx + 1);
    } else {
        say("tableau");
        say_dec(idx + 1);
    }
}

static void log_move(int fk, int fi, int tk, int ti)
{
    say("pe-sol: move ");
    say_pile(fk, fi);
    say(" -> ");
    say_pile(tk, ti);
    say(" score=");
    say_dec(g_score);
    say(" moves=");
    say_dec(g_moves);
    say("\r\n");
}

static void flip_exposed(int p)
{
    if (g_ntab[p] > 0 && !g_tab[p][g_ntab[p] - 1].up) {
        g_tab[p][g_ntab[p] - 1].up = 1;
        g_score += 5;
        say("pe-sol: flip tableau");
        say_dec(p + 1);
        say("\r\n");
    }
}

static void clear_sel(void)
{
    if (g_sel_kind) {
        g_sel_kind = 0;
        say("pe-sol: select none\r\n");
    }
}

static void do_move_found(int f)
{
    struct card c = sel_first();
    int fk, fi;
    snap_push();
    if (g_sel_kind == 1) {
        fk = 1;
        fi = 0;
        g_nwaste--;
    } else {
        fk = 3;
        fi = g_sel_pile;
        g_ntab[fi]--;
    }
    g_found[f][g_nfound[f]++] = c;
    g_score += 10;
    g_moves++;
    g_sel_kind = 0;
    if (fk == 3)
        flip_exposed(fi);
    log_move(fk, fi, 2, f);
    if (check_win())
        return;
    save_game();
}

static void do_move_tab(int to)
{
    int count = g_sel_count;
    int fk, fi;
    snap_push();
    if (g_sel_kind == 1) {
        fk = 1;
        fi = 0;
        struct card c = g_waste[--g_nwaste];
        g_tab[to][g_ntab[to]++] = c;
        g_score += 5;
    } else {
        fk = 3;
        fi = g_sel_pile;
        for (int i = 0; i < count; i++)
            g_tab[to][g_ntab[to]++] = g_tab[fi][g_sel_index + i];
        g_ntab[fi] -= count;
        g_score += 5 * count;
    }
    g_moves++;
    g_sel_kind = 0;
    if (fk == 3)
        flip_exposed(fi);
    log_move(fk, fi, 3, to);
    if (check_win())
        return;
    save_game();
}

static void do_draw(void)
{
    if (g_nstock == 0 && g_nwaste == 0)
        return;
    snap_push();
    if (g_nstock == 0) {
        if (g_nwaste == 0)
            return;
        for (int i = 0; i < g_nwaste; i++) {
            struct card c = g_waste[g_nwaste - 1 - i];
            c.up = 0;
            g_stock[g_nstock++] = c;
        }
        g_nwaste = 0;
        say("pe-sol: recycle stock=");
        say_dec(g_nstock);
        say("\r\n");
    }
    struct card c = g_stock[--g_nstock];
    c.up = 1;
    g_waste[g_nwaste++] = c;
    if (g_score > 0)
        g_score--;
    say("pe-sol: draw waste=");
    say_dec(g_nwaste);
    say(" stock=");
    say_dec(g_nstock);
    say(" score=");
    say_dec(g_score);
    say("\r\n");
    save_game();
}

/* Slots: 0 stock, 1 waste, 2..5 foundation 1..4, 6..12 tableau 1..7.
 * card_idx is the clicked tableau card, or -1 for the top card. */
static void activate_slot(int slot, int card_idx)
{
    if (slot < 0 || slot > 12) {
        clear_sel();
        return;
    }
    if (g_sel_kind) {
        if ((g_sel_kind == 1 && slot == 1) ||
            (g_sel_kind == 2 && slot >= 6 && slot - 6 == g_sel_pile)) {
            clear_sel();
            return;
        }
        if (slot >= 2 && slot <= 5) {
            int f = slot - 2;
            if (g_sel_count == 1 && found_can(f, sel_first()))
                do_move_found(f);
            else
                clear_sel();
            return;
        }
        if (slot >= 6) {
            int p = slot - 6;
            if (tab_can(p, sel_first()))
                do_move_tab(p);
            else
                clear_sel();
            return;
        }
        clear_sel();
        return;
    }
    if (slot == 0) {
        do_draw();
        return;
    }
    if (slot == 1) {
        if (g_nwaste > 0) {
            g_sel_kind = 1;
            g_sel_count = 1;
            say("pe-sol: select waste\r\n");
        }
        return;
    }
    if (slot >= 6) {
        int p = slot - 6;
        int k = card_idx >= 0 ? card_idx : g_ntab[p] - 1;
        if (k < 0 || k >= g_ntab[p])
            return;
        if (!g_tab[p][k].up || !valid_run(p, k))
            return;
        g_sel_kind = 2;
        g_sel_pile = p;
        g_sel_index = k;
        g_sel_count = g_ntab[p] - k;
        say("pe-sol: select tableau");
        say_dec(p + 1);
        say("\r\n");
    }
}

/* Lot 11 drag and drop: pressing on a movable stack selects it without
 * logging a click; the card then follows the pointer until it is dropped. */
static int hit_test(int x, int y, int *card_idx);
static void drag_begin(int x, int y)
{
    if (g_sel_kind)
        clear_sel();
    int card_idx = -1;
    int slot = hit_test(x, y, &card_idx);
    if (slot == 1) {
        if (g_nwaste > 0) {
            g_sel_kind = 1;
            g_sel_count = 1;
        }
    } else if (slot >= 6) {
        int p = slot - 6;
        int k = card_idx >= 0 ? card_idx : g_ntab[p] - 1;
        if (k >= 0 && k < g_ntab[p] && g_tab[p][k].up && valid_run(p, k)) {
            g_sel_kind = 2;
            g_sel_pile = p;
            g_sel_index = k;
            g_sel_count = g_ntab[p] - k;
        }
    }
    if (!g_sel_kind)
        return;
    g_dragging = 1;
    say("pe-sol: drag begin slot=");
    say_dec(slot);
    say("\r\n");
}

/* Hit test: returns slot 0..12 or -1; *card_idx is the tableau card. */
static int hit_test(int x, int y, int *card_idx)
{
    *card_idx = -1;
    if (y >= TOP_Y && y < TOP_Y + CARD_H) {
        if (x >= COL_X(0) && x < COL_X(0) + CARD_W)
            return 0;
        if (x >= COL_X(1) && x < COL_X(1) + CARD_W)
            return 1;
        for (int f = 0; f < 4; f++)
            if (x >= COL_X(3 + f) && x < COL_X(3 + f) + CARD_W)
                return 2 + f;
        return -1;
    }
    if (y >= TAB_Y && y < BOTTOM_Y) {
        for (int p = 0; p < 7; p++) {
            int cx = COL_X(p);
            if (x < cx || x >= cx + CARD_W)
                continue;
            if (g_ntab[p] == 0)
                return y < TAB_Y + CARD_H ? 6 + p : -1;
            for (int k = 0; k < g_ntab[p]; k++) {
                int y0 = card_y(p, k);
                int y1 = (k + 1 < g_ntab[p]) ? card_y(p, k + 1) : y0 + CARD_H;
                if (y >= y0 && y < y1) {
                    *card_idx = k;
                    return 6 + p;
                }
            }
            return -1;
        }
    }
    return -1;
}

static void handle_click(int x, int y)
{
    say("pe-sol: click x=");
    say_dec(x);
    say(" y=");
    say_dec(y);
    say("\r\n");
    int card_idx = -1;
    int slot = hit_test(x, y, &card_idx);
    DWORD now = GetTickCount();
    /* Double click: a second click on the same card within 450 ms sends the
     * top card to its foundation when the foundation accepts it.  Otherwise
     * the card stays in place (normal click handling below). */
    if (!g_won && slot >= 0 && slot == g_last_click_slot &&
        card_idx == g_last_click_idx &&
        (DWORD)(now - g_last_click_ms) <= 450) {
        int ok = 0;
        if (slot == 1 && g_nwaste > 0) {
            struct card c = g_waste[g_nwaste - 1];
            int f = c.suit;
            if (found_can(f, c)) {
                g_sel_kind = 1;
                g_sel_count = 1;
                say("pe-sol: double click waste -> foundation");
                say_dec(f + 1);
                say("\r\n");
                do_move_found(f);
                ok = 1;
            } else {
                say("pe-sol: double click no foundation\r\n");
            }
        } else if (slot >= 6) {
            int p = slot - 6;
            int top = g_ntab[p] - 1;
            if (g_ntab[p] > 0 && card_idx == top) {
                struct card c = g_tab[p][top];
                int f = c.suit;
                if (c.up && found_can(f, c)) {
                    g_sel_kind = 2;
                    g_sel_pile = p;
                    g_sel_index = top;
                    g_sel_count = 1;
                    say("pe-sol: double click tableau");
                    say_dec(p + 1);
                    say(" -> foundation");
                    say_dec(f + 1);
                    say("\r\n");
                    do_move_found(f);
                    ok = 1;
                } else if (c.up) {
                    say("pe-sol: double click no foundation\r\n");
                }
            }
        }
        g_last_click_ms = 0;
        g_last_click_slot = -1;
        g_last_click_idx = -1;
        if (ok)
            return;
    }
    g_last_click_ms = now;
    g_last_click_slot = slot;
    g_last_click_idx = card_idx;
    activate_slot(slot, card_idx);
}

/* --- DirectInput8 (same minimal COM surface as tests/pe/hello_input.c) -- */
typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } MYGUID;

static const MYGUID GUID_SysKeyboard = {
    0x6F1D2B61u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID GUID_SysMouse = {
    0x6F1D2B60u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID IID_IDirectInput8A = {
    0xBF798030u, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 }
};

extern long DirectInput8Create(void *hinst, unsigned long version, const void *riid,
                               void **out, void *outer);

#define VT(d, i) (((void **)(((void **)(d))[0]))[i])

static long dinput_create_device(void *di, const void *guid, void **dev, void *outer)
{
    typedef long (*fn_t)(void *, const void *, void **, void *);
    return ((fn_t)VT(di, 3))(di, guid, dev, outer);
}

static long dev_release(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 2))(dev);
}

static long dev_set_format(void *dev, const void *fmt)
{
    typedef long (*fn_t)(void *, const void *);
    return ((fn_t)VT(dev, 11))(dev, fmt);
}

static long dev_set_coop(void *dev, void *hwnd, unsigned long flags)
{
    typedef long (*fn_t)(void *, void *, unsigned long);
    return ((fn_t)VT(dev, 13))(dev, hwnd, flags);
}

static long dev_acquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 7))(dev);
}

static long dev_unacquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 8))(dev);
}

static long dev_poll(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 25))(dev);
}

static long dev_state(void *dev, unsigned long cb, void *data)
{
    typedef long (*fn_t)(void *, unsigned long, void *);
    return ((fn_t)VT(dev, 9))(dev, cb, data);
}

static void *g_kb, *g_mouse;

struct mouse_state { long x, y, z; unsigned char btn[4]; };

/* --- input --------------------------------------------------------------- */
static struct { const char *name; int dik; int down; } g_keys[] = {
    { "LEFT", 0xCB, 0 }, { "RIGHT", 0xCD, 0 }, { "ENTER", 0x1C, 0 },
    { "SPACE", 0x39, 0 }, { "D", 0x20, 0 }, { "N", 0x31, 0 },
    { "F12", 0x58, 0 }, { "U", 0x16, 0 },
};
#define NKEYS ((int)(sizeof g_keys / sizeof g_keys[0]))

static void key_fire(int k)
{
    switch (k) {
    case 0: g_cursor = (g_cursor + 12) % 13; break;      /* LEFT */
    case 1: g_cursor = (g_cursor + 1) % 13; break;       /* RIGHT */
    case 2:                                              /* ENTER */
    case 3: activate_slot(g_cursor, -1); break;          /* SPACE */
    case 4:                                              /* D */
        clear_sel();
        do_draw();
        break;
    case 5: deal_game(); break;                          /* N */
    case 6: g_quit = 1; break;                           /* F12 */
    case 7: do_undo(); break;                            /* U */
    }
}

static void fail_line(const char *what)
{
    g_ok = 0;
    say("pe-sol: FAIL ");
    say(what);
    say("\r\n");
}

static void poll_input(void)
{
    unsigned char ks[256];
    struct mouse_state ms;
    memset(ks, 0, sizeof ks);
    memset(&ms, 0, sizeof ms);
    if (g_kb) {
        dev_poll(g_kb);
        dev_state(g_kb, sizeof ks, ks);
        for (int i = 0; i < NKEYS; i++) {
            int now = (ks[g_keys[i].dik] & 0x80) ? 1 : 0;
            if (!g_synced) {
                g_keys[i].down = now;
                continue;
            }
            if (now == g_keys[i].down)
                continue;
            g_keys[i].down = now;
            say("pe-sol: key ");
            say(g_keys[i].name);
            say(now ? " down\r\n" : " up\r\n");
            if (now)
                key_fire(i);
        }
    }
    if (g_mouse) {
        dev_poll(g_mouse);
        dev_state(g_mouse, sizeof ms, &ms);
        int down = (ms.btn[0] & 0x80) ? 1 : 0;
        if (!g_synced) {
            g_mouse_down = down;
        } else {
            if (ms.x != 0 || ms.y != 0) {
                g_vx += (int)ms.x;
                g_vy += (int)ms.y;
                if (g_vx < 0) g_vx = 0;
                if (g_vx > FB_W - 1) g_vx = FB_W - 1;
                if (g_vy < 0) g_vy = 0;
                if (g_vy > FB_H - 1) g_vy = FB_H - 1;
                say("pe-sol: mouse dx=");
                say_dec(ms.x);
                say(" dy=");
                say_dec(ms.y);
                say(" vx=");
                say_dec(g_vx);
                say(" vy=");
                say_dec(g_vy);
                say("\r\n");
            }
            if (g_drag_pending && !g_dragging &&
                (g_vx - g_drag_x0 >= 5 || g_drag_x0 - g_vx >= 5 ||
                 g_vy - g_drag_y0 >= 5 || g_drag_y0 - g_vy >= 5))
                drag_begin(g_drag_x0, g_drag_y0);
            if (down && !g_mouse_down) {
                g_drag_pending = 1;
                g_dragging = 0;
                g_drag_x0 = g_vx;
                g_drag_y0 = g_vy;
            } else if (!down && g_mouse_down) {
                g_drag_pending = 0;
                if (g_dragging) {
                    int card_idx = -1;
                    int slot = hit_test(g_vx, g_vy, &card_idx);
                    say("pe-sol: drop slot=");
                    say_dec(slot);
                    say(" x=");
                    say_dec(g_vx);
                    say(" y=");
                    say_dec(g_vy);
                    say("\r\n");
                    if (slot >= 0 && g_sel_kind)
                        activate_slot(slot, card_idx);
                    clear_sel();
                    g_dragging = 0;
                } else {
                    handle_click(g_drag_x0, g_drag_y0);
                }
            }
            g_mouse_down = down;
        }
    }
    g_synced = 1;
}

/* --- window ------------------------------------------------------------- */
/* Draw the clear victory message over the board with a large GDI font. */
static void draw_victory_text(HDC dc)
{
    if (!g_won)
        return;
    HFONT f = CreateFontA(-32, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 0, 0, "Segoe UI");
    HFONT old = 0;
    if (f)
        old = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, 1 /* TRANSPARENT */);
    SetTextColor(dc, RGB(255, 224, 32));
    RECT r;
    r.left = 100; r.top = 168; r.right = 412; r.bottom = 240;
    DrawTextA(dc, "YOU WIN!", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (f) {
        SelectObject(dc, old);
        DeleteObject(f);
    }
    if (!g_banner_painted) {
        g_banner_painted = 1;
        say("pe-sol: victory banner drawn\r\n");
    }
}

/* Draw the NEW BEST score message when the record is beaten. */
static void draw_best_text(HDC dc)
{
    if (!g_best_banner)
        return;
    char msg[40];
    char *p = put_s(msg, "NEW BEST ");
    p = put_d(p, g_best);
    *p = 0;
    HFONT f = CreateFontA(-20, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 0, 0, "Segoe UI");
    HFONT old = 0;
    if (f)
        old = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, 1 /* TRANSPARENT */);
    SetTextColor(dc, RGB(255, 224, 32));
    RECT r;
    r.left = 150; r.top = 250; r.right = 362; r.bottom = 280;
    DrawTextA(dc, msg, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (f) {
        SelectObject(dc, old);
        DeleteObject(f);
    }
    if (!g_best_banner_painted) {
        g_best_banner_painted = 1;
        say("pe-sol: highscore banner drawn score=");
        say_dec(g_best);
        say("\r\n");
    }
}

static void present(void)
{
    /* EndPaint pushes the raster (DIB + GDI text) to the window surface. */
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g_hwnd, &ps);
    if (dc == 0)
        return;
    StretchDIBits(dc, 0, 0, WIN_W, WIN_H, 0, 0, FB_W, FB_H, g_fb, &g_bmi,
                  DIB_RGB_COLORS, SRCCOPY);
    if (g_hud_len > 0)
        TextOutA(dc, 8, 5, g_hud, g_hud_len);
    draw_victory_text(dc);
    draw_best_text(dc);
    EndPaint(g_hwnd, &ps);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (dc != 0) {
            StretchDIBits(dc, 0, 0, WIN_W, WIN_H, 0, 0, FB_W, FB_H, g_fb,
                          &g_bmi, DIB_RGB_COLORS, SRCCOPY);
            if (g_hud_len > 0)
                TextOutA(dc, 8, 5, g_hud, g_hud_len);
            draw_victory_text(dc);
            draw_best_text(dc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        g_quit = 1;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void cleanup(void)
{
    if (g_mouse) { dev_unacquire(g_mouse); dev_release(g_mouse); g_mouse = 0; }
    if (g_kb) { dev_unacquire(g_kb); dev_release(g_kb); g_kb = 0; }
}

/* --- main --------------------------------------------------------------- */
static int has_arg(const char *flag)
{
    const char *cl = GetCommandLineA();
    if (!cl)
        return 0;
    for (const char *p = cl; *p; p++) {
        const char *a = p, *b = flag;
        while (*a && *b && *a == *b) { a++; b++; }
        if (*b == '\0')
            return 1;
    }
    return 0;
}

/* Lot 12 self-test (--test-lot12): three complete foundations, the fourth
 * has rank 1..12 and the king of clubs waits in the waste. Two clicks within
 * 450 ms on the waste must send the king to foundation 4 and win the game. */
static void run_lot12_tests(void)
{
    say("pe-sol: test-lot12\r\n");
    g_nstock = 0;
    g_nwaste = 0;
    for (int f = 0; f < 4; f++)
        g_nfound[f] = 0;
    for (int p = 0; p < 7; p++)
        g_ntab[p] = 0;
    for (int f = 0; f < 3; f++)
        for (int r = 1; r <= 13; r++) {
            struct card c;
            c.rank = (unsigned char)r;
            c.suit = (unsigned char)f;
            c.up = 1;
            g_found[f][g_nfound[f]++] = c;
        }
    for (int r = 1; r <= 12; r++) {
        struct card c;
        c.rank = (unsigned char)r;
        c.suit = 3;
        c.up = 1;
        g_found[3][g_nfound[3]++] = c;
    }
    struct card k;
    k.rank = 13;
    k.suit = 3;
    k.up = 1;
    g_score = 0;
    g_moves = 0;
    g_sel_kind = 0;
    g_won = 0;
    g_undo_n = 0;
    g_best_banner = 0;
    g_best_banner_painted = 0;
    g_last_click_ms = 0;
    g_last_click_slot = -1;
    g_last_click_idx = -1;
    int x = COL_X(1) + CARD_W / 2;
    int y = TOP_Y + CARD_H / 2;
    say("pe-sol: lot12 board foundations=3 full, 12 clubs, king of clubs in waste\r\n");
    /* Case 1: double click on a card that no foundation accepts: the card
     * stays in the waste, score and moves do not change. */
    struct card bad;
    bad.rank = 13;
    bad.suit = 0;                /* spades foundation is already complete */
    bad.up = 1;
    g_waste[g_nwaste++] = bad;
    handle_click(x, y);
    handle_click(x, y);
    if (g_nwaste != 1 || g_nfound[3] != 12 || g_score != 0 || g_moves != 0)
        fail_line("lot12 double click impossible");
    say("pe-sol: lot12 impossible kept waste=");
    say_dec(g_nwaste);
    say(" score=");
    say_dec(g_score);
    say(" moves=");
    say_dec(g_moves);
    say("\r\n");
    /* Case 2: replace it with the king of clubs. Two clicks within 450 ms on
     * the waste send the king to foundation 4 and win the game. */
    g_waste[0] = k;
    g_nwaste = 1;
    g_last_click_ms = 0;
    g_last_click_slot = -1;
    g_last_click_idx = -1;
    handle_click(x, y);          /* first click: selects the waste */
    handle_click(x, y);          /* second click: double click to foundation */
    if (!g_won)
        fail_line("lot12 double click win");
    say("pe-sol: test-lot12 done won=");
    say_dec(g_won);
    say("\r\n");
}

int WINAPI WinMainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-sol: start\r\n");
    if (has_arg("--test-lot12"))
        g_test_lot12 = 1;

    g_fb = (unsigned long *)VirtualAlloc(0, (unsigned long)FB_W * FB_H * 4,
                                         0x3000, 0x04);
    if (g_fb == 0) {
        fail_line("framebuffer");
        return 1;
    }
    scores_load("solitaire");
    if (!load_game())
        deal_game();
    if (g_test_lot12)
        run_lot12_tests();

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszClassName = "SolitaireClass";
    RegisterClassA(&wc);
    g_hwnd = CreateWindowExA(0, "SolitaireClass", "SOLITAIRE",
                             WS_OVERLAPPEDWINDOW, 30, 30, WIN_W, WIN_H,
                             0, 0, (HINSTANCE)0, 0);
    if (g_hwnd == 0) {
        fail_line("window");
        return 1;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    memset(&g_bmi, 0, sizeof g_bmi);
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = FB_W;
    g_bmi.bmiHeader.biHeight = -FB_H;
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;
    say("pe-sol: window ");
    say_dec(WIN_W);
    say("x");
    say_dec(WIN_H);
    say("\r\n");

    void *di = 0;
    long hr = DirectInput8Create(0, 0x0800, &IID_IDirectInput8A, &di, 0);
    if (hr != 0 || di == 0) {
        fail_line("dinput");
        return 1;
    }
    if (dinput_create_device(di, &GUID_SysKeyboard, &g_kb, 0) != 0 || g_kb == 0) {
        fail_line("dinput kbd");
        return 1;
    }
    if (dinput_create_device(di, &GUID_SysMouse, &g_mouse, 0) != 0 || g_mouse == 0) {
        fail_line("dinput mouse");
        return 1;
    }
    dev_set_format(g_kb, 0);
    dev_set_format(g_mouse, 0);
    dev_set_coop(g_kb, g_hwnd, 5);
    dev_set_coop(g_mouse, g_hwnd, 5);
    dev_acquire(g_kb);
    dev_acquire(g_mouse);

    /* First frame, baseline the input state, then the loop. */
    unsigned long long t0 = GetTickCount64();
    long frames = 0;
    render_frame();
    present();
    frames++;
    poll_input();
    say("pe-sol: OK solitaire\r\n");

    while (!g_quit) {
        MSG msg;
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_quit = 1;
                break;
            }
            DispatchMessageA(&msg);
        }
        if (g_quit)
            break;
        poll_input();
        if (g_quit)
            break;
        best_update();
        render_frame();
        present();
        frames++;
        Sleep(8);
        if ((GetTickCount64() - t0) > 600000ULL) {
            fail_line("timeout");
            g_quit = 1;
        }
    }

    cleanup();
    best_update();
    if (!g_test_lot12) {
        save_game();
        scores_save("solitaire", g_best);
    }
    say("pe-sol: exit score=");
    say_dec(g_score);
    say(" moves=");
    say_dec(g_moves);
    say("\r\n");
    ExitProcess(g_ok ? 0 : 1);
    return g_ok ? 0 : 1;
}

void mainCRTStartup(void)
{
    WinMainCRTStartup();
}
