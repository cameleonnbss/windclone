# Bureau Windows 11 — anglais complet, mise à jour robuste et stockage FAT32 (0.1.751)

Ce document décrit le lot `lang-en` : libellés du bureau et menu contextuel en
anglais, notifications réelles (Bloc-notes, Calculatrice, Mise à jour Windows),
écran de verrouillage cohérent avec la langue, presse-papiers et
annuler/rétablir dans le Bloc-notes et l'Explorateur. Le lot 0.1.746 termine
l'anglais (corps complet des Paramètres, libellés internes de l'Explorateur,
titres de fenêtres) et rend la mise à jour Windows réelle de bout en bout
(téléchargement, vérification SHA-256, préparation, redémarrage, copie des
fichiers de l'archive sur le disque système, journal `/var/log/update.log`,
version système affichée qui change). Le lot 0.1.751 ajoute le rollback
automatique de la mise à jour (sauvegarde avant écriture, restauration et
journal « rollback »), le refus d'une version plus ancienne, et une vraie
partition FAT32 montée en écriture sous `D:` avec contrôle d'intégrité au
montage et journal `/var/log/mount.log`.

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

## 5 ter. Mise à jour robuste (rollback) et stockage FAT32 D: (0.1.751)

### Rollback de la mise à jour

`update_boot()` applique le paquet préparé de façon transactionnelle :

- vérification SHA-256 de l'en-tête et de la longueur avant toute écriture ;
  un SHA-256 faux journalise et affiche `update: rollback
  reason=sha256-mismatch installed=<version>` puis `update: rollback complete
  installed=<version>` ;
- refus de toute version candidate inférieure ou égale à la version en place
  (`update: rollback reason=version-not-newer candidate=<v> installed=<v>`) ;
- avant chaque écriture, le fichier remplacé est sauvegardé (`backup /<chemin>
  bytes=N` ou `new`) dans un journal transactionnel ; en cas d'échec (archive
  tronquée, fichier trop grand, écriture incomplète, version après écriture
  incorrecte), les fichiers sont restaurés dans l'ordre inverse
  (`rollback restored /<chemin>`) et `etc/version` revient à la version en
  place ; le journal `/var/log/update.log` contient les lignes `update
  rollback reason=...` et `rollback complete installed=...` ;
- après application, la version de `/etc/version` est relue et comparée à la
  version en place ; elle doit être strictement plus récente. En cas de succès
  le journal contient `installed /<chemin> bytes=N` et `applied
  version=<version> files=N reboot=done`, et `wc_version()` bascule.

### Stockage persistant FAT32 pointé par D:

En plus du stockage `C:` (partition WindClone ou disque de données), le noyau
monte chaque volume FAT12/16/32 en écriture et lui attribue une lettre
`D:`, `E:`, ... Le scénario `lang-en` attache un vrai disque FAT32 de 64 Mio
(label `WIN32`, noms longs LFN) comme second disque ATA :

- au montage, `fat_check_volume()` fait un contrôle type TestDisk : géométrie
  du secteur de démarrage, comparaison des copies FAT (réparation de la copie
  si elle diffère), entrées réservées `FAT[0]`/`FAT[1]`, pointeurs de chaînes
  dans les bornes et chaîne du répertoire racine sans boucle. Messages :
  `fsck: FAT32 label=WIN32 errors=0 repaired=0 (boot, FAT copies, reserved
  entries, chains, root)` puis `mount: D: FAT32 mounted read-write
  label="WIN32" check=ok errors=0` ;
- sans volume FAT, le démarrage journalise clairement `mount: D: missing - no
  FAT32 volume attached; insert a FAT32 disk` ;
- le rapport de montage est aussi écrit dans le journal lisible
  `/var/log/mount.log` (lignes anglaises `mount: ...` et `check=...`) ;
- le scénario écrit `D:/LongUpdateStorage.txt` (contenu `fat32-persist`),
  vérifie le nom long et le contenu dans l'image disque, puis les relit après
  redémarrage depuis l'Explorateur (`D:` avec 1 entrée) ; le journal
  `/var/log/mount.log` et `update.log` sont visibles dans `C:/var/log`.

## 6. Scénario QEMU `lang-en`

Scénario : `tools/qemu/qemu-desktop.py`, fonction `run_lang_en_scenario`.
Commande :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.751.iso lang-en
```

Le scénario attache deux disques : le disque de données WindClone (`C:`) et un
disque FAT32 de 64 Mio (`D:`, label `WIN32`, construit en Python sans outil
hôte). Il vérifie :

1. montage FAT32 : `fsck: FAT32 label=WIN32 errors=0 repaired=0`, `mount: D:
   FAT32 mounted read-write label="WIN32" check=ok errors=0` ; écriture réelle
   de `D:/LongUpdateStorage.txt` puis relecture (`fat32-persist`) ;
2. préparation de `/update.url` vers `wcweb.py` (port 18083, dépôt `mkupdate.py`
   de la version suivante), de `/docs/LangClip/source.txt` ; passage en
   anglais (`settings: language en`), menu contextuel, verrouillage QWERTY,
   Bloc-notes, Calculatrice, notifications, Explorateur (comme aux lots
   précédents) ;
3. **Check for updates**, **Download update** sur `0.1.752`, capture
   `lang-en-maj-prete.png`, **Restart to update** -> redémarrage réel ;
4. second démarrage sur le même disque et le même disque FAT32 : application
   réelle (`update: installed /windows/windclone-update.txt`, `/etc/motd`,
   `update: applied version=0.1.752 reboot=done`, `version: runtime 0.1.752`),
   captures `maj-installee`, `apropos`, `explorateur-windows`, `journal` ;
   relecture de `D:/LongUpdateStorage.txt` dans l'Explorateur (capture
   `lang-en-explorateur-disque-d.png`), contrôle du nom long LFN et du contenu
   dans l'image FAT32 ;
5. remplacement du dépôt servi par `0.1.753`, téléchargement et préparation du
   paquet, **Restart to update** ; entre les deux démarrages, le scénario
   altère le premier octet du payload du paquet préparé dans l'image disque
   brute (SHA-256 faux) ;
6. troisième démarrage : `update: verify failed code=...`, `update: rollback
   reason=sha256-mismatch installed=0.1.752`, `update: rollback complete
   installed=0.1.752`, `update: journal=/var/log/update.log bytes=N`,
   `version: runtime 0.1.752` (version conservée), page Mise à jour toujours
   `0.1.752` (capture `lang-en-maj-rollback.png`), Explorateur dans
   `C:/var/log` avec `mount.log` et `update.log` (captures
   `lang-en-journal-rollback-liste.png` et `lang-en-journal-rollback.png`).

Captures réelles (QEMU 1024x768, regardées) dans `captures/` : les captures
`lang-en-*.png` du lot 0.1.746 sont refaites sur l'ISO 0.1.751, plus
`lang-en-explorateur-disque-d.png`, `lang-en-maj-rollback.png`,
`lang-en-journal-rollback-liste.png` et `lang-en-journal-rollback.png`.

## 7. Limites

- Le stockage système `C:` reste le stockage persistant plat de WindClone
  (`windows/...`, `etc/...`, `docs/...`) : ce n'est pas une partition NTFS.
  La demande de stockage FAT/NTFS est satisfaite par un vrai volume FAT32
  (noms longs LFN) monté en écriture et pointé par `D:` ; NTFS n'est pas
  implémenté (trop lourd pour ce lot).
- Le rollback restaure les fichiers remplacés et `etc/version` à partir d'une
  sauvegarde en mémoire prise avant écriture ; il ne répare pas un disque
  physiquement illisible et ne conserve pas d'instantané après un succès.
- Le contrôle FAT au montage vérifie le secteur de démarrage, les copies FAT,
  les entrées réservées, les pointeurs de chaînes et la racine ; il ne fait pas
  une réparation complète de tous les répertoires ni un scan de surface.
- Les noms de dossiers canoniques stockés (`Bureau`, `Telechargements`, etc.)
  restent français ; seul leur affichage est traduit. Les noms de fichiers
  créés par l'utilisateur ne sont pas traduits.
- Les valeurs internes journalisées et testées restent françaises pour ne pas
  casser les tests existants ; les messages internes de mise à jour et de
  montage sont en anglais (`update: ...`, `rollback ...`, `mount: ...`,
  `fsck: ...`), et les journaux lisibles `/var/log/update.log` et
  `/var/log/mount.log` sont en anglais.
- `make test-cxx` est vert ; le scénario QEMU `lang-en` a été rejoué vert sur
  l'ISO 0.1.751 (trois démarrages, FAT32 D: et rollback SHA-256).

## Menu Démarrer complet (0.1.937, issue #446)

Le menu Démarrer (`src/kernel/ui/desktop/startmenu.c`) couvre le parcours complet :

- **Recommandations = fichiers récents réels** : à chaque ouverture, `scan_recent_real` parcourt les fichiers du VFS, ignore `/bin` et les dossiers, garde les trois plus récents par date de modification réelle (`vfs_mtime`) et affiche leur nom avec cette date. Journal `start: recent files 3 /Bureau/rec937.txt ...`. Un clic ouvre le fichier réel (`wm: start recommended /Bureau/rec937.txt`, `wm: start opened file ...`). Si aucun fichier n'existe, les trois raccourcis Dossiers/Téléchargements/Corbeille servent de repli.
- **Liste de toutes les applications avec lettres** : la vue « Toutes les applications » trace et dessine la lettre de tête de chaque groupe alphabétique (`wm: menu letter A ...`), en conservant les icônes et le lancement.
- **Épinglés réordonnables** : le clic droit sur une vignette épinglée propose **Monter** et **Descendre** (vignettes fixes comme applis ajoutées) ; l'ordre est enregistré (`start: pinned reordered calc 1`, `start: pins saved N`) et relu au démarrage.
- **Recherche qui lance vraiment** : `calc` trouvé puis lancé (`shell: launched 'calc' from the start menu`, `calc: ready`).

Preuve QEMU : scénario `startmenu933`, captures `/tmp/wc-startmenu933-{reco,fichier,applis,recherche,avant,menu,apres}.png`.
