/* WindClone — /bin/locale: show locale environment and supported locales.
 *
 *   locale          print LANG, LC_ALL and the resolved LC_* categories
 *   locale -a       list supported locales
 *   locale -m       list available charmaps (UTF-8)
 *
 * Resolution uses LC_ALL > LC_MESSAGES > LANG with "C" fallback (see
 * src/user/locale_core.h).  Exit status: 0 success, 2 bad usage.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "locale_user.h"

static void loc_line(const char *label, const char *value, int quote)
{
    char buf[192];
    buf[0] = '\0';
    loc_append(buf, (int)sizeof buf, label);
    loc_append(buf, (int)sizeof buf, "=");
    if (quote)
        loc_append(buf, (int)sizeof buf, "\"");
    loc_append(buf, (int)sizeof buf, value);
    if (quote)
        loc_append(buf, (int)sizeof buf, "\"");
    loc_append(buf, (int)sizeof buf, "\n");
    ut_write_all(STDOUT_FILENO, buf, (int)wc_strlen(buf));
}

void _start(int argc, char **argv)
{
    int mode = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-a")) {
            mode = 'a';
        } else if (wc_streq(a, "-m")) {
            mode = 'm';
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            wc_puts("usage: locale [-a] [-m]\n"
                    "  no option  show LANG/LC_ALL and resolved categories\n"
                    "  -a         list supported locales\n"
                    "  -m         list charmaps\n");
            wc_exit(0);
        } else {
            ut_err("locale: invalid option '");
            ut_err(a);
            ut_err("'\n");
            wc_exit(2);
        }
    }

    if (mode == 'a') {
        for (int i = 0; i < LOC_SUPPORTED_COUNT; i++) {
            ut_write_all(STDOUT_FILENO, loc_supported_names[i],
                         (int)wc_strlen(loc_supported_names[i]));
            ut_write_all(STDOUT_FILENO, "\n", 1);
        }
        wc_exit(0);
    }
    if (mode == 'm') {
        wc_puts("UTF-8\n");
        wc_exit(0);
    }

    char all[80], msg[80], lang[80], eff[LOC_NAME_MAX];
    loc_env_get("LC_ALL", all, (int)sizeof all);
    loc_env_get("LC_MESSAGES", msg, (int)sizeof msg);
    loc_env_get("LANG", lang, (int)sizeof lang);
    loc_resolve(all, msg, lang, eff, (int)sizeof eff);
    (void)loc_setlocale(LC_ALL, eff);

    loc_line("LANG", lang, 0);
    loc_line("LC_ALL", all, 0);
    static const char *const cats[LOC_CAT_COUNT] = {
        "LC_CTYPF", "LC_NUMERIC", "LC_TIME",
        "LC_COLLATE", "LC_MONETARY", "LC_MESSAGES"
    };
    for (int i = 0; i < LOC_CAT_COUNT; i++) {
        const char *cur = loc_setlocale(i, 0);
        loc_line(cats[i], cur != 0 ? cur : "C", 1);
    }
    wc_exit(0);
}
