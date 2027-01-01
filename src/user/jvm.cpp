/* WindClone — /bin/java : machine Java libre maison (lot 7, C++).
 *
 * A small class-file + JAR interpreter written from scratch for WindClone.
 * It reads real .jar archives produced by javac/jar (ZIP central directory,
 * STORED and DEFLATED entries via src/user/inflate.h), parses the class file
 * constant pool and Code attributes, and interprets the integer/control-flow
 * subset of the JVM bytecode. Native support is deliberately narrow:
 *   - java/lang/System.out (getstatic)
 *   - java/io/PrintStream.print/println (String, int, char, empty)
 *   - java/lang/StringBuilder.<init>/append(String|int)/toString
 *   - java/lang/String.length()
 * plus invokestatic to methods of the main class, so Java tools can use helper
 * methods, loops, branches and static calls.
 *
 * Since 0.1.827 the runtime also covers static fields (with ConstantValue),
 * switch/lookupswitch, primitive and reference arrays, String.equals/charAt/
 * substring/toUpperCase/toLowerCase/isEmpty/indexOf/startsWith/endsWith/
 * concat/valueOf, StringBuilder.append(char|boolean|long), Integer.parseInt/
 * toString, Math.abs/min/max, System.err, System.exit, ifnull/ifnonnull,
 * instanceof and the int narrowing/widening casts.
 *
 * Since 0.1.869 the base runtime classes are covered too: StringBuilder
 * reverse/charAt/length, String trim/replace/equalsIgnoreCase/lastIndexOf/
 * compareTo/toCharArray/valueOf(long), Character isDigit/isLetter/isUpper/
 * isLower/isWhitespace/toUpperCase/toLowerCase, Integer.toHexString,
 * Long.parseLong/toString, Math long abs/min/max and floorDiv, and
 * System.arraycopy.
 *
 * Usage: java -jar <fichier.jar> [args...]
 *        java -version
 *
 * SPDX-License-Identifier: MIT
 */
#ifdef WC_HOST
#include <cstdio>
#include <cstring>
#else
#include "wcuser.h"
#include "cxx/runtime.hpp"
#endif
#include "inflate.h"

namespace {

static bool failed;
static const char *errmsg = "erreur inconnue";

static void fail(const char *msg)
{
    if (!failed) {
        failed = true;
        errmsg = msg;
    }
}

static long long out_write(int fd, const char *p, unsigned long n)
{
#ifdef WC_HOST
    FILE *f = fd == 2 ? stderr : stdout;
    return (long long)fwrite(p, 1, n, f);
#else
    return wc_write(fd, p, n);
#endif
}

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static bool str_starts(const char *p, unsigned n, const char *lit)
{
    unsigned i = 0;
    while (lit[i]) {
        if (i >= n || p[i] != lit[i]) return false;
        i++;
    }
    return true;
}

static bool str_eq(const char *p, unsigned n, const char *lit)
{
    unsigned ln = slen(lit);
    if (n != ln) return false;
    for (unsigned i = 0; i < n; i++)
        if (p[i] != lit[i]) return false;
    return true;
}

/* ---- class file model ---- */
struct CPEntry {
    unsigned char tag;
    int a, b;
    long long num;
    const char *utf;
    unsigned len;
};

struct Method {
    const char *name;
    unsigned name_len;
    const char *desc;
    unsigned desc_len;
    unsigned char *code;
    unsigned code_len;
    unsigned max_locals;
};

struct BootArg {
    int nargs;
    int args_idx[16];
};

struct StrVal;

struct Field {
    const char *name;
    unsigned name_len;
    const char *desc;
    unsigned desc_len;
    int is_static;
    int has_const;
    long long val;
    const char *cstr;
    unsigned cstr_len;
    StrVal *sval;
};

struct JClass {
    CPEntry cp[256];
    int cp_n;
    Method methods[64];
    int m_n;
    Field fields[32];
    int f_n;
    BootArg boot[16];
    int boot_n;
    char name[128];
    unsigned name_len;
};

static JClass cls;
static unsigned char class_buf[131072];

static int u1_at(const unsigned char *p, unsigned off, unsigned n)
{
    if (off + 1 > n) { fail("classfile tronque"); return 0; }
    return p[off];
}

static int u2_at(const unsigned char *p, unsigned off, unsigned n)
{
    if (off + 2 > n) { fail("classfile tronque"); return 0; }
    return (p[off] << 8) | p[off + 1];
}

static unsigned u4_at(const unsigned char *p, unsigned off, unsigned n)
{
    if (off + 4 > n) { fail("classfile tronque"); return 0; }
    return ((unsigned)p[off] << 24) | ((unsigned)p[off + 1] << 16) |
           ((unsigned)p[off + 2] << 8) | (unsigned)p[off + 3];
}

static bool cp_utf(int idx, const char **p, unsigned *len)
{
    if (idx <= 0 || idx >= cls.cp_n || cls.cp[idx].tag != 1) {
        fail("constant pool: Utf8 attendu");
        return false;
    }
    *p = cls.cp[idx].utf;
    *len = cls.cp[idx].len;
    return true;
}

static bool cp_class_name(int idx, const char **p, unsigned *len)
{
    if (idx <= 0 || idx >= cls.cp_n || cls.cp[idx].tag != 7) {
        fail("constant pool: Class attendu");
        return false;
    }
    return cp_utf(cls.cp[idx].a, p, len);
}

static bool cp_ref(int refidx, const char **cname, unsigned *clen,
                   const char **name, unsigned *nlen,
                   const char **desc, unsigned *dlen)
{
    if (refidx <= 0 || refidx >= cls.cp_n) { fail("ref CP invalide"); return false; }
    int tag = cls.cp[refidx].tag;
    if (tag != 10 && tag != 11 && tag != 9) { fail("Methodref/Fieldref attendu"); return false; }
    int ci = cls.cp[refidx].a;
    int nti = cls.cp[refidx].b;
    if (nti <= 0 || nti >= cls.cp_n || cls.cp[nti].tag != 12) {
        fail("NameAndType attendu");
        return false;
    }
    if (!cp_class_name(ci, cname, clen)) return false;
    if (!cp_utf(cls.cp[nti].a, name, nlen)) return false;
    if (!cp_utf(cls.cp[nti].b, desc, dlen)) return false;
    return true;
}

static bool parse_class(const unsigned char *src, unsigned n)
{
    if (n < 10 || u4_at(src, 0, n) != 0xCAFEBABEu) { fail("classfile: magie invalide"); return false; }
    cls.cp_n = 1;
    for (int i = 0; i < 256; i++) cls.cp[i].tag = 0;
    unsigned off = 8; /* magic + minor + major */
    int cpc = u2_at(src, off, n);
    off += 2;
    for (int i = 1; i < cpc; i++) {
        if (i >= 255) { fail("constant pool trop grand"); return false; }
        if (off >= n) { fail("classfile tronque"); return false; }
        unsigned char tag = src[off++];
        CPEntry &e = cls.cp[i];
        e.tag = tag;
        if (tag == 1) {
            int len = u2_at(src, off, n);
            off += 2;
            if (off + (unsigned)len > n) { fail("classfile: Utf8 tronque"); return false; }
            e.utf = (const char *)(src + off);
            e.len = (unsigned)len;
            off += (unsigned)len;
        } else if (tag == 3) {
            e.num = (int)u4_at(src, off, n);
            off += 4;
        } else if (tag == 4) {
            off += 4;
        } else if (tag == 5 || tag == 6) {
            if (off + 8 > n) { fail("classfile tronque"); return false; }
            e.num = 0;
            for (int k = 0; k < 8; k++) e.num = (e.num << 8) | src[off + k];
            off += 8;
            i++;
        } else if (tag == 7 || tag == 8 || tag == 16 || tag == 19 || tag == 20) {
            e.a = u2_at(src, off, n);
            off += 2;
        } else if (tag == 9 || tag == 10 || tag == 11 || tag == 12 || tag == 17 || tag == 18) {
            e.a = u2_at(src, off, n);
            e.b = u2_at(src, off + 2, n);
            off += 4;
        } else if (tag == 15) {
            e.a = u1_at(src, off, n);
            e.b = u2_at(src, off + 1, n);
            off += 3;
        } else {
            fail("constant pool: tag inconnu");
            return false;
        }
        cls.cp_n = i + 1;
    }
    if (failed) return false;
    off += 2; /* access_flags */
    int this_idx = u2_at(src, off, n);
    off += 2;
    const char *nm = 0;
    unsigned nl = 0;
    if (!cp_class_name(this_idx, &nm, &nl)) return false;
    if (nl >= sizeof cls.name) nl = sizeof cls.name - 1;
    for (unsigned i = 0; i < nl; i++) cls.name[i] = nm[i];
    cls.name[nl] = 0;
    cls.name_len = nl;
    off += 2; /* super_class */
    int ifaces = u2_at(src, off, n);
    off += 2 + (unsigned)ifaces * 2;
    int fields = u2_at(src, off, n);
    off += 2;
    cls.f_n = 0;
    for (int f = 0; f < fields; f++) {
        if (off + 8 > n) { fail("classfile tronque"); return false; }
        int facc = u2_at(src, off, n);
        int fni = u2_at(src, off + 2, n);
        int fdi = u2_at(src, off + 4, n);
        int ac = u2_at(src, off + 6, n);
        off += 8;
        const char *fn = 0, *fd = 0;
        unsigned fnl = 0, fdl = 0;
        if (!cp_utf(fni, &fn, &fnl) || !cp_utf(fdi, &fd, &fdl)) return false;
        Field fld;
        fld.name = fn; fld.name_len = fnl;
        fld.desc = fd; fld.desc_len = fdl;
        fld.is_static = (facc & 8) != 0;
        fld.has_const = 0; fld.val = 0; fld.cstr = 0; fld.cstr_len = 0; fld.sval = 0;
        for (int a = 0; a < ac; a++) {
            int an = u2_at(src, off, n);
            unsigned al = u4_at(src, off + 2, n);
            off += 6;
            const char *ap = 0;
            unsigned apl = 0;
            if (cp_utf(an, &ap, &apl) && str_eq(ap, apl, "ConstantValue") && al == 2) {
                int ci = u2_at(src, off, n);
                if (ci > 0 && ci < cls.cp_n) {
                    if (cls.cp[ci].tag == 3) { fld.val = (int)cls.cp[ci].num; fld.has_const = 1; }
                    else if (cls.cp[ci].tag == 8) {
                        const char *sp = 0; unsigned spl = 0;
                        if (cp_utf(cls.cp[ci].a, &sp, &spl)) {
                            fld.cstr = sp; fld.cstr_len = spl; fld.has_const = 1;
                        }
                    }
                }
            }
            off += al;
        }
        if (fld.is_static && cls.f_n < 32) cls.fields[cls.f_n++] = fld;
    }
    int methods = u2_at(src, off, n);
    off += 2;
    cls.m_n = 0;
    for (int m = 0; m < methods; m++) {
        if (off + 8 > n) { fail("classfile tronque"); return false; }
        int ni = u2_at(src, off + 2, n);
        int di = u2_at(src, off + 4, n);
        int ac = u2_at(src, off + 6, n);
        off += 8;
        const char *mn = 0, *md = 0;
        unsigned mnl = 0, mdl = 0;
        if (!cp_utf(ni, &mn, &mnl) || !cp_utf(di, &md, &mdl)) return false;
        Method meth;
        meth.name = mn; meth.name_len = mnl;
        meth.desc = md; meth.desc_len = mdl;
        meth.code = 0; meth.code_len = 0; meth.max_locals = 0;
        for (int a = 0; a < ac; a++) {
            int an = u2_at(src, off, n);
            unsigned al = u4_at(src, off + 2, n);
            off += 6;
            const char *ap = 0;
            unsigned apl = 0;
            if (cp_utf(an, &ap, &apl) && str_eq(ap, apl, "Code") && al >= 8) {
                meth.max_locals = (unsigned)u2_at(src, off + 2, n);
                unsigned cl = u4_at(src, off + 4, n);
                if (cl > al) { fail("Code tronque"); return false; }
                meth.code = (unsigned char *)(src + off + 8);
                meth.code_len = cl;
            }
            off += al;
        }
        if (meth.code && cls.m_n < 64) cls.methods[cls.m_n++] = meth;
    }
    cls.boot_n = 0;
    int cattrs = u2_at(src, off, n);
    off += 2;
    for (int a = 0; a < cattrs; a++) {
        int an = u2_at(src, off, n);
        unsigned al = u4_at(src, off + 2, n);
        off += 6;
        const char *ap = 0;
        unsigned apl = 0;
        if (cp_utf(an, &ap, &apl) && str_eq(ap, apl, "BootstrapMethods")) {
            unsigned p = off;
            int nb = u2_at(src, p, n);
            p += 2;
            for (int b = 0; b < nb && b < 16 && p < off + al; b++) {
                p += 2; /* bootstrap_method_ref */
                int na = u2_at(src, p, n);
                p += 2;
                BootArg &ba = cls.boot[cls.boot_n++];
                ba.nargs = 0;
                for (int k = 0; k < na && k < 16; k++) ba.args_idx[ba.nargs++] = u2_at(src, p + (unsigned)k * 2, n);
                p += (unsigned)na * 2;
            }
        }
        off += al;
    }
    (void)u1_at;
    return !failed;
}

/* ---- ZIP / JAR ---- */
static unsigned char jar_buf[262144];
static unsigned char meta_buf[8192];

static unsigned read_file(const char *path, unsigned char *buf, unsigned cap)
{
#ifdef WC_HOST
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned long n = (unsigned long)fread(buf, 1, cap, f);
    fclose(f);
    return (unsigned)n;
#else
    long fd = wc_open(path);
    if (fd < 0) return 0;
    unsigned n = 0;
    while (n < cap) {
        long r = wc_read(fd, buf + n, cap - n);
        if (r <= 0) break;
        n += (unsigned)r;
    }
    wc_close(fd);
    return n;
#endif
}

/* Extract one entry by name from the ZIP central directory. */
static bool jar_extract(const unsigned char *jar, unsigned n, const char *want,
                        unsigned char *out, unsigned cap, unsigned *out_n)
{
    if (n < 22) return false;
    long eocd = -1;
    unsigned lim = n > 65536 ? n - 65536 : 0;
    for (long i = (long)n - 22; i >= (long)lim; i--) {
        if (jar[i] == 0x50 && jar[i + 1] == 0x4b && jar[i + 2] == 0x05 && jar[i + 3] == 0x06) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) return false;
    unsigned cd_n = (unsigned)jar[eocd + 10] | ((unsigned)jar[eocd + 11] << 8);
    unsigned cd_off = (unsigned)jar[eocd + 16] | ((unsigned)jar[eocd + 17] << 8) |
                      ((unsigned)jar[eocd + 18] << 16) | ((unsigned)jar[eocd + 19] << 24);
    unsigned wl = slen(want);
    unsigned p = cd_off;
    for (unsigned i = 0; i < cd_n; i++) {
        if (p + 46 > n || jar[p] != 0x50 || jar[p + 1] != 0x4b || jar[p + 2] != 0x01 || jar[p + 3] != 0x02)
            return false;
        unsigned method = (unsigned)jar[p + 10] | ((unsigned)jar[p + 11] << 8);
        unsigned csize = (unsigned)jar[p + 20] | ((unsigned)jar[p + 21] << 8) |
                         ((unsigned)jar[p + 22] << 16) | ((unsigned)jar[p + 23] << 24);
        unsigned usize = (unsigned)jar[p + 24] | ((unsigned)jar[p + 25] << 8) |
                         ((unsigned)jar[p + 26] << 16) | ((unsigned)jar[p + 27] << 24);
        unsigned nl = (unsigned)jar[p + 28] | ((unsigned)jar[p + 29] << 8);
        unsigned el = (unsigned)jar[p + 30] | ((unsigned)jar[p + 31] << 8);
        unsigned cl = (unsigned)jar[p + 32] | ((unsigned)jar[p + 33] << 8);
        unsigned lho = (unsigned)jar[p + 42] | ((unsigned)jar[p + 43] << 8) |
                       ((unsigned)jar[p + 44] << 16) | ((unsigned)jar[p + 45] << 24);
        const unsigned char *name = jar + p + 46;
        bool match = nl == wl;
        if (match)
            for (unsigned k = 0; k < wl; k++)
                if (name[k] != (unsigned char)want[k]) { match = false; break; }
        p += 46 + nl + el + cl;
        if (!match) continue;
        if (lho + 30 > n || jar[lho] != 0x50 || jar[lho + 1] != 0x4b || jar[lho + 2] != 0x03 || jar[lho + 3] != 0x04)
            return false;
        unsigned lnl = (unsigned)jar[lho + 26] | ((unsigned)jar[lho + 27] << 8);
        unsigned lel = (unsigned)jar[lho + 28] | ((unsigned)jar[lho + 29] << 8);
        unsigned data = lho + 30 + lnl + lel;
        if (data + csize > n || csize > n) return false;
        if (method == 0) {
            if (usize > cap) return false;
            for (unsigned k = 0; k < usize && k < csize; k++) out[k] = jar[data + k];
            *out_n = usize;
            return true;
        }
        if (method == 8) {
            unsigned long produced = 0;
            int err = inflate_bytes(jar + data, csize, out, cap, &produced);
            if (err != INFLATE_OK) return false;
            *out_n = (unsigned)produced;
            return true;
        }
        return false;
    }
    return false;
}

/* ---- tiny runtime objects ---- */
struct StrVal {
    const char *p;
    unsigned len;
    char own[512];
};

struct Obj {
    int kind; /* 1 = StringBuilder, 3 = System.out, 4 = System.err */
    unsigned len;
    char buf[512];
};

struct ArrVal {
    int len;
    long long e[256];
};

static StrVal strpool[128];
static int str_n;
static Obj objpool[64];
static int obj_n;
static ArrVal arrpool[32];
static int arr_n;
static int exit_code;
static bool did_exit;

static StrVal *make_str_ref(const char *p, unsigned len)
{
    if (str_n >= 128) { fail("trop de chaines allouees"); return 0; }
    StrVal *s = &strpool[str_n++];
    s->p = p;
    s->len = len;
    return s;
}

static StrVal *make_str_copy(const char *p, unsigned len)
{
    if (str_n >= 128) { fail("trop de chaines allouees"); return 0; }
    StrVal *s = &strpool[str_n++];
    if (len > sizeof s->own) len = sizeof s->own;
    for (unsigned i = 0; i < len; i++) s->own[i] = p[i];
    s->p = s->own;
    s->len = len;
    return s;
}

static StrVal *make_str_concat(const char *a, unsigned an, const char *b, unsigned bn)
{
    if (str_n >= 128) { fail("trop de chaines allouees"); return 0; }
    StrVal *s = &strpool[str_n++];
    unsigned n = 0;
    for (unsigned i = 0; i < an && n < sizeof s->own; i++) s->own[n++] = a[i];
    for (unsigned i = 0; i < bn && n < sizeof s->own; i++) s->own[n++] = b[i];
    s->p = s->own;
    s->len = n;
    return s;
}

static Obj *make_sb(void)
{
    if (obj_n >= 64) { fail("trop d'objets alloues"); return 0; }
    Obj *o = &objpool[obj_n++];
    o->kind = 1;
    o->len = 0;
    return o;
}

static Obj *make_out(int kind)
{
    if (obj_n >= 64) { fail("trop d'objets alloues"); return 0; }
    Obj *o = &objpool[obj_n++];
    o->kind = kind;
    o->len = 0;
    return o;
}

static ArrVal *make_arr(int len)
{
    if (arr_n >= 32) { fail("trop de tableaux alloues"); return 0; }
    if (len < 0) { fail("taille de tableau negative"); return 0; }
    if (len > 256) { fail("tableau trop grand"); return 0; }
    ArrVal *a = &arrpool[arr_n++];
    a->len = len;
    for (int i = 0; i < len; i++) a->e[i] = 0;
    return a;
}

static int fmt_long(long long x, char *out)
{
    char b[32];
    int n = 0;
    unsigned long long u = (x < 0) ? (0ULL - (unsigned long long)x) : (unsigned long long)x;
    if (u == 0) b[n++] = '0';
    while (u > 0 && n < 30) { b[n++] = (char)('0' + (u % 10)); u /= 10; }
    int k = 0;
    if (x < 0) out[k++] = '-';
    while (n > 0) out[k++] = b[--n];
    return k;
}

static void print_int_fd(int fd, int v)
{
    char r[32];
    int n = fmt_long((long long)v, r);
    out_write(fd, r, (unsigned long)n);
}

static void sb_append(Obj *o, const char *p, unsigned n)
{
    if (o->len + n > sizeof o->buf) n = (unsigned)(sizeof o->buf - o->len);
    for (unsigned i = 0; i < n; i++) o->buf[o->len + i] = p[i];
    o->len += n;
}

/* ---- bytecode interpreter ---- */
static int count_params(const char *d, unsigned dl)
{
    int n = 0;
    unsigned i = 1;
    while (i < dl && d[i] != ')') {
        if (d[i] == '[') { i++; continue; }
        if (d[i] == 'L') {
            while (i < dl && d[i] != ';') i++;
            if (i < dl) i++;
        } else {
            i++;
        }
        n++;
    }
    return n;
}

static Method *find_method(const char *name, unsigned nl, const char *desc, unsigned dl)
{
    for (int i = 0; i < cls.m_n; i++) {
        Method &m = cls.methods[i];
        if (m.name_len == nl && m.desc_len == dl) {
            bool eq = true;
            for (unsigned k = 0; k < nl; k++)
                if (m.name[k] != name[k]) { eq = false; break; }
            if (eq)
                for (unsigned k = 0; k < dl; k++)
                    if (m.desc[k] != desc[k]) { eq = false; break; }
            if (eq) return &m;
        }
    }
    return 0;
}

static long long call_method(const Method *meth, long long *args, int nargs, int depth);

static long long do_invoke_virtual(const char *cname, unsigned clen, const char *name, unsigned nl,
                                   const char *desc, unsigned dl, long long *stack, int *sp)
{
    int np = count_params(desc, dl);
    if (str_eq(cname, clen, "java/io/PrintStream")) {
        long long arg = 0;
        if (np > 0) {
            if (*sp <= 0) { fail("pile vide (println)"); return 0; }
            arg = stack[--*sp];
        }
        if (*sp <= 0) { fail("pile vide (System.out)"); return 0; }
        Obj *o = (Obj *)stack[--*sp];
        if (!o || (o->kind != 3 && o->kind != 4)) { fail("PrintStream: objet invalide"); return 0; }
        int fd = (o->kind == 4) ? 2 : 1;
        bool println = str_eq(name, nl, "println");
        if (np == 0) {
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        if (str_starts(desc, dl, "(Ljava/lang/String;)")) {
            StrVal *s = (StrVal *)arg;
            if (!s) { fail("println: chaine nulle"); return 0; }
            out_write(fd, s->p, s->len);
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        if (str_starts(desc, dl, "(I)")) {
            print_int_fd(fd, (int)arg);
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        if (str_starts(desc, dl, "(J)")) {
            char t[32];
            int tn = fmt_long(arg, t);
            out_write(fd, t, (unsigned long)tn);
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        if (str_starts(desc, dl, "(C)")) {
            char ch = (char)arg;
            out_write(fd, &ch, 1);
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        if (str_starts(desc, dl, "(Z)")) {
            const char *z = arg ? "true" : "false";
            out_write(fd, z, arg ? 4 : 5);
            if (println) out_write(fd, "\n", 1);
            return 0;
        }
        fail("PrintStream: surcharge non supportee");
        return 0;
    }
    if (str_eq(cname, clen, "java/lang/StringBuilder")) {
        long long a[4] = { 0, 0, 0, 0 };
        if (np > 4) { fail("StringBuilder: trop d'arguments"); return 0; }
        for (int i = np - 1; i >= 0; i--) {
            if (*sp <= 0) { fail("pile vide (StringBuilder)"); return 0; }
            a[i] = stack[--*sp];
        }
        if (*sp <= 0) { fail("pile vide (StringBuilder this)"); return 0; }
        Obj *o = (Obj *)stack[--*sp];
        if (!o || o->kind != 1) { fail("StringBuilder: objet invalide"); return 0; }
        if (str_eq(name, nl, "append")) {
            if (np != 1) { fail("StringBuilder.append: arite"); return 0; }
            if (str_starts(desc, dl, "(Ljava/lang/String;)")) {
                StrVal *s = (StrVal *)a[0];
                if (s) sb_append(o, s->p, s->len);
            } else if (str_starts(desc, dl, "(I)")) {
                char t[32];
                int tn = fmt_long((long long)(int)a[0], t);
                sb_append(o, t, (unsigned)tn);
            } else if (str_starts(desc, dl, "(J)")) {
                char t[32];
                int tn = fmt_long(a[0], t);
                sb_append(o, t, (unsigned)tn);
            } else if (str_starts(desc, dl, "(C)")) {
                char ch = (char)a[0];
                sb_append(o, &ch, 1);
            } else if (str_starts(desc, dl, "(Z)")) {
                const char *z = a[0] ? "true" : "false";
                sb_append(o, z, a[0] ? 4 : 5);
            } else {
                fail("StringBuilder.append: type non supporte");
                return 0;
            }
            stack[(*sp)++] = (long long)o;
            return 0;
        }
        if (str_eq(name, nl, "toString") && np == 0) {
            StrVal *s = make_str_copy(o->buf, o->len);
            if (!s) return 0;
            stack[(*sp)++] = (long long)s;
            return 0;
        }
        if (str_eq(name, nl, "length") && np == 0) {
            stack[(*sp)++] = (long long)o->len;
            return 0;
        }
        if (str_eq(name, nl, "reverse") && np == 0) {
            for (unsigned i = 0; i < o->len / 2; i++) {
                char t = o->buf[i];
                o->buf[i] = o->buf[o->len - 1 - i];
                o->buf[o->len - 1 - i] = t;
            }
            stack[(*sp)++] = (long long)o;
            return 0;
        }
        if (str_eq(name, nl, "charAt") && np == 1) {
            int ix = (int)a[0];
            if (ix < 0 || (unsigned)ix >= o->len) { fail("StringBuilder.charAt hors limites"); return 0; }
            stack[(*sp)++] = (long long)(unsigned char)o->buf[ix];
            return 0;
        }
        fail("StringBuilder: methode non supportee");
        return 0;
    }
    if (str_eq(cname, clen, "java/lang/String")) {
        long long a[4] = { 0, 0, 0, 0 };
        if (np > 4) { fail("String: trop d'arguments"); return 0; }
        for (int i = np - 1; i >= 0; i--) {
            if (*sp <= 0) { fail("pile vide (String)"); return 0; }
            a[i] = stack[--*sp];
        }
        if (*sp <= 0) { fail("pile vide (String this)"); return 0; }
        StrVal *s = (StrVal *)stack[--*sp];
        if (str_eq(name, nl, "length") && np == 0) {
            stack[(*sp)++] = s ? (long long)s->len : 0;
            return 0;
        }
        if (!s) { fail("String: chaine nulle"); return 0; }
        if (str_eq(name, nl, "equals") && np == 1) {
            StrVal *b = (StrVal *)a[0];
            int eq = b && b->len == s->len;
            if (eq)
                for (unsigned i = 0; i < s->len; i++)
                    if (s->p[i] != b->p[i]) { eq = 0; break; }
            stack[(*sp)++] = eq;
            return 0;
        }
        if (str_eq(name, nl, "isEmpty") && np == 0) {
            stack[(*sp)++] = s->len == 0;
            return 0;
        }
        if (str_eq(name, nl, "charAt") && np == 1) {
            int ix = (int)a[0];
            if (ix < 0 || (unsigned)ix >= s->len) { fail("String.charAt hors limites"); return 0; }
            stack[(*sp)++] = (long long)(unsigned char)s->p[ix];
            return 0;
        }
        if (str_eq(name, nl, "substring") && (np == 1 || np == 2)) {
            int b = (int)a[0];
            int e = np == 2 ? (int)a[1] : (int)s->len;
            if (b < 0 || e < b || (unsigned)e > s->len) { fail("String.substring hors limites"); return 0; }
            StrVal *r = make_str_copy(s->p + b, (unsigned)(e - b));
            if (!r) return 0;
            stack[(*sp)++] = (long long)r;
            return 0;
        }
        if ((str_eq(name, nl, "toUpperCase") || str_eq(name, nl, "toLowerCase")) && np == 0) {
            bool up = name[2] == 'U';
            StrVal *r = make_str_copy(s->p, s->len);
            if (!r) return 0;
            for (unsigned i = 0; i < r->len; i++) {
                char c = r->own[i];
                if (up && c >= 'a' && c <= 'z') r->own[i] = (char)(c - 'a' + 'A');
                if (!up && c >= 'A' && c <= 'Z') r->own[i] = (char)(c - 'A' + 'a');
            }
            stack[(*sp)++] = (long long)r;
            return 0;
        }
        if (str_eq(name, nl, "indexOf") && np == 1) {
            if (str_starts(desc, dl, "(Ljava/lang/String;)")) {
                StrVal *b = (StrVal *)a[0];
                int found = -1;
                if (b && b->len <= s->len) {
                    for (unsigned i = 0; i + b->len <= s->len && found < 0; i++) {
                        bool m = true;
                        for (unsigned k = 0; k < b->len; k++)
                            if (s->p[i + k] != b->p[k]) { m = false; break; }
                        if (m) found = (int)i;
                    }
                }
                stack[(*sp)++] = found;
                return 0;
            }
            if (str_starts(desc, dl, "(I)")) {
                int ch = (int)a[0];
                int found = -1;
                for (unsigned i = 0; i < s->len; i++)
                    if ((unsigned char)s->p[i] == (unsigned char)ch) { found = (int)i; break; }
                stack[(*sp)++] = found;
                return 0;
            }
            fail("String.indexOf: type non supporte");
            return 0;
        }
        if ((str_eq(name, nl, "startsWith") || str_eq(name, nl, "endsWith")) && np == 1) {
            StrVal *b = (StrVal *)a[0];
            int r = 0;
            if (b && b->len <= s->len) {
                const char *q = str_eq(name, nl, "startsWith") ? s->p : s->p + (s->len - b->len);
                r = 1;
                for (unsigned k = 0; k < b->len; k++)
                    if (q[k] != b->p[k]) { r = 0; break; }
            }
            stack[(*sp)++] = r;
            return 0;
        }
        if (str_eq(name, nl, "concat") && np == 1) {
            StrVal *b = (StrVal *)a[0];
            if (!b) { fail("String.concat: chaine nulle"); return 0; }
            StrVal *r = make_str_concat(s->p, s->len, b->p, b->len);
            if (!r) return 0;
            stack[(*sp)++] = (long long)r;
            return 0;
        }
        if (str_eq(name, nl, "toString") && np == 0) {
            stack[(*sp)++] = (long long)s;
            return 0;
        }
        if (str_eq(name, nl, "trim") && np == 0) {
            unsigned b = 0, e = s->len;
            while (b < e && (unsigned char)s->p[b] <= ' ') b++;
            while (e > b && (unsigned char)s->p[e - 1] <= ' ') e--;
            StrVal *r = make_str_copy(s->p + b, e - b);
            if (!r) return 0;
            stack[(*sp)++] = (long long)r;
            return 0;
        }
        if (str_eq(name, nl, "replace") && np == 2) {
            char from = (char)a[0], to = (char)a[1];
            StrVal *r = make_str_copy(s->p, s->len);
            if (!r) return 0;
            for (unsigned i = 0; i < r->len; i++)
                if (r->own[i] == from) r->own[i] = to;
            stack[(*sp)++] = (long long)r;
            return 0;
        }
        if (str_eq(name, nl, "equalsIgnoreCase") && np == 1) {
            StrVal *b = (StrVal *)a[0];
            int eq = b && b->len == s->len;
            for (unsigned i = 0; eq && i < s->len; i++) {
                char x = s->p[i], y = b->p[i];
                if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
                if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
                if (x != y) eq = 0;
            }
            stack[(*sp)++] = eq;
            return 0;
        }
        if (str_eq(name, nl, "lastIndexOf") && np == 1) {
            int found = -1;
            if (str_starts(desc, dl, "(Ljava/lang/String;)")) {
                StrVal *b = (StrVal *)a[0];
                if (b && b->len <= s->len) {
                    for (int i = (int)(s->len - b->len); i >= 0 && found < 0; i--) {
                        bool m = true;
                        for (unsigned k = 0; k < b->len; k++)
                            if (s->p[(unsigned)i + k] != b->p[k]) { m = false; break; }
                        if (m) found = i;
                    }
                }
            } else if (str_starts(desc, dl, "(I)")) {
                unsigned char ch = (unsigned char)a[0];
                for (int i = (int)s->len - 1; i >= 0; i--)
                    if ((unsigned char)s->p[i] == ch) { found = i; break; }
            } else {
                fail("String.lastIndexOf: type non supporte");
                return 0;
            }
            stack[(*sp)++] = found;
            return 0;
        }
        if (str_eq(name, nl, "compareTo") && np == 1) {
            StrVal *b = (StrVal *)a[0];
            if (!b) { fail("String.compareTo: chaine nulle"); return 0; }
            unsigned m = s->len < b->len ? s->len : b->len;
            int r = 0;
            for (unsigned i = 0; i < m && r == 0; i++)
                r = (int)(unsigned char)s->p[i] - (int)(unsigned char)b->p[i];
            if (r == 0) {
                if (s->len < b->len) r = -1;
                else if (s->len > b->len) r = 1;
            }
            stack[(*sp)++] = r;
            return 0;
        }
        if (str_eq(name, nl, "toCharArray") && np == 0) {
            ArrVal *arr = make_arr((int)s->len);
            if (!arr) return 0;
            for (unsigned i = 0; i < s->len; i++)
                arr->e[i] = (long long)(unsigned char)s->p[i];
            stack[(*sp)++] = (long long)arr;
            return 0;
        }
        fail("String: methode non supportee");
        return 0;
    }
    (void)do_invoke_virtual;
    fail("invokevirtual non supporte");
    return 0;
}

static long long call_method(const Method *meth, long long *args, int nargs, int depth)
{
    if (depth > 16) { fail("pile d'appels trop profonde"); return 0; }
    long long locals[64];
    long long stack[256];
    for (int i = 0; i < 64; i++) locals[i] = 0;
    for (int i = 0; i < nargs && i < 64; i++) locals[i] = args[i];
    int sp = 0;
    unsigned pc = 0;
    const unsigned char *code = meth->code;
    unsigned clen = meth->code_len;
    while (pc < clen && !failed && !did_exit) {
        unsigned char op = code[pc++];
        if (op == 0x00) { /* nop */
        } else if (op == 0x02 || op == 0x03 || op == 0x04 || op == 0x05 || op == 0x06 ||
            op == 0x07 || op == 0x08) {
            stack[sp++] = (long long)((int)op - 3);
        } else if (op == 0x10) { /* bipush */
            if (pc >= clen) { fail("code tronque"); break; }
            stack[sp++] = (long long)(signed char)code[pc++];
        } else if (op == 0x11) { /* sipush */
            int v = (int)(short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            stack[sp++] = v;
        } else if (op == 0x12 || op == 0x13) { /* ldc / ldc_w */
            int idx;
            if (op == 0x12) idx = code[pc++];
            else { idx = (code[pc] << 8) | code[pc + 1]; pc += 2; }
            if (idx <= 0 || idx >= cls.cp_n) { fail("ldc invalide"); break; }
            CPEntry &e = cls.cp[idx];
            if (e.tag == 3) {
                stack[sp++] = e.num;
            } else if (e.tag == 8) {
                const char *p = 0;
                unsigned l = 0;
                if (!cp_utf(e.a, &p, &l)) break;
                StrVal *s = make_str_ref(p, l);
                if (!s) break;
                stack[sp++] = (long long)s;
            } else {
                fail("ldc: type non supporte");
                break;
            }
        } else if (op == 0x09 || op == 0x0a) { /* lconst_0 / lconst_1 */
            stack[sp++] = (long long)(op - 0x09);
        } else if (op == 0x14) { /* ldc2_w: long constant (tag 5) */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            if (idx <= 0 || idx >= cls.cp_n) { fail("ldc2_w invalide"); break; }
            if (cls.cp[idx].tag != 5) { fail("ldc2_w: constante non supportee"); break; }
            stack[sp++] = cls.cp[idx].num;
        } else if (op == 0x15 || op == 0x16 || op == 0x17 || op == 0x18 || op == 0x19) { /* iload..aload */
            int idx = code[pc++];
            if (idx >= 64) { fail("local hors limites"); break; }
            stack[sp++] = locals[idx];
        } else if (op >= 0x1a && op <= 0x1d) { /* iload_0..3 */
            stack[sp++] = locals[op - 0x1a];
        } else if (op >= 0x2a && op <= 0x2d) { /* aload_0..3 */
            stack[sp++] = locals[op - 0x2a];
        } else if (op == 0x36 || op == 0x37 || op == 0x38 || op == 0x39 || op == 0x3a) {
            int idx = code[pc++];
            if (idx >= 64 || sp <= 0) { fail("store invalide"); break; }
            locals[idx] = stack[--sp];
        } else if (op >= 0x3b && op <= 0x3e) { /* istore_0..3 */
            if (sp <= 0) { fail("pile vide"); break; }
            locals[op - 0x3b] = stack[--sp];
        } else if (op >= 0x4b && op <= 0x4e) { /* astore_0..3 */
            if (sp <= 0) { fail("pile vide"); break; }
            locals[op - 0x4b] = stack[--sp];
        } else if (op == 0x57) { /* pop */
            if (sp > 0) sp--;
        } else if (op == 0x58) { /* pop2 (category-2 slots are not used) */
            if (sp > 0) sp--;
        } else if (op == 0x59) { /* dup */
            if (sp > 0) stack[sp] = stack[sp - 1], sp++;
        } else if (op == 0x5f) { /* swap */
            if (sp >= 2) { long long t = stack[sp - 1]; stack[sp - 1] = stack[sp - 2]; stack[sp - 2] = t; }
        } else if (op >= 0x60 && op <= 0x83) { /* arith */
            if (sp < 2 && op != 0x74) { fail("pile vide (arith)"); break; }
            if (op == 0x74) { /* ineg */
                stack[sp - 1] = (long long)(-(int)stack[sp - 1]);
            } else {
                int b = (int)stack[--sp];
                int a = (int)stack[sp - 1];
                int r = 0;
                switch (op) {
                    case 0x60: r = a + b; break;
                    case 0x64: r = a - b; break;
                    case 0x68: r = a * b; break;
                    case 0x6c: if (b == 0) { fail("division par zero"); break; } r = a / b; break;
                    case 0x70: if (b == 0) { fail("division par zero"); break; } r = a % b; break;
                    case 0x78: r = a << (b & 31); break;
                    case 0x7a: r = a >> (b & 31); break;
                    case 0x7c: r = (int)((unsigned)a >> (b & 31)); break;
                    case 0x7e: r = a & b; break;
                    case 0x80: r = a | b; break;
                    case 0x82: r = a ^ b; break;
                    default: fail("opcode arithmetique non supporte"); break;
                }
                if (failed) break;
                stack[sp - 1] = r;
            }
        } else if (op == 0x85 || op == 0x88 || op == 0x91 || op == 0x92 || op == 0x93) { /* i2l l2i i2b i2c i2s */
            if (sp <= 0) { fail("pile vide (cast)"); break; }
            long long v = stack[sp - 1];
            if (op == 0x91) stack[sp - 1] = (long long)(signed char)(int)v;
            else if (op == 0x92) stack[sp - 1] = (long long)(unsigned short)(int)v;
            else if (op == 0x93) stack[sp - 1] = (long long)(short)(int)v;
            else if (op == 0x88) stack[sp - 1] = (long long)(int)v;
        } else if (op == 0x84) { /* iinc */
            int idx = code[pc++];
            int c = (signed char)code[pc++];
            locals[idx] = (long long)((int)locals[idx] + c);
        } else if (op >= 0x99 && op <= 0x9e) { /* if<cond> */
            int off = (short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            if (sp <= 0) { fail("pile vide (if)"); break; }
            int v = (int)stack[--sp];
            bool take = (op == 0x99 && v == 0) || (op == 0x9a && v != 0) ||
                        (op == 0x9b && v < 0) || (op == 0x9c && v >= 0) ||
                        (op == 0x9d && v > 0) || (op == 0x9e && v <= 0);
            if (take) pc = (unsigned)((long)(pc - 3) + off);
        } else if (op >= 0x9f && op <= 0xa4) { /* if_icmp<cond> */
            int off = (short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            if (sp < 2) { fail("pile vide (if_icmp)"); break; }
            int b = (int)stack[--sp];
            int a = (int)stack[--sp];
            bool take = (op == 0x9f && a == b) || (op == 0xa0 && a != b) ||
                        (op == 0xa1 && a < b) || (op == 0xa2 && a >= b) ||
                        (op == 0xa3 && a > b) || (op == 0xa4 && a <= b);
            if (take) pc = (unsigned)((long)(pc - 3) + off);
        } else if (op == 0xa5 || op == 0xa6) { /* if_acmp */
            int off = (short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            if (sp < 2) { fail("pile vide (if_acmp)"); break; }
            long long b = stack[--sp], a = stack[--sp];
            bool take = (op == 0xa5 && a == b) || (op == 0xa6 && a != b);
            if (take) pc = (unsigned)((long)(pc - 3) + off);
        } else if (op == 0xa7) { /* goto */
            int off = (short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            pc = (unsigned)((long)(pc - 3) + off);
        } else if (op == 0xaa || op == 0xab) { /* tableswitch / lookupswitch */
            unsigned base = pc - 1;
            unsigned p = pc;
            while (p & 3) p++;
            if (p + 12 > clen) { fail("switch tronque"); break; }
            if (sp <= 0) { fail("pile vide (switch)"); break; }
            long long key = stack[--sp];
            int def = (int)(((unsigned)code[p] << 24) | ((unsigned)code[p + 1] << 16) |
                            ((unsigned)code[p + 2] << 8) | code[p + 3]);
            long long target = (long long)base + def;
            if (op == 0xaa) {
                int low = (int)(((unsigned)code[p + 4] << 24) | ((unsigned)code[p + 5] << 16) |
                                ((unsigned)code[p + 6] << 8) | code[p + 7]);
                int high = (int)(((unsigned)code[p + 8] << 24) | ((unsigned)code[p + 9] << 16) |
                                 ((unsigned)code[p + 10] << 8) | code[p + 11]);
                long long ix = key - low;
                if (low <= high && ix >= 0 && ix <= (long long)(high - low)) {
                    unsigned q = p + 12 + (unsigned)ix * 4;
                    if (q + 4 > clen) { fail("tableswitch tronque"); break; }
                    int off = (int)(((unsigned)code[q] << 24) | ((unsigned)code[q + 1] << 16) |
                                    ((unsigned)code[q + 2] << 8) | code[q + 3]);
                    target = (long long)base + off;
                }
            } else {
                int npairs = (int)(((unsigned)code[p + 4] << 24) | ((unsigned)code[p + 5] << 16) |
                                   ((unsigned)code[p + 6] << 8) | code[p + 7]);
                for (int i = 0; i < npairs; i++) {
                    unsigned q = p + 8 + (unsigned)i * 8;
                    if (q + 8 > clen) { fail("lookupswitch tronque"); break; }
                    int match = (int)(((unsigned)code[q] << 24) | ((unsigned)code[q + 1] << 16) |
                                      ((unsigned)code[q + 2] << 8) | code[q + 3]);
                    if (key == match) {
                        int off = (int)(((unsigned)code[q + 4] << 24) | ((unsigned)code[q + 5] << 16) |
                                        ((unsigned)code[q + 6] << 8) | code[q + 7]);
                        target = (long long)base + off;
                        break;
                    }
                }
            }
            if (failed) break;
            if (target < 0 || (unsigned long long)target > clen) { fail("switch: cible invalide"); break; }
            pc = (unsigned)target;
        } else if (op == 0xc6 || op == 0xc7) { /* ifnull / ifnonnull */
            int off = (short)((code[pc] << 8) | code[pc + 1]);
            pc += 2;
            if (sp <= 0) { fail("pile vide (ifnull)"); break; }
            long long v = stack[--sp];
            bool take = (op == 0xc6) ? (v == 0) : (v != 0);
            if (take) pc = (unsigned)((long)(pc - 3) + off);
        } else if (op == 0xac || op == 0xad || op == 0xb0) { /* ireturn/lreturn/areturn */
            if (sp <= 0) { fail("pile vide (return)"); break; }
            return stack[--sp];
        } else if (op == 0xb1) { /* return */
            return 0;
        } else if (op == 0xb2 || op == 0xb3) { /* getstatic / putstatic */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            const char *cn = 0, *nm = 0, *ds = 0;
            unsigned cnl = 0, nml = 0, dsl = 0;
            if (!cp_ref(idx, &cn, &cnl, &nm, &nml, &ds, &dsl)) break;
            if (str_eq(cn, cnl, "java/lang/System") && (str_eq(nm, nml, "out") || str_eq(nm, nml, "err"))) {
                Obj *o = make_out(str_eq(nm, nml, "err") ? 4 : 3);
                if (!o) break;
                stack[sp++] = (long long)o;
            } else if (str_eq(cn, cnl, cls.name)) {
                int fi = -1;
                for (int k = 0; k < cls.f_n; k++) {
                    if (cls.fields[k].name_len == nml) {
                        bool eq = true;
                        for (unsigned z = 0; z < nml; z++)
                            if (cls.fields[k].name[z] != nm[z]) { eq = false; break; }
                        if (eq) { fi = k; break; }
                    }
                }
                if (fi < 0) { fail("champ statique introuvable"); break; }
                Field &f = cls.fields[fi];
                bool isref = dsl > 0 && (ds[0] == 'L' || ds[0] == '[');
                if (op == 0xb2) {
                    if (isref) {
                        if (!f.sval && f.has_const && f.cstr) {
                            f.sval = make_str_ref(f.cstr, f.cstr_len);
                            if (!f.sval) break;
                        }
                        stack[sp++] = (long long)f.sval;
                    } else {
                        stack[sp++] = f.val;
                    }
                } else {
                    if (sp <= 0) { fail("pile vide (putstatic)"); break; }
                    long long v = stack[--sp];
                    if (isref) { f.sval = (StrVal *)v; f.val = 0; }
                    else { f.val = (int)v; f.sval = 0; }
                }
            } else {
                fail("getstatic/putstatic non supporte");
                break;
            }
        } else if (op == 0xb6 || op == 0xb7) { /* invokevirtual / invokespecial */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            const char *cn = 0, *nm = 0, *ds = 0;
            unsigned cnl = 0, nml = 0, dsl = 0;
            if (!cp_ref(idx, &cn, &cnl, &nm, &nml, &ds, &dsl)) break;
            if (str_eq(cn, cnl, "java/lang/Object") && str_eq(nm, nml, "<init>")) {
                if (sp > 0) sp--;
                continue;
            }
            if (op == 0xb7) { /* invokespecial: StringBuilder.<init> or Object.<init> */
                int np = count_params(ds, dsl);
                if (sp < np + 1) { fail("pile vide (invokespecial)"); break; }
                if (str_eq(cn, cnl, "java/lang/StringBuilder") && str_eq(nm, nml, "<init>")) {
                    long long a0 = np > 0 ? stack[sp - 1] : 0;
                    Obj *o = (Obj *)stack[sp - np - 1];
                    sp -= np + 1;
                    if (o && o->kind == 1 && np == 1 && str_starts(ds, dsl, "(Ljava/lang/String;)")) {
                        StrVal *s = (StrVal *)a0;
                        if (s) sb_append(o, s->p, s->len);
                    }
                    continue;
                }
                sp -= np + 1;
                continue;
            }
            do_invoke_virtual(cn, cnl, nm, nml, ds, dsl, stack, &sp);
            if (failed) break;
        } else if (op == 0xb8) { /* invokestatic */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            const char *cn = 0, *nm = 0, *ds = 0;
            unsigned cnl = 0, nml = 0, dsl = 0;
            if (!cp_ref(idx, &cn, &cnl, &nm, &nml, &ds, &dsl)) break;
            if (str_eq(cn, cnl, "java/lang/System") && str_eq(nm, nml, "exit")) {
                int np = count_params(ds, dsl);
                if (sp < np) { fail("pile vide (System.exit)"); break; }
                long long v = np > 0 ? stack[--sp] : 0;
                exit_code = (int)v;
                did_exit = true;
                return 0;
            }
            if (str_eq(cn, cnl, "java/lang/System") && str_eq(nm, nml, "arraycopy")) {
                if (sp < 5) { fail("pile vide (System.arraycopy)"); break; }
                int len = (int)stack[--sp];
                int dpos = (int)stack[--sp];
                ArrVal *dst = (ArrVal *)stack[--sp];
                int spos = (int)stack[--sp];
                ArrVal *src = (ArrVal *)stack[--sp];
                if (!src || !dst || len < 0 || spos < 0 || dpos < 0 ||
                    spos + len > src->len || dpos + len > dst->len) {
                    fail("System.arraycopy: bornes invalides");
                    break;
                }
                for (int k = 0; k < len; k++)
                    dst->e[dpos + k] = src->e[spos + k];
                continue;
            }
            if (str_eq(cn, cnl, "java/lang/Integer")) {
                if (str_eq(nm, nml, "parseInt") && str_starts(ds, dsl, "(Ljava/lang/String;)")) {
                    if (sp <= 0) { fail("pile vide (parseInt)"); break; }
                    StrVal *sv = (StrVal *)stack[--sp];
                    if (!sv || sv->len == 0) { fail("Integer.parseInt: chaine vide"); break; }
                    unsigned k = 0;
                    int sign = 1;
                    long long r = 0;
                    if (sv->p[0] == '-') { sign = -1; k = 1; }
                    else if (sv->p[0] == '+') k = 1;
                    if (k >= sv->len) { fail("Integer.parseInt: nombre invalide"); break; }
                    bool ok = true;
                    for (; k < sv->len; k++) {
                        char c = sv->p[k];
                        if (c < '0' || c > '9') { ok = false; break; }
                        r = r * 10 + (c - '0');
                        if (r > 2147483647LL) { ok = false; break; }
                    }
                    if (!ok) { fail("Integer.parseInt: nombre invalide"); break; }
                    stack[sp++] = (long long)(int)(sign * r);
                    continue;
                }
                if (str_eq(nm, nml, "toString") && str_starts(ds, dsl, "(I)")) {
                    if (sp <= 0) { fail("pile vide (Integer.toString)"); break; }
                    int v = (int)stack[--sp];
                    char t[32];
                    int tn = fmt_long((long long)v, t);
                    StrVal *r = make_str_copy(t, (unsigned)tn);
                    if (!r) break;
                    stack[sp++] = (long long)r;
                    continue;
                }
                if (str_eq(nm, nml, "toHexString") && str_starts(ds, dsl, "(I)")) {
                    if (sp <= 0) { fail("pile vide (Integer.toHexString)"); break; }
                    unsigned v = (unsigned)(int)stack[--sp];
                    const char *hex = "0123456789abcdef";
                    char t[16];
                    int tn = 0;
                    do { t[tn++] = hex[v & 15u]; v >>= 4; } while (v != 0);
                    for (int i = 0; i < tn / 2; i++) {
                        char c = t[i]; t[i] = t[tn - 1 - i]; t[tn - 1 - i] = c;
                    }
                    StrVal *r = make_str_copy(t, (unsigned)tn);
                    if (!r) break;
                    stack[sp++] = (long long)r;
                    continue;
                }
            }
            if (str_eq(cn, cnl, "java/lang/Long")) {
                if (str_eq(nm, nml, "parseLong") && str_starts(ds, dsl, "(Ljava/lang/String;)")) {
                    if (sp <= 0) { fail("pile vide (Long.parseLong)"); break; }
                    StrVal *sv = (StrVal *)stack[--sp];
                    if (!sv || sv->len == 0) { fail("Long.parseLong: chaine vide"); break; }
                    unsigned k = 0;
                    int sign = 1;
                    unsigned long long r = 0;
                    if (sv->p[0] == '-') { sign = -1; k = 1; }
                    else if (sv->p[0] == '+') k = 1;
                    if (k >= sv->len) { fail("Long.parseLong: nombre invalide"); break; }
                    bool ok = true;
                    for (; k < sv->len; k++) {
                        char c = sv->p[k];
                        if (c < '0' || c > '9') { ok = false; break; }
                        r = r * 10ULL + (unsigned long long)(c - '0');
                        if (r > 9223372036854775807ULL) { ok = false; break; }
                    }
                    if (!ok) { fail("Long.parseLong: nombre invalide"); break; }
                    long long v = (long long)r;
                    if (sign < 0) v = -v;
                    stack[sp++] = v;
                    continue;
                }
                if (str_eq(nm, nml, "toString") && str_starts(ds, dsl, "(J)")) {
                    if (sp <= 0) { fail("pile vide (Long.toString)"); break; }
                    long long v = stack[--sp];
                    char t[32];
                    int tn = fmt_long(v, t);
                    StrVal *r = make_str_copy(t, (unsigned)tn);
                    if (!r) break;
                    stack[sp++] = (long long)r;
                    continue;
                }
            }
            if (str_eq(cn, cnl, "java/lang/Character")) {
                int np = count_params(ds, dsl);
                if (sp < np || np < 1) { fail("pile vide (Character)"); break; }
                int ch = (int)stack[--sp];
                unsigned char c = (unsigned char)ch;
                if (str_eq(nm, nml, "toUpperCase")) {
                    if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
                    stack[sp++] = (long long)c;
                    continue;
                }
                if (str_eq(nm, nml, "toLowerCase")) {
                    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
                    stack[sp++] = (long long)c;
                    continue;
                }
                int yes = 0;
                if (str_eq(nm, nml, "isDigit")) yes = (c >= '0' && c <= '9');
                else if (str_eq(nm, nml, "isLetter")) yes = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
                else if (str_eq(nm, nml, "isUpperCase")) yes = (c >= 'A' && c <= 'Z');
                else if (str_eq(nm, nml, "isLowerCase")) yes = (c >= 'a' && c <= 'z');
                else if (str_eq(nm, nml, "isWhitespace")) yes = (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x0b || c == 0x0c);
                else { fail("Character: methode non supportee"); break; }
                stack[sp++] = yes ? 1 : 0;
                continue;
            }
            if (str_eq(cn, cnl, "java/lang/String") && str_eq(nm, nml, "valueOf")) {
                if (sp <= 0) { fail("pile vide (String.valueOf)"); break; }
                long long v = stack[--sp];
                StrVal *r = 0;
                if (str_starts(ds, dsl, "(I)")) {
                    char t[32];
                    int tn = fmt_long((long long)(int)v, t);
                    r = make_str_copy(t, (unsigned)tn);
                } else if (str_starts(ds, dsl, "(C)")) {
                    char ch = (char)v;
                    r = make_str_copy(&ch, 1);
                } else if (str_starts(ds, dsl, "(J)")) {
                    char t[32];
                    int tn = fmt_long(v, t);
                    r = make_str_copy(t, (unsigned)tn);
                } else if (str_starts(ds, dsl, "(Z)")) {
                    const char *z = v ? "true" : "false";
                    r = make_str_copy(z, v ? 4 : 5);
                } else {
                    fail("String.valueOf: type non supporte");
                    break;
                }
                if (!r) break;
                stack[sp++] = (long long)r;
                continue;
            }
            if (str_eq(cn, cnl, "java/lang/Math")) {
                int np = count_params(ds, dsl);
                if (sp < np) { fail("pile vide (Math)"); break; }
                if (str_eq(nm, nml, "abs") && np == 1) {
                    if (str_starts(ds, dsl, "(J)")) {
                        long long v = stack[--sp];
                        stack[sp++] = (v < 0 ? -v : v);
                    } else {
                        int v = (int)stack[--sp];
                        stack[sp++] = (long long)(v < 0 ? -v : v);
                    }
                    continue;
                }
                if ((str_eq(nm, nml, "max") || str_eq(nm, nml, "min")) && np == 2) {
                    bool mx = str_eq(nm, nml, "max");
                    if (str_starts(ds, dsl, "(JJ)")) {
                        long long b = stack[--sp];
                        long long a = stack[--sp];
                        stack[sp++] = (mx ? (a > b) : (a < b)) ? a : b;
                    } else {
                        int b = (int)stack[--sp];
                        int a = (int)stack[--sp];
                        stack[sp++] = (long long)((mx ? (a > b) : (a < b)) ? a : b);
                    }
                    continue;
                }
                if (str_eq(nm, nml, "floorDiv") && np == 2 && str_starts(ds, dsl, "(II)")) {
                    int b = (int)stack[--sp];
                    int a = (int)stack[--sp];
                    if (b == 0) { fail("Math.floorDiv: division par zero"); break; }
                    int q = a / b;
                    int r = a % b;
                    if (r != 0 && ((r < 0) != (b < 0))) q--;
                    stack[sp++] = (long long)q;
                    continue;
                }
                fail("Math: methode non supportee");
                break;
            }
            if (!str_eq(cn, cnl, cls.name)) { fail("invokestatic vers une autre classe non supporte"); break; }
            Method *target = find_method(nm, nml, ds, dsl);
            if (!target) { fail("methode introuvable"); break; }
            int np = count_params(ds, dsl);
            if (sp < np) { fail("pile vide (invokestatic)"); break; }
            long long a[16];
            for (int i = np - 1; i >= 0; i--) a[i] = stack[--sp];
            long long r = call_method(target, a, np, depth + 1);
            if (failed) break;
            if (!(dsl > 0 && ds[dsl - 1] == 'V')) stack[sp++] = r;
        } else if (op == 0xba) { /* invokedynamic: String concat only */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 4;
            if (idx <= 0 || idx >= cls.cp_n || cls.cp[idx].tag != 18) { fail("invokedynamic invalide"); break; }
            int bi = cls.cp[idx].a;
            int nti = cls.cp[idx].b;
            const char *nm = 0, *ds = 0;
            unsigned nml = 0, dsl = 0;
            if (nti <= 0 || nti >= cls.cp_n || cls.cp[nti].tag != 12 ||
                !cp_utf(cls.cp[nti].a, &nm, &nml) || !cp_utf(cls.cp[nti].b, &ds, &dsl)) break;
            if (!str_eq(nm, nml, "makeConcatWithConstants") || bi < 0 || bi >= cls.boot_n || cls.boot[bi].nargs < 1) {
                fail("invokedynamic non supporte");
                break;
            }
            int ri = cls.boot[bi].args_idx[0];
            if (ri <= 0 || ri >= cls.cp_n || cls.cp[ri].tag != 8) { fail("recette de concat invalide"); break; }
            const char *recipe = 0;
            unsigned rl = 0;
            if (!cp_utf(cls.cp[ri].a, &recipe, &rl)) break;
            int np = count_params(ds, dsl);
            if (sp < np) { fail("pile vide (invokedynamic)"); break; }
            long long va[16];
            for (int k = np - 1; k >= 0; k--) va[k] = stack[--sp];
            /* parameter kinds from descriptor: R = reference, C = char, Z = boolean, I = other */
            char kind[16];
            int pi = 0;
            for (unsigned k = 1; k < dsl && ds[k] != ')' && pi < 16; ) {
                if (ds[k] == '[') {
                    kind[pi] = 'R';
                    while (k < dsl && ds[k] == '[') k++;
                    if (k < dsl && ds[k] == 'L') { while (k < dsl && ds[k] != ';') k++; if (k < dsl) k++; }
                    else if (k < dsl) k++;
                    pi++;
                    continue;
                }
                if (ds[k] == 'L') {
                    kind[pi] = 'R';
                    while (k < dsl && ds[k] != ';') k++;
                    if (k < dsl) k++;
                } else {
                    kind[pi] = ds[k];
                    k++;
                }
                pi++;
            }
            char tmp[512];
            unsigned tn = 0;
            int argno = 0;
            for (unsigned k = 0; k < rl && tn < sizeof tmp - 16; k++) {
                unsigned char ch = (unsigned char)recipe[k];
                if (ch == 0x01 && argno < pi) {
                    if (kind[argno] == 'R') {
                        StrVal *s = (StrVal *)va[argno];
                        if (s) for (unsigned z = 0; z < s->len && tn < sizeof tmp - 1; z++) tmp[tn++] = s->p[z];
                    } else if (kind[argno] == 'C') {
                        char c = (char)va[argno];
                        if (tn < sizeof tmp - 1) tmp[tn++] = c;
                    } else if (kind[argno] == 'Z') {
                        const char *z = va[argno] ? "true" : "false";
                        unsigned zl = va[argno] ? 4 : 5;
                        for (unsigned q = 0; q < zl && tn < sizeof tmp - 1; q++) tmp[tn++] = z[q];
                    } else {
                        char b[24];
                        int bn = kind[argno] == 'J'
                            ? fmt_long(va[argno], b)
                            : fmt_long((long long)(int)va[argno], b);
                        for (int q = 0; q < bn && tn < sizeof tmp - 1; q++) tmp[tn++] = b[q];
                    }
                    argno++;
                } else if (ch != 0x01 && ch != 0x02) {
                    tmp[tn++] = (char)ch;
                }
            }
            StrVal *r = make_str_copy(tmp, tn);
            if (!r) break;
            stack[sp++] = (long long)r;
        } else if (op == 0xbb) { /* new */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            const char *cn = 0;
            unsigned cnl = 0;
            if (!cp_class_name(idx, &cn, &cnl)) break;
            if (str_eq(cn, cnl, "java/lang/StringBuilder")) {
                stack[sp++] = (long long)make_sb();
            } else {
                fail("new: classe non supportee");
                break;
            }
        } else if (op == 0xbc || op == 0xbd) { /* newarray / anewarray */
            if (op == 0xbc) pc += 1; /* atype */
            else pc += 2; /* class index */
            if (sp <= 0) { fail("pile vide (newarray)"); break; }
            int len = (int)stack[--sp];
            ArrVal *a = make_arr(len);
            if (!a) break;
            stack[sp++] = (long long)a;
        } else if (op == 0xbe) { /* arraylength */
            if (sp <= 0) { fail("pile vide (arraylength)"); break; }
            ArrVal *a = (ArrVal *)stack[--sp];
            if (!a) { fail("arraylength: tableau nul"); break; }
            stack[sp++] = a->len;
        } else if (op >= 0x2e && op <= 0x35) { /* iaload..saload */
            if (sp < 2) { fail("pile vide (chargement tableau)"); break; }
            int ix = (int)stack[--sp];
            ArrVal *a = (ArrVal *)stack[--sp];
            if (!a) { fail("tableau nul"); break; }
            if (ix < 0 || ix >= a->len) { fail("index de tableau invalide"); break; }
            stack[sp++] = a->e[ix];
        } else if (op >= 0x4f && op <= 0x56) { /* iastore..sastore */
            if (sp < 3) { fail("pile vide (stockage tableau)"); break; }
            long long v = stack[--sp];
            int ix = (int)stack[--sp];
            ArrVal *a = (ArrVal *)stack[--sp];
            if (!a) { fail("tableau nul"); break; }
            if (ix < 0 || ix >= a->len) { fail("index de tableau invalide"); break; }
            a->e[ix] = v;
        } else if (op == 0xc0) { /* checkcast */
            pc += 2;
        } else if (op == 0xc1) { /* instanceof */
            int idx = (code[pc] << 8) | code[pc + 1];
            pc += 2;
            const char *cn = 0;
            unsigned cnl = 0;
            if (!cp_class_name(idx, &cn, &cnl)) break;
            if (sp <= 0) { fail("pile vide (instanceof)"); break; }
            long long v = stack[--sp];
            int r = 0;
            if (v) {
                if (str_eq(cn, cnl, "java/lang/StringBuilder")) {
                    Obj *o = (Obj *)v;
                    r = o->kind == 1;
                } else if (str_eq(cn, cnl, "java/lang/String") || str_eq(cn, cnl, "java/lang/Object")) {
                    r = 1;
                }
            }
            stack[sp++] = r;
        } else {
            fail("opcode JVM non supporte");
            break;
        }
    }
    return 0;
}

static int jvm_main(int argc, char **argv)
{
    if (argc >= 2 && str_eq(argv[1], slen(argv[1]), "-version")) {
        const char *v = "WindClone Java VM 0.1.869 (machine libre, classfile 45-61, jars stored/deflate)\n";
        out_write(1, v, slen(v));
        return 0;
    }
    if (argc < 3 || !str_eq(argv[1], slen(argv[1]), "-jar")) {
        const char *u = "usage: java -jar <fichier.jar> [args...] | java -version\n";
        out_write(2, u, slen(u));
        return 2;
    }
    const char *jar_path = argv[2];
    unsigned jn = read_file(jar_path, jar_buf, sizeof jar_buf);
    if (jn == 0) {
        const char *m = "java: impossible de lire le jar\n";
        out_write(2, m, slen(m));
        return 1;
    }
    unsigned mn = 0;
    if (!jar_extract(jar_buf, jn, "META-INF/MANIFEST.MF", meta_buf, sizeof meta_buf, &mn)) {
        const char *m = "java: jar invalide ou sans MANIFEST.MF\n";
        out_write(2, m, slen(m));
        return 1;
    }
    char main_cls[128];
    unsigned mcl = 0;
    bool in_main = false;
    unsigned i = 0;
    while (i < mn) {
        unsigned ls = i;
        while (i < mn && meta_buf[i] != '\n' && meta_buf[i] != '\r') i++;
        unsigned le = i;
        while (i < mn && (meta_buf[i] == '\n' || meta_buf[i] == '\r')) i++;
        if (ls == le) { in_main = false; continue; }
        if (meta_buf[ls] == ' ') {
            if (in_main) {
                unsigned k = ls + 1;
                while (k < le && mcl < sizeof main_cls - 1) main_cls[mcl++] = (char)meta_buf[k++];
            }
            continue;
        }
        in_main = false;
        if (le - ls >= 11 && str_starts((const char *)meta_buf + ls, le - ls, "Main-Class:")) {
            unsigned k = ls + 11;
            while (k < le && meta_buf[k] == ' ') k++;
            mcl = 0;
            while (k < le && mcl < sizeof main_cls - 1) main_cls[mcl++] = (char)meta_buf[k++];
            in_main = true;
        }
    }
    if (mcl == 0) {
        const char *m = "java: MANIFEST.MF sans Main-Class\n";
        out_write(2, m, slen(m));
        return 1;
    }
    char entry[160];
    unsigned en = 0;
    for (unsigned k = 0; k < mcl && en < sizeof entry - 8; k++) {
        char c = main_cls[k];
        entry[en++] = (c == '.') ? '/' : c;
    }
    entry[en++] = '.'; entry[en++] = 'c'; entry[en++] = 'l'; entry[en++] = 'a'; entry[en++] = 's'; entry[en++] = 's';
    entry[en] = 0;
    unsigned cn = 0;
    if (!jar_extract(jar_buf, jn, entry, class_buf, sizeof class_buf, &cn)) {
        const char *m = "java: classe Main-Class introuvable dans le jar\n";
        out_write(2, m, slen(m));
        return 1;
    }
    if (!parse_class(class_buf, cn)) {
        out_write(2, "java: ", 6);
        out_write(2, errmsg, slen(errmsg));
        out_write(2, "\n", 1);
        return 1;
    }
    Method *clinit = find_method("<clinit>", 9, "()V", 3);
    if (clinit) call_method(clinit, 0, 0, 0);
    if (did_exit) return exit_code;
    Method *main_m = find_method("main", 4, "([Ljava/lang/String;)V", 22);
    if (!main_m) {
        const char *m = "java: main(String[]) introuvable\n";
        out_write(2, m, slen(m));
        return 1;
    }
    int nargs = argc - 3;
    if (nargs < 0) nargs = 0;
    if (nargs > 16) nargs = 16;
    ArrVal *args_arr = make_arr(nargs);
    if (!args_arr) {
        out_write(2, "java: ", 6);
        out_write(2, errmsg, slen(errmsg));
        out_write(2, "\n", 1);
        return 1;
    }
    for (int a = 0; a < nargs; a++) {
        StrVal *s = make_str_ref(argv[a + 3], slen(argv[a + 3]));
        if (!s) break;
        args_arr->e[a] = (long long)s;
    }
    long long main_args[1] = { (long long)args_arr };
    if (!failed && !did_exit) call_method(main_m, main_args, 1, 0);
    if (failed) {
        out_write(2, "java: ", 6);
        out_write(2, errmsg, slen(errmsg));
        out_write(2, "\n", 1);
        return 1;
    }
    if (did_exit) return exit_code;
    return 0;
}

} // namespace

#ifdef WC_HOST
int main(int argc, char **argv) { return jvm_main(argc, argv); }
#else
extern "C" void _start(int argc, char **argv)
{
    wcxx::init();
    int rc = jvm_main(argc, argv);
    wc_exit(rc);
}
#endif
