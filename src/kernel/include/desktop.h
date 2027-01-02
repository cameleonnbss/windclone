/* WindClone — desktop shell (Phase 8).
 *
 * desktop_frame() paints one full frame — wallpaper, icons, windows,
 * taskbar, cursor — and applies whatever the mouse did since the last one:
 * click to focus, drag by the title bar, double-click the title bar to
 * maximise or restore, minimise / maximise / close from the title-bar
 * buttons, restore from the taskbar, reopen from an icon, and open or dismiss
 * the tray clock's month calendar.
 * Called after boot and whenever the keyboard or the mouse has something.
 *
 * Does nothing when there is no framebuffer (BIOS text-mode fallback).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DESKTOP_H
#define WINDCLONE_DESKTOP_H

void desktop_frame(void);
void desktop_tick(void);
void desktop_taskbar_load(void);

/* Shared Windows clipboard (text). */
extern char wc_clip[2048];
extern int  wc_clip_len;

/* True when the desktop has motion of its own to show — the wallpaper's phase
 * has moved since the last frame. The idle loop ORs this into its redraw
 * decision, so a background that drifts does not need a mouse packet to keep
 * moving. False with no framebuffer or no cached wallpaper (nothing moves). */
int desktop_wants_frame(void);

/* Open a real window on the desktop for a program the shell just launched, bound
 * to its surface slot and pid. It is a full window — draggable title bar,
 * minimise / maximise / close, a taskbar button — whose body is that program's
 * own text (shell_program_draw). The window is created here and owned by the
 * desktop, but it *outlives the process*: when the program finishes the window
 * stays, showing the exit code, until the user closes it. `slot < 0` is a no-op
 * (the shell had no window room and told the program to use the terminal). Called
 * from the shell's launch path, never from an IRQ. */
void wm_open_program(int slot, int pid);

/* Close the program window bound to `pid`, if one is open. Does not signal
 * the process: the window is a view, and closing it is not an exit request.
 * Returns 0 when a window was closed, -1 when none matched. */
int desktop_close_program_window(int pid);

/* Toggle fullscreen for the live program window owned by `pid`: fill the whole
 * screen when normal, restore its saved geometry when already fullscreen.
 * Returns 1 (fullscreen on), 0 (restored) or -1 when no such window exists. */
int desktop_toggle_fullscreen(int pid);

/* Caption buttons of a frameless window (the browser draws its own Edge
 * strip). action 0 minimises, 1 maximises or restores. Returns 0/1 or
 * -WC_ENOENT when no live program window belongs to pid. */
int desktop_window_caption(int pid, int action);

struct wc_pointer_info;
/* Copy the pointer snapshot for `pid`'s program window into `out`. 0 on
 * success, -WC_ENOENT when no live window is bound to that pid. */
int desktop_pointer_info(int pid, struct wc_pointer_info *out);
int desktop_win32_pointer(int slot, struct wc_pointer_info *out);

/* Consume the wheel delta accumulated for the program window owned by pid.
 * Positive is up. Returns 0 when no wheel event is pending for that pid. */
int desktop_wheel_take(int pid);

/* Toggle maximise/restore for a built-in kernel window kind (media player).
 * Returns 1 (maximised), 0 (restored) or -1 when the window is not open. */
int desktop_toggle_kind_fullscreen(int kind);
int desktop_media_fullscreen_toggle(void);

/* The pid of the program whose window is on top, or 0 when the keyboard belongs
 * to the console. The idle loop asks this for every keystroke: a program that has
 * claimed the keyboard (by calling read(0)) keeps receiving keys only while this
 * says its pid, so clicking past its window — minimising it, raising another, or
 * the process dying while its window stays to show an exit code — hands typing
 * straight back to the prompt. Transfers are one-way here: this reports the
 * window manager's opinion and never takes or grants a claim itself. */
int desktop_key_pid(void);
int desktop_term_focused(void);

/* The live settings state. Parametres calls these instead of reaching into
 * this file's private palette: the wrapper repaints the cache and asks for a
 * whole frame, so the tile a user clicks is the wallpaper they get. */
void desktop_wall_set(int style);
void desktop_wall_image_set(const char *path);
void desktop_accent_set(int idx);
uint32_t desktop_accent_color(void);
void desktop_set_anim(int on);
void desktop_set_theme(int on);
int  desktop_theme(void);
void desktop_lang_changed(void);
void desktop_set_ui_scale(int v);
int  desktop_ui_scale(void);
void desktop_set_icon_size(int idx);
void desktop_taskbar_set_autohide(int on);
int  desktop_switcher_active(void);
void desktop_request_paint(void);
int  desktop_wall_style(void);
int  desktop_accent_index(void);
int  desktop_volume(void);
void desktop_volume_set(int v);
void desktop_trash_changed(void);
void desktop_files_changed(void);

/* Session account facts for Parametres: whether a password was set at the
 * sign-in screen, and which keyboard layout that screen chose. Both reset on
 * reboot until a writable disk exists. */
int  desktop_account_has_password(void);
void desktop_account_set_name(const char *name);
int  desktop_account_change_password(const char *oldp, const char *newp);
int  desktop_account_has_pin(void);
int  desktop_account_set_pin(const char *pin);
void desktop_lock_now(void);
int  desktop_account_clear_pin(void);
int  desktop_account_add(const char *name, const char *password);
int  desktop_account_azerty(void);
void desktop_account_load(void);
void desktop_open_help_html(const char *topic);
void desktop_open_installer(void);
void desktop_open_paint(const char *path);
void desktop_open_media(const char *path);
void desktop_open_photo(const char *path);
void desktop_open_recorder(void);
void desktop_open_pdf(const char *path);
void desktop_open_wordpad(const char *path);
void desktop_open_weather(void);
void desktop_open_note(const char *path);
void desktop_open_sticky(void);
void desktop_open_snip(void);
void desktop_open_wincraft(void);
void desktop_open_doom(void);
void desktop_open_tetris(void);
void desktop_open_solitaire(void);
void desktop_open_calendar(void);
void desktop_open_clock(void);
void desktop_open_video(void);
void desktop_open_camera(void);
void desktop_open_contacts(void);
void desktop_open_phone(void);
void desktop_open_todo(void);
void desktop_snip_begin(int mode);
void desktop_launch_app(const char *name);
void desktop_open_file(const char *path);
/* Shared association chooser (source 0 = Explorer, 1 = desktop) and a modal
 * message box. The chooser offers Bloc-notes, Paint, Photos and the terminal
 * editor; "Toujours utiliser" stores the choice in /assoc.ini. */
void desktop_open_with_dialog(const char *path, int source);
void desktop_show_message(const char *title, const char *text);
void desktop_launch_file_with(const char *path, int app);
void desktop_notify(const char *title, const char *text, int icon);
void desktop_notify_update(const char *version, int staged);
void desktop_notify_calc_changed(void);
void desktop_notify_note_closed(int still_dirty);
void desktop_clipboard_history_push(const char *text, int len);
void desktop_open_devmgr(void);
void desktop_open_taskmgr(void);
void desktop_open_store(void);
void desktop_open_eventlog(void);
void desktop_uac_request(const char *action, int pending);
void desktop_open_terminal_at(const char *path); /* Explorer: open terminal / command prompt in folder */
void desktop_set_term_title(const char *t);
int  desktop_task_count(void);
int  desktop_task_info(int idx, int *out_id, char *name, int namesz,
                      int *out_state, uint64_t *out_ticks);
void desktop_task_kill(int id);
int  desktop_close_program_pid(int pid);

/* 1 when `pid` owns an open program window (Application group in the Task
 * Manager). Closing a window without killing the process keeps it here. */
int  desktop_pid_has_window(int pid);

/* Read by Parametres' animation switch. */
extern int ui_anim;
int desktop_ctx_menu_open(void);
int desktop_tab_cycles(void);
extern int ui_theme;
extern int ui_scale;

/* One system key, as the keyboard driver spells it (WC_SYS_* in keyboard.h):
 * Alt+Tab steps the window switcher, releasing Alt commits the choice, the
 * Windows key toggles the start menu, Win+D shows or restores the desktop,
 * Win+Left/Right tile the focused window, Win+Up maximises it, Win+Down
 * restores or minimises it, Ctrl+Alt+W cycles the wallpaper. A shortcut also
 * dismisses an open calendar flyout first. Called
 * from the idle loop with the desktop up; a no-op without a framebuffer, where
 * there is no window to switch to and no panel to open. */
void desktop_key(int ev);
void desktop_touch_input(void);

/* --- the Run dialog (Win+R) -------------------------------------------
 * While the box is open it owns typing: the idle loop asks desktop_typing()
 * before it offers a character to a program or the prompt, and hands every
 * byte to desktop_key_char(). Enter runs the line through the shell's own
 * command path, Escape closes the box, Backspace edits. 1 = the character was
 * consumed here; 0 = no dialog is open and the caller keeps its old route. */
int  desktop_typing(void);
int  desktop_secure_open_active(void);
extern int taskbar_at_top;
extern int taskbar_seconds;
extern int taskbar_small_icons;
extern int desktop_icon_size;
int  desktop_shutdown_box_active(void);
int  desktop_power_confirm_active(void);
int  desktop_power_screen_active(void);
int  desktop_program_winid(const char *prog);
void desktop_taskbar_pin(int id, int on);
int  desktop_taskbar_is_pinned(int id);
int  desktop_taskbar_app_is_pinned(const char *prog);
void desktop_taskbar_app_pin(const char *prog, int on);
void desktop_taskbar_app_launch(int idx);
void desktop_recent_add(int id, const char *name);
void desktop_note_recent(const char *path);
int  desktop_run_is_open(void);
int  desktop_key_char(int ch);

/* True when the focused window is File Explorer. The keyboard driver claims
 * Ctrl+N as "new folder" only there, so the browser's next-tab chord reaches
 * the focused program as a control byte. */
int desktop_explorer_focused(void);
int desktop_notewin_focused(void);
/* True when Photos is focused: the left/right arrows move between pictures
 * instead of being sent as an xterm CSI sequence. */
int desktop_photos_focused(void);
/* True when the Calculator is focused: the four arrows pan the graph grid
 * instead of being sent as an xterm CSI sequence. */
int desktop_calc_focused(void);
void desktop_open_explorer(const char *path);

/* True when the focused window is a built-in editor or Explorer that consumes
 * Ctrl+C/V/X as desktop shortcuts. A live program window or the terminal gets
 * the control bytes instead, so a program can copy/paste for itself and the
 * console can implement its own interrupt/paste policy. */
int desktop_ctrl_shortcut_owned(void);
int desktop_delete_shortcut_owned(void);
/* True when no window is focused and the desktop has a selection that arrow
 * keys, Enter and Ctrl+A should pilot instead of leaking to the console. */
int desktop_selection_owned(void);
int desktop_select_all_owned(void);

/* Benchmarks internes (commande shell perfbench) : rendu complet, ouverture
 * de la Calculatrice, bascule de fenetre. Renvoient des cycles RDTSC. */
uint64_t desktop_perf_render(int reps);
uint64_t desktop_perf_open(int reps);
uint64_t desktop_perf_switch(int reps);

#endif

void desktop_oobe_activate(void);
