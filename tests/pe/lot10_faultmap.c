/* WindClone — lot 0.1.813: unhandled fault while a file view is open.
 *
 * Maps an empty file at 4096 bytes, writes a marker through the view, then
 * dereferences NULL. The kernel must end the process and still flush the
 * view to disk (win32_end -> wsec_flush_file). Lot10GrowMap --check-fault
 * reads the file back afterwards.
 *
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void say(const char *s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD w = 0, n = 0;
    while (s[n])
        n++;
    WriteFile(h, s, n, &w, 0);
}

void mainCRTStartup(void)
{
    const char *path = "C:\\tmp\\lot10_fault.bin";
    const char *mark = "FAULT-FLUSHED!!";
    HANDLE f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) {
        say("pe-fault: FAIL create\n");
        ExitProcess(1);
    }
    CloseHandle(f);
    f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    HANDLE map = CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 4096, 0);
    char *view = map ? (char *)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : 0;
    if (view == 0) {
        say("pe-fault: FAIL map\n");
        ExitProcess(1);
    }
    for (unsigned i = 0; i < 16; i++)
        view[i] = mark[i];
    say("pe-fault: wrote view, faulting now\n");
    /* Deliberate unhandled access violation: no handler is installed. */
    *(volatile int *)0 = 0x5A;
    say("pe-fault: FAIL returned from fault\n");
    ExitProcess(2);
}
