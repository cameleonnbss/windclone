/* WindClone — Téléphone. */
#ifndef WINDCLONE_PHONE_H
#define WINDCLONE_PHONE_H
void phonewin_open(void);
int  phonewin_active(void);
void phonewin_close(void);
void phonewin_draw(int x, int y, int w, int h);
void phonewin_click(int mx, int my, int x, int y, int w, int h);
void phonewin_key(int ch);
int  phonewin_tick(void);
#endif
