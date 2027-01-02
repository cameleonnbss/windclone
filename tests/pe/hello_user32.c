/* WindClone — exemple user32 etendu (lot 0.1.950).
 *
 * Fenetre W, controle enfant STATIC et menu : verifie GetClassNameA/W,
 * IsWindow, GetWindow(GW_CHILD), GetDlgCtrlID, GetMenuItemCount,
 * GetMenuItemID, GetMenuStringA/W, GetMenuState, CheckMenuItem et
 * MapWindowPoints. Les resultats sont journalises par OutputDebugStringW.
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Pointeur absolu en .data : force une relocation DIR64 du chargeur PE. */
const wchar_t *user32_title = L"Hello user32";

static void say(const wchar_t *s)
{
    OutputDebugStringW(s);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMainCRTStartup(void)
{
    WNDCLASSW wc;
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = (HINSTANCE)0;
    wc.hIcon = 0;
    wc.hCursor = 0;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszMenuName = 0;
    wc.lpszClassName = L"HelloUser32Class";
    if (!RegisterClassW(&wc)) {
        say(L"pe-user32: FAIL register");
        return 1;
    }

    HWND hwnd = CreateWindowExW(0, L"HelloUser32Class", user32_title,
                                WS_OVERLAPPEDWINDOW, 80, 70, 420, 260,
                                0, 0, (HINSTANCE)0, 0);
    if (hwnd == 0) {
        say(L"pe-user32: FAIL window");
        return 1;
    }

    HWND child = CreateWindowExW(0, L"STATIC", L"child",
                                 WS_CHILD | WS_VISIBLE, 10, 10, 100, 20,
                                 hwnd, (HMENU)(UINT_PTR)101, (HINSTANCE)0, 0);
    if (child == 0) {
        say(L"pe-user32: FAIL child");
        return 1;
    }

    wchar_t clsW[64];
    char clsA[64];
    if (GetClassNameW(hwnd, clsW, 64) != 16 || clsW[0] != L'H' || clsW[15] != L's') {
        say(L"pe-user32: FAIL GetClassNameW");
        return 1;
    }
    if (GetClassNameA(child, clsA, 64) != 6 || clsA[0] != 'S' || clsA[5] != 'C') {
        say(L"pe-user32: FAIL GetClassNameA");
        return 1;
    }
    say(L"pe-user32: classW=HelloUser32Class classA=STATIC");

    if (GetDlgCtrlID(child) != 101) {
        say(L"pe-user32: FAIL GetDlgCtrlID");
        return 1;
    }
    say(L"pe-user32: ctrlid=101");

    if (!IsWindow(hwnd) || !IsWindow(child) || IsWindow((HWND)0x1234)) {
        say(L"pe-user32: FAIL IsWindow");
        return 1;
    }
    say(L"pe-user32: iswindow=ok");

    if (GetWindow(hwnd, GW_CHILD) != child) {
        say(L"pe-user32: FAIL GetWindow GW_CHILD");
        return 1;
    }
    say(L"pe-user32: child=ok");

    HMENU top = CreateMenu();
    HMENU pop = CreatePopupMenu();
    if (top == 0 || pop == 0) {
        say(L"pe-user32: FAIL menu create");
        return 1;
    }
    AppendMenuW(pop, MF_STRING, 101, L"About");
    AppendMenuW(pop, MF_STRING, 102, L"Open");
    AppendMenuW(pop, MF_SEPARATOR, 0, 0);
    AppendMenuW(pop, MF_STRING, 103, L"Exit");
    AppendMenuW(top, MF_POPUP, (UINT_PTR)pop, L"File");
    SetMenu(hwnd, top);

    HMENU hm = GetMenu(hwnd);
    HMENU sub = GetSubMenu(hm, 0);
    if (hm == 0 || sub == 0) {
        say(L"pe-user32: FAIL GetMenu/GetSubMenu");
        return 1;
    }
    if (GetMenuItemCount(hm) != 1 || GetMenuItemCount(sub) != 4) {
        say(L"pe-user32: FAIL GetMenuItemCount");
        return 1;
    }
    if (GetMenuItemID(sub, 0) != 101 || GetMenuItemID(sub, 3) != 103 ||
        GetMenuItemID(sub, 2) != -1) {
        say(L"pe-user32: FAIL GetMenuItemID");
        return 1;
    }
    say(L"pe-user32: menucount=1,4 ids=101,103 sep=-1");

    wchar_t labelW[64];
    char labelA[64];
    int nW = GetMenuStringW(sub, 0, labelW, 64, MF_BYPOSITION);
    int nA = GetMenuStringA(sub, 102, labelA, 64, MF_BYCOMMAND);
    if (nW != 5 || labelW[0] != L'A' || labelW[4] != L't' ||
        nA != 4 || labelA[0] != 'O' || labelA[3] != 'n') {
        say(L"pe-user32: FAIL GetMenuString");
        return 1;
    }
    say(L"pe-user32: menustr=About,Open");

    if (CheckMenuItem(sub, 101, MF_BYCOMMAND | MF_CHECKED) != 0) {
        say(L"pe-user32: FAIL CheckMenuItem");
        return 1;
    }
    int st = GetMenuState(sub, 101, MF_BYCOMMAND);
    if ((st & MF_CHECKED) == 0) {
        say(L"pe-user32: FAIL GetMenuState");
        return 1;
    }
    say(L"pe-user32: state=checked");

    POINT pt;
    pt.x = 10;
    pt.y = 20;
    MapWindowPoints(hwnd, 0, &pt, 1);
    MapWindowPoints(0, hwnd, &pt, 1);
    if (pt.x != 10 || pt.y != 20) {
        say(L"pe-user32: FAIL MapWindowPoints");
        return 1;
    }
    say(L"pe-user32: map=(10,20)");

    DestroyWindow(hwnd);
    say(L"pe-user32: done");
    return 0;
}
