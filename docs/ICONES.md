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
| Pack HaydenReeve/WindowsIcons (49 ICO) | `resources/icons/windows/` | artwork Microsoft, voir `resources/icons/NOTICE.md` | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Recréations Win11-icon-theme (yeyushengfan258) : WinCraft, DOOM | `resources/icons/free/win11-theme/` (ICO, `sources/*.svg` dont `doom.svg`, `COPYING` GPL-3.0, `AUTHORS`) | GPL-3.0 | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Fluent UI System Icons (Microsoft) : Tetris | `resources/icons/free/fluentui/` (ICO, `sources/*.svg`, `LICENSE` MIT) | MIT, copyright 2020 Microsoft Corporation | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |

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
| `WC_ICON_PAINT_APP` | Glyphe Segoe Fluent `U+E790` | `resources/icons/windows/applications/paint.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Paint) |
| `WC_ICON_SNIP_APP` | Glyphe Segoe Fluent `U+F7ED` | `resources/icons/windows/applications/snippingtool.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Outil Capture) |
| `WC_ICON_CAMERA` | Glyphe Segoe Fluent `U+E722` | `resources/icons/windows/applications/camera.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Caméra) |
| `WC_ICON_CONTACTS` | Glyphe Segoe Fluent `U+E77B` | `resources/icons/windows/applications/people.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Contacts) |
| `WC_ICON_PHONE` | Glyphe Segoe Fluent `U+E717` | `resources/icons/windows/applications/yourphone.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Phone Link) |
| `WC_ICON_TODO` | Glyphe Segoe Fluent `U+E9D5` | `resources/icons/windows/applications/tasks.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Microsoft To Do) |
| `WC_ICON_WINCRAFT_APP` | Glyphe Segoe Fluent `U+E7FC` | `resources/icons/free/win11-theme/wincraft.ico` (Win11-icon-theme, GPL-3.0) | Remplacée (jeu original, pas d'icône officielle ; manette, source `input-gamepad.svg`) |
| `WC_ICON_DOOM_APP` | Glyphe Segoe Fluent `U+E99A` | `resources/icons/free/win11-theme/doom.ico` (Win11-icon-theme, GPL-3.0) | Remplacée par le logo DOOM de Win11-icon-theme (source `src/apps/scalable/doom.svg`, commit `af5b3d6d`, 2025-03-14) ; aucune ressource id Software |
| `WC_ICON_TETRIS_APP` | Glyphe Segoe Fluent `U+EA86` | `resources/icons/free/fluentui/tetris.ico` (Fluent UI Tetris App, MIT) | Remplacée par de vrais blocs tombants (`assets/Tetris App/SVG/ic_fluent_tetris_app_48_filled.svg`, commit `acc9fdaa`), remplis en bleu d'accent `#0078D4` au lieu du `#212121` d'origine pour rester lisibles sur la barre sombre |
| `WC_ICON_SOLITAIRE_APP` | Glyphe Segoe Fluent `U+EB51` | `resources/icons/windows/applications/solitaire.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Solitaire) |
| `WC_ICON_NOTEPAD` | `resources/icons/windows/applications/notepad.ico` | Inchangée | Vraie icône Windows déjà utilisée (Bloc-notes, WordPad) |
| `WC_ICON_BROWSER` | `resources/icons/windows/applications/edge.ico` | Inchangée | Vraie icône Windows déjà utilisée (Navigateur) |
| `WC_ICON_PHOTOS` | `resources/icons/windows/applications/photos.ico` | Inchangée | Vraie icône Windows déjà utilisée (Photos) |
| `WC_ICON_STORE` | `resources/icons/windows/applications/store.ico` | Inchangée | Vraie icône Windows déjà utilisée (Store, Applications) |
| `WC_ICON_CALENDAR` | `resources/icons/windows/applications/calendar.ico` | Inchangée | Vraie icône Windows déjà utilisée (Calendrier) |
| `WC_ICON_TERMINAL` | `resources/icons/windows/applications/terminal.ico` | Inchangée | Vraie icône Windows déjà utilisée (Terminal, Invite de commandes) |
| `WC_ICON_SETTINGS` | `resources/icons/windows/applications/settings.ico` | Inchangée | Vraie icône Windows déjà utilisée (Paramètres) |
| `WC_ICON_EXPLORER` | `resources/icons/windows/folders/explorer.ico` | Inchangée | Vraie icône Windows déjà utilisée (Explorateur) |

## Autres applications et surfaces

Les applications sans identifiant d'icône propre réutilisent une vraie icône
Windows du pack ou un symbole Segoe Fluent réel ; aucune n'est un dessin
improvisé.

| Application ou élément | Icône | Fichier source | Statut |
| --- | --- | --- | --- |
| Lecteur multimédia, Lecteur vidéo | `WC_ICON_FILE_VIDEO` | `resources/icons/windows/files/video.ico` | Vraie icône Windows, inchangée |
| Magnétophone | `WC_ICON_FILE_AUDIO` | `resources/icons/windows/files/audio.ico` | Vraie icône Windows, inchangée |
| Visionneuse PDF | `WC_ICON_FILE_DOC` | `resources/icons/windows/files/document.ico` | Vraie icône Windows, inchangée |
| Gestionnaire des tâches, Observateur d'événements | `WC_ICON_SYSTEM` | `resources/icons/windows/devices/monitors/monitor.ico` | Vraie icône Windows, inchangée |
| Horloge, date et heure | `WC_ICON_CLOCK` | `resources/icons/windows/emblems/time.ico` | Vraie icône Windows, inchangée |
| Météo | `WC_ICON_NETWORK_GLOBE` | glyphe Segoe Fluent `U+E774` | Symbole Windows réel utilisé par WindClone, inchangé |
| Paquets, Store, Applications | `WC_ICON_STORE` | `resources/icons/windows/applications/store.ico` | Vraie icône Windows, inchangée |
| Explorateur, dossiers et fichiers | `WC_ICON_EXPLORER`, `WC_ICON_FOLDER`, `WC_ICON_FILE_*` | `resources/icons/windows/` | Vraies icônes Windows, inchangées |
| Paramètres rapides, zone de notification, boutons de fenêtre | glyphes Segoe Fluent | `resources/fonts/Segoe Fluent Icons.ttf` | Symboles Windows réels de la coque, pas des icônes d'application |

## Lot applis Windows 11 (0.1.651 à 0.658)

Photos, Calculatrice, Paint et Paramètres utilisent les icônes réelles déjà
présentes et déjà créditées ci-dessus : `WC_ICON_PHOTOS` et
`WC_ICON_CALC_APP` et `WC_ICON_SETTINGS` viennent du pack Windows
HaydenReeve/WindowsIcons (`resources/icons/windows/`), `WC_ICON_PAINT_APP`
aussi (`resources/icons/windows/applications/paint.ico`, vraie icône Windows
du pack, artwork Microsoft). Aucune icône n'a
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

## Vérification réelle (QEMU, 1024×768)

Vérifié dans une session graphique QEMU réelle (captures relues une à une)
sur les ISO 0.1.721 (bureau, barre des tâches, Explorateur, 10 applis
ouvertes) puis 0.1.730 (menu Démarrer, recherches, épinglage, lancement
Tetris, bureau, Explorateur) :

- **Bureau** : les 10 applis et jeux remplacés (Paint, Outil Capture,
  Caméra, Contacts, Téléphone, To Do, WinCraft, DOOM, Tetris, Solitaire)
  affichent leur vraie icône ou leur recréation libre, nette, sans
  étirement.
- **Barre des tâches** : les 10 mêmes applis, ouvertes depuis leurs icônes
  du bureau, ont une icône nette sur leur bouton de barre des tâches
  (grandeur native). Caméra épinglée depuis le menu Démarrer montre aussi
  sa vraie icône dans la barre.
- **Menu Démarrer** : les tuiles épinglées montrent la vraie icône Paint.
  La vue « Toutes les applications » (60 lignes visibles sur 106) affiche
  désormais en priorité les applis et jeux du noyau et de `/bin` (Paint,
  Outil Capture, Caméra, Contacts, Téléphone, To Do, Calendrier, Horloge,
  Vidéo, WinCraft, DOOM, Tetris, Solitaire, Calculatrice, Bloc-notes,
  Navigateur, Photos, Paquets, etc.) avec leur icône. La recherche
  `paint`, `snip`, `camera`, `contacts`, `phone`, `todo`, `wincraft`,
  `doom`, `tetris` et `solitaire` renvoie chaque fois 1 application avec
  son icône ; `tetris` lancé depuis la recherche ouvre le jeu avec son
  icône dans la barre des tâches et la notification.
- **Explorateur** : icônes de fichiers, dossiers et lecteurs réelles,
  nettes, sans étirement.

Aucune icône d'application ou de jeu ne reste à trouver : WinCraft est un
jeu original sans icône officielle (manette Win11-icon-theme), la Météo
utilise le symbole Windows réel `U+E774`, et les autres applis réutilisent
les vraies icônes Windows du pack.
