/* WindClone — Gestionnaire de périphériques. */
#ifndef WINDCLONE_DEVMGR_H
#define WINDCLONE_DEVMGR_H

void devmgr_open(void);
int  devmgr_active(void);
void devmgr_close(void);
void devmgr_draw(int x, int y, int w, int h);
void devmgr_click(int mx, int my, int wx, int wy, int ww, int wh);
void devmgr_key(int ch);
void devmgr_tick(void);

#endif
