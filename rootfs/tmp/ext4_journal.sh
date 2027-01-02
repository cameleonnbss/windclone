#!/bin/sh
# WindClone ext4 : le journal non vide de /dev/sdb est rejoue au montage.
# /dev/sdb est monte au demarrage par /etc/fstab sur /mnt/ext2.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "ext4jrnl: $name ok"
        ok=$((ok + 1))
    else
        echo "ext4jrnl: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check ext4jrnl_mount_rc "$(grep -c ' /mnt/ext2 ' /proc/mounts)" 1
check ext4jrnl_content "$(cat /mnt/ext2/journal-preuve.txt 2>/dev/null)" "JOURNAL-WINCLONE-OK"
ls /mnt/ext2 > /tmp/ext4jrnl.ls 2>/dev/null
check ext4jrnl_ls "$(grep -c 'journal-preuve.txt' /tmp/ext4jrnl.ls)" 1
test -d /mnt/ext2/lost+found
check ext4jrnl_lost "$?" 0
echo "ext4jrnl: ok=$ok bad=$bad"
if [ "$bad" = "0" ]; then
    echo "ext4jrnl: GUEST OK"
else
    echo "ext4jrnl: GUEST FAIL"
fi
