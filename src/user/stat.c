/* WindClone — /bin/stat: show metadata for files and symbolic links.
 * -c FORMAT prints a custom line (%a mode octal, %A mode string, %U/%G owner
 * and group names, %n name, %s size, %u/%g ids, %Y mtime, %i ino, %h nlink,
 * %F type, %% literal), with a newline appended.  Links are not followed
 * unless -L is given, so %a %U:%G %n describes file, directory or link itself.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "account.h"

static void put_s(const char *s)
{
    wc_write(STDOUT_FILENO, s, (unsigned long)wc_strlen(s));
}

static void put_octal(unsigned mode)
{
    char buf[8];
    int n = 0;
    buf[n++] = '0';
    unsigned v = mode & 07777u;
    char tmp[8];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < 8) {
        tmp[t++] = (char)('0' + (v & 7u));
        v >>= 3;
    }
    while (t > 0)
        buf[n++] = tmp[--t];
    wc_write(STDOUT_FILENO, buf, (unsigned long)n);
}

static void put_octal_short(unsigned mode)
{
    char buf[8];
    int n = 0;
    unsigned v = mode & 07777u;
    char tmp[8];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < 8) {
        tmp[t++] = (char)('0' + (v & 7u));
        v >>= 3;
    }
    while (t > 0)
        buf[n++] = tmp[--t];
    wc_write(STDOUT_FILENO, buf, (unsigned long)n);
}

static void put_mode_string(unsigned mode, int link, int dir, int chr)
{
    char s[11];
    s[0] = link ? 'l' : dir ? 'd' : chr ? 'c' : '-';
    s[1] = (mode & 0400u) ? 'r' : '-';
    s[2] = (mode & 0200u) ? 'w' : '-';
    s[3] = (mode & 0100u) ? 'x' : '-';
    s[4] = (mode & 0040u) ? 'r' : '-';
    s[5] = (mode & 0020u) ? 'w' : '-';
    s[6] = (mode & 0010u) ? 'x' : '-';
    s[7] = (mode & 0004u) ? 'r' : '-';
    s[8] = (mode & 0002u) ? 'w' : '-';
    s[9] = (mode & 0001u) ? 'x' : '-';
    s[10] = '\0';
    put_s(s);
}

static void put_user_name(unsigned uid)
{
    static char buf[ACCOUNT_BUF_MAX];
    struct wp_user u;
    account_read_users(buf, (int)sizeof buf);
    if (wp_find_user_uid(buf, uid, &u))
        put_s(u.name);
    else
        wc_put_dec(STDOUT_FILENO, (unsigned long)uid);
}

static void put_group_name(unsigned gid)
{
    static char buf[ACCOUNT_BUF_MAX];
    struct wp_group g;
    account_read_groups(buf, (int)sizeof buf);
    if (wp_find_group_gid(buf, gid, &g))
        put_s(g.name);
    else
        wc_put_dec(STDOUT_FILENO, (unsigned long)gid);
}

static const char *type_name(int link, int dir, int chr)
{
    if (link)
        return "symbolic link";
    if (dir)
        return "directory";
    if (chr)
        return "character device";
    return "regular file";
}

static void print_format(const char *fmt, const char *name,
                         const struct wc_stat *st, int link, int dir, int chr)
{
    for (int i = 0; fmt[i] != '\0'; i++) {
        char c = fmt[i];
        if (c == '\\' && fmt[i + 1] != '\0') {
            char n = fmt[++i];
            if (n == 'n')
                put_s("\n");
            else if (n == 't')
                put_s("\t");
            else if (n == 'r')
                put_s("\r");
            else if (n == '\\')
                put_s("\\");
            else {
                char s[2];
                s[0] = n;
                s[1] = '\0';
                put_s(s);
            }
            continue;
        }
        if (c != '%' || fmt[i + 1] == '\0') {
            char s[2];
            s[0] = c;
            s[1] = '\0';
            put_s(s);
            continue;
        }
        char f = fmt[++i];
        switch (f) {
        case 'a': put_octal_short(st->mode); break;
        case 'A': put_mode_string(st->mode, link, dir, chr); break;
        case 'U': put_user_name(st->uid); break;
        case 'G': put_group_name(st->gid); break;
        case 'n': put_s(name); break;
        case 'N':
            put_s(name);
            if (link) {
                char target[UT_PATH_MAX];
                long n = wc_readlink(name, target, sizeof target);
                if (n >= 0) {
                    put_s(" -> ");
                    wc_write(STDOUT_FILENO, target, (unsigned long)n);
                }
            }
            break;
        case 's': wc_put_dec(STDOUT_FILENO, (unsigned long)st->size); break;
        case 'u': wc_put_dec(STDOUT_FILENO, (unsigned long)st->uid); break;
        case 'g': wc_put_dec(STDOUT_FILENO, (unsigned long)st->gid); break;
        case 'Y': wc_put_dec(STDOUT_FILENO, (unsigned long)st->mtime); break;
        case 'i': wc_put_dec(STDOUT_FILENO, (unsigned long)st->ino); break;
        case 'h': wc_put_dec(STDOUT_FILENO, (unsigned long)st->nlink); break;
        case 'F': put_s(type_name(link, dir, chr)); break;
        case '%': put_s("%"); break;
        default:
            put_s("%");
            {
                char s[2];
                s[0] = f;
                s[1] = '\0';
                put_s(s);
            }
            break;
        }
    }
}

void _start(int argc, char **argv)
{
    int follow = 0;
    const char *fmt = NULL;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--format")) {
            if (i + 1 >= argc) {
                ut_err("stat: option --format needs a format\n");
                wc_exit(2);
            }
            fmt = argv[++i];
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--no-dereference")) {
            i++;
            continue;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 'L')
                follow = 1;
            else if (argv[i][k] == 'c') {
                const char *val = argv[i][k + 1] != '\0' ? &argv[i][k + 1] : NULL;
                if (val == NULL) {
                    if (i + 1 >= argc) {
                        ut_err("stat: option -c needs a format\n");
                        wc_exit(2);
                    }
                    val = argv[++i];
                }
                fmt = val;
                break;
            } else {
                ut_err2("stat: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (i >= argc) {
        put_s("usage: stat [-L] [-c FORMAT] FILE...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        struct wc_stat st;
        long r = follow ? wc_stat(argv[i], &st) : wc_lstat(argv[i], &st);
        if (r < 0) {
            ut_err2("stat: cannot stat '", argv[i]);
            rc = 1;
            continue;
        }
        int link = !follow &&
                   (st.type == WC_ENTRY_LINK || (st.mode & WC_S_IFLNK) == WC_S_IFLNK);
        int dir = st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0;
        int chr = (st.mode & WC_S_IFCHR) == WC_S_IFCHR;
        if (fmt != NULL) {
            print_format(fmt, argv[i], &st, link, dir, chr);
            put_s("\n");
            continue;
        }
        put_s("  File: ");
        put_s(argv[i]);
        put_s("\n  Size: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.size);
        put_s("\n  Mode: ");
        put_octal(st.mode);
        put_s("\n  Uid: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.uid);
        put_s("  Gid: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.gid);
        put_s("\n  Type: ");
        put_s(type_name(link, dir, chr));
        put_s("\n");
        put_s("  Mtime: ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)st.mtime);
        put_s("\n");
        if (link) {
            char target[UT_PATH_MAX];
            long n = wc_readlink(argv[i], target, sizeof target);
            if (n >= 0) {
                put_s("  Link: -> ");
                wc_write(STDOUT_FILENO, target, (unsigned long)n);
                put_s("\n");
            }
        }
    }
    wc_exit(rc);
}
