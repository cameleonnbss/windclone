/* Host test for the SEH decoding helpers (v0.1.692).
 *
 * Builds RUNTIME_FUNCTION, UNWIND_INFO and scope tables by hand and checks
 * the same lookups and the virtual prologue unwind the Win32 runtime uses for
 * __try/__except. SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "win32_seh.h"

static int fails;
static int checks;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    /* --- RUNTIME_FUNCTION lookup --------------------------------------- */
    uint8_t pdata[36];
    memset(pdata, 0, sizeof pdata);
    put32(pdata + 0, 0x1000); put32(pdata + 4, 0x1100); put32(pdata + 8, 0x2000);
    put32(pdata + 12, 0x1200); put32(pdata + 16, 0x1300); put32(pdata + 20, 0x2100);
    put32(pdata + 24, 0x1400); put32(pdata + 28, 0x1400); put32(pdata + 32, 0x2200);
    uint32_t b = 0, e = 0, u = 0;
    check(seh_find_runtime(pdata, sizeof pdata, 0x1000, &b, &e, &u) == 1 &&
          b == 0x1000 && e == 0x1100 && u == 0x2000, "runtime entry first");
    check(seh_find_runtime(pdata, sizeof pdata, 0x1250, &b, &e, &u) == 1 &&
          b == 0x1200 && e == 0x1300 && u == 0x2100, "runtime entry second");
    check(seh_find_runtime(pdata, sizeof pdata, 0x1100, &b, &e, &u) == 0,
          "runtime entry end is exclusive");
    check(seh_find_runtime(pdata, sizeof pdata, 0x1400, &b, &e, &u) == 0,
          "empty runtime entry ignored");
    check(seh_find_runtime(pdata, sizeof pdata, 0x9000, &b, &e, &u) == 0,
          "runtime entry absent");
    check(seh_find_runtime(pdata, 8, 0x1050, &b, &e, &u) == 0,
          "pdata too small");

    /* --- UNWIND_INFO + establisher (shape of seh_probe in hello_seh.S) -- */
    /* 09 09 04 05 | 09 52 | 05 30 | 04 03 | 01 50 | handler 10 1a 00 00 */
    static const uint8_t uinfo[] = {
        0x09, 0x09, 0x04, 0x05,
        0x09, 0x52,             /* offset 9: ALLOC_SMALL 0x30 */
        0x05, 0x30,             /* offset 5: PUSH_NONVOL rbx  */
        0x04, 0x03,             /* offset 4: SET_FPREG        */
        0x01, 0x50,             /* offset 1: PUSH_NONVOL rbp  */
        0x10, 0x1a, 0x00, 0x00, /* handler RVA                */
        0x02, 0x00, 0x00, 0x00, /* scope count 2              */
    };
    struct seh_unwind_info ui;
    check(seh_parse_unwind(uinfo, sizeof uinfo, &ui) == 1, "unwind parsed");
    check(ui.flags == SEH_UNW_EHANDLER && ui.prolog == 9 && ui.ncodes == 4 &&
          ui.frame_reg == 5 && ui.frame_off == 0, "unwind fields");
    check(ui.handler_rva == 0x1a10, "handler RVA at aligned offset");
    check(ui.handler_data == uinfo + 16 && ui.handler_data_size == 4,
          "handler data follows handler RVA");
    uint64_t est = 0;
    /* Fault at function offset 0x22 (body): RSP = rbp - 0x38. */
    check(seh_establisher(&ui, 0x1a2f + 0x22, 0x1a2f,
                          0x7fff0000ULL - 0x38, 0x7fff0000ULL, &est) == 1 &&
          est == 0x7fff0000ULL - 0x38, "establisher from frame pointer");
    /* Dynamic push below RSP must not move the establisher (SET_FPREG). */
    check(seh_establisher(&ui, 0x1a2f + 0x40, 0x1a2f,
                          0x7fff0000ULL - 0x78, 0x7fff0000ULL, &est) == 1 &&
          est == 0x7fff0000ULL - 0x38, "establisher ignores dynamic stack");
    /* Fault inside the prologue is refused. */
    check(seh_establisher(&ui, 0x1a2f + 3, 0x1a2f,
                          0x7fff0000ULL, 0x7fff0000ULL, &est) == 0,
          "fault in prologue unsupported");

    /* No frame register: push rbx; sub rsp, 0x20 (GCC sample). */
    static const uint8_t u_nofp[] = {
        0x01, 0x08, 0x03, 0x00,
        0x08, 0x32,             /* offset 8: ALLOC_SMALL 0x20 */
        0x04, 0x03,             /* offset 4: SET_FPREG (none used?) */
        0x01, 0x50,
    };
    (void)u_nofp;
    /* Clean record: push rbx at 1; sub rsp, 0x28 at 5. */
    static const uint8_t u_plain[] = {
        0x01, 0x05, 0x02, 0x00,
        0x05, 0x42,             /* offset 5: ALLOC_SMALL (4*8+8 = 0x28) */
        0x01, 0x30,             /* offset 1: PUSH_NONVOL rbx            */
    };
    struct seh_unwind_info up;
    check(seh_parse_unwind(u_plain, sizeof u_plain, &up) == 1 &&
          up.handler_rva == 0 && up.handler_data == 0, "plain unwind no handler");
    uint64_t rsp = 0x7ff00000ULL - 0x30;
    check(seh_establisher(&up, 0x2050, 0x2000, rsp, 0, &est) == 1 &&
          est == 0x7ff00000ULL - 0x30, "establisher without frame register");

    /* ALLOC_LARGE: OpInfo 0 -> one slot (size*8); OpInfo 1 -> 32-bit size. */
    static const uint8_t u_large0[] = {
        0x01, 0x07, 0x02, 0x00,
        0x07, 0x10, 0x20, 0x00, /* offset 7: ALLOC_LARGE, 0x20 * 8 = 0x100 */
    };
    struct seh_unwind_info ul0;
    check(seh_parse_unwind(u_large0, sizeof u_large0, &ul0) == 1, "alloc_large0 parsed");
    check(seh_establisher(&ul0, 0x1010, 0x1000, 0x5000, 0, &est) == 1 &&
          est == 0x5000, "alloc_large size * 8");
    static const uint8_t u_large1[] = {
        0x01, 0x07, 0x03, 0x00,
        0x07, 0x11, 0x00, 0x02, 0x01, 0x00, /* low 0x0200, high 1 -> 0x10200 */
        0x00, 0x00,                         /* pad: CountOfCodes=3 rounds to 4 slots */
    };
    /* OpInfo 1: next two slots = low 16, high 16 -> 0x0100 | (0x0002 << 16) */
    struct seh_unwind_info ul1;
    uint16_t lo = seh_le16(u_large1 + 6), hi = seh_le16(u_large1 + 8);
    uint64_t want = (uint64_t)lo | ((uint64_t)hi << 16);
    check(seh_parse_unwind(u_large1, sizeof u_large1, &ul1) == 1, "alloc_large1 parsed");
    check(seh_establisher(&ul1, 0x1010, 0x1000, 0x1000000ULL + want, 0, &est) == 1 &&
          est == 0x1000000ULL + want, "alloc_large 32-bit size");

    /* Malformed records are refused. */
    static const uint8_t bad_ver[] = { 0x02, 0x05, 0x00, 0x00 };
    check(seh_parse_unwind(bad_ver, sizeof bad_ver, &ui) == 0, "bad version refused");
    static const uint8_t bad_chain[] = { 0x21, 0x05, 0x00, 0x00, 0, 0, 0, 0 };
    check(seh_parse_unwind(bad_chain, sizeof bad_chain, &ui) == 0, "chain info refused");
    static const uint8_t bad_trunc[] = { 0x01, 0x05, 0x02, 0x00, 0x01 };
    check(seh_parse_unwind(bad_trunc, sizeof bad_trunc, &ui) == 0, "truncated codes refused");
    static const uint8_t bad_mach[] = {
        0x01, 0x01, 0x01, 0x00, 0x01, 0x0A, 0x00, 0x00, /* UWOP_PUSH_MACHFRAME */
    };
    struct seh_unwind_info um;
    check(seh_parse_unwind(bad_mach, sizeof bad_mach, &um) == 1 &&
          seh_establisher(&um, 0x1010, 0x1000, 0x5000, 0, &est) == 0,
          "push_machframe unsupported");

    /* --- scope table --------------------------------------------------- */
    uint8_t scope[4 + 3 * 16];
    memset(scope, 0, sizeof scope);
    put32(scope, 3);
    /* rec0: 0x1a40..0x1a48 -> filter 0x1a16, target 0x1a5b */
    put32(scope + 4 + 0, 0x1a40); put32(scope + 4 + 4, 0x1a48);
    put32(scope + 4 + 8, 0x1a16); put32(scope + 4 + 12, 0x1a5b);
    /* rec1: 0x1a60..0x1a66 -> filter 0x1a16, target 0x1a6f */
    put32(scope + 4 + 16, 0x1a60); put32(scope + 4 + 20, 0x1a66);
    put32(scope + 4 + 24, 0x1a16); put32(scope + 4 + 28, 0x1a6f);
    /* rec2: nested 0x1a40..0x1a44 -> target 0x1a99 */
    put32(scope + 4 + 32, 0x1a40); put32(scope + 4 + 36, 0x1a44);
    put32(scope + 4 + 40, 0x1a16); put32(scope + 4 + 44, 0x1a99);
    uint32_t f = 0, t = 0;
    check(seh_scope_at(scope, sizeof scope, 0x1a42, 0, &f, &t) == 1 &&
          f == 0x1a16 && t == 0x1a5b, "scope 0 filter and target");
    check(seh_scope_at(scope, sizeof scope, 0x1a42, 1, &f, &t) == 1 &&
          t == 0x1a99, "nested scope 1 target");
    check(seh_scope_at(scope, sizeof scope, 0x1a42, 2, &f, &t) == 0,
          "no third matching scope");
    check(seh_scope_at(scope, sizeof scope, 0x1a64, 0, &f, &t) == 1 &&
          t == 0x1a6f, "scope 1 target");
    check(seh_scope_at(scope, sizeof scope, 0x1a50, 0, &f, &t) == 0,
          "fault outside every scope");
    check(seh_scope_at(scope, sizeof scope, 0x1a48, 0, &f, &t) == 0,
          "scope end exclusive");
    check(seh_scope_at(scope, 12, 0x1a42, 0, &f, &t) == 0, "truncated scope refused");
    uint8_t scope_bad[4];
    put32(scope_bad, 100);
    check(seh_scope_at(scope_bad, sizeof scope_bad, 0x1a42, 0, &f, &t) == 0,
          "absurd scope count refused");

    /* --- __finally scopes and nesting (lot 0.1.702) -------------------- */
    uint8_t fscope[4 + 2 * 16];
    memset(fscope, 0, sizeof fscope);
    put32(fscope, 2);
    /* outer __except: 0x2000..0x2040, filter 0x1010, target 0x1200 */
    put32(fscope + 4 + 0, 0x2000); put32(fscope + 4 + 4, 0x2040);
    put32(fscope + 4 + 8, 0x1010); put32(fscope + 4 + 12, 0x1200);
    /* inner __finally: 0x2010..0x2020, filter 0, target 0x1300 */
    put32(fscope + 4 + 16, 0x2010); put32(fscope + 4 + 20, 0x2020);
    put32(fscope + 4 + 24, 0);      put32(fscope + 4 + 28, 0x1300);
    uint32_t fb = 0, fe = 0;
    check(seh_scope_record(fscope, sizeof fscope, 0x2018, 0, &f, &t, &fb, &fe) == 1 &&
          f == 0x1010 && t == 0x1200 && fb == 0x2000 && fe == 0x2040,
          "except scope record with its range");
    check(seh_scope_record(fscope, sizeof fscope, 0x2018, 1, &f, &t, &fb, &fe) == 1 &&
          f == 0 && t == 0x1300 && fb == 0x2010 && fe == 0x2020,
          "finally scope has filter 0 and its target");
    check(seh_scope_record(fscope, sizeof fscope, 0x2030, 0, &f, &t, &fb, &fe) == 1 &&
          f == 0x1010, "finally scope not matched outside its range");
    check(seh_scope_record(fscope, sizeof fscope, 0x2018, 2, &f, &t, &fb, &fe) == 0,
          "no third record");
    check(seh_range_inside(0x2010, 0x2020, 0x2000, 0x2040) == 1,
          "finally range inside except range");
    check(seh_range_inside(0x2000, 0x2040, 0x2000, 0x2040) == 0,
          "same range is not strictly inside");
    check(seh_range_inside(0x1ff0, 0x2020, 0x2000, 0x2040) == 0,
          "overlapping range refused");

    /* --- vector to NTSTATUS + signal ----------------------------------- */
    int sig = 0;
    check(seh_code_for_vector(0, &sig) == SEH_EXC_DIVIDE_BY_ZERO && sig == SEH_SIGFPE,
          "vector 0 -> divide by zero / SIGFPE");
    check(seh_code_for_vector(14, &sig) == SEH_EXC_ACCESS_VIOLATION && sig == SEH_SIGSEGV,
          "vector 14 -> access violation / SIGSEGV");
    check(seh_code_for_vector(6, &sig) == SEH_EXC_ILLEGAL_INSN && sig == SEH_SIGILL,
          "vector 6 -> illegal instruction / SIGILL");
    check(seh_code_for_vector(13, &sig) == SEH_EXC_ACCESS_VIOLATION && sig == SEH_SIGSEGV,
          "vector 13 -> access violation / SIGSEGV");
    check(seh_code_for_vector(3, &sig) == SEH_EXC_BREAKPOINT && sig == SEH_SIGTRAP,
          "vector 3 -> breakpoint / SIGTRAP");

    printf("win32_seh_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
