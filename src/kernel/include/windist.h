/* WindClone — page Systeme, etat de la distribution et notes de version.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINDIST_H
#define WINDCLONE_WINDIST_H

void winsys_page(int x, int y, int w, int h, int mx, int my);
int  winsys_settings_click(int x, int y, int w, int mx, int my);
void winsys_ui_run(void);
void windist_ui_run(void);

int  winsys_version(char *out, int cap);
int  winsys_last_update(char *out, int cap);
int  winsys_machine_name(char *out, int cap);
void winsys_check_updates(void);

#endif
