#!/bin/sh
# Host functional tests for coreutils (0.1.596): ls sort head tail chmod find
# md5sum sha256sum.  Binaries built with -DWC_HOST against tests/host/wc_host.c.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
TMP=$(mktemp -d /tmp/wc_cu_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
printf 'a\nb\nc\nd\n' > "$TMP/lines"
chk head_n "$("$B/head_host_bin" -n 2 "$TMP/lines" | tr '\n' ',')" "a,b,"
chk head_c "$("$B/head_host_bin" -c 3 "$TMP/lines")" "a
b"
chk tail_n "$("$B/tail_host_bin" -n 2 "$TMP/lines" | tr '\n' ',')" "c,d,"
chk tail_c "$("$B/tail_host_bin" -c 4 "$TMP/lines" | tr '\n' ',')" "c,d,"
chk tail_plus "$("$B/tail_host_bin" -c +3 "$TMP/lines" | tr '\n' ',')" "b,c,d,"

printf '10 ten\n2 two\n1 one\n10 ten\n' > "$TMP/nums"
chk sort_n "$("$B/sort_host_bin" -n "$TMP/nums" | tr '\n' '|')" "1 one|2 two|10 ten|10 ten|"
chk sort_r "$("$B/sort_host_bin" -r -u "$TMP/nums" | tr '\n' '|')" "2 two|10 ten|1 one|"
chk sort_k2 "$("$B/sort_host_bin" -k 2 "$TMP/nums" | tr '\n' '|')" "1 one|10 ten|10 ten|2 two|"

mkdir -p "$TMP/d/sub"
printf 'x' > "$TMP/d/b.txt"
printf 'yy' > "$TMP/d/a.txt"
printf 'z' > "$TMP/d/sub/c.log"
chk ls_1 "$("$B/ls_host_bin" -1 "$TMP/d" | tr '\n' ',')" "a.txt,b.txt,sub,"
chk ls_r "$("$B/ls_host_bin" -1 -r "$TMP/d" | tr '\n' ',')" "sub,b.txt,a.txt,"
chk ls_l_type "$("$B/ls_host_bin" -l "$TMP/d/a.txt" | cut -c1)" "-"
chk ls_l_dir "$("$B/ls_host_bin" -l "$TMP/d" | grep sub | cut -c1)" "d"
printf 'x' > "$TMP/spec"
chmod 4755 "$TMP/spec"
chk ls_setuid_exec "$("$B/ls_host_bin" -l "$TMP/spec" | cut -c1-10)" "-rwsr-xr-x"
chmod 4644 "$TMP/spec"
chk ls_setuid_noexec "$("$B/ls_host_bin" -l "$TMP/spec" | cut -c1-10)" "-rwSr--r--"
chmod 2755 "$TMP/spec"
chk ls_setgid_exec "$("$B/ls_host_bin" -l "$TMP/spec" | cut -c1-10)" "-rwxr-sr-x"
chmod 2644 "$TMP/spec"
chk ls_setgid_noexec "$("$B/ls_host_bin" -l "$TMP/spec" | cut -c1-10)" "-rw-r-Sr--"
chmod 6755 "$TMP/spec"
chk ls_both_special "$("$B/ls_host_bin" -l "$TMP/spec" | cut -c1-10)" "-rwsr-sr-x"
mkdir -p "$TMP/stickydir"
chmod 1777 "$TMP/stickydir"
chk ls_sticky_exec "$("$B/ls_host_bin" -l "$TMP" | grep ' stickydir$' | cut -c1-10)" "drwxrwxrwt"
chmod 1756 "$TMP/stickydir"
chk ls_sticky_noexec "$("$B/ls_host_bin" -l "$TMP" | grep ' stickydir$' | cut -c1-10)" "drwxr-xrwT"
chmod 755 "$TMP/stickydir"

printf 'x' > "$TMP/mode"
chmod 644 "$TMP/mode"
"$B/chmod_host_bin" u+x "$TMP/mode"; chk chmod_ux "$(stat -c %a "$TMP/mode")" "744"
"$B/chmod_host_bin" go-r "$TMP/mode"; chk chmod_gor "$(stat -c %a "$TMP/mode")" "700"
"$B/chmod_host_bin" a=r "$TMP/mode"; chk chmod_ar "$(stat -c %a "$TMP/mode")" "444"
chmod 644 "$TMP/mode"
"$B/chmod_host_bin" a+X "$TMP/mode"; chk chmod_X_nonexec "$(stat -c %a "$TMP/mode")" "644"
"$B/chmod_host_bin" u+x "$TMP/mode"; chk chmod_X_base "$(stat -c %a "$TMP/mode")" "744"
"$B/chmod_host_bin" a+X "$TMP/mode"; chk chmod_X_exec "$(stat -c %a "$TMP/mode")" "755"
"$B/chmod_host_bin" a=rX "$TMP/mode"; chk chmod_rX_exec "$(stat -c %a "$TMP/mode")" "555"
mkdir -p "$TMP/mode.d"
chmod 700 "$TMP/mode.d"
"$B/chmod_host_bin" a+X "$TMP/mode.d"; chk chmod_X_dir "$(stat -c %a "$TMP/mode.d")" "711"
"$B/chmod_host_bin" u=rwX,g=rX,o= "$TMP/mode.d"; chk chmod_X_dir_eq "$(stat -c %a "$TMP/mode.d")" "750"
printf 'x' > "$TMP/mode2"
chmod 644 "$TMP/mode2"
"$B/chmod_host_bin" u=rwX,g=rX,o= "$TMP/mode2"; chk chmod_X_file_eq "$(stat -c %a "$TMP/mode2")" "640"

chk find_name "$("$B/find_host_bin" "$TMP/d" -name '*.txt' -type f | sed "s#$TMP/##" | tr '\n' ',')" "d/a.txt,d/b.txt,"
chk find_dir "$("$B/find_host_bin" "$TMP/d" -type d | sed "s#$TMP/##" | tr '\n' ',')" "d,d/sub,"

cp "$B/cu_host_bin" "$TMP/md5sum"
printf 'abc' > "$TMP/abc"
chk md5 "$("$TMP/md5sum" "$TMP/abc" | cut -d' ' -f1)" "900150983cd24fb0d6963f7d28e17f72"
cp "$B/cu_host_bin" "$TMP/sha256sum"
chk sha "$("$TMP/sha256sum" "$TMP/abc" | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
chk sha_stdin "$(printf 'abc' | "$TMP/sha256sum" | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

# ---- complete coreutils list (0.1.764) --------------------------------
# CU_BIN is a multi-call binary: a symlink named after the applet selects it.
CU="$B/cu_host_bin"
cu() { _app=$1; shift; ln -sf "$CU" "$TMP/$_app"; "$TMP/$_app" "$@"; }
TB="$B/tb_host"
tb() { _app=$1; shift; ln -sf "$TB" "$TMP/$_app"; "$TMP/$_app" "$@"; }

printf 'a\nb\n' > "$TMP/p1"
printf '1\n2\n' > "$TMP/p2"
chk paste "$(cu paste -d: "$TMP/p1" "$TMP/p2" | tr '\n' ',')" "a:1,b:2,"

printf 'k a\n' > "$TMP/j1"
printf 'k b\n' > "$TMP/j2"
chk join "$(cu join "$TMP/j1" "$TMP/j2")" "k a b"

printf 'a\nb\n' > "$TMP/c1"
printf 'b\nc\n' > "$TMP/c2"
chk comm_12 "$(cu comm -12 "$TMP/c1" "$TMP/c2")" "b"
chk comm_13 "$(cu comm -13 "$TMP/c1" "$TMP/c2")" "c"
chk comm_23 "$(cu comm -23 "$TMP/c1" "$TMP/c2")" "a"
chk comm_lines "$(cu comm "$TMP/c1" "$TMP/c2" | wc -l)" "3"

printf '1\n2\n3\n4\n5\n' > "$TMP/sf"
mkdir -p "$TMP/sp"
(cd "$TMP/sp" && cu split -l 2 "$TMP/sf" pre)
chk split_parts "$(ls "$TMP/sp" | tr '\n' ',')" "preaa,preab,preac,"
chk split_content "$(cat "$TMP/sp/preab" | tr '\n' ',')" "3,4,"

chk nl "$(printf 'a\nb\n' | tb nl | tr '\t\n' ':|')" "     1:a|     2:b|"
chk fold "$(printf 'abcdefg\n' | tb fold -w 3 | tr '\n' ',')" "abc,def,g,"
chk fmt "$(printf 'a   b\n' | tb fmt -w 20 | tr '\n' ',')" "a b,"
chk shuf "$(tb shuf -e c a b | sort | tr '\n' ',')" "a,b,c,"

chk timeout_ok "$(cu timeout 2 /bin/echo quick)" "quick"
chk timeout_bad "$(cu timeout abc /bin/echo x >/dev/null 2>&1; echo $?)" "125"
chk nice_run "$(cu nice -n 5 /bin/echo hi)" "hi"
chk nice_current "$(cu nice)" "0"
cu nice -n abc /bin/echo x >/dev/null 2>&1
chk nice_bad "$?" "125"

mkdir -p "$TMP/nh"
ln -sf "$CU" "$TMP/nohup"
(cd "$TMP/nh" && "$TMP/nohup" /bin/echo nhok >/dev/null 2>&1)
chk nohup_file "$(cat "$TMP/nh/nohup.out")" "nhok"

printf 'abcdef' > "$TMP/statf"
chk stat_size "$("$B/stat_host_bin" -c '%s' "$TMP/statf")" "6"
chk stat_name "$("$B/stat_host_bin" -c '%n' "$TMP/statf")" "$TMP/statf"

ln -sf target "$TMP/link"
chk readlink "$("$B/readlink_host_bin" "$TMP/link")" "target"
chk realpath "$(cd "$TMP" && cu realpath ./lines)" "$TMP/lines"

M=$(cu mktemp "$TMP/mt.XXXXXX")
if [ -f "$M" ]; then r=yes; else r=no; fi
chk mktemp_exists "$r" "yes"

chk seq "$(cu seq 2 4 | tr '\n' ',')" "2,3,4,"

"$B/expr_host_test" > "$TMP/expr.out" 2>&1
chk expr_rc "$?" "0"
chk expr_ok "$(tail -n 1 "$TMP/expr.out")" "CXX EXPR TEST OK"

cu test -f "$TMP/lines"; chk test_file "$?" "0"
cu test -d "$TMP"; chk test_dir "$?" "0"
cu test -s "$TMP/lines"; chk test_nonempty "$?" "0"
cu test -z ""; chk test_empty "$?" "0"
cu test -n "x"; chk test_nonzero "$?" "0"
cu test ! -e "$TMP/missing"; chk test_not "$?" "0"
cu test abc '<' abd; chk test_str_lt "$?" "0"
cu test abc '>' abb; chk test_str_gt "$?" "0"
cu test 3 -eq 3; chk test_eq "$?" "0"
cu test 3 -ne 4; chk test_ne "$?" "0"
cu test 2 -lt 3; chk test_lt "$?" "0"
cu test 3 -le 3; chk test_le "$?" "0"
cu test 4 -gt 3; chk test_gt "$?" "0"
cu test 4 -ge 4; chk test_ge "$?" "0"
cu test a = a -a 2 -le 2; chk test_and "$?" "0"
cu test a = b -o 1 -ne 2; chk test_or "$?" "0"
cu test '(' 1 -eq 1 ')'; chk test_paren "$?" "0"
cu '[' a '=' a ']'; chk test_bracket "$?" "0"
mkfifo "$TMP/fifo"
cu test -p "$TMP/fifo"; chk test_fifo "$?" "0"
cu test -f "$TMP/fifo"; chk test_fifo_not_file "$?" "1"
# 0.1.823: -r -w -x, brackets and all comparison operators.
printf 'x' > "$TMP/tperm"
chmod 755 "$TMP/tperm"
cu test -r "$TMP/tperm"; chk test_readable "$?" "0"
cu test -w "$TMP/tperm"; chk test_writable "$?" "0"
cu test -x "$TMP/tperm"; chk test_exec "$?" "0"
chmod 644 "$TMP/tperm"
cu test -x "$TMP/tperm"; chk test_not_exec "$?" "1"
cu '[' -f "$TMP/lines" ']'; chk bracket_file "$?" "0"
cu '[' -d "$TMP" -a -r "$TMP/lines" ']'; chk bracket_and "$?" "0"
cu '[' -z "" ']'; chk bracket_z "$?" "0"
cu '[' -n "abc" ']'; chk bracket_n "$?" "0"
cu '[' 5 -lt 6 ']'; chk bracket_int "$?" "0"
cu '[' abc '!=' abd ']'; chk bracket_ne_str "$?" "0"

# ---- unixcu2 additions (0.1.797): sed, cut, tr, diff -u, sort keys, ln -s ---
printf 'one two\nthree four\n' > "$TMP/cu2.in"
printf 'a:b:c\nd:e:f\n' > "$TMP/cu2.col"
chk cut_f2 "$(cu cut -d: -f2 "$TMP/cu2.col" | tr '\n' ',')" "b,e,"
chk cut_f13 "$(cu cut -d: -f1,3 "$TMP/cu2.col" | tr '\n' ',')" "a:c,d:f,"
printf 'hello\n' > "$TMP/cu2.tr"
chk tr_upper "$(cu tr 'a-z' 'A-Z' < "$TMP/cu2.tr")" "HELLO"
chk tr_del "$(printf 'a1b2\n' | cu tr -d '0-9')" "ab"
chk tr_squeeze "$(printf 'aabbcc\n' | cu tr -s 'a')" "abbcc"
"$B/sed_host_bin" 's/o/0/g' "$TMP/cu2.in" > "$TMP/cu2.s1"
chk sed_subst "$(head -n 1 "$TMP/cu2.s1")" "0ne tw0"
chk sed_n2 "$("$B/sed_host_bin" -n '2p' "$TMP/cu2.in")" "three four"
chk sed_two_e "$("$B/sed_host_bin" -n -e '1s/one/ONE/p' -e '2s/three/THREE/p' "$TMP/cu2.in" | tr '\n' ',')" "ONE two,THREE four,"
cp "$TMP/cu2.in" "$TMP/cu2.inplace"
"$B/sed_host_bin" -i 's/one/uno/' "$TMP/cu2.inplace"
chk sed_inplace "$(head -n 1 "$TMP/cu2.inplace")" "uno two"
printf 'a\nb\nc\n' > "$TMP/cu2.du1"
printf 'a\nB\nc\n' > "$TMP/cu2.du2"
chk diff_plain "$(cu diff "$TMP/cu2.du1" "$TMP/cu2.du2" | tr '\n' '|')" "2c2|< b|---|> B|"
chk diff_u_hdr "$(cu diff -u "$TMP/cu2.du1" "$TMP/cu2.du2" | grep -c '^@@ -1,3 +1,3 @@')" "1"
chk diff_u_del "$(cu diff -u "$TMP/cu2.du1" "$TMP/cu2.du2" | grep -c '^-b$')" "1"
chk diff_u_add "$(cu diff -u "$TMP/cu2.du1" "$TMP/cu2.du2" | grep -c '^+B$')" "1"
chk diff_u_same "$(cu diff -u "$TMP/cu2.du1" "$TMP/cu2.du1" | wc -l)" "0"
cu diff -u "$TMP/cu2.du1" "$TMP/cu2.du2" >/dev/null; chk diff_u_rc "$?" "1"
printf 'a 2 x\nb 10 y\na 2 z\n' > "$TMP/cu2.key"
chk sort_ku "$("$B/sort_host_bin" -k2,2 -n -u "$TMP/cu2.key" | tr '\n' '|')" "a 2 x|b 10 y|"
chk sort_knr "$("$B/sort_host_bin" -k 2 -n -r "$TMP/cu2.key" | head -n 1)" "b 10 y"
"$B/ln_host_bin" -s target "$TMP/cu2.lnk"
chk ln_s "$("$B/readlink_host_bin" "$TMP/cu2.lnk")" "target"
printf 'abcdef' > "$TMP/cu2.stat"
"$B/chmod_host_bin" 640 "$TMP/cu2.stat"
chk stat_mode "$("$B/stat_host_bin" -c '%a' "$TMP/cu2.stat")" "640"
chk stat_size2 "$("$B/stat_host_bin" -c '%s' "$TMP/cu2.stat")" "6"
chk stat_type "$("$B/stat_host_bin" -c '%F' "$TMP/cu2.stat")" "regular file"

# ---- base Unix next (0.1.804): uniq, od, xxd, base64, xargs, env -i ------
printf 'a\na\nb\nb\nb\nc\n' > "$TMP/uq"
chk uniq_basic "$(cu uniq "$TMP/uq" | tr '\n' ',')" "a,b,c,"
chk uniq_c "$(cu uniq -c "$TMP/uq" | tr '\n' ',')" "2 a,3 b,1 c,"
chk uniq_d "$(cu uniq -d "$TMP/uq" | tr '\n' ',')" "a,b,"
chk uniq_u "$(cu uniq -u "$TMP/uq")" "c"
printf 'ABC' > "$TMP/odf"
chk od_hex "$(cu od -An -tx1 "$TMP/odf" | tr -s ' ' | sed 's/^ //;s/ $//')" "41 42 43"
chk base64_enc "$(printf 'hello' | tb base64)" "aGVsbG8="
chk base64_dec "$(printf 'aGVsbG8=' | tb base64 -d)" "hello"
chk xxd_plain "$(printf 'ABC' | tb xxd -p)" "414243"
chk xxd_prefix "$(printf 'ABC' | tb xxd | head -n 1 | cut -d' ' -f1)" "00000000:"
chk xxd_hex "$(printf 'ABC' | tb xxd | head -n 1 | grep -c '414243')" "1"
chk xargs_n1 "$(printf 'a b c\n' | cu xargs -n 1 echo | tr '\n' ',')" "a,b,c,"
chk xargs_default "$(printf 'one two\n' | cu xargs | tr '\n' ',')" "one two,"
chk xargs_I "$(printf 'a\nb\n' | cu xargs -I@ echo 'x=@' | tr '\n' ',')" "x=a,x=b,"
chk xargs_0 "$(printf 'a b\0c d\0' | cu xargs -0 -n 1 echo | tr '\n' ',')" "a b,c d,"
MD=$(cu mktemp -d "$TMP/md.XXXXXX")
if [ -d "$MD" ]; then r=yes; else r=no; fi
chk mktemp_dir "$r" "yes"
chk timeout_zero "$(cu timeout 0 sleep 5 >/dev/null 2>&1; echo $?)" "124"
chk nice19 "$(cu nice -n 19 /bin/echo hi)" "hi"
chk env_i "$(FOO=bar "$B/env_host_bin" -i A=1 /usr/bin/env | sort | tr '\n' ',')" "A=1,"
chk env_i_empty "$(FOO=bar "$B/env_host_bin" -i /usr/bin/env | wc -l)" "0"
chk env_i_print "$(FOO=bar "$B/env_host_bin" -i A=1 B=2 | tr '\n' ',')" "A=1,B=2,"
chk env_set "$(FOO=bar "$B/env_host_bin" FOO=baz /usr/bin/env | grep '^FOO=')" "FOO=baz"
# Regression: inherited environment longer than the 16-entry kernel limit.
chk env_set_late "$(env D1=1 D2=2 D3=3 D4=4 D5=5 D6=6 D7=7 D8=8 D9=9 D10=10 D11=11 D12=12 D13=13 D14=14 D15=15 D16=16 D17=17 D18=18 D19=19 D20=20 FOO=bar "$B/env_host_bin" FOO=baz /usr/bin/env | grep '^FOO=')" "FOO=baz"
chk env_set_late2 "$(env D1=1 D2=2 D3=3 D4=4 D5=5 D6=6 D7=7 D8=8 D9=9 D10=10 D11=11 D12=12 D13=13 D14=14 D15=15 D16=16 D17=17 D18=18 D19=19 D20=20 FOO=bar "$B/env_host_bin" FOO=baz | grep '^FOO=')" "FOO=baz"

# Regression for the CI runner with more than 16 exported variables.
chk env_many "$(env -i a01=1 a02=2 a03=3 a04=4 a05=5 a06=6 a07=7 a08=8 \
    a09=9 a10=10 a11=11 a12=12 a13=13 a14=14 a15=15 a16=16 \
    a17=17 a18=18 a19=19 a20=20 \
    "$B/env_host_bin" a20=changed /usr/bin/env | grep '^a20=')" "a20=changed"

# ---- 0.1.819 : sort -t/-k bornes, uniq/cut/tr classes, find, xargs ----
printf 'b:2\na:10\nc:1\n' > "$TMP/sk"
chk sort_t_k2n "$("$B/sort_host_bin" -t: -k2,2n "$TMP/sk" | tr '\n' '|')" "c:1|b:2|a:10|"
chk sort_t_k2n_attached "$("$B/sort_host_bin" -t: -k2,2n "$TMP/sk" | head -n 1)" "c:1"
chk sort_t_k2nr "$("$B/sort_host_bin" -t: -k2,2nr "$TMP/sk" | tr '\n' '|')" "a:10|b:2|c:1|"
chk sort_t_sep "$(printf 'x:2\ny:1\n' | "$B/sort_host_bin" -t : -k 2,2n | tr '\n' '|')" "y:1|x:2|"
printf 'x b\ny a\nz c\n' > "$TMP/sk2"
chk sort_k1_1 "$("$B/sort_host_bin" -k1,1 "$TMP/sk2" | tr '\n' '|')" "x b|y a|z c|"
printf 'xb\nya\nzc\n' > "$TMP/sk3"
chk sort_k_char "$("$B/sort_host_bin" -k1.2 "$TMP/sk3" | tr '\n' '|')" "ya|xb|zc|"
chk sort_k_bounds "$(printf 'a 10 z\nb 2 y\n' | "$B/sort_host_bin" -k2,2n | tr '\n' '|')" "b 2 y|a 10 z|"
chk sort_h2 "$(printf '2K\n1M\n500\n' | "$B/sort_host_bin" -h | tr '\n' '|')" "500|2K|1M|"
chk sort_neg "$(printf '%s\n' -3 2 -10 | "$B/sort_host_bin" -n | tr '\n' '|')" "-10|-3|2|"
printf 'a\na\nb\nb\nb\nc\n' > "$TMP/uq2"
chk uniq_cd "$(cu uniq -c -d "$TMP/uq2" | tr '\n' '|')" "2 a|3 b|"
chk uniq_cu "$(cu uniq -c -u "$TMP/uq2" | tr '\n' '|')" "1 c|"
printf 'a:b:c:d\n' > "$TMP/cut2"
chk cut_order "$(cu cut -d: -f 4,2 "$TMP/cut2")" "b:d"
chk cut_range "$(cu cut -d: -f 2-3 "$TMP/cut2")" "b:c"
chk cut_list_open "$(cu cut -d: -f 2- "$TMP/cut2")" "b:c:d"
chk tr_class_lower "$(printf 'AbC\n' | cu tr '[:upper:]' '[:lower:]')" "abc"
chk tr_class_delete "$(printf 'Hello World 123\n' | cu tr -d '[:digit:]')" "Hello World "
chk tr_class_squeeze "$(printf 'aaBBcc  dd\n' | cu tr -s '[:lower:]')" "aBBc  d"
chk tr_class_space "$(printf 'a  b   c\n' | cu tr -s '[:space:]')" "a b c"
chk tr_ds "$(printf 'x a y  z\n' | cu tr -ds 'a' ' ')" "x y z"
chk xargs_n2 "$(printf 'a b c\n' | cu xargs -n 2 echo | tr '\n' ',')" "a b,c,"
chk xargs_I_line "$(printf 'one two\n' | cu xargs -I@ echo '[@]')" "[one two]"
mkdir -p "$TMP/findp/sub/deep"
printf '12345' > "$TMP/findp/five.bin"
printf 'x' > "$TMP/findp/sub/one.txt"
printf 'y' > "$TMP/findp/sub/deep/two.txt"
chk find_path "$("$B/find_host_bin" "$TMP/findp" -path '*/sub/*' -type f | sed "s#$TMP/##" | tr '\n' ',')" "findp/sub/deep/two.txt,findp/sub/one.txt,"
chk find_size "$("$B/find_host_bin" "$TMP/findp" -type f -size 5c | sed "s#$TMP/##")" "findp/five.bin"
chk find_size_plus "$("$B/find_host_bin" "$TMP/findp" -type f -size +1c | wc -l | tr -d ' ')" "1"
chk find_maxdepth "$("$B/find_host_bin" "$TMP/findp" -maxdepth 1 -type f | sed "s#$TMP/##" | tr '\n' ',')" "findp/five.bin,"
chk find_mtime "$("$B/find_host_bin" "$TMP/findp" -type f -mtime 0 | wc -l | tr -d ' ')" "3"
chk find_exec "$("$B/find_host_bin" "$TMP/findp" -name 'five.bin' -exec echo FOUND '{}' ';' | sed "s#$TMP/##")" "FOUND findp/five.bin"

# ---- 0.1.822 : empreintes, base64, head/tail, split/csplit, dd, wc, du/df, id ------
printf 'abc' > "$TMP/h1"
printf 'bin\000\377data\n' > "$TMP/h2"
: > "$TMP/h3"
head -c 1200000 /dev/zero | tr '\0' a > "$TMP/hbig"
for algo in md5sum sha1sum sha256sum; do
    for f in h1 h2 h3 hbig; do
        sys=$(/usr/bin/$algo "$TMP/$f" | cut -d' ' -f1)
        chk ${algo}_$f "$(cu $algo "$TMP/$f" | cut -d' ' -f1)" "$sys"
    done
    /usr/bin/$algo "$TMP/h1" "$TMP/h2" > "$TMP/$algo.sums"
    chk ${algo}_check "$(cu $algo -c "$TMP/$algo.sums" | tr '\n' ',')" "$TMP/h1: OK,$TMP/h2: OK,"
    chk ${algo}_quiet "$(cu $algo -c --quiet "$TMP/$algo.sums" | wc -l | tr -d ' ')" "0"
    cp "$TMP/$algo.sums" "$TMP/$algo.bad"
    sed 's/^./0/' "$TMP/$algo.sums" > "$TMP/$algo.bad"
    chk ${algo}_check_bad "$(cu $algo -c "$TMP/$algo.bad" >/dev/null 2>&1; echo $?)" "1"
done
chk hash_format "$(cu sha256sum "$TMP/h1")" "$(/usr/bin/sha256sum "$TMP/h1")"
chk sha1_stdin "$(printf 'abc' | cu sha1sum | cut -d' ' -f1)" "$(printf 'abc' | /usr/bin/sha1sum | cut -d' ' -f1)"

# base64 : -w 0, -d, '-' stdin
chk b64_w0 "$(printf 'hello' | tb base64 -w 0 | od -An -tx1 | tr -d ' \n')" "614756736247383d"
chk b64_w0_long "$(head -c 200 /dev/zero | tr '\0' a | tb base64 -w 0 | wc -l | tr -d ' ')" "0"
chk b64_dash "$(printf 'hello' | tb base64 - | tr -d '\n')" "aGVsbG8="
chk b64_enc "$(printf 'hello' | tb base64 | tr -d '\n')" "aGVsbG8="
chk b64_dec "$(printf 'aGVsbG8=' | tb base64 -d)" "hello"
chk b64_roundtrip "$(head -c 300 /dev/zero | tr '\0' z | tb base64 -w 0 | tb base64 -d -w 0 | wc -c | tr -d ' ')" "300"

# head/tail -q -v et tail -f
chk head_default_one "$("$B/head_host_bin" -n 1 "$TMP/lines")" "a"
chk head_v_one "$("$B/head_host_bin" -v -n 1 "$TMP/lines" | tr '\n' ',')" "==> $TMP/lines <==,a,"
chk head_q_multi "$("$B/head_host_bin" -q -n 1 "$TMP/lines" "$TMP/lines" | tr '\n' ',')" "a,a,"
chk tail_v_one "$("$B/tail_host_bin" -v -n 1 "$TMP/lines" | tr '\n' ',')" "==> $TMP/lines <==,d,"
chk tail_q_multi "$("$B/tail_host_bin" -q -n 1 "$TMP/lines" "$TMP/lines" | tr '\n' ',')" "d,d,"
printf 'first\n' > "$TMP/grow"
"$B/tail_host_bin" -f "$TMP/grow" > "$TMP/grow.out" &
tpid=$!
sleep 0.2
printf 'second\n' >> "$TMP/grow"
sleep 0.4
kill "$tpid" 2>/dev/null
wait "$tpid" 2>/dev/null
chk tail_f "$(cat "$TMP/grow.out" | tr '\n' ',')" "first,second,"

# split -n/-d et csplit /re/ {N}
mkdir -p "$TMP/sp2" "$TMP/cs"
printf 'abcdefghij' > "$TMP/sp2/in"
(cd "$TMP/sp2" && cu split -n 3 in part)
chk split_n_count "$(ls "$TMP/sp2" | grep -c '^part')" "3"
chk split_n_cat "$(cat "$TMP/sp2/partaa" "$TMP/sp2/partab" "$TMP/sp2/partac")" "abcdefghij"
(cd "$TMP/sp2" && printf 'a\nb\nc\nd\n' | cu split -l 2 -d - num)
chk split_d_num "$(ls "$TMP/sp2" | grep '^num' | tr '\n' ',')" "num00,num01,"
chk split_d_cat "$(cat "$TMP/sp2/num00" "$TMP/sp2/num01" | tr '\n' ',')" "a,b,c,d,"
printf 'aa\nbb\ncc\ndd\nee\n' > "$TMP/cs/in"
(cd "$TMP/cs" && cu csplit in '/^[bc]/' '{1}')
chk csplit_files "$(ls "$TMP/cs" | grep '^xx' | tr '\n' ',')" "xx00,xx01,xx02,"
chk csplit_xx00 "$(cat "$TMP/cs/xx00" | tr '\n' ',')" "aa,"
chk csplit_xx01 "$(cat "$TMP/cs/xx01" | tr '\n' ',')" "bb,"
chk csplit_xx02 "$(cat "$TMP/cs/xx02" | tr '\n' ',')" "cc,dd,ee,"

# dd bs/count/skip/conv=notrunc
printf 'abcdefgh' > "$TMP/dd.in"
chk dd_bs_count "$(cu dd if="$TMP/dd.in" bs=3 count=2 status=none)" "abcdef"
chk dd_skip "$(cu dd if="$TMP/dd.in" bs=3 skip=1 count=1 status=none)" "def"
printf 'abcdef' > "$TMP/dd.out"
printf 'XY' > "$TMP/dd.two"
cu dd if="$TMP/dd.two" of="$TMP/dd.out" bs=2 count=1 conv=notrunc status=none
chk dd_notrunc "$(cat "$TMP/dd.out")" "XYcdef"

# wc -l -w -c -m et total
printf 'a b\nc\n' > "$TMP/w1"
printf '\303\251x\n' > "$TMP/w2"
chk wc_l "$("$B/wc_host_bin" -l "$TMP/w1" | awk '{print $1}')" "2"
chk wc_w "$("$B/wc_host_bin" -w "$TMP/w1" | awk '{print $1}')" "3"
chk wc_c "$("$B/wc_host_bin" -c "$TMP/w2" | awk '{print $1}')" "4"
chk wc_m "$("$B/wc_host_bin" -m "$TMP/w2" | awk '{print $1}')" "3"
chk wc_total "$("$B/wc_host_bin" -l -c "$TMP/w1" "$TMP/w2" | tail -n 1 | awk '{print $1, $2}')" "3 10"

# tee -a, du -s -h, df -h
printf 'one\n' | "$B/tee_host_bin" "$TMP/tee.out" >/dev/null
printf 'two\n' | "$B/tee_host_bin" -a "$TMP/tee.out" >/dev/null
chk tee_append "$(cat "$TMP/tee.out" | tr '\n' ',')" "one,two,"
mkdir -p "$TMP/dud"
head -c 2048 /dev/zero | tr '\0' a > "$TMP/dud/f"
chk du_s "$("$B/du_host_bin" -s "$TMP/dud" | wc -l | tr -d ' ')" "1"
chk du_h "$("$B/du_host_bin" -s -h "$TMP/dud" | cut -f1)" "2.0K"
mkdir -p "$TMP/dus/target"
printf 'x' > "$TMP/dus/target/f"
ln -s target "$TMP/dus/link"
chk du_follow_link "$("$B/du_host_bin" -s -L "$TMP/dus/link" | cut -f2)" "$TMP/dus/link"
chk du_follow_size "$("$B/du_host_bin" -s -L "$TMP/dus/link" | awk '{print ($1 > 0)}')" "1"
chk df_h "$("$B/df_host_bin" -h | head -n 1 | grep -c '%')" "1"
# 0.1.840 : ls -l shows char devices with major, minor; /dev/null and /dev/zero read.
chk ls_dev_null_type "$("$B/ls_host_bin" -l /dev/null | grep -c '^c.*1, 3')" "1"
chk ls_dev_zero_rdev "$("$B/ls_host_bin" -l /dev/zero | grep -c '1, 5')" "1"
chk cat_dev_null "$("$B/cat_host_bin" /dev/null | wc -c | tr -d ' ')" "0"
chk dd_dev_zero "$(dd if=/dev/zero bs=4 count=1 2>/dev/null | wc -c | tr -d ' ')" "4"
chk mknod_usage "$("$B/mknod_host_bin" 2>&1 | grep -c usage)" "1"
chk mknod_badtype "$("$B/mknod_host_bin" /dev/x z 1 3 2>&1 | grep -c invalid)" "1"

# env, printenv, id, whoami, uname -a, sleep fractions
chk env_cmd "$("$B/env_host_bin" FOO=envtest /usr/bin/env | grep '^FOO=')" "FOO=envtest"
chk printenv "$(FOO=printtest tb printenv FOO)" "printtest"
chk id_uid "$("$B/id_host_bin" -u)" "$(id -u)"
chk id_fmt "$("$B/id_host_bin" | grep -c 'uid=')" "1"
chk whoami_last "$("$B/whoami_host_bin" | tail -n 1 | wc -l | tr -d ' ')" "1"
chk uname_a "$("$B/uname_host_bin" -a | cut -d' ' -f1)" "Linux"
chk uname_r "$("$B/uname_host_bin" -r)" "0.1.830"
t0=$(date +%s%N)
"$B/sleep_host_bin" 0.15
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
if [ "$ms" -ge 100 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL sleep_frac ms=$ms"; fi

# 0.1.822 : base64 -w 0 garde le saut final par defaut et -d accepte stdin.
chk b64_default_wrap "$(printf 'hello' | tb base64 | wc -l | tr -d ' ')" "1"
# ---- 0.1.823 : sort -f/-c/long lines, tr -c, uniq -i/-f, xargs -r, find -delete ----
printf 'b\nA\nc\na\n' > "$TMP/sf"
chk sort_fold "$("$B/sort_host_bin" -f "$TMP/sf" | tr '\n' '|')" "A|a|b|c|"
printf 'a\nb\nc\n' > "$TMP/sok"
chk sort_check_ok "$("$B/sort_host_bin" -c "$TMP/sok" 2>/dev/null; echo $?)" "0"
chk sort_check_bad "$("$B/sort_host_bin" -c "$TMP/sf" 2>/dev/null; echo $?)" "1"
python3 -c "print('x'*300); print('a'*300)" > "$TMP/slong" 2>/dev/null || {
    printf '%0300d\n%0300d\n' 0 0 > "$TMP/slong"
}
chk sort_long_lines "$("$B/sort_host_bin" "$TMP/slong" | wc -l | tr -d ' ')" "2"
chk sort_long_head "$("$B/sort_host_bin" "$TMP/slong" | head -n 1 | wc -c | tr -d ' ')" "301"
chk tr_complement "$(printf 'a1b2c3\n' | cu tr -cd '[:digit:]')" "123"
chk tr_comp_squeeze "$(printf 'hello world\n' | cu tr -cs 'a-z' '\n' | tr '\n' '|')" "hello|world|"
printf 'a\nA\nb\n' > "$TMP/ucase"
chk uniq_ignore_case "$(cu uniq -i "$TMP/ucase" | tr '\n' '|')" "a|b|"
printf '1 x\n2 x\n3 y\n' > "$TMP/ufield"
chk uniq_skip_field "$(cu uniq -f1 "$TMP/ufield" | tr '\n' '|')" "1 x|3 y|"
chk xargs_no_run_empty "$(printf '' | cu xargs -r echo | wc -l | tr -d ' ')" "0"
mkdir -p "$TMP/fdel/sub/deep"
printf 'x' > "$TMP/fdel/sub/deep/f"
printf 'y' > "$TMP/fdel/sub/g"
"$B/find_host_bin" "$TMP/fdel" -delete </dev/null 2>"$TMP/err"
chk find_delete_rc "$?" "0"
if [ -e "$TMP/fdel" ]; then chk find_delete_gone "exists" "gone"; else pass=$((pass + 1)); fi

# ---- 0.1.823 : ps (table noyau), dmesg (/proc/kmsg), which ----------------
cat > "$TMP/kmsg" <<'EOF'
[    0.000] serial: windclone boot
[    0.250] proc: shell pid 1
EOF
chk dmesg_line1 "$(WC_HOST_KMSG="$TMP/kmsg" "$B/dmesg_host_bin" | grep -c 'windclone boot')" "1"
chk dmesg_line2 "$(WC_HOST_KMSG="$TMP/kmsg" "$B/dmesg_host_bin" | grep -c 'shell pid 1')" "1"
chk dmesg_rc "$(WC_HOST_KMSG="$TMP/kmsg" "$B/dmesg_host_bin" >/dev/null; echo $?)" "0"
PSOUT=$("$B/ps_host_bin")
chk ps_header "$(printf '%s\n' "$PSOUT" | head -n 1 | tr -s ' ' | sed 's/^ //')" "PID PPID USER STAT VSZ RSS TIME COMMAND"
chk ps_rows "$(printf '%s\n' "$PSOUT" | wc -l | tr -d ' ')" "4"
chk ps_sleep "$(printf '%s\n' "$PSOUT" | awk '$4=="S" && $8=="sleep"' | wc -l | tr -d ' ')" "1"
chk ps_zombie "$(printf '%s\n' "$PSOUT" | awk '$4=="Z" && $8=="defunct"' | wc -l | tr -d ' ')" "1"
chk ps_time_colon "$(printf '%s\n' "$PSOUT" | sed -n 2p | awk '{print $7}' | grep -c ':')" "1"
chk ps_vsz_num "$(printf '%s\n' "$PSOUT" | awk 'NR>1 && $5 ~ /^[0-9]+$/ && $5 > 0' | wc -l | tr -d ' ')" "3"
chk ps_aux_header "$("$B/ps_host_bin" aux | head -n 1 | tr -s ' ' | sed 's/^ //')" "PID PPID USER STAT VSZ RSS TIME COMMAND"
chk ps_ef_header "$("$B/ps_host_bin" -ef | head -n 1 | tr -s ' ' | sed 's/^ //')" "PID PPID USER STAT VSZ RSS TIME COMMAND"
chk ps_ef_rows "$("$B/ps_host_bin" -ef | wc -l | tr -d ' ')" "4"
mkdir -p "$TMP/wbin"
printf '#!/bin/sh\necho tool\n' > "$TMP/wbin/mytool"
chmod 755 "$TMP/wbin/mytool"
chk which_found "$(PATH="$TMP/wbin:$PATH" "$B/which_host_bin" mytool)" "$TMP/wbin/mytool"
PATH="$TMP/wbin:$PATH" "$B/which_host_bin" no_such_tool_xyz >/dev/null 2>&1
chk which_missing "$?" "1"

# ---- 0.1.830 : pstree, pgrep, pkill, renice, nice with real priority -------
PST=$("$B/pstree_host_bin" -p)
chk pstree_root "$(printf '%s\n' "$PST" | head -n 1 | grep -c '^ps(')" "1"
chk pstree_sleep "$(printf '%s\n' "$PST" | grep -c '^  sleep(4001)$')" "1"
chk pstree_defunct "$(printf '%s\n' "$PST" | grep -c '^  defunct(4002)$')" "1"
chk pstree_root_arg "$("$B/pstree_host_bin" 4001)" "sleep"
"$B/pstree_host_bin" 99999 >/dev/null 2>&1
chk pstree_missing "$?" "1"
chk pgrep_sleep "$("$B/pgrep_host_bin" sleep)" "4001"
chk pgrep_l "$("$B/pgrep_host_bin" -l sleep)" "4001 sleep"
chk pgrep_f "$("$B/pgrep_host_bin" -f defunct)" "4002"
"$B/pgrep_host_bin" -x sle >/dev/null 2>&1
chk pgrep_x_no "$?" "1"
"$B/pgrep_host_bin" no_such_proc_xyz >/dev/null 2>&1
chk pgrep_none "$?" "1"
chk pgrep_ere "$("$B/pgrep_host_bin" 'sleep|defunct' | tr '\n' ',')" "4001,4002,"
chk pgrep_ere_x "$("$B/pgrep_host_bin" -x 'sle+p')" "4001"

sleep 30 &
SP=$!
chk pgrep_real "$(WC_HOST_PROC_PID=$SP WC_HOST_PROC_NAME=wcsleeper "$B/pgrep_host_bin" -x wcsleeper)" "$SP"
chk pgrep_real_l "$(WC_HOST_PROC_PID=$SP WC_HOST_PROC_NAME=wcsleeper "$B/pgrep_host_bin" -l wcsleeper)" "$SP wcsleeper"
WC_HOST_PROC_PID=$SP WC_HOST_PROC_NAME=wcsleeper "$B/pkill_host_bin" -TERM wcsleeper
prc=$?
wait "$SP"
st=$?
chk pkill_real "$prc/$st" "0/143"
"$B/pkill_host_bin" no_such_proc_xyz >/dev/null 2>&1
chk pkill_none "$?" "1"

chk nice_current0 "$(cu nice)" "0"
chk renice_zero "$("$B/renice_host_bin" 0 4001)" "4001: old priority 0, new priority 0"
chk renice_nice10 "$("$B/renice_host_bin" 10 4001)" "4001: old priority 0, new priority 3"
chk renice_nice19 "$("$B/renice_host_bin" -n 19 4001)" "4001: old priority 0, new priority 7"
chk renice_neg10 "$("$B/renice_host_bin" -n -10 4001)" "4001: old priority 0, new priority -2"
"$B/renice_host_bin" 5 99999 >/dev/null 2>&1
chk renice_missing "$?" "1"

# ---- 0.1.831 : sort, uniq, cut, tr, paste, diff, patch ---------------
printf 'a:2\nb:10\nc:1\na:2\n' > "$TMP/sflags"
chk sort_nrtku "$("$B/sort_host_bin" -t: -k2,2 -n -r -u "$TMP/sflags" | tr '\n' '|')" "b:10|a:2|c:1|"
printf 'abcdef\n' > "$TMP/cutc"
chk cut_chars "$(cu cut -c 2-4 "$TMP/cutc")" "bcd"
chk cut_chars_list "$(cu cut -c 1,6 "$TMP/cutc")" "af"
chk paste_tab "$(cu paste "$TMP/p1" "$TMP/p2" | tr '\t\n' ':,')" "a:1,b:2,"
chk tr_range "$(printf 'abc\n' | cu tr 'a-c' 'A-C')" "ABC"
printf 'a\nb\n' > "$TMP/d1"
cp "$TMP/d1" "$TMP/d2"
printf 'a\nB\n' > "$TMP/d3"
cu diff -u "$TMP/d1" "$TMP/d2" >/dev/null
chk diff_same_rc "$?" "0"
cu diff -u "$TMP/d1" "$TMP/d3" >/dev/null
chk diff_diff_rc "$?" "1"
mkdir -p "$TMP/pd/a" "$TMP/pd/b"
printf 'one\ntwo\nthree\n' > "$TMP/pd/a/f"
printf 'one\nTWO\nthree\nfour\n' > "$TMP/pd/b/f"
printf 'one\ntwo\nthree\n' > "$TMP/pd/f"
( cd "$TMP/pd" && cu diff -u a/f b/f > "$TMP/pd/change.diff" )
tb patch -d "$TMP/pd" -p1 -i "$TMP/pd/change.diff" >/dev/null 2>&1
chk patch_apply_rc "$?" "0"
chk patch_applied "$(cat "$TMP/pd/f" | tr '\n' ',')" "one,TWO,three,four,"

# ---- 0.1.868 : uniq / cut acceptent des lignes de plus de 512 octets ------
python3 - <<'PYEOF' > "$TMP/longlines"
line = 'a' * 700 + 'Z' * 50 + 'b' * 300
print(line)
print(line)
print(line[:-1] + 'c')
PYEOF
chk uniq_long_count "$(cu uniq -c "$TMP/longlines" | awk '{print $1}' | tr '\n' ',' )" "2,1,"
chk uniq_long_len "$(cu uniq "$TMP/longlines" | head -n 1 | wc -c)" "1051"
chk cut_long_c "$(cu cut -c 700-701,1050 "$TMP/longlines" | head -n 1)" "aZb"
chk cut_long_f "$(cu cut -dZ -f1 "$TMP/longlines" | head -n 1 | wc -c)" "701"

# ---- 0.1.871 : od types 2/4/8 octets, -An, adresse finale ------
printf 'ABCDEFGHIJKLMNOPQRST' > "$TMP/od20"
chk od_tx2 "$(cu od -tx2 "$TMP/od20" | tr '\n' '|')" "0000000 4241 4443 4645 4847 4a49 4c4b 4e4d 504f|0000020 5251 5453|0000024|"
chk od_tx4 "$(cu od -tx4 "$TMP/od20" | tr '\n' '|')" "0000000 44434241 48474645 4c4b4a49 504f4e4d|0000020 54535251|0000024|"
chk od_to2 "$(cu od -to2 "$TMP/od20" | tr '\n' '|')" "0000000 041101 042103 043105 044107 045111 046113 047115 050117|0000020 051121 052123|0000024|"
chk od_tu2 "$(cu od -tu2 "$TMP/od20" | tr '\n' '|')" "0000000 16961 17475 17989 18503 19017 19531 20045 20559|0000020 21073 21587|0000024|"
chk od_td2 "$(cu od -td2 "$TMP/od20" | tr '\n' '|')" "0000000  16961  17475  17989  18503  19017  19531  20045  20559|0000020  21073  21587|0000024|"
chk od_an_tx2 "$(printf ABCDE | cu od -An -tx2 | tr '\n' '|')" " 4241 4443 0045|"
chk od_an_tx4 "$(printf ABCDE | cu od -An -tx4 | tr '\n' '|')" " 44434241 00000045|"
chk od_an_td2 "$(printf ABCDE | cu od -An -td2 | tr '\n' '|')" "  16961  17475     69|"
chk od_an_tc "$(printf ABC | cu od -An -tc | tr '\n' '|')" "   A   B   C|"
chk od_td_neg "$(printf '\377' | cu od -An -td1 | tr '\n' '|')" "   -1|"
cu od -tz2 "$TMP/od20" >/dev/null 2>&1
chk od_bad_type "$?" "1"

# ---- 0.1.879 : printf %s ne tronque plus les arguments longs ------
LONG=$(python3 -c "print('a'*700+'ZZ'+'b'*348)")
chk printf_long_s "$(cu printf '%s\n' "$LONG" | wc -c | tr -d ' ')" "1051"
chk printf_long_two "$(cu printf '%s\n%s\n' "$LONG" "$LONG" | wc -l | tr -d ' ')" "2"

echo "coreutils host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
