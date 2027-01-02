/* WindClone — magasin, journal et liste des paquets de l'ecran Mise a jour.
 * SPDX-License-Identifier: MIT */
#include "winupdate.h"
#include "winupdate_internal.h"
#include "update.h"
#include "serial.h"
#include "tmpfs.h"
#include "string.h"
#include "sysinfo.h"
#include "rtc.h"

struct wu_pkg wu_pkgs[WU_MAX_PKGS];
int  wu_npkgs;
int  wu_sel;
char wu_status[160];
int  wu_status_kind;
int  wu_show_journal;
int  wu_show_notes;
char wu_notes_buf[WU_NOTES];
int  wu_nlen;
char wu_jbuf[WU_JOURNAL];
int  wu_jlen;

static uint8_t pbuf[WU_PKG_BUF];

static int slen(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void cp(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static int ends_with(const char *s, const char *suf)
{
    int a = slen(s), b = slen(suf);
    if (b > a) return 0;
    for (int i = 0; i < b; i++) if (s[a - b + i] != suf[i]) return 0;
    return 1;
}
static int starts_with(const char *s, const char *pre)
{
    while (*pre) { if (*s++ != *pre++) return 0; }
    return 1;
}

/* Magasin tmpfs exact (sans passer par l'initrd). Un paquet telecharge par
 * curl appartient a l'utilisateur connecte ; a l'ecran de mise a jour il faut
 * donc chercher dans tous les slots, sans filtre owner. */
static int raw_lookup(const char *name)
{
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (nm != NULL && strcmp(nm, name) == 0) return i;
    }
    return -1;
}
int wu_store_read(const char *name, uint8_t *buf, int cap)
{
    int idx = raw_lookup(name);
    if (idx < 0) return -1;
    int64_t sz = (int64_t)tmpfs_size(idx);
    if (sz < 0) return -1;
    if (sz > cap) sz = cap;
    int64_t got = tmpfs_read(idx, 0, buf, (uint64_t)sz);
    return got < 0 ? -1 : (int)got;
}
int wu_store_write(const char *name, const uint8_t *data, int len)
{
    int idx = raw_lookup(name);
    if (idx < 0) idx = tmpfs_create(name);
    if (idx < 0) return -1;
    tmpfs_set_owner(idx, "");
    tmpfs_truncate(idx);
    if (len > 0 && tmpfs_write(idx, 0, data, (uint64_t)len) != len) return -1;
    return 0;
}
int wu_store_write_str(const char *name, const char *s)
{
    return wu_store_write(name, (const uint8_t *)s, slen(s));
}

void wu_journal_load(void)
{
    int n = wu_store_read("var/log/update.log", (uint8_t *)wu_jbuf, WU_JOURNAL - 2);
    if (n < 0) n = 0;
    wu_jlen = n;
    wu_jbuf[wu_jlen] = '\0';
}
static void wu_stamp(char *b, int cap)
{
    int hh = -1, mm = -1, dd = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, 0);
    if (!rtc_today(&dd, &mo, &yr) || hh < 0 || mm < 0) {
        cp(b, cap, "[date inconnue] ");
        return;
    }
    const int vals[5] = { yr, mo, dd, hh, mm };
    const int wids[5] = { 4, 2, 2, 2, 2 };
    const char seps[5] = { '-', '-', ' ', ':', 0 };
    int n = 0;
    if (n < cap - 1) b[n++] = '[';
    for (int k = 0; k < 5; k++) {
        int v = vals[k], w = wids[k], div = 1;
        for (int q = 1; q < w; q++) div *= 10;
        for (int q = 0; q < w; q++) {
            if (n < cap - 1) b[n++] = (char)('0' + (v / div) % 10);
            div /= 10;
        }
        if (seps[k] && n < cap - 1) b[n++] = seps[k];
    }
    if (n < cap - 1) b[n++] = ']';
    if (n < cap - 1) b[n++] = ' ';
    b[n] = '\0';
}
void wu_journal_add(const char *line)
{
    wu_journal_load();
    if (wu_jlen > 0 && wu_jbuf[wu_jlen - 1] != '\n' && wu_jlen < WU_JOURNAL - 2)
        wu_jbuf[wu_jlen++] = '\n';
    int room = WU_JOURNAL - 2 - wu_jlen;
    char ts[24];
    wu_stamp(ts, (int)sizeof ts);
    int n = 0;
    while (ts[n] && n < room) { wu_jbuf[wu_jlen++] = ts[n++]; }
    int k = 0;
    while (line[k] && k < room - n) { wu_jbuf[wu_jlen++] = line[k++]; }
    wu_jbuf[wu_jlen++] = '\n';
    wu_jbuf[wu_jlen] = '\0';
    wu_store_write("var/log/update.log", (const uint8_t *)wu_jbuf, wu_jlen);
}

static int wu_notes_path(char *out, int cap)
{
    out[0] = '\0';
    const char *pre = "Windows/notes-";
    int n = 0;
    while (pre[n] && n < cap - 1) { out[n] = pre[n]; n++; }
    const char *v = wc_version();
    for (int i = 0; v[i] && n < cap - 1; i++) out[n++] = v[i];
    const char *suf = ".txt";
    for (int i = 0; suf[i] && n < cap - 1; i++) out[n++] = suf[i];
    out[n] = '\0';
    return n;
}
int wu_notes_load_current(void)
{
    char path[80];
    wu_notes_path(path, (int)sizeof path);
    int n = wu_store_read(path, (uint8_t *)wu_notes_buf, WU_NOTES - 1);
    if (n < 0) n = 0;
    wu_nlen = n;
    wu_notes_buf[n] = '\0';
    return n;
}
static void wu_notes_lines(const char *tag)
{
    int s = 0;
    for (int i = 0; i <= wu_nlen; i++) {
        if (i == wu_nlen || wu_notes_buf[i] == '\n') {
            if (i > s) {
                serial_write(tag);
                serial_write_len(wu_notes_buf + s, (size_t)(i - s));
                serial_write("\n");
            }
            s = i + 1;
        }
    }
}
void wu_notes_dump(void)
{
    wu_notes_load_current();
    char path[80];
    wu_notes_path(path, (int)sizeof path);
    serial_write("winupdate: notes file=");
    serial_write(path);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)wu_nlen);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write("\n");
    wu_notes_lines("winupdate: note ");
}
void wu_notes_boot_check(void)
{
    int n = wu_notes_load_current();
    if (n <= 0) return;
    char path[80];
    wu_notes_path(path, (int)sizeof path);
    serial_write("winupdate: boot notes file=");
    serial_write(path);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)n);
    serial_write(" version=");
    serial_write(wc_version());
    serial_write("\n");
    wu_notes_lines("winupdate: boot note ");
}

void wu_scan_packages(void)
{
    wu_npkgs = 0;
    for (int i = 0; i < TMPFS_MAX_FILES && wu_npkgs < WU_MAX_PKGS; i++) {
        const char *nm = tmpfs_name(i);
        if (nm == NULL) continue;
        int is_upd = starts_with(nm, "updates/") || starts_with(nm, "upd/") ||
                     (starts_with(nm, "Windows/Update/") &&
                      !starts_with(nm, "Windows/Update/backup/"));
        if (!is_upd || !ends_with(nm, ".wcup")) continue;
        if (tmpfs_isdir(nm) == 1) continue;
        struct wu_pkg *p = &wu_pkgs[wu_npkgs];
        cp(p->name, (int)sizeof p->name, nm);
        p->ver[0] = '\0';
        p->bytes = (int)tmpfs_size(i);
        p->state = ST_FAILED;
        int got = wu_store_read(nm, pbuf, WU_PKG_BUF);
        if (got > 0) {
            char v[32]; int off = 0, len = 0;
            if (update_verify_package(pbuf, got, v, (int)sizeof v, &off, &len) == UPDATE_VERIFY_OK) {
                cp(p->ver, (int)sizeof p->ver, v);
                p->state = (strcmp(p->ver, wc_version()) == 0) ? ST_INSTALLED : ST_AVAILABLE;
            }
        }
        serial_write("winupdate: package name=");
        serial_write(p->name);
        serial_write(" version=");
        serial_write(p->ver[0] ? p->ver : "inconnue");
        serial_write(" bytes=");
        serial_write_dec((uint64_t)p->bytes);
        serial_write(" state=");
        serial_write(p->state == ST_INSTALLED ? "installe" :
                     (p->state == ST_FAILED ? "echec" : "disponible"));
        serial_write("\n");
        wu_npkgs++;
    }
}

void wu_dump_journal(void)
{
    wu_journal_load();
    int lines = 0;
    for (int i = 0; i < wu_jlen; i++) if (wu_jbuf[i] == '\n') lines++;
    serial_write("winupdate: journal bytes=");
    serial_write_dec((uint64_t)wu_jlen);
    serial_write(" lines=");
    serial_write_dec((uint64_t)lines);
    serial_write("\n");
    int s = 0;
    for (int i = 0; i <= wu_jlen; i++) {
        if (i == wu_jlen || wu_jbuf[i] == '\n') {
            if (i > s) {
                serial_write("winupdate: journal ");
                serial_write_len(wu_jbuf + s, (size_t)(i - s));
                serial_write("\n");
            }
            s = i + 1;
        }
    }
}

/* Trace au demarrage : fichier ecrit dans /Windows/ et version relue. */
void winupdate_boot_check(void)
{
    wu_notes_boot_check();
    int idx = raw_lookup("Windows/windclone-update.txt");
    if (idx < 0) return;
    char buf[96];
    int n = wu_store_read("Windows/windclone-update.txt", (uint8_t *)buf, (int)sizeof buf - 1);
    if (n < 0) n = 0;
    buf[n] = '\0';
    for (int i = 0; i < n; i++) if (buf[i] == '\n' || buf[i] == '\r') { buf[i] = ' '; }
    serial_write("winupdate: boot windows_file=/Windows/windclone-update.txt bytes=");
    serial_write_dec((uint64_t)tmpfs_size(idx));
    serial_write(" version=");
    serial_write(wc_version());
    serial_write(" content=\"");
    serial_write(buf);
    serial_write("\"\n");
}
