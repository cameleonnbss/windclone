# WinCraft — ressources tierces

## Textures : pack Rosources

- Source : https://github.com/bshuler/Rosources
- Auteur : Richie Bendall (GitHub `bshuler`)
- Version reprise : branche `development`, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`
- Licence : **CC0 1.0 Universal** (domaine public) — texte dans
  `LICENCE-Rosources.txt` (fichier `LICENCE` du dépôt d'origine).
- Fichiers : tous les `*.png` de `textures/`. Ils viennent de
  `assets/minecraft/textures/blocks/`, `assets/minecraft/textures/items/` et
  `assets/minecraft/textures/entity/chest/normal.png` du pack, à 16×16 pixels.
  Les fichiers `chest_front.png`, `chest_side.png` et `chest_top.png` sont des
  recadrages des faces de `normal.png` (haut du couvercle et panneaux
  couvercle + caisse) mis à 16×16 pour les blocs du jeu ; rien n'est redessiné.
- Texte du pack d'origine : aucun fichier de Mojang n'est inclus ; ce sont les
  PNG libres du pack Rosources.

Les tableaux C correspondants sont générés par `tools/assets/mkwctex.py` dans
`src/kernel/ui/games/wctex_data.h`.

## Sprites des mobs : peaux Rosources

- Source : https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, auteur Richie Bendall
  (GitHub `bshuler`), licence **CC0 1.0 Universal** (voir
  `LICENCE-Rosources.txt`).
- Fichiers de `mobs/` : copies des peaux d'origine du pack sous
  `assets/minecraft/textures/entity/` : `creeper.png`
  (`creeper/creeper.png`), `zombie.png` (`zombie/zombie.png`),
  `skeleton.png` (`skeleton/skeleton.png`), `spider.png`
  (`spider/spider.png`), `cow.png` (`cow/cow.png`), `pig.png`
  (`pig/pig.png`), `chicken.png` (`chicken.png`), `sheep.png`
  (`sheep/sheep.png`), `villager.png` (`villager/villager.png`).
- `tools/assets/mkwcmobs.py` en extrait quatre tuiles de face 16×16 par mob
  (tête, corps, jambe, bras ; `wcmob_tex[9][4][256]` dans
  `src/kernel/ui/games/wcmob_data.h`, 0.1.640) : chaque tuile est la face
  réelle de la peau copiée au plus proche voisin. Aucun dessin n'est refait.
  Le jeu en habille des boîtes 3D (`mob_models[]`, `wincraft_draw.inc`).
- `steve.png` (`entity/steve.png` du pack) fournit la face avant du bras droit
  (4×12 texels dans une tuile 16×16, `wchand_arm` dans `wcmob_data.h`) pour la
  main du joueur (0.1.640).

## Ciel et nuages : Rosources et OpenGameArt

- `environment/clouds.png` (`environment/clouds.png` du pack),
  `environment/sun.png` (`environment/sun.png`), `environment/moon_phases.png`
  (`environment/moon_phases.png`), `environment/end_sky.png`
  (`environment/end_sky.png`) : copies des fichiers du pack **Rosources**
  (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall, CC0 1.0).
- `sky/sky_gradient.png` : image « SS SKy Gradient 4 - 8.png » de **Sky** par
  chasersgaming, https://opengameart.org/content/sky-1, licence **CC0 1.0**.
- `tools/assets/mkwcenv.py` écrit `src/kernel/ui/games/wcenv_data.h` : carte
  des nuages 64×64, soleil et pleine lune 32×32, halo du soleil = image
  `sun.png` complète 32×32 (`wcenv_sun_glow`, cœur + halo) ajoutée en additif
  au ciel, carte d'étoiles 64×64, dégradé du ciel en 16 couleurs. Aucune
  image n'est redessinée.

## Contour de sélection de bloc : Kenney

- `selection/panel-border-015.png` (48×48, cadre carré blanc 2 px, intérieur
  transparent) du pack **Fantasy UI Borders (1.0)** de Kenney
  (https://kenney.nl, CC0 1.0, licence `selection/License.txt`). Copie du
  fichier du pack. `tools/assets/mkwchud.py` en tire la tuile 16×16
  `wcsel_frame` (`wcsel_data.h`), utilisée par `draw_selection_box()`.

## Logo du menu titre : Minecraft-Font + Rosources

- `logo/wincraft_logo.png` (362×68) : texte « WINCRAFT » rastérisé sans
  anticrénelage avec `resources/fonts/Minecraft.otf` (Minecraft-Font, Idrees
  Hassan, SIL OFL 1.1, `resources/fonts/MINECRAFT-FONT-OFL.txt`), rempli
  avec la tuile `stone.png` du pack **Rosources** (CC0 1.0,
  https://github.com/bshuler/Rosources, commit `34750d94`), contour et
  extrusion inclus. Généré par `tools/assets/mkwclogo.py`
  (`wclogo_data.h`).

## Icônes du HUD : Rosources

- `gui/icons.png` (`gui/icons.png` du pack) : cœurs (vide (16,0), demi
  (61,0), plein (52,0)), faim (vide (16,27), demi (61,27), plein (52,27)) et
  bulle d'air ((16,18)), cellules 9×9 ; `gui/bars.png` (`gui/bars.png` du
  pack) : barre d'expérience verte 182×5 (fond lignes 30..34, remplissage
  lignes 35..39). Copies des fichiers du pack **Rosources**
  (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall, CC0 1.0).
- `tools/assets/mkwchud.py` écrit `src/kernel/ui/games/wchud_data.h` ;
  aucune icône n'est redessinée.

## Interface (panneaux, barre rapide, boutons, réticule, flash) : Rosources

- `gui/container/inventory.png`, `gui/container/crafting_table.png`,
  `gui/container/furnace.png`, `gui/container/generic_54.png`,
  `gui/widgets.png` et `textures/blocks/redstone_block.png` du pack
  **Rosources** (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall, CC0 1.0,
  `LICENCE-Rosources.txt`) : copies dans `gui/` sous les noms `inventory.png`,
  `crafting_table.png`, `furnace.png`, `generic_54.png`, `widgets.png` et
  `redstone_block.png`.
- `tools/assets/mkwcgui.py` écrit `src/kernel/ui/games/wcgui_data.h` :
  panneaux 176×166, boutons 200×20 normal et survolé, barre rapide 182×22,
  cadre sélectionné 24×24, réticule 9×9, flamme et flèche du four, tuile de
  flash 16×16. Tous les texels sont copiés tels quels ; le panneau du coffre
  est `generic_54.png` sans la partie médiane inutilisée.

## Panorama du menu titre : Rosources

- `title/panorama_0.png` à `panorama_3.png` : copies des faces latérales
  `gui/title/background/panorama_0.png` à `panorama_3.png` (256×256) du pack
  **Rosources** (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall, CC0 1.0).
- `tools/assets/mkwcpano.py` les joint en une bande 1024×256 RVB565
  (`src/kernel/ui/games/wcpano_data.h`) affichée en défilement derrière le
  menu titre.

## Sons : banques CC0 d'OpenGameArt

Tous les échantillons sont des enregistrements publiés sous **CC0 1.0
Universal** (domaine public) sur OpenGameArt.org, sans attribution
obligatoire ; ils sont crédités ici par courtoisie. Ils sont décodés en PCM
8 bits non signé, mono, 8 000 Hz par `tools/assets/mkwcsfx.py` (silences de
tête et de queue retirés, pointe normalisée, fondu de 3 ms et 15 ms), qui
écrit `src/kernel/ui/games/wcsfx_data.h`.

| Banque (page OpenGameArt) | Auteur | Licence | Fichiers d'origine | Fichiers du jeu (`sounds/`) |
| --- | --- | --- | --- | --- |
| 75 CC0 breaking / falling / hit sfx — https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx | rubberduck | CC0 1.0 | `bfh1_rock_breaking_01.ogg`, `bfh1_rock_hit_01.ogg`, `bfh1_glass_hit_01.ogg` | `break`, `step_stone`, `step_glass` |
| 100 CC0 SFX #2 — https://opengameart.org/content/100-cc0-sfx-2 | rubberduck | CC0 1.0 | `sfx100v2_hit_03.ogg`, `sfx100v2_switch_01.ogg`, `sfx100v2_footstep_wet_03.ogg`, `sfx100v2_footstep_01.ogg`, `sfx100v2_footstep_02.ogg`, `sfx100v2_stones_01.ogg`, `sfx100v2_footstep_wood_01.ogg`, `sfx100v2_footstep_wet_01.ogg`, `sfx100v2_hit_01.ogg`, `sfx100v2_footstep_wood_02.ogg`, `sfx100v2_stones_03.ogg`, `sfx100v2_footstep_wet_02.ogg` | `place`, `click`, `eat`, `step_grass`, `step_sand`, `step_gravel`, `step_wood`, `step_snow`, `step_wool`, `step_planks`, `step_brick`, `step_dirt`, `splash` (`sfx100v2_footstep_wet_03.ogg`, prise et pose d'un seau) |
| 100 CC0 SFX — https://opengameart.org/content/100-cc0-sfx | rubberduck | CC0 1.0 | `explosion.ogg`, `wooded_box_open.ogg`, `wood_close_01.ogg` (et `door_close_01.ogg` de la même banque) | `explode`, `chest_open`, `chest_close` |
| 100 CC0 metal and wood SFX — https://opengameart.org/content/100-cc0-metal-and-wood-sfx | rubberduck | CC0 1.0 | `door_open_01.ogg` | `door_open` |
| 80 CC0 RPG SFX — https://opengameart.org/content/80-cc0-rpg-sfx | rubberduck | CC0 1.0 | `creature_hurt_01.ogg`, `item_stone_02.ogg`, `blade_01.ogg`, `creature_monster_01.ogg`, `creature_monster_02.ogg`, `creature_monster_03.ogg`, `creature_monster_04.ogg`, `creature_slime_01.ogg`, `creature_roar_01.ogg`, `creature_misc_01.ogg` à `creature_misc_04.ogg` | `hurt`, `craft`, `arrow`, `mob_creeper`, `mob_zombie`, `mob_skeleton`, `mob` (emplacement inutilisé), `mob_spider`, `mob_cow`, `mob_pig`, `mob_chicken`, `mob_sheep`, `mob_villager` |
| Crickets Ambient Noise - loopable — https://opengameart.org/content/crickets-ambient-noise-loopable | wolfgang | CC0 1.0 | `crickets_1.mp3` | ambiance de fond (`wcmusic_data`, 8 s bouclés avec fondu croisé de 0,4 s) |

Note : `door_close_01.ogg` vient de la banque « 100 CC0 SFX »
(https://opengameart.org/content/100-cc0-sfx, rubberduck, CC0 1.0) et non de
la banque « 100 CC0 metal and wood SFX ».

## Textures derivees du lot 0.1.696 (dalles, escaliers, lit, portes, seaux)

Aucun fichier tiers nouveau. Les tuiles 16x16 de ce lot sont calculees a
l'execution (`gen_textures()` dans `src/kernel/ui/games/wincraft.c`) a partir
des banques CC0 deja citees : planches et portes de bouleau, sapin et acacia
= `tex_tint()` sur les tuiles Rosources / ambientCG existantes ; lit = laine
blanche ambientCG (Fabric087, CC0) teintee ; icones des seaux = dessin
16x16 dans WinCraft.

## Texte de l'interface : Minecraft-Font (grille native 16 px)

- Police : `resources/fonts/Minecraft.otf`, rendition libre de la police
  pixel de Minecraft par Idrees Hassan
  (https://github.com/IdreesInc/Minecraft-Font, licence **SIL OFL 1.1**,
  `resources/fonts/MINECRAFT-FONT-OFL.txt`).
- `tools/assets/mkwcfont.py` rastérise chaque glyphe sur la grille native de
  16 px, en monochrome 1 bit par pixel (cellule de 19 lignes avec les descendantes
  et les accents), et écrit `src/kernel/ui/games/wcfont.c`.
  Les capitales accentuées sont reconstruites dans la cellule ; les quatre
  glyphes absents du fichier (Œ, œ, þ, ÿ) sont dessinés sur la même grille.
  Le jeu dessine ces glyphes à l'échelle 1 ou 2, sans filtre. Aucun autre
  fichier de police n'est utilisé pour le texte du jeu.

## Voiles de dégradé et fond en terre

- Les voiles des écrans de conteneur, de la pause, de la mort et des options
  sont un dégradé vertical calculé par le code (`veil_v()` dans
  `wincraft_ui.cpp`) : couleur 0x101010, alpha 0xC0 en haut à 0xD0 en bas.
- Les options ouvertes depuis le titre affichent le fond en terre carrelé :
  tuile 16×16 `textures/blocks/dirt.png` du pack **Rosources**
  (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall, CC0 1.0,
  `LICENCE-Rosources.txt`), déjà copiée dans `textures/` et cuite dans
  `wctex_data.h` ; `wincraft_draw_gui_bg()` (`wincraft.c`) la carreille.

## Icônes de blocs : cubes isométriques (tuiles Rosources)

- Chaque bloc de l'inventaire, de la barre rapide et du HUD est un cube
  isométrique 32×32 composé par `build_block_cube_icon()` (`wincraft.c`) à
  partir des tuiles 16×16 réelles du pack **Rosources** : haut =
  `bdef.top`, côtés = `bdef.side` (`top`, `side` de `wctex_data.h`, issues
  des PNG de `textures/`). échantillonnage au plus proche voisin, ombrage
  des faces par le code (dessus 255, gauche 220, droite 158). Aucun pixel
  n'est inventé ; les objets et les blocs non cubiques (torche, portes,
  plantes, fluides) gardent leur sprite 16×16 plat.

## Lot 0.1.666 : textures 64x64 (ambientCG CC0 + Rosources CC0)

- `hires/*.png` (19 tuiles 64x64) : cartes de couleur 1K retraitees
  (Lanczos 64x64, equilibrage de couleurs) des materiaux **ambientCG**
  (https://ambientcg.com), licence **CC0 1.0 Universal**
  (`LICENCE-ambientCG.txt`). Liste tuile -> materiau dans `hires/SOURCES.txt`,
  script `tools/assets/mkwchires.py`. Aucun dessin n'est refait.
- Les autres tuiles 64x64 (minerais, etabli, four, coffre, TNT, citrouille,
  portes, feuillages, eau, lave, 8 images animees chacune) derivent des PNG
  16x16 du pack **Rosources** (CC0 1.0, ci-dessus) : agrandissement
  bicubique + grain de luminance des cartes ambientCG, par
  `tools/assets/mkwctex.py` -> `src/kernel/ui/games/wctex_data.h`.
  La torche (4 images) et les 7 icones d'objets restent 16x16.
- Aucun fichier de Mojang, aucune texture ou code proprietaire.

## Lot 0.1.720 : cinq tuiles 64x64 ambientCG en plus

- `hires/bedrock.png` : **Rock023**, ambientCG (https://ambientcg.com),
  CC0 1.0 (`LICENCE-ambientCG.txt`).
- `hires/log_oak_top.png`, `log_birch_top.png`, `log_spruce_top.png`,
  `log_acacia_top.png` : **Wood066**, ambientCG, CC0 1.0.
  Provenance dans `hires/SOURCES.txt`, generation par
  `tools/assets/mkwchires.py`, cuisson dans `wctex_data.h`.
- Aucun fichier de Mojang, aucune texture ou code proprietaire.

## Lot 0.1.877 : objets de l'arc (canvas Rosources)

- `textures/bucket_empty.png`, `textures/bucket_water.png`,
  `textures/bucket_lava.png`, `textures/flint.png`,
  `textures/flint_and_steel.png`, `textures/quartz.png`,
  `textures/bow_standby.png`, `textures/arrow.png`, `textures/string.png`,
  `textures/feather.png` : copies exactes des PNG 16×16
  `assets/minecraft/textures/items/<nom>.png` du pack **Rosources**
  (https://github.com/bshuler/Rosources, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, branche `development`,
  Richie Bendall, **CC0 1.0 Universal**, `LICENCE-Rosources.txt`).
- `tools/assets/mkwctex.py` les cuit tels quels dans `wctex_data.h`
  (`wctex_items`, 49 icônes) ; `wincraft.c` les affiche sans retouche. Les
  anciennes icônes de seau, de silex et de briquet dessinées par programme
  sont supprimées : tous les objets viennent du pack. Aucun dessin maison,
  aucun fichier de Mojang.
- Aucune nouvelle ressource sonore : le tir de l'arc réutilise le son
  `arrow` (OpenGameArt, CC0 1.0) déjà crédité.

## Lot 0.1.837 : retour aux textures 16x16 natives (aucune ressource nouvelle)

- Les tuiles 64x64 de `hires/` (ambientCG, CC0 1.0), le script
  `tools/assets/mkwchires.py` et `LICENCE-ambientCG.txt` sont retires :
  WinCraft n'utilise plus aucun fichier ambientCG.
- Toutes les tuiles de blocs, les images d'eau et de lave (8 images chacune),
  la torche et les icones d'objets sont de nouveau des images **16x16**
  natives du pack **Rosources** (Richie Bendall, CC0 1.0, ci-dessus),
  copiees texel pour texel par `tools/assets/mkwctex.py` dans
  `src/kernel/ui/games/wctex_data.h` (56 tuiles, 8 images d'eau, 8 de lave,
  39 icones). Aucun agrandissement, aucun grain, aucun fichier Mojang.
- Les icones procedurales (levier, torche de redstone, porte en fer teintee,
  blé, terre labouree, lit, seaux) derivent des tuiles Rosources 16x16.

## Lot 0.1.852 : rendu (aucune ressource nouvelle)

- Aucune image ni fichier tiers nouveau : le lot ne touche que le code de rendu
  (plus proche voisin jusqu'a 2 texels/pixel, grille de ciel 128x96 bilineaire,
  nuages bilineaires, brume smoothstep) et les scripts de capture. Les tuiles
  16x16 Rosources CC0 et procedurales ci-dessus restent la seule source des
  textures.
- Captures reelles QEMU de ce lot : `docs/screenshots/wincraft-0.1.852-*.png`
  et `wincraft-0.1.852-avant-*.png`.

## Lot 0.1.863 : rendu (aucune ressource nouvelle)

- Aucune image ni fichier tiers nouveau : eau et lave défilantes (mêmes
  8 images Rosources CC0 16x16), pénombre des ombres, blob d'ombre des mobs,
  fumée et braises du Nether (carte de densité `wcenv_clouds` Rosources CC0
  et hachage interne), profil de rendu et script de capture.
- Captures réelles QEMU de ce lot : `docs/screenshots/wincraft-0.1.863-*.png`.

## Lot 0.1.888 : armure, bouclier, table d'enchantement

- Nouvelles images 16x16 tirees du pack **Rosources** (CC0 1.0, commit
  `34750d94af81dedf25aab2642b97da24f494e12e`, Richie Bendall) :
  `leather.png`, `shears.png`, `blaze_rod.png`, `blaze_powder.png`,
  `book.png` (depuis `items/book_normal.png`), `lapis.png` (depuis
  `items/dye_powder_blue.png`), les 12 pieces d'armure cuir/fer/diamant,
  `bow_pulling_0/1/2.png` (table separee `wctex_extra`),
  `enchanting_table_top.png` et `enchanting_table_side.png` (depuis
  `blocks/`). `shield.png` est une reduction au plus proche voisin 64->16
  de `entity/shield_base.png` du meme pack. Aucun fichier Mojang.
- Captures reelles QEMU de ce lot : `docs/screenshots/wincraft-0.1.888-*.png`.
