#!/bin/sh
# WindClone wc-fsck : relecture invite des images NTFS et ext4 montees.
# /dev/sdb = image NTFS (montee en lecture seule), /dev/sdd = image ext4
# montee au demarrage par /etc/fstab sur /mnt/ext2b.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "wcfsck: $name ok"
        ok=$((ok + 1))
    else
        echo "wcfsck: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /mnt/ntfs
mount -t ntfs /dev/sdb /mnt/ntfs
check_rc() {
    name=$1 rc=$2
    if [ "$rc" = "0" ]; then
        echo "wcfsck: $name ok"
        ok=$((ok + 1))
    else
        echo "wcfsck: $name FAIL rc=$rc"
        bad=$((bad + 1))
    fi
}
check_rc ntfs_mount "$?"
check ntfs_mount_list "$(grep -c ' /mnt/ntfs ntfs' /proc/mounts)" 1
check ntfs_resident "$(cat /mnt/ntfs/bonjour.txt)" "Bonjour NTFS depuis WindClone"
check ntfs_long_first "$(head -n 1 '/mnt/ntfs/Rapport long NTFS.txt')" "NTFS-DEBUT-LONG"
check ntfs_long_last "$(tail -n 1 '/mnt/ntfs/Rapport long NTFS.txt')" "NTFS-FIN-LONG"
check ntfs_long_size "$(stat -c '%s' '/mnt/ntfs/Rapport long NTFS.txt')" "4431"
ls /mnt/ntfs > /tmp/wcfsck.ls
check ntfs_ls_long "$(grep -c 'Rapport long NTFS.txt' /tmp/wcfsck.ls)" 1
check ntfs_ls_res "$(grep -c 'bonjour.txt' /tmp/wcfsck.ls)" 1

# Repertoire /Beaucoup : 40 fichiers, index deborde en $INDEX_ALLOCATION
# (deux blocs INDX : entrees 0..19, cle separateur 20, entrees 21..39).
ls -1 /mnt/ntfs/Beaucoup > /tmp/wcfsck.many
check ntfs_many_ls "$(grep -c 'fichier-' /tmp/wcfsck.many)" 40
check ntfs_many_first "$(cat /mnt/ntfs/Beaucoup/fichier-00.txt)" "contenu fichier 00"
check ntfs_many_mid "$(cat /mnt/ntfs/Beaucoup/fichier-20.txt)" "contenu fichier 20"
check ntfs_many_last "$(cat /mnt/ntfs/Beaucoup/fichier-39.txt)" "contenu fichier 39"
check ntfs_many_size "$(stat -c '%s' /mnt/ntfs/Beaucoup/fichier-39.txt)" "19"

# ext4 : monte au boot par fstab (/dev/sdd -> /mnt/ext2b), fichier 5531 octets
# sur deux blocs de 4096 octets via extents.
check ext4_mount_list "$(grep -c ' /mnt/ext2b ' /proc/mounts)" 1
check ext4_first "$(head -n 1 /mnt/ext2b/rapport-ext4.txt)" "EXT4-DEBUT-LONG"
check ext4_last "$(tail -n 1 /mnt/ext2b/rapport-ext4.txt)" "EXT4-FIN-LONG"
check ext4_size "$(stat -c '%s' /mnt/ext2b/rapport-ext4.txt)" "5531"
check ext4_inline "$(grep -c 'EXT4-DEBUT-LONG' /mnt/ext2b/rapport-ext4.txt)" 1

# Montage explicite ext4 sur /mnt/ext4 (meme image, lecture seule).
mkdir -p /mnt/ext4
mount -t ext4 /dev/sdd /mnt/ext4
check_rc ext4_mount "$?"
check ext4_mount_second "$(head -n 1 /mnt/ext4/rapport-ext4.txt)" "EXT4-DEBUT-LONG"

# Fichiers repares par wc-fsck avant le demarrage : nom trop long deplace
# dans /lost+found, double allocation recopiee sur un nouveau bloc, taille
# folle tronquee, bloc inexistant retire.
lost_n=$(ls /mnt/ext4/lost+found 2>/dev/null | grep -c 'nom-trop-long')
check ext4_recup_ok "$lost_n" 1
check ext4_double_ok "$(cat /mnt/ext4/double-b.txt)" "double-a"
check ext4_double_a "$(cat /mnt/ext4/double-a.txt)" "double-a"
check ext4_taille_zero "$(stat -c '%s' /mnt/ext4/taille-folle.txt)" "4096"
check ext4_badbloc_zero "$(stat -c '%s' /mnt/ext4/bloc-inexistant.txt)" "0"

echo "wcfsck: ok=$ok bad=$bad"
if [ "$bad" = "0" ]; then
    echo "wcfsck: GUEST OK"
else
    echo "wcfsck: GUEST FAIL"
fi
