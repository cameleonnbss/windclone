/* WindClone — basic structured exception handling for PE32+ programs (v0.1.692).
 *
 * The Windows x64 ABI describes every non-leaf function with a RUNTIME_FUNCTION
 * entry in the image's exception directory (`.pdata`) pointing at an
 * UNWIND_INFO record in `.xdata`. `__try`/`__except` adds a handler flag and a
 * "scope table" of {begin, end, filter, jump target} records that
 * `__C_specific_handler` walks when the dispatcher calls it.
 *
 * This header holds the pure decoding half: it never touches page tables, ring
 * 3 or the scheduler, so the host test (tests/cxx/win32_seh_test.c) can prove
 * the lookups and the virtual prologue unwind with hand-built records. The
 * runtime in win32.c turns those results into ring-3 upcalls.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_SEH_H
#define WINDCLONE_WIN32_SEH_H

#include <stdint.h>

/* NTSTATUS values a hardware fault becomes on Windows. */
#define SEH_EXC_ACCESS_VIOLATION  0xC0000005u
#define SEH_EXC_STACK_OVERFLOW    0xC00000FDu
#define SEH_EXC_ILLEGAL_INSN      0xC000001Du
#define SEH_EXC_PRIV_INSN         0xC0000096u
#define SEH_EXC_DIVIDE_BY_ZERO    0xC0000094u
#define SEH_EXC_BREAKPOINT        0x80000003u
#define SEH_EXC_SINGLE_STEP       0x80000004u

/* Values an exception filter returns. */
#define SEH_CONTINUE_EXECUTION    (-1)
#define SEH_CONTINUE_SEARCH       0
#define SEH_EXECUTE_HANDLER       1

/* Way the filter's parent decides to stop the program (wcabi.h signals). */
#define SEH_SIGILL   4
#define SEH_SIGTRAP  5
#define SEH_SIGFPE   8
#define SEH_SIGSEGV  11

/* x64 CONTEXT offsets (CONTEXT is 0x4D0 bytes, 16-byte aligned). */
#define SEH_CTX_FLAGS     0x30
#define SEH_CTX_MXCSR     0x34
#define SEH_CTX_SEGCS     0x38
#define SEH_CTX_EFLAFS    0x44
#define SEH_CTX_RAX       0x78
#define SEH_CTX_RCX       0x80
#define SEH_CTX_RDX       0x88
#define SEH_CTX_RBX       0x90
#define SEH_CTX_RSP       0x98
#define SEH_CTX_RBP       0xA0
#define SEH_CTX_RSI       0xA8
#define SEH_CTX_RDI       0xB0
#define SEH_CTX_R8        0xB8
#define SEH_CTX_R9        0xC0
#define SEH_CTX_R10       0xC8
#define SEH_CTX_R11       0xD0
#define SEH_CTX_R12       0xD8
#define SEH_CTX_R13       0xE0
#define SEH_CTX_R14       0xE8
#define SEH_CTX_R15       0xF0
#define SEH_CTX_RIP       0xF8
#define SEH_CTX_SIZE      0x4D0
#define SEH_CTX_ALL       0x0010001Fu   /* AMD64 | CONTROL|INTEGER|SEGMENTS|FP|DEBUG */

/* x64 EXCEPTION_RECORD layout (0x98 bytes) and EXCEPTION_POINTERS. */
#define SEH_EXR_CODE      0x00
#define SEH_EXR_FLAGS     0x04
#define SEH_EXR_NEXT      0x08
#define SEH_EXR_ADDR      0x10
#define SEH_EXR_NPARAMS   0x18
#define SEH_EXR_INFO      0x20
#define SEH_EXR_SIZE      0x98
/* EXCEPTION_POINTERS = { EXCEPTION_RECORD *ExceptionRecord, CONTEXT *ContextRecord }. */
#define SEH_PTRS_SIZE     0x10

/* UNWIND_INFO flag bits (byte 0, high 5 bits). */
#define SEH_UNW_EHANDLER  0x1
#define SEH_UNW_UHANDLER  0x2
#define SEH_UNW_CHAININFO 0x4

/* UNWIND_CODE ops. */
#define SEH_UWOP_PUSH_NONVOL     0
#define SEH_UWOP_ALLOC_LARGE     1
#define SEH_UWOP_ALLOC_SMALL     2
#define SEH_UWOP_SET_FPREG       3
#define SEH_UWOP_SAVE_NONVOL     4
#define SEH_UWOP_SAVE_NONVOL_FAR 5
#define SEH_UWOP_EPILOG          6
#define SEH_UWOP_SPARE           7
#define SEH_UWOP_SAVE_XMM128     8
#define SEH_UWOP_SAVE_XMM128_FAR 9
#define SEH_UWOP_PUSH_MACHFRAME  10

static inline uint32_t seh_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t seh_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

/* Which NTSTATUS code a CPU vector becomes, plus the Unix signal used if the
 * exception stays unhandled (matches the kernel's ELF fault mapping). */
static inline uint32_t seh_code_for_vector(uint32_t vector, int *sig)
{
    switch (vector) {
    case 0:  if (sig) *sig = SEH_SIGFPE;  return SEH_EXC_DIVIDE_BY_ZERO;
    case 1:  if (sig) *sig = SEH_SIGTRAP; return SEH_EXC_SINGLE_STEP;
    case 3:  if (sig) *sig = SEH_SIGTRAP; return SEH_EXC_BREAKPOINT;
    case 6:  if (sig) *sig = SEH_SIGILL;  return SEH_EXC_ILLEGAL_INSN;
    case 12: if (sig) *sig = SEH_SIGSEGV; return SEH_EXC_STACK_OVERFLOW;
    case 13: if (sig) *sig = SEH_SIGSEGV; return SEH_EXC_ACCESS_VIOLATION;
    case 14: if (sig) *sig = SEH_SIGSEGV; return SEH_EXC_ACCESS_VIOLATION;
    default: if (sig) *sig = SEH_SIGSEGV; return SEH_EXC_ACCESS_VIOLATION;
    }
}

/* Find the RUNTIME_FUNCTION entry (12 bytes: Begin, End, Unwind RVA) whose
 * range contains `control_rva`. Returns 1 and fills the outputs on a hit. */
static inline int seh_find_runtime(const uint8_t *pdata, uint32_t pdata_size,
                                   uint32_t control_rva,
                                   uint32_t *begin, uint32_t *end,
                                   uint32_t *unwind_rva)
{
    if (pdata == 0 || pdata_size < 12)
        return 0;
    uint32_t n = pdata_size / 12;
    if (n > 65536)
        n = 65536;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *r = pdata + i * 12;
        uint32_t b = seh_le32(r), e = seh_le32(r + 4);
        if (e <= b)
            continue;
        if (control_rva >= b && control_rva < e) {
            if (begin) *begin = b;
            if (end) *end = e;
            if (unwind_rva) *unwind_rva = seh_le32(r + 8);
            return 1;
        }
    }
    return 0;
}

struct seh_unwind_info {
    uint8_t flags;          /* UNW_FLAG_* */
    uint8_t prolog;         /* SizeOfProlog */
    uint8_t ncodes;         /* CountOfCodes (slots of 2 bytes) */
    uint8_t frame_reg;      /* 0 = none, else x64 register number */
    uint8_t frame_off;      /* scaled by 16 */
    const uint8_t *codes;   /* first UNWIND_CODE slot */
    uint32_t handler_rva;   /* 0 when the function has no handler */
    const uint8_t *handler_data;   /* scope table for __C_specific_handler */
    uint32_t handler_data_size;
};

/* Decode the UNWIND_INFO header and locate the handler RVA + handler data.
 * Returns 1 on success, 0 when the record is malformed, chained or a version
 * this runtime does not understand. */
static inline int seh_parse_unwind(const uint8_t *u, uint32_t max_len,
                                   struct seh_unwind_info *out)
{
    if (u == 0 || max_len < 4)
        return 0;
    if ((u[0] & 7) != 1)              /* UNWIND_INFO version 1 only */
        return 0;
    uint8_t flags = (uint8_t)(u[0] >> 3);
    if (flags & SEH_UNW_CHAININFO)
        return 0;
    uint8_t ncodes = u[2];
    uint32_t slots = ncodes ? (uint32_t)((ncodes + 1u) & ~1u) : 0u;
    if (4u + slots * 2u > max_len)
        return 0;
    out->flags = flags;
    out->prolog = u[1];
    out->ncodes = ncodes;
    out->frame_reg = (uint8_t)(u[3] & 0xF);
    out->frame_off = (uint8_t)(u[3] >> 4);
    out->codes = u + 4;
    out->handler_rva = 0;
    out->handler_data = 0;
    out->handler_data_size = 0;
    if (flags & (SEH_UNW_EHANDLER | SEH_UNW_UHANDLER)) {
        uint32_t at = 4u + slots * 2u;
        if (at + 4u > max_len)
            return 0;
        out->handler_rva = seh_le32(u + at);
        out->handler_data = u + at + 4u;
        out->handler_data_size = max_len - at - 4u;
    }
    return 1;
}

/* Walk the unwind codes (sorted by descending CodeOffset) and compute the
 * EstablisherFrame: the RSP value at the end of the prologue, i.e. the stack
 * base the `__except` block expects in RSP when the dispatcher jumps to its
 * JumpTarget. `rsp` is the faulting RSP and `frame_reg_val` the faulting value
 * of the frame register (unused when the function has none).
 *
 * Supported: PUSH_NONVOL, ALLOC_SMALL, ALLOC_LARGE, SET_FPREG, SAVE_NONVOL(_FAR),
 * SAVE_XMM128(_FAR) (the saves do not change RSP). A fault inside the prologue,
 * PUSH_MACHFRAME, EPILOG and unknown ops make the answer unsupported (0).
 * Returns 1 and stores the establisher in *out on success. */
static inline int seh_establisher(const struct seh_unwind_info *ui,
                                  uint32_t control_rva, uint32_t begin_rva,
                                  uint64_t rsp, uint64_t frame_reg_val,
                                  uint64_t *out)
{
    if (ui == 0 || out == 0 || control_rva < begin_rva)
        return 0;
    uint32_t off = control_rva - begin_rva;
    if (off < ui->prolog)               /* fault while the frame is built */
        return 0;
    uint64_t v = rsp;
    uint64_t delta = 0;
    unsigned i = 0;
    while (i < ui->ncodes) {
        const uint8_t *c = ui->codes + i * 2;
        uint8_t code_off = c[0];
        uint8_t op = (uint8_t)(c[1] & 0xF);        /* UNWIND_CODE byte 1: low nibble = op */
        uint8_t op_info = (uint8_t)(c[1] >> 4);    /* high nibble = OpInfo */
        unsigned slots = 1;
        uint64_t size = 0;
        switch (op) {
        case SEH_UWOP_PUSH_NONVOL:
            size = 8;
            break;
        case SEH_UWOP_ALLOC_LARGE:
            if (op_info == 0) {
                slots = 2;
                if (i + slots > ui->ncodes) return 0;
                size = (uint64_t)seh_le16(c + 2) * 8u;
            } else if (op_info == 1) {
                slots = 3;
                if (i + slots > ui->ncodes) return 0;
                size = (uint64_t)seh_le16(c + 2) |
                       ((uint64_t)seh_le16(c + 4) << 16);
            } else {
                return 0;
            }
            break;
        case SEH_UWOP_ALLOC_SMALL:
            size = (uint64_t)op_info * 8u + 8u;
            break;
        case SEH_UWOP_SET_FPREG:
            if (ui->frame_reg == 0 || ui->frame_reg > 15)
                return 0;
            break;
        case SEH_UWOP_SAVE_NONVOL:
            slots = 2;
            break;
        case SEH_UWOP_SAVE_NONVOL_FAR:
            slots = 3;
            break;
        case SEH_UWOP_SAVE_XMM128:
            slots = 2;
            break;
        case SEH_UWOP_SAVE_XMM128_FAR:
            slots = 3;
            break;
        default:
            return 0;                   /* EPILOG, SPARE, MACHFRAME, unknown */
        }
        if (i + slots > ui->ncodes)
            return 0;
        (void)code_off;
        if (op == SEH_UWOP_SET_FPREG) {
            v = frame_reg_val - (uint64_t)ui->frame_off * 16u;
        } else if (size != 0) {
            v += size;
            delta += size;
        }
        i += slots;
    }
    if (v < delta || (v - delta) < 0x1000)
        return 0;
    *out = v - delta;
    return 1;
}

/* Return the idx-th scope record of a C-specific handler table that covers
 * `control_rva`. Record layout: { Begin, End, Filter, JumpTarget } (RVAs).
 * A record with Filter == 0 is a __finally scope: its JumpTarget is run on
 * normal exit and while the scope is left during an unwind. Returns 1 and
 * fills the RVAs on a hit; begin_rva/end_rva (optional) give the protected
 * range so a caller can tell scopes nested inside another one. */
static inline int seh_scope_record(const uint8_t *tbl, uint32_t len,
                                   uint32_t control_rva, unsigned idx,
                                   uint32_t *filter_rva, uint32_t *target_rva,
                                   uint32_t *begin_rva, uint32_t *end_rva)
{
    if (tbl == 0 || len < 4)
        return 0;
    uint32_t count = seh_le32(tbl);
    if (count == 0 || count > 64 || 4u + count * 16u > len)
        return 0;
    unsigned seen = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *r = tbl + 4u + i * 16u;
        uint32_t b = seh_le32(r), e = seh_le32(r + 4);
        if (e <= b || control_rva < b || control_rva >= e)
            continue;
        if (seen == idx) {
            if (filter_rva) *filter_rva = seh_le32(r + 8);
            if (target_rva) *target_rva = seh_le32(r + 12);
            if (begin_rva) *begin_rva = b;
            if (end_rva) *end_rva = e;
            return 1;
        }
        seen++;
    }
    return 0;
}

static inline int seh_scope_at(const uint8_t *tbl, uint32_t len,
                               uint32_t control_rva, unsigned idx,
                               uint32_t *filter_rva, uint32_t *target_rva)
{
    return seh_scope_record(tbl, len, control_rva, idx, filter_rva, target_rva,
                            0, 0);
}

/* Is [ib, ie) strictly inside [ob, oe)? Used to pick the __finally scopes
 * nested inside the __except scope that takes the exception. */
static inline int seh_range_inside(uint32_t ib, uint32_t ie,
                                   uint32_t ob, uint32_t oe)
{
    return ib >= ob && ie <= oe && (ib > ob || ie < oe);
}

#endif
