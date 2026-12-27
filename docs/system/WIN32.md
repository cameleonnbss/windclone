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
| `src/kernel/kernel/pe_run.c` | Chargeur PE32+ : lecture, sections, imports, relocations, TLS/TEB/PEB, allocation des pages ring 3, libération à la sortie. |
| `src/kernel/kernel/win32.c` | Runtime noyau de la couche Win32 : implémentation des API, tas, fichiers, console, fenêtres et upcall `WM_PAINT`. |
| `src/kernel/include/wcabi.h` | Nouveaux appels système : `SYS_WIN32` (97) et `SYS_WIN32_RET` (98). |
| `src/kernel/ui/desktop/shell.c` | `perun <fichier.exe> [args]`, lancement direct d'un `*.exe`, `run`, et `explorer <chemin>` (même code que le double-clic de l'Explorateur). |
| `src/kernel/ui/desktop/explorer.c` | Un `.exe` MZ ouvert depuis l'Explorateur est passé à `perun <chemin>`; sinon l'ancien comportement est conservé. |
| `tests/pe/hello_console.c`, `hello_console_tls.S` | Exemple console : imports, relocation DIR64, TLS avec callback, tas, fichiers, `GetTickCount`/`Sleep`, `ExitProcess(7)`. |
| `tests/pe/hello_window.c` | Exemple fenêtre : classe, `MessageBoxA`, `CreateWindowExA`, `ShowWindow`, boucle `GetMessageA`/`DispatchMessageA`, peinture `BeginPaint`/`FillRect`/`TextOutA`/`EndPaint`. |
| `tests/pe/hello_dll.c` | Vraie DLL PE32+ (`HelloDll.dll`) : exports `DllBanner`, `AddNumbers`, `DllGreet`, `DllMainCRTStartup`/`DllMain` qui journalise attach et detach. |
| `tests/pe/hello_dynamic.c` | Exemple GUI (`HelloDynamic.exe`) : `LoadLibraryA("HelloDll.dll")`, `GetProcAddress`, appels dans la DLL, peinture du bandeau et de la somme, `FreeLibrary`. |
| `tests/pe/hello_threads.c` | Exemple GUI (`HelloThreads.exe`) : spinner actif pendant le Sleep du thread principal, 3 workers ordonnés par `CRITICAL_SECTION` avec `ExitThread`, 3 threads en contention sur une section, `WaitForSingleObject`, `GetCurrentThreadId`, peinture des résultats. |
| `tests/test-pe.py` | Test d'intégration : démarre l'ISO dans QEMU, pilote le clavier PS/2 et vérifie le journal série ; captures réelles `captures/pe-dll-01.png` et `captures/pe-threads-01.png`. |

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
| `0x60000000` | Tas `HeapAlloc`, 1 Mio de pages (bump allocator). |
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

### Threads Win32 (v0.1.556)

Chaque thread (`CreateThread`) reçoit une pile utilisateur de 256 Kio, un TEB
et un bloc TLS propres (copie du modèle si l'image a un répertoire TLS), et un
petit thunk qui appelle la fonction de départ avec la convention Win64 puis
lève `ExitThread` avec la valeur de retour. Le handle retourné est l'identité
numérique du thread (`GetCurrentThreadId` renvoie la même valeur).

Un contexte de thread est une trame `struct syscall_frame` : le noyau
sauvegarde la trame au point d'appel et la recharge plus tard ; `int 0x80`
revient alors dans le thread avec le résultat dans `rax`. Le passage d'un
thread à l'autre se fait dans les appels Win32 bloquants (`Sleep`,
`WaitForSingleObject`, `EnterCriticalSection`, `ExitThread`) : changement
coopératif, `win32_timer_preempt` est préparé dans `win32.c` mais pas encore
branché sur le tick du timer. Le noyau bascule alors `IA32_GS_BASE` sur le TEB
du thread élu et sauvegarde/restaure l'état SSE (`fxsave64`/`fxrstor64`).
`Sleep` est réel : le thread est `BLOQUÉ` avec une échéance de tick, et le
noyau attend dans un `sti; pause` pendant où d'autres threads tournent. `CRITICAL_SECTION`
utilise la disposition Windows x64 (`LockCount` +8, `RecursionCount` +12,
`OwningThread` +16) : une section libre ou possédée par le même thread est
prise (récursion), sinon le thread se bloque et `LeaveCriticalSection` remet
la section au premier dur d'attente. Limites : 8 threads au total, pas de
`CreateRemoteThread`, pas de `GetExitCodeThread`, pas de mutex/événements,
un thread `EXITED` n'est pas réutilisé avant la fin du programme.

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
python3 tests/test-pe.py windclone.iso  # lance les deux exemples dans l'ISO
make test-pe                            # test-pe.py + tools/ci/boot-check.py (BIOS boot OK)
```

`tests/test-pe.py` vérifie sur le journal série : mapping à `0x40000000`,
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
- Threads : 8 maximum par programme, `CreateThread` seulement (pas de
  `CreateRemoteThread`), pas de `GetExitCodeThread`, pas de mutex, sémaphores
  ni événements, et le TLS dynamique (`TlsAlloc`) reste absent.
- Pas de SEH/exceptions structurées, pas de forwarders d'export. Le chargement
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
- `HeapAlloc` est un compteur croissant dans une fenêtre de 1 Mio;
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
système -> 1) et `tests/test-pe.py` exige les lignes du journal. Limites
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
