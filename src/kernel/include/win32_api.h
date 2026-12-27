/* WindClone — the table of Win32 functions the minimal runtime provides.
 *
 * One number per function. The number is the `id` a stub in WIN32.DLL puts in
 * r10 before `int 0x80` with SYS_WIN32, so the kernel can dispatch it without
 * knowing any name. tools/assets/make-win32-dll.py reads this file to build the DLL's
 * export table and the import libraries the example programs link against;
 * win32.c dispatches by the same numbers through the WIN32_API_* macros. One
 * list, three consumers, so the three cannot drift apart.
 *
 * The comment after each number names the DLL the function belongs to. The
 * loader accepts KERNEL32.dll, USER32.dll and GDI32.dll from a PE's import
 * table and binds each name to the export of the same name in WIN32.DLL, the
 * way Windows itself splits those three libraries into separate files.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_API_H
#define WINDCLONE_WIN32_API_H

/* --- kernel32.dll ------------------------------------------------------ */
#define WIN32_API_GetStdHandle      1  /* kernel32 */
#define WIN32_API_WriteConsoleA     2  /* kernel32 */
#define WIN32_API_ExitProcess       3  /* kernel32 */
#define WIN32_API_HeapAlloc         4  /* kernel32 */
#define WIN32_API_HeapFree          5  /* kernel32 */
#define WIN32_API_CreateFileA       6  /* kernel32 */
#define WIN32_API_ReadFile          7  /* kernel32 */
#define WIN32_API_WriteFile         8  /* kernel32 */
#define WIN32_API_CloseHandle       9  /* kernel32 */
#define WIN32_API_GetCommandLineA  10  /* kernel32 */
#define WIN32_API_Sleep            11  /* kernel32 */
#define WIN32_API_GetTickCount     12  /* kernel32 */

/* --- user32.dll -------------------------------------------------------- */
#define WIN32_API_RegisterClassA   13  /* user32 */
#define WIN32_API_CreateWindowExA  14  /* user32 */
#define WIN32_API_DefWindowProcA   15  /* user32 */
#define WIN32_API_ShowWindow       16  /* user32 */
#define WIN32_API_GetMessageA      17  /* user32 */
#define WIN32_API_DispatchMessageA 18  /* user32 */
#define WIN32_API_MessageBoxA      19  /* user32 */
#define WIN32_API_PostQuitMessage  20  /* user32 */
#define WIN32_API_UpdateWindow     21  /* user32 */
#define WIN32_API_BeginPaint       22  /* user32 */
#define WIN32_API_EndPaint         23  /* user32 */
#define WIN32_API_GetClientRect    24  /* user32 */
#define WIN32_API_InvalidateRect   25  /* user32 */
#define WIN32_API_DestroyWindow    26  /* user32 */

/* --- gdi32.dll --------------------------------------------------------- */
#define WIN32_API_FillRect         27  /* gdi32  */
#define WIN32_API_TextOutA         28  /* gdi32  */
#define WIN32_API_CreateSolidBrush 29  /* gdi32  */

/* --- kernel32.dll: dynamic DLL loading (v0.1.547) --------------------- */
#define WIN32_API_LoadLibraryA    30  /* kernel32 */
#define WIN32_API_GetProcAddress  31  /* kernel32 */
#define WIN32_API_FreeLibrary     32  /* kernel32 */

/* --- kernel32.dll: threads and synchronization (v0.1.554) ------------ */
#define WIN32_API_CreateThread             33  /* kernel32 */
#define WIN32_API_ExitThread               34  /* kernel32 */
#define WIN32_API_WaitForSingleObject      35  /* kernel32 */
#define WIN32_API_InitializeCriticalSection 36 /* kernel32 */
#define WIN32_API_EnterCriticalSection     37  /* kernel32 */
#define WIN32_API_LeaveCriticalSection     38  /* kernel32 */
#define WIN32_API_DeleteCriticalSection    39  /* kernel32 */
#define WIN32_API_GetCurrentThreadId       40  /* kernel32 */

/* --- kernel32.dll: sync objects and thread exit codes (v0.1.561) ----- */
#define WIN32_API_CreateMutexA             41  /* kernel32 */
#define WIN32_API_ReleaseMutex             42  /* kernel32 */
#define WIN32_API_CreateEventA             43  /* kernel32 */
#define WIN32_API_SetEvent                 44  /* kernel32 */
#define WIN32_API_ResetEvent               45  /* kernel32 */
#define WIN32_API_CreateSemaphoreA         46  /* kernel32 */
#define WIN32_API_ReleaseSemaphore         47  /* kernel32 */
#define WIN32_API_GetExitCodeThread        48  /* kernel32 */

/* --- kernel32.dll: erreurs, DLL systeme (v0.1.588) -------------------- */
#define WIN32_API_GetLastError            49  /* kernel32 */
#define WIN32_API_SetLastError            50  /* kernel32 */

#define WIN32_API_COUNT            50

#endif
