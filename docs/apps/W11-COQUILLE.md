# Coquille Windows 11 — recherche de la barre des tâches et dispositions d'ancrage à 3 fenêtres (0.1.905)

Lot coquille 0.1.905, base `main` 0.1.904. Deux manques de la coquille sont
fermés : la recherche de la barre des tâches ne connaissait qu'une table fixe
de cinq applications et ne lançait pas les résultats, et le sélecteur de
dispositions Win+Z ne proposait que deux modèles alors que Windows 11 en
propose quatre.

## 1. Recherche de la barre des tâches sur toutes les applications

- `src/kernel/ui/desktop/startmenu.c` expose désormais la liste des
  applications installées que le menu Démarrer construit déjà à partir de
  `/bin` (plus les applications noyau, sans les commandes Unix seules, sans
  les applications désinstallées, triées par libellé localisé) :
  `startmenu_app_count()`, `startmenu_app_name()` et
  `startmenu_app_label()` (`src/kernel/include/startmenu.h`). La liste suit la
  génération des applications de Paramètres : une désinstallation la
  reconstruit.
- `src/kernel/ui/desktop/desktop.c` (`search_rebuild`) remplace la table fixe
  de cinq entrées (« Invite de commandes », « Paint », « Paramètres »,
  « Bloc-notes », « Explorateur de fichiers ») par la liste complète. La
  requête est comparée au libellé localisé et au nom `/bin`, comme dans le
  menu Démarrer. Chaque résultat garde son icône réelle
  (`window_icon_for(nom, WIN_PROGRAM)`), son libellé et son nom de programme
  dans `search_result_prog[]`.
- Le lancement est réel : Entrée et le clic souris sur un résultat
  d'application appellent `launch_program(nom)`, le même chemin que le menu
  Démarrer et la barre des tâches (fenêtres noyau connues, sinon `/bin` ou le
  shell). Avant, Entrée ne reconnaissait que les cinq noms fixes et le clic
  n'ouvrait que les pages de Paramètres.
- Le panneau de recherche possède désormais le clavier avant la fenêtre
  focalisée : `desktop_search_key()` est appelé au début de
  `desktop_key_char()`. Avant, la saisie partait dans la Calculatrice ou le
  Bloc-notes dès qu'une fenêtre était ouverte, et le panneau restait figé.
- Journaux : `wm: search results N` après chaque reconstruction,
  `wm: search launch <nom>` au lancement. Avec `calc`, trois résultats réels
  sortent : l'application `/bin/calc` (Calculator) puis les fichiers
  `/apps/TinyCalc.exe` et `/bin/calc` ; avec `solitaire`, l'application et
  `/apps/Solitaire.exe`.
- Preuve QEMU : scénario `tasksearch` (`tools/qemu/qemu-desktop.py`) : la
  pastille de recherche ouvre le panneau, la saisie `calc` donne
  `wm: search results 1` (application `/bin/calc` absente de l'ancienne
  table), Entrée émet `wm: search launch calc` puis
  `shell: launched 'calc' from the start menu`. Le panneau est rouvert,
  `solitaire` donne `wm: search results 1`, un clic sur la première ligne
  émet `wm: search launch solitaire` puis
  `shell: launched 'solitaire' from the start menu`.

## 2. Dispositions d'ancrage Windows 11 à 3 fenêtres

- `src/kernel/ui/desktop/desktop.c` ajoute six zones réelles au modèle
  `SNAP_*` : `SNAP_LARGE_LEFT` (volet large 2/3 à gauche),
  `SNAP_SMALL_RT`/`SNAP_SMALL_RB` (deux volets 1/3 empilés à droite),
  `SNAP_SMALL_LT`/`SNAP_SMALL_LB` (deux volets 1/3 empilés à gauche) et
  `SNAP_LARGE_RIGHT` (volet large 2/3 à droite). `snap_rect()` calcule leurs
  rectangles à partir de la même règle que les demi-écrans et les quarts :
  `third = W / 3`, `wide = W - third`, `half = (H - TASKBAR_H) / 2`, ce qui
  partage exactement la largeur et la hauteur sans trou entre les volets.
- Le sélecteur Win+Z (survol du bouton Agrandir ou `Win+Z`) garde ses deux
  premiers modèles et leurs coordonnées, puis affiche les deux modèles à 3
  fenêtres : « 3 fenêtres » avec grand volet à gauche et deux volets empilés à
  droite, puis « 3 fenêtres » avec deux volets empilés à gauche et grand
  volet à droite. Les cellules vont de l'index 6 à 11 ; les journaux restent
  `wm: snap layout <index>`, `wm: snap layout mode 2|3|4` et
  `wm: snap applied <zone> <largeur>x<hauteur> at <x>,<y>` avec les noms
  `large_left`, `small_right_top`, `small_right_bottom`, `small_left_top`,
  `small_left_bottom`, `large_right`.
- Les fenêtres ancrées dans ces zones sont persistées et restaurées comme les
  autres (`w->snap` non nul) ; `Win+Bas` les restaure dans leur rectangle
  flottant.
- Preuve QEMU : scénario `snap3` (`tools/qemu/qemu-desktop.py`) : sur une
  fenêtre Bloc-notes 1024×768, `Win+Z` puis clic sur le grand volet gauche
  donne `wm: snap applied large_left 683x720 at 0,0` ; un second `Win+Z` puis
  clic sur le volet droit haut donne
  `wm: snap applied small_right_top 341x360 at 683,0` ; depuis ce volet, le
  grand volet droit donne `wm: snap applied large_right 683x720 at 341,0` ;
  enfin le volet gauche haut du dernier modèle donne
  `wm: snap applied small_left_top 341x360 at 0,0`. Les scénarios existants
  `snapz`, `lot44win` et `snaplayout` gardent les mêmes coordonnées et les
  mêmes journaux pour les modèles à 2 et 4 fenêtres.
