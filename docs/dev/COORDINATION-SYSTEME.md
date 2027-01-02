# Coordination — Page Système (version 0.1.907)

Branche : `freebuff/systeme-907` · base : `main` 0.1.904 (`4260ed9a`).
Ce lot n'écrit pas dans `settings.c` (321 Kio, au-delà de la limite de l'API) :
il ajoute un fichier dédié et ne touche que `controlwin.c` (26 Kio).

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/desktop/systempage.c`, `src/kernel/include/systempage.h` | page Système : nom de l'appareil + renommage persistant, spécifications réelles, licence MIT |
| `src/kernel/ui/desktop/controlwin.c` | la catégorie SYSTEME appelle `systempage_draw/click/key/shown/closed` à la place de l'ancien contenu de la page 0 |
| `tools/tests/system_page_e2e.py`, `tools/tests/system-page-e2e.sh` | scénario QEMU (ouverture, capture, renommage, persistance, redémarrage) |
| `docs/system/SYSTEME.md`, `docs/dev/COORDINATION-SYSTEME.md` | documentation |
| `.github/workflows/distro.yml` | étape « Scenario system page » |
| `src/kernel/include/version.h` | 0.1.907 |

## Notes

- Le renommage réutilise `settings_set_device_name()` (écrit `/settings.ini`
  clé `device=`, met à jour le nom d'hôte et journalise
  `settings: device name <nom>`).
- Les fichiers du lot installation, Windows Update (0.1.905) et Récupération
  (0.1.906) ne sont pas touchés, sauf `version.h` et `distro.yml` (ajout
  d'étape) qui reçoivent des conflits d'ajout attendus.
- Preuve QEMU : `./tools/tests/system-page-e2e.sh windclone.iso`,
  captures `captures/page-systeme.png` et `captures/page-systeme-renomme.png`.
