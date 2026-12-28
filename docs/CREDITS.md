


## Lot Windows 11 0.1.661 (issue #102)

- Aucune nouvelle ressource tierce n'a ete telechargee pour ce lot. Le flou pleine surface, la bascule de panneau, l'interrupteur cookies et le scenario QEMU `w11fid2` sont du code original WindClone sous licence MIT.
- Les icones, polices et fonds d'ecran existants restent ceux deja credites plus haut ; aucune ressource proprietaire Microsoft ni aucun fichier Mojang n'a ete ajoute.
- Les captures `captures/w11-661-*.png` sont des copies d'ecran reelles de QEMU sur l'ISO WindClone 0.1.661, ecrites en PNG par `_shot_png`.

## Lot jeux et compatibilite .exe 0.1.662 (issue #103)

- **fzf 0.60.3** (junegunn/fzf, Go, licence MIT, `resources/freeware/fzf-LICENSE.txt`,
  source `resources/freeware/fzf-v0.60.3-source.tar.gz`, https://github.com/junegunn/fzf) :
  binaire libre `resources/freeware/fzf.exe`, sha256 `6a65d688df05d3c2cbd87097648ac16a71b5b3f57dee7f78483f62a669fe56ec`.
- **shfmt v3.7.0** (mvdan/sh, Go, licence BSD-3-Clause, `resources/freeware/shfmt-LICENSE.txt`,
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

## Lot base Unix 0.1.701 (issue #154)

- **Aucun fichier tiers nouveau.** Le code cron/at, jobs, pkg, comptes et
  permissions est du code original WindClone sous licence MIT ; les captures
  `captures/unix-*-0.1.701.png` sont des copies d'écran réelles de QEMU sur
  l'ISO WindClone 0.1.701.
