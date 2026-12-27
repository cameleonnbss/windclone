# Crédits et licences

La liste complète des crédits, polices, données et licences de WindClone est
dans [`CREDITS.md`](../CREDITS.md) à la racine du dépôt. Ce fichier garde le
résumé des derniers lots repris de code libre.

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

- Projet : **toybox 0.8.12** — https://landley.net/toybox
- Licence exacte : **0BSD** (BSD zéro clause), texte dans
  `vendor/toybox/LICENSE.txt` : « Copyright (C) 2006, 2019 by Rob Landley
  <rob@landley.net> » ; permissions d'utiliser, copier, modifier et distribuer
  sans condition de redevance, logiciel fourni « AS IS ».
- Auteurs crédités : Rob Landley et les contributeurs de toybox ; pour
  `xxd.c` et `readelf.c`, The Android Open Source Project (2015, 2019) ;
  pour `toys/pending/hexdump.c`, Moritz Röhrich (2021) ; pour
  `toys/posix/uuencode.c` et `uudecode.c`, Erich Plondke (2013).
- Fichiers WindClone : `src/user/toy/tb_*.c`, `src/user/toy/toy_compat.h`,
  binaire multi-appels `/bin/tb` (`xxd`, `readelf`, `patch`, `base64`,
  `base32`, `rev`, `tac`, `nl`, `fold`, `fmt`, `strings`, `cmp`, `expand`,
  `factor`, `shuf`, `free`, `uptime`, `printenv`, `unlink`, `clear`,
  `usleep`), tests `tests/host/toybox_tests.sh`, `rootfs/tmp/toytest.sh`.
- Trailers de commit : `Co-authored-by: Rob Landley (toybox) <rob@landley.net>`
  et `Co-authored-by: Claude <noreply@anthropic.com>`.


## Lots applis et fidélité Windows 11 (0.1.608 à 0.1.617)

- Aucune ressource propriétaire Microsoft ajoutée. Le code des onglets/profils du terminal, du flou Mica/Acrylique sur la bande de titre, du menu contextuel du bureau, du panneau Widgets et les scénarios QEMU `termwin`/`w11fid` sont des créations originales WindClone (MIT).
- Les captures `captures/w11-*.png` sont des captures d'écran réelles de QEMU sur l'ISO WindClone construite localement, converties du format PPM brut en PNG par un script original.
- Les icônes et polices d'interface utilisées sont celles déjà créditées ci-dessus ; aucune nouvelle police, image ou icône tierce n'a été importée pour ce lot.
- La version 0.1.617 réintègre les gestes bureau du lot 45 (sélection multiple, clic droit, glisser groupé) après leur écrasement accidentel lors de l'application des sous-lots, et conserve les outils Unix toybox de 0.1.614.
  `usleep`, `hexdump`, `hd`, `uuencode`, `uudecode`, `dos2unix`, `unix2dos`,
  `cksum`, `crc32`), tests `tests/host/toybox_tests.sh`,
  `rootfs/tmp/toytest.sh`.
- Applet `unexpand` : code original WindClone (MIT), dans `tb_more.c`, inspiré
  de la sémantique de toybox `expand.c` sans code copié.
- Trailers de commit : `Co-authored-by: Rob Landley (toybox) <rob@landley.net>`,
  `Co-authored-by: Moritz Röhrich <moritz@ildefons.de>`,
  `Co-authored-by: Erich Plondke <toybox@erich.wreck.org>` et
  `Co-authored-by: Claude <noreply@anthropic.com>` (selon les fichiers touchés).
