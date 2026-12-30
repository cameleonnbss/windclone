/* Host unit test for src/kernel/include/part.h (0.1.797).
 * Build: cc -O2 -Wall -Wextra -Werror -Isrc/kernel/include -o build/part_test tests/cxx/part_test.c
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include "part.h"

static int fails, checks;
static void ok(const char *name, int cond)
{
    checks++;
    if (!cond) { printf("FAIL %s\n", name); fails++; }
    else printf("ok   %s\n", name);
}
static void put_entry(uint8_t *s, int i, uint8_t type, uint32_t start, uint32_t count)
{
    uint8_t *p = s + 446 + i * 16;
    memset(p, 0, 16);
    p[4] = type;
    p[8] = (uint8_t)(start & 0xFF); p[9] = (uint8_t)((start >> 8) & 0xFF);
    p[10] = (uint8_t)((start >> 16) & 0xFF); p[11] = (uint8_t)((start >> 24) & 0xFF);
    p[12] = (uint8_t)(count & 0xFF); p[13] = (uint8_t)((count >> 8) & 0xFF);
    p[14] = (uint8_t)((count >> 16) & 0xFF); p[15] = (uint8_t)((count >> 24) & 0xFF);
}

int main(void)
{
    uint8_t sec[512];
    struct wc_part_entry parts[4];
    memset(sec, 0, sizeof sec);
    ok("no signature rejected", wc_part_parse_mbr(sec, 100000, parts) == -1);
    sec[510] = 0x55; sec[511] = 0xAA;
    ok("empty table", wc_part_parse_mbr(sec, 100000, parts) == 0);

    put_entry(sec, 0, 0x06, 2048, 28672);
    put_entry(sec, 1, 0x00, 0, 0);
    put_entry(sec, 2, 0x99, 32000, 4096);
    put_entry(sec, 3, 0x0B, 40000, 4096);
    int n = wc_part_parse_mbr(sec, 100000, parts);
    ok("three entries", n == 3);
    ok("entry0 index", parts[0].index == 0);
    ok("entry0 type 06", parts[0].type == 0x06);
    ok("entry0 start 2048", parts[0].start == 2048);
    ok("entry0 sectors 28672", parts[0].sectors == 28672);
    ok("entry2 data partition", parts[1].index == 2 && parts[1].type == 0x99);
    ok("entry3 index", parts[2].index == 3 && parts[2].start == 40000);
    ok("fat types", wc_part_is_fat(0x06) && wc_part_is_fat(0x0E) &&
                    wc_part_is_fat(0x0B) && wc_part_is_fat(0x0C) &&
                    wc_part_is_fat(0x01) && wc_part_is_fat(0x04));
    ok("non-fat types", !wc_part_is_fat(0x99) && !wc_part_is_fat(0x83) &&
                        !wc_part_is_fat(0x00));

    memset(sec, 0, sizeof sec);
    sec[510] = 0x55; sec[511] = 0xAA;
    put_entry(sec, 0, 0x06, 99000, 2000);   /* extends past disk */
    put_entry(sec, 1, 0x06, 100, 0);         /* zero count */
    put_entry(sec, 2, 0x06, 0, 100);         /* zero start */
    n = wc_part_parse_mbr(sec, 100000, parts);
    ok("out of bounds and empty entries skipped", n == 0);

    memset(sec, 0, sizeof sec);
    sec[510] = 0x55; sec[511] = 0xAA;
    put_entry(sec, 0, 0x06, 1, 99999);       /* exactly fits disk 100000 */
    ok("partition at LBA 1 fits", wc_part_parse_mbr(sec, 100000, parts) == 1 &&
                                   parts[0].start == 1 && parts[0].sectors == 99999);

    printf("part_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
