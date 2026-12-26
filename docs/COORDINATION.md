# Coordination des lots WindClone

Tableau partagé entre agents : un lot = une issue ouverte = une branche
`freebuff/<sujet>` = une fusion sur `main`.  Aucune réécriture d'historique,
aucun force push.

| Date | Agent | Lot | Fichiers | Version | État |
| --- | --- | --- | --- | --- | --- |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #6 — `/bin/awk`, outil Unix manquant | `src/user/awk_core.h`, `src/user/awk.c`, `tests/cxx/awk_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.545 | livré sur `freebuff/awk`, test hôte 45/45 vert, compilation freestanding `build/awk` OK, pas de QEMU dans le bac à sable |

## Reste à faire (noyau / base Unix)

- `/bin/tar` (lister, extraire, créer des archives ustar ; seul `wcbackup` en
  Python sait créer un tar aujourd'hui).
- `/bin/gzip` / `/bin/gunzip` (compression deflate ; `inflate.c` ne fait que
  décompresser).
- `/bin/make`, `cron`, support des locales dans `sed`/`grep`/`awk`.
- `awk` : fonctions utilisateur, plages `pat1,pat2`, `FS` multi-caractères en
  regex, nombres décimaux si une bibliothèque flottante est ajoutée.
