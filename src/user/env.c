/* WindClone — /bin/env: print the environment or run a command with changes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

#define ENV_MAX 16
#define ENV_LINE 158
static char envbuf[ENV_MAX][ENV_LINE];

static int collect_env(char **envp)
{
    int n = 0;
    for (int i = 0; i < ENV_MAX; i++) {
        long r = wc_getenv_at(i, envbuf[n], ENV_LINE);
        if (r == -14 || r == -2)   /* ENOENT: end of the environment */
            break;
        if (r != 0)
            continue;              /* too long for one line: skip it */
        envp[n] = envbuf[n];
        n++;
    }
    envp[n] = NULL;
    return n;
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
        char name[32];
        int n = 0;
        for (int k = 0; k < eq && n < (int)sizeof name - 1; k++)
            name[n++] = a[k];
        name[n] = '\0';
        if (wc_setenv(name, a + eq + 1) != 0) {
            ut_err2("env: cannot set '", name);
            wc_exit(1);
        }
        if (ignore) {
            if (nasg < ENV_MAX) {
                const char *s = a;
                int o = 0;
                while (*s != '\0' && o < ENV_LINE - 1)
                    asgbuf[nasg][o++] = *s++;
                asgbuf[nasg][o] = '\0';
                nasg++;
            }
        }
        i++;
    }
    char *envp[ENV_MAX + 1];
    if (ignore) {
        for (int k = 0; k < nasg; k++)
            envp[k] = asgbuf[k];
        envp[nasg] = NULL;
    } else {
        collect_env(envp);
    }
    if (i < argc)
        wc_exit(run_command(argc - i, argv + i, envp));
    for (int k = 0; envp[k] != NULL; k++) {
        wc_write(STDOUT_FILENO, envp[k], wc_strlen(envp[k]));
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_exit(0);
}
