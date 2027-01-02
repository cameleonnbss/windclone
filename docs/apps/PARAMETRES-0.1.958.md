# Paramètres 0.1.958 — réglages réels et persistants (issue #518)

Lot 1 du bureau et de la coquille Windows 11. Les pages Paramètres agissent
sur le système et leurs choix sont relus depuis `/settings.ini` après
redémarrage. Cette surcouche complète la page Système et ajoute la preuve QEMU
dédiée `setpers956`.

## Ce que fait chaque page

- **Personnalisation** : fond d'écran (Photo, Aurore, Nuit, images),
  couleur d'accent, thème clair/sombre, taille de texte (125 %, appliquée au
  bureau et aux fenêtres par `gfx: text scale 125`). Journaux
  `settings: wallpaper 2`, `wm: wallpaper style 2`, `settings: accent 2`,
  `wm: accent 3`, `settings: theme dark`, `wm: theme dark`,
  `settings: text size 125`, `gfx: text scale 125`.
- **Réseau** : état réel de la carte, du lien et du bail DHCP, adresse IPv4,
  masque, passerelle et DNS affichés depuis le noyau. Le bouton
  Désactiver/Activer la carte coupe ou rétablit le réseau et journalise
  `settings: reseau desactive`, `settings: network state enabled=0 link=down`
  et `settings: network status ip=- mask=- gw=- dns=-`.
- **Comptes** : le nom affiché est modifiable sur la page, écrit dans
  `/settings.ini` et relu au démarrage (`settings: profile display=Atelier956`).
- **Applications** : liste réelle des programmes de `/bin` avec taille et
  pagination (`settings: apps count=N`, `settings: app <nom> size=<n>
  system=<0|1>`). Une application installée (non système) se désinstalle
  (`settings: uninstall confirm audiotest`, `settings: app uninstalled
  audiotest`) et reste absente après redémarrage.
- **Système** : nom de la machine modifiable (`settings: device name PC956`),
  volume, luminosité et version `0.1.958`. La mémoire installée/utilisée est
  désormais lue dans l'allocateur de pages du noyau et affichée au format
  `<utilisé> / <total> Mo` ; l'ouverture de la page journalise
  `settings: system state device=PC956 version=0.1.958 volume=54
  brightness=100 mem_used_kb=<n> mem_total_kb=<n>`.

## Preuve QEMU

Commande exacte (ISO 0.1.958) :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.958.iso setpers956 /tmp/wc-setpers956-final.png
```

Sortie complète :

```text
setpers956: theme sombre, fond Aurore, accent violet, texte 125 %, nom affiche Atelier956, reseau desactive, machine PC956 et audiotest desinstalle conserves apres redemarrage. SETPERS956 OK
```

Le scénario ouvre Paramètres, change trois réglages (thème sombre, réseau
désactivé, nom affiché Atelier956) ainsi que le fond Aurore, l'accent violet,
la taille de texte 125 %, le nom de machine PC956 et la désinstallation
d'audiotest, vérifie la mémoire réelle et l'état des pages, puis redémarre sur
le même disque et contrôle que tout a tenu.

Captures réelles (QEMU 1024×768, ISO 0.1.958) :
`captures/w11-958-personnalisation.png`, `captures/w11-958-reseau.png`,
`captures/w11-958-applications.png`, `captures/w11-958-systeme.png`,
`captures/w11-958-redemarrage.png`.
