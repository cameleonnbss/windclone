# Structure du noyau WindClone (0.1.843)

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
- `heapbench` : banc d'essai memoire (0.1.840) : 4096 operations deterministes sur le tas et sur buddy, arrondi des classes, fragmentation, moyenne/p99/pire temps d'allocation et de liberation, restauration exacte des compteurs.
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

## Métadonnées par descripteur et horodatage (0.1.697, issue #107)

Le VFS sait maintenant changer les métadonnées par descripteur de fichier et
régler les dates réelles, pas seulement par chemin :

- appels `SYS_UTIMENSAT` 116 `(chemin, struct wc_timespec times[2], drapeaux)`,
  `SYS_FUTIMENS` 117 `(fd, times)`, `SYS_FCHMOD` 118, `SYS_FCHOWN` 119,
  `SYS_FTRUNCATE` 120, `SYS_FSTAT` 121 (voir `src/kernel/include/wcabi.h`) ;
- `struct wc_timespec` et les sentinelles `WC_UTIME_NOW` / `WC_UTIME_OMIT` ;
  `times == NULL` met les deux dates à l'horloge. Les nanosecondes sont
  validées (0..999999999) puis ramenées à la seconde : le noyau ne stocke ses
  dates qu'en secondes entières (limite assumée) ;
- règles pures dans `src/kernel/include/utime_core.h` (test hôte
  `build/utime_host_test`, cible `test-cxx`) : une date explicite exige le
  propriétaire ou root ; `UTIME_NOW`/`UTIME_OMIT` n'exigent que le droit
  d'écriture (ou le propriétaire). Un drapeau inconnu est refusé en
  `-WC_EINVAL` ; `WC_AT_SYMLINK_NOFOLLOW` est accepté depuis 0.1.724 ;
- VFS (`src/kernel/fs/vfs.c`) : `vfs_utimes`, `vfs_utimes_fd`, `vfs_fstat`,
  `vfs_fchmod`, `vfs_fchown`, `vfs_ftruncate`, plus `tmpfs_set_atime`. Les
  fichiers tmpfs changent réellement `atime`/`mtime` et `ctime` passe à
  l'horloge ; l'archive de démarrage, `/proc`, `/sys`, `/dev` et les fichiers
  en lecture seule répondent `-WC_EPERM` ; un volume FAT répond `-WC_ENOSYS`
  (ses entrées gardent leurs propres champs de date) ; `ftruncate` exige un
  descripteur ouvert en écriture (`-WC_EBADF` sinon) et remet l'offset dans
  le fichier s'il le dépassait ;
- côté utilisateur, `src/user/wcuser.h` expose `wc_utimensat`, `wc_futimens`,
  `wc_fchmod`, `wc_fchown`, `wc_ftruncate`, `wc_fstat` ; `/bin/systest` les
  prouve sur de vrais fichiers tmpfs (marqueur `systest: fd meta ok`, scénario
  QEMU `abi2`). `/bin/touch` s'en sert pour `-t` et `-d` (0.1.697).

## Dates des liens et appels *at (0.1.724, issue #171)

- appels `SYS_LUTIMES` 124, `SYS_RENAMEAT` 125, `SYS_LINKAT` 126,
  `SYS_SYMLINKAT` 127, `SYS_READLINKAT` 128, `SYS_MKDIRAT` 129,
  `SYS_UNLINKAT` 130, `SYS_FSTATFS` 131 (`SYS_LCHOWN` 123 est au lot
  base Unix 0.1.720) ; `WC_AT_FDCWD` (`-100`),
  `WC_AT_REMOVEDIR` (0x200) et `WC_AT_SYMLINK_NOFOLLOW` (0x100) dans
  `wcabi.h`. Le helper `copy_user_path_at` de `syscall.c` resout
  `AT_FDCWD`, les chemins absolus et `X:/...` ; comme aucun descripteur ne
  peut etre un repertoire (`open` d'un dossier = `-WC_EISDIR`), un autre
  `dirfd` repond `-WC_EBADF` ou `-WC_ENOTDIR`.
- `struct vfs_link` garde `atime`/`mtime`/`ctime`/`uid`/`gid` propres au
  lien symbolique ; `vfs_lstat` les expose et `vfs_utimes_at(..., nofollow)
  les modifie (permission POSIX verifiee comme pour un fichier). Un
  `rename` de lien ne change que `path`, donc les dates survivent.
- `vfs_fstatfs` : descripteur FAT -> compteurs du volume via
  `statfs_fat` (meme helper que `vfs_statfs` sur `D:/`), sinon `vfs_statfs`
  du `open_path` (magasin tmpfs, initrd, proc/sysfs).
- `src/user/tar.c` pose la date d'un lien avec
  `utimensat(AT_SYMLINK_NOFOLLOW)` et lit les en-tetes pax `x`/`g`
  (`tar_pax_mtime` dans `tar_core.h`) pour remplacer le `mtime` ustar ; les
  repertoires restent appliques apres leurs enfants. `touch -h` utilise
  `wc_lutimes`.
- Preuves : `make test-cxx` vert (`tar_host_test`, `tar_tests.sh` 139
  controles, `utimes_tests.sh` 33 controles) ; scenario QEMU `datesfs` avec
  disque FAT16 monte (marqueurs `systest: dates fs ok`, `link_tar_link_mtime`,
  `link_mv_mtime`, `file_mv_mtime`, `pax_mtime`), scenario `abi2`
  (marqueur `systest: dates fs ok`).

## Interface système : pax noyau, appels *at, statfs (0.1.791, issue #213)

- `src/kernel/include/wc_pax.h` (nouveau) : `wc_pax_parse` (enregistrements
  pax `longueur clé=valeur`), `wc_tar_size_parse` (octal ou base-256 GNU) et
  `wc_pax_resolve` (priorité pax local `x` > global `g` > en-tête ustar).
  `src/kernel/fs/initrd.c` lit les blocs `x`/`g` avant l'entrée : `path`
  remplace le nom, `size` devient la taille réelle des données et de
  l'offset suivant, `linkpath` remplace le lien, `mtime` la date ; entrées
  GNU `L`/`K` pour les noms longs. `initrd_pax_selftest()` est vérifié par
  `kassert` au boot (`initrd: pax reader selftest ok`).
- `wcabi.h` : `WC_O_DIRECTORY` (0x10000), `WC_AT_EMPTY_PATH` (0x1000),
  `WC_EOPNOTSUPP` (-95), `SYS_OPENAT` 133, `SYS_FSTATAT` 134,
  `SYS_FCHMODAT` 135, `SYS_FCHOWNAT` 136. Un dossier s'ouvre avec
  `WC_O_DIRECTORY` (tmpfs et FAT, racine `D:/` comprise) : `open_file.isdir`
  et `dir_path[512]` gardent son chemin ; `open` sans le drapeau sur un
  dossier reste `EISDIR`, `WC_O_DIRECTORY` sur un fichier donne `ENOTDIR` ;
  lire/écrire un dirfd donne `EISDIR` ; `vfs_fd_path` expose le chemin.
- `syscall.c` : `copy_user_path_at`/`copy_user_path_at_flags` résolvent un
  chemin relatif contre le `dir_path` du dirfd (`AT_FDCWD`, absolu et `X:/`
  inchangés), `AT_EMPTY_PATH` accepte une chaîne vide et passe par le fd
  (`vfs_fstat`/`vfs_fchmod`/`vfs_fchown`). `fchmodat(..., NOFOLLOW)` sur un
  lien renvoie `WC_EOPNOTSUPP` sans toucher la cible ; `fchmodat` FAT et
  `fchownat` FAT sont refusés comme les appels par chemin.
- `statfs`/`fstatfs` (`vfs.c`) : FAT12/FAT16/FAT32 renvoient `bsize`,
  `blocks`, `bfree`, `files`/`ffree` = 0 (pas de table d'inodes, comme Linux
  vfat) et le type réel du volume (`fat12`/`fat16`/`fat32`) ; tmpfs donne
  ses blocs et inodes libres ; `fstatfs` sur un dirfd retombe sur son
  `dir_path`.
- `src/user/systest.c` : `test_atcalls()` contrôle dirfd tmpfs et FAT
  (`D:/`), `openat`, `fstatat` (dont `AT_EMPTY_PATH`),
  `fchmodat`/`fchownat` (`NOFOLLOW`/`EMPTY_PATH`), `renameat`,
  `linkat`, `unlinkat`, `mkdirat`, `readlinkat` relatifs, les erreurs
  `EBADF`/`ENOTDIR`/`EINVAL`/`ENOENT`/`EOPNOTSUPP`, `statfs`/`fstatfs` et
  le retour de `bfree`/`ffree` après suppression (marqueur `systest: at
  calls ok`).
- Preuves : `make test-cxx` (`pax_core_test`, `tar_test`, `tar_tests.sh`
  261 contrôles) ; QEMU `datesfs` (FAT16 monté `D:/`) et `abi2` verts sur
  l'ISO 0.1.791, captures `captures/zone-179-{datesfs,abi2}.png`.

## Contrat CI noyau : PE32+ et scenarios (0.1.702)

- `make test-pe` (job `noyau`, etape `PE32+ loader and Win32 runtime`)
  execute `tools/tests/test-pe.py` sur l'ISO construite. Depuis 0.1.685,
  `GetFileType` suit Win32 : `FILE_TYPE_CHAR` (2) pour `STD_INPUT_HANDLE`,
  `STD_OUTPUT_HANDLE` et `STD_ERROR_HANDLE`, `FILE_TYPE_DISK` (1) pour un
  fichier ouvert, `FILE_TYPE_UNKNOWN` (0) sinon. Le test attend maintenant
  `type=2` pour la sortie console de `HelloWin32.exe` (l'ancien `type=1`
  venait du stub qui repondait toujours 1 avant 0.1.685).
- Le rendu Mica/Acrylique local passe par `gfx_local_backdrop` (cache quart de
  resolution, 0.1.691) : c'est ce qui degage le CPU TCG pour `localplay`
  (seuil inchange : frames >= 500, audio_ms >= 20000, drift <= 500), la suite
  de scenarios `noyau` (`multitask` compris) et le scenario `upgrade` de
  `distro` (theme sombre et accent conserves apres redemarrage, corrige en
  0.1.682). Les seuils et les workflows ne sont pas modifies.
- `multitask` attend `[mblock] woke pid N code 0` jusqu'a 150 s (au lieu de
  30 s) : l'enfant `/bin/bell 800` brule 1.6 milliard d'iterations pour rester
  visible bloque sous KVM, et sous TCG il se termine vers 45 s d'uptime avec
  deux `cpuhog` et la nouvelle fenetre terminal. Les controles de partage
  CPU (80 ticks guest, ecart <= 20 %), de blocage visible dans `tasklist` et
  de progression de `mtworker` restent inchanges.

## Stabilite memoire et diagnostic (0.1.752 -> 0.1.758)

- `src/kernel/kernel/module.c` : `str_in_bounds()` et controles de bornes sur
  les tables ELF (sections, symboles, relocations, metadonnees `.wcm_meta`) ;
  sur echec, `sec_base`, `mem` et le slot sont liberes/remis a zero.
- `src/kernel/mm/kmalloc.c` : `kfree()` recherche le bloc dans la liste avant
  toute lecture ; pointeur etranger, bloc corrompu ou double free sont ignores
  avec un message `kerror`, sans panique. `shell.c` teste ces cas dans
  `kerrtest` (`kerrtest: bad free ok`).
- `src/kernel/mm/pmm.c` + `include/pmm.h` : compteur `min_free_frames` tenu a
  jour par `pmm_alloc_frame()` et accesseurs `pmm_total_bytes()`,
  `pmm_free_bytes()`, `pmm_min_free_bytes()`. Affichage dans `perf.c`
  (`perf: memfree`), `mm/zones.c` (`mmstats: memfree`), `fs/procfs.c`
  (`MemFreeLow:`), `shell.c` (`meminfo: free_kb ...` et commande `memfree`).
- `src/kernel/drivers/gfx.c` et `src/kernel/ui/desktop/desktop.c` : liberation
  des anciens tampons `low` et `wall_blur` avant reallocation, bornes de
  `gfx_alloc_surface` (16384 px par cote) et `gfx_alloc_backbuffer` (32 Mio).
- `src/kernel/fs/initrd.c` : index FNV-1a de 1024 seaux pour `initrd_find`,
  construit apres le parsing du tar. `src/kernel/drivers/serial.c` : envoi du
  journal par blocs de 16 octets dans la FIFO. `src/kernel/ui/desktop/desktop.c` :
  marques perf `wallpaper`, `wallblit`, `winpaint`, `taskbar`, `compose` sur
  la premiere image du bureau.

## Carte mémoire réelle et revue des 72 Mio (0.1.764)

- `src/kernel/mm/pmm.c` journalise au boot `pmm: memmap entries=16` et chaque
  entrée `pmm: map N type=... base=... len_kb=...` (Limine, QEMU `-m 512`).
  Mesure sur l'ISO 0.1.800 : type 0 utilisable = 308 + 47 428 KiB (46,6 Mio),
  type 5 bootloader récupérable ~12,9 Mio, type 6 exécutable/modules =
  80 208 + 64 940 + 317 696 KiB (noyau, `initrd.tar`, `install.img`),
  framebuffer 3 Mio. Le PMM gère donc 12 113 pages (47,3 Mio) sur l'ISO 0.1.800, dont 11 857
  libres après réservations ; le chiffre « 72 Mio de RAM utilisable » du lot
  navigateur reste la carte Limine réelle (512 Mio QEMU moins les modules
  Limine), pas une fuite.
- Limites documentées : les régions type 5 et les pages des modules ne sont
  pas rendues au PMM après le boot ; le pool tmpfs de 64 Mio est dans le
  `.bss` du noyau et n'est pas compté dans les 70 Mio du PMM. Pistes futures :
  réclamer les pages type 5, réduire `install.img` en mémoire ou le charger à
  la demande.
- Vérification anti-fuite : scénario `unixmem` (`rootfs/tmp/unixmem.sh`) :
  cohérence `MemFree + MemUsed = MemTotal`, `MemFreeLow`, montages tmpfs,
  20 fork/exec et `mmaptest` + churn tmpfs -> `fork_delta=0 kB`,
  `mmap_churn_delta=0 kB`. Le scénario `unixmem2` vérifie en plus
  `SYS_MEM_LIMIT 137` (limite par processus, refus mmap propre, reset),
  `MemAvailable = MemFree` et `delta=0 kB`. Les correctifs de fuite antérieurs
  (`gfx_alloc_*`, `kfree` sûr, compteur `min_free_frames`) restent couverts
  par leurs tests.

## Chargeur, allocateur, reveil et demarrage (0.1.813)

- **Correctif CI** : `src/user/env.c` passe `ENV_MAX` de 16 a 64 ; le test
  `env_many` de `tests/host/coreutils_tests.sh` couvre 20 variables hotes et
  une affectation apres l'ancien seuil. Le job noyau echouait sur
  `FAIL env_set got "" want FOO=baz` parce que le runner exporte plus de 16
  variables.
- **Modules `.wcm`** : `module_load` valide les bornes des tables ELF
  (en-tete, sections, symboles, relocations, chaines `.wcm_meta`), refuse un
  nom deja charge (`module_name_loaded`) et libere `sec_base` et `mem` sur
  tout chemin d'echec. `module_selftest` (commande `modtest`) fait 30 cycles
  chargement/dechargement + 30 doublons refuses + 5 ELF malformes (dont un
  pointeur `.wcm_meta` hors bornes) et affiche avant/apres les compteurs
  `heap_get_stats()` : sur l'ISO 0.1.813 finale,
  `free_frames 4606 -> 4606`, `heap_live 12771680 -> 12771680`,
  `blocks 15 -> 15`, `modules=1`.
- **Memoire** : `memload` (30 fenetres) rend `heap 12873728 -> 12873728` et
  `free_frames 4606 -> 4606` ; `procstress` (2 x 64 forks + 24 spawns +
  1024 fd + 256 tubes) rend `pmm_free=4606 procs=0 fds=0 udp=0` inchange ;
  `mempressure` (60 tentatives, 6 ouvertes, 54 refusees) rend
  `free_frames 4606 -> 4606`, `heap_live 12771680 -> 12771680`, `procs 0 ->
  0` ; `cycle30` fait deux tours de 30 cycles modules + 30 spawn/wait avec
  `meminfo pmm_free=4606 procs=0 fds=0 udp=0` inchange.
- **Chemins courts asm** : `stubs.asm` garde les entrees rapides
  `SYS_SCHED_YIELD`, `SYS_WRITE` et `SYS_READ` (sentinelle
  `-2147483647` et repli `.slow` pour le reste) ; le scenario `sysbench`
  lance `/bin/asmbench` comme enfant du shell et verifie les sept mesures
  plus `asmbench: user selftest ok` (releve final : `ticks=1151 getpid=1217
  lang=1198 getppid=1186 yield=1238 file_write=42176 file_read=51455`).
- **Ordonnanceur et reactivite** : `struct proc` (`include/proc.h`) gagne
  `wake_tsc` et `wake_boost` ; `sched/proc.c` estampille le TSC dans
  `wake_mark()` sur chaque transition BLOCKED -> READY et l'additionne dans
  `wake_account()` a la reprise (`sched_switch`, `proc_timer_preempt`,
  `proc_sched_visit`, `proc_run_all`). `proc_wake_stats()` publie les
  compteurs et `kernel/perf.c` imprime `perf: sched wake_count=...
  wake_avg_cycles=... wake_max_cycles=... wake_avg_us=... wake_max_us=...`.
  `wake_boost` contourne `sched_keep_current()` au tick suivant pour une
  tache reveillee. Mesure sous charge (`/bin/wakebench`, scenario
  `waketest`, 24 sommeils de 10 ms avec un enfant CPU) : moyenne 16 828 us
  sans boost a 6 524 us avec boost (-61,2 %), max 67 578 us, `wake_count=49`.
- **Demarrage** : dans `init/kernel.c`, la liste serie des fichiers initrd
  est differee apres la premiere frame et `perf_calibrate()` /
  `perf_report_boot()` passent apres `desktop_frame()` et
  `perf_mark("desktop")`. `perf: boot desktop` passe de 137,9 ms (0.1.811)
  a 115,1 ms au dernier releve (104,8 a 137,0 ms selon la charge TCG),
  `initrd` de 37,3 ms a 18,2 ms (16,9 a 18,7 ms), et l'attente de
  calibration de 50 ms ne retarde plus l'affichage. `bootfast` vert :
  `BOOTFAST OK: boot desktop 134.2 ms (< 300)`.
- **Harnais** : `tools/qemu/qemu-desktop.py` ajoute le scenario `waketest`
  et parse les compteurs tas de `modtest` ; `/bin/wakebench` et
  `/bin/cycle30` sont construits par le `Makefile` et inclus par
  `tools/build/mkinitrd.sh`. Le harnais `test-pe.py` accepte le lancement
  Explorer asynchrone de 0.1.812 (`win32: child done ... exit 7`) et
  `doom-test.py` reste en noclip pour viser et utiliser les interrupteurs
  de sortie (la poussee des degats s'applique avant le test de mode dieu).
  Mesures et tableau avant/apres dans `docs/kernel/KERNEL_PERF.md`.

## Modules a compteur de references, fichiers rapides, fragmentation et commutation (0.1.817)

- **Compteur de references par module** : `struct wcm_module` (`include/module.h`)
  porte `refs` et `module_refs(nom)` expose le compteur. Un second `module_load()`
  du meme nom valide le fichier, libere ses tampons temporaires (`sec_base`, image)
  et incremente `refs` sans rappeler `init` ni changer la table ; `module_unload()`
  decremente `refs` et journalise `module: released <nom> refs=N`. Le dernier
  dechargement (`refs == 1`) appelle `exit`, libere l'image et compacte la table
  (`module: unloaded <nom> size=...`). `modules` affiche `refs=N`.
- **Auto-test `modtest`** : 30 cycles, chacun avec deux chargements (le second
  doit rendre 0, `refs=2`, meme nombre de cadres libres et meme tas) puis deux
  dechargements (le premier laisse le module charge avec `refs=1` et son symbole,
  le second libere). Cinq ELF malformes restent refuses proprement. Le test
  capture avant/apres un instantane complet des arenes (`struct mod_arena` :
  `heap_stats`, zones DMA/NORMAL et blocs buddy par ordre) et exige l'egalite
  exacte apres chaque cycle et a la fin : sur l'ISO 0.1.817,
  `MODTEST OK: cycles=30 dup_refs=30 bad_rejected=5 free_frames=4564->4564
  heap_live=12771680->12771680 blocks=15->15 free_blocks=6
  free_bytes=101568->101568 largest=69568 frag=31% modules=1` ; zones
  `dma=2772 normal=1792` et ordres buddy inchanges. La ligne
  `modtest: frag ... frag_pct=31 dma_free=2772 normal_free=1792 buddy_o0=2 o1=1
  o2=0 o3=0 o4=1 ...` documente la forme de l'arene : 6 blocs libres, plus gros
  bloc libre 69 568 octets, fragmentation identique avant et apres les cycles
  (pas de derive).
- **Tas** : `struct heap_stats` (`include/kmalloc.h`) expose `free_bytes` (somme
  des blocs libres) et `largest_free` (plus gros bloc libre), calcules par
  `heap_get_stats()`. `module_selftest` s'en sert pour prouver que 30 cycles de
  charge/decharge ne changent ni le nombre de blocs, ni les octets libres, ni le
  plus gros bloc libre (donc aucune fragmentation nouvelle).
- **Chemin rapide des fichiers** : `stubs.asm` envoie `SYS_WRITE`/`SYS_READ`
  jusqu'a 4096 octets (un appel utilisateur complet, `USER_BUF_MAX`) vers
  `syscall_fast_write`/`syscall_fast_read`. Le helper valide la zone utilisateur
  page par page (`user_buf_ok`) puis transmet le pointeur directement au VFS :
  `tmpfs_read`/`tmpfs_write` copient entre la page ring 3 et les blocs tmpfs de
  4 KiB sans `sys_bounce` ni copie intermediaire. Console, tubes, clavier, pid 0
  et tailles hors bornes gardent le chemin C complet (`WC_FAST_FALLBACK`).
- **Ordonnanceur** : `perf.c` publie aussi `ctx_max`, `ctx_avg_us` et `ctx_max_us`
  dans la ligne `perf: syscalls=... ctx=N ctx_avg=X cycles ctx_max=Y
  ctx_avg_us=Z ctx_max_us=W`. Nouveau `/bin/schedbench` : `fork` d'un enfant,
  1000 `wc_sched_yield()` par processus (2000 commutations ping-pong), mesure
  RDTSC cote ring 3 ; scenario QEMU `schedtest` (ajoute au job noyau CI). Mesures
  dans `docs/kernel/KERNEL_PERF.md`.
- **Harnais** : `tools/qemu/qemu-desktop.py` parse les nouveaux champs de
  `modtest`, exige `dup_refs=30`, les instantanes d'arenes identiques et une
  fragmentation <= 50 %, lance `asmbench` avec les lignes `file_write_big` /
  `file_read_big` (512 appels de 4096 octets, 2 MiB relus identiques) et ajoute
  le scenario `schedtest`. `.github/workflows/build.yml` execute `schedtest`
  dans la boucle des scenarios noyau. `tools/tests/wincraft-tools-test.py`
  attend la pousse du ble jusqu'a 120 s (au lieu de 45 s) : sous TCG charge,
  la ligne `wincraft: wheat grew` arrive parfois apres l'ancienne fenetre.

## Tas par classes de taille et commutation ring 3 pure (0.1.827)

Lot prepare sur main 0.1.817 (`cc131fe0`), rebasse sur main 0.1.826
(`cd8a63e3`) et renumérote 0.1.827 car 0.1.819 a 0.1.826 (dont Unix 0.1.824)
etaient deja pris.

- **Allocateur du tas** (`mm/kmalloc.c`, `include/kmalloc.h`) : 24 classes de
  taille. Les classes 16..2048 partagent une page de 4 Kio (256 a 2 objets,
  bitmap par slab) ; les classes 4096..65536 par pas de 4096 prennent un chunk
  de 1 a 16 pages avec un objet par chunk ; au-dela de 64 Kio, l'arène large de
  112 Mio depuis 0.1.958 (`LARGE_BASE = HEAP_BASE + 16 Mio`, tas total 128 Mio ;
  48 Mio avant 0.1.958, porte pour les ~67 Mio de buffers de WinCraft alloues
  depuis 0.1.953) sert des extents alignes sur les
  pages avec un en-tête de 64 octets et une liste d'extents libres fusionnes.
  Un slab vide est immediatement rendu au PMM (unmap + cadres liberes), un bloc
  large libere rend ses cadres au PMM et garde seulement son extent virtuel
  reutilisable. Fini le pas de croissance de 64 Kio qui laissait un trou de
  ~69 568 octets apres chaque grande allocation. `heap_stats` garde `blocks`
  (objets de slabs actifs + blocs larges + extents libres), `free_blocks`
  (slots libres + extents libres), `free_bytes`, `largest_free` et
  `frag_pct = (free_bytes - largest_free) * 100 / free_bytes` ; `used` compte
  le virtuel reserve (pages mappees + extents libres).
- **Mesure avant/apres** (`modtest`, 30 cycles de module, releve sur ISO
  0.1.818, revalide sur ISO 0.1.827) :
  `free_blocks` 6 -> 1, `free_bytes` 101 568 -> 200 640, `largest_free`
  69 568 -> 200 640, `frag_pct` 31 % -> **0 %**, `blocks` 15 -> 10,
  `heap_live` 12 771 680 -> 12 779 520, `heap_mapped` 12 873 728 -> 12 800 000.
  L'unique extent libre de 200 640 octets utiles vient de l'allocation
  temporaire de 196 608 octets dont les pages sont rendues au PMM. Journal :
  `MODTEST OK: cycles=30 dup_refs=30 bad_rejected=5 free_frames=5165->5165
  heap_live=12779520->12779520 blocks=10->10 free_blocks=1
  free_bytes=200640->200640 largest=200640 frag=0% modules=1` ; zones
  `dma_free=2816 normal_free=2349`, buddy `o0=1 o1=2 o2=0 o3=1 o4=0 o5=1 o6=0
  o7=0 o8=2 o9=1 o10=4`, identiques avant/apres les cycles. `memload` :
  `heap 12800000 -> 12800000 bytes, frames 5165 -> 5165` ; `mempressure` :
  `free_frames 5182 -> 5182`, `heap_live 12779520 -> 12779520` ; `cycle30` :
  `pmm_free=5165 procs=0 fds=0 udp=0`. Les tables statiques de l'allocateur
  (4096 descripteurs de slab, 1024 extents, 4096 pages owners) prennent
  environ 300 Kio de BSS : sur le releve 0.1.818, 52 cadres libres en moins
  que 0.1.817 (4564 -> 4512, DMA/NORMAL 2848/1664). Les lots fusionnes sur
  main (WinCraft/icones reduisant `wctex_data.h` d'environ 2,8 Mio, Unix 0.1.824
  ps/top/df, navigateur 0.1.826) expliquent 5213 cadres libres en 0.1.824 et
  5165 en 0.1.827 ; la stabilite avant/apres cycles reste exacte.
- **Commutation ring 3 pure** : nouveau syscall 138 `SYS_SCHED_YIELD_PURE`
  (`wc_sched_yield_pure()` dans `wcuser.h`). Dans `sched_switch`, le mode
  `SWITCH_YIELD_PURE` fait la meme transition READY/vruntime/choix du pair que
  `SWITCH_YIELD` mais ne fait pas `++visit_slices` et ne renvoie pas a la boucle
  d'inactivite ; `proc_timer_preempt()` continue de compter les ticks (6 ticks
  bornent une boucle de yields purs). `/bin/schedbench` enchaine une phase
  normale (1000 yields par processus, 2000 commutations, avec visites
  d'inactivite) et une phase pure (500 yields purs par processus, 1000
  commutations) ; sortie
  `[schedbench] PASS yields=1000 switches=2000 cycles_per_switch=9238816
  pure_yields=500 pure_switches=1000 pure_cycles_per_switch=48053`. Scenario
  `schedtest` (ISO 0.1.827) : `ctx=2747 avg=59239 cycles/19 us max=5705 us
  user_cycles_per_switch=9238816 pure_user_cycles_per_switch=48053` ;
  la commutation pure ring 3 est donc ~48 053 cycles (~16 us a 3,024 GHz)
  contre ~9 238 816 cycles (~3,1 ms) des que la boucle d'inactivite s'en mele
  (facteur ~192). Releves precedents : 0.1.818 54 619 / 11 045 376 ; 0.1.824
  67 859 / 9 303 974.
  `tools/qemu/qemu-desktop.py` (scenario `schedtest`) exige la nouvelle ligne et
  verifie que `pure_user_cycles_per_switch < user_cycles_per_switch`.
- **Harnais/docs** : `docs/kernel/KERNEL_PERF.md` section 0.1.827 (tableau
  avant/apres, chiffres de commutation et de demarrage), `version.h` 0.1.827.

## Étape noyau 0.1.848 — TCP robuste, fuites de sockets, appels chauds

- **TCP (`net/tcp.c`, `include/tcp.h`)** : keep-alive (10 s d'inactivite,
  sonde ACK sans charge `seq = snd_nxt - 1` toutes les 1 s, 5 sondes max puis
  echec ; reponse ACK immediate aux sondes du pair), ACK partiel (le reste du
  segment est renvoye tout de suite via `fast_retx`), fast retransmit apres
  3 ACK dupliques, ACK duplique sur segment hors sequence, compteur
  `dup_acks` et horodatage `last_rx`. Copies d'anneau `ring_copy_in/out`
  (boucle inline <= 32 o, deux `memcpy` au-dela). `tcp_buffer_bytes()` rend
  les octets RX+TX immobilises (24 576 o par connexion active).
- **Fuites (`net/socket.c`, `sched/proc.c`)** : `sockets_release_pid(pid)`
  ferme les sockets UDP et TCP d'un processus mort (y compris les sockets
  orphelins d'un `connect()` rate) ; appele depuis `proc_free_space()` avant
  `net_udp_release_pid()` et journalise `sockets: released N for pid X`.
  `sockets_list()` ajoute `tcp_active`, `tcp_buffers` et `udp` a la ligne
  `sockets: active ...`.
- **Appels chauds (`kernel/syscall.c`, `arch/x86/stubs.asm`)** : chemins
  courts asm `SYS_SOCKET` 145 (`syscall_fast_socket`) et `SYS_SEND`/`SYS_RECV`
  150/151 non bloquants (`syscall_fast_send`/`syscall_fast_recv`), tampon
  utilisateur valide page par page puis copie directe sans `sys_bounce`.
- **Table initrd (`fs/initrd.c`)** : `INITRD_MAX_FILES` passe de 512 a 1024
  (allocation `kcalloc`) ; avec les deux nouveaux outils, la table de 512
  entrees etait pleine et `initrd: file table full` coupait la fin de
  l'archive, dont `/win32/win32.dll` (programmes PE refuses).
- **Outils et tests** : `/bin/netbench` (sockets/send/recv cycles/appel +
  selftest) et `/bin/netfail` (8 sockets sans close) dans `Makefile` et
  `tools/build/mkinitrd.sh` ; `tests/cxx/tcp_test.c` (31 verifications,
  cible `build/tcp_test` dans `test-cxx`) ; `tools/tests/net-linux-test.py`
  verifie `netfail` -> `sockets: released 8` -> table vide -> `wget` ->
  `netbench` ; `docs/kernel/KERNEL_PERF.md` section 0.1.848 (chiffres
  avant/apres).

## Tas sans extents, buddy par zones, ordre 14 (0.1.843)

Lot prepare sur main 0.1.842 (branche `freebuff/noyau-840`, PR #259).

- **Tas** (`mm/kmalloc.c`, `include/kmalloc.h`) : 32 classes de slabs jusqu'a
  64 Kio inchangees (`<= 2048` : plusieurs slots par page ; `3072..65536` :
  un chunk de `ceil(taille/4096)` pages par objet). `slab_destroy()` rend les
  pages d'un slab vide au buddy au lieu de conserver des slots libres par
  classe. Au-dela de 64 Kio, `large_alloc()` prend des cadres au buddy et les
  mappe dans une zone virtuelle large ; `large_free()` les demappe et les rend
  au buddy (coalescence immediate). Descripteurs statiques :
  `large_blocks[2048]` (taille, base virtuelle, nombre de pages),
  bitmap `large_pages_used[192]`, `large_page_owner[12288]` pour retrouver un
  bloc en O(1) sans en-tete dans le bloc ; plus d'extent virtuel libre ni de
  `large_carved`. `heap_stats` expose `mapped` (octets physiques mappes),
  `blocks` (slabs/blocs actifs), `free_blocks`/`free_bytes`/`largest_free`
  (creux interne des slabs partiels et queue d'arrondi page), `used == mapped`.
- **Buddy** (`mm/buddy.c`, `include/buddy.h`) : `BUDDY_MAX_ORDER` 12 -> 14
  (blocs jusqu'a 64 Mio). Listes libres et compteurs a deux zones
  (`order_head[2][15]`, `order_count[2][15]`) : zone 0 DMA `< 16 Mio`
  (`BUDDY_DMA_FRAMES=4096`), zone 1 NORMAL `>= 16 Mio`. La coalescence a la
  liberation reste immediate ; `buddy_alloc_order()` garde le plus grand bloc
  libre de chaque zone en reserve autant que possible et prend d'abord un
  bloc non reserve de NORMAL, puis de DMA, enfin le plus petit bloc des deux
  (NORMAL a egalite). `buddy_alloc_below()` (SB16) cherche dans les deux
  zones. Nouvelle API `buddy_largest_free_pages(zone)` et
  `buddy_free_pages_zone(zone)`.
- **Mesures** : `heapbench.c` et `module.c` calculent la fragmentation du tas
  comme gaspillage interne `(mapped - live) / mapped` (delta par rapport au
  depart pour le banc) et la fragmentation buddy par zone
  `(free - (plus grand bloc DMA + plus grand bloc NORMAL)) / free` ; le banc
  compare la restauration exacte de tous les compteurs (`mapped`, `live`,
  `blocks`, `free_blocks`, `free_bytes`, `largest_free`, cadres). Le
  validateur `modtest` de `tools/qemu/qemu-desktop.py` accepte `free_blocks`,
  `free_bytes` et `largest_free` nuls quand le tas n'a aucun creux.
- **Test Doom** (`tools/tests/test-pe-seh.py`) : `click_left_until()` tient le
  bouton gauche jusqu'a la ligne de tir attendue (plus de clic perdu entre
  deux images sous TCG), `doom_walk_to()` poll les lignes de position fraiches
  pendant que W est tenu (ne conclut plus au blocage sur un pas court), la
  porte est visee par `doom_goto(832,464,stop=18)`, delais Doom 10 -> 20 s et
  chaingun tenue jusqu'a 4 tirs logues.
- **Resultats** : section 0.1.843 de `docs/kernel/KERNEL_PERF.md` (tas 29/69 %
  -> 2/22 %, buddy 39/50 % -> 10/25 %, DMA 2141 -> 3839 cadres, NORMAL 6144
  -> 4440, total inchange 8279 par mesure) ; `version.h` 0.1.843 ;
  `docs/CREDITS.md` credite les idees slab/buddy par zones.


## Tas 32 classes, buddy ordre 12, banc `heapbench` et FPU paresseux (0.1.840)

Lot prepare sur main 0.1.839 (`9ac6efe3`). Objectif : mesurer puis reduire la
fragmentation apres de longues series d'allocations de tailles melangees, et
baisser le cout de commutation de l'ordonnanceur sans casser l'equite.

- **Tas** (`mm/kmalloc.c`, `include/kmalloc.h`) : 32 classes de taille (1,5x
  jusqu'a 2048, classe 3072, puis 4096..65536 par pas de 4096). Deux hints
  next-fit (`slab_desc_hint`, `slab_page_hint`) reutilisent le dernier slab et
  la derniere page en O(1) au lieu de repartir du debut. `nobj = 4096/csize`
  pour les classes <= 2048, un objet par chunk au-dela ; `npages =
  ceil(csize/4096)`. Un slab vide est toujours rendu au PMM.
- **Buddy** (`mm/buddy.c`, `include/buddy.h`) : `BUDDY_MAX_ORDER` passe de 10 a
  12 (blocs contigus jusqu'a 4096 pages = 16 Mio). Compteurs `order_count[]`
  tenus en O(1) pour `buddy_free_blocks()` et les statistiques. `modtest`
  imprime en plus `buddy_free`, `buddy_largest` et `buddy_frag_pct =
  (free_pages - largest_pages) * 100 / free_pages` (fragmentation physique des
  cadres libres).
- **Banc `heapbench`** (`kernel/heapbench.c`, `include/heapbench.h`, commande
  shell `heapbench`, scenario QEMU `heapbench`) : 4096 operations deterministes.
  Serie tas : 72 % petites classes (16..512), 23 % moyennes (1024..16384), 5 %
  grandes (jusqu'a 64 Kio et arena large), avec liberation par index ; serie
  buddy : ordres melanges 0..12. Mesure `rounding_pct` (octets arrondis /
  demandes), `frag_pct` (formule du tas), `worst_frag_pct` (pire etat en cours
  de serie), `alloc_avg/max/p99` et `free_avg/max` (p99 = borne basse du seau
  d'histogramme log2 ou le cumul atteint 99 %), `largest_free`,
  `largest_pages`, et verifie la restauration exacte des compteurs.
- **Scheduler** (`sched/proc.c`, `arch/x86/idt.c`, `include/proc.h`) : FPU
  paresseux. `sched_switch` et `proc_timer_preempt` ne font plus
  FXSAVE/FXRSTOR ; ils posent CR0.TS et le vecteur 7 (#NM) appele
  `proc_fpu_nm()` sauve l'etat du proprietaire (`fpu_owner`) puis charge celui
  de la tache qui reprend. `fork()` copie l'etat logique du parent, `exec()`
  oublie l'ancien et remet TS, la sortie d'un slot libere `fpu_owner`.
  `PROC_SET_STATE` tient a jour un masque `ready_mask` et un compteur
  `ready_count` (O(1)) qui remplacent le balayage de `wc_yield_other_ready` ;
  `pick_ready_excluding` a un chemin rapide quand une seule tache est PRETE.
  L'arbre rouge-noir et la politique vruntime/priorite restent inchanges.
- **Resultats** : voir la section 0.1.840 de `docs/kernel/KERNEL_PERF.md`
  (tableaux avant/apres `heapbench`, `modtest`, `schedtest`, `multitask`).
- **Harnais/docs** : scenario `heapbench` et parseur `modtest` etendu dans
  `tools/qemu/qemu-desktop.py` ; `/bin/schedbench` fait 5 passes de 2000 yields
  purs (4000 commutations) et garde la meilleure pour amortir les preemptions
  de l'hote TCG ; `version.h` 0.1.840 ; `docs/CREDITS.md` credite les idees
  slab/buddy/FPU paresseux.

## Noyau 0.1.859 : fusion #259/#261, identite en chemin court, memoire et reseau

Base main 0.1.855 (`70ea1678`), branche `freebuff/noyau-856`, fusionnee avec
main 0.1.857 puis 0.1.858 au moment du push. La PR #259 est
fusionnee, la PR #261 etait deja dans main (revalidee par `test-net`), et le lot
0.1.848 absent de main est fusionne (TCP robuste, `sockets_release_pid`,
chemins courts socket/send/recv, `INITRD_MAX_FILES 1024`). Detail des mesures
dans `docs/kernel/KERNEL_PERF.md` section 0.1.859.

- **Appels systeme** (`arch/x86/stubs.asm`, `sched/proc.c`, `include/proc.h`,
  `kernel/syscall.c`) : chemins courts asm `SYS_GETUID` (105), `SYS_GETGID`
  (106), `SYS_RUID` (122) lisant `wc_current_uid/gid/ruid`. `proc_publish_ids()`
  les rafraichit dans `proc_publish_current()`, apres `exec` (setuid-root) et
  apres `SYS_SETUID`/`SYS_SETGID` ; 0 hors processus. `/bin/asmbench` mesure
  aussi `getuid` et `getgid` (20 000 appels).
- **Memoire** (`mm/kmalloc.c`, `mm/buddy.c`) : `class_for()` dichotomique sur
  32 classes, `slab_free()` sans division quand `nobj == 1` ; `zone_max[2]`
  dans le buddy (plus haut ordre libre par zone) mis a jour par les operations
  de liste pour des recherches d'ordre en O(1) a l'entree.
- **Ordonnanceur** : inchange au-dela de #259 (FPU paresseux, `ready_mask`).
- **Reseau** (`drivers/rtl8139.c`, `drivers/e1000.c`, `net/tcp.c`) : RTL8139
  verifie `CMD.BUFE` (bit 0) avant de consommer un en-tete et resynchronise un
  en-tete invalide sur CBR (`RxBufAddr`) ; copies TX/RX par `memcpy` (anneau
  RTL8139 avec repli) et `mfence` au lieu de `wbinvd` sur les deux cartes
  (DMA PCI coherent) ; TCP `MSS` 1000 -> 1400. `/bin/netbench` gagne une phase
  debit (32 lots de 4096 o en echo TCP, `cycles/byte` et `Kio/s` via
  `wc_ticks()`) ; `tools/tests/net-linux-test.py` verifie la ligne `bulk`.
- **Harnais** : `/bin/asmbench` (getuid/getgid), `/bin/netbench` (bulk),
  `tests/cxx/tcp_test.c` adapte au MSS 1400 (memes 31 verifications) ;
  `docs/dev/COORDINATION.md` ligne 0.1.859.

## Noyau 0.1.885 (lot 0.1.883) : MSTCP fenetre/IRQ, tas 28 classes, ordonnanceur

Base main 0.1.882 (`00d6eba2`), branche `freebuff/noyau-882`, lot concu en 0.1.883 puis fusionne sur main 0.1.884 (`4ab76a4b`) et rebumpe en 0.1.885.
Detail des mesures avant/apres dans `docs/kernel/KERNEL_PERF.md` section 0.1.885 (lot 0.1.883).

- **MSTCP** (`net/tcp.c`, `include/tcp.h`, `net/socket.c`, `net/net.c`,
  `kernel/syscall.c`) : fenetre glissante 32 Kio (`RX_MAX`/`TX_MAX` et
  `OUR_WINDOW`), MSS 1400, envoi de plusieurs segments par `pump` selon
  `snd_wnd`, go-back-N depuis `snd_una` au RTO ou 3 ACK dupliques, ACK differe
  (2 segments ou 1 tick) avec piggyback, mises a jour de fenetre a la lecture,
  `tcp_want_poll()`. `SYS_SEND` appelle `tcp_pump_all()` des qu'un appel a
  mis des octets en file (plus d'attente du tick de 10 ms pour segmenter).
  `SYS_RECV`/`SYS_SEND`/`SYS_ACCEPT`/`SYS_CONNECT` bloquent via `BLOCK_NET`
  arme sur la disponibilite, repris par `unix_net_resume()` au reveil ;
  `proc_net_wake()` est appele par `tcp_input()` et `proc_sleep_tick()`.
- **RTL8139** (`drivers/rtl8139.c`, `include/rtl8139.h`, `drivers/netnic.c`,
  `arch/x86/idt.c`, `init/kernel.c`) : anneau RX 64 Kio (ordre 4, `RCR`
  `0x1800F`), IRQ RX (ROK) armee sur la ligne PCI 11 ; le gestionnaire IRQ
  acquitte seulement `ISR` et pose un drapeau, la boucle d'inactivite pompe
  `net_visit()` puis dort en `hlt` (reveil immediat sur trame, plus de pas de
  10 ms) ; les cartes sans IRQ armee (e1000) gardent le pompage dense.
  `net_idle_rx()`/`tcp_poll()` drainent jusqu'a 32 trames.
- **Memoire** (`mm/kmalloc.c`) : 28 classes de taille
  `16, 24, 32, 64, 96, 128, 256, 512, 1024, 1536, 2048` puis les classes
  page-multiples 3072..65536 ; tables de pages de l'arene provisionnees au
  demarrage ; liberation des slabs/blocs rend les cadres a `pmm_free_frame()`
  qui fusionne les voisins libres dans `buddy_free_order()`, et les bitmaps de
  pages redeviennent des plages contigues pour le prochain bloc.
- **Ordonnanceur** (`sched/proc.c`, `include/proc.h`) : `fpu_set_ts()` n'ecrit
  CR0.TS que s'il n'est pas deja pose ; chemin rapide `pick_ready_excluding()`
  quand <= 8 processus sont prets (balayage ordre RR equivalent) ;
  `proc_sched_visit()` utilise `fpu_set_ts()` ; suppression de
  `fpu_bind_process`/`fpu_save_owner` ; reprise `BLOCK_NET` dans
  `wakeup_deliver()`.
- **Tests** : `tests/cxx/tcp_test.c` etendu (44 verifications : fenetre
  multi-segments, go-back-N RTO, ACK differe, dup ACK, fenetre pair,
  comptabilite 65536) ; `tools/tests/net-linux-test.py` attend `rx ring 65536
  bytes`. `docs/dev/COORDINATION.md` ligne 0.1.885 (lot 0.1.883).

## Noyau 0.1.891 (lot developpe en 0.1.886) : IRQ RX e1000, buddy au plus juste, rafales TCP, chemin rapide ordonnanceur

Base main 0.1.885 (`b980092c`), branche `freebuff/noyau-882` ; lot fusionne sur
main 0.1.887 (`0b0e47f2`, memoire par processus + WinCraft) puis sur main 0.1.890
(`ef2d5a06`, multitache stable et signaux), et rebumpe en 0.1.891.
Detail des mesures avant/apres dans `docs/kernel/KERNEL_PERF.md` section 0.1.891.

- **IRQ e1000** (`drivers/e1000.c`, `include/e1000.h`, `drivers/netnic.c`,
  `init/kernel.c`) : ligne PCI lue en `0x3C` ; si valide (< 16), `IMC` masque
  tout, `ICR` vide, `IMS` arme `RXO | RXDMT0 | RXT0` (`0xD0`), ligne deverrouillee
  au PIC ; le gestionnaire IRQ lit `ICR` et pose un drapeau atomique
  (`e1000_irq_ack`/`e1000_irq_take`). `netnic_irq_armed/ack/take` couvrent les
  deux cartes. La boucle d'inactivite consomme l'IRQ, note le tick et dort en
  `hlt` (reveil par trame) ; secours : si une attente reseau dure 2 ticks sans
  IRQ, pompage dense `net_visit(); dns_visit(); pause` sans `hlt`.
- **Buddy** (`mm/buddy.c`) : `buddy_alloc_order()` fait un meilleur ajustement
  global DMA/NORMAL en deux passes (blocs hors reserve des plus grands blocs
  d'abord, puis plus petit des deux plus grands blocs ; egalite -> NORMAL).
  Le bloc d'ordre 12 (16 Mio) reste intact (`largest_pages=4608`, hist `o12=1`),
  fragmentation buddy 20 %/43-52 % -> **10 %/21 %**, `heapbench: PASS`,
  `free_frames=6547->6547`, `refusals=0`.
- **TCP** (`net/tcp.c`) : `TX_BURST_SEGS` (4) borne les segments emis par
  `pump()` ; `tcp_poll()` draine 32 trames puis `tcp_flush_acks()` acquitte par
  lot les ACK differes avant `tcp_pump_all()`. `netbench` bulk 120-131 ->
  121-752 Kio/s sur releves isoles (114 Kio/s dans `make test-net` sur l'ISO
  fusionnee 0.1.891, 512 Kio/s sur l'ISO 0.1.888 precedente, 97-156 Kio/s
  selon charge), pics
  1 422 Kio/s hote calme ; la variance reste dominee par l'hote TCG.
- **Ordonnanceur** (`sched/proc.c`) : `proc_state_update()` en ligne forcee,
  `proc_publish_current()` direct (pid/ppid/uid/gid/ruid), `pick_ready_excluding()`
  sur les bits du masque tournes autour du curseur RR (<= 8 taches, ordre
  d'egalite identique), `wakeup_deliver()` teste en ligne le cas sans attente
  et `wake_account()` n'est appele que si necessaire. La boucle d'inactivite
  ne paie le suivi IRQ/tick que lorsqu'une tache attend le reseau. `schedtest` :
  commutation pure 37 073-39 035 -> **32 789-36 298 cycles** (-4 a -12 %) ;
  `waketest` PASS (53 wakes, 6 957 us contre 8 132 us).
- **Version, docs et tests** : `include/version.h` 0.1.891 ; `KERNEL_PERF.md`,
  `KERNEL_STRUCTURE.md`, `COORDINATION.md` mis a jour ; aucun code tiers repris,
  `docs/CREDITS.md` inchange. ISO + `test-cxx`, `test-net` (rtl8139 + e1000),
  `test-pe`, `test-pe-seh` complet (992 ok ; second boot KVM, le sprint Doom
  TCG expirant sur cet hote ralenti) : tous rc=0 sur l'ISO finale.
