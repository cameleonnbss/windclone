/* WindClone — home DLL with an ordinal export and a forwarded export (0.1.650).
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
/* Absolute pointer in .data: forces a .reloc section for the DLL. */
static const char * volatile fwd_tag = "HelloFwd.dll";
__declspec(dllexport) int AddN(int a, int b) { if (a == 0x7fffffff) return (int)(intptr_t)fwd_tag; return a + b; }
int DllMainCRTStartup(void *h, unsigned reason, void *r)
{
    (void)h; (void)reason; (void)r;
    return 1;
}
