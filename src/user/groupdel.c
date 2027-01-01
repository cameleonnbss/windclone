/* WindClone — /bin/groupdel: remove a group from /etc/group.
 *
 * Usage: groupdel NAME
 *   Root only.  A group that is still the primary group of an account is not
 *   removed, as with groupdel(8).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    if (wc_getuid() != 0) {
        ut_err("groupdel: must be root (use sudo groupdel)\n");
        wc_exit(1);
    }
    const char *name = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: groupdel NAME\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("groupdel: invalid option '", a, "'");
            wc_exit(2);
        } else if (name == NULL) {
            name = a;
        } else {
            ut_err("groupdel: too many arguments\n");
            wc_exit(2);
        }
    }
    if (name == NULL) {
        ut_err("usage: groupdel NAME\n");
        wc_exit(2);
    }
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);
    struct wp_group g;
    if (!wp_find_group_name(grb, name, &g)) {
        ut_err2("groupdel: unknown group '", name);
        wc_exit(1);
    }
    long n = (long)wc_strlen(pwb);
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && pwb[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++) line[k] = pwb[p + k];
            line[ll] = '\0';
            struct wp_user u;
            if (wp_parse_user(line, &u) && u.gid == g.gid) {
                ut_err2("groupdel: cannot remove primary group of user ", u.name);
                wc_exit(1);
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    if (account_overlay_remove(ACCOUNT_GROUP, name) != 0) {
        ut_err("groupdel: cannot write /etc/group\n");
        wc_exit(1);
    }
    wc_disk_sync();
    wc_write(STDOUT_FILENO, "groupdel: group '", 17);
    wc_write(STDOUT_FILENO, name, wc_strlen(name));
    wc_write(STDOUT_FILENO, "' removed\n", 10);
    wc_exit(0);
}
