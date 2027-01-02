# Photos — 0.1.942

- Lecture réelle des métadonnées EXIF des JPEG : segment APP1 `Exif\0\0`, en-tête TIFF
  (petit ou gros boutien), IFD0 (`Make` 0x010F, `Model` 0x0110, `DateTime` 0x0132) et
  sous-IFD Exif (`DateTimeOriginal` 0x9003). Les dimensions, le format, la taille et la
  date du fichier restent lus comme avant.
- Journal : `photo: exif <chemin> make=... model=... date=...` à chaque chargement.
- Panneau « Informations » agrandi : lignes Appareil, Prise (date EXIF) et description
  du format, en plus du nom, des dimensions, de la taille et de la date du fichier.
- Ouverture directe depuis Exécuter : `imgview` ou `photos` ouvre Photos sur le dossier
  `src` (comme le raccourci habituel).
- Image de démonstration `exif-demo.jpg` (Make `WindCloneCam`, Model `WC-11 Photo`,
  DateTime/DateTimeOriginal `2027:01:02 10:30:00`) ajoutée dans `/Bureau`, `/Images` et
  `/src`.

## Preuve QEMU

Commande :

```
python3 -u tools/qemu/w11_photos.py windclone-0.1.942.iso /tmp/wc-photos.png
```

Sortie :

```
    ok: photos -> EXIF reelles (WindCloneCam WC-11 Photo, 2027:01:02 10:30:00), zoom 150/200/100, rotation 90/180/0, recadrage 50x25, panneau info, diaporama
```

Extraits du journal série :

```
photo: opened src 4 images
photo: exif src/exif-demo.jpg make=WindCloneCam model=WC-11 Photo date=2027:01:02 10:30:00
photo: zoom 150
photo: zoom 200
photo: rotate 90
photo: rotate 180
photo: zoom 100
photo: rotate 0
photo: info src/exif-demo.jpg
photo: crop mode on
photo: crop rect x0=10 y0=32 x1=60 y1=57 size=50x25
photo: crop applied x0=10 y0=32 x1=60 y1=57 size=50x25
photo: slideshow on
photo: slideshow off
```

Le recadrage est fait à la souris (glisser 50x25 dans l'image), le zoom avec `+`/`-`,
la rotation avec `r`, le diaporama avec Espace et les informations avec `i`.
