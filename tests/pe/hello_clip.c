/* WindClone — exemple presse-papiers Win32 (lot 0.1.952).
 *
 * Console PE32+ qui exerce OpenClipboard, EmptyClipboard, SetClipboardData,
 * GetClipboardData, IsClipboardFormatAvailable et EnumClipboardFormats avec
 * CF_TEXT, CF_UNICODETEXT et CF_DIB. Modes :
 *   dib     : CF_DIB 2x2 32 bits + CF_TEXT dans le meme presse-papiers, lecture
 *             des deux formats, enumeration 1, 8, 13 et relecture sans perte ;
 *   settext : CF_TEXT + CF_UNICODETEXT, conversion reciproque, enumeration ;
 *   read    : relit le texte copie par une appli du bureau (Bloc-notes).
 * Chaque verification ecrit une ligne `pe-clip: ...` sur la console, lue par
 * tools/qemu/test-pe-clip.py sur le journal serie.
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

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++) {
        if (p[i] != q[i])
            return (int)p[i] - (int)q[i];
    }
    return 0;
}

const char *clip_tag = "pe-clip: start\n";

static HANDLE hout;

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

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static const char *cmd_arg(const char *cmd)
{
    if (!cmd)
        return "";
    while (*cmd && *cmd != ' ')
        cmd++;
    while (*cmd == ' ')
        cmd++;
    return cmd;
}

static int has_word(const char *s, const char *w)
{
    size_t n = slen(w);
    while (*s) {
        while (*s == ' ')
            s++;
        size_t k = 0;
        while (s[k] && s[k] != ' ')
            k++;
        if (k == n && memcmp(s, w, n) == 0)
            return 1;
        while (*s && *s != ' ')
            s++;
    }
    return 0;
}

static HGLOBAL make_global(const void *src, unsigned n)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (SIZE_T)n);
    if (!h)
        return 0;
    void *p = GlobalLock(h);
    if (!p)
        return 0;
    memcpy(p, src, n);
    GlobalUnlock(h);
    return h;
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static unsigned get32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

/* --- mode dib : CF_DIB + CF_TEXT sans perdre l'un ni l'autre ------------ */
static int test_dib(void)
{
    static const char txt[] = "image et texte";
    unsigned char dib[56];
    memset(dib, 0, sizeof dib);
    put32(dib + 0, 40);            /* biSize */
    put32(dib + 4, 2);             /* biWidth */
    put32(dib + 8, 2);             /* biHeight */
    put16(dib + 12, 1);            /* biPlanes */
    put16(dib + 14, 32);           /* biBitCount */
    put32(dib + 16, 0);            /* BI_RGB */
    put32(dib + 20, 16);           /* biSizeImage */
    /* 2x2 pixels BGRA : rouge, vert, bleu, blanc. */
    dib[40] = 0x00; dib[41] = 0x00; dib[42] = 0xFF; dib[43] = 0x00;
    dib[44] = 0x00; dib[45] = 0xFF; dib[46] = 0x00; dib[47] = 0x00;
    dib[48] = 0xFF; dib[49] = 0x00; dib[50] = 0x00; dib[51] = 0x00;
    dib[52] = 0xFF; dib[53] = 0xFF; dib[54] = 0xFF; dib[55] = 0x00;

    int set_dib = 0, set_txt = 0, avail = 0, header_ok = 0, pixels_ok = 0;
    int text_ok = 0, keep_ok = 0, formats_ok = 0;

    HGLOBAL hd = make_global(dib, (unsigned)sizeof dib);
    HGLOBAL ht = make_global(txt, (unsigned)sizeof txt);
    if (hd && ht && OpenClipboard(0)) {
        EmptyClipboard();
        set_dib = SetClipboardData(CF_DIB, hd) != 0;
        set_txt = SetClipboardData(CF_TEXT, ht) != 0;
        avail = IsClipboardFormatAvailable(CF_DIB) &&
                IsClipboardFormatAvailable(CF_TEXT) &&
                IsClipboardFormatAvailable(CF_UNICODETEXT);
        UINT f1 = EnumClipboardFormats(0);
        UINT f2 = EnumClipboardFormats(f1);
        UINT f3 = EnumClipboardFormats(f2);
        UINT f4 = EnumClipboardFormats(f3);
        formats_ok = (f1 == CF_TEXT && f2 == CF_DIB &&
                      f3 == CF_UNICODETEXT && f4 == 0);

        HGLOBAL gd = GetClipboardData(CF_DIB);
        unsigned char *dp = gd ? (unsigned char *)GlobalLock(gd) : 0;
        if (dp) {
            header_ok = get32(dp) == 40 && get32(dp + 4) == 2 &&
                        get32(dp + 8) == 2 &&
                        (dp[14] == 32) && get32(dp + 20) == 16;
            pixels_ok = memcmp(dp + 40, dib + 40, 16) == 0;
            GlobalUnlock(gd);
        }
        HGLOBAL gt = GetClipboardData(CF_TEXT);
        char *tp = gt ? (char *)GlobalLock(gt) : 0;
        if (tp) {
            text_ok = streq(tp, txt);
            GlobalUnlock(gt);
        }
        /* Relire le DIB puis le texte : aucun format n'est consomme. */
        HGLOBAL gd2 = GetClipboardData(CF_DIB);
        unsigned char *dp2 = gd2 ? (unsigned char *)GlobalLock(gd2) : 0;
        int dib_again = dp2 && memcmp(dp2 + 40, dib + 40, 16) == 0;
        if (dp2) GlobalUnlock(gd2);
        HGLOBAL gt2 = GetClipboardData(CF_TEXT);
        char *tp2 = gt2 ? (char *)GlobalLock(gt2) : 0;
        keep_ok = dib_again && tp2 && streq(tp2, txt);
        if (tp2) GlobalUnlock(gt2);
        CloseClipboard();
    }

    say("pe-clip: dib 2x2 header=");
    say(header_ok ? "ok" : "FAIL");
    say(" pixels=");
    say(pixels_ok ? "ok" : "FAIL");
    say(" text=");
    say(text_ok ? "ok" : "FAIL");
    say(" formats=3 ");
    say(formats_ok ? "enum=ok" : "enum=FAIL");
    say(" keep=");
    say(keep_ok ? "ok" : "FAIL");
    say("\n");
    int ok = set_dib && set_txt && avail && header_ok && pixels_ok &&
             text_ok && formats_ok && keep_ok;
    say("pe-clip: dib ");
    say(ok ? "ok\n" : "FAIL\n");
    return ok;
}

/* --- mode settext : CF_TEXT + CF_UNICODETEXT, conversion reciproque ----- */
static int test_settext(void)
{
    static const char txt[] = "bonjour du PE";
    static const WCHAR wtxt[] = L"bonjour du PE";
    int ansi_ok = 0, wide_ok = 0, conv_ok = 0, formats_ok = 0;

    HGLOBAL ha = make_global(txt, (unsigned)sizeof txt);
    HGLOBAL hw = make_global(wtxt, (unsigned)sizeof wtxt);
    if (ha && hw && OpenClipboard(0)) {
        EmptyClipboard();
        SetClipboardData(CF_TEXT, ha);
        SetClipboardData(CF_UNICODETEXT, hw);
        UINT f1 = EnumClipboardFormats(0);
        UINT f13 = EnumClipboardFormats(f1);
        UINT f0 = EnumClipboardFormats(f13);
        formats_ok = (f1 == CF_TEXT && f13 == CF_UNICODETEXT && f0 == 0) &&
                     !IsClipboardFormatAvailable(CF_DIB);

        HGLOBAL ga = GetClipboardData(CF_TEXT);
        char *ap = ga ? (char *)GlobalLock(ga) : 0;
        if (ap) {
            ansi_ok = streq(ap, txt);
            GlobalUnlock(ga);
        }
        HGLOBAL gw = GetClipboardData(CF_UNICODETEXT);
        WCHAR *wp = gw ? (WCHAR *)GlobalLock(gw) : 0;
        if (wp) {
            wide_ok = memcmp(wp, wtxt, sizeof wtxt) == 0;
            GlobalUnlock(gw);
        }
        /* Le texte ANSI relu depuis le format Unicode est identique. */
        HGLOBAL gc = GetClipboardData(CF_TEXT);
        char *cp = gc ? (char *)GlobalLock(gc) : 0;
        if (cp) {
            conv_ok = streq(cp, txt);
            GlobalUnlock(gc);
        }
        CloseClipboard();
    }
    say("pe-clip: settext ansi=");
    say(ansi_ok ? "ok" : "FAIL");
    say(" wide=");
    say(wide_ok ? "ok" : "FAIL");
    say(" conv=");
    say(conv_ok ? "ok" : "FAIL");
    say(" formats=2 ");
    say(formats_ok ? "enum=ok" : "enum=FAIL");
    say("\n");
    int ok = ansi_ok && wide_ok && conv_ok && formats_ok;
    say("pe-clip: settext ");
    say(ok ? "ok\n" : "FAIL\n");
    return ok;
}

/* --- mode read : relit le texte copie par une appli du bureau ------------ */
static int test_read(void)
{
    char text[256];
    int n = 0, wide_ok = 0, ok = 0;
    text[0] = '\0';
    if (IsClipboardFormatAvailable(CF_TEXT) && OpenClipboard(0)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        char *p = g ? (char *)GlobalLock(g) : 0;
        if (p) {
            while (p[n] && n + 1 < (int)sizeof text) {
                text[n] = p[n];
                n++;
            }
            text[n] = '\0';
            GlobalUnlock(g);
        }
        HGLOBAL gw = GetClipboardData(CF_UNICODETEXT);
        WCHAR *wp = gw ? (WCHAR *)GlobalLock(gw) : 0;
        if (wp) {
            int k = 0;
            wide_ok = 1;
            while (text[k] && wp[k] == (WCHAR)(unsigned char)text[k])
                k++;
            if (text[k] != '\0')
                wide_ok = 0;
            GlobalUnlock(gw);
        }
        CloseClipboard();
        ok = n > 0 && wide_ok;
    }
    say("pe-clip: read '");
    say(text);
    say("' wide=");
    say(wide_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-clip: read ");
    say(ok ? "ok\n" : "FAIL\n");
    return ok;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(clip_tag);
    const char *arg = cmd_arg(GetCommandLineA());
    int ok;
    if (has_word(arg, "dib"))
        ok = test_dib();
    else if (has_word(arg, "settext"))
        ok = test_settext();
    else if (has_word(arg, "read"))
        ok = test_read();
    else
        ok = test_settext();
    say("pe-clip: ");
    say(ok ? "ok\n" : "FAIL\n");
    ExitProcess(ok ? 0 : 1);
}
