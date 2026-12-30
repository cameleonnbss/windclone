/* WindClone — /bin/tar: create, list and extract POSIX ustar archives.
 *
 *   tar -cf ARCHIVE FILE...     create (recursive for directories, symlinks
 *                               stored as type '2')
 *   tar -tf ARCHIVE             list entry names
 *   tar -tvf ARCHIVE            list with mode, type and size
 *   tar -xf ARCHIVE             extract (files, directories, symlinks)
 *
 * Options: -f ARCHIVE (or -f- for stdin/stdout), -v, -C DIR.  Header and
 * path checks live in tar_core.h (shared with tests/cxx/tar_test.c); this
 * file is the VFS side: readdir/stat recursion, 512-byte block I/O, safe
 * extraction with parent directories.
 *
 * Depuis le lot 14, -z compresse/decompresse avec le moteur gzip/DEFLATE
 * de WindClone (src/user/gzip_core.h, miniz 3.0.2 MIT deja credite).
 * Depuis 0.1.665 (issue #111) : -t et -x reconnaissent le magic gzip
 * (1f 8b) sans -z, sur un fichier comme sur stdin ; un stdin non gzip est
 * recopie dans un fichier temporaire pour etre relu depuis le debut.
 * Depuis le lot 17 : -j/--bzip2 (libbzip2 1.0.8 BSD-style,
 * vendor/bzip2/ + adaptateur src/user/bz2_wc.c) et -J/--xz/--lzma2
 * (decompression xz-embedded 0BSD, vendor/xz-embedded/ ; creation d'un
 * flux .xz valide a tranches LZMA2 non compressees) ; -t/-x detectent aussi
 * les magics bzip2 "BZh" et xz FD 37 7A 58 5A 00 sans option.
 *
 * Depuis 0.1.699 (issue #107) : l'extraction restaure la date de
 * modification (et l'acces) avec utimensat ; -m/--touch (comme GNU tar) ne
 * restaure pas les dates, et -p/--preserve-permissions restaure les bits de
 * droits exacts avec fchmod sur le descripteur ouvert ; sans -p le umask
 * masque le mode des fichiers et repertoires crees.  Les dates des
 * repertoires sont appliquees apres leurs enfants (liste de 64 entrees).
 *
 * Depuis 0.1.724 : la date d'un lien symbolique est restauree avec
 * utimensat(AT_SYMLINK_NOFOLLOW) (lutimes), et les en-tetes etendus pax
 * ('x' local, 'g' global) sont lus pour leur enregistrement `mtime=` qui
 * remplace alors la date de l'en-tete ustar (partie fractionnaire ramenee
 * a la seconde).  -t ignore ces en-tetes etendus.
 *
 * Depuis 0.1.706 (issue #156) : les liens durs sont archives comme type '1'
 * (premier nom avec les donnees, suivants avec linkname) et recreees par
 * wc_link a l'extraction ; -p/--preserve-permissions restaure aussi uid/gid
 * avec wc_fchown sur le descripteur quand l'appelant est root (silencieux
 * sinon) ; --exclude MOTIF (repetable, '*' et '?') filtre la creation,
 * l'extraction et le listage ; -C DIR change de repertoire avant l'operation.
 *
 * Depuis 0.1.720 : --transform EXPR (style sed s/ancien/nouveau/flags :
 * fanions 'g' et nombre, plusieurs expressions appliquees dans l'ordre) sur
 * la creation et l'extraction, --strip-components=N a l'extraction (les
 * entrees de niveau <= N sont sautees, les cibles de liens durs mal formees
 * aussi) ; motifs --exclude avec double etoile (traverse les repertoires,
 * double etoile suivie d'un slash = zero ou plusieurs niveaux) et classes
 * POSIX [[:alpha:]] [[:digit:]] [[:space:]]
 * etc.
 *
 * Depuis 0.1.710 : le parcours des repertoires est trie par nom (ordre
 * deterministe quel que soit readdir) ; --exclude connait '*' '?' '[...]'
 * (ranges, '!'/'^'), s'applique au chemin complet et au nom de base, et
 * accepte --exclude-from FICHIER / -X FICHIER ; --exclude-backups
 * ('*~', '.#*', '#*#') et --exclude-vcs ('.git', '.svn', '.hg') ;
 * --owner NOM[:ID], --group NOM[:ID] et --numeric-owner reglent uid/gid et
 * uname/gname a la creation et uid/gid a l'extraction ; -T FICHIER /
 * --files-from FICHIER lit une liste de chemins (ligne par ligne, '-' = stdin)
 * pour la creation et filtre -t/-x ; -T et --exclude-from lisent '-' sur
 * stdin.
 *
 * Depuis 0.1.790 : -r/--append ajoute des entrees a une archive ustar
 * existante (recherche de la fin, ecriture des nouvelles entrees puis de
 * deux blocs nuls, troncature) et --delete retire les entrees selectionnees
 * (-T, motifs ou noms) en reecrivant l'archive en place ; --wildcards
 * interprete les lignes de -T comme des motifs, --no-wildcards revient au
 * litteral ; --occurrence=N ne traite que la N-ieme entree de chaque nom ;
 * --same-owner/--no-same-owner reglent la restauration uid/gid (dossiers,
 * fichiers et liens) ; le mode par defaut restaure le proprietaire
 * seulement quand l'appelant est root.
 *
 * Depuis 0.1.726 : en-tetes etendus pax (type 'x' avec
 * path=, linkpath=, size=, mtime=) et GNU longname/longlink ('L'/'K')
 * lus et ecrits ; --format=pax|gnu|ustar|auto choisit le format de
 * creation (auto = pax quand le nom ou la cible depasse l'ustar) ; noms
 * jusqu'a 511 octets et cibles de liens jusqu'a 511 octets ; -t applique
 * --transform et --strip-components comme -x ; l'extraction d'un lien
 * symbolique restaure son uid/gid avec wc_lchown (SYS_LCHOWN 123).
 *
 * Honest limits: xz creation is uncompressed LZMA2 (valid .xz, no size
 * gain); compressed archives (gzip, bzip2, xz) are buffered in RAM (1 MiB
 * compressed, 1.25 MiB uncompressed) and hold one stream/member;
 * --format=ustar refuse les noms ou cibles
 * non representables en ustar (prefix 155 + name 100), les autres formats
 * passent par pax/GNU ; pax global 'g' n'apporte que mtime=.  Extraction
 * without -p still tries wc_chown best-effort: root succeeds, an
 * unprivileged caller keeps the current owner.  gzip archives
 * are buffered in RAM (1 MiB compressed, 1.25 MiB uncompressed) and hold
 * one gzip member.  --owner/--group ne consulte pas de base de comptes :
 * sans ':ID' le nom est ecrit dans l'en-tete mais l'uid/gid reste celui de
 * la source ; les noms d'en-tete sont tronques a 31 octets.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tar_core.h"
#include "gzip_core.h"
#include "xz_core.h"
#include "bz2_wc.h"
#include "uregex.h"

#define TAR_MAX_DEPTH 10
#define TAR_GZ_IN_MAX  (1024UL * 1024UL)
#define TAR_GZ_OUT_MAX (1024UL * 1024UL + 256UL * 1024UL)

static unsigned char tar_gz_in[TAR_GZ_IN_MAX];
static unsigned char tar_gz_out[TAR_GZ_OUT_MAX];
static const char tar_tmp_path[] = "/tmp/.tar-gz.tmp";
static const char tar_tmp_in[] = "/tmp/.tar-in.tmp";

static long tar_read_all(long fd, unsigned char *buf, unsigned long cap,
                         int *too_big)
{
    unsigned long n = 0;
    *too_big = 0;
    for (;;) {
        if (n >= cap) {
            unsigned char probe;
            long r = wc_read(fd, &probe, 1);
            if (r > 0) *too_big = 1;
            return -1;
        }
        long r = wc_read(fd, buf + n, cap - n);
        if (r < 0) return -1;
        if (r == 0) break;
        n += (unsigned long)r;
    }
    return (long)n;
}

static int tar_write_bytes(long fd, const unsigned char *buf, unsigned long len)
{
    unsigned long off = 0;
    while (off < len) {
        long r = wc_write(fd, buf + off, len - off);
        if (r <= 0) return -1;
        off += (unsigned long)r;
    }
    return 0;
}

/* Compression des archives : gzip (miniz), bzip2 (libbzip2 1.0.8) et xz
 * (xz-embedded 0BSD pour la lecture, flux LZMA2 non compresse pour
 * l'ecriture).  Le meme tampon tar_gz_in/tar_gz_out sert aux trois formats,
 * donc les limites restent 1 Mio compresse et 1,25 Mio decompresse. */
static void tar_err(const char *msg, const char *arg);

enum tar_codec { TAR_CODEC_NONE = 0, TAR_CODEC_GZIP, TAR_CODEC_BZIP2, TAR_CODEC_XZ };

static void tar_set_codec(int *codec, int c)
{
    if (*codec != TAR_CODEC_NONE && *codec != c) {
        tar_err("conflicting compression options", NULL);
        wc_exit(2);
    }
    *codec = c;
}

static const char *tar_codec_name(int codec)
{
    if (codec == TAR_CODEC_GZIP) return "gzip";
    if (codec == TAR_CODEC_BZIP2) return "bzip2";
    if (codec == TAR_CODEC_XZ) return "xz";
    return "archive";
}

/* Compresse tar_gz_in[0..n) dans tar_gz_out selon le format. */
static int tar_compress_buf(int codec, unsigned long n, unsigned long *outlen)
{
    *outlen = 0;
    if (codec == TAR_CODEC_GZIP)
        return gz_compress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, outlen)
               == GZ_OK ? 0 : -1;
    if (codec == TAR_CODEC_BZIP2)
        return wc_bz2_compress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, outlen);
    return wc_xz_compress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, outlen);
}

/* Decompresse tar_gz_in[0..n) dans le fichier tar temporaire. */
static int tar_decompress_to_tmp(int codec, unsigned long n)
{
    unsigned long outlen = 0;
    int r;
    if (codec == TAR_CODEC_GZIP)
        r = gz_decompress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, &outlen)
            == GZ_OK ? 0 : -1;
    else if (codec == TAR_CODEC_BZIP2)
        r = wc_bz2_decompress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, &outlen);
    else
        r = wc_xz_decompress(tar_gz_in, n, tar_gz_out, TAR_GZ_OUT_MAX, &outlen);
    if (r != 0)
        return -1;
    long tf = wc_open_flags(tar_tmp_path, WC_O_WRONLY | WC_O_CREAT |
                                           WC_O_TRUNC);
    if (tf < 0)
        return -1;
    if (tar_write_bytes(tf, tar_gz_out, outlen) != 0) {
        wc_close(tf);
        wc_unlink(tar_tmp_path);
        return -1;
    }
    wc_close(tf);
    return 0;
}

static void tar_err(const char *msg, const char *arg)
{
    ut_err("tar: ");
    ut_err(msg);
    if (arg != NULL)
        ut_err(arg);
    ut_err("\n");
}

static int tar_write_block(long fd, const char *blk)
{
    int off = 0;
    while (off < TAR_BLOCK) {
        long r = wc_write(fd, blk + off, (unsigned long)(TAR_BLOCK - off));
        if (r <= 0)
            return -1;
        off += (int)r;
    }
    return 0;
}

/* 1 = full block, 0 = clean EOF at block boundary, -1 = read error/short. */
static int tar_read_block(long fd, char *blk)
{
    int off = 0;
    while (off < TAR_BLOCK) {
        long r = wc_read(fd, blk + off, (unsigned long)(TAR_BLOCK - off));
        if (r < 0)
            return -1;
        if (r == 0) {
            if (off == 0)
                return 0;
            return -1;
        }
        off += (int)r;
    }
    return 1;
}

static int tar_append_path(char *out, int cap, const char *dir,
                           const char *name)
{
    int n = 0;
    for (int i = 0; dir[i] != '\0' && n < cap - 1; i++)
        out[n++] = dir[i];
    if (n > 0 && out[n - 1] != '/' && n < cap - 1)
        out[n++] = '/';
    for (int i = 0; name[i] != '\0' && n < cap - 1; i++)
        out[n++] = name[i];
    out[n] = '\0';
    return n;
}

#define TAR_EX_MAX 64
static char tar_ex[TAR_EX_MAX][TAR_NAME_MAX + 1];
static int tar_ex_n;

static int tar_add_exclude(const char *pat)
{
    if (pat == NULL || pat[0] == '\0' || tar_ex_n >= TAR_EX_MAX)
        return -1;
    int n = 0;
    for (; pat[n] != '\0' && n < TAR_NAME_MAX; n++)
        tar_ex[tar_ex_n][n] = pat[n];
    tar_ex[tar_ex_n][n] = '\0';
    tar_ex_n++;
    return 0;
}

static int tar_has_slash(const char *pat)
{
    for (; *pat != '\0'; pat++)
        if (*pat == '/')
            return 1;
    return 0;
}

static int tar_base_copy(const char *name, char *out, int cap)
{
    int len = (int)wc_strlen(name);
    while (len > 1 && name[len - 1] == '/')
        len--;
    int start = 0;
    for (int i = 0; i < len; i++)
        if (name[i] == '/')
            start = i + 1;
    int n = 0;
    for (int i = start; i < len && n < cap - 1; i++)
        out[n++] = name[i];
    out[n] = '\0';
    return n;
}

static int tar_is_excluded(const char *name)
{
    char base[WC_NAME_MAX];
    tar_base_copy(name, base, (int)sizeof base);
    for (int i = 0; i < tar_ex_n; i++) {
        if (tar_match_pattern(tar_ex[i], name))
            return 1;
        if (!tar_has_slash(tar_ex[i]) && tar_match_pattern(tar_ex[i], base))
            return 1;
    }
    return 0;
}

/* -T file list and --exclude-from/-X sources (0.1.710). */
#define TAR_FILES_MAX 128
static char tar_files[TAR_FILES_MAX][TAR_PATH_MAX];
static int tar_files_n;
#define TAR_SRC_MAX 8
static const char *tar_list_src[TAR_SRC_MAX];
static int tar_list_src_n;
static const char *tar_xsrc[TAR_SRC_MAX];
static int tar_xsrc_n;

/* Owner/group overrides and --numeric-owner (0.1.710). */
static int tar_owner_has_id, tar_group_has_id;
static unsigned long tar_owner_id, tar_group_id;
static char tar_owner_name[32], tar_group_name[32];
static int tar_owner_named, tar_group_named;
static int tar_numeric_owner;

/* --transform EXPR and --strip-components=N (0.1.720). */
#define TAR_XF_MAX 16
#define TAR_XF_FIELD 128
struct tar_xform {
    char pat[TAR_XF_FIELD];
    char repl[TAR_XF_FIELD];
    int global;
    int nth;
};
static struct tar_xform tar_xfs[TAR_XF_MAX];
static int tar_xf_n;
static int tar_strip_components;

/* --format: auto (pax when needed), pax forced, gnu longname, pure ustar. */
#define TAR_FMT_AUTO  0
#define TAR_FMT_PAX   1
#define TAR_FMT_GNU   2
#define TAR_FMT_USTAR 3
static int tar_format = TAR_FMT_AUTO;

/* --wildcards/--no-wildcards, --occurrence=N, --same-owner (0.1.790). */
static int tar_wildcards;
static int tar_occurrence;
static int tar_same_owner = -1; /* -1 default: restore when root */

static int tar_xf_field(const char *s, int *ip, char delim, char *out)
{
    int n = 0;
    while (s[*ip] != '\0' && s[*ip] != delim) {
        if (s[*ip] == '\\' && s[*ip + 1] != '\0') {
            if (s[*ip + 1] == delim) {
                if (n >= TAR_XF_FIELD - 1)
                    return -1;
                out[n++] = delim;
            } else {
                if (n >= TAR_XF_FIELD - 2)
                    return -1;
                out[n++] = '\\';
                out[n++] = s[*ip + 1];
            }
            *ip += 2;
            continue;
        }
        if (n >= TAR_XF_FIELD - 1)
            return -1;
        out[n++] = s[*ip];
        (*ip)++;
    }
    out[n] = '\0';
    if (s[*ip] != delim)
        return -1;
    (*ip)++;
    return 0;
}

static int tar_parse_transform(const char *s)
{
    if (s == NULL || s[0] != 's' || s[1] == '\0')
        return -1;
    if (tar_xf_n >= TAR_XF_MAX)
        return -1;
    char delim = s[1];
    if (delim == '\\' || delim == '\0')
        return -1;
    struct tar_xform *x = &tar_xfs[tar_xf_n];
    int i = 2;
    if (tar_xf_field(s, &i, delim, x->pat) != 0 || x->pat[0] == '\0')
        return -1;
    if (tar_xf_field(s, &i, delim, x->repl) != 0)
        return -1;
    x->global = 0;
    x->nth = 0;
    for (; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == 'g') {
            x->global = 1;
        } else if (c >= '0' && c <= '9') {
            int n = 0;
            while (s[i] >= '0' && s[i] <= '9') {
                n = n * 10 + (s[i] - '0');
                if (n > 999)
                    return -1;
                i++;
            }
            i--;
            if (n == 0)
                return -1;
            x->nth = n;
        } else {
            return -1;
        }
    }
    tar_xf_n++;
    return 0;
}

static int tar_xf_apply(const struct tar_xform *x, const char *in, char *out,
                        int cap)
{
    int len = (int)wc_strlen(in);
    int o = 0, pos = 0, from = 0, count = 0;
    for (;;) {
        if (from > len)
            break;
        int ms = 0, me = 0;
        int caps[10][2];
        if (!ur_bre_search_cap(in, x->pat, 0, from, &ms, &me, caps))
            break;
        count++;
        int do_rep;
        if (x->nth > 0)
            do_rep = x->global ? (count >= x->nth) : (count == x->nth);
        else
            do_rep = 1;
        if (!do_rep) {
            if (me == ms) {
                if (ms >= len)
                    break;
                from = ms + 1;
            } else {
                from = me;
            }
            continue;
        }
        while (pos < ms && o < cap - 1)
            out[o++] = in[pos++];
        const char *r = x->repl;
        while (*r != '\0') {
            if (*r == '&') {
                for (int k = ms; k < me && o < cap - 1; k++)
                    out[o++] = in[k];
                r++;
            } else if (*r == '\\' && r[1] >= '1' && r[1] <= '9') {
                int g = r[1] - '0';
                if (caps[g][0] >= 0 && caps[g][1] >= caps[g][0]) {
                    for (int k = caps[g][0];
                         k < caps[g][1] && o < cap - 1; k++)
                        out[o++] = in[k];
                }
                r += 2;
            } else if (*r == '\\' && r[1] != '\0') {
                r++;
                if (o < cap - 1)
                    out[o++] = *r;
                r++;
            } else {
                if (o < cap - 1)
                    out[o++] = *r;
                r++;
            }
        }
        pos = me;
        if (!x->global)
            break;
        if (me == ms) {
            if (pos < len) {
                if (o < cap - 1)
                    out[o++] = in[pos++];
            } else {
                break;
            }
        }
        from = pos;
    }
    while (pos < len && o < cap - 1)
        out[o++] = in[pos++];
    out[o] = '\0';
    return o < cap ? 0 : -1;
}

static int tar_transform_name(const char *in, char *out)
{
    char a[TAR_PATH_MAX], b[TAR_PATH_MAX];
    int n = (int)wc_strlen(in);
    if (n >= TAR_PATH_MAX)
        return -1;
    if (tar_xf_n == 0) {
        for (int i = 0; i <= n; i++)
            out[i] = in[i];
        return 0;
    }
    for (int i = 0; i <= n; i++)
        a[i] = in[i];
    for (int k = 0; k < tar_xf_n; k++) {
        if (tar_xf_apply(&tar_xfs[k], a, b, TAR_PATH_MAX) != 0)
            return -1;
        int m = (int)wc_strlen(b);
        for (int i = 0; i <= m; i++)
            a[i] = b[i];
    }
    int m = (int)wc_strlen(a);
    for (int i = 0; i <= m; i++)
        out[i] = a[i];
    return 0;
}

/* Strip N leading components; -1 when the entry has N components or less. */
static int tar_strip_name(const char *in, int n, char *out)
{
    const char *p = in;
    for (int i = 0; i < n; i++) {
        while (*p != '\0' && *p != '/')
            p++;
        if (*p != '/')
            return -1;
        p++;
        while (*p == '/')
            p++;
        if (*p == '\0')
            return -1;
    }
    int k = 0;
    for (; p[k] != '\0' && k < TAR_PATH_MAX - 1; k++)
        out[k] = p[k];
    out[k] = '\0';
    return 0;
}

/* Apply --transform then --strip-components to an already safe name.
 * Returns 0 with out set, 1 when stripping removes the whole entry, and -1
 * when the transformed name is unsafe or too long. */
static int tar_map_name(const char *safe, char *out)
{
    char xname[TAR_PATH_MAX], final[TAR_PATH_MAX];
    if (tar_transform_name(safe, xname) != 0 ||
        tar_safe_name(xname, final, (int)sizeof final) != 0)
        return -1;
    if (tar_strip_components > 0) {
        char stripped[TAR_PATH_MAX];
        if (tar_strip_name(final, tar_strip_components, stripped) != 0)
            return 1;
        int q = 0;
        for (; stripped[q] != '\0'; q++)
            final[q] = stripped[q];
        final[q] = '\0';
    }
    int q = 0;
    for (; final[q] != '\0'; q++)
        out[q] = final[q];
    out[q] = '\0';
    return 0;
}

static const char *tar_long_opt(int argc, char **argv, int *ip,
                                const char *name,
                        int *is_opt)
{
    const char *a = argv[*ip];
    int n = (int)wc_strlen(name);
    if (a[0] != '-' || a[1] != '-')
        return NULL;
    for (int k = 0; k < n; k++)
        if (a[2 + k] != name[k])
            return NULL;
    char c = a[2 + n];
    if (c != '\0' && c != '=')
        return NULL;
    *is_opt = 1;
    if (c == '=') {
        (*ip)++;
        return a + 2 + n + 1;
    }
    if (*ip + 1 >= argc)
        return NULL;
    *ip += 2;
    return argv[*ip - 1];
}

static int tar_all_digits(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return 0;
    for (; *s != '\0'; s++)
        if (*s < '0' || *s > '9')
            return 0;
    return 1;
}

static int tar_parse_id(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    if (!tar_all_digits(s))
        return -1;
    for (; *s != '\0'; s++) {
        v = v * 10UL + (unsigned long)(*s - '0');
        if (v > 0xFFFFFFFFUL)
            return -1;
    }
    *out = v;
    return 0;
}

static int tar_set_owner(const char *val, int is_group)
{
    if (val == NULL || val[0] == '\0')
        return -1;
    int colon = -1;
    int len = (int)wc_strlen(val);
    for (int k = 0; k < len; k++)
        if (val[k] == ':' && colon < 0)
            colon = k;
    int nl = colon >= 0 ? colon : len;
    if (colon >= 0) {
        unsigned long id = 0;
        if (tar_parse_id(val + colon + 1, &id) != 0)
            return -1;
        if (is_group) {
            tar_group_has_id = 1;
            tar_group_id = id;
        } else {
            tar_owner_has_id = 1;
            tar_owner_id = id;
        }
    } else if (tar_all_digits(val)) {
        unsigned long id = 0;
        if (tar_parse_id(val, &id) != 0)
            return -1;
        if (is_group) {
            tar_group_has_id = 1;
            tar_group_id = id;
        } else {
            tar_owner_has_id = 1;
            tar_owner_id = id;
        }
        nl = 0;
    }
    if (nl > 31)
        return -1;
    if (nl > 0) {
        char *dst = is_group ? tar_group_name : tar_owner_name;
        for (int k = 0; k < nl; k++)
            dst[k] = val[k];
        dst[nl] = '\0';
        if (is_group)
            tar_group_named = 1;
        else
            tar_owner_named = 1;
    }
    return 0;
}

static const char *tar_hdr_uname(void)
{
    if (tar_numeric_owner)
        return "";
    return tar_owner_named ? tar_owner_name : "root";
}

static const char *tar_hdr_gname(void)
{
    if (tar_numeric_owner)
        return "";
    return tar_group_named ? tar_group_name : "root";
}

/* Read patterns (kind 0: --exclude) or file names (kind 1: -T) one per line
 * from PATH; '-' reads standard input.  Blank lines are ignored. */
static int tar_read_lines(const char *path, int kind)
{
    long fd;
    int close_fd = 1;
    if (wc_streq(path, "-")) {
        fd = STDIN_FILENO;
        close_fd = 0;
    } else {
        fd = wc_open(path);
        if (fd < 0) {
            tar_err("cannot open '", path);
            return -1;
        }
    }
    char line[TAR_PATH_MAX + 1];
    int ln = 0;
    int rc = 0;
    for (;;) {
        char c;
        long r = wc_read(fd, &c, 1);
        if (r < 0) {
            rc = -1;
            break;
        }
        if (r == 0 || c == '\n') {
            if (r == 0 && ln == 0)
                break;
            while (ln > 0 && line[ln - 1] == '\r')
                ln--;
            line[ln] = '\0';
            if (ln > 0) {
                if (kind == 0) {
                    if (tar_add_exclude(line) != 0) {
                        tar_err("bad or too many --exclude patterns: ",
                                line);
                        rc = -1;
                        break;
                    }
                } else {
                    if (tar_files_n >= TAR_FILES_MAX) {
                        tar_err("too many -T files: ", line);
                        rc = -1;
                        break;
                    }
                    int k = 0;
                    for (; line[k] != '\0' && k < TAR_PATH_MAX - 1; k++)
                        tar_files[tar_files_n][k] = line[k];
                    tar_files[tar_files_n][k] = '\0';
                    tar_files_n++;
                }
            }
            ln = 0;
            if (r == 0)
                break;
            continue;
        }
        if (ln >= TAR_PATH_MAX) {
            tar_err("line too long in '", path);
            rc = -1;
            break;
        }
        line[ln++] = c;
    }
    if (close_fd)
        wc_close(fd);
    return rc;
}

static int tar_name_cmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* --occurrence=N: count entries by exact name and keep only the Nth. */
#define TAR_OCC_MAX 64
static char tar_occ_names[TAR_OCC_MAX][TAR_PATH_MAX];
static int tar_occ_counts[TAR_OCC_MAX];
static int tar_occ_n;

static void tar_occ_reset(void)
{
    tar_occ_n = 0;
}

static int tar_occ_ok(const char *name)
{
    if (tar_occurrence <= 0)
        return 1;
    for (int i = 0; i < tar_occ_n; i++) {
        if (tar_name_cmp(tar_occ_names[i], name) == 0) {
            tar_occ_counts[i]++;
            return tar_occ_counts[i] == tar_occurrence;
        }
    }
    if (tar_occ_n >= TAR_OCC_MAX)
        return 0;
    int n = 0;
    for (; name[n] != '\0' && n < TAR_PATH_MAX - 1; n++)
        tar_occ_names[tar_occ_n][n] = name[n];
    tar_occ_names[tar_occ_n][n] = '\0';
    tar_occ_counts[tar_occ_n] = 1;
    tar_occ_n++;
    return tar_occurrence == 1;
}

static int tar_trim_len(const char *s)
{
    int n = (int)wc_strlen(s);
    while (n > 1 && s[n - 1] == '/')
        n--;
    return n;
}

/* Wildcard match of a -T pattern against a member name or one of its
 * parent directories (a pattern that matches a directory selects its
 * children).  Trailing slashes are ignored on both sides. */
static int tar_wild_match(const char *pat, const char *name, int nlen)
{
    char p[TAR_PATH_MAX], nm[TAR_PATH_MAX];
    int pl = tar_trim_len(pat);
    if (pl <= 0 || pl >= TAR_PATH_MAX || nlen >= TAR_PATH_MAX)
        return 0;
    for (int i = 0; i < pl; i++)
        p[i] = pat[i];
    p[pl] = '\0';
    for (int i = 0; i < nlen; i++)
        nm[i] = name[i];
    nm[nlen] = '\0';
    if (tar_match_pattern(p, nm))
        return 1;
    for (int i = 0; i < nlen; i++) {
        if (nm[i] != '/' || i == 0)
            continue;
        nm[i] = '\0';
        int hit = tar_match_pattern(p, nm);
        nm[i] = '/';
        if (hit)
            return 1;
    }
    return 0;
}

/* -T filter for -t/-x/-r/--delete: entry matches a listed name or lies
 * below a listed directory.  With --wildcards the lines are patterns. */
static int tar_selected(const char *name)
{
    if (tar_files_n == 0)
        return 1;
    int nl = tar_trim_len(name);
    for (int i = 0; i < tar_files_n; i++) {
        const char *want = tar_files[i];
        if (tar_wildcards) {
            if (tar_wild_match(want, name, nl))
                return 1;
            continue;
        }
        int wl = tar_trim_len(want);
        int k = 0;
        while (k < nl && k < wl && name[k] == want[k])
            k++;
        if (k == nl && k == wl)
            return 1;
        if (nl > wl && k == wl && name[wl] == '/')
            return 1;
    }
    return 0;
}

static int tar_hdr_uid(unsigned fallback)
{
    return tar_owner_has_id ? (int)tar_owner_id : (int)fallback;
}

static int tar_hdr_gid(unsigned fallback)
{
    return tar_group_has_id ? (int)tar_group_id : (int)fallback;
}

#define TAR_HARDLINKS 64
struct tar_hl {
    unsigned long long ino;
    char name[TAR_PATH_MAX];
};
static struct tar_hl tar_hl[TAR_HARDLINKS];
static int tar_hl_n;

static const char *tar_hl_find(unsigned long long ino)
{
    for (int i = 0; i < tar_hl_n; i++)
        if (tar_hl[i].ino == ino)
            return tar_hl[i].name;
    return NULL;
}

static void tar_hl_add(unsigned long long ino, const char *name)
{
    if (tar_hl_n >= TAR_HARDLINKS)
        return;
    int n = 0;
    for (; name[n] != '\0' && n < TAR_PATH_MAX - 1; n++)
        tar_hl[tar_hl_n].name[n] = name[n];
    tar_hl[tar_hl_n].name[n] = '\0';
    tar_hl[tar_hl_n].ino = ino;
    tar_hl_n++;
}

/* ---- Extended headers: pax 'x' records and GNU 'L'/'K' long names ---- */
static int tar_write_padded(long fd, const char *data, unsigned long len)
{
    char blk[TAR_BLOCK];
    unsigned long off = 0;
    while (off < len) {
        unsigned long chunk = len - off;
        if (chunk > TAR_BLOCK)
            chunk = TAR_BLOCK;
        tar_zero(blk, TAR_BLOCK);
        for (unsigned long i = 0; i < chunk; i++)
            blk[i] = data[off + i];
        if (tar_write_block(fd, blk) < 0)
            return -1;
        off += chunk;
    }
    return 0;
}

static void tar_put_dec(char *out, unsigned long long v)
{
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10ULL));
        v /= 10ULL;
    } while (v > 0);
    for (int i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    out[n] = '\0';
}

static int tar_pax_add_record(char *buf, int cap, int *used,
                              const char *key, const char *val)
{
    int klen = (int)wc_strlen(key);
    int vlen = (int)wc_strlen(val);
    int body = klen + 1 + vlen + 1;
    int total = body + 1;
    for (;;) {
        int digits = 0, t = total;
        do {
            digits++;
            t /= 10;
        } while (t > 0);
        int next = body + digits + 1;
        if (next == total)
            break;
        total = next;
    }
    if (*used + total > cap)
        return -1;
    char num[16];
    int d = 0, t = total;
    while (t > 0) {
        num[d++] = (char)('0' + t % 10);
        t /= 10;
    }
    for (int i = d - 1; i >= 0; i--)
        buf[(*used)++] = num[i];
    buf[(*used)++] = ' ';
    for (int i = 0; i < klen; i++)
        buf[(*used)++] = key[i];
    buf[(*used)++] = '=';
    for (int i = 0; i < vlen; i++)
        buf[(*used)++] = val[i];
    buf[(*used)++] = '\n';
    return 0;
}

/* Emit a pax extended header (type 'x') with path, linkpath, size and mtime,
 * followed by the regular header is left to the caller. */
static int tar_write_pax(long fd, char *blk, const char *name,
                         const char *link, int has_link,
                         unsigned long long size, unsigned long long mtime,
                         const char *uname, const char *gname)
{
    char body[TAR_PATH_MAX * 3 + 128];
    char num[24];
    int used = 0;
    if (tar_pax_add_record(body, (int)sizeof body, &used, "path", name) != 0)
        return -1;
    if (has_link &&
        tar_pax_add_record(body, (int)sizeof body, &used, "linkpath", link)
            != 0)
        return -1;
    tar_put_dec(num, size);
    if (tar_pax_add_record(body, (int)sizeof body, &used, "size", num) != 0)
        return -1;
    tar_put_dec(num, mtime);
    if (tar_pax_add_record(body, (int)sizeof body, &used, "mtime", num) != 0)
        return -1;
    char hname[TAR_NAME_MAX + 1];
    int o = 0;
    const char *pfx = "PaxHeaders/";
    for (; pfx[o] != '\0' && o < TAR_NAME_MAX; o++)
        hname[o] = pfx[o];
    int start = 0;
    int nl = (int)wc_strlen(name);
    while (nl > 1 && name[nl - 1] == '/')
        nl--;
    for (int i = 0; i < nl; i++)
        if (name[i] == '/')
            start = i + 1;
    for (int i = start; i < nl && o < TAR_NAME_MAX; i++)
        hname[o++] = name[i];
    hname[o] = '\0';
    if (tar_make_header_ex(blk, hname, (unsigned long long)used, 0644, 'x',
                           NULL, mtime, 0, 0, uname, gname) < 0)
        return -1;
    if (tar_write_block(fd, blk) < 0)
        return -1;
    return tar_write_padded(fd, body, (unsigned long)used);
}

/* Emit a GNU long name ('L') or long link ('K') entry with a NUL-terminated
 * payload, like GNU tar's ././@LongLink. */
static int tar_write_gnu_long(long fd, char *blk, char type,
                              const char *value, unsigned long long mtime,
                              const char *uname, const char *gname)
{
    char buf[TAR_PATH_MAX];
    int n = 0;
    for (; value[n] != '\0' && n < TAR_PATH_MAX - 1; n++)
        buf[n] = value[n];
    buf[n++] = '\0';
    if (tar_make_header_ex(blk, "././@LongLink", (unsigned long long)n, 0,
                           type, NULL, mtime, 0, 0, uname, gname) < 0)
        return -1;
    if (tar_write_block(fd, blk) < 0)
        return -1;
    return tar_write_padded(fd, buf, (unsigned long)n);
}

/* Write one archive entry header using the selected format, preceded by pax
 * or GNU extended headers when needed.  Returns 0 on success, -1 on error or
 * when the name cannot be represented in the selected format. */
static int tar_write_entry(long fd, char *blk, const char *name,
                           unsigned long long size, unsigned mode, char type,
                           const char *link, unsigned long long mtime,
                           unsigned uid, unsigned gid,
                           const char *uname, const char *gname)
{
    char prefix[TAR_PREFIX_MAX + 1];
    char base[TAR_NAME_MAX + 1];
    char tmp[TAR_NAME_MAX + 1];
    int nlen = (int)wc_strlen(name);
    int llen = link != NULL ? (int)wc_strlen(link) : 0;
    int no_split = tar_split_name(name, prefix, base) != 0;

    if (tar_format == TAR_FMT_USTAR) {
        if (no_split || llen > TAR_NAME_MAX)
            return -1;
        if (tar_make_header_ex(blk, name, size, mode, type, link, mtime,
                               uid, gid, uname, gname) < 0)
            return -1;
        return tar_write_block(fd, blk);
    }
    if (tar_format == TAR_FMT_GNU) {
        if (nlen > TAR_NAME_MAX &&
            tar_write_gnu_long(fd, blk, 'L', name, mtime, uname, gname) != 0)
            return -1;
        if (link != NULL && llen > TAR_NAME_MAX &&
            tar_write_gnu_long(fd, blk, 'K', link, mtime, uname, gname) != 0)
            return -1;
        const char *hname = name;
        if (no_split || nlen > TAR_NAME_MAX) {
            tar_copy_field(tmp, TAR_NAME_MAX + 1, name, TAR_NAME_MAX);
            hname = tmp;
        }
        if (tar_make_header_ex(blk, hname, size, mode, type, link, mtime,
                               uid, gid, uname, gname) < 0)
            return -1;
        return tar_write_block(fd, blk);
    }
    int use_pax = tar_format == TAR_FMT_PAX || no_split ||
                  llen > TAR_NAME_MAX || size > 077777777777ULL ||
                  mtime > 077777777777ULL;
    if (use_pax) {
        if (tar_write_pax(fd, blk, name, link, link != NULL && llen > 0,
                          size, mtime, uname, gname) != 0)
            return -1;
        const char *hname = name;
        if (no_split || nlen > TAR_NAME_MAX) {
            tar_copy_field(tmp, TAR_NAME_MAX + 1, name, TAR_NAME_MAX);
            hname = tmp;
        }
        unsigned long long hsize = size <= 077777777777ULL ? size : 0;
        unsigned long long hmtime = mtime <= 077777777777ULL ? mtime : 0;
        if (tar_make_header_ex(blk, hname, hsize, mode, type, link, hmtime,
                               uid, gid, uname, gname) < 0)
            return -1;
        return tar_write_block(fd, blk);
    }
    if (tar_make_header_ex(blk, name, size, mode, type, link, mtime,
                           uid, gid, uname, gname) < 0)
        return -1;
    return tar_write_block(fd, blk);
}

static int tar_add_path(long outfd, const char *fspath, const char *arcname,
                        int verbose, int depth)
{
    struct wc_stat st;
    char blk[TAR_BLOCK];

    if (depth > TAR_MAX_DEPTH) {
        tar_err("directory nesting too deep: ", arcname);
        return -1;
    }
    if (wc_lstat(fspath, &st) != 0) {
        tar_err("cannot stat '", fspath);
        return -1;
    }
    char name[TAR_PATH_MAX];
    if (tar_safe_name(arcname, name, (int)sizeof name) != 0) {
        tar_err("unsafe or empty entry name '", arcname);
        return -1;
    }
    if (tar_is_excluded(name))
        return 0;
    char stored[TAR_PATH_MAX], tcheck[TAR_PATH_MAX];
    if (tar_transform_name(name, stored) != 0 ||
        tar_safe_name(stored, tcheck, (int)sizeof tcheck) != 0) {
        tar_err("unsafe or empty transformed name '", stored);
        return -1;
    }
    {
        int q = 0;
        for (; tcheck[q] != '\0'; q++)
            stored[q] = tcheck[q];
        stored[q] = '\0';
    }
    int is_link = (st.mode & WC_S_IFLNK) == WC_S_IFLNK ||
                  st.type == WC_ENTRY_LINK;
    int is_dir = st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0;
    unsigned mode = (unsigned)(st.mode & 0777u);
    if (mode == 0)
        mode = is_dir ? 0755u : 0644u;

    if (is_link) {
        char target[TAR_LINK_MAX];
        target[0] = '\0';
        long n = wc_readlink(fspath, target, TAR_LINK_MAX - 1);
        if (n < 0) {
            tar_err("cannot read link '", fspath);
            return -1;
        }
        if (n > TAR_LINK_MAX - 1)
            n = TAR_LINK_MAX - 1;
        target[n] = '\0';
        if (tar_write_entry(outfd, blk, stored, 0, 0777, '2', target,
                            st.mtime, (unsigned)tar_hdr_uid(st.uid),
                            (unsigned)tar_hdr_gid(st.gid),
                            tar_hdr_uname(), tar_hdr_gname()) < 0) {
            tar_err("name too long for ustar: ", stored);
            return -1;
        }
        if (verbose) {
            ut_write_all(STDOUT_FILENO, stored, wc_strlen(stored));
            ut_write_all(STDOUT_FILENO, "\n", 1);
        }
        return 0;
    }
    if (is_dir) {
        char dname[TAR_PATH_MAX];
        int l = (int)wc_strlen(stored);
        if (l >= TAR_PATH_MAX - 2) {
            tar_err("name too long for ustar: ", name);
            return -1;
        }
        for (int i = 0; i < l; i++)
            dname[i] = stored[i];
        dname[l] = '/';
        dname[l + 1] = '\0';
        if (tar_write_entry(outfd, blk, dname, 0, mode, '5', NULL, st.mtime,
                            (unsigned)tar_hdr_uid(st.uid),
                            (unsigned)tar_hdr_gid(st.gid),
                            tar_hdr_uname(), tar_hdr_gname()) < 0) {
            tar_err("name too long for ustar: ", stored);
            return -1;
        }
        if (verbose) {
            ut_write_all(STDOUT_FILENO, dname, wc_strlen(dname));
            ut_write_all(STDOUT_FILENO, "\n", 1);
        }
        /* Deterministic depth-first walk: children are visited in name order
         * whatever order readdir returns (overlayfs, tmpfs, host). */
        char prev[WC_NAME_MAX];
        int have_prev = 0;
        for (;;) {
            char best[WC_NAME_MAX];
            int found = 0;
            struct wc_dirent de;
            for (unsigned long idx = 0; idx < 512; idx++) {
                if (wc_readdir(fspath, idx, &de) != 0)
                    break;
                const char *cn = de.name;
                if (cn[0] == '\0' || wc_streq(cn, ".") ||
                    wc_streq(cn, ".."))
                    continue;
                if (have_prev && tar_name_cmp(cn, prev) <= 0)
                    continue;
                if (!found || tar_name_cmp(cn, best) < 0) {
                    int k = 0;
                    for (; cn[k] != '\0' && k < WC_NAME_MAX - 1; k++)
                        best[k] = cn[k];
                    best[k] = '\0';
                    found = 1;
                }
            }
            if (!found)
                break;
            int p = 0;
            for (; best[p] != '\0' && p < WC_NAME_MAX - 1; p++)
                prev[p] = best[p];
            prev[p] = '\0';
            have_prev = 1;
            char child_fs[TAR_PATH_MAX];
            char child_arc[TAR_PATH_MAX];
            tar_append_path(child_fs, (int)sizeof child_fs, fspath, best);
            if (tar_append_path(child_arc, (int)sizeof child_arc, name,
                                best) >= TAR_PATH_MAX - 1) {
                tar_err("path too long for ustar: ", child_arc);
                return -1;
            }
            if (tar_add_path(outfd, child_fs, child_arc, verbose,
                             depth + 1) != 0)
                return -1;
        }
        return 0;
    }
    /* Hard links (type '1'): the first archived name carries the data, the
     * next names share it through linkname.  linkname is 100 bytes max. */
    if (st.ino != 0 && st.nlink > 1) {
        const char *prev = tar_hl_find(st.ino);
        if (prev != NULL) {
            if (tar_write_entry(outfd, blk, stored, 0, mode, '1', prev,
                                st.mtime, (unsigned)tar_hdr_uid(st.uid),
                                (unsigned)tar_hdr_gid(st.gid),
                                tar_hdr_uname(), tar_hdr_gname()) < 0) {
                tar_err("name too long for ustar: ", stored);
                return -1;
            }
            if (verbose) {
                ut_write_all(STDOUT_FILENO, stored, wc_strlen(stored));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            return 0;
        }
        tar_hl_add(st.ino, stored);
    }
    if (tar_write_entry(outfd, blk, stored, (unsigned long long)st.size, mode,
                        '0', NULL, st.mtime, (unsigned)tar_hdr_uid(st.uid),
                        (unsigned)tar_hdr_gid(st.gid), tar_hdr_uname(),
                        tar_hdr_gname()) < 0) {
        tar_err("name too long for ustar: ", stored);
        return -1;
    }
    long fd = wc_open(fspath);
    if (fd < 0) {
        tar_err("cannot open '", fspath);
        return -1;
    }
    unsigned long long left = st.size;
    while (left > 0) {
        int chunk = left > TAR_BLOCK ? TAR_BLOCK : (int)left;
        tar_zero(blk, TAR_BLOCK);
        int got = 0;
        while (got < chunk) {
            long r = wc_read(fd, blk + got, (unsigned long)(chunk - got));
            if (r <= 0) {
                wc_close(fd);
                tar_err("short read in '", fspath);
                return -1;
            }
            got += (int)r;
        }
        if (tar_write_block(outfd, blk) < 0) {
            wc_close(fd);
            tar_err("write error", NULL);
            return -1;
        }
        left -= (unsigned long long)chunk;
    }
    wc_close(fd);
    if (verbose) {
        ut_write_all(STDOUT_FILENO, stored, wc_strlen(stored));
        ut_write_all(STDOUT_FILENO, "\n", 1);
    }
    return 0;
}

/* Create a directory and its missing parents, up to TAR_PATH_MAX (longer
 * than the generic ut_mkdir_p buffer so pax/GNU deep paths work). */
static int tar_mkdirs(const char *path)
{
    char tmp[TAR_PATH_MAX];
    int n = 0;
    for (int i = 0; path[i] != '\0' && n < TAR_PATH_MAX - 1; i++)
        tmp[n++] = path[i];
    tmp[n] = '\0';
    while (n > 1 && tmp[n - 1] == '/')
        tmp[--n] = '\0';
    if (n == 0)
        return -1;
    for (int i = 1; i < n; i++) {
        if (tmp[i] != '/')
            continue;
        tmp[i] = '\0';
        if (wc_mkdir(tmp, 0777) != 0 && !ut_is_dir(tmp)) {
            tmp[i] = '/';
            return -1;
        }
        tmp[i] = '/';
    }
    if (wc_mkdir(tmp, 0777) != 0 && !ut_is_dir(tmp))
        return -1;
    return 0;
}

static int tar_ensure_parent(const char *path)
{
    char tmp[TAR_PATH_MAX];
    int n = 0;
    for (int i = 0; path[i] != '\0' && n < TAR_PATH_MAX - 1; i++)
        tmp[n++] = path[i];
    tmp[n] = '\0';
    int last = -1;
    for (int i = n - 1; i >= 0; i--) {
        if (tmp[i] == '/') {
            last = i;
            break;
        }
    }
    if (last <= 0)
        return 0;
    tmp[last] = '\0';
    return tar_mkdirs(tmp);
}

static int tar_skip_data(long fd, unsigned long long size, char *blk)
{
    unsigned long long left = size;
    while (left > 0) {
        int rr = tar_read_block(fd, blk);
        if (rr != 1)
            return -1;
        int chunk = left > TAR_BLOCK ? TAR_BLOCK : (int)left;
        left -= (unsigned long long)chunk;
    }
    return 0;
}

/* Read an extended header payload up to cap bytes (the rest is still
 * consumed block by block from the archive). */
static int tar_pax_consume(long fd, unsigned long long size, char *buf,
                           int cap, char *blk)
{
    unsigned long long left = size;
    int got = 0;
    while (left > 0) {
        int rr = tar_read_block(fd, blk);
        if (rr != 1)
            return -1;
        int chunk = left > TAR_BLOCK ? TAR_BLOCK : (int)left;
        for (int i = 0; i < chunk && got < cap; i++)
            buf[got++] = blk[i];
        left -= (unsigned long long)chunk;
    }
    return got;
}

static void tar_meta_copy(char *dst, int cap, const char *src)
{
    int o = 0;
    for (; src[o] != '\0' && o < cap - 1; o++)
        dst[o] = src[o];
    dst[o] = '\0';
}

/* Pending extended metadata (pax 'x' local, GNU 'L'/'K' long names) that
 * applies to the next real entry; the global 'g' record keeps its mtime. */
struct tar_meta {
    int has_path;
    char path[TAR_PATH_MAX];
    int has_linkpath;
    char linkpath[TAR_LINK_MAX];
    int has_size;
    unsigned long long size;
    int has_mtime;
    unsigned long long mtime;
    int has_global_mtime;
    unsigned long long global_mtime;
};

/* Handle pax/global/GNU long headers.  Returns 1 when the header was
 * consumed (skip to the next block), 0 when *e is a real entry with pending
 * metadata applied, -1 on a truncated archive. */
static int tar_meta_header(long fd, struct tar_entry *e, struct tar_meta *m,
                           char *blk, unsigned long long *eff_mtime)
{
    if (e->type == 'x' || e->type == 'g') {
        char pax[4096];
        int pn = tar_pax_consume(fd, e->size, pax, (int)sizeof pax, blk);
        if (pn < 0)
            return -1;
        struct tar_pax_fields pf;
        tar_pax_parse(pax, pn, &pf);
        if (e->type == 'g') {
            if (pf.has_mtime) {
                m->has_global_mtime = 1;
                m->global_mtime = pf.mtime;
            }
        } else {
            if (pf.has_path) {
                tar_meta_copy(m->path, (int)sizeof m->path, pf.path);
                m->has_path = m->path[0] != '\0';
            }
            if (pf.has_linkpath) {
                tar_meta_copy(m->linkpath, (int)sizeof m->linkpath,
                              pf.linkpath);
                m->has_linkpath = 1;
            }
            if (pf.has_size) {
                m->has_size = 1;
                m->size = pf.size;
            }
            if (pf.has_mtime) {
                m->has_mtime = 1;
                m->mtime = pf.mtime;
            }
        }
        return 1;
    }
    if (e->type == 'L' || e->type == 'K') {
        char lbuf[TAR_PATH_MAX + 1];
        int ln = tar_pax_consume(fd, e->size, lbuf, TAR_PATH_MAX, blk);
        if (ln < 0)
            return -1;
        lbuf[ln < TAR_PATH_MAX ? ln : TAR_PATH_MAX] = '\0';
        if (e->type == 'L') {
            tar_meta_copy(m->path, (int)sizeof m->path, lbuf);
            m->has_path = m->path[0] != '\0';
        } else {
            tar_meta_copy(m->linkpath, (int)sizeof m->linkpath, lbuf);
            m->has_linkpath = 1;
        }
        return 1;
    }
    if (m->has_path) {
        tar_meta_copy(e->name, (int)sizeof e->name, m->path);
        m->has_path = 0;
    }
    if (m->has_linkpath) {
        tar_meta_copy(e->linkname, (int)sizeof e->linkname, m->linkpath);
        m->has_linkpath = 0;
    }
    if (m->has_size) {
        e->size = m->size;
        m->has_size = 0;
    }
    *eff_mtime = e->mtime;
    if (m->has_mtime) {
        *eff_mtime = m->mtime;
        m->has_mtime = 0;
    } else if (m->has_global_mtime) {
        *eff_mtime = m->global_mtime;
    }
    return 0;
}

static int tar_list(long fd, int verbose)
{
    char blk[TAR_BLOCK];
    struct tar_entry e;
    struct tar_meta meta;
    tar_zero((char *)&meta, (int)sizeof meta);

    for (;;) {
        int rr = tar_read_block(fd, blk);
        if (rr < 0) {
            tar_err("read error", NULL);
            return -1;
        }
        if (rr == 0)
            return 0;
        int pr = tar_parse_header(blk, &e);
        if (pr == 1)
            return 0;
        if (pr < 0) {
            tar_err("corrupt ustar header (checksum or magic)", NULL);
            return -1;
        }
        unsigned long long eff_mtime = 0;
        int mr = tar_meta_header(fd, &e, &meta, blk, &eff_mtime);
        if (mr < 0) {
            tar_err("truncated archive", NULL);
            return -1;
        }
        if (mr == 1)
            continue;
        char safe[TAR_PATH_MAX];
        if (tar_safe_name(e.name, safe, (int)sizeof safe) == 0 &&
            !tar_is_excluded(safe) && tar_selected(safe) &&
            tar_occ_ok(safe)) {
            char final[TAR_PATH_MAX];
            int map = tar_map_name(safe, final);
            if (map < 0) {
                tar_err("unsafe or empty transformed name '", safe);
                return -1;
            }
            if (map == 0) {
                char show[TAR_PATH_MAX];
                int sl = (int)wc_strlen(final);
                int el = (int)wc_strlen(e.name);
                int want_slash = el > 0 && e.name[el - 1] == '/';
                for (int i = 0; i < sl && i < TAR_PATH_MAX - 2; i++)
                    show[i] = final[i];
                if (sl < TAR_PATH_MAX - 1) {
                    if (want_slash && (sl == 0 || show[sl - 1] != '/'))
                        show[sl++] = '/';
                }
                show[sl] = '\0';
                if (verbose) {
                    char ms[11];
                    tar_mode_string(e.mode, e.type, ms);
                    ut_write_all(STDOUT_FILENO, ms, 10);
                    ut_write_all(STDOUT_FILENO, " ", 1);
                    wc_put_dec(STDOUT_FILENO, (unsigned long)e.size);
                    ut_write_all(STDOUT_FILENO, " ", 1);
                }
                ut_write_all(STDOUT_FILENO, show, wc_strlen(show));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
        }
        if (e.type == '0' || e.type == '\0') {
            if (tar_skip_data(fd, e.size, blk) < 0) {
                tar_err("truncated archive", NULL);
                return -1;
            }
        } else if (e.type != '5' && e.type != '2') {
            if (tar_skip_data(fd, e.size, blk) < 0) {
                tar_err("truncated archive", NULL);
                return -1;
            }
        }
    }
}

#define TAR_PENDING_DIRS 64
struct tar_pending_dir {
    char path[TAR_PATH_MAX];
    unsigned long long mtime;
};
static struct tar_pending_dir tar_pdir[TAR_PENDING_DIRS];
static int tar_pdir_n;

/* Restore the entry timestamp with utimensat (kernel resolution: seconds). */
static int tar_set_times(const char *path, unsigned long long mtime)
{
    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)mtime;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = (int64_t)mtime;
    ts[1].tv_nsec = 0;
    return (int)wc_utimensat(path, ts, 0);
}

/* Same for a symbolic link itself (does not follow it). */
static int tar_set_times_link(const char *path, unsigned long long mtime)
{
    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)mtime;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = (int64_t)mtime;
    ts[1].tv_nsec = 0;
    return (int)wc_utimensat(path, ts, WC_AT_SYMLINK_NOFOLLOW);
}

static void tar_pending_dir(const char *path, unsigned long long mtime)
{
    if (tar_pdir_n >= TAR_PENDING_DIRS) {
        (void)tar_set_times(path, mtime);
        return;
    }
    int n = 0;
    for (; path[n] != '\0' && n < TAR_PATH_MAX - 1; n++)
        tar_pdir[tar_pdir_n].path[n] = path[n];
    tar_pdir[tar_pdir_n].path[n] = '\0';
    tar_pdir[tar_pdir_n].mtime = mtime;
    tar_pdir_n++;
}

/* Apply directory dates after all children exist: creating a child updates
 * its parent's mtime.  Last entries (deepest paths) first. */
static void tar_pending_apply(void)
{
    for (int i = tar_pdir_n - 1; i >= 0; i--)
        (void)tar_set_times(tar_pdir[i].path, tar_pdir[i].mtime);
    tar_pdir_n = 0;
}

/* Ownership restore policy: --no-same-owner never touches owners,
 * --same-owner always tries (root succeeds, others fail silently), the
 * default tries only when the caller is root. */
static int tar_want_owner(void)
{
    if (tar_same_owner == 0)
        return 0;
    if (tar_same_owner == 1)
        return 1;
    return wc_getuid() == 0;
}

static long tar_own_uid(int ov_uid, const struct tar_entry *e)
{
    return ov_uid >= 0 ? (long)ov_uid : (long)e->uid;
}

static long tar_own_gid(int ov_gid, const struct tar_entry *e)
{
    return ov_gid >= 0 ? (long)ov_gid : (long)e->gid;
}

static int tar_extract(long fd, int verbose, int touch, int preserve)
{
    char blk[TAR_BLOCK];
    struct tar_entry e;
    struct tar_meta meta;
    unsigned long umask_bits = (unsigned long)wc_umask(-1) & 0777UL;

    tar_zero((char *)&meta, (int)sizeof meta);
    tar_pdir_n = 0;
    int ov_uid = tar_owner_has_id ? (int)tar_owner_id : -1;
    int ov_gid = tar_group_has_id ? (int)tar_group_id : -1;
    for (;;) {
        int rr = tar_read_block(fd, blk);
        if (rr < 0) {
            tar_err("read error", NULL);
            return -1;
        }
        if (rr == 0) {
            tar_pending_apply();
            return 0;
        }
        int pr = tar_parse_header(blk, &e);
        if (pr == 1) {
            tar_pending_apply();
            return 0;
        }
        if (pr < 0) {
            tar_err("corrupt ustar header (checksum or magic)", NULL);
            return -1;
        }
        unsigned long long eff_mtime = 0;
        int mr = tar_meta_header(fd, &e, &meta, blk, &eff_mtime);
        if (mr < 0) {
            tar_err("truncated archive", NULL);
            return -1;
        }
        if (mr == 1)
            continue;
        char safe[TAR_PATH_MAX];
        if (tar_safe_name(e.name, safe, (int)sizeof safe) != 0) {
            tar_err("unsafe entry name '", e.name);
            return -1;
        }
        if (tar_is_excluded(safe) || !tar_selected(safe) ||
            !tar_occ_ok(safe)) {
            if (tar_skip_data(fd, e.size, blk) < 0) {
                tar_err("truncated archive", NULL);
                return -1;
            }
            continue;
        }
        {
            char final[TAR_PATH_MAX];
            int map = tar_map_name(safe, final);
            if (map < 0) {
                tar_err("unsafe or empty transformed name '", safe);
                return -1;
            }
            if (map == 1) {
                if (tar_skip_data(fd, e.size, blk) < 0) {
                    tar_err("truncated archive", NULL);
                    return -1;
                }
                continue;
            }
            int q = 0;
            for (; final[q] != '\0'; q++)
                safe[q] = final[q];
            safe[q] = '\0';
        }
        int len = (int)wc_strlen(e.name);
        int is_dir = e.type == '5' ||
                     (e.type == '0' && len > 0 && e.name[len - 1] == '/');
        if (is_dir) {
            if (tar_mkdirs(safe) != 0) {
                tar_err("cannot create directory '", safe);
                return -1;
            }
            unsigned mode = e.mode & 0777u;
            if (mode == 0)
                mode = 0755u;
            if (!preserve)
                mode &= ~umask_bits;
            (void)wc_chmod(safe, (long)mode);
            /* restore the directory owner (root succeeds, user keeps his) */
            if (tar_want_owner())
                (void)wc_chown(safe, tar_own_uid(ov_uid, &e),
                               tar_own_gid(ov_gid, &e));
            if (!touch)
                tar_pending_dir(safe, eff_mtime);
            if (verbose) {
                ut_write_all(STDOUT_FILENO, safe, wc_strlen(safe));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            continue;
        }
        if (e.type == '2') {
            if (tar_ensure_parent(safe) != 0) {
                tar_err("cannot create parent of '", safe);
                return -1;
            }
            if (wc_symlink(e.linkname, safe) != 0) {
                tar_err("cannot create symlink '", safe);
                return -1;
            }
            /* restore the symlink owner itself (SYS_LCHOWN, no follow) */
            if (tar_want_owner())
                (void)wc_lchown(safe, tar_own_uid(ov_uid, &e),
                                tar_own_gid(ov_gid, &e));
            if (!touch)
                (void)tar_set_times_link(safe, eff_mtime);
            if (verbose) {
                ut_write_all(STDOUT_FILENO, safe, wc_strlen(safe));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            continue;
        }
        if (e.type == '1') {
            char target[TAR_PATH_MAX], tbase[TAR_PATH_MAX];
            char tx[TAR_PATH_MAX], tstrip[TAR_PATH_MAX];
            if (tar_safe_name(e.linkname, tbase, (int)sizeof tbase) != 0) {
                tar_err("unsafe hard link target '", e.linkname);
                return -1;
            }
            if (tar_transform_name(tbase, tx) != 0 ||
                tar_safe_name(tx, target, (int)sizeof target) != 0) {
                tar_err("unsafe hard link target '", e.linkname);
                return -1;
            }
            if (tar_strip_components > 0) {
                if (tar_strip_name(target, tar_strip_components,
                                   tstrip) != 0) {
                    /* Malformed hard link: its target has no name left
                     * after stripping, so skip the link, not the archive. */
                    if (tar_skip_data(fd, e.size, blk) < 0) {
                        tar_err("truncated archive", NULL);
                        return -1;
                    }
                    continue;
                }
                int q = 0;
                for (; tstrip[q] != '\0'; q++)
                    target[q] = tstrip[q];
                target[q] = '\0';
            }
            if (tar_ensure_parent(safe) != 0) {
                tar_err("cannot create parent of '", safe);
                return -1;
            }
            if (wc_link(target, safe) != 0) {
                tar_err("cannot create hard link '", safe);
                return -1;
            }
            if (tar_want_owner())
                (void)wc_chown(safe, tar_own_uid(ov_uid, &e),
                               tar_own_gid(ov_gid, &e));
            if (!touch)
                (void)tar_set_times(safe, eff_mtime);
            if (e.size > 0 && tar_skip_data(fd, e.size, blk) < 0) {
                tar_err("truncated archive", NULL);
                return -1;
            }
            if (verbose) {
                ut_write_all(STDOUT_FILENO, safe, wc_strlen(safe));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            continue;
        }
        if (e.type == '0') {
            if (tar_ensure_parent(safe) != 0) {
                tar_err("cannot create parent of '", safe);
                return -1;
            }
            long out = wc_open_flags(safe, WC_O_WRONLY | WC_O_CREAT |
                                           WC_O_TRUNC);
            if (out < 0) {
                tar_err("cannot create '", safe);
                return -1;
            }
            unsigned long long left = e.size;
            while (left > 0) {
                int br = tar_read_block(fd, blk);
                if (br != 1) {
                    wc_close(out);
                    tar_err("truncated archive", NULL);
                    return -1;
                }
                int chunk = left > TAR_BLOCK ? TAR_BLOCK : (int)left;
                if (ut_write_all(out, blk, chunk) != 0) {
                    wc_close(out);
                    tar_err("write error on '", safe);
                    return -1;
                }
                left -= (unsigned long long)chunk;
            }
            unsigned mode = e.mode & 0777u;
            if (mode == 0)
                mode = 0644u;
            /* -p restores the archived bits on the open descriptor with
             * fchmod; without -p the process umask masks the new file. */
            if (preserve) {
                (void)wc_fchmod(out, (long)(mode & 0777u));
                /* -p restores uid/gid on the open descriptor when root;
                 * an unprivileged caller keeps its own owner silently. */
                if (wc_getuid() == 0 && tar_want_owner())
                    (void)wc_fchown(out, tar_own_uid(ov_uid, &e),
                                    tar_own_gid(ov_gid, &e));
            }
            wc_close(out);
            if (!preserve)
                (void)wc_chmod(safe, (long)(mode & ~umask_bits));
            if (tar_want_owner())
                (void)wc_chown(safe, tar_own_uid(ov_uid, &e),
                               tar_own_gid(ov_gid, &e));
            if (!touch)
                (void)tar_set_times(safe, eff_mtime);
            if (verbose) {
                ut_write_all(STDOUT_FILENO, safe, wc_strlen(safe));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
            continue;
        }
        /* Hardlink/pax/other: skip its payload, report only in verbose. */
        if (tar_skip_data(fd, e.size, blk) < 0) {
            tar_err("truncated archive", NULL);
            return -1;
        }
        if (verbose) {
            tar_err("skipping unsupported entry '", e.name);
        }
    }
}

/* ---- -r/--append and --delete on a plain ustar archive (0.1.790) ---- */

/* Refuse gzip/bzip2/xz archives for -r/--delete, then rewind. */
static int tar_reject_compressed(long fd)
{
    unsigned char magic[6];
    long r = wc_read(fd, magic, sizeof magic);
    if (r < 0)
        return -1;
    if ((r >= 2 && magic[0] == 0x1f && magic[1] == 0x8b) ||
        (r >= 3 && magic[0] == 'B' && magic[1] == 'Z' && magic[2] == 'h') ||
        (r >= 6 && magic[0] == 0xFD && magic[1] == '7' && magic[2] == 'z' &&
         magic[3] == 'X' && magic[4] == 'Z' && magic[5] == 0x00)) {
        tar_err("cannot update a compressed archive", NULL);
        return -1;
    }
    if (wc_lseek(fd, 0, 0) != 0) {
        tar_err("cannot seek archive", NULL);
        return -1;
    }
    return 0;
}

/* Offset of the first end-of-archive block (or EOF) in a plain archive. */
static int tar_find_end(long fd, unsigned long long *end)
{
    char blk[TAR_BLOCK];
    struct tar_entry e;
    unsigned long long pos = 0;
    for (;;) {
        int rr = tar_read_block(fd, blk);
        if (rr < 0)
            return -1;
        if (rr == 0) {
            *end = pos;
            return 0;
        }
        int pr = tar_parse_header(blk, &e);
        if (pr == 1) {
            *end = pos;
            return 0;
        }
        if (pr < 0)
            return -1;
        pos += TAR_BLOCK;
        if (e.size > 0) {
            unsigned long long blocks =
                (e.size + TAR_BLOCK - 1) / TAR_BLOCK;
            if (tar_skip_data(fd, e.size, blk) < 0)
                return -1;
            pos += blocks * TAR_BLOCK;
        }
    }
}

static int tar_append(long fd, int argc, char **argv, int first, int verbose)
{
    unsigned long long end = 0;
    if (tar_reject_compressed(fd) != 0)
        return -1;
    if (tar_find_end(fd, &end) != 0) {
        tar_err("corrupt ustar header or truncated archive", NULL);
        return -1;
    }
    if (wc_lseek(fd, (long)end, 0) != (long)end) {
        tar_err("cannot seek archive", NULL);
        return -1;
    }
    int ok = 0;
    tar_hl_n = 0;
    for (int a = first; a < argc && ok == 0; a++) {
        if (tar_add_path(fd, argv[a], argv[a], verbose, 0) != 0)
            ok = -1;
    }
    for (int k = 0; ok == 0 && k < tar_files_n; k++) {
        if (tar_add_path(fd, tar_files[k], tar_files[k], verbose, 0) != 0)
            ok = -1;
    }
    if (ok == 0) {
        char zero[TAR_BLOCK];
        tar_zero(zero, TAR_BLOCK);
        if (tar_write_block(fd, zero) < 0 ||
            tar_write_block(fd, zero) < 0) {
            tar_err("write error", NULL);
            ok = -1;
        }
    }
    if (ok == 0) {
        long fin = wc_lseek(fd, 0, 1);
        if (fin < 0 || wc_ftruncate(fd, (unsigned long)fin) != 0) {
            tar_err("cannot truncate archive", NULL);
            ok = -1;
        }
    }
    return ok;
}

/* Rewrite the archive in place (buffer 1 MiB - 2 blocks), dropping the
 * entries selected by -T / positional names.  Extended headers stay with
 * their entry.  Two zero blocks terminate the result. */
static int tar_delete(long fd, int verbose)
{
    unsigned long cap = TAR_GZ_IN_MAX - 2 * TAR_BLOCK;
    int too_big = 0;
    if (tar_reject_compressed(fd) != 0)
        return -1;
    long n = tar_read_all(fd, tar_gz_in, cap, &too_big);
    if (n < 0) {
        tar_err(too_big ? "archive too large for --delete buffer"
                        : "read error", NULL);
        return -1;
    }
    unsigned long total = (unsigned long)n;
    if (total < TAR_BLOCK || total % TAR_BLOCK != 0) {
        tar_err("corrupt ustar archive", NULL);
        return -1;
    }
    unsigned long r = 0, w = 0;
    struct tar_meta meta;
    tar_zero((char *)&meta, (int)sizeof meta);
    while (r + TAR_BLOCK <= total) {
        const char *blk = (const char *)tar_gz_in + r;
        if (tar_is_zero(blk))
            break;
        struct tar_entry e;
        if (tar_parse_header(blk, &e) < 0) {
            tar_err("corrupt ustar header (checksum or magic)", NULL);
            return -1;
        }
        unsigned long payload =
            ((unsigned long)e.size + TAR_BLOCK - 1) / TAR_BLOCK * TAR_BLOCK;
        unsigned long group_start = r;
        unsigned long next = r + TAR_BLOCK + payload;
        if (next > total || next < r) {
            tar_err("truncated archive", NULL);
            return -1;
        }
        if (e.type == 'x' || e.type == 'g') {
            char pax[4096];
            unsigned long len = (unsigned long)e.size;
            if (len > sizeof pax)
                len = sizeof pax;
            for (unsigned long i = 0; i < len; i++)
                pax[i] = (char)tar_gz_in[r + TAR_BLOCK + i];
            struct tar_pax_fields pf;
            tar_pax_parse(pax, (int)len, &pf);
            if (e.type == 'g') {
                if (pf.has_mtime) {
                    meta.has_global_mtime = 1;
                    meta.global_mtime = pf.mtime;
                }
            } else {
                if (pf.has_path) {
                    tar_meta_copy(meta.path, (int)sizeof meta.path,
                                  pf.path);
                    meta.has_path = meta.path[0] != '\0';
                }
                if (pf.has_linkpath) {
                    tar_meta_copy(meta.linkpath, (int)sizeof meta.linkpath,
                                  pf.linkpath);
                    meta.has_linkpath = 1;
                }
                if (pf.has_size) {
                    meta.has_size = 1;
                    meta.size = pf.size;
                }
                if (pf.has_mtime) {
                    meta.has_mtime = 1;
                    meta.mtime = pf.mtime;
                }
            }
            r = next;
            continue;
        }
        if (e.type == 'L' || e.type == 'K') {
            char lbuf[TAR_PATH_MAX + 1];
            unsigned long len = (unsigned long)e.size;
            if (len > TAR_PATH_MAX)
                len = TAR_PATH_MAX;
            for (unsigned long i = 0; i < len; i++)
                lbuf[i] = (char)tar_gz_in[r + TAR_BLOCK + i];
            lbuf[len] = '\0';
            if (e.type == 'L') {
                tar_meta_copy(meta.path, (int)sizeof meta.path, lbuf);
                meta.has_path = meta.path[0] != '\0';
            } else {
                tar_meta_copy(meta.linkpath, (int)sizeof meta.linkpath,
                              lbuf);
                meta.has_linkpath = 1;
            }
            r = next;
            continue;
        }
        if (meta.has_path) {
            tar_meta_copy(e.name, (int)sizeof e.name, meta.path);
            meta.has_path = 0;
        }
        if (meta.has_linkpath) {
            tar_meta_copy(e.linkname, (int)sizeof e.linkname, meta.linkpath);
            meta.has_linkpath = 0;
        }
        if (meta.has_size) {
            e.size = meta.size;
            meta.has_size = 0;
        }
        meta.has_mtime = 0;
        char safe[TAR_PATH_MAX];
        int del = 0;
        if (tar_safe_name(e.name, safe, (int)sizeof safe) == 0 &&
            !tar_is_excluded(safe) && tar_selected(safe) &&
            tar_occ_ok(safe))
            del = 1;
        if (del) {
            if (verbose) {
                ut_write_all(STDOUT_FILENO, e.name, wc_strlen(e.name));
                ut_write_all(STDOUT_FILENO, "\n", 1);
            }
        } else {
            if (w != group_start) {
                for (unsigned long i = 0; i < next - group_start; i++)
                    tar_gz_in[w + i] = tar_gz_in[group_start + i];
            }
            w += next - group_start;
        }
        r = next;
    }
    tar_zero((char *)tar_gz_in + w, 2 * TAR_BLOCK);
    w += 2 * TAR_BLOCK;
    if (wc_lseek(fd, 0, 0) != 0) {
        tar_err("cannot seek archive", NULL);
        return -1;
    }
    if (tar_write_bytes(fd, tar_gz_in, w) != 0 ||
        wc_ftruncate(fd, (unsigned long)w) != 0) {
        tar_err("write error", NULL);
        return -1;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int mode = 0;                /* 'c', 't', 'x', 'r' or 'd' */
    int verbose = 0;
    int codec = TAR_CODEC_NONE; /* -z gzip, -j bzip2, -J xz, auto-detect */
    int touch = 0;              /* -m/--touch: keep extraction date */
    int preserve = 0;           /* -p: exact mode with fchmod */
    const char *archive = NULL;
    const char *cdir = NULL;
    int i = 1;

    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--gzip") || wc_streq(argv[i], "--gunzip") ||
            wc_streq(argv[i], "--ungzip")) {
            tar_set_codec(&codec, TAR_CODEC_GZIP);
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--bzip2") || wc_streq(argv[i], "--bunzip2")) {
            tar_set_codec(&codec, TAR_CODEC_BZIP2);
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--xz") || wc_streq(argv[i], "--unxz") ||
            wc_streq(argv[i], "--lzma2")) {
            tar_set_codec(&codec, TAR_CODEC_XZ);
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--touch")) {
            touch = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--append")) {
            mode = 'r';
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--delete")) {
            mode = 'd';
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--wildcards")) {
            tar_wildcards = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--no-wildcards")) {
            tar_wildcards = 0;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--same-owner")) {
            tar_same_owner = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--no-same-owner")) {
            tar_same_owner = 0;
            i++;
            continue;
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "occurrence",
                                           &is_opt);
            if (is_opt) {
                unsigned long n = 0;
                if (val == NULL || tar_parse_id(val, &n) != 0 || n == 0 ||
                    n > 99999) {
                    tar_err("bad --occurrence value: ",
                            val != NULL ? val : "");
                    wc_exit(2);
                }
                tar_occurrence = (int)n;
                continue;
            }
        }
        if (wc_streq(argv[i], "--preserve-permissions") ||
            wc_streq(argv[i], "--preserve")) {
            preserve = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--numeric-owner")) {
            tar_numeric_owner = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--exclude-backups")) {
            if (tar_add_exclude("*~") != 0 || tar_add_exclude(".#*") != 0 ||
                tar_add_exclude("#*#") != 0) {
                tar_err("too many --exclude patterns", NULL);
                wc_exit(2);
            }
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--exclude-vcs")) {
            if (tar_add_exclude(".git") != 0 || tar_add_exclude(".svn") != 0 ||
                tar_add_exclude(".hg") != 0) {
                tar_err("too many --exclude patterns", NULL);
                wc_exit(2);
            }
            i++;
            continue;
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "exclude", &is_opt);
            if (is_opt) {
                if (val == NULL) {
                    tar_err("option --exclude needs a pattern", NULL);
                    wc_exit(2);
                }
                if (tar_add_exclude(val) != 0) {
                    tar_err("bad or too many --exclude patterns: ", val);
                    wc_exit(2);
                }
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "exclude-from",
                                           &is_opt);
            if (is_opt) {
                if (val == NULL) {
                    tar_err("option --exclude-from needs a file", NULL);
                    wc_exit(2);
                }
                if (tar_xsrc_n >= TAR_SRC_MAX) {
                    tar_err("too many --exclude-from files", NULL);
                    wc_exit(2);
                }
                tar_xsrc[tar_xsrc_n++] = val;
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "owner", &is_opt);
            if (is_opt) {
                if (val == NULL || tar_set_owner(val, 0) != 0) {
                    tar_err("bad --owner value: ", val != NULL ? val : "");
                    wc_exit(2);
                }
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "group", &is_opt);
            if (is_opt) {
                if (val == NULL || tar_set_owner(val, 1) != 0) {
                    tar_err("bad --group value: ", val != NULL ? val : "");
                    wc_exit(2);
                }
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "format",
                                           &is_opt);
            if (is_opt) {
                if (val != NULL && wc_streq(val, "pax")) {
                    tar_format = TAR_FMT_PAX;
                } else if (val != NULL && wc_streq(val, "posix")) {
                    tar_format = TAR_FMT_PAX;
                } else if (val != NULL && wc_streq(val, "gnu")) {
                    tar_format = TAR_FMT_GNU;
                } else if (val != NULL && wc_streq(val, "ustar")) {
                    tar_format = TAR_FMT_USTAR;
                } else if (val != NULL && wc_streq(val, "auto")) {
                    tar_format = TAR_FMT_AUTO;
                } else {
                    tar_err("bad --format value: ",
                            val != NULL ? val : "");
                    wc_exit(2);
                }
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "transform",
                                           &is_opt);
            if (is_opt) {
                if (val == NULL || tar_parse_transform(val) != 0) {
                    tar_err("bad --transform expression: ",
                            val != NULL ? val : "");
                    wc_exit(2);
                }
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i,
                                           "strip-components", &is_opt);
            if (is_opt) {
                unsigned long n = 0;
                if (val == NULL || tar_parse_id(val, &n) != 0 || n > 999) {
                    tar_err("bad --strip-components value: ",
                            val != NULL ? val : "");
                    wc_exit(2);
                }
                tar_strip_components = (int)n;
                continue;
            }
        }
        {
            int is_opt = 0;
            const char *val = tar_long_opt(argc, argv, &i, "files-from",
                                           &is_opt);
            if (is_opt) {
                if (val == NULL) {
                    tar_err("option --files-from needs a file", NULL);
                    wc_exit(2);
                }
                if (tar_list_src_n >= TAR_SRC_MAX) {
                    tar_err("too many -T files", NULL);
                    wc_exit(2);
                }
                tar_list_src[tar_list_src_n++] = val;
                continue;
            }
        }
        const char *opt = argv[i];
        for (int k = 1; opt[k] != '\0'; k++) {
            char c = opt[k];
            if (c == 'c' || c == 't' || c == 'x' || c == 'r') {
                mode = c;
            } else if (c == 'v') {
                verbose = 1;
            } else if (c == 'z') {
                tar_set_codec(&codec, TAR_CODEC_GZIP);
            } else if (c == 'm') {
                touch = 1;
            } else if (c == 'p') {
                preserve = 1;
            } else if (c == 'j') {
                tar_set_codec(&codec, TAR_CODEC_BZIP2);
            } else if (c == 'J') {
                tar_set_codec(&codec, TAR_CODEC_XZ);
            } else if (c == 'f' || c == 'C' || c == 'X' || c == 'T') {
                const char *val = opt[k + 1] != '\0' ? &opt[k + 1] : NULL;
                if (val == NULL) {
                    if (i + 1 >= argc) {
                        if (c == 'f')
                            tar_err("option -f needs an archive", NULL);
                        else if (c == 'C')
                            tar_err("option -C needs a directory", NULL);
                        else if (c == 'X')
                            tar_err("option -X needs a file", NULL);
                        else
                            tar_err("option -T needs a file", NULL);
                        wc_exit(2);
                    }
                    val = argv[++i];
                }
                if (c == 'f') {
                    archive = val;
                } else if (c == 'C') {
                    cdir = val;
                } else if (c == 'X') {
                    if (tar_xsrc_n >= TAR_SRC_MAX) {
                        tar_err("too many --exclude-from files", NULL);
                        wc_exit(2);
                    }
                    tar_xsrc[tar_xsrc_n++] = val;
                } else {
                    if (tar_list_src_n >= TAR_SRC_MAX) {
                        tar_err("too many -T files", NULL);
                        wc_exit(2);
                    }
                    tar_list_src[tar_list_src_n++] = val;
                }
                break;
            } else {
                char bad[3];
                bad[0] = '-';
                bad[1] = c;
                bad[2] = '\0';
                tar_err("invalid option '", bad);
                wc_exit(2);
            }
        }
        i++;
    }

    if (mode == 0) {
        tar_err("one of -c, -t, -x, -r or --delete is required", NULL);
        wc_exit(2);
    }
    if (archive == NULL) {
        tar_err("option -f is required", NULL);
        wc_exit(2);
    }
    for (int k = 0; k < tar_xsrc_n; k++) {
        if (tar_read_lines(tar_xsrc[k], 0) != 0)
            wc_exit(2);
    }
    for (int k = 0; k < tar_list_src_n; k++) {
        if (wc_streq(tar_list_src[k], "-") && wc_streq(archive, "-") &&
            mode != 'c') {
            tar_err("-T - and -f - cannot both read standard input", NULL);
            wc_exit(2);
        }
        if (tar_read_lines(tar_list_src[k], 1) != 0)
            wc_exit(2);
    }
    if (mode == 'd') {
        for (; i < argc; i++) {
            if (tar_files_n >= TAR_FILES_MAX) {
                tar_err("too many names for --delete", NULL);
                wc_exit(2);
            }
            int k = 0;
            for (; argv[i][k] != '\0' && k < TAR_PATH_MAX - 1; k++)
                tar_files[tar_files_n][k] = argv[i][k];
            tar_files[tar_files_n][k] = '\0';
            tar_files_n++;
        }
        if (tar_files_n == 0) {
            tar_err("--delete needs at least one name", NULL);
            wc_exit(2);
        }
    }
    if (cdir != NULL && wc_chdir(cdir) != 0) {
        tar_err("cannot change to directory '", cdir);
        wc_exit(2);
    }

    int ok = 0;
    if (mode == 'r' || mode == 'd') {
        if (codec != TAR_CODEC_NONE) {
            tar_err("cannot update a compressed archive", NULL);
            wc_exit(2);
        }
        if (wc_streq(archive, "-")) {
            tar_err("-f - cannot be updated", NULL);
            wc_exit(2);
        }
        if (mode == 'r' && i >= argc && tar_files_n == 0) {
            tar_err("-r needs at least one file", NULL);
            wc_exit(2);
        }
        long fd = mode == 'r'
            ? wc_open_flags(archive, WC_O_RDWR | WC_O_CREAT)
            : wc_open_flags(archive, WC_O_RDWR);
        if (fd < 0) {
            tar_err("cannot open archive '", archive);
            wc_exit(2);
        }
        tar_occ_reset();
        ok = mode == 'r' ? tar_append(fd, argc, argv, i, verbose)
                         : tar_delete(fd, verbose);
        wc_close(fd);
    } else if (mode == 'c') {
        if (i >= argc && tar_files_n == 0) {
            tar_err("-c needs at least one file", NULL);
            wc_exit(2);
        }
        const char *outpath = codec != TAR_CODEC_NONE ? tar_tmp_path : archive;
        long fd;
        if (codec == TAR_CODEC_NONE && wc_streq(archive, "-")) {
            fd = STDOUT_FILENO;
        } else {
            fd = wc_open_flags(outpath, WC_O_WRONLY | WC_O_CREAT |
                                       WC_O_TRUNC);
            if (fd < 0) {
                tar_err("cannot create archive '", archive);
                wc_exit(2);
            }
        }
        ok = 0;
        tar_hl_n = 0;
        for (; i < argc; i++) {
            if (tar_add_path(fd, argv[i], argv[i], verbose, 0) != 0) {
                ok = -1;
                break;
            }
        }
        for (int k = 0; ok == 0 && k < tar_files_n; k++) {
            if (tar_add_path(fd, tar_files[k], tar_files[k], verbose, 0) != 0) {
                ok = -1;
                break;
            }
        }
        if (ok == 0) {
            char zero[TAR_BLOCK];
            tar_zero(zero, TAR_BLOCK);
            if (tar_write_block(fd, zero) < 0 ||
                tar_write_block(fd, zero) < 0) {
                tar_err("write error", NULL);
                ok = -1;
            }
        }
        if (fd != STDOUT_FILENO)
            wc_close(fd);
        if (codec != TAR_CODEC_NONE) {
            long in = wc_open(tar_tmp_path);
            int too_big = 0;
            long n = in < 0 ? -1 : tar_read_all(in, tar_gz_in, TAR_GZ_IN_MAX, &too_big);
            if (in >= 0) wc_close(in);
            wc_unlink(tar_tmp_path);
            if (ok == 0 && n < 0) {
                tar_err(too_big ? "archive too large for compression buffer"
                                : "cannot read temporary tar", NULL);
                ok = -1;
            }
            if (ok == 0 && n == 0) {
                tar_err("empty archive cannot be compressed", NULL);
                ok = -1;
            }
            if (ok == 0) {
                unsigned long outlen = 0;
                if (tar_compress_buf(codec, (unsigned long)n, &outlen) != 0) {
                    tar_err(tar_codec_name(codec), " compression failed");
                    ok = -1;
                } else {
                    long outfd;
                    if (wc_streq(archive, "-")) {
                        outfd = STDOUT_FILENO;
                    } else {
                        outfd = wc_open_flags(archive, WC_O_WRONLY | WC_O_CREAT |
                                                       WC_O_TRUNC);
                    }
                    if (outfd < 0) {
                        tar_err("cannot create archive '", archive);
                        ok = -1;
                    } else {
                        if (tar_write_bytes(outfd, tar_gz_out, outlen) != 0) {
                            tar_err("write error", NULL);
                            ok = -1;
                        }
                        if (outfd != STDOUT_FILENO)
                            wc_close(outfd);
                    }
                }
            }
        }
    } else {
        long fd;
        int spooled = 0;
        int gz_buffered = 0;
        unsigned long gz_n = 0;
        if (wc_streq(archive, "-")) {
            if (!wc_stdin_piped()) {
                tar_err("- is stdin, and stdin here is the keyboard", NULL);
                wc_exit(2);
            }
            fd = STDIN_FILENO;
        } else {
            fd = wc_open(archive);
            if (fd < 0) {
                tar_err("cannot open archive '", archive);
                wc_exit(2);
            }
        }
        /* Auto-detection des magics quand aucune compression n'est demandee :
         * gzip 1f 8b, bzip2 "BZh", xz FD 37 7A 58 5A 00. */
        if (codec == TAR_CODEC_NONE) {
            unsigned char magic[6];
            int got = 0;
            while (got < 6) {
                long r = wc_read(fd, magic + got, (unsigned long)(6 - got));
                if (r <= 0)
                    break;
                got += (int)r;
            }
            int det = TAR_CODEC_NONE;
            if (got >= 2 && magic[0] == 0x1f && magic[1] == 0x8b)
                det = TAR_CODEC_GZIP;
            else if (got >= 3 && magic[0] == 'B' && magic[1] == 'Z' &&
                     magic[2] == 'h')
                det = TAR_CODEC_BZIP2;
            else if (got >= 6 && magic[0] == 0xFD && magic[1] == '7' &&
                     magic[2] == 'z' && magic[3] == 'X' && magic[4] == 'Z' &&
                     magic[5] == 0x00)
                det = TAR_CODEC_XZ;
            if (det != TAR_CODEC_NONE) {
                codec = det;
                gz_buffered = 1;
                for (int k = 0; k < got; k++)
                    tar_gz_in[k] = magic[k];
                gz_n = (unsigned long)got;
                while (gz_n < TAR_GZ_IN_MAX) {
                    long r = wc_read(fd, tar_gz_in + gz_n,
                                     TAR_GZ_IN_MAX - gz_n);
                    if (r < 0) {
                        tar_err("read error", NULL);
                        wc_exit(2);
                    }
                    if (r == 0)
                        break;
                    gz_n += (unsigned long)r;
                }
                if (gz_n >= TAR_GZ_IN_MAX) {
                    unsigned char probe;
                    if (wc_read(fd, &probe, 1) > 0) {
                        tar_err("compressed archive too large for 1 MiB buffer",
                                NULL);
                        wc_exit(2);
                    }
                }
            } else {
                /* Pas compresse : rembobine un fichier, recopie un tube. */
                if (fd != STDIN_FILENO && wc_lseek(fd, 0, 0) == 0) {
                    /* rewound in place */
                } else if (got > 0) {
                    long tf = wc_open_flags(tar_tmp_in, WC_O_WRONLY |
                                            WC_O_CREAT | WC_O_TRUNC);
                    if (tf < 0) {
                        tar_err("cannot write temporary tar", NULL);
                        wc_exit(2);
                    }
                    int werr = tar_write_bytes(tf, magic, (unsigned long)got);
                    unsigned char chunk[512];
                    while (werr == 0) {
                        long r = wc_read(fd, chunk, (unsigned long)sizeof chunk);
                        if (r < 0) {
                            werr = -1;
                            break;
                        }
                        if (r == 0)
                            break;
                        if (tar_write_bytes(tf, chunk, (unsigned long)r) != 0) {
                            werr = -1;
                            break;
                        }
                    }
                    wc_close(tf);
                    if (fd != STDIN_FILENO)
                        wc_close(fd);
                    if (werr != 0) {
                        wc_unlink(tar_tmp_in);
                        tar_err("write error", NULL);
                        wc_exit(2);
                    }
                    fd = wc_open(tar_tmp_in);
                    if (fd < 0) {
                        wc_unlink(tar_tmp_in);
                        tar_err("cannot reopen temporary tar", NULL);
                        wc_exit(2);
                    }
                    spooled = 1;
                }
            }
        }
        if (codec != TAR_CODEC_NONE) {
            if (!gz_buffered) {
                int too_big = 0;
                long n = tar_read_all(fd, tar_gz_in, TAR_GZ_IN_MAX,
                                      &too_big);
                if (n < 0) {
                    if (fd != STDIN_FILENO)
                        wc_close(fd);
                    tar_err(too_big ? "compressed archive too large for 1 MiB buffer"
                                    : "read error", NULL);
                    wc_exit(2);
                }
                gz_n = (unsigned long)n;
            }
            if (fd != STDIN_FILENO)
                wc_close(fd);
            if (tar_decompress_to_tmp(codec, gz_n) != 0) {
                wc_unlink(tar_tmp_path);
                tar_err(tar_codec_name(codec), " decompression failed");
                wc_exit(2);
            }
            fd = wc_open(tar_tmp_path);
            if (fd < 0) {
                wc_unlink(tar_tmp_path);
                tar_err("cannot reopen temporary tar", NULL);
                wc_exit(2);
            }
        }
        tar_occ_reset();
        ok = mode == 't' ? tar_list(fd, verbose)
                         : tar_extract(fd, verbose, touch, preserve);
        if (fd != STDIN_FILENO)
            wc_close(fd);
        if (codec != TAR_CODEC_NONE)
            wc_unlink(tar_tmp_path);
        if (spooled)
            wc_unlink(tar_tmp_in);
    }
    wc_exit(ok == 0 ? 0 : 2);
}
