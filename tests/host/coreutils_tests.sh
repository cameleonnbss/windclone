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

printf 'x' > "$TMP/mode"
chmod 644 "$TMP/mode"
"$B/chmod_host_bin" u+x "$TMP/mode"; chk chmod_ux "$(stat -c %a "$TMP/mode")" "744"
"$B/chmod_host_bin" go-r "$TMP/mode"; chk chmod_gor "$(stat -c %a "$TMP/mode")" "700"
"$B/chmod_host_bin" a=r "$TMP/mode"; chk chmod_ar "$(stat -c %a "$TMP/mode")" "444"

chk find_name "$("$B/find_host_bin" "$TMP/d" -name '*.txt' -type f | sed "s#$TMP/##" | tr '\n' ',')" "d/a.txt,d/b.txt,"
chk find_dir "$("$B/find_host_bin" "$TMP/d" -type d | sed "s#$TMP/##" | tr '\n' ',')" "d,d/sub,"

cp "$B/cu_host_bin" "$TMP/md5sum"
printf 'abc' > "$TMP/abc"
chk md5 "$("$TMP/md5sum" "$TMP/abc" | cut -d' ' -f1)" "900150983cd24fb0d6963f7d28e17f72"
cp "$B/cu_host_bin" "$TMP/sha256sum"
chk sha "$("$TMP/sha256sum" "$TMP/abc" | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
chk sha_stdin "$(printf 'abc' | "$TMP/sha256sum" | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

echo "coreutils host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
