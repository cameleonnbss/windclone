/* WindClone — dynamic DLL example: a real PE32+ DLL built with mingw-w64.
 *
 * Exports three functions for a program that loads it at run time:
 *   DllBanner()  returns a string pointer stored in .data of the DLL, so the
 *                loader must relocate the image when it lands at 0x51000000
 *                instead of the preferred 0x180000000;
 *   AddNumbers() returns a + b, code that runs from the DLL's own pages;
 *   DllGreet()   writes one line through WriteFile/GetStdHandle, proving the
 *                DLL's own import table is bound to WIN32.DLL.
 * DllMain, called through the DllMainCRTStartup entry point, reports
 * DLL_PROCESS_ATTACH and DLL_PROCESS_DETACH on the console.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void say(const char *s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD w = 0;
    WriteFile(h, s, slen(s), &w, 0);
}

/* Absolute pointer in .data: needs a DIR64 relocation. */
const char *dll_banner = "Hello from a dynamically loaded DLL!";

__declspec(dllexport) const char * WINAPI DllBanner(void)
{
    return dll_banner;
}

__declspec(dllexport) int WINAPI AddNumbers(int a, int b)
{
    return a + b;
}

__declspec(dllexport) void WINAPI DllGreet(void)
{
    say("pe-dll: greeting from HelloDll.dll\n");
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        say("pe-dll: DllMain attach\n");
    else if (reason == DLL_PROCESS_DETACH)
        say("pe-dll: DllMain detach\n");
    return TRUE;
}

/* The DLL's AddressOfEntryPoint: the loader calls it in ring 3 with
 * (HINSTANCE, DWORD, LPVOID), exactly like Windows calls DllMainCRTStartup. */
BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    return DllMain(h, reason, reserved);
}
