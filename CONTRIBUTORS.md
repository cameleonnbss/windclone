# Contributeurs et co-auteurs

Ce fichier liste les auteurs et projets dont du code ou des ressources viennent
dans WindClone (voir `docs/CREDITS.md` pour le détail des licences). Chaque commit qui
touche leur code ou leurs ressources ajoute les trailers `Co-authored-by`
correspondants, plus toujours Claude (voir `docs/dev/COORDINATION.md`).

Adresse e-mail : quand elle n'est pas publique, on utilise la forme noreply de
GitHub `login@users.noreply.github.com` (ou le login du projet).

| Auteur / projet | Origine dans WindClone | Trailer `Co-authored-by` |
| --- | --- | --- |
| doomgeneric / ozkl (id Software, Chocolate Doom) | Moteur DOOM `vendor/doom/` (GPL-2.0) | `Co-authored-by: ozkl (doomgeneric) <ozkl@users.noreply.github.com>` |
| Projet Freedoom | Données de jeu `resources/games/freedoom1.wad` et icône libre DOOM `resources/icons/free/freedoom/doom.ico` (BSD modifiée) | `Co-authored-by: Projet Freedoom <freedoom@users.noreply.github.com>` |
| Idrees Hassan (Minecraft-Font) | Police `resources/fonts/Minecraft.otf` et police pixel WinCraft (SIL OFL 1.1) | `Co-authored-by: Idrees Hassan <IdreesInc@users.noreply.github.com>` |
| Richie Bendall (Rosources) | Textures 16×16 de WinCraft `resources/games/wincraft/textures/` (CC0 1.0) | `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>` |
| rubberduck (OpenGameArt) | Bruitages de WinCraft `resources/games/wincraft/sounds/*.ogg` (CC0 1.0) | `Co-authored-by: rubberduck (OpenGameArt) <rubberduck@opengameart.org>` |
| wolfgang (OpenGameArt) | Ambiance de WinCraft `resources/games/wincraft/sounds/crickets_1.mp3` (CC0 1.0) | `Co-authored-by: wolfgang (OpenGameArt) <wolfgang@opengameart.org>` |
| HaydenReeve (WindowsIcons) | Icônes `resources/icons/windows/` (42 fichiers ICO) | `Co-authored-by: HaydenReeve <HaydenReeve@users.noreply.github.com>` |
| yeyushengfan258 (Win11-icon-theme) | Icônes libres `resources/icons/free/win11-theme/` (Paint, Outil Capture, Caméra, Solitaire, WinCraft ; GPL-3.0, thème dérivé entre autres de yaru-icon-theme) | `Co-authored-by: yeyushengfan258 <yeyushengfan258@users.noreply.github.com>` |
| Microsoft | Polices `resources/fonts/selawk.ttf` (Selawik) et `Segoe Fluent Icons.ttf` ; icônes Fluent UI System Icons `resources/icons/free/fluentui/` (MIT) | `Co-authored-by: Microsoft <microsoft@users.noreply.github.com>` |
| DejaVu (Bitstream/Vera) | Police `resources/fonts/DejaVuSansMono.ttf` | `Co-authored-by: DejaVu <dejavu-fonts@users.noreply.github.com>` |
| JetBrains Mono | Police `resources/fonts/JetBrainsMono-Regular.ttf` | `Co-authored-by: JetBrains <JetBrains@users.noreply.github.com>` |
| Yuri Kobets (litehtml) | Évaluation litehtml (BSD-3-Clause), port non commencé, aucun code dans le dépôt pour l'instant | `Co-authored-by: Yuri Kobets <yurikobets@users.noreply.github.com>` |
| NetSurf (libcss, libdom, libwapcaplet, libparserutils, hubbub) | Évaluation des bibliothèques (MIT), port non commencé, aucun code dans le dépôt pour l'instant | `Co-authored-by: NetSurf <netsurf-browser@users.noreply.github.com>` |
| Egalitarias (windows-clone / WinClone) | Idée du découpage chargeur PE noyau + `WIN32.DLL` (`docs/system/WIN32.md`) ; aucun fichier recopié | `Co-authored-by: Egalitarias <Egalitarias@users.noreply.github.com>` |
| toybox (Rob Landley et contributeurs ; Android Open Source Project pour `xxd.c` / `readelf.c`) | Applets `/bin/tb` dans `src/user/toy/` (0BSD, voir `vendor/toybox/LICENSE.txt`) | `Co-authored-by: Rob Landley (toybox) <rob@landley.net>` |
| Moritz Röhrich | `hexdump` (`toys/pending/hexdump.c`, 0BSD) dans `src/user/toy/tb_more.c` | `Co-authored-by: Moritz Röhrich <moritz@ildefons.de>` |
| Erich Plondke | `uuencode` / `uudecode` (`toys/posix/uuencode.c`, `uudecode.c`, 0BSD) dans `src/user/toy/tb_more.c` | `Co-authored-by: Erich Plondke <toybox@erich.wreck.org>` |
| Loup Vaillant (Monocypher) | Cœur ChaCha20 dans `src/kernel/crypto/rand.c` (BSD-2-Clause OR CC0-1.0, `vendor/monocypher/LICENCE.md`) | `Co-authored-by: Loup Vaillant (Monocypher) <LoupVaillant@users.noreply.github.com>` |
| miniz (Rich Geldreich, Tenacious Software LLC, RAD Game Tools and Valve Software) | `vendor/miniz/` (MIT) et adaptation `src/user/miniz_wc.c` pour `/bin/gzip` | `Co-authored-by: Rich Geldreich (miniz) <richgel99@gmail.com>` |
| Andreas Heck et Elie De Brauwer | `pidof` (`toys/lsb/pidof.c`, 0BSD) dans `src/user/toy/tb_extra.c` | `Co-authored-by: Andreas Heck <aheck@gmx.de>` / `Co-authored-by: Elie De Brauwer <eliedebrauwer@gmail.com>` |
| Claude | Toujours ajouté comme co-auteur | `Co-authored-by: Claude <noreply@anthropic.com>` |

Règle pour tout nouveau lot : si le commit touche du code ou des ressources
issus d'un des auteurs ci-dessus, ajouter son trailer `Co-authored-by` (ceux
dont le code ou les ressources sont réellement touchés), et ajouter toujours
`Co-authored-by: Claude <noreply@anthropic.com>`.

Note : l'historique déjà poussé n'est pas réécrit pour l'instant (le
propriétaire n'a pas répondu sur ce point). Les anciens commits restent tels
quels ; la règle s'applique aux nouveaux commits.
