/* WindClone — /bin/calc: the calculator every Windows desktop ships with.

 * A program window, a keypad you can actually press, and arithmetic done in
 * the program itself: no new syscall, no kernel help. It reads fd 0, which is
 * the claim that gives a program its keyboard while its window is on top (see
 * keyboard.h), and it repaints with `\f` — the same one-screen-per-draw escape
 * /bin/note uses.
 *
 * Fixed-point decimal (scale 1e9) so a decimal point works without an FPU:
 * the kernel is built with -mno-80387 and no FPU state is saved for ring 3.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define SCALE 1000000000LL
#define CALC_DIGITS 18
#define CALC_BOX    30
#define HIST_MAX 10

static char entry[CALC_DIGITS + 2];   /* digits typed since the last operator */
static int  entry_len;
static int  has_dot;
static long long acc;                 /* the left operand                      */
static char op;                      /* '+', '-', '*', '/' or 0               */
static long long shown;              /* the number on screen between keystrokes */
static int  error;                   /* a division by zero, until C is pressed */
static int  sci;                     /* scientific mode                       */

#define PI (3141592653LL)  /* pi * 1e9 */

static char hist[HIST_MAX][80];
static int  hist_n;

static long long parse_entry(void)
{
    long long v = 0;
    int scale = 0;
    int seen_dot = 0;
    for (int i = 0; i < entry_len; i++) {
        if (entry[i] == '.') { seen_dot = 1; continue; }
        v = v * 10 + (entry[i] - '0');
        if (seen_dot) scale++;
    }
    while (scale < 9) { v *= 10; scale++; }
    while (scale > 9) { v /= 10; scale--; }
    return v;
}

static int fmt_fx(long long v, char *out)
{
    int n = 0;
    int neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    long long intpart = v / SCALE;
    long long frac = v % SCALE;
    char tmp[24];
    int t = 0;
    if (intpart == 0) tmp[t++] = '0';
    long long m = intpart;
    if (m == 0) { tmp[t++] = '0'; }
    else {
        char r[24]; int rt = 0;
        while (m > 0) { r[rt++] = (char)('0' + (m % 10)); m /= 10; }
        while (rt > 0) tmp[t++] = r[--rt];
    }
    if (neg) out[n++] = '-';
    for (int i = 0; i < t; i++) out[n++] = tmp[i];
    /* trim trailing zeros in fraction */
    long long f = frac;
    char fr[10]; int ft = 0;
    for (int i = 0; i < 9; i++) { fr[ft++] = (char)('0' + (f % 10)); f /= 10; }
    /* reverse */
    for (int i = 0; i < 4; i++) { char c = fr[i]; fr[i] = fr[8-i]; fr[8-i] = c; }
    int last = 8;
    while (last >= 0 && fr[last] == '0') last--;
    if (last >= 0) {
        out[n++] = '.';
        for (int i = 0; i <= last; i++) out[n++] = fr[i];
    }
    out[n] = '\0';
    return n;
}

static long long current(void)
{
    if (entry_len > 0) return parse_entry();
    return shown;
}

static long long isqrt_ll(long long x)
{
    if (x < 0) x = 0;
    long long r = 0;
    for (long long b = 1LL << 31; b; b >>= 1) {
        if ((r | b) * (r | b) <= x) r |= b;
    }
    return r;
}

static long long fx_sqrt(long long x)
{
    if (x < 0) { error = 1; return 0; }
    /* sqrt of scaled: sqrt(x*SCALE)*sqrt(SCALE)? do Newton on scaled */
    long long r = isqrt_ll(x * SCALE);
    return r;
}

static long long fx_sin(long long deg)
{
    /* deg -> rad, Taylor */
    long long rad = deg * PI / 180; /* scaled rad */
    /* reduce */
    /* sin(x) series: x - x^3/6 + x^5/120 - ... */
    long long x = rad;
    long long x2 = (x * x) / SCALE;
    long long x3 = (x2 * x) / SCALE;
    long long term = x - x3 / 6;
    long long x5 = (x3 * x2) / SCALE;
    term += x5 / 120;
    long long x7 = (x5 * x2) / SCALE;
    term -= x7 / 5040;
    return term;
}

static long long fx_cos(long long deg)
{
    long long rad = deg * PI / 180;
    long long x = rad;
    long long x2 = (x * x) / SCALE;
    long long term = SCALE - x2 / 2;
    long long x4 = (x2 * x2) / SCALE;
    term += x4 / 24;
    long long x6 = (x4 * x2) / SCALE;
    term -= x6 / 720;
    return term;
}

static long long fx_tan(long long deg)
{
    long long c = fx_cos(deg);
    if (c == 0) { error = 1; return 0; }
    return (fx_sin(deg) * SCALE) / c;
}

static long long fx_ln(long long x)
{
    if (x <= 0) { error = 1; return 0; }
    /* ln(x) = 2*atanh((x-1)/(x+1)) */
    long long t = ((x - SCALE) * SCALE) / (x + SCALE);
    long long sum = t;
    long long t2 = (t * t) / SCALE;
    long long tn = t;
    for (int i = 3; i < 20; i += 2) {
        tn = (tn * t2) / SCALE;
        long long add = tn / i;
        if (i % 4 == 3) sum -= add; else sum += add;
    }
    return 2 * sum;
}

static long long fx_log10(long long x)
{
    /* log10 = ln/ln10 ; ln10 ~ 2.302585 */
    long long ln10 = 2302585093LL;
    return (fx_ln(x) * SCALE) / ln10;
}

static long long fx_exp(long long x)
{
    /* e^x series */
    long long term = SCALE;
    long long sum = SCALE;
    for (int i = 1; i < 20; i++) {
        term = (term * x) / (i == 1 ? 1 : i); /* approximate */
        /* redo cleanly */
    }
    /* redo clean */
    sum = SCALE;
    long long xpow = SCALE;
    long long f = 1;
    for (int i = 1; i < 25; i++) {
        xpow = (xpow * x) / SCALE;
        f *= i;
        sum += xpow / f;
    }
    return sum;
}

static long long apply(long long a, char o, long long b)
{
    if (o == '+') return a + b;
    if (o == '-') return a - b;
    if (o == '*') return (a * b) / SCALE;
    if (o == '/') {
        if (b == 0) { error = 1; return 0; }
        return (a * SCALE) / b;
    }
    if (o == '%') return (a * b) / 100 / SCALE; /* not standard; unused */
    return b;
}

static void reset(void)
{
    entry_len = 0;
    has_dot = 0;
    entry[0] = '\0';
    acc = 0;
    op = 0;
    shown = 0;
    error = 0;
}

static void log_op(long long a, char o, long long b, long long r)
{
    char line[80];
    unsigned n = 0;
    n = wc_app_str(line, n, "calc: ");
    n = wc_app_signed(line, n, a);
    line[n++] = ' '; line[n++] = o; line[n++] = ' ';
    n = wc_app_signed(line, n, b);
    n = wc_app_str(line, n, " = ");
    n = wc_app_signed(line, n, r);
    line[n++] = '\n';
    wc_write(1, line, n);
}

static void push_hist(const char *s)
{
    if (hist_n < HIST_MAX) hist_n++;
    for (int i = hist_n - 1; i > 0; i--) {
        int j = 0;
        while (hist[i-1][j] && j < 79) { hist[i][j] = hist[i-1][j]; j++; }
        hist[i][j] = '\0';
    }
    int j = 0;
    while (s[j] && j < 79) { hist[0][j] = s[j]; j++; }
    hist[0][j] = '\0';
}

static void equals(void)
{
    long long b = current();
    long long r;
    if (op == 0) { shown = b; entry_len = 0; has_dot = 0; entry[0]='\0'; return; }
    r = apply(acc, op, b);
    if (error) {
        wc_puts((wc_lang() ? "calc: division by zero\n" : "calc: division par zero\n"));
    } else {
        log_op(acc, op, b, r);
        char line[80]; int n = 0;
        n = wc_app_signed(line, n, acc); line[n++]=' '; line[n++]=op; line[n++]=' ';
        n = wc_app_signed(line, n, b); n = wc_app_str(line, n, " = ");
        n = wc_app_signed(line, n, r); line[n]='\0';
        push_hist(line);
        shown = r;
    }
    op = 0;
    entry_len = 0; has_dot = 0; entry[0]='\0';
}

static void digit(char c)
{
    if (error) reset();
    if (entry_len == 0 && shown != 0 && op == 0) {
        /* start fresh only if no pending op; keep shown as acc handled by op */
    }
    if (entry_len < CALC_DIGITS) {
        entry[entry_len++] = c;
        entry[entry_len] = '\0';
    }
}

static void do_decimal(void)
{
    if (error) reset();
    if (!has_dot) {
        if (entry_len == 0) { entry[entry_len++] = '0'; }
        entry[entry_len++] = '.';
        entry[entry_len] = '\0';
        has_dot = 1;
    }
}

static void do_func(char f)
{
    if (error) reset();
    long long v = current();
    long long r = 0;
    switch (f) {
        case 's': r = fx_sqrt(v); break;          /* sqrt */
        case 'q': r = (v * v) / SCALE; break;     /* square */
        case 'i': if (v == 0) { error=1; } else r = (SCALE * SCALE) / v; break; /* inverse */
        case 'n': r = -v; break;                   /* negate */
        case 'p': r = v / 100; break;             /* percent */
        case 'S': r = fx_sin(v); break;
        case 'C': r = fx_cos(v); break;
        case 'T': r = fx_tan(v); break;
        case 'l': r = fx_ln(v); break;
        case 'L': r = fx_log10(v); break;
        case 'e': r = fx_exp(v); break;
        case 'P': r = PI; break;
        default: r = v; break;
    }
    if (error) {
        wc_puts((wc_lang() ? "calc: error\n" : "calc: erreur\n"));
        reset();
        return;
    }
    /* apply as new entry/result */
    entry_len = 0; has_dot = 0; entry[0]='\0';
    shown = r;
    op = 0; acc = 0;
}

static void paint(void)
{
    char num[40];
    if (error) {
        wc_puts((wc_lang() ? "\f\n        CALCULATOR\n\n" : "\f\n        CALCULATRICE\n\n"));
        wc_puts((wc_lang() ? "   Cannot divide by zero\n\n" : "   Impossible de diviser par zero\n\n"));
        /* fall through to show keys */
    } else {
        if (entry_len > 0) {
            int n = 0;
            for (int i = 0; i < entry_len; i++) num[n++] = entry[i];
            num[n] = '\0';
        } else {
            fmt_fx(shown, num);
        }
        wc_puts("\f\n        CALCULATRICE\n\n");
        wc_puts("   +------------------------------+\n   |");
        int nn = 0; while (num[nn]) nn++;
        for (int i = 0; i < CALC_BOX - nn; i++) wc_puts(" ");
        wc_puts(num);
        wc_puts(" |\n   +------------------------------+\n\n");
    }
    wc_puts("     7   8   9   +    (s)qrt  (q)uad\n");
    wc_puts("     4   5   6   -    (i)nverse (n)eg\n");
    wc_puts("     1   2   3   *    (%)         (p)i\n");
    wc_puts("     0   .   =   /    (e)xp   (l)n (L)og\n");
    wc_puts((wc_lang() ? "\n     C  CLEAR   Q  QUIT   H  HIST\n" : "\n     C  EFFACER   Q  QUITTER   H  HIST\n"));
    if (sci) {
        wc_puts("     MODE SCIENTIFIQUE (S)in (C)os (T)an\n");
    } else {
        wc_puts((wc_lang() ? "     (S) SCIENTIFIC MODE\n" : "     (S) MODE SCIENTIFIQUE\n"));
    }
    wc_puts((wc_lang() ? "   HISTORY:\n" : "   HISTORIQUE :\n"));
    if (hist_n == 0) wc_puts("   (vide)\n");
    for (int i = 0; i < hist_n; i++) {
        wc_puts("   "); wc_puts(hist[i]); wc_puts("\n");
    }
}

static int handle(char c)
{
    if (c == 'q' || c == 'Q' || c == 3) return 0;
    if (c == 'c' || c == 'C') { reset(); return 1; }
    if (c == 27) { reset(); return 1; }
    if (c == 'h' || c == 'H') { hist_n = 0; return 1; }
    if (c == 's') { sci = !sci; return 1; }
    if (c == 'S') { do_func('S'); return 1; }
    if (c == 'C') { if (sci) { do_func('C'); return 1; } }
    if (c == 'T') { do_func('T'); return 1; }
    if (c == 'l') { do_func('l'); return 1; }
    if (c == 'L') { do_func('L'); return 1; }
    if (c == 'e') { do_func('e'); return 1; }
    if (c == 'i') { do_func('i'); return 1; }
    if (c == 'q') { do_func('q'); return 1; }
    if (c == 'n') { do_func('n'); return 1; }
    if (c == 'p') { do_func('P'); return 1; }
    if (c == '%') { do_func('p'); return 1; }
    if (c == 'r') { do_func('s'); return 1; } /* r for sqrt */

    if (c == '\b') {
        if (error) reset();
        else if (entry_len > 0) {
            if (entry[entry_len-1] == '.') has_dot = 0;
            entry_len--;
            entry[entry_len] = '\0';
        }
        return 1;
    }
    if (c == '=' || c == '\n') { equals(); return 1; }
    if (c >= '0' && c <= '9') { digit(c); return 1; }
    if (c == '.') { do_decimal(); return 1; }
    if (c == '+' || c == '-' || c == '*' || c == '/') {
        long long v;
        if (error) { reset(); return 1; }
        v = current();
        if (op != 0) v = apply(acc, op, v);
        if (error) { op = 0; entry_len = 0; has_dot = 0; entry[0]='\0'; return 1; }
        acc = v; shown = v; op = c;
        entry_len = 0; has_dot = 0; entry[0]='\0';
        return 1;
    }
    if (c == '(' || c == ')') {
        /* not supported in sequential mode; ignore */
        return 1;
    }
    return 1;
}

void _start(long argc, char **argv)
{
    (void)argc; (void)argv;
    reset();
    wc_puts((wc_lang() ? "calc: ready\n" : "calc: pret\n"));
    paint();
    for (;;) {
        char c = 0;
        if (wc_read(0, &c, 1) <= 0) continue;
        if (!handle(c)) { wc_puts((wc_lang() ? "calc: bye\n" : "calc: au revoir\n")); wc_exit(0); }
        paint();
    }
}
