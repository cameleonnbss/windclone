/* WindClone — Win32 SEH example (v0.1.692), built with mingw-w64.
 *
 * HelloSeh.exe proves the basic structured exception handling of the Win32
 * runtime:
 *   1. a vectored handler (AddVectoredExceptionHandler) sees a divide error
 *      first, fixes RAX and RIP in CONTEXT and returns CONTINUE_EXECUTION;
 *   2. __try/__except (scope table in hello_seh.S, filter seh_filter below)
 *      catches a divide by zero (0xC0000094) and an access violation
 *      (0xC0000005, write to 0x10) and jumps to the except block;
 *   3. SetUnhandledExceptionFilter catches a fault no other handler wants,
 *      fixes RAX/RIP and the program continues;
 *   4. RemoveVectoredExceptionHandler takes the vectored handler back out.
 *
 * -DSEH_CRASH builds HelloSehCrash.exe: the unhandled filter declines and the
 * program must end cleanly with "pe: exception unhandled" while the machine
 * keeps running.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_out;
static volatile LONG g_veh_seen;
static volatile LONG g_filter_seen;
static volatile LONG g_filter_code;
static volatile LONG g_filter_nparams;
static volatile ULONG_PTR g_filter_info0;
static volatile ULONG_PTR g_filter_info1;
static volatile ULONG_PTR g_filter_frame;
static volatile LONG g_uef_seen;
static volatile LONG g_uef_code;
static volatile LONG g_vch_calls;
static volatile LONG g_vch_code;
static volatile LONG g_vch_cont;

extern int veh_probe(void);
extern int uef_probe(void);
extern int seh_probe(int which);
extern long seh_filter(EXCEPTION_POINTERS *ep, void *frame);
extern char veh_div_fault[], veh_div_after[];
extern char uef_div_fault[], uef_div_after[];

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

static LONG CALLBACK MyVeh(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    CONTEXT *ctx = ep->ContextRecord;
    g_veh_seen++;
    if (er->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO &&
        (ULONG_PTR)er->ExceptionAddress == (ULONG_PTR)veh_div_fault) {
        say("pe-seh: veh caught divide by zero\r\n");
        ctx->Rax = 0x5A5A;
        ctx->Rip = (DWORD64)(ULONG_PTR)veh_div_after;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* v0.1.868: vectored continue handler. It must run after a handler answers
 * CONTINUE_EXECUTION and before execution resumes. On the first continuation
 * (the vectored handler's divide by zero) it edits the CONTEXT itself and
 * returns CONTINUE_EXECUTION; on the next one (unhandled filter) it declines
 * with CONTINUE_SEARCH and the runtime still resumes with the context. */
static LONG CALLBACK MyVch(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    CONTEXT *ctx = ep->ContextRecord;
    g_vch_calls++;
    g_vch_code = (LONG)er->ExceptionCode;
    say("pe-seh: vch called code=0x");
    say_hex(er->ExceptionCode);
    say(" count=");
    say_dec(g_vch_calls);
    say("\r\n");
    if (er->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO &&
        (ULONG_PTR)er->ExceptionAddress == (ULONG_PTR)veh_div_fault &&
        g_vch_calls == 1) {
        ctx->Rax = 0x5A5B;
        g_vch_cont++;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG CALLBACK MyUef(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    CONTEXT *ctx = ep->ContextRecord;
    g_uef_seen++;
    g_uef_code = (LONG)er->ExceptionCode;
    say("pe-seh: uef got code=0x");
    say_hex(er->ExceptionCode);
    say(" addr=0x");
    say_hex((unsigned long long)(ULONG_PTR)er->ExceptionAddress);
    say("\r\n");
    if (er->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO &&
        (ULONG_PTR)er->ExceptionAddress == (ULONG_PTR)uef_div_fault) {
        ctx->Rax = 0x1234;
        ctx->Rip = (DWORD64)(ULONG_PTR)uef_div_after;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Filter funclet called by __C_specific_handler with (EXCEPTION_POINTERS*,
 * EstablisherFrame). Records what it saw and asks for the except block. */
long seh_filter(EXCEPTION_POINTERS *ep, void *frame)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    g_filter_seen++;
    g_filter_code = (LONG)er->ExceptionCode;
    g_filter_nparams = (LONG)er->NumberParameters;
    g_filter_info0 = er->ExceptionInformation[0];
    g_filter_info1 = er->ExceptionInformation[1];
    g_filter_frame = (ULONG_PTR)frame;
    say("pe-seh: filter code=0x");
    say_hex(er->ExceptionCode);
    say(" nparams=");
    say_dec(g_filter_nparams);
    say(" info0=");
    say_dec((long)g_filter_info0);
    say(" info1=0x");
    say_hex((unsigned long long)g_filter_info1);
    say(" addr=0x");
    say_hex((unsigned long long)(ULONG_PTR)er->ExceptionAddress);
    say(" frame=0x");
    say_hex((unsigned long long)g_filter_frame);
    say("\r\n");
    return EXCEPTION_EXECUTE_HANDLER;
}

#ifdef SEH_CRASH
static LONG CALLBACK CrashUef(PEXCEPTION_POINTERS ep)
{
    PEXCEPTION_RECORD er = ep->ExceptionRecord;
    say("pe-seh: crash uef decline code=0x");
    say_hex(er->ExceptionCode);
    say("\r\n");
    return EXCEPTION_CONTINUE_SEARCH;
}

void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-seh: crash start\r\n");
    SetUnhandledExceptionFilter(CrashUef);
    int r = veh_probe();
    say("pe-seh: FAIL crash returned r=");
    say_dec(r);
    say("\r\n");
    ExitProcess(2);
}
#else
void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-seh: start\r\n");

    HANDLE hv = AddVectoredExceptionHandler(1, MyVeh);
    say("pe-seh: veh installed handle=0x");
    say_hex((unsigned long long)(ULONG_PTR)hv);
    say("\r\n");
    HANDLE hvc = AddVectoredContinueHandler(1, MyVch);
    say("pe-seh: vch installed handle=0x");
    say_hex((unsigned long long)(ULONG_PTR)hvc);
    say("\r\n");
    int rveh = veh_probe();
    say("pe-seh: veh result=0x");
    say_hex((unsigned long long)(ULONG_PTR)rveh);
    say("\r\n");

    int rdiv = seh_probe(1);
    say("pe-seh: div ret=");
    say_dec(rdiv);
    say(" code=0x");
    say_hex((unsigned long long)(unsigned long)g_filter_code);
    say(" frame=0x");
    say_hex((unsigned long long)g_filter_frame);
    say("\r\n");

    int rav = seh_probe(2);
    say("pe-seh: av ret=");
    say_dec(rav);
    say(" code=0x");
    say_hex((unsigned long long)(unsigned long)g_filter_code);
    say(" nparams=");
    say_dec(g_filter_nparams);
    say(" info0=");
    say_dec((long)g_filter_info0);
    say(" cr2=0x");
    say_hex((unsigned long long)g_filter_info1);
    say("\r\n");
    long av_code = g_filter_code;
    long av_np = g_filter_nparams;
    ULONG_PTR av_i0 = g_filter_info0, av_i1 = g_filter_info1;

    /* Software exception: RaiseException(0xE0001234, 0, 2, args) is caught by
     * the third scope of seh_probe; the filter receives the code and the two
     * arguments in EXCEPTION_RECORD. */
    int rraise = seh_probe(3);
    say("pe-seh: raise ret=");
    say_dec(rraise);
    say(" code=0x");
    say_hex((unsigned long long)(unsigned long)g_filter_code);
    say(" nparams=");
    say_dec(g_filter_nparams);
    say(" info0=0x");
    say_hex((unsigned long long)g_filter_info0);
    say(" info1=0x");
    say_hex((unsigned long long)g_filter_info1);
    say("\r\n");

    HANDLE prev = SetUnhandledExceptionFilter(MyUef);
    say("pe-seh: uef installed prev=0x");
    say_hex((unsigned long long)(ULONG_PTR)prev);
    say("\r\n");
    int ruef = uef_probe();
    say("pe-seh: uef result=0x");
    say_hex((unsigned long long)(ULONG_PTR)ruef);
    say(" code=0x");
    say_hex((unsigned long long)(unsigned long)g_uef_code);
    say("\r\n");

    LONG vch_removed = RemoveVectoredExceptionHandler(hvc);
    long vch_calls = g_vch_calls, vch_cont = g_vch_cont;
    long vch_code = g_vch_code;
    LONG removed = RemoveVectoredExceptionHandler(hv);
    say("pe-seh: veh removed=");
    say_dec(removed);
    say(" veh seen=");
    say_dec(g_veh_seen);
    say(" filters=");
    say_dec(g_filter_seen);
    say(" vch removed=");
    say_dec(vch_removed);
    say(" calls=");
    say_dec(vch_calls);
    say(" cont=");
    say_dec(vch_cont);
    say("\r\n");

    int ok = (rveh == 0x5A5B && g_veh_seen == 5 &&
              rdiv == 777 && rav == 888 && g_filter_seen == 3 &&
              (unsigned long)av_code == EXCEPTION_ACCESS_VIOLATION &&
              av_np == 2 && av_i0 == 1 && av_i1 == 0x10 &&
              rraise == 999 && (unsigned long)g_filter_code == 0xE0001234UL &&
              g_filter_nparams == 2 && g_filter_info0 == 0x1111 &&
              g_filter_info1 == 0x2222 && g_filter_frame >= 0x400000UL &&
              g_filter_frame < 0x80000000UL &&
              ruef == 0x1234 && g_uef_seen == 1 &&
              (unsigned long)g_uef_code == EXCEPTION_INT_DIVIDE_BY_ZERO &&
              vch_removed == 1 && vch_calls == 2 &&
              (unsigned long)vch_code == EXCEPTION_INT_DIVIDE_BY_ZERO &&
              vch_cont == 1 && removed == 1);
    say(ok ? "pe-seh: OK all handled\r\n" : "pe-seh: FAIL\r\n");
    ExitProcess(ok ? 0 : 1);
}
#endif
