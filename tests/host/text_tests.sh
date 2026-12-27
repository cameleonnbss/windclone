#!/bin/sh
# Host functional tests for sed, grep and awk (0.1.595).
# Usage: tests/host/text_tests.sh [build-dir]
# The three binaries are compiled for the host with -DWC_HOST against the
# POSIX syscall shim tests/host/wc_host.c and launcher tests/host/sh_host.c.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
SED="$B/sed_host_bin"
GREP="$B/grep_host_bin"
AWK="$B/awk_host_bin"
TMP=${TMPDIR:-/tmp}/wc_text_tests_$$
mkdir -p "$TMP" || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0

# run <name> <expected-status> <expected-stdout> <command...>
run() {
    name=$1; est=$2; eout=$3; shift 3
    out=$("$@" </dev/null 2>"$TMP/err")
    st=$?
    if [ "$st" != "$est" ] || [ "$out" != "$eout" ]; then
        fail=$((fail + 1))
        echo "FAIL $name: status=$st (want $est)"
        echo "  got : $(printf '%s' "$out" | tr '\n' '|')"
        echo "  want: $(printf '%s' "$eout" | tr '\n' '|')"
        sed 's/^/  err : /' "$TMP/err" 2>/dev/null || true
    else
        pass=$((pass + 1))
    fi
}

printf 'foo bar\n' > "$TMP/s1"
printf 'foo foo\n' > "$TMP/s2"
printf 'keep\ndrop me\nend\n' > "$TMP/s3"
printf 'a\nb\nc\nd\ne\n' > "$TMP/s4"
printf 'X Y\n' > "$TMP/s5"
printf 'Apple\nbanana\ncherry\napricot\n' > "$TMP/g1"
printf 'a.p line\nxyz\n' > "$TMP/g2"
mkdir -p "$TMP/d/sub"
printf 'needle here\n' > "$TMP/d/a.txt"
printf 'nothing\n' > "$TMP/d/b.txt"
printf 'needle deep\n' > "$TMP/d/sub/c.txt"
printf 'one 1\ntwo 2\nthree 3\n' > "$TMP/a1"
printf 'a:b:c\nd:e:f\n' > "$TMP/a2"
printf 'start\nmid\nend\nafter\n' > "$TMP/a3"
printf 'hello world\n' > "$TMP/a4"
printf 'alpha\nbeta\ngamma\ndelta\n' > "$TMP/a5"

# ---- sed ----
run sed_sub '0' 'bar bar' "$SED" 's/foo/bar/' "$TMP/s1"
run sed_g '0' 'bar bar' "$SED" 's/foo/bar/g' "$TMP/s1"
run sed_backref '0' 'bar:foo' "$SED" -e 's/\(foo\) \(bar\)/\2:\1/' "$TMP/s1"
run sed_global2 '0' 'fOO bar' "$SED" -e 's/o/O/g' "$TMP/s1"
run sed_n_p '0' 'drop me' "$SED" -n '/drop/p' "$TMP/s3"
run sed_d '0' 'keep
end' "$SED" '/drop/d' "$TMP/s3"
run sed_addr '0' 'a' "$SED" -n '1p' "$TMP/s4"
run sed_range '0' 'b
c
d' "$SED" -n '/b/,/d/p' "$TMP/s4"
run sed_range_d '0' 'a
e' "$SED" '/b/,/d/d' "$TMP/s4"
run sed_ere '0' 'Y X' "$SED" -E 's/(X) (Y)/\2 \1/' "$TMP/s5"
run sed_ere2 '0' 'X=Y' "$SED" -E 's/(X) (Y)/\1=\2/' "$TMP/s5"
cp "$TMP/s4" "$TMP/s6"
"$SED" -i 's/b/B/' "$TMP/s6" </dev/null 2>"$TMP/err"
st=$?
got=$(cat "$TMP/s6")
if [ "$st" = 0 ] && [ "$got" = "a
B
c
d
e" ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL sed_inplace: status=$st got=[$got]"
    cat "$TMP/err"
fi

# ---- grep ----
run grep_plain '0' 'apricot' "$GREP" '^a' "$TMP/g1"
run grep_i '0' 'Apple
apricot' "$GREP" -i '^a' "$TMP/g1"
run grep_i2 '0' 'Apple
apricot' "$GREP" -i 'ap' "$TMP/g1"
run grep_v '0' 'Apple
banana
cherry' "$GREP" -v '^a' "$TMP/g1"
run grep_v_i '0' 'banana
cherry' "$GREP" -v -i '^a' "$TMP/g1"
run grep_n '0' '2:banana' "$GREP" -n 'banana' "$TMP/g1"
run grep_c '0' '2' "$GREP" -c -i '^a' "$TMP/g1"
run grep_l '0' "$TMP/g1" "$GREP" -l 'banana' "$TMP/g1"
run grep_alt '0' 'Apple
banana' "$GREP" -E '^Apple|^banana' "$TMP/g1"
run grep_anchor '0' 'banana' "$GREP" 'ana$' "$TMP/g1"
run grep_F '1' '' "$GREP" -F 'a.p' "$TMP/g1"
run grep_F2 '0' 'a.p line' "$GREP" -F 'a.p' "$TMP/g2"
run grep_r '0' "$TMP/d/a.txt:needle here
$TMP/d/sub/c.txt:needle deep" "$GREP" -r 'needle' "$TMP/d"
run grep_rl '0' "$TMP/d/a.txt
$TMP/d/sub/c.txt" "$GREP" -r -l 'needle' "$TMP/d"
run grep_rc '1' '' "$GREP" -r 'notfoundzzz' "$TMP/d"

# ---- awk ----
run awk_print '0' 'one 1
two 2
three 3' "$AWK" '{ print }' "$TMP/a1"
run awk_fields '0' '1:one
2:two
3:three' "$AWK" '{ print NR ":" $1 }' "$TMP/a1"
run awk_nf '0' '2|2|2|' "$AWK" '{ printf "%d|", NF } END { print "" }' "$TMP/a1"
run awk_F '0' 'b
e' "$AWK" -F: '{ print $2 }' "$TMP/a2"
run awk_BEGIN_END '0' 'sum=6
total=3' "$AWK" 'BEGIN { FS=" " } { s += $2 } END { print "sum=" s; print "total=" NR }' "$TMP/a1"
run awk_pattern '0' 'two 2' "$AWK" '/^two/ { print $1, $2 }' "$TMP/a1"
run awk_expr '0' 'big' "$AWK" 'NR == 3 { print "big" }' "$TMP/a1"
run awk_vars '0' 'x=5 y=7' "$AWK" -v x=5 'BEGIN { y = x + 2; print "x=" x, "y=" y }'
run awk_printf '0' 'alpha 3' "$AWK" 'BEGIN { printf "%s %d\n", "alpha", 3 }'
run awk_range '0' 'start
mid
end' "$AWK" '/start/,/end/ { print }' "$TMP/a3"
run awk_sum '0' '12345' "$AWK" 'BEGIN { printf "%s", "12345" }'
run awk_gsub '0' 'halla warld' "$AWK" '{ gsub(/o/, "a"); gsub(/e/, "a"); print }' "$TMP/a4"
run awk_toupper '0' 'ALPHA BETA GAMMA DELTA ' "$AWK" '{ printf "%s ", toupper($0) }' "$TMP/a5"

echo "text host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
