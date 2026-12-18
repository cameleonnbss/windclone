/* WindClone — Photos: visionneuse d'images BMP/PNG/JPEG en fenêtre WM. */
#ifndef PHOTOWIN_H
#define PHOTOWIN_H

void photowin_open(const char *path);
int  photowin_active(void);
void photowin_close(void);
void photowin_draw(int x, int y, int w, int h);
void photowin_click(int mx, int my, int wx, int wy, int ww, int wh);
void photowin_key(int ch);
int  photowin_tick(void);       /* 1 when a slideshow frame advanced */
int  photowin_wants_frame(void);

#endif
