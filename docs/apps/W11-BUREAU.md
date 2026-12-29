# Bureau Windows 11 — fin de l'anglais et notifications (0.1.741)

Ce document décrit le lot `lang-en` : libellés du bureau et menu contextuel en
anglais, notifications réelles (Bloc-notes, Calculatrice, Mise à jour Windows),
écran de verrouillage cohérent avec la langue, presse-papiers et
annuler/rétablir dans le Bloc-notes et l'Explorateur.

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

### Mise à jour Windows simulée

Le chemin réel de recherche de mise à jour appelle `desktop_notify_update()` :

- version distante plus récente trouvée par `settings_update_poll()` :
  notification `Windows Update` / `Mise à jour Windows`, texte
  `Update available: <version>` / `Mise à jour disponible : <version>` ;
- paquet déjà préparé par `upd_stage_result()` : texte
  `Update ready to install` / `Mise à jour prête à installer`.

La cible de cette notification est un sentinelle (`WIN_TOTAL`) ; le centre de
notifications dessine l'icône de mise à jour et le clic sur la ligne ou sur
l'action du toast ouvre la page 13 des Paramètres. Aucune installation n'est
lancée par la notification.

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

## 6. Scénario QEMU `lang-en`

Scénario : `tools/qemu/qemu-desktop.py`, fonction `run_lang_en_scenario`.
Commande :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.741.iso lang-en
```

Étapes vérifiées sur disque neuf :

1. préparation de `/update.url` vers un serveur HTTP local (`wcweb.py`,
   port 18083, version suivante) et de `/docs/LangClip/source.txt` ;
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
   notification `Windows Update` / `Update available: 0.1.742`, capture du
   toast, clic sur **Open** -> `wm: toast action Windows Update`,
   `wm: notification opened update`, capture de la page Mise à jour ;
8. centre de notifications (5 entrées, capture), **Clear all**, capture vide ;
9. Explorateur : dossier `docs/LangClip`, `source.txt` sélectionné,
   `Ctrl+C/V/Z/Y`, `Ctrl+A`, `Ctrl+X`, captures.

Captures réelles (QEMU 1024x768, regardées) dans `captures/` :

- `lang-en-bureau.png` : bureau anglais (This PC, Documents, Settings, Recycle
  Bin, Calculator, Snipping Tool, etc.) et barre des tâches `ENG` ;
- `lang-en-menu.png` : menu contextuel anglais avec `Refresh` sélectionné ;
- `lang-en-verrouillage.png` : écran de verrouillage anglais avec
  `English (QWERTY)` sélectionné ;
- `lang-en-barre.png` : bureau après déverrouillage, barre `ENG` ;
- `lang-en-bloc-notes.png` : Bloc-notes avec `hello` après le cycle
  presse-papiers et annuler/rétablir ;
- `lang-en-toast-bloc-notes.png` : toast `Notepad` / `Unsaved changes` avec
  bouton `Open` ;
- `lang-en-toast-calculatrice.png` : toast `Calculator` / `Unsaved
  calculations` avec bouton `Open` ;
- `lang-en-calculatrice-ouverte.png` : Calculatrice rouverte par l'action du
  toast (42 affiché) ;
- `lang-en-toast-maj.png` : toast `Windows Update` / `Update available:
  0.1.742` devant Paramètres ;
- `lang-en-maj.png` : page Mise à jour après l'action du toast ;
- `lang-en-notifications.png` : centre de notifications avec les cinq entrées
  (Windows Update, Calculator ×2, Notepad ×2) ;
- `lang-en-notifications-vide.png` : centre vide après `Clear all` ;
- `lang-en-explorateur.png` : explorateur dans `docs/LangClip`, deux fichiers
  sélectionnés, état `Cut: ready to paste`.

## 7. Limites

- Les pages de Paramètres autres que les libellés de navigation et les
  notifications gardent leurs textes français dans certains contenus
  (notamment le corps de la page Mise à jour) ; ce lot couvre le bureau, le
  menu contextuel, les notifications et l'écran de verrouillage.
- L'Explorateur garde quelques libellés français internes (titre de fenêtre,
  panneau de navigation) ; le ruban principal est déjà localisé.
- La notification de mise à jour est simulée par la vraie recherche en ligne
  vers un serveur local ; aucun téléchargement ni redémarrage n'est déclenché
  par le scénario.
- Le bouton `Open` du toast n'est couvert par le scénario que pour la
  Calculatrice et la Mise à jour Windows ; le Bloc-notes utilise le même
  mécanisme de cible.
- Le test `make test-cxx` est vert ; les scénarios QEMU `lang-en`,
  `w11desktop`, `ctxkey11` et `notifpage` ont été rejoués verts sur l'ISO
  construite.
