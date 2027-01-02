# Coordination — lot NVMe 0.1.923

Entree dediee : `docs/dev/COORDINATION.md` pese 466 Ko, au-dela de ce que
l'API GitHub accepte en une mise a jour de fichier. Le detail du lot est donc
consigne ici et signale dans la PR.

| Date | Agent | Lot | Fichiers | Version | Verification | Branche |
|---|---|---|---|---|---|---|
| 2027-01-01 | Buffy (noyau, pilotes, materiel) | Issue #317 — lot noyau/pilotes 0.1.923 (base main 0.1.910 `f9d28d46`, en-tete de version rebase sur main 0.1.922, branche `freebuff/noyau-nvme-912`) : pilote NVMe reel (`src/kernel/drivers/nvme.c`, `src/kernel/include/nvme.h`), balayage PCI classe `0x010802`, BAR0 en MMIO `0x6000200000`, reset `CC.EN`, files admin et E/S (32 entrees), Identify controller et namespace 1, lecture/ecriture/flush par PRP avec page de rebond 4 Kio (8 secteurs par commande), sondage du CQE avec lecture MMIO `CSTS` ; integration slot 5 `nvme0` dans `ata.c` (`ATA_MAX_DEV` 6), `sd_name` etendu dans `disk.c`, volume FAT16 monte en D:. Preuve QEMU : `python3 tools/qemu/nvme.py windclone.iso` -> `NVME-TEST OK` (deux demarrages, `fsck.vfat -n` propre, `mdir` conforme, persistance de `/ECRIT.TXT`, `/COPIE.TXT` et `/REP`). Captures : `captures/nvme-0.1.923.png`. Docs : `docs/system/NVME.md`, `docs/dev/COORDINATION-NVME.md`. | `src/kernel/drivers/nvme.c`, `src/kernel/include/nvme.h`, `src/kernel/drivers/ata.c`, `src/kernel/include/ata.h`, `src/kernel/drivers/disk.c`, `src/kernel/include/version.h`, `tools/qemu/nvme.py`, `docs/system/NVME.md`, `docs/dev/COORDINATION-NVME.md`, `captures/nvme-0.1.923.png` | 0.1.923 | preuve QEMU `python3 tools/qemu/nvme.py windclone.iso` verte (`NVME-TEST OK`) | `freebuff/noyau-nvme-912` |
