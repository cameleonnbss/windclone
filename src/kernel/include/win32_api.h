/* WindClone - table des API Win32 (surcouche lot registre 0.1.956).
 * Le tableau historique reste dans win32_api_base.h ; cette surcouche ajoute
 * l'enumeration des valeurs du registre.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_API_EXT_H
#define WINDCLONE_WIN32_API_EXT_H
#include "win32_api_base.h"
#undef WIN32_API_COUNT
/* Lot presse-papiers 0.1.954 : enumeration des formats. */
#define WIN32_API_EnumClipboardFormats           837 /* user32 */
/* Lot registre 0.1.956 : enumeration des valeurs. */
#define WIN32_API_RegEnumValueA                  838 /* advapi32 */
#define WIN32_API_RegEnumValueW                  839 /* advapi32 */
#define WIN32_API_COUNT 840
#endif
