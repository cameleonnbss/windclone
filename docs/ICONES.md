# Icônes d'applications et de jeux : audit avant / après

Ce document accompagne `docs/ICONS.md` (inventaire généré par
`tools/assets/mkicons.py`) et `resources/icons/NOTICE.md`. Il liste, pour
chaque icône, ce qu'elle était avant le chantier icônes (0.1.788) et ce
qu'elle est devenue, puis ce que le lot 0.1.805 a changé.

Résultat (0.1.867) : **90 identifiants, 450 tableaux** (16, 24, 32, 48 et
64 px). Chaque application, jeu, dossier et élément système a sa vraie icône :
soit une icône Windows du pack HaydenReeve/WindowsIcons (63), soit une icône
libre créditée (5 : Tetris et Visionneuse PDF en Fluent UI MIT, WinCraft en
textures CC0 ambientCG, DOOM en icône libre Chocolate Doom, GPL-2.0, artwork
de Helena Peic Tukuljac / @Hella, et le logo Windows 11 du bouton Démarrer,
géométrie du domaine public de `docs/windows-logo.svg`), soit un symbole réel
de la police Segoe Fluent Icons (22, symboles de coque seulement).
Aucune icône d'application, de jeu, de dossier ou d'élément système n'est un
dessin maison ni un glyphe Segoe Fluent de remplacement.

## Sources et licences

| Source | Dossier | Licence | Crédit |
| --- | --- | --- | --- |
| Pack HaydenReeve/WindowsIcons, **521 ICO au complet**, 63 utilisés | `resources/icons/windows/` | artwork Microsoft, voir `resources/icons/NOTICE.md` | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Fluent UI System Icons (Microsoft) : Tetris, Visionneuse PDF | `resources/icons/free/fluentui/` (ICO, `sources/tetris.svg`, `sources/document_pdf.svg`, `LICENSE` MIT) | MIT, copyright 2020 Microsoft Corporation | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| WinCraft : bloc de terre herbe, textures 64×64 ambientCG Grass001 + Ground037 | `resources/icons/free/wincraft/` (ICO, `sources/grass_top.png`, `sources/grass_side.png`, `LICENCE-ambientCG.txt`, `SOURCES.md`) | CC0 1.0 Universal | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Icône DOOM : Chocolate Doom `doom.svg` (artwork Helena Peic Tukuljac / @Hella, dépôt `chocolate-doom/icon` maintenu par Simon Howard) | `resources/icons/free/doom/` (`doom.ico`, `doom.png`, `sources/doom.svg`, `LICENSE-GPL-2.0.txt`, `SOURCES.md`) | GPL-2.0 | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `CONTRIBUTORS.md` |
| Logo Windows 11 du bouton Démarrer (`WC_ICON_START`), quatre carreaux `#0078d4` | `resources/icons/free/start/` (`start.ico`, `sources/start.svg`) | géométrie du domaine public, voir `resources/icons/NOTICE.md` | `docs/CREDITS.md`, `resources/icons/NOTICE.md`, `resources/icons/free/start/` |
| Segoe Fluent Icons (Microsoft) : symboles de coque | `resources/fonts/Segoe Fluent Icons.ttf` | EULA Microsoft copié à côté | `docs/CREDITS.md`, `resources/icons/NOTICE.md` |

Les fichiers sources d'origine (SVG ou PNG téléchargés sur GitHub, ou pour
WinCraft les deux PNG 64×64 CC0 du jeu) sont committés à côté des ICO.
`tools/assets/mkfreeicons.py` reconstruit chaque ICO multi-tailles (16, 24, 32,
48, 64 et 256 px) depuis sa source :

- un SVG Fluent UI est rendu au vecteur à chaque taille exacte ;
- l'icône DOOM (SVG carré 64×64 du projet Chocolate Doom, artwork de Helena
  Peic Tukuljac / @Hella, GPL-2.0, original inchangé) est rendue à chaque
  taille par resvg ; la trame 256 px est aussi enregistrée en PNG `doom.png` ;
- le logo Démarrer est dessiné à chaque taille avec la géométrie du SVG
  (carreaux et écarts en pixels entiers, pour garder les écarts transparents) ;
- le bloc WinCraft est projeté depuis `grass_top.png` et `grass_side.png` sur
  le cube isométrique du jeu (sommet haut `(0.5, 0.02)`, droite `(0.98, 0.26)`,
  avant `(0.5, 0.50)`, gauche `(0.02, 0.26)`, bas `(0.5, 0.98)`, faces
  latérales ombrées 224/256 et 160/256 comme les icônes de blocs du jeu),
  sur-échantillonné 4× (2× pour 256 px) puis réduit par LANCZOS. Aucun pixel
  n'est peint à la main et aucun fichier Mojang n'est utilisé.

Puis `tools/assets/mkicons.py` génère les tableaux du noyau
(`src/kernel/ui/desktop/icons_data.c`, `src/kernel/include/icons.h`) et
`docs/ICONS.md`. Quand un ICO n'a pas de trame à la taille demandée,
`mkicons.py` rééchantillonne la plus petite trame plus grande. Il ignore une
trame plus grande opaque alors que l'icône a des trames transparentes :
`tasks.ico` (To Do) livre une trame 256 px aplatie sur fond noir, donc la
trame 64 px vient de la trame 48 px transparente au lieu de recopier ce carré
noir.

## Liste avant / après

| Icône | Avant | Après | Note |
| --- | --- | --- | --- |
| `WC_ICON_CALC_APP` | Glyphe Segoe Fluent `U+E8EF` | `resources/icons/windows/applications/calculator.ico` (vraie icône Windows) | Remplacée (0.1.788) ; `WC_ICON_CALC` supprimé, `settings.c` utilise `WC_ICON_CALC_APP` |
| `WC_ICON_PAINT_APP` | Glyphe Segoe Fluent `U+E790` | `resources/icons/windows/applications/paint.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_SNIP_APP` | Glyphe Segoe Fluent `U+F7ED` | `resources/icons/windows/applications/snippingtool.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_CAMERA` | Glyphe Segoe Fluent `U+E722` | `resources/icons/windows/applications/camera.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_CONTACTS` | Glyphe Segoe Fluent `U+E77B` | `resources/icons/windows/applications/people.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_PHONE` | Glyphe Segoe Fluent `U+E717` | `resources/icons/windows/applications/yourphone.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_TODO` | Glyphe Segoe Fluent `U+E9D5` | `resources/icons/windows/applications/tasks.ico` (vraie icône Windows) | Remplacée (0.1.788) ; trame 64 px issue de la trame 48 px transparente |
| `WC_ICON_TETRIS_APP` | Glyphe Segoe Fluent `U+EA86` | `resources/icons/free/fluentui/tetris.ico` (Fluent UI Tetris App, MIT) | Remplacée (0.1.788), chaque trame rendue du SVG |
| `WC_ICON_DOOM_APP` | Favicon du projet Freedoom (BSD 3-Clause modifiée, 0.1.788), puis wordmark Doom de Wikimedia Commons (`PD-textlogo`, 0.1.820) | `resources/icons/free/doom/doom.ico` (icône libre Chocolate Doom, GPL-2.0, artwork Helena Peic Tukuljac / @Hella) | **Remplacée (0.1.860)** par la vraie icône libre du jeu, celle du projet Chocolate Doom (`chocolate-doom/icon`, commit `914d509208f005e1cca926e8b3aecb3a72fedeb9`, GPL-2.0, artwork de Helena Peic Tukuljac / @Hella, dépôt maintenu par Simon Howard / @fragglet) : SVG carré 64x64 rendu par resvg à chaque taille exacte (16, 24, 32, 48, 64 et 256 px), `doom.png` 256x256 et `doom.ico` ; l'ancien wordmark de Wikimedia Commons (`Doom – Game's logo.svg`, `PD-textlogo`, marque déposée) et ses fichiers sont retirés |
| `WC_ICON_WINCRAFT_APP` | Manette Fluent UI Games (MIT, 0.1.788) | `resources/icons/free/wincraft/wincraft.ico` (textures CC0 ambientCG) | **Remplacée (0.1.805)** : bloc de terre herbe isométrique projeté depuis les deux vraies textures 64×64 du jeu ; icône de style Minecraft libre, sans fichier Mojang |
| `WC_ICON_SOLITAIRE_APP` | Glyphe Segoe Fluent `U+EB51` | `resources/icons/windows/applications/solitaire.ico` (vraie icône Windows) | Remplacée (0.1.788) |
| `WC_ICON_WEATHER_APP` | Glyphe Segoe Fluent `U+E774` (globe réseau) | `resources/icons/windows/applications/weather.ico` (vraie icône Windows) | **Remplacée (0.1.805)** ; le globe `WC_ICON_NETWORK_GLOBE` reste pour le réseau |
| `WC_ICON_RECORDER_APP` | `files/audio.ico` (icône de fichier audio) | `resources/icons/windows/applications/voice.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Magnétophone |
| `WC_ICON_MEDIA_APP` | `files/video.ico` (icône de fichier vidéo) | `resources/icons/windows/applications/groove2.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Lecteur multimédia |
| `WC_ICON_VIDEO_APP` | `files/video.ico` (icône de fichier vidéo) | `resources/icons/windows/applications/movies.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Lecteur vidéo |
| `WC_ICON_TASKMGR_APP` | `devices/monitors/monitor.ico` (écran générique) | `resources/icons/windows/applications/taskmanager.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Gestionnaire des tâches |
| `WC_ICON_EVENTLOG_APP` | `devices/monitors/monitor.ico` (écran générique) | `resources/icons/windows/files/history.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : page et horloge réelles, pour l'Observateur d'événements |
| `WC_ICON_PDF_APP` | `folders/documents.ico` (dossier Documents) | `resources/icons/free/fluentui/pdf.ico` (Fluent UI Document PDF, MIT) | **Remplacée (0.1.805)** : icône Microsoft Fluent UI remplie en bleu d'accent ; Windows 11 ouvre les PDF dans Edge et n'a pas d'icône d'application PDF séparée |
| `WC_ICON_WORDPAD_APP` | `applications/notepad.ico` (icône du Bloc-notes) | `resources/icons/windows/files/office/worddocument.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Windows de document Word |
| `WC_ICON_CONTROL_APP` | `applications/settings.ico` (engrenage des Paramètres) | `resources/icons/windows/applications/controlpanel.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Panneau de configuration |
| `WC_ICON_REGEDIT_APP` | `files/generic.ico` (page blanche) | `resources/icons/windows/emblems/admintools.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône Outils d'administration (engrenage et coche) |
| `WC_ICON_DEVMGR_APP` | `applications/settings.ico` (engrenage des Paramètres) | `resources/icons/windows/devices/computerchip.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vraie icône de puce, pour le Gestionnaire de périphériques |
| `WC_ICON_STICKY_APP` | Absente du menu Démarrer | `resources/icons/windows/applications/stickynotes.ico` (vraie icône Windows) | **Ajoutée (0.1.805)** : Bloc-notes autocollants / Sticky Notes |
| `WC_ICON_SETUP_APP` | Tuile du bureau sans icône (page blanche) | `resources/icons/windows/applications/package.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : Installateur WindClone, vraie icône Windows de paquet ; la tuile, la fenêtre et le menu Démarrer l'utilisent |
| `WC_ICON_MUSIC` | `files/audio.ico` (note de musique) | `resources/icons/windows/folders/music.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vrai dossier Musique dans l'Explorateur |
| `WC_ICON_VIDEOS` | `files/video.ico` (film) | `resources/icons/windows/folders/videos.ico` (vraie icône Windows) | **Remplacée (0.1.805)** : vrai dossier Vidéos dans l'Explorateur |
| `WC_ICON_NOTEPAD` | `applications/notepad.ico` | Inchangée | Vraie icône Windows déjà utilisée (Bloc-notes) |
| `WC_ICON_BROWSER` | `applications/edge.ico` | Inchangée | Vraie icône Windows déjà utilisée (Navigateur) ; la tuile du bureau et le menu Démarrer l'affichent désormais aussi (bug corrigé en 0.1.805) |
| `WC_ICON_PHOTOS` | `applications/photos.ico` | Inchangée | Vraie icône Windows déjà utilisée (Photos) |
| `WC_ICON_STORE` | `applications/store.ico` | Inchangée | Vraie icône Windows déjà utilisée (Store, Applications) |
| `WC_ICON_CALENDAR` | `applications/calendar.ico` | Inchangée | Vraie icône Windows déjà utilisée (Calendrier) |
| `WC_ICON_TERMINAL` | `applications/terminal.ico` | Inchangée | Vraie icône Windows déjà utilisée (Terminal, Invite de commandes) |
| `WC_ICON_SETTINGS` | `applications/settings.ico` | Inchangée | Vraie icône Windows déjà utilisée (Paramètres) |
| `WC_ICON_EXPLORER` | `folders/explorer.ico` | Inchangée | Vraie icône Windows déjà utilisée (Explorateur ; aussi pour la 2e fenêtre Explorateur) |

## Applications, dossiers et surfaces après 0.1.805

| Application ou élément | Icône | Fichier source | Statut |
| --- | --- | --- | --- |
| Météo | `WC_ICON_WEATHER_APP` | `applications/weather.ico` | Vraie icône Windows (0.1.805) |
| Magnétophone | `WC_ICON_RECORDER_APP` | `applications/voice.ico` | Vraie icône Windows (0.1.805) |
| Lecteur multimédia | `WC_ICON_MEDIA_APP` | `applications/groove2.ico` | Vraie icône Windows (0.1.805) |
| Lecteur vidéo | `WC_ICON_VIDEO_APP` | `applications/movies.ico` | Vraie icône Windows (0.1.805) |
| Gestionnaire des tâches | `WC_ICON_TASKMGR_APP` | `applications/taskmanager.ico` | Vraie icône Windows (0.1.805) |
| Observateur d'événements | `WC_ICON_EVENTLOG_APP` | `files/history.ico` | Vraie icône Windows (0.1.805) |
| Visionneuse PDF | `WC_ICON_PDF_APP` | `free/fluentui/pdf.ico` | Icône libre Fluent UI Document PDF, MIT (0.1.805) |
| WordPad | `WC_ICON_WORDPAD_APP` | `files/office/worddocument.ico` | Vraie icône Windows (0.1.805) |
| Panneau de configuration | `WC_ICON_CONTROL_APP` | `applications/controlpanel.ico` | Vraie icône Windows (0.1.805) |
| Éditeur de registre | `WC_ICON_REGEDIT_APP` | `emblems/admintools.ico` | Vraie icône Windows (0.1.805) |
| Gestionnaire de périphériques | `WC_ICON_DEVMGR_APP` | `devices/computerchip.ico` | Vraie icône Windows (0.1.805) |
| Bloc-notes autocollants | `WC_ICON_STICKY_APP` | `applications/stickynotes.ico` | Vraie icône Windows (0.1.805) |
| Installateur WindClone | `WC_ICON_SETUP_APP` | `applications/package.ico` | Vraie icône Windows (0.1.805) |
| Explorateur : Musique, Vidéos | `WC_ICON_MUSIC`, `WC_ICON_VIDEOS` | `folders/music.ico`, `folders/videos.ico` | Vraies icônes Windows (0.1.805) |
| Explorateur, dossiers et fichiers | `WC_ICON_EXPLORER`, `WC_ICON_FOLDER`, `WC_ICON_FILE_*` | `resources/icons/windows/` | Vraies icônes Windows, inchangées |
| Paramètres rapides, zone de notification, boutons de fenêtre | glyphes Segoe Fluent | `resources/fonts/Segoe Fluent Icons.ttf` | Symboles Windows réels de la coque, pas des icônes d'application |

## Menu Démarrer : ajouts et corrections (0.1.805)

« Toutes les applications » compte 60 entrées sur 3 colonnes de 20 et
`kernel_apps[]` passe de 20 à 25 applications du noyau. Chaque appli a un nom en
français et en anglais (`i18n.c`) et une icône réelle :

| Programme | Français | English | Icône | État |
| --- | --- | --- | --- | --- |
| `sticky` | Bloc-notes autocollants | Sticky Notes | `WC_ICON_STICKY_APP` | Ajoutée au menu Démarrer (l'appli existait sans entrée) |
| `eventlog` | Observateur d'événements | Event Viewer | `WC_ICON_EVENTLOG_APP` | Ajoutée au menu Démarrer (l'appli existait sans entrée) ; `app_devmgr` sans accent corrigé |
| `devmgr` | Gestionnaire de périphériques | Device Manager | `WC_ICON_DEVMGR_APP` | Ajoutée au menu Démarrer (l'appli existait sans entrée) |
| `pdf` | Visionneuse PDF | PDF Viewer | `WC_ICON_PDF_APP` | Ajoutée au menu Démarrer (le nom FR/EN existait déjà) |
| `installer` | Installateur WindClone | WindClone Setup | `WC_ICON_SETUP_APP` | Ajoutée au menu Démarrer et à la commande Exécuter |

Corrections liées :

- La tuile du bureau « Navigateur » et la tuile « Installer Windclone »
  affichaient une page blanche : `draw_icon` appelait `draw_window_icon` sur
  le logement `WIN_PROGRAM`, dont le titre est vide. `draw_icon` résout
  maintenant l'icône par le libellé de la tuile et `window_icon_for` connaît
  `Browser`/`Navigateur` → Edge et `Install WindClone`/`Installer Windclone`
  → paquet.
- `window_icon_for` mappe aussi les nouveaux kinds et noms (`media`,
  `recorder`, `wordpad`, `weather`, `tasklist`, `eventlog`/`eventvwr`, `pdf`,
  `video`/`vidplay`, `control`/`panneau`, `regedit`, `devmgr`/`gestionnaire`,
  `sticky`) ; `WIN_EXPLORER2` affiche l'icône de l'Explorateur.
- Le dialogue Exécuter accepte `recorder` et `installer` (les autres applis y
  étaient déjà).
- `program_icon` du menu Démarrer et les 12 tuiles épinglées utilisent les
  nouvelles icônes ; `pins[]` garde 12 tuiles.

## Revue complète des 89 icônes (0.1.805)

Chaque icône de `docs/ICONS.md` a été relue sur une planche des cinq tailles
stockées (16, 24, 32, 48 et 64 px, plus les trames 256 px des ICO) :

| Famille | Nombre | Contrôle |
| --- | --- | --- |
| Pack Windows HaydenReeve/WindowsIcons | 63 | Vraies icônes Windows/documents/dossiers/symboles ; trames natives 16, 24, 32, 48, 64 et 256 px dans les ICO (sauf `tasks.ico` sans trame 24 px, obtenue par Lanczos depuis la trame 32 px) ; nettes, non vides, non déformées ; aucune dessinée à la main. Le pack complet (521 ICO) est committé |
| Fluent UI System Icons (Microsoft, MIT) : Tetris, Visionneuse PDF | 2 | SVG officiels avec chaque trame rendue à sa taille exacte par `mkfreeicons.py` (16, 24, 32, 48, 64, 256 px), remplis en `#0078D4` ; nets aux cinq tailles |
| WinCraft (textures CC0 ambientCG) | 1 | Bloc de terre herbe isométrique projeté depuis `grass_top.png`/`grass_side.png` 64×64 aux six tailles ; net à 16 px (cube lisible) et 256 px ; aucune texture Mojang |
| Icône DOOM (Chocolate Doom, GPL-2.0, artwork Helena Peic Tukuljac / @Hella) | 1 | SVG carré 64×64 rendu par resvg aux six tailles exactes (16, 24, 32, 48, 64 et 256 px), original inchangé ; vraie icône d'application du jeu, nette et lisible de 16 à 256 px sur fond clair comme sur fond sombre ; remplace le wordmark Wikimedia en 0.1.860 |
| Glyphes Segoe Fluent Icons (Microsoft) | 22 | Symboles réels de la police Windows 11 (Wi-Fi, volume, batterie, chevrons, boutons de fenêtre…), rendus par la police à chaque taille ; ce ne sont pas des icônes d'application |

Icônes remplacées, ajoutées ou améliorées dans ce lot (0.1.805) :

- 14 icônes d'applis, de jeux et de dossiers remplacées par leur vraie icône
  Windows ou leur icône libre : Météo, Magnétophone, Lecteur multimédia,
  Lecteur vidéo, Gestionnaire des tâches, Observateur d'événements, WordPad,
  Panneau de configuration, Éditeur de registre, Gestionnaire de
  périphériques, Installateur WindClone, dossiers Musique et Vidéos, et
  Visionneuse PDF (Fluent UI Document PDF).
- 1 icône ajoutée : Bloc-notes autocollants.
- `WC_ICON_WINCRAFT_APP` : la manette Fluent UI Games est remplacée par le
  bloc de terre herbe isométrique de WinCraft, projeté depuis ses vraies
  textures CC0. Le dossier GPL-3.0 `resources/icons/free/win11-theme/` reste
  supprimé : toutes les icônes libres sont MIT, CC0, domaine public ou BSD.
- `WC_ICON_DOOM_APP` (étape 0.1.820) : le favicon du projet Freedoom est
  remplacé par le wordmark DOOM de Wikimedia Commons (domaine public
  `PD-textlogo`, auteurs id Software et Bethesda Softworks, marque déposée
  signalée). Ce wordmark est lui-même remplacé en 0.1.860 par l'icône libre
  Chocolate Doom (GPL-2.0), voir la section dédiée ci-dessous. Le dossier
  `resources/icons/free/freedoom/` est supprimé ; le WAD reste sous licence
  Freedoom BSD modifiée.

## Vérification

```sh
python3 tools/ci/check-icons.py   # ou make check-icons
make -j4                          # construit l'ISO 0.1.805
make test-cxx
```

`check-icons.py` exige que chaque `WC_ICON_*` de l'interface existe, ait des
pixels réels aux cinq tailles, ne soit pas un aplat ni un doublon, que chaque
ICO cité soit présent et que `docs/ICONS.md` corresponde aux sources. Avec ce
lot (0.1.820) : **89 identifiants, 445 tableaux** (16/24/32/48/64 px), aucun
placeholder, aucun doublon, chaque appel couvert, chaque ICO cité présent
(63 ICO du pack Windows, `free/doom/doom.ico`, `free/fluentui/tetris.ico`,
`free/fluentui/pdf.ico`, `free/wincraft/wincraft.ico`).

`make test-cxx` était rouge sur `main` 0.1.804 : `tests/cxx/wincraft_caves_test.cpp`
n'excluait pas la torche de redstone (ajoutée en 0.1.803, lumière 7) de sa
boucle « seuls la torche et la lave émettent de la lumière ». L'assertion est
corrigée (la torche de redstone émet 7, vérifié explicitement ; `main` 0.1.817
l'a reprise de son côté) ; `make test-cxx` est vert de bout en bout.

## Vérification réelle (QEMU, 1024×768)

Captures réelles produites par `python3 tools/shots/icons-shots.py all` sur
l'ISO 0.1.820 et relues une à une :

| Capture (`docs/screenshots/`) | Ce qu'elle montre |
| --- | --- |
| `icones-bureau.png` | Bureau complet : tuiles Navigateur (Edge), Installer WindClone (paquet, plus de page blanche), WinCraft (bloc de terre herbe), Solitaire, DOOM (logo DOOM rouge), Tetris, Paint, Outil Capture, Caméra, Contacts, Téléphone, To Do ; icônes du pack Windows (Ce PC, Documents, Paramètres, Corbeille, Calculatrice, dossiers et fichiers) |
| `icones-menu-demarrer.png` | Menu Démarrer, vue épinglée (12 tuiles) : Calculatrice, Explorateur, Paramètres, Lecteur multimédia (groove), Magnétophone (voice), Bloc-notes, Navigateur, Photos, Gestionnaire des tâches (taskmanager), WordPad (document Word), Météo (weather), Paint |
| `icones-menu-recherche-doom.png` | Recherche `doom` : résultat DOOM à 16 px avec le logo DOOM rouge et les fichiers trouvés |
| `icones-menu-recherche-pdf.png` | Recherche `pdf` : résultat « PDF Viewer » à 16 px avec l'icône Fluent UI Document PDF et le fichier `/docs/demo.pdf` |
| `icones-menu-applis.png` | « Toutes les applications » (60 entrées, 3 colonnes de 20) : Event Viewer, Device Manager, Sticky Notes, PDF Viewer, WindClone Setup, Control Panel, Registry Editor, Video Player, Voice Recorder, Weather, Media Player, Task Manager, WordPad y figurent à 16 px avec leur icône |
| `icones-explorateur.png` | Explorateur : icônes de la barre d'outils, du volet rapide (dont les vrais dossiers Musique et Vidéos), dossiers, documents, PDF, CSV et lecteur |
| `icones-barre-taches-1.png` | Barre des tâches avec Paint, Outil Capture, Caméra, Contacts et Téléphone ouverts (24 px natifs) |
| `icones-barre-taches-2.png` | Barre des tâches avec To Do, WinCraft, DOOM, Tetris et Solitaire ouverts (24 px natifs) |
| `icones-barre-taches-3.png` | Barre des tâches avec Météo, Magnétophone, Lecteur multimédia, Visionneuse PDF, Observateur d'événements et Gestionnaire de périphériques ouverts (24 px natifs) |
| `icones-zoom.png` | Assemblage de recadrages réels : bureau 44 px (zoom 3×), tuiles du menu Démarrer (zoom 3×), « Toutes les applications » 16 px (zoom 4×), boutons de barre des tâches 24 px (zoom 3×) ; aucun carré vide, aucune icône déformée |

Ces captures datent de 0.1.820 : le tile DOOM y montre le wordmark rouge
d'alors. L'icône actuelle (0.1.860) est l'icône Chocolate Doom ; les captures
n'ont pas été refaites dans ce lot.

Relu en détail :

- **Bureau** : Navigateur affiche l'icône Edge et Install WindClone l'icône
  de paquet (le bug de la page blanche est corrigé) ; WinCraft montre le bloc
  de terre herbe isométrique, net aux 44 px ; DOOM le logo DOOM rouge de
  Wikimedia Commons ; Tetris les blocs bleus ; Solitaire les cartes.
- **Menu Démarrer** : les 12 tuiles épinglées ont leur icône réelle ; Météo
  (soleil et nuage), Magnétophone (micro), Gestionnaire des tâches (courbe),
  WordPad (document Word) et Lecteur multimédia (disque groove) remplacent
  les anciennes icônes de fichier ou le glyphe réseau. « Toutes les
  applications » montre les nouvelles entrées (Event Viewer, Device Manager,
  Sticky Notes, PDF Viewer, WindClone Setup) à 16 px ; la recherche `pdf`
  renvoie bien PDF Viewer et `/docs/demo.pdf`.
- **Explorateur** : la navigation montre les vrais dossiers Musique (rose) et
  Vidéos (violet).
- **Barre des tâches** : les six applis ouvertes en 0.1.805 (Météo,
  Magnétophone, Lecteur multimédia, PDF, Observateur d'événements,
  Gestionnaire de périphériques) affichent leur icône nette à 24 px ; la zone
  de notification garde ses glyphes Segoe Fluent réels.

## Applis Windows 11 (0.1.835)

Lot « applis Windows 11 » : les neuf applications demandées sont accessibles
au menu Démarrer et sur le bureau, avec les vraies icônes du pack déjà présent
dans `resources/icons/windows/applications/` (aucun nouvel ICO, aucun nouvel
identifiant : toujours **89 ids, 445 tableaux**).

| Appli | Icône réelle | Bureau | Menu Démarrer | Fenêtre |
| --- | --- | --- | --- | --- |
| Bloc-notes | `notepad.ico` (`WC_ICON_NOTEPAD`) | tuile `Bloc-notes` | épingle 6 + Toutes les applications | `notewin.c`, menu Fichier/Édition/Format/Affichage |
| Paint | `paint.ico` (`WC_ICON_PAINT_APP`) | tuile `Paint` | épingle 12 + Toutes les applications | `paint.c`, barre de commandes et dialogues |
| Calculatrice | `calculator.ico` (`WC_ICON_CALC_APP`) | tuile `Calculatrice` | épingle 1 + Toutes les applications | `calcwin.c`, modes standard à graphique |
| Paramètres | `settings.ico` (`WC_ICON_SETTINGS`) | tuile `Paramètres` | épingle 3 + Toutes les applications | `settings.c`, rail et recherche |
| Photos | `photos.ico` (`WC_ICON_PHOTOS`) | tuile `Photos` | épingle 8 + Toutes les applications | `photowin.c`, visionneuse |
| Lecteur multimédia | `groove2.ico` (`WC_ICON_MEDIA_APP`) | tuile `Lecteur multimédia` | épingle 4 + Toutes les applications | `mediawin.c`, lecture WAV |
| Terminal | `terminal.ico` (`WC_ICON_TERMINAL`) | tuile `Terminal` | Toutes les applications + recherche | `WIN_TERM`, onglets et invite |
| Gestionnaire des tâches | `taskmanager.ico` (`WC_ICON_TASKMGR_APP`) | tuile `Gestionnaire des tâches` | épingle 9 + Toutes les applications | `taskmgr.c`, onglets et terminaison |
| Store | `store.ico` (`WC_ICON_STORE`) | tuile `Store` | Toutes les applications + recherche | `storewin.c/.h`, nouvelle fenêtre |

- **Store** (`src/kernel/ui/apps/storewin.c`, `src/kernel/include/storewin.h`) :
  fenêtre `WIN_STORE` avec barre de menus Fichier/Affichage/Aide et vrais menus
  déroulants (Actualiser, Fermer, Accueil/Applications/Jeux, À propos de Store),
  rail de navigation, champ de recherche, catalogue de 15 applications (les neuf
  ci-dessus plus WordPad, Météo, Magnétophone, WinCraft, DOOM, Tetris,
  Solitaire), cartes avec icônes réelles 32 px, panneau de détail et bouton
  `Ouvrir` qui lance l'application via `desktop_launch_app()`. Interface FR/EN
  (clés `store_*` et `app_store`/`app_terminal` dans `i18n.c`). Journal
  `store: opened/closed/menu/refresh/tab/search/select/launch/about`.
- **Bureau** : six raccourcis ajoutés dans `icons[]` (17 -> 23), placés en haut
  à droite (`x=588`, `x=668`, `x=748`, `y=28/108/188`) au-dessus de la fenêtre
  Terminal ouverte au démarrage, sans masquer le fond de bureau cliqué par
  les scénarios existants (`700,150`) : Bloc-notes, Photos, Lecteur multimédia,
  Terminal, Store, Gestionnaire des tâches. Double-clic, touche Entrée et
  menu contextuel `Ouvrir` passent par `desktop_open_icon_app()` et lancent la
  vraie fonction d'ouverture de chaque appli ; icône de titre et de barre des
  tâches via `window_icon_for()`.
- **Menu Démarrer** : `store` et `terminal` ajoutés à `kernel_apps[]`,
  `display_name()`, `program_icon()` et aux priorités d'affichage ; les 12
  épingles par défaut ne changent pas. « Toutes les applications » liste 60
  lignes visibles (dont Store et Terminal) et 74 outils en ligne de commande
  cachés (134 entrées au total) ; la recherche `store` et `terminal` les
  trouve et Entrée les lance.
- **Lancement** : `store`, `terminal`/`wt`, `settings` sont acceptés par
  `launch_program()`, `perform_menu_action()`, la boîte Exécuter (liste, exécution
  et complétion Tab) ; le catalogue Store ouvre Paramètres et Terminal, et
  `launch_program()` accepte aussi `store`.
- **Vérification** : `python3 tools/ci/check-icons.py` vert (89 ids, 445
  tableaux, 0 placeholder, 0 doublon, chaque appel couvert, chaque ICO présent) ;
  `docs/ICONS.md` régénéré par `tools/assets/mkicons.py` avec les nouveaux appels
  (`storewin.c`, `desktop.c`, `startmenu.c`). `make test-cxx` vert. Scénarios QEMU
  réels sur l'ISO 0.1.835 : Store depuis le bureau (menus, Actualiser, Jeux,
  Accueil, sélection Terminal, Ouvrir, Fermer), les six tuiles bureau ouvrent
  leur fenêtre, recherche du menu Démarrer `store` et `terminal` avec lancement,
  `allprograms` et `startpin` verts.

## Icône DOOM libre et audit des 89 icônes (0.1.860)

### Icône DOOM : Chocolate Doom (GPL-2.0)

L'icône de DOOM n'est plus le wordmark de Wikimedia Commons (`PD-textlogo`,
marque déposée, lisible seulement en grand) : c'est la **vraie icône libre du
jeu**, celle du projet Chocolate Doom, `doom.svg` du dépôt
https://github.com/chocolate-doom/icon (commit
`914d509208f005e1cca926e8b3aecb3a72fedeb9`, 2022-06-16, Simon Howard, « Resize
to 64x64, add to README. »). L'artwork est de **Helena Peic Tukuljac
(@Hella)**, publié sur chocolate-doom/chocolate-doom#1020 en 2019 ; le dépôt
est maintenu par **Simon Howard (@fragglet)**. Licence **GPL-2.0** (`COPYING`
du dépôt copié en `LICENSE-GPL-2.0.txt`), la même que le moteur doomgeneric.
« DOOM » est une marque de son titulaire ; WindClone n'est ni affilié ni
approuvé par id Software.

| Élément | Détail |
| --- | --- |
| Source | `resources/icons/free/doom/sources/doom.svg`, original inchangé (SVG carré 64×64, sha256 `56f659f56184ab83ebfa2047438d16ed90ea893d37c45337f11d504e4eaa4eeb`) |
| Licence | GPL-2.0 (`resources/icons/free/doom/LICENSE-GPL-2.0.txt`), provenance dans `SOURCES.md` |
| Fichiers générés | `doom.ico` (trames 16, 24, 32, 48, 64 et 256 px, chacune rendue du SVG à sa taille exacte par resvg via `tools/assets/mkfreeicons.py`) et `doom.png` (256×256) |
| Tableau noyau | `WC_ICON_DOOM_APP` dans `src/kernel/ui/desktop/icons_data.c` (16 à 64 px), régénéré par `tools/assets/mkicons.py` |
| Emplacements | Bureau (tuile `DOOM`), menu Démarrer (épingle, Toutes les applications, recherche `doom`), Store (catalogue et carte de détail), barre des tâches et icône de fenêtre, via `desktop.c`, `startmenu.c` et `storewin.c` |
| Ancien wordmark retiré | `sources/doom_logo.svg`, `doom_logo.png`, `LICENSE-PUBLIC-DOMAIN.txt` supprimés ; le WAD Freedoom reste inchangé |

L'icône a été relue sur une planche des tailles 16, 24, 32, 48, 64 et 256 px
sur fond clair et sur fond sombre : elle reste lisible et nette à toutes les
tailles. Co-auteurs du commit : Helena Peic Tukuljac (@Hella), Simon Howard
(@fragglet), Claude et Freebuff.

Vérification réelle dans QEMU (1024×768) sur l'ISO 0.1.860, captures réelles
enregistrées dans `docs/screenshots/` :

| Capture | Ce qu'elle montre |
| --- | --- |
| `icones-doom-0.1.860-bureau.png` | Bureau : tuile `DOOM` en bas à gauche avec l'icône Chocolate Doom, plus les autres tuiles et le fond Bloom |
| `icones-doom-0.1.860-demarrer.png` | Menu Démarrer, recherche `doom` : résultat DOOM à 16 px avec la nouvelle icône (journal `wm: start search doom apps=1 files=2 settings=0 recent=0`) |
| `icones-doom-0.1.860-store.png` | Store, onglet Games, carte DOOM sélectionnée (icône 32 px dans la carte et dans le panneau de détail) ; journal `store: tab Jeux` puis `store: select doom` |

Le journal série confirme aussi le contrôle des icônes au démarrage :
`icons: 89 ids x 5 sizes, 445 arrays, 0 placeholders, real icons from the
ISO`.

### Audit des 89 icônes de `docs/ICONS.md`

Chaque ligne de `docs/ICONS.md` (89 identifiants, 445 tableaux) a été
contrôlée : existence du fichier source, en-tête ICO et décodage de toutes ses
trames, présence des tableaux 16/24/32/48/64 px dans `icons_data.c`,
description (« Shows ») et correspondance avec l'application ou l'élément de
l'interface. Les tableaux générés ont été reconstruits par
`tools/assets/mkicons.py` : `icons_data.c` et `icons.h` sont identiques octet
pour octet (hors le nouveau DOOM), et `docs/ICONS.md` est régénéré.

| Famille | Nombre | Existe et format | Tailles | Correspondance |
| --- | --- | --- | --- | --- |
| Pack HaydenReeve/WindowsIcons | 63 | 63 ICO présents, en-tête ICO valide, toutes les trames décodées | 16/24/32/48/64 px natifs sauf `tasks.ico` et `package.ico` (pas de 24 ni 64 px natifs, 256 px aplatie opaque : 24 px dérivé du 32 px transparent, 64 px du 48 px transparent) ; 256 px présent partout | Planche visuelle des 63 et zooms 256 px : chaque image correspond à son libellé et à son usage (dossiers, fichiers, applis Windows, symboles) |
| Fluent UI System Icons (MIT) | 2 | `tetris.ico`, `pdf.ico` : chaque trame rendue du SVG à sa taille | 16 à 256 px, 24/32/48/64/256 exacts | Blocs tombants pour Tetris, page « PDF » pour la Visionneuse PDF |
| WinCraft (textures CC0 ambientCG) | 1 | `wincraft.ico` : cube de terre herbe projeté depuis les deux PNG 64×64 | 16 à 256 px | Bloc de terre herbe isométrique pour WinCraft ; aucun fichier Mojang |
| Chocolate Doom (GPL-2.0) | 1 | `free/doom/doom.ico` : trames rendues du SVG carré 64×64 | 16 à 256 px | Icône du jeu DOOM (nouvelle en 0.1.860) |
| Glyphes Segoe Fluent Icons (Microsoft) | 22 | Police `Segoe Fluent Icons.ttf` présente, glyphe rendu à chaque taille | 16/24/32/48/64 px | Symboles de coque (Wi-Fi, volume, batterie, chevrons, boutons de fenêtre, corbeille de la barre, etc.), aucun ne sert d'icône d'application |

Corrections apportées par ce lot :

- **DOOM** : wordmark Wikimedia (`PD-textlogo`) remplacé par l'icône libre
  Chocolate Doom (GPL-2.0) sur le bureau, le menu Démarrer, le Store, la barre
  des tâches et la fenêtre.
- **`docs/ICONS.md`** : numéros de ligne des 345 appels régénérés (ils
  dataient de 0.1.835 ; 0.1.836 à 0.1.859 avaient déplacé le code).
- **Trames manquantes** : `docs/ICONS.md` et `docs/ICONES.md` indiquaient à
  tort que seul `tasks.ico` manquait de trame 24 px ; `package.ico` manque
  aussi des trames 24 et 64 px, et les deux fichiers livrent une trame 256 px
  aplatie sur fond opaque. Le générateur l'ignorait déjà pour le 64 px ; la
  règle est maintenant écrite dans `docs/ICONS.md` (généré).
- **Contrôle renforcé** : `tools/ci/check-icons.py` vérifie désormais que la
  colonne « Source file » et la colonne « Sizes » de chaque ligne de
  `docs/ICONS.md` correspondent au générateur, en plus des contrôles existants
  (existence, tailles stockées, placeholders, doublons, ICO 256 px, appels).

## Lot fidélité Windows 11 0.1.867

- **Logo du bouton Démarrer** : il n'est plus tracé par `draw_logo`. C'est
  maintenant une vraie icône du catalogue, `WC_ICON_START` (90e icône),
  rasterisée aux tailles 16, 24, 32, 48, 64 et 256 px dans
  `resources/icons/free/start/start.ico` par `tools/assets/mkfreeicons.py`
  depuis la géométrie de `resources/icons/free/start/sources/start.svg`
  (même dessin que `docs/windows-logo.svg`, quatre carreaux `#0078d4`).
  La barre des tâches la dessine en 24 px (`gfx_blit_argb` dans
  `desktop.c`). `docs/ICONS.md` passe à 90 icônes et 450 tableaux ARGB.
- **Pictogrammes de la barre d'outils du navigateur** : les 14 glyphes
  Segoe Fluent 16×16 de `src/browser/render/browser_icons.h` (BACK U+E72B,
  FWD U+E72A, RELOAD U+E72C, STOP U+E711, HOME U+E80F, STAR U+E734,
  LOCK U+E72E, PAGE U+E7C3, SEARCH U+E721, CONTACT U+E77B, COLLECTIONS
  U+E8A4, DOWNLOAD U+E896, HISTORY U+E81C, PLUS U+E710) sont désormais
  audités par `tools/ci/check-icons.py` : 14 noms et codes conformes à
  `tools/assets/mkbrowsericons.py`, 256 valeurs alpha par masque, aucun
  masque vide ou en double, chaque glyphe utilisé par `browser_gfx_ui.c`.
  Ils restent des symboles d'interface hors énumération `WC_ICON_*`, comme
  les glyphes Segoe Fluent du shell.

## Lot applis Windows 11 0.1.872

- Aucune nouvelle icône : l'écran « Arrêter ou se connecter » réutilise
  les avatars de comptes 16 px du catalogue `WC_ICON_*` (déjà crédités) et
  les boîtes Ouvrir / Enregistrer sous gardent les glyphes existants.
  `tools/ci/check-icons.py` reste vert (90 ids, 450 tableaux ARGB,
  14 glyphes du navigateur).

## Ce qui reste

- Les anciennes captures `icones-*.png` de `docs/screenshots/` datent de
  0.1.820 et montrent l'ancien wordmark DOOM ; les captures 0.1.860
  `icones-doom-0.1.860-*.png` montrent l'icône Chocolate Doom actuelle. Les
  refaire toutes n'est pas nécessaire ; ce serait un lot de captures séparé.
