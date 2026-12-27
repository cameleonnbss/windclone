/* WindClone — Tetris (falling blocks game window). C API called by the
 * desktop shell. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_TETRIS_H
#define WINDCLONE_TETRIS_H

void tetris_open(void);
int  tetris_active(void);
void tetris_close(void);
void tetris_draw(int x, int y, int w, int h);
void tetris_click(int mx, int my, int button, int wx, int wy, int ww, int wh);
void tetris_key(int ch);
int  tetris_frame(void);          /* per desktop frame: raw keys + gravity */
int  tetris_wants_frame(void);    /* 1 when the board needs a repaint */
int  tetris_captures_mouse(void);
void tetris_focus_lost(void);   /* drain raw keys and pause on focus loss */

#endif
