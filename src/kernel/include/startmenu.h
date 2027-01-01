/* WindClone — the Windows 11 style start menu.
 *
 * The module owns the panel, its search field and the /bin listing. It never
 * opens a window itself: a click or Enter returns an action, and the window
 * manager performs it. That keeps the launch path in one place and lets the
 * menu stay a view.
 */
#ifndef WINDCLONE_STARTMENU_H
#define WINDCLONE_STARTMENU_H

enum sm_action {
    SM_ACT_NONE = 0,       /* outside, or nothing chosen                  */
    SM_ACT_CONSUMED,       /* a click the panel used, no action follows   */
    SM_ACT_PROGRAM,        /* payload: /bin name                          */
    SM_ACT_UNINSTALL,      /* payload: /bin name; open Applications page  */
    SM_ACT_FILE,           /* payload: full path to open by association   */
    SM_ACT_EXPLORER,       /* payload: path to open                       */
    SM_ACT_SETTINGS,       /* payload: page number as text                */
    SM_ACT_TERMINAL,
    SM_ACT_TRASH,
    SM_ACT_STATUS,
    SM_ACT_SHOW_DESKTOP,
    SM_ACT_POWER,          /* open the power flyout                       */
    SM_ACT_RUN,
    SM_ACT_INSTALLER,
    SM_ACT_PAINT,
};

void startmenu_note_launch(const char *name);
void startmenu_refresh_uninstalled(void);

/* Installed application list shared by the Start menu and the taskbar search.
 * The list is the same /bin scan plus the kernel apps, sorted and filtered of
 * uninstalled entries. startmenu_app_label() returns the localized label and
 * writes the fallback into buf when the name has no translation. */
int  startmenu_app_count(void);
const char *startmenu_app_name(int idx);
const char *startmenu_app_label(int idx, char *buf, int cap);
void startmenu_open(int W, int H);
void startmenu_close(void);
int  startmenu_is_open(void);
int  startmenu_query_active(void);
void startmenu_draw(int W, int H, int slide);
int  startmenu_inside(int mx, int my, int W, int H);

/* Only call inside the panel. Returns an action and leaves the payload in
 * startmenu_payload(). */
int  startmenu_click(int mx, int my, int W, int H);
int  startmenu_right_click(int mx, int my, int W, int H);

/* 1 = the byte was consumed by the search field. Enter queues an action for
 * startmenu_take_action(). Escape closes the panel. */
int  startmenu_key(int ch);
int  startmenu_take_action(void);
const char *startmenu_payload(void);

/* Height and top, for the window manager's damage rectangle. */
int startmenu_height(int W, int H);
int startmenu_top(int W, int H);

#endif
