/* WindClone - Win32 layer entry (lot GDI texte et dessin 0.1.957).
 *
 * Le corps historique reste dans win32_core.inc et les messages de fenetre
 * dans win32_msg.inc. Cette entree ajoute le texte GDI reel (TextOutA/W,
 * DrawTextA/W avec SetTextColor/SetBkColor/SetBkMode) via win32_draw.inc ;
 * le dessin de formes, pixels et bitmaps reste celui du coeur.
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
#include "win32_draw.inc"

void win32_begin(const struct win32_run_info *info)
{
    win32_core_begin(info);
    msg_reset();
}

void win32_child_end(void)
{
    win32_core_child_end();
    msg_reset();
}

int64_t win32_syscall(struct syscall_frame *f)
{
    return dw_syscall(f);
}
