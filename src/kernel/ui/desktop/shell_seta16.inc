/* WindClone — SET /A, lot 16 : entiers 32 bits signes comme cmd.
 *
 * Inclus par shell.c a la place de l'ancien evaluateur 64 bits. Les valeurs
 * sont des int32_t ; +, -, *, la negation et la division INT_MIN/-1 echouent
 * en depassement (why = 2), la division et le modulo par zero echouent en
 * division par zero (why = 1). Les decalages restent 32 bits (compteur & 31)
 * et les operateurs bit a bit / logiques rendent des valeurs 32 bits.
 *
 * SPDX-License-Identifier: MIT
 */
struct seta { const char *p; int bad; int why; }; /* why: 1 div0, 2 overflow */

static void seta_ws(struct seta *c)
{
    while (*c->p == ' ' || *c->p == '\t')
        c->p++;
}

static int32_t seta_expr(struct seta *c);

static int seta_fail(struct seta *c, int why)
{
    if (!c->bad) {
        c->bad = 1;
        c->why = why;
    }
    return 0;
}

static int32_t seta_range(struct seta *c, int64_t v)
{
    if (v < -2147483648LL || v > 2147483647LL) {
        seta_fail(c, 2);
        return 0;
    }
    return (int32_t)v;
}

/* Lit des chiffres de base 10 ou 16 ; rend 1 et la magnitude, ou 0. */
static int seta_uint(struct seta *c, int base, uint64_t *out)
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
        if (v > (4294967295ULL - (uint64_t)d) / (uint64_t)base) { seta_fail(c, 2); return 0; }
        v = v * (uint64_t)base + (uint64_t)d;
        any = 1;
        c->p++;
    }
    if (!any) return 0;
    if (v > 4294967295ULL) { seta_fail(c, 2); return 0; }
    *out = v;
    return 1;
}

static int32_t seta_primary(struct seta *c)
{
    seta_ws(c);
    if (c->bad) return 0;
    if (*c->p == '(') {
        c->p++;
        int32_t v = seta_expr(c);
        seta_ws(c);
        if (*c->p == ')') c->p++; else seta_fail(c, 0);
        return v;
    }
    if (*c->p == '-') {
        c->p++;
        seta_ws(c);
        if (*c->p >= '0' && *c->p <= '9' && !(c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X'))) {
            uint64_t mag = 0;
            if (!seta_uint(c, 10, &mag)) { seta_fail(c, 0); return 0; }
            if (mag > 2147483648ULL) { seta_fail(c, 2); return 0; }
            return (int32_t)(-(int64_t)mag);
        }
        int32_t v = seta_primary(c);
        if (c->bad) return 0;
        if (v == (-2147483647 - 1)) { seta_fail(c, 2); return 0; }
        return -v;
    }
    if (*c->p == '+') { c->p++; return seta_primary(c); }
    if (*c->p == '~') { c->p++; return ~seta_primary(c); }
    if (*c->p == '!') { c->p++; return seta_primary(c) == 0 ? 1 : 0; }
    if (*c->p >= '0' && *c->p <= '9') {
        uint64_t mag = 0;
        int hexlit = 0;
        if (c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X')) {
            c->p += 2;
            hexlit = 1;
            if (!seta_uint(c, 16, &mag)) { seta_fail(c, 0); return 0; }
        } else {
            if (!seta_uint(c, 10, &mag)) { seta_fail(c, 0); return 0; }
        }
        if (hexlit) return (int32_t)(uint32_t)mag;
        if (mag > 2147483647ULL) { seta_fail(c, 2); return 0; }
        return (int32_t)mag;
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
        int64_t out = 0;
        int sign = 1;
        int base = 10;
        const char *q = v;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '-') { sign = -1; q++; }
        else if (*q == '+') q++;
        if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
        while (*q != '\0') {
            int d;
            char ch = *q;
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else if (base == 16 && ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            else if (base == 16 && ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
            else break;
            out = out * base + d;
            if (out > 4294967295LL) break;
            q++;
        }
        if (sign > 0 && out > 2147483647LL) { seta_fail(c, 2); return 0; }
        if (sign < 0 && out > 2147483648LL) { seta_fail(c, 2); return 0; }
        return sign > 0 ? (int32_t)out : (int32_t)(-(int64_t)out);
    }
    seta_fail(c, 0);
    return 0;
}

static int32_t seta_mul(struct seta *c)
{
    int32_t v = seta_primary(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        char op = *c->p;
        if (op != '*' && op != '/' && op != '%') break;
        c->p++;
        int32_t r = seta_primary(c);
        if (c->bad) return 0;
        if (op == '*') {
            v = seta_range(c, (int64_t)v * (int64_t)r);
            if (c->bad) return 0;
        } else if (op == '/') {
            if (r == 0) { seta_fail(c, 1); return 0; }
            if (v == (-2147483647 - 1) && r == -1) { seta_fail(c, 2); return 0; }
            v = v / r;
        } else {
            if (r == 0) { seta_fail(c, 1); return 0; }
            if (v == (-2147483647 - 1) && r == -1) { seta_fail(c, 2); return 0; }
            v = v % r;
        }
    }
    return v;
}

static int32_t seta_add(struct seta *c)
{
    int32_t v = seta_mul(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        char op = *c->p;
        if (op != '+' && op != '-') break;
        c->p++;
        int32_t r = seta_mul(c);
        if (c->bad) return 0;
        int64_t full = (op == '+') ? (int64_t)v + (int64_t)r : (int64_t)v - (int64_t)r;
        v = seta_range(c, full);
        if (c->bad) return 0;
    }
    return v;
}

static int32_t seta_shift(struct seta *c)
{
    int32_t v = seta_add(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (c->p[0] == '<' && c->p[1] == '<') {
            c->p += 2;
            int32_t r = seta_add(c);
            if (c->bad) return 0;
            unsigned sh = (unsigned)r & 31u;
            v = (int32_t)((uint32_t)v << sh);
        } else if (c->p[0] == '>' && c->p[1] == '>') {
            c->p += 2;
            int32_t r = seta_add(c);
            if (c->bad) return 0;
            unsigned sh = (unsigned)r & 31u;
            v = v >> sh;
        } else break;
    }
    return v;
}

static int32_t seta_rel(struct seta *c)
{
    int32_t v = seta_shift(c);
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
        int32_t r = seta_shift(c);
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

static int32_t seta_and(struct seta *c)
{
    int32_t v = seta_rel(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '&' || c->p[1] == '&') break;
        c->p++;
        v = v & seta_rel(c);
    }
    return v;
}

static int32_t seta_xor(struct seta *c)
{
    int32_t v = seta_and(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '^') break;
        c->p++;
        v = v ^ seta_and(c);
    }
    return v;
}

static int32_t seta_or(struct seta *c)
{
    int32_t v = seta_xor(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p != '|' || c->p[1] == '|') break;
        c->p++;
        v = v | seta_xor(c);
    }
    return v;
}

static int32_t seta_logand(struct seta *c)
{
    int32_t v = seta_or(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (!(c->p[0] == '&' && c->p[1] == '&')) break;
        c->p += 2;
        int32_t r = seta_or(c);
        v = (v != 0 && r != 0) ? 1 : 0;
    }
    return v;
}

static int32_t seta_logor(struct seta *c)
{
    int32_t v = seta_logand(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (!(c->p[0] == '|' && c->p[1] == '|')) break;
        c->p += 2;
        int32_t r = seta_logand(c);
        v = (v != 0 || r != 0) ? 1 : 0;
    }
    return v;
}

static int32_t seta_expr(struct seta *c)
{
    int32_t v = seta_logor(c);
    for (;;) {
        if (c->bad) return 0;
        seta_ws(c);
        if (*c->p == ',') { c->p++; v = seta_logor(c); continue; }
        break;
    }
    return v;
}

static void seta_itoa(char *out, int cap, int32_t v)
{
    char tmp[16];
    int t = 0, n = 0;
    uint32_t u;
    if (v < 0) { u = (uint32_t)(-(int64_t)v); out[n++] = '-'; }
    else u = (uint32_t)v;
    if (u == 0) tmp[t++] = '0';
    while (u > 0) { tmp[t++] = (char)('0' + u % 10); u /= 10; }
    while (t > 0 && n < cap - 1) out[n++] = tmp[--t];
    out[n] = '\0';
}

static int do_set_a(const char *arg, const char *who)
{
    while (*arg == ' ') arg++;
    char name[BAT_ENV_NAME];
    int nlen = 0, is_assign = 0;
    const char *eq = NULL;
    for (const char *q = arg; *q != '\0'; q++) {
        if (*q == '=') { eq = q; break; }
        if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') ||
              (*q >= '0' && *q <= '9') || *q == '_' || *q == ' ' || *q == '\t'))
            break;
    }
    if (eq != NULL) {
        const char *e = eq;
        while (e > arg && (e[-1] == ' ' || e[-1] == '\t')) e--;
        for (const char *q = arg; q < e && nlen < BAT_ENV_NAME - 1; q++)
            if (*q != ' ' && *q != '\t') name[nlen++] = *q;
        name[nlen] = '\0';
        if (nlen > 0) {
            int ok = 1;
            for (int k = 0; k < nlen; k++)
                if (!((name[k] >= 'a' && name[k] <= 'z') || (name[k] >= 'A' && name[k] <= 'Z') ||
                      (name[k] >= '0' && name[k] <= '9') || name[k] == '_')) ok = 0;
            if (ok) is_assign = 1;
        }
    }
    const char *expr = is_assign ? eq + 1 : arg;
    struct seta c; c.p = expr; c.bad = 0; c.why = 0;
    int32_t v = seta_expr(&c);
    seta_ws(&c);
    if (c.bad || *c.p != '\0') {
        const char *why = c.bad && c.why == 1 ? "division by zero" :
                          (c.bad && c.why == 2 ? "overflow" : "bad expression");
        put_line(c.bad && c.why == 1 ? "SET /A: DIVISION PAR ZERO." :
                 (c.bad && c.why == 2 ? "SET /A: DEPASSEMENT 32 BITS." :
                                        "SET /A: EXPRESSION INVALIDE."));
        serial_write("shell: ");
        serial_write(who);
        serial_write(" set /a refused - ");
        serial_write(why);
        serial_write("\n");
        shell_set_errorlevel(1);
        return 1;
    }
    char dec[16];
    seta_itoa(dec, sizeof dec, v);
    put_line(dec);
    if (is_assign) {
        if (!env_set(name, nlen, dec)) {
            put_line("SET IMPOSSIBLE: ENVIRONNEMENT PLEIN OU NOM VIDE");
            shell_set_errorlevel(1);
            return 1;
        }
        char folded[BAT_ENV_NAME];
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
