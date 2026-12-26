/* WindClone — Magnétophone: capture WAV réelle depuis l'entrée SB16. */
#ifndef RECORDER_H
#define RECORDER_H

void recorder_open(void);
int  recorder_active(void);
void recorder_close(void);
void recorder_draw(int x, int y, int w, int h);
void recorder_click(int mx, int my, int wx, int wy, int ww, int wh);
void recorder_key(int ch);
int  recorder_tick(void);
int  recorder_wants_frame(void);

#endif
