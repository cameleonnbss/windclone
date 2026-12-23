/* WindClone — Calendrier. */
#ifndef WINDCLONE_CALENDARWIN_H
#define WINDCLONE_CALENDARWIN_H
void calendarwin_open(void);
int  calendarwin_active(void);
void calendarwin_close(void);
void calendarwin_draw(int x, int y, int w, int h);
void calendarwin_click(int mx, int my, int x, int y, int w, int h);
void calendarwin_key(int ch);
int  calendarwin_tick(void);
#endif
