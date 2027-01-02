#!/bin/sh
# WindClone ext2 disque (0.1.928) : /etc/fstab monte deux images ext2 reelles
# (/dev/sdb sur /mnt/ext2, /dev/sdd sur /mnt/ext2b). Cycle complet, 1 Mio,
# fsync, disque plein, df, lecture seule, umount/mount et deux disques.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "ext2rw: $name ok"
        ok=$((ok + 1))
    else
        echo "ext2rw: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check_rc() {
    name=$1 rc=$2
    if [ "$rc" = "0" ]; then
        echo "ext2rw: $name ok"
        ok=$((ok + 1))
    else
        echo "ext2rw: $name FAIL rc=$rc"
        bad=$((bad + 1))
    fi
}

# 1. fstab lu au demarrage : les deux montages ext2 sont la.
check fstab_a "$(grep -c ' /mnt/ext2 ext2' /proc/mounts)" 1
check fstab_b "$(grep -c ' /mnt/ext2b ext2' /proc/mounts)" 1
check mount_fs_a "$(grep ' /mnt/ext2 ' /proc/mounts | awk '{print $3}')" ext2

# 2. Lecture de l'image ext2 reelle A : fichiers, dossier, lien symbolique.
check readme "$(cat /mnt/ext2/readme.txt)" "hello ext2"
check symlink_target "$(readlink /mnt/ext2/link.txt)" "readme.txt"
check symlink_read "$(cat /mnt/ext2/link.txt)" "hello ext2"
check pattern_size "$(stat -c '%s' /mnt/ext2/data/pattern.bin)" 12345
ls /mnt/ext2 > /tmp/ext2rw.ls
check ls_root "$(grep -c 'readme.txt' /tmp/ext2rw.ls)" 1
ls /mnt/ext2/data > /tmp/ext2rw.lsdata
check ls_data "$(grep -c 'pattern.bin' /tmp/ext2rw.lsdata)" 1
check b_only "$(cat /mnt/ext2b/bonly.txt)" "seulement-disque-B"

# 3. Cycle creation / ecriture / ajout / troncature / renommage / suppression.
printf 'abc' > /mnt/ext2/work.txt
check_rc create_rc $?
printf 'def' >> /mnt/ext2/work.txt
check append "$(cat /mnt/ext2/work.txt)" "abcdef"
printf 'abcd' > /mnt/ext2/work.txt
check trunc_open "$(cat /mnt/ext2/work.txt)" "abcd"
printf '0123456789' > /mnt/ext2/trunc.txt
truncate -s 4 /mnt/ext2/trunc.txt
check_rc truncate_rc $?
check trunc_content "$(cat /mnt/ext2/trunc.txt)" "0123"
check trunc_size "$(stat -c '%s' /mnt/ext2/trunc.txt)" 4
mv /mnt/ext2/work.txt /mnt/ext2/moved.txt
check_rc rename_rc $?
check old_gone "$(test -e /mnt/ext2/work.txt && echo yes || echo no)" no
check renamed "$(cat /mnt/ext2/moved.txt)" "abcd"
mkdir /mnt/ext2/docs
check_rc mkdir_rc $?
printf 'inside-data' > /mnt/ext2/docs/inside.txt
check nested "$(cat /mnt/ext2/docs/inside.txt)" "inside-data"
rm --purge /mnt/ext2/moved.txt
check_rc unlink_rc $?
check unlinked "$(test -e /mnt/ext2/moved.txt && echo yes || echo no)" no

# 4. Superbloc et df reels : un fichier de 1 Mio consomme des blocs.
DF0=$(df /mnt/ext2 | awk 'NR==2 {print $4}')
printf '' > /tmp/mega.src
i=0
while [ $i -lt 20 ]; do
    cat /bin/sh >> /tmp/mega.src
    i=$((i + 1))
done
truncate -s 1048576 /tmp/mega.src
cp /tmp/mega.src /mnt/ext2/mega.bin
check_rc mega_cp_rc $?
check mega_size "$(stat -c '%s' /mnt/ext2/mega.bin)" 1048576
cmp /tmp/mega.src /mnt/ext2/mega.bin
check_rc mega_cmp_rc $?
DF1=$(df /mnt/ext2 | awk 'NR==2 {print $4}')
if [ "$DF1" -lt "$DF0" ]; then
    echo "ext2rw: df_blocks_decreased ok ($DF0 -> $DF1)"
    ok=$((ok + 1))
else
    echo "ext2rw: df_blocks_decreased FAIL ($DF0 -> $DF1)"
    bad=$((bad + 1))
fi
check df_type "$(df /mnt/ext2 | awk 'NR==2 {print $1}')" ext2

# 5. fsync reel : tee appelle wc_fsync avant de fermer.
printf 'FSYNCQEMU-928' | tee /mnt/ext2/fsynced.txt > /tmp/tee.out
check fsync_content "$(cat /mnt/ext2/fsynced.txt)" "FSYNCQEMU-928"

# 6. Disque plein : erreur propre, pas de corruption, blocs rendus.
FREE0=$(df /mnt/ext2 | awk 'NR==2 {print $4}')
dd if=/dev/zero of=/mnt/ext2/fill.bin bs=1024 count=8000 >/dev/null 2>&1
FILLRC=$?
if [ "$FILLRC" -ne 0 ]; then
    echo "ext2rw: full_disk_error ok (rc=$FILLRC)"
    ok=$((ok + 1))
else
    echo "ext2rw: full_disk_error FAIL (dd succeeded)"
    bad=$((bad + 1))
fi
rm --purge -f /mnt/ext2/fill.bin
FREE1=$(df /mnt/ext2 | awk 'NR==2 {print $4}')
check full_disk_blocks_restored "$FREE1" "$FREE0"

# 7. Deux disques en meme temps : meme nom, contenus differents.
printf 'DISK-A-928' > /mnt/ext2/same.txt
printf 'DISK-B-928-EXT2' > /mnt/ext2b/same.txt
check same_a "$(cat /mnt/ext2/same.txt)" "DISK-A-928"
check same_b "$(cat /mnt/ext2b/same.txt)" "DISK-B-928-EXT2"
printf 'DISK-A-NOUVEAU' > /mnt/ext2/same.txt
check same_a2 "$(cat /mnt/ext2/same.txt)" "DISK-A-NOUVEAU"
check same_b2 "$(cat /mnt/ext2b/same.txt)" "DISK-B-928-EXT2"

# 8. Montage en lecture seule : ecriture refusee proprement.
mount -o remount,ro /mnt/ext2
check_rc remount_ro_rc $?
if printf 'x' > /mnt/ext2/rodeny.txt 2>/dev/null; then
    echo "ext2rw: ro_write_refused FAIL (write accepted)"
    bad=$((bad + 1))
else
    echo "ext2rw: ro_write_refused ok"
    ok=$((ok + 1))
fi
check ro_file_absent "$(test -e /mnt/ext2/rodeny.txt && echo yes || echo no)" no
mount -o remount,rw /mnt/ext2
check_rc remount_rw_rc $?
printf 'rw-again' > /mnt/ext2/rodeny.txt
check rw_after_remount "$(cat /mnt/ext2/rodeny.txt)" "rw-again"
rm --purge /mnt/ext2/rodeny.txt

# 9. umount puis remount : tout est la sur les deux disques.
umount /mnt/ext2
check_rc umount_a_rc $?
check umounted_a "$(grep -c ' /mnt/ext2 ' /proc/mounts)" 0
umount /mnt/ext2b
check_rc umount_b_rc $?
check umounted_b "$(grep -c ' /mnt/ext2b ' /proc/mounts)" 0
mount -t ext2 /dev/sdb /mnt/ext2
check_rc mount_a_rc $?
mount /dev/sdd /mnt/ext2b
check_rc mount_b_rc $?
check remount_readme "$(cat /mnt/ext2/readme.txt)" "hello ext2"
check remount_link "$(cat /mnt/ext2/link.txt)" "hello ext2"
check remount_nested "$(cat /mnt/ext2/docs/inside.txt)" "inside-data"
check remount_trunc "$(cat /mnt/ext2/trunc.txt)" "0123"
check remount_fsync "$(cat /mnt/ext2/fsynced.txt)" "FSYNCQEMU-928"
check remount_mega_size "$(stat -c '%s' /mnt/ext2/mega.bin)" 1048576
cmp /tmp/mega.src /mnt/ext2/mega.bin
check_rc remount_mega_cmp_rc $?
check remount_b_only "$(cat /mnt/ext2b/bonly.txt)" "seulement-disque-B"
check remount_same_a "$(cat /mnt/ext2/same.txt)" "DISK-A-NOUVEAU"
check remount_same_b "$(cat /mnt/ext2b/same.txt)" "DISK-B-928-EXT2"
check remount_deleted "$(test -e /mnt/ext2/moved.txt && echo yes || echo no)" no

if [ $bad = 0 ]; then
    echo "ext2rw: ALL OK ($ok checks)"
else
    echo "ext2rw: $bad FAILURES"
    exit 1
fi
