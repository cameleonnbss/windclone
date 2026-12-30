/* WindClone — lot 10 (0.1.801): LoadLibrary/getproc/freelibrary probe.
 *
 * Run as /tmp/lot10/probe.exe with Lot10Side.dll copied next to it: the bare
 * name must resolve in the exe's own directory first, exports by name and by
 * ordinal, missing DLL -> NULL + GetLastError 126, missing export -> NULL +
 * GetLastError 127. A bare DLL that only exists in /apps still resolves.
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
    say("pe-dll: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static void verdict_num(const char *what, unsigned got, unsigned want)
{
    say("pe-dll: ");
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

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    typedef int (WINAPI *AddFn)(int, int);
    typedef int (WINAPI *OrdFn)(int);
    typedef const char * (WINAPI *HelloFn)(void);

    /* 1. sibling DLL: next to probe.exe, not in /apps (Lot10Side.dll is only
     * copied to /tmp/lot10 by the scenario). */
    SetLastError(0);
    HMODULE h = LoadLibraryA("Lot10Side.dll");
    if (h == 0) {
        say("pe-dll: LoadLibraryA Lot10Side.dll failed err=");
        say_num(GetLastError());
        say("\n");
        fails++;
        ExitProcess(1);
    }
    verdict("sibling load", h != 0);
    AddFn add = (AddFn)GetProcAddress(h, "SideAdd");
    verdict_num("SideAdd(2,3) name", add ? (unsigned)add(2, 3) : 0, 105);
    HelloFn hello = (HelloFn)GetProcAddress(h, "SideHello");
    verdict("SideHello name", hello != 0 && hello()[0] == 'h');
    /* NONAME export: by name it must fail with ERROR_PROC_NOT_FOUND. */
    SetLastError(0);
    verdict("SideOrd by name null", GetProcAddress(h, "SideOrd") == 0);
    verdict_num("SideOrd by name error", GetLastError(), 127);
    SetLastError(0);
    OrdFn ord = (OrdFn)GetProcAddress(h, (LPCSTR)7);
    verdict_num("ordinal 7 SideOrd(4)", ord ? (unsigned)ord(4) : 0, 12);
    verdict("ordinal 7 error clear", GetLastError() == 0);
    SetLastError(0);
    verdict("missing export null", GetProcAddress(h, "NoSuchExport") == 0);
    verdict_num("missing export error", GetLastError(), 127);
    verdict("FreeLibrary sibling", FreeLibrary(h) != 0);

    /* 2. LoadLibraryW resolves the same sibling DLL. */
    SetLastError(0);
    HMODULE hw = LoadLibraryW(L"Lot10Side.dll");
    verdict("LoadLibraryW sibling", hw != 0);
    if (hw != 0) {
        AddFn addw = (AddFn)GetProcAddress(hw, "SideAdd");
        verdict_num("W SideAdd(1,1)", addw ? (unsigned)addw(1, 1) : 0, 102);
        FreeLibrary(hw);
    }

    /* 3. Missing DLL: NULL + ERROR_MOD_NOT_FOUND (126). */
    SetLastError(0);
    HMODULE miss = LoadLibraryA("Lot10Missing.dll");
    verdict("missing DLL null", miss == 0);
    verdict_num("missing DLL error", GetLastError(), 126);
    SetLastError(0);
    HMODULE missw = LoadLibraryW(L"Lot10Missing.dll");
    verdict("missing DLL W null", missw == 0);
    verdict_num("missing DLL W error", GetLastError(), 126);

    /* 4. A bare DLL that lives in /apps still resolves after a sibling hit. */
    SetLastError(0);
    HMODULE ha = LoadLibraryA("HelloDll.dll");
    verdict("apps DLL fallback", ha != 0);
    if (ha != 0) {
        AddFn adda = (AddFn)GetProcAddress(ha, "AddNumbers");
        verdict_num("apps AddNumbers(20,22)", adda ? (unsigned)adda(20, 22) : 0, 42);
        FreeLibrary(ha);
    }

    say(fails == 0 ? "pe-dll: done all ok\n" : "pe-dll: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
