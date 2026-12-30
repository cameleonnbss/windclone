#!/bin/sh
# WindClone disk/FS proof (0.1.797): MBR partition table read by the kernel,
# FAT16 D: at the table's start LBA, real mkdir/rm/mv/cp and POSIX errors,
# and files left on D: for the reboot check in unixfs2_persist.sh.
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
absent() {
    if [ -e "$1" ]; then echo present; else echo absent; fi
}

# --- real partition table read by the kernel -----------------------------
check mbr_entry0_log "$(grep -c '^part: mbr ata=0 entry=0 type=0x06 start=2048 sectors=28672' /var/log/mount.log)" 1
check fat_entry0_log "$(grep -c '^part: fat ata=0 entry=0 type=0x06 start=2048 sectors=28672' /var/log/mount.log)" 1
check mount_d "$(grep -c 'D:/' /proc/mounts)" 1
echo "unixfs2: part_log=$(grep 'part: mbr' /var/log/mount.log | head -n 1)"
echo "unixfs2: mount=$(grep 'D:/' /proc/mounts)"

# --- FAT16 D: mkdir / cp / mv / rm ---------------------------------------
mkdir D:/FS2
check mkdir_d_rc "$?" 0
mkdir D:/FS2/sub
check mkdir_sub_rc "$?" 0
printf 'alpha' > D:/FS2/a.txt
check write_d_rc "$?" 0
check_file d_read D:/FS2/a.txt alpha
cp D:/FS2/a.txt D:/FS2/b.txt
check cp_d_rc "$?" 0
check_file cp_d_content D:/FS2/b.txt alpha
mv D:/FS2/b.txt D:/FS2/c.txt
check mv_d_rc "$?" 0
check_file mv_d_content D:/FS2/c.txt alpha
check mv_d_source_gone "$(absent D:/FS2/b.txt)" absent
mv D:/FS2/c.txt D:/FS2/sub/c.txt
check mv_d_sub_rc "$?" 0
check_file mv_d_sub_content D:/FS2/sub/c.txt alpha
printf 'drop' > D:/FS2/sub/d.txt
rm D:/FS2/sub/d.txt
check rm_d_rc "$?" 0
check rm_d_gone "$(absent D:/FS2/sub/d.txt)" absent
mkdir D:/FS2/empty
rmdir D:/FS2/empty
check rmdir_empty_rc "$?" 0
check rmdir_empty_gone "$(absent D:/FS2/empty)" absent

# --- correct error codes / messages on FAT16 ------------------------------
mkdir D:/FS2
mkdir_rc=$?
check mkdir_exists_rc "$mkdir_rc" 1
mkdir D:/FS2 2> /tmp/fs2_mkdir_exists.err > /dev/null
check mkdir_exists_msg "$(grep -c 'File exists' /tmp/fs2_mkdir_exists.err)" 1
mkdir D:/FS2/nope/x 2> /tmp/fs2_mkdir_noent.err > /dev/null
mkdir_noent_rc=$?
check mkdir_noent_rc "$mkdir_noent_rc" 1
check mkdir_noent_msg "$(grep -c 'No such file or directory' /tmp/fs2_mkdir_noent.err)" 1
rmdir D:/FS2/sub 2> /tmp/fs2_rmdir_ne.err > /dev/null
rmdir_ne_rc=$?
check rmdir_notempty_rc "$rmdir_ne_rc" 1
check rmdir_notempty_msg "$(grep -c 'Directory not empty' /tmp/fs2_rmdir_ne.err)" 1
check rmdir_notempty_kept "$(absent D:/FS2/sub/c.txt)" present
rm D:/FS2/missing 2> /tmp/fs2_rm_noent.err > /dev/null
rm_noent_rc=$?
check rm_noent_rc "$rm_noent_rc" 1
check rm_noent_msg "$(grep -c 'No such file or directory' /tmp/fs2_rm_noent.err)" 1
cp D:/FS2/missing D:/FS2/out 2> /tmp/fs2_cp_noent.err > /dev/null
cp_noent_rc=$?
check cp_noent_rc "$cp_noent_rc" 1
check cp_noent_msg "$(grep -c 'No such file or directory' /tmp/fs2_cp_noent.err)" 1
mv D:/FS2/missing D:/FS2/out 2> /tmp/fs2_mv_noent.err > /dev/null
mv_noent_rc=$?
check mv_noent_rc "$mv_noent_rc" 1
check mv_noent_msg "$(grep -c 'No such file or directory' /tmp/fs2_mv_noent.err)" 1

# --- tmpfs POSIX permissions and errors (FAT16 has no POSIX mode bits) ----
mkdir -p /tmp/fs2/ne
printf 'x' > /tmp/fs2/ne/f
rmdir /tmp/fs2/ne 2> /tmp/fs2_tmp_ne.err > /dev/null
tmp_ne_rc=$?
check tmp_rmdir_notempty_rc "$tmp_ne_rc" 1
check tmp_rmdir_notempty_msg "$(grep -c 'Directory not empty' /tmp/fs2_tmp_ne.err)" 1
mkdir /tmp/fs2/ro
printf 'inside' > /tmp/fs2/ro/inner
printf 'src' > /tmp/fs2/src
chmod 0555 /tmp/fs2/ro
mkdir /tmp/fs2/ro/x 2> /tmp/fs2_ro_mkdir.err > /dev/null
ro_mkdir_rc=$?
check tmp_ro_mkdir_rc "$ro_mkdir_rc" 1
check tmp_ro_mkdir_msg "$(grep -c 'Permission denied' /tmp/fs2_ro_mkdir.err)" 1
check tmp_ro_mkdir_gone "$(absent /tmp/fs2/ro/x)" absent
cp /tmp/fs2/src /tmp/fs2/ro/copy 2> /tmp/fs2_ro_cp.err > /dev/null
ro_cp_rc=$?
check tmp_ro_cp_rc "$ro_cp_rc" 1
check tmp_ro_cp_msg "$(grep -c 'Permission denied' /tmp/fs2_ro_cp.err)" 1
check tmp_ro_cp_gone "$(absent /tmp/fs2/ro/copy)" absent
mv /tmp/fs2/src /tmp/fs2/ro/moved 2> /tmp/fs2_ro_mv.err > /dev/null
ro_mv_rc=$?
check tmp_ro_mv_rc "$ro_mv_rc" 1
check tmp_ro_mv_msg "$(grep -c 'Permission denied' /tmp/fs2_ro_mv.err)" 1
check tmp_ro_mv_source_kept "$(cat /tmp/fs2/src)" src
rm /tmp/fs2/ro/inner 2> /tmp/fs2_ro_rm.err > /dev/null
ro_rm_rc=$?
check tmp_ro_rm_rc "$ro_rm_rc" 1
check tmp_ro_rm_msg "$(grep -c 'Permission denied' /tmp/fs2_ro_rm.err)" 1
check tmp_ro_rm_kept "$(cat /tmp/fs2/ro/inner)" inside
chmod 0755 /tmp/fs2/ro

# --- recursive rm and cp -r on FAT16 D: -----------------------------------
mkdir -p D:/FS2/tree/deep
printf 'tree' > D:/FS2/tree/deep/t.txt
cp -r D:/FS2/tree D:/FS2/treecopy
check cp_r_d_rc "$?" 0
check_file cp_r_d_content D:/FS2/treecopy/deep/t.txt tree
rm -r D:/FS2/tree
check rm_r_d_rc "$?" 0
check rm_r_d_gone "$(absent D:/FS2/tree)" absent
check rm_r_d_kept "$(absent D:/FS2/treecopy/deep/t.txt)" present
rm -r D:/FS2/treecopy
check rm_r_d_copy_rc "$?" 0
check rm_r_d_copy_gone "$(absent D:/FS2/treecopy)" absent

# --- leave data on D: for the reboot check --------------------------------
mkdir D:/FS2/persist
check persist_dir_rc "$?" 0
printf 'persist-0.1.797' > D:/FS2/persist/flag.txt
check persist_write_rc "$?" 0
cp D:/FS2/persist/flag.txt D:/FS2/persist/copy.txt
check persist_cp_rc "$?" 0
mkdir D:/FS2/persist/keep
mv D:/FS2/persist/copy.txt D:/FS2/persist/keep/moved.txt
check persist_mv_rc "$?" 0
check_file persist_keep D:/FS2/persist/keep/moved.txt persist-0.1.797
sync
echo "unixfs2: persisted D:/FS2/persist/flag.txt and keep/moved.txt"
if [ $bad = 0 ]; then
    echo "unixfs2: ALL OK ($ok checks)"
else
    echo "unixfs2: $bad FAILURES"
    exit 1
fi
