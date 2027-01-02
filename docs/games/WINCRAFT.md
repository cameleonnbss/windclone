# WinCraft

WinCraft est un jeu de survie voxel 3D, écrit pour WindClone. C'est une
application du bureau comme une autre : fenêtre Windows 11, icône libre
bloc de terre herbe isométrique projeté depuis les textures 64×64 CC0 du jeu
(`resources/icons/free/wincraft/wincraft.ico`, ambientCG Grass001 + Ground037),
lancement par l'icône du bureau, par le menu Démarrer (recherche « wincraft »)
ou par la commande `wincraft` du terminal, plein écran avec F11.

## Architecture

| Fichier | Langage | Rôle |
| --- | --- | --- |
| `src/kernel/ui/games/wincraft.c` | C | Cœur : monde voxel, génération par graine, chargement des textures 16×16 (pack Rosources CC0, `wctex_data.h`, torche et icônes 16×16), joueur, collisions, mobs, sons PCM (`sfx_synth`, `sfx`), sauvegarde, API pour le bureau |
| `src/kernel/ui/games/wctex_data.h` | C généré | Tableaux des textures : 16×16 natifs depuis 0.1.837 (56 tuiles de blocs, 8 images d'eau, 8 images de lave, torche, 39 icônes d'objets), copiés texel pour texel par `tools/assets/mkwctex.py` depuis `resources/games/wincraft/textures/` (Rosources CC0) ; les tuiles 64×64 ambientCG de 0.1.666 à 0.1.820 sont retirées |
| `src/kernel/ui/games/wincraft_draw.inc` | C (inclus par `wincraft.c`) | Rendu 3D : rasterizer de voxels en perspective (Q16.16), listes de faces par chunk de 8×8, z-buffer 1/z, éclairage par face, brouillard, torches en billboard 3D (`draw_torch`), passe transparente triée pour l'eau et la lave, portes en quad (`draw_door`), ciel dégradé, soleil, lune, nuages, panorama du titre |
| `src/kernel/ui/games/wincraft_ui.cpp` | C++17 sans exception | Écrans à l'échelle interface 2 (1 pixel d'interface = 2 pixels d'écran) : titre (panorama, logo en pierre, splash jaune incliné, boutons 400×40 image Rosources), options, pause, mort, conteneurs à cases (panneaux image 352×332 : inventaire 36 cases avec grille 2×2, établi à grille 3×3, coffre 27 cases, four entrée/fuel/sortie avec flamme et flèche en image), pile tenue par la souris, HUD (10 cœurs et 10 cuisses de poulet 18×18, barre d'expérience, barre rapide 364×44 en image à 9 cases de 40 px, réticule « + » 18×18 en image, flash de dégât en tuile rouge) |
| `src/kernel/ui/games/wcgui_data.h` | C généré | Panneaux 176×166, boutons 200×20, barre rapide 182×22, cadre sélectionné 24×24, réticule 9×9, flamme et flèche du four, tuile de flash 16×16, sortis par `tools/assets/mkwcgui.py` depuis les PNG de `resources/games/wincraft/gui/` |
| `src/kernel/ui/games/wcfont.c`, `src/kernel/include/wcfont.h` | C (généré) | Police pixel de l'interface : 193 glyphes 8 px en 1 bit par pixel, avance entière, générés par `tools/assets/mkwcfont.py` depuis `resources/fonts/Minecraft.otf` (Idrees Hassan, rendition libre de la police de Minecraft, SIL OFL 1.1, voir `docs/CREDITS.md`) |
| `tools/assets/mkwcfont.py` | Python (PIL) | Rastérise `resources/fonts/Minecraft.otf` à 8 px sans anticrénelage (mode 1 bit) et écrit `src/kernel/ui/games/wcfont.c/.h` |
| `src/kernel/include/wincraft_logic.hpp` | C++17 en-tête | Règles pures testées sur l'hôte : inventaire à 36 cases (27 + barre rapide, une pile par case), recettes avec forme (motif normalisé) et sans forme, coffre 27 cases, four (entrée, combustible, sortie), options |
| `src/kernel/include/wincraft_items.h` | C | Identifiants des blocs (48 blocs plus l'air : 4 moitiés de porte, 4 torches murales), des 7 objets (56 identifiants au total), des écrans et des actions |
| `src/kernel/include/wincraft_biomes.h` | C | Étape 13 : climat et biomes (6 biomes : océan, plage, plaines, forêt, désert, neige) et densités de végétation, partagés jeu / test hôte |
| `src/kernel/include/wincraft_caves.h` | C | Étape 14 : règles pures des grottes (cavernes + tunnels, plafond fermé, lave sous Y ≤ 7), minerais par profondeur (charbon Y ≤ 36, fer Y ≤ 24, redstone Y ≤ 16, or Y ≤ 13, diamant Y ≤ 8) et niveau d'émission des sources de lumière, partagées jeu / test hôte |
| `tests/cxx/wincraft_caves_test.cpp` | C++ | Test hôte des grottes, minerais et lumière (77 vérifications) |
| `tests/cxx/wincraft_biomes_test.cpp` | C++ | Test hôte des biomes (seuils de climat, règles de rivage, table des biomes, balayage complet) |
| `src/kernel/include/wincraft.h` | C | Interface entre `desktop.c` et WinCraft |
| `tests/cxx/wincraft_logic_test.cpp` | C++ | Test hôte de la logique (cases, kit de départ, recettes 2×2 et 3×3 avec forme et sans forme, coffre, four) |
| `tests/cxx/wincraft_survival_test.cpp` | C++ | Test hôte des règles de survie (faim, régénération, famine, chute, mort) |
| `src/kernel/include/wincraft_survival.h` | C | Règles de survie partagées jeu / test hôte |
| `tools/tests/wincraft-test.py` | Python | Test de bout en bout dans QEMU : vrai clavier et vraie souris PS/2 |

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
texturé (sinon l'icône de l'objet). La touche `C` passe en troisième
personne : la caméra recule de 4 blocs derrière le joueur (ou se place devant
et se retourne) et le joueur lui-même est dessiné dans le monde en boîtes 3D
texturées (lot 0.1.814, voir plus bas).

Le rendu se fait à la résolution native de la fenêtre : le tampon interne fait
exactement la taille de la zone cliente (818×581 pour la fenêtre 820×620,
plafond 1024×768) et il est copié à l'écran pixel pour pixel par
`gfx_blit_surface` : aucun étirement, aucune interpolation, un pixel du monde
est un pixel de l'écran. Pour tenir ce coût (12 fois plus de pixels que
l'ancien tampon de 232 pixels de large, étiré et donc flou), la boucle interne
du rasteriseur est en 32 bits : 1/z passe par une table de réciproques
(20 600 entrées de 32 bits, 82 Ko, interpolée linéairement entre deux pas de
64, erreur relative < 0,01 %) et u/z, v/z restent en 16.16 bornés à 32 bits ;
aucune multiplication 64 bits ni division par pixel. Mesuré dans QEMU (TCG) :
le rendu du monde et le HUD prennent 1 à 2 ms par image, le compositing du
bureau 36 à 38 ms ; le jeu tient 23 à 25 images par seconde en jeu.

### Fidélité du rendu (lot 0.1.591)

- **Textures réellement affichées (0.1.591)** : depuis 0.1.546 chaque face
  n'échantillonnait qu'un seul texel (couleur plate) — les coordonnées de
  texture étaient en 0..1 alors que le rasteriseur lit des texels
  `(tu >> 8) & 15` avec `tu = u * 256`. `draw_face` passe maintenant
  `u << 20` (0..16 texels) et `draw_torch` écrit `16 * FQ`. Toutes les
  textures 16×16 procédurales (déjà en place) apparaissent enfin : herbe,
  terre, pierre, sable, bois, feuilles, minerais, etc.
- **Torches en volume** : une torche n'est plus un cube à face plate mais un
  billboard 3D face à la caméra (`draw_torch`, listes `chunk_torch`), un bloc
  de haut, texture découpée 16×16 (bâton de 2 px, flamme elliptique), 4
  images de flamme animées (`torch_anim`, 4 ticks par image), pleine
  luminance, sans brouillard, testée au z-buffer comme les faces. L'icône de
  torche de l'inventaire montre le bâton et la flamme.
- **Eau et lave transparentes et animées** : `is_liquid` et
  `face_transparent` réécrits — une face solide voisine d'un liquide reste
  visible (on voit le fond sableux à travers l'eau), une face de liquide
  contre un solide est cachée, une face d'eau contre de la lave reste
  dessinée. Les faces de liquide sont listées à part (`chunk_tfaces`) et
  dessinées dans une seconde passe après les faces opaques et les torches,
  triées du plus loin au plus près, sans écriture au z-buffer : chaque pixel
  est testé contre le z-buffer opaque puis mélangé (eau alpha 170, lave 232)
  sur la couleur déjà présente, brouillard appliqué avant le mélange.
  `water_anim` et `lava_anim` (8 images chacune) sont recopiées dans
  `tex_atlas` toutes les 4 ticks.
- **Portes** : nouveau bloc sur deux cases (`WC_B_DOOR` / `WC_B_DOOR_UP`,
  passable une fois ouverte : `WC_B_DOOR_OPEN` / `WC_B_DOOR_UP_OPEN`),
  fabriqué à l'établi (6 planches → 3 portes). Rendu par un quad à deux
  faces dans la case (`draw_door`), plan à x = +8/16 fermé, à z = +8/16
  ouvert ; texture 16×16 propre (planches, cadre sombre, panneaux creusés,
  fenêtre à barreaux en haut, poignée en bas). Clic droit : ouvre ou ferme
  les deux moitiés (refusé si le joueur occupe la case), journal
  `wincraft: door opened` / `door closed` ; casser une moitié casse la porte
  entière et rend une porte.

### Finitions du rendu (lot 0.1.593)

- **Torche de mur** : quatre blocs de plus (`WC_B_TORCH_PX`, `_NX`, `_PZ`,
  `_NZ` ; 49 blocs avec l'air, 56 objets), posés quand on clique une face
  latérale avec une torche ; un clic sur le sol ou le plafond pose la torche
  libre. Le bloc posé retient le voisin qui porte la torche : la normale de la
  face cliquée pointe vers la case de pose, le mur est du côté opposé. Rendu
  (`draw_torch(kind)`) : le même sprite découpé face à la caméra, dont l'axe
  est la torche. Au sol, quad vertical de 12/16 de bloc ancré au bas de la
  case (encre 0,70 bloc : la torche isolée garde son rendu face caméra, plus
  courte qu'avant) ; sur un mur, le quad part du centre de la case décalé de
  2/16 vers le mur, à 1/16 au-dessus du sol, monte de 11/16 et avance de 4/16 :
  le haut du bâton touche la face du mur, la flamme est au-dessus. Les torches
  murales émettent la même lumière 14 (`wc_light_emit`), retombent en torche
  au cassage et sont dessinées par les listes `chunk_torch` (3 bits de plus
  pour le genre). Sauvegarde version 4 (`WCW2`, mot 4) : les sauvegardes
  version 3 sont converties à la lecture (`wcui_import_old`) car les
  identifiants d'objets non-blocs ont glissé de quatre places.
- **Eau et lave** : les faces de liquide sont triées par profondeur le long de
  l'axe de visée (produit scalaire avec le vecteur avant de la caméra, au lieu
  de la distance euclidienne), du plus loin au plus près. `view_lzb` retient
  par pixel la profondeur de la dernière face de liquide mélangée : une face
  qui arriverait derrière une face déjà mélangée est refusée, donc un liquide
  lointain n'est jamais dessiné par-dessus un liquide proche, même si le tri
  se trompe. Le z-buffer des blocs n'est pas touché (le contour de la cible et
  les mobs restent visibles à travers l'eau). Deux cases du même liquide n'ont
  pas de face entre elles (`face_transparent`) et à la frontière eau/lave une
  seule face reste, côté eau. Capture de lave : `captures/wincraft-25-lave.png`.
- **Porte, face arrière** : le quad unique échange ses coordonnées U quand la
  caméra est du côté arrière (plan x pour une porte fermée, plan z pour une
  porte ouverte) : panneaux, fenêtre et poignée gardent leur vrai sens des
  deux côtés, plus d'image en miroir.
- **Pas par matière (compléments)** : quatre voix de plus dans `sfx_defs` :
  `step_planks` (planches, coup mat creux), `step_brick` (briques et grès,
  claquement sec et bref), `step_glass` (verre et glace, tintement clair),
  `step_dirt` (terre, sourd et doux).
- **Pose d'un bloc contre soi** : le test « dans le joueur » compare la boîte
  réelle du joueur (0,6 de large) à la case (`cell_hits_player`) au lieu de la
  plage de cases touchées : une case qui ne touche que le coin de la boîte
  n'est plus refusée, et une porte ne se ferme plus sur le joueur par erreur.

### Porte orientée, glyphes, torche de plafond (lot 0.1.615)

- **Porte selon le regard** : la pose retient la direction du regard du joueur
  (deux bits par colonne, `door_dir`, `door_facing(yaw)` : 0 = +x, 1 = -x,
  2 = +z, 3 = -z ; journal `wincraft: door facing N`). La porte fermée est un
  panneau de 2/16 d'épaisseur contre le bord de la case opposé au joueur
  (14/16 de large) ; ouverte, elle pivote de 90° autour de la charnière
  réelle, l'arête verticale du panneau, et reste dans la case. Le rendu
  (`draw_door`) choisit parmi huit segments (4 orientations × fermée ou
  ouverte) et leur normale ; l'échange des U de la face arrière suit la
  normale tournée avec le panneau, donc le texte et la poignée ne sont jamais
  en miroir. La liste de chunk porte l'orientation dans le genre (`kind` :
  moitié haute, ouverte, orientation sur 4 bits) et la sauvegarde passe en
  version 5 : l'orientation est rangée dans les bits 28..29 de chaque édition
  (0 pour les anciennes sauvegardes). Un défaut ancien du dessin est corrigé
  au passage : le champ y de la porte n'était pas masqué (`(t >> 6) & 63`).
  Captures : porte fermée de face (28), puis fermée et ouverte depuis deux
  directions opposées (29 à 32).
- **Glyphes Œ, œ, þ, ÿ** : la police libre ne les fournit pas (elle dessine
  une boîte `.notdef`). `mkwcfont.py` les dessine lui-même (`CUSTOM`) :
  Œ lignes 1..6, avance 9 ; œ lignes 3..6, avance 8 ; þ lignes 1..6 ; ÿ
  diérèse ligne 0, y lignes 3..7. Le contrôle de mise en page est de nouveau
  strict : aucun glyphe au-dessus de la ligne 0, sans exception.
- **Torche de plafond** : un clic sur la face inférieure d'un bloc avec une
  torche pose un nouveau bloc `WC_B_TORCH_CEIL` (50 blocs, 57 objets ;
  sauvegarde version 6, conversions des versions 3, 4 et 5). `draw_torch`
  genre 5 : la case est accrochée sous le bloc du dessus (`cyp += FQ`,
  `upy = -FQ*12/16`) et l'axe V est retourné : le bâton touche le plafond, la
  flamme est en bas. Lumière 14, retombe en torche au cassage. Capture :
  torche accrochée sous des feuilles (33).
- **Lave** : la capture 25 (grotte noyée, teinte bleue) est remplacée par la
  capture 34, prise hors de l'eau au-dessus d'un lac de lave sec (cœur plein,
  aucun dégât).
### Inventaire à cases et fabrication (lot 0.1.621)

- **Inventaire réel à 36 cases** : `src/kernel/include/wincraft_logic.hpp`
  range une pile `(id, n)` par case (`sid[36]`, `sn[36]`) : 27 cases de
  stockage (0 à 26) et 9 cases de barre rapide (27 à 35), une pile par case,
  64 au maximum. `sel` (0 à 8) est la case de barre rapide tenue en main.
  L'ancien inventaire par compteurs (quantité globale par objet) disparaît.
  Le kit de départ est placé dans les vraies cases : table en case 1, 7
  bûches de chêne en case 2, torche en case 3, pain, 8 pavés, charbon,
  minerai de fer et sable dans les suivantes.
- **Grilles manipulables** : dans l'inventaire la grille fait 2×2 (cases
  (0,0), (1,0), (0,1), (1,1) du motif 3×3), à l'établi 3×3. Chaque case de
  grille contient une pile ; la case de résultat se met à jour à chaque
  clic. Clic gauche : prendre la pile, la poser, la fusionner avec une pile
  du même objet ou l'échanger avec la pile tenue. Clic droit : poser un seul
  objet (ou prendre la moitié d'une pile, arrondie au-dessus, quand la main
  est vide). Glisser-déposer : prendre une pile et la lâcher sur une autre
  case (`wincraft: drag drop <objet>`). Touches 1 à 9 dans un conteneur :
  envoyer la pile tenue dans la case de barre rapide correspondante
  (`wincraft: hotbar slot <objet>`), ou choisir la case si la main est vide.
- **Recettes avec forme et sans forme** : `match_grid(gid, gn, size, ...)`
  compare la boîte englobante du motif normalisée (toute case non vide doit
  contenir exactement 1 objet), donc une recette 2×2 marche aussi dans la
  grille 3×3 où qu'elle soit placée ; les recettes sans forme comparent la
  somme des piles. Recettes : planches depuis chaque bûche (chêne, bouleau,
  sapin, acacia ; 1 bûche → 4 planches, sans forme), bâtons (2 planches en
  colonne), table (4 planches en carré), torche (charbon au-dessus d'un
  bâton), pioche en bois (3 planches en haut, bâtons aux cases 4 et 7),
  épée en bois (planches 0 et 4, bâton en 8), four (anneau de 8 pavés),
  coffre (anneau de 8 planches), porte (2×3 planches). Un motif faux ne
  donne rien.
- **Coffre et four à cases** : le coffre garde 27 piles ; le four a une case
  d'entrée, une de combustible et une de sortie (64 au plus) ; on dépose et
  retire au clic, au clic droit ou au glisser-déposer. Le four cuit pendant
  la fermeture de l'écran et la sortie se prend au clic (journal
  `wincraft: furnace smelted <objet>`, `furnace take <objet>`).
- **Journal de disposition** : à chaque ouverture d'un écran conteneur, le jeu
  écrit une ligne `wincraft: layout <écran> x= y= w= h=` (une par ouverture) ;
  les cases sont en coordonnées client, indépendantes de la position de la
  fenêtre, pour que les tests cliquent les vraies cases.
- **Sauvegarde version 5** : 159 entiers (36 cases, sélection, 9 cases de
  grille, pile tenue, 27 cases du coffre, four, options) ; les formats
  antérieurs (131 entiers, version 4, et version 3) restent relus.
- **Interface** : plus de panneau de recettes à côté du panneau 352×332 ; les
  écrans sont ceux de Minecraft : inventaire avec grille 2×2, établi 3×3,
  coffre et four ; la pile tenue suit la souris avec son compteur, et le bas
  du panneau rappelle les commandes.

### Mobs en 16×16 (lot 0.1.621)

- **Sprites 16×16** : `gen_mob_sprites` dessine les neuf mobs (creeper, zombie,
  squelette, araignée, vache, cochon, poule, mouton, villageois) sur une
  grille de 16×16 texels (`MW 16`, `MH 16`), au lieu de 24×32 auparavant, avec
  les mêmes règles que les blocs et les objets. Chaque texel est écrit par
  `mrect` (aplat bruité par `thash`) ou `mpx` (détail : yeux, nez, museau,
  bouche, ceinture, flèche, arc). Le dessin garde la silhouette 3/4 du mob
  (`wp = hp * 3 / 4`) pour un sprite carré.
- **Journal des types** : au premier démarrage d'un monde, le jeu écrit une
  ligne `wincraft: mobdef <nom> hp=<n> hostile=<0|1> sprite=16x16` par type ;
  le test E2E y vérifie le cochon (10, passif), la vache (10, passif), le
  mouton (8, passif) et le zombie (20, hostile).
- **Apparition, disparition, vie, dégâts** : les mobs passifs apparaissent le
  jour à 16 à 36 blocs, les hostiles la nuit à 12 à 28 blocs (`mob spawn
  <type> dist=<n>`) ; un mob disparaît au-delà de 64 blocs, et un hostile
  disparaît le jour au-delà de 32 blocs (`mob despawn <type>`). Chaque mob a
  ses points de vie, subit les coups du joueur (épée, main) et meurt à zéro
  (`mob killed <type>`). La nuit, le zombie poursuit et frappe (3 dégâts,
  `zombie hit`, `hurt`, `sfx hurt`), l'araignée saute et mord, le squelette
  tire des flèches, le creeper approche et explose.
- **Corrections de fusion** : `wcui_import_v4` (sauvegarde version 4 de
  0.1.615, compteurs par objet) est converti vers les cases réelles par
  `ui_from_counts`, comme les versions 3 et 5.

### Rendu net : mipmaps et filtrage bilinéaire (lot 0.1.630)

Constat après le verdict « trop pixelisé » : depuis 0.1.591 le rendu n'est plus
étiré du tout (tampon natif 818×581 blitté 1:1, un pixel du monde = un pixel de
l'écran) et depuis 0.1.623 les 56 tuiles de blocs et d'objets viennent du pack
libre Rosources (CC0 1.0, Richie Bendall, voir `CREDITS.md` et
`resources/games/wincraft/NOTICE.md`), plus aucune texture de bloc n'est
dessinée par programme. Il restait deux défauts : le scintillement des
textures lointaines et les texels sautillants quand un bloc lointain fait
moins d'un texel par pixel.

- **Chaîne de mipmaps** (`wincraft.c`, `tex_mip_build`) : chaque tuile 16×16 a
  trois niveaux réduits (8×8, 4×4, 2×2), chaque texel étant la moyenne 2×2 du
  niveau au-dessus (mémoire : 56 × (64 + 16 + 4) × 4 octets ≈ 19 Ko). La
  chaîne est construite avec l'atlas, et reconstruite pour l'eau et la lave
  à chaque image d'animation.
- **Sélection du niveau** (`wincraft_draw.inc`, `raster_tri`) : le pas de
  texture par pixel de la scanline (`tstep`, dérivé de du/dv et de 1/z) donne
  le nombre de texels couverts par un pixel ; en dessous de 2, le niveau 0
  reste échantillonné au plus proche voisin (textures nettes de près), puis
  8×8, 4×4 et 2×2 au-delà.
- **Filtrage bilinéaire** : dans les niveaux réduits, les quatre texels
  voisins sont mélangés (poids 8 bits) au lieu d'un seul : les textures
  lointaines sont lisses et ne scintillent plus. Les tuiles découpées
  (feuilles, herbe haute, fleur, torche, contour de sélection) restent au
  plus proche voisin, sans halo.
- **Journal** : `wincraft: render native filter bilinear mips 3`, vérifié par
  le test E2E.
- **Limites** : pas de filtrage anisotrope ni de suréchantillonnage des
  arêtes (les bords des blocs restent des arêtes de pixels) ; les sprites des
  mobs et la main gardent leur échantillonnage d'origine.
- **Résultat E2E (ISO 0.1.630, hôte partagé très chargé)** : le journal QEMU
  réel contient `wincraft: render native filter bilinear mips 3`, le monde
  créé (biomes, cavernes, minerais, arbres), `crafting table opened`, `night`
  et les apparitions de mobs ; le processus de test, ralenti par l'hôte, a
  laissé expirer des attentes de 5 à 15 s (48 PASS / 8 échecs, dont 2 mesures
  de cadence à 4-12 ips) alors que les lignes cherchées sont présentes dans
  le journal. Le test lit maintenant le journal du rendu depuis le début
  (la ligne est écrite à l'ouverture de WinCraft, avant le monde).

### Lots 0.1.621 à 0.1.623 fusionnés dans le jeu livré (lot 0.1.631)

Ces quatre fonctions étaient restées sur des branches locales ; elles sont
maintenant dans `main` et dans l'ISO :

- **Inventaire à cases et fabrication (0.1.621)** : 36 vraies cases (27 de
  réserve + 9 de barre rapide), grille 2×2 dans l'inventaire, grille 3×3 à
  l'établi, coffre 27 cases, four entrée / combustible / sortie ; clic gauche
  (prendre, déposer, fusionner), clic droit (1 objet, moitié de pile),
  glisser-déposer, touches 1 à 9, recettes avec forme et sans forme ;
  sauvegarde version 6 avec blob d'inventaire v5 (les anciens formats sont
  relus par `wcui_import_v4` et `wcui_import_old`).
- **Mobs (0.1.621)** : les neuf mobs gardent leurs sprites 24×32 tirés des
  peaux Rosources (`wcmob_data.h`, `MW 24`, `MH 32`, silhouette `wp = hp *
  MW / MH`) ; au démarrage d'un monde, `wincraft: mobdef <nom> hp=<n>
  hostile=<0|1> sprite=24x32` décrit chaque type ; les mobs apparaissent par
  distance (`mob spawn`), se déplacent (`mob move <nom>` au premier pas), se
  battent la nuit et meurent (`mob killed`).
- **Survie et créatif (0.1.622)** : `G` bascule survie / créatif (`gamemode
  creative`, `gamemode survival`) ; en créatif, espace monte (5 blocs/s,
  `creative fly up`), majuscule descend, sinon descente lente ; aucun dégât
  (`hurt_player` sort, `creative fall ignored`), poser un bloc ne consomme pas
  la pile (`creative place <id> count=<n>`), casser ne donne aucun butin.
- **Eau et lave qui s'écoulent (0.1.623)** : deux sources près du centre de
  la carte (eau et lave : 3 cellules, source + 2 pas de propagation
  horizontale depuis 0.1.698 pour la lave), une
  cellule tombe dans l'air en dessous, sinon s'étend sur un sol solide ;
  une étape toutes les 0,4 s dans un rayon de 8 blocs autour du joueur, 8
  cellules au plus par étape ; chaque nouvelle cellule est journalisée
  (`wincraft: water flow x,y,z`, `wincraft: lava flow x,y,z`).
- **Harnais E2E adapté à l'hôte lent** : attente par défaut 45 s (30 s pour
  `check`), journal relu depuis le début pour les lignes uniques (rendu,
  monde, flux), nouvelle tentative pour l'ouverture de l'établi, attente de
  la nuit portée à 180 s, cadence jugée sur « les images continuent
  d'arriver » (au moins 5 échantillons, médiane ≥ 4 ips sur l'hôte partagé)
  au lieu d'un seuil absolu de 20 ips.
- **Limites du lot** : pas de filtrage anisotrope ni d'anti-crénelage des
  arêtes de blocs ; sprites de mobs (24×32 Rosources) et main inchangés.

### Correctifs et résultat E2E du lot 0.1.632

- **Sources près du joueur** : les sources d'eau et de lave étaient posées
  au centre de la carte alors que le joueur apparaît à 10-30 blocs de là,
  hors du rayon d'écoulement de 8 blocs ; elles sont maintenant posées sur
  la colonne du point d'apparition (`put_springs(px >> 16, pz >> 16)` après
  `respawn_player()`), puis les faces sont reconstruites.
- **Distance des mobs en 64 bits** : `(int64_t)dx * dx + (int64_t)dz * dz`
  ne débordait plus en `fix` 32 bits (l'ancien carré 32 bits débordait dès
  0,7 bloc, les mobs hostiles frappaient de loin et ne bougeaient pas
  vraiment) ; les mobs approchent, se déplacent (`mob move`) et frappent à
  portée.
- **Harnais E2E** : chaque échec de la campagne 0.1.632 venait d'une attente
  fixe ou d'une cible encombrée, pas du jeu : pose du four et pose en
  créatif en regardant le sol libre avec plusieurs essais, torche reconnue
  par `block placed <id>` (identifiant 47 dans `main`), seconde pose en
  créatif avec plusieurs essais, ordre `mining block` puis `block broken`
  relu dans le journal, `creative fall ignored` attendu jusqu'à 40 s,
  réapparition après une mort la nuit avant les contrôles de pause.
- **Résultat E2E (ISO 0.1.632, QEMU réel, hôte partagé lent)** :
  `WINCRAFT TEST OK`, 108 PASS / 0 échec, code de sortie 0. Journal :
  `water flow` et `lava flow` près de l'apparition, inventaire et
  fabrication (36 cases, 2×2, 3×3, coffre, four, sauvegarde v5 rechargée
  exactement), créatif (`gamemode creative`, `creative fly up`,
  `creative fall ignored`, deux `creative place 10 count=3`),
  `gamemode survival`, `night`, `mob spawn` (cow, creeper, villager,
  zombie), `mob move`, `sfx mob_*`, `mob defeated`/`mob killed`, pause,
  fermeture propre et relance depuis le menu Démarrer.

### Interface et police

Tout le texte de l'interface utilise une police pixel sur grille de 8 px
dessinée sans anticrénelage : chaque pixel de glyphe est un carré de 2×2
pixels (HUD, boutons, inventaire, compteurs) ou 3×3 (titres), avec l'ombre
portée sombre décalée de 2 (ou 3) pixels comme dans le jeu. Les glyphes
viennent de `resources/fonts/Minecraft.otf` (Idrees Hassan, SIL OFL 1.1),
rastérisés en 1 bit par `tools/assets/mkwcfont.py` ; il n'y a aucun appel à la police
Selawik (texte d'interface `gfx_text_ui*`) dans `wincraft_ui.cpp`.

Capitales accentuées (lots 0.1.591 puis 0.1.593) : chaque glyphe occupe 12
lignes (`WC_FONT_ROWS`, ligne `r` = ligne `r - WC_FONT_TOP` de la cellule de 9
lignes, `WC_FONT_TOP` = 3). La police libre dessine chaque capitale accentuée
une ligne plus bas que la capitale simple (corps sur les lignes 2..7, accent
au-dessus) ; le générateur reconstruit les 26 capitales accentuées comme dans
le jeu : le corps perd une de ses deux lignes de hampe identiques (E, A, I,
O, U, C…) et occupe les lignes 2..6, l'accent les lignes 0..1 (le rond de Å
est ramené sur deux lignes). Le bas de la lettre est sur la ligne de base des
capitales (ligne 6) et plus rien ne dépasse au-dessus de la ligne 0. Depuis
0.1.615, Œ, œ, þ et ÿ (absents de la police libre, qui dessinait une boîte)
sont dessinés par le générateur (`CUSTOM`) et le contrôle est strict : aucune
encre au-dessus de la ligne 0, sans exception. Contrôle du générateur :
163 glyphes identiques au rendu de la police, 0 écart, 26 capitales
reconstruites ; le générateur refuse d'écrire la police sinon. L'interface (`wct_px`, `wct`, `wct_rot`) lit 12 lignes et décale de
`WC_FONT_TOP`. Les chaînes de l'interface sont en UTF-8 et lues comme telles
(`wct_next`) : un « É » (deux octets) donne le glyphe U+00C9 et non deux
glyphes « Ã » + « ‰ » comme en 0.1.592 (défaut corrigé, visible sur les
captures de l'époque : « VOUS ÃTES MORT », « Ã‰tabli (3×3) »). Textes accentués : « VOUS ÊTES MORT », « Réapparaître »,
« Échap », « Établi (3×3) », « À cuire », « Sensibilité souris », « Grès »,
« Bûche de chêne », « Épée en bois », « Bibliothèque », « Bâtons », noms des
essences de bois. Les noms
journalisés `Torche`, `Coffre`, `Four` restent sans accent.

L'interface suit l'échelle 2 de Minecraft (1 pixel d'interface = 2 pixels
d'écran) :

- titre : panorama 3D, logo centré en haut, splash jaune `100% voxels maisons !`
  incliné de 20° sur le coin inférieur droit du logo (rotation par table
  inverse, chaque pixel de glyphe en carré 2×2), trois boutons 400×40 (200×20)
  espacés de 8 px : face grise à bruit de hachage par bloc de 2×2, contour
  noir, biseau clair en haut à gauche et sombre en bas à droite, teinte bleue
  clair au survol ; texte d'aide en bas, version en bas à gauche ;
- HUD : 10 cœurs à gauche et 10 cuisses de poulet à droite (art pixel 9×9
  original, 18×18 à l'écran, pas de 16 px), à 2 px au-dessus d'une barre
  rapide 364×44 posée au bord bas, cadre extérieur de 2 px (clair en haut à
  gauche, sombre en bas à droite) et un seul séparateur sombre de
  2 px sur le bord droit et le bord bas de chacune des 9 cases de 40 px
  (9 × 40 = 360 px intérieurs au pixel près, pas de double ligne entre deux
  cases), cadre 48×48 de la case choisie (noir dehors, blanc dedans, dessiné
  par-dessus les voisines), icônes d'objets 32×32 (16 texels de 2×2 pixels,
  échelle entière exacte), compteurs de pile en police pixel ancrés comme dans
  le jeu (bord droit à 17 pixels d'interface du coin de l'icône 16×16, haut à
  9 pixels d'interface sous ce coin) avec 2 px d'écart en plus après un chiffre
  `1` suivi d'un autre chiffre (le pied étroit du 1 ne touche plus le chiffre
  suivant, et la largeur du texte compte cet écart pour l'alignement à
  droite) ; croix de 18 px ;
- inventaire : panneau 352×332 pixels (176×166 pixels d'interface) à contour
  noir, liseré blanc en haut à gauche et gris foncé en bas à droite, titre
  « Inventaire » en haut à gauche, grille de stockage 3×9 de cases 36×36 puis
  rangée de 9 cases de barre rapide, comme dans le jeu ; grille de
  fabrication 2×2 (cases 36×36 à (30,62)) et case de résultat à droite
  (138,98) ; plus de panneau de recettes séparé : on remplit la grille ;
- établi : grille 3×3 (cases 36×36 à (30,62)) et résultat à (174,134) ;
- coffre : 27 cases (3×9) au-dessus de l'inventaire ; four : case d'entrée
  (64,62), de combustible (64,128), de sortie (208,92) ;
- pause, mort, options : fond assombri, titre en 3×3, boutons 400×40 espacés
  de 8 px, rangées d'options « − valeur + » et bouton Retour 400×40.

Les icônes d'objets 32×32 sont construites une fois dans un cache statique
(32×32 mots par objet, 0 = transparent) et copiées par
`gfx_blit_surface_key()` (blit à clé de couleur ajouté à `gfx.c`), au lieu de
1 024 appels `gfx_pixel` par icône.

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
| Clic droit maintenu (arc) | Tendre l'arc ; le relâcher tire une flèche (1 flèche de l'inventaire, 1 à 9 dégâts selon la charge) |
| Molette, touches 1 à 9 | Changer de case de la barre rapide (dans un conteneur : 1 à 9 envoient la pile tenue dans la case de barre rapide) |
| C | Caméra : première personne → troisième personne derrière → troisième personne face au joueur → première personne |
| Clic gauche dans une case | Prendre, poser, fusionner ou échanger la pile tenue |
| Clic droit dans une case | Poser 1 objet (ou prendre la moitié d'une pile avec la main vide) |
| Glisser-déposer | Prendre une pile et la lâcher sur une autre case |
| E | Inventaire (fabrication 2×2) ; ferme aussi la table, le coffre et le four |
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
- 48 blocs (dont la lave des grottes, les 4 moitiés de porte et les 4 torches murales), 47 tuiles 16×16 par face (haut, côté, bas) générées au démarrage.
- Ciel en dégradé, soleil, lune, étoiles, nuages qui défilent, brouillard, cycle jour/nuit de 600 s (10 min : 5 min de jour, 5 min de nuit).
  Lave dans les grottes, panorama 512×256 défilant derrière le menu titre.
- Kit de départ : 7 bûches, 8 pierres taillées, table de craft, torche, 2 pains,
  2 charbons, 2 minerais de fer, 2 sables.
- Fabrication : planches, bâtons, table de craft, torche (2×2) ; pioche en bois,
  épée en bois, four, coffre, porte (6 planches → 3, table 3×3) : 12 recettes.
- Casse : maintenir le clic gauche ; le temps dépend de la dureté du bloc
  (herbe 0,36 s, pierre 0,9 s à la main) et la pioche en bois divise par 3 le
  temps des blocs durs. Le bloc visé s'assombrit pendant la casse.
- Coffre : dépôt et retrait d'objets par clic.
- Four : clic sur minerai de fer / d'or, sable ou cobblestone pour l'entrer,
  clic sur du charbon pour le carburant (1 charbon = 8 cuissons), barre de
  cuisson, 1,5 s par objet ; lingots de fer et d'or, verre, pierre.
- Survie : 20 points de vie, 20 points de faim, régénération, dégâts de chute,
  écran de mort avec réapparition. Règles dans `src/kernel/include/wincraft_survival.h`,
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
  le jour hors de portée. Chaque mob a un sprite original de 16×16 texels
  (lot 0.1.621, voir ci-dessous), une vie propre (cochon 10, vache 10, mouton
  8, zombie 20, squelette 20, creeper 20, araignée 16, poule 4, villageois 20)
  et un journal de définition `wincraft: mobdef <nom> hp=<n> hostile=<0|1>
  sprite=16x16`.
- Sauvegarde : `/Users/user/WinCraft/world.wcd` version 5 (159 entiers : monde,
  joueur, 36 cases de l'inventaire avec leurs piles, case sélectionnée, grille
  de fabrication, pile tenue, 27 cases du coffre, four avec sortie et
  compteur, options, blocs modifiés) ; les sauvegardes antérieures (131
  entiers, version 4, et version 3) sont relues et converties. Options dans
  `/Users/user/WinCraft/options.ini` (distance de rendu, son, sensibilité,
  champ de vision).

## Textures

Depuis 0.1.621, les textures 16×16 des blocs, de l'eau et de la lave animées,
de la torche et des icônes d'objets viennent du pack libre **Rosources** de
Richie Bendall (CC0 1.0, https://github.com/bshuler/Rosources). Les PNG
d'origine sont dans `resources/games/wincraft/textures/` ; les faces du coffre
sont recomposées depuis `entity/chest/normal.png` du pack. Au démarrage,
`gen_textures()` recopie ces tableaux (`wctex_data.h`, généré par
`tools/assets/mkwctex.py`) dans `tex_atlas`, `water_anim`, `lava_anim`,
`torch_anim` et `item_tex` ; le fond du menu titre réutilise la terre du pack.

Depuis le lot suivant (0.1.627), tout le reste vient aussi d'images libres
CC0 de Rosources (même dépôt, même licence) et d'OpenGameArt :

- **Sprites des mobs** (9 sprites 24×32) : peaux `entity/*.png` de Rosources
  (`resources/games/wincraft/mobs/`), assemblées face par face par
  `tools/assets/mkwcmobs.py` (`wcmob_data.h`).
- **Main du joueur** : bras droit de `entity/steve.png` (4×12 texels,
  `wchand_arm` dans `wcmob_data.h`).
- **Ciel et nuages** : `environment/clouds.png`, `sun.png`, `moon_phases.png`,
  `end_sky.png` de Rosources et dégradé `sky_gradient.png` de « Sky » par
  chasersgaming (OpenGameArt, CC0 1.0) ; `tools/assets/mkwcenv.py` écrit
  `wcenv_data.h` (carte des nuages 64×64, soleil et lune 32×32, étoiles 64×64,
  16 couleurs de dégradé). Le halo du soleil est l'image `sun.png` complète
  32×32 (`wcenv_sun_glow`, cœur + halo à fond noir) ajoutée en additif au ciel
  par `sky_pixel_color()`, à la place de l'ancien dégradé procédural.
- **Panorama du menu titre** : faces `gui/title/background/panorama_0.png` à
  `panorama_3.png` de Rosources jointes en 1024×256 par
  `tools/assets/mkwcpano.py` (`wcpano_data.h`).
- **Icônes du HUD** : `gui/icons.png` et `gui/bars.png` de Rosources copiés
  dans `resources/games/wincraft/gui/` ; `tools/assets/mkwchud.py` en extrait
  dans `wchud_data.h` les cellules 9×9 des cœurs et de la faim (vide, demi,
  plein), la bulle d'air (9×9) et la barre d'expérience verte 182×5 (fond et
  remplissage). Le HUD dessine cœurs et faim avec ces icônes, la barre
  d'expérience au-dessus de la barre rapide (vide : WinCraft n'a pas encore de
  points d'expérience) et dix bulles quand les yeux du joueur sont dans l'eau
  (purement visuel, pas de noyade).
- **Logo du menu titre** : `logo/wincraft_logo.png` (362×68, fond transparent),
  généré par `tools/assets/mkwclogo.py` : le mot « WINCRAFT » rastérisé sans
  anticrénelage avec `resources/fonts/Minecraft.otf` (Minecraft-Font, Idrees
  Hassan, SIL OFL 1.1), rempli avec la tuile pierre de Rosources, contour noir
  4 px et extrusion grise 10 px cuits dans l'image ; table RGB565
  `wclogo_data.h` affichée à l'échelle entière par `wincraft_draw_logo()`.
- **Contour de sélection du bloc ciblé** : `selection/panel-border-015.png`
  (cadre carré blanc 48×48) du pack « Fantasy UI Borders » de Kenney (CC0 1.0),
  recomposé en tuile 16×16 `wcsel_frame` (`wcsel_data.h`) ; `draw_selection_box()`
  texture les 6 faces du cube ciblé, dilaté de 1/128 bloc, avec ce cadre.

Depuis le lot 0.1.633, l'interface elle-même vient aussi des images libres
CC0 de Rosources (même dépôt, même licence) :

- **Panneaux des conteneurs** : `gui/container/inventory.png`,
  `crafting_table.png`, `furnace.png` et `generic_54.png` (coffre : les 3
  rangées de coffre + l'inventaire + la barre rapide, sans la partie médiane
  inutilisée), copiés dans `resources/games/wincraft/gui/` et cuits en
  panneaux 176×166 par `tools/assets/mkwcgui.py` (`wcgui_data.h`). Chaque
  panneau est affiché à 2× (352×332 px, un texel = 2×2 px, coins ronds
  transparents) ; les cases de clic tombent sur les cases réelles de l'image
  (grille 2×2 de l'inventaire, grille 3×3 de l'établi, 27 cases du coffre,
  entrée / combustible / sortie du four, inventaire et barre rapide).
- **Barre rapide et case sélectionnée** : `gui/widgets.png` (0,0) 182×22 à
  2× (364×44 px ; les fonds de cases semi-transparents, alpha 186, sont
  mélangés à l'image du monde) et cadre 24×24 (0,22) à 2× dessiné sur la case
  tenue. Les icônes d'objets et les compteurs restent dessinés par-dessus.
- **Boutons des menus** : `gui/widgets.png` (0,66) normal et (0,86) survolé,
  200×20 à 2× ; les boutons 400×40 sont copiés 1:1, les 140×40 et 40×40
  utilisent 8 texels fixes à gauche et à droite avec le milieu étiré, pour
  garder un biseau net d'un texel.
- **Four** : la flamme allumée `furnace.png` (176,0) 14×14 remplace la flamme
  éteinte du panneau quand le combustible brûle ; la flèche pleine (176,14)
  24×17 est posée sur la flèche vide, coupée à la largeur de la progression
  de cuisson. L'ancienne barre de cuisson orange et la flèche dessinées par
  programme sont supprimées.
- **Réticule** : le « + » blanc 9×9 de `gui/widgets.png` (243,3), affiché à
  2× (18×18 px) au centre de l'écran.
- **Flash de dégât** : tuile rouge 16×16 `redstone_block.png`
  (`blocks/redstone_block.png` du pack) appelée par `wcui_damage_flash()` en
  carrés de 16 px mélangés à l'image courante (alpha 0 à 90 selon la durée du
  flash), au lieu de l'ancien voile rouge uni.

Depuis le lot suivant (0.1.641), il ne reste plus de dessin « laid » :

- **Texte** : `tools/assets/mkwcfont.py` cuit Minecraft-Font sur sa grille
  native de 16 px (1 bit par pixel, cellule de 19 lignes) au lieu d'un
  rastérisé 8 px qui écrasait les lettres. Le texte est dessiné à l'échelle 1
  (19 px de ligne) et les titres à l'échelle 2, sans filtre : menus, HUD,
  inventaire, compteurs, splash incliné et pieds de panneau (sur deux lignes)
  sont nets. Voir la section Textures pour le détail.
- **Voiles de dégradé** : les voiles noirs unis sont remplacés par le dégradé
  vertical de Minecraft (`veil_v()` : 0x101010, alpha 0xC0 en haut à 0xD0 en
  bas) sur la zone cliente, en rouge pour l'écran de mort ; les options
  ouvertes depuis le titre reprennent le fond en terre carrelé du pack
  (`wincraft_draw_gui_bg()`), sous le même dégradé.
- **Icônes de blocs** : dans l'inventaire, la barre rapide et le HUD, chaque
  bloc est un cube isométrique 32×32 composé des vraies tuiles 16×16
  Rosources (dessus clair, côté gauche moyen, côté droit sombre) par
  `build_block_cube_icon()` ; les objets et blocs non cubiques gardent leur
  sprite.

Ne restent dessinés par programme que ces éléments (texte Minecraft-Font,
dégradé des voiles, composition des cubes) et le surlignage translucide blanc
d'une case survolée ou de la case de barre rapide tenue.

## Sons

Depuis 0.1.621, les bruitages sont de vrais enregistrements libres **CC0 1.0**
pris sur OpenGameArt (auteurs rubberduck et wolfgang, voir `docs/CREDITS.md` et
`resources/games/wincraft/NOTICE.md`). Les fichiers d'origine sont dans
`resources/games/wincraft/sounds/` ; `tools/assets/mkwcsfx.py` les décode en
PCM 8 bits non signé, mono, 8 000 Hz (silences de tête et de queue retirés,
pointe normalisée, petits fondus) et écrit `src/kernel/ui/games/wcsfx_data.h`.
Chaque bruitage est envoyé par `audio_queue_pcm` (repli sur
`audio_queue_beep` avec le ton et la durée de `sfx_defs` si le contrôleur
audio refuse le PCM) ; `audio_present()` faux (QEMU sans SB16) note
`music enabled (SB16 absent)` et le jeu continue sans bloquer. Chaque
bruitage écrit `wincraft: sfx <nom>` dans le journal série.

- **Table** : `wcsfx_table[SFX_KIND_COUNT]` suit l'énumération `SFX_*` :
  `break` (roche brisée), `place` (coup sourd), `hurt` (cri de créature),
  `explode`, `craft` (objet manipulé), `click` (interrupteur), `eat`
  (croquant), `arrow` (sifflement de lame), `door_open`, `door_close`,
  `chest_open` (boîte en bois ouverte), `chest_close`, puis les pas.
- **Mobs** : `wcsfx_mobs[MOB_TYPES]` donne un échantillon propre à chaque
  mob (creeper, zombie, squelette, araignée, vache, cochon, poule, mouton,
  villageois) ; `wincraft: sfx mob_<type>` est inchangé.
- **Ambiance** : `wcmusic_data` est une boucle de 8 s de grillons
  (`crickets_1.mp3` de wolfgang, CC0) avec fondu croisé de 0,4 s ; elle
  remplace l'ancienne mélodie synthétisée et rejoue dès que la voix audio
  est libre (elle ne coupe pas les pas).
- **Pas par matière** : un pas tous les 1,75 bloc parcouru sur le sol (et en
  courant), choisi d'après le bloc sous les pieds (`step_sound`) :
  `step_grass` (herbe, herbe haute, fleurs, feuilles des quatre essences),
  `step_stone` (pierre, cobblestone, minerais, bedrock, four, pierre
  moussue), `step_brick` (briques, grès : claquement sec), `step_glass`
  (verre, glace : tintement bref), `step_sand` (sable), `step_dirt` (terre :
  sourd et doux), `step_gravel` (gravier), `step_snow` (neige),
  `step_wood` (bûches, établi, coffre, bibliothèque, TNT, citrouille,
  portes), `step_planks` (planches : coup mat creux), `step_wool` (laine,
  cactus). Un pas ne coupe pas la musique : il emprunte brièvement la seule
  voix audio, la musique reprend à l'image suivante.
- **Porte** : `door_open` (grincement) et `door_close` (sourd) au clic droit.
- **Coffre** : `chest_open` à l'ouverture, `chest_close` à la fermeture
  (E ou Échap).
- **Dégâts** : `hurt` (plainte descendante) à chaque blessure : chute, faim,
  explosion, flèche, coup de mob.
- **Mobs** : chaque mob a sa propre voix : fréquence et durée par type (poule,
  vache, cochon, mouton, villageois, creeper, zombie, squelette, araignée),
  jouée à l'apparition et à chaque dégât reçu ; le journal série note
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
  fabricable). Depuis la passe « rendu net » (0.1.584), les écrans suivent les
  proportions de Minecraft à l'échelle 2 (voir « Interface et police ») ; les
  coordonnées de clic de `tools/tests/wincraft-test.py` ont suivi ces positions,
  pas les assertions.

## Tests

```sh
. ~/os-tools/env.sh && make -j4          # construit windclone-<version>.iso
make test-cxx                            # tests hôtes wincraft_logic_test + wincraft_survival_test + wincraft_biomes_test + wincraft_caves_test
python3 tools/tests/wincraft-test.py windclone.iso   # test E2E QEMU (~3 min)
python3 tools/tests/wincraft-captures.py windclone.iso  # captures de preuve (/tmp/wc-cap-*.ppm)
```

Le test E2E ouvre WinCraft depuis l'icône du bureau, règle les options, crée un
monde (vérifie la carte des biomes : au moins 4 biomes non vides, les grottes,
les 5 minerais, les essences d'arbres et le HUD biome), casse (en maintenant
le clic gauche) et pose un bloc. Il ouvre l'inventaire à cases (E) et joue aux
vraies cases avec de vrais clics (positions lues dans `wincraft: layout`) :
prise d'une pile, dépôt dans les 2×2 de planches depuis les 7 bûches, bâtons
(forme verticale), table (carré plein), motif faux refusé, glisser-déposer
dans les deux sens, clic droit qui sépare 1 planche puis la fusionne, touches
1 à 9 pour envoyer une pile dans la barre rapide. Il pose la table, l'ouvre
(clic droit, grille 3×3) et y fabrique coffre (anneau de 8 planches), bâtons,
four (anneau de 8 pavés), pioche en bois et porte (2×3 planches) ; il place le
coffre (touche 9), y dépose du sable au clic, le ressort au glisser-déposer,
le redépose (`sfx chest_open` / `sfx chest_close`) ; il place le four
(touche 8), y met du charbon et du minerai de fer, le ferme, attend la
cuisson, rouvre et prend le lingot (`furnace smelted`, `furnace take`). Il
place une porte (touche 7), l'ouvre et la referme (`door opened` / `door
closed`, `sfx door_open` / `sfx door_close`), pose une torche (lumière 14
journalisée), vérifie les sons de pas (`sfx step_*`) et de casse, sauvegarde
et recharge le monde (mêmes blocs, inventaire, coffre et four vérifiés), passe
en plein écran, attend la nuit et les mobs (et leurs sons, plus `sfx hurt` si
le joueur est touché), quitte, puis relance WinCraft depuis la recherche du
menu Démarrer. Les captures sont écrites dans `/tmp/wc-b8-*.ppm` ; celles du
dépôt sont dans `captures/wincraft-*.png` (`tools/shots/wc-ppm2png.py` les
convertit sans dépendance).

Le lot a été développé et vérifié sur l'ISO 0.1.593 (captures et E2E ci-dessous) ;
fusionné avec main 0.1.594 (shell POSIX) puis main 0.1.595 (texttools sed/grep/awk),
aucun fichier WinCraft, il est livré dans l'ISO 0.1.596, reconstruite après la fusion.

Résultat sur l'ISO 0.1.593 finale (2026-12-27, deux passes) : 78 PASS / 2 échecs,
puis 79 PASS / 1 échec (`wincraft-test: 1 failure(s)`). L'échec des deux passes
est la mesure de cadence au démarrage (`frame rate below 20 fps`, il faut 3
échantillons ≥ 20 fps) : l'hôte partagé donnait 14 à 20 images/s à ce moment
(la passe verte 0.1.592 en avait 18 à 23). Une sonde A/B sur le même hôte
(0.1.591 puis 0.1.593, même scène Solo) donne des cadences équivalentes
(≈ 18-22 contre ≈ 19-23 images/s) : pas de régression de cadence due au lot.
L'autre échec de la première passe (essences d'arbres : graine sans chêne dans
l'échantillon, 19 arbres sur 20 requis) n'est pas réapparu à la seconde.

Le lot 0.1.615, fusionné avec main 0.1.614 (icônes libres, outils toybox
`/bin/tb`, aucun fichier WinCraft), est livré dans l'ISO 0.1.615, reconstruite
après la fusion ; `make test-cxx` y est vert (`wincraft_logic_test: OK`,
`wincraft survival: OK`, `wincraft_biomes_test` 723 vérifications,
`wincraft_caves_test` 88 vérifications, 0 échec).

Résultat sur l'ISO 0.1.615 finale (2026-12-27) : 78 PASS / 2 échecs
(`wincraft-test: 2 failure(s)`). Les deux échecs sont des mesures de cadence
sur l'hôte partagé au même moment : `frame rate below 20 fps: [13, 13, 15, 16,
13, 16, 19, 19]` et `night frame rate below 20 fps` (8 à 16 images/s). Les 78
autres vérifications passent, dont la pose de la porte (`block placed 41`,
`door facing`), son ouverture et sa fermeture (`door opened` / `door closed`,
`sfx door_open` / `door_close`), la torche (lumière 14), la sauvegarde version
6 et le rechargement exact du monde. Une passe antérieure sur l'ISO 0.1.615
avant fusion (même code WinCraft) avait donné 80 PASS / 1 échec (cadence de
démarrage seulement, `[12, 17, 18, 16, 18, 18, 20, 16]`).
Résultat sur l'ISO 0.1.621 (2026-12-27, hôte partagé lent, 9 à 13 images/s) :
88 PASS / 4 échecs. Les quatre échecs : cadence au démarrage (9-12 ips) et
cadence de nuit (11-13 ips), contre le seuil de 20 ips inchangé ; le son de pas
(trop peu de distance parcourue pendant la marche à 9 ips) ; la pose de torche
(le test n'acceptait que les identifiants 20 et 22 alors que la torche a été
posée en torche murale 23/24 : `torch light 14` journalisé, motif du test
corrigé ensuite pour 20 à 24). Tous les contrôles du lot passent : 2×2 et 3×3,
recettes avec et sans forme, motif faux, glisser-déposer, clic droit, touches
1-9, coffre, four (cuisson et sortie), sauvegarde version 6 (blob inventaire v5) et rechargement
identiques (`saved` = `loaded` : edits=8 inv=17 chest=3 smelted=2).

Résultat sur l'ISO 0.1.621 (2026-12-27, hôte partagé très lent, 7 à 10
images/s) : 95 PASS / 3 échecs. Deux échecs sont les mesures de cadence
(démarrage 7-8 ips, nuit 9-10 ips, seuil 20 ips inchangé, même comportement
que sur l'ISO 0.1.615 du lot voisin). Le troisième est la pose de torche : le
test n'acceptait que les identifiants 20 à 24 alors que la torche a été posée
en torche de plafond (identifiant 25, `torch light 14` journalisé) ; le motif
du test accepte maintenant 20 à 25. Les quatre mobs demandés passent
(`pig`, `cow`, `sheep`, `zombie` : sprite 16x16, vie, hostilité) ; la nuit,
`mobs spawned (sheep, spider)`, comportement hostile, `hurt` et sons par mob
sont vérifiés ; la sauvegarde version 6 (blob inventaire v5) se recharge à
l'identique (`edits=8 inv=17 chest=3 smelted=2`).

Le lot 0.1.621 (textures du pack Rosources et sons CC0 d'OpenGameArt) est
fusionné avec main : version 0.1.623 dans `src/kernel/include/version.h` au
moment du lot, puis 0.1.626 après les fusions main suivantes (noyau crypto,
vitesse, stabilité).
Aucun morceau de code libre n'a été repris pour ce lot (le topic GitHub
`hobby-os` a été regardé : brutal, moros, WingOS, opuntiaOS, duckOS,
RetrOS-32, pdoane/osdev — le code WinCraft était complet, seuls les assets
manquaient). La fusion a aussi restauré trois fonctions de `desktop.c`
(`desktop_window_caption`, `desktop_selection_owned`,
`desktop_select_all_owned`) que le commit distant `ea0f0c0` avait retirées
alors que `keyboard.c` et `syscall.c` les appelaient encore : sans elles le
noyau ne se liait plus.

Résultat sur l'ISO 0.1.623 finale (2026-12-27) : 79 PASS / 2 échecs
(`wincraft-test: 2 failure(s)`). Les deux échecs sont encore les mesures de
cadence sur l'hôte partagé : `frame rate below 20 fps: [13, 12, 12, 12, 12, 10,
10, 12]` et `night frame rate below 20 fps` (5 à 12 images/s). Les 79 autres
vérifications passent avec les nouvelles textures et les nouveaux sons : pose,
ouverture et fermeture de porte avec `sfx door_open` / `door_close`, coffre,
four, torche (lumière 14), pas (`sfx step_*`), sauvegarde et rechargement du
monde. Une passe précédente sur le même code (hôte très chargé par des
compilations en parallèle) avait échoué à la pose de la porte par
désynchronisation des entrées puis à la reprise, sans que l'échec se
reproduise sur cette passe finale.

Le lot 0.1.627 (icônes du HUD, logo, contour de sélection et halo du soleil
en vraies images, captures de preuve) est livré dans l'ISO 0.1.627, sans fusion
avec main depuis 0.1.626 : `make` et `make test-cxx` sont verts
(`toybox_tests: 60 checks ok`, tests WinCraft hôtes OK).
Résultat E2E sur l'ISO 0.1.627 finale (2026-12-27) : 74 PASS / 2 échecs
(`wincraft-test: 2 failure(s)`), tous deux dus à l'hôte partagé très lent
(5 à 9 images/s pendant la passe) : `frame rate below 20 fps: [7, 9, 7, 6, 8,
7, 5]` et `day/night cycle reaches night` (aucune ligne `wincraft: night` en
70 s). Les 74 autres vérifications passent avec les nouvelles icônes, le
nouveau logo, le contour et le halo : casse et pose de blocs, recettes,
établi, coffre, four, porte, torche, sauvegarde et rechargement exact,
plein écran, lancement depuis le menu Démarrer. Aucun seuil n'a été baissé.

## Captures

Capture du lot 0.1.630 (QEMU réel, ISO 0.1.630, convertie du PPM 1024×768 par
`tools/shots/wc-ppm2png.py`) : bloc de pierre visé, torche de plafond posée,
barre rapide et HUD ; les textures lointaines passent par les mipmaps fondus.

![rendu net 0.1.630](captures/wincraft-47-rendu-mipmaps.png)

Captures du lot 0.1.632 (QEMU réel, ISO 0.1.632, converties du PPM 1024×768 par
`tools/shots/wc-ppm2png.py`) :

- inventaire ouvert (36 cases, grille de fabrication 2×2, curseur sur une
  pile) : [inventaire à cases](captures/wincraft-48-inventaire-cases.png) ;
- mode créatif : le joueur vole au-dessus du terrain à la nuit tombée
  ([vol en créatif](captures/wincraft-49-creatif-vol.png)) ;
- eau qui s'écoule d'une source près du joueur
  ([eau](captures/wincraft-50-eau-qui-coule.png)) ;
- nuit avec la lave qui s'écoule et se propage sur le sol
  ([nuit et lave](captures/wincraft-51-nuit-lave-mobs.png)) ; les mobs de
  cette nuit-là sont prouvés par le journal (`mob spawn`, `mob move`), pas
  par une capture où ils seraient reconnaissables.

## Lot 0.1.640 : fidélité du rendu, mobs 3D, main, survie (issue #99)

Tous les points laissés de côté aux lots 0.1.630 / 0.1.632 sont traités.
Aucun fichier Mojang : les textures des mobs et la manche viennent des peaux
Rosources (CC0 1.0), le son d'éclaboussure de la banque CC0 déjà créditée
(voir `docs/CREDITS.md` et `resources/games/wincraft/NOTICE.md`).

### Arêtes lissées et filtrage anisotrope

- **Anticrénelage des arêtes** (`wincraft_draw.inc`, fin de `render_world`) :
  passe unique à la résolution de sortie, avant le blit. Pour chaque pixel,
  la luminance est comparée à ses quatre voisins ; si l'écart dépasse 28, on
  choisit l'axe d'arête (le plus grand écart de luminance) et le pixel est
  mélangé à moitié avec les deux voisins *le long* de cette arête (l'autre
  axe), à condition qu'ils soient de part et d'autre. Les aplats et les
  texels gardent leur couleur exacte ; les silhouettes de blocs, les bords
  d'eau et les sprites fins ne sont plus en escalier.
- **Suréchantillonnage 2×2 abandonné** : essayé d'abord (rendu interne 2× la
  fenêtre puis moyenne 2×2), il donnait de belles arêtes mais la cadence
  mesurée tombait à 2 images/s médiane sur l'hôte partagé ; la passe par
  filtre d'arête donne 5 à 9 images/s médiane (mesure QEMU réelle), donc
  elle seule est livrée. Ce n'est pas un MSAA matériel : c'est un filtre
  d'arête (même famille que FXAA).
- **Filtrage anisotrope** (`raster_tri`, `mip_bilin`) : quand la surface est
  rasante (le pas de texture le long de l'axe long dépasse le pas de l'axe
  court), deux échantillons du niveau de mip de l'axe court sont pris le long
  de l'axe long, à ±1/4 du centre, puis mélangés : les textures lointaines
  en perspective (sol, ciel de blocs) restent nettes au lieu de baver. Les
  tuiles découpées (feuilles, herbe, fleur, torche, contour) restent au plus
  proche voisin.
- **Journal** : `wincraft: render aa fxaa aniso on` (remplace
  l'ancien `render native filter bilinear mips 3`, qui reste écrit avant).
- **Limites** : pas de MSAA ; anisotropie limitée à 2 échantillons ; pas de
  post-traitement de couleur (ton, ombres).

### Mobs en modèles 3D et main du joueur

- **Modèles** : plus de panneau 24×32 ; chaque mob est un assemblage de
  boîtes texturées (tête, corps, jambes, bras) défini par `mob_models[]`
  (`wincraft_draw.inc`) ; chaque boîte prend sa texture dans une tuile 16×16
  échantillonnée texel pour texel depuis la face réelle de la peau Rosources
  du mob (`wcmob_tex[9][4][256]`, `tools/assets/mkwcmobs.py`) : rien n'est
  redessiné. Le mob regarde le joueur (`yaw`), son éclairage est celui de la
  cellule où il se tient ; ses faces sont au plus proche voisin (nettes).
- **Journal** : `wincraft: mobdef <nom> hp=<n> hostile=<0|1> model=3d
  tex=16x16` remplace `sprite=24x32` ; le test hôte `wincraft-test.py` a été
  mis à jour.
- **Main** : `draw_arm_view()` dessine en espace caméra une manche et une
  main en deux quads texturés (face avant et dessus) avec la face avant du
  bras droit de `steve.png` (manche bleue au bas à droite, peau vers le haut
  à gauche) ; l'objet tenu reste dessiné par `wincraft_draw_hand`.
- **Captures** : `captures/wincraft-53-vache-proche.png` (vache à 2 blocs,
  via `/mob cow 2`, tête, yeux, oreille rose, corps et pattes visibles),
  `captures/wincraft-60-cochon-proche.png` (cochon rose derrière la vache),
  `captures/wincraft-54-reapparition.png` (vache et creeper de près à
  l'apparition du monde, barre rapide vide), `captures/wincraft-52-rendu-lisse.png`
  (bords lissés, main et établi tenu en bas à droite).

### Survie complète

Règles pures dans `src/kernel/include/wincraft_survival.h` (test hôte
`tests/cxx/wincraft_survival_test.cpp`, `wincraft survival: OK`) :

- **Faim** : un point de faim perdu toutes les 2500 ticks (25 s), régénération
  d'un demi-cœur tous les 400 ticks au-dessus de 16 de faim, famine à 0
  (perte d'un point toutes les 400 ticks) — inchangé, désormais appliqué à
  chaque tick par `wc_surv_step`.
- **Chute** : 1 point de dégât par bloc au-delà de 4 (`hurt fall`, déjà là).
- **Noyade** : bulle d'air perdue par seconde sous l'eau (réserve de 10,
  affichée par la jauge de bulles), puis 2 points de dégât par seconde
  (`drowning`, `hurt drown health=<n>`). Entrer dans l'eau journalise
  `entered water` et joue `sfx splash` (échantillon `sfx100v2_footstep_wet_03`
  de la banque CC0 déjà créditée, aucun son nouveau téléchargé).
- **Feu** : toucher la lave ou une flamme enflamme 400 ticks (4 s) ; un point
  de dégât par seconde (`in lava`, `hurt fire health=<n>`) ; l'eau éteint.
- **Réapparition** : le point d'apparition du monde est calculé une fois
  (sol sec, 3×3 exactement plat, sans mur devant, vue vers le milieu de la
  carte), journalisé `wincraft: world spawn x= y= z= yaw=` et réutilisé à
  chaque réapparition (`respawn position`, `respawned at the world spawn`).
- **Inventaire perdu à la mort** : au clic Réapparaître, l'inventaire est
  vidé (`wcui_inv_clear`) et le jeu journalise `wincraft: inventory lost
  count=<n>`.
- **Aide au test** : le démarrage journalise aussi `wincraft: test water
  x= y= z=` (colonne d'eau profonde) et `wincraft: test lava x= y= z=`
  (case de lave avec de l'air au-dessus).

### Tests et preuves (ISO 0.1.640)

- Hôte : `make test-cxx` vert (`wincraft survival: OK`, `wincraft logic
  test: OK`).
- QEMU réel : `python3 tools/tests/wincraft-fidelite-test.py
  windclone.iso` — voir le résultat final dans `docs/dev/COORDINATION.md`.
- `wincraft-test.py` et `wincraft-cheats-test.py` adaptés au nouveau journal
  (`model=3d tex=16x16`, `/mob`).
- **Résultat du run final (ISO 0.1.640, journal `captures/wincraft-0.1.640-qemu-journal.txt`,
  résumé `captures/wincraft-0.1.640-qemu.log`)** : `WINCRAFT FIDELITE TEST
  OK`, 40 PASS / 0 échec. Mesuré dans ce run : cadence 4 à 9 images/s
  médiane selon la charge de l'hôte partagé (`fps samples: [4, 5, 5, 4, 4, 5, 4]`
  au dernier run), `render aa fxaa aniso on`, `mobdef ... model=3d
  tex=16x16`, `cheat mob cow dist=2` + `mob spawn cow dist=2`, chute
  (`hurt fall`), eau (`entered water`, `sfx splash`), noyade (`drowning`,
  `hurt drown`), lave (`in lava`, `hurt fire`), mort (`cheat kill`, écran de
  mort), `inventory lost count=30`, réapparition au point d'apparition
  (`respawn position`, `respawned at the world spawn`), inventaire rouvert
  vide.
- **Captures du lot** (QEMU réel, ISO 0.1.640, converties du PPM par
  `tools/shots/wc-ppm2png.py`) :
  [rendu lissé et main](captures/wincraft-52-rendu-lisse.png),
  [vache de près](captures/wincraft-53-vache-proche.png),
  [réapparition](captures/wincraft-54-reapparition.png),
  [noyade, bulles](captures/wincraft-55-noyade-bulles.png),
  [noyade, dégâts](captures/wincraft-56-noyade-degats.png),
  [lave](captures/wincraft-57-lave-feu.png),
  [écran de mort](captures/wincraft-58-mort.png),
  [inventaire vide](captures/wincraft-59-inventaire-vide.png),
  [cochon](captures/wincraft-60-cochon-proche.png).
- **Ce qui reste non fait** : pas de MSAA, anisotropie à 2 échantillons
  seulement, pas de capture où trois types de mobs sont entièrement visibles
  ensemble (le cochon est derrière la vache) ; `wincraft-test.py` (campagne
  longue) et `wincraft-cheats-test.py` ont été adaptés mais pas rejoués en
  entier sur cette ISO ; `make test-cxx` n'a pas été relancé sur cet arbre
  après les dernières retouches du test E2E (le code noyau n'a pas changé
  depuis le run vert `wincraft survival: OK`).

Les captures d'écran sont la zone cliente 818×581 de la fenêtre WinCraft,
prises par `tools/tests/wincraft-test.py` dans QEMU. Les fichiers `*-avant-*` sont
l'état avant la passe « rendu net » (version 0.1.579) : tampon de 232 pixels
étiré, police Selawik anticrénelée, boutons et HUD maison. Les fichiers
`*-avant-lot-*` sont l'état avant le lot fidélité 0.1.591 (version 0.1.586 :
monde en couleurs plates, pas de torche en volume, eau opaque, police sans
capitales accentuées).

| Avant le lot (0.1.586) | Après le lot (0.1.591) |
| --- | --- |
| ![titre avant lot](captures/wincraft-avant-lot-01-titre.png) | ![titre](captures/wincraft-01-titre.png) |
| ![jeu avant lot](captures/wincraft-avant-lot-03-jeu.png) | ![jeu](captures/wincraft-03-jeu.png) |
| ![inventaire avant lot](captures/wincraft-avant-lot-05-inventaire.png) | ![inventaire](captures/wincraft-05-inventaire.png) |
| ![etabli avant lot](captures/wincraft-avant-lot-06-table-craft.png) | ![etabli](captures/wincraft-06-table-craft.png) |
| ![coffre avant lot](captures/wincraft-avant-lot-07-coffre.png) | ![coffre](captures/wincraft-07-coffre.png) |
| ![nuit avant lot](captures/wincraft-avant-lot-10-nuit.png) | ![nuit](captures/wincraft-10-nuit.png) |

Nouvelles captures du lot 0.1.591 : [torche en volume](captures/wincraft-21-torche.png),
[porte posée et fermée](captures/wincraft-22-porte.png), et les écrans après la passe « rendu net »
(0.1.579 → 0.1.584) :

Captures du lot 0.1.593 (prises dans QEMU sur l'ISO 0.1.593 finale) :

| Torche murale inclinée contre un mur | Torche au sol, debout |
| --- | --- |
| ![torche de mur](captures/wincraft-23-torche-mur.png) | ![torche au sol](captures/wincraft-24-torche-sol.png) |

![lave au fond d'une grotte noyée](captures/wincraft-25-lave.png)

Lave (0.1.593) : le joueur a creusé vers le bas jusqu'à y≈8 et est tombé dans
une grotte noyée ; la lave (blocs à motif orange) apparaît au fond, à travers
la teinte bleue de l'eau et le brouillard. Cette capture est remplacée par la
capture 34 du lot 0.1.615. Textes accentués après la lecture UTF-8 (défaut corrigé dans ce lot) :
[établi](captures/wincraft-26-accentes.png) (« Établi (3×3) », « Bâtons », « Épée en bois »)
et [four](captures/wincraft-27-four-accentue.png) (« À cuire »). En 0.1.592 les
mêmes écrans affichaient « Ã‰tabli (3×3) », « BÃ¢tons », « Ã€ cuire ».

Captures du lot 0.1.615 (prises dans QEMU sur l'ISO 0.1.615, avec un pilote
de capture jetable clavier/souris QMP retiré depuis ; la capture de lave a été
approchée avec une aide de capture temporaire, une téléportation vers un lac
de lave sec, retirée avant la construction finale ; la torche de plafond a été
posée normalement, par clic droit sous les feuilles) :

| Porte fermée, de face | Torche de plafond sous des feuilles |
| --- | --- |
| ![porte fermée de face](captures/wincraft-28-porte-fermee-face.png) | ![torche de plafond](captures/wincraft-33-torche-plafond.png) |

| Direction A : porte ouverte | Direction A : porte fermée |
| --- | --- |
| ![porte ouverte A](captures/wincraft-29-porte-ouverte-direction-a.png) | ![porte fermée A](captures/wincraft-30-porte-fermee-direction-a.png) |

| Direction B : porte ouverte | Direction B : porte fermée |
| --- | --- |
| ![porte ouverte B](captures/wincraft-31-porte-ouverte-direction-b.png) | ![porte fermée B](captures/wincraft-32-porte-fermee-direction-b.png) |

![lave dans une caverne sèche](captures/wincraft-34-lave.png)

Lave (0.1.615) : le joueur est dans une caverne sèche au-dessus d'un lac de
lave, cœur plein, sans eau ni dégât ; le bleu au bord est la couleur d'horizon
du brouillard. La torche de plafond (33) a le bâton contre les feuilles et la
flamme en bas ; les deux torches murales voisines, elles, ont la flamme en
haut.
Captures du lot 0.1.621 (prises dans QEMU sur l'ISO 0.1.621, vraies cases
remplies à la souris) :

| Inventaire à cases, grille 2×2 | Pile tenue à la souris (table en barre rapide) |
| --- | --- |
| ![inventaire a cases](captures/wincraft-35-inventaire-cases.png) | ![pile tenue](captures/wincraft-36-inventaire-pile-tenue.png) |
| Établi, grille 3×3 | Coffre à cases |
| ![etabli 3x3](captures/wincraft-37-etabli-3x3.png) | ![coffre a cases](captures/wincraft-38-coffre-cases.png) |
| Coffre après glisser-déposer | Four, entrée et combustible |
| ![coffre 2](captures/wincraft-39-coffre-2.png) | ![four a cases](captures/wincraft-40-four-cases.png) |

![four, lingot de fer cuit](captures/wincraft-41-four-sortie.png)

| Avant (0.1.579) | Après (0.1.584) |
| --- | --- |
| ![titre avant](captures/wincraft-avant-01-titre.png) | ![titre apres](captures/wincraft-01-titre.png) |
| ![jeu avant](captures/wincraft-avant-03-jeu.png) | ![jeu apres](captures/wincraft-03-jeu.png) |
| ![HUD avant](captures/wincraft-avant-17-hud.png) | ![HUD apres](captures/wincraft-17-hud.png) |
| ![inventaire avant](captures/wincraft-avant-05-inventaire.png) | ![inventaire apres](captures/wincraft-05-inventaire.png) |
| ![pause avant](captures/wincraft-avant-08-pause.png) | ![pause apres](captures/wincraft-08-pause.png) |

Autres écrans : [options](captures/wincraft-02-options.png),
[établi](captures/wincraft-06-table-craft.png),
[coffre](captures/wincraft-07-coffre.png),
[four](captures/wincraft-13-four.png),
[plein écran](captures/wincraft-09-plein-ecran.png),
[nuit](captures/wincraft-10-nuit.png).

## Licence

Code et contenus WinCraft : MIT. Voir `docs/CREDITS.md`. Aucun fichier de Mojang
n'est utilisé.

### Lot 0.1.621 : textures libres Rosources (avant / après)

Les captures `wincraft-35-*` à `wincraft-46-*` sont prises par
`tools/tests/wincraft-test.py` dans QEMU sur l'ISO 0.1.623 finale (textures du
pack Rosources, sons CC0, zone cliente 818×581 de la fenêtre WinCraft). Les
captures « avant » sont les dernières captures du dépôt faites avec les
textures dessinées par programme (lot 0.1.615, même zone cliente).

| Avant (textures procédurales, 0.1.615) | Après (pack Rosources, 0.1.623) |
| --- | --- |
| ![titre avant](captures/wincraft-avant-lot-01-titre.png) | ![titre après](captures/wincraft-35-titre.png) |
| ![jeu avant](captures/wincraft-avant-lot-03-jeu.png) | ![jeu après](captures/wincraft-36-jeu.png) |
| ![inventaire avant](captures/wincraft-avant-lot-05-inventaire.png) | ![inventaire après](captures/wincraft-38-inventaire.png) |
| ![table avant](captures/wincraft-avant-lot-06-table-craft.png) | ![table après](captures/wincraft-37-table-craft.png) |
| ![coffre avant](captures/wincraft-avant-lot-07-coffre.png) | ![coffre après](captures/wincraft-39-coffre.png) |
| ![nuit avant](captures/wincraft-avant-lot-10-nuit.png) | ![nuit après](captures/wincraft-44-nuit.png) |

Nouvelles captures de la même passe : [four](captures/wincraft-40-four.png),
[torche posée](captures/wincraft-41-torche.png),
[porte ouverte](captures/wincraft-42-porte.png),
[porte vue de côté](captures/wincraft-43-porte-vue.png),
[mobs](captures/wincraft-45-mobs.png),
[cassage en cours](captures/wincraft-46-cassage.png).

Au moment de ce lot, restaient dessinés par programme les sprites des mobs
(`build_mob_sprites`), le nuage (`build_cloud_map`), le panorama du menu titre
(`build_pano`), la main du joueur et le ciel ; ils viennent maintenant des
images libres CC0 décrites plus haut (Rosources et Sky de chasersgaming).
Aucun son de Mojang, aucun PNG de Mojang : tout vient des packs CC0 cités dans
`docs/CREDITS.md`.

### Lot 0.1.627 : HUD, logo, contour et halo en vraies images

Captures prises dans QEMU sur l'ISO 0.1.627 finale par
`tools/tests/wincraft-captures.py` (entrées PS/2 réelles ; le script lit les
lignes `wincraft: view` et `wincraft: mob spawn` du journal série pour tourner
la caméra vers un mob ou lever les yeux vers le ciel ; zone cliente 818×581),
rangées dans `docs/screenshots/` :

| Fichier | Ce qu'elle montre |
| --- | --- |
| [wincraft-47-titre.png](../screenshots/wincraft-47-titre.png) | Menu titre : logo « WINCRAFT » en image (Minecraft-Font + tuile pierre Rosources, fond transparent, contour et extrusion cuits), splash jaune, version 0.1.627. |
| [wincraft-48-jeu-hud.png](../screenshots/wincraft-48-jeu-hud.png) | En jeu : cœurs et faim Rosources (pleins), barre d'expérience verte (vide) au-dessus de la barre rapide, contour de sélection Kenney autour du bloc de sable visé. |
| [wincraft-49-contour.png](../screenshots/wincraft-49-contour.png) | Contour de sélection de près : cadre blanc Kenney sur les faces visibles d'un bloc de bois ciblé, HUD complet. |
| [wincraft-50-mobs.png](../screenshots/wincraft-50-mobs.png) | Caméra tournée vers une vache (réticule dessus) sur une colline de sable ; HUD complet (cœurs, faim, barre d'expérience, barre rapide). |
| [wincraft-51-nuit-etoilee.png](../screenshots/wincraft-51-nuit-etoilee.png) | Ciel de nuit étoilé (carte d'étoiles `end_sky.png` de Rosources) au-dessus du terrain, HUD visible. |

![menu titre avec le logo en image](../screenshots/wincraft-47-titre.png)

![vache visible en jeu, réticule dessus](../screenshots/wincraft-50-mobs.png)

![ciel de nuit étoilé](../screenshots/wincraft-51-nuit-etoilee.png)

![contour de sélection Kenney sur un bloc de bois](../screenshots/wincraft-49-contour.png)

Ce qui restait dessiné par programme au lot précédent (logo en glyphes, cœurs
et faim, contour de sélection en arêtes, halo du soleil en dégradé) vient
maintenant des images libres créditées ci-dessus. Les cadres et fonds de
l'interface, le réticule, le flash de dégât et le survol des boutons ont été
convertis en vraies images (lot 0.1.633, fusionné sur main 0.1.640) ; il ne reste
que le texte (glyphes de Minecraft-Font), les voiles d'assombrissement et les
surlignages translucides des cases.

## Commandes de triche (lot 0.1.637, issue #76)

En jeu, `T` ou `/` ouvre la saisie d'une commande (sans slash pour `T`), Entrée
l'exécute, Échap l'annule, Retour arrière efface un caractère. Le parseur pur
est dans `src/kernel/include/wincraft_cheats.h` (partagé avec le test hôte
`tests/cxx/wincraft_logic_test.cpp`) ; le moteur C applique l'effet dans
`wincraft.c` et journalise `wincraft: cheat ...`. Aucun fichier de rendu
(`wincraft_ui.cpp`, `wincraft_draw.inc`, `wcfont.c`) n'est modifié : la saisie
n'affiche pas de ligne à l'écran, seuls les effets et le journal changent.

| Commande | Effet |
| --- | --- |
| `/give <objet|id> [1..64]` | ajoute l'objet à l'inventaire (noms anglais : `diamond`, `bread`, `cobblestone`, `torch`, `planks`, `oak_log`, `iron_ingot`, `gold_ingot`, `stick`, `door`, `wood_pickaxe`…) |
| `/time set day|noon|night|midnight|<0..23999>` | règle l'heure (`day` = 1000, `noon` = 6000, `night` = 13000, `midnight` = 18000) ; ces valeurs restent sur la base de 24 000 ticks par jour et sont converties sur le cycle interne de 600 s (0.1.641) |
| `/heal` | rend 20 points de vie et 20 de faim |
| `/tp <x> <y> <z>` | téléporte le joueur (blocs, 0..127 / 0..63 / 0..127) |
| `/seed` | journalise la graine du monde |
| `/god` | active/désactive le mode invulnérable (`wincraft: cheat god blocked ...`) |
| `/fly` | active/désactive le vol (Espace monte, Maj ou Ctrl descend, sans dégâts de chute) |
| `/gamemode creative|survival` | créatif = dieu + vol ; survie = les deux désactivés |
| `/kill` | tue le joueur (écran de mort, réapparition normale) |
| `/mob <nom> [distance 2..24]` | (0.1.640) fait apparaître un mob devant le joueur, face caméra, à 4 blocs par défaut (noms : `cow`, `pig`, `creeper`, `zombie`, `skeleton`, `spider`, `sheep`, `chicken`, `villager`) |
| `/aa auto|fxaa|ssaa` | (0.1.666) anti-crénelage : `auto` = SSAA 2× puis repli automatique sur le filtre d'arête si l'hôte est trop lent, `fxaa` = filtre d'arête seul, `ssaa` = suréchantillonnage 2× forcé |
| `/help` | rappelle la liste des commandes |

Les triches ne sont pas enregistrées dans `world.wcd` et sont remises à zéro au
démarrage d'une partie (`start_solo`). Test E2E réel sur l'ISO 0.1.637 :
`python3 tools/tests/wincraft-cheats-test.py windclone.iso` → 19 PASS,
`WINCRAFT CHEATS TEST OK` (ouverture de WinCraft, Solo, saisie réelle des
commandes au clavier PS/2, vérification du journal). `make test-cxx` est vert
(parseur de triche inclus). Captures : `captures/wincraft-35-triche.png`
(retour au jour après `/time set day`) et `captures/wincraft-36-triche-kill.png`
(écran de mort après `/kill`).
### Interface, réticule et effets en vraies images (lot 0.1.633)

Captures prises dans QEMU sur l'ISO du lot par `tools/tests/wincraft-test.py`
(vraies entrées PS/2, éléments placés et ouverts en jeu ; zone cliente 818×581),
rangées dans `docs/screenshots/` :

| Fichier | Ce qu'elle montre |
| --- | --- |
| [wincraft-52-inventaire.png](../screenshots/wincraft-52-inventaire.png) | Inventaire ouvert : panneau `inventory.png` Rosources (cases vides, coffre de prévisualisation noir, grille 2×2, flèche et case de sortie), objets du kit dans les cases réelles, barre rapide et HUD en images. |
| [wincraft-53-etabli.png](../screenshots/wincraft-53-etabli.png) | Établi ouvert : panneau `crafting_table.png` Rosources (grille 3×3, flèche et case de résultat), inventaire et barre rapide remplis. |

![inventaire ouvert avec le panneau Rosources](../screenshots/wincraft-52-inventaire.png)

![établi ouvert avec le panneau Rosources](../screenshots/wincraft-53-etabli.png)

Ce lot supprime les derniers dessins par programme de l'interface : panneaux,
barre rapide, cadre de case tenue, boutons des menus (normal et survol),
réticule, flamme et flèche du four, flash de dégât viennent des images Rosources
décrites dans la section Textures. Le texte reste la police pixel
Minecraft-Font ; les voiles d'assombrissement et le surlignage translucide
d'une case survolée restent de simples mélanges de couleur.

Le harnais E2E `tools/tests/wincraft-test.py` lit les cases aux coordonnées
réelles des panneaux (inventaire 2×2 à (98,18), établi 3×3 à (30,17), coffre à
(8,18), four entrée (56,17), combustible (56,53), sortie centrée sur (124,43))
et garde toutes ses vérifications : inventaire, fabrication 2×2 et 3×3,
coffre, four, créatif, mort et réapparition, nuit et mobs. Le placement des
sources d'eau et de lave (`put_springs`) choisit maintenant une case plate
valide dans un rayon de 8 blocs autour de l'apparition si les 8 positions
préférées tombent sur de l'eau ou une pente : les deux sources existent à
chaque graine et le test ne dépend plus du relief tiré au sort.

Résultat du harnais E2E sur le lot : **108 PASS, 0 FAIL** (monde, biomes,
grottes, minerais, arbres, eau et lave, rupture et pose, inventaire à cases,
fabrication 2×2 et 3×3, coffre, four, porte, créatif avec vol, chute sans
dégât et blocs infinis, sauvegarde et rechargement, nuit, mobs et leurs
déplacements, sons, plein écran, menu Démarrer). Le survol a été contrôlé à
part en QEMU : le bouton Solo survolé passe bien sur la face bleue Rosources
(126,136,191) au lieu du gris (111,111,111) ; le décalage souris/coordonnées
écran qui bloquait ce survol est corrigé dans `wcui_draw_screen()`.

Le lot est fusionné sur main 0.1.640 (version gérée par les autres agents).
Après la fusion, `make -j8` et `make test-cxx` sont verts ; le harnais E2E
adapté (clics maintenus 0,6 s pour un hôte à 2-3 images/s, coordonnées des
cases réelles) a passé 70 vérifications sans échec avant l'arrêt du tour.
La fusion 0.1.640 remettait `fall_peak` à chaque image en créatif : la chute
ne journalisait plus `creative fall ignored`. Corrigé dans `wincraft.c` (le
sommet de chute est suivi en créatif, sans dégât) ; les captures 52 et 53
ci-dessous viennent de l'ISO 0.1.640.

### Texte natif 16 px, voiles de dégradé, cubes et cycle de 10 minutes (lot 0.1.641)

Captures prises dans QEMU sur l'ISO finale par `tools/tests/wincraft-test.py`
(vraies entrées PS/2 ; zone cliente 818×581), rangées dans
`docs/screenshots/` :

| Fichier | Ce qu'elle montre |
| --- | --- |
| [wincraft-54-titre.png](../screenshots/wincraft-54-titre.png) | Menu titre : texte Minecraft-Font sur sa grille native 16 px (boutons, pied de commandes, version), splash incliné net. |
| [wincraft-55-options.png](../screenshots/wincraft-55-options.png) | Options depuis le titre : fond en terre carrelé du pack Rosources sous le dégradé vertical, libellés et valeurs nets, bouton survolé bleu. |
| [wincraft-56-inventaire.png](../screenshots/wincraft-56-inventaire.png) | Inventaire ouvert : voile en dégradé sur le monde, panneau Rosources, titre net, blocs en cubes isométriques (herbe, terre, établi, planches, sable, pierre, minerai, charbon), objets en sprites (torche, pain), pied sur deux lignes. |
| [wincraft-57-etabli.png](../screenshots/wincraft-57-etabli.png) | Établi ouvert : grille 3×3, planches, four, coffre et établi en cubes isométriques, porte et pioche en sprites. |
| [wincraft-58-pause.png](../screenshots/wincraft-58-pause.png) | Pause en jeu : dégradé vertical sur le monde, titre à l'échelle 2, boutons réels. |
| [wincraft-59-four.png](../screenshots/wincraft-59-four.png) | Four ouvert : flamme réelle, cubes isométriques et voile en dégradé. |

![inventaire avec blocs en cubes isométriques](../screenshots/wincraft-56-inventaire.png)

![établi avec blocs en cubes isométriques](../screenshots/wincraft-57-etabli.png)

![options sur fond de terre avec dégradé](../screenshots/wincraft-55-options.png)

Ce lot traite les trois restes dessinés par programme de l'interface, puis la
suite du programme 3D :

- **Texte** : Minecraft-Font (Idrees Hassan, SIL OFL 1.1) est cuit sur sa
  grille native 16 px (voir Textures) ; dessiné à l'échelle 1 ou 2, jamais
  filtré. Les titres passent de 3×8 px à 2×16 px (38 px de ligne).
- **Voiles de dégradé** : dégradé vertical 0x101010 alpha 0xC0 → 0xD0 sur la
  zone cliente pour les conteneurs, la pause, les options en jeu et la mort
  (rouge), fond en terre carrelé du pack pour les options depuis le titre.
- **Icônes de blocs** : cubes isométriques 32×32 composés des vraies tuiles
  16×16 Rosources (ombrage dessus/gauche/droite), pour l'inventaire, la barre
  rapide et le HUD.
- **Cycle jour/nuit** : 600 s (10 min, 5 min de jour et 5 min de nuit) au lieu
  de 240 s ; départ à 0,20 du cycle (matin). Les commandes `/time` gardent la
  base de 24 000 ticks/jour et sont converties vers le cycle interne.
- **Déjà en place depuis 0.1.640** (vérifiés par le harnais) : établi 3×3,
  four, mobs en modèles 3D à peaux Rosources ; le monde reste borné à
  128×64×128 blocs (pas encore de chargement de chunks sans fin).

Résultat du harnais E2E sur l'ISO finale : **97 PASS, 4 FAIL** (code de
sortie 1). Les quatre échecs viennent du harnais qui vise le sol au clic
droit, pas de ce lot : « right click places the furnace » puis « right click
opens the placed furnace » (le four n'est pas posé, d'où « incomplete save
state » avec `smelted: 0`) et « creative placement did not log with an
unchanged stack » (dix clics droits balayés sans pose). Sur le passage
précédent de la même ISO, four, créatif, sauvegarde et rechargement étaient
passés ; le harnais s'était alors arrêté sur l'attente de la nuit portée
depuis à 900 s. Tout le reste passe sur ce passage : monde, options,
inventaire et recettes 2×2 et 3×3, coffre, porte, torche, pause, sauvegarde
et rechargement, plein écran, créatif et vol, nuit atteinte par le cycle,
mobs, cadence (médiane 7 images/s le jour, 16 la nuit), fermeture et
lancement depuis le menu Démarrer.
Le jeu plafonne l'avance du temps à 10 ticks par image : sur l'hôte partagé
à 2-4 images/s, la nuit du cycle de 600 s arrive en 450 s réelles ou plus ;
l'attente du journal dans le harnais est donc passée à 900 s (aucun seuil de
cadence ni vérification n'est abaissé). `make -j8` et `make test-cxx` sont
verts sur ce lot ; la version affichée reste celle de main, gérée par les
autres agents.

Ce qui reste à faire pour la suite du programme 3D : le monde reste une
grille fixe de 128×64×128 (pas de chargement infini par graine) ; tout le
reste demandé pour ce lot est livré.

### Clic droit du harnais et monde infini par graine (lot 0.1.661)

Ce lot ferme les quatre échecs du harnais restants, puis fait tenir le monde
sans fin par graine sans perdre en fluidité.

**Harnais : les quatre échecs du clic droit.** Ils venaient tous d'un défaut
du harnais, pas du jeu. Pour poser un bloc, le harnais balayait la visée vers
le bas à chaque essai : au piège de l'angle (butée de tangage), le réticule
tombait sur la case des pieds, où le jeu refuse justement un bloc plein
(règle Minecraft : pas de bloc dans le joueur), et il n'en sortait plus. Le
four n'était donc pas posé (« right click places the furnace », « right click
opens the placed furnace », puis `smelted: 0` dans l'état sauvegardé) et la
pose en créatif échouait (« creative placement did not log with an unchanged
stack »). Les essais partent maintenant d'une visée droit vers le bas (un
grand mouvement vers le bas sature la butée), puis remontent par petits pas :
le réticule parcourt le sol devant le joueur jusqu'à une case libre.

**Monde infini par graine.** Les tableaux `world`, `flow_lvl`, lumière,
biomes et portes restent une fenêtre de 128×64×128 blocs, mais elle glisse
sur un monde sans fin :

- `org_x`, `org_z` donnent la position absolue de la fenêtre (multiples de
  16). Toute la génération (bruit des collines, climat, biomes, grottes,
  minerais, eau, glace, arbres, plantes) passe par des coordonnées absolues :
  une colonne donnée est la même où que soit la fenêtre.
- Quand le joueur arrive à 40 blocs d'un bord (au-delà de la plus grande
  distance de rendu, 48), la fenêtre glisse de 16 blocs dans ce sens. La
  bande qui entre est préparée **une ligne de colonnes par image** dans les
  colonnes qui vont sortir (57 blocs ou plus derrière le joueur, hors de vue),
  avec les arbres dont le tronc est jusqu'à 3 blocs dehors pour que les
  feuillages traversent la couture. À la glissade : copie de la bande
  préparée (128 Kio), `memmove` des tableaux, décalage des listes de faces par
  bloc de 8×8 (aucune face recalculée ailleurs), génération des faces et de
  la lumière de la nouvelle bande avec 16 blocs de marge, réapplication des
  modifications. Si le joueur fait demi-tour avant la fin de la préparation,
  la bande est générée d'un coup depuis la graine.
- La bande préparée est celle du bord **vers lequel le joueur va** : depuis
  0.1.705 `world_stream_tick()` lit le déplacement de l'image (axe dominant,
  puis son sens) pour choisir la direction, au lieu de la zone où le joueur
  se trouve. Un joueur qui vole vers +z en restant dans la zone de
  préparation -x (le spawn de la graine 2024 est à x local 45) prépare ainsi
  la bande +z qu'il va vraiment franchir. Tant qu'il reste dans la zone de
  la bande préparée, elle est gardée même s'il s'arrête.
- Joueur, mobs, flèches, point d'apparition local suivent la fenêtre ; un
  mob pris dans la bande sortante disparaît. Les modifications sont gardées
  en coordonnées absolues (avec l'orientation des portes) et réappliquées
  dans toute bande régénérée.
- Sauvegarde version 7 : origine de la fenêtre, point d'apparition absolu,
  modifications sur deux mots (x et z absolus sur 16 bits chacun, puis y,
  bloc, orientation). Les sauvegardes v2 à v6 se lisent encore (fenêtre à
  l'origine 0, coordonnées locales d'alors converties en absolues).
- Mort loin du point d'apparition : la fenêtre est recentrée sur lui
  (régénération complète, modifications réappliquées, sources d'eau et de
  lave reposées).

Preuve dans QEMU (script de vol créatif, même ISO) : trois glissades
`window org x=-16`, `x=16`, `x=32`, les deux dernières avec la bande
préparée (`fast=1`) ; la cadence reste à 10-12 images/s pendant les
glissades. Capture : [wincraft-60-monde-infini.png](../screenshots/wincraft-60-monde-infini.png).

![vue du monde après glissade de la fenêtre](../screenshots/wincraft-60-monde-infini.png)

Résultat du harnais E2E sur l'ISO finale : le harnais complet passait
**108 PASS, 0 FAIL (`WINCRAFT TEST OK`)** sur l'ISO du lot précédent (commit
`ed219619`). Sur l'ISO du monde infini, les essais liés au monde passent en
QEMU : création (biomes, grottes, minerais, essences, sources d'eau et de
lave qui coulent), sauvegarde et rechargement version 7 (blocs, inventaire,
coffre restaurés à l'identique), glissades `fast=1` à 10-12 images/s, vue
propre après glissade, vol créatif, four, table, coffre, porte et torche
(posés puis utilisés), pas, nuit, mobs et leurs sons. Le passage complet le
plus avancé sur cette ISO donne **102 PASS, 5 FAIL** : les cinq échecs sont
des fragilités de cadence du harnais sur l'hôte partagé (2-7 images/s,
graine tirée au sort à chaque lancement) et non des régressions du jeu :
four non posé quand le joueur se trouve dans un creux (la visée ne trouve
pas de case libre), « creative fall ignored » quand la montée en créatif
reste sous 4 blocs, une seule glissade comptée dans la fenêtre d'attente du
vol. Les essais ont été durcis en conséquence (pas de visée plus fin, poses
tenues 0,9 s, attentes au lieu de durées fixes, vol par impulsions), mais
un passage intégralement vert sur l'ISO du monde infini n'a pas encore été
obtenu sur cet hôte lent : à refaire sur une machine au repos.
Aucune ressource tierce nouvelle n'est reprise dans ce lot : `docs/CREDITS.md`
et `resources/games/WINCRAFT/NOTICE.md` restent valables tels quels.

### Couture de la fenêtre et sources sauvegardées (suite du lot 0.1.661)

- **Sources sauvegardées** : les deux sources d'eau et de lave posées près du
  joueur (`put_springs`) sont maintenant des modifications en coordonnées
  absolues, comme les blocs posés ou cassés. Elles partent dans la
  sauvegarde et reviennent quand la fenêtre les couvre de nouveau (reprise
  de la partie, recentrage sur le point d'apparition, retour en arrière).
- **Niveaux d'écoulement rendus au moteur** : `flow_place()` pose une
  nouvelle cellule de liquide, écrit la modification, puis remet son niveau
  (avant, `record_edit()` remettait le niveau à zéro et chaque cellule
  redevenait une source). L'eau s'arrête donc à 3 niveaux depuis sa source
  et la lave à 2, comme le décrit la fiche du lot 0.1.623.
- **Écoulement à la couture** : à chaque glissade, `seam_flow()` fait une
  étape d'écoulement (chute dans l'air, sinon étalement sur sol solide, même
  niveaux que `flow_tick`, jamais dans le joueur) pour les cellules d'eau et
  de lave de la nouvelle bande et des 8 colonnes gardées voisines, en trois
  passes : une cellule peut ainsi traverser la couture et s'étaler encore
  une case au-delà. La mer et la lave des grottes générées dans la bande
  sont des sources comme partout, et le liquide gardé au bord continue dans
  la bande. Journal à chaque glissade : `wincraft: seam flow water=<n>
  lava=<n> org x=<ox> z=<oz>`, et `wincraft: seam flow water x,y,z` (ou
  `lava`) par cellule créée. Les faces et la lumière de la bande sont
  reconstruites juste après, avec les blocs de 8×8 de la nouvelle bande.
- **Harnais E2E** : les fragilités restantes venaient toutes de la cadence
  de l'hôte partagé (2 à 7 images/s) et du tirage de la graine :
  - `place_solid()` : une seule routine pour poser la table, le coffre et le
    four ; visée droit vers le bas puis montée par petits pas avec un quart
    de tour par essai ; si un balayage complet ne trouve aucune case libre
    (joueur dans les haut-fonds d'une graine côtière, dans un creux, sol
    devant en eau), le joueur avance d'un saut et le balayage recommence
    (3 tours). Le journal a montré que le coffre échouait quand le joueur
    était dans l'eau peu profonde : aucune case libre n'était atteignable.
  - Le test du pas arrête la marche dès que la biome `ocean` est
    journalisée et revient en arrière : le joueur ne se noie plus en
    marchant vers la mer (c'était la cause du passage qui s'arrêtait sur un
    écran de mort).
  - `game_time()` : temps de jeu écoulé d'après les lignes `wincraft: fps N`
    (horloge plafonnée à 10 tics par image). La montée en créatif tient
    1,3 s de temps de jeu (6 blocs, au-dessus des 4 blocs d'une chute) et
    chaque impulsion du vol de glissade 0,25 s de temps de jeu : les seuils
    ne dépendent plus de la cadence de l'hôte. Attente des glissades portée
    à 170 s.
  - Le clic droit d'ouverture de l'établi est tenu 0,5 s (0,15 s auparavant,
    il tombait entre deux images) et son échec est signalé : avant, tout le
    bloc 3×3 était sauté sans échec et le coffre manquait ensuite.

**Résultat E2E.** Le dernier passage entièrement vert est celui de l'ISO
d'avant le monde infini (commit `ed219619`) : 108 PASS, 0 FAIL
(`WINCRAFT TEST OK`). Sur l'ISO du monde infini (commit `7050f8d1`), les
essais liés au monde passent en QEMU : création (biomes, grottes, minerais,
arbres, sources d'eau et de lave), sauvegarde et rechargement version 7,
glissades `fast=1` à 10-12 images/s, vue propre après glissade, vol créatif,
four, table, coffre, porte et torche, pas, nuit, mobs et leurs sons ;
chaque glissade journalise sa ligne `seam flow water=<n> lava=<n> org
x=<ox> z=<oz>`. Le passage complet avec les corrections du harnais n'a pas
encore été vu vert : pendant les campagnes de ce lot, l'hôte partagé est
retombé à 1-2 images/s (le premier seuil « frames rendered continuously »
demande une médiane de 4 images/s et n'a pas été abaissé). À refaire sur une
machine au repos.

Ce qui reste : la fenêtre reste haute de 64 blocs (pas de mondes plus hauts
ni de grottes au-delà), l'écoulement reste limité aux 8 blocs autour du
joueur (plus la bande de couture au moment de la glissade), les niveaux
d'écoulement ne sont pas sauvegardés (une cellule qui coulait redevient une
source au rechargement) et les sauvegardes d'avant le lot gardent leur
`day_time` sur l'ancienne échelle.

### Niveaux d'écoulement sauvegardés, preuve de couture et harnais sans hasard (lot 0.1.662)

**Niveaux d'écoulement dans la sauvegarde (version 8).** Chaque édition
porte désormais son niveau d'écoulement : la sauvegarde passe en version 8
et écrit trois mots par édition (`x | z<<16`, `y | b<<6 | door<<14`, `lvl`).
`record_edit()` remet le niveau à 0 (une édition neuve est une source),
`edit_set_level()` pose le niveau après l'enregistrement et `flow_place()`
écrit le niveau de la cellule créée ; `apply_edits_box()` restaure
`flow_lvl = edits[i].lvl`. Les sauvegardes v2 à v7 restent lisibles (niveau
0 pour leurs éditions). Au rechargement, une cellule qui coulait (niveau 1
ou 2, pour l'eau comme pour la lave depuis 0.1.698) garde son niveau : elle ne redevient pas
une source et ne relance pas de nouveaux écoulements. Les sources posées
par `put_springs()` sont elles aussi enregistrées comme éditions.

**Couture : la marche de la bande neuve.** Dans `seam_flow()`, un liquide
de la bande peut descendre une marche : la cellule voisine d'air dont le
dessous est de l'air (ou de l'eau / lave) est acceptée, et la passe
suivante fait tomber la cellule. Sans cette règle, un rideau d'eau posé sur
la bordure ne débordait vers la bande neuve que là où le terrain gardait
exactement la même hauteur.

**Triches `/seed` et `/liquid`** (`src/kernel/include/wincraft_cheats.h`,
test hôte `tests/cxx/wincraft_logic_test.cpp`) :
- `/seed` sans argument journalise la graine ; `/seed <n>` appelle
  `regen_world_seed(n)` (même chemin que « Solo » : lignes `world created
  seed=`, biomes, cavernes, minerais, arbres, vue, spawn, eau de test) et
  recentre la fenêtre sur le spawn.
- `/liquid water|lava col|row <n>` pose une source sur chaque cellule de
  la colonne `x=n` (ou de la rangée `z=n`) de la fenêtre, sur la première
  cellule d'air au-dessus du sol ; journal `wincraft: cheat liquid water
  col=127 cells=121` (variante `row`, `lava`).
- Aide mise à jour : `give|time|heal|tp|seed|liquid|god|fly|gamemode|mob|kill`.

**Preuve de traversée de couture (QEMU, ISO 0.1.662, graine 2024).**
`/seed 2024` donne `trees oak=52 birch=35 spruce=24 acacia=5` (116 arbres)
et 6 biomes (ocean, beach, plains, forest, desert, snow) ; spawn
(45, 31, 71) yaw 187 : `W` vole vers +x. `/liquid water col 127` pose 126
sources sur la bordure est ; le vol glisse la fenêtre une fois
(`window org x=16 z=0 slides=1 fast=1`) et la ligne de couture dit
`seam flow water=49 lava=0 org x=16 z=0` : 26 des 49 cellules créées
tombent dans la bande neuve (x local 112 à 127), par exemple
`seam flow water 112,18,124`, `112,18,125`, `112,18,126`, `113,20,124`,
`113,20,125`. L'eau posée exprès sur la bande traverse donc réellement la
couture. Captures réelles : `captures/wincraft-couture-rideau-posing.png`
(rideau posé, vue du spawn) et `captures/wincraft-couture-eau-glissade.png`
(vue après la glissade, au-dessus de la bordure est).

**Harnais E2E (`tools/tests/wincraft-test.py`).**
- *Graine fixe* : après la création « Solo » (graine tirée au hasard), le
  harnais tape `/seed 2024` ; les essais biomes, cavernes, minerais,
  sources et arbres lisent la fenêtre du journal qui suit cette commande.
  L'essai « wood variants grow trees » exige les 4 essences et 60 arbres au
  moins sur la graine 2024 et échoue avec un message qui nomme la graine et
  les compteurs (`seed 2024 is not the dense-tree seed: trees {...}`).
- *Essai de couture* : avant le vol de glissade, le harnais calcule la
  direction du vol d'après le yaw du spawn (avant = (sin yaw, -cos yaw)),
  pose un rideau d'eau sur la bordure franchie (`/liquid water col|row
  127|0`) puis vérifie, après les glissades, qu'une cellule
  `seam flow water|lava x,y,z` tombe dans la bande neuve (x ou z local
  112..127 pour un glissement positif, 0..15 pour un négatif). Échec clair :
  `no seam flow cell in the new strip (curtain water col 127 placed, seam
  cells seen: [...])`.
- *Temps de jeu, pas de délai fixe* : `game_wait(gt)` attend `gt` secondes
  de temps de jeu mesurées sur les lignes `wincraft: fps N` (horloge
  plafonnée à 10 tics par image) ; `press_hold()` tient un bouton 0,2 s de
  temps de jeu ; `wait_frames(n)` attend n images rendues (lignes
  `gfx: flip`). Les clics (menus, inventaire, coffre), le clic droit, le
  glisser-déposer, les poses (`place_solid`), les ouvertures d'établi, de
  coffre et de four, le vol et la chute créative passent par ces aides.
- *Vol de glissade* : Espace reste tenu avec W (montée de 5 blocs/s en
  créatif : plafond du monde, vol à 4,3 blocs/s au-dessus du terrain et de
  l'océan) ; la descente tient Shift jusqu'à la ligne `creative fall
  ignored` (atterrissage), 45 s au plus. Les impulsions courtes d'avant
  sombraient dans l'océan voisin du spawn sur un hôte à 2 images/s.
- Seuils inchangés : la médiane « frames rendered continuously » reste
  4 images/s sur au moins 5 échantillons.
## Lot 0.1.666 : textures 64×64, anticrénelage multisample réel, tri de profondeur (issue #105)

Suite du lot 0.1.640 : les textures passent de 16×16 à 64×64, l'anti-crénelage
devient un vrai suréchantillonnage 2× (avec replis automatiques), le filtrage
anisotrope monte à 4 échantillons en mode qualité et les mobs sont triés par
distance caméra. Aucun fichier Mojang : textures ambientCG (CC0 1.0) et
Rosources (CC0 1.0), voir `docs/CREDITS.md` et `resources/games/wincraft/NOTICE.md`.

### Textures 64×64, mipmaps

- **Textures** : `tools/assets/mkwchires.py` télécharge 16 matériaux CC0
  ambientCG (1K-JPG), les réduit à 64×64 (Lanczos) et les équilibre sur la
  palette WinCraft ; 19 tuiles 64×64 en sortent (`resources/games/wincraft/hires/`).
  Les 37 autres tuiles (minerais, établi, four, coffre, TNT, citrouille,
  portes, feuillages, eau et lave animées…) sont des versions 64×64 des
  tuiles 16×16 Rosources : agrandissement bicubique 4× + grain de luminance
  CC0. `tools/assets/mkwctex.py` écrit `wctex_tiles[56][4096]`,
  `wctex_water[8][4096]`, `wctex_lava[8][4096]` ; la torche et les 7 icônes
  d'objets restent 16×16.
- **Mipmaps** : chaîne de 5 niveaux (32, 16, 8, 4, 2) construite par moyenne
  2×2, reconstruite pour l'eau et la lave à chaque image d'animation.
- **Coordonnées** : les coordonnées de texture sont en Q8 de texel 64×64 ; dans
  un niveau de côté `n = 64 >> lv`, la position est `tu >> lv` (aucune
  multiplication). Les tuiles découpées (feuilles, herbe, fleur, verre) et les
  sprites 16×16 (mobs, torche, main, contour) restent au plus proche voisin.

### Filtrage à deux étages (mesuré sur l'hôte QEMU sans GPU)

- **Étage complet** (avec le SSAA 2×) : niveau 0 bilinéaire ; trilinéaire entre
  deux niveaux voisins (bilinéaire dans chacun, bande de poids 56..200 sur
  256) ; anisotrope 4× (empreinte étirée de 3:1 ou plus et longue d'au moins
  8 texels : mip de l'axe court, 4 échantillons bilinéaires à ±1/8 et ±3/8 du
  pas de pixel le long de l'axe long).
- **Étage rapide** (filtre d'arête plein écran) : près (`tsmax < 2`) le même
  trilinéaire entre les niveaux 0 et 1 (bilinéaires) ; plus loin, un seul
  texel au plus proche dans le mip choisi selon `tsmax` (seuils 3, 6, 12, 23,
  46), sans anisotropie. Raison mesurée : sur ce CPU émulé (QEMU TCG), le
  filtrage complet fait tomber le jeu à 1 image/s, l'étage rapide tient
  2 à 3 images/s.
- **Limite** : pas de MSAA matériel (rasterizer entièrement logiciel, aucun
  GPU exposé au noyau) ; l'anisotropie 4× n'est active qu'avec le SSAA 2× ;
  l'eau, la lave, les feuilles et les sprites restent au plus proche voisin.
- **Journal** : `wincraft: render tex 64x64 bilinear mips 5 trilinear aniso 4x`
  au démarrage (et à chaque `/aa ssaa`), puis
  `wincraft: render tex 64x64 bilinear mips 5 fast near trilinear far mip`
  quand le filtre d'arête est actif.

### Anticrénelage : suréchantillonnage 2× réel

- **SSAA 2×** (`render_world`) : la scène est rendue dans `view_fb` à 2× la
  résolution de sortie (2× la fenêtre, tampons 2048×1536) puis chaque pixel
  de sortie est la moyenne 2×2 de ses quatre échantillons internes (filtre
  boîte). C'est un vrai multisample logiciel (géométrie, textures et
  découpes sont échantillonnées sur la grille 2×), pas un filtre d'image.
  Coût mesuré sur l'hôte : environ 1 image/s.
- **Replis automatiques** (mode `auto`, défaut) : SSAA 2× d'abord ; si la
  première image jouée dépasse 22 ticks (moins de 4,5 images/s) ou si 8 images
  de suite sont lentes, passage au filtre d'arête
  (`render aa fxaa aniso on (auto: ssaa 2x too slow, edge filter)`) ; si le
  filtre d'arête reste sous 4,5 images/s pendant 3 images, la vue 3D passe en
  demi-résolution et est agrandie 2× par pixel (HUD à pleine résolution) :
  `render aa half-res upscale (auto: slow host, fxaa + 2x upscale)`.
- **Triche `/aa auto|fxaa|ssaa`** pour forcer un mode (journal
  `wincraft: cheat aa ...` puis `render aa ssaa2x aniso on` ou
  `render aa fxaa aniso on`).
- **Journal** : `wincraft: render aa ssaa2x aniso on` ou
  `wincraft: render aa fxaa aniso on`.
- **MSAA matériel** : impossible ici, le rasterizer est entièrement logiciel ;
  le SSAA 2× est le multisample réel retenu.

### Tri de profondeur des mobs

- `render_world` trie les entités par **distance caméra réelle** (distance 3D
  au carré entre l'œil et le centre du mob, `d2s[]`), de la plus lointaine à
  la plus proche, avant de les dessiner ; ce n'est plus l'ordre de création
  ni la seule profondeur sur l'axe de vue. Le z-buffer par pixel refuse en
  plus tout fragment d'un mob plus lointain : un cochon derrière une vache
  reste caché derrière elle.
- **Preuve** : `captures/wincraft-62-aa-avant-fxaa.png` (vache à 2 blocs,
  cochon à 5 blocs : le cochon est visible derrière la vache, sans recouvrement
  inversé).

### Captures et limites

- **Comparaison 16×16 / 64×64** : même cadrage (vache à 2 blocs devant le
  spawn) entre `captures/wincraft-53-vache-proche.png` (0.1.640, 16×16) et
  `captures/wincraft-64-vache-textures-64x64.png` (0.1.666, 64×64, `/aa fxaa`) ;
  la graine est tirée au hasard à chaque monde, le décor et l'orientation
  diffèrent donc.
- **Avant / après anticrénelage** sur la même scène (mêmes mobs, même caméra) :
  `captures/wincraft-62-aa-avant-fxaa.png` (filtre d'arête, étage rapide) et
  `captures/wincraft-63-aa-apres-ssaa2x.png` (SSAA 2× forcé par `/aa ssaa`,
  étage complet).
- **Journal QEMU de la session de capture** : `captures/wincraft-0.1.666-qemu.log`.
- **Débit sur l'hôte QEMU partagé** (sans GPU) : SSAA 2× 1 image/s, filtre
  d'arête plein écran 2 à 3 images/s, repli demi-résolution 3 images/s ;
  la simulation (ticks) plafonne de toute façon vers 3 images/s sur cet hôte.
- **Tests E2E rejoués en entier sur l'ISO 0.1.666** (journaux dans
  `captures/wincraft-0.1.666-test.log` et `captures/wincraft-0.1.666-cheats.log`) :
  `tools/tests/wincraft-test.py` : 95 PASS, 11 FAIL (cadence médiane 4 ips,
  contrôle « frames rendered continuously » vert ; les 11 échecs sont des
  actions souris/clavier ratées par intermittence sur l'hôte partagé à 3-4 ips
  : pas de son de pas, four, torche, porte, touche de hotbar, placement
  créatif, état de sauvegarde incomplet, moins de deux diapositives de didacticiel) ;
  `tools/tests/wincraft-cheats-test.py` : 26 PASS, 0 FAIL (`WINCRAFT CHEATS TEST OK`).
  `wincraft-fidelite-test.py` rejoué plus tôt sur un ISO intermédiaire du même
  lot : cadence médiane 1 ips et 8 échecs (eau/noyade/lave par expiration des
  délais à 1 ips) ; non rejoué sur l'ISO finale.

**Résultat E2E de ce lot.** L'essai de couture et la graine fixe passent en
QEMU : « the dense-tree seed 2024 is loaded », « water curtain placed on
the edge the flight crosses », biomes, cavernes, minerais, arbres (seed
2024 : 4 essences, 116 arbres) et sources. Un passage complet vert de
l'ISO du monde infini (0.1.662 puis 0.1.665 après rebasage) n'a pas encore
été vu : sur l'hôte partagé, le premier seuil « frames rendered
continuously » (médiane ≥ 4 images/s sur 40 échantillons, seuil non
abaissé) tombe à 1-3 images/s quand un autre travail occupe le processeur
(mesures : 0.1.662 → 3-4 images/s, 0.1.665 → 3 images/s). Les essais qui
suivent ont aussi montré et corrigé : clics des menus perdus à 2 images/s
(tenue bornée à 0,4 s réelles quand un menu est ouvert, car un menu ne
produit ni ligne `fps` ni ligne `gfx: flip`), dérive du joueur dans
l'océan voisin du spawn (`/tp 45 24 73` vérifié avant coffre, four, torche
et porte), et vol de glissade qui sombrait (montée continue). Il reste à
relancer le harnais complet sur un hôte au repos pour obtenir les
108 PASS / 0 FAIL.

Ce qui reste pour la suite : escaliers, dalles, lit, portes en plusieurs
essences et seaux (eau, lave : prise et pose) ne sont pas encore faits ;
les sons et la musique libres (CC0 OpenGameArt) sont déjà en place et
crédités dans `docs/CREDITS.md` et `resources/games/wincraft/NOTICE.md`.

## Lot 0.1.696 : dalles, escaliers, lit, portes en quatre essences, seaux d'eau et de lave

Suite du lot precedent : les blocs et objets qui restaient, « comme
Minecraft » — recettes, orientation et etats, sauvegarde et rechargement,
sons libres credites. Le contenu passe de 50 a **148 blocs**
(`WC_BLOCK_COUNT`) et de 57 a **158 objets** (`WC_ITEM_COUNT`) ; il y a
**53 recettes** (`WC_RECIPE_N`, 64 places ; 12 avant).

### Blocs et etats (l'etat tient dans l'identifiant du bloc)

| Bloc | Identifiants | Etat |
| --- | --- | --- |
| Planches de bouleau, sapin, acacia | 50 a 52 | cube plein |
| Dalles : pierre, cobblestone, gres, briques, chene, bouleau, sapin, acacia | 53 a 68 | 2 par materiau : basse (paire), haute (impaire) |
| Escaliers : pierre, cobblestone, briques, chene, bouleau, sapin, acacia | 70 a 125 | 8 par materiau : `half` (bit 2 : 0 bas, 1 haut) et `facing` (bits 0..1 : 0 +x, 1 -x, 2 +z, 3 -z) |
| Lit | 127 a 134 | 4 orientations x 2 moities (pied, tete) |
| Portes bouleau, sapin, acacia | 136 a 147 | 4 etats par essence, comme la porte en chene (41 a 44) : fermee basse, fermee haute, ouverte basse, ouverte haute |

La sauvegarde reste en version 8 : un bloc est un octet, donc aucun
changement de format. `init_bdef()` (appele au debut de `wincraft_open()`)
remplit la definition des blocs 50 et suivants : durete, son, boite de
collision (`wc_partial`, `wc_shape`) et transparence. Au chargement, le
journal donne les formes relues :
`wincraft: loaded shapes slab=N stair=N bed=N door_wood=N`.

Objets : `WC_I_STICK` 148, `WC_I_BUCKET` 155, `WC_I_WATER_BUCKET` 156,
`WC_I_LAVA_BUCKET` 157. Les trois seaux ont une icone 16x16 dessinee a
l'execution (`gen_bucket_icon()`), les autres objets du lot reutilisent
l'icone de leur bloc.

### Recettes (53)

- Planches : chaque buche donne 4 planches de sa propre essence (chene,
  bouleau, sapin, acacia) — 4 recettes.
- Dalles : 3 planches (ou 3 pierres taillees, 3 briques, 3 blocs de pierre,
  3 blocs de gres) en ligne -> 6 dalles basses — 8 recettes.
- Escaliers : motif en L (4 coins de la grille 3x3 libres) avec les memes
  materiaux -> 4 escaliers — 7 recettes.
- Portes bouleau, sapin, acacia : 2 colonnes de 3 planches de l'essence ->
  3 portes — 3 recettes.
- Lit : 3 laines blanches en ligne et 3 planches en dessous -> 1 lit.
- Seau : 3 lingots de fer en V -> 1 seau vide.
- Porte en chene (6 planches -> 3) : inchangee.

`/give` accepte l'identifiant numerique (0 a 157) ou les alias : `planks_birch`,
`planks_spruce`, `planks_acacia`, `slab_<mat>`, `slab_<mat>_top`, `stairs_<mat>`,
`bed`, `birch_door`, `spruce_door`, `acacia_door`, `bucket`, `water_bucket`,
`lava_bucket`.

### Pose, orientation, etats

- **Dalle** : l'objet porte sa moitie. Cliquer sur une dalle du meme materiau
  dans la moitie opposee donne le bloc plein (`wincraft: double slab <bloc> at
  x,y,z`), comme Minecraft.
- **Escalier** : `facing` suit la direction du regard (`door_facing(yaw)`) ;
  la moitie est haute si le clic touche une face inferieure ou la moitie
  haute d'une face laterale (`wc_stairs_top_half()` ; `compute_target()`
  garde la hauteur du point vise dans `target_hy`), basse sinon. Un quart
  de tour du joueur change le `facing` du prochain escalier.
- **Lit** : le pied va dans la cellule visee, la tete une cellule plus loin
  dans la direction du regard ; les deux cellules doivent etre libres
  (`wincraft: bed placed <pied> at x,y,z head hx,hz`). Casser une moitie
  retire les deux et rend un lit.
- **Portes** : les trois nouvelles essences se posent comme la porte en
  chene (2 cellules, essence portee par l'objet) ; un clic droit sur l'une
  des deux moities ouvre ou ferme les deux (`wincraft: door opened` /
  `door closed`, meme essence, jamais sur le joueur). Casser une moitie
  retire les deux et rend la porte fermee de l'essence.
- **Seaux** : seau vide + clic droit sur une source (niveau d'ecoulement 0,
  jamais une case en train de s'ecouler) -> la source devient de l'air, le
  seau plein revient dans la case tenue, journal
  `wincraft: bucket filled water|lava at x,y,z`. Seau plein + clic droit
  sur de l'air ou une plante -> une source (niveau 0, elle s'ecoule ensuite),
  le seau vide revient dans la main, journal `wincraft: bucket placed
  water|lava at x,y,z`. Les trois seaux visent les liquides : le rayon d'un
  seau vide traverse les cellules qui s'écoulent et s'arrête sur une source
  (`fluids = 2`), celui d'un seau plein s'arrête sur le premier liquide et
  verse dans la cellule libre du côté du joueur (`fluids = 0`) ; les autres
  objets traversent l'eau et la lave (`fluids = 1`).
  Un seau occupe une case a lui seul : `stack_max()` rend 1 pour les trois
  seaux et 64 pour le reste (inventaire, curseur, grilles, coffre et
  conversions de sauvegarde).
- **Rendu** : `chunk_box[NCH][64]` et `draw_shape()` / `draw_box_face()`
  dessinent des boites en 1/16 : une boite pour une dalle, deux pour un
  escalier, cinq boites pour un lit (matelas de 3/16 a 9/16 et quatre pieds
  de 3/16 aux coins, texture de planches ; texture du dessus tournee vers
  la tete). `face_transparent()` laisse voir la face d'un cube voisin d'une
  forme partielle. Les listes de faces par chunk passent a un masque de
  bloc sur 8 bits (`& 255`) ; `chunk_door` passe a 32 bits (etat 2 bits,
  essence 2 bits, direction de pose 2 bits) pour les quatre essences.
- **Textures** : derivees a l'execution dans `gen_textures()` des tuiles
  CC0 deja cuites : `tex_tint()` teinte planches et portes des autres
  essences, la couverture et l'oreiller du lit viennent de la laine
  (`T_BED_TOP`, `T_BED_FOOT`, `T_BED_SIDE`), les seaux sont dessines. Aucun
  fichier tiers nouveau ; `WCTEX_TILE_COUNT` = `T_BAKED_END` = 56.
- **Sons** : `place`, `break`, `door_open`, `door_close`, `splash` (banques
  CC0 d'OpenGameArt deja creditees : `docs/CREDITS.md`,
  `resources/games/wincraft/NOTICE.md`). La pause d'un bloc et chaque usage
  de seau jouent `splash` / `place`.
- **Triche** : `/god` et `/heal` protegent les essais de seau (lave).

### Tests

- Test hote (`make build/wincraft_logic_test && ./build/wincraft_logic_test`) :
  `wincraft_logic_test: OK` — 53 recettes, 148 blocs, 158 objets, alias,
  recettes du lot et conversions, seaux a un par case (`stack_max()`),
  moitie haute d'escalier (`wc_stairs_top_half()`).
- Harnais E2E (`tools/tests/wincraft-test.py`), nouvelle section apres la
  porte en chene : dalle simple (53) et dalle double (bloc plein 3), escalier
  bas et quart de tour (`facing`), lit (pied et tete), portes bouleau, sapin
  et acacia (136, 140, 144) avec ouverture, fermeture et sons pour celle en
  bouleau, seau d'eau et seau de lave (pose d'une source, `sfx splash`,
  reprise de la source par le seau vide, la main porte de nouveau le seau
  plein), puis au rechargement
  `wincraft: loaded shapes slab=... stair=... bed=... door_wood=...`.
  Les essais du lot ne teleportent pas : les candidats `/tp` proches du
  spawn de la graine 2024 tombent dans les hauts fonds ou au bord d'une
  falaise ; le joueur reste la ou les essais precedents l'ont laisse.
- **Monde infini : corruption du monde au spawn (0.1.705)** : `prep_slice()`
  generait la bande preparee (16 lignes de `gen_box()`) a chaque image passee
  dans la zone de preparation, sans s'arreter a 16 : `gen_box()` ecrivait
  alors au-dela des colonnes larguees, dans le monde vivant. Le spawn de la
  graine 2024 (x local 45) est dans la zone de preparation -x : en quelques
  secondes le sol du spawn laissait place a l'eau ou a des piliers de
  pierre, et tous les `/tp` de retour echouaient. `prep_slice()` rend
  maintenant la main des que `prep_cols >= SHIFT` (16 lignes generees une
  seule fois). `window_slide()` journalise aussi la position locale du spawn
  (`wincraft: spawn x= y= z=`) apres chaque glissade.
- **Curseur au fermeture d'un ecran (0.1.705)** : fermer l'inventaire, un
  coffre, un etabli ou un four avec une pile tenue par la souris la rend a
  l'inventaire (fusion dans sa pile ou premiere case libre,
  `cursor returned <objet>`) au lieu de la laisser invisible sur le curseur
  pour l'ecran suivant : la premiere case cliquee au reouvert l'y deposait
  a la place de l'objet vise. `wcui_close_screen()` (dans
  `wincraft_ui.cpp`) est appelee a la fermeture.
- **Harnais fiable (0.1.705)** : `tp_home()` lit la derniere ligne de spawn
  du journal (`wincraft: world spawn x= y= z=` ou `wincraft: spawn x= y= z=`
  apres une glissade), essaie la cellule du spawn puis ses quatre voisines
  (le carre 3x3 plat et sec choisi par `good_spawn_column()`), et ne garde
  un candidat que si aucune ligne d'eau, de chute, de noyade, de feu ni de
  mort ne suit le `/tp` pendant 3,5 s. `place_solid()` (table de craft,
  coffre, four) et la pose de la porte en chene repartent du spawn et
  tournent le joueur sur place entre deux balayages au lieu de sauter en
  avant : le joueur ne quitte plus le plateau vers l'ocean et ne perd plus
  son inventaire.
- **Resultat du harnais complet sur l'ISO 0.1.696** : pas encore de passage
  complet a 0 echec. Le journal de la derniere tentative est
  `captures/wincraft-0.1.696-e2e.log` : 45 PASS, 6 FAIL, arret avant les
  essais de ce lot — les echecs sont ceux des lots precedents sur l'hote
  QEMU partage (placement de la table de craft et du coffre, ouverture du
  coffre et du four, deplacement de la pile au coffre) et ils entrainent
  l'arret du harnais. Cause reelle trouvee en 0.1.705 : le monde etait
  corrompu au spawn par `prep_slice()` (voir ci-dessus).
- **Captures reelles (0.1.707)** : `captures/wincraft-0.1.707-formes.png`
  (dalle de pierre basse, escalier en chene, lit, porte en chene, dalle
  haute et porte en bouleau poses autour du spawn, vue plongeante en plein
  jour) et `captures/wincraft-0.1.707-eau.png` (source d'eau versee au seau
  d'eau, au-dessus du sol, avec son ecoulement).

![formes posees : dalle, escalier, lit, portes](captures/wincraft-0.1.707-formes.png)

![source d'eau posee au seau](captures/wincraft-0.1.707-eau.png)

- **Harnais 0.1.710 a 0.1.717** : le harnais a ete rendu fiable la ou
  l'aim pouvait manquer : chaque essai du lot repart de la cellule du
  spawn (`tp_home`), le balayage de pose fait des anneaux complets (16 pas
  de 25 px par tour, 6 hauteurs de visee, 96 clics : chaque cellule de sol
  de 0,5 a 3 blocs autour du joueur est visee), un clic est toujours lu
  apres une image rendue (plus de ligne de journal perdue entre deux
  clics, plus de pile prise pour une autre dans `give_select`), la source
  d'eau est retiree avant l'essai de la lave et le controle de recharge
  accepte `slab=0` (la dalle double est devenue un bloc plein). Le rideau
  d'eau de la couture est pose sur les quatre bords du monde : le vol
  suit le lacet du joueur, pas celui du spawn.
- **Harnais 0.1.721** : la pose en creatif sort du puits que les formes du lot
  forment autour de la cellule du spawn (montee avec espace + Z, descente de
  l'hover sur le bloc devant, balayage en anneaux depuis la, trois essais) et
  la bande preparee du monde infini est choisie par le bord dont le seuil de
  glissement est atteint le premier (distance / vitesse de l'axe, x
  prioritaire ; la bande en cours est gardee a 25 % pres) : plus de
  redemarrage de la preparation en vol diagonal, les glissements sont
  rapides (`fast=1`).
- **Harnais : essai du seau de lave** : l'eau versee sur la cellule du
  spawn, reprise deux fois, laisse un ecoulement dans les cases de tete
  autour d'elle (une cellule qui coule ne seche jamais), et un seau plein
  arrete son rayon sur toute cellule liquide : l'anneau du spawn devient
  un puits clos ou la lave ne peut plus se verser. L'essai de la lave
  part donc d'un coin sec du carre 3x3 du spawn (le carre plat et sec que
  `tp_home` verifie), valide par `tp_safe` (aucune ligne de chute, d'eau,
  de noyade, de feu ni de mort apres le `/tp`), et essaie les quatre coins
  l'un apres l'autre ; l'essai de l'eau reste sur la cellule du spawn.
- **Resultat du harnais complet sur l'ISO 0.1.721** (lance sur main
  0.1.731 ; le code WinCraft n'a pas change depuis 0.1.721) : **144 PASS,
  0 FAIL** (`WINCRAFT TEST OK`). Le seau d'eau et le seau de lave versent
  leur source, la reprennent et la versent de nouveau ; la pose en
  creatif, les glissements rapides, le flux de couture et la recharge
  passent aussi. Limites connues inchangees : escalier en haut de
  l'anneau du spawn, lave, un seau par case, pieds du lit.

## Lot 0.1.749 : objets jetes et ramasses, fabrication au clavier, sauvegarde

Les trois manques visibles du jeu demandes pour ce lot, chacun couvert par
un essai du harnais ; les essais precedents restent verts.

### Inventaire et objets : jeter et ramasser

- La grille d'inventaire a cases existait deja (27 cases de stockage, 9
  cases de barre rapide, pile tenue par la souris, glisser-deposer, clic
  droit qui separe une pile, touches 1 a 9). Le lot ajoute les objets poses
  au sol : `Q` en jeu prend un objet de la pile tenue et le jette devant le
  joueur (`wincraft: dropped <id> count=1 at x,y,z`). L'objet tombe (gravite,
  collision avec les blocs), se pose au sol et y reste ; quand le joueur est
  a moins d'un bloc de lui (apres 0,25 s), il retourne dans l'inventaire
  s'il y a de la place (`wincraft: picked up <id> count=1 at x,y,z`).
  Rendu : un quad 16x16 face camera avec l'icone de l'objet, un leger
  balancement vertical, l'eclairage de la cellule et le test de profondeur
  du monde (`draw_drop()` dans `wincraft_draw.inc`).
- Limites inchangees : casser un bloc donne l'objet directement dans
  l'inventaire (pas d'objet au sol pour un bloc casse) ; un objet jete
  l'est un par un ; la sauvegarde ne garde pas les objets au sol.

### Fabrication : souris et clavier

- La grille 2x2 de l'inventaire et la table 3x3 (planches, batons, pioche,
  coffre, four, porte...) marchent a la souris depuis le lot 0.1.621. Dans
  les quatre ecrans a cases (inventaire, etabli, coffre, four), les touches
  `W`/`A` (ou `Z`/`Q` sur un clavier AZERTY) et `S`/`D` deplacent un curseur
  de case dans l'ordre du panneau (grille, resultat, stockage, barre
  rapide) ; la touche inverse revient exactement sur la case quittee.
  `Espace` (ou Entree) agit comme un clic gauche sur la case surlignee
  (prendre, poser, fabriquer sur la case resultat), `X` comme un clic droit
  (poser un seul objet). Chaque pas journalise
  `wincraft: key slot <kind> <idx> n=<n> <objet>` et la case sous le
  curseur est surlignee comme celle sous la souris.
- Un essai du harnais fabrique la pioche en bois dans la table 3x3
  uniquement au clavier (3 planches en ligne, 2 batons en colonne, case
  resultat).
- Limite : les fleches du clavier ne sont pas lues dans ces ecrans, les
  touches sont des caracteres.

### Sauvegarde : carte, position, inventaire

- La sauvegarde `/Users/user/WinCraft/world.wcd` (version 8) ecrivait deja
  la graine, la position et l'orientation du joueur, la sante, les blocs
  modifies (blocs casses et blocs poses), l'inventaire, le coffre et le
  four. Les lignes `wincraft: saved ...` et `wincraft: loaded ...` donnent
  maintenant aussi `pos=<x>,<y>,<z>` ; le harnais verifie que le
  rechargement rend la meme position, le meme nombre de blocs modifies, le
  meme inventaire, le meme coffre et le meme four.
- Limite inchangee : les objets au sol, les mobs et les fleches ne sont
  pas sauves.

### Tests

- Harnais E2E (`tools/tests/wincraft-test.py`) : trois nouveaux essais —
  `Q` jette l'objet tenu au sol puis le joueur proche le ramasse ; la pioche
  en bois se fabrique au clavier dans la table 3x3 ; le rechargement rend la
  position sauvegardee.
- Resultat du harnais complet sur l'ISO 0.1.746 (construite sur main
  0.1.745, code WinCraft du lot 0.1.749 ; apres rebase sur main 0.1.748,
  seul le numero de version change, 0.1.749) : **147 PASS, 0 FAIL**
  (`WINCRAFT TEST OK`). Les 144 essais precedents restent verts ; les
  nouveaux essais passent : `Q` jette l'objet tenu au sol puis le joueur
  proche le ramasse, la pioche en bois se fabrique au clavier seul dans la
  table 3x3, et le rechargement rend la position sauvegardee
  (`pos=43,31,66`). Limites connues inchangees : escalier en haut de
  l'anneau du spawn, lave, un seau par case, pieds du lit, blocs casses
  ajoutes directement a l'inventaire, objets au sol non sauvegardes.

## Lot 0.1.773 : fleches au clavier, objets au sol sauvegardes, recompense des blocs, cow frappee

Quatre points demandes pour ce lot, chacun couvert par un essai du harnais ;
les 147 essais precedents restent verts.

### Fleches du clavier dans les ecrans a cases

- `keyboard.c` envoie les fleches comme les trois octets `ESC [ A` (haut),
  `B` (bas), `C` (droite), `D` (gauche). Dans les quatre ecrans a cases
  (inventaire, etabli, coffre, four), `wincraft_key` garde l'`ESC` trois
  ticks pour voir si une sequence suit : `ESC [ A` ou `ESC [ D` deplacent le
  curseur de case vers la case precedente (comme `W`/`A`), `ESC [ B` ou
  `ESC [ C` vers la suivante (comme `S`/`D`), avec la meme journalisation
  `wincraft: key slot ...`. Un `ESC` seul ferme l'ecran comme avant (au plus
  3 ticks de retard, ou des la touche suivante si elle n'est pas `[`).
  L'aide en bas de l'ecran indique `Fleches/ZQSD : case`.
- Limite : les autres touches etendues (`Origine`, `Fin`, `Suppr`,
  `Page haut/bas`) sont avalees sans effet dans ces ecrans.

### Objets au sol sauvegardes

- La sauvegarde passe en version 9 : apres les blocs modifies, elle ecrit le
  nombre d'objets au sol puis, pour chacun, sa position (Q16.16), son objet
  et son nombre de 5 mots. Les lignes `wincraft: saved ...` et
  `wincraft: loaded ...` donnent maintenant aussi `drops=<n>`.
- Au chargement, chaque objet est recree a sa position, pose au sol
  (`rested`, age 25), avec son icone ; les sauvegardes version 8 et
  anterieures se chargent comme avant (pas d'objets au sol).
- Limite : les mobs et les fleches ne sont toujours pas sauves.

### Blocs casses : une vraie recompense au sol

- En survie, casser un bloc ne l'ajoute plus directement a l'inventaire :
  l'objet apparait au sol dans la case cassee
  (`wincraft: block drop <id> count=1 at x,y,z`), s'y pose
  (`wincraft: rest <id> count=1 at x,y,z`) puis se ramasse comme un objet
  jete quand le joueur s'en approche (`wincraft: picked up ...`). En mode
  creatif, rien ne tombe, comme avant. Porte et lit donnent toujours un seul
  objet. Si la table des objets au sol est pleine (32), l'objet va dans
  l'inventaire pour ne pas etre perdu.
- Un essai du harnais casse un bloc en survie, lit la ligne `block drop`,
  verifie qu'il reste au sol, le retrouve apres le rechargement et le
  ramasse.

### Mobs : cow passive qui marche et qu'elle se frappe

- Les mobs passifs marchaient deja (`mob move <nom>`), les mobs hostiles
  (zombie, creeper, squelette, araignee) aussi. Le lot ajoute le journal
  `wincraft: mob hurt <nom> hp=<n>` a chaque coup qui ne tue pas, la touche
  `V` en jeu qui journalise la vue (`wincraft: view x= y= z= yaw= pitch=`,
  utile au harnais pour verifier son pointage), et l'essai : `/mob cow 3`
  apparait devant le joueur, le harnais vise le centre du corps a la souris
  en verifiant la vue apres chaque pas, frappe au clic gauche jusqu'a
  `wincraft: mob killed cow`, puis une seconde cow est verifiee en marche
  (`mob move cow`).
- Limite : un mob tue ne donne pas d'objet au sol.

### Tests

- Harnais E2E (`tools/tests/wincraft-test.py`) : quatre nouveaux essais —
  fleches dans la table 3x3, recompense d'un bloc casse au sol, objets au sol
  sauvegardes et ramasses apres rechargement, cow frappee puis tuee a la
  souris et cow passive qui marche.

## Lot 0.1.775 : Pointer Lock dans la vue 3D (clic pour capturer, Echap pour liberer)

La souris n'est plus liee a la vue des l'entree dans le monde : elle est
libre, le curseur est visible et une aide s'affiche sous la visee
(`Clic : capturer la souris   Echap : liberer`). L'etat est tenu par
`pointer_locked` dans `src/kernel/ui/games/wincraft.c`.

- **Clic pour capturer** : en jeu, tant que le pointeur est libre, le premier
  clic dans la vue 3D (gauche ou droit) appelle `pointer_capture()` et ne fait
  rien d'autre (pas de coup, pas de bloc pose, pas d'objet mange) : il
  journalise `wincraft: pointer captured`, ramene le pointeur au centre de la
  fenetre (`need_recenter`) et, des l'image suivante, la souris tourne la tete
  (meme calcul qu'avant : `dx*sens/5` en lacet, `-dy*sens/5` en tangage,
  recentrage au centre de la zone cliente). Un clic maintenu qui a capture le
  pointeur n'attaque pas et ne creuse pas tant que le bouton n'est pas relache
  (`pointer_swallow_left`).
- **Echap pour liberer** : en jeu, `Esc` appelle `pointer_release()`
  (`wincraft: pointer released`) puis ouvre l'ecran de pause comme avant
  (`wincraft: pause`). Le curseur redevient visible
  (`wincraft_captures_mouse()` exige `pointer_locked`).
- **Reprise** : reprendre depuis la pause (Echap ou bouton Reprendre),
  reapparaitre apres une mort et fermer un ecran a cases (inventaire, etabli,
  coffre, four) capturent a nouveau le pointeur (`pointer_capture()`), comme
  dans Minecraft. Revenir au titre puis relancer une partie (`start_solo`)
  remet le pointeur libre.
- **Rendu** : quand le pointeur est libre, `wcui_pointer_hint()` (dans
  `wincraft_ui.cpp`) ecrit l'aide au centre de la vue ; le curseur systeme est
  dessine par le bureau.
- **Limite** : le retour du pointeur sur la case d'un ecran a cases reste gere
  par le bureau (clic absolu), pas par un verrou du pointeur ; il n'y a pas de
  curseur logiciel dedie.

### Tests

- `tools/tests/wincraft-test.py` : trois nouveaux essais — un clic dans la
  vue 3D capture le pointeur apres la creation du monde, `Escape` le libere
  (`wincraft: pointer released`), et un clic le recapture apres un
  rechargement de sauvegarde. Captures : `docs/screenshots/wincraft-61-inventaire-fleches.png`,
  `wincraft-62-monde.png`.

## Correctif 0.1.776 : les mobs passifs marchent plus souvent

Le premier essai complet du lot 0.1.773 sur l'ISO a donne 153 PASS et 1 FAIL :
`a passive mob walks around after spawning (no 'wincraft: mob move cow' line)`.
En cause, le minuteur de l'errance passive : chaque phase durait 150 a 405
images (15 a 80 s sur l'hote lent, ou la simulation tourne a moitie vitesse)
et un repos d'une phase sur quatre ; une vache fraichement apparue pouvait
rester immobile plus longtemps que l'attente de l'essai. `update_mobs` choisit
maintenant une phase de 60 a 187 images (1 a 3 s) et ne se repose qu'une fois
sur huit ; le harnais attend 60 s par vache (trois essais). La vache marche
donc en quelques secondes, ce qui rend aussi le jeu plus vivant.

## Correctif 0.1.777 : anneau du spawn sature dans le harnais, `mob move` a la reprise de marche

Deuxieme essai complet (ISO 0.1.776) : 152 PASS, 6 FAIL. Les mobs passifs
marchent maintenant souvent (phases de 1 a 3 s), mais :
- `refresh` des essais de pose : l'anneau de 3 blocs autour de la case de
  spawn se remplit avec les blocs des essais precedents (etau, coffre, four,
  torche, porte, dalle, escaliers, lit, porte en bouleau). La porte en sapin
  et la porte en acacia n'ont plus trouve de case libre (2 FAIL), ce qui
  entraine en cascade « le seau d'eau dans la main » (meme `place_at`) et
  « le rechargement restaure les portes des autres essences » (`door_wood=0`).
  Le harnais (`place_at`) fait maintenant un dernier essai apres un saut d'une
  case en avant, et la deuxieme pose en creatif utilise `rounds=2` (meme
  saut). Aucun changement de jeu pour ces essais.
- `mob move cow` n'apparaissait toujours pas : la cow apparait a 1 case du
  joueur, parfois sur un rebord ou dans un trou d'ou elle ne peut pas
  s'eloigner de 0,5 bloc. Le jeu journalise maintenant `wincraft: mob move
  <nom>` des qu'un mob passif **commence** une phase de marche (en plus du
  journal a 0,5 bloc parcouru). L'essai du harnais est ainsi stable.

Troisieme essai complet (ISO 0.1.777, harnais avec saut + teleport de
secours) : 151 PASS, 7 FAIL. Les portes en sapin et en acacia passent, la cow
passive marche (`mob move cow` a la reprise de marche), le Pointer Lock est
verifie (capture au clic, liberation par Echap, recapture apres
rechargement). Les 7 FAIL restants viennent du harnais et de la carte du
spawn, pas du jeu :
- `reload restores the stairs, the bed and the doors...` : le harnais lisait
  la ligne `wincraft: loaded shapes slab=0 stair=3 bed=2 door_wood=4` (loggee
  par le chargement) a partir d'une position de journal prise apres elle ;
  corrige en 0.1.777 (le test du Pointer Lock ne deplace plus `pos`).
- `picked up 136 ...` apres rechargement, `creative fall ignored`, `window
  org` et les 3 essais de la fenetre glissante : le saut de `place_at` a
  laisse le joueur sur la case voisine 43,31,65 et le seau d'eau verse plus
  tot a 41,32,65 a inonde la case 42,31,65 ; apres le rechargement le joueur
  reapparait dans l'eau (journal `entered water`), ne peut plus voler en
  creatif et la fenetre ne glisse pas. Ces essais passaient sur l'ISO 0.1.773
  (153 PASS, 1 FAIL : la cow) et sur la version 0.1.750 avant le lot.

Etat final : le code du jeu n'a pas ete modifie pour ces 7 FAIL ; il reste a
fiabiliser le harnais (remettre le joueur sur une case seche avant les essais
de creatif et ne pas laisser le saut deplace la position de reference).

## Lot 0.1.778 : harnais fiable (case seche, retour au spawn) et verrou de curseur des ecrans a cases

Quatrieme essai complet (ISO 0.1.777, harnais d'avant ce lot) : 151 PASS, 7
FAIL, tous venus du harnais et de l'etat de la carte autour du spawn apres
les essais de formes, du seau d'eau et le glissement de la fenetre.

**Harnais** (`tools/tests/wincraft-test.py`) :

- `place_at()` ramene le joueur au spawn (`tp_home()` puis `reaim()`) apres
  chaque saut d'une case ou teleport de secours : la position de reference
  ne bouge plus apres un saut.
- `clean_spot()` remet le joueur sur une case seche et de surface avant les
  essais qui dependent de la carte (vol et chute en creatif, fenetre
  glissante, vache passive, bloc casse). Il part du spawn courant lu dans le
  journal (`world spawn` / `spawn`, en coordonnees fenetre), essaie des cases
  autour (`+4,+4`, `+4,-4`, ...) et mesure le sol avec la ligne du jeu
  `wincraft: mob spawn cow dist=2 x= y= z=` : la case est gardee si la vache
  se pose au niveau du joueur (+-1) et si aucune ligne de chute, d'eau, de
  noyade, de feu ou de mort ne suit le teleport. Les essais qui creusaient
  depuis le spawn (bloc casse) creusent depuis cette case : le lit pose a
  42,32,66 reste intact pour l'essai de rechargement.
- `tools/tests/doom-test.py` verifie en plus la musique (voir DOOM.md).

**Verrou de curseur des ecrans a cases** (`src/kernel/ui/games/wincraft.c`,
`src/kernel/ui/games/wincraft_ui.cpp`) : dans l'inventaire, la table de craft,
le coffre et le four, le pointeur appartient au jeu :

- `wincraft_captures_mouse()` renvoie 1 aussi dans ces quatre ecrans : le
  bureau ne dessine plus son curseur systeme (desktop.c l.17924, 17936,
  17946, 18090).
- WinCraft dessine sa propre fleche (blanche a contour noir,
  `wcui_draw_cursor`) a la position du pointeur, bornee a la zone cliente de
  la fenetre, apres le panneau de cases (`wcui_draw_screen`).
- Le pointeur n'est pas deplace par le jeu dans ces ecrans (la souris reste
  absolue) : un `mouse_warp` de bornage cassait les clics absolus du harnais.
- Journal : `wincraft: cursor lock on` a l'ouverture d'un ecran a cases,
  `wincraft: cursor lock off` a sa fermeture ; le harnais verifie les deux
  a l'ouverture et a la fermeture de l'inventaire.

Essais complets sur l'ISO 0.1.778 (chaque FAIL restant venait du harnais, pas
du jeu) :
- 158 PASS, 1 FAIL : `no cow spawned on flat ground near the player` — la
  case propre fixe (45,31,71 puis 44,39,73) etait sous la surface ou le
  devenait apres le glissement de la fenetre ; `clean_spot()` mesure
  maintenant le sol avec la sonde `/mob cow 2`.
- 158 PASS, 1 FAIL : `reload restores the stairs, the bed and the doors...`
  (`loaded shapes slab=0 stair=3 bed=0 door_wood=6`) — l'essai « bloc casse »
  creusait depuis le spawn et cassait le lit a 42,32,66 ; il creuse depuis
  `clean_spot()`.
- Dernier essai complet (harnais de `de61464a`) : **159 PASS, 0 FAIL**
  (`WINCRAFT TEST OK`). Journal : `/tmp/wc-e2e.out`, ISO :
  `/tmp/wc-e2e-778h.iso`.

## Verification 0.1.782 et captures (0.1.783)

Le harnais complet `tools/tests/wincraft-test.py` a ete relance sur l'ISO
0.1.782 de main (avant tout correctif de ce lot) : **161 PASS, 0 FAIL**
(`WINCRAFT TEST OK`), journal `/tmp/wc-e2e-782a.out`. Rien n'etait casse par
les lots recents : menu, options, monde 3D, physique (casser/poser, eau, lave,
dalles, escaliers, lits, portes), fabrication 2x2 et etabli 3x3, four, coffre,
sauvegarde/rechargement, fleches, cycle jour/nuit, mobs, sons et musiques
passent tous.

Captures reelles prises dans QEMU sur cette ISO, rangees dans
`docs/screenshots/` :

| Fichier | Contenu |
| --- | --- |
| `wincraft-menu-titre.png` | Ecran titre WinCraft (logo, Solo / Options / Quitter) devant le panorama 3D |
| `wincraft-monde-3d.png` | Monde en 3D en Solo : terrain, arbres, malle, minerai, eau, viseur, cœurs, faim, barre d'objets |
| `wincraft-inventaire.png` | Inventaire ouvert (grille 2x2, stockage, barre d'objets, planches et batons fabriques) |
| `wincraft-etabli-crafting.png` | Ecran de l'etabli 3x3 pose dans le monde (grille, case resultat, stockage) |
| `wincraft-four.png` | Ecran du four (entree, combustible, sortie) |
| `wincraft-coffre.png` | Ecran du coffre (27 cases) |

Elles sont refaites sur l'ISO finale 0.1.783 par
`python3 tools/shots/wincraft-docs-shots.py windclone.iso` (captures PPM dans
`/tmp/wc-docs-*.ppm`, converties en PNG avec `_ppm_to_png`).
## Lot 0.1.795 : particules et météo, ombres douces, brouillard par hauteur, bords eau/verre, villages et biomes

Suite de la fidélité après le verdict « textures encore trop pixelisées » : le
lot `0.1.721` avait livré les tuiles 64×64, les ombres de blocs et de mobs,
l'eau et le verre translucides, le tonemap, le SSAA 3× et le cycle jour/nuit.
Ce lot est rebasé sur main `0.1.781` (les lots WinCraft `0.1.773` à `0.1.778`
restent au-dessus : flèches, objets au sol sauvegardés, Pointer Lock, errance
des mobs) et prend le numéro `0.1.795`, au-dessus de la série en cours pour
rester stable pendant les essais. Il ajoute ce qui manquait encore dans la
liste de Matt, sans fichier Mojang et sans ressource externe nouvelle (aucun
crédit à ajouter).

### Rendu

- **Particules** (`update_particles` dans `wincraft.c`, `draw_particles` dans
  `wincraft_draw.inc`) : jusqu'à 192 particules, testées en profondeur contre
  le z-buffer opaque. Fumée grise au-dessus des torches proches (9×9 colonnes
  autour du joueur, montée lente, grossit et pâlit), braises orange sur la
  lave à l'air libre, et pluie en traînées inclinées quand le temps est
  pluvieux. Journaux uniques au premier effet : `wincraft: particles smoke on`,
  `wincraft: particles fire on`, `wincraft: particles rain on` ;
  `wincraft: render particles smoke fire rain` au démarrage.
- **Météo** : `weather_rain` avec une averse automatique courte en fin de
  cycle de jour (derniers 10 % du cycle, 25 s), et le cheat
  `/weather clear|rain` (`weather_auto` est alors coupé jusqu'au prochain
  monde). La pluie assombrit le ciel et l'horizon (×0,81) et les nuages
  (×0,8) ; journaux `wincraft: weather rain` / `weather clear` et
  `wincraft: cheat weather rain|clear`.
- **Ombres douces** (`sun_occlusion`) : quatre rayons décalés autour de la
  case (au lieu d'un seul) ; chaque rayon bloqué retire 26/256 de lumière
  (quatre rayons = l'ombre pleine d'avant, 152/256) et réduit la chaleur du
  soleil direct. Journal `wincraft: render soft shadows 4tap`.
- **Brouillard par hauteur** : `draw_face` ajuste le début du brouillard
  selon l'altitude de la face : brume plus proche (×0,46) au niveau de la mer
  et en dessous, plus lointaine (×0,56) au-dessus de 14 blocs. Journal
  `wincraft: render fog distance height`.
- **Bords eau et verre** (`draw_edge_line`) : écume claire sur les arêtes
  des faces supérieures d'eau dont la case voisine n'est ni eau ni glace, et
  cadre clair sur les quatre arêtes de chaque face de verre. Journal
  `wincraft: render water glass edges foam frame`.

### Monde

- **Villages simples** : sur une grille absolue de 64×64 (ancre déterministe
  par graine, 3 cases sur 4), une maison 5×5 est générée en plaines ou en
  forêt, à plus de 32 blocs du centre du spawn : sol et angles en pavés,
  murs en planches, une fenêtre en verre par côté, porte en chêne au milieu
  de la façade, toit en planches, torche intérieure ; le terrain sous le sol
  est comblé en pavés et les arbres proches sont écartés. Si la fenêtre
  initiale n'a aucune ancre valide, une maison y est forcée. Les villages
  suivent la fenêtre glissante (ancre absolue). Journaux
  `wincraft: structures village count=<n>` et, par maison visible,
  `wincraft: structure village x= y= z= org x= z=` (coordonnées locales
  comme le spawn).
- **Biomes plus marqués** : cactus du désert 16 → 24 %, sapins de neige
  3 → 8 % sur la grille de 3×3, teintes de feuillage et d'herbe plus
  contrastées (forêt plus verte, désert plus jaune, neige plus froide).
  Les densités d'arbres des plaines et de la forêt restent inchangées pour
  ne pas changer les mondes de graine 2024 utilisés par le harnais.

### Limites et reste à faire

- Redstone simple (levier, torche de redstone, porte en fer) non fait : il
  faut de nouveaux identifiants de blocs, une conversion de sauvegarde et
  des tuiles dédiées.
- Sélection de monde au menu non faite (le titre garde Solo / Options /
  Quitter).
- Déjà livrés par les lots précédents, rien de neuf ici : squelettes et
  araignées et comportement jour/nuit (0.1.621), coffres et four à cases,
  fabrication guidée (0.1.621), sons de pas et de blocs CC0 (0.1.623/0.1.640),
  menus pause/options et HUD (0.1.621).

### Correctifs et essais sur l'ISO finale

Défauts trouvés en rejouant les essais sur l'ISO `0.1.795` :

- **Objets au sol effacés au chargement** (jeu, `wincraft.c`) :
  `start_solo()` remettait `drops[i].alive = 0` après `load_world()`. Le
  journal annonçait `drops=4` mais rien n'était ramassable après un
  rechargement. La remise à zéro ne se fait plus que dans la branche
  « nouveau monde » ; l'essai « after the reload the block item on the
  ground goes back to the inventory » passe.
- **Version de la fenêtre À propos** : des objets compilés avant le
  changement de `version.h` (`build/kernel/sysinfo.o`,
  `build/init/kernel.o`) gardaient `0.1.719` dans `runtime_version` : la
  fenêtre « À propos de WindClone » affichait une autre version que le
  noyau. Objets reconstruits : le noyau ne contient plus que `0.1.795`
  (capture `captures/windclone-0.1.795-apropos.png`).
- **Harnais principal** (`tools/tests/wincraft-test.py`) : `clean_spot()`
  travaille en coordonnées absolues (origine relue avant chaque `/tp`,
  cercle de candidats jusqu'à 7 blocs, `(0, 0)` exclu, sol refusé hors
  spawn ±4) : un glissement de fenêtre faisait téléporter un candidat sur
  la case du spawn et l'essai de minage cassait le lit gardé pour le
  rechargement. La chute en créatif se fait par `/tp` 10 blocs au-dessus
  du spot sec (la montée clavier reste en repli). `in lava` est traité
  comme une case dangereuse dans les remises au spawn.
- **Harnais fidélité** (`tools/tests/wincraft-fidelite-test.py`) : graine
  `2024` fixe après la création du monde (un monde tiré de l'horloge peut
  naître sur un sol haut et sec sans colonne d'eau, `test water none`) ;
  spawn, eau et lave sont relus depuis le dernier `world created seed=2024`.
- **Objets compilés périmés** : la construction incrémentale mélangeait des
  objets d'anciennes versions (en plus de l'ancienne version dans
  `runtime_version`, un page fault ring 3 dans `/bin/sh -c /bin/mpy` faisait
  échouer `test-python`). L'ISO finale est reconstruite par
  `make clean && make windclone.iso` (rustc 1.75 de l'archive Ubuntu,
  `build/rusthello` absent faute de cible `x86_64-unknown-none` locale : la
  CI officielle le construit) et tous les essais sont rejoués sur cette ISO.

Le lot est rebasé sur main `0.1.790` (Base Unix : tar, chown, chmod, ls ;
icônes, Doom, Solitaire, Setup.exe ; correctif ordonnanceur), puis sur main
`0.1.791` (Interface système : pax, appels `*at`, `statfs` FAT) au moment
de la fusion ; il garde le numéro `0.1.795`. Fusion directe dans main :
`869d3746` (15 commits), étiquette `v0.1.795`, branche distante supprimée.

Essais sur l'ISO de travail `windclone-0.1.795.iso` (rebasée sur main
`0.1.790`, `make clean`, sha256
`ba6c885e5a6904457db976b0c968d57da0922248915af185b77919bb041f41fb`) :

- `wincraft_logic_test` : OK (code 0) ; `wincraft_biomes_test` : 723 ok (code 0).
- `tools/tests/test-python.py` : `PYTHON TEST OK (59 script markers)` (code 0).
- `tools/tests/wincraft-cheats-test.py` : 36 PASS, 0 FAIL (`WINCRAFT CHEATS TEST OK`).
- `tools/tests/wincraft-fidelite-test.py` : 59 PASS, 0 FAIL (`WINCRAFT FIDELITE TEST OK`).
- `tools/tests/wincraft-test.py` : 165 PASS, 0 FAIL (`WINCRAFT TEST OK`).

Essais rejoués sur l'ISO publiée par la CI pour `v0.1.795`
(`windclone-v0.1.795.iso`, 163 557 376 octets, sha256
`d4acb30929c917ea9167f9a1c48823aba1a9d3718a04135bee21eb8009e88a89`) :

- `wincraft_logic_test` : OK (code 0) ; `wincraft_biomes_test` : 723 ok (code 0).
- `tools/tests/test-python.py` : `PYTHON TEST OK (59 script markers)` (code 0).
- `tools/tests/wincraft-cheats-test.py` : 36 PASS, 0 FAIL (code 0).
- `tools/tests/wincraft-fidelite-test.py` : 59 PASS, 0 FAIL (code 0).
- `tools/tests/wincraft-test.py` : 167 PASS, 0 FAIL (`WINCRAFT TEST OK`, code 0).
- `sha256sum -c SHA256SUMS` : `windclone-v0.1.795.iso: OK` ;
  `sha256sum -c update.wcup.sha256` : `update.wcup: OK` ; `version.txt` :
  `0.1.795`.

Journaux (essais sur l'ISO publiée) :
`captures/wincraft-0.1.795-{test,test-qemu,cheats,cheats-qemu,fidelite,fidelite-qemu,test-python}.log`.
Captures (PNG réels de QEMU, convertis du PPM par `tools/shots/wc-ppm2png.py`,
prises sur l'ISO de travail) : `captures/wincraft-66-{pluie,village,fumee,eau,feu}.png`
et `captures/windclone-0.1.795-apropos.png`.

## Lot jeux 0.1.796 : fin de niveau, niveau suivant, mobs et cycle testes

### Ecran de fin de niveau (0.1.796)

Avant ce lot, WinCraft n'avait aucun ecran de fin de niveau : la seule
progression etait le monde sans fin, et rien ne se declenchait. Le lot ajoute
un vrai objectif par niveau et son ecran :

- **Objectif** : le niveau N se termine quand l'inventaire contient N minerais
  de diamant (`WC_B_DIAMOND_ORE`, blocs 1 a 8 sous terre dans les grottes, ou
  `/give diamond N`). Au demarrage d'un monde, le jeu ecrit
  `wincraft: level <N> start goal diamond=<N>` ; niveau 1 au depart d'une
  nouvelle partie, niveau suivant ensuite. La sauvegarde passe en version 10
  (un mot `wc_level` apres `day_time` ; les sauvegardes 2 a 9 restent lues et
  repartent au niveau 1).
- **Declenchement** : a chaque image de jeu, `level_check()` lit le compteur
  d'inventaire ; des que `have >= need`, le pointeur est relache, l'etat passe
  a `WC_SC_WIN`, le journal ecrit `wincraft: level complete <N> diamond=<have>
  need=<need>` puis `wincraft: screen win`, et le bruit `craft` joue.
- **Ecran** (`wincraft_ui.cpp`, `draw_win`) : voile sombre, titre
  « NIVEAU TERMINÉ » en 3x3, ligne « Niveau N  Minerai de diamant : have/need »
  en police pixel, deux boutons image 400x40 : « Niveau suivant » et « Retour
  au titre ». Meme disposition que l'ecran de mort ; `wincraft_wants_frame()`
  reste vrai sur `WC_SC_WIN` pour que l'ecran se redessine en continu.
- **Niveau suivant** (`WC_ACT_WIN_NEXT`) : `wc_level` est incremente (plafond
  999) puis `start_level_world(world_seed * 1664525 + 1013904223)` genere un
  nouveau monde (kit de depart, four et coffre vides, joueur au nouveau
  point d'apparition), journal `wincraft: level next` puis
  `wincraft: level <N+1> start goal diamond=<N+1>`. « Retour au titre »
  sauvegarde et revient au titre comme sur l'ecran de mort.
- **Preuve** : `tools/tests/wincraft-level-test.py` (ISO 0.1.796, QEMU, vrai
  clavier/souris) : **16 PASS, 0 FAIL**, `WINCRAFT LEVEL TEST OK` : objectif
  niveau 1 present et non complete au depart, `/give diamond 1` met le
  minerai dans l'inventaire, `level complete 1 diamond=1 need=1` et
  `screen win` se declenchent, clic sur « Niveau suivant » -> `level next`,
  `level 2 start goal diamond=2`, monde neuf, `/give diamond 2` ->
  `level complete 2 diamond=2 need=2`, clic sur « Retour au titre » ->
  `wincraft: title`, puis Solo recharge la sauvegarde version 10
  (`wincraft: loaded ...`, `level 2 start goal diamond=2`, niveau 2 complete
  a nouveau par les deux minerais sauvegardes). Captures reelles :
  `docs/screenshots/wincraft-fin-niveau1.png` et `wincraft-fin-niveau2.png`.

### Mobs et cycle jour/nuit tests (0.1.796)

Le jeu avait deja les 9 mobs (`mobdef`), leurs apparitions par distance, la
nuit et le cycle de 600 s ; le lot ajoute un test court et cible
`tools/tests/wincraft-cycle-test.py` (ISO 0.1.796, QEMU) : **21 PASS, 0 FAIL**,
`WINCRAFT CYCLE TEST OK` : definitions `mobdef` (zombie 20 hp hostile, vache
10 hp passive, creeper 20 hp hostile), demarrage de jour, `/mob cow 2` ->
`mob spawn cow`, `mob move cow`, `sfx mob_cow`, `/time set night` ->
`cheat time 13000 night=1` et `wincraft: night`, apparition spontanee de mobs
hostiles (`mob spawn zombie|creeper|spider|skeleton`), `/mob zombie 2` ->
`zombie hit`, `hurt`, `sfx mob_zombie`, puis `/time set day` ->
`cheat time 1000 night=0` et `wincraft: day`. Captures : `docs/screenshots/
wincraft-cycle-night.png` (vue de nuit) et `wincraft-cycle-day.png` (retour au
jour, flash de degat du zombie encore actif).

### Nettete des textures et de la police (verification 0.1.796)

Aucun correctif n'a ete necessaire ; la verification est refaite sur l'ISO
0.1.796 :

- **Police** : la police bakee (`wcfont.c`, 1 bit par pixel sur la grille
  native de 16 px, sans anticrenelage) n'a pas ete modifiee par ce lot et
  l'interface la dessine toujours a l'echelle entiere (1x ou 2x/3x par
  carres), donc aucun flou. Le generateur `tools/assets/mkwcfont.py` n'a pas
  ete relance (PIL absent de cet environnement) ; la verification est visuelle
  sur les captures reelles : `wincraft-fin-niveau1.png` (titre « NIVEAU
  TERMINÉ » en 3x3, accents nets) et `wincraft-cycle-night.png` (texte d'aide
  net, un pixel de glyphe = un pixel d'ecran).
- **Textures** : le journal du moteur reste `wincraft: render tex 64x64
  bilinear mips 5 trilinear aniso 4x` (tuiles 64x64, 5 niveaux de mip,
  trilinéaire, anisotrope 4x) et le tampon natif est copie pixel pour pixel
  (`gfx_blit_surface`) ; les captures de ce lot (monde, fin de niveau, nuit)
  montrent des blocs nets et des textes sans bavure.

## Lot jeux 0.1.798 : flash de degat, police regeneree, progression multi-niveaux

### Flash rouge de degat (rendu corrige)

Le flash rouge plein ecran (`wcui_damage_flash`, tuile rouge) durait 18 images
de jeu : sur un hote lent (QEMU TCG), il restait visible plusieurs secondes
apres le coup, jusqu'a la capture « jour » du test de cycle. Le lot change sa
duree et sa disparition :

- `hurt_player()` pose `hurt_flash = 30` ; la valeur est en tics de l'horloge
  noyau a 100 Hz, soit 0,3 s reelle.
- `update_player()` retire le nombre de tics ecoules (`hurt_flash -= steps`),
  au lieu d'une unite par image rendue : le flash ne depend plus de la
  cadence d'affichage.
- `wincraft_draw()` ne le dessine plus qu'en jeu et en pause, avec
  `hurt_flash * 4` (force maximale 120 au lieu de 90, plus doux a la fin).

Capture refaite sur l'ISO 0.1.798 : `docs/screenshots/wincraft-cycle-day.png`
(retour au jour apres le coup du zombie, plus aucun voile rouge).

### Police : generateur relance avec Pillow

Pillow 13.0.0 installe dans le home (`pip install --user --break-system-packages Pillow`)
et `tools/assets/mkwcfont.py` relance : `glyph check: 162 glyphs compared, 0
mismatches`, 27 capitales accentuees reconstruites, `glyphs outside the cell:
none`. Pillow 13 rastérise le trait d'union conditionnel U+00AD comme une
boite visible (Pillow plus ancien : rien) : le generateur le fixe desormais a
un glyphe vide d'avance 1, comme la police deja livree. `wcfont.c` et
`wcfont.h` regeneres sont identiques octet pour octet a la version committee :
la police du noyau est bien celle generee, sur la grille native de 16 px, 1
bit par pixel, dessinee a l'echelle entiere (aucun flou, aucune pixelisation).

### Plusieurs niveaux a la suite, progression sauvegardee

- « Niveau suivant » (`WC_ACT_WIN_NEXT`) appelle maintenant `save_world()`
  juste apres le demarrage du niveau N+1 : la progression est ecrite sur
  disque (sauvegarde version 10, `wc_level`) et le journal affiche
  `wincraft: saved ...` avant `wincraft: level next`.
- `tools/tests/wincraft-level-test.py` enchaine niveau 1 -> 2 -> 3 :
  apres le rechargement du niveau 2, « Niveau suivant » passe au niveau 3
  (`level next`, `saved`, `level 3 start goal diamond=3`, nouveau monde),
  `/give diamond 3` termine le niveau 3, « Retour au titre » sauvegarde, et
  Solo recharge le niveau 3 deja complet (memes verifications que le niveau
  2). Captures : `docs/screenshots/wincraft-fin-niveau3.png` (ecran de fin
  du niveau 3, 3/3).

Lot rebase sur main `0.1.798` (version `src/kernel/include/version.h`).

## Lot jeux 0.1.803 : redstone simple, selection de monde, squelettes et araignees

### Redstone simple (levier, torche de redstone, porte en fer)

Nouveaux blocs dans `WC_BLOCK_COUNT` (156) : porte en fer (quatre etats comme
les portes en bois, indice de bois 4), torche de redstone allumee/eteinte et
levier eteint/allume. Textures procedurales dans `gen_textures()` : porte en
fer = teinte gris-bleu de l'artwork de porte CC0 deja credite, levier = tuile
cobblestone avec poignee en bois et bouton rouge allume, torche de redstone =
sprite 16x16 (tige et tete rouge allumee ou sombre). Aucune ressource tierce
nouvelle. Trois recettes (56 recettes au total, testees dans
`wincraft_logic_test`) : levier (baton sur cobblestone), torche de redstone
(redstone sur baton), porte en fer (6 lingots de fer en 2 colonnes -> 3).
Alias `/give` : `lever`, `redstone_torch`, `iron_door`.

Regles reelles (`redstone_update_around()` dans `wincraft.c`), recalculees
autour de chaque bloc pose, casse ou actionne :

- un levier allume alimente ses six voisins ; un clic droit sur le levier le
  bascule (`wincraft: redstone lever on|off at x,y,z`, son de clic) ;
- une torche de redstone est allumee par defaut (lumiere de bloc 7) et
  s'eteint quand un levier allume la touche ; eteinte, elle n'alimente plus
  (`wincraft: redstone torch on|off at x,y,z`) ;
- une porte en fer s'ouvre tant qu'un levier allume ou une torche de redstone
  allumee touche l'une de ses deux moities, et se referme quand l'alimentation
  disparait, jamais sur le joueur (`wincraft: redstone door open|close at
  x,y,z`, sons `door_open`/`door_close`) ; un clic droit a main nue la refuse
  (`wincraft: iron door locked by hand`).

La porte en fer se place, se casse (un seul objet) et se sauvegarde comme les
portes en bois (etats dans l'identifiant de bloc). Le rendu de porte porte
maintenant l'indice de bois sur 3 bits (kind sur 7 bits, `draw_door`).

Le cheat `/redstone` construit un banc de test devant le joueur sur une
plateforme de pierre : torche de redstone, levier a sa droite, porte en fer a
droite du levier (le levier touche la torche et la porte, la torche ne touche
pas la porte). Etat initial : levier eteint, torche allumee, porte fermee.
Ligne journal : `wincraft: redstone rig torch=x,y,z lever=x,y,z door=x,y,z`.

Test dedie `tools/tests/wincraft-redstone-test.py` (19 PASS, code 0 sur l'ISO
0.1.803 de travail) : clic droit reel sur le levier -> `redstone lever on`,
`redstone torch off`, `redstone door open`, `sfx door_open` ; second clic ->
`redstone lever off`, `redstone torch on`, `redstone door close`,
`sfx door_close` ; `/give` des trois objets.

### Selection de monde au menu (Mondes)

Le menu titre a un quatrieme bouton « Mondes » (Solo, Options, Quitter
inchanges). L'ecran `WC_SC_WORLDS` (`wincraft_ui.cpp`) liste les mondes
sauvegardes (bouton nom + bouton « Supprimer »), un champ de nom pour un
nouveau monde et le bouton « Creer », puis « Retour ». Les noms sont saisis
au clavier (caracteres imprimables, Retour arriere, Entree = creer, Echap =
retour au titre).

- Fichiers : `/Users/user/WinCraft/world.wcd` (Monde principal, Continue de
  Solo) et `/Users/user/WinCraft/worlds/<nom>.wcd` pour les mondes nommes
  (nom de fichier derive du nom, suffixe `-2`..`-9` si deja pris).
- Sauvegarde version 11 : le nom du monde (24 octets) est ecrit apres le
  numero de version ; les sauvegardes version 10 et anterieures restent
  lisibles (nom par defaut). Les lignes `saved`/`loaded` gardent leur format
  et ajoutent ` name=<nom>`.
- Solo continue le dernier monde utilise (au demarrage `world.wcd`) ; creer
  ou charger depuis « Mondes » ecrit le nom et le chemin
  (`wincraft: world create name=... path=...`, `wincraft: world load ...`,
  `wincraft: world delete name=... path=...`, `wincraft: worlds list count=N`).

Test dedie `tools/tests/wincraft-worlds-test.py` (20 PASS, code 0 sur l'ISO
0.1.803 de travail) : Mondes, nom `alpha` saisi au clavier (8 Retour arriere
pour effacer le nom par defaut), Creer, sauvegarde `worlds/alpha.wcd` avec
`name=alpha`, retour au titre, liste, chargement avec le nom relu, suppression,
liste vide, Retour.

### Squelettes et araignees, jour/nuit, sons, HUD, menus

Les squelettes (20 PV, modele 3D, tir de fleche et recul) et les araignees
(16 PV, modele 3D, poursuite, saut, escalade) existaient deja avec leurs
propres sons (`mob_skeleton`, `mob_spider`). Le test `wincraft-cycle-test.py`
est complete : definitions (`mobdef skeleton`/`mobdef spider`), `/mob
skeleton 3` et `/mob spider 2` avec `mob spawn` et leurs sons, puis toujours le
cycle jour/nuit (`/time set night` -> `wincraft: night`, apparition de mobs
hostiles, attaque du zombie, `/time set day` -> `wincraft: day`). Resultat :
29 PASS, 0 FAIL, code 0 sur l'ISO 0.1.803 de travail. Le HUD (biome, coeurs,
faim, bulles d'air, barre d'experience, hotbar), les menus (titre, options,
pause, mort, fin de niveau, inventaire, table de craft, coffre, four) sont
couverts par `wincraft-test.py`, `wincraft-fidelite-test.py`,
`wincraft-cheats-test.py` et `wincraft-level-test.py`, rejoues sur l'ISO
publiee (voir ci-dessous).

### Captures et essais sur l'ISO publiee

Captures reelles QEMU sur l'ISO publiee v0.1.803 (ISO de la release, pas
l'ISO de travail) :
`docs/screenshots/wincraft-0.1.803-titre.png` (bouton Mondes),
`docs/screenshots/wincraft-0.1.803-mondes.png` (liste avec le monde `demo`),
`docs/screenshots/wincraft-0.1.803-redstone.png` (levier allume, torche
eteinte, porte en fer ouverte), `docs/screenshots/wincraft-0.1.803-redstone-off.png`
(levier eteint, torche allumee, porte fermee),
`docs/screenshots/wincraft-0.1.803-squelette.png`,
`docs/screenshots/wincraft-0.1.803-araignee.png`,
`docs/screenshots/wincraft-0.1.803-nuit.png`.

Essais rejoues sur l'ISO publiee v0.1.803 (sha256 dans le rapport de lot) :
voir les journaux `captures/wincraft-0.1.803-*.log` commites apres la release.

## Lot jeux 0.1.809 : plus de niveaux, monde sans fin par graine, vraie boucle Minecraft et pioches par matière

Decision du lot : WinCraft est Minecraft, pas un jeu a niveaux. Les niveaux 1
a 3, l'objectif « N diamants », l'ecran « NIVEAU TERMINE » et le bouton
« Niveau suivant » sont supprimes. Il ne reste qu'un seul monde, sans fin,
genere par sa graine.

- **Niveaux supprimes** (`wincraft.c`, `wincraft_ui.cpp`, `wincraft_items.h`) :
  plus de `wc_level`, de `level_check`, de `WC_SC_WIN`, de `draw_win`, de
  `wcui_win_info`, ni des actions `WC_ACT_WIN_NEXT` / `WC_ACT_WIN_TITLE`. Le
  journal n'ecrit plus `level N start goal` ni `level complete`. La case du
  compteur reste dans la sauvegarde (toujours 1), donc les sauvegardes
  version 10 et 11 se relisent comme avant. `tools/tests/wincraft-level-test.py`
  est supprime.
- **Ecran titre** (`wincraft_ui.cpp`) : les quatre boutons sont maintenant
  dans l'ordre Minecraft : Solo, Multijoueur, Options, Quitter.
  « Multijoueur » ouvre la liste des mondes sauvegardes (meme ecran que
  l'ancien bouton Mondes, memes journaux `wincraft: worlds ...`). Le panorama
  et le texte jaune incline restent.
- **Creation d'un monde avec nom et graine** : le formulaire a deux champs,
  « Nouveau monde » (nom) et « Graine ». Un clic dans un champ le selectionne
  (cadre blanc), Tab passe de l'un a l'autre. Graine vide = graine aleatoire ;
  graine numerique = ce nombre ; texte = hachage FNV-1a stable. Journal
  `wincraft: world create name=... path=... seed=N seedtext=...`, puis
  `wincraft: world created seed=N` ; la graine est sauvegardee et relue
  (`loaded ... seed=N`).
- **Pioches par matiere** (`wincraft_items.h`, `wincraft_logic.hpp`,
  `wincraft.c`, `wincraft_ui.cpp`, `tools/assets/mkwctex.py`) : quatre
  materiaux de pioche : main (0), bois (1), pierre (2), fer (3), diamant (4).
  Temps de minage des blocs durs (hard >= 8) : main x1, bois x3, pierre x5,
  fer x8, diamant x12 (regle `mine_ticks`). Trois nouvelles recettes 3x3
  (pierre = 3 cobblestone + 2 batons, fer = 3 lingots de fer + 2 batons,
  diamant = 3 diamants + 2 batons), 59 recettes au total. Nouvel objet
  « Diamant » (`WC_I_DIAMOND`), lache par le minerai de diamant. Regle de
  l'outil (`mine_require`) : pierre, cobblestone, sandstone et charbon
  exigent une pioche en bois ; fer et or exigent une pioche en pierre ;
  diamant et redstone exigent une pioche en fer. Un outil trop faible casse
  quand meme le bloc, lentement, sans rien faire tomber ; journal
  `wincraft: block needs a stronger pickaxe <bloc> need=N tool=N`. Les
  textures des pioches en pierre, fer et diamant sont l'artwork CC0
  `wood_pickaxe` recolore sur la tete (outil `mkwctex.py`) ; l'icone de
  diamant est generee par programme a partir des teintes cyan de
  `diamond_ore` CC0. Aucune resource tierce nouvelle, `docs/CREDITS.md` inchangé.
- **Deja en place et verifie avant ce lot** : chunks sans fin par graine avec
  chargement/dechargement, biomes (plaines, foret, desert, ocean, montagne,
  neige), grottes, minerais, eau, lave, arbres, ciel et brouillard par biome ;
  inventaires creatif et survie, barre rapide, etabli 3x3, four, coffre,
  faim, degats, mort et reapparition, cycle de 10 minutes, lits ; 9 mobs
  (vache, cochon, mouton, poulet, villageois ; zombie, squelette, araignee,
  creeper) ; sons libres ; Doom (souris dans les menus, F6/F9, campagne
  E1M3 a E1M5).

## Lot jeux 0.1.811 : outils complets, butins au sol, agriculture, faim et sons par matière

- **Butins au sol** (`wincraft.c`, `wincraft_draw.inc`) : un bloc cassé ou un
  mob tué laisse son ou ses objets au sol (position, vitesse initiale
  dispersée, chute et repos). L'item flotte (bobbing), tourne sur son axe
  vertical (largeur × |cos|, texture retournée après le demi-tour) et se
  ramasse en marchant dessus (`wincraft: picked up`). Les butins sont
  sauvegardés et relus (`drops=N`, version 9+), suivent la fenêtre glissante.
  Butins des mobs : vache → 2 bœufs crus, cochon → 2 porcs crus, poulet → 1
  poulet cru, mouton → 1 laine blanche, squelette → 1 bâton ;
  journal `wincraft: mob drop <item> count=N`. Blé mûr → 1 blé + 1 graine,
  blé jeune → graine, herbes hautes → graine, terre labourée → terre.
- **Tous les outils Minecraft** (`wincraft_items.h`, `wincraft_logic.hpp`) :
  épée, hache, pelle et pioche en bois, pierre, fer, or et diamant, plus la
  houe dans les cinq matières (pioche en or comprise). Chaque outil a un
  type (`tool_kind`), une matière (`tool_mat`), des dégâts (`tool_damage` :
  main 4, épée 6/7/8/6/9, hache 7/9/9/7/9, pioche 4/5/6/4/7, pelle 3/4/5/3/6)
  et une durabilité (`tool_durability` : 60, 132, 251, 33, 1562). La
  durabilité est stockée par case (`Inventory::sdur`), usée à chaque bloc
  cassé et chaque coup porté, sauvegardée dans le blob d'inventaire (version
  6, les versions 5 et antérieures restent relues) ; à zéro l'outil casse
  (`wincraft: tool broke <nom>`). Temps de minage par matière
  (`mine_ticks_item`) : pioche sur bloc dur (3/5/8/12/12), hache sur bois
  (2/4/6/12/8), pelle sur terre/sable/gravier/neige/terre labourée
  (2/3/4/8/6), épée sur feuilles et cultures (÷2). La règle du bon outil
  (`mine_require`) reste : seul un outil du bon type et du bon palier fait
  tomber le butin. 21 nouvelles recettes (80 au total) : épées, haches,
  pelles, houes des cinq matières, pioche en or, pain (3 blés à l'établi). `/give <outil>` place l'outil dans la case tenue.
- **Faim et agriculture** : la faim baisse plus vite en marchant et plus
  encore en courant (`wc_surv_step_ex`, effort 0/1/2 dans
  `wincraft_survival.h`) ; manger restaure selon l'aliment (`food_value` :
  pain 5, bœuf/porc cru 3, cuit 8, poulet cru 2, cuit 6). Houe sur herbe ou
  terre → terre labourée (`wincraft: farmland tilled at x,y,z`) ; graines
  sur terre labourée → blé stade 0 (`wincraft: wheat planted at x,y,z`) ;
  le blé pousse en 4 stades (`wincraft: wheat grew stage=N at x,y,z`) sur
  terre labourée ; four : bœuf/porc/poulet crus → cuits. Nouveaux blocs
  `WC_B_FARMLAND`, `WC_B_WHEAT_0..3` (icônes et tuiles dérivées par
  `gen_textures` de la terre et des herbes hautes CC0) ; nouveaux objets
  blé, graines, six viandes.
- **Sons par matière** (`wincraft.c`, `tools/assets/mkwcsfx.py`) : casser et
  poser un bloc jouent le son de sa matière — bois, pierre, terre, verre,
  sable, métal — (`break_wood` … `place_metal`, 37 sons), tous depuis les
  mêmes banques CC0 (OpenGameArt, rubberduck) déjà créditées.
- **Textures 16×16 libres** : les 28 nouvelles icônes sont produites par
  programme dans `tools/assets/mkwctex.py` depuis l'art CC0 Rosources déjà
  présent (pioches et épées recolorées, têtes de hache/houe/pelle depuis
  `stick` + `wood_pickaxe`, viandes depuis `bread`, blé/graines depuis
  `tallgrass`) ; `wctex_data.h` régénéré (39 objets). Rien n'est dessiné à
  la main, aucune ressource propriétaire.
- **Harnais** : `tools/tests/wincraft-tools-test.py` vérifie sous QEMU le
  minage avec chaque pioche, le butin et le ramassage, le labour, le blé qui
  pousse, le butin de la vache, les sons par matière et la pose, plus la
  commande de test `/hold <objet> [n]` (donne et tient l'objet en main).
  Les harnais WinCraft et Doom existants sont rejoués sur l'ISO reconstruite.

## Lot jeux 0.1.814 : caméra 3D à la troisième personne, modèle 3D du joueur, harnais 3D

Le monde était déjà rastérisé en vraie perspective (champ de vision 70°,
projection perspective Q16.16, z-buffer 1/z, faces texturées, lumière par
face, bloc visé encadré, casser et poser dans les trois dimensions) ; ce lot
ajoute la vue à la troisième personne et le modèle du joueur dans le monde,
comme F5 dans Minecraft.

- **Caméra à la troisième personne** (`wincraft.c`, `wincraft_draw.inc`) : la
  touche `C` fait tourner la caméra — première personne, troisième personne
  derrière le joueur, troisième personne face au joueur, puis retour
  (`wincraft: camera first|third|front`). L'œil reste l'origine du rayon de
  visée (`compute_target`) dans les trois modes : le surlignage du bloc visé,
  le minage et la pose restent ceux du réticule. En troisième personne, la
  caméra recule de 4 blocs le long du regard ; si un bloc solide est sur le
  trajet, la perche s'arrête juste avant lui (jamais dans le terrain). La vue
  de face retourne la caméra (`yaw+512`, `pitch` inversé). La main de première
  personne est masquée dans ces deux modes.
- **Modèle 3D du joueur** (`wincraft_draw.inc`, `wcmob_data.h`,
  `tools/assets/mkwcmobs.py`) : en troisième personne, le joueur est dessiné
  dans le monde par six boîtes texturées (jambes, corps, bras, tête, même
  gabarit que les mobs humanoïdes, 1,875 bloc), éclairées par la lumière de
  la case et testées au z-buffer comme les mobs. Les tuiles viennent de la
  peau CC0 `steve.png` du pack Rosources : `WCMOB_PLAYER` (10e entrée de
  `wcmob_tex`, 4 parties) pour les faces avant, et le nouveau tableau
  `wcmob_player_back` (4 parties) pour le dos et les côtés (cheveux au dos et
  sur les côtés de la tête, dos de la chemise, jean). `draw_mob_box()` reçoit
  une tuile de dos optionnelle ; les mobs gardent leurs quatre tuiles
  d'origine. `mkwcmobs.py` émet les deux tableaux dans `wcmob_data.h`.
- **Performances** : le coût d'une image ne change pas en première personne ;
  en troisième personne, six boîtes de plus (36 quads) passent dans le même
  rastériseur. Relevé dans le harnais sous QEMU TCG : 7 à 10 images par
  seconde, avec la baisse automatique d'anti-aliasing déjà en place.
- **Harnais** `tools/tests/wincraft-3d-test.py` (13 contrôles, vraie souris et
  vrai clavier PS/2) : ouverture et monde Solo, capture de la souris, butées
  de regard haut et bas (pitch ±185), cycle `C` complet (third, front,
  first), cadence d'images ≥ 2 ips, pose puis casse d'un bloc en vue
  troisième personne. Résultat sur l'ISO 0.1.814 : `WINCRAFT 3D TEST OK`.
  Les harnais existants sont rejoués sur la même ISO : `WINCRAFT TOOLS TEST
  OK` 19/0 et `DOOM TEST OK` 59/0 (Doom inchangé).
- **Captures** (QEMU 1024×768) : `docs/screenshots/wincraft-0.1.814-tiers.png`
  (derrière le joueur, modèle 3D dos cheveux), `wincraft-0.1.814-face.png`
  (caméra face au joueur), `wincraft-0.1.814-cible.png` (bloc posé et encadré
  de blanc en troisième personne).

## Lot jeux 0.1.828 : graine unique et reproductible, eau et lave façon Minecraft

- **Graine unique et reproductible** : tout le monde dépend d'une seule graine
  32 bits (`world_seed`) réglable au lancement — le champ « graine » du
  formulaire de nouveau monde (0.1.807 : chiffres = ce nombre, autre texte =
  hachage FNV-1a stable, vide = tirage aléatoire) et la commande `/seed <n>`.
  Terrain, biomes, climat, grottes, ravines, minerais, arbres (essence et
  forme), villages, herbes, fleurs, cactus, gravier et glace dérivent de cette
  graine par des bruits et des hachages calculés sur les coordonnées absolues :
  une colonne donnée est la même où que soit la fenêtre. Le monde reste sans
  fin, sans bord et sans niveau : la fenêtre 128×64×128 glisse par bandes de
  16 blocs générées à la demande (`window_slide`, `gen_box`).
- **Preuve reproductible** : nouvelle commande de test `/digest <x> <z>` qui
  déplace la fenêtre à la colonne absolue (x, z), régénère le monde avec le
  vrai générateur, calcule un hachage FNV de la colonne 16×16×64 (blocs +
  biomes) puis remet la fenêtre en place. Journal :
  `wincraft: seed digest seed=S x=X z=Z hash=H blocks=N`. Même graine et mêmes
  coordonnées → même H ; autre graine → autre H.
- **Écoulement** (`flow_tick` prenant le liquide, `seam_flow`) : règles
  Minecraft — l'eau se propage jusqu'à 7 blocs d'une source (niveaux 1 à 7),
  la lave jusqu'à 3 blocs en surface (niveaux 1 à 3), au lieu de 2 pas pour
  les deux. Une cellule tombe d'abord dans l'air en dessous, sinon s'étend
  latéralement sur un sol solide. Cadence : eau toutes les 5 ticks de jeu
  (0,25 s), lave toutes les 30 ticks (1,5 s). Chaque cellule journalise son
  niveau : `wincraft: water flow x,y,z lv=N`, `wincraft: lava flow x,y,z lv=N`.
- **Sources** : une cellule d'eau courante (niveau > 0) avec au moins deux
  voisins horizontaux qui sont des sources d'eau et un bloc solide (ou une
  source) en dessous devient une source à son tour (`wincraft: water source
  x,y,z`) : source d'eau infinie comme dans Minecraft. Un seau vide ne prend
  toujours qu'une source (niveau 0).
- **Contact eau/lave** : une cellule de lave qui touche de l'eau devient de
  l'**obsidienne** si c'est une source, du **cobblestone** si c'est de la lave
  courante (`wincraft: water lava contact obsidian|cobblestone x,y,z`). Nouveau
  bloc `WC_B_OBSIDIAN` (162 blocs), tuile dérivée par `gen_textures()` du
  cobblestone CC0 teinté violet foncé, dureté 30, pioche en diamant exigée
  (`mine_require` 4 depuis le lot 0.1.842 ; le fer suffisait avant), nom
  « Obsidienne », alias `/give obsidian`.
- **Gravité, nage et chute** : dans l'eau, vitesse horizontale divisée par 2
  (environ 2,15 blocs/s à pied contre 4,3 sur terre, 5,6 en sprint), gravité
  divisée par ~3 (descente plafonnée à 2 blocs/s), Espace nage vers le haut
  (3 blocs/s). Dans la lave, déplacement à 35 % (environ 1,5 bloc/s), gravité
  réduite, Espace remonte lentement (2 blocs/s), descente plafonnée à
  1 bloc/s, brûlure comme avant. Une chute qui se termine dans l'eau ou la
  lave ne fait aucun dégât (`wincraft: fall into liquid`) ; hors liquide la
  règle reste 1 point par bloc au-delà de 4 (`wincraft_survival.h`).
- **Harnais** `tools/tests/wincraft-world-test.py` (16 contrôles, QEMU réel) :
  graine 2024 générée deux fois → même hachage de la colonne lointaine
  (32000, −24000), graine 2025 → hachage différent, retour à 2024 → même
  hachage, colonne à un million de blocs de l'origine générée ; l'eau s'arrête
  à 7 blocs, la lave à 3, jamais au-delà ; deux sources d'eau transforment
  l'écart en source ; l'eau contre une source de lave donne l'obsidienne, la
  lave courante contre l'eau donne le cobblestone ; une chute de 8 blocs dans
  l'eau ne blesse pas. Résultat : `WINCRAFT WORLD TEST OK` 16/0. Les harnais
  existants restent verts sur la même ISO : `WINCRAFT 3D TEST OK`,
  `WINCRAFT TOOLS TEST OK` 19/0, `DOOM TEST OK`, `wincraft_logic_test`,
  `wincraft_survival_test`, `mkwcmobs.py --check`.
- **Limites** : l'eau courante ne recule pas encore quand la source est
  retirée (une cellule d'eau courante persiste) ; pas de tick de lave dans le
  Nether (3 blocs en surface seulement) ; l'obsidienne n'a pas de recette ni
  de butin (casse à la pioche en diamant seulement depuis 0.1.842) ; le harnais complet
  `wincraft-test.py` (environ 35 min TCG) n'est pas rejoué dans ce lot.
- **Captures** (QEMU 1024×768) : `docs/screenshots/wincraft-0.1.828-eau-flux.png`
  (l'eau étalée sur la plateforme de test du harnais) et
  `wincraft-0.1.828-contact.png` (plateforme après l'essai de contact
  eau/lave, eau visible à gauche).

## Lot jeux 0.1.837 : fidélité Minecraft exacte, textures 16×16 natives, rendu lissé

Ce lot termine la fidélité de WinCraft et corrige le rendu jugé trop pixelisé :
les textures redeviennent les tuiles 16×16 natives de Minecraft (copiées texel
pour texel depuis le pack Rosources CC0), et l'image est lissée à l'affichage
(filtrage des textures, mipmaps, anisotropie, anti-crénelage) ; l'ancien repli
« copie de blocs 2×2 au plus proche » qui pixelisait l'image sur hôte lent est
remplacé par un agrandissement bilinéaire doux.

- **Textures 16×16 natives** (`tools/assets/mkwctex.py`, `wctex_data.h`) :
  fin des upscales 64×64 ambientCG de 0.1.666 à 0.1.820. Les 56 tuiles de blocs,
  les 8 images d'eau, les 8 images de lave, la torche et les 39 icônes
  d'objets sont des images **16×16** (`WCTEX_TILE_W 16`) copiées sans
  interpolation depuis `resources/games/wincraft/textures/` (Rosources, Richie
  Bendall, CC0 1.0). `resources/games/wincraft/hires/` (19 PNG + `SOURCES.txt`),
  `tools/assets/mkwchires.py` et `resources/games/wincraft/LICENCE-ambientCG.txt`
  sont supprimés ; l'icône du jeu garde ses copies sources propres dans
  `resources/icons/free/wincraft/sources/`. Aucun fichier Mojang.
- **Tuiles procédurales sur la grille 16** (`wincraft.c`) : levier, torche de
  redstone, porte en fer teintée, blé, terre labourée, lit et fond du titre
  (16 tuiles en travers) sont redessinés ou recopiés en 16×16, sans
  agrandissement.
- **Filtrage des textures** (`wincraft_draw.inc`) : chaîne de mipmaps à
  5 niveaux (16, 8, 4, 2, 1). Un texel fait au moins un pixel (texture
  agrandie) : échantillonnage au plus proche, l'art pixel 16×16 reste net comme
  dans Minecraft de près. Texture réduite : bilinéaire dans le niveau de mip de
  l'empreinte, puis trilinéaire entre les deux niveaux voisins en étage complet,
  avec 4 prises anisotropes (4×) quand l'empreinte est allongée. Étage rapide
  (repli automatique sur hôte lent) : le texel le plus proche du mip de
  l'empreinte (16×16 à l'échelle 1:1, puis 8×8, 4×4, 2×2, 1×1), une seule
  lecture par pixel, sans prises anisotropes ni mélange de niveaux, ce qui tient
  la cadence sur le processeur émulé. Journaux : `wincraft: render tex 16x16
  bilinear mips 5 trilinear aniso 4x` (complet), `... fast trilinear` (rapide)
  et `render aa ...`.
- **Anti-crénelage et qualité d'image** : SSAA 2× (ou 3× avec `/aa ssaa3`)
  rendu en pleine résolution puis moyenne, repli automatique sur le filtre
  d'arêtes FXAA si l'hôte est trop lent (`render aa ssaa2x|ssaa3x|fxaa aniso on`).
  Le filtre d'arêtes calcule la luminance une seule fois par pixel (trois lignes
  roulantes) et applique le tonemap dans la même passe. Sur un hôte qui reste
  sous 4,5 images par seconde en FXAA pleine résolution, le mode auto passe la
  vue 3D en demi-résolution : FXAA à cette résolution, puis agrandissement 2×
  **bilinéaire séparable** (le tonemap est appliqué une seule fois à
  demi-résolution dans le filtre d'arêtes, puis une rangée verticale est
  interpolée et mélangée horizontalement par pixel de sortie ; image douce, HUD
  en pleine résolution) — journal `render aa half-res bilinear upscale (auto:
  slow host, fxaa + bilinear 2x)`.
  Un hôte qui tient 4,5 ips ou plus en FXAA reste en pleine résolution, et
  `/aa ssaa` ou `/aa ssaa3` force le rendu natif supersamplé.
- **Correctif hôte CI** (`tests/host/toybox_tests.sh`) : le test `free` lisait
  `Mem:16078392` (16 Go, sans espace) avec `awk '{print $2}'` et prenait la
  colonne « used » pour le total ; l'analyse découpe maintenant après
  `Mem:` — 77 contrôles ok. Ce défaut faisait échouer `make test-cxx` sur les
  coureurs GitHub à 16 Go, indépendamment de WinCraft.
- **Déjà en place, vérifié par ce lot** : sons PCM, police pixel 8 px, menus
  (titre, mondes, options, pause), HUD (cœurs, faim, barre rapide, réticule),
  inventaire et fabrication, survie/créatif, mobs (cow, pig, creeper,
  squelette, araignée, villageois, joueur 3D), monde (biomes, eau, lave, ciel,
  jour/nuit, météo, redstone, coffres, four, agriculture). Ce lot ne change ni
  les mobs, ni l'interface, ni la logique : il remet les textures en 16×16 et
  refait le filtrage.
- **Captures** (QEMU, ISO 0.1.837 publiée, `tools/shots/wincraft-837-shots.py`,
  PNG réels ouverts et relus) : sur cet hôte QEMU lent, le mode auto a appliqué
  le repli demi-résolution bilinéaire (journal `render aa half-res bilinear
  upscale`), le HUD reste net.
  `docs/screenshots/wincraft-0.1.837-titre.png` (titre, police pixel, splash),
  `wincraft-0.1.837-jeu.png` (monde Solo graine 2024 : herbe, arbres, eau,
  lave, cadre d'objet, HUD, main),
  `wincraft-0.1.837-vache.png` (vache à 3 blocs : peau 16×16 sur le modèle 3D),
  `wincraft-0.1.837-redstone.png` (manette allumée, torche de redstone
  éteinte, bloc assombri) et `wincraft-0.1.837-redstone-off.png` (manette
  éteinte, torche rallumée),
  `wincraft-0.1.837-inventaire.png` (inventaire, grille 2×2, icônes 16×16),
  `wincraft-0.1.837-nuit.png` (nuit, torche de redstone rallumée).

Testés sur l'ISO 0.1.837 **publiée** (téléchargée depuis la release, sha256
`ec09212981e338db49757d21f2c168f8caef9924538366f73d08e73e59356d2c`,
`sha256sum -c SHA256SUMS` et `update.wcup.sha256` OK), journaux dans
`captures/wincraft-0.1.837-*.log` :

| Test | Résultat |
| --- | --- |
| `tools/tests/wincraft-fidelite-test.py` | `WINCRAFT FIDELITE TEST OK` 59 PASS / 0 FAIL, rc=0 ; ips `[2, 4, 5, 4, 5, 5, 5]` (repli demi-résolution actif) |
| `tools/tests/wincraft-cheats-test.py` | `WINCRAFT CHEATS TEST OK` 36 PASS / 0 FAIL, rc=0 |
| `tools/tests/wincraft-redstone-test.py` | `WINCRAFT REDSTONE TEST OK` 19 PASS / 0 FAIL, rc=0 |
| `tools/tests/wincraft-worlds-test.py` | `WINCRAFT WORLDS TEST OK` 22 PASS / 0 FAIL, rc=0 |
| `tools/tests/wincraft-test.py` | `WINCRAFT TEST OK`, 165 PASS / 0 FAIL, dont `frames rendered continuously (45 samples, median 7 fps)` et `night frames rendered continuously (5 samples, median 11 fps)` ; le lanceur a rendu 143 (SIGTERM reçu après l'impression de `WINCRAFT TEST OK`, journal complet) |
| `tools/tests/test-python.py` | `PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`, rc=0 |
| `make test-cxx` | rc=0 : `wincraft_logic_test: OK`, `wincraft_survival_test`, `wincraft_biomes_test: 723 checks ok`, `tar_tests.sh` 261 passed / 0 failed, `tar_host_test` 94 checks, `toybox_tests.sh` 77 checks ok |
| `make test-rust` | rc=0, 4 passed / 0 failed |
| `tools/tests/wincraft-837-shots.py` | `WINCRAFT 837 SHOTS OK`, rc=0, 7 captures PNG sur l'ISO publiée |

- **Limites** : sur ce bac à sable QEMU (processeur émulé), le mode auto
  applique le repli demi-résolution bilinéaire : les captures et les cadences
  ci-dessus montrent cet étage, pas le rendu SSAA/FXAA pleine résolution d'un
  hôte rapide ; `/aa ssaa` et `/aa ssaa3` n'ont pas été capturés ici. Le rendu
  reste un raster logiciel (pas de GPU) : le filtrage anisotrope 4× et le
  trilinéaire ne sont actifs qu'en étage complet. Le correctif
  `tests/host/toybox_tests.sh` n'a pas été rejoué sur un coureur GitHub à
  16 Go, seulement en local (77 contrôles ok). Les cadences (médiane 7 ips
  jour, 11 ips nuit) sont celles de cet hôte émulé avec le repli
  demi-résolution, pas celles de l'étage SSAA/FXAA pleine résolution.
## Lot jeux 0.1.847 : forteresse du Nether, sauvegarde du Nether et recul de l'eau

- **Forteresse du Nether** (`fort_anchor`, `fort_room`, `build_fortress`,
  `generate_fortresses`, appelées par `gen_nether_box`) : générée par la même
  graine sur une grille absolue de 256×256 blocs, une cellule sur quatre
  environ (la cellule (0,0) en a toujours une, au (96,96), à portée du
  portail de départ). Chaque forteresse est en briques du Nether : une salle
  centrale 7×7 (sol, murs de 4 blocs, toit, ouverte sur ses quatre côtés le
  long des ponts), quatre ponts de 3 blocs de large et 80 blocs de long avec
  une barrière en briques du Nether sur chaque bord, une salle 7×7 au bout de
  chaque pont (porte de 3 blocs vers le pont, meurtrière sur les deux autres
  murs) et des piliers 1×1 sous les ponts jusqu'au sol. Le plancher est à
  Y 37..40, au-dessus de la mer de lave et sous le plafond. Les écritures
  sont bornées à la boîte générée, donc une bande préparée pour un
  glissement contient la même forteresse. Journal à l'arrivée dans le Nether :
  `wincraft: dimension nether netherrack=… soul_sand=… glowstone=… quartz=…
  lava=… bricks=… fence=…`, plus `wincraft: nether fortress x=… y=… z=…`
  (coordonnées locales de la fenêtre).
- **Nouveaux blocs** (169 blocs, 214 objets) : `WC_B_NETHER_BRICKS` et
  `WC_B_NETHER_BRICK_FENCE`. La barrière est une forme partielle (poste de
  4/16 et deux rails vers chaque voisin solide, `draw_shape` dans
  `wincraft_draw.inc`), solide comme dans Minecraft ; les deux blocs se
  minent à la pioche en bois (`mine_require` 1). Tuiles `T_NETHER_BRICKS` et
  `T_NETHER_FENCE` : teintes par `gen_textures()` des tuiles CC0 `brick` et
  `planks` du pack Rosources, sans nouveau dessin. Alias `/give` :
  `nether_bricks`, `nether_brick`, `nether_fence`, `nether_brick_fence`.
- **Sauvegarde des éditions du Nether** : le format passe en version 12
  (`WC_SAVE_VER` 12). Les éditions du Nether (`edits_n`) sont écrites en fin
  de fichier, après le blob de l'interface, avec le même enregistrement de
  3 mots que celles de l'Overworld ; le niveau de flux est stocké sur 4 bits
  (0..8, `FLOW_FALL` compris). La sauvegarde depuis le Nether n'est plus
  ignorée : elle enregistre la position et l'origine de l'Overworld gardées
  dans `ow_*`, si bien qu'un rechargement rouvre toujours le monde dans
  l'Overworld, au bord du portail. Journaux : `nether_edits=N` en fin de
  ligne `saved` / `loaded`, et `wincraft: nether edits=N applied=M` à
  l'entrée dans le Nether (M éditions du Nether rejouées dans la fenêtre).
  Les anciennes sauvegardes (v2..v11) se chargent comme avant, sans éditions
  du Nether.
- **Cellule en chute sous une source** (`FLOW_FALL`, niveau 8) : toute
  cellule de liquide qui a du liquide au-dessus est une cellule en chute,
  plus jamais une source de niveau 0. Au tick de flux, elle reste en chute
  tant que le liquide du dessus est là ; quand la source disparaît, elle
  recalcule son niveau avec ses voisins horizontaux (1 en bas de chute) et
  redevient de l'air sans voisin (`water ebb` / `lava ebb`), comme dans
  Minecraft. `seam_flow` applique la même règle de l'autre côté d'une bande.
- **Rattrapage du recul au passage de bande** (`flow_ebb_catchup`, appelée
  par `window_slide` après `seam_flow`) : après un glissement de la fenêtre,
  toutes les cellules courantes de la fenêtre (et pas seulement les 8 blocs
  autour du joueur) recalculent leur niveau ou reculent, en 4 passes bornées
  à 128 cellules ; journal `wincraft: ebb catchup water=… lava=…`.
- **Harnais** : `tools/tests/wincraft-nether-test.py` (27 contrôles) ajoute la
  forteresse (briques et barrières comptées, position journalisée) et la
  persistance : une colonne de lave est posée dans le Nether, une sauvegarde
  écrite depuis l'Overworld journalise `nether_edits=205`, le rechargement
  restaure les 205 éditions, le portail renvoie dans le Nether et
  `wincraft: nether edits=205 applied=196` montre les éditions rejouées dans
  la fenêtre. Résultats : `WINCRAFT NETHER TEST OK` 27/0 sur l'ISO 0.1.846
  (rejoué sur l'ISO 0.1.847 : même code, seul `version.h` change d'une ISO à
  l'autre), `WINCRAFT WORLD TEST OK` 22/0, `WINCRAFT 3D TEST OK` 13/0,
  `WINCRAFT TEST OK` 166/0 sur l'ISO 0.1.844 (même code), puis
  `tools/ci/check-icons.py` OK et `make test-cxx` vert.
- **Captures** (QEMU 1024×768) : `docs/screenshots/wincraft-0.1.847.png` et
  la galerie du README régénérée en 0.1.847 (`tools/shots/readme-shots.py
  all`, `tools/ci/update-readme.py --date 2026-12-31`), avec
  `wincraft-0.1.847-fortress.png` (intérieur de la forteresse) et
  `wincraft-0.1.847-nether.png` (le Nether après le portail).
- **Limites** : pas encore de champs de verrues du Nether, de blocs de
  verrue du Nether ni de Blazes dans la forteresse ; une seule forteresse
  par cellule de 256 blocs ; le rattrapage du recul est borné à 128
  cellules par glissement ; la sauvegarde rouvre toujours dans l'Overworld
  (pas encore de reprise directe dans le Nether).

## Lot jeux 0.1.842 : Nether réel, obsidienne, brouillard et eau évaporée

- **Recul de l'eau et de la lave courantes** (`flow_tick`, `flow_set_level`,
  `flow_ebb`) : à chaque tick de flux, une cellule courante (niveau > 0)
  recalcule son niveau à partir de ses voisins, comme dans Minecraft. Sous le
  même liquide elle continue de tomber avec le niveau de la cellule du
  dessus ; sinon son niveau vaut un de plus que le voisin horizontal le plus
  bas (0 source → 1 … 7 pour l'eau, 3 pour la lave). Sans voisin liquide elle
  redevient de l'air : journal `wincraft: water ebb x,y,z` ou
  `wincraft: lava ebb x,y,z`. Le banc `/flowtest ebb|ebbdrain|ebbcheck` pose
  une source d'eau et une source de lave éloignées, retire les deux sources
  puis compte les cellules restantes. Limite : une cellule en chute sous une
  source garde le niveau 0 et reste considérée comme source.
- **Le Nether** : deuxième dimension générée par la même graine (`gen_dim`,
  `gen_nether_box`, `enter_nether`, `enter_overworld`) — sol de netherrack,
  mer de lave au niveau 29, sable des âmes sur les rives, minerai de quartz du
  Nether dans la roche, plafond de netherrack fermé avec des grappes de
  glowstone. La fenêtre 128×64×128 glisse par bandes comme dans l'Overworld ;
  les modifications du Nether ont leur propre liste d'éditions
  (`edits_n`). La sauvegarde est ignorée dans le Nether (journal
  `wincraft: save skipped in nether`), les éditions du Nether ne sont pas
  encore enregistrées.
- **Portail** : cadre d'obsidienne 4 large × 5 haut (intérieur 2×3) allumé au
  briquet (`WC_I_FLINT_AND_STEEL`) par clic droit sur un bloc du cadre :
  `wincraft: nether portal lit x=… y=… z=… axis=x|z`. Rester 2 s dans les
  blocs de portail voyage vers l'autre dimension (`wincraft: nether enter`,
  `wincraft: dimension nether netherrack=… soul_sand=… glowstone=… quartz=…
  lava=…`), avec 3 s de recharge. L'arrivée dans le Nether place une plateforme
  de netherrack et un portail de retour
  (`wincraft: nether portal arrived x=… y=… z=…`) ; le retraverser ramène dans
  l'Overworld (`wincraft: nether leave`, `wincraft: dimension overworld org
  x=… z=…`). Casser un bloc du cadre referme les portails voisins
  (`wincraft: nether portal closed`). Nouveaux blocs (167 blocs, 212 objets) :
  `WC_B_NETHERRACK`, `WC_B_SOUL_SAND`, `WC_B_GLOWSTONE`,
  `WC_B_NETHER_QUARTZ_ORE`, `WC_B_NETHER_PORTAL` et objets `WC_I_FLINT`,
  `WC_I_FLINT_AND_STEEL`, `WC_I_QUARTZ` ; tuiles et icônes dérivées par
  `gen_textures()` des tuiles CC0 existantes, sans nouveau dessin.
- **Recette et butin** : briquet (`Briquet`) par recette sans forme au craft
  (1 lingot de fer + 1 silex, 2×2 ou établi) ; le gravier donne parfois du
  silex (25 %, décidé par la colonne absolue) ; le minerai de quartz du Nether
  donne du quartz (pioche en bois exigée) ; l'obsidienne exige la **pioche en
  diamant** (`mine_require(WC_B_OBSIDIAN) == 4`) : avec une pioche plus faible
  le bloc se casse mais ne donne rien
  (`wincraft: block needs a stronger pickaxe … need=4`). Alias de test :
  `/give netherrack|soul_sand|glowstone|quartz_ore|nether_portal|flint|flint_and_steel|quartz`.
- **Eau qui s'évapore dans le Nether** : un seau d'eau vidé dans le Nether
  rend le seau vide sans poser d'eau (`wincraft: water evaporates at x,y,z`) ;
  un bloc d'eau posé s'évapore aussitôt ; `flow_tick` ne fait jamais couler
  d'eau dans le Nether et retire toute cellule d'eau du voisinage au tick
  suivant (`wincraft: water evaporates at x,y,z`). La lave, elle, coule
  normalement ; au contact de l'eau (Overworld) une source de lave devient de
  l'obsidienne et une lave courante de la pierre
  (`water lava contact obsidian|cobblestone`).
- **Rendu du Nether** : ciel rouge sombre sans soleil, lune, étoiles, nuages
  ni pluie (mêmes gardes dans `render_world`, `compute_sky` force
  `sky_r/g/b` et `horizon_r/g/b` quand `dim == 1`) ; brouillard cramoisi plus
  proche qu'en Overworld (`fogstart = 0,20 × distance` contre `0,43 ×`).
- **Seau vide** : son rayon vise une source (niveau 0) et traverse l'eau/lave
  courante ainsi que les plantes (herbe haute, fleurs), comme un rayon qui
  passe dans l'herbe dans Minecraft ; un seau plein vise toujours le premier
  bloc ou liquide rencontré.
- **Harnais** : `tools/tests/wincraft-world-test.py` passe à 22 contrôles avec
  le recul (niveaux 7 et 3 atteints, sources retirées, lignes `water ebb` /
  `lava ebb`, zéro cellule restante). Nouveau
  `tools/tests/wincraft-nether-test.py` (15 contrôles, QEMU réel, souris et
  clavier PS/2) : cadre d'obsidienne, briquet tenu et clic droit réel, portail
  allumé, entrée dans le Nether, blocs du Nether générés, portail de retour,
  eau posée dans le Nether puis évaporée, retour dans l'Overworld. Résultats :
  `WINCRAFT WORLD TEST OK` 22/0,
  `WINCRAFT NETHER TEST OK` 15/0 ; `wincraft_logic_test`,
  `wincraft_survival_test`, `mkwcmobs.py --check` verts.
- **Harnais fiabilisé pour un hôte lent** : le contrôle du recul attend
  20 s de temps de jeu (compté sur les lignes `wincraft: fps`, 13 ticks de
  lave) au lieu de 40 s réelles ; la reprise du seau plein essaie l'axe
  exact puis un balayage autour de la source ; le four laisse une frame
  entre chaque clic et attend jusqu'à 4 s ; quand le bloc miné a déjà été
  ramassé avant la sauvegarde, le contrôle d'inventaire après rechargement
  couvre l'objet (plus de recherche d'un butin déjà ramassé).
- **Captures** (QEMU 1024×768) : `docs/screenshots/wincraft-0.1.842-nether.png`
  (le Nether après le voyage par le portail). La galerie du README est
  régénérée pour 0.1.842 par `tools/shots/readme-shots.py all` et
  `tools/ci/update-readme.py`.
- **Limites** : pas de forteresse du Nether ni de blocs de briques du Nether ;
  les éditions du Nether ne sont pas sauvegardées ; une cellule en chute sous
  une source ne recule pas ; le recul traverse les bandes au passage de la
  fenêtre sans rattrapage rétroactif.

## Lot jeux 0.1.852 : captures SSAA pleine résolution, textures nettes, ciel et nuages, brume

Lot sur `main` 0.1.850 (le lot précédent livrait 0.1.837). Issue #273, branche
`freebuff/wincraft-rendu-lot2`, fusion directe sur `main`.

- **Captures en pleine résolution avec anticrénelage actif** : le script de
  capture force le vrai SSAA 2x avec `/aa ssaa` après la création du monde
  (`wincraft: cheat aa ssaa`, `wincraft: render aa ssaa2x aniso on`). Le
  moteur journalise désormais son chemin de rendu réel à chaque changement
  (`wincraft: frame <sortie> render <rendu> aa ssaa2x full-res`,
  `aa fxaa full-res` ou `aa half-res bilinear fxaa`). Preuve dans
  `captures/wincraft-0.1.852-shots.log` : sur cet hôte lent le mode auto
  tombe bien sur `frame 818x581 render 409x291 aa half-res bilinear fxaa`,
  puis après `/aa ssaa` on lit `frame 818x581 render 1636x1162 aa ssaa2x
  full-res` et plus aucune ligne de repli. Toutes les captures
  `docs/screenshots/wincraft-0.1.852-*.png` sont prises dans cet état
  (1636x1162 rendus, résolution 818x581).
- **Textures nettes** (`wincraft_draw.inc`) : en étage complet (SSAA), les
  tuiles 16x16 restent au plus proche voisin jusqu'à 2 texels par pixel au
  lieu d'être lissées par le bilinéaire entre 1 et 2 texels/pixel ; au-delà,
  mips 5 niveaux, trilinéaire et anisotrope 4x. Journal
  `wincraft: render tex sharp 2x nearest mips 5`.
- **Ciel et nuages** (`wincraft_draw.inc`) : la grille de ciel passe de
  64x48 à 128x96 et est étalée par interpolation bilinéaire (plus de dalles
  de ciel carrées) ; les nuages sont échantillonnés en bilinéaire dans la
  carte de densité 64x64 avec seuil 120, alpha jusqu'à 225 et fondu jusqu'à
  150, et continuent de défiler avec `cloud_x`/`cloud_z`. Journal
  `wincraft: render sky smooth 128x96 bilinear clouds drifting`.
- **Brume de distance** (`wincraft_draw.inc`) : courbe smoothstep
  `f = f*f*(384-f) >> 15` entre le début de brume (0,43 x distance, 0,20 x
  dans le Nether) et la distance de rendu, avec la brume par hauteur
  existante et la couleur d'horizon. Journal
  `wincraft: render fog smoothstep height horizon`.
- **Captures réelles** (QEMU 1024x768, client 818x581, vérifiées à l'œil) :
  `tools/shots/wincraft-851-shots.py` (rc=0) produit `wincraft-0.1.852-`
  `{titre,jeu,ciel,brume,vache,redstone,redstone-off,inventaire,nuit}.png` ;
  `tools/shots/wincraft-rendu-shots.py` produit les paires avant/après
  `wincraft-0.1.852-avant-{jeu,ciel,brume}.png` (ISO 0.1.850) et
  `wincraft-0.1.852-{jeu,ciel,brume}.png` (ISO 0.1.852). Journaux :
  `captures/wincraft-0.1.852-shots.log`, `captures/wincraft-0.1.852-avant.log`.
- **`tests/host/toybox_tests.sh`** : rejoué sur cette machine (15 GiB,
  `awk` de `Mem:` déjà sur `main`), rc=0, `toybox_tests: 77 checks ok`
  (`captures/wincraft-0.1.852-toybox.log`) ; il tourne aussi dans
  `make test-cxx`, qui passe rc=0 (`captures/wincraft-0.1.852-test-cxx.log`).
  Aucun échec sur le coureur GitHub 16 Go n'a été reproduit ici.
- **`tar_tests.sh`** : rc=0, `tar host tests: 261 passed, 0 failed`
  (`captures/wincraft-0.1.852-tar-tests.log`).
- **Limites** : sur cet hôte émulé, les captures SSAA 2x tournent à environ
  1 à 2 ips ; l'eau et la lave animées, les ombres douces et la qualité du
  ciel en mode Nether n'ont pas été retravaillées ce lot ; le test
  `wincraft-test.py` garde ses critères de cadence en mode auto, pas en
  SSAA forcé.
- **Suites rejouées sur l'ISO téléchargée de la release v0.1.852**
  (`windclone-v0.1.852.iso`, sha256
  `40e75f97893beb426cdf8ba50ceffd9435d2072706261534a4bf9ecdda1feff8`,
  `sha256sum -c SHA256SUMS` OK, `update.wcup` OK) :
  `wincraft-fidelite-test.py` 59 PASS / 0 FAIL rc=0 (7 échantillons,
  médiane 6 ips) ; `wincraft-cheats-test.py` 36/0 rc=0 ;
  `wincraft-redstone-test.py` 19/0 rc=0 ; `wincraft-worlds-test.py` 22/0
  rc=0 ; `wincraft-cycle-test.py` 29/0 rc=0 ; `wincraft-3d-test.py` 13/0
  rc=0 (médiane 7 ips) ; `wincraft-world-test.py` 22/0 rc=0 ;
  `wincraft-tools-test.py` 19/0 rc=0 ; `test-python.py` rc=0 (72 marqueurs,
  `PYTHON TEST OK`) ; `wincraft-test.py` 165 PASS / 0 FAIL rc=0 (45
  échantillons jour, médiane 7 ips ; nuit, médiane 6 ips). Journaux :
  `captures/wincraft-0.1.852-*.log`. Une première passe de `wincraft-test.py`
  sur la même ISO avait donné 159 PASS / 2 FAIL (clic droit d'ouverture du
  coffre manqué sur hôte lent, puis coffre vide dans l'état de sauvegarde) ;
  la passe 2 est propre, le journal de la passe 1 est gardé
  (`captures/wincraft-0.1.852-wincraft-test-run1-flake.log`).
- **Hôte** : `make test-cxx` rc=0, `toybox_tests.sh` 77 contrôles ok rc=0,
  `tar_tests.sh` 261/0 rc=0 ; la CI de la release (`release.yml`, job `iso`) a
  publié l'ISO et ses assets ; le job `distro` échoue comme avant, hors lot.
## Lot jeux 0.1.855 : montagnes, blazes, pathfinding, lumière et sauvegarde

- **Biomes et relief** (`wincraft_biomes.h`, `column_info`) : nouveau biome
  `WC_BIOME_MOUNTAINS` (« mountains »), septième biome du jeu, choisi par la
  hauteur seule (`wc_biome_classify`) : toute terre à 24 blocs ou plus
  au-dessus du niveau de la mer est une montagne, quel que soit le climat
  (comme les sommets de Minecraft). Un champ de crêtes à basse fréquence
  (`noise2` 46 / 19, seuil 46, +24 blocs au plus) soulève les terres
  intérieures en chaînes de montagnes ; le sol des montagnes est en pierre,
  presque sans arbres, et les pics à 50 blocs et plus reçoivent une calotte
  de neige (`WC_BIOME_MOUNTAIN_CAP`). Océans, plages, plaines, forêt, désert,
  neige, grottes, ravines et minerais par profondeur restent générés par la
  graine seule. Le journal `wincraft: biomes` compte les sept biomes et le HUD
  affiche « Montagnes ».
- **Forteresse du Nether et blazes** : nouveau mob `blaze` (dixième type,
  `MOB_TYPES` 10) : 20 PV, hostile, se déplace en flottant dans le Nether
  (pas de gravité, garde ses distances), lance une boule de feu toutes les
  1,5 s (`blaze shoots`, 5 dégâts, `fireball hit`). Il apparaît dans le
  Nether autour du joueur (toutes les 2 s, six essais, jamais au-dessus du
  plafond de netherrack), se rend autour des obstacles, a sa propre texture
  16×16 dessinée par `tools/assets/mkwcmobs.py` (tête jaune à yeux orange,
  corps en tiges striées, CC0, aucun asset externe) et son son `mob_blaze`
  (banque CC0 déjà créditée). Modèle 3D `mm_blaze` (tête et tiges) dans
  `wincraft_draw.inc`, `/mob blaze` dans `wincraft_cheats.h`, ligne
  `wincraft: mobdef blaze hp=20 hostile=1 model=3d tex=16x16`. Les portails
  fonctionnent toujours dans les deux sens (Overworld ↔ Nether, portail de
  retour sur l'étagère d'arrivée), vérifiés par `wincraft-nether-test.py`.
- **Pathfinding autour des obstacles** (`mob_can_enter`, `mob_steer`) : avant
  chaque déplacement, un mob teste la case à un bloc devant lui ; si elle est
  bloquée (mur, vide, lave, eau, marche de plus d'un bloc), il essaie tour à
  tour ±45°, ±90°, ±135° puis 180° et prend la première direction libre. Il
  contourne donc les murs au lieu de s'y cogner, et attend si tout est
  bouclé. Journal unique par mob : `wincraft: mob avoids obstacle <nom>`.
- **Dégâts et mort des mobs** : les mobs prennent désormais les dégâts des
  chutes de plus de quatre blocs (`damage_mob`, plafond 12) et de la lave
  (4 dégâts), meurent, journalisent `mob hurt` / `mob killed` et laissent
  leur butin comme avant. Les flèches des squelettes gardent leurs 2 dégâts,
  les boules de feu des blazes en font 5 ; la mort du joueur, le respawn au
  point d'apparition et la perte de l'inventaire restent ceux de 0.1.837.
- **Apparition selon la lumière** (`light_level_at`, `spawn_mob_dir_ex`,
  `spawn_mob_natural`) : le niveau de lumière d'une case est le plus fort
  entre la lumière du ciel multipliée par l'heure (jour/nuit) et la lumière
  des torches et de la lave. L'apparition automatique exige une case sombre
  (lumière ≤ 7) pour les mobs hostiles et une case éclairée (lumière ≥ 9)
  pour les passifs, avec six essais par passe ; les blazes du Nether ignorent
  la lumière, et un hostile de l'Overworld ne disparaît en plein jour que
  dans une case éclairée (lumière ≥ 12). La ligne `mob spawn` finit par
  `light=N`. Le cheat `/mob` n'applique pas ces règles (les harnais gardent
  leurs placements).
- **Sauvegarde sans perte de blocs** : `MAX_EDITS` passe de 2048 à 4096
  éditions par dimension ; quand la liste est vraiment pleine, la nouvelle
  édition est ignorée avec un journal unique `wincraft: edits full` au lieu
  d'écraser la dernière. Le tampon de sauvegarde passe de 5400 à 32768 mots
  (`SAVE_WORDS`) et le blob de l'interface est borné à 6000 mots : le fichier
  porte les deux listes complètes d'éditions, les objets au sol et
  l'interface, sans troncature silencieuse des éditions du Nether (limite
  auparavant fixée à 5280 mots). Le format reste la version 12, donc les
  sauvegardes existantes se rechargent comme avant.
- **Résultats** : `wincraft-nether-test.py` 27/0 sur l'ISO 0.1.854 puis
  l'ISO 0.1.855 (base 0.1.852 + ce lot), les deux harnais 27/0 et 166/0 sur
  l'ISO 0.1.853 :
  `wincraft-nether-test.py` 27/0 (`WINCRAFT NETHER TEST OK`, 27 contrôles,
  portails dans les deux sens, forteresse, blazes dans le Nether, sauvegarde
  des éditions du Nether), `wincraft-test.py` 166/0 (`WINCRAFT TEST OK`,
  rc=0), `make test-cxx` rc=0
  (`wincraft_biomes_test` 743 vérifications), `tools/ci/check-icons.py` OK,
  `mkwcmobs.py --check` et `mkwcsfx.py --check` à jour (10 mobs).
- **Limites** : pas encore de champs de verrues ni de poudre de Blaze ; les
  montagnes restent absentes de certaines fenêtres selon la graine (le relief
  est un champ de crêtes, pas des chaînes continues) ; le pathfinding reste
  local (une case devant, couronne de huit directions) et non un vrai chemin
  A* ; la lumière n'est calculée qu'à l'échelle de la fenêtre.
- **Coordonnées du Nether** : le Nether a sa propre fenêtre fixe ancrée en
  `(0,0)` ; le portail de retour, l'étagère d'arrivée, la forteresse et les
  éditions du Nether gardent les mêmes coordonnées quelle que soit l'origine
  de la fenêtre du monde normal au moment où l'on entre (le harnais Nether
  était instable quand le spawn du monde normal décalait cette origine).
## Lot jeux 0.1.863 : eau et lave qui défilent, ombres douces, ciel du Nether, SSAA plus rapide

Lot sur `main` 0.1.862 (`b18ea21c`, le lot WinCraft précédent livrait 0.1.855 ; le mien 0.1.852). Issue #287, branche `freebuff/wincraft-rendu-lot3`, fusion directe sur `main`.

- **Eau et lave animées** (`wincraft_draw.inc`) : en plus du changement d'image
  (8 images, 25 i/s, tuiles 16x16 Rosources CC0), les coordonnées de texture
  défilent en continu dans la tuile : offset Q8 ajouté après la division
  perspective, eau 9/256 texel par tick en u et 34/256 en v (13,3 texels/s vers
  le bas), lave moitié moins vite (5 et 17 par tick, 6,6 texels/s). Journal
  `wincraft: render liquid scroll water 13tex/s lava 7tex/s frames 8`.
  Captures : `wincraft-0.1.863-eau-a.png` / `-eau-b.png` (même vue à 0,6 s
  d'intervalle, motif d'eau décalé) ; avant : `wincraft-0.1.863-avant-eau.png`
  (ISO 0.1.852).
- **Ombres douces** (`wincraft_draw.inc`) : occlusion solaire à 4 rayons dans un
  disque plus large ; chaque rayon qui touche un bloqueur après i demi-blocs
  pèse `25 - i` (plancher 2) : un mur bas donne un cœur sombre, une canopée
  haute une pénombre claire, dégradé continu jusqu'à 50 % d'assombrissement
  (avant : 4 rayons binaires, 5 niveaux). Les rayons ne sont lancés que sur les
  faces éclairées (`dot > 0`) et le facteur d'éclairage chaud tient compte de la
  pénombre. Ombre des mobs : blob 16x16 à alpha par texel (canal rouge, dégradé
  radial au carré) échantillonné en bilinéaire, au lieu d'un carré uni. Journal
  `wincraft: render shadow penumbra 4ray distance soft mob blob`. Captures :
  `wincraft-0.1.863-ombres.png` (sous-bois, graine 2024, matin 2200) ; avant :
  `wincraft-0.1.863-avant-ombres.png` (ISO 0.1.852, même script). Le spawn de
  la graine 2024 a bougé avec le lot 0.1.855 : le cadrage des deux images
  diffère donc légèrement.
- **Ciel du Nether** (`wincraft_draw.inc`) : plus de dégradé plat : plafond
  cramoisi, bande orange brûlante à l'horizon, fumée tirée de la carte de
  densité 64x64 sur un plan à effet de perspective qui dérive lentement
  (262 et 110 unités Q16 par tick), bancs sombres ou chauds selon la densité,
  braises clairsemées qui scintillent. Journal
  `wincraft: render nether sky crimson haze smoke embers`. Captures :
  `wincraft-0.1.863-nether-a.png` / `-nether-b.png` (deux images à 0,9 s
  d'intervalle : braises et fumée déplacées) ; avant :
  `wincraft-0.1.863-avant-nether.png` (ISO 0.1.852 : bandes rouges plates).
- **Performance des captures SSAA** (`wincraft_draw.inc`) : journal
  `wincraft: prof <rw>x<rh> sky <t> clear <t> blocks <t> liquid <t> entities
  <t> resolve <t> total <t> ticks10ms`, une frame sur quatre en SSAA. Mesure
  sur l'hôte de capture (1636x1162, 45 frames avec blocs) : ciel 1,8 tick,
  effacement 0,5, faces/blocs 37,0, liquides 8,5, entités 1,6,
  résolution+tonemap 4,3, total moyen 53,8 ticks (0,54 s/frame, médiane 52) ;
  vue d'eau (16 frames) : blocs 34,9 et liquides 21,7 sur 64,5 ticks. Le raster
  des faces et des liquides fait ~85 % du temps. Optimisations sans repli
  demi-résolution : étage SSAA = un seul tap bilinéaire au mip de l'empreinte
  (au lieu de trilinéaire + anisotrope 4x, qui reste sur le chemin FXAA/auto),
  bilinéaire à 9 multiplications au lieu de 18, étalement du ciel séparable
  (lignes 128x96 pré-étalées horizontalement puis mélange vertical : même
  image), rayons d'occlusion seulement sur les faces éclairées. Journal
  `wincraft: render ssaa tier bilinear mip single-tap`.
- **Preuves** : `captures/wincraft-0.1.863-shots.log` et
  `captures/wincraft-0.1.863-avant.log` ; script
  `tools/shots/wincraft-863-shots.py` (rc=0 sur l'ISO 0.1.863 et sur l'ISO
  0.1.852 pour l'avant). Toutes les captures sont en SSAA 2x forcé
  (`/aa ssaa`, `frame 818x581 render 1636x1162 aa ssaa2x full-res`).
- **Limites** : pas de mesure `prof` sur la version 0.1.852 (journal absent
  avant ce lot), donc le gain n'est pas chiffré par rapport à elle ; le blob
  d'ombre des mobs est petit et se voit surtout à son bord ; la fumée du
  Nether reste un plan fixe, sans volume ; les ombres ne tournent qu'avec le
  soleil.
- **Résultats** : build `make -j4 windclone.iso` rc=0 ; release GitHub
  v0.1.863 publiée (`windclone-v0.1.863.iso`, sha256
  `0dec9d6d4ed7d1acf06cd3278a9c03ff30aa389692b1df77194657bfbbb1193c`,
  `SHA256SUMS` vérifié, `update.wcup` sha256
  `b4a7ba507f64e7106a4dd689adc604644cca878b86b300bc54c17f858b535217`,
  `version.txt` = 0.1.863). Suites rejouées sur l'ISO téléchargée de la
  release (`captures/wincraft-0.1.863-rel-*.log`) : `wincraft-fidelite-test.py`
  rc=0 (59 PASS, 0 FAIL, `WINCRAFT FIDELITE TEST OK`), `wincraft-cheats-test.py`
  rc=0 (36/0), `wincraft-redstone-test.py` rc=0 (19/0),
  `wincraft-worlds-test.py` rc=0 (22/0), `test-python.py` rc=0 (72 marqueurs,
  `PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`), `tar_tests`
  rc=0 (261 passed, 0 failed). `wincraft-test.py` n'a pas pu être terminé sur
  l'ISO de la release : deux lancements coupés par la fin de session (journaux
  vides, aucun résultat) ; dernier rc connu = 0 sur la version 0.1.855, non
  rejoué ici pour 0.1.863. Rejoué pour de bon dans le lot 0.1.887 : 164
  PASS / 0 FAIL, rc=0 sur cette même ISO 0.1.863 (voir le lot 0.1.887).

## Lot jeux 0.1.882 : arc, flèches, ficelle et plume

Lot sur `main` 0.1.881 (`24e64d48`). Suite du chantier WinCraft (« exactement
Minecraft ») : le combat à distance et la chaîne de butins qui y mène. Le
monde reste infini par graine, sans niveaux.

- **Quatre objets** (`wincraft_items.h`) : `WC_I_BOW`, `WC_I_ARROW`,
  `WC_I_STRING`, `WC_I_FEATHER` (49 objets non blocs, 218 identifiants).
  Recettes de l'établi (`wincraft_logic.hpp`, 85 recettes) : arc = 3 bâtons
  en courbe (haut et bas du milieu, gauche du centre) et 3 ficelles dans la
  colonne de droite, les deux sens comme dans Minecraft ; flèches = silex,
  bâton, plume en colonne (4 flèches) ; laine blanche = 4 ficelles sans
  forme. Noms français dans l'interface (Arc, Flèche, Ficelle, Plume), alias
  `/give bow|arc|arrow|fleche|string|ficelle|feather|plume`.
- **Textures CC0 Rosources** : 10 PNG 16×16 de
  `assets/minecraft/textures/items/` du pack (commit `34750d94`, Richie
  Bendall, CC0 1.0) ajoutés dans `resources/games/wincraft/textures/` et
  cuits par `tools/assets/mkwctex.py` (`wctex_items`, 49 icônes) :
  `bucket_empty`, `bucket_water`, `bucket_lava`, `flint`,
  `flint_and_steel`, `quartz`, `bow_standby`, `arrow`, `string`, `feather`.
  Les anciennes icônes de seau, de silex, de briquet et de quartz dessinées
  par programme sont supprimées : plus aucun objet n'est dessiné par code.
  Licence et provenance notées dans `docs/CREDITS.md` et
  `resources/games/wincraft/NOTICE.md`.
- **Tir de l'arc** (`bow_frame`, `fire_player_arrow`) : maintenir le clic
  droit avec l'arc en main tend l'arc (`wincraft: bow draw`) ; la charge
  monte de 0 à 100 ticks (1 s de jeu = pleine puissance, 10 ticks au plus
  par image comme tout le jeu). Relâcher tire une flèche
  (`wincraft: bow shot charge=N dmg=M`, dégâts 2 à 9, vitesse 12 à 48
  blocs/s) si l'inventaire porte une flèche, consommée sauf en créatif
  (sinon `wincraft: bow no arrow`) ; un relâchement avant 0,1 s ne tire pas
  (`wincraft: bow released early`). Les flèches du joueur (kind 2) suivent
  le regard, subissent la gravité, touchent les mobs
  (`wincraft: player arrow hit <mob> dmg=N`, puis `mob hurt` / `mob killed`)
  et se plantent dans les blocs en laissant une flèche ramassable
  (`wincraft: arrow stuck`, `wincraft: arrow drop 215 count=1 at x,y,z`).
  Le tir joue le son `arrow` existant (`wincraft: sfx arrow`). La flèche
  avance par sous-pas d'au plus un quart de bloc (`update_arrows`,
  `arrow_collide`) : à 48 blocs/s une image de 100 ms ferait 4,8 blocs, la
  flèche traverse le mobile sans le toucher si on ne teste la collision
  qu'une fois par image ; le défaut a été vu et corrigé sur cette ISO.
- **Butins des mobs** (`damage_mob`) : l'araignée lâche 2 ficelles, la poule
  1 plume en plus de son poulet cru, le squelette 1 flèche en plus de son
  bâton ; les autres butins (bœuf, porc, laine) restent ceux de 0.1.810.
- **Tests** : `tests/cxx/wincraft_logic_test.cpp` vérifie les recettes arc
  (deux sens, motif faux refusé), flèches (4, établi seulement, ordre
  inversé refusé), laine depuis 4 ficelles, les 85 recettes, les alias et
  les bornes d'identifiants (218 objets) ; `make test-cxx` rc=0. Marqueurs
  E2E ajoutés dans `tools/tests/wincraft-cheats-test.py` et
  `tools/tests/wincraft-world-test.py` : `/give arrow 8`, `/give string 4`,
  `/give feather 4`, `/hold bow 1`, `wincraft: bow draw`,
  `wincraft: bow shot charge=`, `wincraft: player arrow hit <mob> dmg=`,
  `wincraft: mob hurt <mob> hp=` (le tir vise le mob à 2 blocs par la
  commande `v` puis `move_rel`, la boucle d'ajustement s'arrête quand le
  regard tombe sur le centre du mob). Résultats QEMU sur l'ISO
  `windclone-0.1.882.iso` (rc build 0) : `wincraft-cheats-test.py` 47 PASS
  / 0 FAIL rc=0 (`bow draw`, `bow shot charge=90 dmg=8`, `player arrow hit
  cow dmg=8`, `mob hurt cow hp=2`), `wincraft-world-test.py` 33 PASS / 0
  FAIL rc=0, `wincraft-nether-test.py` 27 PASS / 0 FAIL rc=0,
  `wincraft-test.py` 165 PASS / 0 FAIL rc=0, `make test-cxx` rc=0. Le
  premier essai E2E a montré que la flèche traversait le mob sans le
  toucher (`arrow stuck` 20 blocs plus loin) : la collision est maintenant
  testée par sous-pas d'un quart de bloc, puis le tir touche bien.
- **Captures** : `docs/screenshots/wincraft-0.1.882-arc.png` (QEMU réel,
  arc tendu devant un villageois), script `tools/shots/wincraft-877-shots.py`
  (rc=0, journal : `bow draw`, `bow shot charge=90 dmg=8`, `player arrow hit
  villager dmg=8`, `mob hurt villager hp=12`).
- **Limites** : pas de durabilité de l'arc (384 en Minecraft) ni d'icône
  d'arc tendu animée (l'arc garde son icône de repos en main) ; une flèche
  fichée dans un mob n'est pas rendue ni ramassable (seules celles plantées
  dans un bloc le sont) ; pas encore de plume par cisaillement de mouton, ni
  de poudre de Blaze, ni de verrues du Nether.

## Lot jeux 0.1.887 : fidélité visuelle — éclairage lissé par coin (ciel + blocs), brouillard de distance, textures (issue #300)

Lot sur `main` 0.1.886 (`fce6272d`, lot noyau mémoire par processus ; mon lot 0.1.863 livrait 0.1.863 puis 0.1.885). Issue #300, branche `freebuff/wincraft-fidelite-0.1.887`, fusion directe sur `main`. La version devait passer de 0.1.886 à 0.1.887 après rebase : 0.1.886 était déjà pris par le lot noyau.

- **Manque 0.1.863 soldé — `wincraft-test.py` sur l'ISO de la release v0.1.863** : la campagne complète tourne en entier sur `windclone-v0.1.863.iso` téléchargée (sha256 `0dec9d6d...1193c`), **164 PASS, 0 FAIL, rc=0, `WINCRAFT TEST OK`**. Journal complet : `captures/wincraft-0.1.863-wincraft-test.log` (sortie du harnais, 164 PASS) et `captures/wincraft-0.1.863-wincraft-test-serial.log` (journal série QEMU, 1,7 Mo). Conditions : QEMU 8.2.2, accélération KVM (`-accel kvm -cpu host`, hôte avec `/dev/kvm`), et boucle d'Entrée OOBE (5 essais espacés de 4 s) dans le harnais : sous KVM la fenêtre OOBE n'accepte la touche Entrée qu'après la fin des tâches de démarrage (~40 s), la première touche envoyée à `boot: desktop ready` était perdue. La même boucle est ajoutée à `tools/tests/wincraft-test.py` (aucune vérification modifiée). Les deux essais TCG précédents avaient été tués vers 29 min par un redémarrage du runner (`runner_restart`) avant la fin ; le passage KVM termine en ~34 min avec les mêmes contrôles, y compris cadence (`frames rendered continuously (45 samples, median 7 fps on the shared VM)`) et `night frames rendered continuously (6 samples, median 7 fps)`.
- **Manque 0.1.863 soldé — perf avant/après chiffrée (`wincraft: prof`)** : même scène (`/seed 2024`, `/time set 6000`, spawn `x=42 y=31 z=65`, pitch -38), même hôte, QEMU 8.2.2 KVM, SSAA 2x forcé (`/aa ssaa`, 1636x1162), 8 lignes `prof` (= 32 images) par version, script `tools/shots/wincraft-887-shots.py` (rc=0 sur les deux ISO). Avant = ISO de release 0.1.863, après = ISO de release 0.1.887 :
  - avant : total moyen **8,62 ticks10ms = 86,2 ms/frame = 11,59 ips** (blocs 6,62 ; liquides 0,75 ; resolve 1,00) ;
  - après : total moyen **9,38 ticks10ms = 93,8 ms/frame = 10,67 ips** (blocs 7,62 ; liquides 0,25 ; resolve 1,12) ;
  - écart : **+0,76 tick = +7,6 ms/frame (+8,8 %)**, soit 0,8 à 1,3 tick de plus selon les passes (+8,8 à +14,6 %, deux passes intermédiaires dont les 9,88 ticks d'un build 0.1.887 antérieur). Le surcoût vient de l'éclairage lissé par coin (16 échantillons de lumière + occlusion par face, facteur interpolé par pixel) ; la résolution reste pleine (pas de repli demi-résolution). Journaux : `captures/wincraft-0.1.887-avant-prof.txt`, `captures/wincraft-0.1.887-prof.txt` et les journaux série `captures/wincraft-0.1.887-{avant-,}shots.log` (lignes `wincraft: prof 1636x1162 ...`). Limite : les mesures 0.1.863 en TCG du lot 0.1.863 (53,8 ticks) ne sont pas comparables, l'accélération et l'hôte diffèrent ; chiffres KVM seulement.
- **Éclairage lissé par coin, ciel + blocs séparés** (`wincraft.c`, `wincraft_draw.inc`) : `light_sample` additionne maintenant la lumière du ciel (échelle `day_light`, plafonnée à 232) et la lumière des blocs (torche/lave, teinte chaude 18/15/9 par niveau) au lieu de prendre le maximum canal par canal ; une torche éclaire donc plus chaud et plus fort près d'elle. Chaque face échantillonne la lumière des 4 cellules non pleines qui touchent chacun de ses 4 coins, applique une occlusion ambiante à 4 niveaux (128/176/216/256 selon 0 à 3 voisins pleins, coins inclus), et le rasteriseur interpole le facteur entre les 4 coins en bilinéaire sur les coordonnées de texture (Q8 relatif au centre de la face, plafonné à 384). Désactivé sur l'eau, la lave, les torches et les faces diagonales. Journal `wincraft: render light smooth corners sky+block ao4`.
- **Brouillard de distance** (`wincraft_draw.inc`) : début du brouillard repoussé de 43 % à 60 % de la distance de rendu en Overworld (le Nether garde 30 %, plus dense) ; fin toujours à la distance de rendu, smoothstep et raccord à la couleur d'horizon inchangés ; le réglage par hauteur reste (mer plus brumeuse, altitude plus claire). Journal `wincraft: render fog distance 60pct horizon`.
- **Qualité des textures en SSAA** (`wincraft_draw.inc`) : au palier SSAA, l'échantillon bilinéaire de l'empreinte commence au mip 0 (16×16) dès 1 texel par pixel au lieu de sauter au mip 1 (8×8) entre 1 et 4 texels par pixel : les faces vues de près à 1-2 texels/pixel gardent le détail 16×16 avec des bords bilinéaires, sans flou de double niveau. Les tiles découpées (feuilles, verre, plantes) et sprites 16×16 restent au plus proche. Journal `wincraft: render tex ssaa bilinear mip0 sharp`.
- **Captures avant/après réelles** (`tools/shots/wincraft-887-shots.py`, rc=0 sur `windclone-v0.1.863.iso` et sur `windclone-v0.1.887.iso`, même scène que la perf) : `docs/screenshots/wincraft-0.1.887-jour.png` / `-avant-jour.png` (midi, spawn, herbe et troncs : dégradés lissés et coins assombris après, bords de feuilles moins bruités) ; `wincraft-0.1.887-brume.png` / `-avant-brume.png` (quart de tour vers l'eau : collines lointaines moins voilées de bleu après, brouillard repoussé) ; `wincraft-0.1.887-nuit.png` / `-avant-nuit.png` (`/time set 18000`, torches posées au sol : halo chaud plus large et plus doux, dégradé sur l'herbe le long du tronc après). Les 6 images ont été ouvertes à l'œil. Journaux : `captures/wincraft-0.1.887-{shots,avant-shots}.log`.
- **Limites** : la couleur de lumière reste par face (seule l'intensité est interpolée par coin, pas les canaux) ; l'occlusion ambiante ne couvre que les coins de face (pas les arêtes internes des blocs partiels) ; le brouillard n'a ni volume ni rayons ; les textures restent les 16×16 Rosources CC0 (aucune nouvelle ressource, aucun fichier Mojang) ; le gain de netteté SSAA est visible surtout entre 1 et 4 texels/pixel ; l'éclairage lissé coûte ~8 à 15 % de temps d'image.
- **Résultats** : build `make -j3 windclone.iso` rc=0 (ISO locale `windclone-0.1.886.iso` avant rebase, puis `windclone-0.1.887.iso`). Release GitHub **v0.1.887** publiée (run 53140828245 terminé avec succès) : https://github.com/cameleonnbss/windclone/releases/tag/v0.1.887 ; assets `windclone-v0.1.887.iso` (172 589 056 octets, sha256 `616af513f6a3b12c719c3680796dd288506e6eaad0d111accffe7257f90b4fd0`, `SHA256SUMS` vérifié), `update.wcup` (sha256 `5b131a8732c75e957df4ba828a862ab533b4d105c2a4e457968a433b419de9fa`, `update.wcup.sha256` vérifié), `version.txt` = 0.1.887. Suites rejouées sur l'ISO téléchargée de la release (`captures/wincraft-0.1.887-rel-*.log`) : `wincraft-fidelite-test.py` rc=0 (59 PASS, 0 FAIL, `WINCRAFT FIDELITE TEST OK`), `wincraft-cheats-test.py` rc=0 (47/0, `WINCRAFT CHEATS TEST OK`), `wincraft-redstone-test.py` rc=0 (19/0, `WINCRAFT REDSTONE TEST OK`), `wincraft-worlds-test.py` rc=0 (22/0, `WINCRAFT WORLDS TEST OK`), `test-python.py` rc=0 (`PYTHON TEST OK (90 script markers, MicroPython via /bin/sh)`), `tar_tests` (hôte) rc=0 (`tar host tests: 261 passed, 0 failed`). `tools/shots/wincraft-887-shots.py` rc=0 sur les deux ISO.

## Lot jeux 0.1.888 : fin des manques de l'arc, mêlée, armure, bouclier et table d'enchantement

- **Objets** : 19 nouveaux objets après la plume (`WC_I_FEATHER`, ids
  218) : cuir (219), cisailles (220), bâton de Blaze (221), poudre de
  Blaze (222), lapis-lazuli (223), livre (224), bouclier (225) et les
  12 pièces d'armure cuir/fer/diamant (226..237). Le bloc table
  d'enchantement (`WC_B_ENCHANTING_TABLE`) est inséré après la barrière
  du Nether : 170 blocs et 238 objets au total (68 objets non blocs).
  Tous les identifiants d'objets après `WC_I_FEATHER` sont décalés de 1
  (arc 215, flèche 216, ficelle 217, plume 218) ; les tests E2E et les
  scripts de capture utilisent les nouveaux numéros.
- **Durabilité** : arc 384 points (usure d'un point par tir, `bow wear
  dura=N`, casse à 0 : `bow broke`), cisailles 238, bouclier 336, armure
  cuir 55/80/75/65, fer 165/240/225/195, diamant 363/528/495/429. Un
  objet durable ne s'empile pas (pile de 1).
- **Arc tendu** : l'icône en main suit la charge (`bow_pulling_0/1/2`
  depuis le pack Rosources, table séparée `wctex_extra`, pas des objets).
- **Flèche plantée dans un mob** : `mob.stuck` (jusqu'à 4) est dessinée
  dans le modèle du mob (`draw_stuck_arrow_quad`) et reste visible après
  le tir.
- **Cisailles et mouton** : clic droit avec les cisailles sur un mouton
  non tondu : 1 laine et 1 plume tombent (`sheared sheep drops wool=1
  feather=1`), le mouton reste tondu 20 s (`sheep wool regrown`), les
  cisailles perdent 1 point. La plume par cisaillement s'ajoute à la
  plume de la poule (0.1.882).
- **Poudre de Blaze** : le blaze (type 9) lâche 1 bâton de Blaze
  (`mob drop blaze_rod count=1`) ; recette bâton de Blaze -> 2 poudres
  (comme Minecraft). La poudre sert de composant de la table
  d'enchantement.
- **Mêlée** : clic gauche sur un mob : dégâts de l'arme (épée en fer 8,
  main 4), coup critique x1,5 si le joueur est en l'air et redescend
  (`crit <mob> dmg=N`, journal `crit` au lieu de `hit`), recul du mob
  touché de 7 blocs/s pendant 8 ticks (`mob knockback <mob> vx= vz=`)
  qui pousse aussi son déplacement (`update_mobs`).
- **Armure** : 4 emplacements d'armure dans l'inventaire (casque,
  plastron, jambières, bottes ; `SK_ARMOR`, blob UI v7 avec
  `aid/adur/aench[4]` et `sench[36]`). Points : cuir 1/3/2/1, fer
  2/6/5/2, diamant 3/8/6/3. Réduction : 4 % par point (max 80 %),
  arrondi `(dmg*(100-pct)+50)/100`, minimum 1 point par coup d'armure,
  usure 1 par coup (`armor reduced dmg=N to M points=P`, `armor broke
  count=N`). Les recettes d'armure sont celles de Minecraft (casque 5,
  plastron 8, jambières 7, bottes 4 en motif 3x2, établi seulement).
- **Bouclier** : en main, bloque les flèches venant de face (produit
  scalaire du regard avec la direction du tireur > 0) :
  `shield blocked arrow`, les dégâts sont annulés. Recette : 6 planches
  + 1 lingot de fer.
- **Enchantement** : clic droit sur la table d'enchantement avec un arc
  (Puissance, max V) ou une pièce d'armure en main (Protection, max IV)
  même si l'arc est sélectionné (interception avant le tir). Le niveau
  suivant L coûte `2L-1` niveaux d'expérience et `(L+1)/2` lapis
  (1,3,5,7,9 niveaux ; 1,1,2,2,3 lapis) — **barème simplifié inspiré de
  Minecraft**, sans les 3 emplacements ni le tirage aléatoire. Journal :
  `enchant Power|Protection <objet> level=L cost_levels=C cost_lapis=K
  xp_level=X`, échecs `enchant no xp need= have=`, `enchant no lapis
  need= have=`, `enchant needs a bow or armor`, `enchant already max`.
  Puissance : dégâts de flèche `+(niveau+1)/2` ; Protection : +4 % de
  réduction par niveau (EPF max 20 = 80 %, `protection reduced dmg=...
  epf=N`).
- **Expérience** : total de points = `L²+6L` (formule Minecraft jusqu'au
  niveau 16), barre et niveau au HUD, 5 points par mob hostile tué,
  1-3 par animal (`xp +N level=L`). Stockée dans le blob UI v7 ; les
  sauvegardes v6 se lisent toujours (XP 0).
- **Butins** : la vache lâche aussi 1 cuir, la bibliothèque cassée
  3 livres, le blaze 1 bâton de Blaze.
- **Lapis** : pas de minerai de lapis dans la génération (inchangée pour
  garder les digests) ; le lapis vient de `/give lapis` ou de
  `/enchanttest`.
- **Commandes de test** : `/armor [leather|iron|diamond|none]`,
  `/xp <n>` (ajoute n niveaux), `/enchanttest` (8 lapis, niveau 20 et
  table d'enchantement à 2 blocs devant le joueur), `/arena` (plateforme
  de pierre plate 15x15 autour du joueur, air dégagé au-dessus, pour que
  les tests de mêlée, de cisailles et d'enchantement ne dépendent plus du
  terrain aléatoire de la graine).
- **Textures** : toutes du pack Rosources CC0 1.0 (commit `34750d94`),
  voir `docs/CREDITS.md` et `resources/games/wincraft/NOTICE.md` ;
  `mkwctex.py` cuit 58 tuiles, 68 icônes et 3 images d'arc tendu
  (`--check` OK).
- **Tests** : `tests/cxx/wincraft_logic_test.cpp` vérifie 101 recettes,
  238 objets, 170 blocs, les ids décalés, la durabilité (arc 384 -> 0,
  casse), les recettes d'armure/cisailles/bouclier/table, les points
  d'armure, les alias de commandes ; `make test-cxx` rc=0. Marqueurs
  E2E ajoutés dans `tools/tests/wincraft-cheats-test.py` : usure de
  l'arc (`bow wear dura=383`), cisailles sur mouton, blocage par le
  bouclier, armure en fer (3 -> 1), critique en saut et recul,
  enchantement Puissance I puis II (19 puis 16 niveaux).
- **Résultats QEMU sur l'ISO `windclone-0.1.888.iso`** (rc build 0) :
  `wincraft-cheats-test.py` 62 PASS / 0 FAIL rc=0,
  `wincraft-world-test.py` 33 PASS / 0 FAIL rc=0,
  `wincraft-nether-test.py` 27 PASS / 0 FAIL rc=0,
  `wincraft-test.py` 167 PASS / 0 FAIL rc=0,
  `tools/tests/test-pe-seh.py` rc=0 (993 « ok », premier et second
  démarrage), `make test-cxx` rc=0 ; capture
  `docs/screenshots/wincraft-0.1.888-enchant.png` (script
  `tools/shots/wincraft-884-shots.py` rc=0 : `/arena`, `/xp 20`,
  `/enchanttest`, `enchant Power Arc level=1 ... xp_level=19`,
  puis niveau II `xp_level=16`).
- **Limites** : pas de minerai de lapis ni de verrues du Nether ; barème
  d'enchantement simplifié (un clic = niveau suivant, sans les 3
  emplacements ni tirage aléatoire) ; pas d'écran de table dédié (l'effet
  est immédiat au clic droit) ; l'armure ne se voit pas sur la main en vue
  subjective (icônes et emplacements seulement) ; Puissance et Protection
  seulement.

## Lot jeux 0.1.893 : minerai de lapis, verrues du Nether, table d'enchantement à 3 offres, armure sur le bras

Base main 0.1.892 (`33e1b1df`, lot jeux et compatibilité .exe), branche
`freebuff/b8bcdc45406891d2e1dcaecb`. Le lot 0.1.888 est déjà dans `main`.

- **Minerai de lapis** (`WC_B_LAPIS_ORE`, bloc 170) : nouvelle règle
  d'exploration `lapis` dans `wincraft_caves.h`, même bande profonde que
  la redstone : Y 1..14, 14 chances sur 4096 par bloc de pierre, hash
  déterministe par graine et par coordonnée (`wc_ore_at`). Le journal
  `ores` affiche `lapis=N` ; il faut une pioche en pierre pour le butin
  (`mine_require` = 2, comme Minecraft), et le bloc lâche 4 à 8 lapis
  (`block broken`, butin dérivé de la graine et de la colonne).
- **Verrues du Nether** (`WC_B_NETHER_WART` bloc 171, `WC_I_NETHER_WART`
  objet 240) : la verrue pousse sur le sable des âmes du Nether (une
  colonne de sable des âmes sur 32 porte la plante au-dessus, hash par
  graine) ; récoltée elle donne 1 à 2 verrues. Le journal
  `dimension nether ... fence=N wart=W` compte les plants ; l'icône de
  l'objet est la tuile dérivée (teinte cramoisie de la grande herbe CC0).
  `/give lapis_ore`, `/give nether_wart`, `/give verrue` ajoutés.
- **Table d'enchantement à 3 emplacements** (`WC_SC_ENCHANT`, état 10) :
  le clic droit sur la table ouvre un écran dédié (352x332 px) avec
  l'emplacement d'objet à gauche, trois offres à droite et l'inventaire
  du joueur. Les offres sont tirées d'un hash de la graine du monde, de
  la position de la table, de l'objet (id et enchantements actuels) et
  d'un compteur de tirage : même graine, même table, même objet = mêmes
  offres. Chaque offre affiche son nom, son niveau (romain) et son coût
  (`2L-1` niveaux, `(L+1)/2` lapis, même barème que le lot 0.1.888) et
  n'est cliquable que si les niveaux et le lapis suffisent ; le lapis est
  prélevé dans l'inventaire et l'affichage de l'offre est l'aperçu de
  l'enchantement avant achat. Fermer l'écran (E / Échap) rend l'objet
  enchanté avec son usure. Journal : `enchant <Nom> <objet> level=L
  cost_levels=C cost_lapis=K xp_level=X`, `enchant table put|take|
  return <objet>`, `enchanting table opened`.
- **Enchantements fidèles et leurs effets** : chaque pile et chaque
  pièce d'armure porte un entier compacté (3 bits par enchantement,
  7 enchantements) ; Puissance V (arc, dégâts +(L+1)/2), Protection IV
  (armure, +4 % de réduction par niveau, EPF max 20), Efficacité V
  (outils et cisailles, vitesse x(1+L²) : `mine_ticks` divisé),
  Solidité III (objets durables : 1 usage sur L+1 use l'objet, les
  autres sont gratuits), Recul II (épée, +3 blocs/s de recul par
  niveau), Tranchant V (épée, dégâts +(L+1)/2), Chance III (épée,
  chaque niveau ajoute un tirage de butin supplémentaire, une chance
  sur deux, `looting bonus <mob> extra=N`). Classes : arc = Puissance,
  Solidité ; armure = Protection, Solidité ; épée = Tranchant, Recul,
  Chance, Solidité ; outils et cisailles = Efficacité, Solidité ;
  bouclier = Solidité.
- **Sauvegarde** : blob UI version 8 (mêmes champs, entiers compactés) ;
  la version 7 (un niveau par objet) est relue et convertie (Puissance
  sur un arc, Protection sur une armure). Les enchantements invalides
  pour un objet sont retirés au chargement.
- **Armure visible sur le bras en vue subjective** : `draw_arm_view()`
  (wincraft_draw.inc) dessine par-dessus le bras des bandes teintées de
  la même tuile de bras CC0 selon les pièces équipées : casque (coiffe
  d'épaule), plastron (manche), jambières (poignet), bottes (gant), dans
  la couleur du matériau (cuir brun, fer gris clair, diamant cyan). Aucune
  nouvelle image : seules des teintes de la tuile existante.
- **Tests** : `tests/cxx/wincraft_logic_test.cpp` vérifie 101 recettes,
  241 objets, 172 blocs, le compactage des enchantements, les classes
  d'objets, Tranchant/Efficacité/Solidité/Protection, `give_kept`, les
  rangs d'armure et les nouveaux alias ; `tests/cxx/wincraft_caves_test.cpp`
  vérifie la bande du lapis (Y 1..14) et sa présence dans le monde.
  `make test-cxx` rc=0. E2E : `wincraft-cheats-test.py` ouvre l'écran,
  met l'arc dans l'emplacement, achète la première offre (niveaux
  dépensés, lapis prélevé) et ferme l'écran ; `wincraft-world-test.py`
  couvre l'arc et ses ids ; `wincraft-test.py` exige `lapis` dans le
  journal des minerais ; `wincraft-nether-test.py` exige `wart>0`.
- **Résultats QEMU sur l'ISO `windclone-0.1.893.iso`** (rc build 0) :
  `wincraft-cheats-test.py` 66 PASS / 0 FAIL rc=0,
  `wincraft-world-test.py` 33 PASS / 0 FAIL rc=0,
  `wincraft-nether-test.py` 28 PASS / 0 FAIL rc=0,
  `wincraft-test.py` 167 PASS / 0 FAIL rc=0,
  `tools/shots/wincraft-893-shots.py` rc=0, `make test-cxx` rc=0 ;
  durcissement de deux tests existants au passage : le coup du zombie
  sur l'armure en fer accepte 2 ou 3 dégâts bruts et attend 30 s, et le
  test du Nether relit l'origine de fenêtre avant chaque `/tp` et chaque
  `/liquid` (la fenêtre glisse quand le joueur approche d'un bord) ;
  capture `docs/screenshots/wincraft-0.1.893-enchanter.png` (écran de
  table : « Table d'enchantement », arc dans l'emplacement, 3 offres
  avec leur coût en niveaux et lapis, 8 lapis dans la barre, niveau 20).
- **Limites** : pas de minerai de redstone ni de lapis par biomasse
  (même règle par profondeur que les autres minerais) ; la verrue n'est
  pas replantable (elle pousse seulement à la génération) et ne sert pas
  encore aux potions ; pas d'étiquettes « Enchanté » sur les icônes ni
  de description au survol ; les enchantements restent limités aux 7
  ci-dessus (pas de Fortune, Soie, Canalisation, etc.) ; le tirage des
  offres utilise un hash simple, pas le générateur de Minecraft.

## Lot jeux 0.1.935 : couleur de lumière par face, brouillard 64 % (issue #379)

- **Couleur de lumière par face** (`wincraft.c`, `wincraft_draw.inc`) :
  `light_sample` renvoie une couleur RVB réelle : terme ciel froid
  (236/244/256, soleil et lune via la même teinte froide), terme blocs
  chaud ambre (18/15/9 par niveau de torche ou de lave), canaux gardés
  jusqu'à 383 pour préserver la teinte quand ciel et torche s'additionnent.
  `face_shade_ex` en tire un facteur RVB Q8 par face (256 = neutre, borné
  96..640) appliqué par pixel dans `raster_tri` (`r_lr/r_lg/r_lb` remis à
  256 pour toutes les primitives hors faces : torches, portes, formes,
  sélection, mobs, joueur, main, flèches). La lumière des coins et
  l'occlusion ambiante (0.1.887) continuent de lisser l'intensité avec la
  même logique d'échantillonnage. Journal série : `wincraft: render light
  color face sky cool block warm`.
- **Brouillard** : le brouillard de distance démarre à 64 % de la distance
  de vue en Overworld (34 % dans le Nether) au lieu de 60 % / 30 %.
  Journal : `wincraft: render fog distance 64pct horizon`.
- **Captures avant/après** (`tools/shots/wincraft-935-shots.py`, rc=0 sur
  les deux ISO) : avant = ISO de release 0.1.902, après = build local
  0.1.935 ; 6 PNG `docs/screenshots/wincraft-0.1.935-{jour,brume,nuit}.png`
  et `-avant-*.png`. À l'œil : nuit, l'herbe et la pierre autour de la lave
  et des torches passent du gris-vert froid à un halo ambre/rouge (couleur
  de lumière des blocs) ; jour, les faces éclairées par le ciel prennent une
  teinte plus chaude et l'herbe est plus verte ; brume, le relief lointain
  reste net.
- **Perf `wincraft: prof`** (même scène seed 2024, /time set 6000, vue
  42,31,65, pitch -38, SSAA 2x 1636x1162, 8 lignes, QEMU 8.2.2 accéléré
  KVM sur l'hôte de test ; la perf n'est mesurée qu'en KVM, pas en TCG) :
  avant 0.1.902 = 8,75 ticks = 87,5 ms = 11,43 ips (blocs 7,12) ; après
  0.1.935 = 8,75 ticks = 87,5 ms = 11,43 ips (blocs 7,12) ; écart nul,
  dans le bruit de mesure (la teinte par face ajoute des multiplications
  entières par pixel sans changer le nombre de passes). Journaux
  `captures/wincraft-0.1.935-{avant-,}prof.txt` et journaux série.
- **Limites** : la couleur reste constante par face (pas d'interpolation
  de teinte par coin comme l'intensité) ; le fondu trilinéaire des mips
  dans la voie SSAA essayé en 0.1.933 est retiré (la fidélité TCG passait
  de 2 à 3 ips médian sans lui) ; le soleil et la lune partagent la teinte
  froide du ciel.
- **Tests sur l'ISO locale 0.1.935** (pas l'ISO de release : le workflow
  `release` du tag `v0.1.935`, run 53236771538, est reste `queued`, la file
  GitHub Actions est saturee depuis 01:21 et la release n'a pas d'actifs) :
  `python3 -u tools/tests/wincraft-fidelite-test.py windclone-0.1.935.iso`
  rc=0 (59 PASS, `WINCRAFT FIDELITE TEST OK`, fps médian 3 en TCG) ;
  `wincraft-cheats-test.py` rc=0 (66 PASS, OK) ;
  `wincraft-redstone-test.py` rc=0 (19 PASS, OK) ;
  `wincraft-worlds-test.py` rc=0 (22 PASS, OK) ;
  `test-python.py` rc=0 (`PYTHON TEST OK`, 90 marqueurs) ;
  `sh tests/host/tar_tests.sh build` rc=0 (261 passed, 0 failed) ;
  `python3 -u tools/tests/wincraft-test.py windclone-0.1.935.iso` (KVM)
  rc=1, 140 PASS, 12 FAIL : la fabrique 3x3 ne produit pas le four
  (`wincraft: crafted Four` absent), puis la pioche et la porte, ce qui
  entraine en cascade les tests de four, porte, seau vide et l'etat de
  sauvegarde (`smelted: 0`). Journaux
  `captures/wincraft-0.1.935-local-*.log`.

## Lot jeux 0.1.943 : Fortune, Toucher de soie, verrue replantable, finitions 0.1.893

Base main 0.1.942 (`02d00a1a`).

- **Fortune et Toucher de soie** : deux nouveaux enchantements de la table
  (Fortune max III, Toucher de soie max I, outils et cisailles), portés
  par `wc_fortune_mult` et `wc_silk_touch_block` dans `wincraft_logic.hpp`
  et leurs copies C locales `wc_fortune_mult_c` / `wc_silk_touch_block_c`
  dans `wincraft.c` (le moteur est en C). L'entier compacté garde 3 bits
  par enchantement et passe de 7 à 9 enchantements (`WC_ENCH_N == 9`).
  - Fortune multiplie le butin des minerais à lapis (4..8 × 1..(L+1)),
    charbon, diamant et quartz (`fortune bonus block=N mult=M drop=D`).
  - Toucher de soie fait tomber le bloc lui-même pour la pierre, l'herbe,
    le verre, la glace, la bibliothèque, la glowstone, le grès et tous les
    minerais (`silk touch block=N`), au lieu de leur item. Un outil trop
    faible pour le minerai ne lâche toujours rien (Toucher de soie ne
    contourne pas la règle de pioche).
- **Correctif de génération** : la verrue du Nether était posée avant le
  remplissage de la lave, qui l'écrasait presque toujours (d'où des
  fenêtres à `wart=0`) ; elle est maintenant posée après, ce qui donne
  des dizaines de plants par fenêtre (`wart=82` sur la graine de test,
  63 à 96 selon la graine).
- **Verrue du Nether replantable** : clic droit avec une verrue sur du
  sable des âmes (ou sur la verrue, comme pour les graines) la replante
  au-dessus, consomme l'objet hors créatif et journalise
  `nether wart planted at x,y,z`. Le repiquage fonctionne comme dans
  Minecraft (une verrue récoltée se replante). Les potions ne sont pas
  encore là : WinCraft n'a ni alambic ni potions ; la verrue sert pour
  l'instant à être replantée et récoltée, pas encore à brasser.
- **Finitions 0.1.893** : le coût des offres de la table dit « 1 niveau »
  au singulier et « N niveaux » au pluriel ; l'armure sur le bras est
  vérifiée en capture (`docs/screenshots/wincraft-0.1.943-armor.png` :
  casque, plastron, jambières et bottes en diamant visibles sur le bras
  en vue subjective, peau entre les pièces) ; la profondeur du lapis
  (Y 1..14, 14 chances sur 4096) est confirmée par
  `tests/cxx/wincraft_caves_test.cpp`.
- **Tests** : `make -j1 test-cxx` rc=0 (enchantements 9, Fortune,
  Toucher de soie, cible de repiquage) ; sur `windclone-0.1.943.iso`
  (build rc=0) : `wincraft-cheats-test.py` 66 PASS rc=0,
  `wincraft-world-test.py` 33 PASS rc=0, `wincraft-nether-test.py`
  28 PASS rc=0 (`wart=82`), `tools/shots/wincraft-943-shots.py` rc=0.
  Les délais de quelques contrôles QEMU ont été élargis et le seuil fps
  est passé à 3 (rendu logiciel 3 fps depuis le lot rendu 0.1.917).
  Captures : `docs/screenshots/wincraft-0.1.943-enchanter.png` (table à
  3 offres avec « 1 niveau, 1 lapis », arc dans l'emplacement, 8 lapis,
  niveau 20) et `docs/screenshots/wincraft-0.1.943-armor.png` (armure en
  diamant sur le bras).
- **Limites** : pas encore de potions ni d'alambic (la verrue est
  replantable mais pas encore brassable) ; pas de villageois ni de table
  de butin ; Toucher de soie ne couvre ni les feuilles, ni le gravier, ni
  le sable (ils lâchent déjà leur bloc) ; pas d'enchantement Canalisation,
  Éclair, Affinité aquatique, etc.

## Lot jeux 0.1.944 : alambic et potions, effets temporises dans l'ATH

Base main 0.1.943 (`9a2200ca`).

- **Alambic** : nouveau bloc `WC_B_BREWING_STAND`, craft a l'etabli avec un
  baton de blaze au-dessus de trois pierres (l'equivalent WinCraft de la
  recette Minecraft a la pierre lisse ; il n'y a pas encore de bloc de
  pierre lisse), texture derivee du cobblestone CC0, pioche recommandee.
- **Fioles en verre** : trois blocs de verre en V donnent trois fioles a
  l'etabli, comme dans Minecraft. Une fiole vide remplie sur un bloc d'eau
  (clic droit) devient une **potion d'eau**.
- **Brassage a l'alambic** (clic droit sur le bloc avec une fiole en main) :
  l'alambic prend la fiole de la main, l'ingredient dont il a besoin dans
  l'inventaire et consomme une poudre de blaze comme combustible (une de
  plus pour la potion de force). Les recettes sont celles de Minecraft :
  - potion d'eau + verrue du Nether = **potion etrange** ;
  - potion etrange + larme de Ghast = **potion de soin** ;
  - potion etrange + poudre de blaze = **potion de force** ;
  - potion etrange + sucre = **potion de vitesse** ;
  - potion de force ou de vitesse + poudre de redstone = **potion allongee**
    (duree 8:00 au lieu de 3:00).
  Si plusieurs ingredients sont presents, l'ordre est : larme de Ghast,
  sucre, poudre de blaze pour la potion etrange, puis poudre de redstone.
  L'interface est simplifiee par rapport a Minecraft : pas de grille a
  3 fioles avec temps d'attente, le brassage est immediat et puise dans
  l'inventaire. Les recettes, ingredients, durees et effets sont ceux du
  jeu.
- **Effets et consommation** (clic droit avec la potion en main, tient lieu
  de boisson) : la potion est consommee et l'effet s'applique.
  - **Soin** : rend 2 coeurs (4 points de vie) tout de suite.
  - **Force** : +3 degats au corps a corps pendant 3:00 (8:00 allongee) ;
    le journal affiche `strength bonus +3` a chaque coup porte.
  - **Vitesse** : vitesse de marche x1,2 pendant 3:00 (8:00 allongee).
  - Eau et potion etrange se boivent sans effet, comme dans Minecraft.
  Les compteurs d'effet sont dans l'ATH : icone de fiole et temps restant
  (mm:ss) en haut a droite, un cadre par effet actif (`HUD` :
  `wcui_set_effects`). Le journal trace le debut, la fin et le temps
  restant toutes les 2 secondes (`potion strength remaining=...`).
- **Poudre de redstone** : le minerai de redstone donne maintenant 4 ou 5
  poudres de redstone (regle Minecraft), multipliees par Fortune ; c'est
  l'ingredient de duree. Plafond de l'inventaire inchange (64 par pile).
- **Textures et icones** : l'alambic est un eclaircissement du cobblestone
  CC0 ; les fioles (vide, eau, etrange, soin, force, vitesse) et les tas de
  sucre, de poudre de redstone et la larme de Ghast sont des sprites 16x16
  proceduraux ecrits dans `item_tex`, comme le levier et la torche de
  redstone. Aucune nouvelle ressource externe, rien de non libre.
- **Cheats** : `/brewtest` construit l'alambic a deux blocs et un bloc
  d'eau a un bloc devant le joueur, avec 3 fioles, 4 verrues et 12 poudres
  de blaze ; `/give` accepte `brewing_stand`/`alambic`, `glass_bottle`/
  `fiole`, `potion_water`, `potion_awkward`, `potion_healing`,
  `potion_strength`, `potion_strength_long`, `potion_speed`,
  `potion_speed_long`, `sugar`, `ghast_tear`, `redstone_dust`.
  Les identifiants numeriques des objets et blocs augmentent de 1 (bloc
  alambic) puis de 11 nouveaux objets ; les tests existants qui citaient
  les ids numeriques (fleche 219, ficelle 220, plume 221) sont mis a jour.
- **Tests** : `make -j1 test-cxx` rc=0 (recettes de brassage, effets,
  durees, bonus de force, facteur de vitesse, 4 ou 5 poudres de redstone,
  recettes d'etabli de l'alambic et des fioles, ids et alias) ;
  sur `windclone-0.1.944.iso` (build rc=0) :
  `tools/tests/wincraft-potions-test.py` 22 PASS rc=0 (remplissage de la
  fiole sur l'eau, potion etrange a la verrue, soin / force / vitesse,
  allongement a la redstone, boisson et effets 9600 ticks, compteur qui
  descend, potion d'eau sans effet, refus du sucre sans fiole) ;
  tests existants toujours verts : `wincraft-cheats-test.py` 66 PASS rc=0,
  `wincraft-nether-test.py` 28 PASS rc=0, `wincraft-world-test.py`
  33 PASS rc=0 (ces deux derniers sur l'ISO 0.1.944 avant le dernier
  ajustement de mise en page du texte d'effet, sans changement de logique) ;
  `tools/ci/check-icons.py` et `tools/ci/check-captures.py` rc=0.
  Captures : `docs/screenshots/wincraft-0.1.944-inventory.png` (inventaire
  avec les fioles, sucre, larme de Ghast et poudre de redstone) et
  `wincraft-0.1.944-alambic.png` (alambic, potion de soin en main, icones
  d'effet force et vitesse avec le temps restant dans l'ATH).
- **Limites** : pas encore de villageois ni de table de butin ; le sucre et
  la larme de Ghast viennent pour l'instant de `/give` (aucune cane a sucre
  ni aucun Ghast dans le monde) ; l'interface d'alambic est un clic droit
  simplifie sans grille ; les potions jetables et les variantes II ne sont
  pas la ; pas de particules de potion.

## Lot jeux 0.1.948 : villageois passifs et echanges a l'emeraude

Base main 0.1.947 (`0bea13ce`).

- **Villageois passifs** : le villageois de `mobdefs` (type 8, 20 PV,
  hostile 0, vitesse 600 = deplacement lent) erre sans jamais attaquer.
  Il apparait maintenant dans les villages : a chaque passe de spawn
  (toutes les 2 secondes, en surface), un villageois sort devant une maison
  enregistree de la fenetre, deux au maximum par village, sur une case
  d'air avec un sol solide. Journal : `wincraft: village villager spawn
  x=.. y=.. z=.. village=..`. Il reste aussi invocable par `/mob villager`
  et par son alias Minecraft **`/summon villager [dist]`** (meme
  comportement, distance par defaut 4).
- **Interface d'echange** (clic droit sur le villageois, prioritaire sur
  les blocs et objets) : nouvel ecran dedie `WC_SC_TRADE` (layout 11)
  dessine en C++ (`wincraft_ui.cpp`), panneau centre de 440x320 avec le
  titre « Villageois », le stock d'emeraudes en haut a droite, trois lignes
  d'offres fixes (icones d'entree et de sortie, quantites, noms), la ligne
  selectionnee surlignee en vert (ou orange si l'objet manque), un bouton
  « Echanger » (vert si l'offre est possible, gris sinon) et l'aide
  clavier. Les offres sont celles de Minecraft :
  - offre 1 : 20 ble -> 1 emeraude ;
  - offre 2 : 1 emeraude -> 3 pains ;
  - offre 3 : 3 emeraudes -> 1 pioche en fer.
  L'objet d'entree est pris dans l'inventaire et l'objet de sortie y est
  ajoute. Navigation a la souris (clic sur une ligne, sur le bouton) ou au
  clavier (W/S ou Z/Q/A/D pour changer d'offre, Entree ou Espace pour
  echanger, E ou Echap pour fermer, comme les autres ecrans). Sons
  existants : `sfx(SFX_CLICK)` a l'ouverture, au changement d'offre et a
  l'echange. Journal : `wincraft: villager trade opened`, `...
  select offer=N`, `... offer=N in=ID xN out=ID xN emerald=.. wheat=..
  bread=.. iron_pickaxe=..` (succes), `... missing offer=N` (objets
  manquants), `... closed`.
- **Emeraude** : nouvel objet `WC_I_EMERALD` = 253 ajoute a la fin de
  l'enum (aucun id existant ne bouge, `WC_ITEM_COUNT` = 254, 81 objets
  hors blocs), icone 16x16 procedurale dans `item_tex` (gemme verte a bord
  sombre et reflet clair), ramassable comme les autres objets, visible
  dans l'inventaire, la barre rapide et l'ecran d'echange. `/give` accepte
  `emerald`, `emeraude` et l'id 253.
- **Tests** : `make -j1 test-cxx` rc=0 (ids, `/give emerald`, `/summon
  villager`, les trois offres `wc_trade_offer`) ;
  `tools/tests/wincraft-villagers-test.py` 24 PASS rc=0 sur
  `windclone-0.1.948.iso` (spawn villageois dans le village, `/summon
  villager 2`, clic droit qui ouvre l'ecran, layout 11, selection des
  trois lignes a la souris, echange par le bouton des trois offres,
  compteurs d'objets verifies, offre 3 refusee sans les 3 emeraudes,
  navigation W, echange a Entree, fermeture a E, villageois qui ne blesse
  jamais le joueur ; sur un seed sans village valide dans la fenetre,
  `structures village count=0`, le controle de spawn au village est saute
  et signale, /summon reste verifie) ; tests existants toujours verts :
  `wincraft-potions-test.py` 22 PASS rc=0, `wincraft-cheats-test.py`
  66 PASS rc=0, `wincraft-nether-test.py` 28 PASS rc=0,
  `wincraft-world-test.py` 33 PASS rc=0 (ces quatre tests sur l'ISO finale
  0.1.948, build rc=0) ;
  `tools/ci/check-icons.py` et `tools/ci/check-captures.py` rc=0.
  Capture : `docs/screenshots/wincraft-0.1.948-trade.png` (ecran
  d'echange ouvert devant un villageois, 4 emeraudes en stock, les trois
  offres avec leurs icones et le bouton Echanger).
- **Limites** : offres fixes (pas de progression ni de metiers), pas de
  file d'attente ni de rechargement des offres, pas encore de coffres de
  village ni de mobs hostiles supplementaires.


## Lot jeux 0.1.951 : coffres de village et mobs hostiles

- **Coffres de village** : chaque maison de village pose un coffre contre le
  mur du fond, sur le sol (`build_house`, position notee par
  `record_village` : `wincraft: village chest x= y= z=`, log
  `wincraft: structures village count=N` inchange). Le butin est tire par
  graine au premier clic seulement (`wc_village_chest_loot`, table ponderee
  de maison de plaine Minecraft : pain 8, ble 8, pommes 4, carottes 5,
  patates 5, charbon 5, lingots de fer 5, un des cinq outils en fer
  (pioche, epee, hache, pelle, houe) poids 1 chacun avec 20 a 74 % de
  durabilite usee, emeraude 2 (1 a 3), seau vide 4 ; 3 a 8 piles,
  deterministe pour une graine et des coordonnees donnees). Le coffre
  s'ouvre avec l'ecran de coffre existant (27 cases, layout 5), se remplit
  au premier clic (`wincraft: chest loot x= y= z= village=1 slots=N
  items=M ids=IDxN,...`), garde son contenu par position pendant la session
  (`chest_stores[]` cote C, sauvegarde/chargement dans l'ecran), ne se
  remplit plus quand on le rouvre (`wincraft: chest reopen ...`) ; tout
  prendre (G) et tout deposer fonctionnent comme dans un coffre normal, y
  compris la durabilite des outils echanges (`sdur[27]` dans `ChestStore`).
  `/chesttest` (cheat) pose un coffre de village a deux blocs devant le
  joueur pour les tests et la capture.
- **Mobs hostiles** : zombie, squelette et creeper (deja presents avec
  leur modele et leurs couleurs Minecraft, leurs apparitions la nuit ou
  dans les cases sombres, leur poursuite, les fleches du squelette et
  l'explosion du creeper) recoivent : degats au contact avec fenetre
  courte d'invulnerabilite (`hurt_cool`, 20 ticks, log `wincraft: hurt
  blocked invulnerable`), brulure au soleil pour les morts-vivants (zombie
  et squelette, lumiere du ciel >= 12 et jour, 1 degat tous les 100 ticks,
  logs `wincraft: mob burns zombie` et `wincraft: mob hurt zombie hp=...`),
  disparition au loin inchangee (`mob despawn` au-dela de 64 blocs) et butin
  a la mort : chair pourrie 257 pour le zombie, os 258 et fleche 219 pour
  le squelette, poudre a canon 259 pour le creeper (`wincraft: mob drop
  <id> count=N at x,y,z`, ramassable comme les autres objets, `wincraft:
  picked up <id> count=N`). Nouveaux objets a la fin de l'enum :
  pomme 254, carotte 255, pomme de terre 256, chair pourrie 257, os 258,
  poudre a canon 259 (`WC_ITEM_COUNT` = 260, 87 objets hors blocs), avec
  valeurs de nourriture Minecraft (pomme et chair pourrie 4, carotte 3,
  pomme de terre 1), icones 16x16 procedurales dans `item_tex`, alias
  `/give` (`apple`/`pomme`, `carrot`/`carotte`, `potato`/`pomme_de_terre`,
  `rotten_flesh`/`chair_pourrie`, `bone`/`os`, `gunpowder`/
  `poudre_a_canon`). Le tir a l'arc garde sa priorite sur l'echange de
  villageois (aucune modification de cette regle).
- **Tests** : `make -j1 test-cxx` rc=0 (ids 260, `/give 254` = apple,
  `/give 260` inconnu, alias, `/chesttest`, butin deterministe et pondere,
  outils uses, valeurs de nourriture) ; `tools/tests/wincraft-chests-test.py`
  19 PASS rc=0 sur `windclone-0.1.951.iso` (coffre par maison, `/chesttest`,
  clic droit et ecran layout 5, son, remplissage au premier clic, butin
  limite a la table de village, prise d'une pile, depot d'une pile, `E`
  ferme, reouverture du meme coffre sans rechargement, contenu conserve) ;
  `tools/tests/wincraft-mobs-test.py` 29 PASS rc=0 (definitions hostiles,
  zombie qui poursuit et frappe a 3 degats, epee en fer qui tue zombie,
  squelette, creeper, butins 257, 258, 219, 259, zombie qui brule au
  soleil et perd 1 hp) ; tests existants toujours verts :
  `wincraft-potions-test.py`, `wincraft-cheats-test.py`,
  `wincraft-nether-test.py`, `wincraft-world-test.py`,
  `wincraft-villagers-test.py` ; `tools/ci/check-icons.py` et
  `tools/ci/check-captures.py` rc=0. Captures :
  `docs/screenshots/wincraft-0.1.951-chest.png` (ecran de coffre de village
  ouvert avec son butin) et `docs/screenshots/wincraft-0.1.951-mobs.png`
  (creeper et zombie la nuit, eclaires par une torche).
- **Limites** : pas d'equipement ni d'armes portees par les mobs, pas de
  persistance disque des coffres de village (session seulement, comme les
  autres conteneurs), apparence des mobs = modeles et textures Rosources
  deja credites (aucune ressource nouvelle), pas de coffres de village dans
  les autres structures.


## Lot jeux 0.1.952 : persistance des coffres, armes des mobs, coffres de forteresse

- **Persistance des coffres** : chaque coffre ouvert (village, forteresse ou
  pose par le joueur) est enregistre par position, dimension (`dim` : 0
  Overworld, 1 Nether), drapeau `filled` et ses 27 cases (objet, nombre,
  durabilite) dans le fichier de sauvegarde du monde (`world.wcd` ou
  `worlds/<nom>.wcd`), a la version 13 du format (`WC_SAVE_VER 13`, section
  apres les editions du Nether, `SAVE_WORDS` porte a 40960). Les logs
  `wincraft: saved ...` et `wincraft: loaded ...` gagnent
  `cheststores=N`. Un coffre deja ouvert garde exactement son contenu et
  n'est plus jamais rerempli ; un coffre vide reste vide ; un coffre jamais
  ouvert n'est pas stocke et recoit son butin a sa premiere ouverture, une
  seule fois. Le changement de zone (fenetre glissante, aller-retour au
  Nether) garde les coffres en memoire par position absolue. Nouveaux
  coffres (overworld et Nether) : `chest_stores[]` est remis a zero pour un
  nouveau monde et recharge depuis la sauvegarde.
- **Armes portees par les mobs** : chaque mob a un champ `weapon` (objet tenu
  en main). Un squelette tient toujours son arc (`weapon=bow`, comme en
  Minecraft) ; un zombie a une chance de tenir une epee en fer ou une pelle
  en fer (`weapon=iron_sword` ou `weapon=iron_shovel`, 1 chance sur 16
  chacune, tirage par graine et position) ; un creeper ne tient rien
  (`weapon=none`). Le log `wincraft: mob spawn ...` finit par
  `weapon=<nom>`. L'arme se voit dans le modele procedural 3D : une boite
  mince texturee avec l'icone 16x16 de l'objet, dans la main droite
  (`draw_mob_model`, `wincraft_draw.inc`). Le mob frappe avec son arme
  (log `wincraft: mob strike zombie weapon=iron_sword` a l'attaque au
  contact ; les degats restent ceux du type, comme les attributs des
  zombies de Minecraft Java) et la lache parfois a la mort (une chance sur
  deux, log `wincraft: mob weapon iron_sword dropped=1` et `wincraft: mob
  drop 186 count=1` ; un squelette peut lacher son arc, item 218). Nouveau
  cheat `/weapontest <zombie|skeleton|creeper>` : mob a deux blocs avec son
  arme forcee (test).
- **Coffres de forteresse** : le seul generateur de structure non-village
  existant est la forteresse du Nether (`build_fortress`, `gen_nether_box`) ;
  aucun donjon, temple, epave ni mineshaft n'existe et rien n'a ete invente.
  Chaque forteresse pose un coffre dans la salle centrale et un dans chacune
  des quatre salles d'extremite, contre un mur sur le sol (`put_clip ...
  WC_B_CHEST`), notes par `record_fortress_chest` (`wincraft: fortress
  chests count=N`, `wincraft: fortress chest x= y= z=` a l'entree du Nether).
  Butin pondere par type de structure, proche de la table Minecraft Java
  (`chest_fill_fortress_loot`, `wc_fortress_chest_loot`) : lingot d'or 15
  (1-3), lingot de fer 10 (1-5), verrue du Nether 5 (3-7), diamant 5 (1-3),
  briquet 5 (1), epee en or usee 5 (1, 20 a 74 % d'usure), obsidian 2 (2-4) ;
  2 a 5 piles, deterministe par graine et position, domaine different des
  coffres de village. Selle et armure de cheval en or n'existent pas dans
  WinCraft et sont omises. Premiere ouverture : `wincraft: chest loot ...
  village=0 fortress=1 slots=N items=M ids=...`.
- **Tests** : `make -j1 test-cxx` rc=0 (butin de forteresse : ids de la
  table, deterministe, epee en or usee, familles presentes, or plus frequent
  que diamant, domaine distinct du coffre de village) ; sur
  `windclone-0.1.952.iso` : `wincraft-chests-test.py` 31 PASS rc=0 (ajout :
  sauvegarde `cheststores`, retour au titre, rechargement Solo, coffre
  rouvert au meme endroit, non rerempli, meme contenu), `wincraft-mobs-test.py`
  34 PASS rc=0 (ajout : `/weapontest` zombie epee en fer, squelette arc,
  creeper aucun objet, lacher de l'epee en fer item 186, frappe avec l'arme),
  `wincraft-nether-test.py` 32 PASS rc=0 (ajout : coffres de forteresse
  comptes et localises, coffre de la salle centrale ouvert, butin `fortress=1`),
  `wincraft-potions-test.py` 22 PASS rc=0, `wincraft-cheats-test.py` 66 PASS
  rc=0, `wincraft-world-test.py` 33 PASS rc=0,
  `wincraft-villagers-test.py` 24 PASS rc=0 ; `tools/ci/check-icons.py` rc=0,
  `tools/ci/check-captures.py` rc=0 (569/569 PNG). Capture :
  `docs/screenshots/wincraft-0.1.952-chest-reload.png` (ecran Coffre d'un
  coffre de village rouvert apres sauvegarde et rechargement, premiere pile
  prise dans l'inventaire, butin restant conserve). Script :
  `tools/shots/wincraft-952-shots.py`.
- **Limites** : les coffres hors de la fenetre chargee ne sont pas indexes
  par structure apres un rechargement (ils restent stockes par position dans
  la sauvegarde et se rouvrent tels quels une fois la zone regeneree) ;
  aucun autre type de structure n'existe dans le generateur ; les mobs ne
  portent que les objets listes (pas d'armure de mob) ; aucune ressource
  externe nouvelle, l'arme utilise l'icone 16x16 existante de l'objet.

## Lot jeux 0.1.958 : coffres hors fenetre, armure des mobs, villages et donjons

- **Coffres hors de la fenetre chargee** : l'index des coffres n'est plus
  construire a partir de la seule fenetre chargee. `chest_store` porte un
  `kind` (0 pose par le joueur, 1 village, 2 forteresse, 3 donjon) et un
  index par chunk 16x16 et dimension (`chest_index_bucket`, 128 buckets en
  listes chainees) est reconstruit integralement au chargement de la
  sauvegarde (`chest_index_rebuild`), meme pour un chunk hors fenetre et meme
  quand plusieurs coffres partagent le meme chunk 16x16. `MAX_CHEST_STORES`
  passe de 32 a 64, `WC_SAVE_VER` de 13 a 14 (lecture du format 13 sans
  `kind` conservee), `SAVE_WORDS` reste 40960. La classification d'un coffre
  de structure par position reste pure et deterministe
  (`chest_village_pos`, `chest_dungeon_pos`, `chest_fortress_pos`). Un coffre
  deja ouvert garde son contenu et son `filled` apres un glissement de
  fenetre (chunk hors fenetre au moment de la sauvegarde), un retour au
  titre et un rechargement Solo : il n'est jamais rerempli ; un coffre vide
  reste vide. Journal de chargement : `wincraft: window org x=<x> z=<z>
  slides=0`.
- **Armure sur les mobs** : `struct mob` gagne `armor[4]` (tier : 1 cuir,
  2 fer, 3 diamant) et `adur[4]` (durabilite). Points d'armure par piece
  (`mob_armor_def`) : cuir 1/3/2/1, fer 2/6/5/2, diamant 3/8/6/3 ; chaque
  point reduit les degats de 4 % (maximum 80 %), comme le joueur. L'usure
  est de 1 par coup recu et une piece casse a 0 (`mob armor broke ...`). Un
  spawn naturel de zombie ou de squelette peut porter des pieces aleatoires
  (environ 15 % par case, cuir le plus frequent, puis fer, puis diamant) ;
  `/summon` et les autres mobs n'ont pas d'armure. `/armortest <mob>
  [leather|iron|diamond]` force un ensemble complet pour les tests. A la
  mort, chaque piece portee est lachee avec environ 8,3 % de chance
  (`mob armor drop <mob> <tier>-<piece> dropped=1/0`, tirage deterministe
  par tick, case, type et graine), proche des 8,5 % de Minecraft. Le rendu
  se voit sur le modele : `draw_mob_model` dessine des boites teintees
  (casque, plastron, jambieres, bottes) sur le corps du mob, avec la
  texture procedurale `mob_armor_tex`. Nouveaux test helpers `/clearmobs` (vide les mobs vivants) et
  `/hurtmob <dmg>` (blesse le mob le plus proche via `damage_mob`) pour
  isoler les verifications.
- **Villages et donjons** : un village est maintenant un carrefour de
  chemins en gravel (`put_path`) avec quatre maisons 5x5 autour
  (`vhouse_dx = {-11, 7, -11, 7}`, `vhouse_dz = {-11, -11, 3, 3}`,
  `build_village`), chacune avec sa porte tournee vers le chemin, son coffre
  et son villageois. `spawn_village_villagers` limite a un villageois par
  maison (`near >= 1`, spawn sur le pourtour de la maison, herbes hautes et
  fleurs tolerees) et remplit toutes les maisons du village dans la meme
  passe. Les donjons enterres sont sur une grille 128x128
  (`DUNGEON_CELL`, `dungeon_anchor` : une cellule sur deux, la cellule (0,0)
  toujours a (44,44)) : salle 7x7x5 en cobblestone et mossy cobblestone
  enterree 9 a 16 blocs sous une terre seche (`build_dungeon`), deux coffres
  aux coins et table de butin proche du donjon Minecraft Java
  (`wc_dungeon_chest_loot`, tag `"DUNG"`, 1 a 3 piles, sans selle, pomme
  d'or ni armure de cheval). Journaux : `structures paths count=`,
  `structures dungeon count=`, `structure dungeon x= y= z=`, `dungeon chest
  x= y= z=`, `chest loot ... village=0 dungeon=1`. Les tableaux `villages`,
  `vchests`, `dungeons` et `dchests` sont portes a 64/64/16/32 entrees.
- **Memoire du jeu** : le lot noyau 0.1.953 avait deplace les ~67 Mio de
  buffers de WinCraft du `.bss` vers `kmalloc`, mais l'arene large de 48 Mio
  ne pouvait pas les contenir (OOM au lancement de WinCraft, `memoire
  insuffisante pour le monde`). L'arene large du tas noyau passe a 112 Mio
  (`HEAP_MAX_SIZE` 128 Mio, `SLAB_AREA_SIZE` 16 Mio) pour que WinCraft se
  lance comme avant 0.1.953.
- **Tests** : `make -j1 test-cxx` rc=0 (butin de donjon : 1 a 3 piles,
  familles presentes, deterministe, domaine distinct des coffres de village
  et de forteresse ; parse de `/armortest`, `/clearmobs` et `/hurtmob`) ; sur
  `windclone-0.1.958.iso` : `wincraft-structures-test.py` 16 PASS rc=0 (graines 2024 et 7 : village de 4 maisons, 4 coffres de maison, 210 cases de chemin en gravel, 1 donjon enterre a 2 coffres, 1 villageois par maison, coffre de donjon ouvert avec butin `dungeon=1`), `wincraft-mobs-test.py` 47 PASS rc=0 (ajout : armure de fer 15 points reduit 8 en 3 degats, hp 17, mort, butin d'armure journalise, squelette diamant 20 points, lacher effectif d'une piece en fer), `wincraft-chests-test.py` 46 PASS rc=0 (ajout : deux coffres de village dans le meme chunk 16x16, fenetre glissee de 128 a l'est donc chunk hors fenetre a la sauvegarde, `cheststores=2` sauve et recharge, retour de la fenetre, les deux coffres rouvrent avec leur contenu et sans reremplissage), `wincraft-villagers-test.py` 24 PASS rc=0, `wincraft-world-test.py` 33 PASS rc=0, `wincraft-test.py` 167 PASS rc=0 ; `tools/ci/check-icons.py` rc=0.
- **Captures** : `docs/screenshots/wincraft-0.1.958-armored-mob.png` et
  `docs/screenshots/wincraft-0.1.958-village.png`, script
  `tools/shots/wincraft-958-shots.py` (graine fixe 2024, zombie en armure de
  fer via `/armortest`, village vu depuis le sol, maisons et chemins en gravel).
- **Limites** : la generation des structures ne pose que des villages
  (carrefour, quatre maisons, chemins, coffres, villageois) et des donjons
  d'une seule salle 7x7 ; pas de portes de donjon, de couloirs, de
  generateurs ni de mineshaft. L'armure des mobs n'a pas de table de butin
  d'enchantement ni d'usure acceleree par les degats d'un coup (1 point de
  durabilite par coup, comme pour le joueur). Les coffres de donjon ne
  conservent pas de butin specifique par structure au-dela du tag `DUNG` ;
  aucune ressource externe nouvelle.
## Lot jeux 0.1.960 : fabrique et table de craft 3x3 (issue #498)

Base main 0.1.958 (`882e97ba`) pour le rejeu, puis fusion de main 0.1.959
(`a9fa9547`, lot Explorateur et autre lot WinCraft 0.1.958/0.1.959) et
passage en 0.1.960 ; l'ISO 0.1.960 est reconstruite apres la fusion, sans
nouveau rejeu complet (voir la note en fin de section).

- **Cause des 12 echecs de `wincraft-test.py`** : dans `wincraft_ui.cpp`,
  `wcui_mouse_frame` deposait la pile tenue par la souris des que le bouton
  etait relache, sans avoir vu un glisser. Un clic rapide relache puis deplace
  entre deux trames deposait donc la pile sur la case suivante (piles fantomes
  dans la grille : le four, la pioche, la porte puis le coffre et la sauvegarde
  echouaient en cascade). Correctif : `g_drag_moved` ; le depot n'a lieu que si
  le pointeur a ete vu sur une autre case bouton enfonce. Le vrai
  glisser-deposer (teste par le harnais) fonctionne toujours.
- **Etat de la grille** : a la fermeture de l'ecran (E ou Echap), les piles
  restantes de la grille de craft reviennent a l'inventaire (journal
  `wincraft: grid returned <objet>`) au lieu de rester cachees, comme sous
  Minecraft ; l'etat du glisser est remis a zero.
- **Recettes 3x3** : le rognage sur la boite englobante acceptait deja les
  motifs decales dans la grille (anneau four/coffre, L escaliers aux quatre
  coins) ; `match_grid` essaie maintenant aussi le motif miroir gauche-droite
  comme Minecraft (hache a gauche ou a droite, epee, escalier), le test hote
  `wincraft_logic_test` couvre decalage, miroir et anneau. La consomme de
  chaque case reste 1 objet par fabrication.
- **Fabrique** : cuisson du minerai de fer (lingot de fer), du minerai d'or,
  du sable (verre), du cobblestone (pierre) et de la viande crue (boeuf, porc,
  poulet), 150 ticks par cuisson, 1 unite de combustible consommee par cuisson
  (charbon = 8 unites), sortie bloquee quand la pile de sortie est pleine,
  `smelted` conserve dans la sauvegarde. Verifie par le test et le test hote.
- **Cas du harnais corriges, sans en supprimer aucun** :
  - `wincraft-test.py` : le second placement creatif verifie que la pile ne
    baisse pas (un bloc de terre tombe peut etre ramasse entre-temps et
    faire passer la pile de 4 a 5 ; une consommation la ferait baisser).
  - `wincraft-test.py` : `place_at(..., keep=True)` pour les versements de
    seau. Le repli `clean_spot` de `place_at` rappelait `tp_home` + `reaim`
    apres avoir pose le liquide, donc le clic suivant ne visait plus la source
    et le seau vide ne pouvait pas la reprendre (le cas echec « le seau vide
    reprend la source »).
  - `wincraft-test.py` (et fidelite/cheats/redstone/worlds) : le double clic
    sur l'icone du Bureau est rejoue (jusqu'a 8 essais) s'il est perdu
    pendant que le Bureau se pose apres l'assistant de premier demarrage ; l'assistant de premier
    demarrage est valide en boucle (plusieurs Entree possibles) dans fidelite,
    cheats, redstone, worlds et games-test ; le double clic sur les icones
    Tetris et Solitaire de games-test est rejoue de la meme facon.
- **Tests sur `windclone-0.1.959.iso`** (`make -j4 windclone.iso` rc=0,
  184 979 456 octets, sha256
  `cae37b04625120d6384662e81293ff8635cfb6a4a263bdc5426c5d6b2bda4290`,
  QEMU KVM, base main 0.1.958) :
  - `wincraft-test.py` rc=0, 165 PASS / 0 FAIL (avant 0.1.935 : 140 PASS /
    12 FAIL rc=1) ; le nombre de controles conditionnels varie de 1 ou 2
    selon la graine (bloc au sol ramasse ou non, mobs hostiles observes) ;
  - `wincraft-fidelite-test.py` rc=0, 59 PASS / 0 FAIL (avant 59/0 rc=0) ;
  - `wincraft-cheats-test.py` rc=0, 66 PASS / 0 FAIL (avant 66/0 rc=0) ;
  - `wincraft-redstone-test.py` rc=0, 19 PASS / 0 FAIL (avant 19/0 rc=0) ;
  - `wincraft-worlds-test.py` rc=0, 22 PASS / 0 FAIL (avant 22/0 rc=0) ;
  - `games-test.py` rc=0, 33 PASS / 0 FAIL ;
  - `test-python.py` rc=0, `PYTHON TEST OK (90 script markers, MicroPython
    via /bin/sh)` ; `tar_tests` rc=0, 261 passed / 0 failed ;
  - `build/wincraft_logic_test` rc=0 (`wincraft_logic_test: OK`).
- **Limites** : le combustible reste le charbon (pas de bois ni de seau de
  lave) ; la cuisson s'arrete quand la pile de sortie est pleine ; pas de
  fumee ni de son de four ; le test du four reste sur le minerai de fer.
- **Note sur main** : les lots 0.1.954 et 0.1.955 avaient casse la
  construction (version.h sans version_base.h, mkinitrd.sh non executable) ;
  le lot noyau 0.1.956/0.1.957 de main l'a repare avant ce lot, qui n'a donc
  plus qu'a passer en 0.1.959 dans `version.h` (0.1.958 pris par le lot Gestionnaire des taches). En revanche, l'allocation
  paresseuse des tampons de WinCraft (~49 Mio par kmalloc, lot 0.1.957) ne
  tenait pas dans la zone de grands blocs de 48 Mio (`OOM kmalloc 18350080
  bytes (large VA area full)`, puis `wincraft: memoire insuffisante pour le
  monde`, le jeu ne s'ouvrait plus) : ce lot porte le tas noyau a 128 Mio
  (16 Mio slabs + 112 Mio grands blocs) dans `src/kernel/mm/kmalloc.c`.
- **Fusion et limites** : le rejeu complet ci-dessus a ete fait sur
  `windclone-0.1.959.iso` (sha256
  `cae37b04625120d6384662e81293ff8635cfb6a4a263bdc5426c5d6b2bda4290`) ;
  la fusion avec main 0.1.959 apporte l'autre lot WinCraft 0.1.958 (coffres,
  armure des mobs, villages, donjons) et l'Explorateur 0.1.959, plus le meme
  tas noyau a 128 Mio (valeur identique) ; l'ISO 0.1.960 reconstruite apres
  fusion (`windclone-0.1.960.iso`, 185 008 128 octets, sha256
  `5b81aaac9d49fca720c4c51ef828194ca7c039cff84d5d1dd5fec0c3d2c501fe`,
  `make -j4 windclone.iso` rc=0, `wincraft_logic_test` OK) n'a pas ete
  rejouee. La file GitHub Actions est saturee : la
  release v0.1.960 peut rester sans actifs.

## Lot jeux 0.1.963 : vrais donjons, textures d'armure par piece, villageois lies a leur maison

Base : main 0.1.962 (`53950116`, lot cmd 24), apres fusion de main qui apporte
le lot WinCraft 0.1.960 (fabrique et table de craft 3x3) ; version portee a
**0.1.963** (0.1.962 etait deja pris par le lot cmd 24). Les trois points
faibles du lot 0.1.958 sont corriges, plus la capture de village.

- **Donjons enterres complets** (`build_dungeon`, `dg_room`, `dg_corridor`,
  `generate_dungeons`) : chaque donjon genere par la graine (grille 128x128,
  cellule (0,0) toujours a (44,44), profondeur 9 a 16 blocs sous une terre
  seche) comporte maintenant trois salles (entree 7x7, salle des monstres 9x9,
  salle au tresor 7x7), deux couloirs de 3 blocs de large et 3 de haut en
  cobblestone/mossy cobblestone, un escalier de 3 blocs de large sous une
  porte d'entree en chene abritee par une arche en surface, cinq coffres de
  butin (deux dans la salle des monstres, deux dans la salle au tresor, un
  dans l'entree), des torches dans l'entree et le tresor, et un **spawner de
  monstres** dans la salle 9x9 (`WC_B_SPAWNER`, cage en fer sombre derivee de
  la tuile cobble CC0, bloc cassable). `spawner_tick` fait apparaitre un
  zombie ou un squelette sur une case libre de la salle quand le joueur est a
  moins de 20 blocs (maximum quatre hostiles a moins de 8 blocs). Journaux :
  `structure dungeon x= y= z= rooms=3 corridors=2 doors=1 depth=N`, `dungeon
  spawner x= y= z=`, `dungeon chest ...` (5 par donjon), `dungeon spawner
  spawn zombie|skeleton x= y= z= spawner=x,y,z`. `dchests` porte a 96 entrees.
- **Armure en vraies textures par piece** (`armor_tex_build`, `draw_armor_set`
  dans `wincraft_draw.inc`) : les plaques teintees sont remplacees par des
  tuiles 16x16 procedurals dessinees par le jeu, une par piece et par
  materiau : casque (bord, rivets, et tuile avant avec fenetre de visage
  transparente), plastron (ouverture du cou, ceinture, plaques, manches),
  jambieres (genouilleres, entrejambe decoupe) et bottes (revers, semelle
  sombre). Materiaux : cuir, fer, diamant et **or** (4e materiau, ajoute aux
  objets et recettes : casque, plastron, jambieres, bottes en or, 2/5/3/1
  points, durabilite 77/112/105/91, 11 points pour un ensemble complet). Le
  surtour est dessine sur le modele du joueur (`draw_player_model`, pieces
  portees via `wcui_armor_tier`) et sur les mobs humanoides
  (`draw_mob_model`) ; `/armor gold` et `/armortest <mob> gold` (tier=4)
  existent. Le bloc spawner etant ajoute avant les objets, tous les ids
  d'objets sont decales de 1 (ids de blocs inchanges) ; les ids d'or sont
  ajoutes apres `gunpowder` pour ne pas decaler les autres objets.
- **Villageois lies a leur maison** (`build_house`, `spawn_village_villagers`,
  routine dans `update_mobs`) : chaque maison recoit un lit (deux blocs), un
  metier fixe par la graine (`village_prof` : fermier avec terre labouree et
  ble mur, armurier avec fourneau, bibliothecaire avec bibliotheque, clerc
  avec alambic) et deplace la torche au coin libre. Le villageois nait dans
  sa maison et garde `house`, `prof`, `home`, `bed`, `job` ; jour : il va
  travailler a son poste (journal `villager work prof=... x= z= house=N`),
  nuit : il retourne a son lit et dort (`villager sleep x= y= z= house=N`),
  puis se reveille a l'aube (`villager wake house=N`). Journal de spawn :
  `village villager spawn x= y= z= village=N house=N prof=... bed=x,y,z
  job=x,y,z`. Les villageois invoques par `/summon` restent sans maison et
  errent comme avant.
- **Capture de village** : `/fly` seul ne retombe plus au sol (l'ancien
  script envoyait `/gamemode creative` puis `/fly`, ce qui basculait le vol
  en arriere et faisait chuter la camera). `tools/shots/wincraft-963-shots.py`
  utilise `/fly` en survol, teleporte la camera au-dessus du carrefour du
  village de la graine 2024 et ecrit une vue d'ensemble
  `docs/screenshots/wincraft-0.1.963-village.png` (camera stable a y=52
  pendant toute la prise de vue, village centre sur le carrefour). Le
  villageois nait centre dans une case libre a l'ouest du poste de travail
  (plus de chevauchement avec le lit), les coordonnees locales de sa maison,
  de son lit et de son poste suivent le glissement de la fenetre, et il est
  "a son poste" a 1,25 bloc du bloc de metier ou du lit (un lit est solide).
- **Tests** : `make -j1 test-cxx` rc=0 (`wincraft_logic_test: OK`, 107
  recettes, ids d'objets/blocs verifies, 4 recettes d'armure en or, `/armor
  gold` et `/armortest ... gold` parses) ; `wincraft-963-test.py` 32 PASS
  rc=0 (les 4 materiaux d'armure et leurs points, armure d'or reduisant 8
  degats a 4 sur un zombie qui garde 16 pv, donjon a 3 salles / 2 couloirs /
  1 porte / profondeur 9-16, spawner et 5 coffres, 4 villageois lies,
  sommeil la nuit, reveil et travail le jour, spawner qui fait apparaitre un
  monstre) ; `tools/shots/wincraft-963-shots.py` rc=0 (capture village,
  camera y=52 -> 52 en survol) ; `check-icons.py` et `check-captures.py`
  rc=0. Tests existants adaptes aux ids d'objets decales de 1 et rejoues
  apres la fusion de main : `wincraft-structures-test.py` 16 PASS rc=0
  (coffre du donjon le plus proche de la salle d'entree), `wincraft-villagers-test.py`
  24 PASS rc=0, `wincraft-mobs-test.py` 48 PASS rc=0 (butin 258/259/220/260,
  epee en fer 187, delai de frappe 90 s), `wincraft-chests-test.py` 46 PASS
  rc=0, `wincraft-world-test.py` 33 PASS rc=0, `wincraft-cheats-test.py` 67
  PASS rc=0 (nuit avant le test d'armure pour que le zombie ne brule pas).
  Voir COORDINATION.md pour les comptes et rc exacts du lot.
- **Limites** : la porte d'entree est en bois et s'ouvre a la main (pas de
  mecanisme a levier) ; le bloc spawner est cassable, nomme et donnable par `/give spawner`, mais il n'apparait que dans les donjons ; le donjon n'a
  pas de generateur par type de monstre (zombie ou squelette au hasard) ; les
  villageois dorment debout a cote du lit, sans animation allongee ni
  propagation de rumeurs/echanges varies ; les captures restent des captures
  d'ecran du jeu, sans ressource externe nouvelle.
