/* WindClone - HelloManifest (lot manifeste PE 0.1.948).
 * Programme console minimal : demande DPI aware et les controles communs,
 * le noyau lit RT_MANIFEST avant ces appels. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <commctrl.h>

static const char *volatile g_done = "pe-manifest: dpi=ok theme=ok done\n";
static const char *volatile g_fail = "pe-manifest: FAIL\n";

static void put(HANDLE h, const char *s, int n)
{
    DWORD w = 0;
    WriteFile(h, s, (DWORD)n, &w, 0);
}

void mainCRTStartup(void)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    put(h, "pe-manifest: start\n", 19);
    BOOL dpi = SetProcessDPIAware();
    INITCOMMONCONTROLSEX ic;
    ic.dwSize = sizeof ic;
    ic.dwICC = ICC_WIN95_CLASSES;
    BOOL cc = InitCommonControlsEx(&ic);
    const char *done = g_done;
    const char *fail = g_fail;
    const char *msg = dpi && cc ? done : fail;
    int len = 0;
    while (msg[len]) len++;
    put(h, msg, len);
    ExitProcess((dpi && cc) ? 0 : 3);
}
