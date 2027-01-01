/* WindClone — lot 0.1.873 : sonde SEH dans une DLL (.pdata/.xdata locaux).
 * int modseh_probe(int which) : 1 divise par zero -> 4242, 2 ecrit a 0x10
 * -> 4343. Le handler de langue et le filtre sont des RVA de la DLL, donc
 * le runtime doit trouver le module de la trame fautive. */
.intel_syntax noprefix
.text

modseh_lang_handler:
    jmp qword ptr [rip + __imp___C_specific_handler]

modseh_filter_thunk:
    jmp modseh_filter

.globl modseh_probe
.globl modseh_filter
modseh_probe:
    .seh_proc modseh_probe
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
    je .Lm_div_begin
    cmp ecx, 2
    je .Lm_av_begin
    mov eax, -1
    jmp .Lm_out
.Lm_div_begin:
    mov eax, 100
    xor edx, edx
.Lm_div_fault:
    div edx
.Lm_div_end:
    mov eax, -2
    jmp .Lm_out
.Lm_except_div:
    mov eax, 4242
    jmp .Lm_out
.Lm_av_begin:
    xor eax, eax
.Lm_av_fault:
    mov byte ptr [rax + 0x10], 0x55
.Lm_av_end:
    mov eax, -3
    jmp .Lm_out
.Lm_except_av:
    mov eax, 4343
.Lm_out:
    lea rsp, [rbp - 8]
    pop rbx
    pop rbp
    ret
    .seh_handler modseh_lang_handler, @except
    .seh_handlerdata
    .align 4
.Lm_scope:
    .long 2
    .rva .Lm_div_begin
    .rva .Lm_div_end
    .rva modseh_filter_thunk
    .rva .Lm_except_div
    .rva .Lm_av_begin
    .rva .Lm_av_end
    .rva modseh_filter_thunk
    .rva .Lm_except_av
    .text
    .seh_endproc
