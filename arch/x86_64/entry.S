    /* PVH ELF64 boot note so qemu-system-x86_64 -kernel boots straight into _start32 */
    .section .note.pvh, "a", @note
    .align 4
    .long 4                    /* namesz */
    .long 4                    /* descsz */
    .long 18                   /* XEN_ELFNOTE_PHYS32_ENTRY */
    .asciz "Xen"
    .align 4
    .long _start32

    .section .pagetables, "aw", @nobits
    .align 4096
pml4:
    .skip 4096
pdpt:
    .skip 4096
pd:
    .skip 4096

    .section .text.entry, "ax"
    .code32
    .global _start32
    .extern __bss_start
    .extern __bss_end
    .extern _stack_top
    .extern kernel_main

_start32:
    cli
    cld

    /* Zero 12 KB of page tables (pml4, pdpt, pd) */
    movl    $pml4, %edi
    xorl    %eax, %eax
    movl    $(3 * 4096 / 4), %ecx
    rep stosl

    /* Identity-map first 1 GB using 512 x 2 MB pages */
    movl    $pdpt, %eax
    orl     $0x03, %eax        /* Present | Writable */
    movl    %eax, pml4

    movl    $pd, %eax
    orl     $0x03, %eax
    movl    %eax, pdpt

    movl    $pd, %edi
    movl    $0x83, %eax        /* Present | Writable | PS (2 MB) */
    movl    $512, %ecx
.Lmap_pd:
    movl    %eax, (%edi)
    addl    $0x200000, %eax
    addl    $8, %edi
    decl    %ecx
    jnz     .Lmap_pd

    /* Load CR3, enable PAE */
    movl    $pml4, %eax
    movl    %eax, %cr3
    movl    %cr4, %eax
    orl     $(1 << 5), %eax    /* CR4.PAE */
    movl    %eax, %cr4

    /* Set IA32_EFER.LME */
    movl    $0xC0000080, %ecx
    rdmsr
    orl     $(1 << 8), %eax
    wrmsr

    /* Enable paging -> IA-32e compatibility mode */
    movl    %cr0, %eax
    orl     $(1 << 31), %eax   /* CR0.PG */
    movl    %eax, %cr0

    lgdt    gdt64_ptr
    ljmp    $0x08, $_start64

    .code64
_start64:
    movw    $0x10, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %fs
    movw    %ax, %gs
    movw    %ax, %ss

    /* Enable SSE/SSE2 for freestanding floating-point codegen */
    movq    %cr0, %rax
    andq    $~(1 << 2), %rax   /* clear EM */
    orq     $(1 << 1), %rax    /* set MP */
    movq    %rax, %cr0

    movq    %cr4, %rax
    orq     $((1 << 9) | (1 << 10)), %rax  /* OSFXSR | OSXMMEXCPT */
    movq    %rax, %cr4

    /* Zero .bss (page tables are outside __bss_start..__bss_end) */
    movq    $__bss_start, %rdi
    movq    $__bss_end, %rcx
    subq    %rdi, %rcx
    shrq    $3, %rcx
    xorq    %rax, %rax
    rep stosq

    /* 16-byte aligned 64 KB stack */
    movq    $_stack_top, %rsp
    andq    $-16, %rsp

    call    kernel_main

.Lhalt:
    cli
    hlt
    jmp     .Lhalt

    .section .rodata
    .align 8
gdt64:
    .quad 0x0000000000000000   /* null */
    .quad 0x00AF9A000000FFFF   /* 0x08: 64-bit code */
    .quad 0x00CF92000000FFFF   /* 0x10: 64-bit data */
gdt64_end:

gdt64_ptr:
    .word (gdt64_end - gdt64 - 1)
    .long gdt64
