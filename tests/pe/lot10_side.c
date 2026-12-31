/* WindClone — lot 10 (0.1.801) side DLL placed next to its exe.
 *
 * SideAdd is exported by name and ordinal 1; SideHello by name; SideOrd only
 * by ordinal 7 (NONAME), so GetProcAddress can only find it by ordinal.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllexport) int WINAPI SideAdd(int a, int b)
{
    return a + b + 100;
}

__declspec(dllexport) int WINAPI SideOrd(int x)
{
    return x * 3;
}

/* Absolute pointer in .data: forces a DIR64 relocation so the loader can
 * relocate the DLL from 0x180000000 to its dynamic slot. */
const char *side_hello_msg = "hello from Lot10Side.dll next to the exe";

__declspec(dllexport) const char * WINAPI SideHello(void)
{
    return side_hello_msg;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h;
    (void)reason;
    (void)reserved;
    return TRUE;
}
