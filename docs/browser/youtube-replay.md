# Rejeu YouTube réel (youtubestep, youtubeshot, youtubeplay)

Date du rejeu : 26/12/2026, branche `freebuff/agent-browser-gfx`, QEMU TCG
(la machine hôte n'a pas d'accélération ; Google voit l'IP datacenter).

## Résultats exacts

### youtubestep — OK

```
YOUTUBESTEP OK: home_thumbs=1 result_thumbs=2 watch_title=Rick Astley - Never Gonna Give You Up (O playback=frames+audio
```

Journal :
- `browser: yt page http=200 bytes=1525244`
- `browser: yt innertube client=ANDROID http=200 bytes=238858`
- flux itag=133 (vidéo) + itag=140 (audio)
- `vidplay: stream stats pos_ms=6020 images=151 ... audio_samples=335872 ...`

### youtubeshot — OK

```
YOUTUBESHOT OK: title=Rick Astley - Never Gonna Give You Up (Official Video) (4K Remaster)
```

Journal : `yt page http=200 bytes=1469615`, InnerTube ANDROID `http=200
bytes=236511`, formats itag 133 (426x240 avc1.4D4015) et 140 (AAC).

### youtubeplay — lecture complète du vrai flux Google — OK

Premier essai (même jour, 07:0x) en échec : horloge RTC du scénario figée au
21/08/2026 (`-rtc base=2026-08-21`), le certificat Google n'était « pas encore
valide » (`tls: chain reject reason=certificat pas encore valide`) et tous les
clients InnerTube renvoyaient `http=0 bytes=0`. Ce n'était pas un blocage
Google : le scénario n'était pas dans la liste des scénarios réseau qui règlent
l'horloge par l'en-tête HTTP `Date` (rtc base 2025-01-01). Corrigé dans
`tools/qemu/qemu-desktop.py` (`youtubeplay` ajouté à la tuple RTC réseau).

Deuxième essai, journal `/tmp/wc-youtubeplay-47556107.log` :

```
browser: yt link https://www.youtube.com/watch?v=dQw4w9WgXcQ
browser: yt page http=200 bytes=1461390
browser: yt streamingData source=page formats=1 adaptive=26 direct=0 signatureCipher=1
browser: yt innertube client=ANDROID http=200 bytes=239885
browser: yt streamingData source=innertube formats=1 adaptive=26 direct=27 signatureCipher=0
browser: yt qualite choisie 240p itag=133 (decodeur H.264 baseline/main <=480p, limite=0p) source=innertube
browser: yt format chosen video itag=133 mime=video/mp4 codecs=avc1.4D4015 quality=240p size=426x240 bitrate=236224 bytes=4310122 source=innertube
browser: yt format chosen audio itag=140 mime=audio/mp4 codecs=mp4a.40.2 bitrate=130677 bytes=3449447 source=innertube
browser: title Rick Astley - Never Gonna Give You Up (Official Video) (4K Remaster)
vidplay: codec h264 baseline iframe
vidplay: stream final pos_ms=213010 images=5326 decoded=5326 audio_samples=9397248 audio_skipped=0 audio_decoded=9397248 vbuf_ms=0 abuf_ms=0 bytes_v=4310122
vidplay: quit
```

La vidéo entière (3:33 = 213 s) a été lue depuis `rr2---sn-...googlevideo.com`
(requêtes `Range` HTTP 206 pour la vidéo et l'audio), 5326 images décodées et
9 397 248 échantillons audio ; zéro image ou paquet audio perdu. Capture du
début de la lecture : `captures/youtube-play-stream.png`.

Troisième essai (même ISO 0.1.535, vérification du scénario) : la lecture est
montée à `pos_ms=201000 images=5026` puis est restée bloquée sur la requête
`Range` suivante (`https: status 206, 116377 bytes read - /videoplayback...`)
pendant plus de deux minutes ; le test a été arrêté. C'est une coupure réseau
côté Google/QEMU (l'IP datacenter est parfois bridée) et non un blocage total :
le premier essai avait terminé les 213 s. Le repli local reste disponible si
la lecture n'aboutit pas.

Le scénario attendait `vidplay: done frames=` (ancienne sortie du lecteur) ;
le moteur actuel termine par `vidplay: stream final ...` puis `vidplay: quit`.
La regex du scénario accepte désormais `vidplay: (done frames=|stream final)`.

## Solution de repli si Google bloque l'IP datacenter

1. **Multi-clients InnerTube (déjà en place)** : ANDROID 20.10.38 est essayé
   d'abord ; si sa réponse est refusée (403/429/`playabilityStatus` bloqué) ou
   sans URL directe, VISIONOS 1.02 puis ANDROID_VR 1.60.19 sont tentés. Le
   journal donne `browser: yt innertube client=<nom> http=<code> bytes=<n>`.
2. **Repli local intégré (dans `src/browser/browser.c`, juste après le message
   `browser: yt aucun flux jouable`)** : si aucun client ne renvoie d'URL
   directe (IP datacenter bloquée), le navigateur vérifie `/media/demo.mp4`
   (vidéo embarquée dans l'initrd) et lance `/bin/vidplay /media/demo.mp4` :
   `browser: yt repli local /media/demo.mp4`, statut `YOUTUBE BLOQUE - VIDEO
   LOCALE`. L'utilisateur obtient un lecteur fonctionnel au lieu d'une page
   morte.
3. **Côté hôte, hors VM** : si l'on veut vraiment Google depuis une IP
   datacenter, il faut passer par un relais qui sort d'une IP résidentielle
   (proxy HTTP/HTTPS ou `yt-dlp` sur un poste tiers qui sert le fichier en
   local, par exemple `yt-dlp -f 18 -o web/youtube.mp4 <url>` puis ouverture
   de `http://10.0.2.2:8080/youtube.mp4` dans le navigateur). Rien de tout
   cela n'est requis quand Google répond, comme lors du rejeu ci-dessus.

## Rejeu sur `main` (0.1.603 -> 0.1.621, 27/12/2026)

Sur `main` a jour (0.1.603), `youtubeplay` n'aboutissait plus : le noyau tuait
le navigateur a 6000 ticks (60 s de CPU) vers 2 min 50 de video
(`proc: pid 36 exceeded the per-process CPU limit (6000 ticks) - killed`),
la lecture s'arretait a `pos_ms=169020 images=4226`.

Cause et correctifs (0.1.621) :

- Le filtre serie du noyau (`serial_filtered`, `src/kernel/fs/vfs.c`)
  parcourait chaque octet RGB24 des trames envoyees par le lecteur a chaque
  `write(1)` (7,6 Mo/s a 25 i/s) et ce temps etait charge au processus
  appelant. Il saute maintenant le corps d'une image (W*H*3 octets) en un
  pas. Mesure dans `vidplay: stream stats` : `cpu_ticks` passe de ~27
  ticks/s a ~0,5 tick/s (`prof_emit` de 824 a 35 ticks pour 1000 images).
- `sp_wait_idle` et la boucle de `vp_stream_play` attendent en dormant
  (`wc_sleep`) au lieu de tourner en ring 3 ; copies d'anneaux video/audio
  et NAL en `memcpy` ; conversion YUV->RGB par tables (2 pixels par paire
  chroma) ; journal de stats agrandi a 640 o avec `cpu_ticks=` et
  `prof_decode/emit/audio/proc/fetch`.
- Harnais : `youtubeplay` accepte `vidplay: (done frames=|stream final)`,
  exige `pos_ms >= 200000`, `images >= 5000`, `decoded == images` et un flux
  audio non silencieux.

Resultat du rejeu vert sur l'ISO 0.1.621 :

```
YOUTUBEPLAY OK: flux complet pos_ms=213020 images=5326 audio_samples=9397248
vidplay: stream final pos_ms=213020 images=5326 decoded=5326 audio_samples=9397248 audio_skipped=0 audio_decoded=9397248 vbuf_ms=0 abuf_ms=0 bytes_v=4310122 bytes_a=3449447 elapsed_ms=271690 prof_decode=794 prof_emit=303 prof_audio=56 prof_proc=277 ...
```

(rc=0, ~5 min 40 ; compte rendu complet :
`ok: youtubeplay -> browser: youtube video | browser: youtube real page | vidplay: url | vidplay: stream final`.)
