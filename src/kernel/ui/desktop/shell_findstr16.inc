/* WindClone — FINDSTR, lot 16 et 17 : /r complet, classes POSIX, quantificateurs
 * etendus, /c:, plusieurs motifs, /v, /s.
 *
 * Inclus par shell.c a la place de l'ancien FINDSTR. Le moteur d'expressions
 * regulieres est un petit automate a retour arriere : alternative `|`, groupes
 * `()`, classes `[a-z]` / `[^...]` et classes POSIX `[[:alpha:]]`, ancrages
 * `^` `$`, quantificateurs `* + ? {n,m}` et echappement `\`. Chaque motif est
 * une sous-chaine (le debut du texte peut suivre), comme findstr. Un motif /c:
 * reste litteral. Les motifs passent en OR ; /v inverse le resultat. /s
 * parcourt un dossier ou un motif de fichiers avec `*` et `?`.
 *
 * Lot 17 : classes POSIX (alpha, alnum, digit, xdigit, upper, lower, space,
 * blank, punct, print, graph, cntrl), jusqu'a 64 motifs, repartition des
 * repetitions jusqu'a 128 (au-dela, la longueur de la ligne borne).
 * SPDX-License-Identifier: MIT
 */
static int for_wild_match(const char *pat, const char *s);

#define FS_MAX_PATS 128
#define FS_MAX_ENDS 128
#define FS_MAX_FILES 16
#define FS_LINE_OUT 250

struct fs_pat { char s[256]; int len; int literal; };

static int findstr_fold(int c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c;
}

static int fs_add_end(int *arr, int n, int max, int v)
{
    for (int i = 0; i < n; i++)
        if (arr[i] == v) return n;
    if (n < max) arr[n++] = v;
    return n;
}

static int fs_isalpha(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int fs_isdigit(int c) { return c >= '0' && c <= '9'; }
static int fs_isxdigit(int c) { return fs_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

/* Nom de classe POSIX entre p[i]=='[' (p[i+1]==':') et ":]" ; rend la longueur
 * totale (avec les crochets de la classe) ou 0 si ce n'est pas une classe. */
static int fs_posix_len(const char *p, int pl)
{
    if (pl < 4 || p[0] != '[' || p[1] != ':') return 0;
    for (int i = 2; i + 1 < pl; i++) {
        if (p[i] == ':' && p[i + 1] == ']') return i + 2;
    }
    return 0;
}

static int fs_posix_match(int cc, const char *name, int nl, int icase)
{
    char nm[16];
    int n = 0;
    for (int i = 0; i < nl && n < 15; i++) nm[n++] = (char)findstr_fold((unsigned char)name[i]);
    nm[n] = '\0';
    int a = icase ? findstr_fold(cc) : cc;
#define FS_NM(s) (n == (int)sizeof(s) - 1 && nm[0] == (s)[0] && \
                  (n < 2 || nm[1] == (s)[1]) && (n < 3 || nm[2] == (s)[2]) && \
                  (n < 4 || nm[3] == (s)[3]) && (n < 5 || nm[4] == (s)[4]) && \
                  (n < 6 || nm[5] == (s)[5]) && (n < 7 || nm[6] == (s)[6]) && \
                  (n < 8 || nm[7] == (s)[7]))
    if (FS_NM("alpha")) return fs_isalpha(a);
    if (FS_NM("alnum")) return fs_isalpha(a) || fs_isdigit(a);
    if (FS_NM("digit")) return fs_isdigit(a);
    if (FS_NM("xdigit")) return fs_isxdigit(a);
    if (FS_NM("lower")) return icase ? fs_isalpha(a) : (a >= 'a' && a <= 'z');
    if (FS_NM("upper")) return icase ? fs_isalpha(a) : (a >= 'A' && a <= 'Z');
    if (FS_NM("space")) return a == ' ' || a == '\t' || a == '\n' || a == '\v' || a == '\f' || a == '\r';
    if (FS_NM("blank")) return a == ' ' || a == '\t';
    if (FS_NM("punct")) return a >= 33 && a <= 126 && !fs_isalpha(a) && !fs_isdigit(a);
    if (FS_NM("graph")) return a >= 33 && a <= 126;
    if (FS_NM("print")) return a >= 32 && a <= 126;
    if (FS_NM("cntrl")) return (cc >= 0 && cc < 32) || cc == 127;
#undef FS_NM
    return 0;
}

static int fs_class_len(const char *p, int pl)
{
    int i = 1;
    if (i < pl && p[i] == '^') i++;
    if (i < pl && p[i] == ']') i++;
    while (i < pl && p[i] != ']') {
        if (p[i] == '\\' && i + 1 < pl) { i += 2; continue; }
        if (p[i] == '[' && p[i + 1] == ':') {
            int cl = fs_posix_len(p + i, pl - i);
            if (cl > 0) { i += cl; continue; }
        }
        i++;
    }
    return i < pl ? i + 1 : pl;
}

static int fs_class_match(int c, const char *p, int pl, int icase)
{
    int i = 1, neg = 0, hit = 0;
    if (i < pl - 1 && p[i] == '^') { neg = 1; i++; }
    int cc = icase ? findstr_fold(c) : c;
    while (i < pl - 1) {
        if (p[i] == '[' && p[i + 1] == ':') {
            int cl = fs_posix_len(p + i, pl - i);
            if (cl > 0) {
                if (fs_posix_match(c, p + i + 2, cl - 4, icase)) hit = 1;
                i += cl;
                continue;
            }
        }
        int lo, hi;
        if (p[i] == '\\' && i + 1 < pl - 1) { lo = hi = (unsigned char)p[i + 1]; i += 2; }
        else if (i + 2 < pl - 1 && p[i + 1] == '-') { lo = (unsigned char)p[i]; hi = (unsigned char)p[i + 2]; i += 3; }
        else { lo = hi = (unsigned char)p[i]; i++; }
        if (icase) { lo = findstr_fold(lo); hi = findstr_fold(hi); }
        if (cc >= lo && cc <= hi) hit = 1;
    }
    return neg ? !hit : hit;
}

static int fs_atom_len(const char *p, int pl)
{
    if (pl <= 0) return 0;
    if (p[0] == '(') {
        int depth = 1, i = 1;
        while (i < pl && depth > 0) {
            if (p[i] == '\\' && i + 1 < pl) { i += 2; continue; }
            if (p[i] == '[') { int cl = fs_class_len(p + i, pl - i); i += cl > 0 ? cl : 1; continue; }
            if (p[i] == '(') depth++;
            else if (p[i] == ')') depth--;
            i++;
        }
        return depth == 0 ? i : pl;
    }
    if (p[0] == '[') return fs_class_len(p, pl);
    if (p[0] == '\\') return pl > 1 ? 2 : 1;
    return 1;
}

static int fs_atom_char(int c, const char *p, int pl, int icase)
{
    if (p[0] == '.') return 1;
    if (p[0] == '[') return fs_class_match(c, p, pl, icase);
    int a = c, b = p[0];
    if (p[0] == '\\' && pl > 1) b = p[1];
    if (icase) { a = findstr_fold(a); b = findstr_fold(b); }
    return a == b;
}

static int fs_alt_ends(const char *line, int ll, int pos, const char *p, int pl,
                       int icase, int *out, int max);

static int fs_atom_ends(const char *line, int ll, int pos, const char *p, int pl,
                        int alen, int icase, int *out, int max)
{
    if (pl <= 0 || alen <= 0) return 0;
    if (p[0] == '(') {
        /* p[0]=='(' et alen couvre jusqu'a la parenthese fermante. */
        if (alen < 2) return 0;
        return fs_alt_ends(line, ll, pos, p + 1, alen - 2, icase, out, max);
    }
    if (pos >= ll) return 0;
    if (fs_atom_char((unsigned char)line[pos], p, pl, icase)) {
        out[0] = pos + 1;
        return 1;
    }
    return 0;
}

static int fs_quant(const char *q, int ql, int *min, int *max, int *used)
{
    *used = 0; *min = 1; *max = 1;
    if (ql <= 0) return 0;
    if (q[0] == '*') { *min = 0; *max = FS_MAX_ENDS - 1; *used = 1; return 1; }
    if (q[0] == '+') { *min = 1; *max = FS_MAX_ENDS - 1; *used = 1; return 1; }
    if (q[0] == '?') { *min = 0; *max = 1; *used = 1; return 1; }
    if (q[0] == '{') {
        int i = 1, mn = 0, mx = 0, any = 0, ok = 1;
        while (i < ql && q[i] >= '0' && q[i] <= '9') { mn = mn * 10 + (q[i] - '0'); i++; any = 1; if (mn > 100000) mn = 100000; }
        if (!any) ok = 0;
        if (ok && i < ql && q[i] == ',') {
            i++; mx = 0; any = 0;
            while (i < ql && q[i] >= '0' && q[i] <= '9') { mx = mx * 10 + (q[i] - '0'); i++; any = 1; if (mx > 100000) mx = 100000; }
            if (!any) mx = FS_MAX_ENDS - 1;
        } else if (ok) mx = mn;
        if (ok && i < ql && q[i] == '}') {
            if (mn > FS_MAX_ENDS - 1) mn = FS_MAX_ENDS - 1;
            if (mx > FS_MAX_ENDS - 1) mx = FS_MAX_ENDS - 1;
            if (mx < mn) mx = mn;
            *min = mn; *max = mx; *used = i + 1;
            return 1;
        }
    }
    return 0;
}

static int fs_piece_ends(const char *line, int ll, int pos, const char *p, int pl,
                         int alen, int qmin, int qmax, int icase, int *out, int max)
{
    int outn = 0;
    int cur[FS_MAX_ENDS], next[FS_MAX_ENDS];
    int cn = 1;
    cur[0] = pos;
    for (int k = 0; k <= qmax; k++) {
        if (k >= qmin) {
            for (int i = 0; i < cn; i++)
                outn = fs_add_end(out, outn, max, cur[i]);
        }
        if (k == qmax || cn == 0) break;
        int nn = 0;
        for (int i = 0; i < cn; i++) {
            int tmp[FS_MAX_ENDS];
            int tn = fs_atom_ends(line, ll, cur[i], p, pl, alen, icase, tmp, FS_MAX_ENDS);
            for (int j = 0; j < tn; j++)
                nn = fs_add_end(next, nn, FS_MAX_ENDS, tmp[j]);
        }
        if (nn == 0) break;
        for (int i = 0; i < nn; i++) cur[i] = next[i];
        cn = nn;
    }
    return outn;
}

static int fs_seq_ends(const char *line, int ll, int pos, const char *p, int pl,
                       int icase, int *out, int max)
{
    int cur[FS_MAX_ENDS], next[FS_MAX_ENDS];
    int cn = 1;
    cur[0] = pos;
    int i = 0;
    while (i < pl) {
        if (p[i] == '^') {
            int nn = 0;
            for (int k = 0; k < cn; k++)
                if (cur[k] == 0) next[nn++] = cur[k];
            for (int k = 0; k < nn; k++) cur[k] = next[k];
            cn = nn;
            i++;
            if (cn == 0) return 0;
            continue;
        }
        if (p[i] == '$') {
            int nn = 0;
            for (int k = 0; k < cn; k++)
                if (cur[k] == ll) next[nn++] = cur[k];
            for (int k = 0; k < nn; k++) cur[k] = next[k];
            cn = nn;
            i++;
            if (cn == 0) return 0;
            continue;
        }
        int alen = fs_atom_len(p + i, pl - i);
        if (alen <= 0 || alen > pl - i) return 0;
        int qmin = 1, qmax = 1, used = 0;
        fs_quant(p + i + alen, pl - i - alen, &qmin, &qmax, &used);
        int nn = 0;
        for (int k = 0; k < cn; k++) {
            int tmp[FS_MAX_ENDS];
            int tn = fs_piece_ends(line, ll, cur[k], p + i, pl - i, alen,
                                   qmin, qmax, icase, tmp, FS_MAX_ENDS);
            for (int j = 0; j < tn; j++)
                nn = fs_add_end(next, nn, FS_MAX_ENDS, tmp[j]);
        }
        if (nn == 0) return 0;
        for (int k = 0; k < nn; k++) cur[k] = next[k];
        cn = nn;
        i += alen + used;
    }
    int on = cn < max ? cn : max;
    for (int k = 0; k < on; k++) out[k] = cur[k];
    return on;
}

static int fs_alt_ends(const char *line, int ll, int pos, const char *p, int pl,
                       int icase, int *out, int max)
{
    int outn = 0, depth = 0, cls = 0, start = 0;
    for (int i = 0; i <= pl; i++) {
        int cut = (i == pl);
        if (!cut) {
            if (p[i] == '\\' && i + 1 < pl) { i++; continue; }
            if (cls) {
                if (p[i] == ']') cls = 0;
                continue;
            }
            if (p[i] == '[') { cls = 1; continue; }
            if (p[i] == '(') depth++;
            else if (p[i] == ')' && depth > 0) depth--;
            else if (p[i] == '|' && depth == 0) cut = 1;
        }
        if (cut) {
            int tmp[FS_MAX_ENDS];
            int tn = fs_seq_ends(line, ll, pos, p + start, i - start, icase, tmp, FS_MAX_ENDS);
            for (int k = 0; k < tn; k++) outn = fs_add_end(out, outn, max, tmp[k]);
            start = i + 1;
        }
    }
    return outn;
}

static int findstr_regex_has(const char *line, int ll, const char *pat, int pl, int icase)
{
    for (int start = 0; start <= ll; start++) {
        int out[FS_MAX_ENDS];
        if (fs_alt_ends(line, ll, start, pat, pl, icase, out, FS_MAX_ENDS) > 0)
            return 1;
    }
    return 0;
}

static int findstr_literal_has(const char *line, int ll, const char *pat, int pl, int icase)
{
    if (pl > ll) return 0;
    for (int i = 0; i + pl <= ll; i++) {
        int j = 0;
        for (; j < pl; j++) {
            int a = (unsigned char)line[i + j];
            int b = (unsigned char)pat[j];
            if (icase) { a = findstr_fold(a); b = findstr_fold(b); }
            if (a != b) break;
        }
        if (j == pl) return 1;
    }
    return 0;
}

static int findstr_has_pat(const char *line, int ll, const struct fs_pat *pat,
                           int icase, int regex_mode)
{
    if (pat->len <= 0) return 0;
    if (!pat->literal && regex_mode)
        return findstr_regex_has(line, ll, pat->s, pat->len, icase);
    return findstr_literal_has(line, ll, pat->s, pat->len, icase);
}

static int findstr_scan(const char *buf, int len, const struct fs_pat *pats, int np,
                        int icase, int regex_mode, int numbers, int invert,
                        const char *prefix)
{
    int matches = 0, lineno = 0, start = 0;
    for (int i = 0; start < len; i++) {
        if (i < len && buf[i] != '\n') continue;
        if (i >= len) i = len;
        int ll = i - start;
        if (ll > 0 && buf[start + ll - 1] == '\r') ll--;
        lineno++;
        int hit = 0;
        for (int p = 0; p < np && !hit; p++)
            if (findstr_has_pat(buf + start, ll, &pats[p], icase, regex_mode)) hit = 1;
        if ((hit ^ invert) != 0) {
            char out[300]; int o = 0;
            if (prefix && prefix[0]) {
                for (int k = 0; prefix[k] && o < 120; k++) out[o++] = prefix[k];
                if (o < 250) out[o++] = ':';
            }
            if (numbers) {
                char dig[12]; int d = 0; int v = lineno;
                if (v == 0) dig[d++] = '0';
                while (v > 0) { dig[d++] = (char)('0' + v % 10); v /= 10; }
                while (d > 0 && o < 250) out[o++] = dig[--d];
                if (o < 250) out[o++] = ':';
                if (o < 250) out[o++] = ' ';
            }
            for (int k = 0; k < ll && o < FS_LINE_OUT + 4; k++) out[o++] = buf[start + k];
            out[o] = '\0';
            put_line(out);
            matches++;
        }
        start = i + 1;
    }
    return matches;
}

/* Lot 22 : lit le fichier entier sur le tas, sans le plafond de 4096 octets
 * des anciens tampons statiques. Le tampon double a partir de 8 Kio jusqu'a
 * FINDSTR_FILE_MAX (4 Mio) ; au-dela, la lecture s'arrete et le dit. Rend 0
 * (ok), -1 (ouverture impossible) ou -2 (memoire epuisee) et pose les deux sorties. */
#define FINDSTR_FILE_MAX 16777216
static int findstr_read_all(const char *raw, char **out, int *outlen, char *resolved, int rcap)
{
    char sp[192];
    const char *local = raw;
    if (shell_path(raw, sp, (int)sizeof sp) == 0) local = sp;
    if (resolved && rcap > 0) {
        int k = 0;
        while (local[k] && k < rcap - 1) { resolved[k] = local[k]; k++; }
        resolved[k] = '\0';
    }
    int64_t fd = vfs_open(local);
    if (fd < 0) return -1;
    /* When the file size is known, allocate just what is needed: an 8 MiB
     * power-of-two buffer + 1 byte asks the buddy for 16 MiB contiguous and
     * fails under a 512 MiB QEMU (0.1.929). */
    uint64_t cap = 8192;
    int64_t fsz = vfs_size((int)fd);
    if (fsz > 0) {
        cap = (uint64_t)fsz;
        if (cap > FINDSTR_FILE_MAX) cap = FINDSTR_FILE_MAX;
    }
    char *buf = (char *)kmalloc((size_t)(cap + 1));
    if (buf == NULL) { vfs_close((int)fd); return -2; }
    int len = 0, truncated = 0;
    for (;;) {
        if ((uint64_t)len >= cap) {
            char probe;
            if (vfs_read((int)fd, &probe, 1) <= 0) break;
            if (cap >= FINDSTR_FILE_MAX) { truncated = 1; break; }
            uint64_t ncap = cap * 2;
            if (ncap > FINDSTR_FILE_MAX) ncap = FINDSTR_FILE_MAX;
            char *nb = (char *)kmalloc((size_t)(ncap + 1));
            if (nb == NULL) break;
            for (int i = 0; i < len; i++) nb[i] = buf[i];
            kfree(buf);
            buf = nb;
            cap = ncap;
            buf[len++] = probe;
        }
        int64_t got = vfs_read((int)fd, buf + len, cap - (uint64_t)len);
        if (got <= 0) break;
        len += (int)got;
    }
    vfs_close((int)fd);
    buf[len] = '\0';
    if (truncated) {
        serial_write("shell: findstr truncated at ");
        serial_write_dec(FINDSTR_FILE_MAX);
        serial_write(" bytes\n");
    }
    *out = buf;
    *outlen = len;
    return 0;
}

/* Le VFS accepte les chemins avec ou sans '/' initial selon l'API ; on teste
 * les deux formes pour reconnaitre un dossier. */
static int findstr_is_dir(const char *raw, const char *rp)
{
    char alt[194];
    if (raw && (shell_is_dir(raw) || vfs_isdir(raw) == 1)) return 1;
    if (rp && (shell_is_dir(rp) || vfs_isdir(rp) == 1)) return 1;
    if (rp) {
        int k = 0;
        alt[k++] = '/';
        for (int i = 0; rp[i] && k < (int)sizeof alt - 1; i++) {
            if (i == 0 && rp[i] == '/') continue;
            alt[k++] = rp[i];
        }
        alt[k] = '\0';
        if (shell_is_dir(alt) || vfs_isdir(alt) == 1) return 1;
    }
    return 0;
}

static int findstr_path_exists(const char *raw)
{
    char sp[192];
    if (vfs_exists(raw) || shell_is_dir(raw)) return 1;
    if (shell_path(raw, sp, (int)sizeof sp) == 0 && (vfs_exists(sp) || shell_is_dir(sp)))
        return 1;
    return 0;
}

static void cmp_findstr_reset(void) { }

static void cmd_findstr(int argc, const char *const *argv)
{
    int icase = 1, numbers = 0, invert = 0, regex_mode = 0, rec = 0;
    static struct fs_pat pats[FS_MAX_PATS];
    int np = 0;
    const char *files[FS_MAX_FILES];
    int nf = 0;
    int errors = 0;

    int argi = 1;
    while (argi < argc) {
        const char *a = argv[argi];
        if (a[0] == '/' && a[1] != '\0' && a[2] == '\0') {
            char f = (char)findstr_fold((unsigned char)a[1]);
            if (f == 'i') { icase = 1; argi++; continue; }
            if (f == 'n') { numbers = 1; argi++; continue; }
            if (f == 'v') { invert = 1; argi++; continue; }
            if (f == 'r') { regex_mode = 1; argi++; continue; }
            if (f == 'l') { regex_mode = 0; argi++; continue; }
            if (f == 's') { rec = 1; argi++; continue; }
        }
        if ((a[0] == '/' && (a[1] == 'c' || a[1] == 'C') && a[2] == ':')) {
            if (np < FS_MAX_PATS) {
                static char cbuf[258];
                int cn = 0;
                const char *src = a + 3;
                while (*src && cn < 250) cbuf[cn++] = *src++;
                argi++;
                if (cn > 0 && cbuf[0] == '"') {
                    int closed = (cn >= 2 && cbuf[cn - 1] == '"');
                    while (!closed && argi < argc && cn < 250) {
                        cbuf[cn++] = ' ';
                        const char *q = argv[argi++];
                        int ql = 0;
                        while (q[ql] && cn < 250) { cbuf[cn++] = q[ql++]; }
                        if (ql > 0 && cbuf[cn - 1] == '"') closed = 1;
                    }
                }
                cbuf[cn] = '\0';
                int st = 0, en = cn;
                if (en >= 2 && cbuf[0] == '"' && cbuf[en - 1] == '"') { st = 1; en--; }
                struct fs_pat *pt = &pats[np++];
                pt->literal = 1;
                pt->len = 0;
                for (int k = st; k < en && pt->len < (int)sizeof pt->s - 1; k++)
                    pt->s[pt->len++] = cbuf[k];
                pt->s[pt->len] = '\0';
            } else {
                argi++;
            }
            continue;
        }
        break;
    }

    /* Motifs non /c: jusqu'au premier chemin de fichier. */
    while (argi < argc) {
        const char *a = argv[argi];
        int is_file = 0;
        if (np > 0) {
            if (a[0] == '/' || a[0] == '\\' ||
                (a[0] && a[1] == ':') || findstr_path_exists(a))
                is_file = 1;
        }
        if (is_file) break;
        if (np >= FS_MAX_PATS) break;
        struct fs_pat *pt = &pats[np];
        pt->literal = 0;
        pt->len = 0;
        int st = 0, en = 0;
        while (a[en]) en++;
        if (en >= 2 && a[0] == '"' && a[en - 1] == '"') { st = 1; en--; }
        for (int k = st; k < en && pt->len < (int)sizeof pt->s - 1; k++)
            pt->s[pt->len++] = a[k];
        pt->s[pt->len] = '\0';
        if (pt->len > 0) np++;
        argi++;
    }
    if (np == 0) {
        put_line("FINDSTR: MOTIF MANQUANT.");
        serial_write("shell: findstr refused - missing pattern\n");
        shell_set_errorlevel(2);
        serial_write("shell: findstr exited with 2\n");
        return;
    }
    while (argi < argc && nf < FS_MAX_FILES)
        files[nf++] = argv[argi++];

    int matches = 0;
    int pipe_used = 0;
    if (nf == 0) {
        if (pipe_in != NULL) {
            int m = findstr_scan(pipe_in, (int)pipe_in_len, pats, np, icase, regex_mode,
                                 numbers, invert, "");
            matches += m;
            serial_write("shell: findstr source=pipe matches=");
            serial_write_dec((uint64_t)m);
            serial_write("\n");
            pipe_used = 1;
        } else {
            put_line("FINDSTR: FICHIER OU TUBE REQUIS.");
            serial_write("shell: findstr refused - no input\n");
            errors++;
        }
    } else {
        for (int fi = 0; fi < nf; fi++) {
            const char *fp = files[fi];
            int use_pipe = (fp[0] == '-' && fp[1] == '\0');
            if (use_pipe) {
                if (pipe_in == NULL) { errors++; continue; }
                int m = findstr_scan(pipe_in, (int)pipe_in_len, pats, np, icase, regex_mode,
                                     numbers, invert, "");
                matches += m;
                serial_write("shell: findstr source=pipe matches=");
                serial_write_dec((uint64_t)m);
                serial_write("\n");
                pipe_used = 1;
                continue;
            }
            char resolved[192];
            char sp[192];
            const char *rp = fp;
            if (shell_path(fp, sp, (int)sizeof sp) == 0) rp = sp;
            int has_wild = 0;
            for (const char *q = rp; *q; q++) if (*q == '*' || *q == '?') has_wild = 1;
            int isdir = findstr_is_dir(fp, rp);
            if (rec && (isdir || has_wild)) {
                char root[192];
                const char *filter = NULL;
                int last_slash = -1;
                for (int k = 0; rp[k]; k++) if (rp[k] == '/') last_slash = k;
                if (has_wild) {
                    if (last_slash >= 0) {
                        for (int k = 0; k < last_slash && k < (int)sizeof root - 1; k++) root[k] = rp[k];
                        root[last_slash] = '\0';
                    } else {
                        root[0] = '\0';
                    }
                    filter = rp + last_slash + 1;
                } else {
                    int k = 0;
                    for (; rp[k] && k < (int)sizeof root - 1; k++) root[k] = rp[k];
                    root[k] = '\0';
                }
                const char *r0 = root;
                while (*r0 == '/') r0++;
                char prefix[200]; int pn = 0;
                for (int k = 0; r0[k] && pn < (int)sizeof prefix - 2; k++) prefix[pn++] = r0[k];
                if (pn > 0 && prefix[pn - 1] != '/') prefix[pn++] = '/';
                prefix[pn] = '\0';
                int found_any = 0;
                struct wc_dirent de;
                for (uint64_t di = 0; vfs_dirent(di, &de) == 0; di++) {
                    const char *dn = de.name;
                    while (*dn == '/') dn++;
                    int k = 0;
                    while (prefix[k] && dn[k] == prefix[k]) k++;
                    if (prefix[k] != '\0' || dn[k] == '\0') continue;
                    if (vfs_isdir(dn) == 1) continue;
                    const char *base = dn + k;
                    for (const char *q = dn + k; *q; q++) if (*q == '/') base = q + 1;
                    if (filter != NULL && !for_wild_match(filter, base)) continue;
                    char local[192];
                    char rawfull[200];
                    rawfull[0] = '/';
                    int rn = 1;
                    for (int q = 0; dn[q] && rn < (int)sizeof rawfull - 1; q++) rawfull[rn++] = dn[q];
                    rawfull[rn] = '\0';
                    int shown_n = 0;
                    char shown[220];
                    shown[shown_n++] = '/';
                    for (int q = 0; dn[q] && shown_n < 218; q++) shown[shown_n++] = dn[q];
                    shown[shown_n] = '\0';
                    char *data = NULL;
                    int len = 0;
                    int rr = findstr_read_all(rawfull, &data, &len, local, (int)sizeof local);
                    if (rr < 0) { errors++; continue; }
                    found_any = 1;
                    int m = findstr_scan(data, len, pats, np, icase, regex_mode,
                                         numbers, invert, shown);
                    kfree(data);
                    matches += m;
                    serial_write("shell: findstr source=");
                    serial_write(shown);
                    serial_write(" matches=");
                    serial_write_dec((uint64_t)m);
                    serial_write("\n");
                }
                if (!found_any) {
                    put_line("FINDSTR: FICHIER INTROUVABLE.");
                    serial_write("shell: findstr cannot open ");
                    serial_write(fp);
                    serial_write("\n");
                    errors++;
                }
                continue;
            }
            char *data = NULL;
            int len = 0;
            int rr = findstr_read_all(fp, &data, &len, resolved, (int)sizeof resolved);
            if (rr < 0) {
                put_line("FINDSTR: FICHIER INTROUVABLE.");
                serial_write("shell: findstr cannot open ");
                serial_write(fp);
                serial_write("\n");
                errors++;
                continue;
            }
            const char *shown = fp;
            int with_name = rec || nf > 1;
            int m = findstr_scan(data, len, pats, np, icase, regex_mode, numbers, invert,
                                 with_name ? shown : "");
            kfree(data);
            matches += m;
            serial_write("shell: findstr source=");
            serial_write(fp);
            serial_write(" matches=");
            serial_write_dec((uint64_t)m);
            serial_write("\n");
        }
    }
    if (np > 1) {
        serial_write("shell: findstr patterns=");
        serial_write_dec((uint64_t)np);
        serial_write(" matches=");
        serial_write_dec((uint64_t)matches);
        serial_write("\n");
    }
    serial_write("shell: findstr pattern=\"");
    serial_write(pats[0].s);
    serial_write("\" matches=");
    serial_write_dec((uint64_t)matches);
    serial_write("\n");
    int code = errors > 0 ? 2 : (matches > 0 ? 0 : 1);
    shell_set_errorlevel(code);
    serial_write("shell: findstr exited with ");
    serial_write_dec((uint64_t)code);
    serial_write("\n");
    (void)pipe_used;
    (void)cmp_findstr_reset;
}
