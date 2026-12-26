#ifndef WINDCLONE_REGEDIT_H
#define WINDCLONE_REGEDIT_H
void regedit_open(void);
int  regedit_active(void);
void regedit_close(void);
void regedit_draw(int x, int y, int w, int h);
void regedit_click(int mx, int my, int x, int y, int w, int h);
void regedit_key(int ch);
#endif
