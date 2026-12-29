<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/banner-light.svg">
  <img src="docs/banner-dark.svg" alt="WindClone — système d'exploitation amateur de style Unix/POSIX avec un bureau inspiré de Windows 11" width="1280">
</picture>

# WindClone

**Un système d'exploitation amateur de style Unix/POSIX pour x86_64, avec un bureau inspiré de Windows 11 et des applications Windows par-dessus.**

[![Compilation](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![Distro](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml)
[![Jeux](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml)
[![Publication](https://github.com/cameleonnbss/windclone/actions/workflows/release.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/release.yml)
[![Version publiée](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/releases)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-0d1117?style=flat-square&labelColor=b91c1c)](LICENSE)

[![C](https://img.shields.io/badge/C-noyau%20%26%20espace%20utilisateur-b91c1c?style=flat-square&labelColor=0d1117&logo=c&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![C++](https://img.shields.io/badge/C%2B%2B-explorateur%20%26%20composants%20noyau-b91c1c?style=flat-square&labelColor=0d1117&logo=cplusplus&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![Rust](https://img.shields.io/badge/Rust-r%C3%A8gles%20texte%20%26%20CSS-b91c1c?style=flat-square&labelColor=0d1117&logo=rust&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![Assembleur](https://img.shields.io/badge/x86__64-assembleur-b91c1c?style=flat-square&labelColor=0d1117)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![HTML/CSS/JS](https://img.shields.io/badge/HTML%2FCSS%2FJS-Gumbo%20%C2%B7%20libcss%20%C2%B7%20Duktape-b91c1c?style=flat-square&labelColor=0d1117&logo=html5&logoColor=white)](docs/browser/BROWSER.md)
[![Java](https://img.shields.io/badge/Java-JVM%20%26%20JARs-c9a227?style=flat-square&labelColor=0d1117&logo=openjdk&logoColor=white)](https://github.com/cameleonnbss/windclone/blob/main/src/user/jvm.cpp)
[![Python / MicroPython](https://img.shields.io/badge/Python%20%2F%20MicroPython-outils%20%26%20runtime-c9a227?style=flat-square&labelColor=0d1117&logo=python&logoColor=white)](#tests)

[English](README.md) · **Français**

</div>

---

WindClone est un système d'exploitation écrit pour les ordinateurs x86_64. Il
démarre depuis une seule ISO hybride BIOS/UEFI vers un bureau graphique, et il
exécute aussi bien ses propres programmes ELF64 que de vrais programmes Windows
PE32+ `.exe`. Le projet repose sur un noyau autonome avec une base Unix/POSIX
(arborescence standard, `/proc`, shell POSIX, outils de base, gestionnaire de
paquets) et, par-dessus, une interface et des applications inspirées de
Windows 11.

Le noyau, le gestionnaire de mémoire, l'ordonnanceur, la couche de fichiers, la
pile réseau, la pile graphique, le moteur du navigateur, les jeux et les
applications font partie de ce dépôt. Aucun code source Microsoft n'est inclus.
WindClone est en **bêta** : la version **0.1.781** est la version actuelle. Elle
permet d'explorer le système, d'utiliser les applications intégrées, le
navigateur, les jeux et les outils Unix, mais ce n'est pas encore un système
utilisable tous les jours à la place de Windows ou Linux.

> [!NOTE]
> L'ISO démarre en direct et garde les fichiers utilisateur en RAM quand aucun
> disque de données n'est branché. Le compte local par défaut est `user`. Les
> captures de ce README ont été prises sur la version **0.1.781** dans QEMU avec
> de vrais événements souris et clavier PS/2.

## Ce que c'est

WindClone réunit deux mondes dans un seul système :

- **Unix/POSIX en dessous.** Une arborescence standard (`/bin`, `/etc`,
  `/proc`, `/sys`, `/home`, `/tmp` et d'autres), un shell POSIX `/bin/sh`, des
  outils de base (`ls`, `cat`, `grep`, `sed`, `awk`, `tar`, `gzip`, `vi`,
  `less`, `top`, `df`, `du`, `chmod`, `chown`, `ln`, etc.), des utilisateurs et
  des groupes, `apt` avec les paquets `.wcpkg`, et un module noyau Rust
  autonome pour les règles partagées de texte, JSON et CSS.
- **Un bureau et des applications de style Windows 11.** Bureau, menu
  Démarrer, barre des tâches, gestionnaire de fenêtres avec ancrage et bureaux
  virtuels, Explorateur, Paramètres, Bloc-notes, Paint, WordPad, Calculatrice,
  Gestionnaire des tâches, Photos, Lecteur multimédia, Outil Capture, Éditeur
  de registre, Terminal (cmd, PowerShell et `sh` POSIX), navigateur, WinCraft,
  DOOM, Tetris, Solitaire, et un chargeur PE32+ avec une couche Win32 minimale
  pour exécuter de vrais programmes Windows `.exe`.

La base n'est ni un noyau Linux ni un sous-système Windows : WindClone a ses
propres processus ring 3, son chargeur ELF64, son chargeur PE32+, sa frontière
d'appels système et ses pilotes.

## Ce qui fonctionne aujourd'hui

| Domaine | État dans la 0.1.781 |
|---|---|
| Démarrage | ISO hybride BIOS et UEFI construite avec Limine. Démarrage testé dans QEMU en BIOS et UEFI, et sur images disque. |
| Noyau | Noyau C11 autonome avec points d'entrée assembleur, composants C++17, un module Rust, pagination, tas, interruptions, PIT/RTC, ordonnanceur ring 3 et récupération des processus. |
| Bureau | Framebuffer composé, fond Bloom, icônes de style Windows, barre des tâches, zone de notification, réglages rapides, calendrier, fenêtres arrondies, ombres, ancrage Aero Snap, vue des tâches, bureaux virtuels, dispositions `Win+Z`, menus contextuels, thèmes clair et sombre avec réglages persistants. |
| Menu Démarrer et barre des tâches | Applications épinglées, recherche immédiate, liste complète de `/bin`, épinglage et désépinglage, jumplists, indicateurs d'application ouverte, zone de notification et horloge. |
| Explorateur | Volet de navigation, barre d'adresse, copier/couper/coller, renommer, supprimer, nouveau dossier, glisser-déposer, recherche de fichiers, Propriétés (Général, Détails, Sécurité), modes d'affichage, tri, restauration et vidage de la Corbeille. |
| Applications | Paramètres, Bloc-notes, Paint, WordPad, Calculatrice (standard, scientifique, graphiques), Gestionnaire des tâches (processus, performances, démarrage), Photos, Lecteur multimédia, Caméra, Magnétophone, Météo, Calendrier, Horloge, To Do, Contacts, Téléphone, Outil Capture, Pense-bêtes, Éditeur de registre, Panneau de configuration, Gestionnaire de périphériques, lecteur PDF, installeur. |
| Terminal | Famille `cmd` (batch, redirections, tubes, `if`, `for`, `xcopy`, `robocopy`, `tasklist`, `taskkill`), mode PowerShell (`Get-ChildItem`, `Get-Process`, `Get-Content`, `Where-Object`, `Sort-Object`, `Select-Object`, `Measure-Object`, `Stop-Process`, tubes), et `sh` POSIX avec les outils de `/bin`. Onglets et profils avec `wt`. |
| Base Unix | `/proc` et `/sys`, `/etc/passwd` et groupes, `useradd`, `passwd`, `su`, `sudo`, `cron`/`at`, `apt`, shell POSIX, utilitaires de base et espace utilisateur ELF64. Voir [docs/system/UNIX.md](docs/system/UNIX.md). |
| Windows `.exe` | Chargeur PE32+ en ring 3 avec relocations, TLS/TEB/PEB, imports, vraie DLL `WIN32.DLL` (`kernel32`, `user32`, `gdi32`), `LoadLibraryA`, `GetProcAddress`, threads et `CRITICAL_SECTION`. Exécute les exemples, les outils libres et les jeux. Voir [docs/system/WIN32.md](docs/system/WIN32.md). |
| Navigateur | Vrai HTTP/HTTPS avec BearSSL et les autorités racines embarquées, gzip/deflate, analyse HTML5 Gumbo, cascade libcss, JavaScript Duktape, DOM, formulaires et cookies, onglets, favoris, historique, téléchargements, recherche dans la page, zoom, restauration de session, pages d'erreur style Edge, images AVIF/WebP/PNG/JPEG/SVG. Voir [docs/browser/BROWSER.md](docs/browser/BROWSER.md). |
| Jeux | WinCraft (survie voxel 3D, fabrication, mobs, sauvegardes), DOOM (doomgeneric avec Freedoom), Tetris, Solitaire, Snake et d'autres jeux `.exe`. Voir [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) et [docs/games/DOOM.md](docs/games/DOOM.md). |
| Paquets | Format `.wcpkg` v1, `winget` côté Windows et `apt` côté Unix, dépôts locaux et installation/suppression/liste/recherche. Voir [docs/packages/WCPKG.md](docs/packages/WCPKG.md). |
| Installeur et mise à jour | Installeur disque (ATA/AHCI, partition de données persistante), installation automatique, image USB, contrôle de version et paquet SHA-256, réparation/redimensionnement `wc-fsck.py`, console de récupération et mode sans échec. |
| Comptes et sécurité | Écran de connexion avec plusieurs comptes locaux, mots de passe facultatifs, fichiers par compte, écran de sécurité `Ctrl+Alt+Suppr`, verrouillage de session et changement d'utilisateur. |

### Applications intégrées

| Application | Rôle |
|---|---|
| **Explorateur** | Parcourir les fichiers, presse-papiers, glisser-déposer, nouveau dossier, recherche, Propriétés, Corbeille, barre d'adresse et modes d'affichage. |
| **Paramètres** | Personnalisation (fond, couleur d'accentuation, taille des icônes, effets, thème clair/sombre), affichage, heure et langue, son, réseau, comptes, applications, accessibilité, confidentialité, sécurité, mise à jour et À propos. |
| **Bloc-notes** | Édition de texte, Enregistrer sous, encodages, polices, zoom et Annuler/Rétablir. |
| **Paint** | Zone de dessin avec formes, remplissage, couleurs, ouverture/enregistrement d'images et Enregistrer sous. |
| **WordPad** | Édition de texte enrichi avec mise en forme, listes, tableaux, images et mise en page. |
| **Gestionnaire des tâches** | Onglets Processus, Performances et Démarrage avec courbes processeur et mémoire en direct. |
| **Terminal** | cmd, PowerShell et shell POSIX dans des onglets, avec profils. |
| **Navigateur** | Navigation HTTPS, onglets, favoris, téléchargements, recherche, zoom, cookies, images et pages JavaScript. |
| **WinCraft** | Jeu de survie voxel 3D avec génération de monde, biomes, grottes, minerais, fabrication, coffres, fours, mobs et sauvegardes. |
| **DOOM** | Épisode 1 de Freedoom avec le moteur doomgeneric, musique et son. |

## Captures

Toutes les captures sont de vraies captures du framebuffer QEMU sur la version
**0.1.781**, pilotées avec de vrais événements souris et clavier PS/2. Le
script de capture est
[`tools/shots/readme-shots.py`](tools/shots/readme-shots.py), et chaque fichier
est décrit dans [docs/screenshots/README.md](docs/screenshots/README.md).

| | |
|---|---|
| ![Bureau WindClone avec le fond Windows 11, les icônes et la barre des tâches](docs/screenshots/desktop-0.1.781.png) | ![Menu Démarrer avec les applications épinglées](docs/screenshots/start-menu-0.1.781.png) |
| **Bureau** — 0.1.781, compte `user` par défaut. | **Menu Démarrer** — applications épinglées, recherche et alimentation. |
| ![Explorateur ouvert sur les dossiers utilisateur](docs/screenshots/explorer-0.1.781.png) | ![Paramètres, page Personnalisation](docs/screenshots/settings-0.1.781.png) |
| **Explorateur** — volet de navigation, barre d'adresse et liste de fichiers. | **Paramètres** — page Personnalisation. |
| ![Terminal Windows avec le profil PowerShell](docs/screenshots/powershell-0.1.781.png) | ![Navigateur affichant le dépôt GitHub WindClone](docs/screenshots/browser-github-0.1.781.png) |
| **Terminal** — profil PowerShell avec `Write-Output` et `Get-Process`. | **Navigateur** — `github.com/cameleonnbss/windclone` en HTTPS. |
| ![Navigateur affichant l'article Windows 11 de Wikipédia en français](docs/screenshots/browser-wikipedia-0.1.781.png) | ![WinCraft dans un monde Solo](docs/screenshots/wincraft-0.1.781.png) |
| **Navigateur** — `fr.wikipedia.org/wiki/Windows_11` en HTTPS. | **WinCraft** — monde Solo avec HUD, barre rapide et cœurs. |
| ![DOOM en E1M1 avec le WAD Freedoom](docs/screenshots/doom-0.1.781.png) | |
| **DOOM** — E1M1 en jeu, pistolet et barre d'état. | |

## Compilation et lancement

### Prérequis

- Linux ou WSL. La CI utilise Ubuntu 24.04.
- `gcc`, `g++`, `make`, `nasm`, `rustc` (avec la cible `x86_64-unknown-none`),
  `xorriso`, `curl`, `mingw-w64` (`x86_64-w64-mingw32-gcc`, `ld`, `dlltool`,
  `windres`).
- `qemu-system-x86` et OVMF pour les tests locaux et les captures.
- Python 3 et Pillow pour les scripts facultatifs.

Sous Ubuntu :

```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm rustc xorriso qemu-system-x86 ovmf \
  gcc-mingw-w64-x86-64-win32 binutils-mingw-w64-x86-64 python3-pil curl
rustup target add x86_64-unknown-none
```

### Construire l'ISO

```bash
git clone https://github.com/cameleonnbss/windclone.git
cd windclone
git checkout main
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

La compilation produit `windclone-0.1.781.iso` et garde `windclone.iso` comme
lien symbolique pour les scripts. C'est une image hybride qui démarre depuis un
CD ou une clé USB sur les machines BIOS et UEFI. `make verify-iso` vérifie le
nom de l'ISO, le menu et le démarrage en BIOS et UEFI ; `build/iso-manifest.txt`
liste chaque fichier avec son SHA-256. La charge de l'installeur
(`boot/install.img`), l'entrée `Installer WindClone`, le mode sans échec,
l'installation automatique et la console de récupération sont documentés dans
[docs/system/ISO.md](docs/system/ISO.md).

### Lancer dans QEMU

```bash
make run
```

Ou lancer QEMU directement avec l'ISO :

```bash
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512
```

Les captures du navigateur ont besoin de plus de mémoire pour les grosses
pages ; le script de capture du README utilise `-m 1536`.

### Essayer l'installeur

```bash
qemu-img create -f raw /tmp/windclone-disk.img 64M
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512 \
  -drive file=/tmp/windclone-disk.img,format=raw,if=ide
```

### Écrire l'ISO sur une clé USB

> Cette commande efface le périphérique cible. Vérifiez deux fois son nom.

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

`make usb` construit une image disque USB amorçable.

## Tests

Le dépôt contient des tests unitaires sur l'hôte et des scénarios d'intégration
dans QEMU. Les commandes ci-dessous sont celles utilisées par la CI et par le
workflow de capture du README.

```bash
# Tests hôte : cœur C++, module Rust, interpréteur Python, exemples DLL Win32
make test-cxx test-rust test-python test-pe

# Audit des icônes : chaque identifiant existe, a des pixels à chaque taille et est utilisé
python3 tools/ci/check-icons.py

# Vérifications ISO et démarrage (BIOS + UEFI)
make verify-iso
./tools/tests/local-test.sh

# Harnais WinCraft de bout en bout dans QEMU (vraie entrée PS/2)
python3 tools/tests/wincraft-test.py windclone.iso

# Harnais DOOM de bout en bout dans QEMU (WAD Freedoom, E1M1, son)
python3 tools/tests/doom-test.py windclone.iso

# Captures du README pour la version actuelle
python3 tools/shots/readme-shots.py all windclone.iso
```

Les scripts lisent le journal série du noyau : les vérifications décrivent le
comportement réel et pas seulement les pixels. La CI exécute ces suites dans
`.github/workflows/build.yml`, `.github/workflows/distro.yml` et
`.github/workflows/jeux.yml`.

## Utilisation

- Cliquez sur une icône ou un bouton de la barre des tâches pour ouvrir ou
  focaliser une fenêtre.
- Cliquez avec le bouton droit sur le bureau ou un fichier pour le menu
  contextuel. `Win+D` montre le bureau, `Win+R` ouvre Exécuter, `Alt+Tab`
  change de fenêtre, `Alt+F4` ferme la fenêtre active, `Win+Tab` ouvre la vue
  des tâches et `Win+flèches` ancre une fenêtre.
- À l'écran de connexion, choisissez un compte et tapez le mot de passe
  facultatif. `Win+L` verrouille la session ; `Ctrl+Alt+Suppr` ouvre l'écran de
  sécurité.
- Dans le terminal, `wt -p powershell --new` ouvre un onglet PowerShell ;
  `powershell` bascule l'invite courante ; tapez `sh` ou `sh -c "..."` pour le
  shell POSIX. `help` liste les commandes cmd.
- Dans le navigateur, `Ctrl+L` focalise la barre d'adresse, `Ctrl+T` ouvre un
  onglet, `Ctrl+W` le ferme, `Ctrl+F` cherche dans la page et
  `Ctrl+Plus`/`Ctrl+Moins`/`Ctrl+0` règlent le zoom.
- Jeux : ouvrez WinCraft ou DOOM depuis les icônes du bureau ou le menu
  Démarrer ; DOOM et les autres jeux `.exe` passent par la couche de
  compatibilité Win32.
- Paquets : `winget list`, `winget install <nom>` dans cmd/PowerShell ;
  `apt list` et `apt install <nom>` dans le shell Unix.

## État du projet

**Bêta.** La version **0.1.781** est la version actuelle. Le système démarre,
exécute des programmes ELF64 et PE32+, fournit un bureau graphique avec un vrai
navigateur, des jeux, une base Unix/POSIX et un installeur disque. Il n'est pas
encore prêt à remplacer Windows ou Linux tous les jours. Les interfaces, le
stockage et la compatibilité peuvent changer avant la 1.0.

### Chantiers

| Chantier | État | Détails |
|---|---|---|
| Base Unix/POSIX | Fait, étendue | Shell POSIX, outils de base, `/proc`, `/sys`, utilisateurs et groupes, `cron`/`at`, `apt`, espace utilisateur ELF64. |
| Noyau et pilotes | Fait, actif | Noyau autonome C/C++/Rust/assembleur, ordonnanceur ring 3, VFS/tmpfs, réseau, stockage, entrée, son et framebuffer. |
| Bureau Windows 11 | Fait, finitions actives | Compositeur, menu Démarrer, barre des tâches, gestionnaire de fenêtres, Explorateur, Paramètres, thèmes, comptes et écran de sécurité. |
| Applications intégrées | Fait, actif | Bloc-notes, Paint, WordPad, Calculatrice, Gestionnaire des tâches, Photos, Lecteur multimédia, Outil Capture, Éditeur de registre, Terminal. |
| Navigateur | Actif | HTTPS/TLS, Gumbo/libcss/Duktape, images AVIF/WebP, onglets, favoris, téléchargements et restauration de session. Les applications web complexes restent limitées. |
| Compatibilité Win32 PE32+ | Actif, sous-ensemble | Chargeur PE, `WIN32.DLL`, chargement de DLL, threads et SEH ; le sous-ensemble d'API n'est pas l'API Windows complète. |
| Jeux | Fait, actif | WinCraft, DOOM, Tetris, Solitaire, Snake et jeux `.exe` libres. |
| Paquets | Fait | Format `.wcpkg` v1, `apt` et `winget`. |
| Installeur, mise à jour et récupération | Fait | Installation disque, partition persistante, paquet de mise à jour, fsck, image USB, installation automatique et console de récupération. |
| Matériel réel | Limité | QEMU est la cible testée ; la prise en charge du matériel réel reste étroite. |
| Version stable 1.0 | Pas commencé | Le projet est en bêta (0.1.x) ; aucune date n'est promise. |

### Limites

- **Matériel :** la cible testée est QEMU avec entrée PS/2, réseau e1000, son
  SB16 et framebuffer linéaire. La prise en charge du matériel réel reste
  étroite.
- **Graphismes :** le compositeur utilise le processeur et un framebuffer
  linéaire ; il n'y a ni accélération GPU ni pilote 3D.
- **Compatibilité Windows :** le chargeur PE32+ et `WIN32.DLL` couvrent le
  sous-ensemble d'API utilisé par les exemples, outils et jeux de ce dépôt. Ce
  n'est pas l'API Windows complète et cela ne lance pas n'importe quel logiciel
  Windows.
- **Navigateur :** le moteur charge de vrais sites HTTPS, exécute du JavaScript
  et applique la mise en page CSS, mais ce n'est ni Chromium ni Firefox et les
  applications web complexes peuvent échouer.
- **Stockage :** l'installeur écrit l'image du système et crée une partition de
  données persistante. Il n'y a pas d'éditeur de partitions libre. Un démarrage
  en direct garde les fichiers utilisateur en RAM.
- **PowerShell :** un sous-ensemble texte de cmdlets et de tubes, pas le modèle
  objet .NET.
- **Ressources Microsoft :** le nom Windows, les icônes et le fond d'écran sont
  des références visuelles dans un projet amateur non commercial. Leurs droits
  restent à Microsoft et à leurs auteurs. Voir
  [Crédits et licences](docs/CREDITS.md).

Si une fonction n'est pas listée ci-dessus, considérez qu'elle n'est pas encore
implémentée.

## Activité

![Activité des commits par mois](docs/activity-commits.svg)

![Langages dans l'arborescence source](docs/activity-languages.svg)

Ces graphiques sont générés depuis le dépôt lui-même avec
`python3 tools/ci/readme-stats.py` : les commits viennent de `git log`, et la
part des langages vient des fichiers source suivis (captures, documentation,
fournisseurs et ressources binaires exclus).

## Dépôts

| Dépôt | Rôle | Liens |
|---|---|---|
| [cameleonnbss/windclone](https://github.com/cameleonnbss/windclone) | Code source, noyau, espace utilisateur, applications, jeux, documentation, captures et workflows CI. | Branche `main` · [Versions](https://github.com/cameleonnbss/windclone/releases) · [Issues](https://github.com/cameleonnbss/windclone/issues) · [Actions](https://github.com/cameleonnbss/windclone/actions) |

Les composants tiers intégrés au dépôt vivent dans `vendor/` et `resources/` ;
ils sont listés avec leurs licences dans [docs/CREDITS.md](docs/CREDITS.md).

## Documentation

| Document | Contenu |
|---|---|
| [docs/CREDITS.md](docs/CREDITS.md) | Auteurs, code tiers, ressources et licences. |
| [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) | Architecture de WinCraft, génération du monde, rendu, fabrication et sauvegardes. |
| [docs/games/DOOM.md](docs/games/DOOM.md) | Moteur DOOM, WAD Freedoom, son, musique et contrôles. |
| [docs/browser/BROWSER.md](docs/browser/BROWSER.md) | Moteur du navigateur, chaîne HTML/CSS/JS, réseau et limites. |
| [docs/system/UNIX.md](docs/system/UNIX.md) | Base Unix/POSIX, shells, arborescence, `/proc`, `/sys` et outils. |
| [docs/system/WIN32.md](docs/system/WIN32.md) | Chargeur PE32+ et couche de compatibilité Win32. |
| [docs/packages/WCPKG.md](docs/packages/WCPKG.md) | Format `.wcpkg`, `apt` et `winget`. |

## Contribuer

Les contributions sont bienvenues, en particulier les rapports de bug avec un
chemin de reproduction et les petits correctifs ciblés. Lisez
[docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md) avant de commencer.

- Gardez le noyau autonome : pas de libc, pas de SSE dans le code noyau.
- Ajoutez ou mettez à jour un test pour tout comportement qui peut régresser.
- Lancez les tests ci-dessus avant d'ouvrir une pull request.
- N'ajoutez pas de binaires Microsoft ni de code propriétaire copié.
- Gardez les ressources tierces et leurs notices explicites.

## Crédits et licence

Le code original de WindClone est sous licence [MIT](LICENSE). Les composants,
ressources, polices, icônes, logiciels libres tiers et leurs licences sont
listés dans [docs/CREDITS.md](docs/CREDITS.md) et
[CONTRIBUTORS.md](CONTRIBUTORS.md). Le bootloader Limine garde sa propre
licence.

WindClone n'est ni affilié à Microsoft, ni approuvé ni soutenu par Microsoft.
