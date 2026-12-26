/* WindClone — autostart des applications au démarrage (/startup.ini). */
#ifndef WC_STARTUP_H
#define WC_STARTUP_H

int startup_count(void);
const char *startup_name(int i);
int startup_is_enabled(int i);
int startup_set_enabled(int i, int enabled);
int startup_add(const char *cmd);
void startup_reload(void);
void startup_run_pending(void);

#endif
