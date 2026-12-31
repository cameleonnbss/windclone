/* WindClone — /bin/blkid: identify FAT volume label, UUID and type (0.1.840). */
#include "devio.h"

struct part_name {
    char name[32];
};

static int print_blkid(const char *dev)
{
    struct devio_ctx ctx;
    struct vfat_io io;
    if (devio_open(dev, 0, &ctx, &io) != 0)
        return 0;
    struct vfat_geom g;
    int r = vfat_read_geom(&io, &g);
    wc_close(ctx.fd);
    if (r != VFAT_OK)
        return 0;
    char uuid[10];
    vfat_uuid(g.serial, uuid);
    wc_write(STDOUT_FILENO, dev, wc_strlen(dev));
    wc_write(STDOUT_FILENO, ": LABEL=\"", 10);
    wc_write(STDOUT_FILENO, g.label, wc_strlen(g.label));
    wc_write(STDOUT_FILENO, "\" UUID=\"", 9);
    wc_write(STDOUT_FILENO, uuid, 9);
    wc_write(STDOUT_FILENO, "\" TYPE=\"vfat\"\n", 15);
    return 1;
}

void _start(int argc, char **argv)
{
    if (argc > 1) {
        int shown = 0;
        for (int i = 1; i < argc; i++)
            shown += print_blkid(argv[i]);
        wc_exit(shown > 0 ? 0 : 2);
    }
    wc_disk_scan();
    static char text[4096];
    long n = ut_read_file("/proc/partitions", text, (int)sizeof text - 1);
    if (n <= 0)
        wc_exit(1);
    text[n] = '\0';
    int shown = 0;
    const char *p = text;
    while (*p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n') e++;
        char line[160];
        int l = (int)(e - p);
        if (l > (int)sizeof line - 1) l = (int)sizeof line - 1;
        for (int k = 0; k < l; k++) line[k] = p[k];
        line[l] = '\0';
        char major[16], minor[16], kb[32], name[32];
        int fi = 0, fpos = 0;
        int fp[4] = {0, 0, 0, 0};
        int fl[4] = {0, 0, 0, 0};
        for (int k = 0; k <= l; k++) {
            char c = line[k];
            if (c == ' ' || c == '\t' || c == '\0') {
                if (fpos > 0) {
                    if (fi < 4) { fp[fi] = k - fpos; fl[fi] = fpos; }
                    fi++;
                    fpos = 0;
                }
            } else if (fpos == 0) fpos = k + 1;
        }
        if (fi >= 4 && fl[3] > 0) {
            (void)major; (void)minor; (void)kb;
            int nl = fl[3]; if (nl > 31) nl = 31;
            for (int k = 0; k < nl; k++) name[k] = line[fp[3] + k];
            name[nl] = '\0';
            if (!wc_streq(name, "name")) {
                char dev[48];
                int z = 0;
                const char *pre = "/dev/";
                for (int k = 0; pre[k]; k++) dev[z++] = pre[k];
                for (int k = 0; k < nl && z < 46; k++) dev[z++] = name[k];
                dev[z] = '\0';
                shown += print_blkid(dev);
            }
        }
        p = *e == '\n' ? e + 1 : e;
    }
    wc_exit(shown > 0 ? 0 : 2);
}
