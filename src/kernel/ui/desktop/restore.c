/* WindClone — points de restauration du magasin persistant. Voir restore.h.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "restore.h"
#include "vfs.h"
#include "tmpfs.h"
#include "state.h"
#include "disk.h"
#include "sysinfo.h"
#include "serial.h"
#include "string.h"
#include "rtc.h"
#include "wcabi.h"

#define RESTORE_PATH "/restore/point.dat"
#define RESTORE_MAX_BYTES (1024 * 1024)
#define RESTORE_MAX_FILES 256
#define RESTORE_NAME 64

static char snap[RESTORE_MAX_BYTES];
static char snap_names[RESTORE_MAX_FILES][RESTORE_NAME];
static int snap_off[RESTORE_MAX_FILES];
static int snap_len[RESTORE_MAX_FILES];
static char cur_names[RESTORE_MAX_FILES][RESTORE_NAME];

static void rs_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void rs_put(char **q, const char *s)
{
    while (s && *s) *(*q)++ = *s++;
}

static void rs_dec(char **q, unsigned long v)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) *(*q)++ = t[--n];
}

static int rs_starts(const char *s, const char *p)
{
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static int rs_is_dir_flag(const struct wc_dirent *de)
{
    return (de->flags & WC_ENTRY_DIR) != 0;
}

/* Only the writable store: vfs_dirent() lists the tmpfs entries first. */
static int rs_store_count(void)
{
    return (int)tmpfs_count();
}

static int rs_put_file(const char *name, const char *data, int len)
{
    int idx = tmpfs_lookup(name);
    if (idx < 0) idx = tmpfs_create(name);
    if (idx < 0) return -1;
    tmpfs_set_owner(idx, "");
    tmpfs_truncate(idx);
    if (len > 0 && tmpfs_write(idx, 0, data, (uint64_t)len) != (int64_t)len)
        return -1;
    return 0;
}

static void rs_stamp(char *out, int cap)
{
    int hh = -1, mm = -1, dd = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, NULL);
    if (rtc_today(&dd, &mo, &yr) && hh >= 0 && mm >= 0) {
        int n = 0;
        const int vals[5] = { yr, mo, dd, hh, mm };
        const int wids[5] = { 4, 2, 2, 2, 2 };
        const char seps[5] = { '-', '-', ' ', ':', 0 };
        for (int k = 0; k < 5; k++) {
            int v = vals[k], w = wids[k], div = 1;
            for (int q = 1; q < w; q++) div *= 10;
            for (int q = 0; q < w; q++) {
                if (n < cap - 1) out[n++] = (char)('0' + (v / div) % 10);
                div /= 10;
            }
            if (seps[k] && n < cap - 1) out[n++] = seps[k];
        }
        out[n] = '\0';
    } else {
        rs_copy(out, cap, "date inconnue");
    }
}

int restore_point_create(void)
{
    /* Le dossier du point vit dans le magasin persistant : le creer au besoin
     * (state_save() ecrit /restore/point.dat.tmp puis renomme). */
    if (!vfs_exists("/restore"))
        vfs_mkdir("/restore");
    int nfiles = 0;
    int n = rs_store_count();
    for (int i = 0; i < n; i++) {
        struct wc_dirent de;
        if (vfs_dirent((uint64_t)i, &de) < 0) break;
        if (rs_is_dir_flag(&de)) continue;
        if (rs_starts(de.name, "restore/")) continue;
        if (de.namelen == 0 || de.namelen >= RESTORE_NAME) continue;
        if (nfiles >= RESTORE_MAX_FILES) break;
        nfiles++;
    }
    char stamp[24];
    rs_stamp(stamp, (int)sizeof stamp);
    char *q = snap;
    char *end = snap + RESTORE_MAX_BYTES - 64;
    rs_put(&q, "WCRS1\nversion=");
    rs_put(&q, wc_version());
    rs_put(&q, "\nstamp=");
    rs_put(&q, stamp);
    rs_put(&q, "\ncount=");
    rs_dec(&q, (unsigned long)nfiles);
    rs_put(&q, "\n");
    int written = 0;
    for (int i = 0; i < n && written < nfiles; i++) {
        struct wc_dirent de;
        if (vfs_dirent((uint64_t)i, &de) < 0) break;
        if (rs_is_dir_flag(&de)) continue;
        if (rs_starts(de.name, "restore/")) continue;
        if (de.namelen == 0 || de.namelen >= RESTORE_NAME) continue;
        int len = (int)de.size;
        if (len < 0 || len > TMPFS_FILE_MAX) continue;
        if (q + len + (int)de.namelen + 48 > end) {
            serial_write("restore: point too large\n");
            return -1;
        }
        rs_put(&q, "file=");
        rs_put(&q, de.name);
        rs_put(&q, " len=");
        rs_dec(&q, (unsigned long)len);
        rs_put(&q, "\n");
        if (len > 0) {
            int idx = tmpfs_lookup(de.name);
            if (idx < 0 || tmpfs_read(idx, 0, q, (uint64_t)len) != (int64_t)len) {
                serial_write("restore: point read failed /");
                serial_write(de.name);
                serial_write("\n");
                return -1;
            }
        }
        q += len;
        written++;
    }
    int total = (int)(q - snap);
    if (state_save(RESTORE_PATH, snap, total) != 0) {
        serial_write("restore: point save failed\n");
        return -1;
    }
    disk_save();
    serial_write("restore: point created files=");
    serial_write_dec((uint64_t)written);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write(" stamp=");
    serial_write(stamp);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)total);
    serial_write("\n");
    return written;
}

/* Parse the header lines: magic, version, stamp, count. */
static int rs_load_header(int *count_out, char *ver, int vcap, int *bytes_out,
                          const char **body)
{
    int len = state_load(RESTORE_PATH, snap, RESTORE_MAX_BYTES - 1);
    if (len < 8 || memcmp(snap, "WCRS1\n", 6) != 0) return -1;
    const char *p = snap + 6;
    ver[0] = '\0';
    int count = 0;
    for (int line = 0; line < 3; line++) {
        const char *ls = p;
        while (*p && *p != '\n') p++;
        const char *le = p;
        if (*p == '\n') p++;
        if (rs_starts(ls, "version=")) {
            int n = 0;
            const char *v = ls + 8;
            while (v < le && n < vcap - 1) ver[n++] = *v++;
            ver[n] = '\0';
        } else if (rs_starts(ls, "count=")) {
            const char *v = ls + 6;
            while (v < le && *v >= '0' && *v <= '9') { count = count * 10 + (*v - '0'); v++; }
        }
    }
    *count_out = count;
    if (bytes_out) *bytes_out = len;
    if (body) *body = p;
    return 0;
}

int restore_point_info(char *ver, int vcap, int *files_out, int *bytes_out)
{
    if (state_load(RESTORE_PATH, snap, 16) < 0) return -1;
    if (state_load(RESTORE_PATH, snap, RESTORE_MAX_BYTES - 1) < 8) return -1;
    if (memcmp(snap, "WCRS1\n", 6) != 0) return -1;
    int count = 0;
    if (rs_load_header(&count, ver, vcap, bytes_out, NULL) != 0) return -1;
    if (files_out) *files_out = count;
    return 0;
}

int restore_point_restore(void)
{
    int count = 0;
    char ver[32];
    const char *p = NULL;
    if (rs_load_header(&count, ver, (int)sizeof ver, NULL, &p) != 0) {
        serial_write("restore: no restore point\n");
        return -1;
    }
    if (count < 0 || count > RESTORE_MAX_FILES) count = 0;
    /* Index the snapshot entries without touching the store yet. */
    int nsnap = 0;
    const char *q = p;
    for (int i = 0; i < count; i++) {
        if (!rs_starts(q, "file=")) break;
        q += 5;
        const char *ns = q;
        while (*q && *q != ' ' && *q != '\n') q++;
        int nl = (int)(q - ns);
        if (nl <= 0 || nl >= RESTORE_NAME) break;
        for (int k = 0; k < nl; k++) snap_names[nsnap][k] = ns[k];
        snap_names[nsnap][nl] = '\0';
        if (!rs_starts(q, " len=")) break;
        q += 5;
        int len = 0;
        while (*q >= '0' && *q <= '9') { len = len * 10 + (*q - '0'); q++; }
        if (*q != '\n') break;
        q++;
        snap_off[nsnap] = (int)(q - snap);
        snap_len[nsnap] = len;
        q += len;
        nsnap++;
    }
    if (nsnap <= 0) {
        serial_write("restore: point empty or invalid\n");
        return -1;
    }
    /* Files added after the point (outside /restore) are removed. */
    int ncur = 0;
    int n = rs_store_count();
    for (int i = 0; i < n && ncur < RESTORE_MAX_FILES; i++) {
        struct wc_dirent de;
        if (vfs_dirent((uint64_t)i, &de) < 0) break;
        if (rs_is_dir_flag(&de)) continue;
        if (rs_starts(de.name, "restore/")) continue;
        if (de.namelen == 0 || de.namelen >= RESTORE_NAME) continue;
        rs_copy(cur_names[ncur], RESTORE_NAME, de.name);
        ncur++;
    }
    int removed = 0;
    for (int i = 0; i < ncur; i++) {
        int keep = 0;
        for (int k = 0; k < nsnap; k++)
            if (strcmp(cur_names[i], snap_names[k]) == 0) { keep = 1; break; }
        if (keep) continue;
        if (tmpfs_remove(cur_names[i]) == 0) {
            removed++;
            serial_write("restore: removed /");
            serial_write(cur_names[i]);
            serial_write("\n");
        }
    }
    int restored = 0;
    for (int i = 0; i < nsnap; i++) {
        if (rs_put_file(snap_names[i], snap + snap_off[i], snap_len[i]) != 0) {
            serial_write("restore: restore failed /");
            serial_write(snap_names[i]);
            serial_write("\n");
            continue;
        }
        restored++;
        serial_write("restore: restored /");
        serial_write(snap_names[i]);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)snap_len[i]);
        serial_write("\n");
    }
    if (ver[0]) wc_version_set(ver);
    disk_save();
    serial_write("restore: point restored files=");
    serial_write_dec((uint64_t)restored);
    serial_write(" removed=");
    serial_write_dec((uint64_t)removed);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write("\n");
    return restored;
}
