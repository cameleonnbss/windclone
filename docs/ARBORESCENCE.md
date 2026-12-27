# Arborescence du dépôt WindClone

Ce document décrit l'arbre des dossiers du dépôt et le rôle de chacun. La règle
est simple : une responsabilité, un dossier. Le noyau suit le découpage d'un
noyau Unix (mémoire, ordonnanceur, fichiers, réseau, pilotes), l'espace
utilisateur et le navigateur sont séparés, les outils sont rangés par usage et
la documentation par sujet.

## Vue d'ensemble

```text
windclone/
├── .github/workflows/        CI GitHub Actions (build, distro, release)
├── Makefile                  construction du noyau, de l'utilisateur, de l'initrd et de l'ISO
├── README.md, README.fr.md   présentation du projet
├── LICENSE                   licence MIT
├── REQUIREMENTS.md           prérequis de construction
├── compile_flags.txt         options pour les outils d'analyse C/C++
├── limine.conf               configuration Limine de l'ISO
├── config/                   fichiers de configuration embarqués (auto-installation)
├── linkers/                  scripts d'édition de liens (kernel, user, hog)
├── src/
│   ├── boot/                 chargeur BIOS MBR (mbr.asm, stage2.asm)
│   ├── kernel/               noyau WindClone (voir ci-dessous)
│   ├── browser/              navigateur /bin/browser (moteur, rendu, JS, layout)
│   ├── user/                 programmes de l'espace utilisateur (/bin, bibliothèques)
│   ├── modules/              sources des modules noyau chargeables (.wcm)
│   └── rust/                 composant Rust freestanding utilisateur (rusthello)
├── resources/                ressources libres tierces (polices, icônes, Freedoom)
├── rootfs/                   contenu initial du système de fichiers en RAM
├── tools/                    outillage, rangé par usage (voir ci-dessous)
├── tests/                    tests hôtes et scénarios de bout en bout
├── docs/                     documentation, rangée par sujet (voir ci-dessous)
├── vendor/                   dépendances tierces vendorées (doom, duktape, micropython)
├── lib/                      bibliothèque standard Python embarquée (/lib/python)
├── build/                    sorties de construction (non versionné)
├── isodir/                   arborescence intermédiaire de l'ISO (généré)
└── captures/                 captures d'écran réelles produites par les scénarios QEMU
```

`windclone*.iso` et `build/` sont des sorties de `make` : ils ne sont pas
versionnés. `rootfs/` reste l'image de départ du système en RAM ; les
ressources tierces qui ne sont pas des fichiers du système vivent dans
`resources/` et sont injectées dans l'initrd par `tools/build/mkinitrd.sh`.

## Noyau : `src/kernel/`

Le noyau est monolithique, comme Linux : un seul ELF64 chargé par Limine, avec
des pilotes optionnels en modules `.wcm`. Chaque dossier correspond à une
responsabilité.

| Dossier | Rôle |
| --- | --- |
| `init/` | Point d'entrée `kernel.c`, séquence de démarrage et auto-tests de boot. |
| `arch/x86/` | Code spécifique x86_64 : GDT, IDT, stubs d'interruption et de contexte, routines d'assembleur. |
| `mm/` | Mémoire : pages physiques (`pmm.c`), allocateur buddy (`buddy.c`), zones DMA/NORMAL (`zones.c`), pagination (`paging.c`), tas (`kmalloc.c`), `mmap.c`. |
| `sched/` | Ordonnanceur (`sched.c`), file rouge-noir (`runqueue.c`), processus (`proc.c`), threads noyau, verrous et wait queues (`thread.c`). |
| `kernel/` | Cœur du système : appels système (`syscall.c`), chargeur de modules `.wcm` (`module.c`), chargeurs ELF/PE, mode utilisateur, descripteurs (`fds.c`), journal, perf, énergie, couche Win32. |
| `fs/` | Systèmes de fichiers : VFS, montages et inodes, tmpfs, procfs, initrd, FAT16/FAT, stockage racine, UNIX. |
| `drivers/` | Un fichier par pilote (clavier, souris, e1000, ATA/AHCI, disque, VGA/VBE, audio, PCI, RTC, timer, série) et la couche d'enregistrement `driver.c`. |
| `net/` | Pile réseau : ethernet/IPv4/UDP/DHCP, TCP, sockets BSD, DNS, HTTP, TLS. |
| `ipc/` | Tubes (`pipes.c`), files de messages et sémaphores (`ipc.c`). |
| `crypto/` | AES, SHA-256/384, grands nombres, courbes EC, vérification de certificats, aléatoire. |
| `lib/` | Utilitaires du noyau : chaînes, décompression, zip, arbre rouge-noir, enveloppes Rust, codecs média (`lib/media/`). |
| `ui/desktop/` | Interface : bureau, fenêtres, shell, Explorateur, Paramètres, Gestionnaire des tâches, mise à jour, installation, récupération, polices et icônes générées. |
| `ui/apps/` | Applications fenêtrées : calculatrice, horloge, calendrier, Bloc-notes, Paint, Photos, Lecteur multimédia, Caméra, Contacts, Tâches, etc. |
| `ui/games/` | Jeux intégrés : WinCraft, DOOM, Tetris, Solitaire, et leur police pixel. |
| `include/` | En-têtes publics du noyau, contrats partagés (`wcabi.h`) et API internes. |
| `rust/` | Modules noyau Rust `no_std` (`wc_text`, `wc_clock`, `wc_keys`, `wc_sched`, `wc_update`, `wc_json`). |

Le noyau utilise `src/kernel/include` pour ses en-têtes ; les sources C sont
compilées en `build/<dossier>/<fichier>.o` par le `Makefile`.

## Espace utilisateur et navigateur

| Dossier | Rôle |
| --- | --- |
| `src/browser/` | Navigateur `/bin/browser` : interface et rendu (`browser*.c`), moteur JavaScript et pont Duktape (`browser_js.c`, `duk_port.c`, `duk_asm.asm`, `js_prelude.h`), moteur de mise en page C++ (`browser_layout*.cpp/.hpp`), polices graphiques (`gfxfont.c`). |
| `src/user/` | Commandes Unix et Windows de l'espace utilisateur (`/bin/*`), bibliothèques partagées, utilitaire C++ (`cxx/`), codecs embarqués (`h264bsd/`, `helix_aac/`). |
| `src/modules/` | Source du module noyau `ps2mouse` (`mouse.c`), compilée en `build/mouse.wcm`. |
| `src/rust/` | Programme Rust freestanding `rusthello.rs` construit par `tools/build/build-rust.sh`. |
| `src/boot/` | Chargeur d'amorçage BIOS écrit en assembleur (MBR et second étage). |

## Ressources libres : `resources/`

Les œuvres tierces utilisées pour construire l'image sont regroupées ici, avec
leurs licences et les crédits dans `docs/CREDITS.md`.

| Dossier | Contenu |
| --- | --- |
| `resources/fonts/` | Polices libres et licences : Selawik (interface), DejaVu Sans Mono, JetBrains Mono, Minecraft-Font, Segoe Fluent Icons (EULA). |
| `resources/icons/` | Icônes ICO : pack Windows (`windows/`), icônes libres d'applications et de jeux (`free/` : Win11-icon-theme, Fluent UI System Icons, Freedoom) et `NOTICE.md` (origine et droits). |
| `resources/games/` | `freedoom1.wad` (Freedoom phase 1), copié dans l'initrd sous `/games/freedoom1.wad`, et sources libres de WinCraft (`wincraft/` : Rosources CC0, Kenney CC0, OpenGameArt CC0, Sky CC0) avec leurs fichiers de licence et `NOTICE.md`. |

Les scripts de `tools/assets/` transforment ces ressources en tableaux C
compilés dans le noyau (`uifont.c`, `monofont.c`, `gfxfont.c`, `wcfont.c`,
`icons_data.c`, `wallpaper_data.c`).

## Outils : `tools/`

Rangés par usage ; les chemins sont référencés par le `Makefile`, la CI et les
scripts de test.

| Dossier | Rôle |
| --- | --- |
| `tools/build/` | Construction et paquets : `build-iso.sh`, `build-usb.sh`, `build-rust.sh`, `fetch-limine.sh/.ps1`, `mkinitrd.sh`, `mkiso-variant.sh`, `mkupdate.py`. |
| `tools/ci/` | Vérifications utilisées par la CI : `boot-check.py` (BIOS/UEFI), `check-icons.py`, `kernel-perf.py`, `verify-iso.sh`. |
| `tools/qemu/` | Pilotage QEMU : `qemu-desktop.py` (scénarios et captures), `qmp-type.py`. |
| `tools/tests/` | Tests et pilotes de scénarios : `local-test.sh`, `https-test.sh`, `apps*-test.py`, `cmd-test.py`, `disk-test.py`, `doom-test.py`, `games-test.py`, `wincraft-test.py`, `settings-persist.py`, `statfs-e2e.py`, `users-e2e.py`, `login-test.py`, `update-test.py`, `test-python.py`, `wm-audit-test.py`, `wc-fsck.py`, tests hôtes `aac_host_test.c` et `h264_host_test.c`. |
| `tools/assets/` | Génération d'actifs : `mkfont.py`, `mkmonofont.py`, `mkgfxfont.py`, `mkwcfont.py`, `mkfreeicons.py` (ICO libres depuis leurs SVG/PNG sources), `mkicons.py`, `mkwallpaper.py`, `genh264.py`, `genmedia.py`, `vidframes.py`, `make-sample-*.py`, `make-win32-dll.py`. |
| `tools/shots/` | Campagnes de captures d'écran (`apps-look-shots.py`, `lot*-shots.py`, `wincraft-shot.py`). |
| `tools/net/` | Serveurs de test réseau : `wcweb.py`, `tls-server.py` et certificats `tls/`. |
| `tools/vm/` | Intégration machine virtuelle (`virtualbox/create-windclone-vm.cmd` et son README). |

## Documentation : `docs/`

| Dossier | Rôle |
| --- | --- |
| `docs/ARBORESCENCE.md` | Ce document. |
| `docs/CREDITS.md` | Crédits, licences, ressources tierces et provenance de chaque lot. |
| `docs/ICONS.md` | Inventaire généré des icônes du bureau (`tools/assets/mkicons.py`). |
| `docs/ICONES.md` | Audit avant/après des icônes d'applications et de jeux (sources, licences, crédits). |
| `docs/kernel/` | `KERNEL_STRUCTURE.md` (rôle des dossiers du noyau) et `KERNEL_PERF.md` (mesures de boot et de coût). |
| `docs/browser/` | `BROWSER.md` (navigateur, fonctionnalités et limites) et `youtube-replay.md` (rejeu YouTube réel). |
| `docs/apps/` | Documents des applications et de l'interface : audit des apps, animations, horloge, lecteur multimédia, menus contextuels, gestionnaire des tâches. |
| `docs/games/` | Documents des jeux : `DOOM.md`, `SOLITAIRE.md`, `TETRIS.md`, `WINCRAFT.md`. |
| `docs/system/` | Système : `CMD.md`, `UNIX.md`, `WIN32.md`, `ISO.md`, `iso-size.md`, `WINDOWS-VM-PLAN.md`. |
| `docs/dev/` | Développement : `CONTRIBUTING.md`, `COORDINATION.md`, `ROADMAP.md`. |
| `docs/plans/` | Spécifications de travail (`wincraft-spec.md`). |
| `docs/proposals/` | Propositions d'évolutions (`browser-followups.md`). |
| `docs/screenshots/` | Captures réelles du bureau et des applications, référencées par les README. |
| `docs/wallpaper.png` | Image de référence du fond d'écran par défaut. |

## Tests et intégration continue

| Dossier/chemin | Rôle |
| --- | --- |
| `tests/cxx/` | Tests hôtes C++ (explorateur, disposition du navigateur, gestionnaire des tâches, WinCraft, etc.), lancés par `make test-cxx`. |
| `tests/pe/` | Tests des programmes PE/Win32. |
| `tests/python/` | Tests de l'interpréteur Python embarqué (dans l'initrd). |
| `tests/screenshots/` | Captures de référence des tests de captures. |
| `tests/*.py`, `tests/*.sh` | Scénarios de bout en bout : installation, mise à jour, disques, USB, fsck, auto-installation. |
| `.github/workflows/build.yml` | CI principale : construction, tests C++, scénarios QEMU, captures, ISO. |
| `.github/workflows/distro.yml` | CI de l'image installée et des scénarios de distribution. |
| `.github/workflows/release.yml` | Publication des versions et des fichiers associés. |

## Chaîne de construction

1. `make` compile le noyau (`src/kernel/`), l'espace utilisateur
   (`src/user/`, `src/browser/`), les modules et les tests hôtes.
2. `tools/build/mkinitrd.sh` assemble `rootfs/` + les binaires construits et les
   ressources injectées (`resources/games/freedoom1.wad`) en `build/initrd.tar`.
3. `tools/build/build-iso.sh` produit l'ISO amorçable Limine avec
   `tools/build/fetch-limine.sh`.
4. `make test-cxx` lance les tests hôtes ; `tools/tests/local-test.sh` et
   `tools/qemu/qemu-desktop.py` pilotent les scénarios QEMU et les captures.
