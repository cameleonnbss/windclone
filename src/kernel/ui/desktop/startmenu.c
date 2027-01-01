/* WindClone — the start menu. See startmenu.h.
 *
 * Layout follows Windows 11: a search field, a pinned grid of apps, a
 * recommended section, tr("all_apps"), and a footer with the user
 * and the power button. The list of programs is still read from /bin on every
 * open, so a program added to the initrd appears here without an edit.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "log.h"
#include "mouse.h"
#include "serial.h"
#include "startmenu.h"
#include "string.h"
#include "vfs.h"
#include "disk.h"
#include "settings.h"
#include "desktop.h"
#include "photowin.h"
#include "timer.h"
#include "state.h"

#define C_INK_M     (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0xFF) : (desktop_theme() ? gfx_rgb(0xE8, 0xE8, 0xE8) : gfx_rgb(0x1A, 0x1A, 0x1A)))
#define C_MUTED_M   (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0x00) : (desktop_theme() ? gfx_rgb(0xA0, 0xA0, 0xA0) : gfx_rgb(0x5C, 0x5C, 0x5C)))
#define C_BORDER_M  (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0xFF) : (desktop_theme() ? gfx_rgb(0x3A, 0x3A, 0x3A) : gfx_rgb(0xE0, 0xE0, 0xE0)))
#define C_WHITE_M   (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (desktop_theme() ? gfx_rgb(0x2A, 0x2A, 0x2A) : gfx_rgb(0xFF, 0xFF, 0xFF)))
#define C_ACCENT_M  (gfx_contrast_on() ? gfx_rgb(0xFF, 0xD7, 0x00) : gfx_rgb(0x00, 0x78, 0xD4))
#define C_HOVER_M   (gfx_contrast_on() ? gfx_rgb(0x33, 0x33, 0x00) : (desktop_theme() ? gfx_rgb(0x2E, 0x2E, 0x2E) : gfx_rgb(0xEA, 0xEA, 0xEA)))
#define C_PANEL_M   (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (desktop_theme() ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3)))

#define MENU_W       600
#define MENU_HEADER  52
#define MENU_GAP     8
#define MENU_FOOTER  48
#define MENU_PIN_W   120
#define MENU_PIN_H   88
#define MENU_PIN_GAP 6
#define MENU_PIN_COLS 4
#define MENU_PIN_ROWS 3
#define MENU_ITEM_H  26
#define MENU_MAX     256
#define MENU_NAME_MAX 24
#define MENU_FREQ_H   76
#define FREQ_MAX      16

static const struct pin {
    const char *label;
    enum wc_icon icon;
    int action;
    const char *payload;
} pins[] = {
    { "app_calc", WC_ICON_CALC_APP, SM_ACT_PROGRAM,  "calc" },
    { "app_explorer",  WC_ICON_EXPLORER, SM_ACT_EXPLORER, "docs" },
    { "settings",   WC_ICON_SETTINGS, SM_ACT_SETTINGS, "1" },
    { "app_media", WC_ICON_MEDIA_APP, SM_ACT_PROGRAM, "media" },
    { "app_recorder", WC_ICON_RECORDER_APP, SM_ACT_PROGRAM, "recorder" },
    { "app_note",   WC_ICON_NOTEPAD,  SM_ACT_PROGRAM,  "note" },
    { "app_browser",   WC_ICON_BROWSER,  SM_ACT_PROGRAM,  "browser" },
    { "app_photos",       WC_ICON_PHOTOS,   SM_ACT_PROGRAM,  "imgview" },
    { "app_taskmgr", WC_ICON_TASKMGR_APP, SM_ACT_PROGRAM, "tasklist" },
    { "app_wordpad",      WC_ICON_WORDPAD_APP,  SM_ACT_PROGRAM,  "wordpad" },
    { "app_weather",        WC_ICON_WEATHER_APP, SM_ACT_PROGRAM, "weather" },
    { "app_paint",        WC_ICON_PAINT_APP, SM_ACT_PAINT,     NULL },
};
#define PIN_N ((int)(sizeof pins / sizeof pins[0]))

static char menu_names[MENU_MAX][MENU_NAME_MAX];
static int  menu_count, menu_hidden;
/* Every installed app, including the rows the panel has no room to list.
 * Search uses this list so a real /bin program is never invisible just
 * because the pinned grid stopped at the room budget. */
static char search_names[MENU_MAX][MENU_NAME_MAX];
static int  search_app_n;
/* On-demand application list: /bin is walked once, on the first menu open,
 * then kept here until an install/uninstall changes the settings generation.
 * The desktop no longer pays for the archive scan on every open. */
static char bin_cache[MENU_MAX][MENU_NAME_MAX];
static int  bin_cache_n;
static unsigned bin_cache_gen;
static int  bin_cache_valid;

/* Settings pages reachable from start search. */
static const char *start_settings[] = {
    "reseau", "affichage", "son", "personalisation", "comptes", "applications",
};
static const char *start_settings_page[] = {
    "2", "6", "0", "1", "3", "4",
};
static const char *start_settings_label[] = {
    "network", "display", "sound", "personalization", "accounts", "applications",
};
#define START_SETTINGS_N ((int)(sizeof start_settings / sizeof start_settings[0]))

/* Recent files (seeded for the old quick links). */
static const char *start_recent[] = {
    "notes.txt", "image.png", "rapport.pdf",
};
#define START_RECENT_N ((int)(sizeof start_recent / sizeof start_recent[0]))

/* Files found by name in the VFS store. */
#define START_FILES_MAX 32
static char start_files[START_FILES_MAX][128];
static char start_file_names[START_FILES_MAX][64];
static int  start_file_n;

/* Extra apps the user pinned (per account, persisted). */
static char extra_pins[MENU_MAX][MENU_NAME_MAX];
static int  extra_pin_n = 0;
static int  extra_sizes[MENU_MAX];
static int  pin_size_static[PIN_N];
static int  pin_hidden_static[PIN_N];
static int  pins_loaded = 0;
static int  grid_h = 276;
static int  tile_n = 0;
static int  tile_tx[MENU_MAX], tile_ty[MENU_MAX], tile_tw[MENU_MAX], tile_th[MENU_MAX];
static int  tile_kind[MENU_MAX], tile_idx[MENU_MAX];
/* Finition : survol anime des vignettes (0 a 100 en 100 ms), coupe si le
 * reglage « effets d'animation » est desactive. */
static int      fx_hover_tile = -1;
static int      fx_hover_logged = -1;
static uint64_t fx_hover_since;
static int  ctx_is_tile = 0;

/* Groupes de vignettes nommes et renommables, persistes dans /startgroups. */
#define GRP_MAX 3
static char grp_name[GRP_MAX][24];
static int  grp_loaded = 0;
static char grp_keys[MENU_MAX][24];
static int  grp_vals[MENU_MAX];
static int  grp_key_n = 0;
static int  grp_header_y[GRP_MAX];
static int  grp_rename_open = 0;
static int  grp_rename_id = 0;
static char grp_rename_buf[24];
static int  grp_rename_len = 0;
static int  grp_rename_fresh = 0;

/* Most-used applications: launch counts persisted in /startfreq. */
static char freq_names[FREQ_MAX][MENU_NAME_MAX];
static int  freq_counts[FREQ_MAX];
static int  freq_n = 0;
static int  freq_loaded = 0;

/* Lot 28: recent applications, most recent first, persisted in /startrecent. */
#define START_RECENT_APPS_MAX 5
static char recent_apps[START_RECENT_APPS_MAX][MENU_NAME_MAX];
static int  recent_app_count = 0;
static int  recent_apps_loaded = 0;

/* Grouped search results: a full-width compact header followed by 2-col rows.
 * The compact height (10 + rows*16) equals the old 26px row height for the
 * classic single-row queries, so existing click coordinates stay valid. */
#define SRCH_HDR_H 10
#define SRCH_ROW_H 16
struct srch_group { int kind; int count; int rows; int y; int h; };
struct srch_layout { struct srch_group g[5]; int n; int h; };

/* Right-click context menu on a start-menu app. */
static int  ctx_open = 0;
static int  ctx_x = 0, ctx_y = 0;
static int  ctx_action = SM_ACT_NONE;
static char ctx_payload[MENU_NAME_MAX];
static char ctx_run_payload[96];
static int  ctx_pinned = 0;
static int  ctx_tb = 0;
static int  ctx_tb_pinned = 0;
static int  open_flag;
static int  view_all;            /* 0 pinned, 1 the all-apps list     */
static int  result_sel;          /* keyboard selection in results      */
static char query[32];
static int  query_len;
static int  pending;
static char payload[96];
static int  menu_top_y;

static int starts_bin(const char *name)
{
    return name[0] == 'b' && name[1] == 'i' && name[2] == 'n' && name[3] == '/';
}

static int cmp_name(const char *a, const char *b);
static int ci_char(char c);
static void capitalise(const char *src, char *dst, int cap);
static int count_matches(void);
static int count_settings_matches(void);
static int settings_match_at(int idx);
static int count_recent_app_matches(void);
static int recent_app_match_at(int idx);
static void recent_apps_load(void);
static void recent_apps_note(const char *name);
static void log_search_groups(void);

/* A friendly Windows-style label for the all-apps list. The payload stays the
 * /bin name; only what the person reads changes. */
static const char *display_name(const char *name, char *buf, int cap)
{
    static const struct { const char *bin; const char *key; } names[] = {
        { "calc", "app_calc" }, { "note", "app_note" },
        { "tasklist", "app_taskmgr" },
        { "store", "app_store" },
        { "terminal", "app_terminal" },
        { "paint", "app_paint" },
        { "media", "app_media" },
        { "wordpad", "app_wordpad" }, { "weather", "app_weather" }, { "view", "app_view" }, { "imgview", "app_photos" },
        { "recorder", "app_recorder" }, { "pdf", "app_pdf" },
        { "browser", "app_browser" }, { "unzip", "app_unzip" },
        { "find", "app_find" }, { "fc", "app_fc" },
        { "ls", "app_ls" }, { "cat", "app_cat" },
        { "echo", "app_echo" }, { "sort", "app_sort" },
        { "where", "app_where" }, { "date", "app_date" }, { "time", "app_time" },
        { "pkg", "app_pkg" }, { "apt", "app_apt" }, { "winget", "app_winget" },
        { "wed", "app_wed" }, { "wguess", "app_wguess" },
        { "wtool", "app_wtool" }, { "copy", "app_copy" },
        { "control", "app_control" }, { "regedit", "app_regedit" },
        { "snip", "app_snip" },
        { "calendar", "app_calendar" },
        { "clock", "app_clock" },
        { "video", "app_video" },
        { "camera", "app_camera" },
        { "contacts", "app_contacts" },
        { "phone", "app_phone" },
        { "todo", "app_todo" },
        { "wincraft", "app_wincraft" },
        { "doom", "app_doom" },
        { "tetris", "app_tetris" },
        { "solitaire", "app_solitaire" },
        { "sticky", "app_sticky" },
        { "eventlog", "app_eventlog" }, { "eventvwr", "app_eventlog" },
        { "devmgr", "app_devmgr" }, { "gestionnaire", "app_devmgr" },
        { "installer", "app_installer" },
        { "certutil", "app_certutil" }, { "whoami", "app_whoami" },
    };
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
        if (cmp_name(name, names[i].bin) == 0)
            return tr(names[i].key);
    capitalise(name, buf, cap);
    return buf;
}

static int cmp_name(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* Lower-case ASCII sort key: accented Latin letters fold to their base letter
 * so "Écho" sorts with the E words in either language. */
static void label_fold(const char *src, char *out, int cap)
{
    int o = 0;
    for (int i = 0; src[i] && o < cap - 1; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == 0xC3 && src[i + 1]) {
            unsigned char d = (unsigned char)src[++i];
            char base = 0;
            if (d == 0x89 || d == 0xA9 || d == 0x88 || d == 0xA8 || d == 0x8A || d == 0xAA || d == 0x8B || d == 0xAB) base = 'e';
            else if (d == 0x80 || d == 0xA0 || d == 0x82 || d == 0xA2 || d == 0x84 || d == 0xA4) base = 'a';
            else if (d == 0x87 || d == 0xA7) base = 'c';
            else if (d == 0x8E || d == 0xAE || d == 0x8F || d == 0xAF) base = 'i';
            else if (d == 0x94 || d == 0xB4 || d == 0x96 || d == 0xB6) base = 'o';
            else if (d == 0x99 || d == 0xB9 || d == 0x9B || d == 0xBB || d == 0x9C || d == 0xBC) base = 'u';
            if (base) { out[o++] = base; continue; }
            c = d;
        }
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        out[o++] = (char)c;
    }
    out[o] = '\0';
}

/* Compare two displayed app labels, then their /bin names. */
static int label_cmp(const char *a_bin, const char *b_bin)
{
    char ab[MENU_NAME_MAX + 8], bb[MENU_NAME_MAX + 8];
    char af[MENU_NAME_MAX + 8], bf[MENU_NAME_MAX + 8];
    const char *al = display_name(a_bin, ab, (int)sizeof ab);
    const char *bl = display_name(b_bin, bb, (int)sizeof bb);
    label_fold(al, af, (int)sizeof af);
    label_fold(bl, bf, (int)sizeof bf);
    int c = cmp_name(af, bf);
    if (c != 0) return c;
    return cmp_name(a_bin, b_bin);
}

/* Search by /bin name or by the displayed (localized) app name. */
static int app_match(const char *bin, const char *q, int qlen)
{
    if (qlen <= 0) return 1;
    int hit = 1;
    for (int k = 0; k < qlen; k++) {
        if (bin[k] == '\0' || ci_char(bin[k]) != ci_char(q[k])) { hit = 0; break; }
    }
    if (hit) return 1;
    char labelbuf[MENU_NAME_MAX + 8];
    const char *label = display_name(bin, labelbuf, (int)sizeof labelbuf);
    for (int k = 0; k < qlen; k++) {
        if (label[k] == '\0' || ci_char(label[k]) != ci_char(q[k])) return 0;
    }
    return 1;
}

/* Unix-only commands live in /bin for the POSIX shell and the Linux command
 * family, but they are not Windows-style desktop apps: keep the existing
 * start-menu list (and its room budget) unchanged. */
static int unix_only_bin(const char *base)
{
    static const char *const names[] = {
        "sh", "cp", "mv", "install", "rm", "mkdir", "rmdir", "touch", "grep",
        "head", "tail", "wc", "uname", "env", "which", "tee", "sed",
        "ps", "kill", "rusthello", "mpy", "true", "false",
        "ln", "readlink", "stat", "chmod", "chown", "umask",
        "posixdemo", "sleep", "awk", "less", "more", "vi", "nano", "tar", "gzip", "gunzip", "make", "crond", "crontab", "locale", "localedef", "df", "du",
        "yes", "basename", "dirname", "realpath", "mktemp", "seq", "printf", "test", "[",
        "uniq", "cut", "tr", "paste", "comm", "join", "split", "dd", "od", "diff",
        "md5sum", "sha256sum", "top",
        "timeout", "file", "xargs",
        "id", "su", "login",
        "xxd", "readelf", "patch", "base64", "base32", "rev", "tac", "nl",
        "fold", "fmt", "strings", "cmp", "expand", "factor", "shuf", "free",
        "uptime", "printenv", "unlink", "clear", "usleep",
        "hexdump", "hd", "unexpand", "uuencode", "uudecode", "dos2unix",
        "unix2dos", "cksum", "crc32", "truncate", "tsort", "pidof",
        "apt", "winget",
    };
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
        if (cmp_name(base, names[i]) == 0)
            return 1;
    return 0;
}

static int menu_priority(const char *name)
{
    /* Real applications and the programs the desktop tests click stay in the
     * visible rows; the long tail of command-line tools is logged as hidden
     * once the room budget is full. */
    static const char *const keep[] = {
        /* Kernel windows. */
        "paint", "control", "regedit", "snip", "calendar", "clock", "video",
        "camera", "contacts", "phone", "todo", "wincraft", "doom", "tetris",
        "solitaire", "tasklist", "store", "terminal",
        /* /bin applications. */
        "calc", "note", "browser", "imgview", "wordpad", "media", "weather",
        "recorder", "pdf", "view", "audiotest", "pkg", "certutil", "unzip",
        "wed", "wguess", "wtool", "sticky", "eventlog", "devmgr", "installer",
        /* Programs clicked by the launcher scenarios. */
        "hello", "whoami", "hold",
    };
    for (int i = 0; i < (int)(sizeof keep / sizeof keep[0]); i++)
        if (cmp_name(name, keep[i]) == 0) return 1;
    return 0;
}

static void scan(int H)
{
    int room = (H - 48 - MENU_GAP - MENU_HEADER - 34 - 34 - MENU_FOOTER) / MENU_ITEM_H;
    room *= 3;   /* the all-apps view packs three columns of /bin names */
    if (room > MENU_MAX) room = MENU_MAX;
    if (room < 0) room = 0;

    menu_count = 0;
    menu_hidden = 0;
    static char all_names[MENU_MAX][MENU_NAME_MAX];
    unsigned char picked[MENU_MAX];
    int all_n = 0;
    unsigned gen = settings_apps_gen();
    if (!bin_cache_valid || bin_cache_gen != gen) {
        bin_cache_n = 0;
        bin_cache_gen = gen;
        bin_cache_valid = 1;
        for (uint64_t i = 0; i < 4096 && bin_cache_n < MENU_MAX; i++) {
            struct wc_dirent de;
            if (vfs_dirent(i, &de) < 0)
                break;
            if (de.namelen < 5 || !starts_bin(de.name))
                continue;
            const char *base = de.name + 4;
            int l = 0;
            while (base[l] != '\0') l++;
            if (l >= MENU_NAME_MAX) continue;
            if (unix_only_bin(base)) continue;
            for (int k = 0; k <= l; k++)
                bin_cache[bin_cache_n][k] = base[k];
            bin_cache_n++;
        }
    }
    for (int i = 0; i < bin_cache_n && all_n < MENU_MAX; i++) {
        const char *base = bin_cache[i];
        if (settings_app_is_uninstalled(base)) {
            serial_write("start: uninstalled skipped ");
            serial_write(base);
            serial_write("\n");
            continue;
        }
        for (int k = 0; k < MENU_NAME_MAX; k++)
            all_names[all_n][k] = base[k];
        all_n++;
    }

    /* Kernel windows that are real apps but are not /bin programs. */
    {
        static const char *const kernel_apps[] = { "paint", "control", "regedit", "snip", "calendar", "clock", "video", "camera", "contacts", "phone", "todo", "wincraft", "doom", "tetris", "solitaire", "tasklist", "store", "terminal", "media", "wordpad", "weather", "recorder", "sticky", "eventlog", "devmgr", "pdf", "installer" };
        for (int a = 0; a < (int)(sizeof kernel_apps / sizeof kernel_apps[0]) && all_n < MENU_MAX; a++) {
            const char *v = kernel_apps[a];
            int k = 0;
            while (v[k] && k < MENU_NAME_MAX - 1) { all_names[all_n][k] = v[k]; k++; }
            all_names[all_n][k] = '\0';
            all_n++;
        }
    }

    for (int i = 0; i < all_n; i++)
        for (int j = i + 1; j < all_n; j++)
            if (label_cmp(all_names[i], all_names[j]) > 0) {
                char t[MENU_NAME_MAX];
                for (int k = 0; k < MENU_NAME_MAX; k++) t[k] = all_names[i][k];
                for (int k = 0; k < MENU_NAME_MAX; k++) all_names[i][k] = all_names[j][k];
                for (int k = 0; k < MENU_NAME_MAX; k++) all_names[j][k] = t[k];
            }

    search_app_n = all_n;
    for (int i = 0; i < all_n; i++)
        for (int k = 0; k < MENU_NAME_MAX; k++)
            search_names[i][k] = all_names[i][k];

    for (int i = 0; i < all_n; i++) picked[i] = 0;
    int chosen = 0;
    for (int i = 0; i < all_n && chosen < room; i++)
        if (menu_priority(all_names[i])) { picked[i] = 1; chosen++; }
    for (int i = 0; i < all_n && chosen < room; i++)
        if (!picked[i]) { picked[i] = 1; chosen++; }

    /* Keep the rows and the hidden list both alphabetical. */
    for (int i = 0; i < all_n; i++) {
        if (picked[i]) {
            for (int k = 0; k < MENU_NAME_MAX; k++)
                menu_names[menu_count][k] = all_names[i][k];
            menu_count++;
        } else {
            menu_hidden++;
            serial_write("wm: menu hidden ");
            serial_write(all_names[i]);
            serial_write("\n");
        }
    }

    char cur = 0;
    for (int i = 0; i < menu_count; i++) {
        char labelbuf[MENU_NAME_MAX + 8], folded[MENU_NAME_MAX + 8];
        const char *label = display_name(menu_names[i], labelbuf, (int)sizeof labelbuf);
        label_fold(label, folded, (int)sizeof folded);
        char fl = folded[0];
        if (fl >= 'a' && fl <= 'z') fl = (char)(fl - 'a' + 'A');
        if (fl != cur) {
            cur = fl;
            char gbuf[2]; gbuf[0] = fl; gbuf[1] = '\0';
            serial_write("wm: menu group ");
            serial_write(gbuf);
            serial_write("\n");
        }
        serial_write("wm: menu row ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(menu_names[i]);
        serial_write("\n");
        serial_write("wm: menu label ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(label);
        serial_write("\n");
    }
    serial_write("wm: menu rows ");
    serial_write_dec((uint64_t)menu_count);
    serial_write(", hidden ");
    serial_write_dec((uint64_t)menu_hidden);
    serial_write("\n");
    serial_write("start: list ");
    serial_write_dec((uint64_t)menu_count);
    serial_write(" apps\n");
}

static int ci_char(char c)
{
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return c;
}

static int ci_contains(const char *hay, const char *needle, int nlen)
{
    if (nlen <= 0) return 1;
    for (int i = 0; hay[i] != '\0'; i++) {
        int k = 0;
        while (k < nlen && hay[i + k] != '\0' &&
               ci_char(hay[i + k]) == ci_char(needle[k])) k++;
        if (k == nlen) return 1;
    }
    return 0;
}

static void scan_start_files(void)
{
    start_file_n = 0;
    if (query_len <= 0) return;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && start_file_n < START_FILES_MAX; i++) {
        const char *name = de.name;
        if (!name || !name[0]) continue;
        if ((de.flags & WC_ENTRY_DIR) != 0) continue;
        int len = (int)strlen(name);
        if (len <= 0 || name[len - 1] == '/') continue;
        /* Programs have their own app rows; do not list them as documents. */
        if (len > 4 && name[0] == 'b' && name[1] == 'i' && name[2] == 'n' && name[3] == '/') continue;
        const char *base = name;
        for (const char *p = name; *p; p++) if (*p == '/') base = p + 1;
        if (!ci_contains(base, query, query_len)) continue;
        char path[128]; int pl = 0;
        path[pl++] = '/';
        for (int k = 0; name[k] && pl < 127; k++) path[pl++] = name[k];
        path[pl] = '\0';
        int bl = (int)strlen(base); if (bl > 63) bl = 63;
        for (int k = 0; k < bl; k++) start_file_names[start_file_n][k] = base[k];
        start_file_names[start_file_n][bl] = '\0';
        for (int k = 0; k <= pl; k++) start_files[start_file_n][k] = path[k];
        start_file_n++;
    }
}

static int match_at(int idx);
static const char *matched_app(int idx);
static void choose(int action, const char *text);

static int result_count(void)
{
    if (query_len == 0)
        return menu_count;
    return count_recent_app_matches() + count_matches() + start_file_n +
           count_settings_matches();
}

/* Launch one row of the current grouped result list: recent apps, apps,
 * files, then settings matches. */
static int launch_result(int idx)
{
    if (idx < 0 || idx >= result_count())
        return 0;
    if (query_len == 0) {
        int which = match_at(idx);
        if (which < 0) return 0;
        choose(SM_ACT_PROGRAM, menu_names[which]);
        serial_write("wm: menu enter ");
        serial_write(menu_names[which]);
        serial_write("\n");
        serial_write("wm: start launch ");
        serial_write(menu_names[which]);
        serial_write("\n");
        return 1;
    }
    int rec = count_recent_app_matches();
    if (idx < rec) {
        int ri = recent_app_match_at(idx);
        if (ri < 0) return 0;
        choose(SM_ACT_PROGRAM, recent_apps[ri]);
        serial_write("wm: menu enter ");
        serial_write(recent_apps[ri]);
        serial_write("\n");
        serial_write("wm: start launch ");
        serial_write(recent_apps[ri]);
        serial_write("\n");
        return 1;
    }
    idx -= rec;
    int app_rows = count_matches();
    if (idx < app_rows) {
        int which = match_at(idx);
        if (which < 0) return 0;
        const char *an = matched_app(which);
        choose(SM_ACT_PROGRAM, an);
        serial_write("wm: menu enter ");
        serial_write(an);
        serial_write("\n");
        serial_write("wm: start launch ");
        serial_write(an);
        serial_write("\n");
        return 1;
    }
    idx -= app_rows;
    if (idx < start_file_n) {
        int fi = idx;
        choose(SM_ACT_FILE, start_files[fi]);
        serial_write("wm: menu enter file ");
        serial_write(start_files[fi]);
        serial_write("\n");
        serial_write("wm: start file ");
        serial_write(start_files[fi]);
        serial_write("\n");
        for (int i = 0; i < START_RECENT_N; i++) {
            int same = 1;
            for (int k = 0; ; k++) {
                if (start_file_names[fi][k] != start_recent[i][k]) { same = 0; break; }
                if (start_file_names[fi][k] == '\0') break;
            }
            if (same) {
                serial_write("start: recent ");
                serial_write(start_recent[i]);
                serial_write("\n");
            }
        }
        return 1;
    }
    idx -= start_file_n;
    if (idx < count_settings_matches()) {
        int si = settings_match_at(idx);
        if (si < 0) return 0;
        choose(SM_ACT_SETTINGS, start_settings_page[si]);
        serial_write("start: settings ");
        serial_write(start_settings[si]);
        serial_write("\n");
        return 1;
    }
    return 0;
}

static const char *matched_app(int idx)
{
    if (idx < 0 || idx >= MENU_MAX) return "";
    return query_len > 0 ? search_names[idx] : menu_names[idx];
}

/* With a query, search every installed app, not just the visible rows. */
static int count_matches(void)
{
    if (query_len == 0)
        return menu_count;
    int n = 0;
    for (int i = 0; i < search_app_n; i++)
        if (app_match(search_names[i], query, query_len)) n++;
    return n;
}

static int match_at(int idx)
{
    if (query_len == 0)
        return idx;
    int n = 0;
    for (int i = 0; i < search_app_n; i++) {
        if (app_match(search_names[i], query, query_len) && n++ == idx)
            return i;
    }
    return -1;
}

static int settings_query_hit(int i)
{
    int hit = 1;
    const char *keys[2] = { start_settings[i], tr(start_settings_label[i]) };
    for (int ki = 0; ki < 2; ki++) {
        hit = 1;
        for (int k = 0; k < query_len; k++) {
            char c = (k < (int)strlen(keys[ki])) ? keys[ki][k] : '\0';
            if (c == '\0' || ci_char(c) != ci_char(query[k])) { hit = 0; break; }
        }
        if (hit) return 1;
    }
    return 0;
}

static int settings_match_at(int idx)
{
    if (query_len == 0) return -1;
    int n = 0;
    for (int i = 0; i < START_SETTINGS_N; i++) {
        if (settings_query_hit(i) && n++ == idx) return i;
    }
    return -1;
}

static int count_settings_matches(void)
{
    if (query_len == 0) return 0;
    int n = 0;
    for (int i = 0; i < START_SETTINGS_N; i++)
        if (settings_query_hit(i)) n++;
    return n;
}

static int prefix_match(const char *name)
{
    if (query_len <= 0) return 0;
    for (int k = 0; k < query_len; k++) {
        if (name[k] == '\0' || ci_char(name[k]) != ci_char(query[k])) return 0;
    }
    return 1;
}

static int count_recent_matches(void)
{
    if (query_len == 0) return 0;
    int n = 0;
    for (int i = 0; i < START_RECENT_N; i++)
        if (prefix_match(start_recent[i])) n++;
    return n;
}

static int count_recent_app_matches(void)
{
    recent_apps_load();
    if (query_len == 0) return 0;
    int n = 0;
    for (int i = 0; i < recent_app_count; i++) {
        if (settings_app_is_uninstalled(recent_apps[i])) continue;
        if (app_match(recent_apps[i], query, query_len)) n++;
    }
    return n;
}

static int recent_app_match_at(int idx)
{
    recent_apps_load();
    if (query_len == 0) return -1;
    int n = 0;
    for (int i = 0; i < recent_app_count; i++) {
        if (settings_app_is_uninstalled(recent_apps[i])) continue;
        if (!app_match(recent_apps[i], query, query_len)) continue;
        if (n++ == idx) return i;
    }
    return -1;
}

/* Build the grouped search layout. Groups in display order: recent apps,
 * applications, files, settings. Each group has a compact header and 2-col
 * rows. */
static void srch_layout_build(struct srch_layout *L)
{
    L->n = 0;
    L->h = 0;
    int counts[4];
    counts[0] = count_recent_app_matches();
    counts[1] = count_matches();
    counts[2] = start_file_n;
    counts[3] = count_settings_matches();
    for (int k = 0; k < 4; k++) {
        if (counts[k] <= 0) continue;
        struct srch_group *g = &L->g[L->n++];
        g->kind = k;
        g->count = counts[k];
        g->rows = (counts[k] + 1) / 2;
        if (g->rows < 1) g->rows = 1;
        g->y = L->h;
        g->h = SRCH_HDR_H + g->rows * SRCH_ROW_H;
        L->h += g->h;
    }
}

static int srch_content_height(void)
{
    struct srch_layout L;
    srch_layout_build(&L);
    int old_rows = count_matches() + start_file_n;
    int old_per = (old_rows + 1) / 2;
    if (old_per < 1) old_per = 1;
    int old_h = old_per * MENU_ITEM_H;
    return L.h > old_h ? L.h : old_h;
}

static int srch_global_index(struct srch_layout *L, int kind, int sub)
{
    (void)L;
    int base = 0;
    for (int k = 0; k < 4; k++) {
        if (k == kind) return base + sub;
        if (k == 0) base += count_recent_app_matches();
        else if (k == 1) base += count_matches();
        else if (k == 2) base += start_file_n;
        else base += count_settings_matches();
    }
    return -1;
}

/* Hit test inside the grouped search list. Returns 1 and the global result
 * index when the pointer is on a row (not on a group header). */
static int srch_hit(struct srch_layout *L, int left, int top, int mx, int my,
                    int *out_global)
{
    int colw = (MENU_W - 20 - 4) / 2;
    int col = (mx - (left + 10)) / (colw + 4);
    if (mx < left + 10 || col < 0 || col > 1) return 0;
    int ry = my - (top + MENU_HEADER + 34);
    for (int gi = 0; gi < L->n; gi++) {
        struct srch_group *g = &L->g[gi];
        if (ry < g->y || ry >= g->y + g->h) continue;
        if (ry < g->y + SRCH_HDR_H) return 0;
        int row = (ry - g->y - SRCH_HDR_H) / SRCH_ROW_H;
        if (row < 0 || row >= g->rows) return 0;
        int sub = col * g->rows + row;
        if (sub >= g->count) return 0;
        int glob = srch_global_index(L, g->kind, sub);
        if (glob < 0) return 0;
        if (out_global) *out_global = glob;
        return 1;
    }
    return 0;
}

static void log_search_groups(void)
{
    struct srch_layout L;
    srch_layout_build(&L);
    serial_write("wm: start results groups apps=");
    serial_write_dec((uint64_t)count_matches());
    serial_write(" files=");
    serial_write_dec((uint64_t)start_file_n);
    serial_write(" settings=");
    serial_write_dec((uint64_t)count_settings_matches());
    serial_write(" recent_apps=");
    serial_write_dec((uint64_t)count_recent_app_matches());
    serial_write(" rows=");
    serial_write_dec((uint64_t)result_count());
    serial_write(" height=");
    serial_write_dec((uint64_t)srch_content_height());
    serial_write("\n");
}

static int layout_pins(int left, int top);

int startmenu_height(int W, int H)
{
    (void)W;
    (void)H;
    if (view_all || query_len > 0) {
        if (query_len > 0)
            return MENU_HEADER + 34 + srch_content_height() + 8 + 34 + MENU_FOOTER;
        int rows = result_count();
        int cols = 3;
        int per = (rows + cols - 1) / cols;
        if (per < 1) per = 1;
        return MENU_HEADER + 34 + per * MENU_ITEM_H + 8 + 34 + MENU_FOOTER;
    }
    layout_pins(0, 0);
    return MENU_HEADER + 26 + grid_h + 28 + 3 * 32 + 10 +
           MENU_FREQ_H + 34 + MENU_FOOTER;
}

int startmenu_top(int W, int H)
{
    int top = H - 48 - MENU_GAP - startmenu_height(W, H);
    return top < 4 ? 4 : top;
}

static int menu_left(int W)
{
    int x = (W - MENU_W) / 2;
    return x < 8 ? 8 : x;
}

static const char *static_pin_key(int i)
{
    if (pins[i].payload && pins[i].payload[0]) return pins[i].payload;
    return "paint";
}

static int tile_size_of(int k, int idx)
{
    int sz = (k == 0) ? pin_size_static[idx] : extra_sizes[idx];
    if (sz < 0 || sz > 2) sz = 1;
    return sz;
}

static int grp_for_key(const char *key)
{
    for (int i = 0; i < grp_key_n; i++) {
        int k = 0;
        while (grp_keys[i][k] == key[k] && key[k] != '\0') k++;
        if (grp_keys[i][k] == key[k]) return grp_vals[i];
    }
    return 0;
}
static void grp_save(void)
{
    char buf[1400];
    int p = 0;
    for (int g = 0; g < GRP_MAX && p < 1320; g++) {
        if (!grp_name[g][0]) continue;
        buf[p++] = 'N'; buf[p++] = '|';
        buf[p++] = (char)('0' + g); buf[p++] = '|';
        for (int k = 0; grp_name[g][k] && p < 1380; k++) buf[p++] = grp_name[g][k];
        buf[p++] = '\n';
    }
    for (int i = 0; i < grp_key_n && p < 1380; i++) {
        if (grp_vals[i] <= 0) continue;
        buf[p++] = 'A'; buf[p++] = '|';
        for (int k = 0; grp_keys[i][k] && p < 1390; k++) buf[p++] = grp_keys[i][k];
        buf[p++] = '|';
        buf[p++] = (char)('0' + grp_vals[i]);
        buf[p++] = '\n';
    }
    state_save("/startgroups", buf, p);
}
static void grp_load(void)
{
    if (grp_loaded) return;
    grp_loaded = 1;
    for (int g = 0; g < GRP_MAX; g++) grp_name[g][0] = '\0';
    const char *def = "Épinglées";
    int di = 0;
    while (def[di] && di < 23) { grp_name[0][di] = def[di]; di++; }
    grp_name[0][di] = '\0';
    grp_key_n = 0;
    char buf[1400];
    int len = state_load("/startgroups", buf, (int)sizeof buf - 1);
    if (len <= 0) return;
    buf[len] = '\0';
    int i = 0;
    while (i < len) {
        int st = i;
        while (i < len && buf[i] != '\n') i++;
        int en = i;
        if (i < len) i++;
        if (en - st < 4) continue;
        if (buf[st] == 'N' && buf[st + 1] == '|' && buf[st + 3] == '|') {
            int g = buf[st + 2] - '0';
            if (g < 0 || g >= GRP_MAX) continue;
            int k = 0;
            for (int q = st + 4; q < en && k < 23; q++) {
                if (buf[q] == '\r') continue;
                grp_name[g][k++] = buf[q];
            }
            grp_name[g][k] = '\0';
        } else if (buf[st] == 'A' && buf[st + 1] == '|') {
            int q = st + 2, k = 0;
            while (q < en && buf[q] != '|' && k < 23) grp_keys[grp_key_n][k++] = buf[q++];
            grp_keys[grp_key_n][k] = '\0';
            if (q < en && buf[q] == '|' && q + 1 < en && grp_key_n < MENU_MAX) {
                int g = buf[q + 1] - '0';
                if (g > 0 && g < GRP_MAX) {
                    grp_vals[grp_key_n] = g;
                    grp_key_n++;
                }
            }
        }
    }
}
static void grp_assign(const char *key, int g)
{
    grp_load();
    if (g < 0 || g >= GRP_MAX) return;
    int idx = -1;
    for (int i = 0; i < grp_key_n; i++) {
        int k = 0;
        while (grp_keys[i][k] == key[k] && key[k] != '\0') k++;
        if (grp_keys[i][k] == key[k]) { idx = i; break; }
    }
    if (g > 0 && grp_name[g][0] == '\0') {
        const char *pfx = "Groupe ";
        int k = 0;
        while (pfx[k]) { grp_name[g][k] = pfx[k]; k++; }
        grp_name[g][k++] = (char)('0' + g + 1);
        grp_name[g][k] = '\0';
        serial_write("start: group created ");
        serial_write_dec((uint64_t)g);
        serial_write(" ");
        serial_write(grp_name[g]);
        serial_write("\n");
        klog("start: group created %d %s", g, grp_name[g]);
    }
    if (idx < 0) {
        if (grp_key_n >= MENU_MAX) return;
        idx = grp_key_n++;
        int k = 0;
        while (key[k] && k < 23) { grp_keys[idx][k] = key[k]; k++; }
        grp_keys[idx][k] = '\0';
    }
    grp_vals[idx] = g;
    grp_save();
    serial_write("start: group move ");
    serial_write(key);
    serial_write(" ");
    serial_write_dec((uint64_t)g);
    serial_write("\n");
    klog("start: group move %s %d", key, g);
}
static void grp_remove_key(const char *key)
{
    grp_load();
    for (int i = 0; i < grp_key_n; i++) {
        int k = 0;
        while (grp_keys[i][k] == key[k] && key[k] != '\0') k++;
        if (grp_keys[i][k] == key[k]) {
            grp_vals[i] = 0;
            grp_save();
            serial_write("start: group remove ");
            serial_write(key);
            serial_write("\n");
            klog("start: group remove %s", key);
            return;
        }
    }
}
static int layout_pins(int left, int top)
{
    grp_load();
    for (int g = 0; g < GRP_MAX; g++) grp_header_y[g] = -1;
    int any_group = 0;
    for (int i = 0; i < PIN_N; i++)
        if (!pin_hidden_static[i] && grp_for_key(static_pin_key(i)) > 0) any_group = 1;
    for (int j = 0; j < extra_pin_n; j++)
        if (grp_for_key(extra_pins[j]) > 0) any_group = 1;
    int n = 0;
    int gx = left + (MENU_W - (MENU_PIN_COLS * MENU_PIN_W + (MENU_PIN_COLS - 1) * MENU_PIN_GAP)) / 2;
    int x = gx, y = top + MENU_HEADER + 26, col = 0, row_h = 0;
    if (!any_group) {
        for (int i = 0; i < PIN_N && n < MENU_MAX; i++)
            if (!pin_hidden_static[i]) { tile_kind[n] = 0; tile_idx[n] = i; n++; }
        for (int j = 0; j < extra_pin_n && n < MENU_MAX; j++) {
            tile_kind[n] = 1; tile_idx[n] = j; n++;
        }
        tile_n = n;
        for (int t = 0; t < n; t++) {
            int sz = tile_size_of(tile_kind[t], tile_idx[t]);
            int w = sz == 0 ? 84 : (sz == 2 ? 246 : 120);
            int h = sz == 0 ? 58 : (sz == 2 ? 128 : 88);
            int units = sz == 2 ? 2 : 1;
            if (col + units > MENU_PIN_COLS) { col = 0; x = gx; y += row_h + MENU_PIN_GAP; row_h = 0; }
            tile_tx[t] = x; tile_ty[t] = y; tile_tw[t] = w; tile_th[t] = h;
            if (h > row_h) row_h = h;
            x += units * (MENU_PIN_W + MENU_PIN_GAP);
            col += units;
        }
        grid_h = n > 0 ? (y + row_h) - (top + MENU_HEADER + 26) : MENU_PIN_H;
        return grid_h;
    }
    int first_group = 1;
    for (int g = 0; g < GRP_MAX; g++) {
        int have = 0;
        for (int i = 0; i < PIN_N && !have; i++)
            if (!pin_hidden_static[i] && grp_for_key(static_pin_key(i)) == g) have = 1;
        for (int j = 0; j < extra_pin_n && !have; j++)
            if (grp_for_key(extra_pins[j]) == g) have = 1;
        if (!have) continue;
        if (!first_group) y += MENU_PIN_GAP;
        grp_header_y[g] = y;
        y += 18;
        x = gx; col = 0; row_h = 0;
        first_group = 0;
        int start_t = n;
        for (int i = 0; i < PIN_N && n < MENU_MAX; i++) {
            if (pin_hidden_static[i] || grp_for_key(static_pin_key(i)) != g) continue;
            tile_kind[n] = 0; tile_idx[n] = i; n++;
        }
        for (int j = 0; j < extra_pin_n && n < MENU_MAX; j++) {
            if (grp_for_key(extra_pins[j]) != g) continue;
            tile_kind[n] = 1; tile_idx[n] = j; n++;
        }
        for (int t = start_t; t < n; t++) {
            int sz = tile_size_of(tile_kind[t], tile_idx[t]);
            int w = sz == 0 ? 84 : (sz == 2 ? 246 : 120);
            int h = sz == 0 ? 58 : (sz == 2 ? 128 : 88);
            int units = sz == 2 ? 2 : 1;
            if (col + units > MENU_PIN_COLS) { col = 0; x = gx; y += row_h + MENU_PIN_GAP; row_h = 0; }
            tile_tx[t] = x; tile_ty[t] = y; tile_tw[t] = w; tile_th[t] = h;
            if (h > row_h) row_h = h;
            x += units * (MENU_PIN_W + MENU_PIN_GAP);
            col += units;
        }
        y += row_h;
    }
    tile_n = n;
    grid_h = n > 0 ? (y - (top + MENU_HEADER + 26)) : MENU_PIN_H;
    if (left != 0) {
        static int lg_left = -1, lg_top = -1, lg_grid = -1;
        if (lg_left != left || lg_top != top || lg_grid != grid_h) {
            lg_left = left; lg_top = top; lg_grid = grid_h;
            serial_write("start: groups layout top=");
            serial_write_dec((uint64_t)top);
            serial_write(" grid=");
            serial_write_dec((uint64_t)grid_h);
            serial_write(" tiles=");
            serial_write_dec((uint64_t)tile_n);
            serial_write("\n");
        }
    }
    return grid_h;
}

static int all_btn_y(int top)
{
    layout_pins(0, top);
    return top + MENU_HEADER + 26 + grid_h + 28 + 3 * 32 + 10 + MENU_FREQ_H;
}

static int freq_y(int top)
{
    layout_pins(0, top);
    return top + MENU_HEADER + 26 + grid_h + 28 + 3 * 32 + 10;
}

static int freq_order(int *order)
{
    for (int i = 0; i < freq_n; i++) order[i] = i;
    for (int i = 0; i < freq_n; i++) {
        for (int j = i + 1; j < freq_n; j++) {
            int a = order[i], b = order[j], sw = 0;
            if (freq_counts[b] > freq_counts[a]) sw = 1;
            else if (freq_counts[b] == freq_counts[a] && cmp_name(freq_names[b], freq_names[a]) < 0) sw = 1;
            if (sw) { int t = order[i]; order[i] = order[j]; order[j] = t; }
        }
    }
    return freq_n > 4 ? 4 : freq_n;
}

static void capitalise(const char *src, char *dst, int cap)
{
    int i = 0;
    while (src[i] != '\0' && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
    if (dst[0] >= 'a' && dst[0] <= 'z')
        dst[0] = (char)(dst[0] - 'a' + 'A');
}

static void freq_load(void)
{
    if (freq_loaded) return;
    freq_loaded = 1;
    freq_n = 0;
    int64_t fd = vfs_open("startfreq");
    if (fd < 0) return;
    char buf[1024];
    int have = 0;
    while (have < 1023) {
        int64_t got = vfs_read(fd, buf + have, 1023 - have);
        if (got <= 0) break;
        have += (int)got;
    }
    buf[have] = '\0';
    vfs_close(fd);
    char *q = buf;
    while (*q && freq_n < FREQ_MAX) {
        while (*q == '\n' || *q == '\r' || *q == ' ') q++;
        if (!*q) break;
        char line[MENU_NAME_MAX];
        int li = 0;
        while (*q && *q != ' ' && *q != '\n' && *q != '\r' && li < MENU_NAME_MAX - 1)
            line[li++] = *q++;
        line[li] = '\0';
        while (*q == ' ') q++;
        int count = 0;
        while (*q >= '0' && *q <= '9') { count = count * 10 + (*q - '0'); q++; }
        while (*q && *q != '\n') q++;
        if (li > 0) {
            for (int k = 0; k <= li; k++) freq_names[freq_n][k] = line[k];
            freq_counts[freq_n] = count > 0 ? count : 1;
            freq_n++;
        }
    }
}

static void freq_save(void)
{
    vfs_remove("startfreq");
    int64_t fd = vfs_open_flags("startfreq", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    char buf[1024];
    int p = 0;
    for (int i = 0; i < freq_n && p < 1000; i++) {
        for (int j = 0; freq_names[i][j] && p < 1020; j++) buf[p++] = freq_names[i][j];
        if (p < 1020) buf[p++] = ' ';
        char tmp[12]; int ti = 0; int v = freq_counts[i];
        if (v == 0) tmp[ti++] = '0';
        while (v > 0 && ti < 11) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
        while (ti > 0 && p < 1020) buf[p++] = tmp[--ti];
        if (p < 1020) buf[p++] = '\n';
    }
    buf[p] = '\0';
    if (p > 0) vfs_write(fd, buf, (uint64_t)p);
    vfs_close(fd);
    disk_save();
}

static void recent_apps_load(void)
{
    if (recent_apps_loaded) return;
    recent_apps_loaded = 1;
    recent_app_count = 0;
    int64_t fd = vfs_open("startrecent");
    if (fd >= 0) {
        char buf[512];
        int have = 0;
        while (have < 511) {
            int64_t got = vfs_read(fd, buf + have, 511 - have);
            if (got <= 0) break;
            have += (int)got;
        }
        buf[have] = '\0';
        vfs_close(fd);
        char *q = buf;
        while (*q && recent_app_count < START_RECENT_APPS_MAX) {
            while (*q == '\n' || *q == '\r' || *q == ' ') q++;
            if (!*q) break;
            char line[MENU_NAME_MAX];
            int li = 0;
            while (*q && *q != '\n' && *q != '\r' && li < MENU_NAME_MAX - 1)
                line[li++] = *q++;
            line[li] = '\0';
            while (*q && *q != '\n') q++;
            if (li > 0) {
                for (int k = 0; k <= li; k++) recent_apps[recent_app_count][k] = line[k];
                recent_app_count++;
            }
        }
    }
    serial_write("start: recent apps restored ");
    serial_write_dec((uint64_t)recent_app_count);
    serial_write("\n");
}

static void recent_apps_save(void)
{
    vfs_remove("startrecent");
    int64_t fd = vfs_open_flags("startrecent", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    char buf[512];
    int p = 0;
    for (int i = 0; i < recent_app_count && p < 500; i++) {
        for (int j = 0; recent_apps[i][j] && p < 500; j++) buf[p++] = recent_apps[i][j];
        if (p < 510) buf[p++] = '\n';
    }
    if (p > 0) vfs_write(fd, buf, (uint64_t)p);
    vfs_close(fd);
    disk_save();
}

static void recent_apps_note(const char *name)
{
    if (!name || !name[0]) return;
    recent_apps_load();
    int found = -1;
    for (int i = 0; i < recent_app_count; i++) {
        int k = 0;
        while (recent_apps[i][k] == name[k] && name[k] != '\0') k++;
        if (recent_apps[i][k] == name[k]) { found = i; break; }
    }
    int limit = recent_app_count < START_RECENT_APPS_MAX ? recent_app_count : START_RECENT_APPS_MAX - 1;
    int top = found >= 0 ? found : limit;
    if (found < 0 && recent_app_count < START_RECENT_APPS_MAX) recent_app_count++;
    for (int i = top; i > 0; i--)
        for (int c = 0; c < MENU_NAME_MAX; c++) recent_apps[i][c] = recent_apps[i - 1][c];
    int k = 0;
    while (name[k] && k < MENU_NAME_MAX - 1) { recent_apps[0][k] = name[k]; k++; }
    recent_apps[0][k] = '\0';
    recent_apps_save();
    serial_write("start: recent app ");
    serial_write(name);
    serial_write("\n");
}

void startmenu_note_launch(const char *name)
{
    if (!name || !name[0]) return;
    freq_load();
    recent_apps_note(name);
    int idx = -1;
    for (int i = 0; i < freq_n; i++) {
        int k = 0;
        while (freq_names[i][k] == name[k] && name[k] != '\0') k++;
        if (freq_names[i][k] == name[k]) { idx = i; break; }
    }
    if (idx >= 0) {
        if (freq_counts[idx] < 9999) freq_counts[idx]++;
    } else if (freq_n < FREQ_MAX) {
        int k = 0;
        while (name[k] && k < MENU_NAME_MAX - 1) { freq_names[freq_n][k] = name[k]; k++; }
        freq_names[freq_n][k] = '\0';
        freq_counts[freq_n] = 1;
        idx = freq_n++;
    } else {
        int lo = 0;
        for (int i = 1; i < freq_n; i++) if (freq_counts[i] < freq_counts[lo]) lo = i;
        int k = 0;
        while (name[k] && k < MENU_NAME_MAX - 1) { freq_names[lo][k] = name[k]; k++; }
        freq_names[lo][k] = '\0';
        freq_counts[lo] = 1;
        idx = lo;
    }
    freq_save();
    serial_write("start: freq ");
    serial_write(name);
    serial_write(" ");
    serial_write_dec((uint64_t)freq_counts[idx]);
    serial_write("\n");
    klog("start: freq %s %d", name, freq_counts[idx]);
}

static int find_static_key(const char *key)
{
    for (int i = 0; i < PIN_N; i++) {
        const char *k = static_pin_key(i);
        int j = 0;
        while (k[j] && k[j] == key[j]) j++;
        if (k[j] == key[j]) return i;
    }
    return -1;
}

static int extra_pin_index(const char *name);

static void extra_pins_load(void)
{
    extra_pin_n = 0;
    pins_loaded = 1;
    for (int i = 0; i < PIN_N; i++) {
        pin_hidden_static[i] = 0;
        pin_size_static[i] = 1;
    }
    char names[MENU_MAX][24];
    int sizes[MENU_MAX];
    int n = settings_startpins_get(names, sizes, MENU_MAX);
    if (n < 0) return;
    for (int i = 0; i < PIN_N; i++) pin_hidden_static[i] = 1;
    for (int i = 0; i < n; i++) {
        int sz = sizes[i];
        if (sz < 0 || sz > 2) sz = 1;
        int si = find_static_key(names[i]);
        if (si >= 0) {
            pin_hidden_static[si] = 0;
            pin_size_static[si] = sz;
        } else if (extra_pin_n < MENU_MAX && names[i][0]) {
            int k = 0;
            while (names[i][k] && k < MENU_NAME_MAX - 1) { extra_pins[extra_pin_n][k] = names[i][k]; k++; }
            extra_pins[extra_pin_n][k] = '\0';
            extra_sizes[extra_pin_n] = sz;
            extra_pin_n++;
        }
        serial_write("start: loaded pin ");
        serial_write(names[i]);
        serial_write(" ");
        serial_write_dec((uint64_t)sz);
        serial_write("\n");
    }
    serial_write("start: pins loaded ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}

static void extra_pins_save(void)
{
    char names[MENU_MAX][24];
    int sizes[MENU_MAX];
    int n = 0;
    for (int i = 0; i < PIN_N && n < MENU_MAX; i++) {
        if (pin_hidden_static[i]) continue;
        const char *k = static_pin_key(i);
        int j = 0;
        while (k[j] && j < 23) { names[n][j] = k[j]; j++; }
        names[n][j] = '\0';
        sizes[n] = pin_size_static[i];
        n++;
    }
    for (int i = 0; i < extra_pin_n && n < MENU_MAX; i++) {
        int j = 0;
        while (extra_pins[i][j] && j < 23) { names[n][j] = extra_pins[i][j]; j++; }
        names[n][j] = '\0';
        sizes[n] = extra_sizes[i];
        n++;
    }
    settings_startpins_set(names, sizes, n);
    serial_write("start: pins saved ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}

static int extra_pin_index(const char *name)
{
    for (int i = 0; i < extra_pin_n; i++) {
        int same = 1;
        for (int k = 0; ; k++) {
            if (extra_pins[i][k] != name[k]) { same = 0; break; }
            if (extra_pins[i][k] == '\0') break;
        }
        if (same) return i;
    }
    return -1;
}

#define CTX_W_M 300

static int ctx_show_pin(void) { return ctx_action != SM_ACT_NONE && ctx_payload[0] != '\0'; }
static int ctx_show_tb(void) { return ctx_action == SM_ACT_PROGRAM && ctx_payload[0] != '\0'; }
static int ctx_show_uninstall(void)
{
    return ctx_action == SM_ACT_PROGRAM && ctx_payload[0] != '\0' &&
           !settings_app_is_system(ctx_payload);
}
static int ctx_is_extra(void) { return ctx_show_pin() && extra_pin_index(ctx_payload) >= 0; }
static int ctx_row_count(void)
{
    int n = 1;
    if (ctx_show_pin()) n++;
    if (ctx_show_tb()) n++;
    if (ctx_is_extra()) n += 2;
    if (ctx_is_tile) n += 6;
    if (ctx_show_uninstall()) n++;
    n++;
    return n;
}
static int ctx_height_m(void) { return 4 + ctx_row_count() * 24 + 4; }

static void filter_uninstalled(void)
{
    int dst = 0;
    for (int i = 0; i < extra_pin_n; i++) {
        if (settings_app_is_uninstalled(extra_pins[i])) continue;
        if (dst != i) {
            for (int c = 0; c < MENU_NAME_MAX; c++) extra_pins[dst][c] = extra_pins[i][c];
            extra_sizes[dst] = extra_sizes[i];
        }
        dst++;
    }
    extra_pin_n = dst;
    dst = 0;
    for (int i = 0; i < freq_n; i++) {
        if (settings_app_is_uninstalled(freq_names[i])) continue;
        if (dst != i) {
            for (int c = 0; c < MENU_NAME_MAX; c++) freq_names[dst][c] = freq_names[i][c];
            freq_counts[dst] = freq_counts[i];
        }
        dst++;
    }
    freq_n = dst;
}

void startmenu_refresh_uninstalled(void)
{
    filter_uninstalled();
}

void startmenu_open(int W, int H)
{
    freq_load();
    recent_apps_load();
    extra_pins_load();
    grp_load();
    {
        int named = 0, assigned = 0;
        for (int g = 0; g < GRP_MAX; g++) if (grp_name[g][0]) named++;
        for (int i = 0; i < grp_key_n; i++) if (grp_vals[i] > 0) assigned++;
        serial_write("start: groups state groups=");
        serial_write_dec((uint64_t)named);
        serial_write(" assigned=");
        serial_write_dec((uint64_t)assigned);
        serial_write("\n");
        serial_write("start: group names");
        for (int g = 0; g < GRP_MAX; g++) {
            if (!grp_name[g][0]) continue;
            serial_write(" ");
            serial_write_dec((uint64_t)g);
            serial_write("=");
            serial_write(grp_name[g]);
        }
        serial_write("\n");
    }
    filter_uninstalled();
    scan(H);
    open_flag = 1;
    view_all = 0;
    query_len = 0;
    query[0] = '\0';
    start_file_n = 0;
    result_sel = 0;
    pending = 0;
    menu_top_y = startmenu_top(W, H);
    serial_write("wm: start menu user ");
    serial_write(settings_display_name());
    serial_write("\n");
    klog("wm: start menu opened, %d programs", menu_count);
}

void startmenu_close(void)
{
    if (!open_flag)
        return;
    open_flag = 0;
    pending = 0;
    ctx_open = 0;
    klog("wm: start menu closed");
}

int startmenu_is_open(void) { return open_flag; }

int startmenu_query_active(void) { return query_len > 0; }

const char *startmenu_payload(void)
{
    return payload;
}

int startmenu_take_action(void)
{
    int a = pending;
    pending = 0;
    return a;
}

static void choose(int action, const char *text)
{
    pending = action;
    int i = 0;
    if (text != NULL) {
        while (text[i] != '\0' && i < (int)sizeof payload - 1) {
            payload[i] = text[i];
            i++;
        }
    }
    payload[i] = '\0';
    if (action != SM_ACT_CONSUMED && action != SM_ACT_NONE)
        open_flag = 0;
}

int startmenu_inside(int mx, int my, int W, int H)
{
    int left = menu_left(W);
    int top = startmenu_top(W, H);
    return mx >= left && mx < left + MENU_W &&
           my >= top && my < top + startmenu_height(W, H);
}

int startmenu_right_click(int mx, int my, int W, int H)
{
    /* If the context menu is already open, a right click elsewhere closes it. */
    if (ctx_open) {
        int cw = CTX_W_M, ch = ctx_height_m();
        if (mx >= ctx_x && mx < ctx_x + cw && my >= ctx_y && my < ctx_y + ch) {
            /* item click handled by left click path; ignore here */
            return 1;
        }
        ctx_open = 0;
        return 1;
    }

    if (!open_flag) return 0;
    int top = startmenu_top(W, H);
    int left = menu_left(W);

    /* Find target pinned tile (only in the pinned grid, not in search/list). */
    layout_pins(left, top);
    for (int t = 0; t < tile_n && !(view_all || query_len > 0); t++) {
        int tx = tile_tx[t], ty = tile_ty[t], tw = tile_tw[t], th = tile_th[t];
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) {
            int k = tile_kind[t], idx = tile_idx[t];
            int act; const char *key;
            if (k == 0) { act = pins[idx].action; key = static_pin_key(idx); }
            else { act = SM_ACT_PROGRAM; key = extra_pins[idx]; }
            if (act == SM_ACT_NONE) return 0;
            ctx_action = act;
            ctx_is_tile = 1;
            int j = 0;
            while (key[j] && j < MENU_NAME_MAX - 1) { ctx_payload[j] = key[j]; j++; }
            ctx_payload[j] = '\0';
            const char *runp = (k == 0 && pins[idx].payload != NULL) ? pins[idx].payload : key;
            int rj = 0;
            while (runp[rj] && rj < (int)sizeof ctx_run_payload - 1) { ctx_run_payload[rj] = runp[rj]; rj++; }
            ctx_run_payload[rj] = '\0';
            ctx_pinned = 1;
            ctx_tb = (act == SM_ACT_PROGRAM && key[0] != '\0');
            ctx_tb_pinned = ctx_tb && desktop_taskbar_app_is_pinned(key);
            ctx_x = mx; ctx_y = my;
            int chh = ctx_height_m();
            if (ctx_x + CTX_W_M > left + MENU_W) ctx_x = left + MENU_W - CTX_W_M;
            if (ctx_y + chh > top + startmenu_height(W,H)) ctx_y = top + startmenu_height(W,H) - chh;
            if (ctx_x < left) ctx_x = left;
            if (ctx_y < top) ctx_y = top;
            ctx_open = 1;
            klog("wm: start menu context menu");
            return 1;
        }
    }

    /* All-apps rows / grouped search rows. */
    if (query_len > 0) {
        struct srch_layout L;
        srch_layout_build(&L);
        int glob = -1;
        if (srch_hit(&L, left, top, mx, my, &glob)) {
            int rec = count_recent_app_matches();
            int apps = count_matches();
            int which = -1;
            if (glob >= 0 && glob < rec) {
                int ri = recent_app_match_at(glob);
                if (ri >= 0) {
                    ctx_action = SM_ACT_PROGRAM;
                    int j = 0;
                    while (recent_apps[ri][j] && j < MENU_NAME_MAX - 1) { ctx_payload[j] = recent_apps[ri][j]; j++; }
                    ctx_payload[j] = '\0';
                    int rj = 0;
                    while (ctx_payload[rj] && rj < (int)sizeof ctx_run_payload - 1) { ctx_run_payload[rj] = ctx_payload[rj]; rj++; }
                    ctx_run_payload[rj] = '\0';
                    ctx_is_tile = 0;
                    int svi = find_static_key(ctx_payload);
                    ctx_pinned = (extra_pin_index(ctx_payload) >= 0) || (svi >= 0 && !pin_hidden_static[svi]);
                    ctx_tb = 1;
                    ctx_tb_pinned = desktop_taskbar_app_is_pinned(ctx_payload);
                    ctx_x = mx; ctx_y = my;
                    int chh = ctx_height_m();
                    if (ctx_x + CTX_W_M > left + MENU_W) ctx_x = left + MENU_W - CTX_W_M;
                    if (ctx_y + chh > top + startmenu_height(W,H)) ctx_y = top + startmenu_height(W,H) - chh;
                    if (ctx_x < left) ctx_x = left;
                    if (ctx_y < top) ctx_y = top;
                    ctx_open = 1;
                    klog("wm: start menu context menu");
                    return 1;
                }
            } else if (glob >= rec && glob < rec + apps) {
                which = match_at(glob - rec);
                if (which >= 0) {
                    ctx_action = SM_ACT_PROGRAM;
                    int j = 0;
                    const char *nm = matched_app(which);
                    while (nm[j] && j < MENU_NAME_MAX - 1) { ctx_payload[j] = nm[j]; j++; }
                    ctx_payload[j] = '\0';
                    int rj = 0;
                    while (ctx_payload[rj] && rj < (int)sizeof ctx_run_payload - 1) { ctx_run_payload[rj] = ctx_payload[rj]; rj++; }
                    ctx_run_payload[rj] = '\0';
                    ctx_is_tile = 0;
                    int svi = find_static_key(ctx_payload);
                    ctx_pinned = (extra_pin_index(ctx_payload) >= 0) || (svi >= 0 && !pin_hidden_static[svi]);
                    ctx_tb = (ctx_payload[0] != '\0');
                    ctx_tb_pinned = ctx_tb && desktop_taskbar_app_is_pinned(ctx_payload);
                    ctx_x = mx; ctx_y = my;
                    int chh = ctx_height_m();
                    if (ctx_x + CTX_W_M > left + MENU_W) ctx_x = left + MENU_W - CTX_W_M;
                    if (ctx_y + chh > top + startmenu_height(W,H)) ctx_y = top + startmenu_height(W,H) - chh;
                    if (ctx_x < left) ctx_x = left;
                    if (ctx_y < top) ctx_y = top;
                    ctx_open = 1;
                    klog("wm: start menu context menu");
                    return 1;
                }
            }
        }
    } else if (view_all) {
        int rows = count_matches();
        int cols = 3;
        int per = (rows + cols - 1) / cols;
        if (per < 1) per = 1;
        int colw = (MENU_W - 20 - 4 * (cols - 1)) / cols;
        for (int i = 0; i < rows; i++) {
            int col = i / per, row = i % per;
            int rx = left + 10 + col * (colw + 4);
            int ry = top + MENU_HEADER + 34 + row * MENU_ITEM_H;
            if (mx >= rx - 4 && mx < rx + colw - 4 &&
                my >= ry && my < ry + MENU_ITEM_H) {
                int which = match_at(i);
                if (which >= 0) {
                    ctx_action = SM_ACT_PROGRAM;
                    int j = 0;
                    const char *nm = menu_names[which];
                    while (nm[j] && j < MENU_NAME_MAX - 1) { ctx_payload[j] = nm[j]; j++; }
                    ctx_payload[j] = '\0';
                    int rj = 0;
                    while (ctx_payload[rj] && rj < (int)sizeof ctx_run_payload - 1) { ctx_run_payload[rj] = ctx_payload[rj]; rj++; }
                    ctx_run_payload[rj] = '\0';
                    ctx_is_tile = 0;
                    int svi = find_static_key(ctx_payload);
                    ctx_pinned = (extra_pin_index(ctx_payload) >= 0) || (svi >= 0 && !pin_hidden_static[svi]);
                    ctx_tb = (ctx_payload[0] != '\0');
                    ctx_tb_pinned = ctx_tb && desktop_taskbar_app_is_pinned(ctx_payload);
                    ctx_x = mx; ctx_y = my;
                    int chh = ctx_height_m();
                    if (ctx_x + CTX_W_M > left + MENU_W) ctx_x = left + MENU_W - CTX_W_M;
                    if (ctx_y + chh > top + startmenu_height(W,H)) ctx_y = top + startmenu_height(W,H) - chh;
                    if (ctx_x < left) ctx_x = left;
                    if (ctx_y < top) ctx_y = top;
                    ctx_open = 1;
                    klog("wm: start menu context menu");
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* (removed) */
#if 0
int _unused(int mx, int my, int W, int H)
{
    if (!open_flag) return 0;
    int top = startmenu_top(W, H);
    int left = menu_left(W);

    /* Pinned tiles. */
    int total_pins = PIN_N + extra_pin_n;
    for (int i = 0; i < total_pins; i++) {
        int tx = pin_x(left, i), ty = pin_y(top, i);
        if (mx >= tx && mx < tx + MENU_PIN_W && my >= ty && my < ty + MENU_PIN_H) {
            const char *name = NULL;
            if (i < PIN_N) {
                if (pins[i].action == SM_ACT_PROGRAM)
                    name = pins[i].payload;
            } else {
                name = extra_pins[i - PIN_N];
            }
            if (name) {
                int idx = extra_pin_index(name);
                if (idx >= 0) {
                    /* unpin */
                    for (int k = idx; k < extra_pin_n - 1; k++)
                        for (int c = 0; c < MENU_NAME_MAX; c++)
                            extra_pins[k][c] = extra_pins[k+1][c];
                    extra_pin_n--;
                } else {
                    if (extra_pin_n < MENU_MAX) {
                        for (int c = 0; c < MENU_NAME_MAX; c++)
                            extra_pins[extra_pin_n][c] = name[c];
                        extra_pin_n++;
                    }
                }
                extra_pins_save();
            }
            return 1;
        }
    }

    /* All-apps rows (view_all or search). */
    if (view_all || query_len > 0) {
        int rows = count_matches();
        int per = (rows + 1) / 2;
        if (per < 1) per = 1;
        for (int i = 0; i < rows; i++) {
            int col = i / per, row = i % per;
            int rx = left + 10 + col * (MENU_W / 2 + 4);
            int ry = top + MENU_HEADER + 34 + row * MENU_ITEM_H;
            if (mx >= rx - 4 && mx < rx + MENU_W / 2 - 8 &&
                my >= ry && my < ry + MENU_ITEM_H) {
                int which = match_at(i);
                if (which >= 0) {
                    const char *name = matched_app(which);
                    int idx = extra_pin_index(name);
                    if (idx >= 0) {
                        for (int k = idx; k < extra_pin_n - 1; k++)
                            for (int c = 0; c < MENU_NAME_MAX; c++)
                                extra_pins[k][c] = extra_pins[k+1][c];
                        extra_pin_n--;
                    } else {
                        if (extra_pin_n < MENU_MAX) {
                            for (int c = 0; c < MENU_NAME_MAX; c++)
                                extra_pins[extra_pin_n][c] = name[c];
                            extra_pin_n++;
                        }
                    }
                    extra_pins_save();
                }
                return 1;
            }
        }
    }
    return 0;
}

#endif

int startmenu_click(int mx, int my, int W, int H)
{
    if (ctx_open) {
        int ch = ctx_height_m();
        if (mx >= ctx_x && mx < ctx_x + CTX_W_M && my >= ctx_y && my < ctx_y + ch) {
            int item = (my - ctx_y - 4) / 24;
            int row = 0;
            if (item == row++) {
                ctx_open = 0;
                choose(ctx_action, ctx_run_payload[0] ? ctx_run_payload : ctx_payload);
                serial_write("start: context open ");
                serial_write(ctx_payload);
                serial_write("\n");
                return ctx_action;
            }
            if (ctx_show_pin() && item == row++) {
                int idx = extra_pin_index(ctx_payload);
                int si = find_static_key(ctx_payload);
                if (ctx_is_tile && si >= 0 && !pin_hidden_static[si]) {
                    pin_hidden_static[si] = 1;
                    serial_write("start: unpin ");
                    serial_write(ctx_payload);
                    serial_write("\n");
                } else if (idx >= 0) {
                    for (int k = idx; k < extra_pin_n - 1; k++) {
                        for (int c = 0; c < MENU_NAME_MAX; c++)
                            extra_pins[k][c] = extra_pins[k+1][c];
                        extra_sizes[k] = extra_sizes[k+1];
                    }
                    extra_pin_n--;
                    serial_write("start: unpin ");
                    serial_write(ctx_payload);
                    serial_write("\n");
                } else if (si >= 0) {
                    pin_hidden_static[si] = 0;
                    serial_write("start: pin ");
                    serial_write(ctx_payload);
                    serial_write("\n");
                } else if (extra_pin_n < MENU_MAX) {
                    int j = 0;
                    while (ctx_payload[j] && j < MENU_NAME_MAX - 1) { extra_pins[extra_pin_n][j] = ctx_payload[j]; j++; }
                    extra_pins[extra_pin_n][j] = '\0';
                    extra_sizes[extra_pin_n] = 1;
                    extra_pin_n++;
                    serial_write("start: pin ");
                    serial_write(ctx_payload);
                    serial_write("\n");
                }
                extra_pins_save();
                int vis = extra_pin_n;
                for (int i = 0; i < PIN_N; i++) if (!pin_hidden_static[i]) vis++;
                serial_write("start: pinned ");
                serial_write_dec((uint64_t)vis);
                serial_write("\n");
                ctx_open = 0;
                return SM_ACT_CONSUMED;
            }
            if (ctx_show_tb() && item == row++) {
                desktop_taskbar_app_pin(ctx_payload, !ctx_tb_pinned);
                ctx_tb_pinned = !ctx_tb_pinned;
                ctx_open = 0;
                return SM_ACT_CONSUMED;
            }
            if (ctx_is_extra()) {
                if (item == row) {
                    int idx = extra_pin_index(ctx_payload);
                    if (idx > 0) {
                        char tmp[MENU_NAME_MAX];
                        for (int c = 0; c < MENU_NAME_MAX; c++) tmp[c] = extra_pins[idx-1][c];
                        for (int c = 0; c < MENU_NAME_MAX; c++) extra_pins[idx-1][c] = extra_pins[idx][c];
                        for (int c = 0; c < MENU_NAME_MAX; c++) extra_pins[idx][c] = tmp[c];
                        extra_pins_save();
                        serial_write("start: pinned reordered\n");
                    }
                    ctx_open = 0;
                    return SM_ACT_CONSUMED;
                }
                row++;
                if (item == row) {
                    int idx = extra_pin_index(ctx_payload);
                    if (idx >= 0 && idx < extra_pin_n - 1) {
                        char tmp[MENU_NAME_MAX];
                        for (int c = 0; c < MENU_NAME_MAX; c++) tmp[c] = extra_pins[idx+1][c];
                        for (int c = 0; c < MENU_NAME_MAX; c++) extra_pins[idx+1][c] = extra_pins[idx][c];
                        for (int c = 0; c < MENU_NAME_MAX; c++) extra_pins[idx][c] = tmp[c];
                        extra_pins_save();
                        serial_write("start: pinned reordered\n");
                    }
                    ctx_open = 0;
                    return SM_ACT_CONSUMED;
                }
                row++;
            }
            if (ctx_is_tile) {
                for (int sz = 0; sz < 3; sz++) {
                    if (item == row++) {
                        int si = find_static_key(ctx_payload);
                        if (si >= 0) pin_size_static[si] = sz;
                        else {
                            int ei = extra_pin_index(ctx_payload);
                            if (ei >= 0) extra_sizes[ei] = sz;
                        }
                        extra_pins_save();
                        serial_write("start: size ");
                        serial_write(ctx_payload);
                        serial_write(" ");
                        serial_write_dec((uint64_t)sz);
                        serial_write("\n");
                        ctx_open = 0;
                        return SM_ACT_CONSUMED;
                    }
                }
                if (item == row++) {
                    ctx_open = 0;
                    int g = grp_for_key(ctx_payload);
                    grp_assign(ctx_payload, (g + 1) % GRP_MAX);
                    return SM_ACT_CONSUMED;
                }
                if (item == row++) {
                    ctx_open = 0;
                    grp_remove_key(ctx_payload);
                    return SM_ACT_CONSUMED;
                }
                if (item == row++) {
                    ctx_open = 0;
                    grp_rename_open = 1;
                    grp_rename_id = grp_for_key(ctx_payload);
                    grp_rename_len = 0;
                    const char *nm = grp_name[grp_rename_id];
                    while (nm[grp_rename_len] && grp_rename_len < 23) {
                        grp_rename_buf[grp_rename_len] = nm[grp_rename_len];
                        grp_rename_len++;
                    }
                    grp_rename_buf[grp_rename_len] = '\0';
                    grp_rename_fresh = 1;
                    serial_write("start: group rename begin ");
                    serial_write_dec((uint64_t)grp_rename_id);
                    serial_write("\n");
                    return SM_ACT_CONSUMED;
                }
            }
            if (ctx_show_uninstall() && item == row++) {
                ctx_open = 0;
                serial_write("start: uninstall ");
                serial_write(ctx_payload);
                serial_write("\n");
                choose(SM_ACT_UNINSTALL, ctx_payload);
                return SM_ACT_UNINSTALL;
            }
            if (item == row) {
                ctx_open = 0;
                serial_write("start: open location ");
                serial_write(ctx_payload);
                serial_write("\n");
                choose(SM_ACT_EXPLORER, "bin");
                return SM_ACT_EXPLORER;
            }
        }
        ctx_open = 0;
        return SM_ACT_CONSUMED;
    }
    int top = startmenu_top(W, H);
    int left = menu_left(W);

    if (my < top + MENU_HEADER)
        return SM_ACT_CONSUMED;

    if (view_all || query_len > 0) {
        if (my < top + MENU_HEADER + 34) {
            if (mx < left + 150) {
                if (query_len > 0) {
                    query_len = 0;
                    query[0] = '\0';
                    result_sel = 0;
                    klog("wm: menu search cleared");
                } else {
                    view_all = 0;
                    result_sel = 0;
                    klog("wm: menu view pinned");
                }
                return SM_ACT_CONSUMED;
            }
            return SM_ACT_CONSUMED;
        }
        if (query_len > 0) {
            struct srch_layout L;
            srch_layout_build(&L);
            int glob = -1;
            if (srch_hit(&L, left, top, mx, my, &glob) && glob >= 0) {
                result_sel = glob;
                int rec = count_recent_app_matches();
                int apps = count_matches();
                if (glob < rec) {
                    int ri = recent_app_match_at(glob);
                    if (ri >= 0) {
                        choose(SM_ACT_PROGRAM, recent_apps[ri]);
                        return SM_ACT_PROGRAM;
                    }
                } else if (glob < rec + apps) {
                    int which = match_at(glob - rec);
                    if (which >= 0) {
                        choose(SM_ACT_PROGRAM, matched_app(which));
                        return SM_ACT_PROGRAM;
                    }
                } else if (glob < rec + apps + start_file_n) {
                    int fi = glob - rec - apps;
                    if (fi >= 0 && fi < start_file_n) {
                        serial_write("wm: start file ");
                        serial_write(start_files[fi]);
                        serial_write("\n");
                        choose(SM_ACT_FILE, start_files[fi]);
                        return SM_ACT_FILE;
                    }
                } else {
                    int si = settings_match_at(glob - rec - apps - start_file_n);
                    if (si >= 0) {
                        choose(SM_ACT_SETTINGS, start_settings_page[si]);
                        serial_write("start: settings ");
                        serial_write(start_settings[si]);
                        serial_write("\n");
                        return SM_ACT_SETTINGS;
                    }
                }
            }
            int sy = top + MENU_HEADER + 34 + srch_content_height() + 8;
            if (my >= sy && my < sy + 34)
                { choose(SM_ACT_SHOW_DESKTOP, NULL); return SM_ACT_SHOW_DESKTOP; }
            return SM_ACT_CONSUMED;
        }
        int rows = result_count();
        int app_rows = count_matches();
        int cols = 3;
        int per = (rows + cols - 1) / cols;
        if (per < 1) per = 1;
        int colw = (MENU_W - 20 - 4 * (cols - 1)) / cols;
        int col = (mx - (left + 10)) / (colw + 4);
        if (col < 0) col = 0;
        if (col >= cols) col = cols - 1;
        int ry = my - (top + MENU_HEADER + 34);
        int row = ry / MENU_ITEM_H;
        if (ry >= 0 && row < per) {
            int idx = col * per + row;
            if (idx < rows) {
                result_sel = idx;
                if (idx < app_rows) {
                    int which = match_at(idx);
                    if (which >= 0) {
                        choose(SM_ACT_PROGRAM, matched_app(which));
                        return SM_ACT_PROGRAM;
                    }
                } else {
                    int fi = idx - app_rows;
                    if (fi >= 0 && fi < start_file_n) {
                        serial_write("wm: start file ");
                        serial_write(start_files[fi]);
                        serial_write("\n");
                        choose(SM_ACT_FILE, start_files[fi]);
                        return SM_ACT_FILE;
                    }
                }
            }
        }
        int sy = top + MENU_HEADER + 34 + per * MENU_ITEM_H + 8;
        if (my >= sy && my < sy + 34)
            { choose(SM_ACT_SHOW_DESKTOP, NULL); return SM_ACT_SHOW_DESKTOP; }
        return SM_ACT_CONSUMED;
    }

    /* Recent app chips on the pinned header line (top of the panel). */
    if (recent_app_count > 0 && my >= top + MENU_HEADER + 2 &&
        my < top + MENU_HEADER + 24 && mx >= left + 140) {
        int rx = left + 140;
        for (int i = 0; i < recent_app_count; i++) {
            if (settings_app_is_uninstalled(recent_apps[i])) continue;
            char label[MENU_NAME_MAX + 8];
            const char *rlab = display_name(recent_apps[i], label, (int)sizeof label);
            int w = gfx_text_ui_width(rlab) + 18;
            if (w < 44) w = 44;
            if (rx + w > left + MENU_W - 12) break;
            if (mx >= rx && mx < rx + w) {
                choose(SM_ACT_PROGRAM, recent_apps[i]);
                serial_write("wm: menu enter ");
                serial_write(recent_apps[i]);
                serial_write("\n");
                serial_write("wm: start launch ");
                serial_write(recent_apps[i]);
                serial_write("\n");
                return SM_ACT_PROGRAM;
            }
            rx += w + 6;
        }
    }

    layout_pins(left, top);
    for (int t = 0; t < tile_n; t++) {
        int tx = tile_tx[t], ty = tile_ty[t], tw = tile_tw[t], th = tile_th[t];
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) {
            int k = tile_kind[t], idx = tile_idx[t];
            serial_write("wm: startmenu press tile ");
            serial_write_dec((uint64_t)t);
            serial_write(" ");
            serial_write(k == 0 ? tr(pins[idx].label) : extra_pins[idx]);
            serial_write("\n");
            if (k == 0) {
                choose(pins[idx].action, pins[idx].payload);
                return pins[idx].action;
            } else {
                choose(SM_ACT_PROGRAM, extra_pins[idx]);
                return SM_ACT_PROGRAM;
            }
        }
    }

    /* Recommended rows: two folders, real and useful. */
    int ry = top + MENU_HEADER + 26 + layout_pins(left, top) + 28;
    if (my >= ry && my < ry + 96) {
        int row = (my - ry) / 32;
        if (row == 0) { choose(SM_ACT_EXPLORER, "docs"); return SM_ACT_EXPLORER; }
        if (row == 1) { choose(SM_ACT_EXPLORER, "tmp"); return SM_ACT_EXPLORER; }
        if (row == 2) { choose(SM_ACT_EXPLORER, "Corbeille"); return SM_ACT_EXPLORER; }
    }

    int fqy = freq_y(top);
    if (my >= fqy + 22 && my < fqy + 22 + 48 && mx >= left + 12 && mx < left + MENU_W - 12) {
        int order[FREQ_MAX];
        int shown = freq_order(order);
        int colw = (MENU_W - 24 - 8) / 2;
        int col = (mx - (left + 12)) / (colw + 8);
        int row = (my - (fqy + 22)) / 24;
        if (col >= 0 && col < 2 && row >= 0 && row < 2) {
            int fi = row * 2 + col;
            if (fi < shown) {
                choose(SM_ACT_PROGRAM, freq_names[order[fi]]);
                return SM_ACT_PROGRAM;
            }
        }
    }

    int by = all_btn_y(top);
    if (my >= by && my < by + 34) {
        view_all = 1;
        result_sel = 0;
        query_len = 0;
        query[0] = '\0';
        klog("wm: menu view all");
        return SM_ACT_CONSUMED;
    }

    int fy = top + startmenu_height(W, H) - MENU_FOOTER;
    if (my >= fy) {
        if (mx >= left + MENU_W - 56) {
            choose(SM_ACT_POWER, NULL);
            return SM_ACT_POWER;
        }
        if (mx >= left + MENU_W - 234) {
            choose(SM_ACT_SHOW_DESKTOP, NULL);
            return SM_ACT_SHOW_DESKTOP;
        }
        return SM_ACT_CONSUMED;
    }
    return SM_ACT_CONSUMED;
}

static void result_label(int idx, char *buf, int cap)
{
    buf[0] = '\0';
    if (idx < 0 || cap < 2) return;
    int rec = count_recent_app_matches();
    if (idx < rec) {
        int ri = recent_app_match_at(idx);
        if (ri >= 0) {
            int k = 0;
            while (recent_apps[ri][k] && k < cap - 1) { buf[k] = recent_apps[ri][k]; k++; }
            buf[k] = '\0';
        }
        return;
    }
    idx -= rec;
    int apps = count_matches();
    if (idx < apps) {
        int which = match_at(idx);
        if (which >= 0) {
            const char *an = matched_app(which);
            int k = 0;
            while (an[k] && k < cap - 1) { buf[k] = an[k]; k++; }
            buf[k] = '\0';
        }
        return;
    }
    idx -= apps;
    if (idx < start_file_n) {
        int k = 0;
        while (start_files[idx][k] && k < cap - 1) { buf[k] = start_files[idx][k]; k++; }
        buf[k] = '\0';
        return;
    }
    idx -= start_file_n;
    int si = settings_match_at(idx);
    if (si >= 0) {
        int k = 0;
        while (start_settings[si][k] && k < cap - 1) { buf[k] = start_settings[si][k]; k++; }
        buf[k] = '\0';
    }
}

int startmenu_key(int ch)
{
    if (!open_flag)
        return 0;
    if (grp_rename_open) {
        if (ch == 27) {
            grp_rename_open = 0;
            serial_write("start: group rename cancel\n");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            grp_rename_open = 0;
            if (grp_rename_len > 0) {
                int g = grp_rename_id;
                if (g >= 0 && g < GRP_MAX) {
                    int k = 0;
                    while (k < grp_rename_len && k < 23) { grp_name[g][k] = grp_rename_buf[k]; k++; }
                    grp_name[g][k] = '\0';
                    grp_save();
                    serial_write("start: group renamed ");
                    serial_write_dec((uint64_t)g);
                    serial_write(" ");
                    serial_write(grp_name[g]);
                    serial_write("\n");
                    klog("start: group renamed %d %s", g, grp_name[g]);
                }
            }
            return 1;
        }
        if (ch == '\b') {
            grp_rename_fresh = 0;
            if (grp_rename_len > 0) grp_rename_len--;
            grp_rename_buf[grp_rename_len] = '\0';
            return 1;
        }
        if (ch >= 32 && ch < 127) {
            if (grp_rename_fresh) { grp_rename_len = 0; grp_rename_buf[0] = '\0'; grp_rename_fresh = 0; }
            if (grp_rename_len < 23) {
                grp_rename_buf[grp_rename_len++] = (char)ch;
                grp_rename_buf[grp_rename_len] = '\0';
            }
        }
        return 1;
    }
    if (ch == 27) {
        if (query_len > 0) {
            query_len = 0;
            query[0] = '\0';
            result_sel = 0;
            klog("wm: menu search cleared");
            return 1;
        }
        startmenu_close();
        return 1;
    }
    if (ch == '\b') {
        if (query_len > 0) {
            query_len--;
            query[query_len] = '\0';
            result_sel = 0;
            scan_start_files();
            klog("wm: menu search %s", query);
            serial_write("wm: start search ");
            serial_write(query);
            serial_write(" apps=");
            serial_write_dec((uint64_t)count_matches());
            serial_write(" files=");
            serial_write_dec((uint64_t)start_file_n);
            serial_write(" settings=");
            serial_write_dec((uint64_t)count_settings_matches());
            serial_write(" recent=");
            serial_write_dec((uint64_t)count_recent_matches());
            serial_write("\n");
            log_search_groups();
        }
        return 1;
    }
    if (ch == 0x1E || ch == 0x1F) {
        int total = result_count();
        if (total > 0) {
            if (result_sel < 0 || result_sel >= total) result_sel = 0;
            else if (ch == 0x1E) result_sel = (result_sel + total - 1) % total;
            else result_sel = (result_sel + 1) % total;
            char lbuf[96];
            result_label(result_sel, lbuf, (int)sizeof lbuf);
            serial_write("wm: menu select ");
            serial_write_dec((uint64_t)result_sel);
            serial_write(" ");
            serial_write(lbuf);
            serial_write("\n");
            klog("wm: menu select %d %s", result_sel, lbuf);
        }
        return 1;
    }
    if (ch == '\n') {
        int total = result_count();
        if (total > 0) {
            if (result_sel < 0 || result_sel >= total) result_sel = 0;
            if (launch_result(result_sel)) return 1;
        }
        /* Settings search. */
        for (int i = 0; i < START_SETTINGS_N; i++) {
            int hit = 1;
            for (int k = 0; k < query_len; k++) {
                char c = (k < (int)strlen(start_settings[i])) ? start_settings[i][k] : '\0';
                if (c == '\0' || ci_char(c) != ci_char(query[k])) { hit = 0; break; }
            }
            if (hit && query_len > 0) {
                choose(SM_ACT_SETTINGS, start_settings_page[i]);
                serial_write("start: settings ");
                serial_write(start_settings[i]);
                serial_write("\n");
                return 1;
            }
        }
        /* Recent files search. */
        for (int i = 0; i < START_RECENT_N; i++) {
            int hit = 1;
            for (int k = 0; k < query_len; k++) {
                char c = (k < (int)strlen(start_recent[i])) ? start_recent[i][k] : '\0';
                if (c == '\0' || ci_char(c) != ci_char(query[k])) { hit = 0; break; }
            }
            if (hit && query_len > 0) {
                choose(SM_ACT_EXPLORER, "docs");
                serial_write("start: recent ");
                serial_write(start_recent[i]);
                serial_write("\n");
                return 1;
            }
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && query_len < (int)sizeof query - 1) {
        query[query_len++] = (char)ch;
        query[query_len] = '\0';
        if (query[query_len - 1] >= 'A' && query[query_len - 1] <= 'Z')
            query[query_len - 1] = (char)(query[query_len - 1] - 'A' + 'a');
        result_sel = 0;
        scan_start_files();
        klog("wm: menu search %s", query);
        serial_write("wm: start search ");
        serial_write(query);
        serial_write(" apps=");
        serial_write_dec((uint64_t)count_matches());
        serial_write(" files=");
        serial_write_dec((uint64_t)start_file_n);
        serial_write(" settings=");
        serial_write_dec((uint64_t)count_settings_matches());
        serial_write(" recent=");
        serial_write_dec((uint64_t)count_recent_matches());
        serial_write("\n");
        log_search_groups();
        return 1;
    }
    return 1;
}

/* One program name to one real Windows icon. The list above is read from
 * /bin, so this table only knows the names the initrd ships; a program added
 * later wears the generic executable ICO. Before this every row drew the same
 * white-sheet icon, which is how a menu of thirty programs looked like a menu
 * of one. */
static enum wc_icon program_icon(const char *name)
{
    static const struct {
        const char *name;
        enum wc_icon icon;
    } table[] = {
        { "calc",     WC_ICON_CALC_APP },
        { "media",    WC_ICON_MEDIA_APP },
        { "note",     WC_ICON_NOTEPAD },
        { "browser",  WC_ICON_BROWSER },
        { "imgview",  WC_ICON_PHOTOS },
        { "paint",    WC_ICON_PAINT_APP },
        { "wordpad",  WC_ICON_WORDPAD_APP },
        { "weather",  WC_ICON_WEATHER_APP },
        { "recorder", WC_ICON_RECORDER_APP },
        { "pdf",      WC_ICON_PDF_APP },
        { "view",     WC_ICON_FILE_TEXT },
        { "cat",      WC_ICON_FILE_TEXT },
        { "ls",       WC_ICON_FOLDER },
        { "find",     WC_ICON_SEARCH },
        { "where",    WC_ICON_SEARCH },
        { "unzip",    WC_ICON_FILE_ZIP },
        { "motd",     WC_ICON_INFO },
        { "date",     WC_ICON_CLOCK },
        { "time",     WC_ICON_CLOCK },
        { "whoami",   WC_ICON_USER },
        { "pkg",      WC_ICON_STORE },
        { "apt",      WC_ICON_STORE },
        { "winget",   WC_ICON_STORE },
        { "control",  WC_ICON_CONTROL_APP },
        { "panneau",  WC_ICON_CONTROL_APP },
        { "regedit",  WC_ICON_REGEDIT_APP },
        { "reg",      WC_ICON_REGEDIT_APP },
        { "devmgr",   WC_ICON_DEVMGR_APP },
        { "gestionnaire", WC_ICON_DEVMGR_APP },
        { "eventlog", WC_ICON_EVENTLOG_APP },
        { "eventvwr", WC_ICON_EVENTLOG_APP },
        { "sticky",   WC_ICON_STICKY_APP },
        { "installer", WC_ICON_SETUP_APP },
        { "snip",     WC_ICON_SNIP_APP },
        { "snippingtool", WC_ICON_SNIP_APP },
        { "calendar", WC_ICON_CALENDAR },
        { "clock",    WC_ICON_CLOCK },
        { "video",    WC_ICON_VIDEO_APP },
        { "vidplay",  WC_ICON_VIDEO_APP },
        { "lecteurvideo", WC_ICON_VIDEO_APP },
        { "camera",   WC_ICON_CAMERA },
        { "contacts", WC_ICON_CONTACTS },
        { "phone",    WC_ICON_PHONE },
        { "todo",     WC_ICON_TODO },
        { "wincraft", WC_ICON_WINCRAFT_APP },
        { "doom", WC_ICON_DOOM_APP },
        { "tetris", WC_ICON_TETRIS_APP },
        { "solitaire", WC_ICON_SOLITAIRE_APP },
        { "tasklist", WC_ICON_TASKMGR_APP },
        { "taskmgr",  WC_ICON_TASKMGR_APP },
        { "store",    WC_ICON_STORE },
        { "terminal", WC_ICON_TERMINAL },
        { "wt",       WC_ICON_TERMINAL },
    };

    for (int i = 0; i < (int)(sizeof table / sizeof table[0]); i++) {
        const char *a = name, *b = table[i].name;
        while (*a != '\0' && *a == *b) { a++; b++; }
        if (*a == *b)
            return table[i].icon;
    }
    return WC_ICON_FILE_EXE;
}

static void draw_tile(int x, int y, int w, int h, int hot, const char *label,
                      enum wc_icon icon, int fx)
{
    if (hot) {
        /* Le fond de survol nait au centre puis grandit jusqu'aux bords. */
        int inset = 3 - (3 * fx + 50) / 100;
        int alpha = 45 + (55 * fx + 50) / 100;
        gfx_round_blend_rect(x + inset, y + inset, w - 2 * inset, h - 2 * inset,
                             8, C_HOVER_M, alpha);
    }
    int isz = (h >= 120) ? 40 : 32;
    int iy = (h < 70) ? y + 4 : (h >= 120 ? y + 16 : y + 10);
    gfx_blit_icon((int)icon, isz, x + (w - isz) / 2, iy);
    /* A longer name is cut with three dots in the tile, centred, so it cannot
     * reach the tile beside it. */
    int ly = y + h - 22;
    int lw = gfx_text_ui_width(label);
    if (lw <= w - 8)
        gfx_text_ui(x + (w - lw) / 2, ly, label, C_INK_M);
    else
        gfx_text_ui_ellipsis(x + 4, ly, label, w - 8, C_INK_M);
}

void startmenu_draw(int W, int H, int slide)
{
    int top = startmenu_top(W, H);
    int left = menu_left(W) - slide;
    int h = startmenu_height(W, H);
    int mx = mouse_x(), my = mouse_y();

    /* Real acrylic, Windows 11 style: blur what is behind the panel twice, a
     * soft rounded shadow underneath, then a rounded translucent tint so the
     * wallpaper still colours the glass. High contrast stays opaque. */
    gfx_blur_rect(left, top, MENU_W, h);
    
    if (gfx_contrast_on()) {
        gfx_round_rect(left, top, MENU_W, h, 12, C_PANEL_M);
    } else {
        gfx_shadow_round(left, top, MENU_W, h, 12, 28, 10, 150);
        gfx_round_rect(left, top, MENU_W, h, 12, C_BORDER_M);
        gfx_round_blend_rect(left + 1, top + 1, MENU_W - 2, h - 2, 11,
                             C_PANEL_M, desktop_theme() ? 224 : 210);
    }

    /* Search field: a 32 px pill at the top with the magnifier on the left and
     * the Enter hint on the right. */
    gfx_round_rect(left + 16, top + 10, MENU_W - 32, 32, 16, C_BORDER_M);
    gfx_round_rect(left + 17, top + 11, MENU_W - 34, 30, 15, C_WHITE_M);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_SEARCH, 16), 16, left + 28, top + 18);
    if (query_len > 0) {
        gfx_text_ui(left + 52, top + 18, query, C_INK_M);
        gfx_fill(left + 52 + gfx_text_ui_width(query), top + 17, 1, 15, C_INK_M);
    } else {
        gfx_text_ui(left + 52, top + 18, tr("search"), C_MUTED_M);
    }
    gfx_text_ui(left + MENU_W - 54, top + 18, tr("enter"), C_MUTED_M);

    if (query_len > 0) {
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_LEFT, 16), 16,
                           left + 18, top + MENU_HEADER + 7, C_INK_M);
        gfx_text_ui(left + 34, top + MENU_HEADER + 10, tr("search_heading"), C_INK_M);
        gfx_text_ui(left + MENU_W - 20 - gfx_text_ui_width(tr("results")),
                    top + MENU_HEADER + 10, tr("results"), C_MUTED_M);

        struct srch_layout L;
        srch_layout_build(&L);
        static const char *const gkeys[4] = {
            "recent", "applications", "files", "settings"
        };
        int colw = (MENU_W - 20 - 4) / 2;
        int base = 0;
        for (int gi = 0; gi < L.n; gi++) {
            struct srch_group *g = &L.g[gi];
            int gy = top + MENU_HEADER + 34 + g->y;
            char hdr[40];
            int hi = 0;
            const char *gl = tr(gkeys[g->kind]);
            while (gl[hi] && hi < 30) { hdr[hi] = gl[hi]; hi++; }
            hdr[hi] = '\0';
            gfx_text_ui_bold(left + 12, gy, hdr, C_MUTED_M);
            for (int i = 0; i < g->count; i++) {
                int col = i / g->rows, row = i % g->rows;
                int rx = left + 10 + col * (colw + 4);
                int ry = gy + SRCH_HDR_H + row * SRCH_ROW_H;
                int hot = mx >= rx && mx < rx + colw &&
                          my >= ry && my < ry + SRCH_ROW_H;
                if (hot)
                    gfx_round_rect(rx, ry, colw, SRCH_ROW_H - 1, 3, C_HOVER_M);
                if (base + i == result_sel)
                    gfx_frame(rx, ry, colw, SRCH_ROW_H - 1, C_ACCENT_M);
                char labelbuf[MENU_NAME_MAX + 8];
                const char *label = "";
                enum wc_icon ic = WC_ICON_FILE_GENERIC;
                if (g->kind == 0) {
                    int ri = recent_app_match_at(i);
                    if (ri >= 0) {
                        ic = program_icon(recent_apps[ri]);
                        label = display_name(recent_apps[ri], labelbuf, (int)sizeof labelbuf);
                    }
                } else if (g->kind == 1) {
                    int which = match_at(i);
                    if (which >= 0) {
                        const char *an = matched_app(which);
                        ic = program_icon(an);
                        label = display_name(an, labelbuf, (int)sizeof labelbuf);
                    }
                } else if (g->kind == 2) {
                    if (i >= 0 && i < start_file_n) {
                        int k = 0;
                        const char *src = start_files[i];
                        while (src[k] && k < MENU_NAME_MAX + 5) { labelbuf[k] = src[k]; k++; }
                        labelbuf[k] = '\0';
                        label = labelbuf;
                        ic = WC_ICON_FILE_GENERIC;
                    }
                } else {
                    int si = settings_match_at(i);
                    if (si >= 0) {
                        label = tr(start_settings_label[si]);
                        ic = WC_ICON_SETTINGS;
                    }
                }
                gfx_blit_icon((int)ic, 14, rx + 3, ry + 1);
                gfx_text_ui_ellipsis(rx + 21, ry + 2, label, colw - 26, C_INK_M);
            }
            base += g->count;
        }
        if (L.n == 0)
            gfx_text_ui(left + 24, top + MENU_HEADER + 56,
                        tr("no_results"), C_MUTED_M);

        int sy = top + MENU_HEADER + 34 + srch_content_height() + 8;
        gfx_fill(left + 10, sy - 4, MENU_W - 20, 1, C_BORDER_M);
        if (mx >= left + 6 && mx < left + MENU_W - 6 && my >= sy && my < sy + 34)
            gfx_round_rect(left + 6, sy, MENU_W - 12, 34, 4, C_HOVER_M);
        gfx_text_ui(left + 18, sy + 10, tr("show_desktop"), C_INK_M);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_DESKTOP, 16), 16,
                      left + MENU_W - 32, sy + 9);
    } else if (view_all) {
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_LEFT, 16), 16,
                           left + 18, top + MENU_HEADER + 7, C_INK_M);
        gfx_text_ui(left + 34, top + MENU_HEADER + 10, tr("back"), C_INK_M);
        gfx_text_ui(left + MENU_W - 20 - gfx_text_ui_width(tr("applications")),
                    top + MENU_HEADER + 10, tr("applications"), C_MUTED_M);

        int rows = count_matches();
        int app_rows = rows;
        int cols = 3;
        int per = (rows + cols - 1) / cols;
        if (per < 1) per = 1;
        int colw = (MENU_W - 20 - 4 * (cols - 1)) / cols;
        for (int i = 0; i < rows; i++) {
            int col = i / per, row = i % per;
            int rx = left + 10 + col * (colw + 4);
            int ry = top + MENU_HEADER + 34 + row * MENU_ITEM_H;
            int hot = mx >= rx && mx < rx + colw &&
                      my >= ry && my < ry + MENU_ITEM_H;
            if (hot)
                gfx_round_rect(rx, ry, colw, MENU_ITEM_H - 1, 4, C_HOVER_M);
            if (i == result_sel)
                gfx_frame(rx, ry, colw, MENU_ITEM_H - 1, C_ACCENT_M);
            int which = i < app_rows ? match_at(i) : -1;
            char labelbuf[MENU_NAME_MAX];
            const char *label = "";
            if (which >= 0)
                label = display_name(menu_names[which], labelbuf, MENU_NAME_MAX);
            else
                labelbuf[0] = '\0';
            gfx_blit_argb(wc_icon_pixels(which >= 0
                                         ? program_icon(menu_names[which])
                                         : WC_ICON_FILE_GENERIC, 16),
                          16, rx + 4, ry + 5);
            gfx_text_ui_ellipsis(rx + 28, ry + 6, label, colw - 36, C_INK_M);
        }
        if (rows == 0)
            gfx_text_ui(left + 24, top + MENU_HEADER + 56,
                        tr("no_results"), C_MUTED_M);

        int sy = top + MENU_HEADER + 34 + per * MENU_ITEM_H + 8;
        gfx_fill(left + 10, sy - 4, MENU_W - 20, 1, C_BORDER_M);
        if (mx >= left + 6 && mx < left + MENU_W - 6 && my >= sy && my < sy + 34)
            gfx_round_rect(left + 6, sy, MENU_W - 12, 34, 4, C_HOVER_M);
        gfx_text_ui(left + 18, sy + 10, tr("show_desktop"), C_INK_M);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_DESKTOP, 16), 16,
                      left + MENU_W - 32, sy + 9);
    } else {
        gfx_text_ui_bold(left + 20, top + MENU_HEADER + 4, tr("pinned"), C_INK_M);
        /* Lot 28: recent applications at the top of the Start menu, on the
         * pinned title line, clickable and persisted across reboots. */
        if (recent_app_count > 0) {
            gfx_text_ui(left + 94, top + MENU_HEADER + 4, tr("recent"), C_MUTED_M);
            int rx = left + 140;
            for (int i = 0; i < recent_app_count; i++) {
                if (settings_app_is_uninstalled(recent_apps[i])) continue;
                char label[MENU_NAME_MAX + 8];
                const char *lab = display_name(recent_apps[i], label, (int)sizeof label);
                int w = gfx_text_ui_width(lab) + 18;
                if (w < 44) w = 44;
                if (rx + w > left + MENU_W - 12) break;
                int ry = top + MENU_HEADER + 2;
                int hot = mx >= rx && mx < rx + w && my >= ry && my < ry + 22;
                gfx_round_rect(rx, ry, w, 22, 11, hot ? C_HOVER_M : C_WHITE_M);
                gfx_round_rect(rx, ry, w, 22, 11, C_BORDER_M);
                gfx_text_ui_ellipsis(rx + 9, ry + 6, lab, w - 14, C_INK_M);
                rx += w + 6;
            }
        }
        layout_pins(left, top);
        for (int g = 0; g < GRP_MAX; g++) {
            if (grp_header_y[g] < 0 || !grp_name[g][0]) continue;
            gfx_text_ui_bold(left + 26, grp_header_y[g] + 1, grp_name[g], C_MUTED_M);
        }
        for (int t = 0; t < tile_n; t++) {
            int k = tile_kind[t], idx = tile_idx[t];
            int tx = tile_tx[t], ty = tile_ty[t], tw = tile_tw[t], th = tile_th[t];
            int hot = mx >= tx && mx < tx + tw &&
                      my >= ty && my < ty + th;
            char label[MENU_NAME_MAX];
            const char *plab;
            enum wc_icon picon;
            if (k == 0) {
                plab = tr(pins[idx].label);
                picon = pins[idx].icon;
            } else {
                plab = display_name(extra_pins[idx], label, MENU_NAME_MAX);
                picon = program_icon(extra_pins[idx]);
            }
            int fx = 100;
            if (hot) {
                if (fx_hover_tile != t) {
                    fx_hover_tile = t;
                    fx_hover_since = timer_ticks();
                }
                if (ui_anim) {
                    uint64_t dt = timer_ticks() - fx_hover_since;
                    fx = dt >= 10 ? 100 : (int)(dt * 100 / 10);
                }
                if (fx_hover_logged != t) {
                    fx_hover_logged = t;
                    serial_write("wm: startmenu hover ");
                    serial_write_dec((uint64_t)t);
                    serial_write(" ");
                    serial_write(plab);
                    serial_write("\n");
                }
            } else {
                if (fx_hover_tile == t) fx_hover_tile = -1;
                if (fx_hover_logged == t) {
                    fx_hover_logged = -1;
                    serial_write("wm: startmenu hover none\n");
                }
            }
            draw_tile(tx, ty, tw, th, hot, plab, picon, fx);
            /* Pinned Windows 11 tiles carry no shortcut badge: the old blue
             * square in every corner read as a stray artefact, not as a glyph. */
        }

        int ry = top + MENU_HEADER + 26 + grid_h + 28;
        gfx_text_ui_bold(left + 20, ry - 20, tr("recommended"), C_INK_M);
        static const char *const reckeys[] = { "documents", "downloads", "recycle_bin" };
        static const enum wc_icon ric[] = { WC_ICON_DOCUMENTS, WC_ICON_DOWNLOAD, WC_ICON_TRASH };
        for (int i = 0; i < 3; i++) {
            int rry = ry + i * 32;
            int hot = mx >= left + 12 && mx < left + MENU_W - 12 &&
                      my >= rry && my < rry + 30;
            if (hot)
                gfx_round_rect(left + 10, rry, MENU_W - 20, 30, 4, C_HOVER_M);
            gfx_blit_argb(wc_icon_pixels(ric[i], 24), 24, left + 18, rry + 3);
            gfx_text_ui(left + 54, rry + 8, tr(reckeys[i]), C_INK_M);
        }

        int fqy = freq_y(top);
        gfx_text_ui_bold(left + 20, fqy, tr("most_used"), C_INK_M);
        if (freq_n == 0) {
            gfx_text_ui(left + 20, fqy + 24, tr("launch_apps_hint"), C_MUTED_M);
        } else {
            int order[FREQ_MAX];
            int shown = freq_order(order);
            int colw = (MENU_W - 24 - 8) / 2;
            for (int fi = 0; fi < shown; fi++) {
                int col = fi % 2, row = fi / 2;
                int rx = left + 12 + col * (colw + 8);
                int ry2 = fqy + 22 + row * 24;
                int hot = mx >= rx && mx < rx + colw && my >= ry2 && my < ry2 + 22;
                if (hot)
                    gfx_round_rect(rx, ry2, colw, 22, 4, C_HOVER_M);
                const char *fn = freq_names[order[fi]];
                gfx_blit_argb(wc_icon_pixels(program_icon(fn), 16), 16, rx + 6, ry2 + 3);
                char label[MENU_NAME_MAX + 8];
                const char *flab = display_name(fn, label, (int)sizeof label);
                gfx_text_ui_ellipsis(rx + 28, ry2 + 5, flab, colw - 64, C_INK_M);
                char cnt[12]; int ci = 0; int v = freq_counts[order[fi]];
                char rev[12]; int ri = 0;
                if (v == 0) rev[ri++] = '0';
                while (v > 0) { rev[ri++] = (char)('0' + v % 10); v /= 10; }
                while (ri > 0) cnt[ci++] = rev[--ri];
                cnt[ci] = '\0';
                gfx_text_ui(rx + colw - 8 - gfx_text_ui_width(cnt), ry2 + 5, cnt, C_MUTED_M);
            }
        }

        int by = all_btn_y(top);
        int hot = mx >= left + 8 && mx < left + MENU_W - 8 &&
                  my >= by && my < by + 34;
        if (hot)
            gfx_round_rect(left + 8, by, MENU_W - 16, 34, 4, C_HOVER_M);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_EXPLORER, 16), 16, left + 18, by + 9);
        gfx_text_ui(left + 42, by + 10, tr("all_apps"), C_INK_M);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_RIGHT, 16), 16,
                           left + MENU_W - 34, by + 9, C_MUTED_M);
    }

    /* Footer: user, show desktop, power. Windows puts the power button where
     * the eye expects it, at the bottom right of the panel. */
    int fy = top + h - MENU_FOOTER;
    gfx_fill(left + 10, fy, MENU_W - 20, 1, C_BORDER_M);
    {
        const char *pp = settings_account_photo();
        int drew = 0;
        if (pp && pp[0]) {
            int iw = 0, ih = 0;
            const uint8_t *src = photowin_decode_file(pp, &iw, &ih);
            if (src && iw > 0 && ih > 0) {
                for (int row = 0; row < 30; row++) {
                    for (int col = 0; col < 30; col++) {
                        int px = col * iw / 30, py = row * ih / 30;
                        if (px >= iw) px = iw - 1;
                        if (py >= ih) py = ih - 1;
                        const uint8_t *q = src + (py * iw + px) * 3;
                        gfx_pixel(left + 16 + col, fy + 8 + row, gfx_rgb(q[0], q[1], q[2]));
                    }
                }
                gfx_frame(left + 16, fy + 8, 30, 30, C_BORDER_M);
                drew = 1;
            }
        }
        if (!drew) {
            gfx_round_rect(left + 16, fy + 8, 30, 30, 15, gfx_rgb(0xE8, 0xF1, 0xFB));
            gfx_blit_argb(wc_icon_pixels(WC_ICON_USER, 16), 16, left + 23, fy + 15);
        }
    }
    gfx_text_ui_ellipsis(left + 54, fy + 9, settings_display_name(), MENU_W - 330, C_INK_M);
    gfx_text_ui(left + 54, fy + 25, settings_account_type() ? tr("standard_user") : tr("administrateur"),
                C_MUTED_M);

    int show_hot = mx >= left + MENU_W - 234 && mx < left + MENU_W - 64 &&
                   my >= fy + 7 && my < fy + 41;
    if (show_hot)
        gfx_round_rect(left + MENU_W - 238, fy + 7, 178, 34, 4, C_HOVER_M);
    gfx_text_ui(left + MENU_W - 224, fy + 17, tr("show_desktop"), C_INK_M);

    int pw_hot = mx >= left + MENU_W - 56 && my >= fy + 7;
    if (pw_hot)
        gfx_round_rect(left + MENU_W - 58, fy + 7, 42, 34, 4, C_HOVER_M);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_POWER, 16), 16,
                       left + MENU_W - 46, fy + 14, C_INK_M);

    if (grp_rename_open) {
        int dw = 300, dh = 104;
        int dx = left + (MENU_W - dw) / 2, dy = top + (h - dh) / 2;
        gfx_shadow_round(dx, dy, dw, dh, 8, 20, 7, 150);
        gfx_round_rect(dx, dy, dw, dh, 8, C_BORDER_M);
        gfx_round_rect(dx + 1, dy + 1, dw - 2, dh - 2, 7, C_WHITE_M);
        gfx_text_ui_bold(dx + 14, dy + 12, tr("group_rename"), C_INK_M);
        gfx_round_rect(dx + 14, dy + 42, dw - 28, 30, 4, C_HOVER_M);
        gfx_frame(dx + 14, dy + 42, dw - 28, 30, C_ACCENT_M);
        gfx_text_ui(dx + 22, dy + 50, grp_rename_buf, C_INK_M);
        gfx_text_ui(dx + 14, dy + 80, tr("group_rename_hint"), C_MUTED_M);
    }

    /* Right-click context menu: rounded acrylic card with a soft shadow, a
     * separator above the last row and a hover highlight that follows the
     * pointer row by row. */
    if (ctx_open) {
        int ch = ctx_height_m();
        int cx = ctx_x, cy = ctx_y;
        gfx_shadow_round(cx, cy, CTX_W_M, ch, 8, 22, 7, 150);
        gfx_round_rect(cx, cy, CTX_W_M, ch, 8, C_BORDER_M);
        if (gfx_contrast_on())
            gfx_round_rect(cx + 1, cy + 1, CTX_W_M - 2, ch - 2, 7, C_WHITE_M);
        else {
            gfx_blur_rect(cx + 1, cy + 1, CTX_W_M - 2, ch - 2);
            gfx_round_blend_rect(cx + 1, cy + 1, CTX_W_M - 2, ch - 2, 7,
                                 C_WHITE_M, desktop_theme() ? 236 : 242);
        }
        int y = cy + 4;
#define CTX_HOVER_ROW() do { \
            if (my >= y && my < y + 24 && mx >= cx + 4 && mx < cx + CTX_W_M - 4) \
                gfx_round_rect(cx + 4, y, CTX_W_M - 8, 23, 5, C_HOVER_M); \
        } while (0)
        CTX_HOVER_ROW();
        gfx_text_ui(cx + 14, y + 6, tr("open"), C_INK_M);
        y += 24;
        if (ctx_show_pin()) {
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, ctx_pinned ? tr("unpin") : tr("pin"), C_INK_M);
            y += 24;
        }
        if (ctx_show_tb()) {
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, ctx_tb_pinned ? tr("unpin_taskbar") : tr("pin_taskbar"), C_INK_M);
            y += 24;
        }
        if (ctx_is_extra()) {
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("move_up"), C_INK_M);
            y += 24;
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("move_down"), C_INK_M);
            y += 24;
        }
        if (ctx_is_tile) {
            static const char *const szk[] = { "size_small", "size_medium", "size_large" };
            for (int sz = 0; sz < 3; sz++) {
                CTX_HOVER_ROW();
                gfx_text_ui(cx + 14, y + 6, tr(szk[sz]), C_INK_M);
                y += 24;
            }
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("group_next"), C_INK_M);
            y += 24;
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("group_remove"), C_INK_M);
            y += 24;
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("group_rename"), C_INK_M);
            y += 24;
        }
        if (ctx_show_uninstall()) {
            CTX_HOVER_ROW();
            gfx_text_ui(cx + 14, y + 6, tr("desinstaller"), C_INK_M);
            y += 24;
        }
#undef CTX_HOVER_ROW
        gfx_fill(cx + 10, y + 2, CTX_W_M - 20, 1, C_BORDER_M);
        y += 8;
        if (my >= y && my < y + 24 && mx >= cx + 4 && mx < cx + CTX_W_M - 4)
            gfx_round_rect(cx + 4, y, CTX_W_M - 8, 23, 5, C_HOVER_M);
        gfx_text_ui(cx + 14, y + 6, tr("open_location"), C_INK_M);
    }
}
