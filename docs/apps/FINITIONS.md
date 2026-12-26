# Animations et finitions Windows 11 (0.1.565)

Ce lot complète les transitions déjà présentes dans le bureau
(`src/kernel/ui/desktop/desktop.c`) et ajoute une finition animée au menu Démarrer
(`src/kernel/ui/desktop/startmenu.c`). Toutes respectent le réglage « effets
d'animation » (`ui_anim`, basculé par `desktop_set_anim` et journalisé
`wm: animations on/off`).

## Ce qui est animé

| Élément | Durée / effet | Réglage `ui_anim` |
| --- | --- | --- |
| Ouverture de fenêtre | fondu et montée sur 180 ms (`anim_open`, `ANIM_OPEN_TICKS`) | coupé : fenêtre immédiate |
| Réduction / restauration | glissement vers la barre des tâches (`anim_min`) | coupé : immédiat |
| Fermeture de fenêtre | rétrécissement et glissement vers la barre des tâches sur 800 ms (`anim_close`, `ANIM_CLOSE_TICKS`), puis destruction réelle (`close_window_now`) | coupé : fermeture immédiate |
| Menu Démarrer | glissement latéral sur 120 ms (`anim_menu_start`, `ANIM_MENU_TICKS`) | coupé : panneau fixe |
| Survol d'une vignette épinglée du menu Démarrer | le fond arrondi naît au centre et grandit jusqu'aux bords en 100 ms, opacité 45 → 100 % | coupé : fond plein immédiat |
| Appui sur une vignette | journal `wm: startmenu press tile <n> <nom>` puis lancement | inchangé |

Les coins arrondis et les ombres restent cohérents avec le reste du bureau :
rayon `WIN_RADIUS` pour les fenêtres et menus, `gfx_shadow_round` pour l'ombre
portée, rayon 8 pour les vignettes et 4 pour les lignes de survol.

## Journalisation du survol

Le menu Démarrer écrit `wm: startmenu hover <n> <nom>` quand le pointeur entre
sur une vignette et `wm: startmenu hover none` quand il la quitte. Le numéro
suit l'ordre de la grille épinglée (0 = Calculatrice sur une image neuve).

## Limites honnêtes

- La fermeture d'une fenêtre s'anime si les effets d'animation sont actifs
  (`wm: window closing '<titre>'` puis `wm: window closed` après 800 ms). Si
  les effets sont désactivés, la fermeture est immédiate, sans journal de
  transition. Les fenêtres de programme dont le processus se termine sont
  fermées par leur propre chemin (pas d'animation de fermeture).
- L'animation de survol ne concerne que les vignettes épinglées du menu
  Démarrer ; les lignes « Recommandé » et « Les plus utilisées » gardent leur
  surbrillance directe.

## Test automatique

Scénario QEMU `finition11` (`tools/qemu/qemu-desktop.py`) sur l'ISO réelle :

1. ouvre le menu Démarrer par le bouton de la barre des tâches ;
2. place la souris sur la première vignette, attend
   `wm: startmenu hover 0 Calculatrice` et prend une capture après 450 ms
   (fond de survol arrondi visible) ;
3. sort la souris, attend `wm: startmenu hover none` ;
4. clique la vignette, attend `wm: startmenu press tile 0 Calculatrice` puis
   `shell: launched 'calc' from the start menu`.

Capture réelle : `captures/finition-survol.png`.

## Test de la fermeture animée

Scénario QEMU `closeanim11` sur l'ISO réelle : ouvre le Bloc-notes par
Exécuter, clique le bouton fermer, capture la fenêtre en cours de
rétrécissement (`captures/finition-fermeture.png`), puis vérifie
`wm: window closing 'Bloc-notes'` et `wm: window closed`.
