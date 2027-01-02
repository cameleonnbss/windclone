/* WindClone — application reelle d'un paquet WCUPD1 dans /Windows/.
 * SPDX-License-Identifier: MIT */
#include "winupdate.h"
#include "winupdate_internal.h"
#include "update.h"
#include "serial.h"
#include "timer.h"
#include "io.h"
#include "disk.h"
#include "tmpfs.h"
#include "string.h"
#include "sysinfo.h"

static uint8_t pbuf[WU_PKG_BUF];

static int slen(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void cp(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void ap(char *d, int cap, const char *s)
{
    int n = slen(d);
    while (s && *s && n < cap - 1) d[n++] = *s++;
    d[n] = '\0';
}
static void apdec(char *d, int cap, unsigned long v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && slen(d) < cap - 1) { int l = slen(d); d[l] = t[--n]; d[l + 1] = '\0'; }
}
static int starts_with(const char *s, const char *pre)
{
    while (*pre) { if (*s++ != *pre++) return 0; }
    return 1;
}
static void wait_ticks(uint64_t n)
{
    uint64_t t0 = timer_ticks();
    while (timer_ticks() - t0 < n) hlt();
}

/* Extrait le payload ustar dans /Windows/ ; etc/version est traite a part. */
static int apply_payload(const uint8_t *tar, int len, int *winfiles)
{
    int off = 0, files = 0;
    *winfiles = 0;
    while (off + 512 <= len) {
        const uint8_t *h = tar + off;
        const char *name = (const char *)h;
        if (name[0] == '\0') break;
        int size = 0;
        for (int i = 124; i < 136; i++) {
            char ch = (char)h[i];
            if (ch == ' ' || ch == '\0') continue;
            if (ch < '0' || ch > '7') break;
            size = size * 8 + (ch - '0');
        }
        uint8_t type = h[156];
        off += 512;
        if (size < 0 || off + size > len) return -1;
        const char *p = name;
        while (p[0] == '.' && p[1] == '/') p += 2;
        while (*p == '/') p++;
        int plen = 0;
        while (p[plen] && plen < 100) plen++;
        int is_dir = (type == '5') || (plen > 0 && p[plen - 1] == '/');
        if (!is_dir && p[0]) {
            char dst[TMPFS_NAME_MAX];
            dst[0] = '\0';
            if (strncmp(p, "etc/version", 11) == 0 && p[11] == '\0') {
                /* marqueur de version : ecrit dans /etc/version plus bas */
            } else if (strncmp(p, "version", 7) == 0 && p[7] == '\0') {
                /* idem */
            } else {
                if (starts_with(p, "Windows/")) {
                    ap(dst, (int)sizeof dst, p);
                } else if (starts_with(p, "windows/")) {
                    ap(dst, (int)sizeof dst, "Windows/");
                    ap(dst, (int)sizeof dst, p + 8);
                } else {
                    ap(dst, (int)sizeof dst, "Windows/");
                    ap(dst, (int)sizeof dst, p);
                }
                if (slen(dst) >= TMPFS_NAME_MAX) return -2;
                if (wu_store_write(dst, tar + off, size) != 0) return -3;
                files++;
                *winfiles = *winfiles + 1;
                char jl[120]; jl[0] = '\0';
                ap(jl, (int)sizeof jl, "winupdate: ecrit /");
                ap(jl, (int)sizeof jl, dst);
                ap(jl, (int)sizeof jl, " bytes=");
                apdec(jl, (int)sizeof jl, (unsigned long)size);
                wu_journal_add(jl);
            }
        }
        off += (size + 511) & ~511;
    }
    return files;
}

void wu_apply_selected(void)
{
    if (wu_npkgs == 0 || wu_sel < 0 || wu_sel >= wu_npkgs) return;
    struct wu_pkg *p = &wu_pkgs[wu_sel];
    if (p->state == ST_INSTALLED) {
        cp(wu_status, (int)sizeof wu_status, "Paquet deja installe.");
        wu_status_kind = 0;
        wu_draw();
        return;
    }
    p->state = ST_APPLYING;
    wu_status[0] = '\0';
    wu_draw();
    serial_write("winupdate: applying name=");
    serial_write(p->name);
    serial_write(" version=");
    serial_write(p->ver[0] ? p->ver : "inconnue");
    serial_write(" state=en_cours\n");
    wait_ticks(40);

    int got = wu_store_read(p->name, pbuf, WU_PKG_BUF);
    char pver[32]; int poff = 0, plen = 0;
    char prev[32];
    cp(prev, (int)sizeof prev, wc_version());
    if (got <= 0 || update_verify_package(pbuf, got, pver, (int)sizeof pver,
                                          &poff, &plen) != UPDATE_VERIFY_OK) {
        p->state = ST_FAILED;
        cp(wu_status, (int)sizeof wu_status, "Echec : paquet invalide (SHA-256 ou en-tete).");
        wu_status_kind = 1;
        char jl[160]; jl[0] = '\0';
        ap(jl, (int)sizeof jl, "winupdate: echec verification ");
        ap(jl, (int)sizeof jl, p->name);
        wu_journal_add(jl);
        wu_journal_add("winupdate: etat=echec version inchangee");
        serial_write("winupdate: package=");
        serial_write(p->name);
        serial_write(" state=echec reason=verify-failed\n");
        disk_save();
        wu_draw();
        return;
    }
    wr_before_apply();
    int winfiles = 0;
    int files = apply_payload(pbuf + poff, plen, &winfiles);
    if (files < 0) {
        p->state = ST_FAILED;
        cp(wu_status, (int)sizeof wu_status, "Echec : ecriture dans /Windows/ impossible.");
        wu_status_kind = 1;
        serial_write("winupdate: package=");
        serial_write(p->name);
        serial_write(" state=echec reason=write-failed\n");
        wu_draw();
        return;
    }
    int okv = wu_store_write_str("etc/version", pver);
    wc_version_set(pver);
    cp(p->ver, (int)sizeof p->ver, pver);
    for (int i = 0; i < wu_npkgs; i++) {
        if (strcmp(wu_pkgs[i].ver, pver) == 0)
            wu_pkgs[i].state = ST_INSTALLED;
        else if (wu_pkgs[i].state == ST_INSTALLED)
            wu_pkgs[i].state = ST_AVAILABLE;
    }
    p->state = ST_INSTALLED;
    char jl[200];
    jl[0] = '\0';
    ap(jl, (int)sizeof jl, "winupdate: applique ");
    ap(jl, (int)sizeof jl, p->name);
    ap(jl, (int)sizeof jl, " version=");
    ap(jl, (int)sizeof jl, pver);
    ap(jl, (int)sizeof jl, " fichiers=");
    apdec(jl, (int)sizeof jl, (unsigned long)files);
    ap(jl, (int)sizeof jl, " windows=");
    apdec(jl, (int)sizeof jl, (unsigned long)winfiles);
    wu_journal_add(jl);
    jl[0] = '\0';
    ap(jl, (int)sizeof jl, "winupdate: version ");
    ap(jl, (int)sizeof jl, prev);
    ap(jl, (int)sizeof jl, " -> ");
    ap(jl, (int)sizeof jl, pver);
    ap(jl, (int)sizeof jl, " etat=installe");
    wu_journal_add(jl);
    disk_save();
    cp(wu_status, (int)sizeof wu_status, "Version installee : ");
    ap(wu_status, (int)sizeof wu_status, pver);
    ap(wu_status, (int)sizeof wu_status, " (redemarrez pour confirmer).");
    wu_status_kind = 0;
    wu_show_notes = 1;
    wu_notes_dump();
    serial_write("winupdate: package=");
    serial_write(p->name);
    serial_write(" state=installe version=");
    serial_write(pver);
    serial_write(" fichiers=");
    serial_write_dec((uint64_t)files);
    serial_write(" windows=");
    serial_write_dec((uint64_t)winfiles);
    serial_write(" etc_version_write=");
    serial_write_dec((uint64_t)(okv == 0 ? 1 : 0));
    serial_write("\n");
    serial_write("winupdate: applied version=");
    serial_write(pver);
    serial_write(" previous=");
    serial_write(prev);
    serial_write(" window_file=/Windows/windclone-update.txt journal=/var/log/update.log\n");
    wu_draw();
}
