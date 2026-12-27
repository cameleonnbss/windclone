# WinCraft

WinCraft est un jeu de survie voxel 3D, écrit pour WindClone. C'est une
application du bureau comme une autre : fenêtre Windows 11, icône libre
Win11-icon-theme (manette, GPL-3.0, `resources/icons/free/win11-theme/wincraft.ico`),
lancement par l'icône du bureau, par le menu Démarrer (recherche « wincraft »)
ou par la commande `wincraft` du terminal, plein écran avec F11.

## Architecture

| Fichier | Langage | Rôle |
| --- | --- | --- |
| `src/kernel/ui/games/wincraft.c` | C | Cœur : monde voxel, génération par graine, chargement des textures 16×16 du pack Rosources (`wctex_data.h`), joueur, collisions, mobs, sons PCM (`sfx_synth`, `sfx`), sauvegarde, API pour le bureau |
| `src/kernel/ui/games/wctex_data.h` | C généré | Tableaux des textures 16×16 (56 tuiles, eau, lave, torche, 7 objets), sortis par `tools/assets/mkwctex.py` depuis `resources/games/wincraft/textures/` |
| `src/kernel/ui/games/wincraft_draw.inc` | C (inclus par `wincraft.c`) | Rendu 3D : rasterizer de voxels en perspective (Q16.16), listes de faces par chunk de 8×8, z-buffer 1/z, éclairage par face, brouillard, torches en billboard 3D (`draw_torch`), passe transparente triée pour l'eau et la lave, portes en quad (`draw_door`), ciel dégradé, soleil, lune, nuages, panorama du titre |
| `src/kernel/ui/games/wincraft_ui.cpp` | C++17 sans exception | Écrans à l'échelle interface 2 (1 pixel d'interface = 2 pixels d'écran) : titre (panorama, logo en pierre, splash jaune incliné, boutons 400×40 à face grise texturée), options, pause, mort, inventaire (panneau 352×332, grille 3×9 puis barre rapide, panneau de recettes 294 px), établi, coffre, four, HUD (10 cœurs et 10 cuisses de poulet 18×18, barre rapide 364×44 à 9 cases de 40 px, croix 18 px) |
| `src/kernel/ui/games/wcfont.c`, `src/kernel/include/wcfont.h` | C (généré) | Police pixel de l'interface : 193 glyphes 8 px en 1 bit par pixel, avance entière, générés par `tools/assets/mkwcfont.py` depuis `resources/fonts/Minecraft.otf` (Idrees Hassan, rendition libre de la police de Minecraft, SIL OFL 1.1, voir `CREDITS.md`) |
| `tools/assets/mkwcfont.py` | Python (PIL) | Rastérise `resources/fonts/Minecraft.otf` à 8 px sans anticrénelage (mode 1 bit) et écrit `src/kernel/ui/games/wcfont.c/.h` |
| `src/kernel/include/wincraft_logic.hpp` | C++17 en-tête | Règles pures testées sur l'hôte : inventaire, recettes, coffre, options |
| `src/kernel/include/wincraft_items.h` | C | Identifiants des blocs (48 blocs plus l'air : 4 moitiés de porte, 4 torches murales), des 7 objets (56 identifiants au total), des écrans et des actions |
| `src/kernel/include/wincraft_biomes.h` | C | Étape 13 : climat et biomes (6 biomes : océan, plage, plaines, forêt, désert, neige) et densités de végétation, partagés jeu / test hôte |
| `src/kernel/include/wincraft_caves.h` | C | Étape 14 : règles pures des grottes (cavernes + tunnels, plafond fermé, lave sous Y ≤ 7), minerais par profondeur (charbon Y ≤ 36, fer Y ≤ 24, redstone Y ≤ 16, or Y ≤ 13, diamant Y ≤ 8) et niveau d'émission des sources de lumière, partagées jeu / test hôte |
| `tests/cxx/wincraft_caves_test.cpp` | C++ | Test hôte des grottes, minerais et lumière (77 vérifications) |
| `tests/cxx/wincraft_biomes_test.cpp` | C++ | Test hôte des biomes (seuils de climat, règles de rivage, table des biomes, balayage complet) |
| `src/kernel/include/wincraft.h` | C | Interface entre `desktop.c` et WinCraft |
| `tests/cxx/wincraft_logic_test.cpp` | C++ | Test hôte de la logique (recettes, inventaire, coffre) |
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
texturé (sinon l'icône de l'objet).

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
  rangée de 9 cases de barre rapide, comme dans le jeu ; le panneau
  « Fabrication » (294×332) à côté liste les recettes 2×2 ;
- établi, coffre, four : mêmes panneaux et mêmes cases 36×36 (icône 32×32) ;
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
- 48 blocs (dont la lave des grottes, les 4 moitiés de porte et les 4 torches murales), 47 tuiles 16×16 par face (haut, côté, bas) générées au démarrage.
- Ciel en dégradé, soleil, lune, étoiles, nuages qui défilent, brouillard, cycle jour/nuit de 240 s.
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
  le jour hors de portée.
- Sauvegarde : `/Users/user/WinCraft/world.wcd` (monde, joueur, inventaire,
  coffre, blocs modifiés) et `/Users/user/WinCraft/options.ini` (distance de
  rendu, son, sensibilité, champ de vision).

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

Ne restent dessinés par programme que les cadres et fonds de l'interface
(barre rapide, inventaire, établi, coffre, four, barre de cuisson et flèche,
boutons des menus), le réticule, le texte (glyphes de Minecraft-Font assemblés
en pixels) et les effets (flash de dégât, survol des boutons).

## Sons

Depuis 0.1.621, les bruitages sont de vrais enregistrements libres **CC0 1.0**
pris sur OpenGameArt (auteurs rubberduck et wolfgang, voir `CREDITS.md` et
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
monde (vérifie la carte des biomes : au moins 4 biomes non vides, les grottes, les 5 minerais, les essences d'arbres et le HUD biome), casse (en maintenant le clic gauche) et pose un bloc, fabrique planches, bâtons, torches et table,
ouvre la table (recettes 3×3), place un coffre et y dépose un objet (sons
`sfx chest_open` / `sfx chest_close` vérifiés), fabrique
un four, y fait fondre du fer, de l'or, du sable et de la pierre, fabrique une
porte (rangée 11 de l'établi), la pose (clic droit), l'ouvre et la referme
(`wincraft: door opened` / `door closed`, `sfx door_open` / `sfx door_close`),
pose une torche (lumière 14 journalisée), vérifie les sons de pas
(`sfx step_*`) et de casse, sauvegarde
et recharge le monde (mêmes blocs, inventaire, coffre et four vérifiés), passe en plein écran, attend la nuit et les mobs (et
leurs sons, plus `sfx hurt` si le joueur est touché), quitte,
puis relance WinCraft depuis la recherche du menu Démarrer. Les captures sont
écrites dans `/tmp/wc-b8-*.ppm` ; celles du dépôt sont dans `captures/wincraft-*.png`.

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

Code et contenus WinCraft : MIT. Voir `CREDITS.md`. Aucun fichier de Mojang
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
`CREDITS.md`.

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
maintenant des images libres créditées ci-dessus. Ne restent dessinés par
programme que les cadres et fonds de l'interface (barre rapide, inventaire,
établi, coffre, four, barre de cuisson et flèche, boutons des menus), le
réticule, le texte (glyphes de Minecraft-Font assemblés en pixels) et les
effets (flash de dégât, survol des boutons).
