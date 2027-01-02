/* WindClone — FAT12/16/32 filesystem driver. See fat.h. */
#include "fat.h"
#include "ata.h"
#include "serial.h"
#include "string.h"

#define ATTR_RO      0x01
#define ATTR_HIDDEN  0x02
#define ATTR_SYSTEM  0x04
#define ATTR_VOLID   0x08
#define ATTR_DIR     0x10
#define ATTR_ARCHIVE 0x20
#define ATTR_LFN     0x0F

static struct fat_vol vols[FAT_MAX_VOLUMES];
static int nvols;

/* Multi-sector read cache shared by every mounted volume (write-through).
 * The old single-sector cache only kept the last FAT sector, so repeated
 * directory walks and reads of the same file went back to the ATA port every
 * sector. 64 sectors = 32 KiB: a RAM directory and a small file's data stay
 * resident across lookups. Writes invalidate the whole slot's cached sectors.
 * The hit/miss counters are reported by the shell's `diskcache` command. */
#define FAT_CACHE_SECTORS 64
struct fat_cache_ent {
    int      valid;
    int      ata_slot;
    uint32_t lba;
    uint8_t  data[512];
};
static struct fat_cache_ent fat_cache[FAT_CACHE_SECTORS];
static int fat_cache_next;
static uint64_t fat_cache_hits, fat_cache_misses;

void fat_cache_stats(uint64_t *hits, uint64_t *misses)
{
    if (hits) *hits = fat_cache_hits;
    if (misses) *misses = fat_cache_misses;
}

static int fat_norm_path_internal(const struct fat_vol *v, const char *in,
                                  char *out, int cap);

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static char lower_c(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
static int ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (lower_c(*a) != lower_c(*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}
static void str_copy(char *dst, int cap, const char *src) {
    int i = 0;
    while (i < cap - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}
static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

/* --- low-level disk access -------------------------------------------- */

static int vol_read(const struct fat_vol *v, uint32_t lba, uint32_t count, void *buf)
{
    if (ata_dev_read(v->ata_slot, lba, count, buf) != 0)
        return FAT_EIO;
    return FAT_OK;
}

static int vol_write(struct fat_vol *v, uint32_t lba, uint32_t count, const void *buf)
{
    v->fat_cache_valid = 0;
    for (int i = 0; i < FAT_CACHE_SECTORS; i++) {
        if (fat_cache[i].valid && fat_cache[i].ata_slot == v->ata_slot &&
            fat_cache[i].lba >= lba && fat_cache[i].lba < lba + count)
            fat_cache[i].valid = 0;
    }
    int wr = v->stream_bulk > 0
             ? ata_dev_write_bulk(v->ata_slot, lba, count, buf)
             : ata_dev_write(v->ata_slot, lba, count, buf);
    if (wr != 0)
        return FAT_EIO;
    return FAT_OK;
}

static int fat_cache_read_sector(const struct fat_vol *v, uint32_t lba, uint8_t *buf)
{
    for (int i = 0; i < FAT_CACHE_SECTORS; i++) {
        if (fat_cache[i].valid && fat_cache[i].ata_slot == v->ata_slot &&
            fat_cache[i].lba == lba) {
            memcpy(buf, fat_cache[i].data, 512);
            fat_cache_hits++;
            return FAT_OK;
        }
    }
    fat_cache_misses++;
    if (ata_dev_read(v->ata_slot, lba, 1, buf) != 0)
        return FAT_EIO;
    struct fat_cache_ent *e = &fat_cache[fat_cache_next];
    fat_cache_next = (fat_cache_next + 1) % FAT_CACHE_SECTORS;
    memcpy(e->data, buf, 512);
    e->ata_slot = v->ata_slot;
    e->lba = lba;
    e->valid = 1;
    return FAT_OK;
}

static int fat_read_sector(struct fat_vol *v, uint32_t lba, uint8_t *buf)
{
    return fat_cache_read_sector(v, lba, buf);
}

static int fat_write_sector_all(struct fat_vol *v, uint32_t lba, const uint8_t *buf)
{
    uint32_t off = lba - v->fat_lba;
    for (int i = 0; i < v->num_fats; i++) {
        uint32_t dst = v->fat_lba + (uint32_t)i * v->fat_sectors + off;
        int r = vol_write(v, dst, 1, buf);
        if (r != FAT_OK) return r;
    }
    if (v->fat_cache_valid && v->fat_cache_lba == lba)
        memcpy(v->fat_cache, buf, 512);
    return FAT_OK;
}

/* --- FAT entry access -------------------------------------------------- */

static uint32_t fat_end_marker(const struct fat_vol *v)
{
    if (v->bits == 12) return 0xFFF;
    if (v->bits == 16) return 0xFFFF;
    return 0x0FFFFFFF;
}

static int fat_is_end(const struct fat_vol *v, uint32_t val)
{
    if (v->bits == 12) return val >= 0xFF8;
    if (v->bits == 16) return val >= 0xFFF8;
    return (val & 0x0FFFFFFF) >= 0x0FFFFFF8;
}

static int fat_is_bad(const struct fat_vol *v, uint32_t val)
{
    if (v->bits == 12) return val == 0xFF7;
    if (v->bits == 16) return val == 0xFFF7;
    return (val & 0x0FFFFFFF) == 0x0FFFFFF7;
}

static int fat_get(struct fat_vol *v, uint32_t cluster, uint32_t *out)
{
    if (cluster < 2 || cluster > v->total_clusters + 1) {
        *out = 0;
        return FAT_EINVAL;
    }
    uint8_t sec[512];
    if (v->bits == 12) {
        uint32_t off = cluster + (cluster >> 1);
        uint32_t lba = v->fat_lba + off / 512;
        uint32_t bi = off % 512;
        if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
        uint16_t pair;
        if (bi < 511) {
            pair = rd16(sec + bi);
        } else {
            uint8_t sec2[512];
            if (fat_read_sector(v, lba + 1, sec2) != FAT_OK) return FAT_EIO;
            pair = (uint16_t)(sec[511] | ((uint16_t)sec2[0] << 8));
        }
        *out = (cluster & 1) ? (uint32_t)(pair >> 4) : (uint32_t)(pair & 0xFFF);
        return FAT_OK;
    }
    if (v->bits == 16) {
        uint32_t off = cluster * 2;
        uint32_t lba = v->fat_lba + off / 512;
        uint32_t bi = off % 512;
        if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
        *out = rd16(sec + bi);
        return FAT_OK;
    }
    uint32_t off = cluster * 4;
    uint32_t lba = v->fat_lba + off / 512;
    uint32_t bi = off % 512;
    if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
    *out = rd32(sec + bi) & 0x0FFFFFFF;
    return FAT_OK;
}

static int fat_set(struct fat_vol *v, uint32_t cluster, uint32_t val)
{
    if (cluster < 2 || cluster > v->total_clusters + 1)
        return FAT_EINVAL;
    uint8_t sec[512];
    if (v->bits == 12) {
        uint32_t off = cluster + (cluster >> 1);
        uint32_t lba = v->fat_lba + off / 512;
        uint32_t bi = off % 512;
        if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
        uint16_t pair;
        if (bi < 511) {
            pair = rd16(sec + bi);
            pair = (cluster & 1) ? (uint16_t)((pair & 0x000F) | ((val & 0xFFF) << 4))
                                 : (uint16_t)((pair & 0xF000) | (val & 0xFFF));
            wr16(sec + bi, pair);
            if (fat_write_sector_all(v, lba, sec) != FAT_OK) return FAT_EIO;
        } else {
            uint8_t sec2[512];
            if (fat_read_sector(v, lba + 1, sec2) != FAT_OK) return FAT_EIO;
            pair = (uint16_t)(sec[511] | ((uint16_t)sec2[0] << 8));
            pair = (cluster & 1) ? (uint16_t)((pair & 0x000F) | ((val & 0xFFF) << 4))
                                 : (uint16_t)((pair & 0xF000) | (val & 0xFFF));
            sec[511] = (uint8_t)(pair & 0xFF);
            sec2[0] = (uint8_t)(pair >> 8);
            if (fat_write_sector_all(v, lba, sec) != FAT_OK) return FAT_EIO;
            if (fat_write_sector_all(v, lba + 1, sec2) != FAT_OK) return FAT_EIO;
        }
        return FAT_OK;
    }
    if (v->bits == 16) {
        uint32_t off = cluster * 2;
        uint32_t lba = v->fat_lba + off / 512;
        uint32_t bi = off % 512;
        if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
        wr16(sec + bi, (uint16_t)(val & 0xFFFF));
        if (fat_write_sector_all(v, lba, sec) != FAT_OK) return FAT_EIO;
        return FAT_OK;
    }
    uint32_t off = cluster * 4;
    uint32_t lba = v->fat_lba + off / 512;
    uint32_t bi = off % 512;
    if (fat_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
    uint32_t old = rd32(sec + bi);
    wr32(sec + bi, (old & 0xF0000000u) | (val & 0x0FFFFFFFu));
    if (fat_write_sector_all(v, lba, sec) != FAT_OK) return FAT_EIO;
    return FAT_OK;
}

static int fat_update_fsinfo(struct fat_vol *v)
{
    if (v->bits != 32 || v->fsinfo_lba == 0)
        return FAT_OK;
    uint8_t sec[512];
    if (vol_read(v, v->fsinfo_lba, 1, sec) != FAT_OK) return FAT_EIO;
    if (rd32(sec) != 0x41615252u || rd32(sec + 484) != 0x61417272u)
        return FAT_OK;   /* no valid FSInfo; the driver does not need it */
    uint32_t freec = v->total_clusters - v->used_clusters;
    wr32(sec + 488, freec);
    wr32(sec + 492, v->alloc_hint >= 2 ? v->alloc_hint : 2);
    return vol_write(v, v->fsinfo_lba, 1, sec);
}

static int alloc_cluster(struct fat_vol *v, uint32_t *out)
{
    uint32_t start = v->alloc_hint;
    if (start < 2 || start > v->total_clusters + 1) start = 2;
    for (uint32_t pass = 0; pass < 2; pass++) {
        uint32_t lo = pass == 0 ? start : 2;
        uint32_t hi = pass == 0 ? v->total_clusters + 1 : start - 1;
        for (uint32_t c = lo; c <= hi; c++) {
            uint32_t val = 1;
            if (fat_get(v, c, &val) != FAT_OK) return FAT_EIO;
            if (val == 0) {
                int r = fat_set(v, c, fat_end_marker(v));
                if (r != FAT_OK) return r;
                v->used_clusters++;
                v->alloc_hint = (c >= v->total_clusters + 1) ? 2 : c + 1;
                *out = c;
                return FAT_OK;
            }
        }
    }
    return FAT_ENOSPC;
}

static int free_chain(struct fat_vol *v, uint32_t first)
{
    uint32_t c = first;
    uint32_t guard = 0;
    while (c >= 2 && c <= v->total_clusters + 1 && guard++ <= v->total_clusters + 1) {
        uint32_t next = 0;
        if (fat_get(v, c, &next) != FAT_OK) return FAT_EIO;
        if (fat_set(v, c, 0) != FAT_OK) return FAT_EIO;
        if (v->used_clusters > 0) v->used_clusters--;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) break;
        c = next;
    }
    return FAT_OK;
}

static int read_cluster(struct fat_vol *v, uint32_t cluster, uint8_t *buf)
{
    if (cluster < 2 || cluster > v->total_clusters + 1) return FAT_EINVAL;
    uint32_t lba = v->data_lba + (cluster - 2) * v->sec_per_cluster;
    for (uint32_t s = 0; s < v->sec_per_cluster; s++) {
        int r = fat_cache_read_sector(v, lba + s, buf + (size_t)s * 512);
        if (r != FAT_OK) return r;
    }
    return FAT_OK;
}

static int write_cluster(struct fat_vol *v, uint32_t cluster, const uint8_t *buf)
{
    if (cluster < 2 || cluster > v->total_clusters + 1) return FAT_EINVAL;
    uint32_t lba = v->data_lba + (cluster - 2) * v->sec_per_cluster;
    return vol_write(v, lba, v->sec_per_cluster, buf);
}

/* --- format helpers ---------------------------------------------------- */

static int is_sfn_char(char c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    const char *ok = "$%'-_@~`!(){}^#&";
    for (const char *p = ok; *p; p++)
        if (c == *p) return 1;
    return 0;
}

/* Strict uppercase 8.3, no LFN needed. */
static int strict_83(const char *name, uint8_t out[11])
{
    int dot = -1;
    int len = str_len(name);
    if (len == 0 || len > 12) return 0;
    for (int i = 0; i < len; i++) {
        if (name[i] == '.') {
            if (dot >= 0) return 0;
            dot = i;
        }
    }
    int base_len = dot >= 0 ? dot : len;
    int ext_len = dot >= 0 ? len - dot - 1 : 0;
    if (base_len < 1 || base_len > 8 || ext_len > 3) return 0;
    for (int i = 0; i < 11; i++) out[i] = ' ';
    for (int i = 0; i < base_len; i++) {
        if (!is_sfn_char(name[i])) return 0;
        out[i] = (uint8_t)name[i];
    }
    for (int i = 0; i < ext_len; i++) {
        if (!is_sfn_char(name[dot + 1 + i])) return 0;
        out[8 + i] = (uint8_t)name[dot + 1 + i];
    }
    return 1;
}

static uint8_t sfn_checksum(const uint8_t name[11])
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + name[i]);
    return sum;
}

static void sfn_from_raw(const uint8_t e[32], char *out, int cap)
{
    int n = 0;
    int lower_base = (e[12] & 0x08) != 0;
    int lower_ext = (e[12] & 0x10) != 0;
    for (int i = 0; i < 8 && e[i] != ' '; i++) {
        if (n < cap - 1) {
            char c = (char)e[i];
            if (lower_base && c >= 'A' && c <= 'Z') c = (char)(c + 32);
            out[n++] = c;
        }
    }
    if (e[8] != ' ') {
        if (n < cap - 1) out[n++] = '.';
        for (int i = 8; i < 11 && e[i] != ' '; i++) {
            if (n < cap - 1) {
                char c = (char)e[i];
                if (lower_ext && c >= 'A' && c <= 'Z') c = (char)(c + 32);
                out[n++] = c;
            }
        }
    }
    out[n] = '\0';
}

/* --- directory iteration ---------------------------------------------- */

static int dir_is_fixed(const struct fat_vol *v, uint32_t first)
{
    return first == 0 && v->bits != 32;
}

static uint32_t dir_capacity(struct fat_vol *v, uint32_t first)
{
    if (dir_is_fixed(v, first))
        return (uint32_t)v->root_sectors * 16;
    if (first < 2 || first > v->total_clusters + 1)
        return 0;
    uint32_t epc = v->cluster_bytes / 32;
    uint32_t c = first;
    uint32_t clusters = 0;
    while (c >= 2 && c <= v->total_clusters + 1 && clusters <= v->total_clusters) {
        clusters++;
        uint32_t next = 0;
        if (fat_get(v, c, &next) != FAT_OK) break;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) break;
        c = next;
    }
    return clusters * epc;
}

/* Map a directory entry index to an absolute LBA and 32-byte slot (0..15). */
static int dir_locate(struct fat_vol *v, uint32_t first, uint32_t index,
                      uint32_t *lba_out, int *slot_out)
{
    if (dir_is_fixed(v, first)) {
        if (index >= (uint32_t)v->root_sectors * 16) return 0;
        *lba_out = v->root_lba + index / 16;
        *slot_out = (int)(index % 16);
        return 1;
    }
    uint32_t epc = v->cluster_bytes / 32;
    uint32_t cl_idx = index / epc;
    uint32_t c = first;
    for (uint32_t i = 0; i < cl_idx; i++) {
        uint32_t next = 0;
        if (c < 2 || fat_get(v, c, &next) != FAT_OK) return 0;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) return 0;
        c = next;
    }
    if (c < 2 || c > v->total_clusters + 1) return 0;
    uint32_t off = (index % epc) * 32;
    *lba_out = v->data_lba + (c - 2) * v->sec_per_cluster + off / 512;
    *slot_out = (int)((off % 512) / 32);
    return 1;
}

static int dir_read_slot(struct fat_vol *v, uint32_t lba, int slot, uint8_t e[32])
{
    uint8_t sec[512];
    if (fat_cache_read_sector(v, lba, sec) != FAT_OK) return FAT_EIO;
    memcpy(e, sec + slot * 32, 32);
    return FAT_OK;
}

static int dir_write_slot(struct fat_vol *v, uint32_t lba, int slot, const uint8_t e[32])
{
    uint8_t sec[512];
    if (vol_read(v, lba, 1, sec) != FAT_OK) return FAT_EIO;
    memcpy(sec + slot * 32, e, 32);
    return vol_write(v, lba, 1, sec);
}

static int dir_entry_is_free(const uint8_t e[32])
{
    return e[0] == 0x00 || e[0] == 0xE5;
}

static int dir_extend(struct fat_vol *v, uint32_t first)
{
    if (dir_is_fixed(v, first)) return FAT_ENOSPC;
    uint32_t last = first;
    if (last < 2) return FAT_EINVAL;
    for (uint32_t guard = 0; guard <= v->total_clusters; guard++) {
        uint32_t next = 0;
        if (fat_get(v, last, &next) != FAT_OK) return FAT_EIO;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) break;
        last = next;
    }
    uint32_t fresh = 0;
    int r = alloc_cluster(v, &fresh);
    if (r != FAT_OK) return r;
    static uint8_t zeros[FAT_CLUSTER_MAX];
    memset(zeros, 0, v->cluster_bytes);
    r = write_cluster(v, fresh, zeros);
    if (r != FAT_OK) { free_chain(v, fresh); return r; }
    r = fat_set(v, last, fresh);
    if (r != FAT_OK) { free_chain(v, fresh); return r; }
    return FAT_OK;
}

struct lfn_state {
    uint16_t chars[20 * 13];
    uint8_t  seen[20];
    uint32_t slots[20];
    int      nslots;
    int      max_seq;
    int      any;
    uint8_t  checksum;
};

static void lfn_reset(struct lfn_state *l)
{
    l->nslots = 0;
    l->max_seq = 0;
    l->any = 0;
    l->checksum = 0;
    for (int i = 0; i < 20; i++) l->seen[i] = 0;
}

static void lfn_feed(struct lfn_state *l, const uint8_t e[32], uint32_t index)
{
    int seq = e[0] & 0x1F;
    if (seq < 1 || seq > 20 || l->nslots >= 20) { lfn_reset(l); return; }
    if (l->nslots == 0) {
        memset(l->chars, 0, sizeof l->chars);
        memset(l->seen, 0, sizeof l->seen);
    }
    static const int off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    for (int i = 0; i < 13; i++) {
        uint16_t u = rd16(e + off[i]);
        l->chars[(seq - 1) * 13 + i] = u;
    }
    l->seen[seq - 1] = 1;
    l->slots[l->nslots++] = index;
    if (seq > l->max_seq) l->max_seq = seq;
    l->checksum = e[13];
    l->any = 1;
}

/* Build the display name of an SFN entry, using the pending LFN if valid. */
static void lfn_name(const struct lfn_state *l, const uint8_t e[32], char *out, int cap)
{
    int valid = l->any && l->nslots > 0 && l->max_seq > 0 &&
                l->checksum == sfn_checksum(e);
    if (valid) {
        for (int i = 0; i < l->max_seq; i++)
            if (!l->seen[i]) valid = 0;
    }
    if (valid) {
        int n = 0;
        int total = l->max_seq * 13;
        for (int i = 0; i < total && n < cap - 1; i++) {
            uint16_t u = l->chars[i];
            if (u == 0x0000) break;
            if (u == 0xFFFF) continue;
            out[n++] = (u < 128) ? (char)u : '?';
        }
        out[n] = '\0';
        return;
    }
    sfn_from_raw(e, out, cap);
}

static uint32_t entry_first_cluster(const struct fat_vol *v, const uint8_t e[32])
{
    uint32_t lo = rd16(e + 26);
    if (v->bits == 32) {
        uint32_t hi = rd16(e + 20);
        return lo | (hi << 16);
    }
    return lo;
}

static void entry_set_cluster(const struct fat_vol *v, uint8_t e[32], uint32_t c)
{
    wr16(e + 26, (uint16_t)(c & 0xFFFF));
    if (v->bits == 32)
        wr16(e + 20, (uint16_t)((c >> 16) & 0xFFFF));
    else
        wr16(e + 20, 0);
}

/* Find an entry by name (case-insensitive) inside a directory.
 * `indices` receives the LFN slots followed by the SFN slot. */
static int dir_find(struct fat_vol *v, uint32_t dir_first, const char *name,
                    struct fat_entry *out, uint32_t *indices, int *n_indices)
{
    uint32_t cap = dir_capacity(v, dir_first);
    struct lfn_state l;
    lfn_reset(&l);
    for (uint32_t idx = 0; idx < cap; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) break;
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) return FAT_EIO;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) { lfn_reset(&l); continue; }
        uint8_t attr = e[11];
        if ((attr & 0x3F) == ATTR_LFN) { lfn_feed(&l, e, idx); continue; }
        char decoded[FAT_NAME_MAX];
        lfn_name(&l, e, decoded, sizeof decoded);
        int saved_n = l.nslots;
        uint32_t saved_slots[20];
        for (int i = 0; i < saved_n; i++) saved_slots[i] = l.slots[i];
        lfn_reset(&l);
        if (attr & ATTR_VOLID) continue;
        if (ci_eq(decoded, name)) {
            if (out) {
                str_copy(out->name, sizeof out->name, decoded);
                out->size = rd32(e + 28);
                out->first_cluster = entry_first_cluster(v, e);
                out->attr = attr;
                out->is_dir = (attr & ATTR_DIR) != 0;
            }
            if (indices && n_indices) {
                for (int i = 0; i < saved_n; i++) indices[i] = saved_slots[i];
                indices[saved_n] = idx;
                *n_indices = saved_n + 1;
            }
            return FAT_OK;
        }
    }
    return FAT_ENOENT;
}

/* List entries in a directory; skips volume label and dot entries. */
int fat_list_dir(int vidx, const char *path, struct fat_entry *out, int max)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !out || max <= 0)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path ? path : "/", rel, sizeof rel);
    if (r != FAT_OK) return r;

    uint32_t dir_first;
    if (rel[0] == '\0') {
        dir_first = (v->bits == 32) ? v->root_cluster : 0;
    } else {
        /* Resolve directory path. */
        uint32_t cur = (v->bits == 32) ? v->root_cluster : 0;
        char *p = rel;
        while (*p) {
            char comp[FAT_NAME_MAX];
            int ci = 0;
            while (*p && *p != '/') { if (ci < FAT_NAME_MAX - 1) comp[ci++] = *p; p++; }
            comp[ci] = '\0';
            if (*p == '/') p++;
            struct fat_entry de;
            r = dir_find(v, cur, comp, &de, NULL, NULL);
            if (r != FAT_OK) return r;
            if (!de.is_dir) return FAT_ENOTDIR;
            cur = de.first_cluster ? de.first_cluster
                                   : (v->bits == 32 ? v->root_cluster : 0);
        }
        dir_first = cur;
    }

    uint32_t cap = dir_capacity(v, dir_first);
    struct lfn_state l;
    lfn_reset(&l);
    int count = 0;
    for (uint32_t idx = 0; idx < cap && count < max; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) break;
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) return FAT_EIO;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) { lfn_reset(&l); continue; }
        uint8_t attr = e[11];
        if ((attr & 0x3F) == ATTR_LFN) { lfn_feed(&l, e, idx); continue; }
        char decoded[FAT_NAME_MAX];
        lfn_name(&l, e, decoded, sizeof decoded);
        lfn_reset(&l);
        if (attr & ATTR_VOLID) continue;
        if (strcmp(decoded, ".") == 0 || strcmp(decoded, "..") == 0) continue;
        if (decoded[0] == '\0') continue;
        struct fat_entry *fe = &out[count++];
        str_copy(fe->name, sizeof fe->name, decoded);
        fe->size = rd32(e + 28);
        fe->first_cluster = entry_first_cluster(v, e);
        fe->attr = attr;
        fe->is_dir = (attr & ATTR_DIR) != 0;
    }
    return count;
}

/* Find a single entry by full path. */
int fat_stat(int vidx, const char *path, struct fat_entry *out)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    if (rel[0] == '\0') {
        if (out) {
            str_copy(out->name, sizeof out->name, v->label);
            out->size = 0; out->first_cluster = v->bits == 32 ? v->root_cluster : 0;
            out->attr = ATTR_DIR; out->is_dir = 1;
        }
        return FAT_OK;
    }
    const char *slash = NULL;
    for (const char *p = rel; *p; p++) if (*p == '/') slash = p;
    char parent[FAT_NAME_MAX * 2];
    const char *name = rel;
    if (slash) {
        int plen = (int)(slash - rel);
        if (plen >= (int)sizeof parent) return FAT_ENAMETOOLONG;
        memcpy(parent, rel, (size_t)plen); parent[plen] = '\0';
        name = slash + 1;
    } else {
        parent[0] = '\0';
    }
    uint32_t pfirst = (v->bits == 32) ? v->root_cluster : 0;
    if (parent[0] != '\0') {
        /* resolve parent directory */
        r = -1;
        uint32_t cur = (v->bits == 32) ? v->root_cluster : 0;
        char *p = parent;
        while (*p) {
            char comp[FAT_NAME_MAX]; int ci = 0;
            while (*p && *p != '/') { if (ci < FAT_NAME_MAX - 1) comp[ci++] = *p; p++; }
            comp[ci] = '\0';
            if (*p == '/') p++;
            struct fat_entry de;
            r = dir_find(v, cur, comp, &de, NULL, NULL);
            if (r != FAT_OK) return r;
            if (!de.is_dir) return FAT_ENOTDIR;
            cur = de.first_cluster ? de.first_cluster
                                   : (v->bits == 32 ? v->root_cluster : 0);
        }
        pfirst = cur;
    }
    return dir_find(v, pfirst, name, out, NULL, NULL);
}

int fat_is_dir(int vidx, const char *path)
{
    struct fat_entry e;
    int r = fat_stat(vidx, path, &e);
    if (r == FAT_ENOENT || r == FAT_ENOTDIR) return 0;
    if (r != FAT_OK) return 0;
    return e.is_dir ? 1 : 0;
}

/* --- path normalisation ------------------------------------------------ */

static int fat_norm_path_internal(const struct fat_vol *v, const char *in, char *out, int cap)
{
    if (!in) in = "/";
    if (in[0] && in[1] == ':' && ((in[0] >= 'A' && in[0] <= 'Z') ||
                                  (in[0] >= 'a' && in[0] <= 'z'))) {
        (void)v;
        in += 2;
    }
    int n = 0;
    while (*in) {
        char c = *in;
        if (c == '\\') c = '/';
        if (c == '/') {
            if (n > 0 && out[n - 1] != '/') out[n++] = '/';
            in++;
            continue;
        }
        if (n >= cap - 1) return FAT_ENAMETOOLONG;
        out[n++] = c;
        in++;
    }
    while (n > 0 && out[n - 1] == '/') n--;
    out[n] = '\0';
    /* Reject empty components and . / .. names here; callers resolve paths
     * canonically before reaching the filesystem. */
    int start = 0;
    while (out[start]) {
        int end = start;
        while (out[end] && out[end] != '/') end++;
        int len = end - start;
        if (len == 0) return FAT_EINVAL;
        if ((len == 1 && out[start] == '.') ||
            (len == 2 && out[start] == '.' && out[start + 1] == '.'))
            return FAT_EINVAL;
        start = out[end] ? end + 1 : end;
    }
    return FAT_OK;
}

/* Resolve a normalised path's parent and leaf name. */
static int split_parent(const char *rel, char *parent, int pcap,
                        char *name, int ncap)
{
    if (rel[0] == '\0') return FAT_EINVAL;
    const char *slash = NULL;
    for (const char *p = rel; *p; p++) if (*p == '/') slash = p;
    const char *leaf = rel;
    int plen = 0;
    if (slash) {
        plen = (int)(slash - rel);
        leaf = slash + 1;
    }
    if (plen >= pcap || str_len(leaf) >= ncap) return FAT_ENAMETOOLONG;
    if (plen == 0) parent[0] = '\0';
    else { memcpy(parent, rel, (size_t)plen); parent[plen] = '\0'; }
    str_copy(name, ncap, leaf);
    if (name[0] == '\0') return FAT_EINVAL;
    return FAT_OK;
}

static int resolve_parent_cluster(struct fat_vol *v, const char *parent, uint32_t *out)
{
    uint32_t cur = (v->bits == 32) ? v->root_cluster : 0;
    if (parent[0] == '\0') { *out = cur; return FAT_OK; }
    char tmp[FAT_NAME_MAX * 2];
    str_copy(tmp, sizeof tmp, parent);
    char *p = tmp;
    while (*p) {
        char comp[FAT_NAME_MAX]; int ci = 0;
        while (*p && *p != '/') { if (ci < FAT_NAME_MAX - 1) comp[ci++] = *p; p++; }
        comp[ci] = '\0';
        if (*p == '/') p++;
        struct fat_entry de;
        int r = dir_find(v, cur, comp, &de, NULL, NULL);
        if (r != FAT_OK) return r;
        if (!de.is_dir) return FAT_ENOTDIR;
        cur = de.first_cluster ? de.first_cluster
                               : (v->bits == 32 ? v->root_cluster : 0);
    }
    *out = cur;
    return FAT_OK;
}

/* --- adding and deleting directory entries ----------------------------- */

/* Build a short alias for a name that cannot be represented as uppercase 8.3. */
static int make_short_alias(struct fat_vol *v, uint32_t dir_first, const char *name,
                            uint8_t out[11])
{
    char upper[FAT_NAME_MAX];
    int n = 0;
    for (int i = 0; name[i] && i < FAT_NAME_MAX - 1; i++) {
        char c = name[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (is_sfn_char(c)) upper[n++] = c;
        else if (c == '.') upper[n++] = '.';
    }
    upper[n] = '\0';
    char base[16]; int bl = 0;
    char ext[8]; int el = 0;
    const char *dot = NULL;
    for (int i = 0; i < n; i++) if (upper[i] == '.') dot = upper + i;
    int base_len = dot ? (int)(dot - upper) : n;
    for (int i = 0; i < base_len && bl < 8; i++)
        if (upper[i] != '.') base[bl++] = upper[i];
    if (dot) {
        for (const char *p = dot + 1; *p && el < 3; p++)
            if (*p != '.') ext[el++] = *p;
    }
    if (bl == 0) { base[0] = 'F'; base[1] = 'I'; base[2] = 'L'; base[3] = 'E'; bl = 4; }
    base[bl] = '\0';
    ext[el] = '\0';

    for (int num = 1; num < 1000; num++) {
        char nb[16];
        char numbuf[8]; int ni = 0;
        int t = num;
        while (t > 0) { numbuf[ni++] = (char)('0' + t % 10); t /= 10; }
        int keep = 8 - 1 - ni;
        if (keep < 1) keep = 1;
        int o = 0;
        for (int i = 0; i < bl && i < keep; i++) nb[o++] = base[i];
        nb[o++] = '~';
        for (int i = ni - 1; i >= 0; i--) nb[o++] = numbuf[i];
        uint8_t cand[11];
        for (int i = 0; i < 11; i++) cand[i] = ' ';
        for (int i = 0; i < o; i++) cand[i] = (uint8_t)nb[i];
        for (int i = 0; i < el; i++) cand[8 + i] = (uint8_t)ext[i];

        /* Collision check against existing SFN entries. */
        int clash = 0;
        uint32_t cap = dir_capacity(v, dir_first);
        for (uint32_t idx = 0; idx < cap; idx++) {
            uint32_t lba; int slot;
            if (!dir_locate(v, dir_first, idx, &lba, &slot)) break;
            uint8_t e[32];
            if (dir_read_slot(v, lba, slot, e) != FAT_OK) return FAT_EIO;
            if (e[0] == 0x00) break;
            if (e[0] == 0xE5) continue;
            if ((e[11] & 0x3F) == ATTR_LFN) continue;
            int same = 1;
            for (int j = 0; j < 11; j++) if (e[j] != cand[j]) { same = 0; break; }
            if (same) { clash = 1; break; }
        }
        if (!clash) { memcpy(out, cand, 11); return FAT_OK; }
    }
    return FAT_ENOSPC;
}

static void make_lfn_entry(uint8_t e[32], const char *name, int seq, int last,
                           uint8_t checksum)
{
    memset(e, 0, 32);
    e[0] = (uint8_t)(seq | (last ? 0x40 : 0));
    e[11] = ATTR_LFN;
    e[12] = 0;
    e[13] = checksum;
    wr16(e + 26, 0);
    static const int off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    int len = str_len(name);
    for (int i = 0; i < 13; i++) {
        int pos = (seq - 1) * 13 + i;
        uint16_t u;
        if (pos < len) u = (uint8_t)name[pos];
        else if (pos == len) u = 0x0000;
        else u = 0xFFFF;
        wr16(e + off[i], u);
    }
}

static void make_sfn_entry(uint8_t e[32], const uint8_t name11[11],
                           uint8_t attr, uint32_t first_cluster, uint32_t size,
                           const struct fat_vol *v)
{
    memset(e, 0, 32);
    memcpy(e, name11, 11);
    e[11] = attr;
    e[12] = 0;
    /* 1980-01-01 00:00:00 so every entry has a valid DOS date. */
    wr16(e + 14, 0);
    wr16(e + 16, 0x0021);
    wr16(e + 18, 0x0021);
    wr16(e + 20, (uint16_t)((v->bits == 32) ? ((first_cluster >> 16) & 0xFFFF) : 0));
    wr16(e + 22, 0);
    wr16(e + 24, 0x0021);
    wr16(e + 26, (uint16_t)(first_cluster & 0xFFFF));
    wr32(e + 28, size);
}

static int add_dir_entry(struct fat_vol *v, uint32_t dir_first, const char *name,
                         uint8_t attr, uint32_t first_cluster, uint32_t size,
                         uint32_t *slot_index_out)
{
    int len = str_len(name);
    if (len == 0 || len >= FAT_NAME_MAX) return FAT_ENAMETOOLONG;
    uint8_t sfn[11];
    int lfn_count = 0;
    if (!strict_83(name, sfn)) {
        int r = make_short_alias(v, dir_first, name, sfn);
        if (r != FAT_OK) return r;
        lfn_count = (len + 12) / 13;
        if (lfn_count > 20) return FAT_ENAMETOOLONG;
    }
    int need = lfn_count + 1;

    uint32_t cap = dir_capacity(v, dir_first);
    uint32_t run_start = 0;
    int found = 0;
    int run_at_end = 0;
    uint32_t run_start_tmp = 0;
    uint32_t run_len = 0;
    for (uint32_t idx = 0; idx < cap; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) { cap = idx; break; }
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) return FAT_EIO;
        int free_slot = dir_entry_is_free(e);
        if (free_slot) {
            if (run_len == 0) { run_start_tmp = idx; run_at_end = (e[0] == 0x00); }
            else if (run_at_end) { /* still in tail after end marker */ }
            run_len++;
            if (e[0] == 0x00) {
                /* Entries after 0x00 are unused: the tail is free. */
                run_len = cap - run_start_tmp;
                run_at_end = 1;
            }
            if (run_len >= (uint32_t)need) {
                run_start = run_start_tmp;
                found = 1;
                break;
            }
        } else {
            run_len = 0;
            run_at_end = 0;
        }
    }

    if (!found) {
        if (dir_is_fixed(v, dir_first)) return FAT_ENOSPC;
        run_start = cap;
        run_at_end = 1;
        while (cap - run_start < (uint32_t)need) {
            int r = dir_extend(v, dir_first);
            if (r != FAT_OK) return r;
            cap = dir_capacity(v, dir_first);
            if (cap < run_start + (uint32_t)need + 0) {
                /* dir_extend adds at least one cluster; keep going if the
                 * cluster is smaller than the needed run. */
            }
        }
        found = 1;
    }
    if (!found) return FAT_ENOSPC;

    uint8_t checksum = sfn_checksum(sfn);
    for (int i = 0; i < lfn_count; i++) {
        uint32_t idx = run_start + (uint32_t)i;
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) return FAT_EIO;
        uint8_t e[32];
        int seq = lfn_count - i;
        make_lfn_entry(e, name, seq, i == 0, checksum);
        int r = dir_write_slot(v, lba, slot, e);
        if (r != FAT_OK) return r;
    }
    {
        uint32_t idx = run_start + (uint32_t)lfn_count;
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) return FAT_EIO;
        uint8_t e[32];
        make_sfn_entry(e, sfn, attr, first_cluster, size, v);
        int r = dir_write_slot(v, lba, slot, e);
        if (r != FAT_OK) return r;
        if (slot_index_out) *slot_index_out = idx;
    }
    /* Zero the terminator after our run when it was placed at the end. */
    if (run_at_end) {
        uint32_t after = run_start + (uint32_t)need;
        if (after < cap) {
            uint32_t lba; int slot;
            if (dir_locate(v, dir_first, after, &lba, &slot)) {
                uint8_t zero[32];
                memset(zero, 0, 32);
                dir_write_slot(v, lba, slot, zero);
            }
        }
    }
    return FAT_OK;
}

static int mark_entry_deleted(struct fat_vol *v, uint32_t dir_first,
                              const uint32_t *indices, int n)
{
    for (int i = 0; i < n; i++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, indices[i], &lba, &slot)) continue;
        uint8_t sec[512];
        if (vol_read(v, lba, 1, sec) != FAT_OK) return FAT_EIO;
        sec[slot * 32] = 0xE5;
        int r = vol_write(v, lba, 1, sec);
        if (r != FAT_OK) return r;
    }
    return FAT_OK;
}

/* --- file I/O ---------------------------------------------------------- */

int fat_read_file(int vidx, const char *path, void *buf, uint32_t cap, uint32_t *size_out)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path || !buf)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    char parent[FAT_NAME_MAX * 2], name[FAT_NAME_MAX];
    r = split_parent(rel, parent, sizeof parent, name, sizeof name);
    if (r != FAT_OK) return r;
    uint32_t pfirst = 0;
    r = resolve_parent_cluster(v, parent, &pfirst);
    if (r != FAT_OK) return r;
    struct fat_entry e;
    r = dir_find(v, pfirst, name, &e, NULL, NULL);
    if (r != FAT_OK) return r;
    if (e.is_dir) return FAT_EISDIR;
    if (size_out) *size_out = e.size;
    uint32_t want = e.size < cap ? e.size : cap;
    if (want == 0) return 0;

    static uint8_t cbuf[FAT_CLUSTER_MAX];
    uint32_t got = 0;
    uint32_t c = e.first_cluster;
    uint32_t guard = 0;
    while (got < want && c >= 2 && c <= v->total_clusters + 1 &&
           guard++ <= v->total_clusters + 1) {
        r = read_cluster(v, c, cbuf);
        if (r != FAT_OK) return r;
        uint32_t chunk = v->cluster_bytes;
        if (chunk > want - got) chunk = want - got;
        memcpy((uint8_t *)buf + got, cbuf, chunk);
        got += chunk;
        if (got >= want) break;
        uint32_t next = 0;
        if (fat_get(v, c, &next) != FAT_OK) break;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) break;
        c = next;
    }
    return (int)got;
}

int fat_write_file(int vidx, const char *path, const void *data, uint32_t size)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    if (!data && size > 0) return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    char parent[FAT_NAME_MAX * 2], name[FAT_NAME_MAX];
    r = split_parent(rel, parent, sizeof parent, name, sizeof name);
    if (r != FAT_OK) return r;
    if (str_len(name) >= FAT_NAME_MAX) return FAT_ENAMETOOLONG;
    uint32_t pfirst = 0;
    r = resolve_parent_cluster(v, parent, &pfirst);
    if (r != FAT_OK) return r;

    struct fat_entry existing;
    uint32_t existing_slots[21];
    int nexisting_slots = 0;
    int existed = (dir_find(v, pfirst, name, &existing, existing_slots, &nexisting_slots) == FAT_OK);
    if (existed && existing.is_dir) return FAT_EISDIR;

    uint32_t first_new = 0;
    uint32_t prev = 0;
    uint32_t remaining = size;
    const uint8_t *src = (const uint8_t *)data;
    static uint8_t cbuf[FAT_CLUSTER_MAX];
    uint32_t allocated = 0;

    while (remaining > 0 || (size > 0 && allocated == 0)) {
        if (size == 0) break;
        uint32_t c = 0;
        r = alloc_cluster(v, &c);
        if (r != FAT_OK) { if (first_new) free_chain(v, first_new); return r; }
        if (prev) {
            r = fat_set(v, prev, c);
            if (r != FAT_OK) { free_chain(v, c); free_chain(v, first_new); return r; }
        } else {
            first_new = c;
        }
        prev = c;
        uint32_t chunk = remaining > v->cluster_bytes ? v->cluster_bytes : remaining;
        memset(cbuf, 0, v->cluster_bytes);
        if (src && chunk > 0) memcpy(cbuf, src + (size - remaining), chunk);
        r = write_cluster(v, c, cbuf);
        if (r != FAT_OK) { free_chain(v, first_new); return r; }
        remaining -= chunk;
        allocated++;
        if (remaining == 0) break;
    }

    if (existed) {
        uint32_t lba; int slot;
        if (!dir_locate(v, pfirst, existing_slots[nexisting_slots - 1], &lba, &slot)) {
            if (first_new) free_chain(v, first_new);
            return FAT_EIO;
        }
        uint8_t e[32];
        r = dir_read_slot(v, lba, slot, e);
        if (r == FAT_OK) {
            entry_set_cluster(v, e, first_new);
            wr32(e + 28, size);
            e[11] = (uint8_t)((e[11] & ~ATTR_DIR) | ATTR_ARCHIVE);
            r = dir_write_slot(v, lba, slot, e);
        }
        if (r != FAT_OK) { if (first_new) free_chain(v, first_new); return r; }
        if (existing.first_cluster >= 2)
            free_chain(v, existing.first_cluster);
    } else {
        r = add_dir_entry(v, pfirst, name, ATTR_ARCHIVE, first_new, size, NULL);
        if (r != FAT_OK) { if (first_new) free_chain(v, first_new); return r; }
    }
    fat_update_fsinfo(v);
    return FAT_OK;
}

/* --- flux de fichiers sans limite de taille (0.1.933) ------------------ */

#define FAT_STREAM_MAX 8

struct fat_stream {
    int used;
    struct fat_vol *v;
    int vidx;
    int writable;
    int dirty;
    uint32_t dir_lba;
    int dir_slot;
    uint32_t first_cluster;
    uint32_t last_cluster;
    uint32_t clusters;
    uint32_t size;
    uint32_t rd_index;
    uint32_t rd_cluster;
    int rd_valid;
};

static struct fat_stream fat_streams[FAT_STREAM_MAX];

static int stream_cluster_at(struct fat_stream *st, uint32_t index,
                             uint32_t *out)
{
    struct fat_vol *v = st->v;
    uint32_t c;
    uint32_t i;
    if (st->first_cluster < 2) return FAT_EIO;
    if (st->rd_valid && index >= st->rd_index) {
        c = st->rd_cluster;
        i = st->rd_index;
    } else {
        c = st->first_cluster;
        i = 0;
    }
    while (i < index) {
        uint32_t next = 0;
        if (fat_get(v, c, &next) != FAT_OK) return FAT_EIO;
        if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2)
            return FAT_EIO;
        c = next;
        i++;
    }
    if (c < 2 || c > v->total_clusters + 1) return FAT_EIO;
    st->rd_index = index;
    st->rd_cluster = c;
    st->rd_valid = 1;
    *out = c;
    return FAT_OK;
}

static int stream_grow(struct fat_stream *st, uint32_t need)
{
    struct fat_vol *v = st->v;
    while (st->clusters < need) {
        uint32_t c = 0;
        int r = alloc_cluster(v, &c);
        if (r != FAT_OK) return r;
        if (st->first_cluster < 2) {
            st->first_cluster = c;
            st->last_cluster = c;
        } else {
            r = fat_set(v, st->last_cluster, c);
            if (r != FAT_OK) { free_chain(v, c); return r; }
            st->last_cluster = c;
        }
        st->clusters++;
    }
    return FAT_OK;
}

static int stream_flush_entry(struct fat_stream *st)
{
    if (!st->writable || !st->dirty) return FAT_OK;
    uint8_t e[32];
    int r = dir_read_slot(st->v, st->dir_lba, st->dir_slot, e);
    if (r != FAT_OK) return r;
    entry_set_cluster(st->v, e, st->first_cluster >= 2 ? st->first_cluster : 0);
    wr32(e + 28, st->size);
    e[11] = (uint8_t)((e[11] & ~ATTR_DIR) | ATTR_ARCHIVE);
    r = dir_write_slot(st->v, st->dir_lba, st->dir_slot, e);
    if (r == FAT_OK) {
        st->dirty = 0;
        fat_update_fsinfo(st->v);
    }
    return r;
}

int fat_stream_open(int vidx, const char *path, int write, int truncate,
                    int *handle_out, uint32_t *size_out)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path ||
        !handle_out)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    if (write && v->read_only) return FAT_EPERM;
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    char parent[FAT_NAME_MAX * 2], name[FAT_NAME_MAX];
    r = split_parent(rel, parent, sizeof parent, name, sizeof name);
    if (r != FAT_OK) return r;
    if (str_len(name) >= FAT_NAME_MAX) return FAT_ENAMETOOLONG;
    uint32_t pfirst = 0;
    r = resolve_parent_cluster(v, parent, &pfirst);
    if (r != FAT_OK) return r;

    struct fat_entry existing;
    uint32_t slots_idx[21];
    int nslots = 0;
    int existed = (dir_find(v, pfirst, name, &existing, slots_idx, &nslots) == FAT_OK);
    if (existed && existing.is_dir) return FAT_EISDIR;
    if (!existed) {
        if (!write) return FAT_ENOENT;
        r = add_dir_entry(v, pfirst, name, ATTR_ARCHIVE, 0, 0, NULL);
        if (r != FAT_OK) return r;
        r = dir_find(v, pfirst, name, &existing, slots_idx, &nslots);
        if (r != FAT_OK) return r;
    }
    if (nslots <= 0) return FAT_EIO;
    uint32_t lba = 0;
    int slot = 0;
    if (!dir_locate(v, pfirst, slots_idx[nslots - 1], &lba, &slot))
        return FAT_EIO;

    struct fat_stream *st = NULL;
    for (int i = 0; i < FAT_STREAM_MAX; i++) {
        if (!fat_streams[i].used) { st = &fat_streams[i]; break; }
    }
    if (st == NULL) return FAT_ENOSPC;
    memset(st, 0, sizeof *st);
    st->used = 1;
    st->v = v;
    st->vidx = vidx;
    st->writable = write ? 1 : 0;
    st->dirty = write ? 1 : 0;
    st->dir_lba = lba;
    st->dir_slot = slot;
    st->first_cluster = existed ? existing.first_cluster : 0;
    st->size = existed ? existing.size : 0;

    if (write && truncate && existed) {
        if (st->first_cluster >= 2)
            free_chain(v, st->first_cluster);
        st->first_cluster = 0;
        st->last_cluster = 0;
        st->clusters = 0;
        st->size = 0;
        uint8_t e[32];
        r = dir_read_slot(v, lba, slot, e);
        if (r == FAT_OK) {
            entry_set_cluster(v, e, 0);
            wr32(e + 28, 0);
            r = dir_write_slot(v, lba, slot, e);
        }
        if (r != FAT_OK) { st->used = 0; return r; }
    } else if (write && st->first_cluster >= 2) {
        uint32_t c = st->first_cluster;
        uint32_t guard = 0;
        while (c >= 2 && c <= v->total_clusters + 1 &&
               guard++ <= v->total_clusters + 1) {
            st->last_cluster = c;
            st->clusters++;
            uint32_t next = 0;
            if (fat_get(v, c, &next) != FAT_OK) break;
            if (fat_is_end(v, next) || fat_is_bad(v, next) || next < 2) break;
            c = next;
        }
    }
    if (st->first_cluster < 2) {
        st->first_cluster = 0;
        st->last_cluster = 0;
        st->clusters = 0;
    }
    if (write)
        v->stream_bulk++;
    *handle_out = (int)(st - fat_streams);
    if (size_out) *size_out = st->size;
    return FAT_OK;
}

int fat_stream_read(int handle, uint64_t offset, void *buf, uint32_t len,
                    uint32_t *got_out)
{
    if (handle < 0 || handle >= FAT_STREAM_MAX || !fat_streams[handle].used)
        return FAT_EINVAL;
    if (!buf && len > 0) return FAT_EINVAL;
    struct fat_stream *st = &fat_streams[handle];
    uint32_t got = 0;
    if (offset < st->size && len > 0) {
        uint64_t avail = (uint64_t)st->size - offset;
        uint32_t want = (uint64_t)len < avail ? len : (uint32_t)avail;
        static uint8_t cbuf[FAT_CLUSTER_MAX];
        while (got < want) {
            uint32_t idx = (uint32_t)(offset / st->v->cluster_bytes);
            uint32_t in = (uint32_t)(offset % st->v->cluster_bytes);
            uint32_t c = 0;
            int r = stream_cluster_at(st, idx, &c);
            if (r != FAT_OK) return r;
            r = read_cluster(st->v, c, cbuf);
            if (r != FAT_OK) return r;
            uint32_t chunk = st->v->cluster_bytes - in;
            if (chunk > want - got) chunk = want - got;
            memcpy((uint8_t *)buf + got, cbuf + in, chunk);
            got += chunk;
            offset += chunk;
        }
    }
    if (got_out) *got_out = got;
    return FAT_OK;
}

int fat_stream_write(int handle, uint64_t offset, const void *buf,
                     uint32_t len, uint32_t *written_out)
{
    if (handle < 0 || handle >= FAT_STREAM_MAX || !fat_streams[handle].used)
        return FAT_EINVAL;
    struct fat_stream *st = &fat_streams[handle];
    if (!st->writable) return FAT_EPERM;
    if (!buf && len > 0) return FAT_EINVAL;
    if (st->v->read_only) return FAT_EPERM;
    if (written_out) *written_out = 0;
    if (len == 0) return FAT_OK;
    if (offset + len > 0xFFFFFFFFULL) return FAT_ENOSPC;
    static uint8_t cbuf[FAT_CLUSTER_MAX];
    uint32_t done = 0;
    while (done < len) {
        uint32_t idx = (uint32_t)(offset / st->v->cluster_bytes);
        uint32_t in = (uint32_t)(offset % st->v->cluster_bytes);
        uint32_t before = st->clusters;
        int r = stream_grow(st, idx + 1);
        if (r != FAT_OK) return r;
        int is_new = idx >= before;
        uint32_t c = 0;
        if (is_new) {
            c = st->last_cluster;
            st->rd_valid = 0;
        } else {
            r = stream_cluster_at(st, idx, &c);
            if (r != FAT_OK) return r;
        }
        uint32_t chunk = st->v->cluster_bytes - in;
        if (chunk > len - done) chunk = len - done;
        const uint8_t *src = (const uint8_t *)buf + done;
        if (in == 0 && chunk == st->v->cluster_bytes) {
            memcpy(cbuf, src, chunk);
        } else {
            if (is_new)
                memset(cbuf, 0, st->v->cluster_bytes);
            else {
                r = read_cluster(st->v, c, cbuf);
                if (r != FAT_OK) return r;
            }
            memcpy(cbuf + in, src, chunk);
        }
        r = write_cluster(st->v, c, cbuf);
        if (r != FAT_OK) return r;
        done += chunk;
        offset += chunk;
        if (offset > st->size) st->size = (uint32_t)offset;
        st->dirty = 1;
    }
    if (written_out) *written_out = done;
    return FAT_OK;
}

int fat_stream_sync(int handle)
{
    if (handle < 0 || handle >= FAT_STREAM_MAX || !fat_streams[handle].used)
        return FAT_EINVAL;
    return stream_flush_entry(&fat_streams[handle]);
}

int fat_stream_close(int handle)
{
    if (handle < 0 || handle >= FAT_STREAM_MAX || !fat_streams[handle].used)
        return FAT_EINVAL;
    struct fat_stream *st = &fat_streams[handle];
    struct fat_vol *v = st->v;
    int vidx = st->vidx;
    int r = stream_flush_entry(st);
    if (st->writable && v->stream_bulk > 0)
        v->stream_bulk--;
    st->used = 0;
    fat_sync(vidx);
    return r;
}

/* --- directories ------------------------------------------------------- */

int fat_mkdir(int vidx, const char *path)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    char parent[FAT_NAME_MAX * 2], name[FAT_NAME_MAX];
    r = split_parent(rel, parent, sizeof parent, name, sizeof name);
    if (r != FAT_OK) return r;
    if (str_len(name) >= FAT_NAME_MAX) return FAT_ENAMETOOLONG;
    uint32_t pfirst = 0;
    r = resolve_parent_cluster(v, parent, &pfirst);
    if (r != FAT_OK) return r;
    struct fat_entry e;
    if (dir_find(v, pfirst, name, &e, NULL, NULL) == FAT_OK)
        return FAT_EEXIST;

    uint32_t c = 0;
    r = alloc_cluster(v, &c);
    if (r != FAT_OK) return r;
    static uint8_t cbuf[FAT_CLUSTER_MAX];
    memset(cbuf, 0, v->cluster_bytes);
    uint8_t dot[32], dotdot[32];
    uint8_t dotname[11], dotdotname[11];
    for (int i = 0; i < 11; i++) { dotname[i] = ' '; dotdotname[i] = ' '; }
    dotname[0] = '.'; dotdotname[0] = '.'; dotdotname[1] = '.';
    make_sfn_entry(dot, dotname, ATTR_DIR, c, 0, v);
    int is_root = (pfirst == 0 && v->bits != 32) ||
                  (v->bits == 32 && pfirst == v->root_cluster);
    make_sfn_entry(dotdot, dotdotname, ATTR_DIR, is_root ? 0 : pfirst, 0, v);
    memcpy(cbuf, dot, 32);
    memcpy(cbuf + 32, dotdot, 32);
    r = write_cluster(v, c, cbuf);
    if (r != FAT_OK) { free_chain(v, c); return r; }
    r = add_dir_entry(v, pfirst, name, ATTR_DIR, c, 0, NULL);
    if (r != FAT_OK) { free_chain(v, c); return r; }
    fat_update_fsinfo(v);
    return FAT_OK;
}

int fat_mkdir_p(int vidx, const char *path)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    if (rel[0] == '\0') return FAT_EEXIST;
    char cur[FAT_NAME_MAX * 2];
    cur[0] = '\0';
    char *p = rel;
    while (*p) {
        char comp[FAT_NAME_MAX]; int ci = 0;
        while (*p && *p != '/') { if (ci < FAT_NAME_MAX - 1) comp[ci++] = *p; p++; }
        comp[ci] = '\0';
        if (*p == '/') p++;
        int cl = str_len(cur);
        if (cl > 0) cur[cl++] = '/';
        str_copy(cur + cl, (int)sizeof cur - cl, comp);
        struct fat_entry de;
        /* use fat_stat for the full path so parents are resolved in order */
        int sr = fat_stat(vidx, cur, &de);
        if (sr == FAT_OK) {
            if (!de.is_dir) return FAT_ENOTDIR;
        } else if (sr == FAT_ENOENT) {
            int mr = fat_mkdir(vidx, cur);
            if (mr != FAT_OK) return mr;
        } else {
            return sr;
        }
    }
    return FAT_OK;
}

static int dir_is_empty(struct fat_vol *v, uint32_t dir_first)
{
    uint32_t cap = dir_capacity(v, dir_first);
    struct lfn_state l;
    lfn_reset(&l);
    for (uint32_t idx = 0; idx < cap; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) break;
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) return 0;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) { lfn_reset(&l); continue; }
        uint8_t attr = e[11];
        if ((attr & 0x3F) == ATTR_LFN) { lfn_feed(&l, e, idx); continue; }
        char decoded[FAT_NAME_MAX];
        lfn_name(&l, e, decoded, sizeof decoded);
        lfn_reset(&l);
        if (attr & ATTR_VOLID) continue;
        if (strcmp(decoded, ".") == 0 || strcmp(decoded, "..") == 0) continue;
        return 0;
    }
    return 1;
}

static int find_first_child(struct fat_vol *v, uint32_t dir_first,
                            char *name_out, int ncap, int *is_dir)
{
    uint32_t cap = dir_capacity(v, dir_first);
    struct lfn_state l;
    lfn_reset(&l);
    for (uint32_t idx = 0; idx < cap; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, dir_first, idx, &lba, &slot)) break;
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) return FAT_EIO;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) { lfn_reset(&l); continue; }
        uint8_t attr = e[11];
        if ((attr & 0x3F) == ATTR_LFN) { lfn_feed(&l, e, idx); continue; }
        char decoded[FAT_NAME_MAX];
        lfn_name(&l, e, decoded, sizeof decoded);
        lfn_reset(&l);
        if (attr & ATTR_VOLID) continue;
        if (strcmp(decoded, ".") == 0 || strcmp(decoded, "..") == 0) continue;
        str_copy(name_out, ncap, decoded);
        *is_dir = (attr & ATTR_DIR) != 0;
        return 1;
    }
    return 0;
}

int fat_rmdir(int vidx, const char *path)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    struct fat_entry e;
    int r = fat_stat(vidx, path, &e);
    if (r != FAT_OK) return r;
    if (!e.is_dir) return FAT_ENOTDIR;
    return fat_delete(vidx, path);
}

int fat_delete(int vidx, const char *path)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    char parent[FAT_NAME_MAX * 2], name[FAT_NAME_MAX];
    r = split_parent(rel, parent, sizeof parent, name, sizeof name);
    if (r != FAT_OK) return r;
    uint32_t pfirst = 0;
    r = resolve_parent_cluster(v, parent, &pfirst);
    if (r != FAT_OK) return r;
    struct fat_entry e;
    uint32_t slots[21];
    int nslots = 0;
    r = dir_find(v, pfirst, name, &e, slots, &nslots);
    if (r != FAT_OK) return r;
    if (e.is_dir) {
        if (e.first_cluster < 2) return FAT_EINVAL;
        if (!dir_is_empty(v, e.first_cluster)) return FAT_ENOTEMPTY;
    }
    if (e.first_cluster >= 2) {
        r = free_chain(v, e.first_cluster);
        if (r != FAT_OK) return r;
    }
    r = mark_entry_deleted(v, pfirst, slots, nslots);
    if (r != FAT_OK) return r;
    fat_update_fsinfo(v);
    return FAT_OK;
}

int fat_delete_tree(int vidx, const char *path)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !path)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    struct fat_entry e;
    int r = fat_stat(vidx, path, &e);
    if (r != FAT_OK) return r;
    if (!e.is_dir) return fat_delete(vidx, path);
    char rel[FAT_NAME_MAX * 2];
    r = fat_norm_path_internal(v, path, rel, sizeof rel);
    if (r != FAT_OK) return r;
    if (rel[0] == '\0') return FAT_EPERM;
    for (int guard = 0; guard < 4096; guard++) {
        char child[FAT_NAME_MAX];
        int is_dir = 0;
        uint32_t dir_first = e.first_cluster;
        if (dir_first < 2) break;
        int f = find_first_child(v, dir_first, child, sizeof child, &is_dir);
        if (f <= 0) break;
        char sub[FAT_NAME_MAX * 2];
        str_copy(sub, sizeof sub, rel);
        int l = str_len(sub);
        if (l < (int)sizeof sub - 2) { sub[l++] = '/'; str_copy(sub + l, (int)sizeof sub - l, child); }
        r = is_dir ? fat_delete_tree(vidx, sub) : fat_delete(vidx, sub);
        if (r != FAT_OK) return r;
    }
    return fat_delete(vidx, path);
}

int fat_rename(int vidx, const char *from, const char *to)
{
    if (vidx < 0 || vidx >= nvols || !vols[vidx].used || !from || !to)
        return FAT_EINVAL;
    struct fat_vol *v = &vols[vidx];
    char rel_from[FAT_NAME_MAX * 2], rel_to[FAT_NAME_MAX * 2];
    int r = fat_norm_path_internal(v, from, rel_from, sizeof rel_from);
    if (r != FAT_OK) return r;
    r = fat_norm_path_internal(v, to, rel_to, sizeof rel_to);
    if (r != FAT_OK) return r;
    if (rel_from[0] == '\0' || rel_to[0] == '\0') return FAT_EPERM;
    if (ci_eq(rel_from, rel_to)) return FAT_OK;

    char parent_from[FAT_NAME_MAX * 2], name_from[FAT_NAME_MAX];
    r = split_parent(rel_from, parent_from, sizeof parent_from, name_from, sizeof name_from);
    if (r != FAT_OK) return r;
    uint32_t pfrom = 0;
    r = resolve_parent_cluster(v, parent_from, &pfrom);
    if (r != FAT_OK) return r;
    struct fat_entry src;
    uint32_t src_slots[21];
    int nsrc_slots = 0;
    r = dir_find(v, pfrom, name_from, &src, src_slots, &nsrc_slots);
    if (r != FAT_OK) return r;

    char parent_to[FAT_NAME_MAX * 2], name_to[FAT_NAME_MAX];
    r = split_parent(rel_to, parent_to, sizeof parent_to, name_to, sizeof name_to);
    if (r != FAT_OK) return r;
    uint32_t pto = 0;
    r = resolve_parent_cluster(v, parent_to, &pto);
    if (r != FAT_OK) return r;
    struct fat_entry dst;
    if (dir_find(v, pto, name_to, &dst, NULL, NULL) == FAT_OK)
        return FAT_EEXIST;

    uint8_t attr = (uint8_t)(src.attr & (ATTR_DIR | ATTR_ARCHIVE | ATTR_RO |
                                         ATTR_HIDDEN | ATTR_SYSTEM));
    r = add_dir_entry(v, pto, name_to, attr, src.first_cluster, src.size, NULL);
    if (r != FAT_OK) return r;
    r = mark_entry_deleted(v, pfrom, src_slots, nsrc_slots);
    if (r != FAT_OK) return r;
    fat_update_fsinfo(v);
    return FAT_OK;
}

/* --- mount / probe ----------------------------------------------------- */

static void trim_label(char *dst, int cap, const uint8_t *src, int len)
{
    int n = 0;
    for (int i = 0; i < len && n < cap - 1; i++) {
        if (src[i] == '\0') break;
        dst[n++] = (char)src[i];
    }
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\0')) n--;
    dst[n] = '\0';
}

static void find_root_label(struct fat_vol *v)
{
    uint32_t first = (v->bits == 32) ? v->root_cluster : 0;
    uint32_t cap = dir_capacity(v, first);
    for (uint32_t idx = 0; idx < cap; idx++) {
        uint32_t lba; int slot;
        if (!dir_locate(v, first, idx, &lba, &slot)) break;
        uint8_t e[32];
        if (dir_read_slot(v, lba, slot, e) != FAT_OK) break;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) continue;
        if ((e[11] & 0x3F) == ATTR_LFN) continue;
        if (e[11] & ATTR_VOLID) {
            char lab[12];
            trim_label(lab, sizeof lab, e, 11);
            if (lab[0]) str_copy(v->label, sizeof v->label, lab);
            return;
        }
    }
}

int fat_probe(int ata_slot, uint32_t part_lba, uint32_t part_sectors,
              struct fat_vol *out)
{
    if (!ata_dev_present(ata_slot) || !out) return FAT_EINVAL;
    uint8_t sec[512];
    if (vol_read(&(struct fat_vol){ .ata_slot = ata_slot }, part_lba, 1, sec) != FAT_OK)
        return FAT_EIO;
    if (sec[510] != 0x55 || sec[511] != 0xAA) return FAT_EINVAL;
    uint16_t bps = rd16(sec + 0x0B);
    if (bps != 512) return FAT_EINVAL;
    uint8_t spc = sec[0x0D];
    if (spc == 0 || (spc & (spc - 1)) != 0 || spc > 64) return FAT_EINVAL;
    uint16_t reserved = rd16(sec + 0x0E);
    uint8_t nfats = sec[0x10];
    uint16_t root_entries = rd16(sec + 0x11);
    uint16_t tot16 = rd16(sec + 0x13);
    uint16_t fatsz16 = rd16(sec + 0x16);
    uint32_t tot32 = rd32(sec + 0x20);
    uint32_t fatsz32 = rd32(sec + 0x24);
    uint64_t total = tot16 ? tot16 : tot32;
    if (reserved == 0 || nfats == 0 || nfats > 4 || total == 0)
        return FAT_EINVAL;
    uint32_t fatsz = fatsz16 ? fatsz16 : fatsz32;
    if (fatsz == 0) return FAT_EINVAL;
    uint64_t disk_sectors = ata_dev_sectors(ata_slot);
    if ((uint64_t)part_lba + total > disk_sectors) {
        if (part_sectors && total > part_sectors) {
            total = part_sectors;
        } else {
            return FAT_EINVAL;
        }
    }
    if (part_sectors && total > part_sectors) total = part_sectors;
    if (total < 32) return FAT_EINVAL;

    int bits;
    if (fatsz16 == 0 || root_entries == 0) {
        bits = 32;
    } else {
        uint32_t root_secs = (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
        uint64_t data_secs = total - (reserved + (uint64_t)nfats * fatsz + root_secs);
        uint64_t clusters = data_secs / spc;
        bits = clusters < 4085 ? 12 : (clusters < 65525 ? 16 : 32);
    }
    uint32_t root_secs = bits == 32 ? 0 :
        (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
    uint64_t overhead = (uint64_t)reserved + (uint64_t)nfats * fatsz + root_secs;
    if (total <= overhead) return FAT_EINVAL;
    uint64_t data_secs = total - overhead;
    uint64_t clusters = data_secs / spc;
    if (clusters < 1 || clusters > 0x0FFFFFF0ULL) return FAT_EINVAL;
    uint32_t cluster_bytes = 512u * spc;
    if (cluster_bytes > FAT_CLUSTER_MAX) return FAT_EINVAL;

    memset(out, 0, sizeof *out);
    out->ata_slot = ata_slot;
    out->part_lba = part_lba;
    out->part_sectors = part_sectors;
    out->bits = bits;
    out->bytes_per_sector = 512;
    out->sec_per_cluster = spc;
    out->cluster_bytes = cluster_bytes;
    out->reserved_sectors = reserved;
    out->num_fats = nfats;
    out->fat_sectors = fatsz;
    out->fat_lba = part_lba + reserved;
    out->root_lba = out->fat_lba + (uint32_t)nfats * fatsz;
    out->root_sectors = root_secs;
    out->data_lba = out->root_lba + root_secs;
    out->root_cluster = bits == 32 ? (rd32(sec + 0x2C) & 0x0FFFFFFF) : 0;
    out->total_clusters = (uint32_t)clusters;
    out->total_sectors = total;
    out->total_bytes = total * 512;
    out->alloc_hint = 2;
    out->letter = 0;
    out->serial = rd32(sec + (bits == 32 ? 0x43 : 0x27));
    if (bits == 32) {
        uint16_t fsi = rd16(sec + 0x30);
        if (fsi != 0 && fsi != 0xFFFF && fsi < reserved)
            out->fsinfo_lba = part_lba + fsi;
        trim_label(out->label, sizeof out->label, sec + 0x47, 11);
    } else {
        trim_label(out->label, sizeof out->label, sec + 0x2B, 11);
    }
    if (bits == 32 && (out->root_cluster < 2 || out->root_cluster > out->total_clusters + 1))
        return FAT_EINVAL;
    if (bits == 32) str_copy(out->type, sizeof out->type, "FAT32");
    else if (bits == 16) str_copy(out->type, sizeof out->type, "FAT16");
    else str_copy(out->type, sizeof out->type, "FAT12");
    return FAT_OK;
}

/* TestDisk-like mount integrity check: boot geometry (already validated by
 * fat_probe), FAT copy consistency, reserved FAT entries, pointer range and
 * the root directory cluster chain. Repairs harmless metadata copies in place
 * and reports the remaining error count. */
static int fat_check_volume(struct fat_vol *v, int *repaired_out)
{
    int errors = 0, repaired = 0;
    uint8_t sec[512];
    /* 1. All FAT copies must match FAT #1. */
    for (uint32_t s = 0; s < v->fat_sectors; s++) {
        if (vol_read(v, v->fat_lba + s, 1, sec) != FAT_OK) { errors++; break; }
        for (int c = 1; c < v->num_fats; c++) {
            uint8_t other[512];
            uint32_t lba = v->fat_lba + (uint32_t)c * v->fat_sectors + s;
            if (vol_read(v, lba, 1, other) != FAT_OK) { errors++; continue; }
            if (memcmp(sec, other, 512) != 0) {
                if (vol_write(v, lba, 1, sec) == FAT_OK) repaired++;
                else errors++;
            }
        }
    }
    /* 2. Reserved entries FAT[0] (media) and FAT[1] (end marker). */
    if (vol_read(v, v->fat_lba, 1, sec) != FAT_OK) return errors + 1;
    uint32_t e0, e1;
    if (v->bits == 32) {
        e0 = rd32(sec) & 0x0FFFFFFFu;
        e1 = rd32(sec + 4) & 0x0FFFFFFFu;
        int bad0 = (e0 & 0xFFu) == 0;
        int bad1 = !fat_is_end(v, e1);
        if (bad0 || bad1) {
            if (bad0) wr32(sec, (rd32(sec) & 0xF0000000u) | 0x0FFFFFF8u);
            if (bad1) wr32(sec + 4, (rd32(sec + 4) & 0xF0000000u) | 0x0FFFFFFFu);
            if (vol_write(v, v->fat_lba, 1, sec) == FAT_OK) repaired++;
            else errors++;
        }
    } else if (v->bits == 16) {
        e0 = rd16(sec); e1 = rd16(sec + 2);
        if (e0 == 0 || !fat_is_end(v, e1)) {
            wr16(sec, e0 ? (uint16_t)e0 : 0xFFF8u);
            wr16(sec + 2, e1 ? (uint16_t)e1 : 0xFFFFu);
            if (vol_write(v, v->fat_lba, 1, sec) == FAT_OK) repaired++;
            else errors++;
        }
    } else {
        e0 = rd16(sec) & 0xFFFu;
        e1 = (uint16_t)((sec[2] | ((uint16_t)sec[3] << 8)) >> 4);
        if (e0 == 0 || !fat_is_end(v, e1)) {
            uint16_t pair0 = (e0 == 0) ? (uint16_t)(rd16(sec) | 0xFF8u) : rd16(sec);
            wr16(sec, pair0);
            uint16_t pair1 = (uint16_t)(((rd16(sec + 2) & 0x000Fu) | (fat_is_end(v, e1) ? e1 : 0xFFFu) << 4));
            wr16(sec + 2, pair1);
            if (vol_write(v, v->fat_lba, 1, sec) == FAT_OK) repaired++;
            else errors++;
        }
    }
    /* 3. Every used cluster must point inside the volume or end/bad. */
    for (uint32_t c = 2; c <= v->total_clusters + 1; c++) {
        uint32_t val = 0;
        if (fat_get(v, c, &val) != FAT_OK) { errors++; break; }
        if (val == 0 || fat_is_end(v, val) || fat_is_bad(v, val)) continue;
        if (val < 2 || val > v->total_clusters + 1) errors++;
    }
    /* 4. Root directory chain (FAT32): no loop, every link in range. */
    if (v->bits == 32) {
        uint32_t c = v->root_cluster, steps = 0;
        while (c >= 2 && c <= v->total_clusters + 1) {
            if (++steps > v->total_clusters) { errors++; break; }
            uint32_t next = 0;
            if (fat_get(v, c, &next) != FAT_OK) { errors++; break; }
            if (fat_is_end(v, next) || fat_is_bad(v, next) || next == 0) break;
            if (next < 2 || next > v->total_clusters + 1) { errors++; break; }
            c = next;
        }
    }
    if (repaired_out) *repaired_out = repaired;
    return errors;
}

int fat_mount(int ata_slot, uint32_t part_lba, uint32_t part_sectors)
{
    if (nvols >= FAT_MAX_VOLUMES) return FAT_ENOSPC;
    struct fat_vol probe;
    int r = fat_probe(ata_slot, part_lba, part_sectors, &probe);
    if (r != FAT_OK) return r;
    int repaired = 0;
    int errors = fat_check_volume(&probe, &repaired);
    int idx = nvols;
    vols[idx] = probe;
    vols[idx].used = 1;
    vols[idx].check_errors = errors;
    vols[idx].check_repaired = repaired;
    vols[idx].fat_cache_valid = 0;

    /* Count free clusters from the FAT itself: exact, and never trusts a
     * stale FSInfo value. */
    uint32_t used = 0;
    for (uint32_t c = 2; c <= vols[idx].total_clusters + 1; c++) {
        uint32_t val = 0;
        if (fat_get(&vols[idx], c, &val) != FAT_OK) { memset(&vols[idx], 0, sizeof vols[idx]); return FAT_EIO; }
        if (val != 0) used++;
    }
    vols[idx].used_clusters = used;

    /* Prefer the volume label entry in the root directory when present. */
    char boot_label[12];
    str_copy(boot_label, sizeof boot_label, vols[idx].label);
    vols[idx].label[0] = '\0';
    find_root_label(&vols[idx]);
    if (vols[idx].label[0] == '\0' && boot_label[0] &&
        !ci_eq(boot_label, "NO NAME"))
        str_copy(vols[idx].label, sizeof vols[idx].label, boot_label);
    if (vols[idx].label[0] == '\0')
        str_copy(vols[idx].label, sizeof vols[idx].label, "NO NAME");
    nvols++;
    serial_write("fat: mounted ");
    serial_write(vols[idx].type);
    serial_write(" label=");
    serial_write(vols[idx].label);
    serial_write(" clusters=");
    char nb[16]; int ni = 0;
    uint32_t tv = vols[idx].total_clusters;
    if (tv == 0) nb[ni++] = '0';
    else { char t[16]; int ti = 0; while (tv > 0) { t[ti++] = (char)('0' + tv % 10); tv /= 10; } while (ti > 0) nb[ni++] = t[--ti]; }
    nb[ni] = '\0';
    serial_write(nb);
    serial_write("\n");
    serial_write("fsck: ");
    serial_write(vols[idx].type);
    serial_write(" label=");
    serial_write(vols[idx].label);
    serial_write(" errors=");
    serial_write_dec((uint64_t)errors);
    serial_write(" repaired=");
    serial_write_dec((uint64_t)repaired);
    serial_write(" (boot, FAT copies, reserved entries, chains, root)\n");
    if (repaired > 0)
        ata_dev_flush(vols[idx].ata_slot);
    return idx;
}

void fat_init(void)
{
    memset(vols, 0, sizeof vols);
    nvols = 0;
}

void fat_unmount_all(void)
{
    memset(vols, 0, sizeof vols);
    nvols = 0;
}

int fat_volume_count(void) { return nvols; }

struct fat_vol *fat_volume_at(int idx)
{
    if (idx < 0 || idx >= nvols || !vols[idx].used) return NULL;
    return &vols[idx];
}

int fat_find_letter(char letter)
{
    if (letter >= 'a' && letter <= 'z') letter = (char)(letter - 32);
    for (int i = 0; i < nvols; i++)
        if (vols[i].used && vols[i].letter == letter)
            return i;
    return -1;
}

int fat_by_letter(char letter) { return fat_find_letter(letter); }

void fat_set_letter(int idx, char letter)
{
    if (idx >= 0 && idx < nvols && vols[idx].used)
        vols[idx].letter = letter;
}

void fat_sync(int idx)
{
    if (idx < 0 || idx >= nvols || !vols[idx].used) return;
    struct fat_vol *v = &vols[idx];
    fat_update_fsinfo(v);
    ata_dev_flush(v->ata_slot);
}

void fat_sync_all(void)
{
    for (int i = 0; i < nvols; i++)
        if (vols[i].used) fat_sync(i);
}

void fat_set_readonly(int idx, int ro)
{
    if (idx >= 0 && idx < nvols && vols[idx].used)
        vols[idx].read_only = ro ? 1 : 0;
}

int fat_alloc_blocks(int vidx, uint32_t first_cluster)
{
    struct fat_vol *v = fat_volume_at(vidx);
    if (v == NULL || first_cluster < 2)
        return 0;
    uint32_t c = first_cluster;
    uint32_t count = 0;
    uint32_t limit = v->total_clusters + 1;
    while (c >= 2 && c <= limit && count <= v->total_clusters) {
        count++;
        uint32_t val = 0;
        if (fat_get(v, c, &val) != FAT_OK)
            break;
        if (val == 0 || fat_is_end(v, val) || fat_is_bad(v, val))
            break;
        if (val < 2 || val > limit)
            break;
        if (val == c)
            break;
        c = val;
    }
    uint64_t blocks = ((uint64_t)count * v->cluster_bytes) / 512ULL;
    return blocks > 2147483647ULL ? 2147483647 : (int)blocks;
}

int fat_entry_alloc_blocks(int vidx, const struct fat_entry *e)
{
    if (e == NULL)
        return 0;
    return fat_alloc_blocks(vidx, e->first_cluster);
}
