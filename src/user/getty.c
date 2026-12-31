/* WindClone — /bin/getty: start a login session on the console.
 *
 * Usage: getty [-f] [USER] [-c CMD]
 *   Verifies that USER (default root) exists in /etc/passwd, then replaces
 *   this process with /bin/login (which reads /etc/shadow when a password is
 *   set and starts the account shell with HOME/USER/SHELL).  -f and -c are
 *   passed through for trusted autologin and scripted sessions.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    const char *user = "root";
    const char *cmd = NULL;
    int forced = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-f")) {
            forced = 1;
        } else if (wc_streq(a, "-c")) {
            if (i + 1 >= argc) {
                ut_err("getty: -c needs a command\n");
                wc_exit(2);
            }
            cmd = argv[++i];
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            wc_puts("usage: getty [-f] [USER] [-c CMD]\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("getty: invalid option '", a, "'");
            wc_exit(2);
        } else {
            user = a;
        }
    }
    if (wc_getuid() != 0) {
        ut_err("getty: must be root\n");
        wc_exit(1);
    }
    static char pwb[ACCOUNT_BUF_MAX];
    if (account_read_users(pwb, (int)sizeof pwb) <= 0) {
        ut_err("getty: cannot read /etc/passwd\n");
        wc_exit(1);
    }
    struct wp_user target;
    if (!wp_find_user_name(pwb, user, &target)) {
        ut_err2("getty: unknown user '", user);
        wc_exit(1);
    }
    char envbuf[ACCOUNT_ENV_MAX][ACCOUNT_ENV_LINE];
    char *envp[ACCOUNT_ENV_MAX + 1];
    account_build_env(envbuf, envp);
    char *av[8];
    int n = 0;
    av[n++] = (char *)"login";
    if (forced)
        av[n++] = (char *)"-f";
    av[n++] = (char *)user;
    if (cmd != NULL) {
        av[n++] = (char *)"-c";
        av[n++] = (char *)cmd;
    }
    av[n] = NULL;
    (void)wc_exec("/bin/login", n, av, envp);
    ut_err("getty: cannot exec /bin/login\n");
    wc_exit(127);
}
