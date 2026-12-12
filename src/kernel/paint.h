/* WindClone — Paint: full-screen drawing canvas. */
#ifndef PAINT_H
#define PAINT_H

void paint_open(void);
int  paint_active(void);
void paint_close(void);
void paint_key(int ch);
void paint_frame(int mx, int my, int left);
void paint_draw(int W, int H);

#endif