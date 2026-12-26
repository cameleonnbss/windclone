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

    printf("dfdu_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
