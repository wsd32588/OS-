.equ CODE_SELECTOR, 0x08
.equ DATA_SELECTOR, 0x10

.section .text.boot, "ax", @progbits
.code16
.global _start
_start:
    cli
    ljmp $0, $real_mode

real_mode:
    # Use zero-based segments for addresses such as the GDT pointer at 0x7cxx.
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %ss
    movw $_start, %sp

    lgdtl gdt_pointer
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmpl $CODE_SELECTOR, $protected_mode

.code32
protected_mode:
    movw $DATA_SELECTOR, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $_start, %esp

    cld
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    rep stosb

    call kernel_main

.Lhalt:
    hlt
    jmp .Lhalt

.global debug_putchar
.type debug_putchar, @function
debug_putchar:
    # At entry, the return address comes before the first C argument.
    movb 4(%esp), %al
    outb %al, $0xe9
    ret
.size debug_putchar, . - debug_putchar

.balign 8
gdt:
    .quad 0x0000000000000000
    .quad 0x00cf9a000000ffff  # Ring 0, flat 32-bit code segment
    .quad 0x00cf92000000ffff  # Ring 0, flat data and stack segment
gdt_end:

gdt_pointer:
    .word gdt_end - gdt - 1
    .long gdt

.section .note.GNU-stack, "", @progbits
