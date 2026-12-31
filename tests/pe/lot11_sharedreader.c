/* WindClone — lot 0.1.836: second process reading the named shared counter.
 *
 * Lot11Threads.exe created "WC_Lot11Shared"; this program opens it with
 * OpenFileMappingA, maps the same physical frames, reads counter=3000 and
 * records child_seen/child_wrote before unmapping and closing its handle.
 *
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define SHARED_NAME "WC_Lot11Shared"
struct shared {
    volatile LONG counter;
    volatile LONG child_seen;
    volatile LONG child_wrote;
};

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
    say("pe-shared-child: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
    if (!ok)
        fails++;
}
static void verdict_num(const char *what, unsigned got, unsigned want)
{
    say("pe-shared-child: ");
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
    HANDLE hm = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE,
                                 SHARED_NAME);
    verdict("OpenFileMappingA", hm != 0);
    if (hm != 0) {
        struct shared *sh = (struct shared *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS,
                                                            0, 0, 4096);
        verdict("MapViewOfFile", sh != 0);
        if (sh != 0) {
            unsigned count = (unsigned)sh->counter;
            verdict_num("read count", count, 3000);
            sh->child_seen = (LONG)count;
            sh->child_wrote = 1;
            verdict("UnmapViewOfFile", UnmapViewOfFile(sh) != 0);
        }
        CloseHandle(hm);
    }
    say(fails == 0 ? "pe-shared-child: done ok\n"
                   : "pe-shared-child: done FAIL\n");
    ExitProcess((UINT)(fails == 0 ? 0 : 4));
}
