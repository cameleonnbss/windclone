/* Host test for the base locale engine (src/user/locale_core.h) and the
 * shipped UTF-8 catalogs under rootfs/usr/share/locale/.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "locale_core.h"

static int failures = 0;
static int checks = 0;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static long read_file(const char *path, char *buf, long cap)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return -1;
    long n = (long)fread(buf, 1, (size_t)cap, fp);
    fclose(fp);
    return n;
}

static void test_utf8(void)
{
    const char *valid[] = {
        "", "hello", "caf\xC3\xA9", "d\xC3\xA9j\xC3\xA0", "\xC5\x93uvre",
        "\xE2\x82\xAC", "\xE6\x97\xA5\xE6\x9C\xAC", "\xF0\x9F\x98\x80",
        "na\xC3\xAFve \xC3\xA0 l'\xC3\xA9" "cole"
    };
    for (int i = 0; i < (int)(sizeof valid / sizeof valid[0]); i++)
        check(loc_utf8_valid(valid[i], strlen(valid[i])), "valid UTF-8");

    /* invalid: overlong, surrogate, > U+10FFFF, stray continuation, truncation */
    const unsigned char bad1[] = { 0xC0, 0x80 };
    const unsigned char bad2[] = { 0xC1, 0xBF };
    const unsigned char bad3[] = { 0xE0, 0x80, 0x80 };
    const unsigned char bad4[] = { 0xED, 0xA0, 0x80 };
    const unsigned char bad5[] = { 0xF4, 0x90, 0x80, 0x80 };
    const unsigned char bad6[] = { 0x80 };
    const unsigned char bad7[] = { 0xC3 };
    const unsigned char bad8[] = { 0xE2, 0x82 };
    const unsigned char bad9[] = { 0xF0, 0x9F, 0x98 };
    const unsigned char bad10[] = { 0xF5, 0x80, 0x80, 0x80 };
    const unsigned char bad11[] = { 'a', 0xC3, 0x28 };
    const unsigned char *bad[] = { bad1, bad2, bad3, bad4, bad5, bad6,
                                   bad7, bad8, bad9, bad10, bad11 };
    const unsigned long badlen[] = { 2, 2, 3, 3, 4, 1, 1, 2, 3, 4, 3 };
    for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
        check(!loc_utf8_valid((const char *)bad[i], badlen[i]),
              "invalid UTF-8 rejected");
    check(loc_utf8_valid_cstr("caf\xC3\xA9"), "valid C string");
    check(!loc_utf8_valid_cstr("\xC0\xAF"), "invalid C string");
}

static void test_names_env_setlocale(void)
{
    char out[LOC_NAME_MAX];
    check(loc_canon("C", out, sizeof out) && strcmp(out, "C") == 0, "C");
    check(loc_canon("POSIX", out, sizeof out) && strcmp(out, "C") == 0,
          "POSIX -> C");
    check(loc_canon("C.UTF-8", out, sizeof out) && strcmp(out, "C") == 0,
          "C.UTF-8 -> C");
    check(loc_canon("en_US", out, sizeof out) &&
          strcmp(out, "en_US.UTF-8") == 0, "en_US canonical");
    check(loc_canon("en_US.utf8", out, sizeof out) &&
          strcmp(out, "en_US.UTF-8") == 0, "en_US.utf8 canonical");
    check(loc_canon("fr_FR", out, sizeof out) &&
          strcmp(out, "fr_FR.UTF-8") == 0, "fr_FR canonical");
    check(loc_canon("fr_FR.UTF-8", out, sizeof out) &&
          strcmp(out, "fr_FR.UTF-8") == 0, "fr_FR.UTF-8 canonical");
    check(!loc_canon("de_DE.UTF-8", out, sizeof out), "unsupported rejected");
    check(loc_id("fr_FR.UTF-8") == 2 && loc_id("C") == 0 &&
          loc_id("xx") == -1, "loc_id");
    check(loc_dir("fr_FR.UTF-8", out, sizeof out) == 0 &&
          strcmp(out, "fr_FR") == 0, "loc_dir fr");
    check(loc_dir("en_US.UTF-8", out, sizeof out) == 0 &&
          strcmp(out, "en_US") == 0, "loc_dir en");
    check(loc_dir("C", out, sizeof out) != 0, "loc_dir C none");

    loc_resolve("", "", "", out, sizeof out);
    check(strcmp(out, "C") == 0, "no env -> C");
    loc_resolve("fr_FR.UTF-8", "en_US.UTF-8", "C", out, sizeof out);
    check(strcmp(out, "fr_FR.UTF-8") == 0, "LC_ALL overrides");
    loc_resolve("", "fr_FR", "en_US", out, sizeof out);
    check(strcmp(out, "fr_FR.UTF-8") == 0, "LC_MESSAGES overrides LANG");
    loc_resolve("", "", "en_US.UTF-8", out, sizeof out);
    check(strcmp(out, "en_US.UTF-8") == 0, "LANG used");
    loc_resolve("xx_YY", "", "fr_FR", out, sizeof out);
    check(strcmp(out, "C") == 0, "unsupported LC_ALL falls back C");

    check(loc_setlocale(LC_ALL, "C") != NULL &&
          strcmp(loc_setlocale(LC_ALL, NULL), "C") == 0, "setlocale reset C");
    check(loc_setlocale(LC_ALL, "fr_FR.UTF-8") != NULL, "setlocale fr all");
    check(strcmp(loc_setlocale(LC_TIME, NULL), "fr_FR.UTF-8") == 0 &&
          strcmp(loc_setlocale(LC_MESSAGES, NULL), "fr_FR.UTF-8") == 0,
          "LC_ALL sets every category");
    check(loc_setlocale(LC_TIME, "en_US") != NULL &&
          strcmp(loc_setlocale(LC_TIME, NULL), "en_US.UTF-8") == 0,
          "LC_TIME switch");
    check(strcmp(loc_setlocale(LC_MESSAGES, NULL), "fr_FR.UTF-8") == 0,
          "other category unchanged");
    check(strcmp(loc_setlocale(LC_ALL, NULL), "") == 0,
          "LC_ALL query with mixed categories");
    check(loc_setlocale(LC_TIME, "de_DE") == NULL &&
          strcmp(loc_setlocale(LC_TIME, NULL), "en_US.UTF-8") == 0,
          "unsupported setlocale fails and keeps state");
    check(loc_setlocale(LC_ALL, NULL) != NULL, "LC_ALL mixed query non-null");
    (void)loc_setlocale(LC_ALL, "C");
}

static void test_real_catalogs(void)
{
    static char buf[16001];
    static struct loc_catalog cat;
    long n = read_file("rootfs/usr/share/locale/en_US/LC_MESSAGES/windclone.msg",
                       buf, 16000);
    check(n > 0, "en_US catalog file exists");
    if (n > 0) {
        buf[n] = '\0';
        int pr = loc_cat_parse(&cat, buf, (unsigned long)n);
        check(pr == 0, "en_US catalog parses");
        char why[128];
        check(loc_cat_validate(&cat, "en_US.UTF-8", why, sizeof why) == 0,
              "en_US catalog validates all required keys");
        if (loc_cat_validate(&cat, "en_US.UTF-8", why, sizeof why) != 0)
            printf("  en_US why: %s\n", why);
        char out[160];
        check(loc_format_date(&cat, 2026, 12, 26, out, sizeof out) == 0,
              "en_US date formats");
        check(strcmp(out, "The current date is: Saturday, December 26, 2026") == 0,
              "en_US date exact");
        char v[LOC_VAL_MAX];
        check(loc_cat_get(&cat, "day.abbr.6", v, sizeof v) == 0 &&
              strcmp(v, "Sat") == 0, "en_US Saturday abbr");
        check(loc_cat_get(&cat, "month.abbr.2", v, sizeof v) == 0 &&
              strcmp(v, "Feb") == 0, "en_US February abbr");
        check(loc_cat_get(&cat, "ls.entries", v, sizeof v) == 0 &&
              strcmp(v, "entries") == 0, "en_US ls entries");
        check(loc_cat_get(&cat, "ls.bytes", v, sizeof v) == 0 &&
              strcmp(v, "bytes") == 0, "en_US ls bytes");
        check(loc_cat_get(&cat, "err.noent", v, sizeof v) == 0 &&
              strcmp(v, "No such file or directory") == 0, "en_US err.noent");
        check(loc_cat_get(&cat, "err.nospace", v, sizeof v) == 0 &&
              strcmp(v, "No space left on device") == 0, "en_US err.nospace");
    }

    n = read_file("rootfs/usr/share/locale/fr_FR/LC_MESSAGES/windclone.msg",
                  buf, 16000);
    check(n > 0, "fr_FR catalog file exists");
    if (n > 0) {
        buf[n] = '\0';
        int pr = loc_cat_parse(&cat, buf, (unsigned long)n);
        check(pr == 0, "fr_FR catalog parses");
        char why[128];
        check(loc_cat_validate(&cat, "fr_FR.UTF-8", why, sizeof why) == 0,
              "fr_FR catalog validates all required keys");
        if (loc_cat_validate(&cat, "fr_FR.UTF-8", why, sizeof why) != 0)
            printf("  fr why: %s\n", why);
        char out[160];
        check(loc_format_date(&cat, 2026, 12, 26, out, sizeof out) == 0,
              "fr_FR date formats");
        check(strcmp(out, "La date du jour est : samedi 26 décembre 2026") == 0,
              "fr_FR date exact with UTF-8 accents");
        char v[LOC_VAL_MAX];
        check(loc_cat_get(&cat, "day.0", v, sizeof v) == 0 &&
              strcmp(v, "dimanche") == 0, "fr day.0");
        check(loc_cat_get(&cat, "day.abbr.6", v, sizeof v) == 0 &&
              strcmp(v, "sam.") == 0, "fr day.abbr.6");
        check(loc_cat_get(&cat, "month.2", v, sizeof v) == 0 &&
              strcmp(v, "février") == 0, "fr février UTF-8");
        check(loc_cat_get(&cat, "month.8", v, sizeof v) == 0 &&
              strcmp(v, "août") == 0, "fr août UTF-8");
        check(loc_cat_get(&cat, "month.abbr.12", v, sizeof v) == 0 &&
              strcmp(v, "déc.") == 0, "fr déc. UTF-8");
        check(loc_cat_get(&cat, "ls.entries", v, sizeof v) == 0 &&
              strcmp(v, "entrées") == 0, "fr ls entries UTF-8");
        check(loc_cat_get(&cat, "ls.bytes", v, sizeof v) == 0 &&
              strcmp(v, "octets") == 0, "fr ls bytes");
        check(loc_cat_get(&cat, "err.noent", v, sizeof v) == 0 &&
              strcmp(v, "Aucun fichier ou dossier de ce type") == 0,
              "fr err.noent");
        check(loc_cat_get(&cat, "err.perm", v, sizeof v) == 0 &&
              strcmp(v, "Permission refusée") == 0, "fr err.perm UTF-8");
        check(loc_cat_get(&cat, "err.isdir", v, sizeof v) == 0 &&
              strcmp(v, "C'est un dossier") == 0, "fr err.isdir");
        check(loc_cat_get(&cat, "err.exist", v, sizeof v) == 0 &&
              strcmp(v, "Le fichier existe déjà") == 0, "fr err.exist UTF-8");
        check(loc_cat_get(&cat, "err.nospace", v, sizeof v) == 0 &&
              strcmp(v, "Espace insuffisant sur le périphérique") == 0,
              "fr err.nospace UTF-8");
        check(loc_cat_get(&cat, "err.io", v, sizeof v) == 0 &&
              strcmp(v, "Erreur d'entrée/sortie") == 0, "fr err.io UTF-8");
    }

    /* the source files distributed for localedef are valid and identical */
    const char *srcs[2] = {
        "rootfs/usr/share/locale/src/en_US.UTF-8.src",
        "rootfs/usr/share/locale/src/fr_FR.UTF-8.src"
    };
    const char *msgs[2] = {
        "rootfs/usr/share/locale/en_US/LC_MESSAGES/windclone.msg",
        "rootfs/usr/share/locale/fr_FR/LC_MESSAGES/windclone.msg"
    };
    for (int i = 0; i < 2; i++) {
        char a[16001], b[16001];
        long na = read_file(srcs[i], a, 16000);
        long nb = read_file(msgs[i], b, 16000);
        check(na > 0 && na == nb && memcmp(a, b, (size_t)na) == 0,
              "locale source matches installed catalog");
        check(loc_cat_parse(&cat, a, (unsigned long)na) == 0 &&
              loc_cat_validate(&cat, i == 0 ? "en_US.UTF-8" : "fr_FR.UTF-8",
                               buf, 128) == 0,
              "locale source validates");
    }
}

static void test_parser_errors(void)
{
    static struct loc_catalog c;
    check(loc_cat_parse(&c, "key=value\n", 10) == 0 && c.count == 1 &&
          c.entries[0].value[0] == 'v', "simple parse");
    char out[LOC_VAL_MAX];
    check(loc_cat_get(&c, "key", out, sizeof out) == 0 &&
          strcmp(out, "value") == 0, "get key");
    check(loc_cat_get(&c, "missing", out, sizeof out) != 0, "missing key");

    check(loc_cat_parse(&c, "# comment\n\n   # other\nlocale=fr_FR.UTF-8\r\n",
                        strlen("# comment\n\n   # other\nlocale=fr_FR.UTF-8\r\n")) == 0 && c.count == 1, "comments/CRLF ignored");
    check(loc_cat_parse(&c, "noequals\n", 9) != 0 &&
          strstr(c.err, "missing '='") != NULL && c.err_line == 1,
          "missing = rejected");
    check(loc_cat_parse(&c, "locale=fr_FR\nbad key=x\n",
                        strlen("locale=fr_FR\nbad key=x\n")) != 0 &&
          strstr(c.err, "invalid key") != NULL && c.err_line == 2,
          "invalid key rejected with line");
    check(loc_cat_parse(&c, "locale=\n", 8) != 0 &&
          strstr(c.err, "empty value") != NULL, "empty value rejected");
    check(loc_cat_parse(&c, "a=1\na=2\n", 8) != 0 &&
          strstr(c.err, "duplicate key") != NULL && c.err_line == 2,
          "duplicate key rejected");
    char longv[400];
    strcpy(longv, "locale=");
    for (int i = 0; i < 200; i++)
        strcat(longv, "x");
    strcat(longv, "\n");
    check(loc_cat_parse(&c, longv, strlen(longv)) != 0, "value too long rejected");
    char line[500];
    line[0] = 'a';
    line[1] = '=';
    memset(line + 2, 'x', 300);
    line[302] = '\n';
    line[303] = '\0';
    check(loc_cat_parse(&c, line, 303) != 0 &&
          strstr(c.err, "line too long") != NULL, "line too long rejected");
    const char badutf[] = "x=\xC0\x80\n";
    check(loc_cat_parse(&c, badutf, sizeof badutf - 1) != 0 &&
          strstr(c.err, "invalid UTF-8") != NULL, "invalid UTF-8 catalog rejected");
    const char nul[] = "x=a\0b\n";
    check(loc_cat_parse(&c, nul, 7) != 0, "NUL byte rejected");
    char many[4096];
    many[0] = '\0';
    for (int i = 0; i < LOC_CAT_MAX + 3; i++) {
        char one[24];
        snprintf(one, sizeof one, "k%d=v\n", i);
        strcat(many, one);
    }
    check(loc_cat_parse(&c, many, strlen(many)) != 0 &&
          strstr(c.err, "too many entries") != NULL,
          "too many entries rejected");

    /* validation errors */
    check(loc_cat_parse(&c, "date.format=%A\n", 15) == 0, "tiny catalog parses");
    char why[128];
    check(loc_cat_validate(&c, "fr_FR.UTF-8", why, sizeof why) != 0 &&
          strstr(why, "locale") != NULL, "missing locale key rejected");
    check(loc_cat_parse(&c, "locale=en_US.UTF-8\n", 19) == 0, "header only");
    check(loc_cat_validate(&c, "fr_FR.UTF-8", why, sizeof why) != 0 &&
          strstr(why, "does not match") != NULL, "locale mismatch rejected");
    check(loc_cat_validate(&c, "en_US.UTF-8", why, sizeof why) != 0 &&
          strstr(why, "missing key") != NULL, "missing required keys rejected");
}

static void test_date_format_tokens(void)
{
    static struct loc_catalog c;
    const char *text =
        "locale=fr_FR.UTF-8\n"
        "day.4=jeudi\n"
        "day.abbr.4=jeu.\n"
        "month.2=février\n"
        "month.abbr.2=févr.\n"
        "date.format=%a %A %d/%m/%Y %% jour %e, %b %B\n";
    check(loc_cat_parse(&c, text, strlen(text)) == 0, "token catalog parses");
    char out[160];
    check(loc_format_date(&c, 2024, 2, 29, out, sizeof out) == 0,
          "2024-02-29 formats");
    check(strcmp(out, "jeu. jeudi 29/02/2024 % jour 29, févr. février") == 0,
          "all date tokens expanded");

    const char *bad = "date.format=%Q\n";
    check(loc_cat_parse(&c, bad, strlen(bad)) == 0 &&
          loc_format_date(&c, 2026, 12, 26, out, sizeof out) != 0,
          "unknown token fails");
    const char *incomplete = "date.format=%A\n";
    check(loc_cat_parse(&c, incomplete, strlen(incomplete)) == 0 &&
          loc_format_date(&c, 2026, 12, 26, out, sizeof out) != 0,
          "missing day name fails");
    const char *ok = "day.6=samedi\ndate.format=%A\n";
    check(loc_cat_parse(&c, ok, strlen(ok)) == 0 &&
          loc_format_date(&c, 2026, 12, 26, out, 5) != 0,
          "output overflow fails");
    check(loc_weekday(2026, 12, 26) == 6 && loc_weekday(2024, 2, 29) == 4 &&
          loc_weekday(2026, 13, 1) == -1, "weekday calculation");
}

/* UTF-8 helpers shared by grep/sed/awk (0.1.668): decoding, classes,
 * case mapping, French collation and LC_CTYPE resolution. */
static void test_utf8_tools_locale(void)
{
    int cp = 0, n;
    check(lu_decode("a", &cp) == 1 && cp == 'a', "decode ASCII");
    check(lu_decode("\xC3\xA9", &cp) == 2 && cp == 0xE9, "decode e acute");
    check(lu_decode("\xE2\x82\xAC", &cp) == 3 && cp == 0x20AC,
          "decode euro sign");
    check(lu_decode("\xF0\x9F\x98\x80", &cp) == 4 && cp == 0x1F600,
          "decode emoji");
    check(lu_decode("\xC3", &cp) == 1 && cp == 0xC3, "truncated byte kept");
    check(lu_decode("\x80", &cp) == 1 && cp == 0x80, "stray byte kept");
    char enc[4];
    n = lu_encode(0xE9, enc);
    check(n == 2 && (unsigned char)enc[0] == 0xC3 &&
          (unsigned char)enc[1] == 0xA9, "encode e acute");
    n = lu_encode('A', enc);
    check(n == 1 && enc[0] == 'A', "encode ASCII");

    check(lu_cp_alpha('a') && lu_cp_alpha('Z') && lu_cp_alpha(0xE9) &&
          lu_cp_alpha(0xC9) && lu_cp_alpha(0x153) && lu_cp_alpha(0x101),
          "alpha: ASCII, e acute, OE, Latin Ext-A");
    check(!lu_cp_alpha('1') && !lu_cp_alpha(' ') && !lu_cp_alpha(0xD7) &&
          !lu_cp_alpha(0x20AC), "alpha rejects digits, symbols");
    check(lu_cp_digit('7') && !lu_cp_digit(0xE9), "digit ASCII only");
    check(lu_cp_space(0xA0) && lu_cp_space(0x202F) && lu_cp_space(' '),
          "space includes NBSP and narrow NBSP");
    check(lu_cp_upper(0xC9) && lu_cp_lower(0xE9) && lu_cp_upper(0x152) &&
          lu_cp_lower(0x153) && lu_cp_upper(0x178), "case classes");
    check(lu_cp_to_lower(0xC9) == 0xE9 && lu_cp_to_upper(0xE9) == 0xC9 &&
          lu_cp_to_lower(0x152) == 0x153 && lu_cp_to_upper(0x153) == 0x152 &&
          lu_cp_to_lower(0x178) == 0xFF && lu_cp_to_upper(0xFF) == 0x178 &&
          lu_cp_to_upper('a') == 'A', "case mapping accented");

    check(lu_class_named("alpha", 5, 0xE9, 1), "[:alpha:] UTF-8");
    check(!lu_class_named("alpha", 5, 0xE9, 0), "[:alpha:] C is ASCII");
    check(lu_class_named("upper", 5, 0xC9, 1), "[:upper:] UTF-8");
    check(lu_class_named("punct", 5, 0xAB, 1), "[:punct:] includes guillemet");
    check(lu_class_named("space", 5, 0x202F, 1), "[:space:] narrow NBSP");
    check(lu_class_named("digit", 5, '9', 1) &&
          lu_class_named("xdigit", 6, 'f', 1), "digit/xdigit");
    check(lu_class_named("print", 5, 0xE9, 1) &&
          lu_class_named("graph", 5, 0xE9, 1), "print/graph UTF-8");

    /* French collation: accents secondary, case tertiary, byte order in C */
    check(lu_strcoll("cote", "c\xC3\xB4t\xC3\xA9", 1, 1) < 0,
          "fr: cote < cote accentue");
    check(lu_strcoll("c\xC3\xB4t\xC3\xA9", "cote2", 1, 1) < 0,
          "fr: cote accentue < cote2 (primary prefix)");
    check(lu_strcoll("caf\xC3\xA9", "cote", 1, 1) < 0,
          "fr: cafe < cote");
    check(lu_strcoll("\xC3\x89" "cole", "fable", 1, 1) < 0,
          "fr: Ecole < fable (accents ignored)");
    check(lu_strcoll("ecole", "\xC3\x89" "cole", 1, 1) < 0,
          "fr: ecole < Ecole (accent secondary)");
    check(lu_strcoll("\xC3\x89" "cole", "fable", 1, 0) > 0,
          "en_US/C: Ecole > fable (byte order)");
    check(lu_strcoll("\xC5\x93uvre", "ovni", 1, 1) < 0,
          "fr: oeuvre before ovni (oe expanded, then u < v)");
    check(lu_strcoll("\xC5\x93uvre", "ouverture", 1, 1) < 0,
          "fr: oeuvre before ouverture");
    check(lu_strcoll("cote", "cote", 1, 1) == 0, "fr: identical strings");

    char out[LOC_NAME_MAX];
    loc_resolve_ctype("fr_FR.UTF-8", "en_US.UTF-8", "C", out, sizeof out);
    check(strcmp(out, "fr_FR.UTF-8") == 0, "LC_ALL wins over LC_CTYPE");
    loc_resolve_ctype("", "fr_FR.UTF-8", "C", out, sizeof out);
    check(strcmp(out, "fr_FR.UTF-8") == 0, "LC_CTYPE wins over LANG");
    loc_resolve_ctype("", "", "en_US", out, sizeof out);
    check(strcmp(out, "en_US.UTF-8") == 0, "LANG used for ctype");
    loc_resolve_ctype("", "", "", out, sizeof out);
    check(strcmp(out, "C") == 0, "no ctype env -> C");
    loc_resolve_ctype("", "xx_YY", "fr_FR.UTF-8", out, sizeof out);
    check(strcmp(out, "C") == 0, "unsupported LC_CTYPE -> C");
    loc_resolve_ctype("C.UTF-8", "", "", out, sizeof out);
    check(strcmp(out, "C") == 0 && !loc_utf8_mode(out),
          "C.UTF-8 canonicalizes to C byte mode");
    check(loc_utf8_mode("fr_FR.UTF-8") && loc_utf8_mode("en_US.UTF-8") &&
          !loc_utf8_mode("C"), "loc_utf8_mode");
    check(loc_french_collate("fr_FR.UTF-8") &&
          !loc_french_collate("en_US.UTF-8") &&
          !loc_french_collate("C"), "loc_french_collate");
}

int main(void)
{
    test_utf8();
    test_names_env_setlocale();
    test_real_catalogs();
    test_parser_errors();
    test_date_format_tokens();
    test_utf8_tools_locale();
    printf("locale_host_test: %d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
