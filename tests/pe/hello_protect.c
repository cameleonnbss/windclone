/* WindClone — section protection probe (v0.1.591), built with mingw-w64.
 *
 * Default build: HelloProtect.exe writes a .data global (must succeed, RW),
 * prints the addresses, then writes one byte inside its own .text function.
 * The .text pages are mapped RX (no PTE_WRITE), so the store raises a ring-3
 * page fault and the program is killed with signal 11.
 *
 * -DPROBE_EXEC build: HelloNX.exe jumps into a .data buffer holding `ret`.
 * The .data pages are mapped RW with PTE_NX, so the instruction fetch raises
 * a ring-3 page fault (the NX bit, enabled by EFER.NXE).
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces one DIR64 base relocation so the loader
 * relocates the probe like every other PE example. */
const char *volatile protect_tag = "pe-protect: start";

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

static void say_hex(unsigned long long v)
{
    static const char hex[] = "0123456789abcdef";
    char b[19];
    int n = 0;
    for (int shift = 60; shift >= 0; shift -= 4)
        b[n++] = hex[(v >> shift) & 0xF];
    b[n] = '\0';
    say(b);
}

#ifndef PROBE_EXEC
volatile unsigned long protect_data = 0x12345678UL;

__attribute__((noinline)) static void text_target(void)
{
    protect_data++;
}
#else
__attribute__((section(".data"), used))
static unsigned char code_buf[16] = { 0xC3 };
#endif

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (protect_tag[0] == 'p') {
        say(protect_tag);
        say("\r\n");
    }

#ifdef PROBE_EXEC
    unsigned long long addr = (unsigned long long)(ULONG_PTR)code_buf;
    say("pe-nx: data exec at 0x");
    say_hex(addr);
    say("\r\n");
    void (*fn)(void) = (void (*)(void))(ULONG_PTR)addr;
    fn();
    say("pe-nx: FAIL .data execution allowed\r\n");
    ExitProcess(1);
#else
    protect_data = 0xCAFEBABEUL;
    if (protect_data != 0xCAFEBABEUL) {
        say("pe-protect: FAIL .data write\r\n");
        ExitProcess(2);
    }
    say("pe-protect: data at 0x");
    say_hex((unsigned long long)(ULONG_PTR)&protect_data);
    say(" write ok\r\n");
    volatile unsigned char *tp =
        (volatile unsigned char *)(ULONG_PTR)&text_target;
    say("pe-protect: writing .text at 0x");
    say_hex((unsigned long long)(ULONG_PTR)tp);
    say("\r\n");
    *tp = 0xC3;
    say("pe-protect: FAIL .text write allowed\r\n");
    ExitProcess(1);
#endif
}
