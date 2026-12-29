/* WindClone — TETRIS example (v0.1.732), mingw-w64.
 *
 * A small real playable Tetris built against the Win32 runtime of WindClone
 * (same freestanding style as tests/pe/doomwad.c: no C runtime, own string
 * helpers, no libm):
 *   - 10x20 board, the seven tetrominoes, wall kicks on rotation, gravity,
 *     soft drop, hard drop (Space), line clear and a score;
 *   - deterministic piece sequence (LCG seed 12345) so the QEMU scenario is
 *     reproducible;
 *   - drawn in a 300x440 top-down DIB through StretchDIBits, with GDI text
 *     (TextOutA) for the side panel: score, lines and next piece;
 *   - read from DirectInput8 (GUID_SysKeyboard): Left/Right move, Up rotate,
 *     Down soft drop, Space hard drop, R restart, F12 quit.
 * Serial log lines (`pe-tetris: ...`) are what the QEMU scenario reads.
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
void *tetris_reloc_anchor = (void *)&WinMainCRTStartup;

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

/* --- board, pieces, scoring -------------------------------------------- */
#define BW 10
#define BH 20
#define FB_W 300
#define FB_H 440
#define WIN_W 300
#define WIN_H 440
#define CELL 18
#define BX 24          /* board left in the DIB */
#define BY 30          /* board top in the DIB */

typedef unsigned long u32;

static unsigned char g_board[BH][BW];   /* 0 empty, 1..7 piece colour */
static unsigned long g_fb[FB_W * FB_H];
static HWND g_hwnd;
static BITMAPINFO g_bmi;

struct piece {
    int n;                 /* cells in use */
    int r[4], c[4];        /* row/col inside the 4x4 box, normalised */
};

/* Base shapes inside a 4x4 box (r,c pairs), before normalisation. */
static const int g_base[7][8] = {
    { 1, 0,  1, 1,  1, 2,  1, 3 },   /* 0 I */
    { 1, 1,  1, 2,  2, 1,  2, 2 },   /* 1 O */
    { 1, 0,  1, 1,  1, 2,  2, 1 },   /* 2 T */
    { 1, 1,  1, 2,  2, 0,  2, 1 },   /* 3 S */
    { 1, 0,  1, 1,  2, 1,  2, 2 },   /* 4 Z */
    { 1, 0,  1, 1,  1, 2,  2, 2 },   /* 5 J */
    { 1, 0,  1, 1,  1, 2,  2, 0 },   /* 6 L */
};

static const char g_pname[7] = { 'I', 'O', 'T', 'S', 'Z', 'J', 'L' };

static void normalize(struct piece *p)
{
    int minr = 99, minc = 99;
    for (int i = 0; i < p->n; i++) {
        if (p->r[i] < minr) minr = p->r[i];
        if (p->c[i] < minc) minc = p->c[i];
    }
    for (int i = 0; i < p->n; i++) {
        p->r[i] -= minr;
        p->c[i] -= minc;
    }
}

static void piece_base(int kind, struct piece *p)
{
    p->n = 4;
    for (int i = 0; i < 4; i++) {
        p->r[i] = g_base[kind][i * 2];
        p->c[i] = g_base[kind][i * 2 + 1];
    }
    normalize(p);
}

static void piece_rot_cw(const struct piece *in, struct piece *out)
{
    out->n = in->n;
    for (int i = 0; i < in->n; i++) {
        out->r[i] = in->c[i];
        out->c[i] = 3 - in->r[i];
    }
    normalize(out);
}

static void piece_width(const struct piece *p, int *w, int *h)
{
    int mw = 0, mh = 0;
    for (int i = 0; i < p->n; i++) {
        if (p->c[i] + 1 > mw) mw = p->c[i] + 1;
        if (p->r[i] + 1 > mh) mh = p->r[i] + 1;
    }
    *w = mw;
    *h = mh;
}

static int collision(const struct piece *p, int ox, int oy)
{
    for (int i = 0; i < p->n; i++) {
        int r = oy + p->r[i], c = ox + p->c[i];
        if (c < 0 || c >= BW || r >= BH)
            return 1;
        if (r >= 0 && g_board[r][c])
            return 1;
    }
    return 0;
}

/* Deterministic piece generator (LCG, fixed seed). */
static unsigned g_seed = 12345u;
static int next_kind(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return (int)((g_seed >> 16) % 7u);
}

static struct piece g_cur, g_next;
static int g_cur_kind, g_next_kind;
static int g_px, g_py;
static long g_score, g_lines;
static int g_filled;
static long g_frames;
static int g_ok = 1;
static int g_quit;
static int g_first_frame;

static unsigned long g_pal[8];

static void init_colours(void)
{
    /* I cyan, O yellow, T purple, S green, Z red, J blue, L orange. */
    static const unsigned long c[7] = {
        0x00C8DCul, 0xE6D228ul, 0xA846DCul, 0x46D25Aul,
        0xDC3C3Cul, 0x3C5AE6ul, 0xF09628ul
    };
    g_pal[0] = 0;
    for (int i = 0; i < 7; i++)
        g_pal[i + 1] = c[i];
}

static void count_board(void)
{
    int n = 0;
    for (int r = 0; r < BH; r++)
        for (int c = 0; c < BW; c++)
            if (g_board[r][c])
                n++;
    g_filled = n;
}

static void fail_line(const char *what)
{
    g_ok = 0;
    say("pe-tetris: FAIL ");
    say(what);
    say("\r\n");
}

static void spawn_piece(void)
{
    g_cur_kind = g_next_kind;
    g_cur = g_next;
    g_next_kind = next_kind();
    piece_base(g_next_kind, &g_next);
    int w = 0, h = 0;
    piece_width(&g_cur, &w, &h);
    g_px = (BW - w) / 2;
    g_py = 0;
    say("pe-tetris: piece ");
    {
        char nm[2];
        nm[0] = g_pname[g_cur_kind];
        nm[1] = '\0';
        say(nm);
    }
    say(" x=");
    say_dec(g_px);
    say(" y=");
    say_dec(g_py);
    say("\r\n");
    if (collision(&g_cur, g_px, g_py)) {
        say("pe-tetris: game over score=");
        say_dec(g_score);
        say(" lines=");
        say_dec(g_lines);
        say("\r\n");
        memset(g_board, 0, sizeof g_board);
        g_score = 0;
        g_lines = 0;
        g_filled = 0;
    }
}

static void lock_piece(void)
{
    for (int i = 0; i < g_cur.n; i++) {
        int r = g_py + g_cur.r[i], c = g_px + g_cur.c[i];
        if (r >= 0 && r < BH && c >= 0 && c < BW)
            g_board[r][c] = (unsigned char)(g_cur_kind + 1);
    }
    int cleared = 0;
    for (int r = BH - 1; r >= 0; r--) {
        int full = 1;
        for (int c = 0; c < BW; c++)
            if (!g_board[r][c]) {
                full = 0;
                break;
            }
        if (!full)
            continue;
        cleared++;
        for (int rr = r; rr > 0; rr--)
            memcpy(g_board[rr], g_board[rr - 1], BW);
        memset(g_board[0], 0, BW);
        r++;
    }
    if (cleared) {
        static const int pts[5] = { 0, 100, 300, 500, 800 };
        if (cleared > 4)
            cleared = 4;
        g_score += pts[cleared];
        g_lines += cleared;
    }
    count_board();
    say("pe-tetris: locked score=");
    say_dec(g_score);
    say(" lines=");
    say_dec(g_lines);
    say(" board=");
    say_dec(g_filled);
    say("\r\n");
    spawn_piece();
}

static int try_shift(int dx, int dy)
{
    if (collision(&g_cur, g_px + dx, g_py + dy))
        return 0;
    g_px += dx;
    g_py += dy;
    return 1;
}

static void do_rotate(void)
{
    struct piece rot;
    piece_rot_cw(&g_cur, &rot);
    static const int kicks[5] = { 0, -1, 1, -2, 2 };
    for (int k = 0; k < 5; k++) {
        if (!collision(&rot, g_px + kicks[k], g_py)) {
            g_cur = rot;
            g_px += kicks[k];
            say("pe-tetris: rotated\r\n");
            return;
        }
    }
}

static void do_hard_drop(void)
{
    int cells = 0;
    while (!collision(&g_cur, g_px, g_py + 1)) {
        g_py++;
        cells++;
    }
    g_score += cells * 2;
    say("pe-tetris: hard drop cells=");
    say_dec(cells);
    say(" score=");
    say_dec(g_score);
    say(" lines=");
    say_dec(g_lines);
    say("\r\n");
    lock_piece();
}

/* --- DirectInput8 keyboard (same minimal COM surface as doomwad.c) ----- */
typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } MYGUID;

static const MYGUID GUID_SysKeyboard = {
    0x6F1D2B61u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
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

static void *g_kb;

static const int DIK_R = 0x13, DIK_SPACE = 0x39, DIK_F12 = 0x58;
static const int DIK_UP = 0xC8, DIK_LEFT = 0xCB, DIK_RIGHT = 0xCD, DIK_DOWN = 0xD0;

static struct { const char *name; int dik; int down; } g_keys[] = {
    { "LEFT", 0xCB, 0 }, { "RIGHT", 0xCD, 0 }, { "UP", 0xC8, 0 },
    { "DOWN", 0xD0, 0 }, { "SPACE", 0x39, 0 }, { "R", 0x13, 0 },
    { "F12", 0x58, 0 },
};
#define NKEYS ((int)(sizeof g_keys / sizeof g_keys[0]))

static int key_down(int dik)
{
    for (int i = 0; i < NKEYS; i++)
        if (g_keys[i].dik == dik)
            return g_keys[i].down;
    return 0;
}

static void poll_input(void)
{
    unsigned char ks[256];
    memset(ks, 0, sizeof ks);
    if (!g_kb)
        return;
    dev_poll(g_kb);
    dev_state(g_kb, sizeof ks, ks);
    for (int i = 0; i < NKEYS; i++) {
        int now = (ks[g_keys[i].dik] & 0x80) ? 1 : 0;
        if (now == g_keys[i].down)
            continue;
        g_keys[i].down = now;
        say("pe-tetris: key ");
        say(g_keys[i].name);
        say(now ? " down\r\n" : " up\r\n");
        if (!now)
            continue;
        if (g_keys[i].dik == DIK_LEFT && try_shift(-1, 0)) {
            say("pe-tetris: moved x=");
            say_dec(g_px);
            say("\r\n");
        } else if (g_keys[i].dik == DIK_RIGHT && try_shift(1, 0)) {
            say("pe-tetris: moved x=");
            say_dec(g_px);
            say("\r\n");
        } else if (g_keys[i].dik == DIK_UP) {
            do_rotate();
        } else if (g_keys[i].dik == DIK_SPACE) {
            do_hard_drop();
        } else if (g_keys[i].dik == DIK_R) {
            memset(g_board, 0, sizeof g_board);
            g_score = 0;
            g_lines = 0;
            g_filled = 0;
            g_seed = 12345u;
            g_next_kind = next_kind();
            piece_base(g_next_kind, &g_next);
            spawn_piece();
            say("pe-tetris: new game\r\n");
        } else if (g_keys[i].dik == DIK_F12) {
            g_quit = 1;
        }
    }
}

/* --- rendering --------------------------------------------------------- */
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

static unsigned long blend(unsigned long a, unsigned long b, int k /* 0..256 */)
{
    unsigned long ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
    unsigned long br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    unsigned long r = (ar * (unsigned long)(256 - k) + br * (unsigned long)k) >> 8;
    unsigned long g = (ag * (unsigned long)(256 - k) + bg * (unsigned long)k) >> 8;
    unsigned long bl = (ab * (unsigned long)(256 - k) + bb * (unsigned long)k) >> 8;
    return ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (bl & 0xFF);
}

static void draw_cell(int cx, int cy, unsigned long rgb, int size)
{
    int x = cx, y = cy;
    fill_rect(x, y, size, size, rgb);
    fill_rect(x, y, size, size / 6 > 1 ? size / 6 : 1, blend(rgb, 0xFFFFFFul, 70));
    fill_rect(x, y, size / 6 > 1 ? size / 6 : 1, size, blend(rgb, 0xFFFFFFul, 50));
    fill_rect(x, y + size - 2, size, 2, blend(rgb, 0x000000ul, 110));
    fill_rect(x + size - 2, y, 2, size, blend(rgb, 0x000000ul, 110));
}

static void render_frame(void)
{
    fill_rect(0, 0, FB_W, FB_H, 0x101824ul);
    /* board well */
    fill_rect(BX - 2, BY - 2, BW * CELL + 4, BH * CELL + 4, 0x3C4A64ul);
    fill_rect(BX, BY, BW * CELL, BH * CELL, 0x06080Cul);
    /* grid */
    for (int c = 1; c < BW; c++)
        fill_rect(BX + c * CELL, BY, 1, BH * CELL, 0x1A2230ul);
    for (int r = 1; r < BH; r++)
        fill_rect(BX, BY + r * CELL, BW * CELL, 1, 0x1A2230ul);
    /* locked blocks */
    for (int r = 0; r < BH; r++) {
        for (int c = 0; c < BW; c++) {
            unsigned char v = g_board[r][c];
            if (v)
                draw_cell(BX + c * CELL + 1, BY + r * CELL + 1,
                          g_pal[v], CELL - 2);
        }
    }
    /* current piece */
    for (int i = 0; i < g_cur.n; i++) {
        int r = g_py + g_cur.r[i], c = g_px + g_cur.c[i];
        if (r >= 0 && r < BH && c >= 0 && c < BW)
            draw_cell(BX + c * CELL + 1, BY + r * CELL + 1,
                      g_pal[g_cur_kind + 1], CELL - 2);
    }
    /* next piece preview box */
    fill_rect(220, 72, 68, 68, 0x06080Cul);
    fill_rect(220, 72, 68, 2, 0x3C4A64ul);
    fill_rect(220, 138, 68, 2, 0x3C4A64ul);
    fill_rect(220, 72, 2, 68, 0x3C4A64ul);
    fill_rect(286, 72, 2, 68, 0x3C4A64ul);
    {
        int w = 0, h = 0;
        piece_width(&g_next, &w, &h);
        int ox = 220 + (68 - w * 14) / 2;
        int oy = 72 + (68 - h * 14) / 2;
        for (int i = 0; i < g_next.n; i++)
            draw_cell(ox + g_next.c[i] * 14, oy + g_next.r[i] * 14,
                      g_pal[g_next_kind + 1], 13);
    }
    /* panel separators */
    fill_rect(212, 24, 2, 392, 0x3C4A64ul);
}

static void present(void)
{
    /* EndPaint pushes the raster (DIB + GDI text) to the window surface. */
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g_hwnd, &ps);
    if (dc == 0)
        return;
    StretchDIBits(dc, 0, 0, FB_W, FB_H, 0, 0, FB_W, FB_H, g_fb, &g_bmi,
                  DIB_RGB_COLORS, SRCCOPY);
    SetBkMode(dc, 1 /* TRANSPARENT */);
    SetTextColor(dc, RGB(255, 255, 255));
    TextOutA(dc, 224, 38, "TETRIS", 6);
    TextOutA(dc, 220, 160, "SCORE", 5);
    TextOutA(dc, 220, 200, "LINES", 5);
    TextOutA(dc, 220, 240, "NEXT", 4);
    {
        char b[16];
        int n = 0;
        long long v = g_score;
        if (v == 0)
            b[n++] = '0';
        while (v > 0) {
            b[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
        for (int i = 0; i < n / 2; i++) {
            char t = b[i];
            b[i] = b[n - 1 - i];
            b[n - 1 - i] = t;
        }
        TextOutA(dc, 220, 176, b, n);
        n = 0;
        v = g_lines;
        if (v == 0)
            b[n++] = '0';
        while (v > 0) {
            b[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
        for (int i = 0; i < n / 2; i++) {
            char t = b[i];
            b[i] = b[n - 1 - i];
            b[n - 1 - i] = t;
        }
        TextOutA(dc, 220, 216, b, n);
    }
    TextOutA(dc, 14, 398, "LEFT/RIGHT move  UP rotate  DOWN soft  SPACE drop  F12 quit", 61);
    EndPaint(g_hwnd, &ps);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (dc != 0) {
            StretchDIBits(dc, 0, 0, FB_W, FB_H, 0, 0, FB_W, FB_H, g_fb,
                          &g_bmi, DIB_RGB_COLORS, SRCCOPY);
            SetBkMode(dc, 1 /* TRANSPARENT */);
            SetTextColor(dc, RGB(255, 255, 255));
            TextOutA(dc, 224, 38, "TETRIS", 6);
            TextOutA(dc, 220, 160, "SCORE", 5);
            TextOutA(dc, 220, 200, "LINES", 5);
            TextOutA(dc, 220, 240, "NEXT", 4);
            TextOutA(dc, 14, 398,
                     "LEFT/RIGHT move  UP rotate  DOWN soft  SPACE drop  F12 quit", 61);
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
    if (g_kb) {
        dev_unacquire(g_kb);
        dev_release(g_kb);
        g_kb = 0;
    }
}

/* --- main --------------------------------------------------------------- */
int WINAPI WinMainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-tetris: start\r\n");
    init_colours();

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszClassName = "TetrisClass";
    RegisterClassA(&wc);
    g_hwnd = CreateWindowExA(0, "TetrisClass", "TETRIS", WS_OVERLAPPEDWINDOW,
                             60, 40, WIN_W, WIN_H, 0, 0, (HINSTANCE)0, 0);
    if (g_hwnd == 0) {
        fail_line("window");
        ExitProcess(1);
    }
    ShowWindow(g_hwnd, SW_SHOW);
    memset(&g_bmi, 0, sizeof g_bmi);
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = FB_W;
    g_bmi.bmiHeader.biHeight = -FB_H;
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;
    say("pe-tetris: window ");
    say_dec(WIN_W);
    say("x");
    say_dec(WIN_H);
    say("\r\n");

    void *di = 0;
    long hr = DirectInput8Create(0, 0x0800, &IID_IDirectInput8A, &di, 0);
    if (hr != 0 || di == 0) {
        fail_line("dinput");
        ExitProcess(1);
    }
    if (dinput_create_device(di, &GUID_SysKeyboard, &g_kb, 0) != 0 || g_kb == 0) {
        fail_line("dinput kbd");
        ExitProcess(1);
    }
    dev_set_format(g_kb, 0);
    dev_set_coop(g_kb, g_hwnd, 5);
    dev_acquire(g_kb);

    g_seed = 12345u;
    g_next_kind = next_kind();
    piece_base(g_next_kind, &g_next);
    spawn_piece();

    unsigned long long t0 = GetTickCount64();
    unsigned long long last_fall = t0;
    int tprev_ms = (int)timeGetTime();
    int printed_pos = -100;
    render_frame();
    present();
    g_frames++;
    say("pe-tetris: OK tetris\r\n");
    g_first_frame = 1;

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
        int nowms = (int)timeGetTime();
        int dms = nowms - tprev_ms;
        tprev_ms = nowms;
        if (dms < 1)
            dms = 1;
        if (dms > 100)
            dms = 100;
        unsigned long long now = GetTickCount64();
        unsigned long long fall_ms = key_down(DIK_DOWN) ? 55ULL : 600ULL;
        if (now - last_fall >= fall_ms) {
            last_fall = now;
            if (try_shift(0, 1))
                g_score += 1;
            else
                lock_piece();
        }
        render_frame();
        present();
        g_frames++;
        if (g_frames - printed_pos >= 5) {
            printed_pos = (int)g_frames;
            say("pe-tetris: pos piece=");
            {
                char nm[2];
                nm[0] = g_pname[g_cur_kind];
                nm[1] = '\0';
                say(nm);
            }
            say(" x=");
            say_dec(g_px);
            say(" y=");
            say_dec(g_py);
            say(" score=");
            say_dec(g_score);
            say(" lines=");
            say_dec(g_lines);
            say(" frame=");
            say_dec(g_frames);
            say("\r\n");
        }
        if ((GetTickCount64() - t0) > 4000000ULL) {
            fail_line("timeout");
            g_quit = 1;
        }
    }

    cleanup();
    say("pe-tetris: exit frames=");
    say_dec(g_frames);
    say(" score=");
    say_dec(g_score);
    say(" lines=");
    say_dec(g_lines);
    say("\r\n");
    if (g_ok && g_first_frame)
        say("pe-tetris: OK tetris\r\n");
    ExitProcess(g_ok ? 0 : 1);
    return g_ok ? 0 : 1;
}

void mainCRTStartup(void)
{
    WinMainCRTStartup();
}
