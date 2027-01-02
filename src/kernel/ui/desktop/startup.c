/* WindClone — autostart des applications au démarrage.
 *
 * Le fichier persistant /startup.ini contient une entrée par ligne :
 *   run=<commande>   application lancée au démarrage
 *   off=<commande>   application présente mais désactivée
 * Le Gestionnaire des tâches (onglet Démarrage) écrit ce fichier via
 * startup_add() / startup_set_enabled(). Au boot, startup_run_pending()
 * lance réellement les entrées activées avec shell_exec_line() et journalise
 * le résultat, ce qui rend la désactivation observable.
 */
#include <stdint.h>
#include "startup.h"
#include "state.h"
#include "serial.h"
#include "shell.h"
#include "string.h"
#include "winupdate.h"
#include "winupdate_internal.h"
#include "sysinfo.h"
#include "windist.h"

#define ST_MAX 16
#define ST_CMD 48

static char st_cmd[ST_MAX][ST_CMD];
static int st_on[ST_MAX];
static int st_n;
static int st_loaded;
static int st_ran;

static int st_len(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

static void st_copy(char *d, int cap, const char *s, int n)
{
    int i = 0;
    while (i < n && i < cap - 1 && s[i]) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int st_valid_cmd(const char *s)
{
    int n = st_len(s);
    if (n <= 0 || n >= ST_CMD) return 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\n' || c == '\r' || c == '\t') return 0;
        if ((unsigned char)c < 32) return 0;
    }
    return 1;
}

static void st_save(void)
{
    char buf[ST_MAX * (ST_CMD + 8)];
    int p = 0;
    for (int i = 0; i < st_n; i++) {
        const char *tag = st_on[i] ? "run=" : "off=";
        for (int k = 0; tag[k]; k++) buf[p++] = tag[k];
        for (int k = 0; st_cmd[i][k] && p < (int)sizeof buf - 2; k++) buf[p++] = st_cmd[i][k];
        buf[p++] = '\n';
    }
    state_save("/startup.ini", buf, p);
}

static void st_parse(const char *buf, int len)
{
    st_n = 0;
    int i = 0;
    while (i < len && st_n < ST_MAX) {
        int j = i;
        while (j < len && buf[j] != '\n') j++;
        int a = i, b = j;
        while (a < b && (buf[a] == ' ' || buf[a] == '\t' || buf[a] == '\r')) a++;
        while (b > a && (buf[b - 1] == ' ' || buf[b - 1] == '\t' || buf[b - 1] == '\r')) b--;
        int on = -1, p = a;
        if (b - a >= 4 && buf[p] == 'r' && buf[p + 1] == 'u' && buf[p + 2] == 'n' && buf[p + 3] == '=') {
            on = 1; p += 4;
        } else if (b - a >= 4 && buf[p] == 'o' && buf[p + 1] == 'f' && buf[p + 2] == 'f' && buf[p + 3] == '=') {
            on = 0; p += 4;
        }
        if (on >= 0) {
            char cmd[ST_CMD];
            st_copy(cmd, ST_CMD, buf + p, b - p);
            if (st_valid_cmd(cmd)) {
                int dup = 0;
                for (int k = 0; k < st_n; k++)
                    if (strcmp(st_cmd[k], cmd) == 0) dup = 1;
                if (!dup) {
                    int n = st_len(cmd);
                    for (int k = 0; k <= n; k++) st_cmd[st_n][k] = cmd[k];
                    st_on[st_n] = on;
                    st_n++;
                }
            }
        }
        i = j + 1;
    }
}

void startup_reload(void)
{
    char buf[ST_MAX * (ST_CMD + 8)];
    int got = state_load("/startup.ini", buf, (int)sizeof buf - 1);
    if (got < 0) got = 0;
    buf[got] = '\0';
    st_parse(buf, got);
    st_loaded = 1;
}

static void st_ensure(void)
{
    if (!st_loaded) startup_reload();
}

int startup_count(void)
{
    st_ensure();
    return st_n;
}

const char *startup_name(int i)
{
    st_ensure();
    if (i < 0 || i >= st_n) return "";
    return st_cmd[i];
}

int startup_is_enabled(int i)
{
    st_ensure();
    if (i < 0 || i >= st_n) return 0;
    return st_on[i];
}

int startup_set_enabled(int i, int enabled)
{
    st_ensure();
    if (i < 0 || i >= st_n) return 0;
    st_on[i] = enabled ? 1 : 0;
    st_save();
    serial_write(enabled ? "startup: enabled " : "startup: disabled ");
    serial_write(st_cmd[i]);
    serial_write("\n");
    return 1;
}

int startup_add(const char *cmd)
{
    st_ensure();
    if (!st_valid_cmd(cmd) || st_n >= ST_MAX) return -1;
    for (int k = 0; k < st_n; k++)
        if (strcmp(st_cmd[k], cmd) == 0) return k;
    int n = st_len(cmd);
    for (int k = 0; k <= n; k++) st_cmd[st_n][k] = cmd[k];
    st_on[st_n] = 1;
    int idx = st_n++;
    st_save();
    serial_write("startup: added ");
    serial_write(cmd);
    serial_write("\n");
    return idx;
}

void startup_run_pending(void)
{
    if (st_ran) return;
    st_ran = 1;
    winupdate_boot_check();
    wr_boot_check();
    if (wc_cmdline_flag("winupdateui")) {
        serial_write("update: ecran Mise a jour Windows demande\n");
        winupdate_ui_run();
    }
    if (wc_cmdline_flag("winsysui")) {
        serial_write("update: page Systeme demandee\n");
        winsys_ui_run();
    }
    if (wc_cmdline_flag("windistui")) {
        serial_write("update: ecran Etat de la distribution demande\n");
        windist_ui_run();
    }
    startup_reload();
    int en = 0;
    for (int i = 0; i < st_n; i++) if (st_on[i]) en++;
    serial_write("startup: ");
    serial_write_dec((uint64_t)st_n);
    serial_write(" entries ");
    serial_write_dec((uint64_t)en);
    serial_write(" enabled\n");
    for (int i = 0; i < st_n; i++) {
        if (!st_on[i]) {
            serial_write("startup: skipped ");
            serial_write(st_cmd[i]);
            serial_write("\n");
            continue;
        }
        serial_write("startup: run ");
        serial_write(st_cmd[i]);
        serial_write("\n");
        shell_exec_line(st_cmd[i]);
    }
}
