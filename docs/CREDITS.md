# Crédits et licences

La liste complète des crédits, polices, données et licences de WindClone est
dans [`CREDITS.md`](../CREDITS.md) à la racine du dépôt. Ce fichier garde le
résumé des derniers lots repris de code libre.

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

## WinCraft : sprites des mobs depuis les peaux Rosources (CC0 1.0)

- Source : **Rosources** de Richie Bendall (bshuler),
  https://github.com/bshuler/Rosources, branche `development`, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, licence **CC0 1.0 Universal**
  (même pack que les textures de blocs, texte dans
  `resources/games/wincraft/LICENCE-Rosources.txt`).
- Fichiers WindClone : `resources/games/wincraft/mobs/creeper.png`,
  `zombie.png`, `skeleton.png`, `spider.png`, `cow.png`, `pig.png`,
  `chicken.png`, `sheep.png`, `villager.png` (copies des peaux d'origine du
  pack, `entity/*.png`), `src/kernel/ui/games/wcmob_data.h` (9 sprites
  24×32) généré par `tools/assets/mkwcmobs.py`, et `gen_mob_sprites()` de
  `src/kernel/ui/games/wincraft.c`. Chaque sprite est assemblé depuis les
  faces réelles de la peau (tête de face, corps, jambes, bras), copiées au
  plus proche voisin : aucun pixel n'est dessiné à la main.
- Main du joueur : `resources/games/wincraft/mobs/steve.png` (peau
  `entity/steve.png` du même pack Rosources, CC0 1.0) ; la face avant du bras
  droit (4×12 texels : manche bleue puis peau) est copiée dans `wchand_arm`
  (`wcmob_data.h`) par `tools/assets/mkwcmobs.py` et dessinée par
  `wincraft_draw_hand()` de `src/kernel/ui/games/wincraft.c`.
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

## Outils Unix repris de toybox (0.1.614 et 0.1.617)
## Outils Unix repris de toybox (0.1.614)

- Projet : **toybox 0.8.12** — https://landley.net/toybox
- Licence exacte : **0BSD** (BSD zéro clause), texte dans
  `vendor/toybox/LICENSE.txt` : « Copyright (C) 2006, 2019 by Rob Landley
  <rob@landley.net> » ; permissions d'utiliser, copier, modifier et distribuer
  sans condition de redevance, logiciel fourni « AS IS ».
- Auteurs crédités : Rob Landley et les contributeurs de toybox ; pour
  `xxd.c` et `readelf.c`, The Android Open Source Project (2015, 2019).
- Fichiers WindClone : `src/user/toy/tb_*.c`, `src/user/toy/toy_compat.h`,
  binaire multi-appels `/bin/tb` (`xxd`, `readelf`, `patch`, `base64`,
  `base32`, `rev`, `tac`, `nl`, `fold`, `fmt`, `strings`, `cmp`, `expand`,
  `factor`, `shuf`, `free`, `uptime`, `printenv`, `unlink`, `clear`,
  `usleep`), tests `tests/host/toybox_tests.sh`, `rootfs/tmp/toytest.sh`.
- Trailers de commit : `Co-authored-by: Rob Landley (toybox) <rob@landley.net>`
  et `Co-authored-by: Claude <noreply@anthropic.com>`.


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
