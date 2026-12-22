; WindClone — minimal setjmp/longjmp for the freestanding Duktape port.
; Layout matches glibc's x86_64 jmp_buf prefix: rbx, rbp, r12-r15, rsp, rip.
; Duktape only uses these to unwind its protected-call catchpoints.
; SPDX-License-Identifier: MIT

bits 64

global _setjmp
global setjmp
global longjmp
global _longjmp

_setjmp:
setjmp:
    mov [rdi + 0], rbx
    mov [rdi + 8], rbp
    mov [rdi + 16], r12
    mov [rdi + 24], r13
    mov [rdi + 32], r14
    mov [rdi + 40], r15
    lea rax, [rsp + 8]
    mov [rdi + 48], rax
    mov rax, [rsp]
    mov [rdi + 56], rax
    xor eax, eax
    ret

longjmp:
_longjmp:
    mov rbx, [rdi + 0]
    mov rbp, [rdi + 8]
    mov r12, [rdi + 16]
    mov r13, [rdi + 24]
    mov r14, [rdi + 32]
    mov r15, [rdi + 40]
    mov rsp, [rdi + 48]
    mov rax, rsi
    test eax, eax
    jnz .val
    mov eax, 1
.val:
    jmp qword [rdi + 56]
