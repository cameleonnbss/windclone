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
| Projet Freedoom | Données de jeu `resources/games/freedoom1.wad` (BSD modifiée) | `Co-authored-by: Projet Freedoom <freedoom@users.noreply.github.com>` |
| Helena Peic Tukuljac (@Hella) ; Simon Howard (@fragglet, Chocolate Doom) | Icône DOOM `resources/icons/free/doom/` : `doom.svg` du dépôt `chocolate-doom/icon` (GPL-2.0), artwork de Helena Peic Tukuljac (@Hella), dépôt maintenu par Simon Howard ; `doom.ico` et `doom.png` | `Co-authored-by: Helena Peic Tukuljac (Hella) <Hella@users.noreply.github.com>` / `Co-authored-by: Simon Howard (fragglet) <fraggle@soulsphere.org>` |
| Idrees Hassan (Minecraft-Font) | Police `resources/fonts/Minecraft.otf` et police pixel WinCraft (SIL OFL 1.1) | `Co-authored-by: Idrees Hassan <IdreesInc@users.noreply.github.com>` |
| Richie Bendall (Rosources) | Textures 16×16 de WinCraft `resources/games/wincraft/textures/` (CC0 1.0) | `Co-authored-by: Richie Bendall (Rosources) <richiebendall@gmail.com>` |
| rubberduck (OpenGameArt) | Bruitages de WinCraft `resources/games/wincraft/sounds/*.ogg` (CC0 1.0) | `Co-authored-by: rubberduck (OpenGameArt) <rubberduck@opengameart.org>` |
| wolfgang (OpenGameArt) | Ambiance de WinCraft `resources/games/wincraft/sounds/crickets_1.mp3` (CC0 1.0) | `Co-authored-by: wolfgang (OpenGameArt) <wolfgang@opengameart.org>` |
| HaydenReeve (WindowsIcons) | Icônes `resources/icons/windows/` (pack complet, 521 fichiers ICO, 63 utilisés dont les icônes des applis Windows 11 livrées en 0.1.805) | `Co-authored-by: HaydenReeve <HaydenReeve@users.noreply.github.com>` |
| Microsoft | Polices `resources/fonts/selawk.ttf` (Selawik) et `Segoe Fluent Icons.ttf` ; icônes du pack Windows (artwork Microsoft) ; icônes Fluent UI System Icons `resources/icons/free/fluentui/` (Tetris, Visionneuse PDF ; MIT) ; logo Windows 11 du README et de l'image de partage (`docs/windows-logo.svg`, marque Microsoft, géométrie du domaine public) | `Co-authored-by: Microsoft <microsoft@users.noreply.github.com>` |
| ambientCG | Textures CC0 1.0 Grass001 et Ground037 de WinCraft (`resources/games/wincraft/hires/`, `resources/icons/free/wincraft/sources/`, icône WinCraft 0.1.805) | `Co-authored-by: ambientCG <ambientcg@users.noreply.github.com>` |
| DejaVu (Bitstream/Vera) | Police `resources/fonts/DejaVuSansMono.ttf` | `Co-authored-by: DejaVu <dejavu-fonts@users.noreply.github.com>` |
| JetBrains Mono | Police `resources/fonts/JetBrainsMono-Regular.ttf` | `Co-authored-by: JetBrains <JetBrains@users.noreply.github.com>` |
| Yuri Kobets (litehtml) | Évaluation litehtml (BSD-3-Clause), port non commencé, aucun code dans le dépôt pour l'instant | `Co-authored-by: Yuri Kobets <yurikobets@users.noreply.github.com>` |
| Egalitarias (windows-clone / WinClone) | Idée du découpage chargeur PE noyau + `WIN32.DLL` (`docs/system/WIN32.md`) ; aucun fichier recopié | `Co-authored-by: Egalitarias <Egalitarias@users.noreply.github.com>` |
| toybox (Rob Landley et contributeurs ; Android Open Source Project pour `xxd.c` / `readelf.c`) | Applets `/bin/tb` dans `src/user/toy/` (0BSD, voir `vendor/toybox/LICENSE.txt`) | `Co-authored-by: Rob Landley (toybox) <rob@landley.net>` |
| Moritz Röhrich | `hexdump` (`toys/pending/hexdump.c`, 0BSD) dans `src/user/toy/tb_more.c` | `Co-authored-by: Moritz Röhrich <moritz@ildefons.de>` |
| Erich Plondke | `uuencode` / `uudecode` (`toys/posix/uuencode.c`, `uudecode.c`, 0BSD) dans `src/user/toy/tb_more.c` | `Co-authored-by: Erich Plondke <toybox@erich.wreck.org>` |
| Loup Vaillant (Monocypher) | Cœur ChaCha20 dans `src/kernel/crypto/rand.c` (BSD-2-Clause OR CC0-1.0, `vendor/monocypher/LICENCE.md`) | `Co-authored-by: Loup Vaillant (Monocypher) <LoupVaillant@users.noreply.github.com>` |
| miniz (Rich Geldreich, Tenacious Software LLC, RAD Game Tools and Valve Software) | `vendor/miniz/` (MIT) et adaptation `src/user/miniz_wc.c` pour `/bin/gzip` | `Co-authored-by: Rich Geldreich (miniz) <richgel99@gmail.com>` |
| Andreas Heck et Elie De Brauwer | `pidof` (`toys/lsb/pidof.c`, 0BSD) dans `src/user/toy/tb_extra.c` | `Co-authored-by: Andreas Heck <aheck@gmx.de>` / `Co-authored-by: Elie De Brauwer <eliedebrauwer@gmail.com>` |
| Sebastian Kosch / The Crimson Text Project Authors | Police `resources/fonts/CrimsonText-*.ttf` (SIL OFL 1.1) | `Co-authored-by: The Crimson Text Project Authors <crimsontext@users.noreply.github.com>` |
| Jason Kottke | Police Silkscreen pour le test `@font-face` (`tools/tests/assets/silkscreen.ttf`, SIL OFL 1.1) | `Co-authored-by: Jason Kottke <jason@kottke.org>` |
| Kenney (kenney.nl) | Contour de sélection WinCraft `resources/games/wincraft/selection/panel-border-015.png` (CC0 1.0) | `Co-authored-by: Kenney (kenney.nl) <kenney@kenney.nl>` |
| ambientCG | Textures 64×64 WinCraft `resources/games/wincraft/hires/` (CC0 1.0) | `Co-authored-by: ambientCG <ambientcg@ambientcg.com>` |
| viridivn (windows11wallpapers) | Image de fond par défaut `docs/wallpaper.png` | `Co-authored-by: viridivn <viridivn@users.noreply.github.com>` |
| Damien P. George et contributeurs MicroPython | Interpréteur Python embarqué `vendor/micropython/` (MIT) | `Co-authored-by: MicroPython <damien@micropython.org>` |
| Thomas Pornin (BearSSL) | TLS et X.509 du navigateur `vendor/bearssl/` (MIT) | `Co-authored-by: Thomas Pornin <pornin@bolet.org>` |
| Duktape authors (Sami Vaarala et contributeurs) | Moteur JavaScript `vendor/duktape/` (MIT) | `Co-authored-by: Duktape authors <duktape@duktape.org>` |
| Google Inc. et contributeurs Gumbo | Parseur HTML5 `vendor/gumbo/` (Apache-2.0) | `Co-authored-by: Gumbo Parser <gumbo@google.com>` |
| NetSurf et contributeurs libcss (J-M Bell), libparserutils, libwapcaplet | Moteur CSS et parseurs du navigateur `vendor/libcss/`, `vendor/libparserutils/`, `vendor/libwapcaplet/` (MIT) | `Co-authored-by: NetSurf <netsurf-browser@users.noreply.github.com>` |
| Google Inc. et Miku AuahDark | Décodeur WebP `vendor/simplewebp/` (BSD-3-Clause) | `Co-authored-by: Miku AuahDark <mikuauahdark@gmail.com>` |
| RealNetworks, Inc. (Helix DNA Technology) et earlephilhower (portage ESP8266Audio) | Décodeurs MP3 et AAC du noyau et de l'utilisateur (`src/kernel/lib/media/helix_mp3/`, `src/user/audio_aac.c`, RPSL 1.0 / RCSL 1.0) | `Co-authored-by: RealNetworks (Helix) <helix@realnetworks.com>` |
| mintsuki et contributeurs Limine | Chargeur d'amorçage `limine.conf`, `tools/build/fetch-limine.sh` (BSD-2-Clause) | `Co-authored-by: Limine <mintsuki@users.noreply.github.com>` |
| junegunn (fzf) | Binaire libre `resources/freeware/fzf.exe` (MIT) | `Co-authored-by: junegunn <junegunn@users.noreply.github.com>` |
| mvdan (shfmt) | Binaire libre `resources/freeware/shfmt.exe` (BSD-3-Clause) | `Co-authored-by: mvdan <mvdan@mvdan.cc>` |
| jqlang (jq) | Binaire libre `resources/freeware/jq.exe` (MIT) | `Co-authored-by: jqlang <jqlang@users.noreply.github.com>` |
| BadAcronym (CPong) | Jeu `resources/freeware/pong/` (GPL-3.0) | `Co-authored-by: BadAcronym <BadAcronym@users.noreply.github.com>` |
| Anames-dex (Snake) | Jeu `resources/freeware/snake.asm` (MIT) | `Co-authored-by: Anames-dex <Anames-dex@users.noreply.github.com>` |
| Jean-loup Gailly et Mark Adler (zlib) | Source zlib `resources/freeware/zlib-1.3.1-source.tar.gz` (licence zlib) | `Co-authored-by: Jean-loup Gailly <jloup@gzip.org>` |
| ReactOS (Thomas Sandford, Martin von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner et contributeurs) | Algorithmes de ressources PE (`sdk/lib/rtl/res.c`, LGPL-2.1 ou ultérieure) repris dans le chargeur et `WIN32.DLL` | `Co-authored-by: ReactOS <ros-dev@reactos.org>` |
| Wine (Thomas Sandford, Martin von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner, Dmitry Timoshkov) | Ressources PE (`dlls/ntdll/resource.c`) et forwarders d'exports (`dlls/ntdll/loader.c`), LGPL-2.1 ou ultérieure | `Co-authored-by: Wine project <wine-devel@winehq.org>` |
| Ben Hoyt (goawk v1.24.0) | Binaire, source et licence MIT de `resources/freeware/goawk.exe` | `Co-authored-by: Ben Hoyt (goawk) <benhoyt@users.noreply.github.com>` |
| Claude | Toujours ajouté comme co-auteur | `Co-authored-by: Claude <noreply@anthropic.com>` |
| Freebuff | Co-auteur ajouté sur demande de l'étape icône DOOM et audit des icônes (0.1.860) | `Co-authored-by: Freebuff <noreply@freebuff.com>` |

Règle pour tout nouveau lot : si le commit touche du code ou des ressources
issus d'un des auteurs ci-dessus, ajouter son trailer `Co-authored-by` (ceux
dont le code ou les ressources sont réellement touchés), et ajouter toujours
`Co-authored-by: Claude <noreply@anthropic.com>`.

Note : l'historique déjà poussé n'est pas réécrit pour l'instant (le
propriétaire n'a pas répondu sur ce point). Les anciens commits restent tels
quels ; la règle s'applique aux nouveaux commits.

| TinyCalc | Binaire et source `resources/freeware/TinyCalc*` (logiciel libre, auteur non nomme) | `Co-authored-by: TinyCalc <tinycalc@users.noreply.github.com>` |
| Isaac Hronopoulos (TinyNotebook) | Source, licence MIT et binaire reconstruit `resources/freeware/TinyNotebook*` | `Co-authored-by: Isaac Hronopoulos (TinyNotebook) <iSaaacH@users.noreply.github.com>` |
| zuihaodmianhua (Shiyin) | Source, licence MPL-2.0 et binaire reconstruit `resources/freeware/Shiyin*` | `Co-authored-by: zuihaodmianhua (Shiyin) <zuihaodmianhua@users.noreply.github.com>` |
