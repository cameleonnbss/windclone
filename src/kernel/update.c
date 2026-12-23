/* WindClone — staged update packages. See update.h.
 * SPDX-License-Identifier: MIT */
#include "update.h"
#include "vfs.h"
#include "tmpfs.h"
#include "disk.h"
#include "state.h"
#include "sha256.h"
#include "sysinfo.h"
#include "serial.h"
#include "string.h"

static const char *hexd = "0123456789abcdef";

/* Parse one header line "key=value\n" from buf[pos..len]. Returns 1 and
 * advances pos past the newline when found, 0 when no more lines. */
static int next_line(const uint8_t *buf, int len, int *pos, char *line, int cap)
{
    int p = *pos, n = 0;
    if (p >= len) return 0;
    while (p < len && buf[p] != '\n' && n < cap - 1) line[n++] = (char)buf[p++];
    line[n] = '\0';
    if (p < len && buf[p] == '\n') p++;
    *pos = p;
    if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
    return 1;
}

int update_verify_package(const uint8_t *buf, int len,
                          char *ver_out, int ver_cap,
                          int *payload_off, int *payload_len)
{
    if (!buf || len < 16 || !ver_out || ver_cap < 2)
        return UPDATE_VERIFY_FORMAT;
    int pos = 0;
    char line[160];
    if (!next_line(buf, len, &pos, line, sizeof line)) return UPDATE_VERIFY_FORMAT;
    if (strcmp(line, "WCUPD1") != 0) return UPDATE_VERIFY_FORMAT;

    char ver[24]; ver[0] = '\0';
    char sha[72]; sha[0] = '\0';
    int plen = -1;
    while (next_line(buf, len, &pos, line, sizeof line)) {
        if (line[0] == '\0') break;             /* blank line before payload */
        if (strncmp(line, "version=", 8) == 0) {
            int i = 0;
            while (line[8 + i] && i < (int)sizeof ver - 1) { ver[i] = line[8 + i]; i++; }
            ver[i] = '\0';
        } else if (strncmp(line, "sha256=", 7) == 0) {
            int i = 0;
            while (line[7 + i] && i < (int)sizeof sha - 1) { sha[i] = line[7 + i]; i++; }
            sha[i] = '\0';
        } else if (strncmp(line, "length=", 7) == 0) {
            plen = 0;
            const char *q = line + 7;
            while (*q >= '0' && *q <= '9') { plen = plen * 10 + (*q - '0'); q++; }
        }
    }
    if (!wc_version_valid(ver) || plen < 0) return UPDATE_VERIFY_FORMAT;
    if (plen == 0 || pos + plen > len) return UPDATE_VERIFY_LENGTH;

    uint8_t digest[32];
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, buf + pos, (size_t)plen);
    sha256_final(&c, digest);
    char got[65];
    for (int i = 0; i < 32; i++) {
        got[i * 2] = hexd[digest[i] >> 4];
        got[i * 2 + 1] = hexd[digest[i] & 15];
    }
    got[64] = '\0';
    if (strcmp(got, sha) != 0) return UPDATE_VERIFY_HASH;

    int i = 0;
    while (ver[i] && i < ver_cap - 1) { ver_out[i] = ver[i]; i++; }
    ver_out[i] = '\0';
    if (payload_off) *payload_off = pos;
    if (payload_len) *payload_len = plen;
    return UPDATE_VERIFY_OK;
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
