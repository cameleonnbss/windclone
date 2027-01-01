/* WindClone — /bin/logger: send a message to syslogd through /dev/log.
 *
 *   logger [-s] [-t TAG] [-p FACILITY[.SEVERITY]] [MESSAGE...]
 *
 * The tag (-t) becomes the program name in the syslog line; without -p the
 * facility is inferred from the tag (daemon*, auth*, kern*, ...) and defaults
 * to user.notice.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "syslog_common.h"

#define LOGGER_MSG_MAX 700

static void usage(void)
{
    ut_err("usage: logger [-s] [-t TAG] [-p FAC[.SEV]] [MESSAGE...]\n");
}

static int sanitize_tag(const char *in, char *out, int cap)
{
    int n = 0;
    if (in == NULL || in[0] == '\0')
        in = "logger";
    while (*in && n < cap - 1) {
        char c = *in++;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == '[' || c == ']' || c == ':' || c == '<' || c == '>')
            c = '_';
        out[n++] = c;
    }
    out[n] = '\0';
    return n;
}

void _start(int argc, char **argv)
{
    const char *tag = "logger";
    const char *prio = NULL;
    int also_stderr = 0;
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) {
            i++;
            break;
        }
        if (wc_streq(a, "-s") || wc_streq(a, "--stderr")) {
            also_stderr = 1;
            i++;
            continue;
        }
        if (wc_streq(a, "-i") || wc_streq(a, "--id")) {
            i++;
            continue;
        }
        if (wc_streq(a, "-t") || wc_streq(a, "--tag")) {
            if (i + 1 >= argc) {
                usage();
                wc_exit(2);
            }
            tag = argv[i + 1];
            i += 2;
            continue;
        }
        if (sl_starts(a, "-t") && a[2] != '\0') {
            tag = a + 2;
            i++;
            continue;
        }
        if (sl_starts(a, "--tag=")) {
            tag = a + 6;
            i++;
            continue;
        }
        if (wc_streq(a, "-p") || wc_streq(a, "--priority")) {
            if (i + 1 >= argc) {
                usage();
                wc_exit(2);
            }
            prio = argv[i + 1];
            i += 2;
            continue;
        }
        if (sl_starts(a, "-p") && a[2] != '\0') {
            prio = a + 2;
            i++;
            continue;
        }
        if (sl_starts(a, "--priority=")) {
            prio = a + 11;
            i++;
            continue;
        }
        if (a[0] == '-' && a[1] != '\0') {
            /* accept unknown Linux logger flags without failing hard */
            i++;
            continue;
        }
        break;
    }

    char clean_tag[48];
    sanitize_tag(tag, clean_tag, (int)sizeof clean_tag);

    int fac = sl_tag_facility(clean_tag);
    int sev = SL_SEV_NOTICE;
    if (prio != NULL && prio[0] != '\0') {
        char fbuf[24], sbuf[24];
        int k = 0;
        const char *p = prio;
        while (*p && *p != '.' && k < (int)sizeof fbuf - 1)
            fbuf[k++] = *p++;
        fbuf[k] = '\0';
        int f = sl_fac_from_name(fbuf);
        if (f >= 0)
            fac = f;
        if (*p == '.') {
            p++;
            k = 0;
            while (*p && k < (int)sizeof sbuf - 1)
                sbuf[k++] = *p++;
            sbuf[k] = '\0';
            int s = sl_sev_from_name(sbuf);
            if (s >= 0)
                sev = s;
            else if (sbuf[0] == '*')
                sev = SL_SEV_INFO;
        } else {
            int s = sl_sev_from_name(fbuf);
            if (f < 0 && s >= 0) {
                sev = s;
                fac = sl_tag_facility(clean_tag);
            }
        }
    }

    static char msg[LOGGER_MSG_MAX + 1];
    int mn = 0;
    if (i < argc) {
        for (; i < argc; i++) {
            if (mn > 0 && mn < LOGGER_MSG_MAX)
                msg[mn++] = ' ';
            for (const char *s = argv[i]; *s && mn < LOGGER_MSG_MAX; s++)
                msg[mn++] = *s;
        }
    } else if (wc_stdin_piped()) {
        while (mn < LOGGER_MSG_MAX) {
            long r = wc_read(STDIN_FILENO, msg + mn,
                             (unsigned long)(LOGGER_MSG_MAX - mn));
            if (r <= 0)
                break;
            mn += (int)r;
        }
        while (mn > 0 && (msg[mn - 1] == '\n' || msg[mn - 1] == '\r'))
            mn--;
    }
    if (mn <= 0) {
        usage();
        wc_exit(1);
    }
    msg[mn] = '\0';

    static char wire[LOGGER_MSG_MAX + 96];
    int n = 0;
    int pri = fac * 8 + sev;
    sl_appc(wire, &n, (int)sizeof wire, '<');
    sl_appu(wire, &n, (int)sizeof wire, (unsigned long)pri);
    sl_appc(wire, &n, (int)sizeof wire, '>');
    sl_app(wire, &n, (int)sizeof wire, clean_tag);
    sl_appc(wire, &n, (int)sizeof wire, '[');
    sl_appu(wire, &n, (int)sizeof wire,
            (unsigned long)wc_getpid());
    sl_app(wire, &n, (int)sizeof wire, "]: ");
    sl_app(wire, &n, (int)sizeof wire, msg);
    sl_appc(wire, &n, (int)sizeof wire, '\n');

    long sock = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    if (sock < 0) {
        ut_err("logger: cannot create AF_UNIX socket\n");
        wc_exit(1);
    }
    long cr = wc_connect_path(sock, "/dev/log", 0);
    if (cr < 0) {
        if (cr == WC_ECONNREFUSED)
            ut_err("logger: cannot connect to /dev/log: connection refused (is syslogd running?)\n");
        else
            ut_err("logger: cannot connect to /dev/log\n");
        wc_sock_close(sock);
        wc_exit(1);
    }
    long sr = wc_send(sock, wire, n, 1000);
    if (sr != n) {
        if (sr == WC_EMSGSIZE)
            ut_err("logger: message too long for /dev/log\n");
        else if (sr == WC_ECONNREFUSED)
            ut_err("logger: cannot send to /dev/log: connection refused\n");
        else
            ut_err("logger: write error on /dev/log\n");
        wc_sock_close(sock);
        wc_exit(1);
    }
    wc_sock_close(sock);
    if (also_stderr) {
        ut_err(msg);
        ut_err("\n");
    }
    wc_exit(0);
}
