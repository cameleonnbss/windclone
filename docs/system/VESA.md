# Affichage VESA/VBE et curseur matériel (0.1.947)

WindClone programme le framebuffer linéaire 32 bpp remis par Limine. Depuis la
version 0.1.947, le noyau peut aussi changer la résolution à chaud et déléguer
le curseur au matériel.

## Matériels pilotés

- **Bochs VBE dispi** (ports `0x1CE`/`0x1CF`), présent sur `-vga std`, `-vga
  bochs` et `-vga vmware` : lecture de l'identifiant `0xB0C5`, du mode courant
  et de la VRAM ; programmation `XRES`, `YRES`, `BPP=32`, `VIRT_WIDTH`,
  `VIRT_HEIGHT`, puis `ENABLE = 0x41`.
- **VMware SVGA-II** (PCI `15ad:0405`, `-vga vmware`) : BAR0 E/S (index/valeur),
  BAR2 FIFO de 64 Kio mappé à `0x13000000`. Le noyau active le contrôleur,
  remplit l'en-tête du FIFO (`MIN=16`, `MAX=65536`, `NEXT`, `STOP`), envoie
  `SVGA_CMD_DEFINE_CURSOR` (flèche 16x16, 32 bpp, id 1) puis pilote
  `SVGA_REG_CURSOR_X/Y/ON`. Le curseur logiciel n'est plus dessiné quand le
  curseur matériel est actif ; il est masqué quand WinCraft capture la souris.

## Résolution au démarrage

La ligne de commande du noyau accepte `vesa=WxH` (par exemple
`vesa=1280x720`). La résolution est appliquée avant le premier composite ; le
framebuffer physique (BAR1 / LFB) ne change pas, seules la géométrie, la
taille du back buffer et la zone mappée sont mises à jour.

## Changement à chaud

Paramètres > Affichage propose 800x600, 1024x768, 1280x720 et 1280x1024. Un
clic appelle `gfx_set_mode()` (SVGA-II si présent, sinon VBE dispi), remappe
les pages nécessaires, réalloue le back buffer et demande un repaint complet.
Journal série : `vesa: svga mode WxH`, `gfx: mode WxH via svga+vbe`,
`settings: resolution WxH hot`.

## Preuve QEMU

```sh
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
PATH=/tmp/bin:$PATH python3 tools/qemu/vesa.py
```

Le scénario construit une variante de l'ISO avec `vesa=1280x720`, démarre
QEMU avec `-vga vmware`, vérifie le mode 1280x720, le curseur matériel
(`vesa: cursor_hw=1 id=1`, positions relues depuis les registres QEMU), puis
change la résolution depuis Paramètres (1280x720 → 800x600 → 1024x768) et
contrôle les captures QMP aux dimensions attendues. Sortie attendue :
`VESA-TEST OK`.
