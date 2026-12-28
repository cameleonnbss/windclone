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

## Limites

- Un filtre n'est cherche que dans la trame fautive : une faute non capturee
  dans une fonction appelee ne remonte pas vers un `__except` de l'appelant.
- Un `RtlUnwindEx` lance depuis un filtre (upcall imbrique) est refuse.
- `ContextRecord` et `ExceptionRecord` de `RtlUnwindEx` sont acceptes mais pas
  interpretes ; `RtlUnwind2` n'existe pas.
- `__finally` est appele comme une fonction C ordinaire, avec sa propre pile
  sous la trame ; pas de pile locale deroulee au-dela de `EstablisherFrame`.
- `UNW_FLAG_CHAININFO` et `UWOP_PUSH_MACHFRAME` sont refuses, une faute dans le
  prologue n'est pas geree.
