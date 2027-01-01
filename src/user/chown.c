/* WindClone — /bin/chown: change file owner and group (-R, numeric or names).
 * Names are resolved from /etc/passwd and /etc/group; only root may change
 * ownership (kernel enforces perm_can_chown).
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "account.h"

static int parse_id(const char *s, int len, int group, long *out)
{
    if (len <= 0)
        return -1;
    long v = 0;
    int numeric = 1;
    for (int i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            numeric = 0;
            break;
        }
        v = v * 10 + (s[i] - '0');
        if (v > 0x7FFFFFFFL)
            return -1;
    }
    if (numeric) {
        *out = v;
        return 0;
    }
    if (len == 4 && s[0] == 'r' && s[1] == 'o' && s[2] == 'o' && s[3] == 't') {
        *out = 0;
        return 0;
    }
    if (!group && len == 4 && s[0] == 'u' && s[1] == 's' && s[2] == 'e' && s[3] == 'r') {
        *out = 1000;
        return 0;
    }
    if (group && ((len == 5 && s[0] == 'w' && s[1] == 'h' && s[2] == 'e' &&
                   s[3] == 'e' && s[4] == 'l') ||
                  (len == 5 && s[0] == 'u' && s[1] == 's' && s[2] == 'e' &&
                   s[3] == 'r' && s[4] == 's'))) {
        *out = 100;
        return 0;
    }
    return -1;
}

static int resolve_name(const char *s, int len, int group, long *out)
{
    if (len <= 0 || len >= 64)
        return -1;
    char name[64];
    for (int i = 0; i < len; i++)
        name[i] = s[i];
    name[len] = '\0';
    static char buf[ACCOUNT_BUF_MAX];
    if (group) {
        account_read_groups(buf, (int)sizeof buf);
        struct wp_group g;
        if (wp_find_group_name(buf, name, &g)) {
            *out = (long)g.gid;
            return 0;
        }
    } else {
        account_read_users(buf, (int)sizeof buf);
        struct wp_user u;
        if (wp_find_user_name(buf, name, &u)) {
            *out = (long)u.uid;
            return 0;
        }
    }
    return -1;
}

static int parse_spec(const char *spec, long *uid, long *gid)
{
    *uid = -1;
    *gid = -1;
    int len = 0;
    while (spec[len] != '\0')
        len++;
    int colon = -1;
    for (int i = 0; i < len; i++)
        if (spec[i] == ':' || spec[i] == '.') {
            colon = i;
            break;
        }
    if (colon < 0) {
        if (parse_id(spec, len, 0, uid) != 0 &&
            resolve_name(spec, len, 0, uid) != 0)
            return -1;
        return 0;
    }
    if (colon > 0 && parse_id(spec, colon, 0, uid) != 0 &&
        resolve_name(spec, colon, 0, uid) != 0)
        return -1;
    if (colon + 1 < len &&
        parse_id(spec + colon + 1, len - colon - 1, 1, gid) != 0 &&
        resolve_name(spec + colon + 1, len - colon - 1, 1, gid) != 0)
        return -1;
    if (colon == 0 && colon + 1 >= len)
        return -1;
    return 0;
}

static int apply_tree(const char *path, long uid, long gid, int recursive,
                      int nofollow)
{
    int rc = 0;
    long cr = nofollow ? wc_lchown(path, uid, gid)
                       : wc_chown(path, uid, gid);
    if (cr != 0) {
        ut_err2("chown: cannot change owner of '", path);
        return 1;
    }
    if (!recursive || ut_is_symlink(path) || !ut_is_dir(path))
        return 0;
    struct wc_dirent de;
    for (unsigned long i = 0; i < 512; i++) {
        if (wc_readdir(path, i, &de) != 0)
            break;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || (l == 1 && de.name[0] == '.') ||
            (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
            continue;
        char child[UT_PATH_MAX];
        ut_join(child, sizeof child, path, de.name);
        if (apply_tree(child, uid, gid, recursive, nofollow) != 0)
            rc = 1;
    }
    return rc;
}

void _start(int argc, char **argv)
{
    int recursive = 0;
    int nofollow = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--no-dereference")) {
            nofollow = 1;
            i++;
            continue;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 'R')
                recursive = 1;
            else if (argv[i][k] == 'h')
                nofollow = 1;
            else {
                ut_err2("chown: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (argc - i < 2) {
        wc_puts("usage: chown [-Rh] OWNER[:GROUP] FILE...\n");
        wc_exit(2);
    }
    long uid = -1, gid = -1;
    if (parse_spec(argv[i], &uid, &gid) != 0) {
        ut_err2("chown: invalid owner '", argv[i]);
        wc_exit(2);
    }
    int rc = 0;
    for (i++; i < argc; i++)
        if (apply_tree(argv[i], uid, gid, recursive, nofollow) != 0)
            rc = 1;
    wc_exit(rc);
}
