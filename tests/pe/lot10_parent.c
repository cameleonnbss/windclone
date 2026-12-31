/* WindClone — lot 10 (0.1.801): CreateProcessA/W, wait and exit code probe.
 *
 * 1. CreateProcessA("Lot10Parent.exe" style bare name) with a command line
 *    giving --code 7: WaitForSingleObject must return when the child exits
 *    and GetExitCodeProcess must give 7.
 * 2. CreateProcessW with a quoted path and an argument: child exit code 9.
 * 3. CreateProcessA with lpApplicationName NULL and a quoted command line.
 * 4. CreateProcessA on a missing program: FALSE + GetLastError 2.
 * 5. CreateProcessA without waiting: GetExitCodeProcess gives STILL_ACTIVE
 *    (259); CloseHandle succeeds and the child still runs from the shell's
 *    idle loop after this parent exits.
 *
 * SPDX-License-Identifier: MIT
 */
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
    say("pe-proc: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static void verdict_num(const char *what, unsigned got, unsigned want)
{
    say("pe-proc: ");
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

static int run_and_check(const char *what, const char *cmd, const char *prog,
                         const char *wcmd, int wide, unsigned want)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    for (unsigned i = 0; i < sizeof si; i++)
        ((char *)&si)[i] = 0;
    for (unsigned i = 0; i < sizeof pi; i++)
        ((char *)&pi)[i] = 0;
    si.cb = sizeof si;
    BOOL ok;
    if (wide) {
        WCHAR wapp[128];
        WCHAR wline[256];
        int n = 0;
        for (; prog[n] && n < 127; n++)
            wapp[n] = (WCHAR)prog[n];
        wapp[n] = 0;
        n = 0;
        for (; wcmd && wcmd[n] && n < 255; n++)
            wline[n] = (WCHAR)wcmd[n];
        wline[n] = 0;
        ok = CreateProcessW(wapp, wline, 0, 0, FALSE, 0, 0, 0, &si, &pi);
    } else {
        ok = CreateProcessA(prog, (LPSTR)cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi);
    }
    verdict(what, ok != 0 && pi.hProcess != 0);
    if (!ok)
        return -1;
    DWORD w = WaitForSingleObject(pi.hProcess, 15000);
    verdict_num("wait signalled", w, 0);
    DWORD code = 0xFFFFFFFFu;
    verdict("GetExitCodeProcess", GetExitCodeProcess(pi.hProcess, &code) != 0);
    verdict_num("exit code", code, want);
    verdict("CloseHandle process", CloseHandle(pi.hProcess) != 0);
    return (int)code;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);

    /* 1. bare program name: resolved next to this exe, then /apps. */
    run_and_check("CreateProcessA bare", "Lot10Child.exe --tag first --code 7",
                  "Lot10Child.exe", 0, 0, 7);

    /* 2. CreateProcessW, explicit path + wide command line. */
    run_and_check("CreateProcessW", "--tag wide --code 9", "C:\\apps\\Lot10Child.exe",
                  "--tag wide --code 9", 1, 9);

    /* 3. lpApplicationName NULL: program taken from the quoted command line. */
    run_and_check("CreateProcessA null app",
                  "\"C:\\apps\\Lot10Child.exe\" --tag nullapp --code 11", 0, 0, 0, 11);

    /* 4. missing program: FALSE + ERROR_FILE_NOT_FOUND (2). */
    {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        for (unsigned i = 0; i < sizeof si; i++)
            ((char *)&si)[i] = 0;
        for (unsigned i = 0; i < sizeof pi; i++)
            ((char *)&pi)[i] = 0;
        si.cb = sizeof si;
        SetLastError(0);
        BOOL ok = CreateProcessA("Lot10NoSuch.exe", 0, 0, 0, FALSE, 0, 0, 0,
                                 &si, &pi);
        verdict("missing program null", ok == 0);
        verdict_num("missing program error", GetLastError(), 2);
    }

    /* 5. Lot 11: the queue holds 8 children; WaitForSingleObject with a zero
     * timeout only polls and answers WAIT_TIMEOUT without running the child. */
    {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi[8];
        for (unsigned i = 0; i < sizeof si; i++)
            ((char *)&si)[i] = 0;
        si.cb = sizeof si;
        int made = 0;
        for (int i = 0; i < 8; i++) {
            for (unsigned k = 0; k < sizeof pi[i]; k++)
                ((char *)&pi[i])[k] = 0;
            char tag[8];
            tag[0] = 'q'; tag[1] = (char)('1' + i); tag[2] = 0;
            char line[64];
            int n = 0;
            const char *pre = "Lot10Child.exe --tag ";
            for (int k = 0; pre[k]; k++)
                line[n++] = pre[k];
            line[n++] = tag[0]; line[n++] = tag[1];
            const char *mid = " --code ";
            for (int k = 0; mid[k]; k++)
                line[n++] = mid[k];
            int c = 20 + i;
            char d[4]; int dn = 0;
            while (c > 0) { d[dn++] = (char)('0' + c % 10); c /= 10; }
            while (dn > 0) line[n++] = d[--dn];
            line[n] = 0;
            BOOL ok = CreateProcessA("C:\\apps\\Lot10Child.exe", line,
                                     0, 0, FALSE, 0, 0, 0, &si, &pi[i]);
            if (ok && pi[i].hProcess != 0)
                made++;
        }
        verdict_num("queue 8 children", (unsigned)made, 8);
        for (int i = 0; i < 8; i++) {
            if (pi[i].hProcess != 0) {
                DWORD w = WaitForSingleObject(pi[i].hProcess, 0);
                verdict_num("wait zero timeout", w, 258);
            }
        }
        /* a 9th child does not fit while the 8 slots are queued */
        {
            PROCESS_INFORMATION p9;
            for (unsigned k = 0; k < sizeof p9; k++)
                ((char *)&p9)[k] = 0;
            BOOL ok = CreateProcessA("C:\\apps\\Lot10Child.exe",
                                     "Lot10Child.exe --tag full --code 1",
                                     0, 0, FALSE, 0, 0, 0, &si, &p9);
            verdict("queue full rejected", ok == 0);
        }
        for (int i = 0; i < 8; i++) {
            if (pi[i].hProcess == 0)
                continue;
            DWORD w = WaitForSingleObject(pi[i].hProcess, 15000);
            verdict_num("wait delayed signalled", w, 0);
            DWORD code = 0xFFFFFFFFu;
            GetExitCodeProcess(pi[i].hProcess, &code);
            verdict_num("queue exit code", code, (unsigned)(20 + i));
            CloseHandle(pi[i].hProcess);
        }
    }

    /* 6. no wait requested: returns at once, exit code still active, then the
     * child runs when the shell gets control back. */
    {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        for (unsigned i = 0; i < sizeof si; i++)
            ((char *)&si)[i] = 0;
        for (unsigned i = 0; i < sizeof pi; i++)
            ((char *)&pi)[i] = 0;
        si.cb = sizeof si;
        BOOL ok = CreateProcessA("C:\\apps\\Lot10Child.exe",
                                 "Lot10Child.exe --tag detached --code 5",
                                 0, 0, FALSE, 0, 0, 0, &si, &pi);
        verdict("CreateProcessA detached", ok != 0);
        if (ok) {
            DWORD code = 0;
            verdict("GetExitCodeProcess active",
                    GetExitCodeProcess(pi.hProcess, &code) != 0 && code == 259);
            verdict("CloseHandle detached", CloseHandle(pi.hProcess) != 0);
        }
    }

    say(fails == 0 ? "pe-proc: done all ok\n" : "pe-proc: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
