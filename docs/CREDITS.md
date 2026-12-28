# Crédits et licences / Credits and licences

WindClone est publié sous licence MIT (voir `LICENSE`). Ce fichier liste les
œuvres tierces et les créations maison qui composent les jeux.

## WinCraft

WinCraft est un jeu original de WindClone. Il s'inspire des mécaniques de jeu
de survie voxel (blocs, fabrication, mobs, jour/nuit) mais **aucun fichier de
Mojang ou de Microsoft n'est utilisé** : ni texture, ni son, ni code, ni nom de
fichier d'asset. Le code du jeu est le nôtre ; les images viennent du pack libre Rosources (CC0 1.0), du dégradé de ciel Sky de chasersgaming (CC0 1.0) et les sons de banques CC0 d'OpenGameArt (voir ci-dessous).

| Contenu | Origine | Licence |
| --- | --- | --- |
| Code du moteur (`src/kernel/ui/games/wincraft.c`), du monde, du rendu, des mobs, du son et de la sauvegarde | Équipe WindClone, écrit pour ce dépôt | MIT |
| Interface et écrans (`src/kernel/ui/games/wincraft_ui.cpp`), règles (`src/kernel/include/wincraft_logic.hpp`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Textures 16×16 des blocs, eau et lave animées (8 images chacune), torche et icônes d'objets (16×16) | Pack **Rosources** de Richie Bendall (bshuler), https://github.com/bshuler/Rosources, commit `34750d94` ; fichiers PNG 16×16 d'origine dans `resources/games/wincraft/textures/` (le coffre est recomposé depuis `entity/chest/normal.png` du pack), copiés dans les tableaux du noyau par `tools/assets/mkwctex.py` ; licence CC0 1.0 (`resources/games/wincraft/LICENCE-Rosources.txt`, `resources/games/wincraft/NOTICE.md`) | CC0 1.0 |
| Mobs en modèles 3D (creeper, zombie, squelette, araignée, vache, cochon, poule, mouton, villageois) : 4 tuiles de face 16×16 par mob (tête, corps, jambe, bras) | Peaux du pack **Rosources** de Richie Bendall (bshuler), https://github.com/bshuler/Rosources, commit `34750d94` : fichiers `entity/*.png` d'origine dans `resources/games/wincraft/mobs/` ; depuis 0.1.640 chaque tuile 16×16 est la face réelle de la peau (tête, corps, jambe, bras) copiée texel pour texel au plus proche voisin par `tools/assets/mkwcmobs.py` (`wcmob_tex[9][4][256]` dans `wcmob_data.h`), rien n'est redessiné ; `draw_mob_model()` (`wincraft_draw.inc`) en habille des boîtes 3D ; licence CC0 1.0 (`resources/games/wincraft/LICENCE-Rosources.txt`, `resources/games/wincraft/NOTICE.md`) | CC0 1.0 |
| Main du joueur en vue subjective (manche de chemise et peau, 4×12 texels dans une tuile 16×16) | Face avant du bras droit de la peau `entity/steve.png` du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`), copiée dans `resources/games/wincraft/mobs/steve.png` et dans `wchand_arm` (`wcmob_data.h`) par `tools/assets/mkwcmobs.py` ; dessinée en deux quads 3D en espace caméra par `draw_arm_view()` (`wincraft_draw.inc`) depuis 0.1.640 | CC0 1.0 |
| Ciel et nuages : carte des nuages 64×64, soleil 32×32, halo du soleil 32×32, lune 32×32, étoiles 64×64, dégradé du ciel 16 couleurs | Nuages, soleil, lune et étoiles : fichiers `environment/clouds.png`, `sun.png`, `moon_phases.png`, `end_sky.png` du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`) copiés dans `resources/games/wincraft/environment/` ; dégradé : **Sky** de chasersgaming (OpenGameArt, https://opengameart.org/content/sky-1, CC0 1.0), `resources/games/wincraft/sky/sky_gradient.png`. `tools/assets/mkwcenv.py` écrit `wcenv_data.h` (densité des nuages, cœur lumineux du soleil et de la pleine lune mis à 32×32 au plus proche voisin, halo = image `sun.png` complète 32×32 `wcenv_sun_glow` ajoutée en additif au ciel, carte d'étoiles, 16 couleurs du dégradé), utilisé par `compute_sky()` et `sky_pixel_color()` | CC0 1.0 |
| Contour de sélection du bloc ciblé | Image libre `resources/games/wincraft/selection/panel-border-015.png` (cadre carré blanc 2 px, 48×48) de **Kenney**, pack « Fantasy UI Borders » 1.0 (https://kenney.nl, CC0 1.0, `selection/License.txt`), recomposée en tuile 16×16 par `tools/assets/mkwchud.py` (`wcsel_frame` dans `src/kernel/ui/games/wcsel_data.h`) ; `draw_selection_box()` dans `wincraft_draw.inc` texture les 6 faces du cube ciblé avec ce cadre (l'ancien tracé d'arêtes `outline_seg()` est supprimé) | CC0 1.0 |
| Panorama défilant du menu titre (1024×256, un tour complet, répété horizontalement) | Quatre faces latérales `gui/title/background/panorama_0.png` à `panorama_3.png` (256×256 chacune) du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`), copiées dans `resources/games/wincraft/title/` ; `tools/assets/mkwcpano.py` les joint en une bande 1024×256 RVB565 (`wcpano_data.h`), dessinée et mise en défilement par `wincraft_draw_title_bg()` dans `wincraft.c` | CC0 1.0 |
| Logo « WINCRAFT » du menu titre | Image `resources/games/wincraft/logo/wincraft_logo.png` (362×68) : texte « WINCRAFT » rastérisé sans anticrénelage avec `resources/fonts/Minecraft.otf` (Minecraft-Font, Idrees Hassan, SIL OFL 1.1), remplissage avec la tuile pierre `stone.png` du pack Rosources (CC0 1.0), contour et extrusion cuits dans l'image par `tools/assets/mkwclogo.py` ; table RGB565 `src/kernel/ui/games/wclogo_data.h`, dessinée à l'échelle entière par `wincraft_draw_logo()` (l'ancien logo en glyphes dessinés par programme est supprimé) | SIL OFL 1.1 + CC0 1.0 |
| Icônes du HUD : cœurs et faim (vide, demi, plein, 9×9), bulle d'air (9×9), barre d'expérience (fond et remplissage vert, 182×5) | Fichiers `gui/icons.png` et `gui/bars.png` du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`), copiés dans `resources/games/wincraft/gui/` ; `tools/assets/mkwchud.py` en extrait les cellules 9×9 et les deux barres 182×5 dans `src/kernel/ui/games/wchud_data.h`, dessinées à l'échelle 2 par `draw_hud()` dans `wincraft_ui.cpp` | CC0 1.0 |
| Interface en vraies images : panneaux inventaire, établi, coffre, four (176×166), barre rapide 182×22, cadre de case sélectionnée 24×24, boutons 200×20 (normal et survol), réticule 9×9, flamme et flèche du four, tuile rouge du flash de dégât | Fichiers `gui/container/inventory.png`, `crafting_table.png`, `furnace.png`, `generic_54.png`, `gui/widgets.png` et `textures/blocks/redstone_block.png` du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`), copiés dans `resources/games/wincraft/gui/` ; `tools/assets/mkwcgui.py` écrit `src/kernel/ui/games/wcgui_data.h`, dessiné à l'échelle 2 par `wincraft_ui.cpp` et `wcui_damage_flash()` | CC0 1.0 |
| Voiles de dégradé des écrans (conteneurs, pause, mort, options) et fond en terre des options | Dégradé vertical calculé par `veil_v()` (`wincraft_ui.cpp`) : 0x101010, alpha 0xC0 en haut à 0xD0 en bas (rouge pour la mort) ; fond en terre : tuile `textures/blocks/dirt.png` du pack **Rosources** (CC0 1.0), déjà copiée dans `wctex_data.h`, carrelée par `wincraft_draw_gui_bg()` (`wincraft.c`) | MIT + CC0 1.0 |
| Icônes d'objets et de blocs (inventaire, barre rapide, HUD) | Icônes d'objets : textures 16×16 du pack **Rosources** (CC0 1.0, https://github.com/bshuler/Rosources, commit `34750d94`) copiées dans `resources/games/wincraft/textures/` et cuites par `tools/assets/mkwctex.py` (`wctex_items` dans `wctex_data.h`). Icônes de blocs : cube isométrique 32×32 composé des vraies tuiles 16×16 du même pack (haut = `bdef.top`, côtés = `bdef.side`) au plus proche voisin avec l'ombrage des faces (dessus 255, gauche 220, droite 158) par `build_block_cube_icon()` dans `wincraft.c` ; aucun pixel n'est inventé. Torche, portes, plantes et fluides gardent leur sprite plat | CC0 1.0 |
| Bruitages : casser, poser, dégât, explosion, fabrication, clic, mobs (9 types), manger, flèche, ouverture et fermeture de porte et de coffre, pas par matière (herbe, pierre, sable, gravier, bois, neige, laine, planches, briques, verre, terre) | Banques libres **OpenGameArt CC0 1.0** de rubberduck (« 100 CC0 SFX », « 100 CC0 SFX #2 », « 75 CC0 breaking / falling / hit sfx », « 100 CC0 metal and wood SFX », « 80 CC0 RPG SFX ») ; fichiers `.ogg` d'origine dans `resources/games/wincraft/sounds/`, convertis en PCM 8 bits 8 000 Hz par `tools/assets/mkwcsfx.py` (`wcsfx_data.h`) ; correspondance fichier par fichier dans `resources/games/wincraft/NOTICE.md` | CC0 1.0 |
| Police pixel de l'interface (`src/kernel/ui/games/wcfont.c`), texte des menus, du HUD et de l'inventaire | Glyphes 16 px (grille native de la police, 1 bit par pixel, 19 lignes de cellule) de `resources/fonts/Minecraft.otf`, rendition libre de la police pixel de Minecraft par Idrees Hassan (https://github.com/IdreesInc/Minecraft-Font), rastérisés sans anticrénelage par `tools/assets/mkwcfont.py` ; glyphes absents du fichier (Œ, œ, þ, ÿ) dessinés sur la même grille | SIL OFL 1.1 (`resources/fonts/MINECRAFT-FONT-OFL.txt`) |
| Son d'éclaboussure `splash` (entrée dans l'eau, 0.1.640) | Réutilise `sfx100v2_footstep_wet_03.ogg` de la banque **100 CC0 SFX #2** de rubberduck (OpenGameArt, CC0 1.0, https://opengameart.org/content/100-cc0-sfx-2), déjà présente dans `resources/games/wincraft/sounds/` ; converti par `tools/assets/mkwcsfx.py` (`wcsfx_splash` dans `wcsfx_data.h`) | CC0 1.0 |
| Ambiance de fond (grillons, boucle de 8 s, PCM 8 bits 8 000 Hz) | Enregistrement libre **Crickets Ambient Noise - loopable** de wolfgang (OpenGameArt, https://opengameart.org/content/crickets-ambient-noise-loopable), `resources/games/wincraft/sounds/crickets_1.mp3`, bouclé par `tools/assets/mkwcsfx.py` (`wcmusic_data` dans `wcsfx_data.h`) | CC0 1.0 |
| Icône d'application dans le menu Démarrer (`WC_ICON_WINCRAFT_APP`) | Icône libre Win11-icon-theme (manette, `input-gamepad.svg`), convertie en ICO par `tools/assets/mkfreeicons.py` puis en tableau noyau par `tools/assets/mkicons.py` | GPL-3.0 (Win11-icon-theme, yeyushengfan258 ; voir `resources/icons/NOTICE.md`) |

« Minecraft » est une marque de Mojang Synergies AB. WindClone n'est ni affilié
ni approuvé par Mojang ou Microsoft.

## DOOM

Le jeu DOOM de WindClone est le moteur **doomgeneric** (portage libre de
Chocolate Doom / id Software) avec les données de jeu **Freedoom, phase 1**
(contenu libre, aucun fichier d'id Software). Les sources du moteur sont
versionnées dans `vendor/doom/` ; le WAD est dans `resources/games/freedoom1.wad`.
Voir `docs/games/DOOM.md`.

| Contenu | Origine | Licence |
| --- | --- | --- |
| Moteur du jeu (`vendor/doom/*.c`, `*.h` — 79 fichiers source) | doomgeneric (portage de Chocolate Doom, © id Software et contributeurs), sources : https://github.com/ozkl/doomgeneric | GPL-2.0 (`vendor/doom/LICENSE`) |
| Données de jeu (`resources/games/freedoom1.wad`, 28 Mo, phases 1) | Projet Freedoom 0.13.0, https://freedoom.github.io | BSD modifiée (licence du projet Freedoom ; voir https://github.com/freedoom/freedoom/blob/master/COPYING.adoc) |
| Portage WindClone (`src/kernel/ui/games/doom_wc.c` : clavier, trame, temps ; `src/kernel/ui/games/doom_libc.c` : stdio sur l'initrd, malloc sur le tas noyau, printf série) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Intégration au bureau (`src/kernel/ui/desktop/desktop.c`, `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/shell.c` : fenêtre, icône, menu Démarrer, commande `doom`) | Équipe WindClone | MIT |
| Icône d'application (`WC_ICON_DOOM_APP`) | Tête du marine du favicon officiel du site Freedoom (`freedoom.github.io/favicon.png`, projet Freedoom), convertie en ICO multi-tailles par `tools/assets/mkfreeicons.py` puis en tableau noyau par `tools/assets/mkicons.py` ; aucune ressource ni artwork de id Software | BSD-3-Clause (`resources/icons/free/freedoom/COPYING.md`) |
| Test de bout en bout (`tools/tests/doom-test.py`) | Équipe WindClone | MIT |

Obligation GPL-2.0 : le binaire WindClone qui contient le moteur DOOM est
distribué sous GPL-2.0 en ce qui concerne ce moteur (le reste du système reste
sous MIT) ; les sources complètes correspondantes sont ce dépôt, y compris
`vendor/doom/` et les modifications listées dans `docs/games/DOOM.md`.

« DOOM » est une marque de id Software. WindClone n'est ni affilié ni approuvé
par id Software ; le jeu utilise uniquement le contenu libre Freedoom.

## Tetris et Solitaire

Jeux originaux de WindClone, écrits pour ce dépôt (MIT) : `src/kernel/ui/games/tetris.c`
et `src/kernel/ui/games/solitaire.c` — règles, dessin, clavier et clics maison, aucune
ressource externe. Icônes libres : `WC_ICON_TETRIS_APP` = pièce de puzzle couleur
Fluent UI System Icons (MIT, Microsoft), `WC_ICON_SOLITAIRE_APP` = cartes de
Win11-icon-theme (GPL-3.0, yeyushengfan258), converties en ICO par
`tools/assets/mkfreeicons.py`. Voir `docs/games/TETRIS.md` et
`docs/games/SOLITAIRE.md`.

## Icônes d'applications et de jeux

Toutes les icônes d'applications et de jeux de WindClone sont désormais des
fichiers d'icônes réels, crédités ci-dessous ; aucune n'est laissée en glyphe
Segoe Fluent de remplacement. Le détail avant/après est dans `docs/ICONES.md` et
`ICONS.md`.

| Icône | Source | Licence |
| --- | --- | --- |
| Applications du pack Windows (`WC_ICON_CALC_APP`, `WC_ICON_NOTEPAD`, `WC_ICON_BROWSER`, `WC_ICON_PHOTOS`, `WC_ICON_STORE`, `WC_ICON_CALENDAR`, `WC_ICON_TERMINAL`, `WC_ICON_SETTINGS`, `WC_ICON_EXPLORER`) | ICO du pack HaydenReeve/WindowsIcons, `resources/icons/windows/` | Artwork Microsoft, voir `resources/icons/NOTICE.md` |
| Paint, Outil Capture, Caméra, Solitaire, WinCraft (`WC_ICON_PAINT_APP`, `WC_ICON_SNIP_APP`, `WC_ICON_CAMERA`, `WC_ICON_SOLITAIRE_APP`, `WC_ICON_WINCRAFT_APP`) | Recréations libres Win11-icon-theme (yeyushengfan258), `resources/icons/free/win11-theme/` | GPL-3.0 ; sources SVG et `COPYING` dans le dossier |
| Contacts, Téléphone, To Do, Tetris (`WC_ICON_CONTACTS`, `WC_ICON_PHONE`, `WC_ICON_TODO`, `WC_ICON_TETRIS_APP`) | Fluent UI System Icons couleur (Microsoft), `resources/icons/free/fluentui/` | MIT (copyright 2020 Microsoft Corporation) |
| DOOM (`WC_ICON_DOOM_APP`) | Tête du marine du favicon officiel de Freedoom (`freedoom.github.io`), `resources/icons/free/freedoom/` | BSD-3-Clause (projet Freedoom) |

Les glyphes Segoe Fluent restants dans `ICONS.md` sont des symboles de coque
(zone de notification, boutons de fenêtre, chevrons, flèches, menu Démarrer),
pas des icônes d'application ou de jeu.

## Ressources libres du bureau

Les polices, icônes et contenus de jeu tiers sont regroupés dans `resources/` :

| Dossier | Contenu | Origine | Licence |
| --- | --- | --- | --- |
| `resources/fonts/` | `selawk.ttf` (police d'interface), `DejaVuSansMono.ttf`, `JetBrainsMono-Regular.ttf`, `Minecraft.otf`, `Segoe Fluent Icons.ttf` | Selawik (Microsoft), DejaVu (Bitstream/Vera), JetBrains Mono, Minecraft-Font (Idrees Hassan), Segoe Fluent Icons (Microsoft) | SIL OFL 1.1, licence DejaVu, EULA Microsoft — fichiers de licence à côté des polices |
| `resources/icons/` | `windows/` (42 ICO du pack Windows), `free/` (10 icônes libres : Win11-icon-theme, Fluent UI System Icons, Freedoom) et `NOTICE.md` | Pack HaydenReeve/WindowsIcons, yeyushengfan258/Win11-icon-theme, Microsoft Fluent UI System Icons, projet Freedoom | Voir `resources/icons/NOTICE.md` (artwork Microsoft ; GPL-3.0 ; MIT ; BSD-3-Clause) |
| `resources/games/` | `freedoom1.wad` (Freedoom phase 1, 28 Mo) | Projet Freedoom 0.13.0 | BSD modifiée (voir section DOOM) |

Les atlas de glyphes et les tableaux d'icônes du noyau sont générés depuis ces
fichiers par `tools/assets/mkfont.py`, `mkmonofont.py`, `mkgfxfont.py`,
`mkwcfont.py`, `mkfreeicons.py` (ICO libres depuis leurs SVG/PNG sources),
`mkicons.py` et `mkwallpaper.py`. Voir aussi `ICONS.md` et `docs/ICONES.md`
pour le détail des icônes et de leurs licences.

## Outils Unix ajoutés (noyau / base Unix)

| Contenu | Origine | Licence |
| --- | --- | --- |
| `src/user/gzip_core.h`, `src/user/gzip.c` (`/bin/gzip`, `/bin/gunzip`) | Équipe WindClone, écrit pour ce dépôt (DEFLATE LZ77/Huffman, CRC32, en-tête gzip) | MIT |
| `src/user/make_core.h`, `src/user/make.c` (`/bin/make`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/cron_core.h`, `src/user/crond.c`, `src/user/crontab.c` (`crond`, `/bin/crontab`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/locale_core.h`, `src/user/locale_user.h`, `src/user/locale.c`, `src/user/localedef.c` et catalogues `rootfs/usr/share/locale/**` | Équipe WindClone, écrit pour ce dépôt (tables de jours/mois et messages en français et en anglais, rédigées pour ce projet) | MIT |
| `src/user/dfdu_core.h`, `src/user/df.c`, `src/user/du.c` (`/bin/df`, `/bin/du`) ; appel noyau `statfs` (`src/kernel/fs/vfs.c`, `src/kernel/fs/tmpfs.c`, `src/kernel/fs/procfs.c`, `src/user/dfdu_test` hôte) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/cu_core.h`, `src/user/cu.c` (`/bin/true`, `false`, `yes`, `basename`, `dirname`, `realpath`, `mktemp`, `seq`, `printf`, `test`, `uniq`, `cut`, `tr`, `paste`, `comm`, `join`, `split`, `dd`, `od`, `diff`, `timeout`, `file`, `xargs`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/kernel/include/perm.h`, `src/user/passwd_core.h`, `src/user/account.h`, `src/user/id.c`, `src/user/su.c`, `src/user/login.c`, `src/user/whoami.c` (`/bin/id`, `/bin/su`, `/bin/login`, `/bin/whoami`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/awk_core.h`, `src/user/awk.c` ; `src/user/tar_core.h`, `src/user/tar.c` | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/toy/` : applets `/bin/tb` (`xxd`, `readelf`, `patch`, `base64`, `base32`, `rev`, `tac`, `nl`, `fold`, `fmt`, `strings`, `cmp`, `expand`, `factor`, `shuf`, `free`, `uptime`, `printenv`, `unlink`, `clear`, `usleep`, `hexdump`, `hd`, `uuencode`, `uudecode`, `dos2unix`, `unix2dos`, `cksum`, `crc32`, plus les applets ajoutés depuis 0.1.617) dans le binaire multi-appels `/bin/tb` | **toybox 0.8.12** (https://landley.net/toybox), Copyright (C) 2006-2023 Rob Landley et contributeurs : `toys/other/xxd.c` et `toys/other/readelf.c` (The Android Open Source Project, 2015/2019), `lib/elf.c`, `toys/posix/patch.c`, `factor.c`, `shuf.c`, `free.c`, `uptime.c`, `printenv.c`, `unlink.c`, `clear.c`, `usleep.c`, `rev.c`, `tac.c`, `nl.c`, `fold.c`, `fmt.c`, `strings.c`, `cmp.c`, `expand.c`, `base64.c`, `base32.c`, `toys/pending/hexdump.c` (Copyright 2021 Moritz Röhrich), `toys/posix/uuencode.c` et `uudecode.c` (Copyright 2013 Erich Plondke), `toys/other/dos2unix.c`, `toys/posix/cksum.c` (Rob Landley ; table CRC de `lib/lib.c`) (Rob Landley et contributeurs). Adaptés pour WindClone par l'équipe WindClone (glue `toy_compat.h` et `tb_main.c` original, appels wcabi sans libc, tampons statiques, options réduites comme documenté dans `docs/system/UNIX.md`). | **0BSD** (texte exact dans `vendor/toybox/LICENSE.txt`) |
| `src/user/toy/` : applets `/bin/tb` (`xxd`, `readelf`, `patch`, `base64`, `base32`, `rev`, `tac`, `nl`, `fold`, `fmt`, `strings`, `cmp`, `expand`, `factor`, `shuf`, `free`, `uptime`, `printenv`, `unlink`, `clear`, `usleep`, `hexdump`, `hd`, `uuencode`, `uudecode`, `dos2unix`, `unix2dos`, `cksum`, `crc32`, `truncate`, `tsort`, `pidof`) dans le binaire multi-appels `/bin/tb` | **toybox 0.8.12** (https://landley.net/toybox), Copyright (C) 2006-2023 Rob Landley et contributeurs : `toys/other/xxd.c` et `toys/other/readelf.c` (The Android Open Source Project, 2015/2019), `lib/elf.c`, `toys/posix/patch.c`, `factor.c`, `shuf.c`, `free.c`, `uptime.c`, `printenv.c`, `unlink.c`, `clear.c`, `usleep.c`, `rev.c`, `tac.c`, `nl.c`, `fold.c`, `fmt.c`, `strings.c`, `cmp.c`, `expand.c`, `base64.c`, `base32.c`, `toys/pending/hexdump.c` (Copyright 2021 Moritz Röhrich), `toys/posix/uuencode.c` et `uudecode.c` (Copyright 2013 Erich Plondke), `toys/other/dos2unix.c`, `toys/posix/cksum.c` (Rob Landley ; table CRC de `lib/lib.c`), `toys/other/truncate.c`, `toys/posix/tsort.c` (Rob Landley), `toys/lsb/pidof.c` (Andreas Heck, Elie De Brauwer). Adaptés pour WindClone par l'équipe WindClone (glue `toy_compat.h` et `tb_main.c` original, appels wcabi sans libc, tampons statiques, options réduites comme documenté dans `docs/system/UNIX.md`). | **0BSD** (texte exact dans `vendor/toybox/LICENSE.txt`) |

## Idées reprises de Linux et BSD

Trois mécanismes du noyau sont des idées connues de Linux et BSD. Le code
WindClone correspondant a été réécrit pour ce dépôt (licence MIT) ; aucune
ligne n'est copiée des projets d'origine. Les idées et les interfaces
générales sont créditées ici, comme demandé.

| Idée | Origine et licence | Fichiers WindClone |
| --- | --- | --- |
| Arbre rouge-noir pour l'ordonnanceur : taches PRETES rangées par (vruntime, ordre de scan), élection du minimum en O(log n) | Linux, `lib/rbtree.c` et `include/linux/rbtree.h` (GPL-2.0) ; algorithme CLRS, largement repris aussi par BSD | `src/kernel/include/rbtree.h`, `src/kernel/lib/rbtree.c`, `src/kernel/include/runqueue.h`, `src/kernel/sched/runqueue.c` (utilisé par `src/kernel/sched/proc.c`) |
| Listes circulaires intrusives : le maillon est dans la structure, la tête est un anneau à deux maillons, zéro allocation | Linux, `include/linux/list.h` (GPL-2.0) | `src/kernel/include/list.h` (threads et wait queues) |
| Allocateur buddy : pages libres par ordre 0..10, blocs alignés, fusion avec le jumeau | Linux, `mm/page_alloc.c` (GPL-2.0) ; idée d'origine BSD (allocateur de McNutt) | `src/kernel/include/buddy.h`, `src/kernel/mm/buddy.c`, branché dans `src/kernel/mm/pmm.c` |

## Modules `.wcm`

Le chargeur de modules (`src/kernel/kernel/module.c`) est un code maison MIT.
Le format ELF64 relogeable et les types de relocations x86_64 viennent de la
spécification publique ELF/System V ABI (aucune licence de code requise). Le
pilote souris PS/2 est le pilote transformé en module : `src/modules/mouse.c`,
compilé en `build/mouse.wcm`, avec la façade `src/kernel/drivers/mouse_stub.c`.

## Navigateur — provenance du lot Edge UI (0.1.586)
This file lists the provenance of code and resources used by the browser and
its Edge-style UI. No third-party source code, font, bitmap or icon file was
vendored in this lot: the chrome icons are hand-drawn masks in
`src/browser/browser_gfx_ui.c` (original WindClone work, MIT like the project).

### HTML/CSS engine evaluation (not vendored yet)

The in-house HTML/CSS engine is kept for 0.1.586. Two free portable engines
were evaluated for a later lot; their licences are compatible with the
project (MIT):

| Project | Role | Licence | Notes |
| --- | --- | --- | --- |
| litehtml (https://github.com/litehtml/litehtml) | HTML/CSS layout and rendering, C++17 | BSD-3-Clause, Copyright (c) 2013 Yuri Kobets | Needs gumbo-parser (Apache-2.0) for HTML5 parsing, a container implementation for fonts/images/drawing, and the C++ standard library subset (std::string/vector/map) that WindClone's freestanding libsupc++ build can provide; exceptions/RTTI must be disabled or shimmed. |
| NetSurf libcss (https://github.com/netsurf-browser/libcss) | CSS parser and selection, C | MIT | Depends on libparserutils and libwapcaplet. Designed for small embedded systems. |
| NetSurf libdom (https://github.com/netsurf-browser/libdom) | W3C DOM, C | MIT | Depends on libwapcaplet, libparserutils and an HTML parser (hubbub, MIT). |
| NetSurf libwapcaplet / libparserutils / hubbub | String interning, parser utilities, HTML5 parser, C | MIT | Small C libraries with no mandatory OS dependency. |

Port considerations recorded for the next lot: the browser ELF is close to
the kernel ELF memory cap (about 430 KiB of BSS headroom), so any port must
either trim the existing browser buffers or raise the documented ELF limit;
the kernel exposes no libc/POSIX `malloc`/`stdio` to userland, so allocation
and parser I/O hooks must be adapted to WindClone's userland. No port was
started in 0.1.586.

### Existing project credits

The repository root `CREDITS.md` keeps the general WindClone credits
(Linux/BSD data structures, third-party libraries already in the tree).

## Lot 0.1.587 (Terminal Windows)

- Aucune ressource tierce, police ou icone ajoutee : la selection du texte du terminal, le surlignage et le copier-coller sont du code original du projet (MIT).

## Lot 0.1.588 (chargeur PE : erreurs et DLL systeme)

- Aucune ressource tierce ajoutee : GetLastError/SetLastError, handle de DLL systeme et resolution par ordinal sont du code original du projet (MIT).

## Lot 0.1.589 (outils systeme reels)

- Aucune ressource tierce ajoutee : tasklist, taskkill, reg, sc et schtasks sont du code original WindClone (MIT).

## Lot 0.1.590 (entrees jeux : souris relative, plein ecran, focus)

- Aucune ressource tierce ajoutee : capture souris relative PS/2, recentrage, plein ecran simule des fenetres de jeu et gestion de la perte de focus sont du code original WindClone (MIT). Le moteur DOOM (`vendor/doom`, GPL-2.0) et le WAD Freedoom (BSD modifiee) restent ceux credites plus haut.

## Lot 0.1.591 (chargeur PE : delay-load, relocations, protections memoire)

- Aucune ressource tierce ajoutee : lecture du data directory 13, resolution des imports retardes par nom et par ordinal, protections RX/RW/NX des sections, exemples `HelloDelay.exe`, `HelloProtect.exe`, `HelloNX.exe` et script `make-pe-delay.py` sont du code original WindClone (MIT). Les exemples sont compiles avec mingw-w64 (GCC, GPL-3.0 avec exception de bibliotheque, outil de compilation uniquement, non distribue dans l'ISO) comme les autres exemples PE du depot.

## Lot 0.1.592 (jeux : scores et sauvegardes disque)

- Aucune ressource tierce ajoutee : sauvegarde `/tetris.save` et `/solitaire.save`, couche VFS d'ecriture/lecture des fichiers DOOM, test `games-save-test.py` et captures sont du code/produit WindClone (MIT). Le moteur DOOM (`vendor/doom`, GPL-2.0) et le WAD Freedoom (BSD modifiee) restent ceux credites plus haut ; `vendor/doom/m_config.c` (GPL-2.0) est modifie pour ecrire et relire le fichier de configuration sur le VFS persistant.

## Lot 0.1.594 (shell POSIX)

- Aucune ressource tierce ajoutee : le shell `/bin/sh` (analyseur AST, interpreteur, expansions, redirections, pipes, fonctions, trap, `read`), `src/user/sh_core.h`, le shim d'appels systeme hote `tests/host/wc_host.c`, les tests `tests/cxx/sh_core_test.c`, `tests/host/sh_tests.sh`, `rootfs/tmp/shelltest.sh` et le scenario QEMU `shelltest` sont du code original WindClone (MIT). Le comportement suit la specification POSIX (IEEE Std 1003.1) sans code copie ; l'applet `[` ajoutee a `src/user/cu.c` est egalement du code original (MIT).

## Lot 0.1.595 (sed, grep et awk utilisables)

- Aucune ressource tierce ajoutee : `grep -r/-R` (parcours recursif trie, `src/user/grep.c`), `sed -i` (remplacement en place par fichier temporaire, `src/user/sed.c`), les plages `pat1,pat2` d'`awk` (`src/user/awk_core.h`), la liberation des slots de pipe a la fermeture du dernier descripteur (`src/kernel/kernel/fds.c`), les tests `tests/host/text_tests.sh`, `rootfs/tmp/texttest.sh`, le scenario QEMU `texttools` et son wrapper sont du code original WindClone (MIT).

## Lot 0.1.596 (coreutils complets)

- Aucune ressource tierce ajoutee : `head -c`/`tail -c`, `ls` POSIX, `sort -n/-r/-u/-k`, `chmod` symbolique, `date +FORMAT`, `find` POSIX et les applets `md5sum`/`sha256sum` (MD5 et SHA-256 implementes en C original WindClone, constants conformes aux specifications RFC 1321 et FIPS 180-4, sans code copie), tests `tests/host/coreutils_tests.sh` et `rootfs/tmp/coreutilstest.sh`, sont du code original WindClone (MIT).

## Lot 0.1.597 (pkg et top)

- Aucune ressource tierce ajoutee : l'interface en ligne de commande de `pkg` sur le depot VFS local, les paquets d'exemple `hello`/`demo` de `rootfs/var/lib/pkg/repo`, `src/user/top.c`, le test `rootfs/tmp/pkgtop.sh` et le scenario QEMU `pkgtop` sont du code original WindClone (MIT).


## Lots 0.1.598 à 0.1.603 (cmd/batch, for/set/redirections/fichiers/registre/reseau)

- Aucune ressource tierce ajoutee : l'extension de `src/kernel/ui/desktop/shell.c`
  (interpréteur cmd/batch : `for /f`, expansion retardée, `set /a`, `goto`,
  `call`, `exit /b`, chaînes `&&`/`||`, `attrib +A`, `xcopy`/`robocopy`,
  `findstr /r`, `type` multi-fichiers, `reg` typé et ruche HKCU séparée,
  `setx /m`, `net user`/`net localgroup`, `schtasks /run`), les attributs
  archive de `tmpfs`/`vfs`/`disk`, les variables système de `settings.c`, les
  scripts `rootfs/tmp/lot7..12*.bat`, les scénarios QEMU `lot7` à `lot12` de
  `tools/tests/cmd-test.py` et la documentation `docs/system/CMD.md` sont du
  code original WindClone (MIT).


## Lots applis et fidélité Windows 11 (0.1.608 à 0.1.618)

- Aucune ressource propriétaire Microsoft ajoutée. Le code des onglets/profils du terminal, du flou Mica/Acrylique sur la bande de titre, du menu contextuel du bureau, du panneau Widgets et les scénarios QEMU `termwin`/`w11fid` sont des créations originales WindClone (MIT).
- Les captures `captures/w11-*.png` sont des captures d'écran réelles de QEMU sur l'ISO WindClone construite localement, converties du format PPM brut en PNG par un script original.
- Les icônes et polices d'interface utilisées sont celles déjà créditées ci-dessus ; aucune nouvelle police, image ou icône tierce n'a été importée pour ce lot.
- La version 0.1.618 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.
- La version 0.1.616 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.


## Lots applis et fidélité Windows 11 (0.1.608 à 0.1.615)

- Aucune ressource propriétaire Microsoft ajoutée. Le code des onglets/profils du terminal, du flou Mica/Acrylique sur la bande de titre, du menu contextuel du bureau, du panneau Widgets et les scénarios QEMU `termwin`/`w11fid` sont des créations originales WindClone (MIT).
- Les captures `captures/w11-*.png` sont des captures d'écran réelles de QEMU sur l'ISO WindClone construite localement, converties du format PPM brut en PNG par un script original.
- Les icônes et polices d'interface utilisées sont celles déjà créditées ci-dessus ; aucune nouvelle police, image ou icône tierce n'a été importée pour ce lot.
- La version 0.1.615 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.

## Monocypher (générateur aléatoire du noyau)

Le repli du générateur aléatoire du noyau (`src/kernel/crypto/rand.c`, utilisé
quand RDRAND n'est pas disponible : ClientHello TLS et clé éphémère ECDHE)
reprend le cœur **ChaCha20** de Monocypher 4.0.2 dans `src/kernel/crypto/rand.c`.
Les fonctions `crypto_chacha20_djb`, `chacha20_rounds` et leurs aides sont
copiées telles quelles depuis `src/monocypher.c` ; seuls les appels hors
ChaCha20 sont omis.

| Élément | Origine | Licence |
| --- | --- | --- |
| `src/kernel/crypto/rand.c` : cœur ChaCha20 (`chacha20_rounds`, `crypto_chacha20_djb`, `load32_le`, `store32_le`, `rotl32`, `QUARTERROUND`) | Monocypher 4.0.2, Loup Vaillant, https://github.com/LoupVaillant/Monocypher | BSD-2-Clause OR CC0-1.0 (`vendor/monocypher/LICENCE.md`) |
| Intégration DRBG, auto-test RFC 8439 (`rand_selftest`) | Équipe WindClone, écrite pour ce dépôt | MIT |

---

# Résumé détaillé des derniers lots

## WinCraft : contour de sélection de bloc depuis Kenney (CC0 1.0)

- Source : `PNG/Default/Border/panel-border-015.png` (48×48, cadre carré
  blanc de 2 px, intérieur transparent) du pack **Fantasy UI Borders (1.0)**
  de Kenney, https://kenney.nl, licence **CC0 1.0**
  (`resources/games/wincraft/selection/License.txt`).
- Fichiers WindClone : `resources/games/wincraft/selection/panel-border-015.png`
  et `License.txt` ; `tools/assets/mkwchud.py` en extrait la tuile 16×16
  `wcsel_frame` (`src/kernel/ui/games/wcsel_data.h`) : anneau extérieur d'un
  texel blanc, intérieur transparent. `draw_selection_box()`
  (`wincraft_draw.inc`) dessine les 6 faces du cube ciblé, dilaté de 1/128
  bloc, avec cette texture : l'anneau encadre chaque face visible, l'intérieur
  laisse voir le bloc. L'ancien contour dessiné par programme (`outline_seg()`
  et ses 12 arêtes projetées) est supprimé.
- Trailer de commit : `Co-authored-by: Kenney (kenney.nl) <kenney@kenney.nl>`.

## WinCraft : logo du menu titre (Minecraft-Font + Rosources)

- Police : `resources/fonts/Minecraft.otf` (Minecraft-Font par Idrees
  Hassan, https://github.com/IdreesInc/Minecraft-Font, **SIL OFL 1.1**,
  licence `resources/fonts/MINECRAFT-FONT-OFL.txt`), déjà créditée pour la
  police pixel de l'interface.
- Remplissage : tuile `stone.png` du pack **Rosources** de Richie Bendall
  (https://github.com/bshuler/Rosources, commit `34750d94`, **CC0 1.0**),
  déjà utilisée pour les blocs.
- Image : `resources/games/wincraft/logo/wincraft_logo.png` (362×68, RGBA,
  fond transparent), générée par `tools/assets/mkwclogo.py` : « WINCRAFT »
  rastérisé sans anticrénelage sur la grille 8 px de la police (taille 64,
  mode « 1 »), pierre à 2× avec arête claire/sombre, contour noir 4 px et
  extrusion grise 10 px cuits dans l'image. Table RGB565 `src/kernel/ui/games/wclogo_data.h`,
  dessinée à l'échelle entière (plus proche voisin) par
  `wincraft_draw_logo()`. L'ancien logo en glyphes 5×7 dessinés par programme
  (`logo_glyphs`) est supprimé.
- Trailer de commit : `Co-authored-by: Idrees Hassan (Minecraft-Font) <idrees@idreesinc.com>`.

## WinCraft : interface en vraies images depuis Rosources (CC0 1.0)

- Source : `gui/container/inventory.png`, `gui/container/crafting_table.png`,
  `gui/container/furnace.png`, `gui/container/generic_54.png`, `gui/widgets.png`
  et `textures/blocks/redstone_block.png` du pack **Rosources** de Richie
  Bendall (bshuler), https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0**.
- Fichiers WindClone : copies dans `resources/games/wincraft/gui/`
  (`inventory.png`, `crafting_table.png`, `furnace.png`, `generic_54.png`,
  `widgets.png`, `redstone_block.png`). `tools/assets/mkwcgui.py` écrit
  `src/kernel/ui/games/wcgui_data.h` (pixels 0xAARRGGBB, 0 = transparent) :
  les quatre panneaux 176×166 (le coffre est `generic_54.png` sans la partie
  médiane inutilisée : 3 rangées de coffre + inventaire + barre rapide), les
  boutons 200×20 normal (ligne 66) et survolé (ligne 86), la barre rapide
  182×22, le cadre de case sélectionnée 24×24, le réticule « + » blanc 9×9
  (243,3), la flamme allumée 14×14 (176,0) et la flèche pleine 24×17
  (176,14) du four, et la tuile rouge 16×16 de `redstone_block.png` pour le
  flash de dégât. Rien n'est redessiné : chaque texel est copié.
- Usage : `wincraft_ui.cpp` dessine les panneaux, la barre rapide, le cadre
  sélectionné, le réticule, la flamme et la flèche (suivant la progression de
  cuisson), et les boutons des menus (400×40, 140×40, 40×40) en 9 tranches
  (8 texels à gauche, 8 à droite, milieu étiré) à l'échelle 2. Le flash de
  dégât (`wcui_damage_flash`) pave l'écran avec la tuile rouge mélangée à
  l'image courante. Les anciens cadres, cases, boutons à bruit de hachage,
  réticule en croix, barre de cuisson et flamme dessinés par programme sont
  supprimés.
- Trailer de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`.

## WinCraft : icônes du HUD depuis Rosources (CC0 1.0)

- Source : `gui/icons.png` (256×256) et `gui/bars.png` (256×256) du pack
  **Rosources** de Richie Bendall (bshuler), https://github.com/bshuler/Rosources,
  commit `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0**.
- Fichiers WindClone : `resources/games/wincraft/gui/icons.png` et `bars.png`
  (copies des fichiers du pack) ; `tools/assets/mkwchud.py` écrit
  `src/kernel/ui/games/wchud_data.h` : cœurs vide/demi/plein (cellules 9×9
  (16,0), (61,0), (52,0)), faim vide/demi/plein ((16,27), (61,27),
  (52,27)), bulle d'air ((16,18)), barre d'expérience verte 182×5 (fond
  lignes 30..34, remplissage lignes 35..39). Les anciens cœurs et pilons
  dessinés par programme (`heart_px9`, `drum_px9`, `hud_sprite9`) sont
  supprimés ; la barre d'expérience et les bulles d'air (affichées quand
  les yeux sont dans l'eau) sont ajoutées au HUD.
- Trailer de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`.

## WinCraft : panorama du menu titre depuis Rosources (CC0 1.0)

- Source : faces latérales `gui/title/background/panorama_0.png` à
  `panorama_3.png` (256×256 chacune) du pack **Rosources** de Richie Bendall
  (bshuler), https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0**.
- Fichiers WindClone : copies dans `resources/games/wincraft/title/` ;
  `tools/assets/mkwcpano.py` joint les quatre faces en une bande 1024×256
  RVB565 dans `src/kernel/ui/games/wcpano_data.h` ; `wincraft_draw_title_bg()`
  de `src/kernel/ui/games/wincraft.c` l'affiche à l'échelle de la fenêtre et
  la fait défiler horizontalement. L'ancien panorama dessiné par programme
  (`build_pano`) est supprimé.
- Trailer de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`.

## WinCraft : ciel et nuages depuis des images CC0 (Rosources, OpenGameArt)

- Nuages, soleil, lune, étoiles : **Rosources** de Richie Bendall (bshuler),
  https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0**.
  Fichiers `environment/clouds.png` (256×256), `environment/sun.png` (32×32),
  `environment/moon_phases.png` (128×64), `environment/end_sky.png` (128×128)
  copiés dans `resources/games/wincraft/environment/`.
- Dégradé du ciel : **Sky** de chasersgaming,
  https://opengameart.org/content/sky-1 (page sous CC0 1.0), image
  `SS SKy Gradient 4 - 8.png` (256×96) copiée dans
  `resources/games/wincraft/sky/sky_gradient.png`.
- Fichiers WindClone : `src/kernel/ui/games/wcenv_data.h` généré par
  `tools/assets/mkwcenv.py` — carte des nuages 64×64 (part de texels opaques
  dans chaque bloc 4×4 de `clouds.png`), soleil et pleine lune 32×32 (cœur
  lumineux de `sun.png` et de la première face de `moon_phases.png`, mis à
  32×32 au plus proche voisin), halo du soleil = image `sun.png` complète
  32×32 (`wcenv_sun_glow`, cœur + halo) ajoutée en additif au ciel à la place
  de l'ancien halo dégradé dessiné par programme, carte d'étoiles 64×64
  (`end_sky.png`),
  dégradé de 16 couleurs (colonne de `sky_gradient.png`). Utilisé par
  `compute_sky()`, `gen_textures()`, `sky_pixel_color()` et `wincraft.c`.
  La carte des nuages et le dégradé ne sont plus dessinés par programme.
- Trailers de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`
  et `Co-authored-by: chasersgaming (OpenGameArt) <chasersgaming@opengameart.org>`
  (adresse de convention, OpenGameArt ne publiant pas d'e-mail).

## WinCraft : modèles 3D des mobs depuis les peaux Rosources (CC0 1.0, 0.1.640)

- Source : **Rosources** de Richie Bendall (bshuler),
  https://github.com/bshuler/Rosources, branche `development`, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0 Universal**
  (même pack que les textures de blocs, texte dans
  `resources/games/wincraft/LICENCE-Rosources.txt`).
- Fichiers WindClone : `resources/games/wincraft/mobs/creeper.png`,
  `zombie.png`, `skeleton.png`, `spider.png`, `cow.png`, `pig.png`,
  `chicken.png`, `sheep.png`, `villager.png` (copies des peaux d'origine du
  pack, `entity/*.png`), `src/kernel/ui/games/wcmob_data.h` (9 × 4 tuiles de
  face 16×16 : `wcmob_tex[9][4][256]`) généré par `tools/assets/mkwcmobs.py`,
  `gen_mob_sprites()` de `src/kernel/ui/games/wincraft.c` (recopie les
  tuiles) et `draw_mob_model()` de `src/kernel/ui/games/wincraft_draw.inc`
  (boîtes 3D tête, corps, jambes, bras). Chaque tuile est la face réelle de
  la peau (tête de face, corps, jambe, bras) copiée au plus proche voisin :
  aucun pixel n'est dessiné à la main. Les anciens sprites 24×32 (0.1.621 à
  0.1.639) sont remplacés.
- Main du joueur : `resources/games/wincraft/mobs/steve.png` (peau
  `entity/steve.png` du même pack Rosources, CC0 1.0) ; la face avant du bras
  droit (4×12 texels : manche bleue puis peau) est copiée dans `wchand_arm`
  (tuile 16×16, `wcmob_data.h`) par `tools/assets/mkwcmobs.py` et dessinée en
  deux quads 3D en espace caméra par `draw_arm_view()` de
  `src/kernel/ui/games/wincraft_draw.inc` (0.1.640).
- Trailers de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`.

## WinCraft : sons et ambiance CC0 d'OpenGameArt (0.1.621)

- Banques : **100 CC0 SFX** (https://opengameart.org/content/100-cc0-sfx),
  **100 CC0 SFX #2** (https://opengameart.org/content/100-cc0-sfx-2),
  **75 CC0 breaking / falling / hit sfx**
  (https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx),
  **100 CC0 metal and wood SFX**
  (https://opengameart.org/content/100-cc0-metal-and-wood-sfx) et
  **80 CC0 RPG SFX** (https://opengameart.org/content/80-cc0-rpg-sfx), toutes
  de rubberduck, publiées sous **CC0 1.0 Universal** (les pages portent le
  lien `creativecommons.org/publicdomain/zero/1.0/`).
- Ambiance : **Crickets Ambient Noise - loopable** de wolfgang,
  https://opengameart.org/content/crickets-ambient-noise-loopable, CC0 1.0.
- Fichiers WindClone : `resources/games/wincraft/sounds/*.ogg` et
  `crickets_1.mp3` (copies des fichiers d'origine, liste et correspondance
  dans `resources/games/wincraft/NOTICE.md`), tableaux générés
  `src/kernel/ui/games/wcsfx_data.h` par `tools/assets/mkwcsfx.py` (PCM
  8 bits mono 8 000 Hz, silences retirés, pointe normalisée), et le bloc
  sons de `src/kernel/ui/games/wincraft.c` (`sfx`, `sfx_mob`,
  `music_update`). Aucun échantillon de Mojang.
- Trailers de commit : `Co-authored-by: rubberduck (OpenGameArt) <rubberduck@opengameart.org>`
  et `Co-authored-by: wolfgang (OpenGameArt) <wolfgang@opengameart.org>`
  (adresses de convention, OGA ne publiant pas d'e-mail ; auteurs cités
  sous leur nom de compte OpenGameArt).

## WinCraft : textures du pack Rosources (0.1.621)

- Projet : **Rosources** — https://github.com/bshuler/Rosources (branche
  `development`, commit `34750d94af81dedf25aab2642b97da24f494e12e`).
- Auteur : Richie Bendall (GitHub `bshuler`).
- Licence exacte : **CC0 1.0 Universal** (domaine public), texte du dépôt dans
  `resources/games/wincraft/LICENCE-Rosources.txt` (fichier `LICENCE`
  d'origine), renonciation aux droits d'auteur et licence perpétuelle,
  mondiale, gratuite et sans condition.
- Fichiers WindClone : `resources/games/wincraft/textures/*.png` (56 tuiles de
  blocs, eau et lave animées, torche, 7 icônes d'objets, 16×16 chacun ;
  `chest_front/side/top.png` recomposés depuis `entity/chest/normal.png` du
  pack pour en faire des faces 16×16), `resources/games/wincraft/NOTICE.md`,
  tableaux générés `src/kernel/ui/games/wctex_data.h` par
  `tools/assets/mkwctex.py`, et `gen_textures()` de
  `src/kernel/ui/games/wincraft.c` qui les charge.
- Trailer de commit : `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>`.

## Moteur DEFLATE miniz (0.1.648)

- Projet : **miniz 3.0.2** — https://github.com/richgel999/miniz
- Licence exacte : **MIT** (texte dans `vendor/miniz/LICENSE`) : Copyright
  2013-2014 RAD Game Tools and Valve Software, Copyright 2010-2014 Rich
  Geldreich and Tenacious Software LLC.
- Auteurs crédités : Rich Geldreich, Tenacious Software LLC, RAD Game Tools
  et Valve Software.
- Fichiers WindClone : `vendor/miniz/miniz.c`, `vendor/miniz/miniz.h`,
  `vendor/miniz/LICENSE` (source amont non modifiée), adaptation
  `src/user/miniz_wc.c` et `src/user/miniz_wc.h` (arène statique à la place de
  malloc, pas de stdio/temps/archive, `memset/memcpy/memcmp/strlen` locaux),
  branchée dans `src/user/gzip_core.h` pour `/bin/gzip` et `/bin/gunzip` ;
  tests `tests/cxx/gzip_test.c` (`build/gzip_host_test`, 96 contrôles) et
  contrôle gzip dans `rootfs/tmp/toytest.sh`.
- Trailers de commit : `Co-authored-by: Rich Geldreich (miniz) <richgel99@gmail.com>`
  et `Co-authored-by: Claude <noreply@anthropic.com>`.

## Outils Unix repris de toybox (0.1.614, 0.1.617, 0.1.648 et 0.1.649)

- Projet : **toybox 0.8.12** — https://landley.net/toybox
- Licence exacte : **0BSD** (BSD zéro clause), texte dans
  `vendor/toybox/LICENSE.txt` : « Copyright (C) 2006, 2019 by Rob Landley
  <rob@landley.net> » ; permissions d'utiliser, copier, modifier et distribuer
  sans condition de redevance, logiciel fourni « AS IS ».
- Auteurs crédités : Rob Landley et les contributeurs de toybox ; pour
  `xxd.c` et `readelf.c`, The Android Open Source Project (2015, 2019) ; pour
  `toys/pending/hexdump.c`, Moritz Röhrich (2021) ; pour
  `toys/posix/uuencode.c` et `uudecode.c`, Erich Plondke (2013) ; pour
  `toys/lsb/pidof.c`, Andreas Heck et Elie De Brauwer (2012).
- Fichiers WindClone : `src/user/toy/tb_*.c`, `src/user/toy/toy_compat.h`,
  binaire multi-appels `/bin/tb` (`xxd`, `readelf`, `patch`, `base64`,
  `base32`, `rev`, `tac`, `nl`, `fold`, `fmt`, `strings`, `cmp`, `expand`,
  `factor`, `shuf`, `free`, `uptime`, `printenv`, `unlink`, `clear`,
  `usleep`, `hexdump`, `hd`, `uuencode`, `uudecode`, `dos2unix`, `unix2dos`,
  `cksum`, `crc32`, `truncate`, `tsort`, `pidof`), tests
  `tests/host/toybox_tests.sh`, `rootfs/tmp/toytest.sh`.
- Applet `unexpand` : code original WindClone (MIT), dans
  `src/user/toy/tb_more.c`, inspiré de la sémantique de toybox `expand.c` sans
  code copié.
- Trailers de commit : `Co-authored-by: Rob Landley (toybox) <rob@landley.net>`,
  `Co-authored-by: Moritz Röhrich <moritz@ildefons.de>`,
  `Co-authored-by: Erich Plondke <toybox@erich.wreck.org>`,
  `Co-authored-by: Andreas Heck <aheck@gmx.de>`,
  `Co-authored-by: Elie De Brauwer <eliedebrauwer@gmail.com>` et
  `Co-authored-by: Claude <noreply@anthropic.com>` (selon les fichiers touchés).


## Lots applis et fidélité Windows 11 (0.1.608 à 0.1.618)

- Aucune ressource propriétaire Microsoft ajoutée. Le code des onglets/profils du terminal, du flou Mica/Acrylique sur la bande de titre, du menu contextuel du bureau, du panneau Widgets et les scénarios QEMU `termwin`/`w11fid` sont des créations originales WindClone (MIT).
- Les captures `captures/w11-*.png` sont des captures d'écran réelles de QEMU sur l'ISO WindClone construite localement, converties du format PPM brut en PNG par un script original.
- Les icônes et polices d'interface utilisées sont celles déjà créditées ci-dessus ; aucune nouvelle police, image ou icône tierce n'a été importée pour ce lot.
- La version 0.1.618 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.
- La version 0.1.616 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.
- La version 0.1.615 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.

## Optimisations noyau 0.1.625

Optimisations écrites pour ce dépôt (MIT), aucun code tiers ajouté : allocateur
buddy sans écriture dans les pages physiques libres, conversions de pixels
sans division, copie de chaîne utilisateur page par page. L ʼidée du tableau de
chaînage des blocs libres est classique (allocateurs buddy des noyaux libres) ;
aucun fichier n ʼest recopié.

## Monocypher — repli ChaCha20 du générateur aléatoire (0.1.626)

Le générateur de repli de `src/kernel/crypto/rand.c` (sans RDRAND) utilisait
une boucle SHA-256 maison. Il utilise maintenant le cœur ChaCha20 de
**Monocypher 4.0.2** (Loup Vaillant, https://github.com/LoupVaillant/Monocypher),
copié depuis `src/monocypher.c`, sous licence **BSD-2-Clause OR CC0-1.0**
(texte complet dans `vendor/monocypher/LICENCE.md`). Le DRBG (clé = bloc
précédent mélangé au TSC, au compteur PIT, à l'horloge CMOS et au compteur)
et l'auto-test `rand_selftest()` (vecteur publié RFC 8439 §2.3.2, exécuté au
boot) sont écrits pour ce dépôt (MIT).

## Entropie materielle 0.1.628

Pilote `src/kernel/drivers/virtio_rng.c` (virtio 0.9.5 legacy, PCI
1af4:1005), detection CPUID RDSEED/RDRAND et auto-tests dans
`src/kernel/crypto/rand.c` : ecrits pour ce depot (MIT), aucun code tiers
ajoute. Le coeur ChaCha20 de Monocypher 4.0.2 (Loup Vaillant, BSD-2-Clause OR
CC0-1.0, `vendor/monocypher/LICENCE.md`) est inchange et sert toujours de
repli ; desormais il est graine et re-cle par l'entropie materielle quand elle
existe. Trailer de commit : `Co-authored-by: Loup Vaillant (Monocypher) <LoupVaillant@users.noreply.github.com>`.

## TCP multi-connexions et sockets en ecoute (0.1.629)

Table de connexions TCP (`src/kernel/net/tcp.c`, 8 connexions independantes,
client et ecoute avec accept), couche sockets multi-sockets
(`src/kernel/net/socket.c` : bind/listen/accept/close propres) et builtin shell
`tcpmulti` : ecrits pour ce depot (MIT), aucun code tiers ajoute. Tests :
auto-test boot des sockets, scenario QEMU `tcpmulti` (deux clients HTTP sur
8080/8081 et deux sockets en ecoute sur 9123/9124 en meme temps, echo par
l'hote via redirection de ports SLIRP, fermeture ordonnee, table vide).

## Lot 0.1.633 (gumbo-parser HTML5)

| Composant | Source | Licence | Role et modifications |
| --- | --- | --- | --- |
| gumbo-parser 0.10.1 | https://github.com/google/gumbo-parser (archive v0.10.1.tar.gz) | Apache-2.0, Copyright 2010 Google Inc. (texte dans `vendor/gumbo/COPYING`) | Analyseur HTML5 libre, copie non modifiee dans `vendor/gumbo/`. Portage freestanding : `src/browser/gumbo_port.c` (arene 512 Kio, malloc/free, chaines) et en-tetes de compatibilite `vendor/gumbo/shim/`. Utilise par `g_build_dom()` dans `src/browser/browser_gfx.c`. |

## Base Unix 0.1.635

Aucun code tiers nouveau n'est ajoute dans ce lot. Les modifications de
`top`, `ps`, `find`, `sh`, du VFS/montages et les commandes `sha1sum`, `cal`,
`nohup`, `mount`, `umount`, `sort -h` sont ecrites pour ce depot (MIT) ou
reprises du propre code MIT WindClone des branches locales precedentes. Les
applets toybox 0.8.12 (0BSD) de `/bin/tb` et les composants deja credites
restent inchanges et couverts par les sections precedentes.
## Gestionnaire de paquets .wcpkg, apt et winget (0.1.634)

Format `.wcpkg` v1, coeur `src/user/wcpkg_core.h` (SHA-256 FIPS 180-4, base64,
parseurs index/paquet, verification des sommes, installation avec rollback,
desinstallation), `src/user/apt.c`, `src/user/winget.c`, `src/user/wcpkg_db.h`,
`src/user/wcpkg_user.h`, les programmes des paquets `packages/src/wed.c`,
`wguess.c`, `wtool.c`, `whello.c`, le generateur `tools/packages/build-repo.py`
et les tests `tests/cxx/wcpkg_test.c`, `rootfs/tmp/pkgmgr.sh`,
`rootfs/tmp/pkgmgr_persist.sh`, `tools/tests/pkgmgr-e2e.py` : ecrits pour ce
depot (MIT), aucun code tiers ajoute. L'editeur `wed` est un programme
original, pas une reprise de vi/ed. 0.1.650 : persistance disque (synchro
apres install/remove/update) et test apt HTTPS reel ; aucun code tiers
ajoute. Correctif CI 0.1.650 : repli de l'analyseur HTML simple au-dela de
480 Kio dans `src/browser/browser_gfx.c` (code original WindClone).


## Lot Windows 11 0.1.636 (issue #96)

- Aucune nouvelle ressource tierce n'a ete telechargee pour ce lot. Toute l'implementation (Ctrl+Tab, profil libre, volet divise, menu contextuel, persistance /term.ini, scenarios QEMU `termw11`/`termwin` et captures) est du code original WindClone sous licence MIT.
- Les captures `captures/w11-636-*.png` sont des copies d'ecran reelles de QEMU sur l'ISO WindClone 0.1.636 construite localement, converties du PPM brut en PNG par un script original.
- Les icones et polices de l'interface restent celles deja creditees plus haut ; aucune ressource proprietaire Microsoft ni fichier Mojang n'a ete ajoute.

## Lot jeux / .exe (chargeur PE et APIs Win32 étendues)

Aucun code ou fichier tiers ajouté pour les APIs Win32 étendues (fichiers, mémoire virtuelle, GDI, entrées, timers, winmm) : tout est écrit pour ce dépôt (MIT). Binaires de test `HelloConsole.exe`, `HelloWindow.exe`, `HelloWin32.exe` compilés depuis `tests/pe/` (source dans le dépôt, MIT).

### shfmt v3.7.0 (troisième exécutable libre réel, lot jeux 0.1.637)

- **shfmt v3.7.0** — mvdan/sh, licence BSD-3-Clause, <https://github.com/mvdan/sh/releases/tag/v3.7.0>
  (`shfmt_v3.7.0_windows_amd64.exe`), binaire `resources/freeware/shfmt.exe`,
  sha256 `2807b4af91fbbd961b68716de06c044f1b4f897457fc89fba216e5e2e351c64f`.
  Source complète de la version : `resources/freeware/shfmt-v3.7.0-source.tar.gz`
  (<https://codeload.github.com/mvdan/sh/tar.gz/refs/tags/v3.7.0>), licence
  `resources/freeware/shfmt-LICENSE.txt`. Formateur de scripts shell écrit en Go.

## Exécutables Windows libres réels (lot jeux 0.1.637)

Trois exécutables libres réels sont testés dans WindClone par `tools/tests/freeware-test.py` (copiés dans `/apps` par `mkinitrd.sh` depuis `resources/freeware/`), avec binaire, source, licence et provenance dans le dépôt :

- **fzf v0.60.3** — junegunn/fzf, licence MIT, <https://github.com/junegunn/fzf/releases/tag/v0.60.3> (`fzf-0.60.3-windows_amd64.zip`), binaire `resources/freeware/fzf.exe`, sha256 `6a65d688df05d3c2cbd87097648ac16a71b5b3f57dee7f78483f62a669fe56ec`. Source `resources/freeware/fzf-v0.60.3-source.tar.gz` (<https://codeload.github.com/junegunn/fzf/tar.gz/refs/tags/v0.60.3>), licence `resources/freeware/fzf-LICENSE.txt`. Outil libre de recherche floue écrit en Go ; `perun /apps/fzf.exe --version` affiche `0.60.3 (0012183e)` et sort avec le code 0.
- **jq 1.7.1** — jqlang/jq, licence MIT, <https://github.com/jqlang/jq/releases/tag/jq-1.7.1> (`jq-windows-amd64.exe`), binaire `resources/freeware/jq.exe`, sha256 `7451fbbf37feffb9bf262bd97c54f0da558c63f0748e64152dd87b0a07b6d6ab`. Source `resources/freeware/jq-1.7.1-source.tar.gz` (<https://codeload.github.com/jqlang/jq/tar.gz/refs/tags/jq-1.7.1>), licence `resources/freeware/jq-LICENSE.txt`. Outil libre JSON ; refusé par le chargeur PE tant que WindClone ne fournit pas les DLL UCRT `api-ms-win-crt-*.dll` (voir `docs/system/WIN32.md`).
- **shfmt v3.7.0** — mvdan/sh, licence BSD-3-Clause, <https://github.com/mvdan/sh/releases/tag/v3.7.0> (`shfmt_v3.7.0_windows_amd64.exe`), binaire `resources/freeware/shfmt.exe`, sha256 `2807b4af91fbbd961b68716de06c044f1b4f897457fc89fba216e5e2e351c64f`. Source `resources/freeware/shfmt-v3.7.0-source.tar.gz` (<https://codeload.github.com/mvdan/sh/tar.gz/refs/tags/v3.7.0>), licence `resources/freeware/shfmt-LICENSE.txt`. Formateur de scripts shell écrit en Go ; `perun /apps/shfmt.exe --version` affiche `v3.7.0` et sort avec le code 0.

## Lot 13 cmd.exe / scripts batch (0.1.639)

Aucune ressource tierce ajoutee : le code de l'interpreteur etendu, de `ping` ICMP reel, de `curl` synchrone, des commandes `tar`/`where`/`comp`/`assoc`/`ftype` et des tests est ecrit pour ce depot (MIT). `/bin/tar`, `/bin/fc` et les autres programmes deja presents restent couverts par leurs credits existants ; aucune source proprietaire Windows ni aucun fichier Mojang n'a ete ajoute.


## Lot navigateur 0.1.641/0.1.642 (issue #100) : libcss et BearSSL

Sources tierces telechargees en ligne, toutes sous licence MIT, textes de
licence conserves dans le depot ; aucun code Windows ni fichier Mojang.

| Projet | Provenance | Licence | Copie et modifications locales |
| --- | --- | --- | --- |
| BearSSL | <https://www.bearssl.org/git/BearSSL>, commit `7bea48e5e850ab4cafbe68d3765cdaba13a86d6f` | MIT (`vendor/bearssl/LICENSE.txt`) | `vendor/bearssl/{inc,src,shim}` (293 `.c`, sans `src/rand/sysrng.c` ni tests) ; portage `src/kernel/net/tls.c`, `bearssl_port.c`, `bearssl_roots.c` et shims `vendor/bearssl/shim/`. |
| NetSurf libcss | <https://github.com/netsurf-browser/libcss>, commit `cb4e5dc74dd819e202234da44947e1212d6ef6de` | MIT (`vendor/libcss/COPYING`) | `vendor/libcss/{include,src,shim}` ; 120 fichiers `src/parse/properties/autogenerated_*.c` generes par l'outil du projet `css_property_parser_gen.c` (suivis explicitement malgre le `.gitignore` du projet, lot 0.1.642) ; ajout local `wc_lcss_arena_reset()` dans `src/select/arena.c` pour vider la table d'internement entre deux rendus. |
| NetSurf libparserutils | <https://github.com/netsurf-browser/libparserutils>, commit `8a4f191d0dc717fadf9939a8bffb301f5663fa04` | MIT (`vendor/libparserutils/COPYING`) | `vendor/libparserutils/{include,src,shim}` ; `src/charset/aliases.inc` genere par `build/make-aliases.pl` du projet. |
| NetSurf libwapcaplet | <https://github.com/netsurf-browser/libwapcaplet>, commit `90e4fb084c503cd29e84bf8d1c6a293510996d21` | MIT (`vendor/libwapcaplet/COPYING`) | `vendor/libwapcaplet/{include,src}` ; ajout local `wc_lwapcaplet_reset()` dans `src/libwapcaplet.c` pour oublier la table d'internement avant la remise a zero de l'arene. |

Code original WindClone (MIT) du lot : `src/browser/browser_libcss.inc`
(collecte des feuilles, 35 callbacks `css_select_handler`, composition et
report des proprietes calculees dans `struct g_style`),
`src/browser/libcss_port.c/.h` (arene bump de 2,5 Mio et fonctions libc
minimales), `tools/assets/mkbearssl_roots.py`, regles Makefile
`BEARSSL_*`/`LCM_*`, et les scenarios QEMU rejoues (`edgecss`,
`edgechrome`, `browserjs`, `tls`, `tlscert`, `browserhttps`, `https_real`).
Les captures `captures/navigateur-0.1.642-*.png` et le journal
`captures/navigateur-0.1.642-qemu-journal.txt` proviennent de QEMU sur l'ISO
0.1.640 reconstruite avec ces composants.

## Lot 7 Langages (0.1.641 à 0.1.645)

Tout le code de ce lot est écrit pour ce dépôt (MIT), sauf les composants déjà
crédités ci-dessus qui sont réutilisés tels quels :

| Contenu | Origine | Licence |
| --- | --- | --- |
| `src/kernel/rust/wc_css.rs` (sélecteurs, couleurs, entités HTML), thème `/etc/theme.css` | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/kernel/include/htmlui.hpp`, `src/kernel/ui/desktop/htmlui.cpp`, `htmlui_kernel.cpp` : moteur HTML/CSS C++ (HtmlDoc) pour connexion, Paramètres, widgets et aide HTML | Équipe WindClone, écrit pour ce dépôt | MIT |
| `src/user/js.c` (`/bin/js`), `lib/js/*.js` (jsonfmt, findword, stats) | Équipe WindClone ; moteur **Duktape** déjà crédité ci-dessus (déjà embarqué pour le navigateur), portage freestanding et scripts outils maison | MIT |
| `src/kernel/arch/x86/string_asm.asm` (memmove arrière par mots de 8 octets) et mesure `src/kernel/arch/x86/asmproof.c` | Équipe WindClone | MIT |
| `src/user/jvm.cpp` (`/bin/java`) : machine Java libre maison (lecture ZIP/JAR via `src/user/inflate.h` maison, pool de constantes, interpréteur de bytecode, natifs System.out/PrintStream/StringBuilder, concat `makeConcatWithConstants`, arguments) | Équipe WindClone, écrit pour ce dépôt ; aucune ligne reprise d'OpenJDK ou d'une autre JVM | MIT |
| `tools/java/PrimeCount.java`, `tools/java/ArgsInfo.java` et jars `lib/java/primecount.jar`, `lib/java/argsinfo.jar` (outils internes en Java) | Sources WindClone (MIT) compilées avec **Eclipse Temurin JDK 17** (`javac`/`jar`), outil de compilation uniquement, non distribué dans l'ISO ; les jars livrés contiennent uniquement nos classes (pas de bibliothèque tierce) | MIT |
| Fichiers de test `rootfs/etc/wc-langues.json` | Équipe WindClone | MIT |

Aucune bibliothèque tierce nouvelle n'est ajoutée à l'ISO pour ce lot : le
moteur JavaScript est Duktape (déjà crédité), le décodeur DEFLATE des jars est
`src/user/inflate.h` (code maison), et la JVM est un interpréteur original.

## Lot navigateur 0.1.646 / 0.1.647 : WebP, mémoire et CSS

Sources tierces ajoutées (aucune source propriétaire) :

| Projet | Provenance | Licence | Copie et modifications locales |
| --- | --- | --- | --- |
| simplewebp | <https://github.com/MikuAuahDark/simplewebp>, en-tête unique `simplewebp.h` (version 20260718, auteurs Google Inc. et Miku AuahDark) | BSD-3-Clause (`vendor/simplewebp/LICENSE.md`, texte aussi en fin d'en-tête) | Décodeur WebP (VP8 perte + VP8L sans perte) copié dans `vendor/simplewebp/simplewebp.h`. Ajouts locaux : macros `SIMPLEWEBP_NO_STDLIB` (pas d'inclusion `stdlib.h`/`string.h`/`assert.h` en environnement freestanding) et `SIMPLEWEBP_NO_DEFAULT_ALLOC` (l'allocateur par défaut sans `malloc` renvoie NULL ; l'appelant fournit son arène). Enveloppe WindClone : `src/user/webp.h` (arène statique de 2 Mio, sortie RGB24, réduction proportionnelle à `maxw` x `maxh`, branchement dans `jpeg_decode_ex()` sous `JPEG_WITH_WEBP` pour le navigateur). |

Le reste du lot (pools CSS et DOM, rail de 34 px, espaces en ligne, repli DuckDuckGo pour Google, scripts et mémoire) est du code WindClone original sous MIT.
## Lot base Unix (0.1.659)

Tout le code de ce lot est ecrit pour ce depot (MIT), sans composant tiers
nouveau : magasins multiples et quotas tmpfs (`src/kernel/fs/tmpfs.c`,
`src/kernel/fs/vfs.c`, `src/kernel/fs/mount.c`), appels `SYS_MOUNT2`,
`SYS_UMOUNT2`, `SYS_ISATTY` (`src/kernel/kernel/syscall.c`), `find` sans
limites arbitraires et classes POSIX (`src/user/find.c`), ici-documents en
flux et interactifs (`src/user/sh.c`), `nohup`/`ps`/`top` (`src/user/cu.c`,
`src/user/ps.c`, `src/user/top.c`, `src/user/top_core.h`), nouvelles
commandes `pwd`, `tty`, `nproc`, `hostname`, `chgrp`, `truncate`, `sync`,
`pidof`, `killall`, `sha512sum` (`src/user/cu.c`, SHA-512 implemente selon
FIPS 180-4, algorithme du domaine public). Les composants deja credits
ci-dessus (toybox, BearSSL, libcss, etc.) restent inchanges.
