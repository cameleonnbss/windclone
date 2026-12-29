/* WindClone — exercises GetProcAddress by ordinal and a forwarded export
 * (SleepFwd = KERNEL32.Sleep) from a home DLL loaded at run time. (0.1.650) */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE hout;
static const char * volatile reloc_msg = "pe-fwd: load ";
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void say(const char *s) { DWORD w = 0; WriteConsoleA(hout, s, slen(s), &w, 0); }
static void say_num(int v)
{
    char b[16]; int n = 0;
    if (v < 0) { say("-"); v = -v; }
    if (v == 0) b[n++] = '0';
    else { char t[16]; int k = 0; while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; } while (k) b[n++] = t[--k]; }
    b[n] = 0; say(b);
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    HMODULE h = LoadLibraryA("HelloFwd.dll");
    say(reloc_msg);
    say(h ? "ok\n" : "FAIL\n");
    typedef int (*AddFn)(int, int);
    AddFn add = (AddFn)GetProcAddress(h, (LPCSTR)1);
    int r = add ? add(20, 22) : -1;
    say("pe-fwd: ordinal1 AddN=");
    say_num(r);
    say(r == 42 ? " ok\n" : " FAIL\n");
    AddFn add_name = (AddFn)GetProcAddress(h, "AddN");
    r = add_name ? add_name(40, 2) : -1;
    say("pe-fwd: name AddN=");
    say_num(r);
    say(r == 42 ? " ok\n" : " FAIL\n");
    typedef void (WINAPI *SleepFn)(DWORD);
    SleepFn sf = (SleepFn)GetProcAddress(h, "SleepFwd");
    if (sf) { sf(20); say("pe-fwd: forward SleepFwd ok\n"); }
    else say("pe-fwd: forward SleepFwd FAIL\n");
    SleepFn sf2 = (SleepFn)GetProcAddress(h, (LPCSTR)2);
    say("pe-fwd: forward ordinal2 ");
    say(sf2 == (SleepFn)sf ? "same\n" : "FAIL\n");
    say("pe-fwd: missing ");
    say(GetProcAddress(h, "NoSuchExport") == 0 ? "null\n" : "FAIL\n");
    say("pe-fwd: done\n");
    ExitProcess(0);
}
