/* WindClone — Horloge. */
#ifndef WINDCLONE_CLOCKWIN_H
#define WINDCLONE_CLOCKWIN_H
void clockwin_open(void);
int  clockwin_active(void);
void clockwin_close(void);
void clockwin_draw(int x, int y, int w, int h);
void clockwin_click(int mx, int my, int x, int y, int w, int h);
void clockwin_key(int ch);
int  clockwin_tick(void);
#endif
