# Screenshots

All PNG files named `*-<version>.png` are real QEMU framebuffer captures of the
WindClone ISO built from the `main` branch at that version. They are driven with
real PS/2 mouse and keyboard input through
[`tools/shots/readme-shots.py`](../../tools/shots/readme-shots.py), the same
monitor/QMP path as `tools/qemu/qemu-desktop.py`. They are not mock-ups.

<!-- readme:captures:start -->
## README set — version 0.1.847

Built from the `0.1.847` source tree and captured with
`python3 tools/shots/readme-shots.py all`. Screen size is 1024×768,
default account `user`, local date 31 December 2026.

| File | What it shows |
|---|---|
| `desktop-0.1.847.png` | Desktop — Windows 11-style wallpaper, icons and taskbar. |
| `start-menu-0.1.847.png` | Start menu — pinned apps, search and power controls. |
| `explorer-0.1.847.png` | Explorer — navigation pane, ribbon, address bar and files. |
| `browser-github-0.1.847.png` | Browser — `github.com/cameleonnbss/windclone` over HTTPS. |
| `browser-wikipedia-0.1.847.png` | Browser — the French Wikipedia article on Windows 11. |
| `wincraft-0.1.847.png` | WinCraft — survival world with trees, water, a mob and the hotbar. |
| `wincraft-0.1.847-nether.png` | WinCraft — the Nether from the return-portal shelf: lava sea under the crimson fog (`tools/tests/wincraft-nether-test.py`). |
| `wincraft-0.1.847-fortress.png` | WinCraft — inside a Nether fortress: nether brick corridor, fences and the crimson fog (`tools/tests/wincraft-nether-test.py`). |
| `doom-0.1.847.png` | DOOM — E1M1 with the Freedoom IWAD, pistol and status bar. |
| `win32-exe-0.1.847.png` | Windows `.exe` — TinyNotebook, a real Win32 window, running over the terminal. |
| `unix-terminal-0.1.847.png` | Unix terminal — POSIX `sh`: `uname`, `/etc/os-release`, root tree, `id` and `df -h`. |

The capture script needs a built ISO (`make`) and QEMU:

```bash
make readme-captures
```

This builds the ISO if needed, takes the captures, then runs
`tools/ci/update-readme.py` to update both READMEs, this page, the banners,
the social preview and the activity graphs. Choose one session with
`python3 tools/shots/readme-shots.py a|b|c|d|e [iso]`.
<!-- readme:captures:end -->

## Jeux et correctifs visuels (0.1.783)

Captures reelles prises dans QEMU (1024×768). WinCraft : harnais
`tools/tests/wincraft-test.py` et outil `tools/shots/wincraft-docs-shots.py`.
Defauts visuels : scenarios `clock743`, `camera743` et `find` de
`tools/qemu/qemu-desktop.py` sur l'ISO 0.1.783.

| File | What it shows |
|---|---|
| `wincraft-menu-titre.png` | WinCraft title screen: logo, Solo / Options / Quitter over the 3D panorama. |
| `wincraft-monde-3d.png` | WinCraft Solo world in 3D: terrain, trees, chest, ore, water, crosshair, hearts, hunger and hotbar. |
| `wincraft-inventaire.png` | WinCraft inventory: 2×2 grid, storage rows, hotbar, crafted planks and sticks. |
| `wincraft-etabli-crafting.png` | WinCraft crafting table screen: 3×3 grid, result slot, storage, with a recipe in place. |
| `wincraft-four.png` | WinCraft furnace screen: input, fuel and output slots. |
| `wincraft-coffre.png` | WinCraft chest screen: 27 storage slots. |
| `defaut-barre-titre-avant-horloge.png` | Before the fix: colored noise in the Mica band above the Clock title bar. |
| `defaut-barre-titre-apres-horloge.png` | After the fix (`gfx_local_backdrop` low-resolution interpolation): smooth title bar above the Clock window. |
| `defaut-barre-titre-avant-camera.png` | Before the fix: colored noise above the Camera title bar. |
| `defaut-barre-titre-apres-camera.png` | After the fix: smooth title bar above the Camera window. |
| `defaut-fenetres-find-avant.png` | Before the fix: six `find` program windows stacked in cascade when `find` runs from the terminal. |
| `defaut-fenetres-find-apres.png` | After the fix: `find`, `sort` and `fc` print in the terminal; no extra window is opened. |

## Icônes et applis 0.1.820 : pack 521 ICO, logo DOOM libre, menu Démarrer

Captures réelles de QEMU (1024×768) sur l'ISO 0.1.820, produites par
`python3 tools/shots/icons-shots.py all` et relues une à une.

Note 0.1.860 : ces captures montrent le wordmark DOOM d'alors ; l'icône
actuelle est l'icône libre Chocolate Doom (GPL-2.0, artwork de Helena Peic
Tukuljac / @Hella), voir `docs/ICONES.md`.

| File | What it shows |
|---|---|
| `icones-bureau.png` | Desktop: Browser (Edge), Install WindClone (package), WinCraft grass-block cube, DOOM (red DOOM wordmark from Wikimedia Commons), Tetris, Solitaire, Paint, Snipping Tool, Camera, Contacts, Phone, To Do and the Windows-pack icons. |
| `icones-menu-demarrer.png` | Start menu pinned grid (12 tiles): Calculator, Explorer, Settings, Media Player, Voice Recorder, Notepad, Browser, Photos, Task Manager, WordPad, Weather, Paint, all with their real icons. |
| `icones-menu-recherche-doom.png` | Start menu search `doom`: DOOM result at 16 px with the new DOOM logo. |
| `icones-menu-recherche-pdf.png` | Start menu search `pdf`: PDF Viewer at 16 px with the Fluent UI Document PDF icon, and `/docs/demo.pdf`. |
| `icones-menu-applis.png` | All apps (60 entries, 3 columns of 20): Event Viewer, Device Manager, Sticky Notes, PDF Viewer, WindClone Setup, Control Panel, Registry Editor, Video Player, Voice Recorder, Weather, Media Player, Task Manager and WordPad at 16 px. |
| `icones-explorateur.png` | Explorer: toolbar, quick access (real Music and Videos folders), files, PDF, CSV and drive icons. |
| `icones-barre-taches-1.png` | Taskbar with Paint, Snipping Tool, Camera, Contacts and Phone open (native 24 px). |
| `icones-barre-taches-2.png` | Taskbar with To Do, WinCraft, DOOM (new logo), Tetris and Solitaire open (native 24 px). |
| `icones-barre-taches-3.png` | Taskbar with Weather, Voice Recorder, Media Player, PDF Viewer, Event Viewer and Device Manager open (native 24 px). |
| `icones-zoom.png` | Collage of real crops: desktop 44 px (3x), Start tiles (3x), All apps 16 px (4x) and taskbar buttons 24 px (3x). |


## Older captures

The other PNG files in this folder are historical captures from earlier beta
sets (games, icons, notification area, Unix tools, browser pages, installer and
so on). They are kept for reference and are not used by the current README.

## Jeux 0.1.796 : fin de niveau WinCraft, cycle jour/nuit

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.796.

| File | What it shows |
|---|---|
| `wincraft-fin-niveau1.png` | WinCraft end-of-level screen, level 1: "NIVEAU TERMINÉ", "Niveau 1  Minerai de diamant : 1/1", buttons "Niveau suivant" and "Retour au titre". |
| `wincraft-fin-niveau2.png` | WinCraft end-of-level screen, level 2, fresh world after "Niveau suivant": 2/2 diamond ores. |
| `wincraft-cycle-night.png` | WinCraft at night after `/time set night`: night lighting, lava, sharp pixel text. |
| `wincraft-cycle-day.png` | WinCraft back to day after `/time set day` (the zombie's hurt flash is still fading). |
| `doom-e1m3.png` | DOOM in E1M3 after the E1M2 intermission (level transition test). |

## Jeux 0.1.798 : sortie E1M2 en marche, flash de degat, niveau 3

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.798.

| File | What it shows |
|---|---|
| `wincraft-cycle-day.png` | WinCraft back to day after `/time set day`, recapture: the zombie's red hurt flash is gone (it now fades in 0.3 s of real time and is drawn only in play/pause). |
| `wincraft-fin-niveau3.png` | WinCraft end-of-level screen, level 3: "NIVEAU TERMINÉ", "Niveau 3  Minerai de diamant : 3/3", reached after level 1 -> 2 -> 3 and a saved reload. |
| `doom-intermission.png` | DOOM's real end-of-level screen (Freedoom "COMMUNICATIONS CENTER — FINISHED", kills/items/secret/time) after walking to the E1M2 exit switch and pressing Space on it. |

## Jeux 0.1.803 : redstone, selection de monde, squelettes et araignees

Captures reelles de QEMU (1024×768) sur l'ISO publiee v0.1.803.

| File | What it shows |
|---|---|
| `wincraft-0.1.803-titre.png` | Title screen with the new "Mondes" button under Quitter. |
| `wincraft-0.1.803-mondes.png` | World selection screen: saved world "demo" listed with its Supprimer button, name field and Creer / Retour buttons. |
| `wincraft-0.1.803-redstone.png` | Redstone rig with the lever ON: redstone torch unlit, iron door open. |
| `wincraft-0.1.803-redstone-off.png` | Same rig with the lever OFF: redstone torch lit (red head), iron door closed. |
| `wincraft-0.1.803-squelette.png` | Skeleton spawned 3 blocks ahead (/mob skeleton 3). |
| `wincraft-0.1.803-araignee.png` | Spider spawned 2 blocks ahead (/mob spider 2). |
| `wincraft-0.1.803-nuit.png` | Night after /time set night: hostile mobs and night lighting. |

## Jeux 0.1.804 : Doom a la souris, sauvegarde rapide, campagne E1M3 -> E1M5

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.802 (version 0.1.804 apres rebase sur main 0.1.803).

| File | What it shows |
|---|---|
| `doom-e1m4.png` | DOOM in E1M4 after the E1M3 intermission (campaign continues past E1M3, real exit switch of E1M3). |
| `doom-options-souris.png` | DOOM Options screen opened with a mouse left click in the pause menu (mouse in menus). |

## Fidélité Windows 11 0.1.808 : menus, propriétés, barre des tâches, fenêtres, raccourcis

Captures réelles de QEMU (1024×768, QEMU std VGA) sur l'ISO 0.1.808, produites par le scénario `w11fid804` (`tools/qemu/qemu-desktop.py`).

| File | What it shows |
|---|---|
| `w11-0.1.808-menu-contextuel-fichier.png` | Point 1 : menu contextuel d'un fichier du bureau avec les 8 entrées Ouvrir, Ouvrir avec, Renommer, Copier, Couper, Coller, Supprimer, Propriétés. |
| `w11-0.1.808-proprietes-fichier.png` | Point 2 : propriétés de `fichier804.txt` (nom, type, emplacement, taille, date, attributs), onglets Général/Détails/Sécurité et boutons Annuler/OK ; le scénario vérifie ensuite Détails, OK puis Annuler. |
| `w11-0.1.808-barre-taches.png` | Point 3 : clic droit sur l'icône Explorateur de la barre des tâches : Ouvrir une nouvelle fenêtre, Épingler, Fermer la fenêtre. |
| `w11-0.1.808-barre-taches-apercu.png` | Point 3 : survol de l'icône Explorateur montrant l'aperçu réel de la fenêtre ; la 2e instance ouverte par « Ouvrir une nouvelle fenêtre » est derrière. |
| `w11-0.1.808-barre-taches-calendrier.png` | Point 3 : clic sur l'horloge de la zone de notification ouvrant le panneau calendrier/notifications. |
| `w11-0.1.808-fermeture-confirmation.png` | Point 4 : bouton fermer d'un document non enregistré (Bloc-notes) demandant confirmation Enregistrer/Ne pas enregistrer/Annuler, après double-clic maximiser/restaurer et snap au bord gauche. |
| `w11-0.1.808-raccourcis-paint.png` | Point 5 : Paint après Ctrl+Z (annulation), Ctrl+C/X/V (copier/couper/coller la sélection) et Ctrl+S (enregistrement), avec le disque selectionne ; le scénario enchaine aussi Win, Win+E, Win+D, Win+L, Alt+F4, Alt+Tab et la confirmation de fermeture Paint. |

## Jeux 0.1.809 : WinCraft sans niveaux, titre Minecraft, monde par graine, pioches

Captures reelles QEMU sur l'ISO 0.1.809 de travail, essai `wincraft-worlds-test.py` 22 PASS / 0 FAIL.

| File | What it shows |
|---|---|
| `wincraft-0.1.809-titre.png` | Title screen: scrolling panorama, tilted yellow splash, buttons Solo / Multijoueur / Options / Quitter (Minecraft order). |
| `wincraft-0.1.809-monde-graine.png` | "Mondes" screen with the new-world form: name "alpha", seed field "4242" focused (white frame), Creer, Retour. |
| `wincraft-0.1.809-mondes.png` | Saved worlds list after the seeded world is created. |

## Jeux 0.1.811 : outils complets, butins au sol, agriculture

Captures réelles QEMU (1024×768) sur l'ISO 0.1.811, essai `wincraft-tools-test.py` (20 PASS / 0 FAIL).

| File | What it shows |
|---|---|
| `wincraft-0.1.811-minage-pioche.png` | Minage au clic maintenu avec la pioche en diamant tenue en main (pioche cyan au premier plan, bloc visé encadré de blanc, HUD cœurs/faim/barre rapide), dans un biome désert du monde aléatoire Solo. |
| `wincraft-0.1.811-inventaire-outils.png` | Inventaire ouvert : la rangée des nouveaux outils (épées, pioches, haches, pelles, houes, pioche en or) et les planches dans les cases, pile tenue par la souris. |
| `wincraft-0.1.811-agriculture-ble.png` | Terre labourée à la houe (bloc brun, contour blanc) sur laquelle le blé vient d'être planté ; graines de blé restantes dans la barre rapide (journaux `wheat planted` puis `wheat grew`). |
| `wincraft-0.1.811-butin-vache.png` | Après la mort de la vache tuée à l'épée en diamant (épée tenue en main, faim entamée) : le butin repose au sol devant le joueur, puis il est ramassé en marchant dessus (journal `picked up`). |

## Jeux 0.1.814 : caméra à la troisième personne et modèle 3D du joueur

Captures réelles QEMU (1024×768) sur l'ISO 0.1.814, harnais `wincraft-3d-test.py` (13 PASS / 0 FAIL).

| File | What it shows |
|---|---|
| `wincraft-0.1.814-tiers.png` | Caméra troisième personne derrière le joueur (touche C) : le joueur Steve est dessiné dans le monde en boîtes 3D texturées (dos : cheveux, chemise, jean), vu de derrière au-dessus de l'épaule ; réticule, HUD et barre rapide. |
| `wincraft-0.1.814-face.png` | Caméra troisième personne face au joueur : Steve de face (visage, yeux, chemise, bras), dans un vallon avec arbre, cascade de lave et collines. |
| `wincraft-0.1.814-cible.png` | En troisième personne, un bloc de terre vient d'être posé par clic droit sur le sol visé (rayon parti de l'œil du joueur) et encadré de blanc par le surlignage ; il est cassé au clic gauche maintenu. |

## Jeux 0.1.828 : graine reproductible, eau et lave façon Minecraft

Captures réelles QEMU (1024×768) sur l'ISO 0.1.828, harnais `wincraft-world-test.py` (16 PASS / 0 FAIL).

| Capture | Contenu |
| --- | --- |
| `wincraft-0.1.828-eau-flux.png` | Plateforme de pierre du banc `/flowtest water` : l'eau partie d'une source s'est étalée sur 7 blocs (101 cellules, arrêt strict à 7) ; arbres et colline du monde graine 2024 derrière. |
| `wincraft-0.1.828-contact.png` | Plateforme après le banc `/flowtest contact` : eau visible à gauche ; l'essai a produit une obsidienne (eau contre source de lave) et un cobblestone (lave courante contre eau), hors du champ de la caméra. |

## Jeux 0.1.837 : fidélité Minecraft 16×16, rendu lissé (repli demi-résolution)

Captures réelles QEMU (1024×768) sur l'ISO 0.1.837 publiée, harnais `tools/shots/wincraft-837-shots.py` (rc=0). Sur cet hôte émulé lent, le mode auto a appliqué le repli demi-résolution : FXAA + tonemap à demi-résolution, puis agrandissement 2× bilinéaire séparable (image douce) ; le HUD reste en pleine résolution.

| Capture | Contenu |
| --- | --- |
| `wincraft-0.1.837-titre.png` | Écran titre : logo, splash « 100% voxels maison », boutons (Solo, Multijoueur, Options, Quitter), panorama du monde, aide des touches en police pixel. |
| `wincraft-0.1.837-jeu.png` | Monde Solo graine 2024 : herbe, terre, pierre, feuilles, eau, lave et cadre d'objet ; HUD (cœurs, faim), barre rapide 16×16 et main. |
| `wincraft-0.1.837-vache.png` | Vache à 3 blocs devant le joueur : peau 16×16 sur le modèle 3D en boîtes. |
| `wincraft-0.1.837-redstone.png` | Manette allumée : torche de redstone éteinte et bloc assombri ; porte en fer à droite. |
| `wincraft-0.1.837-redstone-off.png` | Manette éteinte : torche de redstone rallumée (rouge vif). |
| `wincraft-0.1.837-inventaire.png` | Inventaire : grille de fabrication 2×2, grille d'objets, icônes 16×16 et barre rapide ; aide des touches en bas. |
| `wincraft-0.1.837-nuit.png` | Nuit : scène sombre, torche de redstone rallumée visible. |
## Jeux 0.1.839 : recul des liquides, Nether et obsidienne

Captures réelles QEMU (1024×768) sur l'ISO 0.1.839, harnais
`wincraft-nether-test.py` (13 PASS / 0 FAIL) et `wincraft-world-test.py`
(22 PASS / 0 FAIL).

| File | What it shows |
|---|---|
| `wincraft-0.1.839-nether.png` | Le Nether après le voyage par le portail d'obsidienne : sol et plafond de netherrack, mer de lave, sable des âmes, minerai de quartz, grappes de glowstone et portail de retour. |

## Jeux 0.1.852 : rendu SSAA pleine résolution, textures nettes, ciel/nuages, brume

Captures réelles QEMU (1024x768, client 818x581) sur l'ISO 0.1.852, prises avec
le SSAA 2x forcé par `/aa ssaa` (journal `captures/wincraft-0.1.852-shots.log` :
`wincraft: frame 818x581 render 1636x1162 aa ssaa2x full-res`) par
`tools/shots/wincraft-851-shots.py` (rc=0), et paires avant/après sur l'ISO
0.1.850 par `tools/shots/wincraft-rendu-shots.py` (rc=0).

| Capture | Contenu |
| --- | --- |
| `wincraft-0.1.852-titre.png` | Écran titre : logo, splash, boutons, panorama du monde, aide des touches. |
| `wincraft-0.1.852-jeu.png` | Monde Solo graine 2024 depuis le spawn : tuiles 16x16 nettes (plus proche voisin jusqu'à 2 texels/pixel), herbe, terre, pierre, feuilles, eau, lave. |
| `wincraft-0.1.852-ciel.png` | Ciel vu vers le haut : dégradé lisse, nuages bilinéaires adoucis et en mouvement. |
| `wincraft-0.1.852-brume.png` | Sol au spawn, dos au grand arbre, caméra légèrement vers le bas : terrain lointain fondu par la brume smoothstep. |
| `wincraft-0.1.852-vache.png` | Vache à 3 blocs devant le joueur : peau 16x16 sur le modèle 3D. |
| `wincraft-0.1.852-redstone.png` | Manette allumée : torche de redstone éteinte. |
| `wincraft-0.1.852-redstone-off.png` | Manette éteinte : torche rallumée. |
| `wincraft-0.1.852-inventaire.png` | Inventaire : grille de fabrication, grille d'objets, icônes 16x16, barre rapide. |
| `wincraft-0.1.852-nuit.png` | Nuit : scène sombre, torche de redstone allumée. |
| `wincraft-0.1.852-avant-jeu.png` | Avant (ISO 0.1.850, SSAA 2x) : textures lissées entre 1 et 2 texels/pixel. |
| `wincraft-0.1.852-avant-ciel.png` | Avant (ISO 0.1.850) : nuages carrés, grille de ciel 64x48. |
| `wincraft-0.1.852-avant-brume.png` | Avant (ISO 0.1.850) : brume linéaire sur le terrain lointain. |

## Icône DOOM libre 0.1.860 : Chocolate Doom (GPL-2.0)

Captures réelles de QEMU (1024×768) sur l'ISO 0.1.860 : l'icône DOOM du bureau,
du menu Démarrer et du Store est désormais l'icône libre du projet Chocolate
Doom (artwork de Helena Peic Tukuljac / @Hella, GPL-2.0), qui remplace le
wordmark de Wikimedia Commons.

| File | What it shows |
|---|---|
| `icones-doom-0.1.860-bureau.png` | Desktop: the `DOOM` tile with the new Chocolate Doom icon, with the other shell tiles and the Bloom wallpaper. |
| `icones-doom-0.1.860-demarrer.png` | Start menu search `doom`: DOOM result at 16 px with the new icon (`wm: start search doom apps=1`). |
| `icones-doom-0.1.860-store.png` | Store, Games tab, DOOM card selected: the new icon at 32 px on the card and in the detail panel (`store: tab Jeux`, `store: select doom`). |

## Lot WinCraft 0.1.863 : eau et lave qui défilent, ombres douces, ciel du Nether

Captures réelles de QEMU (1024×768, client 818×581) en SSAA 2x forcé
(`/aa ssaa`, preuve `frame 818x581 render 1636x1162 aa ssaa2x full-res` dans
`captures/wincraft-0.1.863-shots.log`) ; l'« avant » vient de l'ISO publiée
0.1.852 avec le même script (`tools/shots/wincraft-863-shots.py`).

| Fichier | Ce qu'il montre |
|---|---|
| `wincraft-0.1.863-eau-a.png` | Graine 2024, au-dessus de la colonne d'eau : textures d'eau qui défilent (SSAA 2x). |
| `wincraft-0.1.863-eau-b.png` | Même vue 0,6 s plus tard : le motif d'eau est décalé (défilement continu). |
| `wincraft-0.1.863-avant-eau.png` | Avant (ISO 0.1.852) : même vue, images d'eau sans défilement continu. |
| `wincraft-0.1.863-ombres.png` | Graine 2024, matin (/time 2200), sous-bois : ombres de blocs à pénombre douce et ombre de mob adoucie. |
| `wincraft-0.1.863-avant-ombres.png` | Avant (ISO 0.1.852) : même scénario, occlusion à 4 rayons binaires (5 niveaux). |
| `wincraft-0.1.863-nether-a.png` | Nether, étagère d'arrivée, caméra vers le haut : plafond cramoisi, brume orange, fumée et braises. |
| `wincraft-0.1.863-nether-b.png` | Même vue 0,9 s plus tard : fumée dérivée et braises déplacées. |
| `wincraft-0.1.863-avant-nether.png` | Avant (ISO 0.1.852) : ciel du Nether en bandes rouges plates, sans fumée ni braises. |

## Fidélité Windows 11 0.1.867 : menu Démarrer, Liens rapides, jumplist clavier, menus FR/EN, dialogues

Captures réelles de QEMU (1024×768, QEMU std VGA) sur l'ISO 0.1.867, produites par le scénario `w11fid867` (`tools/qemu/qemu-desktop.py`).

| File | What it shows |
|---|---|
| `w11-0.1.867-menu-demarrer.png` | Menu Démarrer ouvert : grille dense 4×3 de 12 applications épinglées, Recherche, Recommandé, Utilisées récemment, Toutes les applications, pied de page utilisateur/Alimentation ; dans la barre des tâches le bouton Démarrer dessine la vraie icône `WC_ICON_START` (24 px, quatre carreaux bleus). |
| `w11-0.1.867-liens-rapides.png` | Menu Liens rapides (Win+X) ouvert en bas à gauche : Terminal, Explorateur de fichiers, Rechercher, Paramètres, Gestionnaire des tâches, Réseau, Affichage, Arrêter ou se connecter, avec séparateurs et icônes 16 px. |
| `w11-0.1.867-liens-rapides-clavier.png` | Le même panneau piloté aux flèches : la ligne Rechercher est surlignée après deux flèches bas. |
| `w11-0.1.867-jumplist-clavier.png` | Jumplist du Bloc-notes au clavier : fichier récent notes.txt, Ouvrir une nouvelle fenêtre, Épingler à la barre des tâches, Fermer la fenêtre, avec la première ligne sélectionnée. |
| `w11-0.1.867-menu-contexte-en.png` | Interface passée en anglais : menu contextuel du bureau affiché avec « View » surligné (libellés traduits par la table i18n). |
| `w11-0.1.867-dialogue-bloc-notes.png` | Dialogue de fermeture du Bloc-notes (document modifié) : carte arrondie avec ombre portée, titre et message localisés, boutons Enregistrer / Ne pas enregistrer / Annuler, focus accent sur Enregistrer et survol de Ne pas enregistrer ; le scénario clique Annuler puis Ne pas enregistrer. |
| `w11-0.1.867-dialogue-clavier.png` | Le même dialogue piloté au clavier : après deux Tab, l'anneau de focus accent entoure Annuler ; Entrée active le bouton sélectionné (`notewin: close cancel`). |
| `w11-0.1.867-dialogue-wordpad.png` | Même dialogue de fermeture dans WordPad, boutons cliquables Annuler et Ne pas enregistrer vérifiés par le scénario. |
| `w11-0.1.867-dialogue-paint.png` | Même dialogue de fermeture dans Paint, boutons cliquables Annuler et Ne pas enregistrer vérifiés par le scénario. |

## Applis Windows 11 0.1.872 : dialogues, menus Explorateur et écran Arrêter ou se connecter

Captures réelles de QEMU (1024×768, QEMU std VGA) sur l'ISO 0.1.872, produites par les scénarios `ctx870`, `filedlg870` et `power870` (`tools/qemu/qemu-desktop.py`) ; fichiers dans `captures/`.

| File | What it shows |
|---|---|
| `w11-872-ctx-exp-fr.png` | Menu contextuel d'un fichier dans l'Explorateur en français : 16 entrées (Ouvrir … Épingler à Accès rapide), sous-menus Affichage et Envoyer vers. |
| `w11-872-ctx-exp-sousmenu.png` | Sous-menu Affichage ouvert au clavier, ligne Grandes icônes sélectionnée. |
| `w11-872-ctx-exp-en.png` | Même menu en interface anglaise : Open, Open with, Copy … Pin to Quick access. |
| `w11-872-dlg-open-fr.png` | Boîte Ouvrir du Bloc-notes : arborescence avec Ce PC et Voisinage réseau, colonnes Nom / Type / Taille. |
| `w11-872-dlg-reseau.png` | Boîte Ouvrir après clic sur Voisinage réseau (aucun partage, ligne dédiée). |
| `w11-872-dlg-liste.png` | Dossier `/dlg870` listé : alpha.txt, beta.txt, pic.png avec types et tailles. |
| `w11-872-dlg-selection.png` | Clic sur alpha.txt : ligne sélectionnée et champ Nom rempli. |
| `w11-872-dlg-paint-select.png` | Enregistrer sous de Paint : pic.png sélectionné dans `/dlg870`. |
| `w11-872-dlg-wordpad-liste.png` | Ouvrir de WordPad dans `/dlg870`. |
| `w11-872-dlg-open-en.png` | Boîte Ouvrir du Bloc-notes en anglais (Title Open, Name, Type, Size, This PC, Network neighborhood). |
| `w11-872-dlg-paint-en.png` | Enregistrer sous de Paint en anglais (Save as). |
| `w11-872-power-fr.png` | Écran « Arrêter ou se connecter » en français : comptes user (Session actuelle) et bob, 4 boutons. |
| `w11-872-power-bob.png` | Compte bob sélectionné au clavier. |
| `w11-872-power-clavier.png` | Focus clavier sur Annuler après parcours des 4 boutons. |
| `w11-872-power-souris.png` | Sélection de bob à la souris. |
| `w11-872-power-en.png` | Écran en anglais : Switch user, Shut down, Restart, Cancel. |
| `w11-872-power-switch.png` | Après Changer d'utilisateur vers bob : écran de connexion de bob. |

## WinCraft 0.1.887 : fidélité visuelle (éclairage lissé, brouillard, textures)

Captures réelles de QEMU (SSAA 2x forcé, 1636×1162 rendu, 818×581 affiché) via
`tools/shots/wincraft-887-shots.py` (rc=0) : avant sur l'ISO de release
0.1.863, après sur l'ISO de release 0.1.887, même graine 2024, même heure,
même position. Journaux : `captures/wincraft-0.1.887-{shots,avant-shots}.log`.

| File | What it shows |
|---|---|
| `wincraft-0.1.887-avant-jour.png` | Avant (0.1.863) : midi au spawn, herbe et troncs à éclairage plat par face. |
| `wincraft-0.1.887-jour.png` | Après (0.1.887) : éclairage lissé par coin, coins assombris par occlusion ambiante, lumière ciel + blocs séparée. |
| `wincraft-0.1.887-avant-brume.png` | Avant (0.1.863) : quart de tour vers l'eau, collines lointaines voilées de bleu dès 43 % de la distance. |
| `wincraft-0.1.887-brume.png` | Après (0.1.887) : brouillard repoussé à 60 % de la distance, relief lointain plus lisible, raccord horizon conservé. |
| `wincraft-0.1.887-avant-nuit.png` | Avant (0.1.863) : nuit, torches au sol, halo chaud étroit et bords durs. |
| `wincraft-0.1.887-nuit.png` | Après (0.1.887) : lumière des blocs additionnée au clair de lune, halo chaud plus large et dégradé lissé sur l'herbe. |
| `wincraft-0.1.935-avant-jour.png` | Avant (ISO 0.1.902) : jour, éclairage sans couleur par face. |
| `wincraft-0.1.935-jour.png` | Après (0.1.935) : jour, lumière du ciel colorée par face, herbe plus verte, teinte plus chaude. |
| `wincraft-0.1.935-avant-brume.png` | Avant (ISO 0.1.902) : vue dégagée, brouillard à 60 %. |
| `wincraft-0.1.935-brume.png` | Après (0.1.935) : relief lointain net, brouillard repoussé à 64 %. |
| `wincraft-0.1.935-avant-nuit.png` | Avant (ISO 0.1.902) : nuit, la lave et la torche n'éclairent pas la couleur des faces. |
| `wincraft-0.1.935-nuit.png` | Après (0.1.935) : nuit, lumière chaude ambre de la lave et des torches sur l'herbe et la pierre. |

## Navigateur 0.1.943 : iframe isole (verification) et `<dialog>` Edge

Captures reelles QEMU ouvertes a l'oeil. Iframe : avant sur l'ISO de release
0.1.902, apres sur l'ISO locale 0.1.943. Dialogue : avant sur l'ISO locale
0.1.920, apres sur l'ISO locale 0.1.943 (`tools/tests/edge-render3.py`).

| File | What it shows |
|---|---|
| `render3-before-iframe-isole.png` | Avant (0.1.902) : PARENT rouge par fuite CSS enfant, script enfant non execute (« avant js enfant »), fond jaune sur toute la page, pas de cadre. |
| `render3-after-iframe-isole.png` | Apres (0.1.943) : PARENT bleu, CHILD rouge dans un cadre 300x120 jaune avec barre de defilement, `enfant js tag=CHILD parent=null vw=300x120`. |
| `render3-before-dialog.png` | Avant (0.1.920) : ni le `<dialog open>` ni le `<dialog>` ferme ne sont mis en page, le dialogue ouvert manque (hauteur 290). |
| `render3-after-dialog.png` | Apres (0.1.943) : le `<dialog open>` s'affiche en boite jaune bordee, le `<dialog>` ferme reste masque (hauteur 332). |

## Navigateur 0.1.961 : showModal() et ::backdrop

Captures reelles QEMU ouvertes a l'oeil (`tools/tests/edge-render3.py`) :
avant sur l'ISO 0.1.946 (`WC_RENDER3_BEFORE=1`), apres sur l'ISO 0.1.961.

| File | What it shows |
|---|---|
| `render3-before-dialog-modal.png` | Avant (0.1.946) : `/dialog2.html` appelle `showModal()`, aucun dialogue ni fond assombri (page blanche, `dialogmodal=0 backdrop=0`). |
| `render3-after-dialog-modal.png` | Apres (0.1.961) : fond gris assombri par `::backdrop` et boite jaune « dialogue modal ouvert » centree. |
| `render3-before-iframe-modal.png` | Avant (0.1.946) : iframe `/child3.html` avec `showModal()`, cadre vide sans dialogue. |
| `render3-after-iframe-modal.png` | Apres (0.1.961) : dialogue bleu « modal enfant » dans le cadre jaune, fond assombri, script enfant `modal=1 open=true`. |
