/* WindClone — /bin/calc: the calculator every Windows desktop ships with.
 *
 * A program window, a keypad you can actually press, and integer arithmetic
 * done in the program itself: no new syscall, no kernel help. It reads fd 0,
 * which is the claim that gives a program its keyboard while its window is on
 * top (see keyboard.h), and it repaints with `\f` — the same one-screen-per-
 * draw escape /bin/note uses. So the chain Win+R -> `calc` -> `2+3=` is a real
 * program with a real pid and a real window, which is exactly what the Run
 * dialog was added to launch.
 *
 * What it deliberately is not: floating point. The kernel is built with
 * -mno-80387 and no FPU state is saved for ring 3, so a program that touched
 * an x87 register would fault. Integer arithmetic is the honest scope, and
 * the help line says so instead of pretending a decimal point works.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define CALC_DIGITS 16
#define CALC_BOX    28

static char entry[CALC_DIGITS];   /* digits typed since the last operator   */
static int  entry_len;
static long acc;                  /* the left operand                       */
static char op;                   /* '+', '-', '*', '/' or 0                */
static long shown;                /* the number on screen between keystrokes */
static int  error;                /* a division by zero, until C is pressed  */

#define HIST_MAX 10
static char hist[HIST_MAX][64];
static int  hist_n;

static int fmt_long(long v, char *out)
{
    char tmp[24];
    int t = 0, n = 0;
    unsigned long mag;

    if (v < 0) {
        out[n++] = '-';
        mag = 0UL - (unsigned long)v;
    } else {
        mag = (unsigned long)v;
    }
    do {
        tmp[t++] = (char)('0' + (mag % 10));
        mag /= 10;
    } while (mag != 0 && t < (int)sizeof tmp);
    while (t > 0)
        out[n++] = tmp[--t];
    out[n] = '\0';
    return n;
}

static long entry_value(void)
{
    long v = 0;

    for (int i = 0; i < entry_len; i++)
        v = v * 10 + (entry[i] - '0');
    return v;
}

/* What the screen is showing, and what an operator takes as its operand. */
static long current(void)
{
    return entry_len > 0 ? entry_value() : shown;
}

static long apply(long a, char o, long b)
{
    if (o == '+') return a + b;
    if (o == '-') return a - b;
    if (o == '*') return a * b;
    if (o == '/') {
        if (b == 0) {
            error = 1;
            return 0;
        }
        return a / b;
    }
    return b;
}

static void reset(void)
{
    entry_len = 0;
    acc = 0;
    op = 0;
    shown = 0;
    error = 0;
}

/* One whole screen per draw, so the window repaints instead of scrolling away
 * from itself. The value is right-aligned in a fixed box: the digit count
 * changing must not move the frame around it. */
static void paint(void)
{
    char num[24];
    int n;

    if (error) {
        num[0] = 'E'; num[1] = 'R'; num[2] = 'R'; num[3] = 'E';
        num[4] = 'U'; num[5] = 'R'; num[6] = '\0';
        n = 6;
    } else if (entry_len > 0) {
        for (n = 0; n < entry_len; n++)
            num[n] = entry[n];
        num[n] = '\0';
    } else {
        n = fmt_long(shown, num);
    }

    wc_puts("\f\n        CALCULATRICE\n\n");
    wc_puts("   +----------------------------+\n   |");
    for (int i = 0; i < CALC_BOX - n - 1; i++)
        wc_puts(" ");
    wc_write(STDOUT_FILENO, num, (unsigned long)n);
    wc_puts(" |\n   +----------------------------+\n\n");
    wc_puts("     7   8   9   +\n");
    wc_puts("     4   5   6   -\n");
    wc_puts("     1   2   3   *\n");
    wc_puts("     0       =   /\n\n");
    wc_puts("     C  EFFACER   Q  QUITTER\n\n");
    wc_puts("   H  EFFACER L'HISTORIQUE\n");
    wc_puts("   ENTIERS : PAS DE VIRGULE SUR CETTE MACHINE.\n\n");
    wc_puts("   HISTORIQUE :\n");
    if (hist_n == 0)
        wc_puts("   (vide)\n");
    for (int i = 0; i < hist_n; i++) {
        wc_puts("   ");
        wc_puts(hist[i]);
        wc_puts("\n");
    }
}

static void log_op(long a, char o, long b, long r)
{
    char line[64];
    unsigned n = 0;

    n = wc_app_str(line, n, "calc: ");
    n = wc_app_signed(line, n, a);
    line[n++] = ' ';
    line[n++] = o;
    line[n++] = ' ';
    n = wc_app_signed(line, n, b);
    n = wc_app_str(line, n, " = ");
    n = wc_app_signed(line, n, r);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static void equals(void)
{
    long b = current();
    long r;

    if (op == 0) {
        shown = b;
        entry_len = 0;
        return;
    }

    r = apply(acc, op, b);
    if (error) {
        wc_puts("calc: division par zero\n");
    } else {
        log_op(acc, op, b, r);
        shown = r;
        /* history */
        char line[64];
        unsigned n = 0;
        n = wc_app_signed(line, n, acc);
        line[n++] = ' ';
        line[n++] = op;
        line[n++] = ' ';
        n = wc_app_signed(line, n, b);
        n = wc_app_str(line, n, " = ");
        n = wc_app_signed(line, n, r);
        line[n] = '\0';
        if (hist_n < HIST_MAX) hist_n++;
        for (int i = hist_n - 1; i > 0; i--) {
            int j = 0;
            while (hist[i-1][j] && j < 63) { hist[i][j] = hist[i-1][j]; j++; }
            hist[i][j] = '\0';
        }
        int j = 0;
        while (line[j] && j < 63) { hist[0][j] = line[j]; j++; }
        hist[0][j] = '\0';
    }
    op = 0;
    entry_len = 0;
}

static void digit(char c)
{
    if (error)
        reset();
    if (entry_len == 0)
        shown = 0;
    if (entry_len < CALC_DIGITS - 1)
        entry[entry_len++] = c;
}

/* Returns 0 when the program should stop. */
static int handle(char c)
{
    if (c == 'q' || c == 'Q' || c == 3)
        return 0;

    if (c == 'c' || c == 'C') {
        reset();
        return 1;
    }
    if (c == 27) {
        reset();
        return 1;
    }
    if (c == 'h' || c == 'H') {
        hist_n = 0;
        return 1;
    }
    if (c == '\b') {
        if (error) {
            reset();
        } else if (entry_len > 0) {
            entry_len--;
        }
        return 1;
    }
    if (c == '=' || c == '\n') {
        equals();
        return 1;
    }
    if (c >= '0' && c <= '9') {
        digit(c);
        return 1;
    }
    if (c == '+' || c == '-' || c == '*' || c == '/') {
        long v;

        if (error) {
            reset();
            return 1;
        }
        v = current();
        if (op != 0)
            v = apply(acc, op, v);
        if (error) {
            op = 0;
            entry_len = 0;
            return 1;
        }
        acc = v;
        shown = v;
        op = c;
        entry_len = 0;
        return 1;
    }
    return 1;
}

void _start(long argc, char **argv)
{
    (void)argc;
    (void)argv;

    reset();
    wc_puts("calc: ready\n");
    paint();

    for (;;) {
        char c = 0;

        if (wc_read(STDIN_FILENO, &c, 1) <= 0)
            continue;
        if (!handle(c)) {
            wc_puts("calc: bye\n");
            wc_exit(0);
        }
        paint();
    }
}
