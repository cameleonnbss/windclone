# Outil Capture vidéo v2 (0.1.939, issue #461)

Suite de la version 0.1.938 (PR #460, issue #459). Base : branche
`freebuff/vidcapture-0.1.938`. Version montée à **0.1.939**.

## Ce qui change

- **Zone choisie à la souris** : la fenêtre affiche un plan d'écran (220x165)
  aux dimensions réelles de l'écran. Deux clics dans ce plan définissent les
  coins de la zone (journal `vrec: zone anchor ...` puis
  `vrec: zone x=... y=... w=... h=...`). `C` remet la zone par défaut
  `100,100 160x120`. Bornes : 16 pixels minimum, 640x480 maximum, recadrage
  aux bords de l'écran.
- **Plus de limite de 60 images** : la capture continue toutes les 100 ms
  (10 ticks) jusqu'à `S` (plafond de format : 65 535 images). Chaque image
  est écrite au fil de l'eau dans le fichier.
- **Fichier sur le disque** : `/Videos/capture.wcap` est ouvert et écrit par
  le VFS (`vfs_open_flags`, `vfs_write`), l'en-tête est réécrit à l'arrêt
  (`vfs_seek`), puis `disk_save()` écrit le stockage sur le disque. Au
  lancement, l'outil relit le fichier présent et journalise
  `vrec: disk file bytes=... magic=WCV1 width=... height=... bpp=3 frames=...`.
- Vérification à l'arrêt inchangée et étendue au disque : `vrec: verify` relit
  l'en-tête, la taille réelle et les images `FRM1` 0 et `frames - 1`.

## Fichiers

- `src/kernel/ui/apps/vrecwin.c`
- `src/kernel/ui/desktop/desktop.c` (fenêtre 480x470 en 380,100)
- `src/kernel/include/version.h` (0.1.939)
- `tools/qemu/vrec_persist.py`, `docs/apps/CAPTURE-VIDEO-939.md`

## Preuve QEMU réelle

```
export PATH=/tmp/tc/bin:$PATH \
  QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu \
  LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 tools/qemu/vrec_persist.py windclone-0.1.939.iso /tmp/wc-vrecp.png
```

ISO 0.1.939 (`make -j4`, 184 582 144 octets), disque neuf, deux démarrages
sur le même disque. Sortie réelle (code 0) :

```
vrec: opened zone=100,100 size=160x120 keys=R start S stop Q close C clear zone
vrec: zone anchor x=200 y=148
vrec: zone x=200 y=148 w=121 h=94
vrec: start zone=200,148 size=121x94 format=WCV1 interval_ms=100 file=/Videos/capture.wcap disk=1
vrec: stop frames=78 bytes=2662156 duration_ms=11150 reason=key
vrec: verify magic=WCV1 width=121 height=94 bpp=3 frames=78 bytes=2662156
vrec: verify frame0=FRM1 index=0 last=FRM1 index=77
vrec: disk file bytes=2662156 magic=WCV1 width=121 height=94 bpp=3 frames=78
boot2: vrec: disk file bytes=2662156 magic=WCV1 width=121 height=94 bpp=3 frames=78
ok: vrec_persist -> zone souris 200,148 121x94, frames=78 (>60) duree=11150 ms octets=2662156, relu apres redemarrage WCV1 frames=78
```

Le scénario contrôle : zone définie par deux clics, `frames > 60`,
`bytes == 16 + frames * (8 + 121 * 94 * 3)`, durée > 9 s, en-tête et images
relus, taille réelle du fichier, et après redémarrage le même fichier relu
avec le bon en-tête, les bonnes dimensions et le bon nombre d'images.

## Limites

- La zone choisie n'est pas conservée après redémarrage (retour à
  `100,100 160x120`), seul le fichier enregistré reste sur le disque.
- Le débit dépend du coût de capture et d'écriture (environ 7 images/s en
  émulation QEMU) ; le format reste RGB24 brut, sans compression.
