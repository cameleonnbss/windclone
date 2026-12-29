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
| `DoomWad.exe` | `tests/pe/doomwad.c` | Petit moteur maison jouable : lit `/games/freedoom1.wad` (Freedoom1, 28 795 076 octets, 3163 lumps) avec `CreateFileA`/`ReadFile`, construit E1M1 (1196 sommets, 1175 linedefs, 1829 sidedefs, 182 secteurs), textures de murs 64x64 reelles composees depuis `TEXTURE1`/`PNAMES`/patches (77 textures reelles, 2 de repli) et sols/plafonds textures depuis les flats `F_START`..`F_END` (32 flats reels), raycaste 320x200 dans une fenetre GDI 480x300 (`StretchDIBits`, `TextOutA`) avec HUD GDI `HEALTH`/`AMMO`/`SCORE`/`HI` ; en 0.1.733 : 18 imps en billboards qui tirent des boules de feu (sante 100 -> -10 par touche, mort a 0), tir hitscan au clic gauche (25 degats, 3 tirs tuent un imp, +100 au score), 20 secteurs de porte ouverts avec Espace, sons du WAD (`DSPISTOL`, `DSFIRSHT`, `DSPODTH1`, `DSPLPAIN`, `DSDOROPN`) joues par winmm `PlaySoundA` sur le SB16, meilleur score dans `D:/scores.ini` ; se deplace a W/S/A/D + fleches gauche/droite et a la souris via DirectInput8, F12 quitte et sauvegarde | `tests/test-pe-seh.py` section 7 et 10c, `captures/pe-doom-01.png` a `pe-doom-04.png`, `pe-doom-05.png` |
| `Tetris.exe` | `tests/pe/tetris.c` | Tetris jouable 10x20 en fenetre GDI 300x440 : 7 tetrominoes, rotation avec coin-kick, gravite 600 ms, chute douce (Bas), chute dure (Espace), lignes et score, suite deterministe (graine 12345, premiere piece `I x=3 y=0`), clavier DirectInput8 : fleches gauche/droite, haut = rotation, bas = chute douce, Espace = chute dure, R = nouvelle partie, F12 quitte ; 0.1.733 : meilleur score dans `D:/scores.ini` (cle `tetris`, HUD `BEST`) et position complete sauvee dans `D:/tetris.sav` a la sortie, reprise automatiquement au lancement suivant (y compris apres redemarrage) | `tests/test-pe-seh.py` section 8 et 10b, `captures/pe-tetris-01.png`, `pe-tetris-02.png` |
| `Solitaire.exe` | `tests/pe/solitaire.c` | Klondike jouable en fenetre GDI 512x298 (repertoire 7 colonnes, pioche, defausse, 4 fondations) : souris (pointeur virtuel dans la fenetre, clic = selection puis clic = destination, clic sur la pioche = piocher) et clavier (Gauche/Droite = curseur de pile, Entree = agir, D = piocher, N = nouvelle donne, F12 quitte) ; 0.1.733 : meilleur score dans `D:/scores.ini` (cle `solitaire`, HUD `BEST`), ecrit des le nouveau record et relu au demarrage suivant (y compris apres redemarrage) | `tests/test-pe-seh.py` section 9, 9b et 10a, `captures/pe-sol-01.png` a `pe-sol-04.png` |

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

## DoomWad.exe en detail (lot 0.1.716, textures reelles 0.1.732, monstres/portes/sons/flats 0.1.733)

`DoomWad.exe` est un exemple jouable, pas le moteur Doom : un lecteur WAD
maison (repertoire, lumps `E1M1`, `VERTEXES`, `LINEDEFS`, `SIDEDEFS`,
`SECTORS`, `THINGS`, `PLAYPAL`, puis `TEXTURE1`/`TEXTURE2`, `PNAMES`, les
patches et les flats) construit le niveau E1M1 de Freedoom1 et le raycaste en
320x200 etire en 480x300 dans une fenetre GDI (`StretchDIBits`, HUD `TextOutA`).

- **Textures de murs reelles** : chaque texture de mur de E1M1 est composee
  depuis ses patches (colonnes `post` du format Doom, index 0 transparent)
  en un motif 64x64 d'indices PLAYPAL, echantillonne par colonne et par ligne
  (u le long du segment, v dans la tranche verticale) avec une palette
  assombrue precalculee. Freedoom1 : 77 textures reelles (299 patches), 2 de
  repli. Journal : `pe-doom: textures patches=299 real=77 fallback=2`.
- **Sols et plafonds textures (0.1.733)** : les flats 64x64 (4096 octets
  d'indices PLAYPAL) sont lus entre les marqueurs `F_START` et `F_END` et
  caches par nom de `floorpic`/`ceilingpic` du secteur touche ; le rendu fait
  un lancer de rayon au sol et au plafond par colonne (distance
  `d = 24000 / |y - 100|`, point monde `joueur + rayon * d`, motif 64x64
  replie, assombrissement par distance via la palette ombree). Freedoom1 :
  32 flats reels, 0 de repli. Journal : `pe-doom: flats real=32 fallback=0`.
- **Imps (0.1.733)** : les 18 monstres `THINGS` type 3001 (imp, 60 points de
  vie) sont dessines en billboards 16x24 (corps marron, yeux jaunes) tries du
  plus loin au plus proche, masques par un z-buffer par colonne (murs et
  portes). Un imp actif (joueur a moins de 900 unites, ligne de vue libre)
  lance une boule de feu toutes les 2,2 s (180 unites/s, duree 4 s, meurt sur
  un mur) ; une boule qui atteint le joueur a moins de 16 unites retire 10
  points de sante (`pe-doom: hurt dmg=10 health=<h>`, `pe-doom: hud
  health=<h> ammo=<a>`, son `DSPLPAIN`). A 0 : `pe-doom: dead score=<s>`, la
  partie s'arrete proprement (meme chemin de sortie que F12). Journal :
  `pe-doom: monsters imps=18`, `pe-doom: imp fire`.
- **Tir hitscan (0.1.733)** : le clic gauche consomme une munition
  (`pe-doom: fire ammo=<n>`, `pe-doom: fire empty`) et touche l'imp vivant le
  plus proche dans un cone de +/-6 degres autour de la direction de la vue
  (portee 8..900, aucun mur ni porte fermee devant) : 25 degats par tir, donc
  3 tirs tuent un imp (`pe-doom: hit imp hp=35`, `pe-doom: hit imp hp=10`,
  `pe-doom: kill imp score=<n>`, +100 au score ; `pe-doom: score <s> hi <hi>`
  a chaque changement).
- **Portes et Espace (0.1.733)** : une porte est un linedef a deux cotes dont
  le secteur arriere est ferme (plafond == sol, 0 de haut) ; E1M1 en a 20
  (59 cotes, groupes par secteur de porte, texture de face avant, par ex.
  `AQDOOR02`). Fermee, elle bloque rayons, tirs, ligne de vue et deplacement
  et s'affiche comme une tranche de mur qui retrecit avec l'ouverture ;
  Espace (`DIK_SPACE` 0x39, `pe-doom: key SPACE down|up`) ouvre la porte dont
  le milieu est a moins de 80 unites du joueur (`pe-doom: door open tag=<t>`,
  son `DSDOROPN`, puis `pe-doom: door fully open tag=<t>` apres 0,8 s ; sinon
  `pe-doom: door none`). Une fois ouverte (85 %), elle ne bloque plus et le
  joueur passe dans la piece au-dela. Les lignes a deux cotes qui ne sont pas
  des portes restent traversables.
- **Sons du WAD (0.1.733)** : `play_sound()` lit le lump DMX `DS*` (format 3,
  frequence, longueur, PCM 8 bits non signe), construit un WAV RIFF en
  memoire (44 octets + PCM, tronque a 12 000 echantillons) et appelle winmm
  `PlaySoundA(mem, 0, SND_MEMORY|SND_ASYNC)`. Evenements : tir `DSPISTOL`,
  porte `DSDOROPN`, tir d'imp `DSFIRSHT`, mort d'imp `DSPODTH1`, douleur
  joueur `DSPLPAIN` ; chaque evenement journalise `pe-doom: sound <lump>`.
  Cote noyau, `win32: PlaySoundA memory wav=<n> rate=<hz> -> ok` decode le WAV
  et le met en file sur le SB16 (`audio: pcm start <n> bytes at <hz> Hz
  through SB16 DMA`, `audio: pcm done ...`) ; sans SB16 : `-> absent`.
- **Meilleur score sur disque (0.1.733)** : `D:/scores.ini` (sinon `E:`, `F:`,
  `/tmp/scores.ini`), cle `doom=<n>`, HUD `HEALTH <h>  AMMO <a>  SCORE <s>  HI
  <hi>`. Journal : `pe-doom: scores file <chemin|none>`, `pe-doom: scores
  loaded doom=<n>`, et a la sortie si le score depasse l'ancien record
  `pe-doom: scores saved doom=<n>` (les autres cles du fichier sont
  conservees).
- **Entrees** : `GUID_SysKeyboard` (W/S avancer/reculer, A/D pas lateral,
  fleches gauche/droite = rotation — codes E0 PS/2 rapportes par DirectInput :
  `DIK_LEFT` 0xCB, `DIK_RIGHT` 0xCD, Espace = porte), `GUID_SysMouse` (X
  relatif = rotation, clic gauche = tir), F12 quitte.

Journal : `pe-doom: wad /games/freedoom1.wad size=28795076 lumps=3163`,
`pe-doom: map E1M1 vertices=1196 linedefs=1175 sidedefs=1829 sectors=182
start=-416,256,0`, `pe-doom: textures ...`, `pe-doom: flats ...`,
`pe-doom: doors n=20`, `pe-doom: monsters imps=18`, `pe-doom: scores file
...`, `pe-doom: scores loaded doom=...`, `pe-doom: window 480x300`,
`pe-doom: OK doom`, `pe-doom: hud health=100 ammo=50`, `pe-doom: key
W|S|A|D|LEFT|RIGHT|F12|SPACE down|up`, `pe-doom: mouse dx=...`, `pe-doom:
fire ...`, `pe-doom: hit imp ...`, `pe-doom: kill imp ...`, `pe-doom: score
... hi ...`, `pe-doom: imp fire`, `pe-doom: hurt ...`, `pe-doom: door ...`,
`pe-doom: sound ...`, `pe-doom: pos x=... y=... angle=... frame=...` (toutes
les 5 images), `pe-doom: scores saved doom=...`, `pe-doom: exit frames=...
x=... y=... angle=...`.

Scenario `tests/test-pe-seh.py` section 7 (disque FAT16 vierge attache en D:,
QEMU `-device sb16`) : lance Doom, verifie textures, flats, portes, imps,
`DSPISTOL` -> `win32: PlaySoundA memory ... -> ok` -> `audio: pcm start ...
through SB16 DMA`, capture `captures/pe-doom-01.png` (couloir de depart,
sols/plafonds textures, imp au loin, HUD `HEALTH 100 AMMO 49 SCORE 0 HI 0`) ;
avance jusqu'a l'imp (boules de feu : `imp fire`, `sound DSFIRSHT`, `hurt
dmg=10 health=90`, HUD et `DSPLPAIN`), vise a la souris (dx=22, +0,24 rad),
capture `captures/pe-doom-02.png` (imp et boule de feu en vue, `HEALTH 90`),
3 clics -> `hit imp hp=35`, `hit imp hp=10`, `kill imp score=100`, `sound
DSPODTH1`, `score 100 hi 100`, capture `captures/pe-doom-03.png` ; marche
jusqu'a la porte `AQDOOR02` (832,512), Espace -> `key SPACE down`, `door open
tag=0`, `sound DSDOROPN`, capture `captures/pe-doom-04.png` (porte en cours
d'ouverture, vue de tres pres : la texture emplit l'ecran), `door fully open
tag=0`, traverse (y >= 550) ; fleches
gauche/droite ; F12 -> `scores saved doom=100`, `exit ...`, `pe: exit=0`.
Section 10c (second demarrage sur la meme image) : `scores file
D:/scores.ini`, `scores loaded doom=100`, capture `captures/pe-doom-05.png`
(HUD `HEALTH 100 AMMO 50 SCORE 0 HI 100`), F12 sans nouveau record (aucune
ligne `scores saved`). Le pointeur est replace dans la zone de jeu avant les
tirs : deux clics sur la barre de titre maximisent la fenetre.

Limites : une seule carte (E1M1 de Freedoom1), pas d'armes/objets/
ascenseurs, pas de textures animees, pas de chargement d'autres cartes ; les
imps ne poursuivent pas et ne bloquent pas le joueur, ne sont pas distingues
par angle (toujours de face), pas de cadavres ni d'animations, seule la
boule de feu est un projectile (pas de zombieman) ; les portes s'ouvrent en
faisant retrecir la tranche de mur (pas de vrai plafond de secteur anime),
toutes les portes s'ouvrent avec Espace sans verification du special ni de
la cle, le tag journalise est celui du linedef (0 pour la porte du scenario) ;
le son est tronque a 0,9 s cote noyau, une seule file DMA (un son en coupe un
autre), pas de boucle ni de volume ; le HUD est du texte GDI (pas de barre
Doom) ; la souris est en mode capture cooperative (un clic n'importe ou dans
la fenetre tire aussi).

## Tetris.exe en detail (lot 0.1.732, scores et reprise 0.1.733)

`Tetris.exe` est un Tetris jouable 10x20 (cellules de 18 px) en fenetre GDI
300x440 : grille, piece courante, piece suivante, score, lignes et `BEST`.
Regles : 7 tetrominoes (I, O, T, S, Z, J, L), rotation avec coin-kick (0, -1,
+1, -2, +2), gravite 600 ms par ligne, chute douce (Bas maintenu, 55 ms par
ligne, +1 point par cellule), chute dure (Espace, +2 points par cellule),
lignes completees 100/300/500/800 points. Suite pseudo-aleatoire a graine fixe
12345 (premiere piece `I x=3 y=0`, suite `I I J J T O T L`), `R` nouvelle
partie, `F12` quitte, limite 5 minutes. Clavier via
`DirectInput8`/`GUID_SysKeyboard` : Gauche/Droite deplacer, Haut tourner, Bas
chute douce, Espace chute dure.

- **Meilleur score sur disque (0.1.733)** : `D:/scores.ini` (sinon `E:`, `F:`,
  `/tmp/scores.ini`), cle `tetris=<n>`, HUD `BEST <n>`. Journal : `pe-tetris:
  scores file <chemin|none>`, `pe-tetris: scores loaded tetris=<n>` ; chaque
  nouveau record donne `pe-tetris: highscore new score=<n>` et `pe-tetris:
  scores saved tetris=<n> file <chemin>` (les autres cles, par ex. `doom=`,
  `solitaire=`, sont conservees).
- **Sauvegarde et reprise de la partie (0.1.733)** : a la sortie F12,
  `D:/tetris.sav` (sinon `E:`, `F:`, `/tmp/tetris.sav`) recoit un etat binaire
  de 232 octets : magie `WCT1`, type de piece courante et suivante, 4 cases de
  la piece, x/y, score, lignes, graine, plateau 20x10 octets. Journal a
  l'ecriture : `pe-tetris: save file D:/tetris.sav`, `pe-tetris: save
  board=<n> score=<s> lines=<l> piece=<X>`. Au lancement suivant, un fichier
  valide est relu et la partie reprend exactement (aucune nouvelle piece) :
  `pe-tetris: save file D:/tetris.sav`, `pe-tetris: resume board=<n>
  score=<s> lines=<l> piece=<X> x=<n> y=<n>` ; sans fichier valide, la partie
  deterministe normale demarre (`pe-tetris: piece I x=3 y=0`). Un game over
  met a jour le meilleur score puis remet le plateau a zero (la sauvegarde est
  ecrasee a la sortie suivante) ; `R` relance une partie normale.

Journal : `pe-tetris: start`, `pe-tetris: window 300x440`, `pe-tetris:
scores file ...`, `pe-tetris: scores loaded tetris=...`, `pe-tetris: piece <X>
x=<n> y=<n>`, `pe-tetris: key LEFT|RIGHT|UP|DOWN|SPACE|R|F12 down|up`,
`pe-tetris: moved x=<n>`, `pe-tetris: rotated`, `pe-tetris: hard drop
cells=<n> score=<n> lines=<n>`, `pe-tetris: locked score=<n> lines=<n>
board=<n>`, `pe-tetris: pos piece=<X> x=<n> y=<n> score=<n> lines=<n>
frame=<n>` (toutes les 5 images), `pe-tetris: highscore new ...`, `pe-tetris:
scores saved ...`, `pe-tetris: save ...`, `pe-tetris: resume ...`,
`pe-tetris: OK tetris`, `pe-tetris: exit frames=<n> score=<n> lines=<n>`.

Scenario `tests/test-pe-seh.py` section 8 : lance, verifie `scores file
D:/scores.ini` (cree par Doom) et `scores loaded tetris=0`, la premiere piece,
fleches gauche/droite (piece deplacee), haut (rotation), bas (chute douce),
espace (chute dure + verrouillage), capture `captures/pe-tetris-01.png` apres
3 pieces posees, puis F12 -> `scores saved tetris=<n> file D:/scores.ini`,
`save file D:/tetris.sav`, `save board=<n> score=<s> lines=<l> piece=<X>`.
Section 10b (second demarrage sur la meme image) : `scores loaded tetris=<n>`,
`save file D:/tetris.sav`, `resume board=<n> score=<s> lines=<l> piece=<X>
x=<n> y=<n>` identique a la sauvegarde, capture `captures/pe-tetris-02.png`
(plateau repris, `BEST`), F12 -> la position est resauvee (la gravite peut
avoir ajoute 1 point et une ligne de descente au score).

## Solitaire.exe en detail (lot 0.1.732, meilleur score sur disque 0.1.733)

`Solitaire.exe` est un Klondike jouable en fenetre GDI 512x298 : 7 colonnes
de tableau (cartes 50x64, x = 8 + 72*i), pioche, defausse et 4 fondations en
haut (fondation 1 = piques, 2 = coeurs, 3 = carres, 4 = trefles). Regles :
fondations par couleur de As au Roi, tableau en ordre decroissant et couleurs
alternes, une colonne vide accepte un Roi ; une carte face cachee est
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
- **Meilleur score sur disque (0.1.733)** : `D:/scores.ini` (sinon `E:`, `F:`,
  `/tmp/scores.ini`), cle `solitaire=<n>` ; l'ancien fichier
  `/tmp/solitaire.hsc` (liste de 8 scores en RAM) n'est plus utilise. Journal :
  `pe-sol: scores file <chemin|none>`, `pe-sol: scores loaded
  solitaire=<n>`, `pe-sol: highscore new score=<n>` (des que le score depasse
  le meilleur charge, ecriture immediate), `pe-sol: scores saved
  solitaire=<n> file <chemin>` (a chaque nouveau record et a la sortie F12 ;
  les autres cles du fichier sont conservees).
- **HUD** : `TextOutA` `SCORE <s>  MOVES <m>  BEST <b>`.

Journal : `pe-sol: start`, `pe-sol: window 512x298`, `pe-sol: scores file ...`,
`pe-sol: scores loaded solitaire=...`, `pe-sol: deal seed=12345 stock=24
waste=0 foundations=0`, `pe-sol: OK solitaire`, `pe-sol: key
LEFT|RIGHT|ENTER|SPACE|D|N|F12 down|up`, `pe-sol: mouse dx=... dy=... vx=...
vy=...`, `pe-sol: click x=... y=...`, `pe-sol: select waste|tableau<N>|none`,
`pe-sol: move <from> -> <to> score=<s> moves=<m>`, `pe-sol: draw waste=<n>
stock=<n> score=<s>`, `pe-sol: flip tableau<N>`, `pe-sol: highscore new
score=<s>`, `pe-sol: scores saved solitaire=<s> file <chemin>`, `pe-sol: exit
score=<s> moves=<m>`.

Scenario `tests/test-pe-seh.py` section 9 : premiere partie (D x3 pour piocher
6C, 5C, 5H ; souris : clic defausse puis clic sur le 6S du tableau 4 -> 5H
pose sur le 6S, score 5 -> `highscore new score=5`, `scores saved
solitaire=5 file D:/scores.ini` ; D x2 pour piocher 7H puis 6D, score 3 ;
clavier : Droite (curseur sur la defausse), Entree (selectionne le 6D),
Droite x7 (curseur sur le tableau 3), Entree -> 6D pose sur le 7C, score 8, 2
coups ; capture `captures/pe-sol-01.png` ; F12 -> `highscore new score=8`,
`scores saved solitaire=8 file D:/scores.ini`), puis second lancement dans la
meme session : `scores file D:/scores.ini`, `scores loaded solitaire=8`
(capture `captures/pe-sol-02.png` avec `BEST 8`), pioche une carte
(`score=0`), F12 -> meilleur 8 conserve. Section 10a (second demarrage sur la
meme image) : `scores loaded solitaire=8`, capture `captures/pe-sol-04.png`
(`SCORE 0 MOVES 0 BEST 8`), F12.

Limites : un seul jeu (Klondike, tirage 1 carte), pas de sauvegarde de la
partie en cours (seul le meilleur score est sur disque), pas de
glisser-deposer (clic puis clic), pas de son ; le pointeur est un pointeur
virtuel interne au jeu, pas le curseur du bureau.

## Scores, sauvegardes et son sur disque (lot 0.1.733)

- **Disque** : le scenario QEMU attache une image FAT16 vierge de 16 Mio
  (`qd.make_fat16_blank`, superfloppy label `BOOTFAST`) en premier disque IDE
  (`-drive file=...,format=raw,if=ide,index=0`) et demarre sur le CD
  (`-boot order=d`, sinon le BIOS execute le secteur de boot 0x55AA de l'image
  FAT). Le noyau la monte en `D:` (`vol: D: FAT16 "BOOTFAST" 16777216 bytes,
  free ... bytes, ata=0`). Cote PE, `win32_normalize_path()` garde desormais
  les lettres autres que `C:` sous la forme `D:/...` pour que le VFS route vers
  le volume FAT (avant 0.1.733 la lettre etait retiree : `D:/x` devenait `/x`).
- **`scores.ini`** : fichier texte a la racine du disque, une ligne
  `cle=valeur` par jeu : `doom=<n>`, `tetris=<n>`, `solitaire=<n>`. Chaque
  programme relit tout le fichier, ne modifie que sa cle et reecrit les autres
  lignes telles quelles. Chemins essayes dans l'ordre : `D:/scores.ini`,
  `E:/scores.ini`, `F:/scores.ini`, puis `/tmp/scores.ini` (repli en RAM si
  aucun disque). Ecriture via `CreateFileA(CREATE_ALWAYS)` + `WriteFile`, le
  VFS FAT reecrit le fichier a la fermeture.
- **`tetris.sav`** : 232 octets, magie `WCT1`, a la racine de `D:`
  (`D:/tetris.sav`, repli `E:`, `F:`, `/tmp/tetris.sav`).
- **Son** : `winmm!PlaySoundA` (0.1.733) accepte un WAV RIFF en memoire
  (`SND_MEMORY`), PCM 1 canal 8 ou 16 bits (16 bits converti en 8 bits non
  signe), frequence 4000..22050 Hz, tronque a 0,9 s ; il met le PCM en file
  sur le SB16 (`audio_queue_pcm`) sans bloquer et journalise `win32:
  PlaySoundA memory wav=<n> rate=<hz> -> ok|absent|bad` ; un nom de fichier
  est ignore (`win32: PlaySoundA ignored`). `MessageBeep` met un bip de 880 Hz
  60 ms (`win32: MessageBeep queued|absent`). Le scenario ajoute `-device
  sb16` a QEMU : le noyau journalise `audio: SB16 DSP 4.5 ready at 0x220`,
  chaque son joue donne `win32: PlaySoundA memory ... -> ok` puis `audio: pcm
  start <n> bytes at <hz> Hz through SB16 DMA` et `audio: pcm done ...`.
- **Scenario** : `tests/test-pe-seh.py` construit l'image FAT16 avant le
  premier QEMU, garde le meme chemin pour les deux demarrages et verifie a la
  fin, cote hote, que les octets `solitaire=8`, `tetris=`, `doom=100` et
  `WCT1` sont bien presents dans l'image (`SECOND-BOOT OK`). Captures :
  `pe-doom-01.png` a `pe-doom-04.png`, `pe-doom-05.png`, `pe-tetris-01.png`,
  `pe-tetris-02.png`, `pe-sol-01.png`, `pe-sol-02.png`, `pe-sol-04.png`.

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
- `DoomWad.exe` : une seule carte (E1M1 de Freedoom1), textures et flats sans
  animation, pas d'armes/objets/ascenseurs ; seuls les imps existent (pas de
  zombieman ni d'autre monstre), ils ne poursuivent pas, ne bloquent pas le
  joueur et sont toujours dessines de face ; pas de cadavres ; les portes
  s'ouvrent en retrecissant la tranche de mur sur Espace (special de linedef
  ignore) ; le son est tronque (0,9 s, une file DMA, pas de boucle) ;
  sauvegarde limitee au meilleur score ; le HUD est du texte GDI ; un clic
  n'importe ou dans la fenetre tire aussi.
- `Tetris.exe` : un seul mode de jeu, pas de niveau ni de pause, pas de son ;
  la suite de pieces est deterministe (graine fixe) ; une seule sauvegarde
  (`D:/tetris.sav`, ecrasee a chaque sortie/partie) et pas de sauvegarde en
  cours de partie sans quitter ; le score de gravite (+1 par ligne descendue)
  peut changer entre la reprise et la resauvegarde.
- `Solitaire.exe` : un seul jeu (Klondike, tirage 1 carte), pas de
  sauvegarde de la partie en cours (seul le meilleur score est sur disque),
  pas de glisser-deposer (clic puis clic), pas de son ; le pointeur est un
  pointeur virtuel interne au jeu, pas le curseur du bureau.
- Disques et son : `scores.ini` n'a pas de verrou (un seul jeu ecrit a la
  fois), la taille est lue jusqu'a 512 octets, les cles inconnues sont
  conservees ; sans disque FAT les jeux retombent sur `/tmp` (RAM, perdu au
  redemarrage). Le SB16 n'est present que si QEMU est lance avec `-device
  sb16` (sinon `audio: no Sound Blaster 16` et `PlaySoundA ... -> absent`,
  les jeux continuent sans son). Le scenario demarre sur le CD avec
  `-boot order=d` a cause du secteur de boot de l'image FAT16.
