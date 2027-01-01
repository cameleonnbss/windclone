/* WindClone console startup and tiny shims for picol (MIT).
 * picol.c is the unmodified BSD-3-Clause Picol 2 by Salvatore Sanfilippo;
 * the few C library helpers it needs but WIN32.DLL does not export
 * (isupper, strtod) are implemented here in plain C, and the stack probe
 * is a no-op because the whole user stack is mapped by the loader. */
typedef int (*wc_main_fn)(int, char **);
extern int main(int argc, char **argv);
extern int *__p___argc(void);
extern char ***__p___argv(void);
extern void ExitProcess(unsigned int code);

void __main(void) {}

__attribute__((naked)) void ___chkstk_ms(void)
{
    __asm__ volatile("ret");
}

static int wc_isupper(int c)
{
    return c >= 'A' && c <= 'Z';
}

/* ctype.h imports isupper through the IAT; provide that import slot. */
int (*__imp_isupper)(int) = wc_isupper;

static int wc_isdigit(int c)
{
    return c >= '0' && c <= '9';
}

/* Simple decimal strtod: sign, digits, fraction, exponent. */
double __mingw_strtod(const char *s, char **end)
{
    const char *p = s;
    double v = 0.0;
    int neg = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '+' || *p == '-') {
        neg = (*p == '-');
        p++;
    }
    int any = 0;
    while (wc_isdigit(*p)) {
        v = v * 10.0 + (double)(*p - '0');
        p++;
        any = 1;
    }
    if (*p == '.') {
        p++;
        double scale = 0.1;
        while (wc_isdigit(*p)) {
            v += (double)(*p - '0') * scale;
            scale *= 0.1;
            p++;
            any = 1;
        }
    }
    if (any && (*p == 'e' || *p == 'E')) {
        const char *e = p + 1;
        int eneg = 0, exp = 0;
        if (*e == '+' || *e == '-') {
            eneg = (*e == '-');
            e++;
        }
        if (wc_isdigit(*e)) {
            while (wc_isdigit(*e)) {
                exp = exp * 10 + (*e - '0');
                e++;
            }
            while (exp-- > 0)
                v = eneg ? v / 10.0 : v * 10.0;
            p = e;
        }
    }
    if (end != 0)
        *end = (char *)(any ? p : s);
    return neg ? -v : v;
}

void mainCRTStartup(void)
{
    int argc = 0;
    char **argv = 0;
    int *ac = __p___argc();
    char ***av = __p___argv();
    if (ac != 0) argc = *ac;
    if (av != 0) argv = *av;
    int rc = main(argc, argv);
    ExitProcess((unsigned int)rc);
}
