/* WindClone — branchement du coeur ext2 sur les disques ATA et le VFS.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "ext2dev.h"
#include "ata.h"
#include "rtc.h"
#include "string.h"

struct kdev {
    int slot;
    uint32_t start;
    uint32_t sectors;
};
static struct kdev kdevs[EXT2_DEV_MAX];
static struct ext2_fs kfs[EXT2_DEV_MAX];
static int kused[EXT2_DEV_MAX];

static int kdev_bounds(struct kdev *k, uint64_t off, uint32_t len)
{
    return off + len <= (uint64_t)k->sectors * 512ULL;
}

static int kread(void *ctx, uint64_t off, uint32_t len, void *buf)
{
    struct kdev *k = (struct kdev *)ctx;
    if (!kdev_bounds(k, off, len)) return -1;
    uint64_t pos = (uint64_t)k->start * 512ULL + off;
    uint8_t *dst = (uint8_t *)buf;
    uint8_t sec[512];
    uint32_t done = 0;
    while (done < len) {
        uint32_t insec = (uint32_t)(pos & 511u);
        if (insec == 0 && len - done >= 512) {
            uint32_t ns = (len - done) / 512u;
            if (ns > 16) ns = 16;
            if (ata_dev_read(k->slot, pos / 512u, ns, dst + done) != 0)
                return -1;
            done += ns * 512u;
            pos += (uint64_t)ns * 512u;
            continue;
        }
        uint32_t chunk = 512u - insec;
        if (chunk > len - done) chunk = len - done;
        if (ata_dev_read(k->slot, pos / 512u, 1, sec) != 0)
            return -1;
        memcpy(dst + done, sec + insec, chunk);
        done += chunk;
        pos += chunk;
    }
    return 0;
}

static int kwrite(void *ctx, uint64_t off, uint32_t len, const void *buf)
{
    struct kdev *k = (struct kdev *)ctx;
    if (!kdev_bounds(k, off, len)) return -1;
    uint64_t pos = (uint64_t)k->start * 512ULL + off;
    const uint8_t *src = (const uint8_t *)buf;
    uint8_t sec[512];
    uint32_t done = 0;
    while (done < len) {
        uint32_t insec = (uint32_t)(pos & 511u);
        if (insec == 0 && len - done >= 512) {
            uint32_t ns = (len - done) / 512u;
            if (ns > 16) ns = 16;
            if (ata_dev_write(k->slot, pos / 512u, ns, src + done) != 0)
                return -1;
            done += ns * 512u;
            pos += (uint64_t)ns * 512u;
            continue;
        }
        uint32_t chunk = 512u - insec;
        if (chunk > len - done) chunk = len - done;
        if (ata_dev_read(k->slot, pos / 512u, 1, sec) != 0)
            return -1;
        memcpy(sec + insec, src + done, chunk);
        if (ata_dev_write(k->slot, pos / 512u, 1, sec) != 0)
            return -1;
        done += chunk;
        pos += chunk;
    }
    return 0;
}

static int kflush(void *ctx)
{
    struct kdev *k = (struct kdev *)ctx;
    return ata_dev_flush(k->slot) == 0 ? 0 : -1;
}

static uint32_t ktime(void *ctx)
{
    (void)ctx;
    return (uint32_t)rtc_unix_now();
}

int ext2dev_mount(int slot, uint32_t start, uint32_t sectors, int readonly)
{
    int h = -1;
    for (int i = 0; i < EXT2_DEV_MAX; i++) {
        if (!kused[i]) { h = i; break; }
    }
    if (h < 0) return -28;              /* WC_ENOSPC */
    kdevs[h].slot = slot;
    kdevs[h].start = start;
    kdevs[h].sectors = sectors;
    struct ext2_dev dev;
    dev.ctx = &kdevs[h];
    dev.read = kread;
    dev.write = kwrite;
    dev.flush = kflush;
    dev.now = ktime;
    int r = ext2_mount(&kfs[h], &dev, readonly);
    if (r < 0) return r;
    kused[h] = 1;
    return h;
}

void ext2dev_umount(int handle)
{
    if (handle < 0 || handle >= EXT2_DEV_MAX || !kused[handle])
        return;
    ext2_umount(&kfs[handle]);
    kused[handle] = 0;
}

struct ext2_fs *ext2dev_fs(int handle)
{
    if (handle < 0 || handle >= EXT2_DEV_MAX || !kused[handle])
        return NULL;
    return &kfs[handle];
}

int ext2dev_sync(int handle)
{
    struct ext2_fs *fs = ext2dev_fs(handle);
    if (fs == NULL) return -22;
    return ext2_sync(fs);
}

void ext2dev_set_readonly(int handle, int readonly)
{
    struct ext2_fs *fs = ext2dev_fs(handle);
    if (fs != NULL)
        fs->readonly = readonly ? 1 : 0;
}
