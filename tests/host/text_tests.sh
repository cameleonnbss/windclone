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

# ---- locales in sed/grep/awk (0.1.668) ----
# LC_ALL=fr_FR.UTF-8/en_US.UTF-8 selects UTF-8 mode; LC_ALL=C keeps the
# legacy byte behaviour.
printf 'caf\303\251\ncote\nc\303\264t\303\251\n\303\211cole\necole\nna\303\257ve\n' > "$TMP/u1"
printf 'a\303\251b\303\251c\n' > "$TMP/u2"
printf 'caf\303\251s\ncaf\303\251\n' > "$TMP/u3"
printf 'caf\303\251\n' > "$TMP/u4"

# grep: classes, ranges, dot, case, word, fixed, -o
run grep_utf8_alpha_fr '0' 'café
cote
côté
École
ecole
naïve' env LC_ALL=fr_FR.UTF-8 "$GREP" '^[[:alpha:]]*$' "$TMP/u1"
run grep_utf8_alpha_c '0' 'cote
ecole' env LC_ALL=C "$GREP" '^[[:alpha:]]*$' "$TMP/u1"
run grep_utf8_upper_fr '0' 'École' env LC_ALL=fr_FR.UTF-8 "$GREP" '^[[:upper:]]' "$TMP/u1"
run grep_utf8_upper_c '1' '' env LC_ALL=C "$GREP" '^[[:upper:]]' "$TMP/u1"
run grep_utf8_range_fr '0' 'café
côté
naïve' env LC_ALL=fr_FR.UTF-8 "$GREP" '[à-ÿ]' "$TMP/u1"
run grep_utf8_range_c '0' 'café
côté
École
naïve' env LC_ALL=C "$GREP" '[à-ÿ]' "$TMP/u1"
run grep_utf8_dot_fr '0' 'café' env LC_ALL=fr_FR.UTF-8 "$GREP" '^caf.$' "$TMP/u1"
run grep_utf8_dot_c '1' '' env LC_ALL=C "$GREP" '^caf.$' "$TMP/u1"
run grep_utf8_icase_fr '0' 'École' env LC_ALL=fr_FR.UTF-8 "$GREP" -i 'école' "$TMP/u1"
run grep_utf8_icase_fr2 '0' 'École' env LC_ALL=fr_FR.UTF-8 "$GREP" -i 'ÉCOLE' "$TMP/u1"
run grep_utf8_icase_c '1' '' env LC_ALL=C "$GREP" -i 'école' "$TMP/u1"
run grep_utf8_word_miss '1' '' env LC_ALL=fr_FR.UTF-8 "$GREP" -w 'caf' "$TMP/u1"
run grep_utf8_word_hit '0' 'café' env LC_ALL=fr_FR.UTF-8 "$GREP" -w 'café' "$TMP/u3"
run grep_utf8_F '0' 'côté' env LC_ALL=fr_FR.UTF-8 "$GREP" -F 'côté' "$TMP/u1"
run grep_utf8_Fi '0' 'côté' env LC_ALL=fr_FR.UTF-8 "$GREP" -F -i 'CÔTÉ' "$TMP/u1"
run grep_utf8_o '0' 'é
ô
é
ï' env LC_ALL=fr_FR.UTF-8 "$GREP" -o '[à-ÿ]' "$TMP/u1"
run grep_utf8_x '0' 'café' env LC_ALL=fr_FR.UTF-8 "$GREP" -x 'caf.' "$TMP/u1"

# sed: dot, classes, ranges, case, y///, addresses, backrefs
run sed_utf8_dot '0' 'XXXX' env LC_ALL=fr_FR.UTF-8 "$SED" 's/./X/g' "$TMP/u4"
run sed_utf8_dot_c '0' 'XXXXX' env LC_ALL=C "$SED" 's/./X/g' "$TMP/u4"
run sed_utf8_range '0' 'cafA' env LC_ALL=fr_FR.UTF-8 "$SED" 's/[à-ÿ]/A/g' "$TMP/u4"
run sed_utf8_class '0' '....' env LC_ALL=fr_FR.UTF-8 "$SED" 's/[[:alpha:]]/./g' "$TMP/u4"
run sed_utf8_class_c '0' '...é' env LC_ALL=C "$SED" 's/[[:alpha:]]/./g' "$TMP/u4"
run sed_utf8_icase '0' 'cafÉ' env LC_ALL=fr_FR.UTF-8 "$SED" 's/é/É/gI' "$TMP/u4"
run sed_utf8_icase2 '0' 'café
cote
côté
école
ecole
naïve' env LC_ALL=fr_FR.UTF-8 "$SED" 's/ÉCOLE/école/I' "$TMP/u1"
run sed_utf8_y '0' 'cafe' env LC_ALL=fr_FR.UTF-8 "$SED" 'y/éè/eE/' "$TMP/u4"
run sed_utf8_y_bad '2' '' env LC_ALL=fr_FR.UTF-8 "$SED" 'y/éé/e/' "$TMP/u4"
run sed_utf8_y_bad_c '2' '' env LC_ALL=C "$SED" 'y/éé/e/' "$TMP/u4"
run sed_utf8_upper '0' 'École' env LC_ALL=fr_FR.UTF-8 "$SED" -n '/^[[:upper:]]/p' "$TMP/u1"
run sed_utf8_class_addr '0' 'café
cote
côté
École
ecole
naïve' env LC_ALL=fr_FR.UTF-8 "$SED" -n '/^[[:alpha:]]*$/p' "$TMP/u1"
run sed_utf8_backref '0' 'écaf' env LC_ALL=fr_FR.UTF-8 "$SED" 's/\(...\)\(.\)/\2\1/' "$TMP/u4"

# awk: length/substr/index/case, FS, split, regex, match, collation, for-in
run awk_utf8_len '0' '4 4 4 5 5 5 ' env LC_ALL=fr_FR.UTF-8 "$AWK" '{ printf "%d ", length($0) }' "$TMP/u1"
run awk_utf8_chars '0' 'é 3 CAFÉ' env LC_ALL=fr_FR.UTF-8 "$AWK" '{ print substr($0,4,1), index($0,"f"), toupper($0) }' "$TMP/u4"
run awk_utf8_tolower '0' 'école œuvre' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { print tolower("ÉCOLE ŒUVRE") }'
run awk_utf8_fs '0' '3 b
a c' env LC_ALL=fr_FR.UTF-8 "$AWK" -F'é' '{ print NF, $2; if (NR == 1) print $1, $3 }' "$TMP/u2"
run awk_utf8_fs_empty '0' '4|é||' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { FS="" } { printf "%d|%s|%s|\n", NF, $4, $5 }' "$TMP/u4"
run awk_utf8_split '0' '3 a b c' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { n=split("aébéc", p, "é"); print n, p[1], p[2], p[3] }'
run awk_utf8_match '0' '3 3 2' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { print match("café", /f./), RSTART, RLENGTH }'
run awk_utf8_gsub '0' 'XXXX' env LC_ALL=fr_FR.UTF-8 "$AWK" '{ gsub(/./, "X"); print }' "$TMP/u4"
run awk_utf8_col_fr '0' '1 1 1' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { print ("cote" < "côté"), ("côté" < "cote2"), ("École" < "fable") }'
run awk_utf8_col_en '0' '1 0 0' env LC_ALL=en_US.UTF-8 "$AWK" 'BEGIN { print ("cote" < "côté"), ("côté" < "cote2"), ("École" < "fable") }'
run awk_utf8_col_c '0' '1 0 0' env LC_ALL=C "$AWK" 'BEGIN { print ("cote" < "côté"), ("côté" < "cote2"), ("École" < "fable") }'
run awk_utf8_forin '0' 'cote côté cote2 ' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { a["cote"]=1; a["côté"]=1; a["cote2"]=1; for (k in a) printf "%s ", k }'
run awk_C_len '0' '5' env LC_ALL=C "$AWK" '{ print length($0) }' "$TMP/u4"
run awk_C_fs_empty '0' '5' env LC_ALL=C "$AWK" 'BEGIN { FS="" } { print NF }' "$TMP/u4"
run awk_utf8_ctype '0' '4' env -u LC_ALL LC_CTYPE=fr_FR.UTF-8 LANG=C "$AWK" '{ print length($0) }' "$TMP/u4"

printf 'a\302\240b c\n' > "$TMP/u5"
run awk_utf8_nbsp '0' '3|a|b|' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { FS=" " } { printf "%d|%s|%s|\n", NF, $1, $2 }' "$TMP/u5"
run awk_C_nbsp '0' '2|a b|' env LC_ALL=C "$AWK" 'BEGIN { FS=" " } { printf "%d|%s|\n", NF, $1 }' "$TMP/u5"

echo "text host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
