/* WindClone — helpers shared by su and login (accounts, identity switch).
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ACCOUNT_H
#define WINDCLONE_ACCOUNT_H

#include "utools.h"
#include "passwd_core.h"

#define ACCOUNT_ENV_MAX 16
#define ACCOUNT_ENV_LINE 160

static inline long account_read(const char *path, char *buf, int cap)
{
    long n = ut_read_file(path, buf, cap - 1);
    if (n < 0) {
        buf[0] = '\0';
        return n;
    }
    if (n >= cap)
        n = cap - 1;
    buf[n] = '\0';
    return n;
}

static inline void account_build_env(char envbuf[ACCOUNT_ENV_MAX][ACCOUNT_ENV_LINE],
                                     char *envp[ACCOUNT_ENV_MAX + 1])
{
    int n = 0;
    for (int i = 0; i < ACCOUNT_ENV_MAX; i++) {
        long r = wc_getenv_at(i, envbuf[i], ACCOUNT_ENV_LINE);
        if (r < 0)
            break;
        envp[n] = envbuf[i];
        n++;
    }
    envp[n] = 0;
}

static inline void account_set_user_env(const struct wp_user *u)
{
    wc_setenv("USER", u->name);
    wc_setenv("LOGNAME", u->name);
    wc_setenv("HOME", u->dir[0] ? u->dir : "/");
    wc_setenv("SHELL", u->shell[0] ? u->shell : "/bin/sh");
}

static inline int account_switch(const struct wp_user *u)
{
    if (wc_setgid((long)u->gid) != 0)
        return -1;
    if (wc_setuid((long)u->uid) != 0)
        return -1;
    return 0;
}

/* Replace this process with the account's shell, either interactive or
 * `shell -c CMD`. Never returns on success. */
static inline void account_exec_shell(const struct wp_user *u, const char *cmd)
{
    const char *shell = u->shell[0] ? u->shell : "/bin/sh";
    char envbuf[ACCOUNT_ENV_MAX][ACCOUNT_ENV_LINE];
    char *envp[ACCOUNT_ENV_MAX + 1];
    account_build_env(envbuf, envp);
    char *argv[4];
    int argc;
    argv[0] = (char *)shell;
    if (cmd != NULL) {
        argv[1] = "-c";
        argv[2] = (char *)cmd;
        argv[3] = 0;
        argc = 3;
    } else {
        argv[1] = 0;
        argc = 1;
    }
    long r = wc_exec(shell, argc, argv, envp);
    ut_err2("cannot exec ", shell);
    (void)r;
    wc_exit(127);
}

#endif
