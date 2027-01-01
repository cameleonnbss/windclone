/* WindClone — /bin/usermod: change group memberships in /etc/group.
 *
 * Usage: usermod -aG GROUPS NAME
 *        usermod -G GROUPS NAME
 *   Root only.  -aG appends the listed groups (comma separated) to the
 *   account's supplementary memberships; -G replaces them.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static const char *um_next_group(const char *list, char *out, int cap)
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
        ut_err("usermod: must be root (use sudo usermod)\n");
        wc_exit(1);
    }
    const char *groups = NULL, *name = NULL;
    int append = 0, have_groups = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: usermod -aG GROUPS NAME | usermod -G GROUPS NAME\n");
            wc_exit(0);
        } else if (wc_streq(a, "-aG")) {
            if (i + 1 >= argc) {
                ut_err("usermod: option needs a value: -aG\n");
                wc_exit(2);
            }
            groups = argv[++i];
            append = 1;
            have_groups = 1;
        } else if (wc_streq(a, "-G")) {
            if (i + 1 >= argc) {
                ut_err("usermod: option needs a value: -G\n");
                wc_exit(2);
            }
            groups = argv[++i];
            have_groups = 1;
        } else if (wc_streq(a, "-a")) {
            append = 1;
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("usermod: invalid option '", a, "'");
            wc_exit(2);
        } else if (name == NULL) {
            name = a;
        } else {
            ut_err("usermod: too many arguments\n");
            wc_exit(2);
        }
    }
    if (name == NULL || !have_groups) {
        ut_err("usage: usermod -aG GROUPS NAME | usermod -G GROUPS NAME\n");
        wc_exit(2);
    }
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);
    struct wp_user u;
    if (!wp_find_user_name(pwb, name, &u)) {
        ut_err2("usermod: unknown user '", name);
        wc_exit(1);
    }
    const char *rest = groups;
    char gname[WP_NAME_MAX];
    while ((rest = um_next_group(rest, gname, (int)sizeof gname)) != NULL) {
        struct wp_group g;
        if (!wp_find_group_name(grb, gname, &g)) {
            ut_err2("usermod: unknown group '", gname);
            wc_exit(1);
        }
    }
    if (!append) {
        if (account_remove_user_groups(name) != 0) {
            ut_err("usermod: cannot update /etc/group\n");
            wc_exit(1);
        }
    }
    rest = groups;
    while ((rest = um_next_group(rest, gname, (int)sizeof gname)) != NULL) {
        if (account_add_user_to_group(name, gname) != 0) {
            ut_err2("usermod: cannot add to group '", gname);
            wc_exit(1);
        }
    }
    wc_disk_sync();
    wc_write(STDOUT_FILENO, "usermod: groups updated for '", 29);
    wc_write(STDOUT_FILENO, name, wc_strlen(name));
    wc_write(STDOUT_FILENO, "'\n", 2);
    wc_exit(0);
}
