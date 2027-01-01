#!/bin/sh
# WindClone linuxcmds (0.1.897): scenario QEMU de l'issue #90.
# Verifie en conditions reelles les commandes Linux supplementaires :
# xxd, base64, nl, tac, rev, cmp, cksum, sha1sum, cal, nohup, patch,
# sort -h, wc -l -w -c, uniq -c, tar, gzip, date, sleep, timeout, which,
# file, stat, ln, chmod symbolique, dd, tr, cut, tee, xargs, diff.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "linuxcmds: $name ok"
        ok=$((ok + 1))
    else
        echo "linuxcmds: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/lcmds
cd /tmp/lcmds || exit 1

# ---- xxd ----------------------------------------------------------------
check xxd_hexdump "$(printf 'Hello' | xxd | grep -c '^00000000: 48656c6c6f')" 1
check xxd_plain "$(printf 'Hello' | xxd -p)" 48656c6c6f
check xxd_reverse "$(printf '48656c6c6f' | xxd -r -p)" Hello

# ---- base64 -------------------------------------------------------------
check base64_encode "$(printf 'hello\n' | base64 | tr '\n' '|')" "aGVsbG8K|"
check base64_decode "$(printf 'aGVsbG8K' | base64 -d | tr '\n' '|')" "hello|"

# ---- nl / tac / rev -----------------------------------------------------
check nl "$(printf 'a\nb\n' | nl | tr '\t\n' ':|')" "     1:a|     2:b|"
check tac "$(printf 'a\nb\nc\n' | tac | tr '\n' ',')" "c,b,a,"
check rev "$(printf 'abc\ndef\n' | rev | tr '\n' ',')" "cba,fed,"

# ---- cmp / cksum / sha1sum ---------------------------------------------
printf 'abc\n' > c1
printf 'abd\n' > c2
cmp -s c1 c1
check cmp_equal "$?" 0
cmp -s c1 c2
check cmp_different "$?" 1
check cksum "$(printf 'abc' | cksum)" "1219131554 3"
: > empty
check sha1sum_empty "$(sha1sum empty | cut -d' ' -f1)" da39a3ee5e6b4b0d3255bfef95601890afd80709

# ---- cal / nohup --------------------------------------------------------
cal > cal.out 2>/dev/null
if [ -s cal.out ]; then r=yes; else r=no; fi
check cal "$r" yes
nohup true >/dev/null 2>&1
check nohup "$?" 0

# ---- patch --------------------------------------------------------------
printf 'one\ntwo\nthree\n' > pfile
printf '%s\n' '--- a/pfile' '+++ b/pfile' '@@ -1,3 +1,3 @@' ' one' '-two' '+TWO' ' three' > p.diff
patch -p1 -i p.diff > p.log 2>&1
check patch_apply "$(tr '\n' ',' < pfile)" "one,TWO,three,"
patch -R -p1 -i p.diff > p.rev.log 2>&1
check patch_reverse "$(tr '\n' ',' < pfile)" "one,two,three,"

# ---- sort -h ------------------------------------------------------------
check sort_h "$(printf '1K\n2M\n500\n' | sort -h | tr '\n' ',')" "500,1K,2M,"

# ---- wc -l -w -c --------------------------------------------------------
printf 'one two\nthree\n' > w.txt
check wc_l "$(wc -l < w.txt)" 2
check wc_w "$(wc -w < w.txt)" 3
check wc_c "$(wc -c < w.txt)" 14

# ---- uniq -c ------------------------------------------------------------
check uniq_c "$(printf 'a\na\nb\n' | uniq -c | sed 's/^ *//' | tr '\n' ',')" "2 a,1 b,"

# ---- tar / gzip ---------------------------------------------------------
printf 'tar-content\n' > tin.txt
tar -cf /tmp/lcmds/t.tar tin.txt
check tar_list "$(tar -tf /tmp/lcmds/t.tar)" tin.txt
mkdir -p tout
tar -xf /tmp/lcmds/t.tar -C tout
check tar_extract "$(cat tout/tin.txt)" tar-content
gzip -c tin.txt > tin.gz
check gzip_roundtrip "$(gunzip -c tin.gz)" tar-content

# ---- date / sleep / timeout --------------------------------------------
Y=$(date +%Y)
case "$Y" in
    [0-9][0-9][0-9][0-9]) r=ok ;;
    *) r=bad ;;
esac
check date_year "$r" ok
check date_iso "$(date +%Y-%m-%d | grep -c '^[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$')" 1
sleep 1
check sleep "$?" 0
timeout 2 true
check timeout "$?" 0

# ---- which / file / stat ------------------------------------------------
check which "$(which ls)" /bin/ls
check file "$(file /etc/passwd | cut -d: -f1)" /etc/passwd
printf 'abcdef' > s.txt
check stat_size "$(stat -c '%s' s.txt)" 6
check stat_type "$(stat -c '%F' s.txt)" "regular file"

# ---- ln / chmod symbolique ---------------------------------------------
ln s.txt s.hard
printf 'X' >> s.txt
check hardlink_content "$(cat s.hard)" abcdefX
ln -s s.txt s.sym
check symlink_target "$(readlink s.sym)" s.txt
check symlink_read "$(cat s.sym)" abcdefX
mkdir -p lnc/sub
printf 'link-default\n' > lnc/sub/t
cd lnc || exit 1
ln sub/t
cd /tmp/lcmds || exit 1
check ln_default_name "$(cat lnc/t)" link-default
chmod 644 s.txt
check chmod_octal "$(stat -c '%a' s.txt)" 644
chmod u+x s.txt
check chmod_symbolic "$(stat -c '%a' s.txt)" 744
mkdir -p rdir/sub
printf 'r\n' > rdir/a
printf 'r\n' > rdir/sub/b
chmod 644 rdir/a rdir/sub/b
chmod 755 rdir rdir/sub
chmod -R u+x rdir
check chmod_rec_dir "$(stat -c '%a' rdir)" 755
check chmod_rec_file "$(stat -c '%a' rdir/a)" 744
check chmod_rec_nested "$(stat -c '%a' rdir/sub/b)" 744

# ---- dd / tr / cut / tee / xargs / diff ---------------------------------
printf 'aa\nbb\n' > dd.in
dd if=dd.in of=dd.out bs=1 count=2 2>/dev/null
check dd "$(cat dd.out)" aa
check tr "$(printf 'hello\n' | tr 'a-z' 'A-Z')" HELLO
check cut "$(printf 'a:b:c\n' | cut -d: -f2)" b
printf 'one\n' | tee tee.out > /dev/null
check tee "$(cat tee.out)" one
check xargs "$(printf 'a b\n' | xargs echo)" "a b"
printf 'a\nb\nc\n' > d1
printf 'a\nB\nc\n' > d2
diff -u d1 d2 > d.out
check diff_rc "$?" 1
check diff_removed "$(grep -c '^-b$' d.out)" 1
check diff_added "$(grep -c '^+B$' d.out)" 1

cd / || exit 1
rm -rf /tmp/lcmds
if [ $bad = 0 ]; then
    echo "linuxcmds: ALL OK ($ok checks)"
else
    echo "linuxcmds: $bad FAILURES ($ok checks ok)"
fi
