/* WindClone — /bin/sudo: run one command as another account (setuid root).
 *
 * Usage: sudo [-u USER] [-n] [-l] [--] CMD [ARGS...]
 *   Policy comes from /etc/sudoers:
 *     user ALL=(ALL) ALL
 *     %staff ALL=(ALL) ALL
 *   The caller is identified through ruid (kept by the kernel across the
 *   setuid exec).  A rule without NOPASSWD: asks for the caller's password
 *   from /etc/shadow.  Only the listed commands run; anything else is
 *   refused.  `sudo -l` prints the caller's rules.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static void su_err(const char *a, const char *b, const char *c)
{
    ut_err("sudo: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    if (c != NULL)
        ut_err(c);
    ut_err("\n");
}

static void su_usage(void)
{
    ut_err("usage: sudo [-u USER] [-n] [-l] [--] CMD [ARGS...]\n");
}

static int su_line_user_matches(const char *line, const char *caller)
{
    while (*line == ' ' || *line == '\t')
        line++;
    if (*line == '\0' || *line == '#')
        return 0;
    char tok[64];
    int n = 0;
    while (*line && *line != ' ' && *line != '\t' && *line != '\n' &&
           n < (int)sizeof tok - 1)
        tok[n++] = *line++;
    tok[n] = '\0';
    if (tok[0] == '%')
        return tok[1] != '\0' && account_in_group(caller, tok + 1);
    return wc_streq(tok, caller) || wc_streq(tok, "ALL");
}

static int su_list(const char *caller)
{
    static char buf[ACCOUNT_BUF_MAX];
    long n = account_read_sudoers(buf, (int)sizeof buf - 1);
    if (n <= 0) {
        wc_write(STDOUT_FILENO, "sudo: no sudoers file\n", 22);
        return 1;
    }
    buf[n] = '\0';
    wc_write(STDOUT_FILENO, "User ", 5);
    wc_write(STDOUT_FILENO, caller, wc_strlen(caller));
    wc_write(STDOUT_FILENO, " may run:\n", 10);
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll > 0 && buf[p + ll - 1] == '\r')
            ll--;
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = buf[p + k];
            line[ll] = '\0';
            if (su_line_user_matches(line, caller) ||
                su_line_user_matches(line, "ALL")) {
                wc_write(STDOUT_FILENO, "  ", 2);
                wc_write(STDOUT_FILENO, line, (unsigned long)ll);
                wc_write(STDOUT_FILENO, "\n", 1);
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    const char *runas_name = "root";
    int list_only = 0, no_prompt = 0;
    int cmd_i = argc;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (cmd_i == argc && a[0] == '-') {
            if (wc_streq(a, "--")) {
                cmd_i = i + 1;
                break;
            } else if (wc_streq(a, "-u")) {
                if (i + 1 >= argc) {
                    su_err("option needs an argument: -u", NULL, NULL);
                    wc_exit(2);
                }
                runas_name = argv[++i];
            } else if (wc_streq(a, "-l")) {
                list_only = 1;
            } else if (wc_streq(a, "-n")) {
                no_prompt = 1;
            } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
                su_usage();
                wc_exit(0);
            } else if (a[1] != '\0') {
                su_err("invalid option '", a, "'");
                wc_exit(2);
            } else {
                cmd_i = i;
                break;
            }
        } else {
            cmd_i = i;
            break;
        }
    }

    char caller[64];
    account_caller_name(caller, (int)sizeof caller);

    if (list_only) {
        wc_exit(su_list(caller) == 0 ? 0 : 1);
    }
    if (cmd_i >= argc) {
        su_usage();
        wc_exit(1);
    }

    static char pwb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    struct wp_user target;
    if (!wp_find_user_name(pwb, runas_name, &target)) {
        su_err("unknown user '", runas_name, "'");
        wc_exit(1);
    }
    const char *cmd = argv[cmd_i];
    /* Policy rules use absolute paths (/bin/id): resolve a bare command name
     * through /bin so `sudo id` and `sudo /bin/id` match the same rule. */
    char fullcmd[160];
    int has_slash = 0;
    for (int k = 0; cmd[k]; k++)
        if (cmd[k] == '/')
            has_slash = 1;
    if (has_slash) {
        int fo = 0;
        for (; cmd[fo] && fo < (int)sizeof fullcmd - 1; fo++) fullcmd[fo] = cmd[fo];
        fullcmd[fo] = '\0';
    } else {
        int fo = 0;
        const char *pfx = "/bin/";
        for (; pfx[fo]; fo++) fullcmd[fo] = pfx[fo];
        for (int k = 0; cmd[k] && fo < (int)sizeof fullcmd - 1; k++) fullcmd[fo++] = cmd[k];
        fullcmd[fo] = '\0';
    }
    int nopasswd = 0;
    if (!account_sudo_allowed(caller, target.name, fullcmd, &nopasswd)) {
        su_err(caller, " is not allowed to run ", cmd);
        wc_exit(1);
    }
    if (!nopasswd && account_caller_uid() != 0) {
        char hash[8], salt[4];
        if (!account_shadow_get(caller, hash, (int)sizeof hash, salt,
                                (int)sizeof salt) || hash[0] == '!') {
            su_err("a password is required for ", caller, NULL);
            wc_exit(1);
        }
        if (no_prompt) {
            su_err("a password is required", NULL, NULL);
            wc_exit(1);
        }
        wc_write(STDERR_FILENO, "[sudo] password for ", 20);
        wc_write(STDERR_FILENO, caller, wc_strlen(caller));
        wc_write(STDERR_FILENO, ": ", 2);
        char pw[80];
        int n = account_read_secret(pw, (int)sizeof pw);
        if (n <= 0 || !account_password_ok(caller, pw)) {
            su_err("1 incorrect password attempt", NULL, NULL);
            wc_exit(1);
        }
    }
    if (account_caller_uid() != 0 && target.uid == 0) {
        /* setuid root binary: already uid 0; keep gid 0 */
        if (wc_setgid(0) != 0) {
            su_err("cannot set group id", NULL, NULL);
            wc_exit(1);
        }
    }
    if (account_switch(&target) != 0) {
        su_err("cannot switch to user ", target.name, NULL);
        wc_exit(1);
    }
    account_set_user_env(&target);
    char envbuf[ACCOUNT_ENV_MAX][ACCOUNT_ENV_LINE];
    char *envp[ACCOUNT_ENV_MAX + 1];
    account_build_env(envbuf, envp);
    int c_argc = argc - cmd_i;
    char **c_argv = argv + cmd_i;
    long r = wc_exec(fullcmd, c_argc, c_argv, envp);
    (void)r;
    su_err("cannot execute ", fullcmd, NULL);
    wc_exit(127);
}
