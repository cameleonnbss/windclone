/* WindClone — staged update packages. See update.h.
 * SPDX-License-Identifier: MIT */
#include "update.h"
#include "vfs.h"
#include "tmpfs.h"
#include "disk.h"
#include "state.h"
#include "sysinfo.h"
#include "serial.h"
#include "string.h"
#include "kassert.h"
#include "rtc.h"
#include "version.h"

/* Update journal: copied with the payload into the persistent store at
 * var/log/update.log before the staged package is removed. */
static char upd_journal[4096];
static int upd_jn;

static void jput(const char *s)
{
    while (s && *s && upd_jn < (int)sizeof upd_journal - 2)
        upd_journal[upd_jn++] = *s++;
}

static void jput_dec(unsigned long v)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && upd_jn < (int)sizeof upd_journal - 2)
        upd_journal[upd_jn++] = t[--n];
}

static void jstamp(void)
{
    int hh = -1, mm = -1, dd = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, NULL);
    if (rtc_today(&dd, &mo, &yr) && hh >= 0 && mm >= 0) {
        char b[32];
        int n = 0;
        const int vals[5] = { yr, mo, dd, hh, mm };
        const int wids[5] = { 4, 2, 2, 2, 2 };
        const char seps[5] = { '-', '-', ' ', ':', 0 };
        for (int k = 0; k < 5; k++) {
            int v = vals[k], w = wids[k], div = 1;
            for (int q = 1; q < w; q++) div *= 10;
            for (int q = 0; q < w; q++) {
                b[n++] = (char)('0' + (v / div) % 10);
                div /= 10;
            }
            if (seps[k]) b[n++] = seps[k];
        }
        b[n] = '\0';
        jput("[");
        jput(b);
        jput("] ");
    } else {
        jput("[unknown] ");
    }
}

static void copy_txt(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* Numeric dotted version compare: >0 when a is newer, <0 when older. */
static int ver_cmp(const char *a, const char *b)
{
    while (*a || *b) {
        unsigned long va = 0, vb = 0;
        while (*a >= '0' && *a <= '9') va = va * 10 + (unsigned long)(*a++ - '0');
        while (*b >= '0' && *b <= '9') vb = vb * 10 + (unsigned long)(*b++ - '0');
        if (va != vb) return va > vb ? 1 : -1;
        if (*a == '.') a++;
        if (*b == '.') b++;
        if (!*a && !*b) break;
        if ((*a < '0' || *a > '9') && *a) return -1;
        if ((*b < '0' || *b > '9') && *b) return 1;
    }
    return 0;
}

/* src/kernel/rust/wc_update.rs: header parsing, version/length checks and SHA-256 over
 * the payload are implemented in no_std Rust and reached through this C ABI. */
extern int wc_upd_verify(const uint8_t *buf, int len, char *ver_out,
                         int ver_cap, int *payload_off, int *payload_len);

int update_verify_package(const uint8_t *buf, int len,
                          char *ver_out, int ver_cap,
                          int *payload_off, int *payload_len)
{
    return wc_upd_verify(buf, len, ver_out, ver_cap, payload_off, payload_len);
}

/* Boot self-test: a one-byte package with SHA-256("x") must verify; a bad
 * magic, a wrong length and a corrupted payload must each fail with the same
 * codes the Update page and boot apply path check. */
void update_rust_selftest(void)
{
    static const char pkg[] =
        "WCUPD1\n"
        "version=0.1.999\n"
        "sha256=2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881\n"
        "length=1\n"
        "\n"
        "x";
    char ver[32];
    int off = 0, plen = 0;
    int r = update_verify_package((const uint8_t *)pkg, (int)sizeof pkg - 1,
                                  ver, (int)sizeof ver, &off, &plen);
    if (r != UPDATE_VERIFY_OK || strcmp(ver, "0.1.999") != 0 ||
        plen != 1 || pkg[off] != 'x') {
        serial_write("rust: wc_update selftest valid package failed\n");
        panic("rust: wc_update selftest failed");
    }
    char bad[sizeof pkg];
    memcpy(bad, pkg, sizeof pkg);
    bad[0] = 'X';
    if (update_verify_package((const uint8_t *)bad, (int)sizeof pkg - 1,
                              ver, (int)sizeof ver, &off, &plen) != UPDATE_VERIFY_FORMAT) {
        serial_write("rust: wc_update selftest bad magic failed\n");
        panic("rust: wc_update selftest failed");
    }
    memcpy(bad, pkg, sizeof pkg);
    bad[sizeof pkg - 2] = 'y';            /* payload byte before NUL */
    if (update_verify_package((const uint8_t *)bad, (int)sizeof pkg - 1,
                              ver, (int)sizeof ver, &off, &plen) != UPDATE_VERIFY_HASH) {
        serial_write("rust: wc_update selftest bad hash failed\n");
        panic("rust: wc_update selftest failed");
    }
    static const char badlen[] =
        "WCUPD1\nversion=0.1.999\n"
        "sha256=2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881\n"
        "length=99\n\nx";
    if (update_verify_package((const uint8_t *)badlen, (int)sizeof badlen - 1,
                              ver, (int)sizeof ver, &off, &plen) != UPDATE_VERIFY_LENGTH) {
        serial_write("rust: wc_update selftest bad length failed\n");
        panic("rust: wc_update selftest failed");
    }
    serial_write("rust: wc_update selftest (WCUPD1 header + SHA-256 payload verifier)\n");
    serial_write("rust: valid package ok; rejected bad magic, bad length and corrupted payload\n");
    serial_write("step: rust update ok (wc_update no_std package verifier for update.c)\n");
}

/* --- transactional apply: backup before write, rollback on any failure --- */

#define UPD_BACKUP_MAX 24
#define UPD_BACKUP_POOL (160 * 1024)
struct upd_bak {
    char name[TMPFS_NAME_MAX];
    int existed;
    int len;
    int off;
};
static struct upd_bak backups[UPD_BACKUP_MAX];
static int nback;
static uint8_t backup_pool[UPD_BACKUP_POOL];
static int backup_used;
static char upd_current[32];
static const char *upd_fail_reason;
static int upd_restored;

static int read_vfs_file(const char *name, uint8_t *buf, int cap)
{
    char path[TMPFS_NAME_MAX + 2];
    path[0] = '/';
    copy_txt(path + 1, (int)sizeof path - 1, name);
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int have = 0;
    while (have < cap) {
        int64_t got = vfs_read(fd, buf + have, (uint64_t)(cap - have));
        if (got <= 0) break;
        have += (int)got;
    }
    vfs_close(fd);
    return have;
}

static int backup_before(const char *name)
{
    for (int i = 0; i < nback; i++)
        if (strcmp(backups[i].name, name) == 0) return 0;
    if (nback >= UPD_BACKUP_MAX) { upd_fail_reason = "backup-ledger-full"; return -1; }
    struct upd_bak *b = &backups[nback];
    copy_txt(b->name, (int)sizeof b->name, name);
    b->off = backup_used;
    b->len = 0;
    b->existed = 0;
    int room = UPD_BACKUP_POOL - backup_used;
    int got = read_vfs_file(name, backup_pool + backup_used, room);
    if (got >= 0) {
        b->existed = 1;
        b->len = got;
        backup_used += got;
    } else if (got != -1) {
        upd_fail_reason = "backup-read-failed";
        return -1;
    }
    nback++;
    jstamp();
    jput("backup /");
    jput(name);
    jput(b->existed ? " bytes=" : " new");
    if (b->existed) jput_dec((unsigned long)b->len);
    jput("\n");
    return 0;
}

static void write_file_str(const char *path, const char *data, int len)
{
    int idx = tmpfs_lookup(path);
    if (idx < 0) idx = tmpfs_create(path);
    if (idx < 0) return;
    tmpfs_set_owner(idx, "");
    tmpfs_truncate(idx);
    if (len > 0) tmpfs_write(idx, 0, data, (uint64_t)len);
}

static void rollback_files(void)
{
    for (int i = nback - 1; i >= 0; i--) {
        struct upd_bak *b = &backups[i];
        if (b->existed) {
            write_file_str(b->name, (const char *)backup_pool + b->off, b->len);
            serial_write("update: restored /");
            serial_write(b->name);
            serial_write(" bytes=");
            serial_write_dec((uint64_t)b->len);
            serial_write("\n");
        } else {
            vfs_remove(b->name);
            serial_write("update: removed /");
            serial_write(b->name);
            serial_write("\n");
        }
        jstamp();
        jput("rollback restored /");
        jput(b->name);
        jput(b->existed ? " bytes=" : " removed");
        if (b->existed) jput_dec((unsigned long)b->len);
        jput("\n");
        upd_restored++;
    }
}

static void rollback_journal(const char *reason, const char *cand)
{
    if (cand && cand[0]) {
        jstamp();
        jput("update rollback reason=");
        jput(reason);
        jput(" candidate=");
        jput(cand);
        jput(" installed=");
        jput(upd_current);
        jput("\n");
    }
    jstamp();
    jput("rollback complete installed=");
    jput(upd_current);
    jput(" restored=");
    jput_dec((unsigned long)upd_restored);
    jput("\n");
    write_file_str("var/log/update.log", upd_journal, upd_jn);
}

/* Extract a ustar archive from payload into tmpfs (files only; directories
 * are implicit, as in the rest of WindClone's flat store). */
static int apply_tar(const uint8_t *tar, int len)
{
    int off = 0, files = 0;
    while (off + 512 <= len) {
        const uint8_t *h = tar + off;
        const char *name = (const char *)h;
        if (name[0] == '\0') break;
        int nlen = 0;
        while (nlen < 100 && name[nlen]) nlen++;
        int size = 0;
        for (int i = 124; i < 136; i++) {
            char ch = (char)h[i];
            if (ch == ' ' || ch == '\0') continue;
            if (ch < '0' || ch > '7') break;
            size = size * 8 + (ch - '0');
        }
        uint8_t type = h[156];
        off += 512;
        if (size < 0 || off + size > len) {
            upd_fail_reason = "truncated-archive";
            return files;
        }
        const char *p = name;
        while (p[0] == '.' && p[1] == '/') p += 2;
        while (*p == '/') p++;
        int plen = 0;
        while (p[plen] && plen < 100) plen++;
        int is_dir = (type == '5') || (plen > 0 && p[plen - 1] == '/');
        if (!is_dir && p[0]) {
            if (plen >= TMPFS_NAME_MAX) {
                upd_fail_reason = "name-too-long";
                return files;
            }
            if (size > TMPFS_FILE_MAX) {
                upd_fail_reason = "file-too-large";
                return files;
            }
            char dst[TMPFS_NAME_MAX];
            int n = 0;
            while (p[n] && n < TMPFS_NAME_MAX - 1) { dst[n] = p[n]; n++; }
            dst[n] = '\0';
            if (backup_before(dst) != 0) return files;
            int idx = tmpfs_lookup(dst);
            if (idx < 0) idx = tmpfs_create(dst);
            if (idx < 0) {
                upd_fail_reason = "create-failed";
                return files;
            }
            tmpfs_set_owner(idx, "");
            tmpfs_truncate(idx);
            if (size > 0 && tmpfs_write(idx, 0, tar + off, (uint64_t)size) != (int64_t)size) {
                upd_fail_reason = "write-failed";
                return files;
            }
            files++;
            jstamp();
            jput("installed /");
            jput(dst);
            jput(" bytes=");
            jput_dec((unsigned long)size);
            jput("\n");
            serial_write("update: installed /");
            serial_write(dst);
            serial_write("\n");
        }
        off += (size + 511) & ~511;
    }
    return files;
}

void update_boot(void)
{
    nback = 0;
    backup_used = 0;
    upd_restored = 0;
    upd_fail_reason = NULL;

    /* 1. Restore the installed version (if an update changed it). */
    char ver[32];
    int vlen = state_load("/etc/version", ver, (int)sizeof ver);
    if (vlen > 0) {
        /* Tolerate a trailing newline left by a manual edit or shell echo. */
        while (vlen > 0 && (ver[vlen - 1] == '\n' || ver[vlen - 1] == '\r' ||
                            ver[vlen - 1] == ' ' || ver[vlen - 1] == '\t'))
            ver[--vlen] = '\0';
    }
    if (vlen > 0 && wc_version_valid(ver)) {
        /* A persistent /etc/version only wins when it is newer than the
         * image: an old installed value must not freeze About on an older
         * release after the ISO itself has advanced. */
        if (ver_cmp(ver, WC_VERSION) > 0) {
            wc_version_set(ver);
        } else if (ver_cmp(ver, WC_VERSION) < 0) {
            serial_write("update: stale /etc/version ");
            serial_write(ver);
            serial_write(" ignored compiled=");
            serial_write(WC_VERSION);
            serial_write("\n");
            wc_version_set(WC_VERSION);
        } else {
            wc_version_set(ver);
        }
    } else {
        wc_version_set(WC_VERSION);
        serial_write("update: runtime version default\n");
    }
    copy_txt(upd_current, (int)sizeof upd_current, wc_version());

    /* 2. Apply a staged package, if any. */
    int64_t fd = vfs_open("/update/staged.pkg");
    if (fd < 0) {
        serial_write("update: no staged package\n");
        return;
    }
    static uint8_t buf[128 * 1024];
    int have = 0;
    while (have < (int)sizeof buf) {
        int64_t got = vfs_read(fd, buf + have, (uint64_t)(sizeof buf - have));
        if (got <= 0) break;
        have += (int)got;
    }
    vfs_close(fd);
    serial_write("update: applying staged size=");
    serial_write_dec((uint64_t)have);
    serial_write("\n");

    char pver[32];
    int poff = 0, plen = 0;
    int r = update_verify_package(buf, have, pver, (int)sizeof pver, &poff, &plen);
    upd_jn = 0;
    if (r != UPDATE_VERIFY_OK) {
        const char *reason = r == UPDATE_VERIFY_HASH ? "sha256-mismatch" : "verify-failed";
        serial_write("update: verify failed code=");
        serial_write_dec((uint64_t)(-r));
        serial_write("\n");
        serial_write("update: staged package rejected\n");
        serial_write("update: rollback reason=");
        serial_write(reason);
        serial_write(" installed=");
        serial_write(upd_current);
        serial_write("\n");
        upd_restored = 0;
        rollback_journal(reason, pver[0] ? pver : "");
        vfs_remove("/update/staged.pkg");
        wc_version_set(upd_current);
        disk_save();
        serial_write("update: journal=/var/log/update.log bytes=");
        serial_write_dec((uint64_t)upd_jn);
        serial_write("\n");
        serial_write("update: rollback complete installed=");
        serial_write(upd_current);
        serial_write("\n");
        return;
    }
    serial_write("update: verified sha256 ok version=");
    serial_write(pver);
    serial_write(" payload=");
    serial_write_dec((uint64_t)plen);
    serial_write("\n");

    /* Pre-install version gate: never install an older or equal version. */
    if (ver_cmp(pver, upd_current) <= 0) {
        upd_restored = 0;
        serial_write("update: rollback reason=version-not-newer candidate=");
        serial_write(pver);
        serial_write(" installed=");
        serial_write(upd_current);
        serial_write("\n");
        rollback_journal("version-not-newer", pver);
        vfs_remove("/update/staged.pkg");
        wc_version_set(upd_current);
        disk_save();
        serial_write("update: journal=/var/log/update.log bytes=");
        serial_write_dec((uint64_t)upd_jn);
        serial_write("\n");
        serial_write("update: rollback complete installed=");
        serial_write(upd_current);
        serial_write("\n");
        return;
    }

    jstamp();
    jput("update start version=");
    jput(pver);
    jput(" installed=");
    jput(upd_current);
    jput(" payload=");
    jput_dec((unsigned long)plen);
    jput("\n");
    if (backup_before("etc/version") != 0) {
        upd_fail_reason = upd_fail_reason ? upd_fail_reason : "backup-failed";
    }
    int files = 0;
    if (!upd_fail_reason)
        files = apply_tar(buf + poff, plen);
    if (!upd_fail_reason && files == 0)
        upd_fail_reason = "empty-archive";
    if (!upd_fail_reason) {
        write_file_str("etc/version", pver, (int)strlen(pver));
        jstamp();
        jput("installed /etc/version bytes=");
        jput_dec((unsigned long)strlen(pver));
        jput("\n");
        char back[32];
        int bn = read_vfs_file("etc/version", (uint8_t *)back, (int)sizeof back - 1);
        if (bn >= 0) back[bn] = '\0';
        if (bn < 0 || strcmp(back, pver) != 0)
            upd_fail_reason = "post-version-mismatch";
        else if (ver_cmp(pver, upd_current) <= 0)
            upd_fail_reason = "version-not-newer";
    }
    if (upd_fail_reason) {
        serial_write("update: apply failed reason=");
        serial_write(upd_fail_reason);
        serial_write("\n");
        rollback_files();
        serial_write("update: rollback reason=");
        serial_write(upd_fail_reason);
        serial_write(" installed=");
        serial_write(upd_current);
        serial_write("\n");
        rollback_journal(upd_fail_reason, pver);
        vfs_remove("/update/staged.pkg");
        wc_version_set(upd_current);
        disk_save();
        serial_write("update: journal=/var/log/update.log bytes=");
        serial_write_dec((uint64_t)upd_jn);
        serial_write("\n");
        serial_write("update: rollback complete installed=");
        serial_write(upd_current);
        serial_write("\n");
        return;
    }

    jstamp();
    jput("applied version=");
    jput(pver);
    jput(" files=");
    jput_dec((unsigned long)(files + 1));
    jput(" reboot=done\n");
    write_file_str("var/log/update.log", upd_journal, upd_jn);
    vfs_remove("/update/staged.pkg");
    wc_version_set(pver);
    disk_save();
    serial_write("update: journal=/var/log/update.log bytes=");
    serial_write_dec((uint64_t)upd_jn);
    serial_write("\n");
    serial_write("update: installed files=");
    serial_write_dec((uint64_t)files);
    serial_write("\n");
    serial_write("update: applied version=");
    serial_write(pver);
    serial_write(" reboot=done\n");
}
