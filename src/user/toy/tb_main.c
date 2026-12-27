/* WindClone — /bin/tb, the multi-call binary for the toybox-derived tools.
 *
 * Part of the toybox 0.8.12 port (0BSD, see docs/CREDITS.md and
 * vendor/toybox/LICENSE.txt).  The program picks its applet from argv[0], the
 * same way /bin/cu carries the extra coreutils.  Each applet lives in its own
 * C file and keeps the copyright and licence of the toybox source it was
 * adapted from.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "toy_compat.h"

const char *tb_cur_tool = "tb";
int tb_opta = 1, tb_optb = 1, tb_optc = 0;
char **tb_optargv;

int tb_xxd(int argc, char **argv);
int tb_readelf(int argc, char **argv);
int tb_patch(int argc, char **argv);
int tb_base64(int argc, char **argv, int base32);
static int tb_b64(int argc, char **argv) { return tb_base64(argc, argv, 0); }
static int tb_b32(int argc, char **argv) { return tb_base64(argc, argv, 1); }
int tb_rev(int argc, char **argv);
int tb_tac(int argc, char **argv);
int tb_nl(int argc, char **argv);
int tb_fold(int argc, char **argv);
int tb_fmt(int argc, char **argv);
int tb_strings(int argc, char **argv);
int tb_cmp(int argc, char **argv);
int tb_expand(int argc, char **argv);
int tb_factor(int argc, char **argv);
int tb_shuf(int argc, char **argv);
int tb_free(int argc, char **argv);
int tb_uptime(int argc, char **argv);
int tb_printenv(int argc, char **argv);
int tb_unlink(int argc, char **argv);
int tb_clear(int argc, char **argv);
int tb_usleep(int argc, char **argv);
int tb_hexdump(int argc, char **argv);
int tb_unexpand(int argc, char **argv);
int tb_uuencode(int argc, char **argv);
int tb_uudecode(int argc, char **argv);
int tb_dos2unix(int argc, char **argv);
int tb_cksum(int argc, char **argv);
int tb_truncate(int argc, char **argv);
int tb_tsort(int argc, char **argv);
int tb_pidof(int argc, char **argv);

static const struct {
    const char *name;
    int (*fn)(int, char **);
} tb_tools[] = {
    { "xxd", tb_xxd },
    { "readelf", tb_readelf },
    { "patch", tb_patch },
    { "base64", tb_b64 },
    { "base32", tb_b32 },
    { "rev", tb_rev },
    { "tac", tb_tac },
    { "nl", tb_nl },
    { "fold", tb_fold },
    { "fmt", tb_fmt },
    { "strings", tb_strings },
    { "cmp", tb_cmp },
    { "expand", tb_expand },
    { "factor", tb_factor },
    { "shuf", tb_shuf },
    { "free", tb_free },
    { "uptime", tb_uptime },
    { "printenv", tb_printenv },
    { "unlink", tb_unlink },
    { "clear", tb_clear },
    { "usleep", tb_usleep },
    { "hexdump", tb_hexdump },
    { "hd", tb_hexdump },
    { "unexpand", tb_unexpand },
    { "uuencode", tb_uuencode },
    { "uudecode", tb_uudecode },
    { "dos2unix", tb_dos2unix },
    { "unix2dos", tb_dos2unix },
    { "cksum", tb_cksum },
    { "crc32", tb_cksum },
    { "truncate", tb_truncate },
    { "tsort", tb_tsort },
    { "pidof", tb_pidof },
};

void _start(int argc, char **argv)
{
    const char *name = (argc > 0 && argv[0] != NULL) ? ut_base(argv[0]) : "";
    for (int i = 0; i < (int)(sizeof tb_tools / sizeof tb_tools[0]); i++) {
        if (tb_streq(name, tb_tools[i].name)) {
            tb_cur_tool = tb_tools[i].name;
            int rc = tb_tools[i].fn(argc, argv);
            wc_exit(rc);
        }
    }
    tb_cur_tool = "tb";
    tb_error("unknown applet");
    wc_exit(127);
}
