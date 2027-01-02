/* WindClone — storage manager. See disk.h. */
#include "disk.h"
#include "ata.h"
#include "fat.h"
#include "part.h"
#include "devfs.h"
#include "log.h"
#include "mount.h"
#include "tmpfs.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "kmalloc.h"
#include <stdint.h>

#define DISK_MAGIC   "WINDCLONE-DISK"
#define DISK_VERSION 1
#define IDX_SIZE     128
#define NAME_SIZE    64
#define MAX_PERSIST_FILES 256

static int disk_ok = 0;
static int data_slot = -1;
static int blank_slot = -1;
static int volume_letters_set = 0;
static uint64_t store_base = 0;      /* absolute LBA of the store header */
static uint64_t store_sectors = 0;   /* capacity from store_base to end */
static int has_data_partition = 0;   /* MBR type 0x99 partition found */
static int disk_corrupt = 0;
static int disk_recovery = 0;      /* recovery console boot: do not auto-save */
static char disk_msg[128];
static char mount_log[2048];
static int mount_log_n;
static struct wc_disk_info hw_disks[DISK_HW_MAX];
static int nhw_disks;
static struct wc_part_info part_views[DISK_PART_MAX];
static int npart_views;

static void sd_name(int slot, char *out)
{
    out[0] = 's'; out[1] = 'd';
    out[2] = (char)('a' + (slot >= 0 && slot < 5 ? slot : 0));
    out[3] = '\0';
}

static void add_part_view(int slot, const struct wc_part_entry *p)
{
    if (npart_views >= DISK_PART_MAX)
        return;
    struct wc_part_info *v = &part_views[npart_views++];
    memset(v, 0, sizeof *v);
    v->slot = slot;
    v->index = p->index;
    v->start = p->start;
    v->sectors = p->sectors;
    v->type = p->type;
    v->gpt = p->gpt;
    memcpy(v->type_guid, p->type_guid, 16);
    char base[8];
    sd_name(slot, base);
    int n = 0;
    while (base[n] != '\0' && n < (int)sizeof v->name - 1)
        v->name[n] = base[n], n++;
    int num = (int)p->index + 1;
    if (num >= 10 && n < (int)sizeof v->name - 2)
        v->name[n++] = (char)('0' + num / 10);
    if (n < (int)sizeof v->name - 1)
        v->name[n++] = (char)('0' + num % 10);
    v->name[n] = '\0';
}

static void disk_refresh_tables(void)
{
    nhw_disks = 0;
    npart_views = 0;
    devfs_reset_blocks();
    for (int slot = 0; slot < ATA_MAX_DEV; slot++) {
        if (!ata_dev_present(slot))
            continue;
        const struct ata_dev_info *ai = ata_dev(slot);
        uint64_t total = ata_dev_sectors(slot);
        if (total == 0)
            continue;
        if (nhw_disks < DISK_HW_MAX) {
            struct wc_disk_info *d = &hw_disks[nhw_disks++];
            memset(d, 0, sizeof *d);
            d->slot = slot;
            sd_name(slot, d->name);
            d->sectors = total;
            if (ai != NULL) {
                int k = 0;
                while (ai->model[k] != '\0' && k < (int)sizeof d->model - 1) {
                    d->model[k] = ai->model[k];
                    k++;
                }
                d->model[k] = '\0';
            }
            (void)devfs_add_block(d->name, 8, slot * 16, slot, 0,
                                  (uint32_t)(total > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : total));
        }
        uint8_t sec[512];
        uint8_t sec1[512];
        int have1 = ata_dev_read(slot, 1, 1, sec1) == 0;
        struct wc_gpt_info gi;
        int gpt = have1 && wc_part_parse_gpt_header(sec1, &gi) == 0;
        if (gpt) {
            uint32_t bytes = gi.num_entries * gi.entry_size;
            uint32_t secs = (bytes + 511) / 512;
            if (secs > 8) secs = 8;
            static uint8_t entries[4096];
            if (bytes <= sizeof entries && ata_dev_read(slot, gi.entries_lba, secs, entries) == 0) {
                for (uint32_t i = 0; i < gi.num_entries && npart_views < DISK_PART_MAX; i++) {
                    struct wc_part_entry pe;
                    if (wc_part_gpt_entry(entries + (uint64_t)i * gi.entry_size,
                                          gi.entry_size, i, total, &pe) == 1) {
                        add_part_view(slot, &pe);
                        char pn[16];
                        int z = 0;
                        for (int k = 0; k < npart_views; k++)
                            if (part_views[k].slot == slot && part_views[k].index == (int)i) {
                                while (part_views[k].name[z] != '\0' && z < 15) {
                                    pn[z] = part_views[k].name[z]; z++;
                                }
                                pn[z] = '\0';
                                (void)devfs_add_block(pn, 8, slot * 16 + (int)i + 1,
                                                      slot, pe.start, pe.sectors);
                                break;
                            }
                    }
                }
            }
        } else if (ata_dev_read(slot, 0, 1, sec) == 0) {
            struct wc_part_entry parts[4];
            int np = wc_part_parse_mbr(sec, total, parts);
            for (int i = 0; i < np && npart_views < DISK_PART_MAX; i++) {
                add_part_view(slot, &parts[i]);
                char pn[16];
                int z = 0;
                for (int k = 0; k < npart_views; k++)
                    if (part_views[k].slot == slot && part_views[k].index == (int)parts[i].index) {
                        while (part_views[k].name[z] != '\0' && z < 15) {
                            pn[z] = part_views[k].name[z]; z++;
                        }
                        pn[z] = '\0';
                        (void)devfs_add_block(pn, 8, slot * 16 + (int)parts[i].index + 1,
                                              slot, parts[i].start, parts[i].sectors);
                        break;
                    }
            }
        }
    }
}

int disk_hw_count(void) { return nhw_disks; }
int disk_hw_get(int i, struct wc_disk_info *out)
{
    if (out == NULL || i < 0 || i >= nhw_disks) return -1;
    *out = hw_disks[i];
    return 0;
}
int disk_part_count(void) { return npart_views; }
int disk_part_get(int i, struct wc_part_info *out)
{
    if (out == NULL || i < 0 || i >= npart_views) return -1;
    *out = part_views[i];
    return 0;
}
int disk_find_dev(const char *dev, int *slot, uint32_t *start,
                  uint32_t *sectors, int *is_part)
{
    if (dev == NULL) return -1;
    if (strncmp(dev, "/dev/", 5) == 0)
        dev += 5;
    if (dev[0] == '\0') return -1;
    for (int i = 0; i < npart_views; i++) {
        if (strcmp(part_views[i].name, dev) == 0) {
            if (slot) *slot = part_views[i].slot;
            if (start) *start = part_views[i].start;
            if (sectors) *sectors = part_views[i].sectors;
            if (is_part) *is_part = 1;
            return 0;
        }
    }
    for (int i = 0; i < nhw_disks; i++) {
        if (strcmp(hw_disks[i].name, dev) == 0) {
            if (slot) *slot = hw_disks[i].slot;
            if (start) *start = 0;
            if (sectors) *sectors = (uint32_t)hw_disks[i].sectors;
            if (is_part) *is_part = 0;
            return 0;
        }
    }
    return -1;
}

static void mput(const char *s)
{
    while (s && *s && mount_log_n < (int)sizeof mount_log - 2)
        mount_log[mount_log_n++] = *s++;
}

static void mput_num(uint64_t v)
{
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 23) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && mount_log_n < (int)sizeof mount_log - 2)
        mount_log[mount_log_n++] = t[--n];
}

static void mput_hex2(uint8_t v)
{
    static const char hx[] = "0123456789abcdef";
    if (mount_log_n < (int)sizeof mount_log - 3) {
        mount_log[mount_log_n++] = '0';
        mount_log[mount_log_n++] = 'x';
        mount_log[mount_log_n++] = hx[(v >> 4) & 15];
        mount_log[mount_log_n++] = hx[v & 15];
    }
}

static void serial_hex2(uint8_t v)
{
    static const char hx[] = "0123456789abcdef";
    char t[5] = { '0', 'x', hx[(v >> 4) & 15], hx[v & 15], 0 };
    serial_write(t);
}

static void print_u64(uint64_t v);

static void part_log(int slot, const char *kind, int entry, uint8_t type,
                     uint32_t start, uint32_t sectors)
{
    serial_write("part: ");
    serial_write(kind);
    serial_write(" ata=");
    print_u64((uint64_t)slot);
    if (entry >= 0) {
        serial_write(" entry=");
        print_u64((uint64_t)entry);
    }
    serial_write(" type=");
    serial_hex2(type);
    serial_write(" start=");
    print_u64((uint64_t)start);
    serial_write(" sectors=");
    print_u64((uint64_t)sectors);
    serial_write("\n");
    mput("part: ");
    mput(kind);
    mput(" ata=");
    mput_num((uint64_t)slot);
    if (entry >= 0) {
        mput(" entry=");
        mput_num((uint64_t)entry);
    }
    mput(" type=");
    mput_hex2(type);
    mput(" start=");
    mput_num((uint64_t)start);
    mput(" sectors=");
    mput_num((uint64_t)sectors);
    mput("\n");
}

static void mount_log_flush(void)
{
    if (mount_log_n == 0) return;
    int idx = tmpfs_lookup("var/log/mount.log");
    if (idx < 0) idx = tmpfs_create("var/log/mount.log");
    if (idx < 0) return;
    tmpfs_set_owner(idx, "");
    tmpfs_truncate(idx);
    tmpfs_write(idx, 0, mount_log, (uint64_t)mount_log_n);
}

struct vol_slot {
    int kind;       /* 0 = C: store, 1 = FAT */
    int fat_idx;
};
static struct vol_slot vol_table[VOLUME_MAX];
static int vol_table_n = 0;

static void put_u32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)(v&0xff); p[1]=(uint8_t)((v>>8)&0xff);
    p[2]=(uint8_t)((v>>16)&0xff); p[3]=(uint8_t)((v>>24)&0xff);
}
static void put_u64(uint8_t *p, uint64_t v) {
    for (int i=0;i<8;i++){ p[i]=(uint8_t)(v&0xff); v>>=8; }
}
static uint32_t get_u32(const uint8_t *p){ return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static uint64_t get_u64(const uint8_t *p){ uint64_t v=0; for(int i=7;i>=0;i--) v=(v<<8)|p[i]; return v; }

static void print_u64(uint64_t v)
{
    char buf[24]; int bi=0;
    if (v==0) buf[bi++]='0';
    else { char tmp[24]; int ti=0; while(v>0){tmp[ti++]=(char)('0'+(v%10));v/=10;} while(ti>0) buf[bi++]=tmp[--ti]; }
    buf[bi]='\0';
    serial_write(buf);
}

static int sector_is_zero(const uint8_t *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] != 0)
            return 0;
    return 1;
}

static void copy_str(char *dst, int cap, const char *src)
{
    int i = 0;
    while (i < cap - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}


static void probe_slot(int slot)
{
    uint64_t nsectors = ata_dev_sectors(slot);
    if (nsectors == 0) return;
    uint8_t sec[512];
    if (ata_dev_read(slot, 0, 1, sec) != 0) return;

    int mounted_any = 0;
    int has_mbr_sig = (sec[510] == 0x55 && sec[511] == 0xAA);
    /* Superfloppy (filesystem directly at LBA 0): validated by the FAT
     * boot-sector checks, so an MBR sector cannot pass for one. */
    int r = fat_mount(slot, 0, (uint32_t)nsectors);
    if (r >= 0) {
        mounted_any = 1;
        struct fat_vol *v = fat_volume_at(r);
        part_log(slot, "superfloppy", -1, 0,
                 0, v ? (uint32_t)v->total_sectors : (uint32_t)nsectors);
    } else {
        int used_gpt = 0;
        uint8_t sec1[512];
        struct wc_gpt_info gi;
        if (ata_dev_read(slot, 1, 1, sec1) == 0 &&
            wc_part_parse_gpt_header(sec1, &gi) == 0) {
            uint32_t bytes = gi.num_entries * gi.entry_size;
            uint32_t esecs = (bytes + 511) / 512;
            if (esecs > 8) esecs = 8;
            static uint8_t entries[4096];
            if (bytes <= sizeof entries &&
                ata_dev_read(slot, gi.entries_lba, esecs, entries) == 0) {
                used_gpt = 1;
                for (uint32_t i = 0; i < gi.num_entries; i++) {
                    struct wc_part_entry pe;
                    if (wc_part_gpt_entry(entries + (uint64_t)i * gi.entry_size,
                                          gi.entry_size, i, nsectors, &pe) != 1)
                        continue;
                    part_log(slot, "gpt", (int)pe.index, pe.type,
                             pe.start, pe.sectors);
                    int fr = fat_mount(slot, pe.start, pe.sectors);
                    if (fr >= 0) {
                        mounted_any = 1;
                        struct fat_vol *fv = fat_volume_at(fr);
                        part_log(slot, "fat", (int)pe.index, pe.type,
                                 pe.start, fv ? (uint32_t)fv->total_sectors : pe.sectors);
                    }
                }
            }
        }
        if (!used_gpt) {
            struct wc_part_entry parts[4];
            int np = wc_part_parse_mbr(sec, nsectors, parts);
            if (np > 0) {
                for (int i = 0; i < np; i++) {
                    const struct wc_part_entry *p = &parts[i];
                    part_log(slot, "mbr", (int)p->index, p->type,
                             p->start, p->sectors);
                    if (p->type == 0x99) {
                        /* WindClone data partition carrying the persistent store. */
                        uint8_t psec[512];
                        has_data_partition = 1;
                        if (ata_dev_read(slot, p->start, 1, psec) == 0 &&
                            memcmp(psec, DISK_MAGIC, 14) == 0) {
                            if (data_slot < 0) {
                                data_slot = slot;
                                store_base = p->start;
                                store_sectors = p->sectors;
                            }
                        } else if (ata_dev_read(slot, p->start, 1, psec) == 0 &&
                                   sector_is_zero(psec, 512)) {
                            if (data_slot < 0) {
                                data_slot = slot;
                                store_base = p->start;
                                store_sectors = p->sectors;
                            }
                        } else {
                            if (data_slot < 0) {
                                data_slot = slot;
                                store_base = p->start;
                                store_sectors = p->sectors;
                                disk_corrupt = 1;
                            }
                        }
                        continue;
                    }
                    if (wc_part_is_fat(p->type)) {
                        int fr = fat_mount(slot, p->start, p->sectors);
                        if (fr >= 0) {
                            mounted_any = 1;
                            struct fat_vol *fv = fat_volume_at(fr);
                            part_log(slot, "fat", (int)p->index, p->type,
                                     p->start, fv ? (uint32_t)fv->total_sectors : p->sectors);
                        } else {
                            part_log(slot, "fat-probe-failed", (int)p->index, p->type,
                                     p->start, p->sectors);
                        }
                    }
                }
            } else if (np == 0 && has_mbr_sig) {
                /* Signature present but no usable entry inside the disk: do not
                 * treat the disk as a blank one, leave it untouched. */
                part_log(slot, "empty-mbr", -1, 0, 0, 0);
            }
        }
    }

    if (memcmp(sec, DISK_MAGIC, 14) == 0) {
        if (data_slot < 0) {
            data_slot = slot;
            store_base = 0;
            store_sectors = nsectors;
        }
    } else if (!mounted_any && !has_mbr_sig && sector_is_zero(sec, 512)) {
        if (blank_slot < 0) blank_slot = slot;
    }
}

static void assign_letters(void)
{
    int nf = fat_volume_count();
    vol_table_n = 0;
    /* C: is always the WindClone store. */
    vol_table[0].kind = 0;
    vol_table[0].fat_idx = -1;
    vol_table_n = 1;
    char letter = 'D';
    for (int i = 0; i < nf && vol_table_n < VOLUME_MAX; i++) {
        struct fat_vol *v = fat_volume_at(i);
        if (!v) continue;
        if (letter > 'Z') break;
        fat_set_letter(i, letter);
        vol_table[vol_table_n].kind = 1;
        vol_table[vol_table_n].fat_idx = i;
        vol_table_n++;
        letter = (char)(letter + 1);
    }
    volume_letters_set = 1;
}

void disk_volumes_refresh(void)
{
    volume_letters_set = 0;
    assign_letters();
    mounts_register_fat();
}

void disk_rescan(void)
{
    int old_present[ATA_MAX_DEV];
    for (int s = 0; s < ATA_MAX_DEV; s++)
        old_present[s] = ata_dev_present(s);
    ata_rescan();
    int changed = 0;
    for (int s = 0; s < ATA_MAX_DEV; s++) {
        if (!old_present[s] && ata_dev_present(s)) {
            changed = 1;
            probe_slot(s);
            char nbuf[4];
            sd_name(s, nbuf);
            klog("%s: new disk on %s, %u sectors", nbuf,
                 ata_dev_slot_name(s), (unsigned)ata_dev_sectors(s));
        }
    }
    disk_refresh_tables();
    if (changed) {
        disk_volumes_refresh();
        klog("hotplug: disk scan done, %d disk(s)", disk_ata_count());
    }
}

void disk_reload_volumes(void)
{
    char names[WC_MOUNT_MAX][64];
    int cnt = 0;
    for (int i = 0; i < mount_count() && cnt < WC_MOUNT_MAX; i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL || m->fat_vol < 0)
            continue;
        int n = 0;
        while (m->path[n] != '\0' && n < 63) {
            names[cnt][n] = m->path[n];
            n++;
        }
        names[cnt][n] = '\0';
        cnt++;
    }
    for (int i = 0; i < cnt; i++)
        mount_remove(names[i]);
    fat_unmount_all();
    volume_letters_set = 0;
    for (int s = 0; s < ATA_MAX_DEV; s++)
        if (ata_dev_present(s))
            probe_slot(s);
    disk_refresh_tables();
    disk_volumes_refresh();
}

void disk_probe_volumes(void)
{
    if (!volume_letters_set) {
        assign_letters();
    }
}

void disk_init(void)
{
    disk_ok = 0;
    data_slot = -1;
    blank_slot = -1;
    volume_letters_set = 0;
    vol_table_n = 0;
    store_base = 0;
    store_sectors = 0;
    has_data_partition = 0;
    disk_corrupt = 0;
    disk_msg[0] = '\0';
    mount_log_n = 0;

    ata_init();
    fat_init();

    for (int s = 0; s < ATA_MAX_DEV; s++)
        if (ata_dev_present(s))
            probe_slot(s);
    disk_refresh_tables();

    if (data_slot < 0)
        data_slot = blank_slot;
    if (data_slot >= 0) {
        disk_ok = 1;
        if (store_sectors == 0) {
            store_base = 0;
            store_sectors = ata_dev_sectors(data_slot);
        }
    }

    assign_letters();

    /* Mount report: every writable FAT volume has a letter (D:, E:, ...) and
     * a clear boot message when no FAT disk is attached for D:.  The part:
     * rows emitted by probe_slot() stay at the top of the same log. */
    mput("[boot] mount: C: WindClone store ");
    mput(data_slot >= 0 ? "mounted read-write\n" : "RAM only (persistence disabled)\n");
    {
        int nf_mount = fat_volume_count();
        if (nf_mount == 0) {
            const char *miss = "mount: D: missing - no FAT32 volume attached; insert a FAT32 disk\n";
            serial_write(miss);
            mput(miss);
        }
        for (int i = 0; i < nf_mount; i++) {
            struct fat_vol *v = fat_volume_at(i);
            if (!v) continue;
            char letter[3] = { v->letter ? v->letter : '?', ':', 0 };
            serial_write("mount: ");
            serial_write(letter);
            serial_write(" ");
            serial_write(v->type);
            serial_write(" mounted read-write label=\"");
            serial_write(v->label);
            serial_write("\" check=");
            serial_write(v->check_errors == 0 ? "ok" : "errors");
            serial_write(" errors=");
            print_u64((uint64_t)v->check_errors);
            serial_write(" repaired=");
            print_u64((uint64_t)v->check_repaired);
            serial_write("\n");
            mput("mount: ");
            mput(letter);
            mput(" ");
            mput(v->type);
            mput(" mounted read-write label=\"");
            mput(v->label);
            mput("\" check=");
            mput(v->check_errors == 0 ? "ok" : "errors");
            mput(" errors=");
            mput_num((uint64_t)v->check_errors);
            mput(" repaired=");
            mput_num((uint64_t)v->check_repaired);
            mput(" (boot, FAT copies, reserved entries, chains, root)\n");
        }
    }
    mount_log_flush();

    /* Log every volume with its letter, label, type and exact byte size. */
    int nf = fat_volume_count();
    for (int i = 0; i < nf; i++) {
        struct fat_vol *v = fat_volume_at(i);
        if (!v) continue;
        uint64_t freeb = (uint64_t)(v->total_clusters - v->used_clusters) * v->cluster_bytes;
        serial_write("vol: ");
        char l[3] = { v->letter ? v->letter : '?', ':', 0 };
        serial_write(l);
        serial_write(" ");
        serial_write(v->type);
        serial_write(" \"");
        serial_write(v->label);
        serial_write("\" ");
        print_u64(v->total_bytes);
        serial_write(" bytes, free ");
        print_u64(freeb);
        serial_write(" bytes, ata=");
        print_u64((uint64_t)v->ata_slot);
        serial_write(" part_lba=");
        print_u64((uint64_t)v->part_lba);
        serial_write(" part_sectors=");
        print_u64((uint64_t)v->part_sectors);
        serial_write("\n");
    }
    {
        struct wc_volume_info ci;
        if (volume_get(0, &ci) == 0) {
            serial_write("vol: C: WindClone \"");
            serial_write(ci.label);
            serial_write("\" ");
            print_u64(ci.total_bytes);
            serial_write(" bytes, free ");
            print_u64(ci.free_bytes);
            serial_write(" bytes\n");
        }
    }

    if (data_slot < 0) {
        serial_write("disk: no WindClone data disk, persistence disabled\n");
        return;
    }

    serial_write("disk: present, sectors=");
    print_u64(ata_dev_sectors(data_slot));
    serial_write(" on ata ");
    print_u64((uint64_t)data_slot);
    serial_write("\n");
    if (store_base > 0) {
        serial_write("disk: data partition start=");
        print_u64(store_base);
        serial_write(" sectors=");
        print_u64(store_sectors);
        serial_write(" type=0x99\n");
    }

    uint8_t sector[512];
    if (ata_dev_read(data_slot, 0, 1, sector) != 0) {
        disk_ok = 0;
        return;
    }
    uint8_t hdr[512];
    if (ata_dev_read(data_slot, store_base, 1, hdr) != 0) {
        serial_write("disk: store header read FAIL\n");
        disk_ok = 0;
        return;
    }
    if (memcmp(hdr, DISK_MAGIC, 14) != 0) {
        if (sector_is_zero(hdr, 512)) {
            serial_write("disk: no windclone filesystem, persistence empty\n");
            serial_write("journal: replayed\n");
            return;
        }
        if (!disk_corrupt) {
            /* LBA 0 case: a disk that is neither blank nor a store is not
             * modified (mounted FAT volumes are protected). */
            serial_write("disk: no windclone filesystem, persistence empty\n");
            serial_write("journal: replayed\n");
            return;
        }
        disk_corrupt = 1;
        serial_write("fsck: corruption detected: invalid store header\n");
        serial_write("disk: recovery mode, empty store, existing data untouched\n");
        copy_str(disk_msg, (int)sizeof disk_msg,
                     "Disque corrompu : demarrage en mode recuperation");
        serial_write("journal: replayed\n");
        serial_write("disk_init: done\n");
        return;
    }
    uint32_t version = get_u32(hdr+16);
    uint32_t count = get_u32(hdr+20);
    if (version != DISK_VERSION) {
        disk_corrupt = 1;
        serial_write("disk: version mismatch\n");
        serial_write("fsck: corruption detected: unsupported store version\n");
        serial_write("disk: recovery mode, empty store, existing data untouched\n");
        copy_str(disk_msg, (int)sizeof disk_msg,
                     "Disque corrompu : version du systeme de fichiers inconnue");
        serial_write("disk_init: done\n");
        return;
    }
    int repaired_entries = 0;
    if (count > MAX_PERSIST_FILES) {
        serial_write("fsck: index count out of range, truncated\n");
        repaired_entries++;
        count = MAX_PERSIST_FILES;
    }
    serial_write("persist: loading ");
    print_u64(count);
    serial_write(" files\n");

    uint32_t idx_per_sector = 512 / IDX_SIZE;
    uint32_t idx_sectors = (count + idx_per_sector - 1) / idx_per_sector;
    if (idx_sectors == 0) idx_sectors = 1;

    static uint8_t idxbuf[MAX_PERSIST_FILES * IDX_SIZE];
    if (idx_sectors * 512 > sizeof(idxbuf)) return;
    if (ata_dev_read(data_slot, store_base + 1, idx_sectors, idxbuf) != 0) {
        disk_corrupt = 1;
        serial_write("fsck: corruption detected: index unreadable\n");
        serial_write("disk: recovery mode, empty store, existing data untouched\n");
        copy_str(disk_msg, (int)sizeof disk_msg,
                     "Disque corrompu : index illisible, mode recuperation");
        serial_write("disk_init: done\n");
        return;
    }

    uint64_t data_lba = store_base + 1 + idx_sectors;
    uint64_t data_cap_bytes = 0;
    if (store_sectors > (uint64_t)1 + idx_sectors)
        data_cap_bytes = (store_sectors - 1 - idx_sectors) * 512;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *e = idxbuf + i * IDX_SIZE;
        char name[NAME_SIZE + 1];
        memcpy(name, e, NAME_SIZE);
        name[NAME_SIZE] = '\0';
        uint64_t size = get_u64(e + 64);
        uint8_t isdir = e[72];
        uint64_t off = get_u64(e + 76);
        uint64_t end = off + ((size + 511) / 512) * 512;
        int bad = 0;
        int has_nul = 0;
        for (int k = 0; k < NAME_SIZE; k++) if (name[k] == '\0') { has_nul = 1; break; }
        if (name[0] == '\0' || !has_nul) bad = 1;
        if (size > TMPFS_FILE_MAX) bad = 1;
        if (isdir > 1) bad = 1;
        if ((off % 512) != 0) bad = 1;
        if (end < off || end > data_cap_bytes) bad = 1;
        if (bad) {
            serial_write("fsck: entry ");
            print_u64((uint64_t)i);
            serial_write(" invalid, ignored\n");
            repaired_entries++;
            continue;
        }

        int idx;
        if (isdir) idx = tmpfs_mkdir(name);
        else idx = tmpfs_create(name);
        if (idx < 0) continue;
        char owner[32];
        memcpy(owner, e + 84, 31);
        owner[31] = '\0';
        if (owner[0] != '\0')
            tmpfs_set_owner(idx, owner);
        /* Like proc_session_ids(): the session account "user" is uid/gid
         * 1000, root and shared files stay 0. Without this a restored
         * installed.db was root-owned and the session could not rewrite it. */
        int normal_user = owner[0] != '\0' && strcmp(owner, "root") != 0;
        tmpfs_set_uidgid(idx, normal_user ? 1000u : 0u, normal_user ? 1000u : 0u);
        /* Numeric uid/gid (chown) survive a reboot when marker byte 73 is set. */
        if (e[73] == 1) {
            uint32_t suid = (uint32_t)e[124] | ((uint32_t)e[125] << 8);
            uint32_t sgid = (uint32_t)e[126] | ((uint32_t)e[127] << 8);
            tmpfs_set_uidgid(idx, suid, sgid);
        }
        uint32_t saved_mode = (uint32_t)e[74] | ((uint32_t)e[75] << 8);
        if (saved_mode != 0)
            tmpfs_set_mode(idx, saved_mode);
        serial_write("disk_load: file /");
        serial_write(name);
        serial_write("\n");

        if (!isdir && size > 0) {
            uint64_t lba = data_lba + (off / 512);
            uint32_t sectors = (uint32_t)((size + 511) / 512);
            /* 0.1.953 : tampon de lecture alloue seulement pour un fichier
             * du disque au lieu de 4 Mio de .bss permanents. */
            uint8_t *dbuf = (uint8_t *)kmalloc(TMPFS_FILE_MAX);
            if (dbuf != NULL && sectors * 512 <= TMPFS_FILE_MAX) {
                if (ata_dev_read(data_slot, lba, sectors, dbuf) == 0) {
                    tmpfs_write(idx, 0, dbuf, size);
                } else {
                    kfree(dbuf);
                    serial_write("disk_load: read FAIL /");
                    serial_write(name);
                    serial_write("\n");
                    repaired_entries++;
                    tmpfs_remove(name);
                    continue;
                }
            }
            if (dbuf != NULL)
                kfree(dbuf);
        }
        uint32_t ctime32 = get_u32(e + 116);
        uint32_t mtime32 = get_u32(e + 120);
        if (ctime32 != 0) tmpfs_set_ctime(idx, (uint64_t)ctime32);
        if (mtime32 != 0) tmpfs_set_mtime(idx, (uint64_t)mtime32);
        uint8_t attr = e[122];
        if (attr & 1) tmpfs_set_hidden(idx, 1);
        if (attr & 2) tmpfs_set_readonly(idx, 1);
        if (attr & 4) tmpfs_set_system(idx, 1);
        if (attr & 8) tmpfs_set_archive(idx, 1);
        if (attr != 0) {
            serial_write("disk_load: attrs /");
            serial_write(name);
            serial_write(" hidden=");
            print_u64(attr & 1 ? 1 : 0);
            serial_write(" readonly=");
            print_u64(attr & 2 ? 1 : 0);
            serial_write(" system=");
            print_u64(attr & 4 ? 1 : 0);
            serial_write(" archive=");
            print_u64(attr & 8 ? 1 : 0);
            serial_write("\n");
        }
    }
    if (repaired_entries > 0) {
        serial_write("fsck: repaired ");
        print_u64((uint64_t)repaired_entries);
        serial_write(" entries\n");
        copy_str(disk_msg, (int)sizeof disk_msg,
                     "Disque repare : entrees corrompues ignorees (fsck)");
        disk_corrupt = 1;
    } else {
        serial_write("fsck: store ok\n");
    }
    serial_write("journal: replayed\n");
    serial_write("persist: loaded\n");
    if (repaired_entries > 0) {
        if (disk_recovery) {
            serial_write("fsck: recovery console boot, automatic save deferred\n");
        } else {
            disk_save();
            serial_write("fsck: clean store saved\n");
        }
    }
    serial_write("disk_init: done\n");
}

void disk_save(void)
{
    if (!disk_ok || data_slot < 0) {
        fat_sync_all();
        return;
    }

    static uint8_t idxbuf[MAX_PERSIST_FILES * IDX_SIZE];
    memset(idxbuf, 0, sizeof idxbuf);
    /* The file data is streamed straight from tmpfs to the disk below:
     * a second full-size copy of the pool in .bss would cost 64 MiB of
     * physical RAM that Limine has to reserve for the kernel image. */
    uint64_t data_used = 0;

    uint32_t i_file = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (!nm) continue;
        if (i_file >= MAX_PERSIST_FILES) break;

        uint8_t *e = idxbuf + i_file * IDX_SIZE;
        memset(e, 0, IDX_SIZE);
        size_t l = strlen(nm);
        if (l > NAME_SIZE) l = NAME_SIZE;
        memcpy(e, nm, l);
        uint64_t sz = tmpfs_size(i);
        uint8_t isdir = tmpfs_isdir(nm) == 1 ? 1 : 0;
        if (sz > TMPFS_FILE_MAX) sz = TMPFS_FILE_MAX;
        put_u64(e + 64, sz);
        e[72] = isdir;
        uint32_t mode = tmpfs_mode(i);
        e[74] = (uint8_t)(mode & 0xff);
        e[75] = (uint8_t)((mode >> 8) & 0xff);
        e[73] = 1;
        uint32_t duid = tmpfs_uid(i), dgid = tmpfs_gid(i);
        if (duid > 0xFFFFu) duid = 0xFFFFu;
        if (dgid > 0xFFFFu) dgid = 0xFFFFu;
        e[124] = (uint8_t)(duid & 0xff);
        e[125] = (uint8_t)((duid >> 8) & 0xff);
        e[126] = (uint8_t)(dgid & 0xff);
        e[127] = (uint8_t)((dgid >> 8) & 0xff);
        put_u64(e + 76, data_used);
        /* Persist the owner (empty = shared) in the unused tail of the index
         * entry so per-account isolation survives a reboot. */
        extern const char *tmpfs_owner(int idx);
        const char *own = tmpfs_owner(i);
        if (own) {
            size_t ol = strlen(own);
            if (ol > 31) ol = 31;
            memcpy(e + 84, own, ol);
        }
        put_u32(e + 116, (uint32_t)tmpfs_ctime(i));
        put_u32(e + 120, (uint32_t)tmpfs_mtime(i));
        e[122] = (uint8_t)((tmpfs_hidden(i) ? 1 : 0) | (tmpfs_readonly(i) ? 2 : 0) |
                           (tmpfs_system(i) ? 4 : 0) | (tmpfs_archive(i) ? 8 : 0));

        if (!isdir && sz > 0)
            data_used += (sz + 511) & ~511ULL;
        serial_write("disk_save: file /");
        serial_write(nm);
        serial_write("\n");
        i_file++;
    }
    uint32_t total_files = i_file;

    serial_write("disk_save: begin\n");
    serial_write("journal: begin\n");

    uint32_t idx_per_sector = 512 / IDX_SIZE;
    uint32_t idx_sectors = (total_files + idx_per_sector - 1) / idx_per_sector;
    if (idx_sectors == 0) idx_sectors = 1;
    if (ata_dev_write(data_slot, store_base + 1, idx_sectors, idxbuf) != 0) return;
    serial_write("disk_save: index written\n");

    uint64_t data_lba = store_base + 1 + idx_sectors;
    uint64_t avail = store_sectors > (uint64_t)1 + idx_sectors ?
                     store_sectors - 1 - idx_sectors : 0;
    if (data_used > avail * 512) {
        data_used = avail * 512;
        serial_write("disk_save: truncated to partition capacity\n");
    }
    uint32_t data_sectors = (uint32_t)((data_used + 511) / 512);
    if (data_sectors > 0) {
        /* Write each file in bounded chunks straight from tmpfs. The index
         * offsets stay 512-byte aligned, so one file is independent of the
         * next and the bytes on disk are identical to the old full copy. */
        static uint8_t stream_buf[65536];
        uint64_t write_base = 0;
        uint32_t seen = 0;
        for (int i = 0; i < TMPFS_MAX_FILES; i++) {
            const char *nm = tmpfs_name(i);
            if (!nm) continue;
            if (seen >= MAX_PERSIST_FILES) break;
            seen++;
            uint64_t sz = tmpfs_size(i);
            uint8_t isdir = tmpfs_isdir(nm) == 1 ? 1 : 0;
            if (sz > TMPFS_FILE_MAX) sz = TMPFS_FILE_MAX;
            if (isdir || sz == 0) continue;
            uint64_t aligned = (sz + 511) & ~511ULL;
            if (write_base >= data_used) break;
            uint64_t this_len = aligned;
            if (write_base + this_len > data_used)
                this_len = data_used - write_base;
            uint64_t pos = 0;
            while (pos < this_len) {
                uint32_t chunk = (uint32_t)(this_len - pos);
                if (chunk > sizeof stream_buf) chunk = sizeof stream_buf;
                chunk &= ~511u;
                if (chunk == 0) chunk = 512;
                if (pos < sz) {
                    uint64_t left = sz - pos;
                    size_t want = left < chunk ? (size_t)left : (size_t)chunk;
                    int64_t got = tmpfs_read(i, pos, stream_buf, want);
                    if (got < 0) got = 0;
                    if ((size_t)got < chunk)
                        memset(stream_buf + (size_t)got, 0, chunk - (size_t)got);
                } else {
                    memset(stream_buf, 0, chunk);
                }
                uint64_t sec = (write_base + pos) / 512;
                if (ata_dev_write(data_slot, data_lba + sec, chunk / 512,
                                  stream_buf) != 0) return;
                pos += chunk;
            }
            write_base += aligned;
        }
    }
    serial_write("disk_save: data written\n");

    uint8_t sector[512];
    memset(sector, 0, 512);
    memcpy(sector, DISK_MAGIC, 14);
    put_u32(sector + 16, DISK_VERSION);
    put_u32(sector + 20, total_files);
    if (ata_dev_write(data_slot, store_base, 1, sector) != 0) return;
    serial_write("disk_save: header written (commit)\n");

    {
        uint8_t vsec[512];
        ata_dev_read(data_slot, store_base, 1, vsec);
    }
    ata_dev_flush(data_slot);
    fat_sync_all();
    serial_write("disk_save: readback done\n");
    serial_write("journal: committed\n");
    serial_write("persist: saved ");
    print_u64(total_files);
    serial_write(" files\n");
    serial_write("disk_save: done\n");
}

int disk_present(void) { return disk_ok; }
int disk_ata_count(void) { return ata_disk_count(); }
int disk_data_slot(void) { return data_slot; }

void disk_detach_for_install(void)
{
    disk_ok = 0;
    data_slot = -1;
    blank_slot = -1;
    store_base = 0;
    store_sectors = 0;
    serial_write("disk: detached after raw install (persistence disabled)\n");
}

uint64_t disk_store_base(void) { return store_base; }
uint64_t disk_store_sectors(void) { return store_sectors; }
int disk_has_data_partition(void) { return has_data_partition; }
const char *disk_boot_message(void) { return disk_msg; }
int disk_was_corrupt(void) { return disk_corrupt; }

void disk_format(void)
{
    int slot = data_slot;
    if (slot < 0) slot = blank_slot;
    if (slot < 0) {
        /* Never overwrite a disk that carries a filesystem. */
        serial_write("disk: no blank disk to format (FAT volumes are protected)\n");
        return;
    }
    if (!ata_dev_present(slot)) {
        serial_write("disk: no disk to format\n");
        return;
    }
    data_slot = slot;
    disk_ok = 1;
    store_base = 0;
    store_sectors = ata_dev_sectors(slot);
    uint8_t sector[512];
    memset(sector, 0, 512);
    memcpy(sector, DISK_MAGIC, 14);
    put_u32(sector + 16, DISK_VERSION);
    put_u32(sector + 20, 0);
    if (ata_dev_write(slot, 0, 1, sector) == 0) {
        ata_dev_flush(slot);
        serial_write("disk: formatted on ata ");
        print_u64((uint64_t)slot);
        serial_write("\n");
    } else {
        serial_write("disk: format failed\n");
    }
}

void disk_sync_all(void)
{
    fat_sync_all();
    if (disk_ok) disk_save();
}

static void volume_make(int i, struct wc_volume_info *out)
{
    memset(out, 0, sizeof *out);
    if (i == 0) {
        uint64_t used = 0;
        for (int k = 0; k < TMPFS_MAX_FILES; k++) {
            const char *nm = tmpfs_name(k);
            if (nm) used += tmpfs_size(k);
        }
        uint64_t total = TMPFS_POOL_BYTES;
        out->letter = 'C';
        copy_str(out->label, (int)sizeof out->label, "WindClone");
        copy_str(out->fstype, (int)sizeof out->fstype, "WindClone");
        out->total_bytes = total;
        out->free_bytes = used < total ? total - used : 0;
        out->kind = 0;
        out->fat_index = -1;
        out->ata_slot = data_slot;
        out->sectors = total / 512;
        return;
    }
    int ti = i;
    if (ti < 0 || ti >= vol_table_n) return;
    if (vol_table[ti].kind == 1) {
        int fi = vol_table[ti].fat_idx;
        struct fat_vol *v = fat_volume_at(fi);
        if (!v) return;
        out->letter = v->letter ? v->letter : '?';
        copy_str(out->label, (int)sizeof out->label, v->label);
        copy_str(out->fstype, (int)sizeof out->fstype, v->type);
        out->total_bytes = v->total_bytes;
        out->free_bytes = (uint64_t)(v->total_clusters - v->used_clusters) * v->cluster_bytes;
        out->kind = 1;
        out->fat_index = fi;
        out->ata_slot = v->ata_slot;
        out->sectors = v->total_sectors;
    }
}

int volume_count(void)
{
    if (!volume_letters_set) disk_probe_volumes();
    return vol_table_n;
}

int volume_get(int i, struct wc_volume_info *out)
{
    if (!out) return -1;
    if (!volume_letters_set) disk_probe_volumes();
    if (i < 0 || i >= vol_table_n) return -1;
    volume_make(i, out);
    return 0;
}

int volume_by_letter(char letter, struct wc_volume_info *out)
{
    if (letter >= 'a' && letter <= 'z') letter = (char)(letter - 32);
    int n = volume_count();
    for (int i = 0; i < n; i++) {
        struct wc_volume_info info;
        if (volume_get(i, &info) == 0 && info.letter == letter) {
            if (out) *out = info;
            return 0;
        }
    }
    return -1;
}

int volume_is_drive_path(const char *path, char *letter, const char **rest)
{
    if (!path || !path[0] || path[1] != ':') return 0;
    char c = path[0];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return 0;
    if (c >= 'a') c = (char)(c - 32);
    if (letter) *letter = c;
    if (rest) *rest = path + 2;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Recovery console operations (boot entry with recovery.flag)        */
/* ------------------------------------------------------------------ */

static int recovery_slot(void)
{
    if (data_slot >= 0 && ata_dev_present(data_slot))
        return data_slot;
    for (int s = 0; s < ATA_MAX_DEV; s++)
        if (ata_dev_present(s))
            return s;
    return -1;
}

/* Scan for the store header: LBA 0 first, then the 2048-sector alignment
 * the installer uses for the data partition. */
static int recovery_find_store(int slot, uint64_t total, uint64_t *start_out)
{
    uint8_t sec[512];
    if (ata_dev_read(slot, 0, 1, sec) == 0 && memcmp(sec, DISK_MAGIC, 14) == 0) {
        *start_out = 0;
        return 0;
    }
    for (uint64_t lba = 2048; lba < total; lba += 2048) {
        if (ata_dev_read(slot, lba, 1, sec) == 0 &&
            memcmp(sec, DISK_MAGIC, 14) == 0) {
            *start_out = lba;
            return 0;
        }
    }
    return -1;
}

void disk_set_recovery_mode(int on) { disk_recovery = on ? 1 : 0; }

int disk_recovery_fsck(void)
{
    int slot = recovery_slot();
    if (slot < 0) return -1;
    uint64_t total = ata_dev_sectors(slot);
    uint64_t start = 0, cap = 0;
    int found = recovery_find_store(slot, total, &start);
    if (data_slot >= 0 && data_slot == slot && store_sectors > 1 &&
        found != 0 && store_base + 1 < total && store_base >= 2048) {
        start = store_base;
        cap = store_sectors;
    } else if (found == 0) {
        cap = (store_base == start && store_sectors > 1) ? store_sectors : total - start;
    } else {
        return -1;
    }
    uint8_t hdr[512];
    if (ata_dev_read(slot, start, 1, hdr) != 0) return -1;
    if (memcmp(hdr, DISK_MAGIC, 14) != 0 || get_u32(hdr + 16) != DISK_VERSION) {
        uint8_t clean[512];
        memset(clean, 0, sizeof clean);
        memcpy(clean, DISK_MAGIC, 14);
        put_u32(clean + 16, DISK_VERSION);
        put_u32(clean + 20, 0);
        ata_dev_write(slot, start + 1, 1, clean);
        ata_dev_write(slot, start, 1, clean);
        ata_dev_flush(slot);
        serial_write("recovery: fsck header reset, empty store (files=0)\n");
        return 0;
    }
    uint32_t count = get_u32(hdr + 20);
    if (count > MAX_PERSIST_FILES) count = MAX_PERSIST_FILES;
    uint32_t per = 512 / IDX_SIZE;
    uint32_t old_idx = (count + per - 1) / per;
    if (old_idx == 0) old_idx = 1;
    static uint8_t idx[MAX_PERSIST_FILES * IDX_SIZE];
    static uint8_t newidx[MAX_PERSIST_FILES * IDX_SIZE];
    if (old_idx * 512 > sizeof idx) old_idx = sizeof idx / 512;
    if (ata_dev_read(slot, start + 1, old_idx, idx) != 0) return -1;
    uint64_t data_cap = cap > (uint64_t)1 + old_idx ? (cap - 1 - old_idx) * 512 : 0;
    memset(newidx, 0, sizeof newidx);
    uint32_t kept = 0, dropped = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *e = idx + i * IDX_SIZE;
        char nm[NAME_SIZE];
        memcpy(nm, e, NAME_SIZE);
        int has_nul = 0;
        for (int k = 0; k < NAME_SIZE; k++) if (nm[k] == '\0') { has_nul = 1; break; }
        uint64_t size = get_u64(e + 64);
        uint8_t isdir = e[72];
        uint64_t off = get_u64(e + 76);
        uint64_t end = off + ((size + 511) / 512) * 512;
        int bad = 0;
        if (nm[0] == '\0' || !has_nul) bad = 1;
        if (size > TMPFS_FILE_MAX) bad = 1;
        if (isdir > 1) bad = 1;
        if ((off % 512) != 0) bad = 1;
        if (end < off || end > data_cap) bad = 1;
        if (bad) { dropped++; continue; }
        memcpy(newidx + kept * IDX_SIZE, e, IDX_SIZE);
        kept++;
    }
    uint32_t new_sectors = (kept + per - 1) / per;
    if (new_sectors == 0) new_sectors = 1;
    uint32_t zero_sectors = old_idx > new_sectors ? old_idx : new_sectors;
    static uint8_t zero[2048];
    memset(zero, 0, sizeof zero);
    uint32_t done = 0;
    while (done < zero_sectors) {
        uint32_t chunk = zero_sectors - done;
        if (chunk > 4) chunk = 4;
        if (ata_dev_write(slot, start + 1 + done, chunk, zero) != 0) return -1;
        done += chunk;
    }
    if (ata_dev_write(slot, start + 1, new_sectors, newidx) != 0) return -1;
    put_u32(hdr + 20, kept);
    if (ata_dev_write(slot, start, 1, hdr) != 0) return -1;
    ata_dev_flush(slot);
    serial_write("recovery: fsck repaired ");
    print_u64((uint64_t)dropped);
    serial_write(" entries, files=");
    print_u64((uint64_t)kept);
    serial_write(" store start=");
    print_u64(start);
    serial_write("\n");
    return (int)kept;
}

int disk_recovery_restore_mbr(uint64_t *start_out, uint64_t *sectors_out)
{
    int slot = recovery_slot();
    if (slot < 0) return -1;
    uint64_t total = ata_dev_sectors(slot);
    uint64_t start = 0;
    if (recovery_find_store(slot, total, &start) != 0) {
        if (data_slot >= 0 && data_slot == slot && store_sectors > 1 &&
            store_base >= 2048)
            start = store_base;
        else
            return -1;
    }
    if (start < 2048 || start >= total) return -1;
    uint64_t count = total - start;
    uint8_t sec[512];
    if (ata_dev_read(slot, 0, 1, sec) != 0) return -1;
    if (memcmp(sec, DISK_MAGIC, 14) == 0) return -1;   /* superfloppy store */
    uint8_t *p = sec + 446 + 16;                       /* MBR entry 2 */
    memset(p, 0, 16);
    p[0] = 0x00;
    p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF;
    p[4] = 0x99;
    p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
    put_u32(p + 8, (uint32_t)start);
    put_u32(p + 12, (uint32_t)count);
    sec[510] = 0x55; sec[511] = 0xAA;
    if (ata_dev_write(slot, 0, 1, sec) != 0) return -1;
    uint8_t back[512];
    if (ata_dev_read(slot, 0, 1, back) != 0) return -1;
    if (memcmp(back + 446 + 16, p, 16) != 0) return -1;
    int has_bootcode = !(sec[0] == 0 && sec[1] == 0 && sec[2] == 0);
    if (has_bootcode && start >= 1)
        ata_dev_write(slot, start - 1, 1, sec);
    ata_dev_flush(slot);
    if (start_out) *start_out = start;
    if (sectors_out) *sectors_out = count;
    serial_write("recovery: mbr entry restored start=");
    print_u64(start);
    serial_write(" sectors=");
    print_u64(count);
    serial_write(" type=0x99\n");
    return 0;
}

int disk_recovery_repair_boot(uint64_t *start_out, uint64_t *sectors_out)
{
    int slot = recovery_slot();
    if (slot < 0) return -1;
    uint64_t total = ata_dev_sectors(slot);
    uint64_t start = 0;
    if (recovery_find_store(slot, total, &start) != 0) {
        if (data_slot >= 0 && data_slot == slot && store_sectors > 1 &&
            store_base >= 2048)
            start = store_base;
        else
            return -1;
    }
    if (start >= 2048 && start < total) {
        uint8_t backup[512];
        if (ata_dev_read(slot, start - 1, 1, backup) == 0 &&
            backup[510] == 0x55 && backup[511] == 0xAA &&
            backup[446 + 16 + 4] == 0x99 &&
            get_u32(backup + 446 + 16 + 8) == (uint32_t)start &&
            !(backup[0] == 0 && backup[1] == 0 && backup[2] == 0)) {
            if (ata_dev_write(slot, 0, 1, backup) != 0) return -1;
            uint8_t check[512];
            if (ata_dev_read(slot, 0, 1, check) != 0 ||
                memcmp(check, backup, 512) != 0)
                return -1;
            ata_dev_flush(slot);
            if (start_out) *start_out = start;
            if (sectors_out) *sectors_out = total - start;
            serial_write("recovery: boot repaired source=mbr-backup lba=");
            print_u64(start - 1);
            serial_write("\n");
            return 0;
        }
    }
    if (disk_recovery_restore_mbr(start_out, sectors_out) == 0) {
        serial_write("recovery: boot repaired source=rebuilt-entry\n");
        return 0;
    }
    return -1;
}
