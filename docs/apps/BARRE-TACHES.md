# Barre des tâches Windows 11

Issue #82 — lot applis Windows 11 (6). La barre des tâches reprend la
disposition, les cibles et les journaux de Windows 11. Ce document décrit ce
qui est réel, comment c'est mesuré et ce qui reste simulé.

## Disposition centrée

La barre est une bande acrylique (deux passes de flou + teinte, ou noir uni
avec `ui_contrast`). Le groupe central est centré comme un bloc :

| Élément | Largeur | Rôle |
| --- | --- | --- |
| Démarrer | `TB_BTN` = 44 px | logo, ouvre le menu Démarrer (`wm: start x N`) |
| Pastille de recherche | `TB_SEARCH_W` = 160 px | loupe + « Rechercher » (i18n fr/en), ouvre la recherche (`wm: search opened`) |
| Affichage des tâches | `TB_BTN` = 44 px | bascule des bureaux virtuels |
| Applications et fenêtres | `TB_BTN` = 44 px chacune | épinglés et fenêtres ouvertes, réordonnables par glisser |

`taskbar_group_x()` calcule la position du groupe à partir des largeurs
ci-dessus et journalise `wm: start x N` à chaque changement. Les cibles de
clic (`task_button_at`, `tb_button_index_from_mx`) et le rendu
(`draw_taskbar`) lisent les mêmes constantes : elles ne peuvent pas dériver.

À gauche, le bouton Widgets occupe le reste de la place (jusqu'à 156 px) et
ouvre le panneau Widgets. À droite, la zone de notification garde l'ordre
Windows 11 : chevron des icônes cachées, réseau, volume, batterie (aucune
batterie détectée sur la machine QEMU), langue, horloge et date sur deux
lignes, cloche de notifications avec pastille rouge, bande « Afficher le
bureau ».

## Recherche

- Un clic sur la pastille ouvre le panneau `Recherche` (420×320) centré en
  haut de l'écran ; un second clic le ferme.
- La saisie filtre les applications connues, les pages de Paramètres et les
  fichiers visibles dans le VFS (nom, type, chemin). Haut/Bas déplace la
  sélection, Entrée ouvre le résultat, Échap ferme (`wm: search closed`).
- Limite : la liste des applications cherchables est une table fixe de cinq
  entrées (Invite de commandes, Paint, Paramètres, Bloc-notes, Explorateur de
  fichiers) et non l'archive complète du menu Démarrer.

## Widgets

Le bouton gauche et le panneau acrylique 300×300 existent depuis 0.1.613. Le
contenu est rendu par le moteur HTML interne depuis
`/System/ui/widgets.html` avec trois valeurs réelles lues à chaque image :
heure RTC (`{{time}}`), date RTC (`{{date}}`) et ville météo configurée dans
Paramètres (`{{city}}`, `settings_weather_city()`). La météo affiche
« hors ligne » et l'agenda « aucun événement aujourd'hui » : aucun bulletin
réseau ni magasin d'événements n'existe encore.

## Notifications et horloge

- La cloche ouvre le centre de notifications : dernière notification en
  premier, puis date et grille du mois, lue depuis la RTC (`rtc_now`,
  `rtc_today`, `rtc_month_days`). Un clic sur l'horloge ouvre le panneau
  calendrier/alarmes.
- Clic droit sur l'horloge : menu contextuel « Ajuster la date et l'heure »
  qui ouvre la page Heure et langue des Paramètres. Clic droit sur le volume :
  mélangeur par application.
- `taskbarclock` prouve ces deux chemins sur l'ISO réelle.

## Aperçus au survol

Survoler un bouton de fenêtre ouvre une carte (260×210) avec un aperçu réel
du contenu de la fenêtre (`tb_render_preview`, journaux `wm: tasktip show`,
`wm: thumbnail preview win=`, `wm: thumbnail show`). Cliquer la carte active
ou réduit la fenêtre ; le bouton croix de la carte ferme la fenêtre.

## Validation QEMU

```sh
python3 tools/qemu/qemu-desktop.py windclone.iso w11fid /tmp/w11fid.png
python3 tools/qemu/qemu-desktop.py windclone.iso lot44keys /tmp/lot44keys.png
python3 tools/qemu/qemu-desktop.py windclone.iso taskbarclock /tmp/taskbarclock.png
```

- `w11fid` : Mica/Acrylique réels, menu bureau (Propriétés, Ouvrir dans le
  Terminal), Widgets (ouverture, capture, fermeture au clic extérieur),
  aperçu au survol de la barre des tâches, pastille de recherche (ouverture,
  saisie « note » filtrant sur Bloc-notes et fichiers, capture, Échap).
  Le harnais lit la position du groupe dans le journal (`wm: start x N`) et
  applique la même géométrie que le noyau (`tb_group_w`, `tb_first_app_off`,
  `tb_search_pill_x`).
- `lot44keys` : Alt+Tab avec aperçu réel, Win+D, Win+E, Ctrl+Shift+Esc, Win+L.
- `taskbarclock` : clic droit horloge → Ajuster la date et l'heure, clic droit
  volume → mélangeur par application.

Captures réelles (QEMU 1024×768, ISO 0.1.668) :
`captures/w11-82-widgets.png` (barre avec pastille « Rechercher » + panneau
Widgets), `captures/w11-82-recherche.png` (pastille active + résultats de
recherche « note »), `captures/w11-82-apercu.png` (aperçu de fenêtre au
survol).


## Revalidation 0.1.682 (issue #137)

Le scenario `taskbar682` rejoue sur l'ISO 0.1.682 le survol avec apercu, le clic droit avec liste de taches et epinglage, le centre de notifications, le clic droit horloge et le calendrier. Captures : `captures/w11-682-barre-apercu.png`, `captures/w11-682-barre-jumplist.png`, `captures/w11-682-notifications.png`, `captures/w11-682-centre-notifications.png`.

## Revalidation 0.1.692 (lot 0.1.684, issue #143)

Le lot 0.1.691 (0.1.684) ne modifie pas le rendu de la barre des taches. Les apercus au survol, la jumplist, la cloche, le centre de notifications, l'horloge et le calendrier restent ceux revalides en 0.1.682 (`taskbar682`). Les nouveaux boutons To Do, Telephone, Contacts et Camera restent lancables depuis la barre et Executer ; les preuves de ce tour sont les scenarios `contacts684`, `phone684`, `todo684`, `camera684` et les captures `captures/w11-684-*.png`.

## Finitions 0.1.748 (issue #187)

Le scenario `taskbar743` rejoue le regroupement de fenetres (deux puis trois
fenetres `hello` sur un seul bouton, `wm: tasktip group N hello`), l'apercu au
survol avec le titre reel de la fenetre focalisee (`wm: thumbnail show hello`),
le clic droit avec liste de taches et jumplist, la zone de notification
(cloche, clic droit horloge, calendrier) et le clic milieu sur un bouton de
la barre qui ouvre une nouvelle instance du programme
(`wm: taskbar middle open hello`, troisieme fenetre `hello`). L'apercu groupe
suit desormais n'importe quel membre focalise du groupe, plus seulement
l'Explorateur. Captures : `captures/w11-748-taskbar-apercu.png`,
`captures/w11-748-taskbar-jumplist.png`,
`captures/w11-748-taskbar-notifications.png`,
`captures/w11-748-taskbar-calendrier.png`. `taskbar682` reste vert sur l'ISO
0.1.743.

## Fidélité Windows 11 — 0.1.808

Le menu du clic droit sur une icône de la barre des tâches (application
épinglée ou bouton de fenêtre) propose maintenant trois actions : **Ouvrir une
nouvelle fenêtre**, **Épingler / Désépingler de la barre des tâches** et
**Fermer la fenêtre**. La première ligne (`wm: jumplist action new`) ouvre une
seconde fenêtre Explorateur réelle (`explorer window new 2`) pour Explorer, ou
relance le programme via le lanceur partagé pour les autres applications. Les
lignes Épingler et Fermer gardent leurs coordonnées et leurs journaux
(`wm: jumplist action pin|unpin|close`). Le survol de l'icône montre toujours
l'infobulle et l'aperçu réel de la fenêtre (`wm: tasktip show`,
`wm: thumbnail preview win=`), le bouton Démarrer reste centré et l'horloge de
la zone de notification ouvre toujours le calendrier (`wm: calendar opened`).
Scénario QEMU `w11fid804` et captures `docs/screenshots/w11-0.1.808-*.png`.

## Fidélité Windows 11 — 0.1.867

- **Jumplist au clavier** : le menu du clic droit sur une icône de la barre
  des tâches se pilote maintenant sans souris : flèches haut/bas pour
  parcourir le groupe de fenêtres, les fichiers récents puis les trois
  actions (surlignage réel de la ligne sélectionnée), Entrée pour activer,
  Échap pour fermer. Les actions reprennent exactement celles du clic
  souris (`tb_ctx_activate`) : `wm: taskgroup pick <titre>`,
  `wm: jumplist recent open <fichier>`, `wm: jumplist action new|pin|unpin|close`.
  Journaux clavier : `wm: jumplist select <n>`,
  `wm: jumplist key activate <n>`, `wm: task button menu`, puis
  `wm: jumplist closed` à l'Échap. Le menu se ferme aussi par tout autre
  raccourci ou clic extérieur, comme les autres menus.
- **Liens rapides Win+X** : le panneau (272 px, 8 lignes de 34 px, ancré en
  bas à gauche au-dessus de la barre des tâches, séparateurs et icônes réelles)
  propose Terminal, Explorateur de fichiers, Rechercher, Paramètres,
  Gestionnaire des tâches, Réseau, Affichage et Arrêter ou se connecter.
  Clavier (flèches, Entrée, Échap) et souris. Journaux : `wm: shortcut Win+X`,
  `wm: hotkey win-x`, `wm: quicklink opened`, `wm: quicklink select <n>`,
  `wm: quicklink key activate <n>`, `wm: quicklink click <n>`,
  `wm: quicklink action ...`, `wm: quicklink cancel`, `wm: quicklink closed`.
- **Scénario QEMU `w11fid867`** et captures
  `docs/screenshots/w11-0.1.867-*.png`. Le bouton Démarrer utilise la vraie
  icône `WC_ICON_START` (24 px, `resources/icons/free/start/start.ico`).

## Fidélité Windows 11 — 0.1.872

- **Écran « Arrêter ou se connecter »** : le choix correspondant de Win+X
  ouvre une carte 560×536 centrée sur voile sombre avec la liste des comptes
  (avatar, nom, badge « Session actuelle ») et quatre boutons : Changer
  d'utilisateur, Arrêter, Redémarrer, Annuler. Clavier (flèches sur les
  comptes puis les boutons, Entrée, Échap) et souris. Journaux :
  `wm: power screen opened accounts=N selected=<nom>`,
  `wm: power screen accounts ...`, `wm: power screen select <i> <nom>`,
  `wm: power screen focus <i> <libellé>`,
  `wm: power screen switch user <nom>`, `wm: power screen cancel|closed`.
  Scénario `power870` ; captures `captures/w11-872-power-*.png`.

## Validation 0.1.766 (issue #201)

Le scenario `taskbar766` couvre sur l'ISO 0.1.766 : fenetre Explorateur reduite
au clic sur son bouton puis restauree (`wm: window restored from taskbar`),
epinglage du Bloc-notes depuis le menu Demarrer relu et relance apres
redemarrage (`wm: taskbar app restored note`, `wm: taskbar app launch note`),
fuseau Europe/Paris applique a l'horloge (`wm: taskbar clock tz offset 60`,
persiste), historique du centre de notifications restaure (`notif: restored N`,
panneau rouvert par la cloche). Captures : `captures/w11-766-taskbar-reduite.png`,
`captures/w11-766-taskbar-restauree.png`,
`captures/w11-766-taskbar-fuseau.png`,
`captures/w11-766-taskbar-notifications.png`,
`captures/w11-766-taskbar-historique.png`,
`captures/w11-766-taskbar-epingle.png`. `taskbar743` et `taskbar682` restent
verts sur l'ISO 0.1.766.

## Lot coquille 0.1.936 (issue #439)

La barre des taches et les fenetres sont completees par des effets reels,
prouves par captures avant/apres sur l'ISO 0.1.936.

- **Magnetisme entre fenetres** : pendant le glisser d'une fenetre flottante,
  ses bords sont attires (seuil 12 px) sur les bords d'une autre fenetre visible
  (coller a gauche/droite/haut/bas ou aligner). Les bords de l'ecran restent
  prioritaires pour les dispositions Aero Snap. Journal
  `wm: snap magnet win=<id> other=<id> x=<x> y=<y>`.
- **Apercu au survol** : la carte de la barre des taches montre l'image reelle
  de la fenetre (rendu `wm: thumbnail preview win=<id> w=<l> h=<h>`, carte
  `wm: tasktip show <titre>`), pas une icone generique.
- **Animations** : ouverture (`wm: open anim start win=<id>`), fermeture
  (`wm: window closing` puis reduction), reduction (glissade vers la barre) et
  agrandissement/restauration (morphisme du rectangle sur 220 ms,
  `wm: max anim start from=... to=...`, `wm: max anim done`). Correction reelle :
  la reduction avance desormais a chaque image et efface `anim_min` a la fin,
  sinon un clignotement de curseur pouvait laisser la fenetre peinte.
- **Raccourcis Windows ajoutes** : `Win+Espace` bascule la disposition du
  clavier (AZERTY/QWERTY, journal `wm: lang ...`), `Win+Home` minimise les
  autres fenetres en gardant l'active (`wm: windows minimized others=N`),
  `Win+Ctrl+Gauche/Droite` change de bureau virtuel (corrige : les fleches
  agrandies etaient auparavant capturees par Aero Snap avant le bureau virtuel),
  et `Win+Impr.ecran` capture tout l'ecran (`snipping: saved ...`).
- **Batterie** : aucun pilote ACPI batterie dans le noyau, donc l'affichage
  reste honnete (« Aucune batterie detectee », icone absente). Aucune valeur
  inventee n'est ajoutee.

Preuve QEMU sur l'ISO reconstruite 0.1.936
(sha256 `16c8d6ea2b3ef350fd51aa1af05024897a094852ed9bf7c2efb04d0482d158b9`) :

```sh
PATH=/tmp/bin:$PATH timeout 285 python3 tools/qemu/qemu-desktop.py windclone.iso winshell931 /tmp/wc-winshell931-final.png
ok: winshell931 -> apercu reel au survol, magnetisme entre fenetres, animations ouverture/fermeture/reduction/agrandissement avec captures avant/apres, Win+Space/Win+Home/Win+Ctrl+bureaux/Win+PrintScreen
```

Captures avant/apres (QEMU 1024x768, memoire 768 Mo car l'initrd de main
contient `rootfs/tmp/lot23big.txt`) : `/tmp/wc-winshell931-avant.png`,
`open-after.png`, `preview.png`, `magnet-before.png`, `magnet-after.png`,
`maximize-before.png`, `maximize-after.png`, `minimize-before.png`,
`minimize-after.png`, `close-before.png`, `close-after.png`, et les images
intermediaires `*-mid.png`. Ecarts moyens RVB mesures : ouverture 60,95,
magnetisme 22,31, agrandissement 36,16, reduction 32,03, fermeture 59,17.

