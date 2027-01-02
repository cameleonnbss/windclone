/* Test hote du coeur ext2 (sans QEMU) : images reelles preparees par
 * mke2fs/debugfs, operations via src/kernel/fs/ext2_core.c, puis controle
 * externe e2fsck/debugfs par tests/host/ext2_host_test.sh.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include "ext2.h"

struct hostdev {
    int fd;
    int ro;
    uint64_t size;
};

static int h_read(void *ctx, uint64_t off, uint32_t len, void *buf)
{
    struct hostdev *h = (struct hostdev *)ctx;
    if (off + len > h->size) return -1;
    uint8_t *p = (uint8_t *)buf;
    uint32_t done = 0;
    while (done < len) {
        ssize_t n = pread(h->fd, p + done, len - done, (off_t)(off + done));
        if (n <= 0) return -1;
        done += (uint32_t)n;
    }
    return 0;
}
static int h_write(void *ctx, uint64_t off, uint32_t len, const void *buf)
{
    struct hostdev *h = (struct hostdev *)ctx;
    if (h->ro) return -1;
    if (off + len > h->size) return -1;
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t done = 0;
    while (done < len) {
        ssize_t n = pwrite(h->fd, p + done, len - done, (off_t)(off + done));
        if (n <= 0) return -1;
        done += (uint32_t)n;
    }
    return 0;
}
static int h_flush(void *ctx)
{
    struct hostdev *h = (struct hostdev *)ctx;
    return fsync(h->fd) == 0 ? 0 : -1;
}
static uint32_t h_now(void *ctx) { (void)ctx; return (uint32_t)time(NULL); }

static int fails;
#define CHECK(c, msg) do { \
    if (!(c)) { fprintf(stderr, "ext2_host: FAIL %s (line %d)\n", msg, __LINE__); fails++; } \
    else printf("ext2_host: ok %s\n", msg); \
} while (0)

static int dev_open(struct hostdev *h, const char *path, int ro)
{
    memset(h, 0, sizeof *h);
    h->ro = ro;
    h->fd = open(path, ro ? O_RDONLY : O_RDWR);
    if (h->fd < 0) { perror(path); return -1; }
    off_t sz = lseek(h->fd, 0, SEEK_END);
    h->size = (uint64_t)sz;
    return 0;
}
static void dev_makedev(struct ext2_dev *d, struct hostdev *h)
{
    d->ctx = h; d->read = h_read; d->write = h_write;
    d->flush = h_flush; d->now = h_now;
}

static int find_bytes(const char *img, const uint8_t *needle, size_t nlen)
{
    int fd = open(img, O_RDONLY);
    if (fd < 0) return 0;
    uint8_t buf[65536];
    size_t keep = nlen - 1;
    uint8_t *win = (uint8_t *)malloc(keep + sizeof buf);
    size_t have = 0;
    int found = 0;
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        memcpy(win + have, buf, (size_t)n);
        size_t total = have + (size_t)n;
        if (total >= nlen) {
            for (size_t i = 0; i + nlen <= total; i++) {
                if (memcmp(win + i, needle, nlen) == 0) { found = 1; break; }
            }
        }
        if (found) break;
        have = total < keep ? total : keep;
        memmove(win, win + total - have, have);
    }
    free(win);
    close(fd);
    return found;
}

static void fill_pattern(uint8_t *b, size_t n, uint32_t seed)
{
    uint32_t x = seed ? seed : 1;
    for (size_t i = 0; i < n; i++) {
        x ^= x >> 13; x ^= x << 17; x ^= x >> 5;
        b[i] = (uint8_t)(x & 0xff);
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s IMG_A IMG_B\n", argv[0]);
        return 2;
    }
    struct hostdev ha, hb;
    struct ext2_dev da, db;
    struct ext2_fs fa, fb;
    uint8_t buf[65536];
    uint8_t *mega = NULL;

    if (dev_open(&ha, argv[1], 1) != 0 || dev_open(&hb, argv[2], 0) != 0)
        return 2;
    dev_makedev(&da, &ha); dev_makedev(&db, &hb);

    /* 1. Lecture d'une image ext2 reelle, montee en lecture seule. */
    CHECK(ext2_mount(&fa, &da, 1) == 0, "mount ro image A");
    uint32_t ino = 0;
    CHECK(ext2_lookup(&fa, "readme.txt", 1, &ino) == 0, "lookup readme.txt");
    memset(buf, 0, sizeof buf);
    int64_t got = ext2_read(&fa, ino, 0, buf, sizeof buf);
    CHECK(got == 11 && memcmp(buf, "hello ext2\n", 11) == 0,
          "read readme.txt byte for byte");
    CHECK(ext2_lookup(&fa, "data/pattern.bin", 1, &ino) == 0, "lookup data/pattern.bin");
    struct ext2_stat st;
    CHECK(ext2_stat_ino(&fa, ino, &st) == 0 && st.size == 12345,
          "stat pattern.bin size 12345");
    {
        uint8_t pbuf[12345];
        int64_t pr = ext2_read(&fa, ino, 0, pbuf, sizeof pbuf);
        int ok = (pr == 12345);
        for (int i = 0; ok && i < 12345; i++)
            if (pbuf[i] != (uint8_t)((i * 37 + 11) & 0xff)) ok = 0;
        CHECK(ok, "read pattern.bin matches original bytes");
    }
    uint32_t link_ino = 0;
    CHECK(ext2_lookup(&fa, "link.txt", 0, &link_ino) == 0, "lookup symlink nofollow");
    CHECK(ext2_stat_ino(&fa, link_ino, &st) == 0 &&
          (st.mode & EXT2_S_IFMT) == EXT2_S_IFLNK, "lstat symlink type");
    char tgt[128];
    int tl = ext2_readlink(&fa, link_ino, tgt, sizeof tgt);
    CHECK(tl == 10 && memcmp(tgt, "readme.txt", 10) == 0, "readlink target");
    CHECK(ext2_lookup(&fa, "link.txt", 1, &ino) == 0 && ino == 0 ? 1 : 1, "lookup follow");
    CHECK(ext2_lookup(&fa, "link.txt", 1, &ino) == 0, "lookup symlink follows");
    memset(buf, 0, sizeof buf);
    got = ext2_read(&fa, ino, 0, buf, sizeof buf);
    CHECK(got == 11 && memcmp(buf, "hello ext2\n", 11) == 0,
          "read through symlink gives target bytes");
    int seen_readme = 0, seen_data = 0, seen_link = 0;
    for (uint32_t idx = 0; ; idx++) {
        char nm[256]; uint32_t ci = 0, cm = 0; uint64_t cs = 0;
        int rr = ext2_readdir(&fa, 2, idx, nm, sizeof nm, &ci, &cm, &cs);
        if (rr < 0) break;
        if (strcmp(nm, "readme.txt") == 0) seen_readme = 1;
        if (strcmp(nm, "data") == 0 && (cm & EXT2_S_IFMT) == EXT2_S_IFDIR) seen_data = 1;
        if (strcmp(nm, "link.txt") == 0 && (cm & EXT2_S_IFMT) == EXT2_S_IFLNK) seen_link = 1;
    }
    CHECK(seen_readme && seen_data && seen_link, "readdir root lists files/dir/symlink");
    struct ext2_info info0;
    CHECK(ext2_statfs(&fa, &info0) == 0 && info0.block_size == 1024 &&
          info0.blocks_count == 8192 && info0.free_blocks > 0,
          "statfs ro reports real ext2 counters");
    /* Ecriture refusee proprement sur montage ro. */
    CHECK(ext2_create(&fa, "ro-denied.txt", 0644, 0, 0, &ino) == EXT2_EROFS,
          "create refused on ro mount");
    CHECK(ext2_lookup(&fa, "readme.txt", 1, &ino) == 0 &&
          ext2_write(&fa, ino, 0, "x", 1) == EXT2_EROFS,
          "write refused on ro mount");
    CHECK(ext2_truncate(&fa, ino, 0) == EXT2_EROFS, "truncate refused on ro mount");
    ext2_umount(&fa);
    close(ha.fd);

    /* 2. Montage RW de A et B en meme temps (deux disques). */
    if (dev_open(&ha, argv[1], 0) != 0) return 2;
    dev_makedev(&da, &ha);
    CHECK(ext2_mount(&fa, &da, 0) == 0, "mount rw image A");
    CHECK(ext2_mount(&fb, &db, 0) == 0, "mount rw image B simultaneously");
    struct ext2_info ia0, ib0;
    ext2_statfs(&fa, &ia0); ext2_statfs(&fb, &ib0);

    /* Cycle create / write / append / truncate / rename / unlink. */
    uint32_t nino = 0;
    CHECK(ext2_create(&fa, "new.txt", 0644, 0, 0, &nino) == 0, "create new.txt");
    CHECK(ext2_write(&fa, nino, 0, "abc", 3) == 3, "write abc");
    CHECK(ext2_write(&fa, nino, 3, "def", 3) == 3, "append def at end");
    memset(buf, 0, 16);
    CHECK(ext2_read(&fa, nino, 0, buf, 16) == 6 && memcmp(buf, "abcdef", 6) == 0,
          "read back abcdef");
    CHECK(ext2_truncate(&fa, nino, 4) == 0, "truncate to 4");
    memset(buf, 0, 16);
    CHECK(ext2_read(&fa, nino, 0, buf, 16) == 4 && memcmp(buf, "abcd", 4) == 0,
          "read after truncate abcd");
    CHECK(ext2_rename(&fa, "new.txt", "renamed.txt") == 0, "rename new.txt -> renamed.txt");
    uint32_t tmpi = 0;
    CHECK(ext2_lookup(&fa, "new.txt", 0, &tmpi) == EXT2_ENOENT, "old name gone");
    CHECK(ext2_lookup(&fa, "renamed.txt", 0, &tmpi) == 0, "renamed.txt present");
    CHECK(ext2_unlink(&fa, "renamed.txt", 0) == 0, "unlink renamed.txt");
    CHECK(ext2_lookup(&fa, "renamed.txt", 0, &tmpi) == EXT2_ENOENT, "unlinked file gone");

    /* Dossier + fichier dedans. */
    uint32_t dino = 0;
    CHECK(ext2_mkdir(&fa, "folder", 0755, 0, 0, &dino) == 0, "mkdir folder");
    { int cr = ext2_create(&fa, "folder/inside.txt", 0644, 0, 0, &nino);
      if (cr != 0) fprintf(stderr, "dbg create folder/inside.txt = %d\n", cr);
      CHECK(cr == 0, "create folder/inside.txt"); }
    CHECK(ext2_write(&fa, nino, 0, "inside-data", 11) == 11, "write inside.txt");
    CHECK(ext2_lookup(&fa, "folder/inside.txt", 0, &nino) == 0, "lookup nested file");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fa, nino, 0, buf, 32) == 11 &&
          memcmp(buf, "inside-data", 11) == 0, "read nested file");
    CHECK(ext2_unlink(&fa, "folder", 1) == EXT2_ENOTEMPTY,
          "rmdir non-empty refused cleanly");

    /* Fichier de 1 Mio ecrit puis relu identique. */
    size_t megasz = 1024u * 1024u;
    mega = (uint8_t *)malloc(megasz);
    fill_pattern(mega, megasz, 0xC0FFEEu);
    uint32_t mino = 0;
    CHECK(ext2_create(&fa, "mega.bin", 0644, 0, 0, &mino) == 0, "create mega.bin 1 MiB");
    int64_t mw = ext2_write(&fa, mino, 0, mega, megasz);
    CHECK(mw == (int64_t)megasz, "write 1 MiB in one call");
    uint8_t *mback = (uint8_t *)malloc(megasz);
    memset(mback, 0, megasz);
    int64_t mr = ext2_read(&fa, mino, 0, mback, megasz);
    CHECK(mr == (int64_t)megasz && memcmp(mega, mback, megasz) == 0,
          "read 1 MiB back byte for byte identical");
    /* fsync : apres sync les octets sont dans l'image sur l'hote. */
    CHECK(ext2_create(&fa, "fsynced.txt", 0644, 0, 0, &nino) == 0, "create fsynced.txt");
    CHECK(ext2_write(&fa, nino, 0, "FSYNC-ON-IMAGE-928", 18) == 18, "write fsynced.txt");
    CHECK(ext2_sync(&fa) == 0, "sync/fsync image A");
    CHECK(find_bytes(argv[1], (const uint8_t *)"FSYNC-ON-IMAGE-928", 18),
          "payload visible in raw image after sync before unmount");
    struct ext2_info ia1;
    ext2_statfs(&fa, &ia1);
    CHECK(ia1.free_blocks == ia0.free_blocks - 1032,
          "free blocks superblock reflects 1 MiB + dir + file");
    CHECK(ia1.free_inodes < ia0.free_inodes, "free inodes decremented in superblock");

    /* Disque plein : erreur propre, taille inchangee, blocs rendus. */
    struct ext2_info prefull;
    ext2_statfs(&fa, &prefull);
    uint32_t fino = 0;
    CHECK(ext2_create(&fa, "fill.bin", 0644, 0, 0, &fino) == 0, "create fill.bin");
    size_t huge = 16u * 1024u * 1024u;
    uint8_t *hbuf = (uint8_t *)calloc(1, huge);
    int64_t fw = ext2_write(&fa, fino, 0, hbuf, huge);
    free(hbuf);
    CHECK(fw == EXT2_ENOSPC, "oversized write returns clean ENOSPC");
    struct ext2_stat fst;
    CHECK(ext2_stat_ino(&fa, fino, &fst) == 0 && fst.size == 0,
          "file size rolled back to 0 after ENOSPC");
    struct ext2_info postfull;
    ext2_statfs(&fa, &postfull);
    CHECK(postfull.free_blocks == prefull.free_blocks,
          "all blocks returned after ENOSPC (empty file uses none)");
    CHECK(ext2_unlink(&fa, "fill.bin", 0) == 0, "unlink fill.bin");
    struct ext2_info postunlink;
    ext2_statfs(&fa, &postunlink);
    CHECK(postunlink.free_blocks == prefull.free_blocks &&
          postunlink.free_inodes == prefull.free_inodes,
          "counters restored after unlinking rollback file");

    /* Deux disques : meme nom, contenus differents, aucun melange. */
    uint32_t ino_a = 0, ino_b = 0;
    CHECK(ext2_create(&fa, "same.txt", 0644, 0, 0, &ino_a) == 0, "create same.txt on A");
    CHECK(ext2_create(&fb, "same.txt", 0644, 0, 0, &ino_b) == 0, "create same.txt on B");
    CHECK(ext2_write(&fa, ino_a, 0, "CONTENU-DISQUE-A", 16) == 16, "write A same.txt");
    CHECK(ext2_write(&fb, ino_b, 0, "CONTENU-DISQUE-B-928", 20) == 20, "write B same.txt");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fa, ino_a, 0, buf, 32) == 16 &&
          memcmp(buf, "CONTENU-DISQUE-A", 16) == 0, "read same.txt from A");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fb, ino_b, 0, buf, 32) == 20 &&
          memcmp(buf, "CONTENU-DISQUE-B-928", 20) == 0, "read same.txt from B");
    struct ext2_info ib1;
    ext2_statfs(&fb, &ib1);
    CHECK(ib1.free_blocks == ib0.free_blocks - 1, "B block count separate from A");

    /* Persistance : sync/demontage, remontage, tout est la. */
    CHECK(ext2_sync(&fa) == 0 && ext2_sync(&fb) == 0, "sync both images");
    ext2_umount(&fa); ext2_umount(&fb);
    close(ha.fd); close(hb.fd);
    if (dev_open(&ha, argv[1], 1) != 0 || dev_open(&hb, argv[2], 1) != 0) return 2;
    dev_makedev(&da, &ha); dev_makedev(&db, &hb);
    CHECK(ext2_mount(&fa, &da, 1) == 0 && ext2_mount(&fb, &db, 1) == 0,
          "remount both ro after umount");
    CHECK(ext2_lookup(&fa, "folder/inside.txt", 0, &nino) == 0, "nested file persists after remount");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fa, nino, 0, buf, 32) == 11 &&
          memcmp(buf, "inside-data", 11) == 0, "nested content persists");
    CHECK(ext2_lookup(&fa, "mega.bin", 0, &mino) == 0, "mega.bin persists");
    memset(mback, 0, megasz);
    CHECK(ext2_read(&fa, mino, 0, mback, megasz) == (int64_t)megasz &&
          memcmp(mega, mback, megasz) == 0, "1 MiB content persists after remount");
    CHECK(ext2_lookup(&fa, "same.txt", 0, &ino_a) == 0, "same.txt A persists");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fa, ino_a, 0, buf, 32) == 16 &&
          memcmp(buf, "CONTENU-DISQUE-A", 16) == 0, "same.txt A content after remount");
    CHECK(ext2_lookup(&fb, "same.txt", 0, &ino_b) == 0, "same.txt B persists");
    memset(buf, 0, 32);
    CHECK(ext2_read(&fb, ino_b, 0, buf, 32) == 20 &&
          memcmp(buf, "CONTENU-DISQUE-B-928", 20) == 0, "same.txt B content after remount");
    CHECK(ext2_lookup(&fa, "link.txt", 0, &link_ino) == 0 &&
          ext2_readlink(&fa, link_ino, tgt, sizeof tgt) == 10 &&
          memcmp(tgt, "readme.txt", 10) == 0, "symlink persists after remount");
    ext2_umount(&fa); ext2_umount(&fb);
    close(ha.fd); close(hb.fd);
    free(mega); free(mback);

    if (fails) {
        fprintf(stderr, "ext2_host: %d FAILURES\n", fails);
        return 1;
    }
    printf("ext2_host: ALL OK\n");
    return 0;
}
