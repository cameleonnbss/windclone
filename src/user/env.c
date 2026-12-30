/* WindClone — /bin/env: print the environment or run a command with changes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

#define ENV_MAX 16
#define ENV_LINE 158
#define ENV_SCAN 128
static char envbuf[ENV_MAX][ENV_LINE];

static int env_name_eq(const char *entry, const char *name)
{
    int i = 0;
    while (name[i] != '\0' && entry[i] == name[i])
        i++;
    return name[i] == '\0' && entry[i] == '=';
}

/* Does entry NAME=VALUE carry the same NAME as assignment "NAME=VALUE"? */
static int env_asg_match(const char *entry, const char *asg)
{
    int i = 0;
    while (asg[i] != '\0' && asg[i] != '=') {
        if (entry[i] != asg[i])
            return 0;
        i++;
    }
    return asg[i] == '=' && entry[i] == '=';
}

/* Put NAME=VALUE in the list.  An existing NAME is replaced in place. */
static void env_put(char **envp, int *np, const char *entry)
{
    int eq = -1;
    for (int k = 0; entry[k] != '\0'; k++) {
        if (entry[k] == '=') {
            eq = k;
            break;
        }
    }
    if (eq <= 0)
        return;
    char name[ENV_LINE];
    int nl = eq < ENV_LINE - 1 ? eq : ENV_LINE - 1;
    for (int k = 0; k < nl; k++)
        name[k] = entry[k];
    name[nl] = '\0';
    int slot = -1;
    for (int k = 0; k < *np; k++) {
        if (env_name_eq(envp[k], name)) {
            slot = k;
            break;
        }
    }
    if (slot < 0) {
        if (*np >= ENV_MAX)
            return;
        slot = (*np)++;
        envp[slot] = envbuf[slot];
    }
    int o = 0;
    while (entry[o] != '\0' && o < ENV_LINE - 1) {
        envbuf[slot][o] = entry[o];
        o++;
    }
    envbuf[slot][o] = '\0';
    envp[slot] = envbuf[slot];
}

/* Append the inherited environment, skipping names already assigned.  Scan
 * past ENV_MAX entries: the host or the kernel may hold more variables and
 * the assigned ones must win even when they came late. */
static void collect_env(char **envp, int *np, char (*asg)[ENV_LINE], int nasg)
{
    char line[ENV_LINE];
    for (int i = 0; i < ENV_SCAN && *np < ENV_MAX; i++) {
        long r = wc_getenv_at(i, line, ENV_LINE);
        if (r == -14 || r == -2)   /* ENOENT: end of the environment */
            break;
        if (r != 0)
            continue;              /* too long for one line: skip it */
        int skip = 0;
        for (int k = 0; k < nasg; k++) {
            if (env_asg_match(line, asg[k])) {
                skip = 1;
                break;
            }
        }
        if (!skip)
            env_put(envp, np, line);
    }
}

static const char *env_path(char **envp)
{
    for (int i = 0; envp[i] != NULL; i++) {
        const char *s = envp[i];
        if (s[0] == 'P' && s[1] == 'A' && s[2] == 'T' && s[3] == 'H' &&
            s[4] == '=')
            return s + 5;
    }
    return "/bin:/usr/bin";
}

static int run_command(int argc, char **argv, char **envp)
{
    const char *cmd = argv[0];
    char path[UT_PATH_MAX];
    /* A command with a slash is used as given. */
    for (int i = 0; cmd[i] != '\0'; i++) {
        if (cmd[i] == '/') {
            wc_exec(cmd, argc, argv, envp);
            ut_err2("env: cannot run '", cmd);
            return 127;
        }
    }
    char pbuf[160];
    const char *psrc = env_path(envp);
    int pn = 0;
    while (psrc[pn] != '\0' && pn < (int)sizeof pbuf - 1) {
        pbuf[pn] = psrc[pn];
        pn++;
    }
    pbuf[pn] = '\0';
    int start = 0;
    for (int i = 0; ; i++) {
        if (pbuf[i] == ':' || pbuf[i] == '\0') {
            char dir[UT_PATH_MAX];
            int n = 0;
            for (int k = start; k < i && n < (int)sizeof dir - 1; k++)
                dir[n++] = pbuf[k];
            dir[n] = '\0';
            if (n > 0) {
                ut_join(path, sizeof path, dir, cmd);
                if (ut_exists(path) && !ut_is_dir(path)) {
                    wc_exec(path, argc, argv, envp);
                }
            }
            if (pbuf[i] == '\0')
                break;
            start = i + 1;
        }
    }
    ut_err2("env: '", cmd);
    ut_err("env: No such file or directory\n");
    return 127;
}

void _start(int argc, char **argv)
{
    int ignore = 0;
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) { i++; break; }
        if (wc_streq(a, "-i") || wc_streq(a, "-") ||
            wc_streq(a, "--ignore-environment")) {
            ignore = 1;
            i++;
            continue;
        }
        break;
    }
    static char asgbuf[ENV_MAX][ENV_LINE];
    int nasg = 0;
    while (i < argc) {
        const char *a = argv[i];
        int eq = -1;
        for (int k = 0; a[k] != '\0'; k++) {
            if (a[k] == '=') {
                eq = k;
                break;
            }
        }
        if (eq <= 0)
            break;
        if (nasg < ENV_MAX) {
            const char *s = a;
            int o = 0;
            while (*s != '\0' && o < ENV_LINE - 1)
                asgbuf[nasg][o++] = *s++;
            asgbuf[nasg][o] = '\0';
            nasg++;
        }
        i++;
    }
    char *envp[ENV_MAX + 1];
    int nenv = 0;
    envp[0] = NULL;
    /* Assignments come first so they always fit in the 16-entry limit. */
    for (int k = 0; k < nasg; k++)
        env_put(envp, &nenv, asgbuf[k]);
    if (!ignore)
        collect_env(envp, &nenv, asgbuf, nasg);
    envp[nenv] = NULL;
    if (i < argc)
        wc_exit(run_command(argc - i, argv + i, envp));
    for (int k = 0; envp[k] != NULL; k++) {
        wc_write(STDOUT_FILENO, envp[k], wc_strlen(envp[k]));
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_exit(0);
}
