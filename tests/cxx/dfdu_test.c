/* WindClone — host test for the df/du helpers (src/user/dfdu_core.h).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "dfdu_core.h"

static int checks;
static int fails;

static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", name);
    }
}

static int str_eq(const char *a, const char *b)
{
    return strcmp(a, b) == 0;
}

int main(void)
{
    ok(dfd_blocks(0) == 0, "blocks 0");
    ok(dfd_blocks(1) == 1, "blocks 1");
    ok(dfd_blocks(1024) == 1, "blocks 1024");
    ok(dfd_blocks(1025) == 2, "blocks 1025");
    ok(dfd_blocks(524288) == 512, "blocks 512K");

    char b[24];
    dfd_human(0, b, sizeof b);
    ok(str_eq(b, "0"), "human 0");
    dfd_human(512, b, sizeof b);
    ok(str_eq(b, "512"), "human 512");
    dfd_human(1024, b, sizeof b);
    ok(str_eq(b, "1.0K"), "human 1K");
    dfd_human(1536, b, sizeof b);
    ok(str_eq(b, "1.5K"), "human 1.5K");
    dfd_human(1025, b, sizeof b);
    ok(str_eq(b, "1.1K"), "human rounds up");
    dfd_human(1048576, b, sizeof b);
    ok(str_eq(b, "1.0M"), "human 1M");
    dfd_human(1073741824ULL, b, sizeof b);
    ok(str_eq(b, "1.0G"), "human 1G");
    dfd_human(1024ULL * 1024 * 1024 * 1024, b, sizeof b);
    ok(str_eq(b, "1.0T"), "human 1T");
    dfd_human(1024ULL * 1024 - 1, b, sizeof b);
    ok(str_eq(b, "1.0M"), "human just under 1M");
    dfd_human(1023, b, sizeof b);
    ok(str_eq(b, "1023"), "human 1023");

    ok(dfd_pct(0, 0) == 0, "pct 0/0");
    ok(dfd_pct(100, 0) == 0, "pct 0");
    ok(dfd_pct(100, 50) == 50, "pct half");
    ok(dfd_pct(100, 100) == 100, "pct full");
    ok(dfd_pct(100, 250) == 100, "pct over");
    ok(dfd_pct(3, 1) == 33, "pct third");
    ok(dfd_pct(3, 2) == 67, "pct two thirds");

    const char *mem = "MemTotal:       524288 kB\n"
                      "MemFree:        131072 kB\n"
                      "MemAvailable:   196608 kB\n"
                      "Buffers:          1024 kB\n";
    uint64_t total = 0, free_kb = 0, avail = 0;
    ok(dfd_meminfo(mem, &total, &free_kb, &avail) == 1, "meminfo found");
    ok(total == 524288 && free_kb == 131072 && avail == 196608, "meminfo values");

    const char *noavail = "MemTotal: 1000 kB\nMemFree: 400 kB\n";
    ok(dfd_meminfo(noavail, &total, &free_kb, &avail) == 1, "meminfo no avail");
    ok(total == 1000 && free_kb == 400 && avail == 400, "meminfo avail fallback");

    const char *bads = "Something: 12 kB\n";
    total = free_kb = avail = 7;
    ok(dfd_meminfo(bads, &total, &free_kb, &avail) == 0, "meminfo missing total");
    ok(total == 0 && free_kb == 0 && avail == 0, "meminfo reset");

    struct dfd_fs f;
    dfd_fs_calc(4096, 8192, 2048, 2048, &f);
    ok(!f.dash, "fs calc not dash");
    ok(f.total_bytes == 8192ULL * 4096, "fs calc total");
    ok(f.used_bytes == 6144ULL * 4096, "fs calc used");
    ok(f.avail_bytes == 2048ULL * 4096, "fs calc avail");
    ok(f.pct == 75, "fs calc pct 75");

    dfd_fs_calc(512, 100, 100, 100, &f);
    ok(!f.dash && f.used_bytes == 0 && f.pct == 0, "fs calc empty");
    ok(f.total_bytes == 51200 && f.avail_bytes == 51200, "fs calc empty bytes");

    dfd_fs_calc(4096, 100, 40, 30, &f);
    ok(f.used_bytes == 60ULL * 4096 && f.avail_bytes == 30ULL * 4096,
       "fs calc bavail separate");
    ok(f.pct == 60, "fs calc pct 60");

    dfd_fs_calc(4096, 100, 250, 250, &f);
    ok(f.used_bytes == 0 && f.pct == 0, "fs calc bfree clamped");
    dfd_fs_calc(4096, 100, 0, 0, &f);
    ok(f.pct == 100 && f.used_bytes == 100ULL * 4096, "fs calc full");

    dfd_fs_calc(4096, 0, 0, 0, &f);
    ok(f.dash == 1 && f.total_bytes == 0 && f.pct == 0, "fs calc virtual dash");
    dfd_fs_calc(0, 10, 5, 5, &f);
    ok(!f.dash && f.total_bytes == 10 && f.used_bytes == 5,
       "fs calc zero bsize fallback");

    const char *mounts =
        "tmpfs / tmpfs rw 0 0\n"
        "initrd / initrd ro 0 0\n"
        "proc /proc proc rw 0 0\n"
        "sysfs /sys sysfs rw 0 0\n"
        "/dev/fat1 D:/ fat16 rw 0 0\n"
        "/dev/fat2 E:/ vfat rw 0 0\n";
    const char *cur = mounts;
    char mp[64];
    ok(dfd_next_fat_mount(mounts, &cur, mp, sizeof mp) == 1, "fat mount 1");
    ok(str_eq(mp, "D:/"), "fat mount 1 point");
    ok(dfd_next_fat_mount(mounts, &cur, mp, sizeof mp) == 1, "fat mount 2");
    ok(str_eq(mp, "E:/"), "fat mount 2 point");
    ok(dfd_next_fat_mount(mounts, &cur, mp, sizeof mp) == 0, "fat mount end");
    cur = "tmpfs / tmpfs rw 0 0\n";
    ok(dfd_next_fat_mount("tmpfs / tmpfs rw 0 0\n", &cur, mp, sizeof mp) == 0,
       "fat mount none");

    /* 0.1.823: generic /proc/mounts traversal (tmpfs, proc, FAT16, FAT32). */
    const char *allm =
        "tmpfs / tmpfs rw 0 0\n"
        "proc /proc proc rw 0 0\n"
        "/dev/fat1 D:/ fat16 rw 0 0\n"
        "/dev/fat2 E:/ fat32 rw 0 0\n"
        "tmpfs /mnt/data tmpfs rw 0 0\n";
    const char *mc = allm;
    char ft[32];
    int nm = 0;
    while (dfd_next_mount(allm, &mc, mp, sizeof mp, ft, sizeof ft) == 1) {
        if (nm == 0) ok(str_eq(mp, "/") && str_eq(ft, "tmpfs"), "mount 1 tmpfs /");
        if (nm == 1) ok(str_eq(mp, "/proc") && str_eq(ft, "proc"), "mount 2 proc");
        if (nm == 2) ok(str_eq(mp, "D:/") && str_eq(ft, "fat16"), "mount 3 fat16");
        if (nm == 3) ok(str_eq(mp, "E:/") && str_eq(ft, "fat32"), "mount 4 fat32");
        if (nm == 4) ok(str_eq(mp, "/mnt/data") && str_eq(ft, "tmpfs"), "mount 5 tmpfs mnt");
        nm++;
    }
    ok(nm == 5, "mount count");
    mc = "";
    ok(dfd_next_mount("", &mc, mp, sizeof mp, ft, sizeof ft) == 0, "mount empty");

    printf("dfdu_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
