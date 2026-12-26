/* WindClone — console example: a real PE32+ program built with mingw-w64.
 *
 * Exercises every kernel32 function of the minimal Win32 layer:
 * GetStdHandle, WriteConsoleA, HeapAlloc, CreateFileA, WriteFile, ReadFile,
 * CloseHandle, GetCommandLineA, Sleep, GetTickCount and ExitProcess. The
 * global `reloc_msg` pointer is an absolute address in .data, so the linker
 * emits a DIR64 base relocation and the loader must apply it when the image
 * lands at 0x10000000 instead of its preferred 0x140000000. The TLS template
 * and callback live in hello_console_tls.S; the callback checks the copied
 * template through GS:[0x58].
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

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

static void say_num(unsigned v)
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

/* Absolute pointer in .data: needs a DIR64 relocation. */
static const char *reloc_msg = "relocated pointer ok";

void WINAPI tls_cb(PVOID h, DWORD reason, PVOID r)
{
    (void)h;
    (void)r;
    if (reason != DLL_PROCESS_ATTACH)
        return;
    void **tls_array = 0;
    __asm__ volatile("mov %%gs:0x58, %0" : "=r"(tls_array));
    const char *blk = tls_array ? (const char *)tls_array[0] : 0;
    say("pe-console: tls callback attach, template ");
    say(blk && blk[0] == 'W' && blk[1] == 'C' && blk[2] == 'T' &&
        blk[3] == 'L' && blk[4] == 'S' ? "ok\n" : "BAD\n");
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-console: hello from a PE32+ program\n");

    const char *cmd = GetCommandLineA();
    say("pe-console: cmdline=");
    say(cmd ? cmd : "(null)");
    say("\n");

    say("pe-console: ");
    say(reloc_msg);
    say("\n");

    unsigned char *heap = (unsigned char *)HeapAlloc((HANDLE)0, HEAP_ZERO_MEMORY, 64);
    if (heap != 0 && heap[0] == 0 && heap[63] == 0) {
        heap[0] = 0x5A;
        heap[63] = 0xA5;
        HeapFree((HANDLE)0, 0, heap);
        say("pe-console: heap ok\n");
    } else {
        say("pe-console: heap FAILED\n");
    }

    HANDLE h = CreateFileA("/tmp/pe_out.txt", GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, 0, 0);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, "PE file write\n", 14, &w, 0);
        CloseHandle(h);
        say("pe-console: file write ok\n");
    } else {
        say("pe-console: file create FAILED\n");
    }

    h = CreateFileA("/tmp/pe_out.txt", GENERIC_READ, FILE_SHARE_READ, 0,
                    OPEN_EXISTING, 0, 0);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[64];
        DWORD r = 0;
        if (ReadFile(h, buf, 63, &r, 0) && r > 0) {
            buf[r] = '\0';
            say("pe-console: file read: ");
            say(buf);
        } else {
            say("pe-console: file read FAILED\n");
        }
        CloseHandle(h);
    } else {
        say("pe-console: file open FAILED\n");
    }

    DWORD t0 = GetTickCount();
    Sleep(30);
    DWORD t1 = GetTickCount();
    say("pe-console: ticks ");
    say_num(t1 - t0);
    say(" ms after Sleep(30)\n");

    say("pe-console: ExitProcess(7)\n");
    ExitProcess(7);
}
