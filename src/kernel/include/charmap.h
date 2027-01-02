/* charmap.h — Editeur de caracteres (table de 256 glyphes, recherche, copie). */
#ifndef WCL_CHARMAP_H
#define WCL_CHARMAP_H

void charmap_open(void);
void charmap_close(void);
int  charmap_active(void);
void charmap_draw(int x, int y, int w, int h);
void charmap_click(int mx, int my, int x, int y, int w, int h);
void charmap_key(int ch);

#endif
