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
int explorer_ctx_menu_open(void);

/* 1 = the character was consumed. Escape cancels, Enter commits. */
int explorer_key(int ch);

/* Open a location from outside: "docs", "tmp/Projets". Also logs the tab the
 * way the old tab strip did, so the serial contract stays readable. */
void explorer_open_at(const char *path);
void explorer_open_path(const char *full);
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
/* Recycle Bin window helpers: act on /Corbeille itself, whatever folder the
 * Explorer shows. Return 1/0 for one restore, restored count for all, and
 * deleted count for empty. */
int  explorer_trash_restore_one(const char *trashpath);
int  explorer_trash_restore_all(void);
int  explorer_trash_empty(void);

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

/* Lot 29: instance-aware API. inst 0 is the first window, inst 1 the second. */
void explorer_draw_inst(int inst, int x, int y, int w, int h);
int  explorer_click_inst(int inst, int x, int y, int w, int h, int mx, int my);
int  explorer_middle_click_inst(int inst, int x, int y, int w, int h, int mx, int my);
void explorer_tabs_tick_inst(int inst, int x, int y, int w, int h);
void explorer_reopen_tab_inst(int inst);
int  explorer_right_click_inst(int inst, int x, int y, int w, int h, int mx, int my);
void explorer_wheel_inst(int inst, int x, int y, int w, int h, int mx, int my, int delta);
int  explorer_typing_inst(int inst);
int  explorer_key_inst(int inst, int ch);
int  explorer_tree_key_inst(int inst, int ch); /* arrows/Enter on the folder tree */
void explorer_open_at_inst(int inst, const char *path);
void explorer_reset_instance(int inst);
void explorer_session_save(void);
int  explorer_take_close(int inst);
const char *explorer_current_path_inst(int inst);
void explorer_copy_inst(int inst);
void explorer_cut_inst(int inst);
void explorer_paste_inst(int inst);
void explorer_rename_selected_inst(int inst);
void explorer_delete_selected_inst(int inst);
void explorer_delete_permanent_selected_inst(int inst);
void explorer_toggle_details_inst(int inst);
void explorer_new_folder_inst(int inst);
void explorer_select_all_inst(int inst);
void explorer_go_parent_inst(int inst);
void explorer_refresh_inst(int inst);
void explorer_restore_selected_inst(int inst);
void explorer_restore_all_inst(int inst);
void explorer_empty_prompt_inst(int inst);
void explorer_show_properties_selected_inst(int inst);
void explorer_paste_result_inst(int inst, int ok, int cut, int cancelled);
int  explorer_dnd_armed_inst(int inst, int *dx, int *dy);
void explorer_dnd_start_inst(int inst);
int  explorer_dnd_active_inst(int inst);
const char *explorer_dnd_source_inst(int inst);
void explorer_dnd_cancel_inst(int inst);
int explorer_drop_target_inst(int inst, int x, int y, int w, int h, int mx, int my,
                              const char *src, char *folder, int foldcap,
                              int *hx, int *hy, int *hw, int *hh);
void explorer_drop_message_inst(int inst, const char *msg);
int  explorer_tab_drop_hit_inst(int inst, int x, int y, int mx, int my,
                                char *folder, int foldcap,
                                int *hx, int *hy, int *hw, int *hh);
void explorer_tab_drop_activate_inst(int inst, int tab_idx);

/* Persisted "Ouvrir avec" association table (/assoc.ini), readable text
 * ("txt=Bloc-notes"), shared by Explorer, desktop double-click and Settings. */
int  explorer_assoc_get(const char *ext);          /* explicit choice or -1 */
void explorer_assoc_set(const char *ext, int app); /* app 0..3 */
void explorer_assoc_clear(const char *ext);
void explorer_assoc_reset(void);
int  explorer_assoc_effective(const char *ext);    /* explicit, else default */
const char *explorer_assoc_name(int app);
const char *explorer_assoc_key(int app);
int  explorer_assoc_entry(int index, char *ext, int cap, int *app);

/* Shared file history (desktop + every Explorer window): Ctrl+Z / Ctrl+Y. */
enum { EX_H_NONE = 0, EX_H_RENAME, EX_H_MOVE, EX_H_RECYCLE, EX_H_COPY };
void explorer_history_record(int kind, const char *a, const char *b);
void explorer_history_record_batch_begin(int kind);
void explorer_history_record_batch_add(const char *a, const char *b);
void explorer_history_record_batch_commit(void);
void explorer_history_undo_inst(int inst);
void explorer_history_redo_inst(int inst);
void explorer_history_undo(void);
void explorer_history_redo(void);

#endif
