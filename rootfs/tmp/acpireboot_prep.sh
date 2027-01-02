#!/bin/sh
# WindClone redemarrage ACPI (0.1.933) : fichier ext2 a retrouver apres reset.
printf 'REBOOT-PERSIST-0.1.933' > /mnt/ext2/reboot-me.txt
echo acpireboot: prepared
exit 0
