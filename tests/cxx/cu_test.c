/* WindClone — host test for the coreutils helpers (src/user/cu_core.h).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "cu_core.h"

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
static int eq(const char *a, const char *b) { return strcmp(a, b) == 0; }

int main(void)
{
    char b[64];

    cub_basename_copy("/usr/bin/ls", b, sizeof b);
    ok(eq(b, "ls"), "basename path");
    cub_basename_copy("a/b/", b, sizeof b);
    ok(eq(b, "b"), "basename trailing slash");
    cub_basename_copy("/", b, sizeof b);
    ok(eq(b, "/"), "basename root");
    cub_basename_copy("file", b, sizeof b);
    ok(eq(b, "file"), "basename plain");
    cub_basename_copy("", b, sizeof b);
    ok(eq(b, "."), "basename empty");
    cub_basename_copy("///", b, sizeof b);
    ok(eq(b, "/"), "basename all slashes");
    cub_basename_copy("/a/very/long/path/abcdefgh", b, 5);
    ok(eq(b, "abcd"), "basename bounded");

    cub_dirname_copy("/usr/bin/ls", b, sizeof b);
    ok(eq(b, "/usr/bin"), "dirname path");
    cub_dirname_copy("/a", b, sizeof b);
    ok(eq(b, "/"), "dirname root child");
    cub_dirname_copy("/", b, sizeof b);
    ok(eq(b, "/"), "dirname root");
    cub_dirname_copy("a", b, sizeof b);
    ok(eq(b, "."), "dirname plain");
    cub_dirname_copy("a/b/", b, sizeof b);
    ok(eq(b, "a"), "dirname trailing slash");
    cub_dirname_copy("a/b", b, sizeof b);
    ok(eq(b, "a"), "dirname relative");
    cub_dirname_copy("", b, sizeof b);
    ok(eq(b, "."), "dirname empty");
    cub_dirname_copy("///a", b, sizeof b);
    ok(eq(b, "/"), "dirname multiple slashes");

    long out[16];
    int n = cub_seq(1, 1, 5, out, 16);
    ok(n == 5 && out[0] == 1 && out[4] == 5, "seq 1..5");
    n = cub_seq(10, 2, 3, out, 16);
    ok(n == 0, "seq empty");
    n = cub_seq(5, -1, 1, out, 16);
    ok(n == 5 && out[0] == 5 && out[4] == 1, "seq descending");
    n = cub_seq(1, 1, 100, out, 4);
    ok(n == 4, "seq cap");
    ok(cub_seq(1, 0, 5, out, 16) == -1, "seq zero increment");

    unsigned char sel[257];
    ok(cub_parse_list("1,3-5", sel, 256) == 0, "list parse");
    ok(sel[1] && !sel[2] && sel[3] && sel[4] && sel[5] && !sel[6], "list values");
    ok(cub_parse_list("7-", sel, 10) == 0 && sel[7] && sel[10], "list open range");
    ok(cub_parse_list("", sel, 10) == -1, "list empty");
    ok(cub_parse_list("0", sel, 10) == -1, "list zero");
    ok(cub_parse_list("5-3", sel, 10) == -1, "list reverse");
    ok(cub_parse_list("x", sel, 10) == -1, "list bad");
    ok(cub_parse_list("2,2", sel, 10) == 0 && sel[2], "list duplicate");

    unsigned char set[256];
    n = cub_tr_expand("a-c", set, 256);
    ok(n == 3 && set[0] == 'a' && set[2] == 'c', "tr range");
    n = cub_tr_expand("[:digit:]", set, 256);
    ok(n == 10 && set[0] == '0' && set[9] == '9', "tr digit class");
    n = cub_tr_expand("[:upper:]", set, 256);
    ok(n == 26 && set[0] == 'A' && set[25] == 'Z', "tr upper class");
    n = cub_tr_expand("\\n\\t", set, 256);
    ok(n == 2 && set[0] == '\n' && set[1] == '\t', "tr escapes");
    ok(cub_tr_expand("[:bogus:]", set, 256) == -1, "tr unknown class");
    ok(cub_tr_expand("z-a", set, 256) == -1, "tr bad range");

    const char *a1[] = { "42", "txt", "255" };
    char outb[256];
    int r = cub_printf(outb, sizeof outb, "n=%05d s=%-5s x=%x u=%u", a1, 3);
    ok(r > 0 && eq(outb, "n=00042 s=txt   x=ff u=0"), "printf basic");
    const char *a2[] = { "-12", "-12", "-" };
    r = cub_printf(outb, sizeof outb, "[%4d][%-4d][%c][%%]", a2, 3);
    ok(r > 0 && eq(outb, "[ -12][-12 ][-][%]"), "printf width/char");
    const char *a3[] = { "abc" };
    r = cub_printf(outb, sizeof outb, "%.2s", a3, 1);
    ok(r == 2 && eq(outb, "ab"), "printf precision");
    r = cub_printf(outb, sizeof outb, "no args", NULL, 0);
    ok(r == 7 && eq(outb, "no args"), "printf literal");
    ok(cub_atol(" -42") == -42 && cub_atol("17x") == 17, "atol");

    printf("cu_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
