/* WindClone — /bin/mkfs.vfat: format a /dev/sd* device as FAT16 or FAT32 (0.1.840).
 *   mkfs.vfat [-F 16|32] [-n LABEL] DEVICE
 * SPDX-License-Identifier: MIT */
#include "devio.h"

void _start(int argc, char **argv)
{
    int bits = 0;
    const char *label = NULL;
    const char *dev = NULL;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-F") && i + 1 < argc) {
            i++;
            if (wc_streq(argv[i], "16")) bits = 16;
            else if (wc_streq(argv[i], "32")) bits = 32;
            else {
                ut_err("mkfs.vfat: only FAT16 and FAT32 are supported\n");
                wc_exit(2);
            }
        } else if (wc_streq(argv[i], "-F16")) {
            bits = 16;
        } else if (wc_streq(argv[i], "-F32")) {
            bits = 32;
        } else if (argv[i][0] == '-' && argv[i][1] == 'n' && argv[i][2] != '\0') {
            label = argv[i] + 2;
        } else if (wc_streq(argv[i], "-n") && i + 1 < argc) {
            label = argv[++i];
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            ut_err("usage: mkfs.vfat [-F 16|32] [-n LABEL] DEVICE\n");
            wc_exit(2);
        } else {
            dev = argv[i];
        }
    }
    if (dev == NULL) {
        ut_err("usage: mkfs.vfat [-F 16|32] [-n LABEL] DEVICE\n");
        wc_exit(2);
    }
    struct devio_ctx ctx;
    struct vfat_io io;
    if (devio_open(dev, 1, &ctx, &io) != 0) {
        ut_err2("mkfs.vfat: cannot open ", dev);
        wc_exit(1);
    }
    uint32_t serial = 0x57432026u ^ (uint32_t)(io.sectors * 2654435761u);
    struct vfat_geom g;
    int r = vfat_mkfs(&io, bits, serial, label, &g);
    wc_close(ctx.fd);
    if (r == VFAT_OK)
        wc_disk_reload();
    if (r != VFAT_OK) {
        ut_err2("mkfs.vfat: format failed on ", dev);
        wc_exit(1);
    }
    wc_write(STDOUT_FILENO, "mkfs.vfat: ", 11);
    wc_write(STDOUT_FILENO, dev, wc_strlen(dev));
    wc_write(STDOUT_FILENO, " formatted as ", 13);
    wc_write(STDOUT_FILENO, g.type, wc_strlen(g.type));
    wc_write(STDOUT_FILENO, " (", 2);
    wc_put_dec(STDOUT_FILENO, g.total_clusters);
    wc_write(STDOUT_FILENO, " clusters)\n", 11);
    wc_exit(0);
}
