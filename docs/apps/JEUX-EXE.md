# Exemples .exe de la zone jeux/.exe (SEH et deroulement de pile)

Ce document decrit les programmes PE32+ d'exemple construits par `make pe-examples`
et installes dans `/apps` par `tools/build/mkinitrd.sh`. Ils servent de preuves
reelles pour le chargeur PE et le runtime Win32 (`docs/system/WIN32.md`).

## Programmes SEH

| Programme | Fichiers | Ce qu'il prouve | Scenario |
| --- | --- | --- | --- |
| `HelloSeh.exe` | `tests/pe/hello_seh.S`, `tests/pe/hello_seh.c` | Filtre vectorise, `__try`/`__except` (division par zero, acces invalide), `RaiseException(0xE0001234, 0, 2, args)`, filtre non gere, retrait du filtre | `tests/test-pe-seh.py` section 1, `captures/pe-seh-01.png` |
| `HelloSehCrash.exe` | meme source, `-DSEH_CRASH` | Un filtre non gere qui refuse : fin propre `pe: exception unhandled`, puis `perun /apps/HelloConsole.exe` rend 7 (machine vivante) | `tests/test-pe-seh.py` section 2 |
| `HelloUnwind.exe` | `tests/pe/hello_unwind.S`, `tests/pe/hello_unwind.c` | `__try`/`__finally` normal et exceptionnel (finally imbrique avant `__except`), `RtlUnwind` (2 trames), `RtlUnwindEx` (3 trames), `CONTINUE_EXECUTION` depuis un filtre (reprise sur le `div` fautif, 100/7 = 14) | `tests/test-pe-seh.py` section 3, `captures/pe-unwind-01.png` |
| `HelloPropagate.exe` | `tests/pe/hello_propagate.S`, `tests/pe/hello_propagate.c` | Faute dans une fonction sans `__except` chercule dans les trames appelantes via `.pdata`/`.xdata`, `CONTINUE_SEARCH` propage, `__finally` des trames traversees dans l'ordre (`inner`, `mid`, `outer`), `__except` de l'appelant execute avec le CONTEXT de la faute (retour `0x777`) | `tests/test-pe-seh.py` section 4, `captures/pe-prop-01.png` |
| `HelloInput.exe` | `tests/pe/hello_input.c` | `DirectInput8Create`, `CreateDevice` clavier + souris, `GetDeviceState` (touche W, mouvement, bouton, molette), `GetDeviceData` (axes + transitions de boutons), `timeGetTime`/`GetTickCount64` au milliseconde | `tests/test-pe-seh.py` section 5, `captures/pe-input-01.png` |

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

## Limites

- Un `RtlUnwindEx` lance depuis un filtre (upcall imbrique) est refuse.
- `ContextRecord` et `ExceptionRecord` de `RtlUnwindEx` sont acceptes mais pas
  interpretes ; `RtlUnwind2` n'existe pas.
- `__finally` est appele comme une fonction C ordinaire, avec sa propre pile
  sous la trame ; pas de pile locale deroulee au-dela de `EstablisherFrame`.
- `UNW_FLAG_CHAININFO` et `UWOP_PUSH_MACHFRAME` sont refuses, une faute dans le
  prologue n'est pas geree.
- La propagation remonte les trames de l'executable seulement ; un filtre d'une
  trame appelante qui rend `CONTINUE_EXECUTION` reprend le CONTEXT de la faute
  sans depiler les trames intermediaires.
- `HelloInput.exe` : pas de manette ni de force feedback, `EnumDevices` sans
  callback, `DIGDD_PEEK` ignore.
