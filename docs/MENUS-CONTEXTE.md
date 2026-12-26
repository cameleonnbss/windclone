# Menus contextuels Windows 11 (0.1.557)

Les menus contextuels du bureau et de l'Explorateur (`src/kernel/desktop.c`,
`src/kernel/explorer.c`) reprennent l'apparence de Windows 11 : panneau à coins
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

Limite : la navigation au clavier (flèches) est ajoutée au menu du bureau ; le
menu contextuel de l'Explorateur reste piloté par la souris et ses raccourcis
directs (pas de sélection de ligne au clavier dans ce menu).

## Test automatique

Scénario QEMU `ctxkey11` (`tools/qemu-desktop.py`) sur l'ISO réelle :

1. clic droit sur le bureau, flèches bas jusqu'à **Actualiser**, capture, Entrée
   et vérification de `wm: desktop refreshed` ;
2. clic droit, flèche droite sur **Affichage**, flèche bas, capture du
   sous-menu, Entrée et vérification de `wm: desktop icon size 1` ;
3. clic droit, flèche droite puis flèche gauche (`wm: context key up menu`),
   Échap (`wm: context menu closed`).

Captures réelles : `captures/menu-clavier.png`,
`captures/menu-sousmenu.png`.
