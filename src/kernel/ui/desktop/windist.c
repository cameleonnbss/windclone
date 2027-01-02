/* WindClone — ecran Etat de la distribution.
 *
 * Montre la version installee (/etc/version), les points de restauration
 * presents sous restore/ avec leur date lue dans le manifeste et leur taille
 * reelle (somme des tailles tmpfs des fichiers du point), et les paquets
 * appliques lus dans /var/log/update.log.
 * SPDX-License-Identifier: MIT */
#include "windist.h"
#include "winupdate.h"
#include "winupdate_internal.h"
#include "gfx.h"
#include "keyboard.h"
#include "serial.h"
#include "io.h"
#include "tmpfs.h"
#include "sysinfo.h"

static int wd_len(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void wd_cp(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void wd_ap(char *d, int cap, const char *s)
{
    int n = wd_len(d);
    while (s && *s && n < cap - 1) d[n++] = *s++;
    d[n] = '\0';
}
static void wd_dec(char *d, int cap, unsigned long v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && wd_len(d) < cap - 1) { int l = wd_len(d); d[l] = t[--n]; d[l + 1] = '\0'; }
}
static int wd_sw(const char *s, const char *pre)
{
    while (*pre) { if (*s++ != *pre++) return 0; }
    return 1;
}

#define WD_MAX_POINTS 12
struct wd_point {
    char id[16];
    char date[24];
    char ver[24];
    int bytes;
};
struct wd_pkg {
    char name[64];
    char ver[24];
};

static int wd_manifest(const char *id, char *date, int dcap, char *ver, int vcap)
{
    char path[TMPFS_NAME_MAX];
    path[0] = '\0';
    wd_ap(path, (int)sizeof path, "restore/");
    wd_ap(path, (int)sizeof path, id);
    wd_ap(path, (int)sizeof path, "/manifest");
    static char man[4096];
    int mlen = wu_store_read(path, (uint8_t *)man, (int)sizeof man - 1);
    date[0] = '\0';
    ver[0] = '\0';
    if (mlen <= 0) return 0;
    man[mlen] = '\0';
    int p = 0;
    while (p < mlen) {
        int q = p;
        while (q < mlen && man[q] != '\n') q++;
        if (q - p > 5 && wd_sw(man + p, "date ")) {
            int k = p + 5, n = 0;
            while (k < q && n < dcap - 1) date[n++] = man[k++];
            date[n] = '\0';
        } else if (q - p > 8 && wd_sw(man + p, "version ")) {
            int k = p + 8, n = 0;
            while (k < q && n < vcap - 1) ver[n++] = man[k++];
            ver[n] = '\0';
        }
        p = q + 1;
    }
    return 1;
}

static int wd_scan_points(struct wd_point *pts, int max)
{
    char ids[WD_MAX_POINTS][16];
    int nids = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (nm == NULL || !wd_sw(nm, "restore/")) continue;
        int k = 8, n = 0;
        while (nm[k] && nm[k] != '/' && n < 15) ids[nids][n++] = nm[k++];
        if (n == 0 || nm[k] != '/') continue;
        ids[nids][n] = '\0';
        int dup = 0;
        for (int j = 0; j < nids; j++) {
            if (wd_len(ids[j]) != n) continue;
            int same = 1;
            for (int z = 0; z < n; z++) if (ids[j][z] != nm[8 + z]) same = 0;
            if (same) dup = 1;
        }
        if (!dup && nids < max) {
            for (int z = 0; z < n; z++) ids[nids][z] = nm[8 + z];
            ids[nids][n] = '\0';
            nids++;
        }
    }
    int npts = 0;
    for (int j = 0; j < nids; j++) {
        char pre[TMPFS_NAME_MAX];
        pre[0] = '\0';
        wd_ap(pre, (int)sizeof pre, "restore/");
        wd_ap(pre, (int)sizeof pre, ids[j]);
        wd_ap(pre, (int)sizeof pre, "/");
        int total = 0;
        for (int i = 0; i < TMPFS_MAX_FILES; i++) {
            const char *nm = tmpfs_name(i);
            if (nm == NULL || !wd_sw(nm, pre) || tmpfs_isdir(nm) == 1) continue;
            int64_t sz = (int64_t)tmpfs_size(i);
            if (sz > 0) total += (int)sz;
        }
        struct wd_point *pt = &pts[npts];
        wd_cp(pt->id, (int)sizeof pt->id, ids[j]);
        wd_manifest(ids[j], pt->date, (int)sizeof pt->date, pt->ver, (int)sizeof pt->ver);
        if (!pt->date[0]) wd_cp(pt->date, (int)sizeof pt->date, "inconnue");
        pt->bytes = total;
        serial_write("windist: point id=");
        serial_write(pt->id);
        serial_write(" date=");
        serial_write(pt->date);
        serial_write(" taille=");
        serial_write_dec((uint64_t)total);
        serial_write(" octets version=");
        serial_write(pt->ver[0] ? pt->ver : "inconnue");
        serial_write("\n");
        npts++;
    }
    return npts;
}

static int wd_scan_packages(struct wd_pkg *pkgs, int max)
{
    wu_journal_load();
    int n = 0;
    int i = 0;
    while (i < wu_jlen && n < max) {
        int j = i;
        while (j < wu_jlen && wu_jbuf[j] != '\n') j++;
        const char *mk = "winupdate: applique ";
        int ml = wd_len(mk);
        int start = -1;
        for (int k = i; k + ml <= j; k++) {
            if (wd_sw(wu_jbuf + k, mk)) { start = k + ml; break; }
        }
        if (start >= 0) {
            struct wd_pkg *p = &pkgs[n];
            int o = 0, k = start;
            while (k < j && o < (int)sizeof p->name - 1 && wu_jbuf[k] != ' ') p->name[o++] = wu_jbuf[k++];
            p->name[o] = '\0';
            p->ver[0] = '\0';
            while (k < j) {
                if (k + 9 <= j && wd_sw(wu_jbuf + k, "version=")) {
                    int q = k + 8, v = 0;
                    while (q < j && v < (int)sizeof p->ver - 1 && wu_jbuf[q] != ' ') p->ver[v++] = wu_jbuf[q++];
                    p->ver[v] = '\0';
                    break;
                }
                k++;
            }
            serial_write("windist: package name=");
            serial_write(p->name);
            serial_write(" version=");
            serial_write(p->ver[0] ? p->ver : "inconnue");
            serial_write(" source=var/log/update.log\n");
            n++;
        }
        i = j + 1;
    }
    return n;
}

void windist_ui_run(void)
{
    int W = gfx_width(), H = gfx_height();
    uint32_t bg = gfx_rgb(0x0B, 0x1B, 0x33);
    uint32_t ink = gfx_rgb(0xFF, 0xFF, 0xFF);
    uint32_t mut = gfx_rgb(0xB8, 0xC8, 0xE0);
    uint32_t grn = gfx_rgb(0x9C, 0xE8, 0x9C);
    char ver[40];
    int vsrc = winsys_version(ver, (int)sizeof ver);
    struct wd_point pts[WD_MAX_POINTS];
    struct wd_pkg pkgs[8];
    int npts = wd_scan_points(pts, WD_MAX_POINTS);
    int npkgs = wd_scan_packages(pkgs, 8);
    serial_write("windist: ecran Etat de la distribution version=");
    serial_write(ver);
    serial_write(" source=");
    serial_write(vsrc ? "etc/version" : "compilee");
    serial_write(" points=");
    serial_write_dec((uint64_t)npts);
    serial_write(" paquets=");
    serial_write_dec((uint64_t)npkgs);
    serial_write("\n");

    gfx_fill(0, 0, W, H, bg);
    gfx_text_ui_big(48, 32, "Etat de la distribution", ink);
    char line[160];
    wd_cp(line, (int)sizeof line, "Version installee : ");
    wd_ap(line, (int)sizeof line, ver);
    wd_ap(line, (int)sizeof line, vsrc ? "  (/etc/version)" : "  (compilee)");
    gfx_text_ui(48, 82, line, grn);

    int y = 126;
    wd_cp(line, (int)sizeof line, "Points de restauration sous restore/ (");
    wd_dec(line, (int)sizeof line, (unsigned long)npts);
    wd_ap(line, (int)sizeof line, ")");
    gfx_text_ui_bold(48, y, line, ink);
    y += 28;
    if (npts == 0) { gfx_text_ui(64, y, "Aucun point de restauration.", mut); y += 26; }
    for (int i = 0; i < npts && y < H - 250; i++) {
        wd_cp(line, (int)sizeof line, "Point ");
        wd_ap(line, (int)sizeof line, pts[i].id);
        wd_ap(line, (int)sizeof line, "   date ");
        wd_ap(line, (int)sizeof line, pts[i].date);
        wd_ap(line, (int)sizeof line, "   taille ");
        wd_dec(line, (int)sizeof line, (unsigned long)pts[i].bytes);
        wd_ap(line, (int)sizeof line, " octets   version ");
        wd_ap(line, (int)sizeof line, pts[i].ver[0] ? pts[i].ver : "inconnue");
        gfx_text_ui(64, y, line, ink);
        y += 26;
    }

    y += 14;
    wd_cp(line, (int)sizeof line, "Paquets appliques (/var/log/update.log) (");
    wd_dec(line, (int)sizeof line, (unsigned long)npkgs);
    wd_ap(line, (int)sizeof line, ")");
    gfx_text_ui_bold(48, y, line, ink);
    y += 28;
    if (npkgs == 0) { gfx_text_ui(64, y, "Aucun paquet applique journalise.", mut); y += 26; }
    for (int i = 0; i < npkgs && y < H - 90; i++) {
        wd_cp(line, (int)sizeof line, "Paquet ");
        wd_ap(line, (int)sizeof line, pkgs[i].name);
        wd_ap(line, (int)sizeof line, "   version ");
        wd_ap(line, (int)sizeof line, pkgs[i].ver[0] ? pkgs[i].ver : "inconnue");
        gfx_text_ui(64, y, line, grn);
        y += 26;
    }
    gfx_text_ui_bold(48, H - 42, "Echap/E = continuer", ink);
    gfx_flip();
    for (;;) {
        int ch = keyboard_take_char();
        if (ch < 0) { hlt(); continue; }
        if (ch == 27 || ch == 'e' || ch == 'E') {
            serial_write("windist: continuer vers le bureau\n");
            return;
        }
    }
}
