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
| Fluent UI System Icons (Microsoft) : Tetris, WinCraft | `resources/icons/free/fluentui/` (ICO, `sources/tetris.svg`, `sources/games.svg`, `LICENSE` MIT) | MIT, copyright 2020 Microsoft Corporation | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Favicon du projet Freedoom : DOOM | `resources/icons/free/freedoom/` (ICO, `sources/favicon.png`, `COPYING.adoc`, `SOURCES.md`) | BSD 3-Clause modifiée, © 2001-2024 Contributors to the Freedoom project | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |

Les fichiers sources d'origine (SVG ou PNG téléchargés sur GitHub) sont
committés à côté des ICO. `tools/assets/mkfreeicons.py` reconstruit chaque ICO
multi-tailles (16, 24, 32, 48, 64 et 256 px) depuis sa source : chaque trame
d'un SVG Fluent UI est rendue au vecteur à sa taille exacte, et le favicon
pixel art de Freedoom est réduit par Lanczos pour 16 à 64 px et agrandi au
plus proche voisin pour la trame 256 px. Puis `tools/assets/mkicons.py` génère
les tableaux du noyau (`src/kernel/ui/desktop/icons_data.c`,
`src/kernel/include/icons.h`) et `docs/ICONS.md`.

Quand un ICO n'a pas de trame à la taille demandée, `mkicons.py` rééchantillonne
la plus petite trame plus grande. Il ignore une trame plus grande opaque alors
que l'icône a des trames transparentes : `tasks.ico` (To Do) livre une trame
256 px aplatie sur fond noir, donc la trame 64 px vient de la trame 48 px
transparente au lieu de recopier ce carré noir.

## Liste avant / après

| Icône | Avant | Après | Note |
| --- | --- | --- | --- |
| `WC_ICON_CALC_APP` | Glyphe Segoe Fluent `U+E8EF` | `resources/icons/windows/applications/calculator.ico` (vraie icône Windows) | Remplacée ; `WC_ICON_CALC` (ancien doublon de `calculator.ico`, utilisé par `settings.c`) est supprimé et `settings.c` utilise `WC_ICON_CALC_APP` |
| `WC_ICON_PAINT_APP` | Glyphe Segoe Fluent `U+E790` | `resources/icons/windows/applications/paint.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Paint) |
| `WC_ICON_SNIP_APP` | Glyphe Segoe Fluent `U+F7ED` | `resources/icons/windows/applications/snippingtool.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Outil Capture) |
| `WC_ICON_CAMERA` | Glyphe Segoe Fluent `U+E722` | `resources/icons/windows/applications/camera.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Caméra) |
| `WC_ICON_CONTACTS` | Glyphe Segoe Fluent `U+E77B` | `resources/icons/windows/applications/people.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Contacts) |
| `WC_ICON_PHONE` | Glyphe Segoe Fluent `U+E717` | `resources/icons/windows/applications/yourphone.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Phone Link) |
| `WC_ICON_TODO` | Glyphe Segoe Fluent `U+E9D5` | `resources/icons/windows/applications/tasks.ico` (vraie icône Windows) | Remplacée (vraie icône Windows Microsoft To Do) ; trame 64 px sur fond transparent (rééchantillonnée depuis la trame 48 px, la trame 256 px du pack étant aplatie sur noir) |
| `WC_ICON_WINCRAFT_APP` | Glyphe Segoe Fluent `U+E7FC` | `resources/icons/free/fluentui/wincraft.ico` (Fluent UI Games, MIT) | Remplacée (jeu original, pas d'icône officielle ; manette Fluent UI de Microsoft, `assets/Games/SVG/ic_fluent_games_48_filled.svg`, commit `acc9fdaa`, remplie en bleu d'accent `#0078D4`) ; remplace la recréation GPL Win11-icon-theme (0.1.788) |
| `WC_ICON_DOOM_APP` | Glyphe Segoe Fluent `U+E99A` | `resources/icons/free/freedoom/doom.ico` (projet Freedoom, BSD 3-Clause modifiée) | Remplacée par le favicon libre du projet Freedoom (`favicon.png` de freedoom.github.io, commit `0e7f8ca9`, 2025-05-21), visage pixel art sous licence permissive, la même licence que le WAD Freedoom livré ; aucune ressource id Software ; remplace le logo GPL Win11-icon-theme (0.1.788) |
| `WC_ICON_TETRIS_APP` | Glyphe Segoe Fluent `U+EA86` | `resources/icons/free/fluentui/tetris.ico` (Fluent UI Tetris App, MIT) | Remplacée par de vrais blocs tombants (`assets/Tetris App/SVG/ic_fluent_tetris_app_48_filled.svg`, commit `acc9fdaa`), remplis en bleu d'accent `#0078D4` au lieu du `#212121` d'origine pour rester lisibles sur la barre sombre ; chaque trame est rendue du SVG à sa taille exacte (0.1.788) |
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

## Revue complète des 74 icônes (0.1.788)

Chaque icône de `docs/ICONS.md` a été relue une par une sur une planche des
cinq tailles stockées (16, 24, 32, 48 et 64 px, plus le 16 px agrandi au
voisin le plus proche), complétée des trames 256 px des ICO :

| Famille | Nombre | Contrôle |
| --- | --- | --- |
| Pack Windows HaydenReeve/WindowsIcons | 49 | Vraies icônes Windows/documents/dossiers/symboles ; trames natives 16, 24, 32, 48, 64 et 256 px dans les ICO (sauf `tasks.ico` sans trame 24 px, obtenue par Lanczos depuis la trame 32 px) ; nettes, non vides, non déformées ; aucune dessinée à la main |
| Fluent UI System Icons (Microsoft, MIT) : Tetris, WinCraft | 2 | SVG officiels avec chaque trame rendue à sa taille exacte par `mkfreeicons.py` (16, 24, 32, 48, 64, 256 px), remplis en `#0078D4` ; nets aux cinq tailles |
| Favicon du projet Freedoom (BSD 3-Clause modifiée) : DOOM | 1 | PNG pixel art officiel 200×200 ; trames 16 à 64 px réduites par Lanczos, trame 256 px au plus proche voisin ; net, reconnaissable à 16 px |
| Glyphes Segoe Fluent Icons (Microsoft) | 22 | Symboles réels de la police Windows 11 (Wi-Fi, volume, batterie, chevrons, boutons de fenêtre…), rendus par la police à chaque taille ; nets, ce ne sont pas des icônes d'application |

Icônes remplacées ou améliorées dans ce lot :

- `WC_ICON_DOOM_APP` : l'ancien logo DOOM de Win11-icon-theme (GPL-3.0)
  est remplacé par le favicon officiel du projet Freedoom, visage pixel art
  sous licence permissive BSD 3-Clause modifiée, cohérent avec le WAD
  Freedoom déjà livré. Aucune ressource id Software.
- `WC_ICON_WINCRAFT_APP` : la manette Win11-icon-theme (GPL-3.0) est
  remplacée par la manette Fluent UI Games de Microsoft (MIT), dans le même
  bleu d'accent que Tetris.
- `WC_ICON_TETRIS_APP` : même SVG Fluent UI, mais chaque trame est maintenant
  rendue du vecteur à sa taille exacte au lieu d'être réduite depuis 256 px.
- Le dossier GPL-3.0 `resources/icons/free/win11-theme/` est supprimé : toutes
  les icônes libres du projet sont MIT ou BSD.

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

Captures réelles produites par `python3 tools/shots/icons-shots.py` sur l'ISO
0.1.788 et relues une à une :

| Capture (`docs/screenshots/`) | Ce qu'elle montre |
| --- | --- |
| `icones-bureau.png` | Bureau complet : les 10 applis et jeux remplacés (Paint, Outil Capture, Caméra, Contacts, Téléphone, To Do, WinCraft, DOOM, Tetris, Solitaire) et les icônes du pack Windows (Ce PC, Documents, Paramètres, Navigateur, Corbeille, Calculatrice, dossiers et fichiers) |
| `icones-menu-demarrer.png` | Menu Démarrer, vue épinglée : tuiles Calc, Explorateur, Paramètres, Lecteur multimédia, Enregistreur, Bloc-notes, Navigateur, Photos, Gestionnaire des tâches, WordPad, Météo, Paint |
| `icones-menu-recherche-doom.png` | Recherche `doom` : résultat DOOM à 16 px avec son icône et les fichiers trouvés |
| `icones-menu-applis.png` | « Toutes les applications » (60 lignes visibles sur 106) : les 10 applis et jeux remplacés y figurent à 16 px avec leur icône |
| `icones-explorateur.png` | Explorateur : icônes de la barre d'outils, du volet rapide, dossiers, documents, PDF, CSV et lecteur à 20 px |
| `icones-barre-taches-1.png` | Barre des tâches avec Paint, Outil Capture, Caméra, Contacts et Téléphone ouverts (24 px natifs) |
| `icones-barre-taches-2.png` | Barre des tâches avec To Do, WinCraft, DOOM, Tetris et Solitaire ouverts (24 px natifs) |
| `icones-zoom.png` | Assemblage de recadrages réels des 10 icônes remplacées : bureau 44 px (zoom 3×), barre des tâches 24 px (zoom 4×), menu Démarrer 16 px (zoom 6×) ; aucun carré vide, aucune icône déformée ; DOOM montre le visage Freedoom et WinCraft la manette bleue Fluent UI |

Relu en détail :

- **Bureau** : les 10 icônes sont nettes, sans flou ni étirement ; To Do
  n'a plus de carré noir (trame 64 px transparente), DOOM affiche le visage
  pixel art du projet Freedoom, WinCraft la manette bleue Fluent UI, Tetris
  les blocs bleus.
- **Barre des tâches** : les 10 mêmes applis, ouvertes par le dialogue
  Exécuter, affichent leur icône nette à 24 px (taille native) dans leur
  bouton ; la zone de notification garde ses glyphes Segoe Fluent réels.
- **Menu Démarrer** : la vue « Toutes les applications » affiche en priorité
  les applis et jeux du noyau et de `/bin` avec leur icône ; les 10 icônes
  remplacées y sont présentes à 16 px. La recherche `doom` renvoie bien
  DOOM et un clic la lance.
- **Explorateur** : icônes de fichiers, dossiers et lecteurs réelles,
  nettes ; les lignes à 20 px sont désormais rééchantillonnées par aire.

### Rendu corrigé après relecture

Deux défauts de rendu ont été trouvés dans les tableaux et corrigés :

1. `gfx_blit_argb_scaled()` (`src/kernel/drivers/gfx.c`) utilisait le voisin
   le plus proche : un 48 px peint à 44 px (tuiles du bureau), un 64 px à
   56 px, un 48 px à 40 px (tuiles du menu Démarrer), un 24 px à 20 px
   (Explorateur, Paramètres) ou un 16 px à 14/12 px (petites lignes,
   boutons de titre) perdaient des lignes et des colonnes et sortaient
   crénelés. Le rééchantillonnage fait maintenant la moyenne par aire des
   pixels sources couverts, pondérée par l'alpha (prémultiplié), et une
   interpolation bilinéaire au-delà de 64 px. Contrôle : les crops 16 px de
   `icones-menu-applis.png` et 24 px des captures de barre des tâches sont
   identiques pixel pour pixel aux tableaux du noyau ; les 44 px du bureau
   restent nets.
2. `tools/assets/mkicons.py` tirait la trame 64 px de To Do de la trame
   256 px de `tasks.ico`, qui est entièrement opaque sur fond noir. La
   fonction `frame()` ignore désormais une trame plus grande opaque quand
   l'ICO a des trames transparentes et rééchantillonne la trame 48 px
   transparente ; `wc_icon_todo_64` a retrouvé ses pixels transparents.

Aucune icône d'application ou de jeu ne reste à trouver : WinCraft est un
jeu original sans icône officielle (manette Fluent UI Games, MIT), la Météo
utilise le symbole Windows réel `U+E774`, et les autres applis réutilisent
les vraies icônes Windows du pack.
