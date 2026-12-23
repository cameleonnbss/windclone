/* WindClone — Lecteur vidéo (lanceur). */
#ifndef WINDCLONE_VIDEOWIN_H
#define WINDCLONE_VIDEOWIN_H
void videowin_open(void);
int  videowin_active(void);
void videowin_close(void);
void videowin_draw(int x, int y, int w, int h);
void videowin_click(int mx, int my, int x, int y, int w, int h);
void videowin_key(int ch);
#endif
