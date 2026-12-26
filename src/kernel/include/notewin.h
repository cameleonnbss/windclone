#ifndef NOTEWIN_H
#define NOTEWIN_H

void notewin_open(const char *path);
int notewin_active(void);
void notewin_find_next(void);
void notewin_close(void);
void notewin_session_save(void);
int  notewin_request_close(void); /* 1 if close deferred (dirty) */
void notewin_draw(int x, int y, int w, int h);
void notewin_click(int mx, int my, int wx, int wy, int ww, int wh);
void notewin_key(int ch);
void notewin_save_direct(void);
void notewin_wheel(int delta);
void notewin_drop_file(const char *path);
int  notewin_ctx_allowed(void);
void notewin_ctx_action(int action);

#endif