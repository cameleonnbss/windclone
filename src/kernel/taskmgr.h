/* WindClone — Task Manager: full-screen. */
#ifndef TASKMGR_H
#define TASKMGR_H

void taskmgr_open(void);
int  taskmgr_active(void);
void taskmgr_close(void);
void taskmgr_key(int ch);
void taskmgr_frame(int mx, int my, int left);
void taskmgr_draw(int W, int H);

#endif