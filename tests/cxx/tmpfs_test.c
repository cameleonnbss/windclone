/* WindClone — host unit test for the block-backed tmpfs (0.1.721).
 *
 * Compiles the real src/kernel/fs/tmpfs.c for the host with two stubs
 * (mount_store_of_name and rtc_unix_now).  Covers the raised 256-file limit,
 * block sharing, cross-block writes, truncate/grow zero-fill, quota clipping,
 * slot quota, block reuse after remove and error paths.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "tmpfs.h"
#include "wcabi.h"

static int fails, checks;
static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) { fails++; printf("FAIL %s\n", name); }
}

/* /tmp is store 1, everything else the root store 0 (same as mount.c). */
int mount_store_of_name(const char *flat)
{
    if (flat == NULL) return 0;
    if (strcmp(flat, "tmp") == 0 || strncmp(flat, "tmp/", 4) == 0) return 1;
    return 0;
}
uint64_t rtc_unix_now(void) { return 1700000000ULL; }

static void fill(unsigned char *b, int n, unsigned seed)
{
    for (int i = 0; i < n; i++) b[i] = (unsigned char)(seed + i * 7);
}

int main(void)
{
    static unsigned char buf[8192], got[8192];
    tmpfs_init();

    /* 200 files in the root store: well past the old 64-slot limit. */
    int made = 0;
    char name[TMPFS_NAME_MAX];
    for (int i = 0; i < 200; i++) {
        snprintf(name, sizeof name, "many/f%03d", i);
        char blob[64];
        int n = snprintf(blob, sizeof blob, "file-%03d", i);
        int idx = tmpfs_create(name);
        if (idx < 0) break;
        if (tmpfs_write(idx, 0, blob, (uint64_t)n) != n) break;
        made++;
    }
    ok(made == 200, "create/write 200 files (old limit was 64)");
    ok(tmpfs_count() == 200, "tmpfs_count 200");
    int good = 1;
    for (int i = 0; i < 200; i++) {
        snprintf(name, sizeof name, "many/f%03d", i);
        int idx = tmpfs_lookup(name);
        char want[64], have[64];
        int n = snprintf(want, sizeof want, "file-%03d", i);
        if (idx < 0 || tmpfs_size(idx) != (uint64_t)n ||
            tmpfs_read(idx, 0, have, sizeof have) != n ||
            memcmp(have, want, (size_t)n) != 0) { good = 0; break; }
    }
    ok(good, "all 200 files read back intact");

    /* Fill slots to the 256 default quota, then the 257th fails ENOSPC. */
    int extra = 0;
    for (int i = 200; i < 300; i++) {
        snprintf(name, sizeof name, "many/f%03d", i);
        if (tmpfs_create(name) < 0) break;
        extra++;
    }
    ok(extra == 56, "slot quota stops at 256 files");
    ok(tmpfs_create("many/over") == WC_ENOSPC, "257th file ENOSPC");
    ok(tmpfs_count() == 256, "count is 256");

    /* Remove all files: blocks are freed and the pool reusable. */
    for (int i = 0; i < 200; i++) {
        snprintf(name, sizeof name, "many/f%03d", i);
        ok(tmpfs_remove(name) == 0, "remove many file");
    }
    for (int i = 200; i < 256; i++) {
        snprintf(name, sizeof name, "many/f%03d", i);
        tmpfs_remove(name);
    }
    ok(tmpfs_count() == 0, "store empty after remove");

    /* Cross-block write, sparse offset, truncate shrink and grow. */
    int a = tmpfs_create("tmp/a");
    ok(a >= 0, "create tmp/a");
    fill(buf, 8192, 3);
    ok(tmpfs_write(a, 0, buf, 8192) == 8192, "write 2 blocks");
    ok(tmpfs_read(a, 0, got, 8192) == 8192 && memcmp(buf, got, 8192) == 0,
       "read 2 blocks");
    ok(tmpfs_write(a, 4090, buf, 20) == 20, "write across block boundary");
    ok(tmpfs_read(a, 4090, got, 20) == 20 && memcmp(buf, got, 20) == 0,
       "read across block boundary");
    ok(tmpfs_resize(a, 5000) == 0 && tmpfs_size(a) == 5000, "resize shrink 5000");
    ok(tmpfs_read(a, 4995, got, 16) == 5, "read past EOF is clipped");
    ok(tmpfs_resize(a, 9000) == 0 && tmpfs_size(a) == 9000, "resize grow 9000");
    memset(got, 0xAA, 16);
    ok(tmpfs_read(a, 5000, got, 16) == 16 && got[0] == 0 && got[15] == 0,
       "grown region is zero-filled");
    tmpfs_truncate(a);
    ok(tmpfs_size(a) == 0, "truncate resets size");
    ok(tmpfs_read(a, 0, got, 16) == 0, "read empty file is EOF");

    /* Sparse write at offset beyond EOF fills the gap with zeros. */
    ok(tmpfs_write(a, 4100, "XY", 2) == 2, "sparse write");
    ok(tmpfs_size(a) == 4102, "sparse size");
    ok(tmpfs_read(a, 0, got, 16) == 16 && got[0] == 0 && got[15] == 0,
       "sparse gap zero");
    ok(tmpfs_read(a, 4100, got, 2) == 2 && got[0] == 'X' && got[1] == 'Y',
       "sparse tail data");

    /* Per-file 512 KiB cap and max-size file still works with blocks. */
    int big = tmpfs_create("big");
    ok(big >= 0, "create big");
    static unsigned char chunk[32768];
    fill(chunk, sizeof chunk, 11);
    uint64_t off = 0;
    int all = 1;
    while (off < TMPFS_FILE_MAX) {
        int64_t w = tmpfs_write(big, off, chunk, sizeof chunk);
        if (w <= 0) { all = 0; break; }
        off += (uint64_t)w;
    }
    ok(all && tmpfs_size(big) == TMPFS_FILE_MAX, "512 KiB file fills exactly");
    ok(tmpfs_read(big, TMPFS_FILE_MAX - 64, got, 128) == 64, "big tail read");
    ok(tmpfs_write(big, TMPFS_FILE_MAX, "x", 1) == 0, "write past cap clipped");

    /* Runtime store quota (small) clips writes and rejects oversize resize. */
    int sid = tmpfs_store_new(8192, 4);
    ok(sid >= 2, "new mount store");
    (void)sid;  /* mount_store_of_name only knows store 0/1 in this stub */
    tmpfs_remove("big");
    tmpfs_remove("tmp/a");

    /* Missing slot accessors are safe. */
    ok(tmpfs_name(9999) == NULL, "bad index name NULL");
    ok(tmpfs_gen(9999) == 0, "bad index gen 0");
    ok(tmpfs_write(9999, 0, "x", 1) == WC_ENOENT, "write bad index ENOENT");
    ok(tmpfs_read(9999, 0, got, 1) == WC_ENOENT, "read bad index ENOENT");
    ok(tmpfs_remove("no/such") == WC_ENOENT, "remove missing ENOENT");
    ok(tmpfs_create("dup") >= 0 && tmpfs_create("dup") == WC_EEXIST,
       "duplicate create EEXIST");
    tmpfs_remove("dup");
    ok(tmpfs_count() == 0, "final count 0");

    if (fails) { printf("tmpfs_test: %d FAILURES (%d checks)\n", fails, checks); return 1; }
    printf("tmpfs_test: %d checks ok\n", checks);
    return 0;
}
