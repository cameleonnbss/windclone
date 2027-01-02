/* WindClone — exemple registre Win32 partage avec le bureau (lot 0.1.956).
 *
 * Console PE32+ qui exerce RegOpenKeyExA/W, RegCreateKeyExA/W, RegSetValueExA/W,
 * RegQueryValueExA/W, RegEnumValueA/W, RegDeleteKeyA et RegCloseKey avec les
 * types REG_SZ, REG_EXPAND_SZ, REG_DWORD et REG_BINARY. Les cles vivent dans
 * HKCU\Software\WindClone : Regedit les affiche et les modifie dans le meme
 * /settings.ini.
 *   seed   : ecrit les valeurs, verifie relecture, types, enumeration, erreurs
 *            (ERROR_FILE_NOT_FOUND, ERROR_MORE_DATA) et suppression de cle ;
 *   verify : apres une modification dans Regedit, relit la valeur editee et
 *            controle que les autres cles et valeurs sont intactes.
 * Chaque verification ecrit une ligne `pe-reg: ...` sur la console.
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

const char *reg_tag = "pe-reg: start\n";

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

static void report(const char *what, int ok)
{
    say("pe-reg: ");
    say(what);
    say(ok ? " ok\n" : " FAIL\n");
}

static int test_seed(void)
{
    int ok = 1;
    HKEY hk = 0, desk = 0, autre = 0, sub = 0, wkey = 0;
    DWORD disp = 0;

    /* Cles de l'application Windows, partagees avec Regedit (/settings.ini). */
    LONG r = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\RegLot",
                             0, 0, 0, KEY_ALL_ACCESS, 0, &hk, &disp);
    int create_ok = (r == 0 && hk != 0 && disp == 1);
    report("create HKCU\\Software\\WindClone\\RegLot", create_ok);
    if (!create_ok) return 0;

    const char *app_text = "bonjour-registre";
    const char *app_exp = "%windir%\\RegLot";
    DWORD app_dword = 0x12345678u;
    unsigned char app_bin[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
    ok = ok && RegSetValueExA(hk, "AppText", 0, REG_SZ,
                              (const BYTE *)app_text,
                              (DWORD)(slen(app_text) + 1)) == 0;
    ok = ok && RegSetValueExA(hk, "AppExpand", 0, REG_EXPAND_SZ,
                              (const BYTE *)app_exp,
                              (DWORD)(slen(app_exp) + 1)) == 0;
    ok = ok && RegSetValueExA(hk, "AppDword", 0, REG_DWORD,
                              (const BYTE *)&app_dword, sizeof app_dword) == 0;
    ok = ok && RegSetValueExA(hk, "AppBin", 0, REG_BINARY,
                              (const BYTE *)app_bin, sizeof app_bin) == 0;
    WCHAR app_wide[] = L"large-registre";
    ok = ok && RegSetValueExW(hk, L"AppWide", 0, REG_SZ,
                              (const BYTE *)app_wide,
                              (DWORD)(sizeof app_wide)) == 0;
    report("set REG_SZ REG_EXPAND_SZ REG_DWORD REG_BINARY", ok);

    /* Autre cle et cle de bureau : elles ne doivent pas etre ecrasees. */
    int other_ok = 1;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\Autre",
                        0, 0, 0, KEY_ALL_ACCESS, 0, &autre, &disp) != 0 ||
        disp != 1) {
        other_ok = 0;
    } else {
        const char *keep = "ne-pas-effacer";
        if (RegSetValueExA(autre, "Keep", 0, REG_SZ,
                           (const BYTE *)keep, (DWORD)(slen(keep) + 1)) != 0)
            other_ok = 0;
        RegCloseKey(autre);
    }
    if (RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\Desk",
                        0, 0, 0, KEY_ALL_ACCESS, 0, &desk, &disp) != 0 ||
        disp != 1) {
        other_ok = 0;
    } else {
        const char *init = "initial";
        if (RegSetValueExA(desk, "Texte", 0, REG_SZ,
                           (const BYTE *)init, (DWORD)(slen(init) + 1)) != 0)
            other_ok = 0;
        RegCloseKey(desk);
    }
    report("cles voisines Autre et Desk", other_ok);
    ok = ok && other_ok;

    /* Relecture des quatre types par les API A. */
    char buf[128];
    DWORD sz = sizeof buf, ty = 0;
    ZeroMemory(buf, sizeof buf);
    int read_ok = 1;
    if (RegQueryValueExA(hk, "AppText", 0, &ty, (BYTE *)buf, &sz) != 0 ||
        ty != REG_SZ || !streq(buf, app_text))
        read_ok = 0;
    sz = sizeof buf; ty = 0; ZeroMemory(buf, sizeof buf);
    if (RegQueryValueExA(hk, "AppExpand", 0, &ty, (BYTE *)buf, &sz) != 0 ||
        ty != REG_EXPAND_SZ || !streq(buf, app_exp))
        read_ok = 0;
    DWORD num = 0;
    sz = sizeof num; ty = 0;
    if (RegQueryValueExA(hk, "AppDword", 0, &ty, (BYTE *)&num, &sz) != 0 ||
        ty != REG_DWORD || num != app_dword)
        read_ok = 0;
    unsigned char bin[8];
    sz = sizeof bin; ty = 0;
    if (RegQueryValueExA(hk, "AppBin", 0, &ty, (BYTE *)bin, &sz) != 0 ||
        ty != REG_BINARY || sz != 4 || memcmp(bin, app_bin, 4) != 0)
        read_ok = 0;
    report("query A : types et valeurs", read_ok);
    ok = ok && read_ok;

    /* API W : chemin large, valeur REG_SZ large, enumeration large. */
    WCHAR wbuf[64];
    WCHAR wname[64];
    DWORD wcch = 64, wsz = sizeof wbuf, wty = 0;
    ZeroMemory(wbuf, sizeof wbuf);
    int wide_ok = 1;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WindClone\\RegLot",
                      0, KEY_READ, &wkey) != 0 || wkey == 0)
        wide_ok = 0;
    if (wide_ok &&
        (RegQueryValueExW(wkey, L"AppWide", 0, &wty, (BYTE *)wbuf, &wsz) != 0 ||
         wty != REG_SZ || wbuf[0] != 'l' || wbuf[5] != '-'))
        wide_ok = 0;
    ZeroMemory(wbuf, sizeof wbuf);
    wsz = sizeof wbuf; wty = 0;
    if (wide_ok &&
        (RegQueryValueExW(wkey, L"AppText", 0, &wty, (BYTE *)wbuf, &wsz) != 0 ||
         wty != REG_SZ || wbuf[0] != 'b' || wbuf[5] != 'u'))
        wide_ok = 0;
    ZeroMemory(wname, sizeof wname);
    wcch = 64; wty = 0;
    char vend[64];
    DWORD vsz = sizeof vend;
    if (wide_ok &&
        (RegEnumValueW(wkey, 0, wname, &wcch, 0, &wty,
                       (BYTE *)vend, &vsz) != 0 ||
         wname[0] != 'A' || wty != REG_SZ))
        wide_ok = 0;
    report("API W : chemin, valeur et enumeration", wide_ok);
    ok = ok && wide_ok;

    /* Enumeration des valeurs (ordre d'insertion) et types. */
    int enum_ok = 1;
    static const char *const names[5] = { "AppText", "AppExpand", "AppDword",
                                          "AppBin", "AppWide" };
    static const DWORD types[5] = { REG_SZ, REG_EXPAND_SZ, REG_DWORD,
                                    REG_BINARY, REG_SZ };
    for (DWORD i = 0; i < 5; i++) {
        char ename[64];
        DWORD cch = sizeof ename, esz = sizeof buf, ety = 0;
        ZeroMemory(ename, sizeof ename);
        LONG er = RegEnumValueA(hk, i, ename, &cch, 0, &ety,
                                (BYTE *)buf, &esz);
        if (er != 0 || !streq(ename, names[i]) || ety != types[i])
            enum_ok = 0;
    }
    char ename[64];
    DWORD cch = sizeof ename;
    if (RegEnumValueA(hk, 5, ename, &cch, 0, 0, 0, 0) != 259)
        enum_ok = 0;
    report("RegEnumValue : 5 valeurs puis fin", enum_ok);
    ok = ok && enum_ok;

    /* Codes d'erreur : valeur absente et petit tampon. */
    int err_ok = 1;
    sz = sizeof buf;
    if (RegQueryValueExA(hk, "Absente", 0, 0, (BYTE *)buf, &sz) != 2)
        err_ok = 0;
    sz = 4;
    if (RegQueryValueExA(hk, "AppText", 0, 0, (BYTE *)buf, &sz) != 234 ||
        sz < 16)
        err_ok = 0;
    report("ERROR_FILE_NOT_FOUND et ERROR_MORE_DATA", err_ok);
    ok = ok && err_ok;

    /* Creation puis suppression reelle d'une sous-cle. */
    int del_ok = 1;
    if (RegCreateKeyExA(hk, "TempSuppr", 0, 0, 0, KEY_ALL_ACCESS, 0,
                        &sub, &disp) != 0 || disp != 1)
        del_ok = 0;
    if (sub) RegCloseKey(sub);
    if (RegDeleteKeyA(hk, "TempSuppr") != 0)
        del_ok = 0;
    HKEY gone = 0;
    if (RegOpenKeyExA(hk, "TempSuppr", 0, KEY_READ, &gone) != 2)
        del_ok = 0;
    report("RegDeleteKey et cle supprimee absente", del_ok);
    ok = ok && del_ok;

    RegCloseKey(wkey);
    RegCloseKey(hk);
    say(ok ? "pe-reg: seed ok\n" : "pe-reg: seed FAIL\n");
    return ok;
}

static int test_verify(void)
{
    int ok = 1;
    HKEY hk = 0, desk = 0, autre = 0;
    char buf[128];
    DWORD sz = sizeof buf, ty = 0;

    /* Valeur editee dans Regedit : relue par l'application Windows. */
    int edit_ok = 1;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\Desk",
                      0, KEY_READ, &desk) != 0 || desk == 0)
        edit_ok = 0;
    if (edit_ok) {
        ZeroMemory(buf, sizeof buf);
        sz = sizeof buf; ty = 0;
        if (RegQueryValueExA(desk, "Texte", 0, &ty, (BYTE *)buf, &sz) != 0 ||
            ty != REG_SZ || !streq(buf, "depuisregedit"))
            edit_ok = 0;
        RegCloseKey(desk);
    }
    report("valeur editee dans Regedit relue (desk Texte)", edit_ok);
    ok = ok && edit_ok;

    /* Les cles et valeurs ecrites avant l'edition sont intactes. */
    int keep_ok = 1;
    char exp_val[] = "%windir%\\RegLot";
    DWORD dword = 0;
    unsigned char bin[8];
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\RegLot",
                      0, KEY_READ, &hk) != 0 || hk == 0)
        keep_ok = 0;
    if (keep_ok) {
        ZeroMemory(buf, sizeof buf);
        sz = sizeof buf; ty = 0;
        if (RegQueryValueExA(hk, "AppText", 0, &ty, (BYTE *)buf, &sz) != 0 ||
            ty != REG_SZ || !streq(buf, "bonjour-registre"))
            keep_ok = 0;
        ZeroMemory(buf, sizeof buf);
        sz = sizeof buf; ty = 0;
        if (RegQueryValueExA(hk, "AppExpand", 0, &ty, (BYTE *)buf, &sz) != 0 ||
            ty != REG_EXPAND_SZ || !streq(buf, exp_val))
            keep_ok = 0;
        sz = sizeof dword; ty = 0;
        if (RegQueryValueExA(hk, "AppDword", 0, &ty, (BYTE *)&dword, &sz) != 0 ||
            ty != REG_DWORD || dword != 0x12345678u)
            keep_ok = 0;
        sz = sizeof bin; ty = 0;
        if (RegQueryValueExA(hk, "AppBin", 0, &ty, (BYTE *)bin, &sz) != 0 ||
            ty != REG_BINARY || sz != 4)
            keep_ok = 0;
        RegCloseKey(hk);
    }
    if (keep_ok &&
        (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\WindClone\\Autre",
                       0, KEY_READ, &autre) != 0 || autre == 0))
        keep_ok = 0;
    if (keep_ok) {
        ZeroMemory(buf, sizeof buf);
        sz = sizeof buf; ty = 0;
        if (RegQueryValueExA(autre, "Keep", 0, &ty, (BYTE *)buf, &sz) != 0 ||
            ty != REG_SZ || !streq(buf, "ne-pas-effacer"))
            keep_ok = 0;
        RegCloseKey(autre);
    }
    report("cles et valeurs voisines intactes", keep_ok);
    ok = ok && keep_ok;

    say(ok ? "pe-reg: verify ok\n" : "pe-reg: verify FAIL\n");
    return ok;
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    say(reg_tag);
    const char *arg = cmd_arg(GetCommandLineA());
    int ok;
    if (has_word(arg, "verify"))
        ok = test_verify();
    else
        ok = test_seed();
    say(ok ? "pe-reg: all ok\n" : "pe-reg: all FAIL\n");
    ExitProcess(ok ? 0 : 1);
}
