/* WindClone — /bin/userdel: remove an account from /etc/passwd.
 *
 * Usage: userdel [-r] NAME
 *   Root only.  The account is removed from /etc/passwd, /etc/shadow and from
 *   every group's member list; a private group with the same name is removed
 *   too when no other account uses its gid.  -r removes the home directory.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static int ud_in_file(const char *path, const char *name)
{
    static char buf[ACCOUNT_BUF_MAX];
    long n = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        char line[160];
        long ll = e - p;
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = buf[p + k];
            line[ll] = '\0';
            if (account_line_key(line, name))
                return 1;
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

static int ud_gid_used(const char *passwd_text, uint32_t gid)
{
    long p = 0;
    long n = (long)wc_strlen(passwd_text);
    while (p < n) {
        long e = p;
        while (e < n && passwd_text[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = passwd_text[p + k];
            line[ll] = '\0';
            struct wp_user u;
            if (wp_parse_user(line, &u) && u.gid == gid)
                return 1;
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    if (wc_getuid() != 0) {
        ut_err("userdel: must be root (use sudo userdel)\n");
        wc_exit(1);
    }
    int remove_home = 0;
    const char *name = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-r")) remove_home = 1;
        else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: userdel [-r] NAME\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("userdel: invalid option '", a, "'");
            wc_exit(2);
        } else if (name == NULL) {
            name = a;
        } else {
            ut_err("userdel: too many arguments\n");
            wc_exit(2);
        }
    }
    if (name == NULL) {
        ut_err("usage: userdel [-r] NAME\n");
        wc_exit(2);
    }
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);
    struct wp_user u;
    if (!wp_find_user_name(pwb, name, &u)) {
        ut_err2("userdel: unknown user '", name);
        wc_exit(1);
    }
    if (!ud_in_file(ACCOUNT_PASSWD, name) || wc_streq(name, "root")) {
        ut_err2("userdel: cannot remove account '", name);
        wc_exit(1);
    }
    if (account_overlay_remove(ACCOUNT_PASSWD, name) != 0 ||
        account_shadow_set(name, NULL, 0) != 0) {
        ut_err("userdel: cannot update user database\n");
        wc_exit(1);
    }
    if (account_remove_user_groups(name) != 0) {
        ut_err("userdel: cannot update /etc/group\n");
        wc_exit(1);
    }
    struct wp_group g;
    if (wp_find_group_name(grb, name, &g)) {
        /* Re-read passwd after removal: only drop the private group when no
         * remaining account still has it as primary group. */
        static char left[ACCOUNT_BUF_MAX];
        account_read_users(left, (int)sizeof left);
        if (!ud_gid_used(left, g.gid))
            (void)account_overlay_remove(ACCOUNT_GROUP, name);
    }
    if (remove_home && u.dir[0] == '/' && !wc_streq(u.dir, "/")) {
        char *av[4];
        av[0] = (char *)"rm";
        av[1] = (char *)"-r";
        av[2] = (char *)u.dir;
        av[3] = 0;
        long pid = wc_spawn_args("/bin/rm", 3, av);
        if (pid > 0) {
            int code = 0;
            wc_waitpid(pid, &code, 0);
        }
    }
    wc_disk_sync();
    wc_write(STDOUT_FILENO, "userdel: user '", 15);
    wc_write(STDOUT_FILENO, name, wc_strlen(name));
    wc_write(STDOUT_FILENO, "' removed\n", 10);
    wc_exit(0);
}
