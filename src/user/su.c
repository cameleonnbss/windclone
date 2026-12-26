/* WindClone — /bin/su: switch the process identity and run a shell.
 *
 * Usage: su [USER] [-c CMD]
 *   USER defaults to root.  The caller must already be root (uid 0), or ask
 *   for its own account.  There is no Unix password database in this system:
 *   desktop sign-in authenticates the session, and su trusts a root caller.
 *   The target account must exist in /etc/passwd.  When the switch succeeds
 *   the process execs the account's shell (or `shell -c CMD`).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    const char *user = "root";
    const char *cmd = NULL;
    int have_user = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-c")) {
            if (i + 1 >= argc) {
                ut_err("su: -c needs a command\n");
                wc_exit(2);
            }
            cmd = argv[++i];
        } else if (wc_streq(a, "-l") || wc_streq(a, "-")) {
            /* login-like invocation: account env is set either way */
        } else if (wc_streq(a, "--")) {
            if (i + 1 < argc && !have_user) {
                user = argv[++i];
                have_user = 1;
            }
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("su: invalid option '", a, "'");
            wc_exit(2);
        } else if (!have_user) {
            user = a;
            have_user = 1;
        } else {
            ut_err("su: too many arguments\n");
            wc_exit(2);
        }
    }

    char pwb[1024];
    if (account_read("/etc/passwd", pwb, (int)sizeof pwb) <= 0) {
        ut_err("su: cannot read /etc/passwd\n");
        wc_exit(1);
    }
    struct wp_user target;
    if (!wp_find_user_name(pwb, user, &target)) {
        uint32_t num = 0;
        if (wp_parse_u32(user, &num) && wp_find_user_uid(pwb, num, &target)) {
            /* numeric uid accepted */
        } else {
            ut_err2("su: unknown user '", user);
            wc_exit(1);
        }
    }

    long cur = wc_getuid();
    if (cur != 0 && (uint32_t)cur != target.uid) {
        ut_err("su: must be root to change user\n");
        wc_exit(1);
    }
    if (account_switch(&target) != 0) {
        ut_err("su: cannot set user id\n");
        wc_exit(1);
    }
    account_set_user_env(&target);
    account_exec_shell(&target, cmd);
}
