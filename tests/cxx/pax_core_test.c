/* WindClone — host unit test for the kernel-side pax reader (0.1.791).
 *
 * Compiles src/kernel/include/wc_pax.h on the host and checks the records the
 * initrd tar parser relies on: path, linkpath, size above 8 GiB, local over
 * global over header precedence and GNU base-256 size fields.
 *
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>

#include "wc_pax.h"

static int fails, checks;
static void check(int ok, const char *name)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", name);
    }
}

int main(void)
{
    static const char payload[] =
        "9 path=x\n"
        "19 size=8589934593\n"
        "16 linkpath=tgt\n"
        "14 mtime=42.5\n";
    struct wc_pax_fields f;
    int n = wc_pax_parse(payload, (int)sizeof payload - 1, &f);
    check(n == 4, "pax-four-records");
    check(f.has_path && strcmp(f.path, "x") == 0, "pax-path");
    check(f.has_linkpath && strcmp(f.linkpath, "tgt") == 0, "pax-linkpath");
    check(f.has_size && f.size == 8589934593ULL, "pax-size-above-8g");
    check(f.has_mtime && f.mtime == 42ULL, "pax-mtime-floor");

    /* Truncated tail stops the scan but keeps earlier records. */
    int m = wc_pax_parse(payload, (int)sizeof payload - 3, &f);
    check(m == 3 && f.has_size && !f.has_mtime, "pax-truncated-tail");

    /* Bad size, overflow and unrelated keys are ignored. */
    static const char bad[] = "8 size=abc\n29 size=99999999999999999999999\n9 other=1\n";
    n = wc_pax_parse(bad, (int)sizeof bad - 1, &f);
    check(n == 0 && !f.has_size, "pax-bad-size-ignored");

    /* Long path (233 bytes, above the 155+100 ustar split capacity). */
    char longrec[WC_PAX_PATH_MAX + 32];
    char longpath[300];
    for (int i = 0; i < 233; i++)
        longpath[i] = (char)('a' + (i % 26));
    longpath[233] = '\0';
    int body = snprintf(longrec, sizeof longrec, "path=%s\n", longpath);
    char rec[1024];
    int total = snprintf(rec, sizeof rec, "%d %s", body + 3, longrec);
    /* Recompute the length until it is self-consistent. */
    total = body + 2;
    for (;;) {
        int d = 0, v = total;
        while (v > 0) { d++; v /= 10; }
        int want = d + 1 + body;
        if (want == total) break;
        total = want;
    }
    snprintf(rec, sizeof rec, "%d %s", total, longrec);
    n = wc_pax_parse(rec, total, &f);
    check(n == 1 && f.has_path && strcmp(f.path, longpath) == 0, "pax-long-path");

    /* Precedence: local 'x' > global 'g' > header. */
    struct wc_pax_fields local, global;
    memset(&local, 0, sizeof local);
    memset(&global, 0, sizeof global);
    memcpy(global.path, "gpath", 6);
    global.has_path = 1;
    memcpy(global.linkpath, "glink", 6);
    global.has_linkpath = 1;
    global.size = 4294967296ULL;
    global.has_size = 1;
    memcpy(local.path, "lpath", 6);
    local.has_path = 1;
    local.size = 8589934593ULL;
    local.has_size = 1;
    char name[32], link[32];
    unsigned long long sz = wc_pax_resolve(&local, &global, "hpath", "hlink",
                                           name, sizeof name, link,
                                           sizeof link, 5);
    check(strcmp(name, "lpath") == 0 && strcmp(link, "glink") == 0 &&
          sz == 8589934593ULL, "pax-local-wins");
    memset(&local, 0, sizeof local);
    sz = wc_pax_resolve(&local, &global, "hpath", "hlink", name, sizeof name,
                        link, sizeof link, 5);
    check(strcmp(name, "gpath") == 0 && strcmp(link, "glink") == 0 &&
          sz == 4294967296ULL, "pax-global-wins");
    sz = wc_pax_resolve(NULL, NULL, "hpath", "hlink", name, sizeof name,
                        link, sizeof link, 7);
    check(strcmp(name, "hpath") == 0 && strcmp(link, "hlink") == 0 &&
          sz == 7, "pax-header-fallback");

    /* GNU base-256 size field: 0x80 then 11 big-endian bytes. */
    char bin[12];
    memset(bin, 0, sizeof bin);
    bin[0] = (char)0x80;
    bin[7] = 0x02;
    bin[11] = 0x01;
    unsigned long long bv = 0;
    check(wc_tar_size_parse(bin, (int)sizeof bin, &bv) == 0 &&
          bv == 0x200000001ULL, "size-base256-above-8g");
    check(wc_tar_size_parse("00000000123", 11, &bv) == 0 && bv == 0123ULL,
          "size-octal");
    bin[0] = (char)0xFF;
    check(wc_tar_size_parse(bin, (int)sizeof bin, &bv) != 0,
          "size-base256-negative-rejected");

    printf("pax core: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
