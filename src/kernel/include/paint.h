/* WindClone — Paint: windowed drawing canvas. */
#ifndef PAINT_H
#define PAINT_H

void paint_open(void);
void paint_open_file(const char *path);
int  paint_active(void);
int  paint_capturing(void);
void paint_close(void);
int  paint_request_close(void);
void paint_key(int ch);
int  paint_frame(int mx, int my, int left, int wx, int wy, int ww, int wh);
void paint_draw(int x, int y, int w, int h);
void paint_drop_file(const char *path);

#endif
