# Paint reel (0.1.846)

Lot reduit sur main 0.1.845 : Paint uniquement.

## Comportement livre

- Crayon, trait, rectangle, pot de peinture (remplissage de la zone de meme couleur), gomme.
- Choix de la couleur et de la taille du pinceau (`c`, `+`/`-`), touche `e` pour la gomme.
- Annuler (`z`) : le journal serial indique le nombre d'actions restantes.
- Enregistrement PNG via le VFS (`s`, chemin `/docs/w11846.png`) puis reouverture (`o`) :
  les logs `paint: saved checksum <h>` et `paint: loaded checksum <h>` sont calcules
  par FNV-1a sur tous les pixels RGB visibles du canevas. Le test QEMU echoue si les
  deux sommes different ou si le nombre de pixels peints recharges est nul.

## Test QEMU

```
python3 tools/qemu/qemu-desktop.py windclone.iso w11846
```

Le scenario `run_w11846_scenario` dans `tools/qemu/qemu-desktop.py` pilote Paint
a la souris et au clavier, verifie chaque evenement serial (`paint: stroke`,
`paint: shape line`, `paint: shape rect`, `paint: fill`, `paint: eraser on/off`,
`paint: undo remaining`), verifie l'aller-retour PNG par checksum et finit par
`ok: w11846 -> ...` avec code de retour 0.

## Capture reelle

`captures/w11-846-paint.jpg` : capture QEMU 1024x768 (reduite en JPEG 800x600)
montrant Paint apres trait, rectangle rempli par le pot, gomme et annulation,
avec le fichier `/docs/w11846.png` rouvert a l'identique. La capture provient du
scenario reel execute sur l'ISO 0.1.845, code Paint identique a 0.1.846.

## Limites

Le fichier PNG est enregistre dans le disque temporaire du test QEMU ; il n'est
pas conserve entre deux demarrages du scenario.
