/* WindClone - HelloCompat (lot jeux et compatibilite .exe 0.1.913).
 * Le programme historique reste dans hello_compat_orig.inc ; ce fichier
 * ajoute les modes ucrtwide, resdlg et gdi3. SPDX-License-Identifier: MIT */
#include <stdarg.h>
#define mainCRTStartup hello_compat_main_old
#include "hello_compat_orig.inc"
#undef mainCRTStartup

#include "hello_compat_898.inc"
#include "hello_compat_899.inc"

void mainCRTStartup(void)
{
    const char *arg = cmd_arg(GetCommandLineA());
    if (!has_word(arg, "ucrtwide") && !has_word(arg, "resdlg") &&
        !has_word(arg, "gdi3") && !has_word(arg, "clip")) {
        hello_compat_main_old();
        return;
    }
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(compat_tag);
    if (has_word(arg, "ucrtwide"))
        test_ucrtwide();
    else if (has_word(arg, "resdlg"))
        test_resdlg();
    else if (has_word(arg, "clip"))
        test_clip();
    else
        test_gdi3();
    ExitProcess(0);
}
