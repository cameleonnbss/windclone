/* WindClone - Win32 layer entry (lot jeux et compatibilite .exe 0.1.913).
 *
 * Le corps historique reste dans win32_orig.inc, inclus tel quel. Ce fichier
 * ajoute, autour de win32_syscall, les entrees 0.1.913 : formatage large
 * UCRT, dialogues sur ressource RT_DIALOG et GDI alpha par pixel / BitBlt
 * entre DC quelconques. SPDX-License-Identifier: MIT
 */
#define win32_syscall win32_898_old_syscall
#include "win32_orig.inc"
#undef win32_syscall

#include "win32_api_898.h"
#include "win32_898_ucrt.inc"
#include "win32_898_dlg.inc"
#include "win32_898_gdi.inc"
#include "win32_899_clip.inc"
#include "win32_898_api.inc"
