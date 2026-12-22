/* WindClone — persistent small files shared by applications.
 * Writes through the VFS (which mirrors tmpfs files to the data disk) and
 * mirrors to the first FAT volume when the machine boots without one, the
 * same rule settings.c uses for /settings.ini. */
#include <stdint.h>
#include "state.h"
#include "disk.h"
#include "fat.h"
#include "fat16.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "tmpfs.h"

int state_load(const char *path, char *buf, int cap)
{
    if (!path || !buf || cap < 2) return -1;
    int64_t fd = vfs_open(path);
    int have = 0;
    if (fd >= 0) {
        while (have < cap - 1) {
            int64_t got = vfs_read(fd, buf + have, (uint64_t)(cap - 1 - have));
            if (got <= 0) break;
            have += (int)got;
        }
        vfs_close(fd);
    }
    if (have == 0 && fat_volume_count() > 0) {
        uint32_t fat_have = 0;
        int r = fat_read_file(0, path, buf, (uint32_t)(cap - 1), &fat_have);
        if (r >= 0 && fat_have > 0) have = (int)fat_have;
    }
    if (have == 0) {
        /* an empty existing file is still a valid state */
        if (fd >= 0) { buf[0] = '\0'; return 0; }
        return -1;
    }
    if (have > cap - 1) have = cap - 1;
    buf[have] = '\0';
    return have;
}

int state_save(const char *path, const char *data, int len)
{
    if (!path || len < 0 || (!data && len > 0)) return -1;
    char tmp[96];
    int ti = 0;
    while (path[ti] && ti < 80) { tmp[ti] = path[ti]; ti++; }
    const char *suffix = ".tmp";
    for (int i = 0; suffix[i] && ti < 94; i++) tmp[ti++] = suffix[i];
    tmp[ti] = '\0';
    vfs_remove(tmp);
    int64_t fd = vfs_open_flags(tmp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    if (len > 0 && vfs_write(fd, data, (uint64_t)len) != len) {
        vfs_close(fd);
        vfs_remove(tmp);
        return -1;
    }
    vfs_close(fd);
    vfs_remove(path);
    if (vfs_rename(tmp, path) != 0) {
        /* fall back to a direct write if rename is not available */
        fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0) return -1;
        if (len > 0) vfs_write(fd, data, (uint64_t)len);
        vfs_close(fd);
        vfs_remove(tmp);
    }
    /* Global state files stay shared (owner ""), while files under /Users/
     * keep the current account as their owner for per-user isolation. */
    if (strncmp(path, "/Users/", 7) != 0) {
        char flat[96]; int fi = 0;
        const char *pp = path;
        while (*pp == '/') pp++;
        while (*pp && fi < 94) flat[fi++] = *pp++;
        flat[fi] = '\0';
        int idx = tmpfs_lookup(flat);
        if (idx >= 0) tmpfs_set_owner(idx, "");
    }
    disk_save();
    if (!disk_present() && fat_volume_count() > 0) {
        int fr = fat_write_file(0, path, data ? data : "", (uint32_t)len);
        if (fr != FAT_OK) serial_write("state: fat write failed\n");
    }
    return 0;
}

int state_remove(const char *path)
{
    if (!path || !path[0]) return -1;
    if (vfs_remove(path) < 0) return -1;
    disk_save();
    if (!disk_present() && fat_volume_count() > 0)
        fat_delete(0, path);
    return 0;
}

int state_rename(const char *from, const char *to)
{
    if (!from || !to || !from[0] || !to[0]) return -1;
    if (vfs_exists(to)) return -1;
    if (vfs_rename(from, to) < 0) return -1;
    disk_save();
    return 0;
}
