# WordPad riche et Lecteur multimédia (0.1.962)

Lot 0.1.962 : deux applications Windows 11 avec un comportement réel, prouvé
par deux scénarios QEMU dédiés sur l'ISO `windclone-0.1.962.iso`.

## WordPad — édition de texte enrichi

Fichiers : `src/kernel/ui/apps/wordpad.c`, `src/kernel/drivers/gfx.c`,
`src/kernel/include/gfx.h`.

- **Sélection au clavier** : `Maj+fleches` (gauche/droite/haut/bas), `Ctrl+A`.
- **Gras, italique, souligné** : les boutons `G`, `I`, `S` appliquent l'attribut
  au texte sélectionné et le rendu change réellement à l'écran.
  - gras : double passe décalée d'un pixel ;
  - italique : glyphes inclinés ligne par ligne (`gfx_text_ui_italic`) ;
  - souligné : trait sous chaque portion formatée.
- **Taille de police** : `P` (petite, 80 %), `M` (moyenne, 100 %),
  `G` (grande, 140 %).
- **Alignement** : gauche, centre, droite et justifié, appliqué au paragraphe
  entier (ou à tous les paragraphes touchés par la sélection).
- **Barre d'outils réelle** : avant chaque dessin, l'état affiché (`G/I/S`,
  taille, alignement) est recalculé depuis la sélection (ET logique des
  attributs) ou depuis le caractère au curseur. La barre se met à jour dès
  qu'on déplace la sélection.
- **Enregistrement RTF** : les attributs par caractère sont écrits en RTF
  (`\b`, `\i`, `\ul`, `\fs`, `\ql/\qc/\qr/\qj`) puis relus au démarrage
  suivant ; le fichier est persisté sur le disque de données (`disk_save`).
- **Journaux** : `wordpad: state bold=… italic=… underline=… size=… align=…`,
  `wordpad: rich saved …`, `wordpad: rich loaded …`.

## Lecteur multimédia — audio réel

Fichiers : `src/kernel/ui/apps/mediawin.c`, `src/kernel/include/mediawin.h`,
`samples` réels dans `rootfs/Windows/media/` (`Alarm01.wav` 2,8 s,
`chimes.wav` 2,5 s, `tada.wav` 2,0 s, WAV PCM 22050 Hz mono 8 bits).

- **/Windows/media** : le dossier est scanné avec `Musique`, `Vidéos`, etc.
- **Lecture réelle** : PCM WAV envoyé au SB16 (`audio_queue_pcm`), durée lue
  dans l'en-tête RIFF et affichée (`00:02 / 00:02`).
- **Lecture / pause / arrêt** : bouton Lire/Pause, bouton `Arrêt`, touche
  `Espace` pour pause/reprise, touche `x` pour l'arrêt.
- **Position qui avance** : la barre progresse et le lecteur journalise
  `media: position <ms> ms / <total> ms <fichier>` à chaque seconde.
- **Saut avant/arrière** : flèches `Gauche`/`Droite` (±1 s), aussi par clic
  dans la barre de progression.
- **Volume** : boutons `-`/`+`, curseur, touches `+`/`-`, appliqué au mixeur.
- **Liste de lecture** : `Ajouter` (`a`), `Retirer` (`d`), `Vider` (`c`),
  `Précédent`/`Suivant`, flèches `Haut`/`Bas` pour choisir le morceau suivant
  ou précédent et le lire, clic sur une ligne de la playlist pour le lire.
- **Clavier** : `Espace` (lecture/pause), flèches gauche/droite (saut),
  flèches haut/bas (morceau précédent/suivant de la playlist).

## Preuve QEMU — WordPad

Commande :

```
python3 tools/qemu/w11_wordpad.py windclone-0.1.962.iso
```

Sortie complète :

```
    wordpad: Maj+fleches -> selection 11-16, barre d'outils gras=0 italique=0 souligne=0 taille=1 alignement=0
    wordpad: gras+italique+souligne+grande taille -> encre 189 px -> 399 px, etat bold=1 italic=1 underline=1 size=2
    wordpad: alignement centre -> ligne deplacee x=119 -> x=418
    wordpad: alignements -> centre=1, droite=2, gauche=0, barre d'outils synchrone
    wordpad: RTF enregistre -> gras=5 italique=5 souligne=5 grande=5, alignements gauche/centre/droite=1
    wordpad: au redemarrage -> RTF relu, selection 11-16 en gras/italique/souligne, grande taille, centre (barre d'outils bold=1 italic=1 underline=1 size=2)
    ok: wordpad riche -> Maj+fleches, gras/italique/souligne rendus (encre 189 px -> 399 px), taille P/M/G, alignements gauche/centre/droite, barre d'outils refletant la selection, RTF conserve et relu au redemarrage OK
```

Le scénario mesure l'encre peinte dans la zone de texte avant et après mise en
forme (189 → 399 pixels sombres), vérifie le déplacement de la ligne centrée,
puis redémarre sur le même disque et rouvre `/docs/wordpad-riche.rtf`.

## Preuve QEMU — Lecteur multimédia

Commande :

```
python3 tools/qemu/w11_media.py windclone-0.1.962.iso
```

Sortie complète :

```
    media: ouvert, 5 fichiers (Musique, Videos, Windows/media), volume initial 54%
    media: selection Windows/media/Alarm01.wav -> 61784 (wav pcm 22050 Hz 1 ch 8 bit 2800 ms)
    media: lecture reelle -> position 1114 ms / 2800 ms (avance), duree affichee 2800 ms
    media: Espace -> pause, position figee
    media: fleche Droite -> 2114 ms, fleche Gauche -> 1113 ms (saut avant/arriere)
    media: Espace -> reprise a 1112 ms
    media: bouton Arret -> flux coupe, position revenue au debut
    media: volume -> 59% puis retour 54% (agit sur le mixeur)
    media: liste de lecture -> 2 morceaux ajoutes (Alarm01, chimes)
    media: fleche Bas -> morceau suivant chimes.wav lu, position 0 ms / 2500 ms
    media: clic sur la liste de lecture -> Alarm01.wav relu
    ok: media -> /Windows/media lu sur SB16, pause/reprise Espace, position qui avance, saut avant/arriere aux fleches, arret, volume, duree affichee, liste de lecture (Bas et clic) OK
```

Les captures PNG restent locales (`/tmp/wc-wordpad962-*.png`,
`/tmp/wc-media962*.png`) et ne sont pas versionnées.
