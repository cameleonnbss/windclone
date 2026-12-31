/* WindClone — /bin/fsck.vfat: check and repair a FAT16/FAT32 allocation table (0.1.840).
 *   fsck.vfat [-n] [-y] [-a] DEVICE
 * Default (and -y/-a) repairs; -n only reports. SPDX-License-Identifier: MIT */
#include "devio.h"

void _start(int argc, char **argv)
{
    int readonly = 0;
    const char *dev = NULL;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-n")) readonly = 1;
        else if (wc_streq(argv[i], "-y") || wc_streq(argv[i], "-a") ||
                 wc_streq(argv[i], "-p")) readonly = 0;
        else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            ut_err("usage: fsck.vfat [-n] [-y] DEVICE\n");
            wc_exit(2);
        } else dev = argv[i];
    }
    if (dev == NULL) {
        ut_err("usage: fsck.vfat [-n] [-y] DEVICE\n");
        wc_exit(2);
    }
    struct devio_ctx ctx;
    struct vfat_io io;
    if (devio_open(dev, !readonly, &ctx, &io) != 0) {
        ut_err2("fsck.vfat: cannot open ", dev);
        wc_exit(1);
    }
    if (readonly) {
        /* A geometry-only pass: report the filesystem type without writing. */
        struct vfat_geom g;
        int gr = vfat_read_geom(&io, &g);
        wc_close(ctx.fd);
        if (gr != VFAT_OK) {
            ut_err2("fsck.vfat: no FAT filesystem on ", dev);
            wc_exit(2);
        }
        wc_write(STDOUT_FILENO, "fsck.vfat: ", 11);
        wc_write(STDOUT_FILENO, dev, wc_strlen(dev));
        wc_write(STDOUT_FILENO, ": ", 2);
        wc_write(STDOUT_FILENO, g.type, wc_strlen(g.type));
        wc_write(STDOUT_FILENO, " detected (read-only check)\n", 27);
        wc_exit(0);
    }
    struct vfat_fsck_report rep;
    int r = vfat_fsck(&io, &rep);
    wc_close(ctx.fd);
    if (r == VFAT_OK)
        wc_disk_reload();
    if (r != VFAT_OK) {
        ut_err2("fsck.vfat: check failed on ", dev);
        wc_exit(1);
    }
    wc_write(STDOUT_FILENO, "fsck.vfat: ", 11);
    wc_write(STDOUT_FILENO, dev, wc_strlen(dev));
    wc_write(STDOUT_FILENO, ": errors=", 9);
    wc_put_dec(STDOUT_FILENO, rep.errors);
    wc_write(STDOUT_FILENO, " repaired=", 10);
    wc_put_dec(STDOUT_FILENO, rep.repaired);
    wc_write(STDOUT_FILENO, " free=", 6);
    wc_put_dec(STDOUT_FILENO, rep.free_clusters);
    wc_write(STDOUT_FILENO, rep.clean ? " clean\n" : " fixed\n",
             rep.clean ? 7 : 6);
    wc_exit(0);
}
