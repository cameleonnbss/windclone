/* WindClone - /bin/interptest: PT_INTERP (/lib/ld-wc.so), DT_NEEDED library
 * with DT_GNU_HASH and argument passing through the interpreter. */
#include "utools.h"
extern int gnu_data;
extern int gnu_add(int a, int b);
static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
void _start(int argc, char **argv)
{
    if (argc != 2 || !wc_streq(argv[1], "interp-arg")) {
        out("interptest: bad argv\n");
        wc_exit(2);
    }
    if (gnu_data != 7 || gnu_add(2, 3) != 5) {
        out("interptest: bad gnu symbol\n");
        wc_exit(3);
    }
    out("interptest: interp ok\n");
    out("interptest: ALL OK\n");
    wc_exit(0);
}
