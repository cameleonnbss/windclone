/* WindClone — shared file clipboard and file operation engine.
 *
 * One clipboard for the Explorer and the desktop (copy/cut), and one paste
 * state machine they both drive. The state machine owns the overwrite prompt
 * ("Remplacer", "Conserver les deux" with the "- Copie" suffix, "Annuler") and
 * the simple progress window, so both surfaces behave the same way.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_FILECLIP_H
#define WINDCLONE_FILECLIP_H

#include <stdint.h>

#define FILECLIP_MAX 32

/* Empty the clipboard (no log). */
void fileclip_clear(void);

int  fileclip_count(void);
int  fileclip_is_cut(void);
const char *fileclip_item(int index);

/* Does this exact path currently sit on the clipboard as a cut item? Used to
 * dim the cut desktop icon the way Windows does. */
int  fileclip_is_cut_path(const char *path);

/* Replace the clipboard with n paths. cut=0 copy, cut=1 cut. Returns 0 or
 * -WC_EINVAL for an empty/oversized list. */
int  fileclip_set(const char *const *paths, int n, int cut);

/* Start a paste of the clipboard into dest (a folder path, "" for C: root).
 * from_explorer picks the serial prefix the CI scenarios already read. Returns
 * 0 when a job or prompt started, negative when refused. */
int  fileclip_paste(const char *dest, int from_explorer);

/* 1 while a prompt or progress window is on screen. */
int  fileclip_modal(void);
/* 1 while the copy tasks are being executed (a frame should advance them). */
int  fileclip_running(void);

/* Advance one task. Returns 1 when something changed and a repaint is due. */
int  fileclip_tick(void);

/* Modal input. Both return 1 when consumed. */
int  fileclip_click(int mx, int my, int W, int H);
int  fileclip_key(int ch);

/* Paint the dialog or progress window above the desktop. */
void fileclip_draw(int W, int H);

/* 1 once after a finished/cancelled job, so the desktop rescans /Bureau. */
int  fileclip_take_refresh(void);

#endif
