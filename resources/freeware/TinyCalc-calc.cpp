#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#pragma comment(lib, "dwmapi.lib")
#include <dwmapi.h>

static HWND gBtns[25];

enum : int {
    IDC_DISPLAY = 1,
    IDC_BTN_BASE = 100,
};

static HWND gDisplay;
static wchar_t gBuf[32] = L"0";
static double gAcc = 0, gMem = 0;
static wchar_t gOp = 0;
static bool gFresh = true;

static void SetDisp(const wchar_t* s) {
    lstrcpynW(gBuf, s, 32);
    SetWindowTextW(gDisplay, gBuf);
}

static double ParseDisp() { return wcstod(gBuf, nullptr); }

static void FormatResult(double v) {
    wchar_t tmp[32];
    swprintf(tmp, 32, L"%.10g", v);
    SetDisp(tmp);
}

static double Compute(double a, double b, wchar_t op) {
    switch (op) {
        case L'+': return a + b;
        case L'-': return a - b;
        case L'*': return a * b;
        case L'/': return b ? a / b : 0;
    }
    return b;
}

static void OnDigit(wchar_t d) {
    if (gFresh || (gBuf[0] == L'0' && !gBuf[1])) {
        gBuf[0] = d; gBuf[1] = 0;
        gFresh = false;
    } else if (lstrlenW(gBuf) < 30) {
        int n = lstrlenW(gBuf);
        gBuf[n] = d; gBuf[n+1] = 0;
    }
    SetDisp(gBuf);
}

static void OnOperator(wchar_t op) {
    double cur = ParseDisp();
    if (gOp && !gFresh) gAcc = Compute(gAcc, cur, gOp);
    else if (!gOp) gAcc = cur;
    gOp = op;
    gFresh = true;
}

static void OnEquals() {
    if (!gOp) return;
    gAcc = Compute(gAcc, ParseDisp(), gOp);
    FormatResult(gAcc);
    gOp = 0;
    gFresh = true;
}

static void OnClear() {
    gAcc = 0; gOp = 0; gFresh = true;
    SetDisp(L"0");
}

static void OnBack() {
    int n = lstrlenW(gBuf);
    if (n > 1) gBuf[n-1] = 0;
    else wcscpy(gBuf, L"0");
    SetDisp(gBuf);
}

static void OnNeg() {
    double v = -ParseDisp();
    FormatResult(v);
}

static void OnPercent() {
    double v = ParseDisp() / 100.0;
    FormatResult(v);
}

static void OnChar(wchar_t ch) {
    if (ch >= L'0' && ch <= L'9') { OnDigit(ch); return; }
    if (ch == L'.' && !wcschr(gBuf, L'.')) { OnDigit(L'.'); return; }
    if (ch == L'+' || ch == L'-' || ch == L'*' || ch == L'/') { OnOperator(ch); return; }
    if (ch == L'\r' || ch == L'\n' || ch == L'=') { OnEquals(); return; }
    if (ch == L'c' || ch == L'C' || ch == 27) OnClear();
    if (ch == L'\b') OnBack();
}

static void CreateButtons(HWND parent) {
    static const wchar_t* labels[] = {
        L"MC", L"MR", L"M+", L"M-", L"←",
        L"7", L"8", L"9", L"/", L"%",
        L"4", L"5", L"6", L"*", L"+/-",
        L"1", L"2", L"3", L"-", L"=",
        L"C", L"0", L".", L"+", L""
    };

    for (int i = 0; i < 25; ++i) {
        if (!labels[i][0]) { gBtns[i] = nullptr; continue; }
        gBtns[i] = CreateWindowW(
            L"BUTTON", labels[i],
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            0, 0, 0, 0,
            parent,
            (HMENU)(INT_PTR)(IDC_BTN_BASE + i),
            nullptr, nullptr
        );
    }
}

static void Layout(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);

    MoveWindow(gDisplay, 6, 6, rc.right - 12, 28, TRUE);

    const int m = 6, g = 4, cols = 5, rows = 5;
    int bw = (rc.right - 2*m - g*(cols-1)) / cols;
    int bh = (rc.bottom - 44 - g*(rows-1)) / rows;
    int y0 = 40;

    for (int i = 0; i < 25; ++i) {
        if (!gBtns[i]) continue;
        int r = i / cols, c = i % cols;
        int x = m + c*(bw + g);
        int y = y0 + r*(bh + g);
        MoveWindow(gBtns[i], x, y, bw, bh, TRUE);
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {

    case WM_CREATE: {
        gDisplay = CreateWindowW(L"STATIC", L"0",
            WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_CENTERIMAGE | WS_BORDER,
            6, 6, 238, 28, hwnd, (HMENU)IDC_DISPLAY, nullptr, nullptr);

        CreateButtons(hwnd);
        Layout(hwnd);

        int pref = 1; // DWMWCP_DONOTROUND
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
        return 0;
    }

    case WM_SIZE:
        Layout(hwnd);
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int idx = id - IDC_BTN_BASE;
        if (idx >= 0 && idx < 25) {

            static const wchar_t map[] =
                L"M"   // MC
                L"R"   // MR
                L"A"   // M+
                L"S"   // M-
                L"\b"  // backspace
                L"7" L"8" L"9" L"/" L"%"
                L"4" L"5" L"6" L"*" L"~"
                L"1" L"2" L"3" L"-" L"="
                L"C" L"0" L"." L"+" L"X";

            wchar_t ch = map[idx];

            switch (ch) {
                case L'M': gMem = 0; break;
                case L'R': FormatResult(gMem); break;
                case L'A': gMem += ParseDisp(); break;
                case L'S': gMem -= ParseDisp(); break;
                case L'\b': OnBack(); break;
                case L'~': OnNeg(); break;
                case L'%': OnPercent(); break;
                case L'C': OnClear(); break;
                case L'=': OnEquals(); break;

                case L'+': case L'-': case L'*': case L'/':
                    OnOperator(ch);
                    break;

                default:
                    OnChar(ch);
            }
        }
        return 0;
    }

    case WM_CHAR:
        OnChar((wchar_t)wp);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"TinyCalc";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowW(L"TinyCalc", L"Calc",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 260, 340,
        nullptr, nullptr, hi, nullptr);

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
