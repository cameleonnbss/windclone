# Coordination des lots WindClone

Tableau partagé entre agents : un lot = une issue ouverte = une branche
`freebuff/<sujet>` = une fusion sur `main`.  Aucune réécriture d'historique,
aucun force push.

| Date | Agent | Lot | Fichiers | Version | État |
| --- | --- | --- | --- | --- | --- |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #6 — `/bin/awk`, outil Unix manquant | `src/user/awk_core.h`, `src/user/awk.c`, `tests/cxx/awk_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.545 | livré sur `main` (PR #8 fusionnée, `dd4b160`), test hôte 45/45 vert, compilation freestanding `build/awk` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #9 — `/bin/tar` (ustar), lister, extraire, créer | `src/user/tar_core.h`, `src/user/tar.c`, `tests/cxx/tar_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.546 | livré sur `main` (PR #10 fusionnée, `61d9ea9`), test hôte 37/37 vert, compilation freestanding `build/tar` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #12 — `/bin/gzip` et `/bin/gunzip` (DEFLATE réel, gzip) | `src/user/gzip_core.h`, `src/user/gzip.c`, `tests/cxx/gzip_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.547 | livré sur `main`, test hôte `gzip_host_test` vert (aller-retour texte/binaire, vecteurs GNU gzip, erreurs CRC/troncature), compilation freestanding `build/gzip` + `build/gunzip` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #14 — `/bin/make` minimal (cibles, dépendances, variables, `$@`/`$<`/`$^`, `.PHONY`) | `src/user/make_core.h`, `src/user/make.c`, `tests/cxx/make_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.548 | livré sur `main`, test hôte `make_host_test` vert 51/51 (dont construction réelle d'un projet C à deux fichiers via gcc/sh), compilation freestanding `build/make` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (WinCraft) | Issue #5 — WinCraft étape 13 : biomes (climat, relief, végétation, carte journalisée) | `src/kernel/wincraft_biomes.h`, `src/kernel/wincraft.c`, `src/kernel/version.h`, `tests/cxx/wincraft_biomes_test.cpp`, `tools/wincraft-test.py`, `docs/WINCRAFT.md`, `plans/wincraft-spec.md`, `Makefile`, `captures/wincraft-16-biomes.png`, `docs/COORDINATION.md` | 0.1.549 | livré sur `main` : test hôte `wincraft_biomes_test` 712 vérifications vertes, ISO construite, E2E QEMU `wincraft-test.py` vert (6 biomes : ocean=1459 beach=1195 plains=3335 forest=5336 desert=2550 snow=2509), capture réelle 512×384 |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #16 — `crond` en espace utilisateur et `/bin/crontab` | `src/user/cron_core.h`, `src/user/crond.c`, `src/user/crontab.c`, `tests/cxx/cron_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.550 | livré sur `main`, test hôte `cron_host_test` vert 92/92, compilations freestanding `build/crond` et `build/crontab` OK, aucun changement noyau/ordonnanceur, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #20 — locales de base (`LANG`/`LC_ALL`, `setlocale`, catalogues UTF-8 fr_FR/en_US, `/bin/locale`, `/bin/localedef`) | `src/user/locale_core.h`, `src/user/locale_user.h`, `src/user/locale.c`, `src/user/localedef.c`, `src/user/date.c`, `src/user/ls.c`, `src/user/cat.c`, `src/user/mkdir.c`, `src/user/rm.c`, `tests/cxx/locale_test.c`, `rootfs/usr/share/locale/**`, `tools/mkinitrd.sh`, `Makefile`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `CREDITS.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.558 | livré sur `main`, test hôte `locale_host_test` vert 105/105, compilation freestanding `build/locale`, `build/localedef`, `build/date`, `build/ls`, `build/cat`, `build/mkdir`, `build/rm` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #31 — `/bin/df` et `/bin/du` (tailles lisibles, sommes récursives), complément `docs/UNIX.md` | `src/user/dfdu_core.h`, `src/user/df.c`, `src/user/du.c`, `tests/cxx/dfdu_test.c`, `Makefile`, `tools/mkinitrd.sh`, `src/kernel/startmenu.c`, `docs/UNIX.md`, `CREDITS.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.561 | livré sur `main`, test hôte `dfdu_host_test` vert 28/28, compilations freestanding `build/df` et `build/du` OK, pas de QEMU dans le bac à sable |
| 2026-12-26 | Buffy (applis/fidélité) | Issue #3 — Horloge Windows 11 : rail, alarmes persistantes, villes, minuteur, chronomètre, thème sombre | `src/kernel/clockwin.c`, `tools/qemu-desktop.py`, `docs/HORLOGE.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/horloge-*.png` | 0.1.551 | livré sur `main` (PR #17 fusionnée), `make` OK (ISO 0.1.551), scénario QEMU `clockwin` vert sur l'ISO finale, 4 captures réelles, `check-icons` vert |
| 2026-12-26 | navigateur | Issue #11 — clic milieu sur un lien ouvre un onglet en arrière-plan | `src/user/browser.c`, `src/user/browser_gfx_ui.c`, `tools/qemu-desktop.py`, `tools/local-test.sh`, `src/kernel/version.h`, `README.md`, `docs/COORDINATION.md`, `captures/edge-midlink.png` | 0.1.552 | livré, harnais QEMU `edgemidlink` vert, régression `edgetabs` verte, `make test-cxx` vert, capture réelle `captures/edge-midlink.png` |
| 2026-12-26 | jeux/.exe | Issue #7 — chargement dynamique de DLL (`LoadLibraryA`, `GetProcAddress`, `FreeLibrary`, `DllMain` attach/detach), exemples `HelloDll.dll` + `HelloDynamic.exe`, test E2E et capture `captures/pe-dll-01.png` | `src/kernel/win32_api.h`, `src/kernel/win32.c`, `src/kernel/win32.h`, `src/kernel/pe_run.c`, `src/kernel/version.h`, `Makefile`, `tools/mkinitrd.sh`, `tests/pe/hello_dll.c`, `tests/pe/hello_dynamic.c`, `tests/test-pe.py`, `docs/WIN32.md`, `docs/COORDINATION.md`, `captures/pe-dll-01.png` | 0.1.553 | livré sur `main`, build nasm/gcc/mingw OK, `tests/test-pe.py` vert en QEMU, capture réelle dans `captures/` |
| 2026-12-26 | Buffy (WinCraft) | Issue #21 — WinCraft étape 14 : grottes, minerais par profondeur, torches et éclairage par blocs | `src/kernel/wincraft_caves.h`, `src/kernel/wincraft.c`, `src/kernel/version.h`, `tests/cxx/wincraft_caves_test.cpp`, `tools/wincraft-test.py`, `docs/WINCRAFT.md`, `plans/wincraft-spec.md`, `Makefile`, `captures/wincraft-17-torches.png`, `docs/COORDINATION.md` | 0.1.555 | livré sur `main` : test hôte `wincraft_caves_test` 77 vérifications vertes, ISO construite, E2E QEMU `wincraft-test.py` vert (grottes air=56607 lava=21284, 5 minerais, torche lumière 14), capture réelle 512×384 |

| 2026-12-26 | navigateur | Issue #24 — onglets d'arrière-plan chargés immédiatement, indicateur par onglet, fermeture propre | `src/user/browser.c`, `src/user/browser_gfx_ui.c`, `tools/qemu-desktop.py`, `tools/local-test.sh`, `src/kernel/version.h`, `README.md`, `docs/COORDINATION.md`, `captures/edge-bgtabs.png` | 0.1.554 | livré, harnais QEMU `edgetabbg`, `edgemidlink` et `edgetabs` verts sur l'ISO 0.1.554, `make test-cxx` vert, capture réelle `captures/edge-bgtabs.png` ; chargement immédiat mais séquentiel (le noyau ne mène qu'une requête réseau à la fois) ; ctrl+clic/maj+clic impossibles sans exposer les modificateurs dans l'ABI noyau (hors zone navigateur) |
| 2026-12-26 | jeux/.exe | Issue #27 — threads Win32 (`CreateThread`, `ExitThread`, `WaitForSingleObject`, `Sleep` réel, `CRITICAL_SECTION`, `GetCurrentThreadId`), exemple `HelloThreads.exe` | `src/kernel/win32_api.h`, `src/kernel/win32.c`, `src/kernel/win32.h`, `src/kernel/version.h`, `Makefile`, `tools/mkinitrd.sh`, `tests/pe/hello_threads.c`, `tests/test-pe.py`, `docs/WIN32.md`, `docs/COORDINATION.md`, `captures/pe-threads-01.png` | 0.1.560 | livré sur `main`, build nasm/gcc/mingw OK, `tests/test-pe.py` vert en QEMU (spinner actif pendant Sleep, ordre 1,2,3 sous section critique, 3 threads en contention, jointure), capture réelle `captures/pe-threads-01.png` |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #23 — Gestionnaire des tâches Windows 11 : tri des colonnes, graphique CPU, onglets, thème sombre | `src/kernel/taskmgr.c`, `tools/qemu-desktop.py`, `docs/TACHES.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/taches-*.png` | 0.1.556 | livré sur `main`, `make` OK, scénario QEMU `taskwin11` vert sur l'ISO réelle, 4 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #25 — Menus contextuels Windows 11 : navigation clavier réelle du menu bureau (flèches, sous-menus, Entrée, Échap), coins arrondis et ombre | `src/kernel/desktop.c`, `src/kernel/desktop.h`, `src/kernel/keyboard.c`, `src/kernel/kernel.c`, `tools/qemu-desktop.py`, `docs/MENUS-CONTEXTE.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/menu-clavier.png`, `captures/menu-sousmenu.png` | 0.1.557 | livré sur `main`, `make` OK, scénario QEMU `ctxkey11` vert sur l'ISO réelle, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #29 — Animations et finitions Windows 11 : survol animé des vignettes du menu Démarrer, appui journalisé, respect de `ui_anim`, coins arrondis et ombres cohérents | `src/kernel/startmenu.c`, `tools/qemu-desktop.py`, `docs/FINITIONS.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/finition-survol.png` | 0.1.558 | livré sur `main`, `make` OK, scénario QEMU `finition11` vert sur l'ISO réelle, 1 capture réelle |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #28 — Lecteur multimédia Windows 11 : audio WAV/MP3/AAC, vidéo déléguée au vrai lecteur vidéo `vidplay`, barre de progression, volume, liste de lecture, « Ouvrir avec » accentué et mémorisé | `src/kernel/mediawin.c`, `src/kernel/explorer.c`, `tools/qemu-desktop.py`, `docs/MEDIA.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/media-*.png` | 0.1.559 | livré sur `main`, `make` OK, scénario QEMU `media11` vert sur l'ISO réelle, 3 captures réelles |
| 2026-12-26 | Buffy (WinCraft) | Issue #30 — WinCraft étape 15 : variantes de bois (bouleau, sapin, acacia) et HUD biome | `src/kernel/wincraft_items.h`, `src/kernel/wincraft_biomes.h`, `src/kernel/wincraft.c`, `src/kernel/wincraft_ui.cpp`, `src/kernel/wincraft_logic.hpp`, `tests/cxx/wincraft_biomes_test.cpp`, `tests/cxx/wincraft_logic_test.cpp`, `tools/wincraft-test.py`, `docs/WINCRAFT.md`, `plans/wincraft-spec.md`, `captures/wincraft-18-bois-hud.png`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.560 | livré sur `main` : test hôte vert, ISO 0.1.560 construite, E2E QEMU vert (essences oak/birch/spruce/acacia, HUD biome), capture réelle |
| 2026-12-26 | Buffy (WinCraft) | Issue #32 — WinCraft étape 16 : sauvegarde complète du monde et interface d'inventaire, établi, coffre et four aux couleurs Minecraft | `src/kernel/wincraft.c`, `src/kernel/wincraft_ui.cpp`, `tools/wincraft-test.py`, `docs/WINCRAFT.md`, `plans/wincraft-spec.md`, `captures/wincraft-19-inventaire.png`, `captures/wincraft-20-coffre.png`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.562 | livré sur `main` : test hôte vert, ISO 0.1.562 construite, E2E QEMU vert (sauvegarde/rechargement identiques : blocs, inventaire, coffre, four), captures réelles |
| 2026-12-26 | navigateur | Issue #35 — page d'erreur réseau fidèle à Edge (codes, texte, bouton Réessayer) | `src/user/browser.c`, `src/user/browser_gfx_ui.c`, `tools/wcweb.py`, `tools/qemu-desktop.py`, `tools/local-test.sh`, `docs/COORDINATION.md`, `README.md`, `src/kernel/version.h`, `captures/edge-error.png` | 0.1.567 | livré, harnais QEMU `edgeerror` vert sur l'ISO 0.1.567 (`ERR_NAME_NOT_RESOLVED`, `ERR_CONNECTION_REFUSED`, HTTP 503 + clic Réessayer qui recharge vraiment `/flaky.html`, puis `Page Flaky`), `make test-cxx` vert, capture réelle `captures/edge-error.png` ; `ERR_TIMED_OUT` et `ERR_INTERNET_DISCONNECTED` sont mappés mais pas exercés par le harnais ; scénarios `edgemidlink`/`edgetabbg` restaurés (perdus sur `main` par une fusion d'un autre agent alors que `local-test.sh` les listait encore) |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #33 — Navigation clavier du menu contextuel de l'Explorateur (flèches, sous-menus Affichage/Envoyer vers/Nouveau, Entrée, Échap, surbrillance) | `src/kernel/explorer.c`, `src/kernel/explorer.h`, `src/kernel/keyboard.c`, `src/kernel/kernel.c`, `src/kernel/desktop.c`, `tools/qemu-desktop.py`, `docs/MENUS-CONTEXTE.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/menu-explorateur*.png` | 0.1.564 | livré sur `main`, `make` OK, scénario QEMU `exctxkey11` vert sur l'ISO 0.1.564, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #36 — Transition de fermeture des fenêtres : rétrécissement et glissement vers la barre des tâches sur 800 ms, respect de `ui_anim`, journaux `wm: window closing` puis `wm: window closed` | `src/kernel/desktop.c`, `tools/qemu-desktop.py`, `docs/FINITIONS.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/finition-fermeture.png` | 0.1.565 | livré sur `main`, `make` OK, scénario QEMU `closeanim11` vert sur l'ISO 0.1.565, 1 capture réelle |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #38 — Autostart réel des applications (`/startup.ini`) et onglet Démarrage actif du Gestionnaire des tâches : ajout, activation/désactivation persistantes, lancement au boot | `src/kernel/startup.c`, `src/kernel/startup.h`, `src/kernel/taskmgr.c`, `src/kernel/kernel.c`, `tools/qemu-desktop.py`, `docs/TACHES.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/taches-demarrage.png` | 0.1.566 | livré sur `main`, `make` OK, scénario QEMU `startup11` vert sur l'ISO 0.1.566 (calc lancée puis désactivée et ignorée après redémarrage), 1 capture réelle |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #39 — Validation Explorateur sur l'ISO 0.1.568 : renommer en place/Ctrl+A/Suppr→Corbeille (`exkeys`) et recherche filtrée/triée (`exsearch`), captures réelles | `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/explorateur-recherche.png`, `captures/explorateur-renommer.png` | 0.1.568 | livré sur `main`, `make` OK, scénarios QEMU `exkeys` et `exsearch` verts sur l'ISO 0.1.568, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #40 — Validation Bloc-notes sur l'ISO 0.1.569 : recherche/remplacement, casse, mot entier (`notefind`, `notereplace`), capture réelle | `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/bloc-notes-recherche.png` | 0.1.569 | livré sur `main`, `make` OK, scénarios QEMU `notefind` et `notereplace` verts sur l'ISO 0.1.569, 1 capture réelle |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #42 — Explorateur : 8 scénarios manquants rejoués verts sur l'ISO 0.1.570 (copier/couper/coller, propriétés, adresse, arborescence, glisser-déposer) ; correctif `cmd_dir2` (tampon `here` pendant pour `dir /b` dans le cwd) | `src/kernel/shell.c`, `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/explorateur-proprietes.png`, `captures/explorateur-arborescence.png` | 0.1.570 | livré sur `main`, `make` OK, 8 scénarios QEMU verts sur l'ISO 0.1.570, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #43 — Bloc-notes : `notedit`, `notesave`, `noteencoding`, `notestatut` rejoués verts sur l'ISO 0.1.571 (enregistrer/sous, annuler-rétablir, zoom/police, encodages, statut) | `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/bloc-notes-edition.png`, `captures/bloc-notes-encodage.png` | 0.1.571 | livré sur `main`, `make` OK, 4 scénarios QEMU verts sur l'ISO 0.1.571, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #44 — Peinture : `paintools`, `paintselect`, `paintresize`, `paintclipresize`, `paintpipe` verts sur l'ISO 0.1.572 ; `paintools` utilise le chemin complet `/docs/formes.png` (dialogue ouvert dans `/Users/user`) | `tools/qemu-desktop.py`, `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/peinture-formes.png`, `captures/peinture-redimensionnement.png` | 0.1.572 | livré sur `main`, `make` OK, 5 scénarios QEMU verts sur l'ISO 0.1.572, 2 captures réelles |

| 2026-12-26 | Buffy (applis/fidélité) | Issue #45 — Calculatrice standard/scientifique, Horloge (alarmes + minuteur, son PCM mesuré en WAV), Corbeille (restauration/tri), Photos (affichage/recadrage/rotation/plein écran) : 9 scénarios verts sur l'ISO 0.1.573 ; `calcsci` corrigé pour la grille scientifique actuelle | `tools/qemu-desktop.py`, `docs/APPS-AUDIT.md`, `docs/COORDINATION.md`, `src/kernel/version.h`, `captures/calculatrice-scientifique.png`, `captures/horloge.png`, `captures/corbeille.png`, `captures/photos.png` | 0.1.573 | livré sur `main`, `make` OK, 9 scénarios QEMU verts sur l'ISO 0.1.573, alarme et minuteur vérifiés sur WAV PCM réel (129096 octets), 4 captures réelles |
| 2026-12-26 | Buffy (noyau/base Unix) | Issue #47 — appel `statfs`, chiffres réels pour `df`/`du`, `/proc/mounts` | `src/kernel/wcabi.h`, `src/kernel/tmpfs.c`, `src/kernel/tmpfs.h`, `src/kernel/vfs.c`, `src/kernel/vfs.h`, `src/kernel/syscall.c`, `src/kernel/procfs.c`, `src/user/wcuser.h`, `src/user/dfdu_core.h`, `src/user/df.c`, `src/user/systest.c`, `tests/cxx/dfdu_test.c`, `tools/qemu-desktop.py`, `tools/statfs-e2e.py`, `docs/UNIX.md`, `CREDITS.md`, `docs/COORDINATION.md`, `src/kernel/version.h` | 0.1.574 | livré sur `main`, test hôte `dfdu_host_test` vert 47/47, compilations freestanding `build/df`, `build/du`, `build/systest` et objets noyau `vfs.o`/`tmpfs.o`/`procfs.o`/`syscall.o` OK, pas de QEMU/xorriso/nasm dans le bac à sable (ISO et scénario E2E QEMU non exécutés) |

## Reste à faire (noyau / base Unix)

- support des locales dans `sed`/`grep`/`awk`.
- `cron` : noms de mois/jours, `%` dans les commandes, variables d'environnement de crontab, fuseaux horaires.
- `make` : règles de motifs (`%.o`), fonctions, conditions, `include`, cibles groupées.
- `awk` : fonctions utilisateur, plages `pat1,pat2`, `FS` multi-caractères en
  regex, nombres décimaux si une bibliothèque flottante est ajoutée.
- `tar` : décompression gzip (`-z`), restauration uid/gid/mtime (nécessite
  utime), liens durs en création/extraction.

## Reste à faire (applis / fidélité Windows 11)

- Horloge : report répété toutes les 5 min, fuseaux à demi-heure, curseur de saisie dans les cases heure/minute.
- Prochain lot possible : lecteur multimédia (disposition Windows 11), gestionnaire des tâches (onglet Démarrage réel), menus contextuels et animations du bureau.

## Reste à faire (navigateur)

- Chargement en arrière-plan immédiat mais séquentiel : le noyau ne mène
  qu'une requête réseau à la fois ; un vrai parallélisme demande une API
  réseau asynchrone côté noyau.
- Ctrl+clic et Maj+clic sur un lien : le clavier du noyau tient l'état
  Ctrl/Maj mais ne l'expose pas dans `struct wc_pointer_info` ; il faut
  l'ajouter côté noyau (hors zone navigateur) avant de le détecter.
- Fait (0.1.567) : page d'erreur réseau Edge (codes DNS/TCP/timeout/DHCP,
  bouton Réessayer réel).  Non exercés en QEMU : ERR_TIMED_OUT (attente longue)
  et ERR_INTERNET_DISCONNECTED (pas de scénario sans réseau).
- CSS : `grid-template-rows` (la hauteur des rangées de grille reste
  automatique), `background-image: url(...)` n'est pas peint (seule la couleur
  de repli l'est), `@font-face` est reconnu mais la police web n'est pas
  utilisée (police bitmap interne).  `flex-wrap`, `position: sticky/fixed`,
  `@media`, `gap`/`row-gap`, ombres et arrondis sont déjà en place depuis
  0.1.528, à couvrir par un test dédié.
- Ctrl+clic / Maj+clic toujours à faire (exposer Ctrl/Maj dans
  `struct wc_pointer_info.reserved`, petite retouche de `src/kernel/desktop.c`).

## Reste à faire (jeux / .exe)

- Aucun fichier `wincraft*` touché par le lot jeux/.exe.
- Livrés : DLL dynamique PE (0.1.553), threads Win32 et section critique (0.1.560).
- Prochaines pistes du lot jeux/.exe : SEH basique (`__try`/`__except`, division
  par zéro et accès invalide capturés proprement), entrées jeux (souris
  relative/absolue, boutons, molette, manette USB, Doom jouable clavier +
  souris), nouvelles cartes WAD et Tetris/Solitaire avec scores persistants.
- Limite actuelle des threads : 8 par programme, pas de mutex/événements, pas
  de `GetExitCodeThread`.

## Reste à faire (WinCraft)

- Étape 15 : variantes de bois (chêne, bouleau, sapin) et arbres par biome, HUD avec le biome courant.
- Étape 16 : sauvegarde/chargement complets (monde infini par régions), fabrication complète (établi 3×3, recettes, four, coffre), puis mobs (passif + hostile, IA, dégâts, apparition selon la lumière et la difficulté).
- Rendu : torches en volume (petite croix/billboard au lieu du cube texturé), eau et lave transparentes, textures et sons fidèles (ressources libres créditées dans `docs/CREDITS.md`).
