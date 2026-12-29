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
 * loader accepts KERNEL32.dll, USER32.dll, GDI32.dll and WINMM.dll from a
 * PE's import table and binds each name to the export of the same name in
 * WIN32.DLL, the way Windows itself splits those libraries into separate
 * files.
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

/* --- kernel32.dll: fichiers (v0.1.604) -------------------------------- */
#define WIN32_API_GetFileSize            51  /* kernel32 */
#define WIN32_API_SetFilePointer         52  /* kernel32 */
#define WIN32_API_GetFileAttributesA     53  /* kernel32 */
#define WIN32_API_DeleteFileA            54  /* kernel32 */
#define WIN32_API_MoveFileA              55  /* kernel32 */
#define WIN32_API_CreateDirectoryA       56  /* kernel32 */
#define WIN32_API_GetCurrentDirectoryA   57  /* kernel32 */
#define WIN32_API_GetTempPathA           58  /* kernel32 */
#define WIN32_API_GetFileType            59  /* kernel32 */
#define WIN32_API_FlushFileBuffers       60  /* kernel32 */
#define WIN32_API_SetEndOfFile           61  /* kernel32 */
#define WIN32_API_FindFirstFileA         62  /* kernel32 */
#define WIN32_API_FindNextFileA          63  /* kernel32 */
#define WIN32_API_FindClose              64  /* kernel32 */

/* --- kernel32.dll: memoire virtuelle et tas (v0.1.604) --------------- */
#define WIN32_API_VirtualAlloc           65  /* kernel32 */
#define WIN32_API_VirtualFree            66  /* kernel32 */
#define WIN32_API_VirtualProtect         67  /* kernel32 */
#define WIN32_API_LocalAlloc             68  /* kernel32 */
#define WIN32_API_LocalFree              69  /* kernel32 */
#define WIN32_API_GlobalAlloc            70  /* kernel32 */
#define WIN32_API_GlobalFree             71  /* kernel32 */
#define WIN32_API_GetProcessHeap         72  /* kernel32 */
#define WIN32_API_HeapReAlloc            73  /* kernel32 */
#define WIN32_API_HeapSize               74  /* kernel32 */

/* --- kernel32.dll: module, processus, texte, temps (v0.1.604) -------- */
#define WIN32_API_GetModuleHandleA       75  /* kernel32 */
#define WIN32_API_GetModuleFileNameA     76  /* kernel32 */
#define WIN32_API_GetCurrentProcess      77  /* kernel32 */
#define WIN32_API_GetCurrentProcessId    78  /* kernel32 */
#define WIN32_API_GetCurrentThread       79  /* kernel32 */
#define WIN32_API_GetEnvironmentVariableA 80 /* kernel32 */
#define WIN32_API_lstrlenA               81  /* kernel32 */
#define WIN32_API_lstrcpyA               82  /* kernel32 */
#define WIN32_API_lstrcmpA               83  /* kernel32 */
#define WIN32_API_lstrcmpiA              84  /* kernel32 */
#define WIN32_API_GetVersion             85  /* kernel32 */
#define WIN32_API_GetTickCount64         86  /* kernel32 */
#define WIN32_API_QueryPerformanceCounter 87 /* kernel32 */
#define WIN32_API_QueryPerformanceFrequency 88 /* kernel32 */
#define WIN32_API_GetSystemTimeAsFileTime 89 /* kernel32 */
#define WIN32_API_GetSystemTime          90  /* kernel32 */
#define WIN32_API_GetLocalTime           91  /* kernel32 */
#define WIN32_API_MultiByteToWideChar    92  /* kernel32 */
#define WIN32_API_WideCharToMultiByte    93  /* kernel32 */
#define WIN32_API_TlsAlloc               94  /* kernel32 */
#define WIN32_API_TlsFree                95  /* kernel32 */
#define WIN32_API_TlsGetValue            96  /* kernel32 */
#define WIN32_API_TlsSetValue            97  /* kernel32 */
#define WIN32_API_SwitchToThread         98  /* kernel32 */
#define WIN32_API_WaitForMultipleObjects 99  /* kernel32 */
#define WIN32_API_GetSystemInfo         100  /* kernel32 */
#define WIN32_API_GetSystemDirectoryA   101  /* kernel32 */
#define WIN32_API_GetEnvironmentStringsW 102 /* kernel32 */
#define WIN32_API_FreeEnvironmentStringsW 103 /* kernel32 */
#define WIN32_API_GetConsoleMode        104  /* kernel32 */
#define WIN32_API_SetConsoleCtrlHandler 105  /* kernel32 */
#define WIN32_API_SetErrorMode          106  /* kernel32 */
#define WIN32_API_DuplicateHandle       107  /* kernel32 */
#define WIN32_API_GetThreadContext      108  /* kernel32 */
#define WIN32_API_SetThreadContext      109  /* kernel32 */
#define WIN32_API_SuspendThread         110  /* kernel32 */
#define WIN32_API_ResumeThread          111  /* kernel32 */
#define WIN32_API_SetUnhandledExceptionFilter 112 /* kernel32 */
#define WIN32_API_SetProcessPriorityBoost 113 /* kernel32 */
#define WIN32_API_GetProcessAffinityMask 114 /* kernel32 */
#define WIN32_API_WriteConsoleW         115  /* kernel32 */
#define WIN32_API_IsDebuggerPresent     116  /* kernel32 */

/* --- user32.dll: fenetre, curseur, entrées, timers (v0.1.604) -------- */
#define WIN32_API_GetDesktopWindow      117  /* user32 */
#define WIN32_API_GetDC                 118  /* user32 */
#define WIN32_API_ReleaseDC             119  /* user32 */
#define WIN32_API_GetWindowRect         120  /* user32 */
#define WIN32_API_SetWindowTextA        121  /* user32 */
#define WIN32_API_GetWindowTextA        122  /* user32 */
#define WIN32_API_EnableWindow          123  /* user32 */
#define WIN32_API_MoveWindow            124  /* user32 */
#define WIN32_API_SetWindowPos          125  /* user32 */
#define WIN32_API_ShowCursor            126  /* user32 */
#define WIN32_API_SetCapture            127  /* user32 */
#define WIN32_API_ReleaseCapture        128  /* user32 */
#define WIN32_API_GetCursorPos          129  /* user32 */
#define WIN32_API_SetCursorPos          130  /* user32 */
#define WIN32_API_GetAsyncKeyState      131  /* user32 */
#define WIN32_API_GetKeyState           132  /* user32 */
#define WIN32_API_MessageBeep           133  /* user32 */
#define WIN32_API_PeekMessageA          134  /* user32 */
#define WIN32_API_TranslateMessage      135  /* user32 */
#define WIN32_API_PostMessageA          136  /* user32 */
#define WIN32_API_SendMessageA          137  /* user32 */
#define WIN32_API_LoadCursorA           138  /* user32 */
#define WIN32_API_SetCursor             139  /* user32 */
#define WIN32_API_SetTimer              140  /* user32 */
#define WIN32_API_KillTimer             141  /* user32 */
#define WIN32_API_GetSystemMetrics      142  /* user32 */
#define WIN32_API_GetForegroundWindow   143  /* user32 */
#define WIN32_API_SetForegroundWindow   144  /* user32 */
#define WIN32_API_GetFocus              145  /* user32 */
#define WIN32_API_SetFocus              146  /* user32 */

/* --- gdi32.dll: formes, pinceaux, bitmap, DIB (v0.1.604) ------------- */
#define WIN32_API_Rectangle             147  /* gdi32  */
#define WIN32_API_Ellipse               148  /* gdi32  */
#define WIN32_API_Polygon               149  /* gdi32  */
#define WIN32_API_MoveToEx              150  /* gdi32  */
#define WIN32_API_LineTo                151  /* gdi32  */
#define WIN32_API_SetPixel              152  /* gdi32  */
#define WIN32_API_GetPixel              153  /* gdi32  */
#define WIN32_API_CreatePen             154  /* gdi32  */
#define WIN32_API_SelectObject          155  /* gdi32  */
#define WIN32_API_DeleteObject          156  /* gdi32  */
#define WIN32_API_CreateCompatibleDC    157  /* gdi32  */
#define WIN32_API_CreateCompatibleBitmap 158  /* gdi32  */
#define WIN32_API_DeleteDC              159  /* gdi32  */
#define WIN32_API_BitBlt                160  /* gdi32  */
#define WIN32_API_StretchDIBits         161  /* gdi32  */
#define WIN32_API_SetDIBitsToDevice     162  /* gdi32  */
#define WIN32_API_CreateDIBSection      163  /* gdi32  */
#define WIN32_API_GetStockObject        164  /* gdi32  */
#define WIN32_API_FrameRect             165  /* gdi32  */
#define WIN32_API_InvertRect            166  /* gdi32  */
#define WIN32_API_SetBkColor            167  /* gdi32  */
#define WIN32_API_SetTextColor          168  /* gdi32  */
#define WIN32_API_SetBkMode             169  /* gdi32  */
#define WIN32_API_DrawTextA             170  /* gdi32  */
#define WIN32_API_FloodFill             171  /* gdi32  */
#define WIN32_API_GetDeviceCaps         172  /* gdi32  */

/* --- winmm.dll: temps multimedia, manettes, son (v0.1.604) ----------- */
#define WIN32_API_timeGetTime           173  /* winmm  */
#define WIN32_API_timeBeginPeriod       174  /* winmm  */
#define WIN32_API_timeEndPeriod         175  /* winmm  */
#define WIN32_API_joyGetNumDevs         176  /* winmm  */
#define WIN32_API_joyGetPosEx           177  /* winmm  */
#define WIN32_API_joyGetPos             178  /* winmm  */
#define WIN32_API_PlaySoundA            179  /* winmm  */

/* --- kernel32: APIs pour outils réels (fzf et suivants) (v0.1.605) -- */
#define WIN32_API_VirtualQuery          180  /* kernel32 */
#define WIN32_API_LoadLibraryW          181  /* kernel32 */
#define WIN32_API_CreateWaitableTimerExW 182 /* kernel32 */
#define WIN32_API_SetWaitableTimer      183  /* kernel32 */
#define WIN32_API_CreateIoCompletionPort 184 /* kernel32 */
#define WIN32_API_GetQueuedCompletionStatusEx 185 /* kernel32 */
#define WIN32_API_PostQueuedCompletionStatus 186 /* kernel32 */
#define WIN32_API_AddVectoredExceptionHandler 187 /* kernel32 */

/* --- advapi32.dll: entropie pour le runtime Go (v0.1.605) ----------- */
#define WIN32_API_SystemFunction036     188  /* advapi32 */


/* --- ws2_32.dll: sockets (stubs suffisants pour le runtime Go) (v0.1.605) -- */
#define WIN32_API_WSAGetOverlappedResult 189  /* ws2_32 */
#define WIN32_API_WSAStartup 190  /* ws2_32 */
#define WIN32_API_WSACleanup 191  /* ws2_32 */
#define WIN32_API_WSAGetLastError 192  /* ws2_32 */
#define WIN32_API_WSASocketW 193  /* ws2_32 */
#define WIN32_API_WSASend 194  /* ws2_32 */
#define WIN32_API_WSARecv 195  /* ws2_32 */
#define WIN32_API_WSARecvFrom 196  /* ws2_32 */
#define WIN32_API_WSASendTo 197  /* ws2_32 */
#define WIN32_API_WSAIoctl 198  /* ws2_32 */
#define WIN32_API_WSAEventSelect 199  /* ws2_32 */
#define WIN32_API_WSAEnumNetworkEvents 200  /* ws2_32 */
#define WIN32_API_WSAWaitForMultipleEvents 201  /* ws2_32 */
#define WIN32_API_WSACreateEvent 202  /* ws2_32 */
#define WIN32_API_WSACloseEvent 203  /* ws2_32 */
#define WIN32_API_WSAResetEvent 204  /* ws2_32 */
#define WIN32_API_WSASetEvent 205  /* ws2_32 */
#define WIN32_API_closesocket 206  /* ws2_32 */
#define WIN32_API_WSAConnect 207  /* ws2_32 */
#define WIN32_API_WSAAccept 208  /* ws2_32 */
#define WIN32_API_WSAPoll 209  /* ws2_32 */
#define WIN32_API_getsockopt 210  /* ws2_32 */
#define WIN32_API_setsockopt 211  /* ws2_32 */
#define WIN32_API_ioctlsocket 212  /* ws2_32 */
#define WIN32_API_bind 213  /* ws2_32 */
#define WIN32_API_listen 214  /* ws2_32 */
#define WIN32_API_accept 215  /* ws2_32 */
#define WIN32_API_connect 216  /* ws2_32 */
#define WIN32_API_getpeername 217  /* ws2_32 */
#define WIN32_API_getsockname 218  /* ws2_32 */
#define WIN32_API_select 219  /* ws2_32 */
#define WIN32_API_htons 220  /* ws2_32 */
#define WIN32_API_ntohs 221  /* ws2_32 */
#define WIN32_API_htonl 222  /* ws2_32 */
#define WIN32_API_ntohl 223  /* ws2_32 */
#define WIN32_API_GetAddrInfoW 224  /* ws2_32 */
#define WIN32_API_FreeAddrInfoW 225  /* ws2_32 */
#define WIN32_API_GetAddrInfoExW 226  /* ws2_32 */
#define WIN32_API_getaddrinfo 227  /* ws2_32 */
#define WIN32_API_freeaddrinfo 228  /* ws2_32 */
#define WIN32_API_inet_addr 229  /* ws2_32 */
#define WIN32_API_inet_ntoa 230  /* ws2_32 */
#define WIN32_API_gethostname 231  /* ws2_32 */
#define WIN32_API_WSAStringToAddressW 232  /* ws2_32 */
#define WIN32_API_WSAAddressToStringW 233  /* ws2_32 */
#define WIN32_API_WSAEnumProtocolsW 234  /* ws2_32 */


/* --- kernel32/ntdll: optionnelles demandées par Go (v0.1.605) ------- */
#define WIN32_API_AddDllDirectory 235  /* kernel32 */
#define WIN32_API_AddVectoredContinueHandler 236  /* kernel32 */
#define WIN32_API_LoadLibraryExA 237  /* kernel32 */
#define WIN32_API_LoadLibraryExW 238  /* kernel32 */
#define WIN32_API_NtWaitForSingleObject 239  /* ntdll */
#define WIN32_API_RtlGetCurrentPeb 240  /* ntdll */
#define WIN32_API_RtlGetNtVersionNumbers 241  /* ntdll */

#define WIN32_API_GetSystemDirectoryW 242  /* kernel32 */

#define WIN32_API_GetCommandLineW   243  /* kernel32 */
#define WIN32_API_SetFileCompletionNotificationModes 244  /* kernel32 */

#define WIN32_API_GetEnvironmentVariableW 245  /* kernel32 */
#define WIN32_API_GetFileInformationByHandleEx 246  /* kernel32 */

#define WIN32_API_GetConsoleOutputCP 247  /* kernel32 */
#define WIN32_API_SetConsoleOutputCP 248  /* kernel32 */
#define WIN32_API_GetConsoleCP      249  /* kernel32 */

/* --- shfmt (Go) : six imports supplementaires du runtime (v0.1.637) --- */
#define WIN32_API_WerSetFlags        250  /* kernel32 */
#define WIN32_API_WerGetFlags        251  /* kernel32 */
#define WIN32_API_RtlVirtualUnwind   252  /* kernel32 */
#define WIN32_API_RtlLookupFunctionEntry 253  /* kernel32 */
#define WIN32_API_RaiseFailFastException 254  /* kernel32 */
#define WIN32_API_GetErrorMode       255  /* kernel32 */
#define WIN32_API_BCryptGenRandom    256  /* kernel32 */
#define WIN32_API_ProcessPrng        257  /* kernel32 */
#define WIN32_API_RtlGetVersion      258  /* kernel32 */



/* --- lot jeux/exe 0.1.662 : jq (UCRT), snake (GDI/user32) et shlwapi --- */
/* kernel32 */
#define WIN32_API_AreFileApisANSI                        259  /* kernel32 */
#define WIN32_API_GetHandleInformation                   260  /* kernel32 */
#define WIN32_API_GetThreadPriority                      261  /* kernel32 */
#define WIN32_API_GetTimeZoneInformation                 262  /* kernel32 */
#define WIN32_API_IsDBCSLeadByteEx                       263  /* kernel32 */
#define WIN32_API_IsProcessorFeaturePresent              264  /* kernel32 */
#define WIN32_API_OpenProcess                            265  /* kernel32 */
#define WIN32_API_OutputDebugStringA                     266  /* kernel32 */
#define WIN32_API_RaiseException                         267  /* kernel32 */
#define WIN32_API_SetConsoleMode                         268  /* kernel32 */
#define WIN32_API_SetProcessAffinityMask                 269  /* kernel32 */
#define WIN32_API_SetThreadPriority                      270  /* kernel32 */
#define WIN32_API_TerminateProcess                       271  /* kernel32 */
#define WIN32_API_TryEnterCriticalSection                272  /* kernel32 */
/* shlwapi */
#define WIN32_API_PathIsRelativeA                        273  /* shlwapi */
/* user32 */
#define WIN32_API_AdjustWindowRectEx                     274  /* user32 */
#define WIN32_API_LoadIconA                              275  /* user32 */
#define WIN32_API_RegisterClassExA                       276  /* user32 */
/* gdi32 */
#define WIN32_API_CreateFontA                            277  /* gdi32 */
#define WIN32_API_RoundRect                              278  /* gdi32 */
/* ucrt */
#define WIN32_API__ultoa                                 279  /* ucrt */
#define WIN32_API_atoi                                   280  /* ucrt */
#define WIN32_API_mbrtowc                                281  /* ucrt */
#define WIN32_API_wcrtomb                                282  /* ucrt */
#define WIN32_API___p__environ                           283  /* ucrt */
#define WIN32_API___p__wenviron                          284  /* ucrt */
#define WIN32_API_getenv                                 285  /* ucrt */
#define WIN32_API__fstat64                               286  /* ucrt */
#define WIN32_API__fullpath                              287  /* ucrt */
#define WIN32_API__lock_file                             288  /* ucrt */
#define WIN32_API__stat64                                289  /* ucrt */
#define WIN32_API__unlock_file                           290  /* ucrt */
#define WIN32_API__set_new_mode                          291  /* ucrt */
#define WIN32_API_calloc                                 292  /* ucrt */
#define WIN32_API_free                                   293  /* ucrt */
#define WIN32_API_malloc                                 294  /* ucrt */
#define WIN32_API_realloc                                295  /* ucrt */
#define WIN32_API_localeconv                             296  /* ucrt */
#define WIN32_API_setlocale                              297  /* ucrt */
#define WIN32_API___setusermatherr                       298  /* ucrt */
#define WIN32_API__fdopen                                299  /* ucrt */
#define WIN32_API__j0                                    300  /* ucrt */
#define WIN32_API__j1                                    301  /* ucrt */
#define WIN32_API__jn                                    302  /* ucrt */
#define WIN32_API__y0                                    303  /* ucrt */
#define WIN32_API__y1                                    304  /* ucrt */
#define WIN32_API__yn                                    305  /* ucrt */
#define WIN32_API_acos                                   306  /* ucrt */
#define WIN32_API_acosh                                  307  /* ucrt */
#define WIN32_API_asin                                   308  /* ucrt */
#define WIN32_API_asinh                                  309  /* ucrt */
#define WIN32_API_atan                                   310  /* ucrt */
#define WIN32_API_atan2                                  311  /* ucrt */
#define WIN32_API_atanh                                  312  /* ucrt */
#define WIN32_API_cbrt                                   313  /* ucrt */
#define WIN32_API_cos                                    314  /* ucrt */
#define WIN32_API_cosh                                   315  /* ucrt */
#define WIN32_API_erf                                    316  /* ucrt */
#define WIN32_API_erfc                                   317  /* ucrt */
#define WIN32_API_exp                                    318  /* ucrt */
#define WIN32_API_exp2                                   319  /* ucrt */
#define WIN32_API_expm1                                  320  /* ucrt */
#define WIN32_API_fdim                                   321  /* ucrt */
#define WIN32_API_floor                                  322  /* ucrt */
#define WIN32_API_fma                                    323  /* ucrt */
#define WIN32_API_fmax                                   324  /* ucrt */
#define WIN32_API_fmin                                   325  /* ucrt */
#define WIN32_API_fmod                                   326  /* ucrt */
#define WIN32_API_frexp                                  327  /* ucrt */
#define WIN32_API_hypot                                  328  /* ucrt */
#define WIN32_API_log                                    329  /* ucrt */
#define WIN32_API_log10                                  330  /* ucrt */
#define WIN32_API_log1p                                  331  /* ucrt */
#define WIN32_API_log2                                   332  /* ucrt */
#define WIN32_API_logb                                   333  /* ucrt */
#define WIN32_API_modf                                   334  /* ucrt */
#define WIN32_API_nearbyint                              335  /* ucrt */
#define WIN32_API_nextafter                              336  /* ucrt */
#define WIN32_API_pow                                    337  /* ucrt */
#define WIN32_API_remainder                              338  /* ucrt */
#define WIN32_API_round                                  339  /* ucrt */
#define WIN32_API_sin                                    340  /* ucrt */
#define WIN32_API_sinh                                   341  /* ucrt */
#define WIN32_API_sqrt                                   342  /* ucrt */
#define WIN32_API_tan                                    343  /* ucrt */
#define WIN32_API_tanh                                   344  /* ucrt */
#define WIN32_API_tgamma                                 345  /* ucrt */
#define WIN32_API___C_specific_handler                   346  /* kernel32 */
#define WIN32_API___intrinsic_setjmpex                   347  /* ucrt */
#define WIN32_API_longjmp                                348  /* ucrt */
#define WIN32_API_memchr                                 349  /* ucrt */
#define WIN32_API_memcmp                                 350  /* ucrt */
#define WIN32_API_memcpy                                 351  /* ucrt */
#define WIN32_API_memmove                                352  /* ucrt */
#define WIN32_API_strchr                                 353  /* ucrt */
#define WIN32_API_strrchr                                354  /* ucrt */
#define WIN32_API_strstr                                 355  /* ucrt */
#define WIN32_API___p___argc                             356  /* ucrt */
#define WIN32_API___p___argv                             357  /* ucrt */
#define WIN32_API___p___wargv                            358  /* ucrt */
#define WIN32_API__beginthreadex                         359  /* ucrt */
#define WIN32_API__cexit                                 360  /* ucrt */
#define WIN32_API__configure_narrow_argv                 361  /* ucrt */
#define WIN32_API__configure_wide_argv                   362  /* ucrt */
#define WIN32_API__crt_at_quick_exit                     363  /* ucrt */
#define WIN32_API__crt_atexit                            364  /* ucrt */
#define WIN32_API__endthreadex                           365  /* ucrt */
#define WIN32_API__errno                                 366  /* ucrt */
#define WIN32_API__exit                                  367  /* ucrt */
#define WIN32_API__initialize_narrow_environment         368  /* ucrt */
#define WIN32_API__initialize_wide_environment           369  /* ucrt */
#define WIN32_API__initterm                              370  /* ucrt */
#define WIN32_API__set_app_type                          371  /* ucrt */
#define WIN32_API__set_invalid_parameter_handler         372  /* ucrt */
#define WIN32_API__wassert                               373  /* ucrt */
#define WIN32_API_abort                                  374  /* ucrt */
#define WIN32_API_exit                                   375  /* ucrt */
#define WIN32_API_perror                                 376  /* ucrt */
#define WIN32_API_raise                                  377  /* ucrt */
#define WIN32_API_signal                                 378  /* ucrt */
#define WIN32_API_strerror                               379  /* ucrt */
#define WIN32_API___acrt_iob_func                        380  /* ucrt */
#define WIN32_API___p__commode                           381  /* ucrt */
#define WIN32_API___p__fmode                             382  /* ucrt */
#define WIN32_API___stdio_common_vfprintf                383  /* ucrt */
#define WIN32_API___stdio_common_vfwprintf               384  /* ucrt */
#define WIN32_API___stdio_common_vsprintf                385  /* ucrt */
#define WIN32_API__close                                 386  /* ucrt */
#define WIN32_API__fileno                                387  /* ucrt */
#define WIN32_API__get_osfhandle                         388  /* ucrt */
#define WIN32_API__isatty                                389  /* ucrt */
#define WIN32_API__open                                  390  /* ucrt */
#define WIN32_API__setmode                               391  /* ucrt */
#define WIN32_API__wfopen                                392  /* ucrt */
#define WIN32_API_clearerr                               393  /* ucrt */
#define WIN32_API_fclose                                 394  /* ucrt */
#define WIN32_API_feof                                   395  /* ucrt */
#define WIN32_API_ferror                                 396  /* ucrt */
#define WIN32_API_fflush                                 397  /* ucrt */
#define WIN32_API_fgets                                  398  /* ucrt */
#define WIN32_API_fputc                                  399  /* ucrt */
#define WIN32_API_fread                                  400  /* ucrt */
#define WIN32_API_fwrite                                 401  /* ucrt */
#define WIN32_API_getc                                   402  /* ucrt */
#define WIN32_API__strdup                                403  /* ucrt */
#define WIN32_API__strnicmp                              404  /* ucrt */
#define WIN32_API_isalnum                                405  /* ucrt */
#define WIN32_API_isalpha                                406  /* ucrt */
#define WIN32_API_isspace                                407  /* ucrt */
#define WIN32_API_memset                                 408  /* ucrt */
#define WIN32_API_strcmp                                 409  /* ucrt */
#define WIN32_API_strcpy                                 410  /* ucrt */
#define WIN32_API_strlen                                 411  /* ucrt */
#define WIN32_API_strncmp                                412  /* ucrt */
#define WIN32_API_strncpy                                413  /* ucrt */
#define WIN32_API_strspn                                 414  /* ucrt */
#define WIN32_API_wcslen                                 415  /* ucrt */
#define WIN32_API___daylight                             416  /* ucrt */
#define WIN32_API___timezone                             417  /* ucrt */
#define WIN32_API___tzname                               418  /* ucrt */
#define WIN32_API__gmtime64                              419  /* ucrt */
#define WIN32_API__localtime64                           420  /* ucrt */
#define WIN32_API__localtime64_s                         421  /* ucrt */
#define WIN32_API__mkgmtime64                            422  /* ucrt */
#define WIN32_API__time64                                423  /* ucrt */
#define WIN32_API__tzset                                 424  /* ucrt */
#define WIN32_API_strftime                               425  /* ucrt */
#define WIN32_API_qsort                                  426  /* ucrt */
#define WIN32_API_rand                                   427  /* ucrt */
#define WIN32_API_rand_s                                 428  /* ucrt */

#define WIN32_API__write 429  /* ucrt */
#define WIN32_API_RemoveVectoredExceptionHandler 430  /* kernel32 */

/* --- lot jeux/exe 0.1.677 : UCRT fichiers, flux et outils (zlib) ---- */
#define WIN32_API__read         431  /* ucrt */
#define WIN32_API__lseeki64     432  /* ucrt */
#define WIN32_API_fopen         433  /* ucrt */
#define WIN32_API_fileno        434  /* ucrt */
#define WIN32_API_unlink        435  /* ucrt */
#define WIN32_API_strcat        436  /* ucrt */
#define WIN32_API___mingw_vfprintf 437 /* ucrt */
#define WIN32_API_setmode      438  /* ucrt */
#define WIN32_API_fdopen       439  /* ucrt */

/* --- lot jeux/exe 0.1.702 : deroulement de pile complet ------------ */
#define WIN32_API_RtlUnwind    440  /* kernel32 */
#define WIN32_API_RtlUnwindEx  441  /* kernel32 */

/* --- lot jeux/exe 0.1.709 : DirectInput8 clavier/souris -------------- */
#define WIN32_API_DirectInput8Create          442 /* dinput8 */
#define WIN32_API_DInput8_QueryInterface      443 /* dinput8 */
#define WIN32_API_DInput8_AddRef              444 /* dinput8 */
#define WIN32_API_DInput8_Release             445 /* dinput8 */
#define WIN32_API_DInput8_CreateDevice        446 /* dinput8 */
#define WIN32_API_DInput8_EnumDevices         447 /* dinput8 */
#define WIN32_API_DInputDevice_QueryInterface 448 /* dinput8 */
#define WIN32_API_DInputDevice_AddRef         449 /* dinput8 */
#define WIN32_API_DInputDevice_Release        450 /* dinput8 */
#define WIN32_API_DInputDevice_GetCapabilities 451 /* dinput8 */
#define WIN32_API_DInputDevice_GetDeviceState 452 /* dinput8 */
#define WIN32_API_DInputDevice_GetDeviceData  453 /* dinput8 */
#define WIN32_API_DInputDevice_SetDataFormat  454 /* dinput8 */
#define WIN32_API_DInputDevice_SetCooperativeLevel 455 /* dinput8 */
#define WIN32_API_DInputDevice_Acquire        456 /* dinput8 */
#define WIN32_API_DInputDevice_Unacquire      457 /* dinput8 */
#define WIN32_API_DInputDevice_Poll           458 /* dinput8 */
#define WIN32_API_DInputDevice_GetProperty    459 /* dinput8 */
#define WIN32_API_DInputDevice_SetProperty    460 /* dinput8 */
#define WIN32_API_DInputDevice_EnumObjects    461 /* dinput8 */
#define WIN32_API_DInputDevice_GetDeviceInfo  462 /* dinput8 */
#define WIN32_API_DInputDevice_GetObjectInfo  463 /* dinput8 */

/* --- lot jeux/exe 0.1.764 : stubs restants (tri, tubes, IPC, GDI) ---- */
#define WIN32_API_bsearch                  464 /* ucrt */
#define WIN32_API__popen                   465 /* ucrt */
#define WIN32_API__pclose                  466 /* ucrt */
#define WIN32_API_CreatePipe               467 /* kernel32 */
#define WIN32_API_CreateFileMappingA       468 /* kernel32 */
#define WIN32_API_MapViewOfFile            469 /* kernel32 */
#define WIN32_API_UnmapViewOfFile          470 /* kernel32 */
#define WIN32_API_GetEnvironmentStringsA   471 /* kernel32 */
#define WIN32_API_FreeEnvironmentStringsA  472 /* kernel32 */

#define WIN32_API_FindResourceA            473 /* kernel32 */
#define WIN32_API_FindResourceW            474 /* kernel32 */
#define WIN32_API_FindResourceExA          475 /* kernel32 */
#define WIN32_API_FindResourceExW          476 /* kernel32 */
#define WIN32_API_LoadResource             477 /* kernel32 */
#define WIN32_API_LockResource             478 /* kernel32 */
#define WIN32_API_SizeofResource           479 /* kernel32 */
#define WIN32_API_FreeResource             480 /* kernel32 */
#define WIN32_API_LoadStringA              481 /* kernel32 */
#define WIN32_API_LoadStringW              482 /* kernel32 */
#define WIN32_API_CreateWaitableTimerA     483 /* kernel32 */
#define WIN32_API_GetFileAttributesExW     484 /* kernel32 */
#define WIN32_API_GetFileAttributesExA     485 /* kernel32 */
#define WIN32_API_GetFullPathNameW         486 /* kernel32 */
#define WIN32_API_GetFullPathNameA         487 /* kernel32 */
#define WIN32_API_CreateFileW              488 /* kernel32 */
#define WIN32_API_ReadConsoleW             489 /* kernel32 */
#define WIN32_API_GetFileInformationByHandle 490 /* kernel32 */

/* --- lot jeux/compat .exe 0.1.770 : fenetres, dates, GDI 3D ----------- */
#define WIN32_API_CreateWindowA            491 /* user32 */
#define WIN32_API_GetFileTime              492 /* kernel32 */
#define WIN32_API_SetFileTime              493 /* kernel32 */
#define WIN32_API_SetFileAttributesA       494 /* kernel32 */
#define WIN32_API_CopyFileA                495 /* kernel32 */
#define WIN32_API_MoveFileExA              496 /* kernel32 */
#define WIN32_API_RemoveDirectoryA         497 /* kernel32 */
#define WIN32_API_GetTempFileNameA         498 /* kernel32 */
#define WIN32_API_DrawEdge                 499 /* user32 */
#define WIN32_API_GetSysColor              500 /* user32 */
#define WIN32_API_GetSysColorBrush         501 /* user32 */

/* --- lot jeux/compat .exe 0.1.781 : APIs W, repertoires, heures --------- */
#define WIN32_API_GetModuleFileNameW       502 /* kernel32 */
#define WIN32_API_GetCurrentDirectoryW     503 /* kernel32 */
#define WIN32_API_SetCurrentDirectoryA     504 /* kernel32 */
#define WIN32_API_SetCurrentDirectoryW     505 /* kernel32 */
#define WIN32_API_GetTempPathW             506 /* kernel32 */
#define WIN32_API_GetFileAttributesW       507 /* kernel32 */
#define WIN32_API_DeleteFileW              508 /* kernel32 */
#define WIN32_API_CreateDirectoryW         509 /* kernel32 */
#define WIN32_API_GetSystemTimePreciseAsFileTime 510 /* kernel32 */
#define WIN32_API_SystemTimeToFileTime     511 /* kernel32 */
#define WIN32_API_FileTimeToSystemTime     512 /* kernel32 */
#define WIN32_API_GetConsoleScreenBufferInfo 513 /* kernel32 */
#define WIN32_API_SetConsoleTextAttribute  514 /* kernel32 */

#define WIN32_API_COUNT 514

#endif
