# Coordination — Réparation du disque (version 0.1.922)

Branche : `freebuff/repair-922` · base : `main` 0.1.920.

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/desktop/repairwin.c`, `src/kernel/include/repairwin.h` | bouton « Réparer le disque » (page SYSTEME), appel à `disk_recovery_fsck()`, résultat affiché et journalisé `repair: ...` |
| `src/kernel/ui/desktop/controlwin.c` | routage affichage / clic / clavier / fermeture vers `repairwin_*` |
| `tools/tests/repair_e2e.py`, `tools/tests/repair-e2e.sh` | scénario QEMU : Paramètres puis console de récupération (F) |
| `docs/system/REPARATION-DISQUE.md`, `docs/dev/COORDINATION-REPAIR.md` | documentation |
| `.github/workflows/distro.yml` | étape « Scenario repair » |
| `src/kernel/include/version.h` | 0.1.922 |

`settings.c` n'est pas modifié. La console de récupération (touche F, `recovery.c`) reste l'entrée équivalente dans l'environnement de récupération. Preuve QEMU : `./tools/tests/repair-e2e.sh windclone.iso`.
