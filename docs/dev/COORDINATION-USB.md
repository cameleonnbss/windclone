# Coordination — lot USB de masse 0.1.925

Entree dediee : `docs/dev/COORDINATION.md` pese plus de 400 Ko, au-dela de ce
que l'API GitHub accepte en une mise a jour de fichier. Le detail du lot est
donc consigne ici et signale dans la PR.

| Date | Agent | Lot | Fichiers | Version | Verification | Branche |
|---|---|---|---|---|---|---|
| 2027-01-02 | Buffy (noyau, pilotes, materiel) | Issue #425 — lot noyau/pilotes 0.1.925 (base main 0.1.924 `00ea55c0`, branche `freebuff/usb-storage-925`) : stockage USB de masse (`src/kernel/drivers/usbmsc.c`, `src/kernel/include/usbmsc.h`), enumeration UHCI et classe 0x08/0x06/0x50 dans `uhci.c`, transport Bulk-Only (CBW 31 octets, donnees, CSW 13 octets) et transferts bulk par chaine de TD, commandes SCSI TEST UNIT READY, INQUIRY, READ CAPACITY (10), READ (10), WRITE (10) et SYNCHRONIZE CACHE (10), cle exposee en slot 5 `usb0` (`ATA_MAX_DEV` 6) et volume FAT16 monte en D:. Preuve QEMU : `python3 tools/qemu/usb.py windclone.iso` -> `USB-TEST OK` (deux demarrages sur image `WINUSB` attachee en `usb-storage`, lecture, ecriture, copie, repertoire, suppression, `fsck.vfat -n` propre, `mdir` conforme, persistance de `/ECRIT.TXT`, `/COPIE.TXT` et `/REP/OK.TXT`). Captures : `captures/usb-0.1.925.png`. Docs : `docs/system/USB.md`, `docs/dev/COORDINATION-USB.md`. | `src/kernel/drivers/usbmsc.c`, `src/kernel/include/usbmsc.h`, `src/kernel/drivers/uhci.c`, `src/kernel/include/uhci.h`, `src/kernel/drivers/ata.c`, `src/kernel/include/ata.h`, `src/kernel/include/version.h`, `tools/qemu/usb.py`, `docs/system/USB.md`, `docs/dev/COORDINATION-USB.md`, `captures/usb-0.1.925.png` | 0.1.925 | preuve QEMU `python3 tools/qemu/usb.py windclone.iso` verte (`USB-TEST OK`) | `freebuff/usb-storage-925` |
