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
| `src/kernel/wincraft_biomes.h` | C | Étape 13 : climat et biomes (6 biomes : océan, plage, plaines, forêt, désert, neige) et densités de végétation, partagés jeu / test hôte |
| `src/kernel/wincraft_caves.h` | C | Étape 14 : règles pures des grottes (cavernes + tunnels, plafond fermé, lave sous Y ≤ 7), minerais par profondeur (charbon Y ≤ 36, fer Y ≤ 24, redstone Y ≤ 16, or Y ≤ 13, diamant Y ≤ 8) et niveau d'émission des sources de lumière, partagées jeu / test hôte |
| `tests/cxx/wincraft_caves_test.cpp` | C++ | Test hôte des grottes, minerais et lumière (77 vérifications) |
| `tests/cxx/wincraft_biomes_test.cpp` | C++ | Test hôte des biomes (seuils de climat, règles de rivage, table des biomes, balayage complet) |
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
dépend de la face (dessus clair, côtés moyens, dessous sombre), de l'heure,
d'une petite variation par bloc et de la lumière de la case devant la face
(lumière du ciel atténuée la nuit, lueur chaude des torches et de la lave,
voir `light_sample`) ; le brouillard fond le lointain dans la couleur de
l'horizon. Le ciel est un dégradé avec étoiles, soleil, lune et nuages en
volume.

Pour tenir la cadence, une face est rejetée sur son centre projeté (hors
champ, derrière la caméra) avant de transformer ses quatre coins, et les
faces des grottes situées à plus de trois blocs sous la surface du sol de
leur colonne (ciel de feuilles ignoré) ne sont pas émises (sombres et invisibles sans lumière ; la lave et
les torches restent dessinées). Les chunks sont triés du plus proche au plus
loin et le z-buffer 1/z rejette les pixels cachés.

La main du joueur et l'objet tenu sont dessinés en bas à droite par-dessus la
vue 3D : un bras en blocs avec manche, et pour un bloc un cube isométrique
texturé (sinon l'icône de l'objet). Le HUD reprend la disposition de
Minecraft : barre rapide de 9 cases avec les icônes des objets et leur
compteur, cadre blanc sur la case choisie, 10 cœurs à gauche et 10 cuisses de
poulet à droite au-dessus, curseur en croix au centre.

Le rendu se fait dans un tampon interne de 232 pixels de large (165 de haut
pour la fenêtre 818×581), étiré à la fenêtre par le bureau sans lissage. Ce
choix tient plus de 20 images par seconde en 1024×768 sous QEMU sans carte
graphique (émulation logicielle TCG).

Le panorama du menu titre est la vraie vue 3D du monde de graine `PANO_SEED`
rendue depuis une hauteur choisie pour dominer un paysage vert (forêt,
plaine, un peu de mer), la caméra tournant lentement sur elle-même.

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
- Biomes (étape 13) : la température et l'humidité (bruit 2D entier) donnent
  6 biomes — océan, plage, plaines, forêt, désert, neige. Le climat modifie le
  relief (crêtes enneigées +2 à +5 blocs, dunes du désert ±2, forêt +1), le
  bloc de surface et le sous-sol (sable et grès au désert, neige et glace sur
  l'eau au froid, herbe et terre ailleurs), les arbres (16 % dans la forêt,
  4 % dans les plaines, 3 % dans la neige), l'herbe, les fleurs et les cactus.
  Au démarrage d'un monde, le journal série note
  `wincraft: biomes ocean=N beach=N plains=N forest=N desert=N snow=N`.
- Grottes et minerais (étape 14) : cavernes depuis un bruit 3D (« fromage »
  large, plus large en profondeur) et deux champs de tunnels croisés ; le
  plafond (2 couches du haut) reste toujours fermé ; lave sous Y ≤ 7, air
  au-dessus. Minerais par profondeur dans la pierre restante : diamant
  Y 1–8, or Y 1–13, redstone Y 1–16, fer Y 1–24, charbon Y 1–36. Journal
  série : `wincraft: caves air=N lava=N` et
  `wincraft: ores coal=N iron=N gold=N diamond=N redstone=N`.
- Éclairage par blocs (étape 14) : lumière du ciel propagée par BFS depuis
  le ciel (15, −1 par bloc sur les côtés et vers le haut, 15 vers le bas en
  air libre) et lumière de bloc des torches (14) et de la lave (15), −1 par
  bloc, arrêtée par les blocs opaques. Le rendu échantillonne la lumière de
  la case devant la face visée, teinte chaude pour les torches, lumière du
  ciel atténuée la nuit, mobs éclairés par leur case ; recalcul local (marge
  de 16 blocs) après pose, casse ou explosion. Journal à la pose d'une
  torche : `wincraft: torch light 14 at x,y,z`.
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

- Variantes de bois (étape 15) : trois essences en plus du chêne — bouleau
  (écorce blanche à marques sombres, feuillage clair, tronc fin), sapin
  (écorce brune sombre, feuillage bleu-vert en cône) et acacia (écorce grise,
  bois orange, feuillage olive à cime plate). Blocs `WC_B_BIRCH_LOG`,
  `WC_B_BIRCH_LEAVES`, `WC_B_SPRUCE_LOG`, `WC_B_SPRUCE_LEAVES`,
  `WC_B_ACACIA_LOG`, `WC_B_ACACIA_LEAVES`, textures 16×16 procédurales
  dédiées. `wc_wood_for_biome` (`wincraft_biomes.h`) : sapin en neige, acacia
  en désert, bouleau ou chêne en forêt et plaines ; `put_tree` dessine une
  forme par essence ; journal `wincraft: trees oak=N birch=N spruce=N
  acacia=N`. Recettes planches (2×2) depuis les quatre bûches (11 recettes).
  HUD : le nom du biome est journalisé (`wcui_set_biome`,
  `wincraft: hud biome <nom>`) quand le biome sous le joueur change ; il
  n'est plus écrit en clair dans le HUD depuis que celui-ci reprend la
  disposition de Minecraft.

- Sauvegarde complète et interface (étape 16) : format `WCW3` (lecture
  `WCW2` conservée), jusqu'à 2048 modifications de blocs (au lieu de 768),
  tampon de 2600 mots ; le fichier contient le seed, l'heure, le joueur, la
  vie, la faim, les blocs modifiés, l'inventaire, la barre rapide, le coffre,
  le four (entrée, carburant, progression, lingots fondus) et les options.
  Journaux `wincraft: saved … edits=N inv=I chest=C smelted=F` et
  `wincraft: loaded … edits=N inv=I chest=C smelted=F seed=S`. Interface
  d'inventaire, d'établi, de coffre et de four aux couleurs Minecraft :
  panneau gris clair `#C6C6C6` à bord clair/sombre, titre sombre, cases
  `#8B8B8B` à bord creusé, lignes de recettes grises (vert foncé si
  fabricable). Zones cliquables inchangées.

## Tests

```sh
. ~/os-tools/env.sh && make -j4          # construit windclone-<version>.iso
make test-cxx                            # tests hôtes wincraft_logic_test + wincraft_survival_test + wincraft_biomes_test + wincraft_caves_test
python3 tools/wincraft-test.py windclone.iso   # test E2E QEMU (~3 min)
```

Le test E2E ouvre WinCraft depuis l'icône du bureau, règle les options, crée un
monde (vérifie la carte des biomes : au moins 4 biomes non vides, les grottes, les 5 minerais, les essences d'arbres et le HUD biome), casse (en maintenant le clic gauche) et pose un bloc, fabrique planches, bâtons, torches et table,
ouvre la table (recettes 3×3), place un coffre et y dépose un objet, fabrique
un four, y fait fondre du fer, de l'or, du sable et de la pierre, pose une torche (lumière 14 journalisée), sauvegarde
et recharge le monde (mêmes blocs, inventaire, coffre et four vérifiés), passe en plein écran, attend la nuit et les mobs (et
leurs sons), quitte,
puis relance WinCraft depuis la recherche du menu Démarrer. Les captures sont
écrites dans `/tmp/wc-b8-*.ppm` ; celles du dépôt sont dans `captures/wincraft-*.png`.

## Licence

Code et contenus WinCraft : MIT. Voir `CREDITS.md`. Aucun fichier de Mojang
n'est utilisé.
