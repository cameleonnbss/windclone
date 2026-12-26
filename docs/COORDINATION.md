# Coordination des lots WindClone

Tableau partagé entre agents : un lot = une issue ouverte = une branche
`freebuff/<sujet>` = une fusion sur `main`.  Aucune réécriture d'historique,
aucun force push.

| Date | Agent | Lot | Fichiers | Version | État |
| --- | --- | --- | --- | --- | --- |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #6 — `/bin/awk`, outil Unix manquant | `src/user/awk_core.h`, `src/user/awk.c`, `tests/cxx/awk_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.545 | livré sur `main` (PR #8 fusionnée, `dd4b160`), test hôte 45/45 vert, compilation freestanding `build/awk` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #9 — `/bin/tar` (ustar), lister, extraire, créer | `src/user/tar_core.h`, `src/user/tar.c`, `tests/cxx/tar_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.546 | livré sur `main` (PR #10 fusionnée, `61d9ea9`), test hôte 37/37 vert, compilation freestanding `build/tar` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | navigateur | Issue #11 — clic milieu sur un lien ouvre un onglet en arrière-plan | `src/user/browser.c`, `src/user/browser_gfx_ui.c`, `tools/qemu-desktop.py`, `tools/local-test.sh`, `src/kernel/version.h`, `README.md`, `docs/COORDINATION.md`, `captures/edge-midlink.png` | 0.1.547 | livré, harnais QEMU `edgemidlink` vert, régression `edgetabs` verte, `make test-cxx` vert, capture réelle `captures/edge-midlink.png` |

## Reste à faire (noyau / base Unix)

- `/bin/gzip` / `/bin/gunzip` (compression deflate ; `inflate.c` ne fait que
  décompresser).
- `/bin/make`, `cron`, support des locales dans `sed`/`grep`/`awk`.
- `awk` : fonctions utilisateur, plages `pat1,pat2`, `FS` multi-caractères en
  regex, nombres décimaux si une bibliothèque flottante est ajoutée.
- `tar` : décompression gzip (`-z`), restauration uid/gid/mtime (nécessite
  utime), liens durs en création/extraction.

## Reste à faire (navigateur)

- Chargement différé de l'onglet ouvert en arrière-plan : aujourd'hui la page
  cible est chargée à la première sélection de l'onglet (Edge la charge tout
  de suite en tâche de fond).
- Ctrl+clic sur un lien pour ouvrir un onglet en arrière-plan.
- Page d'erreur réseau plus proche d'Edge (suggestions, bouton Réessayer
  cliquable).
- CSS : `grid-template-rows`, `gap` en grille, `flex-wrap` sur les cartes.
