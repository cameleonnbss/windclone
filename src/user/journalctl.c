/* WindClone — /bin/journalctl: read the recorded syslog journals.
 *
 *   journalctl [-u SERVICE] [--since DATE] [-n N]
 *
 * Reads /var/log/syslog and its rotated copies (including .gz files, using the
 * same inflate engine as /bin/zcat), plus /var/log/messages for kernel lines.
 * -u filters by program tag (syslog/syslogd alias included), --since keeps
 * lines at or after an absolute date/time, -n prints only the last N matches.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "syslog_common.h"
#include "gzip_core.h"

#define JC_FILE_MAX 262144
#define JC_KEEP_MAX 128

static char jc_raw[JC_FILE_MAX];
static char jc_text[JC_FILE_MAX];
static char jc_kept[JC_KEEP_MAX][512];
static int jc_kept_count;
static int jc_kept_limit = -1;

static const char *jc_unit;
static int jc_since_set;
static unsigned long jc_since;

static void jc_usage(void)
{
    ut_err("usage: journalctl [-u SERVICE] [--since DATE] [-n N]\n");
}

static int jc_ends_gz(const char *p)
{
    unsigned long n = wc_strlen(p);
    return n > 3 && p[n - 3] == '.' && p[n - 2] == 'g' && p[n - 1] == 'z';
}

static int jc_tag_match(const char *tag)
{
    if (jc_unit == NULL || jc_unit[0] == '\0')
        return 1;
    if (wc_streq(tag, jc_unit))
        return 1;
    if ((wc_streq(jc_unit, "syslog") || wc_streq(jc_unit, "syslogd")) &&
        (wc_streq(tag, "syslog") || wc_streq(tag, "syslogd")))
        return 1;
    /* service names sometimes carry a suffix after '-' */
    unsigned long ul = wc_strlen(jc_unit);
    for (unsigned long k = 0; tag[k]; k++) {
        if (tag[k] == '.') {
            if (k == ul)
                return 1;
        }
    }
    for (unsigned long k = 0; jc_unit[k]; k++)
        if (tag[k] != jc_unit[k])
            return 0;
    return tag[ul] == '-' || tag[ul] == '_' || tag[ul] == '\0';
}

static void jc_emit_line(const char *line, int len)
{
    char tag[48];
    sl_line_tag(line, tag, (int)sizeof tag);
    if (!jc_tag_match(tag))
        return;
    if (jc_since_set) {
        unsigned long ts = 0;
        if (sl_parse_ts(line, &ts) != 0 || ts < jc_since)
            return;
    }
    if (jc_kept_limit < 0) {
        wc_write(STDOUT_FILENO, line, (unsigned long)len);
        wc_write(STDOUT_FILENO, "\n", 1);
        return;
    }
    if (jc_kept_limit == 0)
        return;
    if (jc_kept_count >= jc_kept_limit && jc_kept_limit > 0) {
        int drop = jc_kept_count - jc_kept_limit + 1;
        if (drop > jc_kept_count)
            drop = jc_kept_count;
        for (int i = drop; i < jc_kept_count; i++) {
            int k = 0;
            while (jc_kept[i][k] && k < 511) {
                jc_kept[i - drop][k] = jc_kept[i][k];
                k++;
            }
            jc_kept[i - drop][k] = '\0';
        }
        jc_kept_count -= drop;
    }
    if (jc_kept_count < JC_KEEP_MAX) {
        int copy = len < 511 ? len : 511;
        for (int i = 0; i < copy; i++)
            jc_kept[jc_kept_count][i] = line[i];
        jc_kept[jc_kept_count][copy] = '\0';
        jc_kept_count++;
    }
}

static void jc_process_buffer(const char *buf, long n)
{
    long i = 0;
    while (i < n) {
        long start = i;
        while (i < n && buf[i] != '\n')
            i++;
        long len = i - start;
        if (len > 0 && buf[start + len - 1] == '\r')
            len--;
        if (len > 0) {
            static char line[512];
            int copy = len < (long)sizeof line - 1 ? (int)len
                                                   : (int)sizeof line - 1;
            for (int k = 0; k < copy; k++)
                line[k] = buf[start + k];
            line[copy] = '\0';
            jc_emit_line(line, copy);
        }
        if (i < n && buf[i] == '\n')
            i++;
    }
}

static void jc_read_path(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0)
        return;
    if (jc_ends_gz(path)) {
        long total = 0;
        while (total < JC_FILE_MAX) {
            long r = wc_read(fd, jc_raw + total,
                             (unsigned long)(JC_FILE_MAX - total));
            if (r <= 0)
                break;
            total += r;
        }
        wc_close(fd);
        if (total <= 0)
            return;
        unsigned long outn = 0;
        if (gz_decompress_multi((const unsigned char *)jc_raw,
                                (unsigned long)total,
                                (unsigned char *)jc_text,
                                JC_FILE_MAX - 1, &outn) != GZ_OK)
            return;
        jc_process_buffer(jc_text, (long)outn);
        return;
    }
    long total = 0;
    while (total < JC_FILE_MAX) {
        long r = wc_read(fd, jc_text + total,
                         (unsigned long)(JC_FILE_MAX - total));
        if (r <= 0)
            break;
        total += r;
    }
    wc_close(fd);
    if (total > 0)
        jc_process_buffer(jc_text, total);
}

static void jc_try_rotated(const char *base, int idx)
{
    char p[UT_PATH_MAX];
    int n = 0;
    sl_app(p, &n, (int)sizeof p, base);
    sl_appc(p, &n, (int)sizeof p, '.');
    sl_appu(p, &n, (int)sizeof p, (unsigned long)idx);
    char gz[UT_PATH_MAX];
    int g = 0;
    sl_app(gz, &g, (int)sizeof gz, p);
    sl_app(gz, &g, (int)sizeof gz, ".gz");
    if (ut_exists(gz))
        jc_read_path(gz);
    else if (ut_exists(p))
        jc_read_path(p);
}

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "-u") || wc_streq(a, "--unit")) {
            if (i + 1 >= argc) {
                jc_usage();
                wc_exit(2);
            }
            jc_unit = argv[i + 1];
            i += 2;
        } else if (sl_starts(a, "--unit=")) {
            jc_unit = a + 7;
            i++;
        } else if (sl_starts(a, "-u") && a[2] != '\0') {
            jc_unit = a + 2;
            i++;
        } else if (wc_streq(a, "--since") || wc_streq(a, "-S")) {
            if (i + 1 >= argc) {
                jc_usage();
                wc_exit(2);
            }
            if (sl_parse_ts(argv[i + 1], &jc_since) != 0) {
                ut_err("journalctl: invalid --since date\n");
                wc_exit(2);
            }
            jc_since_set = 1;
            i += 2;
        } else if (sl_starts(a, "--since=")) {
            if (sl_parse_ts(a + 8, &jc_since) != 0) {
                ut_err("journalctl: invalid --since date\n");
                wc_exit(2);
            }
            jc_since_set = 1;
            i++;
        } else if (wc_streq(a, "-n") || wc_streq(a, "--lines")) {
            int v;
            if (i + 1 >= argc || ut_parse_uint(argv[i + 1], &v) != 0) {
                jc_usage();
                wc_exit(2);
            }
            jc_kept_limit = v;
            i += 2;
        } else if (sl_starts(a, "--lines=")) {
            int v;
            if (ut_parse_uint(a + 8, &v) != 0) {
                jc_usage();
                wc_exit(2);
            }
            jc_kept_limit = v;
            i++;
        } else if (sl_starts(a, "-n") && a[2] != '\0') {
            int v;
            if (ut_parse_uint(a + 2, &v) != 0) {
                jc_usage();
                wc_exit(2);
            }
            jc_kept_limit = v;
            i++;
        } else if (wc_streq(a, "--no-pager") || wc_streq(a, "-f")) {
            i++;
        } else if (a[0] == '-') {
            i++;
        } else {
            /* explicit journal file arguments are read in addition */
            jc_read_path(a);
            i++;
        }
    }
    jc_read_path("/var/log/messages");
    jc_try_rotated("/var/log/syslog", 2);
    jc_try_rotated("/var/log/syslog", 1);
    jc_read_path("/var/log/syslog");

    if (jc_kept_limit >= 0) {
        for (int k = 0; k < jc_kept_count; k++) {
            wc_write(STDOUT_FILENO, jc_kept[k],
                     wc_strlen(jc_kept[k]));
            wc_write(STDOUT_FILENO, "\n", 1);
        }
    }
    wc_exit(0);
}
