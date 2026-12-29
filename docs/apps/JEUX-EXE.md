# Exemples .exe de la zone jeux/.exe (SEH et deroulement de pile)

Ce document decrit les programmes PE32+ d'exemple construits par `make pe-examples`
et installes dans `/apps` par `tools/build/mkinitrd.sh`. Ils servent de preuves
reelles pour le chargeur PE et le runtime Win32 (`docs/system/WIN32.md`).

## Programmes SEH

| Programme | Fichiers | Ce qu'il prouve | Scenario |
| --- | --- | --- | --- |
| `HelloSeh.exe` | `tests/pe/hello_seh.S`, `tests/pe/hello_seh.c` | Filtre vectorise, `__try`/`__except` (division par zero, acces invalide), `RaiseException(0xE0001234, 0, 2, args)`, filtre non gere, retrait du filtre | `tests/test-pe-seh.py` section 1, `captures/pe-seh-01.png` |
| `HelloSehCrash.exe` | meme source, `-DSEH_CRASH` | Un filtre non gere qui refuse : fin propre `pe: exception unhandled`, puis `perun /apps/HelloConsole.exe` rend 7 (machine vivante) | `tests/test-pe-seh.py` section 2 |
| `HelloUnwind.exe` | `tests/pe/hello_unwind.S`, `tests/pe/hello_unwind.c` | `__try`/`__finally` normal et exceptionnel (finally imbrique avant `__except`), `RtlUnwind` (2 trames), `RtlUnwindEx` (3 trames), `CONTINUE_EXECUTION` depuis un filtre (reprise sur le `div` fautif, 100/7 = 14), `RtlUnwindEx` lance **depuis le filtre** (0.1.716 : `__finally` `RUIN`/`RUMID` une seule fois, CONTEXT `RIP`/`RSP`/`RAX` verifie, `RDX` remplace, reprise a `ru_resume`, retour `0x999`) | `tests/test-pe-seh.py` section 3, `captures/pe-unwind-01.png` |
| `HelloPropagate.exe` | `tests/pe/hello_propagate.S`, `tests/pe/hello_propagate.c` | Faute dans une fonction sans `__except` chercule dans les trames appelantes via `.pdata`/`.xdata`, `CONTINUE_SEARCH` propage, `__finally` des trames traversees dans l'ordre (`inner`, `mid`, `outer`), `__except` de l'appelant execute avec le CONTEXT de la faute (retour `0x777`) | `tests/test-pe-seh.py` section 4, `captures/pe-prop-01.png` |
| `HelloInput.exe` | `tests/pe/hello_input.c` | `DirectInput8Create`, `CreateDevice` clavier + souris, `GetDeviceState` (touche W, mouvement, bouton, molette), `GetDeviceData` (axes + transitions de boutons), `timeGetTime`/`GetTickCount64` au milliseconde | `tests/test-pe-seh.py` section 5, `captures/pe-input-01.png` |
| `HelloPad.exe` | `tests/pe/hello_pad.c` | `EnumDevices` avec callback de test (DIDEVICEINSTANCEA 560 octets, `DI8DEVTYPE_GAMEPAD`, `GUID_Joystick`, noms UTF-16), `CreateDevice(GUID_Joystick)`, `GetCapabilities` (6 axes, 12 boutons, 1 POV), `Acquire`, `GetDeviceState` (`DIJOYSTATE` 80 octets : axes, boutons et `rgdwPOV[0]`) alimente par de vrais rapports d'entree USB HID via le pilote noyau UHCI/HID et la manette virtuelle `tests/usb_gamepad.py` (QEMU `usb-redir`, `reconnect=1`) ; debranchement (`pad_srv.drop()`, `DIERR_INPUTLOST`, `usb: disconnect port 1`) puis rebranchement (re-enumeration noyau, `win32: dinput gamepad back`, rapport 3) ; sans force feedback | `tests/test-pe-seh.py` section 6, `captures/pe-pad-01.png` |
| `DoomWad.exe` | `tests/pe/doomwad.c` | Petit moteur maison jouable : lit `/games/freedoom1.wad` (Freedoom1, 28 795 076 octets, 3163 lumps) avec `CreateFileA`/`ReadFile`, construit E1M1 (1196 sommets, 1175 linedefs, 1829 sidedefs, 182 secteurs), textures de murs 64x64 reelles composees depuis `TEXTURE1`/`PNAMES`/patches (77 textures reelles, 2 de repli), raycaste 320x200 dans une fenetre GDI 480x300 (`StretchDIBits`, `TextOutA`) avec HUD GDI `HEALTH`/`AMMO`, se deplace a W/S/A/D + fleches gauche/droite et a la souris via DirectInput8, tir au clic gauche (1 munition), F12 quitte | `tests/test-pe-seh.py` section 7, `captures/pe-doom-01.png`, `captures/pe-doom-02.png` |
| `Tetris.exe` | `tests/pe/tetris.c` | Tetris jouable 10x20 en fenetre GDI 300x440 : 7 tetrominoes, rotation avec coin-kick, gravite 600 ms, chute douce (Bas), chute dure (Espace), lignes et score, suite deterministe (graine 12345, premiere piece `I x=3 y=0`), clavier DirectInput8 : fleches gauche/droite, haut = rotation, bas = chute douce, Espace = chute dure, R = nouvelle partie, F12 quitte | `tests/test-pe-seh.py` section 8, `captures/pe-tetris-01.png` |
| `Solitaire.exe` | `tests/pe/solitaire.c` | Klondike jouable en fenetre GDI 512x298 (repertoire 7 colonnes, pioche, defausse, 4 fondations) : souris (pointeur virtuel dans la fenetre, clic = selection puis clic = destination, clic sur la pioche = piocher) et clavier (Gauche/Droite = curseur de pile, Entree = agir, D = piocher, N = nouvelle donne, F12 quitte) ; score sauvegarde dans `/tmp/solitaire.hsc` (8 meilleurs scores, relus au demarrage) | `tests/test-pe-seh.py` section 9, `captures/pe-sol-01.png`, `captures/pe-sol-02.png` |

Commande : `make test-pe-seh` (ou `python3 tests/test-pe-seh.py windclone.iso`).

## HelloUnwind.exe en detail (lot 0.1.702, issue #152)

Les tables de portee sont ecrites a la main dans `hello_unwind.S` (GCC mingw n'a
pas `__try` sur x86_64) :

1. `fin_probe(0)` : `__try`/`__finally` quitte par le chemin normal ; le code
   compile appelle `fin_f` (compteur et masque de bits). Retour `0x111`.
2. `fin_probe(1)` : division par zero dans un `__try`/`__finally` (`fin_f`)
   imbrique dans un `__try`/`__except`; le filtre rend
   `EXCEPTION_EXECUTE_HANDLER`, le noyau appelle `fin_f` en ring 3 puis saute
   au bloc `__except` qui rend `0x222`.
3. `simple_a` -> `simple_b` : `RtlUnwind(TargetFrame, TargetIp, NULL, 0x44)`
   quitte `simple_b` (son `__finally` `fin_sb` tourne), atteint la trame cible
   `simple_a` et reprend a son `TargetIp` (`fin_sa`, retour `0x5555`).
4. `chain_a` -> `chain_b` -> `chain_c` :
   `RtlUnwindEx(TargetFrame, TargetIp, NULL, 0x333, NULL, NULL)` deroule
   `chain_c` (`fin_c`), `chain_b` (`fin_b`) puis reprend dans `chain_a`
   (`fin_a`, retour `0xAAAA`). Ordre attendu : C, B, A.
5. `cont_probe` : `div ecx` avec ECX = 0 ; le filtre corrige
   `CONTEXT->Rcx = 7` et `CONTEXT->Rax = 100` et rend
   `EXCEPTION_CONTINUE_EXECUTION` ; l'execution reprend sur l'instruction
   fautive et rend 14 ; le bloc `__except` n'est jamais entre.

Lignes attendues (journal serie et ecran) :

```
pe-unwind: normal ret=0x111 finallys=1
pe-unwind: fault ret=0x222 finallys=2 mask=0x8
pe-unwind: rtlu ret=0x5555 finallys=4 mask=0x38
pe-unwind: chain ret=0xaaaa finallys=7 mask=0x3f
pe-unwind: cont ret=14 filters=1
pe-unwind: OK unwound
```

Journal noyau associe : `win32: seh finally call 0x...`, `win32: seh unwind
frame rip=... est=... finallys=N`, `win32: seh unwind done rip=... rsp=...
rax=...`, `win32: RtlUnwind frame=...`, `win32: RtlUnwindEx frame=...`,
`win32: seh filter continued rip=...`.

## HelloPropagate.exe en detail (lot 0.1.709)

1. `prop_inner` : `100 / 0` dans un `__try`/`__finally` (`fin_pi`), aucun
   `__except` ; la faute doit remonter aux appelants.
2. `prop_mid` : `__try`/`__except` dont le filtre rend `CONTINUE_SEARCH`, et
   `__try`/`__finally` (`fin_mid`) autour de l'appel ; la recherche continue
   vers `prop_outer`.
3. `prop_outer` : une portee dont le filtre rend `CONTINUE_SEARCH`, puis une
   portee dont le filtre rend `EXCEPTION_EXECUTE_HANDLER` et verifie
   `CONTEXT->Rip == prop_fault` et le code `0xC0000094` ; `fin_out` est
   imbrique dans cette portee.
4. Ordre attendu : `fin_pi`, `fin_mid`, `fin_out`, puis le bloc `__except` de
   `prop_outer` rend `0x777` ; compteurs `search=2 catch=1 finallys=3
   mask=0x7 ctx=1`.

Lignes attendues :

```
pe-prop: mid filter continue
pe-prop: outer search filter continue
pe-prop: catch filter code=0xc0000094 rip=0x... frame=0x... ctx=ok
pe-prop: finally inner
pe-prop: finally mid
pe-prop: finally outer
pe-prop: ret=0x777 search=2 catch=1 finallys=3 mask=0x7 ctx=1
pe-prop: OK propagated
```

Journal noyau associe : `win32: seh walk caller rip=... rsp=...`, `win32: seh
pdata outer rip=... establisher=...`, `win32: seh catch outer frame=...
target=...`, `win32: seh except outer rip=... -> ... rsp=...`.

## HelloInput.exe en detail (lot 0.1.709)

`HelloInput.exe` fait ce que fait un jeu DirectInput : `DirectInput8Create`,
`CreateDevice` pour `GUID_SysKeyboard` et `GUID_SysMouse`,
`SetDataFormat`/`SetCooperativeLevel`/`Acquire`, puis :

1. echantillonne `timeGetTime` et `GetTickCount64` pendant 2 ms pour montrer
   que `timeGetTime` prend plusieurs valeurs dans un tick de 10 ms
   (`pe-input: timer delta_ms=... distinct=...`) ;
2. attend `DIK_F12` (0x58) a 0x80 dans `GetDeviceState` clavier, puis son
   relachement ;
3. attend le mouvement relatif souris (`dx=30 dy=12`), le bouton gauche
   enfonce puis relache, la molette (`lz=120`) via `GetDeviceState` ;
4. attend de `GetDeviceData` les evenements du mouvement (`x=40 y=-20 z=0`)
   et des deux transitions de bouton (`buttons=2`).

Le scenario QEMU injecte les evenements (touche `f12`, `mouse_move`,
`input-send-event` bouton gauche, molette) et verifie les lignes `pe-input:`.
Limites : clavier et souris seulement, pas d'enumeration ni de manette, une
souris et un clavier utiles par programme.

## HelloPad.exe en detail (lot 0.1.716, POV et rebranchement 0.1.732)

`HelloPad.exe` montre la manette USB HID derriere DirectInput8 :

1. `DirectInput8Create` puis `IDirectInput8::EnumDevices(DI8DEVCLASS_GAMECTRL,
   callback, 0x1234, 0)` : le noyau appelle le callback en ring 3 avec un
   `DIDEVICEINSTANCEA` (taille 560, `dwDevType = 0x14` gamepad,
   `guidInstance`/`guidProduct` = `GUID_Joystick`, `tszInstanceName`
   « Manette USB HID », `tszProductName` « Manette USB HID (UHCI) », `ref =
   0x1234`). Journal : `pe-pad: enum size=560 type=0x14 guid=0x6f1d2b70
   name=Manette USB HID product=Manette USB HID (UHCI) ref=4660`.
2. `CreateDevice(GUID_Joystick)`, `SetDataFormat`, `SetCooperativeLevel`,
   `Acquire`, `GetCapabilities` : `axes=6 buttons=12 devtype=0x14 povs=1`
   (le noyau journalise `win32: dinput caps gamepad axes=6 buttons=12 povs=1`).
3. `Poll` + `GetDeviceState(sizeof(DIJOYSTATE))` : le harnais envoie des
   rapports HID (8 octets : 12 bits boutons, 4 bits chapeau (POV), 6 octets
   d'axes) via `GamepadServer.set_input(axes, buttons, pov)` ; le pilote UHCI
   les lit sur l'endpoint d'interruption 0x81 (`usb: gamepad report ... pov=0`)
   et remplit `DIJOYSTATE` :
   - rapport 1 : axes 255,0,128,130,128,128, boutons 1+3 (0x005), POV 0 (haut)
     -> `pe-pad: state x=65535 y=0 z=32896 rx=33410 ry=32896 rz=32896
     buttons=5 pov=0` et `win32: dinput gamepad state x=255 y=0 z=128 rx=130
     ry=128 rz=128 buttons=0x...5 pov=0` ;
   - rapport 2 : axes 0,255,64,255,0,32, boutons 1+12 (0x801 = 2049), POV 2
     (est, 9000 centiemes de degre) -> `pe-pad: state x=0 y=65535 z=16448
     rx=65535 ry=0 rz=8224 buttons=2049 pov=9000`.
   Le POV est un chapeau HID (usage 0x39, 4 bits, etat nul) : le noyau rend
   -1 (centre) ou 0..7 (N, NE, E, SE, S, SW, W, NW) et DirectInput ecrit
   `rgdwPOV[0]` = 0, 4500, 9000, ..., 31500 ou -1 ; `GetDeviceData` emet les
   transitions de POV a l'offset 32.
4. Debranchement a chaud : le serveur `tests/usb_gamepad.py` ferme la
   connexion usbredir (`pad_srv.drop()`) sans fermer son ecoute ; QEMU
   (`-chardev socket,...,reconnect=1`) detache le peripherique du port UHCI :
   le noyau voit `usb: disconnect port 1 addr=1`, libere le slot HID et son QH
   et reconstruit la liste de trames ; `GetDeviceState` rend
   `DIERR_INPUTLOST` (`0x8007001E`, journal `win32: dinput gamepad lost`,
   `pe-pad: lost hr=0x...8007001e`).
5. Rebranchement : QEMU se reconnecte au serveur, qui renvoie hello +
   `device_connect` ; le noyau enumere a nouveau (`usb: port 1 connected`,
   `usb: device ...`, `usb: HID gamepad ... povs=1`), DirectInput journalise
   `win32: dinput gamepad back` et `pe-pad: pad back` ; le rapport 3 (axes
   10,20,30,40,50,60, bouton 9, POV centre) est relu -> `pe-pad: state
   x=2570 y=5140 z=7710 rx=10280 ry=12850 rz=15420 buttons=256 pov=-1`.
6. `Unacquire`/`Release`, puis `pe-pad: OK pad` et `pe: exit=0`.

## DoomWad.exe en detail (lot 0.1.716, textures reelles, HUD et fleches 0.1.732)

`DoomWad.exe` est un exemple jouable, pas le moteur Doom : un lecteur WAD
maison (repertoire, lumps `E1M1`, `VERTEXES`, `LINEDEFS`, `SIDEDEFS`,
`SECTORS`, `PLAYPAL`, puis `TEXTURE1`/`TEXTURE2`, `PNAMES` et les patches)
construit le niveau E1M1 de Freedoom1 et le raycaste en 320x200 (murs,
plafond et sol par secteur, assombrissement par distance) etire en 480x300
dans une fenetre GDI (`StretchDIBits`, HUD `TextOutA`).

- **Textures de murs reelles** : chaque texture de mur de E1M1 est composee
  depuis ses patches (colonnes `post` du format Doom, index 0 transparent)
  en un motif 64x64 d'indices PLAYPAL, echantillonne par colonne et par ligne
  (u le long du segment, v dans la tranche verticale) avec une palette
  assombrie precalculee. Freedoom1 : 77 textures reelles (299 patches), 2 de
  repli. Une texture absente ou illisible recoit un motif 64x64 a deux tons
  (briques, diagonale, bandes ou blocs) determine par le nom. Journal :
  `pe-doom: textures patches=299 real=77 fallback=2`.
- **HUD GDI** : `TextOutA` dessine `HEALTH 100  AMMO <n>` (sante 100, 50
  munitions au depart, chaque clic gauche consomme une munition :
  `pe-doom: fire ammo=49`, `pe-doom: hud health=100 ammo=49`, `pe-doom: fire
  empty` a 0).
- **Entrees** : `GUID_SysKeyboard` (W/S avancer/reculer, A/D pas lateral,
  fleches gauche/droite = rotation — les codes E0 PS/2 sont maintenant
  rapportes par DirectInput : `DIK_LEFT` 0xCB, `DIK_RIGHT` 0xCD), `GUID_SysMouse`
  (X relatif = rotation, clic gauche = tir), F12 quitte.

Journal : `pe-doom: wad /games/freedoom1.wad size=28795076 lumps=3163`,
`pe-doom: map E1M1 vertices=1196 linedefs=1175 sidedefs=1829 sectors=182
start=-416,256,0`, `pe-doom: textures ...`, `pe-doom: window 480x300`,
`pe-doom: OK doom`, `pe-doom: hud health=100 ammo=50`, `pe-doom: key
W|S|A|D|LEFT|RIGHT|F12 down|up`, `pe-doom: mouse dx=...`, `pe-doom: fire
ammo=...`, `pe-doom: pos x=... y=... angle=... frame=...` (toutes les 5
images), `pe-doom: exit frames=... x=... y=... angle=...`. Le scenario
`tests/test-pe-seh.py` section 7 le lance, verifie les textures, le HUD, W,
D, la souris, le tir (munition decrementee), les fleches gauche et droite
(l'angle change), capture l'image de depart et une image apres
rotation/deplacement, puis quitte avec F12. Limites : pas de monstres,
d'armes, d'objets, de portes ni d'ascenseurs, pas de textures animees, pas de
son, pas de chargement d'autres cartes que E1M1 ; les clics sur la barre de
titre ou la fenetre tirent aussi (bouton global DirectInput).

## Tetris.exe en detail (lot 0.1.732)

`Tetris.exe` est un Tetris jouable 10x20 (cellules de 18 px) en fenetre GDI
300x440 : grille, piece courante, piece suivante, score et lignes. Regles :
7 tetrominoes (I, O, T, S, Z, J, L), rotation avec coin-kick (0, -1, +1, -2,
+2), gravite 600 ms par ligne, chute douce (Bas maintenu, 55 ms par ligne,
+1 point par cellule), chute dure (Espace, +2 points par cellule), lignes
completees 100/300/500/800 points. Suite pseudo-aleatoire a graine fixe
12345 (premiere piece `I x=3 y=0`, suite `I I J J T O T L`), `R` nouvelle
partie, `F12` quitte, limite 5 minutes. Clavier via
`DirectInput8`/`GUID_SysKeyboard` : Gauche/Droite deplacer, Haut tourner, Bas
chute douce, Espace chute dure. Journal : `pe-tetris: start`, `pe-tetris: window
300x440`, `pe-tetris: piece <X> x=<n> y=<n>`, `pe-tetris: key
LEFT|RIGHT|UP|DOWN|SPACE|R|F12 down|up`, `pe-tetris: moved x=<n>`,
`pe-tetris: rotated`, `pe-tetris: hard drop cells=<n> score=<n> lines=<n>`,
`pe-tetris: locked score=<n> lines=<n> board=<n>`, `pe-tetris: pos piece=<X>
x=<n> y=<n> score=<n> lines=<n> frame=<n>` (toutes les 5 images),
`pe-tetris: OK tetris`, `pe-tetris: exit frames=<n> score=<n> lines=<n>`.
Scenario `tests/test-pe-seh.py` section 8 : lance, verifie la premiere piece,
fleches gauche/droite (piece deplacee), haut (rotation), bas (chute douce),
espace (chute dure + verrouillage), capture `captures/pe-tetris-01.png` apres
3 pieces posees, puis F12.

## Solitaire.exe en detail (lot 0.1.732)

`Solitaire.exe` est un Klondike jouable en fenetre GDI 512x298 : 7 colonnes
de tableau (cartes 50x64, x = 8 + 72*i), pioche, defausse et 4 fondations en
haut (fondation 1 = piques, 2 = coeurs, 3 = carres, 4 = trefles). Regles :
fondations par couleur de As au Roi, tableau en ordre decroissant et couleurs
alternees, une colonne vide accepte un Roi ; une carte face cachee est
retournee quand la carte du dessus part. Le paquet est battu avec la graine
fixe 12345 (premiere donne : T1 [QD], T2 (KC)(3C), T3 (TS)(4D)[7C],
T4 (7D)(8C)(3S)[6S], T5 (JS)(3D)(QH)(KS)[JH], T6 (8D)(AC)(AS)(2H)(AD)[4C],
T7 (AH)(9S)(9H)(TC)(8H)(4H)[JD], pioche 24 cartes ; les cinq premieres
cartes piochees sont 6C, 5C, 5H, 7H, 6D).

- **Souris** : le jeu tient son propre pointeur virtuel en coordonnees client
  (depart 256,160), deplace par les deltas relatifs DirectInput ; clic gauche =
  selectionner la carte du dessus (defausse ou carte visible d'une colonne) et
  un second clic = deplacer vers une destination legale (fondation ou colonne),
  clic sur la pioche = piocher (pioche vide = recycler la defausse).
- **Clavier** : Gauche/Droite deplacent un curseur de pile (0 = pioche,
  1 = defausse, 2..5 = fondations 1..4, 6..12 = tableaux 1..7, circulaire),
  Entree (ou Espace) agit sur la pile du curseur (piocher / selectionner /
  deplacer vers une fondation si possible, sinon la premiere colonne legale),
  `D` pioche, `N` nouvelle donne, `F12` quitte.
- **Score** : +10 par carte posee en fondation, +5 par carte deplacee sur un
  tableau, +5 par carte retournee, -1 par pioche (jamais sous 0).
- **Meilleurs scores** : `/tmp/solitaire.hsc` (texte, un score par ligne,
  8 entrees max, triees decroissantes). Relu au demarrage (`pe-sol: highscores
  file /tmp/solitaire.hsc`, `pe-sol: highscores loaded n=<n> best=<b>`) et
  reecrit a la sortie (`pe-sol: highscore new score=<s> rank=<r>`, `pe-sol:
  highscores saved n=<n> best=<b>`). Le fichier est dans `/tmp` (tmpfs) : il
  survit aux lancements successifs du programme dans une meme session, pas a
  un redemarrage.
- **HUD** : `TextOutA` `SCORE <s>  MOVES <m>  BEST <b>`.

Journal : `pe-sol: start`, `pe-sol: window 512x298`, `pe-sol: deal seed=12345
stock=24 waste=0 foundations=0`, `pe-sol: OK solitaire`, `pe-sol: key
LEFT|RIGHT|ENTER|SPACE|D|N|F12 down|up`, `pe-sol: mouse dx=... dy=... vx=...
vy=...`, `pe-sol: click x=... y=...`, `pe-sol: select waste|tableau<N>|none`,
`pe-sol: move <from> -> <to> score=<s> moves=<m>`, `pe-sol: draw waste=<n>
stock=<n> score=<s>`, `pe-sol: flip tableau<N>`, `pe-sol: highscore new ...`,
`pe-sol: highscores saved ...`, `pe-sol: exit score=<s> moves=<m>`. Scenario
`tests/test-pe-seh.py` section 9 : premiere partie (D x3 pour piocher 6C,
5C, 5H ; souris : clic defausse puis clic sur le 6S du tableau 4 -> 5H pose
sur le 6S, score 5 ; D x2 pour piocher 7H puis 6D, score 3 ; clavier : Droite
(curseur sur la defausse), Entree (selectionne le 6D), Droite x7 (curseur
sur le tableau 3), Entree -> 6D pose sur le 7C, score 8, 2 coups ; capture
`captures/pe-sol-01.png` ; F12 -> `highscore new score=8 rank=1`,
`highscores saved n=1 best=8`), puis second lancement qui recharge
`highscores loaded n=1 best=8` (capture `captures/pe-sol-02.png` avec
`BEST 8`), pioche une carte (`score=0`), F12 -> liste inchangee.

## Limites

- `RtlUnwindEx` lance depuis un filtre visant une trame de la pile
  utilisateur est gere (0.1.716) ; un filtre qui rend `CONTINUE_EXECUTION`
  sans appeler `RtlUnwindEx` reprend le CONTEXT de la faute sans depiler les
  trames intermediaires.
- `ContextRecord` et `ExceptionRecord` de `RtlUnwindEx` sont acceptes mais pas
  interpretes ; `RtlUnwind2` n'existe pas.
- `__finally` est appele comme une fonction C ordinaire, avec sa propre pile
  sous la trame ; pas de pile locale deroulee au-dela de `EstablisherFrame`.
- `UNW_FLAG_CHAININFO` et `UWOP_PUSH_MACHFRAME` sont refuses, une faute dans le
  prologue n'est pas geree.
- La propagation remonte les trames de l'executable seulement.
- `HelloInput.exe` : pas de manette ni de force feedback (voir `HelloPad.exe`),
  `DIGDD_PEEK` ignore.
- `HelloPad.exe` / manette USB : un seul modele HID gamepad (6 axes, 12
  boutons, 1 chapeau POV, pas de curseurs), pas de force feedback, un seul
  modele teste au rebranchement (les 2 ports UHCI sont suivis),
  `EnumObjects`/`GetObjectInfo` sans callback ; les codes E0 PS/2 (fleches,
  Inser, Suppr, Debut, Fin, Page haut/bas) sont rapportes par DirectInput,
  seuls le clavier et la souris systeme restent uniques.
- `DoomWad.exe` : une seule carte (E1M1 de Freedoom1), textures de murs depuis
  les patches mais sans animation, pas de monstres/armes/objets/portes/son,
  pas de sauvegarde ; le HUD est du texte GDI (pas de barre Doom) ; un clic
  n'importe ou dans la fenetre tire aussi.
- `Tetris.exe` : un seul mode de jeu, pas de niveau ni de pause, pas de
  sauvegarde du score, pas de son ; la suite de pieces est deterministe
  (graine fixe).
- `Solitaire.exe` : un seul jeu (Klondike, tirage 1 carte), pas de
  sauvegarde de la partie en cours, pas de glisser-deposer (clic puis clic),
  pas de son ; les meilleurs scores sont dans `/tmp/solitaire.hsc` (RAM), donc
  perdus au redemarrage ; le pointeur est un pointeur virtuel interne au jeu,
  pas le curseur du bureau.
