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
    uint8_t  index;      /* 0..3 primary entry slot                */
    uint8_t  type;       /* MBR partition type byte                */
    uint32_t start;      /* start LBA, from the MBR entry          */
    uint32_t sectors;    /* sector count, from the MBR entry       */
};

static inline uint32_t wc_part_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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
