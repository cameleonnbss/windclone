/* WindClone - table des API Win32 (surcouche lot version PE 0.1.964).
 * Le tableau historique reste dans win32_api_base.h ; cette surcouche ajoute
 * l'enumeration du presse-papiers (0.1.954) et les fonctions version.dll.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_API_EXT_H
#define WINDCLONE_WIN32_API_EXT_H
#include "win32_api_base.h"
#undef WIN32_API_COUNT
/* Lot presse-papiers 0.1.954 : enumeration des formats. */
#define WIN32_API_EnumClipboardFormats           837 /* user32 */
/* Lot version PE 0.1.964 : version.dll (GetFileVersionInfo*, VerQueryValue). */
#define WIN32_API_GetFileVersionInfoSizeA        838 /* version */
#define WIN32_API_GetFileVersionInfoSizeW        839 /* version */
#define WIN32_API_GetFileVersionInfoA            840 /* version */
#define WIN32_API_GetFileVersionInfoW            841 /* version */
#define WIN32_API_VerQueryValueA                 842 /* version */
#define WIN32_API_VerQueryValueW                 843 /* version */
#define WIN32_API_GetFileVersionInfoSizeExA      844 /* version */
#define WIN32_API_GetFileVersionInfoSizeExW      845 /* version */
#define WIN32_API_GetFileVersionInfoExA          846 /* version */
#define WIN32_API_GetFileVersionInfoExW          847 /* version */
#define WIN32_API_COUNT 848
#endif
