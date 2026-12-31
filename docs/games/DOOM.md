# DOOM

DOOM tourne dans WindClone comme une application du bureau : fenêtre Windows 11,
vrai logo DOOM libre de Wikimedia Commons (wordmark « Doom – Game's logo.svg »,
auteurs id Software et Bethesda Softworks, domaine public `PD-textlogo`, marque
déposée signalée, rouge DOOM ; `resources/icons/free/doom/doom.ico` et
`doom_logo.png`) sur le bureau, dans la barre des tâches et dans le menu
Démarrer, lancement par l'icône,
par la recherche du menu Démarrer (« doom »), par la commande `doom` du
terminal ou par la boîte Exécuter.

Le moteur est **doomgeneric**, portage libre de Chocolate Doom / id Software
(GPL-2.0), versionné dans `vendor/doom/`. Les données de jeu sont **Freedoom
phase 1** (contenu libre, BSD modifiée), copiées dans
`resources/games/freedoom1.wad` (28 Mo) et donc chargées depuis l'initrd au
démarrage du jeu. Aucun fichier d'id Software n'est utilisé.

## Fichiers

| Fichier | Rôle |
| --- | --- |
| `vendor/doom/` | Sources du moteur (81 fichiers `.c`, en-têtes, `LICENSE` GPL-2.0, `README.doomgeneric.md`). Patchs WindClone : conversion des flottants en entiers pour compiler sans SSE (`g_game.c`, `m_config.c`, `v_video.c`) ; `i_wcsound.c` (mélangeur DMX vers le SB16 du noyau) ; gardes `WINDCLONE_SOUND` dans `i_sound.c`/`m_config.c` ; `wc_port.c` (télémétrie du joueur pour les tests) |
| `vendor/doom/wclib/` | Petits en-têtes libc (stdio, stdlib, string, ctype, math, errno…) qui déclarent ce que `src/kernel/ui/games/doom_libc.c` fournit |
| `src/kernel/ui/games/doom_libc.c` | Bibliothèque C minimale du moteur : `fopen`/`fread`/`fseek` sur l'initrd (lecture seule), `malloc`/`free` sur le tas du noyau (`kmalloc`), `printf` vers le journal série, `exit()` qui revient au bureau par `longjmp`, tri, chaînes |
| `src/kernel/ui/games/doom_wc.c` | Portage : `DG_Init`, `DG_DrawFrame`, `DG_SleepMs` (pauses `hlt` sur le minuteur 100 Hz), `DG_GetTicksMs`, `DG_GetKey` ; file de touches depuis les codes bruts du clavier (`keyboard_take_raw`) ; `doom_open`/`doom_frame`/`doom_draw`/`doom_close` |
| `src/kernel/include/doom.h` | API C pour le bureau |
| `src/kernel/ui/desktop/desktop.c` | Fenêtre `WIN_DOOM` (660×446), icône du bureau (348,586), dessin de la trame 640×400 étirée dans la zone client, une passe de jeu par image du bureau, fermeture par la croix (ou Échap ne ferme pas : Échap est le menu du jeu) |
| `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/shell.c`, `src/kernel/include/desktop.h` | Entrée du menu Démarrer, commande `doom`, boîte Exécuter |
| `resources/icons/free/doom/` | Icône libre du jeu : `doom.ico` (16 à 256 px) et `doom_logo.png` (256×256), le wordmark DOOM de Wikimedia Commons (https://commons.wikimedia.org/wiki/File:Doom_%E2%80%93_Game%E2%80%99s_logo.svg, auteurs id Software et Bethesda Softworks, domaine public `PD-textlogo`, `LICENSE-PUBLIC-DOMAIN.txt`, `SOURCES.md`), source `sources/doom_logo.svg` en rouge `#E03A3E`, convertie par `tools/assets/mkfreeicons.py` |
| `tools/assets/mkicons.py` | Tableau noyau de `WC_ICON_DOOM_APP` à partir de `resources/icons/free/doom/doom.ico` (plus de glyphe de remplacement) |
| `tools/tests/doom-test.py` | Test de bout en bout dans QEMU |

## Comment le moteur est construit

Les objets `build/doom_*.o` sont compilés depuis `vendor/doom/*.c` avec les
règles du noyau (sans SSE, `-mcmodel=kernel`, `-mno-red-zone`, sans pile
d'exécution) mais sans `-Werror`, avec `-nostdinc -Ivendor/doom/wclib` et
l'en-tête du compilateur. `build/doom_libc.o` et `build/doom_wc.o` suivent les
règles normales du noyau (`CFLAGS` avec `-Werror`). Le lien ajoute `-lgcc`.
Le son est compilé : `DOOM_CFLAGS` définit `-DFEATURE_SOUND -DWINDCLONE_SOUND`,
le module `DG_sound_module` de `vendor/doom/i_wcsound.c` remplace le module SDL
(voir « Son »).

## Commandes

| Touche | Action |
| --- | --- |
| Flèches | Avancer, reculer, tourner |
| Ctrl | Tirer (et confirmer dans les menus) |
| Espace | Ouvrir / utiliser (portes, interrupteurs) |
| Maj | Courir |
| Échap | Menu du jeu (pause) |
| Entrée, Échap, flèches | Menus : New Game, Options, choisir l'épisode |
| Croix de la fenêtre | Fermer DOOM et revenir au bureau |

## Boucle de jeu

Le bureau appelle `doom_frame()` une fois par image lorsqu'une fenêtre DOOM est
ouverte. `doomgeneric_Tick()` exécute les ticks de jeu dus (35 par seconde,
horloge `timer_ticks()`) puis dessine dans `DG_ScreenBuffer` (640×400,
RGBA8888) ; `doom_draw()` étire cette trame dans la fenêtre. Le clavier passe
par un anneau de codes bruts (make/break, touches étendues E0) rempli par
`keyboard.c` dans l'IRQ1 : aucune touche n'est perdue même à 17 images par
seconde. `exit()` (I_Quit / I_Error) fait un `longjmp` vers `doom_frame()` et
le bureau ferme la fenêtre.

## Souris relative et plein écran (0.1.590)

Quand la fenêtre DOOM a le focus, le bureau appelle `mouse_capture(1)` et
recentre le pointeur au centre de l'écran (`mouse_warp(W/2, H/2)`) à chaque
image. Le pilote PS/2 (`src/modules/mouse.c`) accumule les deltas relatifs
(`mouse_take_delta`) ; `doom_wc.c` les transmet au moteur par `DG_GetMouse`
(`ev_mouse` dans `vendor/doom/i_input.c` : `data1` boutons bit0 gauche,
bit1 droit, bit2 milieu, `data2` dx, `data3` -dy). Le journal série note
`wm: doom mouse capture on`, `wm: doom mouse recenter x=512 y=384`,
`doom: mouse dx=N dy=N btn=N`, `mouse: relative capture on/off`.

Alt+Entrée (ou F11) bascule la fenêtre DOOM en plein écran simulé (rect
0,0 écran entier, taskbar masquée) ; un second appui restaure le rect exact.
Quand le focus quitte DOOM (Alt+Tab, réduction, fermeture), `doom_focus_lost`
envoie les keyups des touches tenues, vide l'anneau de codes bruts et la file
souris, relâche les boutons et la capture (`doom: focus lost`,
`wm: game focus lost`, `wm: doom mouse capture off`), et la fenêtre sort du
plein écran (`wm: fullscreen off`, `wm: game fullscreen off`).

## Sauvegarde disque (0.1.592)

Les écritures et relectures de fichiers DOOM passent par le VFS persistant
(`doom_libc.c`) : `.default.cfg` → `/Doom/.default.cfg`, `.doomgenericdoom.cfg`
→ `/Doom/.doomgenericdoom.cfg`, `.savegame/doomsavN.dsg` →
`/Doom/.savegame/doomsavN.dsg`. `fopen("w"/"wb")` crée/écrase sur le VFS,
`fprintf`/`fwrite` écrivent réellement, `fclose` appelle `disk_save()` ; les
lectures retrouvent ces fichiers via le VFS après le WAD de l'initrd.
`remove`/`rename` sont mappés (`vfs_remove`, `vfs_rename`). La configuration
est écrite à la sortie propre par le menu Quitter et à la fermeture de la
fenêtre ; elle est relue au lancement suivant (`M_LoadDefaults`). Les variables
flottantes de config gardent leur valeur compilée (pas de SSE dans le noyau).
Journal : `doom: saved /Doom/... bytes=N`, `doom: renamed ...`,
`doom: vfs read /Doom/... bytes=N`. Test : `tools/tests/games-save-test.py`
(sauvegarde du slot 0, config, redémarrage sur le même disque, relecture de la
config et du slot 0). Capture : `captures/doom-lot4.png`.

## Son (0.1.774)

Le jeu n'est plus silencieux. Les effets DMX livrés dans le WAD de Freedoom
(format 3 : PCM 8 bits non signé, mono, 11025 Hz) sont décodés et mélangés
par `vendor/doom/i_wcsound.c` :

- `DG_sound_module` implémente l'interface `sound_module_t` du moteur
  (`Init`, `Shutdown`, `GetSfxLumpNum`, `Update`, `UpdateSoundParams`,
  `StartSound`, `StopSound`, `SoundIsPlaying`, `CacheSounds`). Le nom du son
  `xxx` devient le lump `dsxxx` (`W_CheckNumForName`), l'en-tête DMX de 8
  octets est lu (format, taux, longueur).
- 8 voix simultanées (les canaux de `s_sound.c`, qui calcule le volume et
  l'éloignement) ; chaque voix avance à pas fixe 16.16 vers 11025 Hz (taux
  lu dans l'en-tête), la sommation est bornée puis convertie en 16 bits.
- `doom_sound_tick()` est appelé par `DG_DrawFrame` : il génère les échantillons
dus à l'horloge `DG_GetTicksMs()` (250 ms maximum après un arrêt) et les
ajoute à la file continue du noyau, `audio_play_pcm16_append` (SB16, DMA,
8 bits mono), que `audio_pump()` vide depuis la boucle d'inactivité. Le flux
est coupé à la fermeture (`doom_sound_stop` dans `doom_close`).
- Sans carte son (`audio_present()` = 0), le mélangeur reste actif mais
  n'envoie rien.
- Journal : `doom: sound init 8 voices 11025 hz dmx` (suivi de ` (no sb16)`
  sans carte), `doom: sfx <nom>` une fois par effet distinct (par exemple
  `pistol (shot)`, `popain`, `posact`, `bgsit1`, `swtchn`, `itemup`), et les
  lignes du pilote `audio: pcm stream start 1024 samples at 11025 Hz`.
- La musique (MUS/OPL) n'est pas rendue : `DG_music_module` est un module
  muet (mêmes points d'entrée, sans effet) pour que `S_ChangeMusic` continue
  de fonctionner sans appareil musique. Les sons sont libres (Freedoom, BSD).

Test : `doom-test.py` lance QEMU avec `-device sb16` et vérifie
`doom: sound init`, `audio: pcm stream start`, `doom: sfx pistol (shot)` après
les tirs au Ctrl, et au moins 3 effets distincts sur la session (22 relevés :
tirs, morts et agonies des monstres, interrupteurs, ramassages).

## Tests

```sh
. ~/os-tools/env.sh && make -j4
python3 tools/tests/doom-test.py windclone.iso     # test E2E QEMU (~3 min)
python3 tools/tests/games-save-test.py windclone.iso # sauvegarde + redémarrage (~3 min)
python3 tools/tests/gameinput-test.py windclone.iso # souris, fullscreen, focus (~2 min)
```

Le test ouvre DOOM depuis l'icône du bureau, vérifie le chargement du WAD et
les images, traverse les écrans titre → démo d'attraction → menu → New Game →
compétence jusqu'à E1M1 : Freedoom joue sa démo d'attraction (`doom: state 3`
puis `doom: level 1 6`) derrière le titre, la première Entrée en sort et les
suivantes avancent dans les menus ; le test boucle jusqu'à voir
`doom: level 1 1` (au lieu de compter trois Entrées fixes, ce qui échouait
quand la démo était déjà lancée). Puis il marche avec la flèche haut (la vue change), tourne, tire,
utilise, ouvre le menu avec Échap, ferme par Alt+F4 (la souris est capturée par
le jeu, la croix de la barre de titre est donc inatteignable, comme sous
Windows), puis relance DOOM par la recherche du menu Démarrer. Captures : `/tmp/wc-b8-doom1..13.ppm` ; journal :
`/tmp/wc-b8-doom.log`. Lignes utiles : `doom: opened`, `doom: started`, `doom:
frames N`, `doom: state`, `doom: level 1 1`, `doom: key <code>`, `doom: closed`,
`doom: sound init`, `doom: sfx <nom>`, `audio: pcm stream start`.

## Licence

Moteur : GPL-2.0 (`vendor/doom/LICENSE`). Données : Freedoom, BSD modifiée.
Portage WindClone : MIT. Icône d'application : logo DOOM de Wikimedia Commons
(domaine public `PD-textlogo`, marque déposée id Software / Bethesda Softworks,
`resources/icons/free/doom/LICENSE-PUBLIC-DOMAIN.txt`).
Voir `docs/CREDITS.md`.

## Remise au vert du test (lot 0.1.637, issue #77)

Deux attentes de `tools/tests/doom-test.py` étaient obsolètes : le niveau E1M1
démarre à la troisième Entrée (et non à la quatrième), et la fenêtre se ferme
par `Alt+F4` quand DOOM tient la capture souris (le clic sur la croix ne peut
pas l'atteindre). Le test vérifie maintenant aussi `doom: closed`,
`wm: doom mouse capture off` et `wm: window closed` après `Alt+F4`.
Résultat réel sur l'ISO 0.1.620 : `DOOM TEST OK` ; `games-test.py`,
`games-save-test.py`, `test-pe.py` et `gameinput-test.py` verts sur la même
ISO. Capture : `captures/doom-lot3.png` (écran E1M1).

## Musique (0.1.778)

La musique joue sous DOOM. Les lumps de musique du WAD de Freedoom
(`d_introa`, `d_e1m1`, `d_e1m6`, ...) sont des **fichiers MIDI standard**
(format 1 : une piste « chef d'orchestre » avec le tempo, puis une piste par
canal, 96 ticks par noire) — pas des MORPH/MUS d'origine, que ce WAD
n'utilise pas. `vendor/doom/i_wcsound.c` contient maintenant le module
`DG_music_module` complet :

- `WC_RegisterSong` lit l'en-tête `MThd` (division en grand-boutiste), parcourt
  les blocs `MTrk` et garde jusqu'à 16 pistes ; `WC_PlaySong(handle, looping)`
  remet toutes les pistes au début et les joue en parallèle dans l'ordre des
  temps (suivi par piste, « running status », delta en VLQ).
- Événements lus : note on/off, changement de programme (0..127 → 4 formes
  d'onde : carré, impulsion 25 %, triangle, dent de scie, `programme >> 1 &
  3`), contrôleur 7 (volume du canal), méta 0x51 (tempo), fin de piste 0x2F ;
  le canal 10 (percussions, index 9) est ignoré ; pitch bend, pression et
  sysex sont sautés. Un morceau en boucle (`looping`) repart du début, comme
  la musique de niveaux de DOOM.
- Synthèse : un oscillateur par canal MIDI (accumulateur de phase 32 bits,
  table de demi-tons, note 60 = Doom 4), enveloppe de décroissance et
  relâchement court, volume `SetMusicVolume` (0..127) ; le résultat est
  mélangé aux effets DMX dans le même flux 11025 Hz mono vers le SB16
  (`doom_sound_tick`). Aucun OPL n'est émulé : le timbre est un son
  d'oscillateur simple.
- Journal : `doom: music init midi synth 11025 hz`, `doom: music <nom>`
  (`s_sound.c`, `S_ChangeMusic` : `introa`, `e1m1`, `e1m6`, ...),
  `doom: music start midi synth` (à chaque `I_PlaySong`).
- `tools/tests/doom-test.py` vérifie `doom: music init midi synth 11025 hz`,
  la musique du titre (`doom: music <nom>`), `doom: music start midi synth`
  et `doom: music e1m1` au démarrage du niveau.

Résultat sur l'ISO 0.1.778 : `DOOM TEST OK`, 23 effets distincts, musique du
titre et d'E1M1 lancées. Ce qui reste : timbre synthé simple (pas de FM OPL),
percussions ignorées, pas de pitch bend ni de changement de volume par note.

## Armes, munitions, dégâts et retour au menu (0.1.783)

Le moteur doomgeneric joue déjà tout le jeu ; ce lot rend une partie complète
vérifiable par le test de bout en bout, sans modifier le gameplay :

- `vendor/doom/wc_port.c` (nouveau) expose `wc_doom_report()`, appelée à
  chaque trame par `DG_DrawFrame` (`src/kernel/ui/games/doom_wc.c`). Elle lit
  l'état réel du joueur (`player_t`, `players[0].weaponready`, `gamestate`,
  `gameepisode`, `gamemap`) et journalise seulement les changements :
  - `doom: player health=.. armor=.. weapons=0x.. ready=..` au démarrage ;
  - `doom: ammo bullets=.. shells=.. rockets=.. cells=..` ;
  - `doom: hurt A -> B` (dégâts, `player->health` baisse sans mort),
    `doom: health A -> B`, `doom: armor A -> B` (verts/blancs) ;
  - `doom: weapons 0x.. -> 0x..`, `doom: weapon ready A -> B` (changement
    d'arme, 1 pistolet, 2 fusil à pompe, 3 fusil à canon scié, ...) ;
  - `doom: intermission episode=E map=M` (écran de fin de niveau),
    `doom: back to menu` (retour de `GS_LEVEL`/`GS_INTERMISSION` à
    `GS_DEMOSCREEN`).
- `tools/tests/doom-test.py` ajoute :
  - `IDKFA` tapé touche par touche → munitions pleines (`bullets=200
    shells=50 rockets=50 cells=300`), toutes les armes (`0x1ff`), armure ;
  - touche `3` → le fusil à pompe est levé (`weapon ready -> 2`), Ctrl →
    `doom: ammo bullets=200 shells=49` (un vrai obus dépensé ; le journal
    `doom: sfx <nom>` n'est écrit qu'à la première lecture d'un son par
    démarrage, `shotgn` peut déjà avoir été journalisé par un monstre) ;
    touche `2` → retour au pistolet (`ready -> 1`) ;
  - `idclev12` → E1M2 (`doom: level 1 2`, `doom: music e1m2`, capture
    `/tmp/wc-b8-doom-e1m2.ppm`) ; marche 2,5 s puis attend qu'un monstre
    blesse le joueur (`doom: hurt A -> B`, jusqu'à 18 s) ;
  - Échap, Bas, Entrée (Options), Entrée (End Game), `y` → `doom: back to
    menu`, `doom: state 3`, musique du titre relancée ; captures
    `/tmp/wc-b8-doom-endgame.ppm` et `/tmp/wc-b8-doom-title-again.ppm` ;
  - le passage E1M2 -> E1M3 est testé depuis 0.1.796 (voir ci-dessous).

Pour lancer : `python3 tools/tests/doom-test.py windclone.iso` (~4 min).
Résultat sur l'ISO 0.1.783 : `DOOM TEST OK`, 0 FAIL.

Crédit : la musique est constituée des pistes MIDI livrées dans
`resources/games/freedoom1.wad` par le **projet Freedoom** (licence BSD
modifiée, voir `docs/CREDITS.md` et `resources/games/FREEDOOM-LICENSE.md`).

## Fin de niveau E1M2 -> E1M3 (lot 0.1.796)

Le moteur (`vendor/doom/g_game.c`) suivait déjà le chemin normal de fin de
niveau : `G_ExitLevel()` -> `ga_completed` -> `G_DoCompleted()` (état
`GS_INTERMISSION`, `wminfo.next = gamemap`) -> `WI_Start()` -> `WI_End()` ->
`G_WorldDone()` -> `G_DoWorldDone()` (`gamemap = wminfo.next + 1`,
`G_DoLoadLevel()`). Ce chemin n'était jamais exercé par le test.

- **Télémétrie** (`vendor/doom/wc_port.c`) : à l'entrée en intermission,
  `doom: intermission episode=E map=M next=N` (N = carte suivante, 0 après
  E1M8) ; au retour en `GS_LEVEL` depuis l'intermission ou l'écran titre,
  `doom: level start episode=E map=M`. Les lignes existantes
  `doom: level E M` et `doom: state N` restent inchangées.
- **Crochet de test F9** (`doom_wc.c`) : dans un niveau (`gamestate == 0`),
  la touche F9 n'est plus envoyée au moteur ; elle appelle
  `wc_doom_debug_exit()` (`wc_port.c`) qui journalise
  `doom: debug exit episode=E map=M` puis appelle `G_ExitLevel()`, exactement
  comme l'interrupteur de sortie d'E1M2. Hors d'un niveau, F9 garde son rôle
  de menu (chargement rapide).
- **Test** (`tools/tests/doom-test.py`) : après l'arrivée en E1M2 par
  `idclev12`, F9 -> `doom: debug exit episode=1 map=2`, puis
  `doom: intermission episode=1 map=2 next=3` (capture
  `/tmp/wc-b8-doom-intermission.ppm`), touche Espace/Entrée pour accélérer
  l'écran, puis `doom: level start episode=1 map=3`, `doom: level 1 3` et
  `doom: music e1m3` (capture `/tmp/wc-b8-doom-e1m3.ppm`). Le reste du test
  (menu, End Game, retour au titre, fermeture, menu Démarrer) tourne ensuite
  dans E1M3. Résultat sur l'ISO 0.1.796 : **DOOM TEST OK**, 40 PASS / 0 FAIL
  (`/tmp/doom-792.out`), capture de l'arrivée en E1M3
  `docs/screenshots/doom-e1m3.png`.
- **Limite** : le test n'atteint pas l'interrupteur d'E1M2 en marchant ;
  F9 entre par la même fonction moteur que l'interrupteur, mais le chemin
  physique porte -> ligne de sortie n'est pas joué par le test.

## Interrupteur de sortie E1M2 joue en marche (lot 0.1.798)

Le crochet F9 n'est plus utilise par le test : l'ecran de fin de niveau est
maintenant atteint en marchant jusqu'a l'interrupteur reel de la carte.

- **Telemetrie** (`vendor/doom/wc_port.c`) : `doom: pos x y angle` a chaque
  image rendue (position et cap du joueur), `doom: keys 0x.. -> 0x..`
  (cartes/skulls), `doom: cheats 0x.. -> 0x..` (drapeaux de triche, deja
  presents pour IDKFA/IDDQD). Rien ne change dans les regles du moteur.
- **Carte lue par le test** (`tools/tests/_doom_map.py`) : lit
  `resources/games/freedoom1.wad`, trouve la ligne de sortie (special 11 S1
  Exit level ou 52 W1 Exit level), calcule le point ou le joueur doit se
  tenir (40 unites devant la face avant, portee de la touche utiliser : 64)
  et le cap a prendre. Pour E1M2 : linedef 737, tenue en (1840, 1208), cap
  90 (mur a y = 1248). Sans ligne de sortie, le test echoue.
- **Chemin** : le vrai parcours d'E1M2 exige trois cartes (bleue, rouge,
  jaune), des portes a cle, des ascenseurs et un teleporteur ; le harnais
  guide donc le joueur avec de vraies fleches (tourner, avancer, Maj pour
  courir) depuis son point courant jusqu'a l'alcove de sortie en noclip
  (`idspispopd`, triche standard de Doom 1, en plus de `iddqd`). Arrive, il
  reste en noclip (Doom applique la poussee des degats avant son test de
  mode dieu : un monstre proche pourrait sinon le repousser hors de
  l'alcove), s'oriente vers le mur et appuie sur Espace : c'est la ligne 737
  elle-meme (special 11) qui declenche `G_ExitLevel()` dans le moteur, sans
  aucun appel direct (`P_UseLines` ne teste pas le noclip). Si
  l'interrupteur disparait ou ne se declenche pas, le test echoue.
- **Ecran de fin de niveau** : l'intermission du moteur (Freedoom
  « COMMUNICATIONS CENTER — FINISHED », tueurs/objets/secrets/temps) est
  maintenant capturee apres la transition :
  `docs/screenshots/doom-intermission.png`. Espace l'accelere, puis E1M3 se
  charge (`doom: level start episode=1 map=3`, `doom: level 1 3`,
  `doom: music e1m3`).
- **Resultat** (ISO 0.1.798) : `DOOM TEST OK`, **43 PASS, 0 FAIL**
  (`/tmp/doom-797.log`), dont `IDDQD` (0x2), `IDSPISPOPD` (noclip, 0x1),
  `the player walked to the E1M2 exit switch alcove`, `Space on the E1M2
  exit switch starts the intermission`, `the intermission loads E1M3`.
- **Limite** : le trajet complet sans noclip (cartes, ascenseurs,
  teleporteur) n'est pas scripte ; le hook F9 reste dans le moteur comme
  outil de debogage manuel et n'est plus appele par le test.

## Lot jeux 0.1.802 : souris dans les menus, sauvegarde rapide, campagne E1M3 -> E1M4 -> E1M5

- **Souris dans les menus et les options** (`src/kernel/ui/games/doom_wc.c`) :
  hors d'un niveau (`menuactive` ou `gamestate != GS_LEVEL`) la souris relative
  ne va plus au moteur mais pilote les memes touches que le clavier : 14 px de
  mouvement = une ligne (haut/bas) ou une valeur d'option (gauche/droite), le
  bouton gauche confirme (`Entree`), le bouton droit revient en arriere
  (`Retour arriere`, le `key_menu_back` de Doom : Options -> menu pause). Le
  moteur (`vendor/doom`) n'est pas modifie. Journaux : `doom: menu mouse
  down|up|left|right|select|back`. Dans un niveau, la souris relative reste la
  visee (`doom: mouse dx= dy= btn=`).
- **F9 rendu au moteur** : le crochet de test F9 qui appelait `G_ExitLevel()`
  (`wc_doom_debug_exit`, `vendor/doom/wc_port.c`) est supprime ; F9 est de
  nouveau le chargement rapide de Doom (`M_QuickLoad`), et le test n'utilisait
  deja plus ce crochet depuis 0.1.798. La file de touches du port passe de 32
  a 128 entrees (`KEYQ_N`), pour ne pas perdre de touches quand l'hote est
  lent.
- **Sauvegarde de partie testee** : dans E1M3, F6 (sauvegarde rapide) -> liste
  des emplacements -> Entree -> un caractere -> Entree : le moteur ecrit
  `temp.dsg` puis le renomme en `/Doom/.savegame/doomsav0.dsg` (journal
  `doom: saved /Doom/.savegame/temp.dsg bytes=...` puis `doom: renamed ... ->
  /Doom/.savegame/doomsav0.dsg`). F9 -> confirmation -> `y` : le moteur relit
  le fichier (`doom: vfs read /Doom/.savegame/doomsav0.dsg bytes=...) et le
  joueur reprend a la position sauvegardee. F2 et F3 sont des raccourcis
  globaux du bureau (renommer, recherche) ; ce sont donc F6/F9, les touches de
  sauvegarde rapide de Doom, qui servent ici.
- **Campagne apres E1M3** : le harnais marche (noclip `idspispopd` + fleches
  reelles) jusqu'aux interrupteurs reels de E1M3 puis de E1M4, lus dans le WAD
  par `tools/tests/_doom_map.py` (E1M3 : ligne 1367, E1M4 : ligne 1996),
  quitte le noclip, vise le mur et appuie sur Espace. Chaque intermission
  charge la carte suivante : E1M3 -> E1M4 -> E1M5, avec musique propre
  (`doom: music e1m4`, `e1m5`). Captures : `docs/screenshots/doom-e1m4.png`
  (E1M4 apres l'intermission de E1M3) et `docs/screenshots/doom-options-souris.png`
  (ecran Options de Doom ouvert par un clic gauche de la souris dans le menu
  pause).
- **Sons et musique** : deja ceux de Freedoom (WAD phase 1, BSD modifiee,
  musique MIDI et effets DMX synthetises et credites dans `docs/CREDITS.md`),
  rien de nouveau.
- **Etat des essais sur l'ISO 0.1.802** : `tools/tests/doom-test.py` couvre
  maintenant ces points (59 PASS observes sur le deroulement complet, 0 echec
  fonctionnel ; les derniers echecs vus portaient sur deux attentes du harnais
  elles-memes, corrigees : l'ecran de titre cede vite la place a la demo
  d'attraction, et la marge de portee de l'interrupteur). Le pilotage par
  fleches en noclip reste sensible a la vitesse de l'hote : selon les
  executions, une etape de marche peut echouer et faire echouer le test.
