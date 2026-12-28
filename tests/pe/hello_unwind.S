/* WindClone — stack unwind probes for HelloUnwind.exe (v0.1.702, issue #146).
 *
 * mingw-w64's GCC has no __try/__finally or RtlUnwind/__except scopes on
 * x86_64, so the protected functions, their .pdata/.xdata metadata and their
 * scope tables are written here the way an MSVC build lays them out:
 *   - a scope record {Begin, End, Filter, JumpTarget} with Filter == 0 is a
 *     __finally scope: its JumpTarget is a plain C function (fin_a, fin_b...)
 *     that the runtime calls in ring 3 while the scope is left, and that the
 *     normal path calls too (call fin_x right after the __try body);
 *   - a non-zero Filter is a __try/__except scope whose filter is a C
 *     function (unwind_filter, unwind_filter_cont);
 *   - chain_a -> chain_b -> chain_c call RtlUnwindEx(chain_a frame, target in
 *     chain_a) inside a __try/__finally in each frame;
 *   - simple_a -> simple_b do the same with the 4-argument RtlUnwind.
 * Every function keeps the same prologue as hello_seh.S (establisher frame =
 * rbp - 0x38) so the virtual unwind of the runtime can walk the chain.
 *
 * SPDX-License-Identifier: MIT
 */
.intel_syntax noprefix
.text

/* Language handler thunk: __C_specific_handler reached through the IAT. The
 * runtime recognises it and walks the scope table in the kernel. */
unwind_lang_handler:
    jmp qword ptr [rip + __imp___C_specific_handler]

/* Jump targets and filter thunks stored as RVAs in the scope tables. */
unwind_filter_thunk:
    jmp unwind_filter
unwind_filter_cont_thunk:
    jmp unwind_filter_cont
fin_a_thunk:
    jmp fin_a
fin_b_thunk:
    jmp fin_b
fin_c_thunk:
    jmp fin_c
fin_f_thunk:
    jmp fin_f
fin_sa_thunk:
    jmp fin_sa
fin_sb_thunk:
    jmp fin_sb
ru_filter_thunk:
    jmp unwind_filter_ru
fin_ruin_thunk:
    jmp fin_ruin
fin_rmid_thunk:
    jmp fin_rmid
ru_landed_thunk:
    jmp ru_landed

/* int fin_probe(int mode)
 *   mode 0: __try/__finally left by the normal path -> fin_f runs once, the
 *           function returns 0x111.
 *   mode 1: a divide error inside the inner __try/__finally (fin_f) of an
 *           outer __try/__except -> unwind_filter answers EXCEPTION_EXECUTE_
 *           HANDLER, the runtime runs fin_f, then jumps to the __except block
 *           which returns 0x222. */
.globl fin_probe
.globl fin_fault
fin_probe:
    .seh_proc fin_probe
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
    jne .Lfin_e_begin
    call fin_f_thunk
    mov eax, 0x111
    jmp .Lfin_out
.Lfin_e_begin:
.Lfin_f_begin:
    mov eax, 100
    xor edx, edx
fin_fault:
    div edx
.Lfin_f_end:
    call fin_f_thunk
    mov eax, 0x112
    jmp .Lfin_out
.Lfin_e_end:
.Lfin_except:
    mov eax, 0x222
.Lfin_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lfin_scope:
    .long 2
    /* outer __try/__except: E */
    .rva .Lfin_e_begin
    .rva .Lfin_e_end
    .rva unwind_filter_thunk
    .rva .Lfin_except
    /* inner __try/__finally: F (strictly inside E) */
    .rva .Lfin_f_begin
    .rva .Lfin_f_end
    .long 0
    .rva fin_f_thunk
    .text
    .seh_endproc

/* int chain_a(void): frame A, __try { chain_b } __finally { fin_a }.
 * Target of the RtlUnwindEx walk: .Lca_finally_ip runs fin_a then returns
 * 0xAAAA with A's own epilogue. */
.globl chain_a
chain_a:
    .seh_proc chain_a
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
    lea rcx, [rbp - 0x38]
    lea rdx, [rip + .Lca_finally_ip]
.Lca_try_begin:
    call chain_b
    nop
.Lca_try_end:
    /* only reached when RtlUnwindEx refused the request */
    call fin_a_thunk
    mov eax, -1
    jmp .Lca_out
.Lca_finally_ip:
chain_a_target:
    call fin_a_thunk
    mov eax, 0xAAAA
.Lca_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lca_scope:
    .long 1
    .rva .Lca_try_begin
    .rva .Lca_try_end
    .long 0
    .rva fin_a_thunk
    .text
    .seh_endproc

/* chain_b: forwards A's frame and target address in rcx/rdx to chain_c. */
.globl chain_b
chain_b:
    .seh_proc chain_b
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lcb_try_begin:
    call chain_c
    nop
.Lcb_try_end:
    call fin_b_thunk
    mov eax, 0xBBBB
    jmp .Lcb_out
.Lcb_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lcb_scope:
    .long 1
    .rva .Lcb_try_begin
    .rva .Lcb_try_end
    .long 0
    .rva fin_b_thunk
    .text
    .seh_endproc

/* chain_c(rcx = target frame, rdx = target IP): calls
 * RtlUnwindEx(rcx, rdx, NULL, 0x333, NULL, NULL) inside __try/__finally. */
.globl chain_c
chain_c:
    .seh_proc chain_c
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
    xor r8d, r8d
    mov r9d, 0x333
.Lcc_try_begin:
    sub rsp, 0x38
    mov qword ptr [rsp + 0x20], 0
    mov qword ptr [rsp + 0x28], 0
    call RtlUnwindEx
    add rsp, 0x38
    nop
.Lcc_try_end:
    /* only reached when RtlUnwindEx refused the request */
    call fin_c_thunk
    mov eax, 0xCCCC
    jmp .Lcc_out
.Lcc_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lcc_scope:
    .long 1
    .rva .Lcc_try_begin
    .rva .Lcc_try_end
    .long 0
    .rva fin_c_thunk
    .text
    .seh_endproc

/* int simple_a(void) / simple_b: two-frame walk driven by RtlUnwind
 * (TargetFrame, TargetIp, NULL, 0x44). simple_b is unwound, simple_a is the
 * target frame and returns 0x5555 from its finally path. */
.globl simple_a
simple_a:
    .seh_proc simple_a
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
    lea rcx, [rbp - 0x38]
    lea rdx, [rip + .Lsa_finally_ip]
.Lsa_try_begin:
    call simple_b
    nop
.Lsa_try_end:
    call fin_sa_thunk
    mov eax, -2
    jmp .Lsa_out
.Lsa_finally_ip:
simple_a_target:
    call fin_sa_thunk
    mov eax, 0x5555
.Lsa_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lsa_scope:
    .long 1
    .rva .Lsa_try_begin
    .rva .Lsa_try_end
    .long 0
    .rva fin_sa_thunk
    .text
    .seh_endproc

.globl simple_b
simple_b:
    .seh_proc simple_b
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
    xor r8d, r8d
    mov r9d, 0x44
.Lsb_try_begin:
    sub rsp, 0x28
    call RtlUnwind
    add rsp, 0x28
    nop
.Lsb_try_end:
    call fin_sb_thunk
    mov eax, 0xDDDD
    jmp .Lsb_out
.Lsb_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lsb_scope:
    .long 1
    .rva .Lsb_try_begin
    .rva .Lsb_try_end
    .long 0
    .rva fin_sb_thunk
    .text
    .seh_endproc

/* int cont_probe(void): 100 / 0 inside __try/__except (div ecx with ECX = 0).
 * unwind_filter_cont returns EXCEPTION_CONTINUE_EXECUTION after setting
 * RCX = 7 and RAX = 100; execution resumes at the faulting div instruction
 * itself and the function returns 100 / 7 = 14. The __except block is never
 * entered. */
.globl cont_probe
cont_probe:
    .seh_proc cont_probe
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lcont_try_begin:
    mov eax, 100
    xor edx, edx
    xor ecx, ecx
    .globl cont_fault
cont_fault:
    div ecx
.Lcont_try_end:
    jmp .Lcont_out
.Lcont_except:
    mov eax, -3
.Lcont_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lcont_scope:
    .long 1
    .rva .Lcont_try_begin
    .rva .Lcont_try_end
    .rva unwind_filter_cont_thunk
    .rva .Lcont_except
    .text
    .seh_endproc

/* int ru_outer(void): v0.1.715, RtlUnwindEx called from a filter.
 *   ru_outer:  __try { ru_mid() } __except (unwind_filter_ru) { ... }
 *   ru_mid:    __try { ru_inner() } __finally { fin_rmid }
 *   ru_inner:  __try { 100 / 0 } __finally { fin_ruin }
 * The filter of ru_outer calls RtlUnwindEx(E_O, ru_resume, NULL, 0x99, NULL,
 * NULL): the runtime walks ru_inner and ru_mid (running fin_ruin then
 * fin_rmid once each), stages RIP = ru_resume / RSP = E_O / RAX = 0x99 in
 * the CONTEXT it hands back to the filter, and RtlUnwindEx returns to the
 * filter. The filter checks that context, replaces RDX with 0x1234 and
 * answers EXCEPTION_CONTINUE_EXECUTION: execution resumes at ru_resume with
 * the filter's RDX and returns 0x999 without returning through the unwound
 * frames. */
.globl ru_outer
.globl ru_resume
ru_outer:
    .seh_proc ru_outer
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lro_try_begin:
    call ru_mid
    nop
.Lro_try_end:
    mov eax, -4
    jmp .Lro_out
.Lro_except:
    mov eax, -5
.Lro_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
.Lro_resume:
ru_resume:
    mov ecx, edx
    call ru_landed_thunk
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lro_scope:
    .long 1
    .rva .Lro_try_begin
    .rva .Lro_try_end
    .rva ru_filter_thunk
    .rva .Lro_except
    .text
    .seh_endproc

.globl ru_mid
ru_mid:
    .seh_proc ru_mid
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lrm_try_begin:
    call ru_inner
    nop
.Lrm_try_end:
    call fin_rmid_thunk
    mov eax, -6
.Lrm_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lrm_scope:
    .long 1
    .rva .Lrm_try_begin
    .rva .Lrm_try_end
    .long 0
    .rva fin_rmid_thunk
    .text
    .seh_endproc

.globl ru_inner
.globl ru_fault
ru_inner:
    .seh_proc ru_inner
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lri_try_begin:
    mov eax, 100
    xor edx, edx
ru_fault:
    div edx
.Lri_try_end:
    call fin_ruin_thunk
    mov eax, -7
.Lri_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler unwind_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lri_scope:
    .long 1
    .rva .Lri_try_begin
    .rva .Lri_try_end
    .long 0
    .rva fin_ruin_thunk
    .text
    .seh_endproc

/* One absolute pointer keeps a .reloc directory in the image. */
    .section .rdata, "dr"
    .globl unwind_reloc_anchor
unwind_reloc_anchor:
    .quad fin_a
