/* WindClone — Win32 extended API example (v0.1.604).
 *
 * Exercises the 0.1.604 additions of the minimal Win32 runtime: real file
 * APIs (size, seek, attributes, find, delete, move, directory), virtual
 * memory (VirtualAlloc/VirtualProtect/VirtualFree), TLS slots, string and
 * wide-character conversion, timers and clocks, window/cursor/capture input,
 * GDI shapes and DIB blits (CreateDIBSection/BitBlt/StretchDIBits) and the
 * winmm time/joystick calls. Every check writes one `pe-win32: ...` line to
 * the console, which tools/tests/test-pe.py reads on the serial log.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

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

const char *win32_tag = "pe-win32: start\n";

static HANDLE hout;
static HWND g_hwnd;
static int g_timer_hits;
static volatile unsigned char *g_ro_page;
static volatile LONG g_ro_faults;

static LONG CALLBACK RoVeh(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    if (er->ExceptionCode == 0xC0000005 && g_ro_page != 0 &&
        er->ExceptionInformation[1] >= (ULONG_PTR)g_ro_page &&
        er->ExceptionInformation[1] < (ULONG_PTR)g_ro_page + 4096) {
        DWORD oldp = 0;
        g_ro_faults++;
        VirtualProtect((LPVOID)g_ro_page, 4096, PAGE_READWRITE, &oldp);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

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

static void say_num(unsigned v)
{
    char b[16];
    int n = 0;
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

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(RGB(0, 40, 90));
        FillRect(dc, &rc, b);
        DeleteObject(b);

        /* Shapes: pen + brush. */
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 64, 32));
        HGDIOBJ oldp = SelectObject(dc, pen);
        HBRUSH br = CreateSolidBrush(RGB(32, 120, 64));
        HGDIOBJ oldb = SelectObject(dc, br);
        Rectangle(dc, 10, 10, 80, 60);
        Ellipse(dc, 90, 10, 170, 70);
        POINT tri[3] = { { 180, 10 }, { 230, 60 }, { 130, 60 } };
        Polygon(dc, tri, 3);
        POINT prev;
        MoveToEx(dc, 10, 80, &prev);
        LineTo(dc, 200, 100);
        SetTextColor(dc, RGB(255, 240, 120));
        SetBkMode(dc, TRANSPARENT);
        RECT tr = { 10, 110, 300, 130 };
        DrawTextA(dc, "Extended Win32 GDI", -1, &tr, DT_LEFT | DT_SINGLELINE);
        COLORREF px = SetPixel(dc, 260, 140, RGB(10, 200, 240));
        COLORREF got = GetPixel(dc, 260, 140);
        int ok = (px != CLR_INVALID && (got & 0xFFFFFF) == RGB(10, 200, 240));
        say("pe-win32: gdi shapes ");
        say(ok ? "ok\n" : "FAIL\n");

        /* DIB section: fill 16x16 red block in a 32bpp top-down bitmap and
         * BitBlt it into the window, then StretchDIBits a 2x2 bitmap. */
        BITMAPINFO bmi;
        ZeroMemory(&bmi, sizeof bmi);
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = 16;
        bmi.bmiHeader.biHeight = -16;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void *bits = 0;
        HBITMAP hbm = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, 0, 0);
        HDC mem = CreateCompatibleDC(dc);
        HGDIOBJ oldm = SelectObject(mem, hbm);
        if (bits) {
            DWORD *p = (DWORD *)bits;
            for (int i = 0; i < 16 * 16; i++)
                p[i] = 0x0020E0FF;      /* BGR: red */
        }
        BOOL blt = BitBlt(dc, 220, 120, 16, 16, mem, 0, 0, SRCCOPY);
        say("pe-win32: gdi dib section ");
        say((hbm && mem && blt) ? "ok\n" : "FAIL\n");
        unsigned char tiny[2 * 2 * 4] = {
            0, 0, 255, 0, 0, 255, 0, 0,
            255, 0, 0, 0, 255, 255, 0, 0
        };
        BITMAPINFO bi2;
        ZeroMemory(&bi2, sizeof bi2);
        bi2.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi2.bmiHeader.biWidth = 2;
        bi2.bmiHeader.biHeight = -2;
        bi2.bmiHeader.biPlanes = 1;
        bi2.bmiHeader.biBitCount = 32;
        bi2.bmiHeader.biCompression = BI_RGB;
        int lines = StretchDIBits(dc, 50, 140, 40, 40, 0, 0, 2, 2, tiny, &bi2,
                                  DIB_RGB_COLORS, SRCCOPY);
        say("pe-win32: gdi stretchdibits ");
        say(lines == 2 ? "ok\n" : "FAIL\n");
        SelectObject(mem, oldm);
        SelectObject(dc, oldp);
        SelectObject(dc, oldb);
        DeleteObject(pen);
        DeleteObject(br);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_TIMER:
        g_timer_hits++;
        KillTimer(hwnd, (UINT_PTR)wp);
        PostQuitMessage(0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(win32_tag);

    /* --- module and system info ---------------------------------------- */
    char mod[128], sysdir[128], env[128];
    DWORD mn = GetModuleFileNameA(0, mod, sizeof mod);
    say("pe-win32: module ");
    say(mn > 0 ? mod : "(none)");
    say("\n");
    UINT sd = GetSystemDirectoryA(sysdir, sizeof sysdir);
    say("pe-win32: sysdir ");
    say(sd > 0 ? sysdir : "(none)");
    say("\n");
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    say("pe-win32: modulehandle ");
    say(k32 ? "ok\n" : "FAIL\n");
    DWORD ev = GetEnvironmentVariableA("PATH", env, sizeof env);
    say("pe-win32: env ");
    say(ev > 0 && env[0] == 'C' ? "ok\n" : "FAIL\n");
    SYSTEM_INFO si;
    ZeroMemory(&si, sizeof si);
    GetSystemInfo(&si);
    say("pe-win32: systeminfo page=");
    say_num(si.dwPageSize);
    say(" arch=");
    say_num(si.wProcessorArchitecture);
    say("\n");

    /* --- files --------------------------------------------------------- */
    HANDLE hf = CreateFileA("C:/tmp/w32ext.txt", GENERIC_WRITE, 0, 0,
                            CREATE_ALWAYS, 0, 0);
    DWORD nw = 0;
    const char *payload = "hello-w32-604";
    BOOL wok = hf != INVALID_HANDLE_VALUE &&
               WriteFile(hf, payload, (DWORD)slen(payload), &nw, 0);
    if (hf != INVALID_HANDLE_VALUE)
        CloseHandle(hf);
    hf = CreateFileA("C:/tmp/w32ext.txt", GENERIC_READ, 0, 0,
                     OPEN_EXISTING, 0, 0);
    DWORD sz = hf != INVALID_HANDLE_VALUE ? GetFileSize(hf, 0) : 0;
    DWORD pos = hf != INVALID_HANDLE_VALUE ? SetFilePointer(hf, 6, 0, FILE_BEGIN) : 0xFFFFFFFF;
    char rd[32];
    ZeroMemory(rd, sizeof rd);
    DWORD nr = 0;
    BOOL rok = hf != INVALID_HANDLE_VALUE &&
               ReadFile(hf, rd, sizeof rd - 1, &nr, 0);
    if (hf != INVALID_HANDLE_VALUE)
        CloseHandle(hf);
    DWORD attr = GetFileAttributesA("C:/tmp/w32ext.txt");
    say("pe-win32: file write=");
    say(wok ? "ok" : "FAIL");
    say(" size=");
    say_num(sz);
    say(" seek=");
    say_num(pos);
    say(" read=");
    say(rok && pos == 6 && nr == 7 && rd[0] == 'w' && rd[6] == '4' ? "ok" : "FAIL");
    say(" attr=");
    say((attr & 0x80) ? "archive" : "FAIL");
    say("\n");

    BOOL mkok = CreateDirectoryA("C:/tmp/w32dir", 0) != 0;
    HANDLE hmv = CreateFileA("C:/tmp/w32dir/a.txt", GENERIC_WRITE, 0, 0,
                             CREATE_ALWAYS, 0, 0);
    if (hmv != INVALID_HANDLE_VALUE) CloseHandle(hmv);
    BOOL mvok = MoveFileA("C:/tmp/w32dir/a.txt", "C:/tmp/w32dir/b.txt") != 0;
    WIN32_FIND_DATAA fd;
    ZeroMemory(&fd, sizeof fd);
    HANDLE hfind = FindFirstFileA("C:/tmp/w32dir/*", &fd);
    int found = hfind != INVALID_HANDLE_VALUE && fd.cFileName[0] != '\0';
    if (hfind != INVALID_HANDLE_VALUE) FindClose(hfind);
    BOOL delok = DeleteFileA("C:/tmp/w32dir/b.txt") != 0;
    say("pe-win32: find ");
    say(found ? "ok" : "FAIL");
    say(" move=");
    say(mvok ? "ok" : "FAIL");
    say(" mkdir=");
    say(mkok ? "ok" : "FAIL");
    say(" delete=");
    say(delok ? "ok" : "FAIL");
    say("\n");

    char cwd[128], tmp[64];
    DWORD cn = GetCurrentDirectoryA(sizeof cwd, cwd);
    DWORD tn = GetTempPathA(sizeof tmp, tmp);
    say("pe-win32: cwd ");
    say(cn > 0 ? cwd : "(none)");
    say(" temp=");
    say(tn > 0 ? tmp : "(none)");
    say(" type=");
    say_num(GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)));
    say("\n");

    /* --- virtual memory and TLS ---------------------------------------- */
    unsigned char *vm = (unsigned char *)VirtualAlloc(0, 4096, MEM_COMMIT | MEM_RESERVE,
                                                      PAGE_READWRITE);
    int vm_zero = vm != 0 && vm[0] == 0 && vm[4095] == 0;
    int vm_wr = 0, vm_prot = 0, vm_ro = 0, vm_free = 0;
    if (vm) {
        vm[0] = 0x5A;
        vm[4095] = 0xA5;
        vm_wr = vm[0] == 0x5A && vm[4095] == 0xA5;
        DWORD oldp = 0;
        vm_prot = VirtualProtect(vm, 4096, PAGE_READONLY, &oldp) != 0 &&
                  oldp == PAGE_READWRITE && vm[0] == 0x5A;
        g_ro_page = vm;
        g_ro_faults = 0;
        HANDLE hv = AddVectoredExceptionHandler(1, RoVeh);
        if (vm_prot) {
            vm[0] = 0x77;            /* read-only: this store must fault */
            vm_ro = g_ro_faults == 1 && vm[0] == 0x77;
        }
        if (hv) RemoveVectoredExceptionHandler(hv);
        g_ro_page = 0;
        vm_free = VirtualFree(vm, 0, MEM_RELEASE) != 0;
    }
    int vmok = vm_zero && vm_wr && vm_prot && vm_ro && vm_free;
    say("pe-win32: memmap write=");
    say(vm_wr ? "ok" : "FAIL");
    say(" protect=");
    say(vm_prot ? "ok" : "FAIL");
    say(" ro_refused=");
    say(vm_ro ? "ok" : "FAIL");
    say(" free=");
    say(vm_free ? "ok" : "FAIL");
    say("\n");
    unsigned char *lm = (unsigned char *)LocalAlloc(LMEM_ZEROINIT, 64);
    int lmok = lm != 0 && lm[0] == 0;
    if (lm) lm[0] = 7;
    if (lm) LocalFree(lm);
    DWORD tls = TlsAlloc();
    TlsSetValue(tls, (LPVOID)0x1234);
    int tlsok = tls != TLS_OUT_OF_INDEXES && TlsGetValue(tls) == (LPVOID)0x1234;
    TlsFree(tls);
    say("pe-win32: vmem ");
    say(vmok ? "ok" : "FAIL");
    say(" local=");
    say(lmok ? "ok" : "FAIL");
    say(" tls=");
    say(tlsok ? "ok" : "FAIL");
    say("\n");

    /* --- strings and wide characters ----------------------------------- */
    char s1[32];
    lstrcpyA(s1, "WindClone");
    int strok = lstrlenA(s1) == 9 && lstrcmpA(s1, "WindClone") == 0 &&
                lstrcmpiA(s1, "windclone") == 0;
    WCHAR wide[32];
    int wc = MultiByteToWideChar(CP_UTF8, 0, "PE wide", -1, wide, 32);
    char back[32];
    int bc = WideCharToMultiByte(CP_UTF8, 0, wide, -1, back, sizeof back, 0, 0);
    int wideok = wc == 8 && bc == 8 && back[0] == 'P' && back[6] == 'e';
    say("pe-win32: strings ");
    say(strok ? "ok" : "FAIL");
    say(" wide=");
    say(wideok ? "ok\n" : "FAIL\n");
    DWORD ww = 0;
    WCHAR wmsg[16] = { 'w', 'i', 'd', 'e', '-', 'o', 'k', '\r', '\n' };
    WriteConsoleW(hout, wmsg, 9, &ww, 0);

    /* --- clocks and timers --------------------------------------------- */
    LARGE_INTEGER fq, c1, c2;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&c1);
    Sleep(20);
    QueryPerformanceCounter(&c2);
    SYSTEMTIME st;
    ZeroMemory(&st, sizeof st);
    GetSystemTime(&st);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    DWORD t0 = timeGetTime();
    say("pe-win32: clocks freq=");
    say_num((unsigned)(fq.QuadPart / 1000000));
    say(" advance=");
    say(c2.QuadPart > c1.QuadPart ? "ok" : "FAIL");
    say(" year=");
    say_num(st.wYear);
    say(" tick=");
    say_num((unsigned)(GetTickCount64() > 0));
    say(" timegettime=");
    say_num(t0 > 0);
    say("\n");
    (void)ft;

    /* --- winmm joystick ------------------------------------------------ */
    JOYINFOEX ji;
    ZeroMemory(&ji, sizeof ji);
    MMRESULT jr = joyGetPosEx(JOYSTICKID1, &ji);
    say("pe-win32: joy numdevs=");
    say_num(joyGetNumDevs());
    say(" pos=");
    say_num((unsigned)jr);
    say("\n");

    /* --- window, cursor, capture, timer -------------------------------- */
    WNDCLASSA wcls;
    ZeroMemory(&wcls, sizeof wcls);
    wcls.lpfnWndProc = WndProc;
    wcls.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wcls.lpszClassName = "Win32ExtClass";
    RegisterClassA(&wcls);
    g_hwnd = CreateWindowExA(0, "Win32ExtClass", "Win32 Ext PE",
                             WS_OVERLAPPEDWINDOW, 40, 40, 300, 190,
                             0, 0, (HINSTANCE)0, 0);
    if (g_hwnd == 0) {
        say("pe-win32: window FAIL\n");
        return 1;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    HDC wdc = GetDC(g_hwnd);
    ReleaseDC(g_hwnd, wdc);
    POINT cp;
    GetCursorPos(&cp);
    int curx = cp.x, cury = cp.y;
    SetCursorPos(curx, cury);
    ShowCursor(FALSE);
    ShowCursor(TRUE);
    HWND oldcap = SetCapture(g_hwnd);
    ReleaseCapture();
    SetWindowTextA(g_hwnd, "Win32 Ext PE");
    char title[64];
    GetWindowTextA(g_hwnd, title, sizeof title);
    HWND fg = GetForegroundWindow();
    int metr = GetSystemMetrics(SM_CXSCREEN);
    int key = (GetAsyncKeyState('A') & 0x8000) ? 1 : 0;
    say("pe-win32: window rect=");
    say_num((unsigned)(wr.right - wr.left));
    say("x");
    say_num((unsigned)(wr.bottom - wr.top));
    say(" text=");
    say(slen(title) == 12 ? "ok" : "FAIL");
    say(" cursor=");
    say((cp.x == curx && cp.y == cury) ? "ok" : "FAIL");
    say(" capture=");
    say(oldcap == 0 ? "ok" : "FAIL");
    say(" metrics=");
    say_num((unsigned)metr);
    say(" focus=");
    say(fg ? "ok" : "idle");
    say(" keya=");
    say_num((unsigned)key);
    say("\n");
    (void)wdc;

    SetTimer(g_hwnd, 0, 40, 0);
    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0)
        DispatchMessageA(&msg);
    say("pe-win32: timer hits=");
    say_num((unsigned)g_timer_hits);
    say("\n");

    say("pe-win32: done\n");
    return 0;
}
