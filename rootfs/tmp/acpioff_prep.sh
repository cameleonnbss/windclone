#!/bin/sh
# WindClone arret ACPI (0.1.933) : ecrit sur l'image ext2 avant "Arreter".
printf 'ACPIOFF-0.1.933' > /mnt/ext2/shutdown.txt
mkdir /mnt/ext2/arret 2>/dev/null
printf 'dossier-ok' > /mnt/ext2/arret/preuve.txt
echo acpioff: prepared
exit 0
