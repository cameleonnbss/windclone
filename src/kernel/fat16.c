/* WindClone — minimal FAT16 reader. */
#include "fat16.h"
#include "ata.h"
#include "serial.h"
#include "string.h"
#include <stdint.h>

static int present = 0;
static uint16_t bytes_per_sector;
static uint8_t  sec_per_cluster;
static uint16_t reserved_sectors;
static uint8_t  num_fats;
static uint16_t root_entries;
static uint32_t total_sectors;
static uint16_t sec_per_fat;
static uint32_t fat_lba;
static uint32_t root_lba;
static uint32_t data_lba;
static char     fs_type[9];

static uint16_t rd16(const uint8_t *p){ return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t *p){ return p[0] | (p[1]<<8) | (p[2]<<16) | (p[3]<<24); }

void fat16_init(void)
{
    present = 0;
    if (!ata_present()) {
        serial_write("fat: no disk\\n");
        return;
    }
    static uint8_t sec[512];
    if (ata_read(0, 1, sec) != 0) {
        serial_write("fat: boot read failed\\n");
        return;
    }
    bytes_per_sector = rd16(sec + 0x0B);
    if (bytes_per_sector != 512) {
        serial_write("fat: not 512-byte sectors\\n");
        return;
    }
    sec_per_cluster = sec[0x0D];
    reserved_sectors = rd16(sec + 0x0E);
    num_fats = sec[0x10];
    root_entries = rd16(sec + 0x11);
    uint16_t tot16 = rd16(sec + 0x13);
    sec_per_fat = rd16(sec + 0x16);
    total_sectors = tot16 ? tot16 : rd32(sec + 0x20);
    for (int i = 0; i < 8; i++) fs_type[i] = (char)sec[0x36 + i];
    fs_type[8] = '\0';

    if (sec_per_cluster == 0 || num_fats == 0 || sec_per_fat == 0) {
        serial_write("fat: invalid bpb\\n");
        return;
    }

    fat_lba = reserved_sectors;
    root_lba = reserved_sectors + (uint32_t)num_fats * sec_per_fat;
    data_lba = root_lba + ((root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector);

    present = 1;
    serial_write("fat: fs type ");
    serial_write(fs_type);
    serial_write("\\n");
}

int fat16_present(void) { return present; }

static void print_name(const uint8_t *e)
{
    /* name 8 + ext 3 */
    char name[13];
    int n = 0;
    for (int i = 0; i < 8; i++) {
        if (e[i] == ' ') break;
        name[n++] = (char)e[i];
    }
    if (e[8] != ' ') {
        name[n++] = '.';
        for (int i = 8; i < 11; i++) {
            if (e[i] == ' ') break;
            name[n++] = (char)e[i];
        }
    }
    name[n] = '\0';
    serial_write(name);
}

void fat16_print(void)
{
    if (!present) {
        serial_write("fat: no filesystem\\n");
        return;
    }
    serial_write("fat: type ");
    serial_write(fs_type);
    serial_write("\\n");
    serial_write("fat: bytes/sector 512\\n");
    /* cluster size */
    char buf[16]; int bi = 0;
    uint32_t cls = (uint32_t)bytes_per_sector * sec_per_cluster;
    if (cls == 0) buf[bi++] = '0';
    else { char t[16]; int ti = 0; uint32_t v = cls; while (v > 0) { t[ti++] = '0' + (v % 10); v /= 10; } while (ti > 0) buf[bi++] = t[--ti]; }
    buf[bi] = '\0';
    serial_write("fat: cluster size ");
    serial_write(buf);
    serial_write("\\n");
    /* root entries */
    bi = 0;
    if (root_entries == 0) buf[bi++] = '0';
    else { char t[16]; int ti = 0; uint32_t v = root_entries; while (v > 0) { t[ti++] = '0' + (v % 10); v /= 10; } while (ti > 0) buf[bi++] = t[--ti]; }
    buf[bi] = '\0';
    serial_write("fat: root entries ");
    serial_write(buf);
    serial_write("\\n");

    /* Read root directory. */
    uint32_t root_sectors = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
    static uint8_t rbuf[512 * 32]; /* up to 32 sectors */
    if (root_sectors * 512 > sizeof(rbuf)) root_sectors = sizeof(rbuf) / 512;
    if (ata_read(root_lba, root_sectors, rbuf) != 0) {
        serial_write("fat: root read failed\\n");
        return;
    }
    serial_write("fat: root listing\\n");
    for (uint32_t i = 0; i < root_entries; i++) {
        uint8_t *e = rbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        uint8_t attr = e[11];
        if (attr == 0x0F) continue; /* LFN */
        if (e[0] == ' ') continue;
        serial_write("fat: ");
        print_name(e);
        serial_write(" ");
        if (attr & 0x10) serial_write("<DIR>");
        else {
            uint32_t sz = rd32(e + 28);
            char sb[16]; int si = 0;
            if (sz == 0) sb[si++] = '0';
            else { char t[16]; int ti = 0; uint32_t v = sz; while (v > 0) { t[ti++] = '0' + (v % 10); v /= 10; } while (ti > 0) sb[si++] = t[--ti]; }
            sb[si] = '\0';
            serial_write(sb);
        }
        serial_write("\\n");
    }
    serial_write("fat: done\\n");
}
/* --- write support ----------------------------------------------------- */

static uint32_t cluster_size_bytes2(void)
{
    return (uint32_t)bytes_per_sector * sec_per_cluster;
}

static uint32_t max_clusters2(void)
{
    return (sec_per_fat * 512) / 2;
}

static int read_fat2(uint8_t *buf)
{
    return ata_read(fat_lba, sec_per_fat, buf);
}

static int write_fat2(uint8_t *buf)
{
    if (ata_write(fat_lba, sec_per_fat, buf) != 0) return -1;
    if (num_fats > 1)
        if (ata_write(fat_lba + sec_per_fat, sec_per_fat, buf) != 0) return -1;
    return 0;
}

static uint16_t fat_entry2(uint8_t *buf, uint32_t c)
{
    uint32_t off = c * 2;
    return buf[off] | (buf[off+1] << 8);
}

static void fat_set2(uint8_t *buf, uint32_t c, uint16_t v)
{
    uint32_t off = c * 2;
    buf[off] = v & 0xFF;
    buf[off+1] = (v >> 8) & 0xFF;
}

static int find_free_cluster2(uint8_t *buf)
{
    uint32_t mc = max_clusters2();
    for (uint32_t c = 2; c < mc; c++) {
        if (fat_entry2(buf, c) == 0x0000) return (int)c;
    }
    return -1;
}

static void format_name83_2(const char *in, uint8_t *out)
{
    for (int i = 0; i < 11; i++) out[i] = ' ';
    int dot = -1;
    int len = 0;
    while (in[len]) len++;
    for (int i = 0; i < len; i++) if (in[i] == '.') dot = i;
    int nlen = (dot >= 0) ? dot : len;
    if (nlen > 8) nlen = 8;
    for (int i = 0; i < nlen; i++) out[i] = (uint8_t)in[i];
    if (dot >= 0) {
        int elen = len - dot - 1;
        if (elen > 3) elen = 3;
        for (int i = 0; i < elen; i++) out[8 + i] = (uint8_t)in[dot + 1 + i];
    }
    for (int i = 0; i < 11; i++)
        if (out[i] >= 'a' && out[i] <= 'z') out[i] -= 32;
}

int fat16_write_file(const char *name, const void *data, uint32_t size)
{
    if (!present) return -1;
    uint32_t cs = cluster_size_bytes2();
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;

    uint32_t nclus = (size == 0) ? 0 : (size + cs - 1) / cs;
    uint32_t chain[64];
    for (uint32_t i = 0; i < nclus; i++) {
        int c = find_free_cluster2(fatbuf);
        if (c < 0) return -1;
        chain[i] = (uint32_t)c;
        fat_set2(fatbuf, c, 0xFFFF);
    }
    for (uint32_t i = 0; i + 1 < nclus; i++)
        fat_set2(fatbuf, chain[i], (uint16_t)chain[i+1]);
    if (nclus > 0)
        fat_set2(fatbuf, chain[nclus-1], 0xFFFF);

    const uint8_t *p = (const uint8_t *)data;
    uint32_t remaining = size;
    for (uint32_t i = 0; i < nclus; i++) {
        static uint8_t cbuf[8192];
        uint32_t towrite = remaining > cs ? cs : remaining;
        for (uint32_t j = 0; j < cs; j++) {
            if (j < towrite) cbuf[j] = p[j];
            else cbuf[j] = 0;
        }
        p += towrite;
        if (remaining >= towrite) remaining -= towrite;
        else remaining = 0;
        uint32_t lba = data_lba + (chain[i] - 2) * sec_per_cluster;
        if (ata_write(lba, sec_per_cluster, cbuf) != 0) return -1;
    }

    if (write_fat2(fatbuf) != 0) return -1;

    uint32_t root_sectors = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
    static uint8_t rbuf[512 * 32];
    if (root_sectors * 512 > sizeof rbuf) return -1;
    if (ata_read(root_lba, root_sectors, rbuf) != 0) return -1;
    int slot = -1;
    for (uint32_t i = 0; i < root_entries; i++) {
        if (rbuf[i*32] == 0 || rbuf[i*32] == 0xE5) { slot = (int)i; break; }
    }
    if (slot < 0) return -1;
    uint8_t *e = rbuf + slot * 32;
    for (int i = 0; i < 32; i++) e[i] = 0;
    uint8_t nm[11];
    format_name83_2(name, nm);
    for (int i = 0; i < 11; i++) e[i] = nm[i];
    e[11] = 0x20;
    uint16_t first = nclus > 0 ? (uint16_t)chain[0] : 0;
    e[26] = first & 0xFF;
    e[27] = (first >> 8) & 0xFF;
    for (int i = 0; i < 4; i++) e[28 + i] = (size >> (i*8)) & 0xFF;

    if (ata_write(root_lba, root_sectors, rbuf) != 0) return -1;
    serial_write("fat: wrote ");
    serial_write(name);
    serial_write("\n");
    return 0;
}

int fat16_delete(const char *name)
{
    if (!present) return -1;
    uint8_t name83[11];
    format_name83_2(name, name83);
    uint32_t root_sectors = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
    static uint8_t rbuf[512 * 32];
    if (root_sectors * 512 > sizeof rbuf) return -1;
    if (ata_read(root_lba, root_sectors, rbuf) != 0) return -1;
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;

    for (uint32_t i = 0; i < root_entries; i++) {
        uint8_t *e = rbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        int match = 1;
        for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
        if (!match) continue;
        uint16_t cl = e[26] | (e[27] << 8);
        while (cl >= 2 && cl < 0xFFF8) {
            uint16_t next = fat_entry2(fatbuf, cl);
            fat_set2(fatbuf, cl, 0x0000);
            cl = next;
        }
        e[0] = 0xE5;
        if (write_fat2(fatbuf) != 0) return -1;
        if (ata_write(root_lba, root_sectors, rbuf) != 0) return -1;
        serial_write("fat: deleted ");
        serial_write(name);
        serial_write("\n");
        return 0;
    }
    return -1;
}

int fat16_mkdir(const char *name)
{
    if (!present) return -1;
    uint32_t cs = cluster_size_bytes2();
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;
    int c = find_free_cluster2(fatbuf);
    if (c < 0) return -1;
    fat_set2(fatbuf, (uint32_t)c, 0xFFFF);
    if (write_fat2(fatbuf) != 0) return -1;
    static uint8_t zbuf[8192];
    for (uint32_t i = 0; i < cs; i++) zbuf[i] = 0;
    uint32_t lba = data_lba + ((uint32_t)c - 2) * sec_per_cluster;
    if (ata_write(lba, sec_per_cluster, zbuf) != 0) return -1;

    uint32_t root_sectors = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
    static uint8_t rbuf[512 * 32];
    if (root_sectors * 512 > sizeof rbuf) return -1;
    if (ata_read(root_lba, root_sectors, rbuf) != 0) return -1;
    int slot = -1;
    for (uint32_t i = 0; i < root_entries; i++) {
        if (rbuf[i*32] == 0 || rbuf[i*32] == 0xE5) { slot = (int)i; break; }
    }
    if (slot < 0) return -1;
    uint8_t *e = rbuf + slot * 32;
    for (int i = 0; i < 32; i++) e[i] = 0;
    uint8_t nm[11];
    format_name83_2(name, nm);
    for (int i = 0; i < 11; i++) e[i] = nm[i];
    e[11] = 0x10;
    uint16_t first = (uint16_t)c;
    e[26] = first & 0xFF;
    e[27] = (first >> 8) & 0xFF;
    if (ata_write(root_lba, root_sectors, rbuf) != 0) return -1;
    serial_write("fat: mkdir ");
    serial_write(name);
    serial_write("\n");
    return 0;
}

int fat16_read_file(const char *name, char *buf, int cap)
{
    if (!present || !buf || cap <= 0) return -1;
    uint8_t name83[11];
    format_name83_2(name, name83);
    uint32_t root_sectors = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
    static uint8_t rbuf[512 * 32];
    if (root_sectors * 512 > sizeof rbuf) return -1;
    if (ata_read(root_lba, root_sectors, rbuf) != 0) return -1;

    for (uint32_t i = 0; i < root_entries; i++) {
        uint8_t *e = rbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        int match = 1;
        for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
        if (!match) continue;
        /* read size */
        uint32_t size = 0;
        for (int k = 0; k < 4; k++) size |= ((uint32_t)e[28+k]) << (k*8);
        uint16_t cl = e[26] | (e[27] << 8);
        int got = 0;
        while (cl >= 2 && cl < 0xFFF8 && got < cap - 1) {
            uint32_t lba = data_lba + ((uint32_t)cl - 2) * sec_per_cluster;
            static uint8_t cbuf[8192];
            uint32_t cs = cluster_size_bytes2();
            if (cs > sizeof cbuf) cs = sizeof cbuf;
            if (ata_read(lba, sec_per_cluster, cbuf) != 0) break;
            for (uint32_t j = 0; j < cs && got < cap - 1; j++) {
                buf[got++] = (char)cbuf[j];
                if (got >= (int)size) break;
            }
            /* next cluster */
            static uint8_t fatbuf[131072];
            if (read_fat2(fatbuf) != 0) break;
            cl = fat_entry2(fatbuf, cl);
        }
        buf[got] = '\0';
        if (got > (int)size) got = (int)size;
        return got;
    }
    return -1;
}

int fat16_write_text(const char *name, const char *text)
{
    if (!present) return -1;
    /* delete existing then write */
    fat16_delete(name);
    uint32_t len = 0;
    if (text) while (text[len]) len++;
    return fat16_write_file(name, text ? text : "", len);
}

/* --- subdirectory support --------------------------------------------- */

static int read_dir_bytes(uint16_t first, uint8_t *buf, int cap);

static int path_first_cluster(const char *path, uint16_t *out)
{
    if (!path || path[0] == '\0' || (path[0] == '/' && path[1] == '\0')) {
        *out = 0;
        return 0;
    }
    uint16_t cur = 0;
    const char *p = path;
    while (*p == '/') p++;
    while (*p) {
        char comp[64]; int ci = 0;
        while (*p && *p != '/') { if (ci < 63) comp[ci++] = *p; p++; }
        comp[ci] = '\0';
        if (*p == '/') p++;
        if (comp[0] == '\0') continue;
        static uint8_t dbuf[65536];
        int nbytes = 0;
        if (cur == 0) {
            uint32_t rs = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
            nbytes = (int)(rs * 512);
            if (ata_read(root_lba, rs, dbuf) != 0) return -1;
        } else {
            nbytes = read_dir_bytes(cur, dbuf, sizeof dbuf);
            if (nbytes < 0) return -1;
        }
        uint8_t name83[11];
        format_name83_2(comp, name83);
        int nentries = nbytes / 32;
        uint16_t next = 0; int found = 0;
        for (int i = 0; i < nentries; i++) {
            uint8_t *e = dbuf + i * 32;
            if (e[0] == 0) break;
            if (e[0] == 0xE5) continue;
            if (e[11] == 0x0F) continue;
            int match = 1;
            for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
            if (!match) continue;
            if (!(e[11] & 0x10)) return -1;
            next = e[26] | (e[27] << 8);
            found = 1;
            break;
        }
        if (!found) return -1;
        cur = next;
    }
    *out = cur;
    return 0;
}

static int read_dir_bytes(uint16_t first, uint8_t *buf, int cap)
{
    if (first == 0) {
        uint32_t rs = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
        int bytes = (int)(rs * 512);
        if (bytes > cap) bytes = cap;
        if (ata_read(root_lba, rs, buf) != 0) return -1;
        return bytes;
    }
    uint16_t cl = first;
    int total = 0;
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;
    while (cl >= 2 && cl < 0xFFF8 && total < cap) {
        uint32_t lba = data_lba + ((uint32_t)cl - 2) * sec_per_cluster;
        uint32_t cs = cluster_size_bytes2();
        if ((int)(total + cs) > cap) cs = cap - total;
        if (cs == 0) break;
        /* read full cluster then trim */
        static uint8_t tmp[8192];
        if (ata_read(lba, sec_per_cluster, tmp) != 0) return -1;
        for (uint32_t j = 0; j < cs; j++) buf[total + j] = tmp[j];
        total += cs;
        cl = fat_entry2(fatbuf, cl);
    }
    return total;
}

static int add_dir_entry(uint16_t dir_first, const char *name, uint8_t attr, uint16_t first_cluster, uint32_t size)
{
    static uint8_t dbuf[65536];
    uint32_t rs = 0;
    int nbytes = 0;
    if (dir_first == 0) {
        rs = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
        nbytes = (int)(rs * 512);
        if (ata_read(root_lba, rs, dbuf) != 0) return -1;
    } else {
        nbytes = read_dir_bytes(dir_first, dbuf, sizeof dbuf);
        if (nbytes < 0) return -1;
    }

    uint8_t name83[11];
    format_name83_2(name, name83);

    int slot = -1;
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries; i++) {
        if (dbuf[i * 32] == 0 || dbuf[i * 32] == 0xE5) { slot = i; break; }
    }

    /* append cluster if needed (subdir only) */
    if (slot < 0 && dir_first != 0) {
        static uint8_t fatbuf[131072];
        if (read_fat2(fatbuf) != 0) return -1;
        int c = find_free_cluster2(fatbuf);
        if (c < 0) return -1;
        /* link */
        uint16_t last = dir_first;
        while (1) {
            uint16_t nxt = fat_entry2(fatbuf, last);
            if (nxt >= 0xFFF8) break;
            last = nxt;
        }
        fat_set2(fatbuf, last, (uint16_t)c);
        fat_set2(fatbuf, (uint32_t)c, 0xFFFF);
        if (write_fat2(fatbuf) != 0) return -1;
        uint32_t cs = cluster_size_bytes2();
        static uint8_t zbuf[8192];
        for (uint32_t i = 0; i < cs; i++) zbuf[i] = 0;
        uint32_t lba = data_lba + ((uint32_t)c - 2) * sec_per_cluster;
        if (ata_write(lba, sec_per_cluster, zbuf) != 0) return -1;
        slot = nentries;
        nbytes += cs;
    }
    if (slot < 0) return -1;

    uint8_t *e = dbuf + slot * 32;
    for (int i = 0; i < 32; i++) e[i] = 0;
    for (int i = 0; i < 11; i++) e[i] = name83[i];
    e[11] = attr;
    e[26] = first_cluster & 0xFF;
    e[27] = (first_cluster >> 8) & 0xFF;
    for (int i = 0; i < 4; i++) e[28 + i] = (size >> (i * 8)) & 0xFF;

    if (dir_first == 0) {
        if (ata_write(root_lba, rs, dbuf) != 0) return -1;
    } else {
        uint16_t cl = dir_first;
        static uint8_t fatbuf[131072];
        read_fat2(fatbuf);
        int off = 0;
        while (cl >= 2 && cl < 0xFFF8 && off < nbytes) {
            uint32_t lba = data_lba + ((uint32_t)cl - 2) * sec_per_cluster;
            uint32_t cs = cluster_size_bytes2();
            if (ata_write(lba, sec_per_cluster, dbuf + off) != 0) return -1;
            off += cs;
            cl = fat_entry2(fatbuf, cl);
        }
    }
    return 0;
}

int fat16_list_dir(const char *path)
{
    uint16_t first;
    if (path_first_cluster(path, &first) != 0) {
        serial_write("fatls: not found\n");
        return -1;
    }
    static uint8_t dbuf[65536];
    int nbytes = read_dir_bytes(first, dbuf, sizeof dbuf);
    if (nbytes < 0) {
        serial_write("fatls: read failed\n");
        return -1;
    }
    serial_write("fatls: ");
    serial_write(path && path[0] ? path : "/");
    serial_write("\n");
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries; i++) {
        uint8_t *e = dbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        /* print name */
        char name[13]; int ni = 0;
        for (int j = 0; j < 8; j++) { if (e[j] == ' ') break; name[ni++] = (char)e[j]; }
        if (e[8] != ' ') {
            name[ni++] = '.';
            for (int j = 8; j < 11; j++) { if (e[j] == ' ') break; name[ni++] = (char)e[j]; }
        }
        name[ni] = '\0';
        serial_write("fatls: ");
        serial_write(name);
        serial_write(" ");
        if (e[11] & 0x10) serial_write("<DIR>");
        else {
            uint32_t sz = 0;
            for (int k = 0; k < 4; k++) sz |= ((uint32_t)e[28+k]) << (k*8);
            char sb[16]; int si = 0;
            if (sz == 0) sb[si++] = '0';
            else { char t[16]; int ti = 0; uint32_t v = sz; while (v > 0) { t[ti++] = '0' + (v % 10); v /= 10; } while (ti > 0) sb[si++] = t[--ti]; }
            sb[si] = '\0';
            serial_write(sb);
        }
        serial_write("\n");
    }
    serial_write("fatls: done\n");
    return 0;
}

int fat16_mkdir_p(const char *path)
{
    if (!present || !path || !path[0]) return -1;
    /* split into parent + name */
    int len = 0; while (path[len]) len++;
    /* find last slash */
    int lastslash = -1;
    for (int i = 0; i < len; i++) if (path[i] == '/') lastslash = i;
    char parent[128]; char name[64];
    if (lastslash < 0) {
        parent[0] = '\0'; parent[1] = '\0';
        /* parent = root represented as "/"? path_first_cluster("") -> root */
        int ni = 0;
        for (int i = 0; i < len && ni < 63; i++) name[ni++] = path[i];
        name[ni] = '\0';
        parent[0] = '\0';
    } else {
        int pi = 0;
        for (int i = 0; i < lastslash && pi < 127; i++) parent[pi++] = path[i];
        parent[pi] = '\0';
        if (parent[0] == '\0') { parent[0] = '/'; parent[1] = '\0'; }
        int ni = 0;
        for (int i = lastslash + 1; i < len && ni < 63; i++) name[ni++] = path[i];
        name[ni] = '\0';
    }
    uint16_t pcluster;
    if (path_first_cluster(parent, &pcluster) != 0) return -1;
    /* allocate cluster for new dir */
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;
    int c = find_free_cluster2(fatbuf);
    if (c < 0) return -1;
    fat_set2(fatbuf, (uint32_t)c, 0xFFFF);
    if (write_fat2(fatbuf) != 0) return -1;
    uint32_t cs = cluster_size_bytes2();
    static uint8_t zbuf[8192];
    for (uint32_t i = 0; i < cs; i++) zbuf[i] = 0;
    uint32_t lba = data_lba + ((uint32_t)c - 2) * sec_per_cluster;
    if (ata_write(lba, sec_per_cluster, zbuf) != 0) return -1;
    /* add . and .. entries */
    /* write into cluster buffer */
    static uint8_t cbuf[8192];
    for (uint32_t i = 0; i < cs; i++) cbuf[i] = 0;
    /* . entry */
    for (int i = 0; i < 11; i++) cbuf[i] = ' ';
    cbuf[0] = '.'; cbuf[11] = 0x10;
    uint16_t self = (uint16_t)c;
    cbuf[26] = self & 0xFF; cbuf[27] = (self >> 8) & 0xFF;
    /* .. entry */
    uint8_t *e2 = cbuf + 32;
    for (int i = 0; i < 11; i++) e2[i] = ' ';
    e2[0] = '.'; e2[1] = '.'; e2[11] = 0x10;
    uint16_t par = pcluster;
    e2[26] = par & 0xFF; e2[27] = (par >> 8) & 0xFF;
    if (ata_write(lba, sec_per_cluster, cbuf) != 0) return -1;

    if (add_dir_entry(pcluster, name, 0x10, (uint16_t)c, 0) != 0) return -1;
    serial_write("fat: mkdir ");
    serial_write(path);
    serial_write("\n");
    return 0;
}

int fat16_write_file_p(const char *path, const void *data, uint32_t size)
{
    if (!present || !path) return -1;
    /* split */
    int len = 0; while (path[len]) len++;
    int lastslash = -1;
    for (int i = 0; i < len; i++) if (path[i] == '/') lastslash = i;
    char parent[128]; char name[64];
    if (lastslash < 0) {
        parent[0] = '\0';
        int ni = 0; for (int i = 0; i < len && ni < 63; i++) name[ni++] = path[i]; name[ni] = '\0';
    } else {
        int pi = 0;
        for (int i = 0; i < lastslash && pi < 127; i++) parent[pi++] = path[i];
        parent[pi] = '\0';
        if (parent[0] == '\0') { parent[0] = '/'; parent[1] = '\0'; }
        int ni = 0;
        for (int i = lastslash + 1; i < len && ni < 63; i++) name[ni++] = path[i];
        name[ni] = '\0';
    }
    uint16_t pcluster;
    if (path_first_cluster(parent, &pcluster) != 0) return -1;

    /* delete existing */
    /* find entry */
    static uint8_t dbuf[65536];
    int nbytes = read_dir_bytes(pcluster, dbuf, sizeof dbuf);
    if (nbytes < 0) return -1;
    uint8_t name83[11]; format_name83_2(name, name83);
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries; i++) {
        uint8_t *e = dbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        int match = 1;
        for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
        if (!match) continue;
        /* free clusters */
        static uint8_t fatbuf[131072];
        if (read_fat2(fatbuf) != 0) return -1;
        uint16_t cl = e[26] | (e[27] << 8);
        while (cl >= 2 && cl < 0xFFF8) {
            uint16_t next = fat_entry2(fatbuf, cl);
            fat_set2(fatbuf, cl, 0x0000);
            cl = next;
        }
        write_fat2(fatbuf);
        e[0] = 0xE5;
        /* write back dir */
        if (pcluster == 0) {
            uint32_t rs = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
            ata_write(root_lba, rs, dbuf);
        } else {
            uint16_t cl2 = pcluster;
            static uint8_t fatbuf2[131072];
            read_fat2(fatbuf2);
            int off = 0;
            while (cl2 >= 2 && cl2 < 0xFFF8 && off < nbytes) {
                uint32_t lba = data_lba + ((uint32_t)cl2 - 2) * sec_per_cluster;
                uint32_t cs = cluster_size_bytes2();
                ata_write(lba, sec_per_cluster, dbuf + off);
                off += cs;
                cl2 = fat_entry2(fatbuf2, cl2);
            }
        }
        break;
    }

    /* allocate clusters for data */
    uint32_t cs = cluster_size_bytes2();
    uint32_t nclus = (size == 0) ? 0 : (size + cs - 1) / cs;
    static uint8_t fatbuf[131072];
    if (read_fat2(fatbuf) != 0) return -1;
    uint32_t chain[64];
    for (uint32_t i = 0; i < nclus; i++) {
        int c = find_free_cluster2(fatbuf);
        if (c < 0) return -1;
        chain[i] = (uint32_t)c;
        fat_set2(fatbuf, c, 0xFFFF);
    }
    for (uint32_t i = 0; i + 1 < nclus; i++) fat_set2(fatbuf, chain[i], (uint16_t)chain[i+1]);
    if (nclus > 0) fat_set2(fatbuf, chain[nclus-1], 0xFFFF);
    const uint8_t *p = (const uint8_t *)data;
    uint32_t remaining = size;
    for (uint32_t i = 0; i < nclus; i++) {
        static uint8_t cbuf[8192];
        uint32_t towrite = remaining > cs ? cs : remaining;
        for (uint32_t j = 0; j < cs; j++) {
            if (j < towrite) cbuf[j] = p[j]; else cbuf[j] = 0;
        }
        p += towrite;
        if (remaining >= towrite) remaining -= towrite; else remaining = 0;
        uint32_t lba = data_lba + (chain[i] - 2) * sec_per_cluster;
        if (ata_write(lba, sec_per_cluster, cbuf) != 0) return -1;
    }
    if (write_fat2(fatbuf) != 0) return -1;

    uint16_t first = nclus > 0 ? (uint16_t)chain[0] : 0;
    if (add_dir_entry(pcluster, name, 0x20, first, size) != 0) return -1;
    serial_write("fat: wrote ");
    serial_write(path);
    serial_write("\n");
    return 0;
}

int fat16_delete_p(const char *path)
{
    if (!present || !path) return -1;
    int len = 0; while (path[len]) len++;
    int lastslash = -1;
    for (int i = 0; i < len; i++) if (path[i] == '/') lastslash = i;
    char parent[128]; char name[64];
    if (lastslash < 0) {
        parent[0] = '\0';
        int ni = 0; for (int i = 0; i < len && ni < 63; i++) name[ni++] = path[i]; name[ni] = '\0';
    } else {
        int pi = 0;
        for (int i = 0; i < lastslash && pi < 127; i++) parent[pi++] = path[i];
        parent[pi] = '\0';
        if (parent[0] == '\0') { parent[0] = '/'; parent[1] = '\0'; }
        int ni = 0;
        for (int i = lastslash + 1; i < len && ni < 63; i++) name[ni++] = path[i];
        name[ni] = '\0';
    }
    uint16_t pcluster;
    if (path_first_cluster(parent, &pcluster) != 0) return -1;

    static uint8_t dbuf[65536];
    int nbytes = read_dir_bytes(pcluster, dbuf, sizeof dbuf);
    if (nbytes < 0) return -1;
    uint8_t name83[11]; format_name83_2(name, name83);
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries; i++) {
        uint8_t *e = dbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        int match = 1;
        for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
        if (!match) continue;
        static uint8_t fatbuf[131072];
        if (read_fat2(fatbuf) != 0) return -1;
        uint16_t cl = e[26] | (e[27] << 8);
        while (cl >= 2 && cl < 0xFFF8) {
            uint16_t next = fat_entry2(fatbuf, cl);
            fat_set2(fatbuf, cl, 0x0000);
            cl = next;
        }
        write_fat2(fatbuf);
        e[0] = 0xE5;
        if (pcluster == 0) {
            uint32_t rs = (root_entries * 32 + bytes_per_sector - 1) / bytes_per_sector;
            ata_write(root_lba, rs, dbuf);
        } else {
            uint16_t cl2 = pcluster;
            static uint8_t fatbuf2[131072];
            read_fat2(fatbuf2);
            int off = 0;
            while (cl2 >= 2 && cl2 < 0xFFF8 && off < nbytes) {
                uint32_t lba = data_lba + ((uint32_t)cl2 - 2) * sec_per_cluster;
                uint32_t cs = cluster_size_bytes2();
                ata_write(lba, sec_per_cluster, dbuf + off);
                off += cs;
                cl2 = fat_entry2(fatbuf2, cl2);
            }
        }
        serial_write("fat: deleted ");
        serial_write(path);
        serial_write("\n");
        return 0;
    }
    return -1;
}

int fat16_resolve_dir(const char *path, uint16_t *cluster)
{
    if (!cluster) return -1;
    return path_first_cluster(path ? path : "/", cluster);
}

int fat16_read_file_p(const char *path, char *buf, int cap)
{
    if (!present || !path || !buf || cap <= 0) return -1;
    /* split parent/name */
    int len = 0; while (path[len]) len++;
    int lastslash = -1;
    for (int i = 0; i < len; i++) if (path[i] == '/') lastslash = i;
    char parent[128]; char name[64];
    if (lastslash < 0) {
        parent[0] = '\0';
        int ni = 0; for (int i = 0; i < len && ni < 63; i++) name[ni++] = path[i]; name[ni] = '\0';
    } else {
        int pi = 0;
        for (int i = 0; i < lastslash && pi < 127; i++) parent[pi++] = path[i];
        parent[pi] = '\0';
        if (parent[0] == '\0') { parent[0] = '/'; parent[1] = '\0'; }
        int ni = 0;
        for (int i = lastslash + 1; i < len && ni < 63; i++) name[ni++] = path[i];
        name[ni] = '\0';
    }
    uint16_t pcluster;
    if (path_first_cluster(parent, &pcluster) != 0) return -1;

    static uint8_t dbuf[65536];
    int nbytes = read_dir_bytes(pcluster, dbuf, sizeof dbuf);
    if (nbytes < 0) return -1;
    uint8_t name83[11]; format_name83_2(name, name83);
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries; i++) {
        uint8_t *e = dbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        int match = 1;
        for (int j = 0; j < 11; j++) if (e[j] != name83[j]) { match = 0; break; }
        if (!match) continue;
        uint32_t size = 0;
        for (int k = 0; k < 4; k++) size |= ((uint32_t)e[28+k]) << (k*8);
        uint16_t cl = e[26] | (e[27] << 8);
        int got = 0;
        static uint8_t fatbuf[131072];
        if (read_fat2(fatbuf) != 0) return -1;
        while (cl >= 2 && cl < 0xFFF8 && got < cap - 1) {
            uint32_t lba = data_lba + ((uint32_t)cl - 2) * sec_per_cluster;
            static uint8_t cbuf[8192];
            uint32_t cs = cluster_size_bytes2();
            if (cs > sizeof cbuf) cs = sizeof cbuf;
            if (ata_read(lba, sec_per_cluster, cbuf) != 0) break;
            for (uint32_t j = 0; j < cs && got < cap - 1; j++) {
                buf[got++] = (char)cbuf[j];
                if (got >= (int)size) break;
            }
            cl = fat_entry2(fatbuf, cl);
        }
        buf[got] = '\0';
        if (got > (int)size) got = (int)size;
        return got;
    }
    return -1;
}

int fat16_list_names(uint16_t dir_cluster, char names[][64], int max)
{
    if (!present || !names || max <= 0) return 0;
    static uint8_t dbuf[65536];
    int nbytes = read_dir_bytes(dir_cluster, dbuf, sizeof dbuf);
    if (nbytes < 0) return 0;
    int count = 0;
    int nentries = nbytes / 32;
    for (int i = 0; i < nentries && count < max; i++) {
        uint8_t *e = dbuf + i * 32;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == 0x0F) continue;
        if (e[11] & 0x08) continue; /* volume label */
        /* build 8.3 name */
        char name[64]; int ni = 0;
        for (int j = 0; j < 8; j++) {
            if (e[j] == ' ') break;
            name[ni++] = (char)e[j];
        }
        if (e[8] != ' ') {
            name[ni++] = '.';
            for (int j = 8; j < 11; j++) {
                if (e[j] == ' ') break;
                name[ni++] = (char)e[j];
            }
        }
        name[ni] = '\0';
        if (name[0] == '\0') continue;
        int k = 0;
        while (name[k] && k < 63) { names[count][k] = name[k]; k++; }
        names[count][k] = '\0';
        count++;
    }
    return count;
}
