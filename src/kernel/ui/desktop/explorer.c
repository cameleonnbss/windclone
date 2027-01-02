/* WindClone — Explorateur de fichiers. See explorer.h.
 *
 * The store is flat: a directory is a name other names use as a prefix. That
 * is enough for the gestures a person actually makes here - create a folder,
 * copy a file into it, rename it, delete it - and it keeps the VFS honest.
 * Archive files are read-only; every refusal says so instead of pretending.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "explorer.h"
#include "win11.h"
#include "explorer_nat.h"
#include "explorer_filter.h"
#include "explorer_detail.h"
#include "settings.h"
#include "disk.h"
#include "fat.h"
#include "gfx.h"
#include "icons.h"
#include "log.h"
#include "mouse.h"
#include "serial.h"
#include "shell.h"
#include "win32.h"
#include "string.h"
#include "timer.h"
#include "rtc.h"
#include "vfs.h"
#include "state.h"
#include "vfs.h"
#include "desktop.h"
#include "net.h"
#include "i18n.h"
#include "keyboard.h"
#include "fileclip.h"
#include "photowin.h"
#include "ziptools.h"
#include "printpreview.h"

/* Explorer's own copy of the shell palette. They are the same colours the
 * window manager uses; keeping them local means this module does not need the
 * desktop's private header to draw a list. */
#define C_INK_CHROME w11_ink()
#define C_MUTED_CHROME w11_muted()
#define C_BORDER_CHROME w11_border()
#define C_WHITE_CHROME w11_card()
#define C_BLACK_CHROME  gfx_rgb(0x00, 0x00, 0x00)
#define C_ACCENT_CHROME w11_accent()
#define C_SIDE_CHROME w11_side()
#define C_HOVER_CHROME w11_hover()
#define C_ACTIVE_CHROME w11_accent_soft()
#define C_SEL_CHROME w11_accent_soft()
#define C_PANEL_CHROME w11_layer()
#define C_BTN_CHROME w11_control()
#define C_CARD_CHROME w11_card()

#define EX_ROW_H   26
#define EX_MAX     256
#define EX_W_MIN   560

#define EX_SIDE_W  184
#define EX_CMD_H   68
#define EX_ADDR_H  32
#define EX_STATUS  26

struct ex_row {
    char     name[52];
    char     full[96];
    char     orig[128];
    unsigned size;
    uint64_t mtime;
    int      dir;
    int      hidden;
};

static char ex_path[96] = "docs";
static char ex_net_url[128] = "";
static int  ex_net_fetching = 0;
static int  ex_net_done = 0;
static int  ex_net_open_pending = 0;
static int  ex_sel;             /* row index, -1 none */
static int  ex_sel_anchor = -1; /* first selected row for shift-range */
static int  ex_selected[EX_MAX]; /* multi-selection mask */
static int  ex_sort_asc = 1;    /* 1 ascending, 0 descending */
static int  ex_sort_col = 0;    /* 0 name, 1 date, 2 type, 3 size */
static int  ex_view = 0;        /* 0 details, 1 large icons, 2 list, 3 tiles */
static int  ex_show_ext = 1;    /* show file extensions in labels */
static int  ex_show_hidden = 0; /* show dotfiles and hidden entries */
static int  ex_preview_on = 0;   /* preview pane toggled from the ribbon */
static int  ex_rib_sort_open = 0; /* menu Trier par du ruban Accueil */
static int  ex_rib_view_open = 0; /* menu Affichage du ruban Accueil */
static int  ex_rib_tab = 0;       /* 0 Accueil, 1 Partage */
static int  ex_rib_send_open = 0; /* sous-menu Envoyer vers du ruban Partage */
static int  ex_details_opts = 0;  /* options du volet de details */
static int  ex_details_rows = 1;  /* 0 compacte, 1 normale, 2 grande */
static int  ex_preview_read = 1;  /* apercu lisible (retour a la ligne) */
static int ex_preview_w(int w) { return (ex_preview_on && w >= 700) ? 220 : 0; }
static void ex_details_set(int on);
static int  ex_tab_count = 1;
static int  ex_tab_active = 0;
static char ex_tab_path[4][128];
static char ex_filter[64];
static int  ex_filter_len = 0;
static int  ex_search_active = 0;   /* resultats de recherche affiches */
static char ex_search_root[96];     /* dossier courant au lancement */
/* Filtres par type de la recherche : *.*, *.txt, *.png, *.jpg, *.bmp, *.exe
 * et Dossiers seulement. Jetons stables pour les scenarios. */
static int  ex_ftype = 0;
static int  ex_fdate = 0;
static int  ex_fsize = 0;
static const char *const ex_ft_labels[7] = {
    "*.*", "*.txt", "*.png", "*.jpg", "*.bmp", "*.exe", "Dossiers seulement"
};
static const int ex_ft_widths[7] = { 44, 56, 56, 56, 56, 56, 150 };
static const int ex_ft_gap = 6;

static const char *ex_ftype_token(void) {
    static const char *const t[7] = { "all", "txt", "png", "jpg", "bmp", "exe", "dirs" };
    return t[ex_ftype < 0 || ex_ftype > 6 ? 0 : ex_ftype];
}
static const char *ex_fdate_token(void) {
    static const char *const t[4] = { "all", "today", "7d", "30d" };
    return t[ex_fdate < 0 || ex_fdate > 3 ? 0 : ex_fdate];
}
static const char *ex_fsize_token(void) {
    static const char *const t[4] = { "all", "small", "medium", "large" };
    return t[ex_fsize < 0 || ex_fsize > 3 ? 0 : ex_fsize];
}
static int ex_filters_active(void) {
    return ex_filter_len > 0 || ex_ftype != 0 || ex_fdate != 0 || ex_fsize != 0;
}
static void ex_filters_reset(void) {
    ex_filter[0] = '\0'; ex_filter_len = 0;
    ex_ftype = 0; ex_fdate = 0; ex_fsize = 0;
    ex_search_active = 0; ex_search_root[0] = '\0';
}
/* Column lookup in the C++ detail-view model (explorer_detail.cpp). */
static const struct ex_detail_col *ex_detail_col_key(
    const struct ex_detail_col *cols, int n, int key)
{
    for (int i = 0; i < n; i++)
        if (cols[i].key == key)
            return &cols[i];
    return cols;
}

static int  ex_page;
static uint64_t ex_click_tick;
static int  ex_click_row = -1;
static int  ex_count;
static int ex_has_selection(void) {
    if (ex_sel >= 0 && ex_sel < ex_count) return 1;
    for (int i = 0; i < ex_count; i++) if (ex_selected[i]) return 1;
    return 0;
}
static struct ex_row ex_rows[EX_MAX];
static char ex_status[72] = "Prêt";
static int ex_status_sticky;      /* error message kept over the selection summary */

/* Right-click context menu. */
static int  ex_ctx;
static int  ex_ctx_x, ex_ctx_y;
static int  ex_ctx_idx = -1;
static int  ex_ctx_sel = -1;      /* ligne selectionnee au clavier */
static int  ex_ctx_sub_sel = -1;  /* ligne du sous-menu au clavier */
static int  ex_ctx_kbd;           /* 1 quand la selection vient du clavier */
static int  ex_addr_ctx;
static int  ex_addr_ctx_x, ex_addr_ctx_y;
static int  ex_ctx_view;     /* Affichage submenu is open */
static int  ex_ctx_sort;     /* Trier par submenu is open */
static const char *ex_ctx_root_label(int row)
{
    switch (row) {
    case 0: return tr("exp_ctx_new");
    case 1: return tr("exp_ctx_paste");
    case 2: return tr("exp_ctx_refresh");
    case 3: return tr("Trier par");
    case 4: return tr("exp_ctx_view");
    default: return tr("exp_ctx_properties");
    }
}

static const char *ex_ctx_sort_label(int row)
{
    switch (row) {
    case 0: return tr("ctx_sort_name");
    case 1: return tr("ctx_sort_date");
    case 2: return tr("ctx_sort_size");
    default: return tr("ctx_sort_type");
    }
}

static const char *ex_ctx_file_label(int row)
{
    switch (row) {
    case 0: return tr("exp_ctx_open");
    case 1: return tr("exp_ctx_open_with");
    case 2: return tr("exp_ctx_copy");
    case 3: return tr("exp_ctx_cut");
    case 4: return tr("exp_ctx_copy_path");
    case 5: return tr("exp_ctx_rename");
    case 6: return tr("exp_ctx_delete");
    case 7: return tr("exp_ctx_properties");
    case 8: return tr("exp_ctx_paste");
    case 9: return tr("exp_ctx_new_folder");
    case 10: return tr("exp_ctx_new_text");
    case 11: return tr("exp_ctx_send_to");
    case 12: return tr("exp_ctx_pin_taskbar");
    case 13: return tr("exp_ctx_pin_quick");
    case 14: return tr("exp_ctx_refresh");
    case 15: return tr("exp_ctx_view");
    case 16: return tr("exp_ctx_open_terminal");
    default: return tr("exp_ctx_open_cmd");
    }
}

static const char *ex_ctx_view_label(int row)
{
    switch (row) {
    case 0: return tr("exp_ctx_view_details");
    case 1: return tr("Détails");
    case 2: return tr("Grandes icônes");
    case 3: return tr("exp_ctx_view_list");
    case 4: return tr("exp_ctx_view_ext");
    case 5: return tr("exp_ctx_view_hidden");
    default: return tr("exp_ctx_view_tiles");
    }
}

static const char *ex_ctx_send_label(int row)
{
    switch (row) {
    case 0: return tr("exp_ctx_send_desktop");
    case 1: return tr("exp_ctx_send_documents");
    default: return tr("exp_ctx_send_pictures");
    }
}

static int  ex_ctx_new;      /* Nouveau submenu is open */
static int  ex_ctx_send;     /* Envoyer vers submenu is open */
static int  ex_inline;       /* new item name is edited in place */
static int  ex_inline_fresh;
static char ex_inline_buf[52];
static int  ex_inline_len;
static char ex_inline_orig[52];
static char ex_inline_full[128];
static int  ex_inline_is_dir;

/* Dialogue de conflit ZIP : remplacement, conservation ou annulation. */
static int  ex_zip_dlg;      /* 0 aucun, 1 compression, 2 extraction */
static int  ex_zip_mode;
static char ex_zip_src[128];
static char ex_zip_dst[128];
static char ex_zip_conflict_path[192];

/* Address bar: editable, with Windows-style paths (C:\...). */
static int  ex_addr_edit;
static int  ex_search_edit;
static char ex_addr[128];
static int  ex_addr_len;
static int  ex_addr_fresh;   /* the current path is selected: typing replaces it */
static int  ex_recent_open = 0;

/* Navigation history for back/forward. */
static char ex_hist[16][96];
static int  ex_hist_n;
static int  ex_hist_i = -1;
/* Per-tab Back/Forward history. ex_hist above is the active tab's view. */
static char ex_tab_hist[4][16][96];
static int  ex_tab_hist_n[4];
static int  ex_tab_hist_i[4];
/* Tabs and their histories saved in /explorer.ini for each Explorer window. */
struct ex_saved_tabset {
    int valid;
    int count, active;
    char path[4][128];
    char hist[4][16][96];
    int hist_n[4], hist_i[4];
};
static struct ex_saved_tabset ex_saved_tabs[2];
static int ex_saved_tabs_loaded = 0;
static int ex_live[2];
static int ex_saved_tabs_parse_file(void);
static int ex_saved_tabs_apply(int inst);
/* Lot 30: tab drag reorder, middle-click close and last-closed reopen. */
static int  ex_tab_drag_from = -1, ex_tab_drag_x0, ex_tab_drag_active, ex_tab_drag_target = -1;
static int  ex_tab_drop_hot = -1;
static int  ex_last_closed_valid;
static char ex_last_closed_path[128];
static char ex_last_closed_hist[16][96];
static int  ex_last_closed_hist_n, ex_last_closed_hist_i;
static char ex_tab_swap_path[128];
static char ex_tab_swap_hist[16][96];
static int  ex_tab_swap_hist_n, ex_tab_swap_hist_i;

/* Clickable breadcrumb segments: screen x, width, flat path. */
static int  ex_crumb_n;
static int  ex_crumb_x[16];
static int  ex_crumb_w[16];
static char ex_crumb_path[16][96];

/* Drag and drop. A press on a row arms a drag; six pixels of motion make it
 * live; the release decides where it lands. */
static int  ex_drag_armed, ex_dragging;
static int  ex_drag_dx, ex_drag_dy;
static char ex_drag_src[96];

/* Favorites (pinned folders), kept per account in the tmpfs and persisted
 * like settings. The list is lazy-loaded when the account changes. */
static char ex_favs[16][96];
static int  ex_fav_n = 0;
/* Recent and pinned folders shown in the Quick access section, persisted in
 * /explorer.ini as q|path lines. */
static char ex_quick[8][96];
static int  ex_quick_n = 0;
static char ex_fav_account[32] = "";
static int  ex_favs_loaded = 0;

/* Geometry the frame last used, for a release that arrives outside a click. */
static int  ex_win_x, ex_win_y, ex_win_w, ex_win_h;
static int  ex_list_y, ex_vis;

#define EX_TRASH_X 28
#define EX_TRASH_Y 268
#define EX_OUTLINE_W 52
#define EX_OUTLINE_H 74

/* Properties modal: the facts about one item, read from the VFS row. */
static int  ex_props;
static char ex_props_name[52];
static char ex_props_path[96];
static char ex_props_parent[96];
static unsigned ex_props_size;
static int  ex_props_dir;
static int  ex_props_writable;
static int  ex_props_readonly;
static int  ex_props_hidden;
static int  ex_props_items;
static unsigned ex_props_total;
static char ex_props_date[16];
static char ex_props_cdate[16];
static char ex_props_type[40];
static char ex_props_attr[48];
static int  ex_props_tab;   /* 0 general, 1 details, 2 security */
static unsigned long long ex_props_disk;
static int  ex_props_files;
static int  ex_props_subdirs;
static char ex_props_mime[48];
static int  ex_props_img_w, ex_props_img_h;

/* The name dialog. One field, two verbs, and the keyboard while it is up. */
static int  ex_dlg;             /* 0 none, 1 new folder, 2 rename */
static int  ex_batch_rename;    /* >1: rename dialog applies to all selected rows */
static char ex_rename_ext[24];  /* extension conservee au renommage F2 */
static char ex_input[52];
static int  ex_input_len;
static int  ex_input_fresh;   /* the prefilled name is selected: typing replaces it */
static int  ex_dlg_x, ex_dlg_y, ex_dlg_w, ex_dlg_h;

/* Lot 29: two independent Explorer windows. The existing globals above hold
 * the state of the instance currently in use; ex_state snapshots swap it in
 * and out so each window keeps its own folder, tabs, selection and scroll. */
static int ex_cur_inst = 0;
static int ex_close_req[2];
static void ex_request_window_close(void);
static void ex_open_at_do(const char *path);
static void ex_go_parent_do(void);
static void ex_restore_selected_do(void);
static void ex_restore_all_do(void);
static void ex_empty_prompt_do(void);

static int  ex_len(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static void ex_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (i < cap - 1 && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int ex_has_prefix(const char *s, const char *p)
{
    while (*p != '\0') {
        if (*s++ != *p++)
            return 0;
    }
    return 1;
}

static int ex_ends_with(const char *s, const char *suffix)
{
    int n = ex_len(s), m = ex_len(suffix);
    if (m > n)
        return 0;
    for (int i = 0; i < m; i++) {
        char a = s[n - m + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return 0;
    }
    return 1;
}

/* Natural, case-insensitive compare: "f2" sorts before "f10", the way
 * Windows Explorer does. The implementation is the C++ wcex::NaturalOrder
 * component in explorer_nat.cpp (shared with tests/cxx/explorer_nat_test.cpp). */
static int ex_natcmp(const char *a, const char *b)
{
    return ex_natcmp_c(a, b);
}

static const char *ex_type_label(const struct ex_row *r)
{
    if (r->dir)
        return "Dossier de fichiers";
    const char *f = r->full;
    if (ex_ends_with(f, ".exe")) return "Application";
    if (ex_ends_with(f, ".bat")) return "Script Windows";
    if (ex_ends_with(f, ".txt")) return "Document texte";
    if (ex_ends_with(f, ".md")) return "Document Markdown";
    if (ex_ends_with(f, ".csv")) return "Feuille de calcul CSV";
    if (ex_ends_with(f, ".pdf")) return "Document PDF";
    if (ex_ends_with(f, ".bmp") || ex_ends_with(f, ".png") ||
        ex_ends_with(f, ".jpg") || ex_ends_with(f, ".jpeg")) return "Image";
    if (ex_ends_with(f, ".wav") || ex_ends_with(f, ".mp3")) return "Audio";
    if (ex_ends_with(f, ".mp4") || ex_ends_with(f, ".avi")) return "Video";
    if (ex_ends_with(f, ".zip")) return "Archive ZIP";
    return "Fichier";
}


/* DD/MM/YYYY HH:MM, UTC - same calendar conversion as Properties. */
static void ex_fmt_date(uint64_t mt, char *out, int cap)
{
    settings_format_datetime_from_epoch(mt, out, cap);
}

/* Locate a drive-qualified FAT path: returns 1 with volume index + relative
 * path (no leading slash) when the letter names a mounted FAT volume. */
static int ex_fat_locate(const char *path, int *fi, char *rel, int relcap)
{
    char letter; const char *rest;
    if (!path || !volume_is_drive_path(path, &letter, &rest)) return 0;
    if (letter == 'C') return 0;
    int f = fat_by_letter(letter);
    if (f < 0) return 0;
    while (*rest == '/' || *rest == '\\') rest++;
    int n = 0;
    while (rest[n] && n < relcap - 1) { rel[n] = rest[n] == '\\' ? '/' : rest[n]; n++; }
    rel[n] = '\0';
    if (fi) *fi = f;
    return 1;
}

static int ex_ci_prefix(const char *s, const char *p)
{
    while (*p != '\0') {
        char a = *s++, b = *p++;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return 0;
    }
    return 1;
}

/* Windows-style names for the flat store's top-level folders. */
static const struct ex_alias {
    const char *flat;
    const char *win;
} ex_aliases[] = {
    { "docs",      "Utilisateurs/@USER@/Documents" },
    { "tmp",       "Utilisateurs/@USER@/Telechargements" },
    { "Images",    "Utilisateurs/@USER@/Images" },
    { "Musique",   "Utilisateurs/@USER@/Musique" },
    { "Vidéos",    "Utilisateurs/@USER@/Vidéos" },
    { "src",       "Utilisateurs/@USER@/Images" },
    { "bin",       "Program Files" },
    { "etc",       "Windows/System32" },
    { "Corbeille", "$Recycle.Bin" },
};
#define EX_ALIAS_N ((int)(sizeof ex_aliases / sizeof ex_aliases[0]))
/* Left navigation pane, Windows 11 order: Accueil, the Quick access folders,
 * Ce PC and the Recycle Bin. Each entry is a real destination. */
#define EX_NAV_N 9
#define EX_NAV_H 24
static const struct ex_nav_item {
    const char *key;
    const char *label;
    const char *path;
    enum wc_icon icon;
} ex_nav[EX_NAV_N] = {
    { "home",       "Accueil",         "recent",   WC_ICON_CLOCK     },
    { "desktop",    "Bureau",          "Bureau",   WC_ICON_DESKTOP   },
    { "documents",  "Documents",       "docs",     WC_ICON_DOCUMENTS },
    { "downloads",  "Téléchargements", "tmp",      WC_ICON_DOWNLOAD  },
    { "pictures",   "Images",          "Images",   WC_ICON_PICTURES  },
    { "music",      "Musique",         "Musique",  WC_ICON_MUSIC     },
    { "videos",     "Vidéos",          "Vidéos",   WC_ICON_VIDEOS    },
    { "pc",         "Ce PC",           "",         WC_ICON_PC        },
    { "recycle_bin","Corbeille",       "Corbeille",WC_ICON_TRASH     },
};

/* Geometry of the navigation pane. Accueil sits alone at the top; the
 * "Acces rapide" header and every other row start below it. Rows are indexed
 * by position in ex_build_side_rows(), tree children included. */
static int ex_nav_row_y(int y, int i)
{
    return i == 0 ? y + 6 : y + 48 + (i - 1) * EX_NAV_H;
}

static int ex_nav_end_y(int y, int side_n)
{
    return ex_nav_row_y(y, side_n > 0 ? side_n - 1 : 0) + EX_NAV_H - 2;
}

static int ex_is_library(int navidx)
{
    return navidx >= 2 && navidx <= 6;
}

static void ex_lib_ensure(void)
{
    for (int i = 0; i < EX_NAV_N; i++) {
        if (!ex_is_library(i)) continue;
        const char *p = ex_nav[i].path;
        if (p[0] && vfs_isdir(p) != 1)
            (void)vfs_mkdir(p);
    }
}

static int ex_lib_count(const char *path)
{
    if (!path || !path[0]) return 0;
    char prefix[104];
    int pl = 0;
    while (path[pl] && pl < 90) { prefix[pl] = path[pl]; pl++; }
    prefix[pl++] = '/';
    prefix[pl] = '\0';
    int n = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if (de.namelen <= (uint64_t)pl || strncmp(de.name, prefix, (size_t)pl) != 0) continue;
        const char *rest = de.name + pl;
        if (*rest == '\0') continue;
        int nested = 0;
        for (const char *q = rest; *q; q++) if (*q == '/') { nested = 1; break; }
        if (!nested) n++;
    }
    return n;
}

/* Left folder tree: Bureau, Documents, Images and Telechargements expand to
 * show their real subfolders. Rows are generated lazily from the VFS so a
 * folder created in Explorer appears as soon as its parent is expanded. */
#define EX_TREE_MAX 4
#define EX_TREE_CHILD_MAX 16
#define EX_SIDE_MAX 96
static const int ex_tree_nav[EX_TREE_MAX] = { 1, 2, 4, 3 };
static int ex_tree_open[EX_TREE_MAX];
static int ex_tree_focus = -1; /* keyboard focus row in the sidebar tree */
static int ex_list_focus = 0;  /* arrows pilot the file list after a list click */
static int ex_tree_count[EX_TREE_MAX];
static char ex_tree_child[EX_TREE_MAX][EX_TREE_CHILD_MAX][52];

struct ex_side_row {
    char label[52];
    char path[96];
    char full[96];
    int navidx;
    int treeidx;
    int depth;
};

static int ex_tree_slot(int navidx)
{
    for (int i = 0; i < EX_TREE_MAX; i++)
        if (ex_tree_nav[i] == navidx) return i;
    return -1;
}

static void ex_tree_scan(int ti)
{
    if (ti < 0 || ti >= EX_TREE_MAX) return;
    ex_tree_count[ti] = 0;
    const char *base = ex_nav[ex_tree_nav[ti]].path;
    char prefix[104];
    int pl = 0;
    while (base[pl] && pl < 90) { prefix[pl] = base[pl]; pl++; }
    prefix[pl++] = '/';
    prefix[pl] = '\0';
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && ex_tree_count[ti] < EX_TREE_CHILD_MAX; i++) {
        const char *n = de.name;
        while (*n == '/') n++;
        if (strncmp(n, prefix, (size_t)pl) != 0) continue;
        const char *rest = n + pl;
        if (*rest == '\0') continue;
        char comp[52]; int cl = 0;
        while (rest[cl] && rest[cl] != '/' && cl < (int)sizeof comp - 1) { comp[cl] = rest[cl]; cl++; }
        comp[cl] = '\0';
        if (cl == 0) continue;
        char full[96]; int fl = 0;
        while (base[fl] && fl < 80) { full[fl] = base[fl]; fl++; }
        full[fl++] = '/';
        for (int k = 0; k < cl && fl < 95; k++) full[fl++] = comp[k];
        full[fl] = '\0';
        if (vfs_isdir(full) != 1) continue;
        int seen = 0;
        for (int k = 0; k < ex_tree_count[ti]; k++)
            if (strcmp(ex_tree_child[ti][k], comp) == 0) { seen = 1; break; }
        if (seen) continue;
        ex_copy(ex_tree_child[ti][ex_tree_count[ti]], 52, comp);
        ex_tree_count[ti]++;
    }
    for (int i = 0; i < ex_tree_count[ti]; i++)
        for (int j = i + 1; j < ex_tree_count[ti]; j++)
            if (ex_natcmp(ex_tree_child[ti][i], ex_tree_child[ti][j]) > 0) {
                char t[52];
                ex_copy(t, 52, ex_tree_child[ti][i]);
                ex_copy(ex_tree_child[ti][i], 52, ex_tree_child[ti][j]);
                ex_copy(ex_tree_child[ti][j], 52, t);
            }
}

static int ex_build_side_rows(struct ex_side_row *rows, int cap)
{
    int n = 0;
    for (int i = 0; i < EX_NAV_N && n < cap; i++) {
        struct ex_side_row *r = &rows[n++];
        ex_copy(r->label, 52, ex_nav[i].label);
        /* The Recycle Bin folder follows the active language (Corbeille /
         * Recycle Bin), like the rest of the recycle code (tr()). */
        const char *npath = strcmp(ex_nav[i].key, "recycle_bin") == 0
                                ? tr("recycle_bin") : ex_nav[i].path;
        ex_copy(r->path, 96, npath);
        ex_copy(r->full, 96, npath);
        r->navidx = i;
        r->treeidx = ex_tree_slot(i);
        r->depth = 0;
        if (r->treeidx < 0 || !ex_tree_open[r->treeidx]) continue;
        int ti = r->treeidx;
        ex_tree_scan(ti);
        if (ex_tree_count[ti] == 0) {
            if (n < cap) {
                struct ex_side_row *c = &rows[n++];
                ex_copy(c->label, 52, "(vide)");
                c->path[0] = '\0'; c->full[0] = '\0';
                c->navidx = -2; c->treeidx = ti; c->depth = 1;
            }
            continue;
        }
        for (int k = 0; k < ex_tree_count[ti] && n < cap; k++) {
            struct ex_side_row *c = &rows[n++];
            ex_copy(c->label, 52, ex_tree_child[ti][k]);
            ex_copy(c->full, 96, ex_nav[i].path);
            int fl = ex_len(c->full);
            if (fl < 95) c->full[fl++] = '/';
            ex_copy(c->full + fl, 96 - fl, ex_tree_child[ti][k]);
            ex_copy(c->path, 96, c->full);
            c->navidx = -1;
            c->treeidx = ti;
            c->depth = 1;
        }
    }
    return n;
}

static void ex_tree_open_side(const struct ex_side_row *sr);
static int ex_tree_key_body(int ch);
static int ex_ctx_count(void);

static int ex_side_row_count(void)
{
    struct ex_side_row rows[EX_SIDE_MAX];
    return ex_build_side_rows(rows, EX_SIDE_MAX);
}

static void ex_display_path(const char *path, char *out, int cap)
{
    if (strcmp(path, "recent") == 0) {
        ex_copy(out, cap, tr("Fichiers récents"));
        return;
    }
    int o = 0;
    if (path[0] && path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) {
        char dl = path[0];
        if (dl >= 'a' && dl <= 'z') dl = (char)(dl - 32);
        out[o++] = dl; out[o++] = ':'; out[o++] = '\\';
        for (int i = 2; path[i] != '\0' && o < cap - 1; i++) {
            if (path[i] == '/' || path[i] == '\\') {
                if (o > 0 && out[o - 1] != '\\') out[o++] = '\\';
            } else {
                out[o++] = path[i];
            }
        }
        out[o] = '\0';
        return;
    }
    const char *tail = path;
    out[o++] = 'C'; out[o++] = ':'; out[o++] = '\\';
    /* The Recycle Bin folder follows the active language; show it with the
     * Windows spelling whatever the localized folder name is. */
    {
        const char *bin = tr("recycle_bin");
        int bl = ex_len(bin);
        if (bl > 0 && ex_ci_prefix(path, bin) &&
            (path[bl] == '\0' || path[bl] == '/')) {
            const char *w = "$Recycle.Bin";
            while (*w && o < cap - 1) out[o++] = *w++;
            tail = path + bl;
        }
    }
    for (int i = 0; i < EX_ALIAS_N && tail == path; i++) {
        int l = ex_len(ex_aliases[i].flat);
        if (ex_ci_prefix(path, ex_aliases[i].flat) &&
            (path[l] == '\0' || path[l] == '/')) {
            tail = path + l;
            const char *p = ex_aliases[i].win;
            char seg[32];
            while (*p) {
                int sn = 0;
                while (*p && *p != '/' && sn < 31) seg[sn++] = *p++;
                seg[sn] = '\0';
                if (sn > 0) {
                    const char *ts = (strcmp(seg, "@USER@") == 0) ? settings_account_name() : tr(seg);
                    for (int k = 0; ts[k] && o < cap - 1; k++) out[o++] = ts[k];
                    if (o < cap - 1) out[o++] = '\\';
                }
                if (*p == '/') p++;
            }
            if (o > 0 && out[o - 1] == '\\') o--;
            break;
        }
    }
    if (tail != path) {
        while (*tail == '/') tail++;
        if (*tail != '\0' && o < cap - 1) out[o++] = '\\';
    }
    for (; *tail != '\0' && o < cap - 1; tail++)
        out[o++] = (*tail == '/') ? '\\' : *tail;
    out[o] = '\0';
}

/* Turn a typed Windows path into the flat store's spelling. Returns 0, or
 * -WC_ENOENT when the text names nothing this store knows. */
static int ex_parse_path(const char *in, char *out, int cap)
{
    char norm[128];
    int n = 0;
    while (*in == ' ') in++;
    if (((in[0] >= 'A' && in[0] <= 'Z') || (in[0] >= 'a' && in[0] <= 'z')) && in[1] == ':') {
        char dl = in[0];
        if (dl >= 'a' && dl <= 'z') dl = (char)(dl - 32);
        if (dl != 'C') {
            int o = 0;
            out[o++] = dl; out[o++] = ':';
            const char *r = in + 2;
            while (*r == '/' || *r == '\\') r++;
            while (*r != '\0' && o < cap - 2) {
                char c = (*r == '\\') ? '/' : *r;
                if (c == '/' && o >= 3 && out[o - 1] == '/') { r++; continue; }
                if (o == 2) out[o++] = '/';
                out[o++] = c;
                r++;
            }
            while (o > 3 && out[o - 1] == '/') o--;
            out[o] = '\0';
            return 0;
        }
    }
    if ((in[0] == 'C' || in[0] == 'c') && in[1] == ':')
        in += 2;
    while (*in == '\\' || *in == '/') in++;
    for (; *in != '\0' && n < (int)sizeof norm - 1; in++)
        norm[n++] = (*in == '\\') ? '/' : *in;
    norm[n] = '\0';
    if (n == 0) {
        out[0] = '\0';
        return 0;
    }
    /* Windows spells the user profiles folder "Users"; accept it and the
     * familiar English folder names below as aliases of the flat store. */
    if (ex_ci_prefix(norm, "Users/")) {
        char en[128];
        ex_copy(en, (int)sizeof en, "Utilisateurs/");
        ex_copy(en + 13, (int)sizeof en - 13, norm + 6);
        ex_copy(norm, (int)sizeof norm, en);
        n = ex_len(norm);
    }

    for (int i = 0; i < EX_ALIAS_N; i++) {
        /* Build the win name with @USER@ substituted. */
        char win[96]; int wi = 0;
        const char *p = ex_aliases[i].win;
        while (*p && wi < 95) {
            if (strncmp(p, "@USER@", 6) == 0) {
                const char *u = settings_account_name();
                for (int k = 0; u[k] && wi < 95; k++) win[wi++] = u[k];
                p += 6;
            } else {
                win[wi++] = *p++;
            }
        }
        win[wi] = '\0';
        int l = ex_len(win);
        if (ex_ci_prefix(norm, win) &&
            (norm[l] == '\0' || norm[l] == '/')) {
            ex_copy(out, cap, ex_aliases[i].flat);
            ex_copy(out + ex_len(out), cap - ex_len(out) - 1, norm + l);
            return 0;
        }
    }
    /* Recycle Bin: accept its Windows name, its English name and the
     * historic French name, all mapped to the localized store folder. */
    {
        static const char *const binnames[3] = { "Corbeille", "Recycle Bin", "$Recycle.Bin" };
        const char *bin = tr("recycle_bin");
        for (int i = 0; i < 3; i++) {
            int l = ex_len(binnames[i]);
            if (ex_ci_prefix(norm, binnames[i]) &&
                (norm[l] == '\0' || norm[l] == '/')) {
                int o = 0;
                while (bin[o] && o < cap - 1) { out[o] = bin[o]; o++; }
                const char *r = norm + l;
                while (*r && o < cap - 1) out[o++] = *r++;
                out[o] = '\0';
                return 0;
            }
        }
    }
    /* Also accept any user name under Utilisateurs/. */
    if (ex_ci_prefix(norm, "Utilisateurs/") && norm[13] != '\0') {
        /* skip Utilisateurs/<name>/ */
        const char *q = norm + 13;
        while (*q && *q != '/') q++;
        if (*q == '/') q++;
        /* match remainder against known folder names */
        for (int i = 0; i < EX_ALIAS_N; i++) {
            /* extract last path component of the alias win name */
            const char *w = ex_aliases[i].win;
            const char *last = w;
            for (const char *s = w; *s; s++)
                if (*s == '/') last = s + 1;
            if (*last == '\0') continue;
            if (ex_ci_prefix(q, last) && (q[ex_len(last)] == '\0' || q[ex_len(last)] == '/')) {
                ex_copy(out, cap, ex_aliases[i].flat);
                const char *r = q + ex_len(last);
                ex_copy(out + ex_len(out), cap - ex_len(out) - 1, r);
                return 0;
            }
        }
        /* English/familiar spellings for the user's folders. */
        static const struct { const char *name; const char *flat; } alt[] = {
            { "docs", "docs" }, { "Documents", "docs" },
            { "Downloads", "tmp" }, { "Telechargements", "tmp" },
            { "Pictures", "Images" }, { "Images", "Images" },
            { "Musique", "Musique" }, { "Music", "Musique" },
            { "Vidéos", "Vidéos" }, { "Videos", "Vidéos" },
            { "Desktop", "Bureau" }, { "Bureau", "Bureau" },
        };
        for (int i = 0; i < (int)(sizeof alt / sizeof alt[0]); i++) {
            int l = ex_len(alt[i].name);
            if (ex_ci_prefix(q, alt[i].name) && (q[l] == '\0' || q[l] == '/')) {
                ex_copy(out, cap, alt[i].flat);
                ex_copy(out + ex_len(out), cap - ex_len(out) - 1, q + l);
                return 0;
            }
        }
    }
    ex_copy(out, cap, norm);
    return 0;
}

static const char *ex_base(const char *full)
{
    const char *b = full;
    for (const char *p = full; *p != '\0'; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

/* The parent of the current path, or the path itself at a root. */
static const char *ex_tab_name(void)
{
    if (strcmp(ex_path, "recent") == 0) return "RECENT";
    if (ex_has_prefix(ex_path, "bin")) return "BIN";
    if (ex_has_prefix(ex_path, "etc")) return "ETC";
    if (ex_has_prefix(ex_path, "src")) return "SRC";
    if (ex_has_prefix(ex_path, "tmp")) return "TMP";
    return "DOCS";
}

static void ex_status_set(const char *s)
{
    ex_copy(ex_status, (int)sizeof ex_status, s);
    ex_status_sticky = 0;
}

static void ex_status_error(const char *s)
{
    ex_copy(ex_status, (int)sizeof ex_status, s);
    ex_status_sticky = 1;
}

static void ex_join(char *out, int cap, const char *base, const char *name)
{
    int n = 0;
    for (int i = 0; base[i] != '\0' && n < cap - 1; i++)
        out[n++] = base[i];
    if (n > 0 && out[n - 1] != '/' && n < cap - 1)
        out[n++] = '/';
    for (int i = 0; name[i] != '\0' && n < cap - 1; i++)
        out[n++] = name[i];
    out[n] = '\0';
}

/* A name that is not taken yet: "note.txt" -> "note (2).txt". The suffix goes
 * before the extension, which is the name a person expects when they paste a
 * second copy beside the first. */
static void ex_unique(char *out, int cap, const char *base, const char *name)
{
    char tryname[72];
    ex_join(tryname, (int)sizeof tryname, base, name);
    if (!vfs_exists(tryname)) {
        ex_copy(out, cap, tryname);
        return;
    }

    const char *dot = NULL;
    for (const char *p = name; *p != '\0'; p++)
        if (*p == '.')
            dot = p;

    for (int n = 2; n < 100; n++) {
        char stem[52], tail[16];
        int sl = dot ? (int)(dot - name) : ex_len(name);
        int tl = 0;
        if (sl > 40) sl = 40;
        for (int i = 0; i < sl; i++) stem[i] = name[i];
        stem[sl] = '\0';
        if (dot) {
            for (int i = 0; dot[i] != '\0' && tl < 12; i++)
                tail[tl++] = dot[i];
        }
        tail[tl] = '\0';

        char cand[72];
        int o = 0;
        for (int i = 0; stem[i] != '\0' && o < 48; i++) cand[o++] = stem[i];
        cand[o++] = ' ';
        cand[o++] = '(';
        if (n >= 10) cand[o++] = (char)('0' + n / 10);
        cand[o++] = (char)('0' + n % 10);
        cand[o++] = ')';
        for (int i = 0; tail[i] != '\0' && o < 64; i++) cand[o++] = tail[i];
        cand[o] = '\0';

        ex_join(tryname, (int)sizeof tryname, base, cand);
        if (!vfs_exists(tryname)) {
            ex_copy(out, cap, tryname);
            return;
        }
    }
    ex_copy(out, cap, tryname);
}

/* Two passes over the VFS: collect the direct children of the current path,
 * then sort folders first and names after. The store has no readdir cursor to
 * seek back, but a hundred names cost nothing. */
static void ex_scan_recent(void)
{
    ex_lib_ensure();
    int n = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && n < EX_MAX; i++) {
        if (de.namelen == 0 || (de.flags & WC_ENTRY_DIR)) continue;
        if (de.flags & WC_ENTRY_HIDDEN) continue;
        const char *nm = de.name;
        if (strcmp(nm, "net/fetched") == 0 || strcmp(nm, "net/updver") == 0 ||
            strcmp(nm, "net/updpkg") == 0 || strcmp(nm, "net/updsha") == 0)
            continue;
        if (!ex_show_hidden && nm[0] == '.') continue;
        uint64_t mt = vfs_mtime(de.name);
        if (!mt) continue;
        struct ex_row *r = &ex_rows[n++];
        const char *base = de.name;
        for (const char *q = de.name; *q; q++) if (*q == '/') base = q + 1;
        ex_copy(r->name, (int)sizeof r->name, base);
        ex_copy(r->full, (int)sizeof r->full, de.name);
        r->orig[0] = '\0';
        r->size = (unsigned)de.size;
        r->mtime = mt;
        r->dir = 0;
        r->hidden = 0;
    }
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            int swap = ex_rows[j].mtime > ex_rows[i].mtime;
            if (!swap && ex_rows[j].mtime == ex_rows[i].mtime)
                swap = ex_natcmp(ex_rows[j].name, ex_rows[i].name) < 0;
            if (swap) {
                struct ex_row t = ex_rows[i];
                ex_rows[i] = ex_rows[j];
                ex_rows[j] = t;
            }
        }
    }
    if (n > 20) n = 20;
    ex_count = n;
    ex_sel = -1;
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    ex_status_set(tr("Fichiers récents"));
    serial_write("explorer: recent files count=");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
    if (n > 0) {
        serial_write("explorer: recent files order");
        for (int i = 0; i < n; i++) {
            serial_write(" ");
            serial_write(ex_rows[i].full);
        }
        serial_write("\n");
    }
}

static int ex_in_trash_path(const char *path)
{
    const char *rb = tr("recycle_bin");
    int rl = ex_len(rb);
    if (rl <= 0 || path == 0) return 0;
    if (strncmp(path, rb, (size_t)rl) != 0) return 0;
    return path[rl] == '\0' || path[rl] == '/';
}

static void ex_scan(void)
{
    ex_copy(ex_tab_path[ex_tab_active], 128, ex_path);
    int searching = ex_filter_len > 0;
    if (searching && strcmp(ex_search_root, ex_path) != 0) {
        ex_filters_reset();
        searching = 0;
    }
    ex_search_active = searching;
    if (strcmp(ex_path, "recent") == 0) {
        ex_scan_recent();
        return;
    }
    ex_lib_ensure();
    if (ex_path[0] == '\0' && !ex_net_fetching) {
        static int logged = 0;
        if (!logged && volume_count() > 1) {
            for (int i = 0; i < volume_count(); i++) {
                struct wc_volume_info v;
                if (volume_get(i, &v) == 0 && v.kind != 0) {
                    serial_write("wm: removable disk ");
                    char lc[2] = { v.letter, '\0' };
                    serial_write(lc);
                    serial_write("\n");
                }
            }
            logged = 1;
        }
    }
    if (strcmp(ex_path, "net") == 0) {
        if (ex_net_fetching) {
            ex_count = 0;
            if (net_fetch_busy()) {
                ex_status_set(tr("Chargement..."));
                return;
            }
            /* Fetch done: parse /net/fetched */
            ex_net_fetching = 0;
            ex_net_done = 1;
            desktop_notify(tr("Téléchargement"), tr("Fichier téléchargé"), -1);
            if (ex_net_open_pending) {
                ex_net_open_pending = 0;
                /* Open the downloaded file based on extension */
                if (ex_ends_with("tmp/downloaded", ".txt")) {
                    desktop_open_note("tmp/downloaded");
                } else {
                    /* view image/text via shell */
                    shell_exec_line("view /tmp/downloaded");
                }
            }
            /* Try to read the fetched file */
            int64_t fd = vfs_open("net/fetched");
            if (fd >= 0) {
                char buf[4096];
                int have = 0;
                while (have < 4095) {
                    int64_t got = vfs_read(fd, buf + have, 4095 - have);
                    if (got <= 0) break;
                    have += (int)got;
                }
                buf[have] = 0;
                vfs_close(fd);
                /* Parse WebDAV multistatus or HTML <a href>. */
                ex_count = 0;
                /* Check if it's WebDAV */
                int is_webdav = 0;
                for (const char *q = buf; *q; q++) {
                    if (q[0]=='<' && (q[1]=='D' || q[1]=='d') && q[2]==':') { is_webdav = 1; break; }
                }
                if (is_webdav) {
                    /* Parse <D:response> blocks */
                    const char *pp = buf;
                    while (*pp && ex_count < EX_MAX) {
                        const char *resp = NULL;
                        for (const char *q = pp; *q; q++) {
                            if (q[0]=='<' && (q[1]=='D'||q[1]=='d') && q[2]==':' &&
                                (q[3]=='r'||q[3]=='R') && q[4]=='e') { resp = q; break; }
                        }
                        if (!resp) break;
                        /* find end of response */
                        const char *rend = NULL;
                        for (const char *q = resp; *q; q++) {
                            if (q[0]=='<' && q[1]=='/' && (q[2]=='D'||q[2]=='d') && q[3]==':') {
                                /* check it's response */
                                const char *e = q + 4;
                                if (e[0]=='r'||e[0]=='R') { rend = q; break; }
                            }
                        }
                        if (!rend) break;
                        /* Extract href */
                        char url[128]; url[0]=0;
                        for (const char *q = resp; q < rend; q++) {
                            if (q[0]=='<' && (q[1]=='D'||q[1]=='d') && q[2]==':' &&
                                q[3]=='h' && q[4]=='r' && q[5]=='e' && q[6]=='f' && q[7]=='>') {
                                const char *v = q + 8;
                                int ui = 0;
                                while (v < rend && *v && *v != '<' && ui < 127) url[ui++] = *v++;
                                url[ui] = 0;
                                break;
                            }
                        }
                        /* Extract displayname */
                        char name[64]; name[0]=0;
                        for (const char *q = resp; q < rend; q++) {
                            if (q[0]=='<' && (q[1]=='D'||q[1]=='d') && q[2]==':' &&
                                q[3]=='d' && q[4]=='i') {
                                const char *v = q;
                                while (*v && *v != '>') v++;
                                if (*v == '>') v++;
                                int ni = 0;
                                while (v < rend && *v && *v != '<' && ni < 63) name[ni++] = *v++;
                                name[ni] = 0;
                                break;
                            }
                        }
                        /* Check for collection */
                        int is_dir = 0;
                        for (const char *q = resp; q < rend; q++) {
                            if (q[0]=='<' && (q[1]=='D'||q[1]=='d') && q[2]==':' &&
                                q[3]=='c' && q[4]=='o') { is_dir = 1; break; }
                        }
                        /* Extract content length */
                        unsigned sz = 0;
                        for (const char *q = resp; q < rend; q++) {
                            if (q[0]=='<' && (q[1]=='D'||q[1]=='d') && q[2]==':' &&
                                q[3]=='g' && q[4]=='e') {
                                const char *v = q;
                                while (*v && *v != '>') v++;
                                if (*v == '>') v++;
                                while (v < rend && *v >= '0' && *v <= '9') { sz = sz*10 + (*v-'0'); v++; }
                                break;
                            }
                        }
                        if (url[0]) {
                            /* Use displayname if available, else basename of url */
                            struct ex_row *r = &ex_rows[ex_count++];
                            if (name[0]) {
                                ex_copy(r->name, (int)sizeof r->name, name);
                            } else {
                                const char *b = url;
                                for (const char *c = url; *c; c++) if (*c == '/') b = c + 1;
                                if (b[0] == 0) b = url;
                                ex_copy(r->name, (int)sizeof r->name, b);
                            }
                            ex_copy(r->full, (int)sizeof r->full, url);
                            r->size = sz;
                            r->mtime = 0;
                            r->dir = is_dir;
                            r->hidden = 0;
                        }
                        pp = rend + 4;
                    }
                } else {
                    /* Parse <a href="..."> links */
                    const char *p = buf;
                while (*p && ex_count < EX_MAX) {
                    const char *a = NULL;
                    for (const char *q = p; *q; q++) { if (q[0]=='<' && q[1]=='a' && q[2]==' ') { a = q; break; } }
                    if (!a) break;
                    const char *h = NULL;
                    if (a) for (const char *q = a; *q; q++) { if (q[0]=='h' && q[1]=='r' && q[2]=='e' && q[3]=='f' && q[4]=='=') { h = q; break; } }
                    if (!h) { p = a + 3; continue; }
                    h += 5;
                    if (*h == '"') h++;
                    char url[128];
                    int ui = 0;
                    while (*h && *h != '"' && *h != '>' && *h != ' ' && ui < 127) {
                        url[ui++] = *h++;
                    }
                    url[ui] = 0;
                    /* Skip directory entries (ending in /) and parent */
                    if (ui > 0 && url[0] != '#' && strcmp(url, "../") != 0) {
                        struct ex_row *r = &ex_rows[ex_count++];
                        /* basename */
                        const char *b = url;
                        for (const char *c = url; *c; c++) if (*c == '/') b = c + 1;
                        if (b[0] == 0) b = url;
                        ex_copy(r->name, (int)sizeof r->name, b);
                        ex_copy(r->full, (int)sizeof r->full, url);
                        r->size = 0;
                        r->mtime = 0;
                        r->dir = (url[ui-1] == '/') ? 1 : 0;
                        r->hidden = 0;
                    }
                    p = h;
                }
                }
                if (ex_count == 0) {
                    ex_status_set(tr("aucun_fichier_trouve"));
                } else {
                    ex_status_set(tr("fichiers_trouves"));
                }
            } else {
                ex_status_set(tr("not_found"));
            }
            return;
        }
        if (ex_net_url[0]) {
            ex_count = 0;
            ex_status_set(tr("Entrez une URL dans la barre d'adresse"));
            return;
        }
        ex_count = 0;
        ex_status_set(tr("reseau__entrez_une_url_dans_la_barre_dadresse"));
        return;
    }
    struct wc_dirent de;
    int n = 0;
    const int plen = ex_len(ex_path);
    char prefix[100];
    int scanned_fat = 0;

    /* Mounted FAT volumes: D:, E:, ... each list their real directory. */
    {
        int ffi = -1; char frel[160];
        if (ex_fat_locate(ex_path, &ffi, frel, sizeof frel)) {
            struct fat_entry fents[EX_MAX];
            int fn = fat_list_dir(ffi, frel, fents, EX_MAX);
            if (fn > 0) {
                for (int i = 0; i < fn && n < EX_MAX; i++) {
                    struct ex_row *r = &ex_rows[n++];
                    ex_copy(r->name, (int)sizeof r->name, fents[i].name);
                    ex_join(r->full, (int)sizeof r->full, ex_path, fents[i].name);
                    r->size = (unsigned)fents[i].size;
                    r->mtime = 0;
                    r->dir = fents[i].is_dir ? 1 : 0;
                    r->hidden = (fents[i].attr & 0x02) != 0;
                }
            }
            scanned_fat = 1;
        }
    }

    /* C:\ is a real location now. The archive has no directory records, so
     * the five system folders are named here; Corbeille exists once something
     * has been thrown away. */
    if (!scanned_fat && plen == 0 && !searching) {
        static const char *const tops[] = { "docs", "tmp", "src", "bin", "etc" };
        for (int i = 0; i < 5; i++) {
            struct ex_row *r = &ex_rows[n++];
            ex_copy(r->name, (int)sizeof r->name, tops[i]);
            ex_copy(r->full, (int)sizeof r->full, tops[i]);
            r->size = 0;
            r->mtime = vfs_mtime(r->full);
            r->dir = 1;
            r->hidden = 0;
        }
        if (vfs_isdir("Users") == 1) {
            struct ex_row *r = &ex_rows[n++];
            ex_copy(r->name, (int)sizeof r->name, "Users");
            ex_copy(r->full, (int)sizeof r->full, "Users");
            r->size = 0;
            r->mtime = vfs_mtime(r->full);
            r->dir = 1;
            r->hidden = 0;
        }
        if (vfs_isdir(tr("recycle_bin")) == 1) {
            struct ex_row *r = &ex_rows[n++];
            ex_copy(r->name, (int)sizeof r->name, tr("recycle_bin"));
            ex_copy(r->full, (int)sizeof r->full, tr("recycle_bin"));
            r->size = 0;
            r->mtime = vfs_mtime(r->full);
            r->dir = 1;
            r->hidden = 0;
        }
    }

    for (int i = 0; i < plen; i++)
        prefix[i] = ex_path[i];
    prefix[plen] = '/';
    prefix[plen + 1] = '\0';

    for (uint64_t i = 0; !scanned_fat && (searching || plen > 0) &&
         vfs_dirent(i, &de) == 0; i++) {
        if (de.namelen == 0)
            continue;
        const char *rest;
        if (plen > 0) {
            if (de.namelen <= (uint64_t)plen + 1 || !ex_has_prefix(de.name, prefix))
                continue;
            rest = de.name + plen + 1;
            if (*rest == '\0')
                continue;
        } else {
            rest = de.name;
        }
        /* La recherche ne descend jamais dans la Corbeille. */
        if (searching && ex_in_trash_path(de.name))
            continue;
        /* A name below a child folder is not part of this folder's list.
         * En recherche recursive, tous les sous-dossiers reels sont inclus. */
        int nested = 0;
        for (const char *p = rest; *p != '\0'; p++)
            if (*p == '/') { nested = 1; break; }
        if (nested && !searching)
            continue;
        /* Hide Recycle Bin sidecar files (.orig) from the listing. */
        if (!nested && strcmp(ex_path, tr("recycle_bin")) == 0) {
            int rl = ex_len(rest);
            if (rl > 5 && strcmp(rest + rl - 5, ".orig") == 0)
                continue;
        }
        if (n >= EX_MAX)
            break;

        struct ex_row *r = &ex_rows[n++];
        ex_copy(r->full, (int)sizeof r->full, de.name);
        r->size = (unsigned)de.size;
        r->mtime = vfs_mtime(de.name);
        r->dir = (de.flags & WC_ENTRY_DIR) != 0;
        r->hidden = ((de.flags & WC_ENTRY_HIDDEN) != 0) || rest[0] == '.';
        r->orig[0] = '\0';
        if (searching) {
            const char *base = rest;
            for (const char *p = rest; *p != '\0'; p++)
                if (*p == '/') base = p + 1;
            ex_copy(r->name, (int)sizeof r->name, base);
            r->hidden = ((de.flags & WC_ENTRY_HIDDEN) != 0) || base[0] == '.';
            int parent_len = (int)(base - de.name) - 1;
            if (parent_len <= 0) {
                ex_copy(r->orig, (int)sizeof r->orig, "C:\\");
            } else {
                if (parent_len >= (int)sizeof r->orig)
                    parent_len = (int)sizeof r->orig - 1;
                for (int q = 0; q < parent_len; q++) r->orig[q] = de.name[q];
                r->orig[parent_len] = '\0';
            }
        } else {
            ex_copy(r->name, (int)sizeof r->name, rest);
        }
        if (strcmp(ex_path, tr("recycle_bin")) == 0) {
            char side[140];
            ex_copy(side, (int)sizeof side, de.name);
            ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
            int64_t sfd = vfs_open(side);
            if (sfd >= 3) {
                char buf[128];
                int64_t got = vfs_read(sfd, buf, (uint64_t)(sizeof buf - 1));
                vfs_close(sfd);
                if (got > 0) {
                    buf[got] = '\0';
                    int last = -1;
                    for (int q = 0; buf[q]; q++) if (buf[q] == '/') last = q;
                    if (last == 0) ex_copy(r->orig, (int)sizeof r->orig, "/");
                    else if (last > 0) {
                        if (last >= (int)sizeof r->orig) last = (int)sizeof r->orig - 1;
                        for (int q = 0; q < last; q++) r->orig[q] = buf[q];
                        r->orig[last] = '\0';
                    } else ex_copy(r->orig, (int)sizeof r->orig, "C:\\");
                }
            }
        }
    }

    /* Hidden entries (dotfiles and entries marked hidden) stay out unless the
     * current folder asked to show them. */
    if (!ex_show_hidden) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            if (ex_rows[i].hidden) continue;
            if (m != i) ex_rows[m] = ex_rows[i];
            m++;
        }
        n = m;
    }

    /* Filtres combines : nom (insensible a la casse), type, date de
     * modification et taille, sur les resultats de la recherche recursive. */
    if (ex_filters_active()) {
        uint64_t now = rtc_unix_now();
        int m = 0;
        for (int i = 0; i < n; i++) {
            struct ex_row *r = &ex_rows[i];
            /* Whole filter pipeline is C++ (explorer_filter.cpp): query
             * substring/wildcards/AND/exclusions plus type, date and size. */
            if (ex_filter_match(r->name, r->full, r->dir, r->mtime, r->size,
                                ex_filter, ex_ftype, ex_fdate, ex_fsize, now)) {
                if (m != i) ex_rows[m] = ex_rows[i];
                m++;
            }
        }
        n = m;
    }

    /* Detail-view sorting is the C++ wcex::detail_sort_order component
     * (explorer_detail.cpp): directories first, then the active column with
     * a natural name tie-break. Build its key view and apply the returned
     * permutation in place. */
    {
        static struct ex_detail_key keys[EX_MAX];
        static int order[EX_MAX];
        static unsigned char moved[EX_MAX];
        for (int i = 0; i < n; i++) {
            keys[i].name = ex_rows[i].name;
            keys[i].type = ex_type_label(&ex_rows[i]);
            keys[i].orig = ex_rows[i].orig;
            keys[i].mtime = ex_rows[i].mtime;
            keys[i].size = ex_rows[i].size;
            keys[i].is_dir = ex_rows[i].dir ? 1 : 0;
        }
        ex_detail_sort_order(keys, n, ex_sort_col, ex_sort_asc, order);
        for (int i = 0; i < n; i++)
            moved[i] = 0;
        for (int i = 0; i < n; i++) {
            if (moved[i])
                continue;
            if (order[i] == i) {
                moved[i] = 1;
                continue;
            }
            struct ex_row tmp = ex_rows[i];
            int cur = i;
            for (;;) {
                int src = order[cur];
                moved[cur] = 1;
                if (src == i) {
                    ex_rows[cur] = tmp;
                    break;
                }
                ex_rows[cur] = ex_rows[src];
                cur = src;
            }
        }
    }

    ex_count = n;
    if (ex_filter_len > 0) {
        serial_write("wm: explorer search \"");
        serial_write(ex_filter);
        serial_write("\" ");
        serial_write_dec((uint64_t)n);
        serial_write(" results\n");
    }
    if (ex_filters_active()) {
        const char *scol = ex_sort_col == 0 ? "name" : ex_sort_col == 1 ? "date" :
                           ex_sort_col == 2 ? "type" : "size";
        serial_write("explorer: search filter name=\"");
        serial_write(ex_filter);
        serial_write("\" type=");
        serial_write(ex_ftype_token());
        serial_write(" date=");
        serial_write(ex_fdate_token());
        serial_write(" size=");
        serial_write(ex_fsize_token());
        serial_write(" results=");
        serial_write_dec((uint64_t)n);
        serial_write(" sort=");
        serial_write(scol);
        serial_write(ex_sort_asc ? " asc\n" : " desc\n");
        serial_write("explorer: search results ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
        serial_write("explorer: search order");
        int lim = n < 10 ? n : 10;
        for (int i = 0; i < lim; i++) {
            serial_write(" ");
            serial_write(ex_rows[i].name);
        }
        serial_write("\n");
    }
    if (ex_sel >= ex_count)
        ex_sel = -1;
    /* Keep the multi-selection mask across repaints: a frame must not wipe
     * the Ctrl+click selection before Ctrl+C reads it. A navigation sets
     * ex_sel = -1, and that is what clears the mask. */
    for (int i = ex_count; i < EX_MAX; i++) ex_selected[i] = 0;
    if (ex_sel < 0) {
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    } else if (ex_sel < ex_count) {
        /* Only give the focused row a selection when nothing is selected
         * yet: Ctrl+arrow moves the focus without selecting (focus-only). */
        int any = 0;
        for (int i = 0; i < ex_count && i < EX_MAX; i++)
            if (ex_selected[i]) { any = 1; break; }
        if (!any) ex_selected[ex_sel] = 1;
    }
    if (ex_sel < 0) ex_sel_anchor = -1;
    else if (ex_sel_anchor < 0 || ex_sel_anchor >= ex_count) ex_sel_anchor = ex_sel;
    {
        static int last_items = -1;
        static uint64_t last_total = 0;
        uint64_t total = 0;
        for (int i = 0; i < n; i++) if (!ex_rows[i].dir) total += ex_rows[i].size;
        if (n != last_items || total != last_total) {
            last_items = n;
            last_total = total;
            serial_write("wm: explorer status items=");
            serial_write_dec((uint64_t)n);
            serial_write(" total=");
            serial_write_dec(total);
            serial_write("\n");
        }
    }
}

static void ex_fmt_size(unsigned v, char *out)
{
    int o = 0;
    unsigned unit = 0;       /* 0 o, 1 Ko, 2 Mo, 3 Go */
    unsigned val = v;
    if (v >= 1024u) {
        unsigned long long x = v;
        if (x >= 1024ULL * 1024ULL * 1024ULL) {
            val = (unsigned)((x + 536870912ULL) / 1073741824ULL); unit = 3;
        } else if (x >= 1024ULL * 1024ULL) {
            val = (unsigned)((x + 524288ULL) / 1048576ULL); unit = 2;
        } else {
            val = (unsigned)((x + 512ULL) / 1024ULL); unit = 1;
        }
    }
    char tmp[12];
    int d = 0;
    unsigned x = val;
    do { tmp[d++] = (char)('0' + x % 10); x /= 10; } while (x != 0);
    while (d > 0) out[o++] = tmp[--d];
    out[o++] = ' ';
    if (unit == 1) { out[o++] = 'K'; out[o++] = 'o'; }
    else if (unit == 2) { out[o++] = 'M'; out[o++] = 'o'; }
    else if (unit == 3) { out[o++] = 'G'; out[o++] = 'o'; }
    else out[o++] = 'o';
    out[o] = '\0';
}

static void ex_ext_of(const char *path, char *out, int cap);
static int ex_assoc_load(const char *ext);
static void ex_assoc_save(const char *ext, int idx);
static void ex_open_file(const char *full)
{
    klog("wm: explorer open %s", full);

    /* Network file: download to /Téléchargements. */
    if (strcmp(ex_path, "net") == 0 && strncmp(full, "http", 4) != 0) {
        /* full is a relative path from the listing; build absolute URL */
        char url[256];
        int ui = 0;
        for (int i = 0; ex_net_url[i] && ui < 200; i++) url[ui++] = ex_net_url[i];
        /* ensure trailing slash */
        if (ui > 0 && url[ui-1] != '/') url[ui++] = '/';
        for (int i = 0; full[i] && ui < 254; i++) url[ui++] = full[i];
        url[ui] = 0;
        ex_net_fetching = 1;
        ex_net_open_pending = 1;
        net_start_fetch(url, "tmp/downloaded");
        ex_status_set(tr("telechargement"));
        return;
    }

    if (ex_has_prefix(full, "bin/")) {
        shell_exec_line(full + 4);
        serial_write("wm: explorer run ");
        serial_write(full + 4);
        serial_write("\n");
        return;
    }

    /* Missing or unreadable files get a clear message, never a crash or a
     * silent fallback to the wrong editor. */
    if (!vfs_exists(full)) {
        serial_write("wm: assoc missing ");
        serial_write(full);
        serial_write("\n");
        klog("wm: assoc missing %s", full);
        desktop_show_message("Fichier introuvable",
                             "Le fichier n'existe plus. Il a ete deplace ou supprime.");
        ex_status_set(tr("Fichier introuvable"));
        return;
    }
    {
        int64_t rfd = vfs_open(full);
        if (rfd < 0) {
            serial_write("wm: assoc unreadable ");
            serial_write(full);
            serial_write("\n");
            klog("wm: assoc unreadable %s", full);
            desktop_show_message("Fichier illisible",
                                 "Impossible de lire ce fichier. Verifiez ses droits d'acces.");
            ex_status_set(tr("Fichier illisible"));
            return;
        }
        vfs_close((int)rfd);
    }

    if (ex_ends_with(full, ".exe")) {
        /* A real PE32+ program is handed to the PE loader through the shell's
         * perun verb (v0.1.508); a file that is not an MZ image keeps the
         * internal /bin app fallback below. */
        if (vfs_exists(full)) {
            int64_t pfd = vfs_open(full);
            if (pfd >= 0) {
                char magic[2] = { 0, 0 };
                int64_t got = vfs_read((int)pfd, magic, 2);
                vfs_close((int)pfd);
                if (got == 2 && magic[0] == 'M' && magic[1] == 'Z') {
                    char line[160];
                    int n = 0;
                    const char *pre = "perun ";
                    for (; *pre != '\0' && n < 150; pre++)
                        line[n++] = *pre;
                    for (const char *q = full; *q != '\0' && n < 158; q++)
                        line[n++] = *q;
                    line[n] = '\0';
                    ex_status_set(tr("Programme Windows lance"));
                    serial_write("wm: explorer pe ");
                    serial_write(full);
                    serial_write("\n");
                    /* Lot 10: double-clicking an .exe queues it like
                     * CreateProcess without waiting; the Explorer stays
                     * responsive and the idle loop runs the program. */
                    {
                        const char *sargv[1];
                        sargv[0] = full;
                        if (win32_spawn(full, 1, sargv) > 0)
                            return;
                    }
                    shell_exec_line(line);
                    return;
                }
            }
        }
        /* Windows executables are not native here. For the ones WindClone
         * ships internally (a /bin name with a .exe suffix) run the internal
         * app; otherwise say so honestly instead of crashing. */
        char base[64]; int bi = 0;
        /* basename without extension */
        const char *p = full;
        const char *last = full;
        while (*p) { if (*p == '/') last = p + 1; p++; }
        /* copy up to .exe */
        for (const char *q = last; *q && *q != '.' && bi < (int)sizeof base - 1; q++)
            base[bi++] = *q;
        base[bi] = '\0';
        char binpath[80]; int k = 0;
        const char *bp = "bin/"; while (*bp) binpath[k++] = *bp++;
        for (int i = 0; base[i]; i++) binpath[k++] = base[i];
        binpath[k] = '\0';
        if (base[0] && vfs_exists(binpath)) {
            const char *verb = ""; (void)verb;
            shell_exec_line(base);
            serial_write("wm: explorer exec "); serial_write(base); serial_write("\n");
            ex_status_set(tr("application_lancee"));
            return;
        }
        ex_status_set(tr("Fichier .exe Windows non pris en charge ici"));
        serial_write("wm: explorer exe unsupported\n");
        return;
    }

    if (ex_ends_with(full, ".bat")) {
        char base[64]; int bi = 0;
        const char *pp = full;
        const char *last = full;
        while (*pp) { if (*pp == '/') last = pp + 1; pp++; }
        for (const char *q = last; *q && *q != '.' && bi < (int)sizeof base - 1; q++)
            base[bi++] = *q;
        base[bi] = '\0';
        char cmd[128]; int n = 0;
        const char *v = "bat "; while (*v) cmd[n++] = *v++;
        for (int i = 0; base[i]; i++) cmd[n++] = base[i];
        cmd[n] = '\0';
        shell_exec_line(cmd);
        ex_status_set(tr("Script lance"));
        serial_write("wm: explorer bat ");
        serial_write(base);
        serial_write("\n");
        return;
    }

    /* Shared associations: /assoc.ini first, then the built-in defaults
     * (.txt Bloc-notes, .bmp Paint, .png/.jpg Photos). */
    {
        char ext[16]; ex_ext_of(full, ext, sizeof ext);
        const char *bare = ext[0] == '.' ? ext + 1 : ext;
        int app = explorer_assoc_effective(ext);
        if (app >= 0) {
            serial_write("wm: assoc ");
            serial_write(bare);
            serial_write(" ");
            serial_write(explorer_assoc_key(app));
            serial_write(" ");
            serial_write(full);
            serial_write("\n");
            klog("wm: assoc %s %s %s", bare, explorer_assoc_key(app), full);
            if (app == 0) {
                serial_write("wm: explorer notewin ");
                serial_write(full);
                serial_write("\n");
                desktop_open_note(full);
                ex_status_set(tr("Bloc-notes ouvert"));
            } else if (app == 1) {
                desktop_open_paint(full);
                ex_status_set(tr("Paint ouvert"));
            } else if (app == 2) {
                desktop_open_photo(full);
                ex_status_set(tr("photos_title"));
            } else if (app == 3) {
                desktop_launch_file_with(full, 3);
                ex_status_set(tr("Editeur ouvert"));
            }
            return;
        }
    }

    /* Legacy formats without a chooser entry keep their dedicated app. */
    if (ex_ends_with(full, ".rtf")) {
        desktop_open_wordpad(full);
        ex_status_set(tr("wordpad_title"));
        serial_write("wm: explorer wordpad ");
        serial_write(full);
        serial_write("\n");
        return;
    } else if (ex_ends_with(full, ".pdf")) {
        desktop_open_pdf(full);
        ex_status_set(tr("Visionneuse PDF ouverte"));
        serial_write("wm: explorer pdf ");
        serial_write(full);
        serial_write("\n");
        return;
    } else if (ex_ends_with(full, ".avi") || ex_ends_with(full, ".mp4") ||
               ex_ends_with(full, ".mkv") || ex_ends_with(full, ".mov") ||
               ex_ends_with(full, ".mpg") || ex_ends_with(full, ".mjpeg")) {
        char cmd[256]; int n = 0;
        const char *v = "vidplay /"; while (*v) cmd[n++] = *v++;
        for (const char *p = full; *p && n < 250; p++) cmd[n++] = *p;
        cmd[n] = '\0';
        shell_exec_line(cmd);
        ex_status_set(tr("Lecteur video ouvert"));
        serial_write("wm: explorer vidplay ");
        serial_write(cmd);
        serial_write("\n");
        return;
    } else if (ex_ends_with(full, ".wav") || ex_ends_with(full, ".mp3") ||
               ex_ends_with(full, ".ogg") || ex_ends_with(full, ".flac")) {
        desktop_open_media(full);
        ex_status_set(tr("Lecteur multimedia ouvert"));
        serial_write("wm: explorer media ");
        serial_write(full);
        serial_write("\n");
        return;
    } else if (ex_ends_with(full, ".md") || ex_ends_with(full, ".csv")) {
        desktop_open_note(full);
        ex_status_set(tr("Bloc-notes ouvert"));
        return;
    } else if (ex_ends_with(full, ".html") || ex_ends_with(full, ".htm")) {
        desktop_open_help_html(full);
        ex_status_set(tr("Navigateur ouvert"));
        return;
    }

    /* Unknown type: "Ouvrir avec" dialog, logged and clearly marked. */
    serial_write("wm: assoc unknown ");
    serial_write(full);
    serial_write("\n");
    klog("wm: assoc unknown %s", full);
    desktop_open_with_dialog(full, 0);
    ex_status_set(tr("Choisir une application"));
}

#define EX_STATE "/explorer.ini"
#define EX_FMETA_MAX 16
struct ex_fmeta {
    char path[72];
    unsigned char view;
    unsigned char sort;
    unsigned char asc;
    unsigned char show_ext;
    unsigned char show_hidden;
};
static struct ex_fmeta ex_fmeta[EX_FMETA_MAX];
static int ex_fmeta_n;
static char ex_last_path[96];
static int ex_last_valid;

static struct ex_fmeta *ex_meta_find(const char *path)
{
    for (int i = 0; i < ex_fmeta_n; i++)
        if (strcmp(ex_fmeta[i].path, path) == 0)
            return &ex_fmeta[i];
    return NULL;
}

static void ex_meta_store(const char *path)
{
    struct ex_fmeta *m = ex_meta_find(path);
    if (m == NULL) {
        if (ex_fmeta_n >= EX_FMETA_MAX)
            return;
        m = &ex_fmeta[ex_fmeta_n++];
        ex_copy(m->path, (int)sizeof m->path, path);
        m->view = 0; m->sort = 0; m->asc = 1;
        m->show_ext = 1; m->show_hidden = 0;
    }
    m->view = (unsigned char)(ex_view < 0 ? 0 : (ex_view > 3 ? 3 : ex_view));
    m->sort = (unsigned char)(ex_sort_col < 0 ? 0 : (ex_sort_col > 3 ? 3 : ex_sort_col));
    m->asc = (unsigned char)(ex_sort_asc ? 1 : 0);
    m->show_ext = (unsigned char)(ex_show_ext ? 1 : 0);
    m->show_hidden = (unsigned char)(ex_show_hidden ? 1 : 0);
}

static void ex_meta_apply(const char *path)
{
    struct ex_fmeta *m = ex_meta_find(path);
    if (m == NULL) {
        ex_show_ext = 1;
        ex_show_hidden = 0;
        serial_write("wm: explorer folder flags ext 1 hidden 0\n");
        return;
    }
    /* Keep ex_view: changing folder must not leave Tuiles/Détails. */
    ex_sort_col = m->sort;
    ex_sort_asc = m->asc ? 1 : 0;
    ex_show_ext = m->show_ext ? 1 : 0;
    ex_show_hidden = m->show_hidden ? 1 : 0;
    serial_write("wm: explorer folder view ");
    serial_write_dec((uint64_t)ex_view);
    serial_write(" sort ");
    serial_write_dec((uint64_t)ex_sort_col);
    serial_write(" asc ");
    serial_write_dec((uint64_t)ex_sort_asc);
    serial_write(" ext ");
    serial_write_dec((uint64_t)ex_show_ext);
    serial_write(" hidden ");
    serial_write_dec((uint64_t)ex_show_hidden);
    serial_write("\n");
}

/* Record a visited folder in the session history. The list always contains
 * the current location at ex_hist_i, so Back/Forward just move that cursor. */
static void ex_hist_push(const char *path)
{
    if (path == NULL) return;
    if (ex_hist_n <= 0 || ex_hist_i < 0 || ex_hist_i >= ex_hist_n) {
        ex_copy(ex_hist[0], 96, path);
        ex_hist_n = 1;
        ex_hist_i = 0;
        return;
    }
    if (strcmp(ex_hist[ex_hist_i], path) == 0)
        return;
    if (ex_hist_n >= 2 && ex_hist_i >= 1 && strcmp(ex_hist[ex_hist_i - 1], path) == 0) {
        ex_hist_i--;
        ex_hist_n = ex_hist_i + 1;
        return;
    }
    if (ex_hist_i < ex_hist_n - 1)
        ex_hist_n = ex_hist_i + 1;
    if (ex_hist_n >= 16) {
        for (int i = 1; i < 16; i++) ex_copy(ex_hist[i - 1], 96, ex_hist[i]);
        ex_hist_n = 15;
        ex_hist_i = 14;
    }
    ex_copy(ex_hist[ex_hist_n], 96, path);
    ex_hist_n++;
    ex_hist_i = ex_hist_n - 1;
}

static void ex_path_save(void);

static void ex_quick_add(const char *path)
{
    if (!path || !path[0] || strcmp(path, "net") == 0 || strcmp(path, "recent") == 0) return;
    int idx = -1;
    for (int i = 0; i < ex_quick_n; i++)
        if (strcmp(ex_quick[i], path) == 0) { idx = i; break; }
    if (idx == 0) return;
    if (idx < 0) {
        if (ex_quick_n >= 8) {
            for (int i = 7; i > 0; i--) ex_copy(ex_quick[i], 96, ex_quick[i - 1]);
            ex_copy(ex_quick[0], 96, path);
        } else {
            for (int i = ex_quick_n; i > 0; i--) ex_copy(ex_quick[i], 96, ex_quick[i - 1]);
            ex_copy(ex_quick[0], 96, path);
            ex_quick_n++;
        }
    } else {
        for (int i = idx; i > 0; i--) ex_copy(ex_quick[i], 96, ex_quick[i - 1]);
        ex_copy(ex_quick[0], 96, path);
    }
    serial_write("explorer: quick add ");
    serial_write(path);
    serial_write("\n");
}

static int ex_quick_block(void)
{
    /* « Fichiers récents » is always shown at the top of Accès rapide. */
    return 18 + (ex_quick_n + 1) * 24 + 4;
}

static void ex_tab_sync_hist(void)
{
    if (ex_tab_active < 0 || ex_tab_active >= 4) return;
    ex_tab_hist_n[ex_tab_active] = ex_hist_n;
    ex_tab_hist_i[ex_tab_active] = ex_hist_i;
    for (int i = 0; i < ex_hist_n && i < 16; i++)
        ex_copy(ex_tab_hist[ex_tab_active][i], 96, ex_hist[i]);
}
static void ex_tabs_save_live(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    if (!ex_live[inst]) return;
    ex_tab_sync_hist();
    if (ex_tab_active >= 0 && ex_tab_active < 4)
        ex_copy(ex_tab_path[ex_tab_active], 128, ex_path);
    struct ex_saved_tabset *s = &ex_saved_tabs[inst];
    s->valid = 1;
    s->count = ex_tab_count < 1 ? 1 : (ex_tab_count > 4 ? 4 : ex_tab_count);
    s->active = ex_tab_active < 0 ? 0 : ex_tab_active;
    if (s->active >= s->count) s->active = s->count - 1;
    for (int i = 0; i < 4; i++) {
        s->path[i][0] = '\0';
        s->hist_n[i] = 0;
        s->hist_i[i] = 0;
        for (int j = 0; j < 16; j++) s->hist[i][j][0] = '\0';
    }
    for (int i = 0; i < s->count; i++) {
        ex_copy(s->path[i], 128, ex_tab_path[i]);
        int hn = ex_tab_hist_n[i];
        if (hn < 0) hn = 0;
        if (hn > 16) hn = 16;
        if (hn <= 0) {
            ex_copy(s->hist[i][0], 96, s->path[i]);
            hn = 1;
            ex_tab_hist_i[i] = 0;
        }
        s->hist_n[i] = hn;
        int hi = ex_tab_hist_i[i];
        if (hi < 0 || hi >= hn) hi = hn - 1;
        s->hist_i[i] = hi;
        for (int j = 0; j < hn; j++)
            ex_copy(s->hist[i][j], 96, ex_tab_hist[i][j]);
    }
}
static void ex_tab_load_hist(void)
{
    if (ex_tab_active < 0 || ex_tab_active >= 4) return;
    if (ex_tab_hist_n[ex_tab_active] <= 0) {
        ex_copy(ex_tab_hist[ex_tab_active][0], 96, ex_path);
        ex_tab_hist_n[ex_tab_active] = 1;
        ex_tab_hist_i[ex_tab_active] = 0;
    }
    ex_hist_n = ex_tab_hist_n[ex_tab_active];
    ex_hist_i = ex_tab_hist_i[ex_tab_active];
    for (int i = 0; i < ex_hist_n; i++)
        ex_copy(ex_hist[i], 96, ex_tab_hist[ex_tab_active][i]);
}
static void ex_tab_copy_data(int dst, int src)
{
    ex_copy(ex_tab_path[dst], 128, ex_tab_path[src]);
    ex_tab_hist_n[dst] = ex_tab_hist_n[src];
    ex_tab_hist_i[dst] = ex_tab_hist_i[src];
    for (int i = 0; i < 16; i++)
        ex_copy(ex_tab_hist[dst][i], 96, ex_tab_hist[src][i]);
}
static void ex_tab_save_last_closed(int t)
{
    if (t < 0 || t >= ex_tab_count) return;
    ex_tab_sync_hist();
    ex_copy(ex_last_closed_path, 128, ex_tab_path[t]);
    ex_last_closed_hist_n = ex_tab_hist_n[t];
    ex_last_closed_hist_i = ex_tab_hist_i[t];
    for (int i = 0; i < 16; i++)
        ex_copy(ex_last_closed_hist[i], 96, ex_tab_hist[t][i]);
    ex_last_closed_valid = 1;
}
static void ex_tab_reorder(int from, int to)
{
    if (from < 0 || from >= ex_tab_count || to < 0 || to >= ex_tab_count || from == to) return;
    ex_tab_sync_hist();
    ex_copy(ex_tab_swap_path, 128, ex_tab_path[from]);
    ex_tab_swap_hist_n = ex_tab_hist_n[from];
    ex_tab_swap_hist_i = ex_tab_hist_i[from];
    for (int i = 0; i < 16; i++)
        ex_copy(ex_tab_swap_hist[i], 96, ex_tab_hist[from][i]);
    if (from < to) {
        for (int i = from; i < to; i++) ex_tab_copy_data(i, i + 1);
    } else {
        for (int i = from; i > to; i--) ex_tab_copy_data(i, i - 1);
    }
    ex_copy(ex_tab_path[to], 128, ex_tab_swap_path);
    ex_tab_hist_n[to] = ex_tab_swap_hist_n;
    ex_tab_hist_i[to] = ex_tab_swap_hist_i;
    for (int i = 0; i < 16; i++)
        ex_copy(ex_tab_hist[to][i], 96, ex_tab_swap_hist[i]);
    ex_tab_active = to;
    ex_tab_load_hist();
    ex_copy(ex_path, 96, ex_tab_path[to]);
    ex_path_save();
    ex_sel = -1; ex_page = 0;
    ex_scan();
    serial_write("wm: explorer tab reorder ");
    serial_write_dec((uint64_t)(from + 1));
    serial_write(" -> ");
    serial_write_dec((uint64_t)(to + 1));
    serial_write("\n");
    serial_write("explorer: tab reorder ");
    serial_write_dec((uint64_t)(from + 1));
    serial_write(":");
    serial_write_dec((uint64_t)(to + 1));
    serial_write(" count=");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write("\n");
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
}
static void ex_tab_new_same(void)
{
    if (ex_tab_count >= 4) return;
    ex_tab_sync_hist();
    ex_tab_active = ex_tab_count;
    ex_tab_count++;
    ex_copy(ex_tab_path[ex_tab_active], 128, ex_path);
    ex_copy(ex_tab_hist[ex_tab_active][0], 96, ex_path);
    ex_tab_hist_n[ex_tab_active] = 1;
    ex_tab_hist_i[ex_tab_active] = 0;
    ex_copy(ex_hist[0], 96, ex_path);
    ex_hist_n = 1; ex_hist_i = 0;
    ex_sel = -1; ex_page = 0;
    ex_filters_reset();
    ex_scan();
    ex_path_save();
    klog("wm: explorer tab new %d", ex_tab_count);
    serial_write("explorer: tab new ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
}
static void ex_tab_switch_to(int t)
{
    if (t < 0 || t >= ex_tab_count || t == ex_tab_active) return;
    ex_tab_sync_hist();
    ex_tab_active = t;
    ex_tab_load_hist();
    ex_copy(ex_path, 96, ex_hist[ex_hist_i >= 0 ? ex_hist_i : 0]);
    ex_path_save();
    ex_sel = -1; ex_page = 0;
    ex_scan();
    serial_write("explorer: tab switch ");
    serial_write_dec((uint64_t)(ex_tab_active + 1));
    serial_write("/");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write("\n");
    klog("wm: explorer tab switch %d/%d", ex_tab_active + 1, ex_tab_count);
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
}
static void ex_tab_close_active(void)
{
    if (ex_tab_count <= 1) { ex_request_window_close(); return; }
    int t = ex_tab_active;
    ex_tab_save_last_closed(t);
    char closed[128];
    ex_copy(closed, 128, ex_tab_path[t]);
    for (int i = t; i < ex_tab_count - 1; i++)
        ex_tab_copy_data(i, i + 1);
    ex_tab_count--;
    if (ex_tab_active >= ex_tab_count) ex_tab_active = ex_tab_count - 1;
    ex_tab_load_hist();
    ex_copy(ex_path, 96, ex_hist[ex_hist_i >= 0 ? ex_hist_i : 0]);
    ex_path_save();
    ex_sel = -1; ex_page = 0;
    ex_scan();
    klog("wm: explorer tab close %d", ex_tab_count);
    serial_write("explorer: tab close ");
    serial_write(closed[0] ? closed : "C:\\");
    serial_write(" remaining=");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write("\n");
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
}
static void ex_tab_close_tab(int t)
{
    if (t < 0 || t >= ex_tab_count) return;
    if (ex_tab_count <= 1) { ex_request_window_close(); return; }
    if (t != ex_tab_active) ex_tab_switch_to(t);
    ex_tab_close_active();
}
static void ex_tab_reopen_last(void)
{
    if (!ex_last_closed_valid) {
        serial_write("explorer: tab reopen none\n");
        return;
    }
    if (ex_tab_count >= 4) {
        serial_write("explorer: tab reopen refused full\n");
        return;
    }
    ex_tab_sync_hist();
    int t = ex_tab_count++;
    ex_tab_active = t;
    ex_copy(ex_tab_path[t], 128, ex_last_closed_path);
    ex_tab_hist_n[t] = ex_last_closed_hist_n;
    ex_tab_hist_i[t] = ex_last_closed_hist_i;
    for (int i = 0; i < 16; i++)
        ex_copy(ex_tab_hist[t][i], 96, ex_last_closed_hist[i]);
    ex_tab_load_hist();
    ex_copy(ex_path, 96, ex_last_closed_path);
    ex_path_save();
    ex_sel = -1; ex_page = 0;
    ex_scan();
    ex_last_closed_valid = 0;
    serial_write("explorer: tab reopen ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write(" count=");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write("\n");
    klog("wm: explorer tab reopen %s count=%d", ex_path, ex_tab_count);
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
}

static void ex_buf_str(char *buf, int *n, const char *s, int cap)
{
    while (*s && *n < cap - 1) buf[(*n)++] = *s++;
}

static void ex_buf_dec(char *buf, int *n, unsigned v, int cap)
{
    char tmp[12]; int d = 0;
    do { tmp[d++] = (char)('0' + v % 10); v /= 10; } while (v != 0);
    while (d > 0 && *n < cap - 1) buf[(*n)++] = tmp[--d];
}

static void ex_tabs_append(char *buf, int *n, int cap)
{
    for (int inst = 0; inst < 2; inst++) {
        struct ex_saved_tabset *s = &ex_saved_tabs[inst];
        if (!s->valid) continue;
        ex_buf_str(buf, n, "i", cap);
        ex_buf_dec(buf, n, (unsigned)inst, cap);
        ex_buf_str(buf, n, "tabs=", cap);
        ex_buf_dec(buf, n, (unsigned)s->count, cap);
        ex_buf_str(buf, n, "/", cap);
        ex_buf_dec(buf, n, (unsigned)s->active, cap);
        ex_buf_str(buf, n, "\n", cap);
        for (int i = 0; i < s->count; i++) {
            ex_buf_str(buf, n, "i", cap);
            ex_buf_dec(buf, n, (unsigned)inst, cap);
            ex_buf_str(buf, n, "tab", cap);
            ex_buf_dec(buf, n, (unsigned)i, cap);
            ex_buf_str(buf, n, "=", cap);
            ex_buf_str(buf, n, s->path[i], cap);
            ex_buf_str(buf, n, "\n", cap);
            ex_buf_str(buf, n, "i", cap);
            ex_buf_dec(buf, n, (unsigned)inst, cap);
            ex_buf_str(buf, n, "tab", cap);
            ex_buf_dec(buf, n, (unsigned)i, cap);
            ex_buf_str(buf, n, "hn=", cap);
            ex_buf_dec(buf, n, (unsigned)s->hist_n[i], cap);
            ex_buf_str(buf, n, "\n", cap);
            ex_buf_str(buf, n, "i", cap);
            ex_buf_dec(buf, n, (unsigned)inst, cap);
            ex_buf_str(buf, n, "tab", cap);
            ex_buf_dec(buf, n, (unsigned)i, cap);
            ex_buf_str(buf, n, "hi=", cap);
            ex_buf_dec(buf, n, (unsigned)s->hist_i[i], cap);
            ex_buf_str(buf, n, "\n", cap);
            for (int j = 0; j < s->hist_n[i]; j++) {
                ex_buf_str(buf, n, "i", cap);
                ex_buf_dec(buf, n, (unsigned)inst, cap);
                ex_buf_str(buf, n, "tab", cap);
                ex_buf_dec(buf, n, (unsigned)i, cap);
                ex_buf_str(buf, n, "h", cap);
                ex_buf_dec(buf, n, (unsigned)j, cap);
                ex_buf_str(buf, n, "=", cap);
                ex_buf_str(buf, n, s->hist[i][j], cap);
                ex_buf_str(buf, n, "\n", cap);
            }
        }
    }
}

static void ex_path_save(void)
{
    if (!ex_saved_tabs_loaded) ex_saved_tabs_parse_file();
    ex_tabs_save_live(ex_cur_inst);
    /* A path change keeps the active view mode (Détails/Tuiles) across
     * folders, adopts that folder's sort/options, then records the current
     * state under it. View/sort clicks keep the same path. */
    if (!ex_last_valid || strcmp(ex_last_path, ex_path) != 0) {
        ex_meta_apply(ex_path);
        serial_write("wm: explorer keep view ");
        serial_write_dec((uint64_t)ex_view);
        serial_write("\n");
    }
    ex_meta_store(ex_path);
    if (!ex_last_valid || strcmp(ex_last_path, ex_path) != 0)
        ex_quick_add(ex_path);
    ex_last_valid = 1;
    ex_copy(ex_last_path, (int)sizeof ex_last_path, ex_path);

    static char buf[32768];
    int n = 0;
    int cap = (int)sizeof buf;
    ex_buf_str(buf, &n, "path=", cap);
    ex_buf_str(buf, &n, ex_path, cap);
    ex_buf_str(buf, &n, "\nview=", cap);
    ex_buf_dec(buf, &n, (unsigned)(ex_view < 0 ? 0 : (ex_view > 3 ? 3 : ex_view)), cap);
    ex_buf_str(buf, &n, "\nsort=", cap);
    ex_buf_dec(buf, &n, (unsigned)(ex_sort_col < 0 ? 0 : (ex_sort_col > 3 ? 3 : ex_sort_col)), cap);
    ex_buf_str(buf, &n, "\nasc=", cap);
    ex_buf_dec(buf, &n, (unsigned)(ex_sort_asc ? 1 : 0), cap);
    ex_buf_str(buf, &n, "\n", cap);
    for (int i = 0; i < ex_fmeta_n; i++) {
        ex_buf_str(buf, &n, "f|", cap);
        ex_buf_dec(buf, &n, ex_fmeta[i].view, cap);
        ex_buf_str(buf, &n, "|", cap);
        ex_buf_dec(buf, &n, ex_fmeta[i].sort, cap);
        ex_buf_str(buf, &n, "|", cap);
        ex_buf_dec(buf, &n, ex_fmeta[i].asc, cap);
        ex_buf_str(buf, &n, "|", cap);
        ex_buf_str(buf, &n, ex_fmeta[i].path, cap);
        ex_buf_str(buf, &n, "\n", cap);
        if (ex_fmeta[i].show_ext != 1 || ex_fmeta[i].show_hidden != 0) {
            ex_buf_str(buf, &n, "x|", cap);
            ex_buf_dec(buf, &n, ex_fmeta[i].show_ext, cap);
            ex_buf_str(buf, &n, "|", cap);
            ex_buf_dec(buf, &n, ex_fmeta[i].show_hidden, cap);
            ex_buf_str(buf, &n, "|", cap);
            ex_buf_str(buf, &n, ex_fmeta[i].path, cap);
            ex_buf_str(buf, &n, "\n", cap);
        }
    }
    for (int i = 0; i < ex_quick_n; i++) {
        ex_buf_str(buf, &n, "q|", cap);
        ex_buf_str(buf, &n, ex_quick[i], cap);
        ex_buf_str(buf, &n, "\n", cap);
    }
    ex_tabs_append(buf, &n, cap);
    buf[n] = '\0';
    state_save(EX_STATE, buf, n);
}

static int ex_path_restore(void)
{
    static char buf[32768];
    int len = state_load(EX_STATE, buf, (int)sizeof buf - 1);
    if (len <= 0) return 0;
    char p[96]; int pn = 0, have_path = 0;
    int gview = ex_view, gsort = 0, gasc = 1;
    ex_fmeta_n = 0;
    ex_quick_n = 0;
    int pos = 0;
    while (pos < len) {
        int e = pos;
        while (e < len && buf[e] != '\n' && buf[e] != '\r') e++;
        int ll = e - pos;
        const char *line = buf + pos;
        if (ll >= 5 && strncmp(line, "path=", 5) == 0) {
            int k = 5;
            pn = 0;
            while (k < ll && pn < 95) p[pn++] = line[k++];
            have_path = 1;
        } else if (ll >= 5 && strncmp(line, "view=", 5) == 0) {
            gview = line[5] - '0';
            if (gview < 0 || gview > 3) gview = 0;
        } else if (ll >= 5 && strncmp(line, "sort=", 5) == 0) {
            gsort = line[5] - '0';
            if (gsort < 0 || gsort > 3) gsort = 0;
        } else if (ll >= 4 && strncmp(line, "asc=", 4) == 0) {
            gasc = line[4] == '0' ? 0 : 1;
        } else if (ll >= 3 && line[0] == 'q' && line[1] == '|') {
            if (ex_quick_n < 8) {
                int k = 2, o = 0;
                while (k < ll && o < 95) ex_quick[ex_quick_n][o++] = line[k++];
                ex_quick[ex_quick_n][o] = '\0';
                if (o > 0) ex_quick_n++;
            }
        } else if (ll >= 8 && line[0] == 'f' && line[1] == '|' &&
                   line[3] == '|' && line[5] == '|' && line[7] == '|') {
            if (ex_fmeta_n < EX_FMETA_MAX) {
                struct ex_fmeta *m = &ex_fmeta[ex_fmeta_n++];
                m->view = (unsigned char)(line[2] - '0');
                m->sort = (unsigned char)(line[4] - '0');
                m->asc = (unsigned char)(line[6] == '0' ? 0 : 1);
                m->show_ext = 1;
                m->show_hidden = 0;
                if (m->view > 3) m->view = 0;
                if (m->sort > 3) m->sort = 0;
                int k = 8, o = 0;
                while (k < ll && o < (int)sizeof m->path - 1)
                    m->path[o++] = line[k++];
                m->path[o] = '\0';
            }
        } else if (ll >= 6 && line[0] == 'x' && line[1] == '|' && line[3] == '|') {
            struct ex_fmeta *m = NULL;
            char xp[72]; int xo = 0, k = 6;
            while (k < ll && xo < (int)sizeof xp - 1) xp[xo++] = line[k++];
            xp[xo] = '\0';
            m = ex_meta_find(xp);
            if (m == NULL) {
                if (ex_fmeta_n < EX_FMETA_MAX) {
                    m = &ex_fmeta[ex_fmeta_n++];
                    ex_copy(m->path, (int)sizeof m->path, xp);
                    m->view = 0; m->sort = 0; m->asc = 1;
                    m->show_ext = 1; m->show_hidden = 0;
                }
            }
            if (m != NULL) {
                m->show_ext = (unsigned char)(line[2] == '0' ? 0 : 1);
                m->show_hidden = (unsigned char)(line[4] == '0' ? 0 : 1);
            }
        }
        pos = e;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;
    }
    if (!have_path) return 0;
    p[pn] = '\0';
    if (ex_quick_n > 0) {
        serial_write("explorer: quick restored ");
        serial_write_dec((uint64_t)ex_quick_n);
        serial_write("\n");
    }
    ex_copy(ex_path, (int)sizeof ex_path, p);
    struct ex_fmeta *m = ex_meta_find(ex_path);
    if (m != NULL) {
        ex_view = m->view;
        ex_sort_col = m->sort;
        ex_sort_asc = m->asc ? 1 : 0;
        ex_show_ext = m->show_ext ? 1 : 0;
        ex_show_hidden = m->show_hidden ? 1 : 0;
    } else {
        ex_view = gview;
        ex_sort_col = gsort;
        ex_sort_asc = gasc;
        ex_show_ext = 1;
        ex_show_hidden = 0;
    }
    ex_last_valid = 1;
    ex_copy(ex_last_path, (int)sizeof ex_last_path, ex_path);
    serial_write("wm: explorer restored path ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write(" view ");
    serial_write_dec((uint64_t)ex_view);
    serial_write(" sort ");
    serial_write_dec((uint64_t)ex_sort_col);
    serial_write(" asc ");
    serial_write_dec((uint64_t)ex_sort_asc);
    serial_write(" ext ");
    serial_write_dec((uint64_t)ex_show_ext);
    serial_write(" hidden ");
    serial_write_dec((uint64_t)ex_show_hidden);
    serial_write("\n");
    return 1;
}

static int ex_read_uint_str(const char **pp, int *out)
{
    const char *p = *pp;
    if (*p < '0' || *p > '9') return 0;
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        if (v < 1000000) v = v * 10 + (*p - '0');
        p++;
    }
    *pp = p;
    *out = v;
    return 1;
}

static int ex_saved_tabs_parse_file(void)
{
    ex_saved_tabs_loaded = 1;
    for (int inst = 0; inst < 2; inst++) {
        struct ex_saved_tabset *s = &ex_saved_tabs[inst];
        s->valid = 0; s->count = 1; s->active = 0;
        for (int i = 0; i < 4; i++) {
            s->path[i][0] = '\0';
            s->hist_n[i] = 0; s->hist_i[i] = 0;
            for (int j = 0; j < 16; j++) s->hist[i][j][0] = '\0';
        }
    }
    static char rbuf[32768];
    int len = state_load(EX_STATE, rbuf, (int)sizeof rbuf - 1);
    if (len <= 0) return 0;
    int pos = 0;
    while (pos < len) {
        int e = pos;
        while (e < len && rbuf[e] != '\n' && rbuf[e] != '\r') e++;
        int ll = e - pos;
        if (ll > 250) ll = 250;
        char line[256];
        for (int i = 0; i < ll; i++) line[i] = rbuf[pos + i];
        line[ll] = '\0';
        const char *p = line;
        if (p[0] == 'i' && (p[1] == '0' || p[1] == '1')) {
            int inst = p[1] - '0';
            p += 2;
            struct ex_saved_tabset *s = &ex_saved_tabs[inst];
            if (strncmp(p, "tabs=", 5) == 0) {
                p += 5;
                int cnt = 0, act = 0;
                if (ex_read_uint_str(&p, &cnt) && *p == '/') {
                    p++;
                    if (ex_read_uint_str(&p, &act)) {
                        s->count = cnt; s->active = act; s->valid = 1;
                    }
                }
            } else if (strncmp(p, "tab", 3) == 0) {
                p += 3;
                int tab = -1;
                if (!ex_read_uint_str(&p, &tab) || tab < 0 || tab > 3) {
                    /* ignore malformed tab line */
                } else if (*p == '=') {
                    ex_copy(s->path[tab], 128, p + 1);
                } else if (*p == 'h') {
                    p++;
                    if (p[0] == 'n' && p[1] == '=') {
                        p += 2;
                        int v = 0;
                        if (ex_read_uint_str(&p, &v)) s->hist_n[tab] = v;
                    } else if (p[0] == 'i' && p[1] == '=') {
                        p += 2;
                        int v = 0;
                        if (ex_read_uint_str(&p, &v)) s->hist_i[tab] = v;
                    } else {
                        int j = -1;
                        if (ex_read_uint_str(&p, &j) && j >= 0 && j < 16 && *p == '=')
                            ex_copy(s->hist[tab][j], 96, p + 1);
                    }
                }
            }
        }
        pos = e;
        while (pos < len && (rbuf[pos] == '\n' || rbuf[pos] == '\r')) pos++;
    }
    int any = 0;
    for (int inst = 0; inst < 2; inst++) {
        struct ex_saved_tabset *s = &ex_saved_tabs[inst];
        if (!s->valid) continue;
        any = 1;
        if (s->count < 1) s->count = 1;
        if (s->count > 4) s->count = 4;
        if (s->active < 0) s->active = 0;
        if (s->active >= s->count) s->active = s->count - 1;
        for (int i = 0; i < s->count; i++) {
            int hn = s->hist_n[i];
            if (hn < 0) hn = 0;
            if (hn > 16) hn = 16;
            if (hn <= 0) {
                ex_copy(s->hist[i][0], 96, s->path[i]);
                hn = 1;
                s->hist_i[i] = 0;
            }
            s->hist_n[i] = hn;
            int hi = s->hist_i[i];
            if (hi < 0 || hi >= hn) hi = hn - 1;
            s->hist_i[i] = hi;
        }
    }
    return any;
}

static int ex_saved_tabs_apply(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    if (!ex_saved_tabs_loaded) ex_saved_tabs_parse_file();
    struct ex_saved_tabset *s = &ex_saved_tabs[inst];
    if (!s->valid) return 0;
    ex_tab_count = s->count;
    ex_tab_active = s->active;
    for (int i = 0; i < 4; i++) {
        ex_copy(ex_tab_path[i], 128, i < s->count ? s->path[i] : "");
        ex_tab_hist_n[i] = i < s->count ? s->hist_n[i] : 0;
        ex_tab_hist_i[i] = i < s->count ? s->hist_i[i] : -1;
        for (int j = 0; j < 16; j++)
            ex_copy(ex_tab_hist[i][j], 96, (i < s->count && j < s->hist_n[i]) ? s->hist[i][j] : "");
    }
    ex_copy(ex_path, (int)sizeof ex_path, ex_tab_path[ex_tab_active]);
    ex_hist_n = ex_tab_hist_n[ex_tab_active];
    ex_hist_i = ex_tab_hist_i[ex_tab_active];
    if (ex_hist_n <= 0 || ex_hist_i < 0 || ex_hist_i >= ex_hist_n) {
        ex_copy(ex_hist[0], 96, ex_path);
        ex_hist_n = 1; ex_hist_i = 0;
    }
    for (int i = 0; i < ex_hist_n; i++)
        ex_copy(ex_hist[i], 96, ex_tab_hist[ex_tab_active][i]);
    ex_tab_drag_from = -1; ex_tab_drag_active = 0; ex_tab_drag_target = -1;
    serial_write("explorer: tabs restored ");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write(" active ");
    serial_write_dec((uint64_t)(ex_tab_active + 1));
    serial_write("\n");
    for (int i = 0; i < ex_tab_count; i++) {
        serial_write("explorer: tab restored ");
        serial_write_dec((uint64_t)(i + 1));
        serial_write(" ");
        serial_write(ex_tab_path[i][0] ? ex_tab_path[i] : "C:\\");
        serial_write("\n");
    }
    klog("wm: explorer tabs restored %d active %d", ex_tab_count, ex_tab_active + 1);
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
    return 1;
}

static int ex_restore_one(const char *trashpath);
static void ex_trash_meta_remove(const char *trashpath);
static void ex_empty_prompt(void);

static void ex_enter(int row)
{
    if (row < 0 || row >= ex_count)
        return;
    struct ex_row *r = &ex_rows[row];
    if (r->dir) {
        ex_filters_reset(); ex_search_edit = 0;
        ex_copy(ex_path, (int)sizeof ex_path, r->full);
        ex_hist_push(ex_path);
        ex_path_save();
        ex_sel = -1;
        ex_page = 0;
        serial_write("wm: explorer enter ");
        serial_write(ex_path);
        serial_write("\n");
        ex_scan();
        serial_write("wm: explorer rows ");
        serial_write_dec((uint64_t)ex_count);
        serial_write("\n");
        return;
    }
    if (strcmp(ex_path, tr("recycle_bin")) == 0) {
        ex_restore_one(r->full);
        ex_scan();
        return;
    }
    ex_open_file(r->full);
}

static int ex_undo_type = 0; /* 0 none,1 rename,2 move,3 recycle */
static int ex_openwith = 0;
static char ex_openwith_file[128];
static char ex_undo_a[128];
static char ex_undo_b[128];

static void ex_dlg_open(int kind)
{
    ex_dlg = kind;
    ex_input_len = 0;
    ex_input[0] = '\0';
    ex_input_fresh = 1;
    ex_rename_ext[0] = '\0';
    if (kind == 1) {
        ex_copy(ex_input, (int)sizeof ex_input, tr("new_folder"));
        ex_input_len = ex_len(ex_input);
    } else if (kind == 3) {
        ex_copy(ex_input, (int)sizeof ex_input, "Nouveau document texte.txt");
        ex_input_len = ex_len(ex_input);
    } else if (kind == 2 && ex_sel >= 0) {
        int nsel = 0;
        for (int i = 0; i < ex_count && i < EX_MAX; i++)
            if (ex_selected[i]) nsel++;
        ex_batch_rename = nsel > 1 ? nsel : 0;
        ex_copy(ex_input, (int)sizeof ex_input, ex_rows[ex_sel].name);
        int cut = -1;
        for (int k = 0; ex_input[k]; k++) if (ex_input[k] == '.') cut = k;
        if (!ex_rows[ex_sel].dir && cut > 0) {
            int el = 0;
            while (ex_input[cut + el] && el < (int)sizeof ex_rename_ext - 1) {
                ex_rename_ext[el] = ex_input[cut + el];
                el++;
            }
            ex_rename_ext[el] = '\0';
            ex_input[cut] = '\0';
        }
        if (ex_batch_rename) {
            serial_write("wm: explorer batch rename dialog count=");
            serial_write_dec((uint64_t)ex_batch_rename);
            serial_write("\n");
        } else if (ex_rename_ext[0]) {
            serial_write("wm: explorer rename ext preserved ");
            serial_write(ex_rename_ext);
            serial_write("\n");
        }
        ex_input_len = ex_len(ex_input);
    }
    klog("wm: explorer dialog %s", kind == 1 ? "new folder" : "rename");
}

static int ex_name_invalid(const char *nm)
{
    if (nm == NULL || nm[0] == '\0') return 1;
    int only_space = 1, has_dot_only = 1;
    for (int i = 0; nm[i]; i++) {
        unsigned char c = (unsigned char)nm[i];
        if (c < 32 || c == 127) return 1;
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
            c == '\\' || c == '|' || c == '?' || c == '*') return 1;
        if (c != ' ') only_space = 0;
        if (c != '.') has_dot_only = 0;
    }
    if (only_space || has_dot_only) return 1;
    return 0;
}

static int ex_name_empty(const char *nm)
{
    if (nm == NULL) return 1;
    for (int i = 0; nm[i]; i++)
        if (nm[i] != ' ' && nm[i] != '\t') return 0;
    return 1;
}

static void ex_dialog_commit(void)
{
    if (ex_dlg == 2) {
        if (ex_name_empty(ex_input)) {
            ex_status_error(tr("nom_vide"));
            serial_write("wm: explorer rename refused name= reason=empty\n");
            klog("wm: explorer rename refused empty");
            ex_dlg = 0; ex_batch_rename = 0;
            return;
        }
        if (ex_name_invalid(ex_input)) {
            ex_status_error(tr("nom_invalide"));
            serial_write("wm: explorer rename refused name=");
            serial_write(ex_input);
            serial_write(" reason=invalid\n");
            klog("wm: explorer rename refused invalid char");
            ex_dlg = 0; ex_batch_rename = 0;
            return;
        }
    }
    if (ex_input_len == 0) {
        ex_dlg = 0;
        return;
    }

    char full[128], target[128];
    ex_join(full, (int)sizeof full, ex_path, ex_input);

    if (ex_dlg == 1) {
        int64_t r = vfs_mkdir(full);
        if (r == 0) {
            ex_status_set(tr("dossier_cree"));
            klog("wm: explorer mkdir %s", full);
            disk_save();
            ex_scan();
        } else {
            ex_status_set(r == WC_EEXIST ? tr("ce_nom_existe_deja") :
                          r == WC_ENOSPC ? tr("memoire_pleine") :
                          tr("creation_impossible"));
            klog("wm: explorer mkdir refused %d", (int)r);
        }
    } else if (ex_dlg == 3) {
        /* number the file if it already exists */
        if (vfs_exists(full)) {
            char base[96]; ex_copy(base, (int)sizeof base, ex_input);
            /* strip .txt */
            int bl = ex_len(base);
            if (bl > 4 && base[bl-4]=='.' && base[bl-3]=='t' && base[bl-2]=='x' && base[bl-1]=='t') base[bl-4]='\0';
            for (int n = 2; n < 100; n++) {
                char cand[128];
                /* build base (n).txt */
                int ci = 0;
                for (int q = 0; base[q] && ci < 100; q++) cand[ci++] = base[q];
                cand[ci++] = ' ';
                cand[ci++] = '(';
                if (n >= 10) cand[ci++] = (char)('0' + n / 10);
                cand[ci++] = (char)('0' + n % 10);
                cand[ci++] = ')';
                const char *ext = ".txt";
                for (int q = 0; ext[q]; q++) cand[ci++] = ext[q];
                cand[ci] = '\0';
                ex_join(full, (int)sizeof full, ex_path, cand);
                if (!vfs_exists(full)) break;
            }
        }
        int64_t fd = vfs_open_flags(full, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd >= 0) {
            vfs_close(fd);
            ex_status_set(tr("Fichier cree"));
            klog("wm: explorer new text file %s", full);
            disk_save();
            ex_scan();
            /* open in notepad */
            extern void desktop_open_note(const char *path);
            desktop_open_note(full);
        } else {
            ex_status_set(tr("Creation impossible"));
            klog("wm: explorer new text file refused");
        }
    } else if (ex_dlg == 2 && ex_sel >= 0 && ex_batch_rename > 1) {
        int nsel = 0;
        for (int i = 0; i < ex_count && i < EX_MAX; i++)
            if (ex_selected[i]) nsel++;
        if (nsel > 1) {
            char base[52];
            ex_copy(base, (int)sizeof base, ex_input);
            int ok = 0, fail = 0;
            int ordinal = 0;
            explorer_history_record_batch_begin(EX_H_RENAME);
            for (int i = 0; i < ex_count && i < EX_MAX; i++) {
                if (!ex_selected[i]) continue;
                ordinal++;
                char oldf[128];
                ex_copy(oldf, (int)sizeof oldf, ex_rows[i].full);
                /* Preserve the extension of each file; folders have none. */
                const char *ext = "";
                if (!ex_rows[i].dir) {
                    const char *dot = 0;
                    for (const char *q = ex_rows[i].name; *q; q++)
                        if (*q == '.') dot = q;
                    if (dot && dot > ex_rows[i].name) ext = dot;
                }
                char nm[128]; int ni = 0;
                for (int k = 0; base[k] && ni < 90; k++) nm[ni++] = base[k];
                char num[12]; int nn = 0; int v = ordinal;
                if (v == 0) num[nn++] = '0';
                while (v > 0) { num[nn++] = (char)('0' + v % 10); v /= 10; }
                while (nn > 0 && ni < 100) nm[ni++] = num[--nn];
                for (int k = 0; ext[k] && ni < 120; k++) nm[ni++] = ext[k];
                nm[ni] = '\0';
                char newf[128];
                ex_join(newf, (int)sizeof newf, ex_path, nm);
                int64_t r = vfs_rename(oldf, newf);
                if (r == 0) {
                    ok++;
                    klog("wm: explorer rename %s -> %s", oldf, newf);
                    explorer_history_record_batch_add(oldf, newf);
                    serial_write("wm: explorer rename ");
                    serial_write(oldf); serial_write(" -> "); serial_write(newf);
                    serial_write("\n");
                } else {
                    fail++;
                    klog("wm: explorer rename refused %d", (int)r);
                    serial_write("explorer: batch rename refused name=");
                    serial_write(ex_rows[i].name);
                    serial_write(" code="); serial_write_dec((uint64_t)(-r));
                    serial_write("\n");
                }
            }
            explorer_history_record_batch_commit();
            if (ok > 0) {
                ex_status_set(ok > 1 ? tr("Elements renommes") : tr("renomme"));
                disk_save();
            } else {
                ex_status_set(tr("Renommage impossible"));
            }
            serial_write("explorer: batch rename count=");
            serial_write_dec((uint64_t)ok);
            serial_write(" base=");
            serial_write(base);
            serial_write(" failed=");
            serial_write_dec((uint64_t)fail);
            serial_write("\n");
            for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
            ex_sel = -1;
            ex_sel_anchor = -1;
            ex_scan();
        }
    } else if (ex_dlg == 2 && ex_sel >= 0) {
        char nm[128];
        ex_copy(nm, (int)sizeof nm, ex_input);
        if (ex_rename_ext[0]) {
            int nl = ex_len(nm), el = ex_len(ex_rename_ext);
            int has = nl >= el && strcmp(nm + nl - el, ex_rename_ext) == 0;
            if (!has && nl + el < (int)sizeof nm) {
                for (int k = 0; k < el; k++) nm[nl + k] = ex_rename_ext[k];
                nm[nl + el] = '\0';
            }
        }
        ex_join(target, (int)sizeof target, ex_path, nm);
        int64_t r = vfs_rename(ex_rows[ex_sel].full, target);
        if (r == 0) {
            ex_status_set(tr("renomme"));
            klog("wm: explorer rename %s -> %s", ex_rows[ex_sel].full, target);
            explorer_history_record(EX_H_RENAME, ex_rows[ex_sel].full, target);
            disk_save();
            ex_scan();
        } else {
            ex_status_error(r == WC_EPERM ? tr("element_protege") :
                            r == WC_EEXIST ? tr("ce_nom_existe_deja") :
                            r == WC_EBUSY ? tr("Fichier en cours d'utilisation") :
                            tr("Renommage impossible"));
            klog("wm: explorer rename refused %d", (int)r);
            serial_write("wm: explorer rename refused name=");
            serial_write(target);
            serial_write(" reason=");
            serial_write(r == WC_EEXIST ? "exists" : r == WC_EPERM ? "protected" :
                         r == WC_EBUSY ? "busy" : "refused");
            serial_write("\n");
        }
    }
    ex_dlg = 0;
    ex_batch_rename = 0;
}

static void ex_new_folder(void)
{
    ex_dlg_open(1);
    klog("wm: explorer new folder\n");
}

static void ex_new_text_file(void)
{
    ex_dlg_open(3);
}

/* Empty-area context menu: create the item immediately with a unique default
 * name, then edit that name in its own list row (Windows' inline rename). */
static void ex_inline_commit(void)
{
    if (!ex_inline) return;
    char full[128], target[128];
    ex_copy(full, (int)sizeof full, ex_inline_full);
    ex_inline_buf[ex_inline_len] = '\0';
    int empty = ex_name_empty(ex_inline_buf);
    int changed = !empty && strcmp(ex_inline_buf, ex_inline_orig) != 0;
    if (empty) {
        ex_status_error(tr("nom_vide"));
        serial_write("wm: explorer rename refused name= reason=empty\n");
        klog("wm: explorer inline rename refused empty");
        changed = 0;
    } else if (changed && ex_name_invalid(ex_inline_buf)) {
        ex_status_error(tr("nom_invalide"));
        serial_write("wm: explorer rename refused name=");
        serial_write(ex_inline_buf); serial_write(" reason=invalid\n");
        klog("wm: explorer inline rename refused invalid char");
        changed = 0;
    }
    if (changed) {
        ex_join(target, (int)sizeof target, ex_path, ex_inline_buf);
        int64_t r = vfs_rename(full, target);
        if (r == 0) {
            klog("wm: explorer rename %s -> %s", full, target);
            explorer_history_record(EX_H_RENAME, full, target);
            ex_status_set(tr("renomme"));
            disk_save();
        } else {
            ex_status_error(r == WC_EEXIST ? tr("ce_nom_existe_deja") :
                            r == WC_EPERM ? tr("element_protege") :
                            tr("Renommage impossible"));
            serial_write("wm: explorer rename refused name=");
            serial_write(ex_inline_buf);
            serial_write(" reason=");
            serial_write(r == WC_EEXIST ? "exists" : r == WC_EPERM ? "protected" : "refused");
            serial_write("\n");
            klog("wm: explorer inline rename refused %d", (int)r);
            changed = 0;
        }
    }
    ex_inline = 0;
    ex_scan();
    char want[128];
    ex_join(want, (int)sizeof want, ex_path,
            changed ? ex_inline_buf : ex_inline_orig);
    for (int i = 0; i < ex_count; i++) {
        if (strcmp(ex_rows[i].full, want) == 0) {
            ex_sel = i;
            ex_selected[i] = 1;
            break;
        }
    }
    klog("wm: explorer inline commit %s", changed ? ex_inline_buf : ex_inline_orig);
}

static void ex_inline_create(int is_dir)
{
    const char *base = is_dir ? tr("Nouveau dossier") : tr("Nouveau document texte");
    const char *ext = is_dir ? "" : ".txt";
    char name[52], full[128];
    int made = 0;
    for (int n = 1; n < 100 && !made; n++) {
        int p = 0;
        for (const char *q = base; *q && p < 38; q++) name[p++] = *q;
        if (n > 1) {
            name[p++] = ' ';
            name[p++] = '(';
            if (n >= 10) name[p++] = (char)('0' + (n / 10) % 10);
            name[p++] = (char)('0' + n % 10);
            name[p++] = ')';
        }
        for (const char *q = ext; *q && p < 50; q++) name[p++] = *q;
        name[p] = '\0';
        ex_join(full, (int)sizeof full, ex_path, name);
        if (vfs_exists(full)) continue;
        if (is_dir) {
            if (vfs_mkdir(full) == 0) made = 1;
        } else {
            int64_t fd = vfs_open_flags(full, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (fd >= 0) { vfs_close(fd); made = 1; }
        }
    }
    if (!made) {
        ex_status_set(tr("creation_impossible"));
        klog("wm: explorer new item refused");
        return;
    }
    ex_inline_is_dir = is_dir;
    ex_copy(ex_inline_orig, (int)sizeof ex_inline_orig, name);
    ex_copy(ex_inline_full, (int)sizeof ex_inline_full, full);
    ex_copy(ex_inline_buf, (int)sizeof ex_inline_buf, name);
    ex_inline_len = ex_len(name);
    ex_inline_fresh = 1;
    ex_inline = 1;
    ex_sel = -1;
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    ex_scan();
    for (int i = 0; i < ex_count; i++) {
        if (strcmp(ex_rows[i].full, full) == 0) {
            ex_sel = i;
            ex_sel_anchor = i;
            ex_selected[i] = 1;
            break;
        }
    }
    ex_status_set(is_dir ? tr("dossier_cree") : tr("Fichier cree"));
    if (is_dir) klog("wm: explorer mkdir %s", full);
    else klog("wm: explorer new text file %s", full);
    disk_save();
    klog("wm: explorer inline edit %s", name);
}

static void ex_open_with(int idx)
{
    if (idx < 0 || idx >= ex_count) return;
    ex_copy(ex_openwith_file, (int)sizeof ex_openwith_file, ex_rows[idx].full);
    ex_status_set(tr("Choisir une application"));
    desktop_open_with_dialog(ex_openwith_file, 0);
}

static void ex_ext_of(const char *path, char *out, int cap)
{
    int i = 0, last = -1;
    while (path[i]) { if (path[i] == '.') last = i; i++; }
    out[0] = '\0';
    if (last < 0) return;
    int j = 0;
    for (int k = last; path[k] && j < cap - 1; k++) out[j++] = path[k];
    out[j] = '\0';
}

#define EX_ASSOC_MAX 32
struct ex_assoc_kv { char ext[16]; int app; };
static const char *const ex_assoc_names[4] = {
    "Bloc-notes", "Paint", "Photos", "Éditeur du terminal"
};
static const char *const ex_assoc_keys[4] = { "note", "paint", "photos", "terminal" };

static void ex_assoc_norm(const char *ext, char *out, int cap)
{
    int i = 0, o = 0;
    if (!ext) { if (cap > 0) out[0] = '\0'; return; }
    while (ext[i] == '.') i++;
    while (ext[i] && o < cap - 1) {
        char c = ext[i++];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '=') break;
        out[o++] = c;
    }
    out[o] = '\0';
}

static int ex_assoc_parse_app(const char *v)
{
    while (*v == ' ' || *v == '\t') v++;
    char tmp[48]; int n = 0;
    while (*v && *v != '\r' && *v != '\n' && n < 47) tmp[n++] = *v++;
    while (n > 0 && (tmp[n-1] == ' ' || tmp[n-1] == '\t')) n--;
    tmp[n] = '\0';
    if (n == 0) return -1;
    if (n == 1 && tmp[0] >= '0' && tmp[0] <= '3') return tmp[0] - '0';
    for (int i = 0; i < 4; i++)
        if (strcmp(tmp, ex_assoc_names[i]) == 0 || strcmp(tmp, ex_assoc_keys[i]) == 0)
            return i;
    if (strcmp(tmp, "WordPad") == 0) return 0;
    return -1;
}

static int ex_assoc_read(struct ex_assoc_kv *ents, int max)
{
    char buf[2048];
    int len = state_load("/assoc.ini", buf, (int)sizeof buf);
    if (len < 0) return 0;
    buf[len] = '\0';
    int n = 0, li = 0;
    char line[96];
    for (int i = 0; ; i++) {
        if (buf[i] == '\n' || buf[i] == '\0') {
            line[li] = '\0';
            li = 0;
            char *eq = 0;
            for (int k = 0; line[k]; k++) if (line[k] == '=') { eq = &line[k]; break; }
            if (eq) {
                *eq = '\0';
                char ext[16]; ex_assoc_norm(line, ext, (int)sizeof ext);
                int app = ex_assoc_parse_app(eq + 1);
                if (ext[0] && app >= 0) {
                    int found = -1;
                    for (int k = 0; k < n; k++)
                        if (strcmp(ents[k].ext, ext) == 0) { found = k; break; }
                    if (found >= 0) ents[found].app = app;
                    else if (n < max) {
                        int el = 0;
                        while (ext[el] && el < 15) { ents[n].ext[el] = ext[el]; el++; }
                        ents[n].ext[el] = '\0';
                        ents[n].app = app;
                        n++;
                    }
                }
            }
            if (buf[i] == '\0') break;
            continue;
        }
        if (buf[i] != '\r' && li < 94) line[li++] = buf[i];
    }
    return n;
}

static void ex_assoc_write(struct ex_assoc_kv *ents, int n)
{
    char out[2048]; int on = 0;
    for (int i = 0; i < n; i++) {
        int app = ents[i].app;
        if (app < 0 || app > 3) continue;
        const char *ext = ents[i].ext;
        const char *nm = ex_assoc_names[app];
        for (int k = 0; ext[k] && on < (int)sizeof out - 64; k++) out[on++] = ext[k];
        out[on++] = '=';
        for (int k = 0; nm[k] && on < (int)sizeof out - 2; k++) out[on++] = nm[k];
        out[on++] = '\n';
    }
    out[on] = '\0';
    state_save("/assoc.ini", out, on);
}

static int ex_assoc_load(const char *ext)
{
    char key[16]; ex_assoc_norm(ext, key, (int)sizeof key);
    if (!key[0]) return -1;
    struct ex_assoc_kv ents[EX_ASSOC_MAX];
    int n = ex_assoc_read(ents, EX_ASSOC_MAX);
    for (int i = 0; i < n; i++)
        if (strcmp(ents[i].ext, key) == 0) return ents[i].app;
    return -1;
}

static void ex_assoc_save(const char *ext, int idx)
{
    char key[16]; ex_assoc_norm(ext, key, (int)sizeof key);
    if (!key[0]) return;
    struct ex_assoc_kv ents[EX_ASSOC_MAX];
    int n = ex_assoc_read(ents, EX_ASSOC_MAX);
    int found = -1;
    for (int i = 0; i < n; i++)
        if (strcmp(ents[i].ext, key) == 0) { found = i; break; }
    if (idx < 0) {
        if (found >= 0) {
            for (int i = found; i < n - 1; i++) ents[i] = ents[i + 1];
            n--;
        }
    } else if (idx <= 3) {
        if (found >= 0) ents[found].app = idx;
        else if (n < EX_ASSOC_MAX) {
            int el = 0;
            while (key[el] && el < 15) { ents[n].ext[el] = key[el]; el++; }
            ents[n].ext[el] = '\0';
            ents[n].app = idx;
            n++;
        }
    }
    ex_assoc_write(ents, n);
    serial_write("assoc: saved ");
    serial_write(key);
    serial_write("=");
    serial_write(idx >= 0 && idx <= 3 ? ex_assoc_names[idx] : "default");
    serial_write("\n");
}

int explorer_assoc_get(const char *ext)
{
    return ex_assoc_load(ext);
}

void explorer_assoc_set(const char *ext, int app)
{
    ex_assoc_save(ext, app);
}

void explorer_assoc_clear(const char *ext)
{
    ex_assoc_save(ext, -1);
}

void explorer_assoc_reset(void)
{
    state_remove("/assoc.ini");
    serial_write("assoc: reset\n");
}

const char *explorer_assoc_name(int app)
{
    return (app >= 0 && app <= 3) ? ex_assoc_names[app] : "";
}

const char *explorer_assoc_key(int app)
{
    return (app >= 0 && app <= 3) ? ex_assoc_keys[app] : "";
}

int explorer_assoc_effective(const char *ext)
{
    int a = ex_assoc_load(ext);
    if (a >= 0) return a;
    char key[16]; ex_assoc_norm(ext, key, (int)sizeof key);
    if (strcmp(key, "txt") == 0) return 0;
    if (strcmp(key, "bmp") == 0) return 1;
    if (strcmp(key, "png") == 0 || strcmp(key, "jpg") == 0 || strcmp(key, "jpeg") == 0) return 2;
    return -1;
}

int explorer_assoc_entry(int index, char *ext, int cap, int *app)
{
    struct ex_assoc_kv ents[EX_ASSOC_MAX];
    int n = ex_assoc_read(ents, EX_ASSOC_MAX);
    if (index < 0 || index >= n) return -1;
    int o = 0;
    while (ents[index].ext[o] && o < cap - 1) { ext[o] = ents[index].ext[o]; o++; }
    ext[o] = '\0';
    if (app) *app = ents[index].app;
    return 0;
}

static const char *ex_selection_readonly(void)
{
    for (int i = 0; i < ex_count && i < EX_MAX; i++) {
        if (ex_selected[i] && vfs_is_readonly(ex_rows[i].full))
            return ex_rows[i].full;
    }
    if (ex_sel >= 0 && ex_sel < ex_count && vfs_is_readonly(ex_rows[ex_sel].full))
        return ex_rows[ex_sel].full;
    return 0;
}

static void ex_rename(void)
{
    if (ex_search_active) {
        ex_status_error(tr("renommage_impossible_resultats"));
        serial_write("wm: explorer rename refused search results\n");
        klog("wm: explorer rename refused search results");
        return;
    }
    int any = 0;
    for (int i = 0; i < ex_count && i < EX_MAX; i++)
        if (ex_selected[i]) { any = 1; break; }
    if (!any && ex_sel >= 0 && ex_sel < ex_count) ex_selected[ex_sel] = 1;
    if (!any && ex_sel < 0) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    {
        const char *ro = ex_selection_readonly();
        if (ro) {
            ex_status_error(tr("readonly_rename"));
            serial_write("wm: explorer rename refused readonly ");
            serial_write(ro); serial_write("\n");
            klog("wm: explorer rename refused readonly");
            return;
        }
    }
    ex_dlg_open(2);
}

static void ex_copy_selected(int cut)
{
    const char *paths[FILECLIP_MAX];
    int n = 0;
    for (int i = 0; i < ex_count && n < FILECLIP_MAX; i++) {
        if (ex_selected[i])
            paths[n++] = ex_rows[i].full;
    }
    if (n == 0 && ex_sel >= 0 && ex_sel < ex_count)
        paths[n++] = ex_rows[ex_sel].full;
    if (n == 0) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    if (cut) {
        for (int i = 0; i < n; i++) {
            if (!vfs_writable(paths[i])) {
                ex_status_set(tr("fichier_systeme__copie_seule"));
                klog("wm: explorer cut refused system file");
                return;
            }
        }
    }
    if (fileclip_set(paths, n, cut) != 0)
        return;
    ex_status_set(cut ? tr("couper__pret_a_coller") : tr("copier__pret_a_coller"));
    for (int i = 0; i < n; i++)
        klog(cut ? "wm: explorer cut %s" : "wm: explorer copy %s", paths[i]);
}

static void ex_copy_path_idx(int idx)
{
    if (idx < 0 || idx >= ex_count) return;
    char win[256];
    ex_display_path(ex_rows[idx].full, win, (int)sizeof win);
    int n = 0;
    while (win[n] && n < 2047) { wc_clip[n] = win[n]; n++; }
    wc_clip[n] = '\0';
    wc_clip_len = n;
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    serial_write("wm: explorer copy path ");
    serial_write(win);
    serial_write("\n");
    klog("wm: explorer context copy path");
    ex_status_set(tr("Chemin copie"));
    ex_status_sticky = 1; /* keep the confirmation over the selection summary */
}

/* tr("Envoyer vers"): copy the selected item(s) to Bureau, Documents or Images. */
static void ex_send_selected(const char *target, const char *label)
{
    static char paths[EX_MAX][128]; int n = 0;
    for (int i = 0; i < ex_count && n < EX_MAX; i++) {
        if (ex_selected[i]) {
            ex_copy(paths[n], (int)sizeof paths[n], ex_rows[i].full);
            n++;
        }
    }
    if (n == 0 && ex_sel >= 0 && ex_sel < ex_count) {
        ex_copy(paths[0], (int)sizeof paths[0], ex_rows[ex_sel].full);
        n = 1;
    }
    if (n == 0) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    if (target[0] == 'B' && vfs_isdir("Bureau") != 1)
        vfs_mkdir("Bureau");
    int ok = 0, fail = 0;
    for (int i = 0; i < n; i++) {
        char dst[160];
        ex_unique(dst, (int)sizeof dst, target, ex_base(paths[i]));
        int64_t r = vfs_copy_path(paths[i], dst, NULL, NULL);
        if (r < 0) { fail++; continue; }
        ok++;
        serial_write("wm: explorer send ");
        serial_write(ex_base(paths[i]));
        serial_write(" -> ");
        serial_write(dst);
        serial_write("\n");
        serial_write("explorer: send ");
        serial_write(label);
        serial_write(" ");
        serial_write(ex_base(paths[i]));
        serial_write("\n");
    }
    disk_save();
    serial_write("wm: explorer send to ");
    serial_write(label);
    serial_write(" ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" failed=");
    serial_write_dec((uint64_t)fail);
    serial_write("\n");
    {
        char st[80]; int p = 0;
        const char *pre = fail > 0 && ok == 0 ? tr("Envoi impossible vers ") : tr("Envoye vers ");
        for (int i = 0; pre[i] && p < 78; i++) st[p++] = pre[i];
        for (int i = 0; label[i] && p < 78; i++) st[p++] = label[i];
        st[p] = '\0';
        ex_status_set(st);
    }
    ex_scan();
}

static void ex_paste(void)
{
    if (fileclip_count() <= 0) {
        ex_status_set(tr("Le presse-papiers est vide"));
        return;
    }
    int64_t r = fileclip_paste(ex_path, 1);
    if (r < 0) {
        ex_status_set(r == WC_ENOSPC ? tr("memoire_pleine") :
                      r == WC_EPERM ? tr("element_protege") :
                      r == WC_EINVAL ? tr("copie_dans_luimeme_refusee") :
                      "Copie impossible");
        klog("wm: explorer paste refused %d", (int)r);
    }
}

static int64_t ex_move_path(const char *src, const char *dst);
static int ex_recycle(const char *src);

static int ex_confirming = 0;
static int ex_emptying = 0;
static int ex_permanent = 0;
static int ex_empty_cnt = 0;
static char ex_confirm_buf[16];
static int ex_confirm_len = 0;

/* Complete per-window snapshot (instance 0 and 1). Shared caches such as the
 * pinned favorites, folder metadata and decoded thumbnails stay global. */
struct ex_state {
    char ex_path[96];
    char ex_net_url[128];
    int ex_net_fetching, ex_net_done, ex_net_open_pending;
    int ex_sel, ex_sel_anchor;
    int ex_selected[EX_MAX];
    int ex_sort_asc, ex_sort_col, ex_view, ex_preview_on, ex_show_ext, ex_show_hidden;
    int ex_tab_count, ex_tab_active;
    char ex_tab_path[4][128];
    int ex_tab_drag_from, ex_tab_drag_x0, ex_tab_drag_active, ex_tab_drag_target;
    int ex_last_closed_valid;
    char ex_last_closed_path[128];
    char ex_last_closed_hist[16][96];
    int ex_last_closed_hist_n, ex_last_closed_hist_i;
    char ex_filter[64];
    int ex_filter_len, ex_ftype, ex_fdate, ex_fsize;
    int ex_page;
    uint64_t ex_click_tick;
    int ex_click_row, ex_count;
    struct ex_row ex_rows[EX_MAX];
    char ex_status[72];
    int ex_ctx, ex_ctx_x, ex_ctx_y, ex_ctx_idx, ex_ctx_view, ex_ctx_sort, ex_ctx_new, ex_ctx_send;
    int ex_inline, ex_inline_fresh, ex_inline_len, ex_inline_is_dir;
    char ex_inline_buf[52], ex_inline_orig[52], ex_inline_full[128];
    int ex_zip_dlg, ex_zip_mode;
    char ex_zip_src[128], ex_zip_dst[128], ex_zip_conflict_path[192];
    int ex_addr_edit, ex_search_edit, ex_addr_len, ex_addr_fresh, ex_recent_open;
    char ex_addr[128];
    char ex_hist[16][96];
    int ex_hist_n, ex_hist_i;
    char ex_tab_hist[4][16][96];
    int ex_tab_hist_n[4], ex_tab_hist_i[4];
    int ex_crumb_n, ex_crumb_x[16], ex_crumb_w[16];
    char ex_crumb_path[16][96];
    int ex_drag_armed, ex_dragging, ex_drag_dx, ex_drag_dy;
    char ex_drag_src[96];
    int ex_win_x, ex_win_y, ex_win_w, ex_win_h, ex_list_y, ex_vis;
    int ex_props;
    char ex_props_name[52], ex_props_path[96], ex_props_parent[96];
    unsigned ex_props_size;
    int ex_props_dir, ex_props_writable, ex_props_items;
    unsigned ex_props_total;
    char ex_props_date[16], ex_props_cdate[16], ex_props_type[40], ex_props_attr[48];
    int ex_props_tab;
    unsigned long long ex_props_disk;
    int ex_props_files, ex_props_subdirs;
    char ex_props_mime[48];
    int ex_props_img_w, ex_props_img_h;
    int ex_dlg, ex_batch_rename, ex_input_len, ex_input_fresh;
    char ex_input[52];
    int ex_dlg_x, ex_dlg_y, ex_dlg_w, ex_dlg_h;
    int ex_tree_open[EX_TREE_MAX];
    int ex_tree_focus;
    int ex_list_focus;
    int ex_tree_count[EX_TREE_MAX];
    char ex_tree_child[EX_TREE_MAX][EX_TREE_CHILD_MAX][52];
    char ex_last_path[96];
    int ex_last_valid;
    int ex_undo_type, ex_openwith;
    char ex_openwith_file[128], ex_undo_a[128], ex_undo_b[128];
    int ex_confirming, ex_emptying, ex_permanent, ex_empty_cnt, ex_confirm_len;
    char ex_confirm_buf[16];
};
static struct ex_state ex_st[2];
static int ex_st_valid[2];

#define EX_STATE_FIELDS(F) \
    F(ex_path) F(ex_net_url) F(ex_net_fetching) F(ex_net_done) F(ex_net_open_pending) \
    F(ex_sel) F(ex_sel_anchor) F(ex_selected) F(ex_sort_asc) F(ex_sort_col) F(ex_view) F(ex_preview_on) F(ex_show_ext) F(ex_show_hidden) \
    F(ex_tab_count) F(ex_tab_active) F(ex_tab_path) F(ex_tab_drag_from) F(ex_tab_drag_x0) F(ex_tab_drag_active) F(ex_tab_drag_target) F(ex_last_closed_valid) F(ex_last_closed_path) F(ex_last_closed_hist) F(ex_last_closed_hist_n) F(ex_last_closed_hist_i) F(ex_filter) F(ex_filter_len) \
    F(ex_ftype) F(ex_fdate) F(ex_fsize) F(ex_page) F(ex_click_tick) F(ex_click_row) F(ex_count) \
    F(ex_rows) F(ex_status) F(ex_ctx) F(ex_ctx_x) F(ex_ctx_y) F(ex_ctx_idx) F(ex_ctx_view) F(ex_ctx_sort) \
    F(ex_ctx_new) F(ex_ctx_send) F(ex_inline) F(ex_inline_fresh) F(ex_inline_buf) F(ex_inline_len) \
    F(ex_inline_orig) F(ex_inline_full) F(ex_inline_is_dir) F(ex_zip_dlg) F(ex_zip_mode) \
    F(ex_zip_src) F(ex_zip_dst) F(ex_zip_conflict_path) F(ex_addr_edit) F(ex_search_edit) \
    F(ex_addr) F(ex_addr_len) F(ex_addr_fresh) F(ex_recent_open) F(ex_hist) F(ex_hist_n) F(ex_hist_i) \
    F(ex_tab_hist) F(ex_tab_hist_n) F(ex_tab_hist_i) F(ex_crumb_n) F(ex_crumb_x) F(ex_crumb_w) \
    F(ex_crumb_path) F(ex_drag_armed) F(ex_dragging) F(ex_drag_dx) F(ex_drag_dy) F(ex_drag_src) \
    F(ex_win_x) F(ex_win_y) F(ex_win_w) F(ex_win_h) F(ex_list_y) F(ex_vis) F(ex_props) \
    F(ex_props_name) F(ex_props_path) F(ex_props_parent) F(ex_props_size) F(ex_props_dir) \
    F(ex_props_writable) F(ex_props_items) F(ex_props_total) F(ex_props_date) F(ex_props_cdate) \
    F(ex_props_type) F(ex_props_attr) F(ex_props_tab) F(ex_props_disk) F(ex_props_files) \
    F(ex_props_subdirs) F(ex_props_mime) F(ex_props_img_w) F(ex_props_img_h) F(ex_dlg) F(ex_batch_rename) F(ex_input) \
    F(ex_input_len) F(ex_input_fresh) F(ex_dlg_x) F(ex_dlg_y) F(ex_dlg_w) F(ex_dlg_h) \
    F(ex_tree_open) F(ex_tree_focus) F(ex_list_focus) F(ex_tree_count) F(ex_tree_child) F(ex_last_path) F(ex_last_valid) \
    F(ex_undo_type) F(ex_openwith) F(ex_openwith_file) F(ex_undo_a) F(ex_undo_b) \
    F(ex_confirming) F(ex_emptying) F(ex_permanent) F(ex_empty_cnt) F(ex_confirm_buf) F(ex_confirm_len)

static void ex_state_capture(struct ex_state *s)
{
#define EX_CAP(f) memcpy(&s->f, &f, sizeof f);
    EX_STATE_FIELDS(EX_CAP)
#undef EX_CAP
}

static void ex_state_apply(const struct ex_state *s)
{
#define EX_APP(f) memcpy(&f, &s->f, sizeof f);
    EX_STATE_FIELDS(EX_APP)
#undef EX_APP
}

static void ex_state_default(void)
{
    static struct ex_state z;
    ex_state_apply(&z);
    ex_copy(ex_path, (int)sizeof ex_path, "docs");
    ex_copy(ex_tab_path[0], 128, "docs");
    ex_copy(ex_status, (int)sizeof ex_status, "Pret");
    ex_sel = -1; ex_sel_anchor = -1; ex_sort_asc = 1; ex_view = 0;
    ex_tab_count = 1; ex_tab_active = 0;
    ex_tab_drag_from = -1; ex_tab_drag_active = 0; ex_tab_drag_target = -1;
    ex_last_closed_valid = 0;
    ex_ctx_idx = -1; ex_click_row = -1; ex_hist_i = -1; ex_tree_focus = -1; ex_list_focus = 0; ex_permanent = 0;
    ex_addr_ctx = 0;
    for (int i = 0; i < 4; i++) ex_tab_hist_i[i] = -1;
}

static void ex_inst_enter(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    if (inst == ex_cur_inst && ex_st_valid[inst]) return;
    if (ex_st_valid[ex_cur_inst]) ex_state_capture(&ex_st[ex_cur_inst]);
    ex_cur_inst = inst;
    if (ex_st_valid[inst]) {
        ex_state_apply(&ex_st[inst]);
        return;
    }
    if (inst == 0) {
        /* Keep the boot/static defaults of the first window. */
        ex_st_valid[0] = 1;
        ex_state_capture(&ex_st[0]);
    } else {
        ex_state_default();
        ex_st_valid[1] = 1;
        ex_state_capture(&ex_st[1]);
    }
}

static void ex_save_current(void)
{
    if (ex_st_valid[ex_cur_inst]) ex_state_capture(&ex_st[ex_cur_inst]);
}

static void ex_log_inst_state(int inst)
{
    if (inst <= 0) return;
    ex_save_current();
    serial_write("wm: explorer inst ");
    serial_write_dec((uint64_t)(inst + 1));
    serial_write(" path=");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write(" rows=");
    serial_write_dec((uint64_t)ex_count);
    serial_write(" sel=");
    serial_write_dec((uint64_t)(ex_sel >= 0 ? ex_sel + 1 : 0));
    serial_write(" page=");
    serial_write_dec((uint64_t)ex_page);
    serial_write(" tabs=");
    serial_write_dec((uint64_t)ex_tab_count);
    serial_write("/");
    serial_write_dec((uint64_t)(ex_tab_active + 1));
    serial_write("\n");
}

static void ex_request_window_close(void)
{
    ex_close_req[ex_cur_inst] = 1;
    serial_write("wm: explorer window close inst=");
    serial_write_dec((uint64_t)(ex_cur_inst + 1));
    serial_write("\n");
    klog("wm: explorer window close inst %d", ex_cur_inst + 1);
}

/* --- shared file history (undo / redo) --------------------------------
 * One stack shared by every Explorer window and the desktop. A single entry
 * groups the items of one user action (a multi-file paste or delete) so one
 * Ctrl+Z cancels the whole action, like Windows. */
#define EX_HIST_MAX 24
#define EX_HIST_ITEMS 16
struct ex_hist_item { char a[128], b[128]; };
struct ex_hist_entry { int kind; int count; struct ex_hist_item items[EX_HIST_ITEMS]; };
static struct ex_hist_entry ex_hist_undo[EX_HIST_MAX];
static struct ex_hist_entry ex_hist_redo[EX_HIST_MAX];
static int ex_hist_undo_n, ex_hist_redo_n;
static struct ex_hist_entry ex_hist_pending;
static int ex_hist_pending_on;

static const char *ex_hist_token(int kind)
{
    switch (kind) {
    case EX_H_RENAME: return "rename";
    case EX_H_MOVE: return "move";
    case EX_H_RECYCLE: return "recycle";
    case EX_H_COPY: return "copy";
    default: return "none";
    }
}

static void ex_hist_sidecar(char *out, int cap, const char *path)
{
    ex_copy(out, cap, path);
    int n = ex_len(out);
    ex_copy(out + n, cap - n, ".orig");
}

static void ex_hist_record_undo(const struct ex_hist_entry *e)
{
    if (ex_hist_undo_n >= EX_HIST_MAX) {
        for (int i = 1; i < EX_HIST_MAX; i++) ex_hist_undo[i - 1] = ex_hist_undo[i];
        ex_hist_undo_n = EX_HIST_MAX - 1;
    }
    ex_hist_undo[ex_hist_undo_n++] = *e;
    ex_hist_redo_n = 0;
}

void explorer_history_record_batch_begin(int kind)
{
    ex_hist_pending.kind = kind;
    ex_hist_pending.count = 0;
    ex_hist_pending_on = 1;
}

void explorer_history_record_batch_add(const char *a, const char *b)
{
    if (!ex_hist_pending_on || ex_hist_pending.count >= EX_HIST_ITEMS) return;
    struct ex_hist_item *it = &ex_hist_pending.items[ex_hist_pending.count++];
    ex_copy(it->a, (int)sizeof it->a, a ? a : "");
    ex_copy(it->b, (int)sizeof it->b, b ? b : "");
}

void explorer_history_record_batch_commit(void)
{
    if (!ex_hist_pending_on) return;
    ex_hist_pending_on = 0;
    if (ex_hist_pending.count <= 0) return;
    ex_hist_record_undo(&ex_hist_pending);
    serial_write("wm: file history ");
    serial_write(ex_hist_token(ex_hist_pending.kind));
    serial_write(" count=");
    serial_write_dec((uint64_t)ex_hist_pending.count);
    serial_write("\n");
}

void explorer_history_record(int kind, const char *a, const char *b)
{
    explorer_history_record_batch_begin(kind);
    explorer_history_record_batch_add(a, b);
    explorer_history_record_batch_commit();
}

static int ex_hist_apply(const struct ex_hist_entry *e, int undo)
{
    int ok = 0;
    const char *tok = ex_hist_token(e->kind);
    for (int i = 0; i < e->count; i++) {
        const char *a = e->items[i].a;
        const char *b = e->items[i].b;
        int r = 0;
        if (e->kind == EX_H_RENAME || e->kind == EX_H_MOVE) {
            const char *src = undo ? b : a;
            const char *dst = undo ? a : b;
            r = vfs_rename(src, dst) == 0;
            if (r) {
                serial_write(undo ? "wm: file undo " : "wm: file redo ");
                serial_write(tok); serial_write(" ");
                serial_write(src); serial_write(" -> "); serial_write(dst);
                serial_write("\n");
                klog(undo ? "wm: file undo %s %s -> %s" : "wm: file redo %s %s -> %s",
                     tok, src, dst);
            }
        } else if (e->kind == EX_H_RECYCLE) {
            if (undo) {
                r = ex_move_path(b, a) == 0;
                if (r) {
                    char side[140];
                    ex_hist_sidecar(side, (int)sizeof side, b);
                    vfs_remove(side);
                    ex_trash_meta_remove(b);
                    serial_write("wm: file undo recycle ");
                    serial_write(b); serial_write(" -> "); serial_write(a);
                    serial_write("\n");
                    if (strncmp(a, "/Bureau", 7) == 0 || strncmp(a, "Bureau/", 7) == 0)
                        serial_write("desk: file restored\n");
                    klog("wm: file undo recycle %s -> %s", b, a);
                }
            } else {
                r = ex_move_path(a, b) == 0;
                if (r) {
                    char side[140];
                    ex_hist_sidecar(side, (int)sizeof side, b);
                    int64_t sfd = vfs_open_flags(side, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
                    if (sfd >= 3) { vfs_write(sfd, a, (uint64_t)ex_len(a)); vfs_close(sfd); }
                    vfs_set_mtime(b, rtc_unix_now());
                    serial_write("wm: file redo recycle ");
                    serial_write(a); serial_write(" -> "); serial_write(b);
                    serial_write("\n");
                    klog("wm: file redo recycle %s -> %s", a, b);
                }
            }
        } else if (e->kind == EX_H_COPY) {
            if (undo) {
                int64_t rr = vfs_remove_tree(b);
                r = rr == 0 || !vfs_exists(b);
                if (r) {
                    serial_write("wm: file undo copy ");
                    serial_write(a); serial_write(" -> "); serial_write(b);
                    serial_write("\n");
                    klog("wm: file undo copy %s (removed %s)", a, b);
                }
            } else {
                r = vfs_copy_path(a, b, NULL, NULL) >= 0;
                if (r) {
                    serial_write("wm: file redo copy ");
                    serial_write(a); serial_write(" -> "); serial_write(b);
                    serial_write("\n");
                    klog("wm: file redo copy %s -> %s", a, b);
                }
            }
        }
        if (r) ok++;
        else {
            serial_write(undo ? "wm: file undo refused " : "wm: file redo refused ");
            serial_write(tok); serial_write("\n");
            klog(undo ? "wm: file undo refused %s" : "wm: file redo refused %s", tok);
        }
    }
    return ok;
}

void explorer_history_undo_inst(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    ex_inst_enter(inst);
    if (ex_hist_undo_n <= 0) {
        ex_status_set(tr("Rien a annuler"));
        serial_write("wm: file undo empty\n");
        ex_save_current();
        return;
    }
    struct ex_hist_entry e = ex_hist_undo[ex_hist_undo_n - 1];
    int ok = ex_hist_apply(&e, 1);
    if (ok > 0) {
        ex_hist_undo_n--;
        if (ex_hist_redo_n >= EX_HIST_MAX) {
            for (int i = 1; i < EX_HIST_MAX; i++) ex_hist_redo[i - 1] = ex_hist_redo[i];
            ex_hist_redo_n = EX_HIST_MAX - 1;
        }
        ex_hist_redo[ex_hist_redo_n++] = e;
        ex_status_set(tr("Annule"));
        ex_scan();
        disk_save();
        desktop_files_changed();
        desktop_trash_changed();
    } else {
        ex_status_set(tr("Annulation impossible"));
    }
    ex_save_current();
}

void explorer_history_redo_inst(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    ex_inst_enter(inst);
    if (ex_hist_redo_n <= 0) {
        ex_status_set(tr("Rien a retablir"));
        serial_write("wm: file redo empty\n");
        ex_save_current();
        return;
    }
    struct ex_hist_entry e = ex_hist_redo[ex_hist_redo_n - 1];
    int ok = ex_hist_apply(&e, 0);
    if (ok > 0) {
        ex_hist_redo_n--;
        if (ex_hist_undo_n >= EX_HIST_MAX) {
            for (int i = 1; i < EX_HIST_MAX; i++) ex_hist_undo[i - 1] = ex_hist_undo[i];
            ex_hist_undo_n = EX_HIST_MAX - 1;
        }
        ex_hist_undo[ex_hist_undo_n++] = e;
        ex_status_set(tr("Retabli"));
        ex_scan();
        disk_save();
        desktop_files_changed();
        desktop_trash_changed();
    } else {
        ex_status_set(tr("Retablissement impossible"));
    }
    ex_save_current();
}

void explorer_history_undo(void) { explorer_history_undo_inst(0); }
void explorer_history_redo(void) { explorer_history_redo_inst(0); }

static void ex_undo(void)
{
    explorer_history_undo_inst(ex_cur_inst);
}

static void ex_delete_now(void)
{
    /* Collect the selected rows first: deleting changes the list. */
    char paths[EX_MAX][96];
    int nsel = 0;
    for (int i = 0; i < ex_count; i++) {
        if (ex_selected[i]) {
            ex_copy(paths[nsel], (int)sizeof paths[nsel], ex_rows[i].full);
            nsel++;
        }
    }
    if (nsel == 0 && ex_has_selection() && ex_sel < ex_count) {
        ex_copy(paths[0], (int)sizeof paths[0], ex_rows[ex_sel].full);
        nsel = 1;
    }
    if (nsel == 0) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    /* Windows moves a delete to the Recycle Bin. Only inside the bin does
     * Supprimer remove the bytes for good. */
    if (strcmp(ex_path, tr("recycle_bin")) != 0) {
        for (int k = 0; k < nsel; k++)
            ex_recycle(paths[k]);
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
        ex_sel = -1;
        ex_sel_anchor = -1;
        return;
    }
    int refused = 0;
    for (int k = 0; k < nsel; k++) {
        if (vfs_is_readonly(paths[k])) {
            ex_status_error(tr("readonly_delete"));
            serial_write("wm: explorer delete refused readonly ");
            serial_write(paths[k]); serial_write("\n");
            klog("wm: explorer delete refused readonly");
            refused = 1;
            continue;
        }
        int64_t r = vfs_remove_tree(paths[k]);
        if (r == 0) {
            char side[140];
            ex_copy(side, (int)sizeof side, paths[k]);
            ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
            vfs_remove(side);
            ex_trash_meta_remove(paths[k]);
            klog("wm: explorer delete %s", paths[k]);
        } else {
            ex_status_set(r == WC_EPERM ? tr("fichier_systeme__suppression_impossible") :
                          r == WC_EBUSY ? tr("dossier_non_vide_ou_fichier_utilise") :
                          tr("Suppression impossible"));
            klog("wm: explorer delete refused %d", (int)r);
            refused = 1;
        }
    }
    if (!refused) ex_status_set(tr("supprime"));
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    ex_sel = -1;
    ex_sel_anchor = -1;
    ex_scan();
}

static void ex_delete_prompt(void)
{
    ex_confirming = 1;
    ex_emptying = 0;
    ex_permanent = 0;
    ex_confirm_len = 0;
    ex_confirm_buf[0] = '\0';
    ex_status_set(tr("taper_oui_puis_entree_pour_confirmer"));
    klog("wm: explorer delete confirm");
}

static void ex_delete_permanent_now(void)
{
    char paths[EX_MAX][96];
    int nsel = 0;
    for (int i = 0; i < ex_count; i++) {
        if (ex_selected[i]) {
            ex_copy(paths[nsel], (int)sizeof paths[nsel], ex_rows[i].full);
            nsel++;
        }
    }
    if (nsel == 0 && ex_has_selection() && ex_sel < ex_count) {
        ex_copy(paths[0], (int)sizeof paths[0], ex_rows[ex_sel].full);
        nsel = 1;
    }
    if (nsel == 0) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    int refused = 0;
    for (int k = 0; k < nsel; k++) {
        if (vfs_is_readonly(paths[k])) {
            ex_status_error(tr("readonly_delete"));
            serial_write("wm: explorer delete refused readonly ");
            serial_write(paths[k]); serial_write("\n");
            klog("wm: explorer permanent delete refused readonly");
            refused = 1;
            continue;
        }
        int64_t r = vfs_remove_tree(paths[k]);
        if (r == 0) {
            char side[140];
            ex_copy(side, (int)sizeof side, paths[k]);
            ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
            vfs_remove(side);
            ex_trash_meta_remove(paths[k]);
            klog("wm: explorer permanent delete %s", paths[k]);
        } else {
            ex_status_set(r == WC_EPERM ? tr("fichier_systeme__suppression_impossible") :
                          r == WC_EBUSY ? tr("dossier_non_vide_ou_fichier_utilise") :
                          tr("Suppression impossible"));
            klog("wm: explorer permanent delete refused %d", (int)r);
            refused = 1;
        }
    }
    if (!refused) ex_status_set(tr("supprime"));
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    ex_sel = -1;
    ex_sel_anchor = -1;
    ex_scan();
}

static void ex_delete_permanent_prompt(void)
{
    int has = ex_has_selection();
    if (!has) { for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { has = 1; break; } }
    if (!has) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    ex_confirming = 1;
    ex_emptying = 0;
    ex_permanent = 1;
    ex_confirm_len = 0;
    ex_confirm_buf[0] = '\0';
    ex_status_set(tr("taper_oui_puis_entree_pour_confirmer"));
    klog("wm: explorer permanent delete confirm");
}

static void ex_delete(void)
{
    int has = (ex_has_selection());
    if (!has) { for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { has = 1; break; } }
    if (!has) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    /* Toolbar Supprimer recycles immediately; the Delete key goes through
     * ex_delete_key(), which always asks for confirmation first. */
    if (strcmp(ex_path, tr("recycle_bin")) != 0) {
        ex_delete_now();
        return;
    }
    ex_delete_prompt();
}

static void ex_delete_key(void)
{
    int has = (ex_has_selection());
    if (!has) { for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { has = 1; break; } }
    if (!has) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    /* Suppr outside the bin sends the selection straight to the Recycle Bin
     * (Windows behaviour, no question). Inside the bin it asks first. */
    if (strcmp(ex_path, tr("recycle_bin")) != 0) {
        serial_write("wm: explorer delete key recycle\n");
        klog("wm: explorer delete key recycle");
        ex_delete_now();
        return;
    }
    ex_delete_prompt();
}

/* --- recycle bin and drag/drop ----------------------------------------- */

static int ex_is_under(const char *parent, const char *child)
{
    int n = ex_len(parent);
    return n > 0 && strncmp(parent, child, (size_t)n) == 0 && child[n] == '/';
}

static void ex_meta_u64(char *buf, int *n, int cap, uint64_t v)
{
    char d[24]; int dn = 0;
    do { d[dn++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v != 0);
    while (dn > 0 && *n < cap - 1) buf[(*n)++] = d[--dn];
    buf[*n] = '\0';
}

static void ex_meta_copy(char *buf, int *n, int cap, const char *t)
{
    while (*t && *n < cap - 1) buf[(*n)++] = *t++;
    buf[*n] = '\0';
}

static void ex_trash_meta_path(const char *trashpath, char *out, int cap)
{
    char dir[110], name[96];
    ex_copy(dir, (int)sizeof dir, tr("recycle_bin"));
    int dl = ex_len(dir);
    ex_copy(dir + dl, (int)sizeof dir - dl, "/.wc-trash-meta");
    ex_copy(name, (int)sizeof name, ex_base(trashpath));
    int nl = ex_len(name);
    ex_copy(name + nl, (int)sizeof name - nl, ".meta");
    ex_copy(out, cap, dir);
    int ol = ex_len(out);
    ex_copy(out + ol, cap - ol, "/");
    ol = ex_len(out);
    ex_copy(out + ol, cap - ol, name);
}

/* Remove the .meta entry and the empty metadata folder when possible. */
static void ex_trash_meta_remove(const char *trashpath)
{
    char meta[200], dir[110];
    ex_trash_meta_path(trashpath, meta, (int)sizeof meta);
    ex_copy(dir, (int)sizeof dir, tr("recycle_bin"));
    int dl = ex_len(dir);
    ex_copy(dir + dl, (int)sizeof dir - dl, "/.wc-trash-meta");
    vfs_remove(meta);
    vfs_remove(dir);
}

static void ex_trash_meta_write(const char *trashpath, const char *orig,
                                int is_dir, uint64_t size, uint64_t mtime)
{
    char dir[110];
    ex_copy(dir, (int)sizeof dir, tr("recycle_bin"));
    int dl = ex_len(dir);
    ex_copy(dir + dl, (int)sizeof dir - dl, "/.wc-trash-meta");
    if (vfs_isdir(dir) != 1) vfs_mkdir(dir);
    char meta[200];
    ex_trash_meta_path(trashpath, meta, (int)sizeof meta);
    char buf[768]; int n = 0; buf[0] = '\0';
    ex_meta_copy(buf, &n, (int)sizeof buf, "path=");
    ex_meta_copy(buf, &n, (int)sizeof buf, orig);
    ex_meta_copy(buf, &n, (int)sizeof buf, "\nmtime=");
    ex_meta_u64(buf, &n, (int)sizeof buf, mtime);
    ex_meta_copy(buf, &n, (int)sizeof buf, "\nsize=");
    ex_meta_u64(buf, &n, (int)sizeof buf, size);
    ex_meta_copy(buf, &n, (int)sizeof buf, "\ndir=");
    ex_meta_copy(buf, &n, (int)sizeof buf, is_dir ? "1" : "0");
    ex_meta_copy(buf, &n, (int)sizeof buf, "\n");
    int64_t fd = vfs_open_flags(meta, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 3) {
        vfs_write(fd, buf, (uint64_t)n);
        vfs_close(fd);
    }
}

static int ex_trash_count(void)
{
    int n = 0;
    struct wc_dirent de;
    const char *tb = tr("recycle_bin");
    uint64_t tlen = (uint64_t)ex_len(tb);
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if (de.namelen <= tlen + 1 || strncmp(de.name, tb, (size_t)tlen) != 0 ||
            de.name[tlen] != '/')
            continue;
        if (de.namelen > 5 && strcmp(de.name + de.namelen - 5, ".orig") == 0) continue;
        if (strcmp(de.name + tlen + 1, ".wc-trash-meta") == 0) continue;
        int nested = 0;
        for (uint64_t k = tlen + 1; k < de.namelen; k++)
            if (de.name[k] == '/') { nested = 1; break; }
        if (!nested) n++;
    }
    return n;
}

/* Byte-for-byte check of two regular files. */
static int ex_file_equal(const char *a, const char *b)
{
    struct wc_stat sa, sb;
    if (vfs_stat(a, &sa) != 0 || vfs_stat(b, &sb) != 0)
        return 0;
    if (sa.size != sb.size)
        return 0;
    int64_t fa = vfs_open(a), fb = vfs_open(b);
    if (fa < 3 || fb < 3) {
        if (fa >= 3) vfs_close(fa);
        if (fb >= 3) vfs_close(fb);
        return 0;
    }
    unsigned char ba[256], bb[256];
    int ok = 1;
    for (;;) {
        int64_t ra = vfs_read(fa, ba, sizeof ba);
        int64_t rb = vfs_read(fb, bb, sizeof bb);
        if (ra < 0 || rb < 0 || ra != rb) { ok = 0; break; }
        if (ra == 0) break;
        for (int64_t i = 0; i < ra; i++)
            if (ba[i] != bb[i]) { ok = 0; break; }
        if (!ok) break;
    }
    vfs_close(fa);
    vfs_close(fb);
    return ok;
}

/* Verify a copied directory: same children and same bytes for every file. */
static int ex_dir_equal(const char *src, const char *dst)
{
    char sp[128], dp[128];
    const char *ss = src; while (*ss == '/') ss++;
    const char *ds = dst; while (*ds == '/') ds++;
    int sn = ex_len(ss), dn = ex_len(ds);
    if (sn < 1 || dn < 1 || sn > 120 || dn > 120) return 0;
    for (int i = 0; i < sn; i++) sp[i] = ss[i];
    sp[sn] = '/'; sp[sn + 1] = '\0';
    for (int i = 0; i < dn; i++) dp[i] = ds[i];
    dp[dn] = '/'; dp[dn + 1] = '\0';
    unsigned sc = 0, dc = 0;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        /* vfs_dirent names carry the leading slash only in some stores. */
        const char *dnm = de.name;
        if (dnm[0] == '/') dnm++;
        if (strncmp(dnm, sp, (size_t)sn + 1) == 0) {
            sc++;
            const char *rel = dnm + sn + 1;
            char b[128];
            int o = 0;
            for (int k = 0; dst[k] && o < 126; k++) b[o++] = dst[k];
            b[o++] = '/';
            for (int k = 0; rel[k] && o < 127; k++) b[o++] = rel[k];
            b[o] = '\0';
            if (vfs_isdir(de.name) == 1) {
                if (vfs_isdir(b) != 1) return 0;
            } else if (!ex_file_equal(de.name, b)) {
                return 0;
            }
        }
        if (strncmp(dnm, dp, (size_t)dn + 1) == 0)
            dc++;
    }
    return sc == dc;
}

/* Move a file or a folder to another path. A plain rename covers the common
 * case inside one store; when source and destination live in different stores
 * (for example /tmp and the root store, like the Recycle Bin), vfs_rename
 * refuses with EINVAL. Then copy the whole item, verify the copy byte for
 * byte, and remove the source only after that check succeeded: a failed copy
 * leaves the original untouched. */
static int64_t ex_move_path(const char *src, const char *dst)
{
    int64_t r = vfs_rename(src, dst);
    if (r != WC_EINVAL)
        return r;
    int is_dir = vfs_isdir(src) == 1;
    unsigned files = 0;
    uint64_t bytes = 0;
    r = vfs_copy_path(src, dst, is_dir ? &files : NULL, is_dir ? &bytes : NULL);
    if (r < 0)
        return r;
    int ok = is_dir ? ex_dir_equal(src, dst) : ex_file_equal(src, dst);
    if (!ok) {
        if (is_dir) (void)vfs_remove_tree(dst);
        else (void)vfs_remove(dst);
        klog("wm: explorer copy verify failed %s -> %s", src, dst);
        return WC_ENOSPC;
    }
    klog("wm: explorer copy verified %s -> %s", src, dst);
    int64_t d = is_dir ? vfs_remove_tree(src) : vfs_remove(src);
    return d < 0 ? d : 0;
}

static int ex_recycle(const char *src)
{
    /* A FAT volume is not the C: store: there is no cross-volume Recycle Bin
     * that could keep the bytes, so a delete there is immediate and real. */
    int ffi = -1; char frel[160];
    if (ex_fat_locate(src, &ffi, frel, sizeof frel)) {
        if (frel[0] == '\0') {
            ex_status_set(tr("Racine du lecteur : suppression impossible"));
            return 0;
        }
        int fr = fat_delete_tree(ffi, frel);
        if (fr == FAT_OK) {
            klog("wm: explorer delete %s", src);
            ex_status_set(tr("supprime"));
        } else {
            ex_status_set(fr == FAT_EBUSY ? tr("dossier_non_vide_ou_fichier_utilise") :
                          tr("Suppression impossible"));
            klog("wm: explorer delete refused %d", fr);
        }
        ex_scan();
        return fr == FAT_OK;
    }
    if (vfs_is_readonly(src)) {
        ex_status_error(tr("readonly_delete"));
        serial_write("wm: explorer recycle refused readonly ");
        serial_write(src); serial_write("\n");
        klog("wm: explorer recycle refused readonly");
        return 0;
    }
    if (!vfs_writable(src)) {
        ex_status_set(tr("fichier_systeme__non_supprimable"));
        klog("wm: explorer recycle refused system file");
        return 0;
    }
    if (vfs_isdir(tr("recycle_bin")) != 1) {
        int64_t made = vfs_mkdir(tr("recycle_bin"));
        if (made < 0 && made != WC_EEXIST) {
            ex_status_set(tr("Corbeille indisponible"));
            return 0;
        }
    }
    int r_dir = vfs_isdir(src) == 1;
    uint64_t r_mtime = vfs_mtime(src);
    uint64_t r_size = 0;
    struct wc_stat r_st;
    if (vfs_stat(src, &r_st) == 0) r_size = (uint64_t)r_st.size;
    char dst[128];
    ex_unique(dst, (int)sizeof dst, tr("recycle_bin"), ex_base(src));
    int64_t r = ex_move_path(src, dst);
    if (r < 0) {
        ex_status_set(r == WC_EBUSY ? tr("element_en_cours_dutilisation") :
                      tr("mise_a_la_corbeille_impossible"));
        klog("wm: explorer recycle refused %d", (int)r);
        return 0;
    }
    /* Remember the original absolute path in a sidecar and in the shared
     * metadata so the terminal `trash list` / `trash restore` find the item
     * back exactly where it came from, like an item trashed by the CLI. */
    char orig[128];
    int on = 0;
    if (src[0] != '/') orig[on++] = '/';
    for (int i = 0; src[i] && on < (int)sizeof orig - 1; i++) orig[on++] = src[i];
    orig[on] = '\0';
    char side[140];
    ex_copy(side, (int)sizeof side, dst);
    ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
    int64_t sfd = vfs_open_flags(side, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (sfd >= 3) {
        vfs_write(sfd, orig, (uint64_t)ex_len(orig));
        vfs_close(sfd);
    }
    vfs_set_mtime(dst, rtc_unix_now());
    ex_trash_meta_write(dst, orig, r_dir, r_size, r_mtime);
    serial_write("wm: explorer recycle ");
    serial_write(src);
    serial_write(" -> ");
    serial_write(dst);
    serial_write("\n");
    serial_write("trash: moved ");
    serial_write(ex_base(src));
    serial_write("\n");
    serial_write("trash: count ");
    serial_write_dec((uint64_t)ex_trash_count());
    serial_write("\n");
    desktop_trash_changed();
    explorer_history_record(EX_H_RECYCLE, src, dst);
    ex_status_set(tr("place_dans_la_corbeille"));
    ex_sel = -1;
    disk_save();
    ex_scan();
    return 1;
}

/* True when a folder exists: either an explicit directory entry, or an
 * implicit prefix of real entries (tmpfs keeps paths without an explicit
 * parents list). */
static int ex_dir_exists(const char *p)
{
    if (!p || !p[0]) return 1;
    if (vfs_isdir(p) == 1) return 1;
    const char *q = p;
    while (*q == '/') q++;
    if (!*q) return 1;
    char pref[128]; int n = 0;
    while (*q && n < 126) pref[n++] = *q++;
    pref[n++] = '/'; pref[n] = '\0';
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        if (strncmp(de.name, pref, (size_t)n) == 0) return 1;
    }
    return 0;
}

/* Create the missing folders of an original path, top-down, the way
 * Windows restores an item whose parent tree was removed. Returns how many
 * folders were created. */
static int ex_mkdir_p(const char *path)
{
    char acc[128];
    int n = 0, made = 0;
    if (!path || path[0] != '/') return 0;
    for (int i = 0; path[i] && n < (int)sizeof acc - 1; i++) {
        acc[n++] = path[i];
        if (path[i] == '/' && i > 0) {
            acc[n] = '\0';
            if (!ex_dir_exists(acc) && vfs_mkdir(acc) >= 0) made++;
        }
    }
    return made;
}

/* Restore one trash item to its original path. Missing folders of the
 * original location are recreated; an existing homonym gets a " (2)" suffix
 * through ex_move_path / WC_EEXIST handling below. */
static int ex_restore_one(const char *trashpath)
{
    char side[140];
    ex_copy(side, (int)sizeof side, trashpath);
    ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
    int64_t fd = vfs_open(side);
    char orig[128];
    orig[0] = '\0';
    if (fd >= 3) {
        int64_t got = vfs_read(fd, orig, (uint64_t)(sizeof orig - 1));
        if (got > 0) orig[got] = '\0';
        else orig[0] = '\0';
        vfs_close(fd);
    }
    if (orig[0] == '\0') {
        ex_status_set(tr("Emplacement d'origine introuvable"));
        klog("wm: explorer restore no orig");
        serial_write("trash: restore missing orig dir (inconnu)\n");
        return 0;
    }
    char parent[128];
    ex_copy(parent, (int)sizeof parent, orig);
    int last = -1;
    for (int i = 0; parent[i] != '\0'; i++)
        if (parent[i] == '/') last = i;
    if (last >= 0) parent[last] = '\0';
    if (parent[0] && !ex_dir_exists(parent)) {
        int made = ex_mkdir_p(parent);
        if (!ex_dir_exists(parent)) {
            ex_status_set(tr("Emplacement d'origine introuvable"));
            serial_write("trash: restore missing orig dir ");
            serial_write(parent);
            serial_write("\n");
            klog("wm: explorer restore missing orig dir %s", parent);
            return 0;
        }
        serial_write("trash: restore recreated dir ");
        serial_write(parent);
        serial_write(" n=");
        serial_write_dec((uint64_t)made);
        serial_write("\n");
    }
    char dest[128];
    ex_copy(dest, (int)sizeof dest, orig);
    int64_t r = ex_move_path(trashpath, dest);
    if (r == WC_EEXIST) {
        /* find slash and dot */
        int slash = -1, dot = -1;
        for (int i = 0; dest[i]; i++) {
            if (dest[i] == '/') slash = i;
            if (dest[i] == '.') dot = i;
        }
        if (dot < slash) dot = -1;
        char dirpart[128]; char base[64]; char ext[16];
        if (slash >= 0) { ex_copy(dirpart, (int)sizeof dirpart, dest); dirpart[slash+1] = '\0'; }
        else { dirpart[0] = '\0'; }
        int bi = 0; int start = slash + 1; int end = (dot > slash) ? dot : (int)ex_len(dest);
        for (int i = start; i < end && bi < 63; i++) base[bi++] = dest[i];
        base[bi] = '\0';
        ext[0] = '\0';
        if (dot > slash) {
            int ei = 0;
            for (int i = dot; dest[i] && ei < 15; i++) ext[ei++] = dest[i];
            ext[ei] = '\0';
        }
        for (int n = 2; n <= 99; n++) {
            char cand[128]; int ci = 0;
            for (int q = 0; dirpart[q]; q++) cand[ci++] = dirpart[q];
            for (int q = 0; base[q]; q++) cand[ci++] = base[q];
            cand[ci++] = ' '; cand[ci++] = '(';
            char num[8]; int ni = 0, t = n; char tmp[8]; int ti = 0;
            while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; }
            while (ti > 0) num[ni++] = tmp[--ti];
            num[ni] = '\0';
            for (int q = 0; num[q]; q++) cand[ci++] = num[q];
            cand[ci++] = ')';
            for (int q = 0; ext[q]; q++) cand[ci++] = ext[q];
            cand[ci] = '\0';
            r = ex_move_path(trashpath, cand);
            if (r >= 0) { ex_copy(dest, (int)sizeof dest, cand); break; }
            if (r != WC_EEXIST) break;
        }
    }
    if (r < 0) {
        ex_status_set(r == WC_EEXIST ? tr("un_fichier_existe_deja_a_la_destination") :
                      "Restauration impossible");
        klog("wm: explorer restore refused %d", (int)r);
        serial_write("trash: restore refused\n");
        return 0;
    }
    vfs_remove(side);
    ex_trash_meta_remove(trashpath);
    disk_save();
    serial_write("wm: explorer restore ");
    serial_write(trashpath);
    serial_write(" -> ");
    serial_write(dest);
    serial_write("\n");
    if (strncmp(dest, "/Bureau", 7) == 0) serial_write("desk: file restored\n");
    serial_write("trash: restored ");
    serial_write(dest);
    serial_write("\n");
    desktop_trash_changed();
    ex_status_set(tr("restaure"));
    return 1;
}

static void ex_restore_selected(void)
{
    int any = 0;
    for (int i = 0; i < ex_count; i++) if (ex_selected[i]) any = 1;
    if (!any) {
        if (ex_sel >= 0) { ex_selected[ex_sel] = 1; any = 1; }
    }
    if (!any) {
        ex_status_set(tr("selectionnez_un_element"));
        return;
    }
    char paths[EX_MAX][128]; int n = 0;
    for (int i = 0; i < ex_count && n < EX_MAX; i++) {
        if (ex_selected[i]) {
            ex_copy(paths[n], (int)sizeof paths[n], ex_rows[i].full);
            n++;
        }
    }
    int ok = 0, fail = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (ex_restore_one(paths[i])) ok++; else fail++;
    }
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
    ex_sel = -1;
    ex_scan();
    if (fail > 0) ex_status_set(tr("emplacement_origine_introuvable"));
    else if (ok > 0) ex_status_set(tr("restaure"));
    serial_write("trash: restore selected ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" failed=");
    serial_write_dec((uint64_t)fail);
    serial_write("\n");
    serial_write("trash: count ");
    serial_write_dec((uint64_t)ex_trash_count());
    serial_write("\n");
}

static void ex_restore_all(void)
{
    ex_scan();
    char items[EX_MAX][128]; int n = 0;
    for (int i = 0; i < ex_count && n < EX_MAX; i++) {
        ex_copy(items[n], (int)sizeof items[n], ex_rows[i].full);
        n++;
    }
    int ok = 0, fail = 0;
    for (int k = 0; k < n; k++) {
        if (ex_restore_one(items[k])) ok++; else fail++;
    }
    ex_sel = -1;
    ex_scan();
    serial_write("trash: restore all ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" failed=");
    serial_write_dec((uint64_t)fail);
    serial_write("\n");
    serial_write("trash: count ");
    serial_write_dec((uint64_t)ex_trash_count());
    serial_write("\n");
    if (fail > 0) ex_status_set(tr("Emplacement d'origine introuvable"));
    else ex_status_set(tr("tout_restaure"));
}

static void ex_remove_tree(const char *path)
{
    /* Remove a trashed item and everything under it, plus its .orig sidecar. */
    char prefix[128]; int pn = 0;
    for (const char *p = path; *p && pn < 120; p++) prefix[pn++] = *p;
    prefix[pn++] = '/'; prefix[pn] = '\0';
    int changed = 1;
    while (changed) {
        changed = 0;
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            if (strncmp(de.name, prefix, (size_t)pn) != 0)
                continue;
            /* skip the item itself */
            if (strcmp(de.name, path) == 0)
                continue;
            if (vfs_remove(de.name) == 0) { changed = 1; break; }
        }
    }
    char side[140];
    ex_copy(side, (int)sizeof side, path);
    ex_copy(side + ex_len(side), (int)sizeof side - ex_len(side), ".orig");
    vfs_remove(side);
    ex_trash_meta_remove(path);
    vfs_remove(path);
}

static void ex_empty_trash(void)
{
    ex_scan();
    int nempty = ex_count;
    /* collect top-level trash items first */
    char items[EX_MAX][128];
    int nitems = 0;
    for (int i = 0; i < ex_count && nitems < EX_MAX; i++) {
        ex_copy(items[nitems], (int)sizeof items[nitems], ex_rows[i].full);
        nitems++;
    }
    for (int k = 0; k < nitems; k++)
        ex_remove_tree(items[k]);
    ex_scan();
    disk_save();
    ex_status_set(tr("corbeille_videe"));
    serial_write("trash: emptied ");
    serial_write_dec((uint64_t)nempty);
    serial_write("\n");
    serial_write("trash: count ");
    serial_write_dec((uint64_t)ex_trash_count());
    serial_write("\n");
    desktop_trash_changed();
}

/* --- Trash window API (desktop.c) ----------------------------------------
 * These operate on /Corbeille directly, never on the focused Explorer
 * instance, so the Recycle Bin window can restore or empty items while the
 * Explorer shows another folder (or is closed). */

int explorer_trash_restore_one(const char *trashpath)
{
    if (!trashpath || !trashpath[0]) return 0;
    return ex_restore_one(trashpath);
}

static int ex_bin_name_skip(const char *nm)
{
    int l = ex_len(nm);
    if (l > 5 && strcmp(nm + l - 5, ".orig") == 0) return 1;
    if (strcmp(nm, ".wc-trash-meta") == 0) return 1;
    return 0;
}

int explorer_trash_restore_all(void)
{
    const char *bin = tr("recycle_bin");
    char items[EX_MAX][128];
    int n = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; n < EX_MAX; i++) {
        if (vfs_dirent(i, &de) < 0) break;
        char pref[40]; int pn = 0;
        for (int k = 0; bin[k] && pn < 30; k++) pref[pn++] = bin[k];
        pref[pn++] = '/'; pref[pn] = '\0';
        const char *dn = de.name;
        if (dn[0] == '/') dn++;
        if (strncmp(dn, pref, (size_t)pn) != 0) continue;
        const char *rest = dn + pn;
        int nested = 0;
        for (const char *q = rest; *q; q++) if (*q == '/') { nested = 1; break; }
        if (nested || !rest[0] || ex_bin_name_skip(rest)) continue;
        if (de.namelen >= (uint64_t)sizeof items[0]) continue;
        ex_copy(items[n], (int)sizeof items[n], de.name);
        n++;
    }
    int ok = 0, fail = 0;
    for (int k = 0; k < n; k++) {
        if (ex_restore_one(items[k])) ok++; else fail++;
    }
    serial_write("trash: restore all ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" failed=");
    serial_write_dec((uint64_t)fail);
    serial_write("\n");
    disk_save();
    desktop_trash_changed();
    return ok;
}

int explorer_trash_empty(void)
{
    const char *bin = tr("recycle_bin");
    char items[EX_MAX][128];
    int n = 0;
    struct wc_dirent de;
    for (uint64_t i = 0; n < EX_MAX; i++) {
        if (vfs_dirent(i, &de) < 0) break;
        char pref[40]; int pn = 0;
        for (int k = 0; bin[k] && pn < 30; k++) pref[pn++] = bin[k];
        pref[pn++] = '/'; pref[pn] = '\0';
        const char *dn = de.name;
        if (dn[0] == '/') dn++;
        if (strncmp(dn, pref, (size_t)pn) != 0) continue;
        const char *rest = dn + pn;
        int nested = 0;
        for (const char *q = rest; *q; q++) if (*q == '/') { nested = 1; break; }
        if (nested || !rest[0] || ex_bin_name_skip(rest)) continue;
        if (de.namelen >= (uint64_t)sizeof items[0]) continue;
        ex_copy(items[n], (int)sizeof items[n], de.name);
        n++;
    }
    for (int k = 0; k < n; k++)
        ex_remove_tree(items[k]);
    disk_save();
    serial_write("trash: emptied ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
    desktop_trash_changed();
    return n;
}

int explorer_drop_move(const char *src, const char *folder, int copy)
{
    /* Dropping an item into the folder that already contains it is a no-op. */
    char parent[96];
    ex_copy(parent, (int)sizeof parent, src);
    char *slash = NULL;
    for (char *p = parent; *p != '\0'; p++)
        if (*p == '/') slash = p;
    if (slash) *slash = '\0';
    else parent[0] = '\0';
    const char *nf = folder;
    while (*nf == '/') nf++;
    const char *np = parent;
    while (*np == '/') np++;
    if (strcmp(np, nf) == 0) {
        ex_status_set(tr("deplacement_annule"));
        klog("wm: explorer drop same folder");
        return 0;
    }
    if (!copy && !vfs_writable(src)) {
        ex_status_set(tr("fichier_systeme__lecture_seule"));
        klog("wm: explorer drop refused system file");
        return 0;
    }
    const char *ns = src;
    while (*ns == '/') ns++;
    if (strcmp(ns, nf) == 0 || ex_is_under(ns, nf)) {
        ex_status_set(tr("Impossible : dossier dans lui-meme ou sous-dossier"));
        klog("wm: explorer drop refused into itself");
        return 0;
    }
    char dst[128];
    ex_unique(dst, (int)sizeof dst, folder, ex_base(src));
    int64_t r;
    if (copy) r = vfs_copy_path(src, dst, NULL, NULL);
    else r = ex_move_path(src, dst);
    if (r < 0) {
        ex_status_set(r == WC_EEXIST ? tr("ce_nom_existe_deja") :
                      r == WC_EBUSY ? tr("element_en_cours_dutilisation") :
                      tr("deplacement_impossible"));
        klog("wm: explorer drop refused %d", (int)r);
        return 0;
    }
    serial_write("wm: explorer drop ");
    serial_write(src);
    serial_write(" -> ");
    serial_write(dst);
    serial_write("\n");
    if (copy) {
        serial_write("explorer: drop copy ");
        serial_write(ex_base(src));
        serial_write("\n");
        explorer_history_record(EX_H_COPY, src, dst);
        ex_status_set(tr("copie"));
    } else {
        serial_write("explorer: drop move ");
        serial_write(ex_base(src));
        serial_write("\n");
        explorer_history_record(EX_H_MOVE, src, dst);
        ex_status_set(tr("deplace"));
    }
    ex_scan();
    return 1;
}

static void ex_favs_ensure_loaded(void)
{
    const char *acc = settings_account_name();
    if (strcmp(ex_fav_account, acc) != 0) {
        ex_fav_n = 0;
        ex_copy(ex_fav_account, (int)sizeof ex_fav_account, acc);
        ex_favs_loaded = 0;
    }
    if (ex_favs_loaded)
        return;
    ex_favs_loaded = 1;
    int64_t fd = vfs_open("favoris");
    if (fd < 0)
        return;
    char buf[2048];
    int have = 0;
    while (have < 2047) {
        int64_t got = vfs_read(fd, buf + have, 2047 - have);
        if (got <= 0)
            break;
        have += (int)got;
    }
    buf[have] = '\0';
    vfs_close(fd);
    char *q = buf;
    while (*q && ex_fav_n < 16) {
        while (*q == '\n' || *q == '\r')
            q++;
        if (!*q)
            break;
        char line[96];
        int li = 0;
        while (*q && *q != '\n' && *q != '\r' && li < 95)
            line[li++] = *q++;
        line[li] = '\0';
        if (li > 0) {
            ex_copy(ex_favs[ex_fav_n], (int)sizeof ex_favs[0], line);
            ex_fav_n++;
        }
    }
}

static void ex_favs_save(void)
{
    vfs_remove("favoris");
    int64_t fd = vfs_open_flags("favoris", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    char buf[2048];
    int p = 0;
    for (int i = 0; i < ex_fav_n; i++) {
        for (int j = 0; ex_favs[i][j] != '\0' && p < 2047; j++)
            buf[p++] = ex_favs[i][j];
        if (p < 2047)
            buf[p++] = '\n';
    }
    buf[p] = '\0';
    vfs_write(fd, buf, (uint64_t)p);
    vfs_close(fd);
    disk_save();
}

static int ex_fav_index(const char *path)
{
    for (int i = 0; i < ex_fav_n; i++)
        if (strcmp(ex_favs[i], path) == 0)
            return i;
    return -1;
}

static void ex_fav_toggle(void)
{
    ex_favs_ensure_loaded();
    int idx = ex_fav_index(ex_path);
    if (idx >= 0) {
        for (int i = idx; i < ex_fav_n - 1; i++)
            ex_copy(ex_favs[i], (int)sizeof ex_favs[0], ex_favs[i + 1]);
        ex_fav_n--;
        ex_status_set(tr("retire_des_favoris"));
    } else {
        if (ex_fav_n >= 16) {
            ex_status_set(tr("Trop de favoris"));
            return;
        }
        ex_copy(ex_favs[ex_fav_n], (int)sizeof ex_favs[0], ex_path);
        ex_fav_n++;
        ex_status_set(tr("ajoute_aux_favoris"));
    }
    ex_favs_save();
}

static void ex_fav_remove(int idx)
{
    if (idx < 0 || idx >= ex_fav_n)
        return;
    for (int i = idx; i < ex_fav_n - 1; i++)
        ex_copy(ex_favs[i], (int)sizeof ex_favs[0], ex_favs[i + 1]);
    ex_fav_n--;
    ex_favs_save();
    ex_status_set(tr("favori_supprime"));
}

static void ex_quick_pin_path(const char *path)
{
    if (!path || !path[0]) return;
    ex_quick_add(path);
    ex_path_save();
    ex_status_set(tr("Épinglé à Accès rapide"));
    serial_write("explorer: quick pin ");
    serial_write(path);
    serial_write("\n");
    klog("wm: explorer quick pin %s", path);
}

static void ex_quick_pin_idx(int idx)
{
    if (idx < 0 || idx >= ex_count) return;
    if (!ex_rows[idx].dir) {
        serial_write("explorer: quick pin refused file\n");
        return;
    }
    ex_quick_pin_path(ex_rows[idx].full);
}

/* --- ZIP depuis le menu contextuel ------------------------------------ */
static void ex_zip_split(const char *full, char *parent, int pcap, char *base, int bcap)
{
    int last = -1;
    for (int i = 0; full[i]; i++) if (full[i] == '/') last = i;
    if (last < 0) {
        parent[0] = '\0';
        ex_copy(base, bcap, full);
    } else {
        int n = last < pcap - 1 ? last : pcap - 1;
        for (int i = 0; i < n; i++) parent[i] = full[i];
        parent[n] = '\0';
        ex_copy(base, bcap, full + last + 1);
    }
}

static void ex_zip_join(const char *a, const char *b, char *out, int cap)
{
    int o = 0;
    for (int i = 0; a[i] && o < cap - 1; i++) out[o++] = a[i];
    if (o > 0 && o < cap - 1) out[o++] = '/';
    for (int i = 0; b[i] && o < cap - 1; i++) out[o++] = b[i];
    out[o] = '\0';
}

static void ex_zip_execute(int mode, const char *src, const char *dst, int policy)
{
    int ok = 0;
    if (mode == 1) {
        if (policy == 1) {
            serial_write("explorer: zip conflict keep\n");
            ex_status_set(tr("Archive existante conservee"));
            return;
        }
        if (policy == 2) {
            serial_write("explorer: zip conflict cancel\n");
            ex_status_set(tr("annule"));
            return;
        }
        ok = (ziptools_compress(src, dst) == 0);
        if (ok) {
            serial_write("explorer: zip done compress ");
            serial_write(dst);
            serial_write("\n");
            ex_status_set(tr("Archive ZIP creee"));
        } else ex_status_set(tr("Echec compression ZIP"));
    } else if (mode == 2) {
        int cancelled = 0;
        int r = ziptools_extract(src, dst, policy, &cancelled);
        if (cancelled) {
            ex_status_set(tr("Extraction annulee"));
        } else if (r == 0) {
            ok = 1;
            serial_write("explorer: zip done extract ");
            serial_write(dst);
            serial_write("\n");
            ex_status_set(tr("Archive extraite"));
        } else ex_status_set(tr("Echec extraction ZIP"));
    }
    if (ok) ex_scan();
}

static void ex_zip_choice(int policy)
{
    serial_write("explorer: zip conflict choice ");
    serial_write(policy == 0 ? "replace" : policy == 1 ? "keep" : "cancel");
    serial_write("\n");
    int mode = ex_zip_mode;
    char src[128], dst[128];
    ex_copy(src, (int)sizeof src, ex_zip_src);
    ex_copy(dst, (int)sizeof dst, ex_zip_dst);
    ex_zip_dlg = 0;
    ex_zip_mode = 0;
    ex_zip_execute(mode, src, dst, policy);
}

static void ex_zip_start_compress(int idx)
{
    if (idx < 0 || idx >= ex_count) return;
    char parent[96], base[64], dst[128];
    ex_zip_split(ex_rows[idx].full, parent, (int)sizeof parent, base, (int)sizeof base);
    ex_zip_join(parent, base, dst, (int)sizeof dst);
    int dl = ex_len(dst);
    if (dl < (int)sizeof dst - 5) {
        dst[dl++] = '.'; dst[dl++] = 'z'; dst[dl++] = 'i'; dst[dl++] = 'p'; dst[dl] = '\0';
    }
    serial_write("explorer: zip menu compress ");
    serial_write(ex_rows[idx].name);
    serial_write("\n");
    klog("wm: explorer zip compress %s", ex_rows[idx].name);
    if (vfs_exists(dst)) {
        serial_write("explorer: zip conflict ");
        serial_write(dst);
        serial_write("\n");
        serial_write("explorer: zip conflict dialog ");
        serial_write(dst);
        serial_write("\n");
        ex_zip_mode = 1;
        ex_copy(ex_zip_src, (int)sizeof ex_zip_src, ex_rows[idx].full);
        ex_copy(ex_zip_dst, (int)sizeof ex_zip_dst, dst);
        ex_copy(ex_zip_conflict_path, (int)sizeof ex_zip_conflict_path, dst);
        ex_zip_dlg = 1;
        ex_status_set(tr("Conflit de nom ZIP"));
        return;
    }
    ex_zip_execute(1, ex_rows[idx].full, dst, 0);
}

static void ex_zip_start_extract(int idx)
{
    if (idx < 0 || idx >= ex_count) return;
    const char *full = ex_rows[idx].full;
    if (!ex_ends_with(full, ".zip")) {
        serial_write("explorer: zip refused not a zip ");
        serial_write(ex_rows[idx].name);
        serial_write("\n");
        ex_status_set(tr("Fichier .zip attendu"));
        return;
    }
    char parent[96], base[64], dst[128];
    ex_zip_split(full, parent, (int)sizeof parent, base, (int)sizeof base);
    int bl = ex_len(base);
    if (bl >= 4) { bl -= 4; base[bl] = '\0'; }
    ex_zip_join(parent, base, dst, (int)sizeof dst);
    serial_write("explorer: zip menu extract ");
    serial_write(ex_rows[idx].name);
    serial_write("\n");
    klog("wm: explorer zip extract %s", ex_rows[idx].name);
    char cf[192];
    if (ziptools_conflict(full, dst, cf, (int)sizeof cf)) {
        serial_write("explorer: zip conflict ");
        serial_write(cf);
        serial_write("\n");
        serial_write("explorer: zip conflict dialog ");
        serial_write(dst);
        serial_write("\n");
        ex_zip_mode = 2;
        ex_copy(ex_zip_src, (int)sizeof ex_zip_src, full);
        ex_copy(ex_zip_dst, (int)sizeof ex_zip_dst, dst);
        ex_copy(ex_zip_conflict_path, (int)sizeof ex_zip_conflict_path, cf);
        ex_zip_dlg = 1;
        ex_status_set(tr("Conflit de nom ZIP"));
        return;
    }
    ex_zip_execute(2, full, dst, 0);
}

int explorer_dnd_armed_inst(int inst, int *dx, int *dy)
{
    ex_inst_enter(inst);
    if (!ex_drag_armed) return 0;
    *dx = ex_drag_dx;
    *dy = ex_drag_dy;
    return 1;
}
int explorer_dnd_armed(int *dx, int *dy) { return explorer_dnd_armed_inst(0, dx, dy); }

void explorer_dnd_start_inst(int inst)
{
    ex_inst_enter(inst);
    if (ex_drag_armed) {
        ex_drag_armed = 0;
        ex_dragging = 1;
    }
    ex_save_current();
}
void explorer_dnd_start(void) { explorer_dnd_start_inst(0); }

int explorer_dnd_active_inst(int inst) { ex_inst_enter(inst); return ex_dragging; }
int explorer_dnd_active(void) { return explorer_dnd_active_inst(0); }
const char *explorer_dnd_source_inst(int inst) { ex_inst_enter(inst); return ex_drag_src; }
const char *explorer_dnd_source(void) { return explorer_dnd_source_inst(0); }

void explorer_dnd_cancel_inst(int inst)
{
    ex_inst_enter(inst);
    ex_drag_armed = 0;
    ex_dragging = 0;
    ex_drag_src[0] = '\0';
    ex_tab_drop_hot = -1;
    ex_save_current();
}
void explorer_dnd_cancel(void) { explorer_dnd_cancel_inst(0); }

int explorer_drop_recycle(const char *src) { return ex_recycle(src); }
void explorer_drop_message_inst(int inst, const char *msg) { ex_inst_enter(inst); ex_status_set(msg); ex_tab_drop_hot = -1; ex_save_current(); }
void explorer_drop_message(const char *msg) { explorer_drop_message_inst(0, msg); }

/* Resolve the drop target inside an Explorer client rectangle. The caller
 * (desktop.c) owns the drag loop and calls this with the cursor position.
 * Geometry mirrors explorer_draw()/ex_draw_sidebar() exactly. */
int explorer_tab_drop_hit_inst(int inst, int x, int y, int mx, int my,
                               char *folder, int foldcap,
                               int *hx, int *hy, int *hw, int *hh)
{
    ex_inst_enter(inst);
    if (my < y || my >= y + 24 || mx < x + 4) return 0;
    int t = (mx - (x + 4)) / 124;
    int tx = x + 4 + t * 124;
    if (t < 0 || t >= ex_tab_count || mx >= tx + 120) return 0;
    ex_copy(folder, foldcap, ex_tab_path[t]);
    *hx = tx; *hy = y + 2; *hw = 120; *hh = 20;
    if (ex_tab_drop_hot != t) {
        serial_write("wm: explorer tab drop highlight ");
        serial_write_dec((uint64_t)(t + 1));
        serial_write(" ");
        serial_write(ex_tab_path[t][0] ? ex_tab_path[t] : "C:\\");
        serial_write("\n");
        klog("wm: explorer tab drop highlight %d %s", t + 1, ex_tab_path[t]);
    }
    ex_tab_drop_hot = t;
    return 1;
}

void explorer_tab_drop_activate_inst(int inst, int tab_idx)
{
    ex_inst_enter(inst);
    ex_tab_drop_hot = -1;
    if (tab_idx >= 0 && tab_idx < ex_tab_count) {
        if (tab_idx != ex_tab_active) ex_tab_switch_to(tab_idx);
        else ex_scan();
        serial_write("wm: explorer rows ");
        serial_write_dec((uint64_t)ex_count);
        serial_write("\n");
        serial_write("explorer: tab drop activate ");
        serial_write_dec((uint64_t)(tab_idx + 1));
        serial_write(" ");
        serial_write(ex_path[0] ? ex_path : "C:\\");
        serial_write("\n");
        klog("wm: explorer tab drop activate %d %s", tab_idx + 1, ex_path);
    }
    ex_save_current();
}

int explorer_drop_target_inst(int inst, int x, int y, int w, int h, int mx, int my,
                              const char *src, char *folder, int foldcap,
                              int *hx, int *hy, int *hw, int *hh)
{
    ex_inst_enter(inst);
    ex_tab_drop_hot = -1;
    (void)src;
    folder[0] = '\0';
    *hx = *hy = *hw = *hh = 0;
    if (mx < x || mx >= x + w || my < y || my >= y + h)
        return 0;
    int cy = y + EX_CMD_H;
    int cx0 = x + EX_SIDE_W;
    int cw = w - EX_SIDE_W;
    int preview_w = ex_preview_w(w);
    int list_cw = cw - preview_w;

    /* Sidebar: quick access and pinned favorites are folder targets. */
    int side_n = ex_side_row_count();
    if (mx < x + EX_SIDE_W && my >= cy) {
        int nav_hit = -1;
        for (int i = 0; i < side_n; i++) {
            int ry = ex_nav_row_y(cy, i);
            if (my >= ry && my < ry + EX_NAV_H - 2) { nav_hit = i; break; }
        }
        if (nav_hit >= 0) {
            struct ex_side_row rows[EX_SIDE_MAX];
            ex_build_side_rows(rows, EX_SIDE_MAX);
            *hx = x + 8; *hy = ex_nav_row_y(cy, nav_hit);
            *hw = EX_SIDE_W - 16; *hh = EX_NAV_H - 2;
            if (rows[nav_hit].path[0] != '\0' &&
                strcmp(rows[nav_hit].path, "net") != 0) {
                ex_copy(folder, foldcap, rows[nav_hit].path);
                return 1;
            }
            return 0;      /* root / network are not a single target */
        }
        int qhdr = ex_nav_end_y(cy, side_n) + 4;
        int q0 = qhdr + 16;
        if (my >= q0 && my < q0 + (ex_quick_n + 1) * 24) {
            int qi = (my - q0) / 24;
            if (qi == 0) {
                ex_copy(folder, foldcap, "recent");
                *hx = x + 8; *hy = q0;
                *hw = EX_SIDE_W - 16; *hh = 24;
                return 1;
            }
            if (qi > 0 && qi <= ex_quick_n) {
                ex_copy(folder, foldcap, ex_quick[qi - 1]);
                *hx = x + 8; *hy = q0 + qi * 24;
                *hw = EX_SIDE_W - 16; *hh = 24;
                return 1;
            }
        }
        ex_favs_ensure_loaded();
        int drive_hdr_y = ex_nav_end_y(cy, side_n) + 12 + ex_quick_block();
        int drive0 = drive_hdr_y + 22;
        int nv = volume_count();
        if (nv > 5) nv = 5;
        int fav_header_y = drive0 + nv * 26 + 8;
        int fav0 = fav_header_y + 20;
        if (my >= fav0 && my < fav0 + ex_fav_n * 26) {
            int fidx = (my - fav0) / 26;
            if (fidx >= 0 && fidx < ex_fav_n) {
                ex_copy(folder, foldcap, ex_favs[fidx]);
                *hx = x + 8; *hy = fav0 + fidx * 26;
                *hw = EX_SIDE_W - 16; *hh = 24;
                return 1;
            }
        }
        ex_copy(folder, foldcap, ex_path);
        *hx = x + 8; *hy = cy + 40; *hw = EX_SIDE_W - 16; *hh = 32;
        return 1;
    }

    /* Address bar: a breadcrumb segment or the displayed folder itself. */
    int ay = cy + 8;
    if (mx >= cx0 && mx < x + w && my >= ay && my < ay + 30) {
        if (!ex_addr_edit) {
            for (int i = 0; i < ex_crumb_n; i++) {
                if (mx >= ex_crumb_x[i] && mx < ex_crumb_x[i] + ex_crumb_w[i] &&
                    ex_crumb_path[i][0] != '\0') {
                    ex_copy(folder, foldcap, ex_crumb_path[i]);
                    *hx = ex_crumb_x[i] - 2; *hy = ay - 2;
                    *hw = ex_crumb_w[i] + 4; *hh = 22;
                    return 1;
                }
            }
        }
        ex_copy(folder, foldcap, ex_path);
        *hx = cx0 + 82; *hy = ay; *hw = cw - 286; *hh = 30;
        return 1;
    }

    /* File list: a folder row is a target, a file row is refused. */
    if (mx >= cx0 + 8 && mx < cx0 + list_cw - 8 &&
        my >= ex_list_y && my < y + h - EX_STATUS) {
        if (my < ex_list_y + ex_vis * EX_ROW_H) {
            int row = (my - ex_list_y) / EX_ROW_H;
            int idx = ex_page + row;
            if (idx >= 0 && idx < ex_count) {
                *hx = cx0 + 8; *hy = ex_list_y + row * EX_ROW_H;
                *hw = list_cw - 16; *hh = EX_ROW_H;
                ex_copy(folder, foldcap, ex_rows[idx].full);
                return ex_rows[idx].dir ? 1 : 2;
            }
        }
        ex_copy(folder, foldcap, ex_path);
        *hx = cx0 + 8; *hy = ex_list_y; *hw = list_cw - 16;
        *hh = (ex_vis > 0 ? ex_vis : 1) * EX_ROW_H;
        if (*hh < 40) *hh = 40;
        return 1;
    }

    /* Anywhere else inside the window: the folder it displays. */
    ex_copy(folder, foldcap, ex_path);
    *hx = x; *hy = y; *hw = w; *hh = h;
    return 1;
}

/* --- drawing ----------------------------------------------------------- */

/* Substring test without libc: the status line asks it whether the message it
 * is about to print is an error or a warning. */
static int ex_contains(const char *hay, const char *needle)
{
    for (int i = 0; hay[i] != '\0'; i++) {
        int k = 0;
        while (needle[k] != '\0' && hay[i + k] == needle[k])
            k++;
        if (needle[k] == '\0')
            return 1;
    }
    return 0;
}

/* Translucent Fluent card: hairline border plus an alpha-blended fill, so the
 * blurred window backdrop stays visible through tabs and the details pane. */
static void ex_glass_box(int x, int y, int w, int h, int r, uint32_t fill,
                         uint32_t border, int alpha)
{
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    gfx_round_rect(x, y, w, h, r, border);
    if (w > 2 && h > 2)
        gfx_round_blend_rect(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, fill, alpha);
}

static void ex_draw_sidebar(int x, int y, int w, int h, int mx, int my)
{
    (void)w;
    gfx_blend_rect(x, y, EX_SIDE_W, h, C_SIDE_CHROME, 70);
    gfx_fill(x + EX_SIDE_W - 1, y, 1, h, C_BORDER_CHROME);

    gfx_text_ui_bold(x + 16, y + 40, tr("quick_access"), C_MUTED_CHROME);
    struct ex_side_row rows[EX_SIDE_MAX];
    int side_n = ex_build_side_rows(rows, EX_SIDE_MAX);
    for (int i = 0; i < side_n; i++) {
        struct ex_side_row *r = &rows[i];
        int ry = ex_nav_row_y(y, i);
        int hot = mx >= x + 8 && mx < x + EX_SIDE_W - 8 &&
                  my >= ry && my < ry + EX_NAV_H - 2;
        int active;
        if (r->navidx >= 0) {
            int pl = ex_len(r->path);
            active = (strcmp(ex_path, r->path) == 0) ||
                     (r->path[0] != '\0' && pl > 0 &&
                      strncmp(ex_path, r->path, (size_t)pl) == 0 &&
                      ex_path[pl] == '/');
        } else {
            active = (r->path[0] != '\0' && strcmp(ex_path, r->path) == 0);
        }
        if (active)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, EX_NAV_H - 2, 6, C_ACTIVE_CHROME);
        else if (hot)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, EX_NAV_H - 2, 6, C_HOVER_CHROME);
        if (r->depth == 0) {
            int islib = ex_is_library(r->navidx);
            gfx_blit_argb(wc_icon_pixels(ex_nav[r->navidx].icon, 16), 16, x + 16, ry + 4);
            gfx_text_ui_ellipsis(x + 42, ry + 5, tr(r->label), islib ? EX_SIDE_W - 116 : EX_SIDE_W - 86, C_INK_CHROME);
            if (islib) {
                char cbuf[12]; int cbn = 0;
                int cv = ex_lib_count(ex_nav[r->navidx].path);
                char rev[12]; int rv = 0;
                if (cv == 0) cbuf[cbn++] = '0';
                else { while (cv > 0) { rev[rv++] = (char)('0' + cv % 10); cv /= 10; } while (rv > 0) cbuf[cbn++] = rev[--rv]; }
                cbuf[cbn] = '\0';
                int cw = gfx_text_ui_width(cbuf);
                int cx = x + EX_SIDE_W - (r->treeidx >= 0 ? 54 : 26) - cw;
                if (cx > x + 42) gfx_text_ui(cx, ry + 5, cbuf, C_MUTED_CHROME);
            }
            if (r->treeidx >= 0) {
                int tx = x + EX_SIDE_W - 48;
                if (ex_tree_open[r->treeidx]) {
                    gfx_fill(tx + 2, ry + 10, 2, 2, C_MUTED_CHROME);
                    gfx_fill(tx + 4, ry + 12, 2, 2, C_MUTED_CHROME);
                    gfx_fill(tx + 6, ry + 14, 2, 2, C_MUTED_CHROME);
                    gfx_fill(tx + 4, ry + 16, 2, 2, C_MUTED_CHROME);
                    gfx_fill(tx + 2, ry + 18, 2, 2, C_MUTED_CHROME);
                } else {
                    gfx_text_ui(x + EX_SIDE_W - 26, ry + 5, ">", C_MUTED_CHROME);
                }
            }
        } else {
            gfx_blit_argb(wc_icon_pixels(WC_ICON_FOLDER, 16), 16, x + 38, ry + 4);
            gfx_text_ui_ellipsis(x + 62, ry + 5, tr(r->label), EX_SIDE_W - 76,
                                 r->navidx == -2 ? C_MUTED_CHROME : C_INK_CHROME);
        }
        if (active)
            gfx_fill(x + 8, ry + 5, 3, EX_NAV_H - 12, C_ACCENT_CHROME);
        if (i == ex_tree_focus)
            gfx_frame(x + 8, ry, EX_SIDE_W - 16, EX_NAV_H - 2, C_ACCENT_CHROME);
    }

    int qhdr = ex_nav_end_y(y, side_n) + 4;
    gfx_text_ui_bold(x + 16, qhdr, tr("quick_access"), C_MUTED_CHROME);
    {
        int ry = qhdr + 16;
        int hot = mx >= x + 8 && mx < x + EX_SIDE_W - 8 && my >= ry && my < ry + 24;
        int active = strcmp(ex_path, "recent") == 0;
        if (active)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_ACTIVE_CHROME);
        else if (hot)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_HOVER_CHROME);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_CLOCK, 16), 16, x + 16, ry + 4);
        gfx_text_ui_ellipsis(x + 42, ry + 4, tr("Fichiers récents"), EX_SIDE_W - 70, C_INK_CHROME);
    }
    for (int i = 0; i < ex_quick_n; i++) {
        int ry = qhdr + 16 + (i + 1) * 24;
        int hot = mx >= x + 8 && mx < x + EX_SIDE_W - 8 && my >= ry && my < ry + 24;
        int active = strcmp(ex_path, ex_quick[i]) == 0;
        if (active)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_ACTIVE_CHROME);
        else if (hot)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_HOVER_CHROME);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_FOLDER, 16), 16, x + 16, ry + 4);
        const char *nm = ex_quick[i];
        const char *b = nm;
        for (const char *p = nm; *p; p++) if (*p == '/') b = p + 1;
        if (b[0] == '\0') b = nm;
        gfx_text_ui_ellipsis(x + 42, ry + 4, b, EX_SIDE_W - 70, C_INK_CHROME);
    }
    int drive_hdr_y = ex_nav_end_y(y, side_n) + 12 + ex_quick_block();
    gfx_text_ui_bold(x + 16, drive_hdr_y, tr("drives"), C_MUTED_CHROME);
    int drive0 = drive_hdr_y + 22;
    int nv = volume_count();
    if (nv > 5) nv = 5;
    for (int i = 0; i < nv; i++) {
        struct wc_volume_info v;
        if (volume_get(i, &v) != 0) continue;
        int ry = drive0 + i * 26;
        int hot = mx >= x + 8 && mx < x + EX_SIDE_W - 8 && my >= ry && my < ry + 24;
        int active = (v.kind == 0)
            ? (ex_path[0] == '\0' || (ex_path[0] == 'C' && ex_path[1] == ':'))
            : (ex_path[0] == v.letter && ex_path[1] == ':');
        if (active)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_ACTIVE_CHROME);
        else if (hot)
            gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_HOVER_CHROME);
        gfx_blit_argb(wc_icon_pixels(WC_ICON_DRIVE, 16), 16, x + 16, ry + 4);
        char lab[44]; int li = 0;
        lab[li++] = v.letter; lab[li++] = ':'; lab[li++] = ' ';
        for (int k = 0; v.label[k] && li < 24; k++) lab[li++] = v.label[k];
        if (v.fstype[0]) {
            lab[li++] = ' ';
            for (int k = 0; v.fstype[k] && li < 42; k++) lab[li++] = v.fstype[k];
        }
        lab[li] = '\0';
        gfx_text_ui_ellipsis(x + 42, ry + 6, lab, EX_SIDE_W - 60, C_INK_CHROME);
        if (active)
            gfx_fill(x + 8, ry + 3, 3, 18, C_ACCENT_CHROME);
    }
    ex_favs_ensure_loaded();
    int fav_header_y = drive0 + nv * 26 + 8;
    /* With several drives the rail can run out of height: do not draw the
     * favorites header on top of the status bar. */
    if (fav_header_y + 18 <= y + h - EX_STATUS) {
        gfx_text_ui_bold(x + 16, fav_header_y, tr("favorites"), C_MUTED_CHROME);
        for (int i = 0; i < ex_fav_n; i++) {
            int ry = fav_header_y + 20 + i * 26;
            int hot = mx >= x + 8 && mx < x + EX_SIDE_W - 8 && my >= ry && my < ry + 24;
            if (hot)
                gfx_round_rect(x + 8, ry, EX_SIDE_W - 16, 24, 5, C_HOVER_CHROME);
            gfx_blit_argb(wc_icon_pixels(WC_ICON_SHORTCUT, 16), 16, x + 16, ry + 4);
            /* display basename of fav path */
            const char *nm = ex_favs[i];
            const char *b = nm;
            for (const char *p = nm; *p; p++)
                if (*p == '/') b = p + 1;
            if (b[0] == '\0') b = nm;
            gfx_text_ui_ellipsis(x + 42, ry + 4, b, EX_SIDE_W - 70, C_INK_CHROME);
            /* small x to remove */
            gfx_text_ui(x + EX_SIDE_W - 24, ry + 4, "x", C_MUTED_CHROME);
        }
        if (ex_fav_n == 0) {
            gfx_text_ui(x + 16, fav_header_y + 20, tr("none"), C_MUTED_CHROME);
        }
    }
}

static void ex_draw_button(int x, int y, int w, int h, const char *label,
                           enum wc_icon icon, int enabled, int mx, int my)
{
    int hot = enabled && mx >= x && mx < x + w && my >= y && my < y + h;
    if (hot)
        gfx_round_rect(x, y, w, h, 5, C_HOVER_CHROME);
    /* Two kinds of asset share the bar: a full-colour ICO frame and a symbol
     * glyph that is only an alpha mask (Renommer, the plus). The mask is
     * tinted to the bar's ink, dimmed when the verb is unavailable, so a
     * disabled Renommer stays readable instead of turning into a white blob. */
    {
        uint32_t ink = enabled ? C_INK_CHROME : gfx_rgb(0x9A, 0x9A, 0x9A);
        const uint32_t *px = wc_icon_pixels(icon, 16);
        if (wc_icon_is_mask(icon))
            gfx_blit_argb_tint(px, 16, x + 8, y + (h - 16) / 2, ink);
        else
            gfx_blit_argb(px, 16, x + 8, y + (h - 16) / 2);
        gfx_text_ui(x + 30, y + (h - 13) / 2, label, ink);
    }
}

static void ex_draw_ribbon_button(int x, int y, int w, int h, const char *label,
                                  int enabled, int active, int mx, int my)
{
    int hot = enabled && mx >= x && mx < x + w && my >= y && my < y + h;
    if (active) {
        ex_glass_box(x, y, w, h, 6, C_ACTIVE_CHROME, C_ACCENT_CHROME, 170);
        gfx_fill(x + 10, y + h - 2, w - 20, 2, C_ACCENT_CHROME);
    } else if (hot) {
        gfx_round_blend_rect(x, y, w, h, 6, C_HOVER_CHROME, 110);
    }
    uint32_t ink = enabled ? C_INK_CHROME : gfx_rgb(0x9A, 0x9A, 0x9A);
    int tw = gfx_text_ui_width(label);
    if (tw > w - 4) {
        /* The ribbons labels stay complete even in a narrow button: scale the
         * text down just enough instead of cutting it with an ellipsis. */
        int pct = 95;
        while (pct > 65 && gfx_text_ui_scaled_width(label, pct) > w - 4)
            pct -= 5;
        int sw = gfx_text_ui_scaled_width(label, pct);
        if (sw <= w - 4)
            gfx_text_ui_scaled(x + (w - sw) / 2, y + (h - 13) / 2, label, ink, pct);
        else
            gfx_text_ui_ellipsis(x + 2, y + (h - 13) / 2, label, w - 4, ink);
    } else {
        gfx_text_ui(x + (w - tw) / 2, y + (h - 13) / 2, label, ink);
    }
}

static int ex_is_dir(const char *path)
{
    if (path[0] == '\0' || strcmp(path, "docs") == 0 ||
        strcmp(path, "tmp") == 0 || strcmp(path, "src") == 0 ||
        strcmp(path, "bin") == 0 || strcmp(path, "etc") == 0)
        return 1;
    if (vfs_isdir(path) == 1)
        return 1;
    int n = ex_len(path);
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0)
            break;
        if (de.namelen > (uint64_t)n && strncmp(de.name, path, (size_t)n) == 0 &&
            de.name[n] == '/')
            return 1;
    }
    return 0;
}

int explorer_drop_target(int x, int y, int w, int h, int mx, int my,
                         const char *src, char *folder, int foldcap,
                         int *hx, int *hy, int *hw, int *hh)
{
    return explorer_drop_target_inst(0, x, y, w, h, mx, my, src, folder,
                                     foldcap, hx, hy, hw, hh);
}

static void ex_address_begin(void)
{
    ex_addr_edit = 1;
    ex_display_path(ex_path, ex_addr, (int)sizeof ex_addr);
    ex_addr_len = ex_len(ex_addr);
    ex_addr_fresh = 1;
    klog("wm: explorer address edit");
}

static void ex_address_commit(void)
{
    /* HTTP URL: fetch it. */
    if (strncmp(ex_addr, "http", 4) == 0) {
        ex_copy(ex_net_url, (int)sizeof ex_net_url, ex_addr);
        /* Normalize: add trailing slash if no file extension in last segment */
        int len = ex_len(ex_net_url);
        int has_dot = 0;
        for (int i = len - 1; i >= 0; i--) {
            if (ex_net_url[i] == '/') break;
            if (ex_net_url[i] == '.') { has_dot = 1; break; }
        }
        if (!has_dot && len > 0 && ex_net_url[len-1] != '/' && len < 126) {
            ex_net_url[len] = '/';
            ex_net_url[len+1] = 0;
        }
        ex_net_fetching = 1;
        ex_net_done = 0;
        ex_addr_edit = 0;
        net_start_fetch(ex_net_url, "net/fetched");
        ex_path[0] = 'n'; ex_path[1] = 'e'; ex_path[2] = 't'; ex_path[3] = 0;
        ex_status_set(tr("Chargement..."));
        klog("wm: explorer fetch %s", ex_net_url);
        return;
    }
    char parsed[96];
    ex_parse_path(ex_addr, parsed, (int)sizeof parsed);
    if (parsed[0] == '\0' || ex_is_dir(parsed)) {
        ex_filters_reset(); ex_search_edit = 0;
        ex_copy(ex_path, (int)sizeof ex_path, parsed);
        ex_hist_push(ex_path);
        ex_path_save();
        ex_sel = -1;
        ex_page = 0;
        ex_addr_edit = 0;
        ex_status_set(tr("ready"));
        serial_write("wm: explorer address ");
        serial_write(ex_path[0] ? ex_path : "C:\\");
        serial_write("\n");
        serial_write("explorer: path typed\n");
        ex_scan();
        serial_write("wm: explorer rows ");
        serial_write_dec((uint64_t)ex_count);
        serial_write("\n");
        klog("wm: explorer address ok");
    } else if (vfs_exists(parsed)) {
        ex_addr_edit = 0;
        ex_open_file(parsed);
    } else {
        ex_addr_edit = 0;
        ex_display_path(ex_path, ex_addr, (int)sizeof ex_addr);
        ex_addr_len = ex_len(ex_addr);
        ex_status_set(tr("not_found"));
        klog("wm: explorer address refused %s", parsed);
    }
}

static void ex_draw_dialog(int x, int y, int w, int h, int mx, int my)
{
    gfx_blend_rect(x, y, w, h, C_BLACK_CHROME, 40);
    ex_dlg_w = 380;
    ex_dlg_h = 156;
    ex_dlg_x = x + (w - ex_dlg_w) / 2;
    ex_dlg_y = y + (h - ex_dlg_h) / 2;

    gfx_blend_rect(ex_dlg_x + 6, ex_dlg_y + 8, ex_dlg_w, ex_dlg_h,
                   C_BLACK_CHROME, 60);
    gfx_round_rect(ex_dlg_x, ex_dlg_y, ex_dlg_w, ex_dlg_h, 8, C_BORDER_CHROME);
    gfx_round_rect(ex_dlg_x + 1, ex_dlg_y + 1, ex_dlg_w - 2, ex_dlg_h - 2, 7,
                   C_WHITE_CHROME);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_INFO, 16), 16, ex_dlg_x + 20, ex_dlg_y + 13);
    gfx_text_ui_bold(ex_dlg_x + 42, ex_dlg_y + 16,
                     ex_dlg == 1 ? tr("new_folder") : tr("rename"), C_INK_CHROME);
    gfx_text_ui(ex_dlg_x + 20, ex_dlg_y + 40,
                ex_dlg == 1 ? tr("Nom du dossier") : tr("Nouveau nom"), C_MUTED_CHROME);

    gfx_round_rect(ex_dlg_x + 20, ex_dlg_y + 60, ex_dlg_w - 40, 30, 4,
                   C_BTN_CHROME);
    gfx_round_rect(ex_dlg_x + 20, ex_dlg_y + 60, ex_dlg_w - 40, 30, 4,
                   C_BORDER_CHROME);
    gfx_round_rect(ex_dlg_x + 21, ex_dlg_y + 61, ex_dlg_w - 42, 28, 3, C_WHITE_CHROME);
    gfx_text_ui(ex_dlg_x + 28, ex_dlg_y + 68, ex_input, C_INK_CHROME);
    gfx_fill(ex_dlg_x + 28 + gfx_text_ui_width(ex_input), ex_dlg_y + 68, 1, 14,
             C_INK_CHROME);

    int by = ex_dlg_y + ex_dlg_h - 44;
    int okx = ex_dlg_x + ex_dlg_w - 196;
    int cx = ex_dlg_x + ex_dlg_w - 104;
    int okhot = mx >= okx && mx < okx + 88 && my >= by && my < by + 30;
    int chot = mx >= cx && mx < cx + 84 && my >= by && my < by + 30;
    gfx_round_rect(okx, by, 88, 30, 4,
                   okhot ? gfx_rgb(0x00, 0x67, 0xC0) : C_ACCENT_CHROME);
    gfx_text_ui(okx + (88 - gfx_text_ui_width(tr("creer"))) / 2, by + 8, tr("creer"),
                gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(cx, by, 84, 30, 4,
                   chot ? gfx_rgb(0xE8, 0xE8, 0xE8) : gfx_rgb(0xF3, 0xF3, 0xF3));
    gfx_text_ui(cx + (84 - gfx_text_ui_width(tr("Annuler"))) / 2, by + 8, tr("Annuler"),
                C_INK_CHROME);
}

/* Convert Unix seconds to DD/MM/YYYY (UTC) for the Details tab. */
static void ex_fmt_day(uint64_t t, char *out, int cap)
{
    settings_format_date_from_epoch(t, out, cap);
}

static void ex_fmt_u64(unsigned long long v, char *out, int cap)
{
    char tmp[24]; int ti = 0, n = 0;
    if (v == 0) tmp[ti++] = '0';
    while (v > 0 && ti < 23) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && n < cap - 1) out[n++] = tmp[--ti];
    out[n] = '\0';
}

static const char *ex_mime_for(const char *name, int isdir)
{
    if (isdir) return "inode/directory";
    const char *dot = 0;
    for (const char *q = name; *q; q++) if (*q == '.') dot = q;
    if (!dot) return "application/octet-stream";
    if (ex_ends_with(dot, ".txt")) return "text/plain";
    if (ex_ends_with(dot, ".md")) return "text/markdown";
    if (ex_ends_with(dot, ".csv")) return "text/csv";
    if (ex_ends_with(dot, ".htm") || ex_ends_with(dot, ".html")) return "text/html";
    if (ex_ends_with(dot, ".json")) return "application/json";
    if (ex_ends_with(dot, ".png")) return "image/png";
    if (ex_ends_with(dot, ".jpg") || ex_ends_with(dot, ".jpeg")) return "image/jpeg";
    if (ex_ends_with(dot, ".bmp")) return "image/bmp";
    if (ex_ends_with(dot, ".pdf")) return "application/pdf";
    if (ex_ends_with(dot, ".zip")) return "application/zip";
    if (ex_ends_with(dot, ".exe")) return "application/x-msdownload";
    return "application/octet-stream";
}

static void ex_parent_of(const char *path, char *out, int cap)
{
    int last = -1, n = 0;
    while (path[n] && n < cap - 1) { if (path[n] == '/') last = n; n++; }
    if (last <= 0) {
        ex_copy(out, cap, "C:\\");
        return;
    }
    int o = 0;
    for (int i = 0; i < last && o < cap - 1; i++) out[o++] = path[i];
    out[o] = '\0';
}

static void ex_props_open(int idx)
{
    if (idx >= 0 && idx < ex_count) {
        ex_copy(ex_props_name, (int)sizeof ex_props_name, ex_rows[idx].name);
        ex_copy(ex_props_path, (int)sizeof ex_props_path, ex_rows[idx].full);
        ex_props_size = ex_rows[idx].size;
        ex_props_dir = ex_rows[idx].dir;
        ex_props_writable = vfs_writable(ex_rows[idx].full);
        ex_props_readonly = vfs_is_readonly(ex_rows[idx].full);
        ex_props_hidden = vfs_is_hidden(ex_rows[idx].full);
    } else {
        ex_copy(ex_props_path, (int)sizeof ex_props_path, ex_path);
        const char *bp = ex_path;
        for (const char *q = ex_path; *q; q++) if (*q == '/' && q[1]) bp = q + 1;
        ex_copy(ex_props_name, (int)sizeof ex_props_name, ex_path[0] ? bp : "C:");
        ex_props_size = 0;
        ex_props_dir = 1;
        ex_props_writable = vfs_writable(ex_props_path);
        ex_props_readonly = vfs_is_readonly(ex_props_path);
        ex_props_hidden = vfs_is_hidden(ex_props_path);
    }
    /* Folder totals. */
    ex_props_items = 0;
    ex_props_total = 0;
    ex_props_files = 0;
    ex_props_subdirs = 0;
    if (ex_props_dir) {
        char prefix[128]; int pn = 0;
        for (const char *p = ex_props_path; *p && pn < 120; p++) prefix[pn++] = *p;
        if (pn > 0 && prefix[pn-1] != '/') prefix[pn++] = '/';
        prefix[pn] = '\0';
        int plen = pn;
        char seen[96][128]; int seen_n = 0;
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            const char *nm = de.name;
            int ok = 1;
            for (int k = 0; k < plen; k++) {
                if (nm[k] != prefix[k]) { ok = 0; break; }
            }
            if (!ok) continue;
            const char *rest = nm + plen;
            if (*rest == '\0') continue;
            /* Every entry under the prefix adds its real bytes. Folders and
             * files at every depth add to the item count; intermediate folders
             * that are only implied by a nested path are counted once too. */
            int isdir = (de.flags & WC_ENTRY_DIR) != 0;
            if (!isdir) ex_props_total += (unsigned)de.size;
            {
                const char *sl = rest;
                while (*sl && *sl != '/') sl++;
                if (*sl == '\0') {
                    if (isdir) ex_props_subdirs++;
                    else ex_props_files++;
                }
            }
            char cur[128]; int cn = plen;
            for (int k = 0; k < plen && k < 127; k++) cur[k] = prefix[k];
            const char *seg = rest;
            while (*seg) {
                const char *slash = seg;
                while (*slash && *slash != '/') slash++;
                for (const char *q = seg; q < slash && cn < 127; q++) cur[cn++] = *q;
                cur[cn] = '\0';
                int is_leaf = (*slash == '\0');
                if (is_leaf) {
                    ex_props_items++;
                    if (isdir && seen_n < 96) {
                        int k = 0; while (cur[k] && k < 127) { seen[seen_n][k] = cur[k]; k++; }
                        seen[seen_n][k] = '\0';
                        seen_n++;
                    }
                } else {
                    int found = 0;
                    for (int s = 0; s < seen_n; s++)
                        if (strcmp(seen[s], cur) == 0) { found = 1; break; }
                    if (!found && seen_n < 96) {
                        int k = 0; while (cur[k] && k < 127) { seen[seen_n][k] = cur[k]; k++; }
                        seen[seen_n][k] = '\0';
                        seen_n++;
                        ex_props_items++;
                    }
                    cn++;
                    cur[cn++] = '/';
                    cur[cn] = '\0';
                }
                if (is_leaf) break;
                seg = slash + 1;
            }
        }
    } else {
        ex_props_total = ex_props_size;
    }
    /* Modification and creation dates (creation falls back to modification). */
    uint64_t mt = vfs_mtime(ex_props_path);
    uint64_t ct = vfs_ctime(ex_props_path);
    if (ct == 0) ct = mt;
    ex_fmt_day(mt, ex_props_date, (int)sizeof ex_props_date);
    ex_fmt_day(ct, ex_props_cdate, (int)sizeof ex_props_cdate);
    ex_parent_of(ex_props_path, ex_props_parent, (int)sizeof ex_props_parent);
    {
        unsigned long long amt = ex_props_dir ? (unsigned long long)ex_props_total
                                               : (unsigned long long)ex_props_size;
        struct wc_stat pst;
        ex_props_disk = 0;
        if (!ex_props_dir && vfs_stat(ex_props_path, &pst) == 0 && pst.blocks > 0)
            ex_props_disk = (unsigned long long)pst.blocks * 512ULL;
        else if (amt > 0)
            ex_props_disk = ((amt + 4095ULL) / 4096ULL) * 4096ULL;
    }
    ex_copy(ex_props_mime, (int)sizeof ex_props_mime, ex_mime_for(ex_props_name, ex_props_dir));
    ex_props_img_w = 0;
    ex_props_img_h = 0;
    if (!ex_props_dir) {
        const char *dot = 0;
        for (const char *q = ex_props_name; *q; q++) if (*q == '.') dot = q;
        if (dot && (ex_ends_with(dot, ".png") || ex_ends_with(dot, ".jpg") ||
                    ex_ends_with(dot, ".jpeg") || ex_ends_with(dot, ".bmp"))) {
            int iw = 0, ih = 0;
            if (photowin_decode_file(ex_props_path, &iw, &ih) != 0) {
                ex_props_img_w = iw;
                ex_props_img_h = ih;
            }
        }
    }
    ex_props = 1;
    ex_props_tab = 0;
    serial_write("wm: explorer properties "); serial_write(ex_props_name); serial_write("\n");
    {
        if (idx >= 0 && idx < ex_count)
            ex_copy(ex_props_type, (int)sizeof ex_props_type, ex_type_label(&ex_rows[idx]));
        else
            ex_copy(ex_props_type, (int)sizeof ex_props_type,
                    ex_props_dir ? tr("Dossier de fichiers") : tr("Fichier"));
        if (ex_props_readonly)
            ex_copy(ex_props_attr, (int)sizeof ex_props_attr, "Lecture seule");
        else if (ex_props_writable)
            ex_copy(ex_props_attr, (int)sizeof ex_props_attr,
                    ex_props_dir ? tr("Dossier, lecture/ecriture") : tr("Archive, lecture/ecriture"));
        else
            ex_copy(ex_props_attr, (int)sizeof ex_props_attr, "Lecture seule");
        if (ex_props_hidden) {
            int al = 0; while (ex_props_attr[al] && al < 40) al++;
            const char *hs = tr(", caché");
            for (int hi = 0; hs[hi] && al < (int)sizeof ex_props_attr - 1; hi++)
                ex_props_attr[al++] = hs[hi];
            ex_props_attr[al] = '\0';
        }
        serial_write("props: general name="); serial_write(ex_props_name);
        serial_write(" type="); serial_write(ex_props_type);
        serial_write(" size=");
        serial_write_dec((uint64_t)(ex_props_dir ? ex_props_total : ex_props_size));
        serial_write(" items=");
        serial_write_dec((uint64_t)ex_props_items);
        serial_write(" date="); serial_write(ex_props_date);
        serial_write(" creation="); serial_write(ex_props_cdate);
        serial_write(" attributes=");
        serial_write(ex_props_readonly ? "readonly"
                    : (ex_props_writable ? (ex_props_dir ? "dossier,writable" : "archive,writable")
                                         : "readonly"));
        if (ex_props_hidden) serial_write(",hidden");
        serial_write(" tabs general details security");
        serial_write(" disk="); serial_write_dec(ex_props_disk);
        serial_write(" files="); serial_write_dec((uint64_t)ex_props_files);
        serial_write(" subdirs="); serial_write_dec((uint64_t)ex_props_subdirs);
        serial_write(" mime="); serial_write(ex_props_mime);
        if (ex_props_img_w > 0 && ex_props_img_h > 0) {
            serial_write(" image="); serial_write_dec((uint64_t)ex_props_img_w);
            serial_write("x"); serial_write_dec((uint64_t)ex_props_img_h);
        }
        serial_write("\n");
        serial_write("props: attributes name="); serial_write(ex_props_name);
        serial_write(" readonly="); serial_write_dec((uint64_t)ex_props_readonly);
        serial_write(" hidden="); serial_write_dec((uint64_t)ex_props_hidden);
        serial_write(" archive="); serial_write_dec((uint64_t)!ex_props_dir);
        serial_write(" dir="); serial_write_dec((uint64_t)ex_props_dir);
        serial_write("\n");
    }
    if (ex_props_name[0] && ex_props_name[1] == ':' && ex_props_name[2] == '\0') {
        serial_write("props: drive ");
        serial_write(ex_props_name);
        serial_write("\n");
    } else {
        serial_write("props: file ");
        serial_write(ex_props_name);
        serial_write("\n");
    }
}

void explorer_show_properties_selected_inst(int inst)
{
    ex_inst_enter(inst);
    if (ex_count <= 0 || ex_sel < 0 || ex_sel >= ex_count) {
        serial_write("wm: explorer properties no selection\n");
        return;
    }
    ex_props_open(ex_sel);
    serial_write("wm: shortcut Alt+Entree properties\n");
    ex_save_current();
}

static void ex_draw_props(int x, int y, int w, int h, int mx, int my)
{
    (void)mx; (void)my;
    int pw = 440, ph = 320;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    if (px < x + 4) px = x + 4;
    if (py < y + 4) py = y + 4;
    gfx_blend_rect(x, y, w, h, C_BLACK_CHROME, 40);
    gfx_blend_rect(px + 6, py + 8, pw, ph, C_BLACK_CHROME, 60);
    gfx_round_rect(px, py, pw, ph, 8, C_BORDER_CHROME);
    gfx_round_rect(px + 1, py + 1, pw - 2, ph - 2, 7, C_WHITE_CHROME);
    gfx_blit_argb(wc_icon_pixels(ex_props_dir ? WC_ICON_FOLDER : WC_ICON_FILE_GENERIC, 24),
                  24, px + 18, py + 12);
    gfx_text_ui_bold(px + 50, py + 16, tr("proprietes"), C_INK_CHROME);
    /* Tabs: the same three pages a Windows file Properties window offers. */
    static const char *const tabs[3] = { "Général", "Détails", "Sécurité" };
    for (int t = 0; t < 3; t++) {
        int tx = px + 18 + t * 112, ty = py + 42;
        int on = (ex_props_tab == t);
        gfx_round_rect(tx, ty, 108, 24, 4, on ? C_ACCENT_CHROME : C_BTN_CHROME);
        gfx_frame(tx, ty, 108, 24, C_BORDER_CHROME);
        gfx_text_ui(tx + (108 - gfx_text_ui_width(tr(tabs[t]))) / 2, ty + 5, tr(tabs[t]),
                    on ? C_WHITE_CHROME : C_INK_CHROME);
    }
    int ry = py + 76;
    char typebuf[40];
    if (ex_props_dir) ex_copy(typebuf, (int)sizeof typebuf, "Dossier de fichiers");
    else if (ex_props_name[0] && ex_props_path[0]) {
        const char *dot = 0;
        for (const char *q = ex_props_name; *q; q++) if (*q == '.') dot = q;
        if (dot && (ex_ends_with(dot, ".exe"))) ex_copy(typebuf, (int)sizeof typebuf, "Application");
        else if (dot && ex_ends_with(dot, ".txt")) ex_copy(typebuf, (int)sizeof typebuf, "Document texte");
        else if (dot && ex_ends_with(dot, ".md")) ex_copy(typebuf, (int)sizeof typebuf, "Document Markdown");
        else if (dot && ex_ends_with(dot, ".csv")) ex_copy(typebuf, (int)sizeof typebuf, "Feuille de calcul CSV");
        else if (dot && ex_ends_with(dot, ".pdf")) ex_copy(typebuf, (int)sizeof typebuf, "Document PDF");
        else if (dot && ex_ends_with(dot, ".png")) ex_copy(typebuf, (int)sizeof typebuf, "Image");
        else if (dot && ex_ends_with(dot, ".bmp")) ex_copy(typebuf, (int)sizeof typebuf, "Image");
        else if (dot && ex_ends_with(dot, ".jpg")) ex_copy(typebuf, (int)sizeof typebuf, "Image");
        else ex_copy(typebuf, (int)sizeof typebuf, "Fichier");
    } else ex_copy(typebuf, (int)sizeof typebuf, "Fichier");
    char sz[48]; int sn = 0;
    unsigned long long amount = ex_props_dir ? (unsigned long long)ex_props_total
                                             : (unsigned long long)ex_props_size;
    char tmp[24]; int ti = 0;
    if (amount == 0) tmp[ti++] = '0';
    while (amount > 0) { tmp[ti++] = (char)('0' + amount % 10); amount /= 10; }
    while (ti > 0) sz[sn++] = tmp[--ti];
    if (ex_props_dir) {
        const char *u = tr(" octets"); /* item count is on the details tab */
        for (int i = 0; u[i]; i++) sz[sn++] = u[i];
    } else {
        const char *u = tr(" octets");
        for (int i = 0; u[i]; i++) sz[sn++] = u[i];
    }
    sz[sn] = '\0';
    if (ex_props_tab == 0) {
        int step = ex_props_dir ? 18 : 20;
        char diskbuf[48];
        ex_fmt_u64(ex_props_disk, diskbuf, 24);
        int dn = ex_len(diskbuf);
        const char *du = tr(" octets");
        for (int i = 0; du[i] && dn < 46; i++) diskbuf[dn++] = du[i];
        diskbuf[dn] = '\0';
        char fbuf[24], sbuf[24];
        ex_fmt_u64((unsigned long long)ex_props_files, fbuf, (int)sizeof fbuf);
        ex_fmt_u64((unsigned long long)ex_props_subdirs, sbuf, (int)sizeof sbuf);
        gfx_text_ui(px + 20, ry, tr("Nom"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, ex_props_name, pw - 180, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Type"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, tr(typebuf), pw - 180, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Emplacement"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, ex_props_parent[0] ? ex_props_parent : "C:\\",
                             pw - 180, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Taille"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, sz, C_INK_CHROME);
        ry += step;
        if (ex_props_dir) {
            gfx_text_ui(px + 20, ry, tr("Fichiers"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, fbuf, C_INK_CHROME);
            ry += step;
            gfx_text_ui(px + 20, ry, tr("Sous-dossiers"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, sbuf, C_INK_CHROME);
            ry += step;
        } else {
            gfx_text_ui(px + 20, ry, tr("Taille sur le disque"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, diskbuf, C_INK_CHROME);
            ry += step;
        }
        gfx_text_ui(px + 20, ry, tr("Date de création"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, ex_props_cdate, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Date de modification"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, ex_props_date, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Attributs"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, tr(ex_props_attr), pw - 180, C_INK_CHROME);
        /* Real attribute checkboxes. */
        int cbx = px + 20, cby = py + 244;
        gfx_round_rect(cbx, cby, 14, 14, 2, C_WHITE_CHROME);
        gfx_frame(cbx, cby, 14, 14, C_BORDER_CHROME);
        if (ex_props_readonly) {
            gfx_fill(cbx + 3, cby + 3, 8, 8, C_ACCENT_CHROME);
        }
        gfx_text_ui(cbx + 20, cby, tr("Lecture seule"), C_INK_CHROME);
        int cb2 = px + 190;
        gfx_round_rect(cb2, cby, 14, 14, 2, C_WHITE_CHROME);
        gfx_frame(cb2, cby, 14, 14, C_BORDER_CHROME);
        if (ex_props_hidden) {
            gfx_fill(cb2 + 3, cby + 3, 8, 8, C_ACCENT_CHROME);
        }
        gfx_text_ui(cb2 + 20, cby, tr("Caché"), C_INK_CHROME);
    } else if (ex_props_tab == 1) {
        int step = 21;
        ry = py + 70;
        gfx_text_ui(px + 20, ry, tr("Type"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, tr(typebuf), C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Type MIME"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, ex_props_mime, pw - 180, C_INK_CHROME);
        ry += step;
        if (ex_props_img_w > 0 && ex_props_img_h > 0) {
            char dims[32]; int dn = 0;
            ex_fmt_u64((unsigned long long)ex_props_img_w, dims, 12);
            dn = ex_len(dims); dims[dn++] = ' '; dims[dn++] = 'x'; dims[dn++] = ' ';
            char hbuf[12]; ex_fmt_u64((unsigned long long)ex_props_img_h, hbuf, 12);
            for (int i = 0; hbuf[i] && dn < 30; i++) dims[dn++] = hbuf[i];
            dims[dn] = '\0';
            gfx_text_ui(px + 20, ry, tr("Dimensions"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, dims, C_INK_CHROME);
            ry += step;
        }
        gfx_text_ui(px + 20, ry, tr("Taille"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, sz, C_INK_CHROME);
        ry += step;
        if (ex_props_dir) {
            char fbuf[24], sbuf[24];
            ex_fmt_u64((unsigned long long)ex_props_files, fbuf, (int)sizeof fbuf);
            ex_fmt_u64((unsigned long long)ex_props_subdirs, sbuf, (int)sizeof sbuf);
            gfx_text_ui(px + 20, ry, tr("Fichiers"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, fbuf, C_INK_CHROME);
            ry += step;
            gfx_text_ui(px + 20, ry, tr("Sous-dossiers"), C_MUTED_CHROME);
            gfx_text_ui(px + 160, ry, sbuf, C_INK_CHROME);
            ry += step;
        }
        gfx_text_ui(px + 20, ry, tr("Date de création"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, ex_props_cdate, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Date de modification"), C_MUTED_CHROME);
        gfx_text_ui(px + 160, ry, ex_props_date, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Attributs"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, tr(ex_props_attr), pw - 180, C_INK_CHROME);
        ry += step;
        gfx_text_ui(px + 20, ry, tr("Chemin"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 160, ry, ex_props_path, pw - 180, C_INK_CHROME);
    } else {
        gfx_text_ui(px + 20, ry, tr("Propriétaire"), C_MUTED_CHROME);
        gfx_text_ui(px + 130, ry, tr("utilisateur"), C_INK_CHROME);
        ry += 24;
        gfx_text_ui(px + 20, ry, tr("Accès"), C_MUTED_CHROME);
        gfx_text_ui(px + 130, ry, ex_props_writable ? tr("Lecture et écriture") : tr("Lecture seule"),
                    C_INK_CHROME);
        ry += 24;
        gfx_text_ui(px + 20, ry, tr("Chemin"), C_MUTED_CHROME);
        gfx_text_ui_ellipsis(px + 130, ry, ex_props_path, pw - 150, C_INK_CHROME);
    }
    gfx_round_rect(px + pw - 112, py + ph - 44, 92, 28, 4, C_ACCENT_CHROME);
    gfx_round_rect(px + pw - 112, py + ph - 44, 92, 28, 4, C_ACCENT_CHROME);
    gfx_text_ui(px + pw - 112 + (92 - gfx_text_ui_width("OK")) / 2,
                py + ph - 36, "OK", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(px + pw - 204, py + ph - 44, 84, 28, 4, C_BTN_CHROME);
    gfx_frame(px + pw - 204, py + ph - 44, 84, 28, C_BORDER_CHROME);
    gfx_text_ui(px + pw - 204 + (84 - gfx_text_ui_width(tr("Annuler"))) / 2,
                py + ph - 36, tr("Annuler"), C_INK_CHROME);
}

#define EX_THUMB 24
static char   ex_thumb_path[32][96];
static uint32_t ex_thumb_px[32][EX_THUMB * EX_THUMB];
static int8_t ex_thumb_ok[32];
static int    ex_thumb_n = 0;

static uint32_t ex_rd_le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }

/* Decode a .bmp into a EX_THUMB x EX_THUMB thumbnail. Returns 1 on success. */
static int ex_decode_thumb(const char *path, uint32_t *out)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return 0;
    static uint8_t buf[256 * 1024];
    int have = 0;
    while (have < (int)sizeof buf) {
        int64_t got = vfs_read(fd, buf + have, (int)sizeof buf - have);
        if (got <= 0) break;
        have += (int)got;
    }
    vfs_close(fd);
    if (have < 54) return 0;
    if (buf[0] != 'B' || buf[1] != 'M') return 0;
    uint32_t off = ex_rd_le32(buf + 10);
    int w = (int)ex_rd_le32(buf + 18);
    int h = (int)ex_rd_le32(buf + 22);
    int bpp = buf[28] | (buf[29] << 8);
    int topdown = h < 0;
    if (topdown) h = -h;
    if (w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
    if (bpp != 24 && bpp != 32) return 0;
    int row = ((w * (bpp / 8) + 3) / 4) * 4;
    if ((int)off + row * h > have) return 0;
    for (int ty = 0; ty < EX_THUMB; ty++) {
        for (int tx = 0; tx < EX_THUMB; tx++) {
            int sx = tx * w / EX_THUMB;
            int sy = ty * h / EX_THUMB;
            int srcrow = topdown ? sy : (h - 1 - sy);
            const uint8_t *p = buf + off + srcrow * row + sx * (bpp / 8);
            uint8_t b = p[0], g = p[1], r = p[2];
            out[ty * EX_THUMB + tx] = (0xFFu << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
    }
    return 1;
}

/* Get thumbnail pixels (EX_THUMB^2) for path, or NULL on failure. Cached. */
static const uint32_t *ex_thumb_get(const char *path)
{
    for (int i = 0; i < ex_thumb_n; i++) {
        if (strcmp(ex_thumb_path[i], path) == 0) {
            if (ex_thumb_ok[i]) return ex_thumb_px[i];
            return 0;
        }
    }
    if (ex_thumb_n >= 32) {
        /* evict oldest */
        for (int i = 1; i < 32; i++) {
            ex_copy(ex_thumb_path[i-1], 96, ex_thumb_path[i]);
            ex_thumb_ok[i-1] = ex_thumb_ok[i];
            for (int k = 0; k < EX_THUMB*EX_THUMB; k++) ex_thumb_px[i-1][k] = ex_thumb_px[i][k];
        }
        ex_thumb_n = 31;
    }
    int slot = ex_thumb_n++;
    ex_copy(ex_thumb_path[slot], 96, path);
    ex_thumb_ok[slot] = ex_decode_thumb(path, ex_thumb_px[slot]) ? 1 : -1;
    if (ex_thumb_ok[slot] == 1) {
        serial_write("explorer: thumbnail drawn\n");
        return ex_thumb_px[slot];
    }
    return 0;
}

static int ex_grid_cols(int list_cw)
{
    int cols = (list_cw - 16) / 96;
    if (cols < 1) cols = 1;
    if (cols > 8) cols = 8;
    return cols;
}

/* Vues en grille : grandes icones (1) et tuiles (3). */
static int ex_grid_mode(void)
{
    return ex_view == 1 || ex_view == 3;
}

static int ex_cell_h(void)
{
    return ex_view == 3 ? 116 : 86;
}

static void ex_log_order(void)
{
    serial_write("wm: explorer order");
    int lim = ex_count < 10 ? ex_count : 10;
    for (int i = 0; i < lim; i++) {
        serial_write(" ");
        serial_write(ex_rows[i].name);
    }
    serial_write("\n");
}

static const char *ex_row_label(const struct ex_row *r, char *out, int cap)
{
    const char *name = r->name;
    if (!ex_show_ext || r->dir || cap < 2 || name[0] == '.') {
        ex_copy(out, cap, name);
        return out;
    }
    int dot = -1;
    for (int i = 0; name[i]; i++) if (name[i] == '.') dot = i;
    if (dot <= 0) {
        ex_copy(out, cap, name);
        return out;
    }
    int n = dot < cap - 1 ? dot : cap - 1;
    for (int i = 0; i < n; i++) out[i] = name[i];
    out[n] = '\0';
    return out;
}

static void ex_toggle_show_ext(void)
{
    ex_show_ext = !ex_show_ext;
    ex_scan();
    ex_path_save();
    serial_write("wm: explorer rows ");
    serial_write_dec((uint64_t)ex_count);
    serial_write("\n");
    {
        int pick = -1;
        for (int i = 0; i < ex_count; i++) {
            if (ex_rows[i].dir) continue;
            const char *nm = ex_rows[i].name;
            if (nm[0] == '.') continue;
            int dot = -1;
            for (int k = 0; nm[k]; k++) if (nm[k] == '.') dot = k;
            if (dot > 0 && dot < (int)strlen(nm) - 1) { pick = i; break; }
        }
        if (pick < 0 && ex_count > 0) pick = 0;
        if (pick >= 0) {
            char lbuf[72];
            ex_row_label(&ex_rows[pick], lbuf, (int)sizeof lbuf);
            serial_write("wm: explorer first label ");
            serial_write(lbuf);
            serial_write("\n");
        }
    }
    serial_write(ex_show_ext ? "wm: explorer show extensions on\n" : "wm: explorer show extensions off\n");
    klog("wm: explorer show extensions %s", ex_show_ext ? "on" : "off");
    ex_status_set(ex_show_ext ? tr("Extensions affichees") : tr("Extensions masquees"));
}

static void ex_toggle_show_hidden(void)
{
    ex_show_hidden = !ex_show_hidden;
    ex_scan();
    ex_path_save();
    serial_write("wm: explorer rows ");
    serial_write_dec((uint64_t)ex_count);
    serial_write("\n");
    serial_write(ex_show_hidden ? "wm: explorer show hidden on\n" : "wm: explorer show hidden off\n");
    klog("wm: explorer show hidden %s", ex_show_hidden ? "on" : "off");
    ex_status_set(ex_show_hidden ? tr("Fichiers caches affiches") : tr("Fichiers caches masques"));
}

static void ex_details_set(int on)
{
    on = on ? 1 : 0;
    ex_preview_on = on;
    desktop_request_paint();
    serial_write(on ? "wm: explorer details on\n" : "wm: explorer details off\n");
    serial_write(on ? "wm: explorer preview on\n" : "wm: explorer preview off\n");
    klog(on ? "wm: explorer details on" : "wm: explorer details off");
}

static int ex_primary_sel(void)
{
    if (ex_sel >= 0 && ex_sel < ex_count) return ex_sel;
    for (int i = 0; i < ex_count; i++) if (ex_selected[i]) return i;
    return -1;
}

static const char *ex_rows_name(int r)
{
    return (r == 0) ? tr("compacte") : (r == 2) ? tr("grande") : tr("normale");
}

static void ex_rib_share(void)
{
    int idx = ex_primary_sel();
    if (idx < 0) { ex_status_set(tr("selectionnez_un_element")); return; }
    char win[256];
    ex_display_path(ex_rows[idx].full, win, (int)sizeof win);
    int n = 0;
    while (win[n] && n < 2047) { wc_clip[n] = win[n]; n++; }
    wc_clip[n] = '\0';
    wc_clip_len = n;
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    serial_write("wm: explorer share ");
    serial_write(win);
    serial_write("\n");
    klog("wm: explorer share %s", win);
    ex_status_set(tr("Partage: chemin copie"));
}

static void ex_rib_print(void)
{
    int idx = ex_primary_sel();
    if (idx < 0) { ex_status_set(tr("selectionnez_un_element")); return; }
    const char *full = ex_rows[idx].full;
    const char *base = ex_base(full);
    static char body[2048];
    int bn = 0;
    const char *hdr = "WindClone - Impression Explorateur\nFichier: ";
    for (int i = 0; hdr[i] && bn < (int)sizeof body - 4; i++) body[bn++] = hdr[i];
    for (int i = 0; full[i] && bn < 128; i++) body[bn++] = full[i];
    body[bn++] = '\n'; body[bn] = '\0';
    if (!ex_rows[idx].dir && ex_ends_with(full, ".txt")) {
        int fd = vfs_open(full);
        if (fd >= 0) {
            int got = (int)vfs_read(fd, body + bn, (uint64_t)(sizeof body - bn - 2));
            vfs_close(fd);
            if (got > 0) bn += got;
        }
    } else {
        const char *tp = "Element: ";
        for (int i = 0; tp[i] && bn < (int)sizeof body - 20; i++) body[bn++] = tp[i];
        for (int i = 0; base[i] && bn < (int)sizeof body - 20; i++) body[bn++] = base[i];
        body[bn++] = '\n'; body[bn] = '\0';
    }
    char path[160]; int bytes = 0;
    if (printpreview_emit("explorer", base, body, bn, path, (int)sizeof path, &bytes) == 0) {
        serial_write("wm: explorer print ");
        serial_write(full);
        serial_write("\n");
        serial_write("explorer: print ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)bytes);
        serial_write("\n");
        ex_status_set(tr("Impression envoyee"));
    } else {
        serial_write("wm: explorer print failed\n");
        ex_status_set(tr("Impression impossible"));
    }
}

static void ex_set_view(int v)
{
    if (v < 0) v = 0;
    if (v > 3) v = 3;
    ex_view = v;
    ex_page = 0;
    ex_path_save();
    ex_status_set(tr("Vue changee"));
    serial_write("wm: explorer view ");
    serial_write_dec((uint64_t)ex_view);
    serial_write("\n");
    serial_write("wm: explorer view name ");
    serial_write(ex_view == 0 ? "details" : ex_view == 2 ? "liste" : (ex_view == 3 ? "tuiles" : "grandes icones"));
    serial_write("\n");
    serial_write("wm: explorer view selection ");
    if (ex_sel >= 0 && ex_sel < ex_count) serial_write(ex_rows[ex_sel].name);
    else serial_write("-");
    serial_write("\n");
}

static void ex_sort_by(int col)
{
    if (col < 0) col = 0;
    if (col > 4) col = 4;
    if (ex_sort_col == col)
        ex_sort_asc = !ex_sort_asc;
    else {
        ex_sort_col = col;
        ex_sort_asc = 1;
    }
    ex_page = 0;
    ex_scan();
    ex_path_save();
    serial_write("wm: explorer sort col ");
    serial_write_dec((uint64_t)ex_sort_col);
    serial_write(" asc ");
    serial_write_dec((uint64_t)ex_sort_asc);
    serial_write("\n");
    if (ex_sort_col == 0) {
        serial_write("wm: explorer sort name ");
        serial_write(ex_sort_asc ? "asc" : "desc");
        serial_write("\n");
    } else if (ex_sort_col == 4) {
        serial_write("wm: explorer sort orig ");
        serial_write(ex_sort_asc ? "asc" : "desc");
        serial_write("\n");
    }
    ex_log_order();
    if (ex_count > 0) {
        serial_write("wm: explorer top ");
        serial_write(ex_rows[0].name);
        serial_write("\n");
    }
}

static void ex_send_menu_rect(int x, int y, int w, int h, int *sx, int *sy)
{
    int menu_w = 160;
    int item_h = 22;
    int rx = x + ex_ctx_x + menu_w - 4;
    if (rx + 140 > x + w) rx = x + ex_ctx_x - 136;
    int ry = y + ex_ctx_y + 4 + 11 * item_h;
    if (ry + 74 > y + h) ry = y + h - 78;
    if (rx < x) rx = x;
    if (ry < y) ry = y;
    *sx = rx;
    *sy = ry;
}

static void ex_view_menu_rect(int x, int y, int w, int h, int *vx, int *vy)
{
    int menu_w = 160;
    int item_h = 22;
    int rx = x + ex_ctx_x + menu_w - 4;
    if (rx + 140 > x + w) rx = x + ex_ctx_x - 136;
    int ry = y + ex_ctx_y + 4 + (ex_ctx_idx < 0 ? 4 : 15) * item_h;
    if (ry + 162 > y + h) ry = y + h - 166;
    if (rx < x) rx = x;
    if (ry < y) ry = y;
    *vx = rx;
    *vy = ry;
}

static void ex_sort_menu_rect(int x, int y, int w, int h, int *sx, int *sy)
{
    int menu_w = 160;
    int item_h = 22;
    int rx = x + ex_ctx_x + menu_w - 4;
    if (rx + 150 > x + w) rx = x + ex_ctx_x - 146;
    int ry = y + ex_ctx_y + 4 + 3 * item_h;
    if (ry + 96 > y + h) ry = y + h - 100;
    if (rx < x) rx = x;
    if (ry < y) ry = y;
    *sx = rx;
    *sy = ry;
}

static void ex_scroll_by(int delta_rows)
{
    if (delta_rows == 0 || ex_count <= 0)
        return;
    int total = ex_count;
    if (ex_grid_mode()) {
        int list_cw = ex_win_w - EX_SIDE_W - ex_preview_w(ex_win_w);
        int cols = ex_grid_cols(list_cw);
        total = (ex_count + cols - 1) / cols;
    }
    int vis = ex_vis > 0 ? ex_vis : 1;
    int max_top = total > vis ? total - vis : 0;
    int top = ex_page + delta_rows;
    if (top < 0) top = 0;
    if (top > max_top) top = max_top;
    if (top != ex_page) {
        ex_page = top;
        serial_write("wm: explorer scroll ");
        serial_write_dec((uint64_t)ex_page);
        serial_write(" ");
        serial_write_dec((uint64_t)max_top);
        serial_write("\n");
    }
}

static void explorer_draw_body(int x, int y, int w, int h)
{
    int mx = mouse_x();
    int my = mouse_y();

    ex_win_x = x;
    ex_win_y = y;
    ex_win_w = w;
    ex_win_h = h;
    ex_favs_ensure_loaded();
    ex_scan();
    if (ex_hist_n <= 0) ex_hist_push(ex_path);

    /* Tab bar (Windows 11 style), translucent like the rest of the glass. */
    gfx_blend_rect(x, y, w, 24, w11_layer(), 70);
    {
        static int tab_glass_logged = 0;
        if (!tab_glass_logged) {
            tab_glass_logged = 1;
            serial_write("wm: explorer tab bar translucent alpha=70\n");
        }
    }
    int tabx = x + 4;
    int tmx = mouse_x(), tmy = mouse_y();
    for (int t = 0; t < ex_tab_count; t++) {
        int tw = 122;
        int hot = tmx >= tabx && tmx < tabx + tw && tmy >= y + 2 && tmy < y + 23;
        if (t == ex_tab_active) {
            ex_glass_box(tabx, y + 2, tw, 21, 7, C_WHITE_CHROME, C_BORDER_CHROME, 150);
            gfx_round_rect(tabx + 8, y + 2, tw - 16, 2, 1, C_ACCENT_CHROME);
        } else if (ex_tab_drop_hot == t || (ex_tab_drag_active && t == ex_tab_drag_from) || hot) {
            gfx_round_blend_rect(tabx, y + 2, tw, 21, 6,
                                 ex_tab_drop_hot == t ? C_SEL_CHROME : C_HOVER_CHROME, 110);
        }
        if (ex_tab_drop_hot == t) gfx_frame(tabx, y + 2, tw, 21, C_ACCENT_CHROME);
        gfx_text_ui_ellipsis(tabx + 8, y + 7, ex_tab_path[t][0] ? ex_tab_path[t] : tr("Nouvel onglet"), tw - 28, C_INK_CHROME);
        gfx_text_ui(tabx + tw - 16, y + 6, "x", hot ? C_INK_CHROME : C_MUTED_CHROME);
        tabx += tw + 4;
    }
    if (ex_tab_drag_active && ex_tab_drag_target >= 0 && ex_tab_drag_target < ex_tab_count) {
        int ix = x + 4 + ex_tab_drag_target * 124;
        gfx_fill(ix + 90, y + 2, 3, 20, C_ACCENT_CHROME);
    }
    if (ex_tab_count < 4) {
        if (tmx >= tabx && tmx < tabx + 24 && tmy >= y + 2 && tmy < y + 23)
            gfx_round_rect(tabx, y + 2, 24, 21, 6, C_HOVER_CHROME);
        gfx_text_ui(tabx + 8, y + 7, "+", C_INK_CHROME);
    }
    /* Bascule de vue Détails / Tuiles, dans la barre d'outils. */
    {
        int tgx = x + w - 310;
        int tgy = y + 3;
        int dact = (ex_view == 0), tact = (ex_view == 3);
        int dhot = tmx >= tgx && tmx < tgx + 58 && tmy >= tgy && tmy < tgy + 20;
        int thot = tmx >= tgx + 60 && tmx < tgx + 118 && tmy >= tgy && tmy < tgy + 20;
        gfx_round_rect(tgx, tgy, 58, 20, 6,
                       dact ? C_ACTIVE_CHROME : dhot ? C_HOVER_CHROME : C_WHITE_CHROME);
        gfx_round_rect(tgx, tgy, 58, 20, 6, dact ? C_ACCENT_CHROME : C_BORDER_CHROME);
        gfx_text_ui(tgx + (58 - gfx_text_ui_width(tr("Détails"))) / 2, tgy + 4, tr("Détails"),
                    dact ? C_ACCENT_CHROME : C_INK_CHROME);
        gfx_round_rect(tgx + 60, tgy, 58, 20, 6,
                       tact ? C_ACTIVE_CHROME : thot ? C_HOVER_CHROME : C_WHITE_CHROME);
        gfx_round_rect(tgx + 60, tgy, 58, 20, 6, tact ? C_ACCENT_CHROME : C_BORDER_CHROME);
        gfx_text_ui(tgx + 60 + (58 - gfx_text_ui_width(tr("Tuiles"))) / 2, tgy + 4,
                    tr("Tuiles"), tact ? C_ACCENT_CHROME : C_INK_CHROME);
    }
    /* Command bar: onglet Accueil et ruban compact, translucent. */
    gfx_blend_rect(x, y + 24, w, EX_CMD_H - 24, w11_layer(), 70);
    w11_separator(x, y + 24, w);
    if (ex_rib_tab == 1) gfx_round_rect(x + w - 152, y + 3, 64, 20, 6, C_ACTIVE_CHROME);
    gfx_text_ui_bold(x + w - 146, y + 7, tr("Partage"), ex_rib_tab == 1 ? C_ACCENT_CHROME : C_MUTED_CHROME);
    if (ex_rib_tab == 1) gfx_fill(x + w - 140, y + 21, 40, 2, C_ACCENT_CHROME);
    if (ex_rib_tab == 0) gfx_round_rect(x + w - 78, y + 3, 66, 20, 6, C_ACTIVE_CHROME);
    gfx_text_ui_bold(x + w - 72, y + 7, tr("Accueil"), ex_rib_tab == 0 ? C_ACCENT_CHROME : C_MUTED_CHROME);
    if (ex_rib_tab == 0) gfx_fill(x + w - 66, y + 21, 42, 2, C_ACCENT_CHROME);
    if (strcmp(ex_path, tr("recycle_bin")) == 0) {
        gfx_text_ui(x + 16, y + 38, tr("Corbeille"), C_MUTED_CHROME);
        int rx = x + w - 12 - 100;
        ex_draw_button(rx, y + 27, 100, 30, tr("Restaurer"), WC_ICON_COPY, ex_has_selection(), mx, my);
        int ax = rx - 8 - 136;
        ex_draw_button(ax, y + 27, 136, 30, tr("Restaurer tout"), WC_ICON_COPY, ex_count > 0, mx, my);
        int vx = ax - 8 - 152;
        ex_draw_button(vx, y + 27, 152, 30, tr("Vider la corbeille"), WC_ICON_DELETE, ex_count > 0, mx, my);
    } else if (ex_rib_tab == 1) {
        int ry = y + 27;
        ex_draw_ribbon_button(x + 8, ry, 96, 30, "Partager", ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 112, ry, 112, 30, tr("Envoyer vers"), ex_has_selection(), ex_rib_send_open, mx, my);
        ex_draw_ribbon_button(x + 232, ry, 92, 30, tr("Imprimer"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 332, ry, 144, 30, tr("Copier le chemin"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 484, ry, 100, 30, tr("proprietes"), 1, 0, mx, my);
    } else {
        int ry = y + 27;
        ex_draw_ribbon_button(x + 8, ry, 84, 30, tr("new_folder"), 1, 0, mx, my);
        ex_draw_ribbon_button(x + 96, ry, 96, 30, tr("copy"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 196, ry, 84, 30, tr("cut"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 284, ry, 84, 30, tr("paste"), fileclip_count() > 0, 0, mx, my);
        ex_draw_ribbon_button(x + 372, ry, 60, 30, tr("rename"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 436, ry, 62, 30, tr("Actualiser"), 1, 0, mx, my);
        ex_draw_ribbon_button(x + 502, ry, 56, 30, tr("Trier par"), 1, ex_rib_sort_open, mx, my);
        ex_draw_ribbon_button(x + 562, ry, 56, 30, tr("delete"), ex_has_selection(), 0, mx, my);
        ex_draw_ribbon_button(x + 622, ry, 58, 30, tr("Affichage"), 1, ex_rib_view_open, mx, my);
        /* Le volet de details reste a droite du ruban, meme zone de clic. */
        ex_draw_ribbon_button(x + w - 74, ry, 68, 30, tr("Détails"), 1, ex_preview_on, mx, my);
    }
    gfx_fill(x, y + EX_CMD_H - 1, w, 1, C_BORDER_CHROME);

    int cy = y + EX_CMD_H;
    int ch = h - EX_CMD_H;
    ex_draw_sidebar(x, cy, w, ch, mx, my);

    int cx0 = x + EX_SIDE_W;
    int cw = w - EX_SIDE_W;
    int preview_w = ex_preview_w(w);
    int list_cw = cw - preview_w;

    /* Address bar: a back button, the breadcrumb, and a search field drawn as
     * a field because a search that does nothing is not worth a hit test. */
    int ay = cy + 8;
    int back_on = (ex_hist_i > 0);
    int bhot = mx >= cx0 + 8 && mx < cx0 + 40 && my >= ay && my < ay + 30;
    if (bhot && back_on)
        gfx_round_rect(cx0 + 8, ay, 32, 30, 4, C_HOVER_CHROME);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_ARROW_BACK, 16), 16, cx0 + 16, ay + 7,
                       back_on ? C_INK_CHROME : C_MUTED_CHROME);

    int fwd_on = (ex_hist_i >= 0 && ex_hist_i < ex_hist_n - 1);
    int fhot = mx >= cx0 + 44 && mx < cx0 + 76 && my >= ay && my < ay + 30;
    if (fhot && fwd_on)
        gfx_round_rect(cx0 + 44, ay, 32, 30, 4, C_HOVER_CHROME);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_RIGHT, 16), 16, cx0 + 52, ay + 7,
                       fwd_on ? C_INK_CHROME : C_MUTED_CHROME);

    w11_box(cx0 + 82, ay, cw - 286, 30, 6, C_WHITE_CHROME,
            ex_addr_edit ? C_ACCENT_CHROME : C_BORDER_CHROME);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_FOLDER, 16), 16, cx0 + 90, ay + 7);
    char crumb[128];
    if (ex_addr_edit)
        ex_copy(crumb, (int)sizeof crumb, ex_addr);
    else
        ex_display_path(ex_path, crumb, (int)sizeof crumb);

    ex_crumb_n = 0;
    if (!ex_addr_edit) {
        int ai = -1;
        for (int i = 0; i < EX_ALIAS_N; i++) {
            int l = ex_len(ex_aliases[i].flat);
            if (ex_ci_prefix(ex_path, ex_aliases[i].flat) &&
                (ex_path[l] == '\0' || ex_path[l] == '/')) {
                ai = i;
                break;
            }
        }
        char alias_flat[96] = "";
        const char *prefix_win = "";
        const char *tail = ex_path;
        if (ai >= 0) {
            prefix_win = ex_aliases[ai].win;
            int l = ex_len(ex_aliases[ai].flat);
            tail = ex_path + l;
            ex_copy(alias_flat, (int)sizeof alias_flat, ex_aliases[ai].flat);
        }
        int sx = cx0 + 114;
        /* prefix segments -> alias root */
        char seg[64];
        const char *p = prefix_win;
        while (*p != '\0' && ex_crumb_n < 16) {
            int si = 0;
            while (*p != '\0' && *p != '/' && si < 63)
                seg[si++] = *p++;
            seg[si] = '\0';
            if (si > 0) {
                int w = gfx_text_ui_width(seg);
                ex_crumb_x[ex_crumb_n] = sx;
                ex_crumb_w[ex_crumb_n] = w;
                ex_copy(ex_crumb_path[ex_crumb_n], 96, alias_flat);
                ex_crumb_n++;
                sx += w + gfx_text_ui_width(" \\ ");
            }
            if (*p == '/') p++;
        }
        while (*tail == '/') tail++;
        char flat_acc[96];
        ex_copy(flat_acc, (int)sizeof flat_acc, alias_flat);
        const char *t = tail;
        while (*t != '\0' && ex_crumb_n < 16) {
            char comp[64];
            int ci = 0;
            while (*t != '\0' && *t != '/' && ci < 63)
                comp[ci++] = *t++;
            comp[ci] = '\0';
            if (ci > 0) {
                if (flat_acc[0] == '\0')
                    ex_copy(flat_acc, (int)sizeof flat_acc, comp);
                else {
                    int la = ex_len(flat_acc);
                    if (la < 94) {
                        flat_acc[la] = '/';
                        ex_copy(flat_acc + la + 1, 95 - la, comp);
                    }
                }
                int w = gfx_text_ui_width(comp);
                ex_crumb_x[ex_crumb_n] = sx;
                ex_crumb_w[ex_crumb_n] = w;
                ex_copy(ex_crumb_path[ex_crumb_n], 96, flat_acc);
                ex_crumb_n++;
                sx += w + gfx_text_ui_width(" \\ ");
            }
            if (*t == '/') t++;
        }
    }

    if (ex_addr_edit && ex_addr_fresh) {
        int tw = gfx_text_ui_width(crumb);
        int maxw = cw - 286 - 44;
        if (tw > maxw) tw = maxw;
        gfx_round_rect(cx0 + 111, ay + 4, tw + 6, 22, 3, C_ACCENT_CHROME);
        gfx_text_ui(cx0 + 114, ay + 8, crumb, C_WHITE_CHROME);
    } else if (ex_addr_edit) {
        gfx_text_ui(cx0 + 114, ay + 8, crumb, C_INK_CHROME);
    } else {
        gfx_text_ui_ellipsis(cx0 + 114, ay + 8, crumb, cw - 286 - 44, C_INK_CHROME);
    }
    if (ex_addr_edit && !ex_addr_fresh)
        gfx_fill(cx0 + 114 + gfx_text_ui_width(crumb), ay + 7, 1, 15, C_INK_CHROME);

    /* View selector button. */
    int view_x = cx0 + cw - 260;
    static const char *const view_labels[4] = { "D", "G", "L", "T" };
    int vlabel = (ex_view >= 0 && ex_view < 4) ? ex_view : 0;
    w11_box(view_x, ay, 28, 30, 6, (mx>=view_x&&mx<view_x+28&&my>=ay&&my<ay+30)?w11_hover():C_WHITE_CHROME, C_BORDER_CHROME);
    gfx_text_ui(view_x + 9, ay + 7, view_labels[vlabel], C_INK_CHROME);

    /* Star button: pin/unpin the current folder as a favorite. */
    int star_x = cx0 + cw - 226;
    int star_on = (ex_fav_index(ex_path) >= 0);
    w11_box(star_x, ay, 28, 30, 6, (mx>=star_x&&mx<star_x+28&&my>=ay&&my<ay+30)?w11_hover():C_WHITE_CHROME, C_BORDER_CHROME);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_SHORTCUT, 16), 16, star_x + 6, ay + 7,
                       star_on ? C_ACCENT_CHROME : C_MUTED_CHROME);

    /* Recent paths button (puce). */
    int rec_x = cx0 + cw - 196;
    w11_box(rec_x, ay, 28, 30, 6, (mx>=rec_x&&mx<rec_x+28&&my>=ay&&my<ay+30)?w11_hover():C_WHITE_CHROME, C_BORDER_CHROME);
    gfx_text_ui(rec_x + 10, ay + 7, "•", C_INK_CHROME);
    if (ex_recent_open) {
        int ry = cy + 40;
        int rw = 170;
        int rx = cx0 + cw - 260;
        gfx_round_rect(rx, ry, rw, ex_hist_n * 18 + 4, 4, C_WHITE_CHROME);
        gfx_round_rect(rx, ry, rw, ex_hist_n * 18 + 4, 4, C_BORDER_CHROME);
        for (int i = 0; i < ex_hist_n; i++) {
            char cr[96]; ex_display_path(ex_hist[i], cr, 96);
            gfx_text_ui(rx + 6, ry + 2 + i * 18, cr, C_INK_CHROME);
        }
    }

    w11_box(cx0 + cw - 194, ay, 186, 30, 6, C_WHITE_CHROME,
            (mx>=cx0+cw-194&&mx<cx0+cw-8&&my>=ay&&my<ay+30) ? C_ACCENT_CHROME : C_BORDER_CHROME);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_SEARCH, 16), 16, cx0 + cw - 184, ay + 7);
    if (ex_filter_len > 0 || ex_search_edit)
        gfx_text_ui(cx0 + cw - 162, ay + 8, ex_filter_len > 0 ? ex_filter : "|", C_INK_CHROME);
    else
        gfx_text_ui(cx0 + cw - 162, ay + 8, tr("search"), C_MUTED_CHROME);
    if (ex_filter_len > 0)
        gfx_text_ui(cx0 + cw - 22, ay + 8, "x", C_MUTED_CHROME);

    /* Panneau de filtres : visible pendant l'edition de la recherche.
     * Puces de type : *.*, *.txt, *.png, *.jpg, *.bmp, *.exe et Dossiers
     * seulement ; un clic choisit directement le filtre. */
    if (ex_search_edit) {
        int fx = cx0 + cw - 568;
        int fy = ay + 36;
        int fw = 560, fh = 74;
        gfx_round_rect(fx - 2, fy - 2, fw + 4, fh + 4, 6, C_BORDER_CHROME);
        gfx_round_rect(fx, fy, fw, fh, 5, C_CARD_CHROME);
        gfx_round_rect(fx, fy, fw, fh, 5, C_BORDER_CHROME);
        gfx_text_ui_bold(fx + 10, fy + 8, tr("Filtres"), C_INK_CHROME);
        gfx_text_ui(fx + 70, fy + 8, tr("Type de fichier"), C_MUTED_CHROME);
        int tx = fx + 8, ty = fy + 32;
        for (int j = 0; j < 7; j++) {
            int tw = ex_ft_widths[j];
            int on = ex_ftype == j;
            gfx_round_rect(tx, ty, tw, 28, 4, on ? C_ACTIVE_CHROME : C_BTN_CHROME);
            gfx_round_rect(tx, ty, tw, 28, 4, on ? C_ACCENT_CHROME : C_BORDER_CHROME);
            gfx_text_ui_ellipsis(tx + 6, ty + 8, tr(ex_ft_labels[j]), tw - 10,
                                 on ? C_ACCENT_CHROME : C_INK_CHROME);
            tx += tw + ex_ft_gap;
        }
    }

    /* Column headings (details mode), then the rows / grid / list. While
     * the filter panel is open, push the headings and rows below it so the
     * two never draw over each other. */
    int ly = ay + 40 + (ex_search_edit ? 78 : 0);
    int list_y = ly + 22;
    int avail = (cy + ch - EX_STATUS) - list_y;
    int vis = avail / EX_ROW_H;
    if (vis < 1) vis = 1;
    int cols = ex_grid_cols(list_cw);
    int cell_w = (list_cw - 16) / cols;
    int cell_h = ex_cell_h();
    int icon_rows = avail / cell_h;
    if (icon_rows < 1) icon_rows = 1;
    int shown = ex_grid_mode() ? icon_rows : vis;

    int is_bin = strcmp(ex_path, tr("recycle_bin")) == 0 || ex_search_active;
    /* Column headings come from the C++ detail-view model: normal folders
     * show Nom/Date de modification/Type/Taille, the recycle bin shows Nom/
     * Emplacement d'origine/Date de suppression/Taille. The active sort column gets the
     * arrow at its title's right edge. */
    const struct ex_detail_col *ex_cols = 0;
    int ex_ndetail = ex_detail_columns(is_bin ? 1 : 0, &ex_cols);
    if (ex_view == 0) {
        for (int ci = 0; ci < ex_ndetail; ci++) {
            int cx = cx0 + ex_cols[ci].x;
            const char *ctitle = ex_cols[ci].title;
            if (ex_search_active && ex_cols[ci].key == 4)
                ctitle = "Emplacement";
            else if (ex_search_active && ex_cols[ci].key == 1)
                ctitle = "Date de modification";
            const char *ct = tr(ctitle);
            gfx_text_ui(cx, ly, ct, C_MUTED_CHROME);
            if (ex_sort_col == ex_cols[ci].key)
                gfx_text_ui(cx + gfx_text_ui_width(ct) + ex_cols[ci].gap,
                            ly, ex_sort_asc ? "▲" : "▼", C_ACCENT_CHROME);
        }
    }
    gfx_fill(cx0 + 8, ly + 18, list_cw - 16, 1, C_BORDER_CHROME);

    ex_list_y = list_y;
    ex_vis = shown;
    {
        int total = ex_grid_mode() ? (ex_count + cols - 1) / cols : ex_count;
        int max_top = total > shown ? total - shown : 0;
        if (ex_page > max_top) ex_page = max_top;
        if (ex_page < 0) ex_page = 0;
    }

    if (ex_count == 0) {
        gfx_blit_argb(wc_icon_pixels(WC_ICON_FOLDER, 48), 48,
                      cx0 + list_cw / 2 - 24, list_y + 40);
        gfx_text_ui(cx0 + list_cw / 2 - gfx_text_ui_width(tr("Ce dossier est vide")) / 2,
                    list_y + 100, tr("Ce dossier est vide"), C_MUTED_CHROME);
        gfx_text_ui(cx0 + list_cw / 2 -
                    gfx_text_ui_width(tr("Utilisez Nouveau dossier pour commencer")) / 2,
                    list_y + 118, tr("Utilisez Nouveau dossier pour commencer"),
                    C_MUTED_CHROME);
    }

    const struct ex_detail_col *dc_name = ex_detail_col_key(ex_cols, ex_ndetail, 0);
    const struct ex_detail_col *dc_size = ex_detail_col_key(ex_cols, ex_ndetail, 3);
    const struct ex_detail_col *dc_type = ex_detail_col_key(ex_cols, ex_ndetail, 2);
    const struct ex_detail_col *dc_date = ex_detail_col_key(ex_cols, ex_ndetail, 1);
    const struct ex_detail_col *dc_orig = ex_detail_col_key(ex_cols, ex_ndetail, 4);

    if (ex_grid_mode()) {
        /* Large icons (48 px) and tiles (64 px + size/date). */
        int top_item = ex_page * cols;
        for (int i = top_item; i < ex_count; i++) {
            int rel = i - top_item;
            int gr = rel / cols, gc = rel % cols;
            if (gr >= shown) break;
            int rx = cx0 + 8 + gc * cell_w;
            int ry = list_y + gr * cell_h;
            int hot = mx >= rx && mx < rx + cell_w && my >= ry && my < ry + cell_h;
            if (ex_selected[i])
                gfx_round_rect(rx + 2, ry + 2, cell_w - 4, cell_h - 6, 4, C_SEL_CHROME);
            else if (hot)
                gfx_round_rect(rx + 2, ry + 2, cell_w - 4, cell_h - 6, 4, C_HOVER_CHROME);
            enum wc_icon ic = ex_rows[i].dir ? WC_ICON_FOLDER :
                              ex_ends_with(ex_rows[i].full, ".exe") ? WC_ICON_FILE_EXE :
                              ex_ends_with(ex_rows[i].full, ".zip") ? WC_ICON_FILE_ZIP :
                              ex_ends_with(ex_rows[i].full, ".bmp") ||
                              ex_ends_with(ex_rows[i].full, ".png") ||
                              ex_ends_with(ex_rows[i].full, ".jpg") ? WC_ICON_FILE_IMAGE :
                              ex_ends_with(ex_rows[i].full, ".wav") ||
                              ex_ends_with(ex_rows[i].full, ".mp3") ? WC_ICON_FILE_AUDIO :
                              ex_ends_with(ex_rows[i].full, ".mp4") ||
                              ex_ends_with(ex_rows[i].full, ".avi") ? WC_ICON_FILE_VIDEO :
                              ex_ends_with(ex_rows[i].full, ".txt") ||
                              ex_ends_with(ex_rows[i].full, ".md") ||
                              ex_ends_with(ex_rows[i].full, ".bat") ? WC_ICON_FILE_TEXT : WC_ICON_FILE_DOC;
            int gsz = ex_view == 3 ? 64 : 48;
            gfx_blit_argb(wc_icon_pixels(ic, gsz), gsz,
                          rx + (cell_w - gsz) / 2, ry + 6);
            int name_y = ex_view == 3 ? ry + 74 : ry + 60;
            if (ex_inline && i == ex_sel) {
                gfx_fill(rx + 3, name_y - 4, cell_w - 6, 20, C_WHITE_CHROME);
                gfx_frame(rx + 3, name_y - 4, cell_w - 6, 20, C_ACCENT_CHROME);
                gfx_text_ui_ellipsis(rx + 6, name_y, ex_inline_buf, cell_w - 12,
                                     C_INK_CHROME);
                gfx_fill(rx + 6 + gfx_text_ui_width(ex_inline_buf), name_y, 1, 14,
                         C_INK_CHROME);
            } else {
                { char lbuf[72]; ex_row_label(&ex_rows[i], lbuf, (int)sizeof lbuf);
                  gfx_text_ui_ellipsis(rx + 4, name_y, lbuf, cell_w - 8, C_INK_CHROME); }
            }
            if (ex_view == 3) {
                char sz[20];
                if (ex_rows[i].dir) sz[0] = '\0';
                else ex_fmt_size(ex_rows[i].size, sz);
                char date[24];
                ex_fmt_date(ex_rows[i].mtime, date, (int)sizeof date);
                if (sz[0])
                    gfx_text_ui_ellipsis(rx + 4, ry + 90, sz, cell_w - 8, C_MUTED_CHROME);
                gfx_text_ui_ellipsis(rx + 4, ry + 104, date, cell_w - 8, C_MUTED_CHROME);
            }
        }
    } else {
        int start_i = ex_page;
        int end_i = ex_page + vis;
        if (end_i > ex_count) end_i = ex_count;
        for (int i = start_i; i < end_i; i++) {
            int row = i - start_i;
            int ry = list_y + row * EX_ROW_H;
            int hot = mx >= cx0 + 8 && mx < cx0 + list_cw - 18 &&
                      my >= ry && my < ry + EX_ROW_H;
            if (ex_selected[i])
                gfx_round_rect(cx0 + 8, ry, list_cw - 26, EX_ROW_H, 5, C_SEL_CHROME);
            else if (hot)
                gfx_round_rect(cx0 + 8, ry, list_cw - 26, EX_ROW_H, 5, C_HOVER_CHROME);

            enum wc_icon ic = ex_rows[i].dir ? WC_ICON_FOLDER :
                              ex_ends_with(ex_rows[i].full, ".exe")
                               ? WC_ICON_FILE_EXE :
                              ex_ends_with(ex_rows[i].full, ".zip")
                               ? WC_ICON_FILE_ZIP :
                              ex_ends_with(ex_rows[i].full, ".bmp") ||
                              ex_ends_with(ex_rows[i].full, ".png") ||
                              ex_ends_with(ex_rows[i].full, ".jpg")
                               ? WC_ICON_FILE_IMAGE :
                              ex_ends_with(ex_rows[i].full, ".wav") ||
                              ex_ends_with(ex_rows[i].full, ".mp3")
                               ? WC_ICON_FILE_AUDIO :
                              ex_ends_with(ex_rows[i].full, ".mp4") ||
                              ex_ends_with(ex_rows[i].full, ".avi")
                               ? WC_ICON_FILE_VIDEO :
                              ex_ends_with(ex_rows[i].full, ".txt") ||
                              ex_ends_with(ex_rows[i].full, ".md") ||
                              ex_ends_with(ex_rows[i].full, ".bat")
                               ? WC_ICON_FILE_TEXT : WC_ICON_FILE_DOC;
            int isz = ex_view == 0 ? 20 : 24;
            if (ex_view == 2 && ex_ends_with(ex_rows[i].full, ".bmp")) {
                const uint32_t *th = ex_thumb_get(ex_rows[i].full);
                if (th)
                    gfx_blit_argb(th, EX_THUMB, cx0 + 20 - (EX_THUMB - isz) / 2,
                                  ry + (EX_ROW_H - EX_THUMB) / 2);
                else
                    gfx_blit_icon((int)ic, isz, cx0 + 20,
                                  ry + (EX_ROW_H - isz) / 2);
            } else {
                gfx_blit_icon((int)ic, isz, cx0 + 20,
                              ry + (EX_ROW_H - isz) / 2);
            }

            if (ex_view == 0 && is_bin) {
                if (ex_inline && i == ex_sel) {
                    gfx_fill(cx0 + dc_name->x - 2, ry + 3, dc_name->width, 20, C_WHITE_CHROME);
                    gfx_frame(cx0 + dc_name->x - 2, ry + 3, dc_name->width, 20, C_ACCENT_CHROME);
                    gfx_text_ui_ellipsis(cx0 + dc_name->x + 2, ry + 6, ex_inline_buf,
                                         dc_name->width - 8, C_INK_CHROME);
                } else {
                    { char lbuf[72]; ex_row_label(&ex_rows[i], lbuf, (int)sizeof lbuf);
                      gfx_text_ui_ellipsis(cx0 + dc_name->x, ry + 6, lbuf,
                                           dc_name->width, C_INK_CHROME); }
                }
                gfx_text_ui_ellipsis(cx0 + dc_orig->x, ry + 6,
                                     ex_rows[i].orig[0] ? ex_rows[i].orig : "-",
                                     dc_orig->width, C_MUTED_CHROME);
                char date[24];
                ex_fmt_date(ex_rows[i].mtime, date, (int)sizeof date);
                gfx_text_ui_ellipsis(cx0 + dc_date->x, ry + 6, date,
                                     dc_date->width, C_MUTED_CHROME);
                if (!ex_rows[i].dir) {
                    char sz[20];
                    ex_fmt_size(ex_rows[i].size, sz);
                    gfx_text_ui(cx0 + dc_size->x, ry + 6, sz, C_MUTED_CHROME);
                }
            } else if (ex_view == 0) {
                if (ex_inline && i == ex_sel) {
                    gfx_fill(cx0 + dc_name->x - 2, ry + 3, dc_name->width, 20, C_WHITE_CHROME);
                    gfx_frame(cx0 + dc_name->x - 2, ry + 3, dc_name->width, 20, C_ACCENT_CHROME);
                    gfx_text_ui_ellipsis(cx0 + dc_name->x + 2, ry + 6, ex_inline_buf,
                                         dc_name->width - 8, C_INK_CHROME);
                    gfx_fill(cx0 + dc_name->x + 2 + gfx_text_ui_width(ex_inline_buf),
                             ry + 6, 1, 14, C_INK_CHROME);
                } else {
                    { char lbuf[72]; ex_row_label(&ex_rows[i], lbuf, (int)sizeof lbuf);
                      gfx_text_ui_ellipsis(cx0 + dc_name->x, ry + 6, lbuf,
                                           dc_name->width, C_INK_CHROME); }
                }
                if (!ex_rows[i].dir) {
                    char sz[20];
                    ex_fmt_size(ex_rows[i].size, sz);
                    gfx_text_ui(cx0 + dc_size->x, ry + 6, sz, C_MUTED_CHROME);
                }
                gfx_text_ui_ellipsis(cx0 + dc_type->x, ry + 6,
                                     tr(ex_type_label(&ex_rows[i])), dc_type->width,
                                     C_MUTED_CHROME);
                char date[24];
                ex_fmt_date(ex_rows[i].mtime, date, (int)sizeof date);
                gfx_text_ui_ellipsis(cx0 + dc_date->x, ry + 6, date,
                                     dc_date->width, C_MUTED_CHROME);
            } else {
                /* List view: small icon and name only. */
                if (ex_inline && i == ex_sel) {
                    gfx_fill(cx0 + 42, ry + 3, list_cw - 90, 20, C_WHITE_CHROME);
                    gfx_frame(cx0 + 42, ry + 3, list_cw - 90, 20, C_ACCENT_CHROME);
                    gfx_text_ui_ellipsis(cx0 + 46, ry + 6, ex_inline_buf,
                                         list_cw - 98, C_INK_CHROME);
                    gfx_fill(cx0 + 46 + gfx_text_ui_width(ex_inline_buf), ry + 6, 1, 14,
                             C_INK_CHROME);
                } else {
                    { char lbuf[72]; ex_row_label(&ex_rows[i], lbuf, (int)sizeof lbuf);
                      gfx_text_ui_ellipsis(cx0 + 44, ry + 6, lbuf, list_cw - 70, C_INK_CHROME); }
                }
            }
        }
    }

    /* Vertical scroll bar whenever the listing does not fit. */
    {
        int sy_top = y + EX_STATUS;   /* placeholder, replaced below */
        (void)sy_top;
        int area_bottom = cy + ch - EX_STATUS;
        int total = ex_grid_mode() ? (ex_count + cols - 1) / cols : ex_count;
        if (total > shown && ex_count > 0) {
            int track_h = area_bottom - list_y;
            int sx = cx0 + list_cw - 12;
            gfx_fill(sx, list_y, 7, track_h, C_PANEL_CHROME);
            int thumb_h = track_h * shown / total;
            if (thumb_h < 24) thumb_h = 24;
            if (thumb_h > track_h) thumb_h = track_h;
            int max_top = total - shown;
            int span = track_h - thumb_h;
            int thumb_y = list_y + (max_top > 0 ? span * ex_page / max_top : 0);
            gfx_round_rect(sx, thumb_y, 7, thumb_h, 3, gfx_rgb(0x9A, 0xA2, 0xAA));
        }
    }

    /* Pager and status line. */
    int sy = y + h - EX_STATUS;
    gfx_fill(cx0, sy, list_cw, 1, C_BORDER_CHROME);
    /* /tmp is a real RAM store. Say so on the one folder where losing bytes at
     * reboot would otherwise be a surprise; Windows' %TEMP% is recoverable, and
     * until a disk exists this banner is the honest equivalent of that warning. */
    char sres[160];
    const char *status = ex_status;
    if (ex_filter_len > 0) {
        int ri = 0;
        int n2 = ex_count;
        char tmp2[12]; int t2 = 0;
        if (n2 == 0) tmp2[t2++] = '0';
        else { char r2[12]; int rt2 = 0; while (n2 > 0) { r2[rt2++] = (char)('0' + n2 % 10); n2 /= 10; } while (rt2 > 0) tmp2[t2++] = r2[--rt2]; }
        for (int i = 0; i < t2 && ri < 126; i++) sres[ri++] = tmp2[i];
        sres[ri++] = ' ';
        const char *sfx = tr(ex_count == 1 ? "resultat" : "resultats");
        for (int i = 0; sfx[i] && ri < 158; i++) sres[ri++] = sfx[i];
        if (ex_status_sticky && ex_status[0]) {
            sres[ri++] = ' '; sres[ri++] = '-'; sres[ri++] = ' ';
            for (int i = 0; ex_status[i] && ri < 158; i++) sres[ri++] = ex_status[i];
        }
        sres[ri] = '\0';
        status = sres;
    } else {
        int selcount = 0, selidx = -1;
        for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { selcount++; selidx = i; }
        if (selcount == 1 && selidx >= 0 && !ex_status_sticky) {
            static char sbuf[160];
            int ri = 0;
            for (int i = 0; ex_rows[selidx].name[i] && ri < 60; i++) sbuf[ri++] = ex_rows[selidx].name[i];
            sbuf[ri++] = ' '; sbuf[ri++] = '-'; sbuf[ri++] = ' ';
            if (ex_rows[selidx].dir) {
                const char *d = tr("Dossier");
                for (int i = 0; d[i]; i++) sbuf[ri++] = d[i];
            } else {
                char sz[24]; ex_fmt_size(ex_rows[selidx].size, sz);
                for (int i = 0; sz[i]; i++) sbuf[ri++] = sz[i];
                sbuf[ri++] = ' '; sbuf[ri++] = '-'; sbuf[ri++] = ' ';
                /* date not stored; show type */
                const char *t = ex_ends_with(ex_rows[selidx].full, ".txt") ? tr("Document texte") : tr("Fichier");
                for (int i = 0; t[i]; i++) sbuf[ri++] = t[i];
            }
            sbuf[ri] = '\0';
            status = sbuf;
        } else if (ex_status_sticky ||
                   (strcmp(ex_status, "Prêt") != 0 && strcmp(ex_status, tr("ready")) != 0 &&
                   strcmp(ex_status, "fichiers_trouves") != 0 && strcmp(ex_status, tr("fichiers_trouves")) != 0 &&
                   ex_status[0] != '\0')) {
            status = ex_status;
        } else {
        /* Status bar: item count + free space. */
        static char stbuf[128];
        int ri = 0;
        char num[12]; int ni = 0, v = ex_count;
        if (v == 0) num[ni++] = '0'; else { char t[12]; int tn=0; while (v) { t[tn++] = (char)('0'+v%10); v/=10; } while (tn) num[ni++] = t[--tn]; }
        num[ni] = '\0';
        for (int i = 0; num[i]; i++) stbuf[ri++] = num[i];
        const char *suf = tr(" elements");
        for (int i = 0; suf[i]; i++) stbuf[ri++] = suf[i];
        /* free space of current volume */
        for (int vi = 0; vi < volume_count(); vi++) {
            struct wc_volume_info v2;
            if (volume_get(vi, &v2) == 0 && v2.letter == ex_path[0]) {
                stbuf[ri++] = ' '; stbuf[ri++] = '-'; stbuf[ri++] = ' ';
                unsigned mb = (unsigned)(v2.free_bytes / (1024*1024));
                char m[12]; int mi = 0, mv = (int)mb;
                if (mv == 0) m[mi++] = '0'; else { char t[12]; int tn=0; while (mv) { t[tn++] = (char)('0'+mv%10); mv/=10; } while (tn) m[mi++] = t[--tn]; }
                m[mi] = '\0';
                for (int i = 0; m[i]; i++) stbuf[ri++] = m[i];
                const char *mbu = tr(" Mo libres");
                for (int i = 0; mbu[i]; i++) stbuf[ri++] = mbu[i];
                break;
            }
        }
        stbuf[ri] = '\0';
        status = stbuf;
        }
    }
    if (strcmp(ex_path, "tmp") == 0 && strcmp(ex_status, tr("ready")) == 0)
        status = tr("ram_volatile__ce_dossier_sera_vide_au_redemarrage");
    {
        /* A warning or an error in the status line carries the Windows badge
         * that means it, so the message is not only a colour change. */
        enum wc_icon badge = WC_ICON_COUNT;
        int warn = ex_contains(status, "introuvable") ||
                   ex_contains(status, tr("annule")) ||
                   ex_contains(status, "protege") ||
                   ex_contains(status, "impossible") ||
                   ex_contains(status, tr("ce_nom_existe_deja"));
        if (warn)
            badge = WC_ICON_ERROR;
        else if (ex_filter_len > 0)
            badge = WC_ICON_SEARCH;
        if (badge != WC_ICON_COUNT)
            gfx_blit_argb(wc_icon_pixels(badge, 16), 16, cx0 + 12, sy + 6);
        int stx = cx0 + (badge != WC_ICON_COUNT ? 32 : 12);
        int stmax = cx0 + list_cw - 12 - stx - 250;
        if (stmax < 40) stmax = 40;
        gfx_text_ui_ellipsis(stx, sy + 7, tr(status), stmax,
                    warn ? gfx_rgb(0xB0, 0x4A, 0x00) : C_MUTED_CHROME);
    }
    /* count */
    char cnt[96]; int ci=0;
    int selc = 0;
    for (int i = 0; i < ex_count; i++) if (ex_selected[i]) selc++;
    if (selc > 0) {
        /* number */
        int n=ex_count; char tmp[12]; int ti=0;
        if(n==0) tmp[ti++]='0';
        else { int m=n; char r[12]; int rt=0; while(m>0){r[rt++]='0'+m%10;m/=10;} while(rt>0) tmp[ti++]=r[--rt]; }
        tmp[ti]='\0';
        for(int i=0;tmp[i];i++) cnt[ci++]=tmp[i];
        const char *suf = tr("_elements");
        for(int i=0;suf[i];i++) cnt[ci++]=suf[i];
        const char *sep = ", ";
        for (int i = 0; sep[i]; i++) cnt[ci++] = sep[i];
        /* number */
        char tmp2[12]; int t2 = 0;
        int m = selc;
        if (m == 0) tmp2[t2++] = '0';
        else { char r[12]; int rt = 0; while (m > 0) { r[rt++] = (char)('0' + m % 10); m /= 10; } while (rt > 0) tmp2[t2++] = r[--rt]; }
        tmp2[t2] = '\0';
        for (int i = 0; tmp2[i]; i++) cnt[ci++] = tmp2[i];
        const char *suf2 = " sel.";
        for (int i = 0; suf2[i]; i++) cnt[ci++] = suf2[i];
    }
    {
        unsigned long long totale = 0;
        for (int i = 0; i < ex_count; i++) if (!ex_rows[i].dir) totale += ex_rows[i].size;
        char tsz[20];
        if (totale > 4294967295ULL) totale = 4294967295ULL;
        ex_fmt_size((unsigned)totale, tsz);
        const char *tl = ci ? tr(" - Taille totale ") : tr("Taille totale ");
        for (int i = 0; tl[i] && ci < 60; i++) cnt[ci++] = tl[i];
        for (int i = 0; tsz[i] && ci < 70; i++) cnt[ci++] = tsz[i];
    }
    cnt[ci]='\0';
    gfx_text_ui(cx0 + list_cw - 126 - gfx_text_ui_width(cnt), sy + 7, cnt, C_MUTED_CHROME);
    int pages = (ex_count + vis - 1) / vis;
    if (pages < 1) pages = 1;
    int curpage = ex_page / vis + 1;
    if (curpage > pages) curpage = pages;
    if (curpage < 1) curpage = 1;
    char pg[16];
    int q = 0;
    char pgn[8]; int pn = 0, pv = curpage;
    do { pgn[pn++] = (char)('0' + pv % 10); pv /= 10; } while (pv > 0);
    while (pn > 0) pg[q++] = pgn[--pn];
    pg[q++] = '/';
    char pgd[8]; int pd = 0, dv = pages;
    do { pgd[pd++] = (char)('0' + dv % 10); dv /= 10; } while (dv > 0);
    while (pd > 0) pg[q++] = pgd[--pd];
    pg[q] = '\0';
    gfx_text_ui(x + w - 76, sy + 7, pg, C_MUTED_CHROME);
    int ph = mx >= x + w - 120 && mx < x + w - 80 && my >= sy && my < y + h;
    int nh = mx >= x + w - 48 && mx < x + w - 12 && my >= sy && my < y + h;
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_LEFT, 16), 16,
                       x + w - 118, sy + 7,
                       ph && curpage > 1 ? C_ACCENT_CHROME : C_MUTED_CHROME);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_CHEVRON_RIGHT, 16), 16,
                       x + w - 44, sy + 7,
                       nh && curpage < pages ? C_ACCENT_CHROME : C_MUTED_CHROME);

    /* The desktop draws the drag ghost and the target highlight above the
     * windows (desktop.c owns the pointer drag loop across surfaces). */

    /* Preview pane on the right when the window is wide enough. */
    if (preview_w > 0) {
        int px = cx0 + list_cw;
        int py = y + EX_CMD_H + 8;
        int ph = h - EX_CMD_H - EX_STATUS - 12;
        ex_glass_box(px, py, preview_w, ph, 8, C_CARD_CHROME, C_BORDER_CHROME, 90);
        {
            static int details_glass_logged = 0;
            if (!details_glass_logged) {
                details_glass_logged = 1;
                serial_write("wm: explorer details pane translucent alpha=90\n");
            }
        }
        gfx_fill(px + 12, py + 30, preview_w - 24, 1, C_BORDER_CHROME);
        gfx_text_ui_bold(px + 12, py + 11, tr("Détails"), C_INK_CHROME);
        int nsel = 0, seli = -1;
        for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { nsel++; seli = i; }
        if (nsel == 1 && seli >= 0) {
            char lbuf[72];
            ex_row_label(&ex_rows[seli], lbuf, (int)sizeof lbuf);
            const char *full = ex_rows[seli].full;
            const char *rtype = ex_type_label(&ex_rows[seli]);
            const char *rtype_show = tr(rtype);
            int ro = vfs_is_readonly(full);
            uint64_t mt = vfs_mtime(full);
            char date[32]; date[0] = '\0';
            if (mt) settings_format_date_from_epoch(mt, date, (int)sizeof date);
            int isimg = !ex_rows[seli].dir &&
                        (ex_ends_with(full, ".png") || ex_ends_with(full, ".bmp"));
            int iw = 0, ih = 0;
            const uint8_t *src = isimg ? photowin_decode_file(full, &iw, &ih) : 0;
            if (src == 0) { iw = 0; ih = 0; }
            gfx_text_ui_ellipsis(px + 12, py + 36, lbuf, preview_w - 24, C_INK_CHROME);
            char line[160]; int ln;
            const char *tpre = tr("Type : "); ln = 0;
            for (int i = 0; tpre[i] && ln < 154; i++) line[ln++] = tpre[i];
            for (int i = 0; rtype_show[i] && ln < 154; i++) line[ln++] = rtype_show[i];
            line[ln] = '\0';
            gfx_text_ui_ellipsis(px + 12, py + 58, line, preview_w - 24, C_MUTED_CHROME);
            if (ex_rows[seli].dir) {
                gfx_text_ui(px + 12, py + 78, tr("Taille : Dossier"), C_MUTED_CHROME);
            } else {
                const char *sp = tr("Taille : "); ln = 0;
                for (int i = 0; sp[i] && ln < 120; i++) line[ln++] = sp[i];
                char nb[24]; int nn = 0; unsigned sv = ex_rows[seli].size;
                if (sv == 0) nb[nn++] = '0';
                while (sv > 0 && nn < 22) { nb[nn++] = (char)('0' + sv % 10); sv /= 10; }
                while (nn > 0 && ln < 150) line[ln++] = nb[--nn];
                const char *so = tr(" octets");
                for (int i = 0; so[i] && ln < 154; i++) line[ln++] = so[i];
                line[ln] = '\0';
                gfx_text_ui(px + 12, py + 78, line, C_MUTED_CHROME);
            }
            if (date[0]) {
                const char *dp = tr("Modifie : "); ln = 0;
                for (int i = 0; dp[i] && ln < 100; i++) line[ln++] = dp[i];
                for (int i = 0; date[i] && ln < 154; i++) line[ln++] = date[i];
                line[ln] = '\0';
                gfx_text_ui(px + 12, py + 98, line, C_MUTED_CHROME);
            }
            gfx_text_ui(px + 12, py + 118,
                        ro ? tr("Lecture seule : Oui") : tr("Lecture seule : Non"), C_MUTED_CHROME);
            int dims_y = -1;
            if (isimg && iw > 0 && ih > 0) {
                const char *xp = tr("Dimensions : "); ln = 0;
                for (int i = 0; xp[i] && ln < 100; i++) line[ln++] = xp[i];
                char nb[16]; int nn = 0; int sv = iw;
                if (sv == 0) nb[nn++] = '0';
                while (sv > 0 && nn < 14) { nb[nn++] = (char)('0' + sv % 10); sv /= 10; }
                while (nn > 0 && ln < 130) line[ln++] = nb[--nn];
                line[ln++] = ' '; line[ln++] = 'x'; line[ln++] = ' ';
                sv = ih; nn = 0;
                if (sv == 0) nb[nn++] = '0';
                while (sv > 0 && nn < 14) { nb[nn++] = (char)('0' + sv % 10); sv /= 10; }
                while (nn > 0 && ln < 148) line[ln++] = nb[--nn];
                const char *pxs = " px";
                for (int i = 0; pxs[i] && ln < 154; i++) line[ln++] = pxs[i];
                line[ln] = '\0';
                gfx_text_ui(px + 12, py + 138, line, C_MUTED_CHROME);
                dims_y = py + 138;
            }
            int pvhead = dims_y > 0 ? py + 166 : py + 144;
            gfx_text_ui_bold(px + 12, pvhead, tr("Apercu"), C_INK_CHROME);
            int ytxt = pvhead + 22;
            int bottom = py + ph - 10;
            if (!ex_rows[seli].dir) {
                const char *kind = "none";
                if (ex_ends_with(full, ".txt")) {
                    kind = "text";
                    int fd = vfs_open(full);
                    if (fd >= 0) {
                        static char pvbuf[512];
                        int got = (int)vfs_read(fd, pvbuf, 480);
                        vfs_close(fd);
                        if (got < 0) got = 0;
                        pvbuf[got] = '\0';
                        int pv_lh = ex_details_rows == 0 ? 12 : ex_details_rows == 2 ? 20 : 15;
                        int pv_cols = ex_preview_read ? ((preview_w - 24) / 6) : 18;
                        if (pv_cols < 8) pv_cols = 8;
                        if (ex_preview_read) gfx_text_ui(px + preview_w - 82, pvhead, tr("Lisible"), C_MUTED_CHROME);
                        int line_x = px + 12, line_y = ytxt, col = 0;
                        for (int i = 0; i <= got; i++) {
                            char ch = pvbuf[i];
                            if (ch == '\r') continue;
                            if (ch == '\n' || ch == '\0') {
                                line_x = px + 12; line_y += pv_lh; col = 0;
                                if (ch == '\0' || line_y > bottom) break;
                                continue;
                            }
                            if (line_y > bottom) break;
                            if (col >= pv_cols) { line_x = px + 12; line_y += pv_lh; col = 0; }
                            if (line_y > bottom) break;
                            char one[2]; one[0] = ch; one[1] = '\0';
                            gfx_text_ui(line_x, line_y, one, C_INK_CHROME);
                            line_x += gfx_text_ui_width(one);
                            col++;
                        }
                    }
                } else if (isimg) {
                    kind = "image";
                    if (src && iw > 0 && ih > 0) {
                        int cols = (preview_w - 24) / 6;
                        int rows = (bottom - ytxt) / 6;
                        if (cols < 1) cols = 1;
                        if (rows < 1) rows = 1;
                        for (int row = 0; row < rows; row++) {
                            for (int col2 = 0; col2 < cols; col2++) {
                                int sx2 = col2 * iw / cols;
                                int sy2 = row * ih / rows;
                                if (sx2 >= iw) sx2 = iw - 1;
                                if (sy2 >= ih) sy2 = ih - 1;
                                const uint8_t *p2 = src + (sy2 * iw + sx2) * 3;
                                gfx_fill(px + 12 + col2 * 6, ytxt + row * 6, 6, 6,
                                         gfx_rgb(p2[0], p2[1], p2[2]));
                            }
                        }
                    }
                } else {
                    gfx_text_ui(px + 12, ytxt + 4, tr("Aucun apercu"), C_MUTED_CHROME);
                }
                static char last_pv[256];
                char pvkey[256]; int pk = 0;
                for (int i = 0; kind[i] && pk < 100; i++) pvkey[pk++] = kind[i];
                pvkey[pk++] = '|';
                for (int i = 0; full[i] && pk < 160; i++) pvkey[pk++] = full[i];
                pvkey[pk++] = ro ? 'R' : 'W';
                {
                    uint64_t nums[4];
                    nums[0] = ex_rows[seli].size;
                    nums[1] = ex_rows[seli].mtime;
                    nums[2] = (uint64_t)(isimg ? iw : 0);
                    nums[3] = (uint64_t)(isimg ? ih : 0);
                    for (int a = 0; a < 4; a++) {
                        char tmp[24]; int tn = 0;
                        uint64_t v = nums[a];
                        if (v == 0) tmp[tn++] = '0';
                        while (v > 0 && tn < 24) { tmp[tn++] = (char)('0' + (int)(v % 10)); v /= 10; }
                        while (tn > 0 && pk < 254) pvkey[pk++] = tmp[--tn];
                        if (pk < 254) pvkey[pk++] = ',';
                    }
                }
                pvkey[pk] = '\0';
                if (strcmp(pvkey, last_pv) != 0) {
                    int k2 = 0; while (pvkey[k2] && k2 < 255) { last_pv[k2] = pvkey[k2]; k2++; }
                    last_pv[k2] = '\0';
                    serial_write("wm: explorer preview ");
                    serial_write(kind);
                    serial_write(" ");
                    serial_write(ex_rows[seli].name);
                    serial_write("\n");
                    serial_write("wm: explorer details selection name=");
                    serial_write(ex_rows[seli].name);
                    serial_write(" type="); serial_write(rtype);
                    serial_write(" size="); serial_write_dec((uint64_t)ex_rows[seli].size);
                    serial_write(" readonly="); serial_write_dec((uint64_t)ro);
                    serial_write(" modified="); serial_write(date);
                    serial_write(" dims=");
                    if (isimg && iw > 0 && ih > 0) {
                        serial_write_dec((uint64_t)iw); serial_write("x"); serial_write_dec((uint64_t)ih);
                    } else serial_write("-");
                    serial_write("\n");
                }
            }
        } else if (nsel > 1) {
            char buf[32]; int bi = 0;
            char tmp[8]; int ti = 0; int v = nsel;
            if (v == 0) tmp[ti++] = '0'; else { while (v > 0) { tmp[ti++] = '0' + v % 10; v /= 10; } }
            while (ti > 0) buf[bi++] = tmp[--ti];
            buf[bi] = '\0';
            gfx_text_ui(px + 12, py + 40, buf, C_INK_CHROME);
            gfx_text_ui(px + 12 + 24, py + 40, tr("elements selectionnes"), C_MUTED_CHROME);
        } else {
            gfx_text_ui(px + 12, py + 40, tr("Aucune selection"), C_MUTED_CHROME);
        }
    }

    if (ex_rib_sort_open) {
        int rx = x + 502, ry = y + 59, mw = 150, ih = 22;
        const char *labs[4] = { tr("Nom"), tr("Date"), tr("Taille"), tr("Type") };
        int cols[4] = { 0, 1, 3, 2 };
        gfx_blend_rect(rx + 4, ry + 4, mw, ih * 4 + 8, C_BLACK_CHROME, 80);
        gfx_round_rect(rx, ry, mw, ih * 4 + 8, 6, C_BORDER_CHROME);
        gfx_round_rect(rx + 1, ry + 1, mw - 2, ih * 4 + 6, 5, C_WHITE_CHROME);
        for (int i = 0; i < 4; i++) {
            int iy = ry + 4 + i * ih;
            if (ex_sort_col == cols[i])
                gfx_fill(rx + 2, iy, mw - 4, ih, C_ACTIVE_CHROME);
            if (mx >= rx && mx < rx + mw && my >= iy && my < iy + ih)
                gfx_fill(rx + 2, iy, mw - 4, ih, C_HOVER_CHROME);
            gfx_text_ui(rx + 12, iy + 5, labs[i], C_INK_CHROME);
            if (ex_sort_col == cols[i])
                gfx_text_ui(rx + mw - 18, iy + 5, ex_sort_asc ? "A" : "D", C_ACCENT_CHROME);
        }
    }
    if (ex_rib_send_open) {
        int rx = x + 112, ry = y + 59, mw = 150, ih = 22;
        const char *labs[3] = { tr("Bureau"), tr("Documents"), tr("Images") };
        gfx_blend_rect(rx + 4, ry + 4, mw, ih * 3 + 8, C_BLACK_CHROME, 80);
        gfx_round_rect(rx, ry, mw, ih * 3 + 8, 6, C_BORDER_CHROME);
        gfx_round_rect(rx + 1, ry + 1, mw - 2, ih * 3 + 6, 5, C_WHITE_CHROME);
        for (int i = 0; i < 3; i++) {
            int iy = ry + 4 + i * ih;
            if (mx >= rx && mx < rx + mw && my >= iy && my < iy + ih)
                gfx_fill(rx + 2, iy, mw - 4, ih, C_HOVER_CHROME);
            gfx_text_ui(rx + 12, iy + 5, labs[i], C_INK_CHROME);
        }
    }
    if (ex_details_opts) {
        int rx = x + w - 246, ry = y + 59, mw = 236, ih = 22;
        char l0[48], l1[64], l2[64];
        int n0 = 0; const char *p0 = ex_preview_on ? tr("Masquer le volet de details") : tr("Afficher le volet de details");
        for (int i = 0; p0[i] && n0 < 46; i++) l0[n0++] = p0[i];
        l0[n0] = '\0';
        int n1 = 0; const char *p1 = tr("Taille des lignes : ");
        for (int i = 0; p1[i] && n1 < 60; i++) l1[n1++] = p1[i];
        const char *rn = ex_rows_name(ex_details_rows);
        for (int i = 0; rn[i] && n1 < 62; i++) l1[n1++] = rn[i];
        l1[n1] = '\0';
        int n2 = 0; const char *p2 = "Apercu lisible : ";
        for (int i = 0; p2[i] && n2 < 60; i++) l2[n2++] = p2[i];
        const char *rd = ex_preview_read ? tr("Oui") : tr("Non");
        for (int i = 0; rd[i] && n2 < 62; i++) l2[n2++] = rd[i];
        l2[n2] = '\0';
        const char *labs[4] = { l0, l1, l2, tr("Fermer") };
        gfx_blend_rect(rx + 4, ry + 4, mw, ih * 4 + 8, C_BLACK_CHROME, 80);
        gfx_round_rect(rx, ry, mw, ih * 4 + 8, 6, C_BORDER_CHROME);
        gfx_round_rect(rx + 1, ry + 1, mw - 2, ih * 4 + 6, 5, C_WHITE_CHROME);
        for (int i = 0; i < 4; i++) {
            int iy = ry + 4 + i * ih;
            if ((i == 0 && ex_preview_on) || (i == 2 && ex_preview_read))
                gfx_fill(rx + 2, iy, mw - 4, ih, C_ACTIVE_CHROME);
            if (mx >= rx && mx < rx + mw && my >= iy && my < iy + ih)
                gfx_fill(rx + 2, iy, mw - 4, ih, C_HOVER_CHROME);
            gfx_text_ui(rx + 12, iy + 5, labs[i], C_INK_CHROME);
            if (i == 0 || i == 2)
                gfx_text_ui(rx + mw - 18, iy + 5, "*", C_ACCENT_CHROME);
        }
    }
    if (ex_rib_view_open) {
        int rx = x + 606, ry = y + 59, mw = 176, ih = 22;
        const char *labs[6] = { tr("Details"), tr("Icones"), tr("Liste"), tr("Volet de details"), tr("Options du volet..."), tr("Tuiles") };
        gfx_blend_rect(rx + 4, ry + 4, mw, ih * 6 + 8, C_BLACK_CHROME, 80);
        gfx_round_rect(rx, ry, mw, ih * 6 + 8, 6, C_BORDER_CHROME);
        gfx_round_rect(rx + 1, ry + 1, mw - 2, ih * 6 + 6, 5, C_WHITE_CHROME);
        for (int i = 0; i < 6; i++) {
            int iy = ry + 4 + i * ih;
            int active = (i < 3) ? (ex_view == i) : (i == 3 ? ex_preview_on : (i == 4 ? ex_details_opts : ex_view == 3));
            if (active)
                gfx_fill(rx + 2, iy, mw - 4, ih, C_ACTIVE_CHROME);
            if (mx >= rx && mx < rx + mw && my >= iy && my < iy + ih)
                gfx_fill(rx + 2, iy, mw - 4, ih, C_HOVER_CHROME);
            gfx_text_ui(rx + 12, iy + 5, labs[i], C_INK_CHROME);
            if (active)
                gfx_text_ui(rx + mw - 18, iy + 5, "*", C_ACCENT_CHROME);
        }
    }

    if (ex_addr_ctx) {
        int mxr = ex_addr_ctx_x, myr = ex_addr_ctx_y;
        int menu_w = 186, item_h = 22;
        int menu_h = item_h * 3 + 8;
        gfx_blend_rect(x + mxr + 4, y + myr + 4, menu_w, menu_h, C_BLACK_CHROME, 80);
        gfx_round_rect(x + mxr, y + myr, menu_w, menu_h, 6, C_BORDER_CHROME);
        gfx_round_rect(x + mxr + 1, y + myr + 1, menu_w - 2, menu_h - 2, 5, C_WHITE_CHROME);
        const char *items[3] = { tr("exp_ctx_addr_copy"), tr("exp_ctx_addr_paste_go"), tr("exp_ctx_addr_refresh") };
        for (int i = 0; i < 3; i++) {
            int iy = y + myr + 4 + i * item_h;
            gfx_text_ui(x + mxr + 10, iy + 5, items[i], C_INK_CHROME);
        }
    }
    if (ex_dlg)
        ex_draw_dialog(x, y, w, h, mx, my);
    if (ex_props)
        ex_draw_props(x, y, w, h, mx, my);

    if (ex_ctx) {
        int mxr = ex_ctx_x;
        int myr = ex_ctx_y;
        int menu_w = 160;
        int item_h = 22;
        if (ex_ctx_idx < 0) {
            int menu_h = item_h * 6 + 8;
            gfx_blend_rect(x + mxr + 4, y + myr + 4, menu_w, menu_h, C_BLACK_CHROME, 80);
            gfx_round_rect(x + mxr, y + myr, menu_w, menu_h, 6, C_BORDER_CHROME);
            gfx_round_rect(x + mxr + 1, y + myr + 1, menu_w - 2, menu_h - 2, 5, C_WHITE_CHROME);
            const char *items[6] = { tr("exp_ctx_new"), tr("exp_ctx_paste"), tr("exp_ctx_refresh"), tr("Trier par"), tr("exp_ctx_view"), tr("exp_ctx_properties") };
            for (int i = 0; i < 6; i++) {
                int iy = y + myr + 4 + i * item_h;
                if (ex_ctx_kbd && ex_ctx_sel == i && !ex_ctx_new && !ex_ctx_view && !ex_ctx_sort)
                    gfx_fill(x + mxr + 2, iy, menu_w - 4, item_h, C_HOVER_CHROME);
                if ((i == 0 && ex_ctx_new) || (i == 3 && ex_ctx_sort) || (i == 4 && ex_ctx_view))
                    gfx_fill(x + mxr + 2, iy, menu_w - 4, item_h, C_ACTIVE_CHROME);
                gfx_text_ui(x + mxr + 10, iy + 5, items[i],
                            (i == 1 && fileclip_count() <= 0) ? C_MUTED_CHROME : C_INK_CHROME);
                if (i == 0 || i == 3 || i == 4)
                    gfx_text_ui(x + mxr + menu_w - 16, iy + 5, ">", C_MUTED_CHROME);
            }
            if (ex_ctx_new) {
                int nx = x + mxr + menu_w - 4;
                if (nx + 140 > x + w) nx = x + mxr - 136;
                int ny = y + myr + 4 + 0 * item_h;
                if (ny + 48 > y + h) ny = y + h - 52;
                gfx_blend_rect(nx + 4, ny + 4, 140, 48, C_BLACK_CHROME, 80);
                gfx_round_rect(nx, ny, 140, 48, 6, C_BORDER_CHROME);
                gfx_round_rect(nx + 1, ny + 1, 138, 46, 5, C_WHITE_CHROME);
                const char *nlabels[2] = { tr("exp_ctx_folder_sub"), tr("exp_ctx_new_text_sub") };
                for (int i = 0; i < 2; i++) {
                    int iy = ny + 2 + i * 22;
                    if (ex_ctx_kbd && ex_ctx_sub_sel == i)
                        gfx_fill(nx + 2, iy, 136, 20, C_HOVER_CHROME);
                    gfx_text_ui(nx + 12, iy + 5, nlabels[i], C_INK_CHROME);
                }
            }
            if (ex_ctx_sort) {
                int sx, sy;
                ex_sort_menu_rect(x, y, w, h, &sx, &sy);
                gfx_blend_rect(sx + 4, sy + 4, 146, 92, C_BLACK_CHROME, 80);
                gfx_round_rect(sx, sy, 146, 92, 6, C_BORDER_CHROME);
                gfx_round_rect(sx + 1, sy + 1, 144, 90, 5, C_WHITE_CHROME);
                for (int i = 0; i < 4; i++) {
                    int iy = sy + 2 + i * 22;
                    if (ex_ctx_kbd && ex_ctx_sub_sel == i)
                        gfx_fill(sx + 2, iy, 142, 20, C_HOVER_CHROME);
                    int col = i == 0 ? 0 : i == 1 ? 1 : i == 2 ? 3 : 2;
                    int active = ex_sort_col == col;
                    gfx_text_ui(sx + 12, iy + 5, ex_ctx_sort_label(i), C_INK_CHROME);
                    if (active) gfx_text_ui(sx + 126, iy + 5, ex_sort_asc ? "^" : "v", C_ACCENT_CHROME);
                }
            }
        } else {
            int nctx = ex_ctx_count();
            int menu_h = item_h * nctx + 8;
            gfx_blend_rect(x + mxr + 4, y + myr + 4, menu_w, menu_h, C_BLACK_CHROME, 80);
            gfx_round_rect(x + mxr, y + myr, menu_w, menu_h, 6, C_BORDER_CHROME);
            gfx_round_rect(x + mxr + 1, y + myr + 1, menu_w - 2, menu_h - 2, 5, C_WHITE_CHROME);
            const char *items[18] = { tr("exp_ctx_open"), "Ouvrir avec...", tr("exp_ctx_copy"), tr("exp_ctx_cut"), tr("exp_ctx_copy_path"), tr("exp_ctx_rename"), tr("exp_ctx_delete"), tr("exp_ctx_properties"), tr("exp_ctx_paste"), tr("exp_ctx_new_folder"), tr("exp_ctx_new_text"), tr("exp_ctx_send_to"), tr("exp_ctx_pin_taskbar"), tr("exp_ctx_pin_quick"), tr("exp_ctx_refresh"), tr("exp_ctx_view"), tr("exp_ctx_open_terminal"), tr("exp_ctx_open_cmd") };
            for (int i = 0; i < nctx; i++) {
                int iy = y + myr + 4 + i * item_h;
                if (ex_ctx_kbd && ex_ctx_sel == i && !ex_ctx_view && !ex_ctx_send)
                    gfx_fill(x + mxr + 2, iy, menu_w - 4, item_h, C_HOVER_CHROME);
                if ((i == 15 && ex_ctx_view) || (i == 11 && ex_ctx_send))
                    gfx_fill(x + mxr + 2, iy, menu_w - 4, item_h, C_ACTIVE_CHROME);
                /* Windows 11 paints the file commands with their real icons;
                 * these are the same Windows ICO/glyph assets the ribbon and
                 * the taskbar use, never a drawn stand-in. */
                int ci = -1;
                if (i == 2) ci = WC_ICON_COPY;
                else if (i == 3) ci = WC_ICON_CUT;
                else if (i == 5) ci = WC_ICON_RENAME;
                else if (i == 6) ci = WC_ICON_DELETE;
                else if (i == 9) ci = WC_ICON_ADD;
                if (ci >= 0) {
                    if (wc_icon_is_mask((enum wc_icon)ci))
                        gfx_blit_icon_tint(ci, 16, x + mxr + 8, iy + 3, C_INK_CHROME);
                    else
                        gfx_blit_icon(ci, 16, x + mxr + 8, iy + 3);
                }
                gfx_text_ui(x + mxr + (ci >= 0 ? 30 : 10), iy + 5, items[i],
                            (i == 8 && fileclip_count() <= 0) ? C_MUTED_CHROME : C_INK_CHROME);
                if (i == 0 && ex_ctx_idx >= 0 && ex_ctx_idx < ex_count && !ex_rows[ex_ctx_idx].dir) {
                    char eb[16]; ex_ext_of(ex_rows[ex_ctx_idx].full, eb, (int)sizeof eb);
                    int da = explorer_assoc_effective(eb);
                    if (da >= 0)
                        gfx_text_ui_bold(x + mxr + 62, iy + 5, explorer_assoc_name(da), C_INK_CHROME);
                }
                if (i == 11 || i == 15)
                    gfx_text_ui(x + mxr + menu_w - 16, iy + 5, ">", C_MUTED_CHROME);
            }
            /* Deux entrées ZIP dans un panneau accolé au-dessus du menu,
             * ou à sa gauche quand le menu est trop haut pour laisser la place. */
            {
                int zby = ex_ctx_y >= 52 ? ex_ctx_y - 48 : ex_ctx_y + item_h * nctx + 8;
                int zleft = 0;
                if (zby + 48 > h - 4) {
                    zleft = 1;
                    zby = ex_ctx_y;
                }
                int zbx = zleft ? (ex_ctx_x >= 164 ? ex_ctx_x - 164 : ex_ctx_x + menu_w + 4) : ex_ctx_x;
                int zx = x + zbx, zy = y + zby;
                gfx_blend_rect(zx + 4, zy + 4, menu_w, 48, C_BLACK_CHROME, 80);
                gfx_round_rect(zx, zy, menu_w, 48, 6, C_BORDER_CHROME);
                gfx_round_rect(zx + 1, zy + 1, menu_w - 2, 46, 5, C_WHITE_CHROME);
                gfx_text_ui(zx + 10, zy + 4 + 5, tr("exp_ctx_zip"), C_INK_CHROME);
                gfx_text_ui(zx + 10, zy + 4 + item_h + 5, tr("exp_ctx_unzip"), C_INK_CHROME);
            }
        }
        if (ex_ctx_send && ex_ctx_idx >= 0) {
            int sx, sy;
            ex_send_menu_rect(x, y, w, h, &sx, &sy);
            gfx_blend_rect(sx + 4, sy + 4, 140, 74, C_BLACK_CHROME, 80);
            gfx_round_rect(sx, sy, 140, 74, 6, C_BORDER_CHROME);
            gfx_round_rect(sx + 1, sy + 1, 138, 72, 5, C_WHITE_CHROME);
            const char *slabels[3] = { tr("exp_ctx_send_desktop"), tr("exp_ctx_send_documents"), tr("exp_ctx_send_pictures") };
            for (int i = 0; i < 3; i++) {
                int iy = sy + 4 + i * 22;
                if (ex_ctx_kbd && ex_ctx_sub_sel == i)
                    gfx_fill(sx + 2, iy, 136, 20, C_HOVER_CHROME);
                gfx_text_ui(sx + 12, iy + 5, slabels[i], C_INK_CHROME);
            }
        }
        if (ex_ctx_view) {
            int vx, vy;
            ex_view_menu_rect(x, y, w, h, &vx, &vy);
            gfx_blend_rect(vx + 4, vy + 4, 160, 162, C_BLACK_CHROME, 80);
            gfx_round_rect(vx, vy, 160, 162, 6, C_BORDER_CHROME);
            gfx_round_rect(vx + 1, vy + 1, 158, 160, 5, C_WHITE_CHROME);
            const char *vlabels[7] = { tr("exp_ctx_view_details"), tr("Détails"), tr("Grandes icônes"), tr("exp_ctx_view_list"), tr("exp_ctx_view_ext"), tr("exp_ctx_view_hidden"), tr("exp_ctx_view_tiles") };
            for (int i = 0; i < 7; i++) {
                int iy = vy + 4 + i * 22;
                if (ex_ctx_kbd && ex_ctx_sub_sel == i)
                    gfx_fill(vx + 2, iy, 156, 21, C_HOVER_CHROME);
                int active = (i >= 1 && i <= 3) ? (ex_view == i - 1) : (i == 0 ? ex_preview_on : (i == 4 ? ex_show_ext : (i == 5 ? ex_show_hidden : ex_view == 3)));
                if (i >= 1 && i <= 3 && ex_view == i - 1)
                    gfx_fill(vx + 2, iy, 156, 22, C_ACTIVE_CHROME);
                if (i == 0 || i == 4 || i == 5) {
                    gfx_fill(vx + 10, iy + 5, 12, 12, C_WHITE_CHROME);
                    gfx_frame(vx + 10, iy + 5, 12, 12, C_MUTED_CHROME);
                    if (active) gfx_fill(vx + 13, iy + 8, 7, 7, C_ACCENT_CHROME);
                }
                gfx_text_ui(vx + ((i == 0 || i == 4 || i == 5) ? 28 : 12), iy + 5, vlabels[i], C_INK_CHROME);
                if (i >= 1 && i <= 3 && ex_view == i - 1)
                    gfx_text_ui(vx + 138, iy + 5, "•", C_ACCENT_CHROME);
                if (i == 6 && ex_view == 3)
                    gfx_text_ui(vx + 138, iy + 5, "•", C_ACCENT_CHROME);
            }
        }
    }

    /* Open-with popup. */
    if (ex_openwith) {
        const char *apps[6] = { tr("Bloc-notes"), tr("WordPad"), tr("Photos"), tr("Lecteur multimédia"), tr("Visionneuse PDF"), tr("Annuler") };
        int dw = 220, dh = 6 * 24 + 16;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        gfx_blend_rect(x, y, w, h, C_BLACK_CHROME, 90);
        gfx_round_rect(dx, dy, dw, dh, 8, C_WHITE_CHROME);
        gfx_frame(dx, dy, dw, dh, C_BORDER_CHROME);
        gfx_text_ui_bold(dx + 12, dy + 10, tr("Ouvrir avec"), C_INK_CHROME);
        for (int i = 0; i < 6; i++) {
            int iy = dy + 30 + i * 24;
            gfx_text_ui(dx + 16, iy + 4, apps[i], C_INK_CHROME);
        }
    }

    /* Windows-style confirm dialog for delete / empty trash. */
    if (ex_confirming) {
        int dw = 360, dh = 150;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        gfx_blend_rect(x, y, w, h, C_BLACK_CHROME, 90);
        gfx_round_rect(dx, dy, dw, dh, 8, C_WHITE_CHROME);
        gfx_frame(dx, dy, dw, dh, C_BORDER_CHROME);
        gfx_text_ui_bold(dx + 16, dy + 16,
            ex_emptying ? tr("Vider la corbeille ?") : ex_permanent ? tr("Supprimer definitivement ?") : tr("Voulez-vous vraiment supprimer ?"),
            C_INK_CHROME);
        if (ex_emptying) {
            char msg[80]; int o = 0;
            const char *base = tr("Voulez-vous vraiment supprimer definitivement ces ");
            for (int i = 0; base[i] && o < 60; i++) msg[o++] = base[i];
            char num[8]; int ni = 0, t = ex_empty_cnt;
            if (t == 0) num[ni++] = '0';
            else { char tmp[8]; int ti = 0; while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; } while (ti > 0) num[ni++] = tmp[--ti]; }
            num[ni] = '\0';
            for (int i = 0; num[i] && o < 70; i++) msg[o++] = num[i];
            const char *suf = tr(" elements ?");
            for (int i = 0; suf[i] && o < 78; i++) msg[o++] = suf[i];
            msg[o] = '\0';
            gfx_text_ui(dx + 16, dy + 44, msg, C_MUTED_CHROME);
        } else {
            gfx_text_ui(dx + 16, dy + 44, tr("Cette action peut etre annulee depuis la corbeille."), C_MUTED_CHROME);
        }
        int by = dy + dh - 42;
        int obx = dx + dw - 176;
        gfx_round_rect(obx, by, 80, 30, 4, C_ACCENT_CHROME);
        gfx_text_ui(obx + 26, by + 8, tr("Oui"), gfx_rgb(0xFF, 0xFF, 0xFF));
        int nbx = dx + dw - 88;
        gfx_round_rect(nbx, by, 80, 30, 4, C_BTN_CHROME);
        gfx_frame(nbx, by, 80, 30, C_BORDER_CHROME);
        gfx_text_ui(nbx + 26, by + 8, tr("Non"), C_INK_CHROME);
    }
    if (ex_zip_dlg) {
        int dw = 420, dh = 160;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        gfx_blend_rect(x, y, w, h, C_BLACK_CHROME, 90);
        gfx_round_rect(dx, dy, dw, dh, 8, C_WHITE_CHROME);
        gfx_frame(dx, dy, dw, dh, C_BORDER_CHROME);
        gfx_text_ui_bold(dx + 16, dy + 14, tr("Conflit de nom ZIP"), C_INK_CHROME);
        gfx_text_ui(dx + 16, dy + 44, ex_zip_mode == 1 ? tr("L'archive existe deja :") :
                                                     tr("Le fichier suivant existe deja :"),
                    C_MUTED_CHROME);
        gfx_text_ui_ellipsis(dx + 16, dy + 66, ex_zip_conflict_path, dw - 32, C_INK_CHROME);
        int by = dy + dh - 44;
        int bx = dx + (dw - 350) / 2;
        gfx_round_rect(bx, by, 110, 30, 4, C_ACCENT_CHROME);
        gfx_text_ui(bx + 17, by + 8, tr("Remplacer"), gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_round_rect(bx + 120, by, 110, 30, 4, C_BTN_CHROME);
        gfx_frame(bx + 120, by, 110, 30, C_BORDER_CHROME);
        gfx_text_ui(bx + 120 + 17, by + 8, tr("Conserver"), C_INK_CHROME);
        gfx_round_rect(bx + 240, by, 110, 30, 4, C_BTN_CHROME);
        gfx_frame(bx + 240, by, 110, 30, C_BORDER_CHROME);
        gfx_text_ui(bx + 240 + 22, by + 8, tr("Annuler"), C_INK_CHROME);
        gfx_text_ui(dx + 16, dy + dh - 12, tr("R: remplacer  C: conserver  Echap: annuler"), C_MUTED_CHROME);
    }
}

static int explorer_middle_click_body(int x, int y, int w, int h, int mx, int my)
{
    (void)w; (void)h;
    if (my >= y && my < y + 24) {
        int tabx = x + 4;
        for (int t = 0; t < ex_tab_count; t++) {
            int tw = 120;
            if (mx >= tabx && mx < tabx + tw) {
                serial_write("explorer: tab middle close ");
                serial_write_dec((uint64_t)(t + 1));
                serial_write("\n");
                ex_tab_close_tab(t);
                return 1;
            }
            tabx += tw + 4;
        }
    }
    return 0;
}

static int explorer_click_body(int x, int y, int w, int h, int mx, int my)
{
    if (my >= y && my < y + 24) {
        /* Ribbon tab labels live in the top bar, right of the explorer tabs. */
        if (mx >= x + w - 150) {
            if (mx >= x + w - 146 && mx < x + w - 82) {
                if (ex_rib_tab != 1) {
                    ex_rib_tab = 1;
                    serial_write("wm: explorer ribbon tab partage\n");
                    klog("wm: explorer ribbon tab partage");
                }
                ex_rib_sort_open = 0; ex_rib_view_open = 0; ex_rib_send_open = 0;
            } else if (mx >= x + w - 74 && mx < x + w - 10) {
                if (ex_rib_tab != 0) {
                    ex_rib_tab = 0;
                    serial_write("wm: explorer ribbon tab accueil\n");
                    klog("wm: explorer ribbon tab accueil");
                }
                ex_rib_send_open = 0;
            }
            return 1;
        }
        /* Bascule de vue Détails / Tuiles (barre d'outils). */
        {
            int tgx = x + w - 310;
            if (my >= y + 3 && my < y + 23) {
                if (mx >= tgx && mx < tgx + 58) {
                    ex_set_view(0);
                    serial_write("wm: explorer view toggle details\n");
                    klog("wm: explorer view toggle details");
                    return 1;
                }
                if (mx >= tgx + 60 && mx < tgx + 118) {
                    ex_set_view(3);
                    serial_write("wm: explorer view toggle tuiles\n");
                    klog("wm: explorer view toggle tuiles");
                    return 1;
                }
            }
        }
        int tabx = x + 4;
        for (int t = 0; t < ex_tab_count; t++) {
            int tw = 120;
            if (mx >= tabx && mx < tabx + tw) {
                /* close button? */
                if (mx >= tabx + tw - 16) {
                    ex_tab_close_tab(t);
                } else {
                    ex_tab_switch_to(t);
                    ex_tab_drag_from = t;
                    ex_tab_drag_x0 = mx;
                    ex_tab_drag_active = 0;
                    ex_tab_drag_target = t;
                }
                return 1;
            }
            tabx += tw + 4;
        }
        /* new tab button: opens on the current folder with a fresh history. */
        if (mx >= tabx && mx < tabx + 24) {
            ex_tab_new_same();
            return 1;
        }
        return 1;
    }
    if (ex_rib_send_open) {
        int rx = x + 112, ry = y + 59, mw = 150, ih = 22;
        if (mx >= rx && mx < rx + mw && my >= ry + 4 && my < ry + 4 + ih * 3) {
            int it = (my - (ry + 4)) / ih;
            const char *tg[3] = { "Bureau", "docs", "src" };
            const char *lb[3] = { "Bureau", "Documents", "Images" };
            ex_rib_send_open = 0;
            ex_send_selected(tg[it], lb[it]);
            serial_write("wm: explorer ribbon send ");
            serial_write(lb[it]);
            serial_write("\n");
            return 1;
        }
        ex_rib_send_open = 0;
    }
    if (ex_rib_sort_open || ex_rib_view_open) {
        if (ex_rib_sort_open) {
            int rx = x + 502, ry = y + 59, mw = 150, ih = 22;
            if (mx >= rx && mx < rx + mw && my >= ry + 4 && my < ry + 4 + ih * 4) {
                int it = (my - (ry + 4)) / ih;
                int cols[4] = { 0, 1, 3, 2 };
                ex_rib_sort_open = 0;
                ex_sort_by(cols[it]);
                serial_write("wm: explorer ribbon sort ");
                serial_write(it == 0 ? "name" : it == 1 ? "date" : it == 2 ? "size" : "type");
                serial_write("\n");
                return 1;
            }
        }
        if (ex_rib_view_open) {
            int rx = x + 606, ry = y + 59, mw = 176, ih = 22;
            if (mx >= rx && mx < rx + mw && my >= ry + 4 && my < ry + 4 + ih * 6) {
                int it = (my - (ry + 4)) / ih;
                ex_rib_view_open = 0;
                if (it == 3) {
                    ex_details_set(!ex_preview_on);
                    serial_write("wm: explorer ribbon view details\n");
                    return 1;
                }
                if (it == 4) {
                    ex_details_opts = 1;
                    serial_write("wm: explorer details options open\n");
                    klog("wm: explorer details options open");
                    return 1;
                }
                int v = it == 5 ? 3 : it;
                ex_set_view(v);
                serial_write("wm: explorer ribbon view ");
                serial_write(v == 0 ? "details" : v == 1 ? "icones" : v == 2 ? "liste" : "tuiles");
                serial_write("\n");
                return 1;
            }
        }
        ex_rib_sort_open = 0;
        ex_rib_view_open = 0;
        if (my < y + 27 || my >= y + 57)
            return 1;
    }
    if (ex_confirming) {
        int dw = 360, dh = 150;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        int by = dy + dh - 42;
        int obx = dx + dw - 176;
        int nbx = dx + dw - 88;
        if (mx >= obx && mx < obx + 80 && my >= by && my < by + 30) {
            ex_confirming = 0;
            if (ex_emptying) { ex_emptying = 0; ex_empty_trash(); klog("wm: explorer empty confirmed"); }
            else if (ex_permanent) { ex_permanent = 0; ex_delete_permanent_now(); klog("wm: explorer permanent delete confirmed"); }
            else { ex_delete_now(); klog("wm: explorer delete confirmed"); }
            return 1;
        }
        if (mx >= nbx && mx < nbx + 80 && my >= by && my < by + 30) {
            ex_confirming = 0;
            ex_emptying = 0;
            ex_permanent = 0;
            ex_status_set(tr("annule"));
            klog("wm: explorer delete cancelled");
            return 1;
        }
        return 1;
    }
    if (ex_openwith) {
        int dw = 220, dh = 6 * 24 + 16;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        for (int i = 0; i < 6; i++) {
            int iy = dy + 30 + i * 24;
            if (mx >= dx + 8 && mx < dx + dw - 8 && my >= iy && my < iy + 22) {
                ex_openwith = 0;
                if (i == 5) { ex_status_set(tr("Annule")); return 1; }
                /* launch appropriate app */
                const char *f = ex_openwith_file;
                char ext[16]; ex_ext_of(f, ext, sizeof ext);
                ex_assoc_save(ext, i);
                if (i == 0) { desktop_open_note(f); ex_status_set(tr("Bloc-notes ouvert")); }
                else if (i == 1) { desktop_open_wordpad(f); ex_status_set(tr("WordPad ouvert")); }
                else if (i == 2) { desktop_open_photo(f); ex_status_set(tr("Photos ouvert")); }
                else if (i == 3) { desktop_open_media(f); ex_status_set(tr("Lecteur ouvert")); }
                else if (i == 4) { desktop_open_pdf(f); ex_status_set(tr("PDF ouvert")); }
                return 1;
            }
        }
        /* click outside closes */
        ex_openwith = 0;
        ex_status_set(tr("Annule"));
        return 1;
    }
    if (ex_zip_dlg) {
        int dw = 420, dh = 160;
        int dx = x + (w - dw) / 2;
        int dy = y + (h - dh) / 2;
        int by = dy + dh - 44;
        int bx = dx + (dw - 350) / 2;
        if (my >= by && my < by + 30) {
            if (mx >= bx && mx < bx + 110) { ex_zip_choice(0); return 1; }
            if (mx >= bx + 120 && mx < bx + 230) { ex_zip_choice(1); return 1; }
            if (mx >= bx + 240 && mx < bx + 350) { ex_zip_choice(2); return 1; }
        }
        return 1;
    }
    if (ex_addr_ctx) {
        int ix = x + ex_addr_ctx_x, iy = y + ex_addr_ctx_y;
        int menu_w = 186, item_h = 22;
        int hit = -1;
        if (mx >= ix + 4 && mx < ix + menu_w - 4 &&
            my >= iy + 4 && my < iy + 4 + 3 * item_h)
            hit = (my - (iy + 4)) / item_h;
        ex_addr_ctx = 0;
        if (hit == 0) {
            char disp[128];
            if (ex_addr_edit) ex_copy(disp, (int)sizeof disp, ex_addr);
            else ex_display_path(ex_path, disp, (int)sizeof disp);
            int n = ex_len(disp);
            if (n > 2047) n = 2047;
            for (int i = 0; i < n; i++) wc_clip[i] = disp[i];
            wc_clip[n] = '\0';
            wc_clip_len = n;
            desktop_clipboard_history_push(wc_clip, wc_clip_len);
            serial_write("wm: explorer address copied ");
            serial_write(disp);
            serial_write("\n");
        } else if (hit == 1) {
            if (wc_clip_len > 0) {
                char np[128]; int n = 0;
                for (int i = 0; i < wc_clip_len && n < 126; i++) {
                    char c = wc_clip[i];
                    if (c == '\n' || c == '\r') break;
                    np[n++] = c;
                }
                np[n] = '\0';
                ex_copy(ex_addr, (int)sizeof ex_addr, np);
                ex_addr_len = ex_len(ex_addr);
                ex_addr_fresh = 0;
                ex_addr_edit = 1;
                serial_write("wm: explorer address paste ");
                serial_write(ex_addr);
                serial_write("\n");
                ex_address_commit();
            } else {
                serial_write("wm: explorer address paste empty\n");
            }
        } else if (hit == 2) {
            ex_scan();
            serial_write("wm: explorer refreshed\n");
        } else {
            serial_write("wm: explorer address menu close\n");
        }
        return 1;
    }
    if (ex_ctx) {
        int mxr = mx - x;
        int myr = my - y;
        int menu_w = 160;
        int item_h = 22;
        if (ex_ctx_idx >= 0) {
            int nctx = ex_ctx_count();
            int zby = ex_ctx_y >= 52 ? ex_ctx_y - 48 : ex_ctx_y + item_h * nctx + 8;
            int zleft = 0;
            if (zby + 48 > h - 4) {
                zleft = 1;
                zby = ex_ctx_y;
            }
            int zbx = zleft ? (ex_ctx_x >= 164 ? ex_ctx_x - 164 : ex_ctx_x + menu_w + 4) : ex_ctx_x;
            if (mx >= x + zbx && mx < x + zbx + menu_w &&
                my >= y + zby && my < y + zby + 48) {
                int zi = (my - (y + zby) - 1) / item_h;
                if (zi < 0) zi = 0;
                if (zi > 1) zi = 1;
                ex_sel = ex_ctx_idx;
                ex_ctx = 0;
                ex_ctx_view = 0;
                ex_ctx_send = 0;
                if (zi == 0) ex_zip_start_compress(ex_ctx_idx);
                else ex_zip_start_extract(ex_ctx_idx);
                return 1;
            }
        }
        if (ex_ctx_sort && ex_ctx_idx < 0) {
            int sx, sy;
            ex_sort_menu_rect(x, y, w, h, &sx, &sy);
            if (mx >= sx && mx < sx + 146 && my >= sy && my < sy + 92) {
                int si = (my - sy - 2) / 22;
                if (si >= 0 && si < 4) {
                    int cols[4] = { 0, 1, 3, 2 };
                    ex_ctx = 0;
                    ex_ctx_sort = 0;
                    ex_sort_by(cols[si]);
                    serial_write("wm: explorer context sort ");
                    serial_write(si == 0 ? "name" : si == 1 ? "date" : si == 2 ? "size" : "type");
                    serial_write("\n");
                    klog("wm: explorer context sort %s", si == 0 ? "name" : si == 1 ? "date" : si == 2 ? "size" : "type");
                    return 1;
                }
            }
        }
        if (ex_ctx_view) {
            int vx, vy;
            ex_view_menu_rect(x, y, w, h, &vx, &vy);
            if (mx >= vx && mx < vx + 160 && my >= vy && my < vy + 162) {
                int vi = (my - vy - 4) / 22;
                if (vi == 0) {
                    ex_ctx = 0;
                    ex_ctx_view = 0;
                    ex_details_set(!ex_preview_on);
                    klog("wm: explorer view menu details");
                    return 1;
                }
                if (vi >= 1 && vi <= 3) {
                    ex_ctx = 0;
                    ex_ctx_view = 0;
                    ex_set_view(vi - 1);
                    klog("wm: explorer view menu %d", vi - 1);
                    return 1;
                }
                if (vi == 4) {
                    ex_ctx = 0;
                    ex_ctx_view = 0;
                    ex_toggle_show_ext();
                    klog("wm: explorer view menu show ext");
                    return 1;
                }
                if (vi == 5) {
                    ex_ctx = 0;
                    ex_ctx_view = 0;
                    ex_toggle_show_hidden();
                    klog("wm: explorer view menu show hidden");
                    return 1;
                }
                if (vi == 6) {
                    ex_ctx = 0;
                    ex_ctx_view = 0;
                    ex_set_view(3);
                    klog("wm: explorer view menu 3");
                    return 1;
                }
            }
        }
        if (ex_ctx_send && ex_ctx_idx >= 0) {
            int sx, sy;
            ex_send_menu_rect(x, y, w, h, &sx, &sy);
            if (mx >= sx && mx < sx + 140 && my >= sy && my < sy + 74) {
                int si = (my - sy - 4) / 22;
                if (si >= 0 && si < 3) {
                    const char *tg[3] = { "Bureau", "docs", "src" };
                    const char *lb[3] = { tr("exp_ctx_send_desktop"), tr("exp_ctx_send_documents"), tr("exp_ctx_send_pictures") };
                    ex_ctx = 0;
                    ex_ctx_send = 0;
                    ex_ctx_view = 0;
                    ex_send_selected(tg[si], lb[si]);
                    klog("wm: explorer context send %s", lb[si]);
                    return 1;
                }
            }
            if (mxr >= ex_ctx_x && mxr < ex_ctx_x + menu_w &&
                myr >= ex_ctx_y && myr < ex_ctx_y + item_h * ex_ctx_count() + 8) {
                int it = (myr - ex_ctx_y - 4) / item_h;
                if (it != 11) {
                    ex_ctx_send = 0;
                    ex_ctx_view = 0;
                }
            } else {
                ex_ctx = 0;
                ex_ctx_send = 0;
                ex_ctx_view = 0;
                return 1;
            }
        }
        if (ex_ctx_idx < 0) {
            int nx = x + ex_ctx_x + menu_w - 4;
            if (nx + 140 > x + w) nx = x + ex_ctx_x - 136;
            int ny = y + ex_ctx_y + 4 + 0 * item_h;
            if (ny + 48 > y + h) ny = y + h - 52;
            if (ex_ctx_new && mx >= nx && mx < nx + 140 &&
                my >= ny + 2 && my < ny + 46) {
                int ni = (my - ny - 2) / 22;
                ex_ctx = 0;
                ex_ctx_new = 0;
                ex_ctx_view = 0;
                ex_ctx_sort = 0;
                ex_inline_create(ni == 0);
                klog(ni == 0 ? "wm: explorer context new folder inline"
                             : "wm: explorer context new text file inline");
                return 1;
            }
            int menu_h = item_h * 6 + 8;
            if (mxr < ex_ctx_x || mxr >= ex_ctx_x + menu_w ||
                myr < ex_ctx_y || myr >= ex_ctx_y + menu_h) {
                ex_ctx = 0;
                ex_ctx_new = 0;
                ex_ctx_view = 0;
                ex_ctx_sort = 0;
                ex_ctx_send = 0;
                return 1;
            }
            int item = (myr - ex_ctx_y - 4) / item_h;
            if (item < 0) item = 0;
            if (item > 5) item = 5;
            if (item == 1 && fileclip_count() <= 0) return 1;
            if (item == 0) {
                ex_ctx_new = 1;
                ex_ctx_view = 0;
                ex_ctx_sort = 0;
                klog("wm: explorer context new menu");
            } else if (item == 1) {
                ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0;
                ex_paste();
                klog("wm: explorer context paste");
            } else if (item == 2) {
                ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0;
                ex_scan();
                ex_status_set(tr("actualise"));
                klog("wm: explorer context refresh");
            } else if (item == 3) {
                ex_ctx_sort = 1;
                ex_ctx_new = 0;
                ex_ctx_view = 0;
                klog("wm: explorer context sort menu");
            } else if (item == 4) {
                ex_ctx_view = 1;
                ex_ctx_new = 0;
                ex_ctx_sort = 0;
                klog("wm: explorer context view menu");
            } else {
                ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0;
                ex_props_open(-1);
                klog("wm: explorer context properties");
            }
            return 1;
        }
        int nctx = ex_ctx_count();
        int menu_h = item_h * nctx + 8;
        if (mxr < ex_ctx_x || mxr >= ex_ctx_x + menu_w ||
            myr < ex_ctx_y || myr >= ex_ctx_y + menu_h) {
            ex_ctx = 0;
            ex_ctx_view = 0;
            ex_ctx_send = 0;
            ex_ctx_sort = 0;
            return 1;
        }
        int item = (myr - ex_ctx_y - 4) / item_h;
        if (item < 0) item = 0;
        if (item >= nctx) item = nctx - 1;
        ex_sel = ex_ctx_idx;
        if (item == 8 && fileclip_count() <= 0) return 1;
        if (item == 0) {
            ex_enter(ex_ctx_idx);
            klog("wm: explorer context open");
        } else if (item == 1) {
            ex_open_with(ex_ctx_idx);
            klog("wm: explorer context open with");
        } else if (item == 2) {
            ex_copy_selected(0);
            klog("wm: explorer context copy");
        } else if (item == 3) {
            ex_copy_selected(1);
            klog("wm: explorer context cut");
        } else if (item == 4) {
            ex_copy_path_idx(ex_ctx_idx);
            klog("wm: explorer context copy path");
        } else if (item == 5) {
            ex_rename();
            klog("wm: explorer context rename");
        } else if (item == 6) {
            ex_delete();
            klog("wm: explorer context delete");
        } else if (item == 7) {
            ex_props_open(ex_ctx_idx);
            klog("wm: explorer context properties");
        } else if (item == 8) {
            ex_paste();
            klog("wm: explorer context paste");
        } else if (item == 9) {
            ex_new_folder();
            klog("wm: explorer context new folder");
        } else if (item == 10) {
            ex_new_text_file();
            klog("wm: explorer context new text file");
        } else if (item == 11) {
            ex_ctx_send = 1;
            ex_ctx_view = 0;
            klog("wm: explorer context send menu");
        } else if (item == 12) {
            desktop_taskbar_pin(desktop_program_winid("explorer"), 1);
            klog("wm: taskbar pinned");
        } else if (item == 13) {
            ex_quick_pin_idx(ex_ctx_idx);
            klog("wm: explorer context quick pin");
        } else if (item == 14) {
            ex_scan();
            ex_status_set(tr("actualise"));
            klog("wm: explorer context refresh");
        } else if (item == 15) {
            ex_ctx_view = 1;
            ex_ctx_send = 0;
            klog("wm: explorer context view menu");
        } else if (item == 16 || item == 17) {
            ex_sel = ex_ctx_idx;
            if (ex_ctx_idx >= 0 && ex_ctx_idx < ex_count && ex_rows[ex_ctx_idx].dir) {
                const char *folder = ex_rows[ex_ctx_idx].full;
                serial_write(item == 16 ? "explorer: open terminal " : "explorer: open prompt ");
                serial_write(folder);
                serial_write("\n");
                desktop_open_terminal_at(folder);
                if (item == 16) klog("wm: explorer open in terminal %s", folder);
                else klog("wm: explorer open in command prompt %s", folder);
            }
        }
        if (item != 11 && item != 15) {
            ex_ctx = 0;
            ex_ctx_view = 0;
            ex_ctx_send = 0;
            ex_ctx_sort = 0;
        }
        return 1;
    }

    if (ex_props) {
        int pw = 440, ph = 320;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        if (px < x + 4) px = x + 4;
        if (py < y + 4) py = y + 4;
        if (ex_props_tab == 0 && my >= py + 242 && my < py + 262) {
            int hit_ro = (mx >= px + 18 && mx < px + 150);
            int hit_hd = (mx >= px + 188 && mx < px + 290);
            if (hit_ro || hit_hd) {
                if (hit_ro) {
                    ex_props_readonly = !ex_props_readonly;
                    vfs_set_readonly(ex_props_path, ex_props_readonly);
                    serial_write("props: set readonly ");
                    serial_write(ex_props_readonly ? "on " : "off ");
                    serial_write(ex_props_name);
                    serial_write("\n");
                } else {
                    ex_props_hidden = !ex_props_hidden;
                    vfs_set_hidden(ex_props_path, ex_props_hidden);
                    serial_write("props: set hidden ");
                    serial_write(ex_props_hidden ? "on " : "off ");
                    serial_write(ex_props_name);
                    serial_write("\n");
                }
                disk_save();
                serial_write("props: attributes name="); serial_write(ex_props_name);
                serial_write(" readonly="); serial_write_dec((uint64_t)ex_props_readonly);
                serial_write(" hidden="); serial_write_dec((uint64_t)ex_props_hidden);
                serial_write(" archive="); serial_write_dec((uint64_t)!ex_props_dir);
                serial_write(" dir="); serial_write_dec((uint64_t)ex_props_dir);
                serial_write("\n");
                return 1;
            }
        }
        if (mx >= px && mx < px + pw && my >= py && my < py + ph &&
            my >= py + 42 && my < py + 66) {
            int tab = (mx - (px + 18)) / 112;
            if (tab >= 0 && tab < 3) {
                ex_props_tab = tab;
                serial_write("wm: explorer properties tab ");
                serial_write(tab == 0 ? "general" : tab == 1 ? "details" : "security");
                serial_write("\n");
                if (tab == 1) {
                    serial_write("props: details name="); serial_write(ex_props_name);
                    serial_write(" size=");
                    serial_write_dec((uint64_t)(ex_props_dir ? ex_props_total : ex_props_size));
                    serial_write(" creation="); serial_write(ex_props_cdate);
                    serial_write(" modification="); serial_write(ex_props_date);
                    serial_write(" items="); serial_write_dec((uint64_t)ex_props_items);
                    serial_write(" type="); serial_write(ex_props_type);
                    serial_write(" path="); serial_write(ex_props_path);
                    serial_write(" attributes=");
                    serial_write(ex_props_readonly ? "readonly"
                                : (ex_props_writable ? (ex_props_dir ? "dossier,writable" : "archive,writable")
                                                     : "readonly"));
                    if (ex_props_hidden) serial_write(",hidden");
                    serial_write(" mime="); serial_write(ex_props_mime);
                    if (ex_props_img_w > 0 && ex_props_img_h > 0) {
                        serial_write(" dimensions="); serial_write_dec((uint64_t)ex_props_img_w);
                        serial_write("x"); serial_write_dec((uint64_t)ex_props_img_h);
                    }
                    serial_write("\n");
                }
                return 1;
            }
        }
        int by = py + ph - 44;
        int okx = px + pw - 112, cx = px + pw - 204;
        if (mx >= okx && mx < okx + 92 && my >= by && my < by + 28) {
            ex_props = 0;
            serial_write("wm: explorer properties ok\n");
            serial_write("wm: explorer properties closed\n");
            return 1;
        }
        if (mx >= cx && mx < cx + 84 && my >= by && my < by + 28) {
            ex_props = 0;
            serial_write("wm: explorer properties cancel\n");
            serial_write("wm: explorer properties closed\n");
            return 1;
        }
        ex_props = 0;
        serial_write("wm: explorer properties closed\n");
        return 1;
    }

    if (ex_dlg) {
        int by = ex_dlg_y + ex_dlg_h - 44;
        int okx = ex_dlg_x + ex_dlg_w - 196;
        int cx = ex_dlg_x + ex_dlg_w - 104;
        if (mx >= okx && mx < okx + 88 && my >= by && my < by + 30) {
            ex_dialog_commit();
            return 1;
        }
        if (mx >= cx && mx < cx + 84 && my >= by && my < by + 30) {
            ex_dlg = 0;
            klog("wm: explorer dialog cancelled");
            return 1;
        }
        return 1;
    }

    ex_favs_ensure_loaded();
    int acy = y + EX_CMD_H;
    /* Address bar: click to edit, Enter to go. Any other click first applies
     * what is typed, the way a browser commits the address. */
    if (ex_addr_edit) {
        if (my >= acy + 8 && my < acy + 38 &&
            mx >= x + EX_SIDE_W + 46 && mx < x + w - 204)
            return 1;
        ex_address_commit();
    }

    /* Ribbon tab labels live in the top bar, right of the explorer tabs. */
    if (my >= y && my < y + 24 && mx >= x + w - 150) {
        if (mx >= x + w - 146 && mx < x + w - 82) {
            if (ex_rib_tab != 1) {
                ex_rib_tab = 1;
                serial_write("wm: explorer ribbon tab partage\n");
                klog("wm: explorer ribbon tab partage");
            }
            ex_rib_sort_open = 0; ex_rib_view_open = 0; ex_rib_send_open = 0;
        } else if (mx >= x + w - 74 && mx < x + w - 10) {
            if (ex_rib_tab != 0) {
                ex_rib_tab = 0;
                serial_write("wm: explorer ribbon tab accueil\n");
                klog("wm: explorer ribbon tab accueil");
            }
            ex_rib_send_open = 0;
        }
        return 1;
    }
    if (ex_details_opts) {
        int rx = x + w - 246, ry = y + 59, mw = 236, ih = 22;
        if (mx >= rx && mx < rx + mw && my >= ry + 4 && my < ry + 4 + ih * 4) {
            int it = (my - (ry + 4)) / ih;
            if (it == 0) {
                ex_details_set(!ex_preview_on);
                serial_write("wm: explorer details options toggle\n");
            } else if (it == 1) {
                ex_details_rows = (ex_details_rows + 1) % 3;
                serial_write("wm: explorer details rows ");
                serial_write(ex_rows_name(ex_details_rows));
                serial_write("\n");
            } else if (it == 2) {
                ex_preview_read = !ex_preview_read;
                serial_write(ex_preview_read ? "wm: explorer details readable on\n" : "wm: explorer details readable off\n");
            } else {
                ex_details_opts = 0;
                serial_write("wm: explorer details options close\n");
            }
            return 1;
        }
        ex_details_opts = 0;
    }
    /* Command bar: the buttons are drawn at y+27..y+57. */
    if (my >= y + 27 && my < y + 57) {
        if (strcmp(ex_path, tr("recycle_bin")) == 0) {
            int rx = x + w - 12 - 100;
            if (mx >= rx && mx < rx + 100 && ex_has_selection()) {
                ex_restore_selected(); klog("wm: explorer restore btn");
                return 1;
            }
            int ax = rx - 8 - 136;
            if (mx >= ax && mx < ax + 136 && ex_count > 0) {
                ex_restore_all(); klog("wm: explorer restore all btn");
                return 1;
            }
            int vx = ax - 8 - 152;
            if (mx >= vx && mx < vx + 152 && ex_count > 0) {
                ex_empty_prompt();
                return 1;
            }
            return 1;
        }
        if (ex_rib_tab == 1) {
            if (mx >= x + 8 && mx < x + 104) { ex_rib_share(); return 1; }
            if (mx >= x + 112 && mx < x + 224) {
                ex_rib_send_open = ex_rib_send_open ? 0 : 1;
                serial_write(ex_rib_send_open ? "wm: explorer ribbon send open\n" : "wm: explorer ribbon send close\n");
                return 1;
            }
            if (mx >= x + 232 && mx < x + 324) { ex_rib_print(); return 1; }
            if (mx >= x + 332 && mx < x + 476) {
                int idx = ex_primary_sel();
                if (idx >= 0) ex_copy_path_idx(idx);
                else ex_status_set(tr("selectionnez_un_element"));
                return 1;
            }
            if (mx >= x + 484 && mx < x + 584) {
                int idx = ex_primary_sel();
                ex_props_open(idx >= 0 ? idx : -1);
                serial_write("wm: explorer ribbon properties\n");
                klog("wm: explorer ribbon properties");
                return 1;
            }
            return 1;
        }
        if (mx >= x + 8 && mx < x + 92) { ex_new_folder(); return 1; }
        if (mx >= x + 96 && mx < x + 192) { ex_copy_selected(0); return 1; }
        if (mx >= x + 196 && mx < x + 280) { ex_copy_selected(1); return 1; }
        if (mx >= x + 284 && mx < x + 368) { ex_paste(); return 1; }
        if (mx >= x + 372 && mx < x + 432) { ex_rename(); return 1; }
        if (mx >= x + 436 && mx < x + 498) {
            ex_scan();
            ex_status_set(tr("Actualise"));
            ex_rib_sort_open = 0;
            ex_rib_view_open = 0;
            serial_write("wm: explorer ribbon refresh\n");
            klog("wm: explorer ribbon refresh");
            return 1;
        }
        if (mx >= x + 502 && mx < x + 558) {
            ex_rib_sort_open = ex_rib_sort_open ? 0 : 1;
            ex_rib_view_open = 0;
            serial_write(ex_rib_sort_open ? "wm: explorer ribbon sort open\n" : "wm: explorer ribbon sort close\n");
            return 1;
        }
        if (mx >= x + 562 && mx < x + 618) { ex_delete(); return 1; }
        if (mx >= x + 622 && mx < x + 680) {
            ex_rib_view_open = ex_rib_view_open ? 0 : 1;
            ex_rib_sort_open = 0;
            serial_write(ex_rib_view_open ? "wm: explorer ribbon view open\n" : "wm: explorer ribbon view close\n");
            return 1;
        }
        if (mx >= x + w - 74 && mx < x + w - 6) {
            ex_details_set(!ex_preview_on);
            return 1;
        }
    }

    int cy = y + EX_CMD_H;
    if (my < cy)
        return 1;

    /* Star button: pin/unpin current folder. */
    if (my >= cy + 8 && my < cy + 38 &&
        mx >= x + w - 226 && mx < x + w - 198) {
        ex_fav_toggle();
        return 1;
    }
    /* Recent paths button (puce). */
    if (my >= cy + 8 && my < cy + 38 &&
        mx >= x + w - 196 && mx < x + w - 168) {
        ex_recent_open = !ex_recent_open;
        return 1;
    }
    /* Recent dropdown selection. */
    if (ex_recent_open && my >= cy + 40 && my < cy + 40 + ex_hist_n * 18 &&
        mx >= x + w - 260 && mx < x + w - 90) {
        int idx = (my - (cy + 40)) / 18;
        if (idx >= 0 && idx < ex_hist_n) {
            ex_copy(ex_path, (int)sizeof ex_path, ex_hist[idx]);
            ex_hist_i = idx;
            ex_path_save();
            ex_sel = -1;
            ex_page = 0;
            ex_recent_open = 0;
            ex_scan();
            serial_write("explorer: recent selected\n");
            return 1;
        }
    }
    if (ex_recent_open) ex_recent_open = 0;
    /* View cycle button: Details -> Icones -> Liste -> Details. */
    if (my >= cy + 8 && my < cy + 38 &&
        mx >= x + w - 260 && mx < x + w - 232) {
        /* Keep the legacy 3-step cycle (Details, Icones, Liste);
         * Tuiles (3) is reached from the toolbar toggle button. */
        ex_set_view((ex_view + 1) % 3);
        return 1;
    }

    /* The address field itself. */
    if (!ex_addr_edit && my >= cy + 8 && my < cy + 38 &&
        mx >= x + EX_SIDE_W + 82 && mx < x + w - 204) {
        for (int i = 0; i < ex_crumb_n; i++) {
            if (mx >= ex_crumb_x[i] && mx < ex_crumb_x[i] + ex_crumb_w[i]) {
                if (ex_crumb_path[i][0] != '\0' &&
                    strcmp(ex_crumb_path[i], ex_path) != 0) {
                    ex_filters_reset(); ex_search_edit = 0;
                    ex_copy(ex_path, (int)sizeof ex_path, ex_crumb_path[i]);
                    ex_hist_push(ex_path);
                    ex_path_save();
                    ex_sel = -1;
                    ex_page = 0;
                    serial_write("wm: explorer address ");
                    serial_write(ex_path);
                    serial_write("\n");
                    ex_scan();
                    serial_write("wm: explorer rows ");
                    serial_write_dec((uint64_t)ex_count);
                    serial_write("\n");
                    serial_write("explorer: breadcrumb ");
                    serial_write(ex_path);
                    serial_write("\n");
                    return 1;
                }
            }
        }
        ex_address_begin();
        return 1;
    }

    /* Search box. */
    {
        int _cx0 = x + EX_SIDE_W;
        int _cw = w - EX_SIDE_W;
        int _ay = cy + 8;
        if (my >= _ay && my < _ay + 30 && mx >= _cx0 + _cw - 194 && mx < _cx0 + _cw - 8) {
        if (ex_filter_len > 0 && mx >= _cx0 + _cw - 30) {
            ex_filters_reset();
            ex_scan();
            ex_status_set(tr("ready"));
            klog("wm: explorer search cleared");
            return 1;
        }
        ex_filters_reset();
        ex_search_edit = 1;
        ex_scan();
        ex_status_set(tr("Recherche"));
        klog("wm: explorer search edit");
        return 1;
        }
    }

    /* Filtres : puces de type du panneau de recherche. */
    if (ex_search_edit) {
        int fx = x + EX_SIDE_W + (w - EX_SIDE_W) - 568;
        int fy = cy + 8 + 36 + 32;
        if (my >= fy && my < fy + 28) {
            int tx = fx + 8;
            for (int j = 0; j < 7; j++) {
                int tw = ex_ft_widths[j];
                if (mx >= tx && mx < tx + tw) {
                    if (ex_filter_len <= 0) {
                        ex_filters_reset();
                        ex_scan();
                        ex_status_set(tr("ready"));
                        klog("wm: explorer search cleared");
                        return 1;
                    }
                    ex_ftype = j;
                    ex_page = 0;
                    serial_write("explorer: filter type=");
                    serial_write(ex_ftype_token());
                    serial_write("\n");
                    ex_scan();
                    return 1;
                }
                tx += tw + ex_ft_gap;
            }
        }
    }

    /* Column headers: click to sort, click the active column to reverse. */
    {
        int _cx0 = x + EX_SIDE_W;
        int _cw = w - EX_SIDE_W;
        int list_cw = _cw - ex_preview_w(w);
        int ay = cy + 8;
        int ly = ay + 40 + (ex_search_edit ? 78 : 0);
        if (ex_view == 0 && mx >= _cx0 + 8 && mx < _cx0 + list_cw - 8 &&
            my >= ly && my < ly + 22) {
            int is_bin = strcmp(ex_path, tr("recycle_bin")) == 0 || ex_search_active;
            ex_sort_by(ex_detail_hit_column(is_bin ? 1 : 0, mx - _cx0));
            return 1;
        }
    }

    /* Sidebar. */
    struct ex_side_row side_rows[EX_SIDE_MAX];
    int side_n = ex_build_side_rows(side_rows, EX_SIDE_MAX);
    if (mx < x + EX_SIDE_W) {
        for (int i = 0; i < side_n; i++) {
            int ry = ex_nav_row_y(cy, i);
            if (my >= ry && my < ry + EX_NAV_H - 2) {
                struct ex_side_row *sr = &side_rows[i];
                ex_tree_focus = i;
                ex_list_focus = 0;
                if (sr->treeidx >= 0 && sr->depth == 0 &&
                    mx >= x + EX_SIDE_W - 34) {
                    int ti = sr->treeidx;
                    ex_tree_open[ti] = !ex_tree_open[ti];
                    if (ex_tree_open[ti]) ex_tree_scan(ti);
                    ex_scan();
                    klog("wm: explorer tree %s %s", ex_tree_open[ti] ? "expand" : "collapse", sr->label);
                    serial_write("explorer: nav tree ");
                    serial_write(ex_tree_open[ti] ? "expand " : "collapse ");
                    serial_write(sr->label);
                    serial_write("\n");
                    return 1;
                }
                if (sr->navidx == -2) return 1;
                if (sr->path[0] == '\0' && sr->depth > 0) return 1;
                ex_filters_reset(); ex_search_edit = 0;
                ex_copy(ex_path, (int)sizeof ex_path, sr->path);
                ex_hist_push(ex_path);
                ex_path_save();
                ex_sel = -1;
                ex_page = 0;
                ex_scan();
                ex_status_set(tr("ready"));
                klog("wm: explorer tab %s", ex_tab_name());
                serial_write("wm: explorer tab ");
                serial_write(ex_tab_name());
                serial_write("\n");
                serial_write("wm: explorer address ");
                serial_write(ex_path[0] ? ex_path : "C:\\");
                serial_write("\n");
                serial_write("wm: explorer rows ");
                serial_write_dec((uint64_t)ex_count);
                serial_write("\n");
                if (sr->depth > 0) {
                    klog("wm: explorer tree folder %s", sr->full);
                }
                serial_write("explorer: nav pane select ");
                serial_write(sr->depth > 0 ? sr->label : ex_nav[sr->navidx].label);
                serial_write("\n");
                if (sr->depth == 0 && ex_is_library(sr->navidx)) {
                    serial_write("explorer: library ");
                    serial_write(ex_nav[sr->navidx].label);
                    serial_write(" path=");
                    serial_write(ex_nav[sr->navidx].path);
                    serial_write(" items=");
                    serial_write_dec((uint64_t)ex_lib_count(ex_nav[sr->navidx].path));
                    serial_write("\n");
                }
                return 1;
            }
        }
        /* Acces rapide: Fichiers recents then pinned/recent folders. */
        {
            int qhdr = ex_nav_end_y(cy, side_n) + 4;
            int q0 = qhdr + 16;
            if (my >= q0 && my < q0 + 24) {
                ex_filters_reset(); ex_search_edit = 0;
                ex_copy(ex_path, (int)sizeof ex_path, "recent");
                ex_sel = -1; ex_page = 0;
                ex_scan();
                serial_write("explorer: quick open recent\n");
                klog("wm: explorer recent files");
                return 1;
            }
            for (int i = 0; i < ex_quick_n; i++) {
                int ry = q0 + (i + 1) * 24;
                if (my >= ry && my < ry + 24) {
                    ex_filters_reset(); ex_search_edit = 0;
                    ex_copy(ex_path, (int)sizeof ex_path, ex_quick[i]);
                    ex_hist_push(ex_path);
                    ex_path_save();
                    ex_sel = -1; ex_page = 0;
                    ex_status_set(tr("ready"));
                    serial_write("explorer: quick open ");
                    serial_write(ex_path);
                    serial_write("\n");
                    ex_scan();
                    return 1;
                }
            }
        }
        /* Lecteurs: C: RAM store + mounted FAT volumes, live geometry. */
        {
            int drive0 = ex_nav_end_y(cy, side_n) + 12 + ex_quick_block() + 22;
            int nv = volume_count();
            if (nv > 5) nv = 5;
            for (int i = 0; i < nv; i++) {
                struct wc_volume_info v;
                if (volume_get(i, &v) != 0) continue;
                int ry = drive0 + i * 26;
                if (my >= ry && my < ry + 24) {
                    ex_filters_reset(); ex_search_edit = 0;
                    if (v.kind == 0) {
                        ex_path[0] = '\0';
                    } else {
                        ex_path[0] = v.letter; ex_path[1] = ':'; ex_path[2] = '\0';
                    }
                    ex_hist_push(ex_path);
                    ex_path_save();
                    ex_sel = -1;
                    ex_page = 0;
                    ex_status_set(tr("ready"));
                    klog("wm: explorer drive %c: %s %s %u bytes, %u free",
                         v.letter, v.label, v.fstype,
                                                   (unsigned)v.total_bytes, (unsigned)v.free_bytes);
                    if (v.kind != 0) serial_write("wm: removable disk\n");
                    ex_scan();
                    serial_write("wm: explorer rows ");
                    serial_write_dec((uint64_t)ex_count);
                    serial_write("\n");
                    serial_write("explorer: nav pane select ");
                    serial_write(v.kind == 0 ? "Ce PC" : "drive");
                    serial_write("\n");
                    return 1;
                }
            }
        }
        /* Favorites. */
        ex_favs_ensure_loaded();
        int fav_header_y = ex_nav_end_y(cy, side_n) + 12 + ex_quick_block() + 22 +
                           (volume_count() > 5 ? 5 : volume_count()) * 26 + 8;
        int fav0 = fav_header_y + 20;
        for (int i = 0; i < ex_fav_n; i++) {
            int ry = fav0 + i * 26;
            if (my >= ry && my < ry + 24) {
                /* x button on the right removes. */
                if (mx >= x + EX_SIDE_W - 28) {
                    ex_fav_remove(i);
                    return 1;
                }
                ex_filters_reset(); ex_search_edit = 0;
                ex_copy(ex_path, (int)sizeof ex_path, ex_favs[i]);
                ex_hist_push(ex_path);
                ex_path_save();
                ex_sel = -1;
                ex_page = 0;
                ex_status_set(tr("ready"));
                serial_write("wm: explorer fav ");
                serial_write(ex_path);
                serial_write("\n");
                ex_scan();
                return 1;
            }
        }
        return 1;
    }

    /* Back button. */
    if (my >= cy + 8 && my < cy + 38 && mx >= x + EX_SIDE_W + 8 &&
        mx < x + EX_SIDE_W + 40) {
        if (ex_hist_i > 0) {
            ex_filters_reset(); ex_search_edit = 0;
            ex_hist_i--;
            ex_copy(ex_path, (int)sizeof ex_path, ex_hist[ex_hist_i]);
            ex_path_save();
            ex_sel = -1;
            ex_page = 0;
            serial_write("wm: explorer address ");
            serial_write(ex_path[0] ? ex_path : "C:\\");
            serial_write("\n");
            ex_scan();
            serial_write("wm: explorer rows ");
            serial_write_dec((uint64_t)ex_count);
            serial_write("\n");
            serial_write("explorer: back\n");
        }
        return 1;
    }

    /* Forward button. */
    if (my >= cy + 8 && my < cy + 38 && mx >= x + EX_SIDE_W + 44 &&
        mx < x + EX_SIDE_W + 76) {
        if (ex_hist_i >= 0 && ex_hist_i < ex_hist_n - 1) {
            ex_hist_i++;
            ex_copy(ex_path, (int)sizeof ex_path, ex_hist[ex_hist_i]);
            ex_path_save();
            ex_sel = -1;
            ex_page = 0;
            serial_write("wm: explorer address ");
            serial_write(ex_path[0] ? ex_path : "C:\\");
            serial_write("\n");
            ex_scan();
            serial_write("wm: explorer rows ");
            serial_write_dec((uint64_t)ex_count);
            serial_write("\n");
            serial_write("explorer: forward\n");
        }
        return 1;
    }

    /* Rows (details/list) or tiles (icons): click selects, double-click
     * within half a second opens, Ctrl/Shift extend the selection. */
    int ly = cy + 40 + (ex_search_edit ? 78 : 0) + 22;
    int avail = (cy + (h - EX_CMD_H) - EX_STATUS) - ly;
    int list_cw = (w - EX_SIDE_W) - ex_preview_w(w);
    int cols = ex_grid_cols(list_cw);
    int vis = avail / EX_ROW_H;
    if (vis < 1) vis = 1;
    int rows_icon = avail / ex_cell_h();
    if (rows_icon < 1) rows_icon = 1;
    int shown = ex_grid_mode() ? rows_icon : vis;
    int idx = -1;

    /* Scroll bar click: jump to the matching part of the listing. */
    if (mx >= x + EX_SIDE_W + list_cw - 16 && mx < x + EX_SIDE_W + list_cw - 2 &&
        my >= ly && my < cy + (h - EX_CMD_H) - EX_STATUS) {
        int total = ex_grid_mode() ? (ex_count + cols - 1) / cols : ex_count;
        if (total > shown && ex_count > 0) {
            int track_h = cy + (h - EX_CMD_H) - EX_STATUS - ly;
            int rel = my - ly;
            int max_top = total - shown;
            ex_page = track_h > 0 ? rel * max_top / track_h : 0;
            if (ex_page > max_top) ex_page = max_top;
            if (ex_page < 0) ex_page = 0;
            serial_write("wm: explorer scroll bar ");
            serial_write_dec((uint64_t)ex_page);
            serial_write("\n");
            return 1;
        }
    }

    if (ex_grid_mode()) {
        int cell_w = (list_cw - 16) / cols;
        int gch = ex_cell_h();
        if (my >= ly && my < ly + shown * gch &&
            mx >= x + EX_SIDE_W + 8 && mx < x + EX_SIDE_W + list_cw - 8) {
            int gc = (mx - (x + EX_SIDE_W + 8)) / cell_w;
            int gr = (my - ly) / gch;
            if (gc >= 0 && gc < cols && gr >= 0 && gr < shown) {
                idx = (ex_page + gr) * cols + gc;
                if (idx >= ex_count) idx = -1;
            }
        }
    } else if (my >= ly && my < ly + vis * EX_ROW_H &&
               mx >= x + EX_SIDE_W + 8 && mx < x + EX_SIDE_W + list_cw - 18) {
        int row = (my - ly) / EX_ROW_H;
        idx = ex_page + row;
        if (idx < 0 || idx >= ex_count) idx = -1;
    }

    if (idx >= 0) {
        ex_list_focus = 1;
        ex_tree_focus = -1;
        uint64_t now = timer_ticks();
        int dbl = (idx == ex_click_row && now - ex_click_tick <= 50);
        ex_click_row = idx;
        ex_click_tick = now;
        int ctrl = keyboard_ctrl_down();
        int shift = keyboard_shift_down();
        if (dbl) {
            ex_click_row = -1;
            for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
            ex_selected[idx] = 1;
            ex_sel = idx;
            ex_sel_anchor = idx;
            ex_enter(idx);
            return 1;
        }
        if (shift) {
            int anchor = (ex_sel_anchor >= 0 && ex_sel_anchor < ex_count) ? ex_sel_anchor : idx;
            if (!ctrl) for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
            int a = anchor, b = idx;
            if (a > b) { int t = a; a = b; b = t; }
            for (int i = a; i <= b; i++) ex_selected[i] = 1;
            ex_sel = idx;
        } else if (ctrl) {
            ex_selected[idx] = !ex_selected[idx];
            if (ex_selected[idx]) { ex_sel = idx; ex_sel_anchor = idx; }
            else {
                int found = -1;
                for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { found = i; break; }
                ex_sel = found;
                if (ex_has_selection()) ex_sel_anchor = ex_sel;
            }
        } else {
            for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
            ex_selected[idx] = 1;
            ex_sel = idx;
            ex_sel_anchor = idx;
        }
        if (!shift) {
            ex_drag_armed = 1;
            ex_drag_dx = mx;
            ex_drag_dy = my;
            ex_copy(ex_drag_src, (int)sizeof ex_drag_src, ex_rows[idx].full);
            serial_write("explorer: drag ");
            serial_write(ex_rows[idx].name);
            serial_write("\n");
        }
        klog("wm: explorer select %s", ex_rows[idx].name);
        {
            char idate[24];
            ex_fmt_date(ex_rows[idx].mtime, idate, (int)sizeof idate);
            serial_write("wm: explorer item ");
            serial_write(ex_rows[idx].name);
            serial_write(" size=");
            serial_write_dec((uint64_t)ex_rows[idx].size);
            serial_write(" type=");
            serial_write(ex_type_label(&ex_rows[idx]));
            serial_write(" modified=");
            serial_write(idate);
            serial_write("\n");
        }
        return 1;
    }

    /* Status bar pager: one page = one screenful of rows. */
    int sy = y + h - EX_STATUS;
    if (my >= sy && my < y + h) {
        int total = ex_grid_mode() ? (ex_count + cols - 1) / cols : ex_count;
        int max_top = total > shown ? total - shown : 0;
        if (mx >= x + w - 120 && mx < x + w - 80 && ex_page > 0) {
            ex_page -= shown;
            if (ex_page < 0) ex_page = 0;
            return 1;
        }
        if (mx >= x + w - 48 && mx < x + w - 12 && ex_page < max_top) {
            ex_page += shown;
            if (ex_page > max_top) ex_page = max_top;
            return 1;
        }
    }
    return 1;
}

static int explorer_typing_body(void)
{
    return ex_dlg != 0 || ex_addr_edit || ex_search_edit || ex_confirming ||
           ex_props || ex_inline || ex_zip_dlg;
}

static void ex_empty_prompt(void)
{
    ex_scan();
    int cnt = ex_count;
    ex_empty_cnt = cnt;
    ex_confirming = 1;
    ex_emptying = 1;
    ex_confirm_len = 0;
    ex_confirm_buf[0] = '\0';
    char msg[64];
    const char *base = tr("Taper OUI pour vider (");
    int o = 0;
    for (int i = 0; base[i] && o < 48; i++) msg[o++] = base[i];
    char num[8]; int ni = 0;
    if (cnt == 0) num[ni++] = '0';
    else { int t = cnt; char tmp[8]; int ti = 0; while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; } while (ti > 0) num[ni++] = tmp[--ti]; }
    num[ni] = '\0';
    for (int i = 0; num[i] && o < 56; i++) msg[o++] = num[i];
    const char *suf = tr("_elements");
    for (int i = 0; suf[i] && o < 62; i++) msg[o++] = suf[i];
    msg[o] = '\0';
    ex_status_set(msg);
    serial_write("trash: empty prompt\n");
    klog("wm: explorer empty confirm");
}

int explorer_ctx_menu_open(void)
{
    ex_inst_enter(0);
    return ex_ctx && !ex_addr_ctx && !ex_props && !ex_dlg;
}

static int explorer_key_body(int ch)
{
    if (ex_ctx) {
        int rows = ex_ctx_idx < 0 ? 6 : ex_ctx_count();
        int sub_n = ex_ctx_view ? 7 : (ex_ctx_send ? 3 : 0);
        if (ex_ctx_idx < 0 && ex_ctx_new) sub_n = 2;
        if (ex_ctx_idx < 0 && ex_ctx_sort) sub_n = 4;
        int sub_open = sub_n > 0;
        if (ch == 27) {
            if (sub_open) {
                ex_ctx_view = 0; ex_ctx_send = 0; ex_ctx_new = 0; ex_ctx_sort = 0;
                ex_ctx_sub_sel = -1; ex_ctx_kbd = 1;
                serial_write("wm: explorer context key up menu\n");
            } else {
                ex_ctx = 0; ex_ctx_view = 0; ex_ctx_new = 0; ex_ctx_send = 0; ex_ctx_sort = 0;
                ex_ctx_kbd = 0; ex_ctx_sel = -1; ex_ctx_sub_sel = -1;
                serial_write("wm: explorer context menu closed\n");
            }
            return 1;
        }
        if (ch == 0x1E || ch == 0x1F) {
            ex_ctx_kbd = 1;
            if (sub_open) {
                if (ex_ctx_sub_sel < 0) ex_ctx_sub_sel = 0;
                else ex_ctx_sub_sel = (ex_ctx_sub_sel + (ch == 0x1F ? 1 : sub_n - 1)) % sub_n;
                serial_write("wm: explorer context key sub ");
                serial_write_dec((uint64_t)ex_ctx_sub_sel);
                serial_write(" ");
                const char *sl = ex_ctx_view ? ex_ctx_view_label(ex_ctx_sub_sel)
                              : (ex_ctx_send ? ex_ctx_send_label(ex_ctx_sub_sel)
                              : (ex_ctx_sort ? ex_ctx_sort_label(ex_ctx_sub_sel)
                              : (ex_ctx_sub_sel == 0 ? tr("exp_ctx_folder_sub") : tr("exp_ctx_new_text_sub"))));
                serial_write(sl);
                serial_write("\n");
            } else {
                if (ex_ctx_sel < 0) ex_ctx_sel = (ch == 0x1F) ? 0 : rows - 1;
                else ex_ctx_sel = (ex_ctx_sel + (ch == 0x1F ? 1 : rows - 1)) % rows;
                serial_write("wm: explorer context key row ");
                serial_write_dec((uint64_t)ex_ctx_sel);
                serial_write(" ");
                serial_write(ex_ctx_idx < 0 ? ex_ctx_root_label(ex_ctx_sel) : ex_ctx_file_label(ex_ctx_sel));
                serial_write("\n");
            }
            return 1;
        }
        if (ch == 0x1D) {
            ex_ctx_kbd = 1;
            if (!sub_open) {
                int row = ex_ctx_sel < 0 ? 0 : ex_ctx_sel;
                if (ex_ctx_idx < 0) {
                    if (row == 0) { ex_ctx_new = 1; ex_ctx_view = 0; ex_ctx_sort = 0; serial_write("wm: explorer context key submenu new "); serial_write(tr("exp_ctx_new")); serial_write("\n"); }
                    else if (row == 3) { ex_ctx_sort = 1; ex_ctx_new = 0; ex_ctx_view = 0; serial_write("wm: explorer context key submenu sort "); serial_write(tr("Trier par")); serial_write("\n"); }
                    else if (row == 4) { ex_ctx_view = 1; ex_ctx_new = 0; ex_ctx_sort = 0; serial_write("wm: explorer context key submenu view "); serial_write(tr("exp_ctx_view")); serial_write("\n"); }
                } else {
                    if (row == 15) { ex_ctx_view = 1; ex_ctx_send = 0; serial_write("wm: explorer context key submenu view "); serial_write(tr("exp_ctx_view")); serial_write("\n"); }
                    else if (row == 11) { ex_ctx_send = 1; ex_ctx_view = 0; serial_write("wm: explorer context key submenu send "); serial_write(tr("exp_ctx_send_to")); serial_write("\n"); }
                }
                if (ex_ctx_view || ex_ctx_send || ex_ctx_new || ex_ctx_sort) ex_ctx_sub_sel = 0;
            }
            return 1;
        }
        if (ch == 0x1C) {
            if (sub_open) {
                ex_ctx_view = 0; ex_ctx_send = 0; ex_ctx_new = 0; ex_ctx_sort = 0; ex_ctx_sub_sel = -1;
                ex_ctx_kbd = 1;
                serial_write("wm: explorer context key up menu\n");
            }
            return 1;
        }
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            ex_ctx_kbd = 1;
            if (sub_open) {
                int si = ex_ctx_sub_sel < 0 ? 0 : ex_ctx_sub_sel;
                if (ex_ctx_idx < 0 && ex_ctx_new) {
                    ex_ctx = 0; ex_ctx_new = 0; ex_ctx_kbd = 0;
                    ex_inline_create(si == 0);
                    serial_write(si == 0 ? "wm: explorer context key activate new folder\n"
                                         : "wm: explorer context key activate new text file\n");
                } else if (ex_ctx_idx < 0 && ex_ctx_sort) {
                    int cols[4] = { 0, 1, 3, 2 };
                    const char *snm[4] = { "name", "date", "size", "type" };
                    ex_ctx = 0; ex_ctx_sort = 0; ex_ctx_kbd = 0;
                    ex_sort_by(cols[si]);
                    serial_write("wm: explorer context key activate sort ");
                    serial_write(snm[si]); serial_write("\n");
                } else if (ex_ctx_view) {
                    ex_ctx = 0; ex_ctx_view = 0; ex_ctx_kbd = 0;
                    if (si == 0) { ex_details_set(!ex_preview_on); serial_write("wm: explorer context key activate view details\n"); }
                    else if (si >= 1 && si <= 3) { ex_set_view(si - 1); serial_write("wm: explorer context key activate view\n"); }
                    else if (si == 4) { ex_toggle_show_ext(); serial_write("wm: explorer context key activate view ext\n"); }
                    else if (si == 5) { ex_toggle_show_hidden(); serial_write("wm: explorer context key activate view hidden\n"); }
                    else if (si == 6) { ex_set_view(3); serial_write("wm: explorer context key activate view\n"); }
                } else if (ex_ctx_send) {
                    const char *tg[3] = { "Bureau", "docs", "src" };
                    const char *lb[3] = { tr("exp_ctx_send_desktop"), tr("exp_ctx_send_documents"), tr("exp_ctx_send_pictures") };
                    ex_ctx = 0; ex_ctx_send = 0; ex_ctx_kbd = 0;
                    if (si >= 0 && si < 3) {
                        ex_send_selected(tg[si], lb[si]);
                        serial_write("wm: explorer context key activate send ");
                        serial_write(lb[si]); serial_write("\n");
                    }
                }
                return 1;
            }
            int row = ex_ctx_sel < 0 ? 0 : ex_ctx_sel;
            if (ex_ctx_idx < 0) {
                if (row == 0) {
                    ex_ctx_new = 1; ex_ctx_view = 0; ex_ctx_sort = 0; ex_ctx_sub_sel = 0;
                    serial_write("wm: explorer context key submenu new "); serial_write(tr("exp_ctx_new")); serial_write("\n");
                } else if (row == 1) {
                    if (fileclip_count() <= 0) { serial_write("wm: explorer context key paste disabled\n"); return 1; }
                    ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0; ex_ctx_kbd = 0;
                    ex_paste(); serial_write("wm: explorer context key activate paste\n");
                } else if (row == 2) {
                    ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0; ex_ctx_kbd = 0;
                    ex_scan(); ex_status_set(tr("actualise"));
                    serial_write("wm: explorer context key activate refresh\n");
                } else if (row == 3) {
                    ex_ctx_sort = 1; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sub_sel = 0;
                    serial_write("wm: explorer context key submenu sort "); serial_write(tr("Trier par")); serial_write("\n");
                } else if (row == 4) {
                    ex_ctx_view = 1; ex_ctx_new = 0; ex_ctx_sort = 0; ex_ctx_sub_sel = 0;
                    serial_write("wm: explorer context key submenu view "); serial_write(tr("exp_ctx_view")); serial_write("\n");
                } else {
                    ex_ctx = 0; ex_ctx_new = 0; ex_ctx_view = 0; ex_ctx_sort = 0; ex_ctx_kbd = 0;
                    ex_props_open(-1);
                    serial_write("wm: explorer context key activate properties\n");
                }
                return 1;
            }
            int idx = ex_ctx_idx;
            ex_sel = idx;
            if (row == 15) { ex_ctx_view = 1; ex_ctx_send = 0; ex_ctx_sub_sel = 0; serial_write("wm: explorer context key submenu view\n"); return 1; }
            if (row == 11) { ex_ctx_send = 1; ex_ctx_view = 0; ex_ctx_sub_sel = 0; serial_write("wm: explorer context key submenu send\n"); return 1; }
            if (row == 8 && fileclip_count() <= 0) { serial_write("wm: explorer context key paste disabled\n"); return 1; }
            ex_ctx = 0; ex_ctx_view = 0; ex_ctx_send = 0; ex_ctx_new = 0; ex_ctx_sort = 0; ex_ctx_kbd = 0;
            if (row == 0) { ex_enter(idx); serial_write("wm: explorer context key activate open\n"); }
            else if (row == 1) { ex_open_with(idx); serial_write("wm: explorer context key activate open with\n"); }
            else if (row == 2) { ex_copy_selected(0); serial_write("wm: explorer context key activate copy\n"); }
            else if (row == 3) { ex_copy_selected(1); serial_write("wm: explorer context key activate cut\n"); }
            else if (row == 4) { ex_copy_path_idx(idx); serial_write("wm: explorer context key activate copy path\n"); }
            else if (row == 5) { ex_rename(); serial_write("wm: explorer context key activate rename\n"); }
            else if (row == 6) { ex_delete(); serial_write("wm: explorer context key activate delete\n"); }
            else if (row == 7) { ex_props_open(idx); serial_write("wm: explorer context key activate properties\n"); }
            else if (row == 8) { ex_paste(); serial_write("wm: explorer context key activate paste\n"); }
            else if (row == 9) { ex_new_folder(); serial_write("wm: explorer context key activate new folder\n"); }
            else if (row == 10) { ex_new_text_file(); serial_write("wm: explorer context key activate new text file\n"); }
            else if (row == 12) { desktop_taskbar_pin(desktop_program_winid("explorer"), 1); serial_write("wm: explorer context key activate pin\n"); }
            else if (row == 13) { ex_quick_pin_idx(idx); serial_write("wm: explorer context key activate quick pin\n"); }
            else if (row == 14) { ex_scan(); ex_status_set(tr("actualise")); serial_write("wm: explorer context key activate refresh\n"); }
            else if (row == 16 || row == 17) {
                if (idx >= 0 && idx < ex_count && ex_rows[idx].dir) {
                    desktop_open_terminal_at(ex_rows[idx].full);
                    serial_write("wm: explorer context key activate terminal\n");
                }
            }
            return 1;
        }
        return 1;
    }
    if (ex_zip_dlg) {
        if (ch == 'r' || ch == 'R') { ex_zip_choice(0); return 1; }
        if (ch == 'c' || ch == 'C') { ex_zip_choice(1); return 1; }
        if (ch == 27 || ch == 'n' || ch == 'N') { ex_zip_choice(2); return 1; }
        return 1;
    }
    if (ch == 12 && !ex_dlg && !ex_props && !ex_search_edit && !ex_inline &&
        !ex_confirming) { /* Ctrl+L: focus address bar, path selected */
        ex_address_begin();
        serial_write("wm: explorer address ctrl-l ");
        serial_write(ex_addr);
        serial_write("\n");
        klog("wm: explorer address edit ctrl-l");
        return 1;
    }
    if (ch == 26) { /* Ctrl+Z */
        ex_undo();
        return 1;
    }
    if (ch == 3) { /* Ctrl+C copy selected file */
        ex_copy_selected(0);
        klog("wm: explorer ctrl-c copy");
        return 1;
    }
    if (ch == 24) { /* Ctrl+X cut selected files */
        ex_copy_selected(1);
        klog("wm: explorer ctrl-x cut");
        return 1;
    }
    if (ch == 22) { /* Ctrl+V paste */
        ex_paste();
        klog("wm: explorer ctrl-v paste");
        return 1;
    }
    if (ch == 20) { /* Ctrl+T new tab on the same folder */
        ex_tab_new_same();
        return 1;
    }
    if (ch == 23) { /* Ctrl+W close tab */
        ex_tab_close_active();
        return 1;
    }
    if (ch == 1 && !ex_addr_edit && !ex_search_edit && !ex_dlg && !ex_props) { /* Ctrl+A select all */
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = (i < ex_count) ? 1 : 0;
        if (ex_count > 0) { ex_sel = 0; ex_sel_anchor = 0; ex_list_focus = 1; ex_tree_focus = -1; }
        else { ex_sel = -1; ex_sel_anchor = -1; }
        klog("wm: explorer select all");
        return 1;
    }
    if (ex_props) {
        if (ch == 27 || ch == '\n' || ch == ' ' || ch == '\r') {
            ex_props = 0;
            serial_write("wm: explorer properties closed\n");
        }
        return 1;
    }
    if (ex_inline) {
        if (ch == 27) {
            ex_inline = 0;
            ex_status_set(tr("annule"));
            klog("wm: explorer inline cancelled");
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            ex_inline_commit();
            return 1;
        }
        if (ch == '\b') {
            if (ex_inline_fresh) {
                ex_inline_len = 0;
                ex_inline_buf[0] = '\0';
                ex_inline_fresh = 0;
            } else if (ex_inline_len > 0) {
                ex_inline_len--;
                ex_inline_buf[ex_inline_len] = '\0';
            }
            return 1;
        }
        if (ch >= 32 && ch < 127 && ex_inline_len < (int)sizeof ex_inline_buf - 1) {
            if (ex_inline_fresh) {
                ex_inline_len = 0;
                ex_inline_buf[0] = '\0';
                ex_inline_fresh = 0;
            }
            ex_inline_buf[ex_inline_len++] = (char)ch;
            ex_inline_buf[ex_inline_len] = '\0';
        }
        return 1;
    }
    if (ex_drag_armed || ex_dragging) {
        if (ch == 27) {
            ex_drag_armed = 0;
            ex_dragging = 0;
            ex_drag_src[0] = '\0';
            ex_status_set(tr("deplacement_annule"));
            klog("wm: explorer drag cancelled by esc");
            return 1;
        }
    }
    if (ex_addr_edit && !ex_dlg) {
        if (ch == 27) {
            ex_addr_edit = 0;
            ex_status_set(tr("ready"));
            klog("wm: explorer address cancelled");
            return 1;
        }
        if (ch == '\n') {
            ex_address_commit();
            return 1;
        }
        if (ch == '\b') {
            if (ex_addr_fresh) {
                ex_addr_len = 0;
                ex_addr[0] = '\0';
                ex_addr_fresh = 0;
            } else if (ex_addr_len > 0) {
                ex_addr_len--;
                ex_addr[ex_addr_len] = '\0';
            }
            return 1;
        }
        if (ch >= 32 && ch < 127 && ex_addr_len < (int)sizeof ex_addr - 1) {
            if (ex_addr_fresh) {
                ex_addr_len = 0;
                ex_addr[0] = '\0';
                ex_addr_fresh = 0;
            }
            ex_addr[ex_addr_len++] = (char)ch;
            ex_addr[ex_addr_len] = '\0';
        }
        return 1;
    }

    if (ex_search_edit) {
        if (ch == 27) {
            ex_search_edit = 0;
            ex_filters_reset();
            ex_scan();
            ex_status_set(tr("ready"));
            klog("wm: explorer search cancelled");
            return 1;
        }
        if (ch == '\n') {
            ex_search_edit = 0;
            if (ex_filter_len > 0) {
                ex_search_active = 1;
                ex_scan();
                klog("wm: explorer search launched");
            } else {
                ex_filters_reset();
                ex_scan();
                ex_status_set(tr("ready"));
            }
            return 1;
        }
        if (ch == '\b') {
            if (ex_filter_len > 0) {
                ex_filter_len--; ex_filter[ex_filter_len] = '\0';
            }
            if (ex_filter_len <= 0) {
                ex_filters_reset();
                ex_scan();
                ex_status_set(tr("ready"));
                klog("wm: explorer search cleared");
            } else {
                ex_scan();
            }
            return 1;
        }
        if (ch >= 32 && ch < 127 && ex_filter_len < 63) {
            if (ex_filter_len == 0) {
                ex_copy(ex_search_root, (int)sizeof ex_search_root, ex_path);
                ex_ftype = 0;
            }
            ex_filter[ex_filter_len++] = (char)ch; ex_filter[ex_filter_len]='\0';
            ex_search_active = 1;
            ex_scan();
            return 1;
        }
        return 1;
    }

    if (ex_confirming) {
        if (ch == 27 || ch == 'n' || ch == 'N') {
            ex_confirming = 0;
            ex_emptying = 0;
            ex_permanent = 0;
            ex_status_set(tr("annule"));
            klog("wm: explorer delete cancelled");
            return 1;
        }
        if (ch == '\n' || ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y') {
            ex_confirming = 0;
            if (ex_emptying) {
                ex_emptying = 0;
                ex_empty_trash();
                klog("wm: explorer empty confirmed");
            } else if (ex_permanent) {
                ex_permanent = 0;
                ex_delete_permanent_now();
                klog("wm: explorer permanent delete confirmed");
            } else {
                ex_delete_now();
                klog("wm: explorer delete confirmed");
            }
            return 1;
        }
        if (ch == '\b') {
            if (ex_confirm_len > 0) ex_confirm_len--;
            ex_confirm_buf[ex_confirm_len] = '\0';
            return 1;
        }
        if (ch >= 32 && ch < 127 && ex_confirm_len < (int)sizeof ex_confirm_buf - 1) {
            ex_confirm_buf[ex_confirm_len++] = (char)ch;
            ex_confirm_buf[ex_confirm_len] = '\0';
        }
        return 1;
    }

    /* Espace : coche/decoche l'element courant sans vider la selection, pour
     * la selection multiple au clavier (Ctrl+fleches puis Espace). */
    if (ch == ' ' && ex_list_focus && ex_tree_focus < 0 && ex_count > 0 &&
        !ex_addr_edit && !ex_search_edit && !ex_inline && !ex_dlg && !ex_props) {
        int idx = ex_sel;
        if (idx < 0 || idx >= ex_count) {
            for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { idx = i; break; }
        }
        if (idx >= 0 && idx < ex_count) {
            ex_selected[idx] = !ex_selected[idx];
            ex_sel = idx;
            if (ex_selected[idx]) ex_sel_anchor = idx;
            klog("wm: explorer select toggle %s %s", ex_rows[idx].name,
                 ex_selected[idx] ? "on" : "off");
            serial_write("explorer: select toggle ");
            serial_write(ex_rows[idx].name);
            serial_write(ex_selected[idx] ? " on\n" : " off\n");
            return 1;
        }
        return 0;
    }

    /* Echap dans une vue de resultats annule la recherche et revient au dossier. */
    if (ch == 27 && !ex_addr_edit && !ex_search_edit && !ex_confirming && !ex_dlg &&
        ex_search_active) {
        ex_filters_reset();
        ex_scan();
        ex_status_set(tr("ready"));
        serial_write("wm: explorer search cancelled\n");
        klog("wm: explorer search cancelled");
        return 1;
    }

    /* Esc goes up to parent folder. */
    if (ch == 27 && !ex_addr_edit && !ex_search_edit && !ex_confirming && !ex_dlg) {
        ex_go_parent_do();
        serial_write("explorer: up\n");
        return 1;
    }

    /* Trash shortcuts, only while browsing the bin. */
    if (strcmp(ex_path, tr("recycle_bin")) == 0 && !ex_confirming && !ex_addr_edit) {
        if (ch == 'r' || ch == 'R') {
            ex_restore_selected_do();
            return 1;
        }
        if (ch == 'a' || ch == 'A') {
            ex_restore_all_do();
            return 1;
        }
        if (ch == 'e' || ch == 'E') {
            ex_empty_prompt_do();
            return 1;
        }
    }

    if (!ex_dlg)
        return 0;

    if (ch == 27) {
        ex_dlg = 0;
        klog("wm: explorer dialog cancelled");
        return 1;
    }
    if (ch == '\n') {
        ex_dialog_commit();
        return 1;
    }
    if (ch == '\b') {
        if (ex_input_fresh) {
            ex_input_len = 0;
            ex_input[0] = '\0';
            ex_input_fresh = 0;
        } else if (ex_input_len > 0) {
            ex_input_len--;
            ex_input[ex_input_len] = '\0';
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && ex_input_len < (int)sizeof ex_input - 1) {
        if (ex_input_fresh) {
            ex_input_len = 0;
            ex_input[0] = '\0';
            ex_input_fresh = 0;
        }
        ex_input[ex_input_len++] = (char)ch;
        ex_input[ex_input_len] = '\0';
    }
    return 1;
}


static int ex_ctx_count(void)
{
    if (ex_ctx_idx >= 0 && ex_ctx_idx < ex_count && ex_rows[ex_ctx_idx].dir)
        return 18;
    return 16;
}

static void ex_tree_open_side(const struct ex_side_row *sr)
{
    if (!sr || sr->path[0] == '\0') return;
    ex_filters_reset(); ex_search_edit = 0;
    ex_copy(ex_path, (int)sizeof ex_path, sr->path);
    ex_hist_push(ex_path);
    ex_path_save();
    ex_sel = -1;
    ex_page = 0;
    ex_list_focus = 0;
    ex_scan();
    ex_status_set(tr("ready"));
    klog("wm: explorer tab %s", ex_tab_name());
    serial_write("wm: explorer tab ");
    serial_write(ex_tab_name());
    serial_write("\n");
    serial_write("wm: explorer address ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
    serial_write("wm: explorer rows ");
    serial_write_dec((uint64_t)ex_count);
    serial_write("\n");
    serial_write("explorer: tree open ");
    serial_write(sr->label);
    serial_write(" path=");
    serial_write(sr->full);
    serial_write("\n");
}

static int ex_tree_key_body(int ch)
{
    struct ex_side_row rows[EX_SIDE_MAX];
    int n = ex_build_side_rows(rows, EX_SIDE_MAX);
    if (n <= 0) return 0;
    if (ch != '\n' && ch != 'A' && ch != 'B' && ch != 'C' && ch != 'D')
        return 0;
    if (ex_tree_focus < 0 || ex_tree_focus >= n) {
        if (ch == '\n') return 0;
        int pick = -1;
        for (int i = 0; i < n; i++)
            if (rows[i].depth == 0 && strcmp(rows[i].path, ex_path) == 0) { pick = i; break; }
        if (pick < 0) {
            for (int i = 0; i < n; i++)
                if (rows[i].depth == 0 && rows[i].navidx == 2) { pick = i; break; }
        }
        if (pick < 0) pick = 0;
        ex_tree_focus = pick;
        ex_list_focus = 0;
        serial_write("explorer: tree focus ");
        serial_write(rows[pick].label);
        serial_write("\n");
    }
    if (ex_tree_focus >= n) ex_tree_focus = n - 1;
    struct ex_side_row *r = &rows[ex_tree_focus];
    if (ch == 'A') {
        if (ex_tree_focus > 0) ex_tree_focus--;
        serial_write("explorer: tree focus ");
        serial_write(rows[ex_tree_focus].label);
        serial_write("\n");
        return 1;
    }
    if (ch == 'B') {
        if (ex_tree_focus < n - 1) ex_tree_focus++;
        serial_write("explorer: tree focus ");
        serial_write(rows[ex_tree_focus].label);
        serial_write("\n");
        return 1;
    }
    if (ch == 'C') {
        if (r->depth == 0 && r->treeidx >= 0) {
            int ti = r->treeidx;
            if (!ex_tree_open[ti]) {
                ex_tree_open[ti] = 1;
                ex_tree_scan(ti);
                ex_scan();
                klog("wm: explorer tree expand %s", r->label);
                serial_write("explorer: nav tree expand ");
                serial_write(r->label);
                serial_write("\n");
                serial_write("explorer: tree key expand ");
                serial_write(r->label);
                serial_write("\n");
            } else {
                n = ex_build_side_rows(rows, EX_SIDE_MAX);
                if (ex_tree_focus + 1 < n && rows[ex_tree_focus + 1].depth > 0) {
                    ex_tree_focus++;
                    serial_write("explorer: tree focus ");
                    serial_write(rows[ex_tree_focus].label);
                    serial_write("\n");
                }
            }
        }
        return 1;
    }
    if (ch == 'D') {
        if (r->depth > 0) {
            for (int i = ex_tree_focus - 1; i >= 0; i--) {
                if (rows[i].treeidx == r->treeidx && rows[i].depth == 0) {
                    ex_tree_focus = i;
                    serial_write("explorer: tree focus ");
                    serial_write(rows[i].label);
                    serial_write("\n");
                    break;
                }
            }
        } else if (r->treeidx >= 0 && ex_tree_open[r->treeidx]) {
            ex_tree_open[r->treeidx] = 0;
            ex_scan();
            klog("wm: explorer tree collapse %s", r->label);
            serial_write("explorer: nav tree collapse ");
            serial_write(r->label);
            serial_write("\n");
            serial_write("explorer: tree key collapse ");
            serial_write(r->label);
            serial_write("\n");
        }
        return 1;
    }
    if (ch == '\n') {
        if (r->path[0] != '\0')
            ex_tree_open_side(r);
        return 1;
    }
    return 0;
}

static int ex_list_key_body(int ch)
{
    if (ex_count <= 0) return 0;
    int cur = ex_sel;
    if (cur < 0 || cur >= ex_count) {
        cur = -1;
        for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { cur = i; break; }
    }
    int next;
    if (cur < 0) next = (ch == 'B') ? 0 : ex_count - 1;
    else next = cur + (ch == 'B' ? 1 : -1);
    if (next < 0) next = 0;
    if (next >= ex_count) next = ex_count - 1;
    if (next == cur && cur >= 0) {
        serial_write("wm: explorer list nav ");
        serial_write(ch == 'A' ? "up " : "down ");
        serial_write(ex_rows[next].name);
        serial_write("\n");
        return 1;
    }
    int ext = keyboard_shift_down();
    int focus_only = keyboard_ctrl_down() && !ext;
    if (focus_only) {
        /* Ctrl+fleche : deplace le focus sans changer la selection. */
        int anchor = ex_sel_anchor;
        ex_sel = next;
        if (ex_sel < ex_page) ex_page = ex_sel;
        if (anchor < 0 || anchor >= ex_count) anchor = next;
        ex_sel_anchor = anchor;
    } else if (ext) {
        int anchor = (ex_sel_anchor >= 0 && ex_sel_anchor < ex_count) ? ex_sel_anchor : cur;
        if (anchor < 0 || anchor >= ex_count) anchor = next;
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
        int a = anchor, b = next;
        if (a > b) { int t = a; a = b; b = t; }
        for (int i = a; i <= b && i < EX_MAX; i++) ex_selected[i] = 1;
        ex_sel_anchor = anchor;
    } else {
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
        ex_selected[next] = 1;
        ex_sel_anchor = next;
    }
    ex_sel = next;
    if (ex_sel < ex_page) ex_page = ex_sel;
    serial_write("wm: explorer list nav ");
    serial_write(ch == 'A' ? "up " : "down ");
    serial_write(ex_rows[next].name);
    if (ext) serial_write(" extend");
    else if (focus_only) serial_write(" focus");
    serial_write("\n");
    klog("wm: explorer select %s", ex_rows[next].name);
    return 1;
}

int explorer_tree_key_inst(int inst, int ch)
{
    ex_inst_enter(inst);
    int r = 0;
    if (!explorer_typing_inst(inst) && ex_list_focus && ex_tree_focus < 0) {
        if (ch == 'A' || ch == 'B') {
            r = ex_list_key_body(ch);
        } else if (ch == '\n') {
            int idx = ex_sel;
            if (idx < 0 || idx >= ex_count) {
                idx = -1;
                for (int i = 0; i < ex_count; i++) if (ex_selected[i]) { idx = i; break; }
            }
            if (idx >= 0 && idx < ex_count) {
                serial_write("wm: explorer open selected ");
                serial_write(ex_rows[idx].name);
                serial_write("\n");
                ex_enter(idx);
                r = 1;
            }
        }
    }
    if (!r) r = ex_tree_key_body(ch);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
    return r;
}

static void ex_open_at_do(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return;
    ex_filters_reset(); ex_search_edit = 0;
    ex_copy(ex_path, (int)sizeof ex_path, path);
    if (strcmp(path, "docs") == 0 && ex_cur_inst == 0) {
        ex_path_restore();
        ex_saved_tabs_apply(0);
    } else if (strcmp(path, "docs") == 0 && ex_cur_inst == 1) {
        if (!ex_saved_tabs_apply(1))
            ex_path_save();
    } else {
        ex_path_save();
    }
    ex_hist_push(ex_path);
    ex_sel = -1;
    ex_page = 0;
    ex_list_focus = 0;
    ex_tree_focus = -1;
    ex_dlg = 0;
    ex_inline = 0;
    ex_status_set(tr("ready"));
    klog("wm: explorer tab %s", ex_tab_name());
}

void explorer_reset_instance(int inst)
{
    if (inst < 0 || inst > 1) return;
    if (ex_st_valid[ex_cur_inst]) ex_state_capture(&ex_st[ex_cur_inst]);
    ex_live[inst] = 0;
    ex_cur_inst = inst;
    ex_state_default();
    ex_st_valid[inst] = 1;
    ex_close_req[inst] = 0;
    ex_save_current();
}

void explorer_session_save(void)
{
    int inst = ex_cur_inst;
    if (!ex_live[inst]) {
        if (ex_live[0]) inst = 0;
        else if (ex_live[1]) inst = 1;
        else return;
        ex_inst_enter(inst);
    }
    ex_path_save();
}

void explorer_open_path(const char *full)
{
    if (full != NULL && full[0] != '\0')
        ex_open_file(full);
}

void explorer_open_at_inst(int inst, const char *path)
{
    ex_inst_enter(inst);
    if (inst < 0 || inst > 1) inst = 0;
    ex_live[inst] = 1;
    ex_open_at_do(path);
    if (inst > 0) {
        ex_scan();
        ex_save_current();
        serial_write("wm: explorer inst ");
        serial_write_dec((uint64_t)(inst + 1));
        serial_write(" opened path=");
        serial_write(ex_path[0] ? ex_path : "C:\\");
        serial_write(" rows=");
        serial_write_dec((uint64_t)ex_count);
        serial_write("\n");
        ex_log_inst_state(inst);
    }
}

void explorer_open_at(const char *path)
{
    explorer_open_at_inst(0, path);
}

int explorer_take_close(int inst)
{
    if (inst < 0 || inst > 1) inst = 0;
    int r = ex_close_req[inst];
    ex_close_req[inst] = 0;
    return r;
}

static int explorer_right_click_body(int x, int y, int w, int h, int mx, int my)
{
    int cy = y + EX_CMD_H;
    if (ex_zip_dlg)
        return 1;
    if (my < cy)
        return 1;
    /* Address bar: right-click opens its own menu (copy, paste and go, refresh). */
    if (my >= cy + 8 && my < cy + 38 &&
        mx >= x + EX_SIDE_W + 82 && mx < x + w - 204) {
        ex_ctx = 0; ex_ctx_view = 0; ex_ctx_sort = 0; ex_ctx_new = 0; ex_ctx_send = 0; ex_ctx_idx = -1;
        ex_addr_ctx = 1;
        ex_addr_ctx_x = mx - x;
        ex_addr_ctx_y = my - y;
        if (ex_addr_ctx_x + 190 > w) ex_addr_ctx_x = w - 194;
        if (ex_addr_ctx_y + 74 > h) ex_addr_ctx_y = h - 78;
        if (ex_addr_ctx_x < 0) ex_addr_ctx_x = 0;
        if (ex_addr_ctx_y < 0) ex_addr_ctx_y = 0;
        serial_write("wm: explorer address context menu\n");
        return 1;
    }
    ex_addr_ctx = 0;
    /* Favorites: right-click removes. */
    if (mx < x + EX_SIDE_W) {
        ex_favs_ensure_loaded();
        int fav_header_y = ex_nav_end_y(cy, EX_NAV_N) + 12 + ex_quick_block() + 22 + (volume_count() > 5 ? 5 : volume_count()) * 26 + 8;
        int fav0 = fav_header_y + 20;
        for (int i = 0; i < ex_fav_n; i++) {
            int ry = fav0 + i * 26;
            if (my >= ry && my < ry + 24) {
                ex_fav_remove(i);
                return 1;
            }
        }
    }
    /* Rows / tiles. */
    int ly = cy + 40 + (ex_search_edit ? 78 : 0) + 22;
    int avail = (cy + (h - EX_CMD_H) - EX_STATUS) - ly;
    int list_cw = (w - EX_SIDE_W) - ex_preview_w(w);
    int cols = ex_grid_cols(list_cw);
    int vis = avail / EX_ROW_H;
    if (vis < 1) vis = 1;
    int rows_icon = avail / ex_cell_h();
    if (rows_icon < 1) rows_icon = 1;
    int idx = -1;
    if (ex_grid_mode()) {
        int cell_w = (list_cw - 16) / cols;
        int gch = ex_cell_h();
        if (mx >= x + EX_SIDE_W + 8 && mx < x + EX_SIDE_W + list_cw - 8 &&
            my >= ly && my < ly + rows_icon * gch) {
            int gc = (mx - (x + EX_SIDE_W + 8)) / cell_w;
            int gr = (my - ly) / gch;
            if (gc >= 0 && gc < cols && gr >= 0 && gr < rows_icon) {
                idx = (ex_page + gr) * cols + gc;
                if (idx >= ex_count) idx = -1;
            }
        }
    } else if (my >= ly && my < ly + vis * EX_ROW_H &&
               mx >= x + EX_SIDE_W + 8 && mx < x + EX_SIDE_W + list_cw - 18) {
        int row = (my - ly) / EX_ROW_H;
        idx = ex_page + row;
        if (idx < 0 || idx >= ex_count)
            idx = -1;
    }
    if (idx < 0) {
        /* Empty area: still open menu with no selection. */
        idx = -1;
    }
    /* Right-click on a row that is already part of a multi-selection keeps
     * that selection, so Copier/Couper in the context menu acts on all of it. */
    if (!(idx >= 0 && ex_selected[idx])) {
        for (int i = 0; i < EX_MAX; i++) ex_selected[i] = 0;
        if (idx >= 0) ex_selected[idx] = 1;
        ex_sel_anchor = idx;
    }
    ex_sel = idx;
    ex_ctx_idx = idx;
    ex_ctx_x = mx - x;
    ex_ctx_y = my - y;
    int ctx_h = idx < 0 ? (22 * 6 + 8) : (22 * 16 + 8);
    int ctx_n = (idx >= 0 && idx < ex_count && ex_rows[idx].dir) ? 18 : 16;
    if (idx >= 0) ctx_h = 22 * ctx_n + 8;
    if (ex_ctx_x + 160 > w) ex_ctx_x = w - 164;
    if (ex_ctx_y + ctx_h > h) ex_ctx_y = h - ctx_h - 4;
    if (ex_ctx_x < 0) ex_ctx_x = 0;
    if (ex_ctx_y < 0) ex_ctx_y = 0;
    ex_ctx = 1;
    ex_ctx_view = 0;
    ex_ctx_sort = 0;
    ex_ctx_new = 0;
    ex_ctx_send = 0;
    ex_ctx_sel = -1;
    ex_ctx_sub_sel = -1;
    ex_ctx_kbd = 0;
    serial_write("wm: explorer context menu");
    if (idx >= 0) {
        serial_write(" ");
        serial_write(ex_rows[idx].name);
    }
    if (idx >= 0 && idx < ex_count && !ex_rows[idx].dir) {
        char eb[16]; ex_ext_of(ex_rows[idx].full, eb, (int)sizeof eb);
        int da = explorer_assoc_effective(eb);
        if (da >= 0) {
            serial_write(" default=");
            serial_write(explorer_assoc_key(da));
        }
    }
    serial_write("\n");
    return 1;
}

/* Mouse wheel: positive delta scrolls up, three rows per notch. Works in
 * details and list views; in icons it moves by grid rows. */
static void explorer_wheel_body(int x, int y, int w, int h, int mx, int my, int delta)
{
    if (mx < x || mx >= x + w || my < y || my >= y + h)
        return;
    (void)h;
    (void)my;
    ex_scroll_by(-delta * 3);
}

/* --- public wrappers for desktop keyboard shortcuts --------------------- */
int explorer_active(void) { return 1; }

static void ex_go_parent_do(void)
{
    ex_filters_reset(); ex_search_edit = 0;
    char p[96]; ex_copy(p, (int)sizeof p, ex_path);
    int len = ex_len(p);
    while (len > 0 && p[len-1] == '/') len--;
    while (len > 0 && p[len-1] != '/') len--;
    if (len > 0) p[len-1] = '\0'; else p[0] = '\0';
    if (p[0] == '\0') ex_copy(ex_path, (int)sizeof ex_path, "");
    else ex_copy(ex_path, (int)sizeof ex_path, p);
    ex_hist_push(ex_path);
    ex_path_save();
    ex_sel = -1;
    ex_page = 0;
    ex_scan();
    serial_write("explorer: up ");
    serial_write(ex_path[0] ? ex_path : "C:\\");
    serial_write("\n");
    klog("wm: explorer parent\n");
}
static void ex_restore_selected_do(void) { ex_restore_selected(); klog("wm: explorer restore selected"); }
static void ex_restore_all_do(void) { ex_restore_all(); klog("wm: explorer restore all"); klog("wm: explorer restore selected"); }
static void ex_empty_prompt_do(void) { ex_empty_prompt(); }

void explorer_select_all_inst(int inst) {
    ex_inst_enter(inst);
    for (int i = 0; i < EX_MAX; i++) ex_selected[i] = (i < ex_count) ? 1 : 0;
    if (ex_count > 0) { ex_sel = 0; ex_sel_anchor = 0; }
    else { ex_sel = -1; ex_sel_anchor = -1; }
    klog("wm: explorer select all");
    ex_save_current();
}
void explorer_select_all(void) { explorer_select_all_inst(0); }

void explorer_copy_inst(int inst) { ex_inst_enter(inst); ex_copy_selected(0); ex_save_current(); }
void explorer_cut_inst(int inst) { ex_inst_enter(inst); ex_copy_selected(1); ex_save_current(); }
void explorer_paste_inst(int inst) { ex_inst_enter(inst); ex_paste(); ex_save_current(); }
void explorer_rename_selected_inst(int inst) { ex_inst_enter(inst); ex_rename(); ex_save_current(); }
void explorer_delete_selected_inst(int inst) { ex_inst_enter(inst); ex_delete_key(); ex_save_current(); }
void explorer_delete_permanent_selected_inst(int inst) { ex_inst_enter(inst); ex_delete_permanent_prompt(); ex_save_current(); }
void explorer_toggle_details_inst(int inst) {
    ex_inst_enter(inst);
    ex_details_set(!ex_preview_on);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
}
void explorer_new_folder_inst(int inst) { ex_inst_enter(inst); ex_new_folder(); ex_save_current(); }
void explorer_go_parent_inst(int inst) { ex_inst_enter(inst); ex_go_parent_do(); ex_save_current(); }
void explorer_refresh_inst(int inst) { ex_inst_enter(inst); ex_scan(); ex_save_current(); }
void explorer_restore_selected_inst(int inst) { ex_inst_enter(inst); ex_restore_selected_do(); ex_save_current(); }
void explorer_restore_all_inst(int inst) { ex_inst_enter(inst); ex_restore_all_do(); ex_save_current(); }
void explorer_empty_prompt_inst(int inst) { ex_inst_enter(inst); ex_empty_prompt_do(); ex_save_current(); }

void explorer_copy(void) { explorer_copy_inst(0); }
void explorer_cut(void) { explorer_cut_inst(0); }
void explorer_paste(void) { explorer_paste_inst(0); }
void explorer_rename_selected(void) { explorer_rename_selected_inst(0); }
void explorer_delete_selected(void) { explorer_delete_selected_inst(0); }
void explorer_new_folder(void) { explorer_new_folder_inst(0); }
void explorer_go_parent(void) { explorer_go_parent_inst(0); }
void explorer_refresh(void) { explorer_refresh_inst(0); }
void explorer_restore_selected(void) { explorer_restore_selected_inst(0); }
void explorer_restore_all(void) { explorer_restore_all_inst(0); }
void explorer_empty_prompt(void) { explorer_empty_prompt_inst(0); }

const char *explorer_current_path_inst(int inst) { ex_inst_enter(inst); ex_save_current(); return ex_path; }
const char *explorer_current_path(void) { return explorer_current_path_inst(0); }

void explorer_paste_result_inst(int inst, int ok, int cut, int cancelled)
{
    ex_inst_enter(inst);
    if (cancelled)
        ex_status_set(tr("annule"));
    else if (ok)
        ex_status_set(cut ? tr("deplace") : tr("copie"));
    else
        ex_status_set(tr("Operation impossible"));
    ex_scan();
    ex_save_current();
}
void explorer_paste_result(int ok, int cut, int cancelled)
{
    explorer_paste_result_inst(0, ok, cut, cancelled);
}

/* Instance-aware entry points called by the window manager. */
void explorer_draw_inst(int inst, int x, int y, int w, int h)
{
    ex_inst_enter(inst);
    explorer_draw_body(x, y, w, h);
    ex_save_current();
}
void explorer_draw(int x, int y, int w, int h) { explorer_draw_inst(0, x, y, w, h); }

int explorer_click_inst(int inst, int x, int y, int w, int h, int mx, int my)
{
    ex_inst_enter(inst);
    int r = explorer_click_body(x, y, w, h, mx, my);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
    return r;
}
int explorer_click(int x, int y, int w, int h, int mx, int my)
{
    return explorer_click_inst(0, x, y, w, h, mx, my);
}

int explorer_right_click_inst(int inst, int x, int y, int w, int h, int mx, int my)
{
    ex_inst_enter(inst);
    int r = explorer_right_click_body(x, y, w, h, mx, my);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
    return r;
}
int explorer_right_click(int x, int y, int w, int h, int mx, int my)
{
    return explorer_right_click_inst(0, x, y, w, h, mx, my);
}

void explorer_wheel_inst(int inst, int x, int y, int w, int h, int mx, int my, int delta)
{
    ex_inst_enter(inst);
    explorer_wheel_body(x, y, w, h, mx, my, delta);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
}
void explorer_wheel(int x, int y, int w, int h, int mx, int my, int delta)
{
    explorer_wheel_inst(0, x, y, w, h, mx, my, delta);
}

int explorer_typing_inst(int inst)
{
    ex_inst_enter(inst);
    int r = explorer_typing_body();
    ex_save_current();
    return r;
}
int explorer_typing(void) { return explorer_typing_inst(0); }

int explorer_key_inst(int inst, int ch)
{
    ex_inst_enter(inst);
    int r = explorer_key_body(ch);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
    return r;
}
int explorer_key(int ch) { return explorer_key_inst(0, ch); }

int explorer_middle_click_inst(int inst, int x, int y, int w, int h, int mx, int my)
{
    ex_inst_enter(inst);
    int r = explorer_middle_click_body(x, y, w, h, mx, my);
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
    return r;
}

void explorer_tabs_tick_inst(int inst, int x, int y, int w, int h)
{
    (void)y; (void)w; (void)h;
    ex_inst_enter(inst);
    if (ex_tab_drag_from < 0) return;
    if (ex_tab_drag_from >= ex_tab_count) {
        ex_tab_drag_from = -1; ex_tab_drag_active = 0; ex_tab_drag_target = -1;
        return;
    }
    if (!mouse_left()) {
        int from = ex_tab_drag_from;
        int was = ex_tab_drag_active;
        int to = ex_tab_drag_target;
        ex_tab_drag_from = -1; ex_tab_drag_active = 0; ex_tab_drag_target = -1;
        if (was && to >= 0 && to < ex_tab_count && to != from)
            ex_tab_reorder(from, to);
        if (inst > 0) ex_log_inst_state(inst);
        else ex_save_current();
        return;
    }
    int mx = mouse_x();
    if (!ex_tab_drag_active) {
        int d = mx - ex_tab_drag_x0;
        if (d < 0) d = -d;
        if (d > 6) ex_tab_drag_active = 1;
    }
    if (ex_tab_drag_active) {
        int rel = mx - (x + 4);
        int idx = rel / 124;
        if (idx < 0) idx = 0;
        if (idx >= ex_tab_count) idx = ex_tab_count - 1;
        ex_tab_drag_target = idx;
    }
}

void explorer_reopen_tab_inst(int inst)
{
    ex_inst_enter(inst);
    ex_tab_reopen_last();
    if (inst > 0) ex_log_inst_state(inst);
    else ex_save_current();
}

void explorer_show_properties_selected(void) { explorer_show_properties_selected_inst(0); }
