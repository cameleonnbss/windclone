#!/bin/sh
# Host functional tests for sed, grep, awk, less and vi (0.1.734).
# Usage: tests/host/text_tests.sh [build-dir]
# The three binaries are compiled for the host with -DWC_HOST against the
# POSIX syscall shim tests/host/wc_host.c and launcher tests/host/sh_host.c.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
SED="$B/sed_host_bin"
GREP="$B/grep_host_bin"
AWK="$B/awk_host_bin"
LESS="$B/less_host_bin"
VI="$B/vi_host_bin"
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

# ---- awk 0.1.723 : champs multi-caracteres, fonctions, puissance ----
printf 'a::b::c\n' > "$TMP/a6"
printf 'a1,b;c\n' > "$TMP/a7"
printf 'a\tb\tc\n' > "$TMP/a8"
printf 'x\ny\nz\n' > "$TMP/a9"
run awk_fs_multichar '0' '3 b' "$AWK" -F'::' '{ print NF, $2 }' "$TMP/a6"
run awk_fs_regex '0' '1=a1 2=b 3=c ' "$AWK" -F'[,;]+' '{ for (i=1; i<=NF; i++) printf "%d=%s ", i, $i }' "$TMP/a7"
run awk_fs_tab '0' 'b' "$AWK" -F'\t' '{ print $2 }' "$TMP/a8"
run awk_function '0' '720 5 99' "$AWK" 'function fact(n) { if (n<=1) return 1; return n*fact(n-1) } function add(a,b,tmp){tmp=a+b; return tmp} BEGIN { tmp=99; print fact(6), add(2,3), tmp }'
run awk_power '0' '1024 8' "$AWK" 'BEGIN { print 2^10, 2**3 }'
run awk_func_next '0' 'x|z|' "$AWK" 'function skip(){next} { if ($0=="y") skip(); printf "%s|", $0 }' "$TMP/a9"
# 0.1.868: do/while, length(array), print/printf > and >> redirection.
run awk_do_while '0' '134' "$AWK" 'BEGIN { n=0; do { n++; if (n==2) continue; s = s n } while (n<4); print s }'
run awk_do_while_once '0' '1' "$AWK" 'BEGIN { do { print 1 } while (0) }'
run awk_length_array '0' '2 5' "$AWK" 'BEGIN { a["x"]=1; a["y"]=2; a["x"]=3; print length(a), length("hello") }'
run awk_print_redir '0' '' "$AWK" 'BEGIN { print "one" > "'"$TMP"'/rout"; print "x" >> "'"$TMP"'/rout"; close("'"$TMP"'/rout"); print "two" >> "'"$TMP"'/rout" }'
run awk_print_redir_read '0' 'one
x
two' cat "$TMP/rout"
run awk_printf_redir '0' '' "$AWK" 'BEGIN { printf "%d-%s\n", 42, "ok" > "'"$TMP"'/rout2"; printf "tail\n" >> "'"$TMP"'/rout2" }'
run awk_printf_redir_read '0' '42-ok
tail' cat "$TMP/rout2"
run awk_print_paren_compare '0' '1 1' "$AWK" 'BEGIN { print (3 > 2), (2 > 1) }'
run awk_print_gt_overwrite '0' '' "$AWK" 'BEGIN { print "old" > "'"$TMP"'/rout3"; close("'"$TMP"'/rout3"); print "first" > "'"$TMP"'/rout3" }'
run awk_print_gt_overwrite_read '0' 'first' cat "$TMP/rout3"

# ---- locales in sed/grep/awk (0.1.668) ----
# LC_ALL=fr_FR.UTF-8/en_US.UTF-8 selects UTF-8 mode; LC_ALL=C keeps the
# legacy byte behaviour.
printf 'caf\303\251\ncote\nc\303\264t\303\251\n\303\211cole\necole\nna\303\257ve\n' > "$TMP/u1"
printf 'a\303\251b\303\251c\n' > "$TMP/u2"
printf 'caf\303\251s\ncaf\303\251\n' > "$TMP/u3"
printf 'caf\303\251\n' > "$TMP/u4"
printf '\316\221\316\222\316\223\n\320\260\320\261\320\262\nabc\n' > "$TMP/u5"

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

# 0.1.868: Greek and Cyrillic letters in UTF-8 classes and case folding.
run grep_utf8_greek_alpha '0' 'ΑΒΓ
абв
abc' env LC_ALL=fr_FR.UTF-8 "$GREP" '^[[:alpha:]]*$' "$TMP/u5"
run grep_utf8_greek_alpha_c '0' 'abc' env LC_ALL=C "$GREP" '^[[:alpha:]]*$' "$TMP/u5"
run grep_utf8_greek_upper '0' 'ΑΒΓ' env LC_ALL=fr_FR.UTF-8 "$GREP" '^[[:upper:]]' "$TMP/u5"
run grep_utf8_greek_icase '0' 'ΑΒΓ' env LC_ALL=fr_FR.UTF-8 "$GREP" -i 'αβγ' "$TMP/u5"
run sed_utf8_greek_class '0' '...
...
...' env LC_ALL=fr_FR.UTF-8 "$SED" 's/[[:alpha:]]/./g' "$TMP/u5"
run sed_utf8_greek_range '0' 'xxx' env LC_ALL=fr_FR.UTF-8 "$SED" -n '1s/[Α-Ω]/x/gp' "$TMP/u5"

# awk: length/substr/index/case, FS, split, regex, match, collation, for-in
run awk_utf8_len '0' '4 4 4 5 5 5 ' env LC_ALL=fr_FR.UTF-8 "$AWK" '{ printf "%d ", length($0) }' "$TMP/u1"
run awk_utf8_greek_cyrillic '0' '3 3 3 ' env LC_ALL=fr_FR.UTF-8 "$AWK" '{ printf "%d ", length($0) }' "$TMP/u5"
run awk_utf8_cyrillic_case '0' 'АБВ' env LC_ALL=fr_FR.UTF-8 "$AWK" 'NR==2 { print toupper($0) }' "$TMP/u5"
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

# ---- sed edge cases (0.1.722): long lines, nth match, escapes, -i suffix ----
printf 'foo foo foo\n' > "$TMP/s7"
printf 'one\ntwo\nthree\n' > "$TMP/s8"
run sed_nth '0' 'foo X foo' "$SED" 's/foo/X/2' "$TMP/s7"
run sed_nth_g '0' 'foo X X' "$SED" 's/foo/X/2g' "$TMP/s7"
run sed_repl_nl '0' 'a
b foo foo' "$SED" 's/foo/a\nb/' "$TMP/s7"
run sed_repl_tab '0' 'foo	 foo foo' "$SED" 's/foo/foo\t/' "$TMP/s7"
run sed_amp '0' '[foo] foo foo' "$SED" 's/foo/[&]/' "$TMP/s7"
run sed_esc_amp '0' '& foo foo' "$SED" 's/foo/\&/' "$TMP/s7"
run sed_reuse_re '0' 'X Y foo' "$SED" 's/foo/X/; s//Y/' "$TMP/s7"
run sed_reuse_addr '0' 'two
two' "$SED" -n '/two/p; //p' "$TMP/s8"
run sed_eq '0' '1
2
3' "$SED" -n '=' "$TMP/s8"
run sed_comment '0' 'BAR bar' "$SED" '# a comment
s/foo/BAR/' "$TMP/s1"
run sed_Q '0' 'one' "$SED" '2Q' "$TMP/s8"
run sed_range_re '0' 'b
c
d
e' "$SED" -n '/b/,/b/p' "$TMP/s4"
run sed_range_re2 '0' 'a
b
c' "$SED" -n '1,/c/p' "$TMP/s4"
run sed_ne '0' 'one
three' "$SED" -ne '1p' -ne '3p' "$TMP/s8"
run sed_F '0' "$TMP/s8" "$SED" -n '1F' "$TMP/s8"
printf 'a\tb\001z\n' > "$TMP/s9"
run sed_l '0' 'a\tb\001z$' "$SED" -n 'l' "$TMP/s9"
run sed_z '0' 'before foo bar after' "$SED" 's/^/before /; s/x*//; s/$/ after/' "$TMP/s1"
# long line (well past the old 512-byte UT_LINE_MAX)
head -c 6000 /dev/zero | tr '\0' 'a' > "$TMP/long1"
printf 'END\n' >> "$TMP/long1"
out=$("$SED" 's/^a/A/; s/END$/fin/' "$TMP/long1" </dev/null 2>"$TMP/err")
first=$(printf '%s' "$out" | head -c 1)
last=$(printf '%s' "$out" | tail -c 3)
if [ "$first" = "A" ] && [ "$last" = "fin" ] && [ "${#out}" -gt 6000 ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL sed_long_line: first=[$first] last=[$last]"
fi
# -i[SUFFIX] keeps a backup and rewrites the file
cp "$TMP/s4" "$TMP/s10"
"$SED" -i.bak 's/^b$/B/' "$TMP/s10" </dev/null 2>"$TMP/err"
st=$?
got=$(cat "$TMP/s10" | tr '\n' ',')
bak=$(cat "$TMP/s10.bak" | tr '\n' ',')
if [ "$st" = 0 ] && [ "$got" = "a,B,c,d,e," ] && [ "$bak" = "a,b,c,d,e," ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL sed_inplace_suffix: st=$st got=[$got] bak=[$bak]"
    cat "$TMP/err"
fi
# -i streams files larger than the old 256 KiB buffer
yes 'padding line' | head -n 25000 > "$TMP/bigfile"
"$SED" -i 's/^padding/PADDING/' "$TMP/bigfile" </dev/null 2>"$TMP/err"
st=$?
lines=$(wc -l < "$TMP/bigfile" | tr -d ' ')
last=$(tail -n 1 "$TMP/bigfile")
if [ "$st" = 0 ] && [ "$lines" = 25000 ] && [ "$last" = "PADDING line" ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL sed_inplace_big: st=$st lines=$lines last=[$last]"
    cat "$TMP/err"
fi
# combined -ni with -e is accepted like GNU sed
cp "$TMP/s8" "$TMP/s11"
"$SED" -ni -e '2p' "$TMP/s11" </dev/null 2>"$TMP/err"
got=$(cat "$TMP/s11" | tr '\n' ',')
if [ "$got" = "two," ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL sed_combined_ni: got=[$got]"
fi

printf 'a\302\240b c\n' > "$TMP/u5"
run awk_utf8_nbsp '0' '3|a|b|' env LC_ALL=fr_FR.UTF-8 "$AWK" 'BEGIN { FS=" " } { printf "%d|%s|%s|\n", NF, $1, $2 }' "$TMP/u5"
run awk_C_nbsp '0' '2|a b|' env LC_ALL=C "$AWK" 'BEGIN { FS=" " } { printf "%d|%s|\n", NF, $1 }' "$TMP/u5"

# ---- 0.1.819 : grep/sed/awk, modele GNU ----
printf 'banana\n' > "$TMP/gn1"
printf 'cat\nscatter\nconcat\n' > "$TMP/gn2"
printf 'foo foo\nfoo\n' > "$TMP/gn3"
printf 'needle1\nneedle2\nneedle3\nneedle4\n' > "$TMP/gn4"
printf 'abc123def\nxyz\n' > "$TMP/gn5"
printf 'hit1\nctx1\nnone\nhit2\nctx2\n' > "$TMP/gcA"
printf 'none\nctx1\nhit1\nnone2\nctx2\nhit2\n' > "$TMP/gcB"
printf 'hit1\nctx\nnone\nnone2\nhit2\n' > "$TMP/gcC"
run grep_o2 '0' 'a
a
a' "$GREP" -o 'a' "$TMP/gn1"
run grep_w2 '0' 'cat' "$GREP" -w 'cat' "$TMP/gn2"
run grep_x2 '0' 'foo' "$GREP" -x 'foo' "$TMP/gn3"
run grep_m '0' 'needle1
needle2' "$GREP" -m 2 'needle' "$TMP/gn4"
run grep_mc '0' '2' "$GREP" -m 2 -c 'needle' "$TMP/gn4"
run grep_cr '0' "$TMP/d/a.txt:1
$TMP/d/b.txt:0
$TMP/d/sub/c.txt:1" "$GREP" -c -r 'needle' "$TMP/d"
run grep_E2 '0' 'abc123def
xyz' "$GREP" -E 'abc|xyz' "$TMP/gn5"
run grep_F3 '0' 'a.p line' "$GREP" -F 'a.p' "$TMP/g2"
run grep_P '0' 'abc123def' "$GREP" -P '\d+' "$TMP/gn5"
run grep_color_auto '0' 'banana' "$GREP" --color=auto 'ban' "$TMP/gn1"
run grep_color_never '0' 'banana' "$GREP" --color=never 'ban' "$TMP/gn1"
run grep_A '0' 'hit1
ctx1
--
hit2
ctx2' "$GREP" -A 1 'hit' "$TMP/gcA"
run grep_B '0' 'ctx1
hit1
--
ctx2
hit2' "$GREP" -B 1 'hit' "$TMP/gcB"
run grep_Cn '0' '1:hit1
2-ctx
--
4-none2
5:hit2' "$GREP" -C 1 -n 'hit' "$TMP/gcC"
run grep_mA '0' 'needle1
needle2' "$GREP" -m 1 -A 1 'needle' "$TMP/gn4"

printf 'a\nb\nc\nd\ne\n' > "$TMP/sr"
run sed_range25 '0' 'b
c
d
e' "$SED" -n '2,5p' "$TMP/sr"
run sed_step12 '0' 'a
c
e' "$SED" -n '1~2p' "$TMP/sr"
run sed_step02 '0' 'b
d' "$SED" -n '0~2p' "$TMP/sr"
run sed_last '0' 'e' "$SED" -n '$p' "$TMP/sr"
run sed_neg '0' 'a
c
d
e' "$SED" -n '/b/!p' "$TMP/sr"
run sed_s_I '0' 'apple
banana
cherry
apricot' "$SED" 's/APPLE/apple/I' "$TMP/g1"
run sed_s_amp_g '0' 'f[o][o] bar' "$SED" 's/o/[&]/g' "$TMP/s1"
run sed_a '0' 'keep
AFTER
drop me
end' "$SED" '1a AFTER' "$TMP/s3"
run sed_i '0' 'keep
BEFORE
drop me
end' "$SED" '2i BEFORE' "$TMP/s3"
run sed_q2 '0' 'a
b' "$SED" '2q' "$TMP/sr"

run awk_printf_width '0' '   ab|cd   |007|ff' "$AWK" 'BEGIN { printf "%5s|%-5s|%03d|%x\n", "ab", "cd", 7, 255 }'
run awk_sprintf '0' '0012-x' "$AWK" 'BEGIN { s = sprintf("%04d-%s", 12, "x"); print s }'
run awk_ifelse '0' 'small
big
big' "$AWK" '{ if ($2 > 1) print "big"; else print "small" }' "$TMP/a1"
run awk_forloop '0' '123' "$AWK" 'BEGIN { for (i = 1; i <= 3; i++) printf "%d", i; print "" }'
run awk_whileloop '0' '012' "$AWK" 'BEGIN { i = 0; while (i < 3) { printf "%d", i; i++ } print "" }'
run awk_forin_sum '0' '3' "$AWK" 'BEGIN { a["x"] = 1; a["y"] = 2; n = 0; for (k in a) n += a[k]; print n }'
run awk_split2 '0' '3 a c' "$AWK" 'BEGIN { n = split("a:b:c", p, ":"); print n, p[1], p[3] }'
run awk_sub2 '0' 'f0o bar' "$AWK" '{ x = $0; sub(/o/, "0", x); print x }' "$TMP/s1"
run awk_FSOFS '0' 'a-b
d-e' "$AWK" 'BEGIN { FS = ":"; OFS = "-" } { print $1, $2 }' "$TMP/a2"
run awk_NFNR '0' '1:2:one
2:2:two
3:2:three' "$AWK" '{ print NR ":" NF ":" $1 }' "$TMP/a1"

# ---- 0.1.821 : grep -e/-f/-L, sed hold space, awk getline ----
printf 'foo\nbar\nbaz\n' > "$TMP/np"
printf 'foo\nbar\n' > "$TMP/npat"
run grep_F_multi '0' 'foo
bar' "$GREP" -F -e foo -e bar "$TMP/np"
printf 'foobar\nbaz\n' > "$TMP/npat2"
run grep_E_multi '0' 'foobar
baz' "$GREP" -E -e 'foo+' -e 'ba.' "$TMP/npat2"
run grep_f_file '0' 'foo
bar' "$GREP" -f "$TMP/npat" "$TMP/np"
run grep_L_nomatch '0' "$TMP/np" "$GREP" -L zzz "$TMP/np"
run sed_hold_g '0' 'a' "$SED" -n '1h;2g;2p' "$TMP/sr"
printf 'a\nb\n' > "$TMP/two"
run sed_hold_xG '0' 'a
b' "$SED" -n '1h;2H;2x;$p' "$TMP/two"
printf 'a\nb\nc\n' > "$TMP/gl"
run awk_getline_main '0' 'got b
2:b
3:c' "$AWK" 'NR==1 { getline; print "got " $0 } { print NR ":" $0 }' "$TMP/gl"
run awk_getline_file '0' '3' "$AWK" 'BEGIN { while ((getline line < "'"$TMP"'/np") > 0) n++; print n }'
run awk_getline_var '0' '2:a' "$AWK" 'NR==1 { getline x; print NR ":" $0 }' "$TMP/gl"
run awk_close_reopen '0' 'foo
foo' "$AWK" 'BEGIN { getline x < "'"$TMP"'/np"; print x; close("'"$TMP"'/np"); getline y < "'"$TMP"'/np"; print y }'

# ---- less / vi (0.1.724) ----
contains() { case "$1" in *"$2"*) return 0 ;; esac; return 1; }
check_has() { if contains "$2" "$3"; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $1: missing [$3]"; fi; }
check_lacks() { if contains "$2" "$3"; then fail=$((fail + 1)); echo "FAIL $1: unexpected [$3]"; else pass=$((pass + 1)); fi; }

i=1
while [ $i -le 12 ]; do
    n=$(printf '%02d' $i)
    if [ $i = 3 ]; then printf 'needle three\n'
    elif [ $i = 8 ]; then printf 'needle eight\n'
    else printf 'a%s\n' "$n"; fi
    i=$((i + 1))
done > "$TMP/l12"
printf 'abcdefghijklmnopqrstuvwxyz\n' > "$TMP/lwrap"
printf 'one\n' > "$TMP/lf1"
printf 'two\n' > "$TMP/lf2"
printf 'a b\n' > "$TMP/dummy"

# less: first screen with line numbers
printf 'q' | env COLUMNS=20 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"; st=$?
out=$(tr -d '\014' < "$TMP/o")
if [ "$st" = 0 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_show: st=$st"; fi
check_has less_show_lines "$out" "a01"
check_has less_show_lines4 "$out" "a04"
check_has less_show_status "$out" "l12 1/12"
lastbyte=$(tail -c 1 "$TMP/o" | od -An -tu1 | tr -d ' ')
if [ "$lastbyte" = 10 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_status_newline: last=$lastbyte"; fi

# page down with space
printf ' q' | env COLUMNS=20 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
out=$(tr -d '\014' < "$TMP/o")
check_has less_page_line "$out" "a05"
check_has less_page_status "$out" "5/12"

# j/j/k then last frame shows line 2 at top
printf 'jjkq' | env COLUMNS=20 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_scroll_top "$last" "a02"
check_has less_scroll_status "$last" "2/12"

# search forward, then n to the next hit
printf '/needle\nq' | env COLUMNS=30 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_search_hit "$last" "needle three"
check_has less_search_status "$last" "3/12"
printf '/needle\nnq' | env COLUMNS=30 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_search_next "$last" "needle eight"
check_has less_search_next_status "$last" "8/12"

# backward search from line 8 finds line 3
printf '?needle\nq' | env COLUMNS=30 LINES=5 "$LESS" +8 "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_search_back "$last" "needle three"
check_has less_search_back_status "$last" "3/12"

# -i ignores case
printf '/NEEDLE\nq' | env COLUMNS=30 LINES=5 "$LESS" -i "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_search_ignorecase "$last" "needle three"

# G shows the last screenful, +N and :N jump
printf 'Gq' | env COLUMNS=20 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_end_line "$last" "a09"
check_has less_end_status "$last" "9/12"
printf 'q' | env COLUMNS=20 LINES=5 "$LESS" -N +8 "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
check_has less_plus "$(tr -d '\014' < "$TMP/o")" "8/12"
printf ':10\nq' | env COLUMNS=20 LINES=5 "$LESS" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_colon_line "$last" "a10"
check_has less_colon_status "$last" "10/12"

# long lines wrap by default and are chopped by -S
printf 'q' | env COLUMNS=20 LINES=6 "$LESS" -N "$TMP/lwrap" > "$TMP/o" 2>"$TMP/err"
out=$(tr -d '\014' < "$TMP/o")
check_has less_wrap_first "$out" "abcdefghijklm"
check_has less_wrap_cont "$out" "nopqrstuvwxyz"
printf 'q' | env COLUMNS=20 LINES=6 "$LESS" -N -S "$TMP/lwrap" > "$TMP/o" 2>"$TMP/err"
out=$(tr -d '\014' < "$TMP/o")
check_has less_chop_first "$out" "abcdefghijklm"
check_lacks less_chop_cut "$out" "nopqrstuvwxyz"

# multiple files with :n and the error path
printf ':n\nq' | env COLUMNS=30 LINES=5 "$LESS" "$TMP/lf1" "$TMP/lf2" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 5)
check_has less_multifile "$last" "lf2 (2/2)"
check_has less_multifile_text "$last" "two"
"$LESS" "$TMP/no-such-file" </dev/null > "$TMP/o" 2>"$TMP/err"; st=$?
if [ "$st" = 1 ] && contains "$(cat "$TMP/err")" "cannot open"; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_missing: st=$st"; fi

# piped stdin is copied straight through (no key channel in this system)
out=$(printf 'x\ny\n' | "$LESS" 2>"$TMP/err")
if [ "$out" = "x
y" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_stdin: got=[$out]"; fi

# ---- less 0.1.735: regex search (POSIX ERE) ----
printf 'alpha one\nbeta two\ngamma three\ndelta 42\n' > "$TMP/lre"
lastfn() { tr '\014' '\n' < "$TMP/o" | tail -n 7; }

printf '/^beta\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_anchor "$last" "beta two"
check_has less_re_anchor_status "$last" "2/4"

printf '/delta [0-9]+\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_plus "$last" "delta 42"
check_has less_re_plus_status "$last" "4/4"

printf '/gamma|beta\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_alt "$last" "beta two"
check_has less_re_alt_status "$last" "2/4"

printf '/^DELTA [0-9]+$\nq' | env COLUMNS=30 LINES=6 "$LESS" -I "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_ignorecase "$last" "delta 42"
check_has less_re_ignorecase_status "$last" "4/4"

printf '?gamma\nq' | env COLUMNS=30 LINES=6 "$LESS" +4 "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_back "$last" "gamma three"
check_has less_re_back_status "$last" "3/4"

printf '/^zzz[0-9]+$\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lre" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_nomatch "$last" "Pattern not found"

# ---- less 0.1.738: full-line regex and files larger than 2 MiB ----
"$AWK" 'BEGIN{for(i=0;i<6000;i++)printf "a"; printf "TAIL\n"}' > "$TMP/llong"
printf '/TAIL$\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/llong" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_long_line "$last" "1/1"
check_lacks less_re_long_line_miss "$last" "Pattern not found"

"$AWK" 'BEGIN{for(i=0;i<9000;i++)printf "b"; printf "DEEP\nsecond\n"}' > "$TMP/llong2"
printf '/DEEP\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/llong2" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_re_long_line_9000 "$last" "1/2"

"$AWK" 'BEGIN{for(i=1;i<=70000;i++){if(i==70000)printf "ENDMARK\n"; else printf "line %05d padding padding padding padding\n", i}}' > "$TMP/lbig"
sz=$(wc -c < "$TMP/lbig")
if [ "$sz" -gt 2097152 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_big_file_size: $sz"; fi
printf '/ENDMARK$\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lbig" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_big_file_search "$last" "ENDMARK"
check_has less_big_file_status "$last" "/70000"
check_lacks less_big_file_not_truncated "$last" "truncated"

printf 'Gq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lbig" > "$TMP/o" 2>"$TMP/err"
last=$(lastfn)
check_has less_big_file_end "$last" "ENDMARK"
check_has less_big_file_end_status "$last" "/70000"

# ---- vi ----
vi_run() { # file keys ; sets vi_st and vi_out, keys accept \033 octal
    printf '%b' "$2" | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" "$1" > "$TMP/vo" 2>"$TMP/err"
    vi_st=$?
    vi_out=$(tr -d '\014' < "$TMP/vo")
}
vi_file() { # path expected-content-with-newlines-shown-as-commas
    got=$(tr '\n' ',' < "$1")
    if [ "$got" = "$2" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $3: got=[$got] want=[$2]"; fi
}

rm -f "$TMP/v1"
vi_run "$TMP/v1" 'ihello world\033:wq\n'
if [ "$vi_st" = 0 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL vi_create_st: $vi_st"; fi
vi_file "$TMP/v1" "hello world," vi_create

rm -f "$TMP/v1"
vi_run "$TMP/v1" 'iabc\ndef\033:wq\n'
vi_file "$TMP/v1" "abc,def," vi_insert_newline

rm -f "$TMP/v1"
vi_run "$TMP/v1" 'iabc\177\033:wq\n'
vi_file "$TMP/v1" "ab," vi_backspace

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'A!\033:wq\n'
vi_file "$TMP/v1" "abc!," vi_append

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'aXY\033:wq\n'
vi_file "$TMP/v1" "aXYbc," vi_a_after

printf 'abc\ndef\n' > "$TMP/v1"
vi_run "$TMP/v1" 'jOtop\033:wq\n'
vi_file "$TMP/v1" "abc,top,def," vi_open_above

printf 'one' > "$TMP/v1"
vi_run "$TMP/v1" 'Gonew\033:wq\n'
vi_file "$TMP/v1" "one,new," vi_open_below_no_newline

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'x:wq\n'
vi_file "$TMP/v1" "bc," vi_x

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'llx:wq\n'
vi_file "$TMP/v1" "ab," vi_x_at_end

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'jllx:wq\n'
vi_file "$TMP/v1" "one,tw,three," vi_move_delete

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'jdd:wq\n'
vi_file "$TMP/v1" "a,c," vi_dd

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'yyjp:wq\n'
vi_file "$TMP/v1" "a,b,a,c," vi_yy_p

printf 'a\nb\n' > "$TMP/v1"
vi_run "$TMP/v1" 'jyykP:wq\n'
vi_file "$TMP/v1" "b,a,b," vi_yy_P

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'ddu :wq\n'
vi_file "$TMP/v1" "a,b,c," vi_undo

printf 'alpha\nbeta\ngamma\nbeta2\n' > "$TMP/v1"
vi_run "$TMP/v1" '/beta\nA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta!,gamma,beta2," vi_search_save
check_has vi_search_status "$vi_out" "line 2/4"
printf 'alpha\nbeta\ngamma\nbeta2\n' > "$TMP/v1"
vi_run "$TMP/v1" '/beta\nnA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta,gamma,beta2!," vi_search_n

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" ':2\niX\033:wq\n'
vi_file "$TMP/v1" "one,Xtwo,three," vi_colon_line

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'lrX:wq\n'
vi_file "$TMP/v1" "aXc," vi_r

printf 'abcdef\n' > "$TMP/v1"
vi_run "$TMP/v1" 'llD:wq\n'
vi_file "$TMP/v1" "ab," vi_D

printf 'abcdef\n' > "$TMP/v1"
vi_run "$TMP/v1" 'llCXY\033:wq\n'
vi_file "$TMP/v1" "abXY," vi_C

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '\033[B\033[Cx:wq\n'
vi_file "$TMP/v1" "one,to,three," vi_arrows

# :q refuses to drop changes, :q! discards them
printf 'abc\n' > "$TMP/v1"
printf 'x:q\n' | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" "$TMP/v1" > "$TMP/vo" 2>"$TMP/err"
vi_out=$(tr -d '\014' < "$TMP/vo")
vi_file "$TMP/v1" "abc," vi_q_guard_file
check_has vi_q_guard_msg "$vi_out" "E37"
check_has vi_q_guard_dirty "$vi_out" "[+]"
printf 'x:q!\n' | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" "$TMP/v1" > "$TMP/vo" 2>"$TMP/err"
vi_file "$TMP/v1" "abc," vi_q_bang_file

# unnamed buffer saved with :w FILE, then :q
rm -f "$TMP/v2"
printf 'iabc\033:w %s\n:q\n' "$TMP/v2" | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" > "$TMP/vo" 2>"$TMP/err"; st=$?
if [ "$st" = 0 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL vi_unnamed_st: $st"; fi
vi_file "$TMP/v2" "abc," vi_unnamed_write
printf ':wq\n' | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" > "$TMP/vo" 2>"$TMP/err"
vi_out=$(tr -d '\014' < "$TMP/vo")
check_has vi_unnamed_wq_msg "$vi_out" "E32"

# a read-only file refuses the save and keeps its old bytes
printf 'ro\n' > "$TMP/vro"
chmod 444 "$TMP/vro"
printf 'x:w\n:q!\n' | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" "$TMP/vro" > "$TMP/vo" 2>"$TMP/err"
vi_out=$(tr -d '\014' < "$TMP/vo")
vi_file "$TMP/vro" "ro," vi_readonly_unchanged
check_has vi_readonly_msg "$vi_out" "cannot write"
chmod 644 "$TMP/vro"

# ---- vi 0.1.734: regex search, visual mode, registers, undo levels, :e, :%s ----
printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" '/^g.*a$\nA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta,gamma!," vi_regex_anchor

printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" '/b[a-z]\+a\nA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta!,gamma," vi_regex_class

printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" '/beta\|gamma\nA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta!,gamma," vi_regex_alt

printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" 'G?alpha\nA!\033:wq\n'
vi_file "$TMP/v1" "alpha!,beta,gamma," vi_regex_backward

printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" '/^b.*\|^g.*\nnA!\033:wq\n'
vi_file "$TMP/v1" "alpha,beta,gamma!," vi_regex_n

printf 'abcdef\n' > "$TMP/v1"
vi_run "$TMP/v1" 'lvlld:wq\n'
vi_file "$TMP/v1" "aef," vi_visual_delete

printf 'abcdef\n' > "$TMP/v1"
vi_run "$TMP/v1" 'lvllcX\033:wq\n'
vi_file "$TMP/v1" "aXef," vi_visual_change

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'Vjd:wq\n'
vi_file "$TMP/v1" "three," vi_visual_line_delete

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'VjyGp:wq\n'
vi_file "$TMP/v1" "one,two,three,one,two," vi_visual_line_yank_paste

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '"ayyj"byyj"ap:wq\n'
vi_file "$TMP/v1" "one,two,three,one," vi_reg_a_paste

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '"ayyj"byyG"ap"bP:wq\n'
vi_file "$TMP/v1" "one,two,three,two,one," vi_reg_a_b_paste

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '"ayyj"AyyG"ap:wq\n'
vi_file "$TMP/v1" "one,two,three,one,two," vi_reg_append

printf 'a\nb\nc\nd\ne\n' > "$TMP/v1"
vi_run "$TMP/v1" 'dddddduuu:wq\n'
vi_file "$TMP/v1" "a,b,c,d,e," vi_undo_levels

printf 'a\nb\nc\nd\ne\nf\ng\nh\ni\n' > "$TMP/v1"
vi_run "$TMP/v1" 'dddddddddddddddddduuuuuuuu:wq\n'
vi_file "$TMP/v1" "b,c,d,e,f,g,h,i," vi_undo_levels_limit

printf 'old\n' > "$TMP/v1"
printf 'new\n' > "$TMP/v2"
vi_run "$TMP/v1" ":e $TMP/v2\nA!\033:wq\n"
vi_file "$TMP/v2" "new!," vi_edit_switch
vi_file "$TMP/v1" "old," vi_edit_switch_keeps_old

printf 'abc\n' > "$TMP/v1"
printf 'x:e\n:q!\n' | env TUI_PLAIN=1 COLUMNS=40 LINES=8 "$VI" "$TMP/v1" > "$TMP/vo" 2>"$TMP/err"
vi_out=$(tr -d '\014' < "$TMP/vo")
vi_file "$TMP/v1" "abc," vi_edit_dirty_guard_file
check_has vi_edit_dirty_guard_msg "$vi_out" "E37"

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'x:e!\n:q\n'
vi_file "$TMP/v1" "abc," vi_edit_bang_reload
last=$(tr '\014' '\n' < "$TMP/vo" | tail -n 8)
check_lacks vi_edit_bang_clean "$last" "[+]"

printf 'foo bar\nfoo foo\nbaz\n' > "$TMP/v1"
vi_run "$TMP/v1" ':%s/foo/X/g\n:wq\n'
vi_file "$TMP/v1" "X bar,X X,baz," vi_subst_all

printf 'foo bar\nfoo foo\nbaz\n' > "$TMP/v1"
vi_run "$TMP/v1" ':s/foo/X/\n:wq\n'
vi_file "$TMP/v1" "X bar,foo foo,baz," vi_subst_current_first

printf 'hello world\n' > "$TMP/v1"
vi_run "$TMP/v1" ':s/\(hello\) \(world\)/\\2 \\1/\n:wq\n'
vi_file "$TMP/v1" "world hello," vi_subst_backref

printf 'foo bar\n' > "$TMP/v1"
vi_run "$TMP/v1" ':s/o/[]&[]/g\n:wq\n'
vi_file "$TMP/v1" "f[]o[][]o[] bar," vi_subst_amp

printf 'abc\n' > "$TMP/v1"
vi_run "$TMP/v1" ':s/zzz/y/\n:q\n'
vi_file "$TMP/v1" "abc," vi_subst_nomatch_file
check_has vi_subst_nomatch_msg "$vi_out" "E486"

# ---- vi :set, redo, macros, block visual ----
printf 'alpha\nbeta\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set number\n:q\n'
check_has vi_set_number_line1 "$vi_out" "    1 alpha"

printf 'alpha\nbeta\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set nu\n:q\n'
check_has vi_set_number_alias "$vi_out" "    1 alpha"
check_has vi_set_number_beta "$vi_out" "    2 beta"

printf 'alpha\nbeta\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set number\n:set nonumber\n:q\n'
last=$(tr '\014' '\n' < "$TMP/vo" | tail -n 8)
check_lacks vi_set_nonumber "$last" "    1 alpha"

printf 'alpha\nbeta\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set bogus\n:q\n'
check_has vi_set_unknown "$vi_out" "E518: Unknown option: bogus"

printf 'beta\nAlpha\n' > "$TMP/v1"
vi_run "$TMP/v1" '/alpha\nA!\033:wq\n'
vi_file "$TMP/v1" "beta!,Alpha," vi_search_case_sensitive

printf 'beta\nAlpha\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set ignorecase\n/alpha\nA!\033:wq\n'
vi_file "$TMP/v1" "beta,Alpha!," vi_set_ignorecase

printf 'beta\nAlpha\n' > "$TMP/v1"
vi_run "$TMP/v1" ':set ic\n:set noic\n/alpha\nA!\033:wq\n'
vi_file "$TMP/v1" "beta!,Alpha," vi_set_noignorecase

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'dddduu\022:wq\n'
vi_file "$TMP/v1" "b,c," vi_redo_once

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'dddduu\022\022:wq\n'
vi_file "$TMP/v1" "c," vi_redo_twice

printf 'a\nb\nc\n' > "$TMP/v1"
vi_run "$TMP/v1" 'ddu\022\022:wq\n'
vi_file "$TMP/v1" "b,c," vi_redo_empty_noop

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'qaA!\033jq@a:wq\n'
vi_file "$TMP/v1" "one!,two!,three," vi_macro_record_play

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'qaA!\033jq@a@@:wq\n'
vi_file "$TMP/v1" "one!,two!,three!," vi_macro_repeat_at_at

printf 'one\ntwo\n' > "$TMP/v1"
vi_run "$TMP/v1" '@z:wq\n'
vi_file "$TMP/v1" "one,two," vi_macro_empty_file

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026jld:wq\n'
vi_file "$TMP/v1" "e,o,three," vi_block_delete

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026jlcX\033:wq\n'
vi_file "$TMP/v1" "Xe,o,three," vi_block_change

printf 'one\ntwo\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026jly:q\n'
check_has vi_block_yank_msg "$vi_out" "yanked block"

printf 'one\ntwo\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026'
check_has vi_block_status "$vi_out" "VISUAL BLOCK"

# ---- vi 0.1.744: arrows in macros, nested @, block p/I/A ----
printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'qa\033[BA!\033q@a:wq\n'
vi_file "$TMP/v1" "one,two!,three!," vi_macro_arrow

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" 'qaA!\033jqqb@aq@b:wq\n'
vi_file "$TMP/v1" "one!,two!,three!," vi_macro_nested

printf 'one\ntwo\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026jlIX\033:wq\n'
vi_file "$TMP/v1" "Xone,Xtwo," vi_block_insert

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026lljjAZ\033:wq\n'
vi_file "$TMP/v1" "oneZ,twoZ,thrZee," vi_block_append

printf 'abc\ndef\nghi\njkl\n' > "$TMP/v1"
vi_run "$TMP/v1" '\026jlyjj\026jlp:wq\n'
vi_file "$TMP/v1" "abc,def,abi,del," vi_block_paste

# ---- 0.1.831 : editeurs et traitement de texte complet ----
# vi : w/b, gg/G, :N, tabs, accents UTF-8 et curseur colore
printf 'one two\n' > "$TMP/v1"
vi_run "$TMP/v1" 'wx:wq\n'
vi_file "$TMP/v1" "one wo," vi_word_w

printf 'one two\n' > "$TMP/v1"
vi_run "$TMP/v1" '$bx:wq\n'
vi_file "$TMP/v1" "one wo," vi_word_b

printf 'alpha\nbeta\ngamma\n' > "$TMP/v1"
vi_run "$TMP/v1" 'G$ggA!\033:wq\n'
vi_file "$TMP/v1" "alpha!,beta,gamma," vi_gg

printf 'one\ntwo\nthree\n' > "$TMP/v1"
vi_run "$TMP/v1" ':3\niX\033:wq\n'
vi_file "$TMP/v1" "one,two,Xthree," vi_colon_line3

printf 'a\tb\ncaf\303\251\n' > "$TMP/v8"
printf 'jlll:wq\n' | env COLUMNS=30 LINES=8 "$VI" "$TMP/v8" > "$TMP/vo" 2>"$TMP/err"
vi_out=$(tr -d '\014' < "$TMP/vo")
check_has vi_tab_display "$vi_out" "a       b"
check_has vi_utf8_display "$vi_out" "café"
if od -An -tx1 "$TMP/vo" | tr -d ' \n' | grep -q '1c34c3a91c30'; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL vi_utf8_cursor_colour"
fi

printf 'caf\303\251\n' > "$TMP/v9"
vi_run "$TMP/v9" 'lllx:wq\n'
vi_file "$TMP/v9" "caf," vi_utf8_delete

# nano : Ctrl+O, Ctrl+X, Ctrl+K, Ctrl+U, ligne d'etat, -w
NANO="$B/nano_host_bin"
printf 'one\ntwo\nthree\n' > "$TMP/n1"
printf 'X\017\030' | env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" "$TMP/n1" > "$TMP/no" 2>"$TMP/err"
st=$?; got=$(cat "$TMP/n1" | tr '\n' ',')
if [ "$st" = 0 ] && [ "$got" = "Xone,two,three," ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL nano_save_rc: st=$st got=[$got]"; fi
check_has nano_status "$(tr -d '\014' < "$TMP/no")" "n1  | line"
check_has nano_shortcuts "$(tr -d '\014' < "$TMP/no")" "^O Write  ^X Exit"

printf 'one\ntwo\nthree\n' > "$TMP/n2"
printf '\013\017\030' | env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" "$TMP/n2" > "$TMP/no" 2>"$TMP/err"
st=$?; got=$(cat "$TMP/n2" | tr '\n' ',')
if [ "$st" = 0 ] && [ "$got" = "two,three," ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL nano_cut: st=$st got=[$got]"; fi

printf 'one\ntwo\nthree\n' > "$TMP/n3"
printf '\013\025\017\030' | env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" "$TMP/n3" > "$TMP/no" 2>"$TMP/err"
st=$?; got=$(cat "$TMP/n3" | tr '\n' ',')
if [ "$st" = 0 ] && [ "$got" = "one,two,three," ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL nano_uncut: st=$st got=[$got]"; fi

printf 'one\n' > "$TMP/n4"
printf 'X\030n' | env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" "$TMP/n4" > "$TMP/no" 2>"$TMP/err"
st=$?; got=$(cat "$TMP/n4" | tr '\n' ',')
if [ "$st" = 0 ] && [ "$got" = "one," ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL nano_exit_discard: st=$st got=[$got]"; fi
check_has nano_exit_prompt "$(tr -d '\014' < "$TMP/no")" "Save modified buffer"

printf 'abcdefghijklmnopqrstuvwxyz0123456789\n' > "$TMP/n5"
env TUI_PLAIN=1 COLUMNS=20 LINES=8 "$NANO" "$TMP/n5" </dev/null > "$TMP/no" 2>"$TMP/err"
out=$(tr -d '\014' < "$TMP/no")
check_has nano_wrap_cont "$out" "uvwxyz0123456789"
env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" "$TMP/n5" </dev/null > "$TMP/no" 2>"$TMP/err"
check_has nano_wrap_status "$(tr -d '\014' < "$TMP/no")" "wrap"
env TUI_PLAIN=1 COLUMNS=20 LINES=8 "$NANO" -w "$TMP/n5" </dev/null > "$TMP/no" 2>"$TMP/err"
out=$(tr -d '\014' < "$TMP/no")
check_lacks nano_nowrap_cont "$out" "uvwxyz0123456789"
env TUI_PLAIN=1 COLUMNS=50 LINES=8 "$NANO" -w "$TMP/n5" </dev/null > "$TMP/no" 2>"$TMP/err"
check_has nano_nowrap_status "$(tr -d '\014' < "$TMP/no")" "nowrap"
printf '!\017\030' | env TUI_PLAIN=1 COLUMNS=20 LINES=8 "$NANO" -w "$TMP/n5" > "$TMP/no" 2>"$TMP/err"
lines=$(wc -l < "$TMP/n5" | tr -d ' ')
if [ "$lines" = 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL nano_nowrap_save: lines=$lines"; fi

# less/more : fichier > 4 Mio pagine sans chargement complet, plus en tuyau
"$AWK" 'BEGIN{for(i=1;i<=120000;i++){if(i==120000)printf "ENDMARK6\n"; else printf "line %06d padding padding padding padding\n", i}}' > "$TMP/lbig6"
sz=$(wc -c < "$TMP/lbig6")
if [ "$sz" -gt 4194304 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL less_stream_size: $sz"; fi
printf 'Gq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lbig6" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 6)
check_has less_stream_end "$last" "ENDMARK6"
check_has less_stream_status "$last" "/120000"
check_lacks less_stream_truncated "$last" "truncated"
printf '/ENDMARK6$\nq' | env COLUMNS=30 LINES=6 "$LESS" "$TMP/lbig6" > "$TMP/o" 2>"$TMP/err"
last=$(tr '\014' '\n' < "$TMP/o" | tail -n 6)
check_has less_stream_search "$last" "ENDMARK6"
cp "$LESS" "$TMP/more"
out=$(printf 'x\ny\n' | "$TMP/more" 2>"$TMP/err")
if [ "$out" = "x
y" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL more_stdin: got=[$out]"; fi
printf 'q' | env COLUMNS=30 LINES=5 "$TMP/more" -N "$TMP/l12" > "$TMP/o" 2>"$TMP/err"
check_has more_number "$(tr -d '\014' < "$TMP/o")" "a01"

# grep : --include, -e multiple, ERE groupes/classes/ancres
mkdir -p "$TMP/inc/sub"
printf 'needle come\n' > "$TMP/inc/a.txt"
printf 'needle see\n' > "$TMP/inc/b.c"
printf 'needle deep\n' > "$TMP/inc/sub/c.txt"
run grep_include_txt '0' "$TMP/inc/a.txt:needle come
$TMP/inc/sub/c.txt:needle deep" "$GREP" -r --include '*.txt' needle "$TMP/inc"
run grep_include_eq '0' "$TMP/inc/b.c:needle see" "$GREP" -r --include='*.c' needle "$TMP/inc"
run grep_multi_e '0' 'Apple
cherry' "$GREP" -e Apple -e cherry "$TMP/g1"
run grep_ere_group '0' 'Apple
banana' "$GREP" -E '^(Apple|banana)$' "$TMP/g1"
run grep_ere_class '0' 'Apple' "$GREP" -E '^[[:upper:]][[:alpha:]]+$' "$TMP/g1"

# sed : plage 2,4, $ et s///i minuscule
run sed_range24 '0' 'b
c
d' "$SED" -n '2,4p' "$TMP/s4"
run sed_last2 '0' 'e' "$SED" -n '$p' "$TMP/s4"
run sed_lower_i '0' 'apple
banana
cherry
apricot' "$SED" 's/APPLE/apple/i' "$TMP/g1"

# awk : $NF, sommes, moyennes, conditions et printf
printf 'a 1\nb 2 3\nc 4 5 6\n' > "$TMP/a10"
printf '10\n20\n30\n40\n' > "$TMP/a11"
run awk_last '0' '2:1
3:3
4:6' "$AWK" '{ print NF ":" $NF }' "$TMP/a10"
run awk_sum_avg '0' 'sum=100 avg=25' "$AWK" '{ s += $1 } END { print "sum=" s, "avg=" s / NR }' "$TMP/a11"
run awk_cond_avg '0' 'avg=30 n=3' "$AWK" '$1 >= 20 { s += $1; n++ } END { printf "avg=%d n=%d\n", s / n, n }' "$TMP/a11"

# 0.1.860 : sed n/N/P/D, sed blocks, grep --exclude
printf 'foo\nbar\n\nbaz\n' > "$TMP/ml"
printf 'a\nb\nc\nd\n' > "$TMP/blk"
printf 'one\ntwo\nthree\n' > "$TMP/st"
run sed_N_P_D '0' 'foo
bar

baz' "$SED" 'N;P;D' "$TMP/ml"
run sed_n_adv '0' 'two' "$SED" -n 'n;p' "$TMP/st"
run sed_N_join '0' 'one
two!
three' "$SED" 'N;s/$/!/' "$TMP/st"
run sed_P_first '0' 'one' "$SED" -n 'N;P' "$TMP/st"
run sed_D_restart '0' 'one
two' "$SED" -n 'N;P;D' "$TMP/st"
run sed_block_range '0' 'b
c' "$SED" -n '2,3{2p;3p}' "$TMP/blk"
run sed_block_cond '0' 'a
X
X
d' "$SED" '2,3{s/b/X/;s/c/X/}' "$TMP/blk"
run sed_block_nested '0' 'b' "$SED" -n '2{s/./&/;{p};}' "$TMP/blk"
run grep_exclude '0' "$TMP/inc/a.txt:needle come
$TMP/inc/sub/c.txt:needle deep" "$GREP" -r --exclude '*.c' --exclude '*.log' needle "$TMP/inc"
run grep_exclude_eq '0' "$TMP/inc/a.txt:needle come
$TMP/inc/b.c:needle see
$TMP/inc/sub/c.txt:needle deep" "$GREP" -r --exclude='*.nomatch' needle "$TMP/inc"

# 0.1.871 : classes Unicode CJK, kana, hangul, extension B.
printf '\346\274\242\345\255\227\343\201\202\343\202\242\352\260\200\nabc\n' > "$TMP/cjk"
printf '\346\274\242\345\255\227\n' > "$TMP/cjk2"
printf '\360\240\200\200\n' > "$TMP/extb"
run grep_utf8_cjk_alpha '0' '2' env LC_ALL=fr_FR.UTF-8 "$GREP" -c '^[[:alpha:]]*$' "$TMP/cjk"
run grep_utf8_cjk_alpha_c '0' '1' env LC_ALL=C "$GREP" -c '^[[:alpha:]]*$' "$TMP/cjk"
run grep_utf8_extb_alpha '0' '1' env LC_ALL=fr_FR.UTF-8 "$GREP" -c '^[[:alpha:]]$' "$TMP/extb"
run grep_utf8_extb_alpha_c '1' '0' env LC_ALL=C "$GREP" -c '^[[:alpha:]]$' "$TMP/extb"
run sed_utf8_cjk_class '0' '..' env LC_ALL=fr_FR.UTF-8 "$SED" 's/[[:alpha:]]/./g' "$TMP/cjk2"
run grep_utf8_cjk_nonalpha_c '1' '0' env LC_ALL=C "$GREP" -c '[[:alpha:]]' "$TMP/cjk2"

# 0.1.880 : awk lit stdin quand aucun fichier n'est donne (flux | awk).
AWKSTDIN=$(printf 'x y\n' | "$AWK" '{ print $1 }')
if [ "$AWKSTDIN" = "x" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL awk_stdin_pipe: got [$AWKSTDIN] want [x]"; fi

echo "text host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
