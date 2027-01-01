; WindClone — byte-copy primitives in x86_64 assembly (v0.1.487).
;
; The compiler's C loops in string.c copied one byte at a time; these
; versions move 32 bytes per iteration (four 8-byte movs, no SSE: the
; kernel must stay usable before CR4/SSE is enabled) with 8-byte and
; byte tails. strlen scans aligned 8-byte words so it can never cross a
; page boundary into an unmapped page. memmove keeps the backward byte
; path for the overlapping-destination case.
;
; System V AMD64 ABI: rdi, rsi, rdx, rcx, r8-r11 are caller-saved; rbx,
; rbp, r12-r15 must be preserved. DF is clear on entry (all kernel entry
; paths execute cld) and these routines never set it.
;
; SPDX-License-Identifier: MIT

BITS 64
section .text

; void *memcpy(void *dst, const void *src, size_t n)
global memcpy
memcpy:
    mov rax, rdi            ; return dst
    test rdx, rdx
    jz .done
    cmp rdx, 32
    jb .tail8
.loop32:
    mov r8,  [rsi]
    mov r9,  [rsi + 8]
    mov r10, [rsi + 16]
    mov r11, [rsi + 24]
    mov [rdi],      r8
    mov [rdi + 8],  r9
    mov [rdi + 16], r10
    mov [rdi + 24], r11
    add rsi, 32
    add rdi, 32
    sub rdx, 32
    cmp rdx, 32
    jae .loop32
.tail8:
    cmp rdx, 8
    jb .tail1
.loop8:
    mov r8, [rsi]
    mov [rdi], r8
    add rsi, 8
    add rdi, 8
    sub rdx, 8
    cmp rdx, 8
    jae .loop8
.tail1:
    test rdx, rdx
    jz .done
.byte_loop:
    mov r8b, [rsi]
    mov [rdi], r8b
    inc rsi
    inc rdi
    dec rdx
    jnz .byte_loop
.done:
    ret

; void *memset(void *dst, int c, size_t n)
global memset
memset:
    mov rax, rdi            ; return dst
    test rdx, rdx
    jz .done
    movzx esi, sil
    mov r8, 0x0101010101010101
    imul rsi, r8            ; c repeated in all 8 bytes
    cmp rdx, 32
    jb .tail8
.loop32:
    mov [rdi],      rsi
    mov [rdi + 8],  rsi
    mov [rdi + 16], rsi
    mov [rdi + 24], rsi
    add rdi, 32
    sub rdx, 32
    cmp rdx, 32
    jae .loop32
.tail8:
    cmp rdx, 8
    jb .tail1
.loop8:
    mov [rdi], rsi
    add rdi, 8
    sub rdx, 8
    cmp rdx, 8
    jae .loop8
.tail1:
    test rdx, rdx
    jz .done
.byte_loop:
    mov [rdi], sil
    inc rdi
    dec rdx
    jnz .byte_loop
.done:
    ret

; void *memmove(void *dst, const void *src, size_t n)
global memmove
memmove:
    mov rax, rdi
    test rdx, rdx
    jz .done
    cmp rdi, rsi
    jbe memcpy              ; no overlap, or forward copy is safe
    lea rcx, [rsi + rdx]
    cmp rdi, rcx
    jae memcpy              ; dst starts at or after src+n
    ; Overlapping with dst > src: copy backward from the end, 8 bytes at a
    ; time (v0.1.644). The old byte loop cost ~1 cycle per byte under
    ; emulation; the qword loop is safe for any distance >= 1 because each
    ; load happens before the store that overwrites only higher addresses.
    add rsi, rdx
    add rdi, rdx
    cmp rdx, 8
    jb .back1
.back8:
    sub rsi, 8
    sub rdi, 8
    mov r8, [rsi]
    mov [rdi], r8
    sub rdx, 8
    cmp rdx, 8
    jae .back8
.back1:
    test rdx, rdx
    jz .done
.back_byte:
    dec rsi
    dec rdi
    mov cl, [rsi]
    mov [rdi], cl
    dec rdx
    jnz .back_byte
.done:
    ret

; int memcmp(const void *a, const void *b, size_t n)
global memcmp
memcmp:
    mov r9, rdx             ; remaining length (rdx is caller-saved, r9 too)
    cmp r9, 8
    jb .bytes
.loop8:
    mov rcx, [rdi]
    mov r8,  [rsi]
    cmp rcx, r8
    jne .diff8
    add rdi, 8
    add rsi, 8
    sub r9, 8
    cmp r9, 8
    jae .loop8
.bytes:
    test r9, r9
    jz .equal
.byte_loop:
    movzx eax, byte [rdi]
    movzx ecx, byte [rsi]
    cmp eax, ecx
    jne .diff
    inc rdi
    inc rsi
    dec r9
    jnz .byte_loop
.equal:
    xor eax, eax
    ret
.diff8:
    ; The first differing byte is the lowest set bit of (a ^ b) / 8.
    xor rcx, r8
    bsf rcx, rcx
    shr ecx, 3
    movzx eax, byte [rdi + rcx]
    movzx r8d, byte [rsi + rcx]
    sub eax, r8d
    ret
.diff:
    sub eax, ecx
    ret

; size_t strlen(const char *s)
global strlen
strlen:
    mov rax, rdi            ; original pointer, for the final subtraction
    test rdi, 7
    jz .aligned
.unalign:
    cmp byte [rdi], 0
    je .found
    inc rdi
    test rdi, 7
    jnz .unalign
.aligned:
    mov r8, 0x0101010101010101
    mov r9, 0x8080808080808080
.word_loop:
    mov rdx, [rdi]          ; aligned 8-byte load: never crosses a page
    mov r10, rdx
    sub r10, r8
    not rdx
    and r10, rdx
    and r10, r9
    jnz .zero_byte
    add rdi, 8
    jmp .word_loop
.zero_byte:
    bsf r10, r10
    shr r10, 3
    add rdi, r10
.found:
    sub rdi, rax
    mov rax, rdi
    ret

; void *memchr(const void *s, int c, size_t n)
; The kernel's scans (paths, config lines, game tables) go through the
; string instruction REPNE SCASB: DF is clear on entry by the kernel ABI.
global memchr
memchr:
    movzx eax, sil
    mov rcx, rdx
    test rcx, rcx
    jz .none
    repne scasb
    jne .none
    lea rax, [rdi - 1]
    ret
.none:
    xor eax, eax
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
