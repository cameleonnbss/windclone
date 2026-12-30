#!/bin/sh
# WindClone FAT16 reboot proof (0.1.797): D: files written before the reboot
# are read back from the same disk image through a fresh kernel mount.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixfs2: $name ok"
        ok=$((ok + 1))
    else
        echo "unixfs2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check_file() {
    name=$1 path=$2 want=$3
    if [ -f "$path" ]; then got=$(cat "$path"); else got=missing; fi
    check "$name" "$got" "$want"
}
if [ -d D:/FS2/persist/keep ]; then r=yes; else r=no; fi
check persist_dir "$r" yes
check_file persist_flag D:/FS2/persist/flag.txt persist-0.1.797
check_file persist_moved D:/FS2/persist/keep/moved.txt persist-0.1.797
check persist_copy_gone "$(if [ -e D:/FS2/persist/copy.txt ]; then echo present; else echo absent; fi)" absent
check mount_d "$(grep -c 'D:/' /proc/mounts)" 1
echo "unixfs2: after reboot flag=$(cat D:/FS2/persist/flag.txt)"
if [ $bad = 0 ]; then
    echo "unixfs2: PERSIST OK ($ok checks)"
else
    echo "unixfs2: $bad PERSIST FAILURES"
fi
