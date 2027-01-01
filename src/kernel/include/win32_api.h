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


/* --- lot GUI 0.1.782 : fenetres, controles, menus, GDI, media -------- */
#define WIN32_API_RegisterClassW                 515 /* user32 */
#define WIN32_API_RegisterClassExW               516 /* user32 */
#define WIN32_API_CreateWindowExW                517 /* user32 */
#define WIN32_API_DefWindowProcW                 518 /* user32 */
#define WIN32_API_GetMessageW                    519 /* user32 */
#define WIN32_API_PeekMessageW                   520 /* user32 */
#define WIN32_API_DispatchMessageW               521 /* user32 */
#define WIN32_API_PostMessageW                   522 /* user32 */
#define WIN32_API_SendMessageW                   523 /* user32 */
#define WIN32_API_LoadCursorW                    524 /* user32 */
#define WIN32_API_LoadIconW                      525 /* user32 */
#define WIN32_API_LoadImageW                     526 /* user32 */
#define WIN32_API_SetWindowTextW                 527 /* user32 */
#define WIN32_API_GetWindowTextW                 528 /* user32 */
#define WIN32_API_GetWindowTextLengthW           529 /* user32 */
#define WIN32_API_GetWindowTextLengthA           530 /* user32 */
#define WIN32_API_GetWindowLongW                 531 /* user32 */
#define WIN32_API_SetWindowLongW                 532 /* user32 */
#define WIN32_API_GetWindowLongPtrW              533 /* user32 */
#define WIN32_API_SetWindowLongPtrW              534 /* user32 */
#define WIN32_API_CallWindowProcW                535 /* user32 */
#define WIN32_API_FindWindowW                    536 /* user32 */
#define WIN32_API_FindWindowA                    537 /* user32 */
#define WIN32_API_GetDlgItem                     538 /* user32 */
#define WIN32_API_GetParent                      539 /* user32 */
#define WIN32_API_MessageBoxW                    540 /* user32 */
#define WIN32_API_DialogBoxIndirectParamW        541 /* user32 */
#define WIN32_API_DialogBoxParamW                542 /* user32 */
#define WIN32_API_EndDialog                      543 /* user32 */
#define WIN32_API_GetDlgItemTextW                544 /* user32 */
#define WIN32_API_SetDlgItemTextW                545 /* user32 */
#define WIN32_API_GetDlgItemInt                  546 /* user32 */
#define WIN32_API_SetDlgItemInt                  547 /* user32 */
#define WIN32_API_CreateAcceleratorTableW        548 /* user32 */
#define WIN32_API_TranslateAcceleratorW          549 /* user32 */
#define WIN32_API_GetKeyNameTextW                550 /* user32 */
#define WIN32_API_MapVirtualKeyW                 551 /* user32 */
#define WIN32_API_RegisterWindowMessageW         552 /* user32 */
#define WIN32_API_RegisterWindowMessageA         553 /* user32 */
#define WIN32_API_IsCharAlphaNumericW            554 /* user32 */
#define WIN32_API_RegisterHotKey                 555 /* user32 */
#define WIN32_API_UnregisterHotKey               556 /* user32 */
#define WIN32_API_SetWindowsHookExW              557 /* user32 */
#define WIN32_API_UnhookWindowsHookEx            558 /* user32 */
#define WIN32_API_CallNextHookEx                 559 /* user32 */
#define WIN32_API_AttachThreadInput              560 /* user32 */
#define WIN32_API_GetWindowThreadProcessId       561 /* user32 */
#define WIN32_API_SystemParametersInfoW          562 /* user32 */
#define WIN32_API_SystemParametersInfoA          563 /* user32 */
#define WIN32_API_wsprintfW                      564 /* user32 */
#define WIN32_API_ClientToScreen                 565 /* user32 */
#define WIN32_API_ScreenToClient                 566 /* user32 */
#define WIN32_API_DrawTextW                      567 /* user32 */
#define WIN32_API_GetTextExtentPoint32W          568 /* user32 */
#define WIN32_API_GetTextExtentPoint32A          569 /* user32 */
#define WIN32_API_GetTextFaceA                   570 /* user32 */
#define WIN32_API_GetTextMetricsW                571 /* user32 */
#define WIN32_API_GetWindowPlacement             572 /* user32 */
#define WIN32_API_SetWindowPlacement             573 /* user32 */
#define WIN32_API_IsWindowVisible                574 /* user32 */
#define WIN32_API_IsIconic                       575 /* user32 */
#define WIN32_API_BringWindowToTop               576 /* user32 */
#define WIN32_API_CreateMenu                     577 /* user32 */
#define WIN32_API_CreatePopupMenu                578 /* user32 */
#define WIN32_API_AppendMenuW                    579 /* user32 */
#define WIN32_API_AppendMenuA                    580 /* user32 */
#define WIN32_API_InsertMenuW                    581 /* user32 */
#define WIN32_API_ModifyMenuW                    582 /* user32 */
#define WIN32_API_DeleteMenu                     583 /* user32 */
#define WIN32_API_RemoveMenu                     584 /* user32 */
#define WIN32_API_DestroyMenu                    585 /* user32 */
#define WIN32_API_GetMenu                        586 /* user32 */
#define WIN32_API_GetSubMenu                     587 /* user32 */
#define WIN32_API_CheckMenuItem                  588 /* user32 */
#define WIN32_API_TrackPopupMenu                 589 /* user32 */
#define WIN32_API_TrackPopupMenuEx               590 /* user32 */
#define WIN32_API_SetMenu                        591 /* user32 */
#define WIN32_API_DrawMenuBar                    592 /* user32 */
#define WIN32_API_EnableMenuItem                 593 /* user32 */
#define WIN32_API_GetSystemMenu                  594 /* user32 */
#define WIN32_API_GetOpenFileNameW               595 /* comdlg32 */
#define WIN32_API_GetOpenFileNameA               596 /* comdlg32 */
#define WIN32_API_GetSaveFileNameW               597 /* comdlg32 */
#define WIN32_API_GetSaveFileNameA               598 /* comdlg32 */
#define WIN32_API_CommDlgExtendedError           599 /* comdlg32 */
#define WIN32_API_CreateFontW                    600 /* gdi32 */
#define WIN32_API_CreateFontIndirectW            601 /* gdi32 */
#define WIN32_API_CreateFontIndirectA            602 /* gdi32 */
#define WIN32_API_GetCurrentObject               603 /* gdi32 */
#define WIN32_API_GetObjectW                     604 /* gdi32 */
#define WIN32_API_GetObjectA                     605 /* gdi32 */
#define WIN32_API_GetDIBits                      606 /* gdi32 */
#define WIN32_API_StretchBlt                     607 /* gdi32 */
#define WIN32_API_SetStretchBltMode              608 /* gdi32 */
#define WIN32_API_SetBrushOrgEx                  609 /* gdi32 */
#define WIN32_API_SetGraphicsMode                610 /* gdi32 */
#define WIN32_API_SetPolyFillMode                611 /* gdi32 */
#define WIN32_API_SetTextAlign                   612 /* gdi32 */
#define WIN32_API_SaveDC                         613 /* gdi32 */
#define WIN32_API_RestoreDC                      614 /* gdi32 */
#define WIN32_API_BeginPath                      615 /* gdi32 */
#define WIN32_API_EndPath                        616 /* gdi32 */
#define WIN32_API_FillPath                       617 /* gdi32 */
#define WIN32_API_StrokePath                     618 /* gdi32 */
#define WIN32_API_StrokeAndFillPath              619 /* gdi32 */
#define WIN32_API_CloseFigure                    620 /* gdi32 */
#define WIN32_API_PolyBezierTo                   621 /* gdi32 */
#define WIN32_API_ExtCreatePen                   622 /* gdi32 */
#define WIN32_API_SelectClipPath                 623 /* gdi32 */
#define WIN32_API_SelectClipRgn                  624 /* gdi32 */
#define WIN32_API_IntersectClipRect              625 /* gdi32 */
#define WIN32_API_CreateRectRgn                  626 /* gdi32 */
#define WIN32_API_Arc                            627 /* gdi32 */
#define WIN32_API_Polyline                       628 /* gdi32 */
#define WIN32_API_GetFontData                    629 /* gdi32 */
#define WIN32_API_AddFontMemResourceEx           630 /* gdi32 */
#define WIN32_API_RemoveFontMemResourceEx        631 /* gdi32 */
#define WIN32_API_GdiFlush                       632 /* gdi32 */
#define WIN32_API_AlphaBlend                     633 /* msimg32 */
#define WIN32_API_TransparentBlt                 634 /* msimg32 */
#define WIN32_API_waveOutOpen                    635 /* winmm */
#define WIN32_API_waveOutClose                   636 /* winmm */
#define WIN32_API_waveOutPrepareHeader           637 /* winmm */
#define WIN32_API_waveOutUnprepareHeader         638 /* winmm */
#define WIN32_API_waveOutWrite                   639 /* winmm */
#define WIN32_API_waveOutReset                   640 /* winmm */
#define WIN32_API_waveOutPause                   641 /* winmm */
#define WIN32_API_waveOutRestart                 642 /* winmm */
#define WIN32_API_waveOutGetNumDevs              643 /* winmm */
#define WIN32_API_waveOutGetDevCapsA             644 /* winmm */
#define WIN32_API_waveOutGetPosition             645 /* winmm */
#define WIN32_API_GetPrivateProfileStringA       646 /* kernel32 */
#define WIN32_API_WritePrivateProfileStringA     647 /* kernel32 */
#define WIN32_API_GlobalMemoryStatus             648 /* kernel32 */
#define WIN32_API_SHChangeNotify                 649 /* shell32 */
#define WIN32_API_ShellExecuteA                  650 /* shell32 */
#define WIN32_API_ShellExecuteExA                651 /* shell32 */
#define WIN32_API_ShellExecuteW                  652 /* shell32 */
#define WIN32_API_DragAcceptFiles                653 /* shell32 */
#define WIN32_API_DragFinish                     654 /* shell32 */
#define WIN32_API_DragQueryFileA                 655 /* shell32 */
#define WIN32_API_DragQueryFileW                 656 /* shell32 */
#define WIN32_API_Shell_NotifyIconW              657 /* shell32 */
#define WIN32_API_Shell_NotifyIconA              658 /* shell32 */
#define WIN32_API_OpenClipboard                  659 /* user32 */
#define WIN32_API_EmptyClipboard                 660 /* user32 */
#define WIN32_API_GetClipboardData               661 /* user32 */
#define WIN32_API_SetClipboardData               662 /* user32 */
#define WIN32_API_CloseClipboard                 663 /* user32 */
#define WIN32_API_IsClipboardFormatAvailable     664 /* user32 */
#define WIN32_API_RegOpenKeyExW                  665 /* advapi32 */
#define WIN32_API_RegOpenKeyExA                  666 /* advapi32 */
#define WIN32_API_RegQueryValueExW               667 /* advapi32 */
#define WIN32_API_RegQueryValueExA               668 /* advapi32 */
#define WIN32_API_RegSetValueExW                 669 /* advapi32 */
#define WIN32_API_RegSetValueExA                 670 /* advapi32 */
#define WIN32_API_RegDeleteValueW                671 /* advapi32 */
#define WIN32_API_RegDeleteValueA                672 /* advapi32 */
#define WIN32_API_RegDeleteKeyA                  673 /* advapi32 */
#define WIN32_API_RegDeleteKeyW                  674 /* advapi32 */
#define WIN32_API_RegCreateKeyExA                675 /* advapi32 */
#define WIN32_API_RegCreateKeyExW                676 /* advapi32 */
#define WIN32_API_RegCloseKey                    677 /* advapi32 */
#define WIN32_API_RegEnumKeyExA                  678 /* advapi32 */
#define WIN32_API_RegEnumKeyExW                  679 /* advapi32 */
#define WIN32_API_GetDateFormatW                 680 /* kernel32 */
#define WIN32_API_GetTimeFormatW                 681 /* kernel32 */
#define WIN32_API_MulDiv                         682 /* kernel32 */
#define WIN32_API_lstrlenW                       683 /* kernel32 */
#define WIN32_API_lstrcpynW                      684 /* kernel32 */
#define WIN32_API_lstrcmpW                       685 /* kernel32 */
#define WIN32_API_lstrcatW                       686 /* kernel32 */
#define WIN32_API_lstrcpyW                       687 /* kernel32 */
#define WIN32_API_lstrcmpiW                      688 /* kernel32 */
#define WIN32_API_SetProcessWorkingSetSize       689 /* kernel32 */
#define WIN32_API_CreateMutexW                   690 /* kernel32 */
#define WIN32_API_MoveFileExW                    691 /* kernel32 */
#define WIN32_API_GetModuleHandleW               692 /* kernel32 */
#define WIN32_API_GetStartupInfoW                693 /* kernel32 */
#define WIN32_API_GetStartupInfoA                694 /* kernel32 */
#define WIN32_API_SetProcessDPIAware             695 /* user32 */
#define WIN32_API_DwmSetWindowAttribute          696 /* dwmapi */
#define WIN32_API_OpenProcessToken               697 /* advapi32 */
#define WIN32_API_GetTokenInformation            698 /* advapi32 */
#define WIN32_API_GetSidSubAuthority             699 /* advapi32 */
#define WIN32_API_GetSidSubAuthorityCount        700 /* advapi32 */
#define WIN32_API_wcstod                         701 /* ucrt */
#define WIN32_API_strnlen                        702 /* ucrt */
#define WIN32_API_wcsnlen                        703 /* ucrt */
#define WIN32_API__configthreadlocale            704 /* ucrt */
#define WIN32_API___p__wcmdln                    705 /* ucrt */
#define WIN32_API_fputwc                         706 /* ucrt */
#define WIN32_API_setvbuf                        707 /* ucrt */
#define WIN32_API__initterm_e                    708 /* ucrt */
#define WIN32_API__wtoi                          709 /* ucrt */
#define WIN32_API__wtof                          710 /* ucrt */
#define WIN32_API__wcsicmp                       711 /* ucrt */
#define WIN32_API_wcsicmp                        712 /* ucrt */
#define WIN32_API_wcsstr                         713 /* ucrt */
#define WIN32_API_wcsncpy                        714 /* ucrt */
#define WIN32_API_wcsrchr                        715 /* ucrt */
#define WIN32_API_wcscpy                         716 /* ucrt */
#define WIN32_API_wcschr                         717 /* ucrt */
#define WIN32_API__atoi64                        718 /* ucrt */
#define WIN32_API_sincos                         719 /* ucrt */
#define WIN32_API___mingw_vsnprintf              720 /* ucrt */
#define WIN32_API___mingw_vsscanf                721 /* ucrt */
#define WIN32_API_sscanf                         722 /* ucrt */
#define WIN32_API_snprintf                       723 /* ucrt */
#define WIN32_API__stricmp                       724 /* ucrt */
#define WIN32_API_wcsncmp                        725 /* ucrt */


#define WIN32_API_SetWindowLongA                 726 /* user32 */
#define WIN32_API_GetWindowLongA                 727 /* user32 */
#define WIN32_API_SetWindowLongPtrA              728 /* user32 */
#define WIN32_API_GetWindowLongPtrA              729 /* user32 */
#define WIN32_API_CallWindowProcA                730 /* user32 */
#define WIN32_API_InitCommonControlsEx           731 /* comctl32 */
#define WIN32_API_GlobalLock                     732 /* kernel32 */
#define WIN32_API_GlobalUnlock                   733 /* kernel32 */

/* Lot 10 (0.1.798): real child processes. */
#define WIN32_API_CreateProcessA                 734 /* kernel32 */
#define WIN32_API_CreateProcessW                 735 /* kernel32 */
#define WIN32_API_GetExitCodeProcess             736 /* kernel32 */

/* Lot 0.1.813: named sync objects shared between Win32 processes. */
#define WIN32_API_OpenEventA                     737 /* kernel32 */
#define WIN32_API_OpenMutexA                     738 /* kernel32 */
#define WIN32_API_OpenSemaphoreA                 739 /* kernel32 */

/* Lot 0.1.830: fils preemptifs, memoire partagee nommee ouverte par nom. */
#define WIN32_API_OpenFileMappingA               740 /* kernel32 */

/* Lot jeux/compat 0.1.838 : imports Win32 etendus (SQLite, registre, tas, GDI). */
#define WIN32_API_AcquireSRWLockExclusive                741 /* kernel32 */
#define WIN32_API_CompareStringW                         742 /* kernel32 */
#define WIN32_API_CreateFileMappingW                     743 /* kernel32 */
#define WIN32_API_DebugBreak                             744 /* kernel32 */
#define WIN32_API_EncodePointer                          745 /* kernel32 */
#define WIN32_API_EnumSystemLocalesW                     746 /* kernel32 */
#define WIN32_API_FindFirstFileExW                       747 /* kernel32 */
#define WIN32_API_FindFirstFileW                         748 /* kernel32 */
#define WIN32_API_FindNextFileW                          749 /* kernel32 */
#define WIN32_API_FlsAlloc                               750 /* kernel32 */
#define WIN32_API_FlsFree                                751 /* kernel32 */
#define WIN32_API_FlsGetValue                            752 /* kernel32 */
#define WIN32_API_FlsSetValue                            753 /* kernel32 */
#define WIN32_API_FlushViewOfFile                        754 /* kernel32 */
#define WIN32_API_FormatMessageW                         755 /* kernel32 */
#define WIN32_API_FreeLibraryAndExitThread               756 /* kernel32 */
#define WIN32_API_GetACP                                 757 /* kernel32 */
#define WIN32_API_GetCPInfo                              758 /* kernel32 */
#define WIN32_API_GetDriveTypeW                          759 /* kernel32 */
#define WIN32_API_GetFileSizeEx                          760 /* kernel32 */
#define WIN32_API_GetLocaleInfoW                         761 /* kernel32 */
#define WIN32_API_GetModuleHandleExW                     762 /* kernel32 */
#define WIN32_API_GetOEMCP                               763 /* kernel32 */
#define WIN32_API_GetOverlappedResult                    764 /* kernel32 */
#define WIN32_API_GetStringTypeW                         765 /* kernel32 */
#define WIN32_API_GetUserDefaultLCID                     766 /* kernel32 */
#define WIN32_API_HeapCompact                            767 /* kernel32 */
#define WIN32_API_HeapCreate                             768 /* kernel32 */
#define WIN32_API_HeapDestroy                            769 /* kernel32 */
#define WIN32_API_HeapValidate                           770 /* kernel32 */
#define WIN32_API_InitializeCriticalSectionEx            771 /* kernel32 */
#define WIN32_API_InitializeSListHead                    772 /* kernel32 */
#define WIN32_API_InitializeSRWLock                      773 /* kernel32 */
#define WIN32_API_InterlockedFlushSList                  774 /* kernel32 */
#define WIN32_API_InterlockedPushEntrySList              775 /* kernel32 */
#define WIN32_API_IsThreadAFiber                         776 /* kernel32 */
#define WIN32_API_IsValidCodePage                        777 /* kernel32 */
#define WIN32_API_IsValidLocale                          778 /* kernel32 */
#define WIN32_API_LCMapStringW                           779 /* kernel32 */
#define WIN32_API_LockFileEx                             780 /* kernel32 */
#define WIN32_API_OutputDebugStringW                     781 /* kernel32 */
#define WIN32_API_PeekNamedPipe                          782 /* kernel32 */
#define WIN32_API_ReleaseSRWLockExclusive                783 /* kernel32 */
#define WIN32_API_SetEnvironmentVariableW                784 /* kernel32 */
#define WIN32_API_SetFileAttributesW                     785 /* kernel32 */
#define WIN32_API_SetFilePointerEx                       786 /* kernel32 */
#define WIN32_API_SetStdHandle                           787 /* kernel32 */
#define WIN32_API_SystemTimeToTzSpecificLocalTime        788 /* kernel32 */
#define WIN32_API_TryAcquireSRWLockExclusive             789 /* kernel32 */
#define WIN32_API_UnhandledExceptionFilter               790 /* kernel32 */
#define WIN32_API_UnlockFileEx                           791 /* kernel32 */
#define WIN32_API_WaitForSingleObjectEx                  792 /* kernel32 */
#define WIN32_API_RtlPcToFileHeader                      793 /* kernel32 */
#define WIN32_API_RtlCaptureContext                      794 /* kernel32 */

/* Lot jeux/compat 0.1.854 : UCRT manquantes pour nasm.exe (ids 795..817). */
#define WIN32_API__chsize_s                             795 /* ucrt */
#define WIN32_API__fseeki64                             796 /* ucrt */
#define WIN32_API__ftelli64                             797 /* ucrt */
#define WIN32_API__waccess                              798 /* ucrt */
#define WIN32_API__wstat64                              799 /* ucrt */
#define WIN32_API_fgetc                                 800 /* ucrt */
#define WIN32_API_fputs                                 801 /* ucrt */
#define WIN32_API_iscntrl                               802 /* ucrt */
#define WIN32_API_ispunct                               803 /* ucrt */
#define WIN32_API_isxdigit                              804 /* ucrt */
#define WIN32_API_mbrlen                                805 /* ucrt */
#define WIN32_API_mbsrtowcs                             806 /* ucrt */
#define WIN32_API_putc                                  807 /* ucrt */
#define WIN32_API_remove                                808 /* ucrt */
#define WIN32_API_strcspn                               809 /* ucrt */
#define WIN32_API_strpbrk                               810 /* ucrt */
#define WIN32_API_strtol                                811 /* ucrt */
#define WIN32_API_strtoll                               812 /* ucrt */
#define WIN32_API_strtoul                              813 /* ucrt */
#define WIN32_API_strtoull                              814 /* ucrt */
#define WIN32_API_tolower                              815 /* ucrt */
#define WIN32_API_toupper                              816 /* ucrt */
#define WIN32_API_ungetc                               817 /* ucrt */

/* Lot jeux/compat 0.1.873 : sections critiques, threads, modules. */
#define WIN32_API_InitializeCriticalSectionAndSpinCount 818 /* kernel32 */
#define WIN32_API_SetCriticalSectionSpinCount           819 /* kernel32 */
#define WIN32_API_GetThreadId                           820 /* kernel32 */
#define WIN32_API_OpenThread                            821 /* kernel32 */

/* Lot jeux/compat 0.1.890 : controles LISTBOX/LISTVIEW, dialogues communs,
 * barres de defilement et dialogues enfants. */
#define WIN32_API_ChooseColorA                   822 /* comdlg32 */
#define WIN32_API_ChooseColorW                   823 /* comdlg32 */
#define WIN32_API_ChooseFontA                    824 /* comdlg32 */
#define WIN32_API_ChooseFontW                    825 /* comdlg32 */
#define WIN32_API_SetScrollInfo                  826 /* user32 */
#define WIN32_API_GetScrollInfo                  827 /* user32 */
#define WIN32_API_SetScrollPos                   828 /* user32 */
#define WIN32_API_GetScrollPos                   829 /* user32 */
#define WIN32_API_SetScrollRange                 830 /* user32 */
#define WIN32_API_GetScrollRange                 831 /* user32 */
#define WIN32_API_ShowScrollBar                  832 /* user32 */
#define WIN32_API_EnableScrollBar                833 /* user32 */
#define WIN32_API_GetDlgItemTextA                834 /* user32 */
#define WIN32_API_SetDlgItemTextA                835 /* user32 */
#define WIN32_API_DialogBoxIndirectParamA        836 /* user32 */

#define WIN32_API_COUNT 837

#endif
