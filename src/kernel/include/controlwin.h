#ifndef WINDCLONE_CONTROLWIN_H
#define WINDCLONE_CONTROLWIN_H
void controlwin_open(void);
void controlwin_open_page(int p);
int  controlwin_active(void);
void controlwin_close(void);
void controlwin_draw(int x, int y, int w, int h);
void controlwin_click(int mx, int my, int x, int y, int w, int h);
void controlwin_key(int ch);
void controlwin_uac_accepted(void);
#endif
