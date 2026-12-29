/* WindClone — jeux et compatibilite .exe example (v0.1.764).
 *
 * Console PE32+ program that exercises the 0.1.764 additions with the real
 * Win32/UCRT runtime:
 *   - qsort and bsearch through upcalls into the program's own comparator;
 *   - _stat64 on a directory and on a file (type and real size);
 *   - GetEnvironmentStringsA / FreeEnvironmentStringsA with the shell session
 *     environment (WCENVTEST=compat is set before the run);
 *   - CreatePipe with WriteFile/ReadFile on the two anonymous pipe ends;
 *   - _popen/_pclose in read mode ("echo ...") and in write mode (cat > file);
 *   - CreateFileMappingA/MapViewOfFile/UnmapViewOfFile on a named section:
 *     run with "writer" first, then with "reader" in another process;
 *   - CreateDIBSection + GDI drawing (FillRect, SetPixel, LineTo, Rectangle,
 *     TextOutA, GetPixel) directly on the DIB surface selected in a memory DC.
 *
 * Every check writes one `pe-compat: ...` line on the console, read by
 * tools/tests/test-pe.py on the serial log.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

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

/* mingw's windows.h maps GetEnvironmentStringsA to GetEnvironmentStrings (no
 * A); our DLL exports the A names, so declare them directly. */
#undef GetEnvironmentStringsA
#undef GetEnvironmentStrings
#undef FreeEnvironmentStringsA
#undef FreeEnvironmentStrings
extern __declspec(dllimport) char *WINAPI GetEnvironmentStringsA(void);
extern __declspec(dllimport) BOOL WINAPI FreeEnvironmentStringsA(char *);

/* UCRT entry points imported from win32.dll (not in the mingw headers we use). */
extern void __cdecl qsort(void *base, size_t num, size_t width,
                          int (__cdecl *cmp)(const void *, const void *));
extern void *__cdecl bsearch(const void *key, const void *base, size_t num,
                             size_t width,
                             int (__cdecl *cmp)(const void *, const void *));
extern void *__cdecl _popen(const char *cmd, const char *mode);
extern int __cdecl _pclose(void *stream);
extern int __cdecl _fileno(void *stream);
extern int __cdecl _read(int fd, void *buf, unsigned count);
extern int __cdecl _write(int fd, const void *buf, unsigned count);
struct wc_stat64 {
    unsigned dev;
    unsigned short ino;
    unsigned short mode;
    short nlink;
    short pad;
    long long size;
    long long atime, mtime, ctime;
};
extern int __cdecl _stat64(const char *path, struct wc_stat64 *st);

/* Absolute pointer in .data: forces a DIR64 relocation section. */
const char *compat_tag = "pe-compat: start\n";

static HANDLE hout;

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

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* Which mode was requested on the command line ("writer" or "reader"). */
static const char *cmd_arg(const char *cmd)
{
    if (!cmd)
        return "";
    while (*cmd && *cmd != ' ')
        cmd++;
    while (*cmd == ' ')
        cmd++;
    return cmd;
}

static int has_word(const char *s, const char *w)
{
    size_t n = slen(w);
    while (*s) {
        while (*s == ' ') s++;
        size_t k = 0;
        while (s[k] && s[k] != ' ')
            k++;
        if (k == n && memcmp(s, w, n) == 0)
            return 1;
        while (*s && *s != ' ')
            s++;
    }
    return 0;
}

/* --- qsort / bsearch --------------------------------------------------- */
static int __cdecl cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static void test_sort(void)
{
    int arr[9] = { 42, -7, 19, 0, 3, 99, 12, 3, -50 };
    qsort(arr, 9, sizeof arr[0], cmp_int);
    int sorted = 1;
    for (int i = 1; i < 9; i++)
        if (arr[i - 1] > arr[i])
            sorted = 0;
    say("pe-compat: qsort ");
    say((sorted && arr[0] == -50 && arr[8] == 99) ? "ok\n" : "FAIL\n");

    int key = 19;
    int *found = (int *)bsearch(&key, arr, 9, sizeof arr[0], cmp_int);
    key = 77;
    int *missing = (int *)bsearch(&key, arr, 9, sizeof arr[0], cmp_int);
    say("pe-compat: bsearch ");
    say((found != 0 && *found == 19 && missing == 0) ? "ok\n" : "FAIL\n");
}

/* --- _stat64 ----------------------------------------------------------- */
static void test_stat(void)
{
    struct wc_stat64 sd, sf;
    int dr = _stat64("/tmp", &sd);
    say("pe-compat: stat dir ");
    say((dr == 0 && (sd.mode & 0x4000) != 0) ? "ok\n" : "FAIL\n");

    HANDLE h = CreateFileA("/tmp/compat_stat.txt", GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, 0, 0);
    DWORD w = 0;
    if (h != INVALID_HANDLE_VALUE) {
        WriteFile(h, "stat-0123456789", 15, &w, 0);
        CloseHandle(h);
    }
    int fr = _stat64("/tmp/compat_stat.txt", &sf);
    say("pe-compat: stat file ");
    if (fr == 0 && (sf.mode & 0x4000) == 0 && sf.size == 15) {
        say("ok size=");
        say_num((unsigned)sf.size);
        say("\n");
    } else {
        say("FAIL\n");
    }
}

/* --- environment strings ----------------------------------------------- */
static void test_env(void)
{
    char *env = GetEnvironmentStringsA();
    int found = 0, count = 0;
    if (env) {
        for (char *p = env; *p; ) {
            if (streq(p, "WCENVTEST=compat"))
                found = 1;
            count++;
            p += slen(p) + 1;
        }
    }
    FreeEnvironmentStringsA(env);
    say("pe-compat: envstrings ");
    if (found && count >= 2) {
        say("ok entries=");
        say_num((unsigned)count);
        say("\n");
    } else {
        say("FAIL\n");
    }
}

/* --- CreatePipe -------------------------------------------------------- */
static void test_pipe(void)
{
    HANDLE hr = INVALID_HANDLE_VALUE, hw = INVALID_HANDLE_VALUE;
    int ok = 0;
    if (CreatePipe(&hr, &hw, 0, 0)) {
        DWORD w = 0, r = 0;
        const char *msg = "pipe-data-764";
        char buf[64];
        if (WriteFile(hw, msg, 13, &w, 0) && w == 13 &&
            ReadFile(hr, buf, 63, &r, 0) && r == 13 &&
            memcmp(buf, msg, 13) == 0)
            ok = 1;
        CloseHandle(hw);
        CloseHandle(hr);
    }
    say("pe-compat: createpipe ");
    say(ok ? "ok\n" : "FAIL\n");
}

/* --- _popen / _pclose -------------------------------------------------- */
static void test_popen(void)
{
    /* mode "r": child stdout is captured into the pipe. */
    void *f = _popen("echo popen-ro-764", "r");
    int okr = 0;
    if (f) {
        int fd = _fileno(f);
        char buf[128];
        int n = _read(fd, buf, sizeof buf - 1);
        int rc = _pclose(f);
        if (n > 0) {
            buf[n] = '\0';
            if (n >= 13 && memcmp(buf, "popen-ro-764", 12) == 0)
                okr = 1;
            say("pe-compat: popen read got '");
            /* strip trailing newline for a single log line */
            for (int i = 0; i < n; i++)
                if (buf[i] == '\n' || buf[i] == '\r')
                    buf[i] = ' ';
            say(buf);
            say("' rc=");
            say_num((unsigned)(rc & 0xFF));
            say("\n");
        }
        (void)rc;
    }
    say("pe-compat: popen read ");
    say(okr ? "ok\n" : "FAIL\n");

    /* mode "w": data written to the pipe is fed to the child's stdin. */
    f = _popen("cat > /tmp/compat_popen_w.txt", "w");
    int okw = 0;
    if (f) {
        int fd = _fileno(f);
        int n = _write(fd, "popen-wr-764\n", 13);
        int rc = _pclose(f);
        HANDLE h = CreateFileA("/tmp/compat_popen_w.txt", GENERIC_READ,
                               FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (h != INVALID_HANDLE_VALUE) {
            char buf[64];
            DWORD r = 0;
            if (ReadFile(h, buf, sizeof buf - 1, &r, 0) && r >= 6) {
                buf[r] = '\0';
                if (memcmp(buf, "popen-wr-764", 12) == 0)
                    okw = 1;
                say("pe-compat: popen write file '");
                for (DWORD i = 0; i < r; i++)
                    if (buf[i] == '\n' || buf[i] == '\r')
                        buf[i] = ' ';
                say(buf);
                say("'\n");
            }
            CloseHandle(h);
        }
        if (!okw) {
            say("pe-compat: popen write debug n=");
            say_num((unsigned)(n & 0xFF));
            say(" rc=");
            say_num((unsigned)(rc & 0xFF));
            say("\n");
        }
        (void)n;
    }
    say("pe-compat: popen write ");
    say(okw ? "ok\n" : "FAIL\n");
}

/* --- shared memory (CreateFileMappingA / MapViewOfFile) ---------------- */
static void test_shm(const char *arg)
{
    const char *name = "WC_COMPAT_SHARE_764";
    if (has_word(arg, "writer")) {
        HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE,
                                       0, 4096, name);
        int ok = 0;
        if (hm) {
            char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0,
                                               4096);
            if (view) {
                const char *msg = "shared-0.1.764";
                memcpy(view, msg, 15);
                if (memcmp(view, msg, 15) == 0)
                    ok = 1;
                UnmapViewOfFile(view);
            } else {
                say("pe-compat: shm map failed err=");
                say_num(GetLastError());
                say("\n");
            }
        } else {
            say("pe-compat: shm create failed err=");
            say_num(GetLastError());
            say("\n");
        }
        say("pe-compat: shm write ");
        say(ok ? "ok\n" : "FAIL\n");
    } else if (has_word(arg, "reader")) {
        HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE,
                                       0, 4096, name);
        int ok = 0;
        if (hm) {
            char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0,
                                               4096);
            if (view) {
                if (memcmp(view, "shared-0.1.764", 15) == 0)
                    ok = 1;
                say("pe-compat: shm read data '");
                for (int i = 0; i < 15; i++)
                    if (view[i] >= 32 && view[i] < 127) {
                        char c[2] = { view[i], 0 };
                        say(c);
                    }
                say("'\n");
                UnmapViewOfFile(view);
            }
        }
        say("pe-compat: shm read ");
        say(ok ? "ok\n" : "FAIL\n");
    }
}

/* --- CreateDIBSection + GDI drawing on the DIB surface ----------------- */
static void test_dib(void)
{
    HDC screen = GetDC(0);
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = 48;
    bmi.bmiHeader.biHeight = -32;   /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 24;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = 0;
    HBITMAP hbm = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits,
                                   0, 0);
    HDC mem = CreateCompatibleDC(screen);
    int ok = 0;
    if (hbm && mem && bits) {
        SelectObject(mem, hbm);

        HBRUSH br = CreateSolidBrush(RGB(10, 20, 30));
        RECT rc = { 0, 0, 16, 16 };
        FillRect(mem, &rc, br);
        COLORREF c1 = GetPixel(mem, 4, 4);

        SetPixel(mem, 20, 5, RGB(255, 0, 0));
        COLORREF c2 = GetPixel(mem, 20, 5);

        HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 255, 0));
        SelectObject(mem, pen);
        MoveToEx(mem, 1, 30, 0);
        LineTo(mem, 20, 30);
        COLORREF c3 = GetPixel(mem, 10, 30);

        HBRUSH br2 = CreateSolidBrush(RGB(0, 0, 255));
        SelectObject(mem, br2);
        Rectangle(mem, 24, 2, 40, 14);
        COLORREF c4 = GetPixel(mem, 32, 8);

        SetTextColor(mem, RGB(255, 255, 255));
        SetBkMode(mem, TRANSPARENT);
        TextOutA(mem, 2, 18, "WC", 2);
        /* at least one glyph pixel of 'W' must be lit */
        int lit = 0;
        for (int y = 18; y < 26; y++)
            for (int x = 2; x < 10; x++)
                if ((GetPixel(mem, x, y) & 0xFFFFFF) == RGB(255, 255, 255))
                    lit++;

        if ((c1 & 0xFFFFFF) == RGB(10, 20, 30) &&
            (c2 & 0xFFFFFF) == RGB(255, 0, 0) &&
            (c3 & 0xFFFFFF) == RGB(0, 255, 0) &&
            (c4 & 0xFFFFFF) == RGB(0, 0, 255) && lit > 0)
            ok = 1;
        say("pe-compat: dib draw lit=");
        say_num((unsigned)lit);
        say("\n");
        SelectObject(screen, pen);
        DeleteObject(pen);
        DeleteObject(br);
        DeleteObject(br2);
        DeleteDC(mem);
    }
    if (hbm)
        DeleteObject(hbm);
    if (screen)
        ReleaseDC(0, screen);
    say("pe-compat: dib surface ");
    say(ok ? "ok\n" : "FAIL\n");
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(compat_tag);

    const char *arg = cmd_arg(GetCommandLineA());
    if (has_word(arg, "writer"))
        say("pe-compat: mode writer\n");
    else if (has_word(arg, "reader"))
        say("pe-compat: mode reader\n");

    test_sort();
    test_stat();
    test_env();
    test_pipe();
    test_popen();
    test_shm(arg);
    test_dib();

    say("pe-compat: done\n");
    ExitProcess(0);
}
