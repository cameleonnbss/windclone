/* WindClone — /bin/su: switch the process identity and run a shell.
 *
 * Usage: su [USER] [-c CMD]
 *   USER defaults to root.  The binary carries the setuid-root bit; the
 *   kernel keeps the caller's uid in ruid, so su still knows who called.
 *   Root (uid 0, or ruid 0) may switch without a password.  Any other caller
 *   may use its own account directly, or another account only after giving
 *   that account's password from /var/lib/users/shadow.  On success the
 *   process becomes the target account and execs its shell (or
 *   `shell -c CMD`).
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

    static char pwb[ACCOUNT_BUF_MAX];
    if (account_read_users(pwb, (int)sizeof pwb) <= 0) {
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

    uint32_t caller = account_caller_uid();
    if (caller != 0 && caller != target.uid) {
        char hash[8], salt[4];
        if (!account_shadow_get(target.name, hash, (int)sizeof hash,
                                salt, (int)sizeof salt) || hash[0] == '!') {
            ut_err("su: Authentication failure\n");
            wc_exit(1);
        }
        wc_write(STDERR_FILENO, "Password: ", 10);
        char pw[80];
        int n = account_read_secret(pw, (int)sizeof pw);
        if (n <= 0 || !account_password_ok(target.name, pw)) {
            ut_err("su: Authentication failure\n");
            wc_exit(1);
        }
    }
    if (account_switch(&target) != 0) {
        ut_err("su: cannot set user id\n");
        wc_exit(1);
    }
    account_set_user_env(&target);
    account_exec_shell(&target, cmd);
}
