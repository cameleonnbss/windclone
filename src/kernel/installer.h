/* WindClone — graphical installer (full-screen, keyboard-driven). */
#ifndef INSTALLER_H
#define INSTALLER_H

void installer_open(void);
int  installer_active(void);
void installer_close(void);
void installer_key(int ch);
void installer_draw(int W, int H);

#endif