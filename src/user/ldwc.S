/* WindClone - /lib/ld-wc.so: minimal program interpreter.
 * Receives argc (rdi), argv (rsi), auxv (rdx) from the kernel and jumps to
 * AT_ENTRY with the original stack and arguments. The kernel has already
 * mapped the image, its DT_NEEDED libraries and static TLS. */
.global _start
.text
_start:
    mov %rdx, %rax
1:
    mov (%rax), %rcx
    test %rcx, %rcx
    jz 2f
    cmp $9, %rcx
    je 3f
    add $16, %rax
    jmp 1b
3:
    mov 8(%rax), %rax
    jmp *%rax
2:
    mov $60, %rax
    xor %rdi, %rdi
    int $0x80
4:  jmp 4b
