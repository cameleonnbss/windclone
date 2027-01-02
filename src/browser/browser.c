/* WindClone — /bin/browser: a small, honest web browser for the text surface.
 *
 * This is not a DOM engine and does not claim to be one. It reads the HTML the
 * kernel fetched, walks the tags, keeps a small CSS rule table, and lays the
 * result out into the 62-column program-window surface. Headings, paragraphs,
 * lists, links, quotes, preformatted text, simple tables, entities and a few
 * CSS properties are real; scripts, images and a full CSS cascade are not.
 *
 * The network half is the kernel's: SYS_FETCH queues one request through the
 * same HTTP/TLS client the shell uses, and the browser yields while SYS_NET_BUSY
 * is 1 so the idle loop can pump SLIRP. The kernel can only reach 10.0.2.2 on
 * ports 8080/8443; another host is refused by name rather than silently fetched
 * from the wrong place.
 *
 * Keys: Ctrl+L edits the address; Enter navigates; Tab switches page/address;
 * Left/Right are Back/Forward in page mode; Up/Down scroll; R reloads; 1..9
 * opens a numbered link; Ctrl+T/Ctrl+W open and close tabs; Ctrl+Tab cycles.
 * The tab band, [<] [>] [R] buttons and address bar are clickable targets.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "wcbig.h"
/* Large page/image/site buffers are demand-paged mmap regions (wcbig.h):
 * the kernel marks ~300 MiB of its own BSS as reserved, so the browser ELF
 * must keep only a small static image to load inside the 46 MiB that remain
 * with QEMU -m 512. Only pages actually written consume a physical frame. */
#define WC_BIG_JPEG 1
#define JPEG_WITH_WEBP 1
#define JPEG_WITH_IMAGES 1
#include "jpeg.h"
/* Embedded video reader: full 4 MiB cached header + 512 KiB ring like the
 * standalone player. vidbuf.h maps both buffers on demand with mmap, so the
 * browser image keeps its size and only downloaded video touches RAM. */
#define VIDBUF_HDR_CAP   (1 << 22)
#define VIDBUF_RING_CAP  (1 << 19)
#define WC_BIG_VIDEO 1
#include "vidplay_embed.c"
#include "js/browser_js.h"

#define BR_PAGE_MAX    (4 * 1024 * 1024)
#define BR_LINE_MAX    160
#define BR_COLS        60
#define BR_ROWS        17
#define BR_BODY        10
/* 512: real URLs do not fit in 128 bytes (Wikipedia stylesheet link 393
 * bytes, image thumbnails with query strings over 200 bytes). */
#define BR_URL_MAX     512
#define YT_URL_MAX     2048
#define BR_TITLE_MAX   80
#define BR_LINK_MAX    9
#define BR_HIST_MAX    32
#define BR_FRAME_MAX   6000
#define BR_CSS_MAX     16
#define BR_LAST_MAX    (2 * 1024 * 1024)
#define BR_FAV_MAX     8
#define BR_RECENT_MAX  24
#define BR_INI_MAX     16384
/* 512 KiB: AVIF/WebP/SVG images and thumbnails; mapped on demand or held in
 * a compact buffer, the rest of the page buffers live in BSS. */
#define BR_IMG_FILE_MAX 524288
#define BR_READER_CHUNK 12000
#define BR_TAB_MAX     8
#define BR_CLOSED_MAX  8
#define BR_INI_PATH    "/browser.ini"
#define BR_ZOOM_LEVELS 11
#define BR_DL_MAX      10
#define BR_FIND_MAX    40

#define INK_TEXT       1
#define INK_LINK       2
#define INK_WARN       3
#define INK_RED        4
#define INK_TAG        6
#define INK_DIM        7

struct br_line {
    char text[BR_COLS + 1];
    unsigned char ink[BR_COLS];
    int len;
    int align;
};

struct css_rule {
    char sel[24];
    int ink, bg, align, margin, bold, italic;
};

static char *page;
static unsigned plen;
static unsigned tags;
static unsigned long digest;
static char title[BR_TITLE_MAX];
static char addr[BR_URL_MAX];
static int addr_len;
static int addr_edit = 1;       /* typing goes to the bar */
static int page_mode;           /* 0 address, 1 page */
static int scroll;
static char status[64];
static char gfx_toast[64];
static unsigned long gfx_toast_until;
static char tls[96];
static char current_url[BR_URL_MAX];
static char yt_id[24];
static int current_secure;

/* Result of the last kernel fetch (SYS_NET_STATUS), shown in the status row
 * and written to the verifiable browser: url=... / fetch failed logs. */
static int fetch_done, fetch_ok, fetch_stage, fetch_code, fetch_cert_accepted;
static int fetch_http2;
static unsigned long fetch_bytes, fetch_ms;
static char fetch_detail[96], fetch_cert[192];
/* Edge-style error page currently shown: its failed URL is the target of the
 * "Reessayer" button, so a click on it is logged as a real retry. */
static int edge_error_active;
static char edge_error_url[BR_URL_MAX];

static char links[BR_LINK_MAX][BR_URL_MAX];
static int link_n;
#define BR_FIELD_MAX 8
#define BR_FIELD_VAL 192
static char field_name[BR_FIELD_MAX][24];
static char field_val[BR_FIELD_MAX][BR_FIELD_VAL];
static int field_n = 0;
static int field_focus = 0;
static int field_active = 0;
static int fetched_is_page = 0;
static char *last_html;
static int reader_chunk, reader_chunks;
static int reader_mode;
static int menu_open;
static char tab_url[BR_TAB_MAX][BR_URL_MAX];
static char tab_title[BR_TAB_MAX][BR_TITLE_MAX];
static int tab_count = 1, tab_idx;
static int form_post;
/* Session UI state: favorites bar, downloads list, find-in-page and page zoom. */
static int page_cols = BR_COLS;
static int zoom_pct = 100;
#define BR_ZOOM_SITES 16
static char zoom_sites[BR_ZOOM_SITES][64];
static int zoom_site_pct[BR_ZOOM_SITES];
static int zoom_sites_n;
/* Per-site mute: hosts whose tabs start muted, persisted in /browser.ini. */
#define BR_MUTE_SITES 16
static char mute_sites[BR_MUTE_SITES][64];
static int mute_sites_n;
static int fav_bar = 1;
static int dl_open, dl_sel, dl_n;
static char dl_name[BR_DL_MAX][48];
static char dl_path[BR_DL_MAX][96];
static unsigned long dl_size[BR_DL_MAX];
static char dl_date[BR_DL_MAX][24];
static int dl_failed[BR_DL_MAX];   /* entry is a recorded failed transfer */
/* Download history persisted in /browser.ini so dates survive a reboot. */
static char dl_hist_name[BR_DL_MAX][48];
static char dl_hist_date[BR_DL_MAX][24];
static int dl_hist_n;
/* Failed download names persisted in /browser.ini ([downloadfail]). */
static char dl_fail_name[BR_DL_MAX][48];
static char dl_fail_date[BR_DL_MAX][24];
static int dl_fail_n;
/* Optional search engine URL prefix from /browser.ini [search] url= (the
 * address-bar search falls back to DuckDuckGo HTML when empty). */
static char search_engine[BR_URL_MAX];
/* Active download: progress bar in the status row, percent and speed, and a
 * clickable Annuler button that removes the partial file. */
static int dl_busy, dl_cancel_req, dl_paused;
static char dl_current_name[48];
static unsigned long dl_bytes_now, dl_total_now;
static int dl_percent_now;
static unsigned long dl_speed_now;
static void dl_progress_text(char *out, int cap);
static int fetch_download(const char *url, const char *dir, int notify);
static void ini_save(void);
static void dl_record(const char *name);
static void dl_record_fail(const char *name);
static void dl_log_entry(int i);
static int find_open, find_len, find_count, find_idx;
static char find_query[BR_FIND_MAX];
static int find_line[64], find_col[64], find_lenm[64];
static const int zoom_levels[BR_ZOOM_LEVELS] = {
    50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200
};
static void fav_toggle_bar(void);
static void fav_open_idx(int idx);
static void fav_page_open(void);
static void version_page(void);
static void fav_remove(int idx);
static void fav_rename_start(void);
static void fav_move(int dir);
static void history_page_query(const char *q);
static void hist_page_render(void);
static void dl_toggle(void);
static void dl_scan(void);
static void dl_open_entry(int idx);
static void find_open_box(void);
static void find_close_box(void);
static void find_reset_silent(void);
static void zoom_step(int dir);
static void mute_restore_site(const char *url);
static void tab_open_background(const char *url);
static void browser_open_new_window(const char *url);
/* Modifier bits from the last click (reserved: 1 = Ctrl, 2 = Shift). */
static int click_mods;
#define BR_HIDDEN_MAX 14
static char field_submit_name[24];
static char field_submit_value[40];
static char hidden_name[BR_HIDDEN_MAX][24];
static char hidden_val[BR_HIDDEN_MAX][BR_FIELD_VAL];
static int hidden_n;
static int field_password[BR_FIELD_MAX];
static int session_connected;
static char session_cookie[32];
static int css_bold_n, css_italic_n, css_color_n;
static unsigned last_html_len;
static int last_html_trunc;

/* One back/forward history per tab. The recent-sites list kept in
 * /browser.ini is separate: it records visits across tabs and restarts. */
static char hist[BR_TAB_MAX][BR_HIST_MAX][BR_URL_MAX];
static char hist_title[BR_TAB_MAX][BR_HIST_MAX][BR_TITLE_MAX];
static int hist_n[BR_TAB_MAX], hist_pos[BR_TAB_MAX];

/* Complete page state kept per tab so switching tabs shows the page already
 * loaded instead of fetching it again.  The HTML copy is bounded; larger
 * pages still keep their rendered lines and address.  Sizes stay compact on
 * purpose: the browser image lives just under the per-process page budget. */
#define BR_TAB_HTML_SAVE 1024
#define BR_TAB_LINES_SAVE 48
struct br_tab_store {
    char title[BR_TITLE_MAX];
    char addr[BR_URL_MAX];
    int  addr_len;
    char url[BR_URL_MAX];
    char status[64];
    int  page_mode, addr_edit, scroll, nlines, link_n;
    int  current_secure;
    struct br_line lines[BR_TAB_LINES_SAVE];
    char links[BR_LINK_MAX][BR_URL_MAX];
    unsigned long digest;
    unsigned tags;
    char last_html[BR_TAB_HTML_SAVE];
    unsigned last_html_len;
    int last_html_trunc;
    char first_img_url[BR_URL_MAX];
    char video_url[YT_URL_MAX];
    char yt_stream[YT_URL_MAX];
};
static struct br_tab_store tab_store[BR_TAB_MAX];
static int tab_saved[BR_TAB_MAX];
static int tab_muted[BR_TAB_MAX];
static int tab_loading[BR_TAB_MAX];   /* page of this tab is being fetched */
static int tab_pinned[BR_TAB_MAX];
/* Popup menus opened by a right click: 1 = tab strip, 2 = address bar. */
static int popup_open, popup_kind, popup_tab, popup_x, popup_y;
/* Edge-style window state: new-tab page, sidebar panel (0 closed, 1 search,
 * 2 collections, 3 history, 4 downloads), three-dot submenu, hover URL. */
static int ui_newtab = 1;
static int ui_sidebar;
static int ui_submenu = -1;
static char ui_hover_url[BR_URL_MAX];

/* Stack of closed tabs (LIFO, 8 deep): page state plus back/forward history. */
static struct br_tab_store closed_store[BR_CLOSED_MAX];
static char closed_hist[BR_CLOSED_MAX][BR_HIST_MAX][BR_URL_MAX];
static char closed_hist_title[BR_CLOSED_MAX][BR_HIST_MAX][BR_TITLE_MAX];
static int closed_hist_n[BR_CLOSED_MAX], closed_hist_pos[BR_CLOSED_MAX];
static int closed_muted[BR_CLOSED_MAX], closed_valid;

/* Favorites, links found in the current document, and the optional picture
 * shown by the image mode. */
static char favs[BR_FAV_MAX][BR_URL_MAX];
static char fav_title[BR_FAV_MAX][BR_TITLE_MAX];
static int fav_n;
static int fav_page;            /* internal Favoris page is shown */
/* Favorites manager: selected row, inline rename prompt, move/delete. */
static int fav_sel;
static int fav_edit_active;
static int fav_edit_idx;
static char fav_edit_buf[BR_TITLE_MAX];
static char recent_url[BR_RECENT_MAX][BR_URL_MAX];
static char recent_title[BR_RECENT_MAX][BR_TITLE_MAX];
static char recent_date[BR_RECENT_MAX][24];
static int recent_n;
/* Print preview state: the current page is paginated into A4 sheets (42 rows
 * of 48 columns), drawn in the preview and written as a PDF in /Documents. */
#define PRINT_COLS 48
#define PRINT_ROWS 32
#define PRINT_MAX_LINES 480
#define PRINT_BTN_Y 338
#define PRINT_SAVE_X 196
#define PRINT_SAVE_W 220
#define PRINT_PREV_X 92
#define PRINT_NEXT_X 430
#define PRINT_CLOSE_X 526
static int print_open, print_page, print_pages, print_lines_n, print_saved;
static char print_txt[PRINT_MAX_LINES][PRINT_COLS + 1];
static char print_path[128];
static int text_lines_n;
static void print_preview_open(void);
static void print_close(void);
static void print_save(void);
static void history_delete_idx(int idx);
static void history_clear_all(void);
static char hist_query[128];
/* Session restored at next start: tab URLs and active index from
 * [session] in /browser.ini. */
static int sess_n, sess_active;
/* Cookie screen state: current site host and blocked hosts (persisted in
 * /browser.ini [cookieblock]). A blocked host has its kernel cookies purged
 * before and after each request. */
static char cookie_site[64];
#define BR_CK_BLOCK_MAX 8
static char ck_block[BR_CK_BLOCK_MAX][64];
static int ck_block_n;
/* Simple page cache: /cache/c<hash>.html with a "WC1 <ticks> <len>" header. */
#define BR_CACHE_TTL_MS 120000UL
static const char fetched_plain[] = "/net/fetched";
static char fetched_src[64] = "/net/fetched";
static int cache_reading;
static char inibuf[BR_INI_MAX];
static char homebuf[BR_INI_MAX];
static char first_img_url[BR_URL_MAX];
static char video_url[YT_URL_MAX];
static char yt_stream[YT_URL_MAX];
static char yt_video_url[YT_URL_MAX];
static char yt_audio_url[YT_URL_MAX];
static unsigned long yt_real_bytes;
static int yt_real_ok;
static int yt_sel_kind;          /* 0 none, 1 progressif, 2 video+audio separes */
struct yt_fmt_sel {
    int valid, itag, w, h, bitrate;
    long clen;
    char quality[32];
    char mime[64];
    char codecs[96];
    char url[YT_URL_MAX];
};
static struct yt_fmt_sel yt_c_prog, yt_c_av, yt_c_aud;
static struct yt_fmt_sel yt_sel_v, yt_sel_a;
static int yt_duration_s;
#define YT_Q_MAX 6
struct yt_q_ent { int itag, w, h; char quality[24]; char codecs[64]; char url[YT_URL_MAX]; };
static struct yt_q_ent yt_qv[YT_Q_MAX];
static int yt_qv_n, yt_quality_cap;
static char yt_last_title[120], yt_last_author[80], yt_last_vid[32];
static char yt_unsup[32];
#define YT_STREAM_MAX 4600000L /* fits the 4.5 MiB vidplay container buffer */
static char form_action[BR_URL_MAX];
static char meta_desc[300];
static char og_title[BR_TITLE_MAX];
static char htmlbuf[4096];
static int github_clean_mode, google_login_mode;
static unsigned char *img_file;
static unsigned char *img_rgb;
static int img_w, img_h, img_loaded, img_mode;
static char img_src[BR_URL_MAX];
static int img_count;

/* Navigation target prepared by fetch_url() for load_fetched(). */
static char nav_url[BR_URL_MAX];
static char nav_prev_addr[BR_URL_MAX];
static int nav_push, nav_secure, nav_has_url, nav_youtube;
static int nav_loading;    /* a page fetch is in flight: stop button armed */
static int br_bg_load;     /* background tab fetch: keep the active page on screen */
static int session_restoring; /* startup tab restore: do not re-add history entries */

static struct br_line lines[BR_LINE_MAX];
static int nlines;
static int last_blank;

static struct css_rule css[BR_CSS_MAX];
static int css_n;
static int bg_count;

/* One line being assembled, with one ink per cell. */
static char cur[BR_COLS + 1];
static unsigned char cur_ink[BR_COLS];
static int cur_len;
static int cur_align;
static int cur_ink_col = INK_TEXT;
static int cur_color = -1;       /* explicit colour, -1 = none inherited */
static char prefix[24];
static int prefix_n;
static int prefix_done;
static int cur_bg = -1;          /* active simple background ink, -1 = none */

/* Saved formatting for open tags, so nested inline styles and blocks restore
 * their parent instead of resetting to plain text. */
#define BR_FMT_MAX 24
static char fmt_tag[BR_FMT_MAX][12];
static signed char fmt_color[BR_FMT_MAX];
static unsigned char fmt_bold[BR_FMT_MAX], fmt_italic[BR_FMT_MAX];
static unsigned char fmt_align[BR_FMT_MAX];
static signed char fmt_bg[BR_FMT_MAX];
static unsigned char fmt_bg_bar[BR_FMT_MAX];
static int fmt_n;

/* Parser state. */
static int in_pre, in_style, in_script, in_title;
static int in_quote, in_list, in_ol;
#define BR_LIST_MAX 6
static int list_depth;
static int list_ol[BR_LIST_MAX];
static int list_no[BR_LIST_MAX];
static int in_table, table_cell, table_row_th, table_header_done;
static int heading;
static int cur_bold, cur_italic;

static char frame[BR_FRAME_MAX];
static unsigned fn;

static void gfx_invalidate(void);

static int slen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (i < cap - 1 && s[i] != '\0') {
        d[i] = s[i];
        i++;
    }
    d[i] = '\0';
}

static int seq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return *a == *b;
}

static int seq_n(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int seq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* --- log lines --------------------------------------------------------- */

static void say_url(const char *prefix_s, const char *url)
{
    char line[200];
    unsigned n = 0;
    while (*prefix_s && n < 170) line[n++] = *prefix_s++;
    while (*url && n < 190) line[n++] = *url++;
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

/* --- URL and history -------------------------------------------------- */

static int has_dot(const char *s)
{
    while (*s) { if (*s == '.') return 1; s++; }
    return 0;
}

static int starts(const char *s, const char *p)
{
    while (*p != '\0') {
        if (*s++ != *p++)
            return 0;
    }
    return 1;
}

static int map_url(const char *in, char *full, char *path, int *secure)
{
    char clean[BR_URL_MAX];
    int cl = 0;
    while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
    while (*in != '\0' && cl < BR_URL_MAX - 1) clean[cl++] = *in++;
    while (cl > 0 && (clean[cl - 1] == ' ' || clean[cl - 1] == '\t' ||
                      clean[cl - 1] == '\r' || clean[cl - 1] == '\n')) cl--;
    clean[cl] = '\0';
    const char *s = clean;
    const char *hh = "http://10.0.2.2:8080";
    const char *hs = "https://10.0.2.2:8443";
    int n = 0;

    if (*s == '\0')
        return -1;

    *secure = 0;
    const char *base = hh;
    if (starts(s, hs)) {
        *secure = 1;
        base = hs;
        s += slen(hs);
    } else if (starts(s, hh)) {
        base = hh;
        s += slen(hh);
    } else if (starts(s, "http://") || starts(s, "https://")) {
        /* Explicit host (and optional port): pass through to the kernel. */
        int sec = starts(s, "https://") ? 1 : 0;
        *secure = sec;
        const char *host_start = s + (sec ? 8 : 7);
        const char *path_start = host_start;
        while (*path_start && *path_start != '/' && *path_start != '?' &&
               *path_start != '#') path_start++;
        if (*path_start == '\0') {
            path[0] = '/'; path[1] = '\0';
        } else if (*path_start == '/') {
            scopy(path, BR_URL_MAX, path_start);
        } else {
            path[0] = '/';
            int pi = 1;
            while (*path_start && pi < BR_URL_MAX - 1)
                path[pi++] = *path_start++;
            path[pi] = '\0';
        }
        n = 0;
        const char *sch = sec ? "https://" : "http://";
        while (*sch && n < BR_URL_MAX - 1) full[n++] = *sch++;
        for (int i = 0; host_start[i] && host_start + i < path_start &&
                         n < BR_URL_MAX - 1; i++)
            full[n++] = host_start[i];
        for (int i = 0; path[i] && n < BR_URL_MAX - 1; i++)
            full[n++] = path[i];
        full[n] = '\0';
        return 0;
    } else if (starts(s, "https://10.0.2.2")) {
        *secure = 1;
        base = hs;
        s += slen("https://10.0.2.2");
        while (*s != '\0' && *s != '/') s++;
    } else if (starts(s, "http://10.0.2.2")) {
        base = hh;
        s += slen("http://10.0.2.2");
        while (*s != '\0' && *s != '/') s++;
    } else if (starts(s, "10.0.2.2:8443")) {
        *secure = 1;
        base = hs;
        s += slen("10.0.2.2:8443");
    } else if (starts(s, "10.0.2.2:8080")) {
        base = hh;
        s += slen("10.0.2.2:8080");
    } else if (*s == '/') {
        /* A rooted path keeps the scheme of the page it is typed on. */
        *secure = current_secure;
        base = *secure ? hs : hh;
    } else if (starts(s, "about:home")) {
        return -3;
    } else if (s[0] != '/' && slen(s) > 1 &&
               (has_dot(s) || starts(s, "localhost") ||
                (s[0] == '[' && has_dot(s)))) {
        /* Scheme-less address or a bare domain: callers type both
         * "10.0.2.2:8080/page" and "example.com". Use plain HTTP for a
         * literal/local host and HTTPS for a named domain. */
        char tmp[BR_URL_MAX];
        int plain = starts(s, "localhost") || starts(s, "127.") ||
                    starts(s, "10.") || starts(s, "192.168.") ||
                    starts(s, "172.");
        const char *scheme = plain ? "http://" : "https://";
        int ti = 0;
        while (*scheme && ti < BR_URL_MAX - 1) tmp[ti++] = *scheme++;
        int si = 0;
        while (s[si] != '\0' && ti < BR_URL_MAX - 1) { tmp[ti] = s[si]; ti++; si++; }
        tmp[ti] = '\0';
        return map_url(tmp, full, path, secure);
    } else {
        /* A bare path is what the shell's fetch command accepts. */
        *secure = current_secure;
        base = *secure ? hs : hh;
    }

    if (*s == '\0')
        s = "/";
    if (*s != '/')
        path[n++] = '/';
    while (*s != '\0' && n < BR_URL_MAX - 1)
        path[n++] = *s++;
    path[n] = '\0';
    while (n > 0 && path[n - 1] == ' ') path[--n] = '\0';
    if (n == 0) {
        path[0] = '/';
        path[1] = '\0';
    }

    /* The display URL is the scheme/host prefix plus the path actually sent.
     * This is what the browser shows and what a history entry re-fetches. */
    scopy(full, BR_URL_MAX, base);
    n = slen(full);
    int i = 0;
    while (path[i] != '\0' && n < BR_URL_MAX - 1)
        full[n++] = path[i++];
    full[n] = '\0';
    return 0;
}

static void hist_add(const char *url, const char *ttl)
{
    int t = tab_idx;
    if (url[0] == '\0')
        return;
    if (hist_pos[t] >= 0 && hist_pos[t] < hist_n[t] &&
        seq(hist[t][hist_pos[t]], url)) {
        if (ttl != 0 && ttl[0] != '\0')
            scopy(hist_title[t][hist_pos[t]], BR_TITLE_MAX, ttl);
        return;
    }
    if (hist_pos[t] + 1 < hist_n[t])
        hist_n[t] = hist_pos[t] + 1;
    if (hist_n[t] >= BR_HIST_MAX) {
        for (int i = 1; i < hist_n[t]; i++) {
            scopy(hist[t][i - 1], BR_URL_MAX, hist[t][i]);
            scopy(hist_title[t][i - 1], BR_TITLE_MAX, hist_title[t][i]);
        }
        hist_n[t]--;
    }
    scopy(hist[t][hist_n[t]], BR_URL_MAX, url);
    scopy(hist_title[t][hist_n[t]], BR_TITLE_MAX, (ttl != 0 && ttl[0] != '\0') ? ttl : "");
    hist_pos[t] = hist_n[t];
    hist_n[t]++;
}

/* --- CSS and HTML helpers --------------------------------------------- */

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if ((c | 32) >= 'a' && (c | 32) <= 'f') return (c | 32) - 'a' + 10;
    return -1;
}

static int color_ink(const char *v)
{
    while (*v == ' ') v++;
    if (seq_ci(v, "white")) return INK_TEXT;
    if (seq_ci(v, "black") || seq_ci(v, "gray") || seq_ci(v, "grey"))
        return INK_DIM;
    if (seq_ci(v, "red")) return INK_RED;
    if (seq_ci(v, "yellow") || seq_ci(v, "orange")) return INK_WARN;
    if (seq_ci(v, "cyan") || seq_ci(v, "blue")) return INK_LINK;
    if (seq_ci(v, "purple") || seq_ci(v, "violet")) return INK_TAG;

    if (*v == '#') {
        int r, g, b;
        if (hexv(v[1]) >= 0 && hexv(v[2]) >= 0 && hexv(v[3]) >= 0 &&
            v[4] == '\0') {
            r = hexv(v[1]) * 17; g = hexv(v[2]) * 17; b = hexv(v[3]) * 17;
        } else if (hexv(v[1]) >= 0 && hexv(v[2]) >= 0 &&
                   hexv(v[3]) >= 0 && hexv(v[4]) >= 0 &&
                   hexv(v[5]) >= 0 && hexv(v[6]) >= 0 && v[7] == '\0') {
            r = hexv(v[1]) * 16 + hexv(v[2]);
            g = hexv(v[3]) * 16 + hexv(v[4]);
            b = hexv(v[5]) * 16 + hexv(v[6]);
        } else {
            return -1;
        }
        int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
        int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (hi - lo < 28)
            return (r + g + b) / 3 > 130 ? INK_TEXT : INK_DIM;
        if (r >= g && r >= b) return INK_RED;
        if (g >= r && g >= b) return INK_TEXT;
        if (r > 120 && g > 120) return INK_WARN;
        return INK_LINK;
    }
    return -1;
}

/* Map a background colour to one of the eight console inks. Near-white and
 * near-black values are treated as the page's default background so common
 * sites such as GitHub do not get a frame around everything. */
static int rgb_bg_ink(int r, int g, int b)
{
    int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (lo > 190 || hi < 45) return -1;
    if (hi - lo < 24) return INK_DIM;
    if (r >= g && r >= b) {
        if (g > 150 && b < 120) return INK_WARN;
        return INK_RED;
    }
    if (g >= r && g >= b) {
        if (r > 150 && b < 120) return INK_WARN;
        return INK_TEXT;                /* ink 0 is the terminal default, not green */
    }
    if (r > 140) return INK_TAG;
    return INK_LINK;
}

static int bg_ink(const char *v, int vl)
{
    char tmp[48];
    int z = vl < 47 ? vl : 47;
    for (int i = 0; i < z; i++) tmp[i] = v[i];
    tmp[z] = '\0';
    char *s = tmp;
    while (*s == ' ') s++;
    if (seq_ci(s, "transparent") || seq_ci(s, "none") || seq_ci(s, "inherit") ||
        seq_ci(s, "initial") || seq_ci(s, "unset") || starts(s, "var(") ||
        starts(s, "url("))
        return -1;
    if (seq_ci(s, "white")) return -1;
    if (seq_ci(s, "black")) return -1;
    if (seq_ci(s, "red")) return INK_RED;
    if (seq_ci(s, "yellow") || seq_ci(s, "orange")) return INK_WARN;
    if (seq_ci(s, "cyan") || seq_ci(s, "blue")) return INK_LINK;
    if (seq_ci(s, "purple") || seq_ci(s, "violet") || seq_ci(s, "magenta") ||
        seq_ci(s, "pink"))
        return INK_TAG;
    if (seq_ci(s, "green") || seq_ci(s, "lime")) return INK_TEXT;
    if (seq_ci(s, "gray") || seq_ci(s, "grey") || seq_ci(s, "silver")) return INK_DIM;
    if (starts(s, "rgb(")) {
        int r = 0, g = 0, b = 0, part = 0;
        const char *p = s + 4;
        for (;;) {
            int val = 0;
            while (*p == ' ') p++;
            while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; }
            if (part == 0) r = val; else if (part == 1) g = val; else b = val;
            part++;
            while (*p == ' ') p++;
            if (*p == ',') { p++; continue; }
            break;
        }
        if (part >= 3) return rgb_bg_ink(r, g, b);
        return -1;
    }
    if (*s == '#') {
        int r, g, b;
        if (hexv(s[1]) >= 0 && hexv(s[2]) >= 0 && hexv(s[3]) >= 0 && s[4] == '\0') {
            r = hexv(s[1]) * 17; g = hexv(s[2]) * 17; b = hexv(s[3]) * 17;
        } else if (hexv(s[1]) >= 0 && hexv(s[2]) >= 0 && hexv(s[3]) >= 0 &&
                   hexv(s[4]) >= 0 && hexv(s[5]) >= 0 && hexv(s[6]) >= 0 && s[7] == '\0') {
            r = hexv(s[1]) * 16 + hexv(s[2]);
            g = hexv(s[3]) * 16 + hexv(s[4]);
            b = hexv(s[5]) * 16 + hexv(s[6]);
        } else return -1;
        return rgb_bg_ink(r, g, b);
    }
    return -1;
}

static void decls(const char *s, int n, int *ink, int *bg, int *align, int *margin,
                  int *bold, int *italic)
{
    int i = 0;
    while (i < n) {
        int ks = i, ke, vs, ve;
        while (i < n && s[i] != ':' && s[i] != ';') i++;
        ke = i;
        if (i >= n || s[i] != ':') { i++; continue; }
        i++;
        while (i < n && is_space(s[i])) i++;
        vs = i;
        while (i < n && s[i] != ';') i++;
        ve = i;
        while (ke > ks && is_space(s[ks])) ks++;
        while (ke > ks && is_space(s[ke - 1])) ke--;
        while (ve > vs && is_space(s[ve - 1])) ve--;

        char ktmp[32];
        int kl = ke - ks;
        int kz = kl < 31 ? kl : 31;
        for (int qz = 0; qz < kz; qz++) ktmp[qz] = s[ks + qz];
        ktmp[kz] = '\0';
        const char *k = ktmp;
        const char *v = s + vs;
        int vl = ve - vs;

        if (kl == 5 && seq_ci(k, "color")) {
            char tmp[24];
            int z = vl < 23 ? vl : 23;
            for (int q = 0; q < z; q++) tmp[q] = v[q];
            tmp[z] = '\0';
            int c = color_ink(tmp);
            if (c >= 0) *ink = c;
        } else if ((kl == 16 && seq_ci(k, "background-color")) ||
                   (kl == 10 && seq_ci(k, "background"))) {
            const char *v2 = v;
            int vl2 = vl;
            while (vl2 > 0 && *v2 == ' ') { v2++; vl2--; }
            /* For the shorthand, try each space-separated token until one is
             * a colour; skip url(...) and repeat/position keywords. */
            int b = -1;
            if (kl == 10) {
                char tok[48];
                int ti = 0;
                for (int q = 0; q <= vl2 && b < 0; q++) {
                    char c = q < vl2 ? v2[q] : ' ';
                    if (c != ' ' && ti < 47) { tok[ti++] = c; continue; }
                    if (ti > 0) {
                        tok[ti] = '\0';
                        b = bg_ink(tok, ti);
                        ti = 0;
                    }
                }
            } else {
                b = bg_ink(v2, vl2);
            }
            if (b >= 0) *bg = b;
        } else if (kl == 10 && seq_ci(k, "text-align")) {
            if (starts(v, "center")) *align = 1;
            else if (starts(v, "right")) *align = 2;
            else *align = 0;
        } else if (kl == 11 && seq_ci(k, "font-weight")) {
            if (starts(v, "bold") || (vl > 0 && v[0] >= '6' && v[0] <= '9'))
                *bold = 1;
        } else if (kl == 10 && seq_ci(k, "font-style")) {
            if (starts(v, "italic") || starts(v, "oblique")) *italic = 1;
            else *italic = 0;
        } else if (kl == 6 && seq_ci(k, "margin")) {
            if (vl > 0 && v[0] == '0') *margin = 0;
            else *margin = 1;
        }
    }
}

static int sel_match(const char *sel, const char *tag, const char *cls,
                     const char *id)
{
    if (sel[0] == '#')
        return seq(sel + 1, id);
    if (sel[0] == '.')
        return seq(sel + 1, cls);
    return seq_ci(sel, tag);
}

static void style_apply(const char *tag, const char *cls, const char *id,
                        const char *inline_style, int *ink, int *bg, int *align,
                        int *margin, int *bold, int *italic)
{
    for (int i = 0; i < css_n; i++) {
        if (!sel_match(css[i].sel, tag, cls, id))
            continue;
        if (css[i].ink >= 0) *ink = css[i].ink;
        if (css[i].bg >= 0) *bg = css[i].bg;
        if (css[i].align >= 0) *align = css[i].align;
        if (css[i].margin >= 0) *margin = css[i].margin;
        if (css[i].bold >= 0) *bold = css[i].bold;
        if (css[i].italic >= 0) *italic = css[i].italic;
    }
    if (inline_style[0] != '\0')
        decls(inline_style, slen(inline_style), ink, bg, align, margin, bold, italic);
}

static void css_parse(const char *s, int n)
{
    int i = 0;
    while (i < n && css_n < BR_CSS_MAX) {
        int ss, se, ds, de;
        while (i < n && is_space(s[i])) i++;
        ss = i;
        while (i < n && s[i] != '{' && s[i] != '}') i++;
        if (i >= n || s[i] != '{') { i++; continue; }
        se = i++;
        ds = i;
        while (i < n && s[i] != '}') i++;
        de = i;
        if (i < n) i++;
        while (se > ss && is_space(s[se - 1])) se--;

        /* The catalogue of selectors is tiny; one comma-separated entry at a
         * time is enough for the pages this browser is asked to read. */
        int a = ss;
        while (a < se && css_n < BR_CSS_MAX) {
            int b = a;
            while (b < se && s[b] != ',') b++;
            int x = a, y = b;
            while (x < y && is_space(s[x])) x++;
            while (y > x && is_space(s[y - 1])) y--;
            if (y > x) {
                int ink = -1, bg = -1, align = -1, margin = -1, bold = -1, italic = -1;
                decls(s + ds, de - ds, &ink, &bg, &align, &margin, &bold, &italic);
                if (italic > 0) css_italic_n++;
                if (bold > 0) css_bold_n++;
                if (ink >= 0) css_color_n++;
                int l = y - x;
                if (l > 23) l = 23;
                for (int q = 0; q < l; q++)
                    css[css_n].sel[q] = s[x + q];
                css[css_n].sel[l] = '\0';
                css[css_n].ink = ink;
                css[css_n].bg = bg;
                css[css_n].align = align;
                css[css_n].margin = margin;
                css[css_n].bold = bold;
                css[css_n].italic = italic;
                css_n++;
            }
            a = b + 1;
        }
    }
}

/* Find an attribute's value. `name` must be a whole attribute name, not the
 * tail of data-href or aria-href. */
static int attr(const char *body, const char *name, char *out, int cap)
{
    int nl = slen(name);
    for (const char *p = body; *p != '\0'; p++) {
        if (p != body && (p[-1] >= 'a' && p[-1] <= 'z')) continue;
        int ok = 1;
        for (int i = 0; i < nl; i++)
            if (p[i] == '\0' || (p[i] | 32) != (name[i] | 32)) { ok = 0; break; }
        if (!ok) continue;
        const char *q = p + nl;
        while (*q == ' ') q++;
        if (*q != '=') continue;
        q++;
        while (*q == ' ') q++;
        char quote = 0;
        if (*q == '"' || *q == '\'') quote = *q++;
        int n = 0;
        while (*q != '\0' && n < cap - 1) {
            if (quote ? *q == quote : (*q == ' ' || *q == '>')) break;
            out[n++] = *q++;
        }
        out[n] = '\0';
        return 1;
    }
    out[0] = '\0';
    return 0;
}

/* UTF-8 to the 5x7 ASCII font, with the common French letters folded. The
 * surface is deliberately ASCII, so an accent is not a different glyph here;
 * dropping the whole character would be worse than folding it. */
static unsigned char fold_cp(int v);

static int utf8_char(const char *s, int *used)
{
    unsigned char a = (unsigned char)s[0];
    if (a < 0x80) { *used = 1; return a; }
    if ((a & 0xE0) == 0xC0 && ((unsigned char)s[1] & 0xC0) == 0x80) {
        int cp = ((a & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F);
        *used = 2;
        return fold_cp(cp);
    }
    if ((a & 0xF0) == 0xE0 && ((unsigned char)s[1] & 0xC0) == 0x80 &&
        ((unsigned char)s[2] & 0xC0) == 0x80) {
        int cp = ((a & 0x0F) << 12) | (((unsigned char)s[1] & 0x3F) << 6) |
                 ((unsigned char)s[2] & 0x3F);
        *used = 3;
        return fold_cp(cp);
    }
    *used = 1;
    return '?';
}

/* Fold a Unicode code point to the ASCII cell the text surface can draw. */
static unsigned char fold_cp(int v)
{
    if (v >= 32 && v < 127) return (unsigned char)v;
    if (v == 9 || v == 10 || v == 13) return ' ';
    if (v >= 0xC0 && v <= 0xC5) return 'A';
    if (v >= 0xE0 && v <= 0xE5) return 'a';
    if (v == 0xC6) return 'A';
    if (v == 0xE6) return 'a';
    if (v == 0xC7) return 'C';
    if (v == 0xE7) return 'c';
    if (v >= 0xC8 && v <= 0xCB) return 'E';
    if (v >= 0xE8 && v <= 0xEB) return 'e';
    if (v >= 0xCC && v <= 0xCF) return 'I';
    if (v >= 0xEC && v <= 0xEF) return 'i';
    if (v == 0xD1) return 'N';
    if (v == 0xF1) return 'n';
    if (v >= 0xD2 && v <= 0xD6) return 'O';
    if (v >= 0xF2 && v <= 0xF6) return 'o';
    if (v == 0xD8) return 'O';
    if (v == 0xF8) return 'o';
    if (v >= 0xD9 && v <= 0xDC) return 'U';
    if (v >= 0xF9 && v <= 0xFC) return 'u';
    if (v == 0xDD || v == 0x178) return 'Y';
    if (v == 0xFD || v == 0xFF) return 'y';
    if (v == 0x152) return 'O';
    if (v == 0x153) return 'o';
    if (v == 0x160) return 'S';
    if (v == 0x161) return 's';
    if (v == 0x17D || v == 0x17B) return 'Z';
    if (v == 0x17E || v == 0x17C) return 'z';
    if (v == 0xA0 || (v >= 0x2000 && v <= 0x200A) || v == 0x202F ||
        v == 0x205F || v == 0x3000 || v == 0x1680) return ' ';
    if (v == 0x2013 || v == 0x2014 || v == 0x2212) return '-';
    if (v == 0x2018 || v == 0x2019 || v == 0x201A || v == 0x201B ||
        v == 0x2032) return '\'';
    if (v == 0x201C || v == 0x201D || v == 0x201E || v == 0x201F ||
        v == 0x00AB || v == 0x00BB) return '"';
    if (v == 0x2026 || v == 0x00B7) return '.';
    if (v == 0x2022 || v == 0x25CF) return '*';
    if (v == 0x20AC) return 'E';
    if (v == 0x00A3) return 'L';
    if (v == 0x00A5) return 'Y';
    if (v == 0x00A9) return 'c';
    if (v == 0x00AE) return 'R';
    if (v == 0x2122) return 'T';
    if (v == 0x00B0 || v == 0x00BA) return 'o';
    if (v == 0x00D7) return 'x';
    if (v == 0x00F7) return '/';
    if (v == 0x00BF || v == 0x00A1) return v == 0x00BF ? '?' : '!';
    if (v == 0x00A7) return 'S';
    if (v == 0x00B6) return 'P';
    if (v == 0x00B1) return '+';
    if (v == 0x00BD || v == 0x00BC || v == 0x00BE) return '?';
    if (v == 0x00B2) return '2';
    if (v == 0x00B3) return '3';
    return '?';
}

static unsigned char ent(const char *s, int *used)
{
    static const struct { const char *name; unsigned char ch; } named[] = {
        { "&eacute;", 'e' }, { "&egrave;", 'e' }, { "&ecirc;", 'e' },
        { "&euml;", 'e' },   { "&agrave;", 'a' }, { "&acirc;", 'a' },
        { "&auml;", 'a' },   { "&aring;", 'a' },  { "&atilde;", 'a' },
        { "&ccedil;", 'c' }, { "&ograve;", 'o' }, { "&ocirc;", 'o' },
        { "&ouml;", 'o' },   { "&otilde;", 'o' }, { "&oslash;", 'o' },
        { "&ugrave;", 'u' }, { "&ucirc;", 'u' },  { "&uuml;", 'u' },
        { "&igrave;", 'i' }, { "&icirc;", 'i' },  { "&iuml;", 'i' },
        { "&iacute;", 'i' }, { "&ntilde;", 'n' }, { "&yuml;", 'y' },
        { "&Eacute;", 'E' }, { "&Egrave;", 'E' }, { "&Ecirc;", 'E' },
        { "&Euml;", 'E' },   { "&Agrave;", 'A' }, { "&Acirc;", 'A' },
        { "&Auml;", 'A' },   { "&Ccedil;", 'C' }, { "&Ograve;", 'O' },
        { "&Ocirc;", 'O' },  { "&Ouml;", 'O' },   { "&Ugrave;", 'U' },
        { "&Ucirc;", 'U' },  { "&Uuml;", 'U' },   { "&Igrave;", 'I' },
        { "&Icirc;", 'I' },  { "&Iuml;", 'I' },   { "&Ntilde;", 'N' },
        { "&Yuml;", 'Y' },   { "&OElig;", 'O' },  { "&oelig;", 'o' },
        { "&Scaron;", 'S' }, { "&scaron;", 's' }, { "&Zcaron;", 'Z' },
        { "&zcaron;", 'z' }, { "&laquo;", '"' },  { "&raquo;", '"' },
        { "&ldquo;", '"' }, { "&rdquo;", '"' },  { "&bdquo;", '"' },
        { "&lsquo;", '\'' },{ "&rsquo;", '\'' },{ "&sbquo;", '\'' },
        { "&mdash;", '-' },  { "&ndash;", '-' },  { "&minus;", '-' },
        { "&hellip;", '.' }, { "&middot;", '.' }, { "&bull;", '*' },
        { "&copy;", 'c' },   { "&reg;", 'R' },    { "&trade;", 'T' },
        { "&euro;", 'E' },   { "&pound;", 'L' },  { "&yen;", 'Y' },
        { "&cent;", 'c' },   { "&deg;", 'o' },    { "&ordm;", 'o' },
        { "&ordf;", 'a' },   { "&times;", 'x' },  { "&divide;", '/' },
        { "&plusmn;", '+' }, { "&sup2;", '2' },  { "&sup3;", '3' },
        { "&frac12;", '?' }, { "&frac14;", '?' }, { "&frac34;", '?' },
        { "&iexcl;", '!' },  { "&iquest;", '?' }, { "&sect;", 'S' },
        { "&para;", 'P' },   { "&dagger;", '+' }, { "&permil;", '?' },
        { "&lsaquo;", '<' }, { "&rsaquo;", '>' }, { "&oline;", '~' },
        { "&ensp;", ' ' },   { "&emsp;", ' ' },   { "&thinsp;", ' ' },
        { "&zwnj;", ' ' },   { "&zwj;", ' ' },    { "&lrm;", ' ' },
        { "&rlm;", ' ' },    { "&shy;", ' ' },
        { "&amp;", '&' },    { "&lt;", '<' },     { "&gt;", '>' },
        { "&quot;", '"' },   { "&apos;", '\'' },  { "&nbsp;", ' ' },
    };
    for (unsigned i = 0; i < sizeof named / sizeof named[0]; i++) {
        int k = 0;
        while (named[i].name[k] && s[k] == named[i].name[k]) k++;
        if (named[i].name[k] == '\0') {
            *used = k;
            return named[i].ch;
        }
    }
    if (s[1] == '#') {
        int v = 0, i = 2, base = 10, digits = 0;
        if (s[i] == 'x' || s[i] == 'X') { base = 16; i++; }
        while (s[i] != ';' && s[i] != '\0' && i < 12) {
            int d;
            if (s[i] >= '0' && s[i] <= '9') d = s[i] - '0';
            else if (base == 16 && (s[i] | 32) >= 'a' && (s[i] | 32) <= 'f')
                d = (s[i] | 32) - 'a' + 10;
            else break;
            v = v * base + d;
            i++; digits++;
        }
        if (s[i] == ';' && digits > 0 && v > 0 && v <= 0x10FFFF) {
            *used = i + 1;
            return fold_cp(v);
        }
    }
    *used = 1;
    return '&';
}

/* --- line layout ------------------------------------------------------ */

static void line_reset(void)
{
    cur_len = 0;
    cur[0] = '\0';
    cur_align = 0;
    prefix_done = 0;
}

static void line_push(void)
{
    if (nlines >= BR_LINE_MAX) {
        line_reset();                  /* do not keep overflowing the line buffer */
        return;
    }
    struct br_line *l = &lines[nlines++];
    l->len = cur_len;
    l->align = cur_align;
    for (int i = 0; i < cur_len; i++) {
        l->text[i] = cur[i];
        l->ink[i] = cur_ink[i];
    }
    l->text[cur_len] = '\0';
    last_blank = (cur_len == 0);
    line_reset();
}

static void flush(void)
{
    if (cur_len > 0 || prefix_done)
        line_push();
}

static void blank(void)
{
    flush();
    if (nlines > 0 && !last_blank) {
        cur_align = cur_align;
        line_push();                   /* an empty line */
    }
}

/* Break at the last space, so a long word does not start every row halfway
 * through the previous one. No space in a 60-cell line: hard-wrap it. */
static void ensure_room(void)
{
    if (cur_len < page_cols)
        return;
    int sp = -1;
    for (int i = cur_len - 1; i > 0; i--)
        if (cur[i] == ' ') { sp = i; break; }
    if (sp <= 0) {
        line_push();
        return;
    }
    char tail[BR_COLS + 1];
    unsigned char tink[BR_COLS];
    int tn = 0;
    for (int i = sp + 1; i < cur_len; i++) {
        tail[tn] = cur[i];
        tink[tn] = cur_ink[i];
        tn++;
    }
    tail[tn] = '\0';
    cur_len = sp;
    line_push();
    for (int i = 0; i < tn; i++) {
        cur[i] = tail[i];
        cur_ink[i] = tink[i];
    }
    cur_len = tn;
    cur[tn] = '\0';
}

static void add_char(char c, int ink)
{
    if (!prefix_done && prefix_n > 0 && cur_len == 0) {
        for (int i = 0; i < prefix_n && cur_len < page_cols; i++) {
            cur[cur_len] = prefix[i];
            cur_ink[cur_len] = (unsigned char)INK_DIM;
            cur_len++;
        }
        prefix_done = 1;
    }
    ensure_room();
    if (cur_len >= page_cols)
        line_push();
    cur[cur_len] = c;
    cur_ink[cur_len] = (unsigned char)ink;
    cur_len++;
    cur[cur_len] = '\0';
}

static void add_text(const char *s)
{
    int i = 0;
    while (s[i] != '\0') {
        int used = 1;
        unsigned char c;
        if (s[i] == '&') {
            c = ent(s + i, &used);
        } else if ((unsigned char)s[i] >= 0x80) {
            c = (unsigned char)utf8_char(s + i, &used);
        } else {
            c = (unsigned char)s[i];
        }
        i += used;

        if (in_pre) {
            if (c == '\n') flush();
            else if (c == '\t')
                for (int k = 0; k < 4; k++) add_char(' ', cur_ink_col);
            else if (c != '\r')
                add_char((char)c, cur_ink_col);
        } else {
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
            if (c == ' ' && cur_len > 0 && cur[cur_len - 1] == ' ')
                continue;
            add_char((char)c, cur_ink_col);
        }
    }
}

/* --- HTML walk -------------------------------------------------------- */

static int parse_tag(const char *s, char *name, int ncap, char *body, int bcap,
                     int *closing, const char **after)
{
    int i = 0, n = 0, b = 0, quote = 0;
    *closing = 0;
    while (s[i] != '\0' && s[i] != '>') {
        if (quote) {
            if (s[i] == quote) quote = 0;
        } else if (s[i] == '"' || s[i] == '\'') {
            quote = s[i];
        }
        i++;
    }
    if (s[i] != '>')
        return 0;
    *after = s + i + 1;
    if (s[1] == '/') *closing = 1;

    int p = 1;
    while (s[p] == '/' || s[p] == '!' || s[p] == '?') p++;
    while (s[p] != '\0' && !is_space(s[p]) && s[p] != '>') {
        if (n < ncap - 1)
            name[n++] = s[p];
        p++;
    }
    name[n] = '\0';
    while (s[p] != '\0' && s[p] != '>') {
        if (b < bcap - 1)
            body[b++] = s[p];
        p++;
    }
    body[b] = '\0';
    return 1;
}

static int tag_is(const char *name, const char *want)
{
    return seq_ci(name, want);
}

/* Blocks whose contents are never visible page text. */
static int tag_is_hidden_block(const char *name)
{
    return tag_is(name, "script") || tag_is(name, "style") ||
           tag_is(name, "template") || tag_is(name, "noscript") ||
           tag_is(name, "svg");
}

/* Find the closing tag for a hidden element. Raw-text elements (script,
 * style) end at the first matching close; container elements may nest. */
static const char *find_hidden_close(const char *p, const char *end,
                                     const char *name)
{
    int nl = slen(name);
    int nested = !tag_is(name, "script") && !tag_is(name, "style");
    int depth = 1;
    while (p < end) {
        if (*p == '<' && p + 1 < end && p[1] == '!' && p + 2 < end &&
            p[2] == '-' && p + 3 < end && p[3] == '-') {
            const char *e = p + 4;
            while (e + 2 < end && !(e[0] == '-' && e[1] == '-' && e[2] == '>'))
                e++;
            p = (e + 2 < end) ? e + 3 : end;
            continue;
        }
        if (*p == '<') {
            const char *q = p + 1;
            int closing = 0;
            if (q < end && *q == '/') { closing = 1; q++; }
            if (q < end && *q != '!' && *q != '?') {
                int k = 0;
                while (k < nl && q + k < end &&
                       (((unsigned char)q[k]) | 32) ==
                       (((unsigned char)name[k]) | 32))
                    k++;
                if (k == nl && (q + k >= end || q[k] == '>' ||
                                is_space(q[k]) || q[k] == '/')) {
                    const char *e = q + k;
                    int quote = 0;
                    while (e < end && *e != '>') {
                        if (quote) { if (*e == quote) quote = 0; }
                        else if (*e == '"' || *e == '\'') quote = *e;
                        e++;
                    }
                    if (e >= end) return end;
                    const char *after = e + 1;
                    if (closing) {
                        depth--;
                        if (depth == 0) return p;
                    } else if (nested && !(e > p + 1 && e[-1] == '/')) {
                        depth++;
                    }
                    p = after;
                    continue;
                }
            }
        }
        p++;
    }
    return end;
}

static const char *skip_hidden_element(const char *p, const char *end,
                                       const char *name)
{
    if (p > (const char *)2 && p[-2] == '/')
        return p;   /* self-closing hidden tag */
    const char *close = find_hidden_close(p, end, name);
    if (close >= end)
        return end;
    while (close < end && *close != '>') close++;
    return close < end ? close + 1 : end;
}

/* Absolute origin (scheme://host[:port]) of the current page, without its
 * path. Rooted links and relative links are resolved against it, including
 * real external sites reached over HTTPS. */
static int origin_len(const char *u)
{
    int i = 0;
    while (u[i] && u[i] != ':')
        i++;
    if (u[i] == ':' && u[i + 1] == '/' && u[i + 2] == '/')
        i += 3;
    else
        return 0;
    while (u[i] && u[i] != '/' && u[i] != '?' && u[i] != '#')
        i++;
    return i;
}

/* Drop the default port the kernel prints in its last-address record so the
 * address bar shows https://host/path instead of https://host:443/path. */
static void strip_default_port(char *u)
{
    const char *port;
    int sl;
    if (starts(u, "https://")) { port = ":443"; sl = 8; }
    else if (starts(u, "http://")) { port = ":80"; sl = 7; }
    else return;
    char *c = u + sl;
    while (*c && *c != '/' && *c != ':') c++;
    if (*c != ':') return;
    int pl = slen(port);
    for (int i = 0; i < pl; i++)
        if (c[i] != port[i]) return;
    char *after = c + pl;
    if (*after != '/' && *after != '\0') return;
    int rest = slen(after);
    for (int i = 0; i <= rest; i++) c[i] = after[i];
}

static void resolve_link(const char *href, char *out)
{
    if (href[0] == '\0') {
        scopy(out, BR_URL_MAX, current_url);
        return;
    }
    if (starts(href, "http://") || starts(href, "https://") || starts(href, "ytq:") ||
        starts(href, "ytsearch:") || starts(href, "about:") || starts(href, "edge:") ||
        starts(href, "file:") || starts(href, "data:")) {
        scopy(out, BR_URL_MAX, href);
        return;
    }
    if (href[0] == '#') {
        scopy(out, BR_URL_MAX, current_url);
        return;
    }
    const char *base = current_url[0] ? current_url :
        (current_secure ? "https://10.0.2.2:8443/" : "http://10.0.2.2:8080/");
    int ol = origin_len(base);
    if (ol == 0) {
        scopy(out, BR_URL_MAX, current_secure ? "https://10.0.2.2:8443" :
                                                "http://10.0.2.2:8080");
        int n = slen(out);
        int i = 0;
        while (href[i] && n < BR_URL_MAX - 1) out[n++] = href[i++];
        out[n] = '\0';
        return;
    }
    if (href[0] == '/' && href[1] == '/') {
        /* Protocol-relative URL: keep the scheme of the current page with
         * its colon ("https:" + "//thumb.wikimedia.org/..."), which is what
         * Wikipedia uses for every article image. */
        int n = 0;
        for (int i = 0; i < ol && base[i] != ':' && n < BR_URL_MAX - 4; i++)
            out[n++] = base[i];
        out[n++] = ':';
        for (int i = 0; href[i] && n < BR_URL_MAX - 1; i++)
            out[n++] = href[i];
        out[n] = '\0';
        return;
    }
    if (href[0] == '/') {
        int n = ol;
        if (n > BR_URL_MAX - 1) n = BR_URL_MAX - 1;
        for (int i = 0; i < n; i++) out[i] = base[i];
        int i = 0;
        while (href[i] && n < BR_URL_MAX - 1) out[n++] = href[i++];
        out[n] = '\0';
        return;
    }
    /* Relative to the current page's directory. */
    int cut = slen(base);
    while (cut > ol && base[cut - 1] != '/') cut--;
    if (cut <= ol) {
        cut = ol;
        if (cut < BR_URL_MAX - 1) out[cut++] = '/';
    }
    if (cut > BR_URL_MAX - 1) cut = BR_URL_MAX - 1;
    for (int i = 0; i < cut; i++) out[i] = base[i];
    int i = 0;
    while (href[i] && cut < BR_URL_MAX - 1) out[cut++] = href[i++];
    out[cut] = '\0';
}

static int url_has_ext(const char *u, const char *const *exts, int count)
{
    int n = 0;
    while (u[n] != '\0' && u[n] != '?' && u[n] != '#') n++;
    for (int k = 0; k < count; k++) {
        int el = slen(exts[k]);
        if (n >= el) {
            int ok = 1;
            for (int i = 0; i < el; i++) {
                char a = u[n - el + i], b = exts[k][i];
                if (a >= 'A' && a <= 'Z') a += 32;
                if (a != b) { ok = 0; break; }
            }
            if (ok) return 1;
        }
    }
    return 0;
}

static int has_video_ext(const char *u)
{
    static const char *exts[4] = {".mp4", ".mjpeg", ".mjpg", ".avi"};
    return url_has_ext(u, exts, 4);
}

static int has_image_ext(const char *u)
{
    int n = slen(u);
    if (n < 4) return 0;
    const char *e = u + n - 4;
    return (e[0] == '.' && (e[1] | 32) == 'j' && (e[2] | 32) == 'p' && (e[3] | 32) == 'g') ||
           (e[0] == '.' && (e[1] | 32) == 'j' && (e[2] | 32) == 'p' && (e[3] | 32) == 'e');
}

static int has_download_ext(const char *u)
{
    static const char *exts[] = {
        ".mp4", ".mjpeg", ".mjpg", ".avi", ".zip", ".bin", ".jpg",
        ".jpeg", ".png", ".gif", ".webp", ".avif", ".bmp", ".ico", ".pdf",
        ".gz", ".tgz", ".tar", ".7z", ".rar", ".exe", ".msi", ".iso",
        ".img", ".mp3", ".wav", ".ogg", ".flac", ".doc", ".docx",
        ".xls", ".xlsx", ".ppt", ".pptx", ".odt", ".csv", ".txt",
        ".json", ".xml", ".woff", ".woff2", ".ttf", ".otf", ".jar",
        ".apk", ".deb", ".rpm", ".whl", ".sql", ".db"
    };
    return url_has_ext(u, exts, (int)(sizeof exts / sizeof exts[0]));
}

static int type_is(const char *t, const char *w)
{
    int i = 0;
    while (w[i] != '\0') {
        char a = t[i], b = w[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
        i++;
    }
    return t[i] == '\0';
}

/* Extract a YouTube video ID from a URL like youtube.com/watch?v=ID or youtu.be/ID.
 * Returns 1 if found, 0 otherwise. */
static int yt_extract(const char *url)
{
    yt_id[0] = '\0';
    if (!starts(url, "http://") && !starts(url, "https://"))
        return 0;
    /* Find "youtube" in the URL */
    const char *p = url;
    int is_yt = 0;
    while (*p != '\0') {
        if ((p[0] == 'y' || p[0] == 'Y') && (p[1] == 'o' || p[1] == 'O') &&
            (p[2] == 'u' || p[2] == 'U') && (p[3] == 't' || p[3] == 'T') &&
            (p[4] == 'u' || p[4] == 'U') && (p[5] == 'b' || p[5] == 'B') &&
            (p[6] == 'e' || p[6] == 'E')) {
            is_yt = 1;
            break;
        }
        p++;
    }
    if (!is_yt) return 0;

    /* Find v= or youtu.be/ */
    const char *q = url;
    const char *id_start = 0;
    while (*q != '\0') {
        if (q[0] == 'v' && q[1] == '=') {
            id_start = q + 2;
            break;
        }
        if (q[0] == 'b' && q[1] == 'e' && q[2] == '/' && q[3] != '\0') {
            id_start = q + 3;
            break;
        }
        q++;
    }
    if (!id_start) return 0;

    int i = 0;
    while (id_start[i] != '\0' && id_start[i] != '&' && id_start[i] != '?' &&
           id_start[i] != '/' && id_start[i] != ' ' && i < 23) {
        yt_id[i] = id_start[i];
        i++;
    }
    yt_id[i] = '\0';
    return i > 0;
}

static int state_ink(void)
{
    if (cur_color >= 0) return cur_color;
    if (cur_italic) return INK_WARN;
    if (cur_bold) return INK_TAG;
    return INK_TEXT;
}

static void sync_ink(void)
{
    cur_ink_col = state_ink();
}

static int tag_is_void(const char *n)
{
    return tag_is(n, "br") || tag_is(n, "hr") || tag_is(n, "img") ||
           tag_is(n, "meta") || tag_is(n, "input") || tag_is(n, "link") ||
           tag_is(n, "source") || tag_is(n, "wbr") || tag_is(n, "area") ||
           tag_is(n, "base") || tag_is(n, "col") || tag_is(n, "embed") ||
           tag_is(n, "param") || tag_is(n, "track");
}

static int tag_is_block(const char *n)
{
    return tag_is(n, "html") || tag_is(n, "head") || tag_is(n, "body") ||
           tag_is(n, "div") || tag_is(n, "p") || tag_is(n, "section") ||
           tag_is(n, "article") || tag_is(n, "header") || tag_is(n, "main") ||
           tag_is(n, "nav") || tag_is(n, "footer") || tag_is(n, "aside") ||
           tag_is(n, "h1") || tag_is(n, "h2") || tag_is(n, "h3") ||
           tag_is(n, "h4") || tag_is(n, "h5") || tag_is(n, "h6") ||
           tag_is(n, "ul") || tag_is(n, "ol") || tag_is(n, "li") ||
           tag_is(n, "dl") || tag_is(n, "dt") || tag_is(n, "dd") ||
           tag_is(n, "blockquote") || tag_is(n, "pre") || tag_is(n, "table") ||
           tag_is(n, "caption") || tag_is(n, "form") || tag_is(n, "figure") ||
           tag_is(n, "figcaption");
}

static int tag_is_heading(const char *n)
{
    return tag_is(n, "h1") || tag_is(n, "h2") || tag_is(n, "h3") ||
           tag_is(n, "h4") || tag_is(n, "h5") || tag_is(n, "h6");
}

static void fmt_push(const char *tag)
{
    if (fmt_n >= BR_FMT_MAX) return;
    scopy(fmt_tag[fmt_n], 12, tag);
    fmt_color[fmt_n] = (signed char)cur_color;
    fmt_bold[fmt_n] = (unsigned char)cur_bold;
    fmt_italic[fmt_n] = (unsigned char)cur_italic;
    fmt_align[fmt_n] = (unsigned char)cur_align;
    fmt_bg[fmt_n] = (signed char)cur_bg;
    fmt_bg_bar[fmt_n] = 0;
    fmt_n++;
}

static int fmt_find(const char *tag)
{
    for (int i = fmt_n - 1; i >= 0; i--)
        if (seq_ci(fmt_tag[i], tag)) return i;
    return -1;
}

static void fmt_restore(int idx)
{
    cur_color = fmt_color[idx];
    cur_bold = fmt_bold[idx];
    cur_italic = fmt_italic[idx];
    cur_align = fmt_align[idx];
    cur_bg = fmt_bg[idx];
    fmt_n = idx;
    sync_ink();
}

/* A block background is a coloured band. The kernel's 5x7 font has no '='
 * glyph (unknown characters fall back to a space), so the band is drawn with
 * two rows of '-', the one full-width stroke the window font really carries. */
static void bg_band(int ink)
{
    int pn = prefix_n;
    prefix_n = 0;
    for (int row = 0; row < 2; row++) {
        for (int i = 0; i < page_cols; i++) add_char('-', ink);
        flush();
    }
    prefix_n = pn;
}

static void open_tag(const char *name, const char *body)
{
    char cls[24] = "", id[24] = "", href[BR_URL_MAX] = "";
    char inline_style[120] = "", alt[40] = "", bgattr[24] = "";
    char src[BR_URL_MAX] = "";
    char resolved[BR_URL_MAX];
    attr(body, "class", cls, sizeof cls);
    attr(body, "id", id, sizeof id);
    attr(body, "href", href, sizeof href);
    attr(body, "style", inline_style, sizeof inline_style);
    attr(body, "alt", alt, sizeof alt);
    attr(body, "src", src, sizeof src);
    attr(body, "bgcolor", bgattr, sizeof bgattr);
    resolved[0] = '\0';
    if (src[0] != '\0')
        resolve_link(src, resolved);
    int ink = -1, bg = -1, align = -1, margin = 1, bold = 0, italic = 0;
    style_apply(name, cls, id, inline_style, &ink, &bg, &align, &margin, &bold, &italic);
    if (bg < 0 && bgattr[0] != '\0') {
        int ab = bg_ink(bgattr, slen(bgattr));
        if (ab >= 0) bg = ab;
    }
    int block = tag_is_block(name);
    int fmt_idx = -1;
    if (!tag_is_void(name) && !tag_is(name, "doctype")) {
        fmt_push(name);
        fmt_idx = fmt_n - 1;
        if (block) {
            cur_color = -1; cur_bold = 0; cur_italic = 0; cur_align = 0;
        }
        if (ink >= 0) cur_color = ink;
        if (bold) cur_bold = 1;
        if (italic) cur_italic = 1;
        if (align >= 0) cur_align = align;
    }
    if (block && bg >= 0) {
        fmt_bg_bar[fmt_idx] = (unsigned char)(0x80 | (bg + 1));
        cur_bg = bg;
        bg_count++;
        flush();
        blank();
        bg_band(bg);
    } else if (!block && !tag_is_void(name) && !tag_is(name, "doctype") && bg >= 0) {
        fmt_bg_bar[fmt_idx] = (unsigned char)(bg + 1);
        cur_bg = bg;
        bg_count++;
        add_char('(', bg);
    }
    if (tag_is(name, "a")) {
        if (ink < 0) cur_color = INK_LINK;
    } else if (tag_is(name, "code") || tag_is(name, "kbd")) {
        if (ink < 0) cur_color = INK_WARN;
    } else if (tag_is(name, "strong") || tag_is(name, "b")) {
        cur_bold = 1;
    } else if (tag_is(name, "em") || tag_is(name, "i")) {
        cur_italic = 1;
    } else if (tag_is(name, "font")) {
        char fcol[24] = "";
        attr(body, "color", fcol, sizeof fcol);
        if (fcol[0] != '\0') {
            int fc = color_ink(fcol);
            if (fc >= 0) cur_color = fc;
        }
    }
    sync_ink();

    if (tag_is_heading(name)) {
        flush();
        blank();
        heading = tag_is(name, "h1") ? 3 : 2;
        cur_bold = 1;
        sync_ink();
        prefix_n = 0;
    } else if (tag_is(name, "p") || tag_is(name, "div") ||
               tag_is(name, "section") || tag_is(name, "article") ||
               tag_is(name, "header") || tag_is(name, "main") ||
               tag_is(name, "nav") || tag_is(name, "footer") ||
               tag_is(name, "aside") || tag_is(name, "figure") ||
               tag_is(name, "figcaption")) {
        flush();
        if (margin) blank();
        sync_ink();
    } else if (tag_is(name, "br")) {
        flush();
    } else if (tag_is(name, "hr")) {
        flush();
        blank();
        for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
        flush();
        blank();
    } else if (tag_is(name, "ul") || tag_is(name, "ol")) {
        flush();
        if (list_depth == 0) blank();
        if (list_depth < BR_LIST_MAX) {
            list_ol[list_depth] = tag_is(name, "ol");
            list_no[list_depth] = 1;
            list_depth++;
        }
        in_list = list_depth > 0;
        in_ol = in_list ? list_ol[list_depth - 1] : 0;
    } else if (tag_is(name, "li")) {
        flush();
        int depth = list_depth > 0 ? list_depth - 1 : 0;
        int pn = 0;
        for (int k = 0; k < depth && pn + 4 < (int)sizeof prefix; k++) {
            prefix[pn++] = ' ';
            prefix[pn++] = ' ';
        }
        int is_ol = list_depth > 0 && list_ol[list_depth - 1];
        if (is_ol) {
            int no = list_no[list_depth - 1]++;
            char d[8];
            int dn = 0;
            if (no <= 0) d[dn++] = '0';
            while (no > 0 && dn < 7) { d[dn++] = (char)('0' + no % 10); no /= 10; }
            while (dn > 0 && pn + 3 < (int)sizeof prefix) prefix[pn++] = d[--dn];
            if (pn + 2 < (int)sizeof prefix) { prefix[pn++] = '.'; prefix[pn++] = ' '; }
        } else {
            if (pn + 2 < (int)sizeof prefix) { prefix[pn++] = '-'; prefix[pn++] = ' '; }
        }
        prefix_n = pn;
        sync_ink();
    } else if (tag_is(name, "dl")) {
        flush();
        blank();
    } else if (tag_is(name, "dt")) {
        flush();
        cur_bold = 1;
        sync_ink();
    } else if (tag_is(name, "dd")) {
        flush();
        prefix[0] = ' '; prefix[1] = ' '; prefix[2] = '-'; prefix[3] = ' ';
        prefix_n = 4;
        sync_ink();
    } else if (tag_is(name, "blockquote")) {
        flush();
        in_quote = 1;
        prefix[0] = '>'; prefix[1] = ' '; prefix_n = 2;
        sync_ink();
    } else if (tag_is(name, "pre")) {
        flush();
        blank();
        in_pre = 1;
        sync_ink();
    } else if (tag_is(name, "a")) {
        if (href[0] != '\0') {
            char target[BR_URL_MAX];
            resolve_link(href, target);
            if (video_url[0] == '\0' && has_video_ext(target))
                scopy(video_url, sizeof video_url, target);
            if (link_n < BR_LINK_MAX) {
                scopy(links[link_n], BR_URL_MAX, target);
                add_char('[', INK_LINK);
                add_char((char)('0' + (link_n + 1)), INK_LINK);
                add_char(']', INK_LINK);
                add_char(' ', INK_LINK);
                link_n++;
            }
        }
        sync_ink();
    } else if (tag_is(name, "strong") || tag_is(name, "b")) {
        cur_bold = 1;
        sync_ink();
    } else if (tag_is(name, "em") || tag_is(name, "i")) {
        cur_italic = 1;
        sync_ink();
    } else if (tag_is(name, "span") || tag_is(name, "u") || tag_is(name, "small") ||
               tag_is(name, "mark") || tag_is(name, "s") || tag_is(name, "del")) {
        sync_ink();
    } else if (tag_is(name, "code") || tag_is(name, "kbd")) {
        sync_ink();
    } else if (tag_is(name, "img")) {
        img_count++;
        if (resolved[0] != '\0' && first_img_url[0] == '\0')
            scopy(first_img_url, sizeof first_img_url, resolved);
        add_char('[', INK_DIM);
        add_text(alt[0] != '\0' ? alt : "IMAGE");
        add_char(']', INK_DIM);
        add_char(' ', INK_DIM);
    } else if (tag_is(name, "video")) {
        if (resolved[0] != '\0' && video_url[0] == '\0')
            scopy(video_url, sizeof video_url, resolved);
        add_char('[', INK_LINK);
        add_text("VIDEO");
        add_char(']', INK_LINK);
        add_char(' ', INK_LINK);
    } else if (tag_is(name, "source")) {
        if (resolved[0] != '\0' && video_url[0] == '\0' && has_video_ext(resolved))
            scopy(video_url, sizeof video_url, resolved);
    } else if (tag_is(name, "meta")) {
        char prop[32] = "", content[300] = "";
        attr(body, "property", prop, sizeof prop);
        if (prop[0] == '\0')
            attr(body, "name", prop, sizeof prop);
        attr(body, "content", content, sizeof content);
        if (content[0] != '\0') {
            if ((seq_ci(prop, "description") || seq_ci(prop, "og:description"))
                && meta_desc[0] == '\0')
                scopy(meta_desc, sizeof meta_desc, content);
            else if (seq_ci(prop, "og:title") && og_title[0] == '\0')
                scopy(og_title, sizeof og_title, content);
            else if (seq_ci(prop, "og:image") && first_img_url[0] == '\0'
                     && has_image_ext(content)) {
                resolve_link(content, resolved);
                scopy(first_img_url, sizeof first_img_url, resolved);
            }
        }
    } else if (tag_is(name, "form")) {
        char action[BR_URL_MAX] = "", meth[16] = "";
        attr(body, "action", action, sizeof action);
        attr(body, "method", meth, sizeof meth);
        form_post = starts(meth, "post") || starts(meth, "POST");
        hidden_n = 0;
        field_submit_name[0] = '\0';
        field_submit_value[0] = '\0';
        if (action[0] != '\0')
            resolve_link(action, form_action);
        else
            scopy(form_action, sizeof form_action, current_url);
    } else if (tag_is(name, "input")) {
        char type[16] = "text", iname[24] = "", ph[40] = "", ival[40] = "";
        attr(body, "type", type, sizeof type);
        attr(body, "name", iname, sizeof iname);
        attr(body, "placeholder", ph, sizeof ph);
        attr(body, "value", ival, sizeof ival);
        if (type_is(type, "hidden")) {
            if (iname[0] && hidden_n < BR_HIDDEN_MAX) {
                scopy(hidden_name[hidden_n], 24, iname);
                scopy(hidden_val[hidden_n], BR_FIELD_VAL, ival);
                hidden_n++;
            }
        } else if (type_is(type, "submit") || type_is(type, "button")) {
            if (iname[0] && field_submit_name[0] == '\0') {
                scopy(field_submit_name, 24, iname);
                scopy(field_submit_value, BR_FIELD_VAL, ival[0] ? ival : "Submit");
            }
            add_char('[', INK_LINK);
            add_text(ival[0] ? ival : "Submit");
            add_char(']', INK_LINK);
            add_char(' ', INK_LINK);
        } else if (type_is(type, "reset")) {
            add_char('[', INK_WARN);
            add_text(ival[0] ? ival : "Reset");
            add_char(']', INK_WARN);
            add_char(' ', INK_WARN);
        } else {
            if (field_n < BR_FIELD_MAX) {
                int fi = field_n;
                scopy(field_name[fi], 24, iname[0] ? iname : "field");
                field_password[fi] = type_is(type, "password");
                if (ival[0] != '\0' && field_val[fi][0] == '\0')
                    scopy(field_val[fi], BR_FIELD_VAL, ival);
                add_char('[', fi == field_focus ? INK_LINK : INK_DIM);
                if (field_val[fi][0]) {
                    int k = 0;
                    while (field_val[fi][k] && k < 12) {
                        add_char(field_password[fi] ? '*' : field_val[fi][k], INK_TEXT);
                        k++;
                    }
                    while (k < 12) { add_char(' ', INK_DIM); k++; }
                } else if (ph[0] != '\0') {
                    int k = 0;
                    while (ph[k] && k < 12) { add_char(ph[k], INK_DIM); k++; }
                    while (k < 12) { add_char('_', INK_DIM); k++; }
                } else {
                    for (int i = 0; i < 12; i++) add_char('_', INK_DIM);
                }
                add_char(']', fi == field_focus ? INK_LINK : INK_DIM);
                add_char(' ', INK_DIM);
                field_n++;
            }
        }
    } else if (tag_is(name, "button")) {
        char btype[16] = "", bname[24] = "", bval[40] = "";
        attr(body, "type", btype, sizeof btype);
        attr(body, "name", bname, sizeof bname);
        attr(body, "value", bval, sizeof bval);
        if ((btype[0] == '\0' || type_is(btype, "submit")) && bname[0] &&
            field_submit_name[0] == '\0') {
            scopy(field_submit_name, 24, bname);
            scopy(field_submit_value, BR_FIELD_VAL, bval);
        }
        add_char('[', INK_LINK);
    } else if (tag_is(name, "table")) {
        flush();
        blank();
        for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
        flush();
        in_table = 1;
        table_cell = 0;
        table_row_th = 0;
        table_header_done = 0;
    } else if (tag_is(name, "thead") || tag_is(name, "tbody") || tag_is(name, "tfoot")) {
        if (table_cell) flush();
        table_cell = 0;
        table_row_th = 0;
    } else if (tag_is(name, "caption")) {
        flush();
        if (cur_color < 0) cur_color = INK_WARN;
        cur_bold = 1;
        sync_ink();
    } else if (tag_is(name, "tr")) {
        flush();
        table_cell = 0;
        table_row_th = 0;
    } else if (tag_is(name, "td") || tag_is(name, "th")) {
        if (table_cell) add_text(" - ");
        table_cell = 1;
        if (tag_is(name, "th")) {
            cur_bold = 1;
            table_row_th = 1;
            sync_ink();
        } else {
            sync_ink();
        }
    } else if (tag_is(name, "title")) {
        in_title = 1;
        title[0] = '\0';
    } else if (tag_is(name, "style")) {
        in_style = 1;
    } else if (tag_is(name, "script")) {
        in_script = 1;
    }
    (void)bold;
}

static void close_tag(const char *name)
{
    int idx = fmt_find(name);
    unsigned char marker = idx >= 0 ? fmt_bg_bar[idx] : 0;
    if (tag_is_heading(name)) {
        flush();
        for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
        flush();
        blank();
        heading = 0;
    } else if (tag_is(name, "table")) {
        flush();
        for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
        flush();
        blank();
        in_table = 0;
        table_cell = 0;
        table_row_th = 0;
        prefix_n = 0;
    } else if (tag_is(name, "ul") || tag_is(name, "ol")) {
        flush();
        if (list_depth > 0) list_depth--;
        in_list = list_depth > 0;
        in_ol = in_list ? list_ol[list_depth - 1] : 0;
        if (list_depth == 0) blank();
        prefix_n = 0;
    } else if (tag_is(name, "p") || tag_is(name, "div") ||
               tag_is(name, "section") || tag_is(name, "article") ||
               tag_is(name, "header") || tag_is(name, "main") ||
               tag_is(name, "nav") || tag_is(name, "footer") ||
               tag_is(name, "aside") || tag_is(name, "caption") ||
               tag_is(name, "blockquote") || tag_is(name, "pre") ||
               tag_is(name, "dl") || tag_is(name, "dt") || tag_is(name, "dd") ||
               tag_is(name, "figure") || tag_is(name, "figcaption")) {
        flush();
        if (tag_is(name, "blockquote")) in_quote = 0;
        if (tag_is(name, "pre")) in_pre = 0;
        blank();
        prefix_n = 0;
    } else if (tag_is(name, "li")) {
        flush();
        prefix_n = 0;
    } else if (tag_is(name, "tr")) {
        flush();
        if (table_row_th && !table_header_done) {
            for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
            flush();
            table_header_done = 1;
        }
        table_cell = 0;
        table_row_th = 0;
    } else if (tag_is(name, "thead") || tag_is(name, "tbody") || tag_is(name, "tfoot")) {
        flush();
        table_cell = 0;
        table_row_th = 0;
    } else if (tag_is(name, "button")) {
        add_char(']', INK_LINK);
        add_char(' ', INK_LINK);
    } else if (tag_is(name, "title")) {
        in_title = 0;
    } else if (tag_is(name, "style")) {
        in_style = 0;
    } else if (tag_is(name, "script")) {
        in_script = 0;
    }

    if (marker & 0x80) {
        blank();
        bg_band((marker & 0x7F) - 1);
    } else if (marker) {
        add_char(')', (marker & 0x7F) - 1);
    }
    if (idx >= 0)
        fmt_restore(idx);
    else if (tag_is_block(name)) {
        cur_color = -1;
        cur_bold = cur_italic = 0;
        cur_align = 0;
        sync_ink();
    }
}

static int html_same(const char *a, const char *b)
{
    int i = 0;
    while (a[i] != '\0' && b[i] != '\0') { if (a[i] != b[i]) return 0; i++; }
    return a[i] == b[i];
}

/* Extract <title>, <meta name/property=description/og:...> from the start of
 * a large page. This feeds the reader mode for pages that are too big for the
 * 40 KiB page buffer (source code hosts, news sites, video sites). */
static void head_extract(const char *s, const char *end,
                         char *out_title, int tmax,
                         char *out_desc, int dmax)
{
    const char *p = s;
    int in_title = 0;
    while (p < end && *p != '\0') {
        if (*p != '<') {
            if (in_title) {
                int used = 1;
                unsigned char c = (unsigned char)*p;
                if (c == '&') c = ent(p, &used);
                int n = slen(out_title);
                if (n < tmax - 1 && c >= 32 && c != '\n' && c != '\r')
                    out_title[n] = (char)c, out_title[n + 1] = '\0';
                p += used;
            } else {
                p++;
            }
            continue;
        }
        if (p[1] == '!' && p[2] == '-' && p[3] == '-') {
            const char *e = p + 4;
            while (e < end && *e && !(e[0] == '-' && e[1] == '-' && e[2] == '>'))
                e++;
            p = (e < end && *e) ? e + 3 : end;
            continue;
        }
        char name[20], body[220];
        int closing = 0;
        const char *after = p;
        if (!parse_tag(p, name, sizeof name, body, sizeof body, &closing, &after)) {
            p++;
            continue;
        }
        if (tag_is(name, "title") && !closing) {
            in_title = 1;
        } else if (tag_is(name, "title") && closing) {
            in_title = 0;
        } else if (!closing && tag_is_hidden_block(name)) {
            after = skip_hidden_element(after, end, name);
        } else if (tag_is(name, "meta") && !closing) {
            char prop[32] = "", content[300] = "";
            attr(body, "property", prop, sizeof prop);
            if (prop[0] == '\0') attr(body, "name", prop, sizeof prop);
            attr(body, "content", content, sizeof content);
            if (content[0] != '\0') {
                if ((seq_ci(prop, "description") || seq_ci(prop, "og:description"))
                    && out_desc[0] == '\0')
                    scopy(out_desc, dmax, content);
                else if (seq_ci(prop, "og:title") && out_title[0] == '\0')
                    scopy(out_title, tmax, content);
            }
        }
        p = after;
    }
}

static unsigned app(char *out, unsigned n, const char *s, unsigned cap);
static unsigned app_dec(char *out, unsigned n, unsigned long v, unsigned cap);

static unsigned reader_last_used;
static void log_reader_chunk(unsigned used)
{
    reader_last_used = used;
    char line[96];
    unsigned n = app(line, 0, "browser: reader chunk ", sizeof line);
    n = app_dec(line, n, (unsigned long)(reader_chunk + 1), sizeof line);
    n = app(line, n, "/", sizeof line);
    n = app_dec(line, n, (unsigned long)reader_chunks, sizeof line);
    n = app(line, n, " bytes ", sizeof line);
    n = app_dec(line, n, used, sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static void log_reader_current(void)
{
    if (reader_chunks > 1) log_reader_chunk(reader_last_used);
}

static void reader_render(const char *s, unsigned slen_in,
                          const char *rtitle, const char *rdesc)
{
    nlines = 0; last_blank = 0; line_reset();
    link_n = 0; scroll = 0; tags = 2; heading = 0;
    fmt_n = 0; cur_color = -1; cur_bg = -1; list_depth = 0;
    cur_bold = cur_italic = 0;
    cur_ink_col = INK_TEXT;
    if (rtitle[0]) {
        heading = 2;
        add_text(rtitle); flush(); heading = 0;
        for (int i = 0; i < page_cols; i++) add_char('-', INK_DIM);
        flush(); blank();
    }
    char hdr[80];
    unsigned hn = app(hdr, 0, "MODE LECTURE - CHUNK ", sizeof hdr);
    hn = app_dec(hdr, hn, (unsigned long)(reader_chunk + 1), sizeof hdr);
    hn = app(hdr, hn, "/", sizeof hdr);
    hn = app_dec(hdr, hn, (unsigned long)reader_chunks, sizeof hdr);
    hn = app(hdr, hn, "  [ ] POUR PAGINER", sizeof hdr);
    hdr[hn] = '\0';
    add_text(hdr);
    flush(); blank();
    if (rdesc[0] && reader_chunk == 0) { add_text(rdesc); flush(); blank(); }

    unsigned off = (unsigned)reader_chunk * (unsigned)BR_READER_CHUNK;
    unsigned end = off + (unsigned)BR_READER_CHUNK;
    if (end > slen_in) end = slen_in;
    if (off > slen_in) off = slen_in;
    const char *p = s;
    const char *start = s + off;
    const char *stop = s + end;
    const char *page_end = s + slen_in;
    while (p < stop && *p) {
        if (*p == '<') {
            if (p + 3 < page_end && p[1] == '!' && p[2] == '-' && p[3] == '-') {
                const char *e = p + 4;
                while (e + 2 < page_end &&
                       !(e[0] == '-' && e[1] == '-' && e[2] == '>'))
                    e++;
                p = (e + 2 < page_end) ? e + 3 : page_end;
                continue;
            }
            char name[20], body[120];
            int closing = 0;
            const char *after = p;
            if (!parse_tag(p, name, sizeof name, body, sizeof body, &closing, &after)) {
                if (p >= start && p < stop) add_text("<");
                p++; continue;
            }
            if (!closing && tag_is_hidden_block(name)) {
                /* Skip the whole hidden block across chunk boundaries. */
                p = skip_hidden_element(after, page_end, name);
                continue;
            }
            if (closing && tag_is_hidden_block(name)) {
                p = after;
                continue;
            }
            if (p < start) { p = after; continue; }
            if (tag_is(name, "br")) { flush(); p = after; continue; }
            if (tag_is(name, "li")) { flush(); add_text("- "); p = after; continue; }
            if (tag_is(name, "td") || tag_is(name, "th")) { if (!closing) add_text(" | "); p = after; continue; }
            if (tag_is(name, "p") || tag_is(name, "div") || tag_is(name, "h1") ||
                tag_is(name, "h2") || tag_is(name, "h3") || tag_is(name, "tr") ||
                tag_is(name, "blockquote")) {
                if (closing) { flush(); blank(); }
                p = after; continue;
            }
            p = after; continue;
        }
        int used = 1;
        unsigned char c = (unsigned char)*p;
        if (c == '&') c = ent(p, &used);
        else if (c >= 0x80) c = (unsigned char)utf8_char(p, &used);
        if (p >= start && p < stop) {
            if (p + used > stop) break;
            if (c != '\r') {
                if (c == '\n' || c == '\t') c = ' ';
                char one[2]; one[0] = (char)c; one[1] = '\0';
                add_text(one);
            }
        }
        p += used;
    }
    flush();
    if (nlines == 0 || (nlines == 1 && last_blank)) { add_text("(chunk vide)"); flush(); }
    blank();
    char foot[80];
    unsigned fn = app(foot, 0, "[ ]  CHUNK ", sizeof foot);
    fn = app_dec(foot, fn, (unsigned long)(reader_chunk + 1), sizeof foot);
    fn = app(foot, fn, "/", sizeof foot);
    fn = app_dec(foot, fn, (unsigned long)reader_chunks, sizeof foot);
    fn = app(foot, fn, "  TAILLE ", sizeof foot);
    fn = app_dec(foot, fn, slen_in, sizeof foot);
    fn = app(foot, fn, " OCTETS", sizeof foot);
    foot[fn] = '\0';
    add_text(foot); flush();
    text_lines_n = nlines;
}

static void gfx_new_page_reset(void);

static void render_html(const char *s)
{
    const char *p = s;
    gfx_invalidate();
    fav_page = 0;
    if (s != htmlbuf) page[plen] = '\0';
    nlines = 0;
    last_blank = 0;
    line_reset();
    css_n = 0;
    css_bold_n = css_italic_n = css_color_n = 0;
    bg_count = 0;
    int newpage = (last_html[0] == '\0' || !html_same(s, last_html));
    if (newpage) {
        gfx_new_page_reset();
        for (int i = 0; i < BR_FIELD_MAX; i++) {
            field_val[i][0] = '\0';
            field_password[i] = 0;
        }
        field_focus = 0;
        field_active = 0;
        hidden_n = 0;
        field_submit_name[0] = '\0';
        field_submit_value[0] = '\0';
        reader_chunk = 0;
        reader_chunks = 0;
    }
    link_n = 0;
    field_n = 0;
    scroll = 0;
    in_pre = in_style = in_script = in_title = 0;
    in_quote = in_list = in_ol = in_table = table_cell = 0;
    table_row_th = table_header_done = 0;
    list_depth = 0; fmt_n = 0;
    cur_color = -1; cur_bg = -1; cur_align = 0;
    heading = 0;
    cur_bold = cur_italic = 0; cur_ink_col = INK_TEXT;
    form_post = 0;
    title[0] = '\0';
    tags = 0;
    first_img_url[0] = '\0';
    video_url[0] = '\0';
    form_action[0] = '\0';
    meta_desc[0] = '\0';
    og_title[0] = '\0';
    img_count = 0;
    unsigned slen_in = (unsigned)slen(s);
    const char *rend_end = s + slen_in;
    if (slen_in > 16000 && !github_clean_mode) {
        char ht[BR_TITLE_MAX] = "", hd[300] = "";
        const char *hend = s + (slen_in > 36000 ? 36000 : slen_in);
        head_extract(s, hend, ht, sizeof ht, hd, sizeof hd);
        if (hd[0] || ht[0]) {
            scopy(title, sizeof title, ht);
            scopy(meta_desc, sizeof meta_desc, hd);
            reader_chunks = (int)((slen_in + BR_READER_CHUNK - 1) / BR_READER_CHUNK);
            if (reader_chunks < 1) reader_chunks = 1;
            if (reader_chunk >= reader_chunks) reader_chunk = reader_chunks - 1;
            if (reader_chunk < 0) reader_chunk = 0;
            reader_render(s, slen_in, ht, hd);
            int _ri = 0;
            while (s[_ri] && _ri < BR_LAST_MAX) { last_html[_ri] = s[_ri]; _ri++; }
            last_html[_ri] = '\0';
            last_html_len = (unsigned)_ri;
            last_html_trunc = slen_in > BR_LAST_MAX;
            unsigned off = (unsigned)reader_chunk * (unsigned)BR_READER_CHUNK;
            unsigned used = slen_in > off ? slen_in - off : 0;
            if (used > (unsigned)BR_READER_CHUNK) used = (unsigned)BR_READER_CHUNK;
            reader_last_used = used;
            return;
        }
    }
    if (newpage) { reader_chunks = 0; reader_chunk = 0; }
    int _li = 0;
    while (s[_li] != '\0' && _li < BR_LAST_MAX) { last_html[_li] = s[_li]; _li++; }
    last_html[_li] = '\0';
    last_html_len = (unsigned)_li;
    last_html_trunc = slen_in > BR_LAST_MAX;

    while (*p != '\0') {
        if (*p != '<') {
            if (in_script || in_style) { p++; continue; }
            if (in_title) {
                int used = 1;
                unsigned char c = (unsigned char)*p;
                if (c == '&') c = ent(p, &used);
                else if (c >= 0x80) c = (unsigned char)utf8_char(p, &used);
                int n = slen(title);
                if (n < BR_TITLE_MAX - 1 && c >= 32)
                    title[n] = (char)c, title[n + 1] = '\0';
                p += used;
                continue;
            }
            int used = 1;
            unsigned char c = (unsigned char)*p;
            if (c == '&') {
                c = ent(p, &used);
            } else if (c >= 0x80) {
                c = (unsigned char)utf8_char(p, &used);
            }
            char one[2];
            one[0] = (char)c;
            one[1] = '\0';
            add_text(one);
            p += used;
            continue;
        }

        if (p[1] == '!' && p[2] == '-' && p[3] == '-') {
            const char *e = p + 4;
            while (*e != '\0' && !(e[0] == '-' && e[1] == '-' && e[2] == '>'))
                e++;
            p = (*e != '\0') ? e + 3 : e;
            continue;
        }

        char name[20], body[200];
        int closing = 0;
        const char *after = p;
        if (!parse_tag(p, name, sizeof name, body, sizeof body, &closing, &after)) {
            p++;
            continue;
        }
        tags++;
        if (tag_is(name, "style")) {
            if (!closing) {
                const char *e = find_hidden_close(after, rend_end, name);
                if (e > after) css_parse(after, (int)(e - after));
                p = skip_hidden_element(after, rend_end, name);
            } else {
                p = after;
            }
            continue;
        }
        if (tag_is_hidden_block(name)) {
            if (!closing)
                p = skip_hidden_element(after, rend_end, name);
            else
                p = after;
            continue;
        }

        if (closing)
            close_tag(name);
        else
            open_tag(name, body);
        p = after;
    }
    flush();
    if (nlines == 0) {
        add_text("(page vide)");
        flush();
    }
    text_lines_n = nlines;
}

/* --- screen ----------------------------------------------------------- */

static void f_add(const char *s)
{
    while (*s != '\0' && fn + 1 < BR_FRAME_MAX)
        frame[fn++] = *s++;
}

static void f_ch(char c)
{
    if (fn + 1 < BR_FRAME_MAX)
        frame[fn++] = c;
}

static void f_ink(int ink)
{
    if (fn + 2 < BR_FRAME_MAX) {
        frame[fn++] = 0x1C;
        frame[fn++] = (char)('0' + (ink & 7));
    }
}

static void f_blank(void)
{
    f_ch('\n');
}

/* Scrollbar state for the body rows: a thin track on the right of the text
 * body with a movable thumb.  Disabled while a panel or image is shown. */

static void f_body_line(const struct br_line *l)
{
    int pad = 0;
    if (l->align == 1 && l->len < page_cols)
        pad = (page_cols - l->len) / 2;
    else if (l->align == 2 && l->len < page_cols)
        pad = page_cols - l->len;
    for (int i = 0; i < pad; i++)
        f_ch(' ');
    int last = -1;
    for (int i = 0; i < l->len; i++) {
        if (l->ink[i] != last) {
            f_ink(l->ink[i]);
            last = l->ink[i];
        }
        f_ch(l->text[i]);
    }
    f_ch('\n');
}

static void clip_copy(char *out, int cap, const char *s, int max)
{
    int i = 0;
    while (s[i] != '\0' && i < cap - 1 && i < max)
        out[i] = s[i], i++;
    out[i] = '\0';
}

static void emit_raster(void);

static void f_num(unsigned v)
{
    char d[16];
    int k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    char o[16];
    int j = 0;
    while (k > 0) o[j++] = d[--k];
    o[j] = '\0';
    f_add(o);
}

static unsigned app(char *out, unsigned n, const char *s, unsigned cap);
static unsigned app_dec(char *out, unsigned n, unsigned long v, unsigned cap);
static void cert_badge(char *out, int cap);
static const char *stage_label(int stage);

static void render_fav_bar_row(void)
{
    if (fav_n == 0) {
        f_ink(INK_DIM);
        f_add("AUCUN FAVORI - CTRL+D POUR AJOUTER");
        f_ch('\n');
        return;
    }
    for (int t = 0; t < 4; t++) {
        char slot[16];
        int sn = 0;
        if (t < fav_n) {
            const char *tt = fav_title[t][0] ? fav_title[t] : favs[t];
            slot[sn++] = '[';
            slot[sn++] = (char)('1' + t);
            slot[sn++] = ' ';
            for (int j = 0; j < 10 && tt[j] != '\0'; j++) slot[sn++] = tt[j];
            while (sn < 14) slot[sn++] = ' ';
            slot[sn++] = ']';
            slot[sn] = '\0';
            f_ink(INK_LINK);
        } else {
            for (int j = 0; j < 15; j++) slot[sn++] = ' ';
            slot[sn] = '\0';
            f_ink(INK_DIM);
        }
        f_add(slot);
    }
    f_ch('\n');
}

static void render_dl_body(void)
{
    if (dl_n == 0) {
        f_ink(INK_DIM);
        f_add("AUCUN TELECHARGEMENT");
        f_ch('\n');
        for (int r = 1; r < BR_BODY; r++) f_blank();
        return;
    }
    for (int r = 0; r < BR_BODY; r++) {
        if (r >= dl_n) { f_blank(); continue; }
        f_ink(r == dl_sel ? INK_WARN : INK_TEXT);
        char buf[BR_COLS + 1];
        unsigned bn = 0;
        bn = app(buf, bn, "[", sizeof buf);
        bn = app_dec(buf, bn, (unsigned long)(r + 1), sizeof buf);
        bn = app(buf, bn, "] ", sizeof buf);
        const char *nm = dl_name[r];
        for (int j = 0; nm[j] != '\0' && bn < 22; j++) buf[bn++] = nm[j];
        while (bn < 22) buf[bn++] = ' ';
        char szb[16]; int szn = 0;
        unsigned long sv = dl_size[r];
        if (sv == 0) szb[szn++] = '0';
        else { char t[20]; int ti = 0; while (sv) { t[ti++] = (char)('0' + sv % 10); sv /= 10; } while (ti) szb[szn++] = t[--ti]; }
        for (int j = 0; j < 8 - szn; j++) buf[bn++] = ' ';
        for (int j = 0; j < szn && bn < BR_COLS; j++) buf[bn++] = szb[j];
        bn = app(buf, bn, " o ", sizeof buf);
        const char *dt = dl_date[r][0] ? dl_date[r] : "date inconnue";
        for (int j = 0; dt[j] && bn < 49; j++) buf[bn++] = dt[j];
        while (bn < 50) buf[bn++] = ' ';
        bn = app(buf, bn, "[Ouvrir]", sizeof buf);
        buf[bn] = '\0';
        f_add(buf);
        f_ch('\n');
    }
}

/* Graphical renderer (browser_gfx.c + browser_gfx_ui.c). Placed here so it
 * sees every browser state global, the helpers above and the link resolver. */
static int fetch_sync(const char *url);
static int fetch_url(const char *input, int kind);
static unsigned long read_net_into(unsigned char *buf, unsigned long cap);
static void submit_form(void);
static void download_url(const char *url);
static void browser_play_inline(const char *vurl, const char *aurl);
static void render_screen(void);
static void tab_new(void);
static void tab_close(void);
static void tab_close_at(int t);
static void tab_pin_toggle(int t);
static void toggle_tab_mute(int t);
static void tab_switch(int i);
static void tab_load_in_background(int t);
static void history_page(void);
static void cookie_page(void);
static void cookie_delete_action(int idx);
static void cookie_clear_action(void);
static void cookie_block_action(int on);
static void dl_delete_entry(int idx);
static void reader_toggle(void);
static void fullscreen_toggle(void);
static void browser_reload(void);
static void browser_pointer_map(struct wc_pointer_info *pi);
static int home_esc(char *b, int n, int cap, const char *s);
#include "render/browser_gfx.c"
#include "render/browser_gfx_ui.c"
#include "render/browser_sites.c"

static void render_screen(void)
{
    if (br_bg_load)
        return;                    /* active page stays frozen while a tab loads */
    if (img_mode && img_loaded) {
        fn = 0;
        f_ch('\f');
        f_ink(INK_TAG);
        f_add("WINDCLONE EDGE  IMAGE");
        f_ch('\n');
        f_ink(INK_WARN);
        f_add("PHOTO ");
        f_num((unsigned)img_w);
        f_add("x");
        f_num((unsigned)img_h);
        if (yt_stream[0] != '\0' || video_url[0] != '\0')
            f_add("  ENTREE LIRE  I RETOUR  D DL");
        else
            f_add("  I RETOUR  D TELECHARGER");
        f_ch('\n');
        wc_write(STDOUT_FILENO, frame, fn);
        emit_raster();
        return;
    }
    /* In the graphical renderer the page scroll is in 11 px lines derived
     * from the laid-out page height (g_page_h), not from the text-mode line
     * count. Refresh nlines before clamping so a scroll to a Ctrl+F match far
     * down the page is not cut back to the old text height. */
    if (g_gfx_seen && page_mode && !fav_page && !dl_open && g_page_h > 0) {
        int gl = BR_BODY + (g_page_h > GFX_BODY_H ? (g_page_h - GFX_BODY_H + 10) / 11 : 0);
        if (gl < BR_BODY) gl = BR_BODY;
        nlines = gl;
    }
    int max_scroll = nlines - BR_BODY;
    if (max_scroll < 0) max_scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll < 0) scroll = 0;

    if (gfx_present())
        return;

    fn = 0;
    f_ch('\f');
    /* Visible tab band: four 15-column slots, each showing the page title of
     * one tab and a marker on the active tab.  A click in row 0 selects the
     * slot under the pointer (see browser_pointer_click). */
    for (int t = 0; t < BR_TAB_MAX; t++) {
        if (t < tab_count) {
            const char *tt = tab_title[t][0] != '\0' ? tab_title[t] : "Sans titre";
            f_ink(t == tab_idx ? INK_WARN : INK_TAG);
            char slot[16];
            int sn = 0;
            slot[sn++] = '[';
            slot[sn++] = (char)('1' + t);
            slot[sn++] = tab_muted[t] ? 'M' : (t == tab_idx ? '*' : ' ');
            for (int j = 0; j < 10 && tt[j] != '\0'; j++)
                slot[sn++] = tt[j];
            while (sn < 14) slot[sn++] = ' ';
            slot[sn++] = ']';
            slot[sn] = '\0';
            f_add(slot);
        } else {
            f_ink(INK_DIM);
            f_add("               ");
        }
    }
    f_ch('\n');

    {
        int t = tab_idx;
        f_ink(hist_pos[t] > 0 ? INK_TEXT : INK_DIM);
        f_add("[<]  ");
        f_ink(hist_pos[t] + 1 < hist_n[t] ? INK_TEXT : INK_DIM);
        f_add("[>]  ");
        f_ink(INK_TEXT);
        f_add("[R]   ");
    }
    f_ink(fav_bar ? INK_LINK : INK_DIM);
    f_add("[F]  ");
    f_ink(dl_open ? INK_WARN : INK_TEXT);
    f_add("[D]  ");
    f_ink(fav_page && page_mode ? INK_WARN : INK_LINK);
    f_add("[Favoris] ");
    f_ink(INK_DIM);
    f_add("Z ");
    f_num((unsigned)zoom_pct);
    f_add("% ");
    f_ink(page_mode ? INK_WARN : INK_LINK);
    f_add(page_mode ? "MODE PAGE" : "MODE ADRESSE");
    if (tab_muted[tab_idx]) {
        f_ink(INK_WARN);
        f_add(" SON COUPE");
    }
    f_ch('\n');

    f_ink(INK_DIM);
    f_add("ADRESSE: ");
    f_ink(addr_edit ? INK_TEXT : INK_LINK);
    char a[BR_COLS + 1];
    clip_copy(a, sizeof a, addr, BR_COLS - 14);
    f_add(a);
    int aused = 9 + slen(a);
    if (addr_edit) {
        f_ink(INK_WARN);
        f_ch('_');
        aused++;
    }
    f_ink(INK_DIM);
    while (aused < 56) { f_ch(' '); aused++; }
    f_ink(INK_LINK);
    f_add("[*]");
    f_ch('\n');

    f_ink(INK_DIM);
    {
        char ind[BR_COLS + 1];
        unsigned in = 0;
        if (fetch_done) {
            in = app(ind, in, current_secure ? "HTTPS " : "HTTP ", sizeof ind);
            if (!fetch_ok) {
                in = app(ind, in, "ECHEC ", sizeof ind);
                in = app(ind, in, stage_label(fetch_stage), sizeof ind);
                if (fetch_code > 0) {
                    in = app(ind, in, " ", sizeof ind);
                    in = app_dec(ind, in, (unsigned long)fetch_code, sizeof ind);
                }
            } else {
                in = app_dec(ind, in, (unsigned long)fetch_code, sizeof ind);
            }
            in = app(ind, in, " ", sizeof ind);
            in = app_dec(ind, in, fetch_bytes, sizeof ind);
            in = app(ind, in, "o ", sizeof ind);
            in = app_dec(ind, in, fetch_ms, sizeof ind);
            in = app(ind, in, "ms ", sizeof ind);
            char cb[40];
            cert_badge(cb, sizeof cb);
            in = app(ind, in, cb, sizeof ind);
        } else if (tls[0] != '\0') {
            in = app(ind, in, "HTTPS  ", sizeof ind);
            char t[44];
            clip_copy(t, sizeof t, tls, 42);
            in = app(ind, in, t, sizeof ind);
        } else if (current_secure) {
            in = app(ind, in, "HTTPS  CHIFFRE", sizeof ind);
        } else {
            in = app(ind, in, "HTTP   10.0.2.2:8080", sizeof ind);
        }
        ind[in < BR_COLS ? in : BR_COLS] = '\0';
        f_add(ind);
    }
    f_ch('\n');
    if (fav_bar)
        render_fav_bar_row();
    else {
        for (int i = 0; i < BR_COLS; i++) f_ch('-');
        f_ch('\n');
    }

    if (dl_open) {
        render_dl_body();
    } else {
        for (int r = 0; r < BR_BODY; r++) {
            int i = scroll + r;
            if (i < nlines)
                f_body_line(&lines[i]);
            else
                f_blank();
        }
    }

    f_ink(INK_DIM);
    if (dl_open)
        f_add("TELECHARGEMENTS: CLIC/ENTREE OUVRIR  J/ECHAP FERMER");
    else if (find_open)
        f_add("RECHERCHE: ENTREE SUIVANT  ECHAP FERMER");
    else if (nlines > BR_BODY) {
        /* Compact scrollbar at the end of the help row: thumb '#' moves
         * with the page offset, '-' is the remaining track. */
        f_add("CTRL+T/N/W ONGLET TAB URL R RELOAD I IMG V VIDEO ");
        int track = 8;
        int thumb = (BR_BODY * track) / nlines;
        if (thumb < 1) thumb = 1;
        if (thumb > track) thumb = track;
        int thumb_pos = max_scroll > 0 ? (scroll * (track - thumb)) / max_scroll : 0;
        f_ink(INK_WARN);
        for (int k = 0; k < track; k++)
            f_ch(k >= thumb_pos && k < thumb_pos + thumb ? '-' : '.');
        f_ink(INK_DIM);
    } else
        f_add("CTRL+T/N/W ONGLET  TAB URL  R RELOAD  I IMG  V VIDEO");
    f_ch('\n');
    if (find_open) {
        f_ink(INK_WARN);
        f_add("TROUVER: ");
        f_ink(INK_TEXT);
        f_add(find_query);
        f_ch('_');
        f_ink(INK_DIM);
        f_add("  ");
        f_num((unsigned)find_count);
        f_add(" RESULTAT");
        if (find_count > 1) f_ch('S');
        if (find_count > 0) {
            f_add("  ");
            f_num((unsigned)(find_idx + 1));
            f_add("/");
            f_num((unsigned)find_count);
        }
        f_ch('\n');
    } else if (dl_busy) {
        f_ink(INK_WARN);
        char pl[80];
        dl_progress_text(pl, (int)sizeof pl);
        f_add(pl);
        f_ch('\n');
    } else {
        f_ink(current_secure ? INK_LINK : INK_DIM);
        char s[64];
        int n = 0;
        const char *st = status;
        while (*st != '\0' && n < 56) s[n++] = *st++;
        s[n] = '\0';
        f_add(s);
        f_ch('\n');
    }

    wc_write(STDOUT_FILENO, frame, fn);
}

/* --- find in page ----------------------------------------------------- */

static char lower_c(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/* Re-render the current HTML, then mark every occurrence of the query. The
 * current match is red, the other matches yellow; the scroll follows it. */
static void find_render(void)
{
    int sv = scroll;
    render_html(last_html);
    scroll = sv;
    find_count = 0;
    if (find_len <= 0)
        return;
    for (int li = 0; li < nlines; li++) {
        struct br_line *l = &lines[li];
        int i = 0;
        while (i + find_len <= l->len) {
            int ok = 1;
            for (int j = 0; j < find_len; j++) {
                if (lower_c(l->text[i + j]) != lower_c(find_query[j])) { ok = 0; break; }
            }
            if (ok) {
                for (int j = 0; j < find_len; j++) l->ink[i + j] = (unsigned char)INK_WARN;
                if (find_count < 64) {
                    find_line[find_count] = li;
                    find_col[find_count] = i;
                    find_lenm[find_count] = find_len;
                    find_count++;
                }
                i += find_len;
            } else {
                i++;
            }
        }
    }
    if (find_count <= 0) {
        find_idx = 0;
        return;
    }
    if (find_idx >= find_count) find_idx = 0;
    int li = find_line[find_idx], c = find_col[find_idx], ln = find_lenm[find_idx];
    if (li >= 0 && li < nlines)
        for (int j = 0; j < ln && c + j < lines[li].len; j++)
            lines[li].ink[c + j] = (unsigned char)INK_RED;
    int maxs = nlines - BR_BODY;
    if (maxs < 0) maxs = 0;
    int target = li - BR_BODY / 2;
    if (target < 0) target = 0;
    if (target > maxs) target = maxs;
    scroll = target;
    gfx_find_scroll_current();
}

static void find_log_query(void)
{
    char line[160];
    unsigned n = app(line, 0, "browser: find query ", sizeof line);
    n = app(line, n, find_query, sizeof line);
    n = app(line, n, " matches ", sizeof line);
    n = app_dec(line, n, (unsigned long)find_count, sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static void find_open_box(void)
{
    find_open = 1;
    find_len = 0;
    find_query[0] = '\0';
    find_count = 0;
    find_idx = 0;
    log_str("browser: find open", "");
    render_screen();
}

static void find_close_box(void)
{
    if (!find_open)
        return;
    int sv = scroll;
    find_open = 0;
    find_len = 0;
    find_query[0] = '\0';
    find_count = 0;
    find_idx = 0;
    render_html(last_html);
    scroll = sv;
    log_str("browser: find close", "");
    render_screen();
}

static void find_reset_silent(void)
{
    find_open = 0;
    find_len = 0;
    find_query[0] = '\0';
    find_count = 0;
    find_idx = 0;
}

static void find_next_match(void)
{
    if (find_count <= 0) {
        log_str("browser: find next 0/0", "");
        return;
    }
    find_idx = (find_idx + 1) % find_count;
    find_render();
    char line[120];
    unsigned n = app(line, 0, "browser: find next ", sizeof line);
    n = app_dec(line, n, (unsigned long)(find_idx + 1), sizeof line);
    n = app(line, n, "/", sizeof line);
    n = app_dec(line, n, (unsigned long)find_count, sizeof line);
    n = app(line, n, " line ", sizeof line);
    n = app_dec(line, n, (unsigned long)(find_line[find_idx] + 1), sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    render_screen();
}

/* --- page zoom -------------------------------------------------------- */

static void zoom_apply_pct(int pct)
{
    zoom_pct = pct;
    page_cols = (BR_COLS * 100) / zoom_pct;
    if (page_cols > BR_COLS) page_cols = BR_COLS;
    if (page_cols < 24) page_cols = 24;
}

static int zoom_host_of(const char *url, char *out, int cap)
{
    if (!url || !url[0]) return 0;
    const char *p = url;
    if (p[0] == 'h' && p[1] == 't' && p[2] == 't' && p[3] == 'p') {
        p += (p[4] == 's') ? 5 : 4;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
    }
    int n = 0;
    while (*p && *p != '/' && *p != '?' && *p != '#' && n < cap - 1) {
        char c = *p++;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out[n++] = c;
    }
    out[n] = '\0';
    return n > 0;
}

static int zoom_lookup(const char *host)
{
    for (int i = 0; i < zoom_sites_n; i++)
        if (seq(zoom_sites[i], host)) return zoom_site_pct[i];
    return 0;
}

static void zoom_remember(const char *url, int pct)
{
    char host[64];
    if (!zoom_host_of(url, host, (int)sizeof host)) return;
    int idx = -1;
    for (int i = 0; i < zoom_sites_n; i++)
        if (seq(zoom_sites[i], host)) { idx = i; break; }
    if (idx < 0) {
        if (zoom_sites_n < BR_ZOOM_SITES) {
            idx = zoom_sites_n++;
        } else {
            idx = BR_ZOOM_SITES - 1;
        }
        scopy(zoom_sites[idx], 64, host);
    }
    zoom_site_pct[idx] = pct;
    ini_save();
    char line[160];
    unsigned n = app(line, 0, "browser: zoom site ", sizeof line);
    n = app(line, n, host, sizeof line);
    n = app(line, n, " ", sizeof line);
    n = app_dec(line, n, (unsigned long)pct, sizeof line);
    n = app(line, n, "%\n", sizeof line);
    wc_write(STDOUT_FILENO, line, n);
}

static void zoom_restore_site(const char *url)
{
    char host[64];
    if (!zoom_host_of(url, host, (int)sizeof host)) return;
    int saved = zoom_lookup(host);
    int pct = saved > 0 ? saved : 100;
    zoom_apply_pct(pct);
    if (saved > 0) {
        char line[160];
        unsigned n = app(line, 0, "browser: zoom restored ", sizeof line);
        n = app(line, n, host, sizeof line);
        n = app(line, n, " ", sizeof line);
        n = app_dec(line, n, (unsigned long)pct, sizeof line);
        n = app(line, n, "%\n", sizeof line);
        wc_write(STDOUT_FILENO, line, n);
    }
}

static void zoom_step(int dir)
{
    if (dir == 0) {
        zoom_apply_pct(100);
    } else {
        int idx = 5;
        for (int i = 0; i < BR_ZOOM_LEVELS; i++)
            if (zoom_levels[i] == zoom_pct) { idx = i; break; }
        idx += dir;
        if (idx < 0) idx = 0;
        if (idx >= BR_ZOOM_LEVELS) idx = BR_ZOOM_LEVELS - 1;
        zoom_apply_pct(zoom_levels[idx]);
    }
    if (last_html[0] != '\0') {
        if (find_open && find_len > 0) {
            find_render();
        } else {
            int sv = scroll;
            render_html(last_html);
            scroll = sv;
        }
    }
    char line[80];
    unsigned n = app(line, 0, "browser: zoom ", sizeof line);
    n = app_dec(line, n, (unsigned long)zoom_pct, sizeof line);
    line[n++] = '%';
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    zoom_remember(addr, zoom_pct);
    render_screen();
}

/* --- fetch and load --------------------------------------------------- */

/* Kernel syscall copies require PTE_PRESENT, so a demand-paged mmap buffer
 * must be touched page by page before read(); only the pages actually read
 * get a physical frame. Returns bytes read or -1 on read error. */
static long read_big(int fd, unsigned char *buf, unsigned long cap)
{
    unsigned long n = 0;
    while (n < cap) {
        unsigned long chunk = 4096UL - (n & 4095UL);
        if (chunk > cap - n)
            chunk = cap - n;
        buf[n] = 0;
        long got = wc_read(fd, buf + n, chunk);
        if (got < 0)
            return -1;
        if (got == 0)
            break;
        n += (unsigned long)got;
    }
    return (long)n;
}

static int read_fetched(void)
{
    long fd = wc_open(fetched_src);
    if (fd < 0)
        return -1;
    long got = read_big(fd, (unsigned char *)page, BR_PAGE_MAX);
    if (got < 0) { wc_close(fd); return -2; }
    plen = (unsigned)got;
    wc_close(fd);
    if (cache_reading) {
        unsigned k = 0;
        while (k < plen && k < 64 && page[k] != '\n') k++;
        if (k < plen) {
            unsigned off = k + 1;
            for (unsigned i = off; i < plen; i++) page[i - off] = page[i];
            plen -= off;
        }
        cache_reading = 0;
    }
    page[plen] = '\0';
    return 0;
}

static unsigned app(char *out, unsigned n, const char *s, unsigned cap)
{
    while (*s != '\0' && n + 1 < cap)
        out[n++] = *s++;
    return n;
}

static unsigned app_dec(char *out, unsigned n, unsigned long v, unsigned cap)
{
    char d[24];
    unsigned k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && n + 1 < cap) out[n++] = d[--k];
    return n;
}

static void log_rendered(void)
{
    char line[80];
    unsigned n = 0;
    n = app(line, n, "browser: rendered ", sizeof line);
    n = app_dec(line, n, plen, sizeof line);
    n = app(line, n, " bytes, ", sizeof line);
    n = app_dec(line, n, tags, sizeof line);
    n = app(line, n, " tags, digest 0x", sizeof line);
    static const char hx[] = "0123456789abcdef";
    for (int i = 7; i >= 0 && n + 1 < sizeof line; i--)
        line[n++] = hx[(digest >> (i * 4)) & 0xF];
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static const char *stage_label(int stage)
{
    if (stage == WC_NET_STAGE_DNS) return "DNS";
    if (stage == WC_NET_STAGE_TCP) return "TCP";
    if (stage == WC_NET_STAGE_TLS) return "TLS";
    if (stage == WC_NET_STAGE_CERT) return "CERTIFICAT";
    if (stage == WC_NET_STAGE_HTTP) return "HTTP";
    if (stage == WC_NET_STAGE_OK) return "OK";
    return "RESEAU";
}

static void fetch_result(void)
{
    struct wc_net_status st;
    fetch_done = 0;
    fetch_ok = 0;
    fetch_stage = WC_NET_STAGE_NONE;
    fetch_code = 0;
    fetch_bytes = 0;
    fetch_ms = 0;
    fetch_cert_accepted = 0;
    fetch_http2 = 0;
    fetch_detail[0] = '\0';
    fetch_cert[0] = '\0';
    if (wc_net_status(&st) != 0)
        return;
    fetch_done = st.done;
    fetch_ok = st.ok;
    fetch_stage = st.stage;
    fetch_code = st.http_code;
    fetch_bytes = (unsigned long)st.bytes;
    fetch_ms = (unsigned long)st.duration_ms;
    fetch_cert_accepted = st.cert_accepted;
    fetch_http2 = st.http2;
    scopy(fetch_detail, sizeof fetch_detail, st.detail);
    scopy(fetch_cert, sizeof fetch_cert, st.cert);
}

/* Compact certificate badge for the one-line status indicator. */
static const char *find_sub(const char *h, const char *needle)
{
    for (; *h; h++) {
        int i = 0;
        while (needle[i] && h[i] == needle[i]) i++;
        if (!needle[i]) return h;
    }
    return 0;
}

static void cert_badge(char *out, int cap)
{
    if (!current_secure) {
        scopy(out, cap, "SANS CERTIFICAT");
        return;
    }
    const char *v = find_sub(fetch_cert, "CERT VALIDE");
    if (v != 0 && fetch_cert_accepted) {
        scopy(out, cap, v);
        return;
    }
    if (find_sub(fetch_cert, "CERT REJETEE") != 0 ||
        fetch_stage == WC_NET_STAGE_CERT) {
        scopy(out, cap, "CERT REJETEE");
        return;
    }
    if (fetch_cert[0] != '\0') {
        v = find_sub(fetch_cert, "CERT ");
        scopy(out, cap, v != 0 ? v : "CERT EN ATTENTE");
        return;
    }
    scopy(out, cap, "CERT EN ATTENTE");
}

static void log_fetch_success(const char *url)
{
    char line[420];
    unsigned n = app(line, 0, "browser: url=", sizeof line);
    n = app(line, n, url, sizeof line);
    n = app(line, n, " code=", sizeof line);
    n = app_dec(line, n, (unsigned long)fetch_code, sizeof line);
    n = app(line, n, " bytes=", sizeof line);
    n = app_dec(line, n, fetch_bytes, sizeof line);
    n = app(line, n, " title=", sizeof line);
    n = app(line, n, title[0] ? title : "Sans titre", sizeof line);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);

    char sl[320];
    unsigned sn = app(sl, 0, "browser: status url=", sizeof sl);
    sn = app(sl, sn, url, sizeof sl);
    sn = app(sl, sn, " code=", sizeof sl);
    sn = app_dec(sl, sn, (unsigned long)fetch_code, sizeof sl);
    sn = app(sl, sn, " bytes=", sizeof sl);
    sn = app_dec(sl, sn, fetch_bytes, sizeof sl);
    sn = app(sl, sn, " duration=", sizeof sl);
    sn = app_dec(sl, sn, fetch_ms, sizeof sl);
    sn = app(sl, sn, "ms cert=", sizeof sl);
    if (current_secure) {
        sn = app(sl, sn, fetch_cert[0] ? fetch_cert : "non verifie", sizeof sl);
    } else {
        sn = app(sl, sn, "aucun (http)", sizeof sl);
    }
    sn = app(sl, sn, " stage=", sizeof sl);
    sn = app(sl, sn, stage_label(fetch_stage), sizeof sl);
    sn = app(sl, sn, " http2=", sizeof sl);
    sn = app_dec(sl, sn, (unsigned long)(fetch_http2 ? 1 : 0), sizeof sl);
    sl[sn] = '\n';
    wc_write(STDOUT_FILENO, sl, sn + 1);
}

static void log_cleaned_text(void)
{
    char txt[720];
    int n = 0;
    for (int i = 0; i < nlines && n < (int)sizeof txt - 8; i++) {
        if (lines[i].len <= 0) continue;
        if (n > 0) txt[n++] = ' ';
        for (int j = 0; j < lines[i].len && n < (int)sizeof txt - 8; j++) {
            char c = lines[i].text[j];
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            txt[n++] = c;
        }
    }
    if (n == 0) {
        scopy(txt, sizeof txt, "(page vide)");
        n = slen(txt);
    }
    if (n >= (int)sizeof txt - 8) {
        txt[n++] = '.'; txt[n++] = '.'; txt[n++] = '.';
    }
    txt[n] = '\0';
    char line[800];
    unsigned ln = app(line, 0, "browser: text ", sizeof line);
    ln = app(line, ln, txt, sizeof line);
    line[ln] = '\n';
    wc_write(STDOUT_FILENO, line, ln + 1);

    int maxcol = 0;
    for (int i = 0; i < nlines; i++)
        if (lines[i].len > maxcol) maxcol = lines[i].len;
    char ly[96];
    unsigned lyn = app(ly, 0, "browser: layout lines=", sizeof ly);
    lyn = app_dec(ly, lyn, (unsigned long)nlines, sizeof ly);
    lyn = app(ly, lyn, " cols=", sizeof ly);
    lyn = app_dec(ly, lyn, (unsigned long)maxcol, sizeof ly);
    ly[lyn++] = '\n';
    wc_write(STDOUT_FILENO, ly, lyn);
}

static void log_fetch_failure(const char *url)
{
    char line[560];
    unsigned n = app(line, 0, "browser: fetch failed url=", sizeof line);
    n = app(line, n, url, sizeof line);
    n = app(line, n, " stage=", sizeof line);
    n = app(line, n, stage_label(fetch_stage), sizeof line);
    n = app(line, n, " code=", sizeof line);
    n = app_dec(line, n, (unsigned long)fetch_code, sizeof line);
    n = app(line, n, " bytes=", sizeof line);
    n = app_dec(line, n, fetch_bytes, sizeof line);
    n = app(line, n, " duration=", sizeof line);
    n = app_dec(line, n, fetch_ms, sizeof line);
    n = app(line, n, "ms detail=", sizeof line);
    n = app(line, n, fetch_detail[0] ? fetch_detail : "inconnu", sizeof line);
    if (current_secure && fetch_cert[0] != '\0') {
        n = app(line, n, " cert=", sizeof line);
        n = app(line, n, fetch_cert, sizeof line);
    }
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void log_styles(void)
{
    char line[96];
    unsigned n = app(line, 0, "browser: css rules ", sizeof line);
    n = app_dec(line, n, (unsigned long)css_n, sizeof line);
    n = app(line, n, " bold ", sizeof line);
    n = app_dec(line, n, (unsigned long)css_bold_n, sizeof line);
    n = app(line, n, " italic ", sizeof line);
    n = app_dec(line, n, (unsigned long)css_italic_n, sizeof line);
    n = app(line, n, " colors ", sizeof line);
    n = app_dec(line, n, (unsigned long)css_color_n, sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    char bl[48];
    unsigned bn = app(bl, 0, "browser: backgrounds ", sizeof bl);
    bn = app_dec(bl, bn, (unsigned long)bg_count, sizeof bl);
    bl[bn++] = '\n';
    wc_write(STDOUT_FILENO, bl, bn);
}

static void log_read(void)
{
    char line[80];
    unsigned n = wc_app_str(line, 0, "browser: read ");
    n = wc_app_dec(line, n, plen);
    n = wc_app_str(line, n, " bytes from /net/fetched pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

/* --- network helpers, pictures, downloads, favorites ----------------- */

/* Keys typed while a page is loading are queued: Escape aborts the wait and
 * goes straight to the screen, while any other key is handled once the load
 * stops. The kernel request itself cannot be cancelled, so the browser simply
 * stops waiting for it and discards its result. */
static unsigned char keyq[8];
static int keyq_n;

static void keyq_push(unsigned char c)
{
    if (keyq_n < (int)sizeof keyq)
        keyq[keyq_n++] = c;
}

static int keyq_pop(unsigned char *c)
{
    if (keyq_n <= 0)
        return 0;
    *c = keyq[0];
    for (int i = 1; i < keyq_n; i++)
        keyq[i - 1] = keyq[i];
    keyq_n--;
    return 1;
}

/* 1 when Escape was pressed; an arrow sequence is swallowed as one key. */
static int load_escape_poll(void)
{
    unsigned char c;
    for (int guard = 0; guard < 8; guard++) {
        long got = wc_read_nb(0, &c, 1);
        if (got <= 0)
            break;
        if (c == 27) {
            unsigned char b2;
            long g2 = wc_read_nb(0, &b2, 1);
            if (g2 > 0 && (b2 == '[' || b2 == 'O')) {
                unsigned char b3;
                (void)wc_read_nb(0, &b3, 1);   /* rest of the arrow */
            } else if (g2 > 0) {
                keyq_push(b2);
            }
            return 1;
        }
        keyq_push(c);
    }
    /* The stop button (row 1, columns 13-14) aborts the wait like Escape. */
    {
        struct wc_pointer_info pi;
        if (browser_pointer_poll(&pi) == 0) {
            browser_pointer_map(&pi);
            int hit = 0;
            if (pi.clicked && pi.click_y / 11 == 1 &&
                pi.click_x / 6 >= 13 && pi.click_x / 6 < 15)
                hit = 1;
            if (pi.left && pi.y / 11 == 1 && pi.x / 6 >= 13 && pi.x / 6 < 15)
                hit = 1;
            if (hit) {
                wc_puts("browser: stop click\n");
                return 1;
            }
        }
    }
    return 0;
}

/* 1 = idle, 0 = timeout, -1 = stopped with Escape when allow_stop is set. */
static int wait_net_idle_mode(unsigned max, int allow_stop)
{
    unsigned spins = 0;
    if (allow_stop && load_escape_poll())
        return -1;
    while (wc_net_busy() && spins < max) {
        wc_sched_yield();
        spins++;
        if (allow_stop && (spins & 63u) == 0 && load_escape_poll())
            return -1;
    }
    if (!wc_net_busy())
        return 1;
    if (allow_stop && load_escape_poll())
        return -1;
    return 0;
}

static int wait_net_idle(unsigned max)
{
    return wait_net_idle_mode(max, 0) > 0;
}

/* One synchronous fetch; 0 on success, -1 if refused, -2 on timeout. */
static int fetch_sync(const char *url)
{
    if (!wait_net_idle(200000))
        return -1;
    int secure = starts(url, "https://");
    long r = wc_fetch(url, secure);
    if (r < 0)
        return -1;
    /* 4M sched_yield spins lasted ~6 s under QEMU TCG: a 1.2 MiB local page
     * whose TCP segments are all logged finished 1 s too late (navigateur-lot2).
     * 12M spins give ~18 s of margin without changing the kernel timeout. */
    if (!wait_net_idle(12000000))
        return -2;
    return 0;
}

static unsigned long read_net_into(unsigned char *buf, unsigned long cap)
{
    long fd = wc_open("/net/fetched");
    if (fd < 0)
        return 0;
    long got = read_big(fd, buf, cap);
    wc_close(fd);
    return got > 0 ? (unsigned long)got : 0;
}

/* Read a JSON string field such as "title" or "author_name". */
static int json_str(const char *j, const char *key, char *out, int cap)
{
    char pat[32];
    int pl = 0;
    pat[pl++] = '"';
    for (int i = 0; key[i] && pl < 29; i++) pat[pl++] = key[i];
    pat[pl++] = '"'; pat[pl] = '\0';
    const char *p = j;
    int found = 0;
    while (*p) {
        if (*p == pat[0]) {
            int k = 0;
            while (pat[k] && p[k] == pat[k]) k++;
            if (pat[k] == '\0') { found = 1; break; }
        }
        p++;
    }
    if (!found) return 0;
    p += pl;
    while (*p && *p != ':') p++;
    if (*p != ':') return 0;
    p++;
    while (*p && *p != '"') p++;
    if (*p != '"') return 0;
    p++;
    int n = 0;
    while (*p && *p != '"' && n < cap - 1) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n' || *p == 'r' || *p == 't') out[n++] = ' ';
            else if (*p == 'u') {
                p++;
                for (int k = 0; k < 3 && p[k]; k++) if (p[k + 1]) p++;
                out[n++] = '?';
            } else out[n++] = *p;
            p++;
        } else {
            char c = *p++;
            if (c >= 32) out[n++] = c;
        }
    }
    out[n] = '\0';
    return n;
}

static unsigned h_app(char *out, unsigned n, const char *s, unsigned cap)
{
    while (*s && n + 1 < cap) out[n++] = *s++;
    out[n] = '\0';
    return n;
}

static unsigned h_app_esc(char *out, unsigned n, const char *s, unsigned cap)
{
    while (*s && n + 8 < cap) {
        if (*s == '&') n = h_app(out, n, "&amp;", cap);
        else if (*s == '<') n = h_app(out, n, "&lt;", cap);
        else if (*s == '>') n = h_app(out, n, "&gt;", cap);
        else if (*s == '"') n = h_app(out, n, "&quot;", cap);
        else out[n++] = *s;
        s++;
    }
    out[n] = '\0';
    return n;
}

static int yt_mem_find(const char *h, unsigned start, unsigned end,
                       const char *pat, unsigned *pos)
{
    unsigned pl = (unsigned)slen(pat);
    if (pl == 0 || end < start || end - start < pl) return 0;
    for (unsigned i = start; i + pl <= end; i++) {
        int ok = 1;
        for (unsigned k = 0; k < pl; k++)
            if (h[i + k] != pat[k]) { ok = 0; break; }
        if (ok) { *pos = i; return 1; }
    }
    return 0;
}

/* Parse a JSON string starting at the opening quote h[q] inside [q, end). */
static int yt_json_at(const char *h, unsigned end, unsigned q, char *out,
                      unsigned cap)
{
    unsigned o = 0;
    if (cap == 0 || q >= end || h[q] != '"') return 0;
    unsigned i = q + 1;
    while (i < end && h[i] != '"') {
        unsigned char c = (unsigned char)h[i];
        if (c == '\\' && i + 1 < end) {
            char e = h[i + 1];
            i += 2;
            if (e == 'n' || e == 'r' || e == 't') e = ' ';
            else if (e == 'b' || e == 'f') continue;
            else if (e == 'u' && i + 4 <= end) {
                unsigned cp = 0;
                for (int k = 0; k < 4; k++) {
                    char d = h[i + k];
                    cp <<= 4;
                    if (d >= '0' && d <= '9') cp |= (unsigned)(d - '0');
                    else if (d >= 'a' && d <= 'f') cp |= (unsigned)(d - 'a' + 10);
                    else if (d >= 'A' && d <= 'F') cp |= (unsigned)(d - 'A' + 10);
                    else { cp = '?'; break; }
                }
                i += 4;
                if (cp >= 0x80 && cp <= 0x7FF) {
                    if (o + 2 < cap) {
                        out[o++] = (char)(0xC0 | (cp >> 6));
                        out[o++] = (char)(0x80 | (cp & 63));
                    }
                } else if (cp >= 0x800 && cp <= 0xFFFF) {
                    if (o + 3 < cap) {
                        out[o++] = (char)(0xE0 | (cp >> 12));
                        out[o++] = (char)(0x80 | ((cp >> 6) & 63));
                        out[o++] = (char)(0x80 | (cp & 63));
                    }
                } else if (o + 1 < cap)
                    out[o++] = (char)(cp < 0x80 ? cp : '?');
                continue;
            } else if (e != '"' && e != '\\' && e != '/') e = ' ';
            if (o + 1 < cap) out[o++] = (unsigned char)e < 0x20 ? ' ' : e;
            continue;
        }
        if (i + 1 < end && c == '"') break;
        if (o + 1 < cap) out[o++] = c >= 0x20 ? (char)c : ' ';
        i++;
    }
    out[o] = '\0';
    return i < end && h[i] == '"';
}

static int yt_field_near(const char *h, unsigned start, unsigned end,
                         const char *pat, char *out, unsigned cap)
{
    unsigned pos = 0;
    unsigned pl = (unsigned)slen(pat);
    if (pl == 0) return 0;
    if (!yt_mem_find(h, start, end, pat, &pos)) return 0;
    return yt_json_at(h, end, pos + pl - 1, out, cap);
}

static int yt_valid_id(const char *id)
{
    unsigned n = (unsigned)slen(id);
    if (n != 11) return 0;
    for (unsigned i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

/* Build a clickable grid (thumbnails, titles, channels, /watch?v= links)
 * from YouTube's embedded ytInitialData JSON. Returns 1 when written. */
static int build_youtube_embedded(const char *h, unsigned n)
{
    unsigned rs = 0, re = n;
    unsigned mi = 0;
    if (yt_mem_find(h, 0, n, "ytInitialData", &mi)) {
        rs = mi;
        unsigned se = 0;
        if (yt_mem_find(h, rs, n, "</script>", &se)) re = se;
    }
    static const char *markers[4] = {
        "\"videoRenderer\":{", "\"gridVideoRenderer\":{",
        "\"compactVideoRenderer\":{", "\"playlistVideoRenderer\":{"
    };
    static const char *titles[5] = {
        "\"title\":{\"runs\":[{\"text\":\"",
        "\"title\":{\"simpleText\":\"",
        "\"title\":{\"content\":\"",
        "\"headline\":{\"simpleText\":\"",
        "\"headline\":{\"runs\":[{\"text\":\""
    };
    static const char *chans[7] = {
        "\"ownerText\":{\"runs\":[{\"text\":\"",
        "\"longBylineText\":{\"runs\":[{\"text\":\"",
        "\"shortBylineText\":{\"runs\":[{\"text\":\"",
        "\"channelName\":{\"simpleText\":\"",
        "\"channelName\":{\"content\":\"",
        "\"channelName\":\"",
        "\"metadataParts\":[{\"text\":{\"content\":\""
    };
    char ids[9][12];
    int count = 0;
    unsigned o = 0;
    char yq[80];
    yq[0] = '\0';
    {
        const char *u = current_url;
        for (const char *r = u; r[0]; r++) {
            if (seq_n(r, "search_query=", 13)) {
                const char *q = r + 13;
                int qi = 0;
                while (*q && *q != '&' && *q != '#' && qi < 70) {
                    char ch = *q++;
                    if (ch == '+') ch = ' ';
                    else if (ch == '%' && q[0] && q[1]) {
                        int h1 = q[0], h2 = q[1];
                        int v1 = (h1 >= '0' && h1 <= '9') ? h1 - '0' : (h1 >= 'a' && h1 <= 'f') ? h1 - 'a' + 10 : (h1 >= 'A' && h1 <= 'F') ? h1 - 'A' + 10 : -1;
                        int v2 = (h2 >= '0' && h2 <= '9') ? h2 - '0' : (h2 >= 'a' && h2 <= 'f') ? h2 - 'a' + 10 : (h2 >= 'A' && h2 <= 'F') ? h2 - 'A' + 10 : -1;
                        if (v1 >= 0 && v2 >= 0) { ch = (char)(v1 * 16 + v2); q += 2; }
                    }
                    yq[qi++] = ch;
                }
                yq[qi] = '\0';
                break;
            }
        }
    }
    for (int mk = 0; mk < 4 && count < 9; mk++) {
        unsigned p = rs;
        while (count < 9) {
            unsigned pos = 0;
            if (!yt_mem_find(h, p, re, markers[mk], &pos)) break;
            unsigned ml = (unsigned)slen(markers[mk]);
            unsigned lim = pos + 6000;
            if (lim > re) lim = re;
            unsigned vp = 0;
            char id[16]; id[0] = '\0';
            if (yt_mem_find(h, pos, lim, "\"videoId\":\"", &vp)) {
                unsigned is = vp + 11, ie = is;
                while (ie < lim && ie - is < 12 && h[ie] != '"' && h[ie] != '\\') ie++;
                unsigned il = ie - is;
                if (il < sizeof id) {
                    for (unsigned k = 0; k < il; k++) id[k] = h[is + k];
                    id[il] = '\0';
                }
            }
            p = pos + ml;
            if (!yt_valid_id(id)) continue;
            int dup = 0;
            for (int k = 0; k < count; k++)
                if (seq(ids[k], id)) { dup = 1; break; }
            if (dup) continue;
            unsigned ie = pos + 40;
            {
                unsigned vp2 = 0;
                if (yt_mem_find(h, pos, lim, "\"videoId\":\"", &vp2))
                    ie = vp2 + 11 + (unsigned)slen(id);
            }
            unsigned ce = ie + 5000;
            if (ce > re) ce = re;
            char title[160] = "", chan[96] = "";
            for (int k = 0; k < 5 && !title[0]; k++)
                yt_field_near(h, ie, ce, titles[k], title, sizeof title);
            if (!title[0]) continue;
            for (int k = 0; k < 7 && !chan[0]; k++)
                yt_field_near(h, ie, ce, chans[k], chan, sizeof chan);
            if (!chan[0]) {
                if (mk == 0) continue;
                scopy(chan, sizeof chan, "YouTube");
            }
            scopy(ids[count], sizeof ids[count], id);
            count++;
            if (count == 1) {
                if (yq[0]) {
                    o = h_app(htmlbuf, o, "<html><head><title>YouTube - Recherche: ", sizeof htmlbuf);
                    o = h_app_esc(htmlbuf, o, yq, sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "</title></head><body><h1>YouTube</h1>", sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "<p><a href=\"https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fwww.youtube.com%2F\">Se connecter</a> | <a href=\"https://www.youtube.com/\">Accueil</a></p>", sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "<p>Resultats pour: ", sizeof htmlbuf);
                    o = h_app_esc(htmlbuf, o, yq, sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "</p>", sizeof htmlbuf);
                } else {
                    o = h_app(htmlbuf, o, "<html><head><title>YouTube - Accueil</title></head><body><h1>YouTube</h1>", sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "<p><a href=\"https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fwww.youtube.com%2F\">Se connecter</a> | <a href=\"https://www.youtube.com/results?search_query=trending\">Tendances</a></p>", sizeof htmlbuf);
                    o = h_app(htmlbuf, o, "<p>Videos lues dans ytInitialData:</p>", sizeof htmlbuf);
                }
            }
            o = h_app(htmlbuf, o, "<p><a href=\"/watch?v=", sizeof htmlbuf);
            o = h_app(htmlbuf, o, id, sizeof htmlbuf);
            o = h_app(htmlbuf, o, "\"><img src=\"https://i.ytimg.com/vi/", sizeof htmlbuf);
            o = h_app(htmlbuf, o, id, sizeof htmlbuf);
            o = h_app(htmlbuf, o, "/hqdefault.jpg\" alt=\"Miniature\">", sizeof htmlbuf);
            o = h_app_esc(htmlbuf, o, title, sizeof htmlbuf);
            o = h_app(htmlbuf, o, "</a> - Chaine: ", sizeof htmlbuf);
            o = h_app_esc(htmlbuf, o, chan, sizeof htmlbuf);
            o = h_app(htmlbuf, o, "</p>", sizeof htmlbuf);
        }
    }
    if (count == 0) return 0;
    o = h_app(htmlbuf, o, "</body></html>", sizeof htmlbuf);
    (void)o;
    return 1;
}

/* Look for a directly playable progressive URL in raw page HTML/JSON
 * ("streamingData" style). Returns 1 when a stream was copied to dst. */
static int stream_scan_url(const char *h, unsigned n, char *dst, int cap)
{
    unsigned klen = 7;
    char tmp[BR_URL_MAX];
    int found = 0, saw_sig = 0;
    for (unsigned i = 0; i + klen <= n; i++) {
        if (h[i] == '"' && h[i + 1] == 'u' && h[i + 2] == 'r' && h[i + 3] == 'l'
            && h[i + 4] == '"' && h[i + 5] == ':' && h[i + 6] == '"') {
            unsigned j = i + klen;
            int tn = 0;
            while (j < n && h[j] != '"' && h[j] != '\n' && tn < (int)sizeof tmp - 8) {
                if (h[j] == '\\' && j + 1 < n) {
                    if (h[j + 1] == '/') { tmp[tn++] = '/'; j += 2; continue; }
                    if (h[j + 1] == 'u' && j + 5 < n) {
                        if (h[j + 2] == '0' && h[j + 3] == '0' && h[j + 4] == '2' && h[j + 5] == '6') {
                            tmp[tn++] = '&'; j += 6; continue;
                        }
                        if (h[j + 2] == '0' && h[j + 3] == '0' && h[j + 4] == '3' && h[j + 5] == 'd') {
                            tmp[tn++] = '='; j += 6; continue;
                        }
                        if (h[j + 2] == '0' && h[j + 3] == '0' && h[j + 4] == '3' && h[j + 5] == 'f') {
                            tmp[tn++] = '?'; j += 6; continue;
                        }
                    }
                    j += 2; continue;
                }
                tmp[tn++] = h[j++];
            }
            tmp[tn] = '\0';
            if ((starts(tmp, "http://") || starts(tmp, "https://")) && tn < cap) {
                int ok = 0;
                for (int z = 0; z + 3 < tn; z++) {
                    if (tmp[z] == '.' && (tmp[z + 1] | 32) == 'm' && (tmp[z + 2] | 32) == 'p'
                        && tmp[z + 3] == '4') ok = 1;
                    if (z + 5 < tn && tmp[z] == 'v' && tmp[z + 1] == 'i' && tmp[z + 2] == 'd'
                        && tmp[z + 3] == 'e' && tmp[z + 4] == 'o' && tmp[z + 5] == 'p') ok = 1;
                }
                if (ok) {
                    scopy(dst, cap, tmp);
                    found = 1;
                    break;
                }
            }
            i = j;
        } else if (h[i] == 's' && i + 15 <= n) {
            char pat[16];
            const char *sig = "signatureCipher";
            int k = 0;
            while (sig[k] && k < 15) { pat[k] = sig[k]; k++; }
            int same = 1;
            for (int q = 0; q < 15; q++)
                if (i + (unsigned)q >= n || h[i + (unsigned)q] != pat[q]) { same = 0; break; }
            if (same) saw_sig = 1;
        }
    }
    if (!found && saw_sig) {
        const char *msg = "browser: youtube flux signatureCipher non resolu (dechiffrement JS absent)\n";
        unsigned ml = slen(msg);
        wc_write(STDOUT_FILENO, msg, ml);
    }
    return found;
}

/* --- structured streamingData parser ---------------------------------- */

static int yt_ci_has(const char *hay, const char *needle)
{
    unsigned nl = (unsigned)slen(needle);
    if (nl == 0) return 1;
    for (unsigned i = 0; hay[i]; i++) {
        unsigned k = 0;
        while (k < nl && hay[i + k]) {
            char a = hay[i + k], b = needle[k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            k++;
        }
        if (k == nl) return 1;
    }
    return 0;
}

static int yt_hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* H.264 profiles the embedded decoder can handle: 0x42 baseline and 0x4D main. */
static int yt_avc_profile_ok(const char *codecs)
{
    if (!codecs[0]) return 1; /* synthetic pages without codecs */
    for (unsigned i = 0; codecs[i]; i++) {
        if ((codecs[i] == 'a' || codecs[i] == 'A') &&
            (codecs[i+1] == 'v' || codecs[i+1] == 'V') &&
            (codecs[i+2] == 'c' || codecs[i+2] == 'C') &&
            (codecs[i+3] == '1' || codecs[i+3] == '1') && codecs[i+4] == '.') {
            int hi = yt_hex_val(codecs[i+5]);
            int lo = yt_hex_val(codecs[i+6]);
            if (hi < 0 || lo < 0) return 0;
            int p = (hi << 4) | lo;
            return (p == 0x42 || p == 0x4d);
        }
    }
    return 0;
}

static unsigned yt_j_ws(const char *h, unsigned end, unsigned i)
{
    while (i < end && (h[i] == ' ' || h[i] == '\t' || h[i] == '\n' || h[i] == '\r')) i++;
    return i;
}

static unsigned yt_j_str_end(const char *h, unsigned end, unsigned i)
{
    i++;
    while (i < end) {
        if (h[i] == '\\') { i += 2; continue; }
        if (h[i] == '"') return i + 1;
        i++;
    }
    return end;
}

static unsigned yt_j_obj_end(const char *h, unsigned end, unsigned i)
{
    int depth = 0;
    while (i < end) {
        char c = h[i];
        if (c == '"') { i = yt_j_str_end(h, end, i); continue; }
        if (c == '{') depth++;
        else if (c == '}') { depth--; if (depth == 0) return i + 1; }
        i++;
    }
    return end;
}

static unsigned yt_j_value_end(const char *h, unsigned end, unsigned i)
{
    if (i >= end) return end;
    if (h[i] == '"') return yt_j_str_end(h, end, i);
    if (h[i] == '{' || h[i] == '[') {
        char open = h[i], close = h[i] == '{' ? '}' : ']';
        int depth = 0;
        while (i < end) {
            char c = h[i];
            if (c == '"') { i = yt_j_str_end(h, end, i); continue; }
            if (c == open) depth++;
            else if (c == close) { depth--; if (depth == 0) return i + 1; }
            i++;
        }
        return end;
    }
    while (i < end && h[i] != ',' && h[i] != ']' && h[i] != '}') i++;
    return i;
}

static int yt_obj_str(const char *h, unsigned s, unsigned e, const char *key,
                      char *out, unsigned cap)
{
    unsigned pos = 0;
    if (cap == 0) return 0;
    out[0] = '\0';
    if (!yt_mem_find(h, s, e, key, &pos)) return 0;
    unsigned i = yt_j_ws(h, e, pos + (unsigned)slen(key));
    if (i >= e || h[i] != ':') return 0;
    i = yt_j_ws(h, e, i + 1);
    if (i >= e || h[i] != '"') return 0;
    return yt_json_at(h, e, i, out, cap);
}

static int yt_obj_int(const char *h, unsigned s, unsigned e, const char *key,
                      int *out)
{
    unsigned pos = 0;
    if (!yt_mem_find(h, s, e, key, &pos)) return 0;
    unsigned i = yt_j_ws(h, e, pos + (unsigned)slen(key));
    if (i >= e || h[i] != ':') return 0;
    i = yt_j_ws(h, e, i + 1);
    if (i < e && h[i] == '"') i++;
    int v = 0, any = 0;
    while (i < e && h[i] >= '0' && h[i] <= '9') { v = v * 10 + (h[i] - '0'); i++; any = 1; }
    if (!any) return 0;
    *out = v;
    return 1;
}

static void yt_copy_fmt(struct yt_fmt_sel *d, int itag, int w, int h,
                        int bitrate, long clen, const char *quality, const char *mime,
                        const char *codecs, const char *url)
{
    d->valid = 1;
    d->itag = itag; d->w = w; d->h = h; d->bitrate = bitrate; d->clen = clen;
    scopy(d->quality, sizeof d->quality, quality);
    scopy(d->mime, sizeof d->mime, mime);
    scopy(d->codecs, sizeof d->codecs, codecs);
    scopy(d->url, sizeof d->url, url);
}

static void yt_clear_fmt(struct yt_fmt_sel *d)
{
    d->valid = 0; d->itag = 0; d->w = 0; d->h = 0; d->bitrate = 0; d->clen = 0;
    d->quality[0] = '\0'; d->mime[0] = '\0'; d->codecs[0] = '\0'; d->url[0] = '\0';
}

static void yt_log_fmt(const char *which, const struct yt_fmt_sel *f, const char *source)
{
    char lb[384];
    unsigned n = 0;
    n = app(lb, n, "browser: yt format chosen ", sizeof lb);
    n = app(lb, n, which, sizeof lb);
    n = app(lb, n, " itag=", sizeof lb);
    n = app_dec(lb, n, (unsigned long)f->itag, sizeof lb);
    n = app(lb, n, " mime=", sizeof lb);
    n = app(lb, n, f->mime, sizeof lb);
    n = app(lb, n, " codecs=", sizeof lb);
    n = app(lb, n, f->codecs[0] ? f->codecs : "(absent)", sizeof lb);
    if (f->quality[0]) {
        n = app(lb, n, " quality=", sizeof lb);
        n = app(lb, n, f->quality, sizeof lb);
    }
    if (f->w > 0 && f->h > 0) {
        n = app(lb, n, " size=", sizeof lb);
        n = app_dec(lb, n, (unsigned long)f->w, sizeof lb);
        lb[n++] = 'x';
        n = app_dec(lb, n, (unsigned long)f->h, sizeof lb);
    }
    if (f->bitrate > 0) {
        n = app(lb, n, " bitrate=", sizeof lb);
        n = app_dec(lb, n, (unsigned long)f->bitrate, sizeof lb);
    }
    if (f->clen > 0) {
        n = app(lb, n, " bytes=", sizeof lb);
        n = app_dec(lb, n, (unsigned long)f->clen, sizeof lb);
    }
    n = app(lb, n, " source=", sizeof lb);
    n = app(lb, n, source, sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
}

static void yt_qv_add(const struct yt_fmt_sel *f)
{
    for (int i = 0; i < yt_qv_n; i++) {
        if (yt_qv[i].itag == f->itag) {
            scopy(yt_qv[i].url, YT_URL_MAX, f->url);
            return;
        }
    }
    int slot = -1;
    if (yt_qv_n < YT_Q_MAX) slot = yt_qv_n++;
    else {
        slot = 0;
        for (int i = 1; i < yt_qv_n; i++)
            if (yt_qv[i].h < yt_qv[slot].h) slot = i;
        if (yt_qv[slot].h >= f->h) return;
    }
    yt_qv[slot].itag = f->itag;
    yt_qv[slot].w = f->w;
    yt_qv[slot].h = f->h;
    scopy(yt_qv[slot].quality, sizeof yt_qv[slot].quality, f->quality[0] ? f->quality : "?");
    scopy(yt_qv[slot].codecs, sizeof yt_qv[slot].codecs, f->codecs);
    scopy(yt_qv[slot].url, sizeof yt_qv[slot].url, f->url);
}

static void yt_qv_sort(void)
{
    for (int i = 0; i < yt_qv_n; i++)
        for (int j = i + 1; j < yt_qv_n; j++)
            if (yt_qv[j].h > yt_qv[i].h) {
                struct yt_q_ent t = yt_qv[i]; yt_qv[i] = yt_qv[j]; yt_qv[j] = t;
            }
}

/* Choisit, parmi les formats que le decodeur sait lire (H.264 baseline/main
 * <= 480p + AAC-LC), le meilleur qui respecte la limite demandee. */
static int yt_apply_quality(const char *source)
{
    if (yt_qv_n <= 0 || !yt_c_aud.valid)
        return 0;
    yt_qv_sort();
    int best = -1;
    for (int i = 0; i < yt_qv_n; i++) {
        if (yt_quality_cap == 0 || yt_qv[i].h <= yt_quality_cap) { best = i; break; }
    }
    if (best < 0) best = yt_qv_n - 1;
    scopy(yt_c_av.url, sizeof yt_c_av.url, yt_qv[best].url);
    yt_c_av.valid = 1;
    yt_c_av.itag = yt_qv[best].itag;
    yt_c_av.w = yt_qv[best].w;
    yt_c_av.h = yt_qv[best].h;
    scopy(yt_c_av.quality, sizeof yt_c_av.quality, yt_qv[best].quality);
    scopy(yt_c_av.codecs, sizeof yt_c_av.codecs, yt_qv[best].codecs);
    yt_sel_kind = 2;
    yt_sel_v = yt_c_av;
    yt_sel_a = yt_c_aud;
    scopy(yt_stream, sizeof yt_stream, yt_c_av.url);
    scopy(yt_video_url, sizeof yt_video_url, yt_c_av.url);
    scopy(yt_audio_url, sizeof yt_audio_url, yt_c_aud.url);
    {
        char lb[192];
        unsigned n = app(lb, 0, "browser: yt qualite choisie ", sizeof lb);
        n = app(lb, n, yt_qv[best].quality, sizeof lb);
        n = app(lb, n, " itag=", sizeof lb);
        n = app_dec(lb, n, (unsigned long)yt_qv[best].itag, sizeof lb);
        n = app(lb, n, " (decodeur H.264 baseline/main <=480p, limite=", sizeof lb);
        n = app_dec(lb, n, (unsigned long)yt_quality_cap, sizeof lb);
        n = app(lb, n, "p) source=", sizeof lb);
        n = app(lb, n, source ? source : "page", sizeof lb);
        lb[n++] = '\n';
        wc_write(STDOUT_FILENO, lb, n);
    }
    return 1;
}
static void yt_note_format(const char *h, unsigned s, unsigned e, int adaptive,
                           int *cnt, int *urls, int *sigs)
{
    char mimefull[160] = "", quality[40] = "", direct[YT_URL_MAX] = "";
    int itag = 0, w = 0, hh = 0, bitrate = 0, clen_i = 0;
    yt_obj_str(h, s, e, "\"mimeType\"", mimefull, sizeof mimefull);
    yt_obj_str(h, s, e, "\"qualityLabel\"", quality, sizeof quality);
    yt_obj_int(h, s, e, "\"itag\"", &itag);
    yt_obj_int(h, s, e, "\"width\"", &w);
    yt_obj_int(h, s, e, "\"height\"", &hh);
    yt_obj_int(h, s, e, "\"bitrate\"", &bitrate);
    yt_obj_int(h, s, e, "\"contentLength\"", &clen_i);
    long clen = clen_i > 0 ? (long)clen_i : 0;
    int has_url = yt_obj_str(h, s, e, "\"url\"", direct, sizeof direct) &&
                  (starts(direct, "http://") || starts(direct, "https://"));
    int has_sig = 0;
    unsigned p = 0;
    if (yt_mem_find(h, s, e, "\"signatureCipher\"", &p) ||
        yt_mem_find(h, s, e, "\"cipher\"", &p)) has_sig = 1;
    if (adaptive) (*cnt)++; else (*cnt)++;
    if (has_url) (*urls)++;
    if (has_sig) (*sigs)++;
    if (!has_url) return;

    /* Split "video/mp4; codecs=\"avc1..., mp4a...\"" into base mime + codecs. */
    char mime[64] = "", codecs[96] = "";
    unsigned ml = 0;
    while (mimefull[ml] && mimefull[ml] != ';' && ml + 1 < sizeof mime)
        { mime[ml] = mimefull[ml]; ml++; }
    mime[ml] = '\0';
    for (unsigned i = 0; mimefull[i]; i++) {
        if ((mimefull[i] == 'c' || mimefull[i] == 'C') &&
            yt_ci_has(mimefull + i, "codecs=\"") &&
            i + 8 <= (unsigned)slen(mimefull)) {
            unsigned k = i + 8, o = 0;
            while (mimefull[k] && mimefull[k] != '"' && o + 1 < sizeof codecs)
                codecs[o++] = mimefull[k++];
            codecs[o] = '\0';
            break;
        }
    }

    if (starts(mime, "video/mp4")) {
        if (!yt_avc_profile_ok(codecs)) {
            if (codecs[0] && !yt_unsup[0]) scopy(yt_unsup, sizeof yt_unsup, codecs);
            return;
        }
        if (!codecs[0] || yt_ci_has(codecs, "mp4a.40.2")) {
            /* Progressive streams have no contentLength in some responses:
             * estimate their byte size from bitrate and video duration. */
            if (clen == 0 && bitrate > 0 && yt_duration_s > 0)
                clen = (long)bitrate * (long)yt_duration_s / 8L;
            if (clen > YT_STREAM_MAX) return;
            int area = w * hh;
            int best = yt_c_prog.valid ? yt_c_prog.w * yt_c_prog.h : -1;
            if (!yt_c_prog.valid || area > best ||
                (area == best && bitrate > yt_c_prog.bitrate))
                yt_copy_fmt(&yt_c_prog, itag, w, hh, bitrate, clen, quality, mime, codecs, direct);
        } else if (w > 0 && hh > 0 && w <= 854 && hh <= 480) {
            /* Candidate separate video stream; the player only fits small
             * resolutions in its fixed h264bsd heap and 640x480 RGB surface. */
            if (clen > YT_STREAM_MAX) return;
            int area = w * hh;
            int best = yt_c_av.valid ? yt_c_av.w * yt_c_av.h : -1;
            if (!yt_c_av.valid || area > best ||
                (area == best && bitrate > yt_c_av.bitrate))
                yt_copy_fmt(&yt_c_av, itag, w, hh, bitrate, clen, quality, mime, codecs, direct);
            if (adaptive) {
                struct yt_fmt_sel q;
                yt_copy_fmt(&q, itag, w, hh, bitrate, clen, quality, mime, codecs, direct);
                yt_qv_add(&q);
            }
        }
    } else if (starts(mime, "video/") && codecs[0] && !yt_unsup[0]) {
        scopy(yt_unsup, sizeof yt_unsup, codecs);
    } else if (starts(mime, "audio/mp4")) {
        if (yt_ci_has(codecs, "mp4a.40.2") && clen <= YT_STREAM_MAX) {
            if (!yt_c_aud.valid || bitrate > yt_c_aud.bitrate)
                yt_copy_fmt(&yt_c_aud, itag, 0, 0, bitrate, clen, quality, mime, codecs, direct);
        }
    }
}

static void yt_parse_array(const char *h, unsigned s, unsigned e, const char *key,
                           int adaptive, int *cnt, int *urls, int *sigs)
{
    unsigned pos = 0;
    if (!yt_mem_find(h, s, e, key, &pos)) return;
    unsigned i = yt_j_ws(h, e, pos + (unsigned)slen(key));
    if (i >= e || h[i] != ':') return;
    i = yt_j_ws(h, e, i + 1);
    if (i >= e || h[i] != '[') return;
    i++;
    while (i < e) {
        i = yt_j_ws(h, e, i);
        if (i >= e) break;
        if (h[i] == ']') break;
        if (h[i] == ',') { i++; continue; }
        if (h[i] == '{') {
            unsigned oe = yt_j_obj_end(h, e, i);
            yt_note_format(h, i, oe, adaptive, cnt, urls, sigs);
            i = oe;
        } else {
            i = yt_j_value_end(h, e, i);
            if (i < e) i++;
        }
    }
}

/* Parse streamingData (formats + adaptiveFormats) and select the best format
 * the player supports. Returns 1 when a playable stream was selected. */
static int yt_parse_streaming(const char *h, unsigned n, const char *source)
{
    yt_clear_fmt(&yt_c_prog); yt_clear_fmt(&yt_c_av); yt_clear_fmt(&yt_c_aud);
    yt_qv_n = 0; yt_unsup[0] = '\0';
    yt_duration_s = 0;
    yt_obj_int(h, 0, n, "\"lengthSeconds\"", &yt_duration_s);
    unsigned sd = 0;
    if (!yt_mem_find(h, 0, n, "\"streamingData\"", &sd)) {
        unsigned sigp = 0;
        if (yt_mem_find(h, 0, n, "\"signatureCipher\"", &sigp)) {
            const char *m = "browser: yt signatureCipher exige par YouTube (dechiffrement JS absent)\n";
            wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
        } else if (source[0] == 'i') {
            const char *m = "browser: yt innertube sans streamingData (verification ou restriction)\n";
            wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
        }
        return 0;
    }
    unsigned se = n;
    unsigned script_end = 0;
    if (yt_mem_find(h, sd, n, "</script>", &script_end)) se = script_end;
    int nf = 0, na = 0, urls = 0, sigs = 0;
    yt_parse_array(h, sd, se, "\"formats\"", 0, &nf, &urls, &sigs);
    yt_parse_array(h, sd, se, "\"adaptiveFormats\"", 1, &na, &urls, &sigs);
    {
        char lb[192];
        unsigned k = app(lb, 0, "browser: yt streamingData source=", sizeof lb);
        k = app(lb, k, source, sizeof lb);
        k = app(lb, k, " formats=", sizeof lb);
        k = app_dec(lb, k, (unsigned long)nf, sizeof lb);
        k = app(lb, k, " adaptive=", sizeof lb);
        k = app_dec(lb, k, (unsigned long)na, sizeof lb);
        k = app(lb, k, " direct=", sizeof lb);
        k = app_dec(lb, k, (unsigned long)urls, sizeof lb);
        k = app(lb, k, " signatureCipher=", sizeof lb);
        k = app_dec(lb, k, (unsigned long)sigs, sizeof lb);
        lb[k++] = '\n';
        wc_write(STDOUT_FILENO, lb, k);
    }

    int have_prog = yt_c_prog.valid;
    int have_sep = yt_c_av.valid && yt_c_aud.valid;
    int kind = 0;
    if (have_prog && have_sep) {
        int pa = yt_c_prog.w * yt_c_prog.h;
        int va = yt_c_av.w * yt_c_av.h;
        kind = (va > pa) ? 2 : 1;
    } else if (have_sep) {
        kind = 2;
    } else if (have_prog) {
        kind = 1;
    }

    if (have_sep && yt_qv_n > 0) {
        yt_qv_sort();
        {
            char lb[512];
            unsigned k = app(lb, 0, "browser: yt qualites decodeur:", sizeof lb);
            for (int qi = 0; qi < yt_qv_n; qi++) {
                k = app(lb, k, " ", sizeof lb);
                k = app(lb, k, yt_qv[qi].quality, sizeof lb);
                k = app(lb, k, "(itag=", sizeof lb);
                k = app_dec(lb, k, (unsigned long)yt_qv[qi].itag, sizeof lb);
                k = app(lb, k, ")", sizeof lb);
            }
            lb[k++] = '\n';
            wc_write(STDOUT_FILENO, lb, k);
        }
    }
    if (!kind) {
        if (sigs > 0) {
            const char *m = "browser: yt signatureCipher exige par YouTube (dechiffrement JS absent)\n";
            wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
        } else if (urls > 0) {
            const char *m = "browser: yt decodeur absent: AV1/VP9 non supportes; repli H.264 ou audio\n";
            wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
        }
        if (yt_c_aud.valid) {
            char lb[160];
            unsigned k = app(lb, 0, "browser: yt repli audio seul: AAC-LC itag=", sizeof lb);
            k = app_dec(lb, k, (unsigned long)yt_c_aud.itag, sizeof lb);
            lb[k++] = '\n';
            wc_write(STDOUT_FILENO, lb, k);
        }
        return 0;
    }

    if (kind == 1) {
        yt_sel_kind = 1;
        yt_sel_v = yt_c_prog;
        yt_sel_a.valid = 0;
        scopy(yt_stream, sizeof yt_stream, yt_c_prog.url);
        scopy(yt_video_url, sizeof yt_video_url, yt_c_prog.url);
        yt_audio_url[0] = '\0';
        yt_log_fmt("video+audio", &yt_sel_v, source);
        say_url("browser: stream ", yt_stream);
    } else {
        if (yt_qv_n > 0) yt_apply_quality(source);
        else {
            yt_sel_kind = 2;
            yt_sel_v = yt_c_av;
            yt_sel_a = yt_c_aud;
            scopy(yt_stream, sizeof yt_stream, yt_c_av.url);
            scopy(yt_video_url, sizeof yt_video_url, yt_c_av.url);
            scopy(yt_audio_url, sizeof yt_audio_url, yt_c_aud.url);
        }
        yt_log_fmt("video", &yt_sel_v, source);
        yt_log_fmt("audio", &yt_sel_a, source);
        const char *m = "browser: yt flux separes: video + audio lus; audio ~3s max\n";
        wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
        say_url("browser: stream ", yt_video_url);
        say_url("browser: audio stream ", yt_audio_url);
    }
    return 1;
}

static void resolve_stream_from_html(const char *h, unsigned n)
{
    unsigned pi = 0;
    if ((yt_mem_find(h, 0, n, "ytInitialPlayerResponse = {", &pi) ||
         yt_mem_find(h, 0, n, "\"ytInitialPlayerResponse\":{", &pi)) &&
        yt_mem_find(h, pi, n, "\"streamingData\"", &pi)) {
        const char *em = "browser: embedded ytInitialPlayerResponse\n";
        wc_write(STDOUT_FILENO, em, (unsigned)slen(em));
    }
    yt_parse_streaming(h, n, "page");
}

/* Build a readable page from YouTube's oEmbed JSON plus any resolved stream. */
static void build_youtube_html(const char *json, const char *vid)
{
    char t[120] = "", a[80] = "";
    if (json && json[0]) {
        json_str(json, "title", t, sizeof t);
        json_str(json, "author_name", a, sizeof a);
        if (t[0] != '\0') scopy(yt_last_title, sizeof yt_last_title, t);
        if (a[0] != '\0') scopy(yt_last_author, sizeof yt_last_author, a);
        if (vid && vid[0]) scopy(yt_last_vid, sizeof yt_last_vid, vid);
    }
    if (t[0] == '\0') scopy(t, sizeof t, yt_last_title[0] ? yt_last_title : "Video YouTube");
    if (a[0] == '\0') scopy(a, sizeof a, yt_last_author[0] ? yt_last_author : "");
    if ((!vid || vid[0] == '\0') && yt_last_vid[0]) vid = yt_last_vid;
    if (!vid) vid = "";
    unsigned n = 0;
    n = h_app(htmlbuf, n, "<html><head><title>", sizeof htmlbuf);
    n = h_app_esc(htmlbuf, n, t, sizeof htmlbuf);
    n = h_app(htmlbuf, n, "</title></head><body><h1>YouTube</h1>", sizeof htmlbuf);
    n = h_app(htmlbuf, n, "<p><a href=\"https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fwww.youtube.com%2F\">Se connecter</a></p><h2>", sizeof htmlbuf);
    n = h_app_esc(htmlbuf, n, t, sizeof htmlbuf);
    n = h_app(htmlbuf, n, "</h2><p>Chaine: ", sizeof htmlbuf);
    n = h_app_esc(htmlbuf, n, a, sizeof htmlbuf);
    n = h_app(htmlbuf, n, "</p><p>Video ID: ", sizeof htmlbuf);
    n = h_app_esc(htmlbuf, n, vid, sizeof htmlbuf);
    n = h_app(htmlbuf, n, "</p><hr><p>Page reelle youtube.com tentee; titre et auteur lus par oEmbed HTTPS.</p>", sizeof htmlbuf);
    if (yt_sel_kind) {
        n = h_app(htmlbuf, n, "<p>Format retenu: itag=", sizeof htmlbuf);
        { char nb[16]; unsigned nl = 0; int v = yt_sel_v.itag; if (v == 0) nb[nl++] = '0'; while (v > 0 && nl < sizeof nb) { nb[nl++] = (char)('0' + v % 10); v /= 10; } while (nl > 0 && n + 2 < sizeof htmlbuf) htmlbuf[n++] = nb[--nl]; }
        n = h_app(htmlbuf, n, " ", sizeof htmlbuf);
        n = h_app_esc(htmlbuf, n, yt_sel_v.mime, sizeof htmlbuf);
        n = h_app(htmlbuf, n, " codecs=", sizeof htmlbuf);
        n = h_app_esc(htmlbuf, n, yt_sel_v.codecs[0] ? yt_sel_v.codecs : "?", sizeof htmlbuf);
        if (yt_sel_kind == 2) {
            n = h_app(htmlbuf, n, " + audio itag=", sizeof htmlbuf);
            { char nb[16]; unsigned nl = 0; int v = yt_sel_a.itag; if (v == 0) nb[nl++] = '0'; while (v > 0 && nl < sizeof nb) { nb[nl++] = (char)('0' + v % 10); v /= 10; } while (nl > 0 && n + 2 < sizeof htmlbuf) htmlbuf[n++] = nb[--nl]; }
            n = h_app(htmlbuf, n, " (flux separes, audio ~3s max, synchro non garantie)", sizeof htmlbuf);
        } else {
            n = h_app(htmlbuf, n, " (progressif video+audio)", sizeof htmlbuf);
        }
        n = h_app(htmlbuf, n, "</p>", sizeof htmlbuf);
    }
    if (yt_qv_n > 0) {
        n = h_app(htmlbuf, n, "<p>Qualite limitee au decodeur (H.264 + AAC-LC): <a href=\"ytq:0\">Auto</a>", sizeof htmlbuf);
        for (int qi = 0; qi < yt_qv_n; qi++) {
            n = h_app(htmlbuf, n, " | <a href=\"ytq:", sizeof htmlbuf);
            { char nb[16]; int v = yt_qv[qi].h, nl = 0; if (v == 0) nb[nl++] = '0';
              while (v > 0 && nl < 15) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
              while (nl > 0 && n + 2 < sizeof htmlbuf) htmlbuf[n++] = nb[--nl]; }
            n = h_app(htmlbuf, n, "\">", sizeof htmlbuf);
            n = h_app_esc(htmlbuf, n, yt_qv[qi].quality, sizeof htmlbuf);
            n = h_app(htmlbuf, n, " (itag=", sizeof htmlbuf);
            { char nb[16]; int v = yt_qv[qi].itag, nl = 0; if (v == 0) nb[nl++] = '0';
              while (v > 0 && nl < 15) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
              while (nl > 0 && n + 2 < sizeof htmlbuf) htmlbuf[n++] = nb[--nl]; }
            n = h_app(htmlbuf, n, ")</a>", sizeof htmlbuf);
        }
        n = h_app(htmlbuf, n, "</p>", sizeof htmlbuf);
    }
    if (yt_sel_kind == 0 && yt_unsup[0]) {
        n = h_app(htmlbuf, n, "<p>Decodeur absent pour ", sizeof htmlbuf);
        n = h_app_esc(htmlbuf, n, yt_unsup, sizeof htmlbuf);
        n = h_app(htmlbuf, n, ": repli conseille, qualite H.264 inferieure ou audio seul AAC-LC.</p>", sizeof htmlbuf);
    }
    n = h_app(htmlbuf, n, "<p><img src=\"http://img.youtube.com/vi/", sizeof htmlbuf);
    n = h_app(htmlbuf, n, vid, sizeof htmlbuf);
    n = h_app(htmlbuf, n, "/hqdefault.jpg\" alt=\"Miniature YouTube\"></p>", sizeof htmlbuf);
    if (yt_video_url[0]) {
        n = h_app(htmlbuf, n, "<p>FLUX DIRECT RESOLU: ", sizeof htmlbuf);
        n = h_app_esc(htmlbuf, n, yt_video_url, sizeof htmlbuf);
        if (yt_audio_url[0])
            n = h_app(htmlbuf, n, "</p><p>Audio separe resolu. Appuyez sur Entree pour lire video + audio.</p>", sizeof htmlbuf);
        else
            n = h_app(htmlbuf, n, "</p><p>Appuyez sur Entree pour lire la video.</p>", sizeof htmlbuf);
    } else if (yt_sel_kind == 0 && yt_stream[0]) {
        n = h_app(htmlbuf, n, "<p>FLUX DIRECT RESOLU: ", sizeof htmlbuf);
        n = h_app_esc(htmlbuf, n, yt_stream, sizeof htmlbuf);
        n = h_app(htmlbuf, n, "</p><p>Appuyez sur Entree pour lire la video.</p>", sizeof htmlbuf);
    } else {
        n = h_app(htmlbuf, n, "<p>Flux YouTube: signatureCipher ou page tronquee; dechiffrement JavaScript absent. V signale le blocage.</p>", sizeof htmlbuf);
    }
    n = h_app(htmlbuf, n, "</body></html>", sizeof htmlbuf);
    (void)n;
}

static void log_yt_real(unsigned long n, int ok)
{
    char line[96];
    unsigned k = wc_app_str(line, 0, "browser: youtube real page ");
    if (ok) {
        k = wc_app_dec(line, k, n);
        k = wc_app_str(line, k, " bytes");
    } else {
        k = wc_app_str(line, k, "failed");
    }
    line[k++] = '\n';
    wc_write(STDOUT_FILENO, line, k);
}

static const char *hexdig(unsigned v)
{
    static const char d[] = "0123456789abcdef";
    return &d[v & 0xF];
}

static void emit_raster(void)
{
    char hdr[10];
    unsigned hn;
    if (img_w > 255 || img_h > 255) {
        hdr[0] = 0x1E; hdr[1] = 'S';
        hdr[2] = *hexdig((unsigned)img_w >> 12); hdr[3] = *hexdig((unsigned)img_w >> 8);
        hdr[4] = *hexdig((unsigned)img_w >> 4);  hdr[5] = *hexdig((unsigned)img_w);
        hdr[6] = *hexdig((unsigned)img_h >> 12); hdr[7] = *hexdig((unsigned)img_h >> 8);
        hdr[8] = *hexdig((unsigned)img_h >> 4);  hdr[9] = *hexdig((unsigned)img_h);
        hn = 10;
    } else {
        hdr[0] = 0x1E; hdr[1] = 'R';
        hdr[2] = *hexdig((unsigned)img_w >> 4); hdr[3] = *hexdig((unsigned)img_w);
        hdr[4] = *hexdig((unsigned)img_h >> 4); hdr[5] = *hexdig((unsigned)img_h);
        hn = 6;
    }
    wc_write(STDOUT_FILENO, hdr, hn);
    unsigned long total = (unsigned long)img_w * (unsigned long)img_h * 3UL;
    const char *p = (const char *)img_rgb;
    while (total > 0) {
        unsigned long part = total > 4095 ? 4095 : total;
        long got = wc_write(STDOUT_FILENO, p, part);
        if (got <= 0) break;
        p += got;
        total -= (unsigned long)got;
    }
}

static void log_image(void)
{
    char line[100];
    unsigned n = 0;
    n = app(line, n, "browser: image ", sizeof line);
    n = app_dec(line, n, (unsigned long)img_w, sizeof line);
    n = app(line, n, "x", sizeof line);
    n = app_dec(line, n, (unsigned long)img_h, sizeof line);
    n = app(line, n, " decoded", sizeof line);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void image_toggle(void)
{
    if (img_mode && img_loaded) {
        img_mode = 0;
        scopy(status, sizeof status, "PAGE CHARGEE - TAB POUR ADRESSE");
        render_screen();
        return;
    }
    if (first_img_url[0] == '\0') {
        scopy(status, sizeof status, "AUCUNE IMAGE DANS LA PAGE");
        render_screen();
        return;
    }
    if (img_loaded && seq(img_src, first_img_url)) {
        img_mode = 1;
        render_screen();
        return;
    }
    scopy(status, sizeof status, "CHARGEMENT IMAGE...");
    render_screen();
    int r = fetch_sync(first_img_url);
    if (r != 0) {
        scopy(status, sizeof status, "IMAGE INJOIGNABLE");
        render_screen();
        return;
    }
    fetched_is_page = 0;
    unsigned long fl = read_net_into(img_file, BR_IMG_FILE_MAX);
    int w = 0, h = 0;
    int jr = jpeg_decode(img_file, (int)fl, img_rgb, (int)(JPEG_MAX_W * JPEG_MAX_H * 3), &w, &h);
    if (jr != JPEG_OK) {
        scopy(status, sizeof status, "DECODAGE JPEG IMPOSSIBLE");
        render_screen();
        return;
    }
    img_w = w; img_h = h; img_loaded = 1; img_mode = 1;
    scopy(img_src, sizeof img_src, first_img_url);
    log_image();
    render_screen();
}

static void make_dl_name(const char *url, char *out, int cap)
{
    int n = 0;
    const char *p = url;
    while (*p) p++;
    while (p > url && p[-1] != '/') p--;
    const char *q = p;
    while (*q && *q != '?' && *q != '#' && n < cap - 1) {
        char c = *q++;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            c = '_';
        if (c == '.' && n == 0) continue;
        out[n++] = c;
    }
    if (n == 0) {
        const char *d = "download.bin";
        while (*d && n < cap - 1) out[n++] = *d++;
    }
    out[n] = '\0';
}

/* Name + size notification: shown in the status line and logged so the serial
 * transcript records the same words the user sees. */
static void download_notify(const char *name, unsigned long total)
{
    char sz[24];
    unsigned sn = app_dec(sz, 0, total, sizeof sz);
    sz[sn] = '\0';
    char sb[64];
    unsigned n = app(sb, 0, "TELECHARGE: ", sizeof sb);
    unsigned suffix = 2u + sn + 8u;          /* " (" + digits + " octets)" */
    unsigned room = (sizeof sb - 1 > n + suffix) ? (unsigned)(sizeof sb - 1 - n - suffix) : 0;
    unsigned k = 0;
    while (name[k] && k < room) { sb[n++] = name[k++]; }
    n = app(sb, n, " (", sizeof sb);
    n = app(sb, n, sz, sizeof sb);
    n = app(sb, n, " octets)", sizeof sb);
    sb[n] = '\0';
    scopy(status, sizeof status, sb);
    char line[160];
    n = app(line, 0, "browser: notify ", sizeof line);
    n = app(line, n, name, sizeof line);
    n = app(line, n, " ", sizeof line);
    n = app_dec(line, n, total, sizeof line);
    n = app(line, n, " octets\n", sizeof line);
    wc_write(STDOUT_FILENO, line, n);
}

static unsigned long save_fetched_to_dir(const char *url, const char *dir, int notify)
{
    char name[48], path[96];
    const char *d0 = dir;
    make_dl_name(url, name, sizeof name);
    unsigned pn = 0;
    while (*dir && pn < sizeof path - 1) path[pn++] = *dir++;
    for (int i = 0; name[i] && pn < sizeof path - 1; i++) path[pn++] = name[i];
    path[pn] = '\0';
    long in = wc_open("/net/fetched");
    if (in < 0) return 0;
    /* The download folder may not exist on a fresh system image. */
    {
        char dirc[96];
        unsigned dn = 0;
        while (*d0 && dn < sizeof dirc - 1) dirc[dn++] = *d0++;
        while (dn > 1 && dirc[dn - 1] == '/') dn--;
        dirc[dn] = '\0';
        if (dn > 0)
            wc_mkdir(dirc, 0755);
    }
    long out = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        wc_close(in);
        scopy(status, sizeof status, "ENREGISTREMENT IMPOSSIBLE");
        return 0;
    }
    unsigned long total = 0;
    char buf[1024];
    for (;;) {
        long got = wc_read(in, buf, sizeof buf);
        if (got <= 0) break;
        long off = 0;
        while (off < got) {
            long w = wc_write(out, buf + off, (unsigned long)(got - off));
            if (w <= 0) break;
            off += w;
        }
        total += (unsigned long)got;
        if (total > 200000UL) break;
    }
    wc_close(in);
    wc_close(out);
    if (notify)
        dl_record(name);
    char line[160];
    unsigned n = 0;
    n = app(line, n, "browser: downloaded ", sizeof line);
    n = app_dec(line, n, total, sizeof line);
    n = app(line, n, " bytes to ", sizeof line);
    n = app(line, n, path, sizeof line);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
    if (notify)
        download_notify(name, total);
    else
        scopy(status, sizeof status, "FICHIER ENREGISTRE DANS /TMP");
    return total;
}

static unsigned long save_fetched_to_tmp(const char *url)
{
    return save_fetched_to_dir(url, "/tmp/", 0);
}

/* True when a fetched body looks like an HTML document. The kernel keeps only
 * the response body (no Content-Type), so unknown URLs are classified by their
 * first non-space bytes: HTML starts with '<', anything else is a file. */
static int body_is_html(const unsigned char *b, unsigned long n)
{
    if (n == 0) return 1;
    unsigned long i = 0;
    if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) i = 3;
    while (i < n && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r')) i++;
    if (i >= n) return 1;
    return b[i] == '<';
}

/* Direct navigation to an image file. Supported raster formats keep the
 * download path below; SVG (static subset), GIF (first frame only) and AVIF
 * (not decoded) get a readable notice page instead of a blank page. */
enum { BR_IMG_NONE = 0, BR_IMG_SVG, BR_IMG_GIF, BR_IMG_AVIF };

static int image_body_kind(const unsigned char *b, unsigned long n)
{
    if (n >= 6 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F' && b[3] == '8' &&
        (b[4] == '7' || b[4] == '9') && b[5] == 'a')
        return BR_IMG_GIF;
    if (n >= 12 && b[4] == 'f' && b[5] == 't' && b[6] == 'y' && b[7] == 'p') {
        for (unsigned long o = 8; o + 4 <= n && o < 64; o += 4) {
            const unsigned char *k = b + o;
            if (k[0] == 'a' && k[1] == 'v' && k[2] == 'i' &&
                (k[3] == 'f' || k[3] == 's'))
                return BR_IMG_AVIF;
        }
        return BR_IMG_NONE;
    }
    unsigned long i = 0;
    if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) i = 3;
    for (int pass = 0; pass < 4 && i < n; pass++) {
        while (i < n && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r')) i++;
        if (i + 5 < n && b[i] == '<' && b[i + 1] == '?' &&
            (b[i + 2] == 'x' || b[i + 2] == 'X')) {
            while (i + 1 < n && !(b[i] == '?' && b[i + 1] == '>')) i++;
            if (i + 1 < n) i += 2;
            continue;
        }
        if (i + 3 < n && b[i] == '<' && b[i + 1] == '!' && b[i + 2] == '-' && b[i + 3] == '-') {
            i += 4;
            while (i + 2 < n && !(b[i] == '-' && b[i + 1] == '-' && b[i + 2] == '>')) i++;
            if (i + 2 < n) i += 3;
            continue;
        }
        if (i + 8 < n && b[i] == '<' && b[i + 1] == '!' &&
            (b[i + 2] == 'D' || b[i + 2] == 'd') && (b[i + 3] == 'O' || b[i + 3] == 'o')) {
            int is_svg = 0;
            while (i < n && b[i] != '>') {
                if (i + 3 < n && (b[i] == 's' || b[i] == 'S') &&
                    (b[i + 1] == 'v' || b[i + 1] == 'V') && (b[i + 2] == 'g' || b[i + 2] == 'G'))
                    is_svg = 1;
                i++;
            }
            if (i < n) i++;
            if (is_svg) return BR_IMG_SVG;
            return BR_IMG_NONE;   /* <!DOCTYPE html> and friends */
        }
        break;
    }
    while (i < n && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r')) i++;
    if (i + 4 <= n && b[i] == '<' && (b[i + 1] == 's' || b[i + 1] == 'S') &&
        (b[i + 2] == 'v' || b[i + 2] == 'V') && (b[i + 3] == 'g' || b[i + 3] == 'G')) {
        unsigned long j = i + 4;
        if (j == n || b[j] == '>' || b[j] == '/' || b[j] == ' ' || b[j] == '\t' ||
            b[j] == '\n' || b[j] == '\r' || b[j] == ':')
            return BR_IMG_SVG;
    }
    return BR_IMG_NONE;
}

static void dl_progress_text(char *out, int cap)
{
    unsigned n = 0;
    if (n + 14 < (unsigned)cap) out[n++] = '[';
    int fill = dl_percent_now / 10;
    if (fill < 0) fill = 0;
    if (fill > 10) fill = 10;
    for (int i = 0; i < 10 && n + 2 < (unsigned)cap; i++) out[n++] = (i < fill) ? '#' : '-';
    if (n + 2 < (unsigned)cap) out[n++] = ']';
    if (n + 2 < (unsigned)cap) out[n++] = ' ';
    char num[16]; unsigned nn = app_dec(num, 0, (unsigned long)dl_percent_now, sizeof num);
    for (unsigned i = 0; i < nn && n + 2 < (unsigned)cap; i++) out[n++] = num[i];
    if (n + 2 < (unsigned)cap) out[n++] = '%';
    if (n + 2 < (unsigned)cap) out[n++] = ' ';
    if (dl_speed_now >= 1024UL) {
        unsigned long ko = dl_speed_now / 1024UL;
        nn = app_dec(num, 0, (unsigned long)ko, sizeof num);
        for (unsigned i = 0; i < nn && n + 8 < (unsigned)cap; i++) out[n++] = num[i];
        const char *u = "Ko/s";
        for (int i = 0; u[i] && n + 2 < (unsigned)cap; i++) out[n++] = u[i];
    } else {
        nn = app_dec(num, 0, (unsigned long)dl_speed_now, sizeof num);
        for (unsigned i = 0; i < nn && n + 8 < (unsigned)cap; i++) out[n++] = num[i];
        const char *u = "o/s";
        for (int i = 0; u[i] && n + 2 < (unsigned)cap; i++) out[n++] = u[i];
    }
    out[n] = '\0';
}

static unsigned long dl_copy_new(long out, unsigned long copied)
{
    long in = wc_open("/net/fetched");
    if (in < 0) return 0;
    char buf[512];
    unsigned long skip = copied;
    while (skip > 0) {
        unsigned long want = skip > sizeof buf ? sizeof buf : skip;
        long g = wc_read(in, buf, want);
        if (g <= 0) { wc_close(in); return 0; }
        skip -= (unsigned long)g;
    }
    unsigned long added = 0;
    for (;;) {
        long g = wc_read(in, buf, sizeof buf);
        if (g <= 0) break;
        long off = 0;
        while (off < g) {
            long w = wc_write(out, buf + off, (unsigned long)(g - off));
            if (w <= 0) break;
            off += w;
        }
        added += (unsigned long)g;
    }
    wc_close(in);
    return added;
}

/* Poll the keyboard and the pointer while a transfer runs. Space/P toggles
 * pause, Escape/X or [ANNULER] cancels. The downloads panel (opened from the
 * toolbar button) shows the active transfer with Pause/Reprendre and Annuler.
 * The legacy row 16 / column 50+ cancel zone stays for old scripts. */
static void dl_poll_cancel(void)
{
    unsigned char kb[8];
    long got;
    while ((got = wc_read_nb(0, kb, sizeof kb)) > 0) {
        for (long i = 0; i < got; i++) {
            if (kb[i] == 27 || kb[i] == 'x' || kb[i] == 'X') dl_cancel_req = 1;
            else if (kb[i] == ' ' || kb[i] == 'p' || kb[i] == 'P') dl_paused = !dl_paused;
            else keyq_push(kb[i]);
        }
    }
    struct wc_pointer_info pi;
    if (browser_pointer_poll(&pi) != 0) return;
    browser_pointer_map(&pi);
    if (dl_open) {
        if (!pi.clicked) return;
        int x = pi.click_x, y = pi.click_y;
        if (y < 33 && x >= 126 && x < 162) {
            dl_open = 0;
            wc_puts("browser: downloads panel close\n");
            render_screen();
            return;
        }
        if (y >= GFX_BODY_Y + 26 && y < GFX_BODY_Y + 42) {
            if (x >= 110 && x < 174) {
                dl_cancel_req = 1;
                wc_puts("browser: download cancel click\n");
                wc_puts("browser: downloads panel cancel\n");
            } else if (x >= 40 && x < 102) {
                dl_paused = !dl_paused;
                wc_puts(dl_paused ? "browser: download pause click\n"
                                  : "browser: download resume click\n");
            }
        }
        return;
    }
    if (!pi.clicked) return;
    if (pi.click_y < 33 && pi.click_x >= 126 && pi.click_x < 162) {
        dl_open = 1;
        wc_puts("browser: downloads panel open\n");
        render_screen();
        return;
    }
    int row = pi.click_y / 11;
    int col = pi.click_x / 6;
    if (row == 16 && col >= 50) {
        dl_cancel_req = 1;
        wc_puts("browser: download cancel click\n");
        return;
    }
    /* Status strip buttons: [PAUSE]/[REPRISE] then [ANNULER]. */
    if (pi.click_y >= 33 && pi.click_y < 45) {
        if (pi.click_x >= 242 && pi.click_x < 304) {
            dl_paused = !dl_paused;
            wc_puts(dl_paused ? "browser: download pause click\n"
                              : "browser: download resume click\n");
        } else if (pi.click_x >= 306 && pi.click_x < 374) {
            dl_cancel_req = 1;
            wc_puts("browser: download cancel click\n");
        }
    }
}

/* Fetch one URL to dir + its file name, streaming bytes into the target file
 * while reporting percent and speed in the status row. Escape, X or a click on
 * [ANNULER] cancels the transfer and removes the partial file. */
static int fetch_download(const char *url, const char *dir, int notify)
{
    char name[48], path[96];
    const char *d0 = dir;
    make_dl_name(url, name, sizeof name);
    unsigned pn = 0;
    while (*dir && pn < sizeof path - 1) path[pn++] = *dir++;
    for (int i = 0; name[i] && pn < sizeof path - 1; i++) path[pn++] = name[i];
    path[pn] = '\0';

    if (!wait_net_idle(200000)) {
        say_url("browser: download busy ", name);
        if (notify) dl_record_fail(name);
        scopy(status, sizeof status, "TELECHARGEMENT IMPOSSIBLE");
        render_screen();
        return 0;
    }
    long r = wc_fetch(url, starts(url, "https://"));
    if (r < 0) {
        say_url("browser: download fetch refused ", name);
        if (notify) dl_record_fail(name);
        scopy(status, sizeof status, "TELECHARGEMENT IMPOSSIBLE");
        render_screen();
        return 0;
    }
    /* The download folder may not exist on a fresh system image. */
    {
        char dirc[96];
        unsigned dn = 0;
        while (*d0 && dn < sizeof dirc - 1) dirc[dn++] = *d0++;
        while (dn > 1 && dirc[dn - 1] == '/') dn--;
        dirc[dn] = '\0';
        if (dn > 0)
            wc_mkdir(dirc, 0755);
    }
    long out = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        say_url("browser: download open refused ", path);
        wc_net_cancel();
        if (notify) dl_record_fail(name);
        scopy(status, sizeof status, "ENREGISTREMENT IMPOSSIBLE");
        render_screen();
        return 0;
    }

    dl_busy = 1;
    dl_cancel_req = 0;
    dl_paused = 0;
    scopy(dl_current_name, sizeof dl_current_name, name);
    unsigned long copied = 0;
    dl_bytes_now = 0;
    dl_total_now = 0;
    dl_percent_now = 0;
    dl_speed_now = 0;
    int last_log_pct = -1;
    unsigned long start = wc_ticks();
    unsigned long last_pump = start - 10;
    say_url("browser: download start ", name);
    render_screen();

    int was_paused = 0, drawn_paused = 0;
    unsigned long pause_started = 0, paused_total = 0;
    for (;;) {
        int busy_now = wc_net_busy() ? 1 : 0;
        if (!busy_now && !dl_paused) break;
        wc_sched_yield();
        unsigned long now = wc_ticks();
        if (now - last_pump >= 4) {
            last_pump = now;
            if (dl_paused) {
                if (!was_paused) {
                    was_paused = 1;
                    pause_started = now;
                    say_url("browser: download paused ", name);
                }
                dl_poll_cancel();
                if (dl_cancel_req) break;
                if (dl_paused && !drawn_paused) {
                    drawn_paused = 1;
                    render_screen();
                }
                continue;
            }
            drawn_paused = 0;
            if (was_paused) {
                was_paused = 0;
                if (now > pause_started) paused_total += now - pause_started;
                say_url("browser: download resumed ", name);
            }
            copied += dl_copy_new(out, copied);
            struct wc_net_status st;
            st.total_bytes = 0;
            st.transfer_bytes = 0;
            wc_net_status(&st);
            if (st.total_bytes > 0) dl_total_now = (unsigned long)st.total_bytes;
            unsigned long done = (unsigned long)st.transfer_bytes;
            if (done < copied) done = copied;
            unsigned long elapsed = now - start;
            if (elapsed < 1) elapsed = 1;
            dl_speed_now = done * 100UL / elapsed;
            dl_bytes_now = done;
            dl_percent_now = dl_total_now ? (int)((done * 100UL) / dl_total_now) : 0;
            if (dl_percent_now > 100) dl_percent_now = 100;
            dl_progress_text(status, (int)sizeof status);
            if (dl_percent_now != last_log_pct) {
                last_log_pct = dl_percent_now;
                char lb[128];
                unsigned ln = app(lb, 0, "browser: download progress ", sizeof lb);
                ln = app_dec(lb, ln, (unsigned long)dl_percent_now, sizeof lb);
                ln = app(lb, ln, "% ", sizeof lb);
                ln = app_dec(lb, ln, (unsigned long)dl_speed_now, sizeof lb);
                ln = app(lb, ln, " o/s ", sizeof lb);
                ln = app(lb, ln, name, sizeof lb);
                lb[ln++] = '\n';
                wc_write(STDOUT_FILENO, lb, ln);
            }
            dl_poll_cancel();
            if (dl_cancel_req) break;
            render_screen();
            if (now - start - paused_total > 3000) break;
        }
    }

    if (dl_cancel_req || wc_net_busy()) {
        int cancelled = dl_cancel_req;
        if (cancelled) wc_net_cancel();
        wc_close(out);
        wc_remove(path);
        wc_remove("/net/fetched");
        dl_busy = 0;
        dl_paused = 0;
        if (cancelled) {
            say_url("browser: download cancelled ", name);
            say_url("browser: download removed ", path);
            wc_puts("browser: download cancelled\n");
            scopy(status, sizeof status, "TELECHARGEMENT ANNULE");
        } else {
            wc_net_cancel();
            say_url("browser: download failed timeout ", name);
            if (notify) dl_record_fail(name);
            scopy(status, sizeof status, "TELECHARGEMENT IMPOSSIBLE");
        }
        render_screen();
        return 0;
    }

    copied += dl_copy_new(out, copied);
    wc_close(out);
    dl_busy = 0;
    dl_paused = 0;
    dl_percent_now = 100;
    dl_bytes_now = copied;
    dl_total_now = copied;

    if (notify) {
        dl_record(name);
        dl_scan();
        for (int i = 0; i < dl_n; i++)
            if (seq(dl_name[i], name)) { dl_log_entry(i); break; }
    }
    char line[160];
    unsigned n = 0;
    n = app(line, n, "browser: downloaded ", sizeof line);
    n = app_dec(line, n, copied, sizeof line);
    n = app(line, n, " bytes to ", sizeof line);
    n = app(line, n, path, sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    char lb[160];
    unsigned ln = app(lb, 0, "browser: download progress 100% ", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)dl_speed_now, sizeof lb);
    ln = app(lb, ln, " o/s ", sizeof lb);
    ln = app(lb, ln, name, sizeof lb);
    ln = app(lb, ln, " done\n", sizeof lb);
    wc_write(STDOUT_FILENO, lb, ln);
    if (notify)
        download_notify(name, copied);
    else
        scopy(status, sizeof status, "FICHIER ENREGISTRE DANS /TMP");
    render_screen();
    return (int)copied;
}

static void download_current(void)
{
    if (current_url[0] == '\0') {
        scopy(status, sizeof status, "AUCUNE PAGE A TELECHARGER");
        render_screen();
        return;
    }
    scopy(status, sizeof status, "TELECHARGEMENT...");
    render_screen();
    fetch_download(current_url, "/tmp/", 0);
}

static void download_url(const char *url)
{
    scopy(status, sizeof status, "TELECHARGEMENT...");
    dl_scan();
    dl_open = 1;
    dl_sel = 0;
    char lb[80];
    unsigned ln = app(lb, 0, "browser: downloads panel open ", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)dl_n, sizeof lb);
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, ln);
    render_screen();
    fetch_download(url, "/Telechargements/", 1);
}

static int str_ends_ci(const char *s, const char *suf)
{
    int sl = slen(s), fl = slen(suf);
    if (fl > sl) return 0;
    for (int i = 0; i < fl; i++) {
        if (lower_c(s[sl - fl + i]) != lower_c(suf[i])) return 0;
    }
    return 1;
}

static void dl_put2(char *out, int *n, int v)
{
    out[(*n)++] = (char)('0' + (v / 10) % 10);
    out[(*n)++] = (char)('0' + v % 10);
}
static void dl_stamp(char *out)
{
    struct wc_rtc r;
    int n = 0;
    if (wc_rtc(&r) != 0) {
        scopy(out, 24, "date inconnue");
        return;
    }
    int y = 2000 + r.year2;
    out[n++] = (char)('0' + (y / 1000) % 10);
    out[n++] = (char)('0' + (y / 100) % 10);
    out[n++] = (char)('0' + (y / 10) % 10);
    out[n++] = (char)('0' + y % 10);
    out[n++] = '-';
    dl_put2(out, &n, r.month);
    out[n++] = '-';
    dl_put2(out, &n, r.day);
    out[n++] = ' ';
    dl_put2(out, &n, r.hour);
    out[n++] = ':';
    dl_put2(out, &n, r.minute);
    out[n] = '\0';
}
static void dl_record(const char *name)
{
    char stamp[24];
    dl_stamp(stamp);
    int idx = -1;
    for (int i = 0; i < dl_hist_n; i++) {
        if (seq(dl_hist_name[i], name)) { idx = i; break; }
    }
    if (idx < 0) {
        if (dl_hist_n < BR_DL_MAX) dl_hist_n++;
        idx = dl_hist_n - 1;
    }
    for (int i = idx; i > 0; i--) {
        scopy(dl_hist_name[i], 48, dl_hist_name[i - 1]);
        scopy(dl_hist_date[i], 24, dl_hist_date[i - 1]);
    }
    scopy(dl_hist_name[0], 48, name);
    scopy(dl_hist_date[0], 24, stamp);
    ini_save();
}
static void dl_record_fail(const char *name)
{
    char stamp[24];
    dl_stamp(stamp);
    int idx = -1;
    for (int i = 0; i < dl_fail_n; i++)
        if (seq(dl_fail_name[i], name)) { idx = i; break; }
    if (idx < 0) {
        if (dl_fail_n < BR_DL_MAX) dl_fail_n++;
        idx = dl_fail_n - 1;
    }
    for (int i = idx; i > 0; i--) {
        scopy(dl_fail_name[i], 48, dl_fail_name[i - 1]);
        scopy(dl_fail_date[i], 24, dl_fail_date[i - 1]);
    }
    scopy(dl_fail_name[0], 48, name);
    scopy(dl_fail_date[0], 24, stamp);
    ini_save();
}
static void dl_date_for(const char *name, char *out, int cap)
{
    for (int i = 0; i < dl_hist_n; i++) {
        if (seq(dl_hist_name[i], name)) {
            scopy(out, cap, dl_hist_date[i]);
            return;
        }
    }
    scopy(out, cap, "date inconnue");
}
static void dl_scan(void)
{
    dl_n = 0;
    struct wc_dirent de;
    for (unsigned long i = 0; wc_getdirent(i, &de) == 0; i++) {
        if (de.flags & WC_ENTRY_DIR) continue;
        if (!starts(de.name, "Telechargements/")) continue;
        const char *rest = de.name + 16;
        if (rest[0] == '\0') continue;
        int nested = 0;
        for (const char *q = rest; *q; q++)
            if (*q == '/') { nested = 1; break; }
        if (nested) continue;
        if (dl_n >= BR_DL_MAX) break;
        scopy(dl_name[dl_n], 48, rest);
        scopy(dl_path[dl_n], 96, "/");
        int pl = slen(dl_path[dl_n]);
        for (int j = 0; de.name[j] && pl < 94; j++) dl_path[dl_n][pl++] = de.name[j];
        dl_path[dl_n][pl] = '\0';
        dl_size[dl_n] = (unsigned long)de.size;
        dl_date_for(dl_name[dl_n], dl_date[dl_n], 24);
        dl_failed[dl_n] = 0;
        dl_n++;
    }
    for (int f = 0; f < dl_fail_n && dl_n < BR_DL_MAX; f++) {
        int have = 0;
        for (int i = 0; i < dl_n; i++)
            if (seq(dl_name[i], dl_fail_name[f])) { have = 1; break; }
        if (have) continue;
        scopy(dl_name[dl_n], 48, dl_fail_name[f]);
        dl_path[dl_n][0] = '\0';
        dl_size[dl_n] = 0;
        scopy(dl_date[dl_n], 24, dl_fail_date[f]);
        dl_failed[dl_n] = 1;
        dl_n++;
    }
}

static void dl_log_entry(int i)
{
    char line[200];
    unsigned n = app(line, 0, "browser: download list ", sizeof line);
    n = app(line, n, dl_name[i], sizeof line);
    n = app(line, n, " ", sizeof line);
    n = app_dec(line, n, dl_size[i], sizeof line);
    n = app(line, n, " ", sizeof line);
    n = app(line, n, dl_failed[i] ? "ECHEC" : (dl_size[i] > 0 ? "TERMINE" : "VIDE"), sizeof line);
    n = app(line, n, " date=", sizeof line);
    n = app(line, n, dl_date[i][0] ? dl_date[i] : "date inconnue", sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static void dl_toggle(void)
{
    if (dl_open) {
        dl_open = 0;
        log_str("browser: downloads panel close", "");
        render_screen();
        return;
    }
    dl_scan();
    dl_open = 1;
    dl_sel = 0;
    char line[96];
    unsigned n = app(line, 0, "browser: downloads panel open ", sizeof line);
    n = app_dec(line, n, (unsigned long)dl_n, sizeof line);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
    for (int i = 0; i < dl_n; i++) dl_log_entry(i);
    log_str("browser: downloads shown", "");
    render_screen();
}

static void dl_delete_entry(int idx)
{
    if (idx < 0 || idx >= dl_n) return;
    char p[96];
    scopy(p, sizeof p, dl_path[idx]);
    if (dl_failed[idx]) {
        for (int i = 0; i < dl_fail_n; i++) {
            if (!seq(dl_fail_name[i], dl_name[idx])) continue;
            for (int k = i; k + 1 < dl_fail_n; k++) {
                scopy(dl_fail_name[k], 48, dl_fail_name[k + 1]);
                scopy(dl_fail_date[k], 24, dl_fail_date[k + 1]);
            }
            dl_fail_n--;
            break;
        }
        ini_save();
        say_url("browser: download delete ", dl_name[idx]);
        scopy(status, sizeof status, "ENTREE SUPPRIMEE");
    } else {
        long r = wc_unlink(p);
        if (r == 0) {
            say_url("browser: download delete ", p);
            scopy(status, sizeof status, "FICHIER SUPPRIME");
        } else {
            say_url("browser: download delete failed ", p);
        }
    }
    dl_scan();
    if (dl_n == 0) dl_sel = 0;
    else if (dl_sel >= dl_n) dl_sel = dl_n - 1;
    render_screen();
}

static void dl_open_entry(int idx)
{
    if (idx < 0 || idx >= dl_n) return;
    if (dl_failed[idx]) {
        char lb[128];
        unsigned n = app(lb, 0, "browser: download open failed ", sizeof lb);
        n = app(lb, n, dl_name[idx], sizeof lb);
        lb[n++] = '\n';
        wc_write(STDOUT_FILENO, lb, n);
        scopy(status, sizeof status, "TELECHARGEMENT ECHOUE");
        render_screen();
        return;
    }
    char p[96];
    scopy(p, sizeof p, dl_path[idx]);
    say_url("browser: download open ", p);
    const char *bin = "/bin/view";
    if (str_ends_ci(p, ".mp4") || str_ends_ci(p, ".avi") ||
        str_ends_ci(p, ".mjpeg") || str_ends_ci(p, ".mkv") ||
        str_ends_ci(p, ".mov") || str_ends_ci(p, ".mpg"))
        bin = "/bin/vidplay";
    else if (str_ends_ci(p, ".jpg") || str_ends_ci(p, ".jpeg") ||
             str_ends_ci(p, ".png") || str_ends_ci(p, ".bmp"))
        bin = "/bin/imgview";
    char *av[3];
    av[0] = (char *)bin;
    av[1] = p;
    av[2] = 0;
    long pid = wc_spawn_window(bin, 2, av);
    if (pid < 0) {
        log_str("browser: download open failed", "");
        scopy(status, sizeof status, "OUVERTURE IMPOSSIBLE");
        render_screen();
        return;
    }
    char lb[200];
    unsigned n = app(lb, 0, "browser: download opened ", sizeof lb);
    n = app(lb, n, p, sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    dl_open = 0;
    dl_sel = 0;
    scopy(status, sizeof status, "FICHIER OUVERT");
    render_screen();
}

static void play_video_url(const char *url)
{
    char *av[3];
    av[0] = (char *)"/bin/vidplay";
    av[1] = (char *)url;
    av[2] = 0;
    say_url("browser: play ", url);
    long pid = wc_spawn_window("/bin/vidplay", 2, av);
    if (pid < 0) {
        scopy(status, sizeof status, "LECTEUR VIDEO INDISPONIBLE");
        render_screen();
        return;
    }
    scopy(status, sizeof status, "LECTEUR VIDEO OUVERT");
    render_screen();
}

static int fav_cycle;

/* Titles come from arbitrary pages; keep one line per field in the INI. */
static void clean_title(char *dst, int cap, const char *src)
{
    int k = 0;
    if (src != 0) {
        while (*src && k < cap - 1) {
            char c = *src++;
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            dst[k++] = c;
        }
    }
    dst[k] = '\0';
}

static int ini_put(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1) b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int ini_put_val(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1) {
        char c = *s++;
        if (c == '\n' || c == '\r') c = ' ';
        b[n++] = c;
    }
    b[n] = '\0';
    return n;
}

/* Persist bookmarks and the recent-sites list in one file. The VFS flushes
 * tmpfs to disk at shutdown, so the next boot reads the same state. */
__attribute__((noinline)) static void ini_save(void)
{
    int n = 0;
    n = ini_put(inibuf, n, BR_INI_MAX, "# WindClone browser state\n[bookmarks]\n");
    for (int i = 0; i < fav_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "url=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, favs[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\ntitle=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, fav_title[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[history]\n");
    for (int i = 0; i < recent_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "url=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, recent_url[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\ntitle=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, recent_title[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\ndate=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, recent_date[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[downloads]\n");
    for (int i = 0; i < dl_hist_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "name=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, dl_hist_name[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\ndate=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, dl_hist_date[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[zoom]\n");
    for (int i = 0; i < zoom_sites_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "site=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, zoom_sites[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\nzoom=");
        n = app_dec(inibuf, n, (unsigned long)zoom_site_pct[i], BR_INI_MAX);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[mute]\n");
    for (int i = 0; i < mute_sites_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "site=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, mute_sites[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[downloadfail]\n");
    for (int i = 0; i < dl_fail_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "name=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, dl_fail_name[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\ndate=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, dl_fail_date[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[search]\nurl=");
    n = ini_put_val(inibuf, n, BR_INI_MAX, search_engine);
    n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    n = ini_put(inibuf, n, BR_INI_MAX, "[session]\nactive=");
    {
        int act = tab_idx;
        if (act < 0) act = 0;
        n = app_dec(inibuf, n, (unsigned long)act, BR_INI_MAX);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
        for (int i = 0; i < tab_count && i < BR_TAB_MAX; i++) {
            const char *u = (i == tab_idx && current_url[0] != '\0') ? current_url : tab_url[i];
            if (u[0] == '\0' || seq(u, "about:home")) continue;
            n = ini_put(inibuf, n, BR_INI_MAX, "url=");
            n = ini_put_val(inibuf, n, BR_INI_MAX, u);
            n = ini_put(inibuf, n, BR_INI_MAX, "\n");
        }
    }
    n = ini_put(inibuf, n, BR_INI_MAX, "[cookieblock]\n");
    for (int i = 0; i < ck_block_n; i++) {
        n = ini_put(inibuf, n, BR_INI_MAX, "host=");
        n = ini_put_val(inibuf, n, BR_INI_MAX, ck_block[i]);
        n = ini_put(inibuf, n, BR_INI_MAX, "\n");
    }
    long fd = wc_open_flags(BR_INI_PATH, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    if (n > 0) wc_write(fd, inibuf, (unsigned long)n);
    wc_close(fd);
    wc_disk_sync();
}

static void ini_load(void)
{
    fav_n = 0;
    recent_n = 0;
    dl_hist_n = 0;
    zoom_sites_n = 0;
    mute_sites_n = 0;
    ck_block_n = 0;
    dl_fail_n = 0;
    search_engine[0] = '\0';
    long fd = wc_open(BR_INI_PATH);
    if (fd < 0) return;
    unsigned n = 0;
    for (;;) {
        long got = wc_read(fd, inibuf + n, sizeof inibuf - n - 1);
        if (got <= 0) break;
        n += (unsigned)got;
        if (n >= sizeof inibuf - 1) break;
    }
    wc_close(fd);
    inibuf[n] = '\0';
    const char *p = inibuf;
    char line[BR_URL_MAX + 8];
    int section = 0, last = -1;
    while (*p) {
        int li = 0;
        while (*p && *p != '\n' && *p != '\r' && li < (int)sizeof line - 1)
            line[li++] = *p++;
        line[li] = '\0';
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
        while (line[0] == ' ' || line[0] == '\t') {
            for (int k = 0; line[k]; k++) line[k] = line[k + 1];
        }
        if (line[0] == '[') {
            if (starts(line, "[bookmarks]")) section = 1;
            else if (starts(line, "[history]")) section = 2;
            else if (starts(line, "[downloads]")) section = 3;
            else if (starts(line, "[zoom]")) section = 4;
            else if (starts(line, "[session]")) { section = 5; sess_n = 0; sess_active = 0; }
            else if (starts(line, "[cookieblock]")) section = 6;
            else if (starts(line, "[mute]")) section = 7;
            else if (starts(line, "[downloadfail]")) section = 8;
            else if (starts(line, "[search]")) section = 9;
            else section = 0;
            last = -1;
            continue;
        }
        if (section == 1) {
            if (starts(line, "url=")) {
                if (fav_n < BR_FAV_MAX && line[4] != '\0') {
                    scopy(favs[fav_n], BR_URL_MAX, line + 4);
                    fav_title[fav_n][0] = '\0';
                    last = fav_n;
                    fav_n++;
                } else {
                    last = -1;
                }
            } else if (starts(line, "title=") && last >= 0) {
                scopy(fav_title[last], BR_TITLE_MAX, line + 6);
            }
        } else if (section == 2) {
            if (starts(line, "url=")) {
                if (recent_n < BR_RECENT_MAX && line[4] != '\0') {
                    scopy(recent_url[recent_n], BR_URL_MAX, line + 4);
                    recent_title[recent_n][0] = '\0';
                    recent_date[recent_n][0] = '\0';
                    last = recent_n;
                    recent_n++;
                } else {
                    last = -1;
                }
            } else if (starts(line, "title=") && last >= 0) {
                scopy(recent_title[last], BR_TITLE_MAX, line + 6);
            } else if (starts(line, "date=") && last >= 0) {
                scopy(recent_date[last], 24, line + 5);
            }
        } else if (section == 3) {
            if (starts(line, "name=")) {
                if (dl_hist_n < BR_DL_MAX && line[5] != '\0') {
                    scopy(dl_hist_name[dl_hist_n], 48, line + 5);
                    dl_hist_date[dl_hist_n][0] = '\0';
                    last = dl_hist_n;
                    dl_hist_n++;
                } else {
                    last = -1;
                }
            } else if (starts(line, "date=") && last >= 0) {
                scopy(dl_hist_date[last], 24, line + 5);
            }
        } else if (section == 6) {
            if (starts(line, "host=") && line[5] != '\0' && ck_block_n < BR_CK_BLOCK_MAX) {
                scopy(ck_block[ck_block_n], 64, line + 5);
                ck_block_n++;
            }
        } else if (section == 7) {
            if (starts(line, "site=") && line[5] != '\0' && mute_sites_n < BR_MUTE_SITES) {
                scopy(mute_sites[mute_sites_n], 64, line + 5);
                mute_sites_n++;
            }
        } else if (section == 8) {
            if (starts(line, "name=")) {
                if (dl_fail_n < BR_DL_MAX && line[5] != '\0') {
                    scopy(dl_fail_name[dl_fail_n], 48, line + 5);
                    dl_fail_date[dl_fail_n][0] = '\0';
                    last = dl_fail_n;
                    dl_fail_n++;
                } else {
                    last = -1;
                }
            } else if (starts(line, "date=") && last >= 0) {
                scopy(dl_fail_date[last], 24, line + 5);
            }
        } else if (section == 9) {
            if (starts(line, "url=") && line[4] != '\0')
                scopy(search_engine, BR_URL_MAX, line + 4);
        } else if (section == 5) {
            if (starts(line, "active=")) {
                const char *q = line + 7;
                int v = 0;
                while (*q >= '0' && *q <= '9') { v = v * 10 + (*q - '0'); q++; }
                sess_active = v;
            } else if (starts(line, "url=") && sess_n < BR_TAB_MAX && line[4] != '\0') {
                scopy(tab_url[sess_n], BR_URL_MAX, line + 4);
                sess_n++;
            }
        } else if (section == 4) {
            if (starts(line, "site=")) {
                if (zoom_sites_n < BR_ZOOM_SITES && line[5] != '\0') {
                    scopy(zoom_sites[zoom_sites_n], 64, line + 5);
                    zoom_site_pct[zoom_sites_n] = 100;
                    last = zoom_sites_n;
                    zoom_sites_n++;
                } else {
                    last = -1;
                }
            } else if (starts(line, "zoom=") && last >= 0) {
                const char *q = line + 5;
                int p = 0;
                while (*q >= '0' && *q <= '9') { p = p * 10 + (*q - '0'); q++; }
                if (p >= 50 && p <= 200) zoom_site_pct[last] = p;
            }
        }
    }
}

static void fav_load(void)
{
    ini_load();
    char lb[80];
    unsigned ln = app(lb, 0, "browser: favorites loaded ", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)fav_n, sizeof lb);
    ln = app(lb, ln, "\n", sizeof lb);
    wc_write(STDOUT_FILENO, lb, ln);
}

static void recent_add(const char *url, const char *ttl)
{
    if (url[0] == '\0') return;
    if (session_restoring) return;
    int idx = -1;
    for (int i = 0; i < recent_n; i++) {
        if (seq(recent_url[i], url)) { idx = i; break; }
    }
    if (idx < 0) {
        if (recent_n < BR_RECENT_MAX) recent_n++;
        idx = recent_n - 1;
    }
    for (int i = idx; i > 0; i--) {
        scopy(recent_url[i], BR_URL_MAX, recent_url[i - 1]);
        scopy(recent_title[i], BR_TITLE_MAX, recent_title[i - 1]);
        scopy(recent_date[i], 24, recent_date[i - 1]);
    }
    scopy(recent_url[0], BR_URL_MAX, url);
    clean_title(recent_title[0], BR_TITLE_MAX, ttl);
    dl_stamp(recent_date[0]);
    ini_save();
}

static int fav_find(const char *url)
{
    for (int i = 0; i < fav_n; i++)
        if (seq(favs[i], url)) return i;
    return -1;
}

static void fav_add_current(void)
{
    if (current_url[0] == '\0') {
        scopy(status, sizeof status, "AUCUNE PAGE EN FAVORI");
        render_screen();
        return;
    }
    if (fav_find(current_url) >= 0) {
        scopy(status, sizeof status, "DEJA EN FAVORI");
        render_screen();
        return;
    }
    if (fav_n >= BR_FAV_MAX) {
        scopy(status, sizeof status, "LISTE DE FAVORIS PLEINE");
        render_screen();
        return;
    }
    scopy(favs[fav_n], BR_URL_MAX, current_url);
    clean_title(fav_title[fav_n], BR_TITLE_MAX, title[0] ? title : current_url);
    fav_n++;
    ini_save();
    say_url("browser: favorite ", current_url);
    scopy(status, sizeof status, "FAVORI AJOUTE - F POUR OUVRIR");
    render_screen();
}

static int fetch_url(const char *input, int kind);

static void fav_next(void)
{
    if (fav_n == 0) {
        scopy(status, sizeof status, "AUCUN FAVORI - CTRL+D POUR AJOUTER");
        render_screen();
        return;
    }
    char u[BR_URL_MAX];
    scopy(u, sizeof u, favs[fav_cycle % fav_n]);
    fav_cycle++;
    say_url("browser: favorite open ", u);
    fetch_url(u, 0);
}

static void fav_toggle_bar(void)
{
    fav_bar = !fav_bar;
    log_str("browser: favorites bar ", fav_bar ? "on" : "off");
    render_screen();
}

static void fav_open_idx(int idx)
{
    if (idx < 0 || idx >= fav_n) return;
    char u[BR_URL_MAX];
    scopy(u, sizeof u, favs[idx]);
    say_url("browser: favorites bar click ", u);
    say_url("browser: favorite open ", u);
    fetch_url(u, 0);
}

static void fav_line_put(struct br_line *l, const char *s, int ink, int maxlen)
{
    while (*s && l->len < maxlen && l->len < BR_COLS) {
        l->text[l->len] = *s++;
        l->ink[l->len] = (unsigned char)ink;
        l->len++;
    }
}

static void fav_line_pad(struct br_line *l, int to)
{
    while (l->len < to && l->len < BR_COLS) {
        l->text[l->len] = ' ';
        l->ink[l->len] = INK_DIM;
        l->len++;
    }
}

/* Internal favorites manager page: one line per favorite with move up/down,
 * rename and delete buttons, plus an inline rename prompt. Built directly
 * into lines[] so the legacy text view and the click zones agree. */
static void fav_page_build(void)
{
    if (fav_sel < 0) fav_sel = 0;
    if (fav_sel >= fav_n) fav_sel = fav_n > 0 ? fav_n - 1 : 0;
    nlines = 0;
    link_n = 0;
    scroll = 0;
    struct br_line *l = &lines[nlines++];
    l->len = 0; l->align = 0;
    fav_line_put(l, "FAVORIS", INK_TAG, BR_COLS);
    char cnt[24]; int cn = 0;
    const char *pre = " - ";
    for (int i = 0; pre[i]; i++) cnt[cn++] = pre[i];
    int v = fav_n;
    if (v >= 10) cnt[cn++] = (char)('0' + (v / 10) % 10);
    cnt[cn++] = (char)('0' + v % 10);
    const char *suf = " LIEN(S)";
    for (int i = 0; suf[i]; i++) cnt[cn++] = suf[i];
    cnt[cn] = '\0';
    fav_line_put(l, cnt, INK_DIM, BR_COLS);
    if (fav_n == 0) {
        l = &lines[nlines++];
        l->len = 0; l->align = 0;
        fav_line_put(l, "Aucun favori - utilisez l'etoile pour ajouter une page.", INK_DIM, BR_COLS);
    } else {
        for (int i = 0; i < fav_n && nlines < BR_BODY - 3; i++) {
            l = &lines[nlines++];
            l->len = 0; l->align = 0;
            char pre2[8]; int pn = 0;
            pre2[pn++] = '[';
            pre2[pn++] = (char)('1' + i);
            pre2[pn++] = ']';
            pre2[pn++] = ' ';
            pre2[pn] = '\0';
            int rowink = (i == fav_sel) ? INK_WARN : INK_LINK;
            fav_line_put(l, pre2, rowink, 4);
            const char *tt = fav_title[i][0] ? fav_title[i] : favs[i];
            fav_line_put(l, tt, rowink, 46);
            fav_line_pad(l, 46);
            fav_line_put(l, "[<]", i > 0 ? INK_LINK : INK_DIM, 49);
            fav_line_put(l, "[>]", i + 1 < fav_n ? INK_LINK : INK_DIM, 52);
            fav_line_put(l, "[R]", rowink, 55);
            fav_line_put(l, "[X]", INK_RED, BR_COLS);
        }
    }
    if (fav_edit_active) {
        l = &lines[nlines++];
        l->len = 0; l->align = 0;
        fav_line_put(l, "RENOMMER: ", INK_WARN, BR_COLS);
        fav_line_put(l, fav_edit_buf, INK_TEXT, BR_COLS - 1);
        if (l->len < BR_COLS - 1) {
            l->text[l->len] = '_';
            l->ink[l->len] = INK_WARN;
            l->len++;
        }
    }
    l = &lines[nlines++];
    l->len = 0; l->align = 0;
    fav_line_put(l, "FLECHES SELECTION  R RENOMMER  X SUPPRIMER  [ ] DEPLACER", INK_DIM, BR_COLS);
}

static void fav_page_open(void)
{
    find_reset_silent();
    dl_open = 0;
    img_mode = 0;
    field_active = 0;
    addr_edit = 0;
    page_mode = 1;
    fav_page = 1;
    scroll = 0;
    fav_sel = 0;
    fav_edit_active = 0;
    fav_page_build();
    scopy(addr, sizeof addr, "about:favoris");
    addr_len = slen(addr);
    scopy(title, sizeof title, "Favoris");
    if (tab_idx >= 0 && tab_idx < BR_TAB_MAX)
        scopy(tab_title[tab_idx], BR_TITLE_MAX, "Favoris");
    current_url[0] = '\0';
    last_html[0] = '\0';
    digest = wc_fnv1a(addr, 0);
    tags = 1;
    scopy(status, sizeof status, "FAVORIS - CLIC POUR OUVRIR");
    {
        char lb[48];
        unsigned ln = app(lb, 0, "browser: favorites page open ", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)fav_n, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
    }
    render_screen();
}

static void fav_remove(int idx)
{
    if (idx < 0 || idx >= fav_n) return;
    char u[BR_URL_MAX];
    scopy(u, sizeof u, favs[idx]);
    for (int i = idx; i + 1 < fav_n; i++) {
        scopy(favs[i], BR_URL_MAX, favs[i + 1]);
        scopy(fav_title[i], BR_TITLE_MAX, fav_title[i + 1]);
    }
    fav_n--;
    favs[fav_n][0] = '\0';
    fav_title[fav_n][0] = '\0';
    if (fav_sel >= fav_n) fav_sel = fav_n > 0 ? fav_n - 1 : 0;
    fav_edit_active = 0;
    ini_save();
    wc_puts("browser: favorite remove ");
    wc_puts(u);
    wc_puts("\n");
    scopy(status, sizeof status, "FAVORI SUPPRIME");
    if (fav_page && page_mode)
        fav_page_build();
    render_screen();
}

static void fav_rename_start(void)
{
    if (fav_sel < 0 || fav_sel >= fav_n) return;
    fav_edit_active = 1;
    fav_edit_idx = fav_sel;
    scopy(fav_edit_buf, sizeof fav_edit_buf,
          fav_title[fav_sel][0] ? fav_title[fav_sel] : favs[fav_sel]);
    scopy(status, sizeof status, "RENOMMER - ENTREE VALIDER ECHAP ANNULER");
    if (fav_page && page_mode) fav_page_build();
    render_screen();
}

static void fav_rename_commit(void)
{
    fav_edit_active = 0;
    if (fav_edit_idx < 0 || fav_edit_idx >= fav_n) { render_screen(); return; }
    const char *tt = fav_edit_buf;
    while (*tt == ' ') tt++;
    if (*tt == '\0') tt = favs[fav_edit_idx];
    clean_title(fav_title[fav_edit_idx], BR_TITLE_MAX, tt);
    ini_save();
    char lb[BR_URL_MAX + BR_TITLE_MAX + 40];
    unsigned n = app(lb, 0, "browser: favorite rename ", sizeof lb);
    n = app(lb, n, favs[fav_edit_idx], sizeof lb);
    n = app(lb, n, " -> ", sizeof lb);
    n = app(lb, n, fav_title[fav_edit_idx], sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    scopy(status, sizeof status, "FAVORI RENOMME");
    if (fav_page && page_mode) fav_page_build();
    render_screen();
}

static void fav_move(int dir)
{
    int from = fav_sel;
    int to = from + dir;
    if (from < 0 || from >= fav_n || to < 0 || to >= fav_n) return;
    char u[BR_URL_MAX], t[BR_TITLE_MAX];
    scopy(u, sizeof u, favs[from]);
    scopy(t, sizeof t, fav_title[from]);
    scopy(favs[from], BR_URL_MAX, favs[to]);
    scopy(fav_title[from], BR_TITLE_MAX, fav_title[to]);
    scopy(favs[to], BR_URL_MAX, u);
    scopy(fav_title[to], BR_TITLE_MAX, t);
    fav_sel = to;
    ini_save();
    char lb[96];
    unsigned n = app(lb, 0, "browser: favorite move ", sizeof lb);
    n = app_dec(lb, n, (unsigned long)(from + 1), sizeof lb);
    n = app(lb, n, " -> ", sizeof lb);
    n = app_dec(lb, n, (unsigned long)(to + 1), sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    scopy(status, sizeof status, "FAVORI DEPLACE");
    if (fav_page && page_mode) fav_page_build();
    render_screen();
}

static void check_session(const char *url)
{
    session_connected = 0;
    session_cookie[0] = '\0';
    if (url != 0 && url[0] != '\0' &&
        wc_cookie_session(url, session_cookie, sizeof session_cookie) == 1) {
        session_connected = 1;
        say_url("browser: session connecte cookie=", session_cookie);
    } else {
        say_url("browser: session absente url=", url ? url : "");
    }
}

/* Plain substring search inside a bounded HTML buffer. */
static int html_find(const char *s, unsigned n, const char *pat, unsigned from)
{
    unsigned pl = (unsigned)slen(pat);
    if (pl == 0 || from >= n || n - from < pl) return -1;
    for (unsigned i = from; i + pl <= n; i++)
        if (seq_n(s + i, pat, (int)pl)) return (int)i;
    return -1;
}

static int html_has(const char *s, const char *pat)
{
    return html_find(s, (unsigned)slen(s), pat, 0) >= 0;
}

/* Copy one start tag (quote aware) into a NUL-terminated buffer and return
 * the offset just past its '>'. */
static unsigned tag_copy(const char *s, unsigned n, unsigned from,
                         char *out, unsigned cap)
{
    unsigned i = from, o = 0;
    int quote = 0;
    while (i < n) {
        char c = s[i++];
        if (o + 1 < cap) out[o++] = c;
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '>') break;
    }
    out[o] = '\0';
    return i;
}

/* GitHub serves its repository page as a large HTML document whose visible
 * file table sits after embedded JSON and scripts. Build a small, clean page
 * with the repository title and the directory/file list so the normal
 * renderer shows it immediately. */
/* Extract /owner/repo base, README blob path and branch from GitHub HTML. */
static int gh_scan_links(const char *s, unsigned n, char *base, int bcap,
                         char *readme, int rcap, char *branch, int brcap)
{
    base[0] = '\0';
    readme[0] = '\0';
    branch[0] = '\0';
    int base_set = 0;
    unsigned pos = 0;
    while (pos < n) {
        int h = html_find(s, n, "href=\"/", pos);
        if (h < 0) break;
        unsigned st = (unsigned)h + 6;
        unsigned en = st;
        while (en < n && s[en] != '"' && en - st < BR_URL_MAX - 1) en++;
        pos = en;
        char path[BR_URL_MAX];
        unsigned pl = en - st;
        if (pl >= sizeof path) continue;
        for (unsigned i = 0; i < pl; i++) path[i] = s[st + i];
        path[pl] = '\0';
        /* /owner/repo/... needs at least two segments */
        int slashes = 0;
        for (unsigned i = 0; path[i]; i++) if (path[i] == '/') slashes++;
        if (slashes < 2) continue;
        int tb = html_find(path, (unsigned)pl, "/tree/", 0);
        if (tb < 0) tb = html_find(path, (unsigned)pl, "/blob/", 0);
        if (tb < 0) {
            int is = html_find(path, (unsigned)pl, "/issues", 0);
            if (is < 0) is = html_find(path, (unsigned)pl, "/releases", 0);
            if (is < 0) is = html_find(path, (unsigned)pl, "/pulls", 0);
            if (is >= 0 && !base_set && is + 1 < bcap) {
                for (int i = 0; i < is && i + 1 < bcap; i++) base[i] = path[i];
                base[is] = '\0';
                base_set = 1;
            }
            continue;
        }
        if (!base_set && tb + 1 < bcap) {
            for (int i = 0; i < tb && i + 1 < bcap; i++) base[i] = path[i];
            base[tb] = '\0';
            base_set = 1;
        }
        int is_blob = html_find(path, (unsigned)pl, "/blob/", 0) >= 0;
        if (is_blob) {
            const char *fp = path + tb + 6;
            const char *slash = fp;
            while (*slash && *slash != '/') slash++;
            if (!branch[0] && slash > fp) {
                int bl = (int)(slash - fp);
                if (bl < brcap) { for (int i = 0; i < bl; i++) branch[i] = fp[i]; branch[bl] = '\0'; }
            }
            const char *last = slash;
            for (const char *q = slash; *q; q++) if (*q == '/') last = q;
            if (last[0] == '/' && (last[1] == 'R' || last[1] == 'r') &&
                (last[2] == 'E' || last[2] == 'e') &&
                (last[3] == 'A' || last[3] == 'a') &&
                (last[4] == 'D' || last[4] == 'd') &&
                (last[5] == 'M' || last[5] == 'm') &&
                (last[6] == 'E' || last[6] == 'e')) {
                int rl = pl;
                int prefer = (pl >= 9 && path[pl - 3] == 'm' && path[pl - 2] == 'd' && path[pl - 1] == 'd');
                if (!readme[0] || prefer) {
                    if (rl < rcap) {
                        for (int i = 0; i < rl; i++) readme[i] = path[i];
                        readme[rl] = '\0';
                    }
                }
            }
        }
    }
    return base[0] != '\0';
}

static int gh_nav_append(char *out, unsigned *on, unsigned maxout,
                         const char *base, const char *readme, int full)
{
    unsigned o = *on;
    char nav[640];
    unsigned nn = 0;
    nav[nn++] = '<'; nav[nn++] = 'p'; nav[nn++] = '>';
    if (full) {
        nn = h_app(nav, nn, "<a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "\">Code</a> | ", sizeof nav);
        nn = h_app(nav, nn, "<a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "/issues\">Issues</a> | ", sizeof nav);
        nn = h_app(nav, nn, "<a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "/pulls\">Pull requests</a> | ", sizeof nav);
        nn = h_app(nav, nn, "<a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "/releases\">Releases</a>", sizeof nav);
        if (readme[0]) {
            nn = h_app(nav, nn, " | <a href=\"", sizeof nav);
            nn = h_app_esc(nav, nn, readme, sizeof nav);
            nn = h_app(nav, nn, "\">README</a>", sizeof nav);
        }
    } else {
        nn = h_app(nav, nn, "<a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "\">Code</a> | <a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "/issues\">Issues</a> | <a href=\"", sizeof nav);
        nn = h_app_esc(nav, nn, base, sizeof nav);
        nn = h_app(nav, nn, "/releases\">Releases</a>", sizeof nav);
    }
    nn = h_app(nav, nn, "</p>", sizeof nav);
    if (o + nn + 2 >= maxout) return 0;
    for (unsigned i = 0; i < nn; i++) out[o++] = nav[i];
    *on = o;
    return 1;
}

static int github_repo_rewrite(char *s, unsigned n, unsigned *newlen)
{
    unsigned pos = 0;
    int found = 0;
    char ht[BR_TITLE_MAX] = "", hd[300] = "";
    head_extract(s, s + (n > 36000 ? 36000 : n), ht, sizeof ht, hd, sizeof hd);

    unsigned out = 0;
    unsigned cap = BR_PAGE_MAX - 96;
    unsigned src = (unsigned)html_find(s, n, "react-directory-filename-cell", 0);
    if (src == (unsigned)-1 || src < 20000) return 0;
    /* Writing into page[] would overwrite unread source if the table starts
     * early; keep a large safety margin. */
    unsigned maxout = src - 64;
    if (maxout > cap) maxout = cap;

    char rbase[160] = "", rreadme[BR_URL_MAX] = "", rbranch[48] = "";
    gh_scan_links(s, n, rbase, sizeof rbase, rreadme, sizeof rreadme, rbranch, sizeof rbranch);
    char head[1024];
    unsigned hn = 0;
    hn = h_app(head, hn, "<html><head><title>", sizeof head);
    hn = h_app_esc(head, hn, ht[0] ? ht : "GitHub", sizeof head);
    hn = h_app(head, hn, "</title></head><body>", sizeof head);
    for (unsigned i = 0; i < hn && out < maxout; i++) s[out++] = head[i];
    if (rbase[0])
        gh_nav_append(s, &out, maxout, rbase, rreadme, 1);
    {
        const char *popen = "<p>Depot: ";
        for (unsigned i = 0; popen[i] && out + 1 < maxout; i++) s[out++] = popen[i];
        if (rbase[0]) {
            unsigned nn = 0;
            char lb[420];
            nn = h_app(lb, nn, "<a href=\"", sizeof lb);
            nn = h_app_esc(lb, nn, rbase, sizeof lb);
            nn = h_app(lb, nn, "\">", sizeof lb);
            nn = h_app_esc(lb, nn, rbase, sizeof lb);
            nn = h_app(lb, nn, "</a></p>", sizeof lb);
            for (unsigned i = 0; i < nn && out + 1 < maxout; i++) s[out++] = lb[i];
        } else {
            const char *pend = "</p>";
            for (unsigned i = 0; pend[i] && out + 1 < maxout; i++) s[out++] = pend[i];
        }
    }
    {
        const char *pstart = "<p>Fichiers:</p><p>";
        for (unsigned i = 0; pstart[i] && out + 1 < maxout; i++) s[out++] = pstart[i];
    }

    char last_href[BR_URL_MAX] = "";
    int entries = 0;
    while (pos < n && entries < 80) {
        int m = html_find(s, n, "react-directory-filename-cell", pos);
        if (m < 0) break;
        pos = (unsigned)m + 32;
        int a = html_find(s, n, "<a ", pos);
        if (a < 0 || (unsigned)a - pos > 500) continue;
        char tag[480];
        unsigned after = tag_copy(s, n, (unsigned)a, tag, sizeof tag);
        char href[BR_URL_MAX] = "", label[160] = "";
        attr(tag, "href", href, sizeof href);
        attr(tag, "aria-label", label, sizeof label);
        if (href[0] != '/' || label[0] == '\0') continue;
        int ll = slen(label);
        int isdir = 0;
        const char *sufdir = ", (Directory)";
        const char *sufile = ", (File)";
        if (ll > 13 && seq_n(label + ll - 13, sufdir, 13)) { isdir = 1; label[ll - 13] = '\0'; }
        else if (ll > 8 && seq_n(label + ll - 8, sufile, 8)) { label[ll - 8] = '\0'; }
        else continue;
        if (seq(href, last_href)) continue;
        scopy(last_href, sizeof last_href, href);
        if (isdir) {
            int ln = slen(label);
            if (ln + 1 < (int)sizeof label) { label[ln++] = '/'; label[ln] = '\0'; }
        }
        char link[420];
        unsigned ln = 0;
        ln = h_app(link, ln, "<a href=\"", sizeof link);
        ln = h_app_esc(link, ln, href, sizeof link);
        ln = h_app(link, ln, "\">", sizeof link);
        ln = h_app_esc(link, ln, label, sizeof link);
        ln = h_app(link, ln, "</a> ", sizeof link);
        if (out + ln + 32 >= maxout) break;
        for (unsigned i = 0; i < ln; i++) s[out++] = link[i];
        entries++;
        pos = after;
    }
    if (entries == 0) return 0;
    const char *tail = "</p></body></html>";
    for (unsigned i = 0; tail[i] && out + 1 < maxout; i++) s[out++] = tail[i];
    s[out] = '\0';
    *newlen = out;
    return 1;
}

/* GitHub blob pages include the README inside <article class="markdown-body">.
 * Render that article directly instead of paginating through embedded JSON. */
static int github_blob_rewrite(char *s, unsigned n, unsigned *newlen)
{
    unsigned pos = 0;
    int astart = -1;
    while (1) {
        int a = html_find(s, n, "<article", pos);
        if (a < 0) break;
        char tag[320];
        unsigned after = tag_copy(s, n, (unsigned)a, tag, sizeof tag);
        if (html_has(tag, "markdown-body")) { astart = a; break; }
        pos = after;
    }
    if (astart < 0 || (unsigned)astart < 20000) return 0;
    int aend = html_find(s, n, "</article>", (unsigned)astart);
    if (aend < 0) return 0;
    char ht[BR_TITLE_MAX] = "", hd[300] = "";
    head_extract(s, s + (n > 36000 ? 36000 : n), ht, sizeof ht, hd, sizeof hd);
    char head[220];
    unsigned hn = 0;
    hn = h_app(head, hn, "<html><head><title>", sizeof head);
    hn = h_app_esc(head, hn, ht[0] ? ht : "GitHub", sizeof head);
    hn = h_app(head, hn, "</title></head><body>", sizeof head);
    unsigned out = 0;
    unsigned maxout = BR_PAGE_MAX - 96;
    for (unsigned i = 0; i < hn && out < maxout; i++) s[out++] = head[i];
    const char *ap = s + astart;
    const char *aendp = s + aend;
    int anchor_open = 0;
    while (ap < aendp && *ap) {
        if (*ap != '<') {
            if (out + 2 < maxout) s[out++] = *ap;
            ap++;
            continue;
        }
        if (ap + 3 < aendp && ap[1] == '!' && ap[2] == '-' && ap[3] == '-') {
            const char *e = ap + 4;
            while (e + 2 < aendp && !(e[0] == '-' && e[1] == '-' && e[2] == '>')) e++;
            ap = (e + 2 < aendp) ? e + 3 : aendp;
            continue;
        }
        char name[24], body[200];
        int closing = 0;
        const char *after = ap;
        if (!parse_tag(ap, name, sizeof name, body, sizeof body, &closing, &after) ||
            after > aendp) {
            if (out + 5 < maxout) { s[out++] = '&'; s[out++] = 'l'; s[out++] = 't'; s[out++] = ';'; }
            ap++;
            continue;
        }
        if (!closing && tag_is_hidden_block(name)) {
            ap = skip_hidden_element(after, aendp, name);
            continue;
        }
        if (closing && tag_is_hidden_block(name)) { ap = after; continue; }
        if (tag_is(name, "a")) {
            if (closing) {
                if (anchor_open) {
                    const char *cl = "</a>";
                    for (int i = 0; cl[i] && out + 1 < maxout; i++) s[out++] = cl[i];
                    anchor_open = 0;
                }
            } else {
                char href[BR_URL_MAX] = "";
                attr(body, "href", href, sizeof href);
                if (href[0] != '\0' && href[0] != '#') {
                    char op[BR_URL_MAX + 20];
                    unsigned on = 0;
                    on = h_app(op, on, "<a href=\"", sizeof op);
                    on = h_app_esc(op, on, href, sizeof op);
                    on = h_app(op, on, "\">", sizeof op);
                    if (out + on + 8 < maxout) {
                        for (unsigned i = 0; i < on; i++) s[out++] = op[i];
                        anchor_open = 1;
                    }
                }
            }
            ap = after;
            continue;
        }
        int keep = tag_is(name, "h1") || tag_is(name, "h2") || tag_is(name, "h3") ||
                   tag_is(name, "h4") || tag_is(name, "h5") || tag_is(name, "h6") ||
                   tag_is(name, "p") || tag_is(name, "br") || tag_is(name, "li") ||
                   tag_is(name, "ul") || tag_is(name, "ol") || tag_is(name, "pre") ||
                   tag_is(name, "code") || tag_is(name, "blockquote") ||
                   tag_is(name, "strong") || tag_is(name, "b") ||
                   tag_is(name, "em") || tag_is(name, "i") || tag_is(name, "hr") ||
                   tag_is(name, "table") || tag_is(name, "tr") ||
                   tag_is(name, "td") || tag_is(name, "th");
        if (keep) {
            if (out + 34 < maxout) {
                s[out++] = '<';
                if (closing) s[out++] = '/';
                for (int i = 0; name[i] && out + 2 < maxout; i++) s[out++] = name[i];
                s[out++] = '>';
            }
        }
        ap = after;
    }
    const char *tail = "</body></html>";
    for (unsigned i = 0; tail[i] && out + 1 < maxout; i++) s[out++] = tail[i];
    s[out] = '\0';
    *newlen = out;
    return 1;
}

/* Issues list: collect /owner/repo/issues/<id> links with their titles. */
static int github_issues_rewrite(char *s, unsigned n, unsigned *newlen)
{
    int has_route = html_find(s, n, "route-controller\" content=\"issues\"", 0) >= 0 ||
                    html_find(s, n, "issuesIndexContentRoute", 0) >= 0;
    if (!has_route &&
        html_find(s, n, "issues/", 0) < 0 &&
        html_find(s, n, "Issues ·", 0) < 0)
        return 0;
    if (!has_route && html_find(s, n, "Issues ·", 0) < 0)
        return 0;
    char base[160] = "", rd[BR_URL_MAX] = "", br[48] = "";
    if (!gh_scan_links(s, n, base, sizeof base, rd, sizeof rd, br, sizeof br)) return 0;
    char ht[BR_TITLE_MAX] = "", hd[300] = "";
    head_extract(s, s + (n > 36000 ? 36000 : n), ht, sizeof ht, hd, sizeof hd);
    unsigned out = 0, maxout = BR_PAGE_MAX - 128;
    unsigned hn = 0;
    char head[520];
    hn = h_app(head, hn, "<html><head><title>", sizeof head);
    hn = h_app_esc(head, hn, ht[0] ? ht : "GitHub Issues", sizeof head);
    hn = h_app(head, hn, "</title></head><body><h1>Issues</h1>", sizeof head);
    for (unsigned i = 0; i < hn && out < maxout; i++) s[out++] = head[i];
    gh_nav_append(s, &out, maxout, base, rd, 0);
    int count = 0;
    char ids[24][BR_URL_MAX];
    char labels[24][BR_TITLE_MAX];
    /* Static HTML links first. */
    unsigned pos = 0;
    while (pos < n && count < 24) {
        int h = html_find(s, n, "href=\"/", pos);
        if (h < 0) break;
        unsigned st = (unsigned)h + 6, en = st;
        while (en < n && s[en] != '"' && en - st < BR_URL_MAX - 1) en++;
        pos = en;
        char path[BR_URL_MAX];
        unsigned pl = en - st;
        if (pl >= sizeof path) continue;
        for (unsigned i = 0; i < pl; i++) path[i] = s[st + i];
        path[pl] = '\0';
        int isp = html_find(path, pl, "/issues/", 0);
        if (isp <= 0) continue;
        const char *num = path + isp + 8;
        int digits = 0;
        while (num[digits] >= '0' && num[digits] <= '9') digits++;
        if (digits == 0 || num[digits] != '\0') continue;
        int dup = 0;
        for (int k = 0; k < count; k++) if (seq(ids[k], path)) { dup = 1; break; }
        if (dup) continue;
        scopy(ids[count], sizeof ids[count], path);
        labels[count][0] = '\0';
        count++;
    }
    /* GitHub also embeds the issue list as JSON (permalink + issue title). */
    pos = 0;
    while (pos < n && count < 24) {
        int p = html_find(s, n, "\"permalink\":\"https://github.com", pos);
        if (p < 0) break;
        unsigned st = (unsigned)p + 31;
        unsigned en = st;
        while (en < n && s[en] != '"' && en - st < BR_URL_MAX - 1) en++;
        pos = en;
        char path[BR_URL_MAX];
        unsigned pl = en - st;
        if (pl < 9 || pl >= sizeof path) continue;
        for (unsigned i = 0; i < pl; i++) path[i] = s[st + i];
        path[pl] = '\0';
        int isp = html_find(path, pl, "/issues/", 0);
        if (isp <= 0) continue;
        const char *num = path + isp + 8;
        int digits = 0;
        while (num[digits] >= '0' && num[digits] <= '9') digits++;
        if (digits == 0 || num[digits] != '\0') continue;
        int dup = 0;
        for (int k = 0; k < count; k++) if (seq(ids[k], path)) { dup = 1; break; }
        if (dup) continue;
        scopy(ids[count], sizeof ids[count], path);
        labels[count][0] = '\0';
        /* Title as uppercase title string in the same JSON object. */
        unsigned lim = 1400;
        unsigned back = (unsigned)p > lim ? (unsigned)p - lim : 0;
        int tp = -1;
        unsigned q = back;
        while (q + 9 < (unsigned)p) {
            int t = html_find(s, (unsigned)p, "\"title\":\"", q);
            if (t < 0) break;
            tp = t;
            q = (unsigned)t + 9;
        }
        if (tp >= 0) {
            unsigned ts = (unsigned)tp + 9, te = ts;
            while (te < (unsigned)p && s[te] != '"' && te - ts < BR_TITLE_MAX - 1) {
                if (s[te] == '\\' && te + 1 < (unsigned)p) { te += 2; continue; }
                te++;
            }
            unsigned ll = te - ts;
            if (ll < BR_TITLE_MAX) {
                unsigned k = 0;
                for (unsigned z = 0; z < ll && k < BR_TITLE_MAX - 1; z++) {
                    if (s[ts + z] == '\\' && z + 1 < ll) z++;
                    labels[count][k++] = s[ts + z];
                }
                labels[count][k] = '\0';
            }
        }
        count++;
    }
    if (count == 0) {
        const char *none = "<p>Aucune issue ouverte dans ce depot.</p>";
        for (unsigned i = 0; none[i] && out + 1 < maxout; i++) s[out++] = none[i];
    } else {
        for (int k = 0; k < count; k++) {
            char row[BR_URL_MAX + BR_TITLE_MAX + 96];
            unsigned rn = 0;
            rn = h_app(row, rn, "<p><a href=\"", sizeof row);
            rn = h_app_esc(row, rn, ids[k], sizeof row);
            rn = h_app(row, rn, "\">", sizeof row);
            if (labels[k][0]) {
                rn = h_app_esc(row, rn, labels[k], sizeof row);
                const char *suffix = " (issue ";
                rn = h_app(row, rn, suffix, sizeof row);
                const char *num = ids[k] + 1;
                while (*num && !(num[0] == 'i' && num[1] == 's' && num[2] == 's' && num[3] == 'u' && num[4] == 'e' && num[5] == 's' && num[6] == '/')) num++;
                rn = h_app_esc(row, rn, num + 7, sizeof row);
                rn = h_app(row, rn, ")</a></p>", sizeof row);
            } else {
                rn = h_app(row, rn, "Issue ", sizeof row);
                const char *num = ids[k] + 1;
                while (*num && !(num[0] == 'i' && num[1] == 's' && num[2] == 's' && num[3] == 'u' && num[4] == 'e' && num[5] == 's' && num[6] == '/')) num++;
                rn = h_app_esc(row, rn, num + 7, sizeof row);
                rn = h_app(row, rn, "</a></p>", sizeof row);
            }
            if (out + rn + 2 >= maxout) break;
            for (unsigned i = 0; i < rn; i++) s[out++] = row[i];
        }
    }
    const char *tail = "</body></html>";
    for (unsigned i = 0; tail[i] && out + 1 < maxout; i++) s[out++] = tail[i];
    s[out] = '\0';
    *newlen = out;
    return 1;
}

/* Releases list: collect /owner/repo/releases/tag/<tag> links and titles. */
static int github_releases_rewrite(char *s, unsigned n, unsigned *newlen)
{
    if (html_find(s, n, "/releases/tag/", 0) < 0) return 0;
    char base[160] = "", rd[BR_URL_MAX] = "", br[48] = "";
    if (!gh_scan_links(s, n, base, sizeof base, rd, sizeof rd, br, sizeof br)) return 0;
    char ht[BR_TITLE_MAX] = "", hd[300] = "";
    head_extract(s, s + (n > 36000 ? 36000 : n), ht, sizeof ht, hd, sizeof hd);
    unsigned out = 0, maxout = BR_PAGE_MAX - 128;
    unsigned hn = 0;
    char head[520];
    hn = h_app(head, hn, "<html><head><title>", sizeof head);
    hn = h_app_esc(head, hn, ht[0] ? ht : "GitHub Releases", sizeof head);
    hn = h_app(head, hn, "</title></head><body><h1>Releases</h1>", sizeof head);
    for (unsigned i = 0; i < hn && out < maxout; i++) s[out++] = head[i];
    gh_nav_append(s, &out, maxout, base, rd, 0);
    unsigned pos = 0;
    char ids[32][BR_URL_MAX]; char labels[32][BR_TITLE_MAX]; int count = 0;
    while (pos < n && count < 32) {
        int h = html_find(s, n, "href=\"/", pos);
        if (h < 0) break;
        unsigned st = (unsigned)h + 6, en = st;
        while (en < n && s[en] != '"' && en - st < BR_URL_MAX - 1) en++;
        pos = en;
        char path[BR_URL_MAX];
        unsigned pl = en - st;
        if (pl >= sizeof path) continue;
        for (unsigned i = 0; i < pl; i++) path[i] = s[st + i];
        path[pl] = '\0';
        int ist = html_find(path, (unsigned)pl, "/releases/tag/", 0);
        if (ist <= 0) continue;
        int dup = 0;
        for (int k = 0; k < count; k++) if (seq(ids[k], path)) { dup = 1; break; }
        if (dup) continue;
        scopy(ids[count], sizeof ids[count], path);
        labels[count][0] = '\0';
        unsigned lim = en + 500;
        if (lim > n) lim = n;
        int gt = html_find(s, lim, ">", (unsigned)en);
        if (gt >= 0) {
            unsigned ls = (unsigned)gt + 1, le = ls;
            while (le < lim && s[le] != '<' && s[le] != '"' && le - ls < BR_TITLE_MAX - 1) le++;
            if (le > ls + 1) {
                unsigned ll = le - ls;
                for (unsigned k = 0; k < ll; k++) labels[count][k] = s[ls + k];
                labels[count][ll] = '\0';
            }
        }
        if (!labels[count][0]) {
            const char *tag = path + ist + 14;
            scopy(labels[count], BR_TITLE_MAX, tag);
        }
        count++;
    }
    for (int k = 0; k < count; k++) {
        char row[BR_URL_MAX + BR_TITLE_MAX + 64];
        unsigned rn = 0;
        rn = h_app(row, rn, "<p><a href=\"", sizeof row);
        rn = h_app_esc(row, rn, ids[k], sizeof row);
        rn = h_app(row, rn, "\">", sizeof row);
        rn = h_app_esc(row, rn, labels[k], sizeof row);
        rn = h_app(row, rn, "</a></p>", sizeof row);
        if (out + rn + 2 >= maxout) break;
        for (unsigned i = 0; i < rn; i++) s[out++] = row[i];
    }
    const char *tail = "</body></html>";
    for (unsigned i = 0; tail[i] && out + 1 < maxout; i++) s[out++] = tail[i];
    s[out] = '\0';
    *newlen = out;
    return 1;
}

/* Compact, readable server-side view of Google's sign-in pages. The real
 * WebLiteSignIn HTML is a 900 KiB JavaScript page: this keeps the POST form
 * (action, hidden tokens, visible fields and submit button) plus a clear
 * explanation for each step: identifier, password, two-step code, consent,
 * and a clean refusal message when Google or the server rejects the input. */
static int str_eq(const char *a, const char *b)
{
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == '\0' && *b == '\0';
}

static int str_contains_ci(const char *s, const char *w)
{
    if (!s || !w || !w[0]) return 0;
    int wl = slen(w);
    for (; *s; s++) {
        int k = 0;
        while (k < wl) {
            char a = s[k], b = w[k];
            if (!a) break;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            k++;
        }
        if (k == wl) return 1;
    }
    return 0;
}

static int g_ci_has(const char *s, int n, const char *w)
{
    int wl = slen(w);
    if (wl == 0 || n < wl) return 0;
    for (int i = 0; i + wl <= n; i++) {
        int k = 0;
        while (k < wl) {
            char a = s[i + k], b = w[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            k++;
        }
        if (k == wl) return 1;
    }
    return 0;
}

static int g_attr(const char *tag, const char *name, char *out, int cap)
{
    int nl = slen(name);
    for (const char *p = tag; *p; p++) {
        if (p != tag && ((p[-1] >= 'a' && p[-1] <= 'z') ||
                         (p[-1] >= 'A' && p[-1] <= 'Z') ||
                         (p[-1] >= '0' && p[-1] <= '9') || p[-1] == '_' ||
                         p[-1] == '-')) continue;
        int k = 0;
        while (k < nl) {
            char a = p[k], b = name[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            k++;
        }
        if (k != nl) continue;
        p += nl;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        char q = (*p == '"' || *p == '\'') ? *p++ : 0;
        int o = 0;
        while (*p && (q ? *p != q : (*p != ' ' && *p != '>'))) {
            if (o + 1 < cap) out[o++] = *p;
            p++;
        }
        out[o] = '\0';
        return 1;
    }
    if (cap > 0) out[0] = '\0';
    return 0;
}

static void g_unescape(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == '&') {
            if (r[1]=='a' && r[2]=='m' && r[3]=='p' && r[4]==';') { *w++='&'; r+=5; continue; }
            if (r[1]=='q' && r[2]=='u' && r[3]=='o' && r[4]=='t' && r[5]==';') { *w++='"'; r+=6; continue; }
            if (r[1]=='#' && r[2]=='3' && r[3]=='9' && r[4]==';') { *w++='\''; r+=5; continue; }
            if (r[1]=='l' && r[2]=='t' && r[3]==';') { *w++='<'; r+=4; continue; }
            if (r[1]=='g' && r[2]=='t' && r[3]==';') { *w++='>'; r+=4; continue; }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

static int g_find_tag(const char *s, int n, int from, int *ts, int *te,
                      char *name, int ncap, char *body, int bcap)
{
    for (int i = from; i + 2 < n; i++) {
        if (s[i] != '<') continue;
        int j = i + 1;
        if (s[j] == '/' ) continue;
        if (!((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z'))) continue;
        int ns = j;
        while (j < n && j - ns < ncap - 1 &&
               ((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z') ||
                (s[j] >= '0' && s[j] <= '9'))) {
            char c = s[j];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            name[j - ns] = c;
            j++;
        }
        name[j - ns] = '\0';
        int bs = j, b = 0;
        while (j < n && j - bs < bcap - 1 && s[j] != '>') {
            if (s[j] != '\n' && s[j] != '\r' && s[j] != '\t')
                body[b++] = s[j];
            j++;
        }
        body[b] = '\0';
        if (j < n && s[j] == '>') {
            *ts = i; *te = j + 1;
            return 1;
        }
        i = j;
    }
    return 0;
}

static int google_login_rewrite(char *s, unsigned n, unsigned *newlen)
{
    static char act[BR_URL_MAX], action_res[BR_URL_MAX];
    static char hn[BR_HIDDEN_MAX][24], hv[BR_HIDDEN_MAX][BR_FIELD_VAL];
    static char fn[BR_FIELD_MAX][24], fp[BR_FIELD_MAX][48], ft[BR_FIELD_MAX][16];
    static char btn_name[24], btn_val[BR_FIELD_VAL];
    static char out[8192];
    int hn_n = 0, fn_n = 0, found_form = 0;
    btn_name[0] = '\0'; btn_val[0] = '\0';
    act[0] = '\0';
    int is_mock = starts(current_url, "http://10.0.2.2:8080/google-signin/");

    /* Find the first POST form (Google's WebLite page has several forms, the
     * first one is the sign-in form). */
    int from = 0;
    while (1) {
        int ts, te; char tag[32], body[2048];
        if (!g_find_tag(s, (int)n, from, &ts, &te, tag, sizeof tag, body, sizeof body))
            break;
        if (str_eq(tag, "form")) {
            char method[16] = "";
            g_attr(body, "method", method, sizeof method);
            int is_post = 0;
            for (int i = 0; method[i]; i++)
                if ((method[i] | 32) == 'p') { is_post = 1; break; }
            if (is_post) {
                char a[BR_URL_MAX] = "";
                g_attr(body, "action", a, sizeof a);
                g_unescape(a);
                if (a[0]) scopy(act, sizeof act, a);
                else scopy(act, sizeof act, current_url);
                from = te;
                found_form = 1;
                break;
            }
        }
        from = te;
    }
    if (!found_form) {
        if (!is_mock) return 0;
        scopy(act, sizeof act, current_url);
    }
    /* Parse inputs/buttons until the matching </form>. */
    while (found_form) {
        int ts, te; char tag[32], body[2048];
        if (!g_find_tag(s, (int)n, from, &ts, &te, tag, sizeof tag, body, sizeof body))
            break;
        if (str_eq(tag, "form")) break;
        if (str_eq(tag, "input")) {
            char type[16] = "text", name[40] = "", val[BR_FIELD_VAL] = "", ph[80] = "";
            char aria[80] = "", hidden_attr[8] = "";
            g_attr(body, "type", type, sizeof type);
            g_attr(body, "name", name, sizeof name);
            g_attr(body, "value", val, sizeof val);
            g_attr(body, "placeholder", ph, sizeof ph);
            g_attr(body, "aria-label", aria, sizeof aria);
            g_attr(body, "aria-hidden", hidden_attr, sizeof hidden_attr);
            g_unescape(val); g_unescape(ph); g_unescape(aria); g_unescape(name);
            if (name[0] == '\0' || seq(hidden_attr, "true")) { from = te; continue; }
            if (seq_ci(type, "hidden")) {
                if (hn_n < BR_HIDDEN_MAX) {
                    scopy(hn[hn_n], 24, name);
                    scopy(hv[hn_n], BR_FIELD_VAL, val);
                    hn_n++;
                }
            } else if (seq_ci(type, "submit") || seq_ci(type, "button")) {
                if (btn_name[0] == '\0') {
                    scopy(btn_name, sizeof btn_name, name);
                    scopy(btn_val, sizeof btn_val, val[0] ? val : "Suivant");
                }
            } else if (!seq_ci(type, "reset") && !seq_ci(type, "checkbox") &&
                       !seq_ci(type, "radio") && !seq_ci(type, "file")) {
                if (fn_n < BR_FIELD_MAX) {
                    scopy(fn[fn_n], 24, name);
                    scopy(ft[fn_n], sizeof ft[fn_n], type);
                    scopy(fp[fn_n], sizeof fp[fn_n], aria[0] ? aria : ph);
                    fn_n++;
                }
            }
        } else if (str_eq(tag, "button")) {
            char name[40] = "", val[BR_FIELD_VAL] = "";
            g_attr(body, "name", name, sizeof name);
            g_attr(body, "value", val, sizeof val);
            g_unescape(val); g_unescape(name);
            if (name[0] && btn_name[0] == '\0') {
                scopy(btn_name, sizeof btn_name, name);
                scopy(btn_val, sizeof btn_val, val[0] ? val : "Suivant");
            }
        }
        from = te;
    }

    int rejected = str_contains_ci(current_url, "rejected") ||
                   str_contains_ci(current_url, "err=") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "couldn't sign you in") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "couldn\u2019t sign you in") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "n'a pas pu vous connecter") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "compte introuvable") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "mot de passe incorrect") ||
                   g_ci_has(s, (int)(n > 180000 ? 180000 : n), "code incorrect");
    int consent = str_contains_ci(current_url, "consent") ||
                  g_ci_has(s, (int)(n > 120000 ? 120000 : n), "consentement") ||
                  g_ci_has(s, (int)(n > 120000 ? 120000 : n), "autoriser l'acc");
    int twofa = str_contains_ci(current_url, "2fa") ||
                str_contains_ci(current_url, "challenge") ||
                g_ci_has(s, (int)(n > 120000 ? 120000 : n), "code de verification") ||
                g_ci_has(s, (int)(n > 120000 ? 120000 : n), "code a deux etapes") ||
                g_ci_has(s, (int)(n > 120000 ? 120000 : n), "verification code");
    int pw = 0;
    for (int i = 0; i < fn_n; i++) {
        if (seq_ci(ft[i], "password") || seq(fn[i], "Passwd") || seq_ci(fn[i], "password"))
            pw = 1;
        if (seq_ci(fn[i], "code") || seq_ci(fn[i], "totp") || seq_ci(fn[i], "otp") ||
            seq_ci(fn[i], "idvpin") || seq_ci(fn[i], "pin"))
            twofa = 1;
    }
    if (consent) twofa = 0;
    const char *step = rejected ? "rejected" : consent ? "consent" : twofa ? "2fa" :
                       pw ? "password" : "identifier";
    {
        char lb[80]; unsigned k = 0; const char *p = "browser: google step ";
        while (*p) lb[k++] = *p++;
        while (*step) lb[k++] = *step++;
        lb[k++] = '\n';
        wc_write(STDOUT_FILENO, lb, k);
    }

    unsigned o = 0;
    o = h_app(out, o, "<html><head><title>Connexion Google</title></head><body><h1>Connexion Google</h1>", sizeof out);
    if (rejected) {
        if (str_contains_ci(current_url, "err=code") || g_ci_has(s, (int)(n > 180000 ? 180000 : n), "code incorrect"))
            o = h_app(out, o, "<p>Code incorrect. Verifiez le code a deux etapes et reessayez.</p>", sizeof out);
        else if (str_contains_ci(current_url, "err=pw") || g_ci_has(s, (int)(n > 180000 ? 180000 : n), "mot de passe incorrect"))
            o = h_app(out, o, "<p>Mot de passe incorrect. La connexion est refusee, reessayez.</p>", sizeof out);
        else
            o = h_app(out, o, "<p>Connexion refusee : identifiant introuvable ou connexion non acceptee par Google. Verifiez l'adresse e-mail et reessayez.</p>", sizeof out);
        o = h_app(out, o, "<p>Google exige JavaScript pour certaines etapes; WindClone utilise le formulaire simplifie securise par les cookies.</p>", sizeof out);
    } else if (consent) {
        o = h_app(out, o, "<p>Consentement Google : autorisez WindClone a acceder a votre compte pour continuer vers YouTube.</p>", sizeof out);
    } else if (twofa) {
        o = h_app(out, o, "<p>Code a deux etapes demande. Ouvrez l'application Google Authenticator ou consultez le code recu par SMS, puis saisissez-le ci-dessous.</p>", sizeof out);
    } else if (pw) {
        o = h_app(out, o, "<p>Saisissez votre mot de passe Google pour continuer.</p>", sizeof out);
    } else {
        o = h_app(out, o, "<p>Connectez-vous avec votre compte Google pour YouTube.</p>", sizeof out);
    }
    o = h_app(out, o, "<form method=\"POST\" action=\"", sizeof out);
    o = h_app(out, o, act, sizeof out);
    o = h_app(out, o, "\">", sizeof out);
    for (int i = 0; i < hn_n; i++) {
        o = h_app(out, o, "<input type=\"hidden\" name=\"", sizeof out);
        o = h_app(out, o, hn[i], sizeof out);
        o = h_app(out, o, "\" value=\"", sizeof out);
        o = h_app(out, o, hv[i], sizeof out);
        o = h_app(out, o, "\">", sizeof out);
    }
    for (int i = 0; i < fn_n; i++) {
        const char *label = fp[i];
        char lbuf[48];
        if (seq_ci(fn[i], "identifier") || seq_ci(fn[i], "email"))
            label = "Adresse e-mail ou telephone";
        else if (seq_ci(fn[i], "Passwd") || seq_ci(ft[i], "password"))
            label = "Mot de passe";
        else if (seq_ci(fn[i], "code") || seq_ci(fn[i], "totp") || seq_ci(fn[i], "otp") ||
                 seq_ci(fn[i], "Pin"))
            label = "Code de verification (6 chiffres)";
        else if (!label[0]) label = fn[i];
        scopy(lbuf, sizeof lbuf, label);
        o = h_app(out, o, "<p>", sizeof out);
        o = h_app_esc(out, o, lbuf, sizeof out);
        o = h_app(out, o, "<br><input type=\"", sizeof out);
        o = h_app(out, o, seq_ci(ft[i], "password") ? "password" : "text", sizeof out);
        o = h_app(out, o, "\" name=\"", sizeof out);
        o = h_app_esc(out, o, fn[i], sizeof out);
        o = h_app(out, o, "\" placeholder=\"", sizeof out);
        o = h_app_esc(out, o, lbuf, sizeof out);
        o = h_app(out, o, "\"></p>", sizeof out);
    }
    const char *blabel = consent ? "Autoriser" : twofa ? "Valider le code" :
                         pw ? "Se connecter" : "Suivant";
    o = h_app(out, o, "<p><input type=\"submit\"", sizeof out);
    if (btn_name[0]) {
        o = h_app(out, o, " name=\"", sizeof out);
        o = h_app_esc(out, o, btn_name, sizeof out);
        o = h_app(out, o, "\" value=\"", sizeof out);
        o = h_app_esc(out, o, btn_val[0] ? btn_val : blabel, sizeof out);
        o = h_app(out, o, "\">", sizeof out);
    } else {
        o = h_app(out, o, " value=\"", sizeof out);
        o = h_app_esc(out, o, blabel, sizeof out);
        o = h_app(out, o, "\">", sizeof out);
    }
    o = h_app(out, o, "</p></form><p>Session conservee par les cookies persistants de WindClone.</p>"
                      "<p><a href=\"https://www.youtube.com/\">Retour a YouTube</a></p>"
                      "</body></html>", sizeof out);
    if (o + 1 >= BR_PAGE_MAX || o + 1 >= sizeof out) return 0;
    for (unsigned i = 0; i < o; i++) s[i] = out[i];
    s[o] = '\0';
    *newlen = o;
    return 1;
}

/* Google renvoie une page « activez JavaScript » (redirection enablejs)
 * sans aucun resultat quand le client n'execute pas JS. On extrait la
 * requete q= de l'URL de recherche et on interroge DuckDuckGo HTML. */
static int google_search_query(const char *u, char *q, unsigned cap)
{
    if (!(starts(u, "https://www.google.") || starts(u, "http://www.google.") ||
          starts(u, "https://google.") || starts(u, "http://google.")))
        return 0;
    const char *s = 0;
    for (const char *p = u; *p; p++)
        if (seq_n(p, "/search?", 8)) { s = p + 8; break; }
    if (!s) return 0;
    const char *qq = 0;
    for (const char *p = s; *p; p++) {
        if ((p == s || p[-1] == '&') && seq_n(p, "q=", 2)) { qq = p + 2; break; }
    }
    if (!qq) return 0;
    unsigned n = 0;
    for (const char *p = qq; *p && *p != '&' && n + 2 < cap; p++) {
        if (*p == '+') q[n++] = ' ';
        else if (*p == '%' && yt_hex_val(p[1]) >= 0 && yt_hex_val(p[2]) >= 0) {
            q[n++] = (char)(yt_hex_val(p[1]) * 16 + yt_hex_val(p[2]));
            p += 2;
        } else q[n++] = *p;
    }
    while (n > 0 && q[n - 1] == ' ') n--;
    q[n] = '\0';
    return n > 0;
}

/* Query of the last Google search URL typed or clicked, kept so the fallback
 * still knows the words after an HTTP redirect to a consent or JS wall. */
static char g_last_search_q[256];

static int google_needs_js(const char *page, unsigned n)
{
    return html_find(page, n, "httpservice/retry/enablejs", 0) >= 0 ||
           html_find(page, n, "enablejs", 0) >= 0 ||
           html_find(page, n, "/httpservice/retry/", 0) >= 0 ||
           html_find(page, n, "Enable JavaScript to use search", 0) >= 0 ||
           html_find(page, n, "Please click here if you are not redirected", 0) >= 0 ||
           html_find(page, n, "Our systems have detected unusual traffic", 0) >= 0 ||
           html_find(page, n, "consent.google.com", 0) >= 0 ||
           html_find(page, n, "Avant d'acc", 0) >= 0 ||
           html_find(page, n, "Before you continue to Google", 0) >= 0;
}

static int search_result_html(const char *p, unsigned n)
{
    return html_find(p, n, "result__a", 0) >= 0 ||
           html_find(p, n, "uddg=", 0) >= 0 ||
           html_find(p, n, "b_algo", 0) >= 0;
}

static int ddg_challenged(const char *p, unsigned n)
{
    return html_find(p, n, "anomaly.js", 0) >= 0 ||
           html_find(p, n, "Unfortunately, bots use DuckDuckGo", 0) >= 0 ||
           html_find(p, n, "challenge-form", 0) >= 0;
}

static void search_url_with(const char *pre, const char *q, char *out, unsigned cap)
{
    unsigned o = 0;
    for (const char *p = pre; *p && o + 1 < cap; p++) out[o++] = *p;
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)q; *p && o + 4 < cap; p++) {
        unsigned char c = *p;
        if (c == ' ') out[o++] = '+';
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = '\0';
}

static void google_ddg_url(const char *q, char *out, unsigned cap)
{
    if (search_engine[0]) {
        search_url_with(search_engine, q, out, cap);
        return;
    }
    search_url_with("https://html.duckduckgo.com/html/?q=", q, out, cap);
}

static int ci_eq_n(const char *a, const char *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (!x) return 0;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
    }
    return 1;
}

/* Extract the target of <meta http-equiv="refresh" content="0;url=...">.
 * Returns 1 and fills out (still relative) for a delay <= 5 s redirect;
 * javascript: and data: targets are filtered by the caller. */
static int meta_refresh_target(const char *p, unsigned n, char *out, unsigned cap)
{
    unsigned pos = 0;
    while (pos + 5 < n) {
        int hp = html_find(p, n, "<meta", pos);
        if (hp < 0) return 0;
        unsigned i = (unsigned)hp + 5;
        if (i < n) {
            char c = p[i];
            if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/')) { pos = i; continue; }
        }
        unsigned e = i;
        while (e < n && p[e] != '>') e++;
        if (e >= n) return 0;
        pos = e + 1;
        int is_refresh = 0;
        char content[BR_URL_MAX];
        content[0] = '\0';
        unsigned k = i;
        while (k < e) {
            while (k < e && (p[k] == ' ' || p[k] == '\t' || p[k] == '\n' || p[k] == '\r' || p[k] == '/')) k++;
            if (k >= e) break;
            unsigned ns = k;
            while (k < e && p[k] != '=' && p[k] != ' ' && p[k] != '\t' && p[k] != '\n' && p[k] != '\r') k++;
            unsigned nl = k - ns;
            while (k < e && (p[k] == ' ' || p[k] == '\t' || p[k] == '\n' || p[k] == '\r')) k++;
            if (k >= e || p[k] != '=') { if (nl == 0) k++; continue; }
            k++;
            while (k < e && (p[k] == ' ' || p[k] == '\t')) k++;
            char q = 0;
            if (k < e && (p[k] == '"' || p[k] == '\'')) q = p[k++];
            unsigned vs = k;
            if (q) { while (k < e && p[k] != q) k++; }
            else { while (k < e && p[k] != ' ' && p[k] != '\t' && p[k] != '\n' && p[k] != '\r') k++; }
            unsigned vl = k - vs;
            if (q && k < e) k++;
            if (nl == 10 && ci_eq_n(p + ns, "http-equiv", 10) && vl == 7 && ci_eq_n(p + vs, "refresh", 7))
                is_refresh = 1;
            else if (nl == 7 && ci_eq_n(p + ns, "content", 7) && vl > 0) {
                unsigned cpy = vl < sizeof content - 1 ? vl : (unsigned)sizeof content - 1;
                for (unsigned z = 0; z < cpy; z++) content[z] = p[vs + z];
                content[cpy] = '\0';
            }
        }
        if (!is_refresh || !content[0]) continue;
        char *s = content;
        while (*s == ' ' || *s == '\t') s++;
        if (!(*s >= '0' && *s <= '9')) continue;
        int dv = 0;
        while (*s >= '0' && *s <= '9' && dv < 100) dv = dv * 10 + (*s++ - '0');
        if (dv > 5) continue;
        char *u = 0;
        for (char *q = s; *q; q++) {
            if (ci_eq_n(q, "url=", 4) && (q == s || q[-1] == ';' || q[-1] == ' ' || q[-1] == '\t' || q[-1] == ',')) {
                u = q + 4;
                break;
            }
        }
        if (!u) {
            char *semi = s;
            while (*semi && *semi != ';' && *semi != ',') semi++;
            if (*semi) u = semi + 1;
        }
        if (!u) continue;
        while (*u == ' ' || *u == '\t' || *u == '"' || *u == '\'') u++;
        unsigned ul = 0;
        while (*u && *u != '"' && *u != '\'' && *u != ';' && *u != ' ' && *u != '\t' && *u != ',' && ul + 1 < cap) {
            out[ul++] = *u++;
        }
        while (ul > 0 && (out[ul - 1] == ' ' || out[ul - 1] == '\t')) ul--;
        out[ul] = '\0';
        if (ul > 0) return 1;
    }
    return 0;
}

/* A clean local page when Google wants JS and the search repli failed. */
static void search_unavailable_page(const char *q)
{
    unsigned o = 0;
    o = h_app(page, o, "<html><head><title>Recherche indisponible</title></head><body>", BR_PAGE_MAX);
    o = h_app(page, o, "<h1>Google demande JavaScript</h1>", BR_PAGE_MAX);
    o = h_app(page, o, "<p>Les resultats de Google ne sont pas lisibles sans JavaScript. Le repli DuckDuckGo a ete refuse (verification anti-robot) et Bing n'a pas repondu. Reessayez plus tard.</p>", BR_PAGE_MAX);
    o = h_app(page, o, "<p>Requete : ", BR_PAGE_MAX);
    o = h_app_esc(page, o, q, BR_PAGE_MAX);
    o = h_app(page, o, "</p>", BR_PAGE_MAX);
    char ddg[BR_URL_MAX];
    google_ddg_url(q, ddg, sizeof ddg);
    o = h_app(page, o, "<p><a href=\"", BR_PAGE_MAX);
    o = h_app(page, o, ddg, BR_PAGE_MAX);
    o = h_app(page, o, "\">DuckDuckGo HTML</a></p>", BR_PAGE_MAX);
    o = h_app(page, o, "</body></html>", BR_PAGE_MAX);
    if (o >= BR_PAGE_MAX) o = BR_PAGE_MAX - 1;
    page[o] = '\0';
    plen = o;
    log_str("browser: recherche repli indisponible", "");
}

/* Google search without JS: DuckDuckGo HTML first, Bing static HTML as the
 * second repli (DDG answers 202 with a bot challenge on some hosts). */
static int google_ddg_fallback(const char *q)
{
    char ddg[BR_URL_MAX];
    google_ddg_url(q, ddg, sizeof ddg);
    say_url("browser: google sans js -> ", ddg);
    if (fetch_sync(ddg) == 0) {
        unsigned long dn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
        if (dn > 0) {
            page[dn] = '\0';
            if (search_result_html(page, (unsigned)dn) && !ddg_challenged(page, (unsigned)dn)) {
                plen = (unsigned)dn;
                scopy(nav_url, sizeof nav_url, ddg);
                scopy(current_url, sizeof current_url, ddg);
                current_secure = starts(ddg, "https://");
                fetch_result();
                log_str("browser: duckduckgo html results", "");
                return 1;
            }
            if (ddg_challenged(page, (unsigned)dn))
                log_str("browser: duckduckgo challenge anti-robot", "");
            else
                log_str("browser: duckduckgo sans resultat", "");
        }
    }
    char bing[BR_URL_MAX];
    search_url_with("https://www.bing.com/search?q=", q, bing, sizeof bing);
    say_url("browser: recherche repli -> ", bing);
    if (fetch_sync(bing) == 0) {
        unsigned long bn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
        if (bn > 0) {
            page[bn] = '\0';
            if (search_result_html(page, (unsigned)bn)) {
                plen = (unsigned)bn;
                scopy(nav_url, sizeof nav_url, bing);
                scopy(current_url, sizeof current_url, bing);
                current_secure = starts(bing, "https://");
                fetch_result();
                log_str("browser: bing html results", "");
                return 1;
            }
        }
    }
    search_unavailable_page(q);
    fetch_result();
    return 1;
}

static int github_clean_page(char *s, unsigned n, unsigned *newlen)
{
    int gh = html_find(s, n, "github.com/", 0) >= 0 ||
             html_find(s, n, "GitHub", 0) >= 0;
    if (!gh) return 0;
    if (github_repo_rewrite(s, n, newlen)) return 1;
    if (github_blob_rewrite(s, n, newlen)) return 1;
    if (github_releases_rewrite(s, n, newlen)) return 1;
    if (github_issues_rewrite(s, n, newlen)) return 1;
    return 0;
}

#if 0
/* Real child document in an <iframe src="...">: fetch the child HTML over
 * HTTP, keep its <style> blocks and body, and lay it out inside a bordered
 * box in place of the placeholder. No image is involved. */
static char *iframe_child_buf, *iframe_out_buf, *iframe_css_buf;
static unsigned iframe_css_len;
static int iframe_ci_eq(const char *s, int n, const char *w)
{
    int i = 0;
    for (; i < n && w[i]; i++) {
        char a = s[i], b = w[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return i == n && w[i] == '\0';
}
static int iframe_ci_find(const char *s, unsigned n, const char *pat, unsigned from)
{
    unsigned pl = (unsigned)slen(pat);
    if (pl == 0 || from >= n) return -1;
    for (unsigned i = from; i + pl <= n; i++)
        if (iframe_ci_eq(s + i, (int)pl, pat)) return (int)i;
    return -1;
}
static int iframe_tag_attr(const char *tag, int len, const char *name, char *out, int cap)
{
    int i = 0;
    int nl = slen(name);
    while (i < len) {
        while (i < len && (tag[i] == ' ' || tag[i] == '\t' || tag[i] == '\n' || tag[i] == '\r' || tag[i] == '/')) i++;
        int ns = i;
        while (i < len && tag[i] != '=' && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '\n' && tag[i] != '\r' && tag[i] != '>') i++;
        int ne = i;
        while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
        int has = 0, vs = 0, ve = 0;
        if (i < len && tag[i] == '=') {
            i++;
            while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
            char q = 0;
            if (i < len && (tag[i] == '"' || tag[i] == '\'')) { q = tag[i++]; }
            vs = i;
            if (q) { while (i < len && tag[i] != q) i++; ve = i; if (i < len) i++; }
            else { while (i < len && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '>' && tag[i] != '/') i++; ve = i; }
            has = 1;
        }
        if (ne - ns == nl && iframe_ci_eq(tag + ns, ne - ns, name)) {
            if (!has) { if (cap > 0) out[0] = '\0'; return 1; }
            int l = ve - vs;
            if (l > cap - 1) l = cap - 1;
            if (l < 0) l = 0;
            for (int k = 0; k < l; k++) out[k] = tag[vs + k];
            out[l] = '\0';
            return 1;
        }
    }
    return 0;
}
static void iframe_expand_page(const char *base_url)
{
    if (!page || plen == 0) return;
    int first = iframe_ci_find(page, plen, "<iframe", 0);
    if (first < 0) return;
    if (!iframe_child_buf) wc_big_alloc((void **)(void *)&iframe_child_buf, 512u * 1024u);
    if (!iframe_out_buf) wc_big_alloc((void **)(void *)&iframe_out_buf, BR_PAGE_MAX);
    if (!iframe_css_buf) wc_big_alloc((void **)(void *)&iframe_css_buf, 96u * 1024u);
    if (!iframe_child_buf || !iframe_out_buf || !iframe_css_buf) return;
    iframe_css_len = 0;
    unsigned o = 0, i = 0;
    int fetched = 0;
    while (i < plen && o + 64 < BR_PAGE_MAX) {
        int at = iframe_ci_find(page, plen, "<iframe", i);
        if (at < 0) break;
        int p = at + 7;
        if (p < (int)plen && page[p] != ' ' && page[p] != '\t' && page[p] != '\n' && page[p] != '\r' && page[p] != '>') {
            /* not an iframe tag (e.g. <iframes>) */
            while (i <= (unsigned)at && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        int gt = -1, q = 0;
        for (int k = p; k < (int)plen; k++) {
            char c = page[k];
            if (q) { if (c == q) q = 0; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == '>') { gt = k; break; }
        }
        if (gt < 0) break;
        char src[BR_URL_MAX], wv[16], hv[16];
        src[0] = wv[0] = hv[0] = '\0';
        iframe_tag_attr(page + at + 7, gt - (at + 7), "src", src, sizeof src);
        iframe_tag_attr(page + at + 7, gt - (at + 7), "width", wv, sizeof wv);
        iframe_tag_attr(page + at + 7, gt - (at + 7), "height", hv, sizeof hv);
        int end = gt + 1;
        int cl = iframe_ci_find(page, plen, "</iframe>", (unsigned)end);
        if (cl >= 0) end = cl + 9;
        int ok = 0;
        unsigned long bytes = 0;
        unsigned cstart = 0, cend = 0, csty0 = 0, csty1 = 0;
        int has_style = 0;
        char res[BR_URL_MAX];
        res[0] = '\0';
        if (src[0] && fetched < 4) {
            char save[BR_URL_MAX];
            scopy(save, sizeof save, current_url);
            scopy(current_url, sizeof current_url, base_url);
            resolve_link(src, res);
            scopy(current_url, sizeof current_url, save);
            if (starts(res, "http://") || starts(res, "https://")) {
                if (fetch_sync(res) == 0) {
                    bytes = read_net_into((unsigned char *)iframe_child_buf, 512u * 1024u - 1);
                    if (bytes > 0) {
                        iframe_child_buf[bytes] = '\0';
                        int bp = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "<body", 0);
                        if (bp >= 0) {
                            int bg = bp + 5, bq = 0;
                            while (bg < (int)bytes && iframe_child_buf[bg] != '>') {
                                if (bq) { if (iframe_child_buf[bg] == bq) bq = 0; }
                                else if (iframe_child_buf[bg] == '"' || iframe_child_buf[bg] == '\'') bq = iframe_child_buf[bg];
                                bg++;
                            }
                            cstart = (unsigned)(bg < (int)bytes ? bg + 1 : (int)bytes);
                            int be = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "</body", cstart);
                            cend = (unsigned)(be >= 0 ? be : (int)bytes);
                            int sp = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "<style", 0);
                            if (sp >= 0) {
                                int se = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "</style>", (unsigned)sp);
                                if (se >= 0) { csty0 = (unsigned)sp; csty1 = (unsigned)(se + 8); has_style = 1; }
                            }
                            ok = 1;
                        }
                    }
                }
            }
        }
        if (!ok) {
            /* leave the original tag untouched when the child cannot load */
            while (i < (unsigned)end && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        fetched++;
        /* copy parent HTML before the iframe */
        while (i < (unsigned)at && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
        int wpx = 300, hpx = 150;
        for (int k = 0; wv[k] >= '0' && wv[k] <= '9'; k++) { if (k == 0) wpx = 0; wpx = wpx * 10 + (wv[k] - '0'); }
        for (int k = 0; hv[k] >= '0' && hv[k] <= '9'; k++) { if (k == 0) hpx = 0; hpx = hpx * 10 + (hv[k] - '0'); }
        if (wpx < 20) wpx = 300;
        if (hpx < 20) hpx = 150;
        char head[160];
        int hn = app(head, 0, "<div class=\"wc-iframe\" style=\"width:", sizeof head);
        hn = app_dec(head, hn, (unsigned long)wpx, sizeof head);
        hn = app(head, hn, "px;height:", sizeof head);
        hn = app_dec(head, hn, (unsigned long)hpx, sizeof head);
        hn = app(head, hn, "px;overflow:hidden;border:1px solid #94a3b8;background:#ffffff;\">", sizeof head);
        o = h_app(iframe_out_buf, o, head, BR_PAGE_MAX);
        if (has_style) {
            for (unsigned k = csty0; k < csty1 && iframe_css_len + 1 < 96u * 1024u; k++)
                iframe_css_buf[iframe_css_len++] = iframe_child_buf[k];
        }
        for (unsigned k = cstart; k < cend && o + 1 < BR_PAGE_MAX; k++) iframe_out_buf[o++] = iframe_child_buf[k];
        o = h_app(iframe_out_buf, o, "</div>", BR_PAGE_MAX);
        char lb[BR_URL_MAX + 96];
        unsigned ln = app(lb, 0, "browser: iframe child url=", sizeof lb);
        ln = app(lb, ln, res, sizeof lb);
        ln = app(lb, ln, " bytes=", sizeof lb);
        ln = app_dec(lb, ln, bytes, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        i = (unsigned)end;
    }
    if (!fetched) return;
    while (i < plen && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
    /* Child <style> blocks go into the parent <head>: Gumbo keeps them raw
     * there and the CSS applies to the substituted child body. */
    if (iframe_css_len > 0) {
        int hc = iframe_ci_find(iframe_out_buf, o, "</head", 0);
        if (hc >= 0) {
            if (o + iframe_css_len + 1 < BR_PAGE_MAX) {
                for (unsigned k = o; k > (unsigned)hc; k--) iframe_out_buf[k - 1 + iframe_css_len] = iframe_out_buf[k - 1];
                for (unsigned k = 0; k < iframe_css_len; k++) iframe_out_buf[hc + (int)k] = iframe_css_buf[k];
                o += iframe_css_len;
            }
        }
    }
    iframe_out_buf[o] = '\0';
    for (unsigned k = 0; k < o; k++) page[k] = iframe_out_buf[k];
    page[o] = '\0';
    plen = o;
}
#endif
#include "iframe_child.inc"

static void load_fetched(void)
{
    gfx_page_issues_reset();
    br_js_reset_errors();
    nav_loading = 0;
    edge_error_active = 0;
    github_clean_mode = 0;
    google_login_mode = 0;
    if (!fetch_done && !nav_has_url)
        fetch_result();
    int r = read_fetched();
    fetched_is_page = (r == 0);
    if (r != 0) {
        render_html("<html><body><h1>Page indisponible</h1><p>Le fichier /net/fetched n'existe pas. Utilisez Ctrl+L et une adresse locale.</p></body></html>");
        digest = 0;
        tags = 1;
        scopy(status, sizeof status, "AUCUNE PAGE - CTRL+L POUR UNE ADRESSE");
        render_screen();
        return;
    }

    char net[BR_URL_MAX];
    net[0] = '\0';
    if (!nav_has_url) {
        if (wc_net_addr(net, sizeof net) != 0)
            net[0] = '\0';
        else
            strip_default_port(net);
    }
    const char *display = nav_has_url ? nav_url : net;

    /* Direct image navigation. SVG (static subset) and GIF (first frame) get
     * a notice page that also shows the decoded image; AVIF is not decoded
     * and gets a notice page explaining the format, with the file saved. */
    if (!nav_youtube && nav_has_url && display[0] != '\0') {
        int ik = image_body_kind((const unsigned char *)page, plen);
        if (ik == BR_IMG_SVG || ik == BR_IMG_GIF || ik == BR_IMG_AVIF) {
            if (ik == BR_IMG_AVIF)
                save_fetched_to_dir(display, "/Telechargements/", 1);
            unsigned o = 0;
            if (ik == BR_IMG_SVG) {
                o = h_app(htmlbuf, o, "<html><head><title>Image SVG - rendu statique</title></head><body>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<h1>Image SVG : rendu statique seulement</h1>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<p>Les formes, traits, chemins et couleurs de base du SVG sont affiches. Les animations, le texte &lt;text&gt;, clipPath, les filtres et le CSS interne ne sont pas pris en charge.</p>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<img src=\"", sizeof htmlbuf);
                o = h_app(htmlbuf, o, display, sizeof htmlbuf);
                o = h_app(htmlbuf, o, "\" alt=\"Apercu SVG\">", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "</body></html>", sizeof htmlbuf);
                say_url("browser: image notice svg ", display);
            } else if (ik == BR_IMG_GIF) {
                o = h_app(htmlbuf, o, "<html><head><title>Image GIF - premiere image</title></head><body>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<h1>Image GIF : premiere image seulement</h1>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<p>Cette image est au format GIF : seule la premiere image est affichee, les images suivantes d'une animation ne sont pas lues.</p>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<img src=\"", sizeof htmlbuf);
                o = h_app(htmlbuf, o, display, sizeof htmlbuf);
                o = h_app(htmlbuf, o, "\" alt=\"Premiere image GIF\">", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "</body></html>", sizeof htmlbuf);
                say_url("browser: image notice gif ", display);
            } else {
                o = h_app(htmlbuf, o, "<html><head><title>Image AVIF - premiere image</title></head><body>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<h1>Image AVIF : premiere image seulement</h1>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<p>Cette image est au format AVIF (AV1 dans un conteneur ISO), decodee par dav1d. Les images animees AVIF et les sequences ne sont pas lues.</p>", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "<img src=\"", sizeof htmlbuf);
                o = h_app(htmlbuf, o, display, sizeof htmlbuf);
                o = h_app(htmlbuf, o, "\" alt=\"Apercu AVIF\">", sizeof htmlbuf);
                o = h_app(htmlbuf, o, "</body></html>", sizeof htmlbuf);
                say_url("browser: image notice avif ", display);
            }
            if (o >= sizeof htmlbuf) o = sizeof htmlbuf - 1;
            htmlbuf[o] = '\0';
            plen = o;
            for (unsigned z = 0; z < o; z++) page[z] = htmlbuf[z];
            page[o] = '\0';
        }
    }

    /* Unknown extension: a non-HTML body fetched as a page is a file, so save
     * it in /Telechargements and keep the previous page and its address. */
    if (!nav_youtube && nav_has_url && display[0] != '\0' &&
        !body_is_html((const unsigned char *)page, plen)) {
        save_fetched_to_dir(display, "/Telechargements/", 1);
        if (nav_prev_addr[0] != '\0') {
            scopy(addr, sizeof addr, nav_prev_addr);
            addr_len = slen(addr);
            current_secure = starts(addr, "https://");
            addr_edit = starts(addr, "about:home") ? 1 : 0;
            page_mode = addr_edit ? 0 : 1;
        }
        fetched_is_page = 0;
        render_screen();
        return;
    }

    if (display[0] != '\0') {
        scopy(current_url, sizeof current_url, display);
        current_secure = starts(display, "https://");
    }
    check_session(display[0] != '\0' ? display : addr);

    char google_q[256];
    google_q[0] = '\0';
    if (!nav_youtube && nav_has_url && display[0] != '\0') {
        if (!google_search_query(display, google_q, sizeof google_q))
            scopy(google_q, sizeof google_q, g_last_search_q);
        if (google_q[0] && google_needs_js(page, plen)) {
            if (google_ddg_fallback(google_q))
                display = nav_url;
        }
    }

    /* <meta http-equiv="refresh" content="0;url=..."> redirects (HTTP header
     * redirections are followed by the kernel). Up to two hops; if the target
     * is Google's JavaScript wall again, use the DuckDuckGo fallback. */
    if (!nav_youtube && nav_has_url && display[0] != '\0') {
        for (int hop = 0; hop < 2; hop++) {
            char mraw[BR_URL_MAX], murl[BR_URL_MAX];
            if (!meta_refresh_target(page, plen, mraw, sizeof mraw)) break;
            if (starts(mraw, "javascript:") || starts(mraw, "data:")) break;
            if (starts(mraw, "http://") || starts(mraw, "https://"))
                scopy(murl, sizeof murl, mraw);
            else
                resolve_link(mraw, murl);
            if (murl[0] == '\0' || seq(murl, display)) break;
            say_url("browser: meta refresh -> ", murl);
            if (fetch_sync(murl) != 0) break;
            unsigned long rn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
            if (rn == 0) break;
            page[rn] = '\0';
            plen = (unsigned)rn;
            scopy(nav_url, sizeof nav_url, murl);
            display = nav_url;
            scopy(current_url, sizeof current_url, display);
            current_secure = starts(display, "https://");
            fetch_result();
            log_str("browser: meta refresh suivi", "");
            if (google_q[0] && (google_needs_js(page, plen) ||
                                starts(display, "https://consent.google.com/"))) {
                if (google_ddg_fallback(google_q))
                    display = nav_url;
                break;
            }
        }
    }

    if (!nav_youtube && display[0] != '\0') {
        unsigned glen = 0;
        int google_page = starts(display, "https://accounts.google.com/") ||
                          starts(display, "http://accounts.google.com/");
        int google_mock = starts(display, "http://10.0.2.2:8080/google-signin/");
        if (google_page && !str_contains_ci(display, "flowName=WebLiteSignIn")) {
            /* Demande a Google sa page serveur WebLite (formulaire HTML reel,
             * avec les jetons caches et les erreurs d'identifiant). */
            const char *wl = "https://accounts.google.com/v3/signin/identifier?continue=https%3A%2F%2Fwww.youtube.com%2F&service=youtube&flowName=WebLiteSignIn&flowEntry=ServiceLogin";
            if (fetch_sync(wl) == 0) {
                unsigned long rn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
                if (rn > 0) {
                    page[rn] = '\0';
                    plen = (unsigned)rn;
                    char wlb[96];
                    unsigned wk = app(wlb, 0, "browser: google weblite bytes=", sizeof wlb);
                    wk = app_dec(wlb, wk, rn, sizeof wlb);
                    wlb[wk++] = '\n';
                    wc_write(STDOUT_FILENO, wlb, wk);
                }
            }
        }
        if (google_page || google_mock) {
            if (google_login_rewrite(page, plen, &glen)) {
                plen = glen;
                github_clean_mode = 1;
                google_login_mode = 1;
                log_str("browser: google login form", "");
            }
        } else if (github_clean_page(page, plen, &glen)) {
            plen = glen;
            github_clean_mode = 1;
            log_str("browser: github clean html", "");
        }
    }

    if (nav_youtube) {
        log_read();
        char vid[24];
        scopy(vid, sizeof vid, yt_id);
        build_youtube_html(page, vid);
        unsigned hlen = (unsigned)slen(htmlbuf);
        render_html(htmlbuf);
        digest = wc_fnv1a(htmlbuf, hlen);
        plen = hlen;
        if (display[0] != '\0') {
            scopy(addr, sizeof addr, display);
            scopy(current_url, sizeof current_url, display);
            current_secure = starts(display, "https://");
            if (nav_push) hist_add(display, title[0] ? title : "YouTube");
        }
        addr_len = slen(addr);
        addr_edit = 0;
        page_mode = 1;
        if (yt_stream[0] != '\0') scopy(video_url, sizeof video_url, yt_stream);
        /* Auto-load YouTube thumbnail as facade image */
        if (first_img_url[0] != '\0' && !img_loaded) {
            int r = fetch_sync(first_img_url);
            if (r == 0) {
                fetched_is_page = 0;
                unsigned long fl = read_net_into(img_file, BR_IMG_FILE_MAX);
                int w = 0, h = 0;
                int jr = jpeg_decode(img_file, (int)fl, img_rgb, (int)(JPEG_MAX_W * JPEG_MAX_H * 3), &w, &h);
                if (jr == 0) {
                    img_w = w; img_h = h; img_loaded = 1;
                    scopy(img_src, sizeof img_src, first_img_url);
                }
            }
        }
        scopy(tab_url[tab_idx], BR_URL_MAX, current_url);
        scopy(tab_title[tab_idx], BR_TITLE_MAX, title[0] ? title : "YouTube");
        if (display[0] != '\0')
            recent_add(display, title[0] ? title : "YouTube");
        scopy(status, sizeof status, yt_stream[0] ? "YOUTUBE: Entree lire  I miniature" : "YOUTUBE: PAGE REELLE + OEMBED");
        render_screen();
        log_styles();
        log_rendered();
        {
            char lb[40];
            unsigned n = wc_app_str(lb, 0, "browser: links ");
            n = wc_app_dec(lb, n, link_n);
            lb[n] = '\n';
            wc_write(STDOUT_FILENO, lb, n + 1);
        }
        say_url("browser: at ", addr);
        tls[0] = '\0';
        if (current_secure && wc_net_tls(tls, sizeof tls) != 0)
            tls[0] = '\0';
        if (tls[0] != '\0')
            say_url("browser: tls ", tls);
        say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
        if (fetch_done && fetch_ok && fetch_stage == WC_NET_STAGE_OK)
            log_fetch_success(display[0] ? display : addr);
        log_cleaned_text();
        if (yt_extract(current_url)) {
            char yl[64];
            unsigned n = wc_app_str(yl, 0, "browser: youtube video ");
            n = wc_app_str(yl, n, yt_id);
            yl[n] = '\n';
            wc_write(STDOUT_FILENO, yl, n + 1);
        }
        render_screen();               /* clean final view after the log lines */
        return;
    }

    {
        /* Run the page's <script> tags against a small DOM. When a script
         * changes a node, the serialized DOM replaces the raw HTML so the
         * text surface shows the mutation. */
        const char *js_url = display[0] != '\0' ? display : current_url;
        int yt_fb = 0;
        if (js_url && (starts(js_url, "https://www.youtube.com") ||
                       starts(js_url, "https://youtube.com") ||
                       starts(js_url, "http://www.youtube.com") ||
                       starts(js_url, "http://youtube.com")) &&
            !starts(js_url, "https://www.youtube.com/watch") &&
            !starts(js_url, "https://youtube.com/watch")) {
            yt_fb = build_youtube_embedded(page, plen);
            if (!yt_fb &&
                fetch_sync("https://www.youtube.com/results?search_query=trending") == 0) {
                unsigned long sl = read_net_into((unsigned char *)last_html, BR_LAST_MAX);
                last_html[sl] = '\0';
                if (sl > 1000)
                    yt_fb = build_youtube_embedded(last_html, (unsigned)sl);
            }
        }
        /* The compact YouTube home built from ytInitialData is already a
         * clean readable page: skip the site's huge JS bundle, which can
         * exhaust the script budget and crash the JS heap. */
        if (yt_fb) {
            unsigned hl = (unsigned)slen(htmlbuf);
            if (hl > 0 && hl <= BR_PAGE_MAX) {
                for (unsigned z = 0; z < hl; z++) page[z] = htmlbuf[z];
                page[hl] = '\0';
                plen = hl;
                yt_fb = 2;
            }
        }
        /* Fetch child frames and run their own scripts in an isolated heap
         * before the parent page scripts (so the two DOMs never see each
         * other) ; the child body is injected again after the parent run. */
        iframe_prepare_page(display);
        /* The compact Google login form is static HTML: keep it byte-exact
         * instead of running the DOM serializer over the form controls. */
        br_js_live_reset();
        unsigned nlen = (google_login_mode || yt_fb == 2) ? 0 : br_js_run_page(page, plen, js_url, BR_PAGE_MAX);
        /* The JS DOM holds JS_NODE_MAX nodes. On a big real page (Wikipedia:
         * 400 Kio) its serialization is only the start of the document (the
         * sidebar menu), so keep the full HTML when the DOM overflowed. */
        if (nlen != 0 && !br_js_dom_truncated())
            plen = nlen;
        {
            char jsnav[BR_URL_MAX], jspush[BR_URL_MAX];
            jsnav[0] = '\0';
            jspush[0] = '\0';
            br_js_take_push(jspush, sizeof jspush);
            br_js_take_navigation(jsnav, sizeof jsnav);
            if (jspush[0] != '\0') {
                say_url("browser: pushstate ", jspush);
                if (display[0] != '\0')
                    scopy(addr, sizeof addr, jspush);
                addr_len = slen(addr);
                scopy(current_url, sizeof current_url, jspush);
                current_secure = starts(jspush, "https://");
                scopy(tab_url[tab_idx], BR_URL_MAX, current_url);
            } else if (jsnav[0] != '\0' && !seq(jsnav, js_url)) {
                say_url("browser: js navigate ", jsnav);
                fetch_url(jsnav, 0);
                return;
            }
        }
        if (yt_fb) {
            /* Use the embedded-data grid when JS did not build watch links. */
            int has_links = 0;
            unsigned hl = (unsigned)slen(htmlbuf);
            for (unsigned z = 0; z + 17 < hl; z++) {
                if (seq_n(htmlbuf + z, "/watch?v=", 9)) { has_links = 1; break; }
            }
            (void)has_links;
            int page_links = 0;
            for (unsigned z = 0; z + 1 < plen; z++) {
                if (page[z] == '<' && (page[z+1] == 'a' || page[z+1] == 'A')) {
                    unsigned lim = z + 160;
                    if (lim > plen) lim = plen;
                    for (unsigned k = z + 2; k + 9 <= lim; k++) {
                        if (seq_n(page + k, "/watch?v=", 9)) { page_links = 1; break; }
                        if (page[k] == '>') break;
                    }
                }
                if (page_links) break;
            }
            if (!page_links && hl > 0 && hl <= BR_PAGE_MAX) {
                for (unsigned z = 0; z < hl; z++) page[z] = htmlbuf[z];
                page[hl] = '\0';
                plen = hl;
            }
        }
    }
    iframe_finish_page();
    digest = wc_fnv1a(page, plen);
    yt_stream[0] = '\0';
    render_html(page);
    resolve_stream_from_html(page, plen);
    log_read();
    log_styles();
    log_reader_current();

    if (display[0] != '\0') {
        scopy(addr, sizeof addr, display);
        addr_len = slen(addr);
        scopy(current_url, sizeof current_url, display);
        current_secure = starts(display, "https://");
        if (nav_push)
            hist_add(display, title[0] ? title : "Sans titre");
        else if (hist_pos[tab_idx] >= 0 && hist_pos[tab_idx] < hist_n[tab_idx] &&
                 seq(hist[tab_idx][hist_pos[tab_idx]], display) && title[0])
            scopy(hist_title[tab_idx][hist_pos[tab_idx]], BR_TITLE_MAX, title);
        scopy(tab_url[tab_idx], BR_URL_MAX, current_url);
        scopy(tab_title[tab_idx], BR_TITLE_MAX, title[0] ? title : "Sans titre");
        recent_add(display, title[0] ? title : "Sans titre");
    }
    if (addr[0] == '\0')
        scopy(addr, sizeof addr, "http://10.0.2.2:8080/");
    addr_len = slen(addr);

    addr_edit = 0;
    page_mode = 1;
    yt_extract(current_url);
    if (reader_chunks > 1) {
        char rs[48];
        unsigned rn = wc_app_str(rs, 0, "LECTEUR ");
        rn = wc_app_dec(rs, rn, (unsigned long)(reader_chunk + 1));
        rn = wc_app_str(rs, rn, "/");
        rn = wc_app_dec(rs, rn, (unsigned long)reader_chunks);
        rn = wc_app_str(rs, rn, " - [ ] PAGINER");
        rs[rn] = '\0';
        scopy(status, sizeof status, rs);
    } else if (video_url[0] != '\0')
        scopy(status, sizeof status, "VIDEO RESOLUE - Entree pour lire");
    else if (yt_id[0] != '\0' && nav_push)
        scopy(status, sizeof status, "VIDEO YOUTUBE DETECTEE - V");
    else if (session_connected)
        scopy(status, sizeof status, "CONNECTE - PAGE CHARGEE - TAB POUR ADRESSE");
    else
        scopy(status, sizeof status, "PAGE CHARGEE - TAB POUR ADRESSE");
    render_screen();                  /* the screen rows the test waits for */
    log_rendered();                   /* after the draw, as the old browser did */
    {
        char lb[40];
        unsigned n = wc_app_str(lb, 0, "browser: links ");
        n = wc_app_dec(lb, n, link_n);
        lb[n] = '\n';
        wc_write(STDOUT_FILENO, lb, n + 1);
    }
    say_url("browser: at ", addr);
    tls[0] = '\0';
    if (current_secure && wc_net_tls(tls, sizeof tls) != 0)
        tls[0] = '\0';                    /* keep an older https summary out */
    if (tls[0] != '\0')
        say_url("browser: tls ", tls);
    say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
    if (fetch_done && fetch_ok && fetch_stage == WC_NET_STAGE_OK)
        log_fetch_success(display[0] ? display : addr);
    log_cleaned_text();
    if (yt_extract(current_url)) {
        char yl[64];
        unsigned n = wc_app_str(yl, 0, "browser: youtube video ");
        n = wc_app_str(yl, n, yt_id);
        yl[n] = '\n';
        wc_write(STDOUT_FILENO, yl, n + 1);
    }
    render_screen();                   /* clean final view after the log lines */
}

static int str_has(const char *s, const char *sub)
{
    int n = slen(sub);
    if (n == 0) return 1;
    for (int i = 0; s[i] != '\0'; i++) {
        int k = 0;
        while (k < n && s[i + k] == sub[k]) k++;
        if (k == n) return 1;
    }
    return 0;
}

/* Edge-style error page: plain light page, headline, short explanation, a
 * clickable "Reessayer" button that targets the failed URL again, and the
 * Edge error code in small grey type. */
static void edge_error_page(const char *url, const char *title_in, const char *code,
                            const char *head, const char *desc, int logfetch)
{
    nav_loading = 0;
    char h[1400];
    unsigned n = 0;
    n = app(h, n, "<html><head><title>", sizeof h);
    n = app(h, n, title_in, sizeof h);
    n = app(h, n, "</title><style>body{background:#ffffff;color:#1f2937;padding:36px 56px}"
                  "h1{color:#111827;font-size:24px}"
                  ".desc{color:#4b5563;font-size:15px}"
                  ".code{color:#6b7280;font-size:12px}"
                  ".btn{display:inline-block;color:#ffffff;background-color:#0f6cbd;"
                  "padding:9px 18px;border-radius:6px}</style></head><body>", sizeof h);
    n = app(h, n, "<h1>", sizeof h);
    n = app(h, n, head, sizeof h);
    n = app(h, n, "</h1><p class=\"desc\">", sizeof h);
    n = app(h, n, desc, sizeof h);
    n = app(h, n, "</p><table bgcolor=\"#0f6cbd\" cellpadding=\"6\"><tr><td>"
                  "<a href=\"", sizeof h);
    n = app(h, n, url, sizeof h);
    n = app(h, n, "\" style=\"color:#ffffff\"><b>Reessayer</b></a></td></tr></table>"
                  "<p class=\"code\">", sizeof h);
    n = app(h, n, code, sizeof h);
    n = app(h, n, "</p></body></html>", sizeof h);
    h[n < sizeof h ? n : sizeof h - 1] = '\0';
    edge_error_active = 1;
    scopy(edge_error_url, sizeof edge_error_url, url);
    addr_edit = 0;
    page_mode = 1;
    render_html(h);
    digest = wc_fnv1a(page, 0);
    tags = 1;
    scopy(status, sizeof status, code);
    say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
    {
        char lb[BR_URL_MAX + 96];
        unsigned ln = app(lb, 0, "browser: error CODE=", sizeof lb);
        ln = app(lb, ln, code, sizeof lb);
        ln = app(lb, ln, " url=", sizeof lb);
        ln = app(lb, ln, url, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
    }
    say_url("browser: fetch failed ", addr);
    if (logfetch) log_fetch_failure(url);
    render_screen();
    render_screen();                   /* clean final view after the log line */
}

static void error_page(const char *msg)
{
    edge_error_active = 0;
    nav_loading = 0;
    char h[420];
    int n = 0;
    const char *a = "<html><body><h1>Navigation impossible</h1><p>";
    while (*a && n < 400) h[n++] = *a++;
    while (*msg && n < 400) h[n++] = *msg++;
    a = "</p><p>Ctrl+L pour corriger l'adresse.</p></body></html>";
    while (*a && n < 419) h[n++] = *a;
    h[n] = '\0';
    addr_edit = 0;
    page_mode = 1;
    render_html(h);
    digest = wc_fnv1a(page, 0);
    tags = 1;
    scopy(status, sizeof status, msg);
    say_url("browser: fetch failed ", addr);
    render_screen();
    render_screen();                   /* clean final view after the log line */
}

/* Error page for a kernel fetch that failed at a known stage. The certificate
 * failure keeps its red diagnostic page (tests and docs rely on its title);
 * every other network failure gets the Edge-style page and its Edge code. */
static void net_error_page(const char *url)
{
    int cert_fail = fetch_stage == WC_NET_STAGE_CERT;

    if (cert_fail) {
        edge_error_active = 0;
        nav_loading = 0;
        char h[1100];
        unsigned n = 0;
        n = app(h, n, "<html><head><title>CERT REJETEE</title></head>"
                      "<body bgcolor=\"#ff6666\"><h1>CERTIFICAT REJETE</h1>"
                      "<p>Connexion refusee: le certificat n'a pas ete valide.</p>"
                      "<p>Motif: ", sizeof h);
        n = app(h, n, fetch_detail[0] ? fetch_detail : "motif inconnu", sizeof h);
        n = app(h, n, "</p><p>Adresse: ", sizeof h);
        n = app(h, n, url, sizeof h);
        n = app(h, n, "</p><p>Aucune requete HTTP n'a ete envoyee.</p>"
                      "<p>Ctrl+L pour corriger l'adresse.</p></body></html>", sizeof h);
        h[n < sizeof h ? n : sizeof h - 1] = '\0';
        addr_edit = 0;
        page_mode = 1;
        render_html(h);
        digest = wc_fnv1a(page, 0);
        tags = 1;
        say_url("browser: title ", "CERT REJETEE");
        scopy(status, sizeof status, "CERT REJETEE");
        say_url("browser: fetch failed ", addr);
        log_fetch_failure(url);
        render_screen();
        render_screen();
        return;
    }
    const char *code = "ERR_FAILED";
    const char *title_in = "Page introuvable";
    const char *head = "Page introuvable";
    const char *desc = "La page web est peut-etre temporairement indisponible.";
    if (fetch_stage == WC_NET_STAGE_DNS) {
        code = "ERR_NAME_NOT_RESOLVED";
        desc = "Le serveur est introuvable : son nom n'a pas pu etre resolu.";
    } else if (fetch_stage == WC_NET_STAGE_TCP) {
        if (fetch_ms >= 12000) {
            code = "ERR_TIMED_OUT";
            title_in = "Delai depasse";
            head = "Delai depasse";
            desc = "Le serveur met trop de temps a repondre.";
        } else {
            code = "ERR_CONNECTION_REFUSED";
            title_in = "Connexion refusee";
            head = "Connexion refusee";
            desc = "Le site a refuse la connexion.";
        }
    } else if (fetch_stage == WC_NET_STAGE_HTTP) {
        title_in = "Echec HTTP";
        if (str_has(fetch_detail, "fermee avant")) {
            code = "ERR_CONNECTION_CLOSED";
            head = "Connexion fermee";
            desc = "La connexion a ete fermee avant la reponse du serveur.";
        } else if (fetch_code > 0) {
            code = "HTTP ERROR";
            head = "Cette page ne se charge pas";
            desc = "Le serveur a repondu par une erreur HTTP.";
        } else if (str_has(fetch_detail, "delai") || str_has(fetch_detail, "timeout")) {
            code = "ERR_TIMED_OUT";
            head = "Delai depasse";
            desc = "Le serveur met trop de temps a repondre.";
        }
    } else if (fetch_stage == WC_NET_STAGE_TLS) {
        code = "ERR_SSL_PROTOCOL_ERROR";
    }
    if (fetch_stage == WC_NET_STAGE_HTTP && fetch_code > 0) {
        char lb[BR_URL_MAX + 96];
        unsigned ln = app(lb, 0, "browser: error CODE=", sizeof lb);
        ln = app(lb, ln, code, sizeof lb);
        ln = app(lb, ln, " status=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)fetch_code, sizeof lb);
        ln = app(lb, ln, " url=", sizeof lb);
        ln = app(lb, ln, url, sizeof lb);
        lb[ln++] = '\n';
        edge_error_active = 1;
        scopy(edge_error_url, sizeof edge_error_url, url);
        wc_write(STDOUT_FILENO, lb, ln);
        /* keep the Edge-looking page but do not log a second error line */
        char h[1400];
        unsigned n = 0;
        n = app(h, n, "<html><head><title>Echec HTTP</title><style>"
                      "body{background:#ffffff;color:#1f2937;padding:36px 56px}"
                      "h1{color:#111827;font-size:24px}.desc{color:#4b5563;font-size:15px}"
                      ".code{color:#6b7280;font-size:12px}"
                      ".btn{display:inline-block;color:#ffffff;background-color:#0f6cbd;"
                      "padding:9px 18px;border-radius:6px}</style></head><body>"
                      "<h1>Cette page ne se charge pas</h1>"
                      "<p class=\"desc\">Le serveur a repondu par une erreur HTTP ", sizeof h);
        n = app_dec(h, n, (unsigned long)fetch_code, sizeof h);
        n = app(h, n, ".</p><table bgcolor=\"#0f6cbd\" cellpadding=\"6\"><tr><td>"
                      "<a href=\"", sizeof h);
        n = app(h, n, url, sizeof h);
        n = app(h, n, "\" style=\"color:#ffffff\"><b>Reessayer</b></a></td></tr></table>"
                      "<p class=\"code\">HTTP ", sizeof h);
        n = app_dec(h, n, (unsigned long)fetch_code, sizeof h);
        n = app(h, n, "</p></body></html>", sizeof h);
        h[n < sizeof h ? n : sizeof h - 1] = '\0';
        addr_edit = 0;
        page_mode = 1;
        render_html(h);
        digest = wc_fnv1a(page, 0);
        tags = 1;
        scopy(status, sizeof status, title[0] ? title : "Echec HTTP");
        {
            char st[64];
            unsigned sn = app(st, 0, "ECHEC HTTP ", sizeof st);
            sn = app_dec(st, sn, (unsigned long)fetch_code, sizeof st);
            st[sn] = '\0';
            scopy(status, sizeof status, st);
        }
        say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
        say_url("browser: fetch failed ", addr);
        log_fetch_failure(url);
        render_screen();
        render_screen();
        return;
    }
    edge_error_page(url, title_in, code, head, desc, 1);
}

static void home_page(void);

static void nav_stopped(const char *full, const char *prev_addr)
{
    nav_loading = 0;
    if (current_url[0] != '\0')
        scopy(addr, sizeof addr, current_url);
    else
        scopy(addr, sizeof addr, prev_addr);
    addr_len = slen(addr);
    current_secure = starts(addr, "https://");
    addr_edit = 0;
    page_mode = 1;
    fetched_is_page = 0;
    scopy(status, sizeof status, "CHARGEMENT ARRETE");
    say_url("browser: stop ", full);
    render_screen();
}

/* Host part of a URL (no scheme, no port). */
static void host_of(const char *url, char *out, int cap)
{
    const char *p = url;
    if (starts(p, "http://")) p += 7;
    else if (starts(p, "https://")) p += 8;
    int n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && n + 1 < cap)
        out[n++] = *p++;
    out[n] = '\0';
}

static int host_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static int cookie_blocked(const char *host)
{
    for (int i = 0; i < ck_block_n; i++)
        if (host_eq(ck_block[i], host)) return 1;
    return 0;
}

static void cache_path(const char *url, char *out, int cap)
{
    unsigned h = wc_fnv1a(url, slen(url));
    static const char hex[] = "0123456789abcdef";
    int n = app(out, 0, "/cache/c", (unsigned)cap);
    char hx[9];
    for (int i = 0; i < 8; i++) hx[i] = hex[(h >> (28 - i * 4)) & 15];
    hx[8] = '\0';
    n = app(out, (unsigned)n, hx, (unsigned)cap);
    n = app(out, (unsigned)n, ".html", (unsigned)cap);
    out[n] = '\0';
}

static int cache_lookup(const char *url)
{
    char p[40];
    cache_path(url, p, (int)sizeof p);
    long fd = wc_open(p);
    if (fd < 0) return 0;
    char hdr[64];
    int hn = 0;
    while (hn < 60) {
        char ch;
        if (wc_read(fd, &ch, 1) != 1) break;
        if (ch == '\n') break;
        hdr[hn++] = ch;
    }
    wc_close(fd);
    hdr[hn] = '\0';
    if (!starts(hdr, "WC1 ")) return 0;
    const char *q = hdr + 4;
    unsigned long stamp = 0, len = 0;
    while (*q >= '0' && *q <= '9') { stamp = stamp * 10 + (unsigned long)(*q - '0'); q++; }
    if (*q == ' ') q++;
    while (*q >= '0' && *q <= '9') { len = len * 10 + (unsigned long)(*q - '0'); q++; }
    if (len == 0 || len > BR_PAGE_MAX) return 0;
    unsigned long now = wc_ticks();
    if (now < stamp || now - stamp > BR_CACHE_TTL_MS) return 0;
    scopy(fetched_src, sizeof fetched_src, p);
    cache_reading = 1;
    return 1;
}

static void cache_store(const char *url)
{
    if (!starts(url, "http://") || plen == 0 || plen >= BR_PAGE_MAX) return;
    wc_mkdir("/cache", 0755);
    char p[40];
    cache_path(url, p, (int)sizeof p);
    long fd = wc_open_flags(p, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    char hdr[64];
    unsigned n = app(hdr, 0, "WC1 ", sizeof hdr);
    n = app_dec(hdr, n, wc_ticks(), sizeof hdr);
    hdr[n++] = ' ';
    n = app_dec(hdr, n, plen, sizeof hdr);
    hdr[n++] = '\n';
    wc_write(fd, hdr, n);
    wc_write(fd, page, plen);
    wc_close(fd);
    say_url("browser: cache store ", url);
}

static int address_is_search(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') return 0;
    if (starts(s, "http://") || starts(s, "https://") || starts(s, "about:") ||
        starts(s, "edge://") || starts(s, "file:") || starts(s, "ytq:")) return 0;
    if (*s == '/') return 0;
    int space = 0, dot = 0, colon = 0;
    for (const char *p = s; *p; p++) {
        if (*p == ' ') space = 1;
        else if (*p == '.') dot = 1;
        else if (*p == ':') colon = 1;
    }
    if (space) return 1;
    if (dot || colon) return 0;
    return 1;
}

/* Edge's internal version page (edge://version, about:version). */
static void version_page(void)
{
    struct wc_utsname u;
    int have_u = (wc_uname(&u) == 0);
    char h[1700];
    unsigned n = 0;
    n = app(h, n, "<html><head><title>Version</title><style>"
                  "body{background:#ffffff;color:#1f2937;padding:24px 40px}"
                  "h1{color:#0f6cbd;font-size:22px}"
                  "h2{color:#111827;font-size:15px;margin-top:18px}"
                  "p{font-size:13px}code{font-family:monospace;color:#0f172a}"
                  "</style></head><body><h1>Version de WindClone</h1>", sizeof h);
    n = app(h, n, "<h2>Informations systeme</h2><p>Systeme: <code>", sizeof h);
    n = app(h, n, have_u ? u.sysname : "WindClone", sizeof h);
    n = app(h, n, "</code><br>Version: <code>", sizeof h);
    n = app(h, n, have_u && u.release[0] ? u.release : "inconnue", sizeof h);
    n = app(h, n, "</code><br>Noyau: <code>", sizeof h);
    n = app(h, n, have_u && u.version[0] ? u.version : "inconnu", sizeof h);
    n = app(h, n, "</code><br>Machine: <code>", sizeof h);
    n = app(h, n, have_u && u.machine[0] ? u.machine : "x86_64", sizeof h);
    n = app(h, n, "</code></p><h2>Moteur du navigateur</h2>"
                  "<p>HTML5: gumbo-parser 0.10.1 (repli maison)<br>"
                  "CSS: libcss (cascade) et mise en page maison<br>"
                  "JavaScript: Duktape<br>"
                  "TLS: BearSSL, 15 racines<br>"
                  "Reseau: HTTP/1.1 et HTTP/2 (ALPN h2, HPACK RFC 7541) sur TLS 1.2<br>"
                  "Images: JPEG, PNG, GIF, BMP, WebP, SVG, AVIF (dav1d)<br>"
                  "Polices: Selawik, Crimson Text, JetBrains Mono, @font-face TTF</p>"
                  "<p><a href=\"edge://newtab\">Nouvel onglet</a> - "
                  "<a href=\"edge://favorites\">Favoris</a> - "
                  "<a href=\"edge://history\">Historique</a> - "
                  "<a href=\"edge://downloads\">Telechargements</a></p>"
                  "</body></html>", sizeof h);
    h[n < sizeof h ? n : sizeof h - 1] = '\0';
    edge_error_active = 0;
    find_reset_silent();
    dl_open = 0;
    img_mode = 0;
    field_active = 0;
    addr_edit = 0;
    page_mode = 1;
    fav_page = 0;
    ui_newtab = 0;
    scroll = 0;
    render_html(h);
    digest = wc_fnv1a(page, 0);
    tags = 1;
    scopy(addr, sizeof addr, "edge://version");
    addr_len = slen(addr);
    scopy(current_url, sizeof current_url, "edge://version");
    if (tab_idx >= 0 && tab_idx < BR_TAB_MAX) {
        scopy(tab_url[tab_idx], BR_URL_MAX, "edge://version");
        scopy(tab_title[tab_idx], BR_TITLE_MAX, title[0] ? title : "Version");
    }
    scopy(status, sizeof status, "A PROPOS DE WINDCLONE");
    say_url("browser: version page ", "edge://version");
    say_url("browser: title ", title[0] ? title : "Version");
    render_screen();
}

static int fetch_url(const char *input, int kind)
{
    /* Edge internal URLs (edge://newtab, edge://favorites, edge://history,
     * edge://downloads, edge://cookies, edge://version). Unknown ones get an
     * Edge-style error page instead of a search or a network fetch. */
    if (starts(input, "edge://")) {
        say_url("browser: edge url ", input);
        if (starts(input, "edge://newtab") || starts(input, "edge://home")) {
            scopy(addr, sizeof addr, input);
            home_page();
            return 0;
        }
        if (starts(input, "edge://favorites")) { fav_page_open(); return 0; }
        if (starts(input, "edge://history")) {
            const char *q = input + 14;
            if (*q == '?') q++;
            if (starts(q, "q=")) q += 2;
            else q = "";
            history_page_query(q);
            return 0;
        }
        if (starts(input, "edge://downloads")) { dl_open = 0; dl_toggle(); return 0; }
        if (starts(input, "edge://cookies") || starts(input, "edge://settings")) {
            cookie_page();
            return 0;
        }
        if (starts(input, "edge://version")) { version_page(); return 0; }
        say_url("browser: edge unknown ", input);
        edge_error_page(input, "Page introuvable", "ERR_INVALID_URL",
                        "Page introuvable",
                        "Cette adresse edge:// n'existe pas dans WindClone.", 0);
        return -1;
    }
    if (starts(input, "about:version")) { version_page(); return 0; }
    if (starts(input, "about:favoris")) { fav_page_open(); return 0; }
    if (starts(input, "about:historique-del:")) {
        int idx = 0;
        const char *q = input + 21;
        while (*q >= '0' && *q <= '9') { idx = idx * 10 + (*q - '0'); q++; }
        history_delete_idx(idx);
        return 0;
    }
    if (starts(input, "about:vider")) { history_clear_all(); return 0; }
    if (starts(input, "about:historique")) {
        const char *q = input + 16;
        if (*q == '?') q++;
        if (starts(q, "q=")) q += 2;
        else q = "";
        history_page_query(q);
        return 0;
    }
    if (starts(input, "about:cookies")) { cookie_page(); return 0; }
    if (starts(input, "ytq:")) {
        int cap = 0, p = 4;
        while (input[p] >= '0' && input[p] <= '9') { cap = cap * 10 + (input[p] - '0'); p++; }
        yt_quality_cap = cap;
        if (yt_apply_quality("bord")) {
            build_youtube_html("", yt_id);
            digest = wc_fnv1a(htmlbuf, (unsigned)slen(htmlbuf));
            render_html(htmlbuf);
            render_screen();
        }
        return 0;
    }
    /* Simple search: a bare word or a phrase with spaces is not a URL. A
     * host with a dot/colon or a rooted path stays an address. */
    char search_in[BR_URL_MAX];
    if (address_is_search(input)) {
        google_ddg_url(input, search_in, sizeof search_in);
        say_url("browser: address search ", search_in);
        input = search_in;
    }
    char full[BR_URL_MAX], path[BR_URL_MAX], req[BR_URL_MAX + 80];
    char prev_addr[BR_URL_MAX];
    int secure = 0;
    scopy(prev_addr, sizeof prev_addr, addr);
    find_reset_silent();
    dl_open = 0;
    ui_newtab = 0;
    ui_sidebar = 0;
    int m = map_url(input, full, path, &secure);
    if (m == -3) {
        home_page();
        return 0;
    }
    if (m == -2) {
        scopy(addr, sizeof addr, input);
        error_page("Hote non pris en charge: ce noyau ne joint que 10.0.2.2");
        return -1;
    }
    if (m != 0) {
        error_page("Adresse vide");
        return -1;
    }
    /* A typed URL that names a downloadable file (and not a page or a media
     * file the image/video viewers handle) starts a transfer like Edge and
     * leaves the current page in place. Numbered links use the same rule. */
    {
        static const char *const media_exts[] = {
            ".jpg", ".jpeg", ".png", ".gif", ".webp", ".avif", ".bmp", ".ico",
            ".mp4", ".mjpeg", ".mjpg", ".avi"
        };
        if (has_download_ext(full) && !has_video_ext(full) && !has_image_ext(full) &&
            !url_has_ext(full, media_exts, (int)(sizeof media_exts / sizeof media_exts[0]))) {
            say_url("browser: download url ", full);
            download_url(full);
            return 0;
        }
    }

    if (google_search_query(full, g_last_search_q, sizeof g_last_search_q)) {
        /* kept for the fallback after an HTTP redirect */
    } else {
        g_last_search_q[0] = '\0';
    }
    int is_yt = yt_extract(full);
    const char *target = full;
    int req_secure = secure;
    nav_youtube = 0;
    yt_stream[0] = '\0';
    yt_video_url[0] = '\0';
    yt_audio_url[0] = '\0';
    yt_sel_kind = 0;
    yt_clear_fmt(&yt_sel_v);
    yt_clear_fmt(&yt_sel_a);
    yt_clear_fmt(&yt_c_prog);
    yt_clear_fmt(&yt_c_av);
    yt_clear_fmt(&yt_c_aud);
    yt_qv_n = 0;
    yt_quality_cap = 0;
    yt_unsup[0] = '\0';
    yt_last_title[0] = '\0'; yt_last_author[0] = '\0'; yt_last_vid[0] = '\0';
    yt_real_bytes = 0;
    yt_real_ok = 0;
    if (is_yt) {
        say_url("browser: yt link ", full);
        unsigned n = 0;
        const char *o = "https://www.youtube.com/oembed?format=json&url=https://youtu.be/";
        while (*o && n < sizeof req - 1) req[n++] = *o++;
        for (int i = 0; yt_id[i] && n < sizeof req - 1; i++) req[n++] = yt_id[i];
        req[n] = '\0';
        target = req;
        req_secure = 1;
        nav_youtube = 1;
    }

    scopy(nav_prev_addr, sizeof nav_prev_addr, prev_addr);
    scopy(addr, sizeof addr, full);
    addr_len = slen(addr);
    edge_error_active = 0;
    zoom_restore_site(full);
    mute_restore_site(full);
    current_secure = secure;
    scopy(nav_url, sizeof nav_url, full);
    nav_has_url = 1;
    nav_secure = secure;
    nav_push = (kind == 0);
    img_mode = 0;
    char chost[64];
    host_of(full, chost, (int)sizeof chost);
    int ckblk = chost[0] && cookie_blocked(chost);
    if (ckblk) {
        wc_cookie_ctl(3, (long)chost, 0, 0);
        say_url("browser: cookies blocked ", chost);
    }
    /* Log the navigation kind before the cache lookup: a cached page returns
     * early below, and back/forward/reload to a cached URL must still say so
     * (browserreal waits for `browser: back <url>` on a cached page). */
    if (kind == 0) say_url("browser: navigate ", full);
    else if (kind == 1) say_url("browser: back ", full);
    else if (kind == 2) say_url("browser: forward ", full);
    else say_url("browser: reload ", full);
    if (kind == 3)
        say_url("browser: cache bypass ", full);
    else if (!is_yt && starts(full, "http://") && cache_lookup(full)) {
        say_url("browser: cache hit ", full);
        nav_loading = 0;
        fetch_done = 1;
        fetch_ok = 1;
        load_fetched();
        scopy(fetched_src, sizeof fetched_src, fetched_plain);
        cache_reading = 0;
        return 0;
    }

    nav_loading = 1;
    scopy(status, sizeof status, "CHARGEMENT...");
    render_screen();

    /* The boot page may still be arriving; wait for it before replacing the
     * file, so a fast click cannot make SYS_FETCH report EBUSY. */
    int wr = wait_net_idle_mode(200000, 1);
    if (wr < 0) {
        nav_youtube = 0;
        nav_stopped(full, prev_addr);
        return -1;
    }
    if (wr == 0) {
        nav_youtube = 0;
        error_page("Une navigation est deja en cours");
        return -1;
    }

    if (is_yt) {
        /* First fetch the real watch page (best effort, capped by kernel
         * buffers). If streamingData contains a direct URL we keep it; a
         * signatureCipher-only page is reported honestly, then oEmbed gives
         * the title/author. */
        long rr = wc_fetch(full, 1);
        if (rr == 0) {
            int yr = wait_net_idle_mode(12000000, 1);
            if (yr < 0) {
                nav_youtube = 0;
                nav_stopped(full, prev_addr);
                return -1;
            }
            if (yr > 0) {
                unsigned long rn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
                page[rn] = '\0';
                yt_real_bytes = rn;
                yt_real_ok = 1;
                log_yt_real(rn, 1);
                {
                    struct wc_net_status yst;
                    int code = 0;
                    if (wc_net_status(&yst) == 0) code = yst.http_code;
                    char lb[120];
                    unsigned k = app(lb, 0, "browser: yt page http=", sizeof lb);
                    k = app_dec(lb, k, (unsigned long)code, sizeof lb);
                    k = app(lb, k, " bytes=", sizeof lb);
                    k = app_dec(lb, k, rn, sizeof lb);
                    lb[k++] = '\n';
                    wc_write(STDOUT_FILENO, lb, k);
                }
                resolve_stream_from_html(page, (unsigned)rn);
                if (yt_sel_kind == 0) {
                    const char *m = "browser: yt page sans flux direct jouable (streamingData absent, restreint ou signatureCipher)\n";
                    wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
                }
                page[0] = '\0';
            } else {
                log_yt_real(0, 0);
            }
        } else {
            log_yt_real(0, 0);
        }
        wr = wait_net_idle_mode(12000000, 1);
        if (wr < 0) {
            nav_youtube = 0;
            nav_stopped(full, prev_addr);
            return -1;
        }
        if (wr == 0) {
            nav_youtube = 0;
            error_page("Reseau occupe apres la page YouTube");
            return -1;
        }
    }

    /* InnerTube fallback: if no stream resolved from the real page, ask the
     * public InnerTube player API for streamingData. December 2026: the
     * ANDROID client answers with direct URLs (progressive itag 18 and
     * adaptive H.264/AAC); VISIONOS and ANDROID_VR are tried when the first
     * client is refused for a given video. */
    if (is_yt && yt_stream[0] == '\0' && yt_id[0] != '\0') {
        static const char iturl[] = "https://www.youtube.com/youtubei/v1/player?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8";
        static const char *const it_name[3] = { "ANDROID", "VISIONOS", "ANDROID_VR" };
        static const char *const it_ver[3] = { "20.10.38", "1.02", "1.60.19" };
        static const char *const it_extra[3] = {
            ",\"osName\":\"Android\",\"osVersion\":\"14\"", "", ",\"osName\":\"Android\",\"osVersion\":\"12\""
        };
        for (int ci = 0; ci < 3 && yt_stream[0] == '\0'; ci++) {
            char body[512];
            unsigned nb = 0;
            const char *b0 = "{\"videoId\":\"";
            while (*b0 && nb < sizeof body - 1) body[nb++] = *b0++;
            for (int i = 0; yt_id[i] && nb < sizeof body - 1; i++) body[nb++] = yt_id[i];
            const char *b1 = "\",\"context\":{\"client\":{\"clientName\":\"";
            while (*b1 && nb < sizeof body - 1) body[nb++] = *b1++;
            for (const char *q = it_name[ci]; *q && nb < sizeof body - 1; q++) body[nb++] = *q;
            const char *b2 = "\",\"clientVersion\":\"";
            while (*b2 && nb < sizeof body - 1) body[nb++] = *b2++;
            for (const char *q = it_ver[ci]; *q && nb < sizeof body - 1; q++) body[nb++] = *q;
            body[nb++] = '"';
            for (const char *q = it_extra[ci]; *q && nb < sizeof body - 1; q++) body[nb++] = *q;
            const char *b3 = ",\"hl\":\"en\",\"gl\":\"US\"}},\"contentCheckOk\":true,\"racyCheckOk\":true}";
            while (*b3 && nb < sizeof body - 1) body[nb++] = *b3++;
            body[nb] = '\0';
            wr = wait_net_idle_mode(200000, 1);
            if (wr < 0) {
                nav_youtube = 0;
                nav_stopped(full, prev_addr);
                return -1;
            }
            long rr = wc_fetch_post(iturl, 1, body, (long)nb);
            int ir = (rr == 0) ? wait_net_idle_mode(12000000, 1) : 0;
            if (ir < 0) {
                nav_youtube = 0;
                nav_stopped(full, prev_addr);
                return -1;
            }
            if (ir <= 0) continue;
            unsigned long rn = read_net_into((unsigned char *)page, BR_PAGE_MAX);
            page[rn] = '\0';
            {
                struct wc_net_status ist;
                int code = 0;
                if (wc_net_status(&ist) == 0) code = ist.http_code;
                char lb[160];
                unsigned k = app(lb, 0, "browser: yt innertube client=", sizeof lb);
                k = app(lb, k, it_name[ci], sizeof lb);
                k = app(lb, k, " http=", sizeof lb);
                k = app_dec(lb, k, (unsigned long)code, sizeof lb);
                k = app(lb, k, " bytes=", sizeof lb);
                k = app_dec(lb, k, rn, sizeof lb);
                lb[k++] = '\n';
                wc_write(STDOUT_FILENO, lb, k);
            }
            if (yt_parse_streaming(page, (unsigned)rn, "innertube") && yt_stream[0])
                say_url("browser: innertube stream ", yt_stream);
            page[0] = '\0';
        }
        if (yt_stream[0] == '\0') {
            const char *m = "browser: yt aucun flux jouable (page et InnerTube sans URL directe)\n";
            wc_write(STDOUT_FILENO, m, (unsigned)slen(m));
            /* Repli quand Google refuse l'IP datacenter (403/429 sur tous les
             * clients) : on lance la video locale embarquee au lieu de laisser
             * une page morte. */
            static const char local_fb[] = "/media/demo.mp4";
            long ffb = wc_open(local_fb);
            if (ffb >= 0) {
                wc_close(ffb);
                say_url("browser: yt repli local ", local_fb);
                nav_youtube = 0;
                scopy(status, sizeof status, "YOUTUBE BLOQUE - VIDEO LOCALE");
                render_screen();
                play_video_url(local_fb);
                return 0;
            }
        }
    }

    long r = wc_fetch(target, req_secure);
    if (r < 0) {
        nav_youtube = 0;
        if (r == -WC_EBUSY) error_page("Une navigation est deja en cours");
        else if (r == -WC_EAGAIN)
                                edge_error_page(full, "Hors connexion", "ERR_INTERNET_DISCONNECTED",
                            "Hors connexion",
                            "Vous n'etes pas connecte a Internet. Verifiez votre connexion.", 0);
        else error_page("Le noyau a refuse la requete");
        return (int)r;
    }

    wr = wait_net_idle_mode(12000000, 1);
    if (wr < 0) {
        nav_youtube = 0;
        nav_stopped(full, prev_addr);
        return -1;
    }
    if (wr == 0) {
        nav_youtube = 0;
        edge_error_page(full, "Delai depasse", "ERR_TIMED_OUT",
                        "Delai depasse",
                        "Le serveur met trop de temps a repondre.", 0);
        return -1;
    }

    if (!nav_youtube) {
        char fin[BR_URL_MAX];
        if (wc_net_addr(fin, sizeof fin) == 0 && fin[0] != '\0') {
            strip_default_port(fin);
            scopy(nav_url, sizeof nav_url, fin);
            scopy(addr, sizeof addr, fin);
            addr_len = slen(addr);
            current_secure = starts(fin, "https://");
            nav_secure = current_secure;
        }
    }
    fetch_result();
    if (fetch_done && !fetch_ok) {
        nav_youtube = 0;
        net_error_page(full);
        return -1;
    }
    if (ckblk) wc_cookie_ctl(3, (long)chost, 0, 0);
    if (!is_yt && kind != 3 && starts(full, "http://") && read_fetched() == 0)
        cache_store(full);
    load_fetched();
    return 0;
}

/* POST a form body (application/x-www-form-urlencoded) to a resolved URL. */
static int fetch_post(const char *input, const char *body, int blen)
{
    char full[BR_URL_MAX], path[BR_URL_MAX];
    char prev_addr[BR_URL_MAX];
    int secure = 0;
    scopy(prev_addr, sizeof prev_addr, addr);
    int m = map_url(input, full, path, &secure);
    if (m != 0) {
        error_page("Action de formulaire invalide");
        return -1;
    }
    char lb[200];
    unsigned n = wc_app_str(lb, 0, "browser: post ");
    n = wc_app_str(lb, n, full);
    n = wc_app_str(lb, n, " ");
    n = wc_app_dec(lb, n, (unsigned long)blen);
    n = wc_app_str(lb, n, " bytes");
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);

    scopy(nav_prev_addr, sizeof nav_prev_addr, prev_addr);
    scopy(addr, sizeof addr, full);
    addr_len = slen(addr);
    edge_error_active = 0;
    zoom_restore_site(full);
    mute_restore_site(full);
    current_secure = secure;
    scopy(nav_url, sizeof nav_url, full);
    nav_has_url = 1;
    nav_secure = secure;
    nav_push = 1;
    nav_youtube = 0;
    img_mode = 0;
    scopy(status, sizeof status, "ENVOI POST...");
    render_screen();
    int wr = wait_net_idle_mode(200000, 1);
    if (wr < 0) {
        nav_stopped(full, prev_addr);
        return -1;
    }
    if (wr == 0) {
        error_page("Une navigation est deja en cours");
        return -1;
    }
    long r = wc_fetch_post(full, secure, body, (long)blen);
    if (r < 0) {
        error_page("Le noyau a refuse la requete POST");
        return (int)r;
    }
    wr = wait_net_idle_mode(12000000, 1);
    if (wr < 0) {
        nav_stopped(full, prev_addr);
        return -1;
    }
    if (wr == 0) {
        edge_error_page(full, "Delai depasse", "ERR_TIMED_OUT",
                        "Delai depasse",
                        "Le serveur met trop de temps a repondre.", 0);
        return -1;
    }
    {
        char fin[BR_URL_MAX];
        if (wc_net_addr(fin, sizeof fin) == 0 && fin[0] != '\0') {
            strip_default_port(fin);
            scopy(nav_url, sizeof nav_url, fin);
            scopy(addr, sizeof addr, fin);
            addr_len = slen(addr);
            current_secure = starts(fin, "https://");
            nav_secure = current_secure;
        }
    }
    fetch_result();
    if (fetch_done && !fetch_ok) {
        net_error_page(full);
        return -1;
    }
    load_fetched();
    return 0;
}

/* --- input ------------------------------------------------------------ */

static int esc_state, esc_num, esc_mod, esc_mod_phase;
static int esc_modal;   /* ESC seen in a modal state: close it if no CSI follows */

/* Reload the current page (reload button, R key, Ctrl+R). A load already in
 * flight is left alone: the stop button owns that state. */
static void browser_reload(void)
{
    if (nav_loading)
        return;
    if (current_url[0] != '\0' || addr[0] != '\0')
        fetch_url(current_url[0] ? current_url : addr, 3);
}

static void addr_insert(char c)
{
    if (addr_len < BR_URL_MAX - 1) {
        addr[addr_len++] = c;
        addr[addr_len] = '\0';
    }
}

static void tab_save(void)
{
    int t = tab_idx;
    struct br_tab_store *st = &tab_store[t];
    scopy(st->title, BR_TITLE_MAX, tab_title[t]);
    scopy(st->addr, BR_URL_MAX, addr);
    st->addr_len = addr_len;
    scopy(st->url, BR_URL_MAX, current_url);
    scopy(st->status, 64, status);
    st->page_mode = page_mode;
    st->addr_edit = addr_edit;
    st->scroll = scroll;
    st->nlines = nlines > BR_TAB_LINES_SAVE ? BR_TAB_LINES_SAVE : nlines;
    st->link_n = link_n;
    st->current_secure = current_secure;
    for (int i = 0; i < nlines && i < BR_TAB_LINES_SAVE; i++)
        st->lines[i] = lines[i];
    for (int i = 0; i < link_n && i < BR_LINK_MAX; i++)
        scopy(st->links[i], BR_URL_MAX, links[i]);
    st->digest = digest;
    st->tags = tags;
    if (last_html_len > 0 && last_html_len < BR_TAB_HTML_SAVE) {
        for (unsigned i = 0; i < last_html_len; i++)
            st->last_html[i] = last_html[i];
        st->last_html[last_html_len] = '\0';
        st->last_html_len = last_html_len;
        st->last_html_trunc = last_html_trunc;
    } else {
        st->last_html[0] = '\0';
        st->last_html_len = 0;
        st->last_html_trunc = 0;
    }
    scopy(st->first_img_url, BR_URL_MAX, first_img_url);
    scopy(st->video_url, YT_URL_MAX, video_url);
    scopy(st->yt_stream, YT_URL_MAX, yt_stream);
    tab_saved[t] = 1;
    ini_save();
}

static void tab_restore_state(int t)
{
    struct br_tab_store *st = &tab_store[t];
    scopy(title, BR_TITLE_MAX, st->title);
    scopy(tab_title[t], BR_TITLE_MAX, st->title);
    scopy(addr, BR_URL_MAX, st->addr);
    addr_len = st->addr_len;
    scopy(tab_url[t], BR_URL_MAX, st->url);
    scopy(current_url, BR_URL_MAX, st->url);
    scopy(status, sizeof status, st->status);
    page_mode = st->page_mode;
    addr_edit = st->addr_edit;
    scroll = st->scroll;
    nlines = st->nlines;
    link_n = st->link_n;
    current_secure = st->current_secure;
    for (int i = 0; i < nlines && i < BR_TAB_LINES_SAVE; i++)
        lines[i] = st->lines[i];
    for (int i = 0; i < link_n && i < BR_LINK_MAX; i++)
        scopy(links[i], BR_URL_MAX, st->links[i]);
    digest = st->digest;
    tags = st->tags;
    if (st->last_html_len > 0 && st->last_html_len < BR_TAB_HTML_SAVE) {
        for (unsigned i = 0; i < st->last_html_len; i++)
            last_html[i] = st->last_html[i];
        last_html[st->last_html_len] = '\0';
        last_html_len = st->last_html_len;
        last_html_trunc = st->last_html_trunc;
    } else {
        last_html[0] = '\0';
        last_html_len = 0;
        last_html_trunc = 0;
    }
    scopy(first_img_url, BR_URL_MAX, st->first_img_url);
    scopy(video_url, YT_URL_MAX, st->video_url);
    scopy(yt_stream, YT_URL_MAX, st->yt_stream);
    yt_audio_url[0] = '\0';
    img_mode = 0;
    img_loaded = 0;
    ui_newtab = 0;
    ui_sidebar = 0;
    /* Only the first 1 KiB of HTML is kept per tab. A larger page cannot be
     * redrawn from its stored lines, so fetch it again (the page cache makes
     * this immediate): otherwise the previous tab's graphics stay on screen
     * under the restored title and URL. */
    if (st->last_html_len == 0 && page_mode && st->url[0] != '\0' &&
        !starts(st->url, "about:") && !fav_page && !dl_open) {
        say_url("browser: tab restore ", st->url);
        fetch_url(st->url, 3);
        return;
    }
    g_dirty = 1;                     /* rebuild the display list and link hits */
    render_screen();
    say_url("browser: tab restore ", addr[0] != '\0' ? addr : "about:home");
    say_url("browser: at ", addr[0] != '\0' ? addr : "about:home");
    say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
}

static void hist_back(void)
{
    int t = tab_idx;
    if (hist_pos[t] > 0) {
        hist_pos[t]--;
        fetch_url(hist[t][hist_pos[t]], 1);
    }
}

static void hist_forward(void)
{
    int t = tab_idx;
    if (hist_pos[t] + 1 < hist_n[t]) {
        hist_pos[t]++;
        fetch_url(hist[t][hist_pos[t]], 2);
    }
}

static void tab_switch(int i)
{
    if (i < 0 || i >= tab_count || i == tab_idx) return;
    tab_save();
    tab_idx = i;
    img_mode = 0;
    find_reset_silent();
    dl_open = 0;
    menu_open = 0;
    popup_open = 0;
    field_active = 0;
    field_focus = 0;
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab switch ");
    n = wc_app_dec(lb, n, (unsigned long)(tab_idx + 1));
    n = wc_app_str(lb, n, "/");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    if (tab_saved[i])
        tab_restore_state(i);
    else if (tab_url[i][0] != '\0')
        fetch_url(tab_url[i], 3);
    else
        home_page();
}

/* Load a tab that was opened in the background right away. The kernel runs
 * one network fetch at a time, so the active page is parked in its store, the
 * target is fetched through the normal pipeline with screen output silenced
 * (br_bg_load), then the active page is put back on screen. Selecting the
 * tab later does no network work: its store already holds the loaded page. */
static void tab_load_in_background(int t)
{
    if (t < 0 || t >= tab_count || t >= BR_TAB_MAX || tab_saved[t]) return;
    char url[BR_URL_MAX];
    scopy(url, sizeof url, tab_url[t]);
    if (url[0] == '\0') return;
    int active = tab_idx;
    int keep_dl = dl_open;
    tab_save();
    tab_loading[t] = 1;
    render_screen();                 /* spinner on tab t, active page untouched */
    tab_idx = t;
    img_mode = 0;
    find_reset_silent();
    dl_open = 0;
    menu_open = 0;
    popup_open = 0;
    field_active = 0;
    field_focus = 0;
    addr_edit = 0;
    page_mode = 0;
    char lb[220];
    unsigned n = wc_app_str(lb, 0, "browser: tab loading ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    n = wc_app_str(lb, n, "/");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    n = wc_app_str(lb, n, " ");
    n = wc_app_str(lb, n, url);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    br_bg_load = 1;
    fetch_url(url, 0);
    br_bg_load = 0;
    tab_loading[t] = 0;
    tab_save();                      /* store title, lines, links, HTML */
    const char *tt = tab_title[t][0] ? tab_title[t] : url;
    n = wc_app_str(lb, 0, "browser: tab loaded ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    n = wc_app_str(lb, n, "/");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    n = wc_app_str(lb, n, " ");
    n = wc_app_str(lb, n, tt);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    tab_idx = active;
    dl_open = keep_dl;
    if (tab_saved[active])
        tab_restore_state(active);
    else
        home_page();
    render_screen();
}

/* Open a URL in a new tab kept in the background, like Edge's middle click on
 * a link: the active tab stays live on screen while the new tab loads its
 * page immediately in the background. */
/* Shift+click on a link: open the target in a second browser window, the way
 * Edge opens a new window. wc_spawn_window starts a fresh browser process
 * with the URL argument; if the window cannot be spawned, fall back to a new
 * foreground tab so the click never does nothing. */
static void browser_open_new_window(const char *url)
{
    say_url("browser: new window ", url);
    char *av[2];
    av[0] = (char *)"/bin/browser";
    av[1] = (char *)url;
    long pid = wc_spawn_window("/bin/browser", 2, av);
    if (pid < 0) {
        log_str("browser: new window failed", "");
        tab_new();
        fetch_url(url, 0);
    }
}

static void tab_open_background(const char *url)
{
    if (tab_count >= BR_TAB_MAX) {
        wc_puts("browser: tab background full\n");
        scopy(status, sizeof status, "MAXIMUM 8 ONGLETS");
        render_screen();
        return;
    }
    tab_save();
    int t = tab_count++;
    tab_saved[t] = 0;
    tab_muted[t] = 0;
    tab_pinned[t] = 0;
    tab_loading[t] = 0;
    scopy(tab_url[t], BR_URL_MAX, url);
    scopy(tab_title[t], BR_TITLE_MAX, url[0] != '\0' ? url : "Nouvel onglet");
    hist_n[t] = 0;
    hist_pos[t] = -1;
    for (int h = 0; h < BR_HIST_MAX; h++) {
        hist[t][h][0] = '\0';
        hist_title[t][h][0] = '\0';
    }
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab background ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    n = wc_app_str(lb, n, "/");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    tab_load_in_background(t);
    ini_save();
}

static void tab_new(void)
{
    if (tab_count >= BR_TAB_MAX) {
        scopy(status, sizeof status, "MAXIMUM 8 ONGLETS");
        render_screen();
        return;
    }
    tab_save();
    tab_count++;
    tab_idx = tab_count - 1;
    tab_saved[tab_idx] = 0;
    tab_muted[tab_idx] = 0;
    tab_pinned[tab_idx] = 0;
    tab_loading[tab_idx] = 0;
    tab_url[tab_idx][0] = '\0';
    tab_title[tab_idx][0] = '\0';
    hist_n[tab_idx] = 0;
    hist_pos[tab_idx] = -1;
    for (int h = 0; h < BR_HIST_MAX; h++) {
        hist[tab_idx][h][0] = '\0';
        hist_title[tab_idx][h][0] = '\0';
    }
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab new ");
    n = wc_app_dec(lb, n, (unsigned long)(tab_idx + 1));
    n = wc_app_str(lb, n, "/");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    home_page();
    tab_saved[tab_idx] = 1;
    ini_save();
}

static void closed_capture(void)
{
    tab_save();
    if (closed_valid >= BR_CLOSED_MAX) closed_valid = BR_CLOSED_MAX - 1;
    for (int k = closed_valid; k > 0; k--) {
        closed_store[k] = closed_store[k - 1];
        closed_hist_n[k] = closed_hist_n[k - 1];
        closed_hist_pos[k] = closed_hist_pos[k - 1];
        closed_muted[k] = closed_muted[k - 1];
        for (int h = 0; h < BR_HIST_MAX; h++) {
            scopy(closed_hist[k][h], BR_URL_MAX, closed_hist[k - 1][h]);
            scopy(closed_hist_title[k][h], BR_TITLE_MAX, closed_hist_title[k - 1][h]);
        }
    }
    closed_store[0] = tab_store[tab_idx];
    int hn = hist_n[tab_idx];
    if (hn < 0) hn = 0;
    if (hn > BR_HIST_MAX) hn = BR_HIST_MAX;
    closed_hist_n[0] = hn;
    closed_hist_pos[0] = hist_pos[tab_idx];
    for (int h = 0; h < hn; h++) {
        scopy(closed_hist[0][h], BR_URL_MAX, hist[tab_idx][h]);
        scopy(closed_hist_title[0][h], BR_TITLE_MAX, hist_title[tab_idx][h]);
    }
    closed_muted[0] = tab_muted[tab_idx];
    closed_valid++;
}

static void tab_reopen(void)
{
    if (closed_valid <= 0) {
        wc_puts("browser: tab reopen none\n");
        scopy(status, sizeof status, "AUCUN ONGLET FERME A ROUSVRIR");
        scopy(gfx_toast, sizeof gfx_toast, "AUCUN ONGLET FERME A ROUSVRIR");
        gfx_toast_until = wc_ticks() + 180;
        render_screen();
        return;
    }
    if (tab_count >= BR_TAB_MAX) {
        wc_puts("browser: tab reopen max\n");
        scopy(status, sizeof status, "MAXIMUM 8 ONGLETS");
        scopy(gfx_toast, sizeof gfx_toast, "MAXIMUM 8 ONGLETS");
        gfx_toast_until = wc_ticks() + 180;
        render_screen();
        return;
    }
    tab_save();
    int t = tab_count++;
    tab_store[t] = closed_store[0];
    tab_saved[t] = 1;
    scopy(tab_url[t], BR_URL_MAX, closed_store[0].url);
    scopy(tab_title[t], BR_TITLE_MAX, closed_store[0].title[0] ? closed_store[0].title : "Sans titre");
    for (int h = 0; h < closed_hist_n[0]; h++) {
        scopy(hist[t][h], BR_URL_MAX, closed_hist[0][h]);
        scopy(hist_title[t][h], BR_TITLE_MAX, closed_hist_title[0][h]);
    }
    hist_n[t] = closed_hist_n[0];
    hist_pos[t] = closed_hist_pos[0];
    tab_muted[t] = closed_muted[0];
    tab_pinned[t] = 0;
    tab_loading[t] = 0;
    tab_idx = t;
    img_mode = 0;
    find_reset_silent();
    dl_open = 0;
    char lb[384];
    unsigned n = wc_app_str(lb, 0, "browser: tab reopen ");
    n = wc_app_str(lb, n, closed_store[0].url[0] ? closed_store[0].url : "about:home");
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    char hb[96];
    n = wc_app_str(hb, 0, "browser: tab reopen history=");
    n = wc_app_dec(hb, n, (unsigned long)(closed_hist_pos[0] + 1));
    n = wc_app_str(hb, n, "/");
    n = wc_app_dec(hb, n, (unsigned long)closed_hist_n[0]);
    hb[n++] = '\n';
    wc_write(STDOUT_FILENO, hb, n);
    closed_valid--;
    for (int k = 0; k < closed_valid; k++) {
        closed_store[k] = closed_store[k + 1];
        closed_hist_n[k] = closed_hist_n[k + 1];
        closed_hist_pos[k] = closed_hist_pos[k + 1];
        closed_muted[k] = closed_muted[k + 1];
        for (int h = 0; h < BR_HIST_MAX; h++) {
            scopy(closed_hist[k][h], BR_URL_MAX, closed_hist[k + 1][h]);
            scopy(closed_hist_title[k][h], BR_TITLE_MAX, closed_hist_title[k + 1][h]);
        }
    }
    tab_restore_state(t);
    ini_save();
}

static void tab_close(void)
{
    closed_capture();
    if (tab_count <= 1) {
        tab_muted[tab_idx] = 0;
        tab_loading[tab_idx] = 0;
        menu_open = 0;
        popup_open = 0;
        field_active = 0;
        field_focus = 0;
        wc_puts("browser: tab close onglets 1\n");
        home_page();
        return;
    }
    for (int i = tab_idx; i + 1 < tab_count; i++) {
        scopy(tab_url[i], BR_URL_MAX, tab_url[i + 1]);
        scopy(tab_title[i], BR_TITLE_MAX, tab_title[i + 1]);
        hist_n[i] = hist_n[i + 1];
        hist_pos[i] = hist_pos[i + 1];
        for (int h = 0; h < hist_n[i] && h < BR_HIST_MAX; h++) {
            scopy(hist[i][h], BR_URL_MAX, hist[i + 1][h]);
            scopy(hist_title[i][h], BR_TITLE_MAX, hist_title[i + 1][h]);
        }
        tab_store[i] = tab_store[i + 1];
        tab_saved[i] = tab_saved[i + 1];
        tab_muted[i] = tab_muted[i + 1];
        tab_pinned[i] = tab_pinned[i + 1];
        tab_loading[i] = tab_loading[i + 1];
    }
    tab_count--;
    if (tab_idx >= tab_count) tab_idx = tab_count - 1;
    tab_url[tab_count][0] = '\0';
    tab_title[tab_count][0] = '\0';
    hist_n[tab_count] = 0;
    hist_pos[tab_count] = -1;
    tab_saved[tab_count] = 0;
    tab_muted[tab_count] = 0;
    tab_pinned[tab_count] = 0;
    tab_loading[tab_count] = 0;
    img_mode = 0;
    find_reset_silent();
    dl_open = 0;
    menu_open = 0;
    popup_open = 0;
    field_active = 0;
    field_focus = 0;
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab close onglets ");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    if (tab_saved[tab_idx])
        tab_restore_state(tab_idx);
    else if (tab_url[tab_idx][0] != '\0')
        fetch_url(tab_url[tab_idx], 3);
    else
        home_page();
}

/* --- tab strip gestures: pin, drag reorder, middle-click close --------- */

/* Byte-wise swap: the per-slot arrays are large (history, saved HTML) and the
 * browser BSS is tight, so slots trade places in place, without a copy. */
static void tab_swap_bytes(void *a, void *b, unsigned long n)
{
    unsigned char *pa = (unsigned char *)a, *pb = (unsigned char *)b;
    for (unsigned long i = 0; i < n; i++) {
        unsigned char t = pa[i];
        pa[i] = pb[i];
        pb[i] = t;
    }
}

static void tab_swap_slots(int a, int b)
{
    tab_swap_bytes(tab_url[a], tab_url[b], sizeof tab_url[a]);
    tab_swap_bytes(tab_title[a], tab_title[b], sizeof tab_title[a]);
    tab_swap_bytes(&hist_n[a], &hist_n[b], sizeof hist_n[a]);
    tab_swap_bytes(&hist_pos[a], &hist_pos[b], sizeof hist_pos[a]);
    tab_swap_bytes(hist[a], hist[b], sizeof hist[a]);
    tab_swap_bytes(hist_title[a], hist_title[b], sizeof hist_title[a]);
    tab_swap_bytes(&tab_store[a], &tab_store[b], sizeof tab_store[a]);
    tab_swap_bytes(&tab_saved[a], &tab_saved[b], sizeof tab_saved[a]);
    tab_swap_bytes(&tab_muted[a], &tab_muted[b], sizeof tab_muted[a]);
    tab_swap_bytes(&tab_pinned[a], &tab_pinned[b], sizeof tab_pinned[a]);
    tab_swap_bytes(&tab_loading[a], &tab_loading[b], sizeof tab_loading[a]);
    if (tab_idx == a) tab_idx = b;
    else if (tab_idx == b) tab_idx = a;
}

/* Move slot from to index to by adjacent swaps; the active page (live globals)
 * follows its slot through tab_idx, so nothing has to be saved or restored. */
static void tab_move_slot(int from, int to)
{
    if (from < 0 || from >= tab_count || to < 0 || to >= tab_count || from == to) return;
    while (from < to) { tab_swap_slots(from, from + 1); from++; }
    while (from > to) { tab_swap_slots(from, from - 1); from--; }
}

static void tab_move_and_log(int from, int to)
{
    if (from == to) return;
    tab_move_slot(from, to);
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab reorder ");
    n = wc_app_dec(lb, n, (unsigned long)(from + 1));
    lb[n++] = ' ';
    n = wc_app_dec(lb, n, (unsigned long)(to + 1));
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
}

/* Pin/unpin a tab. Pinned tabs form a compact icon group at the left: pinning
 * moves the tab after the last pinned one, unpinning moves it just after the
 * remaining pinned group. */
static void tab_pin_toggle(int t)
{
    if (t < 0 || t >= tab_count) return;
    int on = !tab_pinned[t];
    tab_pinned[t] = on;
    int dest = 0;
    for (int i = 0; i < tab_count; i++)
        if (i != t && tab_pinned[i]) dest++;
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab pin ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    n = wc_app_str(lb, n, on ? " on\n" : " off\n");
    wc_write(STDOUT_FILENO, lb, n);
    tab_move_and_log(t, dest);
    render_screen();
}

/* Snapshot a slot for Ctrl+Shift+T without activating it. */
static void closed_capture_of(int t)
{
    if (t == tab_idx) { closed_capture(); return; }
    if (t < 0 || t >= BR_TAB_MAX) return;
    if (closed_valid >= BR_CLOSED_MAX) closed_valid = BR_CLOSED_MAX - 1;
    for (int k = closed_valid; k > 0; k--) {
        closed_store[k] = closed_store[k - 1];
        closed_hist_n[k] = closed_hist_n[k - 1];
        closed_hist_pos[k] = closed_hist_pos[k - 1];
        closed_muted[k] = closed_muted[k - 1];
        for (int h = 0; h < BR_HIST_MAX; h++) {
            scopy(closed_hist[k][h], BR_URL_MAX, closed_hist[k - 1][h]);
            scopy(closed_hist_title[k][h], BR_TITLE_MAX, closed_hist_title[k - 1][h]);
        }
    }
    closed_store[0] = tab_store[t];
    if (!tab_saved[t]) {
        scopy(closed_store[0].url, BR_URL_MAX, tab_url[t]);
        scopy(closed_store[0].title, BR_TITLE_MAX, tab_title[t][0] ? tab_title[t] : "Sans titre");
    }
    int hn = hist_n[t];
    if (hn < 0) hn = 0;
    if (hn > BR_HIST_MAX) hn = BR_HIST_MAX;
    closed_hist_n[0] = hn;
    closed_hist_pos[0] = hist_pos[t];
    for (int h = 0; h < hn; h++) {
        scopy(closed_hist[0][h], BR_URL_MAX, hist[t][h]);
        scopy(closed_hist_title[0][h], BR_TITLE_MAX, hist_title[t][h]);
    }
    closed_muted[0] = tab_muted[t];
    if (tab_saved[t]) closed_valid++;
}

/* Middle-click close: the active tab closes like Ctrl+W; a background tab is
 * dropped in place and the live page stays untouched. */
static void tab_close_at(int t)
{
    if (t < 0 || t >= tab_count) return;
    char lb[64];
    unsigned n = wc_app_str(lb, 0, "browser: tab middle close ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    if (t == tab_idx) { tab_close(); render_screen(); return; }
    closed_capture_of(t);
    for (int i = t; i + 1 < tab_count; i++) {
        scopy(tab_url[i], BR_URL_MAX, tab_url[i + 1]);
        scopy(tab_title[i], BR_TITLE_MAX, tab_title[i + 1]);
        hist_n[i] = hist_n[i + 1];
        hist_pos[i] = hist_pos[i + 1];
        for (int h = 0; h < BR_HIST_MAX; h++) {
            scopy(hist[i][h], BR_URL_MAX, hist[i + 1][h]);
            scopy(hist_title[i][h], BR_TITLE_MAX, hist_title[i + 1][h]);
        }
        tab_store[i] = tab_store[i + 1];
        tab_saved[i] = tab_saved[i + 1];
        tab_muted[i] = tab_muted[i + 1];
        tab_pinned[i] = tab_pinned[i + 1];
        tab_loading[i] = tab_loading[i + 1];
    }
    tab_count--;
    if (tab_idx > t) tab_idx--;
    tab_url[tab_count][0] = '\0';
    tab_title[tab_count][0] = '\0';
    hist_n[tab_count] = 0;
    hist_pos[tab_count] = -1;
    tab_saved[tab_count] = 0;
    tab_muted[tab_count] = 0;
    tab_pinned[tab_count] = 0;
    tab_loading[tab_count] = 0;
    n = wc_app_str(lb, 0, "browser: tab close onglets ");
    n = wc_app_dec(lb, n, (unsigned long)tab_count);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    render_screen();
}

static void browser_pointer_middle_click(const struct wc_pointer_info *pi)
{
    /* Address editing only blocks page links below; the tab strip still
     * accepts a middle-click close so the address bar keeps its focus. */
    if (img_mode || menu_open || dl_busy || print_open) return;
    if (pi->middle_click_x < 0 || pi->middle_click_x >= GFX_W) return;
    if (pi->middle_click_y < 0) return;
    /* Row 0 is the tab strip: middle-click closes the tab under the pointer. */
    if (!g_fullscreen && pi->middle_click_y < 11) {
        int t = tab_at_x(pi->middle_click_x);
        if (t >= 0) tab_close_at(t);
        return;
    }
    /* Page area: middle-click on a link opens it in a background tab. */
    if (pi->middle_click_y < GFX_BODY_Y || pi->middle_click_y >= GFX_H) return;
    char u[BR_URL_MAX];
    if (!gfx_link_at_screen(pi->middle_click_x, pi->middle_click_y, u, sizeof u))
        return;
    say_url("browser: link middle ", u);
    tab_open_background(u);
}

/* Drag a regular tab along the strip; release over another tab swaps the two
 * slots. The press already selected the tab; a movement of more than 6px
 * turns the click into a drag and draws an accent marker at the drop index. */
static void browser_tab_drag_update(const struct wc_pointer_info *pi)
{
    if (tab_drag_from < 0) return;
    if (img_mode || menu_open || addr_edit || dl_busy) {
        tab_drag_from = -1;
        tab_drag_active = 0;
        return;
    }
    if (pi->left) {
        if (pi->y < 0 || pi->y >= CH_TABS_H) {
            tab_drag_from = -1;
            tab_drag_active = 0;
            return;
        }
        int dx = pi->x - tab_drag_start_x;
        if (!tab_drag_active && (dx > 6 || dx < -6)) {
            tab_drag_active = 1;
            tab_drag_x = pi->x;
            char lb[64];
            unsigned n = wc_app_str(lb, 0, "browser: tab drag start ");
            n = wc_app_dec(lb, n, (unsigned long)(tab_drag_from + 1));
            lb[n++] = '\n';
            wc_write(STDOUT_FILENO, lb, n);
        }
        if (tab_drag_active && pi->x != tab_drag_x) {
            tab_drag_x = pi->x;
            render_screen();
        }
        return;
    }
    if (tab_drag_active) {
        int from = tab_drag_from;
        int to = tab_drop_index(tab_drag_x, from);
        tab_drag_active = 0;
        tab_drag_from = -1;
        if (to != from) tab_move_and_log(from, to);
        render_screen();
    } else {
        tab_drag_from = -1;
    }
}

/* Run the shared video engine inside the browser window and return to the
 * page when the player closes. vp_embedded tells vidplay_main() not to call
 * wc_exit() and to use the pointer/control-bar player loop. */
static void browser_play_inline(const char *vurl, const char *aurl)
{
    char pname[] = "vidplay";
    char aflag[] = "--audio";
    char *av[5];
    int ac = 2;
    int muted = (tab_idx >= 0 && tab_idx < BR_TAB_MAX && tab_muted[tab_idx]);
    av[0] = pname;
    av[1] = (char *)vurl;
    if (aurl && aurl[0] && !muted) {
        av[2] = aflag;
        av[3] = (char *)aurl;
        ac = 4;
    }
    av[ac] = 0;
    if (muted) {
        wc_puts("browser: tab son coupe, lecture sans audio\n");
    }
    scopy(status, sizeof status, muted ? "LECTEUR VIDEO (SON COUPE)" :
          (aurl && aurl[0] ? "LECTEUR VIDEO + AUDIO" : "LECTEUR VIDEO INTEGRE"));
    render_screen();
    vp_embedded = 1;
    vidplay_main(ac, av);
    vp_embedded = 0;
    scopy(status, sizeof status, "PAGE CHARGEE - TAB POUR ADRESSE");
    render_screen();
}

static int mute_site_lookup(const char *host)
{
    for (int i = 0; i < mute_sites_n; i++)
        if (seq(mute_sites[i], host)) return 1;
    return 0;
}

static void mute_site_remember(const char *url, int on)
{
    char host[64];
    if (!zoom_host_of(url, host, (int)sizeof host)) return;
    int idx = -1;
    for (int i = 0; i < mute_sites_n; i++)
        if (seq(mute_sites[i], host)) { idx = i; break; }
    if (on) {
        if (idx < 0) {
            if (mute_sites_n < BR_MUTE_SITES) {
                idx = mute_sites_n++;
            } else {
                idx = BR_MUTE_SITES - 1;
            }
            scopy(mute_sites[idx], 64, host);
        }
    } else if (idx >= 0) {
        for (int i = idx + 1; i < mute_sites_n; i++)
            scopy(mute_sites[i - 1], 64, mute_sites[i]);
        mute_sites_n--;
    }
    ini_save();
    char line[160];
    unsigned n = app(line, 0, "browser: mute site ", sizeof line);
    n = app(line, n, host, sizeof line);
    n = app(line, n, on ? " on\n" : " off\n", sizeof line);
    wc_write(STDOUT_FILENO, line, n);
}

static void mute_restore_site(const char *url)
{
    char host[64];
    if (!zoom_host_of(url, host, (int)sizeof host)) return;
    int muted = mute_site_lookup(host) ? 1 : 0;
    if (tab_idx >= 0 && tab_idx < BR_TAB_MAX)
        tab_muted[tab_idx] = muted;
    if (muted) {
        char line[160];
        unsigned n = app(line, 0, "browser: mute restored ", sizeof line);
        n = app(line, n, host, sizeof line);
        line[n++] = '\n';
        wc_write(STDOUT_FILENO, line, n);
    }
}

static void toggle_tab_mute(int t)
{
    if (t < 0 || t >= tab_count) return;
    tab_muted[t] = !tab_muted[t];
    {
        const char *u = current_url[0] ? current_url : addr;
        if (u[0])
            mute_site_remember(u, tab_muted[t]);
    }
    char lb[128];
    unsigned n = wc_app_str(lb, 0, "browser: tab mute ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    n = wc_app_str(lb, n, tab_muted[t] ? " on" : " off");
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    n = wc_app_str(lb, 0, tab_muted[t] ? "browser: tab muted " : "browser: tab unmuted ");
    n = wc_app_dec(lb, n, (unsigned long)(t + 1));
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    render_screen();
}

static int browser_chrome_click(int x, int y)
{
    if (g_fullscreen) return 0;
    int chs = GFX_W - GFX_MAX_W;
    if (y < CH_TABS_H) {
        if (x >= 512 + chs) {
            if (x < 544 + chs) {
                log_str("browser: caption min", "");
                wc_wm_caption(0);
            } else if (x < 574 + chs) {
                wc_wm_caption(1);
                log_str("browser: caption max", "");
            } else {
                log_str("browser: caption close", "");
                render_screen();
                wc_exit(0);
            }
            return 1;
        }
        int nx = 6;
        for (int t = 0; t < tab_count; t++) {
            int sx, sw;
            tab_slot(t, &sx, &sw);
            nx = sx + sw;
        }
        if (tab_count < BR_TAB_MAX && x >= nx + 4 && x < nx + 28) {
            wc_puts("browser: tab new click\n");
            tab_new();
            return 1;
        }
        int t = tab_at_x(x);
        if (t >= 0 && t < tab_count) {
            int sx, sw;
            tab_slot(t, &sx, &sw);
            if (x >= sx + sw - 22) {
                char lb[64];
                unsigned n = wc_app_str(lb, 0, "browser: tab close click ");
                n = wc_app_dec(lb, n, (unsigned long)(t + 1));
                lb[n++] = '\n';
                wc_write(STDOUT_FILENO, lb, n);
                tab_close_at(t);
                return 1;
            }
            if (t != tab_idx) tab_switch(t);
            tab_drag_from = t;
            tab_drag_start_x = x;
            tab_drag_x = x;
            tab_drag_active = 0;
            return 1;
        }
        return 1;
    }
    if (y >= CH_TOOL_Y && y < CH_FAV_Y) {
        if (x < 30) {
            if (tab_idx >= 0 && tab_idx < BR_TAB_MAX && hist_pos[tab_idx] > 0)
                hist_back();
            return 1;
        }
        if (x < 56) {
            if (tab_idx >= 0 && tab_idx < BR_TAB_MAX &&
                hist_pos[tab_idx] + 1 < hist_n[tab_idx])
                hist_forward();
            return 1;
        }
        if (x < 82) {
            wc_puts("browser: reload click\n");
            browser_reload();
            return 1;
        }
        if (x < 108) {
            wc_puts("browser: home click\n");
            home_page();
            return 1;
        }
        if (x < 470 + chs) {
            dl_open = 0;
            addr_edit = 1;
            page_mode = 0;
            addr_len = 0;
            addr[0] = '\0';
            scopy(status, sizeof status, "MODE ADRESSE - ENTREE POUR CHARGER");
            log_str("browser: address click", "");
            render_screen();
            return 1;
        }
        if (x < 498 + chs) {
            wc_puts("browser: star click\n");
            fav_add_current();
            return 1;
        }
        if (x < 524 + chs) {
            if (ui_sidebar == 2) {
                ui_sidebar = 0;
                log_str("browser: sidebar close", "");
            } else {
                ui_sidebar = 2;
                log_str("browser: sidebar open 2", "");
            }
            render_screen();
            return 1;
        }
        if (x < 554 + chs) {
            log_str("browser: profile click", "");
            return 1;
        }
        if (x >= 556 + chs) {
            menu_toggle();
            return 1;
        }
        return 1;
    }
    if (y >= CH_FAV_Y && y < GFX_BODY_Y) {
        /* The suggestions dropdown overlaps the favorites bar: while the
         * address field is edited its rows take the click first. */
        if (addr_edit && addr[0] && gfx_sug_click(x, y))
            return 1;
        if (fav_bar && fav_n > 0 && x >= 30) {
            int idx = (x - 30) / 112;
            if (idx >= 0 && idx < fav_n && idx < 5) fav_open_idx(idx);
        }
        return 1;
    }
    return 0;
}

static void browser_pointer_right_click(const struct wc_pointer_info *pi)
{
    if (pi->right_click_x < 0 || pi->right_click_y < 0 ||
        pi->right_click_x >= pi->width || pi->right_click_y >= pi->height)
        return;
    int x = pi->right_click_x, y = pi->right_click_y;
    if (!img_mode && y < CH_TABS_H) {
        int t = tab_at_x(x);
        if (t >= 0 && t < tab_count) {
            char lb[64];
            unsigned n = wc_app_str(lb, 0, "browser: tab context ");
            n = wc_app_dec(lb, n, (unsigned long)(t + 1));
            lb[n++] = '\n';
            wc_write(STDOUT_FILENO, lb, n);
            menu_open = 0;
            gfx_popup_open(1, t, x, y);
            say_url("browser: tab menu open ", gfx_tab_title(t));
            render_screen();
        }
        return;
    }
    if (!img_mode && y >= CH_TOOL_Y && y < CH_FAV_Y && x >= 114 && x < 464 + (GFX_W - GFX_MAX_W)) {
        menu_open = 0;
        gfx_popup_open(2, tab_idx, x, y);
        log_str("browser: address menu open", "");
        render_screen();
        return;
    }
    if (!img_mode && y >= CH_FAV_Y && y < GFX_BODY_Y) {
        if (fav_bar && fav_n > 0 && x >= 30) {
            int idx = (x - 30) / 112;
            if (idx >= 0 && idx < fav_n && idx < 5) {
                fav_sel = idx;
                fav_remove(idx);
            }
        }
        return;
    }
    if (!img_mode && y >= GFX_BODY_Y && y < GFX_H && page_mode && !ui_newtab &&
        !ui_sidebar && !addr_edit && !dl_open && !fav_page) {
        menu_open = 0;
        gfx_popup_open(3, tab_idx, x, y);
        log_str("browser: page menu open", "");
        render_screen();
        return;
    }
}

/* Map pointer coordinates from the window body to the 612x368 canvas. In
 * fullscreen the kernel stretches the canvas over the whole screen, so a
 * click at screen (x,y) lands on canvas (x*612/W, y*368/H). */
static void browser_pointer_map(struct wc_pointer_info *pi)
{
    if (pi->width <= 0 || pi->height <= 0)
        return;
    /* A real window resize changes the logical viewport and reflows the page. */
    gfx_view_update(pi->width, pi->height);
    if (pi->width != GFX_W) {
        if (pi->x >= 0) pi->x = pi->x * GFX_W / pi->width;
        if (pi->click_x >= 0) pi->click_x = pi->click_x * GFX_W / pi->width;
        if (pi->right_click_x >= 0)
            pi->right_click_x = pi->right_click_x * GFX_W / pi->width;
        if (pi->middle_click_x >= 0)
            pi->middle_click_x = pi->middle_click_x * GFX_W / pi->width;
    }
    if (pi->height != GFX_H) {
        if (pi->y >= 0) pi->y = pi->y * GFX_H / pi->height;
        if (pi->click_y >= 0) pi->click_y = pi->click_y * GFX_H / pi->height;
        if (pi->right_click_y >= 0)
            pi->right_click_y = pi->right_click_y * GFX_H / pi->height;
        if (pi->middle_click_y >= 0)
            pi->middle_click_y = pi->middle_click_y * GFX_H / pi->height;
    }
    pi->width = GFX_W;
    pi->height = GFX_H;
}

static unsigned long g_tabstrip_last_tick;
static int g_tabstrip_last_x = -1, g_tabstrip_last_y = -1;

static void browser_pointer_click(const struct wc_pointer_info *pi)
{
    if (pi->click_x < 0 || pi->click_y < 0 ||
        pi->click_x >= pi->width || pi->click_y >= pi->height)
        return;
    int x = pi->click_x, y = pi->click_y;
    if (print_open) {
        if (y >= PRINT_BTN_Y && y < PRINT_BTN_Y + 20) {
            if (x >= PRINT_SAVE_X && x < PRINT_SAVE_X + PRINT_SAVE_W) print_save();
            else if (print_pages > 1 && x >= 92 && x < 176) {
                if (print_page > 0) print_page--;
                render_screen();
            } else if (print_pages > 1 && x >= PRINT_NEXT_X && x < PRINT_NEXT_X + 84) {
                if (print_page + 1 < print_pages) print_page++;
                render_screen();
            } else if (x >= PRINT_CLOSE_X && x < PRINT_CLOSE_X + 78) print_close();
        }
        return;
    }
    if (popup_open) {
        gfx_popup_click(x, y);
        return;
    }
    if (menu_open) {
        gfx_menu_click(x, y);
        return;
    }
    /* Edge: double-click on the empty part of the tab strip opens a new tab. */
    if (!img_mode && !g_fullscreen && y >= 0 && y < CH_TABS_H) {
        int chs = GFX_W - GFX_MAX_W;
        int on_control = 0;
        if (x >= 512 + chs) on_control = 1;
        if (!on_control && x >= 0 && x < GFX_W) {
            int t = tab_at_x(x);
            if (t >= 0 && t < tab_count) on_control = 1;
            int nx = 6;
            for (int k = 0; k < tab_count; k++) {
                int sx, sw;
                tab_slot(k, &sx, &sw);
                nx = sx + sw;
            }
            if (tab_count < BR_TAB_MAX && x >= nx + 4 && x < nx + 28) on_control = 1;
        }
        if (!on_control) {
            unsigned long now = wc_ticks();
            if (g_tabstrip_last_x == x && g_tabstrip_last_y == y &&
                now - g_tabstrip_last_tick <= 60 && now >= g_tabstrip_last_tick) {
                g_tabstrip_last_x = -1;
                wc_puts("browser: tab strip dblclick\n");
                tab_new();
                return;
            }
            g_tabstrip_last_tick = now;
            g_tabstrip_last_x = x;
            g_tabstrip_last_y = y;
        } else {
            g_tabstrip_last_x = -1;
        }
    }
    if (dl_busy) {
        if (x >= 84 && x < 148 && y >= GFX_BODY_Y + 26 && y < GFX_BODY_Y + 42) {
            dl_cancel_req = 1;
            wc_puts("browser: download cancel click\n");
        }
        return;
    }
    click_mods = pi->reserved;
    if (browser_chrome_click(x, y)) {
        click_mods = 0;
        return;
    }
    if (!img_mode && !g_fullscreen) {
        if (y >= GFX_BODY_Y) {
            if (x < 34 || (ui_sidebar && x < 250)) {
                if (gfx_sidebar_click(x, y)) { click_mods = 0; return; }
            }
        }
        if (ui_newtab && !dl_open && !fav_page) {
            if (addr_edit && addr[0] && y >= 192) {
                if (gfx_sug_click(x, y)) { click_mods = 0; return; }
            }
            gfx_newtab_click(x, y);
            click_mods = 0;
            return;
        }
    }
    /* click_mods (Ctrl / Shift bits) must stay set for the page's link
     * handler: Ctrl+click opens a background tab, Shift+click a new window. */
    {
        int page_hit = (!img_mode && gfx_click(x, y));
        click_mods = 0;
        if (page_hit)
            return;
    }
    if (!page_mode || addr_edit || img_mode)
        return;
    if (video_url[0] == '\0' && yt_stream[0] == '\0')
        return;
    char vurl[YT_URL_MAX];
    vurl[0] = '\0';
    if (video_url[0] != '\0')
        scopy(vurl, sizeof vurl, video_url);
    else
        scopy(vurl, sizeof vurl, yt_stream);
    if (vurl[0] == '\0')
        return;
    say_url("browser: video click ", vurl);
    browser_play_inline(vurl, yt_audio_url);
}

static void form_add_field(char *enc, int *en, int cap, const char *name,
                           const char *val)
{
    static const char hx[] = "0123456789ABCDEF";
    if (*en > 0 && *en < cap - 12) enc[(*en)++] = '&';
    for (int j = 0; name[j] && *en < cap - 8; j++) {
        unsigned char ch = (unsigned char)name[j];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.') enc[(*en)++] = (char)ch;
        else { enc[(*en)++] = '%'; enc[(*en)++] = hx[ch >> 4]; enc[(*en)++] = hx[ch & 15]; }
    }
    if (*en < cap - 1) enc[(*en)++] = '=';
    for (int j = 0; val[j] && *en < cap - 8; j++) {
        unsigned char ch = (unsigned char)val[j];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.') enc[(*en)++] = (char)ch;
        else if (ch == ' ') enc[(*en)++] = '+';
        else { enc[(*en)++] = '%'; enc[(*en)++] = hx[ch >> 4]; enc[(*en)++] = hx[ch & 15]; }
    }
    enc[*en] = '\0';
}

static void submit_form(void)
{
    const char *base = form_action[0] ? form_action : current_url;
    char enc[1024];
    int en = 0;
    enc[0] = '\0';
    for (int i = 0; i < hidden_n; i++)
        form_add_field(enc, &en, (int)sizeof enc, hidden_name[i], hidden_val[i]);
    for (int i = 0; i < field_n; i++)
        form_add_field(enc, &en, (int)sizeof enc, field_name[i], field_val[i]);
    if (field_submit_name[0] != '\0')
        form_add_field(enc, &en, (int)sizeof enc, field_submit_name, field_submit_value);
    if (form_post) {
        fetch_post(base, enc, en);
        return;
    }
    char target[BR_URL_MAX];
    int tn = 0;
    int has_q = 0;
    for (const char *p = base; *p; p++) if (*p == '?') has_q = 1;
    const char *bp = base;
    while (*bp && tn < BR_URL_MAX - 1) target[tn++] = *bp++;
    if (tn < BR_URL_MAX - 1) target[tn++] = has_q ? '&' : '?';
    for (int i = 0; enc[i] && tn < BR_URL_MAX - 2; i++) target[tn++] = enc[i];
    target[tn] = '\0';
    say_url("browser: form ", target);
    fetch_url(target, 0);
}

static int reader_esc(char *out, int on, int cap, const char *s, int len)
{
    for (int i = 0; i < len && on < cap - 8; i++) {
        char ch = s[i];
        if (ch == '&') { out[on++] = '&'; out[on++] = 'a'; out[on++] = 'm'; out[on++] = 'p'; out[on++] = ';'; }
        else if (ch == '<') { out[on++] = '&'; out[on++] = 'l'; out[on++] = 't'; out[on++] = ';'; }
        else if (ch == '>') { out[on++] = '&'; out[on++] = 'g'; out[on++] = 't'; out[on++] = ';'; }
        else if (ch == '\n' || ch == '\t' || ch == '\r') out[on++] = ' ';
        else out[on++] = ch;
    }
    out[on] = '\0';
    return on;
}

static void reader_text(int ni, char *out, int *on, int cap)
{
    if (ni < 0 || ni >= gd_n || *on >= cap - 16) return;
    struct gd_node *n = &gd[ni];
    if (n->type == 3) {
        *on = reader_esc(out, *on, cap, &gd_txt[n->toff], (int)n->tlen);
        return;
    }
    if (n->type != 1) return;
    if (gd_tag_is(ni, "script") || gd_tag_is(ni, "style") || gd_tag_is(ni, "noscript") ||
        gd_tag_is(ni, "svg") || gd_tag_is(ni, "nav"))
        return;
    for (int c = n->first; c >= 0; c = gd[c].next) reader_text(c, out, on, cap);
}

static void reader_blocks(int ni, char *out, int *on, int cap, int depth, int *blocks)
{
    if (ni < 0 || ni >= gd_n || depth > 24 || *on >= cap - 32) return;
    struct gd_node *n = &gd[ni];
    if (n->type != 1) return;
    if (gd_tag_is(ni, "script") || gd_tag_is(ni, "style") || gd_tag_is(ni, "noscript") ||
        gd_tag_is(ni, "svg") || gd_tag_is(ni, "nav") || gd_tag_is(ni, "footer"))
        return;
    const char *tag = 0;
    if (gd_tag_is(ni, "h1")) tag = "h1";
    else if (gd_tag_is(ni, "h2")) tag = "h2";
    else if (gd_tag_is(ni, "h3")) tag = "h3";
    else if (gd_tag_is(ni, "p")) tag = "p";
    else if (gd_tag_is(ni, "li")) tag = "li";
    else if (gd_tag_is(ni, "blockquote")) tag = "blockquote";
    if (tag) {
        *on = (int)app(out, (unsigned)*on, "<", (unsigned)cap);
        *on = (int)app(out, (unsigned)*on, tag, (unsigned)cap);
        *on = (int)app(out, (unsigned)*on, ">", (unsigned)cap);
        reader_text(ni, out, on, cap);
        *on = (int)app(out, (unsigned)*on, "</", (unsigned)cap);
        *on = (int)app(out, (unsigned)*on, tag, (unsigned)cap);
        *on = (int)app(out, (unsigned)*on, ">", (unsigned)cap);
        (*blocks)++;
        return;
    }
    for (int c = n->first; c >= 0; c = gd[c].next) reader_blocks(c, out, on, cap, depth + 1, blocks);
}

static void reader_toggle(void)
{
    menu_open = 0;
    if (g_site_kind || fav_page || dl_open || img_mode || !page_mode || reader_chunks > 1 ||
        !(starts(current_url, "http://") || starts(current_url, "https://"))) {
        log_str("browser: reader unavailable", "");
        scopy(status, sizeof status, "MODE LECTURE INDISPONIBLE SUR CETTE PAGE");
        render_screen();
        return;
    }
    if (!reader_mode) {
        static char readerbuf[32768];
        int on = 0;
        const char *tb = title[0] ? title : current_url;
        on = (int)app(readerbuf, 0, "<html><head><title>", sizeof readerbuf);
        on = reader_esc(readerbuf, on, (int)sizeof readerbuf - 8, tb, slen(tb));
        on = (int)app(readerbuf, (unsigned)on,
                      "</title><style>body{font-family:sans-serif;background:#faf8f5;color:#1f2328;padding:24px}"
                      "h1{color:#0f172a;font-size:24px}h2{color:#1e293b;font-size:19px}"
                      "h3{color:#334155;font-size:16px}p{color:#1f2328;line-height:1.6}"
                      "blockquote{color:#475569}.meta{color:#64748b}</style></head><body><h1>",
                      sizeof readerbuf);
        on = reader_esc(readerbuf, on, (int)sizeof readerbuf - 8, tb, slen(tb));
        on = (int)app(readerbuf, (unsigned)on,
                      "</h1><p class=\"meta\">Mode lecture WindClone Edge</p>", sizeof readerbuf);
        int body = gd_root;
        for (int c = gd[gd_root].first; c >= 0; c = gd[c].next) {
            if (gd_tag_is(c, "html")) {
                body = c;
                for (int cc = gd[c].first; cc >= 0; cc = gd[cc].next)
                    if (gd_tag_is(cc, "body")) { body = cc; break; }
                break;
            }
            if (gd_tag_is(c, "body")) { body = c; break; }
        }
        int blocks = 0;
        reader_blocks(body, readerbuf, &on, (int)sizeof readerbuf - 16, 0, &blocks);
        on = (int)app(readerbuf, (unsigned)on, "</body></html>", sizeof readerbuf);
        reader_mode = 1;
        render_html(readerbuf);
        scopy(addr, sizeof addr, current_url);
        addr_len = slen(addr);
        {
            char lb[64];
            unsigned n = app(lb, 0, "browser: reader on blocks=", sizeof lb);
            n = app_dec(lb, n, (unsigned long)blocks, sizeof lb);
            lb[n++] = '\n';
            wc_write(STDOUT_FILENO, lb, n);
        }
        scopy(status, sizeof status, "MODE LECTURE - F9 POUR QUITTER");
        render_screen();
        return;
    }
    reader_mode = 0;
    render_html(page[0] ? page : last_html);
    scopy(addr, sizeof addr, current_url);
    addr_len = slen(addr);
    log_str("browser: reader off", "");
    scopy(status, sizeof status, "PAGE CHARGEE - MODE LECTURE QUITTE");
    render_screen();
}

static void hist_decode(char *out, int cap, const char *in)
{
    int o = 0;
    for (const char *p = in; p && *p && o + 1 < cap; p++) {
        if (*p == '+') { out[o++] = ' '; continue; }
        if (*p == '%' && p[1] && p[2]) {
            int h1 = p[1], h2 = p[2];
            int v1 = (h1 >= '0' && h1 <= '9') ? h1 - '0' :
                     (h1 >= 'a' && h1 <= 'f') ? h1 - 'a' + 10 :
                     (h1 >= 'A' && h1 <= 'F') ? h1 - 'A' + 10 : -1;
            int v2 = (h2 >= '0' && h2 <= '9') ? h2 - '0' :
                     (h2 >= 'a' && h2 <= 'f') ? h2 - 'a' + 10 :
                     (h2 >= 'A' && h2 <= 'F') ? h2 - 'A' + 10 : -1;
            if (v1 >= 0 && v2 >= 0) {
                out[o++] = (char)(v1 * 16 + v2);
                p += 2;
                continue;
            }
        }
        out[o++] = *p;
    }
    out[o] = '\0';
}

static void history_delete_idx(int idx)
{
    if (idx < 0 || idx >= recent_n) return;
    for (int i = idx + 1; i < recent_n; i++) {
        scopy(recent_url[i - 1], BR_URL_MAX, recent_url[i]);
        scopy(recent_title[i - 1], BR_TITLE_MAX, recent_title[i]);
        scopy(recent_date[i - 1], 24, recent_date[i]);
    }
    recent_n--;
    if (recent_n < 0) recent_n = 0;
    ini_save();
    {
        char lb[96];
        unsigned ln = app(lb, 0, "browser: history delete ", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)(idx + 1), sizeof lb);
        ln = app(lb, ln, " entries=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)recent_n, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
    }
    hist_page_render();
}

static void history_clear_all(void)
{
    recent_n = 0;
    ini_save();
    log_str("browser: history clear", "");
    hist_query[0] = '\0';
    history_page();
}

static void history_page(void)
{
    menu_open = 0;
    hist_page_render();
}

static void history_page_query(const char *q)
{
    hist_decode(hist_query, (int)sizeof hist_query, q ? q : "");
    history_page();
}

static void hist_page_render(void)
{
    menu_open = 0;
    int n = 0;
    int shown = 0;
    n = ini_put(homebuf, n, BR_INI_MAX,
        "<html><head><title>Historique</title><style>h1{color:#0f172a}"
        "p{color:#334155}a{color:#0969da}</style></head><body><h1>Historique</h1>");
    n = ini_put(homebuf, n, BR_INI_MAX,
        "<form action=\"about:historique\"><input type=\"text\" name=\"q\" value=\"");
    n = home_esc(homebuf, n, BR_INI_MAX, hist_query);
    n = ini_put(homebuf, n, BR_INI_MAX,
        "\"><input type=\"submit\" value=\"Rechercher\"></form>");
    if (hist_query[0]) {
        char hb[96];
        int hn = 0;
        const char *p1 = "Resultats pour ";
        for (int k = 0; p1[k] && hn < 40; k++) hb[hn++] = p1[k];
        hb[hn++] = '\'';
        for (int k = 0; hist_query[k] && hn < 70; k++) hb[hn++] = hist_query[k];
        hb[hn++] = '\'';
        hb[hn] = '\0';
        n = ini_put(homebuf, n, BR_INI_MAX, "<p><b>");
        n = home_esc(homebuf, n, BR_INI_MAX, hb);
        n = ini_put(homebuf, n, BR_INI_MAX, "</b></p>");
    }
    if (recent_n > 0)
        n = ini_put(homebuf, n, BR_INI_MAX,
            "<p><a href=\"about:vider\">Effacer tout</a></p>");
    for (int i = 0; i < recent_n; i++) {
        const char *tt = recent_title[i][0] ? recent_title[i] : recent_url[i];
        if (hist_query[0] && !str_contains_ci(tt, hist_query) &&
            !str_contains_ci(recent_url[i], hist_query)) continue;
        shown++;
        n = ini_put(homebuf, n, BR_INI_MAX, "<p><a href=\"");
        n = home_esc(homebuf, n, BR_INI_MAX, recent_url[i]);
        n = ini_put(homebuf, n, BR_INI_MAX, "\">");
        n = home_esc(homebuf, n, BR_INI_MAX, tt);
        n = ini_put(homebuf, n, BR_INI_MAX, "</a> - ");
        n = home_esc(homebuf, n, BR_INI_MAX, recent_url[i]);
        n = ini_put(homebuf, n, BR_INI_MAX, " - ");
        n = home_esc(homebuf, n, BR_INI_MAX,
                     recent_date[i][0] ? recent_date[i] : "date inconnue");
        n = ini_put(homebuf, n, BR_INI_MAX, " - <a href=\"about:historique-del:");
        n = app_dec(homebuf, n, (unsigned long)i, BR_INI_MAX);
        n = ini_put(homebuf, n, BR_INI_MAX, "\">Supprimer</a></p>");
    }
    if (shown == 0) {
        n = ini_put(homebuf, n, BR_INI_MAX,
                    hist_query[0] ? "<p>Aucun resultat.</p>" :
                                    "<p>Aucune visite enregistree.</p>");
    }
    n = ini_put(homebuf, n, BR_INI_MAX, "</body></html>");
    render_html(homebuf);
    scopy(title, sizeof title, hist_query[0] ? "Historique - recherche" : "Historique");
    if (hist_query[0]) {
        char ab[BR_URL_MAX];
        unsigned an = app(ab, 0, "about:historique?q=", sizeof ab);
        for (int k = 0; hist_query[k] && an + 1 < sizeof ab; k++) {
            char ch = hist_query[k];
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')
                ab[an++] = ch;
            else if (ch == ' ') ab[an++] = '+';
        }
        ab[an] = '\0';
        scopy(addr, sizeof addr, ab);
    } else {
        scopy(addr, sizeof addr, "about:historique");
    }
    addr_len = slen(addr);
    scopy(current_url, sizeof current_url, "about:historique");
    current_secure = 0;
    scopy(tab_url[tab_idx], BR_URL_MAX, "about:historique");
    scopy(tab_title[tab_idx], sizeof tab_title[tab_idx], "Historique");
    page_mode = 1;
    addr_edit = 0;
    fav_page = 0;
    dl_open = 0;
    {
        char lb[96];
        unsigned ln = app(lb, 0, "browser: history page ", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)recent_n, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        if (hist_query[0]) {
            ln = app(lb, 0, "browser: history search ", sizeof lb);
            ln = app(lb, ln, hist_query, sizeof lb);
            ln = app(lb, ln, " shown=", sizeof lb);
            ln = app_dec(lb, ln, (unsigned long)shown, sizeof lb);
            lb[ln++] = '\n';
            wc_write(STDOUT_FILENO, lb, ln);
        }
    }
    ini_save();
    render_screen();
}

/* --- cookies screen --------------------------------------------------- */

static int ck_dom_matches(const char *host, const char *dom)
{
    int hl = slen(host), dl = slen(dom);
    if (dl == 0) return 0;
    if (hl == dl && host_eq(host, dom)) return 1;
    if (hl > dl + 1 && host[hl - dl - 1] == '.' && host_eq(host + hl - dl, dom)) return 1;
    return 0;
}

static void cookie_page(void)
{
    menu_open = 0;
    dl_open = 0;
    fav_page = 0;
    if (starts(current_url, "http://") || starts(current_url, "https://"))
        host_of(current_url, cookie_site, (int)sizeof cookie_site);
    find_reset_silent();
    int n = 0;
    n = ini_put(homebuf, n, BR_INI_MAX,
        "<html><head><title>Cookies</title><style>h1{color:#0f172a}"
        "p{color:#334155}a{color:#0969da}</style></head><body><h1>Cookies</h1>");
    n = ini_put(homebuf, n, BR_INI_MAX, "<p>Site : ");
    n = home_esc(homebuf, n, BR_INI_MAX, cookie_site[0] ? cookie_site : "aucun site courant");
    n = ini_put(homebuf, n, BR_INI_MAX, "</p>");
    int blocked = cookie_site[0] && cookie_blocked(cookie_site);
    if (blocked) {
        n = ini_put(homebuf, n, BR_INI_MAX,
            "<p>Cookies bloques pour ce site.</p>"
            "<p><a href=\"about:cookie-unblock\">Debloquer ce site</a></p>");
    } else {
        n = ini_put(homebuf, n, BR_INI_MAX,
            "<p><a href=\"about:cookie-block\">Bloquer les cookies de ce site</a></p>");
    }
    n = ini_put(homebuf, n, BR_INI_MAX,
        "<p><a href=\"about:cookie-clear\">Supprimer tous les cookies du site</a></p>");
    int total = (int)wc_cookie_ctl(0, 0, 0, 0);
    int shown = 0;
    for (int i = 0; i < total; i++) {
        char cb[256];
        long r = wc_cookie_ctl(1, (long)i, (long)cb, (long)sizeof cb);
        if (r <= 0) continue;
        char *name = cb, *value = 0, *domain = 0;
        for (char *q = cb; *q; q++) {
            if (*q == '\t') {
                *q = '\0';
                if (!value) value = q + 1;
                else if (!domain) domain = q + 1;
            } else if (*q == '\n') { *q = '\0'; }
        }
        if (!value) value = (char *)"";
        if (!domain) domain = (char *)"";
        if (!ck_dom_matches(cookie_site, domain)) continue;
        shown++;
        n = ini_put(homebuf, n, BR_INI_MAX, "<p><a href=\"about:cookie-del:");
        n = app_dec(homebuf, (unsigned)n, (unsigned long)i, BR_INI_MAX);
        n = ini_put(homebuf, n, BR_INI_MAX, "\">Supprimer</a>  ");
        n = home_esc(homebuf, n, BR_INI_MAX, name);
        n = ini_put(homebuf, n, BR_INI_MAX, " = ");
        n = home_esc(homebuf, n, BR_INI_MAX, value);
        n = ini_put(homebuf, n, BR_INI_MAX, "  (");
        n = home_esc(homebuf, n, BR_INI_MAX, domain);
        n = ini_put(homebuf, n, BR_INI_MAX, ")</p>");
    }
    if (shown == 0)
        n = ini_put(homebuf, n, BR_INI_MAX, "<p>Aucun cookie pour ce site.</p>");
    n = ini_put(homebuf, n, BR_INI_MAX, "</body></html>");
    render_html(homebuf);
    scopy(title, sizeof title, "Cookies");
    scopy(addr, sizeof addr, "about:cookies");
    addr_len = slen(addr);
    scopy(current_url, sizeof current_url, "about:cookies");
    current_secure = 0;
    scopy(tab_url[tab_idx], BR_URL_MAX, "about:cookies");
    scopy(tab_title[tab_idx], sizeof tab_title[tab_idx], "Cookies");
    page_mode = 1;
    addr_edit = 0;
    {
        char lb[160];
        unsigned ln = app(lb, 0, "browser: cookie page site=", sizeof lb);
        ln = app(lb, ln, cookie_site, sizeof lb);
        ln = app(lb, ln, " shown=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)shown, sizeof lb);
        ln = app(lb, ln, " total=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)total, sizeof lb);
        ln = app(lb, ln, " blocked=", sizeof lb);
        ln = app(lb, ln, blocked ? "1" : "0", sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
    }
    ini_save();
    render_screen();
}

static void cookie_delete_action(int idx)
{
    char cb[256];
    char nm[32];
    nm[0] = '\0';
    if (wc_cookie_ctl(1, (long)idx, (long)cb, (long)sizeof cb) > 0) {
        int k = 0;
        while (cb[k] && cb[k] != '\t' && k < 31) { nm[k] = cb[k]; k++; }
        nm[k] = '\0';
    }
    long r = wc_cookie_ctl(2, (long)idx, 0, 0);
    if (r == 1) say_url("browser: cookie delete ", nm);
    else log_str("browser: cookie delete missed", "");
    cookie_page();
}

static void cookie_clear_action(void)
{
    long r = wc_cookie_ctl(3, (long)cookie_site, 0, 0);
    char lb[160];
    unsigned n = app(lb, 0, "browser: cookie clear ", sizeof lb);
    n = app(lb, n, cookie_site, sizeof lb);
    n = app(lb, n, " removed=", sizeof lb);
    n = app_dec(lb, n, r > 0 ? (unsigned long)r : 0UL, sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    cookie_page();
}

static void cookie_block_action(int on)
{
    if (!cookie_site[0]) { cookie_page(); return; }
    if (on) {
        if (!cookie_blocked(cookie_site) && ck_block_n < BR_CK_BLOCK_MAX) {
            scopy(ck_block[ck_block_n], 64, cookie_site);
            ck_block_n++;
        }
        wc_cookie_ctl(3, (long)cookie_site, 0, 0);
        say_url("browser: cookie block ", cookie_site);
    } else {
        int out = 0;
        for (int i = 0; i < ck_block_n; i++) {
            if (host_eq(ck_block[i], cookie_site)) continue;
            if (out != i) scopy(ck_block[out], 64, ck_block[i]);
            out++;
        }
        ck_block_n = out;
        say_url("browser: cookie unblock ", cookie_site);
    }
    ini_save();
    cookie_page();
}

/* --- print preview ---------------------------------------------------- */

static void pp_ascii(const char *s, char *out, int cap)
{
    int o = 0;
    const unsigned char *p = (const unsigned char *)(s ? s : "");
    while (*p && o < cap - 1) {
        unsigned c = *p++;
        if (c < 0x80) {
            if (c == '\t') c = ' ';
            if (c >= 32 && c < 127) out[o++] = (char)c;
            else if (c == '\n' || c == '\r') out[o++] = ' ';
            continue;
        }
        char r = '?';
        if ((c == 0xC3 || c == 0xC5) && *p) {
            unsigned d = *p++;
            if (c == 0xC3) {
                switch (d) {
                case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: r = 'A'; break;
                case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: r = 'a'; break;
                case 0x87: r = 'C'; break;
                case 0xA7: r = 'c'; break;
                case 0x88: case 0x89: case 0x8A: case 0x8B: r = 'E'; break;
                case 0xA8: case 0xA9: case 0xAA: case 0xAB: r = 'e'; break;
                case 0x8E: case 0x8F: r = 'I'; break;
                case 0xAE: case 0xAF: r = 'i'; break;
                case 0x94: case 0x95: case 0x96: case 0x97: r = 'O'; break;
                case 0xB4: case 0xB5: case 0xB6: case 0xB7: case 0xB8: r = 'o'; break;
                case 0x99: case 0x9A: case 0x9B: r = 'U'; break;
                case 0xB9: case 0xBA: case 0xBB: case 0xBC: r = 'u'; break;
                case 0x9F: r = 'Y'; break;
                case 0xBF: r = 'y'; break;
                default: r = '?'; break;
                }
            } else {
                if (d == 0x92) r = 'o';
                else if (d == 0x93) r = 'O';
                else r = '?';
            }
        } else {
            while ((*p & 0xC0) == 0x80) p++;
        }
        out[o++] = r;
    }
    out[o] = '\0';
}

static void print_push(const char *s, int len)
{
    if (print_lines_n >= PRINT_MAX_LINES) return;
    if (len > PRINT_COLS) len = PRINT_COLS;
    for (int i = 0; i < len; i++) print_txt[print_lines_n][i] = s[i];
    print_txt[print_lines_n][len] = '\0';
    print_lines_n++;
}

static void print_wrap_line(const char *src)
{
    int n = slen(src);
    int i = 0;
    while (i < n && src[i] == ' ') i++;
    if (i >= n) { print_push("", 0); return; }
    while (i < n && print_lines_n < PRINT_MAX_LINES) {
        int rem = n - i;
        if (rem <= PRINT_COLS) {
            int end = n;
            while (end > i && src[end - 1] == ' ') end--;
            print_push(src + i, end - i);
            break;
        }
        int cut = i + PRINT_COLS;
        int sp = cut;
        while (sp > i && src[sp - 1] != ' ') sp--;
        if (sp > i) cut = sp;
        int end = cut;
        while (end > i && src[end - 1] == ' ') end--;
        print_push(src + i, end - i);
        i = cut;
        while (i < n && src[i] == ' ') i++;
    }
}

static void print_build(void)
{
    print_lines_n = 0;
    int max = text_lines_n > BR_LINE_MAX ? BR_LINE_MAX : text_lines_n;
    for (int i = 0; i < max && print_lines_n < PRINT_MAX_LINES; i++) {
        char ab[128];
        pp_ascii(lines[i].text, ab, (int)sizeof ab);
        print_wrap_line(ab);
    }
    if (print_lines_n == 0) print_wrap_line("Page vide");
    print_pages = (print_lines_n + PRINT_ROWS - 1) / PRINT_ROWS;
    if (print_pages < 1) print_pages = 1;
}

static void print_make_path(void)
{
    const char *src = title[0] ? title : "page";
    char stem[32];
    int o = 0;
    for (int i = 0; src[i] && o < 24; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) stem[o++] = (char)c;
    }
    if (o == 0) { scopy(stem, sizeof stem, "page"); o = 4; }
    stem[o] = '\0';
    int n = 0;
    const char *pre = "/Documents/impression-";
    while (*pre && n < (int)sizeof print_path - 8) print_path[n++] = *pre++;
    for (int i = 0; stem[i] && n < (int)sizeof print_path - 8; i++) print_path[n++] = stem[i];
    const char *ext = ".pdf";
    for (int i = 0; ext[i] && n < (int)sizeof print_path - 1; i++) print_path[n++] = ext[i];
    print_path[n] = '\0';
}

static void print_preview_open(void)
{
    menu_open = 0;
    ui_submenu = -1;
    popup_open = 0;
    print_build();
    print_make_path();
    print_page = 0;
    print_saved = 0;
    print_open = 1;
    char lb[96];
    unsigned n = app(lb, 0, "browser: print preview open pages=", sizeof lb);
    n = app_dec(lb, n, (unsigned long)print_pages, sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    g_dirty = 1;
    render_screen();
}

static void print_close(void)
{
    print_open = 0;
    g_dirty = 1;
    log_str("browser: print close", "");
    render_screen();
}

static int pp_write(long fd, const char *s, int len, unsigned long *off)
{
    int o = 0;
    while (o < len) {
        long w = wc_write(fd, s + o, (unsigned long)(len - o));
        if (w <= 0) return -1;
        o += (int)w;
    }
    *off += (unsigned long)(len > 0 ? len : 0);
    return 0;
}

static int pp_obj(long fd, unsigned long *off, unsigned long *ooff, int num,
                  const char *body, int blen)
{
    ooff[num] = *off;
    char h[32];
    int n = 0;
    if (num >= 10) h[n++] = (char)('0' + (num / 10) % 10);
    h[n++] = (char)('0' + num % 10);
    h[n++] = ' '; h[n++] = '0'; h[n++] = ' ';
    h[n++] = 'o'; h[n++] = 'b'; h[n++] = 'j'; h[n++] = '\n';
    if (pp_write(fd, h, n, off)) return -1;
    if (pp_write(fd, body, blen, off)) return -1;
    return pp_write(fd, "\nendobj\n", 8, off);
}

static int pp_pdf_esc(char *out, int cap, const char *s)
{
    int n = 0;
    for (; *s && n < cap - 3; s++) {
        if (*s == '(' || *s == ')' || *s == '\\') out[n++] = '\\';
        out[n++] = *s;
    }
    out[n] = '\0';
    return n;
}

static int pp_astr(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1) b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int print_pdf_stream(int pg, char *out, int cap)
{
    int n = 0;
    char ab[256];
    pp_ascii(title[0] ? title : "WindClone", ab, 70);
    n = pp_astr(out, n, cap, "BT /F1 10 Tf 50 814 Td (");
    n = pp_astr(out, n, cap, ab);
    n = pp_astr(out, n, cap, ") Tj ET\n");
    pp_ascii(current_url[0] ? current_url : addr, ab, 150);
    n = pp_astr(out, n, cap, "BT /F1 7 Tf 50 802 Td (");
    n = pp_astr(out, n, cap, ab);
    n = pp_astr(out, n, cap, ") Tj ET\n");
    n = pp_astr(out, n, cap, "BT /F1 10 Tf 13 TL 50 772 Td\n");
    for (int row = 0; row < PRINT_ROWS; row++) {
        int idx = pg * PRINT_ROWS + row;
        char esc[PRINT_COLS * 2 + 4];
        char line[PRINT_COLS + 1];
        if (idx < print_lines_n) scopy(line, sizeof line, print_txt[idx]);
        else line[0] = '\0';
        pp_pdf_esc(esc, (int)sizeof esc, line);
        n = pp_astr(out, n, cap, "(");
        n = pp_astr(out, n, cap, esc);
        n = pp_astr(out, n, cap, ") Tj\n");
        if (row + 1 < PRINT_ROWS) n = pp_astr(out, n, cap, "T*\n");
    }
    n = pp_astr(out, n, cap, "ET\n");
    return n;
}

static void pp_off10(char *out, unsigned long v)
{
    for (int i = 9; i >= 0; i--) { out[i] = (char)('0' + (v % 10)); v /= 10; }
}

static void print_save(void)
{
    if (!print_open) return;
    wc_mkdir("/Documents", 0755);
    long fd = wc_open_flags(print_path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        log_str("browser: print save failed", "");
        render_screen();
        return;
    }
    unsigned long off = 0;
    int pages = print_pages;
    if (pages < 1) pages = 1;
    unsigned long ooff[64];
    for (int i = 0; i < 64; i++) ooff[i] = 0;
    static const char hdr[] = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    int err = pp_write(fd, hdr, (int)sizeof hdr - 1, &off);
    char body[512];
    int bn = 0;
    if (!err) err = pp_obj(fd, &off, ooff, 1,
        "<< /Type /Catalog /Pages 2 0 R >>",
        slen("<< /Type /Catalog /Pages 2 0 R >>"));
    bn = pp_astr(body, 0, (int)sizeof body, "<< /Type /Pages /Kids [");
    for (int i = 0; i < pages && bn < (int)sizeof body - 12; i++) {
        int num = 4 + i;
        if (num >= 10) body[bn++] = (char)('0' + (num / 10) % 10);
        body[bn++] = (char)('0' + num % 10);
        bn = pp_astr(body, bn, (int)sizeof body, " 0 R ");
    }
    bn = pp_astr(body, bn, (int)sizeof body, "] /Count ");
    bn = (int)app_dec(body, (unsigned)bn, (unsigned long)pages, (unsigned)sizeof body);
    bn = pp_astr(body, bn, (int)sizeof body, " >>");
    if (!err) err = pp_obj(fd, &off, ooff, 2, body, bn);
    if (!err) err = pp_obj(fd, &off, ooff, 3,
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        slen("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"));
    for (int i = 0; i < pages && !err; i++) {
        int pnum = 4 + i, cnum = 4 + pages + i;
        bn = 0;
        bn = pp_astr(body, bn, (int)sizeof body,
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R >> >> /Contents ");
        if (cnum >= 10) body[bn++] = (char)('0' + (cnum / 10) % 10);
        body[bn++] = (char)('0' + cnum % 10);
        bn = pp_astr(body, bn, (int)sizeof body, " 0 R >>");
        err = pp_obj(fd, &off, ooff, pnum, body, bn);
        if (err) break;
        static char stream[4096];
        int sl = print_pdf_stream(i, stream, (int)sizeof stream);
        ooff[cnum] = off;
        char ch[24];
        int cn = 0;
        if (cnum >= 10) ch[cn++] = (char)('0' + (cnum / 10) % 10);
        ch[cn++] = (char)('0' + cnum % 10);
        ch[cn++] = ' '; ch[cn++] = '0'; ch[cn++] = ' ';
        ch[cn++] = 'o'; ch[cn++] = 'b'; ch[cn++] = 'j'; ch[cn++] = '\n';
        if (pp_write(fd, ch, cn, &off)) { err = -1; break; }
        char dict[64];
        int dn = pp_astr(dict, 0, (int)sizeof dict, "<< /Length ");
        dn = (int)app_dec(dict, (unsigned)dn, (unsigned long)sl, (unsigned)sizeof dict);
        dn = pp_astr(dict, dn, (int)sizeof dict, " >>\nstream\n");
        if (pp_write(fd, dict, dn, &off) || pp_write(fd, stream, sl, &off) ||
            pp_write(fd, "\nendstream\nendobj\n",
                     slen("\nendstream\nendobj\n"), &off)) { err = -1; break; }
    }
    unsigned long xref = off;
    char tr[512];
    int tn = 0;
    if (!err) {
        tn = pp_astr(tr, 0, (int)sizeof tr, "xref\n0 ");
        tn = (int)app_dec(tr, (unsigned)tn, (unsigned long)(3 + 2 * pages + 1), (unsigned)sizeof tr);
        tn = pp_astr(tr, tn, (int)sizeof tr, "\n0000000000 65535 f \n");
        for (int num = 1; num <= 3 + 2 * pages && tn < (int)sizeof tr - 24; num++) {
            char o10[12];
            pp_off10(o10, ooff[num]);
            for (int k = 0; k < 10; k++) tr[tn++] = o10[k];
            tn = pp_astr(tr, tn, (int)sizeof tr, " 00000 n \n");
        }
        tn = pp_astr(tr, tn, (int)sizeof tr, "trailer\n<< /Size ");
        tn = (int)app_dec(tr, (unsigned)tn, (unsigned long)(3 + 2 * pages + 1), (unsigned)sizeof tr);
        tn = pp_astr(tr, tn, (int)sizeof tr, " /Root 1 0 R >>\nstartxref\n");
        tn = (int)app_dec(tr, (unsigned)tn, xref, (unsigned)sizeof tr);
        tn = pp_astr(tr, tn, (int)sizeof tr, "\n%%EOF\n");
        if (pp_write(fd, tr, tn, &off)) err = -1;
    }
    wc_close(fd);
    if (err) {
        log_str("browser: print save failed", "");
        render_screen();
        return;
    }
    wc_disk_sync();
    print_saved = 1;
    char lb[256];
    int n = 0;
    const char *pre = "browser: print saved ";
    while (*pre && n < (int)sizeof lb - 40) lb[n++] = *pre++;
    n = pp_astr(lb, n, (int)sizeof lb, print_path);
    n = pp_astr(lb, n, (int)sizeof lb, " pages=");
    n = (int)app_dec(lb, (unsigned)n, (unsigned long)pages, (unsigned)sizeof lb);
    n = pp_astr(lb, n, (int)sizeof lb, " bytes=");
    n = (int)app_dec(lb, (unsigned)n, off, (unsigned)sizeof lb);
    lb[n++] = '\n';
    wc_write(STDOUT_FILENO, lb, n);
    render_screen();
}

static void fullscreen_toggle(void)
{
    long r = wc_wm_fullscreen();
    if (r == 1) {
        g_fullscreen = 1;
        g_body_y = 0;
        g_page_x = 0;
        menu_open = 0;
        ui_submenu = -1;
        popup_open = 0;
        g_dirty = 1;
        log_str("browser: fullscreen on", "");
        scopy(status, sizeof status, "PLEIN ECRAN - F11 OU ECHAP POUR QUITTER");
    } else if (r == 0) {
        g_fullscreen = 0;
        g_body_y = 78;
        g_page_x = 34;
        g_dirty = 1;
        log_str("browser: fullscreen off", "");
        scopy(status, sizeof status, "PAGE CHARGEE - F11 PLEIN ECRAN");
    } else {
        log_str("browser: fullscreen unavailable", "");
    }
    render_screen();
}

/* Close the modal UI that a lone Escape dismisses, in priority order. An
 * Escape is held for one byte: ESC [ 2 3 ~ (F11) and ESC [ 2 0 ~ (F9) must
 * still reach the CSI parser while a menu, the address bar or a text field
 * has the focus. When no byte follows, the main loop flushes it here. */
static void browser_esc_modal_close(void)
{
    if (print_open) {
        print_close();
        return;
    }
    if (g_fullscreen) {
        fullscreen_toggle();
        return;
    }
    if (g_select_fi >= 0) {
        gfx_select_key(3);
        return;
    }
    if (popup_open) {
        popup_open = 0;
        popup_sel = -1;
        log_str("browser: popup close", "");
        render_screen();
    } else if (menu_open) {
        menu_open = 0;
        log_str("browser: menu close", "");
        render_screen();
    } else if (find_open) {
        find_close_box();
    } else if (dl_open) {
        dl_toggle();
    } else if (img_mode) {
        img_mode = 0;
        scopy(status, sizeof status, "PAGE CHARGEE - TAB POUR ADRESSE");
        render_screen();
    } else if (fav_edit_active) {
        fav_edit_active = 0;
        scopy(status, sizeof status, "RENOMMAGE ANNULE");
        if (fav_page && page_mode) fav_page_build();
        render_screen();
    } else if (field_active) {
        field_active = 0;
        field_focus = 0;
        scopy(status, sizeof status, "MODE PAGE - TAB POUR ADRESSE");
        render_html(last_html);
        render_screen();
    } else if (addr_edit) {
        if (last_html[0] != '\0') {
            addr_edit = 0;
            page_mode = 1;
            scopy(status, sizeof status, "MODE PAGE - TAB POUR ADRESSE");
            render_screen();
        }
    }
}

/* Keyboard scroll: the focused overflow:auto box first, then the page.
 * what: 0 up, 1 down, 2 page up, 3 page down, 4 home, 5 end. */
static int scroll_key(int what)
{
    if (page_mode && !addr_edit && !img_mode && !field_active && !fav_page && !dl_open &&
        gfx_scrollbox_key(what)) {
        render_screen();
        return 1;
    }
    if (!page_mode || addr_edit || img_mode || fav_page || dl_open) return 0;
    int max_scroll = nlines - BR_BODY;
    if (max_scroll < 0) max_scroll = 0;
    int before = scroll;
    if (what == 0) scroll--;
    else if (what == 1) scroll++;
    else if (what == 2) scroll -= BR_BODY - 2;
    else if (what == 3) scroll += BR_BODY - 2;
    else if (what == 4) scroll = 0;
    else if (what == 5) scroll = max_scroll;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll == before) return 0;
    render_screen();
    return 1;
}

static void handle_key(unsigned char c)
{
    if (print_open) {
        if (c == 27) { esc_state = 1; esc_modal = 1; return; }
        if (c == 16) { print_close(); return; }
        if (c == '\n' || c == '\r' || c == 's' || c == 'S') { print_save(); return; }
        return;
    }
    if (!img_mode && !addr_edit && !find_open && !dl_open && gfx_site_yt_key(c))
        return;
    if (esc_state == 1) {
        if (c == '[') { esc_state = 2; esc_num = 0; esc_mod = 0; esc_mod_phase = 0; esc_modal = 0; return; }
        /* A lone ESC followed by an ordinary key: let the key through. */
        esc_state = 0;
        if (esc_modal) { esc_modal = 0; browser_esc_modal_close(); }
    }
    if (esc_state == 2) {
        if (c >= '0' && c <= '9') {
            if (esc_mod_phase) esc_mod = esc_mod * 10 + (c - '0');
            else esc_num = esc_num * 10 + (c - '0');
            return;
        }
        if (c == ';') { esc_mod_phase = 1; return; }
        int enum_ = esc_num, emod = esc_mod;
        esc_state = 0;
        esc_num = 0;
        esc_mod = 0;
        esc_mod_phase = 0;
        int emm = emod > 0 ? emod - 1 : 0;
        int esh = (emm & 1) ? 1 : 0;             /* Shift bit of xterm modifier */
        int ect = (emm & 4) ? 1 : 0;             /* Ctrl bit */
        int field_txt = field_active && page_mode && field_focus >= 0 &&
                        field_focus < g_fields_n &&
                        (g_fields[field_focus].kind == GFK_TEXT ||
                         g_fields[field_focus].kind == GFK_PASSWORD ||
                         g_fields[field_focus].kind == GFK_TEXTAREA);
        if (c == '~') {
            if (enum_ == 23) fullscreen_toggle();
            else if (enum_ == 20) reader_toggle();
            else if (enum_ == 15) { wc_puts("browser: reload f5\n"); browser_reload(); }
            else if (field_txt && (enum_ == 1 || enum_ == 7)) gfx_field_edit_key(2, esh);   /* Home */
            else if (field_txt && (enum_ == 4 || enum_ == 8)) gfx_field_edit_key(3, esh);   /* End */
            else if (field_txt && enum_ == 3) gfx_field_edit_key(4, esh);                  /* Delete */
            else if (enum_ == 5) scroll_key(2);          /* PgUp */
            else if (enum_ == 6) scroll_key(3);          /* PgDn */
            else if (enum_ == 1 || enum_ == 7) scroll_key(4);  /* Home */
            else if (enum_ == 4 || enum_ == 8) scroll_key(5);  /* End */
            return;
        }
        if (enum_ != 0 && !field_txt) return;
        if (enum_ != 0 && emod == 0) return;
        if (popup_open && enum_ == 0 && emod == 0) {
            if (c == 'A') gfx_popup_move(-1);
            else if (c == 'B') gfx_popup_move(1);
            return;
        }
        if (g_select_fi >= 0 && enum_ == 0 && emod == 0 && (c == 'A' || c == 'B')) {
            gfx_select_key(c == 'A' ? 0 : 1);
            return;
        }
        if (!page_mode)
            return;
        if (field_txt && (c == 'D' || c == 'C' || c == 'H' || c == 'F' ||
                          ((c == 'A' || c == 'B') && g_fields[field_focus].kind == GFK_TEXTAREA))) {
            int what = c == 'D' ? (ect ? 8 : 0) : c == 'C' ? (ect ? 9 : 1) :
                       c == 'H' ? 2 : c == 'F' ? 3 : c == 'A' ? 5 : 6;
            gfx_field_edit_key(what, esh);
            return;
        }
        if (emod != 0) return;
        if (c == 'Z') {
            if (tab_count > 1) tab_switch((tab_idx + tab_count - 1) % tab_count);
            return;
        }
        if (c == 'D') hist_back();
        else if (c == 'C') hist_forward();
        if (c == 'A') {
            if (fav_page && page_mode && !fav_edit_active) {
                if (fav_sel > 0) fav_sel--;
                fav_page_build();
                render_screen();
                return;
            }
            if (scroll_key(0)) return;
            if (scroll > 0) scroll--, render_screen();
        } else if (c == 'B') {
            if (fav_page && page_mode && !fav_edit_active) {
                if (fav_sel + 1 < fav_n) fav_sel++;
                fav_page_build();
                render_screen();
                return;
            }
            if (scroll_key(1)) return;
            scroll++;
            render_screen();
        } else if (c == 'H') {
            scroll_key(4);
        } else if (c == 'F') {
            scroll_key(5);
        }
        return;
    }
    if (c == 27) {
        esc_state = 1;
        esc_modal = (menu_open || popup_open || find_open || dl_open || img_mode ||
                     field_active || addr_edit || fav_edit_active ||
                     print_open || g_fullscreen) ? 1 : 0;
        return;
    }
    if (popup_open) {
        if (c == '\n' || c == '\r') { gfx_popup_key_activate(); return; }
    }
    if (c == 18) { browser_reload(); return; }    /* Ctrl+R: reload */
    if (c == 8 && !addr_edit && !field_active && !fav_edit_active) {
        log_str("browser: shortcut ctrl+h", "");
        history_page_query("");
        return;
    }
    if (c == 6) {                      /* Ctrl+F: find in page */
        if (!find_open) {
            dl_open = 0;
            find_open_box();
        }
        return;
    }
    if (find_open) {
        if (c == '\n' || c == '\r') { find_next_match(); return; }
        if (c == 8 || c == 127) {
            if (find_len > 0) {
                find_query[--find_len] = '\0';
                find_idx = 0;
                find_render();
                find_log_query();
                render_screen();
            }
            return;
        }
        if (c >= 32 && c < 127) {
            if (find_len < BR_FIND_MAX - 1) {
                find_query[find_len++] = (char)c;
                find_query[find_len] = '\0';
                find_idx = 0;
                find_render();
                find_log_query();
                render_screen();
            }
            return;
        }
        return;
    }
    if (dl_open) {
        if (c == 12) {
            dl_open = 0;             /* Ctrl+L leaves the panel for the bar */
        } else if (c == 'j' || c == 'J' || c == 'd' || c == 'D') {
            dl_toggle();
            return;
        } else {
        if (c == '\n' || c == '\r') {
            dl_open_entry(dl_sel);
            return;
        }
        return;
        }
    }
    if (fav_page && page_mode && !addr_edit && !dl_open) {
        if (fav_edit_active) {
            if (c == '\n' || c == '\r') { fav_rename_commit(); return; }
            if (c == 8 || c == 127) {
                int l = slen(fav_edit_buf);
                if (l > 0) fav_edit_buf[l - 1] = '\0';
                fav_page_build();
                render_screen();
                return;
            }
            if (c >= 32 && c < 127) {
                int l = slen(fav_edit_buf);
                if (l < BR_TITLE_MAX - 1) {
                    fav_edit_buf[l] = (char)c;
                    fav_edit_buf[l + 1] = '\0';
                }
                fav_page_build();
                render_screen();
                return;
            }
            return;
        }
        if (c == 'r' || c == 'R') { fav_rename_start(); return; }
        if (c == 'x' || c == 'X' || c == 127) { fav_remove(fav_sel); return; }
        if (c == '[') { fav_move(-1); return; }
        if (c == ']') { fav_move(1); return; }
        if (c == '\n' || c == '\r') { fav_open_idx(fav_sel); return; }
        if (c >= '1' && c <= '8') {
            int idx = c - '1';
            if (idx < fav_n) { fav_sel = idx; fav_open_idx(idx); }
            return;
        }
    }
    if (c == 17)                       /* Ctrl+Q: close the browser */
        wc_exit(0);
    if (c == 20) { tab_new(); return; }          /* Ctrl+T */
    if (c == 28) { tab_reopen(); return; }       /* Ctrl+Shift+T */
    if (c == 23) { tab_close(); return; }        /* Ctrl+W */
    if ((c == 14 || c == 15) && tab_count > 1) { tab_switch((tab_idx + 1) % tab_count); return; }
    if (c == 16) { print_preview_open(); return; }   /* Ctrl+P: print preview */

    /* Address editing and active form fields own Enter. The video shortcut
     * below only sees Enter once neither the bar nor a field is active. */
    if (addr_edit) {
        if (c == 27 && last_html[0] != '\0') {
            addr_edit = 0;
            page_mode = 1;
            scopy(status, sizeof status, "MODE PAGE - TAB POUR ADRESSE");
            render_screen();
            return;
        }
        if (c == '\n') {
            if (addr_len > 0)
                fetch_url(addr, 0);
            return;
        }
        if (c == 8 || c == 127) {
            if (addr_len > 0) addr[--addr_len] = '\0';
            render_screen();
            return;
        }
        if (c == 12) {
            /* Ctrl+L selects the whole address in Windows; here the surface
             * has no selection, so it clears it and lets typing replace it. */
            addr_len = 0;
            addr[0] = '\0';
            log_str("browser: shortcut ctrl+l", "");
            scopy(status, sizeof status, "MODE ADRESSE - NOUVELLE URL");
            render_screen();
            return;
        }
        if (c == 9) {
            addr_edit = 0;
            page_mode = 1;
            scopy(status, sizeof status, "MODE PAGE - TAB POUR ADRESSE");
            render_screen();
            return;
        }
        if (c >= 32 && c < 127) {
            addr_insert((char)c);
            render_screen();
        }
        return;
    }

    if (g_fields_n > 0) {
        if (c == 9) {
            if (!field_active) {
                field_active = 1;
                field_focus = 0;
                for (int k = 0; k < g_fields_n; k++)
                    if (g_fields[k].kind != GFK_HIDDEN) { field_focus = k; break; }
            } else {
                int n = g_fields_n, f = field_focus;
                for (int k = 0; k < n; k++) {
                    f = (f + 1) % n;
                    if (g_fields[f].kind != GFK_HIDDEN) break;
                }
                field_focus = f;
            }
            {
                char lb[96];
                int ln = 0;
                const char *pre = "browser: tab field=";
                while (*pre && ln < 90) lb[ln++] = *pre++;
                if (field_focus >= 0 && field_focus < g_fields_n)
                    for (int k = 0; g_fields[field_focus].name[k] && ln < 90; k++)
                        lb[ln++] = g_fields[field_focus].name[k];
                lb[ln++] = '\n';
                wc_write(STDOUT_FILENO, lb, (unsigned)ln);
            }
            g_dirty = 1;
            scopy(status, sizeof status, "CHAMP ACTIF - ECHAP POUR SORTIR");
            render_screen();
            return;
        }
        if (field_active) {
            if (c == 12) {
                field_active = 0;
                g_focus_node = -1;
                g_dirty = 1;
            } else {
                (void)gfx_forms_key(c);
                return;
            }
        }
        if (c == '\n' && page_mode) {
            gfx_submit_form(-1, 0);
            return;
        }
    }
    if (c == '\n' && page_mode && (field_n > 0 || (form_post && field_submit_name[0])) && !field_active) {
        submit_form();
        return;
    }
    if (c == 9 || c == 12) {
        addr_edit = 1;
        page_mode = 0;
        if (c == 12) {                 /* Ctrl+L starts a fresh address */
            addr_len = 0;
            addr[0] = '\0';
            log_str("browser: shortcut ctrl+l", "");
        } else {
            addr_len = slen(addr);
        }
        scopy(status, sizeof status, "MODE ADRESSE - ENTREE POUR CHARGER");
        render_screen();
        return;
    }
    if (field_active && field_n > 0 && field_focus < field_n) {
        if (c == 8 || c == 127) {
            int f = field_focus;
            int l = slen(field_val[f]);
            if (l > 0) field_val[f][l - 1] = '\0';
            render_html(last_html);
            render_screen();
            return;
        }
        if (c == '\n') {
            submit_form();
            return;
        }
        if (c == '0') {
            for (int i = 0; i < BR_FIELD_MAX; i++) field_val[i][0] = '\0';
            field_focus = 0;
            render_html(last_html);
            render_screen();
            return;
        }
        if (c >= 32 && c < 127) {
            int f = field_focus;
            int l = slen(field_val[f]);
            if (l < BR_FIELD_VAL - 1) {
                field_val[f][l] = (char)c;
                field_val[f][l + 1] = '\0';
                render_html(last_html);
                render_screen();
            }
            return;
        }
    }
    if ((c == ']' || c == '[') && reader_chunks > 1 && !field_active) {
        if (c == ']' && reader_chunk + 1 < reader_chunks) reader_chunk++;
        else if (c == '[' && reader_chunk > 0) reader_chunk--;
        else return;
        render_html(last_html);
        log_reader_current();
        render_screen();
        return;
    }
    if (img_mode) {
        if (c == 'i' || c == 'I') { image_toggle(); return; }
        img_mode = 0;
    }
    if (c == 2) { fav_toggle_bar(); return; }  /* Ctrl+Shift+B */
    if (c == 4) { fav_add_current(); return; }
    if (c == 29) { zoom_step(1); return; }     /* Ctrl+Plus */
    if (c == 30) { zoom_step(-1); return; }    /* Ctrl+Moins */
    if (c == 31) { zoom_step(0); return; }     /* Ctrl+0 */
    if (c == 'f' || c == 'F') { fav_next(); return; }
    if (c == 'd' || c == 'D') { download_current(); return; }
    if (c == 'j' || c == 'J') { dl_toggle(); return; }
    if (c == 'i' || c == 'I') { image_toggle(); return; }
    if (c == 13 || c == '\r' || c == '\n') {
        /* Enter on a YouTube page with resolved stream launches the player */
        if (yt_stream[0] != '\0' || video_url[0] != '\0') {
            c = 'v';
        } else {
            return;
        }
    }
    if (c == 'v' || c == 'V') {
        char vurl[YT_URL_MAX];
        vurl[0] = '\0';
        if (video_url[0] != '\0') {
            scopy(vurl, sizeof vurl, video_url);
        } else if (yt_stream[0] != '\0') {
            scopy(vurl, sizeof vurl, yt_stream);
        } else if (yt_extract(current_url)) {
            /* construct youtube watch url from yt_id */
            unsigned n = 0;
            const char *p = "https://www.youtube.com/watch?v=";
            while (*p && n < sizeof vurl - 1) vurl[n++] = *p++;
            for (int i = 0; yt_id[i] && n < sizeof vurl - 1; i++) vurl[n++] = yt_id[i];
            vurl[n] = '\0';
        }
        if (vurl[0] != '\0') {
            browser_play_inline(vurl, yt_audio_url);
        } else {
            scopy(status, sizeof status, "AUCUNE VIDEO DANS LA PAGE");
            render_screen();
        }
        return;
    }
    if (c == 'r' || c == 'R') {
        browser_reload();
        return;
    }
    if (c >= '1' && c <= '9') {
        int which = c - '1';
        if (which < link_n) {
            if (has_video_ext(links[which]))
                play_video_url(links[which]);
            else if (has_download_ext(links[which]))
                download_url(links[which]);
            else
                fetch_url(links[which], 0);
        }
        return;
    }
    if (c == 'h' || c == 'H') {
        home_page();
    }
}

/* --- start ------------------------------------------------------------ */

static int home_esc(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1) {
        if (*s == '&') n = ini_put(b, n, cap, "&amp;");
        else if (*s == '<') n = ini_put(b, n, cap, "&lt;");
        else if (*s == '>') n = ini_put(b, n, cap, "&gt;");
        else if (*s == '"') n = ini_put(b, n, cap, "&quot;");
        else { b[n++] = *s; b[n] = '\0'; }
        s++;
    }
    return n;
}

static void home_page(void)
{
    int n = 0;
    edge_error_active = 0;
    find_reset_silent();
    dl_open = 0;
    ui_newtab = 1;
    ui_sidebar = 0;
    n = ini_put(homebuf, n, BR_INI_MAX,
        "<html><head><style>h1{text-align:center;color:#38bdf8}"
        "p{color:#f8fafc}.accent{color:#f472b6;font-weight:bold}"
        ".note{color:#fde68a;font-style:italic}a{color:#38bdf8}</style></head>"
        "<body><h1>Nouvel onglet</h1>"
        "<p>WindClone Edge - raccourcis des sites les plus visites.</p>"
        "<p>Ctrl+L ou clic adresse, Entree charger, Tab page/adresse, Ctrl+T nouvel onglet, Ctrl+Tab onglet suivant, Ctrl+W fermer.</p>"
        "<p>I affiche l'image (JPEG jusqu'a 1280x720), Entree lit la video ou le flux resolu, D telecharge, Ctrl+D favori, F suivant.</p>");
    n = ini_put(homebuf, n, BR_INI_MAX, "<h2>Sites les plus visites</h2>");
    if (recent_n == 0) {
        n = ini_put(homebuf, n, BR_INI_MAX, "<p>Aucune visite - les raccourcis apparaitront ici.</p>");
    } else {
        n = ini_put(homebuf, n, BR_INI_MAX, "<ul>");
        for (int i = 0; i < recent_n && i < 6; i++) {
            n = ini_put(homebuf, n, BR_INI_MAX, "<li><a href=\"");
            n = home_esc(homebuf, n, BR_INI_MAX, recent_url[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "\">");
            n = home_esc(homebuf, n, BR_INI_MAX,
                         recent_title[i][0] ? recent_title[i] : recent_url[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "</a></li>");
        }
        n = ini_put(homebuf, n, BR_INI_MAX, "</ul>");
    }
    n = ini_put(homebuf, n, BR_INI_MAX, "<h2>Signets</h2>");
    if (fav_n == 0) {
        n = ini_put(homebuf, n, BR_INI_MAX, "<p>Aucun signet - Ctrl+D pour ajouter la page.</p>");
    } else {
        n = ini_put(homebuf, n, BR_INI_MAX, "<ul>");
        for (int i = 0; i < fav_n; i++) {
            n = ini_put(homebuf, n, BR_INI_MAX, "<li><a href=\"");
            n = home_esc(homebuf, n, BR_INI_MAX, favs[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "\">");
            n = home_esc(homebuf, n, BR_INI_MAX, fav_title[i][0] ? fav_title[i] : favs[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "</a></li>");
        }
        n = ini_put(homebuf, n, BR_INI_MAX, "</ul>");
    }
    n = ini_put(homebuf, n, BR_INI_MAX, "<h2>Derniers sites visites</h2>");
    if (recent_n == 0) {
        n = ini_put(homebuf, n, BR_INI_MAX, "<p>Aucun site visite pour le moment.</p>");
    } else {
        n = ini_put(homebuf, n, BR_INI_MAX, "<ul>");
        for (int i = 0; i < recent_n; i++) {
            n = ini_put(homebuf, n, BR_INI_MAX, "<li><a href=\"");
            n = home_esc(homebuf, n, BR_INI_MAX, recent_url[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "\">");
            n = home_esc(homebuf, n, BR_INI_MAX,
                         recent_title[i][0] ? recent_title[i] : recent_url[i]);
            n = ini_put(homebuf, n, BR_INI_MAX, "</a></li>");
        }
        n = ini_put(homebuf, n, BR_INI_MAX, "</ul>");
    }
    n = ini_put(homebuf, n, BR_INI_MAX, "</body></html>");
    render_html(homebuf);
    scopy(title, sizeof title, "Nouvel onglet");
    digest = wc_fnv1a(page, 0);
    tags = 1;
    addr[0] = '\0';
    addr_len = 0;
    current_url[0] = '\0';
    current_secure = 0;
    addr_edit = 1;
    page_mode = 0;
    tab_url[tab_idx][0] = '\0';
    hist_n[tab_idx] = 0;
    hist_pos[tab_idx] = -1;
    scopy(tab_title[tab_idx], BR_TITLE_MAX, "Nouvel onglet");
    tab_loading[tab_idx] = 0;
    scopy(status, sizeof status, "NOUVEL ONGLET - CTRL+L POUR UNE ADRESSE");
    say_url("browser: home ", "about:home");
    {
        int ns = recent_n < 6 ? recent_n : 6;
        char line[64];
        unsigned ln = app(line, 0, "browser: newtab shortcuts ", sizeof line);
        ln = app_dec(line, ln, (unsigned long)ns, sizeof line);
        line[ln++] = '\n';
        wc_write(STDOUT_FILENO, line, ln);
    }
    for (int i = 0; i < fav_n; i++)
        say_url("browser: bookmark ", favs[i]);
    for (int i = 0; i < recent_n; i++) {
        say_url("browser: recent ", recent_url[i]);
        if (i < 6) say_url("browser: newtab shortcut ", recent_url[i]);
    }
    render_screen();
}

/* Live page engine: timers, requestAnimationFrame and canvas 2D keep running
 * after load. Runs at most once per 10 ms tick to stay cheap when idle. */
static unsigned long js_live_last_tick;
static void browser_js_live_poll(void)
{
    unsigned long tk = wc_ticks();
    if (tk == js_live_last_tick)
        return;
    js_live_last_tick = tk;
    if (img_mode)
        return;
    unsigned nl = br_js_live_pump(page, BR_PAGE_MAX);
    if (nl != 0) {
        char old_title[BR_TITLE_MAX];
        scopy(old_title, sizeof old_title, title);
        plen = nl;
        int sv = scroll;
        render_html(page);
        scroll = sv;
        if (page_mode && !seq(old_title, title)) {
            scopy(tab_title[tab_idx], BR_TITLE_MAX, title[0] ? title : "Sans titre");
            say_url("browser: title ", title[0] ? title : "Sans titre");
        }
        render_screen();
    }
    {
        char jt[BR_TITLE_MAX];
        if (br_js_take_title(jt, (int)sizeof jt) && !seq(jt, title)) {
            scopy(title, sizeof title, jt);
            if (page_mode) {
                scopy(tab_title[tab_idx], BR_TITLE_MAX, jt[0] ? jt : "Sans titre");
                say_url("browser: title ", jt[0] ? jt : "Sans titre");
                g_dirty = 1;
                render_screen();
            }
        }
    }
    char jsnav[BR_URL_MAX], jspush[BR_URL_MAX];
    jsnav[0] = '\0';
    jspush[0] = '\0';
    br_js_take_push(jspush, sizeof jspush);
    br_js_take_navigation(jsnav, sizeof jsnav);
    if (jspush[0] != '\0') {
        say_url("browser: pushstate ", jspush);
        scopy(addr, sizeof addr, jspush);
        addr_len = slen(addr);
        scopy(current_url, sizeof current_url, jspush);
        current_secure = starts(jspush, "https://");
        scopy(tab_url[tab_idx], BR_URL_MAX, current_url);
    } else if (jsnav[0] != '\0' && !seq(jsnav, current_url)) {
        say_url("browser: js navigate ", jsnav);
        fetch_url(jsnav, 0);
        return;
    }
    if (br_js_live_canvas_dirty()) {
        gfx_invalidate();
        render_screen();
    }
}

void _start(int argc, char **argv)
{
    if (!gfx_lazy_init()) {
        static const char msg[] = "browser: render buffers unavailable\n";
        wc_write(STDOUT_FILENO, msg, sizeof msg - 1);
        return;
    }
    page = (char *)wc_big_alloc((void **)(void *)&page, BR_PAGE_MAX + 1);
    last_html = (char *)wc_big_alloc((void **)(void *)&last_html, BR_LAST_MAX + 1);
    img_file = (unsigned char *)wc_big_alloc((void **)(void *)&img_file, BR_IMG_FILE_MAX);
    img_rgb = (unsigned char *)wc_big_alloc((void **)(void *)&img_rgb,
                                            JPEG_MAX_W * JPEG_MAX_H * 3);
#ifdef WC_BIG_VIDEO
    /* Video and PCM work buffers stay untouched unless a video is played. */
    rgb = (unsigned char *)wc_big_alloc((void **)(void *)&rgb, VP_RGB_BYTES);
    vp_aac_pcm = (int16_t *)wc_big_alloc((void **)(void *)&vp_aac_pcm,
                                         (1 << 17) * sizeof(int16_t));
    annexb_buf = (unsigned char *)wc_big_alloc((void **)(void *)&annexb_buf,
                                               VP_ANNEXB_BYTES);
    vp_scaled_pcm = (int16_t *)wc_big_alloc((void **)(void *)&vp_scaled_pcm,
                                            524288 * sizeof(int16_t));
    pcm16_buf = (int16_t *)wc_big_alloc((void **)(void *)&pcm16_buf,
                                        524288 * sizeof(int16_t));
#endif
    if (!page || !last_html || !img_file || !img_rgb) {
        static const char msg[] = "browser: memory buffers unavailable\n";
        wc_write(STDOUT_FILENO, msg, sizeof msg - 1);
        return;
    }
    page[0] = '\0';
    yt_id[0] = '\0';
    addr[0] = '\0';
    title[0] = '\0';
    tls[0] = '\0';
    for (int i = 0; i < BR_TAB_MAX; i++) {
        hist_n[i] = 0;
        hist_pos[i] = -1;
        tab_saved[i] = 0;
        tab_loading[i] = 0;
    }
    link_n = 0;
    scroll = 0;
    status[0] = '\0';
    last_html[0] = '\0';
    nav_has_url = 0;
    nav_youtube = 0;
    nav_push = 1;
    img_loaded = 0;
    img_mode = 0;
    fav_cycle = 0;
    fav_load();

    if (argc > 1 && argv[1] != 0 && argv[1][0] != '\0') {
        char a[BR_URL_MAX];
        scopy(a, sizeof a, argv[1]);
        fetch_url(a, 0);
    } else if (sess_n > 0) {
        /* Restore the previous session: active tab shown, the others loaded
         * in background tabs. */
        int act = sess_active;
        if (act < 0 || act >= sess_n) act = 0;
        /* Rebuild the tab strip in place from the saved URLs: the active
         * tab keeps its index so its first fetch does not overwrite the
         * URL of tab 0, and the other tabs load without adding slots. */
        tab_count = sess_n > BR_TAB_MAX ? BR_TAB_MAX : sess_n;
        tab_idx = act;
        for (int i = 0; i < tab_count; i++) {
            tab_saved[i] = 0;
            tab_loading[i] = 0;
            tab_muted[i] = 0;
            tab_pinned[i] = 0;
            tab_title[i][0] = '\0';
            hist_n[i] = 0;
            hist_pos[i] = -1;
        }
        char first[BR_URL_MAX];
        scopy(first, sizeof first, tab_url[act]);
        say_url("browser: tab restore ", first);
        session_restoring = 1;
        if (starts(first, "http://") || starts(first, "https://")) {
            fetch_url(first, 0);
        } else if (seq(first, "about:historique")) {
            history_page();
        } else if (seq(first, "about:cookies")) {
            cookie_page();
        } else if (seq(first, "about:favoris")) {
            fav_page_open();
        } else {
            home_page();
        }
        for (int i = 0; i < tab_count; i++) {
            if (i == act) continue;
            if (starts(tab_url[i], "http://") || starts(tab_url[i], "https://")) {
                char lb[64];
                unsigned n = wc_app_str(lb, 0, "browser: tab background ");
                n = wc_app_dec(lb, n, (unsigned long)(i + 1));
                n = wc_app_str(lb, n, "/");
                n = wc_app_dec(lb, n, (unsigned long)tab_count);
                lb[n++] = '\n';
                wc_write(STDOUT_FILENO, lb, n);
                tab_load_in_background(i);
            }
        }
        session_restoring = 0;
    } else {
        int r = read_fetched();
        if (r == 0) {
            /* A page the shell already fetched is the honest first screen;
             * load_fetched() logs the read/rendered contract exactly once. */
            plen = 0;
            nav_has_url = 0;
            nav_youtube = 0;
            nav_push = 1;
            load_fetched();
        } else {
            home_page();
        }
    }

    for (;;) {
        unsigned char c;
        if (keyq_pop(&c)) {
            handle_key(c);
            continue;
        }
        unsigned char kb[16];
        long got = wc_read_nb(0, kb, sizeof kb);
        if (got > 0) {
            for (long i = 0; i < got; i++)
                handle_key(kb[i]);
        } else if (esc_state == 1 && esc_modal) {
            /* No byte followed the ESC: it was a real Escape key press. */
            esc_state = 0;
            esc_modal = 0;
            browser_esc_modal_close();
        }
        static int wm_last_x = -1, wm_last_y = -1, wm_shift = 0, wm_ctrl = 0;
        struct wc_pointer_info pi;
        if (browser_pointer_poll(&pi) == 0) {
            browser_pointer_map(&pi);
            wm_last_x = pi.x; wm_last_y = pi.y;
            wm_shift = (pi.reserved & 2) ? 1 : 0;
            wm_ctrl = (pi.reserved & 1) ? 1 : 0;
            /* A held left button keeps dragging the inner scrollbar thumb. */
            if (g_sb_drag >= 0) {
                if (pi.left) gfx_scrollbox_drag(pi.x, pi.y);
                else gfx_scrollbox_drag_end();
            }
            if (pi.left && g_field_drag_fi >= 0) gfx_field_drag(pi.x, pi.y);
            else if (!pi.left) g_field_drag_fi = -1;
            if (popup_open)
                gfx_popup_hover(pi.x, pi.y);
            if (pi.clicked)
                browser_pointer_click(&pi);
            if (pi.right_clicked)
                browser_pointer_right_click(&pi);
            if (pi.middle_clicked)
                browser_pointer_middle_click(&pi);
            browser_tab_drag_update(&pi);
            gfx_hover_update(&pi);
        }
        long wd = wc_wm_wheel();
        if (wd != 0) {
            int delta = (int)wd;
            int before = scroll;
            if (g_select_fi >= 0 && page_mode && !addr_edit && !img_mode &&
                !fav_page && !dl_open) {
                gfx_select_wheel(delta);
            } else if (wm_ctrl && page_mode && !addr_edit && !img_mode && !field_active) {
                zoom_step(delta > 0 ? 1 : -1);
            } else if (page_mode && !addr_edit && !img_mode && !field_active &&
                (wm_shift ? gfx_scroll_at_xy(wm_last_x, wm_last_y, delta, 0, scroll * 11)
                          : gfx_scroll_at_xy(wm_last_x, wm_last_y, 0, delta, scroll * 11))) {
                render_screen();
            } else if (page_mode && !addr_edit && !img_mode && !field_active) {
                scroll -= delta * 6;   /* 6 lines x 11 px = 66 px par cran */
                int max_scroll = nlines - BR_BODY;
                if (max_scroll < 0) max_scroll = 0;
                if (scroll < 0) scroll = 0;
                if (scroll > max_scroll) scroll = max_scroll;
                char wl[96];
                unsigned wn = app(wl, 0, "browser: wheel delta=", sizeof wl);
                wn = app_dec(wl, wn, (unsigned long)(delta < 0 ? -delta : delta), sizeof wl);
                wn = app(wl, wn, delta < 0 ? " down" : " up", sizeof wl);
                wn = app(wl, wn, " scroll=", sizeof wl);
                wn = app_dec(wl, wn, (unsigned long)scroll, sizeof wl);
                wl[wn++] = '\n';
                wc_write(STDOUT_FILENO, wl, wn);
                if (scroll != before)
                    render_screen();
            }
        }
        /* Repaint while a CSS animation is running (~25 fps). */
        if ((g_anim_running > 0 || g_gif_running > 0) && page_mode && !addr_edit && !img_mode && !dl_open) {
            static unsigned long anim_last;
            unsigned long nt = wc_ticks();
            if (nt - anim_last >= 4) {
                anim_last = nt;
                g_dirty = 1;
                render_screen();
            }
        }
        gfx_pump_images();
        gfx_pump_css();
        gfx_pump_fonts();
        browser_js_live_poll();
        /* Idle wait: a permanent sched_yield() loop keeps the process at
         * ~70% CPU and burns the 60 s per-process budget (PROC_CPU_LIMIT_TICKS)
         * while waiting for input, which killed the browser mid-test in
         * edge-v2 and edgechrome. A 1 ms sleep keeps input and 25 fps
         * animations responsive without charging CPU ticks while idle. */
        wc_sleep(1);
    }
    wc_exit(0);
}
