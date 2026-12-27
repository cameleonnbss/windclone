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
