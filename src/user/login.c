/* WindClone — /bin/login: start a shell as a listed account.
 *
 * Usage: login [-f] USER [-c CMD]
 *   Only root (uid 0) may call login.  The account must exist in
 *   /etc/passwd; its uid/gid become the process identity and the account's
 *   shell is exec'd (or `shell -c CMD`).  -f is accepted for compatibility:
 *   the caller is already trusted and there is no /etc/shadow password check
 *   (desktop sessions authenticate through etc/accounts).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    const char *user = NULL;
    const char *cmd = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-f")) {
            /* trusted caller: no password prompt */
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
    if (user == NULL) {
        ut_err("usage: login [-f] USER [-c CMD]\n");
        wc_exit(2);
    }
    if (wc_getuid() != 0) {
        ut_err("login: must be root\n");
        wc_exit(1);
    }
    char pwb[ACCOUNT_BUF_MAX];
    if (account_read_users(pwb, (int)sizeof pwb) <= 0) {
        ut_err("login: cannot read /etc/passwd\n");
        wc_exit(1);
    }
    struct wp_user target;
    if (!wp_find_user_name(pwb, user, &target)) {
        ut_err2("login: unknown user '", user);
        wc_exit(1);
    }
    if (account_switch(&target) != 0) {
        ut_err("login: cannot set user id\n");
        wc_exit(1);
    }
    account_set_user_env(&target);
    account_exec_shell(&target, cmd);
}
