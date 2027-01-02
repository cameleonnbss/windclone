/* WindClone — exemple GDI texte et dessin dans une fenetre reelle (0.1.957).
 *
 * Console PE32+ qui ouvre une fenetre et peint dans WM_PAINT :
 *   - Rectangle (stylo rouge, pinceau vert), MoveToEx/LineTo (ligne bleue),
 *     SetPixel/GetPixel (pixel magenta) ;
 *   - CreateCompatibleDC + CreateCompatibleBitmap + BitBlt (bloc orange et
 *     pixel cyan copies depuis le DC memoire vers la fenetre) ;
 *   - SetTextColor, SetBkColor, SetBkMode : TextOutA et TextOutW en
 *     transparent, DrawTextA opaque (fond jaune, texte rouge) et DrawTextW
 *     transparent (texte vert).
 * Chaque verification de pixels ecrit une ligne `pe-draw: ...` sur la console.
 * Apres UpdateWindow la fenetre reste affichee le temps de la capture ecran
 * de tools/qemu/test-pe-draw.py, qui compare les pixels reels de l'ecran.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    for (size_t i = 0; i < n; i++) p[i] = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) p[i] = q[i];
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) {
        if (p[i] != q[i])
            return (int)p[i] - (int)q[i];
    }
    return 0;
}

const char *draw_tag = "pe-draw: start\n";

static HANDLE hout;
static HWND g_hwnd;
static int painted;
static int all_ok = 1;

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(hout, s, slen(s), &w, 0);
}

static void report(const char *what, int ok)
{
    say("pe-draw: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        all_ok = 0;
}

static int count_color(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if ((GetPixel(dc, x, y) & 0xFFFFFF) == c)
                n++;
    return n;
}

static void paint_scene(HWND hwnd, HDC hdc)
{
    RECT cr;
    GetClientRect(hwnd, &cr);

    /* Fond blanc. */
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &cr, white);
    DeleteObject(white);

    /* Rectangle : stylo rouge, pinceau vert (interieur 11..89 x 11..69). */
    HPEN red = CreatePen(PS_SOLID, 1, RGB(200, 0, 0));
    HBRUSH green = CreateSolidBrush(RGB(0, 171, 85));
    SelectObject(hdc, red);
    SelectObject(hdc, green);
    Rectangle(hdc, 10, 10, 90, 70);

    /* MoveToEx / LineTo : ligne bleue horizontale y=90, x 10..150. */
    HPEN blue = CreatePen(PS_SOLID, 1, RGB(23, 45, 200));
    SelectObject(hdc, blue);
    POINT old;
    MoveToEx(hdc, 10, 90, &old);
    LineTo(hdc, 150, 90);

    /* SetPixel / GetPixel : pixel magenta isole. */
    SetPixel(hdc, 170, 40, RGB(211, 0, 177));

    /* CreateCompatibleDC / CreateCompatibleBitmap / BitBlt : bloc orange de
     * 50x40 avec un pixel cyan, copie en (200,10) dans la fenetre. */
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, 50, 40);
    if (mem && bmp) {
        SelectObject(mem, bmp);
        HBRUSH orange = CreateSolidBrush(RGB(240, 120, 10));
        RECT mr;
        mr.left = 0; mr.top = 0; mr.right = 50; mr.bottom = 40;
        FillRect(mem, &mr, orange);
        DeleteObject(orange);
        SetPixel(mem, 5, 5, RGB(0, 255, 255));
        BitBlt(hdc, 200, 10, 50, 40, mem, 0, 0, SRCCOPY);
        DeleteDC(mem);
    }

    /* Texte : police 16 px (glyphes 16x16). */
    HFONT font = CreateFontA(16, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                             DEFAULT_PITCH, "Segoe UI");
    if (font)
        SelectObject(hdc, font);

    SetTextColor(hdc, RGB(40, 20, 140));
    SetBkMode(hdc, TRANSPARENT);
    TextOutA(hdc, 12, 108, "DRAW-A", 6);
    TextOutW(hdc, 12, 132, L"DRAW-W", 6);

    SetTextColor(hdc, RGB(180, 30, 30));
    SetBkColor(hdc, RGB(255, 220, 0));
    SetBkMode(hdc, OPAQUE);
    RECT ra;
    ra.left = 170; ra.top = 100; ra.right = 310; ra.bottom = 130;
    DrawTextA(hdc, "OPAQUE", -1, &ra, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

    SetTextColor(hdc, RGB(0, 120, 0));
    SetBkMode(hdc, TRANSPARENT);
    RECT rw;
    rw.left = 170; rw.top = 135; rw.right = 310; rw.bottom = 165;
    DrawTextW(hdc, L"UNICODE", -1, &rw, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

    /* --- verification des pixels peints dans la surface de la fenetre --- */
    report("GetPixel fond blanc", (GetPixel(hdc, 5, 5) & 0xFFFFFF) == RGB(255, 255, 255));
    report("Rectangle pinceau vert",
           (GetPixel(hdc, 30, 30) & 0xFFFFFF) == RGB(0, 171, 85));
    report("Rectangle stylo rouge",
           (GetPixel(hdc, 10, 10) & 0xFFFFFF) == RGB(200, 0, 0) &&
           (GetPixel(hdc, 50, 70) & 0xFFFFFF) == RGB(200, 0, 0));
    report("LineTo bleu",
           (GetPixel(hdc, 40, 90) & 0xFFFFFF) == RGB(23, 45, 200) &&
           (GetPixel(hdc, 150, 90) & 0xFFFFFF) == RGB(23, 45, 200) &&
           (GetPixel(hdc, 40, 89) & 0xFFFFFF) == RGB(255, 255, 255));
    report("SetPixel magenta",
           (GetPixel(hdc, 170, 40) & 0xFFFFFF) == RGB(211, 0, 177));
    report("BitBlt depuis le DC memoire",
           (GetPixel(hdc, 220, 20) & 0xFFFFFF) == RGB(240, 120, 10) &&
           (GetPixel(hdc, 205, 15) & 0xFFFFFF) == RGB(0, 255, 255) &&
           (GetPixel(hdc, 200, 10) & 0xFFFFFF) == RGB(240, 120, 10));
    report("TextOutA fond transparent",
           count_color(hdc, 12, 108, 108, 124, RGB(40, 20, 140)) > 20);
    report("TextOutW fond transparent",
           count_color(hdc, 12, 132, 108, 148, RGB(40, 20, 140)) > 20);
    report("DrawTextA opaque fond jaune",
           (GetPixel(hdc, 172, 102) & 0xFFFFFF) == RGB(255, 220, 0) &&
           count_color(hdc, 170, 100, 310, 130, RGB(180, 30, 30)) > 20);
    report("DrawTextW transparent texte vert",
           count_color(hdc, 170, 135, 310, 165, RGB(0, 120, 0)) > 20);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (!painted) {
            paint_scene(hwnd, hdc);
            painted = 1;
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void pump_for(int ms)
{
    MSG msg;
    for (int i = 0; i < ms / 10; i++) {
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(draw_tag);

    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "DrawClass";
    if (!RegisterClassA(&wc)) {
        say("pe-draw: all FAIL\n");
        ExitProcess(1);
    }
    g_hwnd = CreateWindowExA(0, "DrawClass", "GDI dessin",
                             WS_OVERLAPPEDWINDOW,
                             120, 80, 360, 260, 0, 0, 0, 0);
    if (!g_hwnd) {
        say("pe-draw: all FAIL\n");
        ExitProcess(1);
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    pump_for(250);
    say("pe-draw: painted\n");
    pump_for(2600);
    say(all_ok ? "pe-draw: all ok\n" : "pe-draw: all FAIL\n");
    ExitProcess(all_ok ? 0 : 1);
}
