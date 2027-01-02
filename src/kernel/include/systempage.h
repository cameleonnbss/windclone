/* WindClone — Page Systeme facon Windows 11 (nom de l'appareil, renommage,
 * specifications, licence) affichee dans la categorie SYSTEME du panneau de
 * configuration. Le code vit dans ce fichier dedie pour garder settings.c et
 * controlwin.c legers. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_SYSTEMPAGE_H
#define WINDCLONE_SYSTEMPAGE_H

/* Draw the system page inside the control panel content area. */
void systempage_draw(int x, int y, int w);

/* Mouse click at (mx, my); returns 1 when the page consumed it. */
int systempage_click(int mx, int my, int x, int y, int w);

/* Keyboard input while the page is active; returns 1 when consumed. */
int systempage_key(int ch);

/* Journal for the page opening / closing. */
void systempage_shown(void);
void systempage_closed(void);

#endif
