#ifndef CALCWIN_H
#define CALCWIN_H

void calcwin_open(void);
int  calcwin_active(void);
void calcwin_close(void);
void calcwin_draw(int x, int y, int w, int h);
void calcwin_click(int mx, int my, int wx, int wy, int ww, int wh);
void calcwin_key(int ch);

#endif