/* WindClone — Reparation du disque depuis les Parametres : verification et
 * reparation du systeme de fichiers du magasin, resultat affiche et journalise.
 * Meme operation que l'entree F de la console de recuperation. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_REPAIRWIN_H
#define WINDCLONE_REPAIRWIN_H

void repairwin_draw(int x, int y, int w, int h);
int  repairwin_click(int mx, int my, int x, int y, int w, int h);
int  repairwin_key(int ch);
void repairwin_reset(void);

#endif
