/* WindClone — /bin/mknod: create device nodes under /dev (0.1.840). */
#include "utools.h"

static int parse_u32(const char *s, unsigned long *out)
{
    if (s == 0 || s[0] == '\0') return -1;
    unsigned long v = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (unsigned long)(s[i] - '0');
        if (v > 0xFFFFUL) return -1;
    }
    *out = v;
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 3) {
        ut_err("usage: mknod NAME TYPE [MAJOR MINOR]\n");
        wc_exit(2);
    }
    const char *name = argv[1];
    const char *type = argv[2];
    long mode;
    if (wc_streq(type, "c") || wc_streq(type, "u"))
        mode = WC_S_IFCHR | 0666;
    else if (wc_streq(type, "b"))
        mode = WC_S_IFBLK | 0666;
    else if (wc_streq(type, "p"))
        mode = 0010000 | 0666;
    else {
        ut_err("mknod: invalid type (use b, c or p)\n");
        wc_exit(2);
    }
    unsigned long maj = 0, min = 0;
    if ((mode & 0170000) != 0010000) {
        if (argc < 5 || parse_u32(argv[3], &maj) != 0 ||
            parse_u32(argv[4], &min) != 0) {
            ut_err("mknod: MAJOR and MINOR must be numbers\n");
            wc_exit(2);
        }
    }
    long r = wc_mknod(name, mode, (long)maj, (long)min);
    if (r < 0) {
        ut_err2("mknod: cannot create ", name);
        wc_exit(1);
    }
    wc_exit(0);
}
