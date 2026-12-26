# WinCraft

WinCraft est un jeu de survie voxel 3D, écrit pour WindClone. C'est une
application du bureau comme une autre : fenêtre Windows 11, icône Segoe Fluent,
lancement par l'icône du bureau, par le menu Démarrer (recherche « wincraft »)
ou par la commande `wincraft` du terminal, plein écran avec F11.

## Architecture

| Fichier | Langage | Rôle |
| --- | --- | --- |
| `src/kernel/wincraft.c` | C | Cœur : monde voxel, génération par graine, textures 16×16 procédurales, joueur, collisions, mobs, son, sauvegarde, API pour le bureau |
| `src/kernel/wincraft_draw.inc` | C (inclus par `wincraft.c`) | Rendu 3D : rasterizer de voxels en perspective (Q16.16), listes de faces par chunk de 8×8, z-buffer 1/z, éclairage par face, brouillard, ciel dégradé, soleil, lune, nuages, panorama du titre |
| `src/kernel/wincraft_ui.cpp` | C++17 sans exception | Écrans : titre (logo en pierre, boutons gris à bordure, panorama en mouvement), options, pause, mort, inventaire, table de craft, coffre, HUD (cœurs, faim, barre rapide à 9 cases, curseur en croix) |
| `src/kernel/wincraft_logic.hpp` | C++17 en-tête | Règles pures testées sur l'hôte : inventaire, recettes, coffre, options |
| `src/kernel/wincraft_items.h` | C | Identifiants des 34 blocs, des 8 objets (42 au total avec les variantes), des écrans et des actions |
| `src/kernel/wincraft.h` | C | Interface entre `desktop.c` et WinCraft |
| `tests/cxx/wincraft_logic_test.cpp` | C++ | Test hôte de la logique (recettes, inventaire, coffre) |
| `tests/cxx/wincraft_survival_test.cpp` | C++ | Test hôte des règles de survie (faim, régénération, famine, chute, mort) |
| `src/kernel/wincraft_survival.h` | C | Règles de survie partagées jeu / test hôte |
| `tools/wincraft-test.py` | Python | Test de bout en bout dans QEMU : vrai clavier et vraie souris PS/2 |

Le rendu est une vraie vue 3D en perspective : champ de vision de 70°, œil à
1,62 bloc, rotation souris à 360°, horizon qui suit la caméra. Chaque chunk de
8×8 blocs garde la liste de ses faces visibles (une face n'est émise que si le
bloc voisin est transparent ; les feuilles et les plantes sont découpées en
alpha et les plantes sont deux quads croisés). Les faces sont projetées en
virgule fixe Q16.16, découpées près de la caméra, puis rastérisées avec
correction de perspective (u/z, v/z, 1/z) et un z-buffer 1/z. L'éclairage
dépend de la face (dessus clair, côtés moyens, dessous sombre), de l'heure et
d'une petite variation par bloc ; le brouillard fond le lointain dans la
couleur de l'horizon. Le ciel est un dégradé avec étoiles, soleil, lune et
nuages en volume.

La main du joueur et l'objet tenu sont dessinés en bas à droite par-dessus la
vue 3D : un bras en blocs avec manche, et pour un bloc un cube isométrique
texturé (sinon l'icône de l'objet). Le HUD reprend la disposition de
Minecraft : barre rapide de 9 cases avec les icônes des objets et leur
compteur, cadre blanc sur la case choisie, 10 cœurs à gauche et 10 cuisses de
poulet à droite au-dessus, curseur en croix au centre.

Le rendu se fait dans un tampon interne de 256 pixels de large (182 de haut
pour la fenêtre 818×581), étiré à la fenêtre par le bureau sans lissage. Ce
choix tient plus de 20 images par seconde en 1024×768 sous QEMU sans carte
graphique (émulation logicielle TCG).

## Commandes

| Touche / souris | Action |
| --- | --- |
| Z Q S D ou W A S D | Avancer, gauche, reculer, droite |
| Espace | Sauter |
| Maj | Courir |
| Souris | Regarder (la souris est capturée en jeu, Échap la libère) |
| Clic gauche | Casser le bloc visé / frapper un mob |
| Clic droit | Poser le bloc sélectionné, ouvrir une table ou un coffre, manger du pain |
| Molette, touches 1 à 9 | Changer de case de la barre rapide |
| E | Inventaire (fabrication 2×2) ; ferme aussi la table et le coffre |
| Échap | Pause (reprendre, sauvegarder, options, retour au titre) |
| F11 | Plein écran |

## Monde et contenu

- Monde 128×64×128 blocs, généré par graine : collines, sable, eau, arbres,
  cactus, fleurs, herbe haute, grottes, minerais (charbon, fer, or, diamant,
  redstone), neige et glace, bedrock.
- 34 blocs (dont la lave des grottes), 45 tuiles 16×16 par face (haut, côté, bas) générées au démarrage.
- Ciel en dégradé, soleil, lune, étoiles, nuages qui défilent, brouillard, cycle jour/nuit de 240 s.
  Lave dans les grottes, panorama 512×256 défilant derrière le menu titre.
- Kit de départ : 5 bûches, 8 pierres taillées, table de craft, torche, 2 pains,
  2 charbons, 2 minerais de fer, 2 sables.
- Fabrication : planches, bâtons, table de craft, torche (2×2) ; pioche en bois,
  épée en bois, four, coffre (table 3×3).
- Casse : maintenir le clic gauche ; le temps dépend de la dureté du bloc
  (herbe 0,36 s, pierre 0,9 s à la main) et la pioche en bois divise par 3 le
  temps des blocs durs. Le bloc visé s'assombrit pendant la casse.
- Coffre : dépôt et retrait d'objets par clic.
- Four : clic sur minerai de fer / d'or, sable ou cobblestone pour l'entrer,
  clic sur du charbon pour le carburant (1 charbon = 8 cuissons), barre de
  cuisson, 1,5 s par objet ; lingots de fer et d'or, verre, pierre.
- Survie : 20 points de vie, 20 points de faim, régénération, dégâts de chute,
  écran de mort avec réapparition. Règles dans `src/kernel/wincraft_survival.h`,
  partagées entre le jeu et le test hôte `wincraft_survival_test` :
  - faim : 1 point perdu toutes les 2500 ticks (25 s) ; le pain rend 5 points
    (plafonné à 20) ;
  - régénération : à faim ≥ 16 et vie < 20, +1 point de vie toutes les 400
    ticks (4 s) ;
  - famine : à faim 0, −1 point de vie toutes les 400 ticks jusqu'à la mort
    (corrigé en 0.1.544 : la minuterie était remise à zéro à chaque tick) ;
  - chute : aucun dégât jusqu'à 4 blocs, 1 point par bloc au-delà ;
  - mort à 0 point de vie : écran de mort, « Réapparaître » remet vie et faim
    à 20 au point d'apparition, journal série `wincraft: hurt <cause> health=N`,
    `wincraft: player died`, `wincraft: respawn`.
- Mobs : creeper (approche et explose), zombie (poursuit et frappe), squelette
  (tire des flèches), araignée (saute et grimpe), vache, cochon, poule, mouton,
  villageois (se promènent). Les hostiles apparaissent la nuit et disparaissent
  le jour hors de portée.
- Sauvegarde : `/Users/user/WinCraft/world.wcd` (monde, joueur, inventaire,
  coffre, blocs modifiés) et `/Users/user/WinCraft/options.ini` (distance de
  rendu, son, sensibilité, champ de vision).

## Sons

Les bruitages et la musique sont synthétisés par programme et envoyés au
contrôleur audio (SB16 quand il est présent ; en QEMU sans SB16 le jeu note
`music enabled (SB16 absent)` et continue sans bloquer).

Chaque mob a sa propre voix : fréquence et durée par type (poule, vache,
cochon, mouton, villageois, creeper, zombie, squelette, araignée), jouée à
l'apparition et à chaque dégât reçu ; le journal série note
`wincraft: sfx mob_<nom>`.

## Tests

```sh
. ~/os-tools/env.sh && make -j4          # construit windclone-<version>.iso
make test-cxx                            # tests hôtes wincraft_logic_test + wincraft_survival_test
python3 tools/wincraft-test.py windclone.iso   # test E2E QEMU (~3 min)
```

Le test E2E ouvre WinCraft depuis l'icône du bureau, règle les options, crée un
monde, casse (en maintenant le clic gauche) et pose un bloc, fabrique planches, bâtons, torches et table,
ouvre la table (recettes 3×3), place un coffre et y dépose un objet, fabrique
un four, y fait fondre du fer, de l'or, du sable et de la pierre, sauvegarde
et recharge le monde, passe en plein écran, attend la nuit et les mobs (et
leurs sons), quitte,
puis relance WinCraft depuis la recherche du menu Démarrer. Les captures sont
écrites dans `/tmp/wc-b8-*.ppm` ; celles du dépôt sont dans `captures/wincraft-*.png`.

## Licence

Code et contenus WinCraft : MIT. Voir `CREDITS.md`. Aucun fichier de Mojang
n'est utilisé.
