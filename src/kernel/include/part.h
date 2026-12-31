/* WindClone — MBR primary partition table parser (0.1.797).
 *
 * Pure helper shared by disk.c and the host test tests/cxx/part_test.c.
 * Reads the four 16-byte primary entries at offset 446 of LBA 0 and keeps
 * only entries with a non-zero type, non-zero start LBA, non-zero sector
 * count, and a range inside the disk.  The geometry comes only from the
 * on-disk table: no LBA or size is assumed here.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PART_H
#define WINDCLONE_PART_H

#include <stdint.h>

struct wc_part_entry {
    uint8_t  index;      /* 0..3 primary entry slot, or GPT index  */
    uint8_t  type;       /* MBR partition type byte (0xEE for GPT) */
    uint8_t  gpt;        /* 1 when the entry comes from a GPT      */
    uint8_t  reserved;
    uint8_t  type_guid[16]; /* GPT partition type GUID, zero for MBR */
    uint32_t start;      /* start LBA                              */
    uint32_t sectors;    /* sector count                           */
};

struct wc_gpt_info {
    uint32_t entries_lba;
    uint32_t num_entries;
    uint32_t entry_size;
};

static inline uint32_t wc_part_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t wc_part_le64(const uint8_t *p)
{
    return (uint64_t)p[0] | ((uint64_t)p[1] << 8) |
           ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
           ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
           ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
}

/* Parse a GPT header at LBA 1.  Returns 0 on a plausible header, -1 otherwise. */
static inline int wc_part_parse_gpt_header(const uint8_t sec[512],
                                           struct wc_gpt_info *out)
{
    if (sec == 0 || out == 0)
        return -1;
    if (sec[0] != 'E' || sec[1] != 'F' || sec[2] != 'I' ||
        sec[3] != ' ' || sec[4] != 'P' || sec[5] != 'A' ||
        sec[6] != 'R' || sec[7] != 'T')
        return -1;
    uint64_t elba = wc_part_le64(sec + 72);
    uint32_t num = wc_part_le32(sec + 80);
    uint32_t esz = wc_part_le32(sec + 84);
    if (elba == 0 || elba > 0xFFFFFFFFULL || num == 0 || num > 512)
        return -1;
    if (esz < 128 || esz > 512 || (esz & 7u) != 0)
        return -1;
    out->entries_lba = (uint32_t)elba;
    out->num_entries = num;
    out->entry_size = esz;
    return 0;
}

static inline int wc_part_gpt_entry(const uint8_t *e, uint32_t entry_size,
                                    uint32_t index, uint64_t disk_sectors,
                                    struct wc_part_entry *out)
{
    if (e == 0 || out == 0 || entry_size < 128)
        return -1;
    int nonzero = 0;
    for (int i = 0; i < 16; i++)
        if (e[i] != 0) nonzero = 1;
    if (!nonzero)
        return 0;
    uint64_t first = wc_part_le64(e + 32);
    uint64_t last = wc_part_le64(e + 40);
    if (first == 0 || last < first || last >= disk_sectors || first > 0xFFFFFFFFULL)
        return 0;
    uint64_t secs = last - first + 1;
    if (secs > 0xFFFFFFFFULL)
        secs = 0xFFFFFFFFULL;
    out->index = (uint8_t)(index > 255 ? 255 : index);
    out->type = 0xEE;
    out->gpt = 1;
    out->reserved = 0;
    for (int i = 0; i < 16; i++)
        out->type_guid[i] = e[i];
    out->start = (uint32_t)first;
    out->sectors = (uint32_t)secs;
    return 1;
}

/* Return the number of valid primary entries (0..4), or -1 when the sector
 * is not an MBR (missing 0x55AA boot signature). */
static inline int wc_part_parse_mbr(const uint8_t sec[512],
                                    uint64_t disk_sectors,
                                    struct wc_part_entry out[4])
{
    if (sec == 0 || out == 0)
        return -1;
    if (sec[510] != 0x55 || sec[511] != 0xAA)
        return -1;
    int n = 0;
    for (int i = 0; i < 4; i++) {
        const uint8_t *p = sec + 446 + i * 16;
        uint8_t type = p[4];
        uint32_t start = wc_part_le32(p + 8);
        uint32_t sectors = wc_part_le32(p + 12);
        if (type == 0 || start == 0 || sectors == 0)
            continue;
        if ((uint64_t)start + (uint64_t)sectors > disk_sectors)
            continue;
        out[n].index = (uint8_t)i;
        out[n].type = type;
        out[n].gpt = 0;
        out[n].reserved = 0;
        for (int k = 0; k < 16; k++) out[n].type_guid[k] = 0;
        out[n].start = start;
        out[n].sectors = sectors;
        n++;
    }
    return n;
}

/* FAT12/16/32 partition type bytes recognised by the FAT driver. */
static inline int wc_part_is_fat(uint8_t type)
{
    return type == 0x01 || type == 0x04 || type == 0x06 ||
           type == 0x0B || type == 0x0C || type == 0x0E;
}

#endif
