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
| `mm/` | Gestion memoire : pages physiques (`pmm.c`), tables de pages (`paging.c`), tas noyau (`kmalloc.c`), `mmap.c`. |
| `kernel/` | Coeur du systeme : ordonnanceur (`sched.c`), processus et threads (`proc.c`), appels systeme (`syscall.c`), mode utilisateur, chargeurs ELF/PE, descripteurs (`fds.c`), journal, perf, energie, couche Win32. |
| `fs/` | Systemes de fichiers : VFS (`vfs.c`), tmpfs, FAT16 et FAT, initrd, stockage racine, UNIX. |
| `drivers/` | Un fichier par pilote : clavier PS/2, souris PS/2, e1000, ATA/AHCI, disque, VBE/VGA, graphismes, timer PIT, serie UART, audio, PCI, RTC. |
| `net/` | Pile reseau : ethernet/IPv4 (`net.c`), TCP (`tcp.c`), HTTP, DNS, TLS. |
| `ipc/` | Communication entre processus : tubes anonymes (`pipes.c`). |
| `crypto/` | Cryptographie : AES, SHA-256/384, nombres grands, courbes EC, verification de certificats, aleatoire. |
| `lib/` | Utilitaires : chaines, decompression, zip, enveloppes Rust, codecs media (`lib/media/`). |
| `ui/` | Interface graphique et applications integrees (bureau, explorateur, Bloc-notes, Paint, jeux, shell). |
| `include/` | Tous les en-tetes publics du noyau, inclus par les sources et par les programmes utilisateur (`wcabi.h`). |

## Construction

Le `Makefile` a la racine compile chaque `.c` des dossiers ci-dessus en
`build/<dossier>/<fichier>.o`, avec `src/kernel/include` comme dossier
d'en-tetes. Les chemins sont relatifs a la racine du depot.

## Credits

Les idees reprises de Linux et BSD (arbre rouge-noir, listes circulaires
intrusives, allocateur buddy) et les composants libres vendores sont credites
dans `CREDITS.md`.
