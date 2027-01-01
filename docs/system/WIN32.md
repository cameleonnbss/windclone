# Chargeur PE32+ et couche Win32 minimale (v0.1.556)

WindClone sait maintenant exécuter de vrais programmes Windows `.exe`
(PE32+ AMD64) en espace utilisateur (ring 3), avec leurs propres pages, et
une DLL Win32 minimale, `WIN32.DLL`, qui fournit les fonctions `kernel32`,
`user32` et `gdi32` dont les exemples ont besoin. Depuis la v0.1.548, un
programme peut aussi charger une autre DLL au moment de l'exécution avec
`LoadLibraryA`, résoudre ses exports avec `GetProcAddress`, appeler son code
et son `DllMain`, puis la décharger avec `FreeLibrary`. Depuis la v0.1.556,
il peut aussi créer de vrais threads (`CreateThread`, `ExitThread`,
`WaitForSingleObject`), chacun avec sa pile et son TEB, et se synchroniser
avec `CRITICAL_SECTION`. Le chargeur reste
volontairement limité : un programme à la fois, synchrone, sans SEH.

## Composants

| Fichier | Rôle |
|---|---|
| `src/kernel/include/win32_api.h` | Table unique des API : identifiant numérique, DLL, nom exporté. C'est la source de vérité pour les stubs de la DLL et les bibliothèques d'import. |
| `tools/assets/make-win32-dll.py` | Génère depuis `win32_api.h` : `build/win32_stubs.S` (un stub par API), `build/win32.def`, `build/kernel32.def`, `build/user32.def`, `build/gdi32.def`. |
| `build/win32.dll` | Vraie DLL PE32+ produite par mingw-w64 (`dlltool` + `ld --dll`), base d'image `0x50000000`. Chaque stub fait `mov $id,%r10d; mov $97,%eax; int $0x80; ret`. |
| `src/kernel/fs/binfmt_pe_run.c` | Chargeur PE32+ : lecture, sections, imports, relocations, TLS/TEB/PEB, allocation des pages ring 3, libération à la sortie. |
| `src/kernel/compat/win32/win32.c` | Runtime noyau de la couche Win32 : implémentation des API, tas, fichiers, console, fenêtres et upcall `WM_PAINT`. |
| `src/kernel/include/wcabi.h` | Nouveaux appels système : `SYS_WIN32` (97) et `SYS_WIN32_RET` (98). |
| `src/kernel/ui/desktop/shell.c` | `perun <fichier.exe> [args]`, lancement direct d'un `*.exe`, `run`, et `explorer <chemin>` (même code que le double-clic de l'Explorateur). |
| `src/kernel/ui/desktop/explorer.c` | Un `.exe` MZ ouvert depuis l'Explorateur est passé à `perun <chemin>`; sinon l'ancien comportement est conservé. |
| `tests/pe/hello_console.c`, `hello_console_tls.S` | Exemple console : imports, relocation DIR64, TLS avec callback, tas, fichiers, `GetTickCount`/`Sleep`, `ExitProcess(7)`. |
| `tests/pe/hello_window.c` | Exemple fenêtre : classe, `MessageBoxA`, `CreateWindowExA`, `ShowWindow`, boucle `GetMessageA`/`DispatchMessageA`, peinture `BeginPaint`/`FillRect`/`TextOutA`/`EndPaint`. |
| `tests/pe/hello_dll.c` | Vraie DLL PE32+ (`HelloDll.dll`) : exports `DllBanner`, `AddNumbers`, `DllGreet`, `DllMainCRTStartup`/`DllMain` qui journalise attach et detach. |
| `tests/pe/hello_dynamic.c` | Exemple GUI (`HelloDynamic.exe`) : `LoadLibraryA("HelloDll.dll")`, `GetProcAddress`, appels dans la DLL, peinture du bandeau et de la somme, `FreeLibrary`. |
| `tests/pe/hello_threads.c` | Exemple GUI (`HelloThreads.exe`) : spinner actif pendant le Sleep du thread principal, 3 workers ordonnés par `CRITICAL_SECTION` avec `ExitThread`, 3 threads en contention sur une section, `WaitForSingleObject`, `GetCurrentThreadId`, peinture des résultats. |
| `tools/tests/test-pe.py` | Test d'intégration : démarre l'ISO dans QEMU, pilote le clavier PS/2 et vérifie le journal série ; captures réelles `captures/pe-dll-01.png` et `captures/pe-threads-01.png`. |

Les exemples sont compilés avec mingw-w64 (`x86_64-w64-mingw32-gcc`) contre
les vrais en-têtes `<windows.h>`, en `-ffreestanding -nostdlib`, avec des
bibliothèques d'import générées par `dlltool` depuis `win32_api.h`.

## Carte mémoire en ring 3

Toutes les adresses sont dans la fenêtre utilisateur de WindClone
(`0x400000`..`0x80000000`), au-dessus des cartographies du noyau
(framebuffer à `0x10000000`, mmap à `0x10000000`..`0x20000000`) :

| Adresse | Usage |
|---|---|
| `0x40000000` | Image du `.exe` (relocalisée ici si son `ImageBase` diffère). |
| `0x50000000` | `WIN32.DLL` (base d'image prévue par l'édition de liens). |
| `0x51000000` | DLL dynamiques `LoadLibraryA` : emplacement `i` à `0x51000000 + i * 0x00800000` (8 Mio par module, 8 modules max, jusqu'à `0x59000000`). |
| `0x60000000` | Tas `HeapAlloc` / UCRT, 8 Mio de pages (bump allocator) depuis 0.1.662. |
| `0x62000000` | Ligne de commande (`GetCommandLineA`), une page. |
| `0x63000000` | Bloc TLS copié depuis le modèle `.tls`. |
| `0x63001000` | Tableau `ThreadLocalStoragePointer` (une entrée). |
| `0x63002000` | TEB minimal (chargé dans `IA32_GS_BASE`). |
| `0x63003000` | PEB minimal (`ImageBaseAddress`). |
| `0x64000000` | Thunk d'entrée (appelle les callbacks TLS puis le point d'entrée) et stub de retour `SYS_WIN32_RET`. |
| `0x65000000` | Page des thunks d'entrée des threads Win32 (64 octets par thread, v0.1.556). |
| `0x66000000` + i*16 Kio | TEB, bloc TLS et tableau TLS du thread `i` (main = page TEB à `0x63002000`). |
| `0x70000000` + i*256 Kio | Pile utilisateur du thread `i` (64 pages de 4 Kio, slot 0 = du thread principal, allocation à partir du slot 1). |
| pile existante | `USER_STACK_TOP - USER_STACK_SIZE` (512 Kio). |

Chaque page est allouée avec `pmm_alloc_frame()`, mappée `PTE_WRITE | PTE_USER`
et suivie dans une table du chargeur; `pe_unmap_all()` les démonte et rend
les cadres après le retour du programme. Les protections des sections sont
appliquées après les imports et le TLS : `IMAGE_SCN_MEM_WRITE` est retiré aux
sections qui ne le demandent pas. Le chargeur refuse une image non PE32+
AMD64, un sous-système autre que console (3) ou GUI (2), une DLL passée comme
programme, une image sans point d'entrée, une image non relogeable si la base
diffère, une relocation non `DIR64`/`HIGHLOW`, un import non résolu, une DLL
importée autre que `win32.dll`, ou un export forwarder.

## Déroulement d'un lancement

1. `pe_win32_run()` lit le fichier (VFS), vérifie les en-têtes, mappe les
   sections à `PE_LOAD_BASE`, applique les relocations (delta
   `base - ImageBase`).
2. `WIN32.DLL` est mappée à `PE_DLL_BASE`; sa table d'export est lue par
   nom (et par ordinal); la table d'import du `.exe` est liée aux adresses de
   ses exports.
3. La répertoire TLS (index 9) est copiée dans `PE_TLS_BLOCK`, le tableau TLS
   recoit le pointeur du bloc, le TEB/PEB sont remplis, `GS_BASE` pointe sur
   le TEB, et les callbacks TLS sont mémorisés.
4. La ligne de commande et le tas sont mappés; le thunk d'entrée appelle les
   callbacks TLS (`DLL_PROCESS_ATTACH`) puis le point d'entrée.
5. `usermode_enter()` passe en ring 3. `SYS_WIN32` (97) dispatche l'API
   sélectionnée par `r10d`; les arguments Win64 restent dans
   `rcx/rdx/r8/r9`, le 5e argument est lu sur la pile utilisateur
   (`rsp + 0x28`), et le résultat est renvoyé dans `rax`.
6. `ExitProcess` (ou le retour du point d'entrée via le thunk) revient dans le
   noyau : `win32_end()` ferme les poignées et détruit les fenêtres restantes,
   `pe_unmap_all()` libère les pages, `GS_BASE` est restauré.

### DLL chargées au moment de l'exécution (v0.1.548)

`LoadLibraryA` lit le nom passé par le programme (un nom nu comme
`HelloDll.dll` est d'abord cherché dans `/apps/`, sinon le chemin normalisé
est utilisé). `pe_load_dll()` choisit un emplacement libre à
`0x51000000 + i * 8 Mio`, mappe l'image, applique ses relocations, lie ses
propres imports à `WIN32.DLL` (même table que le programme), garde sa table
d'exports et remet les protections de sections. Le handle retourné est la
base de l'image. Si la DLL a un point d'entrée, le noyau fait un **upcall**
vers `DllMain(HINSTANCE, DLL_PROCESS_ATTACH, 0)` en réutilisant la trame
d'appel système et le stub `SYS_WIN32_RET`, exactement comme `WM_PAINT` ; si
`DllMain` retourne `FALSE`, la DLL est démontée et `LoadLibraryA` retourne 0.

`GetProcAddress` cherche un nom (ou un ordinal si la valeur est inférieure à
`0x10000`) dans la table d'exports du module ; un export forwarder ou absent
renvoie 0. `FreeLibrary` appelle `DllMain(..., DLL_PROCESS_DETACH, 0)` par
upcall puis libère toutes les pages du module (`pe_forget_dll`) et son
emplacement. Une DLL peut refuser d'être chargée : mauvaise image, fichier
absent, import non résolu, table d'exports absente, TLS de DLL (non traité),
ou plus de 8 DLL dynamiques à la fois.

### Threads Win32 (v0.1.556, préemptif v0.1.836)

Chaque thread (`CreateThread` ou `_beginthreadex`) reçoit une pile utilisateur
de 16 Kio, un TEB et un bloc TLS propres (copie du modèle si l'image a un
répertoire TLS), et un petit thunk qui appelle la fonction de départ avec la
convention Win64 puis lève `ExitThread` avec la valeur de retour. Le handle
retourné est l'identité numérique du thread (`GetCurrentThreadId` renvoie la
même valeur). `GetExitCodeThread` relit le code d'un thread terminé,
`WaitForSingleObject` sur ce handle attend réellement sa fin,
`WaitForMultipleObjects` accepte des handles de fils et des ensembles mixtes
(événements/sémaphores/mutex + fils) avec délai et `WAIT_TIMEOUT` (0x102).
`ExitThread` et `_endthreadex` terminent le thread courant seul et réveillent
les attentes ; le thread principal qui sort termine le processus.

Un contexte de thread est une trame `struct syscall_frame` : le noyau
sauvegarde la trame au point d'appel et la recharge plus tard ; `int 0x80`
revient alors dans le thread avec le résultat dans `rax`. Le passage d'un
thread à l'autre se fait dans les appels Win32 bloquants (`Sleep`,
`WaitForSingleObject`, `EnterCriticalSection`, `ExitThread`) **et** sur le
tick du timer : `win32_timer_preempt`, branché sur IRQ0 après
`proc_timer_preempt`, élit le prochain thread `READY` en tourniquet, donc un
fil qui calcule sans appel Win32 est préempté au profit des autres fils du
même processus (le verrou noyau reste court : seules la trame et l'état SSE
sont copiés). Le noyau bascule `IA32_GS_BASE` sur le TEB du thread élu et
sauvegarde/restaure l'état SSE (`fxsave64`/`fxrstor64`). `Sleep` est réel : le
thread est `BLOQUÉ` avec une échéance de tick, et le noyau attend dans un
`sti; pause` pendant où d'autres threads tournent. `CRITICAL_SECTION`
utilise la disposition Windows x64 (`LockCount` +8, `RecursionCount` +12,
`OwningThread` +16) : une section libre ou possédée par le même thread est
prise (récursion), sinon le thread se bloque et `LeaveCriticalSection` remet
la section au premier dû d'attente. Limites : 8 threads au total, pas de
`CreateRemoteThread`, pas de vrai changement de priorité ; un thread `EXITED`
voit son emplacement réutilisé par un nouveau `CreateThread`.

### Peinture d'une fenêtre

`CreateWindowExA` réserve un emplacement de la fenêtre du bureau (surface
raster du shell) et `ShowWindow` l'affiche. `GetMessageA` renvoie d'abord un
`WM_PAINT`, puis `WM_QUIT` après `PostQuitMessage` (ou `WM_DESTROY`).
`DispatchMessageA` (et `UpdateWindow`) déclenche un **upcall** : le noyau
sauvegarde la trame d'appel système, remplace le contexte par un appel à la
procédure de fenêtre du programme (avec le stub de retour à
`PE_STUB_BASE + 0x100`), puis `SYS_WIN32_RET` restaure la trame et présente
la surface peinte. `BeginPaint`/`EndPaint` encadrent le dessin;
`FillRect`, `TextOutA` (police 8x8 du noyau) et `CreateSolidBrush` écrivent
dans la surface raster.

## API fournies (WIN32.DLL)

| DLL | API |
|---|---|
| `kernel32.dll` | `GetStdHandle`, `WriteConsoleA`, `ExitProcess`, `HeapAlloc`, `HeapFree`, `CreateFileA`, `ReadFile`, `WriteFile`, `CloseHandle`, `GetCommandLineA`, `Sleep`, `GetTickCount`, `LoadLibraryA`, `GetProcAddress`, `FreeLibrary`, `CreateThread`, `ExitThread`, `WaitForSingleObject`, `InitializeCriticalSection`, `EnterCriticalSection`, `LeaveCriticalSection`, `DeleteCriticalSection`, `GetCurrentThreadId` |
| `user32.dll` | `RegisterClassA`, `CreateWindowExA`, `DefWindowProcA`, `ShowWindow`, `UpdateWindow`, `GetMessageA`, `DispatchMessageA`, `MessageBoxA`, `PostQuitMessage`, `DestroyWindow`, `BeginPaint`, `EndPaint`, `GetClientRect`, `InvalidateRect` |
| `gdi32.dll` | `FillRect`, `TextOutA`, `CreateSolidBrush` |

Les identifiants numériques sont dans `src/kernel/include/win32_api.h` (1 à 40).
Les pointeurs utilisateur sont vérifiés (plage utilisateur, bits `PRESENT` et
`USER`, `WRITE` pour les sorties) avant chaque lecture ou écriture du noyau.
`CreateFileA` s'appuie sur le VFS de WindClone : chemins Unix-like (`/tmp/...`,
`/apps/...`). La sortie console `WriteConsoleA` va au terminal et au journal
série.

## Utilisation dans la machine

Dans le terminal de WindClone :

```
perun /apps/HelloConsole.exe arg1
run /apps/HelloWindow.exe
explorer /apps/HelloConsole.exe
/apps/HelloConsole.exe
```

`perun` est l'entrée directe du chargeur; un `*.exe` tapé directement est
aussi reconnu; `explorer <fichier>` emprunte exactement le gestionnaire
d'ouverture de l'Explorateur (celui du double-clic) : un fichier MZ est confié
à `perun`. Un double-clic sur un `.exe` dans l'Explorateur suit le même
chemin.

## Test et compilation

Prérequis : mingw-w64 pour x86-64 (`x86_64-w64-mingw32-gcc`,
`x86_64-w64-mingw32-ld`, `x86_64-w64-mingw32-dlltool`), QEMU et la
chaîne habituelle du projet.

```
make -j"$(nproc)"                       # construit aussi build/win32.dll et build/apps/*.exe
python3 tools/tests/test-pe.py windclone.iso  # lance les deux exemples dans l'ISO
make test-pe                            # test-pe.py + tools/ci/boot-check.py (BIOS boot OK)
```

`tools/tests/test-pe.py` vérifie sur le journal série : mapping à `0x40000000`,
5 relocations appliquées, imports liés à `win32.dll`, TLS (5 octets, 1
callback exécuté avant l'entrée), `WriteConsoleA`, `GetCommandLineA`,
relocation d'un pointeur absolu, `HeapAlloc`/`HeapFree`,
`CreateFileA`/`WriteFile`/`ReadFile`, `GetTickCount`/`Sleep` (>= 20 ms),
`ExitProcess(7)`, la fenêtre GUI (`RegisterClassA`, `MessageBoxA`,
`CreateWindowExA` 320x200, `ShowWindow`, `WM_PAINT`), puis le lancement via
le chemin Explorateur. Le code de sortie 7 est propagé et journalisé
(`pe: exit=7` / `win32: ExitProcess code 7`).

La section [4] lance `run /apps/HelloDynamic.exe` : la DLL `HelloDll.dll` est
montée à `0x51000000` avec ses relocations (1) et 3 exports, ses 2 imports
sont liés à `WIN32.DLL`, `DllMain` journalise `pe-dll: DllMain attach`,
`GetProcAddress` résout `DllBanner`, `AddNumbers` et `DllGreet`, le calcul
20 + 22 = 42 et le bandeau relocalisé (`Hello from a dynamically loaded DLL!`)
reviennent du code de la DLL, la fenêtre `Dynamic DLL PE` 320x180 est peinte,
puis `FreeLibrary` appelle `DllMain detach` et libère le module. La capture
réelle de QEMU est écrite dans `captures/pe-dll-01.png`.

La section [5] lance `run /apps/HelloThreads.exe` : un thread spinner
incrémente un compteur pendant que le thread principal dort 40 ms (compteur
> 50), puis 3
workers entrent tour à tour dans une `CRITICAL_SECTION`, journalisent
`worker N in critical section #N tid=...`, dorment dedans, appellent
`ExitThread(101..103)`, et le thread principal les joint par
`WaitForSingleObject` (retours 0 0 0, ordre 1,2,3). Trois threads en
contention sur une seconde section prouvent le blocage réel dans
`EnterCriticalSection`. La fenêtre `Win32 Threads PE` 320x160 affiche les
résultats ; la capture réelle est écrite dans `captures/pe-threads-01.png`.

La section [6] lance `perun /apps/HelloDelay.exe` : le PE porte un vrai
répertoire d'imports retardés (data directory 13) construit par
`tools/assets/make-pe-delay.py` dans les sections réservées `.delay` et
`.diat`. Le journal montre `pe: delay imports 2 from win32.dll for
/apps/HelloDelay.exe at 0x50000000 (1 descriptor)`, la delay IAT est déjà
remplie à l'entrée (`pe-delay: delay IAT before call slot0=1 slot1=1`), le
programme appelle `GetTickCount` par nom et `Sleep` par ordinal 11, puis
sort avec 0. La capture réelle du terminal est `captures/pe-delay-01.png`.

Les sections [7] et [8] prouvent les protections mémoire par le matériel :
`HelloProtect.exe` écrit d'abord un global `.data` (autorisé), puis écrit un
octet dans sa propre fonction `.text` : le CPU lève un page fault ring 3 avec
`cr2` égal à l'adresse exacte imprimée par le programme, et le processus est
terminé par le signal 11 (`user: faulted - back to ring 0 with code -11`).
`HelloNX.exe` saute ensuite dans un tampon `.data` contenant `ret` : le bit
NX (PTE_NX, EFER.NXE) lève un page fault ring 3 au même adresse et le
processus meurt de la même façon. Le bureau et le terminal restent vivants
après les deux fautes, ce qui prouve que les pages sont réellement RX et
RW+NX.

## Limites actuelles

- Un seul programme Win32 à la fois, exécuté de façon synchrone; pas de
  processus concurrents, pas d'`exec` d'un programme Windows vers un autre.
- Threads : 8 maximum par programme, `CreateThread` et `_beginthreadex`
  (pas de `CreateRemoteThread`), préemption timer entre fils, mais pas de
  priorités réelles ; le TLS dynamique (`TlsAlloc`) reste par programme.
- SEH livré en 0.1.692 (basique), 0.1.695 (`RaiseException`), 0.1.702
  (`__finally`, `RtlUnwind`/`RtlUnwindEx`, `CONTINUE_EXECUTION` depuis un
  filtre), 0.1.709 (propagation d'une faute vers les trames appelantes,
  `CONTINUE_SEARCH` propage, `__finally` des trames traversees) et 0.1.716
  (`RtlUnwindEx` lance depuis un filtre : les trames intermediaires sont
  depilees, leurs `__finally` tournent une seule fois, le filtre recupere le
  CONTEXT d'atterrissage et peut reprendre avec `CONTINUE_EXECUTION`) — voir
  « SEH basique » plus bas ; pas de forwarders
  d'export. Le chargement
  dynamique existe (`LoadLibraryA`, `GetProcAddress`, `FreeLibrary`) mais pas
  `LoadLibraryEx`, `GetModuleHandle`, `GetProcAddress` par ordinal renvoie 0
  pour un export absent, et une DLL dynamique peut seulement importer de
  `WIN32.DLL` (pas d'import d'une DLL vers une autre DLL dynamique).
- Pas de compteur de références par module : un `FreeLibrary` démonte la DLL
  immédiatement ; les DLL dynamiques avec un répertoire TLS sont refusées ;
  les appels `DllMain` ATTACH et DETACH passent par le même upcall ring 3 que
  `WM_PAINT`.
- Pas de TLS dynamique (`TlsAlloc`) ; chaque thread a sa copie du bloc TLS
  statique de l'image, et les callbacks TLS ne tournent que pour le thread
  principal au chargement.
- `HeapAlloc` est un compteur croissant dans une fenêtre de 8 Mio (1 Mio avant 0.1.662, pas assez pour jq);
  `HeapFree` ne recycle pas (sauf remise à zéro de la fenêtre à la sortie).
- La boucle de messages est simulée : `WM_PAINT`, `WM_DESTROY` et `WM_QUIT`
  seulement; pas de clavier/souris vers la fenêtre du programme.
- Les fenêtres utilisent la surface raster du shell (une fenêtre du pool du
  bureau) et la police 8x8 du noyau; pas de GDI étendu.
- Les noms de DLL admis sont `win32.dll` (les imports `kernel32.dll`,
  `user32.dll`, `gdi32.dll` des programmes sont fusionnés vers cette DLL) et
  l'image du programme doit être PE32+ AMD64.

## Licence et source

L'idée du découpage — un chargeur PE côté noyau et une `WIN32.DLL` dont les
stubs passent par un appel système — s'inspire du projet
[windows-clone](https://github.com/Egalitarias/windows-clone) de Gary Davies,
distribué sous licence MIT (Copyright (c) 2026 Gary Davies). Le code de
WindClone a été écrit pour ce dépôt; aucun fichier n'a été recopié tel quel.
Les exemples PE et ce document sont sous licence MIT, comme le reste du
projet.

## Erreurs Win32 et DLL système (v0.1.588)

`GetLastError` (API 49) et `SetLastError` (API 50) existent maintenant dans
`win32_api.h` et le runtime. L'état d'erreur est propre au programme et remis
à zéro par `win32_begin()`. Les échecs renseignent un code cohérent avec
Windows : `126` (`ERROR_MOD_NOT_FOUND`) quand `LoadLibraryA` ne trouve pas la
DLL, `127` (`ERROR_PROC_NOT_FOUND`) quand `GetProcAddress` ne trouve pas
l'export, `2` (`ERROR_FILE_NOT_FOUND`) quand `CreateFileA` échoue,
`6` (`ERROR_INVALID_HANDLE`) pour `ReadFile`/`WriteFile` sur un handle
inconnu, `87`/`123` pour un paramètre ou un nom invalide.

`LoadLibraryA("kernel32.dll")`, `"user32.dll"`, `"gdi32.dll"` et
`"win32.dll"` (insensible à la casse, préfixe de répertoire accepté) renvoient
le handle de `WIN32.DLL` (`0x50000000`), comme Windows renvoie un handle vers
sa DLL système. `GetProcAddress` sur ce handle cherche dans la table d'exports
de `WIN32.DLL`, par nom ou par ordinal (l'ordinal est le numéro d'API de
`win32_api.h`, par exemple 12 = `GetTickCount`). `FreeLibrary` sur ce handle
répond 1 et journalise `win32: FreeLibrary system ... ignored` : la DLL
système n'est jamais démontée.

`tests/pe/hello_dynamic.c` vérifie ces chemins (42 -> `SetLastError`/
`GetLastError`, DLL absente -> 126, `kernel32.dll` -> `GetTickCount` par nom
et par ordinal 12, export absent -> 127, fichier absent -> 2, `FreeLibrary`
système -> 1) et `tools/tests/test-pe.py` exige les lignes du journal. Limites
assumées : pas de delay-load à ce stade (livré en 0.1.591) ni de SEH ; les
exports forwarder restent refusés ; les codes d'erreur des autres API ne sont
pas encore tous renseignés.

## Delay-load, relocations et protections mémoire (v0.1.591)

**Imports retardés.** `bind_delay_imports` lit le data directory 13 comme une
suite de descripteurs `IMAGE_DELAYLOAD_DESCRIPTOR` de 32 octets (terminateur
nul). Les champs doivent être des RVA (`Attributes` bit 0 = 1, forme des
éditeurs de liens modernes, PE32+ compris) ; un descripteur à adresses
absolues (ancienne forme VA) est refusé avec
`pe: delay descriptor without RVA attributes`. Pour chaque DLL système admise
(`kernel32.dll`, `user32.dll`, `gdi32.dll`, `win32.dll`), la table INT est
résolue contre les exports de `WIN32.DLL` par nom ou par ordinal avec la même
fonction `resolve_import` que les imports normaux, puis les adresses sont
écrites dans la delay IAT (8 octets par entrée en PE32+) et le handle
`WIN32.DLL` est écrit dans le slot module-handle s'il est non nul. Le
chargement est fait au démarrage du programme (pas d'appel paresseux à
`__delayLoadHelper2`) ; une delay IAT ainsi remplie fonctionne avec un vrai
tableau de delay-load sans fournir de stub `__delayLoadHelper2`.

**Relocations de base.** `relocate_image` applique les blocs de base
relocations (type 3 HIGHLOW et type 10 DIR64, entrées ABSOLUTE ignorées)
quand la base réelle diffère de l'`ImageBase` préférée. C'était déjà le cas
pour `HelloDll.dll` (préférée `0x180000000`, mappée à `0x51000000`, 1
relocation) ; le test réel le vérifie toujours. `HelloDelay.exe` ajoute un
pointeur absolu volatil dans `.data` pour forcer une relocation DIR64 et
être relogé de `0x140000000` à `0x40000000`. Un delta non nul sans table de
relocations est refusé (`needs relocation but has none`).

**Protections mémoire.** Après imports, TLS et liaison, `protect_image`
reconfigure chaque page 4 Kio : `IMAGE_SCN_MEM_WRITE` donne `PTE_WRITE`
(section `.data` : RW), `IMAGE_SCN_MEM_EXECUTE` enlève `PTE_NX` (section
`.text` : RX), toute autre page (en-têtes, trous, sections en lecture seule)
reste sans écriture et avec `PTE_NX`. Une page partagée par deux sections
prend l'union des droits. Le journal résume le résultat :
`pe: memory protections rx=1 rw=4 ro=5 (nx=1)`. Les preuves d'exécution
sont les fautes réelles décrites ci-dessus (écriture `.text` et saut `.data`),
avec `cr2` comparé à l'adresse imprimée par le programme.

Limites : seuls les delay-loads de DLL système sont admis (pas de chargement
paresseux d'une DLL utilisateur via delay-load), les descripteurs VA
(Attributes bit 0 = 0) sont refusés, et une DLL importée uniquement en
delay-load doit déjà être `WIN32.DLL` ; les imports normaux et retardés
partagent la résolution par nom et par ordinal.

## APIs Win32 étendues (lot 0.1.604, livré en 0.1.637)
La table `src/kernel/include/win32_api.h` contient maintenant 179 fonctions (numéros 1 à 179) ; `WIN32.DLL` les exporte toutes par nom et par ordinal égal au numéro. Le chargeur accepte les imports `kernel32.dll`, `user32.dll`, `gdi32.dll`, `winmm.dll` (et `win32.dll`) et les lie tous à `WIN32.DLL`. Liste exacte, générée depuis `win32_api.h` :

### `kernel32.dll` (99 fonctions)
`GetStdHandle`, `WriteConsoleA`, `ExitProcess`, `HeapAlloc`, `HeapFree`, `CreateFileA`, `ReadFile`, `WriteFile`, `CloseHandle`, `GetCommandLineA`, `Sleep`, `GetTickCount`, `LoadLibraryA`, `GetProcAddress`, `FreeLibrary`, `CreateThread`, `ExitThread`, `WaitForSingleObject`, `InitializeCriticalSection`, `EnterCriticalSection`, `LeaveCriticalSection`, `DeleteCriticalSection`, `GetCurrentThreadId`, `CreateMutexA`, `ReleaseMutex`, `CreateEventA`, `SetEvent`, `ResetEvent`, `CreateSemaphoreA`, `ReleaseSemaphore`, `GetExitCodeThread`, `GetLastError`, `SetLastError`, `GetFileSize`, `SetFilePointer`, `GetFileAttributesA`, `DeleteFileA`, `MoveFileA`, `CreateDirectoryA`, `GetCurrentDirectoryA`, `GetTempPathA`, `GetFileType`, `FlushFileBuffers`, `SetEndOfFile`, `FindFirstFileA`, `FindNextFileA`, `FindClose`, `VirtualAlloc`, `VirtualFree`, `VirtualProtect`, `LocalAlloc`, `LocalFree`, `GlobalAlloc`, `GlobalFree`, `GetProcessHeap`, `HeapReAlloc`, `HeapSize`, `GetModuleHandleA`, `GetModuleFileNameA`, `GetCurrentProcess`, `GetCurrentProcessId`, `GetCurrentThread`, `GetEnvironmentVariableA`, `lstrlenA`, `lstrcpyA`, `lstrcmpA`, `lstrcmpiA`, `GetVersion`, `GetTickCount64`, `QueryPerformanceCounter`, `QueryPerformanceFrequency`, `GetSystemTimeAsFileTime`, `GetSystemTime`, `GetLocalTime`, `MultiByteToWideChar`, `WideCharToMultiByte`, `TlsAlloc`, `TlsFree`, `TlsGetValue`, `TlsSetValue`, `SwitchToThread`, `WaitForMultipleObjects`, `GetSystemInfo`, `GetSystemDirectoryA`, `GetEnvironmentStringsW`, `FreeEnvironmentStringsW`, `GetConsoleMode`, `SetConsoleCtrlHandler`, `SetErrorMode`, `DuplicateHandle`, `GetThreadContext`, `SetThreadContext`, `SuspendThread`, `ResumeThread`, `SetUnhandledExceptionFilter`, `SetProcessPriorityBoost`, `GetProcessAffinityMask`, `WriteConsoleW`, `IsDebuggerPresent`.

### `user32.dll` (44 fonctions)
`RegisterClassA`, `CreateWindowExA`, `DefWindowProcA`, `ShowWindow`, `GetMessageA`, `DispatchMessageA`, `MessageBoxA`, `PostQuitMessage`, `UpdateWindow`, `BeginPaint`, `EndPaint`, `GetClientRect`, `InvalidateRect`, `DestroyWindow`, `GetDesktopWindow`, `GetDC`, `ReleaseDC`, `GetWindowRect`, `SetWindowTextA`, `GetWindowTextA`, `EnableWindow`, `MoveWindow`, `SetWindowPos`, `ShowCursor`, `SetCapture`, `ReleaseCapture`, `GetCursorPos`, `SetCursorPos`, `GetAsyncKeyState`, `GetKeyState`, `MessageBeep`, `PeekMessageA`, `TranslateMessage`, `PostMessageA`, `SendMessageA`, `LoadCursorA`, `SetCursor`, `SetTimer`, `KillTimer`, `GetSystemMetrics`, `GetForegroundWindow`, `SetForegroundWindow`, `GetFocus`, `SetFocus`.

### `gdi32.dll` (29 fonctions)
`FillRect`, `TextOutA`, `CreateSolidBrush`, `Rectangle`, `Ellipse`, `Polygon`, `MoveToEx`, `LineTo`, `SetPixel`, `GetPixel`, `CreatePen`, `SelectObject`, `DeleteObject`, `CreateCompatibleDC`, `CreateCompatibleBitmap`, `DeleteDC`, `BitBlt`, `StretchDIBits`, `SetDIBitsToDevice`, `CreateDIBSection`, `GetStockObject`, `FrameRect`, `InvertRect`, `SetBkColor`, `SetTextColor`, `SetBkMode`, `DrawTextA`, `FloodFill`, `GetDeviceCaps`.

### `winmm.dll` (7 fonctions)
`timeGetTime`, `timeBeginPeriod`, `timeEndPeriod`, `joyGetNumDevs`, `joyGetPosEx`, `joyGetPos`, `PlaySoundA`.

### Comportement réel des ajouts 0.1.604

- **Fichiers** (`GetFileSize`, `SetFilePointer`, `GetFileAttributesA`, `DeleteFileA`, `MoveFileA`, `CreateDirectoryA`, `GetCurrentDirectoryA`, `GetTempPathA`, `GetFileType`, `FlushFileBuffers`, `SetEndOfFile`, `FindFirstFileA`, `FindNextFileA`, `FindClose`) : taille et déplacement réels sur le descripteur VFS (`vfs_size`, `vfs_seek`), attributs lus par `vfs_stat` (dossier `0x10`, archive `0x80`, lecture seule), suppression/renommage/création réels, listage réel par `vfs_readdir` (motif ignoré après le dernier `/` : tous les fichiers du dossier sont listés). `FlushFileBuffers` et `SetEndOfFile` répondent 1 sans synchro disque ni troncature : à faire.
- **Mémoire virtuelle et tas** : `VirtualAlloc`/`LocalAlloc`/`GlobalAlloc`/`HeapReAlloc` allouent dans la fenêtre unique de 1 Mio (`PE_HEAP_BASE`, compteur croissant, zéro initial pour `VirtualAlloc`/`*ALLOC` avec ZEROINIT). `VirtualFree`, `LocalFree`, `GlobalFree`, `VirtualProtect` répondent succès sans libérer ni changer les PTE ; `HeapSize` renvoie 0. Une vraie réservation de pages par programme reste à faire.
- **Module, processus, texte, temps** : `GetModuleHandleA` (exe ou DLL système), `GetModuleFileNameA` (chemin de la ligne de commande), processus/thread courants pseudo-handles, `GetEnvironmentVariableA` pour `PATH`, `TEMP`/`TMP`, `SystemRoot`/`WinDir` seulement, `lstrlenA`/`lstrcpyA`/`lstrcmpA`/`lstrcmpiA`, conversion UTF-8/UTF-16 (`MultiByteToWideChar`/`WideCharToMultiByte`, 1024 unités max), `WriteConsoleW` (UTF-16 vers la console), `GetVersion` = 6.2, `GetTickCount64`/`QueryPerformanceCounter` (10 MHz, dérivé du tick 10 ms)/`QueryPerformanceFrequency`, `GetSystemTimeAsFileTime` (base 2026 + uptime), `GetSystemTime`/`GetLocalTime` (date fixe 27/12/2026 + uptime), `TlsAlloc`/`TlsFree`/`TlsGetValue`/`TlsSetValue` (64 slots, par programme, pas par thread), `WaitForMultipleObjects` (sondage actif des événements/sémaphores/mutex/threads, délai respecté), `GetSystemInfo` (AMD64, page 4096, 1 processeur), `GetSystemDirectoryA` = `C:\Windows\System32`, blocs d'environnement UTF-16 statiques, `GetConsoleMode`, `SetConsoleCtrlHandler`, `SetErrorMode`, `DuplicateHandle`, `GetThreadContext`/`SetThreadContext`/`SuspendThread`/`ResumeThread` sans effet, `GetProcessAffinityMask` = 1, `IsDebuggerPresent` = 0.
- **user32** : `GetDC`/`ReleaseDC`/`GetDesktopWindow`, `GetWindowRect`, `SetWindowTextA`/`GetWindowTextA`, `EnableWindow`, `MoveWindow`/`SetWindowPos`, `ShowCursor` (compteur), `GetCursorPos`/`SetCursorPos` (vraie souris PS/2 via `mouse_x/y` et `mouse_warp`), `GetAsyncKeyState`/`GetKeyState` (clavier PS/2 réel par scancode set 1, boutons souris pour `VK_LBUTTON`/`RBUTTON`/`MBUTTON`, modificateurs Ctrl/Maj), `SetCapture`/`ReleaseCapture` (active la capture relative réelle `mouse_capture` et journalise), `MessageBeep`, `PeekMessageA`/`PostMessageA`/`SendMessageA` (file de 8 messages postés, `WM_PAINT`, `WM_TIMER`, `WM_QUIT` ; `SendMessageA` fait un upcall pour `WM_PAINT`/`WM_DESTROY`), `TranslateMessage`, `LoadCursorA`/`SetCursor`, `SetTimer`/`KillTimer` (8 timers, `WM_TIMER` réel dans la file), `GetSystemMetrics` (écran 1024×768), `GetForegroundWindow`/`SetForegroundWindow`/`GetFocus`/`SetFocus`. La file ne reçoit pas encore `WM_KEYDOWN`/`WM_MOUSEMOVE` automatiquement : un jeu sonde `GetAsyncKeyState`/`GetCursorPos` ou `SetCapture` + `GetCursorPos`.
- **gdi32** : la surface d'une fenêtre Win32 reste 320×200 maximum (tampon `st.raster`). `Rectangle`, `Ellipse`, `Polygon` (remplissage par test d'appartenance entier), `MoveToEx`/`LineTo` (Bresenham), `SetPixel`/`GetPixel`, `CreatePen`, `SelectObject` (pinceau `0x01000000|couleur`, stylo `0x02000000|couleur`), `DeleteObject`, `CreateCompatibleDC`/`DeleteDC`/`CreateCompatibleBitmap`, `CreateDIBSection` (24 ou 32 bpp, alloué dans le tas, `ppvBits` réel), `BitBlt` (`SRCCOPY` d'un DC mémoire vers une fenêtre ou copie interne), `StretchDIBits`/`SetDIBitsToDevice` (8/16/24/32 bpp, étirement plus proche voisin, bitmap bas-en-haut et haut-en-bas), `GetStockObject`, `FrameRect`, `InvertRect`, `SetBkColor`/`SetTextColor`/`SetBkMode`, `DrawTextA` (gauche/droite/centré, une ligne), `GetDeviceCaps` (HORZRES/VERTRES/BITSPIXEL/PLANES). `FloodFill` répond 0 (non implémenté). Pas de vrai `SaveDC`/`RestoreDC` ni de polices.
- **winmm** : `timeGetTime` (millisecondes reelles PIT, voir 0.1.709), `timeBeginPeriod`/`timeEndPeriod` (sans effet), `joyGetNumDevs` = 0, `joyGetPos`/`joyGetPosEx` = 167 (`JOYERR_UNPLUGGED`) car WindClone n'a pas de pilote HID/manette, `PlaySoundA` = 1 sans jouer de son. Aucun DirectDraw/Direct3D n'est fourni : les jeux qui importent `ddraw.dll`/`d3d8.dll`/`d3d9.dll` sont refusés par le chargeur (`pe: unsupported DLL`).
- **dinput8** (lot 0.1.709, 22 fonctions, API 442 a 463) : `DirectInput8Create` et les methodes COM `IDirectInput8` (`QueryInterface`, `AddRef`, `Release`, `CreateDevice`, `EnumDevices`) et `IDirectInputDevice8` (`GetCapabilities`, `GetDeviceState`, `GetDeviceData`, `SetDataFormat`, `SetCooperativeLevel`, `Acquire`, `Unacquire`, `Poll`, `GetProperty`, `SetProperty`, `EnumObjects`, `GetDeviceInfo`, `GetObjectInfo`). Objets et vtables dans le tas utilisateur, chaque slot COM pointe un thunk sur la page de thunks utilisateur (0x65000800) qui entre par `SYS_WIN32`. Deux peripheriques seulement : `GUID_SysKeyboard` (etat 256 octets, `DIK` = scancode set 1, octet 0x80 si touche enfoncee via `keyboard_scancode_down`) et `GUID_SysMouse` (`DIMOUSESTATE` : `lX`/`lY` relatifs reels via `mouse_take_delta`, `lZ` = molette x 120, octets boutons 0x80 ; `Acquire`/`Unacquire` activent/desactivent `mouse_capture`). `GetDeviceData` sur la souris produit des `DIDEVICEOBJECTDATA` 16 octets (offsets 0=X, 4=Y, 8=Z, 12..=boutons, horodatage `timeGetTime`, sequence croissante) a partir des mouvements, molette et transitions de boutons accumules. Journal : `win32: DirectInput8Create version=0x... obj=0x...`, `win32: dinput CreateDevice kbd|mouse obj=0x...`, `win32: dinput acquire kbd|mouse`, `win32: dinput kbd state down=N first=0x...`, `win32: dinput mouse state dx=... dy=... wheel=... btn=...`, `win32: dinput mouse data n=... dx=... dy=... wheel=... btn=...`, `win32: dinput release kbd|mouse`. Lot 0.1.716 : manette USB HID reelle derriere DirectInput8. Pilote noyau `src/kernel/drivers/uhci.c` (en-tete `uhci.h`) : controlleur UHCI PCI 8086:7020 en mode polling (liste de trames 4 Kio, QH de controle, QH d'interruption par peripherique), enumeration USB standard (reset de port, GET_DESCRIPTOR device/config, SET_ADDRESS, SET_CONFIGURATION, HID SET_IDLE, GET_DESCRIPTOR rapport 0x22, chaines), analyseur de descripteur HID (boutons page 0x09, axes generiques 0x30..0x35 avec taille, signe et min/max logiques), rapports d'entree interrupt IN relus par `usbhid_poll()` et `usbhid_gamepad_state()`. Journal : `usb: uhci 8086:7020 io=0x... fl=0x...`, `usb: port 1 connected`, `usb: device vid=0x... pid=0x... addr=...`, `usb: HID gamepad ep_in=0x81 mps=8 report=8 bytes=54 buttons=12 axes=6 interval=10 product='USB HID Gamepad'`, `usb: gamepad report x=... y=... z=... rx=... ry=... rz=... buttons=0x...`, `usb: ready gamepads=1`. Cote DirectInput8 : `GUID_Joystick` (`6F1D2B70-D5A0-11CF-BFC7-444553540000`) cree un objet `kind = 3` qui n'existe que si une manette USB HID est presente (`DIERR_DEVICENOTREG` sinon) ; `EnumDevices(DI8DEVCLASS_GAMECTRL, callback, ref, flags)` alloue un `DIDEVICEINSTANCEA` de 560 octets dans le tas utilisateur (`dwSize`, `guidInstance`/`guidProduct` = `GUID_Joystick`, `dwDevType = DI8DEVTYPE_GAMEPAD` 0x14, noms UTF-16 « Manette USB HID » et « Manette USB HID (UHCI) ») et appelle le callback en ring 3 via l'upcall `CB_ENUM_DEV` ; le callback rend une valeur non nulle pour continuer, zero pour arreter. `GetCapabilities` rend `dwDevType = 0x14`, `dwAxes = 6`, `dwButtons = 12` ; `GetDeviceState` remplit un `DIJOYSTATE` de 80 octets : `lX..lRz` = octet d'axe 0..255 x 257 (0..65535), `rgdwPOV` = -1 (centre), `rgbButtons[0..11]` = 0x80 si le bit du rapport est a 1, le reste a 0 ; `GetDeviceData` produit les transitions d'axes (offsets 0..20) et de boutons (offsets 48..59) en `DIDEVICEOBJECTDATA` 16 octets ; `Poll`/`Acquire`/`GetDeviceState` appellent `usbhid_poll()`. Journal : `win32: dinput EnumDevices gamepad idx=... vid=0x1209 pid=0x1 obj=...`, `win32: dinput CreateDevice gamepad obj=...`, `win32: dinput acquire gamepad`, `win32: dinput gamepad state x=... y=... z=... rx=... ry=... rz=... buttons=0x...`, `win32: dinput gamepad data n=... buttons=0x...`, `win32: dinput release gamepad`. Exemple `HelloPad.exe` (`tests/pe/hello_pad.c`, section 6 de `tools/tests/test-pe-seh.py`, capture `captures/pe-pad-01.png`) : la manette virtuelle est fournie par QEMU `usb-redir` branche sur `tools/tests/usb_gamepad.py` (serveur de protocole usbredir qui repond aux requetes de controle et envoie les rapports d'entree de 8 octets : 12 boutons + 4 bits de remplissage + 6 axes). Limites : pas de manette ni de volant autres que ce HID gamepad (un seul modele, 6 axes + 12 boutons, pas de POV ni de curseurs), `EnumObjects` et `GetObjectInfo` repondent DI_OK sans callback, `DIGDD_PEEK` ignore, pas de force feedback ni d'effets (aucun `IDirectInputEffect`), pas de re-enumeration apres debranchement, un seul clavier, une seule souris et une seule manette utiles (4 objets au total).
- **Minuteries precises** (lot 0.1.709) : `timer_us()`/`timer_ms()` dans `src/kernel/drivers/timer.c` lisent le compteur 8254 verrouille (`outb(0x43, 0)` puis `inb(0x40)` lo/hi) et ajoutent la fraction de periode ecoulee au compteur d'IRQ0 : resolution microseconde au lieu du tick de 10 ms. `GetTickCount`, `GetTickCount64`, `timeGetTime` et `GetSystemTimeAsFileTime` l'utilisent ; `QueryPerformanceCounter` reste a 10 MHz (`timer_us()*10`). `GetSystemTime`/`GetLocalTime` restent a la seconde (date fixe).
- **Preuves** : exemple `tests/pe/hello_win32.c` (`HelloWin32.exe`) et section [9] de `tools/tests/test-pe.py` : fichiers (taille 13, seek 6, lecture, attributs), find/move/mkdir/delete, `VirtualAlloc`/`LocalAlloc`/TLS, chaînes et UTF-16, horloges (fréquence 10 MHz, année 2026), joystick non branché (167), fenêtre 300×190, curseur/capture, formes GDI, `CreateDIBSection`+`BitBlt`, `StretchDIBits`, `SetTimer`/`WM_TIMER`.

## Exécutables libres réels et APIs étendues (lot 0.1.605, livré en 0.1.637)

Pour faire tourner de vrais programmes Go/Windows, la table `win32_api.h`
passe de 179 à 249 fonctions (ids 180 à 249) et le runtime gagne un
allocateur `VirtualAlloc` réel, une page `KUSER_SHARED_DATA`, un TEB de deux
pages avec ses `TlsSlots` à `gs:[0x1480]`, et `IA32_GS_BASE` pointé sur le TEB
même sans répertoire TLS PE.

### Nouvelles APIs (liste exacte, par DLL)

- **kernel32** : `VirtualQuery`, `LoadLibraryW`, `LoadLibraryExA`,
  `LoadLibraryExW`, `CreateWaitableTimerExW`, `SetWaitableTimer`,
  `CreateIoCompletionPort`, `GetQueuedCompletionStatusEx`,
  `PostQueuedCompletionStatus`, `AddVectoredExceptionHandler`,
  `AddDllDirectory`, `AddVectoredContinueHandler`, `GetSystemDirectoryW`,
  `GetCommandLineW`, `SetFileCompletionNotificationModes`,
  `GetEnvironmentVariableW`, `GetFileInformationByHandleEx`,
  `GetConsoleOutputCP`, `SetConsoleOutputCP`, `GetConsoleCP`.
- **advapi32** : `SystemFunction036` (`RtlGenRandom`, remplissage pseudo-aléatoire
  xorshift64* ; ce n'est pas un générateur cryptographique).
- **ntdll** : `NtWaitForSingleObject` (retourne `STATUS_SUCCESS`),
  `RtlGetCurrentPeb` (rend `PE_PEB_BASE`), `RtlGetNtVersionNumbers`
  (10.0, build 19045).
- **ws2_32** (46 fonctions, stubs sans pile réseau) : `WSAGetOverlappedResult`,
  `WSAStartup`, `WSACleanup`, `WSAGetLastError`, `WSASocketW`, `WSASend`,
  `WSARecv`, `WSARecvFrom`, `WSASendTo`, `WSAIoctl`, `WSAEventSelect`,
  `WSAEnumNetworkEvents`, `WSAWaitForMultipleEvents`, `WSACreateEvent`,
  `WSACloseEvent`, `WSAResetEvent`, `WSASetEvent`, `closesocket`,
  `WSAConnect`, `WSAAccept`, `WSAPoll`, `getsockopt`, `setsockopt`,
  `ioctlsocket`, `bind`, `listen`, `accept`, `connect`, `getpeername`,
  `getsockname`, `select`, `htons`, `ntohs`, `htonl`, `ntohl`,
  `GetAddrInfoW`, `FreeAddrInfoW`, `GetAddrInfoExW`, `getaddrinfo`,
  `freeaddrinfo`, `inet_addr`, `inet_ntoa`, `gethostname`,
  `WSAStringToAddressW`, `WSAAddressToStringW`, `WSAEnumProtocolsW`.
  `WSAStartup` réussit (version demandée recopiée), `WSAGetLastError` rend
  la dernière erreur, `htons`/`htonl` inversent réellement les octets,
  `gethostname` rend `windclone` ; tout le reste échoue avec
  `WSAEOPNOTSUPP` (10045) ou `WSAHOST_NOT_FOUND` (11001) : pas de sockets.

### Comportement réel ajouté

- **Mémoire virtuelle** : `VirtualAlloc` distingue réservation (`MEM_RESERVE`)
  et engagement (`MEM_COMMIT`). Réservations : arène basse 0x71000000 (petites)
  et arène 0x20000000–0x40000000 (512 Mio pour la réserve `page summary` de
  Go), plus adresses hautes explicites entre 4 Gio et 16 Tio (Go réserve ses
  arènes vers 0xc000000000). `VirtualFree` libère les pages engagées par
  plage. Le fence des pointeurs Win32 est `WIN32_ADDR_LIMIT` (16 Tio) dans
  `u_ok` ; le chargeur ELF garde `USER_ADDR_LIMIT` à 2 Gio.
- **VirtualQuery** : remplit `MEMORY_BASIC_INFORMATION` (48 octets) pour
  l'image PE, le tas, les arènes, les piles des threads Win32 (plage
  0x70000000 + slot × 0x40000, `AllocationBase` = début du slot), la pile
  principale, la page `KUSER_SHARED_DATA` et les zones libres.
- **KUSER_SHARED_DATA** : page mappée en lecture seule à `0x7FFE0000`, avec
  `InterruptTime` (0x008), `SystemTime` (0x014, 2026-12-27 00:00 UTC),
  `NtMajorVersion`/`NtMinorVersion` = 10.0, build 19045, architecture 9,
  `C:\Windows` dans `NtSystemRoot`.
- **DLL système** : `advapi32.dll`, `ntdll.dll`, `ws2_32.dll` et les noms sans
  suffixe `.dll` (`kernel32`, `user32`, …) sont admis comme alias de
  `WIN32.DLL`.
- **Fichiers/process** : `LoadLibraryExA/W` accepte les mêmes chemins que
  `LoadLibraryA/W` (les drapeaux sont ignorés) ; `GetCommandLineW` construit
  la ligne de commande UTF-16 ; `GetEnvironmentVariableW` connaît `PATH`,
  `TEMP`, `TMP`, `SystemRoot`, `windir`, `ComSpec`, `PATHEXT`, `OS`, `HOME`,
  `USERPROFILE` (sinon `ERROR_ENVVAR_NOT_FOUND` = 203) ; `GetSystemDirectoryW`
  rend `C:\Windows\System32` ; `GetConsoleOutputCP`/`GetConsoleCP` = 65001 ;
  `CloseHandle` accepte aussi les événements, threads et le faux port IOCP.
- **Stubs honnêtes** : `AddVectoredContinueHandler`,
  `AddDllDirectory`,
  `SetFileCompletionNotificationModes` rendent 1 sans effet ;
  `CreateIoCompletionPort` rend `0x7100`, `GetQueuedCompletionStatusEx`
  échoue avec `WAIT_TIMEOUT` (258) et `PostQueuedCompletionStatus` rend 1 ;
  `CreateWaitableTimerExW` crée un événement immédiatement signalé et
  `SetWaitableTimer` le signale ; `GetFileInformationByHandleEx` échoue
  (`ERROR_INVALID_FUNCTION`).
- **Limites du chargeur** : `PE_MAX_IMAGE` et `PE_MAX_FILE` passent de 4/8 Mio
  à 16 Mio pour accepter les binaires Go ; `setup_tls` mappe toujours TEB
  (2 pages) et PEB, même sans TLS PE.

### Vrais .exe testés (résultats réels)

- **fzf 0.60.3** (Go, MIT, `resources/freeware/fzf.exe`) : passe.
  `perun /apps/fzf.exe --version` affiche `0.60.3 (0012183e)` et sort avec
  `pe: exit=0`. Blocages corrigés dans l'ordre : image > 4 Mio, `VirtualQuery`,
  TEB `gs:[0x1480]`, `IA32_GS_BASE` sans TLS PE, `advapi32!SystemFunction036`,
  alias `ntdll`/`ws2_32`, `VirtualAlloc` 512 Mio + arènes hautes,
  `KUSER_SHARED_DATA`, `VirtualQuery` des piles de threads, noms de DLL sans
  `.dll`, `GetSystemDirectoryW`, `GetCommandLineW`,
  `GetEnvironmentVariableW`, `GetConsoleOutputCP`, `GetConsoleOutputCP` et
  `WriteConsoleW`.
- **jq 1.7.1** (C, MIT, `resources/freeware/jq.exe`) : passe depuis 0.1.662.
  `perun /apps/jq.exe --version` affiche `jq-1.7.1` sur la console et sort avec
  `pe: exit=0`. Ajouts : `KERNEL32.dll!AreFileApisANSI` et les 14 fonctions
  kernel32 importées, les 13 DLL `api-ms-win-crt-*.dll` / `ucrtbase.dll`
  reconnues dans `pe_dll_known()` et `win32_system_dll`, `SHLWAPI.dll`
  (`PathIsRelativeA`), et une UCRT maison dans `src/kernel/compat/win32/win32_ucrt.h`
  (150 fonctions, ids 259..429) : tas, chaînes, fichiers `_stat64`/`_fstat64`/
  `_fullpath`, stdio (`__acrt_iob_func`, `__stdio_common_vfprintf`/
  `vsprintf`, `fwrite`/`fputc`, `_write`, `_setmode`), environnement, locale,
  temps/`strftime`, runtime CRT (`_initterm` qui appelle réellement les
  initialiseurs via l'upcall `CB_INITTERM`, `_crt_atexit`, `exit` loggé,
  `_beginthreadex`), maths dans `src/kernel/compat/win32/win32_math.c` (seul objet
  noyau compilé avec `-msse2 -mfpmath=sse`, XMM sauvés/restaurés par
  `fxsave64`/`fxrstor64`, échange de bits `uint64_t` uniquement).
- **Preuve** : `tools/tests/freeware-test.py` sur l'ISO, captures
  `captures/freeware-fzf-01.png`, `captures/freeware-shfmt-01.png`,
  `captures/freeware-jq-01.png` (`--version`) et `captures/freeware-jq-02.png`
  (`jq -n 41+1` affiche `42` et sort avec `pe: exit=0`).

## Troisième exécutable libre réel (lot jeux 0.1.637)

`resources/freeware/shfmt.exe` (shfmt v3.7.0, mvdan/sh, BSD-3-Clause, source et
licence dans `resources/freeware/`) est testé par `tools/tests/freeware-test.py` :
`perun /apps/shfmt.exe --version` doit afficher `v3.7.0` et sortir avec le code
0. Les APIs Win32 ajoutées pour Go et les fichiers/dossiers (déjà listées dans les
sections précédentes) suffisent ; `jq.exe` passe depuis 0.1.662 grace a l'UCRT.

## Quatrieme executable libre reel : Snake (lot jeux 0.1.662, issue #103)

`resources/freeware/snake.exe` est un vrai jeu Windows graphique en assembleur
x86-64 NASM (`snake.asm`, depot libre Anames-dex/Snake-Made-in-Assembly,
licence MIT, source et licence dans `resources/freeware/`). Compile localement
avec nasm et `x86_64-w64-mingw32-gcc -nostdlib -mwindows -Wl,--image-base,0x40000000
-lkernel32 -luser32 -lgdi32 -e main`. Imports : GDI (16), USER32 (18),
KERNEL32 (3), zero CRT.

APIs Win32 ajoutees pour ces binaires (total 430, ids 1..430 dans
`src/kernel/include/win32_api.h`, `Win32.dll` regeneree par
`tools/make-win32-dll.py`) :
- **user32** : `RegisterClassExA`, `LoadIconA`, `AdjustWindowRectEx` ;
  `WM_CREATE` (0x0001) est poste a la creation de fenetre ;
  `WM_KEYDOWN` (0x0100) est livre depuis le clavier PS/2 reel
  (`keyboard_take_raw`, set-1 + E0 fleches, table scancode -> VK) ;
  `GetMessageA` attend reellement (boucle avec interruptions actives, timers
  et messages clavier), sert `WM_TIMER`/`WM_PAINT` (`InvalidateRect` remet
  `paint_posted` a 0), bloque tant qu'un timer est actif et garde l'ancien
  contrat pour les exemples sans timer (WM_QUIT apres une seconde d'inactivite).
- **gdi32** : `CreateFontA` (handle police `0x04000000`), `RoundRect`,
  `SelectObject` accepte la police, `CreateCompatibleBitmap` en DC memoire
  `0x05000000` ; `DrawTextA`/`FillRect`/`BitBlt` peignent dans le raster
  `st.raster` (capacite portee a 520x616, `RASTER_MAX_H` du shell a 640 ; la
  fenetre Snake recoit 548x660 dans `wm_open_program`).
- **kernel32** : 14 fonctions demandees par jq (`AreFileApisANSI` retenu etc.).
- **ucrt** : 150 fonctions (ids 259..429) + `RemoveVectoredExceptionHandler`
  (id 430) ; maths SSE dans `win32_math.c`.

Scenario dedie : `tools/tests/snake-test.py` (lance dans QEMU via
`perun /apps/snake.exe`, verifie `RegisterClassExA SnakeAsmWndClass`,
`CreateWindowExA hwnd 0x1 520x616 title 'Snake'`, livre Espace par le clavier
PS/2 -> `WM_KEYDOWN` -> `win32: SetTimer id 1 every 105 ms`, capture la
fenetre peinte par le GDI de snake, puis verifie `pe: exit=0`). Captures :
`captures/freeware-snake-01.png` et `captures/freeware-snake-02.png`.

Scenarios jeux rejoues sur l'ISO finale 0.1.662 : `test-pe.py`,
`freeware-test.py`, `snake-test.py`, `doom-test.py` (gere la demo
d'attraction Freedoom avant E1M1), `games-test.py`, `games-save-test.py`,
`gameinput-test.py`, tous verts.

## jq 1.7.1 : panne initiale, correctifs et preuve (0.1.662)

Avant l'UCRT de 0.1.662, `perun /apps/jq.exe --version` et
`echo '{}' | perun /apps/jq.exe .` ne lancaient pas jq : le chargeur refusait
l'import `KERNEL32.dll!AreFileApisANSI`, puis les DLL `api-ms-win-crt-*.dll`
et `ucrtbase.dll` n'etaient pas reconnues (voir la ligne Issue #78 de
`docs/dev/COORDINATION.md`). L'UCRT maison (`win32_ucrt.h`, ids 259..429) et
l'alias des DLL CRT ont supprime ces refus ; jq affiche alors `jq-1.7.1` et
sort avec `pe: exit=0`.

Pour qu'un filtre s'evalue vraiment, deux corrections ont ete faites apres
la premiere version du lot :
- le tas Win32 passe de 1 Mio a 8 Mio (`PE_HEAP_SIZE`, 0x60000000..0x60800000) :
  avec 1 Mio, `jq -n 41+1` echouait sur `ucrt: alloc failed 1024` puis
  `jq: error: cannot allocate memory` et sortait avec le code 3 ;
- `_isatty` rend 0 : la console WindClone ne traite pas les codes ANSI, et
  jq colorait `42` avec `ESC[0;39m` quand `_isatty` repondait 1.

Preuve executee sur l'ISO 0.1.662 reconstruite : `tools/tests/freeware-test.py`
est vert (fzf, shfmt, jq `--version`, jq `-n 41+1` -> `42`, deux `pe: exit=0`),
avec les captures `captures/freeware-jq-01.png` et
`captures/freeware-jq-02.png`. Limites restantes : l'entree fichier de jq
passe par `_wfopen`/`_open`/`fread`/`fgets`, qui restent des stubs (0 ou -1),
et le stdin des pipes du shell n'est pas relie aux programmes `perun` ;
`jq --version` et les filtres autonomes `-n` fonctionnent, mais pas encore
`echo '{}' | jq .` ni `jq . fichier.json`.

## Lot jeux et compatibilite .exe 0.1.685 : UCRT stdio, CPong, minigzip, 10 stubs

Version 0.1.685. Total des APIs Win32/UCRT : 439 fonctions (ids 1..439 dans
`src/kernel/include/win32_api.h`, `WIN32_API_COUNT 439`, DLL regeneree par
`tools/assets/make-win32-dll.py`).

### UCRT : fichiers et flux stdin reels (jq)

Les stubs `_wfopen`, `_open`, `fread` et le stdin des pipes sont remplaces par
de vrais flux dans `src/kernel/compat/win32/win32_ucrt.h` :
- `fopen`/`_wfopen` (conversion UTF-16 -> UTF-8) ouvrent le chemin normalise
  via `vfs_open_flags` (`r`/`w`/`a`, `+`, `b`) et creent un `FILE*` UCRT
  (fd, eof, err, owned) ; log `ucrt: fopen '<path>' mode '<mode>'`.
- `fread`, `fgets`, `getc`, `fwrite`, `fputc`, `fclose`, `feof`, `ferror`,
  `clearerr`, `fflush`, `fileno`, `_read`, `_write`, `_open`, `_close`,
  `_lseeki64`, `_fdopen`/`fdopen`, `_get_osfhandle`, `_fstat64` (taille reelle),
  `unlink`, `strcat`, `setmode` (sans effet), `__mingw_vfprintf` (id 437).
- stdin (fd 0) d'un programme `perun` : si le shell a un tube (`|`),
  `ucrt_fd_read` lit le tampon du tube (`shell_pipe_read`) ; sinon il lit
  l'entree du shell (`shell_input_read`) puis rend EOF.
- `fgets`/`getc`/`fputc` passent par des buffers noyau (`ucrt_fd_read_k`,
  `ucrt_fd_write_k`) : un octet sur la pile noyau n'est pas dans la fenetre
  utilisateur et `u_read`/`u_write` le refusent, ce qui mettait `ferror` a 1
  et faisait sortir jq avec le code 2.
- Preuve QEMU (`tools/tests/freeware-test.py`, ISO 0.1.685) : jq 1.7.1
  `--version` -> `jq-1.7.1`, `-n 41+1` -> `42`,
  `type /tmp/jqtest.json | perun /apps/jq.exe .` -> `"windclone": "ok"` et
  `"n": 7`, `type /tmp/obj.json | perun /apps/jq.exe .` -> `{}` (equivalent de
  `echo '{}' | jq .`), `perun /apps/jq.exe . /tmp/jqtest.json` -> meme objet ;
  tous `pe: exit=0`. Captures `captures/freeware-jq-01..05.png`.

### Les 10 stubs les plus bloquants implementes

Liste etablie a partir des imports non resolus de vrais binaires libres
(jq, fzf, shfmt, CPong, minigzip) et des jeux Win32 :
1. `_fdopen`/`fdopen` (recuperer un `FILE*` depuis un fd, stdout=console) ;
2. `_read` (id 431, fd, fichiers et stdin) ;
3. `_lseeki64` (id 432, position dans un fichier) ;
4. `_close` (ferme le fd VFS) ;
5. `_fstat64` (taille reelle du fichier dans `struct stat64`) ;
6. `_get_osfhandle` (rend le vrai handle/numerique de fd) ;
7. `SetEndOfFile` (troncature reelle par `vfs_ftruncate`, log
   `win32: SetEndOfFile size N`) ;
8. `GetFileType` (CHAR pour 0/1/2, DISK pour un fichier) ;
9. `PeekMessageA` + `WM_KEYUP` (pompe clavier PS/2 reelle, retrait reel,
   `WM_KEYUP` lparam 0xC0000001, log `win32: WM_KEYDOWN/WM_KEYUP <vk>`) ;
10. `FloodFill` (remplissage scanline reel, log `win32: FloodFill N pixels`).
Ajouts UCRT necessaires au passage : `fopen` (433), `fileno` (434), `unlink`
(435), `strcat` (436), `__mingw_vfprintf` (437), `setmode` (438), `fdopen`
(439), plus `vfs_ftruncate` dans `src/kernel/fs/vfs.c`.
`PeekMessageA` attend un tick avec interruptions actives quand aucun message
n'est pret, peint une frame du compositeur (`win32_pump_desktop`) si une
surface ou une animation le demande, pour qu'une boucle de jeu synchrone ne
fige pas l'ecran.

Stubs encore bloquants non faits : `qsort`/`bsearch` (rappel utilisateur =
upcall), `_popen`/`_pipe`/`CreatePipe`, `CreateFileMappingA`/`MapViewOfFile`,
`GetEnvironmentStringsA`/`FreeEnvironmentStringsA`, `_stat64` des dossiers,
`GetStockObject`/`CreateDIBSection` GDI.

### CPong : quatrieme jeu .exe graphique libre

`resources/freeware/pong.exe` (19274 octets, sha256
`7ffc8cf9b5e4728a7d027a02f54604da93e36505d3d48434e3991e5d034d0970`) est
compile depuis `resources/freeware/pong/main.c` + `main.h` (CPong,
BadAcronym/CPong, GPL-3.0, source copiee dans `resources/freeware/pong/`) avec
mingw-w64 `-ffreestanding -O2 -mno-red-zone -DNDEBUG`, un petit `crt.c`
(`WinMainCRTStartup` -> `WinMain` -> `ExitProcess`) et `build/libwin32.a` ; le
stub XInput retourne 1167 (`ERROR_DEVICE_NOT_CONNECTED`) car aucun moteur
XInput n'existe dans WindClone.
Scenario `tools/tests/pong-test.py` (ISO 0.1.685) : `perun /apps/pong.exe`,
`win32: RegisterClassA CPongClass`, `CreateWindowExA hwnd 0x1 520x616 title
'CPong'`, animation open terminee, touches reelles W/S/haut/bas livrees
(`WM_KEYDOWN 87/83/38/40` puis `WM_KEYUP`), score imprime par
`__mingw_vfprintf` (`player1: N, player2: M`), captures avant/apres W
differentes (`captures/freeware-pong-01..03.png`) : fenetre CPong visible,
raquettes, balle, ligne centrale. Test vert : `PONG TEST OK`.

### minigzip (zlib 1.3.1) : test de bout en bout

`resources/freeware/minigzip.exe` (79232 octets, sha256
`12d133267f337ed5200b49f1e75d12c3e46baf43a840f00b36049525e90e3727`) est
compile depuis zlib 1.3.1 (`resources/freeware/zlib-1.3.1-source.tar.gz`,
licence zlib dans `zlib-LICENSE.txt`) : `adler32 crc32 deflate inflate inffast
inftrees trees zutil test/minigzip.c` avec `-ffreestanding
-DNO_snprintf -DNO_vsnprintf -DZ_SOLO`, `resources/freeware/minigzip-crt.c`
(`mainCRTStartup` -> `main` -> `ExitProcess`, `__main` vide) et
`build/libwin32.a` (imports `WIN32.dll`).
Scenario `tools/tests/minigzip-test.py` (ISO 0.1.685) : `copy
/tmp/hello-src.txt /tmp/hello.txt` (5312 octets, 64 lignes),
`perun /apps/minigzip.exe /tmp/hello.txt` cree `/tmp/hello.txt.gz` (259
octets gzip) et supprime l'original (`type` -> `shell: type no such file`),
`perun /apps/minigzip.exe -d /tmp/hello.txt.gz` recree `/tmp/hello.txt`
(`fopen` `wb`, `pe: exit=0`), `type /tmp/hello.txt` rend les 64 lignes
attendues. Test vert : `MINIGZIP TEST OK`. Captures
`captures/freeware-minigzip-01..03.png`.
## SEH basique (lot jeux/.exe 0.1.692, issue #110)

Le runtime Win32 traite maintenant les fautes de ring 3 comme des exceptions
Windows au lieu de terminer le programme tout de suite. Le point d'entrée est
`win32_exception()` (`src/kernel/kernel/win32.c`, appelé par `idt.c` avant le
vidage « CPU EXCEPTION ») ; le décodage pur est dans
`src/kernel/include/win32_seh.h` (test hôte `tests/cxx/win32_seh_test.c`,
cible `make test-cxx`).

Codes et vecteurs : division par zéro (vecteur 0) -> `0xC0000094` (SIGFPE),
accès invalide (vecteurs 13/14, `CR2`) -> `0xC0000005` (SIGSEGV) avec
`NumberParameters=2`, `ExceptionInformation[0]` = 1 (écriture) ou 0 (lecture) et
`[1]` = adresse fautive, instruction illégale (6) -> `0xC000001D`, breakpoint
(3) -> `0x80000003`, débordement (4) -> `0xC0000095`, privilège (13) ->
`0xC0000096`. S'ils ne sont pas capturés, le programme finit proprement avec
`pe: exception unhandled code=... rip=...` et le signal Unix correspondant
(`user: faulted - back to ring 0 with code -8|-11|-4`), sans bloquer la machine.

Ordre de recherche, comme Windows : (1) filtres vectorisés
(`AddVectoredExceptionHandler(first, handler)`, jusqu'à 4, `first` = tête de
liste, `RemoveVectoredExceptionHandler` rend 1 et retire l'entrée ; handler
appelé en ring 3 avec `EXCEPTION_POINTERS*`, `EXCEPTION_CONTINUE_EXECUTION` =
-1 reprend le `CONTEXT` modifié, `EXCEPTION_CONTINUE_SEARCH` = 0 continue) ;
(2) tables de portée `__try`/`__except` : lecture du `.pdata` (`RUNTIME_FUNCTION`)
et de `.xdata` (`UNWIND_INFO`, `UNW_FLAG_EHANDLER`), reconnaissance de
`__C_specific_handler` (export kernel32, id 346) y compris ses thunks
`jmp [rip+...]` (`FF 25`), `jmp rel32` (`E9`) et `mov rax, imm64` (`48 B8`),
déroulement virtuel du prologue (`ALLOC_SMALL`, `ALLOC_LARGE`, `PUSH_NONVOL`,
`SET_FPREG`) pour calculer `EstablisherFrame`, parcours de la table de portée et
appel du filtre en ring 3 avec `(EXCEPTION_POINTERS*, EstablisherFrame)` ;
`EXCEPTION_EXECUTE_HANDLER` = 1 saute à `JumpTarget` avec `RSP = EstablisherFrame`
(les piles locales ne sont pas déroulées plus finement) ; (3) filtre non géré
(`SetUnhandledExceptionFilter`, rend l'ancien filtre) : -1 reprend via le
`CONTEXT`, toute autre valeur termine proprement. Un second passage dans le même
programme (exception non gérée) termine ; une faute dans le filtre lui-même est
refusée (`win32: seh unwind unsupported`).

Journal série : `win32: exception code=... vector=... rip=... cr2=...`,
`win32: seh pdata hit rip=... establisher=...`, `win32: seh veh call`,
`win32: seh filter call`, `win32: seh uef call`, `win32: seh except rip=... -> ...
rsp=...`, `win32: seh veh continued rip=...`, `win32: seh uef continued rip=...`,
`pe: exception unhandled code=... rip=...`.

Exemple réel : `tests/pe/hello_seh.S` + `tests/pe/hello_seh.c` produisent
`HelloSeh.exe` (division par zéro vue d'abord par un filtre vectorisé qui
corrige `RAX`/`RIP`, puis `__try`/`__except` qui capturent division par zéro et
écriture à `0x10`, puis filtre non géré qui reprend, puis retrait du filtre
vectorisé) et `HelloSehCrash.exe` (filtre non géré qui refuse : fin propre,
puis le shell et `perun` fonctionnent encore). Scénario : `tools/tests/test-pe-seh.py`
(`make test-pe-seh`), capture `captures/pe-seh-01.png`.

Exceptions logicielles et alias MSVC (lot 0.1.695, issue #145) :
`RaiseException(code, flags, nargs, args)` est une vraie exception logicielle
(adresse = adresse de retour de l'appelant, jusqu'a 15 arguments copies dans
`EXCEPTION_RECORD.ExceptionInformation`, `flags` dans `ExceptionRecord.Flags`),
distribuee dans le meme ordre que les fautes (filtres vectorises, portees
`__try`/`__except`, filtre non gere) ; un `CONTINUE_EXECUTION` sur une
exception `EXCEPTION_NONCONTINUABLE` (flag 1) est refuse
(`win32: seh noncontinuable continue refused`) et la recherche continue.
`LoadLibraryA` et les imports reconnaissent aussi `vcruntime140.dll`,
`vcruntime140_1.dll` et `msvcp140.dll` comme alias de WIN32.DLL (comme
`ucrtbase.dll`), pour les binaires MSVC. Journal : `win32: RaiseException
code=... flags=... nargs=... rip=...`.

Deroulement de pile complet (lot 0.1.702, issue #152) :
- `__try`/`__finally` : un enregistrement de portee dont `Filter == 0` est un
  finally. Le bloc s'execute a la sortie normale (le code compile saute ou
  appelle le bloc) et pendant un deroulement exceptionnel : quand un filtre
  rend `EXCEPTION_EXECUTE_HANDLER`, le noyau appelle d'abord en ring 3 les
  finally imbriques dans la portee `__except` qui prend l'exception, puis
  saute a son `JumpTarget` ; `RtlUnwindEx` appelle chaque finally des trames
  quittees. Journal : `win32: seh finally call 0x...`.
- `RtlUnwind(TargetFrame, TargetIp, ExceptionRecord, ReturnValue)` et
  `RtlUnwindEx(..., ContextRecord, HistoryTable)` (nouvelles API 440 et 441) :
  le noyau marche les trames depuis l'appelant de l'API jusqu'a `TargetFrame`
  en deroulant virtuellement chaque prologue (`.pdata`/`.xdata` : `PUSH_NONVOL`,
  `ALLOC_SMALL`/`ALLOC_LARGE`, `SET_FPREG`, `SAVE_NONVOL(_FAR)`,
  `SAVE_XMM128(_FAR)`), appelle en ring 3 les `__finally` de chaque trame
  quittee (du plus interieur au plus exterieur), puis reprend a `TargetIp`
  avec `RSP = TargetFrame` et `RAX = ReturnValue`. Journal : `win32: RtlUnwind
  frame=0x... ip=0x... val=0x...`, `win32: RtlUnwindEx ...`, `win32: seh
  unwind frame rip=... est=... finallys=N`, `win32: seh unwind done rip=...
  rsp=... rax=...`. Une trame sans `.pdata` exploitable ou un opcode de
  deroulement inconnu termine le programme proprement (`win32: seh unwind
  failed rip=...`, `STATUS_UNWIND`). `ContextRecord` et `ExceptionRecord` sont
  acceptes mais pas interpretes.
- `CONTINUE_EXECUTION` depuis un filtre : le CONTEXT modifie par le filtre
  (registres et/ou `RIP`) est applique par le meme transfert que la fin de
  `RtlUnwindEx` ; un filtre peut donc corriger les registres et laisser `RIP`
  sur l'instruction fautive (`win32: seh filter continued rip=0x...`).
  `CONTINUE_SEARCH` est inchange.
- `RtlUnwindEx` depuis un filtre (lot 0.1.716) : quand un filtre appelle
  `RtlUnwindEx(TargetFrame, TargetIp, ..., ReturnValue)` pendant qu'il est
  appele par le noyau, le noyau garde sa trame d'API, demarre le deroulement
  `kind 1` depuis la trame fautive jusqu'a `TargetFrame` (chaque `__finally`
  traverse tourne une seule fois, en ring 3), s'arrete sur la trame du filtre,
  reinstalle le CONTEXT stagie (`RIP = TargetIp`, `RSP = TargetFrame`,
  `RAX = ReturnValue`, plus les registres non volatils) et rend la main au
  filtre avec `RtlUnwindEx` terminee. Le filtre lit/ecrit ce CONTEXT puis rend
  `EXCEPTION_CONTINUE_EXECUTION` : l'execution reprend a `TargetIp` avec le
  CONTEXT modifie, sans que les trames intermediaires aient ete depilees une
  seconde fois. Journal : `win32: RtlUnwindEx in filter frame=0x... ip=0x...
  val=0x...`, `win32: RtlUnwindEx filter done frame=0x... ip=0x...`, puis
  `win32: seh filter continued rip=0x...`.

Exemple reel : `tests/pe/hello_unwind.S` + `tests/pe/hello_unwind.c`
produisent `HelloUnwind.exe` (finally normale puis finally imbriquee avant un
`__except`, `RtlUnwind` a deux trames, `RtlUnwindEx` a trois trames, filtre qui
corrige `RCX`/`RAX` et reprend sur le `div` fautif : 100/7 = 14 ; puis
`ru_outer` : le filtre appelle `RtlUnwindEx(ru_outer_frame, ru_resume, 0,
0x99, 0, 0)`, verifie que le CONTEXT rendu a `RIP == ru_resume`, `RSP ==
frame`, `RAX == 0x99` et `finallys == 9` — les deux `__finally` `RUIN` puis
`RUMID` ont tourne une seule fois pendant l'appel —, remplace `RDX` par
`0x1234` et rend `CONTINUE_EXECUTION` ; le point d'atterrissage `ru_resume`
rend `0x999`). Le scenario `tools/tests/test-pe-seh.py` l'execute apres
`HelloSeh.exe` et `HelloSehCrash.exe`, capture `captures/pe-unwind-01.png`.

Propagation vers les trames appelantes (lot 0.1.709) :
- apres les gestionnaires vectorises et la trame fautive, la recherche d'un
  `__except` remonte la pile : `seh_walk_outer()` deroule virtuellement la
  trame courante avec le meme decodage `.pdata`/`.xdata` que le derouleur
  (`seh_image_lookup` + `seh_frame_step`, equivalent maison de
  `RtlLookupFunctionEntry`), puis ouvre la table de portees
  `__C_specific_handler` de la trame appelante. Journal : `win32: seh walk
  caller rip=0x... rsp=0x...`, `win32: seh pdata outer rip=0x...
  establisher=0x...`, `win32: seh walk no handler rip=0x...`, `win32: seh walk
  stop rip=0x...` ; si plus aucune trame n'a de portee, le filtre non gere
  (`UEF`) est appele comme avant.
- chaque filtre recoit l'`EXCEPTION_POINTERS` de la faute (CONTEXT et
  ExceptionRecord de la trame fautive) et l'establisher de sa propre trame ;
  `CONTINUE_SEARCH` passe a la portee suivante puis a la trame appelante sans
  casser la marche ; `CONTINUE_EXECUTION` depuis un filtre d'une trame
  appelante applique le CONTEXT de la faute comme dans la trame fautive.
- `EXCEPTION_EXECUTE_HANDLER` dans une trame appelante lance le deroulement
  `kind 1` depuis la trame fautive jusqu'a l'establisher de la trame qui
  capture : les `__finally` des trames traversees tournent du plus interieur au
  plus exterieur (`fin_pi` puis `fin_mid` dans l'exemple), puis les `__finally`
  imbriques dans la portee `__except` qui capture (`fin_out`), puis saut au
  `JumpTarget` avec les registres de la trame qui capture et `RSP` = son
  establisher. Journal : `win32: seh catch outer frame=0x... target=0x...`,
  `win32: seh except outer rip=0x... -> 0x... rsp=0x7...`.

Exemple reel : `tests/pe/hello_propagate.S` + `tests/pe/hello_propagate.c`
produisent `HelloPropagate.exe` (`prop_inner` sans `__except` -> `prop_mid`
filtre `CONTINUE_SEARCH` + `__finally` -> `prop_outer` filtre recherche
`CONTINUE_SEARCH` puis filtre capture `EXECUTE_HANDLER` qui verifie
`CONTEXT->Rip == prop_fault` ; retour `0x777`, `search=2 catch=1 finallys=3
mask=0x7 ctx=1`). `tools/tests/test-pe-seh.py` section 4, capture
`captures/pe-prop-01.png`.

Limites : seulement l'exécutable (pas les DLL chargées, pas les handlers ou les
portées dans un autre module), pas d'`AddVectoredContinueHandler` réel, ni
`RtlUnwind2`, ni reprise apres un filtre non gere, pas de deroulement des
piles locales au-dela de `EstablisherFrame` (un `__finally` est appele comme
une fonction C ordinaire, avec sa propre pile sous la trame), faute dans le
prologue non gérée, bits `UNW_FLAG_CHAININFO`/`UWOP_PUSH_MACHFRAME` refusés.
Un `RtlUnwindEx` lance depuis un filtre doit viser une trame situee au-dessus
de la trame fautive dans la chaine `.pdata` (le filtre lui-meme n'est pas une
trame de la pile utilisateur) ; un filtre qui rend `CONTINUE_EXECUTION` sans
appeler `RtlUnwindEx` reprend le CONTEXT de la faute sans depiler les trames
intermediaires (pas de `RtlUnwindEx` implicite avant reprise).
## Lot jeux et compatibilite .exe 0.1.764 : tri, tubes, sections, environnement, DIB

Base initiale `main` 0.1.763 (`7ef3aa6`), rebase/fusion sur `main` 0.1.766 (`45fb311`), version finale 0.1.767. Neuf APIs passent de
stub a implementation reelle (table `win32_api.h`, ids 464 a 472,
`WIN32_API_COUNT` 472) et les primitives GDI dessinent maintenant sur la
surface choisie (fenetre ou DIB en memoire).

### qsort et bsearch reels

- `qsort` (UCRT, id 426) et `bsearch` (id 464) sont executes dans le noyau par
  une machine a etat `wsort` et un upcall `CB_SORT` : le comparateur du
  programme est appele en ring 3 pour chaque comparaison, les echanges de
  `qsort` passent par `u_read`/`u_write` (tri par insertion reel), `bsearch`
  fait une vraie dichotomie et rend l'adresse de l'element ou 0.
- Journaux : `ucrt: qsort compare N`, `ucrt: bsearch compare mid N`.
- Test : `tests/pe/hello_compat.c` trie 9 entiers, cherche 19 (trouve) et 77
  (absent) ; preuve dans `tools/tests/test-pe.py` section 10.

### CreatePipe, _popen et _pclose reels entre processus

- `CreatePipe` (id 467) alloue un tube anonyme (8 tubes max, tampon de 64 Kio
  en kmalloc, handles `0x6A000000+`) ; `WriteFile`/`ReadFile`/`CloseHandle`
  lisent et ecrivent reellement dans les deux sens, avec comptage des
  references de lecture et d'ecriture.
- `_popen` (id 465) lance `/bin/sh -c <commande>` comme vrai processus enfant
  (`proc_spawn_async` + `proc_sched_visit` dans `shell_popen_run`). En mode
  `r`, la sortie standard de l'enfant est routee par `console_router` vers le
  tube Win32 (`win32_pipe_feed`) et relue par `_read`/`fread` sur le fd
  factice `0x4D000000+`. En mode `w`, les octets ecrits dans le tube sont
  fournis sur l'entree standard de l'enfant au moment de `_pclose`.
- `_pclose` (id 466) attend la fin de l'enfant, rend son code de sortie et
  libere le tube. Les ancres ring 3 de `stubs.asm` sont sauvegardees puis
  restaurees autour du run enfant pour que l'`ExitProcess` du PE parental
  revienne toujours au shell.
- Journaux : `win32: CreatePipe read ... write ...`, `shell: popen child pid
  ... cmd '...'`, `shell: popen child done pid ... exit N`, `ucrt: _popen
  '...' mode 'r' exit N bytes N`, `ucrt: _pclose '...' mode 'w' exit N`,
  `ucrt: _pclose exit N`.
- Test : `echo popen-ro-764` relu dans le PE, `cat > /tmp/compat_popen_w.txt`
  ecrit par le PE puis relu par `CreateFileA`/`ReadFile`.

### CreateFileMappingA, MapViewOfFile et UnmapViewOfFile (memoire partagee)

- `CreateFileMappingA` (id 468) cree une section nommee (registre `wsecs`,
  6 sections max, 256 pages max = 1 Mio) avec de vraies frames physiques
  allouees par `pmm_alloc_frame` et zeroes. Un nom deja present est rouvert
  (`CreateFileMappingA reopen`) : un second processus relit les memes frames.
- `MapViewOfFile` (id 469) mappe la section a `0x68000000 + slot*0x200000`
  (`paging_map_page` en `PTE_WRITE|PTE_USER`), `UnmapViewOfFile` (id 470)
  demappe la vue. `win32_end` libere les vues, les sections anonymes et les
  tubes du processus ; les sections nommees restent dans le registre noyau.
- Limites assumees a l'epoque : `hFile != INVALID_HANDLE_VALUE` (fichier sur
  disque) refuse avec `ERROR_INVALID_PARAMETER` (87), offset 0 seulement.
  Ces deux limites sont levees dans le lot 0.1.768 ci-dessous.
- Journaux : `win32: CreateFileMappingA '<nom>' pages N handle 0x...`,
  `win32: CreateFileMappingA reopen '<nom>' pages N`,
  `win32: MapViewOfFile '<nom>' va 0x... pages N`, `win32: UnmapViewOfFile
  va 0x...`.
- Test : `HelloCompat.exe writer` ecrit `shared-0.1.764`, puis un second
  processus `HelloCompat.exe reader` rouvre le meme nom et relit la chaine.

### GetEnvironmentStringsA avec l'environnement reel du processus

- `GetEnvironmentStringsA` (id 471) et `FreeEnvironmentStringsA` (id 472)
  construisent le bloc `NOM=valeur\0...\0\0` a partir de la table
  d'environnement de la session du shell (`shell_env_count/at/get` dans
  `shell.c`), pas des valeurs par defaut. `GetEnvironmentVariableA/W`
  utilisent aussi cette table en premier, avec repli sur les valeurs par
  defaut. `set WCENVTEST=compat` au terminal est relu dans le bloc par le PE.
- Journal : `win32: GetEnvironmentStringsA N entries`.

### _stat64 sur dossiers et fichiers

- `_stat64` (id 289, UCRT) passe par `vfs_stat` : type dossier/fichier,
  taille reelle, date de modification reelle, mode `0x41ED` (dossier) ou
  `0x81A4` (fichier), `nlink=1`. Un chemin absent rend -1.
- Journaux : `ucrt: _stat64 '<chemin>' type dir|file size N` ou `failed`.
- Test : `/tmp` -> `dir`, `/tmp/compat_stat.txt` de 15 octets -> `file size
  15`.

### CreateDIBSection et dessin GDI sur la surface

- `CreateDIBSection` stocke l'orientation (`biHeight < 0` = top-down) dans
  `struct win32_dib` ; `SelectObject` gere desormais pinceaux, stylos et
  polices sur un memory DC (`struct win32_memdc`), avec conversion COLORREF
  vers RGB interne.
- Les primitives GDI passent par une abstraction de surface `struct gdi_t`
  (`gdi_begin_dc`, `gt_px`, `gt_get`, `gt_fill`, `gt_line`, `gt_rect`,
  `gt_ellipse`, `gt_text`) : `FillRect`, `TextOutA`, `Rectangle`, `Ellipse`,
  `Polygon`, `MoveToEx`, `LineTo`, `SetPixel`, `GetPixel`, `DrawTextA`,
  `FloodFill`, `SetTextColor`, `SetBkColor`, `SetBkMode` dessinent et lisent
  directement dans les bits du DIB 24/32 bpp selectionne (ou dans le raster
  de la fenetre). `BitBlt` copie un DIB (top-down ou bottom-up) vers une
  fenetre ou un autre DIB.
- Test : DIB 48x32 24 bpp top-down, `FillRect`, `SetPixel`/`GetPixel`,
  `LineTo`, `Rectangle`, `TextOutA` ; 34 pixels de texte allumes verifies par
  `GetPixel` (`pe-compat: dib draw lit=34`, `pe-compat: dib surface ok`).
  La capture de `HelloWin32.exe` (section 9 de `test-pe.py`) couvre le
  `BitBlt` DIB vers fenetre.

### Fichiers du lot

- `src/kernel/include/win32_api.h`, `src/kernel/include/win32.h`,
  `src/kernel/include/shell.h`, `src/kernel/include/version.h`,
  `src/kernel/arch/x86/stubs.asm`, `src/kernel/ui/desktop/shell.c`,
  `src/kernel/compat/win32/win32.c`,
  `src/kernel/compat/win32/win32_ucrt.h`, `tests/pe/hello_compat.c`,
  `Makefile`, `tools/build/mkinitrd.sh`, `tools/tests/test-pe.py`,
  `docs/system/WIN32.md`, `docs/dev/COORDINATION.md`.
- Aucun code ni asset externe ajoute : `docs/CREDITS.md` et `NOTICE.md` restent
  inchanges.

### Verification

- `make -j4` et ISO 0.1.767 ; `tools/tests/test-pe.py` (sections 1 a 10),
  `freeware-test.py`, `doom-test.py`, `games-test.py`, `games-save-test.py`,
  `pong-test.py`, `minigzip-test.py` et `test-python.py` verts sur l'ISO
  finale ; journaux copies dans `captures/lot-0.1.764-*.log`.


## Lot jeux et compatibilite .exe 0.1.768 : mapping fichier, dates/attributs, GDI hors ecran, Snake QR

Base `main` 0.1.768 puis fusion `main` 0.1.770, version finale 0.1.771, issue #205. Onze nouvelles APIs passent de stub a implementation reelle (table
`win32_api.h`, ids 491 a 501, `WIN32_API_COUNT` 501) ; `GetFileAttributesExA`
(485) et `GetFullPathNameA` (487) du lot 0.769 recoivent le meme comportement
que les autres (archive, dates, resolution de `..`). Le moteur Win32 leve aussi deux limites qui
bloquaient les jeux a boucle de messages bloquante et les fenetres > 520 px.

### CreateFileMappingA sur un vrai fichier et offset de vue non nul

- `CreateFileMappingA` (id 468) avec `hFile != INVALID_HANDLE_VALUE` ouvre
  maintenant une section adossee au fichier : `win32_file.path` est rempli par
  `CreateFileA`, la taille du fichier est lue par `vfs_size`, les frames
  physiques sont remplies depuis le fichier (position du descripteur sauvee
  puis restauree) et le reste de la derniere page est zero. Un handle inconnu
  rend l'erreur 6, un fichier vide, une taille demandee superieure au fichier
  ou > 4 Gio rendent 87. Taille max 1 Mio (256 pages), 6 sections.
- `MapViewOfFile` (id 469) accepte un offset non nul multiple de 4096
  (`offHigh:offLow`), mappe `frames[page_off + k]` a
  `0x68000000 + slot*0x200000` et limite la vue a `nbytes` arrondi a la page
  (ou jusqu'a la fin de la section si `nbytes == 0`). Un offset non aligne sur
  une page ou hors section rend 87 (l'alignement Windows 64 Kio n'est pas
  impose : 4096 suffit).
- `UnmapViewOfFile` et `win32_end` ecrivent les pages de la section dans le
  fichier d'origine (`wsec_flush_file`, `vfs_open_flags` + `vfs_write`) et
  journalisent `win32: flushed file mapping '<chemin>' N bytes`. Depuis
  0.1.836, les sections nommees sont dans un registre noyau global (hors
  snapshot de processus) et un objet est réelement libéré (frames + nom)
  quand son dernier handle est fermé et sa dernière vue démarquée ; la
  fermeture du dernier handle vide d'abord le fichier. `OpenFileMappingA`
  (API 740) ouvre un objet nommé depuis un autre processus (erreur 2 s'il
  manque).
- Journaux : `win32: CreateFileMappingA '<chemin ou nom>' pages N file size N
  handle 0x...`, `win32: MapViewOfFile '<...>' va 0x... offset N pages N`.
- Test : section 11 de `test-pe.py` ; `HelloCompat.exe filemapwrite` cree
  `/tmp/compat_map.bin` (3 pages), mappe l'offset 4096, verifie
  `PAGE1-ORIGINAL-768`, ecrit `WRITTEN-AT-4096` ; un second processus
  `HelloCompat.exe filemapread` rouvre le fichier, mappe 4096 et 8192, relit
  `WRITTEN-AT-4096` et `'C'` en page 2, et verifie qu'un offset 100 rend 0
  avec l'erreur 87.

### Dates, attributs, recherche, copies et noms de fichiers (ids 492..498)

- `GetFileTime` (492) / `SetFileTime` (493) : conversion Unix <-> FILETIME
  (100 ns depuis 1601), lecture par `vfs_fstat`, ecriture de `atime`/`mtime`
  par `vfs_utimes_fd` ; `lpCreationTime` est lu mais pas stocke (pas de champ
  creation distinct). Journal `win32: GetFileTime write N`,
  `win32: SetFileTime mtime N`.
- `GetFileAttributesExA` (485, partagee avec le lot 0.769) remplit `WIN32_FILE_ATTRIBUTE_DATA` (attribut,
  trois FILETIME, taille 64 bits) depuis `vfs_stat` ; les fichiers ordinaires
  portent `FILE_ATTRIBUTE_ARCHIVE` (0x20) et l'ancien bit 0x80 pour compat.
  `SetFileAttributesA` (494) applique readonly/hidden/system par
  `vfs_set_readonly`/`vfs_set_hidden`/`vfs_set_system` ; le bit dossier n'est
  pas modifiable et le bit archive reste pose sur les fichiers ordinaires.
- `FindFirstFileA`/`FindNextFileA` comparent maintenant le nom au motif
  (`*`, `?`, insensible a la casse) et remplissent les dates, la taille
  64 bits et les attributs de chaque entree ; pas de recherche recursive
  implicite. `FindClose` inchange. Journal `win32: GetFileAttributesExA
  '<chemin>' attr 0x... size N`, `win32: SetFileAttributesA '<chemin>' attr 0x...`.
- `CopyFileA` (495) passe par `vfs_copy_path` et rend 80 si la destination
  existe et `bFailIfExists` est vrai. `MoveFileExA` (496) gere
  `MOVEFILE_REPLACE_EXISTING` (supprime la destination puis `vfs_rename`) ;
  les autres fanions (`COPY_ALLOWED`, ecriture differee) sont ignores.
  `RemoveDirectoryA` (497) passe par `vfs_rmdir` (145 si non vide, 3 si absent).
- `GetFullPathNameA` (487, partagee avec le lot 0.769) normalise le chemin par rapport au repertoire
  courant (`proc_getcwd`), resout `.` et `..`, ecrit le chemin et le pointeur
  de nom ; le separateur reste `/` (pas de conversion en `\`).
- `GetTempFileNameA` (498) cree `/tmp/<prefixe3><4 hex>.tmp` avec
  `WC_O_CREAT|WC_O_EXCL`, essaie jusqu'a 256 numeros, rend le numero et ecrit
  le chemin.
- Test : `HelloCompat.exe fileops` dans la section 11 de `test-pe.py` :
  `*.txt` ne retient que alpha/beta, dates relues apres
  `SetFileTime(2024-01-02 03:04:05 UTC)`, readonly pose/retire, copies,
  deplacement avec remplacement, chemin plein avec `..`, fichier temporaire,
  suppression du dossier.

### GDI hors ecran et couleurs systeme (ids 499..501)

- `CreateCompatibleBitmap` n'est plus un handle factice : il alloue un vrai
  DIB 32 bpp top-down (memes slots que `CreateDIBSection`, handle
  `0x03000000|i`) zero, selectionnable dans un memory DC ; `FillRect`,
  `SetPixel`/`GetPixel`, `Rectangle`, `TextOutA`, `DrawEdge` et `BitBlt`
  dessinent dessus. Journal `win32: CreateCompatibleBitmap WxH 32 bpp handle
  0x...`.
- `DrawEdge` (499) dessine un biseau 3D (2 lignes par bord, `BF_LEFT/TOP/
  RIGHT/BOTTOM/RECT`, `EDGE_RAISED/SUNKEN/ETCHED/BUMP`) avec les couleurs
  fixes clair `0xFFFFFF`, ombre `0x808080`, sombre `0x404040` (elle n'appelle
  pas `GetSysColor`). `GetSysColor` (500) et `GetSysColorBrush` (501)
  repondent une palette fixe (boutons 0xF0F0F0, ombre 0xA0A0A0, surbrillance
  0xCC6600, etc.).
- Test : `HelloCompat.exe fileops` cree une bitmap 32x24, verifie un fond
  `RGB(1,2,3)`, un pixel rouge, un bord de `DrawEdge` different du fond,
  `GetSysColor(COLOR_BTNFACE)==0xF0F0F0` et un pinceau systeme non nul.

### Moteur de jeux : surfaces 1024x768, compositeur pendant GetMessageA, Alt+F4

- Les surfaces de fenetre Win32 passent de 520x616 a **1024x768** (tampon
  `raster` statique de 3 Mio) ; `WS_VISIBLE` a la creation marque la fenetre
  visible et peint son fond. `CW_USEDEFAULT` en largeur/hauteur garde la
  taille historique 520x616 (CPong), une taille explicite va jusqu'a
  1024x768 ; Snake QR demande 640x480.
- Pendant l'attente bloquante de `GetMessageA` (boucle de jeu Win32 sans
  `PeekMessageA`), le noyau appelle `shell_program_pump`, `desktop_frame`
  quand une animation ou une surface sale le demande, et vide les touche
  systeme : les animations d'ouverture se terminent, `WM_PAINT` et
  `InvalidateRect` sont traites et l'ecran se met a jour. Les touches
  systeme `WC_SYS_CLOSE` (Alt+F4) sont transformees en `WM_CLOSE` pour la
  derniere fenetre Win32 active (`win32: WM_CLOSE hwnd 0x...`).
- `CreateWindowA` (491) est un vrai export qui partage
  `win32_window_create` avec `CreateWindowExA` (les en-tetes mingw developpent
  toutefois `CreateWindowA` en `CreateWindowExA(0, ...)`).
- Test : `HelloCompat.exe wincreate` verifie `win32: CreateWindowA hwnd 0x1
  320x200` ; `tools/tests/snakeqr-test.py` lance `/apps/snakeqr.exe` dans
  QEMU, verifie classe SNAKE, fenetre 640x480, timer 150 ms, `WM_PAINT`,
  envoie VK_RIGHT, compare deux captures (le serpent a bouge), ferme par
  Alt+F4 et attend `pe: exit=0`. Captures
  `captures/freeware-snakeqr-01.png` et `-02.png`.

### Snake QR, cinquieme jeu .exe libre

- Source et licence : `resources/freeware/snakeqr/snake.c` (MIT, Copyright
  (c) 2020 MattKC, fork Sacode 2023, https://github.com/EimaMei/snake-qr),
  `resources/freeware/snakeqr/LICENSE`, `resources/freeware/snakeqr/crt.c`
  (MIT WindClone, `mainCRTStartup` -> `main` + `ExitProcess`, pointeur
  `snakeqr_tag` en `.data` pour obtenir une relocation DIR64).
- Binaire `resources/freeware/snakeqr.exe` (13935 octets), copie dans
  `/apps/snakeqr.exe` par `tools/build/mkinitrd.sh`, importe
  `CreateWindowExA` et 16 autres fonctions de `WIN32.dll`. Credite dans
  `docs/CREDITS.md` et `NOTICE.md`.
- Limites restantes : pas de creation de bitmap compatible 24 bpp (toujours
  32 bpp), pas de `StretchBlt`, palettes systeme fixes, pas de vraie date de
  creation de fichier, pas de recherche recursive automatique, sections
  limitees a 1 Mio, un seul jeu a la fois dans le raster Win32 (les fenetres
  restent dessinees sur la derniere surface Win32 active).
## Lot 0.1.769 : s'appuyer sur l'existant libre (Wine, ReactOS)

### Étude de Wine et ReactOS

Sources lues (téléchargées pendant l'étude, non copiées dans le dépôt) :

- ReactOS `sdk/lib/rtl/res.c` (LGPL-2.1 ou ultérieure ; auteurs Thomas Sandford,
  Martin von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner) :
  parcours de l'arbre de ressources PE (répertoires type → nom → langue,
  entrées nommées et numérotées, chaînes UTF-16 comparées sans tenir compte de
  la casse) et calcul des tailles.
- Wine `dlls/ntdll/resource.c` (LGPL-2.1 ou ultérieure ; mêmes auteurs, d'après
  le code Win16 de `loader/resource.c`) : mêmes parcours, `FindResourceEx`,
  tables `RT_STRING` par blocs de 16 chaînes.
- Wine `dlls/ntdll/loader.c` (LGPL-2.1 ou ultérieure ; Alexandre Julliard,
  Dmitry Timoshkov) : résolution des exports directs, des ordinaux et des
  forwarders (`DLL.Fonction`, récursifs).

Le code de WindClone (`pe_find_resource`, `pe_resource_info`, `export_forward`,
`export_resolve_name`, `export_resolve_ord` dans `src/kernel/fs/binfmt_pe_run.c`,
et les handlers de `src/kernel/compat/win32/win32.c`) est une réécriture adaptée à
l'allocateur noyau et au format WindClone, pas une copie littérale. Les
auteurs et la licence sont crédités dans `docs/CREDITS.md` et
`CONTRIBUTORS.md`.

### Chargeur PE et WIN32.DLL plus complets

- **Ressources** : section `.rsrc` lue dans l'image mappée ; nouvelles APIs
  473 à 482 (`FindResourceA/W`, `FindResourceExA/W`, `LoadResource`,
  `LockResource`, `SizeofResource`, `FreeResource`, `LoadStringA/W`) ; erreurs
  `ERROR_RESOURCE_TYPE_NOT_FOUND` (1813), `ERROR_RESOURCE_NAME_NOT_FOUND`
  (1814), `ERROR_RESOURCE_LANG_NOT_FOUND` (1815) ; `LoadString` lit les blocs
  `RT_STRING` (16 chaînes par bloc, UTF-16).
- **Forwarders et ordinaux** : `GetProcAddress` et les imports résolvent les
  exports par nom, par ordinal (base d'ordinaux) et les forwarders
  (`KERNEL32.Sleep`, avec ou sans `.dll`) ; un export direct reste prioritaire ;
  les DLL maison de `/apps` sont chargées par `LoadLibraryA/W`.
- **Sections et TLS** : déjà gérés aux lots précédents (relocations, `.text`
  RX, `.data` RW+NX, TLS PE et callbacks) ; les nouveaux exemples forcent une
  section `.reloc` réelle (pointeur absolu en `.data`) pour rester des images
  PE réalistes. Limites : les forwarders ne ciblent que `WIN32.DLL` et les
  DLL déjà chargées ; les callbacks TLS des DLL ne sont pas appelés au-delà de
  ceux du processus ; les DLL système réelles (`kernel32.dll`, etc.) ne sont
  pas chargées depuis le disque.
- **Fichiers et console (pour Go 1.20)** : APIs 483 à 490
  (`CreateWaitableTimerA`, `GetFileAttributesExA/W`, `GetFullPathNameA/W`,
  `CreateFileW`, `ReadConsoleW`, `GetFileInformationByHandle`) ;
  `GetConsoleMode` échoue maintenant avec `ERROR_INVALID_HANDLE` (6) pour un
  fichier, sinon Go prenait un fichier ouvert pour la console et le lisait avec
  `ReadConsoleW` (programme vide).
- **Preuve** : `tools/tests/test-pe.py` étapes 11 et 12 :
  `HelloResource.exe` (RCDATA, type nommé `CUSTOM`, `STRINGTABLE` A/W,
  erreurs 1813/1814) et `HelloFwd.dll` + `HelloFwd.exe` (`AddN` ordinal 1,
  `SleepFwd = KERNEL32.Sleep` par nom et par ordinal 2, export absent → NULL).
  `make test-pe` passe. Le total d'APIs de `win32_api.h` est maintenant 490 (`WIN32_API_COUNT`), 18 APIs ajoutées par ce lot.

### Vrais .exe testés dans ce lot

- **goawk v1.24.0** (Ben Hoyt, MIT, Go 1.20.6, `resources/freeware/goawk.exe`,
  sha256 `7c8cd8f795ed2d187ae206f4d8b0b93374440344f803e1cfa857d2717c51a29d`) :
  passe. `perun /apps/goawk.exe -f /apps/goawk-test.awk` (fichier
  `BEGIN { print 6*7 }`) affiche `42` et sort avec `pe: exit=0`. Source
  `goawk-v1.24.0-source.tar.gz`, licence `goawk-LICENSE.txt`. Blocages
  corrigés : `CreateWaitableTimerA`, `GetFileAttributesExW`,
  `GetFullPathNameW`, `CreateFileW`, `ReadConsoleW`,
  `GetFileInformationByHandle`, et `GetConsoleMode` honnête.
- **goawk v1.34.0** (Go 1.24, sha256 `783b2796...`) : échoue. Le runtime Go
  1.21+ réserve ses index de scavenging puis demande un `VirtualAlloc` de
  commit à `0x10180000` (ou `0x11ad5000`), hors des arènes de l'allocateur
  Win32 de WindClone, puis faute noyau. Les versions 1.26.0 (Go 1.21) et
  1.29.0 (Go 1.23) échouent de même ; v1.24.0 (Go 1.20.6) est la dernière
  construite avec Go 1.20 et fonctionne.
- **7z.exe x64** (7-Zip) : échoue au chargement statique (imports
  `OLEAUT32` ordinaux 2, 4, 6, 7, 9, 10, 149, 40 APIs kernel32 et 15 msvcrt
  manquantes).
- **sqlite3.exe x64** : échouait dans ce lot (82 APIs kernel32 manquantes
  dans l'import statique) ; il passe depuis le lot 0.1.811 (voir plus bas).
- **xxhsum.exe** : échoue (18 anciennes fonctions msvcrt manquantes).

### Limites restantes

- Le runtime Go 1.21+ demande des commits `VirtualAlloc` dans une zone que
  l'allocateur Win32 actuel refuse ; les binaires Go 1.20 restent la cible
  testée.
- Les ressources ne sont pas encore exposées à `EnumResourceNames` ni aux
  DLL autres que l'exe ; seules `WIN32.DLL` et les DLL maison de `/apps` sont
  chargées, sans forwarders vers une DLL non encore chargée.
- Les callbacks TLS de DLL, les TLS dynamiques par thread au-delà des slots
  existants et le chargement de vraies DLL Windows ne sont pas traités.
- La suite complète des scénarios (hors `make test-pe`) garde le scénario
  `settings` en échec de timeout (hors périmètre de ce lot).

## Lot jeux et compatibilite .exe 0.1.781 : mapping fichier nomme, APIs W, gron, piece fantome

Base `main` 0.1.780, version finale 0.1.781, issue #208.

### Mapping fichier nomme relu par un second processus

- `CreateFileMappingA` avec un vrai fichier et un nom (`WC_FILEMAP_NAMED_781`)
  cree une section fichier-backed nommee : les pages viennent du fichier,
  `UnmapViewOfFile` et `win32_end` ecrivent les pages dans le fichier
  (`win32: flushed file mapping '/tmp/compat_named.bin' 12288 bytes`) et la
  section nommee reste dans le registre noyau apres la fin du processus.
- Un second processus appelle `CreateFileMappingA(INVALID_HANDLE_VALUE, ...,
  "WC_FILEMAP_NAMED_781")` : le journal montre
  `win32: CreateFileMappingA reopen 'WC_FILEMAP_NAMED_781' pages 3`, puis
  `MapViewOfFile` a `dwFileOffsetLow = 4096` retrouve les octets ecrits par le
  premier processus (`NAMED-WRITTEN-4096`). Un offset non multiple de 4096
  rend toujours 87.
- Preuve : section 14 de `test-pe.py` (`HelloCompat.exe filemapnamedwrite`
  puis `filemapnamedread`, processus separes, meme nom de mapping).

### APIs Win32 etendues (ids 502 a 514, `WIN32_API_COUNT` 514)

- `GetModuleFileNameW` (502) : chemin large de l'exe ou de `WIN32.DLL`.
- `GetCurrentDirectoryW` (503), `SetCurrentDirectoryA` (504),
  `SetCurrentDirectoryW` (505) : lecture du repertoire courant par
  `proc_getcwd`, changement par `proc_setcwd` apres normalisation (le
  separateur reste `/`) ; erreur 3 si le chemin est invalide.
- `GetTempPathW` (506) : `/tmp/` en UTF-16, longueur 5.
- `GetFileAttributesW` (507) : dossier 0x10, fichier ordinaire 0xA0, bits
  readonly/hidden/system via `vfs_is_*` ; 0xFFFFFFFF et erreur 2/3 sinon.
  `GetFileAttributesA` expose aussi hidden/system depuis ce lot.
- `DeleteFileW` (508), `CreateDirectoryW` (509) : `vfs_remove` / `vfs_mkdir`.
- `GetSystemTimePreciseAsFileTime` (510) : meme horloge que
  `GetSystemTimeAsFileTime` (100 ns depuis 1601).
- `SystemTimeToFileTime` (511) et `FileTimeToSystemTime` (512) : conversion
  reelle du calendrier (algorithme civil de Howard Hinnant), validation des
  champs (erreur 87), jour de la semaine calcule (0 = dimanche).
- `GetConsoleScreenBufferInfo` (513) remplit une console 80x25 (curseur 0,0,
  attribut 7, fenetre 0..79 x 0..24) ; `SetConsoleTextAttribute` (514) rend 1.
  Ces deux APIs sont utilisees par le runtime Go de gron.exe.
- `GetCurrentDirectoryA/W` et `SetCurrentDirectoryA/W` utilisent le repertoire
  courant propre au processus Win32 (`st.cwd`, initialise depuis le shell).
- Preuve : section 15 de `test-pe.py` (`HelloCompat.exe wideops`), aller-retour
  `2024-01-02 03:04:05` (mardi), `SetCurrentDirectoryW(L"/tmp")` +
  `GetCurrentDirectoryW`, `CreateDirectoryW`, attributs, `DeleteFileW`.

### Nouvel executable libre : gron v0.7.1

- `gron.exe` v0.7.1 (Tom Hudson, licence MIT, binaire Windows amd64 telecharge
  depuis `https://github.com/tomnomnom/gron/releases/download/v0.7.1/gron-windows-amd64-0.7.1.zip`,
  sha256 `0a71ee15455ff202bfce1cf4f1b3b917db55ba0224e72339ea554d255b57412e`),
  copie dans `/apps/gron.exe` par `tools/build/mkinitrd.sh` et credite dans
  `docs/CREDITS.md` et `NOTICE.md`. Outil Go qui aplatit du JSON en
  affectations ; teste par `freeware-test.py` (`--version` puis
  `gron.exe /tmp/jqtest.json`).

### Moteur de jeux : piece fantome dans Tetris

- `src/kernel/ui/games/tetris.c` (Tetris du bureau) et `tests/pe/tetris.c`
  calculent et dessinent la piece fantome (contour attenue a la ligne ou
  tomberait un largage dur) et journalisent `tetris: ghost row=N` / 
  `pe-tetris: ghost row=N` a chaque apparition ; `games-test.py` verifie
  `tetris: ghost row=N` en plus des controles existants.


## Lot 0.1.782 : programmes Windows graphiques libres

Base `main` 0.1.781, version finale 0.1.782.

### Programme Windows libre : TinyCalc

- `resources/freeware/TinyCalc.exe` (49 664 octets, PE32+ amd64, sha256
  `6dcfa2c4e92aef60aaef0680791c2dd0e55b100d0ccaf52049262f5ec1db34da`), source `TinyCalc-calc.cpp` et `TinyCalc-README.md`
  (logiciel libre sans auteur nomme dans le README). Lance dans `/apps`.
- Fenetre `Calc` 260x340 avec un controle STATIC (affichage) et 24 boutons
  BUTTON. Le journal montre la creation des enfants, la peinture, la saisie
  clavier `2+3=` -> `SetWindowText child hwnd 0x2 '5'`, puis le clic reel
  sur le bouton C -> `'0'`, et Alt+F4 rend `pe: exit=0`.
- La correction `wcstod`/`_wtof` (retour du double dans XMM0 via
  `win32_math_set_xmm0`) etait necessaire au calcul et au formatage interne.

### Programme Windows libre : TinyNotebook

- `resources/freeware/TinyNotebook.exe` (26 112 octets, PE32+ amd64, sha256
  `a0d80203ae7c864efac7d9df2b76c36e7875507cfd12682798ac3b5d28a46dde`), source `TinyNotebook-tinynotebook.c` (45 108
  octets), `TinyNotebook-LICENSE.txt` (MIT, Copyright (c) 2026 Isaac
  Hronopoulos), `TinyNotebook-README.md`, depot
  https://github.com/iSaaacH/TinyNotebook. L'exe officiel x64 n'a pas de
  table de relocations ; il est reconstruit depuis la source avec mingw-w64
  (`-nostdlib -nostartfiles -Wl,--entry=WinMainCRTStartup
  -Wl,--subsystem,windows -Wl,--image-base,0x40000000`).
- Fenetre `Tiny Notebook` 520x616 avec barre de menus (File, Edit, View,
  Tools, Help), onglets TAB (`SysTabControl32`), EDIT multicouche et barre
  d'etat STATUS. La frappe `Bonjour WindClone` apparait dans l'EDIT
  (`win32: EDIT insert hwnd 0x4 ...`), l'onglet reprend le titre et la
  capture `docs/screenshots/gui-notebook.png` montre le menu, l'onglet, le
  texte et le curseur. Le sous-classing EDIT est route directement vers
  `gui_control_proc` (pas d'upcall imbrique).

### Programme Windows libre : Shiyin

- `resources/freeware/Shiyin.exe` (292 531 octets, PE32+ amd64, sha256
  `260fae864206f7bbab108132429722bf462a65790bdc40620c712089f0490438`), source `Shiyin-source.tar.gz` (219 614 octets),
  `Shiyin-LICENSE.txt` (MPL-2.0, depot
  https://github.com/zuihaodmianhua/shiyin), `Shiyin-README.md`, exemple audio
  `Shiyin-demo.wav` (9 966 octets, 440 Hz, 0,45 s) et generateur
  `Shiyin-make_media.py`. L'exe officiel est un PE32 i386 non supporte ; il
  est reconstruit en x64 depuis les objets de la source avec mingw-w64
  (`-nostdlib -nostartfiles -Wl,--entry=sy_entry -Wl,--subsystem,windows:4.0
  -Wl,--dynamicbase`).
- Lance avec `/apps/Shiyin-demo.wav` : fenetre `Shiyin`, `WM_PAINT`,
  `win32: waveOutWrite 4408 bytes` repete (flux PCM 16 bits 44,1 kHz),
  Alt+F4 -> `DestroyWindow` -> `WM_DESTROY` -> `ExitProcess code 0`,
  `pe: exit=0`. Capture `docs/screenshots/gui-shiyin.png`.
- Le rendu GDI personnalise de Shiyin (double tampon, polices, formes) reste
  partiel : la fenetre et sa peinture sont bien executees, mais la capture
  montre surtout le fond sombre (voir Limites).

### Couche Win32 GUI etendue (ids 515..733, `WIN32_API_COUNT` 733)

- Code principal : `src/kernel/compat/win32/win32_gui.inc` (inclus par
  `win32.c`), `win32.c`, `win32_math.c`, `src/kernel/include/win32_api.h`,
  `tools/assets/make-win32-dll.py`, `src/kernel/include/desktop.h`,
  `src/kernel/ui/desktop/desktop.c`.
- Fenetres : `CreateWindowExA/W` etendus (controles enfants, styles,
  `lpParam`, `CW_USEDEFAULT`), `DestroyWindow` differe avec `WM_DESTROY` puis
  `PostQuitMessage`, `ShowWindow`, `UpdateWindow`, `MoveWindow`,
  `SetWindowPos` (largeur = 5e argument pile, hauteur = 6e, drapeaux = 7e),
  `GetClientRect`, `GetWindowRect`, `ScreenToClient`/`ClientToScreen`,
  `SetWindowTextA/W`, `GetWindowTextA/W`, `GetWindowLongPtrA/W`,
  `SetWindowLongPtrA/W`, `GetParent`, `GetDlgItem`, `EnableWindow`,
  `SetFocus`, `GetFocus`, `IsWindowVisible`.
- Messages : file portee a `WIN32_MAX_MSGS 256`, `GetMessageA/W`,
  `PeekMessageA/W`, `TranslateMessage`, `DispatchMessageA/W`,
  `SendMessageA/W`, `PostMessageA/W`, `PostQuitMessage`, `DefWindowProcA/W`.
  Sont traites `WM_CREATE`, `WM_DESTROY`, `WM_SIZE`, `WM_PAINT`, `WM_CLOSE`,
  `WM_COMMAND`, `WM_NOTIFY` (TAB), `WM_KEYDOWN/UP`, `WM_CHAR`,
  `WM_MOUSEMOVE`, `WM_LBUTTONDOWN/UP`, `WM_SETTEXT`, `WM_GETTEXT`,
  `WM_TIMER`, `WM_HSCROLL`, `WM_VSCROLL`, `WM_SETFOCUS`, `WM_KILLFOCUS`.
- Menus : `CreateMenu`, `CreatePopupMenu`, `AppendMenuA/W`,
  `InsertMenuA/W`, `SetMenu`, `TrackPopupMenu`, `GetSystemMetrics`,
  `DrawMenuBar` ; barres de titre, barres de dialogue et message box.
  Controles : BUTTON, STATIC, EDIT (saisie, curseur, selection, sous-classing,
  notifications), TAB (`SysTabControl32`), STATUS (`msctls_statusbar32`),
  COMBOBOX (creation et sort). `InitCommonControlsEx` (731), `GlobalLock`
  (732), `GlobalUnlock` (733).
- Souris et clavier : pompe PS/2 vers les messages de la fenetre active,
  garde de visibilite (une fenetre cachee ne recoit pas les touches),
  `SetCapture`/`ReleaseCapture`, `GetKeyState`, `GetCursorPos`,
  `SetCursor`, `LoadCursor`.
- GDI de base : `GetDC`/`ReleaseDC`, `BeginPaint`/`EndPaint` (rcPaint plein
  client), `CreateCompatibleDC`, `CreateCompatibleBitmap`, `SelectObject`,
  `DeleteDC`/`DeleteObject`, `FillRect`, `FrameRect`, `Rectangle`,
  `RoundRect`, `Ellipse`, `LineTo`, `MoveToEx`, `Polygon`, `Polyline`,
  `TextOutA/W`, `DrawTextA/W`, `ExtTextOutA/W`, `SetTextColor`,
  `SetBkColor`, `SetBkMode`, `CreateFontA/W`, `CreateFontIndirectA/W`,
  `CreatePen`, `CreateSolidBrush`, `CreateHatchBrush`, `GetStockObject`,
  `CreateRectRgn`, `SelectClipRgn`, `IntersectClipRect`, `BitBlt`,
  `StretchBlt`, `PatBlt`, `GetPixel`, `SetPixel`, `GetDeviceCaps`,
  `CreateDIBSection` (surface reelle), `GetTextExtentPoint32A/W`,
  `GetTextMetricsA/W`.
- Audio : `waveOutOpen`, `waveOutPrepareHeader`, `waveOutWrite`,
  `waveOutReset`, `waveOutClose`, `waveOutUnprepareHeader` (PCM 16 bits
  journalise et emis vers le peripherique audio).
- Preuve : `tools/tests/gui-test.py` (TinyCalc -> Shiyin -> TinyNotebook)
  se termine par `GUI TEST OK` (15 PASS) ; captures
  `docs/screenshots/gui-tinycalc.png`, `gui-notebook.png`, `gui-shiyin.png`.

### Tailles ajoutees

| Ressource | Taille |
| --- | --- |
| `TinyCalc.exe` + source + README | 49 664 + 6 361 + 2 462 octets |
| `TinyNotebook.exe` reconstruit + source + licence + README | 26 112 + 45 108 + 1 074 + 4 418 octets |
| `Shiyin.exe` reconstruit + source + licence + README + demo wav + script | 292 531 + 219 614 + 16 726 + 12 175 + 9 966 + 8 581 octets |
| Captures PNG (3) | environ 1,4 Mio |
| Couche GUI `win32_gui.inc` + runtime | environ 100 Kio de source |

### Ce qui manque encore

- UCRT : `__stdio_common_vfwprintf` reste un stub, donc les programmes qui
  formatent via `swprintf`/`printf` UCRT echouent encore.
- Programmes libres non integres : archive (7-Zip), lecteur PDF
  (SumatraPDF), visionneuse d'images (voir liste des restants).
- Les deux premiers manques de cette liste (LISTBOX/LISTVIEW/dialogues et
  GDI double tampon) sont traites au lot 0.1.895 ; voir la section
  « Lot jeux et compatibilite .exe 0.1.895 » en fin de document pour le
  detail et les limites qui restent.

## Lot jeux et compatibilite .exe 0.1.812 : CreateProcess, DLL voisine, mapping ecrit sur disque

- **CreateProcessA (734) / CreateProcessW (735)** : `CreateProcess` met un
  travail dans la table globale `wprocs[4]` (handle `0x4000+i`, pid `1000+i`)
  et rend tout de suite (`pe-proc: CreateProcessA/W ...`). Le nom nu est
  cherche dans le dossier de l'exe (`pe_exe_path()`), puis `/apps`, puis le
  repertoire courant ; `lpApplicationName` NULL lit le programme dans la ligne
  de commande ; programme absent : `FALSE` et `GetLastError` = 2. Avec
  `WaitForSingleObject(handle, ms != 0)`, l'enfant est execute de facon
  imbriquee : espace d'adressage clone (`paging_clone_address_space`), pile
  IRQ du noyau dediee (`gdt_set_irq_stack_top`), instantanes Win32 et
  chargeur PE restaures au retour, code de sortie rendu par l'attente
  (`win32: WaitForSingleObject process 0x4000 signalled exit N`). Sans attente,
  la boucle de repos du noyau execute le travail (`win32_pending_run_one()`
  dans `src/kernel/init/kernel.c`) et journalise `win32: child done '<exe>'
  exit N`. **Limité** : un seul contexte ring 3, les enfants sont
  cooperatifs (mis en file, executes a l'attente ou au repos), pas concurrents.
- **GetExitCodeProcess (736)** : code de sortie de l'enfant, ou 259
  (`STILL_ACTIVE`) tant qu'il n'a pas tourne ; `CloseHandle` sur un handle de
  processus libere le creneau.
- **LoadLibraryA/W** : un nom nu cherche d'abord la DLL a cote de l'exe
  (`pe_exe_path()`), puis dans `/apps`, puis dans le repertoire courant. Export
  par nom et par ordinal (`GetProcAddress`), export `NONAME` introuvable par
  nom (127), `FreeLibrary` reel, erreurs 126 (`ERROR_MOD_NOT_FOUND`) et 127
  (`ERROR_PROC_NOT_FOUND`).
- **CreateFileMappingA / MapViewOfFile** : vue lecture/ecriture sur un
  fichier ; les octets ecrits sont vides sur disque a la liberation de la vue
  (`UnmapViewOfFile` -> `win32: flushed file mapping '<chemin>' N bytes`).
  `CloseHandle` sur un handle de section decremente les handles, ferme le
  fichier et libere la section anonyme quand plus aucune vue ni handle ne la
  tient.
- **Redimensionnement des fichiers mappes (0.1.813)** : `CreateFileMappingA`
  avec une taille plus grande que le fichier (ou sur un fichier vide) etend
  le fichier par `vfs_ftruncate` avant de creer la section
  (`win32: CreateFileMappingA grows file to N bytes`) ; `MapViewOfFile` voit
  la taille demandee (anciens octets conserves, fin zeroee) et
  `win32_end` vide la vue sur disque a la fermeture, y compris quand le
  processus se termine par une faute non geree.
- **Objets d'attente noyau (0.1.813)** : `CreateEventA`/`CreateMutexA`/
  `CreateSemaphoreA` (et `CreateMutexW`) acceptent un nom ; la table
  `wsyncs` est un registre noyau global (hors snapshot de processus) et les
  objets nommes survivent a la sortie de leur createur. `OpenEventA`,
  `OpenMutexA`, `OpenSemaphoreA` (API 737-739) retrouvent un objet nomme
  (erreur 2 s'il manque) ; les handles sont suivis par processus et liberes
  a `CloseHandle` et `win32_end`. Le proprietaire d'un mutex est un `oid`
  unique par thread. `WaitForSingleObject` et `WaitForMultipleObjects`
  (wait-any, wait-all, 1 a 16 handles, delai) testent/consomment les objets,
  executent les enfants cooperatifs en attente, bloquent le thread
  (`win32: WaitForMultipleObjects blocks tid N`) et le reveillent avec
  l'index signale ou `WAIT_TIMEOUT` (0x102).
- **Shell / Explorateur** : `start <prog.exe>` et le double-clic d'un `.exe`
  dans l'Explorateur passent par `win32_spawn` (mise en file, execution par
  la boucle de repos) ; le prompt rend la main tout de suite
  (`shell: start queued <chemin>`).
- **Preuves** : `tools/tests/test-pe-seh.py` section [11] avec
  `Lot10Child.exe`, `Lot10Parent.exe`, `Lot10DllProbe.exe` +
  `Lot10Side.dll` (copiee a cote de la sonde dans `/tmp`), `Lot10MapProbe.exe`
  et `start /apps/Lot10Child.exe` ; `Lot10GrowMap.exe` (croissance de
  fichier vide et existant), `Lot10FaultMap.exe` + `Lot10GrowMap.exe
  --check-fault` (vidage sur faute), `Lot10SyncProbe.exe` +
  `Lot10SyncChild.exe` (objets nommes partages, WTM any/all/delai, reveil
  par thread) dans la section [11] ; `Lot11Threads.exe` + `Lot11SharedReader.exe`
  (trois fils préemptifs dont un `_beginthreadex`/`_endthreadex`, compteur
  partagé 3000 dans `WC_Lot11Shared`, second processus qui lit 3000 par
  `OpenFileMappingA`, libération au dernier handle) dans la section [12] ; E1M2 a trois monstres et sortie E1M2 ->
  E1M3 dans [7b] (voir `docs/apps/JEUX-EXE.md`).

## Lot jeux et compatibilite .exe 0.1.838 : SQLite 3.55.0, registre, fichiers positionnes, tas

Base `main` 0.1.837 (les lots noyau 0.1.830 et suivants restent en place), version finale 0.1.838.

### API Win32 ajoutees (ids 741..794, `WIN32_API_COUNT` 794 ; les ids 0..740 de main, dont CreateProcessA/W, GetExitCodeProcess, OpenEvent/Mutex/SemaphoreA et OpenFileMappingA, sont conserves)

- Code : `src/kernel/compat/win32/{win32.c,win32_ucrt.h,win32_gui.inc}`,
  `src/kernel/include/win32_api.h`, `src/kernel/fs/binfmt_pe_run.c`.
- Imports de `sqlite3.exe` : fibres et TLS (`FlsAlloc`, `FlsFree`,
  `FlsGetValue`, `FlsSetValue`, `IsThreadAFiber`), verrous SRW
  (`InitializeSRWLock`, `AcquireSRWLockExclusive`,
  `ReleaseSRWLockExclusive`, `TryAcquireSRWLockExclusive`), sections et
  listes (`InitializeSListHead`, `InterlockedPushEntrySList`,
  `InterlockedFlushSList`), code page et locale (`GetACP`, `GetOEMCP`,
  `GetCPInfo`, `IsValidCodePage`, `CompareStringW`, `GetStringTypeW`,
  `LCMapStringW`, `EnumSystemLocalesW`, `GetLocaleInfoW`,
  `GetUserDefaultLCID`, `IsValidLocale`, `SystemTimeToTzSpecificLocalTime`),
  tas (`HeapCreate`, `HeapDestroy`, `HeapCompact`, `HeapValidate`),
  fichiers et E/S (`CreateFileMappingW`, `GetFileSizeEx`,
  `SetFilePointerEx`, `SetEndOfFile`, `LockFileEx`, `UnlockFileEx`,
  `FlushViewOfFile`, `GetOverlappedResult`, `PeekNamedPipe`,
  `FindFirstFileW`, `FindFirstFileExW`, `FindNextFileW`,
  `SetFileAttributesW`, `GetDriveTypeW`, `FormatMessageW`),
  processus et threads (`CreateProcessW`, `GetExitCodeProcess`,
  `WaitForSingleObjectEx`, `FreeLibraryAndExitThread`, `GetModuleHandleExW`,
  `SetEnvironmentVariableW`, `SetStdHandle`, `OutputDebugStringW`,
  `DebugBreak`, `EncodePointer`, `RtlPcToFileHeader`, `RtlCaptureContext`,
  `UnhandledExceptionFilter`). `W` et `A` partagent le meme etat noyau.
- **Tas** : `HeapAlloc`/`HeapReAlloc`/`HeapFree`/`HeapSize` tiennent des
  metadonnees par bloc (`wheap`, 8192 entrees, taille arrondie a 16 octets,
  remises a zero par `win32_begin`). `HeapSize` lit le pointeur en `a3`
  (3e argument Win64) et rend la taille reelle du bloc.
- **Fichiers positionnes** : `ReadFile` et `WriteFile` lisent le 5e argument
  `lpOverlapped` sur la pile quand il est non nul et positionnent le
  descripteur VFS sur `Offset` (octets 16..23 de `OVERLAPPED`) avant l'E/S ;
  `InternalHigh` est mis a jour avec le nombre d'octets transferes. Sans ce
  positionnement, SQLite ecrivait ses pages a l'offset courant et la base
  etait refusee (`file is not a database`).
- **Entree standard pipe** : `ReadFile(STD_INPUT_HANDLE)` lit le tube du shell
  (`shell_pipe_read`) ou la redirection `<` (`shell_input_read`) ;
  `GetFileType(STD_INPUT_HANDLE)` rend `FILE_TYPE_PIPE` (3) et
  `GetConsoleMode(STD_INPUT_HANDLE)` echoue avec `ERROR_INVALID_HANDLE` (6)
  des qu'un tube ou une entree redirigee est lie. SQLite lit alors son script
  SQL sur stdin au lieu de rester en mode interactif.
- **PEB et parametres de processus** : `binfmt_pe_run.c` renseigne
  `PEB+0x20` (`RTL_USER_PROCESS_PARAMETERS` a `PE_PARAM_BASE+0x800`),
  `PEB+0x30` (`ProcessHeap`), les versions OS, un `Ldr` minimal et les
  chaines UTF-16 (repertoire courant, chemin DLL, chemin image, ligne de
  commande, environnement). `ucrt_build_args` respecte les guillemets : un
  argument entre guillemets (ex. SQLite `:memory: "select 40+2 as answer;"`)
  reste un seul element de `wargv`, au lieu d'etre decoupe sur les espaces.
- **Registre** : registre en memoire noyau (64 cles, 24 valeurs, 256 octets)
  adosse aux API `RegCreateKeyExA/W`, `RegOpenKeyExA/W`, `RegSetValueExA/W`,
  `RegQueryValueExA/W`, `RegDeleteValueA/W`, `RegDeleteKeyA/W`,
  `RegEnumKeyExA/W`, `RegEnumValueA/W`, `RegCloseKey` ;
  `HelloCompat.exe regwrite/regread` le prouve dans `test-pe.py`.
- **Console** : `CONOUT$`, `CONIN$` et `CONERR$` renvoient les handles std ;
  `GetStartupInfoW` est un stub reel ; `WriteConsoleW` et `WriteFile`
  passent par la console WindClone.
- **Binaire SQLite** : reconstruit depuis l'amalgamation officielle 3.55.0
  (domaine public, `-Os`, shell reduit, shims UCRT locaux) pour faire 907 264
  octets au lieu de 4 392 960 : un binaire plus gros depassait le seuil memoire
  de l'initrd en 512 Mio et provoquait l'OOM de fzf/gron. Version, requetes,
  creation et relecture de base sont verifiees ci-dessous.
- **Preuve SQLite** : `tools/tests/freeware-test.py` execute
  `perun /apps/sqlite3.exe --version` (`3.55.0`), une requete en memoire
  (`select 40+2 as answer;` -> `42`), un script SQL en tube qui cree
  `/tmp/sq.db` (`sqlite-ok`), puis relit la base persistee avec
  `type /tmp/sqlr.sql | perun /apps/sqlite3.exe /tmp/sq.db`
  (`sqlite-ok`, code 0). Captures PNG reelles `captures/freeware-sqlite-01.png`
  a `04.png`, et `captures/solitaire-0.1.838.png` /
  `captures/solitaire-0.1.838-2.png` pour le solitaire.
- **Solitaire** : `U` annule la derniere action (pile de 32 instantanes du
  plateau) ; `/solitaire.save` enregistre aussi le plateau codage hex
  (`board=...`) et le rouvrir reprend la partie (`solitaire: resumed stock=...
  waste=... score=...`). `N` distribue une nouvelle partie et vide la pile.
- **OVERLAPPED 64 bits corrige** : `OVERLAPPED.Offset` (DWORD a +16) et
  `OVERLAPPED.OffsetHigh` (DWORD a +20) sont lus separement et combines en
  `int64_t` pour `vfs_seek`; l'offset n'est jamais ecrase. La completion
  ecrit `Internal=0` a +0 et `InternalHigh=octets transferes` a +8 ;
  `GetOverlappedResult` relit `InternalHigh` et rend le nombre dans
  `lpNumberOfBytesTransferred`. En cas d'offset hors limites, `ReadFile` /
  `WriteFile` rendent 0, zeroent `lpNumberOfBytesRead` et posent l'erreur 87.
  `HelloCompat.exe overlap` (`test-pe.py` section 18) ecrit/relit a l'offset
  16, puis tente une ecriture a `0x100000010` (`OffsetHigh=1`) : elle n'est
  pas repliee sur l'offset 16, les octets a 16 restent `MID16` et la taille
  reste 21. Les fichiers VFS tmpfs sont limites a 4 Mio (4 194 304 octets).
- **Tas, threads, GDI, registre** : `HelloCompat.exe api801` verifie
  `SetThreadPriority`/`GetThreadPriority`, `GetTimeZoneInformation`,
  `CreateFontA`, `ExtCreatePen`, `HeapAlloc`/`HeapSize`/`HeapReAlloc`/
  `HeapFree`; `HelloCompat.exe regwrite` puis `regread` dans un second
  processus verifient le registre noyau. `test-pe.py` sections 16 a 18
  exigent `pe: exit=0` pour chaque mode.
- **Moteur de cartes** : `src/kernel/include/wccards.h` fournit les regles
  pures reutilisables (encodage carte, `wc_deck_fill`, `wc_deck_shuffle`,
  `wc_card_to_tableau`, `wc_card_to_foundation`). Le solitaire l'utilise pour
  la distribution, le melange et les poses ; `U` annule, `N` redistribue.
- **Limites** : les verrous de fichier sont cooperatifs (succes sans conflit
  entre processus), `CreateProcessW` reste local a WindClone, les API de
  locale renvoient les valeurs par defaut, les fichiers VFS tmpfs sont
  limites a 4 Mio (pas de fichier sparse > 4 Gio), et le rendu GDI reste
  celui du lot 0.1.782.

## Lot jeux et compatibilite .exe 0.1.856 : OVERLAPPED asynchrone, stubs Win32, nasm.exe

Base `main` 0.1.855 (WinCraft 0.1.855 fusionne), version finale 0.1.856, issue #278.

### OVERLAPPED : lectures/ecritures asynchrones et offsets

- Un handle ouvert avec `FILE_FLAG_OVERLAPPED` (bit 0x40000000 du 6e argument
  de `CreateFileA/W`) refuse un `ReadFile`/`WriteFile` sans `OVERLAPPED`
  (erreur 87) et rend `FALSE` avec `ERROR_IO_PENDING` (997) quand un
  `OVERLAPPED` est fourni : `Internal` passe a `STATUS_PENDING` (0x103),
  `lpNumberOfBytesRead/Write` recoit 0, le transfert est mis en file
  (`st.aio`, 8 emplacements, echeance 4 ticks = 40 ms). A l'echeance
  (`win32_aio_poll`), l'E/S VFS est executee a l'offset `Offset`/`OffsetHigh`
  (16/20) sans ecraser l'offset, puis `Internal=0`, `InternalHigh=octets
  transferes` et `OVERLAPPED.hEvent` est signale (`SetEvent` reel).
  `GetOverlappedResult(h, ov, &n, bWait)` : `bWait=FALSE` rend `FALSE` avec
  `ERROR_IO_INCOMPLETE` (996) tant que l'operation n'est pas finie, `bWait=TRUE`
  attend l'echeance et rend le nombre d'octets ; le resultat sort dans
  `lpNumberOfBytesTransferred` (3e argument, corrige).
- E/S positionnee synchrone (handle normal avec `OVERLAPPED`, cas SQLite) :
  la position courante du descripteur est sauvee puis restauree autour de
  l'operation ; l'offset reste 16/20 lu separement, un offset > 0x3FFFFF
  (limite tmpfs 4 Mio) rend 87 et zeroe le compteur. La completion ecrit
  `Internal=0`/`InternalHigh=n` et signale `hEvent` s'il est fourni.
- Preuve : `HelloCompat.exe asyncio` (section 19 de `test-pe.py`) :
  write async a l'offset 8 -> 997/Offset=8/w=0, `GetOverlappedResult FALSE`
  -> 996, attente de l'evenement puis completion n=6/InternalHigh=6/Offset=8,
  relecture `ASYNC8` a l'offset 8, lecture a l'offset 0 -> completion 0 octet
  (EOF), deux operations en vol (write offset 0 + read offset 8) gardent
  chacune leur offset, write positionne sur handle normal a l'offset 4 ne
  deplace pas le pointeur (lecture suivante a 0 rend `Z`). Journal noyau :
  `win32: WriteFile async pending ov ... offset 8 len 6`,
  `win32: async IO complete ov ... bytes 6 status 0`.

### Stubs Win32 completes

- **IOCP** (`CreateIoCompletionPort`, `PostQueuedCompletionStatus`,
  `GetQueuedCompletionStatusEx`) : file reelle de 16 entrees
  (`st.iocp_q`), handle `0x7100` ; association d'un fichier a un port
  existant, attente avec delai, ecriture de `OVERLAPPED_ENTRY` 32 octets
  (key, overlapped, Internal, octets) et `WAIT_TIMEOUT` (258) si vide ;
  `CloseHandle` sur le port libere la file.
- **Verrous de fichier** (`LockFileEx`/`UnlockFileEx`) : table de 16 verrous
  (handle, offset, longueur 64 bits) ; un chevauchement sur un autre handle
  echoue avec `ERROR_LOCK_VIOLATION` (33), un deverrouillage absent rend 158.
  Les verrous sont cooperatifs (pas de blocage par un autre processus).
- **`GetFileInformationByHandleEx`** : classes 0 `FileBasicInfo` (40 octets,
  dates FILETIME, attribut 0x80), 1 `FileStandardInfo` (24 octets, taille,
  allocation, liens), 2 `FileNameInfo` (longueur + chemin UTF-16) ; tampon
  trop petit -> 24 (`ERROR_INFO_LENGTH_MISMATCH`), classe inconnue -> 87.
- **`FlushViewOfFile`** : retrouve la vue mappee, reecrit les pages dans le
  fichier (`win32: flushed file mapping ...`) et journalise
  `win32: FlushViewOfFile va ... bytes N` ; ADRESSE inconnue -> 87.
- **`AddDllDirectory`** : enregistre jusqu'a 4 repertoires normalises
  (journal `win32: AddDllDirectory '/tmp/'`) et rend un cookie `0x7D01+` ;
  `LoadLibraryA/W` cherche aussi ces repertoires pour un nom nu.
- **`AddVectoredContinueHandler`** : table `st.vch` (4 entrees, `first`
  respecte), identifiant unique, retrait par `RemoveVectoredExceptionHandler`
  (`win32: RemoveVectoredContinueHandler`) ; les handlers sont enregistres et
  retires, leur invocation sur `CONTINUE_EXECUTION` reste a faire.
- **`SetFileCompletionNotificationModes`** : enregistre les drapeaux sur le
  handle (`win32: SetFileCompletionNotificationModes flags N`) ; les modes de
  notification n'ont pas d'effet observable tant que l'evenement est toujours
  signale. `WaitForSingleObjectEx` passe par le vrai `WaitForSingleObject`.
- Preuve : `HelloCompat.exe stubs` (section 20 de `test-pe.py`) : 2 entrees
  IOCP postees puis lues (11/0x111/0x1234 et 22/0x222/0x5678) puis timeout
  258 ; verrou exclusif 0..10 sur A, chevauchement refuse 33 sur B, verrou
  20..25 accepte, deverrouillages ; info basic/standard/name ; tampon 4
  octets -> 24 ; `FlushViewOfFile` relu avant `UnmapViewOfFile` ; cookie
  `AddDllDirectory` ; VCH enregistre/retire ; mode notification.

### UCRT pour nasm.exe (ids 795..817, `WIN32_API_COUNT` 817)

- 23 fonctions UCRT ajoutees a `win32_api.h`/`win32_ucrt.h` :
  `_chsize_s`, `_fseeki64`, `_ftelli64`, `_waccess`, `_wstat64`, `fgetc`,
  `fputs`, `iscntrl`, `ispunct`, `isxdigit`, `mbrlen`, `mbsrtowcs`, `putc`,
  `remove`, `strcspn`, `strpbrk`, `strtol`, `strtoll`, `strtoul`, `strtoull`,
  `tolower`, `toupper`, `ungetc`. Implementations reelles (stat/access sur
  VFS, troncature, positionnement, ctype, conversion ASCII UTF-16, `strto*`
  avec saturation et endptr, `fputs`/`ungetc` sur flux).

### Nouvel executable libre : NASM 2.16.03

- `resources/freeware/nasm.exe` (binaire officiel Windows x64 non modifie,
  510 880 octets, sha256
  `a93276636266516421cc9b422f47476c21f7a2949f1ae251556b2f1d33a3be04`),
  source `resources/freeware/nasm-2.16.03-source.tar.xz`, licence 2-clause
  BSD dans `resources/freeware/nasm-LICENSE.txt`, copie dans `/apps/nasm.exe`
  par `tools/build/mkinitrd.sh` ; credite dans `docs/CREDITS.md` et
  `NOTICE.md`.
- Preuve : `tools/tests/freeware-test.py` lance `perun /apps/nasm.exe -v`
  (affiche `NASM version 2.16.03`, `pe: exit=0`, capture reelle
  `captures/freeware-nasm-01.png`) puis assemble `/tmp/nasm-test.asm` en
  binaire (`-f bin ... -o /tmp/nasm-test.bin`, `pe: exit=0`).

### Solitaire et captures

- Captures renommees avec la version publiee : `captures/solitaire-0.1.856.png`
  et `captures/solitaire-0.1.856-2.png` (anciens noms 0.1.838) ; nouvelle
  capture reelle `captures/solitaire-0.1.856-jeu.png` prise sur l'ISO 0.1.856
  par `games-save-test.py` et ouverte a l'oeil.

## Lot jeux et compatibilite .exe 0.1.870 : AddVectoredContinueHandler reel, OVERLAPPED offset non nul, PeekNamedPipe, picol

Base `main` 0.1.869 (lot langages), version finale 0.1.870, issue #291.

### AddVectoredContinueHandler : invocation reelle sur CONTINUE_EXECUTION

- Les handlers enregistres par `AddVectoredContinueHandler` (table `st.vch`,
  4 entrees, `first` respecte) sont maintenant appeles en ring 3 avec
  `EXCEPTION_POINTERS*` (`SEH_PAGE_PTRS`) apres qu'un handler (VEH, filtre
  `__try`/`__except` ou filtre non gere) a repondu `CONTINUE_EXECUTION` et
  avant la reprise : upcall `CB_SEH_VCH`, journal
  `win32: seh vch call 0x...`.
- Chaque handler peut modifier le CONTEXT ; s'il rend
  `EXCEPTION_CONTINUE_EXECUTION`, le CONTEXT est applique et l'execution
  reprend (`win32: seh vch continued rip=0x...`). S'il rend
  `EXCEPTION_CONTINUE_SEARCH`, le handler suivant est appele ; quand la liste
  est epuisee, l'execution reprend avec le CONTEXT produit par le premier
  handler (`win32: seh continue resumed rip=0x...`). Un `CONTINUE_EXECUTION`
  sur exception non-continuable reste refuse avant les continue handlers.
- Preuve : `tests/pe/hello_seh.c` installe `MyVch` via
  `AddVectoredContinueHandler(1, MyVch)`. Au premier `CONTINUE_EXECUTION`
  (division par zero corrigee par le VEH), `MyVch` change `ctx->Rax` de
  0x5A5A a 0x5A5B et rend `CONTINUE_EXECUTION` : HelloSeh affiche
  `pe-seh: veh result=0x5a5b` (`win32: seh vch call`, `pe-seh: vch called
  code=0xc0000094 count=1`, `win32: seh vch continued`). Au second (filtre
  non gere), `MyVch` rend `CONTINUE_SEARCH` et l'execution reprend
  (`pe-seh: vch called ... count=2`, `win32: seh continue resumed`) :
  `pe-seh: vch removed=1 calls=2 cont=1`. Scenario
  `tools/tests/test-pe-seh.py` section [1].

### OVERLAPPED a offset non nul : preuve etendue

- L'E/S asynchrone a offset non nul (0.1.856) est maintenant prouvee sur un
  offset 4096 au-dela de la fin du fichier : write async a 4096 -> 997,
  completion 8 octets (`win32: WriteFile async pending ov ... offset 4096
  len 8`), relecture async a 4096 -> `TAIL4096`, lecture async dans le trou
  a 4094 -> deux octets zero (tmpfs etend le fichier avec des zeros). Un
  `OffsetHigh` non nul (0x100000000, hors limite tmpfs 4 Mio) sur handle
  overlapped rend FALSE et `GetLastError()==87` avant mise en file, sans
  toucher `Offset`/`OffsetHigh`.
- Preuve : `HelloCompat.exe asyncio` (section 19 de `test-pe.py`) :
  `pe-compat: async null=ok pending=ok completion=ok eof=ok overlap2=ok
  pos=ok high87=ok at4096=ok gap=ok`.

### Stub Win32 : PeekNamedPipe reel

- `PeekNamedPipe` (id 782) ne rend plus 0 : sur un tube anonyme
  `CreatePipe`/`_popen`, il copie sans consommer jusqu'a `nBufferSize`
  octets bufferises dans `lpBuffer`, ecrit leur nombre dans `lpBytesRead`,
  le total bufferise dans `lpTotalBytesAvail` et 0 dans
  `lpBytesLeftThisMessage` (flux d'octets) ; un cote ecriture ou un handle
  qui n'est pas un tube echoue avec `ERROR_INVALID_HANDLE` (6), un pointeur
  invalide avec 87. Journal `win32: PeekNamedPipe avail N read N`.
- Preuve : `HelloCompat.exe stubs` (section 20) : `CreatePipe`, `WriteFile`
  `PEEK-782` (8 octets), Peek 3 octets -> got=3 avail=8 left=0 `PEE`, Peek
  16 -> got=8 avail=8 `PEEK-782`, `ReadFile` relit 8 octets, Peek apres
  lecture -> got=0 avail=0, Peek sur l'ecriture -> FALSE/6. Sortie
  `peek=ok`.

### Nouvel executable libre : picol 2

- `resources/freeware/picol/picol.c` (source non modifie, Picol 2,
  Salvatore Sanfilippo, BSD-3-Clause), `resources/freeware/picol/crt.c`
  (demarrage MIT WindClone, shims `isupper`/`strtod`), licence
  `resources/freeware/picol-LICENSE.txt`, binaire
  `resources/freeware/picol.exe` (25 274 octets, sha256
  `06b290446fba782b64e0869d586458b6234ec447a92abe738e6fba16bedffb56`,
  importe `WIN32.dll` seulement), copie dans `/apps/picol.exe` par
  `tools/build/mkinitrd.sh` ; script `rootfs/tmp/picol-test.tcl`.
- Preuve : `tools/tests/freeware-test.py` : `perun /apps/picol.exe
  /tmp/picol-test.tcl` affiche `hello windclone` puis `n=6` et sort avec
  `pe: exit=0` ; capture reelle `captures/freeware-picol-01.png`.

### Notes

- `yq 4.30.8` (12,8 Mio) a ete retire avant livraison : ajoute a l'initrd, il
  epuisait la RAM de la VM 512 Mio (`OOM pmm_alloc_frame exhausted`,
  `pe: refused /apps/fzf.exe`). Rien de yq n'est conserve.

## Lot jeux et compatibilite .exe 0.1.874 : SEH DLL, TLS par thread, modules, ordinaux, ressources

Base `main` 0.1.873 (lot Base Unix), version finale 0.1.874. Quatre APIs nouvelles (ids 818
a 821, `WIN32_API_COUNT` 821) et les manques du document combles dans
l'ordre : SEH, TLS, threads, sections critiques, chargement de DLL, imports
par ordinal, ressources.

### SEH dans les DLL chargees dynamiquement

- `seh_image_lookup` ne suppose plus que la trame appartient a l'exe : il
  passe par `pe_module_for_addr(rip)` (`src/kernel/fs/binfmt_pe_run.c`), qui
  reconnait l'exe, `WIN32.DLL` et chaque DLL maison chargee. Le module
  proprietaire est memorise (`seh.scope_base`, `seh.catch_base`) et sert aux
  RVA de la table de portee : handler de langue `__C_specific_handler`,
  filtres, cibles `__except` et `__finally`, cibles de `RtlUnwindEx`.
- Journal : `win32: seh pdata hit rip=0x51...` (adresse dans la DLL),
  `win32: seh filter call 0x51...`, `win32: seh except rip=... -> ...`.
- Preuve : `tests/pe/hello_modseh.c` + `hello_modseh.S` produisent
  `HelloModSeh.dll` (`modseh_probe` avec `.pdata`/`.xdata` et deux portees).
  `HelloModules.exe` appelle `modseh_probe(1)` (division par zero -> 4242) et
  `modseh_probe(2)` (ecriture a `0x10` -> 4343) ; le filtre tourne en ring 3
  et journalise `win32: OutputDebugString modseh: filter divide` puis
  `... filter access violation`.

### TLS et FLS dynamiques par thread

- `struct wthread` porte `tls_dyn[64]` et `fls_dyn[64]` ; le thread principal
  utilise `st.tls` et `st.fls`. `TlsGetValue`/`TlsSetValue` et
  `FlsGetValue`/`FlsSetValue` lisent le tableau du thread courant
  (`wt_tls_arr`/`wt_fls_arr`), `TlsAlloc`/`FlsAlloc` gardent des masques
  globaux distincts (`st.tls_used`, `st.fls_used`) et remettent le slot a
  zero pour tous les threads. FLS n'est plus un alias de TLS.
- Preuve : `HelloModules.exe` alloue un slot TLS et un slot FLS, pose
  `0x1111`/`0x2222` dans le thread principal, lance deux threads qui lisent
  zero puis posent `0xA101`/`0xB101` et `0xA202`/`0xB202` ; le thread
  principal relit `0x1111`/`0x2222` (`pe-mod: tls per thread ok`).
- Limite restante : le bloc TLS statique du PE (modele `.tls`) est copie
  par thread, mais les callbacks TLS ne sont appeles que pour le thread
  principal au chargement ; une DLL avec repertoire TLS reste refusee.

### Threads, sections critiques

- `GetThreadId` (820) et `OpenThread` (821) reels : un handle de thread reste
  son `tid` ; `GetThreadId` accepte le pseudo-handle -2 et un handle ouvert,
  `OpenThread` rend le handle si le tid appartient au processus courant.
  `GetExitCodeThread` relit le code rendu (`pe-mod: threads exitcode/id ok`).
- `TryEnterCriticalSection` (272) n'est plus un stub : il appelle
  `wt_cs_try_acquire` (recursion du proprietaire admise, 0 si un autre thread
  possede la section, sans bloquer). Preuve croisee : `cs try cross-thread`
  (0 tant que le principal tient la section, 1 apres `LeaveCriticalSection`).
- `InitializeCriticalSectionAndSpinCount` (818) et
  `SetCriticalSectionSpinCount` (819) : le compteur est stocke a `+32`
  (borne 0x7FFFFFFF) et `Set...` rend l'ancienne valeur (`cs spin/try ok`,
  ancienne valeur `0x1234`). Le compteur est informatif : l'attente reste
  cooperative (blocage du thread, pas de boucle de rotation active).

### Chargement de DLL, references, modules

- `LoadLibraryA/W/ExA/ExW` sur une DLL deja chargee rend le meme handle et
  incremente `refs` (`pe: dll already loaded ... refs 2`) sans rappeler
  `DllMain`. `FreeLibrary` decremente ; tant que `refs > 0` le module reste
  en place (`win32: FreeLibrary 0x... refs left 1`) et `DllMain` detach n'est
  appele qu'au dernier `FreeLibrary`, suivi de `pe_forget_dll`.
- `GetModuleHandleA/W` par nom retrouve les DLL maison chargees, l'exe et
  les DLL systeme ; `GetModuleFileNameA/W` rend le vrai chemin VFS d'une DLL
  chargee (`pe_module_path`) ; `GetModuleHandleExW` traite
  `GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS` (via `pe_module_for_addr`), le nom
  et zero. Erreurs 126/87 posees correctement.
- **Imports entre DLL maison** : `bind_imports` accepte un import dont la
  DLL n'est pas systeme si elle est deja chargee ; il lie l'entree a la
  table d'exports de cette DLL (nom ou ordinal). Journal
  `pe: resolved 2 imports for /apps/HelloModA.dll from HelloModB.dll at 0x...`.
  Preuve : `HelloModA.dll` importe `ModBAdd` et `ModBMsg` de
  `HelloModB.dll` (chargee avant), `ModACallB(20) == 442` et la chaine
  relocalisee de B revient par A (`pe-mod: dll A load+import ok`).
- **Ordinal** : `ModBOrd @7 NONAME` n'a pas de nom ; `GetProcAddress(hb, 7)`
  le resout (`win32: GetProcAddress ordinal 7 -> 0x...`) et l'appel rend 45 ;
  la resolution statique par ordinal partage `export_by_ordinal` (deja
  prouvee sur `WIN32.DLL`). Un import ordinal d'une DLL maison vers une autre
  passe par le meme `resolve_import`.
- Limites : une DLL importee doit etre chargee avant celle qui l'importe
  (pas de chargement recursif des dependances) ; la DLL systeme reste une
  seule image `WIN32.DLL` ; pas de TLS de DLL.

### Ressources des DLL maison

- `FindResourceA/W`, `FindResourceExA/W`, `LoadResource`, `LockResource`,
  `SizeofResource` et `LoadStringA/W` utilisent deja `pe_module_bounds`, qui
  couvre les DLL chargees : le test le prouve avec le `hModule` de
  `HelloModB.dll` (STRINGTABLE 201 -> `from ModB resource`, RCDATA 101 ->
  `MODB-DATA-873`, 13 octets) et celui de `HelloModA.dll` (STRINGTABLE 202),
  tout en gardant la chaine 101 de l'exe (`from main resource`) comme
  temoin de la separation des modules (`pe-mod: dll B string/rcdata ok`).

### Preuves et fichiers

- Nouveaux exemples : `tests/pe/hello_modules.c/.rc`, `hello_moda.c/.rc/.def`,
  `hello_modb.c/.rc/.def` + `hello_modb_data.txt`, `hello_modseh.c/.S/.def`.
- Scenario : `tools/tests/test-pe-modules.py` (`make test-pe-modules`) lance
  picol 2 (`/apps/picol.exe /tmp/picol-test.tcl` -> `hello windclone`,
  `n=6`, `pe: exit=0`) puis `HelloModules.exe`, verifie les lignes `pe-mod:`
  et les journaux du noyau, capture reelle `captures/pe-modules-01.png`.
- Aucun composant tiers ajoute pour ce lot (picol 2 etait deja credite).

### Limites restantes

- Pas de TLS de DLL ni de callbacks TLS pour les threads secondaires ; pas
  de chargement automatique d'une dependance DLL.
- `OpenThread`/`GetThreadId` restent limites au processus courant ; pas de
  `CreateRemoteThread`.
- Attente des sections critiques cooperative : `SpinCount` stocke mais non
  utilise pour une rotation active.

## Lot jeux et compatibilite .exe 0.1.895 : LISTBOX/LISTVIEW, dialogues, GDI double tampon, c4

Base `main` 0.1.893 (0.1.895 publie), issue #304. Les deux premiers manques
de la section « Ce qui manque encore » du lot 0.1.805 sont traites, plus un
executable libre supplementaire et la stabilisation de `test-pe-seh.py`.

### Controles LISTBOX et LISTVIEW, barres de defilement

- Nouveaux IDs d'API 822..836 (`WIN32_API_COUNT` 837) dans
  `src/kernel/include/win32_api.h` ; `api_call` route 822..836 vers
  `win32_gui_call` (`src/kernel/compat/win32/win32.c`).
- **LISTBOX** (classe `LISTBOX`, controle 7) : vrai etat par controle
  (`struct win32_lbox`, 4 listboxes, 32 entrees de 127 octets max) et rendu
  dans la fenetre parente. Messages reels : `LB_ADDSTRING`,
  `LB_INSERTSTRING`, `LB_DELETESTRING`, `LB_RESETCONTENT`, `LB_SETCURSEL`,
  `LB_GETCURSEL`, `LB_GETCOUNT`, `LB_GETTEXTLEN`, `LB_GETTEXT`,
  `LB_SETTOPINDEX`, `LB_GETTOPINDEX`, `LB_SETSEL`, `LB_GETSEL` ; clic souris
  et fleches haut/bas selectionnent, journal
  `win32: listbox select hwnd 0x.. idx N text '...'`, notification
  `WM_COMMAND`/`LBN_SELCHANGE` postee au parent avec `LBS_NOTIFY`.
- **LISTVIEW** (classe `SysListView32`, controle 8) : vraie vue rapport
  (`struct win32_lview`, 2 vues, 4 colonnes, 32 lignes, cellules de 47
  octets) dessinee avec en-tetes, selection et defilement. Messages reels :
  `LVM_INSERTCOLUMNA/W` (0x101B/0x1061), `LVM_INSERTITEMA/W`
  (0x1007/0x104D), `LVM_SETITEMTEXTA/W` (0x102E/0x1074),
  `LVM_GETITEMTEXTA/W` (0x102D/0x1073), `LVM_GETITEMCOUNT` (0x1004),
  `LVM_DELETEALLITEMS` (0x1009), `LVM_GETNEXTITEM` (0x100C),
  `LVM_GETSELECTEDCOUNT` (0x1032), `LVM_SETITEMSTATE` (0x102B),
  `LVM_GETITEMSTATE` (0x102C), `LVM_SETEXTENDEDLISTVIEWSTYLE` (0x1036) ;
  clic et fleches selectionnent (`win32: listview select hwnd 0x.. row N
  text '...'`).
- **Barres de defilement** : `SetScrollInfo`, `GetScrollInfo`,
  `SetScrollPos`, `GetScrollPos`, `SetScrollRange`, `GetScrollRange`,
  `ShowScrollBar`, `EnableScrollBar` (IDs 826..833). Etat par fenetre
  (`sb_min/sb_max/sb_page/sb_pos/sb_show/sb_enabled`), `SCROLLINFO` x64
  (cbSize/fMask/nMin/nMax/nPage/nPos/nTrackPos) ; une barre verticale avec
  pouce est dessinee a droite de la fenetre quand `ShowScrollBar(TRUE)` et
  plage non vide. Journaux `win32: SetScrollInfo ... pos N page N range A..B`,
  `win32: SetScrollPos N`, `win32: EnableScrollBar flags N`.
- Limites : pas de barre horizontale dessinee (l'etat est stocke), pas de
  notification `WM_VSCROLL`/`WM_HSCROLL`, pas de fleches ni glisser de pouce,
  pas de multi-selection, icones, cases a cocher, owner-draw, edition de
  sous-elements ni tri de LISTVIEW.

### Dialogues communs et dialogues enfants

- **Dialogues communs** (IDs 594..597, 822..825) : `GetOpenFileNameA/W`,
  `GetSaveFileNameA/W`, `ChooseColorA/W`, `ChooseFontA/W` ouvrent une vraie
  fenetre modale synchrone (boucle clavier brut `keyboard_take_raw` + souris
  `desktop_win32_pointer`), avec `present_window` donc visible et capturable.
  - Ouvrir/Enregistrer : liste le dossier initial via `vfs_readdir`, saisie
    du nom au clavier (retour arriere, Entree valide, Echap annule), clic sur
    une entree ; chemin relatif joint au dossier ; ecriture dans
    `lpstrFile` (A ou W) bornee par `nMaxFile` ; champs lus :
    `lpstrFile`, `nMaxFile`, `lpstrInitialDir`, `lpstrTitle`. Journaux
    `win32: GetOpenFileNameA/W open 'titre' dir '...'`,
    `... result 'chemin'`, `... cancel`.
  - `ChooseColorA/W` : palette de 8 couleurs (touches 1-8 ou clic, Entree
    valide, Echap annule), ecrit `rgbResult` (COLORREF) ; journal
    `win32: ChooseColor rgb=0xRRGGBB` / `cancel`.
  - `ChooseFontA/W` : 8 tailles (8,10,12,14,16,18,24,32 ; touches 1-8,
    haut/bas, Entree/Echap), ecrit `LOGFONT.lfHeight = -taille` et
    `iPointSize = taille * 10` ; journal `win32: ChooseFont height N`.
  - Limites : pas de filtres, pas de navigation de dossiers, pas de
    multi-selection, pas de crochet/police/choix avances ; seuls les champs
    cites sont lus ou ecrits.
- **Dialogues enfants** : `DialogBoxIndirectParamA` (836) et
  `DialogBoxIndirectParamW` lisent un `DLGTEMPLATE` + `DLGITEMTEMPLATE`
  memoire (`title`, `cdit`, position/taille, classes atomes 0x80..0x83 ou
  noms `BUTTON`/`EDIT`/`STATIC`/`LISTBOX`), creent de vrais controles
  enfants (`win32: dialog control id N ctrl C hwnd 0x.. text '...'`) et
  tournent une boucle modale par upcall `CB_DIALOG` (14) vers la procedure
  de dialogue : `WM_INITDIALOG` (0x110), messages clavier/souris routieres
  vers le controle enfant ou la procedure, `WM_COMMAND` id 1/2, Entree=1,
  Echap=2, `WM_CLOSE`. `EndDialog` pose `dlg_done`/`dlg_result` ; le retour
  de `DialogBoxIndirectParam` est la valeur passee a `EndDialog` (journal
  `win32: EndDialog N`). `GetDlgItemTextA/W` et `SetDlgItemTextA/W`
  (834/835) lisent et ecrivent le texte d'un controle enfant reel.
- Limites : `DialogBoxParamW/A` (modele dans les ressources) reste un stub
  qui rend 0 ; les donnees de creation des controles sont ignorees ; pas de
  gestion complete des styles `DS_*`, `IDOK`/`IDCANCEL` par defaut au-dela
  d'Entree/Echap, ni des controles tiers.

### GDI avance et double tampon

- Chaque `win32_memdc` garde son propre DIB hors ecran independant (deja
  reel depuis 0.1.764) ; le nouveau `gui_gdi_blit`
  (`src/kernel/compat/win32/win32_gui.inc`) compose entre deux DC reels
  (fenetre ou DIB memoire) :
  - `StretchBlt` (607) : etirement/redimensionnement reel, `SRCCOPY`,
    `NOTSRCCOPY`, `BLACKNESS`, `WHITENESS` ; source/zone bornees ; journal
    `win32: StretchBlt WxH -> WxH`.
  - `AlphaBlend` (633) : melange reel avec `SourceConstantAlpha` (0..255) ;
    journal `win32: AlphaBlend alpha N`.
  - `TransparentBlt` (634) : cle de transparence RGB reelle ; journal
    `win32: TransparentBlt key 0xRRGGBB`.
  - `SaveDC`/`RestoreDC` : pile reelle de 4 niveaux sur les DC memoire
    (pinceau, stylo, texte, fond, mode de fond, police, DIB) et 1 niveau sur
    les fenetres ; journaux `win32: SaveDC memdc level N`,
    `win32: RestoreDC memdc level N`.
- Limites : `AlphaBlend` ne lit pas l'alpha par pixel (`AC_SRC_ALPHA`), la
  copie fenetre -> DC memoire de `BitBlt` reste limitee (DIB source -> tout
  DC et fenetre -> elle-meme sont reels), les polices Unicode et
  l'anticrenelage restent limites.

### Executable libre supplementaire : c4

- **c4** de Robert Swierczek (« C in four functions », GPL-2.0,
  <https://github.com/rswier/c4>), source non modifiee
  `resources/freeware/c4/c4.c` (sha256
  `b2c79e0dba1413faffdcce3a755aa3f2be44a95cfb9ef702a014ec6f3d203fef`),
  licence `resources/freeware/c4-LICENSE.txt`, demarrage et shims
  `open/read/close` vers UCRT `resources/freeware/c4/crt.c` (MIT WindClone),
  binaire `resources/freeware/c4.exe` (22 139 octets, sha256
  `6ae03044f7cbe35d820ca5d6c9b25240d411f2aea15146d8b0335b576f9232fc`,
  importe `WIN32.dll` seul). Copie dans `/apps/c4.exe` par
  `tools/build/mkinitrd.sh`, exemple `rootfs/tmp/c4-test.c`.
- Preuve : `freeware-test.py` lance `perun /apps/c4.exe /tmp/c4-test.c` ->
  `c4 sum=10`, `exit(0) cycle = N`, `pe: exit=0`, capture
  `captures/freeware-c4-01.png`.

### Tests et stabilisation de test-pe-seh.py

- `tests/pe/hello_compat.c` gagne les modes `guictrl`, `filedlg`, `savedlg`,
  `choose`, `childdlg`, `gdi2` ; `tools/tests/test-pe.py` gagne les sections
  21 a 26 (un controle par point : LISTBOX/LISTVIEW/barres, Ouvrir A/W,
  Enregistrer, couleur/police, dialogue enfant, GDI double tampon).
- `tools/tests/test-pe-seh.py` : cause du flake Doom identifiee — le
  pistolet et le fusil ne tirent que sur un front montant
  (`fire && !g_fire_down` dans `tests/pe/doomwad.c`) et le test relachait
  puis rappuyait le bouton gauche apres seulement 0,15 s (ou 0,03 s) ;   sur un hote TCG lent, aucune image n'etait echantillonnee entre les deux, donc
  `g_fire_down` restait a 1 et le tir suivant etait perdu, jusqu'a un
  timeout `fire ammo=N`. Correctif : apres chaque relachement,
  `click_left_until` attend une nouvelle ligne `pe-doom: pos ... frame=N`
  (preuve qu'une image a vu le bouton relache) avant de rendre la main ou de
  reessayer, maintient le bouton au moins 3,5 s, et les attentes Doom trop
  serrees (mort, poursuite apres redemarrage, rotation fleches, fermeture de
  porte) sont elargies. En cas d'echec, le journal serial complet est ecrit
  dans `captures/test-pe-seh-failure.log` avec le motif attendu et l'heure.
- Autre flake Doom corrige pendant la validation : une seule pression souris
  envoyee juste apres un relachement de touche (choix de l'arme chaingun)
  peut etre perdue par le tampon de sortie 8042 quand claviers et souris
  arrivent en meme temps ; le test attend maintenant 0,4 s apres la touche,
  garde le bouton enfonce jusqu'a 4 tirs et reessaie apres une image vue
  bouton relache. Le test de molette envoie un cran a la fois et attend sa
  ligne `pe-doom: wheel ...` avant le cran suivant (fini les doubles crans
  comptes en retard). Les touches 3/4 et -/= sont tenues jusqu'a ce que le
  journal du jeu confirme l'appui (un appui de 0,15 s peut tomber entre deux
  images TCG et etre perdu) ; pour le ramassage de la munition en second
  demarrage, un point de passage (700,930) evite le coin du pilier qui
  arretait le joueur a (640,951), un imp proche qui bloque la jambe est tue
  (4 tirs) puis la jambe est rejouee. Le pointeur de bureau est suivi et
  recentre dans la fenetre Doom quand les virages a la souris l'approchent
  d'un bord : sinon un clic finissait sur une icone du bureau (image.png)
  au lieu du jeu.

## MemMap Win32 0.1.898 : pages physiques, protections et liberation (issue #326)

- **Memoire mappee reelle.** `VirtualAlloc(0, size, MEM_COMMIT|MEM_RESERVE,
  PAGE_*)` reserve une plage dans les arenes Win32, alloue une vraie frame
  PMM par page engagee, la zero et la mappe avec la protection demandee
  (`PAGE_READONLY`, `PAGE_READWRITE`, `PAGE_EXECUTE_*`, `PAGE_NOACCESS`).
  `VirtualAlloc(addr, size, MEM_COMMIT, ...)` engage des pages dans une plage
  deja reservee.
- **Protection reelle.** `VirtualProtect` reecrit les PTE des pages de la
  plage : `PAGE_READONLY` retire `PTE_WRITE`, `PAGE_EXECUTE_*` retire `PTE_NX`,
  `PAGE_NOACCESS` demappe la page en gardant sa frame pour un remappage
  ulterieur ; l'ancienne protection est renvoyee dans `lpflOldProtect`. Une
  ecriture dans une page `PAGE_READONLY` declenche donc une faute d'acces
  (`0xC0000005`) reelle, catchable par un handler vecteur.
- **Liberation reelle.** `VirtualFree(..., MEM_DECOMMIT)` rend les frames de
  la plage au PMM, `VirtualFree(base, 0, MEM_RELEASE)` libere toute
  l'allocation, et `win32_end()` libere les pages restantes a la fermeture.
  `VirtualQuery` lit l'etat et la protection reels de chaque page.
- **Preuve.** `tests/pe/hello_win32.c` (`HelloWin32.exe`, section 9 de
  `tools/tests/test-pe.py`) ecrit `0x5A`/`0xA5`, relit, passe la page en
  `PAGE_READONLY` (`win32: VirtualProtect va 0x... old 0x4 new 0x2`), tente
  l'ecriture : le handler vecteur voit la faute, remet `PAGE_READWRITE` et
  l'instruction reprend ; `VirtualFree` libere l'allocation
  (`win32: VirtualFree release va 0x... size 65536`). Lignes attendues :
  `pe-win32: memmap write=ok protect=ok ro_refused=ok free=ok`, puis
  `pe-win32: vmem ok local=ok tls=ok` et `pe: exit=0`.
