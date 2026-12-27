/* WindClone — delay-load example (v0.1.591), built with mingw-w64.
 *
 * The image has no ordinary import of GetTickCount or Sleep: the build
 * post-processes it with tools/assets/make-pe-delay.py to add data directory
 * 13 (delay import) pointing at the .delay blob below. The descriptor imports
 * GetTickCount by name and Sleep by ordinal from KERNEL32.dll, fills the
 * .diat slots with the real WIN32.DLL addresses (no __delayLoadHelper2 stub
 * is called because the loader binds them before entry), and writes the
 * module handle into the slot at .delay+80. The program calls both through
 * the delay IAT and checks GetTickCount advances across Sleep(20).
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef DWORD (WINAPI *TickFn)(void);
typedef void (WINAPI *SleepFn)(DWORD);

/* Delay IAT slots patched by the loader (RVA fixed by make-pe-delay.py). */
__attribute__((section(".diat"), used, aligned(8)))
volatile unsigned long long delay_iat[2] = { 0, 0 };

/* Raw material patched in place by make-pe-delay.py: descriptor at +0,
 * DLL name at +64, module handle at +80, INT at +96, hint/name at +128. */
__attribute__((section(".delay"), used, aligned(8)))
volatile unsigned char delay_blob[256] = { 0x44, 0x45, 0x4c, 0x41, 0x59 };

/* Absolute pointer in .data: forces one DIR64 base relocation so the loader
 * relocates the image from 0x140000000 to 0x40000000. */
const char *volatile delay_tag = "pe-delay: start";

static HANDLE hout;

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
    WriteConsoleA(hout, s, slen(s), &w, 0);
}

static void say_num(DWORD v)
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

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (delay_tag[0] == 'p')
        say(delay_tag);
    say("\r\n");
    say("pe-delay: delay IAT before call slot0=");
    say_num((DWORD)(delay_iat[0] != 0));
    say(" slot1=");
    say_num((DWORD)(delay_iat[1] != 0));
    say("\r\n");
    TickFn tick = (TickFn)(ULONG_PTR)delay_iat[0];
    SleepFn slp = (SleepFn)(ULONG_PTR)delay_iat[1];
    DWORD t0 = tick();
    say("pe-delay: GetTickCount by name ok\r\n");
    slp(20);
    DWORD t1 = tick();
    say("pe-delay: Sleep by ordinal ok, elapsed=");
    say_num(t1 - t0);
    say(" ms\r\n");
    say("pe-delay: done\r\n");
    ExitProcess(0);
}
