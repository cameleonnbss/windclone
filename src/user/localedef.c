/* WindClone — /bin/localedef minimal: validate and install a UTF-8 locale
 * catalog source.
 *
 *   localedef [-o OUTPUT] SOURCE   validate SOURCE and write the catalog
 *   localedef -l                   list supported locales
 *
 * SOURCE is a UTF-8 key=value catalog (see rootfs/usr/share/locale/src/).
 * Validation checks the UTF-8 bytes, line syntax, duplicate keys, the
 * mandatory `locale=` header (must be a supported locale) and every key the
 * base tools use.  The compiled catalog format is the same validated UTF-8
 * key=value text read by date/ls/cat/mkdir/rm.  Without -o the output is
 * /usr/share/locale/<dir>/LC_MESSAGES/windclone.msg; if that archive file
 * already contains the same catalog, localedef reports success without
 * writing (the initrd archive is read-only), otherwise it says to use -o.
 *
 * Exit status: 0 success, 1 error.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "locale_user.h"

#define LD_MAX 16000

static char ld_buf[LD_MAX + 1];
static struct loc_catalog ld_cat;

static void ld_err(const char *a, const char *b)
{
    ut_err("localedef: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static int ld_mkdir_parent(const char *path)
{
    char dir[UT_PATH_MAX];
    int n = 0;
    while (path[n] && n < (int)sizeof dir - 1) {
        dir[n] = path[n];
        n++;
    }
    dir[n] = '\0';
    int last = -1;
    for (int i = n - 1; i >= 0; i--) {
        if (dir[i] == '/') {
            last = i;
            break;
        }
    }
    if (last <= 0)
        return 0;
    dir[last] = '\0';
    if (ut_is_dir(dir))
        return 0;
    return ut_mkdir_p(dir);
}

void _start(int argc, char **argv)
{
    const char *src = NULL;
    const char *out_path = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-l")) {
            for (int k = 0; k < LOC_SUPPORTED_COUNT; k++) {
                ut_write_all(STDOUT_FILENO, loc_supported_names[k],
                             (int)wc_strlen(loc_supported_names[k]));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            wc_exit(0);
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            wc_puts("usage: localedef [-o OUTPUT] SOURCE\n"
                    "       localedef -l\n"
                    "  validates a UTF-8 locale catalog and installs it as\n"
                    "  /usr/share/locale/<dir>/LC_MESSAGES/windclone.msg\n");
            wc_exit(0);
        } else if (wc_streq(a, "-o")) {
            if (i + 1 >= argc) {
                ld_err("option -o needs a file", NULL);
                wc_exit(1);
            }
            out_path = argv[++i];
        } else if (wc_streq(a, "--")) {
            if (i + 1 < argc)
                src = argv[++i];
            break;
        } else if (a[0] == '-' && a[1] != '\0') {
            ld_err("invalid option '", a);
            wc_exit(1);
        } else if (src == NULL) {
            src = a;
        } else {
            ld_err("too many arguments", NULL);
            wc_exit(1);
        }
    }
    if (src == NULL) {
        ld_err("no source file (try --help)", NULL);
        wc_exit(1);
    }

    long n = ut_read_file(src, ld_buf, LD_MAX);
    if (n < 0) {
        ld_err("cannot read '", src);
        wc_exit(1);
    }
    if (n >= LD_MAX) {
        ld_err("source larger than 16000 bytes", NULL);
        wc_exit(1);
    }
    ld_buf[n] = '\0';

    if (loc_cat_parse(&ld_cat, ld_buf, (unsigned long)n) != 0) {
        ut_err("localedef: ");
        ut_err(src);
        ut_err(":");
        ut_put_num(STDERR_FILENO, (unsigned long)ld_cat.err_line);
        ut_err(": ");
        ut_err(ld_cat.err);
        ut_err("\n");
        wc_exit(1);
    }

    char raw_name[LOC_VAL_MAX];
    if (loc_cat_get(&ld_cat, "locale", raw_name, (int)sizeof raw_name) != 0) {
        ld_err("missing 'locale=' header", NULL);
        wc_exit(1);
    }
    char canon[LOC_NAME_MAX];
    if (!loc_canon(raw_name, canon, (int)sizeof canon)) {
        ld_err("unsupported locale '", raw_name);
        wc_exit(1);
    }
    char why[128];
    if (loc_cat_validate(&ld_cat, canon, why, (int)sizeof why) != 0) {
        ld_err("invalid catalog: ", why);
        wc_exit(1);
    }

    char target[UT_PATH_MAX];
    int explicit_out = out_path != NULL;
    if (explicit_out) {
        loc_copy(target, (int)sizeof target, out_path);
    } else {
        char dir[16];
        if (loc_dir(canon, dir, (int)sizeof dir) != 0) {
            ld_err("no catalog directory for ", canon);
            wc_exit(1);
        }
        loc_copy(target, (int)sizeof target, "/usr/share/locale/");
        loc_append(target, (int)sizeof target, dir);
        loc_append(target, (int)sizeof target, "/LC_MESSAGES/windclone.msg");
    }

    /* Existing target (for example the read-only archive): identical content
     * means the locale is already installed. */
    if (!explicit_out && ut_exists(target)) {
        static char old[LD_MAX + 1];
        long on = ut_read_file(target, old, LD_MAX);
        if (on == n && on >= 0) {
            int same = 1;
            for (long k = 0; k < n; k++)
                if (old[k] != ld_buf[k]) {
                    same = 0;
                    break;
                }
            if (same)
                wc_exit(0);
        }
    }

    if (ld_mkdir_parent(target) != 0) {
        ld_err("cannot create output directory for '", target);
        wc_exit(1);
    }
    long fd = wc_open_flags(target, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        if (!explicit_out) {
            ld_err("cannot overwrite read-only catalog '", target);
            ut_err("localedef: use -o FILE to write a new catalog\n");
        } else {
            ld_err("cannot write '", target);
        }
        wc_exit(1);
    }
    int wr = ut_write_all(fd, ld_buf, (int)n);
    wc_close(fd);
    if (wr != 0) {
        ld_err("write error on '", target);
        wc_exit(1);
    }
    (void)wc_chmod(target, 0644);
    wc_exit(0);
}
