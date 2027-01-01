/* WindClone — SET /A, lot 17 : entiers 64 bits signes, litteraux octaux.
 *
 * Inclus par shell.c a la place de l'evaluateur 32 bits du lot 16. Les valeurs
 * sont des int64_t ; +, -, *, la negation et la division INT64_MIN/-1 echouent
 * en depassement (why = 2), la division et le modulo par zero en division par
 * zero (why = 1). Les litteraux suivent la notation cmd/C : `0x` hexadecimal
 * (motif 64 bits), un zero de tete suivi de chiffres est octal (`010` = 8,
 * un chiffre 8 ou 9 dans un octal est refuse), sinon decimal. Un litteral
 * decimal hors de -9223372036854775808..9223372036854775807 echoue.
 * Les decalages restent 64 bits (compteur & 63) et n'echouent pas.
 *
 * SPDX-License-Identifier: MIT
 */
#define SETA_MAX 9223372036854775807LL
#define SETA_MIN (-9223372036854775807LL - 1LL)
#define SETA_UMAX 18446744073709551615ULL

struct seta { const char *p; int bad; int why; }; /* why: 1 div0, 2 overflow */

static void seta_ws(struct seta *c)
{
    while (*c->p == ' ' || *c->p == '\t')
        c->p++;
}

static int64_t seta_expr(struct seta *c);

static int seta_fail(struct seta *c, int why)
{
    if (!c->bad) {
        c->bad = 1;
        c->why = why;
    }
    return 0;
}

/* Lit des chiffres d'une base ; rend 1 et la valeur, 0 si aucun chiffre.
 * `limit` borne la magnitude ; au-dela, depassement. En octal, un chiffre
 * 8 ou 9 est une expression invalide. */
static int seta_uint(struct seta *c, int base, uint64_t limit, uint64_t *out)
{
    uint64_t v = 0;
    int any = 0;
    while (*c->p != '\0') {
        int d;
        char ch = *c->p;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (base == 16 && ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else if (base == 16 && ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
        else break;
        if (base == 8 && d >= 8) { seta_fail(c, 0); return 0; }
        if ((uint64_t)d > limit) { seta_fail(c, 2); return 0; }
        if (v > (limit - (uint64_t)d) / (uint64_t)base) { seta_fail(c, 2); return 0; }
        v = v * (uint64_t)base + (uint64_t)d;
        any = 1;
        c->p++;
    }
    if (!any) return 0;
    *out = v;
    return 1;
}

/* Lit un nombre (decimal, 0x hexa ou 0... octal). allow_min autorise la
 * magnitude 2^63 pour un signe moins devant un decimal. */
static int64_t seta_number(struct seta *c, int allow_min)
{
    if (c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X')) {
        uint64_t mag = 0;
        c->p += 2;
        if (!seta_uint(c, 16, SETA_UMAX, &mag)) { seta_fail(c, 0); return 0; }
        return (int64_t)mag;
    }
    if (c->p[0] == '0' && c->p[1] >= '0' && c->p[1] <= '9') {
        uint64_t mag = 0;
        uint64_t lim = allow_min ? (uint64_t)SETA_MAX + 1ULL : (uint64_t)SETA_MAX;
        c->p++;
        if (!seta_uint(c, 8, lim, &mag)) { if (!c->bad) seta_fail(c, 0); return 0; }
        if (allow_min && mag == (uint64_t)SETA_MAX + 1ULL) return SETA_MIN;
        return (int64_t)mag;
    }
    uint64_t mag = 0;
    uint64_t lim = allow_min ? (uint64_t)SETA_MAX + 1ULL : (uint64_t)SETA_MAX;
    if (!seta_uint(c, 10, lim, &mag)) { seta_fail(c, 0); return 0; }
    if (allow_min && mag == (uint64_t)SETA_MAX + 1ULL) return SETA_MIN;
    return (int64_t)mag;
}

static int64_t seta_primary(struct seta *c)
{
    seta_ws(c);
    if (c->bad) return 0;
    if (*c->p == '(') {
        c->p++;
        int64_t v = seta_expr(c);
        seta_ws(c);
        if (*c->p == ')') c->p++; else seta_fail(c, 0);
        return v;
    }
    if (*c->p == '-') {
        c->p++;
        seta_ws(c);
        if (*c->p >= '0' && *c->p <= '9' && !(c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X'))) {
            int64_t v = seta_number(c, 1);
            if (c->bad) return 0;
            if (v == SETA_MIN) return SETA_MIN;
            return -v;
        }
        int64_t v = seta_primary(c);
        if (c->bad) return 0;
        if (v == SETA_MIN) { seta_fail(c, 2); return 0; }
        return -v;
    }
    if (*c->p == '+') { c->p++; return seta_primary(c); }
    if (*c->p == '~') { c->p++; return ~seta_primary(c); }
    if (*c->p == '!') { c->p++; return seta_primary(c) == 0 ? 1 : 0; }
    if (*c->p >= '0' && *c->p <= '9') {
        if (c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X'))
            return seta_number(c, 0);
        if (c->p[0] == '0' && c->p[1] >= '0' && c->p[1] <= '9')
            return seta_number(c, 0);
        return seta_number(c, 0);
    }
    if ((*c->p >= 'a' && *c->p <= 'z') || (*c->p >= 'A' && *c->p <= 'Z') || *c->p == '_') {
        char name[BAT_ENV_NAME];
        int n = 0;
        while (((*c->p >= 'a' && *c->p <= 'z') || (*c->p >= 'A' && *c->p <= 'Z') ||
                (*c->p >= '0' && *c->p <= '9') || *c->p == '_') && n < BAT_ENV_NAME - 1) {
            name[n++] = *c->p++;
        }
        name[n] = '\0';
        const char *v = env_get(name);
        if (v == NULL || v[0] == '\0')
            return 0;
        const char *q = v;
        while (*q == ' ' || *q == '\t') q++;
        int sign = 1;
        if (*q == '-') { sign = -1; q++; }
        else if (*q == '+') q++;
        uint64_t mag = 0;
        if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) {
            q += 2;
            while (*q) {
                int d;
                char ch = *q;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
                else break;
                if (mag > (SETA_UMAX - (uint64_t)d) / 16ULL) { seta_fail(c, 2); return 0; }
                mag = mag * 16ULL + (uint64_t)d;
                q++;
            }
            return (int64_t)mag;
        }
        int base = 10;
        if (q[0] == '0' && q[1] >= '0' && q[1] <= '9') { base = 8; q++; }
        uint64_t lim = (sign < 0) ? (uint64_t)SETA_MAX + 1ULL : (uint64_t)SETA_MAX;
        while (*q != '\0') {
            int d;
            char ch = *q;
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else break;
            if (base == 8 && d >= 8) break;
            if ((uint64_t)d > lim || mag > (lim - (uint64_t)d) / (uint64_t)base) {
                seta_fail(c, 2);
                return 0;
            }
            mag = mag * (uint64_t)base + (uint64_t)d;
            q++;
        }
        if (sign < 0) {
            if (mag == (uint64_t)SETA_MAX + 1ULL) return SETA_MIN;
            return -(int64_t)mag;
        }
        return (int64_t)mag;
    }
    seta_fail(c, 0);
    return 0;
}

static int64_t seta_mul(struct seta *c)
{
    int64_t v = seta_primary(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        char op = *c->p;
        if (op != '*' && op != '/' && op != '%') break;
        c->p++;
        int64_t r = seta_primary(c);
        if (c->bad) return 0;
        if (op == '*') {
            if (v == 0 || r == 0) { v = 0; continue; }
            int neg = (v < 0) ^ (r < 0);
            uint64_t ua = v < 0 ? (uint64_t)(-(v + 1)) + 1ULL : (uint64_t)v;
            uint64_t ub = r < 0 ? (uint64_t)(-(r + 1)) + 1ULL : (uint64_t)r;
            uint64_t lim = neg ? (uint64_t)SETA_MAX + 1ULL : (uint64_t)SETA_MAX;
            if (ua > lim / ub) { seta_fail(c, 2); return 0; }
            uint64_t p = ua * ub;
            v = neg ? (int64_t)(0ULL - p) : (int64_t)p;
        } else if (op == '/') {
            if (r == 0) { seta_fail(c, 1); return 0; }
            if (v == SETA_MIN && r == -1) { seta_fail(c, 2); return 0; }
            v = v / r;
        } else {
            if (r == 0) { seta_fail(c, 1); return 0; }
            if (v == SETA_MIN && r == -1) { seta_fail(c, 2); return 0; }
            v = v % r;
        }
    }
    return v;
}

static int64_t seta_add(struct seta *c)
{
    int64_t v = seta_mul(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        char op = *c->p;
        if (op != '+' && op != '-') break;
        c->p++;
        int64_t r = seta_mul(c);
        if (c->bad) return 0;
        if (op == '+') {
            if ((r > 0 && v > SETA_MAX - r) || (r < 0 && v < SETA_MIN - r)) { seta_fail(c, 2); return 0; }
            v = (int64_t)((uint64_t)v + (uint64_t)r);
        } else {
            if ((r < 0 && v > SETA_MAX + r) || (r > 0 && v < SETA_MIN + r)) { seta_fail(c, 2); return 0; }
            v = (int64_t)((uint64_t)v - (uint64_t)r);
        }
    }
    return v;
}

static int64_t seta_shift(struct seta *c)
{
    int64_t v = seta_add(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (c->p[0] == '<' && c->p[1] == '<') {
            c->p += 2;
            int64_t r = seta_add(c);
            if (c->bad) return 0;
            unsigned sh = (unsigned)r & 63u;
            v = (int64_t)((uint64_t)v << sh);
        } else if (c->p[0] == '>' && c->p[1] == '>') {
            c->p += 2;
            int64_t r = seta_add(c);
            if (c->bad) return 0;
            unsigned sh = (unsigned)r & 63u;
            v = v >> sh;
        } else break;
    }
    return v;
}

static int64_t seta_rel(struct seta *c)
{
    int64_t v = seta_shift(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        int op = 0, adv = 1;
        if (c->p[0] == '<' && c->p[1] == '=') { op = 1; adv = 2; }
        else if (c->p[0] == '>' && c->p[1] == '=') { op = 2; adv = 2; }
        else if (c->p[0] == '=' && c->p[1] == '=') { op = 3; adv = 2; }
        else if (c->p[0] == '!' && c->p[1] == '=') { op = 4; adv = 2; }
        else if (c->p[0] == '<' && c->p[1] != '<') op = 5;
        else if (c->p[0] == '>' && c->p[1] != '>') op = 6;
        else break;
        c->p += adv;
        int64_t r = seta_shift(c);
        if (c->bad) return 0;
        int res = 0;
        if (op == 1) res = v <= r;
        else if (op == 2) res = v >= r;
        else if (op == 3) res = v == r;
        else if (op == 4) res = v != r;
        else if (op == 5) res = v < r;
        else res = v > r;
        v = res ? 1 : 0;
    }
    return v;
}

static int64_t seta_and(struct seta *c)
{
    int64_t v = seta_rel(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '&' || c->p[1] == '&') break;
        c->p++;
        v = v & seta_rel(c);
    }
    return v;
}

static int64_t seta_xor(struct seta *c)
{
    int64_t v = seta_and(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '^') break;
        c->p++;
        v = v ^ seta_and(c);
    }
    return v;
}

static int64_t seta_or(struct seta *c)
{
    int64_t v = seta_xor(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '|' || c->p[1] == '|') break;
        c->p++;
        v = v | seta_xor(c);
    }
    return v;
}

static int64_t seta_logand(struct seta *c)
{
    int64_t v = seta_or(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (!(c->p[0] == '&' && c->p[1] == '&')) break;
        c->p += 2;
        int64_t r = seta_or(c);
        v = (v != 0 && r != 0) ? 1 : 0;
    }
    return v;
}

static int64_t seta_logor(struct seta *c)
{
    int64_t v = seta_logand(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (!(c->p[0] == '|' && c->p[1] == '|')) break;
        c->p += 2;
        int64_t r = seta_logand(c);
        v = (v != 0 || r != 0) ? 1 : 0;
    }
    return v;
}

static int64_t seta_expr(struct seta *c)
{
    int64_t v = seta_logor(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p == ',') { c->p++; v = seta_logor(c); continue; }
        break;
    }
    return v;
}

static void seta_itoa(char *out, int cap, int64_t v)
{
    char tmp[24];
    int t = 0, n = 0;
    uint64_t u;
    if (v < 0) { u = (uint64_t)(-(v + 1)) + 1ULL; out[n++] = '-'; }
    else u = (uint64_t)v;
    if (u == 0) tmp[t++] = '0';
    while (u > 0) { tmp[t++] = (char)('0' + (int)(u % 10ULL)); u /= 10ULL; }
    while (t > 0 && n < cap - 1) out[n++] = tmp[--t];
    out[n] = '\0';
}

static int do_set_a(const char *arg, const char *who)
{
    while (*arg == ' ') arg++;
    char name[BAT_ENV_NAME];
    int nlen = 0, is_assign = 0, opw = 0;
    char op1 = 0, op2 = 0;
    const char *expr = arg;
    /* Lot 21 : formes composees (+=, -=, *=, /=, %=, &=, |=, ^=, <<=, >>=).
     * Le nom est lu en tete, puis l'operateur d'affectation ; une expression
     * seule (sans '=' apres le nom) garde le chemin d'evaluation direct. */
    {
        const char *q = arg;
        const char *ns = q;
        while ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') ||
               (*q >= '0' && *q <= '9') || *q == '_') q++;
        int nl = (int)(q - ns);
        const char *after = q;
        while (*after == ' ' || *after == '\t') after++;
        if (after[0] == '=') opw = 1;
        else if ((after[0] == '+' || after[0] == '-' || after[0] == '*' || after[0] == '/' ||
                  after[0] == '%' || after[0] == '&' || after[0] == '|' || after[0] == '^') &&
                 after[1] == '=') { op1 = after[0]; opw = 2; }
        else if (((after[0] == '<' && after[1] == '<') ||
                  (after[0] == '>' && after[1] == '>')) && after[2] == '=') {
            op1 = after[0]; op2 = after[0]; opw = 3;
        }
        if (opw > 0 && nl > 0 && nl < BAT_ENV_NAME) {
            int ok = 1;
            for (int k = 0; k < nl; k++) {
                char ch = ns[k];
                if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_')) ok = 0;
            }
            if (ok) {
                for (int k = 0; k < nl; k++) name[k] = ns[k];
                nlen = nl;
                name[nlen] = '\0';
                is_assign = 1;
                expr = after + opw;
            }
        }
    }
    /* Lot 22 : `set /a x = y += 1` : la cible x est distincte de la variable
     * modifiee y. On lit y et sa forme composee en tete de l'expression ; le
     * resultat est range dans y PUIS affecte a x (comme cmd). */
    char srcname[BAT_ENV_NAME];
    int srclen = 0, src_opw = 0;
    char src_op1 = 0, src_op2 = 0;
    if (is_assign && opw == 1) {
        const char *q = expr;
        while (*q == ' ' || *q == '\t') q++;
        const char *ns = q;
        while ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') ||
               (*q >= '0' && *q <= '9') || *q == '_') q++;
        int nl = (int)(q - ns);
        const char *after = q;
        while (*after == ' ' || *after == '\t') after++;
        if ((after[0] == '+' || after[0] == '-' || after[0] == '*' || after[0] == '/' ||
             after[0] == '%' || after[0] == '&' || after[0] == '|' || after[0] == '^') &&
            after[1] == '=') { src_op1 = after[0]; src_opw = 2; }
        else if (((after[0] == '<' && after[1] == '<') ||
                  (after[0] == '>' && after[1] == '>')) && after[2] == '=') {
            src_op1 = after[0]; src_op2 = after[0]; src_opw = 3;
        }
        if (src_opw > 0 && nl > 0 && nl < BAT_ENV_NAME) {
            int ok = 1;
            for (int k = 0; k < nl; k++) {
                char ch = ns[k];
                if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_')) ok = 0;
            }
            if (ok) {
                for (int k = 0; k < nl; k++) srcname[k] = ns[k];
                srclen = nl;
                srcname[srclen] = '\0';
                expr = after + src_opw;
            }
        }
    }
    static char ewrap[4096];
    if (is_assign && (opw > 1 || srclen > 0)) {
        /* `(variable modifiee) op (reste)` : y pour `x = y += 1`, sinon name. */
        const char *vn = srclen > 0 ? srcname : name;
        int vl = srclen > 0 ? srclen : nlen;
        char vop1 = srclen > 0 ? src_op1 : op1;
        char vop2 = srclen > 0 ? src_op2 : op2;
        int e = 0;
        ewrap[e++] = '(';
        for (int k = 0; k < vl && e < 60; k++) ewrap[e++] = vn[k];
        ewrap[e++] = ')';
        ewrap[e++] = vop1;
        if (vop2 != 0) ewrap[e++] = vop2;
        ewrap[e++] = '(';
        for (int k = 0; expr[k] != '\0' && e < (int)sizeof ewrap - 2; k++) ewrap[e++] = expr[k];
        ewrap[e++] = ')';
        ewrap[e] = '\0';
        expr = ewrap;
    }
    struct seta c; c.p = expr; c.bad = 0; c.why = 0;
    int64_t v = seta_expr(&c);
    seta_ws(&c);
    if (c.bad || *c.p != '\0') {
        const char *why = c.bad && c.why == 1 ? "division by zero" :
                          (c.bad && c.why == 2 ? "overflow" : "bad expression");
        put_line(c.bad && c.why == 1 ? "SET /A: DIVISION PAR ZERO." :
                 (c.bad && c.why == 2 ? "SET /A: DEPASSEMENT 64 BITS." :
                                        "SET /A: EXPRESSION INVALIDE."));
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set /a refused - ");
        serial_write(why);
        serial_write("\n");
        shell_set_errorlevel(1);
        return 1;
    }
    char dec[24];
    seta_itoa(dec, sizeof dec, v);
    put_line(dec);
    if (is_assign) {
        if (!env_set(name, nlen, dec)) {
            put_line("SET IMPOSSIBLE: ENVIRONNEMENT PLEIN OU NOM VIDE");
            shell_set_errorlevel(1);
            return 1;
        }
        char folded[BAT_ENV_NAME];
        if (srclen > 0) {
            /* La variable source y recoit aussi le resultat. */
            if (!env_set(srcname, srclen, dec)) {
                put_line("SET IMPOSSIBLE: ENVIRONNEMENT PLEIN OU NOM VIDE");
                shell_set_errorlevel(1);
                return 1;
            }
            upper_word(folded, sizeof folded, srcname, srclen);
            serial_write("shell: ");
            serial_write(who);
            serial_write(" set ");
            serial_write(folded);
            serial_write("=");
            serial_write(dec);
            serial_write("\n");
        }
        upper_word(folded, sizeof folded, name, nlen);
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set ");
        serial_write(folded);
        serial_write("=");
        serial_write(dec);
        serial_write("\n");
    } else {
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set /a ");
        serial_write(dec);
        serial_write("\n");
    }
    shell_set_errorlevel(0);
    return 1;
}
