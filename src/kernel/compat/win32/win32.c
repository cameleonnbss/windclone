/* WindClone - Win32 layer entry (lot messages de fenetre 0.1.953).
 *
 * Le corps historique reste dans win32_core.inc, inclus tel quel. Ce fichier
 * ajoute la boucle de messages reelle : WM_PAINT avec zone invalide suivie et
 * BeginPaint/EndPaint reels, WM_COMMAND (clic bouton, BM_CLICK), WM_NOTIFY
 * (NMHDR des controles vers la fenetre parente), SendMessage/PostMessage vers
 * une autre fenetre et SetTimer/KillTimer avec WM_TIMER et TIMERPROC.
 * SPDX-License-Identifier: MIT
 */
#define win32_begin win32_core_begin
#define win32_child_end win32_core_child_end
#define win32_syscall win32_core_syscall
#include "win32_core.inc"
#undef win32_begin
#undef win32_child_end
#undef win32_syscall

#include "win32_msg.inc"
#include "pe.h"

void win32_begin(const struct win32_run_info *info)
{
    win32_core_begin(info);
    msg_reset();
    /* Ressource RT_VERSION : nom et version de l'application (0.1.964). */
    {
        struct pe_app_version av;
        const char *ep = pe_exe_path();
        if (ep != NULL && pe_read_app_version(ep, &av)) {
            serial_write("pe: app name=");
            serial_write(av.product[0] ? av.product : av.description);
            serial_write(" version=");
            serial_write(av.version);
            serial_write(" publisher=");
            serial_write(av.publisher);
            serial_write("\n");
        }
    }
}

void win32_child_end(void)
{
    win32_core_child_end();
    msg_reset();
}

int64_t win32_syscall(struct syscall_frame *f)
{
    return win32_msg_syscall(f);
}
