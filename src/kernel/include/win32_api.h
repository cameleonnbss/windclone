/* WindClone - table des API Win32 (surcouche lot GDI texte 0.1.957).
 * Le tableau historique reste dans win32_api_base.h ; cette surcouche ajoute
 * TextOutW.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_API_EXT_H
#define WINDCLONE_WIN32_API_EXT_H
#include "win32_api_base.h"
#undef WIN32_API_COUNT
/* Lot presse-papiers 0.1.954 : enumeration des formats. */
#define WIN32_API_EnumClipboardFormats           837 /* user32 */
/* Lot GDI texte et dessin 0.1.957 : texte Unicode. */
#define WIN32_API_TextOutW                       838 /* gdi32 */
#define WIN32_API_COUNT 839
#endif
