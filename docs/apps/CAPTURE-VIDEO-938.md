# Outil Capture vidéo (0.1.938, issue #459)

Base : main 0.1.933 (`fbe0b34a`). Version montée à **0.1.938**.

Outil Windows 11 « Capture vidéo » : enregistre une zone fixe de l'écran en
suite d'images RGB24 dans un fichier, début et fin au clavier, durée et nombre
d'images affichés en direct, puis le fichier est relu à l'arrêt pour vérifier
qu'il est valide.

## Code

- `src/kernel/ui/apps/vrecwin.c`, `src/kernel/include/vrecwin.h` : application.
  - Zone fixe `100,100` `160x120`, capturée toutes les 100 ms (10 ticks) avec
    `gfx_read_pixel()` (aucune valeur fixe).
  - Fichier `/Videos/capture.wcap` sur le stockage tmpfs (création du dossier
    `/Videos` si besoin), 60 images maximum (≈ 3,3 Mio, sous la limite de 4 Mio).
  - Format : en-tête 16 octets `WCV1`, largeur, hauteur, octets par pixel (3),
    nombre d'images, intervalle en ms (100), réservé ; puis pour chaque image
    `FRM1`, index u32 little-endian et `160*120*3` octets RGB.
  - Clavier : `R` démarre, `S` arrête, `Q` ferme (arrêt propre si en cours).
  - Affichage : état, images, durée en secondes, octets, fichier, touches.
  - À l'arrêt : en-tête réécrit avec le nombre d'images, puis relecture par
    `tmpfs_read` (en-tête `WCV1`, dimensions, nombre d'images, taille réelle,
    `FRM1` de la première et de la dernière image avec leur index).
  - Journaux : `vrec: opened ...`, `vrec: start ...`, `vrec: frame N ...`,
    `vrec: stop frames=... bytes=... duration_ms=... reason=...`,
    `vrec: verify magic=... width=... height=... bpp=... frames=... bytes=...`,
    `vrec: verify frame0=... index=... last=... index=...`, `vrec: closed ...`.
- `src/kernel/ui/desktop/desktop.c` : `WIN_VREC` (`WIN_FIXED` 34), fenêtre
  440x300 en (420,140), ordre, tirage, clavier, clic, fermeture, tâche,
  `desktop_open_vrec()`, lancement par `vrec` / `capturevideo` (Run, shell,
  menu Démarrer).
- `src/kernel/ui/desktop/startmenu.c`, `i18n.c` : registre des applis
  (`app_vrec` = « Outil Capture vidéo »), icône `WC_ICON_VIDEO_APP`.
- `src/kernel/include/version.h` : 0.1.938, bloc daté.

## Preuve QEMU réelle

Commande :

```
export PATH=/tmp/tc/bin:$PATH \
  QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu \
  LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 tools/qemu/vrec.py windclone-0.1.938.iso /tmp/wc-vrec.png
```

ISO 0.1.938 reconstruite (`make -j4`, 184 582 144 octets), disque neuf,
démarrage UEFI, ouverture par `meta_l-r` puis `vrec`, touche `R`, 2,6 s
d'attente, touche `S`. Sortie réelle (code 0) :

```
vrec: opened zone=100,100 160x120 keys=R start S stop Q close
vrec: start zone=100,100 160x120 format=WCV1 interval_ms=100 file=/Videos/capture.wcap
vrec: frame 1 bytes=57608
vrec: frame 10 bytes=57608
vrec: frame 20 bytes=57608
vrec: stop frames=20 bytes=1152176 duration_ms=2690 reason=key
vrec: verify magic=WCV1 width=160 height=120 bpp=3 frames=20 bytes=1152176
vrec: verify frame0=FRM1 index=0 last=FRM1 index=19
    ok: vrec -> Outil Capture video : R demarre, S arrete, frames=20 duree=2690 ms octets=1152176, fichier /Videos/capture.wcap relu WCV1/FRM1 frames=20
```

Le scénario vérifie : `frames >= 5`, `bytes == 16 + frames * 57608`,
`duration_ms > 0`, l'en-tête relu `WCV1` avec les bonnes dimensions et le bon
nombre d'images, la taille réelle du fichier, et `FRM1` avec les index 0 et
`frames - 1`.

## Limites

- Zone fixe `100,100` `160x120` (pas de sélection libre).
- 60 images maximum (environ 6 s à 10 images/s), format brut RGB24 sans
  compression ; le fichier vit dans tmpfs et disparaît au redémarrage.
- Uniquement `R` / `S` / `Q` au clavier dans la fenêtre.
