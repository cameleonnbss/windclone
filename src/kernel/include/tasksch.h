/* tasksch.h — Planificateur de taches Windows 11. */
#ifndef WCL_TASKSCH_H
#define WCL_TASKSCH_H

void tasksch_open(void);
void tasksch_close(void);
int  tasksch_active(void);
void tasksch_tick(void);
int  tasksch_wants_frame(void);
void tasksch_draw(int x, int y, int w, int h);
void tasksch_click(int mx, int my, int x, int y, int w, int h);
void tasksch_key(int ch);

#endif
