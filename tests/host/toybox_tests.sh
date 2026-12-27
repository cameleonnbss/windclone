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
         expand factor shuf free uptime printenv unlink clear usleep; do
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
chk uptime_p "$("$TB/uptime" -p | grep -c '^up ')" "1"
"$TB/usleep" 1000; chk usleep "$?" "0"
[ "$("$TB/clear" | wc -c)" -gt 0 ] && r=ok || r=bad
chk clear "$r" "ok"
if [ $fail = 0 ]; then echo "toybox_tests: $pass checks ok"; else echo "toybox_tests: $fail FAILURES ($pass ok)"; exit 1; fi
