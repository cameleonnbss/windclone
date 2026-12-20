/* eventlog.c — Observateur d'événements réel.
 *
 * Fenêtre de lecture du journal noyau (anneau de log.h) : elle affiche les
 * messages réels produits par le démarrage, les pilotes, le WM, le shell et
 * les applications, se met à jour quand de nouveaux messages arrivent, et
 * permet de filtrer par saisie et de défiler. Ce n'est pas une liste vide :
 * chaque ligne vient de log_copy_line().
 */
#include <stdint.h>
#include <stddef.h>
#include "eventlog.h"
#include "gfx.h"
#include "log.h"
#include "serial.h"
#include "string.h"
#include "timer.h"

#define EV_MAX_LINES 64
#define EV_LINE_LEN  160
#define EV_FILTER_MAX 32

static int ev_active;
static int ev_scroll;      /* lignes masquées au-dessus de la vue (0 = fin) */
static int ev_editing;     /* le champ filtre a le clavier */
static char ev_filter[EV_FILTER_MAX];
static int ev_filter_len;
static int ev_seen_entries = -1;

static char ev_lines[EV_MAX_LINES][EV_LINE_LEN];

static char lc(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int contains_ci(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    int nl = (int)strlen(needle);
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (j < nl && hay[i + j] && lc(hay[i + j]) == lc(needle[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void log_num(const char *label, int v)
{
    serial_write(label);
    serial_write_dec((uint64_t)(v < 0 ? 0 : v));
    serial_write("\n");
}

void eventlog_open(void)
{
    ev_active = 1;
    ev_scroll = 0;
    ev_editing = 0;
    ev_filter[0] = '\0';
    ev_filter_len = 0;
    ev_seen_entries = -1;
    serial_write("eventlog: opened\n");
    log_num("eventlog: entries ", log_entries());
}

int eventlog_active(void) { return ev_active; }

void eventlog_close(void)
{
    if (!ev_active) return;
    ev_active = 0;
    ev_editing = 0;
    serial_write("eventlog: closed\n");
}

void eventlog_add(const char *text)
{
    if (!text) return;
    log_message("event: %s", text);
}

int eventlog_wants_frame(void)
{
    return ev_active && log_entries() != ev_seen_entries;
}

static int visible_rows(int h)
{
    int rows = (h - 24 - 34 - 22) / 16;
    if (rows < 1) rows = 1;
    if (rows > EV_MAX_LINES) rows = EV_MAX_LINES;
    return rows;
}

static void apply_scroll(int older_by, int rows)
{
    /* Compter les lignes filtrées pour borner le défilement. */
    int total = 0;
    char line[EV_LINE_LEN];
    int n = log_entries();
    for (int i = 0; i < n; i++) {
        if (log_copy_line(i, line, (int)sizeof line) != 0) continue;
        if (contains_ci(line, ev_filter)) total++;
    }
    int max_scroll = total > rows ? total - rows : 0;
    ev_scroll += older_by;
    if (ev_scroll < 0) ev_scroll = 0;
    if (ev_scroll > max_scroll) ev_scroll = max_scroll;
    serial_write("eventlog: scroll ");
    serial_write_dec((uint64_t)ev_scroll);
    serial_write("/");
    serial_write_dec((uint64_t)max_scroll);
    serial_write("\n");
}

static void finish_edit(void)
{
    if (!ev_editing) return;
    ev_editing = 0;
    serial_write("eventlog: filter '");
    serial_write(ev_filter);
    serial_write("'\n");
}

void eventlog_key(int ch)
{
    if (!ev_active) return;
    if (ev_editing) {
        if (ch == 27) { finish_edit(); return; }
        if (ch == '\r' || ch == '\n') { finish_edit(); return; }
        if (ch == 8 || ch == 127) {
            if (ev_filter_len > 0) ev_filter[--ev_filter_len] = '\0';
            ev_scroll = 0;
            return;
        }
        if (ch >= 32 && ch < 127 && ev_filter_len < EV_FILTER_MAX - 1) {
            ev_filter[ev_filter_len++] = (char)ch;
            ev_filter[ev_filter_len] = '\0';
            ev_scroll = 0;
            return;
        }
        return;
    }
    if (ch == 27) {
        /* La touche Échap peut être le premier octet d'une séquence CSI
         * (flèches) : les octets suivants sont ignorés, la fermeture passe
         * par Q ou le bouton de la fenêtre. */
        return;
    }
    if (ch == 'q' || ch == 'Q') { eventlog_close(); return; }
    if (ch == 'f' || ch == 'F' || ch == '/') { ev_editing = 1; return; }
    if (ch == 'c' || ch == 'C') {
        ev_filter[0] = '\0'; ev_filter_len = 0; ev_scroll = 0;
        serial_write("eventlog: filter ''\n");
        return;
    }
    if (ch == 'p' || ch == 'P') { apply_scroll(20, 20); return; }
    if (ch == 'n' || ch == 'N') { apply_scroll(-20, 20); return; }
    if (ch == 'd' || ch == 'D') { ev_scroll = 0; serial_write("eventlog: follow latest\n"); return; }
}

void eventlog_click(int mx, int my, int x, int y, int w, int h)
{
    if (!ev_active) return;
    /* Barre d'outils : champ filtre + boutons Haut / Bas / Dernier / Effacer. */
    if (my >= y + 26 && my < y + 52) {
        int box_w = w - 260;
        if (box_w < 80) box_w = 80;
        if (mx >= x + 8 && mx < x + 8 + box_w) {
            ev_editing = 1;
            serial_write("eventlog: edit filter\n");
            return;
        }
        int bx = x + w - 246;
        if (mx >= bx && mx < bx + 58) { finish_edit(); apply_scroll(20, visible_rows(h)); return; }
        if (mx >= bx + 62 && mx < bx + 120) { finish_edit(); apply_scroll(-20, visible_rows(h)); return; }
        if (mx >= bx + 124 && mx < bx + 182) {
            finish_edit(); ev_scroll = 0;
            serial_write("eventlog: follow latest\n");
            return;
        }
        if (mx >= bx + 186 && mx < bx + 244) {
            finish_edit();
            ev_filter[0] = '\0'; ev_filter_len = 0; ev_scroll = 0;
            serial_write("eventlog: filter ''\n");
            return;
        }
    }
}

void eventlog_draw(int x, int y, int w, int h)
{
    if (!ev_active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    /* En-tête */
    gfx_fill(x, y, w, 24, gfx_rgb(0xE8, 0xE8, 0xE8));
    gfx_text_ui(x + 8, y + 6, "Journal du noyau — événements réels", gfx_rgb(0x20, 0x20, 0x20));

    /* Barre d'outils */
    gfx_fill(x, y + 24, w, 32, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 55, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    int box_w = w - 260;
    if (box_w < 80) box_w = 80;
    gfx_fill(x + 8, y + 29, box_w, 22, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(x + 8, y + 29, box_w, 22,
              ev_editing ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xA0, 0xA8, 0xB4));
    char fbuf[48];
    int fi = 0;
    if (ev_filter_len == 0 && !ev_editing) {
        scopy(fbuf, (int)sizeof fbuf, "Filtrer (F) : ...");
    } else {
        scopy(fbuf, (int)sizeof fbuf, "Filtrer : ");
        fi = (int)strlen(fbuf);
        for (int i = 0; i < ev_filter_len && fi < 46; i++) fbuf[fi++] = ev_filter[i];
        if (ev_editing && fi < 46) fbuf[fi++] = '_';
        fbuf[fi] = '\0';
    }
    gfx_text_ui_ellipsis(x + 12, y + 33, fbuf, box_w - 8,
                         ev_filter_len ? gfx_rgb(0x00, 0x50, 0xA0) : gfx_rgb(0x80, 0x80, 0x80));

    const char *bl[4] = { "Haut", "Bas", "Dernier", "Effacer" };
    int bx = x + w - 246;
    for (int i = 0; i < 4; i++) {
        int bxx = bx + i * 62;
        gfx_fill(bxx, y + 29, 58, 22, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(bxx, y + 29, 58, 22, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(bxx + 6, y + 33, bl[i], gfx_rgb(0x1A, 0x1A, 0x1A));
    }

    /* Construire la vue filtrée depuis le journal noyau réel. */
    int total = 0;
    int n = log_entries();
    char line[EV_LINE_LEN];
    for (int i = 0; i < n && total < EV_MAX_LINES; i++) {
        if (log_copy_line(i, line, (int)sizeof line) != 0) continue;
        if (!contains_ci(line, ev_filter)) continue;
        scopy(ev_lines[total], EV_LINE_LEN, line);
        total++;
    }
    int rows = visible_rows(h);
    int max_scroll = total > rows ? total - rows : 0;
    if (ev_scroll > max_scroll) ev_scroll = max_scroll;
    if (ev_scroll < 0) ev_scroll = 0;
    int start = total - rows - ev_scroll;
    if (start < 0) start = 0;
    int shown = total - start;
    if (shown > rows) shown = rows;

    gfx_fill(x + 6, y + 60, w - 12, h - 60 - 20, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(x + 6, y + 60, w - 12, h - 60 - 20, gfx_rgb(0xC8, 0xCC, 0xD2));
    for (int r = 0; r < shown; r++) {
        gfx_text_ui_ellipsis(x + 12, y + 66 + r * 16, ev_lines[start + r],
                             w - 34, gfx_rgb(0x20, 0x20, 0x20));
    }
    if (total == 0) {
        gfx_text_ui(x + 12, y + 68,
                    ev_filter_len ? "Aucun événement ne correspond au filtre."
                                  : "Aucun événement dans le journal.",
                    gfx_rgb(0x80, 0x80, 0x80));
    }
    /* Barre de défilement */
    int track_y = y + 62;
    int track_h = h - 60 - 24;
    if (track_h < 10) track_h = 10;
    gfx_fill(x + w - 20, track_y, 10, track_h, gfx_rgb(0xE6, 0xE9, 0xEE));
    int thumb_h = total > rows ? track_h * rows / total : track_h;
    if (thumb_h < 12) thumb_h = 12;
    int thumb_y = track_y;
    if (max_scroll > 0) {
        int from_top = max_scroll - ev_scroll;
        thumb_y += (track_h - thumb_h) * from_top / max_scroll;
    }
    gfx_fill(x + w - 19, thumb_y, 8, thumb_h, gfx_rgb(0x80, 0x98, 0xB8));

    /* Pied : position réelle */
    char sbuf[96];
    scopy(sbuf, (int)sizeof sbuf, "Lignes ");
    int si = (int)strlen(sbuf);
    if (total == 0) { scopy(sbuf, (int)sizeof sbuf, "Journal vide"); si = (int)strlen(sbuf); }
    else {
        /* n affichées / total, défilement */
        char num[12]; int ni = 0; int v = start + 1;
        while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
        while (ni > 0 && si < 90) sbuf[si++] = num[--ni];
        sbuf[si++] = '-';
        ni = 0; v = start + shown;
        while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
        while (ni > 0 && si < 90) sbuf[si++] = num[--ni];
        scopy(sbuf + si, (int)sizeof sbuf - si, " sur ");
        si = (int)strlen(sbuf);
        ni = 0; v = total;
        while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
        while (ni > 0 && si < 90) sbuf[si++] = num[--ni];
        if (ev_scroll == 0) scopy(sbuf + si, (int)sizeof sbuf - si, "  (fin)");
        else scopy(sbuf + si, (int)sizeof sbuf - si, "  (défilé)");
    }
    gfx_fill(x, y + h - 20, w, 20, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 20, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_text_ui_ellipsis(x + 8, y + h - 16, sbuf, w - 16, gfx_rgb(0x44, 0x44, 0x44));
    ev_seen_entries = log_entries();
}

void eventlog_frame(int mx, int my, int left)
{
    (void)mx; (void)my; (void)left;
}
