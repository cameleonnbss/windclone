/* WindClone — window example: a real PE32+ GUI program built with mingw-w64.
 *
 * Uses the user32/gdi32 subset of the minimal Win32 layer: RegisterClassA,
 * CreateWindowExA, DefWindowProcA, ShowWindow, UpdateWindow, GetMessageA,
 * DispatchMessageA, MessageBoxA, BeginPaint, EndPaint, GetClientRect,
 * FillRect, TextOutA and CreateSolidBrush. The window procedure paints a blue
 * client area with one line of text; the kernel calls it for WM_PAINT through
 * a ring-3 upcall, and GetMessageA ends the loop with WM_QUIT.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Absolute pointer in .data: forces a DIR64 base relocation so the GUI
 * example is relocated by the loader just like the console one. */
const char *win_title = "Hello PE Window";

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(RGB(0, 80, 160));
        FillRect(hdc, &rc, b);
        TextOutA(hdc, 12, 12, "Hello from a Win32 PE window!", 29);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMainCRTStartup(void)
{
    WNDCLASSA wc;
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)0;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszMenuName = 0;
    wc.lpszClassName = "WindClass";
    RegisterClassA(&wc);

    MessageBoxA(0, "PE window runtime ready", "WindClone Win32", MB_OK);

    HWND hwnd = CreateWindowExA(0, "WindClass", win_title,
                                WS_OVERLAPPEDWINDOW, 60, 60, 320, 200,
                                0, 0, (HINSTANCE)0, 0);
    if (hwnd == 0)
        return 1;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0)
        DispatchMessageA(&msg);
    return 0;
}
