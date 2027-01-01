#!/bin/sh
# Host functional tests for the toybox-derived /bin/tb applets (0.1.614).
# build/tb_host is compiled with -DWC_HOST against tests/host/wc_host.c and
# installed under applet names by symlink so argv[0] selects the tool.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
TMP=$(mktemp -d /tmp/wc_toy_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/bin"
for n in xxd readelf patch base64 base32 rev tac nl fold fmt strings cmp \
         expand factor shuf free uptime printenv unlink clear usleep \
         hexdump hd unexpand uuencode uudecode dos2unix unix2dos cksum crc32 \
         truncate tsort pidof; do
    ln -sf "$B/tb_host" "$TMP/bin/$n"
done
TB="$TMP/bin"
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
chk base64 "$(printf 'hello\n' | "$TB/base64" | tr '\n' '|')" "aGVsbG8K|"
chk base64_wrap "$(printf 'hello\n' | "$TB/base64" -w 4 | tr '\n' '|')" "aGVs|bG8K|"
chk base64_dec "$(printf 'aGVsbG8K' | "$TB/base64" -d)" "hello"
chk base64_rt "$(printf 'Hello, WindClone!\n' | "$TB/base64" | "$TB/base64" -d | tr '\n' '|')" "Hello, WindClone!|"
chk base32_pad "$(printf 'hello\n' | "$TB/base32")" "NBSWY3DPBI======"
chk base32_rt "$(printf 'Hello, WindClone!\n' | "$TB/base32" | "$TB/base32" -d | tr '\n' '|')" "Hello, WindClone!|"
chk rev "$(printf 'abc\ndef\n' | "$TB/rev" | tr '\n' ',')" "cba,fed,"
chk tac "$(printf 'a\nb\nc\n' | "$TB/tac" | tr '\n' ',')" "c,b,a,"
chk nl "$(printf 'a\nb\n' | "$TB/nl" | tr '\t\n' ':|')" "     1:a|     2:b|"
chk nl_b "$(printf 'a\n\nb\n' | "$TB/nl" -b a | tr '\t\n' ':|')" "     1:a|     2:|     3:b|"
chk nl_b_regex "$(printf 'one\ntwo\n\n3\n' | "$TB/nl" -b 'p^[a-z]' | tr '\t\n' ':|')" "     1:one|     2:two|       |       3|"
chk fold "$(printf 'abcdefg\n' | "$TB/fold" -w 3 | tr '\n' ',')" "abc,def,g,"
chk fmt "$(printf 'a   b\n' | "$TB/fmt" -w 20 | tr '\n' ',')" "a b,"
chk expand "$(printf 'a\tb\n' | "$TB/expand" -t 4 | tr '\n' ',')" "a   b,"
chk xxd "$(printf 'Hello' | "$TB/xxd" | grep -c '^00000000: 48656c6c6f')" "1"
chk xxd_plain "$(printf 'Hello' | "$TB/xxd" -p)" "48656c6c6f"
chk xxd_rev "$(printf '48656c6c6f' | "$TB/xxd" -r -p)" "Hello"
chk factor "$("$TB/factor" 12 | tr '\n' '|')" "12: 2 2 3|"
chk factor_p "$("$TB/factor" 7 | tr '\n' '|')" "7: 7|"
printf 'bin/xxd: ELF64\0\0hello world' > "$TMP/binfile"
chk strings "$("$TB/strings" -n 5 "$TMP/binfile" | tr '\n' '|')" "bin/xxd: ELF64|hello world|"
chk strings_n "$("$TB/strings" -n 12 "$TMP/binfile" | tr '\n' '|')" "bin/xxd: ELF64|"
chk readelf_class "$("$TB/readelf" -h "$B/tb_host" | grep -c 'ELF64')" "1"
chk readelf_machine "$("$TB/readelf" -h "$B/tb_host" | grep -c 'x86-64')" "1"
chk readelf_sections "$("$TB/readelf" -S "$B/tb_host" | grep -c '\.text')" "1"
"$TB/cmp" -s "$B/tb_host" "$B/tb_host"; chk cmp_eq "$?" "0"
printf 'abc\n' > "$TMP/c1"; printf 'abd\n' > "$TMP/c2"
"$TB/cmp" -s "$TMP/c1" "$TMP/c2"; chk cmp_diff "$?" "1"
chk cmp_n "$("$TB/cmp" -s -n 2 "$TMP/c1" "$TMP/c2"; echo $?)" "0"
printf 'one\ntwo\nthree\n' > "$TMP/f"
printf '%s\n' '--- a/f' '+++ b/f' '@@ -1,3 +1,3 @@' ' one' '-two' '+TWO' ' three' > "$TMP/p.diff"
"$TB/patch" -d "$TMP" -p1 -i "$TMP/p.diff"
chk patch_mod "$(cat "$TMP/f" | tr '\n' ',')" "one,TWO,three,"
"$TB/patch" -d "$TMP" -p1 -R -i "$TMP/p.diff"
chk patch_rev "$(cat "$TMP/f" | tr '\n' ',')" "one,two,three,"
printf '%s\n' '--- /dev/null' '+++ b/newfile' '@@ -0,0 +1,2 @@' '+alpha' '+beta' > "$TMP/new.diff"
"$TB/patch" -d "$TMP" -p1 -i "$TMP/new.diff"
chk patch_new "$(cat "$TMP/newfile" | tr '\n' ',')" "alpha,beta,"
"$TB/patch" -d "$TMP" -p1 --dry-run -i "$TMP/p.diff"
chk patch_dry "$(cat "$TMP/f" | tr '\n' ',')" "one,two,three,"
chk shuf "$("$TB/shuf" -e c a b | sort | tr '\n' ',')" "a,b,c,"
FOO=bar "$TB/printenv" FOO > "$TMP/pe"; chk printenv "$(cat "$TMP/pe")" "bar"
"$TB/printenv" WC_NO_SUCH_VAR_XYZ; chk printenv_miss "$?" "1"
printf 'x' > "$TMP/gone"; "$TB/unlink" "$TMP/gone"
[ -e "$TMP/gone" ] && r=bad || r=ok
chk unlink "$r" "ok"
chk free_head "$("$TB/free" -m | grep -c 'Mem:')" "1"
# 0.1.823: free default is KiB and total comes from /proc/meminfo.
MEMTOT=$(awk '/^MemTotal:/{print $2}' /proc/meminfo)
chk free_total "$("$TB/free" | awk '/^Mem:/{sub(/^Mem:[ \t]*/, ""); print $1}')" "$MEMTOT"
chk free_kib "$("$TB/free" -k | awk '/^Mem:/{sub(/^Mem:[ \t]*/, ""); print $1}')" "$MEMTOT"
chk free_cache_col "$("$TB/free" | grep -c 'buffers.*cached')" "1"
chk uptime_p "$("$TB/uptime" -p | grep -c '^up ')" "1"
chk uptime_load "$("$TB/uptime" | grep -c 'load average')" "1"
chk uptime_nonempty "$([ -n "$("$TB/uptime")" ] && echo yes)" "yes"
"$TB/usleep" 1000; chk usleep "$?" "0"
[ "$("$TB/clear" | wc -c)" -gt 0 ] && r=ok || r=bad
chk clear "$r" "ok"
# ---- lot 7: hexdump, unexpand, uuencode/uudecode, dos2unix, cksum (0.1.617)
chk hexdump "$(printf 'simple\n' | "$TB/hexdump" | tr '\n' '|')" "0000000 6973 706d 656c 000a|0000007|"
chk hexdump_b "$(printf 'ab' | "$TB/hexdump" -b | tr '\n' '|')" "0000000 141 142|0000002|"
chk hexdump_d "$(printf 'simple\n' | "$TB/hexdump" -d | tr '\n' '|')" "0000000 26995 28781 25964 00010|0000007|"
chk hexdump_n "$(printf 'simple\nsimple\n' | "$TB/hexdump" -n 10 | tr '\n' '|')" "0000000 6973 706d 656c 730a 6d69|000000a|"
chk hd_line "$(printf 'simple\n' | "$TB/hd" | grep -c '^00000000  73 69 6d 70 6c 65 0a *|simple.|')" "1"
chk hd_addr "$(printf 'simple\n' | "$TB/hd" | tail -n 1)" "00000007"
chk hexdump_star "$(head -c 32 /dev/zero | "$TB/hexdump" | grep -c '^\*$')" "1"
chk unexpand_lead "$(printf '        x\n' | "$TB/unexpand" | tr '\t\n' ':|')" ":x|"
chk unexpand_all "$(printf 'a   b\n' | "$TB/unexpand" -a -t 4 | tr '\t\n' ':|')" "a:b|"
chk uuencode "$(printf 'abc' | "$TB/uuencode" test | tr '\n' '|')" "begin 744 test|#86)C|end|"
chk uuencode_m "$(printf 'abc' | "$TB/uuencode" -m test | tr '\n' '|')" "begin-base64 744 test|YWJj|====|"
printf 'abc' | "$TB/uuencode" test > "$TMP/u.txt"
"$TB/uudecode" -o "$TMP/u.out" "$TMP/u.txt"
chk uudecode "$(cat "$TMP/u.out")" "abc"
printf 'hello\n' | "$TB/uuencode" -m test > "$TMP/u64.txt"
"$TB/uudecode" -o "$TMP/u64.out" "$TMP/u64.txt"
chk uudecode_m "$(cat "$TMP/u64.out" | tr '\n' '|')" "hello|"
chk dos2unix "$(printf 'a\r\nb\rc\r\n' | "$TB/dos2unix" | od -An -tx1 | tr -d ' \n')" "610a620d630a"
chk unix2dos "$(printf 'a\r\nb\n' | "$TB/unix2dos" | od -An -tx1 | tr -d ' \n')" "610d0a620d0a"
printf 'x\r\ny\n' > "$TMP/d2u.txt"
"$TB/dos2unix" "$TMP/d2u.txt"
chk dos2unix_file "$(od -An -tx1 "$TMP/d2u.txt" | tr -d ' \n')" "780a790a"
chk cksum_hello "$(printf 'hello' | "$TB/cksum")" "3287646509 5"
chk cksum_empty "$(printf '' | "$TB/cksum")" "4294967295 0"
chk cksum_hex "$(printf 'hello' | "$TB/cksum" -H)" "c3f5812d 5"
chk cksum_nolen "$(printf 'abc\003' | "$TB/cksum" -N)" "1219131554"
chk cksum_abc "$(printf 'abc' | "$TB/cksum")" "1219131554 3"
chk crc32 "$(printf 'hello' | "$TB/crc32")" "3610a686"
# ---- lot 7: truncate, tsort, pidof (0.1.649)
printf 'abcdefghij' > "$TMP/tr.txt"
"$TB/truncate" -s 4 "$TMP/tr.txt"
chk truncate_size "$(wc -c < "$TMP/tr.txt" | tr -d ' ')" "4"
chk truncate_data "$(cat "$TMP/tr.txt")" "abcd"
"$TB/truncate" -s +3 "$TMP/tr.txt"
chk truncate_grow "$(wc -c < "$TMP/tr.txt" | tr -d ' ')" "7"
"$TB/truncate" -s '>6' "$TMP/tr.txt"
chk truncate_gt "$(wc -c < "$TMP/tr.txt" | tr -d ' ')" "7"
"$TB/truncate" -c -s 10 "$TMP/tr-nope"
[ -e "$TMP/tr-nope" ] && r=bad || r=ok
chk truncate_c "$r" "ok"
"$TB/truncate" -s 2k "$TMP/tr-new"
chk truncate_k "$(wc -c < "$TMP/tr-new" | tr -d ' ')" "2048"
"$TB/truncate" -s /4 "$TMP/tr-new"
chk truncate_div "$(wc -c < "$TMP/tr-new" | tr -d ' ')" "2048"
chk tsort_simple "$(printf 'a b b c c d\n' | "$TB/tsort" | tr '\n' '|')" "a|b|c|d|"
chk tsort_rev "$(printf 'c d b c a b' | "$TB/tsort" | tr '\n' '|')" "a|b|c|d|"
chk tsort_dup "$(printf 'f a c f' | "$TB/tsort" | tr '\n' '|')" "c|f|a|"
printf 'a b b a' | "$TB/tsort" > "$TMP/cyc" 2>/dev/null; chk tsort_cycle "$?" "1"
chk pidof_usage "$("$TB/pidof" >/dev/null 2>&1; echo $?)" "1"
if [ $fail = 0 ]; then echo "toybox_tests: $pass checks ok"; else echo "toybox_tests: $fail FAILURES ($pass ok)"; exit 1; fi
