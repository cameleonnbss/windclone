/* WindClone — host test for the pure shell helpers (sh_core.h, 0.1.593).
 *
 * Checks wildcard matching, ${VAR#pat}/${VAR%pat} trimming, the $((...))
 * integer evaluator (operators, precedence, variables, assignment, errors)
 * and IFS field splitting.  The full interpreter is checked in QEMU by
 * tools/tests/shell-e2e.py.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "sh_core.h"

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

struct vars {
    const char *names[8];
    long values[8];
};

static long get_var(const char *name, void *ctx)
{
    struct vars *v = (struct vars *)ctx;
    for (int i = 0; i < 8 && v->names[i] != NULL; i++)
        if (strcmp(v->names[i], name) == 0)
            return v->values[i];
    return 0;
}

static void set_var(const char *name, long value, void *ctx)
{
    struct vars *v = (struct vars *)ctx;
    int i = 0;
    for (; i < 8 && v->names[i] != NULL; i++)
        if (strcmp(v->names[i], name) == 0) {
            v->values[i] = value;
            return;
        }
    if (i < 7) {
        v->names[i] = name;
        v->values[i] = value;
    }
}

static long eval(const char *expr, int expect_ok, long expect, const char *name)
{
    int ok = 0;
    static struct vars v;
    long r = shc_arith_eval(expr, get_var, set_var, &v, &ok);
    checks++;
    if (ok != expect_ok || (expect_ok && r != expect)) {
        failures++;
        printf("FAIL %s: %s -> %ld (ok=%d), expected %ld (ok=%d)\n",
               name, expr, r, ok, expect, expect_ok);
    }
    return r;
}

static void check_trim(const char *val, const char *pat, int mode,
                       const char *expect, const char *name)
{
    char out[128];
    int r = shc_trim_pattern(val, pat, mode, out, sizeof out);
    checks++;
    if ((expect == NULL && r != -1) || (expect != NULL && strcmp(out, expect) != 0)) {
        failures++;
        printf("FAIL %s: '%s' pat '%s' -> '%s' (r=%d) expected '%s'\n",
               name, val, pat, out, r, expect ? expect : "(unchanged)");
    }
}

int main(void)
{
    /* Wildcards. */
    check(shc_wild_match("abc", "abc"), "wild-literal");
    check(!shc_wild_match("abc", "abd"), "wild-literal-no");
    check(shc_wild_match("*.txt", "notes.txt"), "wild-star");
    check(!shc_wild_match("*.txt", "notes.txt.bak"), "wild-star-no");
    check(shc_wild_match("a?c", "abc"), "wild-q");
    check(!shc_wild_match("a?c", "ac"), "wild-q-short");
    check(shc_wild_match("[a-c]x", "bx"), "wild-class-range");
    check(!shc_wild_match("[!a-c]x", "bx"), "wild-class-neg");
    check(shc_wild_match("[!a-c]x", "dx"), "wild-class-neg-yes");
    check(shc_wild_match("foo\\*bar", "foo*bar"), "wild-escape");
    check(!shc_wild_match("foo\\*bar", "fooXbar"), "wild-escape-no");
    check(shc_wild_match("*", ""), "wild-star-empty");
    check(shc_wild_match("[[:alpha:]]*", "abc"), "wild-class-alpha");
    check(!shc_wild_match("[[:digit:]]*", "abc"), "wild-class-digit-no");
    check(shc_wild_match("[[:digit:]]*", "123x"), "wild-class-digit");
    check(shc_wild_match("[[:upper:]][[:lower:]]", "Ab"), "wild-class-upper-lower");
    check(shc_wild_match_utf8("[[:alpha:]]", "\303\251", 1), "wild-utf8-alpha");
    check(!shc_wild_match_utf8("[[:alpha:]]", "\303\251", 0), "wild-byte-alpha-no");
    check(shc_wild_match_utf8("?", "\303\251", 1), "wild-utf8-one-cp");
    check(!shc_wild_match_utf8("?", "\303\251", 0), "wild-byte-two-cp");
    check(shc_wild_match_utf8("[[:upper:]]", "\316\251", 1), "wild-utf8-greek-upper");
    check(shc_wild_match_utf8("[[:lower:]]", "\320\266", 1), "wild-utf8-cyrillic-lower");

    /* ${VAR#pat}, ${VAR##pat}, ${VAR%pat}, ${VAR%%pat}. */
    check_trim("file.tar.gz", "*.", 0, "tar.gz", "trim-prefix-short");
    check_trim("file.tar.gz", "*.", 1, "gz", "trim-prefix-long");
    check_trim("file.tar.gz", ".*", 2, "file.tar", "trim-suffix-short");
    check_trim("file.tar.gz", ".*", 3, "file", "trim-suffix-long");
    check_trim(".*", "x", 2, ".*", "trim-suffix-x-nomatch");
    check_trim("hello", "x*", 0, "hello", "trim-prefix-nomatch");
    check_trim("/a/b/c.txt", "/*/", 0, "b/c.txt", "trim-dir");
    check_trim("report.txt", ".txt", 2, "report", "trim-ext");
    {
        char uo[32];
        int ur = shc_trim_pattern_utf8("\303\251t\303\251", "[[:alpha:]]",
                                       2, uo, (int)sizeof uo, 1);
        check(ur == 0 && strcmp(uo, "\303\251t") == 0,
              "trim-utf8-suffix-class");
        ur = shc_trim_pattern_utf8("\303\251t\303\251", "?",
                                   0, uo, (int)sizeof uo, 1);
        check(ur == 0 && strcmp(uo, "t\303\251") == 0,
              "trim-utf8-prefix-one-cp");
    }

    /* Arithmetic. */
    eval("1+2*3", 1, 7, "arith-prec");
    eval("(1+2)*3", 1, 9, "arith-paren");
    eval("10/3", 1, 3, "arith-div");
    eval("10%3", 1, 1, "arith-mod");
    eval("-5+2", 1, -3, "arith-neg");
    eval("2**10", 1, 1024, "arith-pow");
    eval("1<2", 1, 1, "arith-lt");
    eval("2<=2", 1, 1, "arith-le");
    eval("3>4", 1, 0, "arith-gt");
    eval("5!=4", 1, 1, "arith-ne");
    eval("1&&0", 1, 0, "arith-and");
    eval("1||0", 1, 1, "arith-or");
    eval("!0", 1, 1, "arith-not");
    eval("0x10+010", 1, 24, "arith-hex-oct");
    eval("1?20:30", 1, 20, "arith-ternary");
    eval("0?20:30", 1, 30, "arith-ternary-f");
    eval("5&3", 1, 1, "arith-band");
    eval("5|2", 1, 7, "arith-bor");
    eval("5^1", 1, 4, "arith-bxor");
    eval("1<<4", 1, 16, "arith-shl");
    eval("16>>2", 1, 4, "arith-shr");
    eval("1+", 0, 0, "arith-syntax");
    eval("1/0", 0, 0, "arith-divzero");
    eval("", 1, 0, "arith-empty");

    /* Variables and assignment. */
    {
        struct vars v;
        memset(&v, 0, sizeof v);
        v.names[0] = "i";
        v.values[0] = 41;
        int ok = 0;
        long r = shc_arith_eval("i+1", get_var, set_var, &v, &ok);
        check(ok && r == 42, "arith-var");
        r = shc_arith_eval("i=i+1", get_var, set_var, &v, &ok);
        check(ok && r == 42 && v.values[0] == 42, "arith-assign");
        r = shc_arith_eval("i+=8", get_var, set_var, &v, &ok);
        check(ok && r == 50 && v.values[0] == 50, "arith-compound-assign");
        r = shc_arith_eval("n+10", get_var, set_var, &v, &ok);
        check(ok && r == 10, "arith-unset-var-zero");
    }

    /* IFS splitting. */
    {
        char f[8][512];
        int n = shc_split_fields("  a   b\tc\n", &f[0][0], 512, 8);
        check(n == 3 && strcmp(f[0], "a") == 0 && strcmp(f[1], "b") == 0 &&
              strcmp(f[2], "c") == 0, "split-basic");
        n = shc_split_fields("   ", &f[0][0], 512, 8);
        check(n == 0, "split-blank");
        n = shc_split_fields("one", &f[0][0], 512, 8);
        check(n == 1 && strcmp(f[0], "one") == 0, "split-one");
        n = shc_split_fields("a b c d", &f[0][0], 512, 2);
        check(n == 2 && strcmp(f[0], "a") == 0 && strcmp(f[1], "b") == 0,
              "split-cap");
    }

    /* IFS-aware splitting (0.1.606). */
    {
        char f[8][512];
        int n = shc_split_ifs("a:b:c", ":", &f[0][0], 512, 8);
        check(n == 3 && strcmp(f[0], "a") == 0 && strcmp(f[1], "b") == 0 &&
              strcmp(f[2], "c") == 0, "ifs-colon");
        n = shc_split_ifs("a::b", ":", &f[0][0], 512, 8);
        check(n == 3 && strcmp(f[0], "a") == 0 && strcmp(f[1], "") == 0 &&
              strcmp(f[2], "b") == 0, "ifs-empty-field");
        n = shc_split_ifs(":a:", ":", &f[0][0], 512, 8);
        check(n == 3 && strcmp(f[0], "") == 0 && strcmp(f[1], "a") == 0 &&
              strcmp(f[2], "") == 0, "ifs-edges");
        n = shc_split_ifs("  a  b ", " \t\n", &f[0][0], 512, 8);
        check(n == 2 && strcmp(f[0], "a") == 0 && strcmp(f[1], "b") == 0,
              "ifs-ws-collapse");
        n = shc_split_ifs("a b", "", &f[0][0], 512, 8);
        check(n == 1 && strcmp(f[0], "a b") == 0, "ifs-empty-no-split");
    }

    if (failures == 0) {
        printf("sh_core_test: %d checks, 0 failures\n", checks);
        return 0;
    }
    printf("sh_core_test: %d checks, %d failures\n", checks, failures);
    return 1;
}
