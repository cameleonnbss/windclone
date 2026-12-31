/* WindClone — helpers shared by su, sudo, passwd, useradd, login and id.
 *
 * Accounts come from the read-only /etc/passwd, /etc/group and /etc/shadow
 * of the initrd plus a writable overlay in /var/lib/users (passwd, group, shadow, sudoers)
 * which the persistence store keeps across reboots.  Passwords are stored in
 * /var/lib/users/shadow as name:sha256(salt:password):salt; the base
 * accounts from /etc/passwd have no shadow entry (locked for su/sudo unless
 * passwd gives them one).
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

#define ACCOUNT_DIR      "/var/lib/users"
#define ACCOUNT_PASSWD   ACCOUNT_DIR "/passwd"
#define ACCOUNT_GROUP    ACCOUNT_DIR "/group"
#define ACCOUNT_SHADOW   ACCOUNT_DIR "/shadow"
#define ACCOUNT_SUDOERS  ACCOUNT_DIR "/sudoers"
#define ACCOUNT_BASE_SUDOERS "/etc/sudoers"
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

/* Append a whole file (if present) after what buf already holds. */
static inline long account_append_buf(char *buf, long n, int cap, const char *path)
{
    if (n < 0)
        n = 0;
    if (n >= cap - 2)
        return n;
    if (n > 0 && buf[n - 1] != '\n')
        buf[n++] = '\n';
    long r = ut_read_file(path, buf + n, cap - 1 - (int)n);
    if (r > 0) {
        n += r;
        if (n >= cap)
            n = cap - 1;
    }
    buf[n] = '\0';
    return n;
}

/* /etc/passwd followed by the writable overlay /var/lib/users/passwd. */
static inline long account_read_users(char *buf, int cap)
{
    long n = account_read("/etc/passwd", buf, cap);
    return account_append_buf(buf, n, cap, ACCOUNT_PASSWD);
}

static inline long account_read_groups(char *buf, int cap)
{
    long n = account_read("/etc/group", buf, cap);
    return account_append_buf(buf, n, cap, ACCOUNT_GROUP);
}

static inline long account_read_sudoers(char *buf, int cap)
{
    long n = account_read(ACCOUNT_BASE_SUDOERS, buf, cap);
    return account_append_buf(buf, n, cap, ACCOUNT_SUDOERS);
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

/* --- overlay file maintenance ------------------------------------------ */

static inline int account_line_key(const char *line, const char *key)
{
    int i = 0;
    while (key[i] && line[i] == key[i])
        i++;
    return key[i] == '\0' && (line[i] == ':' || line[i] == '\0' ||
                              line[i] == '\n' || line[i] == '\r');
}

/* Rewrite overlay file without any line whose key field is `key`, then append
 * `newline` when it is not NULL.  A missing file is treated as empty. */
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
    while (p < oldn) {
        long e = p;
        while (e < oldn && old[e] != '\n')
            e++;
        long ll = e - p;
        int drop = key != NULL && account_line_key(old + p, key);
        if (!drop) {
            if (o + ll + 1 >= (long)sizeof out)
                break;
            for (long k = 0; k < ll; k++)
                out[o++] = old[p + k];
            out[o++] = '\n';
        }
        p = (e < oldn) ? e + 1 : oldn;
        (void)ll;
    }
    if (newline != NULL && newline[0] != '\0') {
        long nl = (long)wc_strlen(newline);
        if (o + nl + 1 < (long)sizeof out) {
            for (long k = 0; k < nl; k++)
                out[o++] = newline[k];
            out[o++] = '\n';
        }
    }
    out[o] = '\0';
    if (ut_mkdir_p(ACCOUNT_DIR) != 0)
        return -1;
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
    int o = 0;
    const char *parts[7];
    parts[0] = u->name;
    parts[1] = "x";
    parts[2] = NULL;
    parts[3] = NULL;
    parts[4] = "";
    parts[5] = u->dir;
    parts[6] = u->shell;
    char ubuf[16], gbuf[16];
    int un = 0, gn = 0;
    unsigned long v = u->uid;
    if (v == 0) ubuf[un++] = '0';
    while (v > 0 && un < (int)sizeof ubuf) {
        ubuf[un++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int a = 0, b = un - 1; a < b; a++, b--) {
        char t = ubuf[a]; ubuf[a] = ubuf[b]; ubuf[b] = t;
    }
    ubuf[un] = '\0';
    v = u->gid;
    if (v == 0) gbuf[gn++] = '0';
    while (v > 0 && gn < (int)sizeof gbuf) {
        gbuf[gn++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int a = 0, b = gn - 1; a < b; a++, b--) {
        char t = gbuf[a]; gbuf[a] = gbuf[b]; gbuf[b] = t;
    }
    gbuf[gn] = '\0';
    parts[2] = ubuf;
    parts[3] = gbuf;
    for (int k = 0; k < 7; k++) {
        if (k > 0 && o < (int)sizeof line - 1) line[o++] = ':';
        for (const char *s = parts[k]; *s && o < (int)sizeof line - 1; s++)
            line[o++] = *s;
    }
    line[o] = '\0';
    return account_overlay_put(ACCOUNT_PASSWD, u->name, line, 0644);
}

static inline int account_append_group_name(const char *name, uint32_t gid)
{
    char line[160];
    int o = 0;
    for (const char *s = name; *s && o < (int)sizeof line - 8; s++)
        line[o++] = *s;
    line[o++] = ':';
    line[o++] = 'x';
    line[o++] = ':';
    char num[16];
    int n = 0;
    unsigned long v = gid;
    if (v == 0) num[n++] = '0';
    while (v > 0 && n < (int)sizeof num) {
        num[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int k = n - 1; k >= 0; k--)
        line[o++] = num[k];
    line[o] = '\0';
    return account_overlay_put(ACCOUNT_GROUP, name, line, 0644);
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
        char line[160];
        if (ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = buf[p + k];
            line[ll] = '\0';
            char f0[64], f1[80], f2[32];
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
                    int k = 0;
                    for (; f2[k] && k + 1 < scap; k++)
                        salt[k] = f2[k];
                    salt[k] = '\0';
                }
                return 1;
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

/* Look up a shadow entry in the writable overlay first, then in the base
 * /etc/shadow shipped in the initrd.  Both use name:hash:salt lines. */
static inline int account_shadow_get(const char *name, char *hash, int hcap,
                                     char *salt, int scap)
{
    static char buf[ACCOUNT_BUF_MAX];
    long n = ut_read_file(ACCOUNT_SHADOW, buf, (int)sizeof buf - 1);
    if (n > 0) {
        buf[n] = '\0';
        if (account_shadow_parse(buf, n, name, hash, hcap, salt, scap))
            return 1;
    }
    n = ut_read_file("/etc/shadow", buf, (int)sizeof buf - 1);
    if (n > 0) {
        buf[n] = '\0';
        if (account_shadow_parse(buf, n, name, hash, hcap, salt, scap))
            return 1;
    }
    return 0;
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
 * lock != 0 stores a locked hash (`!` prefix); no new password check passes. */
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
    char hex[WCPKG_SHA_HEX];
    if (lock || password == NULL) {
        hex[0] = '!';
        hex[1] = '\0';
    } else {
        account_hash_password(salt, password, hex);
    }
    char line[160];
    int o = 0;
    for (const char *s = name; *s && o < 60; s++)
        line[o++] = *s;
    line[o++] = ':';
    for (const char *s = hex; *s && o < (int)sizeof line - 20; s++)
        line[o++] = *s;
    line[o++] = ':';
    for (const char *s = salt; *s && o < (int)sizeof line - 2; s++)
        line[o++] = *s;
    line[o] = '\0';
    return account_overlay_put(ACCOUNT_SHADOW, name, line, 0600);
}

static inline int account_password_ok(const char *name, const char *password)
{
    char hash[WCPKG_SHA_HEX + 4], salt[24];
    if (!account_shadow_get(name, hash, (int)sizeof hash, salt, (int)sizeof salt))
        return 0;
    if (hash[0] == '!')
        return 0;
    if (hash[0] == 'x' && hash[1] == '\0')
        return 0;
    char want[WCPKG_SHA_HEX];
    account_hash_password(salt, password, want);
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
    int n = 0;
    unsigned long v = uid;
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
 * Returns 1 when `caller` may run `cmd` as `runas`; *nopasswd is set to 1
 * when the matching rule has NOPASSWD:. */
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
    if (!wp_streq_(user, caller) && !wp_streq_(user, "ALL"))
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
