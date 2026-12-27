#!/bin/sh
# WindClone toybox tools self-test (0.1.648), started by qemu-desktop.py toytools.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "toytest: $name ok"
        ok=$((ok + 1))
    else
        echo "toytest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/toyd
check base64 "$(printf 'hello\n' | base64 | tr -d '\n')" "aGVsbG8K"
check base64_dec "$(printf 'hello\n' | base64 | base64 -d | tr '\n' '|')" "hello|"
check base64_wrap "$(printf 'hello\n' | base64 -w 4 | tr '\n' '|')" "aGVs|bG8K|"
check base32_rt "$(printf 'hello\n' | base32 | base32 -d | tr '\n' '|')" "hello|"
check rev "$(printf 'abc\ndef\n' | rev | tr '\n' ',')" "cba,fed,"
check tac "$(printf 'a\nb\nc\n' | tac | tr '\n' ',')" "c,b,a,"
check nl "$(printf 'a\nb\n' | nl | tr '\t\n' ':|')" "     1:a|     2:b|"
check nl_a "$(printf 'a\n\nb\n' | nl -b a | tr '\t\n' ':|')" "     1:a|     2:|     3:b|"
check fold "$(printf 'abcdefg\n' | fold -w 3 | tr '\n' ',')" "abc,def,g,"
check expand "$(printf 'a\tb\n' | expand -t 4 | tr '\n' ',')" "a   b,"
check xxd_p "$(printf 'Hello' | xxd -p)" "48656c6c6f"
check xxd_r "$(printf '48656c6c6f' | xxd -r -p)" "Hello"
check xxd_h "$(printf 'Hello' | xxd | grep -c '^00000000: 48656c6c6f')" "1"
strings -n 8 /bin/tb > /tmp/toyd/str.out
check strings "$(grep -c 'unknown applet' /tmp/toyd/str.out)" "1"
readelf -h /bin/tb > /tmp/toyd/rh.out
readelf -S /bin/tb > /tmp/toyd/rs.out
check readelf_class "$(grep -c 'ELF64' /tmp/toyd/rh.out)" "1"
check readelf_mach "$(grep -c 'x86-64' /tmp/toyd/rh.out)" "1"
check readelf_sec "$(grep -c '\.text' /tmp/toyd/rs.out)" "1"
cmp -s /bin/tb /bin/tb; check cmp_eq "$?" "0"
printf 'abc\n' > /tmp/toyd/c1
printf 'abd\n' > /tmp/toyd/c2
cmp -s /tmp/toyd/c1 /tmp/toyd/c2; check cmp_diff "$?" "1"
cmp -s -n 2 /tmp/toyd/c1 /tmp/toyd/c2; check cmp_n "$?" "0"
check factor "$(factor 12 | tr '\n' '|')" "12: 2 2 3|"
check factor_p "$(factor 7 | tr '\n' '|')" "7: 7|"
shuf -e c a b > /tmp/toyd/shuf.out
check shuf_lines "$(wc -l < /tmp/toyd/shuf.out | tr -d ' ')" "3"
check shuf_a "$(grep -c '^a$' /tmp/toyd/shuf.out)" "1"
check shuf_b "$(grep -c '^b$' /tmp/toyd/shuf.out)" "1"
check shuf_c "$(grep -c '^c$' /tmp/toyd/shuf.out)" "1"
env WC_TOY_TEST=yes printenv WC_TOY_TEST > /tmp/toyd/pe.out
check printenv "$(cat /tmp/toyd/pe.out)" "yes"
printf 'one\ntwo\nthree\n' > /tmp/toyd/f
printf '%s\n' '--- a/f' '+++ b/f' '@@ -1,3 +1,3 @@' ' one' '-two' '+TWO' ' three' > /tmp/toyd/p.diff
patch -d /tmp/toyd -p1 -i /tmp/toyd/p.diff
check patch_mod "$(cat /tmp/toyd/f | tr '\n' ',')" "one,TWO,three,"
patch -d /tmp/toyd -p1 -R -i /tmp/toyd/p.diff
check patch_rev "$(cat /tmp/toyd/f | tr '\n' ',')" "one,two,three,"
printf '%s\n' '--- /dev/null' '+++ b/newfile' '@@ -0,0 +1,2 @@' '+alpha' '+beta' > /tmp/toyd/new.diff
patch -d /tmp/toyd -p1 -i /tmp/toyd/new.diff
check patch_new "$(cat /tmp/toyd/newfile | tr '\n' ',')" "alpha,beta,"
patch -d /tmp/toyd -p1 --dry-run -i /tmp/toyd/p.diff
check patch_dry "$(cat /tmp/toyd/f | tr '\n' ',')" "one,two,three,"
printf 'x' > /tmp/toyd/gone
unlink /tmp/toyd/gone
[ -e /tmp/toyd/gone ] && r=bad || r=ok
check unlink "$r" "ok"
check free_mem "$(free -m | grep -c '^Mem:')" "1"
check uptime_p "$(uptime -p | grep -c '^up ')" "1"
[ -n "$(uptime)" ] && r=ok || r=bad
check uptime "$r" "ok"
usleep 1000; check usleep "$?" "0"
clear > /dev/null; check clear "$?" "0"
check hexdump "$(printf 'simple\n' | hexdump | tr '\n' '|')" "0000000 6973 706d 656c 000a|0000007|"
check hd_line "$(printf 'simple\n' | hd | grep -c '^00000000  73 69 6d 70 6c 65 0a *|simple.|')" "1"
check hexdump_star "$(printf '00000000000000000000000000000000' | hexdump | grep -c '^\*$')" "1"
check unexpand "$(printf '        x\n' | unexpand | tr '\t\n' ':|')" ":x|"
check unexpand_a "$(printf 'a   b\n' | unexpand -a -t 4 | tr '\t\n' ':|')" "a:b|"
printf 'abc' | uuencode test > /tmp/toyd/u.txt
check uuencode "$(head -n 1 /tmp/toyd/u.txt)" "begin 744 test"
check uuencode_body "$(sed -n 2p /tmp/toyd/u.txt)" "#86)C"
uudecode -o /tmp/toyd/u.out /tmp/toyd/u.txt
check uudecode "$(cat /tmp/toyd/u.out)" "abc"
printf 'hello\n' | uuencode -m test > /tmp/toyd/u64.txt
check uuencode_m "$(grep -c '^begin-base64 744 test' /tmp/toyd/u64.txt)" "1"
uudecode -o /tmp/toyd/u64.out /tmp/toyd/u64.txt
check uudecode_m "$(cat /tmp/toyd/u64.out | tr '\n' '|')" "hello|"
printf 'a\r\nb\rc\r\n' > /tmp/toyd/dos.txt
dos2unix /tmp/toyd/dos.txt
check dos2unix "$(od -An -tx1 /tmp/toyd/dos.txt | tr -d ' \n')" "610a620d630a"
unix2dos /tmp/toyd/dos.txt
check unix2dos "$(od -An -tx1 /tmp/toyd/dos.txt | tr -d ' \n')" "610d0a620d630d0a"
check cksum_hello "$(printf 'hello' | cksum)" "3287646509 5"
check cksum_hex "$(printf 'hello' | cksum -H)" "c3f5812d 5"
check cksum_abc "$(printf 'abc' | cksum)" "1219131554 3"
check crc32 "$(printf 'hello' | crc32)" "3610a686"
printf 'hello hello hello hello miniz\n' > /tmp/toyd/gz.in
gzip -c /tmp/toyd/gz.in > /tmp/toyd/gz.gz
check gzip_magic "$(head -c 3 /tmp/toyd/gz.gz | od -An -tx1 | tr -d ' \n')" "1f8b08"
gzip -t /tmp/toyd/gz.gz
check gzip_t "$?" "0"
gunzip -c /tmp/toyd/gz.gz > /tmp/toyd/gz.out
check gunzip_rt "$(cat /tmp/toyd/gz.out)" "hello hello hello hello miniz"
: > /tmp/toyd/gz.empty
gzip -c /tmp/toyd/gz.empty > /tmp/toyd/gz.empty.gz
gunzip -c /tmp/toyd/gz.empty.gz > /tmp/toyd/gz.empty.out
check gzip_empty "$?" "0"
check gzip_empty_size "$(wc -c < /tmp/toyd/gz.empty.out | tr -d ' ')" "0"
if [ $bad = 0 ]; then
    echo "toytest: ALL OK ($ok checks)"
else
    echo "toytest: $bad FAILURES"
fi
