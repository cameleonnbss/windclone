# Audio par application (0.1.947)

Chaque application a son propre volume (0..100 %) dans Paramètres > Son. Le
volume maître reste appliqué par le mixeur matériel Sound Blaster 16 ; le gain
de l'application est appliqué en logiciel sur les échantillons de chaque piste
avant l'envoi au DMA.

## Fonctionnement

- `audio_set_app("media")` sélectionne l'application active pour les sons
  suivants ; le Lecteur multimédia le fait autour de `audio_queue_pcm()`.
  Les autres sources utilisent `system` par défaut.
- `audio_apply_app_gain()` atténue chaque piste (WAV, PCM 8/16 bits, bips,
  flux continu) une seule fois, à son démarrage : `s = (s - 128) * volume /
  100`. Un volume de 0 met l'application en muet sans couper les autres.
- Journal série : `audio: app mix app=media volume=20 samples=8820` ou
  `audio: app muted app=media samples=8820`, en plus du volume maître
  (`audio: mixer volume 54`).
- Les réglages sont persistés dans `/settings.ini` (clés `app_calc`,
  `app_notepad`, `app_browser`, `app_media`, `app_system`).

## Preuve QEMU

```sh
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
PATH=/tmp/bin:$PATH python3 tools/qemu/appaudio.py
```

Le scénario démarre QEMU avec une sortie audio WAV (`-audiodev wav`), joue
`Musique/bonjour.wav` dans le Lecteur multimédia avec le volume media à 100 %,
puis règle le curseur de l'application à 20 % et rejoue, puis à 0 % (muet) et
rejoue. Il compare la puissance RMS des trois segments du WAV enregistré côté
hôte et vérifie les journaux `audio: app mix` / `audio: app muted`. Sortie
attendue : `APP-AUDIO-TEST OK`.
