/* WindClone — lot 0.1.813: cooperative child for named sync objects.
 *
 * Opens the named event, second event, semaphore and mutex created by
 * Lot10SyncProbe.exe, signals/releases them and exits 0 on success.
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
static void verdict(const char *what, int ok)
{
    say("pe-sync-child: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, "WC_Lot10Evt");
    verdict("OpenEventA evt", ev != 0);
    if (ev != 0) {
        verdict("SetEvent evt", SetEvent(ev) != 0);
        CloseHandle(ev);
    }
    HANDLE ev2 = OpenEventA(EVENT_MODIFY_STATE, FALSE, "WC_Lot10Evt2");
    verdict("OpenEventA evt2", ev2 != 0);
    if (ev2 != 0) {
        verdict("SetEvent evt2", SetEvent(ev2) != 0);
        CloseHandle(ev2);
    }
    HANDLE sem = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE, FALSE, "WC_Lot10Sem");
    verdict("OpenSemaphoreA sem", sem != 0);
    if (sem != 0) {
        verdict("ReleaseSemaphore sem", ReleaseSemaphore(sem, 1, 0) != 0);
        CloseHandle(sem);
    }
    HANDLE mtx = OpenMutexA(MUTEX_MODIFY_STATE, FALSE, "WC_Lot10Mtx");
    verdict("OpenMutexA mtx", mtx != 0);
    if (mtx != 0) {
        verdict("WaitForSingleObject mtx", WaitForSingleObject(mtx, 2000) == 0);
        verdict("ReleaseMutex mtx", ReleaseMutex(mtx) != 0);
        CloseHandle(mtx);
    }
    say(fails == 0 ? "pe-sync-child: done ok\n" : "pe-sync-child: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 4));
}
