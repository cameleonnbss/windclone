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
#include <commctrl.h>
#include <commdlg.h>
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

/* mingw's windows.h maps GetEnvironmentStringsA to GetEnvironmentStrings (no
 * A); our DLL exports the A names, so declare them directly. */
#undef GetEnvironmentStringsA
#undef GetEnvironmentStrings
#undef FreeEnvironmentStringsA
#undef FreeEnvironmentStrings
extern __declspec(dllimport) char *WINAPI GetEnvironmentStringsA(void);
extern __declspec(dllimport) BOOL WINAPI FreeEnvironmentStringsA(char *);
#undef CreateWindowA
extern __declspec(dllimport) HWND WINAPI CreateWindowA(LPCSTR, LPCSTR, DWORD,
    int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);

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
        /* v0.1.830: the writer exited after unmapping, so its last handle is
         * gone and the named section is released. OpenFileMappingA must then
         * fail with ERROR_FILE_NOT_FOUND; a fresh section starts zeroed. */
        int released = 0;
        SetLastError(0);
        HANDLE old = OpenFileMappingA(FILE_MAP_READ, FALSE, name);
        if (old) {
            CloseHandle(old);
            say("pe-compat: shm released err=0 FAIL\n");
        } else {
            DWORD err = GetLastError();
            say("pe-compat: shm released err=");
            say_num(err);
            if (err == 2) {
                say(" ok\n");
                released = 1;
            } else {
                say(" FAIL\n");
            }
        }
        int fresh = 0;
        HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE,
                                       0, 4096, name);
        int ok = 0;
        if (hm) {
            char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0,
                                               4096);
            if (view) {
                fresh = 1;
                for (int i = 0; i < 64; i++)
                    if (view[i] != 0)
                        fresh = 0;
                say("pe-compat: shm fresh zero ");
                say(fresh ? "ok\n" : "FAIL\n");
                UnmapViewOfFile(view);
                if (released && fresh)
                    ok = 1;
            }
            CloseHandle(hm);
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

/* --- 0.1.768 : file-backed CreateFileMappingA with a real offset ------- */
static void test_filemap_write(void)
{
    HANDLE h = CreateFileA("/tmp/compat_map.bin", GENERIC_READ | GENERIC_WRITE,
                           0, 0, CREATE_ALWAYS, 0, 0);
    int ok = 0;
    if (h != INVALID_HANDLE_VALUE) {
        static char page[4096];
        DWORD w = 0;
        for (int p = 0; p < 3; p++) {
            char fill = (char)('A' + p);
            for (int i = 0; i < 4096; i++)
                page[i] = fill;
            if (p == 1) {
                const char *tag = "PAGE1-ORIGINAL-768";
                for (int i = 0; tag[i]; i++)
                    page[i] = tag[i];
            }
            WriteFile(h, page, 4096, &w, 0);
        }
        HANDLE hm = CreateFileMappingA(h, 0, PAGE_READWRITE, 0, 0, 0);
        if (hm) {
            char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                               4096, 4096);
            if (view) {
                say("pe-compat: filemap writer view '");
                for (int i = 0; i < 18; i++) {
                    char c[2] = { view[i], 0 };
                    say(c);
                }
                say("'\n");
                if (memcmp(view, "PAGE1-ORIGINAL-768", 18) == 0) {
                    const char *nw = "WRITTEN-AT-4096";
                    memcpy(view, nw, 16);
                    if (memcmp(view, nw, 16) == 0)
                        ok = 1;
                }
                UnmapViewOfFile(view);
            } else {
                say("pe-compat: filemap writer map failed err=");
                say_num(GetLastError());
                say("\n");
            }
            CloseHandle(hm);
        } else {
            say("pe-compat: filemap writer create failed err=");
            say_num(GetLastError());
            say("\n");
        }
        CloseHandle(h);
    }
    say("pe-compat: filemap write ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_filemap_read(void)
{
    HANDLE h = CreateFileA("/tmp/compat_map.bin", GENERIC_READ | GENERIC_WRITE,
                           0, 0, OPEN_EXISTING, 0, 0);
    int ok = 0, bad = 0;
    if (h != INVALID_HANDLE_VALUE) {
        HANDLE hm = CreateFileMappingA(h, 0, PAGE_READWRITE, 0, 0, 0);
        if (hm) {
            char *v1 = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                             4096, 4096);
            if (v1) {
                say("pe-compat: filemap reader offset 4096 '");
                for (int i = 0; i < 16; i++) {
                    char c[2] = { v1[i], 0 };
                    say(c);
                }
                say("'\n");
                if (memcmp(v1, "WRITTEN-AT-4096", 16) == 0 && v1[100] == 'B')
                    ok = 1;
                UnmapViewOfFile(v1);
            }
            char *v2 = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                             8192, 4096);
            if (v2) {
                if (v2[0] == 'C' && v2[4095] == 'C')
                    ok = ok && 1;
                else
                    ok = 0;
                UnmapViewOfFile(v2);
            } else {
                ok = 0;
            }
            char *vbad = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                               100, 4096);
            if (vbad == 0 && GetLastError() == 87)
                bad = 1;
            CloseHandle(hm);
        }
        CloseHandle(h);
    }
    say("pe-compat: filemap bad offset ");
    say(bad ? "ok\n" : "FAIL\n");
    say("pe-compat: filemap read ");
    say(ok ? "ok\n" : "FAIL\n");
}

/* --- 0.1.781 : named file-backed mapping across two processes ---------- */
static void test_filemap_named_write(void)
{
    HANDLE h = CreateFileA("/tmp/compat_named.bin", GENERIC_READ | GENERIC_WRITE,
                           0, 0, CREATE_ALWAYS, 0, 0);
    int ok = 0;
    if (h != INVALID_HANDLE_VALUE) {
        static char page[4096];
        DWORD w = 0;
        for (int p = 0; p < 3; p++) {
            char fill = (char)('A' + p);
            for (int i = 0; i < 4096; i++)
                page[i] = fill;
            WriteFile(h, page, 4096, &w, 0);
        }
        HANDLE hm = CreateFileMappingA(h, 0, PAGE_READWRITE, 0, 0,
                                       "WC_FILEMAP_NAMED_781");
        if (hm) {
            char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                               4096, 4096);
            if (view) {
                say("pe-compat: filemap named writer offset 4096 '");
                for (int i = 0; i < 18; i++) {
                    char c[2] = { view[i], 0 };
                    say(c);
                }
                say("'\n");
                const char *nw = "NAMED-WRITTEN-4096";
                memcpy(view, nw, 18);
                if (memcmp(view, nw, 18) == 0)
                    ok = 1;
                UnmapViewOfFile(view);
            } else {
                say("pe-compat: filemap named writer map failed err=");
                say_num(GetLastError());
                say("\n");
            }
            CloseHandle(hm);
        } else {
            say("pe-compat: filemap named writer create failed err=");
            say_num(GetLastError());
            say("\n");
        }
        CloseHandle(h);
    }
    say("pe-compat: filemap named write ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_filemap_named_read(void)
{
    /* v0.1.830: the writer closed its mapping and file handles, so the named
     * section is released. Reopen the file itself and map it again with the
     * same name: the bytes flushed at Unmap/CloseHandle are on disk. */
    SetLastError(0);
    HANDLE old = OpenFileMappingA(FILE_MAP_READ, FALSE, "WC_FILEMAP_NAMED_781");
    if (old) {
        CloseHandle(old);
        say("pe-compat: filemap named released FAIL\n");
    } else {
        DWORD err = GetLastError();
        say("pe-compat: filemap named released ");
        say(err == 2 ? "ok\n" : "FAIL\n");
    }
    HANDLE fh = CreateFileA("/tmp/compat_named.bin", GENERIC_READ | GENERIC_WRITE,
                            0, 0, OPEN_EXISTING, 0, 0);
    HANDLE hm = INVALID_HANDLE_VALUE;
    if (fh != INVALID_HANDLE_VALUE)
        hm = CreateFileMappingA(fh, 0, PAGE_READWRITE, 0, 0,
                                "WC_FILEMAP_NAMED_781");
    int ok = 0;
    if (hm) {
        char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0,
                                           4096, 4096);
        if (view) {
            say("pe-compat: filemap named reader offset 4096 '");
            for (int i = 0; i < 18; i++) {
                char c[2] = { view[i], 0 };
                say(c);
            }
            say("'\n");
            if (memcmp(view, "NAMED-WRITTEN-4096", 18) == 0 && view[100] == 'B')
                ok = 1;
            UnmapViewOfFile(view);
        } else {
            say("pe-compat: filemap named reader map failed err=");
            say_num(GetLastError());
            say("\n");
        }
        CloseHandle(hm);
    } else {
        say("pe-compat: filemap named reader create failed err=");
        say_num(GetLastError());
        say("\n");
    }
    if (hm != INVALID_HANDLE_VALUE)
        CloseHandle(hm);
    if (fh != INVALID_HANDLE_VALUE)
        CloseHandle(fh);
    say("pe-compat: filemap named read ");
    say(ok ? "ok\n" : "FAIL\n");
}

/* --- 0.1.781 : APIs W (repertoires, attributs, heures) ------------------ */
static void test_wideops(void)
{
    int tok = 0, wok = 0, fok = 0;
    SYSTEMTIME st;
    FILETIME ft;
    ZeroMemory(&st, sizeof st);
    ZeroMemory(&ft, sizeof ft);
    st.wYear = 2024; st.wMonth = 1; st.wDay = 2;
    st.wHour = 3; st.wMinute = 4; st.wSecond = 5; st.wMilliseconds = 0;
    if (SystemTimeToFileTime(&st, &ft)) {
        SYSTEMTIME rt;
        ZeroMemory(&rt, sizeof rt);
        if (FileTimeToSystemTime(&ft, &rt) &&
            rt.wYear == 2024 && rt.wMonth == 1 && rt.wDay == 2 &&
            rt.wDayOfWeek == 2 && rt.wHour == 3 && rt.wMinute == 4 &&
            rt.wSecond == 5)
            tok = 1;
    }
    WCHAR buf[128];
    ZeroMemory(buf, sizeof buf);
    DWORD n = GetTempPathW(128, buf);
    if (n == 5 && buf[0] == '/' && buf[1] == 't' && buf[2] == 'm' &&
        buf[3] == 'p' && buf[4] == '/') {
        /* SetCurrentDirectoryW + GetCurrentDirectoryW round trip */
        DWORD sr = (DWORD)SetCurrentDirectoryW(L"/tmp");
        DWORD gn = (DWORD)GetCurrentDirectoryW(128, buf);
        say("pe-compat: wideops dirw set="); say_num(sr);
        say(" len="); say_num(gn);
        say(" c0="); say_num(buf[0]); say(" c1="); say_num(buf[1]);
        say(" c2="); say_num(buf[2]); say(" c3="); say_num(buf[3]);
        say("\n");
        if (sr && gn == 4 &&
            buf[0] == '/' && buf[1] == 't' && buf[2] == 'm' && buf[3] == 'p')
            wok = 1;
    }
    DWORD mlen = GetModuleFileNameW(0, buf, 128);
    if (mlen > 0) {
        int ok = 1;
        CreateDirectoryW(L"/tmp/compat_w", 0);
        HANDLE h = CreateFileW(L"/tmp/compat_w/f.txt", GENERIC_WRITE, 0, 0,
                               CREATE_ALWAYS, 0, 0);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        else
            ok = 0;
        DWORD da = GetFileAttributesW(L"/tmp/compat_w");
        DWORD fa = GetFileAttributesW(L"/tmp/compat_w/f.txt");
        if (da != 0x10 || fa == 0xFFFFFFFF || !(fa & 0x20))
            ok = 0;
        if (!DeleteFileW(L"/tmp/compat_w/f.txt"))
            ok = 0;
        if (GetFileAttributesW(L"/tmp/compat_w/f.txt") != 0xFFFFFFFF)
            ok = 0;
        RemoveDirectoryA("/tmp/compat_w");
        SetCurrentDirectoryA("/");
        if (ok) fok = 1;
    }
    say("pe-compat: wideops time=");
    say(tok ? "ok" : "FAIL");
    say(" dir=");
    say(wok ? "ok" : "FAIL");
    say(" files=");
    say(fok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: wideops ");
    say((tok && wok && fok) ? "ok\n" : "FAIL\n");
}

/* --- 0.1.768 : dates, attributs, recherche, copie, noms, GDI surface ---- */
static LRESULT CALLBACK compat_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

static FILETIME unix_ft(ULONGLONG sec)
{
    ULONGLONG ticks = (sec + 11644473600ULL) * 10000000ULL;
    FILETIME ft;
    ft.dwLowDateTime = (DWORD)ticks;
    ft.dwHighDateTime = (DWORD)(ticks >> 32);
    return ft;
}

static void test_fileops(void)
{
    int ok = 1;
    CreateDirectoryA("/tmp/compat_ops", 0);
    const char *names[3] = { "alpha.txt", "beta.txt", "gamma.log" };
    const char *contents[3] = { "alpha-compat-768", "beta-768", "gamma-768" };
    for (int i = 0; i < 3; i++) {
        char path[64];
        const char *pre = "/tmp/compat_ops/";
        int o = 0;
        while (pre[o]) { path[o] = pre[o]; o++; }
        for (int k = 0; names[i][k]; k++) path[o++] = names[i][k];
        path[o] = 0;
        HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
        DWORD w = 0;
        if (h == INVALID_HANDLE_VALUE) ok = 0;
        else {
            unsigned n = slen(contents[i]);
            WriteFile(h, contents[i], n, &w, 0);
            CloseHandle(h);
        }
    }

    /* wildcard search */
    WIN32_FIND_DATAA fd;
    ZeroMemory(&fd, sizeof fd);
    HANDLE hf = FindFirstFileA("/tmp/compat_ops/*.txt", &fd);
    int found_alpha = 0, found_beta = 0, found_gamma = 0, fcount = 0;
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            fcount++;
            if (streq(fd.cFileName, "alpha.txt")) {
                found_alpha++;
                if (fd.nFileSizeLow != slen(contents[0]) ||
                    (fd.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) == 0 ||
                    (fd.ftLastWriteTime.dwLowDateTime == 0 &&
                     fd.ftLastWriteTime.dwHighDateTime == 0))
                    ok = 0;
            } else if (streq(fd.cFileName, "beta.txt")) {
                found_beta++;
            } else if (streq(fd.cFileName, "gamma.log")) {
                found_gamma++;
            }
            ZeroMemory(&fd, sizeof fd);
        } while (FindNextFileA(hf, &fd));
        FindClose(hf);
    }
    if (fcount != 2 || found_alpha != 1 || found_beta != 1 || found_gamma != 0)
        ok = 0;
    say("pe-compat: find wildcard=");
    say_num((unsigned)fcount);
    say("\n");

    /* attributes and dates */
    WIN32_FILE_ATTRIBUTE_DATA fad;
    ZeroMemory(&fad, sizeof fad);
    int gae = GetFileAttributesExA("/tmp/compat_ops/alpha.txt",
                                    GetFileExInfoStandard, &fad) != 0;
    if (!gae || (fad.dwFileAttributes & FILE_ATTRIBUTE_ARCHIVE) == 0 ||
        fad.nFileSizeLow != slen(contents[0]))
        ok = 0;

    HANDLE ha = CreateFileA("/tmp/compat_ops/alpha.txt", GENERIC_READ | GENERIC_WRITE,
                            0, 0, OPEN_EXISTING, 0, 0);
    FILETIME ftw, ftnew;
    ZeroMemory(&ftw, sizeof ftw);
    int gft = 0, sft = 0, tick_ok = 0;
    if (ha != INVALID_HANDLE_VALUE) {
        gft = GetFileTime(ha, 0, 0, &ftw) != 0 &&
              (ftw.dwLowDateTime != 0 || ftw.dwHighDateTime != 0);
        FILETIME want = unix_ft(1704164645ULL);  /* 2024-01-02 03:04:05 UTC */
        sft = SetFileTime(ha, 0, 0, &want) != 0;
        ZeroMemory(&ftnew, sizeof ftnew);
        if (GetFileTime(ha, 0, 0, &ftnew) != 0 &&
            ftnew.dwLowDateTime == want.dwLowDateTime &&
            ftnew.dwHighDateTime == want.dwHighDateTime)
            tick_ok = 1;
        CloseHandle(ha);
    }
    if (!gft || !sft || !tick_ok)
        ok = 0;
    say("pe-compat: file time=");
    say(tick_ok ? "ok\n" : "FAIL\n");

    int ro1 = SetFileAttributesA("/tmp/compat_ops/beta.txt",
                                 FILE_ATTRIBUTE_READONLY) != 0;
    DWORD attr_ro = GetFileAttributesA("/tmp/compat_ops/beta.txt");
    int ro2 = SetFileAttributesA("/tmp/compat_ops/beta.txt",
                                 FILE_ATTRIBUTE_NORMAL) != 0;
    DWORD attr_norm = GetFileAttributesA("/tmp/compat_ops/beta.txt");
    if (!ro1 || !ro2 || (attr_ro & FILE_ATTRIBUTE_READONLY) == 0 ||
        (attr_norm & FILE_ATTRIBUTE_READONLY) != 0)
        ok = 0;
    say("pe-compat: file attrs=");
    say((ro1 && ro2 && (attr_ro & 1) && !(attr_norm & 1)) ? "ok\n" : "FAIL\n");

    /* copy, move with replace, full path, temp file, remove dir */
    int cp1 = CopyFileA("/tmp/compat_ops/alpha.txt",
                        "/tmp/compat_ops/copy.txt", TRUE) != 0;
    int cpdup = CopyFileA("/tmp/compat_ops/alpha.txt",
                          "/tmp/compat_ops/copy.txt", TRUE) == 0;
    int cp2 = CopyFileA("/tmp/compat_ops/alpha.txt",
                        "/tmp/compat_ops/copy2.txt", FALSE) != 0;
    int mv1 = MoveFileExA("/tmp/compat_ops/copy2.txt",
                          "/tmp/compat_ops/moved.txt", 0) != 0;
    int mv2 = MoveFileExA("/tmp/compat_ops/moved.txt",
                          "/tmp/compat_ops/copy.txt",
                          MOVEFILE_REPLACE_EXISTING) != 0;
    if (!cp1 || !cpdup || !cp2 || !mv1 || !mv2)
        ok = 0;
    say("pe-compat: copy move=");
    say((cp1 && cpdup && cp2 && mv1 && mv2) ? "ok\n" : "FAIL\n");

    char full[128];
    char *part = 0;
    DWORD flen = GetFullPathNameA("/tmp/compat_ops/../compat_ops/alpha.txt",
                                  sizeof full, full, &part);
    int full_ok = flen > 0 && streq(full, "/tmp/compat_ops/alpha.txt") &&
                  part != 0 && streq(part, "alpha.txt");
    if (!full_ok)
        ok = 0;
    say("pe-compat: fullpath '");
    say(full);
    say("' ");
    say(full_ok ? "ok\n" : "FAIL\n");

    char tmpname[128];
    tmpname[0] = 0;
    UINT tu = GetTempFileNameA("/tmp", "wct", 0, tmpname);
    int tmp_ok = 0;
    if (tu != 0 && tmpname[0]) {
        HANDLE th = CreateFileA(tmpname, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
        if (th != INVALID_HANDLE_VALUE) {
            tmp_ok = 1;
            CloseHandle(th);
            DeleteFileA(tmpname);
        }
    }
    if (!tmp_ok)
        ok = 0;
    say("pe-compat: tempfile ");
    say(tmp_ok ? "ok\n" : "FAIL\n");

    DeleteFileA("/tmp/compat_ops/alpha.txt");
    DeleteFileA("/tmp/compat_ops/beta.txt");
    DeleteFileA("/tmp/compat_ops/gamma.log");
    DeleteFileA("/tmp/compat_ops/copy.txt");
    int rd = RemoveDirectoryA("/tmp/compat_ops") != 0;
    if (!rd)
        ok = 0;
    say("pe-compat: rmdir ");
    say(rd ? "ok\n" : "FAIL\n");

    /* offscreen compatible bitmap + DrawEdge + system colors */
    HDC screen = GetDC(0);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP hb = CreateCompatibleBitmap(screen, 32, 24);
    int gdi_ok = 0;
    if (hb && mem) {
        SelectObject(mem, hb);
        HBRUSH br = CreateSolidBrush(RGB(1, 2, 3));
        RECT rc = { 0, 0, 32, 24 };
        FillRect(mem, &rc, br);
        SetPixel(mem, 10, 10, RGB(250, 0, 0));
        RECT er = { 2, 2, 22, 18 };
        DrawEdge(mem, &er, EDGE_RAISED, BF_RECT);
        COLORREF bg = GetPixel(mem, 5, 5) & 0xFFFFFF;
        COLORREF red = GetPixel(mem, 10, 10) & 0xFFFFFF;
        COLORREF edge = GetPixel(mem, 2, 2) & 0xFFFFFF;
        COLORREF face = GetSysColor(COLOR_BTNFACE) & 0xFFFFFF;
        HBRUSH sb = GetSysColorBrush(COLOR_BTNFACE);
        if (bg == RGB(1, 2, 3) && red == RGB(250, 0, 0) &&
            edge != RGB(1, 2, 3) && face == 0xF0F0F0 && sb != 0)
            gdi_ok = 1;
        DeleteObject(br);
        DeleteDC(mem);
    }
    if (screen)
        ReleaseDC(0, screen);
    if (!gdi_ok)
        ok = 0;
    say("pe-compat: gdi bitmap=");
    say(gdi_ok ? "ok\n" : "FAIL\n");

    say("pe-compat: fileops ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_wincreate(void)
{
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = compat_wndproc;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "CompatCreateCls";
    RegisterClassA(&wc);
    HWND h = CreateWindowA("CompatCreateCls", "Compat CreateWindowA",
                           WS_OVERLAPPEDWINDOW, 20, 20, 320, 200,
                           0, 0, 0, 0);
    say("pe-compat: CreateWindowA ");
    say(h != 0 ? "ok\n" : "FAIL\n");
}

/* --- 0.1.811 : real registry store, threads, timezone, GDI pens/fonts, heap -- */
static void test_reg_write(void)
{
    HKEY hk = 0;
    DWORD disp = 0;
    LONG r = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\WindCloneLot",
                             0, 0, 0, KEY_ALL_ACCESS, 0, &hk, &disp);
    int ok = (r == 0 && hk != 0 && disp == 1);
    const char *name = "WindClone Registry 0.1.811";
    DWORD num = 801;
    if (ok && RegSetValueExA(hk, "Name", 0, REG_SZ, (const BYTE *)name,
                             (DWORD)(slen(name) + 1)) != 0)
        ok = 0;
    if (ok && RegSetValueExA(hk, "Number", 0, REG_DWORD,
                             (const BYTE *)&num, sizeof num) != 0)
        ok = 0;
    if (ok) {
        WCHAR wname[] = L"Bonjour registre";
        if (RegSetValueExW(hk, L"Wide", 0, REG_SZ, (const BYTE *)wname,
                           (DWORD)(sizeof wname)) != 0)
            ok = 0;
    }
    HKEY sub = 0;
    if (ok) {
        DWORD d2 = 0;
        if (RegCreateKeyExA(hk, "Sub", 0, 0, 0, KEY_ALL_ACCESS, 0, &sub, &d2) != 0 ||
            d2 != 1 || sub == 0)
            ok = 0;
        else
            RegCloseKey(sub);
    }
    if (hk) RegCloseKey(hk);
    say("pe-compat: registry write=");
    say(ok ? "ok\n" : "FAIL\n");
    say("pe-compat: registry write ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_reg_read(void)
{
    HKEY hk = 0;
    int ok = 1;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\WindCloneLot",
                      0, KEY_READ, &hk) != 0 || hk == 0)
        ok = 0;
    if (ok) {
        char buf[128];
        DWORD sz = sizeof buf;
        DWORD ty = 0;
        ZeroMemory(buf, sizeof buf);
        if (RegQueryValueExA(hk, "Name", 0, &ty, (BYTE *)buf, &sz) != 0 ||
            ty != REG_SZ || !streq(buf, "WindClone Registry 0.1.811"))
            ok = 0;
        DWORD num = 0;
        sz = sizeof num;
        ty = 0;
        if (RegQueryValueExA(hk, "Number", 0, &ty, (BYTE *)&num, &sz) != 0 ||
            ty != REG_DWORD || num != 801)
            ok = 0;
        WCHAR wbuf[64];
        ZeroMemory(wbuf, sizeof wbuf);
        sz = sizeof wbuf;
        ty = 0;
        if (RegQueryValueExW(hk, L"Wide", 0, &ty, (BYTE *)wbuf, &sz) != 0 ||
            ty != REG_SZ || wbuf[0] != 'B' || wbuf[1] != 'o' || wbuf[6] != 'r')
            ok = 0;
        /* a missing value must report ERROR_FILE_NOT_FOUND */
        sz = sizeof buf;
        if (RegQueryValueExA(hk, "Missing", 0, 0, (BYTE *)buf, &sz) != 2)
            ok = 0;
        /* small buffer must report ERROR_MORE_DATA and the needed size */
        sz = 4;
        if (RegQueryValueExA(hk, "Name", 0, 0, (BYTE *)buf, &sz) != 234 ||
            sz < 20)
            ok = 0;
        /* enumerate child keys: only "Sub" */
        char ename[64];
        DWORD cch = sizeof ename;
        ZeroMemory(ename, sizeof ename);
        if (RegEnumKeyExA(hk, 0, ename, &cch, 0, 0, 0, 0) != 0 ||
            !streq(ename, "Sub"))
            ok = 0;
        cch = sizeof ename;
        if (RegEnumKeyExA(hk, 1, ename, &cch, 0, 0, 0, 0) != 259)
            ok = 0;
        sz = sizeof buf;
        if (RegDeleteValueA(hk, "Name") != 0 ||
            RegQueryValueExA(hk, "Name", 0, 0, (BYTE *)buf, &sz) != 2)
            ok = 0;
        if (RegDeleteKeyA(hk, "Sub") != 0)
            ok = 0;
        RegCloseKey(hk);
        if (RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\WindCloneLot") != 0)
            ok = 0;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\WindCloneLot",
                          0, KEY_READ, &hk) != 2)
            ok = 0;
    }
    say("pe-compat: registry read=");
    say(ok ? "ok\n" : "FAIL\n");
    say("pe-compat: registry read ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_api801(void)
{
    int tok = 0, zok = 0, fok = 0, pok = 0, hok = 0;
    if (SetThreadPriority(GetCurrentThread(), -2))
        tok = (GetThreadPriority(GetCurrentThread()) == -2);
    SetThreadPriority(GetCurrentThread(), 0);
    if (GetThreadPriority(GetCurrentThread()) == 0)
        tok = tok && 1;

    TIME_ZONE_INFORMATION tz;
    ZeroMemory(&tz, sizeof tz);
    if (GetTimeZoneInformation(&tz) == 0 && tz.Bias == 0 &&
        tz.StandardName[0] == 'C' && tz.StandardName[1] == 'o')
        zok = 1;

    HFONT f = CreateFontA(-20, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Segoe UI");
    if (((ULONG_PTR)f & 0xFF000000ULL) == 0x04000000ULL &&
        (((ULONG_PTR)f >> 8) & 0xFF) == 20)
        fok = 1;

    LOGBRUSH lb;
    lb.lbStyle = BS_SOLID;
    lb.lbColor = RGB(10, 20, 30);
    lb.lbHatch = 0;
    HPEN pen = ExtCreatePen(PS_SOLID, 2, &lb, 0, 0);
    if (((ULONG_PTR)pen & 0xFF000000ULL) == 0x02000000ULL)
        pok = 1;

    HANDLE hp = GetProcessHeap();
    void *block = hp ? HeapAlloc(hp, 0, 24) : 0;
    if (block != 0) {
        SIZE_T sz = HeapSize(hp, 0, block);
        if (sz >= 24) {
            void *grown = HeapReAlloc(hp, 0, block, 64);
            if (grown != 0) {
                SIZE_T gsz = HeapSize(hp, 0, grown);
                if (gsz >= 64 && HeapFree(hp, 0, grown))
                    hok = 1;
            } else {
                HeapFree(hp, 0, block);
            }
        } else {
            HeapFree(hp, 0, block);
        }
    }

    say("pe-compat: api801 thread=");
    say(tok ? "ok" : "FAIL");
    say(" tz=");
    say(zok ? "ok" : "FAIL");
    say(" font=");
    say(fok ? "ok" : "FAIL");
    say(" pen=");
    say(pok ? "ok" : "FAIL");
    say(" heap=");
    say(hok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: api801 ");
    say((tok && zok && fok && pok && hok) ? "ok\n" : "FAIL\n");
}

/* --- 0.1.811 : ReadFile/WriteFile with OVERLAPPED offsets, incl. > 4 GiB -- */
static void test_overlap(void)
{
    int ok16 = 0, okread = 0, okhigh = 0, oksize = 0, okhighread = 0;
    HANDLE h = CreateFileA("/tmp/compat_overlap.bin",
                           GENERIC_READ | GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0, r = 0;
        OVERLAPPED ov;
        ZeroMemory(&ov, sizeof ov);
        if (WriteFile(h, "LOW0", 4, &w, 0) && w == 4) {
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 16;
            if (WriteFile(h, "MID16", 5, &w, &ov) && w == 5)
                ok16 = 1;
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 16;
            char buf[16];
            ZeroMemory(buf, sizeof buf);
            if (ReadFile(h, buf, 5, &r, &ov) && r == 5 &&
                memcmp(buf, "MID16", 5) == 0)
                okread = 1;
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 0;
            ZeroMemory(buf, sizeof buf);
            if (!(ReadFile(h, buf, 4, &r, &ov) && r == 4 &&
                  memcmp(buf, "LOW0", 4) == 0))
                okread = 0;
            /* OffsetHigh = 1: a write at 0x100000010 must not wrap to 0x10. */
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 16;
            ov.OffsetHigh = 1;
            w = 99;
            BOOL hw = WriteFile(h, "HIGH", 4, &w, &ov);
            if (!hw || w == 0)
                okhigh = 1;
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 16;
            ov.OffsetHigh = 1;
            r = 99;
            BOOL hr = ReadFile(h, buf, 4, &r, &ov);
            if (!hr || r == 0)
                okhighread = 1;
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 16;
            ZeroMemory(buf, sizeof buf);
            if (ReadFile(h, buf, 5, &r, &ov) && r == 5 &&
                memcmp(buf, "MID16", 5) == 0 &&
                okhigh && okhighread)
                okhigh = 1;
            else
                okhigh = 0;
            LARGE_INTEGER sz;
            sz.QuadPart = 0;
            if (GetFileSizeEx(h, &sz) && sz.QuadPart == 21)
                oksize = 1;
        }
        CloseHandle(h);
        DeleteFileA("/tmp/compat_overlap.bin");
    }
    say("pe-compat: overlap16=");
    say((ok16 && okread) ? "ok" : "FAIL");
    say(" high64=");
    say(okhigh ? "ok" : "FAIL");
    say(" size=");
    say(oksize ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: overlap ");
    say((ok16 && okread && okhigh && oksize) ? "ok\n" : "FAIL\n");
}

/* --- 0.1.854 : async OVERLAPPED completion and offsets -------------------- */
static void test_asyncio(void)
{
    int okerr = 0, okpend = 0, okwait = 0, okeof = 0, okov2 = 0, okpos = 0;
    int okhi = 0, okbig = 0, okgap = 0;
    HANDLE ev = CreateEventA(0, TRUE, FALSE, 0);
    HANDLE h = CreateFileA("/tmp/compat_async.bin", GENERIC_READ | GENERIC_WRITE,
                           0, 0, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, 0);
    if (h != INVALID_HANDLE_VALUE && ev != 0) {
        DWORD w = 0, r = 0, n = 0;
        char buf[32];
        OVERLAPPED ov, ov2;
        ZeroMemory(&ov, sizeof ov);
        /* NULL OVERLAPPED on an overlapped handle is refused (error 87). */
        if (!WriteFile(h, "x", 1, &w, 0) && GetLastError() == 87)
            okerr = 1;
        /* Async write at offset 8: FALSE / ERROR_IO_PENDING, Offset kept. */
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 8;
        ov.hEvent = ev;
        BOOL wr = WriteFile(h, "ASYNC8", 6, &w, &ov);
        DWORD we = GetLastError();
        if (!wr && we == 997 && ov.Offset == 8 && w == 0)
            okpend = 1;
        /* GetOverlappedResult without waiting reports incomplete (996) or
         * already done with 6 bytes; Offset is still 8. */
        n = 0xDEAD;
        BOOL g0 = GetOverlappedResult(h, &ov, &n, FALSE);
        DWORD ge = GetLastError();
        int inc_ok = (!g0 && ge == 996) || (g0 && n == 6);
        if (WaitForSingleObject(ev, 2000) == WAIT_OBJECT_0 &&
            GetOverlappedResult(h, &ov, &n, TRUE) && n == 6 &&
            ov.Offset == 8 && ov.InternalHigh == 6 &&
            ov.Internal == 0 && inc_ok)
            okwait = 1;
        /* Read at offset 8 waits for its completion and returns ASYNC8. */
        ResetEvent(ev);
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 8;
        ov.hEvent = ev;
        BOOL rr = ReadFile(h, buf, 6, &r, &ov);
        DWORD re = GetLastError();
        if (!rr && re == 997 && ov.Offset == 8 &&
            GetOverlappedResult(h, &ov, &r, TRUE) && r == 6 &&
            memcmp(buf, "ASYNC8", 6) == 0 && ov.Offset == 8)
            okwait = okwait && 1;
        else
            okwait = 0;
        /* Read past end of file: completion succeeds with 0 bytes. */
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 100;
        r = 99;
        rr = ReadFile(h, buf, 6, &r, &ov);
        if (!rr && GetLastError() == 997 && ov.Offset == 100 &&
            GetOverlappedResult(h, &ov, &r, TRUE) && r == 0 && ov.Offset == 100)
            okeof = 1;
        /* Two operations pending at once keep their own offsets. */
        ResetEvent(ev);
        ZeroMemory(&ov, sizeof ov);
        ZeroMemory(&ov2, sizeof ov2);
        ov.Offset = 0;
        ov.hEvent = ev;
        ov2.Offset = 8;
        ov2.hEvent = ev;
        BOOL p1 = WriteFile(h, "Z", 1, &w, &ov);
        BOOL p2 = ReadFile(h, buf, 6, &r, &ov2);
        if (!p1 && !p2 && ov.Offset == 0 && ov2.Offset == 8 &&
            GetOverlappedResult(h, &ov, &w, TRUE) && w == 1 &&
            GetOverlappedResult(h, &ov2, &r, TRUE) && r == 6 &&
            memcmp(buf, "ASYNC8", 6) == 0 && ov.Offset == 0 && ov2.Offset == 8) {
            ZeroMemory(&ov2, sizeof ov2);
            r = 99;
            if (!ReadFile(h, buf, 1, &r, &ov2) && ov2.Offset == 0 &&
                GetOverlappedResult(h, &ov2, &r, TRUE) && r == 1 && buf[0] == 'Z')
                okov2 = 1;
        }
        /* v0.1.868: a non-zero 64-bit offset past the end of the file is
         * refused before queueing (ERROR_INVALID_PARAMETER, 87) and the
         * Offset/OffsetHigh fields are not touched. */
        ZeroMemory(&ov2, sizeof ov2);
        ov2.Offset = 0;
        ov2.OffsetHigh = 1;
        r = 55;
        if (!ReadFile(h, buf, 4, &r, &ov2) && GetLastError() == 87 &&
            ov2.Offset == 0 && ov2.OffsetHigh == 1)
            okhi = 1;
        /* v0.1.868: async write at a non-zero offset 4096 extends the file
         * with a zero-filled gap; async read at 4096 returns the bytes and
         * a read in the gap (4094) returns two zero bytes. */
        ResetEvent(ev);
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 4096;
        ov.hEvent = ev;
        w = 0;
        if (!WriteFile(h, "TAIL4096", 8, &w, &ov) &&
            GetLastError() == 997 && ov.Offset == 4096 && w == 0 &&
            GetOverlappedResult(h, &ov, &w, TRUE) && w == 8 &&
            ov.Offset == 4096 && ov.InternalHigh == 8 && ov.Internal == 0) {
            ResetEvent(ev);
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 4096;
            ov.hEvent = ev;
            r = 0;
            if (!ReadFile(h, buf, 8, &r, &ov) && GetLastError() == 997 &&
                GetOverlappedResult(h, &ov, &r, TRUE) && r == 8 &&
                memcmp(buf, "TAIL4096", 8) == 0 && ov.Offset == 4096)
                okbig = 1;
            ResetEvent(ev);
            ZeroMemory(&ov, sizeof ov);
            ov.Offset = 4094;
            ov.hEvent = ev;
            r = 0;
            if (!ReadFile(h, buf, 2, &r, &ov) && GetLastError() == 997 &&
                GetOverlappedResult(h, &ov, &r, TRUE) && r == 2 &&
                buf[0] == 0 && buf[1] == 0 && ov.Offset == 4094)
                okgap = 1;
        }
        /* Positioned write on a normal handle keeps its file position. */
        HANDLE hp = CreateFileA("/tmp/compat_async.bin",
                                GENERIC_READ | GENERIC_WRITE, 0, 0,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
        if (hp != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER zero;
            OVERLAPPED ovp;
            zero.QuadPart = 0;
            SetFilePointerEx(hp, zero, 0, FILE_BEGIN);
            ZeroMemory(&ovp, sizeof ovp);
            ovp.Offset = 4;
            w = 0;
            if (WriteFile(hp, "AT4", 3, &w, &ovp) && w == 3 &&
                ReadFile(hp, buf, 1, &r, 0) && r == 1 && buf[0] == 'Z')
                okpos = 1;
            CloseHandle(hp);
        }
        CloseHandle(h);
        DeleteFileA("/tmp/compat_async.bin");
    }
    say("pe-compat: async null=");
    say(okerr ? "ok" : "FAIL");
    say(" pending=");
    say(okpend ? "ok" : "FAIL");
    say(" completion=");
    say(okwait ? "ok" : "FAIL");
    say(" eof=");
    say(okeof ? "ok" : "FAIL");
    say(" overlap2=");
    say(okov2 ? "ok" : "FAIL");
    say(" pos=");
    say(okpos ? "ok" : "FAIL");
    say(" high87=");
    say(okhi ? "ok" : "FAIL");
    say(" at4096=");
    say(okbig ? "ok" : "FAIL");
    say(" gap=");
    say(okgap ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: asyncio ");
    say((okerr && okpend && okwait && okeof && okov2 && okpos &&
         okhi && okbig && okgap) ? "ok\n" : "FAIL\n");
}

/* --- 0.1.854 : previously stubbed Win32 APIs ------------------------------ */
static LONG CALLBACK fake_vch(EXCEPTION_POINTERS *p)
{
    (void)p;
    return 0;
}

static void test_stubs(void)
{
    int okiocp = 0, oklock = 0, okinfo = 0, okflush = 0, okdll = 0, okvch = 0;
    int oknotify = 0, okpeek = 0;
    /* Real IOCP queue: post two entries, dequeue them, then timeout. */
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, 0, 0, 0);
    if (port != 0) {
        uint8_t ents[64];
        ULONG cnt = 99;
        BOOL p1 = PostQueuedCompletionStatus(port, 11, 0x111, (LPOVERLAPPED)0x1234);
        BOOL p2 = PostQueuedCompletionStatus(port, 22, 0x222, (LPOVERLAPPED)0x5678);
        BOOL g = GetQueuedCompletionStatusEx(port, (LPOVERLAPPED_ENTRY)ents, 4,
                                             &cnt, 0, FALSE);
        uint64_t k0 = 0, o0 = 0, k1 = 0, o1 = 0;
        uint32_t b0 = 0, b1 = 0;
        memcpy(&k0, ents + 0, 8);
        memcpy(&o0, ents + 8, 8);
        memcpy(&b0, ents + 24, 4);
        memcpy(&k1, ents + 32, 8);
        memcpy(&o1, ents + 40, 8);
        memcpy(&b1, ents + 56, 4);
        ULONG cnt2 = 99;
        BOOL g2 = GetQueuedCompletionStatusEx(port, (LPOVERLAPPED_ENTRY)ents, 4,
                                              &cnt2, 0, FALSE);
        if (p1 && p2 && g && cnt == 2 && k0 == 0x111 && b0 == 11 &&
            o0 == 0x1234 && k1 == 0x222 && b1 == 22 && o1 == 0x5678 &&
            !g2 && GetLastError() == 258 && cnt2 == 0)
            okiocp = 1;
        CloseHandle(port);
    }
    /* Cooperative file locks: overlap on another handle fails with 33. */
    HANDLE la = CreateFileA("/tmp/compat_lock.bin", GENERIC_READ | GENERIC_WRITE,
                            0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    HANDLE lb = CreateFileA("/tmp/compat_lock.bin", GENERIC_READ | GENERIC_WRITE,
                            0, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (la != INVALID_HANDLE_VALUE && lb != INVALID_HANDLE_VALUE) {
        OVERLAPPED ov;
        DWORD w = 0;
        WriteFile(la, "hello", 5, &w, 0);
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 0;
        BOOL a1 = LockFileEx(la, LOCKFILE_EXCLUSIVE_LOCK, 0, 10, 0, &ov);
        BOOL b1 = LockFileEx(lb, LOCKFILE_EXCLUSIVE_LOCK, 0, 5, 0, &ov);
        DWORD be = GetLastError();
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 20;
        BOOL b2 = LockFileEx(lb, LOCKFILE_EXCLUSIVE_LOCK, 0, 5, 0, &ov);
        ZeroMemory(&ov, sizeof ov);
        ov.Offset = 0;
        BOOL u1 = UnlockFileEx(la, 0, 10, 0, &ov);
        ov.Offset = 20;
        BOOL u2 = UnlockFileEx(lb, 0, 5, 0, &ov);
        if (a1 && !b1 && be == 33 && b2 && u1 && u2)
            oklock = 1;
        /* GetFileInformationByHandleEx: basic, standard and name info. */
        uint8_t info[320];
        ZeroMemory(info, sizeof info);
        BOOL f0 = GetFileInformationByHandleEx(la, 0, info, 40);
        uint32_t attr = 0;
        memcpy(&attr, info + 32, 4);
        ZeroMemory(info, sizeof info);
        BOOL f1 = GetFileInformationByHandleEx(la, 1, info, 24);
        uint64_t eof = 0;
        memcpy(&eof, info + 8, 8);
        ZeroMemory(info, sizeof info);
        BOOL f2 = GetFileInformationByHandleEx(la, 2, info, sizeof info);
        uint32_t nlen = 0;
        memcpy(&nlen, info, 4);
        if (f0 && attr == 0x80 && f1 && eof == 5 && f2 &&
            nlen == 20 * 2 && info[4] == '/' && info[5] == 0)
            okinfo = 1;
        if (!GetFileInformationByHandleEx(la, 1, info, 4) && GetLastError() == 24)
            okinfo = okinfo && 1;
        else
            okinfo = 0;
        if (SetFileCompletionNotificationModes(la, 3))
            oknotify = 1;
        CloseHandle(lb);
        CloseHandle(la);
        DeleteFileA("/tmp/compat_lock.bin");
    }
    /* FlushViewOfFile writes the mapped pages to the file before unmap. */
    HANDLE fh = CreateFileA("/tmp/compat_flush.bin", GENERIC_READ | GENERIC_WRITE,
                            0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (fh != INVALID_HANDLE_VALUE) {
        DWORD w = 0, r = 0;
        char buf[16];
        WriteFile(fh, "ORIGINAL", 8, &w, 0);
        HANDLE map = CreateFileMappingA(fh, 0, PAGE_READWRITE, 0, 4096, 0);
        if (map != 0) {
            char *view = (char *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
            if (view != 0) {
                memcpy(view, "FLUSHED!", 8);
                BOOL fl = FlushViewOfFile(view, 4096);
                HANDLE rd = CreateFileA("/tmp/compat_flush.bin", GENERIC_READ, 0, 0,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
                if (fl && rd != INVALID_HANDLE_VALUE &&
                    ReadFile(rd, buf, 8, &r, 0) && r == 8 &&
                    memcmp(buf, "FLUSHED!", 8) == 0)
                    okflush = 1;
                if (rd != INVALID_HANDLE_VALUE)
                    CloseHandle(rd);
                UnmapViewOfFile(view);
            }
            CloseHandle(map);
        }
        CloseHandle(fh);
        DeleteFileA("/tmp/compat_flush.bin");
    }
    /* AddDllDirectory returns a real cookie; continue handlers register. */
    if (AddDllDirectory(L"/tmp") != 0)
        okdll = 1;
    uint32_t hid = 0;
    {
        void *v = AddVectoredContinueHandler(1, fake_vch);
        if (v != 0) {
            hid = (uint32_t)(uintptr_t)v;
            if (RemoveVectoredExceptionHandler((void *)(uintptr_t)hid) == 1)
                okvch = 1;
        }
    }
    /* v0.1.868: PeekNamedPipe reports buffered bytes without consuming. */
    {
        HANDLE pr = 0, pw = 0;
        if (CreatePipe(&pr, &pw, 0, 0)) {
            DWORD w = 0, got = 99, avail = 99, left = 99;
            char b[16];
            if (WriteFile(pw, "PEEK-782", 8, &w, 0) && w == 8) {
                ZeroMemory(b, sizeof b);
                BOOL p1 = PeekNamedPipe(pr, b, 3, &got, &avail, &left);
                int ok1 = p1 && got == 3 && avail == 8 && left == 0 &&
                          memcmp(b, "PEE", 3) == 0;
                got = 99; avail = 99; left = 99;
                ZeroMemory(b, sizeof b);
                BOOL p2 = PeekNamedPipe(pr, b, 16, &got, &avail, &left);
                int ok2 = p2 && got == 8 && avail == 8 && left == 0 &&
                          memcmp(b, "PEEK-782", 8) == 0;
                DWORD rd = 0;
                int ok3 = ReadFile(pr, b, 8, &rd, 0) && rd == 8 &&
                          memcmp(b, "PEEK-782", 8) == 0;
                got = 99; avail = 99;
                int ok4 = PeekNamedPipe(pr, b, 8, &got, &avail, &left) &&
                          got == 0 && avail == 0;
                int ok5 = !PeekNamedPipe(pw, b, 8, &got, &avail, &left) &&
                          GetLastError() == 6;
                if (ok1 && ok2 && ok3 && ok4 && ok5)
                    okpeek = 1;
            }
            CloseHandle(pr);
            CloseHandle(pw);
        }
    }
    say("pe-compat: stubs iocp=");
    say(okiocp ? "ok" : "FAIL");
    say(" lock=");
    say(oklock ? "ok" : "FAIL");
    say(" info=");
    say(okinfo ? "ok" : "FAIL");
    say(" flush=");
    say(okflush ? "ok" : "FAIL");
    say(" dll=");
    say(okdll ? "ok" : "FAIL");
    say(" vch=");
    say(okvch ? "ok" : "FAIL");
    say(" notify=");
    say(oknotify ? "ok" : "FAIL");
    say(" peek=");
    say(okpeek ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: stubs ");
    say((okiocp && oklock && okinfo && okflush && okdll && okvch &&
         oknotify && okpeek) ? "ok\n" : "FAIL\n");
}

/* --- 0.1.890 : LISTBOX/LISTVIEW, barres de defilement, dialogues ----- */
static void say_hex32(unsigned v)
{
    const char *hx = "0123456789abcdef";
    char b[11];
    b[0] = '0';
    b[1] = 'x';
    for (int i = 0; i < 8; i++)
        b[2 + i] = hx[(v >> (28 - 4 * i)) & 15];
    b[10] = 0;
    say(b);
}

static LRESULT CALLBACK ctrl_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

static void test_guictrl(void)
{
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = ctrl_wndproc;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "CompatCtrlCls";
    RegisterClassA(&wc);
    HWND h = CreateWindowA("CompatCtrlCls", "Compat controles 0.1.890",
                           WS_OVERLAPPEDWINDOW | WS_VISIBLE, 30, 30, 460, 280,
                           0, 0, 0, 0);
    int lb_ok = 0, lv_ok = 0, sb_ok = 0;
    if (h != 0) {
        HWND lb = CreateWindowA("LISTBOX", "",
                                WS_CHILD | WS_VISIBLE | LBS_NOTIFY,
                                10, 10, 170, 120, h,
                                (HMENU)(uintptr_t)101, 0, 0);
        if (lb != 0) {
            SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"Alpha");
            SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"Beta");
            SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"Gamma");
            int c0 = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0);
            int ins = (int)SendMessageA(lb, LB_INSERTSTRING, 1,
                                        (LPARAM)"Beta2");
            char txt[32];
            ZeroMemory(txt, sizeof txt);
            int gt = (int)SendMessageA(lb, LB_GETTEXT, 1, (LPARAM)txt);
            int idxok = (ins == 1 && gt == 5 && streq(txt, "Beta2"));
            SendMessageA(lb, LB_SETCURSEL, 2, 0);
            int cur1 = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
            SendMessageA(lb, LB_DELETESTRING, 0, 0);
            int c1 = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0);
            int cur2 = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
            SendMessageA(lb, WM_KEYDOWN, VK_DOWN, 0);
            int cur3 = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
            ZeroMemory(txt, sizeof txt);
            SendMessageA(lb, LB_GETTEXT, cur3, (LPARAM)txt);
            if (c0 == 3 && idxok && cur1 == 2 && c1 == 3 && cur2 == 1 &&
                cur3 == 2 && streq(txt, "Gamma"))
                lb_ok = 1;
        }

        HWND lv = CreateWindowA("SysListView32", "",
                                WS_CHILD | WS_VISIBLE,
                                190, 10, 240, 130, h,
                                (HMENU)(uintptr_t)102, 0, 0);
        if (lv != 0) {
            LVCOLUMNA col;
            ZeroMemory(&col, sizeof col);
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.cx = 100;
            col.pszText = "Nom";
            int c0 = (int)SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
            col.cx = 90;
            col.pszText = "Valeur";
            int c1 = (int)SendMessageA(lv, LVM_INSERTCOLUMNA, 1, (LPARAM)&col);
            LVITEMA it;
            ZeroMemory(&it, sizeof it);
            it.mask = LVIF_TEXT;
            it.iItem = 0;
            it.iSubItem = 0;
            it.pszText = "ligne-0";
            int i0 = (int)SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
            it.iItem = 1;
            it.iSubItem = 0;
            it.pszText = "ligne-1";
            int i1 = (int)SendMessageA(lv, LVM_INSERTITEMA, 1, (LPARAM)&it);
            it.iItem = 0;
            it.iSubItem = 1;
            it.pszText = "valeur-0";
            SendMessageA(lv, LVM_SETITEMTEXTA, 0, (LPARAM)&it);
            int rows = (int)SendMessageA(lv, LVM_GETITEMCOUNT, 0, 0);
            char cell[32];
            ZeroMemory(cell, sizeof cell);
            ZeroMemory(&it, sizeof it);
            it.iSubItem = 1;
            it.pszText = cell;
            it.cchTextMax = sizeof cell;
            int gtx = (int)SendMessageA(lv, LVM_GETITEMTEXTA, 0, (LPARAM)&it);
            LVITEMA stit;
            ZeroMemory(&stit, sizeof stit);
            stit.state = LVIS_SELECTED;
            stit.stateMask = LVIS_SELECTED;
            SendMessageA(lv, LVM_SETITEMSTATE, 1, (LPARAM)&stit);
            int selc = (int)SendMessageA(lv, LVM_GETSELECTEDCOUNT, 0, 0);
            int next = (int)SendMessageA(lv, LVM_GETNEXTITEM, -1,
                                         LVNI_SELECTED);
            int stv = (int)SendMessageA(lv, LVM_GETITEMSTATE, 1,
                                        LVIS_SELECTED);
            if (c0 == 0 && c1 == 1 && i0 == 0 && i1 == 1 && rows == 2 &&
                gtx == 8 && streq(cell, "valeur-0") && selc == 1 &&
                next == 1 && stv == LVIS_SELECTED)
                lv_ok = 1;
        }

        SCROLLINFO si;
        ZeroMemory(&si, sizeof si);
        si.cbSize = sizeof si;
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = 99;
        si.nPage = 10;
        si.nPos = 25;
        SetScrollInfo(h, SB_VERT, &si, TRUE);
        int p1 = GetScrollPos(h, SB_VERT);
        SCROLLINFO gi;
        ZeroMemory(&gi, sizeof gi);
        gi.cbSize = sizeof gi;
        gi.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        int gsi = GetScrollInfo(h, SB_VERT, &gi) ? 1 : 0;
        SetScrollPos(h, SB_VERT, 40, TRUE);
        int p2 = GetScrollPos(h, SB_VERT);
        SetScrollRange(h, SB_VERT, 5, 50, TRUE);
        int mn = 0, mx = 0;
        GetScrollRange(h, SB_VERT, &mn, &mx);
        ShowScrollBar(h, SB_VERT, TRUE);
        EnableScrollBar(h, SB_VERT, 3);
        if (p1 == 25 && gsi && gi.nMin == 0 && gi.nMax == 99 &&
            gi.nPage == 10 && gi.nPos == 25 && p2 == 40 && mn == 5 &&
            mx == 50)
            sb_ok = 1;
    }
    say("pe-compat: ctrl listbox=");
    say(lb_ok ? "ok" : "FAIL");
    say(" listview=");
    say(lv_ok ? "ok" : "FAIL");
    say(" scroll=");
    say(sb_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: guictrl ");
    say((lb_ok && lv_ok && sb_ok) ? "ok\n" : "FAIL\n");
}

static int wide_streq(const WCHAR *w, const WCHAR *exp)
{
    while (*w && *exp) {
        if (*w != *exp)
            return 0;
        w++;
        exp++;
    }
    return *w == *exp;
}

static void test_filedlg(void)
{
    CreateDirectoryA("/tmp/compat_dlg", 0);
    const char *files[2] = { "/tmp/compat_dlg/un.txt",
                             "/tmp/compat_dlg/deux.txt" };
    for (int i = 0; i < 2; i++) {
        HANDLE fh = CreateFileA(files[i], GENERIC_WRITE, 0, 0,
                                CREATE_ALWAYS, 0, 0);
        if (fh != INVALID_HANDLE_VALUE) {
            DWORD w = 0;
            WriteFile(fh, "dialogue", 8, &w, 0);
            CloseHandle(fh);
        }
    }
    char file[128];
    ZeroMemory(file, sizeof file);
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrInitialDir = "/tmp/compat_dlg";
    ofn.lpstrTitle = "Ouvrir A";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    BOOL ok_a = GetOpenFileNameA(&ofn);
    int a_ok = (ok_a && streq(file, "/tmp/compat_dlg/un.txt"));

    WCHAR wfile[128];
    ZeroMemory(wfile, sizeof wfile);
    OPENFILENAMEW ofnw;
    ZeroMemory(&ofnw, sizeof ofnw);
    ofnw.lStructSize = sizeof ofnw;
    ofnw.lpstrFile = wfile;
    ofnw.nMaxFile = sizeof wfile / sizeof wfile[0];
    ofnw.lpstrInitialDir = L"/tmp/compat_dlg";
    ofnw.lpstrTitle = L"Ouvrir W";
    ofnw.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    BOOL ok_w = GetOpenFileNameW(&ofnw);
    int w_ok = (ok_w && wide_streq(wfile, L"/tmp/compat_dlg/deux.txt"));
    say("pe-compat: filedlg openA=");
    say(a_ok ? "ok" : "FAIL");
    say(" openW=");
    say(w_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: filedlg ");
    say((a_ok && w_ok) ? "ok\n" : "FAIL\n");
}

static void test_savedlg(void)
{
    char file[128];
    ZeroMemory(file, sizeof file);
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrInitialDir = "/tmp/compat_dlg";
    ofn.lpstrTitle = "Enregistrer A";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    BOOL ok = GetSaveFileNameA(&ofn);
    int ok1 = (ok && streq(file, "/tmp/compat_dlg/sortie.txt"));
    say("pe-compat: savedlg result '");
    say(file);
    say("' ");
    say(ok1 ? "ok\n" : "FAIL\n");
    say("pe-compat: savedlg ");
    say(ok1 ? "ok\n" : "FAIL\n");
}

static void test_choose(void)
{
    COLORREF cust[16];
    ZeroMemory(cust, sizeof cust);
    CHOOSECOLORA cc;
    ZeroMemory(&cc, sizeof cc);
    cc.lStructSize = sizeof cc;
    cc.lpCustColors = cust;
    BOOL ok1 = ChooseColorA(&cc);
    int c1 = (ok1 && (cc.rgbResult & 0xFFFFFF) == RGB(255, 0, 0));

    CHOOSECOLORW ccw;
    ZeroMemory(&ccw, sizeof ccw);
    ccw.lStructSize = sizeof ccw;
    ccw.lpCustColors = cust;
    BOOL ok2 = ChooseColorW(&ccw);
    int c2 = (ok2 && (ccw.rgbResult & 0xFFFFFF) == RGB(0x80, 0, 0));

    LOGFONTA lf;
    ZeroMemory(&lf, sizeof lf);
    CHOOSEFONTA cf;
    ZeroMemory(&cf, sizeof cf);
    cf.lStructSize = sizeof cf;
    cf.lpLogFont = &lf;
    BOOL ok3 = ChooseFontA(&cf);
    int c3 = (ok3 && lf.lfHeight == -24 && cf.iPointSize == 240);
    say("pe-compat: choose color=");
    say(c1 ? "ok" : "FAIL");
    say(" colorW=");
    say(c2 ? "ok" : "FAIL");
    say(" font=");
    say(c3 ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: choose ");
    say((c1 && c2 && c3) ? "ok\n" : "FAIL\n");
}

static int g_dlg_ok;

static INT_PTR CALLBACK child_dlgproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w;
    (void)l;
    if (m == WM_INITDIALOG) {
        char buf[64];
        char got2[64];
        ZeroMemory(buf, sizeof buf);
        ZeroMemory(got2, sizeof got2);
        UINT n = GetDlgItemTextA(h, 101, buf, sizeof buf);
        int got = (n == 11 && streq(buf, "zone-enfant"));
        BOOL set = SetDlgItemTextA(h, 102, got ? "vue-enfant" : "echec");
        UINT n2 = GetDlgItemTextA(h, 102, got2, sizeof got2);
        g_dlg_ok = got && set && n2 == 10 && streq(got2, "vue-enfant");
        EndDialog(h, 42);
        return 1;
    }
    return 0;
}

static void dlg_put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void dlg_put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static unsigned dlg_put_wstr(unsigned char *p, unsigned off, const WCHAR *s)
{
    while (*s) {
        dlg_put16(p + off, (unsigned)*s++);
        off += 2;
    }
    dlg_put16(p + off, 0);
    return off + 2;
}

static void test_childdlg(void)
{
    unsigned char tmpl[512];
    ZeroMemory(tmpl, sizeof tmpl);
    dlg_put32(tmpl + 0, WS_POPUP | WS_VISIBLE | WS_CAPTION | DS_MODALFRAME);
    dlg_put32(tmpl + 4, 0);
    dlg_put16(tmpl + 8, 2);          /* 2 controles enfants */
    dlg_put16(tmpl + 10, 10);        /* x */
    dlg_put16(tmpl + 12, 10);        /* y */
    dlg_put16(tmpl + 14, 180);       /* cx */
    dlg_put16(tmpl + 16, 90);        /* cy */
    unsigned p = 18;
    dlg_put16(tmpl + p, 0); p += 2;  /* menu absent */
    dlg_put16(tmpl + p, 0); p += 2;  /* classe par defaut */
    p = dlg_put_wstr(tmpl, p, L"Dialogue enfants");
    /* controle 1 : EDIT id 101, texte initial */
    p = (p + 3) & ~3u;
    dlg_put32(tmpl + p, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL);
    dlg_put32(tmpl + p + 4, 0);
    dlg_put16(tmpl + p + 8, 8);
    dlg_put16(tmpl + p + 10, 8);
    dlg_put16(tmpl + p + 12, 150);
    dlg_put16(tmpl + p + 14, 14);
    dlg_put16(tmpl + p + 16, 101);
    p += 18;
    dlg_put16(tmpl + p, 0xFFFF); dlg_put16(tmpl + p + 2, 0x0081); p += 4;
    p = dlg_put_wstr(tmpl, p, L"zone-enfant");
    dlg_put16(tmpl + p, 0); p += 2;
    /* controle 2 : STATIC id 102 */
    p = (p + 3) & ~3u;
    dlg_put32(tmpl + p, WS_CHILD | WS_VISIBLE);
    dlg_put32(tmpl + p + 4, 0);
    dlg_put16(tmpl + p + 8, 8);
    dlg_put16(tmpl + p + 10, 30);
    dlg_put16(tmpl + p + 12, 150);
    dlg_put16(tmpl + p + 14, 14);
    dlg_put16(tmpl + p + 16, 102);
    p += 18;
    dlg_put16(tmpl + p, 0xFFFF); dlg_put16(tmpl + p + 2, 0x0082); p += 4;
    p = dlg_put_wstr(tmpl, p, L"statique");
    dlg_put16(tmpl + p, 0); p += 2;
    g_dlg_ok = 0;
    INT_PTR r = DialogBoxIndirectParamA(0, (LPCDLGTEMPLATEA)tmpl, 0,
                                        child_dlgproc, 7);
    int ok = (r == 42 && g_dlg_ok);
    say("pe-compat: childdlg result=");
    say_num((unsigned)(r & 0xFFFF));
    say(" props=");
    say(g_dlg_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: childdlg ");
    say(ok ? "ok\n" : "FAIL\n");
}

static HBITMAP mk_dib32(HDC ref, int w, int h, void **bits)
{
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(ref, &bmi, DIB_RGB_COLORS, bits, 0, 0);
}

static void test_gdi2(void)
{
    HDC screen = GetDC(0);
    void *b1 = 0, *b2 = 0;
    HBITMAP h1 = mk_dib32(screen, 40, 20, &b1);
    HBITMAP h2 = mk_dib32(screen, 40, 20, &b2);
    HDC m1 = CreateCompatibleDC(screen);
    HDC m2 = CreateCompatibleDC(screen);
    int ind_ok = 0, stretch_ok = 0, alpha_ok = 0, trans_ok = 0, save_ok = 0;
    if (h1 && h2 && m1 && m2 && b1 && b2) {
        SelectObject(m1, h1);
        SelectObject(m2, h2);
        SetPixel(m2, 0, 0, RGB(1, 2, 3));
        for (int y = 0; y < 4; y++) {
            for (int x = 0; x < 4; x++) {
                COLORREF c = (x < 2) ? (y < 2 ? RGB(255, 0, 0) : RGB(0, 0, 255))
                                     : (y < 2 ? RGB(0, 255, 0) : RGB(255, 255, 255));
                SetPixel(m1, x, y, c);
            }
        }
        COLORREF d0 = GetPixel(m2, 0, 0);
        ind_ok = ((GetPixel(m1, 0, 0) & 0xFFFFFF) == RGB(255, 0, 0) &&
                  (d0 & 0xFFFFFF) == RGB(1, 2, 3));

        BOOL sb = StretchBlt(m2, 0, 0, 8, 8, m1, 0, 0, 4, 4, SRCCOPY);
        COLORREF s00 = GetPixel(m2, 0, 0) & 0xFFFFFF;
        COLORREF s70 = GetPixel(m2, 7, 0) & 0xFFFFFF;
        COLORREF s07 = GetPixel(m2, 0, 7) & 0xFFFFFF;
        COLORREF s77 = GetPixel(m2, 7, 7) & 0xFFFFFF;
        stretch_ok = (sb && s00 == RGB(255, 0, 0) && s70 == RGB(0, 255, 0) &&
                      s07 == RGB(0, 0, 255) && s77 == RGB(255, 255, 255));

        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++)
                SetPixel(m1, x, y, RGB(255, 0, 0));
            for (int x = 10; x < 18; x++)
                SetPixel(m2, x, y, RGB(0, 0, 255));
        }
        BLENDFUNCTION bf;
        bf.BlendOp = AC_SRC_OVER;
        bf.BlendFlags = 0;
        bf.SourceConstantAlpha = 128;
        bf.AlphaFormat = 0;
        BOOL ab = AlphaBlend(m2, 10, 0, 8, 8, m1, 0, 0, 8, 8, bf);
        COLORREF ac = GetPixel(m2, 10, 0);
        int ar = GetRValue(ac), ag = GetGValue(ac), abv = GetBValue(ac);
        alpha_ok = (ab && ar >= 126 && ar <= 130 && ag <= 2 &&
                    abv >= 125 && abv <= 129);

        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++)
                SetPixel(m1, x, y, x < 3 ? RGB(255, 0, 0) : RGB(0, 255, 0));
            for (int x = 20; x < 28; x++)
                SetPixel(m2, x, y, RGB(255, 255, 255));
        }
        BOOL tb = TransparentBlt(m2, 20, 0, 8, 8, m1, 0, 0, 8, 8,
                                 RGB(255, 0, 0));
        COLORREF t0 = GetPixel(m2, 20, 0) & 0xFFFFFF;
        COLORREF t3 = GetPixel(m2, 23, 0) & 0xFFFFFF;
        COLORREF t7 = GetPixel(m2, 27, 7) & 0xFFFFFF;
        trans_ok = (tb && t0 == RGB(255, 255, 255) &&
                    t3 == RGB(0, 255, 0) && t7 == RGB(0, 255, 0));

        SetTextColor(m1, RGB(1, 2, 3));
        int sv1 = SaveDC(m1);
        SetTextColor(m1, RGB(4, 5, 6));
        int sv2 = SaveDC(m1);
        SetTextColor(m1, RGB(7, 8, 9));
        int rs2 = RestoreDC(m1, -1);
        COLORREF t_after2 = SetTextColor(m1, RGB(0, 0, 0));
        int rs1 = RestoreDC(m1, -1);
        COLORREF t_after1 = SetTextColor(m1, RGB(0, 0, 0));
        save_ok = (sv1 == 1 && sv2 == 1 && rs2 == 1 && rs1 == 1 &&
                   (t_after2 & 0xFFFFFF) == RGB(4, 5, 6) &&
                   (t_after1 & 0xFFFFFF) == RGB(1, 2, 3));
        DeleteDC(m1);
        DeleteDC(m2);
    }
    if (h1) DeleteObject(h1);
    if (h2) DeleteObject(h2);
    if (screen) ReleaseDC(0, screen);
    say("pe-compat: gdi2 stretch=");
    say(stretch_ok ? "ok" : "FAIL");
    say(" alpha=");
    say(alpha_ok ? "ok" : "FAIL");
    say(" transparent=");
    say(trans_ok ? "ok" : "FAIL");
    say(" save=");
    say(save_ok ? "ok" : "FAIL");
    say(" independent=");
    say(ind_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: gdi2 ");
    say((stretch_ok && alpha_ok && trans_ok && save_ok && ind_ok)
            ? "ok\n" : "FAIL\n");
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

    if (has_word(arg, "filemapwrite")) {
        test_filemap_write();
    } else if (has_word(arg, "filemapread")) {
        test_filemap_read();
    } else if (has_word(arg, "filemapnamedwrite")) {
        test_filemap_named_write();
    } else if (has_word(arg, "filemapnamedread")) {
        test_filemap_named_read();
    } else if (has_word(arg, "wideops")) {
        test_wideops();
    } else if (has_word(arg, "regwrite")) {
        test_reg_write();
    } else if (has_word(arg, "regread")) {
        test_reg_read();
    } else if (has_word(arg, "api801")) {
        test_api801();
    } else if (has_word(arg, "overlap")) {
        test_overlap();
    } else if (has_word(arg, "asyncio")) {
        test_asyncio();
    } else if (has_word(arg, "stubs")) {
        test_stubs();
    } else if (has_word(arg, "fileops")) {
        test_fileops();
    } else if (has_word(arg, "wincreate")) {
        test_wincreate();
    } else if (has_word(arg, "guictrl")) {
        test_guictrl();
    } else if (has_word(arg, "filedlg")) {
        test_filedlg();
    } else if (has_word(arg, "savedlg")) {
        test_savedlg();
    } else if (has_word(arg, "choose")) {
        test_choose();
    } else if (has_word(arg, "childdlg")) {
        test_childdlg();
    } else if (has_word(arg, "gdi2")) {
        test_gdi2();
    } else {
        test_sort();
        test_stat();
        test_env();
        test_pipe();
        test_popen();
        test_shm(arg);
        test_dib();
    }

    say("pe-compat: done\n");
    ExitProcess(0);
}
