/* WindClone — /bin/fdisk -l: show real MBR/GPT partition tables (0.1.840). */
#include "devio.h"
#include "part.h"

static int starts_with(const char *s, const char *p)
{
    int i = 0;
    while (p[i] != '\0') {
        if (s[i] != p[i]) return 0;
        i++;
    }
    return 1;
}

static void put_text(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
static void put_dec(uint64_t v)
{
    char d[24]; int n = 0;
    if (v == 0) d[n++] = '0';
    while (v > 0) { d[n++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (n > 0) wc_write(STDOUT_FILENO, &d[--n], 1);
}
static void put_size(uint64_t sectors)
{
    uint64_t bytes = sectors * 512ULL;
    char buf[32]; int n = 0;
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        uint64_t g = (bytes + 512ULL * 1024 * 1024) / (1024ULL * 1024 * 1024);
        char d[20]; int dn = 0;
        if (g == 0) d[dn++] = '0';
        while (g > 0) { d[dn++] = (char)('0' + (int)(g % 10)); g /= 10; }
        while (dn > 0) buf[n++] = d[--dn];
        buf[n++] = ' '; buf[n++] = 'G'; buf[n++] = 'i'; buf[n++] = 'B';
    } else if (bytes >= 1024ULL * 1024ULL) {
        uint64_t m = (bytes + 512ULL * 1024) / (1024ULL * 1024);
        char d[20]; int dn = 0;
        if (m == 0) d[dn++] = '0';
        while (m > 0) { d[dn++] = (char)('0' + (int)(m % 10)); m /= 10; }
        while (dn > 0) buf[n++] = d[--dn];
        buf[n++] = ' '; buf[n++] = 'M'; buf[n++] = 'i'; buf[n++] = 'B';
    } else {
        uint64_t k = (bytes + 512ULL) / 1024ULL;
        char d[20]; int dn = 0;
        if (k == 0) d[dn++] = '0';
        while (k > 0) { d[dn++] = (char)('0' + (int)(k % 10)); k /= 10; }
        while (dn > 0) buf[n++] = d[--dn];
        buf[n++] = ' '; buf[n++] = 'K'; buf[n++] = 'i'; buf[n++] = 'B';
    }
    buf[n] = '\0';
    put_text(buf);
}

static const char *mbr_type_name(uint8_t t)
{
    if (t == 0x01) return "FAT12";
    if (t == 0x04) return "FAT16 <32M";
    if (t == 0x06) return "FAT16";
    if (t == 0x07) return "NTFS/exFAT";
    if (t == 0x0B) return "W95 FAT32";
    if (t == 0x0C) return "W95 FAT32 (LBA)";
    if (t == 0x0E) return "W95 FAT16 (LBA)";
    if (t == 0x0F) return "W95 Ext'd (LBA)";
    if (t == 0x82) return "Linux swap";
    if (t == 0x83) return "Linux";
    if (t == 0xEE) return "GPT protective";
    return "Unknown";
}

static void pad(const char *s, int w)
{
    int n = (int)wc_strlen(s);
    put_text(s);
    for (int i = n; i < w; i++) wc_write(STDOUT_FILENO, " ", 1);
}

static int print_disk(const char *dev)
{
    struct devio_ctx ctx;
    struct vfat_io io;
    if (devio_open(dev, 0, &ctx, &io) != 0) {
        ut_err2("fdisk: cannot open ", dev);
        return 1;
    }
    uint64_t total = io.sectors;
    if (total < 2) { wc_close(ctx.fd); return 1; }
    uint8_t sec[512];
    if (devio_read(&ctx, 0, 1, sec) != 0) { wc_close(ctx.fd); return 1; }
    uint8_t sec1[512];
    int have1 = devio_read(&ctx, 1, 1, sec1) == 0;
    struct wc_gpt_info gi = {0, 0, 0};
    int is_gpt = have1 && wc_part_parse_gpt_header(sec1, &gi) == 0;
    struct wc_part_entry pe[4];
    int n = 0;
    if (!is_gpt) {
        n = wc_part_parse_mbr(sec, total, pe);
        if (n < 0) n = 0;
    }
    int has_table = is_gpt || n > 0;

    put_text("Disk ");
    put_text(dev);
    put_text(": ");
    put_size(total);
    put_text(", ");
    put_dec(total * 512ULL);
    put_text(" bytes, ");
    put_dec(total);
    put_text(" sectors\n");
    if (has_table) {
        put_text("Units: sectors of 1 * 512 = 512 bytes\n");
        put_text(is_gpt ? "Disklabel type: gpt\n" : "Disklabel type: dos\n");
        put_text("\nDevice     Boot Start      End  Sectors Size Type\n");
    } else {
        put_text("Disklabel type: none\n");
        wc_close(ctx.fd);
        return 0;
    }
    const char *pn = dev + 5;
    if (is_gpt) {
        uint32_t esz = gi.entry_size;
        for (uint32_t i = 0; i < gi.num_entries; i++) {
            uint64_t off = (uint64_t)gi.entries_lba * 512ULL + (uint64_t)i * esz;
            uint8_t eb[512];
            if (devio_read(&ctx, (uint32_t)(off / 512ULL), 1, eb) != 0)
                break;
            uint32_t eoff = (uint32_t)(off % 512ULL);
            if (esz <= 512 && eoff + esz <= 512) {
                struct wc_part_entry e;
                int r = wc_part_gpt_entry(eb + eoff, esz, i, total, &e);
                if (r != 1) continue;
                char name[64];
                int z = 0;
                const char *pre = "/dev/";
                for (int k = 0; pre[k]; k++) name[z++] = pre[k];
                for (int k = 0; pn[k] && z < 60; k++) name[z++] = pn[k];
                char num[12];
                int nn = 0;
                uint32_t v = i + 1;
                if (v == 0) num[nn++] = '0';
                while (v > 0) { num[nn++] = (char)('0' + (int)(v % 10)); v /= 10; }
                while (nn > 0 && z < 62) name[z++] = num[--nn];
                name[z] = '\0';
                pad(name, 11);
                put_text("        ");
                put_dec(e.start);
                put_text(" ");
                put_dec((uint64_t)e.start + e.sectors - 1);
                put_text(" ");
                put_dec(e.sectors);
                put_text(" ");
                put_size(e.sectors);
                put_text(" ");
                static const uint8_t ms_basic[16] = {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7};
                int basic = 1;
                for (int k = 0; k < 14; k++)
                    if (e.type_guid[k] != ms_basic[k]) { basic = 0; break; }
                put_text(basic ? "Microsoft basic data" : "GPT partition");
                put_text("\n");
            }
        }
    } else {
        for (int i = 0; i < n; i++) {
            char name[64];
            int z = 0;
            const char *pre = "/dev/";
            for (int k = 0; pre[k]; k++) name[z++] = pre[k];
            for (int k = 0; pn[k] && z < 60; k++) name[z++] = pn[k];
            if (z < 62) name[z++] = (char)('1' + (pe[i].index & 3));
            name[z] = '\0';
            pad(name, 11);
            put_text("       ");
            put_dec(pe[i].start);
            put_text(" ");
            put_dec((uint64_t)pe[i].start + pe[i].sectors - 1);
            put_text(" ");
            put_dec(pe[i].sectors);
            put_text(" ");
            put_size(pe[i].sectors);
            put_text(" ");
            put_text(mbr_type_name(pe[i].type));
            put_text("\n");
        }
    }
    wc_close(ctx.fd);
    return 0;
}

static char names[64][32];
static int nnames;

static void scan_disks(void)
{
    nnames = 0;
    static char text[4096];
    long n = ut_read_file("/proc/partitions", text, (int)sizeof text - 1);
    if (n <= 0) return;
    text[n] = '\0';
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n') e++;
        int len = (int)(e - p);
        const char *tok = p;
        int fi = 0, tl = 0;
        for (int i = 0; i <= len; i++) {
            char c = i < len ? p[i] : ' ';
            if (c == ' ' || c == '\t') {
                if (tl > 0) {
                    if (fi == 3 && nnames < 64) {
                        int l = tl > 31 ? 31 : i - (int)(tok - p);
                        if (l > 31) l = 31;
                        for (int k = 0; k < l; k++) names[nnames][k] = tok[k];
                        names[nnames][l] = '\0';
                        if (!wc_streq(names[nnames], "name") &&
                            !(names[nnames][0] == 's' && names[nnames][1] == 'd' &&
                              names[nnames][2] >= '0' && names[nnames][2] <= '9'))
                            nnames++;
                    }
                    fi++;
                    tok = 0;
                    tl = 0;
                }
            } else {
                if (tl == 0) tok = p + i;
                tl++;
            }
        }
        p = *e == '\n' ? e + 1 : e;
    }
}

void _start(int argc, char **argv)
{
    int rc = 0;
    int any = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-l") || wc_streq(argv[i], "--list")) continue;
        if (argv[i][0] == '-') {
            ut_err("usage: fdisk -l [DISK...]\n");
            wc_exit(2);
        }
        rc |= print_disk(argv[i]);
        any = 1;
    }
    if (!any) {
        wc_disk_scan();
        scan_disks();
        for (int i = 0; i < nnames; i++) {
            int whole = 1;
            int l = (int)wc_strlen(names[i]);
            for (int k = 0; k < nnames; k++) {
                if (k == i) continue;
                if (starts_with(names[i], names[k]) && l > (int)wc_strlen(names[k])) {
                    whole = 0;
                    break;
                }
            }
            if (!whole) continue;
            char dev[48];
            int z = 0;
            const char *pre = "/dev/";
            for (int k = 0; pre[k]; k++) dev[z++] = pre[k];
            for (int k = 0; names[i][k] && z < 46; k++) dev[z++] = names[i][k];
            dev[z] = '\0';
            rc |= print_disk(dev);
        }
    }
    wc_exit(rc);
}
