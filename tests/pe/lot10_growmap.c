/* WindClone — lot 0.1.813: mapped file growth and flush-after-fault check.
 *
 * 1. An empty file is mapped with a 12288-byte size: CreateFileMappingA must
 *    grow it, MapViewOfFile sees 12288 bytes, writes at 0 and 8192 are on
 *    disk after UnmapViewOfFile.
 * 2. A 4096-byte file is mapped with an 8192-byte size: the old bytes are
 *    visible, the tail reads as zero, and a write past 4096 reaches the file.
 * 3. With --check-fault, reads C:\tmp\lot10_fault.bin left by Lot10FaultMap
 *    after it faulted while a view was open.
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
static void verdict(const char *what, int ok)
{
    say("pe-grow: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static int same(const char *a, const char *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}
static int has_arg(const char *cmd, const char *arg)
{
    for (const char *p = cmd; *p; p++) {
        const char *q = p;
        const char *a = arg;
        while (*a && *q == *a) {
            q++;
            a++;
        }
        if (*a == '\0')
            return 1;
    }
    return 0;
}

static void check_fault_file(void)
{
    const char *path = "C:\\tmp\\lot10_fault.bin";
    HANDLE f = CreateFileA(path, GENERIC_READ, 0, 0, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, 0);
    verdict("fault file open", f != INVALID_HANDLE_VALUE);
    if (f != INVALID_HANDLE_VALUE) {
        char buf[32];
        DWORD got = 0;
        const char *want = "FAULT-FLUSHED!!";
        verdict("fault flush bytes on disk",
                ReadFile(f, buf, 16, &got, 0) && got == 16 &&
                    same(buf, want, 16));
        verdict("fault flush file size", GetFileSize(f, 0) == 4096);
        CloseHandle(f);
    }
    say(fails == 0 ? "pe-grow: check-fault ok\n" : "pe-grow: check-fault FAIL\n");
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA();
    if (cmd != 0 && has_arg(cmd, "--check-fault")) {
        check_fault_file();
        ExitProcess((UINT)(fails == 0 ? 0 : 3));
    }

    const char *path = "C:\\tmp\\lot10_grow.bin";
    const unsigned total = 12288;
    const char *s0 = "GROW-HEAD";
    const char *s1 = "GROW-TAIL-8192";

    /* 1. empty file, map with a larger size. */
    HANDLE f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    verdict("create empty file", f != INVALID_HANDLE_VALUE);
    if (f == INVALID_HANDLE_VALUE) {
        say("pe-grow: done FAIL\n");
        ExitProcess(1);
    }
    CloseHandle(f);
    f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    verdict("reopen empty file", f != INVALID_HANDLE_VALUE);
    HANDLE map = CreateFileMappingA(f, 0, PAGE_READWRITE, 0, total, 0);
    verdict("CreateFileMappingA larger size", map != 0);
    verdict("file grew on disk", GetFileSize(f, 0) == total);
    char *view = (char *)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    verdict("MapViewOfFile grown view", view != 0);
    if (view != 0) {
        for (unsigned i = 0; i < 9; i++)
            view[i] = s0[i];
        for (unsigned i = 0; i < 14; i++)
            view[8192 + i] = s1[i];
        verdict("written through grown view",
                same(view, s0, 9) && same(view + 8192, s1, 14));
        verdict("UnmapViewOfFile grown", UnmapViewOfFile(view) != 0);
    }
    verdict("CloseHandle mapping", CloseHandle(map) != 0);
    CloseHandle(f);

    HANDLE r = CreateFileA(path, GENERIC_READ, 0, 0, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, 0);
    verdict("reopen grown for disk read", r != INVALID_HANDLE_VALUE);
    if (r != INVALID_HANDLE_VALUE) {
        char buf[32];
        DWORD got = 0;
        verdict("grown disk size", GetFileSize(r, 0) == total);
        verdict("grown disk head",
                ReadFile(r, buf, 9, &got, 0) && got == 9 && same(buf, s0, 9));
        SetFilePointer(r, 8192, 0, FILE_BEGIN);
        verdict("grown disk tail",
                ReadFile(r, buf, 14, &got, 0) && got == 14 && same(buf, s1, 14));
        CloseHandle(r);
    }

    /* 2. existing 4096-byte file grown to 8192 through the mapping. */
    const char *p2 = "C:\\tmp\\lot10_grow2.bin";
    const char *old = "SMALL-OLD";
    const char *tail = "BIG-TAIL";
    f = CreateFileA(p2, GENERIC_READ | GENERIC_WRITE, 0, 0,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    DWORD wr = 0;
    static char seed[4096];
    for (unsigned i = 0; i < sizeof seed; i++)
        seed[i] = 0;
    for (unsigned i = 0; i < 9; i++)
        seed[i] = old[i];
    verdict("seed small file", f != INVALID_HANDLE_VALUE &&
                                   WriteFile(f, seed, sizeof seed, &wr, 0) &&
                                   wr == sizeof seed);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    f = CreateFileA(p2, GENERIC_READ | GENERIC_WRITE, 0, 0,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    map = CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 8192, 0);
    verdict("CreateFileMappingA grow existing", map != 0);
    verdict("grow existing file size", GetFileSize(f, 0) == 8192);
    view = (char *)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    verdict("MapViewOfFile existing grow", view != 0);
    if (view != 0) {
        verdict("old bytes kept", same(view, old, 9));
        verdict("new tail zeroed", view[4096] == 0 && view[8191] == 0);
        for (unsigned i = 0; i < 8; i++)
            view[4096 + i] = tail[i];
        verdict("UnmapViewOfFile existing grow", UnmapViewOfFile(view) != 0);
    }
    verdict("CloseHandle mapping existing", CloseHandle(map) != 0);
    CloseHandle(f);
    r = CreateFileA(p2, GENERIC_READ, 0, 0, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, 0);
    if (r != INVALID_HANDLE_VALUE) {
        char buf[32];
        DWORD got = 0;
        verdict("existing grown size", GetFileSize(r, 0) == 8192);
        SetFilePointer(r, 4096, 0, FILE_BEGIN);
        verdict("existing grown tail",
                ReadFile(r, buf, 8, &got, 0) && got == 8 && same(buf, tail, 8));
        CloseHandle(r);
    }

    say(fails == 0 ? "pe-grow: done all ok\n" : "pe-grow: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
