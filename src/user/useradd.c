/* WindClone — /bin/useradd: add an account to /etc/passwd.
 *
 * Usage: useradd [-u UID] [-g GID] [-d HOME] [-s SHELL] [-G GROUPS] [-m] NAME
 *   Root only (use `sudo useradd ...`).  -m creates the home directory owned
 *   by the new account, -s selects the login shell, -G adds the account to
 *   supplementary groups (comma separated).  The password stays locked until
 *   `passwd NAME` sets one.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static int ua_valid_name(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return 0;
    if (!((s[0] >= 'a' && s[0] <= 'z') || s[0] == '_'))
        return 0;
    for (int n = 0; s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-'))
            return 0;
        if (n >= 30)
            return 0;
    }
    return 1;
}

static int ua_parse_u32(const char *s, uint32_t *out)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    unsigned long v = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (unsigned long)(s[i] - '0');
        if (v > 60000)
            return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

static const char *ua_next_group(const char *list, char *out, int cap)
{
    if (list == NULL || *list == '\0')
        return NULL;
    const char *p = list;
    while (*p == ',' || *p == ' ' || *p == '\t')
        p++;
    if (*p == '\0')
        return NULL;
    int n = 0;
    while (*p && *p != ',' && *p != ' ' && *p != '\t') {
        if (n + 1 < cap)
            out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    while (*p == ',' || *p == ' ' || *p == '\t')
        p++;
    return p;
}

void _start(int argc, char **argv)
{
    if (wc_getuid() != 0) {
        ut_err("useradd: must be root (use sudo useradd)\n");
        wc_exit(1);
    }
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);

    uint32_t uid = 0, gid = 0;
    int have_uid = 0, have_gid = 0, make_home = 0;
    const char *home = NULL, *shell = "/bin/sh", *name = NULL;
    const char *groups = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: useradd [-u UID] [-g GID] [-d HOME] [-s SHELL] [-G GROUPS] [-m] NAME\n");
            wc_exit(0);
        } else if (wc_streq(a, "-m")) {
            make_home = 1;
        } else if (wc_streq(a, "-u") || wc_streq(a, "-g") ||
                   wc_streq(a, "-d") || wc_streq(a, "-s") ||
                   wc_streq(a, "-G")) {
            if (i + 1 >= argc) {
                ut_err2("useradd: option needs a value: ", a);
                wc_exit(2);
            }
            const char *v = argv[++i];
            if (wc_streq(a, "-u")) {
                if (ua_parse_u32(v, &uid) != 0) {
                    ut_err2("useradd: invalid uid '", v);
                    wc_exit(2);
                }
                have_uid = 1;
            } else if (wc_streq(a, "-g")) {
                if (ua_parse_u32(v, &gid) != 0) {
                    ut_err2("useradd: invalid gid '", v);
                    wc_exit(2);
                }
                have_gid = 1;
            } else if (wc_streq(a, "-d")) {
                home = v;
            } else if (wc_streq(a, "-s")) {
                shell = v;
            } else {
                groups = v;
            }
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("useradd: invalid option '", a, "'");
            wc_exit(2);
        } else if (name == NULL) {
            name = a;
        } else {
            ut_err("useradd: too many arguments\n");
            wc_exit(2);
        }
    }
    if (name == NULL) {
        ut_err("usage: useradd [-u UID] [-g GID] [-d HOME] [-s SHELL] [-G GROUPS] [-m] NAME\n");
        wc_exit(2);
    }
    if (!ua_valid_name(name)) {
        ut_err2("useradd: invalid user name '", name);
        wc_exit(1);
    }
    struct wp_user tmp;
    if (wp_find_user_name(pwb, name, &tmp)) {
        ut_err2("useradd: user already exists: ", name);
        wc_exit(1);
    }
    struct wp_group gtmp;
    if (wp_find_group_name(grb, name, &gtmp)) {
        ut_err2("useradd: group already exists: ", name);
        wc_exit(1);
    }
    if (!have_uid) {
        uint32_t cand = 1001;
        for (;;) {
            struct wp_user u;
            if (!wp_find_user_uid(pwb, cand, &u)) {
                uid = cand;
                break;
            }
            cand++;
        }
    } else {
        struct wp_user u;
        if (wp_find_user_uid(pwb, uid, &u)) {
            ut_err("useradd: uid already in use\n");
            wc_exit(1);
        }
    }
    if (!have_gid) {
        /* Private group gid: start at the uid, skipping gids already used by
         * another group so a supplementary group never collides. */
        struct wp_group g;
        gid = uid;
        while (wp_find_group_gid(grb, gid, &g))
            gid++;
    } else {
        struct wp_group g;
        if (!wp_find_group_gid(grb, gid, &g)) {
            ut_err("useradd: gid does not exist\n");
            wc_exit(1);
        }
    }

    /* Validate every supplementary group before touching the databases. */
    if (groups != NULL) {
        const char *rest = groups;
        char gname[WP_NAME_MAX];
        while ((rest = ua_next_group(rest, gname, (int)sizeof gname)) != NULL) {
            struct wp_group g;
            if (!wp_find_group_name(grb, gname, &g)) {
                ut_err2("useradd: unknown group '", gname);
                wc_exit(1);
            }
        }
    }

    char homebuf[WP_DIR_MAX];
    if (home == NULL) {
        int o = 0;
        const char *pfx = "/home/";
        for (int k = 0; pfx[k]; k++) homebuf[o++] = pfx[k];
        for (int k = 0; name[k] && o < WP_DIR_MAX - 1; k++) homebuf[o++] = name[k];
        homebuf[o] = '\0';
        home = homebuf;
    }
    if (home[0] != '/' || wc_strlen(home) >= WP_DIR_MAX) {
        ut_err2("useradd: invalid home dir '", home);
        wc_exit(1);
    }
    if (wc_strlen(shell) >= WP_SHELL_MAX) {
        ut_err("useradd: shell path too long\n");
        wc_exit(1);
    }

    struct wp_user u;
    u.name[0] = u.dir[0] = u.shell[0] = '\0';
    u.uid = u.gid = 0;
    int uk = 0;
    for (; name[uk] && uk < WP_NAME_MAX - 1; uk++) u.name[uk] = name[uk];
    u.name[uk] = '\0';
    u.uid = uid;
    u.gid = gid;
    int dk = 0;
    for (; home[dk] && dk < WP_DIR_MAX - 1; dk++) u.dir[dk] = home[dk];
    u.dir[dk] = '\0';
    int sk = 0;
    for (; shell[sk] && sk < WP_SHELL_MAX - 1; sk++) u.shell[sk] = shell[sk];
    u.shell[sk] = '\0';
    if (account_append_user(&u, 0) != 0) {
        ut_err("useradd: cannot write /etc/passwd\n");
        wc_exit(1);
    }
    if (!wp_find_group_name(grb, name, &gtmp)) {
        if (account_append_group_name(name, gid) != 0) {
            ut_err("useradd: cannot write /etc/group\n");
            wc_exit(1);
        }
    }
    if (groups != NULL) {
        const char *rest = groups;
        char gname[WP_NAME_MAX];
        while ((rest = ua_next_group(rest, gname, (int)sizeof gname)) != NULL) {
            if (account_add_user_to_group(name, gname) != 0) {
                ut_err2("useradd: cannot add to group '", gname);
                wc_exit(1);
            }
        }
    }
    if (make_home) {
        if (ut_mkdir_p(home) != 0) {
            ut_err2("useradd: cannot create home '", home);
            wc_exit(1);
        }
        (void)wc_chown(home, (long)uid, (long)gid);
        (void)wc_chmod(home, 0755);
    }
    wc_disk_sync();
    wc_write(STDOUT_FILENO, "useradd: user '", 15);
    wc_write(STDOUT_FILENO, name, wc_strlen(name));
    wc_write(STDOUT_FILENO, "' added (uid ", 13);
    ut_put_num(STDOUT_FILENO, uid);
    wc_write(STDOUT_FILENO, ")\n", 2);
    wc_exit(0);
}
