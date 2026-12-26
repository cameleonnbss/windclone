# Crédits et licences / Credits and licences

WindClone est publié sous licence MIT (voir `LICENSE`). Ce fichier liste les
œuvres tierces et les créations maison qui composent les jeux.

## WinCraft

WinCraft est un jeu original de WindClone. Il s'inspire des mécaniques de jeu
de survie voxel (blocs, fabrication, mobs, jour/nuit) mais **aucun fichier de
Mojang ou de Microsoft n'est utilisé** : ni texture, ni son, ni code, ni nom de
fichier d'asset. Tous les contenus sont générés par notre propre code.

| Contenu | Origine | Licence |
| --- | --- | --- |
| Code du moteur (`src/kernel/wincraft.c`), du monde, du rendu, des mobs, du son et de la sauvegarde | Équipe WindClone, écrit pour ce dépôt | MIT |
| Interface et écrans (`src/kernel/wincraft_ui.cpp`), règles (`src/kernel/wincraft_logic.hpp`) | Équipe WindClone, écrit pour ce dépôt | MIT |
| Textures 16×16 (45 tuiles, lave comprise : herbe, terre, pierre, sable, bois, feuilles, minerais, table, four, coffre, torche, verre, brique, neige, glace, cactus, laine, livres, TNT, citrouille…) | Générées par programme au démarrage (`build_textures` dans `wincraft.c`) | MIT |
| Sprites des mobs (creeper, zombie, squelette, araignée, vache, cochon, poule, mouton, villageois) | Générés par programme (`build_mob_sprites` dans `wincraft.c`) | MIT |
| Icônes d'objets et de blocs, panorama défilant du menu titre (512×256), carte des nuages | Générées par programme dans `wincraft.c` | MIT |
| Bruitages (casser, poser, dégât, explosion, fabrication, clic, mob, manger, flèche) | Synthèse carrée/bruit par programme (`sfx` dans `wincraft.c`) | MIT |
| Musique douce (boucle pentatonique de 12 s, triangle, PCM 8 bits) | Composée et générée par programme (`build_music` dans `wincraft.c`) | MIT |
| Icône d'application dans le menu Démarrer (`WC_ICON_WINCRAFT_APP`) | Glyphe Segoe Fluent 0xE7FC (manette) rastérisé par `tools/mkicons.py` | MIT (police : glyphes Segoe Fluent, Microsoft, utilisés comme dans le reste du bureau) |

« Minecraft » est une marque de Mojang Synergies AB. WindClone n'est ni affilié
ni approuvé par Mojang ou Microsoft.

## DOOM

(à compléter à l'étape DOOM : doomgeneric, licence GPL-2.0, et freedoom, licence
BSD modifiée — voir `docs/DOOM.md`.)

## Polices et icônes du bureau

Voir les crédits généraux du bureau dans `ICONS.md` et `docs/`.
