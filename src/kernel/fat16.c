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