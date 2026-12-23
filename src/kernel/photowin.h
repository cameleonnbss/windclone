/* WindClone — Photos: visionneuse d'images BMP/PNG/JPEG en fenêtre WM. */
#ifndef PHOTOWIN_H
#define PHOTOWIN_H

#include <stdint.h>

/* Decode an image file (BMP/PNG/JPEG) into the shared RGB buffer. Returns
 * NULL on failure; the pointer stays valid until the next decode call. */
const uint8_t *photowin_decode_file(const char *path, int *w, int *h);

void photowin_open(const char *path);
int  photowin_active(void);
void photowin_close(void);
void photowin_draw(int x, int y, int w, int h);
void photowin_click(int mx, int my, int wx, int wy, int ww, int wh);
void photowin_drag(int mx, int my, int wx, int wy, int ww, int wh);
void photowin_release(int mx, int my, int wx, int wy, int ww, int wh);
void photowin_key(int ch);
void photowin_wheel(int delta);
void photowin_set_fullscreen(int on);
int  photowin_tick(void);       /* 1 when a slideshow frame advanced */
int  photowin_wants_frame(void);

#endif
