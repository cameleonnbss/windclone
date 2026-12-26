# Coordination des lots WindClone

Tableau partagé entre agents : un lot = une issue ouverte = une branche
`freebuff/<sujet>` = une fusion sur `main`.  Aucune réécriture d'historique,
aucun force push.

| Date | Agent | Lot | Fichiers | Version | État |
| --- | --- | --- | --- | --- | --- |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #6 — `/bin/awk`, outil Unix manquant | `src/user/awk_core.h`, `src/user/awk.c`, `tests/cxx/awk_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.545 | livré sur `main` (PR #8 fusionnée, `dd4b160`), test hôte 45/45 vert, compilation freestanding `build/awk` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #9 — `/bin/tar` (ustar), lister, extraire, créer | `src/user/tar_core.h`, `src/user/tar.c`, `tests/cxx/tar_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.546 | livré sur `main` (PR #10 fusionnée, `61d9ea9`), test hôte 37/37 vert, compilation freestanding `build/tar` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #12 — `/bin/gzip` et `/bin/gunzip` (DEFLATE réel, gzip) | `src/user/gzip_core.h`, `src/user/gzip.c`, `tests/cxx/gzip_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.547 | livré sur `main`, test hôte `gzip_host_test` vert (aller-retour texte/binaire, vecteurs GNU gzip, erreurs CRC/troncature), compilation freestanding `build/gzip` + `build/gunzip` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | jeux/.exe | Issue #7 — chargement dynamique de DLL (`LoadLibraryA`, `GetProcAddress`, `FreeLibrary`, `DllMain` attach/detach), exemples `HelloDll.dll` + `HelloDynamic.exe`, test E2E et capture `captures/pe-dll-01.png` | `src/kernel/win32_api.h`, `src/kernel/win32.c`, `src/kernel/win32.h`, `src/kernel/pe_run.c`, `src/kernel/version.h`, `Makefile`, `tools/mkinitrd.sh`, `tests/pe/hello_dll.c`, `tests/pe/hello_dynamic.c`, `tests/test-pe.py`, `docs/WIN32.md`, `docs/COORDINATION.md`, `captures/pe-dll-01.png` | 0.1.548 | livré sur `main` (PR à venir), build nasm/gcc/mingw OK, `tests/test-pe.py` vert en QEMU, capture réelle dans `captures/` |

## Reste à faire (noyau / base Unix)

- `/bin/make`, `cron`, support des locales dans `sed`/`grep`/`awk`.
- `awk` : fonctions utilisateur, plages `pat1,pat2`, `FS` multi-caractères en
  regex, nombres décimaux si une bibliothèque flottante est ajoutée.
- `tar` : décompression gzip (`-z`), restauration uid/gid/mtime (nécessite
  utime), liens durs en création/extraction.

## Reste à faire (jeux / .exe)

- Aucun fichier `wincraft*` touché par le lot jeux/.exe.
- Prochaines pistes du lot jeux/.exe : threads Win32 (`CreateThread`,
  `WaitForSingleObject`), SEH, contrôles souris/manette pour Doom, nouvelles
  cartes ; limite actuelle de la DLL dynamique : 8 modules max, imports d'une
  DLL dynamique seulement vers `WIN32.DLL`, pas de compteur de références.
