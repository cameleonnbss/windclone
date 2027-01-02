/* WindClone — Gestionnaire des tâches: windowed process manager. */
#ifndef TASKMGR_H
#define TASKMGR_H

void taskmgr_open(void);
int  taskmgr_active(void);
void taskmgr_close(void);
void taskmgr_key(int ch);
void taskmgr_click(int mx, int my, int x, int y, int w, int h);
void taskmgr_right_click(int mx, int my, int x, int y, int w, int h);
void taskmgr_frame(int mx, int my, int left);
int  taskmgr_wants_frame(void);
int  taskmgr_dirty_take(void);
void taskmgr_draw(int x, int y, int w, int h);

#endif
