# Gestes et raccourcis Windows 11 (lot 45)

Ce document recense les points de fidélité gestes/raccourcis livrés après le
lot 44, avec les journaux série vérifiés par les scénarios QEMU et les
captures avant/après dans `captures/apps-look/lot45/`.

## Sélection multiple et clic droit sur le bureau

- Clic simple : sélectionne un fichier ou une icône, efface le reste, et
  l'affiche en surbrillance (y compris pour les fichiers de `/Bureau`).
- Ctrl+clic : ajoute/retire un élément de la sélection
  (`wm: desktop file select <nom> added|removed`,
  `wm: desktop icon select <nom> added|removed`).
- Maj+clic : sélectionne la plage entre l'ancre et l'élément cliqué, dans
  l'ordre de lecture (haut puis gauche), icônes et fichiers compris
  (`wm: desktop select range icons=<n> files=<n>`).
- Clic sur une zone vide : efface la sélection et arme le rectangle de
  sélection (comportement existant, seuil inchangé).
- Clic droit sur un fichier non sélectionné : le sélectionne d'abord
  (`wm: desktop file select <nom> right`).
- Clic droit dans une sélection multiple : la conserve et toutes les actions
  Copier / Couper / Supprimer du menu s'appliquent au groupe
  (`wm: desktop context selection <n>`).
- Glisser un élément déjà sélectionné déplace toute la sélection (fichiers et
  icônes) avec le même delta, en conservant les positions relatives
  (`wm: desktop files moved <n>`).
- Déposer une sélection sur un dossier ou la Corbeille applique le geste à
  chaque fichier sélectionné (`wm: desktop files dropped <n>`).
- Suppression de groupe : chaque fichier passe par la Corbeille et journalise
  `wm: desktop file deleted <nom>`.

Captures avant/après (`1024x768` et `1920x1080`) :
`captures/apps-look/lot45/{before,after}/<before|after>-<res>-desktop-selection-multiple.png`
et `...-desktop-menu-contextuel-multiple.png`.

Scénario QEMU `deskgests` (`tools/qemu/qemu-desktop.py`) : crée trois fichiers
sur le bureau, vérifie clic droit sélectif, Ctrl+clic, Maj+clic, le glisser
groupé et la suppression groupée par le menu contextuel.

## Étape 2 — raccourcis clavier du bureau

Quand aucune fenêtre n'a le focus et que le bureau a une sélection :

- **flèches** : déplacent la sélection vers l'élément le plus proche dans la
  direction demandée (icônes et fichiers) ; **Maj+flèche** étend la plage
  depuis l'ancre ;
- **Ctrl+A** : sélectionne toutes les icônes et tous les fichiers du bureau ;
- **Ctrl+C / Ctrl+X / Ctrl+V** : copie, coupe et colle les fichiers
  sélectionnés (la colle réutilise le collage de fichiers existant) ;
- **F2** : renomme le fichier ou l'icône sélectionné (champ prérempli, la
  frappe remplace le nom) ;
- **Suppr** : met le fichier sélectionné à la Corbeille ;
- **F5** : rafraîchit la liste du bureau ;
- **Entrée** : ouvre l'élément sélectionné avec son association (Note,
  Visionneuse d'images, terminal pour `.bat`, Explorateur pour un dossier).

Les journaux série associés sont `wm: shortcut Ctrl+A`, `wm: desktop select
all icons=N files=M`, `wm: desktop nav <direction> <icon|file> <nom> [extend]`,
`wm: desktop refresh`, `wm: shortcut Enter open` et `wm: bureau file <nom> at x,y`.

Captures avant/après (`1024x768` et `1920x1080`) :
`captures/apps-look/lot45/{before,after}/<before|after>-<res>-desktop-raccourcis-clavier.png`.

Scénario QEMU `deskkbd` (`tools/qemu/qemu-desktop.py`) : vérifie flèches
haut/bas, Maj+flèche (plage), Ctrl+A, Ctrl+C, Ctrl+X, F2 (renommage),
Suppr (Corbeille), F5 et Entrée (ouverture).

## Étape 3 — raccourcis clavier de l'Explorateur

Quand la liste des fichiers a le focus (après un clic sur une ligne, ou
Ctrl+A) et que l'arbre de navigation n'est pas ciblé :

- **flèches haut/bas** : déplacent la sélection d'une ligne dans la liste ;
  **Maj+flèche** étend la plage depuis l'ancre (sélection multiple) ;
- **Entrée** : ouvre l'élément sélectionné avec son association ;
- **Maj+Suppr** : supprime définitivement la sélection sans passer par la
  Corbeille, après la boîte de confirmation « Supprimer definitivement ? ».
  Sur le bureau, Maj+Suppr supprime aussi les fichiers sélectionnés sans
  Corbeille (`wm: desktop permanently deleted <nom>`).

Les journaux série associés sont `wm: explorer list nav up|down <nom> [extend]`,
`wm: explorer open selected <nom>`, `wm: shortcut Shift+Delete`,
`wm: explorer permanent delete confirm`, `wm: explorer permanent delete
confirmed` et `wm: explorer permanent delete <chemin>`.

Captures avant/après (`1024x768` et `1920x1080`) :
`captures/apps-look/lot45/{before,after}/<before|after>-<res>-explorer-selection-plage.png`.

Scénario QEMU `exkbd` (`tools/qemu/qemu-desktop.py`) : crée quatre fichiers
dans Documents, vérifie flèches bas/haut, Maj+flèche (plage), Entrée
(ouverture) et Maj+Suppr (confirmation puis suppression définitive, sans
Corbeille).

## Étape 4 — gestes Windows 11 rejoués (lot 46)

- **Clic droit sur le bureau et les fichiers** : le menu d'un fichier du
  bureau garde sa sélection, et sa ligne **Ouvrir** ouvre désormais le fichier
  avec son association par défaut (Bloc-notes, Visionneuse d'images, terminal
  pour `.bat`), exactement comme le double-clic et Entrée ; un dossier s'ouvre
  dans l'Explorateur. Journaux : `wm: desktop file opened <nom>`,
  `wm: assoc txt note <chemin>`, `wm: note opened via shell`.
- **Menus contextuels** : bureau (`ctxmenu`, `deskctx`), icônes et fichiers
  (`deskgests`), Explorateur fichier et zone vide (`exfilemenu`,
  `exctxkey11`), navigation clavier des menus (`ctxkey11`) ; sous-menus
  Affichage, Trier par, Nouveau, Envoyer vers.
- **F2** : renomme sur le bureau (`wm: desktop file rename <nom>`) et dans
  l'Explorateur (`wm: explorer dialog rename`) ; dans l'Explorateur, F2
  fonctionne aussi sur un dossier.
- **Ctrl+Z / Ctrl+Y** : l'historique partagé bureau + Explorateur couvre
  renommer, supprimer (Corbeille), déplacer, coller et glisser vers la
  Corbeille. Un renommage F2 sur le bureau s'annule et se rétablit :
  `wm: shortcut Ctrl+Z`, `wm: file undo rename /Bureau/<ancien> -> /Bureau/<nouveau>`,
  `wm: shortcut Ctrl+Y`, `wm: file redo rename ...`.
- **Alt+Tab** : aperçu réel des fenêtres, changement de fenêtre, Échap annule
  (`wm: switcher`, `wm: switched to`, `wm: switcher cancelled`).
- **Aero Snap** : glisser un titre sur un bord ou un coin (aperçu
  `wm: snap preview <zone>` puis `wm: snapped <zone>`) ; Win+gauche/droite/up/down
  (`wm: snapped 1|2`, `wm: window maximised`, `wm: window restored`,
  `wm: window minimised`) ; Win+Z ouvre les dispositions
  (`wm: snap layout open`, `wm: snap applied ...`).
- **Win+D / Win+E / Win+L** : afficher le bureau et restaurer
  (`wm: show desktop`, `wm: windows restored`), ouvrir l'Explorateur
  (`wm: shortcut Win+E`), verrouiller la session (`wm: login locked`,
  `wm: locked`).
- **Alt+F4** : ferme la fenêtre active (`wm: shortcut Alt+F4 '<titre>'`,
  `wm: window closed`), avec confirmation Enregistrer/Annuler/Abandonner
  pour un document modifié.

Scénarios QEMU rejoués verts sur l'ISO réelle : `winfidelity` (journal
`files=2 bytes=<n>`), `ctxmenu`, `deskctx`, `ctxkey11`, `deskgests`,
`exfilemenu`, `exctxkey11`, `deskkbd`, `exkeys`, `fileundo`, `alttab`,
`lot44keys`, `snap`, `snapkeys`, `snaprestore`, `snapz`, `lot44win`,
`windesk`, `winkeys`, `lot47gestes`. Le scénario `deskkbd` lit la position journalisée de
`image.png` quand les icônes passent sur une deuxième colonne, et vérifie en
plus Ctrl+Z/Ctrl+Y sur le renommage F2 du bureau.

## Fidélité Windows 11 — 0.1.808

- **Paint** : `Ctrl+X` coupe la sélection (copie dans le presse-papiers et
  blanchit la zone, journal `paint: cut <L>x<H> at <x>,<y>`), `Ctrl+S`
  enregistre directement le fichier courant ou ouvre la boîte « Enregistrer
  sous » (`paint: shortcut Ctrl+S`), `Ctrl+Z` annule la dernière action
  (`paint: undo remaining <n>`), en plus de `Ctrl+C` / `Ctrl+V` déjà présents.
- **Confirmation de fermeture de Paint** : le bouton fermer (ou Alt+F4) d'un
  dessin non enregistré affiche « Enregistrer les modifications ? »
  (`Y` enregistrer, `N` ne pas enregistrer, `Échap` annuler ; journaux
  `paint: close confirm`, `close save|discard|cancel`). Le Bloc-notes et
  WordPad gardent leur confirmation existante. `O` enregistre puis ferme si
  le choix Y ouvre la boîte de sauvegarde.
- **Fenêtres** : double-clic sur la barre de titre pour maximiser/restaurer
  (`wm: title double-click maximised|restored`), glisser le titre sur un bord
  pour ancrer (`wm: snap preview <zone>`, `wm: snapped <zone>`), et animations
  courtes d'ouverture (`wm: anim open ... done tick`) et de fermeture
  (`wm: window closing ...` puis `wm: window closed`).
- **Raccourcis vérifiés par `w11fid804`** : touche Win (ouvre/ferme Démarrer),
  Win+E, Win+D, Win+L, Alt+F4, Alt+Tab et Ctrl+C/V/X/S/Z dans Paint.

## Étape 5 — « Ouvrir avec » d'un fichier du bureau (lot 47)

Le menu contextuel d'un fichier du bureau propose maintenant, juste après
**Ouvrir**, la ligne **Ouvrir avec**. Elle ouvre le même sélecteur à six
applications que l'Explorateur (Bloc-notes, WordPad, Photos, Lecteur
multimédia, Visionneuse PDF, Annuler), au clavier (flèches, Entrée, Échap) ou
à la souris. Le choix est mémorisé dans `/assoc.ini` (`ext=application`) et
partagé avec l'Explorateur ; le fichier s'ouvre immédiatement dans
l'application choisie. Un dossier garde l'ouverture dans l'Explorateur.

Journaux : `wm: desktop open with <chemin>`,
`wm: desktop openwith <application> <chemin>`,
`wm: desktop openwith key <n>`, `wm: desktop openwith cancel`, puis
`wm: note opened via shell`, `wm: wordpad opened via shell`,
`wm: photos opened via shell`, `wm: media opened via shell` ou
`wm: pdf opened via shell`.

Scénario `deskgests` : clic droit sur `un.txt` → **Ouvrir avec** → WordPad →
Alt+F4, en plus d'**Ouvrir** (Bloc-notes) et des gestes de sélection multiple.


## Étape 6 — gestes Windows 11 manquants (lot 47)

- **Glisser-déposer vers une fenêtre** : un fichier du bureau lâché sur une
  application ouverte s'ouvre dans cette application, quel que soit le type
  qu'elle accepte — WordPad (`.txt`, `.rtf`, `.doc`, `.docx`), Photos
  (`.png`, `.jpg`, `.jpeg`, `.bmp`, `.gif`), Visionneuse PDF (`.pdf`),
  Lecteur multimédia (`.wav`, `.mp3`, `.mp4`, `.avi`), en plus du Bloc-notes
  et de Paint déjà couverts. Journaux : `wm: dnd <application> <source>` puis
  `wm: wordpad opened via shell`, `wm: photos opened via shell`,
  `wm: pdf opened via shell` ou `wm: media opened via shell`.
- **Double-clic sur un dossier du bureau** : le dossier s'ouvre directement
  dans l'Explorateur, à son chemin (`wm: desktop folder opened <nom>`).
- **Ctrl+A, Ctrl+C, Ctrl+X, Ctrl+V** : les combinaisons répondent dans le
  Bloc-notes (sélection totale, copie, coupe, collage ; journaux
  `wm: shortcut Ctrl+A`, `notewin: selected all <n>`, `notewin: copied <n>`,
  `notewin: cut <n>`, `notewin: pasted <n>`) et dans l'Explorateur
  (sélection totale, copie/coupe/collage de fichiers avec l'historique
  partagé). WordPad et Paint reçoivent aussi Ctrl+A.
- **Win+flèches** : Win+gauche/droite colle la fenêtre sur la moitié de
  l'écran (`wm: snapped 1|2`), Win+haut la maximise (`wm: window maximised`)
  et Win+bas la restaure (`wm: window restored`). Restauration corrigée :
  après un collage puis une maximisation, Win+bas rend la fenêtre à sa taille
  flottante d'origine et non à la moitié de l'écran.
- **Coins magnétiques** : glisser une fenêtre dans un coin la colle sur le
  quart correspondant (`wm: snapped 3|4|5|6`, bas-gauche, haut-gauche,
  haut-droite, bas-droite) ; les quatre coins sont couverts.

Scénario `lot47gestes` : double-clic sur `DossierTest`, glisser de `un.txt`
sur WordPad et Photos, Win+gauche/droite/haut/bas, collage dans les quatre
coins, puis Ctrl+A/C/X/V/A/C dans le Bloc-notes. Captures réelles :
`captures/lot47-gestes-dossier.png` et `captures/lot47-gestes-coin.png`.

## Fidélité Windows 11 — 0.1.867

- **Win+X (menu Liens rapides)** : panneau ancré en bas à gauche (272 px,
  8 lignes de 34 px, coins arrondis, ombre, séparateurs) avec les entrées
  Windows 11 : Terminal, Explorateur de fichiers, Rechercher, Paramètres,
  Gestionnaire des tâches, Réseau, Affichage, Arrêter ou se connecter
  (libellés FR/EN). Chaque entrée lance une action réelle : Terminal
  (`wm: terminal opened at`), Explorateur sur `docs` (`wm: explorer opened`),
  recherche (`wm: search opened`), Paramètres pages 0/2/6
  (`wm: settings page 0|2|6`), Gestionnaire des tâches, ou écran
  « Arrêter ou se connecter » (`wm: power screen opened`, liste des comptes
  et actions Changer d'utilisateur / Arrêter / Redémarrer / Annuler). Navigation complète au clavier (flèches
  haut/bas avec surbrillance, Entrée active, Échap annule) et à la souris
  (survol, clic, clic à l'extérieur ferme). Journaux : `wm: shortcut Win+X`,
  `wm: hotkey win-x`, `wm: quicklink opened`, `wm: quicklink select <n>`,
  `wm: quicklink key activate <n>`, `wm: quicklink click <n>`,
  `wm: quicklink action <terminal|explorer|search|settings|taskmgr|network|display|power>`,
  `wm: quicklink cancel`, `wm: quicklink closed`.
- **Jumplist de la barre des tâches au clavier** : le menu du clic droit sur
  une icône (actions Ouvrir une nouvelle fenêtre / Épingler / Fermer, fichiers
  récents et groupe de fenêtres) se pilote aux flèches haut/bas (surlignage),
  Entrée active la ligne, Échap ferme. Journaux `wm: jumplist select <n>`,
  `wm: jumplist key activate <n>`, `wm: task button menu`,
  `wm: jumplist closed`, en plus des journaux d'action existants
  (`wm: jumplist action new|pin|unpin|close`, `wm: jumplist recent open`,
  `wm: taskgroup pick`).
- **Menus contextuels traduits** : les menus texte, terminal, barre des tâches
  et titre de fenêtre passent par la table i18n (`tr()`), ainsi que le
  sélecteur « Ouvrir avec ». En français les libellés restent identiques ; en
  anglais ils deviennent Cut/Copy/Paste/Select all, New tab/Close tab/Split/
  Clear/Close window, Manage windows/Taskbar settings/Show desktop/Side by
  side/Stack windows, Move/Size/Minimize/Maximize/Restore/Close et Open with.
- **Dialogues de fermeture Bloc-notes, WordPad et Paint** : un document
  modifié affiche un vrai dialogue Windows 11 centré (460×170, voile sombre,
  titre et message localisés, ombre portée) avec trois boutons cliquables :
  **Enregistrer** (accent, focus par défaut), **Ne pas enregistrer**,
  **Annuler**. Survol à la souris, anneau de focus et clavier **Tab** pour
  passer d'un bouton à l'autre puis **Entrée** pour activer le bouton
  sélectionné ; les raccourcis Y/N/Échap et les journaux existants
  (`notewin: close|tab close save|discard|cancel`, `wordpad: close
  confirm|save|discard|cancel`, `paint: close save|discard|cancel`) sont
  conservés ; WordPad journalise aussi la demande et la décision (`wordpad:
  close confirm`).
- **Scénario QEMU `w11fid867`** : menu Démarrer (logo `WC_ICON_START`),
  Win+X au clavier (flèches, Échap, Terminal, Paramètres) et à la souris
  (Réseau), jumplist au clavier (flèches, Entrée, Échap), passage en anglais
  puis menu contextuel « View », clavier Tab+Entrée dans le dialogue du
  Bloc-notes et clics réels sur les boutons Annuler et Ne pas enregistrer
  des trois dialogues de fermeture. Captures réelles :
  `docs/screenshots/w11-0.1.867-*.png`.

## Verrouillage Win+L et code de déverrouillage — 0.1.908

Depuis le lot comptes et droits 0.1.905 (issue #345), un compte **sans mot
de passe ni PIN** doit définir un **code à 4 chiffres** pour déverrouiller
après **Win+L**, ce qui rend le code obligatoire pour les verrouillages
suivants.

- Win+L verrouille la session et affiche l'écran de connexion de l'utilisateur
  (`wm: shortcut Win+L`, `wm: login locked`, `wm: login account user`,
  `wm: locked`).
- Entrée avec un champ vide sur un compte sans mot de passe ni PIN ne
  déverrouille pas : le journal indique `wm: unlock code required`. Saisir
  quatre chiffres puis Entrée enregistre le PIN (`wm: unlock code set ok`)
  puis déverrouille (`wm: unlocked`, `wm: login session user=user`).
- Un compte avec mot de passe ou PIN garde son contrôle habituel
  (`wm: unlock password required`, `wm: unlock password ok` ou PIN correct).
- Sur un écran de verrouillage en AZERTY, les chiffres se saisissent après
  passage en QWERTY (bouton de langue), comme dans le scénario QEMU.
- Le scénario `lot44keys` vérifie ce parcours complet (Win+L, Entrée ->
  code requis, `1234` + Entrée -> PIN enregistré et session déverrouillée)
  en plus d'Alt+Tab, Win+D, Win+E et Ctrl+Shift+Esc.
