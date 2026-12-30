/* WindClone — ustar archive helpers shared by /bin/tar and its host test.
 *
 * Pure C, no libc, no syscalls: tar.c does the VFS I/O, this header only
 * builds and parses the 512-byte POSIX ustar headers (name, mode, uid, gid,
 * size, mtime, typeflag, linkname, prefix, checksum) and sanitises entry
 * paths so extraction can never escape the current directory.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TAR_CORE_H
#define WINDCLONE_TAR_CORE_H

#define TAR_BLOCK      512
#define TAR_NAME_MAX   100
#define TAR_PREFIX_MAX 155
#define TAR_PATH_MAX   512
#define TAR_LINK_MAX   512

struct tar_entry {
    char name[TAR_PATH_MAX];
    char linkname[TAR_LINK_MAX];
    unsigned long long size;
    unsigned long long mtime;
    unsigned mode;
    unsigned uid;
    unsigned gid;
    char type;                   /* '0' file, '1' hardlink, '5' dir, '2' symlink */
};

static inline int tar_strlen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static inline int tar_is_zero(const char *blk)
{
    for (int i = 0; i < TAR_BLOCK; i++)
        if (blk[i] != 0)
            return 0;
    return 1;
}

static inline void tar_zero(char *blk, int len)
{
    for (int i = 0; i < len; i++)
        blk[i] = 0;
}

/* Parse an octal ASCII field (leading spaces/NUL, stops at space/NUL).
 * Returns 0 on success. */
static inline int tar_octal_parse(const char *f, int width,
                                  unsigned long long *out)
{
    /* GNU base-256 (first byte 0x80, big-endian): tar uses it above 8 GiB. */
    if (width > 0 && ((unsigned char)f[0] & 0x80)) {
        if ((unsigned char)f[0] != 0x80) {
            *out = 0;
            return -1;
        }
        unsigned long long b = 0;
        for (int k = 1; k < width; k++)
            b = (b << 8) | (unsigned long long)(unsigned char)f[k];
        *out = b;
        return 0;
    }
    int i = 0;
    unsigned long long v = 0;
    int any = 0;
    while (i < width && (f[i] == ' ' || f[i] == '\0'))
        i++;
    while (i < width && f[i] >= '0' && f[i] <= '7') {
        any = 1;
        if (v < 0x1FFFFFFFFFFFFFFFULL / 8ULL)
            v = v * 8ULL + (unsigned long long)(f[i] - '0');
        i++;
    }
    if (!any)
        *out = 0;
    else
        *out = v;
    return 0;
}

/* Write a NUL-terminated octal field of `width` bytes (width-1 digits). */
static inline void tar_put_octal(char *f, int width, unsigned long long v)
{
    int digits = width - 1;
    for (int i = digits - 1; i >= 0; i--) {
        f[i] = (char)('0' + (int)(v & 7ULL));
        v >>= 3;
    }
    f[width - 1] = '\0';
}

static inline void tar_copy_field(char *dst, int cap, const char *src, int n)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) {
        if (src[i] == '\0')
            break;
        dst[o++] = src[i];
    }
    dst[o] = '\0';
}

/* ustar checksum: sum of the 512 bytes with the checksum field as spaces. */
static inline unsigned long tar_checksum(const char *blk)
{
    unsigned long sum = 0;
    for (int i = 0; i < TAR_BLOCK; i++) {
        if (i >= 148 && i < 156)
            sum += (unsigned long)' ';
        else
            sum += (unsigned long)(unsigned char)blk[i];
    }
    return sum;
}

/* Split a path into ustar prefix[155] + name[100].  Short names keep an
 * empty prefix.  Returns 0 on success, -1 when the name cannot fit. */
static inline int tar_split_name(const char *name, char *prefix, char *base)
{
    int len = tar_strlen(name);
    prefix[0] = '\0';
    base[0] = '\0';
    if (len <= 0 || len >= TAR_PATH_MAX)
        return -1;
    if (len <= TAR_NAME_MAX) {
        tar_copy_field(base, TAR_NAME_MAX + 1, name, len);
        return 0;
    }
    for (int i = 0; i < len; i++) {
        if (name[i] != '/')
            continue;
        int plen = i;
        int blen = len - i - 1;
        if (plen <= 0 || plen > TAR_PREFIX_MAX || blen <= 0 ||
            blen > TAR_NAME_MAX)
            continue;
        tar_copy_field(prefix, TAR_PREFIX_MAX + 1, name, plen);
        tar_copy_field(base, TAR_NAME_MAX + 1, name + i + 1, blen);
        return 0;
    }
    return -1;
}

/* Build one 512-byte ustar header with explicit uname/gname fields.
 * Returns 0 on success, -1 if the name cannot be represented. */
static inline int tar_make_header_ex(char *blk, const char *name,
                                     unsigned long long size, unsigned mode,
                                     char typeflag, const char *linkname,
                                     unsigned long long mtime, unsigned uid,
                                     unsigned gid, const char *uname,
                                     const char *gname)
{
    char prefix[TAR_PREFIX_MAX + 1];
    char base[TAR_NAME_MAX + 1];

    tar_zero(blk, TAR_BLOCK);
    if (tar_split_name(name, prefix, base) != 0)
        return -1;
    tar_copy_field(blk + 0, TAR_NAME_MAX + 1, base, tar_strlen(base));
    tar_put_octal(blk + 100, 8, (unsigned long long)(mode & 07777u));
    tar_put_octal(blk + 108, 8, uid);
    tar_put_octal(blk + 116, 8, gid);
    tar_put_octal(blk + 124, 12, size);
    tar_put_octal(blk + 136, 12, mtime);
    for (int i = 148; i < 156; i++)
        blk[i] = ' ';
    blk[156] = typeflag;
    if (linkname != NULL)
        tar_copy_field(blk + 157, TAR_NAME_MAX + 1, linkname,
                       tar_strlen(linkname));
    blk[257] = 'u'; blk[258] = 's'; blk[259] = 't'; blk[260] = 'a';
    blk[261] = 'r'; blk[262] = '\0';
    blk[263] = '0'; blk[264] = '0';
    tar_copy_field(blk + 265, 32, uname != NULL ? uname : "root",
                   uname != NULL ? tar_strlen(uname) : 4);
    tar_copy_field(blk + 297, 32, gname != NULL ? gname : "root",
                   gname != NULL ? tar_strlen(gname) : 4);
    tar_put_octal(blk + 329, 8, 0);
    tar_put_octal(blk + 337, 8, 0);
    if (prefix[0] != '\0')
        tar_copy_field(blk + 345, TAR_PREFIX_MAX + 1, prefix,
                       tar_strlen(prefix));
    unsigned long sum = tar_checksum(blk);
    tar_put_octal(blk + 148, 7, sum);
    blk[155] = ' ';
    return 0;
}

/* Default header: owner and group names both "root" (historical form). */
static inline int tar_make_header(char *blk, const char *name,
                                  unsigned long long size, unsigned mode,
                                  char typeflag, const char *linkname,
                                  unsigned long long mtime, unsigned uid,
                                  unsigned gid)
{
    return tar_make_header_ex(blk, name, size, mode, typeflag, linkname,
                              mtime, uid, gid, "root", "root");
}

/* Parse one 512-byte header.
 *   1 -> zero block (end of archive)
 *   0 -> valid entry parsed into *e
 *  -1 -> invalid checksum / magic / name too long
 */
static inline int tar_parse_header(const char *blk, struct tar_entry *e)
{
    unsigned long long stored_sum = 0;

    if (tar_is_zero(blk))
        return 1;
    if (blk[257] != 'u' || blk[258] != 's' || blk[259] != 't' ||
        blk[260] != 'a' || blk[261] != 'r')
        return -1;
    tar_octal_parse(blk + 148, 8, &stored_sum);
    if ((unsigned long)stored_sum != tar_checksum(blk))
        return -1;

    tar_zero((char *)e, (int)sizeof *e);
    char base[TAR_NAME_MAX + 1];
    char prefix[TAR_PREFIX_MAX + 1];
    tar_copy_field(base, (int)sizeof base, blk + 0, TAR_NAME_MAX);
    tar_copy_field(prefix, (int)sizeof prefix, blk + 345, TAR_PREFIX_MAX);
    if (prefix[0] != '\0') {
        int pl = tar_strlen(prefix);
        int bl = tar_strlen(base);
        if (pl + 1 + bl >= TAR_PATH_MAX)
            return -1;
        int o = 0;
        for (int i = 0; i < pl; i++)
            e->name[o++] = prefix[i];
        e->name[o++] = '/';
        for (int i = 0; i < bl; i++)
            e->name[o++] = base[i];
        e->name[o] = '\0';
    } else {
        tar_copy_field(e->name, TAR_PATH_MAX, base, TAR_NAME_MAX);
    }
    if (e->name[0] == '\0')
        return -1;
    tar_octal_parse(blk + 124, 12, &e->size);
    tar_octal_parse(blk + 136, 12, &e->mtime);
    unsigned long long v = 0;
    tar_octal_parse(blk + 100, 8, &v);
    e->mode = (unsigned)v;
    tar_octal_parse(blk + 108, 8, &v);
    e->uid = (unsigned)v;
    tar_octal_parse(blk + 116, 8, &v);
    e->gid = (unsigned)v;
    e->type = blk[156] == '\0' ? '0' : blk[156];
    tar_copy_field(e->linkname, (int)sizeof e->linkname, blk + 157,
                   TAR_NAME_MAX);
    return 0;
}

/* Turn an archive entry name into a relative path safe to create: leading
 * slashes and './' parts are dropped, empty parts collapsed, and any '..'
 * component rejects the entry.  Returns 0 on success, -1 if empty/unsafe. */
static inline int tar_safe_name(const char *in, char *out, int cap)
{
    int o = 0;
    int i = 0;

    while (in[i] != '\0') {
        while (in[i] == '/')
            i++;
        if (in[i] == '\0')
            break;
        int start = i;
        while (in[i] != '\0' && in[i] != '/')
            i++;
        int len = i - start;
        if (len == 1 && in[start] == '.')
            continue;
        if (len == 2 && in[start] == '.' && in[start + 1] == '.')
            return -1;
        if (o > 0) {
            if (o >= cap - 1)
                return -1;
            out[o++] = '/';
        }
        for (int k = 0; k < len; k++) {
            if (o >= cap - 1)
                return -1;
            out[o++] = in[start + k];
        }
    }
    if (o == 0 || cap <= 0)
        return -1;
    out[o] = '\0';
    return 0;
}

/* POSIX bracket classes ([[:alpha:]], [[:digit:]], [[:space:]], ...). */
static inline int tar_posix_class(const char *name, int len, char c)
{
    unsigned char u = (unsigned char)c;
    int alpha = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
    int digit = u >= '0' && u <= '9';
    int space = c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                c == '\v' || c == '\f';
    int upper = u >= 'A' && u <= 'Z';
    int lower = u >= 'a' && u <= 'z';
    int print = u >= 0x20 && u <= 0x7e;
    int graph = print && c != ' ';
    int cntrl = u < 0x20 || u == 0x7f;
    int punct = graph && !alpha && !digit;
    int xdigit = digit || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
    if (len == 5 && name[0] == 'a' && name[1] == 'l' && name[2] == 'p' &&
        name[3] == 'h' && name[4] == 'a')
        return alpha;
    if (len == 5 && name[0] == 'a' && name[1] == 'l' && name[2] == 'n' &&
        name[3] == 'u' && name[4] == 'm')
        return alpha || digit;
    if (len == 5 && name[0] == 'd' && name[1] == 'i' && name[2] == 'g' &&
        name[3] == 'i' && name[4] == 't')
        return digit;
    if (len == 5 && name[0] == 's' && name[1] == 'p' && name[2] == 'a' &&
        name[3] == 'c' && name[4] == 'e')
        return space;
    if (len == 5 && name[0] == 'u' && name[1] == 'p' && name[2] == 'p' &&
        name[3] == 'e' && name[4] == 'r')
        return upper;
    if (len == 5 && name[0] == 'l' && name[1] == 'o' && name[2] == 'w' &&
        name[3] == 'e' && name[4] == 'r')
        return lower;
    if (len == 5 && name[0] == 'p' && name[1] == 'r' && name[2] == 'i' &&
        name[3] == 'n' && name[4] == 't')
        return print;
    if (len == 5 && name[0] == 'g' && name[1] == 'r' && name[2] == 'a' &&
        name[3] == 'p' && name[4] == 'h')
        return graph;
    if (len == 5 && name[0] == 'p' && name[1] == 'u' && name[2] == 'n' &&
        name[3] == 'c' && name[4] == 't')
        return punct;
    if (len == 5 && name[0] == 'b' && name[1] == 'l' && name[2] == 'a' &&
        name[3] == 'n' && name[4] == 'k')
        return c == ' ' || c == '\t';
    if (len == 5 && name[0] == 'c' && name[1] == 'n' && name[2] == 't' &&
        name[3] == 'r' && name[4] == 'l')
        return cntrl;
    if (len == 6 && name[0] == 'x' && name[1] == 'd' && name[2] == 'i' &&
        name[3] == 'g' && name[4] == 'i' && name[5] == 't')
        return xdigit;
    return 0;
}

/* Match one character against a bracket class starting at '['.  Supports
 * ranges a-z, POSIX classes [[:alpha:]] etc. and leading negation '!' or
 * '^'.  *end is set after ']'.  Returns 1 match, 0 no match, -1 when '['
 * has no closing ']'. */
static inline int tar_match_class(const char *pat, char c, const char **end)
{
    const char *p = pat + 1;
    int neg = 0;
    if (*p == '!' || *p == '^') {
        neg = 1;
        p++;
    }
    int hit = 0;
    int first = 1;
    while (*p != '\0' && (*p != ']' || first)) {
        if (*p == '[' && p[1] == ':') {
            const char *q = p + 2;
            while (*q != '\0' && !(q[0] == ':' && q[1] == ']'))
                q++;
            if (*q != '\0') {
                if (tar_posix_class(p + 2, (int)(q - (p + 2)), c))
                    hit = 1;
                p = q + 2;
                first = 0;
                continue;
            }
        }
        char lo = *p;
        p++;
        if (*p == '-' && p[1] != '\0' && p[1] != ']') {
            char hi = p[1];
            p += 2;
            if ((unsigned char)c >= (unsigned char)lo &&
                (unsigned char)c <= (unsigned char)hi)
                hit = 1;
        } else if (c == lo) {
            hit = 1;
        }
        first = 0;
    }
    if (*p != ']')
        return -1;
    *end = p + 1;
    return neg ? !hit : hit;
}

/* Shell-style pattern match for --exclude: '*' matches any run of
 * characters (including '/'), '**' also crosses directories and a double
 * star followed by a slash matches zero or more directory levels
 * ('a' slash double-star slash 'b' matches 'a/b' and 'a/x/b'), '?'
 * matches one character, '[...]' matches a character class
 * (ranges, POSIX classes, '!'/'^' negation), everything else is literal.
 * Returns 1 on match. */
static inline int tar_match_pattern(const char *pat, const char *name)
{
    while (*pat != '\0') {
        if (*pat == '*') {
            int stars = 0;
            while (pat[stars] == '*')
                stars++;
            if (stars >= 2 && pat[stars] == '/') {
                const char *rest = pat + stars + 1;
                if (tar_match_pattern(rest, name))
                    return 1;
                for (const char *q = name; *q != '\0'; q++)
                    if (*q == '/' && tar_match_pattern(rest, q + 1))
                        return 1;
                return 0;
            }
            pat += stars;
            if (*pat == '\0')
                return 1;
            for (; *name != '\0'; name++)
                if (tar_match_pattern(pat, name))
                    return 1;
            return 0;
        }
        if (*name == '\0')
            return 0;
        if (*pat == '[') {
            const char *end = NULL;
            int m = tar_match_class(pat, *name, &end);
            if (m >= 0) {
                if (!m)
                    return 0;
                pat = end;
                name++;
                continue;
            }
        }
        if (*pat != '?' && *pat != *name)
            return 0;
        pat++;
        name++;
    }
    return *name == '\0';
}

/* pax extended header payload (type 'x' local or 'g' global): records are
 * "LEN key=value\n" where LEN counts the whole record.  The fields kept are
 * path, linkpath, size and mtime (whole Unix seconds; a fractional part is
 * floored since the VFS stores seconds). */
struct tar_pax_fields {
    char path[TAR_PATH_MAX];
    char linkpath[TAR_LINK_MAX];
    int has_path;
    int has_linkpath;
    int has_size;
    int has_mtime;
    unsigned long long size;
    unsigned long long mtime;
};

static inline int tar_str_eq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static inline void tar_pax_copy(char *dst, int cap, const char *v, int n)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) {
        if (v[i] == '\0')
            break;
        dst[o++] = v[i];
    }
    dst[o] = '\0';
}

/* Parse a pax payload into *f.  Malformed or truncated records stop the
 * scan.  Returns the number of usable records found. */
static inline int tar_pax_parse(const char *data, int len,
                                struct tar_pax_fields *f)
{
    tar_zero((char *)f, (int)sizeof *f);
    int found = 0;
    int pos = 0;
    while (pos < len) {
        int rec_len = 0, digits = 0;
        while (pos + digits < len && data[pos + digits] >= '0' &&
               data[pos + digits] <= '9') {
            rec_len = rec_len * 10 + (data[pos + digits] - '0');
            if (rec_len > 1048576)
                return found;
            digits++;
        }
        if (digits == 0 || pos + digits >= len ||
            data[pos + digits] != ' ' || rec_len <= digits + 1 ||
            pos + rec_len > len)
            break;
        int k = pos + digits + 1;
        int end = pos + rec_len - 1;
        pos += rec_len;
        if (end <= k || data[end] != '\n')
            continue;
        int eq = k;
        while (eq < end && data[eq] != '=')
            eq++;
        if (eq >= end)
            continue;
        int klen = eq - k;
        const char *val = data + eq + 1;
        int vlen = end - eq - 1;
        const char *key = data + k;
        if (klen == 4 && tar_str_eq(key, "path", 4)) {
            tar_pax_copy(f->path, (int)sizeof f->path, val, vlen);
            f->has_path = f->path[0] != '\0';
            if (f->has_path)
                found++;
        } else if (klen == 8 && tar_str_eq(key, "linkpath", 8)) {
            tar_pax_copy(f->linkpath, (int)sizeof f->linkpath, val, vlen);
            f->has_linkpath = 1;
            found++;
        } else if ((klen == 4 && tar_str_eq(key, "size", 4)) ||
                   (klen == 5 && tar_str_eq(key, "mtime", 5))) {
            int p = 0;
            unsigned long long v = 0;
            int any = 0;
            while (p < vlen && val[p] >= '0' && val[p] <= '9') {
                any = 1;
                if (v < 0x1FFFFFFFFFFFFFFFULL / 10ULL)
                    v = v * 10ULL + (unsigned long long)(val[p] - '0');
                p++;
            }
            if (klen == 5 && p < vlen && val[p] == '.') {
                p++;
                while (p < vlen && val[p] >= '0' && val[p] <= '9')
                    p++;
            }
            if (any && p == vlen) {
                if (klen == 4) {
                    f->size = v;
                    f->has_size = 1;
                } else {
                    f->mtime = v;
                    f->has_mtime = 1;
                }
                found++;
            }
        }
    }
    return found;
}

/* Compatibility wrapper: 1 when an mtime record is present. */
static inline int tar_pax_mtime(const char *data, int len,
                                unsigned long long *out)
{
    struct tar_pax_fields f;
    tar_pax_parse(data, len, &f);
    if (!f.has_mtime)
        return 0;
    *out = f.mtime;
    return 1;
}

/* ls-style mode string (10 chars + NUL), for tar -tv. */
static inline void tar_mode_string(unsigned mode, char type, char out[11])
{
    out[0] = type == '5' ? 'd' : type == '2' ? 'l' : '-';
    out[1] = (mode & 0400u) ? 'r' : '-';
    out[2] = (mode & 0200u) ? 'w' : '-';
    if (mode & 04000u)
        out[3] = (mode & 0100u) ? 's' : 'S';
    else
        out[3] = (mode & 0100u) ? 'x' : '-';
    out[4] = (mode & 0040u) ? 'r' : '-';
    out[5] = (mode & 0020u) ? 'w' : '-';
    if (mode & 02000u)
        out[6] = (mode & 0010u) ? 's' : 'S';
    else
        out[6] = (mode & 0010u) ? 'x' : '-';
    out[7] = (mode & 0004u) ? 'r' : '-';
    out[8] = (mode & 0002u) ? 'w' : '-';
    if (mode & 01000u)
        out[9] = (mode & 0001u) ? 't' : 'T';
    else
        out[9] = (mode & 0001u) ? 'x' : '-';
    out[10] = '\0';
}

#endif
