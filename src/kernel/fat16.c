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
