/* WindClone — /bin/chkconfig: enable/disable SysV services (0.1.902).
 *
 *   chkconfig NOM on|off
 *
 * `on` creates the symlink /etc/rc.d/S<NN>NOM -> /etc/init.d/NOM and records
 * the choice in /var/lib/chkconfig/NOM (regular file, persisted on the data
 * disk; the VFS link table is RAM-only).  `off` removes the /etc/rc.d link
 * and records off.  The init script itself is never modified.  NN comes from
 * an optional header line `# chkconfig: 2345 20 80` (start priority 20) or
 * `# priority: 20`, default 50.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"

#define SVC_INIT_DIR "/etc/init.d"
#define SVC_RC_DIR   "/etc/rc.d"
#define SVC_STATE_DIR "/var/lib/chkconfig"

static void say(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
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

static void build_path(char *out, int cap, const char *a, const char *b,
                       const char *c)
{
    int n = 0;
    const char *parts[3] = { a, b, c };
    for (int p = 0; p < 3; p++) {
        if (parts[p] == NULL)
            continue;
        for (int i = 0; parts[p][i] && n < cap - 1; i++)
            out[n++] = parts[p][i];
    }
    out[n] = '\0';
}

static int parse_prio_token(const char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    int any = 0;
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
        any = 1;
        if (v > 99)
            return -1;
    }
    return any ? v : -1;
}

static int script_priority(const char *path)
{
    char buf[1024];
    long n = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 50;
    buf[n] = '\0';
    int i = 0;
    while (i < n) {
        int j = i;
        while (j < n && buf[j] != '\n')
            j++;
        int a = i, b = j;
        while (a < b && (buf[a] == ' ' || buf[a] == '\t'))
            a++;
        while (b > a && (buf[b - 1] == ' ' || buf[b - 1] == '\t' || buf[b - 1] == '\r'))
            b--;
        if (a < b && buf[a] == '#') {
            const char *p = buf + a + 1;
            const char *end = buf + b;
            while (p < end && (*p == ' ' || *p == '\t'))
                p++;
            const char *key = "chkconfig:";
            int k = 0;
            while (key[k] && p + k < end && p[k] == key[k]) k++;
            if (key[k] == '\0' && p + k <= end) {
                p += k;
                /* skip runlevels token */
                while (p < end && (*p == ' ' || *p == '\t')) p++;
                while (p < end && *p != ' ' && *p != '\t') p++;
                char tmp[16];
                int t = 0;
                while (p < end && (*p == ' ' || *p == '\t')) p++;
                while (p < end && *p >= '0' && *p <= '9' && t < 15)
                    tmp[t++] = *p++;
                tmp[t] = '\0';
                int v = parse_prio_token(tmp);
                if (v >= 0 && v <= 99)
                    return v;
            }
            key = "priority:";
            k = 0;
            while (key[k] && p + k < end && p[k] == key[k]) k++;
            if (key[k] == '\0' && p + k <= end) {
                p += k;
                int v = parse_prio_token(p);
                if (v >= 0 && v <= 99)
                    return v;
            }
        }
        i = (j < n) ? j + 1 : n;
    }
    return 50;
}

/* S<digits>NAME or K<digits>NAME belongs to NAME. */
static int rc_entry_matches(const char *entry, const char *name)
{
    if (entry[0] != 'S' && entry[0] != 'K')
        return 0;
    const char *p = entry + 1;
    if (*p < '0' || *p > '9')
        return 0;
    while (*p >= '0' && *p <= '9')
        p++;
    return wc_streq(p, name);
}

static void rc_remove_links(const char *name)
{
    for (;;) {
        struct wc_dirent de;
        char path[UT_PATH_MAX];
        int found = 0;
        for (unsigned long i = 0; ; i++) {
            if (wc_readdir(SVC_RC_DIR, i, &de) != 0)
                break;
            unsigned long l = wc_strnlen(de.name, sizeof de.name);
            if (l == 0 || de.name[0] == '.')
                continue;
            char ent[WC_NAME_MAX + 1];
            unsigned long c = l < WC_NAME_MAX ? l : WC_NAME_MAX;
            for (unsigned long k = 0; k < c; k++) ent[k] = de.name[k];
            ent[c] = '\0';
            if (!rc_entry_matches(ent, name))
                continue;
            build_path(path, (int)sizeof path, SVC_RC_DIR "/", ent, NULL);
            if (wc_unlink(path) == 0)
                found = 1;
            break;
        }
        if (!found)
            break;
    }
}

static int write_state(const char *name, int on, int prio)
{
    if (ut_mkdir_p(SVC_STATE_DIR) != 0)
        return -1;
    char path[UT_PATH_MAX];
    build_path(path, (int)sizeof path, SVC_STATE_DIR "/", name, NULL);
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return -1;
    if (on) {
        char buf[32];
        int n = 0;
        buf[n++] = 'o';
        buf[n++] = 'n';
        buf[n++] = ' ';
        buf[n++] = (char)('0' + (prio / 10));
        buf[n++] = (char)('0' + (prio % 10));
        buf[n++] = '\n';
        ut_write_all(fd, buf, n);
    } else {
        ut_write_all(fd, "off\n", 4);
    }
    wc_close(fd);
    wc_disk_sync();
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc != 3) {
        ut_err("usage: chkconfig NOM on|off\n");
        wc_exit(2);
    }
    const char *name = argv[1];
    const char *mode = argv[2];
    int on;
    if (wc_streq(mode, "on")) on = 1;
    else if (wc_streq(mode, "off")) on = 0;
    else {
        ut_err3("chkconfig: ", mode, ": expected on or off");
        wc_exit(2);
    }
    if (!svc_name_ok(name)) {
        ut_err3("chkconfig: ", name, ": invalid service name");
        wc_exit(2);
    }
    char script[UT_PATH_MAX];
    build_path(script, (int)sizeof script, SVC_INIT_DIR "/", name, NULL);
    struct wc_stat st;
    if (wc_stat(script, &st) < 0 || ut_is_dir(script)) {
        ut_err3("chkconfig: ", name, ": no such init script");
        wc_exit(1);
    }
    if (ut_mkdir_p(SVC_RC_DIR) != 0)
        ut_err("chkconfig: cannot create " SVC_RC_DIR "\n");

    int prio = on ? script_priority(script) : 0;
    rc_remove_links(name);
    if (on) {
        char linkname[96];
        int n = 0;
        const char *pre = "S";
        while (pre[n]) { linkname[n] = pre[n]; n++; }
        linkname[n++] = (char)('0' + (prio / 10));
        linkname[n++] = (char)('0' + (prio % 10));
        for (int i = 0; name[i] && n < (int)sizeof linkname - 1; i++)
            linkname[n++] = name[i];
        linkname[n] = '\0';
        char linkpath[UT_PATH_MAX];
        build_path(linkpath, (int)sizeof linkpath, SVC_RC_DIR "/", linkname, NULL);
        long r = wc_symlink(script, linkpath);
        if (r != 0) {
            ut_err3("chkconfig: ", name, ": cannot create link");
            wc_exit(1);
        }
        if (write_state(name, 1, prio) != 0) {
            ut_err3("chkconfig: ", name, ": cannot save state");
            wc_exit(1);
        }
        say("chkconfig: ");
        say(name);
        say(" on (");
        say(linkname);
        say(")\n");
    } else {
        if (write_state(name, 0, 0) != 0) {
            ut_err3("chkconfig: ", name, ": cannot save state");
            wc_exit(1);
        }
        say("chkconfig: ");
        say(name);
        say(" off\n");
    }
    wc_exit(0);
}
