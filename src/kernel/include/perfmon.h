/* perfmon.h — Moniteur de performance (fenetre dediee, mesures reelles). */
#ifndef WCL_PERFMON_H
#define WCL_PERFMON_H

void perfmon_open(void);
void perfmon_close(void);
int  perfmon_active(void);
int  perfmon_wants_frame(void);
void perfmon_draw(int x, int y, int w, int h);
void perfmon_click(int mx, int my, int x, int y, int w, int h);
void perfmon_key(int ch);

#endif
