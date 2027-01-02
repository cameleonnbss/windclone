/* WindClone — PS/2 keyboard (8042 controller).
 * IRQ1 calls keyboard_irq(); keyboard_init() arms the port.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_KEYBOARD_H
#define WINDCLONE_KEYBOARD_H

void keyboard_init(void);
void keyboard_irq(void);

/* Choose the character layout. 1 = French AZERTY, 0 = US QWERTY. The scan
 * codes stay the same; only the character a key produces changes. */
void keyboard_set_layout(int azerty);
int  keyboard_layout(void);
int  keyboard_presses(void);
int  keyboard_releases(void);

/* Modifier state, for apps that need click-with-modifier gestures. */
int  keyboard_ctrl_down(void);
int  keyboard_shift_down(void);

/* 1 while the PS/2 set-1 make code `base` (0..127, low 7 bits) is held.
 * Games poll this for continuous movement (WASD, Space, Shift). */
int  keyboard_scancode_down(int base);

/* 1 while the E0-prefixed key with second make code `base` (0..127) is
 * held: arrows (Left 0x4B, Right 0x4D, Up 0x48, Down 0x50), Home/End,
 * Delete, Page Up/Down. DirectInput reports them as DIK 0x80|base. */
int  keyboard_ext_down(int base);

/* Raw make/break events for a game (DOOM): (down << 8) | base, base is the
 * set-1 scancode (0..0x7F), with 0x80 set for E0-prefixed keys (arrows).
 * -1 when empty. The desktop only drains it while DOOM is open. */
int  keyboard_take_raw(void);

/* Next decoded character for the shell, or -1 when the queue is empty.
 * Printable ASCII, plus '\n' (Enter) and '\b' (Backspace). */
int  keyboard_take_char(void);

/* --- the keyboard a program holds --------------------------------------
 * Everything above is the console's: one ring, drained by the idle loop into
 * the command line. This second ring is what lets a *program* read its own
 * keyboard, and the rule it implements is one sentence: the process that calls
 * read(0) owns the keys, and keeps them only while its window is on top.
 *
 * Why a claim rather than a route: an editor that cannot read the keyboard is a
 * viewer, and every earlier release refused fd 0 with -ENOSYS because the shell
 * really did own every IRQ1 byte. The owner is a single pid, not a table,
 * because only one window can be focused and only the focused one is offered
 * keys at all. A second program that reads takes the claim away, and the first
 * one's blocked read comes back answered with 0 bytes rather than sleeping on
 * a keyboard somebody else is now holding.
 *
 * Called from the idle loop (push) and from the syscall handler (pop, claim).
 * Never from IRQ context: the IRQ path still only ever fills the console ring
 * above, so a program cannot be handed a byte the decoder has not finished
 * turning into a character. */
void keyboard_own(int pid);        /* claim for `pid`; a new owner starts empty */
int  keyboard_owner(void);         /* the claiming pid, or 0 for the console    */
int  keyboard_push(int ch);        /* 1 = landed in the owner's ring, 0 = no owner */
int  keyboard_pop(int pid, void *buf, int len); /* bytes copied, 0 if not owner */
int  keyboard_pending(int pid);    /* 1 when pid owns keys and has bytes queued */

/* --- system keys: the shortcuts a desktop owns, not a document ---------
 * A character is not enough to say "Alt+Tab": the chord has no printable
 * spelling, and the Tab byte it would produce is a real character some other
 * customer may want (a program reading its keyboard gets the arrow keys this
 * way). So the decoder reports these as separate events on their own tiny
 * ring, drained by the idle loop and handed to the window manager, while the
 * character rings above keep carrying only what a line editor or a program
 * can read.
 *
 * The split is also what makes the shortcut *safe*: a chord that becomes an
 * event cannot leak a stray letter into the prompt, and a plain Tab is
 * untouched because the event is only pushed while Alt is held down.
 *
 * Values are stable: desktop_key() switches on them and the test harness
 * greps the serial lines they produce, so a renumbering is a visible change,
 * not a silent one. */
enum {
    WC_SYS_NONE = 0,
    WC_SYS_ALT_TAB,      /* Alt+Tab: step the window switcher            */
    WC_SYS_ALT_TAB_BACK, /* Alt+Shift+Tab: step backwards                */
    WC_SYS_ALT_UP,       /* Alt released: commit the switcher's choice   */
    WC_SYS_WIN,          /* Windows key released: toggle the start menu  */
    WC_SYS_CTRL_ESC,     /* Ctrl+Esc: open the start menu                 */
    WC_SYS_TASKMGR,      /* Ctrl+Shift+Esc: open Task Manager             */
    WC_SYS_WALLPAPER,    /* Ctrl+Alt+W: cycle the desktop background     */
    WC_SYS_DESKTOP,      /* Win+D: hide every window, or bring them back */
    WC_SYS_EXPLORER,     /* Win+E: open File Explorer                    */
    WC_SYS_SNAP_LEFT,    /* Win+Left: tile the focused window on the left  */
    WC_SYS_SNAP_RIGHT,   /* Win+Right: tile it on the right               */
    WC_SYS_SNAP_UP,      /* Win+Up: maximise it                           */
    WC_SYS_SNAP_DOWN,    /* Win+Down: restore it, or minimise it          */
    WC_SYS_TASKVIEW,     /* Win+Tab: open Task View                       */
    WC_SYS_SNAP_LAYOUT,  /* Win+Z: snap layouts for the focused window    */
    WC_SYS_RUN,          /* Win+R: open the Run dialog                    */
    WC_SYS_QUICKLINK,    /* Win+X: open the Quick Link menu               */
    WC_SYS_SEARCH,       /* Win+S: open global search                     */
    WC_SYS_CLOSE,        /* Alt+F4: close the focused window              */
    WC_SYS_LOCK,         /* Win+L: lock the session                       */
    WC_SYS_HELP,         /* F1: open the help/cheatsheet                  */
    WC_SYS_REFRESH,      /* F5: refresh the current view                 */
    WC_SYS_COPY,         /* Ctrl+C: copy selection                        */
    WC_SYS_PASTE,        /* Ctrl+V: paste                                 */
    WC_SYS_CUT,          /* Ctrl+X: cut selection                         */
    WC_SYS_RENAME,       /* F2: rename selected item                      */
    WC_SYS_MENU,         /* Alt+Space: window system menu                 */
    WC_SYS_PROPERTIES,   /* Alt+Enter: properties of the selected item    */
    WC_SYS_DELETE,       /* Delete: move to recycle bin                   */
    WC_SYS_NEWFOLDER,    /* Ctrl+N: create new folder in Explorer          */
        WC_SYS_ESCAPE,       /* Escape: close dialog / cancel                 */
    WC_SYS_SECURE,       /* Ctrl+Alt+Del: secure screen                    */
    WC_SYS_CLIPBOARD_HISTORY, /* Win+V: clipboard history panel               */
    WC_SYS_NEWDESKTOP,   /* Win+Ctrl+D: new virtual desktop                */
    WC_SYS_PREVDESKTOP,  /* Win+Ctrl+Left: previous virtual desktop        */
    WC_SYS_NEXTDESKTOP,  /* Win+Ctrl+Right: next virtual desktop           */
    WC_SYS_FULLSCREEN,   /* F11: fullscreen for the focused program        */
    WC_SYS_SAVE_DIRECT,  /* Ctrl+Shift+S: save the note without a dialog    */
    WC_SYS_NAV_UP,       /* Alt+Up: go to the parent folder in Explorer     */
    WC_SYS_SETTINGS,     /* Win+I: open Paramètres                          */
    WC_SYS_NOTIFICATIONS,/* Win+A: open the notification centre             */
    WC_SYS_MINIMIZE_ALL, /* Win+M: minimise every window                    */
        WC_SYS_SNIP,         /* Win+Shift+S: interactive screen capture       */
    WC_SYS_REOPEN_TAB,   /* Ctrl+Shift+T: reopen last closed browser tab   */
    WC_SYS_UNDO,         /* Ctrl+Z: undo last file operation               */
    WC_SYS_REDO,         /* Ctrl+Y: redo last file operation               */
    WC_SYS_MAGNIFY_IN,   /* Win+Plus: open magnifier / zoom in             */
    WC_SYS_MAGNIFY_OUT,  /* Win+Minus: zoom out / close magnifier          */
    WC_SYS_MAGNIFY_CLOSE,/* Win+Escape: close magnifier                    */
    WC_SYS_SELECT_ALL,   /* Ctrl+A: select every item on the desktop       */
    WC_SYS_OPEN,         /* Enter: open the selected desktop item          */
    WC_SYS_DESK_UP,      /* Up: move the desktop selection upward          */
    WC_SYS_DESK_DOWN,    /* Down: move it downward                        */
    WC_SYS_DESK_LEFT,    /* Left: move it left                            */
    WC_SYS_DESK_RIGHT,   /* Right: move it right                          */
    WC_SYS_DELETE_PERMANENT, /* Shift+Delete: delete without Recycle Bin   */
    WC_SYS_LOCK_ALT,     /* Ctrl+Alt+L: lock the session                  */
    WC_SYS_ZOOM_IN,      /* Ctrl+plus: zoom in the focused app            */
    WC_SYS_ZOOM_OUT,     /* Ctrl+minus: zoom out the focused app          */
    WC_SYS_ALT_TAP,      /* Alt tapped alone: application menu            */
    WC_SYS_APP_MENU,     /* F10: application menu                         */
    WC_SYS_MOVE_HALF_LEFT,  /* Win+Shift+Left: move to left half, same size */
    WC_SYS_MOVE_HALF_RIGHT, /* Win+Shift+Right: right half, same size      */
    WC_SYS_MIN_OTHERS,   /* Win+Home: minimise/restore all but active      */
    WC_SYS_TAB_WINDOW,   /* Tab: cycle windows when no internal focus      */
};

/* Next system event, or WC_SYS_NONE when the ring is empty. */
int  keyboard_take_syskey(void);

#endif
