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
        if (off + size > len) break;
        const char *p = name;
        while (p[0] == '.' && p[1] == '/') p += 2;
        while (*p == '/') p++;
        int plen = 0;
        while (p[plen] && plen < 100) plen++;
        int is_dir = (type == '5') || (plen > 0 && p[plen - 1] == '/');
        if (!is_dir && p[0] && size <= TMPFS_FILE_MAX) {
            char dst[TMPFS_NAME_MAX];
            int n = 0;
            while (p[n] && n < TMPFS_NAME_MAX - 1) { dst[n] = p[n]; n++; }
            dst[n] = '\0';
            if (n > 0) {
                int idx = tmpfs_lookup(dst);
                if (idx < 0) idx = tmpfs_create(dst);
                if (idx >= 0) {
                    tmpfs_set_owner(idx, "");
                    tmpfs_truncate(idx);
                    if (size > 0) tmpfs_write(idx, 0, tar + off, (uint64_t)size);
                    files++;
                    serial_write("update: installed /");
                    serial_write(dst);
                    serial_write("\n");
                }
            }
        }
        off += (size + 511) & ~511;
    }
    return files;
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

void update_boot(void)
{
    /* 1. Restore the installed version (if an update changed it). */
    char ver[32];
    int vlen = state_load("/etc/version", ver, (int)sizeof ver);
    if (vlen > 0 && wc_version_valid(ver))
        wc_version_set(ver);
    else
        serial_write("update: runtime version default\n");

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
    if (r != UPDATE_VERIFY_OK) {
        serial_write("update: verify failed code=");
        serial_write_dec((uint64_t)(-r));
        serial_write("\n");
        serial_write("update: staged package rejected\n");
        vfs_remove("/update/staged.pkg");
        disk_save();
        return;
    }
    serial_write("update: verified sha256 ok version=");
    serial_write(pver);
    serial_write(" payload=");
    serial_write_dec((uint64_t)plen);
    serial_write("\n");
    int files = apply_tar(buf + poff, plen);
    write_file_str("etc/version", pver, (int)strlen(pver));
    vfs_remove("/update/staged.pkg");
    wc_version_set(pver);
    disk_save();
    serial_write("update: installed files=");
    serial_write_dec((uint64_t)files);
    serial_write("\n");
    serial_write("update: applied version=");
    serial_write(pver);
    serial_write(" reboot=done\n");
}
