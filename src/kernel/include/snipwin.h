/* WindClone — Outil Capture d'écran. */
#ifndef WINDCLONE_SNIPWIN_H
#define WINDCLONE_SNIPWIN_H
void snipwin_open(void);
int  snipwin_active(void);
void snipwin_close(void);
void snipwin_draw(int x, int y, int w, int h);
void snipwin_click(int mx, int my, int x, int y, int w, int h);
void snipwin_key(int ch);
int  snipwin_tick(void);
int  snipwin_wants_frame(void);
void snipwin_saved(const char *path, int w, int h);
#endif
