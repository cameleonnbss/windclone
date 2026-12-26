# Crédits et licences / Credits and licences

WindClone est publié sous licence MIT (voir `LICENSE`). Ce fichier liste les
œuvres tierces et les créations maison qui composent les jeux.

## WinCraft

WinCraft est un jeu original de WindClone. Il s'inspire des mécaniques de jeu
de survie voxel (blocs, fabrication, mobs, jour/nuit) mais **aucun fichier de
Mojang ou de Microsoft n'est utilisé** : ni texture, ni son, ni code, ni nom de
fichier d'asset. Tous les contenus sont générés par notre propre code.

| Contenu | Origine | Licence |
| --- | --- | --- |
| Code du moteur (`src/kernel/wincraft.c`), du monde, du rendu, des mobs, du son et de la sauvegarde | Équipe WindClone, écrit pour ce dépôt | MIT |
| Interface et écrans (`src/kernel/wincraft_ui.cpp`), règles (`src/kernel/wincraft_logic.hpp`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Textures 16×16 (45 tuiles, lave comprise : herbe, terre, pierre, sable, bois, feuilles, minerais, table, four, coffre, torche, verre, brique, neige, glace, cactus, laine, livres, TNT, citrouille…) | Générées par programme au démarrage (`build_textures` dans `wincraft.c`) | MIT |
| Sprites des mobs (creeper, zombie, squelette, araignée, vache, cochon, poule, mouton, villageois) | Générés par programme (`build_mob_sprites` dans `wincraft.c`) | MIT |
| Icônes d'objets et de blocs, panorama défilant du menu titre (512×256), carte des nuages | Générées par programme dans `wincraft.c` | MIT |
| Bruitages (casser, poser, dégât, explosion, fabrication, clic, mob, manger, flèche) | Synthèse carrée/bruit par programme (`sfx` dans `wincraft.c`) | MIT |
| Police pixel de l'interface (`src/kernel/wcfont.c`), texte des menus, du HUD et de l'inventaire | Glyphes 8 px de `tools/fonts/Minecraft.otf`, rendition libre de la police pixel de Minecraft par Idrees Hassan (https://github.com/IdreesInc/Minecraft-Font), rastérisés sans anticrénelage par `tools/mkwcfont.py` | SIL OFL 1.1 (`tools/fonts/MINECRAFT-FONT-OFL.txt`) |
| Musique douce (boucle pentatonique de 12 s, triangle, PCM 8 bits) | Composée et générée par programme (`build_music` dans `wincraft.c`) | MIT |
| Icône d'application dans le menu Démarrer (`WC_ICON_WINCRAFT_APP`) | Glyphe Segoe Fluent 0xE7FC (manette) rastérisé par `tools/mkicons.py` | MIT (police : glyphes Segoe Fluent, Microsoft, utilisés comme dans le reste du bureau) |

« Minecraft » est une marque de Mojang Synergies AB. WindClone n'est ni affilié
ni approuvé par Mojang ou Microsoft.

## DOOM

Le jeu DOOM de WindClone est le moteur **doomgeneric** (portage libre de
Chocolate Doom / id Software) avec les données de jeu **Freedoom, phase 1**
(contenu libre, aucun fichier d'id Software). Les sources du moteur sont
versionnées dans `vendor/doom/` ; le WAD est dans `rootfs/games/freedoom1.wad`.
Voir `docs/DOOM.md`.

| Contenu | Origine | Licence |
| --- | --- | --- |
| Moteur du jeu (`vendor/doom/*.c`, `*.h` — 79 fichiers source) | doomgeneric (portage de Chocolate Doom, © id Software et contributeurs), sources : https://github.com/ozkl/doomgeneric | GPL-2.0 (`vendor/doom/LICENSE`) |
| Données de jeu (`rootfs/games/freedoom1.wad`, 28 Mo, phases 1) | Projet Freedoom 0.13.0, https://freedoom.github.io | BSD modifiée (licence du projet Freedoom ; voir https://github.com/freedoom/freedoom/blob/master/COPYING.adoc) |
| Portage WindClone (`src/kernel/doom_wc.c` : clavier, trame, temps ; `src/kernel/doom_libc.c` : stdio sur l'initrd, malloc sur le tas noyau, printf série) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Intégration au bureau (`src/kernel/desktop.c`, `src/kernel/startmenu.c`, `src/kernel/shell.c` : fenêtre, icône, menu Démarrer, commande `doom`) | Équipe WindClone | MIT |
| Icône d'application (`WC_ICON_DOOM_APP`) | Glyphe Segoe Fluent 0xE99A rastérisé par `tools/mkicons.py` | MIT (police : glyphes Segoe Fluent, Microsoft, utilisés comme dans le reste du bureau) |
| Test de bout en bout (`tools/doom-test.py`) | Équipe WindClone | MIT |

Obligation GPL-2.0 : le binaire WindClone qui contient le moteur DOOM est
distribué sous GPL-2.0 en ce qui concerne ce moteur (le reste du système reste
sous MIT) ; les sources complètes correspondantes sont ce dépôt, y compris
`vendor/doom/` et les modifications listées dans `docs/DOOM.md`.

« DOOM » est une marque de id Software. WindClone n'est ni affilié ni approuvé
par id Software ; le jeu utilise uniquement le contenu libre Freedoom.

## Tetris et Solitaire

Jeux originaux de WindClone, écrits pour ce dépôt (MIT) : `src/kernel/tetris.c`
et `src/kernel/solitaire.c` — règles, dessin, clavier et clics maison, aucune
ressource externe. Icônes : glyphes Segoe Fluent 0xEA86 (pièce de puzzle) et
0xEB51 (cœur) rastérisés par `tools/mkicons.py`, utilisés comme le reste du
bureau. Voir `docs/TETRIS.md` et `docs/SOLITAIRE.md`.

## Polices et icônes du bureau

Voir les crédits généraux du bureau dans `ICONS.md` et `docs/`.

## Outils Unix ajoutés (noyau / base Unix)

| Contenu | Origine | Licence |
| --- | --- | --- |
| `src/user/gzip_core.h`, `src/user/gzip.c` (`/bin/gzip`, `/bin/gunzip`) | Équipe WindClone, écrit pour ce dépôt (DEFLATE LZ77/Huffman, CRC32, en-tête gzip) | MIT |
| `src/user/make_core.h`, `src/user/make.c` (`/bin/make`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/cron_core.h`, `src/user/crond.c`, `src/user/crontab.c` (`crond`, `/bin/crontab`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/locale_core.h`, `src/user/locale_user.h`, `src/user/locale.c`, `src/user/localedef.c` et catalogues `rootfs/usr/share/locale/**` | Équipe WindClone, écrit pour ce dépôt (tables de jours/mois et messages en français et en anglais, rédigées pour ce projet) | MIT |
| `src/user/dfdu_core.h`, `src/user/df.c`, `src/user/du.c` (`/bin/df`, `/bin/du`) ; appel noyau `statfs` (`src/kernel/vfs.c`, `src/kernel/tmpfs.c`, `src/kernel/procfs.c`, `src/user/dfdu_test` hôte) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/cu_core.h`, `src/user/cu.c` (`/bin/true`, `false`, `yes`, `basename`, `dirname`, `realpath`, `mktemp`, `seq`, `printf`, `test`, `uniq`, `cut`, `tr`, `paste`, `comm`, `join`, `split`, `dd`, `od`, `diff`, `timeout`, `file`, `xargs`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/kernel/perm.h`, `src/user/passwd_core.h`, `src/user/account.h`, `src/user/id.c`, `src/user/su.c`, `src/user/login.c`, `src/user/whoami.c` (`/bin/id`, `/bin/su`, `/bin/login`, `/bin/whoami`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/awk_core.h`, `src/user/awk.c` ; `src/user/tar_core.h`, `src/user/tar.c` | Équipe WindClone, écrit pour ce dépôt | MIT |
