/* WindClone — Visionneuse PDF.
 *
 * Reads a PDF from the VFS, extracts the text of its content streams
 * (uncompressed or FlateDecode through the shared inflate.h decoder), splits
 * it into pages and lines from the text operators (Tj, TJ, ', ", Td, TD, T*,
 * BT/ET) and paints the current page in a real WM window with page navigation.
 * It is a text viewer for simple PDFs, not a full PostScript renderer: a PDF
 * with no extractable text says so instead of inventing a page.
 */
#include <stdint.h>
#include <stddef.h>
#include "pdfwin.h"
#include "printpreview.h"
#include "gfx.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "../user/inflate.h"

#define PDF_FILE_MAX 65536
#define PDF_TEXT_MAX 16384
#define PDF_LINES    400
#define PDF_LINE_LEN 84
#define PDF_PAGES    32
#define PDF_PW       440
#define PDF_PH       250
#define PDF_PREV_LINES 24

static int active;
static char path_buf[128];
static char lines[PDF_LINES][PDF_LINE_LEN];
static int line_count;
static int page_start[PDF_PAGES + 1];
static int page_count;
static int page;
static char status[128];
static int parse_ok;
static int zoom_idx;
static int preview_mode;
static int preview_page;
static int preview_pages = 1;
static const int pdf_zooms[] = { 75, 100, 125, 150, 200 };
static int rot;
static int match_line = -1;
static int search_edit;
static char search_buf[48];
static int search_len;
static char search_msg[96];
static uint32_t page_surf[PDF_PW * PDF_PH];
static uint32_t rot_surf[PDF_PW * PDF_PH];

static uint8_t filebuf[PDF_FILE_MAX];
static uint8_t decbuf[PDF_FILE_MAX];
static char textbuf[PDF_TEXT_MAX];

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int find_bytes(const uint8_t *b, int n, int from, const char *needle)
{
    int nl = (int)strlen(needle);
    for (int i = from; i + nl <= n; i++) {
        int ok = 1;
        for (int j = 0; j < nl; j++)
            if (b[i + j] != (uint8_t)needle[j]) { ok = 0; break; }
        if (ok) return i;
    }
    return -1;
}

/* Append one extracted character to the current line. */
static int tlen;
static void tput(char c)
{
    if (tlen < PDF_TEXT_MAX - 2) textbuf[tlen++] = c;
}

/* Parse a PDF literal string starting after '(' and append its text. */
static int parse_pdf_string(const uint8_t *s, int n, int i)
{
    int depth = 1;
    while (i < n && depth > 0) {
        uint8_t c = s[i++];
        if (c == '\\') {
            if (i >= n) break;
            uint8_t e = s[i++];
            if (e == 'n') tput('\n');
            else if (e == 'r') tput('\r');
            else if (e == 't') tput('\t');
            else if (e == 'b' || e == 'f') tput(' ');
            else if (e >= '0' && e <= '7') {
                int v = e - '0';
                for (int k = 0; k < 2 && i < n && s[i] >= '0' && s[i] <= '7'; k++)
                    v = v * 8 + (s[i++] - '0');
                tput((char)v);
            } else if (e == '\r') {
                if (i < n && s[i] == '\n') i++;
            } else if (e == '\n') {
                /* line continuation */
            } else tput((char)e);
        } else if (c == '(') {
            depth++;
            tput('(');
        } else if (c == ')') {
            depth--;
            if (depth > 0) tput(')');
        } else if (c == '\r' || c == '\n') {
            tput(' ');
        } else {
            tput((char)c);
        }
    }
    return i;
}

/* Extract text from one content stream. */
static void extract_stream(const uint8_t *s, int n)
{
    int i = 0;
    while (i < n) {
        uint8_t c = s[i];
        if (c == '(') {
            i = parse_pdf_string(s, n, i + 1);
            continue;
        }
        if (c == 'T' && i + 1 < n) {
            uint8_t d = s[i + 1];
            if (d == '*' || d == 'd' || d == 'D') {
                tput('\n');
                i += 2;
                continue;
            }
        }
        if (c == '\'' || c == '"') {
            tput('\n');
            i++;
            continue;
        }
        if (c == 'B' && i + 1 < n && s[i + 1] == 'T') {
            /* A new text object starts a new page when the current one has
             * already produced text. */
            if (tlen > 0 && textbuf[tlen - 1] != '\f') tput('\f');
            i += 2;
            continue;
        }
        i++;
    }
}

static void build_lines(void)
{
    line_count = 0;
    page_count = 1;
    page_start[0] = 0;
    int i = 0;
    while (i < tlen && line_count < PDF_LINES) {
        if (textbuf[i] == '\f') {
            if (line_count > page_start[page_count - 1] && page_count < PDF_PAGES) {
                page_start[page_count] = line_count;
                page_count++;
            }
            i++;
            continue;
        }
        int len = 0;
        while (i < tlen && textbuf[i] != '\n' && textbuf[i] != '\f' &&
               len < PDF_LINE_LEN - 1) {
            char c = textbuf[i++];
            if (c == '\r' || c == '\t') c = ' ';
            if ((unsigned char)c < 32) c = ' ';
            lines[line_count][len++] = c;
        }
        while (i < tlen && textbuf[i] != '\n' && textbuf[i] != '\f') i++;
        if (i < tlen && textbuf[i] == '\n') i++;
        lines[line_count][len] = '\0';
        /* trim trailing spaces */
        while (len > 0 && lines[line_count][len - 1] == ' ') lines[line_count][--len] = '\0';
        if (len > 0) line_count++;
    }
    page_start[page_count] = line_count;
    if (line_count == 0) page_count = 1;
}

static void parse_pdf(void)
{
    tlen = 0;
    line_count = 0;
    page_count = 1;
    parse_ok = 0;
    int pos = 0;
    int streams = 0;
    while (pos < (int)sizeof filebuf) {
        int st = find_bytes(filebuf, (int)sizeof filebuf, pos, "stream");
        if (st < 0) break;
        /* "endstream" also contains "stream": skip it */
        if (st >= 3 && memcmp(filebuf + st - 3, "end", 3) == 0) { pos = st + 6; continue; }
        int data = st + 6;
        if (data < (int)sizeof filebuf && filebuf[data] == '\r') data++;
        if (data < (int)sizeof filebuf && filebuf[data] == '\n') data++;
        int en = find_bytes(filebuf, (int)sizeof filebuf, data, "endstream");
        if (en < 0) break;
        int len = en - data;
        while (len > 0 && (filebuf[data + len - 1] == '\r' || filebuf[data + len - 1] == '\n')) len--;
        /* Look back in the object dictionary for /FlateDecode and /Subtype /Image. */
        int d0 = st - 300; if (d0 < 0) d0 = 0;
        int flate = 0;
        for (int k = d0; k + 11 <= st; k++) {
            if (memcmp(filebuf + k, "/FlateDecode", 12) == 0) { flate = 1; break; }
        }
        int is_image = 0;
        for (int k = d0; k + 8 <= st; k++) {
            if (memcmp(filebuf + k, "/Subtype", 8) == 0) {
                int q = k + 8;
                while (q < st && (filebuf[q] == ' ' || filebuf[q] == '\t' ||
                                  filebuf[q] == '\r' || filebuf[q] == '\n')) q++;
                if (q + 6 <= st && memcmp(filebuf + q, "/Image", 6) == 0) {
                    is_image = 1;
                    break;
                }
            }
        }
        if (is_image) { pos = en + 9; continue; }
        const uint8_t *src = filebuf + data;
        int slen = len;
        if (flate) {
            unsigned long produced = 0;
            const uint8_t *z = filebuf + data;
            int zlen = len;
            /* PDF FlateDecode is a zlib stream (RFC 1950): skip its 2-byte
             * header when present, then feed the raw DEFLATE blocks. */
            if (zlen > 2 && (z[0] & 0x0F) == 8 &&
                ((((unsigned)z[0] << 8) | z[1]) % 31) == 0) {
                z += 2;
                zlen -= 2;
            }
            if (inflate_bytes(z, (unsigned long)zlen, decbuf,
                              sizeof decbuf, &produced) == INFLATE_OK && produced > 0) {
                src = decbuf;
                slen = (int)produced;
            } else {
                pos = en + 9;
                continue;
            }
        }
        extract_stream(src, slen);
        streams++;
        pos = en + 9;
    }
    build_lines();
    parse_ok = (streams > 0 && line_count > 0);
}

static void log_page(void)
{
    serial_write("pdf: page ");
    serial_write_dec((uint64_t)(page + 1));
    serial_write("/");
    serial_write_dec((uint64_t)page_count);
    serial_write("\n");
}

static int pdf_p_app(char *o, int cap, int n, const char *t)
{
    while (t && *t && n < cap - 1) o[n++] = *t++;
    o[n] = '\0';
    return n;
}

static int pdf_p_num(char *o, int cap, int n, int v)
{
    char tmp[16]; int t = 0;
    if (v == 0) tmp[t++] = '0';
    while (v > 0 && t < 14) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
    while (t > 0 && n < cap - 1) o[n++] = tmp[--t];
    o[n] = '\0';
    return n;
}

static void pdf_log_prev_page(void)
{
    serial_write("pdf: preview page ");
    serial_write_dec((uint64_t)(preview_page + 1));
    serial_write("/");
    serial_write_dec((uint64_t)preview_pages);
    serial_write("\n");
}

static void pdf_prev_open(void)
{
    preview_pages = (line_count + PDF_PREV_LINES - 1) / PDF_PREV_LINES;
    if (preview_pages < 1) preview_pages = 1;
    preview_page = 0;
    preview_mode = 1;
    serial_write("pdf: preview open pages=");
    serial_write_dec((uint64_t)preview_pages);
    serial_write("\n");
    pdf_log_prev_page();
}

static void pdf_prev_close(void)
{
    if (!preview_mode) return;
    preview_mode = 0;
    serial_write("pdf: preview close\n");
}

static void pdf_prev_step(int d)
{
    if (!preview_mode) return;
    int np = preview_page + d;
    if (np < 0) np = 0;
    if (np >= preview_pages) np = preview_pages - 1;
    if (np == preview_page) return;
    preview_page = np;
    pdf_log_prev_page();
}

static void pdf_prev_print(void)
{
    static char pb[PDF_TEXT_MAX + 4096];
    int n = 0;
    n = pdf_p_app(pb, (int)sizeof pb, n, "WindClone - Impression PDF\nDocument: ");
    n = pdf_p_app(pb, (int)sizeof pb, n, path_buf);
    for (int p = 0; p < preview_pages; p++) {
        n = pdf_p_app(pb, (int)sizeof pb, n, "\nPage ");
        n = pdf_p_num(pb, (int)sizeof pb, n, p + 1);
        n = pdf_p_app(pb, (int)sizeof pb, n, "/");
        n = pdf_p_num(pb, (int)sizeof pb, n, preview_pages);
        n = pdf_p_app(pb, (int)sizeof pb, n, "\n\n");
        int first = p * PDF_PREV_LINES;
        int last = first + PDF_PREV_LINES;
        if (last > line_count) last = line_count;
        for (int i = first; i < last; i++) {
            n = pdf_p_app(pb, (int)sizeof pb, n, lines[i]);
            if (n < (int)sizeof pb - 2) { pb[n++] = '\n'; pb[n] = '\0'; }
        }
        if (p + 1 < preview_pages && n < (int)sizeof pb - 4) {
            pb[n++] = '\f'; pb[n++] = '\n'; pb[n] = '\0';
        }
    }
    char path[160]; int bytes = 0;
    if (printpreview_emit("pdf", path_buf[0] ? path_buf : "document", pb, n,
                          path, (int)sizeof path, &bytes) == 0) {
        serial_write("pdf: print ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)bytes);
        serial_write("\n");
    } else {
        serial_write("pdf: print failed\n");
    }
}

void pdfwin_open(const char *path)
{
    active = 1;
    page = 0;
    zoom_idx = 1;              /* 100% */
    rot = 0;
    match_line = -1;
    search_edit = 0;
    search_buf[0] = '\0';
    search_len = 0;
    search_msg[0] = '\0';
    preview_mode = 0;
    preview_page = 0;
    preview_pages = 1;
    parse_ok = 0;
    line_count = 0;
    page_count = 1;
    page_start[0] = 0;
    page_start[1] = 0;
    scopy(path_buf, (int)sizeof path_buf, path && path[0] ? path : "/docs/demo.pdf");
    status[0] = '\0';
    int fd = vfs_open(path_buf);
    if (fd < 0) {
        scopy(status, (int)sizeof status, tr("pdf_open_failed"));
        serial_write("pdf: open failed ");
        serial_write(path_buf);
        serial_write("\n");
        return;
    }
    int n = 0;
    for (;;) {
        if (n >= (int)sizeof filebuf) break;
        int64_t r = vfs_read(fd, filebuf + n, (uint64_t)(sizeof filebuf - (size_t)n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close(fd);
    if (n < 8 || memcmp(filebuf, "%PDF", 4) != 0) {
        scopy(status, (int)sizeof status, tr("pdf_invalid"));
        serial_write("pdf: not a pdf ");
        serial_write(path_buf);
        serial_write("\n");
        return;
    }
    /* Zero the tail so find_bytes never reads stale bytes from a previous file. */
    for (int i = n; i < (int)sizeof filebuf; i++) filebuf[i] = 0;
    parse_pdf();
    if (!parse_ok) {
        scopy(status, (int)sizeof status, tr("pdf_no_text"));
        serial_write("pdf: no extractable text ");
        serial_write(path_buf);
        serial_write("\n");
        return;
    }
    serial_write("pdf: opened ");
    serial_write(path_buf);
    serial_write(" pages=");
    serial_write_dec((uint64_t)page_count);
    serial_write(" lines=");
    serial_write_dec((uint64_t)line_count);
    serial_write("\n");
    log_page();
}

int pdfwin_active(void) { return active; }
void pdfwin_close(void)
{
    if (!active) return;
    preview_mode = 0;
    active = 0;
    serial_write("pdf: closed\n");
}

static void next_page(void)
{
    if (page + 1 < page_count) { page++; log_page(); }
}
static void prev_page(void)
{
    if (page > 0) { page--; log_page(); }
}

static void zoom_step(int d)
{
    int z = zoom_idx + d;
    if (z < 0) z = 0;
    if (z > 4) z = 4;
    zoom_idx = z;
    serial_write("pdf: zoom ");
    serial_write_dec((uint64_t)pdf_zooms[zoom_idx]);
    serial_write("%\n");
}

static void rotate_step(void)
{
    rot = (rot + 90) % 360;
    serial_write("pdf: rotate ");
    serial_write_dec((uint64_t)rot);
    serial_write("\n");
}

static int ci_contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 0;
    int nl = (int)strlen(needle);
    for (int i = 0; hay[i]; i++) {
        int ok = 1;
        for (int j = 0; j < nl; j++) {
            char a = hay[i + j], b = needle[j];
            if (!a) { ok = 0; break; }
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) { ok = 0; break; }
        }
        if (ok) return 1;
    }
    return 0;
}

static void run_search(void)
{
    search_msg[0] = '\0';
    if (search_len == 0 || line_count <= 0) {
        serial_write("pdf: search empty\n");
        return;
    }
    int start = (page >= 0 && page < page_count) ? page_start[page] : 0;
    int found = -1;
    for (int k = 0; k < line_count; k++) {
        int i = (start + k) % line_count;
        if (ci_contains(lines[i], search_buf)) { found = i; break; }
    }
    serial_write("pdf: search \"");
    serial_write(search_buf);
    serial_write("\" ");
    if (found < 0) {
        serial_write("no result\n");
        scopy(search_msg, (int)sizeof search_msg, "Aucun resultat");
        match_line = -1;
        return;
    }
    int pg = page_count - 1;
    for (int p = 0; p < page_count; p++) {
        if (found >= page_start[p] && found < page_start[p + 1]) { pg = p; break; }
    }
    match_line = found;
    serial_write("found page ");
    serial_write_dec((uint64_t)(pg + 1));
    serial_write(" line ");
    serial_write_dec((uint64_t)(found + 1));
    serial_write("\n");
    scopy(search_msg, (int)sizeof search_msg, "Trouve page ");
    int n = (int)strlen(search_msg);
    char num[12]; int nl = 0; int v = pg + 1;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && n < (int)sizeof search_msg - 1) search_msg[n++] = num[--nl];
    search_msg[n] = '\0';
    if (pg != page) {
        page = pg;
        log_page();
    }
}

void pdfwin_key(int ch)
{
    if (!active) return;
    if (preview_mode) {
        if (ch == 27) pdf_prev_close();
        return;
    }
    if (search_edit) {
        if (ch == 27) { search_edit = 0; serial_write("pdf: search cancel\n"); return; }
        if (ch == '\n' || ch == '\r') {
            search_edit = 0;
            run_search();
            return;
        }
        if (ch == '\b' || ch == 127) {
            if (search_len > 0) { search_len--; search_buf[search_len] = '\0'; }
            return;
        }
        if (ch >= 32 && ch < 127 && search_len < 46) {
            search_buf[search_len++] = (char)ch;
            search_buf[search_len] = '\0';
        }
        return;
    }
    if (ch == 'q' || ch == 'Q' || ch == 27) { pdfwin_close(); return; }
    if (ch == 'n' || ch == 'N' || ch == ' ' || ch == 6) { next_page(); return; }
    if (ch == 'p' || ch == 'P' || ch == 2) { prev_page(); return; }
    if (ch == '+' || ch == '=') { zoom_step(1); return; }
    if (ch == '-' || ch == '_') { zoom_step(-1); return; }
    if (ch == 'r' || ch == 'R') { rotate_step(); return; }
    if (ch == '/' || ch == 'f' || ch == 'F' || ch == 6) {
        search_edit = 1;
        search_buf[0] = '\0';
        search_len = 0;
        serial_write("pdf: search edit\n");
        return;
    }
}

void pdfwin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)ww; (void)wh;
    if (preview_mode) {
        int rx = mx - wx, ry = my - wy;
        if (ry >= 8 && ry < 36) {
            if (rx >= 12 && rx < 142) { pdf_prev_step(-1); return; }
            if (rx >= 148 && rx < 278) { pdf_prev_step(1); return; }
            if (rx >= 294 && rx < 382) { pdf_prev_print(); return; }
            if (rx >= 390 && rx < 470) { pdf_prev_close(); return; }
        }
        return;
    }
    if (my >= wy + 8 && my < wy + 36) {
        if (mx >= wx + 12 && mx < wx + 104) { prev_page(); return; }
        if (mx >= wx + 108 && mx < wx + 200) { next_page(); return; }
        if (mx >= wx + 208 && mx < wx + 250) { zoom_step(-1); return; }
        if (mx >= wx + 254 && mx < wx + 296) { zoom_step(1); return; }
        if (mx >= wx + 302 && mx < wx + 386) { rotate_step(); return; }
        if (mx >= wx + 392 && mx < wx + 480) {
            search_edit = 1;
            search_buf[0] = '\0';
            search_len = 0;
            serial_write("pdf: search edit\n");
            return;
        }
        if (mx >= wx + 488 && mx < wx + 568) { pdf_prev_open(); return; }
    }
}

static void build_page_surface(void)
{
    gfx_set_target(page_surf, PDF_PW, PDF_PH);
    gfx_reset_clip();
    gfx_fill(0, 0, PDF_PW, PDF_PH, gfx_rgb(0xFF, 0xFF, 0xFF));
    int first = page_start[page];
    int last = page_start[page + 1];
    int yy = 8;
    for (int i = first; i < last && yy + 14 <= PDF_PH; i++, yy += 14) {
        if (i == match_line)
            gfx_fill(4, yy - 2, PDF_PW - 8, 14, gfx_rgb(0xFF, 0xE8, 0x7A));
        gfx_text_ui_ellipsis(6, yy, lines[i], PDF_PW - 12, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (page_count > 0) {
        char num[16]; int n = 0;
        int v = page + 1;
        char tmp[12]; int t = 0;
        if (v == 0) tmp[t++] = '0';
        while (v > 0) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
        while (t > 0) num[n++] = tmp[--t];
        num[n] = '\0';
        gfx_text_ui(PDF_PW - 20 - gfx_text_ui_width(num), PDF_PH - 14, num, gfx_rgb(0x88, 0x88, 0x88));
    }
    int rw = (rot & 1) ? PDF_PH : PDF_PW;
    for (int sy = 0; sy < PDF_PH; sy++) {
        for (int sx = 0; sx < PDF_PW; sx++) {
            uint32_t px = page_surf[sy * PDF_PW + sx];
            int dx, dy;
            if (rot == 0) { dx = sx; dy = sy; }
            else if (rot == 90) { dx = PDF_PH - 1 - sy; dy = sx; }
            else if (rot == 180) { dx = PDF_PW - 1 - sx; dy = PDF_PH - 1 - sy; }
            else { dx = sy; dy = PDF_PW - 1 - sx; }
            rot_surf[dy * rw + dx] = px;
        }
    }
    gfx_set_target(0, 0, 0);
}

static void pdf_draw_preview(int x, int y, int w, int h)
{
    gfx_fill(x, y, w, h, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    struct { int bx, bw; const char *label; } pb[] = {
        { 12, 130, "Page precedente" },
        { 148, 130, "Page suivante" },
        { 294, 88, "Imprimer" },
        { 390, 80, "Fermer" },
    };
    for (int i = 0; i < 4; i++) {
        gfx_fill(x + pb[i].bx, y + 8, pb[i].bw, 28, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + pb[i].bx, y + 8, pb[i].bw, 28, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(x + pb[i].bx + 8, y + 15, pb[i].label, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    char pg[48]; int pn = 0;
    pg[pn++] = 'P'; pg[pn++] = 'a'; pg[pn++] = 'g'; pg[pn++] = 'e'; pg[pn++] = ' ';
    int v = preview_page + 1;
    char num[12]; int nl = 0;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && pn < 40) pg[pn++] = num[--nl];
    pg[pn++] = ' '; pg[pn++] = '/'; pg[pn++] = ' ';
    v = preview_pages; nl = 0;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && pn < 46) pg[pn++] = num[--nl];
    pg[pn] = '\0';
    gfx_text_ui(x + 486, y + 15, pg, gfx_rgb(0x1A, 0x1A, 0x1A));

    int aw = w - 32, ah = h - 56 - 16;
    if (aw < 80) aw = 80;
    if (ah < 80) ah = 80;
    int pw = 440, phh = 560;
    int dw = aw, dh = ah;
    if (dw * phh > dh * pw) dw = dh * pw / phh;
    else dh = dw * phh / pw;
    if (dw < 40) dw = 40;
    if (dh < 40) dh = 40;
    int dx = x + (w - dw) / 2;
    int dy = y + 56 + (h - 56 - 16 - dh) / 2;
    gfx_fill(dx + 4, dy + 4, dw, dh, gfx_rgb(0xB8, 0xBC, 0xC4));
    gfx_fill(dx, dy, dw, dh, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(dx, dy, dw, dh, gfx_rgb(0x90, 0x94, 0x9C));
    gfx_text_ui_ellipsis(dx + 22, dy + 20, path_buf[0] ? path_buf : "document",
                         dw - 44, gfx_rgb(0x5C, 0x5C, 0x5C));
    gfx_fill(dx + 22, dy + 38, dw - 44, 1, gfx_rgb(0xD0, 0xD0, 0xD0));
    if (!parse_ok) {
        gfx_text_ui(dx + 22, dy + 52, status[0] ? status : tr("pdf_no_text"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
    } else {
        int lh = (dh - 92) / PDF_PREV_LINES;
        if (lh < 10) lh = 10;
        if (lh > 16) lh = 16;
        int first = preview_page * PDF_PREV_LINES;
        int last = first + PDF_PREV_LINES;
        if (last > line_count) last = line_count;
        int ly = dy + 50;
        for (int i = first; i < last && ly + 12 < dy + dh - 24; i++, ly += lh)
            gfx_text_ui_ellipsis(dx + 22, ly, lines[i], dw - 44, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    gfx_text_ui(dx + (dw - gfx_text_ui_width(pg)) / 2, dy + dh - 20, pg,
                gfx_rgb(0x5C, 0x5C, 0x5C));
}

void pdfwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (preview_mode) { pdf_draw_preview(x, y, w, h); return; }
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    struct { int bx, bw; const char *label; int primary; } btns[] = {
        { 12, 92, tr("pdf_prev"), 0 },
        { 108, 92, tr("pdf_next"), 1 },
        { 208, 42, "-", 0 },
        { 254, 42, "+", 0 },
        { 302, 84, "Pivoter", 0 },
        { 392, 88, "Rechercher", 0 },
        { 488, 80, "Apercu", 0 },
    };
    for (int i = 0; i < 7; i++) {
        gfx_fill(x + btns[i].bx, y + 8, btns[i].bw, 28,
                 btns[i].primary ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + btns[i].bx, y + 8, btns[i].bw, 28,
                  btns[i].primary ? gfx_rgb(0x00, 0x5A, 0xA0) : gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(x + btns[i].bx + 8, y + 15, btns[i].label,
                    btns[i].primary ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    char pgbuf[80]; int pi = 0;
    const char *pl = tr("pdf_page");
    for (int i = 0; pl[i] && pi < 20; i++) pgbuf[pi++] = pl[i];
    pgbuf[pi++] = ' ';
    char num[12]; int ni = 0; int v = page + 1;
    if (v == 0) num[ni++] = '0';
    while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 30) pgbuf[pi++] = num[--ni];
    pgbuf[pi++] = '/';
    ni = 0; v = page_count;
    if (v == 0) num[ni++] = '0';
    while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 40) pgbuf[pi++] = num[--ni];
    const char *zs = "  Zoom ";
    for (int i = 0; zs[i] && pi < 56; i++) pgbuf[pi++] = zs[i];
    ni = 0; v = pdf_zooms[zoom_idx];
    while (v > 0 && ni < 11) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 62) pgbuf[pi++] = num[--ni];
    pgbuf[pi++] = '%';
    const char *rs = "  Rot ";
    for (int i = 0; rs[i] && pi < 74; i++) pgbuf[pi++] = rs[i];
    ni = 0; v = rot;
    if (v == 0) num[ni++] = '0';
    while (v > 0 && ni < 11 && ni < 3) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 78) pgbuf[pi++] = num[--ni];
    pgbuf[pi] = '\0';
    int pgx = x + 574;
    int pgw = w - 586;
    if (pgw < 20) pgw = 20;
    gfx_text_ui_ellipsis(pgx, y + 10, pgbuf, pgw, gfx_rgb(0x1A, 0x1A, 0x1A));
    if (path_buf[0])
        gfx_text_ui_ellipsis(pgx, y + 26, path_buf, pgw, gfx_rgb(0x5C, 0x5C, 0x5C));

    int px = x + 12, py = y + 56, pw = w - 24, ph = h - 56 - 38;
    if (ph < 40) ph = 40;
    gfx_fill(px, py, pw, ph, gfx_rgb(0xEC, 0xEE, 0xF2));
    gfx_frame(px, py, pw, ph, gfx_rgb(0xC8, 0xCC, 0xD2));
    if (!parse_ok) {
        gfx_text_ui(px + 12, py + 12, status[0] ? status : tr("pdf_no_text"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
    } else {
        int clip[4];
        gfx_get_clip(&clip[0], &clip[1], &clip[2], &clip[3]);
        build_page_surface();
        gfx_set_clip(clip[0], clip[1], clip[2], clip[3]);
        int rw = (rot & 1) ? PDF_PH : PDF_PW;
        int rh = (rot & 1) ? PDF_PW : PDF_PH;
        int dw = rw * pdf_zooms[zoom_idx] / 100;
        int dh = rh * pdf_zooms[zoom_idx] / 100;
        if (dw > pw - 16 && dw > 0) { dh = dh * (pw - 16) / dw; dw = pw - 16; }
        if (dh > ph - 16 && dh > 0) { dw = dw * (ph - 16) / dh; dh = ph - 16; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int dx = px + (pw - dw) / 2;
        int dy = py + (ph - dh) / 2;
        gfx_fill(dx + 4, dy + 4, dw, dh, gfx_rgb(0xB8, 0xBC, 0xC4));
        gfx_blit_surface_scaled(rot_surf, rw, rh, dx, dy, dw, dh);
        gfx_frame(dx - 1, dy - 1, dw + 2, dh + 2, gfx_rgb(0x90, 0x94, 0x9C));
    }
    gfx_fill(x, y + h - 38, w, 38, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 38, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    if (search_edit) {
        char sb[80]; int sn = 0;
        const char *pre = "Recherche : ";
        for (int i = 0; pre[i]; i++) sb[sn++] = pre[i];
        for (int i = 0; search_buf[i] && sn < 74; i++) sb[sn++] = search_buf[i];
        sb[sn++] = '_'; sb[sn] = '\0';
        gfx_text_ui(x + 12, y + h - 26, sb, gfx_rgb(0x00, 0x40, 0x80));
    } else if (search_msg[0]) {
        gfx_text_ui(x + 12, y + h - 26, search_msg, gfx_rgb(0x00, 0x60, 0x20));
    } else {
        const char *hint = tr("pdf_hint");
        gfx_text_ui_ellipsis(x + 12, y + h - 28, hint, w - 24, gfx_rgb(0x44, 0x44, 0x44));
    }
}
