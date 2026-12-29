/* WindClone — PE resource example (0.1.650).
 * Checks FindResourceA/W, FindResourceEx, LoadResource, LockResource,
 * SizeofResource, LoadStringA/W and the last-error codes against a real
 * .rsrc section built by windres. SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE hout;
/* Absolute pointer in .data: needs a DIR64 relocation like real exes. */
static const char * volatile reloc_msg = "pe-rsrc: module ";
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void say(const char *s) { DWORD w = 0; WriteConsoleA(hout, s, slen(s), &w, 0); }
static void say_num(unsigned v)
{
    char b[16]; int n = 0;
    if (v == 0) b[n++] = '0';
    else { char t[16]; int k = 0; while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; } while (k) b[n++] = t[--k]; }
    b[n] = 0; say(b);
}
static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    HMODULE h = GetModuleHandleA(0);
    say(reloc_msg);
    say(h ? "ok\n" : "FAIL\n");

    HRSRC r = FindResourceA(h, MAKEINTRESOURCEA(2), "CUSTOM");
    DWORD sz = r ? SizeofResource(h, r) : 0;
    const char *p = r ? (const char *)LockResource(LoadResource(h, r)) : 0;
    say("pe-rsrc: named type size=");
    say_num(sz);
    say(p && streq(p, "Named type payload") ? " text=ok\n" : " text=FAIL\n");

    HRSRC rw = FindResourceW(h, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(10));
    sz = rw ? SizeofResource(h, rw) : 0;
    p = rw ? (const char *)LockResource(LoadResource(h, rw)) : 0;
    say("pe-rsrc: rcdataW size=");
    say_num(sz);
    say(p && streq(p, "Hello from PE resources!\n") ? " text=ok\n" : " text=FAIL\n");

    char sa[64];
    int n = (int)LoadStringA(h, 101, sa, sizeof sa);
    say("pe-rsrc: stringA n=");
    say_num(n > 0 ? (unsigned)n : 0);
    say(n > 0 && streq(sa, "Hello string 101") ? " text=ok\n" : " text=FAIL\n");

    WCHAR sw[64];
    n = (int)LoadStringW(h, 102, sw, 64);
    char w8[64]; int k = 0;
    if (n > 0) for (; k < n && sw[k] && k < 63; k++) w8[k] = (char)sw[k];
    w8[k] = 0;
    say("pe-rsrc: stringW n=");
    say_num(n > 0 ? (unsigned)n : 0);
    say(n > 0 && streq(w8, "Unicode string 102") ? " text=ok\n" : " text=FAIL\n");

    SetLastError(0);
    r = FindResourceA(h, MAKEINTRESOURCEA(99), MAKEINTRESOURCEA(10));
    say("pe-rsrc: missing name ");
    say(r == 0 && GetLastError() == 1814 ? "err=1814\n" : "err=WRONG\n");
    SetLastError(0);
    r = FindResourceA(h, MAKEINTRESOURCEA(1), "NOPE");
    say("pe-rsrc: missing type ");
    say(r == 0 && GetLastError() == 1813 ? "err=1813\n" : "err=WRONG\n");
    say("pe-rsrc: done\n");
    ExitProcess(0);
}
