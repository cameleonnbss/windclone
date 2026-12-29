# Bureau Windows 11 — anglais complet et mise à jour réelle (0.1.746)

Ce document décrit le lot `lang-en` : libellés du bureau et menu contextuel en
anglais, notifications réelles (Bloc-notes, Calculatrice, Mise à jour Windows),
écran de verrouillage cohérent avec la langue, presse-papiers et
annuler/rétablir dans le Bloc-notes et l'Explorateur. Le lot 0.1.746 termine
l'anglais (corps complet des Paramètres, libellés internes de l'Explorateur,
titres de fenêtres) et rend la mise à jour Windows réelle de bout en bout
(téléchargement, vérification SHA-256, préparation, redémarrage, copie des
fichiers de l'archive sur le disque système, journal `/var/log/update.log`,
version système affichée qui change).

## 1. Libellés du bureau en anglais

Quand `lang=en`, les icônes intégrées affichent leur libellé anglais :

| Identifiant interne | Français | English |
|---------------------|----------|---------|
| `Ordinateur` | Ordinateur | This PC |
| `Explorateur` | Explorateur | Documents |
| `Paramètres` | Paramètres | Settings |
| `Navigateur` | Navigateur | Browser |
| `Corbeille` | Corbeille | Recycle Bin |
| `Installer Windclone` | Installer Windclone | Install WindClone |
| `Outil Capture` | Outil Capture | Snipping Tool |
| `Calculatrice` | Calculatrice | Calculator |

Les autres icônes (`Caméra`, `Contacts`, `Téléphone`, `To Do`, `Paint`,
`WinCraft`, `DOOM`, `Tetris`, `Solitaire`) gardent leur nom ou suivent la même
table `tr()`.

Le nom canonique stocké dans `icons[]`, `/desktop.ini` et les journaux reste
français (`Ordinateur`, `Corbeille`, etc.). Seul l'affichage passe par
`icon_show_label()`. Le renommage d'une icône démarre avec le libellé visible,
le tri par nom compare les libellés visibles, et le nouveau dossier ou
document texte créé depuis le menu contextuel prend le nom localisé
(`New folder`, `New text document`).

## 2. Menu contextuel du bureau

Les entrées du menu contextuel du bureau et de ses sous-menus passent par
`tr()` :

- Affichage / View, Trier par / Sort by, Actualiser / Refresh, Nouveau / New,
  Nouveau dossier / New folder, Coller / Paste, Paramètres d'affichage /
  Display settings, Personnaliser / Personalize, Ouvrir dans le Terminal /
  Open in Terminal, Propriétés / Properties.
- Sous-menus : Petites icônes / Small icons, Icônes moyennes / Medium icons,
  Grandes icônes / Large icons, Aligner sur la grille / Align to grid ; Nom /
  Name, Date de modification / Date modified, Type / Type, Taille / Size ;
  Document texte / Text document, Nouveau document texte / New text document.

Les identifiants canoniques des entrées journalisées (`affichage`,
`trier-par`, `actualiser`, `nouveau-dossier`, etc.) ne changent pas. La
navigation clavier journalise le libellé affiché :
`wm: context key row 2 Refresh`, `wm: context key activate row 4 New folder`.

## 3. Notifications

### Cycle complet de la Calculatrice

La fermeture de la Calculatrice avec des calculs non enregistrés pousse une
notification ciblée sur la fenêtre Calculatrice :
`wm: notification pushed Calculator`, texte `Unsaved calculations` /
`Calculs non enregistrés`. Le Bloc-notes suit le même chemin avec
`Notepad` / `Bloc-notes` et `Unsaved changes` / `Modifications non
enregistrées`.

Chaque toast a un bouton **Open** / **Ouvrir** quand la notification a une
cible connue. Un clic sur ce bouton journalise
`wm: toast action <titre>` puis :

- Calculatrice : rouvre la fenêtre et relance l'application
  (`calc: ready`, `wm: notification opened app`) ;
- Bloc-notes : rouvre la fenêtre et l'application ;
- Mise à jour Windows : ouvre Paramètres sur la page Mise à jour
  (`wm: notification opened update`, `wm: settings page 13`).

Un clic sur le corps du toast ouvre le centre de notifications. Le toast reste
affiché 8 secondes (800 ticks) pour laisser le temps de cliquer l'action.

### Mise à jour Windows réelle (0.1.746)

Le paquet préparé par `mkupdate.py` contient `version`, `etc/motd`,
`docs/mise-a-jour.txt` et `windows/windclone-update.txt`. Le bouton
**Download update** télécharge `update.wcup`, vérifie l'empreinte SHA-256 de
l'en-tête et le fichier `update.wcup.sha256`, puis prépare
`/update/staged.pkg`. Le bouton **Restart to update** demande un redémarrage
réel (`power: reboot requested`, `power: syncing open files`).

Au démarrage suivant, `update_boot()` vérifie le paquet, copie chaque fichier
de l'archive dans le stockage persistant (`windows/windclone-update.txt`,
`docs/mise-a-jour.txt`, `etc/motd`, `etc/version`), écrit le journal
`/var/log/update.log` (lignes horodatées `update start`, `installed /<chemin>
bytes=N`, `applied version=<version> files=N reboot=done`), supprime le paquet
préparé, sauvegarde le disque et bascule `wc_version()` sur la nouvelle
version. Journaux : `update: installed /windows/windclone-update.txt`,
`update: journal=/var/log/update.log bytes=N`, `update: applied
version=<version> reboot=done`, `version: runtime <version>`. La page Mise à
jour et la page À propos affichent ensuite la nouvelle version.

Le chemin réel de recherche de mise à jour appelle `desktop_notify_update()` :

- version distante plus récente trouvée par `settings_update_poll()` :
  notification `Windows Update` / `Mise à jour Windows`, texte
  `Update available: <version>` / `Mise à jour disponible : <version>` ;
- paquet déjà préparé par `upd_stage_result()` : texte
  `Update ready to install` / `Mise à jour prête à installer`.

La cible de cette notification est un sentinelle (`WIN_TOTAL`) ; le centre de
notifications dessine l'icône de mise à jour et le clic sur la ligne ou sur
l'action du toast ouvre la page 13 des Paramètres. L'installation reste
explicitement déclenchée par les boutons de la page Mise à jour.

Le centre de notifications conserve les entrées (Bloc-notes, Calculatrice,
Mise à jour Windows) et le bouton **Clear all** / **Tout effacer** vide la
liste.

## 4. Écran de verrouillage et disposition clavier

`login_lock()` aligne la disposition sur la langue de l'interface :

- `lang=en` -> QWERTY (`wm: lock screen layout qwerty`), l'indicateur de la
  barre des tâches reste `ENG` après déverrouillage ;
- `lang=fr` -> AZERTY (`wm: lock screen layout azerty`).

Après déverrouillage, la session conserve la disposition choisie :
`wm: login session layout=qwerty`, sans bascule `FRA` ni `azerty` dans le
journal. Le premier affichage de l'écran de connexion suit aussi la langue
enregistrée (`draw_login`).

## 5. Presse-papiers et annuler/rétablir

### Bloc-notes

Le Bloc-notes gérait déjà le presse-papiers ; le scénario `lang-en` vérifie le
cycle complet au clavier :

- `Ctrl+A` : `notewin: selected all N` ;
- `Ctrl+C` : `notewin: copied N` ;
- `Ctrl+X` : `notewin: cut N` ;
- `Ctrl+V` : `notewin: pasted N` ;
- `Ctrl+Z` : `notewin: undo` ;
- `Ctrl+Y` : `notewin: redo`.

### Explorateur

L'Explorateur partage le presse-papiers fichiers (`fileclip`) et l'historique
d'opérations avec le bureau :

- `Ctrl+C` : `wm: explorer copy <chemin>` ;
- `Ctrl+V` : `wm: explorer paste <source> -> <cible>` et
  `wm: file history copy count=1` ;
- `Ctrl+Z` : `wm: file undo copy <source> -> <cible>` ;
- `Ctrl+Y` : `wm: file redo copy <source> -> <cible>` ;
- `Ctrl+A` : `wm: explorer select all` ;
- `Ctrl+X` : `wm: explorer cut <chemin>` (état « Cut: ready to paste »).

## 5 bis. Anglais complet des Paramètres et de l'Explorateur (0.1.746)

- **Paramètres** : tous les textes visibles des pages passent par `tr()` avec
  `lang=en` : titres, sous-titres, descriptions, boutons, états et messages
  (`Check for updates`, `Download update`, `Restart to update`, `Update
  downloaded and verified - ready to restart`, `Up to date`, `Status:`, etc.).
  La page À propos rend une version anglaise du HTML `about.html` quand
  `lang=en`. Les valeurs internes journalisées et testées (`upd_result`,
  résultats de recherche, logs `settings: update ... result=Mise à jour
  disponible ...`) restent en français ; seul l'affichage est traduit via
  `upd_result_show()` et `tr()`.
- **Explorateur** : titre de fenêtre `File Explorer`, colonnes `Name`, `Size`,
  `Type`, `Date`, `Original location`, `Date deleted`, barre d'état (`Items`,
  `Total size`, `Cut: ready to paste`), panneau latéral (`Home`, `Quick
  access`, `Desktop`, `Documents`, `Downloads`, `Pictures`, `Music`, `Videos`,
  `This PC`, `Recycle Bin`, `Recent files`, `Drives`), ruban, menus, boîtes de
  dialogue et panneau de propriétés (`General`, `Details`, `Security`,
  `Attributes`, `Path`, types `Text document`, `File folder`, etc.). Les noms
  canoniques de dossiers (`Bureau`, `docs`, `Telechargements`, etc.) et les
  journaux restent inchangés ; les segments d'affichage du chemin passent par
  `tr()` (`C:\Users\user\Documents\...`).
- **Cohérence** : titres de fenêtres dessinés via `tr(w->title)` (Paramètres /
  Settings, Explorateur de fichiers / File Explorer), mélangeur de volume et
  infobulles de la barre des tâches localisés. Les noms de fichiers créés par
  l'utilisateur ne sont jamais traduits.

## 6. Scénario QEMU `lang-en`

Scénario : `tools/qemu/qemu-desktop.py`, fonction `run_lang_en_scenario`.
Commande :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.746.iso lang-en
```

Étapes vérifiées sur disque neuf :

1. préparation de `/update.url` vers un serveur HTTP local (`wcweb.py`,
   port 18083, dépôt `mkupdate.py` de la version suivante) et de
   `/docs/LangClip/source.txt` ;
2. passage en anglais dans Paramètres > Heure et langue
   (`settings: language en`), capture du bureau ;
3. menu contextuel au clavier : `View`, `Sort by`, `Refresh` (capture),
   `New`, `New folder` -> création réelle puis renommage en `LangFolder` ;
4. `Ctrl+Alt+L` : `wm: lock screen layout qwerty`, capture de l'écran de
   verrouillage, Entrée -> `wm: unlocked`, `wm: login session layout=qwerty`,
   aucun `azerty` dans le segment, capture de la barre des tâches `ENG` ;
5. Bloc-notes : `hello`, `Ctrl+A/C/X/V`, `Ctrl+Z/Y`, capture, fermeture avec
   modifications non enregistrées -> notification `Notepad` / `Unsaved
   changes`, capture du toast ;
6. Calculatrice : `12+30=42`, fermeture -> notification `Calculator` /
   `Unsaved calculations`, capture du toast, clic sur **Open** ->
   `wm: toast action Calculator`, `calc: ready`, capture de la Calculatrice
   rouverte ;
7. Paramètres > Mise à jour : recherche en ligne -> `available=1`,
   notification `Windows Update` / `Update available: 0.1.747`, capture du
   toast, clic sur **Open** -> `wm: toast action Windows Update`,
   `wm: notification opened update`, capture de la page Mise à jour ;
8. centre de notifications (5 entrées, capture), **Clear all**, capture vide ;
9. Explorateur : dossier `docs/LangClip`, `source.txt` sélectionné,
   `Ctrl+C/V/Z/Y`, `Ctrl+A`, `Ctrl+X`, captures ;
10. Mise à jour réelle : **Check for updates** (`available=1`), **Download
    update** (`staged=1 path=/update/staged.pkg`, `Update downloaded and
    verified - ready to restart 0.1.747`), capture, **Restart to update** ->
    `settings: update reboot requested`, `power: reboot requested`, reset de
    la machine ;
11. second démarrage sur le même disque : `update: installed
    /windows/windclone-update.txt`, `update: installed /etc/motd`,
    `update: journal=/var/log/update.log bytes=N`, `update: applied
    version=0.1.747 reboot=done`, `version: runtime 0.1.747` ; capture de la
    page Mise à jour (`Installed version: 0.1.747`), capture de À propos
    (`version 0.1.747`), Explorer dans `C:/windows`
    (`windclone-update.txt`) et dans `C:/var/log` (`update.log`), captures.

Captures réelles (QEMU 1024x768, regardées) dans `captures/` :

- `lang-en-bureau.png` : bureau anglais et barre des tâches `ENG` ;
- `lang-en-menu.png` : menu contextuel anglais avec `Refresh` sélectionné ;
- `lang-en-verrouillage.png` : écran de verrouillage anglais ;
- `lang-en-barre.png` : bureau après déverrouillage, barre `ENG` ;
- `lang-en-bloc-notes.png` : Bloc-notes avec `hello` après le cycle
  presse-papiers et annuler/rétablir ;
- `lang-en-toast-bloc-notes.png`, `lang-en-toast-calculatrice.png`,
  `lang-en-toast-maj.png` : toasts anglais avec bouton `Open` ;
- `lang-en-calculatrice-ouverte.png` : Calculatrice rouverte par le toast ;
- `lang-en-maj.png` : page `Windows Update` en anglais (`Check for updates`,
  `Download update`, `Update available: 0.1.747`) ;
- `lang-en-maj-prete.png` : paquet préparé (`Update downloaded and verified -
  ready to restart 0.1.747`, `Restart to update`) ;
- `lang-en-maj-installee.png` : après redémarrage, `Installed version:
  0.1.747` ;
- `lang-en-apropos.png` : page `About` en anglais avec `Version: 0.1.747` ;
- `lang-en-notifications.png`, `lang-en-notifications-vide.png` : centre de
  notifications plein puis vidé ;
- `lang-en-explorateur.png` : explorateur anglais dans `docs/LangClip` ;
- `lang-en-explorateur-windows.png` : `C:\windows\windclone-update.txt`
  installé par la mise à jour ;
- `lang-en-journal.png` : `C:\var\log\update.log` écrit au redémarrage.

## 7. Limites

- La mise à jour copie réellement les fichiers de l'archive dans le stockage
  persistant plat de WindClone (`windows/...`, `etc/...`, `docs/...`), écrit
  le journal `/var/log/update.log`, sauvegarde le disque et bascule la version
  d'exécution : il n'y a ni table de partitions ni système de fichiers NTFS
  réel derrière `D:/windows`; le chemin `windows/...` est le chemin système
  prévu du stockage.
- L'installation est atomique au niveau du paquet préparé (un seul paquet,
  vérification SHA-256 de l'en-tête et du fichier détaché) mais il n'y a pas de
  rollback automatique si un fichier ne peut pas être écrit ; le paquet est
  supprimé après application.
- Les noms de dossiers canoniques stockés (`Bureau`, `Telechargements`, etc.)
  restent français ; seul leur affichage est traduit. Les noms de fichiers
  créés par l'utilisateur ne sont pas traduits.
- Les tests internes et journaux gardent leurs valeurs françaises
  (`result=Mise à jour disponible : X`, `type=Document texte`) pour ne pas
  casser les tests existants ; l'affichage en `lang=en` passe par `tr()`.
- `make test-cxx` est vert ; le scénario QEMU `lang-en` a été rejoué vert sur
  l'ISO 0.1.746 (deux démarrages, paquet servi par `mkupdate.py`).
