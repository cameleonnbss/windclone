# Bureau 0.1.961 — Ouvrir avec, centre de notifications et réglages rapides

Ce lot corrige « Ouvrir avec » et rend fonctionnels le centre de notifications
(horloge) et les réglages rapides de la barre des tâches.

## Ouvrir avec selon le type réel

- Le choix est centralisé dans `desktop_open_with_dialog` : les applications
  proposées dépendent de l'extension réelle du fichier.
- `.txt`, `.md`, `.csv`, `.log`, `.ini`, `.cfg` : WordPad, Bloc-notes et
  Terminal, avec WordPad présélectionné.
- Images `png`, `jpg`, `jpeg`, `bmp`, `gif`, `webp` : Photos et Paint, avec
  Photos présélectionné.
- `rtf`, `doc`, `docx`, `odt` : WordPad directement.
- Types inconnus : ancienne liste de quatre applications, conservée.
- WordPad (application 4) est ajouté aux associations `/assoc.ini` et à la
  page « Applications par défaut » des Paramètres.
- Journal : `wm: openwith dialog <chemin> apps=<n> prefer=<clé>`, puis
  `wm: openwith <clé> <chemin> always=0` et
  `wm: desktop/explorer openwith <Nom> <chemin> always=0`.

## Centre de notifications et calendrier

- Le clic sur l'horloge ouvre le centre avec la pile réelle des notifications
  (titre, heure, texte, icône, cinq premières affichées) au-dessus du
  calendrier du mois courant, jour du jour mis en évidence.
- `Effacer` vide la pile ; un clic sur une carte retire la notification et
  ouvre l'application cible.
- Journal : `notif: centre opened n=<n> today=<j> month=<m> year=<a>` et
  `notif: centre item <i> <titre> | <texte>` ; `notif: cleared`,
  `notif: centre dismissed`.

## Réglages rapides

- Le clic sur les icônes système (réseau, volume, batterie) ouvre les réglages
  rapides. Chaque ouverture relit l'état depuis les réglages et le journalise :
  `wm: quickset state wifi=… bt=… airplane=… projection=… nightlight=… dnd=…
  sound=… volume=… brightness=…`.
- Wi-Fi, mode avion, son (muet + niveau 0..100), luminosité (0..100) et
  Ne pas déranger agissent réellement et persistent dans `/settings.ini`.
- Ne pas déranger coupe immédiatement les notifications : elles sont retenues
  (`notif: quiet held …`) puis libérées à la désactivation
  (`notif: quiet released …`).

## Preuves QEMU

Commande :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.961.iso deskopen
python3 tools/qemu/qemu-desktop.py windclone-0.1.961.iso quicktiles
```

Sorties :

```text
    ok: deskopen -> .txt WordPad et image Photos (listes apps=3/apps=2, type reel), Explorateur .txt -> WordPad
    ok: quicktiles -> horloge centre notifications+calendrier, icone reseau reglages rapides, Wi-Fi/avion/son 70/luminosite 40/DND reels et persistants
```

Captures PNG locales dans `/tmp` (`wc-deskopen-*.png`, `wc-quicktiles-*.png`),
non commitées.
