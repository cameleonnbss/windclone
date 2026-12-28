# Structure du noyau WindClone (0.1.691)

Le noyau est monolithique comme Linux : un seul ELF64 chargé par Limine, avec
des pilotes optionnels chargeables en modules `.wcm` au démarrage. La source est
rangée par responsabilité dans `src/kernel/` :

| Dossier | Rôle |
| --- | --- |
| `init/` | Point d'entrée `kernel.c`, séquence de boot et auto-tests. |
| `arch/x86/` | GDT, IDT, stubs d'interruption, `thread_ctx_switch`, copies asm. |
| `mm/` | `pmm.c` (pages), `buddy.c` (blocs contigus), `zones.c` (DMA/NORMAL, stats, auto-test), `paging.c` (4 niveaux, NX, USER, garde NULL), `kmalloc.c` (tas noyau), `mmap.c`. |
| `sched/` | `sched.c`, `proc.c`, `thread.c` (threads noyau, wait queues, mutex), `runqueue.c` (arbre rouge-noir). |
| `kernel/` | `syscall.c`, `module.c` (chargeur `.wcm`), `usermode.c`, journal (`log.c`), performance (`perf.c`), énergie (`power.c`), informations système (`sysinfo.c`). |
| `compat/win32/` | Runtime Win32 (`win32.c`), UCRT maison (`win32_ucrt.h`) et maths SSE (`win32_math.c`). |
| `fs/` | `vfs.c` (descripteurs), `mount.c` (montages + inodes), `tmpfs.c`, `fat.c`/`fat16.c`, `initrd.c`, `root_store.c`, `unixfs.c`, `procfs.c`, `fds.c` (tables de descripteurs) et chargeurs de formats exécutables `binfmt_elf.c`, `binfmt_pe.c`, `binfmt_pe_run.c`. |
| `drivers/` | Un fichier par pilote : clavier, souris (façade module), e1000, ATA/AHCI, disque, VBE/VGA, graphismes (`gfx.c`, flou local Mica par cache quart de resolution `gfx_local_backdrop`), timer, série, audio, PCI, RTC, virtio-rng, plus `driver.c` (couche d'enregistrement). |
| `net/` | `net.c` (ethernet/IPv4/UDP/DHCP), `tcp.c`, `socket.c` (sockets BSD), `http.c`, `dns.c`, `tls.c`. |
| `ipc/` | `pipes.c` (tubes), `ipc.c` (files de messages et sémaphores avec attente). |
| `crypto/` | AES, SHA, grands nombres, courbes EC, certificats, aléatoire. |
| `lib/` | Chaînes, décompression, zip, arbre rouge-noir, codecs média (`lib/media/`). |
| `rust/` | Modules noyau Rust `no_std` (`wc_text.rs`, `wc_clock.rs`, `wc_keys.rs`, `wc_sched.rs`, `wc_update.rs`, `wc_json.rs`, `wc_css.rs`) et leurs enveloppes C `rust_*.c`. |
| `ui/desktop/` | Bureau, fenêtres, shell, Explorateur, Paramètres, Gestionnaire des tâches, mise à jour, installation, autostart (`startup.c`), polices et icônes générées. |
| `ui/apps/` | Applications fenêtrées : calculatrice, horloge, Bloc-notes, WordPad, Paint, Photos, Observateur d'événements (`eventlog.c`), etc. |
| `ui/games/` | Jeux intégrés (WinCraft, DOOM, Tetris, Solitaire, Snake) et police pixel. |
| `include/` | En-têtes du noyau, contrats partagés (`wcabi.h`), API (driver, module, socket, mm, mount, thread, ipc). |
| `modules/` (`src/modules/`) | Source du module `ps2mouse` (`mouse.c`) compilée en `build/mouse.wcm`. |

## Commandes shell ajoutées

- `mmstats` : zones DMA/NORMAL, blocs buddy par ordre, tas, protections.
- `drivers` : pilotes enregistrés (nom, classe, état, description).
- `mounts` : montages `/` (initrd, ro), `/tmp` (tmpfs, rw), volumes FAT + inodes.
- `modules` / `lsmod` : modules `.wcm` chargés, licence, taille, symboles.
- `sockets` : sockets actifs (UDP/TCP), pid et port.

## Auto-tests au démarrage (journal série)

- `mm: zones ...` puis `mm: buddy selftest ok` (bloc ordre 3 aligné, motif,
  libération, allocation DMA sous 16 MiB, compteurs).
- `threads: listes, rbtree, mutex et wait queue ok`, `ipc: msgqueue ok`,
  `ipc: semaphore ok`, `threads: selftest ok`.
- `drivers: registered 13 ...`, `vfs: mounts ...`.
- `module: loaded /modules/mouse.wcm name=ps2mouse license=MIT ...`,
  `module: ps2mouse init=ok`, `mouse: 8042 aux channel live` (via module).
- `sockets: udp bind/getsockname/close ok`, `sockets: tcp open/send/close ok`,
  `sockets: 4 concurrent tcp sockets table ok`, `sockets: selftest ok`.
- `rand: rdseed available`, `rand: virtio-rng available`, `rand: rdrand available`
  puis `rand: hw selftest ok` (ou `rand: hw selftest skipped (no hardware source)`).

## Modules `.wcm`

Format : ELF64 relogeable (`ET_REL`, `EM_X86_64`) compilé avec
`-mcmodel=large`. Section `.wcm_meta` : magie `WCM1`, ABI, version, nom,
licence, `init`, `exit`. Le chargeur alloue l'image dans le tas, copie les
sections `SHF_ALLOC`, résout les symboles indéfinis contre la table `ksyms`
du noyau (`serial_write`, `serial_write_hex`, `gfx_ready`, `gfx_width`,
`gfx_height`, `pic_unmask`, `kmalloc`, `kfree`, `pmm_alloc_frame`,
`pmm_free_frame`, `paging_map_page`), applique les relocations
`R_X86_64_64`, `PC32`, `PLT32`, `32`, `32S`, `PC64`, puis appelle `init`.
Le pilote souris PS/2 est chargé depuis `/modules/mouse.wcm` ; la façade
`drivers/mouse_stub.c` relie les appels `mouse_*` du noyau au module.
