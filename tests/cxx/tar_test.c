/* WindClone — host test for the ustar header core of /bin/tar (tar_core.h).
 * Build: gcc -O2 -Wall -Wextra -Werror tests/cxx/tar_test.c -o build/tar_host_test
 * (or `make test-cxx`). SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>

#include "tar_core.h"

static int checks;
static int failures;

static void check(int cond, const char *name)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL %s\n", name);
    }
}

/* Build one pax record "LEN key=value\n" into out; returns its length. */
static int pax_make(char *out, int cap, const char *kv)
{
    int body = (int)strlen(kv) + 1;
    int total = body + 2;
    for (;;) {
        int digits = 0, t = total;
        do { digits++; t /= 10; } while (t > 0);
        int next = body + digits + 1;
        if (next == total)
            break;
        total = next;
    }
    snprintf(out, (size_t)cap, "%d %s\n", total, kv);
    return total;
}

int main(void)
{
    unsigned long long v = 0;
    char blk[TAR_BLOCK];
    struct tar_entry e;
    char prefix[TAR_PREFIX_MAX + 1];
    char base[TAR_NAME_MAX + 1];

    /* Octal fields. */
    tar_put_octal(blk, 8, 0755);
    check(memcmp(blk, "0000755", 7) == 0 && blk[7] == '\0', "put-octal-mode");
    tar_octal_parse(blk, 8, &v);
    check(v == 0755, "parse-octal-mode");
    tar_put_octal(blk, 12, 123456789ULL);
    check(blk[11] == '\0' && strcmp(blk, "00726746425") == 0,
          "put-octal-size");
    tar_octal_parse(blk, 12, &v);
    check(v == 123456789ULL, "parse-octal-size");
    check(tar_octal_parse("        ", 8, &v) == 0 && v == 0,
          "parse-octal-empty");

    /* File header round trip. */
    check(tar_make_header(blk, "dir/sub/file.txt", 12345, 0644, '0', NULL,
                          1700000000ULL, 0, 0) == 0, "make-file-header");
    check(memcmp(blk + 257, "ustar\000" "00", 8) == 0, "ustar-magic-version");
    {
        unsigned long long stored = 0;
        tar_octal_parse(blk + 148, 8, &stored);
        check((unsigned long)stored == tar_checksum(blk), "stored-checksum");
    }
    check(tar_parse_header(blk, &e) == 0, "parse-file-header");
    check(strcmp(e.name, "dir/sub/file.txt") == 0, "parse-file-name");
    check(e.size == 12345ULL, "parse-file-size");
    check(e.mode == 0644u, "parse-file-mode");
    check(e.mtime == 1700000000ULL, "parse-file-mtime");
    check(e.type == '0', "parse-file-type");

    /* Corrupt checksum / magic rejected, zero block ends the archive. */
    blk[0] ^= 1;
    check(tar_parse_header(blk, &e) == -1, "reject-bad-checksum");
    blk[0] ^= 1;
    blk[257] = 'x';
    check(tar_parse_header(blk, &e) == -1, "reject-bad-magic");
    tar_zero(blk, TAR_BLOCK);
    check(tar_parse_header(blk, &e) == 1, "zero-block-ends");

    /* Directory and symlink entries. */
    check(tar_make_header(blk, "mydir/", 0, 0755, '5', NULL, 42, 0, 0) == 0,
          "make-dir-header");
    check(tar_parse_header(blk, &e) == 0 && e.type == '5' &&
          strcmp(e.name, "mydir/") == 0 && e.mode == 0755u &&
          e.size == 0, "parse-dir-header");
    check(tar_make_header(blk, "mydir/link", 0, 0777, '2', "target/file", 42,
                          0, 0) == 0, "make-link-header");
    check(tar_parse_header(blk, &e) == 0 && e.type == '2' &&
          strcmp(e.linkname, "target/file") == 0, "parse-link-header");

    /* Long names through the ustar prefix (prefix 155 + name 100). */
    char longname[TAR_PATH_MAX];
    int o = 0;
    for (int i = 0; i < 12; i++) {
        for (int k = 0; k < 12; k++)
            longname[o++] = (char)('a' + i);
        longname[o++] = '/';
    }
    longname[o] = '\0';
    for (int k = 0; k < 20; k++)
        longname[o++] = (char)('p' + (k % 10));
    longname[o] = '\0';
    check(tar_strlen(longname) == 176, "long-name-length");
    check(tar_split_name(longname, prefix, base) == 0, "split-long-name");
    check(tar_strlen(prefix) > 0 && tar_strlen(prefix) <= 155 &&
          tar_strlen(base) <= 100, "split-long-name-fields");
    check(tar_strlen(prefix) + 1 + tar_strlen(base) == 176,
          "split-long-name-join");
    check(tar_make_header(blk, longname, 7, 0600, '0', NULL, 0, 0, 0) == 0,
          "make-long-header");
    check(tar_parse_header(blk, &e) == 0 && strcmp(e.name, longname) == 0,
          "parse-long-header");
    char toolong[TAR_PATH_MAX + 60];
    for (int k = 0; k < (int)sizeof toolong - 1; k++)
        toolong[k] = 'x';
    toolong[sizeof toolong - 1] = '\0';
    check(tar_make_header(blk, toolong, 0, 0644, '0', NULL, 0, 0, 0) == -1,
          "reject-too-long-name");

    /* Extraction path safety. */
    char safe[TAR_PATH_MAX];
    check(tar_safe_name("/etc/passwd", safe, (int)sizeof safe) == 0 &&
          strcmp(safe, "etc/passwd") == 0, "safe-absolute");
    check(tar_safe_name("./a//b/", safe, (int)sizeof safe) == 0 &&
          strcmp(safe, "a/b") == 0, "safe-dot-slash");
    check(tar_safe_name("../../x", safe, (int)sizeof safe) == -1,
          "reject-dotdot");
    check(tar_safe_name("a/../b", safe, (int)sizeof safe) == -1,
          "reject-dotdot-middle");
    check(tar_safe_name("", safe, (int)sizeof safe) == -1, "reject-empty");
    check(tar_safe_name("/", safe, (int)sizeof safe) == -1, "reject-root");

    /* Simple --exclude patterns. */
    check(tar_match_pattern("*.o", "a.o") == 1, "pat-star-suffix");
    check(tar_match_pattern("*.o", "dir/a.o") == 1, "pat-star-slash");
    check(tar_match_pattern("*.o", "a.c") == 0, "pat-star-miss");
    check(tar_match_pattern("build/*", "build/x") == 1, "pat-prefix");
    check(tar_match_pattern("build/*", "other/x") == 0, "pat-prefix-miss");
    check(tar_match_pattern("a?c", "abc") == 1, "pat-question");
    check(tar_match_pattern("a?c", "ac") == 0, "pat-question-miss");
    check(tar_match_pattern("exact", "exact") == 1, "pat-exact");
    check(tar_match_pattern("b[12]", "b2") == 1, "pat-class");
    check(tar_match_pattern("b[12]", "b3") == 0, "pat-class-miss");
    check(tar_match_pattern("b[1-3]", "b3") == 1, "pat-class-range");
    check(tar_match_pattern("b[!1]", "b1") == 0, "pat-class-neg");
    check(tar_match_pattern("b[^1]", "b2") == 1, "pat-class-caret");
    check(tar_match_pattern("b[12", "b1") == 0, "pat-class-unclosed");
    check(tar_match_pattern("a/**/b", "a/b") == 1, "pat-doublestar-zero");
    check(tar_match_pattern("a/**/b", "a/x/b") == 1, "pat-doublestar-one");
    check(tar_match_pattern("a/**/b", "a/x/y/b") == 1, "pat-doublestar-deep");
    check(tar_match_pattern("a/**/b", "a/x/c") == 0, "pat-doublestar-miss");
    check(tar_match_pattern("**/*.o", "dir/sub/a.o") == 1, "pat-doublestar-glob");
    check(tar_match_pattern("**/*.o", "a.o") == 1, "pat-doublestar-top");
    check(tar_match_pattern("f[[:alpha:]].txt", "fA.txt") == 1, "pat-posix-alpha");
    check(tar_match_pattern("f[[:alpha:]].txt", "f1.txt") == 0, "pat-posix-alpha-miss");
    check(tar_match_pattern("f[[:digit:]].txt", "f1.txt") == 1, "pat-posix-digit");
    check(tar_match_pattern("f[[:space:]].txt", "f .txt") == 1, "pat-posix-space");
    check(tar_match_pattern("f[![:digit:]].txt", "fA.txt") == 1, "pat-posix-neg");
    check(tar_match_pattern("f[[:alnum:]].txt", "f9.txt") == 1, "pat-posix-alnum");
    check(tar_make_header_ex(blk, "owned.txt", 0, 0644, '0', NULL, 0,
                             4242, 4343, "alice", "devs") == 0,
          "make-header-ex");
    check(tar_parse_header(blk, &e) == 0 && e.uid == 4242u &&
          e.gid == 4343u, "parse-header-ex-ids");
    check(memcmp(blk + 265, "alice", 6) == 0 &&
          memcmp(blk + 297, "devs", 5) == 0, "header-ex-names");

    /* pax extended header mtime records (0.1.724). */
    {
        char pax[128];
        int pn = pax_make(pax, (int)sizeof pax, "mtime=1234.99");
        check(tar_pax_mtime(pax, pn, &v) == 1 && v == 1234ULL,
              "pax-mtime-fraction");
        pn = pax_make(pax, (int)sizeof pax, "mtime=1577934245");
        check(tar_pax_mtime(pax, pn, &v) == 1 && v == 1577934245ULL,
              "pax-mtime-whole");
        char two[256];
        int a = pax_make(two, (int)sizeof two, "a=bcd");
        int b = pax_make(two + a, (int)sizeof two - a, "mtime=42");
        check(tar_pax_mtime(two, a + b, &v) == 1 && v == 42ULL,
              "pax-mtime-second-record");
        pn = pax_make(pax, (int)sizeof pax, "size=99");
        check(tar_pax_mtime(pax, pn - 1, &v) == 0, "pax-reject-truncated");
        check(tar_pax_mtime(pax, pn, &v) == 0, "pax-no-mtime");
    }

    /* pax path/linkpath/size/mtime records (0.1.726). */
    {
        char pax[1024];
        char pf_buf[512];
        struct tar_pax_fields pf;
        int pn = 0;
        pn += pax_make(pax + pn, (int)sizeof pax - pn, "path=deep/dir/file.txt");
        pn += pax_make(pax + pn, (int)sizeof pax - pn, "linkpath=target/with/long/name");
        pn += pax_make(pax + pn, (int)sizeof pax - pn, "size=42");
        pn += pax_make(pax + pn, (int)sizeof pax - pn, "mtime=77.5");
        check(tar_pax_parse(pax, pn, &pf) == 4, "pax-parse-four-records");
        check(pf.has_path && strcmp(pf.path, "deep/dir/file.txt") == 0,
              "pax-parse-path");
        check(pf.has_linkpath &&
              strcmp(pf.linkpath, "target/with/long/name") == 0,
              "pax-parse-linkpath");
        check(pf.has_size && pf.size == 42ULL, "pax-parse-size");
        check(pf.has_mtime && pf.mtime == 77ULL, "pax-parse-mtime-floor");

        /* Long path (233 bytes, above the 155+100 ustar split capacity). */
        char longpath[TAR_PATH_MAX];
        int lo = 0;
        for (int i = 0; i < 230; i++)
            longpath[lo++] = (char)('a' + (i % 26));
        longpath[lo] = '\0';
        char kv[TAR_PATH_MAX + 16];
        snprintf(kv, sizeof kv, "path=%s", longpath);
        pn = pax_make(pf_buf, (int)sizeof pf_buf, kv);
        check(tar_pax_parse(pf_buf, pn, &pf) == 1 && pf.has_path &&
              strcmp(pf.path, longpath) == 0, "pax-parse-long-path");

        /* Truncated tail stops the scan but keeps earlier records. */
        pn = pax_make(pf_buf, (int)sizeof pf_buf, "path=kept");
        int tail = pax_make(pf_buf + pn, (int)sizeof pf_buf - pn, "size=9");
        pn += tail;
        check(tar_pax_parse(pf_buf, pn - 1, &pf) == 1 && pf.has_path &&
              !pf.has_size, "pax-parse-truncated-tail");
        pn = pax_make(pf_buf, (int)sizeof pf_buf, "size=abc");
        check(tar_pax_parse(pf_buf, pn, &pf) == 0 && !pf.has_size,
              "pax-parse-bad-size");
        pn = pax_make(pf_buf, (int)sizeof pf_buf, "comment=ignored");
        check(tar_pax_parse(pf_buf, pn, &pf) == 0, "pax-parse-other-key");

        /* pax size above 8 GiB keeps its full 64-bit value (0.1.791). */
        pn = pax_make(pf_buf, (int)sizeof pf_buf, "size=8589934593");
        check(tar_pax_parse(pf_buf, pn, &pf) == 1 && pf.has_size &&
              pf.size == 8589934593ULL, "pax-parse-size-above-8g");

        /* GNU base-256 size field above 8 GiB in a ustar header. */
        check(tar_make_header(blk, "big.bin", 0, 0644, '0', NULL, 42,
                              0, 0) == 0, "make-big-header");
        blk[124] = (char)0x80;
        for (int k = 125; k < 136; k++)
            blk[k] = 0;
        blk[131] = 0x02;
        blk[135] = 0x01;
        tar_put_octal(blk + 148, 7, tar_checksum(blk));
        blk[155] = ' ';
        check(tar_parse_header(blk, &e) == 0 &&
              e.size == 0x200000001ULL, "parse-base256-size-above-8g");

        /* Header core accepts long names up to TAR_PATH_MAX (512). */
        char toolong2[TAR_PATH_MAX];
        for (int i = 0; i < TAR_PATH_MAX - 1; i++)
            toolong2[i] = 'z';
        toolong2[TAR_PATH_MAX - 1] = '\0';
        check(TAR_PATH_MAX == 512, "tar-path-max-512");
        check(tar_make_header(blk, toolong2, 0, 0644, '0', NULL, 0, 0, 0) ==
              -1, "ustar-rejects-512-name");
        check(tar_safe_name(toolong2, safe, (int)sizeof safe) == 0 &&
              tar_strlen(safe) == TAR_PATH_MAX - 1, "safe-name-512");
    }

    /* Mode string for tar -tv. */
    char ms[11];
    tar_mode_string(0755, '0', ms);
    check(strcmp(ms, "-rwxr-xr-x") == 0, "mode-string-file");
    tar_mode_string(0700, '5', ms);
    check(strcmp(ms, "drwx------") == 0, "mode-string-dir");
    tar_mode_string(0777, '2', ms);
    check(strcmp(ms, "lrwxrwxrwx") == 0, "mode-string-link");
    tar_mode_string(0644, '1', ms);
    check(strcmp(ms, "-rw-r--r--") == 0, "mode-string-hardlink");

    /* Setuid, setgid and sticky bits (0.1.790). */
    tar_mode_string(04755, '0', ms);
    check(strcmp(ms, "-rwsr-xr-x") == 0, "mode-string-setuid");
    tar_mode_string(04644, '0', ms);
    check(strcmp(ms, "-rwSr--r--") == 0, "mode-string-setuid-S");
    tar_mode_string(02755, '0', ms);
    check(strcmp(ms, "-rwxr-sr-x") == 0, "mode-string-setgid");
    tar_mode_string(02644, '0', ms);
    check(strcmp(ms, "-rw-r-Sr--") == 0, "mode-string-setgid-S");
    tar_mode_string(06755, '0', ms);
    check(strcmp(ms, "-rwsr-sr-x") == 0, "mode-string-both");
    tar_mode_string(01777, '5', ms);
    check(strcmp(ms, "drwxrwxrwt") == 0, "mode-string-sticky");
    tar_mode_string(01756, '5', ms);
    check(strcmp(ms, "drwxr-xrwT") == 0, "mode-string-sticky-T");

    if (failures == 0) {
        printf("tar_host_test: %d checks, 0 failures\n", checks);
        return 0;
    }
    printf("tar_host_test: %d checks, %d failures\n", checks, failures);
    return 1;
}
