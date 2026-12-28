/* WindClone — WinCraft (voxel survival game window).
 *
 * C API called by the desktop shell. The world, renderer, player, mobs and
 * sounds live in wincraft.c; menus, inventory, crafting and the HUD live in
 * wincraft_ui.cpp. SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WINCRAFT_H
#define WINDCLONE_WINCRAFT_H

#ifdef __cplusplus
extern "C" {
#endif

void wincraft_open(void);
int  wincraft_active(void);
void wincraft_close(void);
void wincraft_draw(int x, int y, int w, int h);
void wincraft_click(int mx, int my, int button, int wx, int wy, int ww, int wh);
void wincraft_key(int ch);
void wincraft_wheel(int delta);
int  wincraft_frame(int mx, int my, int left, int right, int focused,
                    int wx, int wy, int ww, int wh);
int  wincraft_wants_frame(void);
int  wincraft_captures_mouse(void);
int  wincraft_take_quit(void);

/* Callbacks used by wincraft_ui.cpp. */
void wincraft_draw_item_icon(int item, int x, int y, int sz);
void wincraft_draw_title_bg(int x, int y, int w, int h);
void wincraft_draw_gui_bg(int x, int y, int w, int h);
void wincraft_log(const char *msg);

#ifdef __cplusplus
}
#endif

#endif
