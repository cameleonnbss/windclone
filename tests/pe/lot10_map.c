/* WindClone — lot 10 (0.1.801): CreateFileMappingA / MapViewOfFile probe.
 *
 * Creates a file, maps it read-write, writes two strings through the view,
 * releases the view and reads the file back from disk through the file API:
 * the bytes must already be there once UnmapViewOfFile returns. Then maps the
 * same file read-only and checks both strings are visible.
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
    say("pe-map: ");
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

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *path = "C:\\tmp\\lot10_map.bin";
    const unsigned total = 8192;
    const char *s0 = "LOT10-MAP-OK";
    const char *s1 = "TAIL-AT-4096";

    /* Seed the file with zeros so its size exists on disk. */
    static char seed[8192];
    HANDLE f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    verdict("create file", f != INVALID_HANDLE_VALUE);
    if (f == INVALID_HANDLE_VALUE) {
        say("pe-map: done FAIL\n");
        ExitProcess(1);
    }
    DWORD wr = 0;
    verdict("write 8192 bytes", WriteFile(f, seed, total, &wr, 0) && wr == total);
    CloseHandle(f);

    /* Map read-write and write through the view. */
    f = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    verdict("reopen file", f != INVALID_HANDLE_VALUE);
    HANDLE map = CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 0, 0);
    verdict("CreateFileMappingA rw", map != 0);
    char *view = (char *)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    verdict("MapViewOfFile write", view != 0);
    if (view != 0) {
        for (unsigned i = 0; i < 13; i++)
            view[i] = s0[i];
        for (unsigned i = 0; i < 12; i++)
            view[4096 + i] = s1[i];
        verdict("written through view", same(view, s0, 13) &&
                                          same(view + 4096, s1, 12));
        verdict("UnmapViewOfFile rw", UnmapViewOfFile(view) != 0);
        /* Read the file from disk before closing anything: the view release
         * must have flushed the bytes to the file. */
        HANDLE r = CreateFileA(path, GENERIC_READ, 0, 0, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, 0);
        verdict("reopen for disk read", r != INVALID_HANDLE_VALUE);
        if (r != INVALID_HANDLE_VALUE) {
            char buf[32];
            DWORD got = 0;
            verdict("disk read head", ReadFile(r, buf, 13, &got, 0) &&
                                          got == 13 && same(buf, s0, 13));
            SetFilePointer(r, 4096, 0, FILE_BEGIN);
            verdict("disk read tail", ReadFile(r, buf, 12, &got, 0) &&
                                          got == 12 && same(buf, s1, 12));
            CloseHandle(r);
        }
        /* Map the same mapping read-only and check both writes are visible. */
        char *rv = (char *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
        verdict("MapViewOfFile read", rv != 0);
        if (rv != 0) {
            verdict("read head", same(rv, s0, 13));
            verdict("read tail", same(rv + 4096, s1, 12));
            verdict("UnmapViewOfFile ro", UnmapViewOfFile(rv) != 0);
        }
    }
    verdict("CloseHandle mapping", CloseHandle(map) != 0);
    CloseHandle(f);

    /* A second, PAGE_READONLY mapping of the file sees the same bytes. */
    f = CreateFileA(path, GENERIC_READ, 0, 0, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, 0);
    HANDLE ro = CreateFileMappingA(f, 0, PAGE_READONLY, 0, 0, 0);
    verdict("CreateFileMappingA ro", ro != 0);
    if (ro != 0) {
        char *v = (char *)MapViewOfFile(ro, FILE_MAP_READ, 0, 0, 0);
        verdict("ro view", v != 0 && same(v, s0, 13) && same(v + 4096, s1, 12));
        if (v != 0)
            UnmapViewOfFile(v);
        CloseHandle(ro);
    }
    CloseHandle(f);

    say(fails == 0 ? "pe-map: done all ok\n" : "pe-map: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 3));
}
