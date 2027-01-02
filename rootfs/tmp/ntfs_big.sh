#!/bin/sh
# WindClone NTFS : prepare le point de montage et monte /dev/sdb (image NTFS
# 16 Mio). Le test ntfsbig (fichier 4 Mio + suppression) est lance ensuite
# depuis le terminal.
mkdir -p /mnt/ntfs
mount -t ntfs /dev/sdb /mnt/ntfs
echo "ntfs_big: mount rc=$?"
