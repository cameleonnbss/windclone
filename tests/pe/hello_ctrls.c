/* WindClone — exemple controles Win32 communs (lot 0.1.960).
 *
 * Console PE32+ qui cree une fenetre parente et ses controles reels par
 * CreateWindowExW : STATIC (SS_LEFT et SS_CENTER), EDIT simple ligne,
 * BUTTON (bouton, case a cocher, boutons radio, bouton grise), COMBOBOX.
 * Le programme prouve les messages reels BM_SETCHECK/BM_GETCHECK/BM_CLICK,
 * WM_SETTEXT/WM_GETTEXT sur le champ, CB_ADDSTRING/CB_SETCURSEL/CB_GETCURSEL,
 * puis laisse tools/qemu/test-pe-ctrls.py cliquer les controles et taper au
 * clavier (Tab/Espace). Chaque WM_COMMAND recu est journalise avec son
 * identifiant et son code (BN_CLICKED 0 ou CBN_SELCHANGE 1), et l'etat relu
 * par le programme (BM_GETCHECK, CB_GETCURSEL, WM_GETTEXT) est affiche.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    for (size_t i = 0; i < n; i++) p[i] = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) p[i] = q[i];
    return d;
}

const char *ctrls_tag = "pe-ctrls: start\n";

static HANDLE hout;
static HWND g_parent, g_lbl_left, g_lbl_center, g_edit;
static HWND g_btn, g_chk, g_radio_a, g_radio_b, g_disabled, g_combo;
static int done;
static int cmd_btn, cmd_chk, cmd_ra, cmd_rb, cmd_combo, cmd_bad_lp;
static int cmd_bad_code, cmd_disabled, combo_cbn;
static int edit_changes;
static int last_btn_code, last_combo_code;

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(hout, s, slen(s), &w, 0);
}

static void say_num(unsigned v)
{
    char b[16];
    int n = 0;
    if (v == 0) {
        b[n++] = '0';
    } else {
        char t[16];
        int k = 0;
        while (v > 0) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
        while (k > 0) b[n++] = t[--k];
    }
    b[n] = '\0';
    say(b);
}

static int weq(const wchar_t *a, const wchar_t *b)
{
    int i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static void report(const char *what, int ok)
{
    say("pe-ctrls: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
}

static LRESULT CALLBACK WndProcW(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HBRUSH b = CreateSolidBrush(RGB(10, 20, 30));
        FillRect(dc, &ps.rcPaint, b);
        DeleteObject(b);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_COMMAND: {
        int id = (int)LOWORD(wp);
        int code = (int)HIWORD(wp);
        HWND hc = (HWND)lp;
        if (id == 105) {
            cmd_disabled++;
            say("pe-ctrls: disabled clicked FAIL\n");
            return 0;
        }
        if (id == 102) {
            if (code == 0) {
                LRESULT st = SendMessageW(g_chk, BM_GETCHECK, 0, 0);
                cmd_chk++;
                if (hc != g_chk) cmd_bad_lp++;
                if (code != 0) cmd_bad_code++;
                say("pe-ctrls: check id=102 code=");
                say_num((unsigned)code);
                say(" state=");
                say_num((unsigned)st);
                say(hc == g_chk ? " lp=ok\n" : " lp=FAIL\n");
            }
            return 0;
        }
        if (id == 103 || id == 104) {
            if (code == 0) {
                LRESULT a = SendMessageW(g_radio_a, BM_GETCHECK, 0, 0);
                LRESULT b = SendMessageW(g_radio_b, BM_GETCHECK, 0, 0);
                if (id == 103) cmd_ra++; else cmd_rb++;
                if (hc != (id == 103 ? g_radio_a : g_radio_b)) cmd_bad_lp++;
                say("pe-ctrls: radio id=");
                say_num((unsigned)id);
                say(" code=");
                say_num((unsigned)code);
                say(" a=");
                say_num((unsigned)a);
                say(" b=");
                say_num((unsigned)b);
                say(hc == (id == 103 ? g_radio_a : g_radio_b) ? " lp=ok\n" : " lp=FAIL\n");
            }
            return 0;
        }
        if (id == 101) {
            cmd_btn++;
            if (hc != g_btn) cmd_bad_lp++;
            if (code != 0) cmd_bad_code++;
            last_btn_code = code;
            say("pe-ctrls: cmd id=101 code=");
            say_num((unsigned)code);
            say(hc == g_btn ? " lp=ok\n" : " lp=FAIL\n");
            return 0;
        }
        if (id == 106) {
            if (code == 1) {
                LRESULT sel = SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
                wchar_t buf[64];
                buf[0] = 0;
                if (sel >= 0)
                    SendMessageW(g_combo, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)buf);
                cmd_combo++;
                combo_cbn++;
                last_combo_code = code;
                say("pe-ctrls: combo id=106 code=1 sel=");
                say_num((unsigned)sel);
                say(" text='");
                char a[64];
                int i = 0;
                while (buf[i] && i < 63) { a[i] = (char)buf[i]; i++; }
                a[i] = 0;
                say(a);
                say("'\n");
            }
            return 0;
        }
        if (id == 203 && code == 0x0300) {
            wchar_t buf[64];
            buf[0] = 0;
            SendMessageW(g_edit, WM_GETTEXT, 64, (LPARAM)buf);
            edit_changes++;
            say("pe-ctrls: edit change '");
            char a[64];
            int i = 0;
            while (buf[i] && i < 63) { a[i] = (char)buf[i]; i++; }
            a[i] = 0;
            say(a);
            say("'\n");
            return 0;
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == 0x1B) { /* Echap : fin de scenario */
            done = 1;
            return 0;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void pump_for(int ms)
{
    MSG msg;
    for (int i = 0; i < ms / 10; i++) {
        while (PeekMessageW(&msg, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(ctrls_tag);

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = WndProcW;
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"CtrlsClassW";
    if (!RegisterClassW(&wc)) {
        say("pe-ctrls: all FAIL\n");
        ExitProcess(1);
    }
    g_parent = CreateWindowExW(0, L"CtrlsClassW", L"Controles Win32",
                               WS_OVERLAPPEDWINDOW, 60, 40, 500, 320,
                               0, 0, 0, 0);
    if (!g_parent) {
        say("pe-ctrls: all FAIL\n");
        ExitProcess(1);
    }

    g_lbl_left = CreateWindowExW(0, L"STATIC", L"Nom :",
                                 WS_CHILD | WS_VISIBLE | SS_LEFT,
                                 16, 12, 120, 20, g_parent,
                                 (HMENU)(UINT_PTR)201, 0, 0);
    g_lbl_center = CreateWindowExW(0, L"STATIC", L"Centre",
                                   WS_CHILD | WS_VISIBLE | SS_CENTER,
                                   200, 12, 160, 20, g_parent,
                                   (HMENU)(UINT_PTR)202, 0, 0);
    g_edit = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                             16, 36, 220, 24, g_parent,
                             (HMENU)(UINT_PTR)203, 0, 0);
    g_btn = CreateWindowExW(0, L"BUTTON", L"Valider",
                            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                            16, 72, 110, 28, g_parent,
                            (HMENU)(UINT_PTR)101, 0, 0);
    g_chk = CreateWindowExW(0, L"BUTTON", L"Coche",
                            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                            140, 72, 130, 28, g_parent,
                            (HMENU)(UINT_PTR)102, 0, 0);
    g_radio_a = CreateWindowExW(0, L"BUTTON", L"Radio A",
                                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                280, 72, 90, 28, g_parent,
                                (HMENU)(UINT_PTR)103, 0, 0);
    g_radio_b = CreateWindowExW(0, L"BUTTON", L"Radio B",
                                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                380, 72, 100, 28, g_parent,
                                (HMENU)(UINT_PTR)104, 0, 0);
    g_disabled = CreateWindowExW(0, L"BUTTON", L"Grise",
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                 16, 110, 120, 28, g_parent,
                                 (HMENU)(UINT_PTR)105, 0, 0);
    g_combo = CreateWindowExW(0, L"COMBOBOX", L"",
                              WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                              150, 110, 180, 24, g_parent,
                              (HMENU)(UINT_PTR)106, 0, 0);

    int ok = g_parent && g_lbl_left && g_lbl_center && g_edit && g_btn &&
             g_chk && g_radio_a && g_radio_b && g_disabled && g_combo;
    if (!ok) {
        say("pe-ctrls: controls FAIL\n");
        say("pe-ctrls: all FAIL\n");
        ExitProcess(1);
    }
    ShowWindow(g_parent, SW_SHOW);
    UpdateWindow(g_parent);
    pump_for(150);

    /* --- WM_SETTEXT / WM_GETTEXT sur le champ EDIT réel ---------------- */
    LRESULT sr = SendMessageW(g_edit, WM_SETTEXT, 0, (LPARAM)L"bonjour");
    wchar_t wbuf[64];
    wbuf[0] = 0;
    LRESULT gr = SendMessageW(g_edit, WM_GETTEXT, 64, (LPARAM)wbuf);
    int edit_setget = sr == 1 && gr == 7 && weq(wbuf, L"bonjour");
    say("pe-ctrls: edit text '");
    char ab[64];
    int ai = 0;
    while (wbuf[ai] && ai < 63) { ab[ai] = (char)wbuf[ai]; ai++; }
    ab[ai] = 0;
    say(ab);
    say("' ");
    say(edit_setget ? "ok\n" : "FAIL\n");

    /* --- BM_SETCHECK / BM_GETCHECK (case et boutons radio) ------------- */
    SendMessageW(g_chk, BM_SETCHECK, BST_CHECKED, 0);
    LRESULT chk0 = SendMessageW(g_chk, BM_GETCHECK, 0, 0);
    SendMessageW(g_radio_a, BM_SETCHECK, BST_CHECKED, 0);
    LRESULT ra0 = SendMessageW(g_radio_a, BM_GETCHECK, 0, 0);
    LRESULT rb0 = SendMessageW(g_radio_b, BM_GETCHECK, 0, 0);
    say("pe-ctrls: BM_SETCHECK/BM_GETCHECK chk=");
    say_num((unsigned)chk0);
    say(" ra=");
    say_num((unsigned)ra0);
    say(" rb=");
    say_num((unsigned)rb0);
    int check_ok = chk0 == 1 && ra0 == 1 && rb0 == 0;
    say(check_ok ? " ok\n" : " FAIL\n");

    /* --- CB_ADDSTRING / CB_SETCURSEL / CB_GETCURSEL -------------------- */
    int c0 = (int)SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"Alpha");
    int c1 = (int)SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"Beta");
    int c2 = (int)SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"Gamma");
    LRESULT ccnt = SendMessageW(g_combo, CB_GETCOUNT, 0, 0);
    LRESULT cset = SendMessageW(g_combo, CB_SETCURSEL, 0, 0);
    LRESULT csel = SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
    say("pe-ctrls: CB_ADDSTRING count=");
    say_num((unsigned)ccnt);
    say(" CB_SETCURSEL/GETCURSEL=");
    say_num((unsigned)csel);
    int combo_ok = c0 == 0 && c1 == 1 && c2 == 2 && ccnt == 3 &&
                   cset == 0 && csel == 0;
    say(combo_ok ? " ok\n" : " FAIL\n");

    /* --- BM_CLICK sur le bouton et sur le bouton grise ----------------- */
    LRESULT br = SendMessageW(g_btn, BM_CLICK, 0, 0);
    pump_for(120);
    EnableWindow(g_disabled, FALSE);
    LRESULT dr = SendMessageW(g_disabled, BM_CLICK, 0, 0);
    pump_for(120);
    int click_ok = br == 1 && cmd_btn >= 1 && last_btn_code == 0 &&
                   dr == 0 && !EnableWindow(g_disabled, TRUE);
    EnableWindow(g_disabled, FALSE);
    say("pe-ctrls: BM_CLICK btn=");
    say_num((unsigned)cmd_btn);
    say(" disabled_ret=");
    say_num((unsigned)(dr & 0xFFFF));
    say(click_ok ? " ok\n" : " FAIL\n");

    say("pe-ctrls: ready\n");

    /* Attente des interactions reelles (souris et clavier) du scenario. */
    for (int i = 0; i < 6000 && !done; i++)
        pump_for(10);
    pump_for(120);

    /* --- verification finale de l'etat lu par le programme ------------- */
    wbuf[0] = 0;
    SendMessageW(g_edit, WM_GETTEXT, 64, (LPARAM)wbuf);
    int edit_final = weq(wbuf, L"bonjour7") && edit_changes >= 1;
    report("final edit bonjour7", edit_final);

    LRESULT fchk = SendMessageW(g_chk, BM_GETCHECK, 0, 0);
    LRESULT fra = SendMessageW(g_radio_a, BM_GETCHECK, 0, 0);
    LRESULT frb = SendMessageW(g_radio_b, BM_GETCHECK, 0, 0);
    int check_final = fchk == 1 && fra == 0 && frb == 1 &&
                      cmd_chk >= 2 && cmd_ra >= 2 && cmd_rb >= 2;
    say("pe-ctrls: final checks chk=");
    say_num((unsigned)fchk);
    say(" ra=");
    say_num((unsigned)fra);
    say(" rb=");
    say_num((unsigned)frb);
    say(" cmds=");
    say_num((unsigned)cmd_chk);
    say("/");
    say_num((unsigned)cmd_ra);
    say("/");
    say_num((unsigned)cmd_rb);
    say(" ");
    say(check_final ? "ok\n" : "FAIL\n");

    LRESULT fsel = SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
    wchar_t cbuf[64];
    cbuf[0] = 0;
    if (fsel >= 0)
        SendMessageW(g_combo, CB_GETLBTEXT, (WPARAM)fsel, (LPARAM)cbuf);
    int combo_final = fsel == 1 && weq(cbuf, L"Beta") && cmd_combo >= 1 &&
                      last_combo_code == 1 && combo_cbn >= 1;
    report("final combo Beta CBN_SELCHANGE", combo_final);

    int btn_final = cmd_btn >= 3 && last_btn_code == 0 && cmd_bad_lp == 0 &&
                    cmd_bad_code == 0;
    say("pe-ctrls: final button cmds=");
    say_num((unsigned)cmd_btn);
    say(" badlp=");
    say_num((unsigned)cmd_bad_lp);
    say(" badcode=");
    say_num((unsigned)cmd_bad_code);
    say(" ");
    say(btn_final ? "ok\n" : "FAIL\n");

    int dis_final = cmd_disabled == 0;
    say("pe-ctrls: final disabled ");
    say(dis_final ? "ok\n" : "FAIL\n");

    int all = edit_setget && check_ok && combo_ok && click_ok &&
              edit_final && check_final && combo_final && btn_final &&
              dis_final && cmd_ra >= 1 && cmd_rb >= 1;
    say(all ? "pe-ctrls: all ok\n" : "pe-ctrls: all FAIL\n");
    ExitProcess(all ? 0 : 1);
}
