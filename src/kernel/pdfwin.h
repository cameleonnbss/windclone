/* WindClone — Visionneuse PDF: rendu basique de pages PDF. */
#ifndef PDFWIN_H
#define PDFWIN_H

void pdfwin_open(const char *path);
int  pdfwin_active(void);
void pdfwin_close(void);
void pdfwin_draw(int x, int y, int w, int h);
void pdfwin_click(int mx, int my, int wx, int wy, int ww, int wh);
void pdfwin_key(int ch);

#endif
