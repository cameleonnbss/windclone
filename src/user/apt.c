/* WindClone — /bin/apt: system package manager.
 *
 * Commands:
 *   apt update             read sources and build /var/lib/apt/lists/packages
 *   apt install NAME       download/copy a .wcpkg, verify SHA-256, install
 *   apt remove NAME        remove installed files and the database record
 *   apt list [--installed] list cached packages with [installed]/[available]
 *   apt search WORD        search name and description
 *
 * Sources: /etc/apt/sources.list (or APT_SOURCES), lines
 *   deb file /var/lib/apt/repo main
 *   deb https https://host/path/index main
 * Sources are read fresh by `apt update`; install/list/search use the cache
 * built by update, like apt on Linux.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcpkg_user.h"
#include "wcpkg_db.h"

#define APT_SOURCES_DEFAULT "/etc/apt/sources.list"
#define APT_LIST_CACHE      "/var/lib/apt/lists/packages"
#define APT_INSTALLED       "/var/lib/apt/installed.db"
#define APT_BUF_MAX         (300 * 1024)
#define APT_SCRATCH_MAX     WCPKG_FILE_MAX
#define APT_CACHE_MAX       32768

static char dl[APT_BUF_MAX];
static uint8_t scratch[APT_SCRATCH_MAX];
static char cache_buf[APT_CACHE_MAX];
static int cache_len;
static char sources_buf[4096];

struct apt_entry {
    char name[WCPKG_NAME_MAX];
    char version[WCPKG_VER_MAX];
    char sha256[WCPKG_SHA_HEX];
    char url[192];
    char description[WCPKG_DESC_MAX];
    unsigned long size;
};

static struct apt_entry ents[WCPKG_INDEX_MAX];
static int ent_count;
static struct wcpkg_index g_idx;
static struct wcpkg_pkg g_pkg;
static struct wcpkg_db g_db;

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

static int append_cache(const char *s, size_t n)
{
    if (cache_len + (int)n >= APT_CACHE_MAX) return -1;
    for (size_t i = 0; i < n; i++) cache_buf[cache_len++] = s[i];
    cache_buf[cache_len] = '\0';
    return 0;
}

static int append_cache_str(const char *s)
{
    return append_cache(s, wc_strlen(s));
}

static int cache_line(const struct apt_entry *e)
{
    char num[24];
    int d = 0;
    unsigned long v = e->size;
    if (v == 0) num[d++] = '0';
    while (v > 0) {
        char t[12];
        int k = 0;
        while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
        while (k > 0) num[d++] = t[--k];
    }
    num[d] = '\0';
    int r = append_cache_str(e->name);
    if (r == 0) r = append_cache_str(" ");
    if (r == 0) r = append_cache_str(e->version);
    if (r == 0) r = append_cache_str(" ");
    if (r == 0) r = append_cache_str(num);
    if (r == 0) r = append_cache_str(" ");
    if (r == 0) r = append_cache_str(e->sha256);
    if (r == 0) r = append_cache_str(" ");
    if (r == 0) r = append_cache_str(e->url);
    if (r == 0) r = append_cache_str(" ");
    if (r == 0) r = append_cache_str(e->description);
    if (r == 0) r = append_cache_str("\n");
    return r;
}

static int cache_parse_buf(const char *buf, size_t len)
{
    ent_count = 0;
    size_t pos = 0;
    int first = 1;
    while (pos < len) {
        size_t e = pos;
        while (e < len && buf[e] != '\n') e++;
        size_t ll = e - pos;
        if (ll > 0 && buf[pos + ll - 1] == '\r') ll--;
        if (first) {
            if (!wcpkg_eq_span(buf + pos, ll, "wcpkg-cache-v1"))
                return -1;
            first = 0;
            pos = (e < len) ? e + 1 : len;
            continue;
        }
        if (ll > 0 && ent_count < WCPKG_INDEX_MAX) {
            const char *line = buf + pos;
            const char *tok[5];
            size_t tlen[5];
            size_t ti = 0;
            int ok = 1;
            for (int tk = 0; tk < 5; tk++) {
                while (ti < ll && (line[ti] == ' ' || line[ti] == '\t')) ti++;
                if (ti >= ll) { ok = 0; break; }
                size_t s = ti;
                while (ti < ll && line[ti] != ' ' && line[ti] != '\t') ti++;
                tok[tk] = line + s;
                tlen[tk] = ti - s;
                while (ti < ll && (line[ti] == ' ' || line[ti] == '\t')) ti++;
            }
            if (ok) {
                struct apt_entry *en = &ents[ent_count];
                if (wcpkg_copy(en->name, sizeof en->name, tok[0], tlen[0]) != 0 ||
                    wcpkg_copy(en->version, sizeof en->version, tok[1], tlen[1]) != 0 ||
                    wcpkg_parse_dec(tok[2], tlen[2], &en->size) != 0 ||
                    wcpkg_copy(en->sha256, sizeof en->sha256, tok[3], tlen[3]) != 0 ||
                    wcpkg_copy(en->url, sizeof en->url, tok[4], tlen[4]) != 0)
                    ok = 0;
                if (ok) {
                    size_t dlen = ll - ti;
                    while (dlen > 0 && (line[ti + dlen - 1] == ' ' || line[ti + dlen - 1] == '\t'))
                        dlen--;
                    if (dlen >= sizeof en->description) dlen = sizeof en->description - 1;
                    for (size_t k = 0; k < dlen; k++) en->description[k] = line[ti + k];
                    en->description[dlen] = '\0';
                    ent_count++;
                }
            }
        }
        pos = (e < len) ? e + 1 : len;
    }
    return first ? -1 : 0;
}

static int cache_load(void)
{
    size_t n = 0;
    char wbuf[96];
    if (wcpkg_read_file(APT_LIST_CACHE, dl, APT_BUF_MAX, &n, wbuf, sizeof wbuf) != 0)
        return -1;
    return cache_parse_buf(dl, n);
}

static int find_ent(const char *name)
{
    for (int i = 0; i < ent_count; i++)
        if (wcpkg_streq(ents[i].name, name)) return i;
    return -1;
}

static int apt_update(void)
{
    const char *spath = APT_SOURCES_DEFAULT;
    char env[192];
    if (wc_getenv("APT_SOURCES", env, sizeof env) == 0 && env[0])
        spath = env;
    size_t sn = 0;
    char wbuf[160];
    if (wcpkg_read_file(spath, sources_buf, sizeof sources_buf, &sn, wbuf, sizeof wbuf) != 0) {
        err("apt: cannot read sources list ", spath);
        return 1;
    }
    cache_len = 0;
    ent_count = 0;
    append_cache_str("wcpkg-cache-v1\n");
    int nsrc = 0;
    size_t pos = 0;
    while (pos < sn) {
        char *line = sources_buf + pos;
        size_t e = pos;
        while (e < sn && sources_buf[e] != '\n') e++;
        size_t ll = e - pos;
        if (ll > 0 && line[ll - 1] == '\r') ll--;
        pos = (e < sn) ? e + 1 : sn;
        size_t l = 0;
        while (l < ll && (line[l] == ' ' || line[l] == '\t')) l++;
        size_t r = ll;
        while (r > l && (line[r - 1] == ' ' || line[r - 1] == '\t')) r--;
        if (r <= l || line[l] == '#') continue;

        const char *tok[4];
        size_t tlen[4];
        int ntok = 0;
        size_t ti = l;
        while (ti < r && ntok < 4) {
            while (ti < r && (line[ti] == ' ' || line[ti] == '\t')) ti++;
            if (ti >= r) break;
            size_t s = ti;
            while (ti < r && line[ti] != ' ' && line[ti] != '\t') ti++;
            tok[ntok] = line + s;
            tlen[ntok] = ti - s;
            ntok++;
        }
        if (ntok < 3 || !wcpkg_eq_span(tok[0], tlen[0], "deb")) {
            err("apt: malformed source line ", "in sources list");
            return 1;
        }
        char kind[12], loc[200], idxurl[256];
        if (tlen[1] >= sizeof kind || tlen[2] >= sizeof loc ||
            wcpkg_copy(kind, sizeof kind, tok[1], tlen[1]) != 0 ||
            wcpkg_copy(loc, sizeof loc, tok[2], tlen[2]) != 0) {
            err("apt: source line too long ", "");
            return 1;
        }
        if (wcpkg_streq(kind, "file")) {
            size_t lloc = wc_strlen(loc);
            int done_slash = lloc > 0 && loc[lloc - 1] == '/';
            int o = 0;
            for (int k = 0; loc[k] && o < (int)sizeof idxurl - 8; k++) idxurl[o++] = loc[k];
            if (!done_slash && o < (int)sizeof idxurl - 1) idxurl[o++] = '/';
            const char *suf = "index";
            for (int k = 0; suf[k] && o < (int)sizeof idxurl - 1; k++) idxurl[o++] = suf[k];
            idxurl[o] = '\0';
        } else if (wcpkg_streq(kind, "https") || wcpkg_streq(kind, "http")) {
            size_t lloc = wc_strlen(loc);
            int o = 0;
            for (int k = 0; loc[k] && o < (int)sizeof idxurl - 8; k++) idxurl[o++] = loc[k];
            if (lloc == 0 || loc[lloc - 1] == '/') {
                const char *suf = "index";
                for (int k = 0; suf[k] && o < (int)sizeof idxurl - 1; k++) idxurl[o++] = suf[k];
            }
            idxurl[o] = '\0';
        } else {
            err("apt: unsupported source type ", kind);
            return 1;
        }

        size_t dn = 0;
        if (wcpkg_fetch_buf(idxurl, dl, APT_BUF_MAX, &dn, wbuf, sizeof wbuf) != 0) {
            err("apt: update failed: ", wbuf);
            return 1;
        }
        if (wcpkg_index_parse(dl, dn, &g_idx, wbuf, sizeof wbuf) != 0) {
            err("apt: bad index: ", wbuf);
            return 1;
        }
        for (int i = 0; i < g_idx.count; i++) {
            if (ent_count >= WCPKG_INDEX_MAX) {
                err("apt: too many packages across sources", "");
                return 1;
            }
            struct apt_entry *en = &ents[ent_count];
            if (wcpkg_copy(en->name, sizeof en->name, g_idx.pkg[i].name,
                           wc_strlen(g_idx.pkg[i].name)) != 0 ||
                wcpkg_copy(en->version, sizeof en->version, g_idx.pkg[i].version,
                           wc_strlen(g_idx.pkg[i].version)) != 0 ||
                wcpkg_copy(en->sha256, sizeof en->sha256, g_idx.pkg[i].sha256,
                           wc_strlen(g_idx.pkg[i].sha256)) != 0 ||
                wcpkg_copy(en->description, sizeof en->description, g_idx.pkg[i].description,
                           wc_strlen(g_idx.pkg[i].description)) != 0) {
                err("apt: index entry too long ", g_idx.pkg[i].name);
                return 1;
            }
            en->size = g_idx.pkg[i].size;
            if (wcpkg_resolve_url(idxurl, g_idx.pkg[i].filename, en->url,
                                  sizeof en->url) != 0) {
                err("apt: package URL too long ", g_idx.pkg[i].name);
                return 1;
            }
            if (find_ent(en->name) >= 0) {
                err("apt: duplicate package ", en->name);
                return 1;
            }
            if (cache_line(en) != 0) {
                err("apt: package cache full ", "");
                return 1;
            }
            ent_count++;
        }
        nsrc++;
    }
    if (nsrc == 0) {
        err("apt: no sources in ", spath);
        return 1;
    }
    if (wcpkg_write_file(APT_LIST_CACHE, cache_buf, (size_t)cache_len, 0644) != 0) {
        err("apt: cannot write package cache ", APT_LIST_CACHE);
        return 1;
    }
    wc_disk_sync();
    say_num("apt: updated ", (unsigned long)ent_count, " packages from ");
    say_num("", (unsigned long)nsrc, " source(s)\n");
    return 0;
}

static int apt_install(const char *name)
{
    if (cache_load() != 0) {
        err("apt: no package cache, run apt update", "");
        return 1;
    }
    int idx = find_ent(name);
    if (idx < 0) {
        err("apt: package not found: ", name);
        return 1;
    }
    struct apt_entry *en = &ents[idx];
    wcpkg_db_load(APT_INSTALLED, &g_db);
    int old = wcpkg_db_find(&g_db, name);
    if (old >= 0 && wcpkg_streq(g_db.rec[old].version, en->version)) {
        say3("apt: ", name, " is already installed\n");
        return 0;
    }
    size_t dn = 0;
    char wbuf[160];
    if (wcpkg_fetch_buf(en->url, dl, APT_BUF_MAX, &dn, wbuf, sizeof wbuf) != 0) {
        err("apt: download failed: ", wbuf);
        return 1;
    }
    if (dn != (size_t)en->size) {
        err("apt: checksum mismatch for ", name);
        return 1;
    }
    char hex[WCPKG_SHA_HEX];
    wcpkg_sha256_hex(dl, dn, hex);
    if (!wcpkg_hex_eq(hex, en->sha256)) {
        err("apt: checksum mismatch for ", name);
        return 1;
    }
    if (wcpkg_pkg_parse(dl, dn, &g_pkg, wbuf, sizeof wbuf) != 0) {
        err("apt: invalid package: ", wbuf);
        return 1;
    }
    if (!wcpkg_streq(g_pkg.name, en->name)) {
        err("apt: package name mismatch: ", en->name);
        return 1;
    }
    /* Remove a previous version's files before replacing it. */
    if (old >= 0) {
        for (int i = 0; i < g_db.rec[old].nfiles; i++)
            wcpkg_vfs_remove(0, g_db.rec[old].files[i]);
    }
    struct wcpkg_target t;
    wcpkg_vfs_target(&t);
    if (wcpkg_pkg_install_buf(&g_pkg, dl, dn, scratch, sizeof scratch, &t,
                              wbuf, sizeof wbuf) != 0) {
        err("apt: install failed: ", wbuf);
        return 1;
    }
    if (wcpkg_db_set(&g_db, name, en->version, &g_pkg) != 0 ||
        wcpkg_db_save(APT_INSTALLED, &g_db) != 0) {
        err("apt: cannot save installed database", "");
        return 1;
    }
    wc_disk_sync();
    say2("apt: installed ", name);
    say(" ");
    say(en->version);
    say_num(" (", (unsigned long)g_pkg.nfiles, " file(s))\n");
    return 0;
}

static int apt_remove(const char *name)
{
    wcpkg_db_load(APT_INSTALLED, &g_db);
    int idx = wcpkg_db_find(&g_db, name);
    if (idx < 0) {
        err("apt: package not installed: ", name);
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < g_db.rec[idx].nfiles; i++)
        if (wcpkg_vfs_remove(0, g_db.rec[idx].files[i]) != 0) bad = 1;
    char ver[WCPKG_VER_MAX];
    wcpkg_copy(ver, sizeof ver, g_db.rec[idx].version, wc_strlen(g_db.rec[idx].version));
    wcpkg_db_remove_at(&g_db, idx);
    if (wcpkg_db_save(APT_INSTALLED, &g_db) != 0) {
        err("apt: cannot save installed database", "");
        return 1;
    }
    wc_disk_sync();
    if (bad) {
        err("apt: some files could not be removed for ", name);
        return 1;
    }
    say3("apt: removed ", name, " ");
    say(ver);
    say("\n");
    return 0;
}

static int apt_list(int only_installed)
{
    if (!only_installed && cache_load() != 0) {
        err("apt: no package cache, run apt update", "");
        return 1;
    }
    wcpkg_db_load(APT_INSTALLED, &g_db);
    int shown = 0;
    if (only_installed) {
        for (int i = 0; i < g_db.count; i++) {
            say(g_db.rec[i].name); say(" "); say(g_db.rec[i].version);
            say(" [installed]\n");
            shown++;
        }
    } else {
        for (int i = 0; i < ent_count; i++) {
            int inst = wcpkg_db_find(&g_db, ents[i].name) >= 0;
            say(ents[i].name); say(" "); say(ents[i].version);
            say(inst ? " [installed] " : " [available] ");
            say(ents[i].description); say("\n");
            shown++;
        }
        for (int i = 0; i < g_db.count; i++) {
            if (find_ent(g_db.rec[i].name) < 0) {
                say(g_db.rec[i].name); say(" "); say(g_db.rec[i].version);
                say(" [installed]\n");
                shown++;
            }
        }
    }
    (void)shown;
    return 0;
}

static int apt_search(const char *word)
{
    if (cache_load() != 0) {
        err("apt: no package cache, run apt update", "");
        return 1;
    }
    for (int i = 0; i < ent_count; i++) {
        if (ci_contains(ents[i].name, word) || ci_contains(ents[i].description, word)) {
            say(ents[i].name); say(" "); say(ents[i].version);
            say(" - "); say(ents[i].description); say("\n");
        }
    }
    return 0;
}

static void usage(void)
{
    err("usage: apt update | list [--installed] | search WORD | install NAME | remove NAME", 0);
}

void _start(int argc, char **argv)
{
    if (argc >= 2 && wc_streq(argv[1], "--version")) {
        say("apt 1.0.0 (WindClone)\n");
        wc_exit(0);
    }
    if (argc < 2) {
        usage();
        wc_exit(2);
    }
    int rc;
    if (wc_streq(argv[1], "update")) {
        rc = apt_update();
    } else if (wc_streq(argv[1], "install")) {
        if (argc < 3) { usage(); wc_exit(2); }
        rc = apt_install(argv[2]);
    } else if (wc_streq(argv[1], "remove")) {
        if (argc < 3) { usage(); wc_exit(2); }
        rc = apt_remove(argv[2]);
    } else if (wc_streq(argv[1], "list")) {
        rc = apt_list(argc >= 3 && wc_streq(argv[2], "--installed"));
    } else if (wc_streq(argv[1], "search")) {
        if (argc < 3) { usage(); wc_exit(2); }
        rc = apt_search(argv[2]);
    } else {
        usage();
        wc_exit(2);
    }
    wc_exit(rc);
}
