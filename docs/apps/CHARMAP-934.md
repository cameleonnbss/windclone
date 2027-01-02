# Éditeur de caractères (0.1.934, issue #433)

## Ce qui a été livré

Nouvelle application `src/kernel/ui/apps/charmap.c` (+ `include/charmap.h`),
déclarée dans `Makefile` (`KERNEL_W11_APPS`) et dans le registre des applis du
bureau (`startmenu.c` : `kernel_apps`, alias `charmap`/`caracteres`, icône ;
`i18n.c` : « Éditeur de caractères » ; `desktop.c` : `WIN_CHARMAP`, icône,
barre des tâches, Exécuter et shell).

- **Fenêtre dédiée** : grille 16 × 16 de **256 glyphes** `U+0020`–`U+011F`
  dessinés avec le moteur de texte existant (`gfx_text_ui`).
- **Navigation au clavier** : flèches (gauche/droite/haut/bas) dans la grille,
  journal `charmap: selected U+XXXX`.
- **Nom et code** : panneau de détail avec aperçu agrandi, code `U+XXXX`,
  décimal, nombre d'octets UTF-8 et nom usuel/alias.
- **Recherche par nom ou par code** : `0041`, `U+0041`, `65`, `majuscule`,
  `eacute`… Correspondance exacte casse comprise d'abord, puis insensible à la
  casse. Journal `charmap: search '<requete>' matches=N sel=U+XXXX`.
- **Copie réelle** : mêmes données que Ctrl+C (`wc_clip` / `wc_clip_len`,
  `desktop_clipboard_history_push()` pour Win+V), journal
  `charmap: copy char U+0041 bytes=1`, puis relecture du presse-papiers
  `charmap: clipboard readback bytes=1 hex=41`.
- Souris : clic sur une cellule, bouton « Copier (Entree) ». Touche Entrée :
  copier.

## Preuve QEMU

```
python3 tools/qemu/charmap.py windclone-0.1.934.iso
```

ISO 0.1.934 reconstruite sur main 0.1.933 (`make -j4`, 184 598 528 octets), disque neuf :

1. Run > `charmap` : `charmap: opened glyphs=256 range=U+0020-U+011F`,
   `charmap: selected U+0041`.
2. Clic sur la cellule U+0041 : `charmap: selected U+0041`.
3. Flèche droite puis gauche : `charmap: selected U+0042`, puis
   `charmap: selected U+0041`.
4. Recherche `0041` : `charmap: search '0041' matches=1 sel=U+0041`.
5. Entrée : `charmap: copy char U+0041 bytes=1`,
   `charmap: clipboard readback bytes=1 hex=41`.
6. Bloc-notes, Ctrl+V : `notewin: pasted 1`.
7. Réouverture, recherche `eacute` :
   `charmap: search 'eacute' matches=1 sel=U+00E9`, Entrée :
   `charmap: copy char U+00E9 bytes=2`,
   `charmap: clipboard readback bytes=2 hex=C3A9`.

Sortie du scénario : `ok: charmap -> Editeur de caracteres : 256 glyphes, clic
et fleches selectionnent U+0041 puis U+0042, recherche code '0041' -> copie
char U+0041 bytes=1, presse-papiers relu hex=41, collage Bloc-notes 1 octet ;
recherche nom 'eacute' -> U+00E9 copie bytes=2, presse-papiers relu hex=C3A9`,
code 0.

## Limite

La table couvre `U+0020`–`U+011F` (256 positions, dont 33 contrôles C1
affichés comme un point) et non tout Unicode.
