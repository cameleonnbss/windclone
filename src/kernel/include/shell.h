/* WindClone — the command line (Phase 5, inside a Phase 8 window).
 *
 * A shell is three things: a line editor, a parser, and a way to start
 * programs. This one has all three on purpose — `hello` really does load
 * /bin/hello from the initrd and run it in ring 3, then comes back to the
 * prompt. Text is kept in a character grid and redrawn every frame, so the
 * window can be dragged without losing the scrollback.
 *
 * The fourth thing is new, and it is the one that changed what the other three
 * can promise: the shell owns a slot in the process table (pid 1, see proc.h),
 * so a program started here is its *child* rather than a guest call — it has a
 * pid, it can spawn and wait and kill, and it can be killed.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SHELL_H
#define WINDCLONE_SHELL_H

/* Seed the banner and the first prompt. */
void shell_init(void);
void shell_set_user(const char *name);

/* Feed one key from keyboard_take_char(). */
void shell_key(int c);
void shell_sel_begin(int mx, int my, int gx, int gy);
void shell_sel_tick(int down, int mx, int my);

/* Run one whole command line as if it had been typed at the prompt and Enter
 * pressed: `%VAR%` expansion, IF/FOR, the built-ins and the /bin lookup all
 * take the same path. This is what the desktop's Run dialog (Win+R) calls.
 * The line is cut to the prompt's own column limit, the half-typed prompt line
 * is preserved across the call, and the line is not added to history — a
 * dialog is not the prompt. Returns 0, or -1 for a NULL/empty line. */
int shell_exec_line(const char *line);

/* Start /bin/<name> as the shell's own child: the same lookup, the same
 * terminal as its stdout and the same pid/exit-code lines as a word typed at
 * the prompt — only the log says who asked. This is what the desktop's start
 * menu calls, so a mouse click runs a program instead of describing one. It is
 * *asynchronous*: it places the process in the table and returns while the
 * program is still running, so the idle loop keeps painting and the terminal
 * keeps receiving the program's output; the exit-code line arrives later, from
 * the visit that runs it to its end. Called from the idle loop, never from an
 * IRQ. 0 = the program was launched (the code is not known yet, only the pid);
 * -1 = no such program, the loader refused it, or there was no room in the
 * table. */
int shell_launch(const char *name);

/* cmd's %ERRORLEVEL%: the exit code of the last program the shell ran. The
 * reaper hands it over as each child is collected (proc.c), and a command that
 * never became a process gets cmd's own 9009 ("is not recognized as an internal
 * or external command"). The shell answers the reference from this state; a
 * built-in leaves it alone, because a built-in has no exit code to report. */
void shell_set_errorlevel(int code);
void shell_hold_errorlevel(void);
int  shell_errorlevel_held(void);

/* Position the prompt in an existing folder (Explorer "Open in Terminal").
 * Returns 0 on success, -1 when the path is not a directory. */
int shell_set_cwd(const char *path);

/* Paint the grid at (x,y); `width` and `height` are the window body, which
 * sets how many live rows fit (issue #84). */
void shell_draw(int x, int y, int width, int height);

/* Scrollback view (issue #84): wheel notches (+ = up) and page steps
 * (+1 = Page Up, -1 = Page Down) move the window over the kept history. */
void shell_term_wheel(int delta);
void shell_term_scroll_page(int dir);

/* Terminal tabs and profiles (0.1.604): up to four tabs with their own grid,
 * title and profile (cmd / powershell), persisted in /term.ini. */
int  shell_term_tab_count(void);
int  shell_term_tab_active(void);
const char *shell_term_tab_title(int i);
int  shell_term_tab_width(int i);
int  shell_term_tab_hit(int mx, int my, int left, int top, int right);
void shell_term_tab_select(int i);
void shell_term_new_tab(int profile);
void shell_term_close_tab(int i);
void shell_term_close_active(void);
void shell_term_clear(void);
void shell_term_select_all(void);
void shell_term_cycle(int dir);
int  shell_term_copy(void);
void shell_term_split_toggle(void);
int  shell_term_split_open(void);
int  shell_term_split_click(int mx, int my, int x, int y, int width);
int  shell_term_split_mouse(int mx, int x, int width, int left);

/* True when the shell changed something (so the compositor can redraw). */
int  shell_dirty(void);
int  shell_dirty_content(void);
int  shell_blink(void);
void shell_clear_dirty(void);

/* --- a program's own window ------------------------------------------
 * Each launched program gets a text surface of its own, bound to the pid the
 * shell was given. The console sink routes that running program's write(1) here
 * instead of into the terminal, so its output belongs to a window the user can
 * move, overlap and — once it finishes — close. The desktop drives the window
 * chrome; the shell owns the text and the pid binding. See shell.c. */

/* Give the just-launched program a surface. Returns its slot id (0..), or -1
 * when all are still held by windows not yet closed. Called from the launch
 * path before the window is opened. */
int  shell_program_open(const char *name, int pid);

/* Once a frame: notice any window whose process stopped owning a CPU, record its
 * exit code, mark it finished (the window stays), and log the fact. */
void shell_program_pump(void);

/* The window's read-only view of a program surface, by slot id. */
const char *shell_program_name(int slot);
int  shell_program_live(int slot);
int  shell_program_exit_code(int slot);

/* Paint a program's surface into a window body (no prompt, no cursor). */
void shell_program_draw(int slot, int x, int y, int width, int height);
/* Same, but stretch a raster frame over the whole body (fullscreen). */
void shell_program_draw_fill(int slot, int x, int y, int width, int height);

/* Run a .bat file from any path (desktop file association). */
/* Win32 program window surface (v0.1.502): open a desktop window, hand it a
 * pixel frame (0xRRGGBB) and close it. */
int  shell_win32_surface_open(const char *title);
void shell_win32_surface_put(int slot, const uint32_t *px, int w, int h);
void shell_win32_surface_close(int slot);

int  shell_run_bat_file(const char *path);

/* Non-zero when any program surface changed since it was last painted, so a
 * running program repaints the desktop on its own — exactly as the terminal does. */
int  shell_program_dirty_any(void);
void shell_program_clear_dirty_all(void);

/* Non-zero when *this* slot's surface changed since it was last painted, so the
 * compositor can damage only the window whose text moved (0 for a free slot). */
int  shell_program_dirty_slot(int slot);
/* Dirty raster rectangles (x,y,w,h in raster pixels) of a slot's picture, so
 * the compositor damages and recomposes only the patched region. */
int  shell_program_damage_rects(int slot, int *out, int max);
/* Map a raster rect to the screen rect the window painter draws it in. */
int  shell_program_map_rect(int slot, int x, int y, int width, int height, int fill,
                            int rx, int ry, int rw, int rh,
                            int *ox, int *oy, int *ow, int *oh);

/* The user closed the window: free its slot. Does not touch the process. */
void shell_program_close(int slot);

/* --- the pipeline's other end, read from inside a syscall ---------------
 * `a | b` runs b with standard input bound to the bytes a produced. syscall.c
 * asks these two, because fd 0 has two possible sources now and only the shell
 * knows which is which: `bound` is non-zero while a stage has a pipeline behind
 * it, and `read` copies what is left of that buffer, reporting 0 at its end
 * exactly as a file does. Neither blocks — a stage that waited for a keystroke
 * would stop the pipeline forever — and outside a pipeline `bound` is 0 so the
 * keyboard path is byte-for-byte what it was. */
int      shell_pipe_bound(void);
uint64_t shell_pipe_read(void *dst, uint64_t len);

/* --- `<` : a file where the keyboard would be (v0.1.63) -------------------
 * The same border as the pipe's, for the other source: `sort < /tmp/a` reads
 * the file into one kernel buffer when the line is parsed, and these two hand
 * it to the program's fd 0. `shell_pipe_bound()` is asked first, so a stage
 * that already receives a pipe keeps receiving it; `bound` is 0 for every line
 * without `<`, which leaves the keyboard path exactly what it was. Neither
 * blocks, and `read` answers 0 at the end of the bytes — the end-of-file a
 * program's read loop already stops on. */
int      shell_input_bound(void);
uint64_t shell_input_read(void *dst, uint64_t len);

/* --- lot jeux/exe 0.1.764 : environnement reel et processus enfant _popen - */
/* The shell session's own environment (SET variables, PATH/CMDCMDLINE from
 * the session bootstrap): what GetEnvironmentStringsA returns for a PE. */
int      shell_env_count(void);
int      shell_env_at(int index, char *out, int cap);
int      shell_env_get(const char *name, char *out, int cap);
/* Run `/bin/sh -c <cmd>` as a real child process to completion, optionally
 * feeding `in` as its stdin and routing its stdout to Win32 pipe `sink_pipe`. */
int      shell_popen_run(const char *cmd, const char *in, int in_len,
                         int sink_pipe, int *exit_code);

#endif
