<div align="center">

<img src="docs/screenshots/desktop.png" width="760" alt="Bureau WindClone avec le fond Bloom, les icônes Windows et la barre des tâches">

# WindClone

**Un système d'exploitation de bureau inspiré de Windows 11 pour x86_64, écrit de zéro en C et en assembleur.**

[![Statut : bêta](https://img.shields.io/badge/statut-b%C3%AAta%20%C2%B7%200.1.422-b91c1c?style=flat-square&labelColor=0d1117)](#état-du-projet)
[![Compilation](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![Version publiée](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/releases)
[![Dernier commit](https://img.shields.io/github/last-commit/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/commits/main)
[![Étoiles](https://img.shields.io/github/stars/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=c9a227)](https://github.com/cameleonnbss/windclone/stargazers)

[![C](https://img.shields.io/badge/C-noyau%20%26%20espace%20utilisateur-b91c1c?style=flat-square&labelColor=0d1117)](#organisation-du-dépôt)
[![Assembleur](https://img.shields.io/badge/x86__64-assembleur-b91c1c?style=flat-square&labelColor=0d1117)](#organisation-du-dépôt)
[![Duktape 2.7.0](https://img.shields.io/badge/JavaScript-Duktape%202.7.0-b91c1c?style=flat-square&labelColor=0d1117)](#ce-qui-fonctionne)
[![Python](https://img.shields.io/badge/outils-Python-c9a227?style=flat-square&labelColor=0d1117)](#tests)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-0d1117?style=flat-square&labelColor=b91c1c)](LICENSE)

[English](README.md) · **Français**

</div>

---

WindClone est un système d'exploitation amateur pour ordinateurs x86_64. Il est
écrit de zéro en C et en assembleur, et démarre depuis une seule ISO hybride
BIOS/UEFI vers un bureau inspiré de Windows 11. Le noyau, le gestionnaire de
fenêtres, la couche de fichiers, la pile réseau et les applications sont les
nôtres. Aucun code source Microsoft n'est inclus.

Le projet est en **bêta**. La version **0.1.422** est la version bêta actuelle.
Elle permet d'explorer le bureau, les applications et le vrai navigateur, mais
ce n'est pas encore un système utilisable tous les jours. Le projet reste en
**BÊTA** jusqu'à la première version stable 1.0.

> [!NOTE]
> L'ISO démarre en direct et garde les fichiers utilisateur en RAM. Le compte
> local par défaut est `user`. Les captures de ce README ont été prises depuis
> l'ISO 0.1.422 dans QEMU.

## Nouveautés de la 0.1.422

- **Un vrai navigateur.** WindClone charge de vraies pages HTTPS avec des
  certificats vérifiés (les autorités racines sont embarquées dans l'image) et
  décode gzip/deflate. Son moteur JavaScript est **Duktape 2.7.0**, avec un pont
  DOM et des API web modernes : `Promise`, `fetch`, `async`/`await`, `Map`,
  `Set`, `URL` et les modules ES. Les cookies et les formulaires HTML
  fonctionnent, y compris la connexion persistante. Le navigateur a des onglets.
- **De vraies pages web.** La **page d'accueil YouTube** s'affiche pour de vrai
  dans le navigateur WindClone, avec sa grille de vidéos (vignettes, titres,
  chaînes et liens cliquables). **github.com** s'affiche aussi en HTTPS, avec un
  certificat vérifié.
- **Bureau Windows.** Vraies icônes Windows, Aero Snap, Alt+Tab, menus
  contextuels, recherche du menu Démarrer, glisser-déposer, copier/couper/coller
  de fichiers, Paramètres, modes de l'Explorateur, Bloc-notes, Paint,
  Calculatrice, Météo, Magnétophone, lecteur vidéo, Corbeille et PowerShell.

## Captures

| | |
|---|---|
| ![Écran de session verrouillée avec les boutons AZERTY et QWERTY et un mot de passe facultatif](docs/screenshots/login.png) | ![Bureau avec le fond Bloom, les icônes Windows et la barre des tâches](docs/screenshots/desktop.png) |
| **Connexion** — AZERTY/QWERTY et mot de passe facultatif. | **Bureau** — fond Bloom, vraies icônes Windows et barre des tâches. |
| ![Fond d'écran bleu Bloom par défaut](docs/screenshots/wallpaper.png) | ![Explorateur avec volet latéral, barre d'adresse et liste de fichiers](docs/screenshots/explorer.png) |
| **Fond d'écran** — l'image par défaut. | **Explorateur** — volet, barre d'adresse, liste et modes. |
| ![Menu Démarrer avec les applications épinglées et la recherche](docs/screenshots/start-menu.png) | ![Paramètres avec le fond, la couleur d'accentuation et les animations](docs/screenshots/settings.png) |
| **Menu Démarrer** — applications épinglées, recherche et alimentation. | **Paramètres** — options appliquées en direct. |
| ![Bloc-notes avec un document texte](docs/screenshots/notepad.png) | ![Paint avec une zone de dessin](docs/screenshots/paint.png) |
| **Bloc-notes** — ouvrir et enregistrer des fichiers texte. | **Paint** — zone de dessin et outils. |
| ![Navigateur affichant github.com en HTTPS avec un certificat vérifié](docs/screenshots/github.png) | ![Navigateur affichant la page d'accueil YouTube et sa grille de vidéos](docs/screenshots/youtube.png) |
| **Navigateur** — github.com en HTTPS, certificat vérifié. | **Navigateur** — accueil YouTube et grille de vidéos. |
| ![Lecteur vidéo décodant un vrai flux DASH YouTube](docs/screenshots/youtube-play.png) | |
| **Lecteur vidéo** — vrai flux DASH YouTube (vidéo H.264 et audio AAC séparé). | |

Toutes les captures viennent de l'ISO 0.1.422 lancée dans QEMU, pilotée avec de
vrais événements souris et clavier PS/2. Ce ne sont pas des maquettes. Le compte
local affiché est `user`.

## Ce qui fonctionne

| Domaine | État dans la bêta |
|---|---|
| Démarrage | ISO hybride BIOS et UEFI construite avec Limine. Testée dans QEMU en BIOS et avec OVMF. |
| Bureau | Framebuffer composé, fond Bloom, vraies icônes Windows, barre des tâches, zone de notification, fenêtres arrondies, ombres et panneaux translucides. |
| Fenêtres | Ouvrir, fermer, réduire, agrandir, redimensionner, déplacer, focaliser, Alt+Tab, menus contextuels, ancrage Aero Snap à la souris ou avec `Win+flèches`. |
| Menu Démarrer | Applications épinglées, recherche immédiate, lancement avec Entrée, liste complète de `/bin` et menu d'alimentation. |
| Explorateur | Naviguer, créer un dossier, copier, couper, coller, renommer, supprimer, ouvrir des fichiers, copie récursive des dossiers, glisser-déposer vers un dossier ou la Corbeille, vraie Corbeille, modes de l'Explorateur, menu contextuel et barre d'adresse modifiable de style Windows. |
| Paramètres | Fond d'écran, couleur d'accentuation et animations, avec aperçu en direct. |
| Panneaux | Réglages rapides, centre de notifications, calendrier et menu d'alimentation. |
| Fichiers | Archive de démarrage en lecture seule et espace inscriptible en RAM. Les fichiers sont partagés entre les processus. |
| Processus | Vrais processus en ring 3, `spawn`, `wait`, `kill`, ordonnancement et récupération des codes de sortie. |
| Ligne de commande | Commandes de type `cmd`, redirections, tubes et fichiers `.bat`. Le mode PowerShell couvre `Get-ChildItem`, `Get-Process`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Get-Content`, `Write-Output` et les tubes de texte. |
| Navigateur | Vrais téléchargements HTTP et HTTPS, autorités racines embarquées avec vérification des certificats, décodage gzip/deflate, JavaScript Duktape 2.7.0 avec DOM et API modernes (`Promise`, `fetch`, `async`, `Map`, `Set`, `URL`, modules ES), `createElementNS` et attributs SVG, cookies, formulaires avec connexion persistante, onglets, historique, barre d'URL modifiable et précédent/suivant/actualiser. |
| YouTube | La page d'accueil affiche sa grille de vidéos (vignettes, titres, chaînes, liens cliquables). Les vrais flux DASH sont résolus via InnerTube ; le lecteur vidéo décode la vidéo fMP4/H.264 et l'audio AAC séparé. |
| Réseau | Carte e1000, ARP, ICMP, DHCP, DNS, TCP et TLS 1.2 pour le navigateur et les commandes du terminal. |

### Applications Windows intégrées

| Application | Rôle |
|---|---|
| **Explorateur** | Parcourir les fichiers, copier/couper/coller, renommer, supprimer, glisser-déposer, Corbeille, barre d'adresse et modes. |
| **Bloc-notes** | Ouvrir et enregistrer toute extension, dialogue « Enregistrer sous », confirmation d'écrasement et encodages UTF-8 / UTF-16LE / ANSI. |
| **Paint** | Zone de dessin avec formes, remplissage, outils de couleur et ouverture/enregistrement d'images. |
| **Calculatrice** | Calculatrice standard et clavier avec mémoire. |
| **Météo** | Panneau météo alimenté par la pile réseau. |
| **Magnétophone** | Enregistrement audio via la carte son SB16 émulée. |
| **Lecteur vidéo** | Lecture de flux MP4/MJPEG/H.264 avec commandes à l'écran. |
| **Corbeille** | Vraie corbeille avec restauration et vidage. |
| **PowerShell** | Mode PowerShell dans le terminal avec cmdlets et tubes de texte. |
| **Paramètres** | Fond d'écran, couleur d'accentuation et animations. |

Tout ce qui précède repose sur le gestionnaire de mémoire, les tables de
pages, le contrôleur d'interruptions, l'ordonnanceur et la frontière des
appels système du noyau. Il n'y a ni noyau Linux ni sous-système Windows
derrière.

## Limites

WindClone dit clairement ce qu'il ne fait pas encore :

- **Pas d'installeur ni de disque persistant.** L'ISO démarre en direct et
  garde les fichiers utilisateur en RAM. Un redémarrage repart d'un système
  propre, compte et mot de passe compris. Enregistrez les fichiers importants en
  dehors de la machine. Le stockage persistant est le prochain chantier.
- **Pas d'accélération GPU.** Le compositeur dessine dans un framebuffer
  linéaire avec le processeur. Le résultat est fluide dans QEMU en 1024×768,
  mais ce n'est pas une pile 3D.
- **Matériel limité.** La cible testée est QEMU avec entrée PS/2, carte e1000 et
  framebuffer linéaire. La prise en charge du matériel réel reste étroite.
- **Le navigateur n'est pas Chromium.** Il a une vraie pile TLS, un vrai moteur
  JavaScript et un DOM, et il affiche de vrais sites comme github.com et la page
  d'accueil YouTube. Les applications web complexes, la mise en page CSS
  complète et toutes les API web modernes restent hors de portée.
- **PowerShell partiel.** Les cmdlets courantes et les tubes de texte sont
  disponibles ; le modèle objet .NET, les modules et les vrais objets ne le sont
  pas. La sortie des cmdlets est du texte, ligne par ligne.
- **Pas de couche de compatibilité Windows.** Les fichiers `.exe` Windows ne
  s'exécutent pas. WindClone a son propre espace utilisateur ELF64.
- **Pas de code Microsoft.** Le nom Windows, les icônes et le fond d'écran sont
  utilisés comme références visuelles dans un projet amateur non commercial.
  Leurs droits restent à Microsoft et aux auteurs d'origine. Voir
  [Ressources tierces](#ressources-tierces).

Si une fonction n'apparaît pas ci-dessus, considérez qu'elle n'est pas encore
implémentée.

## Compilation

### Prérequis

- Linux ou WSL. La compilation est testée sur Ubuntu 24.04.
- `gcc`, `make`, `nasm`, `xorriso` et `curl`.
- `qemu-system-x86` et OVMF pour les tests locaux.
- Python 3 pour les outils d'images et de test facultatifs.

Sous Ubuntu :

```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm xorriso qemu-system-x86 ovmf curl
```

### Construire l'ISO

```bash
git clone https://github.com/cameleonnbss/windclone.git
cd windclone
./tools/fetch-limine.sh
make -j"$(nproc)"
```

Le résultat est `windclone.iso`, une image hybride qui démarre depuis un CD ou
une clé USB sur les machines BIOS et UEFI.

### Lancer dans QEMU

```bash
make run
```

Ou lancer QEMU directement :

```bash
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512
```

Pour l'UEFI, attachez les fichiers de firmware OVMF :

```bash
cp /usr/share/OVMF/OVMF_VARS_4M.fd /tmp/windclone-vars.fd
qemu-system-x86_64 -cdrom windclone.iso -m 512 \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=/tmp/windclone-vars.fd
```

### Écrire l'ISO sur une clé USB

> Cette commande efface le périphérique cible. Vérifiez deux fois son nom.

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

## Utilisation

- Cliquez sur une icône ou un bouton de la barre des tâches pour ouvrir ou
  focaliser une fenêtre.
- Double-cliquez sur un dossier ou un fichier dans l'Explorateur pour l'ouvrir.
- Cliquez avec le bouton droit sur le bureau ou un fichier pour le menu
  contextuel.
- À l'écran de connexion, choisissez AZERTY ou QWERTY d'un clic ou avec Tab.
  Le mot de passe est facultatif. `Win+L` verrouille à nouveau la session.
- Utilisez le bouton Démarrer, ou la touche Windows, pour ouvrir le menu et
  lancer une recherche.
- `Win+R` ouvre Exécuter. `Win+D` affiche le bureau. `Alt+Tab` change de fenêtre.
- `Alt+F4` ferme la fenêtre active. `Win+flèches` l'ancre, ou glissez une
  fenêtre sur un bord de l'écran pour Aero Snap.
- Dans l'Explorateur, glissez un fichier ou un dossier sur un dossier pour le
  déplacer, ou sur l'icône Corbeille du bureau. « Supprimer » passe aussi par la
  Corbeille.
- Dans le navigateur, `Ctrl+L` focus la barre d'adresse, `Ctrl+T` ouvre un
  onglet et `Ctrl+W` le ferme.
- Tapez `help` dans le terminal pour lister les commandes.

## Tests

Le dépôt contient une suite de tests unique, utilisée en local et par la CI :

```bash
./tools/local-test.sh
```

Elle compile le noyau, le démarre en BIOS et en UEFI, puis pilote le
gestionnaire de fenêtres, l'Explorateur, le menu Démarrer, les fichiers, le
réseau, le navigateur et les programmes avec de vrais événements PS/2. La suite
bureau inclut `login`, `explorer2` (copie récursive, barre d'adresse et
glisser-déposer), `browser`, `browserjs`, `githubshot`, `youtubeshot`, `tls`,
`editing` et les scénarios cmd/bat. Le test lit le journal série du noyau : un
succès décrit un comportement, pas seulement des pixels.

## État du projet

**Bêta.** La version **0.1.422** est une version bêta. Le système démarre,
exécute des programmes et fournit un bureau utilisable avec un vrai navigateur,
mais il n'est pas prêt pour la production ni pour remplacer Windows. La
première version stable sera la 1.0. D'ici là, les interfaces, le stockage et la
compatibilité peuvent changer.

Jalons bêta récents :

- **0.1.422** — vrais flux DASH YouTube (vidéo fMP4 et audio AAC séparés) et
  API DOM SVG (`createElementNS`, attributs SVG).
- **0.1.421** — modules ES, scripts plus grands, sécurité UTF-8 et repli sur la
  grille intégrée YouTube.
- **0.1.42x** — autorités racines supplémentaires, budgets de script et de page
  plus grands, mesure des performances du navigateur.
- **0.1.42x** — décodage gzip/deflate, pages plus grandes, scripts
  intersites et API JavaScript modernes.
- **0.1.42x** — exécution JavaScript avec Duktape et le pont DOM.
- **0.1.42x** — formulaires, pot à cookies et persistance de session.

Travaux prévus, dans l'ordre approximatif :

1. Stockage inscriptible persistant et installeur.
2. Meilleure prise en charge matérielle : stockage, entrée, affichage et
   davantage de cartes réseau.
3. Moteur de navigateur plus complet, avec une mise en page HTML/CSS plus
   large.
4. Cmdlets PowerShell et tubes d'objets plus complets.
5. Plus d'applications et finitions du bureau.
6. Une version 1.0 stable avec mise à jour et récupération documentées.

Cette feuille de route donne une direction, pas des dates.

## Organisation du dépôt

| Chemin | Contenu |
|---|---|
| `src/kernel/` | Noyau, mémoire, interruptions, ordonnanceur, VFS, graphismes, gestionnaire de fenêtres, terminal et réseau. |
| `src/user/` | Programmes en ring 3 : outils du terminal, éditeur, navigateur, calculatrice et port Duktape. |
| `vendor/duktape/` | Moteur JavaScript Duktape 2.7.0 embarqué. |
| `rootfs/` | Fichiers emballés dans l'initrd : documents, exemples et configuration. |
| `tools/` | Scripts de compilation, d'assets, de QEMU et de test. |
| `docs/` | Captures, fond d'écran, feuille de route et notes de contribution. |
| `limine/` | Binaires du bootloader récupérés par `tools/fetch-limine.sh`. |

## Contribuer

Les contributions sont bienvenues, en particulier les rapports de bug avec un
chemin de reproduction et les petits correctifs ciblés. Lisez
[docs/CONTRIBUTING.md](docs/CONTRIBUTING.md) avant de commencer.

- Gardez le noyau autonome : pas de libc, pas de SSE dans le code noyau.
- Ajoutez ou mettez à jour un test pour tout comportement qui peut régresser.
- Lancez `./tools/local-test.sh` avant une pull request.
- N'ajoutez pas de binaires Microsoft ni de code propriétaire copié.
- Gardez les ressources tierces et leurs notices explicites.

## Ressources tierces

Le noyau et le code original du projet sont sous licence MIT. Les icônes
Windows, l'illustration du fond d'écran et le nom Windows restent la propriété
de Microsoft et de leurs auteurs respectifs. Ils sont inclus comme références
visuelles pour ce projet amateur non commercial et ne sont pas couverts par la
licence MIT. La source et les attributions figurent dans
`assets/icons/NOTICE.md` et dans les notes de version.

Le bootloader Limine est récupéré depuis son projet d'origine et conserve sa
propre licence. Duktape est inclus sous sa licence MIT dans `vendor/duktape/`.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone n'est ni affilié à Microsoft, ni approuvé, ni soutenu par Microsoft.
