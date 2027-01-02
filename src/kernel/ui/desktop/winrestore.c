/* WindClone — points de restauration et desinstallation de mise a jour.
 *
 * Un point est une copie reelle des fichiers systeme du magasin tmpfs
 * (etc/, Windows/, settings.ini, startup.ini) rangee sous
 * restore/<id>/<nom> avec un manifeste restore/<id>/manifest. Restaurer
 * reecrit les fichiers sauvegardes et supprime ceux apparus depuis le point.
 * Avant chaque application de paquet, un point "pre" est cree : la touche U
 * de l'ecran Mise a jour restaure ce point et revient a la version d'avant.
 * SPDX-License-Identifier: MIT */
#include "winupdate.h"
#include "winupdate_internal.h"
#include "serial.h"
#include "tmpfs.h"
#include "string.h"
#include "disk.h"
#include "sysinfo.h"
#include "version.h"
#include "rtc.h"

#define WR_ID_MAX 8
#define WR_MAN_MAX 4096

static int slen(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void wcp(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void wap(char *d, int cap, const char *s)
{
    int n = slen(d);
    while (s && *s && n < cap - 1) d[n++] = *s++;
    d[n] = '\0';
}
static void wapdec(char *d, int cap, unsigned long v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && slen(d) < cap - 1) { int l = slen(d); d[l] = t[--n]; d[l + 1] = '\0'; }
}
static int sw(const char *s, const char *pre)
{
    while (*pre) { if (*s++ != *pre++) return 0; }
    return 1;
}
static int is_sys(const char *nm)
{
    if (nm == NULL) return 0;
    if (sw(nm, "restore/") || sw(nm, "wbak/")) return 0;
    if (sw(nm, "etc/") || sw(nm, "Windows/")) return 1;
    if (strcmp(nm, "settings.ini") == 0 || strcmp(nm, "startup.ini") == 0) return 1;
    return 0;
}
static void bak_name(char *out, int cap, const char *id, const char *name)
{
    out[0] = '\0';
    wap(out, cap, "restore/");
    wap(out, cap, id);
    wap(out, cap, "/");
    wap(out, cap, name);
}
static void cleanup_point(const char *id)
{
    char pre[TMPFS_NAME_MAX];
    pre[0] = '\0';
    wap(pre, (int)sizeof pre, "restore/");
    wap(pre, (int)sizeof pre, id);
    wap(pre, (int)sizeof pre, "/");
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (nm && sw(nm, pre)) {
            tmpfs_set_owner(i, "");
            tmpfs_remove(nm);
        }
    }
}

int wr_snapshot_create(const char *id)
{
    cleanup_point(id);
    char man[WR_MAN_MAX];
    man[0] = '\0';
    int files = 0, bytes = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (!is_sys(nm)) continue;
        if (tmpfs_isdir(nm) == 1) continue;
        int sz = (int)tmpfs_size(i);
        if (sz < 0 || sz > 8192) continue;
        static uint8_t tmp[8192];
        int got = wu_store_read(nm, tmp, (int)sizeof tmp);
        if (got < 0) continue;
        char dst[TMPFS_NAME_MAX];
        bak_name(dst, (int)sizeof dst, id, nm);
        if (slen(dst) >= TMPFS_NAME_MAX) continue;
        if (wu_store_write(dst, tmp, got) != 0) continue;
        if (slen(man) + slen(nm) + 8 < WR_MAN_MAX) {
            wap(man, (int)sizeof man, "f ");
            wap(man, (int)sizeof man, nm);
            wap(man, (int)sizeof man, "\n");
        }
        files++;
        bytes += got;
    }
    wap(man, (int)sizeof man, "date ");
    {
        int hh = 0, mm = 0, dd = 0, mo = 0, yr = 0;
        rtc_now(&hh, &mm, 0);
        if (rtc_today(&dd, &mo, &yr)) {
            char db[24]; int dn = 0;
            const int vals[5] = { yr, mo, dd, hh, mm };
            const int wids[5] = { 4, 2, 2, 2, 2 };
            const char seps[5] = { '-', '-', ' ', ':', 0 };
            for (int k = 0; k < 5; k++) {
                int v = vals[k], w = wids[k], div = 1;
                for (int q = 1; q < w; q++) div *= 10;
                for (int q = 0; q < w; q++) { db[dn++] = (char)('0' + (v / div) % 10); div /= 10; }
                if (seps[k]) db[dn++] = seps[k];
            }
            db[dn] = '\0';
            wap(man, (int)sizeof man, db);
        } else {
            wap(man, (int)sizeof man, "inconnue");
        }
    }
    wap(man, (int)sizeof man, "\n");
    wap(man, (int)sizeof man, "version ");
    wap(man, (int)sizeof man, wc_version());
    wap(man, (int)sizeof man, "\n");
    char mpath[TMPFS_NAME_MAX];
    bak_name(mpath, (int)sizeof mpath, id, "manifest");
    wu_store_write(mpath, (const uint8_t *)man, slen(man));
    serial_write("winrestore: point created id=");
    serial_write(id);
    serial_write(" files=");
    serial_write_dec((uint64_t)files);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)bytes);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write("\n");
    return files;
}

int wr_restore(const char *id)
{
    char mpath[TMPFS_NAME_MAX];
    bak_name(mpath, (int)sizeof mpath, id, "manifest");
    static char man[WR_MAN_MAX];
    int mlen = wu_store_read(mpath, (uint8_t *)man, WR_MAN_MAX - 1);
    if (mlen <= 0) {
        serial_write("winrestore: no point id=");
        serial_write(id);
        serial_write("\n");
        return -1;
    }
    man[mlen] = '\0';
    char names[24][64];
    int nnames = 0;
    char ver[32];
    ver[0] = '\0';
    int p = 0;
    while (p < mlen) {
        int q = p;
        while (q < mlen && man[q] != '\n') q++;
        if (q - p > 2 && man[p] == 'f' && man[p + 1] == ' ' && nnames < 24) {
            int k = p + 2, n = 0;
            while (k < q && n < 63) names[nnames][n++] = man[k++];
            names[nnames][n] = '\0';
            nnames++;
        } else if (q - p > 8 && man[p] == 'v' && man[p + 1] == 'e' &&
                   strncmp(man + p, "version ", 8) == 0) {
            int k = p + 8, n = 0;
            while (k < q && n < 31) ver[n++] = man[k++];
            ver[n] = '\0';
        }
        p = q + 1;
    }

    int restored = 0, removed = 0;
    /* 1. Supprimer les fichiers systeme apparus depuis le point. */
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (!is_sys(nm)) continue;
        if (tmpfs_isdir(nm) == 1) continue;
        int keep = 0;
        for (int k = 0; k < nnames; k++)
            if (strcmp(names[k], nm) == 0) keep = 1;
        if (keep) continue;
        char copy[64];
        wcp(copy, (int)sizeof copy, nm);
        tmpfs_set_owner(i, "");
        if (tmpfs_remove(copy) == 0) {
            removed++;
            serial_write("winrestore: removed /");
            serial_write(copy);
            serial_write("\n");
        }
    }
    /* 2. Reecrire les fichiers sauvegardes. */
    static uint8_t tmp[8192];
    for (int k = 0; k < nnames; k++) {
        char src[TMPFS_NAME_MAX];
        bak_name(src, (int)sizeof src, id, names[k]);
        int got = wu_store_read(src, tmp, (int)sizeof tmp);
        if (got < 0) continue;
        if (wu_store_write(names[k], tmp, got) == 0) {
            restored++;
            serial_write("winrestore: restored /");
            serial_write(names[k]);
            serial_write(" bytes=");
            serial_write_dec((uint64_t)got);
            serial_write("\n");
        }
    }
    char cur[32];
    wcp(cur, (int)sizeof cur, wc_version());
    if (ver[0] && strcmp(ver, cur) != 0) {
        int has_ver = 0;
        for (int k = 0; k < nnames; k++)
            if (strcmp(names[k], "etc/version") == 0) has_ver = 1;
        if (!has_ver) {
            char nv[32];
            wcp(nv, (int)sizeof nv, ver);
            wu_journal_add("winrestore: version restauree");
            wc_version_set(nv);
        } else {
            wc_version_set(ver);
        }
    }
    char jl[200];
    jl[0] = '\0';
    wap(jl, (int)sizeof jl, "winrestore: restauration point ");
    wap(jl, (int)sizeof jl, id);
    wap(jl, (int)sizeof jl, " fichiers=");
    wapdec(jl, (int)sizeof jl, (unsigned long)restored);
    wap(jl, (int)sizeof jl, " supprimes=");
    wapdec(jl, (int)sizeof jl, (unsigned long)removed);
    wap(jl, (int)sizeof jl, " version=");
    wap(jl, (int)sizeof jl, wc_version());
    wu_journal_add(jl);
    disk_save();
    serial_write("winrestore: restored id=");
    serial_write(id);
    serial_write(" files=");
    serial_write_dec((uint64_t)restored);
    serial_write(" removed=");
    serial_write_dec((uint64_t)removed);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write("\n");
    return restored;
}

void wr_create_point(void)
{
    int n = wr_snapshot_create("1");
    char jl[160];
    jl[0] = '\0';
    wap(jl, (int)sizeof jl, "winrestore: point de restauration cree id=1 fichiers=");
    wapdec(jl, (int)sizeof jl, (unsigned long)n);
    wap(jl, (int)sizeof jl, " version=");
    wap(jl, (int)sizeof jl, wc_version());
    wu_journal_add(jl);
    disk_save();
    wcp(wu_status, (int)sizeof wu_status, "Point de restauration cree (id=1).");
    wu_status_kind = 0;
    wu_draw();
}

void wr_restore_point(void)
{
    int r = wr_restore("1");
    if (r < 0) {
        wcp(wu_status, (int)sizeof wu_status, "Aucun point de restauration.");
        wu_status_kind = 1;
    } else {
        wcp(wu_status, (int)sizeof wu_status, "Point de restauration restaure.");
        wu_status_kind = 0;
    }
    wu_scan_packages();
    wu_draw();
}

void wr_before_apply(void)
{
    int n = wr_snapshot_create("pre");
    char jl[160];
    jl[0] = '\0';
    wap(jl, (int)sizeof jl, "winrestore: sauvegarde avant mise a jour id=pre fichiers=");
    wapdec(jl, (int)sizeof jl, (unsigned long)n);
    wap(jl, (int)sizeof jl, " version=");
    wap(jl, (int)sizeof jl, wc_version());
    wu_journal_add(jl);
}

void wr_uninstall(void)
{
    char before[32];
    wcp(before, (int)sizeof before, wc_version());
    int r = wr_restore("pre");
    if (r < 0) {
        wcp(wu_status, (int)sizeof wu_status, "Aucune mise a jour a desinstaller.");
        wu_status_kind = 1;
        serial_write("winrestore: uninstall no backup\n");
        return;
    }
    char jl[200];
    jl[0] = '\0';
    wap(jl, (int)sizeof jl, "winrestore: desinstalle mise a jour version ");
    wap(jl, (int)sizeof jl, before);
    wap(jl, (int)sizeof jl, " -> ");
    wap(jl, (int)sizeof jl, wc_version());
    wu_journal_add(jl);
    disk_save();
    serial_write("winrestore: uninstalled version=");
    serial_write(before);
    serial_write(" restored_version=");
    serial_write(wc_version());
    serial_write(" backup=pre files_restored=");
    serial_write_dec((uint64_t)r);
    serial_write("\n");
    wcp(wu_status, (int)sizeof wu_status, "Mise a jour desinstallee : version ");
    wap(wu_status, (int)sizeof wu_status, wc_version());
    wu_status_kind = 0;
    wu_scan_packages();
    wu_draw();
}

void wr_boot_check(void)
{
    char mpath[TMPFS_NAME_MAX];
    bak_name(mpath, (int)sizeof mpath, "pre", "manifest");
    int pre = wu_store_read(mpath, (uint8_t *)wu_jbuf, 1) >= 0 ? 1 : 0;
    if (!pre) return;
    serial_write("winrestore: boot backup=pre present version=");
    serial_write(wc_version());
    serial_write("\n");
}
