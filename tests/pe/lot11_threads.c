/* WindClone — lot 0.1.827: real Win32 threads + named shared memory.
 *
 * 1. Parent creates a named section with CreateFileMappingA(INVALID_HANDLE_VALUE,
 *    ..., "WC_Lot11Shared") and maps it.
 * 2. Three workers increment the shared counter 1000 times each:
 *    - A (CreateThread) first busy-waits with no Win32 call until B sets a flag:
 *      only timer preemption between threads can let B run;
 *    - B (_beginthreadex) sleeps 200 ms, sets the flag, increments and leaves
 *      through _endthreadex(42);
 *    - C (CreateThread) increments and returns 43.
 * 3. WaitForMultipleObjects times out (258) on {unsignaled event, A}, then
 *    wait-all on {event, A, B, C} returns 0 when B set the event and all three
 *    threads exited. WaitForSingleObject(A) and GetExitCodeThread report
 *    41/42/43, and the shared counter is 3000.
 * 4. CreateProcessA runs Lot11SharedReader.exe, which opens the same named
 *    object with OpenFileMappingA, maps it and reads counter=3000.
 * 5. UnmapViewOfFile alone keeps the object alive (handle still open); the
 *    last CloseHandle releases it, and OpenFileMappingA then fails with
 *    ERROR_FILE_NOT_FOUND (2).
 *
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

extern uintptr_t __cdecl _beginthreadex(void *, unsigned,
                                        unsigned (__stdcall *)(void *),
                                        void *, unsigned, unsigned *);
extern void __cdecl _endthreadex(unsigned);

#define SHARED_NAME "WC_Lot11Shared"
struct shared {
    volatile LONG counter;
    volatile LONG child_seen;
    volatile LONG child_wrote;
};

static HANDLE hout;
static int fails;
static struct shared *g_sh;
static CRITICAL_SECTION g_cs;
static volatile LONG g_start;
static HANDLE g_ev;

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}
static void say(const char *s)
{
    DWORD w = 0;
    WriteFile(hout, s, slen(s), &w, 0);
}
static void say_num(unsigned v)
{
    char b[16];
    int n = 0;
    if (v == 0)
        b[n++] = '0';
    else {
        char t[16];
        int k = 0;
        while (v > 0) {
            t[k++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (k > 0)
            b[n++] = t[--k];
    }
    b[n] = '\0';
    say(b);
}
static void verdict(const char *what, int ok)
{
    say("pe-threads: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static void verdict_num(const char *what, unsigned got, unsigned want)
{
    say("pe-threads: ");
    say(what);
    say("=");
    say_num(got);
    if (got == want) {
        say(" ok\n");
    } else {
        say(" want=");
        say_num(want);
        say(" FAIL\n");
        fails++;
    }
}
static void bump(void)
{
    EnterCriticalSection(&g_cs);
    g_sh->counter++;
    LeaveCriticalSection(&g_cs);
}

/* A: pure compute spin with no Win32 call until B runs and sets g_start. */
static DWORD WINAPI spin_worker(LPVOID p)
{
    (void)p;
    while (!g_start) {
        /* timer tick must preempt this thread and let B run */
    }
    for (int i = 0; i < 1000; i++)
        bump();
    return 41;
}

/* B: started through _beginthreadex and ends through _endthreadex. */
static unsigned __stdcall begin_worker(void *p)
{
    (void)p;
    Sleep(200);
    g_start = 1;
    for (int i = 0; i < 1000; i++)
        bump();
    SetEvent(g_ev);
    _endthreadex(42);
    return 0;
}

/* C: ordinary CreateThread worker returning normally. */
static DWORD WINAPI third_worker(LPVOID p)
{
    (void)p;
    for (int i = 0; i < 1000; i++)
        bump();
    return 43;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    InitializeCriticalSection(&g_cs);
    g_ev = CreateEventA(0, TRUE, FALSE, 0);
    verdict("create event", g_ev != 0);

    HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE,
                                   0, 4096, SHARED_NAME);
    verdict("create named mapping", hm != 0);
    char *view = (char *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
    verdict("map named mapping", view != 0);
    if (hm == 0 || view == 0 || g_ev == 0) {
        say("pe-threads: done FAIL\n");
        ExitProcess(1);
    }
    for (unsigned i = 0; i < sizeof(struct shared); i++)
        view[i] = 0;
    g_sh = (struct shared *)view;
    g_sh->counter = 0;
    g_sh->child_seen = 0;
    g_sh->child_wrote = 0;

    DWORD tid_a = 0, tid_c = 0;
    unsigned tid_b = 0;
    HANDLE hA = CreateThread(0, 0, spin_worker, 0, 0, &tid_a);
    verdict("CreateThread worker A", hA != 0);
    HANDLE hB = (HANDLE)_beginthreadex(0, 0, begin_worker, 0, 0, &tid_b);
    verdict("_beginthreadex worker B", hB != 0);
    HANDLE hC = CreateThread(0, 0, third_worker, 0, 0, &tid_c);
    verdict("CreateThread worker C", hC != 0);
    verdict("distinct thread ids", tid_a != 0 && tid_b != 0 && tid_c != 0 &&
                                   tid_a != tid_b && tid_b != tid_c &&
                                   tid_a != tid_c);

    /* Mixed wait set {event, thread A}: timeout while A is still spinning and
     * the event is unsignaled. */
    HANDLE w1[2];
    w1[0] = g_ev;
    w1[1] = hA;
    DWORD r = WaitForMultipleObjects(2, w1, FALSE, 20);
    verdict_num("mixed timeout", r, WAIT_TIMEOUT);

    /* Mixed wait-all {event, A, B, C}: wakes when B set the event and all
     * three threads exited (thread exits must wake the blocked main thread). */
    HANDLE w2[4];
    w2[0] = g_ev;
    w2[1] = hA;
    w2[2] = hB;
    w2[3] = hC;
    DWORD tw0 = GetTickCount();
    r = WaitForMultipleObjects(4, w2, TRUE, 5000);
    DWORD tw1 = GetTickCount();
    verdict_num("mixed wait-all", r, WAIT_OBJECT_0);
    say("pe-threads: wait-all elapsed ms=");
    say_num(tw1 - tw0);
    say("\n");
    verdict("mixed wait-all prompt (< 2000 ms)", (tw1 - tw0) < 2000);

    verdict_num("wait single A", WaitForSingleObject(hA, 1000), WAIT_OBJECT_0);
    DWORD ca = 0, cb = 0, cc = 0;
    verdict("GetExitCodeThread A", GetExitCodeThread(hA, &ca) != 0);
    verdict_num("exit code A", ca, 41);
    verdict("GetExitCodeThread B", GetExitCodeThread(hB, &cb) != 0);
    verdict_num("exit code B", cb, 42);
    verdict("GetExitCodeThread C", GetExitCodeThread(hC, &cc) != 0);
    verdict_num("exit code C", cc, 43);
    verdict_num("counter", (unsigned)g_sh->counter, 3000);

    /* Second process: open the same named object and read the counter. */
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    for (unsigned i = 0; i < sizeof si; i++)
        ((char *)&si)[i] = 0;
    for (unsigned i = 0; i < sizeof pi; i++)
        ((char *)&pi)[i] = 0;
    si.cb = sizeof si;
    BOOL ok = CreateProcessA("C:\\apps\\Lot11SharedReader.exe",
                             "Lot11SharedReader.exe", 0, 0, FALSE, 0, 0, 0,
                             &si, &pi);
    verdict("CreateProcessA reader", ok != 0 && pi.hProcess != 0);
    if (ok) {
        verdict_num("wait reader", WaitForSingleObject(pi.hProcess, 10000),
                    WAIT_OBJECT_0);
        DWORD code = 0xFFFFFFFFu;
        verdict("GetExitCodeProcess reader",
                GetExitCodeProcess(pi.hProcess, &code) != 0 && code == 0);
        CloseHandle(pi.hProcess);
    }
    verdict_num("child read counter", (unsigned)g_sh->child_seen, 3000);
    verdict_num("child wrote flag", (unsigned)g_sh->child_wrote, 1);

    /* Unmap alone keeps the object alive while a handle is still open. */
    verdict("UnmapViewOfFile parent", UnmapViewOfFile(view) != 0);
    HANDLE again = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE,
                                    SHARED_NAME);
    verdict("reopen after unmap", again != 0);
    if (again != 0) {
        char *v2 = (char *)MapViewOfFile(again, FILE_MAP_READ, 0, 0, 4096);
        verdict("map reopened view", v2 != 0);
        if (v2 != 0) {
            verdict_num("counter after reopen", (unsigned)((struct shared *)v2)->counter, 3000);
            UnmapViewOfFile(v2);
        }
    }
    CloseHandle(hm);
    CloseHandle(again);
    /* Last handle closed and no view left: the object is gone. */
    SetLastError(0);
    HANDLE gone = OpenFileMappingA(FILE_MAP_READ, FALSE, SHARED_NAME);
    verdict("released after last handle", gone == 0);
    verdict_num("released error", GetLastError(), 2);

    CloseHandle(hA);
    CloseHandle(hB);
    CloseHandle(hC);
    CloseHandle(g_ev);
    DeleteCriticalSection(&g_cs);
    say(fails == 0 ? "pe-threads: done all ok\n" : "pe-threads: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
