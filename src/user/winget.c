/* WindClone — /bin/winget: Windows-side package manager.
 *
 * Commands:
 *   winget search [WORD]      list packages from the HTTPS index
 *   winget install NAME       download a .wcpkg, verify SHA-256, install
 *   winget list               list installed packages
 *   winget uninstall NAME     remove installed files and the database record
 *
 * Source: the HTTPS index below, or --source URL, or WINGET_SOURCE.
 * Windows apps install into /bin/<name>, which the desktop shows as
 * "Program Files" and scans for both the Start menu and the installed
 * applications panel.  A real uninstall removes the files and the record.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcpkg_user.h"
#include "wcpkg_db.h"

#define WINGET_DEFAULT_SOURCE \
    "https://raw.githubusercontent.com/cameleonnbss/windclone/main/packages/repo/index"
#define WINGET_INSTALLED "/var/lib/winget/installed.db"
#define WINGET_BUF_MAX   (300 * 1024)
#define WINGET_SCRATCH_MAX WCPKG_FILE_MAX

static char dl[WINGET_BUF_MAX];
static uint8_t scratch[WINGET_SCRATCH_MAX];
static struct wcpkg_index idx;
static struct wcpkg_pkg pkg;
static struct wcpkg_db db;
static char unbuf[4096];
static char newbuf[4096];

static void say(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void say2(const char *a, const char *b)
{
    say(a); say(b);
}

static void say3(const char *a, const char *b, const char *c)
{
    say(a); say(b); say(c);
}

static void say_num(const char *a, unsigned long v, const char *b)
{
    char num[24];
    int d = 0;
    if (v == 0) num[d++] = '0';
    while (v > 0) {
        char t[12];
        int k = 0;
        while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
        while (k > 0) num[d++] = t[--k];
    }
    num[d] = '\0';
    say(a); say(num); say(b);
}

static void err(const char *a, const char *b)
{
    wc_write(STDERR_FILENO, a, wc_strlen(a));
    if (b) wc_write(STDERR_FILENO, b, wc_strlen(b));
    wc_write(STDERR_FILENO, "\n", 1);
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return *a == *b;
}

static int ci_contains(const char *hay, const char *needle)
{
    if (needle[0] == '\0') return 1;
    for (size_t i = 0; hay[i]; i++) {
        size_t k = 0;
        for (; needle[k] && hay[i + k]; k++) {
            char a = hay[i + k], b = needle[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
        }
        if (needle[k] == '\0') return 1;
    }
    return 0;
}

static int load_index(const char *source, char *why, size_t whycap)
{
    size_t n = 0;
    if (wcpkg_fetch_buf(source, dl, WINGET_BUF_MAX, &n, why, whycap) != 0)
        return -1;
    if (wcpkg_index_parse(dl, n, &idx, why, whycap) != 0)
        return -1;
    return 0;
}

static int find_pkg(const char *name)
{
    for (int i = 0; i < idx.count; i++)
        if (ci_eq(idx.pkg[i].name, name)) return i;
    return -1;
}

/* Remove app=NAME entries from /uninstalled.ini so a freshly installed or
 * reinstalled app is visible again in the Start menu and Settings apps list. */
static void uninstalled_clear(const struct wcpkg_pkg *p)
{
    size_t n = 0;
    char wbuf[64];
    if (wcpkg_read_file("/uninstalled.ini", unbuf, sizeof unbuf, &n, wbuf, sizeof wbuf) != 0)
        return;
    size_t out = 0;
    size_t pos = 0;
    while (pos < n) {
        size_t e = pos;
        while (e < n && unbuf[e] != '\n') e++;
        size_t ll = e - pos;
        if (ll > 0 && unbuf[pos + ll - 1] == '\r') ll--;
        int drop = 0;
        if (ll > 4 && unbuf[pos] == 'a' && unbuf[pos + 1] == 'p' &&
            unbuf[pos + 2] == 'p' && unbuf[pos + 3] == '=') {
            char app[WCPKG_NAME_MAX];
            size_t al = ll - 4;
            if (al < sizeof app) {
                for (size_t k = 0; k < al; k++) app[k] = unbuf[pos + 4 + k];
                app[al] = '\0';
                if (wcpkg_streq(app, p->name)) drop = 1;
                for (int f = 0; f < p->nfiles && !drop; f++) {
                    const char *base = p->files[f].path;
                    for (int k = 0; p->files[f].path[k]; k++)
                        if (p->files[f].path[k] == '/')
                            base = p->files[f].path + k + 1;
                    if (wcpkg_streq(app, base)) drop = 1;
                }
            }
        }
        if (!drop) {
            for (size_t k = 0; k < ll && out + 1 < sizeof newbuf; k++)
                newbuf[out++] = unbuf[pos + k];
            if (out + 1 < sizeof newbuf) newbuf[out++] = '\n';
        }
        pos = (e < n) ? e + 1 : n;
    }
    newbuf[out] = '\0';
    wcpkg_write_file("/uninstalled.ini", newbuf, out, 0644);
}

static int winget_search(const char *source, const char *word)
{
    char why[160];
    if (load_index(source, why, sizeof why) != 0) {
        err("winget: download failed: ", why);
        return 1;
    }
    say("Name    Version  Description\n");
    for (int i = 0; i < idx.count; i++) {
        if (word && word[0] &&
            !ci_contains(idx.pkg[i].name, word) &&
            !ci_contains(idx.pkg[i].description, word))
            continue;
        say(idx.pkg[i].name); say("  ");
        say(idx.pkg[i].version); say("  ");
        say(idx.pkg[i].description); say("\n");
    }
    return 0;
}

static int winget_install(const char *source, const char *name)
{
    char why[200];
    if (load_index(source, why, sizeof why) != 0) {
        err("winget: download failed: ", why);
        return 1;
    }
    int pi = find_pkg(name);
    if (pi < 0) {
        err("winget: package not found: ", name);
        return 1;
    }
    struct wcpkg_index_entry *en = &idx.pkg[pi];
    char url[320];
    if (wcpkg_resolve_url(source, en->filename, url, sizeof url) != 0) {
        err("winget: package URL too long: ", en->name);
        return 1;
    }
    size_t dn = 0;
    if (wcpkg_fetch_buf(url, dl, WINGET_BUF_MAX, &dn, why, sizeof why) != 0) {
        err("winget: download failed: ", why);
        return 1;
    }
    say("winget: downloaded ");
    say_num("", (unsigned long)dn, " bytes from ");
    say(url); say("\n");
    if (dn != (size_t)en->size) {
        err("winget: checksum mismatch for ", en->filename);
        return 1;
    }
    char hex[WCPKG_SHA_HEX];
    wcpkg_sha256_hex(dl, dn, hex);
    if (!wcpkg_hex_eq(hex, en->sha256)) {
        err("winget: checksum mismatch for ", en->filename);
        return 1;
    }
    say("winget: verified sha256 ");
    say(en->sha256); say("\n");
    if (wcpkg_pkg_parse(dl, dn, &pkg, why, sizeof why) != 0) {
        err("winget: invalid package: ", why);
        return 1;
    }
    if (!ci_eq(pkg.name, en->name)) {
        err("winget: package name mismatch: ", en->name);
        return 1;
    }
    wcpkg_db_load(WINGET_INSTALLED, &db);
    int old = wcpkg_db_find(&db, en->name);
    if (old >= 0) {
        if (wcpkg_streq(db.rec[old].version, en->version)) {
            say3("winget: ", en->name, " is already installed\n");
            return 0;
        }
        for (int i = 0; i < db.rec[old].nfiles; i++)
            wcpkg_vfs_remove(0, db.rec[old].files[i]);
    }
    struct wcpkg_target t;
    wcpkg_vfs_target(&t);
    if (wcpkg_pkg_install_buf(&pkg, dl, dn, scratch, sizeof scratch, &t,
                              why, sizeof why) != 0) {
        err("winget: install failed: ", why);
        return 1;
    }
    uninstalled_clear(&pkg);
    if (wcpkg_db_set(&db, en->name, en->version, &pkg) != 0 ||
        wcpkg_db_save(WINGET_INSTALLED, &db) != 0) {
        err("winget: cannot save installed database", 0);
        return 1;
    }
    wc_disk_sync();
    say2("winget: installed ", en->name);
    say(" ");
    say(en->version);
    say2(" -> /", pkg.files[0].path);
    say_num(" (", (unsigned long)pkg.nfiles, " file(s))\n");
    return 0;
}

static int winget_uninstall(const char *name)
{
    wcpkg_db_load(WINGET_INSTALLED, &db);
    int idxr = wcpkg_db_find(&db, name);
    if (idxr < 0) {
        err("winget: package not installed: ", name);
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < db.rec[idxr].nfiles; i++)
        if (wcpkg_vfs_remove(0, db.rec[idxr].files[i]) != 0) bad = 1;
    char ver[WCPKG_VER_MAX];
    wcpkg_copy(ver, sizeof ver, db.rec[idxr].version, wc_strlen(db.rec[idxr].version));
    wcpkg_db_remove_at(&db, idxr);
    if (wcpkg_db_save(WINGET_INSTALLED, &db) != 0) {
        err("winget: cannot save installed database", 0);
        return 1;
    }
    wc_disk_sync();
    if (bad) {
        err("winget: some files could not be removed for ", name);
        return 1;
    }
    say2("winget: uninstalled ", name);
    say(" ");
    say(ver);
    say("\n");
    return 0;
}

static int winget_list(void)
{
    wcpkg_db_load(WINGET_INSTALLED, &db);
    if (db.count == 0) {
        say("winget: no packages installed\n");
        return 0;
    }
    say("Name    Version\n");
    for (int i = 0; i < db.count; i++) {
        say(db.rec[i].name); say("  ");
        say(db.rec[i].version); say("\n");
    }
    return 0;
}

static void usage(void)
{
    err("usage: winget search [WORD] | install NAME | list | uninstall NAME [--source URL]", 0);
}

void _start(int argc, char **argv)
{
    const char *cmd = 0, *arg = 0, *source = 0;
    char env[256];
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "--version")) {
            say("winget 1.0.0 (WindClone)\n");
            wc_exit(0);
        } else if (wc_streq(argv[i], "--source") && i + 1 < argc) {
            source = argv[++i];
        } else if (!cmd) {
            cmd = argv[i];
        } else if (!arg) {
            arg = argv[i];
        }
    }
    if (!source) {
        if (wc_getenv("WINGET_SOURCE", env, sizeof env) == 0 && env[0])
            source = env;
        else
            source = WINGET_DEFAULT_SOURCE;
    }
    if (!cmd) {
        usage();
        wc_exit(2);
    }
    int rc;
    if (wc_streq(cmd, "search")) {
        rc = winget_search(source, arg);
    } else if (wc_streq(cmd, "install")) {
        if (!arg) { usage(); wc_exit(2); }
        rc = winget_install(source, arg);
    } else if (wc_streq(cmd, "list")) {
        rc = winget_list();
    } else if (wc_streq(cmd, "uninstall")) {
        if (!arg) { usage(); wc_exit(2); }
        rc = winget_uninstall(arg);
    } else {
        usage();
        wc_exit(2);
    }
    wc_exit(rc);
}
