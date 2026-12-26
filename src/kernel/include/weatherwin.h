/* WindClone — Météo: météo réseau réelle via la pile TLS du noyau. */
#ifndef WEATHERWIN_H
#define WEATHERWIN_H

void weatherwin_open(void);
int  weatherwin_active(void);
void weatherwin_close(void);
void weatherwin_draw(int x, int y, int w, int h);
void weatherwin_click(int mx, int my, int wx, int wy, int ww, int wh);
void weatherwin_key(int ch);
int  weatherwin_tick(void);       /* 1 when the displayed state changed     */
int  weatherwin_wants_frame(void);

#endif
