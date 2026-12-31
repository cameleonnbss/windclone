/* WindClone — lot 0.1.813: named sync objects shared across processes +
 * WaitForMultipleObjects with timeouts and thread wakeups.
 *
 * 1. Parent creates named manual-reset events, semaphore (0/2) and mutex.
 * 2. OpenEventA on a missing name fails with ERROR_FILE_NOT_FOUND (2).
 * 3. CreateProcessA queues Lot10SyncChild.exe; WaitForMultipleObjects on
 *    {evt, sem} with a 5 s timeout runs the child cooperatively, sees evt
 *    set and returns index 0.
 * 4. WaitForMultipleObjects wait-all on {evt, evt2, sem} returns 0 and
 *    consumes the semaphore (a later 0 ms wait times out).
 * 5. Wait-any returns the right index and a short timeout returns 0x102.
 * 6. A worker thread sets an event from inside an infinite WTM wait: the
 *    main thread blocks and wakes with index 1.
 *
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE hout;
static int fails;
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
    say("pe-sync: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static void verdict_num(const char *what, unsigned got, unsigned want)
{
    say("pe-sync: ");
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

static DWORD WINAPI setter_thread(LPVOID p)
{
    Sleep(30);
    SetEvent((HANDLE)(ULONG_PTR)p);
    return 0;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE evt = CreateEventA(0, TRUE, FALSE, "WC_Lot10Evt");
    HANDLE evt2 = CreateEventA(0, TRUE, FALSE, "WC_Lot10Evt2");
    HANDLE sem = CreateSemaphoreA(0, 0, 2, "WC_Lot10Sem");
    HANDLE mtx = CreateMutexA(0, FALSE, "WC_Lot10Mtx");
    verdict("create named objects",
            evt != 0 && evt2 != 0 && sem != 0 && mtx != 0);

    SetLastError(0);
    HANDLE missing = OpenEventA(EVENT_MODIFY_STATE, FALSE, "WC_Lot10NoSuch");
    verdict("OpenEventA missing null", missing == 0);
    verdict_num("OpenEventA missing error", GetLastError(), 2);

    /* Queue the child, then wait on {evt, sem}: the child must run and
     * signal both before the 5 s timeout. */
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    for (unsigned i = 0; i < sizeof si; i++)
        ((char *)&si)[i] = 0;
    for (unsigned i = 0; i < sizeof pi; i++)
        ((char *)&pi)[i] = 0;
    si.cb = sizeof si;
    BOOL ok = CreateProcessA("C:\\apps\\Lot10SyncChild.exe",
                             "Lot10SyncChild.exe", 0, 0, FALSE, 0, 0, 0,
                             &si, &pi);
    verdict("CreateProcessA sync child", ok != 0 && pi.hProcess != 0);
    HANDLE any[2];
    any[0] = evt;
    any[1] = sem;
    DWORD r = WaitForMultipleObjects(2, any, FALSE, 5000);
    verdict_num("wait-any child event index", r, WAIT_OBJECT_0);
    DWORD code = 0xFFFFFFFFu;
    verdict("child exit ok",
            GetExitCodeProcess(pi.hProcess, &code) != 0 && code == 0);
    verdict("wait child handle", WaitForSingleObject(pi.hProcess, 1000) == 0);

    /* Wait-all: evt is still set (manual reset), evt2 was set by the child,
     * sem has 1 token released by the child. */
    HANDLE all[3];
    all[0] = evt;
    all[1] = evt2;
    all[2] = sem;
    r = WaitForMultipleObjects(3, all, TRUE, 100);
    verdict_num("wait-all", r, WAIT_OBJECT_0);
    verdict_num("semaphore consumed", WaitForSingleObject(sem, 0), WAIT_TIMEOUT);

    /* Wait-any index 1 and timeout on an unsignaled object. */
    HANDLE idx[2];
    idx[0] = sem;
    idx[1] = evt2;
    r = WaitForMultipleObjects(2, idx, FALSE, 0);
    verdict_num("wait-any index", r, WAIT_OBJECT_0 + 1);
    HANDLE unsig = CreateEventA(0, FALSE, FALSE, 0);
    verdict("create unsignaled", unsig != 0);
    HANDLE one[1];
    one[0] = unsig;
    r = WaitForMultipleObjects(1, one, FALSE, 40);
    verdict_num("wait timeout", r, WAIT_TIMEOUT);

    /* Thread blocks in WTM (infinite) and wakes when the worker sets e5. */
    HANDLE e4 = CreateEventA(0, FALSE, FALSE, 0);
    HANDLE e5 = CreateEventA(0, FALSE, FALSE, 0);
    HANDLE th = CreateThread(0, 0, setter_thread, e5, 0, 0);
    verdict("worker thread", th != 0);
    HANDLE pair[2];
    pair[0] = e4;
    pair[1] = e5;
    /* 5 s timeout is the safety net; the worker wakes us after 30 ms. */
    r = WaitForMultipleObjects(2, pair, FALSE, 5000);
    verdict_num("thread wake index", r, WAIT_OBJECT_0 + 1);
    verdict("join worker", WaitForSingleObject(th, 2000) == 0);

    /* Named mutex: free, take it, release it. */
    verdict("take named mutex", WaitForSingleObject(mtx, 1000) == 0);
    verdict("release named mutex", ReleaseMutex(mtx) != 0);

    CloseHandle(unsig);
    CloseHandle(e4);
    CloseHandle(e5);
    CloseHandle(evt);
    CloseHandle(evt2);
    CloseHandle(sem);
    CloseHandle(mtx);
    CloseHandle(pi.hProcess);
    say(fails == 0 ? "pe-sync: done all ok\n" : "pe-sync: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
