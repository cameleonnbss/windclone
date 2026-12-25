/* WindClone — Caméra. */
#ifndef WINDCLONE_CAMERA_H
#define WINDCLONE_CAMERA_H
void camerawin_open(void);
int  camerawin_active(void);
void camerawin_close(void);
void camerawin_draw(int x, int y, int w, int h);
void camerawin_click(int mx, int my, int x, int y, int w, int h);
void camerawin_key(int ch);
int  camerawin_tick(void);
#endif
