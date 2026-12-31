/* Host test for the 0.1.840 devices/disks lot:
 *   - MBR and GPT partition table parsing (src/kernel/include/part.h)
 *   - FAT16 and FAT32 formatting, geometry parsing, fsck repair
 *     (src/user/vfat_core.h)
 *   - du allocated-cluster accounting (src/user/dfdu_core.h)
 * Build: cc -O2 -Wall -Wextra -Werror -Isrc/user -Isrc/kernel/include \
 *          -o build/devices_test tests/cxx/devices_test.c
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "part.h"
#include "vfat_core.h"
#include "dfdu_core.h"

static int checks, fails;
static void ok(const char *name, int cond)
{
    checks++;
    if (!cond) { printf("FAIL %s\n", name); fails++; }
    else printf("ok   %s\n", name);
}

struct mem {
    uint8_t *p;
    uint32_t sectors;
};
static int mem_read(void *ctx, uint32_t lba, uint32_t count, void *buf)
{
    struct mem *m = (struct mem *)ctx;
    if ((uint64_t)lba + count > m->sectors) return -1;
    memcpy(buf, m->p + (uint64_t)lba * 512, (size_t)count * 512);
    return 0;
}
static int mem_write(void *ctx, uint32_t lba, uint32_t count, const void *buf)
{
    struct mem *m = (struct mem *)ctx;
    if ((uint64_t)lba + count > m->sectors) return -1;
    memcpy(m->p + (uint64_t)lba * 512, buf, (size_t)count * 512);
    return 0;
}

static void put_entry(uint8_t *s, int i, uint8_t type, uint32_t start, uint32_t count)
{
    uint8_t *p = s + 446 + i * 16;
    memset(p, 0, 16);
    p[4] = type;
    p[8] = (uint8_t)(start & 0xFF); p[9] = (uint8_t)((start >> 8) & 0xFF);
    p[10] = (uint8_t)((start >> 16) & 0xFF); p[11] = (uint8_t)((start >> 24) & 0xFF);
    p[12] = (uint8_t)(count & 0xFF); p[13] = (uint8_t)((count >> 8) & 0xFF);
    p[14] = (uint8_t)((count >> 16) & 0xFF); p[15] = (uint8_t)((count >> 24) & 0xFF);
}

static void test_tables(void)
{
    uint8_t sec[512];
    struct wc_part_entry parts[4];
    memset(sec, 0, sizeof sec);
    sec[510] = 0x55; sec[511] = 0xAA;
    put_entry(sec, 0, 0x0B, 2048, 28672);
    put_entry(sec, 1, 0x0C, 30720, 28672);
    int n = wc_part_parse_mbr(sec, 100000, parts);
    ok("mbr two FAT partitions", n == 2 && parts[0].start == 2048 &&
       parts[1].type == 0x0C && parts[1].sectors == 28672);
    ok("mbr identifies FAT types", wc_part_is_fat(parts[0].type) &&
       wc_part_is_fat(parts[1].type));

    uint8_t hdr[512];
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "EFI PART", 8);
    hdr[72] = 2;             /* entries LBA 2 */
    hdr[80] = 128;           /* 128 entries */
    hdr[84] = 128;           /* 128 bytes each */
    struct wc_gpt_info gi;
    ok("gpt header parsed", wc_part_parse_gpt_header(hdr, &gi) == 0);
    ok("gpt geometry", gi.entries_lba == 2 && gi.num_entries == 128 &&
       gi.entry_size == 128);
    memset(hdr, 0, 8);
    ok("gpt bad signature rejected", wc_part_parse_gpt_header(hdr, &gi) != 0);

    uint8_t ent[128];
    memset(ent, 0, sizeof ent);
    static const uint8_t basic[16] = {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,
                                      0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7};
    memcpy(ent, basic, 16);
    uint64_t first = 2048, last = 30719;
    for (int i = 0; i < 8; i++) {
        ent[32 + i] = (uint8_t)(first >> (8 * i));
        ent[40 + i] = (uint8_t)(last >> (8 * i));
    }
    struct wc_part_entry gp;
    ok("gpt entry valid", wc_part_gpt_entry(ent, 128, 2, 100000, &gp) == 1);
    ok("gpt entry geometry", gp.gpt == 1 && gp.start == 2048 &&
       gp.sectors == 28672 && gp.index == 2);
    ok("gpt entry guid", memcmp(gp.type_guid, basic, 16) == 0);
}

static void test_fat16(void)
{
    struct mem m;
    m.sectors = 32768;
    m.p = (uint8_t *)calloc(m.sectors, 512);
    struct vfat_io io = { &m, m.sectors, mem_read, mem_write };
    struct vfat_geom g;
    int r = vfat_mkfs(&io, 16, 0x12345678u, "TESTVOL", &g);
    ok("mkfs FAT16 succeeds", r == VFAT_OK && g.bits == 16);
    ok("mkfs FAT16 geometry", g.total_clusters >= 4085 && g.total_clusters <= 65524 &&
       g.spc == 1 && g.nfats == 2);
    struct vfat_geom p;
    memset(&p, 0, sizeof p);
    ok("FAT16 BPB re-read", vfat_read_geom(&io, &p) == VFAT_OK &&
       p.bits == 16 && p.serial == 0x12345678u && strcmp(p.label, "TESTVOL") == 0);
    char uuid[10];
    vfat_uuid(p.serial, uuid);
    ok("FAT16 uuid format", strcmp(uuid, "5678-1234") == 0);

    struct vfat_fsck_report rep;
    memset(&rep, 0, sizeof rep);
    ok("fresh FAT16 clean", vfat_fsck(&io, &rep) == VFAT_OK && rep.clean &&
       rep.errors == 0);

    /* Corrupt FAT[0] (media byte) in the first copy: fsck must detect it. */
    uint8_t s[512];
    mem_read(&m, p.fat_lba, 1, s);
    s[0] = 0; s[1] = 0;
    mem_write(&m, p.fat_lba, 1, s);
    memset(&rep, 0, sizeof rep);
    ok("FAT16 corruption repaired", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.errors >= 1 && rep.repaired >= 1 && !rep.clean);
    memset(&rep, 0, sizeof rep);
    ok("FAT16 clean after repair", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.clean && rep.errors == 0);
    /* Cross-copy mismatch: corrupt FAT #2, fsck copies FAT #1 back. */
    uint32_t lba2 = p.fat_lba + p.fatsz;
    mem_read(&m, lba2, 1, s);
    s[100] ^= 0xFF;
    mem_write(&m, lba2, 1, s);
    memset(&rep, 0, sizeof rep);
    ok("FAT16 copy mismatch repaired", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.errors >= 1 && !rep.clean);
    memset(&rep, 0, sizeof rep);
    ok("FAT16 copies equal after fsck", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.clean);
    free(m.p);
}

static void test_fat32(void)
{
    struct mem m;
    m.sectors = 131072;
    m.p = (uint8_t *)calloc(m.sectors, 512);
    struct vfat_io io = { &m, m.sectors, mem_read, mem_write };
    struct vfat_geom g;
    int r = vfat_mkfs(&io, 32, 0xAABBCCDDu, "BIG32", &g);
    ok("mkfs FAT32 succeeds", r == VFAT_OK && g.bits == 32);
    ok("mkfs FAT32 root cluster 2", g.root_cluster == 2 && g.total_clusters > 65000);
    struct vfat_geom p;
    memset(&p, 0, sizeof p);
    ok("FAT32 BPB re-read", vfat_read_geom(&io, &p) == VFAT_OK &&
       p.bits == 32 && strcmp(p.label, "BIG32") == 0 &&
       p.root_cluster == 2 && p.total == 131072);

    /* Corrupt a data-chain entry to point outside the volume. */
    uint8_t s[512];
    mem_read(&m, p.fat_lba, 1, s);
    vf_wr32(s + 8, 0x00100000u);       /* cluster 2 -> out of range */
    mem_write(&m, p.fat_lba, 1, s);
    struct vfat_fsck_report rep;
    memset(&rep, 0, sizeof rep);
    ok("FAT32 bad chain repaired", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.errors >= 1 && rep.repaired >= 1 && !rep.clean);
    memset(&rep, 0, sizeof rep);
    ok("FAT32 clean after repair", vfat_fsck(&io, &rep) == VFAT_OK &&
       rep.clean && rep.errors == 0);

    /* du counts allocated clusters: 1-byte file on a 2*512 cluster = 1024. */
    ok("du uses allocated clusters", dfd_du_bytes(1, 2) == 1024);
    ok("du falls back to size without blocks", dfd_du_bytes(2048, 0) == 2048);
    free(m.p);
}

int main(void)
{
    test_tables();
    test_fat16();
    test_fat32();
    printf("devices_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
