# Capture d'écran et Paint 0.1.958

Lot applications : Capture d'écran (Snipping Tool) et Paint, fidèles à
Windows 11.

## Capture d'écran

- Capture d'une **région choisie à la souris** (Win+Shift+S puis glisser),
  de la **fenêtre active** ou de l'**écran entier** depuis la fenêtre Outil
  Capture d'écran.
- Le PNG est écrit dans `/Images/Capture_AAAAJJMM-HHMMSS.png` à la **taille
  exacte** de la zone capturée (région 240x160, fenêtre 640x500, écran
  1024x768), sans réduction.
- L'image est ouverte automatiquement dans **Paint** après l'enregistrement
  (journal `snipping: opened in paint <chemin>`).

## Paint

- Canevas 1024x768, outils crayon, ligne, rectangle, ellipse, remplissage,
  gomme, sélection, texte, pipette.
- Choix de la couleur (palette 8 teintes, clic ou touche `c`) et de
  l'épaisseur du pinceau (`-`/`+`, 1 à 8).
- Annuler / rétablir (4 niveaux, `z` / `j`), bouton Nouveau qui repart sur un
  canevas 1024x768 vierge.
- Ouverture d'un PNG existant : décodeur PNG complet (déflate stored, fixe et
  dynamique via `inflate_bytes`, tous les filtres de ligne, types couleur
  0/2/3/4/6), journal `paint: png decoded LxH type=N`.
- Enregistrement PNG (palette indexée) avec vérification de signature et
  checksum du canevas ; zoom 100 / 200 / 400 %.

## Preuve QEMU

Commande :

```
export PATH=/tmp/tc/bin:$PATH QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 -u tools/qemu/w11_snip_paint.py windclone-0.1.958.iso /tmp/wc-snip-paint.png
```

Sortie complète :

```
    region: /Images/Capture_20260821-053755.png -> PNG 240x160, 57374 octets, 2710 couleurs
    plein ecran: /Images/Capture_20260821-053803.png -> PNG 1024x768, 666644 octets, 23031 couleurs
    fenetre active: /Images/Capture_20260821-053816.png -> PNG 640x500, 112781 octets
    paint PNG apres annulation: 1024x768, pixels crayon/ligne/rectangle/remplissage/ellipse verifies, checksum=a070986c
    paint PNG apres retablissement: gomme blanche en (205,98), crayon rouge en (186,98), checksum=6133aa26
    ok: snip_paint -> captures region 240x160, plein ecran 1024x768 et fenetre active 640x500 en PNG exactes dans /Images puis ouvertes dans Paint ; Paint dessine (crayon/ligne/rectangle/ellipse/remplissage/gomme/couleur/epaisseur), annule/retablit, enregistre le PNG 1024x768, le rouvre avec le meme checksum et zoome 200/400/100 OK
```

Le scénario relit le PNG depuis le disque de persistance WINDCLONE-DISK,
décode lui-même l'image et vérifie les pixels : crayon rouge, ligne bleue,
bord du rectangle vert, remplissage jaune, contour d'ellipse bleu, fond
blanc, gomme blanche après rétablissement et crayon rouge conservé hors gomme.
Il vérifie aussi que le PNG rouvert dans Paint a le même checksum que celui
enregistré, puis les zooms 200 %, 400 % et 100 %.

## Fichiers

- `src/kernel/ui/apps/snip.c`, `src/kernel/ui/apps/snipwin.c` : taille exacte,
  dossier `/Images`, ouverture dans Paint.
- `src/kernel/ui/desktop/desktop.c` : `snip_finish_save` ouvre Paint.
- `src/kernel/ui/apps/paint.c` : canevas 1024x768, décodeur PNG, Nouveau
  vierge, annuler/rétablir.
- `tools/qemu/w11_snip_paint.py` : scénario de preuve.
