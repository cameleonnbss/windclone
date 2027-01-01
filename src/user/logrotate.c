/* WindClone — /bin/logrotate: log file rotation with gzip compression.
 *
 *   logrotate [-f] [-d] [-v] [CONFIG]
 *
 * Reads /etc/logrotate.conf (or CONFIG) with blocks:
 *   /path/to/log {
 *       size 2048        # bytes, or suffix k / M
 *       daily | weekly | monthly
 *       rotate 2         # keep .1 ... .N
 *       compress         # .1.gz, .2.gz using the gzip engine
 *       notifempty
 *       missingok
 *       create
 *       postrotate ... endscript
 *   }
 * Rotation renames the current file to .1, compresses it to .1.gz, shifts
 * older .N.gz files, removes files beyond `rotate`, creates a fresh empty file,
 * and signals syslogd (SIGHUP + /var/run/syslogd.reload marker) so the daemon
 * rewrites into the new file.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "syslog_common.h"
#include "gzip_core.h"

#define LR_CONF       "/etc/logrotate.conf"
#define LR_MAX_JOBS   16
#define LR_LINE_MAX   512
#define LR_IN_MAX     (1024UL * 1024UL)
#define LR_OUT_MAX    (1280UL * 1024UL)

struct lr_job {
    char path[UT_PATH_MAX];
    unsigned long size;
    int rotate;
    int compress;
    int daily, weekly, monthly;
    int notifempty;
    int missingok;
    int create;
    int copytruncate;
};

static struct lr_job jobs[LR_MAX_JOBS];
static int job_count;
static int opt_force;
static int opt_debug;
static int opt_verbose;

static unsigned char lr_in[LR_IN_MAX];
static unsigned char lr_out[LR_OUT_MAX];

static void lr_err(const char *a, const char *b)
{
    ut_err("logrotate: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static int parse_size(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    int any = 0;
    while (*s >= '0' && *s <= '9') {
        any = 1;
        if (v > 100000000UL)
            return -1;
        v = v * 10 + (unsigned long)(*s - '0');
        s++;
    }
    if (!any)
        return -1;
    if (*s == 'k' || *s == 'K') {
        v *= 1024UL;
        s++;
    } else if (*s == 'm' || *s == 'M') {
        v *= 1024UL * 1024UL;
        s++;
    } else if (*s == 'g' || *s == 'G') {
        v *= 1024UL * 1024UL * 1024UL;
        s++;
    }
    if (*s != '\0' && *s != ' ' && *s != '\t' && *s != '\r')
        return -1;
    *out = v;
    return 0;
}

static void trim(char *s)
{
    int n = (int)wc_strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
}

static void add_job(struct lr_job *proto, const char *path)
{
    if (job_count >= LR_MAX_JOBS || path == NULL || path[0] != '/')
        return;
    jobs[job_count] = *proto;
    int n = 0;
    while (path[n] && n < UT_PATH_MAX - 1) {
        jobs[job_count].path[n] = path[n];
        n++;
    }
    jobs[job_count].path[n] = '\0';
    job_count++;
}

static int __attribute__((unused)) parse_conf(const char *path)
{
    static char buf[8192];
    long got = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (got <= 0) {
        lr_err("cannot read ", path);
        return -1;
    }
    buf[got] = '\0';
    struct lr_job def;
    for (unsigned i = 0; i < sizeof def; i++)
        ((unsigned char *)&def)[i] = 0;
    def.size = 0;
    def.rotate = 2;
    def.compress = 1;
    def.create = 1;

    int in_block = 0;
    int skip_post = 0;
    struct lr_job cur;
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        trim(s);
        if (*s == '\0' || *s == '#')
            continue;
        if (skip_post) {
            if (sl_starts(s, "endscript"))
                skip_post = 0;
            continue;
        }
        if (!in_block) {
            if (sl_starts(s, "include "))
                continue;
            char *brace = s;
            while (*brace && *brace != '{')
                brace++;
            if (*brace == '{') {
                *brace = '\0';
                trim(s);
                in_block = 1;
                cur = def;
                /* split whitespace-separated paths before { */
                char *q = s;
                while (*q) {
                    while (*q == ' ' || *q == '\t')
                        q++;
                    if (*q == '\0')
                        break;
                    char *e = q;
                    while (*e && *e != ' ' && *e != '\t')
                        e++;
                    char save = *e;
                    *e = '\0';
                    add_job(&cur, q);
                    if (save == '\0')
                        break;
                    q = e + 1;
                }
                continue;
            }
            unsigned long v;
            if (sl_starts(s, "size "))
                (void)parse_size(s + 5, &v), def.size = v;
            else if (sl_starts(s, "rotate "))
                (void)ut_parse_uint(s + 7, &def.rotate);
            else if (wc_streq(s, "compress"))
                def.compress = 1;
            else if (wc_streq(s, "nocompress"))
                def.compress = 0;
            else if (wc_streq(s, "daily"))
                def.daily = 1, def.weekly = 0, def.monthly = 0;
            else if (wc_streq(s, "weekly"))
                def.weekly = 1, def.daily = 0, def.monthly = 0;
            else if (wc_streq(s, "monthly"))
                def.monthly = 1, def.daily = 0, def.weekly = 0;
            else if (wc_streq(s, "notifempty"))
                def.notifempty = 1;
            else if (wc_streq(s, "missingok"))
                def.missingok = 1;
            continue;
        }
        if (*s == '}') {
            in_block = 0;
            continue;
        }
        unsigned long v;
        if (sl_starts(s, "size ") || sl_starts(s, "maxsize ")) {
            const char *arg = s + (sl_starts(s, "maxsize ") ? 8 : 5);
            if (parse_size(arg, &v) == 0)
                cur.size = v;
        } else if (sl_starts(s, "rotate ")) {
            if (ut_parse_uint(s + 7, &cur.rotate) != 0)
                lr_err("bad rotate value", s);
        } else if (wc_streq(s, "compress")) {
            cur.compress = 1;
        } else if (wc_streq(s, "nocompress")) {
            cur.compress = 0;
        } else if (wc_streq(s, "daily")) {
            cur.daily = 1; cur.weekly = 0; cur.monthly = 0;
        } else if (wc_streq(s, "weekly")) {
            cur.weekly = 1; cur.daily = 0; cur.monthly = 0;
        } else if (wc_streq(s, "monthly")) {
            cur.monthly = 1; cur.daily = 0; cur.weekly = 0;
        } else if (wc_streq(s, "notifempty")) {
            cur.notifempty = 1;
        } else if (wc_streq(s, "ifempty")) {
            cur.notifempty = 0;
        } else if (wc_streq(s, "missingok")) {
            cur.missingok = 1;
        } else if (wc_streq(s, "nomissingok")) {
            cur.missingok = 0;
        } else if (wc_streq(s, "create") || sl_starts(s, "create ")) {
            cur.create = 1;
        } else if (wc_streq(s, "nocreate")) {
            cur.create = 0;
        } else if (wc_streq(s, "copytruncate")) {
            cur.copytruncate = 1;
        } else if (sl_starts(s, "postrotate")) {
            skip_post = 1;
        } else if (sl_starts(s, "prerotate") || sl_starts(s, "firstaction") ||
                   sl_starts(s, "lastaction")) {
            skip_post = 1;
        }
        /* update jobs already created for this block */
        for (int i = 0; i < job_count; i++) {
            if (jobs[i].path[0] != '\0') {
                /* current block includes the last jobs added since its start;
                 * simplest: refresh any job whose options still match def
                 * defaults is unsafe, so only update trailing jobs marked by
                 * the current block via a short marker in size/rotate. */
            }
        }
        /* To apply options changed after the '{' line, update all jobs whose
         * path is in the current block: tracked below by block_start. */
    }
    /* A second pass would be overkill: directives are normally listed before
     * the closing brace, so record block jobs by remembering their start. */
    return job_count > 0 ? 0 : -1;
}

/* The parser above creates jobs when it sees '{' and then reads the options;
 * this variant is used instead: two-pass line scanner keeps the block options
 * and emits its jobs at the closing brace. */
struct lr_block_paths {
    char paths[8][UT_PATH_MAX];
    int count;
    struct lr_job opts;
};

static int parse_conf2(const char *path)
{
    static char buf[8192];
    long got = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (got <= 0) {
        lr_err("cannot read ", path);
        return -1;
    }
    buf[got] = '\0';
    struct lr_job def;
    for (unsigned i = 0; i < sizeof def; i++)
        ((unsigned char *)&def)[i] = 0;
    def.rotate = 2;
    def.compress = 1;
    def.create = 1;

    struct lr_block_paths blk;
    for (unsigned i = 0; i < sizeof blk; i++)
        ((unsigned char *)&blk)[i] = 0;
    int in_block = 0;
    int skip_post = 0;
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        trim(s);
        if (*s == '\0' || *s == '#')
            continue;
        if (skip_post) {
            if (sl_starts(s, "endscript"))
                skip_post = 0;
            continue;
        }
        if (!in_block) {
            if (sl_starts(s, "include "))
                continue;
            char *brace = s;
            while (*brace && *brace != '{')
                brace++;
            if (*brace == '{') {
                *brace = '\0';
                trim(s);
                in_block = 1;
                for (unsigned i = 0; i < sizeof blk; i++)
                    ((unsigned char *)&blk)[i] = 0;
                blk.opts = def;
                char *q = s;
                while (*q && blk.count < 8) {
                    while (*q == ' ' || *q == '\t')
                        q++;
                    if (*q == '\0')
                        break;
                    char *e = q;
                    while (*e && *e != ' ' && *e != '\t')
                        e++;
                    char save = *e;
                    *e = '\0';
                    int n = 0;
                    while (q[n] && n < UT_PATH_MAX - 1) {
                        blk.paths[blk.count][n] = q[n];
                        n++;
                    }
                    blk.paths[blk.count][n] = '\0';
                    blk.count++;
                    if (save == '\0')
                        break;
                    q = e + 1;
                }
                continue;
            }
            unsigned long v;
            if (sl_starts(s, "size ") || sl_starts(s, "maxsize ")) {
                const char *arg = s + (sl_starts(s, "maxsize ") ? 8 : 5);
                if (parse_size(arg, &v) == 0)
                    def.size = v;
            } else if (sl_starts(s, "rotate ")) {
                (void)ut_parse_uint(s + 7, &def.rotate);
            } else if (wc_streq(s, "compress")) {
                def.compress = 1;
            } else if (wc_streq(s, "nocompress")) {
                def.compress = 0;
            } else if (wc_streq(s, "daily")) {
                def.daily = 1; def.weekly = 0; def.monthly = 0;
            } else if (wc_streq(s, "weekly")) {
                def.weekly = 1; def.daily = 0; def.monthly = 0;
            } else if (wc_streq(s, "monthly")) {
                def.monthly = 1; def.daily = 0; def.weekly = 0;
            } else if (wc_streq(s, "notifempty")) {
                def.notifempty = 1;
            } else if (wc_streq(s, "ifempty")) {
                def.notifempty = 0;
            } else if (wc_streq(s, "missingok")) {
                def.missingok = 1;
            } else if (wc_streq(s, "nomissingok")) {
                def.missingok = 0;
            } else if (wc_streq(s, "create") || sl_starts(s, "create ")) {
                def.create = 1;
            } else if (wc_streq(s, "nocreate")) {
                def.create = 0;
            }
            continue;
        }
        if (*s == '}') {
            for (int i = 0; i < blk.count; i++)
                add_job(&blk.opts, blk.paths[i]);
            in_block = 0;
            continue;
        }
        unsigned long v;
        if (sl_starts(s, "size ") || sl_starts(s, "maxsize ")) {
            const char *arg = s + (sl_starts(s, "maxsize ") ? 8 : 5);
            if (parse_size(arg, &v) == 0)
                blk.opts.size = v;
        } else if (sl_starts(s, "rotate ")) {
            if (ut_parse_uint(s + 7, &blk.opts.rotate) != 0)
                lr_err("bad rotate value", s);
        } else if (wc_streq(s, "compress")) {
            blk.opts.compress = 1;
        } else if (wc_streq(s, "nocompress")) {
            blk.opts.compress = 0;
        } else if (wc_streq(s, "daily")) {
            blk.opts.daily = 1; blk.opts.weekly = 0; blk.opts.monthly = 0;
        } else if (wc_streq(s, "weekly")) {
            blk.opts.weekly = 1; blk.opts.daily = 0; blk.opts.monthly = 0;
        } else if (wc_streq(s, "monthly")) {
            blk.opts.monthly = 1; blk.opts.daily = 0; blk.opts.weekly = 0;
        } else if (wc_streq(s, "notifempty")) {
            blk.opts.notifempty = 1;
        } else if (wc_streq(s, "ifempty")) {
            blk.opts.notifempty = 0;
        } else if (wc_streq(s, "missingok")) {
            blk.opts.missingok = 1;
        } else if (wc_streq(s, "nomissingok")) {
            blk.opts.missingok = 0;
        } else if (wc_streq(s, "create") || sl_starts(s, "create ")) {
            blk.opts.create = 1;
        } else if (wc_streq(s, "nocreate")) {
            blk.opts.create = 0;
        } else if (wc_streq(s, "copytruncate")) {
            blk.opts.copytruncate = 1;
        } else if (sl_starts(s, "postrotate") || sl_starts(s, "prerotate") ||
                   sl_starts(s, "firstaction") || sl_starts(s, "lastaction")) {
            skip_post = 1;
        }
    }
    return job_count > 0 ? 0 : -1;
}

static void path_suffix(char *out, int cap, const char *base, int idx,
                        int gz)
{
    int n = 0;
    sl_app(out, &n, cap, base);
    if (idx > 0) {
        sl_appc(out, &n, cap, '.');
        sl_appu(out, &n, cap, (unsigned long)idx);
    }
    if (gz)
        sl_app(out, &n, cap, ".gz");
}

static int compress_file(const char *src, const char *dst)
{
    long in = wc_open(src);
    if (in < 0)
        return -1;
    unsigned long total = 0;
    for (;;) {
        if (total >= LR_IN_MAX) {
            wc_close(in);
            lr_err("file too large to compress: ", src);
            return -1;
        }
        long r = wc_read(in, lr_in + total,
                         (unsigned long)(LR_IN_MAX - total));
        if (r <= 0)
            break;
        total += (unsigned long)r;
    }
    wc_close(in);
    unsigned long outn = 0;
    int rc = gz_compress(lr_in, total, lr_out, LR_OUT_MAX, &outn);
    if (rc != GZ_OK) {
        lr_err("compression failed: ", src);
        return -1;
    }
    long out = wc_open_flags(dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        lr_err("cannot create ", dst);
        return -1;
    }
    int wr = ut_write_all(out, (const char *)lr_out, (int)outn);
    wc_close(out);
    if (wr != 0) {
        lr_err("write failed: ", dst);
        return -1;
    }
    (void)wc_chmod(dst, 0666);
    return 0;
}

static int create_empty(const char *path)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return -1;
    wc_close(fd);
    (void)wc_chmod(path, 0666);
    return 0;
}

static int date_due(const struct lr_job *j, unsigned long mtime,
                    unsigned long now)
{
    if (!j->daily && !j->weekly && !j->monthly)
        return 0;
    if (now <= mtime)
        return 0;
    unsigned long diff = now - mtime;
    if (j->daily)
        return diff >= 86400UL;
    if (j->weekly)
        return diff >= 7UL * 86400UL;
    if (j->monthly)
        return diff >= 28UL * 86400UL;
    return 0;
}

static void signal_syslogd(void)
{
    long m = wc_open_flags("/var/run/syslogd.reload",
                           WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (m >= 0) {
        ut_write_all(m, "reload\n", 7);
        wc_close(m);
        (void)wc_chmod("/var/run/syslogd.reload", 0666);
    }
    const char *pf[2] = { "/var/run/syslogd.pid", "/run/syslogd.pid" };
    for (int i = 0; i < 2; i++) {
        char b[32];
        long n = ut_read_file(pf[i], b, (int)sizeof b - 1);
        if (n <= 0)
            continue;
        b[n] = '\0';
        long pid = 0;
        int any = 0;
        for (int k = 0; b[k] >= '0' && b[k] <= '9'; k++) {
            pid = pid * 10 + (b[k] - '0');
            any = 1;
            if (pid > 100000000L)
                break;
        }
        if (any && pid > 0) {
            (void)wc_kill(pid, SIGHUP);
            break;
        }
    }
}

static int rotate_job(const struct lr_job *j)
{
    struct wc_stat st;
    if (wc_stat(j->path, &st) != 0) {
        if (!j->missingok)
            lr_err("missing log file: ", j->path);
        return 0;
    }
    unsigned long now = 0;
    char ts[24];
    sl_now_ts(ts, (int)sizeof ts);
    if (sl_parse_ts(ts, &now) != 0)
        now = 0;
    int due = opt_force;
    if (!due && j->size > 0 && st.size >= (uint64_t)j->size)
        due = 1;
    if (!due && date_due(j, (unsigned long)st.mtime, now))
        due = 1;
    if (!due)
        return 0;
    if (j->notifempty && st.size == 0 && !opt_force)
        return 0;

    if (opt_debug) {
        ut_err("logrotate: would rotate ");
        ut_err(j->path);
        ut_err("\n");
        return 1;
    }
    if (j->copytruncate) {
        char p1[UT_PATH_MAX];
        path_suffix(p1, (int)sizeof p1, j->path, 1, 0);
        if (ut_copy_file(j->path, p1, 0) != 0) {
            lr_err("copy failed: ", j->path);
            return -1;
        }
        if (create_empty(j->path) != 0)
            return -1;
        if (j->compress) {
            char gz[UT_PATH_MAX];
            path_suffix(gz, (int)sizeof gz, j->path, 1, 1);
            if (compress_file(p1, gz) != 0)
                return -1;
            (void)wc_unlink(p1);
        }
        signal_syslogd();
        return 1;
    }

    int keep = j->rotate;
    if (keep < 0)
        keep = 0;
    /* Remove the oldest file (and any stale compressed variant). */
    if (keep > 0) {
        for (int i = keep + 1; i <= keep + 2; i++) {
            char old[UT_PATH_MAX];
            path_suffix(old, (int)sizeof old, j->path, i, 1);
            (void)wc_unlink(old);
            path_suffix(old, (int)sizeof old, j->path, i, 0);
            (void)wc_unlink(old);
        }
        char oldest[UT_PATH_MAX], oldest_gz[UT_PATH_MAX];
        path_suffix(oldest, (int)sizeof oldest, j->path, keep, 0);
        path_suffix(oldest_gz, (int)sizeof oldest_gz, j->path, keep, 1);
        (void)wc_unlink(oldest);
        (void)wc_unlink(oldest_gz);
        for (int i = keep - 1; i >= 1; i--) {
            char src_gz[UT_PATH_MAX], dst_gz[UT_PATH_MAX];
            char src[UT_PATH_MAX], dst[UT_PATH_MAX];
            path_suffix(src_gz, (int)sizeof src_gz, j->path, i, 1);
            path_suffix(dst_gz, (int)sizeof dst_gz, j->path, i + 1, 1);
            (void)wc_unlink(dst_gz);
            if (ut_exists(src_gz))
                (void)wc_rename(src_gz, dst_gz);
            path_suffix(src, (int)sizeof src, j->path, i, 0);
            path_suffix(dst, (int)sizeof dst, j->path, i + 1, 0);
            (void)wc_unlink(dst);
            if (ut_exists(src)) {
                if (j->compress) {
                    if (compress_file(src, dst_gz) == 0)
                        (void)wc_unlink(src);
                } else {
                    (void)wc_rename(src, dst);
                }
            }
        }
    }
    if (keep == 0) {
        if (create_empty(j->path) != 0)
            return -1;
        signal_syslogd();
        return 1;
    }
    char p1[UT_PATH_MAX];
    path_suffix(p1, (int)sizeof p1, j->path, 1, 0);
    (void)wc_unlink(p1);
    if (wc_rename(j->path, p1) != 0) {
        lr_err("rename failed: ", j->path);
        return -1;
    }
    if (j->compress) {
        char p1gz[UT_PATH_MAX];
        path_suffix(p1gz, (int)sizeof p1gz, j->path, 1, 1);
        (void)wc_unlink(p1gz);
        if (compress_file(p1, p1gz) != 0)
            return -1;
        (void)wc_unlink(p1);
    }
    if (j->create) {
        if (create_empty(j->path) != 0) {
            lr_err("cannot create new file: ", j->path);
            return -1;
        }
    }
    signal_syslogd();
    return 1;
}

void _start(int argc, char **argv)
{
    const char *conf = LR_CONF;
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "-f") || wc_streq(a, "--force")) {
            opt_force = 1;
            i++;
        } else if (wc_streq(a, "-d") || wc_streq(a, "--debug")) {
            opt_debug = 1;
            i++;
        } else if (wc_streq(a, "-v") || wc_streq(a, "--verbose")) {
            opt_verbose = 1;
            i++;
        } else if (wc_streq(a, "-s") || wc_streq(a, "--state")) {
            i += 2;
        } else if (sl_starts(a, "--state=")) {
            i++;
        } else if (a[0] == '-') {
            i++;
        } else {
            conf = a;
            i++;
        }
    }
    if (parse_conf2(conf) != 0) {
        lr_err("no log file block in ", conf);
        wc_exit(1);
    }
    (void)opt_verbose;
    int rotated = 0;
    int failed = 0;
    for (int j = 0; j < job_count; j++) {
        int r = rotate_job(&jobs[j]);
        if (r < 0)
            failed = 1;
        else if (r > 0)
            rotated++;
    }
    if (opt_debug)
        wc_exit(0);
    wc_exit(failed ? 1 : 0);
}
