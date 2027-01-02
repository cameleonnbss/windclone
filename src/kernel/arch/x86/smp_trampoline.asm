; WindClone — trampoline SMP pour les AP (0.1.910).
; Copie a l'adresse physique 0x8000 et demarre par INIT/SIPI en mode reel.
; Passe en mode protege 32 bits, active PAE + paging + long mode, charge la
; pile par coeur et appelle smp_ap_entry(cpu) en C. Code et donnees dans un
; seul bloc plat de 4 KiB ; les offsets de donnees sont fixes a 0x800.
;
; SPDX-License-Identifier: MIT
[BITS 16]
[ORG 0x8000]

start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x20:pm32

[BITS 32]
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov eax, cr4
    or eax, (1 << 5) | (1 << 9) | (1 << 10) ; PAE + OSFXSR + OSXMMEXCPT
    mov cr4, eax
    mov eax, [0x8800]           ; CR3 du noyau
    mov cr3, eax
    mov ecx, 0xC0000080         ; EFER
    rdmsr
    or eax, (1 << 8) | (1 << 11) ; LME + NXE (comme le BSP)
    wrmsr
    mov eax, cr0
    or eax, 0x80000000          ; PG
    mov cr0, eax
    jmp 0x08:lm64

[BITS 64]
lm64:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor ax, ax
    mov fs, ax
    mov gs, ax
    mov rsp, [0x8810]           ; pile par coeur (adresse virtuelle haute)
    mov rdi, [0x8818]           ; index CPU
    mov rax, [0x8808]           ; smp_ap_entry
    call rax
.hang:
    cli
    hlt
    jmp .hang

; --- GDT du trampoline : 0x08 code64, 0x10 data, 0x20 code32 ----------
align 8
gdt:
    dq 0x0000000000000000       ; 0x00 null
    dq 0x00AF9A000000FFFF       ; 0x08 code 64 bits (L=1)
    dq 0x00CF92000000FFFF       ; 0x10 data 32/64
    dq 0x00CFF2000000FFFF       ; 0x18 user data (inutilise)
    dq 0x00CF9A000000FFFF       ; 0x20 code 32 bits (D=1)
gdt_end:

gdt_desc:
    dw gdt_end - gdt - 1
    dd gdt

; --- bloc de donnees a l'adresse physique 0x8800 ----------------------
times 0x800 - ($ - $$) db 0
; 0x8800: cr3 (u64, seul le bas 32 bits est lu en mode 32)
dq 0
; 0x8808: adresse virtuelle de smp_ap_entry
dq 0
; 0x8810: pile par coeur (top)
dq 0
; 0x8818: index du coeur
dq 0
times 4096 - ($ - $$) db 0
