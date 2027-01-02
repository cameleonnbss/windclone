/* Lot jeux et compatibilite .exe 0.1.913 : trois entrees ajoutees a la table
 * Win32 (formatage large UCRT et dialogue sur ressource ANSI). Le generateur
 * tools/assets/make-win32-dll.py lit aussi ce fichier, sans toucher a
 * win32_api.h. SPDX-License-Identifier: MIT */
#ifndef WIN32_API_898_H
#define WIN32_API_898_H
#define WIN32_API___stdio_common_vswprintf        837 /* ucrt */
#define WIN32_API_DialogBoxParamA                 838 /* user32 */
#ifdef WIN32_API_COUNT
#undef WIN32_API_COUNT
#endif
#define WIN32_API_COUNT 839
#endif
