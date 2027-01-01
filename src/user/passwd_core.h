/* WindClone — pure parser for /etc/passwd and /etc/group.
 *
 * Shared by id, whoami, su, login and the host test.  No libc: fixed buffers,
 * NUL-terminated records, one line at a time.
 *
 * /etc/passwd: name:passwd:uid:gid:gecos:dir:shell
 * /etc/group:  name:passwd:gid:members
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PASSWD_CORE_H
#define WINDCLONE_PASSWD_CORE_H

#include <stddef.h>
#include <stdint.h>

#define WP_NAME_MAX 32
#define WP_DIR_MAX  64
#define WP_SHELL_MAX 64
#define WP_MEMBERS_MAX 192

struct wp_user {
    char     name[WP_NAME_MAX];
    uint32_t uid;
    uint32_t gid;
    char     dir[WP_DIR_MAX];
    char     shell[WP_SHELL_MAX];
};

struct wp_group {
    char     name[WP_NAME_MAX];
    uint32_t gid;
    char     members[WP_MEMBERS_MAX];
};

static inline int wp_isdigit(char c)
{
    return c >= '0' && c <= '9';
}

static inline int wp_streq_(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Read one ':'-separated field. Returns 0 on success, -1 if the field is
 * longer than cap-1 or the line ends early. */
static inline int wp_field(const char **pp, char *out, size_t cap)
{
    const char *p = *pp;
    if (p == NULL || out == NULL || cap == 0)
        return -1;
    size_t n = 0;
    while (*p != '\0' && *p != ':' && *p != '\n' && *p != '\r') {
        if (n + 1 >= cap)
            return -1;
        out[n++] = *p++;
    }
    out[n] = '\0';
    if (*p == ':') {
        p++;
    } else if (*p == '\0' || *p == '\n' || *p == '\r') {
        /* last field */
    }
    *pp = p;
    return 0;
}

static inline int wp_parse_u32(const char *s, uint32_t *out)
{
    if (s == NULL || s[0] == '\0' || out == NULL)
        return -1;
    uint64_t v = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (!wp_isdigit(s[i]))
            return -1;
        v = v * 10u + (uint64_t)(s[i] - '0');
        if (v > 0x7FFFFFFFu)
            return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

/* Parse one passwd line. Returns 1 on success, 0 if blank/comment/malformed. */
static inline int wp_parse_user(const char *line, struct wp_user *u)
{
    if (line == NULL || u == NULL)
        return 0;
    while (*line == ' ' || *line == '\t')
        line++;
    if (*line == '\0' || *line == '\n' || *line == '\r' || *line == '#')
        return 0;
    struct wp_user tmp;
    tmp.name[0] = tmp.dir[0] = tmp.shell[0] = '\0';
    tmp.uid = tmp.gid = 0;
    char pw[32], gecos[64], uidbuf[16], gidbuf[16];
    const char *p = line;
    if (wp_field(&p, tmp.name, sizeof tmp.name) != 0 || tmp.name[0] == '\0')
        return 0;
    if (wp_field(&p, pw, sizeof pw) != 0)
        return 0;
    if (wp_field(&p, uidbuf, sizeof uidbuf) != 0 ||
        wp_parse_u32(uidbuf, &tmp.uid) != 0)
        return 0;
    if (wp_field(&p, gidbuf, sizeof gidbuf) != 0 ||
        wp_parse_u32(gidbuf, &tmp.gid) != 0)
        return 0;
    if (wp_field(&p, gecos, sizeof gecos) != 0)
        return 0;
    if (wp_field(&p, tmp.dir, sizeof tmp.dir) != 0)
        return 0;
    if (wp_field(&p, tmp.shell, sizeof tmp.shell) != 0)
        return 0;
    *u = tmp;
    return 1;
}

/* Parse one group line. Returns 1 on success, 0 if blank/malformed. */
static inline int wp_parse_group(const char *line, struct wp_group *g)
{
    if (line == NULL || g == NULL)
        return 0;
    while (*line == ' ' || *line == '\t')
        line++;
    if (*line == '\0' || *line == '\n' || *line == '\r' || *line == '#')
        return 0;
    struct wp_group tmp;
    char pw[32], gidbuf[16];
    tmp.members[0] = '\0';
    const char *p = line;
    if (wp_field(&p, tmp.name, sizeof tmp.name) != 0 || tmp.name[0] == '\0')
        return 0;
    if (wp_field(&p, pw, sizeof pw) != 0)
        return 0;
    if (wp_field(&p, gidbuf, sizeof gidbuf) != 0 ||
        wp_parse_u32(gidbuf, &tmp.gid) != 0)
        return 0;
    if (wp_field(&p, tmp.members, sizeof tmp.members) != 0)
        return 0;
    *g = tmp;
    return 1;
}

/* Split `text` into lines and find the first record matching. */
static inline int wp_find_user_name(const char *text, const char *name,
                                    struct wp_user *out)
{
    if (text == NULL || name == NULL || out == NULL)
        return 0;
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n')
            e++;
        size_t len = (size_t)(e - p);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        for (size_t i = 0; i < len; i++)
            line[i] = p[i];
        line[len] = '\0';
        struct wp_user u;
        if (wp_parse_user(line, &u) && wp_streq_(u.name, name)) {
            *out = u;
            return 1;
        }
        p = *e == '\n' ? e + 1 : e;
    }
    return 0;
}

static inline int wp_find_user_uid(const char *text, uint32_t uid,
                                   struct wp_user *out)
{
    if (text == NULL || out == NULL)
        return 0;
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n')
            e++;
        size_t len = (size_t)(e - p);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        for (size_t i = 0; i < len; i++)
            line[i] = p[i];
        line[len] = '\0';
        struct wp_user u;
        if (wp_parse_user(line, &u) && u.uid == uid) {
            *out = u;
            return 1;
        }
        p = *e == '\n' ? e + 1 : e;
    }
    return 0;
}

static inline int wp_find_group_name(const char *text, const char *name,
                                     struct wp_group *out)
{
    if (text == NULL || name == NULL || out == NULL)
        return 0;
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n')
            e++;
        size_t len = (size_t)(e - p);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        for (size_t i = 0; i < len; i++)
            line[i] = p[i];
        line[len] = '\0';
        struct wp_group g;
        if (wp_parse_group(line, &g) && wp_streq_(g.name, name)) {
            *out = g;
            return 1;
        }
        p = *e == '\n' ? e + 1 : e;
    }
    return 0;
}

static inline int wp_find_group_gid(const char *text, uint32_t gid,
                                    struct wp_group *out)
{
    if (text == NULL || out == NULL)
        return 0;
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n')
            e++;
        size_t len = (size_t)(e - p);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        for (size_t i = 0; i < len; i++)
            line[i] = p[i];
        line[len] = '\0';
        struct wp_group g;
        if (wp_parse_group(line, &g) && g.gid == gid) {
            *out = g;
            return 1;
        }
        p = *e == '\n' ? e + 1 : e;
    }
    return 0;
}

static inline size_t wp_app(char *out, size_t o, size_t cap, const char *s)
{
    if (s == NULL)
        return o;
    while (*s != '\0' && o + 1 < cap)
        out[o++] = *s++;
    out[o] = '\0';
    return o;
}

static inline size_t wp_app_u32(char *out, size_t o, size_t cap, uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0 && n < 10) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    while (n > 0 && o + 1 < cap)
        out[o++] = tmp[--n];
    out[o] = '\0';
    return o;
}

/* "uid=1000(user) gid=1000(user)" — `uname`/`gname` may be NULL to show the
 * numeric id only, like id(1) does for an unknown uid. */
static inline int wp_format_id(char *out, size_t cap, uint32_t uid,
                               uint32_t gid, const char *uname,
                               const char *gname)
{
    if (out == NULL || cap == 0)
        return -1;
    size_t o = 0;
    out[0] = '\0';
    o = wp_app(out, o, cap, "uid=");
    o = wp_app_u32(out, o, cap, uid);
    if (uname != NULL && uname[0] != '\0') {
        o = wp_app(out, o, cap, "(");
        o = wp_app(out, o, cap, uname);
        o = wp_app(out, o, cap, ")");
    }
    o = wp_app(out, o, cap, " gid=");
    o = wp_app_u32(out, o, cap, gid);
    if (gname != NULL && gname[0] != '\0') {
        o = wp_app(out, o, cap, "(");
        o = wp_app(out, o, cap, gname);
        o = wp_app(out, o, cap, ")");
    }
    return (int)o;
}

#endif
