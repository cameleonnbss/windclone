/* WindClone — VFS side of the base locales: environment lookup, loading a
 * catalog from /usr/share/locale/<dir>/LC_MESSAGES/windclone.msg and common
 * error messages.  Freestanding only (uses wcabi via utools.h).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LOCALE_USER_H
#define WINDCLONE_LOCALE_USER_H

#include "utools.h"
#include "locale_core.h"

static inline void loc_env_get(const char *name, char *out, int cap)
{
    if (cap <= 0)
        return;
    out[0] = '\0';
    long r = wc_getenv(name, out, (unsigned long)cap);
    if (r < 0)
        out[0] = '\0';
    out[cap - 1] = '\0';
}

/* Effective locale from LC_ALL / LC_MESSAGES / LANG, canonicalized, with "C"
 * fallback. */
static inline void loc_env_effective(char *out, int cap)
{
    char all[80], msg[80], lang[80];
    loc_env_get("LC_ALL", all, (int)sizeof all);
    loc_env_get("LC_MESSAGES", msg, (int)sizeof msg);
    loc_env_get("LANG", lang, (int)sizeof lang);
    loc_resolve(all, msg, lang, out, cap);
}

/* Character-type locale for grep/sed/awk: LC_ALL > LC_CTYPE > LANG. */
static inline void loc_env_ctype(char *out, int cap)
{
    char all[80], ctype[80], lang[80];
    loc_env_get("LC_ALL", all, (int)sizeof all);
    loc_env_get("LC_CTYPE", ctype, (int)sizeof ctype);
    loc_env_get("LANG", lang, (int)sizeof lang);
    loc_resolve_ctype(all, ctype, lang, out, cap);
}

static inline int loc_is_legacy_c(void)
{
    char canon[LOC_NAME_MAX];
    loc_env_effective(canon, (int)sizeof canon);
    return loc_streq(canon, "C");
}

static inline int loc_catalog_path(const char *canon, char *path, int cap)
{
    char dir[16];
    if (loc_dir(canon, dir, (int)sizeof dir) != 0)
        return -1;
    loc_copy(path, cap, "/usr/share/locale/");
    loc_append(path, cap, dir);
    loc_append(path, cap, "/LC_MESSAGES/windclone.msg");
    return 0;
}

static inline int loc_catalog_load_file(const char *canon,
                                        struct loc_catalog *cat)
{
    char path[128];
    if (loc_catalog_path(canon, path, (int)sizeof path) != 0)
        return -1;
    static char buf[16001];
    long n = ut_read_file(path, buf, (int)sizeof buf);
    if (n < 0)
        return -1;
    if (n >= (long)sizeof buf)
        return -1;
    buf[n] = '\0';
    return loc_cat_parse(cat, buf, (unsigned long)n);
}

/* Look up a message key from the catalog of the effective locale.  With the C
 * locale, an unsupported locale or a missing catalog/key, returns `fallback`. */
static inline void loc_message(const char *key, const char *fallback,
                               char *out, int cap)
{
    char canon[LOC_NAME_MAX];
    loc_env_effective(canon, (int)sizeof canon);
    if (!loc_streq(canon, "C")) {
        static struct loc_catalog cat;
        static char cached[LOC_NAME_MAX];
        if (!loc_streq(cached, canon)) {
            loc_copy(cached, (int)sizeof cached, canon);
            if (loc_catalog_load_file(canon, &cat) != 0)
                cat.count = 0;
        }
        if (loc_cat_get(&cat, key, out, cap) == 0)
            return;
    }
    loc_copy(out, cap, fallback);
}

/* Localized common error message for a negative wcabi/WC_* code.  Default
 * (C locale) keeps the traditional English strings; fr_FR/en_US use the
 * err.* entries of the catalog when it is installed. */
static inline void loc_strerror(long err, char *out, int cap)
{
    const char *key = "err.io";
    const char *fallback = "Input/output error";
    if (err == WC_ENOENT) {
        key = "err.noent";
        fallback = "No such file or directory";
    } else if (err == WC_EACCES || err == WC_EPERM) {
        key = "err.perm";
        fallback = "Permission denied";
    } else if (err == WC_EISDIR) {
        key = "err.isdir";
        fallback = "Is a directory";
    } else if (err == WC_ENOTDIR) {
        key = "err.notdir";
        fallback = "Not a directory";
    } else if (err == WC_EEXIST) {
        key = "err.exist";
        fallback = "File exists";
    } else if (err == WC_ENOSPC) {
        key = "err.nospace";
        fallback = "No space left on device";
    } else if (err == WC_EINVAL || err == WC_ENAMETOOLONG) {
        key = "err.invalid";
        fallback = "Invalid argument";
    }
    loc_message(key, fallback, out, cap);
}

/* ": message" suffix for tools that show a reason after a path.  Empty with
 * the legacy C locale so existing output stays byte-identical there. */
static inline void loc_err_suffix(long err, char *out, int cap)
{
    if (cap <= 0)
        return;
    out[0] = '\0';
    if (loc_is_legacy_c())
        return;
    char msg[LOC_VAL_MAX];
    loc_strerror(err, msg, (int)sizeof msg);
    loc_copy(out, cap, ": ");
    loc_append(out, cap, msg);
}

#endif
