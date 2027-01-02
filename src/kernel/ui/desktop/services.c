/* WindClone — services au demarrage et superviseur PID 1 (0.1.902).
 *
 * Le shell bureau est le PID 1 logique (slot PROC_KERNEL).  Ce module donne
 * au demarrage le comportement SysV attendu :
 *   - materialise les liens /etc/rc.d/S<NN>NOM depuis les marques persistantes
 *     /var/lib/chkconfig/NOM (la table de liens du VFS ne survit pas au reboot) ;
 *   - execute les entrees /etc/rc.d/S* par ordre numerique, puis /etc/rc.local,
 *     via /bin/sh, avec journalisation serial et /var/log/services.log ;
 *   - supervise ensuite les lignes `respawn` de /etc/inittab depuis la boucle
 *     inactive : si le processus suivi meurt, il est relance.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "services.h"
#include "vfs.h"
#include "proc.h"
#include "serial.h"
#include "string.h"
#include "timer.h"

#define SVC_INIT_DIR "/etc/init.d"
#define SVC_RC_DIR   "/etc/rc.d"
#define SVC_STATE_DIR "/var/lib/chkconfig"
#define SVC_LOG_FILE "/var/log/services.log"
#define SVC_RC_MAX    24
#define SVC_RESP_MAX  8

static int boot_ran;
static int shutting_down;

static int svc_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return 0;
    while (src != NULL && src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    return i;
}

static int svc_append(char *dst, int cap, int n, const char *s)
{
    while (s != NULL && *s && n < cap - 1)
        dst[n++] = *s++;
    dst[n] = '\0';
    return n;
}

static int svc_append_num(char *dst, int cap, int n, unsigned v)
{
    char tmp[16];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < (int)sizeof tmp) {
        tmp[t++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (t > 0 && n < cap - 1)
        dst[n++] = tmp[--t];
    dst[n] = '\0';
    return n;
}

/* Serial line + append to /var/log/services.log. */
static void svc_log(const char *msg)
{
    serial_write("services: ");
    serial_write(msg);
    serial_write("\n");
    int64_t fd = vfs_open_flags(SVC_LOG_FILE,
                                WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
    if (fd >= 0) {
        vfs_write(fd, "services: ", 10);
        vfs_write(fd, msg, strlen(msg));
        vfs_write(fd, "\n", 1);
        vfs_close(fd);
    }
}

static int svc_read_file(const char *path, char *buf, int cap)
{
    if (cap < 2)
        return -1;
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return -1;
    int have = 0;
    while (have < cap - 1) {
        int64_t got = vfs_read(fd, buf + have, (uint64_t)(cap - 1 - have));
        if (got <= 0)
            break;
        have += (int)got;
    }
    vfs_close(fd);
    buf[have] = '\0';
    return have;
}

static int svc_exists(const char *path)
{
    return vfs_exists(path);
}

/* Run a shell command through /bin/sh -c and wait for it to finish. */
static int svc_run_wait(const char *cmd, int *code_out)
{
    if (code_out != NULL)
        *code_out = -1;
    const char *argv[4];
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = cmd;
    argv[3] = NULL;
    int pid = 0;
    if (proc_spawn_async("/bin/sh", 3, argv, &pid) != 0)
        return -1;
    unsigned long guard = 0;
    while (proc_pid_live(pid) && guard++ < 4000000UL)
        proc_sched_visit();
    if (proc_pid_live(pid)) {
        proc_kill_kernel(pid, "services timeout");
        return -1;
    }
    int code = 0;
    if (proc_exit_status(pid, &code) == 0 && code_out != NULL)
        *code_out = code;
    return 0;
}

static int rc_entry_matches(const char *entry, const char *name)
{
    if (entry[0] != 'S' && entry[0] != 'K')
        return 0;
    const char *p = entry + 1;
    if (*p < '0' || *p > '9')
        return 0;
    while (*p >= '0' && *p <= '9')
        p++;
    return strcmp(p, name) == 0;
}

static void rc_remove_links(const char *name)
{
    for (;;) {
        struct wc_dirent de;
        char path[160];
        int found = 0;
        for (uint64_t i = 0; ; i++) {
            if (vfs_readdir(SVC_RC_DIR, i, &de) != 0)
                break;
            if (de.name[0] == '.')
                continue;
            if (!rc_entry_matches(de.name, name))
                continue;
            int n = svc_copy(path, (int)sizeof path, SVC_RC_DIR "/");
            svc_append(path, (int)sizeof path, n, de.name);
            char target[160];
            if (vfs_readlink(path, target, sizeof target) >= 0) {
                if (vfs_remove(path) == 0)
                    found = 1;
            }
            break;
        }
        if (!found)
            break;
    }
}

/* Recreate the RAM symlinks from the persisted chkconfig markers. */
static void materialize_rc_links(void)
{
    (void)vfs_mkdir(SVC_RC_DIR);
    struct wc_dirent de;
    for (uint64_t i = 0; ; i++) {
        if (vfs_readdir(SVC_STATE_DIR, i, &de) != 0)
            break;
        if (de.name[0] == '.' || (de.flags & WC_ENTRY_DIR))
            continue;
        char name[64];
        int nl = svc_copy(name, (int)sizeof name, de.name);
        if (nl == 0 || nl >= 48)
            continue;
        char mpath[160];
        int n = svc_copy(mpath, (int)sizeof mpath, SVC_STATE_DIR "/");
        svc_append(mpath, (int)sizeof mpath, n, name);
        char mbuf[64];
        int got = svc_read_file(mpath, mbuf, (int)sizeof mbuf);
        if (got <= 0)
            continue;
        int on = (mbuf[0] == 'o' && mbuf[1] == 'n');
        int off = (mbuf[0] == 'o' && mbuf[1] == 'f' &&
                   mbuf[2] == 'f');
        if (!on && !off)
            continue;
        /* One marker owns one service: clear any previous S/K link first. */
        rc_remove_links(name);
        if (!on)
            continue;
        int prio = 50;
        const char *p = mbuf + 2;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p >= '0' && *p <= '9') {
            int v = 0;
            int any = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (*p - '0');
                p++;
                any = 1;
            }
            if (any && v >= 0 && v <= 99)
                prio = v;
        }
        char target[160];
        n = svc_copy(target, (int)sizeof target, SVC_INIT_DIR "/");
        svc_append(target, (int)sizeof target, n, name);
        if (!svc_exists(target))
            continue;
        char link[256];
        n = svc_copy(link, (int)sizeof link, SVC_RC_DIR "/S");
        svc_append(link, (int)sizeof link, n, "");
        /* Add the two-digit priority with bounded capacity: prio is 0..99. */
        n = (int)strlen(link);
        if (n + 2 < (int)sizeof link) {
            link[n++] = (char)('0' + (prio / 10));
            link[n++] = (char)('0' + (prio % 10));
            link[n] = '\0';
        }
        svc_append(link, (int)sizeof link, n, name);
        int64_t r = vfs_symlink(target, link);
        if (r < 0) {
            char line[160];
            int ln = svc_copy(line, (int)sizeof line, "rc.d link failed ");
            svc_append(line, (int)sizeof line, ln, name);
            svc_log(line);
        }
    }
}

struct rc_entry {
    int prio;
    char name[64];
    char path[160];
};

static int rc_parse_name(const char *entry, int *prio, const char **rest)
{
    if (entry[0] != 'S' || entry[1] < '0' || entry[1] > '9')
        return 0;
    const char *p = entry + 1;
    int v = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 3) {
        v = v * 10 + (*p - '0');
        p++;
        digits++;
    }
    if (digits == 0 || *p == '\0')
        return 0;
    *prio = v;
    *rest = p;
    return 1;
}

static void run_rc_dir(void)
{
    struct rc_entry list[SVC_RC_MAX];
    int count = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; ; i++) {
        if (vfs_readdir(SVC_RC_DIR, i, &de) != 0)
            break;
        if (de.name[0] == '.' || (de.flags & WC_ENTRY_DIR))
            continue;
        int prio = 0;
        const char *rest = NULL;
        if (!rc_parse_name(de.name, &prio, &rest))
            continue;
        if (count >= SVC_RC_MAX)
            break;
        char linkpath[160];
        int n = svc_copy(linkpath, (int)sizeof linkpath, SVC_RC_DIR "/");
        svc_append(linkpath, (int)sizeof linkpath, n, de.name);
        char target[160];
        const char *use = linkpath;
        int64_t rl = vfs_readlink(linkpath, target, sizeof target);
        if (rl > 0) {
            if (target[0] == '/') {
                use = target;
            } else {
                char joined[160];
                int jn = svc_copy(joined, (int)sizeof joined, SVC_RC_DIR "/");
                svc_append(joined, (int)sizeof joined, jn, target);
                svc_copy(target, (int)sizeof target, joined);
                use = target;
            }
        }
        struct rc_entry *e = &list[count++];
        e->prio = prio;
        svc_copy(e->name, (int)sizeof e->name, de.name);
        svc_copy(e->path, (int)sizeof e->path, use);
    }
    /* Insertion sort by numeric priority, then name. */
    for (int i = 1; i < count; i++) {
        struct rc_entry key = list[i];
        int j = i - 1;
        while (j >= 0) {
            int before = list[j].prio < key.prio ||
                         (list[j].prio == key.prio &&
                          strcmp(list[j].name, key.name) <= 0);
            if (before)
                break;
            list[j + 1] = list[j];
            j--;
        }
        list[j + 1] = key;
    }
    for (int i = 0; i < count; i++) {
        char line[160];
        int n = svc_copy(line, (int)sizeof line, "rc.d ");
        n = svc_append(line, (int)sizeof line, n, list[i].name);
        n = svc_append(line, (int)sizeof line, n, " start");
        svc_log(line);
        char cmd[256];
        int cn = svc_copy(cmd, (int)sizeof cmd, "/bin/sh ");
        svc_append(cmd, (int)sizeof cmd, cn, list[i].path);
        svc_append(cmd, (int)sizeof cmd, (int)strlen(cmd), " start");
        int code = -1;
        if (svc_run_wait(cmd, &code) != 0)
            code = -1;
        char res[160];
        n = svc_copy(res, (int)sizeof res, "rc.d ");
        n = svc_append(res, (int)sizeof res, n, list[i].name);
        n = svc_append(res, (int)sizeof res, n, " exit ");
        if (code < 0)
            svc_append(res, (int)sizeof res, n, "-1");
        else
            svc_append_num(res, (int)sizeof res, n, (unsigned)code);
        svc_log(res);
    }
}

void services_boot_run(void)
{
    if (boot_ran)
        return;
    boot_ran = 1;
    (void)vfs_mkdir(SVC_RC_DIR);
    materialize_rc_links();
    svc_log("boot rc.d");
    run_rc_dir();
    if (svc_exists("/etc/rc.local")) {
        svc_log("rc.local run");
        int code = -1;
        if (svc_run_wait("/bin/sh /etc/rc.local", &code) != 0)
            code = -1;
        char line[96];
        int n = svc_copy(line, (int)sizeof line, "rc.local exit ");
        if (code < 0)
            svc_append(line, (int)sizeof line, n, "-1");
        else
            svc_append_num(line, (int)sizeof line, n, (unsigned)code);
        svc_log(line);
    } else {
        svc_log("rc.local absent");
    }
}

/* ---- PID 1 supervisor for /etc/inittab respawn entries ----------------- */

struct resp_entry {
    char id[24];
    char cmd[160];
    int pid;
    int seen;
};

static struct resp_entry resp[SVC_RESP_MAX];
static int resp_count;
static uint64_t resp_next_tick;

static char *trim_line(char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
    return s;
}

static int respawn_launch(struct resp_entry *e)
{
    const char *argv[4];
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = e->cmd;
    argv[3] = NULL;
    int pid = 0;
    if (proc_spawn_async("/bin/sh", 3, argv, &pid) != 0) {
        char line[96];
        int n = svc_copy(line, (int)sizeof line, "respawn ");
        n = svc_append(line, (int)sizeof line, n, e->id);
        svc_append(line, (int)sizeof line, n, " failed");
        svc_log(line);
        return 0;
    }
    e->pid = pid;
    char line[128];
    int n = svc_copy(line, (int)sizeof line, "respawn ");
    n = svc_append(line, (int)sizeof line, n, e->id);
    n = svc_append(line, (int)sizeof line, n, " start pid ");
    svc_append_num(line, (int)sizeof line, n, (unsigned)pid);
    svc_log(line);
    return pid;
}

static void respawn_tick(void)
{
    char buf[2048];
    int got = svc_read_file("/etc/inittab", buf, (int)sizeof buf);
    if (got <= 0) {
        for (int i = 0; i < resp_count; i++) {
            resp[i].seen = 0;
            resp[i].pid = 0;
            resp[i].id[0] = '\0';
        }
        resp_count = 0;
        return;
    }
    for (int i = 0; i < resp_count; i++)
        resp[i].seen = 0;
    int pos = 0;
    while (pos < got) {
        int e = pos;
        while (e < got && buf[e] != '\n')
            e++;
        int len = e - pos;
        if (len > 0) {
            char line[256];
            if (len > (int)sizeof line - 1)
                len = (int)sizeof line - 1;
            for (int k = 0; k < len; k++)
                line[k] = buf[pos + k];
            line[len] = '\0';
            char *p = trim_line(line);
            if (*p != '\0' && *p != '#') {
                /* 4-field id:runlevels:action:command or 3-field id:action:command */
                char *c1 = p;
                while (*c1 && *c1 != ':') c1++;
                char *c2 = *c1 ? c1 + 1 : NULL;
                while (c2 && *c2 && *c2 != ':') c2++;
                char *c3 = (c2 && *c2) ? c2 + 1 : NULL;
                while (c3 && *c3 && *c3 != ':') c3++;
                if (c1 && *c1 && c2 && *c2) {
                    char *id = p;
                    char *action;
                    char *cmd;
                    if (c3 && *c3) {
                        *c1 = '\0';
                        *c2 = '\0';
                        *c3 = '\0';
                        action = c2 + 1;
                        cmd = c3 + 1;
                    } else {
                        *c1 = '\0';
                        *c2 = '\0';
                        action = c1 + 1;
                        cmd = c2 + 1;
                    }
                    id = trim_line(id);
                    action = trim_line(action);
                    cmd = trim_line(cmd);
                    if (strcmp(action, "respawn") == 0 && id[0] != '\0' &&
                        cmd[0] != '\0') {
                        int slot = -1;
                        for (int i = 0; i < resp_count; i++) {
                            if (strcmp(resp[i].id, id) == 0) {
                                slot = i;
                                break;
                            }
                        }
                        if (slot < 0 && resp_count < SVC_RESP_MAX) {
                            slot = resp_count++;
                            svc_copy(resp[slot].id, (int)sizeof resp[slot].id, id);
                            svc_copy(resp[slot].cmd, (int)sizeof resp[slot].cmd, cmd);
                            resp[slot].pid = 0;
                        }
                        if (slot >= 0) {
                            struct resp_entry *r = &resp[slot];
                            r->seen = 1;
                            /* Keep the command fresh from the file. */
                            svc_copy(r->cmd, (int)sizeof r->cmd, cmd);
                            if (r->pid > 0 && !proc_pid_live(r->pid)) {
                                char dl[96];
                                int n = svc_copy(dl, (int)sizeof dl, "respawn ");
                                n = svc_append(dl, (int)sizeof dl, n, r->id);
                                n = svc_append(dl, (int)sizeof dl, n, " died");
                                svc_log(dl);
                                r->pid = 0;
                            }
                            if (r->pid == 0)
                                respawn_launch(r);
                        }
                    }
                }
            }
        }
        pos = (e < got) ? e + 1 : got;
    }
    /* Forget entries removed from /etc/inittab; leave their process alone
     * (the user asked for it to go away), just stop supervising it. */
    for (int i = 0; i < resp_count; i++) {
        if (!resp[i].seen) {
            resp[i].pid = 0;
            resp[i].id[0] = '\0';
        }
    }
}

void services_supervise(void)
{
    if (shutting_down)
        return;
    uint64_t t = timer_ticks();
    if (t < resp_next_tick)
        return;
    resp_next_tick = t + 50;   /* every 0.5 s */
    respawn_tick();
}

void services_shutdown(void)
{
    if (shutting_down)
        return;
    shutting_down = 1;
    svc_log("shutdown start");
    for (int i = 0; i < resp_count; i++) {
        if (resp[i].pid > 0) {
            proc_kill_kernel(resp[i].pid, "shutdown");
            resp[i].pid = 0;
        }
    }
    if (svc_exists("/etc/rc.shutdown")) {
        svc_log("rc.shutdown run");
        int code = -1;
        if (svc_run_wait("/bin/sh /etc/rc.shutdown", &code) != 0)
            code = -1;
        char line[96];
        int n = svc_copy(line, (int)sizeof line, "rc.shutdown exit ");
        if (code < 0)
            svc_append(line, (int)sizeof line, n, "-1");
        else
            svc_append_num(line, (int)sizeof line, n, (unsigned)code);
        svc_log(line);
    } else {
        svc_log("rc.shutdown absent");
    }
    svc_log("shutdown done");
}
