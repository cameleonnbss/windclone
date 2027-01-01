# Menus contextuels Windows 11 (0.1.564)

Les menus contextuels du bureau et de l'Explorateur (`src/kernel/ui/desktop/desktop.c`,
`src/kernel/ui/desktop/explorer.c`) reprennent l'apparence de Windows 11 : panneau à coins
arrondis (`WIN_RADIUS`), bordure fine, ombre portée douce
(`gfx_shadow_round`) et ligne de survol arrondie.

## Menu du bureau (clic droit sur une zone vide)

Ordre des entrées : **Affichage >**, **Trier par >**, **Actualiser**,
**Nouveau >**, **Coller**, **Paramètres d'affichage**, **Personnaliser**.

- **Affichage** : Petites icônes, Icônes moyennes, Grandes icônes, Aligner sur
  la grille ; une puce marque le mode actif.
- **Trier par** : Nom, Taille, Élément, Date de modification.
- **Nouveau** : Dossier, Document texte.
- **Coller** actif seulement si le presse-papiers contient des fichiers.
- **Paramètres d'affichage** ouvre Paramètres ; **Personnaliser** ouvre la page
  Personnalisation.

## Navigation au clavier (nouveau)

Le menu du bureau se pilote entièrement au clavier, sans souris :

| Touche | Effet |
| --- | --- |
| Flèche bas / haut | Ligne suivante / précédente (boucle), ou ligne du sous-menu si ouvert |
| Flèche droite | Ouvre le sous-menu de la ligne active (**Affichage**, **Trier par**, **Nouveau**) |
| Flèche gauche | Referme le sous-menu et revient au menu principal |
| Entrée ou Espace | Active la ligne ou l'élément du sous-menu |
| Échap | Referme d'abord le sous-menu, puis le menu |

La ligne sélectionnée est surlignée comme au survol de la souris. Les touches
sont traduites par `keyboard.c` en caractères internes (0x1E haut, 0x1F bas,
0x1C gauche, 0x1D droite) uniquement quand le menu du bureau est ouvert
(`desktop_ctx_menu_open()`), et routées vers le bureau par `kernel.c` : aucune
séquence d'échappement n'arrive dans une saisie de texte.

Journaux série : `wm: context key row <n> <libellé>`,
`wm: context key submenu <nom>`, `wm: context key sub <n>`,
`wm: context key up menu`, `wm: context key activate row <n> <libellé>`,
`wm: context key activate sub <n>`, `wm: context menu closed`.

## Menu d'un fichier (Explorateur)

Le clic droit sur un fichier ou dossier propose : **Ouvrir**, **Ouvrir avec**,
**Copier**, **Couper**, **Coller** (si presse-papiers), **Renommer**,
**Supprimer**, **Propriétés**, plus les actions existantes (nouveau dossier,
nouveau document texte, épingler, actualiser, affichage, envoyer vers, copier le
chemin, épingler à Accès rapide, ouvrir dans le Terminal / l'invite de
commandes). Les raccourcis réels restent actifs : `F2` renommer, `Ctrl+C` /
`Ctrl+X` / `Ctrl+V`, `Suppr` corbeille, `F5` actualiser, `Entrée` ouvrir,
`Retour arrière` dossier parent. Les sous-menus **Affichage**, **Nouveau** et
**Envoyer vers** sont dessinés avec le même arrondi et la même ombre.

## Navigation au clavier dans l'Explorateur

Le menu contextuel de l'Explorateur (fichier, dossier ou zone vide) se pilote
aussi entièrement au clavier :

- flèches haut/bas : ligne précédente/suivante (boucle) ou ligne du sous-menu ;
- flèche droite : ouvre **Affichage** (ligne 12), **Envoyer vers** (ligne 13)
  ou, sur une zone vide, **Nouveau** et **Affichage** ;
- flèche gauche : referme le sous-menu (`wm: explorer context key up menu`) ;
- Entrée ou Espace : active la ligne ou l'élément du sous-menu ;
- Échap : referme d'abord le sous-menu, puis le menu
  (`wm: explorer context menu closed`).

La ligne sélectionnée est surlignée comme au survol de la souris. Journaux :
`wm: explorer context key row <n>`, `wm: explorer context key submenu <nom>`,
`wm: explorer context key sub <n>`, `wm: explorer context key activate <action>`.
`keyboard.c` traduit les flèches en caractères internes quand
`explorer_ctx_menu_open()` est vrai, `kernel.c` et `desktop.c` routent ces
touches vers `explorer_key` sans les laisser fuiter dans une saisie.

## Menus du navigateur (adresse, onglet, page)

Les panneaux du navigateur suivent le même modèle Windows 11 : coins
arrondis, ombre, largeur 196 px, lignes de 18 px, séparateurs seulement entre
groupes d'actions et accents français (`Épingler l'onglet`, `Désépingler
l'onglet`, `Rétablir le son`). La ligne survolée est surlignée en bleu
(`browser: address menu hover <n>` / `tab menu hover <n>`). Le clavier pilote
le menu ouvert : flèches haut/bas pour changer de ligne (`browser: address
menu key <n>`), Entrée pour activer, Échap pour fermer. Les tests cliquent et
utilisent aussi cette voie clavier dans `lot44ctx` ; la capture d'adresse est
livrée en PNG 1024/1920 et en agrandissement lisible
(`*-menu-contextuel-navigateur-adresse-zoom.png`).

## Test automatique

Scénario QEMU `ctxkey11` (`tools/qemu/qemu-desktop.py`) sur l'ISO réelle :

1. clic droit sur le bureau, flèches bas jusqu'à **Actualiser**, capture, Entrée
   et vérification de `wm: desktop refreshed` ;
2. clic droit, flèche droite sur **Affichage**, flèche bas, capture du
   sous-menu, Entrée et vérification de `wm: desktop icon size 1` ;
3. clic droit, flèche droite puis flèche gauche (`wm: context key up menu`),
   Échap (`wm: context menu closed`).

Scénario `exctxkey11` sur l'ISO réelle : menu fichier de l'Explorateur,
flèches jusqu'à **Actualiser** puis Entrée, sous-menu **Affichage** (flèche
droite, flèches bas, Entrée → `wm: explorer view 1`), retour par flèche
gauche, Échap, puis menu de zone vide avec **Nouveau** au clavier.

Captures réelles : `captures/menu-clavier.png`,
`captures/menu-sousmenu.png`, `captures/menu-explorateur.png`,
`captures/menu-explorateur-sousmenu.png`.

## Lot #85 (0.1.684) : menus complets, grisés, fermeture et VFS

- **Bureau** (clic droit sur une zone vide) : dix entrées dans cet ordre :
  `Affichage >`, `Trier par >`, `Actualiser`, `Nouveau >`,
  **`Nouveau dossier`** (création réelle dans `/Bureau`, renommage à chaud),
  `Coller`, `Paramètres d'affichage`, `Personnaliser`,
  `Ouvrir dans le Terminal`, `Propriétés`. Journal :
  `wm: desktop menu affichage trier-par actualiser nouveau nouveau-dossier coller parametres-affichage personnaliser terminal proprietes`.
- **Icône de bureau** (fichier ou dossier de `/Bureau`) : `Ouvrir`, `Ouvrir avec`,
  `Renommer`, `Copier`, `Couper`, `Supprimer`, `Propriétés`. `Renommer` agit
  sur le VFS (`wm: desktop rename /Bureau/ancien -> /Bureau/nouveau`, nom
  courant remplacé à la saisie), `Supprimer` passe par la Corbeille
  (`wm: desktop file deleted …`).
- **Explorateur** (fichier ou dossier) : `Ouvrir`, `Ouvrir avec`, `Copier`,
  `Couper`, `Coller`, `Renommer`, `Supprimer`, `Propriétés`, puis les actions
  existantes. `Renommer` (`wm: explorer rename …`) et `Supprimer`
  (`wm: explorer recycle … -> Corbeille/…` ou `Recycle Bin/…` selon la langue)
  agissent sur le VFS.
- **Barre des tâches** (clic droit sur une zone vide) : six entrées :
  `Gérer les fenêtres >` (sous-menu listant les fenêtres ouvertes de face à
  fond ; un clic restaure et met au premier plan, journal
  `wm: taskbar window pick <titre>`), `Paramètres de la barre des tâches`
  (ouvre Paramètres > Personnalisation, journal `wm: taskbar settings`),
  `Gestionnaire des tâches`, `Afficher le bureau`, `Afficher côte à côte`,
  `Empiler les fenêtres` (séparateur après `Gérer les fenêtres`).
- **Entrées grisées** (texte grisé, le clic ne fait rien et laisse le menu
  ouvert) : `Coller` sur le bureau et dans l'Explorateur quand le
  presse-papiers est vide ; `Supprimer`/`Vider la Corbeille` sur l'icône
  Corbeille quand elle est vide ; `Gérer les fenêtres` sans fenêtre ouverte ;
  `Afficher côte à côte` et `Empiler les fenêtres` avec moins de deux
  fenêtres. Dans l'Explorateur, `Entrée` sur `Coller` grisé journalise
  `wm: explorer context key paste disabled`.
- **Fermeture** : `Échap` ferme d'abord le sous-menu puis le menu
  (`wm: context menu closed`), un clic ailleurs ferme le menu sans rien
  activer. **Position** : le menu du bureau, ses sous-menus, le menu de la
  barre des tâches et son sous-menu sont ramenés dans l'écran (bord droit et
  bord bas).
- **Correctif VFS associé** : `tmpfs_rename_dir` ne terminait pas le nouveau
  nom du dossier renommé ; l'ancienne fin du nom restait collée
  (« Dossier85ossier »). Le nom est maintenant terminé par `\0`, donc
  renommer un dossier de bureau donne exactement le nom saisi.
- **Scénario QEMU `ctx85`** : bureau (menu, `Coller` grisé, `Échap`,
  `Nouveau dossier` + renommage), icône de bureau (renommer, propriétés,
  supprimer), Explorateur (copier, coller, coller grisé, renommer, supprimer),
  barre des tâches (`Échap`, clic ailleurs, bord droit, sous-menu
  `Gérer les fenêtres`, `Paramètres de la barre des tâches`). Captures réelles :
  `captures/ctx85-bureau.png`, `ctx85-bureau-dossier.png`, `ctx85-icone.png`,
  `ctx85-proprietes.png`, `ctx85-explorateur.png`, `ctx85-barre-bord.png`,
  `ctx85-barre-fenetres.png`, `ctx85-barre-parametres.png`.
  Les scénarios `deskctx`, `ctxkey11`, `exctxkey11`, `exfilemenu` sont rejoués
  verts (le motif du journal du menu bureau et le nom de la Corbeille selon
  la langue sont mis à jour dans `qemu-desktop.py`).

## Fidélité Windows 11 — 0.1.808

- **Menu d'un fichier ou dossier du bureau** : huit entrées dans l'ordre
  `Ouvrir`, `Ouvrir avec`, `Renommer`, `Copier`, `Couper`, `Coller`,
  `Supprimer`, `Propriétés`. `Coller` est grisé si le presse-papiers est vide ;
  avec des fichiers, il les colle dans le dossier ciblé (ou dans `/Bureau`
  pour un fichier). Journal : `wm: desktop file menu <nom> ouvrir ouvrir-avec
  renommer copier couper coller supprimer proprietes`, puis
  `wm: desktop file menu paste <dossier>` et `desk: paste`.
- **Propriétés d'un fichier ou dossier** : le dialogue garde les onglets
  `Général`, `Détails`, `Sécurité` et les valeurs nom, type, emplacement,
  taille, date, attributs. Il expose maintenant les boutons **OK** et
  **Annuler** (en plus d'Échap) ; journaux `wm: desktop properties ok` /
  `cancel` et `wm: explorer properties ok` / `cancel`, suivis de
  `... properties closed`. Un clic dans le corps du dialogue le ferme encore
  comme avant pour les anciens scénarios.
- **Scénario QEMU `w11fid804`** : menu fichier du bureau (8 entrées, capture),
  `Copier` puis `Coller` dans `Dossier804`, propriétés avec onglets puis OK et
  Annuler, et menu de la barre des tâches avec la nouvelle action.

## Fidélité Windows 11 — 0.1.867

- **Libellés localisés FR/EN** : `ctx_label()` traduit désormais tous les
  menus contextuels par la table i18n : texte (`Couper`, `Copier`, `Coller`,
  `Tout sélectionner` / `Cut`, `Copy`, `Paste`, `Select all`), terminal
  (`Nouvel onglet`, `Fermer l'onglet`, `Diviser`, `Effacer`, `Fermer la
  fenêtre` / `New tab`, `Close tab`, `Split`, `Clear`, `Close window`), barre
  des tâches (`Gérer les fenêtres`, `Paramètres de la barre des tâches`,
  `Afficher côte à côte`, `Empiler les fenêtres` / `Manage windows`,
  `Taskbar settings`, `Side by side`, `Stack windows`) et titre (`Déplacer`,
  `Taille`, `Réduire`, `Agrandir`/`Restaurer`, `Fermer` / `Move`, `Size`,
  `Minimize`, `Maximize`/`Restore`, `Close`). Les libellés français suivent
  les chaînes corrigées de main 0.1.866 (accents inclus) ; les chaînes
  anglaises restent inchangées.
- **« Ouvrir avec » traduit** : le titre (`Ouvrir avec` / `Open with`) et les
  six applications (`Bloc-notes`, `WordPad`, `Photos`, `Lecteur multimédia`,
  `Visionneuse PDF`, `Annuler` / `Notepad`, `WordPad`, `Photos`, `Media
  Player`, `PDF Viewer`, `Cancel`) sont affichés via `tr()`, sans changer les
  noms canoniques utilisés par les journaux et `/assoc.ini`.
- **Menu de la barre des tâches au clavier** : le jumplist (fichiers récents,
  groupe de fenêtres, actions) est maintenant pilotable aux flèches haut/bas
  avec surbrillance, Entrée active, Échap ferme, en plus de la souris.
  Journaux : `wm: jumplist select <n>`, `wm: jumplist key activate <n>`,
  `wm: task button menu`, `wm: jumplist closed`.
- **Scénario QEMU `w11fid867`** : menu du bureau en anglais (« View »,
  capture `docs/screenshots/w11-0.1.867-menu-contexte-en.png`) et jumplist au
  clavier (capture `docs/screenshots/w11-0.1.867-jumplist-clavier.png`).

## Fidélité Windows 11 — 0.1.872

- **Traductions propres** : le menu contextuel de l'Explorateur utilise ses
  propres clés `exp_ctx_*` (18 entrées fichier/dossier, 4 en zone vide,
  sous-menus Nouveau, Affichage et Envoyer vers) et celui du terminal ses
  clés `term_ctx_*` (8 entrées) via `ctx_label()` branche `CTX_TERM`.
  Navigation clavier et journaux : `wm: explorer context key row N <libellé>`,
  `wm: explorer context key sub N <libellé>`,
  `wm: explorer context key submenu new|view|send <libellé>`. Scénario
  `ctx870` (français puis anglais) ; captures `captures/w11-872-ctx-exp-*.png`.

## #84 (terminal) : livré en 0.1.701

Le terminal a reçu son tampon d'écran avec historique (anneau de 400 lignes
par onglet, molette et Maj+Page haut/bas, bandeau `DEFILEMENT n/total`),
le redimensionnement sans perte (lignes vivantes recalculées de 4 à 32,
lignes en trop poussées dans l'historique), le retour à la ligne automatique
(`shell: line wrapped`), le curseur clignotant (500 ms), la sélection souris,
`Ctrl+C`, `Ctrl+Maj+C`, `Ctrl+Maj+V` et le menu contextuel du clic droit
(`Copier`, `Coller`, `Tout sélectionner` sur l'historique et la grille).
Scénario QEMU `term84`, captures `captures/term84-*.png`, détail et limites
dans `docs/apps/APPS-AUDIT.md` (lot 0.1.701). Restent hors lot : le reflow
horizontal sur fenêtre étroite, la sélection des lignes d'historique
défilées, les séquences ANSI de positionnement et les couleurs étendues.

## Créer un raccourci — 0.1.909

Le menu contextuel d'un fichier ou dossier sur le Bureau et dans l'Explorateur
a l'entrée « Créer un raccourci ». Elle ouvre un dialogue de nom prérempli avec
le nom de la cible suivi de « - Raccourci » (suffixe `.lnk` ajouté si absent).
La validation écrit un vrai fichier `.lnk` (une ligne : le chemin de la cible)
dans le dossier courant, refuse un nom vide, un doublon ou une cible absente,
et rafraîchit la liste. Le raccourci reprend l'icône de sa cible (dossier,
programme, document).

Un double-clic sur le `.lnk` lit la cible et l'ouvre réellement : un dossier
s'ouvre dans l'Explorateur, un fichier avec son application, un programme de
`/bin` est lancé par le shell, un `.exe` passe par `perun`. Si la cible a été
supprimée, l'ouverture est refusée avec le journal `wm: shortcut missing` et le
message « La cible du raccourci est introuvable » dans la barre d'état.

Scénario QEMU `shortcut909` : raccourci texte sur le Bureau, raccourci dossier
sur le Bureau, raccourci `/bin/calc` depuis l'Explorateur, lancement réel des
trois et cible supprimée. Correctif associé : la zone de clic droit de la liste
de l'Explorateur tient compte du panneau de filtres ouvert.
