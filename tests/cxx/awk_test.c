/* WindClone — host test for the /bin/awk language engine (awk_core.h).
 *
 * Runs the full engine on the build machine: same parser, evaluator,
 * regex bridge (uregex.h), fields, arrays and builtins the ring-3 tool uses.
 * Build with `make test-cxx` or directly:
 *   gcc -O2 -Wall -Wextra -Werror -Isrc/kernel -Isrc/user \
 *       -o build/awk_host_test tests/cxx/awk_test.c
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "awk_core.h"

static struct aw_engine eng;
static char outbuf[32768];
static int outlen;
static int checks;
static int failures;

static void collect(void *ctx, const char *s, int len)
{
    (void)ctx;
    for (int i = 0; i < len; i++) {
        if (outlen < (int)sizeof outbuf - 1)
            outbuf[outlen++] = s[i];
    }
    outbuf[outlen] = '\0';
}

static void fail_msg(const char *name, const char *detail)
{
    failures++;
    printf("FAIL %s: %s\n", name, detail);
}

/* Run a program against newline-separated input.  Returns 0 on success. */
static int run_awk(const char *program, const char *input, const char *expect,
                   int expect_code, const char *name)
{
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    if (aw_parse(&eng, program) < 0) {
        printf("FAIL %s: parse error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (aw_run_begin(&eng) < 0) {
        printf("FAIL %s: BEGIN error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (!eng.exiting && input != NULL) {
        char line[AW_LINE];
        const char *p = input;
        int first = 1;
        while (*p != '\0' && !eng.exiting) {
            const char *nl = p;
            while (*nl != '\0' && *nl != '\n')
                nl++;
            int len = (int)(nl - p);
            if (len >= (int)sizeof line)
                len = (int)sizeof line - 1;
            memcpy(line, p, (size_t)len);
            line[len] = '\0';
            if (aw_run_record(&eng, line, "test", first) < 0) {
                printf("FAIL %s: runtime error: %s\n", name, eng.err);
                failures++;
                return -1;
            }
            first = 0;
            if (*nl == '\0')
                break;
            p = nl + 1;
        }
    }
    if (aw_run_end(&eng) < 0) {
        printf("FAIL %s: END error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (strcmp(outbuf, expect) != 0) {
        printf("FAIL %s: output mismatch\n  expected: %s\n  got:      %s\n",
               name, expect, outbuf);
        failures++;
        return -1;
    }
    if (eng.exit_code != expect_code) {
        printf("FAIL %s: exit code %d, expected %d\n", name, eng.exit_code,
               expect_code);
        failures++;
        return -1;
    }
    return 0;
}

/* Run a program under an explicit character-type locale (0.1.668). */
static int run_awk_loc(const char *locale, const char *program,
                       const char *input, const char *expect,
                       const char *name)
{
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    aw_set_locale(&eng, locale);
    if (aw_parse(&eng, program) < 0) {
        printf("FAIL %s: parse error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (aw_run_begin(&eng) < 0) {
        printf("FAIL %s: BEGIN error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (!eng.exiting && input != NULL) {
        char line[AW_LINE];
        const char *p = input;
        int first = 1;
        while (*p != '\0' && !eng.exiting) {
            const char *nl = p;
            while (*nl != '\0' && *nl != '\n')
                nl++;
            int len = (int)(nl - p);
            if (len >= (int)sizeof line)
                len = (int)sizeof line - 1;
            memcpy(line, p, (size_t)len);
            line[len] = '\0';
            if (aw_run_record(&eng, line, "test", first) < 0) {
                printf("FAIL %s: runtime error: %s\n", name, eng.err);
                failures++;
                return -1;
            }
            first = 0;
            if (*nl == '\0')
                break;
            p = nl + 1;
        }
    }
    if (aw_run_end(&eng) < 0) {
        printf("FAIL %s: END error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (strcmp(outbuf, expect) != 0) {
        printf("FAIL %s: output mismatch\n  expected: %s\n  got:      %s\n",
               name, expect, outbuf);
        failures++;
        return -1;
    }
    return 0;
}

/* Mock callbacks for system(cmd) and "cmd" | getline (0.1.871). */
static char mock_sys_cmd[128];
static int mock_sys_calls;
static int mock_sys_status;
static char mock_close_cmd[128];
static int mock_close_calls;
static int mock_close_status;
static const char *mock_pipe_lines[4];
static int mock_pipe_count;
static int mock_pipe_pos;
static char mock_pipe_cmd[128];

static int mock_system_cb(void *ctx, const char *cmd)
{
    (void)ctx;
    mock_sys_calls++;
    strncpy(mock_sys_cmd, cmd, sizeof mock_sys_cmd - 1);
    mock_sys_cmd[sizeof mock_sys_cmd - 1] = '\0';
    return mock_sys_status;
}

static int mock_pipe_cb(void *ctx, const char *cmd, char *buf, int cap)
{
    (void)ctx;
    strncpy(mock_pipe_cmd, cmd, sizeof mock_pipe_cmd - 1);
    mock_pipe_cmd[sizeof mock_pipe_cmd - 1] = '\0';
    if (mock_pipe_pos >= mock_pipe_count)
        return 0;
    const char *l = mock_pipe_lines[mock_pipe_pos++];
    int n = (int)strlen(l);
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, l, (size_t)n);
    buf[n] = '\0';
    return 1;
}

static int mock_close_cb(void *ctx, const char *cmd)
{
    (void)ctx;
    mock_close_calls++;
    strncpy(mock_close_cmd, cmd, sizeof mock_close_cmd - 1);
    mock_close_cmd[sizeof mock_close_cmd - 1] = '\0';
    return mock_close_status;
}

static void mock_reset(void)
{
    mock_sys_cmd[0] = '\0';
    mock_sys_calls = 0;
    mock_sys_status = 0;
    mock_close_cmd[0] = '\0';
    mock_close_calls = 0;
    mock_close_status = 0;
    mock_pipe_cmd[0] = '\0';
    mock_pipe_count = 0;
    mock_pipe_pos = 0;
}

static int run_awk_mock(const char *program, const char *expect,
                        const char *name)
{
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    eng.system_fn = mock_system_cb;
    eng.system_ctx = NULL;
    eng.pipe_getline_fn = mock_pipe_cb;
    eng.pipe_ctx = NULL;
    eng.close_fn = mock_close_cb;
    if (aw_parse(&eng, program) < 0) {
        printf("FAIL %s: parse error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (aw_run_begin(&eng) < 0) {
        printf("FAIL %s: runtime error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (aw_run_end(&eng) < 0) {
        printf("FAIL %s: runtime error: %s\n", name, eng.err);
        failures++;
        return -1;
    }
    if (strcmp(outbuf, expect) != 0) {
        printf("FAIL %s: output mismatch\n  expected: %s\n  got:      %s\n",
               name, expect, outbuf);
        failures++;
        return -1;
    }
    return 0;
}

static void check_fail(const char *program, const char *input,
                       const char *name)
{
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    if (aw_parse(&eng, program) < 0) {
        return;                  /* parse error is the expected outcome */
    }
    if (aw_run_begin(&eng) < 0)
        return;
    if (!eng.exiting && input != NULL) {
        if (aw_run_record(&eng, input, "test", 1) < 0)
            return;
    }
    if (aw_run_end(&eng) < 0)
        return;
    fail_msg(name, "expected an error but the program succeeded");
}

int main(void)
{
    /* Fields, default print, patterns. */
    run_awk("{ print $2, $1 }", "a b c\n", "b a\n", 0, "fields");
    run_awk("/foo/", "foo bar\nbaz\nfoo\n", "foo bar\nfoo\n", 0,
            "regex-pattern");
    run_awk("/^[a-z]+$/ { print $0 }", "abc\n123\nxyz\n", "abc\nxyz\n", 0,
            "regex-anchors-class");
    run_awk("$1 ~ /^ab+c$/ { print NR, $0 }", "abc\nac\nabbbc\n", "1 abc\n3 abbbc\n",
            0, "match-operator");
    run_awk("$1 !~ /^x/ { print $1 }", "x1\ny2\nx3\nz4\n", "y2\nz4\n", 0,
            "not-match-operator");

    /* BEGIN, END, NR, NF, accumulators. */
    run_awk("BEGIN { print \"start\" } { total += NF } END { print total, NR }",
            "a b\nc\n", "start\n3 2\n", 0, "begin-end-nr-nf");

    /* FS, OFS, ORS, field assignment and NF assignment. */
    run_awk("BEGIN { FS=\":\"; OFS=\"-\" } { print $1, $2 }", "x:y\n",
            "x-y\n", 0, "fs-ofs");
    run_awk("BEGIN { ORS=\"|\" } { print $1 }", "a b\nc d\n", "a|c|", 0,
            "ors");
    run_awk("{ $2 = \"Z\"; print $0; print NF }", "a b c\n", "a Z c\n3\n", 0,
            "assign-field");
    run_awk("{ NF = 2; print; print NF }", "a b c\n", "a b\n2\n", 0,
            "assign-nf");
    run_awk("{ $0 = \"x y\"; print NF, $2 }", "a b c\n", "2 y\n", 0,
            "assign-record");
    run_awk("BEGIN { $0 = \"p q\"; print $1, NF }", NULL, "p 2\n", 0,
            "assign-record-begin");

    /* Arithmetic, comparisons, concatenation, ternary, increments. */
    run_awk("{ print $1 + $2 * 3, $1 / 2, $1 % 3, ($1 > $2) }", "7 4\n",
            "19 3 1 1\n", 0, "arithmetic");
    run_awk("{ print $1 + 1, $1 - 2, -$2, !$2, ($2 && $3), ($2 || $3) }",
            "5 0 1\n", "6 3 0 1 0 1\n", 0, "unary-logic");
    run_awk("{ x = $1 $2; print x, (x ~ /^ab/ ? \"yes\" : \"no\") }",
            "a b\n", "ab yes\n", 0, "concat-ternary");
    run_awk("{ a = $1; b = $2; print (a < b), (a < 5), (a == 10), ($1 \"x\" < \"2x\") }",
            "10 9\n", "0 0 1 1\n", 0, "numeric-vs-string-compare");
    run_awk("{ i = 1; print i++, i, ++i, i--, i }", "x\n",
            "1 2 3 3 2\n", 0, "increments");
    run_awk("{ x = 5; x += 2; x *= 3; x -= 1; x /= 4; x %= 4; print x }",
            "x\n", "1\n", 0, "compound-assignment");

    /* Control flow. */
    run_awk("{ i=0; while (i < 5) { i++; if (i == 2) continue; if (i == 4) break; s = s i } print s }",
            "x\n", "13\n", 0, "while-break-continue");
    run_awk("BEGIN { s=0; for (i=1; i<=10; i++) s+=i; print s }", NULL,
            "55\n", 0, "for-loop");
    run_awk("BEGIN { for (i=0; i<5; i++) { if (i==1) continue; if (i==4) break; print i } }",
            NULL, "0\n2\n3\n", 0, "for-break-continue");
    run_awk("{ if ($1 > 2) { print \"big\" } else if ($1 == 2) { print \"two\" } else { print \"small\" } }",
            "3\n2\n1\n", "big\ntwo\nsmall\n", 0, "if-else");
    run_awk("{ if ($1 > 2) print \"big\"; else print \"small\" }", "3\n1\n",
            "big\nsmall\n", 0, "if-else-single");
    run_awk("NR == 2 { next } NR == 3 { exit 3 } { print NR, $0 } END { print \"end\" }",
            "a\nb\nc\nd\n", "1 a\nend\n", 3, "next-exit");

    /* Arrays, split, for-in, in, delete. */
    run_awk("BEGIN { n=split(\"a:b:c\", A, \":\"); for (i=1; i<=n; i++) print i, A[i]; print (\"2\" in A), (\"b\" in A); delete A[\"2\"]; print (\"2\" in A), n }",
            NULL, "1 a\n2 b\n3 c\n1 0\n0 3\n", 0, "split-array");
    run_awk("BEGIN { B[\"x\"]=1; B[\"y\"]=2; cnt=0; for (k in B) cnt++; print cnt, B[\"x\"] + B[\"y\"]; delete B; print (\"x\" in B) }",
            NULL, "2 3\n0\n", 0, "for-in-delete");
    run_awk("{ count[$1]++ } END { for (w in count) print w, count[w] }",
            "b\na\nb\n", "b 2\na 1\n", 0, "associative-count");
    run_awk("{ A[$1] = $2 } END { print A[\"k\"] }", "k v\n", "v\n", 0,
            "array-assign");
    run_awk("BEGIN { split(\"  one   two three \", W); print W[1], W[3] }",
            NULL, "one three\n", 0, "split-whitespace");

    /* printf, sprintf, format flags. */
    run_awk("{ printf \"%-4s|%04d|%x|%X|%c|%s|%%\\n\", $1, $2, $2, $2, 65, sprintf(\"[%d]\", $2) }",
            "hi 42\n", "hi  |0042|2a|2A|A|[42]|%\n", 0, "printf-sprintf");
    run_awk("{ printf \"(%d)(%+d)(%s)(%.2s)(%o)\\n\", -7, 7, \"text\", \"abcdef\", 8 }",
            "x\n", "(-7)(+7)(text)(ab)(10)\n", 0, "printf-flags");

    /* String and numeric builtins. */
    run_awk("BEGIN { print length(\"hello\"), substr(\"abcdef\", 2, 3), substr(\"abcdef\", 4), index(\"hello\", \"ll\"), tolower(\"AbC\"), toupper(\"xY\"), int(\"12abc\"), int(\"-7\") }",
            NULL, "5 bcd def 3 abc XY 12 -7\n", 0, "builtins");
    run_awk("{ print length }", "abcd\n", "4\n", 0, "length-no-parens");
    run_awk("BEGIN { print index(\"hello\", \"zz\"), index(\"hello\", \"\") }",
            NULL, "0 1\n", 0, "index-missing");

    /* sub, gsub, match, RSTART/RLENGTH. */
    run_awk("{ n = gsub(/o/, \"0\"); print n, $0; sub(/l+/, \"L\", $1); print $1; match($0, /0+/); print RSTART, RLENGTH }",
            "hello world\n", "2 hell0 w0rld\nheL0\n4 1\n", 0,
            "sub-gsub-match");
    run_awk("{ gsub(/[0-9]+/, \"<&>\"); print }", "a12b3\n", "a<12>b<3>\n",
            0, "gsub-ampersand");
    run_awk("{ n = sub(/z/, \"y\"); print n, $0 }", "abc\n", "0 abc\n", 0,
            "sub-no-match");
    run_awk("{ sub(/b(c)/, \"[\\\\1]\", $0); print }", "abcd\n", "a[c]d\n", 0,
            "sub-backref");

    /* -v style variable injection before BEGIN. */
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    aw_set_var_api(&eng, "x", "41");
    if (aw_parse(&eng, "BEGIN { print x + 1 }") < 0 ||
        aw_run_begin(&eng) < 0 || aw_run_end(&eng) < 0) {
        fail_msg("var-injection", "unexpected error");
    } else if (strcmp(outbuf, "42\n") != 0) {
        fail_msg("var-injection", outbuf);
    }

    /* FILENAME and FNR reset per requested file. */
    checks++;
    outlen = 0;
    outbuf[0] = '\0';
    aw_init(&eng, collect, NULL);
    if (aw_parse(&eng, "{ print FILENAME, FNR, NR }") < 0 ||
        aw_run_begin(&eng) < 0 ||
        aw_run_record(&eng, "a", "one", 1) < 0 ||
        aw_run_record(&eng, "b", "one", 0) < 0 ||
        aw_run_record(&eng, "c", "two", 1) < 0 ||
        aw_run_end(&eng) < 0) {
        fail_msg("filename-fnr", "unexpected error");
    } else if (strcmp(outbuf, "one 1 1\none 2 2\ntwo 1 3\n") != 0) {
        fail_msg("filename-fnr", outbuf);
    }

    /* Range patterns pat1,pat2 (0.1.595). */
    run_awk("/start/,/end/ { print NR \":\" $0 }", "a\nstart\nmid\nend\nz\n", "2:start\n3:mid\n4:end\n", 0, "range-basic");
    run_awk("NR == 2, NR == 4 { print $1 }", "a b\nc d\ne f\ng h\n", "c\ne\ng\n", 0, "range-two");
    run_awk("/x/,/y/ { print }", "y\nx\ny\nq\n", "x\ny\n", 0, "range-same-record-end");
    run_awk("/start/,/end/ { print }", "before\nstart\nend\nstart\nafter\n", "start\nend\nstart\nafter\n", 0, "range-restart");

    /* Locale support (0.1.668): UTF-8 character semantics for fr_FR/en_US,
     * legacy byte semantics for C. */
    run_awk_loc("fr_FR.UTF-8", "{ printf \"%d|\", length($0) } END { print \"\" }",
                "caf\xC3\xA9\ncote\n\xC3\x89" "cole\n", "4|4|5|\n", "utf8-length");
    run_awk_loc("en_US.UTF-8",
                "{ print length($0), substr($0, 4, 1), index($0, \"f\"), toupper($0) }",
                "caf\xC3\xA9\n", "4 \xC3\xA9 3 CAF\xC3\x89\n", "utf8-substr-index-upper");
    run_awk_loc("fr_FR.UTF-8", "{ print tolower($0) }",
                "\xC3\x89" "COLE \xC5\x92UVRE\n", "\xC3\xA9" "cole \xC5\x93uvre\n",
                "utf8-tolower-oe");
    run_awk_loc("fr_FR.UTF-8", "{ print length($0) }", "caf\xC3\xA9\n", "4\n",
                "utf8-length-cafe");
    run_awk_loc("C", "{ print length($0), substr($0, 4, 1) }",
                "caf\xC3\xA9\n", "5 \xC3\n", "C-stays-byte-based");
    run_awk_loc("fr_FR.UTF-8", "{ printf \"%d|%s|%s|\\n\", NF, $1, $2 }",
                "caf\xC3\xA9\n", "1|caf\xC3\xA9||\n", "utf8-fs-default-space");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { FS=\"\xC3\xA9\" } { print NF, $1, $2, $3 }",
                "a\xC3\xA9" "b\xC3\xA9" "c\n", "3 a b c\n", "utf8-fs-accented-sep");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { FS=\"\" } { printf \"%d|%s|%s|\\n\", NF, $4, $5 }",
                "caf\xC3\xA9\n", "4|\xC3\xA9||\n", "utf8-fs-empty-codepoints");
    run_awk_loc("C", "BEGIN { FS=\"\" } { print NF }", "caf\xC3\xA9\n", "5\n",
                "C-fs-empty-bytes");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { n=split(\"a\xC3\xA9" "b\xC3\xA9" "c\", p, \"\xC3\xA9\"); print n, p[1], p[2], p[3] }",
                NULL, "3 a b c\n", "utf8-split-accented");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { FS=\" \" } { printf \"%d|%s|%s|\\n\", NF, $1, $2 }",
                "a\xC2\xA0" "b c\n", "3|a|b|\n", "utf8-fs-unicode-space");
    run_awk_loc("C",
                "BEGIN { FS=\" \" } { printf \"%d|%s|\\n\", NF, $1 }",
                "a\xC2\xA0" "b\n", "1|a\xC2\xA0" "b|\n", "C-fs-ascii-space-only");
    run_awk_loc("fr_FR.UTF-8", "{ gsub(/./, \"X\"); print }",
                "caf\xC3\xA9\n", "XXXX\n", "utf8-regex-dot");
    run_awk_loc("fr_FR.UTF-8",
                "{ gsub(/[\xC3\xA0-\xC3\xBF]/, \"A\"); print }",
                "caf\xC3\xA9\n", "cafA\n", "utf8-regex-range");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { print match(\"caf\xC3\xA9\", /f./), RSTART, RLENGTH }",
                NULL, "3 3 2\n", "utf8-match-positions");
    run_awk_loc("C",
                "BEGIN { print match(\"caf\xC3\xA9\", /f./), RSTART, RLENGTH }",
                NULL, "3 3 2\n", "C-match-byte-dot");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { print (\"cote\" < \"c\xC3\xB4t\xC3\xA9\"), (\"c\xC3\xB4t\xC3\xA9\" < \"cote2\"), (\"\xC3\x89" "cole\" < \"fable\") }",
                NULL, "1 1 1\n", "fr-collation-compare");
    run_awk_loc("en_US.UTF-8",
                "BEGIN { print (\"\xC3\x89" "cole\" < \"fable\") }",
                NULL, "0\n", "en-decimal-byte-order");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { a[\"cote\"]=1; a[\"c\xC3\xB4t\xC3\xA9\"]=1; a[\"cote2\"]=1; s=\"\"; for (k in a) s = s k \" \"; print s }",
                NULL, "cote c\xC3\xB4t\xC3\xA9 cote2 \n", "fr-forin-sorted");
    run_awk_loc("fr_FR.UTF-8",
                "BEGIN { print (\"cote\" == \"c\xC3\xB4t\xC3\xA9\") }",
                NULL, "0\n", "fr-equality-stays-exact");

    /* 0.1.723: raised limits, regex/multi-char FS, power, user functions. */
    run_awk("BEGIN { FS=\"::\" } { print NF, $2 }", "a::b::c\n", "3 b\n", 0,
            "fs-multichar");
    run_awk("BEGIN { FS=\"[,;]+\" } { for (i=1; i<=NF; i++) print i, $i }",
            "a1,b;c\n", "1 a1\n2 b\n3 c\n", 0, "fs-regex-class");
    run_awk("BEGIN { FS=\"[ ]+\" } { print NF, $2 }", "x   y  z\n",
            "3 y\n", 0, "fs-regex-space");
    run_awk("BEGIN { n=split(\"p::q::r\", a, \"::\"); print n, a[3] }", NULL,
            "3 r\n", 0, "split-multichar");
    run_awk("BEGIN { print 2^10, 2**3, 2^3^2, 5^0, (-1)^3 }", NULL,
            "1024 8 512 1 -1\n", 0, "power");
    run_awk("function fact(n) { if (n <= 1) return 1; return n * fact(n - 1) }"
            " BEGIN { print fact(6) }", NULL, "720\n", 0, "function-recursion");
    run_awk("function fib(n) { if (n < 2) return n; return fib(n-1) + fib(n-2) }"
            " BEGIN { print fib(10) }", NULL, "55\n", 0, "function-fib");
    run_awk("function add(a, b, tmp) { tmp = a + b; return tmp }"
            " BEGIN { tmp = 99; print add(2, 3), tmp }", NULL, "5 99\n", 0,
            "function-local-param");
    run_awk("BEGIN { print twice(21) } function twice(x) { return x * 2 }",
            NULL, "42\n", 0, "function-defined-after-use");
    run_awk("function inner(x) { return x + 1 }"
            " function outer(x) { return inner(x) * 2 }"
            " BEGIN { print outer(4) }", NULL, "10\n", 0, "function-nested");
    run_awk("function noret(x) { x = 5 } BEGIN { print \"[\" noret(1) \"]\" }",
            NULL, "[]\n", 0, "function-no-return");
    run_awk("function skip() { next } { if ($0 == \"y\") skip(); print $0 }",
            "x\ny\nz\n", "x\nz\n", 0, "function-next");
    run_awk("function bail() { exit 3 } { bail(); print $0 } END { print \"end\" }",
            "a\nb\n", "end\n", 3, "function-exit");
    run_awk("{ $4 = \"d\"; print NF, $0; NF = 2; print NF, $0 }", "a b\n",
            "4 a b  d\n2 a b\n", 0, "field-assign-grow-nf");
    run_awk("{ $0 = \"x y z\"; print NF, $2 }", "a:b\n", "3 y\n", 0,
            "field-assign-zero");
    run_awk("BEGIN { for (i=1; i<=120; i++) a[i] = i;"
            " delete a[60]; n=0; for (k in a) n++; print n, a[120] }",
            NULL, "119 120\n", 0, "array-120-delete");
    {
        static char big[1602];
        for (int i = 0; i < 1600; i++)
            big[i] = 'a';
        big[1600] = '\n';
        big[1601] = '\0';
        run_awk("{ print length($0), substr($0, 1598, 3) }", big,
                "1600 aaa\n", 0, "long-line-1600");
    }
    {
        static char many[1024];
        int o = 0;
        for (int i = 1; i <= 120; i++) {
            char num[8];
            int nl = 0, v = i;
            while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
            while (nl > 0)
                many[o++] = num[--nl];
            many[o++] = ' ';
        }
        many[o - 1] = '\n';
        many[o] = '\0';
        run_awk("{ print NF, $120, $1 }", many, "120 120 1\n", 0,
                "fields-120");
    }
    run_awk("BEGIN { s=\"\"; for (i=1; i<=400; i++) s = s \"x\"; print length(s) }",
            NULL, "400\n", 0, "string-400");
    run_awk("BEGIN { n=0; do { n++; s = s n } while (n < 3); print s }",
            NULL, "123\n", 0, "do-while");
    run_awk("BEGIN { n=0; do { n++; if (n == 2) continue; s = s n } while (n < 4); print s }",
            NULL, "134\n", 0, "do-while-continue");
    run_awk("BEGIN { n=0; do { n++; if (n == 2) break } while (1); print n }",
            NULL, "2\n", 0, "do-while-break");
    run_awk("BEGIN { a[1]=1; a[2]=2; a[1]=3; print length(a), length(\"hello\") }",
            NULL, "2 5\n", 0, "length-array");
    run_awk("BEGIN { print (3 > 2), (2 > 1), 2 < 3 }",
            NULL, "1 1 1\n", 0, "print-paren-compare");

    /* system(cmd) builtin and command pipes "cmd" | getline (0.1.871). */
    mock_reset();
    mock_sys_status = 7;
    run_awk_mock("BEGIN { print system(\"exit 7\") }", "7\n",
                 "awk-system-status");
    if (mock_sys_calls != 1 || strcmp(mock_sys_cmd, "exit 7") != 0)
        fail_msg("awk-system-command", "callback got wrong command or count");
    mock_reset();
    mock_pipe_lines[0] = "alpha";
    mock_pipe_lines[1] = "beta";
    mock_pipe_count = 2;
    run_awk_mock("BEGIN { while ((\"gen\" | getline x) > 0) print \"[\" x \"]\";"
                 " print NR }", "[alpha]\n[beta]\n2\n",
                 "awk-pipe-getline-var");
    if (strcmp(mock_pipe_cmd, "gen") != 0)
        fail_msg("awk-pipe-command", "callback got wrong command");
    mock_reset();
    mock_pipe_lines[0] = "one two three";
    mock_pipe_count = 1;
    run_awk_mock("BEGIN { \"gen\" | getline; print NR, NF, $2, $0 }",
                 "1 3 two one two three\n", "awk-pipe-getline-record");
    mock_reset();
    mock_pipe_lines[0] = "only";
    mock_pipe_count = 1;
    run_awk_mock("BEGIN { \"gen\" | getline x; print x;"
                 " r = (\"gen\" | getline y); print r, y }",
                 "only\n0 \n", "awk-pipe-getline-eof");
    mock_reset();
    mock_pipe_lines[0] = "z";
    mock_pipe_count = 1;
    mock_close_status = 42;
    run_awk_mock("BEGIN { \"gen\" | getline x; print close(\"gen\") }",
                 "42\n", "awk-pipe-close");
    if (mock_close_calls != 1 || strcmp(mock_close_cmd, "gen") != 0)
        fail_msg("awk-pipe-close-callback", "close callback not called right");
    mock_reset();
    run_awk_mock("BEGIN { x = (\"a\" \"b\" | getline v); print x, v }",
                 "0 \n", "awk-pipe-getline-concat");

    /* Error paths: syntax errors and runtime errors must fail cleanly. */
    check_fail("BEGIN { return 1 }", NULL, "return-outside-function");
    check_fail("function f(n) { return f(n+1) } BEGIN { f(1) }", NULL,
               "function-recursion-limit");
    check_fail("function f(a,b,c,d,e,g,h,i,j) { return a } BEGIN { f(1) }",
               NULL, "function-too-many-params");

    check_fail("BEGIN { print \"unterminated }", NULL, "parse-unterminated");
    check_fail("BEGIN { x = 1 / 0 }", NULL, "divide-by-zero");
    check_fail("BEGIN { print nosuchfunc(1) }", NULL, "unknown-function");
    check_fail("BEGIN { printf \"%f\\n\", 1 }", NULL, "printf-unsupported");
    check_fail("BEGIN { x = }", NULL, "parse-missing-expression");

    if (failures == 0) {
        printf("awk_host_test: %d checks, 0 failures\n", checks);
        return 0;
    }
    printf("awk_host_test: %d checks, %d failures\n", checks, failures);
    return 1;
}
