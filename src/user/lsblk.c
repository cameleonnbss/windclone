/* WindClone — /bin/lsblk: list block devices from the kernel tables (0.1.840).
 *   lsblk [-f] [-l] [-n]
 * SPDX-License-Identifier: MIT */
#include "devio.h"

struct blk_row {
    char name[32];
    int major;
    int minor;
    uint64_t sectors;
    int disk;           /* index of parent disk for a partition, else -1 */
};

struct mnt_row {
    char dev[48];
    char mp[128];
    char fstype[16];
    int ro;
};

static char parts_buf[4096];
static char mounts_buf[4096];
static struct blk_row rows[64];
static struct mnt_row mnts[32];
static int nrows, nmnts;

static int split_fields(const char *line, int len, int *off, int *flen, int max)
{
    int n = 0, start = -1;
    for (int i = 0; i <= len; i++) {
        char c = i < len ? line[i] : '\0';
        int sp = (c == ' ' || c == '\t' || c == '\0');
        if (!sp && start < 0) start = i;
        else if (sp && start >= 0) {
            if (n < max) { off[n] = start; flen[n] = i - start; }
            n++;
            start = -1;
        }
    }
    return n;
}

static int parse_long(const char *s, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

static int parse_u64(const char *s, int n, uint64_t *out)
{
    uint64_t v = 0;
    if (n <= 0) return -1;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (uint64_t)(s[i] - '0');
    }
    *out = v;
    return 0;
}

static void load_tables(void)
{
    nrows = 0;
    nmnts = 0;
    long n = ut_read_file("/proc/partitions", parts_buf, (int)sizeof parts_buf - 1);
    if (n > 0) {
        parts_buf[n] = '\0';
        const char *p = parts_buf;
        while (*p != '\0') {
            const char *e = p;
            while (*e != '\0' && *e != '\n') e++;
            int len = (int)(e - p);
            int off[4], flen[4];
            int nf = split_fields(p, len, off, flen, 4);
            if (nf >= 4 && nrows < 64) {
                int major = parse_long(p + off[0], flen[0]);
                int minor = parse_long(p + off[1], flen[1]);
                uint64_t kb = 0;
                if (parse_u64(p + off[2], flen[2], &kb) == 0) {
                    char name[32];
                    int nl = flen[3];
                    if (nl > 31) nl = 31;
                    for (int k = 0; k < nl; k++) name[k] = p[off[3] + k];
                    name[nl] = '\0';
                    if (!wc_streq(name, "name")) {
                        struct blk_row *r = &rows[nrows];
                        for (int k = 0; k <= nl; k++) r->name[k] = name[k];
                        r->major = major;
                        r->minor = minor;
                        r->sectors = kb * 2ULL;
                        r->disk = -1;
                        if (nl >= 3 && name[nl - 1] >= '0' && name[nl - 1] <= '9' &&
                            !(name[0] == 's' && name[1] == 'r')) {
                            for (int j = 0; j < nrows; j++) {
                                if (rows[j].disk == -1) {
                                    int same = 1;
                                    int pl = (int)wc_strlen(rows[j].name);
                                    for (int k = 0; k < pl; k++)
                                        if (rows[j].name[k] != name[k]) { same = 0; break; }
                                    if (same && nl > pl) { r->disk = j; break; }
                                }
                            }
                        }
                        nrows++;
                    }
                }
            }
            p = *e == '\n' ? e + 1 : e;
        }
    }
    n = ut_read_file("/proc/mounts", mounts_buf, (int)sizeof mounts_buf - 1);
    if (n > 0) {
        mounts_buf[n] = '\0';
        const char *p = mounts_buf;
        while (*p != '\0') {
            const char *e = p;
            while (*e != '\0' && *e != '\n') e++;
            int len = (int)(e - p);
            int off[4], flen[4];
            int nf = split_fields(p, len, off, flen, 4);
            if (nf >= 4 && nmnts < 32) {
                struct mnt_row *m = &mnts[nmnts];
                int l = flen[0] > 47 ? 47 : flen[0];
                for (int k = 0; k < l; k++) m->dev[k] = p[off[0] + k];
                m->dev[l] = '\0';
                l = flen[1] > 127 ? 127 : flen[1];
                for (int k = 0; k < l; k++) m->mp[k] = p[off[1] + k];
                m->mp[l] = '\0';
                l = flen[2] > 15 ? 15 : flen[2];
                for (int k = 0; k < l; k++) m->fstype[k] = p[off[2] + k];
                m->fstype[l] = '\0';
                m->ro = (flen[3] >= 2 && p[off[3]] == 'r' && p[off[3] + 1] == 'o');
                nmnts++;
            }
            p = *e == '\n' ? e + 1 : e;
        }
    }
}

static const char *mount_of(const char *name, int *ro)
{
    char dev[48];
    int z = 0;
    const char *pre = "/dev/";
    for (int k = 0; pre[k]; k++) dev[z++] = pre[k];
    for (int k = 0; name[k] && z < 46; k++) dev[z++] = name[k];
    dev[z] = '\0';
    *ro = 0;
    for (int i = 0; i < nmnts; i++) {
        if (wc_streq(mnts[i].dev, dev)) {
            if (ro != 0) *ro = mnts[i].ro;
            return mnts[i].mp;
        }
    }
    return NULL;
}

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void put_pad_left(const char *s, int width)
{
    int n = (int)wc_strlen(s);
    put_text(s);
    for (int i = n; i < width; i++) wc_write(STDOUT_FILENO, " ", 1);
}



static void show_fsinfo(const char *name)
{
    char dev[48];
    int z = 0;
    const char *pre = "/dev/";
    for (int k = 0; pre[k]; k++) dev[z++] = pre[k];
    for (int k = 0; name[k] && z < 46; k++) dev[z++] = name[k];
    dev[z] = '\0';
    struct devio_ctx ctx;
    struct vfat_io io;
    if (devio_open(dev, 0, &ctx, &io) == 0) {
        struct vfat_geom g;
        int r = vfat_read_geom(&io, &g);
        wc_close(ctx.fd);
        if (r == VFAT_OK) {
            char uuid[10];
            vfat_uuid(g.serial, uuid);
            put_text("vfat            ");
            put_pad_left(g.type + 3, 5);
            put_text(" ");
            put_pad_left(g.label[0] ? g.label : "-", 12);
            put_text(" ");
            put_pad_left(uuid, 9);
            put_text(" ");
            return;
        }
    }
    put_text("-               -     -            -         ");
}

static void print_row(int idx, const char *prefix, int depth, int opt_f, int opt_n)
{
    struct blk_row *r = &rows[idx];
    (void)opt_n;
    if (prefix != 0 && depth > 0) put_text(prefix);
    for (int i = 0; i < depth; i++) put_text("  ");
    if (depth > 0 && prefix == 0) put_text("`-");
    put_pad_left(r->name, 8);
    char majmin[24];
    int z = 0;
    unsigned mj = (unsigned)r->major, mn = (unsigned)r->minor;
    if (mj >= 10) majmin[z++] = (char)('0' + (int)(mj / 10));
    majmin[z++] = (char)('0' + (int)(mj % 10));
    majmin[z++] = ':';
    if (mn >= 10) majmin[z++] = (char)('0' + (int)(mn / 10));
    majmin[z++] = (char)('0' + (int)(mn % 10));
    majmin[z] = '\0';
    put_pad_left(majmin, 6);
    put_text("  0 ");
    char sz[24];
    uint64_t bytes = r->sectors * 512ULL;
    uint64_t v = bytes;
    char unit = 'B';
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) { v = (bytes + 512ULL*1024*1024)/(1024ULL*1024*1024); unit = 'G'; }
    else if (bytes >= 1024ULL * 1024ULL) { v = (bytes + 512ULL*1024)/(1024ULL*1024); unit = 'M'; }
    else if (bytes >= 1024ULL) { v = (bytes + 512ULL)/1024ULL; unit = 'K'; }
    char d[24]; int dn = 0;
    if (v == 0) d[dn++] = '0';
    while (v > 0) { d[dn++] = (char)('0' + (int)(v % 10)); v /= 10; }
    int sn = 0;
    while (dn > 0) sz[sn++] = d[--dn];
    sz[sn++] = unit; sz[sn] = '\0';
    put_pad_left(sz, 5);
    int ro = 0;
    const char *mp = mount_of(r->name, &ro);
    put_text("  ");
    put_pad_left(ro ? "1" : "0", 2);
    put_text(" ");
    put_pad_left(r->disk < 0 ? "disk" : "part", 4);
    put_text(" ");
    if (opt_f) {
        show_fsinfo(r->name);
        put_pad_left(mp ? mp : "", 1);
    } else {
        put_text(mp ? mp : "");
    }
    put_text("\n");
}

void _start(int argc, char **argv)
{
    int opt_f = 0, opt_l = 0, opt_n = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-f")) opt_f = 1;
        else if (wc_streq(argv[i], "-l")) opt_l = 1;
        else if (wc_streq(argv[i], "-n")) opt_n = 1;
        else if (wc_streq(argv[i], "--")) continue;
        else {
            ut_err("usage: lsblk [-fln]\n");
            wc_exit(2);
        }
    }
    wc_disk_scan();
    load_tables();
    if (!opt_n) {
        if (opt_f)
            put_text("NAME MAJ:MIN RM SIZE RO TYPE FSTYPE FSVER LABEL UUID MOUNTPOINTS\n");
        else
            put_text("NAME MAJ:MIN RM SIZE RO TYPE MOUNTPOINTS\n");
    }
    for (int i = 0; i < nrows; i++) {
        if (rows[i].disk != -1) continue;
        int nh = 0;
        for (int j = i + 1; j < nrows; j++) if (rows[j].disk == i) nh++;
        print_row(i, NULL, 0, opt_f, opt_n);
        if (opt_l) continue;
        int k = 0;
        for (int j = i + 1; j < nrows; j++) {
            if (rows[j].disk != i) continue;
            k++;
            const char *pre = (k == nh) ? "└─" : "├─";
            print_row(j, pre, 1, opt_f, opt_n);
        }
    }
    wc_exit(0);
}
