# Screenshots

All PNG files named `*-<version>.png` are real QEMU framebuffer captures of the
WindClone ISO built from the `main` branch at that version. They are driven with
real PS/2 mouse and keyboard input through
[`tools/shots/readme-shots.py`](../../tools/shots/readme-shots.py), the same
monitor/QMP path as `tools/qemu/qemu-desktop.py`. They are not mock-ups.

## README set — version 0.1.781

Built from commit `a45474bd` (source version `0.1.781`) and captured with
`python3 tools/shots/readme-shots.py all`. Screen size is 1024×768, default
account `user`, local date 29/12/2026.

| File | What it shows |
|---|---|
| `desktop-0.1.781.png` | Windows 11-style desktop: Bloom wallpaper, desktop icons (This PC, Documents, Settings, Browser, Recycle Bin, Installer WindClone, apps and games) and the taskbar. |
| `start-menu-0.1.781.png` | Start menu open on the pinned apps grid, with search, user and power controls. |
| `explorer-0.1.781.png` | File Explorer open on the user folders, with the navigation pane, address bar, ribbons and file list. |
| `settings-0.1.781.png` | Settings, Personalization page: wallpaper, accent colour, icon size, effects, light/dark theme, interface size and additional images. |
| `powershell-0.1.781.png` | Windows Terminal with a second tab in the PowerShell profile: `Write-Output "WindClone PowerShell"` and `Get-Process` output. |
| `browser-github-0.1.781.png` | Browser showing `https://github.com/cameleonnbss/windclone` over HTTPS with a verified certificate (TLS 1.2, 15 roots). |
| `browser-wikipedia-0.1.781.png` | Browser showing `https://fr.wikipedia.org/wiki/Windows_11` over HTTPS, scrolled into the table of contents and article header. |
| `wincraft-0.1.781.png` | WinCraft in a Solo world: 3D terrain, crosshair, hotbar, hearts, hunger and XP bar. |
| `doom-0.1.781.png` | DOOM (doomgeneric with the Freedoom IWAD) in E1M1: first-person view, pistol and status bar (health, ammo, armor). |

The capture script needs a built ISO (`make`) and QEMU:

```bash
python3 tools/shots/readme-shots.py all
```

Choose one session with `a` (desktop, Start menu, Explorer, Settings,
PowerShell), `b` (browser), `c` (WinCraft) or `d` (DOOM).

## Jeux et correctifs visuels (0.1.783)

Captures reelles prises dans QEMU (1024×768). WinCraft : harnais
`tools/tests/wincraft-test.py` et outil `tools/shots/wincraft-docs-shots.py`.
Defauts visuels : scenarios `clock743`, `camera743` et `find` de
`tools/qemu/qemu-desktop.py` sur l'ISO 0.1.783.

| File | What it shows |
|---|---|
| `wincraft-menu-titre.png` | WinCraft title screen: logo, Solo / Options / Quitter over the 3D panorama. |
| `wincraft-monde-3d.png` | WinCraft Solo world in 3D: terrain, trees, chest, ore, water, crosshair, hearts, hunger and hotbar. |
| `wincraft-inventaire.png` | WinCraft inventory: 2×2 grid, storage rows, hotbar, crafted planks and sticks. |
| `wincraft-etabli-crafting.png` | WinCraft crafting table screen: 3×3 grid, result slot, storage, with a recipe in place. |
| `wincraft-four.png` | WinCraft furnace screen: input, fuel and output slots. |
| `wincraft-coffre.png` | WinCraft chest screen: 27 storage slots. |
| `defaut-barre-titre-avant-horloge.png` | Before the fix: colored noise in the Mica band above the Clock title bar. |
| `defaut-barre-titre-apres-horloge.png` | After the fix (`gfx_local_backdrop` low-resolution interpolation): smooth title bar above the Clock window. |
| `defaut-barre-titre-avant-camera.png` | Before the fix: colored noise above the Camera title bar. |
| `defaut-barre-titre-apres-camera.png` | After the fix: smooth title bar above the Camera window. |
| `defaut-fenetres-find-avant.png` | Before the fix: six `find` program windows stacked in cascade when `find` runs from the terminal. |
| `defaut-fenetres-find-apres.png` | After the fix: `find`, `sort` and `fc` print in the terminal; no extra window is opened. |

## Older captures

The other PNG files in this folder are historical captures from earlier beta
sets (games, icons, notification area, Unix tools, browser pages, installer and
so on). They are kept for reference and are not used by the current README.

## Jeux 0.1.796 : fin de niveau WinCraft, cycle jour/nuit

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.796.

| File | What it shows |
|---|---|
| `wincraft-fin-niveau1.png` | WinCraft end-of-level screen, level 1: "NIVEAU TERMINÉ", "Niveau 1  Minerai de diamant : 1/1", buttons "Niveau suivant" and "Retour au titre". |
| `wincraft-fin-niveau2.png` | WinCraft end-of-level screen, level 2, fresh world after "Niveau suivant": 2/2 diamond ores. |
| `wincraft-cycle-night.png` | WinCraft at night after `/time set night`: night lighting, lava, sharp pixel text. |
| `wincraft-cycle-day.png` | WinCraft back to day after `/time set day` (the zombie's hurt flash is still fading). |
| `doom-e1m3.png` | DOOM in E1M3 after the E1M2 intermission (level transition test). |

## Jeux 0.1.798 : sortie E1M2 en marche, flash de degat, niveau 3

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.798.

| File | What it shows |
|---|---|
| `wincraft-cycle-day.png` | WinCraft back to day after `/time set day`, recapture: the zombie's red hurt flash is gone (it now fades in 0.3 s of real time and is drawn only in play/pause). |
| `wincraft-fin-niveau3.png` | WinCraft end-of-level screen, level 3: "NIVEAU TERMINÉ", "Niveau 3  Minerai de diamant : 3/3", reached after level 1 -> 2 -> 3 and a saved reload. |
| `doom-intermission.png` | DOOM's real end-of-level screen (Freedoom "COMMUNICATIONS CENTER — FINISHED", kills/items/secret/time) after walking to the E1M2 exit switch and pressing Space on it. |

## Jeux 0.1.803 : redstone, selection de monde, squelettes et araignees

Captures reelles de QEMU (1024×768) sur l'ISO publiee v0.1.803.

| File | What it shows |
|---|---|
| `wincraft-0.1.803-titre.png` | Title screen with the new "Mondes" button under Quitter. |
| `wincraft-0.1.803-mondes.png` | World selection screen: saved world "demo" listed with its Supprimer button, name field and Creer / Retour buttons. |
| `wincraft-0.1.803-redstone.png` | Redstone rig with the lever ON: redstone torch unlit, iron door open. |
| `wincraft-0.1.803-redstone-off.png` | Same rig with the lever OFF: redstone torch lit (red head), iron door closed. |
| `wincraft-0.1.803-squelette.png` | Skeleton spawned 3 blocks ahead (/mob skeleton 3). |
| `wincraft-0.1.803-araignee.png` | Spider spawned 2 blocks ahead (/mob spider 2). |
| `wincraft-0.1.803-nuit.png` | Night after /time set night: hostile mobs and night lighting. |

## Jeux 0.1.804 : Doom a la souris, sauvegarde rapide, campagne E1M3 -> E1M5

Captures reelles de QEMU (1024×768) sur l'ISO 0.1.802 (version 0.1.804 apres rebase sur main 0.1.803).

| File | What it shows |
|---|---|
| `doom-e1m4.png` | DOOM in E1M4 after the E1M3 intermission (campaign continues past E1M3, real exit switch of E1M3). |
| `doom-options-souris.png` | DOOM Options screen opened with a mouse left click in the pause menu (mouse in menus). |

## Fidélité Windows 11 0.1.808 : menus, propriétés, barre des tâches, fenêtres, raccourcis

Captures réelles de QEMU (1024×768, QEMU std VGA) sur l'ISO 0.1.808, produites par le scénario `w11fid804` (`tools/qemu/qemu-desktop.py`).

| File | What it shows |
|---|---|
| `w11-0.1.808-menu-contextuel-fichier.png` | Point 1 : menu contextuel d'un fichier du bureau avec les 8 entrées Ouvrir, Ouvrir avec, Renommer, Copier, Couper, Coller, Supprimer, Propriétés. |
| `w11-0.1.808-proprietes-fichier.png` | Point 2 : propriétés de `fichier804.txt` (nom, type, emplacement, taille, date, attributs), onglets Général/Détails/Sécurité et boutons Annuler/OK ; le scénario vérifie ensuite Détails, OK puis Annuler. |
| `w11-0.1.808-barre-taches.png` | Point 3 : clic droit sur l'icône Explorateur de la barre des tâches : Ouvrir une nouvelle fenêtre, Épingler, Fermer la fenêtre. |
| `w11-0.1.808-barre-taches-apercu.png` | Point 3 : survol de l'icône Explorateur montrant l'aperçu réel de la fenêtre ; la 2e instance ouverte par « Ouvrir une nouvelle fenêtre » est derrière. |
| `w11-0.1.808-barre-taches-calendrier.png` | Point 3 : clic sur l'horloge de la zone de notification ouvrant le panneau calendrier/notifications. |
| `w11-0.1.808-fermeture-confirmation.png` | Point 4 : bouton fermer d'un document non enregistré (Bloc-notes) demandant confirmation Enregistrer/Ne pas enregistrer/Annuler, après double-clic maximiser/restaurer et snap au bord gauche. |
| `w11-0.1.808-raccourcis-paint.png` | Point 5 : Paint après Ctrl+Z (annulation), Ctrl+C/X/V (copier/couper/coller la sélection) et Ctrl+S (enregistrement), avec le disque selectionne ; le scénario enchaine aussi Win, Win+E, Win+D, Win+L, Alt+F4, Alt+Tab et la confirmation de fermeture Paint. |

## Jeux 0.1.809 : WinCraft sans niveaux, titre Minecraft, monde par graine, pioches

Captures reelles QEMU sur l'ISO 0.1.809 de travail, essai `wincraft-worlds-test.py` 22 PASS / 0 FAIL.

| File | What it shows |
|---|---|
| `wincraft-0.1.809-titre.png` | Title screen: scrolling panorama, tilted yellow splash, buttons Solo / Multijoueur / Options / Quitter (Minecraft order). |
| `wincraft-0.1.809-monde-graine.png` | "Mondes" screen with the new-world form: name "alpha", seed field "4242" focused (white frame), Creer, Retour. |
| `wincraft-0.1.809-mondes.png` | Saved worlds list after the seeded world is created. |
