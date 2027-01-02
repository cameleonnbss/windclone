/* WindClone - table des API Win32 (surcouche lot user32 0.1.950).
 * Le tableau historique reste dans win32_api_base.h ; cette surcouche ajoute
 * les fonctions user32 d'introspection fenetres/menus et de coordonnees.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_API_EXT_H
#define WINDCLONE_WIN32_API_EXT_H
#include "win32_api_base.h"
#undef WIN32_API_COUNT
/* Lot user32 0.1.950 : introspection fenetres et menus, coordonnees. */
#define WIN32_API_GetClassNameW                  837 /* user32 */
#define WIN32_API_GetClassNameA                  838 /* user32 */
#define WIN32_API_IsWindow                       839 /* user32 */
#define WIN32_API_GetWindow                      840 /* user32 */
#define WIN32_API_GetDlgCtrlID                   841 /* user32 */
#define WIN32_API_GetMenuItemCount               842 /* user32 */
#define WIN32_API_GetMenuItemID                  843 /* user32 */
#define WIN32_API_GetMenuStringW                 844 /* user32 */
#define WIN32_API_GetMenuStringA                 845 /* user32 */
#define WIN32_API_GetMenuState                   846 /* user32 */
#define WIN32_API_MapWindowPoints                847 /* user32 */

#define WIN32_API_COUNT 848
#endif
