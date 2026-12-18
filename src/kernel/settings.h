/* WindClone — Paramètres.
 *
 * A Windows 11 style settings window: a navigation rail on the left, one page
 * at a time on the right, and controls that change the compositor instead of
 * describing it. Its state is local; the effects go through three wrappers
 * declared in desktop.h so the wallpaper cache and the accent stay owned by
 * the window manager.
 */
#ifndef WINDCLONE_SETTINGS_H
#define WINDCLONE_SETTINGS_H

void settings_draw(int x, int y, int w, int h);
void settings_load(void);
int settings_is_first_boot(void);
int  settings_click(int x, int y, int w, int h, int mx, int my);
int  settings_typing(void);
int  settings_key(int ch);

/* Open a page from outside (the start menu's gear, the quick settings panel).
 * 0 Système, 1 Personnalisation, 2 Applications, 3 Comptes, 4 Réseau,
 * 5 Mises à jour. */
void settings_open_page(int page);

/* Current account name (never hardcoded at call sites). */
const char *settings_account_name(void);

/* Volume 0..100: applies to the compositor and is written to /settings.ini. */
void settings_set_volume(int v);
void settings_set_name(const char *name);
int  settings_volume(void);

#endif
