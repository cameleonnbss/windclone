/* WindClone — /bin/pkg: the fetched page, shown in a window.
 *
 * v0.1.29 proved the kernel could open a TCP connection, send an HTTP GET and
 * read a status line. v0.1.30 went one rung further: the response body is now
 * handed to the writable store as /net/fetched, so the page the machine pulled
 * off the network is a *file* — readable by any program through the same open()
 * the editor and the copier already use. This program is what makes that file
 * mean something to a person: it opens /net/fetched, paints its bytes into its
 * own window, and prints the digest the kernel computed on the way in.
 *
 * Why it reads rather than fetches. A package manager's two halves are pulling
 * bytes and showing them, and the pull is a kernel job driven from the idle loop
 * (a program cannot pump SLIRP: only the `hlt` pump gives the emulator CPU). So
 * the fetch happens at boot and lands in the store; /bin/pkg is the second half,
 * the reader, and it is exactly as ordinary as /bin/view. That split is honest —
 * nothing here pretends a ring-3 program opened the socket — and it is the shape
 * a real `wget`/browser pairing has anyway.
 *
 * Why a digest and not a screenshot. `pkg: rendered 43 bytes` proves a count,
 * and a count is satisfied by 43 wrong bytes. FNV-1a over what was read back,
 * printed here and recomputed by the headless test from the page it served, is
 * the one number that says the whole path — TCP to the store to the VFS to this
 * window — moved the *same* bytes. It is 32 bits and not cryptographic; no line
 * below claims otherwise.
 *
 * The words on screen are French, like every other window in this OS. The lines
 * it logs are English, because they are the lines CI greps.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"
#include "wcpkg_user.h"
#include "wcpkg_db.h"

#define PKG_MAX        2048         /* the whole fetched page, in RAM        */
#define PKG_ROWS         12         /* body rows the window holds            */
#define PKG_LINE         56         /* cells a row is capped to, no wrapping */

#define PKG_EXIT_OK      0
#define PKG_EXIT_NOFILE  2   /* /net/fetched is not there (nothing was fetched) */
#define PKG_EXIT_READ    3   /* the store refused a read of a file it lists     */

static const char PKG_PATH[] = "/net/fetched";

static char page[PKG_MAX];
static unsigned plen;               /* bytes of page body */
static char line[64];
static char frame[3072];
static unsigned fn;
static unsigned row_cells;

/* --- log lines --------------------------------------------------------
 * One line, one write(): a tick cannot tear a line a test greps. See wcstr.h. */
static void say_len(unsigned n)
{
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void say_pid(unsigned n)
{
    n = wc_app_str(line, n, " pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    say_len(n);
}

/* --- the frame --------------------------------------------------------
 * A form feed turns the surface into a screen rather than another scrollback
 * line, exactly as it does for /bin/view (see shell.c surf_write). The rows are
 * counted, not free: an overlong page row is clipped to PKG_LINE cells so it
 * cannot wrap into the status row, and the frame is written in one syscall so a
 * window changes in a single step. */
static void f_addc(char c)
{
    if (row_cells >= PKG_LINE || fn + 1 >= (unsigned)sizeof frame)
        return;
    frame[fn++] = c;
    row_cells++;
}

static void f_add(const char *s)
{
    while (*s)
        f_addc(*s++);
}

static void f_addn(unsigned long v)
{
    char d[24];
    unsigned n = 0;

    if (v == 0)
        d[n++] = '0';
    while (v > 0 && n < sizeof d) {
        d[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0)
        f_addc(d[--n]);
}

static void f_addhex(unsigned long v)
{
    static const char digits[] = "0123456789abcdef";
    for (int i = 7; i >= 0; i--)
        f_addc(digits[(v >> (i * 4)) & 0xF]);
}

static void f_begin(void) { row_cells = 0; }

static void f_end(void)
{
    if (fn + 1 < (unsigned)sizeof frame)
        frame[fn++] = '\n';
}

/* A byte of the page as a glyph. The font has no picture for control bytes, so
 * tab and everything outside printable ASCII becomes the blank it would be. The
 * file's bytes are never touched; this is only what a human can read. */
static char show_byte(char c)
{
    if (c == '\t')
        return ' ';
    if (c >= 32 && c < 127)
        return c;
    return ' ';
}

static void draw(unsigned long digest)
{
    unsigned i = 0, painted;

    fn = 0;
    f_begin();
    f_addc('\f');                    /* a screen, not a line */
    f_end();

    f_begin();
    f_add("PAGE WEB - ");
    f_add(PKG_PATH);
    f_end();

    f_begin();
    f_end();

    /* Paint up to PKG_ROWS body rows, splitting the page on newlines. A single
     * line of HTML lands on one row and the rest of the window stays blank, so
     * the frame is kept exactly its height and the status row never moves. */
    painted = 0;
    while (painted < PKG_ROWS && i < plen) {
        f_begin();
        while (i < plen && page[i] != '\n' && row_cells < PKG_LINE) {
            f_addc(show_byte(page[i]));
            i++;
        }
        /* Consume the rest of an overlong row so the next row is the next line
         * of the page, not the middle of this one. */
        while (i < plen && page[i] != '\n')
            i++;
        if (i < plen && page[i] == '\n')
            i++;
        f_end();
        painted++;
    }
    while (painted < PKG_ROWS) {
        f_begin();
        f_end();
        painted++;
    }

    f_begin();
    f_add("RECUPERE  ");
    f_addn(plen);
    f_add(" OCTETS  FNVS 0x");
    f_addhex(digest);
    f_end();

    f_begin();
    f_add("PAGE INSTALLEE DEPUIS HTTP - VIEWER: pkg");
    f_end();

    wc_write(STDOUT_FILENO, frame, fn);
}

#define PKG_DB        "/var/lib/pkg/installed.db"
#define PKG_REPO_DIR  "/var/lib/pkg/repo"
#define PKG_BUF_MAX   (WCPKG_FILE_MAX + 8192)

static char pkg_fbuf[PKG_BUF_MAX];
static char pkg_sbuf[WCPKG_FILE_MAX];

static void pkg_say(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void pkg_print_db(int mark)
{
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    for (int i = 0; i < db.count; i++) {
        pkg_say(db.rec[i].name);
        pkg_say(" ");
        pkg_say(db.rec[i].version);
        if (mark)
            pkg_say(" [installed]");
        pkg_say("\n");
    }
}

static void pkg_say_num(unsigned long v)
{
    char d[24];
    int n = 0;
    if (v == 0) d[n++] = '0';
    while (v > 0 && n < (int)sizeof d) { d[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) {
        char c = d[--n];
        wc_write(STDOUT_FILENO, &c, 1);
    }
}

/* --- local offline repository index (/var/lib/pkg/repo/index) ---------- */
static struct wcpkg_index pkg_repo_idx;
static int pkg_repo_idx_state = -1;   /* -1 unread, 0 bad, 1 valid */
static int pkg_use_index_deps = 0;    /* resolve deps from the v1 index   */

static long pkg_read_text(const char *path, char *buf, long cap)
{
    long fd = wc_open(path);
    long n = 0;
    if (fd < 0)
        return -1;
    while (n < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - n));
        if (r <= 0) break;
        n += r;
    }
    if (fd > 2) wc_close(fd);
    buf[n] = '\0';
    return n;
}

static int pkg_repo_index_load(void)
{
    if (pkg_repo_idx_state >= 0)
        return pkg_repo_idx_state;
    static char ibuf[4096];
    long n = pkg_read_text(PKG_REPO_DIR "/index", ibuf, (long)sizeof ibuf - 1);
    char why[96];
    if (n <= 0 ||
        wcpkg_index_parse(ibuf, (size_t)n, &pkg_repo_idx, why, sizeof why) != 0) {
        pkg_repo_idx.count = 0;
        pkg_repo_idx_state = 0;
        return 0;
    }
    pkg_repo_idx_state = 1;
    return 1;
}

static const struct wcpkg_index_entry *pkg_repo_find(const char *name)
{
    if (!pkg_repo_index_load())
        return NULL;
    for (int i = 0; i < pkg_repo_idx.count; i++)
        if (wc_streq(pkg_repo_idx.pkg[i].name, name))
            return &pkg_repo_idx.pkg[i];
    return NULL;
}

static int pkg_repo_entry_path(const struct wcpkg_index_entry *e, char *out, int cap)
{
    return ut_join(out, cap, PKG_REPO_DIR, e->filename);
}

/* Verify an archive read from the repository against the index entry that
 * names its file. Returns 1 when there is no matching entry (archive added
 * directly with `pkg add`); 0/1 result otherwise. */
static int pkg_verify_indexed(const char *path, const char *data, long n,
                              char *why, int whycap)
{
    const char *base = ut_base(path);
    if (!pkg_repo_index_load())
        return 1;
    for (int i = 0; i < pkg_repo_idx.count; i++) {
        const struct wcpkg_index_entry *e = &pkg_repo_idx.pkg[i];
        if (!wc_streq(e->filename, base))
            continue;
        if ((unsigned long)n != e->size) {
            if (why && whycap > 0) {
                int o = 0;
                const char *a = "size mismatch for ";
                while (*a && o + 1 < whycap) why[o++] = *a++;
                const char *b = e->name;
                while (*b && o + 1 < whycap) why[o++] = *b++;
                why[o] = '\0';
            }
            return 0;
        }
        char hex[WCPKG_SHA_HEX];
        wcpkg_sha256_hex(data, (size_t)n, hex);
        if (!wc_streq(hex, e->sha256)) {
            if (why && whycap > 0) {
                int o = 0;
                const char *a = "sha256 mismatch for ";
                while (*a && o + 1 < whycap) why[o++] = *a++;
                const char *b = e->name;
                while (*b && o + 1 < whycap) why[o++] = *b++;
                why[o] = '\0';
            }
            return 0;
        }
        return 1;
    }
    return 1;
}

static void pkg_print_index_line(const struct wcpkg_index_entry *e)
{
    pkg_say(e->name);
    pkg_say(" ");
    pkg_say(e->version);
    if (e->description[0]) {
        pkg_say(" ");
        pkg_say(e->description);
    }
    pkg_say("\n");
}

static void pkg_print_index(void)
{
    if (!pkg_repo_index_load())
        return;
    for (int i = 0; i < pkg_repo_idx.count; i++)
        pkg_print_index_line(&pkg_repo_idx.pkg[i]);
}

static int pkg_text_contains(const char *hay, long hlen, const char *needle)
{
    long nl = (long)wc_strlen(needle);
    if (nl == 0) return 1;
    for (long q = 0; q + nl <= hlen; q++) {
        long k = 0;
        while (k < nl && hay[q + k] == needle[k]) k++;
        if (k == nl) return 1;
    }
    return 0;
}

static int pkg_dep_path(const char *from, const char *dep, char *out, int cap)
{
    if (pkg_use_index_deps) {
        const struct wcpkg_index_entry *e = pkg_repo_find(dep);
        if (e != NULL) {
            pkg_repo_entry_path(e, out, cap);
            if (ut_exists(out))
                return 1;
        }
    }
    char dir[160];
    int d = 0;
    for (int i = 0; from[i]; i++) {
        if (i + 1 < cap - 1) dir[i] = from[i];
        d = i + 1;
    }
    dir[d < (int)sizeof dir ? d : (int)sizeof dir - 1] = '\0';
    int last = -1;
    for (int i = 0; dir[i]; i++)
        if (dir[i] == '/')
            last = i;
    if (last >= 0)
        dir[last] = '\0';
    else {
        dir[0] = '.';
        dir[1] = '\0';
    }
    int o = 0;
    for (int i = 0; dir[i] && o < cap - 1; i++) out[o++] = dir[i];
    if (o < cap - 1) out[o++] = '/';
    for (int i = 0; dep[i] && o < cap - 1; i++) out[o++] = dep[i];
    const char *ext = ".wcpkg";
    for (int i = 0; ext[i] && o < cap - 1; i++) out[o++] = ext[i];
    out[o] = '\0';
    if (ut_exists(out))
        return 1;
    o = 0;
    for (int i = 0; PKG_REPO_DIR[i] && o < cap - 1; i++) out[o++] = PKG_REPO_DIR[i];
    if (o < cap - 1) out[o++] = '/';
    for (int i = 0; dep[i] && o < cap - 1; i++) out[o++] = dep[i];
    for (int i = 0; ext[i] && o < cap - 1; i++) out[o++] = ext[i];
    out[o] = '\0';
    return ut_exists(out) ? 1 : 0;
}

#define PKG_BAK_MAX WCPKG_FILES_MAX
struct pkg_backup {
    int n;
    char tmp[PKG_BAK_MAX][72];
    char full[PKG_BAK_MAX][WCPKG_PATH_MAX + 4];
    unsigned mode[PKG_BAK_MAX];
};

static void pkg_bak_cleanup(struct pkg_backup *b)
{
    for (int i = 0; i < b->n; i++)
        wc_unlink(b->tmp[i]);
    b->n = 0;
}

/* Save the old files of a package to /tmp before replacing them, so a failed
 * install or upgrade can put them back (rollback). */
static void pkg_bak_save(struct wcpkg_db *db, int old, struct pkg_backup *b)
{
    b->n = 0;
    if (old < 0)
        return;
    for (int f = 0; f < db->rec[old].nfiles && b->n < PKG_BAK_MAX; f++) {
        char full[WCPKG_PATH_MAX + 4];
        if (wcpkg_full_path(db->rec[old].files[f], full, sizeof full) != 0)
            continue;
        long n = ut_read_file(full, pkg_sbuf, (int)sizeof pkg_sbuf);
        if (n < 0)
            continue;
        struct wc_stat st;
        unsigned mode = wc_stat(full, &st) == 0 ? (st.mode & 07777u) : 0644u;
        char tmp[72];
        int o = 0;
        const char *pre = "/tmp/.pkgbak_";
        while (pre[o] != '\0' && o < 60) { tmp[o] = pre[o]; o++; }
        long pid = wc_getpid();
        char num[16]; int nn = 0;
        if (pid == 0) num[nn++] = '0';
        while (pid > 0 && nn < 15) { num[nn++] = (char)('0' + pid % 10); pid /= 10; }
        while (nn > 0 && o < 70) tmp[o++] = num[--nn];
        if (o < 70) tmp[o++] = '_';
        char fn[8]; int fnn = 0;
        int v = f;
        if (v == 0) fn[fnn++] = '0';
        while (v > 0 && fnn < 7) { fn[fnn++] = (char)('0' + v % 10); v /= 10; }
        while (fnn > 0 && o < 71) tmp[o++] = fn[--fnn];
        tmp[o] = '\0';
        long fd = wc_open_flags(tmp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            continue;
        long off = 0;
        int bad = 0;
        while (off < n) {
            long w = wc_write(fd, pkg_sbuf + off, (unsigned long)(n - off));
            if (w <= 0) { bad = 1; break; }
            off += w;
        }
        wc_close(fd);
        if (bad) { wc_unlink(tmp); continue; }
        (void)wc_chmod(tmp, 0600);
        int k = b->n++;
        for (int q = 0; tmp[q] != '\0' && q < 71; q++) b->tmp[k][q] = tmp[q];
        int tq = 0; while (tmp[tq] != '\0' && tq < 71) tq++; b->tmp[k][tq] = '\0';
        int q = 0; for (; full[q] != '\0' && q < WCPKG_PATH_MAX + 3; q++) b->full[k][q] = full[q];
        b->full[k][q] = '\0';
        b->mode[k] = mode;
    }
}

static int pkg_bak_restore(struct pkg_backup *b)
{
    int ok = 1;
    for (int i = 0; i < b->n; i++) {
        long n = ut_read_file(b->tmp[i], pkg_sbuf, (int)sizeof pkg_sbuf);
        if (n < 0) { ok = 0; continue; }
        long fd = wc_open_flags(b->full[i], WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0) { ok = 0; continue; }
        long off = 0;
        while (off < n) {
            long w = wc_write(fd, pkg_sbuf + off, (unsigned long)(n - off));
            if (w <= 0) { ok = 0; break; }
            off += w;
        }
        wc_close(fd);
        (void)wc_chmod(b->full[i], (long)b->mode[i]);
    }
    return ok;
}

static int pkg_install_one(const char *path, struct wcpkg_db *db, int depth,
                           char stack[][WCPKG_NAME_MAX], int nstack)
{
    if (depth > 8) {
        ut_err2("pkg: dependency too deep: ", path);
        return 1;
    }
    long n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
    if (n < 0) {
        ut_err2("pkg: cannot open ", path);
        return 1;
    }
    if (n >= PKG_BUF_MAX - 1) {
        ut_err2("pkg: package too large: ", path);
        return 1;
    }
    pkg_fbuf[n] = '\0';
    char why[160];
    if (!pkg_verify_indexed(path, pkg_fbuf, n, why, (int)sizeof why)) {
        ut_err2("pkg: archive rejected: ", why);
        return 1;
    }
    struct wcpkg_pkg pkg;
    if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    for (int k = 0; k < nstack; k++) {
        if (wc_streq(stack[k], pkg.name)) {
            ut_err2("pkg: dependency cycle at ", pkg.name);
            return 1;
        }
    }
    int old = wcpkg_db_find(db, pkg.name);
    if (old >= 0 && wc_streq(db->rec[old].version, pkg.version)) {
        pkg_say("pkg: ");
        pkg_say(pkg.name);
        pkg_say(" is already installed\n");
        return 0;
    }
    if (old >= 0 && wcpkg_version_conflict(1, db->rec[old].version, pkg.version)) {
        ut_err("pkg: version conflict: ");
        ut_err(pkg.name);
        ut_err(" (");
        ut_err(db->rec[old].version);
        ut_err(" installed, ");
        ut_err(pkg.version);
        ut_err(" offered)\n");
        return 1;
    }
    for (int d = 0; d < pkg.ndeps; d++) {
        if (wcpkg_db_find(db, pkg.deps[d]) >= 0)
            continue;
        char dpath[200];
        if (!pkg_dep_path(path, pkg.deps[d], dpath, (int)sizeof dpath)) {
            ut_err2("pkg: missing dependency: ", pkg.deps[d]);
            return 1;
        }
        char nextstack[9][WCPKG_NAME_MAX];
        for (int k = 0; k < nstack && k < 8; k++) {
            for (int c = 0; c < WCPKG_NAME_MAX; c++)
                nextstack[k][c] = stack[k][c];
        }
        if (nstack >= 8) {
            ut_err2("pkg: dependency too deep: ", pkg.name);
            return 1;
        }
        for (int c = 0; c < WCPKG_NAME_MAX; c++)
            nextstack[nstack][c] = pkg.name[c];
        if (pkg_install_one(dpath, db, depth + 1, nextstack, nstack + 1) != 0)
            return 1;
    }
    /* Dependency installs reused pkg_fbuf: reload this package so the file
     * offsets in `pkg` point at its own bytes again. */
    n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
    if (n < 0) {
        ut_err2("pkg: cannot open ", path);
        return 1;
    }
    pkg_fbuf[n] = '\0';
    if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    struct pkg_backup bak;
    pkg_bak_save(db, old, &bak);
    if (old >= 0) {
        for (int f = 0; f < db->rec[old].nfiles; f++)
            (void)wcpkg_vfs_remove(0, db->rec[old].files[f]);
    }
    struct wcpkg_target t;
    wcpkg_vfs_target(&t);
    if (wcpkg_pkg_install_buf(&pkg, pkg_fbuf, (size_t)n, (uint8_t *)pkg_sbuf,
                              sizeof pkg_sbuf, &t, why, sizeof why) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err2("pkg: install failed: ", why);
        return 1;
    }
    if (wcpkg_db_set(db, pkg.name, pkg.version, &pkg) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err("pkg: cannot update installed database\n");
        return 1;
    }
    (void)ut_mkdir_p("/var/lib/pkg");
    if (wcpkg_db_save(PKG_DB, db) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            wcpkg_db_load(PKG_DB, db);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err("pkg: cannot save installed database\n");
        return 1;
    }
    pkg_bak_cleanup(&bak);
    wc_disk_sync();
    pkg_say("pkg: added ");
    pkg_say(pkg.name);
    pkg_say(" ");
    pkg_say(pkg.version);
    pkg_say(" (");
    char num[16];
    int nn = 0, nf = pkg.nfiles;
    if (nf == 0) num[nn++] = '0';
    while (nf > 0) { num[nn++] = (char)('0' + (nf % 10)); nf /= 10; }
    char cnt[16];
    int co = 0;
    for (int k = nn - 1; k >= 0; k--) cnt[co++] = num[k];
    cnt[co] = '\0';
    pkg_say(cnt);
    pkg_say(" file(s))\n");
    return 0;
}

static int pkg_cmd_add(int argc, char **argv)
{
    if (argc < 3) {
        ut_err("usage: pkg add FILE.wcpkg...");
        return 2;
    }
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    int rc = 0;
    for (int i = 2; i < argc; i++) {
        char stack[9][WCPKG_NAME_MAX];
        if (pkg_install_one(argv[i], &db, 0, stack, 0) != 0)
            rc = 1;
    }
    return rc;
}

/* --- upgrade support (0.1.764): local repo scan + dependency-aware upgrade. */
static void up_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0) return;
    while (src[i] != '\0' && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

struct up_cand {
    char name[WCPKG_NAME_MAX];
    char version[WCPKG_VER_MAX];
    char path[200];
};
static struct up_cand up_cands[32];
static int up_ncands;

/* Numeric dotted version compare (1.10.0 > 1.2.0); a non-numeric suffix is
 * compared bytewise so 2.0.0-rc1 still orders below 2.0.0. */
static int up_vercmp(const char *a, const char *b)
{
    while (*a != '\0' || *b != '\0') {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            long x = 0, y = 0;
            while (*a >= '0' && *a <= '9') { x = x * 10 + (*a - '0'); a++; }
            while (*b >= '0' && *b <= '9') { y = y * 10 + (*b - '0'); b++; }
            if (x < y) return -1;
            if (x > y) return 1;
            continue;
        }
        if (*a != *b)
            return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
        if (*a != '\0') a++;
        if (*b != '\0') b++;
    }
    return 0;
}

static int up_ends_wcpkg(const char *s)
{
    const char *ext = ".wcpkg";
    long l = (long)wc_strlen(s);
    if (l < 6) return 0;
    for (int i = 0; i < 6; i++)
        if (s[l - 6 + i] != ext[i]) return 0;
    return 1;
}

/* Scan every .wcpkg file in /var/lib/pkg/repo and keep the highest version of
 * each package name. The legacy index/hello/demo payloads are skipped. */
static void up_scan_repo(void)
{
    up_ncands = 0;
    for (unsigned long i = 0; ; i++) {
        struct wc_dirent de;
        if (wc_readdir(PKG_REPO_DIR, i, &de) != 0)
            break;
        if (de.flags & WC_ENTRY_DIR)
            continue;
        char fname[WC_NAME_MAX + 1];
        unsigned long fl = wc_strnlen(de.name, sizeof de.name);
        if (fl >= sizeof fname) fl = sizeof fname - 1;
        for (unsigned long k = 0; k < fl; k++) fname[k] = de.name[k];
        fname[fl] = '\0';
        if (!up_ends_wcpkg(fname))
            continue;
        char path[200];
        ut_join(path, sizeof path, PKG_REPO_DIR, fname);
        long n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
        if (n < 0 || n >= PKG_BUF_MAX - 1)
            continue;
        pkg_fbuf[n] = '\0';
        char why[160];
        struct wcpkg_pkg pkg;
        if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0)
            continue;
        int found = -1;
        for (int k = 0; k < up_ncands; k++)
            if (wc_streq(up_cands[k].name, pkg.name)) { found = k; break; }
        if (found < 0) {
            if (up_ncands >= (int)(sizeof up_cands / sizeof up_cands[0]))
                continue;
            found = up_ncands++;
            wcpkg_copy(up_cands[found].name, sizeof up_cands[found].name,
                       pkg.name, wcpkg_strlen(pkg.name));
            wcpkg_copy(up_cands[found].version, sizeof up_cands[found].version,
                       pkg.version, wcpkg_strlen(pkg.version));
            wcpkg_copy(up_cands[found].path, sizeof up_cands[found].path,
                       path, wcpkg_strlen(path));
        } else if (up_vercmp(pkg.version, up_cands[found].version) > 0) {
            wcpkg_copy(up_cands[found].version, sizeof up_cands[found].version,
                       pkg.version, wcpkg_strlen(pkg.version));
            wcpkg_copy(up_cands[found].path, sizeof up_cands[found].path,
                       path, wcpkg_strlen(path));
        }
    }
}

static int up_cand_for(const char *name, char *path, int pcap,
                       char *ver, int vcap)
{
    for (int k = 0; k < up_ncands; k++) {
        if (!wc_streq(up_cands[k].name, name))
            continue;
        up_copy(path, pcap, up_cands[k].path);
        up_copy(ver, vcap, up_cands[k].version);
        return 1;
    }
    return 0;
}

/* Upgrade one installed package from `path`, upgrading (or installing) its
 * dependencies first. Prints one `pkg: upgraded OLD -> NEW` line per real
 * upgrade and sets *did when at least one package changed. */
static int pkg_upgrade_one(const char *path, struct wcpkg_db *db, int depth,
                           char stack[][WCPKG_NAME_MAX], int nstack, int *did)
{
    if (depth > 8) {
        ut_err2("pkg: dependency too deep: ", path);
        return 1;
    }
    long n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
    if (n < 0) {
        ut_err2("pkg: cannot open ", path);
        return 1;
    }
    if (n >= PKG_BUF_MAX - 1) {
        ut_err2("pkg: package too large: ", path);
        return 1;
    }
    pkg_fbuf[n] = '\0';
    char why[160];
    struct wcpkg_pkg pkg;
    if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    for (int k = 0; k < nstack; k++) {
        if (wc_streq(stack[k], pkg.name)) {
            ut_err2("pkg: dependency cycle at ", pkg.name);
            return 1;
        }
    }
    int old = wcpkg_db_find(db, pkg.name);
    if (old >= 0 && up_vercmp(db->rec[old].version, pkg.version) >= 0)
        return 0;                       /* already at this version or newer */
    char oldver[WCPKG_VER_MAX];
    if (old >= 0)
        up_copy(oldver, (int)sizeof oldver, db->rec[old].version);
    else
        oldver[0] = '\0';
    if (old < 0) {
        /* The target itself is not installed yet (upgrade called for a
         * dependency): install it through the normal path. */
        return pkg_install_one(path, db, depth, stack, nstack);
    }
    for (int d = 0; d < pkg.ndeps; d++) {
        const char *dep = pkg.deps[d];
        char nextstack[9][WCPKG_NAME_MAX];
        if (nstack >= 8) {
            ut_err2("pkg: dependency too deep: ", pkg.name);
            return 1;
        }
        for (int k = 0; k < nstack; k++)
            for (int c = 0; c < WCPKG_NAME_MAX; c++)
                nextstack[k][c] = stack[k][c];
        for (int c = 0; c < WCPKG_NAME_MAX; c++)
            nextstack[nstack][c] = pkg.name[c];
        char dpath[200], dver[WCPKG_VER_MAX];
        int di = wcpkg_db_find(db, dep);
        if (di < 0) {
            if (up_cand_for(dep, dpath, (int)sizeof dpath, dver, (int)sizeof dver)) {
                if (pkg_install_one(dpath, db, depth + 1, nextstack, nstack + 1) != 0)
                    return 1;
            } else {
                if (!pkg_dep_path(path, dep, dpath, (int)sizeof dpath)) {
                    ut_err2("pkg: missing dependency: ", dep);
                    return 1;
                }
                if (pkg_install_one(dpath, db, depth + 1, nextstack, nstack + 1) != 0)
                    return 1;
            }
        } else if (up_cand_for(dep, dpath, (int)sizeof dpath, dver, (int)sizeof dver) &&
                   up_vercmp(dver, db->rec[di].version) > 0) {
            if (pkg_upgrade_one(dpath, db, depth + 1, nextstack, nstack + 1, did) != 0)
                return 1;
        }
    }
    /* Dependencies may have reused pkg_fbuf and changed db: reload this file. */
    n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
    if (n < 0) {
        ut_err2("pkg: cannot open ", path);
        return 1;
    }
    pkg_fbuf[n] = '\0';
    if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    old = wcpkg_db_find(db, pkg.name);
    struct pkg_backup bak;
    pkg_bak_save(db, old, &bak);
    if (old >= 0) {
        for (int f = 0; f < db->rec[old].nfiles; f++)
            (void)wcpkg_vfs_remove(0, db->rec[old].files[f]);
    }
    struct wcpkg_target t;
    wcpkg_vfs_target(&t);
    if (wcpkg_pkg_install_buf(&pkg, pkg_fbuf, (size_t)n, (uint8_t *)pkg_sbuf,
                              sizeof pkg_sbuf, &t, why, sizeof why) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err2("pkg: install failed: ", why);
        return 1;
    }
    if (wcpkg_db_set(db, pkg.name, pkg.version, &pkg) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err("pkg: cannot update installed database\n");
        return 1;
    }
    (void)ut_mkdir_p("/var/lib/pkg");
    if (wcpkg_db_save(PKG_DB, db) != 0) {
        if (old >= 0) {
            (void)pkg_bak_restore(&bak);
            wcpkg_db_load(PKG_DB, db);
            ut_err2("pkg: rolled back ", pkg.name);
        }
        pkg_bak_cleanup(&bak);
        ut_err("pkg: cannot save installed database\n");
        return 1;
    }
    pkg_bak_cleanup(&bak);
    wc_disk_sync();
    pkg_say("pkg: upgraded ");
    pkg_say(pkg.name);
    pkg_say(" ");
    pkg_say(oldver);
    pkg_say(" -> ");
    pkg_say(pkg.version);
    pkg_say("\n");
    *did = 1;
    return 0;
}

static int pkg_cmd_upgrade(int argc, char **argv)
{
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    up_scan_repo();
    int rc = 0, did = 0;
    if (argc >= 3) {
        for (int a = 2; a < argc; a++) {
            const char *name = argv[a];
            int idx = wcpkg_db_find(&db, name);
            if (idx < 0) {
                ut_err2("pkg: package not installed: ", name);
                rc = 1;
                continue;
            }
            char path[200], ver[WCPKG_VER_MAX];
            if (!up_cand_for(name, path, (int)sizeof path, ver, (int)sizeof ver)) {
                ut_err2("pkg: package not found: ", name);
                rc = 1;
                continue;
            }
            if (up_vercmp(ver, db.rec[idx].version) <= 0) {
                pkg_say("pkg: ");
                pkg_say(name);
                pkg_say(" is up to date\n");
                continue;
            }
            char stack[9][WCPKG_NAME_MAX];
            if (pkg_upgrade_one(path, &db, 0, stack, 0, &did) != 0)
                rc = 1;
        }
        return rc;
    }
    /* No name: upgrade every installed package that has a newer candidate. */
    for (int i = 0; i < db.count; i++) {
        char name[WCPKG_NAME_MAX];
        up_copy(name, (int)sizeof name, db.rec[i].name);
        int idx = wcpkg_db_find(&db, name);
        if (idx < 0)
            continue;
        char path[200], ver[WCPKG_VER_MAX];
        if (!up_cand_for(name, path, (int)sizeof path, ver, (int)sizeof ver))
            continue;
        if (up_vercmp(ver, db.rec[idx].version) <= 0)
            continue;
        char stack[9][WCPKG_NAME_MAX];
        if (pkg_upgrade_one(path, &db, 0, stack, 0, &did) != 0)
            rc = 1;
    }
    if (rc == 0 && !did)
        pkg_say("pkg: no packages to upgrade\n");
    return rc;
}

static int pkg_cmd_remove(const char *name)
{
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    int idx = wcpkg_db_find(&db, name);
    if (idx < 0) {
        /* Legacy repo installs live in /tmp/pkg/bin (pkgtop compatibility). */
        char dst[160];
        ut_join(dst, sizeof dst, "/tmp/pkg/bin", name);
        if (ut_exists(dst)) {
            wc_unlink(dst);
            /* drop the name from /tmp/pkg/installed */
            static char ob[1024];
            static char nb[1024];
            long on = ut_read_file("/tmp/pkg/installed", ob, (int)sizeof ob - 1);
            if (on > 0) {
                ob[on] = '\0';
                long o = 0;
                for (long p = 0; p < on; ) {
                    long e = p;
                    while (e < on && ob[e] != '\n') e++;
                    long ll = e - p;
                    int drop = ll == (long)wc_strlen(name);
                    if (drop)
                        for (long k = 0; k < ll; k++)
                            if (ob[p + k] != name[k]) { drop = 0; break; }
                    if (!drop && ll > 0 && o + ll + 1 < (long)sizeof nb) {
                        for (long k = 0; k < ll; k++) nb[o++] = ob[p + k];
                        nb[o++] = '\n';
                    }
                    p = (e < on) ? e + 1 : on;
                }
                long fd2 = wc_open_flags("/tmp/pkg/installed", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
                if (fd2 >= 0) {
                    ut_write_all(fd2, nb, (int)o);
                    wc_close(fd2);
                }
            }
            pkg_say("pkg: removed ");
            pkg_say(name);
            pkg_say("\n");
            wc_disk_sync();
            return 0;
        }
        ut_err2("pkg: package not installed: ", name);
        return 1;
    }
    for (int i = 0; i < db.count; i++) {
        if (i == idx)
            continue;
        for (int d = 0; d < db.rec[i].ndeps; d++) {
            if (wc_streq(db.rec[i].deps[d], name)) {
                ut_err2("pkg: cannot remove ", name);
                ut_err2("  required by ", db.rec[i].name);
                return 1;
            }
        }
    }
    int bad = 0;
    for (int f = 0; f < db.rec[idx].nfiles; f++)
        if (wcpkg_vfs_remove(0, db.rec[idx].files[f]) != 0)
            bad = 1;
    char ver[WCPKG_VER_MAX];
    wcpkg_copy(ver, sizeof ver, db.rec[idx].version, wc_strlen(db.rec[idx].version));
    wcpkg_db_remove_at(&db, idx);
    if (wcpkg_db_save(PKG_DB, &db) != 0) {
        ut_err("pkg: cannot save installed database");
        return 1;
    }
    wc_disk_sync();
    pkg_say("pkg: removed ");
    pkg_say(name);
    pkg_say(" ");
    pkg_say(ver);
    pkg_say("\n");
    return bad ? 1 : 0;
}

/* Install NAME from the local offline repository index. Returns -1 when the
 * name is not in the v1 index (legacy payload fallback), 0/1 otherwise. */
static int pkg_cmd_install_named(const char *name)
{
    const struct wcpkg_index_entry *e = pkg_repo_find(name);
    if (e == NULL)
        return -1;
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    char path[200];
    pkg_repo_entry_path(e, path, (int)sizeof path);
    if (!ut_exists(path)) {
        ut_err2("pkg: repository archive missing: ", path);
        return 1;
    }
    char stack[9][WCPKG_NAME_MAX];
    pkg_use_index_deps = 1;
    int rc = pkg_install_one(path, &db, 0, stack, 0);
    pkg_use_index_deps = 0;
    return rc == 0 ? 0 : 1;
}

static void pkg_info_installed(const char *name, int idx)
{
    if (idx >= 0) {
        pkg_say("Installed: yes\n");
    } else {
        (void)name;
        pkg_say("Installed: no\n");
    }
}

static int pkg_cmd_info(const char *name)
{
    static struct wcpkg_db db;
    wcpkg_db_load(PKG_DB, &db);
    int di = wcpkg_db_find(&db, name);
    const struct wcpkg_index_entry *e = pkg_repo_find(name);
    if (e != NULL) {
        pkg_say("Package: "); pkg_say(e->name); pkg_say("\n");
        pkg_say("Version: "); pkg_say(e->version); pkg_say("\n");
        pkg_say("Filename: "); pkg_say(e->filename); pkg_say("\n");
        pkg_say("Size: "); pkg_say_num(e->size); pkg_say("\n");
        pkg_say("SHA256: "); pkg_say(e->sha256); pkg_say("\n");
        if (pkg_repo_idx.repo[0]) {
            pkg_say("Repository: "); pkg_say(pkg_repo_idx.repo); pkg_say("\n");
        }
        if (e->description[0]) {
            pkg_say("Description: "); pkg_say(e->description); pkg_say("\n");
        }
        char path[200];
        pkg_repo_entry_path(e, path, (int)sizeof path);
        char why[160];
        struct wcpkg_pkg pkg;
        long n = ut_read_file(path, pkg_fbuf, PKG_BUF_MAX - 1);
        if (n <= 0) {
            ut_err2("pkg: archive missing or unreadable: ", path);
            return 1;
        }
        if (!pkg_verify_indexed(path, pkg_fbuf, n, why, (int)sizeof why)) {
            ut_err2("pkg: archive rejected: ", why);
            return 1;
        }
        pkg_fbuf[n] = '\0';
        if (wcpkg_pkg_parse(pkg_fbuf, (size_t)n, &pkg, why, sizeof why) != 0) {
            ut_err("pkg: invalid archive: ");
            ut_err(why);
            ut_err("\n");
            return 1;
        }
        if (!e->description[0] && pkg.description[0]) {
            pkg_say("Description: "); pkg_say(pkg.description); pkg_say("\n");
        }
        if (pkg.ndeps == 0) {
            pkg_say("Dependencies: none\n");
        } else {
            pkg_say("Dependencies: ");
            for (int d = 0; d < pkg.ndeps; d++) {
                if (d > 0) pkg_say(", ");
                pkg_say(pkg.deps[d]);
            }
            pkg_say("\n");
        }
        for (int f = 0; f < pkg.nfiles; f++) {
            pkg_say("File: ");
            pkg_say(pkg.files[f].path);
            pkg_say(" ");
            pkg_say_num((unsigned long)pkg.files[f].size);
            pkg_say(" bytes\n");
        }
        pkg_info_installed(name, di);
        return 0;
    }
    if (di >= 0) {
        pkg_say("Package: "); pkg_say(db.rec[di].name); pkg_say("\n");
        pkg_say("Version: "); pkg_say(db.rec[di].version); pkg_say("\n");
        pkg_say("Installed: yes\n");
        pkg_say("Files:");
        for (int f = 0; f < db.rec[di].nfiles; f++) {
            pkg_say(" "); pkg_say(db.rec[di].files[f]);
        }
        pkg_say("\nDependencies: ");
        if (db.rec[di].ndeps == 0) pkg_say("none");
        for (int d = 0; d < db.rec[di].ndeps; d++) {
            if (d > 0) pkg_say(", ");
            pkg_say(db.rec[di].deps[d]);
        }
        pkg_say("\n");
        return 0;
    }
    /* Legacy payload index entries (hello, demo). */
    static char lbuf[4096];
    long ln = pkg_read_text(PKG_REPO_DIR "/legacy.index", lbuf, (long)sizeof lbuf - 1);
    if (ln > 0) {
        long p = 0;
        while (p < ln) {
            long eol = p;
            while (eol < ln && lbuf[eol] != '\n') eol++;
            long ll = eol - p;
            long k = 0;
            while (k < ll && lbuf[p + k] != ' ' && lbuf[p + k] != '\t') k++;
            if (k == (long)wc_strlen(name)) {
                int same = 1;
                for (long q = 0; q < k; q++)
                    if (lbuf[p + q] != name[q]) { same = 0; break; }
                if (same) {
                    pkg_say("Package: "); pkg_say(name); pkg_say("\n");
                    long q = p + k;
                    while (q < ll && (lbuf[q] == ' ' || lbuf[q] == '\t')) q++;
                    long vs = q;
                    while (q < ll && lbuf[q] != ' ' && lbuf[q] != '\t') q++;
                    pkg_say("Version: ");
                    for (long z = vs; z < q; z++) {
                        char c = lbuf[p + z];
                        wc_write(STDOUT_FILENO, &c, 1);
                    }
                    pkg_say("\nRepository: legacy payload\nDescription: ");
                    while (q < ll && (lbuf[q] == ' ' || lbuf[q] == '\t')) q++;
                    for (long z = q; z < ll; z++) {
                        char c = lbuf[p + z];
                        wc_write(STDOUT_FILENO, &c, 1);
                    }
                    pkg_say("\n");
                    pkg_info_installed(name, -1);
                    return 0;
                }
            }
            p = eol < ln ? eol + 1 : ln;
        }
    }
    ut_err2("pkg: package not found: ", name);
    return 1;
}

#include "pkg_wpkg.h"

void _start(int argc, char **argv)
{
    /* CLI package manager over the local VFS repository (/var/lib/pkg/repo):
     *   pkg add FILE.wcpkg... | list [--installed] | search WORD |
     *   info NAME | installed | install NAME | remove NAME | upgrade [NAME...]
     * /var/lib/pkg/repo/index is a wcpkg-index-v1 offline repository (archives
     * in the same directory); legacy.index keeps the original hello/demo
     * payload entries for pkgtop/add compatibility. With no argument the
     * original /net/fetched window mode runs unchanged. */
    if (argc > 1) {
        const char *cmd = argv[1];
        char ibuf[4096];
        long ilen = pkg_read_text(PKG_REPO_DIR "/legacy.index", ibuf,
                                  (long)sizeof ibuf - 1);
        if (ilen < 0) {
            ilen = pkg_read_text(PKG_REPO_DIR "/index", ibuf,
                                 (long)sizeof ibuf - 1);
            if (ilen > 0 && ilen >= 15 && ibuf[0] == 'w' && ibuf[1] == 'c' &&
                ibuf[2] == 'p' && ibuf[3] == 'k' && ibuf[4] == 'g' &&
                ibuf[5] == '-')
                ilen = 0;           /* never treat the v1 index as legacy */
        }
        if (ilen < 0) ilen = 0;
        ibuf[ilen] = 0;
        if (wc_streq(cmd, "add")) {
            wc_exit(pkg_cmd_add(argc, argv));
        }
        if (wc_streq(cmd, "install") && argc >= 3) {
            int has_slash = 0;
            for (int k = 0; argv[2][k]; k++)
                if (argv[2][k] == '/')
                    has_slash = 1;
            if (wc_strlen(argv[2]) > 5 &&
                wc_streq(argv[2] + wc_strlen(argv[2]) - 5, ".wpkg"))
                wc_exit(wpkg_cmd_install_file(argv[2]));
            if (has_slash ||
                (wc_strlen(argv[2]) > 6 &&
                 wc_streq(argv[2] + wc_strlen(argv[2]) - 6, ".wcpkg")))
                wc_exit(pkg_cmd_add(argc, argv));
        }
        if (wc_streq(cmd, "list") && argc >= 3 && wc_streq(argv[2], "--installed")) {
            pkg_print_db(1);
            wpkg_print_installed();
            wc_exit(0);
        }
        if (wc_streq(cmd, "info")) {
            if (argc < 3) {
                wc_write(STDOUT_FILENO, "usage: pkg info NAME\n",
                         wc_strlen("usage: pkg info NAME\n"));
                wc_exit(2);
            }
            int nrc = wpkg_info_try(argv[2]);
            if (nrc >= 0) wc_exit(nrc);
            wc_exit(pkg_cmd_info(argv[2]));
        }
        if (wc_streq(cmd, "files")) {
            if (argc < 3) {
                wc_write(STDOUT_FILENO, "usage: pkg files NAME\n",
                         wc_strlen("usage: pkg files NAME\n"));
                wc_exit(2);
            }
            int frc = wpkg_cmd_files(argv[2]);
            if (frc >= 0) wc_exit(frc);
            ut_err2("pkg: package not installed: ", argv[2]);
            wc_exit(1);
        }
        if (wc_streq(cmd, "update")) {
            wc_exit(wpkg_cmd_update());
        }
        if (wc_streq(cmd, "remove")) {
            if (argc < 3) {
                wc_write(STDOUT_FILENO, "usage: pkg remove NAME\n",
                         wc_strlen("usage: pkg remove NAME\n"));
                wc_exit(2);
            }
            int rrc = wpkg_cmd_remove(argv[2]);
            if (rrc >= 0) wc_exit(rrc);
            wc_exit(pkg_cmd_remove(argv[2]));
        }
        if (wc_streq(cmd, "upgrade")) {
            int urc = wpkg_upgrade_dispatch(argc, argv);
            if (urc >= 0) wc_exit(urc);
            wc_exit(pkg_cmd_upgrade(argc, argv));
        }
        if (wc_streq(cmd, "list")) {
            if (ilen > 0) {
                wc_write(STDOUT_FILENO, ibuf, (unsigned long)ilen);
                if (ibuf[ilen - 1] != '\n')
                    wc_write(STDOUT_FILENO, "\n", 1);
            }
            pkg_print_index();
            wpkg_print_available();
            pkg_print_db(1);
            wpkg_print_installed();
            wc_exit(0);
        }
        if (wc_streq(cmd, "search")) {
            if (argc < 3) {
                wc_write(STDOUT_FILENO, "usage: pkg search WORD\n",
                         wc_strlen("usage: pkg search WORD\n"));
                wc_exit(2);
            }
            const char *w = argv[2];
            long p = 0;
            while (p < ilen) {
                long e = p;
                while (e < ilen && ibuf[e] != '\n') e++;
                if (pkg_text_contains(ibuf + p, e - p, w)) {
                    wc_write(STDOUT_FILENO, ibuf + p, (unsigned long)(e - p));
                    wc_write(STDOUT_FILENO, "\n", 1);
                }
                p = e < ilen ? e + 1 : ilen;
            }
            if (pkg_repo_index_load()) {
                for (int i = 0; i < pkg_repo_idx.count; i++) {
                    const struct wcpkg_index_entry *e = &pkg_repo_idx.pkg[i];
                    long nl = (long)wc_strlen(e->name);
                    if (pkg_text_contains(e->name, nl, w) ||
                        pkg_text_contains(e->description,
                                          (long)wc_strlen(e->description), w))
                        pkg_print_index_line(e);
                }
            }
            wpkg_search(w);
            wc_exit(0);
        }
        if (wc_streq(cmd, "install")) {
            if (argc < 3) {
                wc_write(STDOUT_FILENO, "usage: pkg install NAME\n",
                         wc_strlen("usage: pkg install NAME\n"));
                wc_exit(2);
            }
            const char *name = argv[2];
            int irc = pkg_cmd_install_named(name);
            if (irc >= 0)
                wc_exit(irc);
            int nrc = wpkg_cmd_install_named(name);
            if (nrc >= 0)
                wc_exit(nrc);
            /* Legacy payload entry (hello/demo): copy to /tmp/pkg/bin. */
            int found = 0;
            long p = 0;
            while (p < ilen) {
                long e = p;
                while (e < ilen && ibuf[e] != '\n') e++;
                long k = 0;
                while (p + k < e && name[k] && ibuf[p + k] == name[k]) k++;
                if (name[k] == 0 && (p + k == e || ibuf[p + k] == ' ')) { found = 1; break; }
                p = e < ilen ? e + 1 : ilen;
            }
            if (!found) {
                ut_err2("pkg: package not found: ", name);
                wc_exit(1);
            }
            wc_mkdir("/tmp/pkg", 0755);
            wc_mkdir("/tmp/pkg/bin", 0755);
            char src[128], dst[160];
            ut_join(src, sizeof src, PKG_REPO_DIR, name);
            ut_join(dst, sizeof dst, "/tmp/pkg/bin", name);
            long in = wc_open(src);
            if (in < 0) {
                ut_err2("pkg: cannot open payload ", src);
                wc_exit(1);
            }
            long out = wc_open_flags(dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (out < 0) {
                ut_err2("pkg: cannot write ", dst);
                wc_exit(1);
            }
            char tmp[512];
            long got;
            while ((got = wc_read(in, tmp, sizeof tmp)) > 0)
                wc_write(out, tmp, (unsigned long)got);
            wc_close(in);
            wc_close(out);
            wc_chmod(dst, 0755);
            long dfd = wc_open_flags("/tmp/pkg/installed",
                                     WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
            if (dfd >= 0) {
                wc_write(dfd, name, wc_strlen(name));
                wc_write(dfd, "\n", 1);
                wc_close(dfd);
            }
            wc_write(STDOUT_FILENO, "pkg: installed ", wc_strlen("pkg: installed "));
            wc_write(STDOUT_FILENO, name, wc_strlen(name));
            wc_write(STDOUT_FILENO, " -> ", wc_strlen(" -> "));
            wc_write(STDOUT_FILENO, dst, wc_strlen(dst));
            wc_write(STDOUT_FILENO, "\n", wc_strlen("\n"));
            wc_exit(0);
        }
        if (wc_streq(cmd, "installed")) {
            long dfd = wc_open("/tmp/pkg/installed");
            if (dfd >= 0) {
                char tmp[512];
                long got;
                while ((got = wc_read(dfd, tmp, sizeof tmp)) > 0)
                    wc_write(STDOUT_FILENO, tmp, (unsigned long)got);
                wc_close(dfd);
            }
            pkg_print_db(0);
            wpkg_print_installed();
            wc_exit(0);
        }
        wc_write(STDOUT_FILENO,
                 "usage: pkg [add FILE.wcpkg...|install FILE.wpkg|NAME|remove NAME|list [--installed]|info NAME|files NAME|search WORD|update|upgrade [NAME...]|installed]\n",
                 wc_strlen("usage: pkg [add FILE.wcpkg...|install FILE.wpkg|NAME|remove NAME|list [--installed]|info NAME|files NAME|search WORD|update|upgrade [NAME...]|installed]\n"));
        wc_exit(2);
    }

    long fd;
    unsigned long digest;

    (void)argc;
    (void)argv;

    fd = wc_open(PKG_PATH);
    if (fd < 0) {
        unsigned n = wc_app_str(line, 0, "pkg: cannot open /net/fetched, error ");
        n = wc_app_signed(line, n, fd);
        n = wc_app_str(line, n, " - nothing was fetched this boot");
        say_pid(n);
        wc_exit(PKG_EXIT_NOFILE);
    }

    while (plen < PKG_MAX) {
        long got = wc_read(fd, page + plen, PKG_MAX - plen);
        if (got < 0) {
            unsigned n = wc_app_str(line, 0, "pkg: read failed on /net/fetched, error ");
            n = wc_app_signed(line, n, got);
            say_pid(n);
            wc_close(fd);
            wc_exit(PKG_EXIT_READ);
        }
        if (got == 0)
            break;
        plen += (unsigned)got;
    }
    wc_close(fd);

    {
        unsigned n = wc_app_str(line, 0, "pkg: read ");
        n = wc_app_dec(line, n, plen);
        n = wc_app_str(line, n, " bytes from /net/fetched");
        say_pid(n);
    }

    /* Taken over the bytes as they arrived in this window, before drawing, so
     * the number is a fact about what the store held and not about the frame. */
    digest = wc_fnv1a(page, (unsigned long)plen);

    draw(digest);

    {
        unsigned n = wc_app_str(line, 0, "pkg: rendered fetched page, ");
        n = wc_app_dec(line, n, plen);
        n = wc_app_str(line, n, " bytes, digest 0x");
        n = wc_app_hex(line, n, digest);
        say_len(n);
    }
    wc_exit(PKG_EXIT_OK);
}
