# Solitaire

Solitaire (patience Klondike) est un jeu de cartes maison de WindClone, dans une
fenêtre Windows 11 : vraie icône Windows `solitaire.ico` du pack
HaydenReeve/WindowsIcons (`resources/icons/windows/applications/solitaire.ico`,
artwork Microsoft) sur le bureau, dans la barre des tâches et dans le menu
Démarrer, lancement par l'icône du bureau, par la recherche du menu Démarrer
(« solitaire »), par la commande `solitaire` du terminal ou par la boîte
Exécuter.

## Règles

- 52 cartes, 4 couleurs (P pique, C cœur, D carreau, T trèfle ; cœurs et
  carreaux en rouge), mélange de Fisher-Yates à graine temporelle.
- Distribution : 7 colonnes (1 à 7 cartes, la première face visible de chaque
  colonne est la dernière posée), 24 cartes dans la pioche.
- Pioche : un clic retourne une carte vers la pile de rebut ; pioche vide, un
  clic remet le rebut dans la pioche.
- Clic sur une carte visible : elle est sélectionnée (une suite entière pour
  une colonne). Clic sur une colonne : la sélection y descend si la carte
  posée est de rang juste supérieur et de couleur opposée (un Roi seul sur une
  colonne vide). Clic sur une fondation (P, C, D, T) : la carte y monte si
  c'est l'As ou le rang suivant de sa couleur. Un second clic sur la même
  carte (ou Échap) annule la sélection.
- La carte découverte sous une pile retournée se retourne ; la partie est
  gagnée quand les 4 fondations sont au Roi.

## Commandes

| Action | Effet |
| --- | --- |
| Clic sur la pioche | Retourner une carte / recycler le rebut |
| Clic sur une carte visible, puis sur une colonne ou une fondation | Déplacer |
| Double-clic sur la carte du rebut ou sur la carte haute d'une colonne | Envoyer directement vers la fondation (seuil 300 ms) |
| Clic sur la même carte, Échap ou Z | Annuler la sélection |
| N | Nouvelle partie |
| Flèches gauche / droite | Déplacer le curseur clavier sur la ligne du haut (pioche, rebut, 4 fondations) ou entre les colonnes |
| Flèches bas / haut | Descendre dans une colonne (carte face visible), remonter puis revenir à la ligne du haut |
| Entrée ou Espace | Cliquer sur la cible sous le curseur (piocher, sélectionner, poser) |
| D | Piocher une carte |
| F | Envoyer la carte sélectionnée (ou la carte sous le curseur) vers sa fondation |
| Croix de la fenêtre | Fermer et revenir au bureau |

Le curseur clavier (0.1.783) suit la disposition d'une fenêtre Windows :
ligne du haut = pioche, rebut, les 4 fondations ; en dessous, les colonnes 1 à
7. Un cadre bleu entoure la carte visée (ou la carte haute d'une colonne) et
`N` remet le curseur sur la pioche. Les actions passent par les mêmes fonctions
que la souris et journalisent `solitaire: select/deselect/move/foundation/draw`.

## Fichiers

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/games/solitaire.c` | Règles, clics, dessin (cartes, pioche, rebut, fondations, colonnes, écran de victoire) |
| `src/kernel/include/solitaire.h` | API C pour le bureau (`solitaire_open`, `solitaire_click`, `solitaire_key`, `solitaire_draw`, `solitaire_close`) |
| `src/kernel/ui/desktop/desktop.c` | Fenêtre `WIN_SOLITAIRE` (640×640), icône du bureau (508,28), clic routé au jeu, Échap = annuler la sélection |
| `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/shell.c`, `src/kernel/include/desktop.h` | Entrée du menu Démarrer, commande `solitaire` |
| `tools/assets/mkicons.py` | Icône `WC_ICON_SOLITAIRE_APP` : vraie icône Windows `solitaire.ico` (`resources/icons/windows/applications/solitaire.ico`, artwork Microsoft) ; plus de recréation libre |
| `tools/tests/games-test.py` | Test de bout en bout dans QEMU (Tetris + Solitaire) |
| `tools/tests/games-save-test.py` | Test QEMU sauvegardes disque + redémarrage (3 jeux) |

Le journal série note `solitaire: opened`, `solitaire: dealt stock=24`,
`solitaire: draw waste=1 stock=23`, `solitaire: recycle ...`,
`solitaire: select N` / `select waste`, `solitaire: deselect`,
`solitaire: move N col=C`, `solitaire: foundation R`, `solitaire: won ...`,
`solitaire: closed`.

## Plein écran et perte de focus (0.1.590)

Alt+Entrée (ou F11) met la fenêtre Solitaire en plein écran simulé (rect
0,0 écran entier, taskbar masquée) ; un second appui restaure le rect exact.
Les clics en plein écran sont routés vers `solitaire_click` avec les
coordonnées client plein écran (ex. pioche à 82,60). La perte de focus
(`solitaire_focus_lost`) annule la sélection, vide l'anneau de codes bruts et
journalise `solitaire: focus lost` ; le bureau sort du plein écran
(`wm: fullscreen off`, `wm: game fullscreen off`, `wm: game focus lost`).

## Scores et sauvegarde disque (0.1.592)

Score : +1 par carte retournée de la pioche, +5 par carte déplacée vers une
colonne, +10 par carte posée sur une fondation. Score et Record sont affichés
en bas de la fenêtre. `/solitaire.save` sur le disque persistant contient
`score=N`, `best=N`, `games=N`, `wins=N` ; il est écrit à la fermeture et à la
victoire (`vfs_open_flags`, `vfs_write`, `disk_save()`) et relu à l'ouverture.
Journal : `solitaire: save loaded best=N games=N wins=N`, `solitaire: save
score=N best=N games=N wins=N on close`. Test : `tools/tests/games-save-test.py`
(tourner 3 cartes, fermer, redémarrer sur le même disque). Capture :
`captures/solitaire-lot4.png`.

## Tests

```sh
python3 tools/tests/games-test.py windclone.iso     # E2E QEMU (~2 min)
python3 tools/tests/games-save-test.py windclone.iso # sauvegarde + redémarrage (~3 min)
python3 tools/tests/gameinput-test.py windclone.iso # plein écran, focus (~2 min)
```

Le test ouvre Solitaire depuis l'icône du bureau, vérifie la distribution,
retourne une carte de la pioche, sélectionne et relâche la carte visible de la
première colonne, essaie la carte du rebut sur une fondation, distribue une
nouvelle partie avec N, ferme par la croix. Captures :
`captures/solitaire-01-jeu.png`, `captures/solitaire-02-selection.png`.

## Licence

MIT. Voir `docs/CREDITS.md`.
