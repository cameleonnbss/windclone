/* WindClone — wtool: outil d'empreinte et de comptage (paquet winget "tool").
 *
 * Usage: wtool [--version] FICHIER...
 * Affiche pour chaque fichier: sha256, taille, lignes, mots, nom.
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"
#include "wcpkg_core.h"

#define WTOOL_MAX (128 * 1024)
static char data[WTOOL_MAX];
static char out[512];

static void out_line(const char *s)
{
    char tmp[514];
    unsigned n = 0;
    while (*s && n < sizeof tmp - 2) tmp[n++] = *s++;
    tmp[n++] = '\n';
    wc_write(STDOUT_FILENO, tmp, n);
}

static void append_num(unsigned long v)
{
    char t[24];
    int d = 0;
    if (v == 0) t[d++] = '0';
    while (v > 0) { t[d++] = (char)('0' + v % 10); v /= 10; }
    unsigned n = 0;
    while (out[n] && n < sizeof out - 2) n++;
    while (d > 0 && n < sizeof out - 2) out[n++] = t[--d];
    out[n] = '\0';
}

static void append_str(const char *s)
{
    unsigned n = 0;
    while (out[n] && n < sizeof out - 2) n++;
    while (*s && n < sizeof out - 2) out[n++] = *s++;
    out[n] = '\0';
}

void _start(int argc, char **argv)
{
    if (argc >= 2 && wc_streq(argv[1], "--version")) {
        out_line("wtool 1.0.0 (Windle Tool)");
        wc_exit(0);
    }
    if (argc < 2) {
        out_line("Windle Tool (wtool) 1.0.0");
        out_line("usage: wtool FICHIER...   (sha256, taille, lignes, mots)");
        wc_exit(0);
    }
    int rc = 0;
    for (int a = 1; a < argc; a++) {
        long n = ut_read_file(argv[a], data, (int)sizeof data);
        if (n < 0) {
            out[0] = '\0';
            append_str("wtool: impossible de lire ");
            append_str(argv[a]);
            out_line(out);
            rc = 1;
            continue;
        }
        unsigned long lines = 0, words = 0, size = (unsigned long)n;
        int inword = 0;
        for (long i = 0; i < n; i++) {
            unsigned char c = (unsigned char)data[i];
            if (c == '\n') lines++;
            int ws = (c == ' ' || c == '\t' || c == '\n' || c == '\r');
            if (!ws && !inword) { words++; inword = 1; }
            else if (ws) inword = 0;
        }
        if (n > 0 && data[n - 1] != '\n') lines++;
        char hex[WCPKG_SHA_HEX];
        wcpkg_sha256_hex(data, (size_t)n, hex);
        out[0] = '\0';
        append_str(hex);
        append_str("  ");
        append_num(size);
        append_str("  ");
        append_num(lines);
        append_str("  ");
        append_num(words);
        append_str("  ");
        append_str(argv[a]);
        out_line(out);
    }
    wc_exit(rc);
}
