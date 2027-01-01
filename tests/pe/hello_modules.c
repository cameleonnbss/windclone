/* WindClone — lot 0.1.873 : preuves des manques WIN32.md.
 * SEH dans une DLL, TLS/FLS dynamiques par thread, sections critiques
 * (TryEnter, compteur de rotation), DLL (references, GetModuleHandle,
 * GetModuleFileName, imports entre DLL, ordinal), ressources de DLL.
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces a DIR64 relocation. */
const char *volatile mod_main_anchor = "anchor";

static HANDLE hout;
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void say(const char *s) { DWORD w = 0; WriteConsoleA(hout, s, slen(s), &w, 0); }
static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int bytes_eq(const char *a, const char *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if ((unsigned char)a[i] != (unsigned char)b[i]) return 0;
    return 1;
}
static int contains(const char *s, const char *sub)
{
    unsigned n = slen(sub);
    for (; *s; s++) {
        unsigned i = 0;
        while (i < n && s[i] == sub[i]) i++;
        if (i == n) return 1;
    }
    return 0;
}

typedef int (WINAPI *ModACallB_t)(int);
typedef const char * (WINAPI *ModAFromB_t)(void);
typedef int (WINAPI *ModBOrd_t)(int);
typedef const char * (WINAPI *ModBMsg_t)(void);
typedef int (WINAPI *ModSeh_t)(int);

static DWORD g_tls, g_fls;
struct job {
    DWORD want_tls, want_fls;
    DWORD before_tls, before_fls;
    DWORD after_tls, after_fls;
    DWORD ret;
    int order;
};
struct csjob {
    CRITICAL_SECTION *cs;
    int got;
    int entered;
};

static DWORD WINAPI worker(LPVOID p)
{
    struct job *j = (struct job *)p;
    j->before_tls = (DWORD)(ULONG_PTR)TlsGetValue(g_tls);
    j->before_fls = (DWORD)(ULONG_PTR)FlsGetValue(g_fls);
    TlsSetValue(g_tls, (LPVOID)(ULONG_PTR)j->want_tls);
    FlsSetValue(g_fls, (LPVOID)(ULONG_PTR)j->want_fls);
    j->after_tls = (DWORD)(ULONG_PTR)TlsGetValue(g_tls);
    j->after_fls = (DWORD)(ULONG_PTR)FlsGetValue(g_fls);
    return j->ret;
}

static DWORD WINAPI cs_try_worker(LPVOID p)
{
    struct csjob *j = (struct csjob *)p;
    j->got = TryEnterCriticalSection(j->cs) ? 1 : 0;
    if (j->got) LeaveCriticalSection(j->cs);
    return 0;
}

static DWORD WINAPI cs_block_worker(LPVOID p)
{
    struct csjob *j = (struct csjob *)p;
    EnterCriticalSection(j->cs);
    j->entered = 1;
    LeaveCriticalSection(j->cs);
    return 0;
}

void mainCRTStartup(void)
{
    (void)mod_main_anchor;
    hout = GetStdHandle(STD_OUTPUT_HANDLE);

    /* --- ressources de l'exe (temoin) --- */
    char buf[128];
    int n = (int)LoadStringA(GetModuleHandleA(0), 101, buf, sizeof buf);
    say("pe-mod: exe string ");
    say(n > 0 && streq(buf, "from main resource") ? "ok\n" : "FAIL\n");

    /* --- DLL B : chargement, reference, module, path, ordinal, ressources --- */
    HMODULE hb = LoadLibraryA("HelloModB.dll");
    HMODULE hb2 = LoadLibraryA("HelloModB.dll");
    say("pe-mod: dll B load ");
    say(hb && hb == hb2 ? "ok\n" : "FAIL\n");
    say("pe-mod: module handle ");
    say(hb && GetModuleHandleA("HelloModB.dll") == hb &&
        GetModuleHandleW(L"HelloModB.dll") == hb ? "ok\n" : "FAIL\n");
    char mpath[160];
    DWORD ml = GetModuleFileNameA(hb, mpath, sizeof mpath);
    say("pe-mod: module path ");
    say(ml > 0 && contains(mpath, "HelloModB.dll") ? "ok\n" : "FAIL\n");
    typedef int (WINAPI *Add_t)(int, int);
    Add_t add = (Add_t)GetProcAddress(hb, "ModBAdd");
    ModBOrd_t ord = (ModBOrd_t)GetProcAddress(hb, (LPCSTR)7);
    ModBMsg_t msg = (ModBMsg_t)GetProcAddress(hb, "ModBMsg");
    say("pe-mod: dll B exports ");
    say(add && add(20, 2) == 222 && msg && streq(msg(), "modb constant relocated")
        ? "ok\n" : "FAIL\n");
    say("pe-mod: dll B ordinal ");
    say(ord && ord(9) == 45 ? "ok\n" : "FAIL\n");
    n = (int)LoadStringA(hb, 201, buf, sizeof buf);
    say("pe-mod: dll B string ");
    say(n > 0 && streq(buf, "from ModB resource") ? "ok\n" : "FAIL\n");
    HRSRC hr = FindResourceA(hb, MAKEINTRESOURCEA(101), MAKEINTRESOURCEA(10));
    DWORD rsz = hr ? SizeofResource(hb, hr) : 0;
    const char *rp = hr ? (const char *)LockResource(LoadResource(hb, hr)) : 0;
    say("pe-mod: dll B rcdata ");
    say(rsz == 14 && rp && bytes_eq(rp, "MODB-DATA-873", 13) ? "ok\n" : "FAIL\n");

    /* --- DLL A : import lie a la DLL B deja chargee --- */
    HMODULE ha = LoadLibraryA("HelloModA.dll");
    ModACallB_t ab = ha ? (ModACallB_t)GetProcAddress(ha, "ModACallB") : 0;
    ModAFromB_t af = ha ? (ModAFromB_t)GetProcAddress(ha, "ModAFromB") : 0;
    say("pe-mod: dll A load+import ");
    say(ha && ab && ab(20) == 442 && af && streq(af(), "modb constant relocated")
        ? "ok\n" : "FAIL\n");
    n = (int)LoadStringA(ha, 202, buf, sizeof buf);
    say("pe-mod: dll A string ");
    say(n > 0 && streq(buf, "from ModA resource") ? "ok\n" : "FAIL\n");

    /* --- SEH dans une DLL --- */
    HMODULE hs = LoadLibraryA("HelloModSeh.dll");
    ModSeh_t sp = hs ? (ModSeh_t)GetProcAddress(hs, "modseh_probe") : 0;
    int r1 = sp ? sp(1) : -1;
    int r2 = sp ? sp(2) : -1;
    say("pe-mod: seh dll ");
    say(r1 == 4242 && r2 == 4343 ? "ok\n" : "FAIL\n");

    /* --- dechargement : references puis DllMain detach --- */
    BOOL f1 = FreeLibrary(hb);
    HMODULE still = GetModuleHandleA("HelloModB.dll");
    BOOL f2 = FreeLibrary(ha);
    BOOL f3 = FreeLibrary(hb);
    HMODULE gone = GetModuleHandleA("HelloModB.dll");
    BOOL fs = FreeLibrary(hs);
    say("pe-mod: dll refs/free ");
    say(f1 && f2 && f3 && fs && still == hb && gone == 0 ? "ok\n" : "FAIL\n");

    /* --- TLS/FLS dynamiques par thread --- */
    g_tls = TlsAlloc();
    g_fls = FlsAlloc(0);
    TlsSetValue(g_tls, (LPVOID)(ULONG_PTR)0x1111);
    FlsSetValue(g_fls, (LPVOID)(ULONG_PTR)0x2222);
    struct job j1 = { 0xA101, 0xB101, 0, 0, 0, 0, 7, 1 };
    struct job j2 = { 0xA202, 0xB202, 0, 0, 0, 0, 9, 2 };
    DWORD tid1 = 0, tid2 = 0;
    HANDLE t1 = CreateThread(0, 0, worker, &j1, 0, &tid1);
    HANDLE t2 = CreateThread(0, 0, worker, &j2, 0, &tid2);
    WaitForSingleObject(t1, 5000);
    WaitForSingleObject(t2, 5000);
    DWORD c1 = 0, c2 = 0;
    GetExitCodeThread(t1, &c1);
    GetExitCodeThread(t2, &c2);
    DWORD main_tls = (DWORD)(ULONG_PTR)TlsGetValue(g_tls);
    DWORD main_fls = (DWORD)(ULONG_PTR)FlsGetValue(g_fls);
    say("pe-mod: tls per thread ");
    say(j1.before_tls == 0 && j1.before_fls == 0 && j2.before_tls == 0 &&
        j2.before_fls == 0 && j1.after_tls == 0xA101 && j1.after_fls == 0xB101 &&
        j2.after_tls == 0xA202 && j2.after_fls == 0xB202 &&
        main_tls == 0x1111 && main_fls == 0x2222 ? "ok\n" : "FAIL\n");
    say("pe-mod: threads exitcode/id ");
    say(c1 == 7 && c2 == 9 && GetThreadId(t1) == (DWORD)tid1 &&
        GetThreadId(t2) == (DWORD)tid2 &&
        OpenThread(0x1F, FALSE, tid1) == (HANDLE)(ULONG_PTR)tid1 &&
        GetThreadId(OpenThread(0x1F, FALSE, tid2)) == (DWORD)tid2 ? "ok\n" : "FAIL\n");
    TlsSetValue(g_tls, 0);
    FlsSetValue(g_fls, 0);
    TlsFree(g_tls);
    FlsFree(g_fls);

    /* --- sections critiques : spin count, TryEnter, attente reelle --- */
    CRITICAL_SECTION cs;
    InitializeCriticalSectionAndSpinCount(&cs, 0x1234);
    DWORD oldspin = SetCriticalSectionSpinCount(&cs, 0x2000);
    int t1ok = TryEnterCriticalSection(&cs);
    int t2ok = TryEnterCriticalSection(&cs);
    if (t2ok) LeaveCriticalSection(&cs);
    if (t1ok) LeaveCriticalSection(&cs);
    say("pe-mod: cs spin/try ");
    say(oldspin == 0x1234 && t1ok && t2ok ? "ok\n" : "FAIL\n");

    EnterCriticalSection(&cs);
    struct csjob cj1 = { &cs, 0, 0 };
    struct csjob cj2 = { &cs, 0, 0 };
    HANDLE w1 = CreateThread(0, 0, cs_try_worker, &cj1, 0, 0);
    WaitForSingleObject(w1, 5000);
    LeaveCriticalSection(&cs);
    HANDLE w2 = CreateThread(0, 0, cs_try_worker, &cj2, 0, 0);
    WaitForSingleObject(w2, 5000);
    say("pe-mod: cs try cross-thread ");
    say(cj1.got == 0 && cj2.got == 1 ? "ok\n" : "FAIL\n");

    struct csjob cj3 = { &cs, 0, 0 };
    EnterCriticalSection(&cs);
    HANDLE w3 = CreateThread(0, 0, cs_block_worker, &cj3, 0, 0);
    LeaveCriticalSection(&cs);
    WaitForSingleObject(w3, 5000);
    say("pe-mod: cs blocking wait ");
    say(cj3.entered == 1 ? "ok\n" : "FAIL\n");
    DeleteCriticalSection(&cs);

    say("pe-mod: done\n");
    ExitProcess(0);
}
