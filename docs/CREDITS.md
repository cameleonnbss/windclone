# Crédits et licences

La liste complète des crédits, polices, données et licences de WindClone est
dans [`CREDITS.md`](../CREDITS.md) à la racine du dépôt. Ce fichier garde le
résumé des derniers lots repris de code libre.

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
