#!/bin/sh
# WindClone coreutils self-test (0.1.596), started by qemu-desktop.py coreutils.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "coretest: $name ok"
        ok=$((ok + 1))
    else
        echo "coretest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/cud/sub
printf 'a\nb\nc\nd\n' > /tmp/cud/lines
check head_n "$(head -n 2 /tmp/cud/lines | tr '\n' ',')" "a,b,"
check head_c "$(head -c 3 /tmp/cud/lines | tr '\n' ',')" "a,b"
check tail_n "$(tail -n 2 /tmp/cud/lines | tr '\n' ',')" "c,d,"
check tail_c "$(tail -c 4 /tmp/cud/lines | tr '\n' ',')" "c,d,"
printf 'x' > /tmp/cud/b.txt
printf 'yy' > /tmp/cud/a.txt
printf 'z' > /tmp/cud/sub/c.log
check ls_sorted "$(ls -1 /tmp/cud | tr '\n' ',')" "a.txt,b.txt,lines,sub,"
check ls_rev "$(ls -1 -r /tmp/cud | tr '\n' ',')" "sub,lines,b.txt,a.txt,"
printf '10 ten\n2 two\n1 one\n' > /tmp/cud/nums
check sort_n "$(sort -n /tmp/cud/nums | head -n 1)" "1 one"
check sort_r "$(sort -r -n /tmp/cud/nums | head -n 1)" "10 ten"
check sort_k "$(sort -k 2 /tmp/cud/nums | head -n 1)" "1 one"
chmod 644 /tmp/cud/a.txt
check chmod_octal "$(ls -l /tmp/cud/a.txt | cut -c1-10)" "-rw-r--r--"
chmod u+x /tmp/cud/a.txt
check chmod_symbolic "$(ls -l /tmp/cud/a.txt | cut -c1-10)" "-rwxr--r--"
check find_name "$(find /tmp/cud -name '*.txt' -type f | tr '\n' ',')" "/tmp/cud/a.txt,/tmp/cud/b.txt,"
check find_type "$(find /tmp/cud -type d | tr '\n' ',')" "/tmp/cud,/tmp/cud/sub,"
printf 'abc' > /tmp/cud/abc
check md5sum "$(md5sum /tmp/cud/abc | cut -d' ' -f1)" "900150983cd24fb0d6963f7d28e17f72"
check sha256sum "$(sha256sum /tmp/cud/abc | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
case "$(date +%Y-%m-%d)" in
    ????-??-??) r=ok;;
    *) r=bad;;
esac
check date_format "$r" ok

# 0.1.634: complete find, dev nodes, links, permissions, mounts, new tools.
mkdir -p /tmp/cud/f0
printf 'ab' > /tmp/cud/f0/a
printf 'xyz' > /tmp/cud/f0/b
check find_exec "$(find /tmp/cud/f0 -type f -exec echo F {} \; | tr '\n' ',')" "F /tmp/cud/f0/a,F /tmp/cud/f0/b,"
check find_print0 "$(find /tmp/cud/f0 -type f -print0 | wc -c)" 28
chmod 600 /tmp/cud/f0/a
check find_perm "$(find /tmp/cud/f0 -type f -perm 600)" "/tmp/cud/f0/a"
chmod 644 /tmp/cud/f0/a
mkdir -p /tmp/cud/fsz
printf 'a' > /tmp/cud/fsz/s1
printf 'abc' > /tmp/cud/fsz/s3
printf 'abcde' > /tmp/cud/fsz/s5
check find_size "$(find /tmp/cud/fsz -type f -size 3c)" "/tmp/cud/fsz/s3"
check find_size_plus "$(find /tmp/cud/fsz -type f -size +2c | tr '\n' ',')" "/tmp/cud/fsz/s3,/tmp/cud/fsz/s5,"
check find_size_minus "$(find /tmp/cud/fsz -type f -size -2c)" "/tmp/cud/fsz/s1"
mkdir -p /tmp/cud/fm
printf 'o' > /tmp/cud/fm/old
sleep 2
touch /tmp/cud/ref
sleep 2
printf 'n' > /tmp/cud/fm/new
check find_newer "$(find /tmp/cud/fm -newer /tmp/cud/ref)" "/tmp/cud/fm/new"
check find_mtime0 "$(find /tmp/cud/fm -type f -mtime 0 | wc -l)" 2
check find_mtime_plus "$(find /tmp/cud/fm -type f -mtime +0 | wc -l)" 0
check find_atime0 "$(find /tmp/cud/fm -type f -atime 0 | wc -l)" 2
check find_atime_plus "$(find /tmp/cud/fm -type f -atime +0 | wc -l)" 0

mkdir -p /tmp/cud/fs
printf 'data' > /tmp/cud/fs/a
ln /tmp/cud/fs/a /tmp/cud/fs/hard
printf 'more' >> /tmp/cud/fs/a
check hardlink_content "$(cat /tmp/cud/fs/hard)" "datamore"
ln -s a /tmp/cud/fs/sym
check symlink_target "$(readlink /tmp/cud/fs/sym)" "a"
check symlink_read "$(cat /tmp/cud/fs/sym)" "datamore"
rm /tmp/cud/fs/a
check hardlink_kept "$(cat /tmp/cud/fs/hard)" "datamore"
chmod 000 /tmp/cud/fs/hard
if cat /tmp/cud/fs/hard > /dev/null 2>&1; then r=read; else r=denied; fi
check perm_denied "$r" denied
chmod 644 /tmp/cud/fs/hard
check perm_restored "$(cat /tmp/cud/fs/hard)" "datamore"

check dev_list "$(ls -1 /dev | grep -c '^null$')" 1
printf 'x' > /dev/null
check dev_null_write "$?" 0
check dev_zero "$(head -c 4 /dev/zero | wc -c)" 4
check dev_urandom "$(head -c 8 /dev/urandom | wc -c)" 8
dd if=/dev/zero of=/dev/full bs=1 count=1 >/dev/null 2>&1
if [ $? != 0 ]; then r=err; else r=ok; fi
check dev_full "$r" err
check dev_stat "$(stat /dev/null | grep -c 'character device')" 1

# 0.1.660: per-mount stores, quota, underlying files kept, lazy umount.
mkdir -p /mnt/data
printf 'under' > /mnt/data/under
mount -t tmpfs none /mnt/data
check mount_list "$(grep -c '^tmpfs /mnt/data tmpfs' /proc/mounts)" 1
if [ -f /mnt/data/under ]; then r=visible; else r=hidden; fi
check mount_hides_under "$r" hidden
printf 'mounted' > /mnt/data/f
check mount_write "$(cat /mnt/data/f)" "mounted"
check mount_show "$(mount | grep -c '/mnt/data')" 1
umount /mnt/data
check umount_list "$(grep -c '^tmpfs /mnt/data' /proc/mounts)" 0
check umount_under "$(cat /mnt/data/under)" under
if [ -f /mnt/data/f ]; then r=leak; else r=clean; fi
check umount_no_top "$r" clean

mkdir -p /mnt/q
mount -t tmpfs -o size=8k none /mnt/q
check mount_quota_line "$(grep '^tmpfs /mnt/q' /proc/mounts | grep -c 'size=8k')" 1
dd if=/dev/zero of=/mnt/q/big bs=1024 count=12 >/dev/null 2>&1
if [ $? != 0 ]; then r=full; else r=ok; fi
check mount_quota "$r" full
umount /mnt/q

mkdir -p /mnt/lz
printf 'lzunder' > /mnt/lz/under
mount -t tmpfs none /mnt/lz
printf 'lztop' > /mnt/lz/top
sleep 5 < /mnt/lz/top &
lzpid=$!
sleep 1
umount /mnt/lz > /tmp/lzbusy.out 2>&1
if [ $? != 0 ]; then r=busy; else r=free; fi
check umount_busy "$r" busy
umount -l /mnt/lz
check umount_lazy_list "$(grep -c '^tmpfs /mnt/lz' /proc/mounts)" 0
check umount_lazy_under "$(cat /mnt/lz/under)" lzunder
kill -9 $lzpid 2>/dev/null
wait 2>/dev/null

mkdir -p /tmp/cud/fcls
printf 'x' > /tmp/cud/fcls/Abc
printf 'y' > /tmp/cud/fcls/123
printf 'z' > /tmp/cud/fcls/a-b
check find_class_alpha "$(find /tmp/cud/fcls -name '[[:alpha:]]*' -type f | tr '\n' ',')" "/tmp/cud/fcls/Abc,/tmp/cud/fcls/a-b,"
check find_class_digit "$(find /tmp/cud/fcls -name '[[:digit:]]*' -type f)" "/tmp/cud/fcls/123"
rm -rf /tmp/cud/f0 /tmp/cud/fsz /tmp/cud/fm /tmp/cud/fs /tmp/cud/fcls
mkdir -p /tmp/cud/deep
ddir=/tmp/cud/deep
i=0
while [ $i -lt 25 ]; do ddir=$ddir/d; mkdir -p $ddir; i=$((i+1)); done
check find_deep "$(find /tmp/cud/deep -type d | wc -l)" 26
rm -rf /tmp/cud/deep

check pwd_cmd "$(cd /tmp && pwd)" /tmp
check tty_redirect "$(tty < /dev/null)" "not a tty"
check nproc_num "$(nproc | grep -c '^[1-9]')" 1
r=$(hostname)
if [ -n "$r" ]; then r=ok; else r=empty; fi
check hostname_nonempty "$r" ok
check sha512sum "$(sha512sum /tmp/cud/abc | cut -d' ' -f1)" "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"
printf 'abcdef' > /tmp/cud/tr128
truncate -s 3 /tmp/cud/tr128
check truncate_size "$(wc -c < /tmp/cud/tr128)" 3
check truncate_data "$(cat /tmp/cud/tr128)" abc
truncate -s 5 /tmp/cud/newtr
check truncate_create "$(wc -c < /tmp/cud/newtr)" 5
check sync_rc "$(sync; echo $?)" 0
chgrp user /tmp/cud/tr128
check chgrp_group "$?" 0
chgrp 1000 /tmp/cud/tr128
check chgrp_gid "$?" 0
cpuhog > /tmp/cud/hog.out 2>&1 &
spid=$!
sleep 1
check pidof_cpuhog "$(pidof cpuhog | grep -c '^[0-9]')" 1
killall cpuhog
check killall_rc "$?" 0
kill -9 $spid 2>/dev/null
wait 2>/dev/null

check sha1sum "$(sha1sum /tmp/cud/abc | cut -d' ' -f1)" "a9993e364706816aba3e25717850c26c9cd0d89d"
printf '9K\n10K\n1M\n' > /tmp/cud/sizes
check sort_h "$(sort -h /tmp/cud/sizes | tr '\n' ',')" "9K,10K,1M,"
check cal_leap "$(cal 2 2024 | grep -c '29')" 1
check cal_nonleap "$(cal 2 2023 | grep -c '29')" 0
mkdir -p /tmp/cud/nh
cd /tmp/cud/nh
nohup echo nhok 2>/dev/null
check nohup_out "$(cat nohup.out)" "nhok"
cd /tmp

# 0.1.764: complete coreutils list, each tool exercised for real.
mkdir -p /tmp/cud/tools
printf 'a\nb\n' > /tmp/cud/tools/p1
printf '1\n2\n' > /tmp/cud/tools/p2
check paste "$(paste -d: /tmp/cud/tools/p1 /tmp/cud/tools/p2 | tr '\n' ',')" "a:1,b:2,"
printf 'k a\n' > /tmp/cud/tools/j1
printf 'k b\n' > /tmp/cud/tools/j2
check join "$(join /tmp/cud/tools/j1 /tmp/cud/tools/j2)" "k a b"
printf 'a\nb\n' > /tmp/cud/tools/c1
printf 'b\nc\n' > /tmp/cud/tools/c2
check comm_12 "$(comm -12 /tmp/cud/tools/c1 /tmp/cud/tools/c2)" "b"
check comm_13 "$(comm -13 /tmp/cud/tools/c1 /tmp/cud/tools/c2)" "c"
check comm_23 "$(comm -23 /tmp/cud/tools/c1 /tmp/cud/tools/c2)" "a"
printf '1\n2\n3\n4\n5\n' > /tmp/cud/tools/sf
(cd /tmp/cud/tools && split -l 2 sf pre)
check split_parts "$(ls -1 /tmp/cud/tools | grep '^pre' | tr '\n' ',')" "preaa,preab,preac,"
check split_content "$(cat /tmp/cud/tools/preab | tr '\n' ',')" "3,4,"
check nl "$(printf 'a\nb\n' | nl | tr '\t\n' ':|')" "     1:a|     2:b|"
check fold "$(printf 'abcdefg\n' | fold -w 3 | tr '\n' ',')" "abc,def,g,"
check fmt "$(printf 'a   b\n' | fmt -w 20 | tr '\n' ',')" "a b,"
check shuf "$(shuf -e c a b | sort - | tr '\n' ',')" "a,b,c,"
check timeout_ok "$(timeout 2 echo quick)" "quick"
check nice_run "$(nice -n 5 echo hi)" "hi"
check nice_current "$(nice)" "0"
check nohup_ok "$(nohup echo nh2 2>/dev/null)" "nh2"
check stat_size "$(stat -c '%s' /tmp/cud/lines)" 8
ln -s target /tmp/cud/tools/link
check readlink "$(readlink /tmp/cud/tools/link)" "target"
check realpath "$(cd /tmp/cud/tools && realpath ./p1)" "/tmp/cud/tools/p1"
M=$(mktemp /tmp/cud/tools/mt.XXXXXX)
if [ -f "$M" ]; then r=yes; else r=no; fi
check mktemp_exists "$r" yes
check seq "$(seq 2 4 | tr '\n' ',')" "2,3,4,"
check expr "$(expr '2+3')" "expr: 2+3 = 5"
test -f /tmp/cud/lines; check test_file "$?" 0
test -d /tmp/cud; check test_dir "$?" 0
test abc '<' abd; check test_str_lt "$?" 0
test 3 -ne 4 -a 2 -le 2; check test_logic "$?" 0
test '(' 1 -eq 1 ')'; check test_paren "$?" 0
[ a = a ]; check test_bracket "$?" 0
rm -rf /tmp/cud/tools

# 0.1.848: env beyond 16 variables, override in late environment, du -L.
a01=1; a02=2; a03=3; a04=4; a05=5; a06=6; a07=7; a08=8; a09=9; a10=10
a11=11; a12=12; a13=13; a14=14; a15=15; a16=16; a17=17; a18=18; a19=19; a20=20
export a01 a02 a03 a04 a05 a06 a07 a08 a09 a10 a11 a12 a13 a14 a15 a16 a17 a18 a19 a20
check env_many "$(/bin/env | grep '^a20=20$')" "a20=20"
check env_override_late "$(FOO=bar /bin/env FOO=baz /bin/env | grep '^FOO=')" "FOO=baz"
mkdir -p /tmp/cud/dut
printf 'abcd' > /tmp/cud/dut/f
ln -s dut /tmp/cud/dulink
check du_follow_path "$(du -s -L /tmp/cud/dulink | cut -f2)" "/tmp/cud/dulink"
if [ "$(du -s -L /tmp/cud/dulink | cut -f1)" -gt 0 ]; then du_ok=yes; else du_ok=no; fi
check du_follow_size "$du_ok" yes

# 0.1.868: uniq/cut sur des lignes de 1050 octets, gzip membre concatenes.
line=$(awk 'BEGIN { s=""; for (i=0; i<700; i++) s=s "a"; s=s "ZZ"; for (i=0; i<348; i++) s=s "b"; print s }')
printf '%s\n%s\n' "$line" "$line" > /tmp/cu_long
r=$(uniq -c /tmp/cu_long | awk '{print $1}')
check uniq_long "$r" 2
r=$(cut -c 700-701 /tmp/cu_long | head -n 1)
check cut_long_chars "$r" aZ
printf 'first\n' > /tmp/cu_m1
printf 'second\n' > /tmp/cu_m2
gzip -c /tmp/cu_m1 > /tmp/cu_cat.gz
gzip -c /tmp/cu_m2 >> /tmp/cu_cat.gz
r=$(gunzip -c /tmp/cu_cat.gz | tr '\n' ',')
check gunzip_concat "$r" "first,second,"
rm -f /tmp/cu_long /tmp/cu_m1 /tmp/cu_m2 /tmp/cu_cat.gz

# 0.1.871: od types 2/4/8 octets, -An, adresse finale.
printf 'ABCDEFGHIJKLMNOPQRST' > /tmp/cud/od20
check od_tx2 "$(od -tx2 /tmp/cud/od20 | tr '\n' '|')" "0000000 4241 4443 4645 4847 4a49 4c4b 4e4d 504f|0000020 5251 5453|0000024|"
check od_tx4 "$(od -tx4 /tmp/cud/od20 | tr '\n' '|')" "0000000 44434241 48474645 4c4b4a49 504f4e4d|0000020 54535251|0000024|"
check od_to2 "$(od -to2 /tmp/cud/od20 | tr '\n' '|')" "0000000 041101 042103 043105 044107 045111 046113 047115 050117|0000020 051121 052123|0000024|"
check od_tu2 "$(od -tu2 /tmp/cud/od20 | tr '\n' '|')" "0000000 16961 17475 17989 18503 19017 19531 20045 20559|0000020 21073 21587|0000024|"
check od_td2 "$(od -td2 /tmp/cud/od20 | tr '\n' '|')" "0000000  16961  17475  17989  18503  19017  19531  20045  20559|0000020  21073  21587|0000024|"
check od_an_tx2 "$(printf ABCDE | od -An -tx2 | tr '\n' '|')" " 4241 4443 0045|"
check od_an_tx4 "$(printf ABCDE | od -An -tx4 | tr '\n' '|')" " 44434241 00000045|"
check od_an_td2 "$(printf ABCDE | od -An -td2 | tr '\n' '|')" "  16961  17475     69|"
check od_an_tc "$(printf ABC | od -An -tc | tr '\n' '|')" "   A   B   C|"
check od_td_neg "$(printf '\377' | od -An -td1 | tr '\n' '|')" "   -1|"
od -tz2 /tmp/cud/od20 >/dev/null 2>&1
check od_bad_type "$?" 1

if [ $bad = 0 ]; then
    echo "coretest: ALL OK ($ok checks)"
else
    echo "coretest: $bad FAILURES"
fi
