/* WindClone — wed: petite editeur de texte en mode ligne (paquet winget "editor").
 *
 * Usage: wed FICHIER
 * Commandes: l (liste), a TEXTE (ajoute), i N TEXTE (insere avant N),
 *            d N (supprime N), s (enregistre), q (quitte), h (aide).
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"

#define WED_MAX_LINES 64
#define WED_LINE_MAX  160
#define WED_FILE_MAX  (WED_MAX_LINES * WED_LINE_MAX)

static char lines[WED_MAX_LINES][WED_LINE_MAX];
static int nlines;
static char path[UT_PATH_MAX];
static char inbuf[512];
static int inlen, inpos;
static char out[256];

static void out_line(const char *s)
{
    unsigned n = 0;
    while (*s && n < sizeof out - 2) out[n++] = *s++;
    out[n++] = '\n';
    wc_write(STDOUT_FILENO, out, n);
}

static void out2(const char *a, const char *b)
{
    unsigned n = 0;
    while (*a && n < sizeof out - 2) out[n++] = *a++;
    while (*b && n < sizeof out - 2) out[n++] = *b++;
    out[n++] = '\n';
    wc_write(STDOUT_FILENO, out, n);
}

static int next_line(char *dst, int cap)
{
    int n = 0;
    for (;;) {
        if (inpos >= inlen) {
            long r = wc_read(STDIN_FILENO, inbuf, sizeof inbuf);
            if (r <= 0) break;
            inlen = (int)r;
            inpos = 0;
        }
        char c = inbuf[inpos++];
        if (c == '\n') break;
        if (c == '\r') continue;
        if (n + 1 < cap) dst[n++] = c;
    }
    dst[n] = '\0';
    return n;
}

static void load_file(void)
{
    char buf[WED_FILE_MAX];
    long n = ut_read_file(path, buf, (int)sizeof buf);
    if (n <= 0) return;
    int p = 0;
    while (p < (int)n && nlines < WED_MAX_LINES) {
        int l = 0;
        while (p < (int)n && buf[p] != '\n') {
            if (buf[p] != '\r' && l + 1 < WED_LINE_MAX)
                lines[nlines][l++] = buf[p];
            p++;
        }
        lines[nlines][l] = '\0';
        nlines++;
        if (p < (int)n && buf[p] == '\n') p++;
    }
}

static void save_file(void)
{
    char buf[WED_FILE_MAX];
    int p = 0;
    for (int i = 0; i < nlines; i++) {
        for (int k = 0; lines[i][k] && p + 1 < (int)sizeof buf; k++)
            buf[p++] = lines[i][k];
        if (p + 1 < (int)sizeof buf) buf[p++] = '\n';
    }
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) { out_line("wed: impossible d'ecrire le fichier"); return; }
    int off = 0;
    while (off < p) {
        long w = wc_write(fd, buf + off, (unsigned long)(p - off));
        if (w <= 0) break;
        off += (int)w;
    }
    wc_close(fd);
    wc_chmod(path, 0644);
    out2("wed: enregistre ", path);
}

void _start(int argc, char **argv)
{
    if (argc >= 2 && wc_streq(argv[1], "--version")) {
        out_line("wed 1.0.0 (Windle Editor)");
        wc_exit(0);
    }
    if (argc < 2) {
        out_line("Windle Editor (wed) 1.0.0");
        out_line("usage: wed FICHIER   puis: a TEXTE, l, i N TEXTE, d N, s, q");
        wc_exit(0);
    }
    int pn = 0;
    while (argv[1][pn] && pn < UT_PATH_MAX - 1) { path[pn] = argv[1][pn]; pn++; }
    path[pn] = '\0';
    load_file();
    out_line("wed: tapez l, a TEXTE, i N TEXTE, d N, s, q (h pour l'aide)");
    char cmd[256];
    for (;;) {
        out_line(": ");
        int n = next_line(cmd, sizeof cmd);
        if (n == 0 && inpos >= inlen) break;
        if (n == 0) continue;
        if (cmd[0] == 'q' && cmd[1] == '\0') break;
        if (cmd[0] == 'h' && cmd[1] == '\0') {
            out_line("l liste | a TEXTE ajoute | i N TEXTE insere | d N supprime | s enregistre | q quitte");
        } else if (cmd[0] == 'l' && cmd[1] == '\0') {
            char num[16];
            for (int i = 0; i < nlines; i++) {
                int v = i + 1, d = 0;
                char t[12];
                if (v == 0) t[d++] = '0';
                while (v > 0) { t[d++] = (char)('0' + v % 10); v /= 10; }
                int q = 0;
                while (d > 0) num[q++] = t[--d];
                num[q++] = ' '; num[q++] = ' '; num[q] = '\0';
                char row[192];
                int r = 0;
                while (num[r]) { row[r] = num[r]; r++; }
                for (int k = 0; lines[i][k] && r < (int)sizeof row - 1; k++)
                    row[r++] = lines[i][k];
                row[r] = '\0';
                out_line(row);
            }
        } else if (cmd[0] == 'a' && (cmd[1] == ' ' || cmd[1] == '\0')) {
            if (nlines >= WED_MAX_LINES) { out_line("wed: fichier plein"); continue; }
            int k = 0, src = 2;
            while (cmd[src] && k + 1 < WED_LINE_MAX) lines[nlines][k++] = cmd[src++];
            lines[nlines][k] = '\0';
            nlines++;
            out_line("wed: ligne ajoutee");
        } else if (cmd[0] == 'i' && cmd[1] == ' ') {
            int src = 2, num = 0, any = 0;
            while (cmd[src] >= '0' && cmd[src] <= '9') { num = num * 10 + (cmd[src] - '0'); src++; any = 1; }
            while (cmd[src] == ' ') src++;
            if (!any || num < 1 || num > nlines + 1 || nlines >= WED_MAX_LINES) {
                out_line("wed: numero invalide");
                continue;
            }
            for (int i = nlines; i >= num; i--)
                for (int k = 0; k < WED_LINE_MAX; k++) lines[i][k] = lines[i - 1][k];
            int k = 0;
            while (cmd[src] && k + 1 < WED_LINE_MAX) lines[num - 1][k++] = cmd[src++];
            lines[num - 1][k] = '\0';
            nlines++;
            out_line("wed: ligne inseree");
        } else if (cmd[0] == 'd' && cmd[1] == ' ') {
            int num = 0, src = 2, any = 0;
            while (cmd[src] >= '0' && cmd[src] <= '9') { num = num * 10 + (cmd[src] - '0'); src++; any = 1; }
            if (!any || num < 1 || num > nlines) { out_line("wed: numero invalide"); continue; }
            for (int i = num - 1; i + 1 < nlines; i++)
                for (int k = 0; k < WED_LINE_MAX; k++) lines[i][k] = lines[i + 1][k];
            nlines--;
            out_line("wed: ligne supprimee");
        } else if (cmd[0] == 's' && cmd[1] == '\0') {
            save_file();
        } else {
            out_line("wed: commande inconnue (h pour l'aide)");
        }
    }
    wc_exit(0);
}
