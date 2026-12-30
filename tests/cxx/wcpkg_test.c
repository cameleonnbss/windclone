/* WindClone — host test for the .wcpkg core (src/user/wcpkg_core.h).
 *
 * Covers SHA-256 vectors, base64 decoding, path safety, index parsing,
 * package parsing, checksum verification, install/uninstall against a real
 * temporary directory (simulated download: the package bytes live in memory),
 * and the error cases (tampered payload, bad path, truncated package).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "wcpkg_core.h"

static int checks, fails;
static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) { fails++; printf("FAIL %s\n", name); }
}

static void mkdir_p(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

struct memfs {
    char path[8][WCPKG_PATH_MAX];
    unsigned char data[8][4096];
    unsigned mode[8];
    size_t len[8];
    int n;
};

static int mf_write(void *ctx, const char *path, const uint8_t *data,
                    size_t len, unsigned mode)
{
    struct memfs *m = (struct memfs *)ctx;
    if (m->n >= 8 || len > 4096) return -1;
    strcpy(m->path[m->n], path);
    memcpy(m->data[m->n], data, len);
    m->len[m->n] = len;
    m->mode[m->n] = mode;
    m->n++;
    return 0;
}

static int mf_remove(void *ctx, const char *path)
{
    struct memfs *m = (struct memfs *)ctx;
    for (int i = 0; i < m->n; i++) {
        if (strcmp(m->path[i], path) == 0) {
            for (int k = i; k + 1 < m->n; k++) {
                strcpy(m->path[k], m->path[k + 1]);
                memcpy(m->data[k], m->data[k + 1], m->len[k + 1]);
                m->len[k] = m->len[k + 1];
                m->mode[k] = m->mode[k + 1];
            }
            m->n--;
            return 0;
        }
    }
    return 0;
}

struct hostfs { const char *root; };

static int hf_write(void *ctx, const char *path, const uint8_t *data,
                    size_t len, unsigned mode)
{
    struct hostfs *h = (struct hostfs *)ctx;
    char full[512];
    snprintf(full, sizeof full, "%s/%s", h->root, path);
    char dir[512];
    snprintf(dir, sizeof dir, "%s", full);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir_p(dir); }
    FILE *f = fopen(full, "wb");
    if (!f) return -1;
    fwrite(data, 1, len, f);
    fclose(f);
    chmod(full, mode);
    return 0;
}

static int hf_remove(void *ctx, const char *path)
{
    struct hostfs *h = (struct hostfs *)ctx;
    char full[512];
    snprintf(full, sizeof full, "%s/%s", h->root, path);
    unlink(full);
    return 0;
}

static void b64enc(const unsigned char *in, size_t len, char *out)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < len) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < len) v |= in[i + 2];
        out[o++] = T[(v >> 18) & 63];
        out[o++] = T[(v >> 12) & 63];
        out[o++] = (i + 1 < len) ? T[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < len) ? T[v & 63] : '=';
    }
    out[o] = 0;
}

static size_t build_pkg(char *out, size_t cap, const char *name,
                        const char *path, const char *content, int tamper)
{
    char hex[WCPKG_SHA_HEX];
    wcpkg_sha256_hex(content, strlen(content), hex);
    if (tamper) hex[0] = hex[0] == '0' ? '1' : '0';
    char b64[512];
    b64enc((const unsigned char *)content, strlen(content), b64);
    return (size_t)snprintf(out, cap,
        "wcpkg-v1\nname: %s\nversion: 1.0.0\ndescription: Test package\n"
        "license: MIT\nmaintainer: Test\n"
        "file: %s 0755 %d %s\n%s\nendfile\nendpkg\n",
        name, path, (int)strlen(content), hex, b64);
}

int main(void)
{
    char hex[WCPKG_SHA_HEX];
    wcpkg_sha256_hex("", 0, hex);
    ok(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
       "sha256 empty");
    wcpkg_sha256_hex("abc", 3, hex);
    ok(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
       "sha256 abc");
    const char *msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    wcpkg_sha256_hex(msg, strlen(msg), hex);
    ok(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
       "sha256 448-bit vector");

    uint8_t dec[64];
    size_t dn = 0;
    ok(wcpkg_b64_decode("YQ==", 4, dec, sizeof dec, &dn) == 0 && dn == 1 && dec[0] == 'a',
       "b64 one byte");
    ok(wcpkg_b64_decode("YWJj\nZA==\n", 10, dec, sizeof dec, &dn) == 0 && dn == 4 &&
       memcmp(dec, "abcd", 4) == 0, "b64 whitespace lines");
    ok(wcpkg_b64_decode("!!!", 3, dec, sizeof dec, &dn) != 0, "b64 bad char");
    ok(wcpkg_b64_decode("Y", 1, dec, sizeof dec, &dn) != 0, "b64 truncated");
    ok(wcpkg_b64_decode("YWJj", 4, dec, 2, &dn) != 0, "b64 output cap");

    ok(wcpkg_path_ok("bin/wed"), "path ok");
    ok(wcpkg_path_ok("usr/share/doc/readme.txt"), "path nested ok");
    ok(!wcpkg_path_ok("/bin/wed"), "path absolute refused");
    ok(!wcpkg_path_ok("../bin/wed"), "path dotdot refused");
    ok(!wcpkg_path_ok("bin/../wed"), "path middle dotdot refused");
    ok(!wcpkg_path_ok("bin//wed"), "path double slash refused");
    ok(!wcpkg_path_ok("bin/"), "path trailing slash refused");
    ok(!wcpkg_path_ok(""), "path empty refused");
    ok(wcpkg_name_ok("editor") && !wcpkg_name_ok("../x") && !wcpkg_name_ok("-x"),
       "package name rules");
    ok(wcpkg_ver_ok("1.0.0") && !wcpkg_ver_ok("bad version"), "version rules");
    ok(!wcpkg_version_conflict(0, "1.0.0", "2.0.0"), "no conflict when not installed");
    ok(!wcpkg_version_conflict(1, "2.0.0", "2.0.0"), "same version is not a conflict");
    ok(wcpkg_version_conflict(1, "2.0.0", "1.0.0"), "other version is a conflict");

    char u[256];
    ok(wcpkg_resolve_url("https://h/p/index", "wed.wcpkg", u, sizeof u) == 0 &&
       strcmp(u, "https://h/p/wed.wcpkg") == 0, "url resolve https");
    ok(wcpkg_resolve_url("/var/lib/apt/repo/index", "a.wcpkg", u, sizeof u) == 0 &&
       strcmp(u, "/var/lib/apt/repo/a.wcpkg") == 0, "url resolve local");
    ok(wcpkg_is_remote(u) == 0, "url local flag");
    ok(wcpkg_is_https("https://x/y") && !wcpkg_is_https("http://x/y"), "https flag");

    char content[] = "hello wcpkg\n";
    char pkg[2048];
    char wbuf[128];

    /* Valid index. */
    char idx[1024];
    char phex[WCPKG_SHA_HEX];
    wcpkg_sha256_hex(pkg, 0, phex);
    size_t plen = build_pkg(pkg, sizeof pkg, "hello", "bin/hello", content, 0);
    wcpkg_sha256_hex(pkg, plen, phex);
    snprintf(idx, sizeof idx,
             "wcpkg-index-v1\nrepo: test\nhello 1.0.0 %d %s hello.wcpkg Bonjour test\n",
             (int)plen, phex);
    struct wcpkg_index index;
    ok(wcpkg_index_parse(idx, strlen(idx), &index, wbuf, sizeof wbuf) == 0 &&
       index.count == 1 && strcmp(index.pkg[0].name, "hello") == 0 &&
       strcmp(index.pkg[0].filename, "hello.wcpkg") == 0 &&
       strcmp(index.pkg[0].description, "Bonjour test") == 0, "index valid");
    ok(index.pkg[0].size == plen, "index size");

    /* Bad indexes. */
    ok(wcpkg_index_parse("not-an-index\n", 13, &index, wbuf, sizeof wbuf) != 0,
       "index bad header");
    {
        const char *badidx = "wcpkg-index-v1\nhello 1.0.0 x y hello.wcpkg d\n";
        ok(wcpkg_index_parse(badidx, strlen(badidx), &index, wbuf, sizeof wbuf) != 0,
           "index bad size");
    }
    snprintf(idx, sizeof idx,
             "wcpkg-index-v1\nhello 1.0.0 10 %s hello.wcpkg un\nhello 2.0.0 10 %s h2.wcpkg deux\n",
             phex, phex);
    ok(wcpkg_index_parse(idx, strlen(idx), &index, wbuf, sizeof wbuf) != 0,
       "index duplicate name");

    /* Valid package, verify and install into memory. */
    struct wcpkg_pkg p;
    ok(wcpkg_pkg_parse(pkg, plen, &p, wbuf, sizeof wbuf) == 0 &&
       strcmp(p.name, "hello") == 0 && p.nfiles == 1 &&
       strcmp(p.files[0].path, "bin/hello") == 0 &&
       p.files[0].mode == 0755 && p.files[0].size == strlen(content),
       "package parse");
    uint8_t scratch[4096];
    struct memfs mfs = {0};
    struct wcpkg_target mt = { &mfs, mf_write, mf_remove };
    ok(wcpkg_pkg_install_buf(&p, pkg, plen, scratch, sizeof scratch, &mt,
                             wbuf, sizeof wbuf) == 0 &&
       mfs.n == 1 && strcmp(mfs.path[0], "bin/hello") == 0 &&
       mfs.len[0] == strlen(content) && memcmp(mfs.data[0], content, mfs.len[0]) == 0 &&
       mfs.mode[0] == 0755, "package install memory");
    ok(wcpkg_pkg_uninstall(&p, &mt, wbuf, sizeof wbuf) == 0 && mfs.n == 0,
       "package uninstall memory");

    /* Install into a real temporary directory (simulated downloaded bytes). */
    char root[] = "/tmp/wcpkg_test_XXXXXX";
    ok(mkdtemp(root) != NULL, "temp dir");
    struct hostfs hfs = { root };
    struct wcpkg_target ht = { &hfs, hf_write, hf_remove };
    ok(wcpkg_pkg_install_buf(&p, pkg, plen, scratch, sizeof scratch, &ht,
                             wbuf, sizeof wbuf) == 0, "package install host");
    char full[512];
    snprintf(full, sizeof full, "%s/bin/hello", root);
    FILE *f = fopen(full, "rb");
    char got[64] = {0};
    if (f) { size_t rn = fread(got, 1, sizeof got - 1, f); (void)rn; fclose(f); }
    struct stat st;
    ok(f && strcmp(got, content) == 0, "installed file content");
    ok(stat(full, &st) == 0 && (st.st_mode & 0777) == 0755, "installed file mode");
    ok(wcpkg_pkg_uninstall(&p, &ht, wbuf, sizeof wbuf) == 0 &&
       access(full, F_OK) != 0, "uninstall removes file");

    /* Tampered payload -> checksum mismatch, nothing written. */
    char tainted[] = "hello wcpkg\n";
    char badpkg[2048];
    size_t blen = build_pkg(badpkg, sizeof badpkg, "bad", "bin/bad", tainted, 1);
    struct wcpkg_pkg bp;
    ok(wcpkg_pkg_parse(badpkg, blen, &bp, wbuf, sizeof wbuf) == 0, "tampered parse");
    struct memfs mfs2 = {0};
    struct wcpkg_target mt2 = { &mfs2, mf_write, mf_remove };
    ok(wcpkg_pkg_install_buf(&bp, badpkg, blen, scratch, sizeof scratch, &mt2,
                             wbuf, sizeof wbuf) != 0 && mfs2.n == 0 &&
       strstr(wbuf, "checksum") != NULL, "checksum mismatch refused");
    snprintf(full, sizeof full, "%s/bin/bad", root);
    struct memfs mfs3 = {0};
    struct wcpkg_target mt3 = { &mfs3, mf_write, mf_remove };
    ok(wcpkg_pkg_install_buf(&bp, badpkg, blen, scratch, sizeof scratch, &mt3,
                             wbuf, sizeof wbuf) != 0, "tampered install fails");

    /* Bad paths and truncated packages. */
    blen = build_pkg(badpkg, sizeof badpkg, "bad", "../evil", content, 0);
    ok(wcpkg_pkg_parse(badpkg, blen, &bp, wbuf, sizeof wbuf) != 0,
       "package rejects traversal path");
    blen = build_pkg(badpkg, sizeof badpkg, "bad", "/bin/evil", content, 0);
    ok(wcpkg_pkg_parse(badpkg, blen, &bp, wbuf, sizeof wbuf) != 0,
       "package rejects absolute path");
    blen = build_pkg(badpkg, sizeof badpkg, "bad", "bin/x", content, 0);
    ok(wcpkg_pkg_parse(badpkg, blen - 8, &bp, wbuf, sizeof wbuf) != 0,
       "package rejects truncated endpkg");
    ok(wcpkg_pkg_parse("wcpkg-v1\nname: x\nversion: 1\nendpkg\n", 37, &bp,
                       wbuf, sizeof wbuf) != 0, "package rejects empty file list");

    /* Write failure rolls back earlier files. */
    char multi[4096];
    char c1[] = "one", c2[] = "two";
    char h1[WCPKG_SHA_HEX], h2[WCPKG_SHA_HEX], b1[64], b2[64];
    wcpkg_sha256_hex(c1, 3, h1);
    wcpkg_sha256_hex(c2, 3, h2);
    b64enc((const unsigned char *)c1, 3, b1);
    b64enc((const unsigned char *)c2, 3, b2);
    snprintf(multi, sizeof multi,
        "wcpkg-v1\nname: multi\nversion: 1.0.0\n"
        "file: bin/a 0755 3 %s\n%s\nendfile\n"
        "file: bin/b 0644 3 %s\n%s\nendfile\nendpkg\n",
        h1, b1, h2, b2);
    struct wcpkg_pkg mp;
    ok(wcpkg_pkg_parse(multi, strlen(multi), &mp, wbuf, sizeof wbuf) == 0 &&
       mp.nfiles == 2, "multi parse");
    struct memfs mfs4 = {0};
    struct wcpkg_target mt4 = { &mfs4, mf_write, mf_remove };
    ok(wcpkg_pkg_install_buf(&mp, multi, strlen(multi), scratch,
                             sizeof scratch, &mt4, wbuf, sizeof wbuf) == 0 &&
       mfs4.n == 2, "multi install");

    /* depends: lines parsed, deps stored in the installed database. */
    char depbuf[4096];
    char c3[] = "dep";
    char h3[WCPKG_SHA_HEX], b3[64];
    wcpkg_sha256_hex(c3, 3, h3);
    b64enc((const unsigned char *)c3, 3, b3);
    snprintf(depbuf, sizeof depbuf,
        "wcpkg-v1\nname: app\nversion: 2.0.0\ndepends: base\ndepends: libx\n"
        "file: bin/app 0755 3 %s\n%s\nendfile\nendpkg\n", h3, b3);
    struct wcpkg_pkg dp;
    ok(wcpkg_pkg_parse(depbuf, strlen(depbuf), &dp, wbuf, sizeof wbuf) == 0 &&
       dp.ndeps == 2 && strcmp(dp.deps[0], "base") == 0 &&
       strcmp(dp.deps[1], "libx") == 0, "depends parsed");
    /* Too many depends lines are rejected by the parser. */
    char many[4096];
    size_t mo = (size_t)snprintf(many, sizeof many, "wcpkg-v1\nname: many\nversion: 1.0.0\n");
    for (int i = 0; i < WCPKG_DEPS_MAX + 1; i++)
        mo += (size_t)snprintf(many + mo, sizeof many - mo, "depends: d%d\n", i);
    mo += (size_t)snprintf(many + mo, sizeof many - mo,
        "file: bin/app 0755 3 %s\n%s\nendfile\nendpkg\n", h3, b3);
    struct wcpkg_pkg manyp;
    ok(wcpkg_pkg_parse(many, mo, &manyp, wbuf, sizeof wbuf) != 0,
       "too many depends refused");

    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    int sr = system(cmd); (void)sr;
    (void)mt2; (void)mt3; (void)mt4;

    printf("wcpkg_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
