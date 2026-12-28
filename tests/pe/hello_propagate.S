/* WindClone — fault propagation probes for HelloPropagate.exe (v0.1.709).
 *
 * A divide error raised in prop_inner (a function with only a __finally
 * scope, no __except) must be searched in the caller frames:
 *   prop_inner: __try { 100 / 0 } __finally { fin_pi }   (no filter)
 *   prop_mid:   __try/__except E_mid (filter -> CONTINUE_SEARCH) around a
 *               __try/__finally F_mid around the call to prop_inner;
 *   prop_outer: E_search (filter -> CONTINUE_SEARCH), E_catch (filter ->
 *               EXECUTE_HANDLER, JumpTarget returns 0x777) and F_out (a
 *               __finally nested inside E_catch) around the call to prop_mid.
 * The runtime must walk prop_inner -> prop_mid -> prop_outer, run fin_pi,
 * fin_mid, then fin_out before jumping to the catching target in prop_outer.
 *
 * Same prologue as hello_seh.S / hello_unwind.S so the runtime's virtual
 * unwind can walk every frame.
 *
 * SPDX-License-Identifier: MIT
 */
.intel_syntax noprefix
.text

prop_lang_handler:
    jmp qword ptr [rip + __imp___C_specific_handler]

prop_mid_filter_thunk:
    jmp prop_mid_filter
prop_outer_search_thunk:
    jmp prop_outer_filter_search
prop_outer_catch_thunk:
    jmp prop_outer_filter_catch
fin_pi_thunk:
    jmp fin_pi
fin_mid_thunk:
    jmp fin_mid
fin_out_thunk:
    jmp fin_out

/* int prop_inner(void): faults on 100 / 0 inside __try/__finally (fin_pi).
 * It has no __except scope, so the search must climb to its callers. */
.globl prop_inner
.globl prop_fault
prop_inner:
    .seh_proc prop_inner
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lpi_begin:
    mov eax, 100
    xor edx, edx
prop_fault:
    div edx
.Lpi_end:
    call fin_pi_thunk
    mov eax, 0x111
.Lpi_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler prop_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lpi_scope:
    .long 1
    .rva .Lpi_begin
    .rva .Lpi_end
    .long 0
    .rva fin_pi_thunk
    .text
    .seh_endproc

/* int prop_mid(void): E_mid's filter answers CONTINUE_SEARCH, so the search
 * keeps climbing to prop_outer; leaving this frame later runs fin_mid. */
.globl prop_mid
prop_mid:
    .seh_proc prop_mid
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lpm_e_begin:
.Lpm_f_begin:
    call prop_inner
    nop
.Lpm_f_end:
.Lpm_e_end:
    call fin_mid_thunk
    mov eax, 0x666
    jmp .Lpm_out
.Lpm_except:
    mov eax, 0x555
.Lpm_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler prop_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lpm_scope:
    .long 2
    /* E_mid: __try/__except whose filter continues the search */
    .rva .Lpm_e_begin
    .rva .Lpm_e_end
    .rva prop_mid_filter_thunk
    .rva .Lpm_except
    /* F_mid: __try/__finally strictly inside E_mid */
    .rva .Lpm_f_begin
    .rva .Lpm_f_end
    .long 0
    .rva fin_mid_thunk
    .text
    .seh_endproc

/* int prop_outer(void): first scope keeps searching, second scope catches
 * and lands on .Lpo_except, returning 0x777. F_out is nested in E_catch and
 * must run before the __except block. */
.globl prop_outer
prop_outer:
    .seh_proc prop_outer
    push rbp
    .seh_pushreg rbp
    mov rbp, rsp
    .seh_setframe rbp, 0
    push rbx
    .seh_pushreg rbx
    sub rsp, 0x30
    .seh_stackalloc 0x30
    .seh_endprologue
.Lpo_a_begin:
.Lpo_b_begin:
.Lpo_f_begin:
    call prop_mid
    nop
.Lpo_f_end:
    nop
.Lpo_b_end:
    nop
.Lpo_b_end2:
.Lpo_a_end:
    call fin_out_thunk
    mov eax, 0x888
    jmp .Lpo_out
.Lpo_except:
    mov eax, 0x777
.Lpo_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler prop_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lpo_scope:
    .long 3
    /* E_search: __try/__except, filter answers CONTINUE_SEARCH */
    .rva .Lpo_a_begin
    .rva .Lpo_a_end
    .rva prop_outer_search_thunk
    .rva .Lpo_except
    /* E_catch: __try/__except, filter answers EXECUTE_HANDLER */
    .rva .Lpo_b_begin
    .rva .Lpo_b_end
    .rva prop_outer_catch_thunk
    .rva .Lpo_except
    /* F_out: __try/__finally strictly inside E_catch */
    .rva .Lpo_f_begin
    .rva .Lpo_f_end
    .long 0
    .rva fin_out_thunk
    .text
    .seh_endproc

/* One absolute pointer keeps a .reloc directory in the image. */
    .section .rdata, "dr"
    .globl prop_reloc_anchor
prop_reloc_anchor:
    .quad fin_pi
