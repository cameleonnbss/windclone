/* WindClone — Solitaire (Klondike patience game window). C API called by the
 * desktop shell. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_SOLITAIRE_H
#define WINDCLONE_SOLITAIRE_H

void solitaire_open(void);
int  solitaire_active(void);
void solitaire_close(void);
void solitaire_draw(int x, int y, int w, int h);
void solitaire_click(int mx, int my, int button, int wx, int wy, int ww, int wh);
void solitaire_key(int ch);
void solitaire_focus_lost(void);   /* drop selection and raw keys on blur */

#endif
