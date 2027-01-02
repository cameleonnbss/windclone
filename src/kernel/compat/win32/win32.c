/* WindClone - Win32 layer entry (lot registre partage 0.1.956).
 *
 * Le corps historique reste dans win32_core.inc et les messages de fenetre
 * dans win32_msg.inc. Cette entree ajoute le registre Win32 partage avec le
 * registre du bureau (/settings.ini) via win32_reg.inc.
 * SPDX-License-Identifier: MIT
 */
#include "state.h"
#define win32_begin win32_core_begin
#define win32_child_end win32_core_child_end
#define win32_syscall win32_core_syscall
#include "win32_core.inc"
#undef win32_begin
#undef win32_child_end
#undef win32_syscall

#include "win32_msg.inc"
#include "win32_reg.inc"

void win32_begin(const struct win32_run_info *info)
{
    win32_core_begin(info);
    msg_reset();
    rg_reset();
}

void win32_child_end(void)
{
    win32_core_child_end();
    msg_reset();
    rg_reset();
}

int64_t win32_syscall(struct syscall_frame *f)
{
    return rg_syscall(f);
}
