/* vrecwin.h — Outil Capture video (enregistrement d'une zone en images). */
#ifndef WCL_VRECWIN_H
#define WCL_VRECWIN_H

void vrec_open(void);
void vrec_close(void);
int  vrec_active(void);
int  vrec_wants_frame(void);
void vrec_draw(int x, int y, int w, int h);
void vrec_click(int mx, int my, int x, int y, int w, int h);
void vrec_key(int ch);

#endif
