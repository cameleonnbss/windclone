/* WindClone — /bin/login: start a shell as a listed account.
 *
 * Usage: login [-f] USER [-c CMD]
 *   Only root (uid 0) may call login.  The account must exist in
 *   /etc/passwd; its uid/gid become the process identity and the account's
 *   shell is exec'd (or `shell -c CMD`).  Without -f, /etc/shadow (and the
 *   /var/lib/users/shadow overlay) is consulted and a password is prompted
 *   when the account has a shadow entry.  -f marks the caller as trusted
 *   (used by getty when autologin is requested).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    const char *user = NULL;
    const char *cmd = NULL;
    int forced = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-f")) {
            forced = 1;
        } else if (wc_streq(a, "-c")) {
            if (i + 1 >= argc) {
                ut_err("login: -c needs a command\n");
                wc_exit(2);
            }
            cmd = argv[++i];
        } else if (wc_streq(a, "--")) {
            if (i + 1 < argc && user == NULL)
                user = argv[++i];
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("login: invalid option '", a, "'");
            wc_exit(2);
        } else if (user == NULL) {
            user = a;
        } else {
            ut_err("login: too many arguments\n");
            wc_exit(2);
        }
    }
    if (wc_getuid() != 0) {
        ut_err("login: must be root\n");
        wc_exit(1);
    }
    char namebuf[64];
    if (user == NULL) {
        wc_write(STDERR_FILENO, "login: ", 7);
        int n = account_read_secret(namebuf, (int)sizeof namebuf);
        if (n <= 0 || namebuf[0] == '\0') {
            ut_err("Login incorrect\n");
            wc_exit(1);
        }
        user = namebuf;
    }
    char pwb[ACCOUNT_BUF_MAX];
    if (account_read_users(pwb, (int)sizeof pwb) <= 0) {
        ut_err("login: cannot read /etc/passwd\n");
        wc_exit(1);
    }
    struct wp_user target;
    if (!wp_find_user_name(pwb, user, &target)) {
        ut_err("Login incorrect\n");
        wc_exit(1);
    }
    if (!forced) {
        char hash[8], salt[4];
        if (account_shadow_get(target.name, hash, (int)sizeof hash,
                               salt, (int)sizeof salt)) {
            if (hash[0] == '!' || hash[0] == 'x' || hash[0] == '\0') {
                ut_err("Login incorrect\n");
                wc_exit(1);
            }
            wc_write(STDERR_FILENO, "Password: ", 10);
            char pw[80];
            int n = account_read_secret(pw, (int)sizeof pw);
            if (n <= 0 || !account_password_ok(target.name, pw)) {
                ut_err("Login incorrect\n");
                wc_exit(1);
            }
        }
    }
    if (account_switch(&target) != 0) {
        ut_err("login: cannot set user id\n");
        wc_exit(1);
    }
    account_set_user_env(&target);
    account_exec_shell(&target, cmd);
}
