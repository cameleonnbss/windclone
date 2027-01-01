/* WindClone — lot 0.1.873 : DLL maison qui importe HelloModB.dll.
 * L'import est lie a l'image de HelloModB deja chargee (nom + ordinal).
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces a DIR64 relocation. */
const char *volatile mod_a_anchor = "anchor";

__declspec(dllimport) int WINAPI ModBAdd(int a, int b);
__declspec(dllimport) const char * WINAPI ModBMsg(void);

__declspec(dllexport) int WINAPI ModACallB(int x)
{
    return ModBAdd(x, 1) * 2;
}

__declspec(dllexport) const char * WINAPI ModAFromB(void)
{
    return ModBMsg();
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        OutputDebugStringA("moda: DllMain attach");
    else if (reason == DLL_PROCESS_DETACH)
        OutputDebugStringA("moda: DllMain detach");
    return TRUE;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (mod_a_anchor[0] == 0) return FALSE;
    return DllMain(h, reason, reserved);
}
