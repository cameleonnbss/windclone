# Lecteur multimédia Windows 11 (0.1.559)

Le Lecteur multimédia (`src/kernel/ui/apps/mediawin.c`, commande `media`, entrée
« Lecteur multimédia » du menu Démarrer) est une fenêtre Windows 11 avec
barre de titre, liste de lecture, barre de progression cliquable, volume,
lecture/pause, plein écran (`F`) et lecture des formats courants.

## Lecture audio

- **WAV PCM** (8/16 bits) : métadonnées lues dans l'en-tête RIFF, lecture
  SB16 réelle (`audio_queue_pcm`), progression et pause.
- **MP3** : décodeur Helix intégré (`helix_mp3`).
- **AAC dans MP4** : décodeur `audio_aac.h` (utilisé quand le fichier n'a pas
  de piste vidéo).
- **Volume** : suit le volume système (`desktop_volume()`), réglable au
  clavier/à la souris, journalisé `media: volume <n>%`.
- **Liste de lecture** : fichiers de `/Musique`, `/Vidéos`, `/music`,
  `/videos` (jusqu'à 48), sélection, lecture aléatoire/boucle, suivant /
  précédent.
- **Barre de progression** cliquable : clic au milieu = `media: seek 50% … ms`.

## Lecture vidéo

Une entrée vidéo (`.avi`, `.mp4`, `.mkv`, `.mov`, `.mpg`, `.mjpeg`) de la liste
n'est pas un flux PCM : le lecteur **délègue la lecture réelle à
`/bin/vidplay`**, le lecteur vidéo de WindClone (fenêtre programme, décodeur
Motion-JPEG / AVI / MP4, sous-titres `.srt`, vitesse, avance). Le lecteur
multimédia se ferme alors et journalise :

```
media: video Vidéos/demo.avi -> vidplay
wm: program window opened 'vidplay'
vidplay: url /Vidéos/demo.avi
```

Limite honnête : l'image vidéo n'est pas dessinée à l'intérieur de la fenêtre
du Lecteur multimédia ; elle s'affiche dans la fenêtre du lecteur vidéo
intégré, qui est le moteur de décodage réel du système. Aucun faux cadre vidéo
n'est simulé dans le lecteur multimédia.

## Intégration « Ouvrir avec »

Dans l'Explorateur, clic droit sur un fichier > **Ouvrir avec** propose
Bloc-notes, WordPad, Photos, **Lecteur multimédia**, Visionneuse PDF, Annuler
(libellé accentué). Le choix est mémorisé par extension (`/assoc.ini`) et
relancé aux ouvertures suivantes (`wm: explorer openwith assoc`). Choisir
« Lecteur multimédia » sur un `.avi` ouvre le lecteur multimédia sur ce
fichier, qui lance alors `vidplay` (voir ci-dessus). Le choix par défaut
« Lecteur multimédia » pour `.mp4` dans Paramètres suit le même chemin.

## Formats

| Format | Traitement |
| --- | --- |
| `.wav` PCM | lecture directe SB16 |
| `.mp3` | décodage Helix |
| `.aac` / `.mp4` audio | décodage AAC (lecteur multimédia) ou vidplay |
| `.avi`, `.mp4`, `.mkv`, `.mov`, `.mpg`, `.mjpeg` | délégué à `vidplay` |
| `.ogg`, `.flac`, `.mid`, `.mod` | listés ; non décodés (affichés « non jouable ») |

## Test automatique

Scénario QEMU `media11` (`tools/qemu/qemu-desktop.py`) sur l'ISO réelle :

1. lance `media` par Exécuter, vérifie `media: opened`, le volume et la
   lecture réelle de `Musique/bonjour.wav` (`media: play …` puis
   `media: played …`), capture audio (la pause, la reprise et le clic dans la
   barre de progression restent couverts par le scénario `mediaplay`) ;
2. ouvre l'Explorateur sur `C:/Users/user/Videos`, clic droit sur `demo.avi`,
   **Ouvrir avec**, capture du choix, clic sur **Lecteur multimédia** ;
3. vérifie `wm: explorer open with …demo.avi`, `wm: media opened via shell`,
   `media: video …demo.avi -> vidplay`, l'ouverture de la fenêtre `vidplay` et
   `vidplay: url /Vidéos/demo.avi`, capture vidéo, puis `q` pour quitter.

Captures réelles : `captures/media-audio.png`,
`captures/media-openwith.png`, `captures/media-video.png`.
