/* WindClone — Lecteur multimédia: audio WAV PCM sur SB16 et métadonnées réelles. */
#ifndef MEDIAWIN_H
#define MEDIAWIN_H

void mediawin_open(const char *path);
int  mediawin_active(void);
void mediawin_close(void);
void mediawin_escape(void);
void mediawin_draw(int x, int y, int w, int h);
void mediawin_click(int mx, int my, int wx, int wy, int ww, int wh);
void media_record_toggle(void);
void mediawin_key(int ch);
int  mediawin_tick(void);
int  mediawin_wants_frame(void);

#endif
