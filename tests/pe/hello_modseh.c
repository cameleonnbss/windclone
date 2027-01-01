/* WindClone — lot 0.1.873 : SEH dans une DLL chargee dynamiquement.
 * modseh_probe (assembleur, hello_modseh.S) porte un .pdata/.xdata et une
 * table de portee __except ; le filtre modseh_filter tourne en ring 3 et
 * journalise son passage. SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces a DIR64 relocation. */
const char *volatile mod_seh_anchor = "anchor";

extern long modseh_filter(EXCEPTION_POINTERS *ep, void *frame);

long modseh_filter(EXCEPTION_POINTERS *ep, void *frame)
{
    (void)frame;
    if (ep && ep->ExceptionRecord &&
        ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
        OutputDebugStringA("modseh: filter access violation");
    else
        OutputDebugStringA("modseh: filter divide");
    return EXCEPTION_EXECUTE_HANDLER;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reason;
    (void)reserved;
    return TRUE;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (mod_seh_anchor[0] == 0) return FALSE;
    return DllMain(h, reason, reserved);
}
