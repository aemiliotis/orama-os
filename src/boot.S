/* Multiboot2 header, entry point, GDT and interrupt stubs (GNU as, no NASM needed) */
.section .multiboot, "a"
.align 8
hdr:
    .long 0xE85250D6, 0, hdr_end - hdr, -(0xE85250D6 + (hdr_end - hdr))
    .word 5, 0                  /* framebuffer request */
    .long 20, 800, 600, 32
    .align 8
    .word 0, 0
    .long 8
hdr_end:

.text
.global loader
loader:
    cli
    cld
    mov $stack_top, %esp
    xor %ebp, %ebp
    mov %eax, %edx              /* keep the magic number */
    mov %cr0, %eax              /* enable SSE for the model's arithmetic */
    and $~4, %eax
    or $2, %eax
    mov %eax, %cr0
    mov %cr4, %eax
    or $0x600, %eax
    mov %eax, %cr4
    mov %edx, %eax
    push %ebx                   /* multiboot info */
    push %eax                   /* magic */
    call kmain
1:  cli
    hlt
    jmp 1b

.global gdt_flush
gdt_flush:
    lgdt gdtp
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    ljmp $0x08, $2f
2:  ret

.macro IRQ name, handler
.global \name
\name:
    pusha
    cld
    call \handler
    popa
    iret
.endm
IRQ irq0_stub, timer_irq
IRQ irq1_stub, keyboard_irq
IRQ irq12_stub, mouse_irq
IRQ irq_master_stub, irq_master
IRQ irq_slave_stub, irq_slave

.global fault_stub
fault_stub:
    cli
    cld
    call kernel_fault
3:  hlt
    jmp 3b

.data
.align 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdtp:
    .word gdtp - gdt - 1
    .long gdt

.bss
.align 16
    .skip 262144
stack_top:
