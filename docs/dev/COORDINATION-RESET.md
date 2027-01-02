# Coordination — Réinitialisation de Windows (version 0.1.921)

Branche : `freebuff/reset-921` · base : `main` 0.1.907 (rebasée plus tard sur `main` courant).

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/desktop/resetwin.c`, `src/kernel/include/resetwin.h` | dialogue de réinitialisation : choix « Conserver mes fichiers » / « Tout supprimer », confirmation, progression réelle fichier par fichier, journal `reset: ...`, redémarrage propre |
| `src/kernel/ui/desktop/controlwin.c` | bouton « Réinitialiser ce PC » sur la page SYSTEME et routage clic/clavier/fermeture vers `resetwin_*` |
| `tools/tests/reset_e2e.py`, `tools/tests/reset-e2e.sh` | scénario QEMU des deux modes |
| `docs/system/RESET.md`, `docs/dev/COORDINATION-RESET.md` | documentation |
| `.github/workflows/distro.yml` | étape « Scenario reset » |
| `src/kernel/include/version.h` | 0.1.921 |

`settings.c` (321 Kio) n'est pas modifié : le dialogue vit dans un fichier dédié et `controlwin.c` l'appelle. Preuve QEMU : `./tools/tests/reset-e2e.sh windclone.iso` — sortie dans la PR.
