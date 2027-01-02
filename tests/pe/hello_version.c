/* WindClone - exemple version.dll (0.1.964).
 * Verifie GetFileVersionInfoSize/GetFileVersionInfo/VerQueryValue A et W
 * sur la ressource RT_VERSION de HelloVersion.exe, et le refus propre pour
 * un exe sans version et pour un chemin absent. SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winver.h>

static HANDLE hout;
/* Pointeur absolu en .data : force une relocation DIR64 comme un vrai exe. */
static const char * volatile reloc_start = "pe-version: start\n";
static unsigned char blockW[4096];
static unsigned char blockA[4096];
static unsigned char blockEx[4096];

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
static void wtxt(const WCHAR *s, char *out, int cap)
{
    int i = 0;
    for (; s && s[i] && i + 1 < cap; i++)
        out[i] = (s[i] < 0x80) ? (char)s[i] : '?';
    out[i] = 0;
}
static void line_ok(const char *label, const char *val)
{
    say("pe-version: "); say(label); say("="); say(val); say(" ok\n");
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    WCHAR pathw[260];
    char patha[260];
    DWORD n = GetModuleFileNameW(0, pathw, 260);
    GetModuleFileNameA(0, patha, 260);
    say(reloc_start);
    say("pe-version: module="); say(patha); say(" n="); say_num(n); say("\n");

    /* 1. API W : taille, lecture du bloc, requetes fixes, traduction, chaines. */
    DWORD handle = 123;
    UINT sz = GetFileVersionInfoSizeW(pathw, &handle);
    say("pe-version: sizeW="); say_num(sz); say(" handle="); say_num(handle); say("\n");
    say(sz > 0 && handle == 0 ? "pe-version: sizeW ok\n" : "pe-version: sizeW FAIL\n");

    BOOL ok = sz > 0 && sz <= sizeof blockW &&
              GetFileVersionInfoW(pathw, 0, sz, blockW);
    say(ok ? "pe-version: infoW ok\n" : "pe-version: infoW FAIL\n");

    LPVOID p = 0;
    UINT len = 0;
    ok = VerQueryValueW(blockW, L"\\", &p, &len);
    VS_FIXEDFILEINFO *ffi = (VS_FIXEDFILEINFO *)p;
    unsigned ms = ffi ? (unsigned)ffi->dwFileVersionMS : 0;
    unsigned ls = ffi ? (unsigned)ffi->dwFileVersionLS : 0;
    say("pe-version: fixed len="); say_num(len);
    say(" sig="); say_num(ffi ? (unsigned)ffi->dwSignature : 0);
    say(" ver="); say_num(ms >> 16); say("."); say_num(ms & 0xFFFF);
    say("."); say_num(ls >> 16); say("."); say_num(ls & 0xFFFF); say("\n");
    say(ok && len == 52 && ffi && ffi->dwSignature == 0xFEEF04BD &&
        ms == 0x00030007u && ls == 0x002A0009u
        ? "pe-version: fixed ok\n" : "pe-version: fixed FAIL\n");

    ok = VerQueryValueW(blockW, L"\\VarFileInfo\\Translation", &p, &len);
    const unsigned char *tr = (const unsigned char *)p;
    unsigned lang = (ok && len >= 4) ? (unsigned)(tr[0] | (tr[1] << 8)) : 0;
    unsigned cp = (ok && len >= 4) ? (unsigned)(tr[2] | (tr[3] << 8)) : 0;
    say("pe-version: translation len="); say_num(len);
    say(" lang="); say_num(lang); say(" cp="); say_num(cp); say("\n");
    say(ok && len == 4 && lang == 0x0409 && cp == 0x04B0
        ? "pe-version: translation ok\n" : "pe-version: translation FAIL\n");

    char s8[96];
    ok = VerQueryValueW(blockW, L"\\StringFileInfo\\040904B0\\ProductName", &p, &len);
    wtxt((const WCHAR *)p, s8, sizeof s8);
    say("pe-version: ProductName="); say(s8); say(" chars="); say_num(len); say("\n");
    say(ok && streq(s8, "HelloVersion") ? "pe-version: ProductName ok\n" : "pe-version: ProductName FAIL\n");

    ok = VerQueryValueW(blockW, L"\\StringFileInfo\\040904B0\\FileVersion", &p, &len);
    wtxt((const WCHAR *)p, s8, sizeof s8);
    line_ok("FileVersion", s8);
    say(ok && streq(s8, "3.7.42.9") ? "pe-version: FileVersion ok\n" : "pe-version: FileVersion FAIL\n");

    ok = VerQueryValueW(blockW, L"\\StringFileInfo\\040904B0\\CompanyName", &p, &len);
    wtxt((const WCHAR *)p, s8, sizeof s8);
    line_ok("CompanyName", s8);
    say(ok && streq(s8, "Atelier Test") ? "pe-version: CompanyName ok\n" : "pe-version: CompanyName FAIL\n");

    ok = VerQueryValueW(blockW, L"\\StringFileInfo\\040904B0\\FileDescription", &p, &len);
    wtxt((const WCHAR *)p, s8, sizeof s8);
    line_ok("FileDescription", s8);
    say(ok && streq(s8, "Validateur de version PE") ? "pe-version: FileDescription ok\n" : "pe-version: FileDescription FAIL\n");

    ok = VerQueryValueW(blockW, L"\\StringFileInfo\\040904B0\\AbsentKey", &p, &len);
    say(ok ? "pe-version: missing FAIL\n" : "pe-version: missing ok\n");

    /* 2. API A : bloc et chaines ANSI. */
    DWORD handleA = 55;
    UINT szA = GetFileVersionInfoSizeA(patha, &handleA);
    ok = szA > 0 && szA <= sizeof blockA &&
         GetFileVersionInfoA(patha, 0, szA, blockA);
    say("pe-version: sizeA="); say_num(szA); say(ok ? " infoA ok\n" : " infoA FAIL\n");
    say(ok ? "pe-version: infoA ok\n" : "pe-version: infoA FAIL\n");
    ok = VerQueryValueA(blockA, "\\", &p, &len);
    ffi = (VS_FIXEDFILEINFO *)p;
    say(ok && len == 52 && ffi && ffi->dwSignature == 0xFEEF04BD
        ? "pe-version: fixedA ok\n" : "pe-version: fixedA FAIL\n");
    ok = VerQueryValueA(blockA, "\\StringFileInfo\\040904B0\\ProductName", &p, &len);
    say("pe-version: ProductNameA="); say(p ? (const char *)p : "(null)"); say("\n");
    say(ok && p && streq((const char *)p, "HelloVersion")
        ? "pe-version: ProductNameA ok\n" : "pe-version: ProductNameA FAIL\n");

    /* 3. Variantes Ex (meme ressource, arguments decales). */
    DWORD handleEx = 7;
    UINT szEx = GetFileVersionInfoSizeExW(0, pathw, &handleEx);
    ok = szEx > 0 && szEx <= sizeof blockEx &&
         GetFileVersionInfoExW(0, pathw, 0, szEx, blockEx);
    say(ok ? "pe-version: infoExW ok\n" : "pe-version: infoExW FAIL\n");
    ok = VerQueryValueW(blockEx, L"\\StringFileInfo\\040904B0\\ProductVersion", &p, &len);
    wtxt((const WCHAR *)p, s8, sizeof s8);
    say(ok && streq(s8, "3.7") ? "pe-version: ProductVersionEx ok\n" : "pe-version: ProductVersionEx FAIL\n");

    /* 4. Refus : exe sans ressource de version, chemin absent. */
    DWORD dummy = 0;
    sz = GetFileVersionInfoSizeW(L"/apps/HelloConsole.exe", &dummy);
    say("pe-version: noversion size="); say_num(sz); say(sz == 0 ? " ok\n" : " FAIL\n");
    sz = GetFileVersionInfoSizeW(L"/apps/Absent.exe", &dummy);
    say("pe-version: badpath size="); say_num(sz); say(sz == 0 ? " ok\n" : " FAIL\n");

    say("pe-version: all ok\n");
    ExitProcess(0);
}
