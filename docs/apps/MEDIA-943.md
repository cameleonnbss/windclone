# Lecteur multimédia — 0.1.943

- Playlist persistante dans `mediaplaylist` (relue au démarrage avec `disk_save()`),
  avec précédent / suivant réels (boutons et touches `b` / `n`), ajout, retrait,
  vidage et réordonnancement.
- Répétition à trois états : `non`, `tout`, `un` (touche `l`, bouton de l'en-tête
  Playlist, libellé « Répéter : non / tout / un »). En mode `un`, la piste se rejoue
  automatiquement (`media: repeat one <piste> <index>`) ; en mode `tout`, la dernière
  piste boucle sur la première (`media: auto next ... 0`).
- Le mode de répétition est enregistré dans la playlist (`#repeat=N`) et restauré au
  démarrage (`media: repeat restored ...`), en plus des pistes.
- Volume (`+` / `-` et barre), avance/recul par clic sur la barre de progression,
  lecture/pause, plein écran (`f`, Échap quitte le plein écran avant de fermer).

## Preuve QEMU

Commande :

```
python3 -u tools/qemu/w11_media.py windclone-0.1.943.iso /tmp/wc-media.png
```

Sortie :

```
    ok: media -> playlist 2 pistes persistante, precedent/suivant, volume, repetition non/tout/un (un rejoue, tout boucle), plein ecran, repetition 'tout' restauree apres redemarrage
```

Extraits du journal série :

```
media: playlist restored 0 tracks
media: repeat restored off
media: opened 3 files
media: repeat all / media: repeat one / media: repeat off
media: playlist play 2 tracks
media: play Musique/bonjour.wav 22050 samples @ 22050 Hz
media: repeat one Musique/bonjour.wav 0
media: play Musique/bonjour.wav 22050 samples @ 22050 Hz
media: playlist next Musique/zik2.wav 1
media: play Musique/zik2.wav 22050 samples @ 22050 Hz
media: repeat one Musique/zik2.wav 1
media: playlist prev Musique/bonjour.wav 0
media: repeat all
media: playlist next Musique/zik2.wav 1
media: auto next Musique/bonjour.wav 0
media: play Musique/bonjour.wav 22050 samples @ 22050 Hz
media: volume 59%
media: volume 54%
media: fullscreen on
media: fullscreen off
media: closed
```

Après redémarrage sur le même disque :

```
media: playlist restored 2 tracks
media: repeat restored all
```
