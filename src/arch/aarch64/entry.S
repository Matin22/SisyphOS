    .section .text.entry
    .global _start
    .extern __bss_start
    .extern __bss_end
    .extern _stack_top
    .extern kernel_main

_start:
    /* Park secondary cores */
    mrs     x0, mpidr_el1
    and     x0, x0, #0xFF
    cbnz    x0, .Lpark

    /* Mask all exceptions/interrupts (DAIF) */
    msr     daifset, #0xF

    /* Enable FP/SIMD in EL1 (CPACR_EL1.FPEN = 0b11) */
    mov     x0, #(3 << 20)
    msr     cpacr_el1, x0
    isb

    /* Set up 16-byte aligned 64 KB stack */
    adrp    x0, _stack_top
    add     x0, x0, :lo12:_stack_top
    mov     sp, x0

    /* Zero .bss */
    adrp    x0, __bss_start
    add     x0, x0, :lo12:__bss_start
    adrp    x1, __bss_end
    add     x1, x1, :lo12:__bss_end
.Lbss_loop:
    cmp     x0, x1
    b.hs    .Lbss_done
    str     xzr, [x0], #8
    b       .Lbss_loop
.Lbss_done:

    bl      kernel_main

.Lpark:
    wfe
    b       .Lpark
