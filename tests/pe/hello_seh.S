/* WindClone — SEH probes and scope table for HelloSeh.exe (v0.1.692).
 *
 * mingw-w64's GCC has no __try/__except on x86_64, so the protected function
 * and its .pdata/.xdata metadata are written here the way an MSVC build lays
 * them out: a RUNTIME_FUNCTION, an UNWIND_INFO with UNW_FLAG_EHANDLER naming
 * __C_specific_handler through a `jmp [__imp___C_specific_handler]` thunk, and
 * a scope table of {Begin, End, Filter, JumpTarget}. The filter itself is C
 * code in hello_seh.c (win64 ABI: rcx = EXCEPTION_POINTERS*, rdx = establisher
 * frame). The probes give the vectored handler and the unhandled filter
 * faulting instructions with known labels so they can resume cleanly.
 *
 * SPDX-License-Identifier: MIT
 */
.intel_syntax noprefix
.text

/* Local thunk: a real compiler reaches __C_specific_handler through a stub
 * like this (ff 25 -> IAT slot). The runtime recognises it and walks the
 * scope table in the kernel, so the stub itself is never executed. */
seh_lang_handler:
    jmp qword ptr [rip + __imp___C_specific_handler]

/* Local entry point for the scope table: Windows stores image-base-relative
 * RVAs there, so the filter thunk is reached through a .rva entry. It forwards
 * the Win64 arguments (rcx = EXCEPTION_POINTERS*, rdx = establisher) as-is. */
seh_filter_thunk:
    jmp seh_filter

/* int veh_probe(void): 100 / 0 must be caught by the vectored handler,
 * which sets RAX = 0x5A5A and RIP = veh_div_after. */
.globl veh_probe
.globl veh_div_fault
.globl veh_div_after
veh_probe:
    mov eax, 100
    xor edx, edx
veh_div_fault:
    div edx
veh_div_after:
    ret

/* int uef_probe(void): 50 / 0 has no scope and no vectored match; the
 * unhandled exception filter sets RAX = 0x1234 and RIP = uef_div_after. */
.globl uef_probe
.globl uef_div_fault
.globl uef_div_after
uef_probe:
    mov eax, 50
    xor edx, edx
uef_div_fault:
    div edx
uef_div_after:
    ret

/* int seh_probe(int which): which == 1 divides by zero, which == 2 writes
 * one byte at 0x10 (access violation). Both sit inside two __except scopes
 * of the same function; the filter logs the exception and returns
 * EXCEPTION_EXECUTE_HANDLER, so control lands in the matching except block
 * with RSP = EstablisherFrame and the function returns 777 or 888. */
.globl seh_probe
.globl seh_filter
seh_probe:
    .seh_proc seh_probe
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
    test ecx, ecx
    cmp ecx, 1
    je .Ltry_div_begin
    cmp ecx, 2
    je .Ltry_av_begin
    cmp ecx, 3
    je .Ltry_raise_begin
    mov eax, -3
    jmp .Lseh_out
.Ltry_div_begin:
    mov eax, 100
    xor edx, edx
.Lseh_div_fault:
    div edx
.Ltry_div_end:
    mov eax, -1
    jmp .Lseh_out
.Lseh_except_div:
    mov eax, 777
    jmp .Lseh_out
.Ltry_av_begin:
    xor eax, eax
.Lseh_av_fault:
    mov byte ptr [rax + 0x10], 0x55
.Ltry_av_end:
    mov eax, -2
    jmp .Lseh_out
.Lseh_except_av:
    mov eax, 888
    jmp .Lseh_out
/* which == 3 raises a software exception (0xE0001234, 2 arguments) inside
 * its own scope: the filter records it and the except block returns 999. */
.Ltry_raise_begin:
    sub rsp, 8
    mov ecx, 0xE0001234
    xor edx, edx
    mov r8d, 2
    lea r9, [rip + seh_raise_args]
    call RaiseException
    add rsp, 8
    mov eax, -4
.Ltry_raise_end:
    jmp .Lseh_out
.Lseh_except_raise:
    mov eax, 999
.Lseh_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler seh_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lseh_scope:
    .long 3
    .rva .Ltry_div_begin
    .rva .Ltry_div_end
    .rva seh_filter_thunk
    .rva .Lseh_except_div
    .rva .Ltry_av_begin
    .rva .Ltry_av_end
    .rva seh_filter_thunk
    .rva .Lseh_except_av
    .rva .Ltry_raise_begin
    .rva .Ltry_raise_end
    .rva seh_filter_thunk
    .rva .Lseh_except_raise
    .text
    .seh_endproc

/* One absolute pointer keeps a .reloc directory in both builds: an image
 * linked with --enable-reloc-section but needing no fixup at all has no
 * .reloc, and the runtime refuses to load it away from its preferred base. */
    .section .rdata,"dr"
    .globl seh_reloc_anchor
seh_reloc_anchor:
    .quad seh_filter
    .globl seh_raise_args
seh_raise_args:
    .quad 0x1111
    .quad 0x2222
