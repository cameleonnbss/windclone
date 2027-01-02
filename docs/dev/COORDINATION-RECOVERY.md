# Coordination — Récupération (version 0.1.906)

Branche : `freebuff/recovery-906` · base : `main` 0.1.904 (`4260ed9a`).
Ce lot ne touche ni `settings.c`, ni `update.c` (le lot 2 garde `update.c`),
ni les fichiers du lot installation.

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/desktop/restore.c`, `src/kernel/include/restore.h` | point de restauration : `restore_point_create()`, `restore_point_info()`, `restore_point_restore()` (instantané `WCRS1` dans `/restore/point.dat`) |
| `src/kernel/ui/desktop/recovery.c` | console de récupération : touches `C` (créer le point), `L` (détails) et `P` (restauration), lignes d'aide et journal `recovery: restore point ...` |
| `tools/tests/recovery_restore_e2e.py`, `tools/tests/recovery-restore-e2e.sh` | scénario QEMU du point de restauration |
| `docs/system/RECOVERY.md`, `docs/dev/COORDINATION-RECOVERY.md` | documentation |
| `.github/workflows/distro.yml` | étapes « update rollback » et « recovery restore » |
| `src/kernel/include/version.h` | 0.1.906 |

## Fonctionnement

1. Console de récupération, touche `C` : `restore_point_create()` écrit
   l'instantané du magasin persistant (hors `/restore/`) avec version et date
   et appelle `disk_save()`.
2. Touche `L` : lecture de l'en-tête (version, fichiers, octets). Touche `P` :
   réécriture de tous les fichiers du point, retrait des fichiers ajoutés
   depuis (hors `/restore/`), version remise en mémoire, `disk_save()` et
   journal `restore: point restored ...`.
3. Les réparations existantes restent disponibles dans la même console :
   `F` (fsck), `M` (entrée MBR 0x99), `B` (secteur de démarrage), `R`
   (redémarrage), `Echap` (bureau). La réinitialisation des paramètres et le
   mode sans échec sont inchangés.

## Preuve QEMU

`./tools/tests/recovery-restore-e2e.sh windclone.iso` — détail dans
`docs/system/RECOVERY.md`. Captures : `captures/point-restauration-cree.png`,
`captures/recovery-console.png`, `captures/restauration-point.png`,
`captures/bureau-apres-restauration.png`.
