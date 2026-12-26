/* WindClone - /bin/vertest: lazy PLT binding against a versioned library. */
#include "utools.h"
extern int ver_data;
extern int ver_add(int a, int b);
static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (ver_data != 11) { out("vertest: FAIL data\n"); wc_exit(1); }
    if (ver_add(2, 3) != 5) { out("vertest: FAIL lazy call\n"); wc_exit(2); }
    if (ver_add(7, 8) != 15) { out("vertest: FAIL second call\n"); wc_exit(3); }
    out("vertest: lazy ok\n");
    out("vertest: ALL OK\n");
    wc_exit(0);
}
