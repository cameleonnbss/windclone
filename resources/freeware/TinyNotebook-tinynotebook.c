/* ------------------------------------------------------------------------
   Tiny Notebook - a very small, very fast tabbed notepad.

   Pure Win32.  No CRT, no .NET, no Electron, no Copilot, no formatting.
   Press F8 anywhere in Windows to show/hide it.  Notes live in one file
   and are saved automatically.
   ------------------------------------------------------------------------ */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>

#pragma warning(disable:4273)   /* we define memset/memcpy ourselves (no CRT) */

/* --- the two functions the compiler may emit calls to, since there is no CRT */
#pragma function(memset)
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
#pragma function(memcpy)
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}

/* ---------------------------------------------------------------- constants */

#define APPNAME     L"Tiny Notebook"
#define CLASSNAME   L"TinyNotebookWnd"
#define MAXNOTES    99
#define TITLELEN    32
#define FILEMAGIC   0x33445046u          /* 'FPD3' */
#define FILEMAGIC2  0x32445046u          /* 'FPD2', pre-menu-bar layout */

#define IDC_TABS    100
#define IDC_EDIT    101

#define WM_TRAY     (WM_APP + 1)
#define WM_LEARNED  (WM_APP + 2)

#define IDM_NEW     1001
#define IDM_CLOSE   1002
#define IDM_SAVE    1003
#define IDM_NEXT    1004
#define IDM_PREV    1005
#define IDM_HIDE    1006
#define IDM_EXIT    1007
#define IDM_SHOW    1008
#define IDM_STARTUP 1009
#define IDM_ZOOMIN  1010
#define IDM_ZOOMOUT 1011
#define IDM_ZOOM0   1012
#define IDM_EXPORT  1013
#define IDM_SETKEY  1014
#define IDM_UNDO    1020
#define IDM_CUT     1021
#define IDM_COPY    1022
#define IDM_PASTE   1023
#define IDM_DEL     1024
#define IDM_SELALL  1025
#define IDM_TIME    1026
#define IDM_WRAP    1027
#define IDM_STATUS  1028
#define IDM_ABOUT   1029
#define IDM_TAB1    1100               /* .. IDM_TAB1+8 */

#define TIMER_SAVE  1
#define TIMER_LEARN 2
#define LEARN_MS    8000
#define AUTOSAVE_MS 2500

#define RUNKEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

typedef struct {
    WCHAR *txt;                        /* NUL terminated, may be NULL when empty */
    int    len;
    WCHAR  title[TITLELEN];
} NOTE;

typedef struct {                       /* on-disk header */
    DWORD magic, count, cur, fontPt, flags;
    LONG  x, y, w, h;
    DWORD hotVk, hotMods, reserved;
} FHDR;

/* ------------------------------------------------------------------ globals */

static HINSTANCE g_inst;
static HWND      g_main, g_tabs, g_edit;
static HFONT     g_fEdit, g_fUI;
static WNDPROC   g_editProc, g_tabsProc;
static NOTE      g_n[MAXNOTES];
static int       g_cnt, g_cur = -1;
static int       g_fontPt = 10;
static int       g_dpi = 96;
static BOOL      g_dirty, g_quitting;
static UINT      g_msgShow;
static WCHAR     g_file[MAX_PATH], g_dir[MAX_PATH];
static NOTIFYICONDATAW g_nid;
static HHOOK     g_hook;
static UINT      g_hotVk = VK_F8, g_hotMods;
static BOOL      g_learning, g_useRegHotkey;
static UINT      g_ateVk;
static HWND      g_status;
static BOOL      g_wrap = TRUE, g_showStatus = TRUE;

/* --------------------------------------------------------------- tiny utils */

static void *Alloc(SIZE_T n)  { return HeapAlloc(GetProcessHeap(), 0, n); }
static void  Zap(void *p)     { if (p) HeapFree(GetProcessHeap(), 0, p); }
static void  Trim(void)       { SetProcessWorkingSetSize(GetCurrentProcess(),
                                                         (SIZE_T)-1, (SIZE_T)-1); }
static int   Scale(int px)    { return MulDiv(px, g_dpi, 96); }

static void StrCpyN(WCHAR *d, const WCHAR *s, int cap)
{
    int i = 0;
    while (s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
}

/* ------------------------------------------------------------------- fonts  */

static void MakeFonts(void)
{
    if (g_fEdit) DeleteObject(g_fEdit);
    if (g_fUI)   DeleteObject(g_fUI);

    g_fEdit = CreateFontW(-MulDiv(g_fontPt, g_dpi, 72), 0, 0, 0, FW_NORMAL,
                          0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FF_MODERN | FIXED_PITCH, L"Lucida Console");
    g_fUI   = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL,
                          0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FF_SWISS, L"Segoe UI");

    if (g_edit) SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_fEdit, TRUE);
    if (g_tabs) SendMessageW(g_tabs, WM_SETFONT, (WPARAM)g_fUI,  TRUE);
}

static void ReadDpi(void)
{
    typedef UINT (WINAPI *PFNGDFW)(HWND);
    static PFNGDFW pGetDpiForWindow = (PFNGDFW)-1;

    if (pGetDpiForWindow == (PFNGDFW)-1)
        pGetDpiForWindow = (PFNGDFW)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                   "GetDpiForWindow");
    g_dpi = 96;
    if (pGetDpiForWindow && g_main) {
        UINT d = pGetDpiForWindow(g_main);
        if (d) g_dpi = (int)d;
    } else {
        HDC dc = GetDC(NULL);
        if (dc) { g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); }
    }
}

/* -------------------------------------------------------------- tab titles  */

static void MakeTitle(const WCHAR *s, int len, WCHAR *out)
{
    int i = 0, o = 0;
    BOOL cut = FALSE;

    if (!s) len = 0;
    while (i < len && (s[i] == L'\r' || s[i] == L'\n' ||
                       s[i] == L' '  || s[i] == L'\t')) i++;
    while (i < len && s[i] != L'\r' && s[i] != L'\n') {
        WCHAR c = s[i++];
        if (o >= TITLELEN - 2) { cut = TRUE; break; }
        out[o++] = (c == L'\t') ? L' ' : c;
    }
    while (o > 0 && out[o - 1] == L' ') o--;
    if (o == 0) { StrCpyN(out, L"Untitled", TITLELEN); return; }
    if (cut) out[o++] = 0x2026;                    /* ... */
    out[o] = 0;
}

static void SetTabText(int i)
{
    TCITEMW ti;
    ti.mask = TCIF_TEXT;
    ti.pszText = g_n[i].title;
    SendMessageW(g_tabs, TCM_SETITEMW, i, (LPARAM)&ti);
}

static void RefreshTitle(int i)
{
    WCHAR t[TITLELEN];
    MakeTitle(g_n[i].txt, g_n[i].len, t);
    if (lstrcmpW(t, g_n[i].title) != 0) {
        StrCpyN(g_n[i].title, t, TITLELEN);
        SetTabText(i);
    }
}

/* ------------------------------------------------------------ note plumbing */

static void PullFromEdit(void)          /* editor -> note buffer */
{
    int len;
    WCHAR *b;

    if (g_cur < 0 || g_cur >= g_cnt) return;
    len = GetWindowTextLengthW(g_edit);
    b = (WCHAR *)Alloc((SIZE_T)(len + 1) * sizeof(WCHAR));
    if (!b) return;
    GetWindowTextW(g_edit, b, len + 1);
    Zap(g_n[g_cur].txt);
    g_n[g_cur].txt = b;
    g_n[g_cur].len = len;
    MakeTitle(b, len, g_n[g_cur].title);
}

static void PushToEdit(int i)           /* note buffer -> editor */
{
    g_cur = i;
    SetWindowTextW(g_edit, g_n[i].txt ? g_n[i].txt : L"");
    SendMessageW(g_edit, EM_SETSEL, (WPARAM)g_n[i].len, (LPARAM)g_n[i].len);
    SendMessageW(g_edit, EM_SCROLLCARET, 0, 0);
}

static void UpdateStatus(void)
{
    DWORD sel = 0, e = 0;
    int line, col;
    WCHAR buf[64];

    if (!g_status || !g_showStatus) return;
    SendMessageW(g_edit, EM_GETSEL, (WPARAM)&sel, (LPARAM)&e);
    line = (int)SendMessageW(g_edit, EM_LINEFROMCHAR, sel, 0);
    col  = (int)sel - (int)SendMessageW(g_edit, EM_LINEINDEX, line, 0);
    wsprintfW(buf, L"  Ln %d, Col %d", line + 1, col + 1);
    SendMessageW(g_status, SB_SETTEXTW, 0, (LPARAM)buf);
    wsprintfW(buf, L"  %d%%", g_fontPt * 10);
    SendMessageW(g_status, SB_SETTEXTW, 1, (LPARAM)buf);
}

static void Layout(void)
{
    RECT rc, ir, sr;
    int h, sh = 0;
    int parts[2];

    if (!g_main) return;
    GetClientRect(g_main, &rc);

    if (g_status) {
        ShowWindow(g_status, g_showStatus ? SW_SHOW : SW_HIDE);
        if (g_showStatus) {
            SendMessageW(g_status, WM_SIZE, 0, 0);
            GetWindowRect(g_status, &sr);
            sh = sr.bottom - sr.top;
            parts[0] = rc.right - Scale(80);
            parts[1] = -1;
            SendMessageW(g_status, SB_SETPARTS, 2, (LPARAM)parts);
        }
    }

    h = Scale(24);
    if (g_cnt > 0 && SendMessageW(g_tabs, TCM_GETITEMRECT, 0, (LPARAM)&ir))
        h = ir.bottom + Scale(2);

    SetWindowPos(g_tabs, NULL, 0, 0, rc.right, h, SWP_NOZORDER);
    SetWindowPos(g_edit, NULL, 0, h, rc.right, rc.bottom - h - sh, SWP_NOZORDER);
    UpdateStatus();
}

static void SelectNote(int i)
{
    if (i < 0 || i >= g_cnt || i == g_cur) return;
    PullFromEdit();
    if (g_cur >= 0 && g_cur < g_cnt) SetTabText(g_cur);
    PushToEdit(i);
    SendMessageW(g_tabs, TCM_SETCURSEL, i, 0);
}

static int NewNote(void)
{
    TCITEMW ti;
    int i = g_cnt;

    if (g_cnt >= MAXNOTES) { MessageBeep(MB_ICONWARNING); return -1; }
    PullFromEdit();
    g_n[i].txt = NULL;
    g_n[i].len = 0;
    StrCpyN(g_n[i].title, L"Untitled", TITLELEN);
    g_cnt++;

    ti.mask = TCIF_TEXT;
    ti.pszText = g_n[i].title;
    SendMessageW(g_tabs, TCM_INSERTITEMW, i, (LPARAM)&ti);
    SendMessageW(g_tabs, TCM_SETCURSEL, i, 0);
    g_cur = -1;
    PushToEdit(i);
    Layout();
    g_dirty = TRUE;
    SetFocus(g_edit);
    return i;
}

static void CloseNote(int i)
{
    int k;

    if (i < 0 || i >= g_cnt) return;
    PullFromEdit();

    if (g_n[i].len > 0) {
        if (MessageBoxW(g_main, L"Delete this note?", APPNAME,
                        MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
            return;
    }

    Zap(g_n[i].txt);
    for (k = i; k < g_cnt - 1; k++) g_n[k] = g_n[k + 1];
    g_cnt--;
    g_n[g_cnt].txt = NULL;
    g_n[g_cnt].len = 0;
    SendMessageW(g_tabs, TCM_DELETEITEM, i, 0);

    g_cur = -1;
    if (g_cnt == 0) {
        NewNote();
    } else {
        k = (i >= g_cnt) ? g_cnt - 1 : i;
        SendMessageW(g_tabs, TCM_SETCURSEL, k, 0);
        PushToEdit(k);
    }
    Layout();
    g_dirty = TRUE;
    SetFocus(g_edit);
}

/* --------------------------------------------------------------- persistence */

static void BuildPaths(void)
{
    WCHAR *p;
    if (!GetEnvironmentVariableW(L"APPDATA", g_dir, MAX_PATH))
        GetEnvironmentVariableW(L"USERPROFILE", g_dir, MAX_PATH);
    lstrcatW(g_dir, L"\\TinyNotebook");
    CreateDirectoryW(g_dir, NULL);
    StrCpyN(g_file, g_dir, MAX_PATH);
    lstrcatW(g_file, L"\\notes.dat");
    p = g_file;                                   /* silence unused warning */
    (void)p;
}

static void SaveAll(void)
{
    WCHAR tmp[MAX_PATH];
    HANDLE f;
    FHDR h;
    WINDOWPLACEMENT wp;
    DWORD wrote;
    int i;

    PullFromEdit();
    KillTimer(g_main, TIMER_SAVE);

    memset(&h, 0, sizeof(h));
    h.magic  = FILEMAGIC;
    h.count  = (DWORD)g_cnt;
    h.cur    = (DWORD)(g_cur < 0 ? 0 : g_cur);
    h.fontPt = (DWORD)g_fontPt;
    h.hotVk   = g_hotVk;
    h.hotMods = g_hotMods;
    if (!g_wrap)        h.flags |= 2;
    if (!g_showStatus)  h.flags |= 4;

    wp.length = sizeof(wp);
    if (GetWindowPlacement(g_main, &wp)) {
        h.x = wp.rcNormalPosition.left;
        h.y = wp.rcNormalPosition.top;
        h.w = wp.rcNormalPosition.right  - wp.rcNormalPosition.left;
        h.h = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
        if (wp.showCmd == SW_SHOWMAXIMIZED) h.flags |= 1;
    }

    StrCpyN(tmp, g_file, MAX_PATH);
    lstrcatW(tmp, L".tmp");
    f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;

    WriteFile(f, &h, sizeof(h), &wrote, NULL);
    for (i = 0; i < g_cnt; i++) {
        DWORD n = (DWORD)g_n[i].len;
        WriteFile(f, &n, sizeof(n), &wrote, NULL);
        if (n) WriteFile(f, g_n[i].txt, n * sizeof(WCHAR), &wrote, NULL);
    }
    CloseHandle(f);
    MoveFileExW(tmp, g_file, MOVEFILE_REPLACE_EXISTING);
    g_dirty = FALSE;
}

static void LoadAll(FHDR *hOut)
{
    HANDLE f;
    DWORD size, got, off;
    BYTE *buf;
    FHDR *h;
    int i;

    memset(hOut, 0, sizeof(*hOut));

    f = CreateFileW(g_file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(f, NULL);
    if (size == INVALID_FILE_SIZE || size < sizeof(FHDR)) { CloseHandle(f); return; }
    buf = (BYTE *)Alloc(size);
    if (!buf) { CloseHandle(f); return; }
    if (!ReadFile(f, buf, size, &got, NULL) || got != size) {
        CloseHandle(f); Zap(buf); return;
    }
    CloseHandle(f);

    h = (FHDR *)buf;
    if (h->magic != FILEMAGIC && h->magic != FILEMAGIC2) { Zap(buf); return; }
    *hOut = *h;
    if (h->magic == FILEMAGIC2)                  /* old, small default window */
        hOut->w = hOut->h = 0;
    g_wrap       = (h->flags & 2) ? FALSE : TRUE;
    g_showStatus = (h->flags & 4) ? FALSE : TRUE;
    if (h->fontPt >= 6 && h->fontPt <= 72) g_fontPt = (int)h->fontPt;
    if (h->hotVk >= 1 && h->hotVk <= 0xFE) {
        g_hotVk   = h->hotVk;
        g_hotMods = h->hotMods & 15;
    }

    off = sizeof(FHDR);
    for (i = 0; i < (int)h->count && i < MAXNOTES; i++) {
        DWORD n;
        if (off + sizeof(DWORD) > size) break;
        n = *(DWORD *)(buf + off);
        off += sizeof(DWORD);
        if ((DWORDLONG)off + (DWORDLONG)n * sizeof(WCHAR) > size) break;
        g_n[g_cnt].txt = (WCHAR *)Alloc((SIZE_T)(n + 1) * sizeof(WCHAR));
        if (!g_n[g_cnt].txt) break;
        if (n) memcpy(g_n[g_cnt].txt, buf + off, (SIZE_T)n * sizeof(WCHAR));
        g_n[g_cnt].txt[n] = 0;
        g_n[g_cnt].len = (int)n;
        MakeTitle(g_n[g_cnt].txt, (int)n, g_n[g_cnt].title);
        off += n * sizeof(WCHAR);
        g_cnt++;
    }
    Zap(buf);
}

static void ExportAll(void)
{
    WCHAR path[MAX_PATH];
    HANDLE f;
    DWORD wrote;
    int i;
    static const char bom[3] = { (char)0xEF, (char)0xBB, (char)0xBF };

    PullFromEdit();
    if (!GetEnvironmentVariableW(L"USERPROFILE", path, MAX_PATH)) return;
    lstrcatW(path, L"\\Documents\\TinyNotebook-Export.txt");

    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, bom, 3, &wrote, NULL);

    for (i = 0; i < g_cnt; i++) {
        WCHAR head[TITLELEN + 32];
        char *u8;
        int need;

        StrCpyN(head, L"===== ", TITLELEN + 32);
        lstrcatW(head, g_n[i].title);
        lstrcatW(head, L" =====\r\n");
        need = WideCharToMultiByte(CP_UTF8, 0, head, -1, NULL, 0, NULL, NULL);
        u8 = (char *)Alloc(need);
        if (u8) {
            WideCharToMultiByte(CP_UTF8, 0, head, -1, u8, need, NULL, NULL);
            WriteFile(f, u8, need - 1, &wrote, NULL);
            Zap(u8);
        }
        if (g_n[i].len) {
            need = WideCharToMultiByte(CP_UTF8, 0, g_n[i].txt, g_n[i].len,
                                       NULL, 0, NULL, NULL);
            u8 = (char *)Alloc(need ? need : 1);
            if (u8) {
                WideCharToMultiByte(CP_UTF8, 0, g_n[i].txt, g_n[i].len,
                                    u8, need, NULL, NULL);
                WriteFile(f, u8, need, &wrote, NULL);
                Zap(u8);
            }
        }
        WriteFile(f, "\r\n\r\n", 4, &wrote, NULL);
    }
    CloseHandle(f);
    MessageBoxW(g_main, path, L"Tiny Notebook - notes exported", MB_ICONINFORMATION);
}

/* ------------------------------------------------------------- run at logon */

static BOOL StartupOn(void)
{
    HKEY k;
    BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_QUERY_VALUE, &k)
        == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, APPNAME, NULL, NULL, NULL, NULL) == ERROR_SUCCESS)
            on = TRUE;
        RegCloseKey(k);
    }
    return on;
}

static void StartupSet(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_SET_VALUE, &k)
        != ERROR_SUCCESS) return;
    if (on) {
        WCHAR q[MAX_PATH + 2];
        DWORD n;
        q[0] = L'"';
        n = GetModuleFileNameW(NULL, q + 1, MAX_PATH);
        q[n + 1] = L'"';
        q[n + 2] = 0;
        RegSetValueExW(k, APPNAME, 0, REG_SZ, (const BYTE *)q,
                       (lstrlenW(q) + 1) * sizeof(WCHAR));
    } else {
        RegDeleteValueW(k, APPNAME);
    }
    RegCloseKey(k);
}


/* --------------------------------------------------------------- menu bar */

static HMENU BuildMenu(void)
{
    HMENU bar = CreateMenu(), m;
    if (!bar) return NULL;

    m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_NEW,    L"&New Note\tCtrl+N");
    AppendMenuW(m, MF_STRING, IDM_CLOSE,  L"&Delete Note\tCtrl+W");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_SAVE,   L"&Save Now\tCtrl+S");
    AppendMenuW(m, MF_STRING, IDM_EXPORT, L"&Export All Notes to .txt...");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_HIDE,   L"&Hide\tEsc");
    AppendMenuW(m, MF_STRING, IDM_EXIT,   L"E&xit\tCtrl+Q");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, L"&File");

    m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_UNDO,   L"&Undo\tCtrl+Z");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_CUT,    L"Cu&t\tCtrl+X");
    AppendMenuW(m, MF_STRING, IDM_COPY,   L"&Copy\tCtrl+C");
    AppendMenuW(m, MF_STRING, IDM_PASTE,  L"&Paste\tCtrl+V");
    AppendMenuW(m, MF_STRING, IDM_DEL,    L"De&lete\tDel");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_SELALL, L"Select &All\tCtrl+A");
    AppendMenuW(m, MF_STRING, IDM_TIME,   L"Time/&Date\tF5");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, L"&Edit");

    m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_NEXT,    L"&Next Note\tCtrl+Tab");
    AppendMenuW(m, MF_STRING, IDM_PREV,    L"&Previous Note\tCtrl+B");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_ZOOMIN,  L"Zoom &In\tCtrl++");
    AppendMenuW(m, MF_STRING, IDM_ZOOMOUT, L"Zoom &Out\tCtrl+-");
    AppendMenuW(m, MF_STRING, IDM_ZOOM0,   L"&Restore Zoom\tCtrl+0");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (g_wrap ? MF_CHECKED : 0), IDM_WRAP,
                L"&Word Wrap");
    AppendMenuW(m, MF_STRING | (g_showStatus ? MF_CHECKED : 0), IDM_STATUS,
                L"&Status Bar");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, L"&View");

    m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_SETKEY,  L"Set &Shortcut Key...");
    AppendMenuW(m, MF_STRING | (StartupOn() ? MF_CHECKED : 0), IDM_STARTUP,
                L"Start &with Windows");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, L"&Tools");

    m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_ABOUT,   L"&About Tiny Notebook");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, L"&Help");
    return bar;
}

static void SyncMenuChecks(void)
{
    HMENU bar = GetMenu(g_main);
    if (!bar) return;
    CheckMenuItem(bar, IDM_WRAP,    MF_BYCOMMAND |
                  (g_wrap ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(bar, IDM_STATUS,  MF_BYCOMMAND |
                  (g_showStatus ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(bar, IDM_STARTUP, MF_BYCOMMAND |
                  (StartupOn() ? MF_CHECKED : MF_UNCHECKED));
}

static void InsertTimeDate(void)
{
    SYSTEMTIME st;
    WCHAR out[128], part[64];

    GetLocalTime(&st);
    out[0] = 0;
    if (GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &st, NULL, part, 64))
        lstrcatW(out, part);
    lstrcatW(out, L" ");
    if (GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, part, 64))
        lstrcatW(out, part);
    SendMessageW(g_edit, EM_REPLACESEL, TRUE, (LPARAM)out);
}

/* ------------------------------------------------- global shortcut (hooked) */
/* A low-level hook rather than RegisterHotKey, because on many laptops F8 is
   also the airplane-mode key: the hook lets us swallow the keystroke so no
   other program (or OEM utility) reacts to it.  Keys that the firmware turns
   into a radio-control HID event never reach any application - that is what
   "Set shortcut key" is for.                                                 */

static UINT CurMods(void)
{
    UINT m = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 1;
    if (GetAsyncKeyState(VK_MENU)    & 0x8000) m |= 2;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) m |= 4;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= 8;
    return m;
}

static BOOL IsModKey(UINT vk)
{
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU    ||
           vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT   ||
           vk == VK_LWIN    || vk == VK_RWIN;
}

static LRESULT CALLBACK KbdHook(int code, WPARAM wp, LPARAM lp)
{
    KBDLLHOOKSTRUCT *k = (KBDLLHOOKSTRUCT *)lp;
    BOOL down;

    if (code != HC_ACTION) return CallNextHookEx(NULL, code, wp, lp);
    down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);

    if (g_learning) {
        if (IsModKey(k->vkCode)) return CallNextHookEx(NULL, code, wp, lp);
        if (down) PostMessageW(g_main, WM_LEARNED, k->vkCode, (LPARAM)CurMods());
        return 1;
    }

    if (down) {
        UINT mods = CurMods();
        /* the chosen key, plus a fixed Ctrl+Alt+N that always works even when
           the F-row is owned by the laptop's firmware */
        if ((k->vkCode == g_hotVk && mods == g_hotMods) ||
            (k->vkCode == 'N' && mods == (1 | 2))) {
            g_ateVk = k->vkCode;
            PostMessageW(g_main, WM_HOTKEY, 1, 0);
            return 1;
        }
    } else if (g_ateVk && k->vkCode == g_ateVk) {
        g_ateVk = 0;
        return 1;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

static void HotkeyName(WCHAR *out)          /* out must hold >= 96 chars */
{
    WCHAR key[64];
    UINT sc;

    out[0] = 0;
    if (g_hotMods & 1) lstrcatW(out, L"Ctrl+");
    if (g_hotMods & 2) lstrcatW(out, L"Alt+");
    if (g_hotMods & 4) lstrcatW(out, L"Shift+");
    if (g_hotMods & 8) lstrcatW(out, L"Win+");
    key[0] = 0;
    sc = MapVirtualKeyW(g_hotVk, MAPVK_VK_TO_VSC);
    if (sc) GetKeyNameTextW((LONG)(sc << 16), key, 64);
    if (!key[0]) wsprintfW(key, L"key %u", g_hotVk);
    lstrcatW(out, key);
}

static void BindHotkey(void)
{
    if (g_useRegHotkey) {                   /* fallback path, no hook available */
        UINT m = MOD_NOREPEAT;
        UnregisterHotKey(g_main, 1);
        if (g_hotMods & 1) m |= MOD_CONTROL;
        if (g_hotMods & 2) m |= MOD_ALT;
        if (g_hotMods & 4) m |= MOD_SHIFT;
        if (g_hotMods & 8) m |= MOD_WIN;
        RegisterHotKey(g_main, 1, m, g_hotVk);
    }
}

/* ----------------------------------------------------------- show/hide/tray */

static void ShowApp(void)
{
    DWORD me, other;

    if (!IsWindowVisible(g_main)) ShowWindow(g_main, SW_SHOW);
    if (IsIconic(g_main)) ShowWindow(g_main, SW_RESTORE);

    me = GetCurrentThreadId();
    other = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    if (other && other != me) AttachThreadInput(other, me, TRUE);
    SetForegroundWindow(g_main);
    BringWindowToTop(g_main);
    if (other && other != me) AttachThreadInput(other, me, FALSE);

    SetFocus(g_edit);
}

static void HideApp(void)
{
    SaveAll();
    ShowWindow(g_main, SW_HIDE);
    Trim();
}

static void ToggleApp(void)
{
    if (IsWindowVisible(g_main) && !IsIconic(g_main) &&
        GetForegroundWindow() == g_main)
        HideApp();
    else
        ShowApp();
}

static void TrayAdd(HICON ic)
{
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd   = g_main;
    g_nid.uID    = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon  = ic;
    StrCpyN(g_nid.szTip, L"Tiny Notebook - press F8", 128);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void Balloon(const WCHAR *title, const WCHAR *text)
{
    g_nid.uFlags = NIF_INFO;
    StrCpyN(g_nid.szInfoTitle, title, 64);
    StrCpyN(g_nid.szInfo, text, 256);
    g_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
}

static void TrayMenu(void)
{
    HMENU m = CreatePopupMenu();
    POINT p;
    int cmd;

    WCHAR show[128], hk[96];

    if (!m) return;
    HotkeyName(hk);
    StrCpyN(show, L"Show\t", 128);
    lstrcatW(show, hk);
    AppendMenuW(m, MF_STRING, IDM_SHOW, show);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_SETKEY, L"Set shortcut key...");
    AppendMenuW(m, MF_STRING | (StartupOn() ? MF_CHECKED : 0), IDM_STARTUP,
                L"Start with Windows");
    AppendMenuW(m, MF_STRING, IDM_EXPORT, L"Export all notes to .txt");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT,  L"Exit");

    GetCursorPos(&p);
    SetForegroundWindow(g_main);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0,
                         g_main, NULL);
    DestroyMenu(m);
    if (cmd) SendMessageW(g_main, WM_COMMAND, cmd, 0);
}

/* ------------------------------------------------------------- edit subclass */

static void DeleteWordLeft(HWND hw)
{
    DWORD s = 0, e = 0;
    int line, li, col, i, got;
    WCHAR buf[1024];

    SendMessageW(hw, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    if (s != e) { SendMessageW(hw, EM_REPLACESEL, TRUE, (LPARAM)L""); return; }
    if (s == 0) return;

    line = (int)SendMessageW(hw, EM_LINEFROMCHAR, s, 0);
    li   = (int)SendMessageW(hw, EM_LINEINDEX, line, 0);
    col  = (int)s - li;

    if (col <= 0 || col >= 1023) {              /* line start / very long line */
        DWORD from = (s >= 2 && col == 0) ? s - 2 : s - 1;
        SendMessageW(hw, EM_SETSEL, (WPARAM)from, (LPARAM)s);
        SendMessageW(hw, EM_REPLACESEL, TRUE, (LPARAM)L"");
        return;
    }

    *(WORD *)buf = 1024;
    got = (int)SendMessageW(hw, EM_GETLINE, line, (LPARAM)buf);
    if (got < col) {
        SendMessageW(hw, EM_SETSEL, (WPARAM)(s - 1), (LPARAM)s);
        SendMessageW(hw, EM_REPLACESEL, TRUE, (LPARAM)L"");
        return;
    }

    i = col;
    while (i > 0 && (buf[i - 1] == L' ' || buf[i - 1] == L'\t')) i--;
    if (i > 0) {
        if (IsCharAlphaNumericW(buf[i - 1]))
            while (i > 0 && IsCharAlphaNumericW(buf[i - 1])) i--;
        else
            while (i > 0 && !IsCharAlphaNumericW(buf[i - 1]) &&
                   buf[i - 1] != L' ' && buf[i - 1] != L'\t') i--;
    }
    SendMessageW(hw, EM_SETSEL, (WPARAM)(li + i), (LPARAM)s);
    SendMessageW(hw, EM_REPLACESEL, TRUE, (LPARAM)L"");
}

static LRESULT CALLBACK EditProc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_KEYDOWN:
        if (wp == VK_BACK && (GetKeyState(VK_CONTROL) & 0x8000)) {
            DeleteWordLeft(hw);
            UpdateStatus();
            return 0;
        }
        break;
    case WM_KEYUP:
    case WM_LBUTTONUP:
        UpdateStatus();
        break;
    case WM_CHAR:
        if (wp == 0x7F) return 0;                 /* ctrl+backspace artifact */
        break;
    case WM_MOUSEWHEEL:
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            SendMessageW(g_main, WM_COMMAND,
                         ((short)HIWORD(wp) > 0) ? IDM_ZOOMIN : IDM_ZOOMOUT, 0);
            return 0;
        }
        break;
    }
    return CallWindowProcW(g_editProc, hw, m, wp, lp);
}

/* ------------------------------------------------------------- tabs subclass */

static LRESULT CALLBACK TabsProc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    TCHITTESTINFO ht;
    int i;

    switch (m) {
    case WM_MBUTTONUP:
        ht.pt.x = GET_X_LPARAM(lp);
        ht.pt.y = GET_Y_LPARAM(lp);
        i = (int)SendMessageW(hw, TCM_HITTEST, 0, (LPARAM)&ht);
        if (i >= 0) { SelectNote(i); CloseNote(i); }
        return 0;
    case WM_LBUTTONDBLCLK:
        ht.pt.x = GET_X_LPARAM(lp);
        ht.pt.y = GET_Y_LPARAM(lp);
        if ((int)SendMessageW(hw, TCM_HITTEST, 0, (LPARAM)&ht) < 0)
            NewNote();
        return 0;
    case WM_RBUTTONUP: {
        HMENU mn;
        POINT p;
        int cmd;
        ht.pt.x = GET_X_LPARAM(lp);
        ht.pt.y = GET_Y_LPARAM(lp);
        i = (int)SendMessageW(hw, TCM_HITTEST, 0, (LPARAM)&ht);
        if (i >= 0) SelectNote(i);
        mn = CreatePopupMenu();
        if (!mn) return 0;
        AppendMenuW(mn, MF_STRING, IDM_NEW,   L"New note\tCtrl+N");
        AppendMenuW(mn, MF_STRING | (i < 0 ? MF_GRAYED : 0), IDM_CLOSE,
                    L"Delete note\tCtrl+W");
        GetCursorPos(&p);
        cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0,
                             g_main, NULL);
        DestroyMenu(mn);
        if (cmd) SendMessageW(g_main, WM_COMMAND, cmd, 0);
        return 0;
    }
    }
    return CallWindowProcW(g_tabsProc, hw, m, wp, lp);
}

static void BuildEdit(void)            /* (re)creates the text area */
{
    RECT rc;
    DWORD st = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
               ES_NOHIDESEL | ES_WANTRETURN | ES_AUTOVSCROLL;

    if (!g_wrap) st |= WS_HSCROLL | ES_AUTOHSCROLL;
    if (g_edit) {
        PullFromEdit();
        DestroyWindow(g_edit);
        g_edit = NULL;
    }
    GetClientRect(g_main, &rc);
    g_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", NULL, st,
                             0, 0, rc.right, rc.bottom, g_main,
                             (HMENU)IDC_EDIT, g_inst, NULL);
    if (!g_edit) return;
    SendMessageW(g_edit, EM_SETLIMITTEXT, 0, 0);
    SendMessageW(g_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(Scale(2), Scale(2)));
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_fEdit, TRUE);
    g_editProc = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC,
                                            (LONG_PTR)EditProc);
}

/* ------------------------------------------------------------------ wndproc */

static void Zoom(int delta)
{
    int p = g_fontPt + delta;
    if (delta == 0) p = 10;
    if (p < 6) p = 6;
    if (p > 48) p = 48;
    if (p == g_fontPt) return;
    g_fontPt = p;
    MakeFonts();
    Layout();
    g_dirty = TRUE;
}

static LRESULT CALLBACK WndProc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {

    case WM_CREATE:
        return 0;

    case WM_SIZE:
        Layout();
        return 0;

    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = Scale(320);
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = Scale(200);
        return 0;

    case WM_SETFOCUS:
        SetFocus(g_edit);
        return 0;

    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        g_dpi = LOWORD(wp);
        MakeFonts();
        SetWindowPos(hw, NULL, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }

    case WM_HOTKEY:
        ToggleApp();
        return 0;

    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)lp;
        if (nh->hwndFrom == g_tabs) {
            if (nh->code == TCN_SELCHANGING) { PullFromEdit();
                                               if (g_cur >= 0) SetTabText(g_cur);
                                               return FALSE; }
            if (nh->code == TCN_SELCHANGE) {
                int i = (int)SendMessageW(g_tabs, TCM_GETCURSEL, 0, 0);
                if (i >= 0 && i != g_cur) PushToEdit(i);
                SetFocus(g_edit);
                return 0;
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (lp == (LPARAM)g_edit && HIWORD(wp) == EN_CHANGE) {
            g_dirty = TRUE;
            if (g_cur >= 0) {
                int len = GetWindowTextLengthW(g_edit);
                WCHAR line[TITLELEN + 4];
                WCHAR t[TITLELEN];
                int n = (int)SendMessageW(g_edit, EM_LINEINDEX, 0, 0);
                (void)n; (void)len;
                *(WORD *)line = TITLELEN + 4;
                n = (int)SendMessageW(g_edit, EM_GETLINE, 0, (LPARAM)line);
                MakeTitle(line, n, t);
                if (n >= TITLELEN + 3 && t[0]) { }         /* already elided */
                if (lstrcmpW(t, g_n[g_cur].title) != 0) {
                    StrCpyN(g_n[g_cur].title, t, TITLELEN);
                    SetTabText(g_cur);
                    Layout();
                }
            }
            SetTimer(hw, TIMER_SAVE, AUTOSAVE_MS, NULL);
            UpdateStatus();
            return 0;
        }
        if (id >= IDM_TAB1 && id < IDM_TAB1 + 9) {
            SelectNote(id - IDM_TAB1);
            SetFocus(g_edit);
            return 0;
        }
        switch (id) {
        case IDM_NEW:   NewNote(); return 0;
        case IDM_CLOSE: CloseNote(g_cur); return 0;
        case IDM_SAVE:  SaveAll(); return 0;
        case IDM_NEXT:  if (g_cnt) SelectNote((g_cur + 1) % g_cnt);
                        SetFocus(g_edit); return 0;
        case IDM_PREV:  if (g_cnt) SelectNote((g_cur + g_cnt - 1) % g_cnt);
                        SetFocus(g_edit); return 0;
        case IDM_HIDE:  HideApp(); return 0;
        case IDM_SHOW:  ShowApp(); return 0;
        case IDM_ZOOMIN:  Zoom(+1); return 0;
        case IDM_ZOOMOUT: Zoom(-1); return 0;
        case IDM_ZOOM0:   Zoom(0);  return 0;
        case IDM_EXPORT:  ExportAll(); return 0;
        case IDM_UNDO:    SendMessageW(g_edit, EM_UNDO, 0, 0); return 0;
        case IDM_CUT:     SendMessageW(g_edit, WM_CUT, 0, 0); return 0;
        case IDM_COPY:    SendMessageW(g_edit, WM_COPY, 0, 0); return 0;
        case IDM_PASTE:   SendMessageW(g_edit, WM_PASTE, 0, 0); return 0;
        case IDM_DEL:     SendMessageW(g_edit, WM_CLEAR, 0, 0); return 0;
        case IDM_SELALL:  SendMessageW(g_edit, EM_SETSEL, 0, -1); return 0;
        case IDM_TIME:    InsertTimeDate(); return 0;
        case IDM_WRAP:
            g_wrap = !g_wrap;
            BuildEdit();
            if (g_cur >= 0) { int c = g_cur; g_cur = -1; PushToEdit(c); }
            SyncMenuChecks();
            Layout();
            g_dirty = TRUE;
            SetFocus(g_edit);
            return 0;
        case IDM_STATUS:
            g_showStatus = !g_showStatus;
            SyncMenuChecks();
            Layout();
            g_dirty = TRUE;
            return 0;
        case IDM_ABOUT: {
            WCHAR hk[96], msg[512];
            HotkeyName(hk);
            StrCpyN(msg, L"Tiny Notebook 1.1\n\n"
                         L"A very small tabbed notepad.  Plain Win32, no C "
                         L"runtime, one thread.\n\nShow / hide shortcut:  ", 512);
            lstrcatW(msg, hk);
            lstrcatW(msg, L"\nAlways available:  Ctrl+Alt+N"
                          L"\n\nNotes are saved automatically to"
                          L"\n%APPDATA%\\TinyNotebook\\notes.dat");
            MessageBoxW(g_main, msg, L"About Tiny Notebook", MB_ICONINFORMATION);
            return 0;
        }
        case IDM_STARTUP: StartupSet(!StartupOn()); return 0;
        case IDM_SETKEY:
            if (!g_hook) {
                MessageBoxW(g_main,
                    L"The keyboard hook could not be installed, so the "
                    L"shortcut cannot be changed on this system.",
                    APPNAME, MB_ICONWARNING);
                return 0;
            }
            ShowApp();
            g_learning = TRUE;
            g_ateVk = 0;
            SetWindowTextW(hw, L"Press the key you want   -   Esc to cancel");
            SetTimer(hw, TIMER_LEARN, LEARN_MS, NULL);
            return 0;
        case IDM_EXIT:
            g_quitting = TRUE;
            DestroyWindow(hw);
            return 0;
        }
        return 0;
    }

    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP)  { ToggleApp(); return 0; }
        if (LOWORD(lp) == WM_RBUTTONUP)  { TrayMenu();  return 0; }
        return 0;

    case WM_TIMER:
        if (wp == TIMER_SAVE) { if (g_dirty) SaveAll(); KillTimer(hw, TIMER_SAVE); }
        if (wp == TIMER_LEARN) {                       /* never stay stuck */
            g_learning = FALSE;
            KillTimer(hw, TIMER_LEARN);
            SetWindowTextW(hw, APPNAME);
        }
        return 0;

    case WM_LEARNED: {
        UINT vk = (UINT)wp, mods = (UINT)lp;
        WCHAR hk[96];

        if (!g_learning) return 0;
        if (vk == VK_ESCAPE && !mods) {                /* cancelled */
        } else if (!mods && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') ||
                             vk == VK_SPACE || vk == VK_RETURN ||
                             vk == VK_BACK  || vk == VK_TAB)) {
            MessageBeep(MB_ICONWARNING);               /* would break typing */
            return 0;
        } else {
            g_hotVk = vk;
            g_hotMods = mods;
            BindHotkey();
            SaveAll();
            HotkeyName(hk);
            Balloon(APPNAME, hk);
        }
        g_learning = FALSE;
        KillTimer(hw, TIMER_LEARN);
        SetWindowTextW(hw, APPNAME);
        return 0;
    }

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_dirty) SaveAll();
        return 0;

    case WM_QUERYENDSESSION:
        SaveAll();
        return TRUE;

    case WM_ENDSESSION:
        if (wp) SaveAll();
        return 0;

    case WM_CLOSE:                       /* X button just hides: stay resident */
        HideApp();
        return 0;

    case WM_DESTROY:
        SaveAll();
        if (g_hook) UnhookWindowsHookEx(g_hook);
        if (g_useRegHotkey) UnregisterHotKey(hw, 1);
        UnregisterHotKey(hw, 2);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;

    default:
        if (m == g_msgShow && g_msgShow) { ShowApp(); return 0; }
        break;
    }
    return DefWindowProcW(hw, m, wp, lp);
}

/* --------------------------------------------------------------------- main */

static const ACCEL g_acc[] = {
    { FVIRTKEY | FCONTROL,            'N',        IDM_NEW     },
    { FVIRTKEY | FCONTROL,            'B',        IDM_PREV    },
    { FVIRTKEY | FCONTROL,            'W',        IDM_CLOSE   },
    { FVIRTKEY | FCONTROL,            'S',        IDM_SAVE    },
    { FVIRTKEY | FCONTROL,            'Q',        IDM_EXIT    },
    { FVIRTKEY | FCONTROL,            VK_TAB,     IDM_NEXT    },
    { FVIRTKEY | FCONTROL | FSHIFT,   VK_TAB,     IDM_PREV    },
    { FVIRTKEY | FCONTROL,            VK_NEXT,    IDM_NEXT    },
    { FVIRTKEY | FCONTROL,            VK_PRIOR,   IDM_PREV    },
    { FVIRTKEY,                       VK_ESCAPE,  IDM_HIDE    },
    { FVIRTKEY | FCONTROL,            VK_OEM_PLUS,  IDM_ZOOMIN  },
    { FVIRTKEY | FCONTROL,            VK_ADD,       IDM_ZOOMIN  },
    { FVIRTKEY | FCONTROL,            VK_OEM_MINUS, IDM_ZOOMOUT },
    { FVIRTKEY | FCONTROL,            VK_SUBTRACT,  IDM_ZOOMOUT },
    { FVIRTKEY | FCONTROL,            '0',        IDM_ZOOM0   },
    { FVIRTKEY | FCONTROL,            'A',        IDM_SELALL  },
    { FVIRTKEY,                       VK_F5,      IDM_TIME    },
    { FVIRTKEY | FCONTROL,            '1',        IDM_TAB1 + 0 },
    { FVIRTKEY | FCONTROL,            '2',        IDM_TAB1 + 1 },
    { FVIRTKEY | FCONTROL,            '3',        IDM_TAB1 + 2 },
    { FVIRTKEY | FCONTROL,            '4',        IDM_TAB1 + 3 },
    { FVIRTKEY | FCONTROL,            '5',        IDM_TAB1 + 4 },
    { FVIRTKEY | FCONTROL,            '6',        IDM_TAB1 + 5 },
    { FVIRTKEY | FCONTROL,            '7',        IDM_TAB1 + 6 },
    { FVIRTKEY | FCONTROL,            '8',        IDM_TAB1 + 7 },
    { FVIRTKEY | FCONTROL,            '9',        IDM_TAB1 + 8 },
};

static int AppMain(void)
{
    WNDCLASSEXW wc;
    INITCOMMONCONTROLSEX ic;
    HACCEL acc;
    MSG msg;
    FHDR h;
    HANDLE mtx;
    HICON icoBig, icoSmall;
    TCITEMW ti;
    int i, x, y, w, hh;
    BOOL firstRun;

    g_inst = GetModuleHandleW(NULL);
    g_msgShow = RegisterWindowMessageW(L"TinyNotebookShowWindow");

    /* one instance only - a second launch just pops the first one open */
    mtx = CreateMutexW(NULL, FALSE, L"TinyNotebook_SingleInstance_v1");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowW(CLASSNAME, NULL);
        if (old) PostMessageW(old, g_msgShow, 0, 0);
        return 0;
    }

    ic.dwSize = sizeof(ic);
    ic.dwICC  = ICC_TAB_CLASSES | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&ic);

    BuildPaths();
    firstRun = (GetFileAttributesW(g_file) == INVALID_FILE_ATTRIBUTES);
    LoadAll(&h);

    icoBig   = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    icoSmall = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXSMICON),
                                 GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    if (!icoBig)   icoBig   = LoadIconW(NULL, IDI_APPLICATION);
    if (!icoSmall) icoSmall = icoBig;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = g_inst;
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = CLASSNAME;
    wc.hIcon         = icoBig;
    wc.hIconSm       = icoSmall;
    if (!RegisterClassExW(&wc)) return 1;

    x  = h.w ? h.x : CW_USEDEFAULT;
    y  = h.w ? h.y : CW_USEDEFAULT;
    w  = h.w ? h.w : CW_USEDEFAULT;
    hh = h.h ? h.h : CW_USEDEFAULT;

    g_main = CreateWindowExW(0, CLASSNAME, APPNAME,
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             x, y, w, hh, NULL, BuildMenu(), g_inst, NULL);
    if (!g_main) return 1;

    ReadDpi();

    if (!h.w) {                       /* no saved geometry: big and centred */
        RECT wa;
        int dw = Scale(1040), dh = Scale(720);
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
            int aw = wa.right - wa.left, ah = wa.bottom - wa.top;
            if (dw > aw - Scale(40)) dw = aw - Scale(40);
            if (dh > ah - Scale(40)) dh = ah - Scale(40);
            SetWindowPos(g_main, NULL, wa.left + (aw - dw) / 2,
                         wa.top + (ah - dh) / 2, dw, dh,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            SetWindowPos(g_main, NULL, 0, 0, dw, dh,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    g_tabs = CreateWindowExW(0, WC_TABCONTROLW, NULL,
                             WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS |
                             TCS_FOCUSNEVER | TCS_HOTTRACK | TCS_TABS,
                             0, 0, 0, 0, g_main, (HMENU)IDC_TABS, g_inst, NULL);

    g_status = CreateWindowExW(0, STATUSCLASSNAMEW, NULL,
                               WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                               0, 0, 0, 0, g_main, NULL, g_inst, NULL);
    if (!g_tabs) return 1;

    g_tabsProc = (WNDPROC)SetWindowLongPtrW(g_tabs, GWLP_WNDPROC,
                                            (LONG_PTR)TabsProc);
    MakeFonts();
    BuildEdit();
    if (!g_edit) return 1;
    SyncMenuChecks();

    ti.mask = TCIF_TEXT;
    for (i = 0; i < g_cnt; i++) {
        ti.pszText = g_n[i].title;
        SendMessageW(g_tabs, TCM_INSERTITEMW, i, (LPARAM)&ti);
    }
    if (g_cnt == 0) {
        NewNote();
    } else {
        i = (int)h.cur;
        if (i < 0 || i >= g_cnt) i = 0;
        SendMessageW(g_tabs, TCM_SETCURSEL, i, 0);
        PushToEdit(i);
    }
    Layout();

    TrayAdd(icoSmall);

    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KbdHook, g_inst, 0);
    if (!g_hook) {
        g_useRegHotkey = TRUE;
        BindHotkey();
    }
    /* Ctrl+Alt+N is registered as well, so there is always one shortcut that
       works even if the hook is refused or the F-row belongs to the laptop. */
    RegisterHotKey(g_main, 2, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N');
    if (firstRun) {
        WCHAR hk[96], msg[160];
        HotkeyName(hk);
        StrCpyN(msg, L"Press ", 160);
        lstrcatW(msg, hk);
        lstrcatW(msg, L" (or Ctrl+Alt+N) anywhere to show or hide it.");
        Balloon(L"Tiny Notebook is running", msg);
    }

    if (firstRun) {
        ShowWindow(g_main, (h.flags & 1) ? SW_SHOWMAXIMIZED : SW_SHOW);
        SetFocus(g_edit);
    }
    Trim();

    acc = CreateAcceleratorTableW((LPACCEL)g_acc,
                                  (int)(sizeof(g_acc) / sizeof(g_acc[0])));

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorW(g_main, acc, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}

void __stdcall WinMainCRTStartup(void)
{
    ExitProcess((UINT)AppMain());
}
