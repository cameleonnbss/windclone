/* WindClone — To Do. */
#ifndef WINDCLONE_TODO_H
#define WINDCLONE_TODO_H
void todowin_open(void);
int  todowin_active(void);
void todowin_close(void);
void todowin_draw(int x, int y, int w, int h);
void todowin_click(int mx, int my, int x, int y, int w, int h);
void todowin_key(int ch);
int  todowin_tick(void);
#endif
