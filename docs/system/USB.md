# Stockage USB de masse

`src/kernel/drivers/usbmsc.c` et `src/kernel/include/usbmsc.h` pilotent une
cle USB de stockage de masse sur le controleur UHCI (`src/kernel/drivers/uhci.c`).
Le volume FAT16 de la cle est monte en D:, comme un disque ATA, AHCI ou NVMe.

## Decouverte et enumeration

- Le controleur UHCI (`8086:7020`) est initialise par `usbhid_init()` au
  demarrage, avant `disk_init()`. Les ports sont sondes et chaque peripherique
  branche est enumere : reset de port, `GET_DESCRIPTOR` device et config,
  `SET_ADDRESS`, `SET_CONFIGURATION`.
- Une interface de classe `0x08` (mass storage), sous-classe `0x06` (SCSI
  transparent) et protocole `0x50` (Bulk-Only Transport) avec un endpoint
  bulk IN et un endpoint bulk OUT est confiee a `usbmsc_probe()`.
- `usbmsc_probe()` envoie le reset Bulk-Only (`bmRequestType 0x21`,
  `bRequest 0xFF`), lit `GET_MAX_LUN` (0), puis interroge le peripherique en
  SCSI : `TEST UNIT READY` 0x00 (avec reprises), `INQUIRY` 0x12 et
  `READ CAPACITY (10)` 0x25.
- Le peripherique apparait dans le journal avec son modele, sa capacite et le
  slot attribue : `usb: MSC ... registered as ata slot 5`.

## Transport BOT et commandes SCSI

- Chaque transaction BOT envoie une CBW de 31 octets (signature `USBS`, tag,
  longueur, drapeaux IN/OUT, LUN 0, CDB de 6 ou 10 octets), la phase de donnees
  eventuelle, puis lit le CSW de 13 octets (signature `USBS` inverse, tag,
  statut). Un statut non nul, un tag different ou une longueur incomplete font
  echouer la commande.
- Le transport bulk utilise une file UHCI dediee : un QH et une chaine de TD
  dans une page 4 Kio, un tampon de rebond de 4 Kio. Chaque TD transporte un
  paquet de la taille `mps` de l'endpoint, avec le bit de bascule DATA
  alterne.
- Commandes utilisees : `INQUIRY` 0x12, `READ CAPACITY (10)` 0x25,
  `READ (10)` 0x28, `WRITE (10)` 0x2A et `SYNCHRONIZE CACHE (10)` 0x35.
  Les transferts de donnees sont limites a 8 secteurs (4 Kio) par commande ;
  `usbmsc_read()` et `usbmsc_write()` decoupent les demandes plus grandes.

## Integration disque

`usbmsc_get_info()` remplit une structure `ata_dev_info`, exposee au slot 5
(`usb0`, `ATA_MAX_DEV` vaut 6) dans `ata.c`. `ata_dev_read`,
`ata_dev_write` et `ata_dev_flush` passent par le transport USB pour ce slot.
`disk.c` voit un disque ordinaire et monte ses volumes FAT en D:, E:, etc.,
avec le meme controle de montage que ATA et AHCI.

## Preuve QEMU

Commande exacte :

```sh
python3 tools/qemu/usb.py windclone.iso
```

Le scenario cree une image FAT16 `WINUSB` de 64 Mio, ecrit `/USB.TXT` avec
`mcopy`, puis demarre avec :

```
-device piix3-usb-uhci
-drive file=...,format=raw,if=none,id=usbdisk
-device usb-storage,drive=usbdisk,serial=WCUSB001
```

Boot 1, lignes observees dans le journal serie :

```
usb: uhci 8086:7020 io=0x0000c040 fl=0x024ab000
usb: port 1 connected
usb: device vid=000046f4 pid=00000001 addr=1
usb: MSC addr=1 vid=0x46f4 pid=0x0001 ep_in=0x0081 ep_out=0x0002 mps=64/64
usb: MSC INQUIRY vendor="QEMU" product="QEMU HARDDISK" rev="2.5+"
usb: MSC model "QEMU QEMU HARDDISK" sectors=131072 lba=512 - registered as ata slot 5
[ata] slot usb0: QEMU QEMU HARDDISK, sectors=131072 (USB)
mount: D: FAT16 mounted read-write label="WINUSB" check=ok errors=0 repaired=0
vol: D: FAT16 "WINUSB" 67108864 bytes, free ... bytes, ata=5 part_lba=0
```

Le shell verifie `volumes` et l'etat du disque (`ata 5 usb0 ...`), lit
`/USB.TXT`, cree `/ECRIT.TXT` (12 octets), le copie dans `/COPIE.TXT`, cree
`/REP` et `/REP/OK.TXT`, supprime `/USB.TXT`. Cote hote, `fsck.vfat -n` reste
propre et `mdir` liste `ECRIT.TXT`, `COPIE.TXT` et `REP` sans `USB.TXT`.
Boot 2 : le volume D: remonte, `type D:/ECRIT.TXT` relit `bonjour usb`,
`/COPIE.TXT` et `/REP/OK.TXT` sont intacts.

Sortie du scenario :

```
    ok: usb boot 1 (slot 5, D: WINUSB, read/write/delete, fsck.vfat clean)
    ok: usb boot 2 (files persist across reboot)
USB-TEST OK
```

Capture : `captures/usb-0.1.925.png`.

## Limites

- Un seul peripherique de stockage USB, BOT uniquement (pas de UAS), sur le
  controleur UHCI; pas de hub USB.
- LUN 0 seulement, secteurs de 512 octets exiges, 8 secteurs par commande.
- Files de 32 entrees cote controleur, interrogation par sondage des TD.
- Branchement a chaud : le port est rescanne par `usbhid_poll()`, mais le
  volume n'est monte qu'au demarrage ou apres un rescan disque.
