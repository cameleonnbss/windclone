# Icônes d'applications et de jeux : audit avant / après

Ce document accompagne `docs/ICONS.md` (inventaire généré par
`tools/assets/mkicons.py`) et `resources/icons/NOTICE.md`. Il liste, pour
chaque icône d'application et de jeu, ce qu'elle était avant le lot icônes et
ce qu'elle est devenue.

Résultat : aucune icône d'application ou de jeu n'est laissée en glyphe Segoe
Fluent de remplacement. Les glyphes Segoe Fluent qui restent dans `docs/ICONS.md`
sont des symboles de coque (zone de notification, boutons de fenêtre,
chevrons, flèches, menu Démarrer), pas des icônes d'application ou de jeu.

## Sources et licences

| Source | Dossier | Licence | Crédit |
| --- | --- | --- | --- |
| Pack HaydenReeve/WindowsIcons (42 ICO) | `resources/icons/windows/` | artwork Microsoft, voir `resources/icons/NOTICE.md` | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Recréations Win11-icon-theme (yeyushengfan258) : Paint, Outil Capture, Caméra, Solitaire, WinCraft | `resources/icons/free/win11-theme/` (ICO, `sources/*.svg`, `COPYING` GPL-3.0, `AUTHORS`) | GPL-3.0 | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Fluent UI System Icons couleur (Microsoft) : Contacts, Téléphone, To Do, Tetris | `resources/icons/free/fluentui/` (ICO, `sources/*.svg`, `LICENSE` MIT) | MIT, copyright 2020 Microsoft Corporation | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Favicon officiel du site Freedoom : DOOM | `resources/icons/free/freedoom/` (ICO, `sources/favicon.png`, `COPYING.md` BSD-3-Clause) | BSD-3-Clause, projet Freedoom | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |

Les fichiers sources d'origine (SVG ou PNG téléchargés sur GitHub) sont
committés à côté des ICO. `tools/assets/mkfreeicons.py` reconstruit chaque ICO
multi-tailles (16, 24, 32, 48, 64 et 256 px) depuis sa source, puis
`tools/assets/mkicons.py` génère les tableaux du noyau
(`src/kernel/ui/desktop/icons_data.c`, `src/kernel/include/icons.h`) et
`docs/ICONS.md`.

## Liste avant / après

| Icône | Avant | Après | Note |
| --- | --- | --- | --- |
| `WC_ICON_CALC_APP` | Glyphe Segoe Fluent `U+E8EF` | `resources/icons/windows/applications/calculator.ico` (vraie icône Windows) | Remplacée ; `WC_ICON_CALC` (ancien doublon de `calculator.ico`, utilisé par `settings.c`) est supprimé et `settings.c` utilise `WC_ICON_CALC_APP` |
| `WC_ICON_PAINT_APP` | Glyphe Segoe Fluent `U+E790` | `resources/icons/free/win11-theme/paint.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (recréation libre : palette et pinceau, source `gnome-paint.svg`) |
| `WC_ICON_SNIP_APP` | Glyphe Segoe Fluent `U+F7ED` | `resources/icons/free/win11-theme/snip.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (recréation libre : ciseaux, source `accessories-screenshot.svg`) |
| `WC_ICON_CAMERA` | Glyphe Segoe Fluent `U+E722` | `resources/icons/free/win11-theme/camera.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (recréation libre, source `accessories-camera.svg`) |
| `WC_ICON_CONTACTS` | Glyphe Segoe Fluent `U+E77B` | `resources/icons/free/fluentui/contacts.ico` (Fluent UI People, MIT) | Remplacée (icône libre couleur, source `ic_fluent_people_48_color.svg`) |
| `WC_ICON_PHONE` | Glyphe Segoe Fluent `U+E717` | `resources/icons/free/fluentui/phone.ico` (Fluent UI Phone, MIT) | Remplacée (icône libre couleur, source `ic_fluent_phone_48_color.svg`) |
| `WC_ICON_TODO` | Glyphe Segoe Fluent `U+E9D5` | `resources/icons/free/fluentui/todo.ico` (Fluent UI Clipboard Task, MIT) | Remplacée (icône libre couleur, source `ic_fluent_clipboard_task_24_color.svg`) |
| `WC_ICON_WINCRAFT_APP` | Glyphe Segoe Fluent `U+E7FC` | `resources/icons/free/win11-theme/wincraft.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (jeu original, pas d'icône officielle ; manette, source `input-gamepad.svg`) |
| `WC_ICON_DOOM_APP` | Glyphe Segoe Fluent `U+E99A` | `resources/icons/free/freedoom/doom.ico` (favicon officiel Freedoom, BSD-3-Clause) | Remplacée ; tête du marine de Freedoom, aucune ressource id Software |
| `WC_ICON_TETRIS_APP` | Glyphe Segoe Fluent `U+EA86` | `resources/icons/free/fluentui/tetris.ico` (Fluent UI Puzzle Piece, MIT) | Remplacée (jeu original, pas d'icône officielle ; source `ic_fluent_puzzle_piece_48_color.svg`) |
| `WC_ICON_SOLITAIRE_APP` | Glyphe Segoe Fluent `U+EB51` | `resources/icons/free/win11-theme/solitaire.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (jeu original, pas d'icône officielle ; cartes, source `gnome-aisleriot.svg`) |
| `WC_ICON_NOTEPAD` | `resources/icons/windows/applications/notepad.ico` | Inchangée | Vraie icône Windows déjà utilisée (Bloc-notes, WordPad) |
| `WC_ICON_BROWSER` | `resources/icons/windows/applications/edge.ico` | Inchangée | Vraie icône Windows déjà utilisée (Navigateur) |
| `WC_ICON_PHOTOS` | `resources/icons/windows/applications/photos.ico` | Inchangée | Vraie icône Windows déjà utilisée (Photos) |
| `WC_ICON_STORE` | `resources/icons/windows/applications/store.ico` | Inchangée | Vraie icône Windows déjà utilisée (Store, Applications) |
| `WC_ICON_CALENDAR` | `resources/icons/windows/applications/calendar.ico` | Inchangée | Vraie icône Windows déjà utilisée (Calendrier) |
| `WC_ICON_TERMINAL` | `resources/icons/windows/applications/terminal.ico` | Inchangée | Vraie icône Windows déjà utilisée (Terminal, Invite de commandes) |
| `WC_ICON_SETTINGS` | `resources/icons/windows/applications/settings.ico` | Inchangée | Vraie icône Windows déjà utilisée (Paramètres) |
| `WC_ICON_EXPLORER` | `resources/icons/windows/folders/explorer.ico` | Inchangée | Vraie icône Windows déjà utilisée (Explorateur) |

## Lot applis Windows 11 (0.1.651 à 0.658)

Photos, Calculatrice, Paint et Paramètres utilisent les icônes réelles déjà
présentes et déjà créditées ci-dessus : `WC_ICON_PHOTOS` et
`WC_ICON_CALC_APP` et `WC_ICON_SETTINGS` viennent du pack Windows
HaydenReeve/WindowsIcons (`resources/icons/windows/`), `WC_ICON_PAINT_APP`
de la recréation libre Win11-icon-theme, yeyushengfan258
(`resources/icons/free/win11-theme/paint.ico`, GPL-3.0). Aucune icône n'a
été dessinée à la main ni ajoutée pour ce lot : le total reste 74
identifiants et 370 tableaux.

## Vérification

```sh
python3 tools/ci/check-icons.py   # ou make check-icons
make -j4                          # construit l'ISO avec les nouveaux tableaux
```

`check-icons.py` exige que chaque `WC_ICON_*` de l'interface existe, ait des
pixels réels aux cinq tailles, ne soit pas un aplat ni un doublon, que chaque
ICO cité soit présent et que `docs/ICONS.md` corresponde aux sources. Avec ce lot :
74 identifiants, 370 tableaux (16/24/32/48/64 px), aucun placeholder, aucun
doublon.
