/* WindClone — /bin/sleep: pause for N seconds (integer, or N.Ms). */
#include "utools.h"

void _start(int argc, char **argv)
{
    if (argc < 2) {
        wc_puts("usage: sleep SECONDS\n");
        wc_exit(2);
    }
    long sec = 0;
    long ms = 0;
    const char *s = argv[1];
    int i = 0;
    int any = 0;
    for (; s[i] >= '0' && s[i] <= '9'; i++) {
        sec = sec * 10 + (s[i] - '0');
        if (sec > 86400) {
            ut_err2("sleep: invalid time interval '", argv[1]);
            wc_exit(1);
        }
        any = 1;
    }
    if (s[i] == '.') {
        i++;
        long scale = 100;
        while (s[i] >= '0' && s[i] <= '9' && scale > 0) {
            ms += (s[i] - '0') * scale;
            scale /= 10;
            any = 1;
            i++;
        }
        while (s[i] >= '0' && s[i] <= '9')
            i++;
    }
    if (!any || s[i] != '\0') {
        ut_err2("sleep: invalid time interval '", argv[1]);
        wc_exit(1);
    }
    wc_sleep((unsigned long)(sec * 1000 + ms));
    wc_exit(0);
}
