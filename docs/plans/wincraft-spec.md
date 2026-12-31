# WinCraft — spécification en 14 étapes

But final : le jeu le plus proche possible de Minecraft dans WindClone, en
application Windows 11 (fenêtre, icône libre bloc de terre herbe, menu Démarrer,
bureau, plein écran F11). Un commit vert par étape, une capture par étape dans
`captures/wincraft-*.png`. Aucun fichier de Mojang : textures, sons et musique
sont refaits par notre code (voir `docs/CREDITS.md`).

Légende : [x] fait et vérifié dans l'ISO, [~] partiel, [ ] à faire.

| # | Étape | État | Preuve |
| --- | --- | --- | --- |
| 1 | Application Windows 11 : fenêtre, icône libre, lancement icône bureau / menu Démarrer / shell, F11, curseur capturé | [x] | `wincraft-01-titre.png`, test E2E |
| 2 | Monde voxel par graine : collines, sable, eau, arbres, cactus, fleurs, neige, glace, grottes, minerais, 34 blocs, lave | [x] | `wincraft-03-jeu.png` |
| 3 | Rendu 3D : raycast DDA en virgule fixe, textures 16×16 sur les 6 faces (haut/côté/bas), brouillard, ≥ 20 i/s en 1024×768 sous QEMU | [x] | `wincraft-03-jeu.png`, fps du test E2E |
| 4 | Ciel : dégradé, soleil, lune, étoiles, cycle jour/nuit 600 s (10 min, 0.1.641) ; nuages, lave, panorama du menu titre | [x] | `wincraft-10-nuit.png`, `wincraft-11-panorama.png`, `wincraft-12-nuages.png` |
| 5 | Joueur : ZQSD/WASD, espace, maj, souris (sensibilité), gravité, collisions, chute, recentrage après un menu | [x] | test E2E |
| 6 | Interaction : casser (maintenir le clic gauche) / poser au clic droit, surbrillance du bloc visé, portée 5,5 blocs, dureté, outils | [x] | `wincraft-04-viser.png`, `wincraft-14-minage.png`, test E2E, `wincraft_logic_test` |
| 7 | Inventaire, barre rapide avec icônes, kit de départ, molette, touches 1–9 | [x] | `wincraft-05-inventaire.png` |
| 8 | Fabrication : 2×2 (planches, bâtons, table, torche), table 3×3 (pioche, épée, four, coffre) | [x] | `wincraft-06-table-craft.png`, `wincraft_logic_test` |
| 9 | Coffre (dépôt / retrait) ; four (cuisson fer / or / verre / pierre au charbon) | [x] | `wincraft-07-coffre.png`, `wincraft-13-four.png`, test E2E, `wincraft_logic_test` |
| 10 | Survie : santé, faim, régénération, dégâts de chute, mort et réapparition | [x] | `wincraft_survival_test` (règles : faim −1/25 s, régénération +1/4 s à faim ≥ 16, famine −1/4 s à faim 0 jusqu'à la mort, chute −1/bloc au-delà de 4, pain +5 plafonné à 20), test E2E |
| 11 | Mobs : creeper, zombie, squelette, araignée, vache, cochon, poule, mouton, villageois ; apparition la nuit, despawn le jour ; sons par mob | [x] | `wincraft-15-mobs.png`, test E2E (`hostile mob behaviour observed`, `per-mob sounds fire`) |
| 12 | Sauvegarde `/Users/user/WinCraft`, options (distance, son, sensibilité, FOV), menu titre avec panorama et splash jaune, pause, test E2E complet | [x] | `wincraft-01-titre.png`, `wincraft-02-options.png`, `wincraft-08-pause.png`, `wincraft-11-panorama.png` |
| 13 | Biomes : climat (température + humidité), océan, plage, plaines, forêt, désert, neige ; relief et végétation par biome, carte `wincraft: biomes` | [x] | `wincraft-16-biomes.png`, `wincraft_biomes_test`, test E2E |
| 14 | Grottes et minerais : cavernes + tunnels, lave sous Y ≤ 7, plafond fermé, minerais par profondeur (charbon, fer, or, diamant, redstone), torches et lumière par blocs (ciel + torches/lave, BFS, recalcul local) | [x] | `wincraft-17-torches.png`, `wincraft_caves_test`, test E2E |

## Détail des étapes

### 1. Application Windows 11
`WIN_WINCRAFT` dans `desktop.c`, icône `WC_ICON_WINCRAFT_APP` libre (bloc de terre
herbe projeté depuis les textures 64×64 CC0 du jeu, ambientCG Grass001 +
Ground037, `resources/icons/free/wincraft/wincraft.ico`) dans
`tools/assets/mkicons.py`, icône du bureau, entrée du menu Démarrer, commande
`wincraft` du terminal, F11 plein écran, clic droit routé au jeu.

### 2. Monde voxel
`world[128*64*128]` ; génération par graine : bruit 2D pour les collines, bruit
3D pour les grottes, minerais par profondeur, arbres, sable, eau, neige, glace,
cactus, fleurs, herbe haute.
Monde infini par graine : ces tableaux sont une fenêtre de 128×64×128 blocs
sur un monde sans fin. Quand le joueur approche d'un bord (40 blocs), la
fenêtre glisse de 16 blocs ; la bande qui entre est générée depuis la graine
en coordonnées absolues (bruit, arbres, grottes, minerais identiques où que
soit la fenêtre), une ligne de colonnes par image à l'avance dans les colonnes
qui vont sortir, puis copiée au nouvel bord. Les modifications sont gardées en
coordonnées absolues et réappliquées.

### 3. Rendu 3D
Raycast DDA en Q16.16, tampon 96×72 étiré par le bureau, atlas de 45 tuiles
16×16 procédurales, choix de la tuile par face, brouillard selon la distance
de rendu, z-buffer pour la surbrillance et les sprites.

### 4. Ciel et jour/nuit
Dégradé horizon → zénith, soleil et lune sur un arc, étoiles la nuit, cycle de
600 s (10 min, départ au matin). Nuages : nappe plane projetée sur le ciel, carte
64×64 qui défile avec le temps (valeurs précalculées par ligne, un accès de
table par pixel). Lave dans les grottes (bloc émissif, tuile animée par la
lumière). Panorama 512×256 généré au démarrage et défilé derrière le menu
titre (vue peinte par programme : ciel, soleil, nuages, collines, arbres).

### 5. Joueur
Vitesse 4,3 blocs/s, 5,6 en courant, saut, gravité 28 blocs/s², AABB 0,6×1,8,
collisions par axe, dégâts de chute au-delà de 4 blocs, recentrage de la souris
sans rotation du point de vue à la sortie d'un menu.

### 6. Interaction
Raycast de portée 5,5 blocs, outline du bloc visé, casser en maintenant le clic
gauche (avec mob prioritaire dans un cône de 20°), poser au clic droit sur la
face visée, refus si la case est occupée ou contient le joueur. Temps de casse
par dureté : `need = dureté × 6` ticks de 10 ms (herbe 0,36 s, terre 0,3 s,
pierre 0,9 s à la main), divisé par 3 pour les blocs durs (dureté ≥ 8 : pierre,
cobblestone, minerais, briques, four) avec la pioche en bois ; bedrock
incassable ; minimum 4 ticks. Le bloc visé s'assombrit pendant la casse ; le
compteur repart à zéro si la cible change ou si le bouton est relâché. Règles
testées dans `wincraft_logic_test` (`mine_ticks`, `mine_tool_of`).

### 7. Inventaire
20 cases d'objets + barre rapide de 9 cases, icônes générées par programme,
sélection par clic, molette et touches 1–9.

### 8. Fabrication
8 recettes ; `table_only` pour pioche, épée, four, coffre. Test hôte :
`tests/cxx/wincraft_logic_test.cpp`.

### 9. Coffre et four
Coffre : 12 cases + dépôt / retrait par clic. Four : écran `WC_SC_FURNACE`
(entrée, résultat, barre de cuisson, charbon et feux restants, inventaire 5×3) ;
clic sur un minerai de fer / d'or, du sable ou du cobblestone pour l'entrer, sur
du charbon pour le carburant (1 charbon = 8 cuissons). Une cuisson dure 1,5 s
de jeu (150 ticks à 100 Hz), le produit fini va dans l'inventaire. L'état du
four (entrée, carburant, progression, total cuit) est dans la sauvegarde.
Règles testées dans `wincraft_logic_test` (`wc::Furnace`).

### 10. Survie
Santé 20, faim 20 (baisse environ toutes les 25 s), régénération si faim ≥ 16,
dégâts de faim à 0, dégâts de chute, mort et réapparition.

### 11. Mobs
9 types avec sprites procéduraux ; IA : creeper approche et explose, zombie
poursuit et frappe, squelette tire des flèches, araignée saute et grimpe, les
passifs se promènent et sautent les marches ; 6 hostiles et 6 passifs au
maximum ; apparition toutes les 2 s, la nuit pour les hostiles ; despawn hors
zone. Chaque type a sa propre voix (`mob_sfx_hz` / `mob_sfx_ms` : hauteur et
durée par type), jouée à l'apparition et à chaque dégât reçu
(`wincraft: sfx mob_<nom>`).

### 12. Sauvegarde, options, menu titre
`/Users/user/WinCraft/world.wcd` (magie `0x32574357`, version 7 : graine,
heure, origine de la fenêtre, point d'apparition absolu, joueur, inventaire,
coffre, blocs modifiés en coordonnées absolues avec orientation des portes),
`options.ini`, menu titre (Solo / Options
/ Quitter + splash jaune), pause, options depuis le titre et la pause. Le
panorama 512×256 du menu titre est peint par programme et défile en continu
derrière le menu.

### 13. Biomes
`src/kernel/include/wincraft_biomes.h` définit le climat (`wc_biome_climate(temp, humid)`) :
neige si température < −26, désert si température > 30 et humidité < −4, forêt
si humidité > 12, plaines sinon. `wc_biome_classify(height, temp, humid, sea)`
donnen océan sous le niveau de la mer, plage jusqu'à mer + 1, puis le climat.
`gen_world` calcule température (bruit 2D, échelle 48) et humidité (échelle 56)
par colonne, module la hauteur selon le climat, pose le bloc de surface et le
sous-sol du biome (sable/grès au désert, neige/glace au froid, herbe/terre
ailleurs), laisse la neige givrer la surface de l'eau, puis sème arbres,
herbe, fleurs et cactus selon `wc_biomes[biome]`. Le journal série note
`wincraft: biomes ocean=N beach=N plains=N forest=N desert=N snow=N`. Règles
testées dans `tests/cxx/wincraft_biomes_test.cpp`.

### 14. Grottes, minerais, torches et lumière
`src/kernel/include/wincraft_caves.h` : `wc_cave_carve(cheese, t1, t2, y, h)` — un
champ « fromage » (bruit 3D échelle 12, seuil 14 + y/2 sous Y ≤ 22) et deux
champs de tunnels croisés (échelle 26, |n| < 8) ; caverne si l'un des deux
est vrai ; résultat `WC_CAVE_NONE` (garde le bloc), `WC_CAVE_AIR` ou
`WC_CAVE_LAVA` (Y ≤ 7) ; jamais sous Y 2, jamais dans les 2 couches du
plafond. `wc_ore_at(x, y, z, seed)` : cinq règles par profondeur
(`wc_ores` : charbon Y ≤ 36, fer Y ≤ 24, redstone Y ≤ 16, or Y ≤ 13, diamant
Y ≤ 8), un flux de hachage par minerai, probabilité sur 4096.
`wc_light_emit` : torche 14, lave 15, autres 0.
`wincraft.c` : `gen_world` carve les cavernes puis place les minerais dans la
pierre restante et journalise `wincraft: caves air=N lava=N` et
`wincraft: ores coal=N iron=N gold=N diamond=N redstone=N`. Lumière :
`sky_light` (15 en plein ciel, 15 vers le bas, −1 sur les côtés/vers le
haut), `block_light` (torches 14, lave 15, −1 par bloc), BFS dans une boîte
(`light_region`), reconstruction complète au démarrage et locale (±16 blocs)
après pose, casse ou explosion. Le rendu éclaire chaque face avec la case
devant elle (`light_sample` : ciel × heure du jour, torche/lave chaude,
plancher 6), les mobs avec leur case ; la torche et la lave restent
émissives. Pose d'une torche : `wincraft: torch light 14 at x,y,z`. Test
hôte `tests/cxx/wincraft_caves_test.cpp` : 77 vérifications (bandes de
profondeur, absence de minerai hors bande, chaque minerai présent dans un
monde 128×64×128, plafond fermé, lave Y ≤ 7, air au-dessus, déterminisme,
émission des sources).

## Étape 15 — variantes de bois et HUD biome

Blocs ajoutés (`wincraft_items.h`) : `WC_B_BIRCH_LOG`, `WC_B_BIRCH_LEAVES`,
`WC_B_SPRUCE_LOG`, `WC_B_SPRUCE_LEAVES`, `WC_B_ACACIA_LOG`,
`WC_B_ACACIA_LEAVES` (41 blocs, 48 objets au total). Textures 16×16
procédurales : écorce / anneaux / feuilles pour chaque essence. Règle pure
`wc_wood_for_biome(biome, roll)` : neige → sapin, désert → acacia (le désert
porte 8 % d'arbres), forêt → bouleau (60 %) ou chêne, plaines → bouleau
(28 %) ou chêne. `put_tree(x, top, z, seed, wood)` : houppier rond pour
chêne/bouleau (bouleau plus fin et clair), cône pour sapin, cime plate 5×5
pour acacia. Journal `wincraft: trees oak=N birch=N spruce=N acacia=N`.
Recettes planches (2×2, 4 planches) pour bouleau, sapin et acacia
(`WC_RECIPE_N` = 11). HUD : `wcui_set_biome` + étiquette « Biome : <nom> »
sous Jour/Nuit ; `update_biome_hud` journalise `wincraft: hud biome <nom>`
au démarrage et à chaque changement de biome sous le joueur.

## Étape 16 — sauvegarde complète et interface d'inventaire fidèle

Sauvegarde (`wincraft.c`) : `MAX_EDITS` = 2048, `save_words[2600]`, format
`WCW3` (version 3, lecture `WCW2`/`WCW3`), export UI complet (inventaire,
barre rapide, coffre, four, options) avec une capacité de 2500 mots. Journaux
`wincraft: saved <chemin> edits=N inv=I chest=C smelted=F` et
`wincraft: loaded <chemin> edits=N inv=I chest=C smelted=F seed=S`.
Interface (`wincraft_ui.cpp`) : `mc_panel` (fond `#C6C6C6`, bord noir,
relief clair/sombre, titre `#404040`) pour inventaire, établi, coffre et
four ; `item_cell` en case `#8B8B8B` à bord creusé (survol bleu clair) ;
`recipe_list` sur fond gris avec texte vert foncé si fabricable ; zones
cliquables inchangées. Accesseurs `wcui_inv_total`, `wcui_chest_total`,
`wcui_furnace_smelted` pour le journal. Test E2E : la sauvegarde puis le
rechargement doivent rendre exactement les mêmes `edits`, `inv`, `chest` et
`smelted` ; captures réelles `captures/wincraft-19-inventaire.png` et
`captures/wincraft-20-coffre.png`.

## Tests

- Hôte : `make test-cxx` (dont `wincraft_logic_test`, `wincraft_survival_test`,
  `wincraft_biomes_test`, `wincraft_caves_test`).
- ISO : `python3 tools/tests/wincraft-test.py windclone.iso` — vérifications
  grottes/minerais/torche/essences/HUD biome et sauvegarde complète en plus
  de celles de l'étape 13, toutes vertes au commit 0.1.562.
