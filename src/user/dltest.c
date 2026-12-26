/* WindClone - /bin/dltest: loads /lib/libwc.so at runtime with dlopen. */
#include "utools.h"
static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    long h = wc_dlopen("/lib/libwc.so");
    if (h <= 0) { out("dltest: FAIL dlopen\n"); wc_exit(1); }
    long add = wc_dlsym(h, "libwc_add");
    if (add <= 0) { out("dltest: FAIL dlsym add\n"); wc_exit(2); }
    int (*fn)(int, int) = (int (*)(int, int))(unsigned long)add;
    if (fn(2, 3) != 5) { out("dltest: FAIL call add\n"); wc_exit(3); }
    long tg = wc_dlsym(h, "libwc_tls_get");
    long ts = wc_dlsym(h, "libwc_tls_set");
    if (tg <= 0 || ts <= 0) { out("dltest: FAIL dlsym tls\n"); wc_exit(4); }
    int (*tget)(void) = (int (*)(void))(unsigned long)tg;
    int (*tset)(int) = (int (*)(int))(unsigned long)ts;
    if (tget() != 3 || tset(8) != 8 || tget() != 8) {
        out("dltest: FAIL call tls\n"); wc_exit(5);
    }
    long d = wc_dlsym(h, "libwc_data");
    if (d <= 0 || *(int *)(unsigned long)d != 40) {
        out("dltest: FAIL dlsym data\n"); wc_exit(6);
    }
    out("dltest: dlopen ok\n");
    /* Refcount: a second dlopen returns the same handle, one close keeps it. */
    long h2 = wc_dlopen("/lib/libwc.so");
    if (h2 != h) { out("dltest: FAIL refcount\n"); wc_exit(7); }
    if (wc_dlclose(h2) != 0) { out("dltest: FAIL close2\n"); wc_exit(8); }
    if (wc_dlsym(h, "libwc_add") != add) { out("dltest: FAIL close2 dlsym\n"); wc_exit(9); }
    if (wc_dlclose(h) != 0) { out("dltest: FAIL close\n"); wc_exit(10); }
    if (wc_dlsym(h, "libwc_add") > 0) { out("dltest: FAIL stale handle\n"); wc_exit(11); }
    long h3 = wc_dlopen("/lib/libwc.so");
    if (h3 <= 0) { out("dltest: FAIL reopen\n"); wc_exit(12); }
    add = wc_dlsym(h3, "libwc_add");
    if (add <= 0 || ((int (*)(int,int))(unsigned long)add)(4, 5) != 9) {
        out("dltest: FAIL reopen call\n"); wc_exit(13);
    }
    wc_dlclose(h3);
    out("dltest: ALL OK\n");
    wc_exit(0);
}
