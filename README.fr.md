# WindClone

[![Bêta](https://img.shields.io/badge/statut-b%C3%AAta-orange)](#état-du-projet)
[![Compilation](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-blue.svg)](LICENSE)

**English:** [README.md](README.md)

WindClone est un système d'exploitation amateur pour ordinateurs x86_64. Il est
écrit de zéro en C et en assembleur, et démarre depuis une seule ISO hybride
BIOS/UEFI vers un bureau inspiré de Windows 11. Le noyau, le gestionnaire de
fenêtres, la couche de fichiers et les applications sont les nôtres. Aucun code
source Microsoft n'est inclus.

Le projet est en **bêta**. Il permet d'explorer le terminal, l'explorateur, les
paramètres et les programmes intégrés, mais ce n'est pas encore un système
utilisable tous les jours. La version 0.1.182 est publiée ; le projet reste en
**BÊTA** jusqu'à la première version stable 1.0.

## Captures

| | |
|---|---|
| ![Écran de connexion avec les boutons AZERTY et QWERTY et un mot de passe facultatif](docs/screenshots/login.png) | ![Bureau avec le fond Bloom, les icônes et la barre des tâches](docs/screenshots/desktop.png) |
| **Connexion** — AZERTY/QWERTY et mot de passe facultatif. | **Bureau** — fond Bloom, icônes, barre des tâches et fenêtres. |
| ![Bureau avec le fond bleu, les icônes et la barre des tâches](docs/screenshots/desktop.png) | ![Fond d'écran bleu par défaut](docs/screenshots/wallpaper.png) |
| **Bureau** — fond, icônes, barre des tâches et fenêtres. | **Fond d'écran** — l'image par défaut, redimensionnée sans déformation. |
| ![Explorateur avec volet latéral, barre d'adresse et liste de fichiers](docs/screenshots/explorer.png) | ![Opérations fichiers : nouveau dossier, copier, coller, renommer](docs/screenshots/fileops.png) |
| **Explorateur** — volet latéral, barre d'adresse et vrais fichiers. | **Opérations fichiers** — création, copie, collage et renommage. |
| ![Navigateur intégré affichant une page HTML locale](docs/screenshots/browser.png) | ![Navigateur intégré affichant YouTube](docs/screenshots/wc-youtube.png) |
| **Navigateur** — HTTP/HTTPS, barre d'URL, précédent/suivant/actualiser et un sous-ensemble HTML/CSS. | **Navigateur** — page YouTube chargée en HTTPS avec lecteur vidéo. |
| ![Navigateur intégré affichant GitHub](docs/screenshots/wc-github.png) | ![vidplay lisant un flux BMP cyclique](docs/screenshots/wc-vidplay.png) |
| **Navigateur** — page GitHub chargée en HTTPS. | **vidplay** — images BMP cycliques téléchargées en HTTP et affichées. |
| ![Menu Démarrer avec les applications épinglées et la recherche](docs/screenshots/start-menu.png) | ![Paramètres avec le fond, la couleur d'accentuation et les animations](docs/screenshots/settings.png) |
| **Menu Démarrer** — applications épinglées, recherche et alimentation. | **Paramètres** — six pages et options appliquées en direct. |
| ![Centre de notifications et calendrier](docs/screenshots/notifications.png) | ![Réglages rapides avec interrupteurs, luminosité et volume](docs/screenshots/quick-settings.png) |
| **Notifications** — centre de notifications et calendrier. | **Réglages rapides** — interrupteurs, luminosité et volume. |
| ![Menu d'alimentation avec arrêter et redémarrer](docs/screenshots/power-menu.png) | |

## Captures (Redmi, portrait 9:16)

| | |
|---|---|
| ![Bureau en portrait téléphone](docs/screenshots/redmi-desktop.png) | ![Menu Démarrer en portrait téléphone](docs/screenshots/redmi-start.png) |
| **Bureau** — fond Bloom, icônes, barre des tâches. | **Menu Démarrer** — applications et recherche. |
| ![Explorateur en portrait téléphone](docs/screenshots/redmi-explorer.png) | ![Paramètres en portrait téléphone](docs/screenshots/redmi-settings.png) |
| **Explorateur** — volet, barre d'adresse et liste. | **Paramètres** — fond, accent et animations. |
| ![Terminal / PowerShell en portrait téléphone](docs/screenshots/redmi-terminal.png) | ![Navigateur affichant YouTube en portrait téléphone](docs/screenshots/redmi-browser.png) |
| **Terminal** — mode PowerShell et cmdlets. | **Navigateur** — page YouTube avec lecteur et titre. |
| ![GitHub en portrait téléphone](docs/screenshots/redmi/github.png) | ![vidplay lisant une vraie vidéo en portrait téléphone](docs/screenshots/redmi/vidplay.png) |
| **Navigateur** — page GitHub en HTTPS. | **vidplay** — vraie vidéo MP4 décodée et affichée. |
| ![Opérations fichiers en portrait téléphone](docs/screenshots/redmi/fileops.png) | ![Paramètres en portrait téléphone](docs/screenshots/redmi/settings.png) |
| **Fichiers** — copier, coller, renommer. | **Paramètres** — fond, accent, animations. |
| **Alimentation** — arrêter et redémarrer. | |

Les captures sont prises par le banc de test avec de vrais événements PS/2 ;
ce ne sont pas des maquettes.

## Ce qui fonctionne

| Domaine | État dans la bêta |
|---|---|
| Démarrage | ISO hybride BIOS et UEFI construite avec Limine. Testée dans QEMU en BIOS et avec OVMF. |
| Bureau | Framebuffer composé, fond d'écran, icônes, barre des tâches, zone de notification, fenêtres arrondies, ombres et panneaux translucides. |
| Fenêtres | Ouvrir, fermer, réduire, agrandir, redimensionner, déplacer, focaliser, Alt+Tab et ancrage à la souris ou avec `Win+flèches`. |
| Explorateur | Naviguer, créer un dossier, copier, couper, coller, renommer, supprimer et ouvrir des fichiers. Copie récursive des dossiers, glisser-déposer vers un dossier ou la Corbeille, vraie Corbeille et barre d'adresse modifiable de style Windows. |
| Menu Démarrer | Applications épinglées, recherche immédiate, lancement avec Entrée, liste complète de `/bin` et menu d'alimentation. |
| Paramètres | Six pages : fond d'écran, couleur d'accentuation et animations. |
| Panneaux | Réglages rapides, centre de notifications, calendrier et menu d'alimentation. |
| Fichiers | Archive de démarrage en lecture seule et espace inscriptible en RAM. Les fichiers sont partagés entre les processus. |
| Processus | Vrais processus en ring 3, `spawn`, `wait`, `kill`, ordonnancement et récupération des codes de sortie. |
| Ligne de commande | Commandes de type `cmd`, redirections, tubes et fichiers `.bat`. Le mode PowerShell couvre `Get-ChildItem`, `Get-Process`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Get-Content`, `Write-Output` et les tubes de texte. |
| Navigateur | Récupère des pages HTTP et HTTPS, rend le HTML/CSS, avec barre d'URL modifiable et précédent/suivant/actualiser. Ce n'est pas un moteur complet. |
| Bloc-notes | Ouvrir et enregistrer toute extension, « Enregistrer sous » avec dialogue de fichier, confirmation d'écrasement et encodages UTF-8 / UTF-16LE / ANSI. |
| Alimentation | Extinction ACPI S5 et redémarrage par reset 8042. |
| Réseau | Carte e1000, ARP, ICMP, DHCP, TCP et TLS 1.2 pour le navigateur et les commandes du terminal. |

Tout ce qui précède repose sur le gestionnaire de mémoire, les tables de
pages, le contrôleur d'interruptions, l'ordonnanceur et la frontière des
appels système du noyau. Il n'y a ni noyau Linux ni sous-système Windows
derrière.

## Limites

WindClone dit clairement ce qu'il ne fait pas encore :

- **Pas d'installeur ni de disque persistant.** L'ISO démarre en direct et
garde les fichiers en RAM. Un redémarrage repart d'un système propre, compte et
mot de passe compris. Enregistrez les fichiers importants en dehors de la
machine. L'écran de connexion le dit clairement ; le stockage persistant est le
prochain chantier.
- **Pas d'accélération GPU.** Le compositeur dessine dans un framebuffer
  linéaire avec le processeur. Le résultat est fluide dans QEMU en 1024×768,
  mais ce n'est pas une pile 3D.
- **Matériel limité.** La cible testée est QEMU avec entrée PS/2, carte e1000 et
  framebuffer linéaire. La prise en charge du matériel réel reste étroite.
- **Navigateur limité.** Le rendu HTML/CSS couvre les pages lisibles, les
  titres, les liens et un style simple. Les mises en page complexes, JavaScript
  et les API web modernes ne sont pas implémentés.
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
- Cliquez avec le bouton droit sur le bureau pour l'actualiser.
- À l'écran de connexion, choisissez AZERTY ou QWERTY d'un clic ou avec Tab.
  Le mot de passe est facultatif. `Win+L` verrouille à nouveau la session.
- Utilisez le bouton Démarrer, ou la touche Windows, pour ouvrir le menu.
- `Win+R` ouvre Exécuter. `Win+D` affiche le bureau. `Alt+Tab` change de fenêtre.
- `Alt+F4` ferme la fenêtre active. `Win+flèches` l'ancre.
- Dans l'Explorateur, glissez un fichier ou un dossier sur un dossier pour le
  déplacer, ou sur l'icône Corbeille du bureau. « Supprimer » passe aussi par la
  Corbeille.
- Tapez `help` dans le terminal pour lister les commandes.

## Tests

Le dépôt contient une suite de tests unique, utilisée en local et par la CI :

```bash
./tools/local-test.sh
```

Elle compile le noyau, le démarre en BIOS et en UEFI, puis pilote le
gestionnaire de fenêtres, l'Explorateur, le menu Démarrer, les fichiers, le
réseau et les programmes avec de vrais événements PS/2. Le test lit le journal
série du noyau : un succès décrit un comportement, pas seulement des pixels.

## État du projet

**Bêta.** Le système démarre, exécute des programmes et fournit un bureau
utilisable, mais il n'est pas prêt pour la production ni pour remplacer
Windows. La première version stable sera la 1.0. D'ici là, les interfaces, le
stockage et la compatibilité peuvent changer.

La version 0.1.147 ajoute l'écran de connexion AZERTY/QWERTY, la copie récursive
des dossiers, le glisser-déposer, les favoris, la Corbeille, la barre d'adresse Windows, les
vraies icônes de types de fichiers, le fond Bloom, le navigateur réécrit, le
mode PowerShell, l'exécution des .bat et « Enregistrer sous » du Bloc-notes.

Travaux prévus, dans l'ordre approximatif :

1. Stockage inscriptible persistant et installeur.
2. Meilleure prise en charge matérielle : stockage, entrée, affichage et
   davantage de cartes réseau.
3. Moteur de navigateur plus complet, avec un support HTML/CSS plus large.
4. Cmdlets PowerShell et tubes d'objets plus complets.
5. Plus d'applications : finitions de l'Explorateur, éditeur de texte,
   visionneuse d'images.
6. Une version 1.0 stable avec mise à jour et récupération documentées.

Cette feuille de route donne une direction, pas des dates.

## Organisation du dépôt

| Chemin | Contenu |
|---|---|
| `src/kernel/` | Noyau, mémoire, interruptions, ordonnanceur, VFS, graphismes, gestionnaire de fenêtres, terminal et réseau. |
| `src/user/` | Programmes en ring 3 : outils du terminal, éditeur, navigateur, calculatrice. |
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
propre licence.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone n'est ni affilié à Microsoft, ni approuvé, ni soutenu par Microsoft.
