/* WindClone — WordPad: éditeur de texte riche léger (.txt et .rtf simple). */
#ifndef WORDPAD_H
#define WORDPAD_H

void wordpad_open(const char *path);
void wordpad_find_next(void);
int  wordpad_active(void);
void wordpad_close(void);
int wordpad_request_close(void);
void wordpad_draw(int x, int y, int w, int h);
void wordpad_click(int mx, int my, int wx, int wy, int ww, int wh);
void wordpad_key(int ch);
int  wordpad_ctx_allowed(void);
void wordpad_ctx_action(int action);

#endif
