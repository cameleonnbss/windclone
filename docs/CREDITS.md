# Crédits et licences de WindClone

Ce document recense les auteurs, projets et ressources tierces utilisés par
WindClone, lot par lot. La liste des trailers `Co-authored-by` et des auteurs
est dans `CONTRIBUTORS.md`. Le code original de WindClone est sous licence MIT
(`LICENSE`).

## Lot navigateur 0.1.865 (JS moderne, CSS libcss, glyphes Fluent)

- **Glyphes d'interface** : les 14 pictogrammes 16×16 de la barre d'outils,
  du rail latéral, des onglets et des suggestions du navigateur sont des
  masques alpha rendus depuis `resources/fonts/Segoe Fluent Icons.ttf`
  (police Segoe Fluent Icons, Microsoft, déjà présente pour l'interface
  WindClone ; usage non affilié) par `tools/assets/mkbrowsericons.py`
  (Pillow à la génération seulement) vers `src/browser/render/browser_icons.h`.
- **CSS et JS** : correctifs du transformateur maison `js_modern.h`
  (déclarations mixtes, clés d'objet citées) et du moteur Duktape déjà
  crédité ; ajouts libcss (`@layer`, `:is()/:where()/:not()`, pools) dans
  `browser_libcss_*.inc`, code original WindClone sous MIT. Aucun nouveau
  composant tiers récupéré. Claude et Freebuff sont co-auteurs du commit.
## Lot navigateur 0.1.883 (iframe, canvas 2D, details/summary, HTTP/2)

- Aucun code ou ressource libre tiers n'a ete ajoute pour ce lot : le
  chargement du document enfant `iframe`, l'etat et le clic
  `<details>/<summary>`, le compteur `canvas=N`, le test
  `tools/tests/edge-render3.py` et la justification HTTP/2 sont du code
  original WindClone sous licence MIT. Les briques deja creditiees
  (gumbo-parser, libcss, libparserutils, libwapcaplet, BearSSL, etc.) restent
  inchangees.

## Base Unix 0.1.862 (cinq manques, shell POSIX, rejeu ISO)

- Aucun code ou ressource libre tiers n'a ete ajoute pour ce lot : `nl -b
  pREGEX`, `sed` multi-lignes et blocs `{ ... }`, `grep --exclude`,
  `make $(origin)`, les extensions du shell `src/user/sh.c`, les tests hotes
  et les controles QEMU sont du code original WindClone sous licence MIT.
  Le moteur d'expressions regulieres partage `src/user/uregex.h` existait
  deja dans le depot (aucune nouvelle source externe). Les paquets Ubuntu
  noble (qemu-system-x86, xorriso, nasm, seabios, ipxe-qemu et leurs
  dependances) ont seulement servi d'outils de test locaux dans `/tmp` et ne
  sont ni versionnes ni distribues avec WindClone.

## Étape noyau 0.1.848 (TCP robuste, fuites de sockets, appels chauds)

- Aucun code libre tiers n'a été récupéré pour ce lot : le keep-alive TCP,
  la reprise après ACK partiel / 3 ACK dupliqués / perte de segment, le
  compteur `tcp_buffer_bytes()`, `sockets_release_pid()` appelé à la mort
  d'un processus, les chemins courts asm `SYS_SOCKET`/`SYS_SEND`/`SYS_RECV`
  (`syscall_fast_socket`, `syscall_fast_send`, `syscall_fast_recv`), la copie
  directe des tampons utilisateur sans `sys_bounce`, les copies d'anneau
  `ring_copy_in/out`, les outils `/bin/netfail` et `/bin/netbench`, le test
  hôte `tests/cxx/tcp_test.c` (31 vérifications) et les extensions de
  `tools/tests/net-linux-test.py` sont du code original WindClone sous
  licence MIT. Claude est crédité comme co-auteur du commit.

## README, bannière et image de partage (0.1.809)

- **Logo Windows 11** : `docs/windows-logo.svg`, repris tel quel de
  `Windows_logo_-_2021.svg` sur Wikimedia Commons
  (https://upload.wikimedia.org/wikipedia/commons/8/87/Windows_logo_-_2021.svg).
  Quatre carrés bleus `#0078d4`, géométrie simple du domaine public ; le logo
  et le nom Windows sont des marques de Microsoft, utilisées ici comme
  référence visuelle dans un projet amateur non affilié ni approuvé par
  Microsoft. Le logo remplace l'ancien médaillon « W » dessiné à la main dans
  `docs/banner-light.svg`, `docs/banner-dark.svg`, `docs/social-preview.svg` et
  `docs/social-preview.png`. Le générateur est `tools/ci/readme-assets.py`.
- **Police des titres** : Crimson Text (The Crimson Text Project Authors,
  Sebastian Kosch / Google Fonts, SIL OFL 1.1,
  `resources/fonts/CRIMSONTEXT-OFL.txt`), fichiers `CrimsonText-Bold.ttf` et
  `CrimsonText-Italic.ttf` déjà présents dans `resources/fonts/`. Elle est
  intégrée en base64 dans les bannières, l'image de partage et les SVG du
  README, et reste la police serif du moteur du navigateur et des thèmes UI
  concernés (`tools/build/mkinitrd.sh`).
- **Police des libellés** : Selawik (Microsoft, SIL OFL 1.1,
  `resources/fonts/SELAWIK-LICENSE.txt`), fichier `resources/fonts/selawk.ttf`
  déjà utilisé par l'interface et le navigateur, intégré de la même façon dans
  les bannières, l'image de partage et les graphiques d'activité.
- **Captures README** : `docs/screenshots/*-0.1.809.png`, copies d'écran réelles
  de QEMU (1024×768, entrée PS/2) sur l'ISO 0.1.809, produites par
  `tools/shots/readme-shots.py` ; le harnais TinyNotebook.exe s'appuie sur le
  logiciel libre TinyNotebook (Isaac Hronopoulos, MIT, déjà crédité pour
  0.1.782).
- **Mise à jour** : `make readme-captures` enchaîne les captures puis
  `tools/ci/update-readme.py`, avec la date et la version de `version.h`.

## Lot noyau 0.1.813

- Aucun code libre tiers n'a ete recupere pour ce lot : le refus des doublons
  de module (`module_name_loaded`, `module_selftest` a 30 cycles, 5 ELF
  malformes dont un pointeur `.wcm_meta` hors bornes et compteurs tas
  avant/apres), `/bin/cycle30`, `/bin/wakebench`, le scenario QEMU
  `waketest`, les compteurs de latence de reveil et `wake_boost`
  (`include/proc.h`, `sched/proc.c`, `kernel/perf.c`), le report de la liste
  initrd et de la calibration apres la premiere frame (`init/kernel.c`), le
  correctif `ENV_MAX 64` de `src/user/env.c` et son test `env_many`, les
  scenarios QEMU `cycle30`/`modtest`/`waketest`, les chemins courts asm
  `SYS_SCHED_YIELD`, `SYS_WRITE` et `SYS_READ` (`stubs.asm`,
  `syscall_fast_write`, `syscall_fast_read`, garde `wc_yield_other_ready`),
  le cache incremental des journaux et l'attente sur les frames `doom: pos`
  des harnais `wincraft-test.py`/`doom-test.py`, les corrections des harnais
  `test-pe.py` (lancement Explorer asynchrone) et `doom-test.py`
  (interrupteurs utilises en noclip contre le recul des degats), ainsi que
  les tests et les sections `docs/kernel/KERNEL_PERF.md` et
  `docs/kernel/KERNEL_STRUCTURE.md` sont du code original WindClone sous
  licence MIT. Claude est credite comme co-auteur du commit.

## Lot noyau 0.1.799

- Aucun code libre tiers n'a ete recupere pour ce lot : `module_unload`,
  `module_selftest`, le module de test `wctest.c`, le generateur de fixtures
  malformees `mkwcm-bad.py`, `/bin/procstress`, le chemin court asm
  `SYS_GETPPID` et les scenarios QEMU `modtest`/`procstress` sont du code
  original WindClone sous licence MIT. Claude est credite comme co-auteur du
  commit.

## Lot noyau 0.1.784 -> 0.1.787

- Aucun code libre tiers n'a ete recupere pour ce lot : chemins courts asm,
  copy-on-write (`PTE_COW`, table de references), garde anti-famine, tests
  `cowtest`/`fault ro`, scenarios QEMU `kstability`/`starvguard` et la section
  `docs/kernel/KERNEL_PERF.md` sont du code original WindClone sous licence
  MIT. Claude est credite comme co-auteur des commits.

## Lot Windows 11 0.1.661 (issue #102)

- Aucune nouvelle ressource tierce n'a ete telechargee pour ce lot. Le flou pleine surface, la bascule de panneau, l'interrupteur cookies et le scenario QEMU `w11fid2` sont du code original WindClone sous licence MIT.
- Les icones, polices et fonds d'ecran existants restent ceux deja credites plus haut ; aucune ressource proprietaire Microsoft ni aucun fichier Mojang n'a ete ajoute.
- Les captures `captures/w11-661-*.png` sont des copies d'ecran reelles de QEMU sur l'ISO WindClone 0.1.661, ecrites en PNG par `_shot_png`.

## Lot jeux et compatibilite .exe 0.1.662 (issue #103)

- **fzf 0.60.3** (junegunn/fzf, Go, licence MIT, `resources/freeware/fzf-LICENSE.txt`,
  source `resources/freeware/fzf-v0.60.3-source.tar.gz`, https://github.com/junegunn/fzf) :
  binaire libre `resources/freeware/fzf.exe`, sha256 `6a65d688df05d3c2cbd87097648ac16a71b5b3f57dee7f78483f62a669fe56ec`.
- **shfmt v3.7.0** (mvdan/sh, Go, licence BSD-3-Clause, `resources/freeware/shfmt-LICENSE.txt`,
- **goawk v1.24.0** — Ben Hoyt, licence MIT, <https://github.com/benhoyt/goawk/releases/tag/v1.24.0> (`goawk_v1.24.0_windows_amd64.zip`), binaire `resources/freeware/goawk.exe`, sha256 `7c8cd8f795ed2d187ae206f4d8b0b93374440344f803e1cfa857d2717c51a29d`. Source `resources/freeware/goawk-v1.24.0-source.tar.gz` (<https://codeload.github.com/benhoyt/goawk/tar.gz/refs/tags/v1.24.0>), licence `resources/freeware/goawk-LICENSE.txt`, script `resources/freeware/goawk-test.awk`. Interpréteur AWK écrit en Go 1.20.6 ; `perun /apps/goawk.exe -f /apps/goawk-test.awk` affiche `42` et sort avec le code 0 depuis 0.1.769 (voir `docs/system/WIN32.md`).
  source `resources/freeware/shfmt-v3.7.0-source.tar.gz`, https://github.com/mvdan/sh) :
  binaire libre `resources/freeware/shfmt.exe`, sha256 `2807b4af91fbbd961b68716de06c044f1b4f897457fc89fba216e5e2e351c64f`.
- **jq 1.7.1** (jqlang/jq, C, licence MIT, `resources/freeware/jq-LICENSE.txt`,
  source `resources/freeware/jq-1.7.1-source.tar.gz`, https://github.com/jqlang/jq) :
  binaire libre `resources/freeware/jq.exe`, sha256 `7451fbbf37feffb9bf262bd97c54f0da558c63f0748e64152dd87b0a07b6d6ab`.
- **Snake** (Anames-dex/Snake-Made-in-Assembly, assembleur x86-64 NASM, licence MIT,
  `resources/freeware/snake-LICENSE.txt`, source `resources/freeware/snake.asm`,
  https://github.com/Anames-dex/Snake-Made-in-Assembly) : compile localement avec nasm et
  mingw-w64 (`-nostdlib -mwindows -Wl,--image-base,0x40000000 -lkernel32 -luser32 -lgdi32 -e main`),
  source sha256 `0455014466aefc5658f315bfb6b01635ed163c91ae6ec2b514e5dc414a2d3024`,
  binaire libre `resources/freeware/snake.exe` (24664 octets), sha256
  `0c650dfb10faa0129ab66c80838357c526190337c60365651798cbe2871a0c09`.
- UCRT, maths SSE, GDI/user32 et messages Win32 ajoutes sont du code original WindClone
  sous licence MIT. Aucun code Windows proprietaire et aucun fichier Mojang n'a ete ajoute.
- Captures `captures/freeware-fzf-01.png`, `captures/freeware-shfmt-01.png`,
  `captures/freeware-jq-01.png`, `captures/freeware-snake-01.png`,
  `captures/freeware-snake-02.png`, `captures/doom-lot4.png` : copies d'ecran reelles
  de QEMU sur l'ISO WindClone 0.1.662, ecrites en PNG par `_shot_png`.

## Lot 14 — cmd.exe/batch (0.1.663)

- Aucun nouveau code tiers n'a été importé pour ce lot : `ping` (DNS/options),
  `curl` (redirections, reprise, verbes, HTTPS), `tar -z` (gzip),
  `assoc`/`ftype` dynamiques, `shift /n` et `setlocal` sont du code original
  WindClone sous licence MIT.
- `tar -z` réutilise le moteur gzip existant : **miniz 3.0.2** (MIT,
  `vendor/miniz/`, adapté sans libc dans `src/user/miniz_wc.c`, en-tête gzip
  dans `src/user/gzip_core.h`), déjà crédité pour `/bin/gzip` depuis 0.1.648.
- HTTPS réel utilise **BearSSL** déjà présent dans le noyau, avec la table de
  racines existante ; aucune racine ni code propriétaire ajouté.
- Captures `captures/cmd-lot14a.png` à `captures/cmd-lot14e.png` : copies
  d'écran réelles de QEMU sur l'ISO WindClone 0.1.663.

## Lot WinCraft 0.1.666 (issue #105) — textures 64x64, MSAA logiciel, tri de profondeur

- **Textures 64x64 des blocs naturels** : cartes de couleur 1K de materiaux
  **ambientCG** (https://ambientcg.com), licence **CC0 1.0 Universal**
  (`resources/games/wincraft/LICENCE-ambientCG.txt`). Materiaux utilises
  (https://ambientcg.com/get?file=<AssetId>_1K-JPG.zip) : Grass001 (herbe,
  cote herbe), Ground037 (terre), Rock030 (pierre, gres), PavingStones138
  (cobblestone, cobblestone moussu), Ground054 (sable, gres du dessus),
  Gravel041 (gravier), Bark016/Bark014/Bark012 (chene, bouleau, sapin et
  acacia), Planks040 (planches), Bricks105 (briques), Snow010A (neige),
  Ice003 (glace), Fabric087 (laine blanche). `tools/assets/mkwchires.py`
  telecharge ces materiaux, les reduit a 64x64 (Lanczos), equilibre les
  couleurs sur la palette WinCraft et ecrit `resources/games/wincraft/hires/*.png`
  (provenance complete dans `hires/SOURCES.txt`). Rien n'est redessine.
- **Autres blocs (minerais, etabli, four, coffre, TNT, citrouille, portes,
  feuillages, eau, lave...)** : versions 64x64 des tuiles 16x16 du pack
  **Rosources** (Richie Bendall, CC0 1.0, deja credite depuis 0.1.621,
  `resources/games/wincraft/LICENCE-Rosources.txt`) : agrandissement
  bicubique 4x + grain de luminance issu des cartes CC0 ambientCG, puis
  tableaux C `wctex_tiles`/`wctex_water`/`wctex_lava` par
  `tools/assets/mkwctex.py`. La torche et les icones d'objets restent 16x16.
- Aucun fichier Mojang ni aucune texture proprietaire n'a ete ajoute.
- Captures `captures/wincraft-62-aa-avant-fxaa.png` (cochon derriere la vache,
  filtre d'arete), `captures/wincraft-63-aa-apres-ssaa2x.png` (meme scene,
  SSAA 2x), `captures/wincraft-64-vache-textures-64x64.png` (vache a 2 blocs,
  64x64) et journal `captures/wincraft-0.1.666-qemu.log` : copies d'ecran et
  journal reels de QEMU sur l'ISO WindClone 0.1.666 (`wincraft-fidelite-shots.py`).

## Lot jeux et compatibilite .exe 0.1.768 (issue #205)

- **Snake QR** (Sacode / https://github.com/EimaMei/snake-qr, C99 Win32/GDI,
  licence **MIT**) : code original Copyright (c) 2020 MattKC, fork Sacode
  Copyright (c) 2023 Sacode ; source `resources/freeware/snakeqr/snake.c`
  (10082 octets, sha256
  `5be58c4b93cb5910291ab18f1e608a14362201b463b77bd104219beb3806251d`),
  licence `resources/freeware/snakeqr/LICENSE`, demarrage
  `resources/freeware/snakeqr/crt.c` (MIT, WindClone, avec un pointeur absolu
  `snakeqr_tag` pour forcer une relocation DIR64). Compile avec mingw-w64
  contre `WIN32.dll` WindClone (`-include stdint.h -Du64=uint64_t -nostdlib
  -Wl,--subsystem,windows -Wl,-e,mainCRTStartup -Wl,--enable-reloc-section`).
  Binaire libre `resources/freeware/snakeqr.exe` (13935 octets, sha256
  `8678f93275704ed1d04014239a09db885705703434e70a4e7bdd1ab9cca82243`),
  lance et joue pour de vrai dans QEMU (`/apps/snakeqr.exe`).
- Le reste du lot (mapping fichier et offset, APIs Win32 491..501 (plus GetFileAttributesExA 485 et GetFullPathNameA 487 partagees avec le lot 0.769), GDI hors
  ecran, pompage du compositeur dans `GetMessageA`, test section 11 de
  `test-pe.py` (sections 12 et 13 ajoutees par le lot 0.769), `tools/tests/snakeqr-test.py`) est du code original WindClone
  sous licence MIT. Aucun code Microsoft ni aucun asset Windows n'a ete ajoute.
- Captures `captures/freeware-snakeqr-01.png` et
  `captures/freeware-snakeqr-02.png` : copies d'ecran reelles de QEMU sur
  l'ISO WindClone 0.1.772.

## Lot jeux et compatibilite .exe 0.1.685 (issue #139)

- **CPong** (BadAcronym/CPong, C99 Win32/GDI, licence **GPL-3.0**,
  https://github.com/BadAcronym/CPong) : source `resources/freeware/pong/main.c`
  et `main.h` (sha256 main.c `8ea0040c203daaaecd56abf3ab142aa5553716fab738135b8a6d0d7ad1524172`),
  licence `resources/freeware/pong/LICENSE`, en-tetes de compatibilite
  `Windows.h`/`Xinput.h`, `crt.c` (MIT, WindClone). Seule modification du code
  du jeu : `XInputGetState_Stub` retourne 1167 (`ERROR_DEVICE_NOT_CONNECTED`).
  Binaire libre `resources/freeware/pong.exe` (19274 octets, sha256
  `7ffc8cf9b5e4728a7d027a02f54604da93e36505d3d48434e3991e5d034d0970`),
  compile avec mingw-w64 contre `WIN32.dll` WindClone.
- **zlib 1.3.1** (Jean-loup Gailly et Mark Adler, licence **zlib**,
  https://zlib.net / https://github.com/madler/zlib) : source complete
  `resources/freeware/zlib-1.3.1-source.tar.gz` (sha256
  `17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c`),
  licence `resources/freeware/zlib-LICENSE.txt`, utilitaire
  `test/minigzip.c` + `minigzip-crt.c` (MIT, WindClone). Binaire libre
  `resources/freeware/minigzip.exe` (79232 octets, sha256
  `12d133267f337ed5200b49f1e75d12c3e46baf43a840f00b36049525e90e3727`).
- Captures `captures/freeware-jq-03.png` a `freeware-jq-05.png`,
  `captures/freeware-pong-01.png` a `freeware-pong-03.png`,
  `captures/freeware-minigzip-01.png` a `freeware-minigzip-03.png` : copies
  d'ecran reelles de QEMU sur l'ISO WindClone 0.1.685.

## Lot Windows 11 0.1.682 (issue #137)

- Aucune nouvelle ressource tierce n'a ete telechargee pour ce lot ; le code ajoute (echantillonnage Mica local, separateur redimensionnable, ecriture BMP de Camera, scenarios QEMU) est du code original WindClone sous licence MIT.
- Les icones, polices et fonds d'ecran existants restent ceux deja credites dans ce fichier ; aucune ressource proprietaire Microsoft ni aucun fichier Mojang n'a ete ajoute.
- Les captures `captures/w11-682-*.png` sont des copies d'ecran reelles de QEMU sur l'ISO WindClone 0.1.682, converties en PNG sans perte depuis les screendumps.
## Lot navigateur 0.1.683 (vrai navigateur type Edge)

- Aucune nouvelle bibliotheque ni ressource tierce n'a ete ajoutee pour ce
  lot : le moteur de mise en page, les formulaires, le defilement et les
  tests sont du code original WindClone sous licence MIT.
- Les bibliotheques deja creditees plus haut restent seules utilisees :
  libcss/libwapcaplet/libparserutils (MIT, NetSurf), gumbo-parser (Apache
  2.0), Duktape (MIT), BearSSL (MIT), Monocypher (BSD-2-Clause/CC0).
- Les captures `captures/edge-v2-*.png` sont des copies d'ecran reelles de
  QEMU sur l'ISO WindClone 0.1.683 (`tools/tests/edge-v2.py` et
  `tools/tests/edge-v2-real.py`) ; aucune ressource proprietaire ni
  contournement de DRM n'a ete utilise.
## Lot cmd.exe 0.1.690 (issue #129) — curl, batch, redirections, sous-programmes

- Aucun nouveau code tiers : `curl` etendu reutilise `src/kernel/net/http.c`,
  `src/kernel/net/tls.c` et BearSSL (MIT, deja credite) ; `tar -z` reutilise
  miniz 3.0.2 (MIT, deja credite) via `src/user/gzip_core.h` ; `findstr /r`,
  `set /a` etendu, `more` synchrone et les corrections batch sont dans
  `src/kernel/ui/desktop/shell.c` (MIT, WindClone).
- Captures `captures/cmd-lot15a.png` a `captures/cmd-lot15e.png` : copies
  d'ecran reelles de QEMU sur l'ISO WindClone 0.1.690.

## Lot Windows 11 0.1.692 (lot 0.1.684, issue #143)

- Aucune nouvelle ressource tierce n'a ete telechargee ni ajoutee pour ce lot. Le flou gaussien separable, la parallaxe Mica, la recherche et le formulaire Contacts, le message Camera et les scenarios QEMU sont du code original WindClone sous licence MIT.
- Les noyaux gaussiens 16 bits sont generes par formule mathematique (exponentielle) et integres au code source ; aucune bibliotheque externe de traitement d'image n'a ete ajoutee.
- Les captures `captures/w11-684-*.png` sont des copies d'ecran reelles de QEMU 1024x768 sur l'ISO WindClone 0.1.692, converties en PNG sans perte depuis les screendumps.
## Lot cmd.exe 0.1.693 (issue #142) — findstr /r, more, set /a 32 bits, curl envoi/-k

- Aucun nouveau code tiers : le moteur d'expressions régulières de `findstr`,
  l'évaluateur `set /a` 32 bits, la pagination de `more`, les options `curl`
  (`-T`, `-C N`, `-m`, `-k`) et le vtable d'acceptation TLS sont du code
  original WindClone sous licence MIT (`src/kernel/ui/desktop/shell_findstr16.inc`,
  `src/kernel/ui/desktop/shell_seta16.inc`, `src/kernel/ui/desktop/shell.c`,
  `src/kernel/net/tls.c`). BearSSL (MIT, déjà crédité) reste le moteur TLS.
- Captures `captures/cmd-lot16a.png` à `captures/cmd-lot16e.png` : copies
  d'écran réelles de QEMU sur l'ISO WindClone 0.1.693.
## Lot WinCraft 0.1.696 — dalles, escaliers, lit, portes en quatre essences, seaux d'eau et de lave

- **Aucun fichier tiers nouveau.** Les sons du lot sont ceux des banques
  **CC0 1.0** d'OpenGameArt deja creditees plus haut et deja listes dans
  `resources/games/wincraft/NOTICE.md` : `place` et `break` (lot 0.1.621,
  « 100 CC0 SFX #2 »), `door_open` (« 100 CC0 metal and wood SFX ») et
  `door_close` (« 100 CC0 SFX ») pour les portes des quatre essences,
  `splash` (`sfx100v2_footstep_wet_03.ogg`, « 100 CC0 SFX #2 ») pour la
  prise et la pose d'un seau (eau ou lave).
- **Textures derivees a l'execution** (rien de redessine a la main, aucun
  telechargement) : planches et portes de bouleau, sapin et acacia =
  `tex_tint()` sur les tuiles CC0 Rosources / ambientCG existantes ; lit =
  laine blanche ambientCG (Fabric087, CC0) teintee ; icones des trois seaux
  = dessin 16x16 de `gen_bucket_icon()` dans WinCraft (`wincraft.c`).

## Lot base Unix 0.1.703 (issue #154)

- **Aucun fichier tiers nouveau.** Le code cron/at, jobs, pkg, comptes et
  permissions est du code original WindClone sous licence MIT ; les captures
  `captures/unix-*-0.1.703.png` sont des copies d'écran réelles de QEMU sur
  l'ISO WindClone 0.1.703.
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
| Icônes d'objets et de blocs | Générées par programme dans `wincraft.c` | MIT |
| Bruitages : casser, poser, dégât, explosion, fabrication, clic, mobs (9 types), manger, flèche, ouverture et fermeture de porte et de coffre, pas par matière (herbe, pierre, sable, gravier, bois, neige, laine, planches, briques, verre, terre) | Banques libres **OpenGameArt CC0 1.0** de rubberduck (« 100 CC0 SFX », « 100 CC0 SFX #2 », « 75 CC0 breaking / falling / hit sfx », « 100 CC0 metal and wood SFX », « 80 CC0 RPG SFX ») ; fichiers `.ogg` d'origine dans `resources/games/wincraft/sounds/`, convertis en PCM 8 bits 8 000 Hz par `tools/assets/mkwcsfx.py` (`wcsfx_data.h`) ; correspondance fichier par fichier dans `resources/games/wincraft/NOTICE.md` | CC0 1.0 |
| Police pixel de l'interface (`src/kernel/ui/games/wcfont.c`), texte des menus, du HUD et de l'inventaire | Glyphes 8 px de `resources/fonts/Minecraft.otf`, rendition libre de la police pixel de Minecraft par Idrees Hassan (https://github.com/IdreesInc/Minecraft-Font), rastérisés sans anticrénelage par `tools/assets/mkwcfont.py` | SIL OFL 1.1 (`resources/fonts/MINECRAFT-FONT-OFL.txt`) |
| Son d'éclaboussure `splash` (entrée dans l'eau, 0.1.640) | Réutilise `sfx100v2_footstep_wet_03.ogg` de la banque **100 CC0 SFX #2** de rubberduck (OpenGameArt, CC0 1.0, https://opengameart.org/content/100-cc0-sfx-2), déjà présente dans `resources/games/wincraft/sounds/` ; converti par `tools/assets/mkwcsfx.py` (`wcsfx_splash` dans `wcsfx_data.h`) | CC0 1.0 |
| Ambiance de fond (grillons, boucle de 8 s, PCM 8 bits 8 000 Hz) | Enregistrement libre **Crickets Ambient Noise - loopable** de wolfgang (OpenGameArt, https://opengameart.org/content/crickets-ambient-noise-loopable), `resources/games/wincraft/sounds/crickets_1.mp3`, bouclé par `tools/assets/mkwcsfx.py` (`wcmusic_data` dans `wcsfx_data.h`) | CC0 1.0 |
| Icône d'application dans le menu Démarrer et sur le bureau (`WC_ICON_WINCRAFT_APP`) | Bloc de terre herbe isométrique projeté depuis les deux vraies textures 64×64 du jeu, `resources/games/wincraft/hires/grass_top.png` et `grass_side.png` (**ambientCG Grass001** et **Ground037**, https://ambientcg.com, CC0 1.0), copiées dans `resources/icons/free/wincraft/sources/` ; géométrie du cube de `wincraft.c` (faces haut/gauche/droite, ombrage 256/224/160), sur-échantillonnage 4× (2× pour 256 px) + LANCZOS dans `tools/assets/mkfreeicons.py`, ICO multi-tailles `resources/icons/free/wincraft/wincraft.ico` puis tableau noyau par `tools/assets/mkicons.py` | CC0 1.0 (`LICENCE-ambientCG.txt`, `SOURCES.md` dans le dossier) |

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
| Données de jeu (`resources/games/freedoom1.wad`, 28 Mo, phases 1) — y compris les musiques des niveaux et du titre (lumps `d_*`, fichiers MIDI, lus par `vendor/doom/i_wcsound.c`) | Projet Freedoom 0.13.0, https://freedoom.github.io | BSD modifiée (licence du projet Freedoom ; voir https://github.com/freedoom/freedoom/blob/master/COPYING.adoc) |
| Portage WindClone (`src/kernel/ui/games/doom_wc.c` : clavier, trame, temps ; `src/kernel/ui/games/doom_libc.c` : stdio sur l'initrd, malloc sur le tas noyau, printf série ; `vendor/doom/i_wcsound.c` : mélangeur DMX 8 voix vers le SB16 du noyau) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Intégration au bureau (`src/kernel/ui/desktop/desktop.c`, `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/shell.c` : fenêtre, icône, menu Démarrer, commande `doom`) | Équipe WindClone | MIT |
| Icône d'application (`WC_ICON_DOOM_APP`) | **Vraie icône libre du jeu**, celle du projet **Chocolate Doom** : `doom.svg` du dépôt https://github.com/chocolate-doom/icon (commit `914d509208f005e1cca926e8b3aecb3a72fedeb9`, 2022-06-16), artwork de **Helena Peic Tukuljac (@Hella)** (chocolate-doom/chocolate-doom#1020, 2019), dépôt maintenu par **Simon Howard (@fragglet)** ; source `resources/icons/free/doom/sources/doom.svg` (original inchangé, SVG carré 64×64), `doom.png` (256×256) et `doom.ico` (16 à 256 px) générés par `tools/assets/mkfreeicons.py`, tableau noyau par `tools/assets/mkicons.py` ; aucune ressource de jeu id Software | GPL-2.0 (`resources/icons/free/doom/LICENSE-GPL-2.0.txt`, copie du `COPYING` du dépôt) ; « DOOM » est une marque de son titulaire, utilisée seulement pour désigner le jeu |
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
ressource externe. Icônes libres : `WC_ICON_TETRIS_APP` = blocs tombants
Fluent UI System Icons (`assets/Tetris App/SVG/ic_fluent_tetris_app_48_filled.svg`,
MIT, Microsoft, commit `acc9fdaa5aa29883ff9acf9b5c944c18d2eb7331`, rempli en bleu
d'accent `#0078D4` pour la barre sombre ; l'original est `#212121`),
`WC_ICON_SOLITAIRE_APP` = vraie icône Windows `solitaire.ico` du pack
HaydenReeve/WindowsIcons (artwork Microsoft). Le tout converti en ICO par
`tools/assets/mkfreeicons.py` (Tetris) et généré en tableaux noyau par
`tools/assets/mkicons.py`. Voir `docs/games/TETRIS.md` et
`docs/games/SOLITAIRE.md`.

## Icônes d'applications et de jeux

Toutes les icônes d'applications et de jeux de WindClone sont désormais des
fichiers d'icônes réels, crédités ci-dessous ; aucune n'est laissée en glyphe
Segoe Fluent de remplacement. Le détail avant/après est dans `docs/ICONES.md` et
`ICONS.md`.

| Icône | Source | Licence |
| --- | --- | --- |
| Applications du pack Windows (`WC_ICON_CALC_APP`, `WC_ICON_NOTEPAD`, `WC_ICON_BROWSER`, `WC_ICON_PHOTOS`, `WC_ICON_STORE`, `WC_ICON_CALENDAR`, `WC_ICON_TERMINAL`, `WC_ICON_SETTINGS`, `WC_ICON_EXPLORER`, `WC_ICON_PAINT_APP`, `WC_ICON_SNIP_APP`, `WC_ICON_CAMERA`, `WC_ICON_SOLITAIRE_APP`, `WC_ICON_CONTACTS`, `WC_ICON_PHONE`, `WC_ICON_TODO`) | ICO du pack HaydenReeve/WindowsIcons, `resources/icons/windows/` : calculator, notepad, edge, photos, store, calendar, terminal, settings, explorer, paint, snippingtool, camera, solitaire, people, yourphone, tasks | Artwork Microsoft, voir `resources/icons/NOTICE.md` |
| WinCraft (`WC_ICON_WINCRAFT_APP`) | Bloc de terre herbe isométrique projeté depuis les textures 64×64 CC0 du jeu, `resources/icons/free/wincraft/` : **ambientCG Grass001 + Ground037** (https://ambientcg.com, copies dans `resources/games/wincraft/hires/` et `resources/icons/free/wincraft/sources/`) | CC0 1.0 Universal (`LICENCE-ambientCG.txt`, `SOURCES.md`) |
| Visionneuse PDF (`WC_ICON_PDF_APP`) | Fluent UI System Icons (Microsoft), `resources/icons/free/fluentui/` : `assets/Document PDF/SVG/ic_fluent_document_pdf_32_filled.svg` (https://github.com/microsoft/fluentui-system-icons, commit `acc9fdaa`), rempli en bleu d'accent `#0078D4` | MIT (copyright 2020 Microsoft Corporation) |
| DOOM (`WC_ICON_DOOM_APP`) | Icône libre **Chocolate Doom**, `resources/icons/free/doom/` : `doom.svg` du dépôt https://github.com/chocolate-doom/icon (commit `914d5092`), artwork de Helena Peic Tukuljac (@Hella), dépôt maintenu par Simon Howard (@fragglet) ; `doom.png` et `doom.ico` | GPL-2.0 (`LICENSE-GPL-2.0.txt`) ; marque DOOM signalée (voir « DOOM » ci-dessus et `SOURCES.md`) |
| Tetris (`WC_ICON_TETRIS_APP`) | Fluent UI System Icons (Microsoft), `resources/icons/free/fluentui/` : blocs tombants `assets/Tetris App/SVG/ic_fluent_tetris_app_48_filled.svg` (https://github.com/microsoft/fluentui-system-icons, commit `acc9fdaa`), remplis en bleu d'accent `#0078D4` pour rester lisibles sur la barre sombre | MIT (copyright 2020 Microsoft Corporation) |

Les glyphes Segoe Fluent restants dans `ICONS.md` sont des symboles de coque
(zone de notification, boutons de fenêtre, chevrons, flèches, menu Démarrer),
pas des icônes d'application ou de jeu.

## Applications Windows 11 (Photos, Calculatrice, Paint, Paramètres)

Code et interfaces écrits pour ce dépôt (MIT) : `src/kernel/ui/apps/photowin.c`,
`calcwin.c`, `paint.c` et `src/kernel/ui/desktop/settings.c`. Aucune icône
nouvelle n'a été créée : ces quatre applications réutilisent les icônes
réelles déjà listées dans le tableau ci-dessus — `WC_ICON_PHOTOS`,
`WC_ICON_CALC_APP` et `WC_ICON_SETTINGS` (pack Windows
HaydenReeve/WindowsIcons, artwork Microsoft) et `WC_ICON_PAINT_APP`
(vraie icône Windows `paint.ico` du même pack HaydenReeve/WindowsIcons,
artwork Microsoft). Le pack Windows est désormais committé au complet : les
521 ICO de HaydenReeve/WindowsIcons, dont 63 sont utilisés par WindClone
(artwork Microsoft) ; `tetris.ico` et `pdf.ico` sont des icônes Fluent UI
System Icons (Microsoft, MIT), `wincraft.ico` est le bloc de terre herbe
projeté depuis les textures CC0 ambientCG de WinCraft, et `doom.ico` l'icône
libre Chocolate Doom (GPL-2.0, artwork de Helena Peic Tukuljac / @Hella,
dépôt maintenu par Simon Howard). Détail des fonctions et des preuves dans
`docs/apps/APPS-AUDIT.md` et `docs/ICONES.md`.

## Lot icônes et applis 0.1.805

Revue complète des icônes listées dans `docs/ICONS.md` et `docs/ICONES.md` :
les applis qui réutilisaient une icône de fichier ou un glyphe de remplacement
reçoivent leur vraie icône Windows du pack HaydenReeve/WindowsIcons (artwork
Microsoft, 521 ICO committés, 63 utilisés) : Météo (`applications/weather.ico`),
Magnétophone (`applications/voice.ico`), Lecteur multimédia
(`applications/groove2.ico`), Lecteur vidéo (`applications/movies.ico`),
Gestionnaire des tâches (`applications/taskmanager.ico`), Observateur
d'événements (`files/history.ico`), WordPad
(`files/office/worddocument.ico`), Panneau de configuration
(`applications/controlpanel.ico`), Éditeur de registre
(`emblems/admintools.ico`), Gestionnaire de périphériques
(`devices/computerchip.ico`), Bloc-notes autocollants
(`applications/stickynotes.ico`), Installateur WindClone
(`applications/package.ico`), dossiers Musique et Vidéos
(`folders/music.ico`, `folders/videos.ico`). La Visionneuse PDF utilise
l'icône libre Fluent UI Document PDF (MIT, `resources/icons/free/fluentui/`) et
WinCraft son bloc de terre herbe CC0 (ambientCG, `resources/icons/free/wincraft/`).
Aucune icône n'est dessinée à la main ; les crédits complets sont dans
`docs/ICONES.md` et `resources/icons/NOTICE.md`.

## Étape vraie icône Doom libre (0.1.820)

L'icône de DOOM passe du favicon du projet Freedoom au **vrai logo DOOM**
libre de Wikimedia Commons : `Doom – Game's logo.svg`
(https://commons.wikimedia.org/wiki/File:Doom_%E2%80%93_Game%E2%80%99s_logo.svg,
auteurs id Software et Bethesda Softworks, LLC, téléversé le 2016-05-07),
classé **domaine public** (`PD-textlogo`) par Commons et signalé comme **marque
déposée**. Le Wordmark est committé dans `resources/icons/free/doom/` :
`sources/doom_logo.svg` (tracé d'origine inchangé, remplissage `#E03A3E`),
`doom_logo.png` (PNG 256×256) et `doom.ico` (16, 24, 32, 48, 64 et 256 px).
Le wordmark large est centré sur un carré transparent à chaque taille par
`tools/assets/mkfreeicons.py` ; `tools/assets/mkicons.py` régénère le tableau
noyau et `docs/ICONS.md`. L'ancien dossier `resources/icons/free/freedoom/`
(favicon Freedoom) est supprimé ; le WAD `resources/games/freedoom1.wad` reste
sous licence Freedoom BSD 3-Clause modifiée. Ce wordmark est remplacé en
0.1.860 par l'icône libre Chocolate Doom (section suivante).

## Étape icône DOOM libre et audit des 89 icônes (0.1.860)

L'icône de DOOM passe du wordmark de Wikimedia Commons (`PD-textlogo`, marque
déposée) à la **vraie icône libre du jeu**, celle du projet Chocolate Doom :
`doom.svg` du dépôt https://github.com/chocolate-doom/icon (commit
`914d509208f005e1cca926e8b3aecb3a72fedeb9`, 2022-06-16, Simon Howard, « Resize
to 64x64, add to README. »). L'artwork est de **Helena Peic Tukuljac
(@Hella)**, publié sur chocolate-doom/chocolate-doom#1020 (2019) ; le dépôt
est maintenu par **Simon Howard (@fragglet)**. Licence **GPL-2.0** (le
`COPYING` du dépôt est copié en `LICENSE-GPL-2.0.txt`), la même que le moteur
doomgeneric déjà embarqué. « DOOM » reste une marque de son titulaire ;
WindClone n'est ni affilié ni approuvé par id Software.

Fichiers committés dans `resources/icons/free/doom/` : `sources/doom.svg`
(original inchangé, sha256 `56f659f56184ab83ebfa2047438d16ed90ea893d37c45337f11d504e4eaa4eeb`),
`LICENSE-GPL-2.0.txt`, `SOURCES.md`, `doom.ico` (16, 24, 32, 48, 64 et 256 px)
et `doom.png` (256×256). Chaque trame est rendue du SVG à sa taille exacte par
resvg (`tools/assets/mkfreeicons.py`), sans rééchantillonnage ni pixel peint à
la main. `tools/assets/mkicons.py` régénère `icons_data.c`, `icons.h` et
`docs/ICONS.md`. L'icône apparaît sur le **bureau**, dans le **menu
Démarrer**, dans le **Store** et dans la barre des tâches via
`WC_ICON_DOOM_APP`. L'ancien wordmark de Wikimedia Commons
(`sources/doom_logo.svg`, `doom_logo.png`, `LICENSE-PUBLIC-DOMAIN.txt`) est
supprimé. Crédits et co-auteurs du commit : Helena Peic Tukuljac (@Hella),
Simon Howard (@fragglet), Claude et Freebuff.

Audit des 89 icônes de `docs/ICONS.md` (0.1.860) : les 89 identifiants et les
445 tableaux 16/24/32/48/64 px existent, chaque source ICO existe et se
décode, chaque description correspond à l'image et à l'application ; voir le
détail dans `docs/ICONES.md`. Corrections : wordmark DOOM remplacé par l'icône
Chocolate Doom ; `docs/ICONS.md` régénéré (numéros de ligne des 345 appels) ;
note sur `applications/tasks.ico` et `applications/package.ico` (pas de trame
native 24 ni 64 px, trame 256 px aplatie sur fond opaque, donc 24 px dérivé de
32 px et 64 px dérivé de 48 px) ; `tools/ci/check-icons.py` vérifie en plus que
la colonne « Source file » et la colonne « Sizes » de `docs/ICONS.md`
correspondent au générateur.

## Ressources libres du bureau

Les polices, icônes et contenus de jeu tiers sont regroupés dans `resources/` :

| Dossier | Contenu | Origine | Licence |
| --- | --- | --- | --- |
| `resources/fonts/` | `selawk.ttf` (police d'interface, sans), `CrimsonText-Regular.ttf`, `CrimsonText-Bold.ttf`, `CrimsonText-Italic.ttf` (serif), `JetBrainsMono-Regular.ttf` (mono), `DejaVuSansMono.ttf`, `Minecraft.otf`, `Segoe Fluent Icons.ttf` | Selawik (Microsoft), Crimson Text (Sebastian Kosch / Google Fonts), DejaVu (Bitstream/Vera), JetBrains Mono, Minecraft-Font (Idrees Hassan), Segoe Fluent Icons (Microsoft) | SIL OFL 1.1 (`SELAWIK-LICENSE.txt`, `CRIMSONTEXT-OFL.txt`, `JETBRAINSMono-OFL.txt`, `MINECRAFT-FONT-OFL.txt`), licence DejaVu (`DEJAVU-LICENSE.txt`), EULA Microsoft |
| `resources/icons/` | `windows/` (pack complet : 521 ICO HaydenReeve/WindowsIcons), `free/fluentui/` (Tetris, Visionneuse PDF), `free/wincraft/` (bloc de terre herbe, textures ambientCG CC0), `free/doom/` (icône libre DOOM, Chocolate Doom, `doom.ico` + `doom.png`), `NOTICE.md` | Pack HaydenReeve/WindowsIcons (artwork Microsoft), Microsoft Fluent UI System Icons, ambientCG, Helena Peic Tukuljac (@Hella) / Chocolate Doom (icône DOOM) | Voir `resources/icons/NOTICE.md` (artwork Microsoft ; MIT ; CC0 1.0 ; GPL-2.0) |
| `resources/games/` | `freedoom1.wad` (Freedoom phase 1, 28 Mo) | Projet Freedoom 0.13.0 | BSD modifiée (voir section DOOM) |

Le moteur de rendu du navigateur embarque les polices libres dans l'initrd
sous `/usr/share/fonts/windclone/` (`tools/build/mkinitrd.sh`) : Selawik pour
`sans-serif`, Crimson Text (regular, bold, italic) pour `serif` et JetBrains
Mono pour `monospace` ; les polices TTF/WOFF chargées par CSS `@font-face`
sont décodées par le même moteur (`src/browser/render/browser_fonts.inc`).
Crimson Text est distribué sous SIL Open Font License 1.1
(`resources/fonts/CRIMSONTEXT-OFL.txt`).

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

Cinq mécanismes du noyau sont des idées connues de Linux, BSD et des noyaux
x86. Le code WindClone correspondant a été réécrit pour ce dépôt (licence
MIT) ; aucune ligne n'est copiée des projets d'origine. Les idées et les
interfaces générales sont créditées ici, comme demandé.

| Idée | Origine et licence | Fichiers WindClone |
| --- | --- | --- |
| Arbre rouge-noir pour l'ordonnanceur : taches PRETES rangées par (vruntime, ordre de scan), élection du minimum en O(log n) | Linux, `lib/rbtree.c` et `include/linux/rbtree.h` (GPL-2.0) ; algorithme CLRS, largement repris aussi par BSD | `src/kernel/include/rbtree.h`, `src/kernel/lib/rbtree.c`, `src/kernel/include/runqueue.h`, `src/kernel/sched/runqueue.c` (utilisé par `src/kernel/sched/proc.c`) |
| Listes circulaires intrusives : le maillon est dans la structure, la tête est un anneau à deux maillons, zéro allocation | Linux, `include/linux/list.h` (GPL-2.0) | `src/kernel/include/list.h` (threads et wait queues) |
| Allocateur buddy : pages libres par ordre 0..12 (0.1.840), blocs alignés, fusion avec le jumeau, compteurs par ordre en O(1) | Linux, `mm/page_alloc.c` (GPL-2.0) ; idée d'origine BSD (allocateur de McNutt) | `src/kernel/include/buddy.h`, `src/kernel/mm/buddy.c`, branché dans `src/kernel/mm/pmm.c` |
| Allocation par classes de taille (slabs) : bitmap par slab, classes fines et rendu des slabs vides au PMM | idée classique des allocateurs slab/SLUB de Linux (`mm/slub.c`, GPL-2.0) et jemalloc ; code réécrit | `src/kernel/include/kmalloc.h`, `src/kernel/mm/kmalloc.c` |
| FPU paresseux : CR0.TS posé à la commutation, #NM (vecteur 7) sauve et recharge FXSAVE au premier usage réel | technique classique des noyaux x86 (Linux `switch_fpu`/`kernel_fpu_begin`, Intel SDM vol. 3A §13.5) ; code réécrit | `src/kernel/sched/proc.c`, `src/kernel/arch/x86/idt.c` |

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
`src/browser/render/browser_gfx_ui.c` (original WindClone work, MIT like the project).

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
  `src/kernel/ui/games/wincraft_draw.inc` (0.1.640). La même peau fournit
  depuis 0.1.814 le modèle 3D du joueur en troisième personne (faces avant
  dans `wcmob_tex[WCMOB_PLAYER]`, faces arrière dans `wcmob_player_back`).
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
| gumbo-parser 0.10.1 | https://github.com/google/gumbo-parser (archive v0.10.1.tar.gz) | Apache-2.0, Copyright 2010 Google Inc. (texte dans `vendor/gumbo/COPYING`) | Analyseur HTML5 libre, copie non modifiee dans `vendor/gumbo/`. Portage freestanding : `src/browser/css/gumbo_port.c` (arene 512 Kio, malloc/free, chaines) et en-tetes de compatibilite `vendor/gumbo/shim/`. Utilise par `g_build_dom()` dans `src/browser/render/browser_gfx.c`. |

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
480 Kio dans `src/browser/render/browser_gfx.c` (code original WindClone).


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

Code original WindClone (MIT) du lot : `src/browser/css/browser_libcss_select.inc`
et `src/browser/css/browser_libcss_style.inc` (collecte des feuilles, 35
callbacks `css_select_handler`, composition et
report des proprietes calculees dans `struct g_style`),
`src/browser/css/libcss_port.c/.h` (arene bump de 2,5 Mio et fonctions libc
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
| `src/user/md2html.cpp` (`/bin/md2html`), `src/user/cxx/md_core.hpp`, `tests/cxx/md2html_test.cpp`, `rootfs/etc/wc-md.md` : convertisseur Markdown -> HTML en C++ freestanding pour les documents hors navigateur | Équipe WindClone, écrit pour ce dépôt | MIT |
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

## Lot WinCraft 0.1.721 (issue #158) — rendu enrichi, ravines, textures 64x64 en plus

- **Textures 64x64 supplementaires** : cartes de couleur 1K de materiaux
  **ambientCG** (https://ambientcg.com), licence **CC0 1.0 Universal**
  (`resources/games/wincraft/LICENCE-ambientCG.txt`), deja utilises au lot
  0.1.666 : **Rock023** (bedrock) et **Wood066** (dessus des troncs chene,
  bouleau, sapin et acacia). Generees par `tools/assets/mkwchires.py` dans
  `resources/games/wincraft/hires/` (`bedrock.png`, `log_oak_top.png`,
  `log_birch_top.png`, `log_spruce_top.png`, `log_acacia_top.png`) et cuites
  dans `src/kernel/ui/games/wctex_data.h` (56 tuiles 64x64) ; provenance dans
  `hires/SOURCES.txt`. Aucun dessin refait.
- **Sons** : aucun fichier son nouveau. Les pas (herbe, terre, pierre, sable,
  gravier, bois, planches, brique, neige, laine, verre), la pose/rupture des
  blocs, le splash, les degats et les cris des mobs sont les banques **CC0 1.0**
  d'OpenGameArt deja creditees plus haut et listees dans
  `resources/games/wincraft/NOTICE.md` (rubberduck : « 100 CC0 SFX »,
  « 100 CC0 SFX #2 », « 75 CC0 breaking / falling / hit sfx », « 80 CC0 RPG SFX »).
- **Code** : ombres directionnelles, reflets de l'eau, verre translucide,
  tonemap, SSAA 3x, ravines et correctifs de rendu/spawn : code original
  WindClone sous licence MIT.
- Captures `captures/wincraft-65-*.png` : copies d'ecran reelles de QEMU sur
  l'ISO WindClone 0.1.721 (`tools/shots/wincraft-0707-shots.py`).
## Base Unix : tmpfs a blocs, 256 fichiers (0.1.721)

Aucun code tiers nouveau. `src/kernel/fs/tmpfs.c`, `src/kernel/fs/vfs.c`,
`src/kernel/drivers/disk.c`, `src/kernel/ui/desktop/{desktop,settings,taskmgr}.c`
et le test `tests/cxx/tmpfs_test.c` sont ecrits pour ce depot (MIT) : le stockage
tmpfs passe de 64 blocs contigus de 512 Kio a 256 entrees dont les donnees
vivent dans un pool partage de 32 Mio en blocs de 4 Kio, ce qui augmente la
limite de fichiers sans augmenter la memoire noyau.

## Base Unix : sed etendu (0.1.722)

Aucun code tiers nouveau. `src/user/sed.c` et les cas ajoutes a
`tests/host/text_tests.sh` sont ecrits pour ce depot (MIT) : options groupees,
`-i[SUFFIX]`, flux sans plafond memoire, lignes jusqu'a 8191 octets, `s///N`,
echappements de remplacement, `//` reutilise, commandes `= l Q z F` et
commentaires.

## Base Unix : awk etendu (0.1.723)

Aucun code tiers nouveau. `src/user/awk_core.h`, `src/user/awk.c`,
`tests/cxx/awk_test.c` et `tests/host/text_tests.sh` sont ecrits pour ce depot
(MIT) : fonctions utilisateur avec `return` et recursion, puissance entiere
`^`/`**`, `FS` multi-caracteres en ERE, echappements de `-F`, limites elevees
(lignes/valeurs 2047 octets, 128 champs, 128 entrees par tableau, 16 tableaux,
160 variables, 1024 jetons/noeuds, programme 8192 octets).

## Base Unix : vi (0.1.725)

Aucun code tiers nouveau. `src/user/vi.c` et les cas vi ajoutes a
`tests/host/text_tests.sh` et `rootfs/tmp/texttest.sh` sont ecrits pour ce
depot (MIT) : editeur modal (modes insertion et commande, enregistrement,
annulation, recherche) qui reutilise le decodeur de touches `src/user/tui.h`.

## Base Unix : vi etendu (0.1.734)

Aucun code tiers nouveau. `src/user/vi.c` (recherche par expression reguliere
via `src/user/uregex.h` deja credite, mode visuel, registres nommes,
annulation a 8 niveaux, `:e`, `:%s`) et les cas ajoutes a
`tests/host/text_tests.sh` et `rootfs/tmp/texttest.sh` sont ecrits pour ce
depot (MIT).

## Base Unix : less et recherche par expression reguliere (0.1.735)

Aucun code tiers nouveau. `src/user/less.c` reutilise le moteur
`src/user/uregex.h` deja credite et les cas ajoutes a
`tests/host/text_tests.sh` et `rootfs/tmp/texttest.sh` sont ecrits pour ce
depot (MIT).

## Base Unix : tmpfs agrandi (0.1.736)

Aucun code tiers nouveau. `src/kernel/fs/tmpfs.c`, `src/kernel/include/tmpfs.h`,
les messages de `src/user/{cp,install,mv}.c` et `tests/cxx/tmpfs_test.c` sont
evolues pour ce depot (MIT) : blocs par fichier portes a 1024 (4 Mio), pool
partage a 16384 blocs (64 Mio), raison explicite de saturation ENOSPC.

## Base Unix : vi set, redo, macros et visuel par blocs (0.1.737)

Aucun code tiers nouveau. `src/user/vi.c` (options `:set number` et
`ignorecase`, redo `Ctrl-R`, macros `q`/`@`, mode visuel par blocs `Ctrl-V`)
et les cas ajoutes a `tests/host/text_tests.sh` sont ecrits pour ce depot
(MIT).

## Base Unix : less sans limite de regex et gros fichiers (0.1.738)

Aucun code tiers nouveau. `src/user/less.c` (regex sur la ligne entiere,
tampon de fichier porte a 4 Mio, 262144 lignes) et les cas ajoutes a
`tests/host/text_tests.sh` sont ecrits pour ce depot (MIT).

## Base Unix : vi et less au clavier reel en QEMU (0.1.740)

Aucun code tiers nouveau. Le scenario `textkeys` de
`tools/qemu/qemu-desktop.py`, le lanceur `tools/tests/textkeys-e2e.py` et les deux
captures `docs/screenshots/unix-textkeys.png` et
`docs/screenshots/unix-textkeys-less.png` sont ecrits pour ce depot (MIT) :
frappe au clavier emule dans la fenetre du bureau, sans script ni tube.

## Base Unix : fichiers de l'utilisateur, pas de root (0.1.743)

Aucun code tiers nouveau. `src/kernel/fs/vfs.c` (`vfs_current_ids`),
`src/kernel/sched/proc.c` et `src/kernel/include/proc.h`
(`proc_session_ids`) sont modifies pour ce depot (MIT) : une redirection du
shell ou un fichier enregistre depuis le bureau appartient au compte de la
session (uid/gid 1000), plus a root. Le scenario `fileown` de
`tools/qemu/qemu-desktop.py` et son lanceur `tools/tests/fileown-e2e.py` sont
ajoutes pour ce depot (MIT).

## Base Unix : vi macros avec fleches, @ imbrique et bloc p/I/A (0.1.744)

Aucun code tiers nouveau. `src/user/vi.c` (pile de macros a 8 niveaux,
encodage des touches speciales dans le flux de macro, `p`/`I`/`A` en mode
visuel par blocs) et les cas ajoutes a `tests/host/text_tests.sh` sont
evolues pour ce depot (MIT).

## Base Unix : ligne de statut de less visible en bas (0.1.745)

Aucun code tiers nouveau. `src/user/less.c` remplit les lignes vides du
corps d'un espace (le terminal ignore une ligne vide) et termine la ligne de
statut par un saut de ligne (le terminal ne valide une ligne que sur `\n`),
`tests/host/text_tests.sh` verifie ce saut de ligne et
`tools/tests/textkeys-e2e.py` decode la capture PNG de la fenetre less pour
verifier que la ligne de statut est dessinee en bas (code du depot, MIT).

## Lot navigateur fidelite de rendu 0.1.742

- **Silkscreen** (Jason Kottke, <https://kottke.org/plus/type/silkscreen/>),
  police TrueType OFL 1.1 utilisee uniquement comme police de test
  `@font-face` : `tools/tests/assets/silkscreen.ttf` (32 220 octets, sha256
  `c845473330b94c2079ce9af01c51ac8ba2d99c24f4d14c039843bbb8e642ebd8`) et texte de licence `tools/tests/assets/SILKSCREEN-OFL.txt`. Aucune autre police ni code tiers
  n'a ete ajoute pour ce lot ; `browser_ttf.h`, `browser_gifanim.h` et les
  correctifs CSS/formulaires sont ecrits pour ce depot (MIT).
- Captures `captures/edge-fidelite-*.png`, `captures/edge-v2-real-*.png` et
  journaux `captures/edge-*.log`, `captures/browser*.log` : copies reelles
  QEMU sur l'ISO WindClone 0.1.742.

## Lot applis Windows 11 0.1.748

Aucun code, police, icone ou ressource tiers nouveau. Les modifications de
`gfx.c`, `desktop.c`, `contacts.c`, `phone.c`, `todo.c`, `camera.c`,
`clockwin.c`, `weatherwin.c`, les scenarios `mica743`, `contacts743`,
`phone743`, `todo743`, `camera743`, `clock743`, `weather743`, `taskbar743` et
les captures `captures/w11-748-*.png` ont ete ecrits pour ce depot (MIT) ;
les donnees de test meteo sont servies par `tools/net/wcweb.py` du depot.
Les journaux filtres `captures/w11-748-*.log` sont des extraits reels des
journaux serie QEMU des scenarios du lot.

## Ressources, licences et crédits complétés (0.1.760)

Vérification de chaque dépendance et ressource présente dans le dépôt : les
auteurs et licences manquants sont ajoutés ici et dans `CONTRIBUTORS.md`, et
chaque ressource téléchargée a son fichier de licence dans `resources/`.

| Composant / ressource | Auteur / origine | Fichier ou licence |
| --- | --- | --- |
| MicroPython (`vendor/micropython/`, `/bin/mpy`) | Damien P. George et contributeurs | MIT, `vendor/micropython/LICENSE` |
| BearSSL (`vendor/bearssl/`, TLS du noyau) | Thomas Pornin | MIT, `vendor/bearssl/LICENSE.txt` |
| Duktape (`vendor/duktape/`, JavaScript) | Duktape authors (Sami Vaarala et contributeurs) | MIT, `vendor/duktape/LICENSE.txt` |
| Gumbo Parser (`vendor/gumbo/`, HTML5) | Google Inc. et contributeurs | Apache-2.0, `vendor/gumbo/COPYING` |
| libcss, libparserutils, libwapcaplet (`vendor/`, CSS et parseurs du navigateur) | NetSurf et contributeurs (J-M Bell pour libcss) | MIT, `vendor/libcss/COPYING`, `vendor/libparserutils/COPYING`, `vendor/libwapcaplet/COPYING` |
| simplewebp (`vendor/simplewebp/`, décodage WebP) | Google Inc. et Miku AuahDark | BSD-3-Clause, `vendor/simplewebp/LICENSE.md` |
| Helix MP3 et AAC (`src/kernel/lib/media/helix_mp3/`, `src/user/audio_aac.c`) | RealNetworks, Inc. (Helix DNA Technology) ; portage ESP8266Audio par earlephilhower | RPSL 1.0 / RCSL 1.0 (bloc de licence dans chaque source Helix) |
| Limine (`limine.conf`, téléchargement `tools/build/fetch-limine.sh`) | mintsuki et contributeurs Limine | BSD-2-Clause, `limine/` téléchargé par le script |
| Crimson Text (`resources/fonts/CrimsonText-*.ttf`) | The Crimson Text Project Authors (Sebastian Kosch / Google Fonts) | SIL OFL 1.1, `resources/fonts/CRIMSONTEXT-OFL.txt` |
| Silkscreen (`tools/tests/assets/silkscreen.ttf`) | Jason Kottke | SIL OFL 1.1, `tools/tests/assets/SILKSCREEN-OFL.txt` |
| Contour de sélection WinCraft (`resources/games/wincraft/selection/panel-border-015.png`) | Kenney, pack Fantasy UI Borders 1.0 | CC0 1.0, `resources/games/wincraft/selection/License.txt` |
| Textures ambientCG (`resources/games/wincraft/hires/`) | ambientCG | CC0 1.0, **retirées en 0.1.837** : la 0.1.837 revient aux tuiles 16×16 natives Rosources, plus aucun fichier ambientCG dans le jeu (les copies sources de l'icône restent dans `resources/icons/free/wincraft/sources/`) |
| Fonds d'écran (`docs/wallpaper.png`, `resources/icons/NOTICE.md`) | viridivn/windows11wallpapers | Voir `resources/icons/NOTICE.md` (Bloom Windows 11, usage documenté) |
| Freedoom (`resources/games/freedoom1.wad`) | Projet Freedoom et contributeurs | BSD modifiée, `resources/games/FREEDOOM-LICENSE.md` |
| miniz / minigzip (`resources/freeware/minigzip.exe`) | RAD Game Tools, Valve Software, Rich Geldreich et Tenacious Software LLC | MIT, `resources/freeware/MINIZ-LICENSE.txt` |
| Sons WinCraft (`resources/games/wincraft/sounds/`) | rubberduck et wolfgang (OpenGameArt) | CC0 1.0, `resources/games/wincraft/sounds/LICENCE-CC0.txt` |
| zlib (`resources/freeware/zlib-1.3.1-source.tar.gz`) | Jean-loup Gailly et Mark Adler | zlib, `resources/freeware/zlib-LICENSE.txt` |
| fzf, shfmt, jq, CPong, Snake (`resources/freeware/`) | junegunn, mvdan, jqlang, BadAcronym, Anames-dex | Licences dans `resources/freeware/` (`fzf-LICENSE.txt`, `shfmt-LICENSE.txt`, `jq-LICENSE.txt`, `pong/LICENSE`, `snake-LICENSE.txt`) |
| Snake QR (`resources/freeware/snakeqr.exe`) | Sacode, MattKC | MIT, `resources/freeware/snakeqr/LICENSE` |

## Lot cmd 17 : tar bzip2/xz, ICMPv6 (0.1.751)

- **libbzip2 1.0.8** (Julian Seward, licence BSD-style, `vendor/bzip2/`) :
  archive C de compression/decompression bzip2 utilisee par `src/user/bz2_wc.c`
  pour `tar -j`/`-xjf`/`-tjf` ; fichiers de licence conserves dans le dossier
  vendor.
- **xz-embedded** (Lasse Collin, Igor Pavlov et contributeurs, licence 0BSD,
  `vendor/xz-embedded/`, master du 2026-12-29) : decodeur xz/LZMA2 embarque
  utilise par `src/user/xz_core.h` pour `tar -J`/`-xJf`/`-tJf` ; licence 0BSD
  conservee dans le dossier vendor.
- Le reste du lot (`shell_findstr16.inc`, `shell_seta17.inc`, `shell.c`,
  `icmp6.c`/`icmp6.h`, `http.c`/`net.c`/`tls.c`, `tcp.c`, tests hotes et
  scenarios QEMU) a ete ecrit pour ce depot (MIT), sans code Microsoft ni
  binaire Windows.
- Captures `captures/cmd-lot17a.png` a `cmd-lot17f.png` et journaux
  `captures/cmd-lot17*.log` : copies reelles QEMU sur l'ISO WindClone 0.1.751 ;
  captures et journaux des scenarios existants rejoues dans `captures/`.

## Lot applis Windows 11 0.1.772 — moniteurs physiques multiples (issue #204)

- Aucune ressource tierce téléchargée ni importée. Le pilote `bochs-display`
  (`src/kernel/drivers/gfx.c`), la composition virtuelle multi-écrans, la
  persistance `/windows.ini` et les contrôles Paramètres sont du code original
  WindClone sous licence MIT.
- L'interface matérielle Bochs-DISPI utilisée (BAR0 VRAM, BAR2 MMIO `+0x500`,
  index VBE `ID/XRES/YRES/BPP/ENABLE/VIRT_WIDTH/...`) suit la documentation
  publique du périphérique `bochs-display` de QEMU 8.2.2
  (`include/hw/display/bochs-vbe.h`, QEMU, licence GPL-2.0) ; aucun code QEMU
  n'a été copié dans WindClone.
- Les captures `captures/w11-772-*.png` sont des captures réelles QEMU de
  l'ISO WindClone 0.1.772 : `screendump` HMP pour l'écran 0 et QMP
  `screendump` (`device: "mon2"`) pour le second écran, converties en PNG sans
  perte depuis les PPM.

## Lot noyau et base Unix 0.1.764

Aucun code tiers nouveau : shell (`select`, `<<<`), FIFO nommés, `nice`,
`mkfifo`, `test`, `pkg upgrade`, support `stat` FAT et tests ont été écrits
pour WindClone (licence MIT du projet). Les composants tiers existants
(toybox, Limine, etc.) gardent leurs crédits ci-dessus.
## Lot 0.1.769 — Wine, ReactOS et goawk

| Projet | Provenance | Licence | Copie et modifications locales |
| --- | --- | --- | --- |
| ReactOS (Thomas Sandford, Martin von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner et contributeurs) | `https://github.com/reactos/reactos`, fichier `sdk/lib/rtl/res.c` (ligne `master`) | LGPL-2.1 ou ultérieure | Algorithmes de parcours des ressources PE (répertoire type → nom → langue, entrées nommées/numérotées, chaînes UTF-16 insensibles à la casse) réécrits dans `src/kernel/fs/binfmt_pe_run.c` (`pe_find_resource`, `pe_resource_info`) et handlers `FindResourceA/W`, `FindResourceExA/W`, `LoadResource`, `LockResource`, `SizeofResource`, `FreeResource`, `LoadStringA/W` dans `src/kernel/compat/win32/win32.c`. |
| Wine (Thomas Sandford, Martin von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner) | `https://github.com/wine-mirror/wine`, fichier `dlls/ntdll/resource.c` (ligne `master`) | LGPL-2.1 ou ultérieure | Même algorithmes de ressources et tables `RT_STRING` par blocs de 16 chaînes ; réécriture adaptée au noyau WindClone. |
| Wine (Alexandre Julliard, Dmitry Timoshkov) | `https://github.com/wine-mirror/wine`, fichier `dlls/ntdll/loader.c` (ligne `master`) | LGPL-2.1 ou ultérieure | Résolution des exports par nom, par ordinal et des forwarders (`DLL.Fonction`) d'après `find_forwarded_export`, réécrite dans `export_forward`, `export_resolve_name`, `export_resolve_ord` (`src/kernel/fs/binfmt_pe_run.c`). |
| goawk v1.24.0 (Ben Hoyt) | `https://github.com/benhoyt/goawk/releases/tag/v1.24.0` (`goawk_v1.24.0_windows_amd64.zip`) | MIT | `resources/freeware/goawk.exe` (sha256 `7c8cd8f795ed2d187ae206f4d8b0b93374440344f803e1cfa857d2717c51a29d`), source `resources/freeware/goawk-v1.24.0-source.tar.gz`, licence `resources/freeware/goawk-LICENSE.txt`, script de test `resources/freeware/goawk-test.awk` (écrit pour ce dépôt). Interpréteur AWK en Go exécuté par WindClone et testé par `tools/tests/freeware-test.py`. |

Code original WindClone (MIT) du lot : modifications du chargeur PE et des
ressources dans `src/kernel/fs/binfmt_pe_run.c` et
`src/kernel/compat/win32/win32.c`, exemples `tests/pe/hello_resource.*`,
`tests/pe/hello_fwd.*`, `tests/pe/hello_fwd_client.c`, règles `Makefile`,
`tools/build/mkinitrd.sh`, `tools/tests/test-pe.py` et
`tools/tests/freeware-test.py`.

## Lot navigateur 0.1.780 (issue #207)

- **dav1d 1.5.0** (VideoLAN et contributeurs, decodeur AV1 libre,
  <https://code.videolan.org/videolan/dav1d>, licence BSD-2-Clause, texte
  complet dans `vendor/dav1d/COPYING`, README dans `vendor/dav1d/README.md`) :
  source C 8 bits vendorisee dans `vendor/dav1d/` (~1,8 Mio, 107 fichiers),
  compilee sans assembleur, sans journal et en mono-thread. Elle decode le
  flux AV1 des images AVIF dans `src/browser/avif/avif_decode.c` ; le parseur
  ISOBMFF/AVIF, la conversion YUV vers RGB BT.601/709/2020 et l'allocateur
  freestanding `wc_dav_malloc`/`free`/`calloc`/`realloc`/`aligned_alloc`
  (arene `mmap` de 6 Mio remise a zero avant chaque image) sont du code
  original WindClone sous licence MIT.
- **Image de test `tools/tests/assets/pic.avif`** (321 octets, sha256
  `517daa78a8785780d0251c22459edbb0bc7e2dd65d491b138658588272f708a7`,
  64x48 vert `#0c8f4c`) : image AVIF generee pour ce depot avec ffmpeg
  (libaom-av1, format yuv420p limite BT.709) ; aucune image tierce
  telechargee.
- `src/user/wcbig.h`, les tampons `mmap` a la demande (page, JavaScript,
  Gumbo, Duktape, WebP, vidbuffers), la correction sticky cumulee, le mute
  par site, le zoom Ctrl+molette par site et le surlignage Ctrl+F du rendu
  moderne sont du code original WindClone sous licence MIT.
- Le proxy HTTPS CONNECT (`src/kernel/net/tls.c`, `net.c`, `shell.c`), les
  favoris editables (renommer/deplacer/supprimer), la recherche dans
  l'historique et la sauvegarde de session a la reouverture d'onglet sont du
  code original WindClone sous licence MIT ; aucun code Microsoft ni asset
  Windows n'a ete utilise.
- Captures `captures/navigateur-lot3-*.png` et journaux
  `captures/navigateur-lot3-boot*.log`, `captures/navigateur-lot2.log`,
  `captures/cmd-lot17d.log`, captures et journaux des scenarios existants
  rejoues dans `captures/` : copies reelles QEMU sur l'ISO WindClone 0.1.780.

## Lot jeux et compatibilite .exe 0.1.781 — gron v0.7.1

| Projet | Provenance | Licence | Copie et modifications locales |
| --- | --- | --- | --- |
| gron v0.7.1 (Tom Hudson) | `https://github.com/tomnomnom/gron/releases/download/v0.7.1/gron-windows-amd64-0.7.1.zip` (`gron.exe`, sha256 `0a71ee15455ff202bfce1cf4f1b3b917db55ba0224e72339ea554d255b57412e`) | MIT (Copyright (c) 2016 Tom Hudson) | Binaire Windows amd64 non modifie dans `resources/freeware/gron.exe`, licence dans `resources/freeware/gron-LICENSE.txt`, copie dans `/apps/gron.exe` par `tools/build/mkinitrd.sh`, teste par `tools/tests/freeware-test.py` (`gron.exe --version`, aplatissement de `/tmp/jqtest.json`). |

Code original WindClone (MIT) du lot : APIs 502 a 512 et conversions
SYSTEMTIME/FILETIME dans `src/kernel/compat/win32/win32.c`, section 14 et 15 de
`tools/tests/test-pe.py` (`tests/pe/hello_compat.c`), piece fantome de
`tests/pe/tetris.c` et test dans `tools/tests/games-test.py`, documentation
`docs/system/WIN32.md`. Aucun code Microsoft ni aucun asset Windows.


## Lot programmes Windows graphiques libres 0.1.782

- **TinyCalc** : `resources/freeware/TinyCalc.exe` (49 664 octets, PE32+ amd64,
  sha256 `6dcfa2c4e92aef60aaef0680791c2dd0e55b100d0ccaf52049262f5ec1db34da`),
  source `resources/freeware/TinyCalc-calc.cpp`, `TinyCalc-README.md`.
  Logiciel libre et open source ; le README ne nomme pas d'auteur.
- **TinyNotebook** — Copyright (c) 2026 Isaac Hronopoulos, licence MIT
  (`resources/freeware/TinyNotebook-LICENSE.txt`, source
  `resources/freeware/TinyNotebook-tinynotebook.c`, README
  `TinyNotebook-README.md`, https://github.com/iSaaacH/TinyNotebook).
  Binaire `resources/freeware/TinyNotebook.exe` (26 112 octets, sha256
  `a0d80203ae7c864efac7d9df2b76c36e7875507cfd12682798ac3b5d28a46dde`)
  reconstruit depuis la source avec mingw-w64 (base 0x40000000, sans
  table de relocations).
- **Shiyin** — auteurs du depot https://github.com/zuihaodmianhua/shiyin,
  licence MPL-2.0 (`resources/freeware/Shiyin-LICENSE.txt`, source
  `resources/freeware/Shiyin-source.tar.gz`, README
  `resources/freeware/Shiyin-README.md`). Binaire
  `resources/freeware/Shiyin.exe` (292 531 octets, sha256
  `260fae864206f7bbab108132429722bf462a65790bdc40620c712089f0490438`)
  reconstruit en x64 depuis la source avec mingw-w64. L'exemple audio
  `resources/freeware/Shiyin-demo.wav` (9 966 octets) est genere par
  `resources/freeware/Shiyin-make_media.py` (code original WindClone, MIT).
- La couche Win32 GUI (ids 515..733), les correctifs `wcstod`/XMM0, la file
  de messages, le clavier protege, le routage des controles enfants et les
  tests `tools/tests/gui-test.py` sont du code original WindClone sous
  licence MIT. Aucun code Windows proprietaire n'a ete ajoute.
- Captures `docs/screenshots/gui-tinycalc.png`,
  `docs/screenshots/gui-notebook.png`, `docs/screenshots/gui-shiyin.png` :
  copies d'ecran reelles de QEMU sur l'ISO WindClone 0.1.782.

## Lot jeux 0.1.796

- Aucune ressource tierce nouvelle n'a ete ajoutee : l'ecran de fin de niveau
  WinCraft, l'objectif « minerai de diamant », le niveau suivant, le crochet
  de test F9 de DOOM et les tests `wincraft-level-test.py` /
  `wincraft-cycle-test.py` sont du code original WindClone sous licence MIT.
  Claude est credite comme co-auteur des commits.
- Les ressources deja credittees plus haut restent utilisees sans changement :
  textures ambientCG et Rosources (CC0 1.0), police Minecraft-Font d'Idrees
  Hassan (SIL OFL 1.1), sons OpenGameArt (CC0 1.0), moteur doomgeneric et
  Freedoom phase 1 (GPL-2.0 / BSD modifiee).
- Captures `docs/screenshots/wincraft-fin-niveau1.png`,
  `wincraft-fin-niveau2.png`, `wincraft-cycle-night.png` et
  `wincraft-cycle-day.png` : copies d'ecran reelles de QEMU sur l'ISO
  WindClone 0.1.796.

## Lot noyau et base Unix 0.1.800

Aucun code tiers nouveau n'est ajoute dans ce lot : les correctifs noyau,
shell, coreutils et paquets sont ecrits dans le depot, avec les memes
composants deja credits (Limine, Musl/compilateur croise, etc.).
## Lot jeux 0.1.798

- Aucune ressource tierce nouvelle n'a ete ajoutee : flash de degat,
  sauvegarde sur « Niveau suivant », telemetrie de position/cartes/triches
  de DOOM, `tools/tests/_doom_map.py`, `tools/tests/doom-test.py`,
  `tools/tests/wincraft-level-test.py` et `tools/assets/mkwcfont.py` sont du
  code original WindClone sous licence MIT. Claude est credite comme
  co-auteur des commits.
- Pillow (licence MIT-CMU, https://python-pillow.github.io) a servi d'outil de
  generation hors ISO pour relancer `tools/assets/mkwcfont.py` ; il n'est ni
  livre ni lie dans l'image. Le trait d'union conditionnel U+00AD est fixe
  vide par le generateur ; la police generee est identique a celle deja
  creditee (Minecraft-Font d'Idrees Hassan, SIL OFL 1.1).
- Captures reelles de QEMU sur l'ISO 0.1.798 :
  `docs/screenshots/wincraft-cycle-day.png` (refaite, sans flash rouge),
  `docs/screenshots/wincraft-fin-niveau3.png` (fin du niveau 3, 3/3) et
  `docs/screenshots/doom-intermission.png` (intermission Freedoom apres
  l'interrupteur de sortie d'E1M2).

## Lot navigateur 0.1.801 (issue #222, integre dans 0.1.807)

- Aucune nouvelle bibliotheque, police, image ou ressource tierce n'a ete
  ajoutee pour ce lot. Les corrections memoire (`wc_mmap` via `wcbig.h`),
  les ajustements de fidelite Edge, les tests et la documentation sont du
  code original WindClone sous licence MIT.
- Les composants tiers deja credites restent seuls embarques : libcss,
  libparserutils, libwapcaplet (MIT, NetSurf), gumbo-parser (Apache-2.0),
  Duktape (MIT), BearSSL (MIT), dav1d 1.5.0 (BSD-2-Clause), simplewebp
  (BSD-3-Clause), Monocypher (BSD-2-Clause/CC0), les polices Selawik,
  Crimson Text et JetBrains Mono (licences dans `resources/fonts/` et
  `docs/CREDITS.md`) ; aucun code tiers n'a ete modifie pour ce lot.
- Les captures du lot 0.1.801 (`captures/edge-v2-*.png`,
  `captures/edge-v2-real-*.png`, `captures/edge-fidelite-*.png`,
  `captures/navigateur-lot2-*.png`, `captures/navigateur-lot3-*.png` et les
  copies `captures/edgechrome-0.1.801-*.png`) sont des captures d'ecran
  reelles de QEMU sur l'ISO WindClone 0.1.807, encodees en PNG par
  `_shot_png` ; aucune image PPM renommee ni ressource proprietaire.

## Lot cmd 18 (0.1.826)

Aucun code tiers nouveau n'est ajoute dans ce lot : les ajouts `cmd.exe`/batch
(`shell.c`), les tests et les scripts de preuve sont du code original
WindClone sous licence MIT. Le tunnel proxy HTTPS CONNECT utilise le moteur TLS
BearSSL (MIT, `vendor/bearssl/`, deja credite ci-dessus) et les composants
reseau du noyau deja presents. Aucune nouvelle licence tierce.

## Lot cmd 19 (0.1.810)

Aucun code tiers nouveau n'est ajoute dans ce lot : le client HTTP/2
(`src/kernel/net/tls.c`), l'encodeur/decodeur HPACK
(`src/kernel/net/hpack.c`, `src/kernel/include/hpack.h`), les tests, les
scripts de preuve et les ajouts `cmd.exe`/batch (`shell.c`, `tmpfs.c`,
`vfs.c`) sont du code original WindClone sous licence MIT. Les tables
statiques et de Huffman de `src/kernel/include/hpack_rfc7541.h` sont les
tables de donnees normatives de la RFC 7541 (Appendix A et B, IETF, editee
par R. Peon et H. Ruellan, 2015) recopiees comme constantes du protocole ;
aucun code source tiers n'est inclus. Le moteur TLS reste BearSSL (MIT,
`vendor/bearssl/`, deja credite ci-dessus). Aucune nouvelle licence tierce.
## Lot jeux 0.1.810

- Aucune ressource tierce nouvelle : levier, torche de redstone et porte en
  fer utilisent des textures procedurales derivees des tuiles CC0 deja
  creditees (Rosources, voir NOTICE.md) ou dessinees par le code ; le banc de
  test `/redstone`, les tests `wincraft-redstone-test.py`,
  `wincraft-worlds-test.py`, `wincraft-cycle-test.py` (complete) et
  `tools/shots/wincraft-803-shots.py` sont du code original WindClone sous
  licence MIT.
- Captures reelles de QEMU sur l'ISO publiee 0.1.810 :
  `docs/screenshots/wincraft-0.1.810-{titre,mondes,redstone,redstone-off,squelette,araignee,nuit}.png`.
- Captures reelles de QEMU sur l'ISO publiee 0.1.803 :
  `docs/screenshots/wincraft-0.1.803-{titre,mondes,redstone,redstone-off,squelette,araignee,nuit}.png`.

## Lot Unix 0.1.806

- Aucun code tiers nouveau : les ajouts `env -i`, `[[ ]]`, ici-documents
  testes, sticky bit `/tmp`, `umask`, conflit de version et rollback `.wcpkg`,
  le generateur `tools/packages/build-tool-packages.py` et les 14 paquets
  d'exemple sont du code original WindClone sous licence MIT. Claude est
  credite comme co-auteur des commits.
- Captures reelles de QEMU sur l'ISO 0.1.806 :
  `docs/screenshots/{unixusers,unixpkg2,unixsh2,unixcu2}-0.1.806.png`.
- Outils de construction utilises hors ISO (non livres) : NASM, xorriso,
  QEMU/SeaBIOS/OVMF et la chaine mingw-w64, paquets Ubuntu standards.

## Lot base Unix 0.1.823

- Aucun code libre tiers ni fichier de ressource tiers n'a ete repris pour ce
  lot : les corrections et ajouts a `grep`, `sort`, `tr`, `uniq`, `xargs`,
  `find`, `sed`, `awk` et au shell (`[[ =~ ]]`) sont du code original
  WindClone sous licence MIT, ecrit pour ce depot. Le comportement suit les
  specifications POSIX et GNU coreutils comme reference, sans ligne copiee de
  ces projets. Claude est credite comme co-auteur du commit
  (`Co-authored-by: Claude <noreply@anthropic.com>`).
- Aucune nouvelle capture : les tests de ce lot sont les bancs hotes
  `tests/host/text_tests.sh`, `tests/host/coreutils_tests.sh`,
  `tests/host/sh_tests.sh` et `tests/cxx/awk_test.c` (pas de QEMU ni d'ISO
  dans l'environnement de verification).

## Lot WinCraft 0.1.811 (outils complets, butins, agriculture, faim, sons par matière)

- Aucun fichier tiers nouveau n'a été ajouté. Les 28 icônes 16×16 des
  nouveaux objets (pioche en or, épées, haches, pelles et houes des cinq
  matières, blé, graines, six viandes) sont produites par programme dans
  `tools/assets/mkwctex.py` à partir des artworks 16×16 CC0 1.0 Rosources
  déjà présents dans `resources/games/wincraft/textures/` (`wood_pickaxe`,
  `wood_sword`, `stick`, `bread`, `tallgrass`), par recoloration ou
  combinaison de pixels, sans dessin à la main. Les tuiles de terre labourée
  et de blé (4 stades) dérivent dans `gen_textures()` des tuiles CC0 terre
  et herbes hautes déjà chargées.
- Les sons `break_wood`, `break_stone`, `break_dirt`, `break_glass`,
  `break_sand`, `break_metal`, `place_wood`, `place_stone`, `place_dirt`,
  `place_glass`, `place_sand`, `place_metal` réutilisent les enregistrements
  CC0 1.0 des banques OpenGameArt de rubberduck déjà créditées plus haut
  (`wood_close_01.ogg`, `bfh1_rock_breaking_01.ogg`, `bfh1_rock_hit_01.ogg`,
  `bfh1_glass_hit_01.ogg`, `sfx100v2_*.ogg`, `item_stone_02.ogg`), convertis
  par `tools/assets/mkwcsfx.py` (`wcsfx_data.h`, 37 sons).
- Captures réelles QEMU sur l'ISO WindClone 0.1.811 listées dans
  `docs/screenshots/README.md`.

## Lot WinCraft 0.1.814 (caméra à la troisième personne, modèle 3D du joueur)

- Aucun fichier tiers nouveau. Le modèle 3D du joueur en troisième personne
  réutilise la peau CC0 1.0 `entity/steve.png` du pack Rosources déjà
  créditée plus haut (`resources/games/wincraft/mobs/steve.png`) : les faces
  avant (tête, corps, jambe, bras) dans `wcmob_tex[WCMOB_PLAYER]` et les
  faces arrière et latérales (cheveux du dos de la tête, dos de la chemise,
  jean, bras) dans `wcmob_player_back`, toutes copiées au plus proche voisin
  par `tools/assets/mkwcmobs.py` (`wcmob_data.h`), sans dessin à la main.
- Captures réelles QEMU sur l'ISO WindClone 0.1.814 listées dans
  `docs/screenshots/README.md`.

## Étape applis Windows 11 (0.1.835)

- Code original WindClone sous licence MIT : nouvelle fenêtre Store
  (`src/kernel/ui/apps/storewin.c`, `src/kernel/include/storewin.h`), intégration
  au gestionnaire de fenêtres, au menu Démarrer, au bureau, à la boîte Exécuter
  et aux libellés FR/EN (`src/kernel/ui/desktop/desktop.c`,
  `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/i18n.c`), tests
  de fumée et documentation (`docs/ICONES.md`, `docs/ICONS.md`, ce fichier).
  Aucun code tiers nouveau n'est ajouté dans ce lot.
- Icônes : réutilisation du pack Windows déjà présent et crédité plus haut
  (`resources/icons/windows/applications/`), provenant du catalogue
  HaydenReeve/WindowsIcons (https://github.com/HaydenReeve/WindowsIcons) dont
  les fichiers ICO sont l'oeuvre de Microsoft (artwork Windows 11) :
  `notepad.ico`, `paint.ico`, `calculator.ico`, `settings.ico`, `photos.ico`,
  `groove2.ico`, `terminal.ico`, `taskmanager.ico`, `store.ico`. Aucune icône
  n'est remplacée ni ajoutée ; le pack reste à 89 identifiants et 445 tableaux.
- Auteurs crédités en co-auteurs du commit pour ce lot : Microsoft (artwork des
  icônes Windows), HaydenReeve (catalogue WindowsIcons), avec Claude
  (`Co-authored-by:`), en plus des mainteneurs du dépôt.

## Lot navigateur 0.1.826 (variables CSS et JavaScript ES2015)

- Code original WindClone (MIT) du lot : `src/browser/js/js_modern.h`
  (reecriture de syntaxe ES2015 vers ES5 avant Duktape),
  `src/browser/js/js_prelude.h` (polyfills modernes),
  `src/browser/render/browser_gfx.c` (variables CSS `--x` / `var()`,
  proprietes logiques, `inset`, `place-content`),
  `src/browser/css/browser_libcss_style.inc` (filtrage des declarations
  `var()` avant libcss) et `tools/tests/edge-modern.py`. Aucune nouvelle
  ressource tierce n'est ajoutee dans ce lot.
- Le lot s'appuie sans modifier leur code sur les composants libres deja
  credites plus haut : Duktape 2.7 (MIT, auteurs Duktape : Sami Vaarala et
  contributeurs), NetSurf libcss/libparserutils/libwapcaplet (MIT, NetSurf
  et contributeurs, J-M Bell) et gumbo-parser 0.10.1 (Apache-2.0, Google
  Inc. et contributeurs). Leurs auteurs sont credites comme co-auteurs du
  commit (`Co-authored-by:`), avec Claude.
## Lot WinCraft 0.1.828 (graine reproductible, eau et lave façon Minecraft)

- Aucun fichier tiers nouveau n'a été ajouté. La tuile de l'obsidienne (bloc
  `WC_B_OBSIDIAN`) est le cobblestone CC0 1.0 du pack **Rosources** (auteur
  Richie Bendall, GitHub `bshuler`, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, déjà crédité plus haut dans
  `resources/games/wincraft/textures/cobblestone.png`) teinté en violet foncé
  par `gen_textures()` dans `src/kernel/ui/games/wincraft.c` ; aucun dessin à
  la main. Le script de test `tools/tests/wincraft-world-test.py` et la
  commande de test `/digest` sont du code original WindClone sous licence MIT.
- Auteurs crédités en co-auteur des commits : Claude (Anthropic) et Freebuff ;
  les ressources libres réutilisées restent créditées à leurs auteurs ci-dessus.
- Captures réelles QEMU sur l'ISO WindClone 0.1.828 listées dans
  `docs/screenshots/README.md`.
## Lot WinCraft 0.1.847 (forteresse du Nether, sauvegarde du Nether, recul de l'eau)

- Aucun fichier tiers nouveau n'a été ajouté et rien n'a été récupéré en ligne.
  Les tuiles des briques du Nether (`T_NETHER_BRICKS`) et de la barrière en
  briques du Nether (`T_NETHER_FENCE`) sont des teintes calculées par
  `gen_textures()` dans `src/kernel/ui/games/wincraft.c` à partir des tuiles
  CC0 1.0 du pack **Rosources** (auteur Richie Bendall, GitHub `bshuler`,
  commit `34750d94af81dedf25aab2642b97da24f494e12e`, déjà crédité plus haut)
  : `brick.png` et `planks.png`. Aucun dessin à la main.
- La génération des forteresses du Nether (salles 7×7, ponts de 3 blocs avec
  barrières, piliers), les blocs `WC_B_NETHER_BRICKS` et
  `WC_B_NETHER_BRICK_FENCE` (forme partielle poste + rails dans
  `draw_shape`, `wincraft_draw.inc`), la sauvegarde des éditions du Nether
  (version 12 du format, `edits_n`), la cellule en chute (`FLOW_FALL`) qui
  recule quand sa source disparaît, le rattrapage du recul au passage de
  bande (`flow_ebb_catchup`) et les harnais `tools/tests/wincraft-nether-test.py`
  / `wincraft-world-test.py` sont du code original WindClone sous licence MIT.
  Les règles suivent Minecraft sans reprendre d'image, de son ni de fichier
  de Mojang.
- Auteurs crédités en co-auteur des commits : Claude (Anthropic) et Freebuff ;
  les ressources libres réutilisées restent créditées à leurs auteurs ci-dessus.
- Captures réelles QEMU sur l'ISO WindClone 0.1.847 listées dans
  `docs/screenshots/README.md`.

## Lot WinCraft 0.1.842 (Nether réel, obsidienne, brouillard et eau évaporée)

- Aucun fichier tiers nouveau n'a été ajouté. Les tuiles du Nether
  (`T_NETHERRACK`, `T_SOUL_SAND`, `T_GLOWSTONE`, `T_QUARTZ_ORE`,
  `T_NETHER_PORTAL`) sont des teintes calculées par `gen_textures()` à partir
  des tuiles CC0 1.0 du pack **Rosources** (auteur Richie Bendall, GitHub
  `bshuler`, commit `34750d94af81dedf25aab2642b97da24f494e12e`, déjà crédité
  plus haut et dans `resources/games/wincraft/NOTICE.md`) ; les icônes de
  silex, briquet et quartz sont des sprites 16×16 procéduraux écrits pour ce
  dépôt. Le briquet, le portail, le Nether, le recul des liquides, l'eau qui
  s'évapore dans le Nether, le brouillard et le ciel rouge du Nether (rendu
  `render_world`/`compute_sky`), la règle de la pioche en diamant pour
  l'obsidienne et les harnais `wincraft-nether-test.py` /
  `wincraft-world-test.py` sont du code original WindClone sous licence MIT ;
  l'idée et les règles suivent Minecraft sans reprendre d'image, de son ni de
  fichier de Mojang.
- Auteurs crédités en co-auteur des commits : Claude (Anthropic) et Freebuff ;
  les ressources libres réutilisées restent créditées à leurs auteurs ci-dessus.
- Captures réelles QEMU sur l'ISO WindClone 0.1.842 listées dans
  `docs/screenshots/README.md`.

## Lot 7 Langages — suite 0.1.829 : JVM etendue et md2html C++

Tout le code de cette etape est ecrit pour ce depot (MIT) : `src/user/jvm.cpp`
(champs statiques, `switch`/`lookupswitch`, tableaux, methodes `String`,
`Integer.parseInt`/`toString`, `Math`, `System.err`/`exit`, `instanceof`),
`tools/java/TextStats.java` et `lib/java/textstats.jar`, `src/user/md2html.cpp`
et `src/user/cxx/md_core.hpp`. Aucune bibliotheque tierce nouvelle n'entre
dans l'ISO.

| Contenu | Origine | Licence |
| --- | --- | --- |
| `tools/java/TextStats.java`, jar `lib/java/textstats.jar` (outil interne Java : statistiques de texte, `switch`, tableaux, chaines) | Sources WindClone (MIT), compilees avec **Eclipse Temurin JDK 17** (`javac`/`jar`) d'Eclipse Adoptium / Eclipse Foundation ; outil de compilation seulement, non livre dans l'ISO ; le jar ne contient que notre classe | MIT |
| Moteur JavaScript Duktape (deja embarque pour `/bin/js` et le navigateur) | Duktape authors (Sami Vaarala et contributeurs) | MIT, `vendor/duktape/LICENSE.txt` |
| JVM `/bin/java` et convertisseur Markdown C++ `/bin/md2html` | Equipe WindClone, ecrit pour ce depot ; aucune ligne reprise d'OpenJDK, de HotSpot ou d'un autre projet | MIT |

Claude (Anthropic) est credite comme co-auteur des commits de cette etape.
## Lot jeux et compatibilite .exe 0.1.838

- **SQLite 3.55.0** : client en ligne de commande `sqlite3.exe` (Windows x64),
  domaine public (auteur D. Richard Hipp et contributeurs). Construit depuis
  l'amalgamation officielle <https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip>
  (archive sha256 `c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782`)
  avec mingw-w64/UCRT (`-Os`, fonctionnalites shell reduites, shims UCRT
  locaux pour les appels absents de WIN32.DLL) afin de tenir dans l'initrd sans
  affamer les autres applications libres en RAM 512 Mio. Binaire livre
  `resources/freeware/sqlite3.exe` (sha256
  `90629782c758f6afe51cb718c93717b19de0b27bd74524e5c85f6a6633de2804`,
  907 264 octets) ; texte de licence dans
  `resources/freeware/sqlite3-LICENSE.txt`.
- Les correctifs Win32 (registre en noyau, tas, E/S positionnees,
  `ReadFile` sur tube, PEB/parametres de processus), le solitaire (annulation
  `U`, sauvegarde et reprise du plateau) et les tests associes sont du code
  original WindClone sous licence MIT.
- Captures PNG reelles de QEMU sur l'ISO 0.1.838 :
  `captures/freeware-sqlite-01.png` a `04.png` et
  `captures/solitaire-0.1.838.png` / `solitaire-0.1.838-2.png`.

## Lot navigateur 0.1.847 (issue #262)

- Aucun fichier tiers nouveau n'a été ajouté ce lot. Le client HTTP/2 du
  navigateur réutilise le client HTTP/2/HPACK/BearSSL du lot cmd 19 (0.1.810)
  déjà présent dans le noyau (`src/kernel/net/{tls.c,hpack.c,http.c}`), sans
  nouvelle dépendance. Duktape (MIT), gumbo-parser 0.10.1 (Apache-2.0),
  libcss/libparserutils/libwapcaplet (NetSurf, MIT), BearSSL (MIT) et dav1d
  (BSD-2-Clause) sont déjà crédités plus haut.
- Le code ajouté (pages internes `edge://`, menu « À propos de WindClone »,
  mémoire paresseuse du navigateur, journaux et tests) est du code original
  WindClone sous licence MIT. Claude (Anthropic) et Freebuff sont crédités
  comme co-auteurs des commits de ce lot.
- Captures PNG réelles de QEMU sur l'ISO 0.1.847 (vérifiées à l'œil) :
  `captures/gap-before/before-{edge-version,about-submenu}.png` (ISO publiée
  v0.1.841), `captures/gap-after/after-{edge-version,about-submenu}.png`
  (ISO 0.1.847), et les captures des scénarios rejoués (`edge-v2-*.png`,
  `edge-v2-real-*.png`, `edge-fidelite-*.png`, `edge-forms-*.png`,
  `navigateur-lot2-*.png`, `navigateur-lot3-*.png`).

## Lot cmd 0.1.845 (issue lot 20)

- Aucun fichier tiers nouveau n'a été ajouté ce lot. Le multiplexage HTTP/2
  étendu réutilise HPACK/BearSSL/trames du lot cmd 19 (0.1.810) déjà
  crédités plus haut (BearSSL MIT, tables RFC 7541 comme données
  normatives). Le code ajouté (pipes/redirections par étage, options curl
  `-d`/`-T`/`-C`/`-I`/proxy en multiplex, structures batch `goto` en bloc,
  blocs imbriqués, `setlocal`, expansion retardée, `call :label`, `for /f
  tokens=*`) et les tests sont du code original WindClone sous licence MIT.
- Captures PNG réelles de QEMU sur l'ISO 0.1.845 (vérifiées à l'œil) :
  `captures/cmd-lot20.png`, `captures/cmd-lot20b.png`,
  `captures/cmd-lot20mux.png`, avec journaux `captures/cmd-lot20*.log` et
  `captures/cmd-lot20-server.log`.

## Lot base Unix 0.1.850 (issue #270)

- Aucun fichier tiers nouveau n a ete ajoute ce lot. Les outils et le noyau
  modifie (`PROC_ENV_MAX`, pipes, `set -u`, `test`/`[`, `pgrep` ERE, `du -L`)
  sont du code original WindClone sous licence MIT ; le moteur d ERE partage
  `src/user/uregex.h` existait deja (lot 0.1.823) et aucune dependance
  externe n a ete ajoutee.
- Captures PNG reelles de QEMU sur l ISO 0.1.850 (verifiees a l oeil,
  terminal ouvert) : `captures/*-0.1.850.png` pour les 18 suites Unix
  rejouees (coreutils, unixbasecmd, unixbgjobs, unixfifo, unixpkgadd,
  unixpkupgrade, unixusers, unixcronat, unixfat, unixfs2, unixsh2, unixcu2,
  unixmem2, unixpkg2, shelltest, texttools, pkgtop, find). Les 18 suites et
  `test-python.py` (72 marqueurs) ont aussi ete rejoues rc=0 sur l ISO
  telechargee de la release GitHub v0.1.850 (sha256
  `cf7b6335cffd7ac12341d225e989e989f35df0ab1e1f6222c985257bbaec28d2`).

## Lot WinCraft 0.1.852 (issue #273)

- Aucun fichier tiers nouveau ce lot : les modifications de rendu
  (`src/kernel/ui/games/wincraft_draw.inc`, `src/kernel/ui/games/wincraft.c`)
  et les scripts de capture (`tools/shots/wincraft-rendu-shots.py`,
  `tools/shots/wincraft-851-shots.py`) sont du code original WindClone sous
  licence MIT. Les textures restent les tuiles 16x16 Rosources CC0 et
  procédurales déjà créditées plus haut; aucun fichier Mojang.
- Captures PNG réelles de QEMU sur l'ISO 0.1.852 (vérifiées à l'œil) :
  `docs/screenshots/wincraft-0.1.852-*.png` et les avant/après
  `wincraft-0.1.852-avant-*.png`, avec les journaux
  `captures/wincraft-0.1.852-{shots,avant}.log`.
- Release GitHub v0.1.852 publiée : ISO `windclone-v0.1.852.iso` (sha256
  `40e75f97893beb426cdf8ba50ceffd9435d2072706261534a4bf9ecdda1feff8`),
  `SHA256SUMS`, `update.wcup`, `update.wcup.sha256`, `version.txt` ;
  `sha256sum -c` OK. Suites rejouées sur l ISO téléchargée : fidelite 59/0
  rc=0, cheats 36/0 rc=0, redstone 19/0 rc=0, worlds 22/0 rc=0, cycle 29/0
  rc=0, 3d 13/0 rc=0, world 22/0 rc=0, tools 19/0 rc=0, wincraft-test 165/0
  rc=0 (2e passe ; 1re passe 159/2 flake de clic), test-python 72 marqueurs
  rc=0 ; `toybox_tests.sh` 77 ok rc=0, `tar_tests.sh` 261/0 rc=0,
  `make test-cxx` rc=0.

## Lot jeux et compatibilite .exe 0.1.856 (issue #278)

- **NASM 2.16.03** — The NASM Authors, licence 2-clause BSD (simplified BSD),
  <https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/> : binaire officiel
  Windows x64 non modifie `resources/freeware/nasm.exe` (510 880 octets,
  sha256 `a93276636266516421cc9b422f47476c21f7a2949f1ae251556b2f1d33a3be04`),
  source `resources/freeware/nasm-2.16.03-source.tar.xz` (desarchive :
  `nasm-2.16.03/LICENSE`), licence `resources/freeware/nasm-LICENSE.txt`,
  copie dans `/apps/nasm.exe` par `tools/build/mkinitrd.sh`, fichier de test
  `rootfs/tmp/nasm-test.asm` ecrit pour ce depot. Assembleur x86-64 libre
  execute par WindClone (`nasm.exe -v` puis `-f bin`), teste par
  `tools/tests/freeware-test.py` (capture `captures/freeware-nasm-01.png`).
- **picol 2** — Salvatore Sanfilippo (antirez), licence BSD-3-Clause,
  <https://github.com/antirez/picol> : interpreteur Tcl en C, source
  `resources/freeware/picol/picol.c` (non modifie) et demarrage
  `resources/freeware/picol/crt.c` (MIT WindClone, `mainCRTStartup` -> main
  + `ExitProcess`, shims `strtod`/`isupper`), licence
  `resources/freeware/picol-LICENSE.txt`, binaire
  `resources/freeware/picol.exe` (25 274 octets, sha256
  `06b290446fba782b64e0869d586458b6234ec447a92abe738e6fba16bedffb56`), copie
  dans `/apps/picol.exe` par `tools/build/mkinitrd.sh`,
  script `rootfs/tmp/picol-test.tcl`. Execute par WindClone
  (`picol.exe /tmp/picol-test.tcl` -> `hello windclone`, `n=6`), teste par
  `tools/tests/freeware-test.py` (capture `captures/freeware-picol-01.png`).
- Code ajoute (OVERLAPPED asynchrone et stubs Win32 completes dans
  `src/kernel/compat/win32/`, 23 fonctions UCRT, tests `HelloCompat.exe
  asyncio/stubs`, sections 19 et 20 de `test-pe.py`) : code original
  WindClone sous licence MIT ; aucun fichier tiers nouveau hors NASM.
- Captures PNG reelles de QEMU sur l'ISO 0.1.856 (verifiees a l'oeil) :
  `captures/freeware-nasm-01.png`, `captures/solitaire-0.1.856-jeu.png` ;
  captures Solitaire renommees avec la version publiee
  `captures/solitaire-0.1.856.png` et `captures/solitaire-0.1.856-2.png`.
  unixmem2, unixpkg2, shelltest, texttools, pkgtop, find).

## Lot WinCraft 0.1.855 (montagnes, blazes, pathfinding, lumière, sauvegarde)

- **Aucun nouvel asset externe.** Les textures du blaze (tête, corps, tiges)
  sont dessinées par `tools/assets/mkwcmobs.py` (`blaze_tile`, palette propre)
  et publiées sous **CC0 1.0**, comme le reste du projet ; le son `mob_blaze`
  réutilise l'échantillon CC0 1.0 `creature_monster_04.ogg` déjà crédité plus
  haut (banque OpenGameArt), décodé par `tools/assets/mkwcsfx.py`.
- Les autres mobs, blocs, sons et textures restent ceux crédités dans les
  lots précédents (Rosources, ambientCG, OpenGameArt, CC0 1.0 / CC-BY selon
  les entrées ci-dessus).
- Les biomes des montagnes, le relief, le pathfinding et les règles de
  lumière sont du code original du projet (MIT), sans emprunt externe.
## Noyau 0.1.843 : tas par slabs/page et buddy par zones

- Aucun code tiers n'est copie dans ce lot : `src/kernel/mm/kmalloc.c`,
  `src/kernel/mm/buddy.c` et leurs en-tetes sont ecrits pour WindClone (MIT).
  Les idees generales sont classiques et creditées : slabs et retour des pages
  d'un slab vide au buddy (allocateurs par slabs des noyaux libres, Linux
  `mm/slub.c` / BSD `uma`), zone large en pages gerees par le buddy avec
  descripteurs hors du bloc (Linux `vmalloc`/`page_alloc`), listes libres
  buddy separees par zone physique (`ZONE_DMA` / `ZONE_NORMAL` de Linux
  `mm/page_alloc.c`), ordres superieurs et coalescence immediate avec le
  jumeau (buddy de Linux et des BSD). Les noms de fonctions et le code sont
  originaux ; aucun fichier de ces projets n'est present dans le depot pour
  ce lot.
- Le banc `heapbench` et ses metriques de gaspillage interne / fragmentation
  par zone sont du code original WindClone, comme les ajustements du scenario
  `modtest` (`tools/qemu/qemu-desktop.py`).
- Le test Doom (`tools/tests/test-pe-seh.py`) utilise toujours Freedoom
  (`resources/games/freedoom1.wad`) et les ressources deja creditées plus
  haut ; les aides `click_left_until` et `doom_walk_to` sont originales et ne
  changent pas le jeu.
- Claude (Anthropic) est credite comme co-auteur du commit de ce lot.

## Lot cmd 0.1.862 (lot 21 : -L multiplexe, flux et tailles curl, set /a compose, tubes etendus)

- Aucune nouvelle ressource tierce : uniquement du code original WindClone
  (licence MIT) dans `src/kernel/ui/desktop/shell.c`,
  `shell_seta17.inc`, `src/kernel/net/tls.c`, `net.c` et leurs en-tetes.
  Le client HTTP/2 continue d'utiliser le code HPACK/BearSSL deja credite
  plus haut (meme depot, memes licences).
- Scripts de preuve `rootfs/tmp/lot21.bat`, `lot21mux.bat` et serveur de
  test Python `tools/tests/cmd-test.py` (ecrits pour ce depot).
- Captures PNG reelles de QEMU sur l'ISO 0.1.862 (verifiees a l'oeil) :
  `captures/cmd-lot21.png`, `captures/cmd-lot21mux.png`.

## Lot WinCraft 0.1.863 (rendu : eau et lave qui défilent, ombres douces, ciel du Nether)

- Aucune ressource tierce nouvelle : le lot ne touche que du code original
  WindClone (licence MIT) dans `src/kernel/ui/games/wincraft_draw.inc` et
  `src/kernel/ui/games/wincraft.c`, plus le script de capture
  `tools/shots/wincraft-863-shots.py` et le journal de profil.
- Les textures restent les tuiles 16x16 Rosources (Richie Bendall, CC0 1.0) et
  les tuiles procédurales dérivées déjà créditées plus haut ; la fumée et les
  braises du Nether sont calculées à partir de la carte de densité
  `wcenv_clouds` (Rosources, CC0 1.0) et d'un hachage interne, sans nouvelle
  image. Aucun fichier Mojang.
- Captures réelles de QEMU sur l'ISO 0.1.863 (vérifiées à l'œil) :
  `docs/screenshots/wincraft-0.1.863-{eau-a,eau-b,ombres,nether-a,nether-b}.png`
  et paires avant/après `wincraft-0.1.863-avant-{eau,ombres,nether}.png`.
## Lot WinCraft 0.1.882 (arc, flèches, ficelle et plume)

- **Nouvelles textures d'objets** : `resources/games/wincraft/textures/`
  reçoit `bucket_empty.png`, `bucket_water.png`, `bucket_lava.png`,
  `flint.png`, `flint_and_steel.png`, `quartz.png`, `bow_standby.png`,
  `arrow.png`, `string.png`, `feather.png`, copies exactes des PNG 16×16
  `assets/minecraft/textures/items/<nom>.png` du pack **Rosources**
  (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, branche `development`,
  Richie Bendall), licence **CC0 1.0 Universal** (texte dans
  `resources/games/wincraft/LICENCE-Rosources.txt`, provenance dans
  `resources/games/wincraft/NOTICE.md`). Aucun dessin maison : les anciennes
  icônes de seau, de silex, de briquet et de quartz dessinées par programme
  sont supprimées ; `tools/assets/mkwctex.py` cuit les 49 icônes dans
  `src/kernel/ui/games/wctex_data.h`.
- **Code** : arc, flèche, ficelle, plume, recettes, tir chargé, collisions de
  la flèche du joueur, butins des mobs et libellés français sont du code
  original WindClone (MIT), sans emprunt externe. Aucune nouvelle ressource
  sonore : le tir de l'arc réutilise le son `arrow` (OpenGameArt, CC0 1.0)
  déjà crédité.
- **Captures** : `docs/screenshots/wincraft-0.1.882-arc.png` (QEMU réel,
  arc tendu devant un villageois ; journal de capture : `bow draw`,
  `bow shot charge=90 dmg=8`, `player arrow hit villager dmg=8`,
  `mob hurt villager hp=12`).
- Claude (Anthropic) et Freebuff sont co-auteurs du commit de ce lot.

## Lot WinCraft 0.1.888 (arc, mêlée, armure, bouclier, enchantement)

- **Nouvelles textures** : `resources/games/wincraft/textures/` reçoit
  `leather.png`, `shears.png`, `blaze_rod.png`, `blaze_powder.png`,
  `book.png`, `lapis.png`, `shield.png`, `bow_pulling_0.png`,
  `bow_pulling_1.png`, `bow_pulling_2.png`, les 12 pièces d'armure
  (`leather_/iron_/diamond_` + `helmet/chestplate/leggings/boots.png`),
  `enchanting_table_top.png` et `enchanting_table_side.png`. Sources :
  - copies exactes des PNG du pack **Rosources**
    (https://github.com/bshuler/Rosources, commit
    `34750d94af81dedf25aab2642b97da24f494e12e`, branche `development`,
    Richie Bendall, licence **CC0 1.0 Universal**, texte dans
    `resources/games/wincraft/LICENCE-Rosources.txt`) :
    `items/book_normal.png` -> `book.png`, `items/dye_powder_blue.png` ->
    `lapis.png` (seule icône bleue du pack, pas d'icône lapis dédiée),
    `entities/armor/*` pour l'armure, `blocks/enchanting_table_top.png` et
    `blocks/enchanting_table_side.png` pour la table ;
  - `shield.png` est dérivé de `entity/shield_base.png` du même pack
    (réduction 64x64 -> 16x16 au plus proche voisin par
    `tools/assets/mkwctex.py`) ;
  - `bow_pulling_0/1/2.png` viennent de `items/bow_pulling_*` du pack et
    sont cuits dans la table séparée `wctex_extra`
    (`WCTEX_EXTRA_COUNT 3`), ce ne sont pas des icônes d'objets.
  Provenance dans `resources/games/wincraft/NOTICE.md` ; aucune image
  Mojang.
- **Code** : durabilité de l'arc, arc tendu, flèches plantées dans un mob,
  cisaillement du mouton (laine + plume), poudre de Blaze, mêlée (coup
  critique, recul), armure, bouclier, table d'enchantement (Puissance,
  Protection), expérience, commandes de test (`/armor`, `/xp`,
  `/enchanttest`) : code original WindClone (MIT). Aucune nouvelle ressource
  sonore (sons CC0 OpenGameArt déjà crédités réutilisés).
- **Documentation** : `docs/games/WINCRAFT.md` (section 0.1.888),
  `docs/dev/COORDINATION.md`, cette page ; capture
  `docs/screenshots/wincraft-0.1.888-enchant.png` (QEMU réel).
- Claude (Anthropic) et Freebuff sont co-auteurs du commit de ce lot.

## Lot fidélité Windows 11 0.1.867 (Liens rapides, jumplist clavier, menus FR/EN, dialogues)

- Aucun fichier tiers nouveau n'a été ajouté. Le lot réutilise uniquement
  les ressources libres déjà présentes dans le dépôt : les icônes 16 px des
  Liens rapides (`WC_ICON_TERMINAL`, `WC_ICON_EXPLORER`, `WC_ICON_SEARCH`,
  `WC_ICON_SETTINGS`, `WC_ICON_SYSTEM`, `WC_ICON_NETWORK`, `WC_ICON_DESKTOP`,
  `WC_ICON_POWER`) proviennent du pack Windows propre au projet
  (`resources/icons/windows/`, artwork Microsoft, pack
  HaydenReeve/WindowsIcons déjà crédité) ; les textes de l'interface
  utilisent la police Selawik (Microsoft, SIL OFL 1.1,
  `resources/fonts/selawk.ttf`) et les glyphes Segoe Fluent Icons (Microsoft)
  déjà présents. Aucun dessin, texte ou son tiers n'a été copié pour ce lot.
- Le logo du bouton Démarrer (`WC_ICON_START`) reprend la géométrie de
  `docs/windows-logo.svg` (Windows_logo_-_2021.svg, Wikimedia Commons,
  domaine public, déjà crédité dans la section README 0.1.809) ; il est
  rasterisé en ICO par `tools/assets/mkfreeicons.py` depuis
  `resources/icons/free/start/sources/start.svg`. Les 14 glyphes de la barre
  d'outils du navigateur restent les glyphes Segoe Fluent Icons (Microsoft)
  déjà crédités ; aucun fichier tiers nouveau n'est ajouté pour ce lot.
- Captures réelles QEMU sur l'ISO WindClone 0.1.867 listées dans
  `docs/screenshots/README.md`.

## Lot base Unix 0.1.868

- Tout le code ajoute pour ce lot est original WindClone (licence MIT,
  SPDX-License-Identifier: MIT) : classes POSIX/UTF-8 du shell
  (`src/user/sh_core.h`, `src/user/sh.c`), `override` et `define` calcule
  (`src/user/make_core.h`), `do/while`, `length(tableau)` et redirections de
  `print`/`printf` (`src/user/awk_core.h`, `src/user/awk.c`), classes grecques
  et cyrilliques (`src/user/locale_utf8.h`), lignes longues de `uniq`/`cut`
  (`src/user/cu.c`) et membres gzip concatenes (`src/user/gzip_core.h`,
  `src/user/gzip.c`). Aucun fichier tiers nouveau n'est repris ; les
  comportements de reference sont ceux de POSIX/GNU make, awk, gzip et des
  classes locales.
- Auteurs : Buffy (Freebuff) et Claude, co-auteurs du commit.
- Aucune capture ni resultat QEMU nouveau pour ce lot : les scripts
  `rootfs/tmp/shelltest.sh`, `texttest.sh` et `coreutilstest.sh` sont mis a
  jour mais QEMU, xorriso et nasm ne sont pas disponibles dans cet
  environnement.

## Lot 7 Langages — suite 0.1.869 : C++ STL, Rust slices, assembleur, Python math et Java

Tout le code de cette étape est ecrit pour ce depot (MIT) :

| Contenu | Origine | Licence |
| --- | --- | --- |
| `src/user/cxx/stl.hpp`, `src/user/cxx/exception.hpp`, `src/user/cxxstl.cpp`, `tests/cxx/cxx_stl_test.cpp` (sous-ensemble STL freestanding, templates, exceptions) | Equipe WindClone, ecrit pour ce depot ; aucune ligne de libstdc++ reprise | MIT |
| `src/kernel/rust/wc_slice.rs` (traits, iterateurs et slices no_std, 5 tests dans `make test-rust`) | Equipe WindClone, ecrit pour ce depot | MIT |
| `src/kernel/arch/x86/string_asm.asm` (`memchr` REPNE SCASB), `src/kernel/arch/x86/asmproof.c` | Equipe WindClone, ecrit pour ce depot | MIT |
| `tools/java/BaseRuntime.java` et jar `lib/java/baseruntime.jar` (classes de base du runtime Java : String, StringBuilder, Character, Integer, Long, Math, System.arraycopy) | Sources WindClone (MIT) compilees avec **Eclipse Temurin JDK 17** (`javac`/`jar`) d'Eclipse Adoptium / Eclipse Foundation ; outil de compilation seulement, non livre dans l'ISO ; le jar ne contient que notre classe | MIT |
| `vendor/micropython/ports/windclone/math.c` et en-tetes du port (module `math` de MicroPython active, fonctions libm manquantes) | Port WindClone ecrit pour ce depot ; le coeur MicroPython 1.24.1 (MIT, Damien P. George et contributeurs) est deja credite ci-dessus | MIT |
| `src/user/jvm.cpp` (classes de base JVM : StringBuilder, String, Character, Integer, Long, Math, System.arraycopy, `ldc2_w` et `long` en concatenation) | Equipe WindClone, ecrit pour ce depot ; aucune ligne reprise d'OpenJDK, de HotSpot ou d'un autre projet | MIT |

Aucune bibliotheque tierce nouvelle n'entre dans l'ISO : Duktape (deja
credite), MicroPython (deja credite) et le JDK Temurin (outil de compilation
seulement, deja credite au lot 0.1.829) sont reutilises tels quels.
Claude (Anthropic) est credite comme co-auteur des commits de cette etape.


## Lot applis Windows 11 0.1.872 (dialogues Ouvrir / Enregistrer sous, menus Explorateur et terminal, écran Arrêter ou se connecter)

- Aucun fichier tiers nouveau n'a été ajouté au dépôt ni à l'ISO. Le lot
  réutilise uniquement les icônes libres déjà créditées (`WC_ICON_*`, pack
  Windows/WindowsIcons du projet, ICO libres du dépôt) et la police Selawik
  (Microsoft, SIL OFL 1.1) avec les glyphes Segoe Fluent Icons (Microsoft)
  déjà présents.
- Les nouveaux textes d'interface (clés `exp_ctx_*`, `term_ctx_*`,
  `power_screen_*`, `dlg_*`) et le code associé
  (`src/kernel/ui/desktop/{i18n,explorer,desktop}.c`,
  `src/kernel/ui/apps/{notewin,paint,wordpad}.c`,
  `src/kernel/drivers/keyboard.c`, `src/kernel/include/{desktop,version}.h`)
  sont originaux WindClone (MIT, SPDX-License-Identifier: MIT) ; aucune
  icône, image ou ressource tierce n'a été copiée.
- Auteurs : Buffy (Freebuff) et Claude, co-auteurs du commit.
- Captures réelles QEMU sur l'ISO WindClone 0.1.872 listées dans
  `docs/screenshots/README.md` et `captures/w11-872-*.png`.
## Base Unix 0.1.873 (issue #294)

- Aucun code tiers n'a ete ajoute au depot ni a l'ISO pour ce lot : les
  implementations (`locale_utf8.h`, `awk_core.h`/`awk.c`, `make_core.h`,
  `cu.c`, `sh.c`) et les tests sont ecrits pour ce depot (MIT).
- Outils hotes utilises seulement pour la verification, non livres :
  GNU coreutils 9.4 (`od`) comme reference de comparaison des 204 cas, et
  le shell `/bin/sh` (dash) pour les cas differentiels.
- Aucune nouvelle capture ni ressource graphique.

## Base Unix 0.1.875 (issue #294)

- Aucun code tiers ajoute : les correctifs `sh.c`, `cu_core.h` (`tr '\0'`)
  et le shim hote `tests/host/wc_host.c` (`SYS_FCNTL`/`WC_F_GETFD`) sont du
  code original WindClone (MIT). Aucune nouvelle capture ni ressource.

## Base Unix 0.1.876 (issue #294)

- Aucun code tiers ajoute : correction de la regle Makefile
  `build/apps/HelloModA.dll` (code original WindClone, MIT). Aucune nouvelle
  capture ni ressource.

## Base Unix 0.1.877 (issue #294)

- Aucun code tiers ajoute : augmentation de `SH_LIST_ITEMS` dans `sh.c` et
  mise a jour des tests, code original WindClone (MIT). Aucune nouvelle
  capture ni ressource.

## Base Unix 0.1.878 (issue #294)

- Aucun code tiers ajoute : condition `RK_BEGIN` dans `awk.c` (comportement
  POSIX documente par la specification awk), code original WindClone (MIT).

## Base Unix 0.1.879 (issue #294)

- Aucun code tiers ajoute : correction de `cub_printf` (`%s` emis directement)
  dans `cu_core.h`, code original WindClone (MIT).

## Base Unix 0.1.880 (issue #294)

- Aucun code tiers ajoute : correction de `g_in.argi` dans `awk.c` (lecture
  stdin sans fichier), code original WindClone (MIT).

## Lot cmd 0.1.884 (issue #298)

- Aucun code ni aucune ressource tiers ajoutes : lecture sur le tas de
  `findstr`/`for /f`, entree redirigee 64 Kio, `set /a` cible distincte et
  `curl -d @fichier` sont du code original WindClone (MIT).
- Outils de test seulement, non distribues dans l'ISO : QEMU 8.2.2,
  NASM 2.16.01, xorriso 1.5.6, rustc 1.75.0 et GCC mingw-w64 13.2.0
  (paquets Ubuntu 24.04 extraits dans `/tmp/wc-tools`, hors depot).

## Lot WinCraft 0.1.887 (issue #300)

- Aucun code ni aucune ressource tiers ajoutes : eclairage lisse par coin
  (ciel + blocs, occlusion ambiante), brouillard de distance et
  echantillonnage SSAA bilineaire au mip 0 sont du code original WindClone
  (MIT) dans `src/kernel/ui/games/wincraft_draw.inc` et
  `src/kernel/ui/games/wincraft.c`. Les captures avant/apres
  (`docs/screenshots/wincraft-0.1.887-*.png`), le script
  `tools/shots/wincraft-887-shots.py` et les journaux
  `captures/wincraft-0.1.887-*.log` / `-prof.txt` ainsi que
  `captures/wincraft-0.1.863-wincraft-test*.log` sont produits par
  WindClone (MIT). Les textures restent le pack Rosources CC0 credite plus
  haut ; aucun fichier Mojang n'est inclus.

## Lot jeux et compatibilite .exe 0.1.895 (issue #304)

- **c4** — « C in four functions » de Robert Swierczek, licence GPL-2.0,
  <https://github.com/rswier/c4> : compilateur C minimal (528 lignes) en
  source non modifiee `resources/freeware/c4/c4.c` (sha256
  `b2c79e0dba1413faffdcce3a755aa3f2be44a95cfb9ef702a014ec6f3d203fef`), licence `resources/freeware/c4-LICENSE.txt`, demarrage et
  shims `open/read/close` vers UCRT `resources/freeware/c4/crt.c` (MIT
  WindClone) ; binaire `resources/freeware/c4.exe` (22 139 octets, sha256
  `6ae03044f7cbe35d820ca5d6c9b25240d411f2aea15146d8b0335b576f9232fc`,
  importe `WIN32.dll` seul), copie dans `/apps/c4.exe` par
  `tools/build/mkinitrd.sh` ; exemple `rootfs/tmp/c4-test.c` (boucle C ->
  `c4 sum=10`, `exit(0) cycle = ...`), teste par `tools/tests/freeware-test.py`
  (capture `captures/freeware-c4-01.png`).
- Aucun autre code tiers ajoute pour ce lot : LISTBOX/LISTVIEW, dialogues
  communs et enfants, barres de defilement, `StretchBlt`/`AlphaBlend`/
  `TransparentBlt`/`SaveDC`/`RestoreDC`, tests `hello_compat.c` et
  `test-pe.py` sont du code original WindClone sous licence MIT.

## Lot WinCraft 0.1.893 (lapis, verrues, table à 3 offres, armure sur le bras)

- **Aucune nouvelle ressource libre** : les tuiles du minerai de lapis
  (teinte bleue de la tuile `iron_ore` CC0), de la verrue du Nether
  (teinte cramoisie de la tuile `tall_grass` CC0) et son icône d'objet,
  ainsi que les bandes d'armure du bras (teintes de la tuile de bras CC0
  `wchand_arm`) sont dérivées par calcul des PNG déjà présents du pack
  **Rosources** (commit `34750d94af81dedf25aab2642b97da24f494e12e`,
  licence **CC0 1.0 Universal**, texte dans
  `resources/games/wincraft/LICENCE-Rosources.txt`). Le bandeau de la
  table d'enchantement et l'écran à 3 offres sont dessinés par le moteur
  (rectangles et texte), sans image externe.

## Base Unix 0.1.894 (issue #315)

- Aucun code ni aucune ressource tiers ajoute : les corrections de
  `src/user/sh.c` (parametres speciaux en accolades, `$$` stable en
  sous-shell, quoting des mots `${v:-word}`/`${v:+word}`, `$@` non quote,
  globbing apres expansion, offsets arithmetiques, scanner here-doc
  `$(...)`/`${...}`, here-string sans fuite de fichier temporaire, listing
  `trap`, code de sortie du trap EXIT, reinitialisation des traps dans les
  sous-shells) et les tests `tests/host/sh_tests.sh`,
  `rootfs/tmp/shelltest.sh` sont du code original WindClone (MIT).
- Verification differentielle seulement, sans code copie : comparaison de
  comportements avec `/bin/sh` (dash) et `bash --posix` sur l'hote pendant
  la mise au point. Outils de test non distribues dans l'ISO : QEMU,
  xorriso, dash et bash de l'hote.

## Base Unix 0.1.896 (issue #315)

- Aucun code ni aucune ressource tiers ajoute : le correctif du scan
  `$(...)` dans `hd_prepare`, `copy_seq_balanced`, `expand_dollar` et
  `hd_expand_stream` (`src/user/sh.c`) et le controle
  `sh_heredoc_cmdsub_case_nested` (`tests/host/sh_tests.sh`) sont du code
  original WindClone (MIT).

## Base Unix 0.1.897 (issue #315)

- Aucun code ni aucune ressource tiers ajoute : correction du test
  `rootfs/tmp/shelltest.sh` (`trap_term_real`, `trap_int_real`,
  `trap_ignore` via un sh enfant) et de la documentation, code original
  WindClone (MIT).

## Base Unix 0.1.902 (issue #315)

- Aucun code ni aucune ressource tiers ajoute : corrections des attentes et
  de la boucle du test `rootfs/tmp/shelltest.sh`, code original WindClone
  (MIT).

## Navigateur 0.1.920 (issue #383)

- Aucun code ni aucune ressource tiers ajoute : l'isolation des iframes
  (`src/browser/iframe_child.inc`, `br_js_set_viewport()`/
  `br_js_last_stats()` dans `src/browser/js/browser_js.c`) et le test
  `tools/tests/edge-render3.py` sont du code original WindClone (MIT). Duktape
  (MIT) et gumbo-parser (Apache-2.0) restent les seules briques tierces du
  navigateur, deja creditees ci-dessus.

## Lot cmd 0.1.963 (issue #542)

- Aucun code ni aucune ressource tiers ajoute : modifications originales
  WindClone (MIT) dans `src/kernel/ui/desktop/shell.c`, `src/kernel/net/net.c`,
  `src/kernel/net/tls.c`, `src/kernel/include/version.h`, scripts et donnees
  de test `rootfs/tmp/lot24*`, `tools/tests/cmd-test.py` et captures
  `captures/cmd-lot24.png` / `captures/cmd-lot21mux-962.log`. Le serveur h2
  des tests reste du code Python standard original.

## Lot cmd 0.1.932 (issue #409)

- Aucun code ni aucune ressource tiers ajoute : modifications originales
  WindClone (MIT) dans `shell.c`, `shell_findstr16.inc`, `net.c`, `tls.c`,
  scripts et donnees de test `rootfs/tmp/lot23*` et `cmd-test.py`. Le
  serveur de test h2 reste du code de test original (Python standard).
- Correctif memoire 0.1.932 (fusion main 0.1.927) : tampon audio PCM alloue
  au premier usage dans `src/kernel/kernel/syscall.c` et `exec_tmp` AP
  alloue par `kmalloc` dans `src/kernel/sched/proc.c`, code original
  WindClone (MIT), comportement inchange.
## Lot WinCraft 0.1.935 (issue #379)

- Aucun code ni aucune ressource tiers ajoutes : couleur de lumiere par
  face et brouillard a 64 % sont du code original
  WindClone (MIT) dans `src/kernel/ui/games/wincraft.c` et
  `src/kernel/ui/games/wincraft_draw.inc`. Les captures avant/apres
  (`docs/screenshots/wincraft-0.1.935-*.png`), le script
  `tools/shots/wincraft-935-shots.py` et les journaux
  `captures/wincraft-0.1.935-*` sont originaux (MIT).
- Outils de test seulement, non distribues dans l'ISO : QEMU 8.2.2,
  NASM 2.16.01, xorriso 1.5.6, GCC mingw-w64 13 win32 et outils dosfstools
  / mtools (paquets Ubuntu 24.04 extraits dans `/tmp/wc911/tools`, hors
  depot) ; Linux KVM de l'hote pour les tests.

## Lot navigateur 0.1.943 (issue #478)

- Aucun code ni aucune ressource tiers ajoute : le support `<dialog>` dans
  `src/browser/render/browser_gfx.c`, le test `tools/tests/edge-render3.py`
  et les captures `docs/screenshots/render3-*` sont du code original
  WindClone (MIT). Duktape (MIT), gumbo-parser (Apache-2.0) et libcss /
  libparserutils / libwapcaplet (MIT) restent les seules briques tierces du
  navigateur, deja creditees ci-dessus.
## Lot WinCraft 0.1.943 (Fortune, Toucher de soie, verrue replantable)

- **Aucune nouvelle ressource libre** : pas de nouvelle image ni de nouveau
  son. Les captures `docs/screenshots/wincraft-0.1.943-enchanter.png` et
  `wincraft-0.1.943-armor.png` sont des captures d'écran du jeu, qui
  n'utilise que les ressources déjà créditées ci-dessus (pack Rosources,
  CC0 1.0 Universal, et le travail propre du projet).

## Lot WinCraft 0.1.944 (alambic et potions)

- Aucune nouvelle ressource externe : l'alambic est un eclaircissement de la
  tuile cobblestone CC0 deja creditee (Rosources), et les icones de fioles,
  de sucre, de larme de Ghast et de poudre de redstone sont des sprites
  16x16 proceduraux ecrits dans le code (`item_tex`), comme le levier et la
  torche de redstone.
- Les captures `docs/screenshots/wincraft-0.1.944-inventory.png` et
  `wincraft-0.1.944-alambic.png` sont des captures d'ecran du jeu, qui
  contient le monde, les mobs et l'interface dessines par WinCraft a partir
  des ressources CC0 deja listees ci-dessus.

## Lot noyau/base Unix 0.1.947 (memoire)

- Aucun code ni aucune ressource tiers ajoute : la sauvegarde disque en flux
  (`src/kernel/drivers/disk.c`) et le flou de fond paresseux
  (`src/kernel/ui/desktop/desktop.c`) sont du code original WindClone (MIT).

## Lot noyau/base Unix 0.1.949 (rm/trash, ulimit, login home)

- Aucun code ni aucune ressource tiers ajoute : les correctifs de
  `src/user/trash_api.h`, `src/user/rm.c`, `src/user/sh.c`, `src/user/account.h`,
  `src/user/awk_core.h`, `src/kernel/sched/proc.c`, `src/kernel/fs/vfs.c`,
  `src/kernel/fs/fat.c` et `src/kernel/include/fat.h` sont du code original
  WindClone (MIT).
## Lot WinCraft 0.1.948 (villageois et echanges)

- Aucune nouvelle ressource externe : l'icone d'emeraude est un sprite
  16x16 procedural ecrit dans le code (`item_tex`), comme les fioles et la
  poudre de redstone ; le villageois reutilise le modele 3D et la texture
  16x16 deja presents et credites ci-dessus.
- La capture `docs/screenshots/wincraft-0.1.948-trade.png` est une capture
  d'ecran du jeu, qui contient le monde, les mobs et l'interface dessines
  par WinCraft a partir des ressources CC0 deja listees ci-dessus.


## Lot WinCraft 0.1.951 (coffres de village et mobs hostiles)

- Aucune nouvelle ressource externe : les icones 16x16 de pomme, carotte,
  pomme de terre, chair pourrie, os et poudre a canon sont des sprites
  proceduraux ecrits dans le code (`item_tex`), comme l'emeraude et les
  fioles ; les mobs hostiles reutilisent les modeles 3D et les textures
  16x16 Rosources deja presents et credites ci-dessus.
- Les captures `docs/screenshots/wincraft-0.1.951-chest.png` et
  `wincraft-0.1.951-mobs.png` sont des captures d'ecran du jeu, qui contient
  le monde, les mobs et l'interface dessines par WinCraft a partir des
  ressources CC0 deja listees ci-dessus.


## Lot WinCraft 0.1.952 (persistance des coffres, armes des mobs, coffres de forteresse)

- Aucune nouvelle ressource externe : les armes portees par les mobs
  reutilisent les icones 16x16 procedurales ou CC0 deja presentes et
  creditees ci-dessus (epee en fer, pelle en fer, arc), dessinees comme une
  boite du modele 3D procedural ; les coffres de forteresse reutilisent le
  bloc coffre et le modele 3D de forteresse deja presents. Aucune texture,
  aucun son, aucun modele importe.
- La capture `docs/screenshots/wincraft-0.1.952-chest-reload.png` est une
  capture d'ecran du jeu, qui contient le monde, le coffre et l'interface
  dessines par WinCraft a partir des ressources deja listees ci-dessus.
## Lot navigateur 0.1.961 (rejeu memoire, showModal/backdrop)

- Aucune nouvelle ressource externe : `showModal()`/`show()`/`close()` et
  `dialog::backdrop` sont du code original WindClone (MIT) dans
  `src/browser/js/browser_js.c` et `src/browser/render/browser_gfx.c`.
- Les captures `docs/screenshots/render3-{before,after}-dialog-modal.png` et
  `render3-{before,after}-iframe-modal.png` sont des captures d'ecran de QEMU
  avec les pages de test locales de `tools/tests/edge-render3.py`.

## Lot WinCraft 0.1.960 (fabrique et table de craft 3x3)

- Aucune nouvelle ressource externe : les correctifs de
  `src/kernel/ui/games/wincraft_ui.cpp` (glisser-deposer, grille rendue,
  fermeture d'ecran) et de `src/kernel/include/wincraft_logic.hpp` (motif
  miroir, recettes decalees) sont du code original WindClone (MIT).
- Aucune capture d'ecran ajoutee pour ce lot.

## Lot WinCraft 0.1.958 (coffres hors fenetre, armure des mobs, villages et donjons)

- Aucune nouvelle ressource externe : les pieces d'armure des mobs
  (casque, plastron, jambieres, bottes en cuir, fer ou diamant) sont des
  boites teintees dessinees par `draw_mob_model` a partir des couleurs
  procedurales du jeu, sans texture ni modele importe ; les chemins de
  village reutilisent le bloc gravel existant et les donjons les blocs
  cobblestone et mossy cobblestone deja presents. Aucune texture, aucun son,
  aucun modele tiers.
- Les captures `docs/screenshots/wincraft-0.1.958-armored-mob.png` et
  `docs/screenshots/wincraft-0.1.958-village.png` sont des captures d'ecran
  du jeu, qui contiennent le monde, les mobs et l'interface dessines par
  WinCraft a partir des ressources deja listees ci-dessus.

## Lot WinCraft 0.1.963 (donjons complets, textures d'armure par piece, villageois lies)

- Aucune nouvelle ressource externe : la tuile du spawner de monstres
  (`T_SPAWNER`) est une teinte de la tuile cobblestone CC0 deja presente,
  avec une grille de barreaux dessinee par le jeu ; les seize tuiles
  d'armure (casque, casque avant, plastron, jambieres, bottes en cuir, fer,
  diamant et or) sont des textures 16x16 procedurales dessinees par
  `armor_tex_build` dans `wincraft_draw.inc` ; les icones d'armure en or
  sont des teintes des icones d'armure en fer CC0 deja presentes. Le lit,
  la terre labouree, le ble, le fourneau, la bibliotheque et l'alambic des
  maisons de village reutilisent des blocs et des tuiles deja listes
  ci-dessus. Aucune texture, aucun son, aucun modele tiers.
- La capture `docs/screenshots/wincraft-0.1.963-village.png` est une capture
  d'ecran du jeu, qui contient le monde, les mobs et l'interface dessines par
  WinCraft a partir des ressources deja listees ci-dessus.
