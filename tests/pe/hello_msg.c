/* WindClone — exemple messages de fenetre (lot 0.1.953).
 *
 * Console PE32+ qui cree deux fenetres et prouve les messages reels :
 *   - WM_PAINT avec zone invalide suivie : UpdateWindow, InvalidateRect d'un
 *     rectangle precis, BeginPaint/EndPaint (rcPaint, fErase, HDC reel) et
 *     aucune peinture sans nouvelle invalidation ;
 *   - WM_COMMAND depuis un bouton (SendMessage BM_CLICK -> id 101, code 0,
 *     lParam = hwnd du bouton) ;
 *   - WM_NOTIFY depuis un LISTVIEW (NMHDR : hwndFrom, idFrom 102, code -101)
 *     apres LVM_SETITEMSTATE ;
 *   - SendMessage synchrone vers une autre fenetre avec valeur de retour et
 *     PostMessage vers cette meme fenetre ;
 *   - SetTimer/KillTimer : WM_TIMER id 7 dans la procedure de fenetre et
 *     rappel TIMERPROC par DispatchMessage.
 * Chaque verification ecrit une ligne `pe-msg: ...` sur la console, lue par
 * tools/qemu/test-pe-msg.py sur le journal serie.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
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

const char *msg_tag = "pe-msg: start\n";

static HANDLE hout;
static HWND g_a, g_b, g_btn, g_lv;
static int paint_a_count, paint_b_count;
static int cmd_id, cmd_code, cmd_lp_ok;
static int notify_ok, notify_id;
static int app1_flag, app2_flag;
static int timer_a_count, timerproc_count;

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

static void say_signed(int v)
{
    if (v < 0) {
        say("-");
        say_num((unsigned)(-v));
    } else {
        say_num((unsigned)v);
    }
}

static void say_rect(const RECT *r)
{
    say_num((unsigned)r->left);
    say(",");
    say_num((unsigned)r->top);
    say(",");
    say_num((unsigned)r->right);
    say(",");
    say_num((unsigned)r->bottom);
}

static LRESULT CALLBACK WndProcA(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paint_a_count++;
        HBRUSH b = CreateSolidBrush(RGB(10, 20, 30));
        FillRect(dc, &ps.rcPaint, b);
        DeleteObject(b);
        EndPaint(hwnd, &ps);
        say("pe-msg: paintA count=");
        say_num((unsigned)paint_a_count);
        say(" rect=");
        say_rect(&ps.rcPaint);
        say(" erase=");
        say_num((unsigned)(ps.fErase != 0));
        say(ps.hdc != 0 ? " hdc=ok" : " hdc=FAIL");
        say("\n");
        return 0;
    }
    case WM_COMMAND:
        cmd_id = (int)LOWORD(wp);
        cmd_code = (int)HIWORD(wp);
        cmd_lp_ok = ((HWND)lp == g_btn);
        say("pe-msg: WM_COMMAND id=");
        say_num((unsigned)cmd_id);
        say(" code=");
        say_num((unsigned)cmd_code);
        say(cmd_lp_ok ? " lparam=ok\n" : " lparam=FAIL\n");
        return 0;
    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)lp;
        notify_id = (int)nh->idFrom;
        notify_ok = (nh->hwndFrom == g_lv && nh->idFrom == 102 &&
                     (unsigned)nh->code == 0xFFFFFF9Bu);
        say("pe-msg: WM_NOTIFY id=");
        say_num((unsigned)nh->idFrom);
        say(" code=");
        say_signed((int)nh->code);
        say(nh->hwndFrom == g_lv ? " hwnd=ok\n" : " hwnd=FAIL\n");
        return 0;
    }
    case WM_TIMER:
        if (wp == 7) {
            timer_a_count++;
            say("pe-msg: WM_TIMER id=7 count=");
            say_num((unsigned)timer_a_count);
            say("\n");
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WndProcB(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paint_b_count++;
        EndPaint(hwnd, &ps);
        say("pe-msg: paintB count=");
        say_num((unsigned)paint_b_count);
        say(ps.hdc != 0 ? " hdc=ok\n" : " hdc=FAIL\n");
        return 0;
    }
    case WM_APP + 1:
        app1_flag = 1;
        say("pe-msg: B got WM_APP+1 w=");
        say_num((unsigned)wp);
        say(" l=");
        say_num((unsigned)lp);
        say("\n");
        return 0x1234;
    case WM_APP + 2:
        app2_flag = 1;
        say("pe-msg: B got WM_APP+2 w=");
        say_num((unsigned)wp);
        say(" l=");
        say_num((unsigned)lp);
        say("\n");
        return 0;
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

static int pump_until(int *counter, int target, int max_ms)
{
    MSG msg;
    for (int i = 0; i < max_ms / 10; i++) {
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
            if (*counter >= target)
                return 1;
        }
        if (*counter >= target)
            return 1;
        Sleep(10);
    }
    return *counter >= target;
}

static VOID CALLBACK MsgTimerProc(HWND hwnd, UINT msg, UINT_PTR id, DWORD tick)
{
    (void)hwnd;
    (void)msg;
    (void)id;
    (void)tick;
    timerproc_count++;
    say("pe-msg: timerproc count=");
    say_num((unsigned)timerproc_count);
    say("\n");
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(msg_tag);

    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = WndProcA;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "MsgClassA";
    int ok = RegisterClassA(&wc) != 0;
    wc.lpfnWndProc = WndProcB;
    wc.lpszClassName = "MsgClassB";
    ok = RegisterClassA(&wc) != 0 && ok;

    g_a = CreateWindowExA(0, "MsgClassA", "Messages A", WS_OVERLAPPEDWINDOW,
                          40, 40, 360, 260, 0, 0, 0, 0);
    g_b = CreateWindowExA(0, "MsgClassB", "Messages B", WS_OVERLAPPEDWINDOW,
                          440, 120, 300, 200, 0, 0, 0, 0);
    g_btn = CreateWindowExA(0, "BUTTON", "OK",
                            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                            20, 20, 80, 28, g_a, (HMENU)(UINT_PTR)101, 0, 0);
    g_lv = CreateWindowExA(0, "SysListView32", "",
                           WS_CHILD | WS_VISIBLE,
                           20, 60, 240, 100, g_a, (HMENU)(UINT_PTR)102, 0, 0);
    ok = ok && g_a != 0 && g_b != 0 && g_btn != 0 && g_lv != 0;
    if (!ok) {
        say("pe-msg: window FAIL\n");
        say("pe-msg: all FAIL\n");
        ExitProcess(1);
    }

    ShowWindow(g_a, SW_SHOW);
    ShowWindow(g_b, SW_SHOW);

    /* --- 1. WM_PAINT initial synchrone des deux fenetres ---------------- */
    UpdateWindow(g_a);
    UpdateWindow(g_b);
    int init_ok = paint_a_count == 1 && paint_b_count == 1;
    say("pe-msg: paint initial A=1 B=1 ");
    say(init_ok ? "ok\n" : "FAIL\n");

    /* --- 2. InvalidateRect d'un rectangle + UpdateWindow ---------------- */
    RECT rc;
    rc.left = 10;
    rc.top = 20;
    rc.right = 60;
    rc.bottom = 70;
    InvalidateRect(g_a, &rc, TRUE);
    UpdateWindow(g_a);
    int inv_ok = paint_a_count == 2;
    say("pe-msg: paint invalidate ");
    say(inv_ok ? "ok\n" : "FAIL\n");
    /* Fenetre validee par BeginPaint : UpdateWindow ne repeint plus. */
    UpdateWindow(g_a);
    int val_ok = paint_a_count == 2;
    say("pe-msg: paint validate ");
    say(val_ok ? "ok\n" : "FAIL\n");

    /* --- 3. WM_COMMAND depuis le bouton (BM_CLICK) ---------------------- */
    cmd_id = 0;
    cmd_code = -1;
    cmd_lp_ok = 0;
    LRESULT br = SendMessageA(g_btn, BM_CLICK, 0, 0);
    pump_until(&cmd_id, 1, 3000);
    int cmd_ok = br == 1 && cmd_id == 101 && cmd_code == 0 && cmd_lp_ok;
    say("pe-msg: WM_COMMAND ");
    say(cmd_ok ? "ok\n" : "FAIL\n");

    /* --- 4. WM_NOTIFY depuis le LISTVIEW (LVM_SETITEMSTATE) ------------- */
    LVCOLUMNA col;
    ZeroMemory(&col, sizeof col);
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = 120;
    col.pszText = "Nom";
    SendMessageA(g_lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    LVITEMA it;
    ZeroMemory(&it, sizeof it);
    it.mask = LVIF_TEXT;
    it.iItem = 0;
    it.iSubItem = 0;
    it.pszText = "ligne-0";
    SendMessageA(g_lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
    notify_ok = 0;
    notify_id = 0;
    LVITEMA stit;
    ZeroMemory(&stit, sizeof stit);
    stit.state = LVIS_SELECTED;
    stit.stateMask = LVIS_SELECTED;
    SendMessageA(g_lv, LVM_SETITEMSTATE, 0, (LPARAM)&stit);
    pump_until(&notify_ok, 1, 3000);
    int not_ok = notify_ok && notify_id == 102;
    say("pe-msg: WM_NOTIFY ");
    say(not_ok ? "ok\n" : "FAIL\n");

    /* --- 5. SendMessage / PostMessage vers l'autre fenetre ------------- */
    app1_flag = 0;
    LRESULT sr = SendMessageA(g_b, WM_APP + 1, 0x11, 0x22);
    int send_ok = app1_flag && sr == 0x1234;
    say("pe-msg: SendMessage B ret=");
    say_num((unsigned)sr);
    say(" ");
    say(send_ok ? "ok\n" : "FAIL\n");

    app2_flag = 0;
    LRESULT pr = PostMessageA(g_b, WM_APP + 2, 0x33, 0x44);
    pump_until(&app2_flag, 1, 3000);
    int post_ok = pr != 0 && app2_flag;
    say("pe-msg: PostMessage B ");
    say(post_ok ? "ok\n" : "FAIL\n");

    /* --- 6. SetTimer/KillTimer : WM_TIMER dans la procedure ------------- */
    timer_a_count = 0;
    UINT_PTR t1 = SetTimer(g_a, 7, 100, 0);
    int t1_ok = t1 == 7 && pump_until(&timer_a_count, 2, 5000);
    int k1 = (int)KillTimer(g_a, 7);
    int at_kill = timer_a_count;
    pump_for(300);
    int stopped1 = timer_a_count == at_kill;
    say("pe-msg: timer id=7 count=");
    say_num((unsigned)timer_a_count);
    say(k1 ? " killed=ok" : " killed=FAIL");
    say(stopped1 ? " stopped=ok\n" : " stopped=FAIL\n");

    /* --- 7. SetTimer avec TIMERPROC appele par DispatchMessage ---------- */
    timerproc_count = 0;
    UINT_PTR t2 = SetTimer(0, 0, 100, MsgTimerProc);
    int t2_ok = t2 != 0 && pump_until(&timerproc_count, 2, 5000);
    int k2 = (int)KillTimer(0, t2);
    int at_kill2 = timerproc_count;
    pump_for(300);
    int stopped2 = timerproc_count == at_kill2;
    say("pe-msg: timerproc count=");
    say_num((unsigned)timerproc_count);
    say(k2 ? " killed=ok" : " killed=FAIL");
    say(stopped2 ? " stopped=ok\n" : " stopped=FAIL\n");

    int all = init_ok && inv_ok && val_ok && cmd_ok && not_ok &&
              send_ok && post_ok && t1_ok && stopped1 && t2_ok && stopped2;
    say(all ? "pe-msg: all ok\n" : "pe-msg: all FAIL\n");
    ExitProcess(all ? 0 : 1);
}
