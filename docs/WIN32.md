# Chargeur PE32+ et couche Win32 minimale (v0.1.502)

WindClone sait maintenant exécuter de vrais programmes Windows `.exe`
(PE32+ AMD64) en espace utilisateur (ring 3), avec leurs propres pages, et
une DLL Win32 minimale, `WIN32.DLL`, qui fournit les fonctions `kernel32`,
`user32` et `gdi32` dont les exemples ont besoin. Ce lot 1 est volontairement
limité : un programme à la fois, synchrone, sans threads ni SEH.

## Composants

| Fichier | Rôle |
|---|---|
| `src/kernel/win32_api.h` | Table unique des API : identifiant numérique, DLL, nom exporté. C'est la source de vérité pour les stubs de la DLL et les bibliothèques d'import. |
| `tools/make-win32-dll.py` | Génère depuis `win32_api.h` : `build/win32_stubs.S` (un stub par API), `build/win32.def`, `build/kernel32.def`, `build/user32.def`, `build/gdi32.def`. |
| `build/win32.dll` | Vraie DLL PE32+ produite par mingw-w64 (`dlltool` + `ld --dll`), base d'image `0x50000000`. Chaque stub fait `mov $id,%r10d; mov $91,%eax; int $0x80; ret`. |
| `src/kernel/pe_run.c` | Chargeur PE32+ : lecture, sections, imports, relocations, TLS/TEB/PEB, allocation des pages ring 3, libération à la sortie. |
| `src/kernel/win32.c` | Runtime noyau de la couche Win32 : implémentation des API, tas, fichiers, console, fenêtres et upcall `WM_PAINT`. |
| `src/kernel/wcabi.h` | Nouveaux appels système : `SYS_WIN32` (91) et `SYS_WIN32_RET` (92). |
| `src/kernel/shell.c` | `perun <fichier.exe> [args]`, lancement direct d'un `*.exe`, `run`, et `explorer <chemin>` (même code que le double-clic de l'Explorateur). |
| `src/kernel/explorer.c` | Un `.exe` MZ ouvert depuis l'Explorateur est passé à `perun <chemin>`; sinon l'ancien comportement est conservé. |
| `tests/pe/hello_console.c`, `hello_console_tls.S` | Exemple console : imports, relocation DIR64, TLS avec callback, tas, fichiers, `GetTickCount`/`Sleep`, `ExitProcess(7)`. |
| `tests/pe/hello_window.c` | Exemple fenêtre : classe, `MessageBoxA`, `CreateWindowExA`, `ShowWindow`, boucle `GetMessageA`/`DispatchMessageA`, peinture `BeginPaint`/`FillRect`/`TextOutA`/`EndPaint`. |
| `tests/test-pe.py` | Test d'intégration : démarre l'ISO dans QEMU, pilote le clavier PS/2 et vérifie le journal série. |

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
| `0x60000000` | Tas `HeapAlloc`, 1 Mio de pages (bump allocator). |
| `0x62000000` | Ligne de commande (`GetCommandLineA`), une page. |
| `0x63000000` | Bloc TLS copié depuis le modèle `.tls`. |
| `0x63001000` | Tableau `ThreadLocalStoragePointer` (une entrée). |
| `0x63002000` | TEB minimal (chargé dans `IA32_GS_BASE`). |
| `0x63003000` | PEB minimal (`ImageBaseAddress`). |
| `0x64000000` | Thunk d'entrée (appelle les callbacks TLS puis le point d'entrée) et stub de retour `SYS_WIN32_RET`. |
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
5. `usermode_enter()` passe en ring 3. `SYS_WIN32` (91) dispatche l'API
   sélectionnée par `r10d`; les arguments Win64 restent dans
   `rcx/rdx/r8/r9`, le 5e argument est lu sur la pile utilisateur
   (`rsp + 0x28`), et le résultat est renvoyé dans `rax`.
6. `ExitProcess` (ou le retour du point d'entrée via le thunk) revient dans le
   noyau : `win32_end()` ferme les poignées et détruit les fenêtres restantes,
   `pe_unmap_all()` libère les pages, `GS_BASE` est restauré.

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
| `kernel32.dll` | `GetStdHandle`, `WriteConsoleA`, `ExitProcess`, `HeapAlloc`, `HeapFree`, `CreateFileA`, `ReadFile`, `WriteFile`, `CloseHandle`, `GetCommandLineA`, `Sleep`, `GetTickCount` |
| `user32.dll` | `RegisterClassA`, `CreateWindowExA`, `DefWindowProcA`, `ShowWindow`, `UpdateWindow`, `GetMessageA`, `DispatchMessageA`, `MessageBoxA`, `PostQuitMessage`, `DestroyWindow`, `BeginPaint`, `EndPaint`, `GetClientRect`, `InvalidateRect` |
| `gdi32.dll` | `FillRect`, `TextOutA`, `CreateSolidBrush` |

Les identifiants numériques sont dans `src/kernel/win32_api.h` (1 à 29).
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
make test-pe                            # test-pe.py + tools/boot-check.py (BIOS boot OK)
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

## Limites du lot 1

- Un seul programme Win32 à la fois, exécuté de façon synchrone; pas de
  threads, pas de processus concurrents, pas d'`exec` d'un programme Windows
  vers un autre.
- Pas de SEH/exceptions structurées, pas de `LoadLibrary`/`GetProcAddress`,
  pas de chargement dynamique de DLL, pas de forwarders d'export.
- Pas de pile par thread ni de TLS dynamique (`TlsAlloc`); seul le modèle TLS
  statique de l'image et ses callbacks sont traités.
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
