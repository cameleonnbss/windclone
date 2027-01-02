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
#include "initrd.h"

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


/* Desinstallation depuis Parametres (issue #310) : quand /uninstalled.ini est
 * enregistre, la base winget /var/lib/winget/installed.db (une ligne par
 * paquet : nom version chemin1 chemin2 ...) perd l'enregistrement du dernier
 * paquet ajoute et chaque chemin qu'il listait est supprime ou masque. */
static void state_winget_prune(const char *data, int len)
{
    char name[32];
    int nn = 0, last = -1;
    for (int i = 0; i + 4 <= len; i++)
        if (strncmp(data + i, "app=", 4) == 0) last = i + 4;
    if (last < 0) return;
    while (last + nn < len && data[last + nn] != '\n' && data[last + nn] != '\r' && nn < 31) {
        name[nn] = data[last + nn];
        nn++;
    }
    name[nn] = '\0';
    if (nn == 0) return;
    static char wdb[8192], wout[8192];
    int wn = state_load("/var/lib/winget/installed.db", wdb, (int)sizeof wdb);
    if (wn <= 0) return;
    int on = 0, removed = 0, nfiles = 0;
    int i = 0;
    while (i < wn) {
        int ls = i;
        while (i < wn && wdb[i] != '\n') i++;
        int le = i;
        if (i < wn) i++;
        int k = ls;
        while (k < le && wdb[k] != ' ' && wdb[k] != '\t' && wdb[k] != '\r') k++;
        int nl = k - ls;
        int same = (nl == nn);
        for (int q = 0; same && q < nl; q++)
            if (wdb[ls + q] != name[q]) same = 0;
        if (!same) {
            for (int q = ls; q < le && on < (int)sizeof wout - 2; q++) wout[on++] = wdb[q];
            if (on < (int)sizeof wout - 2) wout[on++] = '\n';
            continue;
        }
        removed = 1;
        int p = k, first = 1;
        while (p < le) {
            while (p < le && (wdb[p] == ' ' || wdb[p] == '\t')) p++;
            int ps = p;
            while (p < le && wdb[p] != ' ' && wdb[p] != '\t' && wdb[p] != '\r') p++;
            int pl = p - ps;
            if (pl <= 0) break;
            if (first) { first = 0; continue; } /* saute la version */
            if (pl > 61) continue;
            char fp[64];
            int fq = 0;
            if (wdb[ps] != '/') fp[fq++] = '/';
            for (int q = 0; q < pl; q++) fp[fq++] = wdb[ps + q];
            fp[fq] = '\0';
            int gone = 0;
            if (vfs_remove(fp) == 0) gone = 1;
            else if (initrd_find(fp) != NULL || vfs_exists(fp)) { initrd_hide(fp); gone = 1; }
            if (gone) {
                nfiles++;
                serial_write("settings: winget file removed ");
                serial_write(fp);
                serial_write("\n");
            }
        }
    }
    if (removed) {
        state_save("/var/lib/winget/installed.db", wout, on);
        serial_write("settings: winget record removed ");
        serial_write(name);
        serial_write(" files=");
        serial_write_dec((uint64_t)nfiles);
        serial_write(" db=");
        serial_write_dec((uint64_t)on);
        serial_write("\n");
    }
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
    if (strcmp(path, "/uninstalled.ini") == 0)
        state_winget_prune(data ? data : "", len);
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
