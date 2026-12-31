/* WindClone — /bin/md2html : convertit un fichier Markdown en HTML (C++).
 *
 * Outil hors navigateur ecrit en C++ freestanding : le coeur du convertisseur
 * vit dans src/user/cxx/md_core.hpp (sans allocation), ce programme lit le
 * fichier, appelle wcmd::convert() et ecrit le HTML sur la sortie standard.
 *
 * Usage: md2html <fichier.md>
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"
#include "cxx/runtime.hpp"
#include "cxx/md_core.hpp"

namespace {

char g_in[65536];
char g_out[131072];

unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

void err(const char *msg)
{
    wc_write(2, msg, slen(msg));
}

} // namespace

extern "C" void _start(int argc, char **argv)
{
    wcxx::init();
    if (argc < 2) {
        err("usage: md2html <fichier.md>\n");
        wc_exit(2);
    }
    long fd = wc_open(argv[1]);
    if (fd < 0) {
        err("md2html: impossible d'ouvrir le fichier\n");
        wc_exit(1);
    }
    unsigned n = 0;
    while (n < sizeof g_in) {
        long r = wc_read(fd, g_in + n, sizeof g_in - n);
        if (r <= 0) break;
        n += (unsigned)r;
    }
    wc_close(fd);
    int len = wcmd::convert(g_in, (int)n, g_out, (int)sizeof g_out);
    if (len < 0) {
        err("md2html: sortie trop grande\n");
        wc_exit(1);
    }
    unsigned off = 0;
    while (off < (unsigned)len) {
        long w = wc_write(1, g_out + off, (unsigned)len - off);
        if (w <= 0) break;
        off += (unsigned)w;
    }
    wc_exit(0);
}
