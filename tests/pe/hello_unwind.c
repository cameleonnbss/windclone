/* WindClone — full stack unwind example (v0.1.702), built with mingw-w64.
 *
 * HelloUnwind.exe proves the SEH unwinding of the Win32 runtime:
 *   1. a __try/__finally scope runs its finally block on the normal path and
 *      when the runtime leaves the scope during an exception (a fault inside
 *      the finally scope is caught by an enclosing __try/__except: the
 *      nested finally runs before the __except block);
 *   2. RtlUnwind unwinds two frames (simple_b's finally, then simple_a's
 *      target), RtlUnwindEx unwinds three frames (chain_c, chain_b, then the
 *      target inside chain_a) and each __finally runs once;
 *   3. a filter that returns EXCEPTION_CONTINUE_EXECUTION fixes the faulting
 *      registers and execution resumes at the faulting instruction;
 *   4. RtlUnwindEx called from a filter unwinds the intermediate frames (their
 *      __finally run once), stages the landing context the filter then edits
 *      and resumes with CONTINUE_EXECUTION without returning through them.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_out;
static volatile LONG g_fin_count;
static volatile LONG g_fin_mask;
static volatile LONG g_cont_filters;

extern int fin_probe(int mode);
extern int chain_a(void);
extern int simple_a(void);
extern int cont_probe(void);
extern char fin_fault[], cont_fault[];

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

/* __finally blocks: the scope tables in hello_unwind.S point at these C
 * functions, the runtime runs them in ring 3 when the scope is left. Bits:
 * A=0x01 B=0x02 C=0x04 F=0x08 SA=0x10 SB=0x20 RUMID=0x40 RUIN=0x80. */
static void fin_hit(LONG bit, const char *name)
{
    g_fin_count++;
    g_fin_mask |= bit;
    say("pe-unwind: finally ");
    say(name);
    say("\r\n");
}

void fin_a(void)  { fin_hit(0x01, "A"); }
void fin_b(void)  { fin_hit(0x02, "B"); }
void fin_c(void)  { fin_hit(0x04, "C"); }
void fin_f(void)  { fin_hit(0x08, "F"); }
void fin_sa(void) { fin_hit(0x10, "SA"); }
void fin_sb(void) { fin_hit(0x20, "SB"); }
void fin_rmid(void) { fin_hit(0x40, "RUMID"); }
void fin_ruin(void) { fin_hit(0x80, "RUIN"); }

/* v0.1.716: RtlUnwindEx called from the filter of ru_outer. The filter
 * unwinds the two frames between the fault and ru_outer, gets back the
 * landing CONTEXT, replaces RDX and answers CONTINUE_EXECUTION. */
static volatile LONG g_ru_filters;
static volatile LONG g_ru_ctx_ok;
static volatile LONG g_ru_landed;

extern int ru_outer(void);
extern char ru_fault[], ru_resume[];

long ru_landed(long rdx)
{
    g_ru_landed = 1;
    say("pe-unwind: ru landed rdx=0x");
    say_hex((unsigned long long)rdx);
    say("\r\n");
    return rdx == 0x1234 ? 0x999 : -8;
}

long unwind_filter_ru(EXCEPTION_POINTERS *ep, void *frame)
{
    CONTEXT *ctx = ep->ContextRecord;
    g_ru_filters++;
    say("pe-unwind: ru filter rtlunwindex\r\n");
    RtlUnwindEx(frame, (void *)ru_resume, 0, (void *)0x99, 0, 0);
    int ok = (ULONG_PTR)ctx->Rip == (ULONG_PTR)ru_resume &&
             (ULONG_PTR)ctx->Rsp == (ULONG_PTR)frame &&
             (ULONG_PTR)ctx->Rax == 0x99;
    if (ok)
        g_ru_ctx_ok = 1;
    say("pe-unwind: ru filter ctx ");
    say(ok ? "ok" : "bad");
    say(" finallys=");
    say_dec(g_fin_count);
    say("\r\n");
    ctx->Rdx = 0x1234;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* Filter of the outer __try/__except in fin_probe: always takes the except
 * block; the runtime runs the nested __finally (fin_f) before jumping. */
long unwind_filter(EXCEPTION_POINTERS *ep, void *frame)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    say("pe-unwind: except filter code=0x");
    say_hex(er->ExceptionCode);
    say(" addr=0x");
    say_hex((unsigned long long)(ULONG_PTR)er->ExceptionAddress);
    say(" frame=0x");
    say_hex((unsigned long long)(ULONG_PTR)frame);
    say("\r\n");
    return EXCEPTION_EXECUTE_HANDLER;
}

/* Filter of cont_probe: fixes RCX and RAX and asks to continue at the
 * faulting instruction itself (RIP untouched). */
long unwind_filter_cont(EXCEPTION_POINTERS *ep, void *frame)
{
    (void)frame;
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    CONTEXT *ctx = ep->ContextRecord;
    if (er->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO &&
        (ULONG_PTR)er->ExceptionAddress == (ULONG_PTR)cont_fault) {
        g_cont_filters++;
        say("pe-unwind: cont filter rcx=7 rax=100\r\n");
        ctx->Rcx = 7;
        ctx->Rax = 100;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-unwind: start\r\n");

    int rn = fin_probe(0);
    say("pe-unwind: normal ret=0x");
    say_hex((unsigned long long)(unsigned long)rn);
    say(" finallys=");
    say_dec(g_fin_count);
    say("\r\n");

    int rf = fin_probe(1);
    say("pe-unwind: fault ret=0x");
    say_hex((unsigned long long)(unsigned long)rf);
    say(" finallys=");
    say_dec(g_fin_count);
    say(" mask=0x");
    say_hex((unsigned long long)(unsigned long)g_fin_mask);
    say("\r\n");
    (void)fin_fault;

    int rs = simple_a();
    say("pe-unwind: rtlu ret=0x");
    say_hex((unsigned long long)(unsigned long)rs);
    say(" finallys=");
    say_dec(g_fin_count);
    say(" mask=0x");
    say_hex((unsigned long long)(unsigned long)g_fin_mask);
    say("\r\n");

    int rc = chain_a();
    say("pe-unwind: chain ret=0x");
    say_hex((unsigned long long)(unsigned long)rc);
    say(" finallys=");
    say_dec(g_fin_count);
    say(" mask=0x");
    say_hex((unsigned long long)(unsigned long)g_fin_mask);
    say("\r\n");

    int rcont = cont_probe();
    say("pe-unwind: cont ret=");
    say_dec(rcont);
    say(" filters=");
    say_dec(g_cont_filters);
    say("\r\n");

    int rru = ru_outer();
    say("pe-unwind: ru ret=0x");
    say_hex((unsigned long long)(unsigned long)rru);
    say(" filters=");
    say_dec(g_ru_filters);
    say(" finallys=");
    say_dec(g_fin_count);
    say("\r\n");
    (void)ru_fault;
    (void)ru_resume;

    int ok = (rn == 0x111 && rf == 0x222 && rs == 0x5555 && rc == 0xAAAA &&
              g_fin_count == 9 && g_fin_mask == 0xFF &&
              rcont == 14 && g_cont_filters == 1 &&
              rru == 0x999 && g_ru_filters == 1 && g_ru_ctx_ok == 1 &&
              g_ru_landed == 1);
    say(ok ? "pe-unwind: OK unwound\r\n" : "pe-unwind: FAIL\r\n");
    ExitProcess(ok ? 0 : 1);
}
