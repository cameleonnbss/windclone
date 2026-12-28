/* WindClone — installed package database for /bin/apt and /bin/winget.
 *
 * A plain text file, one record per line:
 *   name version path1 path2 ...
 * Paths are relative to the VFS root (no leading slash), e.g. bin/wed or
 * usr/bin/whello.  A missing database file is an empty database.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCPKG_DB_H
#define WINDCLONE_WCPKG_DB_H

#include "wcuser.h"
#include "wcpkg_core.h"

#define WCPKG_DB_PKGS_MAX  32
#define WCPKG_DB_BUF_MAX   (WCPKG_DB_PKGS_MAX * 1024)

struct wcpkg_db_rec {
    char name[WCPKG_NAME_MAX];
    char version[WCPKG_VER_MAX];
    int nfiles;
    char files[WCPKG_FILES_MAX][WCPKG_PATH_MAX];
    int ndeps;
    char deps[WCPKG_DEPS_MAX][WCPKG_NAME_MAX];
};

struct wcpkg_db {
    int count;
    struct wcpkg_db_rec rec[WCPKG_DB_PKGS_MAX];
};

static inline int wcpkg_db_load(const char *path, struct wcpkg_db *db)
{
    static char buf[WCPKG_DB_BUF_MAX];
    db->count = 0;
    long fd = wc_open(path);
    if (fd < 0) return 0;
    long n = 0, r;
    while (n < (long)sizeof buf - 1 &&
           (r = wc_read(fd, buf + n, (unsigned long)(sizeof buf - 1 - n))) > 0)
        n += r;
    wc_close(fd);
    buf[n] = '\0';
    long pos = 0;
    while (pos < n) {
        long e = pos;
        while (e < n && buf[e] != '\n') e++;
        long ll = e - pos;
        if (ll > 0 && buf[pos + ll - 1] == '\r') ll--;
        if (ll > 0 && db->count < WCPKG_DB_PKGS_MAX) {
            struct wcpkg_db_rec *rec = &db->rec[db->count];
            long i = pos;
            int fields = 0;
            rec->nfiles = 0;
            rec->ndeps = 0;
            rec->name[0] = rec->version[0] = '\0';
            while (i < pos + ll) {
                while (i < pos + ll && (buf[i] == ' ' || buf[i] == '\t')) i++;
                if (i >= pos + ll) break;
                long s = i;
                while (i < pos + ll && buf[i] != ' ' && buf[i] != '\t') i++;
                size_t l = (size_t)(i - s);
                if (fields == 0) {
                    if (wcpkg_copy(rec->name, sizeof rec->name, buf + s, l) != 0) break;
                } else if (fields == 1) {
                    if (wcpkg_copy(rec->version, sizeof rec->version, buf + s, l) != 0) break;
                } else if (fields >= 2 && l > 4 && buf[s] == 'd' &&
                           buf[s + 1] == 'e' && buf[s + 2] == 'p' &&
                           buf[s + 3] == ':') {
                    if (rec->ndeps < WCPKG_DEPS_MAX)
                        if (wcpkg_copy(rec->deps[rec->ndeps], WCPKG_NAME_MAX,
                                       buf + s + 4, l - 4) == 0)
                            rec->ndeps++;
                } else if (rec->nfiles < WCPKG_FILES_MAX) {
                    if (l < WCPKG_PATH_MAX &&
                        wcpkg_copy(rec->files[rec->nfiles], WCPKG_PATH_MAX, buf + s, l) == 0)
                        rec->nfiles++;
                }
                fields++;
            }
            if (rec->name[0] && rec->version[0])
                db->count++;
        }
        pos = (e < n) ? e + 1 : n;
    }
    return 0;
}

static inline int wcpkg_db_save(const char *path, const struct wcpkg_db *db)
{
    static char buf[WCPKG_DB_BUF_MAX];
    long p = 0;
    for (int i = 0; i < db->count; i++) {
        const struct wcpkg_db_rec *rec = &db->rec[i];
        const char *parts[2] = { rec->name, rec->version };
        for (int k = 0; k < 2; k++) {
            for (const char *s = parts[k]; *s && p < (long)sizeof buf - 2; s++)
                buf[p++] = *s;
            buf[p++] = ' ';
        }
        for (int f = 0; f < rec->nfiles; f++) {
            if (f > 0) buf[p++] = ' ';
            for (const char *s = rec->files[f]; *s && p < (long)sizeof buf - 2; s++)
                buf[p++] = *s;
        }
        for (int d = 0; d < rec->ndeps; d++) {
            if (p < (long)sizeof buf - 6) {
                buf[p++] = ' ';
                buf[p++] = 'd'; buf[p++] = 'e'; buf[p++] = 'p'; buf[p++] = ':';
            }
            for (const char *s = rec->deps[d]; *s && p < (long)sizeof buf - 2; s++)
                buf[p++] = *s;
        }
        if (p < (long)sizeof buf - 1) buf[p++] = '\n';
    }
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    long off = 0;
    while (off < p) {
        long w = wc_write(fd, buf + off, (unsigned long)(p - off));
        if (w <= 0) { wc_close(fd); return -1; }
        off += w;
    }
    wc_close(fd);
    wc_chmod(path, 0644);
    return 0;
}

static inline int wcpkg_db_find(const struct wcpkg_db *db, const char *name)
{
    for (int i = 0; i < db->count; i++) {
        const char *a = db->rec[i].name, *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (*a == *b) return i;
    }
    return -1;
}

static inline void wcpkg_db_remove_at(struct wcpkg_db *db, int idx)
{
    if (idx < 0 || idx >= db->count) return;
    for (int i = idx; i + 1 < db->count; i++) {
        struct wcpkg_db_rec *dst = &db->rec[i];
        const struct wcpkg_db_rec *src = &db->rec[i + 1];
        for (int k = 0; k < WCPKG_NAME_MAX; k++) dst->name[k] = src->name[k];
        for (int k = 0; k < WCPKG_VER_MAX; k++) dst->version[k] = src->version[k];
        dst->nfiles = src->nfiles;
        for (int f = 0; f < WCPKG_FILES_MAX; f++)
            for (int k = 0; k < WCPKG_PATH_MAX; k++)
                dst->files[f][k] = src->files[f][k];
        dst->ndeps = src->ndeps;
        for (int d = 0; d < WCPKG_DEPS_MAX; d++)
            for (int k = 0; k < WCPKG_NAME_MAX; k++)
                dst->deps[d][k] = src->deps[d][k];
    }
    db->count--;
}

static inline int wcpkg_db_set(struct wcpkg_db *db, const char *name,
                               const char *version, const struct wcpkg_pkg *pkg)
{
    int idx = wcpkg_db_find(db, name);
    if (idx < 0) {
        if (db->count >= WCPKG_DB_PKGS_MAX) return -1;
        idx = db->count++;
    }
    struct wcpkg_db_rec *rec = &db->rec[idx];
    if (wcpkg_copy(rec->name, sizeof rec->name, name, wcpkg_strlen(name)) != 0)
        return -1;
    if (wcpkg_copy(rec->version, sizeof rec->version, version, wcpkg_strlen(version)) != 0)
        return -1;
    rec->nfiles = 0;
    for (int i = 0; i < pkg->nfiles && rec->nfiles < WCPKG_FILES_MAX; i++) {
        if (wcpkg_copy(rec->files[rec->nfiles], WCPKG_PATH_MAX,
                       pkg->files[i].path, wcpkg_strlen(pkg->files[i].path)) == 0)
            rec->nfiles++;
    }
    rec->ndeps = 0;
    for (int d = 0; d < pkg->ndeps && rec->ndeps < WCPKG_DEPS_MAX; d++) {
        if (wcpkg_copy(rec->deps[rec->ndeps], WCPKG_NAME_MAX,
                       pkg->deps[d], wcpkg_strlen(pkg->deps[d])) == 0)
            rec->ndeps++;
    }
    return 0;
}

#endif /* WINDCLONE_WCPKG_DB_H */
