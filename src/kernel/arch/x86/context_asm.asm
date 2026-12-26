; WindClone — context-switch frame copy in x86_64 assembly (v0.1.487).
;
; sched_switch() saves the outgoing process's struct syscall_frame (176
; bytes, 22 qwords) and loads the incoming one on every switch. The C
; struct assignment compiled to `rep movsq`, which has a large startup
; cost under emulation for such a small copy. This routine moves the same
; 176 bytes with three batches of ordinary 8-byte loads/stores, no SSE,
; preserving rbx (the only callee-saved register it uses).
;
; void ctx_copy_asm(void *dst, const void *src)
;   rdi = dst, rsi = src; returns nothing. DF is clear on entry and untouched.
;
; SPDX-License-Identifier: MIT

BITS 64
section .text

global ctx_copy_asm
ctx_copy_asm:
    push rbx
    ; qwords 0..7 (bytes 0..63)
    mov rax, [rsi]
    mov rcx, [rsi + 8]
    mov rdx, [rsi + 16]
    mov r8,  [rsi + 24]
    mov r9,  [rsi + 32]
    mov r10, [rsi + 40]
    mov r11, [rsi + 48]
    mov rbx, [rsi + 56]
    mov [rdi],      rax
    mov [rdi + 8],  rcx
    mov [rdi + 16], rdx
    mov [rdi + 24], r8
    mov [rdi + 32], r9
    mov [rdi + 40], r10
    mov [rdi + 48], r11
    mov [rdi + 56], rbx
    ; qwords 8..15 (bytes 64..127)
    mov rax, [rsi + 64]
    mov rcx, [rsi + 72]
    mov rdx, [rsi + 80]
    mov r8,  [rsi + 88]
    mov r9,  [rsi + 96]
    mov r10, [rsi + 104]
    mov r11, [rsi + 112]
    mov rbx, [rsi + 120]
    mov [rdi + 64],  rax
    mov [rdi + 72],  rcx
    mov [rdi + 80],  rdx
    mov [rdi + 88],  r8
    mov [rdi + 96],  r9
    mov [rdi + 104], r10
    mov [rdi + 112], r11
    mov [rdi + 120], rbx
    ; qwords 16..21 (bytes 128..175)
    mov rax, [rsi + 128]
    mov rcx, [rsi + 136]
    mov rdx, [rsi + 144]
    mov r8,  [rsi + 152]
    mov r9,  [rsi + 160]
    mov r10, [rsi + 168]
    mov [rdi + 128], rax
    mov [rdi + 136], rcx
    mov [rdi + 144], rdx
    mov [rdi + 152], r8
    mov [rdi + 160], r9
    mov [rdi + 168], r10
    pop rbx
    ret

; void ctx_resume_asm(const struct syscall_frame *ctx) __attribute__((noreturn))
; Resumes the saved ring-3 frame directly: no copy into the outgoing kernel
; stack and no return through the syscall stub epilogue. rdi points at the
; 176-byte frame; DS/ES are set to the ring-3 data selector before rax is
; popped (rax is the syscall result). iretq restores rip/cs/rflags/rsp/ss.
global ctx_resume_asm
ctx_resume_asm:
    mov ax, 0x1B
    mov ds, ax
    mov es, ax
    mov rsp, rdi
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    iretq

; void thread_ctx_switch(uint64_t *old_rsp, uint64_t new_rsp)
; Sauvegarde les registres callee-saved sur la pile courante, memorise RSP
; dans *old_rsp, charge new_rsp et restaure les memes registres. Utilise par
; les threads noyau cooperatifs (kernel/thread.c).
global thread_ctx_switch
thread_ctx_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdi], rsp
    mov rsp, rsi
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
