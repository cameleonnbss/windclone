#ifndef EVENTLOG_H
#define EVENTLOG_H


void eventlog_open(void);
int eventlog_active(void);
void eventlog_close(void);
void eventlog_add(const char *text);
void eventlog_key(int ch);
void eventlog_draw(int x, int y, int w, int h);
void eventlog_click(int mx, int my, int x, int y, int w, int h);
void eventlog_frame(int mx, int my, int left);
int  eventlog_wants_frame(void);

#endif
