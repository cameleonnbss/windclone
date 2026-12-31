# Photos reel (0.1.849)

Lot Photos sur main 0.1.848 (commit `4f2267bd`).

## Comportement livre

- Liste les images du dossier ouvert (BMP, PNG, JPEG) et affiche le numero
  `n/total` dans la barre d'etat (`photo: opened <dossier> N images`,
  `photo: status <nom> i/N zoom Z%`).
- Precedent / suivant au clavier : fleches gauche et droite (`photo: prev`,
  `photo: next`), en plus de `s`/`z` et de la barre d'outils. Le lecteur
  clavier envoie `0x1C`/`0x1D` quand Photos a le focus, donc les fleches ne
  ferment plus la visionneuse comme une sequence CSI.
- Zoom `+` et `-` au clavier et a la molette (`photo: zoom 50|75|100|150|200`).
- Plein ecran `F11` avec nom du fichier et numero de l'image, puis retour.
- Diaporama automatique : touche espace ou bouton Diaporama, delai reglable
  3 / 5 / 10 s (`photo: interval 3s`, `photo: slideshow on`,
  `photo: slideshow next`), pause et reprise (`p`).

## Test QEMU

```
python3 tools/qemu/qemu-desktop.py windclone.iso w11849
```

Le scenario `run_w11849_scenario` dans `tools/qemu/qemu-desktop.py` ouvre
Photos sur un dossier de 3 images, verifie la liste, passe de 1/3 a 2/3 puis
3/3 avec la fleche droite, revient a 2/3 avec la fleche gauche, teste le zoom
100 -> 150 -> 200 -> 150 -> 100 au clavier, active F11 puis le desactive, puis
lance le diaporama a 3 s et echoue si l'image suivante arrive en moins de
2,5 s. Fin : `ok: w11849 -> ...` et code de retour 0.

## Captures reelles

- `captures/w11-849-photos.jpg` : capture QEMU 1024x768 de la visionneuse
  Photos ouverte sur la premiere image (`1/3`).
- `captures/w11-849-photos-plein-ecran.jpg` : capture QEMU 1024x768 en plein
  ecran F11 sur la deuxieme image (`2/3`).
- `captures/w11-849-photos-diaporama.jpg` : capture QEMU 1024x768 pendant le
  diaporama, sur la troisieme image (`3/3`).

## Limites

Les images testees sont les PNG du dossier `/Bureau` de l'image de test. Le
diaporama utilise l'horloge du noyau ; le delai de 3 s est verifie par le
temps ecoule cote hote sous QEMU TCG.
