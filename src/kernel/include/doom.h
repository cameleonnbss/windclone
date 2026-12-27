/* WindClone — DOOM (doomgeneric engine, Freedoom IWAD). C API called by the
 * desktop shell: one game tick per desktop frame, the keyboard is sampled
 * from the kernel scancodes inside doom_wc.c. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_DOOM_H
#define WINDCLONE_DOOM_H

#ifdef __cplusplus
extern "C" {
#endif

void doom_open(void);
int  doom_active(void);
int  doom_frame(void);
int  doom_take_quit(void);
void doom_close(void);
void doom_focus_lost(void);   /* release keys/mouse when the window loses focus */
void doom_draw(int x, int y, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
