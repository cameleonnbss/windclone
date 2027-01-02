/* WindClone - HelloManifestBad (lot manifeste PE 0.1.948).
 * Manifeste invalide : le chargeur doit l'ignorer, journaliser et laisser le
 * programme s'executer avec le comportement par defaut. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <commctrl.h>

static const char *volatile g_done = "pe-manifest-bad: ran default\n";

static void put(HANDLE h, const char *s, int n)
{
    DWORD w = 0;
    WriteFile(h, s, (DWORD)n, &w, 0);
}

void mainCRTStartup(void)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    put(h, "pe-manifest-bad: start\n", 23);
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX ic;
    ic.dwSize = sizeof ic;
    ic.dwICC = ICC_WIN95_CLASSES;
    InitCommonControlsEx(&ic);
    const char *msg = g_done;
    int len = 0;
    while (msg[len]) len++;
    put(h, msg, len);
    ExitProcess(0);
}
