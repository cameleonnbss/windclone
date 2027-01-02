/* WindClone — modes graphiques VESA/VBE et curseur matériel VMware SVGA-II.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_VESA_H
#define WINDCLONE_VESA_H

/* Détecte les ports Bochs VBE dispi (0x1CE/0x1CF) et, si présent, le
 * contrôleur VMware SVGA-II (PCI 15ad:0405). Initialise le FIFO SVGA et le
 * curseur matériel 16x16. Retourne 1 si un mode à chaud est possible. */
int  vesa_init(int width, int height);

/* 1 si un contrôleur VBE/SVGA permet de changer de résolution à chaud. */
int  vesa_available(void);
const char *vesa_backend(void);

/* Programme une nouvelle résolution (largeur x hauteur, 32 bpp). Le
 * framebuffer physique reste le même (BAR1 / LFB). Retourne 0 si accepté. */
int  vesa_set_mode(int w, int h);

/* Curseur matériel : disponible si le FIFO SVGA a accepté DEFINE_CURSOR. */
int  vesa_hw_cursor_available(void);
void vesa_hw_cursor_move(int x, int y);
void vesa_hw_cursor_show(int on);

#endif
