/* WindClone — /bin/install: copy files and set mode, or create directories.
 *   install [-p] [-m MODE] SRC... DEST
 *   install -d [-m MODE] DIR...
 * -p / --preserve-timestamps restores the source access and modification
 * times with utimensat (0.1.699).  MODE is octal (e.g. 644 or 0755); the
 * default mode is 0755, like GNU install.  -d creates the directories and
 * applies MODE to them.  SPDX-License-Identifier: MIT */
#include "utools.h"

static int parse_mode(const char *s, unsigned long *out)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    unsigned long v = 0;
    int n = 0;
    for (; s[0] != '\0'; s++) {
        if (s[0] < '0' || s[0] > '7' || n >= 4)
            return -1;
        v = v * 8UL + (unsigned long)(s[0] - '0');
        n++;
    }
    *out = v & 0777UL;
    return 0;
}

static int install_file(const char *src, const char *dst, unsigned long mode,
                        int preserve)
{
    struct wc_stat st;
    if (wc_stat(src, &st) < 0) {
        ut_err2("install: cannot stat '", src);
        return 1;
    }
    if (ut_is_dir(src)) {
        ut_err2("install: omitting directory '", src);
        return 1;
    }
    int cr = ut_copy_file(src, dst, 0);
    if (cr != 0) {
        ut_err3("install: cannot copy '", src, "'");
        ut_err("install: ");
        ut_err(ut_err_text(cr));
        ut_err("\n");
        return 1;
    }
    (void)wc_chmod(dst, (long)mode);
    if (preserve) {
        struct wc_timespec ts[2];
        ts[0].tv_sec = (int64_t)st.atime;
        ts[0].tv_nsec = 0;
        ts[1].tv_sec = (int64_t)st.mtime;
        ts[1].tv_nsec = 0;
        (void)wc_utimensat(dst, ts, 0);
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int preserve = 0;
    int make_dirs = 0;
    unsigned long mode = 0755UL;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--preserve-timestamps")) {
            preserve = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--directory")) {
            make_dirs = 1;
            i++;
            continue;
        }
        if (argv[i][1] == '-') {
            ut_err2("install: invalid option '", argv[i]);
            wc_exit(2);
        }
        int consumed = 0;
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'p') {
                preserve = 1;
            } else if (c == 'd') {
                make_dirs = 1;
            } else if (c == 'm') {
                const char *val = argv[i][k + 1] != '\0' ? &argv[i][k + 1]
                                                         : NULL;
                if (val == NULL) {
                    if (i + 1 >= argc) {
                        ut_err("install: option -m needs a mode\n");
                        wc_exit(2);
                    }
                    val = argv[++i];
                }
                if (parse_mode(val, &mode) != 0) {
                    ut_err2("install: invalid mode '", val);
                    wc_exit(2);
                }
                consumed = 1;
                break;
            } else {
                ut_err2("install: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        (void)consumed;
        i++;
    }
    if (make_dirs) {
        if (i >= argc) {
            wc_puts("usage: install -d [-m MODE] DIR...\n");
            wc_exit(2);
        }
        int rc = 0;
        for (; i < argc; i++) {
            if (ut_mkdir_p(argv[i]) != 0) {
                ut_err2("install: cannot create directory '", argv[i]);
                rc = 1;
                continue;
            }
            (void)wc_chmod(argv[i], (long)mode);
        }
        wc_exit(rc);
    }
    int n = argc - i;
    if (n < 2) {
        wc_puts("usage: install [-p] [-m MODE] SOURCE... DEST\n");
        wc_exit(2);
    }
    const char *dst = argv[argc - 1];
    int dst_is_dir = ut_is_dir(dst);
    if (n > 2 && !dst_is_dir) {
        ut_err2("install: target '", dst);
        ut_err("install: target is not a directory\n");
        wc_exit(1);
    }
    int rc = 0;
    for (int k = i; k < argc - 1; k++) {
        char target[UT_PATH_MAX];
        if (dst_is_dir) {
            ut_join(target, sizeof target, dst, ut_base(argv[k]));
        } else {
            int p = 0;
            for (; dst[p] != '\0' && p < (int)sizeof target - 1; p++)
                target[p] = dst[p];
            target[p] = '\0';
        }
        if (install_file(argv[k], target, mode, preserve) != 0)
            rc = 1;
    }
    wc_exit(rc);
}
