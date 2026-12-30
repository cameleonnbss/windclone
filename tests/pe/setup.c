/* WindClone — Setup.exe: a Windows-style installer example (v0.1.778).
 *
 * Setup.exe is a real PE32+ GUI program built with mingw-w64 against the
 * WindClone Win32 runtime. It installs the Tetris game the way winget does on
 * the native side, but entirely with Win32 file calls:
 *   - copies /apps/Tetris.exe to /bin/tetris.exe (the writable system disk;
 *     /bin is "Program Files" in the Windows view) with CreateFileA, ReadFile,
 *     WriteFile and FlushFileBuffers, then reads it back to check the size and
 *     the MZ signature;
 *   - writes its uninstall entry into /var/lib/winget/installed.db (the same
 *     line format winget reads: `tetris 1.0 bin/tetris.exe`), keeping the
 *     other packages, so `winget list` shows it and `winget uninstall tetris`
 *     removes the file and the record;
 *   - removes any `app=tetris` / `app=tetris.exe` line from /uninstalled.ini
 *     so the Settings Applications panel and the Start menu show the app
 *     again (both scan /bin and hide what that file lists).
 * A small window ("Setup - Tetris") shows the steps; it closes on Enter/Esc,
 * on the close button, or by itself after 8 s.
 *
 * Serial log lines (`pe-setup: ...`) are what tests/test-pe-seh.py reads.
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

int WINAPI WinMainCRTStartup(void);

/* One absolute pointer keeps a .reloc directory in the image. */
void *setup_reloc_anchor = (void *)&WinMainCRTStartup;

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
static HWND g_hwnd;
static int g_quit;

#define WIN_W 460
#define WIN_H 230
#define MAX_LINES 14
static char g_lines[MAX_LINES][96];
static int g_nlines;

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

static void line_add(const char *s)
{
    if (g_nlines >= MAX_LINES)
        return;
    int i = 0;
    while (s[i] && i < 95) {
        g_lines[g_nlines][i] = s[i];
        i++;
    }
    g_lines[g_nlines][i] = '\0';
    g_nlines++;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(dc, &rc, CreateSolidBrush(RGB(12, 32, 72)));
        for (int i = 0; i < g_nlines; i++)
            TextOutA(dc, 16, 14 + i * 19, g_lines[i], slen(g_lines[i]));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == 0x0D || wp == 0x1B || wp == 0x7B) {
            g_quit = 1;
            PostQuitMessage(0);
        }
        return 0;
    case WM_CLOSE:
        g_quit = 1;
        PostQuitMessage(0);
        return 0;
    case WM_DESTROY:
        g_quit = 1;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* Whole-file read into buf; returns the byte count or -1. */
static long read_file(const char *path, unsigned char *buf, long cap)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    DWORD size = GetFileSize(h, 0);
    if (size == (DWORD)-1 || (long)size > cap) {
        CloseHandle(h);
        return -1;
    }
    long got = 0;
    while (got < (long)size) {
        DWORD want = (DWORD)(size - (DWORD)got);
        if (want > 32768)
            want = 32768;
        DWORD r = 0;
        if (!ReadFile(h, buf + got, want, &r, 0) || r == 0)
            break;
        got += (long)r;
    }
    CloseHandle(h);
    return got == (long)size ? got : -1;
}

/* Whole-file write; flushes before closing. Returns 0 or -1. */
static int write_file(const char *path, const unsigned char *buf, long len)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    long off = 0;
    int ok = 1;
    while (off < len) {
        DWORD want = (DWORD)(len - off);
        if (want > 32768)
            want = 32768;
        DWORD w = 0;
        if (!WriteFile(h, buf + off, want, &w, 0) || w == 0) {
            ok = 0;
            break;
        }
        off += (long)w;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    return ok && off == len ? 0 : -1;
}

/* Lines whose first token is `word` (exact, followed by blank or end). */
static int line_is_word(const char *s, int l, const char *word)
{
    int wl = slen(word);
    if (l < wl)
        return 0;
    for (int i = 0; i < wl; i++)
        if (s[i] != word[i])
            return 0;
    return l == wl || s[wl] == ' ' || s[wl] == '\t';
}

static int line_is(const char *s, int l, const char *whole)
{
    int wl = slen(whole);
    if (l != wl)
        return 0;
    for (int i = 0; i < wl; i++)
        if (s[i] != whole[i])
            return 0;
    return 1;
}

static unsigned char g_copy[262144];
static unsigned char g_in[8192];
static unsigned char g_outbuf[8192];

static int g_failed;

static void fail_step(const char *step, DWORD err)
{
    g_failed = 1;
    line_add("Installation failed.");
    say("pe-setup: FAIL ");
    say(step);
    say(" err=");
    say_dec((long long)err);
    say("\r\n");
    UpdateWindow(g_hwnd);
}

static void hold_window(void)
{
    unsigned long long t0 = GetTickCount64();
    int last_redraw = 0;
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
        int el = (int)(GetTickCount64() - t0);
        if (el >= 8000)
            break;
        if (el - last_redraw >= 250) {
            last_redraw = el;
            UpdateWindow(g_hwnd);
        }
        Sleep(20);
    }
}

int WINAPI WinMainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-setup: start\r\n");

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszClassName = "SetupClass";
    RegisterClassA(&wc);
    g_hwnd = CreateWindowExA(0, "SetupClass", "Setup - Tetris",
                             WS_OVERLAPPEDWINDOW, 90, 70, WIN_W, WIN_H,
                             0, 0, (HINSTANCE)0, 0);
    if (g_hwnd == 0) {
        say("pe-setup: FAIL window err=");
        say_dec((long long)GetLastError());
        say("\r\n");
        return 1;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    say("pe-setup: window ");
    say_dec(WIN_W);
    say("x");
    say_dec(WIN_H);
    say("\r\n");
    line_add("WindClone Setup - Tetris 1.0");
    line_add("");

    /* 1) Copy the application from the boot medium to the system disk. */
    long size = read_file("C:/apps/Tetris.exe", g_copy, (long)sizeof g_copy);
    if (size <= 0)
        size = read_file("/apps/Tetris.exe", g_copy, (long)sizeof g_copy);
    if (size <= 0) {
        fail_step("read source", GetLastError());
        hold_window();
        return 1;
    }
    line_add("Copying /apps/Tetris.exe -> /Program Files/tetris.exe");
    UpdateWindow(g_hwnd);
    /* C:/Program Files is /bin (Program Files in Explorer), see win32.c. */
    if (write_file("C:/Program Files/tetris.exe", g_copy, size) != 0) {
        fail_step("write /Program Files/tetris.exe", GetLastError());
        hold_window();
        return 1;
    }
    {
        long back = read_file("C:/Program Files/tetris.exe", g_copy, (long)sizeof g_copy);
        if (back != size || g_copy[0] != 'M' || g_copy[1] != 'Z') {
            fail_step("verify /Program Files/tetris.exe", 0);
            hold_window();
            return 1;
        }
    }
    say("pe-setup: copy /apps/Tetris.exe -> /Program Files/tetris.exe bytes=");
    say_dec(size);
    say("\r\n");

    /* 2) Write the uninstall entry winget reads (installed.db). */
    line_add("Uninstall entry: tetris 1.0 bin/tetris.exe");
    UpdateWindow(g_hwnd);
    {
        long n = read_file("C:/var/lib/winget/installed.db", g_in,
                           (long)sizeof g_in - 1);
        long outn = 0;
        if (n > 0) {
            long i = 0;
            while (i < n) {
                long j = i;
                while (j < n && g_in[j] != '\n')
                    j++;
                long l = j - i;
                if (l > 0 && g_in[i + l - 1] == '\r')
                    l--;
                if (l > 0 && !line_is_word((const char *)g_in + i, (int)l, "tetris")) {
                    if (outn + l + 1 < (long)sizeof g_outbuf) {
                        memcpy(g_outbuf + outn, g_in + i, (size_t)l);
                        outn += l;
                        g_outbuf[outn++] = '\n';
                    }
                }
                i = (j < n) ? j + 1 : n;
            }
        }
        const char *entry = "tetris 1.0 bin/tetris.exe\n";
        for (int k = 0; entry[k] && outn < (long)sizeof g_outbuf - 1; k++)
            g_outbuf[outn++] = (unsigned char)entry[k];
        if (write_file("C:/var/lib/winget/installed.db", g_outbuf, outn) != 0) {
            fail_step("write installed.db", GetLastError());
            hold_window();
            return 1;
        }
    }
    say("pe-setup: uninstall entry tetris 1.0 file=bin/tetris.exe\r\n");

    /* 3) Clear any old uninstall mark so the app shows up again. */
    {
        long n = read_file("C:/uninstalled.ini", g_in, (long)sizeof g_in - 1);
        if (n > 0) {
            long outn = 0;
            int dropped = 0;
            long i = 0;
            while (i < n) {
                long j = i;
                while (j < n && g_in[j] != '\n')
                    j++;
                long l = j - i;
                if (l > 0 && g_in[i + l - 1] == '\r')
                    l--;
                if (l > 0 && (line_is((const char *)g_in + i, (int)l, "app=tetris") ||
                              line_is((const char *)g_in + i, (int)l, "app=tetris.exe"))) {
                    dropped = 1;
                } else if (l > 0 && outn + l + 1 < (long)sizeof g_outbuf) {
                    memcpy(g_outbuf + outn, g_in + i, (size_t)l);
                    outn += l;
                    g_outbuf[outn++] = '\n';
                }
                i = (j < n) ? j + 1 : n;
            }
            if (dropped && write_file("C:/uninstalled.ini", g_outbuf, outn) != 0) {
                fail_step("write uninstalled.ini", GetLastError());
                hold_window();
                return 1;
            }
        }
    }

    /* 4) Desktop shortcut (/Bureau is the desktop; desktop.c opens .lnk). */
    {
        const char *lnk = "/bin/tetris.exe\n";
        long ll = 0;
        while (lnk[ll])
            ll++;
        line_add("Desktop shortcut: /Bureau/Tetris.lnk");
        UpdateWindow(g_hwnd);
        if (write_file("C:/Bureau/Tetris.lnk", (const unsigned char *)lnk, ll) != 0) {
            fail_step("write /Bureau/Tetris.lnk", GetLastError());
            hold_window();
            return 1;
        }
        say("pe-setup: shortcut /Bureau/Tetris.lnk -> /bin/tetris.exe\r\n");
    }

    line_add("Installed: tetris 1.0");
    line_add("");
    line_add("Enter or Esc : close");
    say("pe-setup: installed tetris 1.0\r\n");
    say("pe-setup: OK setup\r\n");
    UpdateWindow(g_hwnd);
    hold_window();
    say("pe-setup: exit\r\n");
    (void)g_failed;
    return 0;
}
