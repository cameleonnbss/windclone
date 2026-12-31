<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/banner-light.svg">
  <img src="docs/banner-light.svg" alt="WindClone — Unix/POSIX à l'intérieur. Windows 11 à l'extérieur." width="1280">
</picture>

**Unix/POSIX à l'intérieur. Windows 11 à l'extérieur.**

[![Compilation](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![ISO / Distro](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml)
[![Jeux](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml)
[![Publication](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0b2545&color=0078d4)](https://github.com/cameleonnbss/windclone/releases)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-0078d4?style=flat-square&labelColor=0b2545)](LICENSE)

[![C / C++ / Rust / assembleur](https://img.shields.io/badge/C%20%2F%20C%2B%2B%20%2F%20Rust%20%2F%20asm-noyau%20%26%20applis-0078d4?style=flat-square&labelColor=0b2545)](src)
[![HTML/CSS/JS](https://img.shields.io/badge/HTML%20%2F%20CSS%20%2F%20JS-moteur%20du%20navigateur-0078d4?style=flat-square&labelColor=0b2545)](docs/browser/BROWSER.md)
[![Java / Python / MicroPython](https://img.shields.io/badge/Java%20%C2%B7%20Python%20%C2%B7%20MicroPython-runtimes%20%26%20outils-0078d4?style=flat-square&labelColor=0b2545)](src/user)

[English](README.md) · **Français**

</div>

<!-- readme:version:start -->
**Bêta 0.1.842** · build du 31 décembre 2026 · [Télécharger la dernière ISO](https://github.com/cameleonnbss/windclone/releases/latest)
<!-- readme:version:end -->

WindClone est un système d'exploitation x86_64 qui démarre depuis une seule ISO
hybride BIOS/UEFI vers un bureau de style Windows 11. Il exécute ses propres
programmes ELF64 et de vrais programmes Windows PE32+ `.exe`. Le bureau, les
outils Unix/POSIX en dessous, le navigateur, les jeux et les pilotes sont écrits
pour ce dépôt. Aucun code source Microsoft n'est inclus.

C'est une bêta avancée : le bureau s'utilise à la souris, le navigateur charge
de vrais sites HTTPS, WinCraft et DOOM tournent en jeu, et la dernière ISO est
publiée dans les Releases. Ce n'est pas encore un remplaçant quotidien de
Windows ou Linux.

## Ce qui fonctionne

| Domaine | État dans la 0.1.809 |
|---|---|
| **Bureau Windows 11** | Bureau piloté à la souris, menu Démarrer, barre des tâches, ancrage des fenêtres, vue des tâches, bureaux virtuels, Explorateur, Paramètres, menus contextuels, Propriétés des fichiers, Corbeille, thèmes clair et sombre. |
| **Base Unix/POSIX** | `/proc`, `/sys`, `sh` POSIX, outils de base (`ls`, `grep`, `sed`, `awk`, `tar`, `vi`, `df`, `du` et d'autres), utilisateurs et groupes, `cron`/`at`, `apt` avec les paquets `.wcpkg`, espace utilisateur ELF64. |
| **Navigateur** | HTTPS avec BearSSL, Gumbo HTML5, libcss, JavaScript Duktape, onglets, favoris, téléchargements, recherche, zoom, restauration de session, images AVIF/WebP. GitHub et Wikipédia se chargent en HTTPS. |
| **Windows `.exe`** | Chargeur PE32+ en ring 3 et `WIN32.DLL` (`kernel32`, `user32`, `gdi32`), chargement de DLL, threads, SEH. Exécute des programmes Windows libres comme TinyNotebook, TinyCalc, Shiyin et des jeux freeware. |
| **Jeux** | WinCraft (monde voxel infini par graine, arbres, eau, mobs, fabrication, sauvegardes), DOOM (doomgeneric avec Freedoom, menus à la souris, sauvegarde rapide F6/F9), Tetris, Solitaire, Snake. |
| **Terminal** | cmd/batch, un sous-ensemble PowerShell et `sh` POSIX, dans des onglets avec profils. |
| **Paquets** | Format `.wcpkg` v1, `apt` côté Unix, `winget` côté Windows. |
| **Installeur et mise à jour** | Installeur disque avec partition de données persistante, image USB, paquet de mise à jour, réparation `wc-fsck.py`, console de récupération, mode sans échec. |

## Captures

Captures réelles dans QEMU sur la version **0.1.809**, en 1024×768, avec de
vrais événements souris et clavier PS/2. Le script est
[`tools/shots/readme-shots.py`](tools/shots/readme-shots.py) ; chaque fichier
est décrit dans [docs/screenshots/README.md](docs/screenshots/README.md).

<!-- readme:captures:start -->
<table>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/desktop-0.1.842.png" alt="Bureau WindClone" width="100%"><br><b>Bureau</b> — fond de style Windows 11, icônes et barre des tâches.</td>
<td width="50%" valign="top"><img src="docs/screenshots/start-menu-0.1.842.png" alt="Menu Démarrer" width="100%"><br><b>Menu Démarrer</b> — applications épinglées, recherche et alimentation.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/explorer-0.1.842.png" alt="Explorateur de fichiers" width="100%"><br><b>Explorateur</b> — volet de navigation, ruban, barre d'adresse et fichiers.</td>
<td width="50%" valign="top"><img src="docs/screenshots/browser-github-0.1.842.png" alt="Navigateur sur GitHub" width="100%"><br><b>Navigateur</b> — <code>github.com/cameleonnbss/windclone</code> en HTTPS.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/browser-wikipedia-0.1.842.png" alt="Navigateur sur Wikipédia" width="100%"><br><b>Navigateur</b> — l'article Windows 11 de Wikipédia en français.</td>
<td width="50%" valign="top"><img src="docs/screenshots/wincraft-0.1.842.png" alt="WinCraft" width="100%"><br><b>WinCraft</b> — monde de survie avec arbres, eau, un mob et la barre rapide.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/doom-0.1.842.png" alt="DOOM" width="100%"><br><b>DOOM</b> — E1M1 avec le WAD Freedoom, pistolet et barre d'état.</td>
<td width="50%" valign="top"><img src="docs/screenshots/win32-exe-0.1.842.png" alt="TinyNotebook.exe" width="100%"><br><b>Windows <code>.exe</code></b> — TinyNotebook, une vraie fenêtre Win32, lancée depuis le terminal.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/unix-terminal-0.1.842.png" alt="Shell Unix" width="100%"><br><b>Terminal Unix</b> — <code>sh</code> POSIX : <code>uname</code>, <code>/etc/os-release</code>, racine, <code>id</code> et <code>df -h</code>.</td>
<td width="50%%" valign="top"></td>
</tr>
</table>
<!-- readme:captures:end -->

## État de la bêta

| Prêt maintenant | Encore limité |
|---|---|
| Bureau de style Windows 11 avec vraie souris, Démarrer, barre des tâches, Explorateur et Paramètres. | Matériel réel : QEMU avec entrée PS/2, réseau e1000, son SB16 et framebuffer linéaire est la cible testée. |
| Base Unix/POSIX : shell, outils de base, `/proc`, `/sys`, comptes, paquets, programmes ELF64. | Les graphismes utilisent le processeur et un framebuffer linéaire ; ni accélération GPU ni pilote 3D. |
| Navigateur qui charge de vrais sites HTTPS, exécute du JavaScript et applique le CSS. | Le navigateur n'est ni Chromium ni Firefox ; les applications web complexes peuvent échouer. |
| WinCraft, DOOM et d'autres jeux dans QEMU. | La compatibilité Windows couvre le sous-ensemble d'API Win32 utilisé par les programmes du dépôt ; elle ne lance pas n'importe quel logiciel Windows. |
| De vrais programmes Windows `.exe` via le chargeur PE32+ et `WIN32.DLL`. | PowerShell est un sous-ensemble texte de cmdlets et de tubes, pas le modèle objet .NET. |
| ISO hybride BIOS/UEFI, installeur, disque persistant, paquet de mise à jour et récupération. | Pas d'éditeur de partitions général ; un démarrage en direct garde les fichiers en RAM. |
| Dernière ISO publiée : [v0.1.807](https://github.com/cameleonnbss/windclone/releases/latest). | La version 1.0 n'est pas planifiée. Les interfaces et la compatibilité peuvent encore changer. |

## Lancer

Téléchargez la dernière ISO dans [Releases](https://github.com/cameleonnbss/windclone/releases/latest)
et démarrez-la dans QEMU :

```bash
qemu-system-x86_64 -cdrom windclone-0.1.807.iso -boot d -m 1536
```

Utilisez `-m 1536` (ou plus) pour les grosses pages du navigateur. Le compte
local par défaut est `user` ; l'ISO en direct garde les fichiers en RAM tant
qu'aucun disque de données n'est branché. `make run` lance la construction
locale avec `-m 512`.

Pour installer le système sur un disque, voir
[docs/system/ISO.md](docs/system/ISO.md) : installeur, installation
automatique, image USB et console de récupération.

## Compiler depuis les sources

Linux ou WSL avec `gcc`, `g++`, `make`, `nasm`, `rustc` (avec la cible
`x86_64-unknown-none`), `xorriso`, `mingw-w64` et `qemu-system-x86`.
Sous Ubuntu 24.04 :

```bash
sudo apt-get install -y build-essential nasm rustc xorriso qemu-system-x86 ovmf \
  gcc-mingw-w64-x86-64-win32 binutils-mingw-w64-x86-64 python3-pil curl
rustup target add x86_64-unknown-none

git clone https://github.com/cameleonnbss/windclone.git
cd windclone
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

La compilation produit `windclone-0.1.809.iso` et garde `windclone.iso` comme
lien symbolique. `make verify-iso` vérifie l'ISO et ses chemins de démarrage
BIOS et UEFI.

Pour écrire l'ISO sur une clé USB (**cela efface le périphérique cible**) :

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

## Tests

```bash
# Tests hôte : cœur C++, module Rust, runtime Python, exemples DLL Win32
make test-cxx test-rust test-python test-pe

# Audit des icônes
python3 tools/ci/check-icons.py

# Vérifications ISO et démarrage BIOS/UEFI
make verify-iso

# Harnais QEMU pilotés avec de vrais événements PS/2
python3 tools/tests/wincraft-test.py windclone.iso
python3 tools/tests/doom-test.py windclone.iso
python3 tools/tests/gui-test.py windclone.iso
```

La CI exécute ces suites dans `.github/workflows/build.yml`,
`.github/workflows/distro.yml` et `.github/workflows/jeux.yml`.

## Mettre à jour le README

```bash
make readme-captures
```

Cette cible construit `windclone.iso` si besoin, prend les neuf captures dans
QEMU (sessions `a` à `e` de `tools/shots/readme-shots.py`), puis lance
`tools/ci/update-readme.py` :

- lit `WC_VERSION` dans `src/kernel/include/version.h` ;
- écrit la version et la date de build dans `README.md` et `README.fr.md` ;
- reconstruit les tableaux de captures et `docs/screenshots/README.md`, et
  supprime les captures README de la version précédente ;
- régénère les bannières, l'image de partage et les graphiques d'activité.

Les nouveaux fichiers s'appellent `<capture>-<version>.png`. Pour rafraîchir
seulement l'identité visuelle ou les graphiques, lancer
`python3 tools/ci/readme-assets.py` ou `python3 tools/ci/readme-stats.py`. La
procédure est aussi notée dans [docs/dev/COORDINATION.md](docs/dev/COORDINATION.md).

## Documentation

| Document | Contenu |
|---|---|
| [docs/CREDITS.md](docs/CREDITS.md) | Auteurs, code tiers, ressources, polices et licences. |
| [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) | Génération du monde, rendu, fabrication, mobs et sauvegardes de WinCraft. |
| [docs/games/DOOM.md](docs/games/DOOM.md) | Moteur DOOM, WAD Freedoom, son et contrôles. |
| [docs/browser/BROWSER.md](docs/browser/BROWSER.md) | Moteur du navigateur, chaîne HTML/CSS/JS, réseau et limites. |
| [docs/system/UNIX.md](docs/system/UNIX.md) | Base Unix/POSIX, shells, arborescence, `/proc`, `/sys` et outils. |
| [docs/system/WIN32.md](docs/system/WIN32.md) | Chargeur PE32+ et couche de compatibilité Win32. |
| [docs/system/ISO.md](docs/system/ISO.md) | Structure de l'ISO, installeur, mise à jour, récupération et image USB. |
| [docs/packages/WCPKG.md](docs/packages/WCPKG.md) | Format `.wcpkg`, `apt` et `winget`. |
| [docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md) | Comment contribuer et lancer les tests. |

## Activité

![Activité des commits par mois](docs/activity-commits.svg)

![Langages dans l'arborescence source](docs/activity-languages.svg)

Générés depuis le dépôt avec `python3 tools/ci/readme-stats.py`.

## Crédits et licence

Le code original de WindClone est sous licence [MIT](LICENSE). Les composants,
ressources, polices et licences tiers sont listés dans
[docs/CREDITS.md](docs/CREDITS.md) et [CONTRIBUTORS.md](CONTRIBUTORS.md).
Le logo, le nom Windows, les icônes et le fond d'écran de Windows 11 sont des
références visuelles ou des marques de Microsoft ; WindClone n'est ni affilié
à Microsoft, ni approuvé ni soutenu par Microsoft.

Le README utilise Crimson Text et Selawik (toutes deux sous SIL OFL 1.1), depuis
`resources/fonts/`.
