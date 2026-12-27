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

mkdir -p /mnt/data
mount -t tmpfs none /mnt/data
check mount_list "$(grep -c '^tmpfs /mnt/data tmpfs' /proc/mounts)" 1
printf 'mounted' > /mnt/data/f
check mount_write "$(cat /mnt/data/f)" "mounted"
check mount_show "$(mount | grep -c '/mnt/data')" 1
umount /mnt/data
check umount_list "$(grep -c '^tmpfs /mnt/data' /proc/mounts)" 0
if [ -f /mnt/data/f ]; then r=still; else r=gone; fi
check umount_purge "$r" gone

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
if [ $bad = 0 ]; then
    echo "coretest: ALL OK ($ok checks)"
else
    echo "coretest: $bad FAILURES"
fi
