/* WindClone — /bin/service: SysV service control (0.1.902).
 *
 *   service NOM start|stop|restart|status
 *   service --status-all
 *
 * Runs the real shell script /etc/init.d/NOM through /bin/sh with start/stop
 * as $1.  `status` reads /var/run/NOM.pid (or /run/NOM.pid), checks the pid
 * against the live process table and returns 0 when running, 3 when stopped.
 * If no pid file names a live process, a live process whose command line
 * names /etc/init.d/NOM is also accepted.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "proc_view.h"

#define SVC_INIT_DIR "/etc/init.d"

static void say(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void say2(const char *a, const char *b)
{
    say(a);
    say(b);
}

static void say_num(const char *a, unsigned long v, const char *b)
{
    say(a);
    wc_put_dec(STDOUT_FILENO, v);
    say(b);
}

static int svc_name_ok(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return 0;
    for (int i = 0; s[i]; i++) {
        char c = s[i];
        if (c == '/' || c == '\\' || c == '.' || c == ' ' || c == '\t' ||
            c == '\n' || c == '\r')
            return 0;
    }
    return wc_strlen(s) < 48;
}

static void svc_path(char *out, int cap, const char *dir, const char *suffix,
                     const char *name)
{
    int n = 0;
    for (int i = 0; dir[i] && n < cap - 1; i++) out[n++] = dir[i];
    for (int i = 0; name[i] && n < cap - 1; i++) out[n++] = name[i];
    for (int i = 0; suffix[i] && n < cap - 1; i++) out[n++] = suffix[i];
    out[n] = '\0';
}

static int table_live(long pid)
{
    if (pid <= 0)
        return 0;
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0)
        return 0;
    for (long i = 0; i < n; i++) {
        if (list[i].pid != (int32_t)pid)
            continue;
        /* 1 READY, 2 RUNNING, 4 BLOCKED/SLEEPING; 3 EXITED is dead. */
        return list[i].state == 1 || list[i].state == 2 || list[i].state == 4;
    }
    return 0;
}

static int read_pid_file(const char *path, long *out)
{
    char buf[64];
    long n = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    const char *p = buf;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    long v = 0;
    int any = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
        any = 1;
        if (v > 100000000L)
            return 0;
    }
    if (!any || v <= 0)
        return 0;
    *out = v;
    return 1;
}

static int pid_file_for(const char *name, char *path, int cap, long *pid)
{
    static const char *dirs[] = { "/var/run/", "/run/" };
    for (unsigned d = 0; d < sizeof dirs / sizeof dirs[0]; d++) {
        svc_path(path, cap, dirs[d], ".pid", name);
        if (read_pid_file(path, pid))
            return 1;
    }
    return 0;
}

static int cmd_contains_svc(const char *cmd, const char *name)
{
    const char *pre = "/etc/init.d/";
    for (int i = 0; cmd[i]; i++) {
        int k = 0;
        while (pre[k] && cmd[i + k] == pre[k]) k++;
        if (pre[k] != '\0')
            continue;
        int j = 0;
        while (name[j] && cmd[i + k + j] == name[j]) j++;
        if (name[j] != '\0')
            continue;
        char end = cmd[i + k + j];
        if (end == '\0' || end == ' ' || end == '\t' || end == '\r' || end == '\n')
            return 1;
    }
    return 0;
}

/* Return the live pid of the service, or 0 when it is stopped. */
static long svc_live_pid(const char *name)
{
    char path[UT_PATH_MAX];
    long pid = 0;
    if (pid_file_for(name, path, (int)sizeof path, &pid))
        return table_live(pid) ? pid : 0;

    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0)
        return 0;
    for (long i = 0; i < n; i++) {
        if (!(list[i].state == 1 || list[i].state == 2 || list[i].state == 4))
            continue;
        char cmd[96];
        pv_cmdline(list[i].pid, list[i].name, cmd, (int)sizeof cmd);
        if (cmd_contains_svc(cmd, name))
            return list[i].pid;
    }
    return 0;
}

static int run_script(const char *name, const char *action, int *rc_out)
{
    char script[UT_PATH_MAX];
    svc_path(script, (int)sizeof script, SVC_INIT_DIR "/", "", name);
    struct wc_stat st;
    if (wc_stat(script, &st) < 0 || ut_is_dir(script)) {
        ut_err3("service: ", name, ": no such init script");
        if (rc_out) *rc_out = 1;
        return -1;
    }
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = script;
    av[2] = (char *)action;
    av[3] = NULL;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid < 0) {
        ut_err3("service: ", name, ": cannot run init script");
        if (rc_out) *rc_out = 127;
        return -1;
    }
    int code = 0;
    long r;
    do {
        r = wc_waitpid(pid, &code, 0);
    } while (r == WC_EAGAIN);
    int rc = (r < 0) ? 127 : (code < 0 ? 128 + (-code) : (code & 0xFF));
    if (rc_out) *rc_out = rc;
    return 0;
}

static void remove_pid_files(const char *name)
{
    char path[UT_PATH_MAX];
    static const char *dirs[] = { "/var/run/", "/run/" };
    for (unsigned d = 0; d < sizeof dirs / sizeof dirs[0]; d++) {
        svc_path(path, (int)sizeof path, dirs[d], ".pid", name);
        wc_unlink(path);
    }
}

static int do_start(const char *name, int announce)
{
    long pid = svc_live_pid(name);
    if (pid > 0) {
        if (announce) {
            say2("service: ", name);
            say_num(" already running (pid ", (unsigned long)pid, ")\n");
        }
        return 0;
    }
    if (announce) say2("service: starting ", name), say("\n");
    int rc = 0;
    if (run_script(name, "start", &rc) < 0)
        return rc;
    if (announce && rc == 0) {
        long np = svc_live_pid(name);
        say2("service: ", name);
        if (np > 0)
            say_num(" started (pid ", (unsigned long)np, ")\n");
        else
            say(" start returned 0\n");
    }
    return rc;
}

static int do_stop(const char *name)
{
    long pid = svc_live_pid(name);
    if (pid <= 0) {
        remove_pid_files(name);
        say2("service: ", name), say(" is not running\n");
        return 0;
    }
    say2("service: stopping ", name), say("\n");
    int rc = 0;
    (void)run_script(name, "stop", &rc);
    /* The script is expected to kill its process.  If it did not, make the
     * stop real here rather than claiming success while the pid stays live. */
    long left = svc_live_pid(name);
    if (left > 0) {
        (void)wc_kill(left, 9);
        wc_sleep(20);
        left = svc_live_pid(name);
    }
    remove_pid_files(name);
    if (left > 0) {
        ut_err3("service: ", name, ": process still alive after stop");
        return 1;
    }
    if (rc != 0)
        return rc;
    say2("service: ", name), say(" stopped\n");
    return 0;
}

static int do_status(const char *name)
{
    long pid = svc_live_pid(name);
    if (pid > 0) {
        say2(name, " is running (pid ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)pid);
        say(")\n");
        return 0;
    }
    say2(name, " is stopped\n");
    return 3;
}

static int do_status_all(void)
{
    char names[32][48];
    int count = 0;
    struct wc_dirent de;
    for (unsigned long i = 0; ; i++) {
        if (wc_readdir(SVC_INIT_DIR, i, &de) != 0)
            break;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || de.name[0] == '.' || l >= 48)
            continue;
        if (de.flags & WC_ENTRY_DIR)
            continue;
        if (count >= 32)
            break;
        for (unsigned long k = 0; k <= l; k++)
            names[count][k] = de.name[k];
        count++;
    }
    /* Sort names so the output is stable across filesystems. */
    for (int i = 1; i < count; i++) {
        char key[48];
        for (int k = 0; k < 48; k++) key[k] = names[i][k];
        int j = i - 1;
        while (j >= 0) {
            int c = 0, k = 0;
            while (key[k] && names[j][k] && key[k] == names[j][k]) k++;
            c = (unsigned char)key[k] - (unsigned char)names[j][k];
            if (c >= 0)
                break;
            for (int m = 0; m < 48; m++) names[j + 1][m] = names[j][m];
            j--;
        }
        for (int m = 0; m < 48; m++) names[j + 1][m] = key[m];
    }
    for (int i = 0; i < count; i++) {
        long pid = svc_live_pid(names[i]);
        say(pid > 0 ? " [ + ]  " : " [ - ]  ");
        say(names[i]);
        say("\n");
    }
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        ut_err("usage: service NOM start|stop|restart|status | service --status-all\n");
        wc_exit(2);
    }
    if (wc_streq(argv[1], "--status-all")) {
        if (argc != 2) {
            ut_err("service: --status-all takes no argument\n");
            wc_exit(2);
        }
        wc_exit(do_status_all());
    }
    if (argc != 3) {
        ut_err("usage: service NOM start|stop|restart|status\n");
        wc_exit(2);
    }
    const char *name = argv[1];
    const char *action = argv[2];
    if (!svc_name_ok(name)) {
        ut_err3("service: ", name, ": invalid service name");
        wc_exit(2);
    }
    char script_path[UT_PATH_MAX];
    svc_path(script_path, (int)sizeof script_path, SVC_INIT_DIR "/", "", name);
    struct wc_stat sst;
    if (wc_stat(script_path, &sst) < 0 || ut_is_dir(script_path)) {
        ut_err3("service: ", name, ": no such init script");
        wc_exit(1);
    }
    if (wc_streq(action, "start")) {
        wc_exit(do_start(name, 1));
    } else if (wc_streq(action, "stop")) {
        wc_exit(do_stop(name));
    } else if (wc_streq(action, "restart")) {
        int rc = do_stop(name);
        if (rc != 0)
            wc_exit(rc);
        wc_exit(do_start(name, 1));
    } else if (wc_streq(action, "status")) {
        wc_exit(do_status(name));
    }
    ut_err3("service: ", action, ": unknown action");
    wc_exit(2);
}
