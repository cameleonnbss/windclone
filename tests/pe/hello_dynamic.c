/* WindClone — dynamic DLL example: a GUI PE32+ program built with mingw-w64.
 *
 * Loads HelloDll.dll at run time with LoadLibraryA, resolves DllBanner,
 * AddNumbers and DllGreet with GetProcAddress, calls the DLL's code and its
 * DllMain, paints the DLL's banner and the sum in a window through the usual
 * WM_PAINT upcall, then unloads the DLL with FreeLibrary (DllMain detach).
 * Nothing about HelloDll.dll is known when the program is linked.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef const char * (WINAPI *BannerFn)(void);
typedef int (WINAPI *AddFn)(int, int);
typedef void (WINAPI *GreetFn)(void);

static BannerFn pBanner;
static AddFn pAdd;
static GreetFn pGreet;
static char sum_line[64] = "AddNumbers not resolved";

/* Absolute pointer in .data: needs a DIR64 relocation, so the loader has to
 * relocate this exe to 0x40000000 just like HelloWindow.exe. */
const char *dyn_title = "Dynamic DLL PE";

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void say(const char *s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD w = 0;
    WriteFile(h, s, slen(s), &w, 0);
}

static void say_num(int v)
{
    char b[16];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0) {
        b[n++] = '0';
    } else {
        char t[16];
        int k = 0;
        while (v > 0) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
        while (k > 0) b[n++] = t[--k];
    }
    b[n] = '\0';
    say(b);
}

/* Build "AddNumbers(20, 22) = 42" without a C runtime. */
static void build_sum_line(int sum)
{
    const char *prefix = "AddNumbers(20, 22) = ";
    unsigned n = 0;
    while (prefix[n] && n + 1 < sizeof sum_line) {
        sum_line[n] = prefix[n];
        n++;
    }
    if (sum == 0) {
        sum_line[n++] = '0';
    } else {
        char t[16];
        int k = 0;
        int v = sum;
        while (v > 0 && k < 16) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
        while (k > 0 && n + 1 < sizeof sum_line) sum_line[n++] = t[--k];
    }
    sum_line[n] = '\0';
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(RGB(16, 44, 92));
        FillRect(hdc, &rc, b);
        TextOutA(hdc, 12, 12, "Dynamic DLL PE32+ example", 25);
        TextOutA(hdc, 12, 36, pBanner ? pBanner() : "(DllBanner missing)", 38);
        TextOutA(hdc, 12, 60, "LoadLibraryA + GetProcAddress", 29);
        TextOutA(hdc, 12, 84, sum_line, (int)slen(sum_line));
        TextOutA(hdc, 12, 112, "FreeLibrary after the paint", 27);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMainCRTStartup(void)
{
    HINSTANCE h = LoadLibraryA("HelloDll.dll");
    if (h == 0) {
        say("pe-dynamic: LoadLibraryA FAILED\n");
        return 1;
    }
    pBanner = (BannerFn)GetProcAddress(h, "DllBanner");
    pAdd = (AddFn)GetProcAddress(h, "AddNumbers");
    pGreet = (GreetFn)GetProcAddress(h, "DllGreet");

    int sum = -1;
    if (pAdd != 0) {
        sum = pAdd(20, 22);
        build_sum_line(sum);
    }
    say("pe-dynamic: loaded HelloDll.dll, AddNumbers(20, 22) = ");
    say_num(sum);
    say("\n");
    if (pGreet != 0)
        pGreet();
    if (pBanner != 0) {
        say("pe-dynamic: banner: ");
        say(pBanner());
        say("\n");
    }

    /* v0.1.588: GetLastError/SetLastError, system DLL handle and ordinal. */
    SetLastError(42);
    if (GetLastError() == 42)
        say("pe-dynamic: last-error set/get ok\n");
    else
        say("pe-dynamic: last-error set/get FAILED\n");
    SetLastError(0);
    if (LoadLibraryA("NoSuchDll.dll") == 0 && GetLastError() == 126)
        say("pe-dynamic: last-error 126 on missing dll\n");
    else
        say("pe-dynamic: last-error missing dll FAILED\n");
    HINSTANCE hk = LoadLibraryA("kernel32.dll");
    if (hk != 0)
        say("pe-dynamic: system dll kernel32.dll loaded\n");
    else
        say("pe-dynamic: system dll kernel32.dll FAILED\n");
    {
        typedef UINT (WINAPI *TickFn)(void);
        TickFn tk = (TickFn)GetProcAddress(hk, "GetTickCount");
        if (tk != 0 && tk() > 0)
            say("pe-dynamic: GetProcAddress kernel32!GetTickCount ok\n");
        else
            say("pe-dynamic: GetProcAddress kernel32 FAILED\n");
        TickFn tk2 = (TickFn)GetProcAddress(hk, (LPCSTR)(ULONG_PTR)12);
        if (tk2 != 0 && tk2 == tk)
            say("pe-dynamic: GetProcAddress ordinal 12 ok\n");
        else
            say("pe-dynamic: GetProcAddress ordinal 12 FAILED\n");
    }
    if (GetProcAddress(hk, "NoSuchExport") == 0 && GetLastError() == 127)
        say("pe-dynamic: last-error 127 on missing export\n");
    else
        say("pe-dynamic: last-error missing export FAILED\n");
    if (FreeLibrary(hk))
        say("pe-dynamic: system FreeLibrary ok\n");
    else
        say("pe-dynamic: system FreeLibrary FAILED\n");
    {
        HANDLE miss = CreateFileA("/tmp/no_such_pe_file.txt", GENERIC_READ, 0, 0,
                                  OPEN_EXISTING, 0, 0);
        if (miss == INVALID_HANDLE_VALUE && GetLastError() == 2)
            say("pe-dynamic: last-error 2 on missing file\n");
        else
            say("pe-dynamic: last-error missing file FAILED\n");
    }

    WNDCLASSA wc;
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)0;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(16, 44, 92));
    wc.lpszMenuName = 0;
    wc.lpszClassName = "DynClass";
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowExA(0, "DynClass", dyn_title,
                                WS_OVERLAPPEDWINDOW, 60, 60, 320, 180,
                                0, 0, (HINSTANCE)0, 0);
    if (hwnd == 0) {
        say("pe-dynamic: CreateWindowExA FAILED\n");
        return 1;
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0)
        DispatchMessageA(&msg);

    if (FreeLibrary(h))
        say("pe-dynamic: FreeLibrary ok\n");
    else
        say("pe-dynamic: FreeLibrary FAILED\n");
    return 0;
}
