/* WindClone — lot 0.1.873 : premiere DLL maison (ressources, ordinal, DllMain).
 * Exporte ModBAdd (nom), ModBCall, ModBOrd (ordinal 7, NONAME) et ModBMsg.
 * DllMain journalise attach/detach pour prouver le comptage de references.
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces a DIR64 relocation. */
const char *volatile mod_b_anchor = "anchor";

__declspec(dllexport) int WINAPI ModBAdd(int a, int b)
{
    return a + b + 200;
}

__declspec(dllexport) int WINAPI ModBOrd(int x)
{
    return x * 5;
}

static const char *modb_msg = "modb constant relocated";

__declspec(dllexport) const char * WINAPI ModBMsg(void)
{
    return modb_msg;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        OutputDebugStringA("modb: DllMain attach");
    else if (reason == DLL_PROCESS_DETACH)
        OutputDebugStringA("modb: DllMain detach");
    return TRUE;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (mod_b_anchor[0] == 0) return FALSE;
    return DllMain(h, reason, reserved);
}
