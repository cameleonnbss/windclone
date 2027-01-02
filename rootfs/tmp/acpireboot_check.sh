#!/bin/sh
# Verification apres reset (0.1.933) : le fichier ext2 ecrit avant l'arret.
v=$(cat /mnt/ext2/reboot-me.txt)
echo "acpireboot: after reset value=$v"
if [ "$v" = "REBOOT-PERSIST-0.1.933" ]; then
    echo "acpireboot: PERSIST OK"
else
    echo "acpireboot: PERSIST FAIL"
fi
exit 0
