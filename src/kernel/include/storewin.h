/* WindClone — Store: catalogue d'applications Windows 11 de WindClone. */
#ifndef STOREWIN_H
#define STOREWIN_H

void storewin_open(void);
int  storewin_active(void);
void storewin_close(void);
int  storewin_take_close(void);
void storewin_draw(int x, int y, int w, int h);
void storewin_click(int mx, int my, int x, int y, int w, int h);
void storewin_right_click(int mx, int my, int x, int y, int w, int h);
void storewin_key(int ch);

#endif
