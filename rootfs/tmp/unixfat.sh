#!/bin/sh
# WindClone FAT16 disk check (0.1.764): the data disk is a real FAT16 image
# mounted through the kernel VFS; write, read back, stat and sync it.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixfat: $name ok"
        ok=$((ok + 1))
    else
        echo "unixfat: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check mount_line "$(grep -c 'D:/' /proc/mounts)" 1
printf 'unixfat-proof' > D:/UNIXFAT.TXT
check write_rc "$?" 0
check read_back "$(cat D:/UNIXFAT.TXT)" "unixfat-proof"
check stat_size "$(stat -c '%s' D:/UNIXFAT.TXT)" 13
echo "unixfat: mount=$(grep 'D:/' /proc/mounts) size=$(stat -c '%s' D:/UNIXFAT.TXT)"
sync
if [ $bad = 0 ]; then
    echo "unixfat: ALL OK ($ok checks)"
else
    echo "unixfat: $bad FAILURES"
fi
