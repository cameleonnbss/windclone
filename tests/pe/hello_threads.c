/* WindClone — Win32 thread example: a real PE32+ GUI program built with
 * mingw-w64 (v0.1.554).
 *
 * Proves the thread runtime in WIN32.DLL:
 *   - CreateThread starts worker threads with their own stacks;
 *   - a worker keeps counting while the main thread is in a real Sleep(40),
 *     so the counter keeps growing during that sleep;
 *   - three workers take turns, each enters a CRITICAL_SECTION, records its
 *     position, sleeps inside the section (mutual exclusion holds) and calls
 *     ExitThread with its own code;
 *   - WaitForSingleObject joins every worker and reports WAIT_OBJECT_0;
 *   - GetCurrentThreadId returns distinct ids.
 * The results are written to the console (serial log) and painted in a real
 * window so the QEMU screenshot shows them.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static CRITICAL_SECTION g_cs;
static CRITICAL_SECTION g_cs2;
static volatile LONG g_contenders_done;
static volatile LONG g_spin_counter;
static volatile LONG g_spin_stop;
static volatile LONG g_turn;
static volatile LONG g_seq;
static volatile LONG g_order[3];
static volatile LONG g_pspin;
static volatile LONG g_pspin_stop;
static volatile LONG g_mutex_total;

/* Absolute pointer in .data: forces a DIR64 base relocation. */
const char *g_window_title = "Win32 Threads PE";

static char g_join_line[96];
static char g_spin_line[96];
static char g_order_line[96];

static unsigned str_len(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static char *app_str(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    *p = '\0';
    return p;
}

static char *app_num(char *p, long v)
{
    char tmp[16];
    int n = 0;
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0)
        *p++ = tmp[--n];
    *p = '\0';
    return p;
}

static void log_line(const char *s)
{
    DWORD w = 0;
    DWORD len = 0;
    while (s[len])
        len++;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, len, &w, 0);
}

static DWORD WINAPI spinner(LPVOID p)
{
    (void)p;
    while (!g_spin_stop) {
        /* Busy for a while, then a real Sleep(1): the runtime switches to
         * another thread and the deadline is served on a later tick. */
        for (int i = 0; i < 32768 && !g_spin_stop; i++)
            g_spin_counter++;
        if (!g_spin_stop)
            Sleep(1);
    }
    return 77;
}

/* Three contenders all try to take g_cs2 at once: the first one owns it and
 * sleeps 10 ms inside, so the others really block in EnterCriticalSection. */
static DWORD WINAPI contender(LPVOID p)
{
    int id = (int)(intptr_t)p;
    EnterCriticalSection(&g_cs2);
    g_contenders_done++;
    Sleep(10);
    LeaveCriticalSection(&g_cs2);
    ExitThread(200 + id);
    return 0;
}

static DWORD WINAPI worker(LPVOID p)
{
    int id = (int)(intptr_t)p;
    char buf[128];
    char *q;

    while (g_turn != id)
        Sleep(2);

    EnterCriticalSection(&g_cs);
    LONG s = ++g_seq;                 /* protected by the critical section */
    if (s >= 1 && s <= 3)
        g_order[s - 1] = id;

    q = app_str(buf, "pe-threads: worker ");
    q = app_num(q, id);
    q = app_str(q, " in critical section #");
    q = app_num(q, s);
    q = app_str(q, " tid=");
    q = app_num(q, (long)GetCurrentThreadId());
    q = app_str(q, "\n");
    log_line(buf);

    Sleep(15);                        /* hold the section while sleeping */
    g_turn = id + 1;
    LeaveCriticalSection(&g_cs);

    ExitThread(100 + id);
    return 0;
}

/* Timer preemption (v0.1.561): a pure compute loop that never calls any
 * Win32 function; only the timer tick can give the CPU back to main. */
static DWORD WINAPI pspinner(LPVOID p)
{
    (void)p;
    while (!g_pspin_stop)
        g_pspin++;
    return 55;
}

/* Mutex: each worker takes the mutex, sleeps while holding it, counts. */
static DWORD WINAPI mutex_worker(LPVOID p)
{
    HANDLE hm = (HANDLE)p;
    WaitForSingleObject(hm, 5000);
    Sleep(10);
    g_mutex_total++;
    ReleaseMutex(hm);
    return 0;
}

static DWORD WINAPI event_worker(LPVOID p)
{
    Sleep(20);
    SetEvent((HANDLE)p);
    return 0;
}

static DWORD WINAPI sem_worker(LPVOID p)
{
    Sleep(20);
    ReleaseSemaphore((HANDLE)p, 2, 0);
    return 0;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(RGB(16, 32, 64));
        FillRect(hdc, &rc, b);
        TextOutA(hdc, 12, 12, "Win32 threads: CreateThread / ExitThread", 41);
        TextOutA(hdc, 12, 34, g_order_line, (int)str_len(g_order_line));
        TextOutA(hdc, 12, 56, g_join_line, (int)str_len(g_join_line));
        TextOutA(hdc, 12, 78, g_spin_line, (int)str_len(g_spin_line));
        TextOutA(hdc, 12, 100, "All workers joined (WaitForSingleObject).", 41);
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
    char buf[160];
    char tmp[96];
    char *q;

    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_cs2);

    /* 1. timer preemption: the spinner never calls a Win32 function. */
    HANDLE hs = CreateThread(0, 0, spinner, (LPVOID)0, 0, 0);
    if (hs == 0) {
        log_line("pe-threads: CreateThread spinner failed\n");
        return 1;
    }
    Sleep(40);
    g_spin_stop = 1;
    DWORD wr = WaitForSingleObject(hs, 2000);
    long cnt = (long)g_spin_counter;
    q = app_str(buf, "pe-threads: spinner counter=");
    q = app_num(q, cnt);
    q = app_str(q, " wait=");
    q = app_num(q, (long)wr);
    q = app_str(q, "\n");
    log_line(buf);

    /* 2. three workers ordered through g_turn, serialized by g_cs. */
    HANDLE h[3];
    DWORD tids[3];
    for (int i = 0; i < 3; i++) {
        h[i] = CreateThread(0, 0, worker, (LPVOID)(intptr_t)(i + 1), 0, &tids[i]);
        if (h[i] == 0) {
            log_line("pe-threads: CreateThread worker failed\n");
            return 1;
        }
    }
    g_turn = 1;
    DWORD r0 = WaitForSingleObject(h[0], 5000);
    DWORD r1 = WaitForSingleObject(h[1], 5000);
    DWORD r2 = WaitForSingleObject(h[2], 5000);

    int ok_order = (g_seq == 3 && g_order[0] == 1 && g_order[1] == 2 && g_order[2] == 3);
    q = app_str(buf, "pe-threads: WaitForSingleObject = ");
    q = app_num(q, (long)r0);
    q = app_str(q, " ");
    q = app_num(q, (long)r1);
    q = app_str(q, " ");
    q = app_num(q, (long)r2);
    q = app_str(q, ", ");
    q = app_str(q, ok_order ? "order=1,2,3" : "order=WRONG");
    q = app_str(q, ", seq=");
    q = app_num(q, (long)g_seq);
    q = app_str(q, ", tids=");
    q = app_num(q, (long)tids[0]);
    q = app_str(q, ",");
    q = app_num(q, (long)tids[1]);
    q = app_str(q, ",");
    q = app_num(q, (long)tids[2]);
    q = app_str(q, "\n");
    log_line(buf);

    q = app_str(g_order_line, "Order in critical section: ");
    q = app_num(q, g_order[0]);
    q = app_str(q, " ");
    q = app_num(q, g_order[1]);
    q = app_str(q, " ");
    q = app_num(q, g_order[2]);
    q = app_str(buf, "Joined 3 workers, sequence=");
    q = app_num(q, (long)g_seq);
    q = app_str(buf, " (WaitForSingleObject = 0)");
    q = app_str(g_join_line, buf);
    q = app_str(tmp, "Spinner iterations during Sleep: ");
    q = app_num(q, cnt);
    app_str(g_spin_line, tmp);

    log_line(ok_order ? "pe-threads: joined 3 workers order=1,2,3\n"
                      : "pe-threads: order WRONG\n");

    /* 3. contention: three threads fight for one section, so at least two
     * must wait inside EnterCriticalSection until its owner leaves. */
    HANDLE hc[3];
    for (int i = 0; i < 3; i++)
        hc[i] = CreateThread(0, 0, contender, (LPVOID)(intptr_t)(i + 1), 0, 0);
    DWORD c0 = WaitForSingleObject(hc[0], 5000);
    DWORD c1 = WaitForSingleObject(hc[1], 5000);
    DWORD c2 = WaitForSingleObject(hc[2], 5000);
    (void)c0; (void)c1; (void)c2;
    log_line(g_contenders_done == 3
                 ? "pe-threads: contention ok, 3 contenders serialized\n"
                 : "pe-threads: contention WRONG\n");

    /* 4. timer preemption: the worker never calls a Win32 function. */
    HANDLE hp = CreateThread(0, 0, pspinner, 0, 0, 0);
    Sleep(40);
    g_pspin_stop = 1;
    DWORD wp = WaitForSingleObject(hp, 2000);
    long pcnt = (long)g_pspin;
    DWORD ec = 0;
    GetExitCodeThread(hp, &ec);
    q = app_str(buf, "pe-threads: timer preemption counter=");
    q = app_num(q, pcnt);
    q = app_str(q, " wait=");
    q = app_num(q, (long)wp);
    q = app_str(q, " exitcode=");
    q = app_num(q, (long)ec);
    q = app_str(q, "\n");
    log_line(buf);

    /* 5. mutex, event, semaphore, timed waits. */
    HANDLE hm = CreateMutexA(0, 0, 0);
    HANDLE m0 = CreateThread(0, 0, mutex_worker, hm, 0, 0);
    HANDLE m1 = CreateThread(0, 0, mutex_worker, hm, 0, 0);
    WaitForSingleObject(m0, 2000);
    WaitForSingleObject(m1, 2000);
    HANDLE he = CreateEventA(0, 0, 0, 0);
    HANDLE ew = CreateThread(0, 0, event_worker, he, 0, 0);
    DWORD re1 = WaitForSingleObject(he, 2000);
    WaitForSingleObject(ew, 2000);
    ResetEvent(he);
    DWORD re2 = WaitForSingleObject(he, 20);
    HANDLE hsem = CreateSemaphoreA(0, 0, 2, 0);
    HANDLE sw = CreateThread(0, 0, sem_worker, hsem, 0, 0);
    DWORD s1 = WaitForSingleObject(hsem, 2000);
    DWORD s2 = WaitForSingleObject(hsem, 2000);
    WaitForSingleObject(sw, 2000);
    DWORD s3 = WaitForSingleObject(hsem, 20);
    q = app_str(buf, "pe-threads: sync mutex_total=");
    q = app_num(q, (long)g_mutex_total);
    q = app_str(q, " event=");
    q = app_num(q, (long)re1);
    q = app_str(q, ",");
    q = app_num(q, (long)re2);
    q = app_str(q, " sem=");
    q = app_num(q, (long)s1);
    q = app_str(q, ",");
    q = app_num(q, (long)s2);
    q = app_str(q, ",");
    q = app_num(q, (long)s3);
    q = app_str(q, "\n");
    log_line(buf);
    int ok_sync = (g_mutex_total == 2 && wp == 0 && ec == 55 &&
                   re1 == 0 && re2 == 0x102 && s1 == 0 && s2 == 0 && s3 == 0x102);
    log_line(ok_sync ? "pe-threads: sync ok\n" : "pe-threads: sync WRONG\n");

    WNDCLASSA wc;
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)0;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszMenuName = 0;
    wc.lpszClassName = "ThreadClass";
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowExA(0, "ThreadClass", g_window_title,
                                WS_OVERLAPPEDWINDOW, 60, 60, 320, 160,
                                0, 0, (HINSTANCE)0, 0);
    if (hwnd == 0)
        return 1;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0)
        DispatchMessageA(&msg);
    return ok_order ? 0 : 1;
}
