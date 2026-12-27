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
