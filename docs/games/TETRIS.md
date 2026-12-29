# Tetris

Tetris est un jeu de blocs maison de WindClone, dans une fenêtre Windows 11 :
icône libre Fluent UI System Icons (blocs tombants « Tetris App », MIT,
recolorés en bleu d'accent pour rester lisibles sur la barre sombre) sur le
bureau, dans la barre des tâches et dans le menu Démarrer,
lancement par l'icône du bureau, par la recherche du menu Démarrer (« tetris »),
par la commande `tetris` du terminal ou par la boîte Exécuter.

## Règles

- Grille 10 × 20, les 7 tétrominoes (I, O, T, S, Z, J, L), sac de 7 pièces
  mélangé (chaque pièce sort une fois par sac), générateur à graine temporelle.
- Chute automatique : 1 s au niveau 1, 8 ticks de moins par niveau (minimum
  80 ms) ; niveau = 1 + lignes / 10.
- Lignes : 100 / 300 / 500 / 800 points × niveau pour 1 / 2 / 3 / 4 lignes.
- Rotation horaire dans la boîte 4×4 avec décalage d'un côté si elle bute ;
  le O ne tourne pas.
- Fin de partie quand une pièce neuve ne peut pas apparaître ; R relance.

## Commandes

| Touche | Action |
| --- | --- |
| Flèches gauche / droite (ou Q / D, A / D) | Déplacer la pièce |
| Flèche bas (ou S) | Descendre d'une case |
| Flèche haut (ou Z, W) | Tourner |
| Espace | Chute immédiate (pose la pièce) |
| P ou Échap | Pause / reprendre |
| R | Recommencer |
| Croix de la fenêtre | Fermer et revenir au bureau |

## Fichiers

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/games/tetris.c` | Règles, clavier, dessin (grille, pièce, aperçu, score, aide, pause, fin de partie) |
| `src/kernel/include/tetris.h` | API C pour le bureau (`tetris_open`, `tetris_frame`, `tetris_draw`, `tetris_close`…) |
| `src/kernel/ui/desktop/desktop.c` | Fenêtre `WIN_TETRIS` (400×600), icône du bureau (268,586), boucle d'image (`tetris_frame` quand la fenêtre a le focus), clavier brut |
| `src/kernel/ui/desktop/startmenu.c`, `src/kernel/ui/desktop/shell.c`, `src/kernel/include/desktop.h` | Entrée du menu Démarrer, commande `tetris` |
| `tools/assets/mkfreeicons.py`, `tools/assets/mkicons.py` | Icône `WC_ICON_TETRIS_APP` : blocs tombants Fluent UI System Icons (MIT, Microsoft, `ic_fluent_tetris_app_48_filled.svg`, commit `acc9fdaa`), remplis en `#0078D4` au lieu de `#212121` ; SVG source et `LICENSE` dans `resources/icons/free/fluentui/` |
| `tools/tests/games-test.py` | Test de bout en bout dans QEMU (Tetris + Solitaire) |
| `tools/tests/games-save-test.py` | Test QEMU sauvegardes disque + redémarrage (3 jeux) |

Le clavier passe par l'anneau de codes bruts (`keyboard_take_raw`, le même que
DOOM) : chaque appui est pris même entre deux images du bureau. Le plateau se
redessine à 20 Hz tant que la fenêtre est ouverte. Le journal série note
`tetris: opened`, `tetris: started`, `tetris: lock score=N lines=N`,
`tetris: clear K ...`, `tetris: level N`, `tetris: paused`, `tetris: resumed`,
`tetris: restart score=0`, `tetris: game over ...`, `tetris: closed`.

## Plein écran et perte de focus (0.1.590)

Alt+Entrée (ou F11) met la fenêtre Tetris en plein écran simulé (rect
0,0 1024×768, taskbar masquée) ; un second appui restaure le rect d'origine.
La perte de focus (`tetris_focus_lost`) vide l'anneau de codes bruts, met le
jeu en pause s'il était en cours et journalise `tetris: focus lost paused` ou
`tetris: focus lost` ; le bureau sort alors du plein écran et journalise
`wm: game focus lost`. Les clics en plein écran sont routés vers
`tetris_click` avec le rect plein écran.

## Scores et sauvegarde disque (0.1.592)

Le score augmente de 1 point par case en descente douce (flèche bas / S) et
de 2 points par case en chute libre (Espace). Le panneau affiche Score, Niveau,
Lignes et Record. Le record et les lignes du record sont écrits dans
`/tetris.save` sur le disque persistant (`best=N`, `lines=N`) à la fermeture,
autour d'un game over, via `vfs_open_flags`, `vfs_write`, `disk_save()` ; ils
sont relus à l'ouverture. Journal : `tetris: save loaded best=N lines=N`,
`tetris: save best=N lines=N on close`. Test : `tools/tests/games-save-test.py`
(partie réelle, fermeture, redémarrage sur le même disque). Capture :
`captures/tetris-lot4.png`.

## Tests

```sh
python3 tools/tests/games-test.py windclone.iso     # E2E QEMU (~2 min)
python3 tools/tests/games-save-test.py windclone.iso # sauvegarde + redémarrage (~3 min)
python3 tools/tests/gameinput-test.py windclone.iso # plein écran, focus (~2 min)
```

Le test ouvre Tetris depuis l'icône du bureau, déplace et tourne une pièce,
pose trois pièces à la touche Espace, met en pause avec P, reprend, relance
avec R, ferme par la croix ; puis relance Tetris depuis la recherche du menu
Démarrer. Captures : `captures/tetris-01-jeu.png`, `captures/tetris-02-pause.png`.

## Licence

MIT. Voir `docs/CREDITS.md`.
