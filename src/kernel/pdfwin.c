/* WindClone — Visionneuse PDF: extraction et rendu basique de texte. */
#include <stdint.h>
#include <stddef.h>
#include "pdfwin.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"

#define PDF_TEXT_MAX 4096
#define PDF_LINES_MAX 64

static int active;
static char pdf_text[PDF_TEXT_MAX];
static int pdf_text_len;
static char pdf_lines[PDF_LINES_MAX][80];
static int pdf_line_count;
static int pdf_page;
static int pdf_total_pages;
static char pdf_path[128];
static char pdf_status[128];

static int read_file(const char *path, char *buf, int cap)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int total = 0;
    int64_t got;
    while (total < cap - 1) {
        got = vfs_pread((int)fd, (uint8_t *)buf + total, cap - 1 - total, total);
        if (got <= 0) break;
        total += (int)got;
    }
    buf[total] = '\0';
    vfs_close((int)fd);
    return total;
}

static void extract_text(const char *data, int len)
{
    pdf_text_len = 0;
    pdf_line_count = 0;
    int i = 0;
    int in_text = 0;
    int line_pos = 0;

    while (i < len && pdf_text_len < PDF_TEXT_MAX - 1) {
        if (data[i] == '(' && !in_text) {
            in_text = 1;
            i++;
            continue;
        }
        if (in_text) {
            if (data[i] == ')') {
                in_text = 0;
                if (line_pos > 0 && line_pos < 79) {
                    pdf_lines[pdf_line_count][line_pos] = '\0';
                    if (pdf_line_count < PDF_LINES_MAX - 1) pdf_line_count++;
                    line_pos = 0;
                }
                i++;
                continue;
            }
            if (data[i] == '\\') {
                i++;
                if (i < len) {
                    char c = data[i];
                    if (c == 'n') pdf_text[pdf_text_len++] = '\n';
                    else if (c == 'r') pdf_text[pdf_text_len++] = '\r';
                    else if (c == 't') pdf_text[pdf_text_len++] = '\t';
                    else pdf_text[pdf_text_len++] = c;
                    if (line_pos < 79) pdf_lines[pdf_line_count][line_pos++] = (c == 'n' ? ' ' : c);
                }
                i++;
                continue;
            }
            char c = data[i];
            if (c >= 32 && c < 127) {
                pdf_text[pdf_text_len++] = c;
                if (line_pos < 79) pdf_lines[pdf_line_count][line_pos++] = c;
            }
            i++;
            continue;
        }
        i++;
    }
    pdf_text[pdf_text_len] = '\0';
    if (line_pos > 0 && pdf_line_count < PDF_LINES_MAX) {
        pdf_lines[pdf_line_count][line_pos] = '\0';
        pdf_line_count++;
    }
    if (pdf_line_count == 0) {
        const char *msg = "Page PDF (pas de texte extractible)";
        int j = 0;
        while (msg[j] && j < 79) { pdf_lines[0][j] = msg[j]; j++; }
        pdf_lines[0][j] = '\0';
        pdf_line_count = 1;
    }
}

void pdfwin_open(const char *path)
{
    active = 1;
    pdf_page = 1;
    pdf_total_pages = 1;
    if (path) {
        int i = 0;
        while (path[i] && i < 127) { pdf_path[i] = path[i]; i++; }
        pdf_path[i] = '\0';
    } else {
        const char *default_path = "/docs/demo.pdf";
        int i = 0;
        while (default_path[i] && i < 127) { pdf_path[i] = default_path[i]; i++; }
        pdf_path[i] = '\0';
    }

    static char buf[8192];
    int n = read_file(pdf_path, buf, 8192);
    if (n > 0) {
        extract_text(buf, n);
        int pages = 0;
        for (int i = 0; i < n - 10; i++) {
            if (buf[i] == '/' && buf[i+1] == 'T' && buf[i+2] == 'y' && buf[i+3] == 'p' &&
                buf[i+4] == 'e' && buf[i+5] == ' ' && buf[i+6] == '/' && buf[i+7] == 'P' &&
                buf[i+8] == 'a' && buf[i+9] == 'g' && buf[i+10] == 'e') {
                pages++;
            }
        }
        if (pages > 0) pdf_total_pages = pages;
        else pdf_total_pages = 1;
    } else {
        const char *msg = "Impossible d'ouvrir le fichier PDF";
        int j = 0;
        while (msg[j] && j < 79) { pdf_lines[0][j] = msg[j]; j++; }
        pdf_lines[0][j] = '\0';
        pdf_line_count = 1;
    }

    pdf_status[0] = 'P'; pdf_status[1] = 'a'; pdf_status[2] = 'g'; pdf_status[3] = 'e';
    pdf_status[4] = ' '; pdf_status[5] = '1'; pdf_status[6] = '/'; pdf_status[7] = '1';
    pdf_status[8] = '\0';

    serial_write("wm: pdf opened "); serial_write(pdf_path); serial_write("\n");
}

int pdfwin_active(void) { return active; }

void pdfwin_close(void) { active = 0; }

void pdfwin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    gfx_fill(x, y, w, 36, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 35, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_fill(x + 12, y + 4, 80, 24, gfx_rgb(0xFA, 0xFA, 0xFA));
    gfx_frame(x + 12, y + 4, 80, 24, gfx_rgb(0x80, 0x80, 0x80));
    gfx_text_ui(x + 22, y + 10, "Precedent", gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_fill(x + 100, y + 4, 80, 24, gfx_rgb(0xFA, 0xFA, 0xFA));
    gfx_frame(x + 100, y + 4, 80, 24, gfx_rgb(0x80, 0x80, 0x80));
    gfx_text_ui(x + 115, y + 10, "Suivant", gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_text_ui(x + 200, y + 10, pdf_status, gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_text_ui_ellipsis(x + 320, y + 10, pdf_path, w - 340, gfx_rgb(0x5C, 0x5C, 0x5C));

    int content_y = y + 44;
    int content_h = h - 44;
    gfx_fill(x + 8, content_y, w - 16, content_h, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(x + 8, content_y, w - 16, content_h, gfx_rgb(0xC8, 0xCC, 0xD2));

    int ly = content_y + 12;
    for (int i = 0; i < pdf_line_count && ly < content_y + content_h - 16; i++) {
        gfx_text_ui(x + 16, ly, pdf_lines[i], gfx_rgb(0x1A, 0x1A, 0x1A));
        ly += 16;
    }
}

void pdfwin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)ww;
    (void)wh;
    if (!active) return;
    if (my >= wy + 4 && my < wy + 32) {
        if (mx >= wx + 12 && mx < wx + 92) {
            if (pdf_page > 1) {
                pdf_page--;
                int idx = 5;
                pdf_status[0]='P'; pdf_status[1]='a'; pdf_status[2]='g'; pdf_status[3]='e';
                pdf_status[4]=' ';
                int p = pdf_page;
                if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
                pdf_status[idx++] = '0' + (p%10);
                pdf_status[idx++] = '/';
                p = pdf_total_pages;
                if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
                pdf_status[idx++] = '0' + (p%10);
                pdf_status[idx] = '\0';
            }
            return;
        }
        if (mx >= wx + 100 && mx < wx + 180) {
            if (pdf_page < pdf_total_pages) {
                pdf_page++;
                int idx = 5;
                pdf_status[0]='P'; pdf_status[1]='a'; pdf_status[2]='g'; pdf_status[3]='e';
                pdf_status[4]=' ';
                int p = pdf_page;
                if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
                pdf_status[idx++] = '0' + (p%10);
                pdf_status[idx++] = '/';
                p = pdf_total_pages;
                if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
                pdf_status[idx++] = '0' + (p%10);
                pdf_status[idx] = '\0';
            }
            return;
        }
    }
}

void pdfwin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) {
        pdfwin_close();
        return;
    }
    if (ch == 'n' || ch == 'N' || ch == ' ') {
        if (pdf_page < pdf_total_pages) {
            pdf_page++;
            int idx = 5;
            pdf_status[0]='P'; pdf_status[1]='a'; pdf_status[2]='g'; pdf_status[3]='e';
            pdf_status[4]=' ';
            int p = pdf_page;
            if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
            pdf_status[idx++] = '0' + (p%10);
            pdf_status[idx++] = '/';
            p = pdf_total_pages;
            if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
            pdf_status[idx++] = '0' + (p%10);
            pdf_status[idx] = '\0';
        }
    }
    if (ch == 'p' || ch == 'P') {
        if (pdf_page > 1) {
            pdf_page--;
            int idx = 5;
            pdf_status[0]='P'; pdf_status[1]='a'; pdf_status[2]='g'; pdf_status[3]='e';
            pdf_status[4]=' ';
            int p = pdf_page;
            if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
            pdf_status[idx++] = '0' + (p%10);
            pdf_status[idx++] = '/';
            p = pdf_total_pages;
            if (p >= 10) { pdf_status[idx++] = '0' + (p/10); }
            pdf_status[idx++] = '0' + (p%10);
            pdf_status[idx] = '\0';
        }
    }
}
