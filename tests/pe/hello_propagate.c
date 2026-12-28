/* WindClone — fault propagation example (v0.1.709), built with mingw-w64.
 *
 * HelloPropagate.exe proves that a fault raised in a function without an
 * __except scope is searched in the caller frames through their .pdata and
 * .xdata scope tables:
 *   1. prop_inner faults on a divide error, its own __finally is fin_pi;
 *   2. prop_mid's filter answers EXCEPTION_CONTINUE_SEARCH, the search climbs
 *      to prop_outer; fin_mid runs when its frame is left;
 *   3. prop_outer's first filter answers CONTINUE_SEARCH, its second filter
 *      catches with EXCEPTION_EXECUTE_HANDLER and receives the fault context
 *      (RIP = prop_fault); fin_out runs before the __except block, which
 *      returns 0x777.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_out;
static volatile LONG g_search;
static volatile LONG g_catch;
static volatile LONG g_fin;
static volatile LONG g_mask;
static volatile LONG g_ctx_ok;

extern int prop_outer(void);
extern char prop_fault[];

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(g_out, s, slen(s), &w, 0);
}

static void say_hex(unsigned long long v)
{
    static const char hex[] = "0123456789abcdef";
    char b[19];
    int n = 0;
    for (int shift = 60; shift >= 0; shift -= 4)
        b[n++] = hex[(v >> shift) & 0xF];
    b[n] = '\0';
    say(b);
}

static void say_dec(long v)
{
    char b[24];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0)
        b[n++] = '0';
    while (v > 0) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        char c = b[--n];
        WriteConsoleA(g_out, &c, 1, 0, 0);
    }
}

/* __finally blocks: scope tables in hello_propagate.S point at them. */
static void fin_hit(LONG bit, const char *name)
{
    g_fin++;
    g_mask |= bit;
    say("pe-prop: finally ");
    say(name);
    say("\r\n");
}

void fin_pi(void)  { fin_hit(0x1, "inner"); }
void fin_mid(void) { fin_hit(0x2, "mid"); }
void fin_out(void) { fin_hit(0x4, "outer"); }

/* Filters of the traversed frames: they only count and let the search go on. */
long prop_mid_filter(EXCEPTION_POINTERS *ep, void *frame)
{
    (void)ep;
    (void)frame;
    g_search++;
    say("pe-prop: mid filter continue\r\n");
    return EXCEPTION_CONTINUE_SEARCH;
}

long prop_outer_filter_search(EXCEPTION_POINTERS *ep, void *frame)
{
    (void)ep;
    (void)frame;
    g_search++;
    say("pe-prop: outer search filter continue\r\n");
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Catching filter of prop_outer: gets the fault context and takes the
 * handler. */
long prop_outer_filter_catch(EXCEPTION_POINTERS *ep, void *frame)
{
    g_catch++;
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    CONTEXT *ctx = ep->ContextRecord;
    int ok = er->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO &&
             (ULONG_PTR)er->ExceptionAddress == (ULONG_PTR)prop_fault &&
             (ULONG_PTR)ctx->Rip == (ULONG_PTR)prop_fault;
    if (ok)
        g_ctx_ok = 1;
    say("pe-prop: catch filter code=0x");
    say_hex(er->ExceptionCode);
    say(" rip=0x");
    say_hex((unsigned long long)(ULONG_PTR)ctx->Rip);
    say(" frame=0x");
    say_hex((unsigned long long)(ULONG_PTR)frame);
    say(ok ? " ctx=ok\r\n" : " ctx=bad\r\n");
    return EXCEPTION_EXECUTE_HANDLER;
}

void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-prop: start\r\n");

    int r = prop_outer();
    say("pe-prop: ret=0x");
    say_hex((unsigned long long)(unsigned long)r);
    say(" search=");
    say_dec(g_search);
    say(" catch=");
    say_dec(g_catch);
    say(" finallys=");
    say_dec(g_fin);
    say(" mask=0x");
    say_hex((unsigned long long)(unsigned long)g_mask);
    say(" ctx=");
    say_dec(g_ctx_ok);
    say("\r\n");
    (void)prop_fault;

    int ok = r == 0x777 && g_search == 2 && g_catch == 1 && g_fin == 3 &&
             g_mask == 0x7 && g_ctx_ok == 1;
    say(ok ? "pe-prop: OK propagated\r\n" : "pe-prop: FAIL\r\n");
    ExitProcess(ok ? 0 : 1);
}
