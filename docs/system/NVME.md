# Pilote NVMe

`src/kernel/drivers/nvme.c` et `src/kernel/include/nvme.h` pilotent un SSD
NVMe sur PCIe sans simulation. Le noyau ne depend plus d'ATA ni d'AHCI pour
lire et ecrire un disque d'une machine recente.

## Decouverte et initialisation

- Balayage PCI de la classe `0x010802` (stockage de masse, NVM, NVMe), dans
  l'ordre bus, emplacement, fonction. QEMU expose `1b36:0010` avec
  `-device nvme,drive=nvmedisk,serial=...`.
- Activation MMIO et bus master PCI, mapping de BAR0 en `0x6000200000`, au-dessus
  de la fenetre utilisateur de 2 Gio, comme la fenetre AHCI.
- Lecture de `CAP` et `VS`, masquage des interruptions (`INTMS`), reset
  `CC.EN=0` puis attente `CSTS.RDY=0`, `AQA` et `ASQ`/`ACQ` (32 entrees de
  chaque cote, une page 4 Kio alignee), `CC.EN=1` avec `IOSQES=6` et
  `IOCQES=4`, attente `CSTS.RDY=1`.
- Commandes admin : `Identify` CNS=1 (modele et numero de serie), `Identify`
  NSID=1 CNS=0 (taille `NSZE`, format de secteur `LBAF`/`FLBAS`, 512 octets
  exiges), `Create I/O CQ` qid 1 puis `Create I/O SQ` qid 1 (PC=1, CQID=1).

## Files et entrees-sorties

- Une file de soumission et une file de completion admin, une paire de files
  E/S de 32 entrees chacune.
- Chaque commande recoit un CID. Le CQE est attendu par sondage du bit de
  phase ; la tete de CQ avance et la sonnette CQ est mise a jour.
- La boucle de sondage lit `CSTS` en MMIO : sous TCG mono-thread, cette
  lecture de registre fait sortir le vCPU vers le modele d'appareil QEMU,
  sans quoi le CQE n'arrive jamais.
- Les donnees passent par une page de rebond de 4 Kio (PRP1), huit secteurs
  de 512 octets par commande. Commandes utilisees : `NVM Read` 0x02,
  `NVM Write` 0x01 et `NVM Flush` 0x00 (NSID dans CDW10).

## Integration disque

Le pilote remplit la meme structure `ata_dev_info` que les autres disques.
Il occupe le slot 5 de `ata.c` (`nvme0`, `ATA_MAX_DEV` vaut 6) : `ata_dev_read`,
`ata_dev_write` et `ata_dev_flush` passent par NVMe pour ce slot. `disk.c`
voit un disque ordinaire (`sd_name` couvre les slots 0 a 5) et monte ses
volumes FAT en D:, E:, etc., avec le meme controle de montage que ATA et
AHCI.

## Preuve QEMU

Commande exacte :

```sh
python3 tools/qemu/nvme.py windclone.iso
```

Le scenario cree une image FAT16 `WINNVME` de 64 Mio, ecrit `/NVME.TXT` avec
`mcopy`, puis fait deux demarrages avec
`-device nvme,drive=nvmedisk,serial=WCNVME01`.

Boot 1, lignes observees dans le journal serie :

```
nvme: controller 0x1b36:0x10 at 0:4.0
nvme: BAR0=0xfebb0000 CAP=0x4018200f0107ff VS=1.4.0 mqes=2048 dstrd=0
nvme: admin queue ready depth=32
nvme: model "QEMU NVMe Ctrl" serial "WCNVME01" namespace 1 sectors=131072 lba=512 - registered as ata slot 5
[ata] slot nvme0: QEMU NVMe Ctrl, sectors=131072 (NVMe)
vol: D: FAT16 "WINNVME" 67108864 bytes, free ... bytes, ata=5 part_lba=0
mount: D: FAT16 mounted read-write label="WINNVME" ... check=ok
```

Le shell lit `/NVME.TXT`, cree `/ECRIT.TXT` (13 octets), le copie dans
`/COPIE.TXT`, cree `/REP`, supprime `/NVME.TXT`. Cote hote, `fsck.vfat -n`
reste propre et `mdir` liste `ECRIT.TXT`, `COPIE.TXT` et `REP` sans
`NVME.TXT`. Boot 2 : le volume D: remonte, `type D:/ECRIT.TXT` relit
`bonjour nvme`, `/COPIE.TXT` et `/REP` sont intacts.

Sortie du scenario :

```
    ok: nvme boot 1 (slot 5, D: WINNVME, read/write/delete, fsck.vfat clean)
    ok: nvme boot 2 (files persist across reboot)
NVME-TEST OK
```

Capture : `captures/nvme-0.1.923.png`.

## Limites

- Un seul namespace (NSID 1) et un seul controleur NVMe.
- Files de 32 entrees, 8 secteurs par commande, interrogation par sondage
  (pas d'IRQ MSI/MSI-X).
- Format de secteur 512 octets exige ; un namespace en 4 Kio n'est pas monte.
- Pas de commandes admin au-dela d'Identify et de la creation des files.
