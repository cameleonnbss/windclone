/* WindClone — wguess: jeu de devinette en mode texte (paquet winget "game").
 *
 * Usage: wguess [--answer N] [--version]
 * Tapez des nombres, le jeu repond "plus grand" ou "plus petit".
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"

static char out[128];

static void out_line(const char *s)
{
    unsigned n = 0;
    while (*s && n < sizeof out - 2) out[n++] = *s++;
    out[n++] = '\n';
    wc_write(STDOUT_FILENO, out, n);
}

static void out_num_line(const char *a, int num, const char *b)
{
    unsigned n = 0;
    while (*a && n < sizeof out - 2) out[n++] = *a++;
    char t[16];
    int d = 0;
    if (num == 0) t[d++] = '0';
    while (num > 0) { t[d++] = (char)('0' + num % 10); num /= 10; }
    while (d > 0) out[n++] = t[--d];
    while (*b && n < sizeof out - 2) out[n++] = *b++;
    out[n++] = '\n';
    wc_write(STDOUT_FILENO, out, n);
}

static int read_number(int *value)
{
    char line[64];
    int n = 0;
    for (;;) {
        char c;
        long r = wc_read(STDIN_FILENO, &c, 1);
        if (r <= 0) { if (n == 0) return 0; break; }
        if (c == '\n') break;
        if (c >= '0' && c <= '9' && n < 9) line[n++] = c;
    }
    line[n] = '\0';
    if (n == 0) return 0;
    int v = 0;
    for (int i = 0; i < n; i++) v = v * 10 + (line[i] - '0');
    *value = v;
    return 1;
}

void _start(int argc, char **argv)
{
    int target = -1;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "--version")) {
            out_line("wguess 1.0.0 (Windle Devine)");
            wc_exit(0);
        }
        if (wc_streq(argv[i], "--answer") && i + 1 < argc) {
            int v = 0;
            if (ut_parse_uint(argv[i + 1], &v) && v >= 1 && v <= 100) target = v;
            i++;
        }
    }
    if (target < 0) {
        unsigned long seed = wc_ticks() ^ (unsigned long)wc_getpid() * 2654435761UL;
        target = (int)(seed % 100u) + 1;
    }
    out_line("Windle Devine: un nombre entre 1 et 100. Entrez votre proposition.");
    int tries = 0;
    int guess;
    while (read_number(&guess)) {
        tries++;
        if (guess < target) out_line("plus grand");
        else if (guess > target) out_line("plus petit");
        else {
            out_num_line("gagne en ", tries, " essais");
            wc_exit(0);
        }
    }
    out_num_line("abandon: la reponse etait ", target, "");
    wc_exit(0);
}
