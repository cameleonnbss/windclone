/* WindClone — Reinitialisation de Windows : "Conserver mes fichiers" (reglages
 * et applications retires, fichiers utilisateur gardes) et "Tout supprimer"
 * (magasin efface), avec ecran de confirmation, progression reelle et
 * redemarrage propre. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_RESETWIN_H
#define WINDCLONE_RESETWIN_H

/* Idle button ("Reinitialiser ce PC") inside the content area (x, y, w, h). */
void resetwin_draw(int x, int y, int w, int h);

/* Mouse click at (mx, my) in window coordinates; returns 1 when consumed. */
int resetwin_click(int mx, int my, int x, int y, int w, int h);

/* Keyboard input while the reset dialog is open; returns 1 when consumed. */
int resetwin_key(int ch);

/* Close the dialog when the window closes (cancels choice or confirmation). */
void resetwin_reset(void);

#endif
