/* WindClone — Explorateur de fichiers.
 *
 * A real file manager over the VFS: sidebar locations, a command bar with
 * new folder / copy / cut / paste / rename / delete, folder navigation,
 * selection and a modal name dialog. It lives in its own translation unit so
 * the window manager only has to forward a draw, a click and a key.
 */
#ifndef WINDCLONE_EXPLORER_H
#define WINDCLONE_EXPLORER_H

/* Draw inside the given body rectangle (below the title bar). */
void explorer_draw(int x, int y, int w, int h);

/* 1 = the press belonged to Explorer (including its modal dialog). */
int explorer_click(int x, int y, int w, int h, int mx, int my);

/* 1 = the right press belonged to Explorer (opens its context menu). */
int explorer_right_click(int x, int y, int w, int h, int mx, int my);

/* Mouse wheel over the Explorer window: signed delta, positive = up. */
void explorer_wheel(int x, int y, int w, int h, int mx, int my, int delta);

/* 1 while the new-folder or rename dialog owns the keyboard. */
int explorer_typing(void);

/* 1 = the character was consumed. Escape cancels, Enter commits. */
int explorer_key(int ch);

/* Open a location from outside: "docs", "tmp/Projets". Also logs the tab the
 * way the old tab strip did, so the serial contract stays readable. */
void explorer_open_at(const char *path);
const char *explorer_current_path(void);

/* Public wrappers for desktop keyboard shortcuts. */
int  explorer_active(void);
void explorer_copy(void);
void explorer_cut(void);
void explorer_paste(void);
void explorer_rename_selected(void);
void explorer_delete_selected(void);
void explorer_show_properties_selected(void);
void explorer_new_folder(void);
void explorer_select_all(void);
void explorer_go_parent(void);
void explorer_refresh(void);
void explorer_restore_selected(void);
void explorer_restore_all(void);
void explorer_empty_prompt(void);

/* Called by the shared file-op engine when a paste finishes or is cancelled:
 * updates the status line and rescans so counters and rows are current. */
void explorer_paste_result(int ok, int cut, int cancelled);

/* Drag and drop: the desktop owns the pointer drag loop and asks the Explorer
 * for its source, the drop target under the cursor and the drop execution. */
int  explorer_dnd_armed(int *dx, int *dy);
void explorer_dnd_start(void);
int  explorer_dnd_active(void);
const char *explorer_dnd_source(void);
void explorer_dnd_cancel(void);
/* Resolve the target inside an Explorer client rectangle. status: 0 none,
 * 1 valid folder candidate, 2 invalid non-folder row. Fills folder and rect. */
int explorer_drop_target(int x, int y, int w, int h, int mx, int my,
                         const char *src, char *folder, int foldcap,
                         int *hx, int *hy, int *hw, int *hh);
int explorer_drop_move(const char *src, const char *folder, int copy);
int explorer_drop_recycle(const char *src);
void explorer_drop_message(const char *msg);

#endif
