<div align="center">

<img src="docs/screenshots/desktop.png" width="760" alt="Bureau WindClone avec le fond Bloom, les icônes Windows et la barre des tâches">

# WindClone

**Un système d'exploitation de bureau inspiré de Windows 11 pour x86_64, écrit de zéro en C et en assembleur.**

[![Statut : bêta](https://img.shields.io/badge/statut-b%C3%AAta%20%C2%B7%200.1.430-b91c1c?style=flat-square&labelColor=0d1117)](#état-du-projet)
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

Le projet est en **bêta**. La version **0.1.430** est la version bêta actuelle.
Elle permet d'explorer le bureau, les applications, le vrai navigateur et une
installation sur disque, mais ce n'est pas encore un système utilisable tous
les jours. Le projet reste en **BÊTA** jusqu'à la première version stable 1.0.

> [!NOTE]
> L'ISO démarre en direct et garde les fichiers utilisateur en RAM quand aucun
> disque n'est branché. Le compte local par défaut est `user`. Les captures de
> ce README ont été prises sur des versions bêta de 0.1.42x à 0.1.430 dans QEMU.

## Nouveautés de la 0.1.430

- **Installation sur disque.** L'icône « Installer WindClone » du bureau, ou
  l'entrée `Installer WindClone` du menu de démarrage, ouvre un assistant en
  plusieurs étapes : langue, clavier, disque cible, partition, nom
  d'utilisateur (`user` par défaut), mot de passe facultatif, résumé, puis
  écriture avec barre de progression et redémarrage. Il écrit l'image du
  système sur un disque ATA/AHCI, la vérifie et crée une partition de données
  persistante (MBR type `0x99`). Le disque installé démarre sans le CD.
- **Mise à jour et réparation.** Paramètres > Mise à jour cherche une version
  plus récente en ligne, télécharge un paquet (`update.wcup`), vérifie son
  SHA-256 et l'installe au redémarrage ; À propos affiche alors la nouvelle
  version. `wc-fsck.py` vérifie, répare et redimensionne la partition de
  données, et un stockage corrompu au démarrage affiche un bandeau de
  récupération. Voir [docs/system/ISO.md](docs/system/ISO.md).
- **Plusieurs comptes utilisateurs.** Paramètres > Comptes ajoute des comptes
  avec un mot de passe facultatif. L'écran de connexion liste tous les comptes,
  et Ctrl+Alt+Suppr ouvre un écran de sécurité pour verrouiller la session,
  changer d'utilisateur, ouvrir le Gestionnaire des tâches, redémarrer ou
  éteindre. Chaque compte a ses propres fichiers ; le nom du compte est
  enregistré dans `/settings.ini`.
- **Un vrai navigateur.** WindClone charge de vraies pages HTTPS avec des
  certificats vérifiés (les autorités racines sont embarquées dans l'image) et
  décode gzip/deflate. Son moteur JavaScript est **Duktape 2.7.0**, avec un pont
  DOM et des API web modernes : `Promise`, `fetch`, `async`/`await`, `Map`,
  `Set`, `URL` et les modules ES, et la prise en charge de `createElementNS` et
  des attributs SVG. Les cookies et les formulaires HTML fonctionnent, y compris
  la connexion persistante. Le navigateur a des onglets, une barre de favoris,
  une liste des téléchargements, la recherche dans la page (`Ctrl+F`) et le zoom
  (`Ctrl+Plus`, `Ctrl+Moins`, `Ctrl+0`).
- **De vraies pages web et de la vidéo.** La page d'accueil YouTube s'affiche
  avec sa grille de vidéos, et github.com s'affiche en HTTPS avec un certificat
  vérifié. Le lecteur vidéo lit les flux DASH YouTube, décode la vidéo
  fMP4/H.264 et l'audio AAC séparé.
- **Thème clair et thème sombre.** Paramètres > Personnalisation bascule entre
  le thème clair et le thème sombre. Le thème et le fond d'écran sont conservés
  après un redémarrage.
- **Épinglage à la barre des tâches.** « Épingler à la barre des tâches » dans
  les menus contextuels du menu Démarrer et de l'Explorateur épingle des
  applications à la barre, avec une commande pour les désépingler et une liste
  persistante.
- **Gestionnaire des tâches à onglets.** Les onglets Processus, Performances et
  Démarrage montrent les processus en direct, les courbes processeur/mémoire et
  les entrées de démarrage.
- **Explorateur et Bloc-notes enrichis.** L'Explorateur crée des dossiers,
  glisse des éléments entre dossiers, affiche les propriétés de dossier
  (Général, Détails, Sécurité) et recherche des fichiers. Le Bloc-notes a un
  menu Police (Selawik, Grande, Gras), un zoom (75–200 %), Annuler/Rétablir et
  un dialogue « Enregistrer sous ». Paint utilise le même dialogue.
- **Corbeille, réseau et son.** La Corbeille restaure les éléments
  sélectionnés ou tous les éléments et se vide avec un compteur. Paramètres >
  Réseau configure un serveur DNS manuel et l'applique à la pile réseau et au
  navigateur. Paramètres > Applications liste les programmes installés, et
  Paramètres > Son propose un curseur de volume et un bouton muet.

## Captures

### Bureau et applications principales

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
| ![Navigateur affichant la page de lecture YouTube avec l'image de la vidéo](docs/screenshots/youtube-play.png) | |
| **Navigateur** — page de lecture YouTube : image vidéo, titre et barre de lecture. | |

### Installeur, comptes et sécurité

| | |
|---|---|
| ![Écran de l'installeur indiquant qu'aucun disque n'est détecté](docs/screenshots/installer-sans-disque.png) | ![Écran de l'installeur listant le disque cible choisi](docs/screenshots/installer-disque.png) |
| **Installeur** — signale l'absence de disque ATA/AHCI. | **Installeur** — choisir le disque cible et lancer l'installation. |
| ![Écran de l'installeur annonçant la fin de l'installation](docs/screenshots/installer-termine.png) | ![Écran de sécurité Ctrl+Alt+Suppr avec verrouiller, changer d'utilisateur, gestionnaire des tâches et alimentation](docs/screenshots/securite-ecran.png) |
| **Installeur** — installation terminée ; le disque démarre sans le CD. | **Écran de sécurité** — menu `Ctrl+Alt+Suppr`. |
| ![Page Comptes des Paramètres avec le compte local et le formulaire d'ajout](docs/screenshots/comptes-ajouter.png) | ![Écran de connexion avec les comptes user, bob et visiteur](docs/screenshots/connexion-multi.png) |
| **Comptes** — ajouter un compte avec mot de passe facultatif. | **Connexion** — liste des comptes pour plusieurs utilisateurs. |
| ![Session verrouillée pour le compte bob](docs/screenshots/connexion-verrou.png) | |
| **Session verrouillée** — revenir au compte `bob`. | |

### Thème sombre, Gestionnaire des tâches et barre des tâches

| | |
|---|---|
| ![Paramètres avec le thème sombre](docs/screenshots/theme-sombre.png) | ![Menu Démarrer affiché sur le thème sombre](docs/screenshots/theme-menu-sombre.png) |
| **Thème sombre** — Paramètres > Personnalisation. | **Thème sombre** — menu Démarrer. |
| ![Explorateur avec le thème sombre](docs/screenshots/theme-explorateur-sombre.png) | ![Gestionnaire des tâches sur l'onglet Processus](docs/screenshots/securite-gestionnaire.png) |
| **Thème sombre** — Explorateur. | **Gestionnaire des tâches** — onglet Processus. |
| ![Gestionnaire des tâches sur l'onglet Performances](docs/screenshots/taches-performances.png) | ![Gestionnaire des tâches sur l'onglet Démarrage](docs/screenshots/taches-demarrage.png) |
| **Gestionnaire des tâches** — onglet Performances. | **Gestionnaire des tâches** — onglet Démarrage. |
| ![Menu contextuel du menu Démarrer avec la commande Épingler à la barre des tâches](docs/screenshots/epingler-menu.png) | ![Menu contextuel du menu Démarrer avec la commande Désépingler](docs/screenshots/desepingler-menu.png) |
| **Épinglage** — épingler une application depuis le menu Démarrer. | **Épinglage** — la désépingler. |
| ![Panneau des réglages rapides avec le curseur de volume](docs/screenshots/barre-volume.png) | ![Panneau calendrier et horloge](docs/screenshots/barre-calendrier.png) |
| **Barre des tâches** — réglages rapides et volume. | **Barre des tâches** — calendrier et horloge. |

### Explorateur, dialogues, Corbeille, réseau et Paramètres

| | |
|---|---|
| ![Explorateur avec le nouveau dossier créé dans la liste](docs/screenshots/explorateur-nouveau-dossier.png) | ![Dialogue demandant le nom du nouveau dossier](docs/screenshots/explorateur-nouveau-dossier-dialogue.png) |
| **Explorateur** — nouveau dossier. | **Explorateur** — dialogue de nom du nouveau dossier. |
| ![Dialogue Propriétés d'un dossier sur l'onglet Général](docs/screenshots/explorateur-proprietes-dossier.png) | ![Dialogue Enregistrer sous du Bloc-notes](docs/screenshots/dialogue-bloc-notes-enregistrer.png) |
| **Explorateur** — propriétés de dossier (Général, Détails, Sécurité). | **Bloc-notes** — dialogue « Enregistrer sous ». |
| ![Dialogue Enregistrer sous de Paint](docs/screenshots/dialogue-paint-enregistrer.png) | ![Corbeille avec un élément sélectionné et la commande Restaurer](docs/screenshots/corbeille-restaurer.png) |
| **Paint** — dialogue « Enregistrer sous ». | **Corbeille** — restaurer un élément sélectionné. |
| ![Corbeille vide après son vidage](docs/screenshots/corbeille-vide.png) | ![Page Réseau des Paramètres avec le champ DNS manuel](docs/screenshots/reseau-parametres.png) |
| **Corbeille** — état vide. | **Réseau** — DNS manuel dans Paramètres > Réseau. |
| ![Page du navigateur chargée après l'application du DNS manuel](docs/screenshots/reseau-navigateur.png) | ![Bloc-notes avec une police plus grande et le zoom](docs/screenshots/bloc-notes-police-zoom.png) |
| **Navigateur** — page chargée après le changement de DNS manuel. | **Bloc-notes** — police et zoom. |
| ![Bloc-notes avec le menu Police ouvert](docs/screenshots/bloc-notes-zoom-menu-police.png) | ![Page Applications des Paramètres listant les programmes installés](docs/screenshots/parametres-applications.png) |
| **Bloc-notes** — menu Police (Selawik, Grande, Gras). | **Paramètres** — page Applications. |
| ![Page Son des Paramètres avec le curseur de volume](docs/screenshots/parametres-son.png) | ![Page Son des Paramètres avec le son coupé](docs/screenshots/parametres-son-muet.png) |
| **Paramètres** — Son, curseur de volume. | **Paramètres** — Son, muet. |

Toutes les captures viennent de versions bêta (0.1.42x à 0.1.430) lancées dans
QEMU, pilotées avec de vrais événements souris et clavier PS/2. Ce ne sont pas
des maquettes. Les comptes locaux affichés sont `user`, `bob` et `visiteur`.

## Ce qui fonctionne

| Domaine | État dans la bêta |
|---|---|
| Démarrage | ISO hybride BIOS et UEFI construite avec Limine. Testée dans QEMU en BIOS et avec OVMF. |
| Installeur | Assistant multi-étapes (langue, clavier, disque, partition, utilisateur, mot de passe facultatif, résumé, écriture avec progression, redémarrage) depuis l'icône du bureau ou l'entrée `Installer WindClone` du menu de démarrage : détecte les disques ATA/AHCI, signale l'absence de disque, écrit `boot/install.img` brut sur le disque cible, le vérifie et crée une partition de données 0x99 persistante. Le disque installé démarre sans le CD. |
| Comptes | Plusieurs comptes locaux avec mot de passe facultatif, liste des comptes sur l'écran de connexion, verrouillage de session, changement d'utilisateur et fichiers par compte. Le nom du compte est stocké dans `/settings.ini`. |
| Écran de sécurité | `Ctrl+Alt+Suppr` ouvre l'écran de sécurité : verrouiller, changer d'utilisateur, Gestionnaire des tâches, annuler et alimentation. |
| Bureau | Framebuffer composé, fond Bloom, vraies icônes Windows, barre des tâches, zone de notification, fenêtres arrondies, ombres et panneaux translucides. Les thèmes clair et sombre persistent après redémarrage. |
| Fenêtres | Ouvrir, fermer, réduire, agrandir, redimensionner, déplacer, focaliser, Alt+Tab, menus contextuels, ancrage Aero Snap à la souris ou avec `Win+flèches`, vue des tâches, bureaux virtuels et dispositions `Win+Z`. |
| Menu Démarrer | Applications épinglées, recherche immédiate, lancement avec Entrée, liste complète de `/bin`, menu contextuel et menu d'alimentation. |
| Barre des tâches | Applications épinglées et ouvertes, épinglage depuis le menu Démarrer et l'Explorateur avec liste persistante, désépinglage, jumplist, réglages rapides, zone de notification, calendrier et horloge, curseur de volume. |
| Gestionnaire des tâches | Onglets pour les processus (Processus), les courbes processeur/mémoire (Performances) et les entrées de démarrage (Démarrage). |
| Explorateur | Naviguer, créer un dossier avec un dialogue de nom, copier, couper, coller, renommer, supprimer, ouvrir des fichiers, copie récursive des dossiers, glisser-déposer vers un dossier ou la Corbeille, recherche de fichiers, propriétés de dossier (Général, Détails, Sécurité), associations de fichiers et « Ouvrir avec », modes de l'Explorateur, menu contextuel et barre d'adresse modifiable de style Windows. |
| Corbeille | Vraie corbeille avec restauration des éléments sélectionnés ou de tous les éléments et vidage avec compteur. |
| Paramètres | Fond d'écran, couleur d'accentuation et animations, thème clair/sombre, page Réseau avec DNS manuel et test de connexion, page Comptes avec formulaire d'ajout, page Applications avec la liste des programmes installés, page Son avec volume et muet, heure et langue, page Mise à jour (vérification en ligne, téléchargement du paquet, vérification SHA-256, installation au redémarrage), À propos affichant la version d'exécution. |
| Panneaux | Réglages rapides, centre de notifications, calendrier et menu d'alimentation. |
| Fichiers | Archive de démarrage en lecture seule et espace inscriptible en RAM. Les fichiers sont partagés entre les processus. |
| Processus | Vrais processus en ring 3, `spawn`, `wait`, `kill`, ordonnancement et récupération des codes de sortie. |
| Ligne de commande | Commandes de type `cmd`, redirections, tubes et fichiers `.bat`. Le mode PowerShell couvre `Get-ChildItem`, `Get-Process`, `Get-Service`, `Start-Process`, `Get-Content`, `Out-File`, `Test-Path`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Write-Output` et les tubes de texte (`-Path`/`-Name`). Le mode cmd couvre `if exist`, `attrib`, `xcopy`, `robocopy` et les jokers `for %%i in (*)`. |
| Navigateur | Vrais téléchargements HTTP et HTTPS, autorités racines embarquées avec vérification des certificats, décodage gzip/deflate, JavaScript Duktape 2.7.0 avec DOM et API modernes (`Promise`, `fetch`, `async`, `Map`, `Set`, `URL`, modules ES), `createElementNS` et attributs SVG, cookies, formulaires avec connexion persistante, onglets, barre de favoris, liste des téléchargements, recherche dans la page (`Ctrl+F`), zoom, historique, barre d'URL modifiable et précédent/suivant/actualiser. |
| YouTube | La page d'accueil affiche sa grille de vidéos (vignettes, titres, chaînes, liens cliquables). Les vrais flux DASH sont résolus via InnerTube ; le lecteur vidéo décode la vidéo fMP4/H.264 et l'audio AAC séparé. |
| Réseau | Carte e1000, ARP, ICMP, DHCP, DNS avec serveur DNS manuel dans les Paramètres, TCP et TLS 1.2 pour le navigateur et les commandes du terminal. |

### Applications Windows intégrées

| Application | Rôle |
|---|---|
| **Explorateur** | Parcourir les fichiers, nouveau dossier, copier/couper/coller, renommer, supprimer, glisser-déposer entre dossiers, recherche de fichiers, Propriétés, Corbeille, barre d'adresse et modes. |
| **Bloc-notes** | Ouvrir et enregistrer toute extension, dialogue « Enregistrer sous », confirmation d'écrasement, encodages UTF-8 / UTF-16LE / ANSI, choix de police (Selawik, Grande, Gras), zoom (75–200 %) et Annuler/Rétablir. |
| **Paint** | Zone de dessin avec formes, remplissage, outils de couleur, ouverture/enregistrement d'images et dialogue « Enregistrer sous ». |
| **Gestionnaire des tâches** | Onglets Processus, Performances et Démarrage. |
| **Calculatrice** | Calculatrice standard et clavier avec mémoire. |
| **Météo** | Panneau météo alimenté par la pile réseau. |
| **Magnétophone** | Enregistrement audio via la carte son SB16 émulée. |
| **Lecteur vidéo** | Lecture de flux MP4/MJPEG/H.264 avec commandes à l'écran. |
| **Corbeille** | Vraie corbeille avec restauration des éléments sélectionnés ou de tous et vidage avec compteur. |
| **PowerShell** | Mode PowerShell dans le terminal avec cmdlets et tubes de texte. |
| **Paramètres** | Fond d'écran, couleur d'accentuation, thèmes, Réseau (DNS manuel), Comptes, Applications, Son, heure et langue. |

Tout ce qui précède repose sur le gestionnaire de mémoire, les tables de
pages, le contrôleur d'interruptions, l'ordonnanceur et la frontière des
appels système du noyau. Il n'y a ni noyau Linux ni sous-système Windows
derrière.

## Limites

WindClone dit clairement ce qu'il ne fait pas encore :

- **Le stockage évolue encore.** L'installeur écrit l'image du système sur un
  disque ATA/AHCI, la vérifie et efface le disque cible au passage. Il n'y a ni
  éditeur de partitions, ni chemin de mise à jour, ni console de récupération.
  Un démarrage en direct garde les fichiers utilisateur en RAM. Les petits
  fichiers de réglages, dont le nom du compte, sont enregistrés dans un espace
  persistant WindClone quand un disque de données est disponible ; les mots de
  passe, les fichiers en RAM et la Corbeille ne survivent pas à un redémarrage
  d'une session en direct.
- **Pas d'accélération GPU.** Le compositeur dessine dans un framebuffer
  linéaire avec le processeur. Le résultat est fluide dans QEMU en 1024×768,
  mais ce n'est pas une pile 3D.
- **Matériel limité.** La cible testée est QEMU avec entrée PS/2, carte e1000 et
  framebuffer linéaire. Les disques ATA et AHCI sont pris en charge par
  l'installeur. La prise en charge du matériel réel reste étroite.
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
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

Le résultat est `windclone-<version>.iso` (pour la 0.1.447 :
`windclone-0.1.447.iso`, environ 29 Mio), avec `windclone.iso` conservé comme
lien symbolique pour les scripts. C'est une image hybride qui démarre depuis un
CD ou une clé USB sur les machines BIOS et UEFI et qui contient la charge de
l'installeur (`boot/install.img`), l'entrée de menu `Installer WindClone` et
l'entrée mode sans échec. Le contenu, les labels et les vérifications sont
documentés dans [docs/system/ISO.md](docs/system/ISO.md) ; `build/iso-manifest.txt` liste
chaque fichier avec son SHA-256, et `make verify-iso` vérifie le nom de l'ISO,
le menu et qu'elle démarre toujours dans QEMU (BIOS et UEFI).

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

Pour essayer l'installeur, ajoutez un disque vide et démarrez l'ISO :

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

`make usb` construit une image disque USB amorçable (`windclone-<version>-usb.img`,
`windclone-usb.img`) testée dans QEMU comme disque de démarrage sans CD.
L'ISO propose aussi une installation sans surveillance (`/WindClone
(installation automatique)`, fichier de réponses `config/autoinstall.cfg`,
surchargeable par `autoinstall.lang=`, `.keyboard=`, `.disk=`, `.partition=`,
`.user=`, `.password=` sur la ligne de commande du noyau) et une console de
récupération (`/WindClone (console de recuperation)` : fsck, réparation du
démarrage, restauration de l'entrée MBR). Le contrôle de version lit l'API
publique des releases GitHub et vérifie le SHA-256 du paquet. Voir
[docs/system/ISO.md](docs/system/ISO.md).

## Utilisation

- Cliquez sur une icône ou un bouton de la barre des tâches pour ouvrir ou
  focaliser une fenêtre.
- Double-cliquez sur un dossier ou un fichier dans l'Explorateur pour l'ouvrir.
  Cliquez avec le bouton droit sur le bureau ou un fichier pour le menu
  contextuel.
- Double-cliquez sur « Installer WindClone » (ou choisissez `Installer
  WindClone` dans le menu de démarrage) pour installer le système sur un
  disque. L'assistant enchaîne langue, clavier, disque, partition, compte, mot
  de passe facultatif et résumé, puis écrit le disque avec une barre de
  progression et redémarre ; le disque cible est effacé.
- À l'écran de connexion, choisissez un compte, sélectionnez AZERTY ou QWERTY
  d'un clic ou avec Tab, et tapez le mot de passe facultatif. `Win+L` verrouille
  à nouveau la session. `Ctrl+Alt+Suppr` ouvre l'écran de sécurité.
- Dans Paramètres > Comptes, ajoutez un compte avec un nom et un mot de passe
  facultatif.
- Utilisez le bouton Démarrer, ou la touche Windows, pour ouvrir le menu et
  lancer une recherche.
- `Win+R` ouvre Exécuter. `Win+D` affiche le bureau. `Alt+Tab` change de fenêtre.
- `Alt+F4` ferme la fenêtre active. `Win+flèches` l'ancre, ou glissez une
  fenêtre sur un bord de l'écran pour Aero Snap. `Win+Tab` ouvre la vue des
  tâches.
- Cliquez avec le bouton droit sur une application du menu Démarrer ou de
  l'Explorateur pour l'épingler à la barre des tâches ou la désépingler.
- Dans l'Explorateur, créez un dossier avec « Nouveau dossier », glissez un
  fichier ou un dossier sur un autre dossier pour le déplacer, ou sur l'icône
  Corbeille du bureau. « Supprimer » passe par la Corbeille ; le bouton droit
  sur un élément donne Propriétés, ou Alt+Entrée. Dans la Corbeille, restaurez
  les éléments sélectionnés ou tous les éléments, ou videz-la.
- Dans le navigateur, `Ctrl+L` focus la barre d'adresse, `Ctrl+T` ouvre un
  onglet, `Ctrl+W` le ferme et `Ctrl+Tab` passe d'un onglet à l'autre. `Ctrl+F`
  cherche dans la page ; `Ctrl+Plus`, `Ctrl+Moins` et `Ctrl+0` règlent le zoom.
  Les favoris et les téléchargements sont dans la barre d'outils.
- Dans le Bloc-notes, le menu Police choisit Selawik, Grande ou Gras. Le zoom
  règle la taille du texte de 75 % à 200 %. Annuler et Rétablir annulent et
  rétablissent les modifications.
- Dans les Paramètres, changez le thème clair/sombre et le fond d'écran dans
  Personnalisation, réglez un serveur DNS manuel dans Réseau, ou ajustez le
  volume et le muet dans Son.
- Tapez `help` dans le terminal pour lister les commandes.

## Tests

Le dépôt contient une suite de tests unique, utilisée en local et par la CI :

```bash
./tools/tests/local-test.sh
```

Elle compile le noyau, le démarre en BIOS et en UEFI, puis pilote le
gestionnaire de fenêtres, l'Explorateur, le menu Démarrer, les fichiers, le
réseau, le navigateur et les programmes avec de vrais événements PS/2. La suite
bureau inclut `login`, `explorer2` (copie récursive, barre d'adresse et
glisser-déposer), `browser`, `browserjs`, `githubshot`, `youtubeshot`, `tls`,
`editing` et les scénarios cmd/bat. Le test lit le journal série du noyau : un
succès décrit un comportement, pas seulement des pixels.

## État du projet

**Bêta.** La version **0.1.430** est une version bêta. Le système démarre,
exécute des programmes et fournit un bureau utilisable avec un vrai navigateur
et un installeur sur disque, mais il n'est pas prêt pour la production ni pour
remplacer Windows. La première version stable sera la 1.0. D'ici là, les
interfaces, le stockage et la compatibilité peuvent changer.

Jalons bêta récents :

- **0.1.430** — Explorateur (nouveau dossier, glisser entre dossiers,
  propriétés de dossier), Bloc-notes (police, zoom, annuler/rétablir),
  Paramètres Applications et Son.
- **0.1.429** — installation sur disque, écran de sécurité Ctrl+Alt+Suppr,
  épinglage à la barre des tâches.
- **0.1.428** — comptes utilisateurs multiples, restauration et vidage de la
  Corbeille, page Réseau avec DNS manuel.
- **0.1.427** — barre de favoris, liste des téléchargements, recherche dans la
  page (`Ctrl+F`) et zoom, onglets du Gestionnaire des tâches, thème et fond
  d'écran persistants, recherche de fichiers.
- **0.1.426** — associations de fichiers, Gestionnaire des tâches et scénarios
  de test réparés.
- **0.1.425** — jumplist de la barre des tâches, vue des tâches, bureaux
  virtuels et `Win+Z`.
- **0.1.424** — zone de notification, raccourcis `Win+R/L/V` et Propriétés avec
  `Alt+Entrée`.
- **0.1.423** — raccourcis et gestes Windows, harnais de test de l'Explorateur
  et glisser-déposer.
- **0.1.422** — vrais flux DASH YouTube (vidéo fMP4 et audio AAC séparés) et
  API DOM SVG (`createElementNS`, attributs SVG).
- **0.1.421** — modules ES, scripts plus grands, sécurité UTF-8 et repli sur la
  grille intégrée YouTube.
- **0.1.42x** — autorités racines supplémentaires, budgets de script et de page
  plus grands, mesure des performances du navigateur, décodage gzip/deflate et
  API JavaScript modernes.

Travaux prévus, dans l'ordre approximatif :

1. Plus d'options de stockage : choix des partitions, mises à jour et
   récupération.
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
| `captures/` | Captures QEMU brutes des dernières fonctions bêta. |
| `limine/` | Binaires du bootloader récupérés par `tools/build/fetch-limine.sh`. |

## Contribuer

Les contributions sont bienvenues, en particulier les rapports de bug avec un
chemin de reproduction et les petits correctifs ciblés. Lisez
[docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md) avant de commencer.

- Gardez le noyau autonome : pas de libc, pas de SSE dans le code noyau.
- Ajoutez ou mettez à jour un test pour tout comportement qui peut régresser.
- Lancez `./tools/tests/local-test.sh` avant une pull request.
- N'ajoutez pas de binaires Microsoft ni de code propriétaire copié.
- Gardez les ressources tierces et leurs notices explicites.

## Ressources tierces

Le noyau et le code original du projet sont sous licence MIT. Les icônes
d'applications et de jeux utilisent les vraies icônes Windows quand le pack
local les fournit, sinon des recréations ou des œuvres libres
(Win11-icon-theme GPL-3.0, Fluent UI System Icons MIT, Freedoom BSD-3-Clause) ;
la liste avant/après est dans [docs/ICONES.md](docs/ICONES.md). Les icônes
Windows, l'illustration du fond d'écran et le nom Windows restent la propriété
de Microsoft et de leurs auteurs respectifs. Ils sont inclus comme références
visuelles pour ce projet amateur non commercial et ne sont pas couverts par la
licence MIT. La source et les attributions figurent dans
`resources/icons/NOTICE.md` et dans les notes de version.

Le bootloader Limine est récupéré depuis son projet d'origine et conserve sa
propre licence. Duktape est inclus sous sa licence MIT dans `vendor/duktape/`.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone n'est ni affilié à Microsoft, ni approuvé, ni soutenu par Microsoft.
