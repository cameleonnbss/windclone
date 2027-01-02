/* Lot jeux et compatibilite .exe 0.1.914 : mode clip (presse-papiers Win32).
 * SPDX-License-Identifier: MIT */

static void test_clip(void)
{
    static const char txt[] = "bonjour presse-papiers";
    static const WCHAR wtxt[] = L"large texte";
    int n = (int)sizeof(txt) - 1;
    int set_ok = 0, get_ok = 0, wide_set = 0, wide_ok = 0;

    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (SIZE_T)(n + 1));
    if (h) {
        char *p = (char *)GlobalLock(h);
        if (p) {
            for (int i = 0; i <= n; i++)
                p[i] = txt[i];
            GlobalUnlock(h);
            if (OpenClipboard(0)) {
                EmptyClipboard();
                set_ok = SetClipboardData(CF_TEXT, h) != 0;
                CloseClipboard();
            }
        }
    }
    if (set_ok && IsClipboardFormatAvailable(CF_TEXT) && OpenClipboard(0)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        const char *q = g ? (const char *)GlobalLock(g) : 0;
        get_ok = q && streq(q, txt);
        if (q) GlobalUnlock(g);
        CloseClipboard();
    }

    int wn = 0;
    while (wtxt[wn] && wn < 30)
        wn++;
    HGLOBAL hw = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT,
                             (SIZE_T)(wn + 1) * sizeof(WCHAR));
    if (hw) {
        WCHAR *wp = (WCHAR *)GlobalLock(hw);
        if (wp) {
            for (int i = 0; i <= wn; i++)
                wp[i] = wtxt[i];
            GlobalUnlock(hw);
            if (OpenClipboard(0)) {
                EmptyClipboard();
                wide_set = SetClipboardData(CF_UNICODETEXT, hw) != 0;
                CloseClipboard();
            }
        }
    }
    if (wide_set && IsClipboardFormatAvailable(CF_TEXT) && OpenClipboard(0)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        const char *q = g ? (const char *)GlobalLock(g) : 0;
        wide_ok = q && streq(q, "large texte");
        if (q) GlobalUnlock(g);
        CloseClipboard();
    }

    say("pe-compat: clip set=");
    say(set_ok ? "ok" : "FAIL");
    say(" get=");
    say(get_ok ? "ok" : "FAIL");
    say(" wide=");
    say(wide_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: clip ");
    say((set_ok && get_ok && wide_ok) ? "ok\n" : "FAIL\n");
}
