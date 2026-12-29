# Le noyau WindClone

Le noyau est monolithique, comme Linux : un seul ELF charge en mode long par
Limine, et des modules `.wcm` peuvent etre charges au demarrage pour les
pilotes optionnels. Cette arborescence range le code par responsabilite, comme
le fait Linux.

## Dossiers

| Dossier | Contenu |
| --- | --- |
| `init/` | Point d'entree du noyau (`kernel.c`) : sequence de demarrage, demandes Limine, panique et auto-tests de boot. |
| `arch/x86/` | Code dependant de l'architecture x86_64 : GDT, IDT, stubs d'interruption et de contexte, routines d'assembleur (`string_asm.asm`). |
| `mm/` | Gestion memoire : pages physiques (`pmm.c`), allocateur buddy (`buddy.c`), zones DMA/NORMAL et statistiques (`zones.c`), tables de pages (`paging.c`), tas noyau (`kmalloc.c`), `mmap.c`. |
| `sched/` | Ordonnanceur (`sched.c`, file rouge-noir `runqueue.c`), processus (`proc.c`), threads noyau / verrous / attentes (`thread.c`). |
| `kernel/` | Coeur du systeme : appels systeme (`syscall.c`), chargeur de modules `.wcm` (`module.c`), mode utilisateur (`usermode.c`), journal (`log.c`), perf (`perf.c`), energie (`power.c`), informations systeme (`sysinfo.c`). |
| `compat/win32/` | Couche de compatibilite Windows : runtime Win32 (`win32.c`), UCRT et maths SSE (`win32_ucrt.h`, `win32_math.c`). |
| `fs/` | Systemes de fichiers : VFS (`vfs.c`), montages et inodes (`mount.c`), tmpfs, procfs, FAT16 et FAT, initrd, stockage racine, UNIX, descripteurs (`fds.c`) et chargeurs executable (`binfmt_elf.c`, `binfmt_pe.c`, `binfmt_pe_run.c`). |
| `drivers/` | Un fichier par pilote : clavier PS/2, souris PS/2 (façade vers le module), e1000, ATA/AHCI, disque, VBE/VGA, graphismes, timer PIT, serie UART, audio, PCI, RTC, plus la couche d'enregistrement (`driver.c`). |
| `net/` | Pile reseau : ethernet/IPv4/UDP/DHCP (`net.c`), TCP (`tcp.c`), sockets BSD (`socket.c`), HTTP, DNS, TLS. |
| `ipc/` | Communication entre processus : tubes anonymes (`pipes.c`), files de messages et semaphores (`ipc.c`). |
| `crypto/` | Cryptographie : AES, SHA-256/384, nombres grands, courbes EC, verification de certificats, aleatoire. |
| `lib/` | Utilitaires : chaines, arbre rouge-noir, decompression, zip et codecs media tiers (`lib/media/`, Helix MP3/AAC, credite dans `docs/CREDITS.md`). |
| `ui/desktop/` | Bureau, shell, Explorateur, Parametres, Gestionnaire des taches, mise a jour, installation, polices et icones generees. |
| `ui/apps/` | Applications fenetrees (calculatrice, horloge, Bloc-notes, Paint, Lecteur multimedia, etc.). |
| `ui/games/` | Jeux integres (WinCraft, DOOM, Tetris, Solitaire) et police pixel. |
| `rust/` | Modules noyau Rust `no_std` (`wc_text`, `wc_clock`, `wc_keys`, `wc_sched`, `wc_update`, `wc_json`). |
| `include/` | Tous les en-tetes publics du noyau, inclus par les sources et par les programmes utilisateur (`wcabi.h`). |

## Modules `.wcm`

Le pilote souris PS/2 vit dans `src/modules/mouse.c`, compile en
`build/mouse.wcm` et charge au demarrage par `kernel/module.c`. Voir
`docs/kernel/KERNEL_STRUCTURE.md` et `docs/CREDITS.md`.

## Construction

Le `Makefile` a la racine compile chaque `.c` des dossiers ci-dessus en
`build/<dossier>/<fichier>.o`, avec `src/kernel/include` comme dossier
d'en-tetes. Les chemins sont relatifs a la racine du depot.

## Credits

Les idees reprises de Linux et BSD (arbre rouge-noir, listes circulaires
intrusives, allocateur buddy) et les composants libres vendores sont credites
dans `docs/CREDITS.md`.
