# Exemples .exe de la zone jeux/.exe (SEH et deroulement de pile)

Ce document decrit les programmes PE32+ d'exemple construits par `make pe-examples`
et installes dans `/apps` par `tools/build/mkinitrd.sh`. Ils servent de preuves
reelles pour le chargeur PE et le runtime Win32 (`docs/system/WIN32.md`).

## Programmes SEH

| Programme | Fichiers | Ce qu'il prouve | Scenario |
| --- | --- | --- | --- |
| `HelloSeh.exe` | `tests/pe/hello_seh.S`, `tests/pe/hello_seh.c` | Filtre vectorise, `__try`/`__except` (division par zero, acces invalide), `RaiseException(0xE0001234, 0, 2, args)`, filtre non gere, retrait du filtre | `tools/tests/test-pe-seh.py` section 1, `captures/pe-seh-01.png` |
| `HelloSehCrash.exe` | meme source, `-DSEH_CRASH` | Un filtre non gere qui refuse : fin propre `pe: exception unhandled`, puis `perun /apps/HelloConsole.exe` rend 7 (machine vivante) | `tools/tests/test-pe-seh.py` section 2 |
| `HelloUnwind.exe` | `tests/pe/hello_unwind.S`, `tests/pe/hello_unwind.c` | `__try`/`__finally` normal et exceptionnel (finally imbrique avant `__except`), `RtlUnwind` (2 trames), `RtlUnwindEx` (3 trames), `CONTINUE_EXECUTION` depuis un filtre (reprise sur le `div` fautif, 100/7 = 14), `RtlUnwindEx` lance **depuis le filtre** (0.1.716 : `__finally` `RUIN`/`RUMID` une seule fois, CONTEXT `RIP`/`RSP`/`RAX` verifie, `RDX` remplace, reprise a `ru_resume`, retour `0x999`) | `tools/tests/test-pe-seh.py` section 3, `captures/pe-unwind-01.png` |
| `HelloPropagate.exe` | `tests/pe/hello_propagate.S`, `tests/pe/hello_propagate.c` | Faute dans une fonction sans `__except` chercule dans les trames appelantes via `.pdata`/`.xdata`, `CONTINUE_SEARCH` propage, `__finally` des trames traversees dans l'ordre (`inner`, `mid`, `outer`), `__except` de l'appelant execute avec le CONTEXT de la faute (retour `0x777`) | `tools/tests/test-pe-seh.py` section 4, `captures/pe-prop-01.png` |
| `HelloInput.exe` | `tests/pe/hello_input.c` | `DirectInput8Create`, `CreateDevice` clavier + souris, `GetDeviceState` (touche W, mouvement, bouton, molette), `GetDeviceData` (axes + transitions de boutons), `timeGetTime`/`GetTickCount64` au milliseconde | `tools/tests/test-pe-seh.py` section 5, `captures/pe-input-01.png` |
| `HelloPad.exe` | `tests/pe/hello_pad.c` | `EnumDevices` avec callback de test (DIDEVICEINSTANCEA 560 octets, `DI8DEVTYPE_GAMEPAD`, `GUID_Joystick`, noms UTF-16), `CreateDevice(GUID_Joystick)`, `GetCapabilities` (6 axes, 12 boutons, 1 POV), `Acquire`, `GetDeviceState` (`DIJOYSTATE` 80 octets : axes, boutons et `rgdwPOV[0]`) alimente par de vrais rapports d'entree USB HID via le pilote noyau UHCI/HID et la manette virtuelle `tools/tests/usb_gamepad.py` (QEMU `usb-redir`, `reconnect=1`) ; debranchement (`pad_srv.drop()`, `DIERR_INPUTLOST`, `usb: disconnect port 1`) puis rebranchement (re-enumeration noyau, `win32: dinput gamepad back`, rapport 3) ; sans force feedback | `tools/tests/test-pe-seh.py` section 6, `captures/pe-pad-01.png` |
| `DoomWad.exe` | `tests/pe/doomwad.c` | Petit moteur maison jouable : lit `/games/freedoom1.wad` (Freedoom1, 28 795 076 octets, 3163 lumps) avec `CreateFileA`/`ReadFile`, construit E1M1 (1196 sommets, 1175 linedefs, 1829 sidedefs, 182 secteurs), textures de murs 64x64 reelles composees depuis `TEXTURE1`/`PNAMES`/patches (77 textures reelles, 2 de repli) et sols/plafonds textures depuis les flats `F_START`..`F_END` (32 flats reels), raycaste 320x200 dans une fenetre GDI 480x300 (`StretchDIBits`, `TextOutA`) avec HUD GDI `HEALTH`/`AMMO`/`SCORE`/`HI` ; en 0.1.733 : 18 imps en billboards qui tirent des boules de feu (sante 100 -> -10 par touche), tir hitscan au clic gauche (25 degats, 3 tirs tuent un imp, +100 au score), 20 secteurs de porte ouverts avec Espace, sons du WAD (`DSPISTOL`, `DSFIRSHT`, `DSPODTH1`, `DSPLPAIN`, `DSDOROPN`, `DSDORCLS`, `DSITEMUP`) joues par winmm `PlaySoundA` sur le SB16 (deux sons peuvent se chevaucher, mixage 2 voix), meilleur score dans `D:/scores.ini` ; en 0.1.740 : les imps poursuivent le joueur (70 unites/s, arret aux murs), bloquent le passage au contact, laissent un cadavre ; mort reelle du joueur (ecran de mort `YOU DIED`, relance de la scene avec sante 100 et 50 munitions) ; munitions limitees (max 200) avec 3 chargeurs a ramasser (+10) ; portes a vraie hauteur de secteur (la feuille monte, on passe dessous des 56 unites, fermeture apres ~4 s) ; se deplace a W/S/A/D + fleches gauche/droite et a la souris via DirectInput8, F12 quitte et sauvegarde ; en 0.1.812 (lot 10) : trois monstres distincts en E1M2/E1M3 et en jeu normal — imp (60 hp, boule de feu 180 u/s, dmg 10), soldat (20 hp, balle 300 u/s, dmg 4), sergent (30 hp, 3 plombs en eventail, dmg 3) — avec sprites propres, journaux `pe-doom: <kind> fire`, `kill <kind> score=N`, `hit <kind> hp=N`, `pe-doom: monsters imps=N soldiers=N sergeants=N`, `ready ... soldiers=N sergeants=N` et trace `pe-doom: mon kind=<nom> x= y= d=` toutes les 0,5 s ; la sortie E1M2 (lignedef 737, special 11) charge E1M3 (1976 sommets, 2169 lignes, 330 secteurs, 54 imps, 38 soldats, 49 sergents), `exit E1M2 -> E1M3` ; `--test-imps` (test seulement) garde E1M1 avec les seuls imps pour les anciens scenarios, `--test-start-map E1Mx` demarre sur une autre carte (test seulement), `--test-lot10a` (god + munitions rechargees + imps qui ne bloquent pas + E1M1 imps seuls) et `--test-lot10b` (invulnerable + imps qui ne bloquent pas + E1M1 imps seuls), raccourcis de test pour tenir dans la ligne de commande du shell (60 caracteres) | `tools/tests/test-pe-seh.py` sections 7, 7b, 10c et 11, `captures/pe-doom-01.png` a `pe-doom-10.png` |
| `Lot10Child.exe` | `tests/pe/lot10_child.c` | Programme enfant : journalise sa ligne de commande (`pe-child: running cmd=...`), sort avec le code passe par `--code N` (defaut 7) ; sert aussi au `start` du shell | `tools/tests/test-pe-seh.py` section 11 |
| `Lot10Parent.exe` | `tests/pe/lot10_parent.c` | `CreateProcessA` nom nu (trouve dans le dossier de l'exe), `CreateProcessW`, `lpApplicationName` NULL, attente + `WaitForSingleObject` + `GetExitCodeProcess` (7, 9, 11), programme absent (`FALSE` + erreur 2), enfant detache `STILL_ACTIVE` 259 execute par la boucle de repos (code 5) | `tools/tests/test-pe-seh.py` section 11 |
| `Lot10DllProbe.exe` + `Lot10Side.dll` | `tests/pe/lot10_dll.c`, `tests/pe/lot10_side.c`, `tests/pe/lot10_side.def` | DLL voisine de l'exe (copiee dans `/tmp`) : `LoadLibraryA` par nom, export par nom (`SideAdd(2,3)=105`), export `NONAME` (`SideOrd`) introuvable par nom (127), export par ordinal 7 (`SideOrd(4)=12`), export absent (127), `FreeLibrary`, `LoadLibraryW`, DLL absente (126), repli `/apps` | `tools/tests/test-pe-seh.py` section 11 |
| `Lot10MapProbe.exe` | `tests/pe/lot10_map.c` | `CreateFileMappingA` lecture/ecriture, `MapViewOfFile`, ecriture de 8192 octets vides sur disque a `UnmapViewOfFile`, relecture disque tete/queue, vue lecture seule, `CloseHandle` sur le mapping | `tools/tests/test-pe-seh.py` section 11 |
| `Tetris.exe` | `tests/pe/tetris.c` | Tetris jouable 10x20 en fenetre GDI 300x440 : 7 tetrominoes, rotation avec coin-kick, gravite 600 ms, chute douce (Bas), chute dure (Espace), lignes et score, suite deterministe (graine 12345, premiere piece `I x=3 y=0`), clavier DirectInput8 : fleches gauche/droite, haut = rotation, bas = chute douce, Espace = chute dure, R = nouvelle partie, F12 quitte ; 0.1.733 : meilleur score dans `D:/scores.ini` (cle `tetris`, HUD `BEST`) et position complete sauvee dans `D:/tetris.sav` a la sortie, reprise automatiquement au lancement suivant (y compris apres redemarrage) | `tools/tests/test-pe-seh.py` section 8 et 10b, `captures/pe-tetris-01.png`, `pe-tetris-02.png` |
| `Solitaire.exe` | `tests/pe/solitaire.c` | Klondike jouable en fenetre GDI 512x298 (repertoire 7 colonnes, pioche, defausse, 4 fondations) : souris (pointeur virtuel dans la fenetre, clic = selection puis clic = destination, clic sur la pioche = piocher) et clavier (Gauche/Droite = curseur de pile, Entree = agir, D = piocher, N = nouvelle donne, F12 quitte) ; 0.1.733 : meilleur score dans `D:/scores.ini` (cle `solitaire`, HUD `BEST`), ecrit des le nouveau record et relu au demarrage suivant (y compris apres redemarrage) ; 0.1.740 : la partie en cours est sauvegardee dans `D:/solitaire.sav` (magie `WCS1`) apres chaque coup et a la sortie, et reprise exactement au lancement suivant | `tools/tests/test-pe-seh.py` sections 9, 9b et 10a, `captures/pe-sol-01.png` a `pe-sol-04.png` |

Commande : `make test-pe-seh` (ou `python3 tools/tests/test-pe-seh.py windclone.iso`).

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
4. Debranchement a chaud : le serveur `tools/tests/usb_gamepad.py` ferme la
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
- **Imps (0.1.733, poursuite/blocage/cadavres 0.1.740)** : les 18 monstres
  `THINGS` type 3001 (imp, 60 points de vie) sont dessines en billboards 16x24
  (corps marron, yeux jaunes) tries du plus loin au plus proche, masques par
  un z-buffer par colonne (murs et portes). Un imp actif (joueur a moins de
  900 unites, ligne de vue libre, portes fermees bloquantes) lance une boule
  de feu toutes les 2,2 s (180 unites/s, duree 4 s, meurt sur un mur) ; une
  boule qui atteint le joueur a moins de 16 unites retire 10 points de sante
  (`pe-doom: hurt dmg=10 health=<h>`, `pe-doom: hud health=<h> ammo=<a>`, son
  `DSPLPAIN`). En 0.1.740 l'imp qui voit le joueur **poursuit** : marche simple
  vers le joueur a ~70 unites/s, s'arrete aux murs (et aux portes pas assez
  ouvertes), garde ~28 unites du joueur et des autres imps, n'ouvre pas les
  portes. Un imp vivant **bloque** le joueur : impossible de le traverser
  (`pe-doom: blocked imp`, au plus une ligne toutes les 0,4 s). A sa mort il
  laisse un **cadavre** (sprite aplati et assombri, non bloquant, non
  tirable) : `pe-doom: corpse x=<x> y=<y>` juste apres `pe-doom: kill imp
  score=<n>` ; cadavres et imps sont remis a zero au redemarrage de la scene.
  Journal : `pe-doom: monsters imps=18`, `pe-doom: imp fire`, et toutes les
  0,5 s la position de l'imp vivant le plus proche : `pe-doom: imp x=<x>
  y=<y> d=<n>` (d = distance au joueur).
- **Mort reelle du joueur (0.1.740)** : a sante 0, `pe-doom: dead score=<s>`
  puis `pe-doom: death screen score=<s> hi=<hi>` : l'ecran est teint de rouge
  avec `YOU DIED`, le score et le record (GDI), le meilleur score est
  sauvegarde, puis apres ~2,5 s de jeu la scene **redemarre sur place** :
  joueur a (-416,256) angle 0, sante 100, munitions 50, score 0, 18 imps,
  chargeurs, portes et cadavres reinitialises (`pe-doom: restart health=100
  ammo=50`, `pe-doom: hud health=100 ammo=50`, `pe-doom: pos x=-416 y=256
  angle=0 ...`). La partie ne s'arrete plus a la mort : seul F12 quitte et
  sauvegarde.
- **Munitions limitees et chargeur (0.1.740)** : 50 munitions au depart,
  maximum 200 ; le tir consomme 1 munition (`pe-doom: fire ammo=<n>`), a 0
  `pe-doom: fire empty`. Les 3 chargeurs de E1M1 (THINGS type 2007, positions
  (320,864), (608,1056), (608,992)) sont dessines comme des boites et
  ramassables en passant a moins de 24 unites : +10 munitions, log
  `pe-doom: pickup clip ammo=<n>` (+ ligne HUD), son `DSITEMUP`. Les
  chargeurs reviennent au redemarrage de la scene. Journal : `pe-doom:
  pickups clips=3` a l'initialisation.
- **Tir hitscan (0.1.733)** : le clic gauche consomme une munition
  (`pe-doom: fire ammo=<n>`, `pe-doom: fire empty`) et touche l'imp vivant le
  plus proche dans un cone de +/-6 degres autour de la direction de la vue
  (portee 8..900, aucun mur ni porte fermee devant) : 25 degats par tir, donc
  3 tirs tuent un imp (`pe-doom: hit imp hp=35`, `pe-doom: hit imp hp=10`,
  `pe-doom: kill imp score=<n>`, +100 au score ; `pe-doom: score <s> hi <hi>`
  a chaque changement).
- **Portes a vraie hauteur de secteur (0.1.733, hauteur 0.1.740)** : une
  porte est un linedef a deux cotes dont le secteur arriere est ferme
  (plafond == sol, 0 de haut) ; E1M1 en a 20 (59 cotes, groupes par secteur de
  porte, texture de face avant, par ex. `AQDOOR02`). Chaque secteur de porte
  a une hauteur d'ouverture `h` de 0 (fermee) a 150 (hauteur des murs du
  moteur). Fermee, la feuille bloque rayons, tirs, ligne de vue et
  deplacement. Espace (`DIK_SPACE` 0x39, `pe-doom: key SPACE down|up`) ouvre
  la porte dont le milieu est a moins de 80 unites du joueur (`pe-doom: door
  open tag=<t>`, son `DSDOROPN`, puis `pe-doom: door fully open tag=<t>`
  apres 0,8 s ; sinon `pe-doom: door none`). La feuille monte comme une porte
  de garage : la partie solide est ancree en haut et s'affiche de la hauteur
  `h` jusqu'au plafond (texture de porte), tandis que le rayon continue
  derriere la feuille pour dessiner la salle visible par l'ouverture (murs,
  sols/plafonds textures, sprites masques au-dessus du bas de la feuille). Le
  joueur passe **sous** la porte des que `h >= 56` (~0,3 s apres Espace) ;
  tant que `h < 56` elle bloque deplacement, rayons, tirs et ligne de vue.
  Une fois ouverte elle reste ouverte ~4 s, puis se referme en 0,8 s :
  `pe-doom: door closing tag=<t>` (+ son `DSDORCLS`) puis `pe-doom: door
  closed tag=<t>`. La fermeture est repoussee tant que le joueur (a moins de
  40 unites d'une feuille) ou un imp vivant est dans l'embrasure. Espace sur
  une porte ouverte relance le maintien de 4 s ; sur une porte en fermeture,
  elle se rouvre (`door open tag=<t>`, `DSDOROPN`). Les lignes a deux cotes
  qui ne sont pas des portes restent traversables.
- **Sons du WAD (0.1.733)** : `play_sound()` lit le lump DMX `DS*` (format 3,
  frequence, longueur, PCM 8 bits non signe), construit un WAV RIFF en
  memoire (44 octets + PCM, tronque a 12 000 echantillons) et appelle winmm
  `PlaySoundA(mem, 0, SND_MEMORY|SND_ASYNC)`. Evenements : tir `DSPISTOL`,
  porte `DSDOROPN`, fermeture `DSDORCLS`, chargeur `DSITEMUP`, tir d'imp
  `DSFIRSHT`, mort d'imp `DSPODTH1`, douleur joueur `DSPLPAIN` ; chaque
  evenement journalise `pe-doom: sound <lump>`. Cote noyau, `win32:
  PlaySoundA memory wav=<n> rate=<hz> -> ok` decode le WAV et le passe a
  `audio_mix_pcm()` : sans son en cours, file SB16 classique (`audio: pcm
  start <n> bytes at <hz> Hz through SB16 DMA`) ; si un son joue deja, le
  nouveau est **mixte** avec le reste du precedent (2 voix, reechantillonnage
  au plus proche, addition saturee, 8 bits mono) sur l'unique canal DMA du
  SB16 : `audio: pcm mix voices=2 len=<n> rate=<hz> left=<reste>
  out_rate=<hz> bytes=<n>` puis `audio: pcm done ...` a la fin du plus long
  des deux. Un tir suivi d'une porte sous 0,5 s ne coupe donc plus le tir.
  Sans SB16 : `-> absent`.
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
`pe-doom: doors n=20`, `pe-doom: monsters imps=18`, `pe-doom: pickups
clips=3`, `pe-doom: scores file ...`, `pe-doom: scores loaded doom=...`,
`pe-doom: window 480x300`, `pe-doom: OK doom`, `pe-doom: hud health=100
ammo=50`, `pe-doom: key W|S|A|D|LEFT|RIGHT|F12|SPACE down|up`, `pe-doom: mouse
dx=...`, `pe-doom: fire ...`, `pe-doom: hit imp ...`, `pe-doom: kill imp ...`,
`pe-doom: corpse x=... y=...`, `pe-doom: score ... hi ...`, `pe-doom: imp
fire`, `pe-doom: imp x=... y=... d=...` (toutes les 0,5 s), `pe-doom: blocked
imp`, `pe-doom: hurt ...`, `pe-doom: dead ...`, `pe-doom: death screen score=...
hi=...`, `pe-doom: restart health=100 ammo=50`, `pe-doom: pickup clip
ammo=...`, `pe-doom: door open|fully open|closing|closed|none ...`, `pe-doom:
sound ...`, `pe-doom: pos x=... y=... angle=... frame=...` (toutes les 5
images), `pe-doom: scores saved doom=...`, `pe-doom: exit frames=... x=...
y=... angle=...`.

Scenario `tools/tests/test-pe-seh.py` section 7 (disque FAT16 vierge attache en D:,
QEMU `-device sb16`) : lance Doom, verifie textures, flats, portes, imps,
chargeurs (`pickups clips=3`), `DSPISTOL` -> `win32: PlaySoundA memory ... ->
ok` -> `audio: pcm start ... through SB16 DMA`, capture `captures/pe-doom-01.png`
(couloir de depart, sols/plafonds textures, imp au loin, HUD `HEALTH 100 AMMO
49 SCORE 0 HI 0`) ; avance dans le couloir : l'imp poursuit le joueur (les
lignes `imp x= y= d=` montrent la distance qui retrecit de 1107 a 30), tire
(`imp fire`, `sound DSFIRSHT`, `hurt dmg=10`, HUD, `sound DSPLPAIN`) ; au
contact, W pousse contre l'imp -> `blocked imp`, capture
`captures/pe-doom-02.png` (imp colle au joueur) ; le joueur reste sans tirer :
sante 0 -> `dead score=0`, `death screen score=0 hi=0`, capture
`captures/pe-doom-03.png` (ecran `YOU DIED`), puis apres ~2,5 s `restart
health=100 ammo=50`, `hud health=100 ammo=50`, `pos x=-416 y=256 angle=0` ;
il repart dans le couloir, l'imp poursuit a nouveau, le joueur vise l'imp
mobile (`imp x= y=` + `pos`), 3 clics -> `hit imp hp=35`, `hit imp hp=10`,
`kill imp score=100`, `corpse x= y=`, `sound DSPODTH1`, `score 100 hi 100`,
capture `captures/pe-doom-05.png` (cadavre au sol, `SCORE 100 HI 100`) ;
marche jusqu'a la porte `AQDOOR02` (832,512) : tir puis Espace sous 0,5 s ->
`door open tag=0`, `sound DSDOROPN` et `audio: pcm mix voices=2 len=...
rate=... left=... out_rate=... bytes=...` (le son de porte est mixe avec le
tir en cours), capture `captures/pe-doom-04.png` (feuille a mi-hauteur, salle
visible dessous), le joueur passe sous la porte qui monte (`y >= 550`),
`door fully open tag=0`, fleches gauche/droite, puis apres ~4 s de maintien
`door closing tag=0`, `sound DSDORCLS`, `door closed tag=0` ; F12 -> `scores
saved doom=100`, `exit ...`, `pe: exit=0`. Au depart (aucune porte a moins
de 80 unites), Espace journalise `door none`.
Section 10c (second demarrage sur la meme image) : `scores file
D:/scores.ini`, `scores loaded doom=100`, `pickups clips=3`, `hud health=100
ammo=50`, capture `captures/pe-doom-06.png` (HUD `HEALTH 100 AMMO 50 SCORE 0
HI 100`) ; le pointeur est replace dans la zone de jeu avant les tirs (sinon
les clics DirectInput tombent sur le terminal et le ramenent au premier plan).
Le joueur descend le couloir, tue l'imp du couloir qui le poursuit (3 tirs,
`kill imp score=100`, ammo 50 -> 47), ouvre la porte (832,512) avec Espace et
court en ligne droite jusqu'au chargeur (608,992) de la salle au-dela (les
3 chargeurs de E1M1 sont dans cette salle, gardee par 4 imps qui poursuivent
et tirent) : `pickup clip ammo=57` (+10), `sound DSITEMUP`, `hud health=...
ammo=57`, capture `captures/pe-doom-07.png` (HUD `AMMO 57`) ; le joueur perd
des points de vie pendant la course (sante 50 au ramassage dans le dernier
run, il peut mourir apres le ramassage sans faire echouer le test) ; F12 sans
nouveau record (aucune ligne `scores saved`).

## DoomWad.exe : soins, armures, fusil a pompe, sortie E1M1 -> E1M2 (lot 0.1.779)

- **Soins et armures au sol** : les `THINGS` de Freedoom1 sont ramassables en
  passant a moins de 24 unites : medikit type 2012 (+25 sante, max 100,
  seulement si sante < 100), stimpack 2011 (+10), armure verte 2018 (armure =
  100 si < 100), bonus d'armure 2015 (+1, max 200). Positions E1M1 : medikit
  (32,480) et (464,1232), stimpack (-32,480), armure verte (516,712), bonus
  d'armure (32,1440), (-16,1440), (-64,1440), etc. Journal :
  `pe-doom: pickup medikit health=<h>`, `pickup stimpack health=<h>`,
  `pickup armor armor=<r>`, `pickup armor bonus armor=<r>`. L'armure absorbe
  1/3 des degats : une boule de feu (10) retire 3 armure et 7 sante tant
  qu'il reste de l'armure (`pe-doom: hurt dmg=10 health=<h> armor=<r>`).
  Ligne d'init : `pe-doom: pickups clips=<n> medikits=<n> stimpacks=<n>
  armors=<n> shotguns=<n> shells=<n>` (en plus de l'ancienne
  `pe-doom: pickups clips=3`).
- **HUD** : `HEALTH <h>  ARMOR <r>  AMMO <a>  SHELLS <s>  SCORE <sc>  HI <hi>
  PISTOL|SHOTGUN` ; journal a chaque changement : `pe-doom: hud health=<h>
  armor=<r> ammo=<a> shells=<s> weapon=<pistol|shotgun> score=<sc> hi=<hi>`.
- **Fusil a pompe** : `THINGS` 2001 (positions E1M1 : (816,624) juste apres
  la porte du depart, (784,-552), (2288,-384)). Ramasse : `pe-doom: pickup
  shotgun`. Touches **1** (pistolet) et **2** (fusil, seulement si possede,
  sinon `pe-doom: weapon none`), journal `pe-doom: key 1|2 down|up` et
  `pe-doom: weapon pistol|shotgun` ; bascule dans les deux sens. Le fusil
  consomme 1 cartouche par tir et lance 7 plombs dans un eventail de +/-10
  degres (8 degats par plomb, portee 600) : `pe-doom: fire shotgun
  shells=<n>`, `pe-doom: fire empty` sans cartouche. Cartouches : boite 2049
  (864,832) et (864,960) = +20, petits tas 2008 (416,864), (368,864) = +4,
  max 50 (`pe-doom: pickup shells shells=<n>`). Le pistolet garde ses
  munitions (type 2007, 25 degats). Le redemarrage apres mort remet armure 0,
  cartouches 0, pistolet, fusil non possede, objets et imps d'origine.
- **Sortie de niveau reelle** : la ligne 407 de E1M1 (special 11, S1 Exit,
  milieu (-400,1296)) s'active avec Espace a moins de 80 unites (comme une
  porte) ; les lignes 52/124 (W1) se declenchent en marchant a moins de 24
  unites. Journal : `pe-doom: exit E1M1 -> E1M2`, puis chargement du map
  suivant du WAD (`load_level` generique : cherche `<MAP>` puis ses 10 lumps
  THINGS/LINEDEFS/... dans le repertoire) : `pe-doom: level E1M2
  verts=2231 lines=2290 sectors=380 start=608,48,270`, `level E1M2 textures
  real=<n> fallback=<n>`, `level E1M2 flats real=<n> fallback=<n>`,
  `level E1M2 ready imps=42 clips=12 doors=31` ; le joueur est teleporte au
  depart de E1M2, le titre devient `DOOM - E1M2`, et sante, armure,
  munitions, cartouches, arme, score et record sont conserves. E1M1 -> E1M2
  -> E1M3 ... ; si le map suivant manque ou ne tient pas dans les buffers :
  `pe-doom: exit <MAP> -> none` / `pe-doom: exit failed -> none`.

Le scenario ouvre les portes du chemin par Espace (la porte 48 vers l'armure
verte, la porte 34 vers le couloir ouest, la porte 64 avant le couloir de
sortie), ramasse le medikit (32,480) apres le premier degat, le fusil en
passant la porte principale, la boite de cartouches (864,832), l'armure verte
(516,712) et un bonus d'armure (32,1440), tire un coup de fusil, puis declenche
le switch de sortie line 407 : `exit E1M1 -> E1M2`, chargement E1M2, capture
`captures/pe-doom-08.png` (`DOOM - E1M2`), F12. Le HUD et les lignes `hurt`
sont au nouveau format (`hud health=<h> armor=<r> ammo=<a> shells=<s>
weapon=<p> score=<s> hi=<hi>`, `hurt dmg=10 health=<h> armor=<r>`).

Limites : seuls les imps (type 3001) sont des monstres (les autres types de
`THINGS` sont ignores) ; les pickups se ramassent sans ligne de vue ; pas
d'ascenseurs ni de plateformes ni de textures animees ; les portes s'ouvrent
avec Espace sans verification du special ni de la cle, la feuille monte comme
une porte de garage (hauteur de secteur) ; E1M2 -> E1M3 charge aussi le map
suivant (meme code) mais seul E1M1 -> E1M2 est exerce par le scenario ; un map
trop grand pour les buffers fixes (`MAX_TEX` 192, `MAX_FLAT` 96, `MAX_PICK`
256) est refuse (`exit failed -> none`) ; le son est tronque a 0,9 s cote
noyau, deux voix au plus sont mixees sur l'unique canal DMA du SB16, pas de
boucle ni de volume ; le HUD est du texte GDI ; la souris est en mode capture
cooperative (un clic n'importe ou dans la fenetre tire aussi) ; chargeur +10
(max 200), cartouches +20 (boite) ou +4 (tas), max 50.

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

Scenario `tools/tests/test-pe-seh.py` section 8 : lance, verifie `scores file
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

- **Sauvegarde de la partie en cours (0.1.740)** : `D:/solitaire.sav` (sinon
  `E:`, `F:`, `/tmp/solitaire.sav`), format binaire fixe de 360 octets, magie
  `WCS1` (version 1, longueur 360, controle FNV-1a) : nombre de cartes de la
  pioche et de la defausse, ordre de la pioche et de la defausse, les 4
  fondations, les 7 colonnes du tableau (carte + face visible), score et
  coups. Le fichier est ecrit apres chaque action (pioche, recyclage, coup,
  retournement), a chaque nouvelle donne et a la sortie F12 ; au lancement, un
  fichier valide est relu et la partie reprend exactement (aucune nouvelle
  donne) : `pe-sol: save file <chemin>`, `pe-sol: save score=<s> moves=<m>
  stock=<n> waste=<n>` a chaque ecriture, `pe-sol: resume score=<s>
  moves=<m> stock=<n> waste=<n>` au chargement. Un fichier absent, tronque,
  de mauvaise magie ou incoherent (52 cartes distinctes attendues) est
  ignore : donne deterministe normale. `N` (ou une victoire) redistribue une
  nouvelle donne et ecrase la sauvegarde.
- **HUD** : `TextOutA` `SCORE <s>  MOVES <m>  BEST <b>`.

Journal : `pe-sol: start`, `pe-sol: window 512x298`, `pe-sol: scores file ...`,
`pe-sol: scores loaded solitaire=...`, `pe-sol: save file ...`, `pe-sol: save
score=<s> moves=<m> stock=<n> waste=<n>`, `pe-sol: resume score=<s>
moves=<m> stock=<n> waste=<n>`, `pe-sol: deal seed=12345 stock=24
waste=0 foundations=0`, `pe-sol: OK solitaire`, `pe-sol: key
LEFT|RIGHT|ENTER|SPACE|D|N|F12 down|up`, `pe-sol: mouse dx=... dy=... vx=...
vy=...`, `pe-sol: click x=... y=...`, `pe-sol: select waste|tableau<N>|none`,
`pe-sol: move <from> -> <to> score=<s> moves=<m>`, `pe-sol: draw waste=<n>
stock=<n> score=<s>`, `pe-sol: flip tableau<N>`, `pe-sol: highscore new
score=<s>`, `pe-sol: scores saved solitaire=<s> file <chemin>`, `pe-sol: exit
score=<s> moves=<m>`.

Scenario `tools/tests/test-pe-seh.py` section 9 : premiere partie sur disque vierge
(`scores file D:/scores.ini` deja cree par Doom, `scores loaded
solitaire=0`, donne deterministe et `save file D:/solitaire.sav`, `save
score=0 moves=0 stock=24 waste=0`) : D x3 pour piocher 6C, 5C, 5H ; souris :
clic defausse puis clic sur le 6S du tableau 4 -> 5H pose sur le 6S, score 5
-> `highscore new score=5`, `scores saved solitaire=5 file D:/scores.ini` ; D
x2 pour piocher 7H puis 6D, score 3 ; clavier : Droite (curseur sur la
defausse), Entree (selectionne le 6D), Droite x7 (curseur sur le tableau 3),
Entree -> 6D pose sur le 7C, score 8, 2 coups, `save score=8 moves=2 stock=19
waste=3` ; capture `captures/pe-sol-01.png` ; F12 -> `save score=8 moves=2
stock=19 waste=3`, `highscore new score=8`, `scores saved solitaire=8 file
D:/scores.ini`, `exit score=8 moves=2`. Section 9b (second lancement dans la
meme session) : `save file D:/solitaire.sav`, `resume score=8 moves=2 stock=19
waste=3` (aucune ligne `deal`), la partie reprise s'affiche (capture
`captures/pe-sol-02.png`, `SCORE 8 MOVES 2 BEST 8`) ; `N` redistribue la donne
deterministe (`deal seed=12345 ...`, `save score=0 moves=0 stock=24 waste=0`),
`D` pioche une carte (`draw waste=1 stock=23 score=0`, `save score=0 moves=0
stock=23 waste=1`), F12 -> `save score=0 moves=0 stock=23 waste=1`,
`exit score=0 moves=0`, meilleur 8 conserve. Section 10a (second demarrage sur
la meme image) : `scores loaded solitaire=8`, `save file D:/solitaire.sav`,
`resume score=0 moves=0 stock=23 waste=1` (aucune donnee neuve), capture
`captures/pe-sol-04.png`, F12 -> `save score=0 moves=0 stock=23 waste=1`,
`exit score=0 moves=0`.

Limites : un seul jeu (Klondike, tirage 1 carte), pas de glisser-deposer
(clic puis clic), pas de son ; le pointeur est un pointeur virtuel interne au
jeu, pas le curseur du bureau ; une seule sauvegarde (`D:/solitaire.sav`,
ecrasee a chaque nouvelle donne) ; la sauvegarde ne contient pas le pointeur
ni la selection en cours (reinitialises a la reprise) ; annulation limitee a
64 coups en RAM (perdue a la reprise ou a une nouvelle donne), pas de retablir
(redo).

## Setup.exe, installateur .exe Windows (lot 0.1.779)

`Setup.exe` est un vrai PE32+ GUI (`tests/pe/setup.c`, fenetre GDI
`Setup - Tetris` 460x230) qui installe Tetris comme le fait `winget` cote
natif, mais uniquement avec les appels Win32 :

1. **copie** : lit `/apps/Tetris.exe` sur le support de demarrage
   (`CreateFileA`/`ReadFile`) et l'ecrit dans **`/Program Files/tetris.exe`**
   (`CreateFileA`/`WriteFile`/`FlushFileBuffers`), puis le relit pour verifier
   la taille et la signature `MZ`. Le chemin Windows `C:/Program Files/...`
   est un alias de `/bin/...` (Program Files dans l'Explorateur) ;
   `win32_normalize_path()` le traduit ; le fichier vit donc dans le store
   systeme (`C:`), a l'emplacement ou l'Explorateur montre « Program Files ».
2. **entree de desinstallation** : ecrit (ou remplace) la ligne
   `tetris 1.0 bin/tetris.exe` dans `/var/lib/winget/installed.db`, le format
   que lit `winget` (`wcpkg_db_load/save`), en gardant les autres paquets ; et
   retire toute ligne `app=tetris` / `app=tetris.exe` de `/uninstalled.ini`
   pour que le panneau Applications et le menu Demarrer reaffichent l'appli.
   Journal : `pe-setup: uninstall entry tetris 1.0 file=bin/tetris.exe`.
3. **raccourci bureau** : ecrit `/Bureau/Tetris.lnk`, un petit fichier texte
   contenant le chemin de la cible (`/bin/tetris.exe`). Le bureau analyse
   `/Bureau` (`desktop_scan_bureau`) et l'icone apparait a chaud
   (`win32.c` appelle `desktop_files_changed()` quand un fichier est cree dans
   `/Bureau`) ; `desktop_open_file()` sait ouvrir un `.lnk` : il lit la cible
   et lance `perun <cible>` (ou ouvre le dossier/fichier vise). Journal :
   `pe-setup: shortcut /Bureau/Tetris.lnk -> /bin/tetris.exe`.
4. **journal et fenetre** : `pe-setup: start`, `pe-setup: window 460x230`,
   `pe-setup: copy /apps/Tetris.exe -> /Program Files/tetris.exe bytes=<n>`,
   `pe-setup: installed tetris 1.0`, `pe-setup: OK setup`, `pe-setup: exit`,
   `pe: exit=0` ; en cas d'echec `pe-setup: FAIL <etape> err=<n>` et code 1.
   La fenetre se ferme sur Entree/Echap, sur la croix ou seule apres 8 s.

L'appli apparait comme installee partout : `winget list` affiche
`tetris  1.0`, Parametres > Applications liste `tetris.exe` avec sa taille et
son bouton Uninstall (`settings: app tetris.exe size=<n> system=0`), le menu
Demarrer la liste, et `winget uninstall tetris` supprime vraiment
`/bin/tetris.exe` et la ligne de `installed.db` (`winget: uninstalled tetris
1.0`). `FlushFileBuffers` sauvegarde le store sur le disque de donnees
(`disk_save()` dans `win32.c`) : l'appli installee, sa ligne de
desinstallation et son raccourci survivent au redemarrage. Apres une
reinstallation, le scenario les retrouve au second demarrage
(`winget list` -> `tetris  1.0`, `ls /Bureau` -> `Tetris.lnk`).

Limites : `Setup.exe` installe toujours Tetris 1.0 depuis `/apps/Tetris.exe`
(pas d'argument pour choisir l'appli) ; la fenetre n'a pas de barre de
progression ni de bouton Annuler ; `winget uninstall tetris` n'efface pas le
raccourci `/Bureau/Tetris.lnk` (il reste sur le bureau et ne trouve plus sa
cible) ; la desinstallation par le panneau Applications marque seulement
l'appli (`app=tetris.exe` dans `/uninstalled.ini`) ; sur une ISO bootee sans
disque de donnees, le store reste en RAM (perdu a l'extinction).

## Scores, sauvegardes et son sur disque (lots 0.1.733 et 0.1.740)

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
- **Annulation Solitaire (0.1.779)** : la touche `U` (DIK 0x16) annule le
  dernier coup. Avant chaque coup reel (pioche, recyclage, carte vers une
  fondation ou une colonne, y compris les retours de carte face visible), le
  jeu empile l'image WCS1 de 360 octets de la position (64 niveaux en RAM).
  `U` depile, restaure exactement pioche, defausse, fondations, colonnes et
  drapeaux face visible, le score et le nombre de coups d'avant le coup,
  efface la selection, reecrit `D:/solitaire.sav`, puis journalise
  `pe-sol: undo score=<s> moves=<m> stock=<n> waste=<n>` apres la ligne
  `pe-sol: save ...` ; pile vide : `pe-sol: undo none`. Journal des touches :
  `pe-sol: key U down|up`. La pile n'est pas sauvegardee : elle est vide
  apres une reprise de partie ou une nouvelle donne. Le meilleur score
  (`scores.ini`) n'est pas abaisse par une annulation.
- **`solitaire.sav` (0.1.740)** : 360 octets, magie `WCS1`, a la racine de `D:`
  (`D:/solitaire.sav`, repli `E:`, `F:`, `/tmp/solitaire.sav`) : partie en
  cours (pioche, defausse, fondations, colonnes, score, coups), relue au
  lancement suivant.
- **Son** : `winmm!PlaySoundA` (0.1.733) accepte un WAV RIFF en memoire
  (`SND_MEMORY`), PCM 1 canal 8 ou 16 bits (16 bits converti en 8 bits non
  signe), frequence 4000..22050 Hz, tronque a 0,9 s ; il passe le PCM a
  `audio_mix_pcm()` sans bloquer et journalise `win32: PlaySoundA memory
  wav=<n> rate=<hz> -> ok|absent|bad` ; un nom de fichier est ignore (`win32:
  PlaySoundA ignored`). En 0.1.740, `audio_mix_pcm()` (0.1.740) ne coupe plus
  le son en cours : sans lecture, il demarre la file SB16 (`audio: pcm start
  <n> bytes at <hz> Hz through SB16 DMA`) ; si un son joue deja, le nouveau
  est mixe avec le reste du precedent sur le **meme** canal DMA (2 voix,
  reechantillonnage au plus proche vers la frequence de la piste, addition
  saturee, 8 bits mono) et journalise `audio: pcm mix voices=2 len=<n>
  rate=<hz> left=<reste> out_rate=<hz> bytes=<n>` ; `audio: pcm done ...`
  arrive a la fin du plus long. Les autres appelants (`audio_queue_pcm`,
  lecteur video, bips) gardent leur comportement (remplacement de la piste).
  `MessageBeep` met un bip de 880 Hz 60 ms (`win32: MessageBeep
  queued|absent`). Le scenario ajoute `-device sb16` a QEMU : le noyau
  journalise `audio: SB16 DSP 4.5 ready at 0x220`.
- **Scenario** : `tools/tests/test-pe-seh.py` construit l'image FAT16 avant le
  premier QEMU, garde le meme chemin pour les deux demarrages et verifie a la
  fin, cote hote, que les octets `solitaire=8`, `tetris=`, `doom=100`, `WCT1`
  et `WCS1` sont bien presents dans l'image (`SECOND-BOOT OK`). Captures :
  `pe-doom-01.png` a `pe-doom-10.png` (08 = E1M2 apres la sortie, 09 = combat
  E1M2 avec soldats et sergents, 10 = depart E1M3),
  `pe-tetris-01.png`, `pe-tetris-02.png`, `pe-sol-01.png`, `pe-sol-02.png`,
  `pe-sol-04.png`, `pe-setup-01.png` (fenetre Setup + `winget list`) et
  `pe-setup-02.png` (Parametres > Applications avec `tetris.exe`).
- **CI (0.1.740)** : le workflow `.github/workflows/build.yml` a un job `jeux`
  (`ubuntu-24.04`) qui installe la meme chaine d'outils que les autres jobs,
  construit l'ISO (`make -j"$(nproc)" windclone.iso`), lance `python3 -u
  tools/tests/test-pe-seh.py windclone.iso` (timeout 30 min ; l'image FAT16 est
  creee par le script lui-meme, QEMU est lance avec `-device sb16`) et
  archive toujours (`if: always()`) l'artefact `jeux-captures` contenant
  `captures/pe-*.png`, `/tmp/pe-seh.log` et les journaux serie
  `/tmp/wc-pe-seh*.log`. Le scenario tourne donc sur les runners GitHub comme
  en local.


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
- `DoomWad.exe` : E1M1 -> E1M2 -> E1M3 ... (maps Freedoom1), textures et
  flats sans animation, pas d'ascenseurs ; trois monstres seulement (imp,
  soldat, sergent : pas de demon, caco, baron...) ; les imps poursuivent
  tout droit jusqu'au contact, les soldats et sergents s'arretent a 180
  unites et tirent (pas de calcul de chemin, arret aux murs, n'ouvrent pas
  les portes) ; tous sont toujours dessines de face ; un cadavre par monstre
  (sprite fixe, pas d'animation de mort) ; les projectiles sont droits (pas
  de splash, pas de recul) ; les
  portes s'ouvrent sur Espace sans verification du special ni de la cle, la
  feuille monte de 0 a 150 unites comme une porte de garage (pas de plafond de
  secteur texture anime au-dessus) ; le son est tronque (0,9 s, deux voix
  mixees au plus sur l'unique canal DMA du SB16, pas de boucle ni de volume) ;
  sauvegarde limitee au meilleur score ; le HUD est du texte GDI ; un clic
  n'importe ou dans la fenetre tire aussi ; le chargeur donne toujours +10
  munitions (max 200) ; cartouches max 50 (+20 par boite, +4 par tas) ;
  medikit/stimpack/armure seulement si la reserve n'est pas pleine ; E1M2 ->
  E1M3 est exerce par le scenario [7b] (le joueur peut mourir en E1M2 : la
  scene redemarre sur place, sante 100, munitions 50, pistolet, score 0, et
  l'invulnerabilite de test ne protege qu'apres ce redemarrage).
- Processus Win32 (0.1.812) : un seul contexte ring 3, donc `CreateProcess`
  est cooperatif — l'enfant est mis en file et execute au
  `WaitForSingleObject` (imbrique, espace d'adressage clone) ou par la boucle
  de repos du noyau ; pas de processus concurrents, pas de `TerminateProcess`
  ni de `CreateProcess` avec handles herites, 4 enfants en file au plus ;
  `LoadLibrary` sur une DLL deja chargee sous un autre chemin recharge une
  copie.
- `Tetris.exe` : un seul mode de jeu, pas de niveau ni de pause, pas de son ;
  la suite de pieces est deterministe (graine fixe) ; une seule sauvegarde
  (`D:/tetris.sav`, ecrasee a chaque sortie/partie) et pas de sauvegarde en
  cours de partie sans quitter ; le score de gravite (+1 par ligne descendue)
  peut changer entre la reprise et la resauvegarde.
- `Solitaire.exe` : un seul jeu (Klondike, tirage 1 carte), pas de
  glisser-deposer (clic puis clic), pas de son ; le pointeur est un pointeur
  virtuel interne au jeu, pas le curseur du bureau ; une seule sauvegarde
  (`D:/solitaire.sav`, ecrasee a chaque nouvelle donne) qui ne contient pas
  le pointeur, la selection en cours ni la pile d'annulation (64 coups au
  plus, en RAM, vide a la reprise ou a une nouvelle donne ; pas de redo).
- Disques et son : `scores.ini` n'a pas de verrou (un seul jeu ecrit a la
  fois), la taille est lue jusqu'a 512 octets, les cles inconnues sont
  conservees ; sans disque FAT les jeux retombent sur `/tmp` (RAM, perdu au
  redemarrage). Le SB16 n'est present que si QEMU est lance avec `-device
  sb16` (sinon `audio: no Sound Blaster 16` et `PlaySoundA ... -> absent`,
  les jeux continuent sans son) ; le chevauchement de deux sons est un
  mixage logiciel sur l'unique canal DMA 8 bits du SB16 (pas deux canaux
  materiels), limite a deux voix simultanees. Le scenario demarre sur le CD
  avec `-boot order=d` a cause du secteur de boot de l'image FAT16. Le job
  CI `jeux` de `build.yml` tourne sur `ubuntu-24.04` avec QEMU TCG (pas de
  KVM) : le scenario y est plus lent que sur une machine avec KVM.
