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

static int active;
static char path_buf[128];
static char lines[PDF_LINES][PDF_LINE_LEN];
static int line_count;
static int page_start[PDF_PAGES + 1];
static int page_count;
static int page;
static char status[128];
static int parse_ok;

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
        /* Look back in the object dictionary for /FlateDecode. */
        int d0 = st - 240; if (d0 < 0) d0 = 0;
        int flate = 0;
        for (int k = d0; k + 11 <= st; k++) {
            if (memcmp(filebuf + k, "/FlateDecode", 12) == 0) { flate = 1; break; }
        }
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

void pdfwin_open(const char *path)
{
    active = 1;
    page = 0;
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

void pdfwin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) { pdfwin_close(); return; }
    if (ch == 'n' || ch == 'N' || ch == ' ' || ch == 6) { next_page(); return; }
    if (ch == 'p' || ch == 'P' || ch == 2) { prev_page(); return; }
}

void pdfwin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)ww; (void)wh;
    if (my >= wy + 8 && my < wy + 36) {
        if (mx >= wx + 12 && mx < wx + 124) { prev_page(); return; }
        if (mx >= wx + 132 && mx < wx + 244) { next_page(); return; }
    }
}

void pdfwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_fill(x + 12, y + 8, 112, 28, gfx_rgb(0xFA, 0xFA, 0xFA));
    gfx_frame(x + 12, y + 8, 112, 28, gfx_rgb(0x80, 0x80, 0x80));
    gfx_text_ui(x + 22, y + 15, tr("pdf_prev"), gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_fill(x + 132, y + 8, 112, 28, gfx_rgb(0x00, 0x78, 0xD4));
    gfx_frame(x + 132, y + 8, 112, 28, gfx_rgb(0x00, 0x5A, 0xA0));
    gfx_text_ui(x + 142, y + 15, tr("pdf_next"), gfx_rgb(0xFF, 0xFF, 0xFF));
    char pgbuf[48]; int pi = 0;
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
    pgbuf[pi] = '\0';
    gfx_text_ui(x + 260, y + 15, pgbuf, gfx_rgb(0x1A, 0x1A, 0x1A));
    if (path_buf[0])
        gfx_text_ui_ellipsis(x + 380, y + 15, path_buf, w - 392, gfx_rgb(0x5C, 0x5C, 0x5C));

    int px = x + 12, py = y + 56, pw = w - 24, ph = h - 56 - 38;
    if (ph < 40) ph = 40;
    gfx_fill(px, py, pw, ph, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(px, py, pw, ph, gfx_rgb(0xC8, 0xCC, 0xD2));
    if (!parse_ok) {
        gfx_text_ui(px + 12, py + 12, status[0] ? status : tr("pdf_no_text"),
                    gfx_rgb(0x5C, 0x5C, 0x5C));
    } else {
        int first = page_start[page];
        int last = page_start[page + 1];
        int rows = (ph - 12) / 14;
        if (rows < 1) rows = 1;
        int yy = py + 6;
        for (int i = first; i < last && i < first + rows; i++) {
            gfx_text_ui_ellipsis(px + 8, yy, lines[i], pw - 16, gfx_rgb(0x1A, 0x1A, 0x1A));
            yy += 14;
        }
    }
    gfx_fill(x, y + h - 38, w, 38, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 38, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    const char *hint = tr("pdf_hint");
    gfx_text_ui_ellipsis(x + 12, y + h - 28, hint, w - 24, gfx_rgb(0x44, 0x44, 0x44));
}
