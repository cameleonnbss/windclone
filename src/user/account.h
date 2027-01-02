/* WindClone — helpers shared by su, sudo, passwd, useradd, login and id.
 *
 * Accounts live directly in the tmpfs copies of /etc/passwd, /etc/group,
 * /etc/shadow and /etc/sudoers that the kernel seeds at boot.  The files are
 * editable by root (and by setuid helpers such as passwd/sudo) and the disk
 * store persists them across reboots.  Shadow entries use the standard
 * name:$ws1$<salt>$<sha256(salt:password)>:0:0:99999:7::: format.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ACCOUNT_H
#define WINDCLONE_ACCOUNT_H

#include "utools.h"
#include "passwd_core.h"
#include "wcpkg_core.h"

#define ACCOUNT_ENV_MAX 16
#define ACCOUNT_ENV_LINE 160

#define ACCOUNT_PASSWD   "/etc/passwd"
#define ACCOUNT_GROUP    "/etc/group"
#define ACCOUNT_SHADOW   "/etc/shadow"
#define ACCOUNT_SUDOERS  "/etc/sudoers"
#define ACCOUNT_BUF_MAX  4096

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

static inline long account_read_users(char *buf, int cap)
{
    return account_read(ACCOUNT_PASSWD, buf, cap);
}

static inline long account_read_groups(char *buf, int cap)
{
    return account_read(ACCOUNT_GROUP, buf, cap);
}

static inline long account_read_sudoers(char *buf, int cap)
{
    return account_read(ACCOUNT_SUDOERS, buf, cap);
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

/* --- /etc database maintenance ------------------------------------------ */

static inline int account_line_key(const char *line, const char *key)
{
    int i = 0;
    while (key[i] && line[i] == key[i])
        i++;
    return key[i] == '\0' && (line[i] == ':' || line[i] == '\0' ||
                              line[i] == '\n' || line[i] == '\r');
}

/* Rewrite an /etc database file, replacing the line whose key field is `key`
 * (or dropping it when newline is NULL) and appending `newline` when it is
 * not already present.  Other lines keep their order. */
static inline int account_overlay_put(const char *path, const char *key,
                                      const char *newline, unsigned mode)
{
    static char old[ACCOUNT_BUF_MAX];
    static char out[ACCOUNT_BUF_MAX];
    long oldn = ut_read_file(path, old, (int)sizeof old - 1);
    if (oldn < 0)
        oldn = 0;
    old[oldn] = '\0';
    long o = 0;
    long p = 0;
    int replaced = 0;
    while (p < oldn) {
        long e = p;
        while (e < oldn && old[e] != '\n')
            e++;
        long ll = e - p;
        int match = key != NULL && account_line_key(old + p, key);
        if (match) {
            if (newline != NULL && newline[0] != '\0' && !replaced) {
                long nl = (long)wc_strlen(newline);
                if (o + nl + 1 < (long)sizeof out) {
                    for (long k = 0; k < nl; k++)
                        out[o++] = newline[k];
                    out[o++] = '\n';
                    replaced = 1;
                }
            }
        } else if (ll > 0) {
            if (o + ll + 1 >= (long)sizeof out)
                break;
            for (long k = 0; k < ll; k++)
                out[o++] = old[p + k];
            out[o++] = '\n';
        }
        p = (e < oldn) ? e + 1 : oldn;
    }
    if (newline != NULL && newline[0] != '\0' && !replaced) {
        long nl = (long)wc_strlen(newline);
        if (o + nl + 1 < (long)sizeof out) {
            for (long k = 0; k < nl; k++)
                out[o++] = newline[k];
            out[o++] = '\n';
        }
    }
    out[o] = '\0';
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return -1;
    int wr = ut_write_all(fd, out, (int)o);
    wc_close(fd);
    (void)wc_chmod(path, (long)mode);
    return wr == 0 ? 0 : -1;
}

static inline int account_overlay_remove(const char *path, const char *key)
{
    return account_overlay_put(path, key, NULL, 0644);
}

static inline int account_append_user(const struct wp_user *u, char gecos)
{
    (void)gecos;
    char line[256];
    size_t o = 0;
    o = wp_app(line, o, sizeof line, u->name);
    o = wp_app(line, o, sizeof line, ":x:");
    o = wp_app_u32(line, o, sizeof line, u->uid);
    o = wp_app(line, o, sizeof line, ":");
    o = wp_app_u32(line, o, sizeof line, u->gid);
    o = wp_app(line, o, sizeof line, "::"); /* empty GECOS field */
    o = wp_app(line, o, sizeof line, u->dir);
    o = wp_app(line, o, sizeof line, ":");
    o = wp_app(line, o, sizeof line, u->shell);
    line[o] = '\0';
    return account_overlay_put(ACCOUNT_PASSWD, u->name, line, 0644);
}

static inline int account_group_line(char *line, int cap, const char *name,
                                     uint32_t gid, const char *members)
{
    size_t o = 0;
    o = wp_app(line, o, (size_t)cap, name);
    o = wp_app(line, o, (size_t)cap, ":x:");
    o = wp_app_u32(line, o, (size_t)cap, gid);
    o = wp_app(line, o, (size_t)cap, ":");
    o = wp_app(line, o, (size_t)cap, members ? members : "");
    line[o] = '\0';
    return (int)o;
}

static inline int account_append_group(const char *name, uint32_t gid,
                                       const char *members)
{
    char line[256];
    account_group_line(line, (int)sizeof line, name, gid, members);
    return account_overlay_put(ACCOUNT_GROUP, name, line, 0644);
}

static inline int account_append_group_name(const char *name, uint32_t gid)
{
    return account_append_group(name, gid, "");
}

/* --- group membership --------------------------------------------------- */

static inline int account_member_has(const char *members, const char *user)
{
    if (members == NULL || user == NULL || user[0] == '\0')
        return 0;
    int k = 0;
    while (members[k]) {
        int s = k;
        while (members[k] && members[k] != ',')
            k++;
        int len = k - s;
        if (len > 0 && (int)wc_strlen(user) == len) {
            int same = 1;
            for (int q = 0; q < len; q++)
                if (members[s + q] != user[q])
                    same = 0;
            if (same)
                return 1;
        }
        if (members[k] == ',')
            k++;
    }
    return 0;
}

static inline int account_member_add(char *members, int cap, const char *user)
{
    if (account_member_has(members, user))
        return 1;
    int o = (int)wc_strlen(members);
    int ul = (int)wc_strlen(user);
    if (o + (o > 0 ? 1 : 0) + ul + 1 > cap)
        return 0;
    if (o > 0)
        members[o++] = ',';
    for (int k = 0; k < ul; k++)
        members[o++] = user[k];
    members[o] = '\0';
    return 1;
}

static inline int account_member_remove(char *members, int cap, const char *user)
{
    char out[WP_MEMBERS_MAX];
    int o = 0, removed = 0;
    int ul = (int)wc_strlen(user);
    int k = 0;
    while (members[k]) {
        int s = k;
        while (members[k] && members[k] != ',')
            k++;
        int len = k - s;
        int same = len == ul;
        for (int q = 0; same && q < len; q++)
            if (members[s + q] != user[q])
                same = 0;
        if (same) {
            removed = 1;
        } else if (len > 0) {
            if (o + (o > 0 ? 1 : 0) + len + 1 > cap)
                return 0;
            if (o > 0)
                out[o++] = ',';
            for (int q = 0; q < len; q++)
                out[o++] = members[s + q];
        }
        if (members[k] == ',')
            k++;
    }
    out[o] = '\0';
    for (int q = 0; q <= o; q++)
        members[q] = out[q];
    return removed;
}

/* Append `user` to the member list of group `gname`. */
static inline int account_add_user_to_group(const char *user, const char *gname)
{
    static char grb[ACCOUNT_BUF_MAX];
    account_read_groups(grb, (int)sizeof grb);
    struct wp_group g;
    if (!wp_find_group_name(grb, gname, &g))
        return -1;
    char members[WP_MEMBERS_MAX];
    int ml = (int)wc_strlen(g.members);
    if (ml >= (int)sizeof members)
        ml = (int)sizeof members - 1;
    for (int k = 0; k < ml; k++)
        members[k] = g.members[k];
    members[ml] = '\0';
    if (!account_member_add(members, (int)sizeof members, user))
        return -2;
    return account_append_group(g.name, g.gid, members);
}

static inline int account_remove_user_from_group(const char *user, const char *gname)
{
    static char grb[ACCOUNT_BUF_MAX];
    account_read_groups(grb, (int)sizeof grb);
    struct wp_group g;
    if (!wp_find_group_name(grb, gname, &g))
        return -1;
    char members[WP_MEMBERS_MAX];
    int ml = (int)wc_strlen(g.members);
    if (ml >= (int)sizeof members)
        ml = (int)sizeof members - 1;
    for (int k = 0; k < ml; k++)
        members[k] = g.members[k];
    members[ml] = '\0';
    if (!account_member_remove(members, (int)sizeof members, user))
        return 0;
    return account_append_group(g.name, g.gid, members);
}

/* Remove `user` from every group's member list. */
static inline int account_remove_user_groups(const char *user)
{
    static char grb[ACCOUNT_BUF_MAX];
    account_read_groups(grb, (int)sizeof grb);
    long p = 0;
    long gn = (long)wc_strlen(grb);
    while (p < gn) {
        long e = p;
        while (e < gn && grb[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll > 0 && grb[p + ll - 1] == '\r')
            ll--;
        if (ll > 0 && ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = grb[p + k];
            line[ll] = '\0';
            struct wp_group g;
            if (wp_parse_group(line, &g) && account_member_has(g.members, user)) {
                char members[WP_MEMBERS_MAX];
                int ml = (int)wc_strlen(g.members);
                if (ml >= (int)sizeof members)
                    ml = (int)sizeof members - 1;
                for (int k = 0; k < ml; k++)
                    members[k] = g.members[k];
                members[ml] = '\0';
                account_member_remove(members, (int)sizeof members, user);
                if (account_append_group(g.name, g.gid, members) != 0)
                    return -1;
            }
        }
        p = (e < gn) ? e + 1 : gn;
    }
    return 0;
}

static inline int account_in_group(const char *user, const char *gname)
{
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    struct wp_user u;
    struct wp_group g;
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);
    if (!wp_find_user_name(pwb, user, &u))
        return 0;
    if (!wp_find_group_name(grb, gname, &g))
        return 0;
    if (u.gid == g.gid)
        return 1;
    return account_member_has(g.members, user);
}

/* --- passwords ---------------------------------------------------------- */

static inline int account_shadow_parse(const char *buf, long n,
                                       const char *name, char *hash, int hcap,
                                       char *salt, int scap)
{
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        long ll = e - p;
        if (ll > 0 && buf[p + ll - 1] == '\r')
            ll--;
        char line[256];
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = buf[p + k];
            line[ll] = '\0';
            char f0[64], f1[160], f2[64];
            f0[0] = f1[0] = f2[0] = '\0';
            int fi = 0, fo = 0;
            for (long k = 0; k <= ll; k++) {
                char c = line[k];
                if (c == ':' || c == '\0') {
                    if (fi == 0) f0[fo] = '\0';
                    else if (fi == 1) f1[fo] = '\0';
                    else if (fi == 2) f2[fo] = '\0';
                    fi++;
                    fo = 0;
                    if (c == '\0')
                        break;
                    continue;
                }
                if (fi == 0 && fo < (int)sizeof f0 - 1) f0[fo++] = c;
                else if (fi == 1 && fo < (int)sizeof f1 - 1) f1[fo++] = c;
                else if (fi == 2 && fo < (int)sizeof f2 - 1) f2[fo++] = c;
            }
            if (wp_streq_(f0, name)) {
                if (hash != NULL && hcap > 0) {
                    int k = 0;
                    for (; f1[k] && k + 1 < hcap; k++)
                        hash[k] = f1[k];
                    hash[k] = '\0';
                }
                if (salt != NULL && scap > 0) {
                    salt[0] = '\0';
                    if (f1[0] == '$' && f1[1] == 'w' && f1[2] == 's' &&
                        f1[3] == '1' && f1[4] == '$') {
                        int k = 5, so = 0;
                        while (f1[k] && f1[k] != '$' && so + 1 < scap)
                            salt[so++] = f1[k++];
                        salt[so] = '\0';
                    } else {
                        int k = 0;
                        for (; f2[k] && k + 1 < scap; k++)
                            salt[k] = f2[k];
                        salt[k] = '\0';
                    }
                }
                return 1;
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

static inline int account_shadow_get(const char *name, char *hash, int hcap,
                                     char *salt, int scap)
{
    static char buf[ACCOUNT_BUF_MAX];
    long n = ut_read_file(ACCOUNT_SHADOW, buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    return account_shadow_parse(buf, n, name, hash, hcap, salt, scap);
}

static inline void account_hash_password(const char *salt, const char *password,
                                         char out[WCPKG_SHA_HEX])
{
    char joined[160];
    int o = 0;
    for (const char *s = salt; *s && o < (int)sizeof joined - 2; s++)
        joined[o++] = *s;
    joined[o++] = ':';
    for (const char *s = password; *s && o < (int)sizeof joined - 1; s++)
        joined[o++] = *s;
    joined[o] = '\0';
    wcpkg_sha256_hex(joined, (size_t)o, out);
}

/* Set (or with password == NULL, remove) the shadow entry for `name`.
 * lock != 0 stores a locked hash (`!`); no new password check passes. */
static inline int account_shadow_set(const char *name, const char *password,
                                     int lock)
{
    if (password == NULL && !lock)
        return account_overlay_put(ACCOUNT_SHADOW, name, NULL, 0600);
    char salt[20];
    static const char hexd[] = "0123456789abcdef";
    unsigned long seed = (unsigned long)wc_getpid() * 2654435761UL ^
                         (unsigned long)wc_ticks() ^ (unsigned long)name[0] * 131UL;
    for (int i = 0; i < 16; i++) {
        salt[i] = hexd[(seed >> ((i % 8) * 4)) & 15];
        seed = seed * 1103515245UL + 12345UL;
    }
    salt[16] = '\0';
    char line[256];
    int o = 0;
    for (const char *s = name; *s && o < 60; s++)
        line[o++] = *s;
    line[o++] = ':';
    if (lock || password == NULL) {
        line[o++] = '!';
    } else {
        char hex[WCPKG_SHA_HEX];
        account_hash_password(salt, password, hex);
        for (const char *s = "$ws1$"; *s; s++)
            line[o++] = *s;
        for (const char *s = salt; *s; s++)
            line[o++] = *s;
        line[o++] = '$';
        for (const char *s = hex; *s && o < (int)sizeof line - 40; s++)
            line[o++] = *s;
    }
    for (const char *s = ":0:0:99999:7:::"; *s; s++)
        line[o++] = *s;
    line[o] = '\0';
    return account_overlay_put(ACCOUNT_SHADOW, name, line, 0600);
}

static inline int account_password_ok(const char *name, const char *password)
{
    char hash[160], salt[24];
    if (!account_shadow_get(name, hash, (int)sizeof hash, salt, (int)sizeof salt))
        return 0;
    if (hash[0] == '!' || hash[0] == '*' || hash[0] == '\0')
        return 0;
    if (hash[0] == 'x' && hash[1] == '\0')
        return 0;
    if (salt[0] == '\0')
        return 0;
    char want[WCPKG_SHA_HEX];
    account_hash_password(salt, password, want);
    if (hash[0] == '$' && hash[1] == 'w' && hash[2] == 's' && hash[3] == '1' &&
        hash[4] == '$')
        return wcpkg_hex_eq(hash + 5 + wc_strlen(salt) + 1, want);
    return wcpkg_hex_eq(hash, want);
}

static inline int account_has_shadow(const char *name)
{
    char hash[8], salt[4];
    return account_shadow_get(name, hash, (int)sizeof hash, salt, (int)sizeof salt);
}

/* Read one line from stdin (terminal or pipe), up to cap-1 chars. Returns the
 * length, 0 on EOF with nothing read, -1 when the line was too long. */
static inline int account_read_secret(char *out, int cap)
{
    int n = 0;
    int over = 0;
    for (;;) {
        char c;
        long r = wc_read(STDIN_FILENO, &c, 1);
        if (r <= 0)
            break;
        if (c == '\n')
            break;
        if (c == '\r')
            continue;
        if (n + 1 < cap)
            out[n++] = c;
        else
            over = 1;
    }
    out[n] = '\0';
    if (over)
        return -1;
    return n;
}

/* The human who invoked a setuid helper: the kernel keeps the caller's uid in
 * ruid when an initrd binary with the setuid bit runs as root. */
static inline uint32_t account_caller_uid(void)
{
    long u = wc_getuid();
    long r = wc_getruid();
    if (u == 0 && r > 0)
        return (uint32_t)r;
    return u < 0 ? 0u : (uint32_t)u;
}

static inline int account_caller_name(char *out, int cap)
{
    static char pwb[ACCOUNT_BUF_MAX];
    struct wp_user u;
    account_read_users(pwb, (int)sizeof pwb);
    uint32_t uid = account_caller_uid();
    if (wp_find_user_uid(pwb, uid, &u)) {
        int k = 0;
        for (; u.name[k] && k + 1 < cap; k++)
            out[k] = u.name[k];
        out[k] = '\0';
        return 0;
    }
    int k = 0;
    char num[16];
    unsigned long v = uid;
    int n = 0;
    if (v == 0) num[n++] = '0';
    while (v > 0 && n < (int)sizeof num) {
        num[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int i = n - 1; i >= 0 && k + 1 < cap; i--)
        out[k++] = num[i];
    out[k] = '\0';
    return 0;
}

/* --- sudoers policy ----------------------------------------------------- */

/* Match one sudoers line: USER HOST=(RUNAS) [NOPASSWD:] CMD[, CMD...].
 * USER is a login name or %group.  Returns 1 when `caller` may run `cmd` as
 * `runas`; *nopasswd is set to 1 when the matching rule has NOPASSWD:. */
static inline int account_sudo_line(const char *line, const char *caller,
                                    const char *runas, const char *cmd,
                                    int *nopasswd)
{
    while (*line == ' ' || *line == '\t')
        line++;
    if (*line == '\0' || *line == '#')
        return 0;
    char user[64];
    int n = 0;
    while (*line && *line != ' ' && *line != '\t' && *line != '\n' && n < (int)sizeof user - 1)
        user[n++] = *line++;
    user[n] = '\0';
    int user_ok = 0;
    if (user[0] == '%') {
        if (user[1] != '\0' && account_in_group(caller, user + 1))
            user_ok = 1;
    } else if (wp_streq_(user, caller) || wp_streq_(user, "ALL")) {
        user_ok = 1;
    }
    if (!user_ok)
        return 0;
    while (*line == ' ' || *line == '\t')
        line++;
    /* host token, possibly with =(runas) attached */
    char host[96];
    n = 0;
    while (*line && *line != ' ' && *line != '\t' && *line != '\n' && n < (int)sizeof host - 1)
        host[n++] = *line++;
    host[n] = '\0';
    char *lp = NULL;
    for (int i = 0; host[i]; i++)
        if (host[i] == '(')
            lp = host + i + 1;
    char ruser[64];
    ruser[0] = '\0';
    if (lp != NULL) {
        int k = 0;
        while (*lp && *lp != ')' && *lp != ':' && k < (int)sizeof ruser - 1)
            ruser[k++] = *lp++;
        ruser[k] = '\0';
    }
    int runas_ok = 0;
    if (ruser[0] == '\0' && wp_streq_(runas, "root"))
        runas_ok = 1;                     /* no runas list: root, as in sudo */
    if (wp_streq_(ruser, "ALL") || wp_streq_(ruser, runas))
        runas_ok = 1;
    if (!runas_ok)
        return 0;
    while (*line == ' ' || *line == '\t')
        line++;
    int np = 0;
    if (line[0] == 'N' && line[1] == 'O' && line[2] == 'P' &&
        line[3] == 'A' && line[4] == 'S' && line[5] == 'S' &&
        line[6] == 'W' && line[7] == 'D' && line[8] == ':') {
        np = 1;
        line += 9;
    }
    /* comma separated command list */
    while (*line) {
        while (*line == ' ' || *line == '\t' || *line == ',')
            line++;
        char cmdtok[128];
        n = 0;
        while (*line && *line != ',' && *line != '\n' && *line != '\r' &&
               n < (int)sizeof cmdtok - 1) {
            if (*line != ' ' && *line != '\t')
                cmdtok[n++] = *line;
            line++;
        }
        cmdtok[n] = '\0';
        if (n > 0 && (wp_streq_(cmdtok, "ALL") || wp_streq_(cmdtok, cmd))) {
            if (nopasswd != NULL && np)
                *nopasswd = 1;
            else if (nopasswd != NULL && *nopasswd != 1)
                *nopasswd = 0;
            return 1;
        }
        if (*line == ',')
            line++;
        else if (*line == '\0')
            break;
    }
    return 0;
}

static inline int account_sudo_allowed(const char *caller, const char *runas,
                                       const char *cmd, int *nopasswd)
{
    static char buf[ACCOUNT_BUF_MAX];
    long len = account_read_sudoers(buf, (int)sizeof buf);
    if (len <= 0)
        return 0;
    int np = 0;
    int allowed = 0;
    long p = 0;
    while (p < len) {
        long e = p;
        while (e < len && buf[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll >= (long)sizeof line)
            ll = (long)sizeof line - 1;
        for (long k = 0; k < ll; k++)
            line[k] = buf[p + k];
        line[ll] = '\0';
        if (account_sudo_line(line, caller, runas, cmd, &np)) {
            if (np)
                allowed = 1;
            else if (!allowed)
                allowed = 2;             /* allowed but needs password */
        }
        p = (e < len) ? e + 1 : len;
    }
    if (allowed == 1) {
        if (nopasswd != NULL)
            *nopasswd = 1;
        return 1;
    }
    if (allowed == 2) {
        if (nopasswd != NULL)
            *nopasswd = 0;
        return 1;
    }
    return 0;
}

#endif /* WINDCLONE_ACCOUNT_H */
