/* WindClone - Win32 layer entry (lot manifeste PE 0.1.948).
 *
 * Le corps historique reste dans win32_core.inc, inclus tel quel. Ce fichier
 * ajoute la lecture du manifeste PE (RT_MANIFEST) au premier appel Win32 et
 * la prise en compte DPI / theme visuel commun. SPDX-License-Identifier: MIT
 */
#define win32_begin win32_core_begin
#define win32_child_end win32_core_child_end
#define win32_syscall win32_core_syscall
#include "win32_core.inc"
#undef win32_begin
#undef win32_child_end
#undef win32_syscall

#include "win32_manifest.inc"

void win32_begin(const struct win32_run_info *info)
{
    manifest_reset();
    win32_core_begin(info);
}

void win32_child_end(void)
{
    manifest_reset();
    win32_core_child_end();
}

int64_t win32_syscall(struct syscall_frame *f)
{
    manifest_once();
    unsigned id = (unsigned)f->r10;
    switch (id) {
    case WIN32_API_SetProcessDPIAware:
        serial_write("win32: SetProcessDPIAware manifest_dpi=");
        serial_write_dec((uint64_t)manifest_dpi);
        serial_write("\n");
        manifest_dpi = 1;
        return 1;
    case WIN32_API_InitCommonControlsEx:
        serial_write("win32: InitCommonControlsEx manifest_theme=");
        serial_write_dec((uint64_t)manifest_theme);
        serial_write("\n");
        return 1;
    default:
        break;
    }
    return win32_core_syscall(f);
}
