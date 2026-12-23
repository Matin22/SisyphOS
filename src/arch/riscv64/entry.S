    .section .text.entry
    .global _start
    .extern __bss_start
    .extern __bss_end
    .extern _stack_top
    .extern kernel_main
    .extern rv64_trap

_start:
    csrr    t0, mhartid
    bnez    t0, .Lpark

    csrw    mie, zero
    csrw    mideleg, zero
    csrw    medeleg, zero

    la      t0, _trap_vector
    csrw    mtvec, t0

    /* Enable FPU (MSTATUS_FS = Dirty) */
    li      t0, 0x6000
    csrs    mstatus, t0
    fscsr   zero

    la      sp, _stack_top

    la      t0, __bss_start
    la      t1, __bss_end
.Lbss_loop:
    bgeu    t0, t1, .Lbss_done
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       .Lbss_loop
.Lbss_done:
    call    kernel_main

.Lpark:
    wfi
    j       .Lpark

    .align 4
_trap_vector:
    bnez    sp, .Ltrap_ok
    la      sp, _stack_top
.Ltrap_ok:
    csrr    a0, mcause
    csrr    a1, mepc
    csrr    a2, mtval
    call    rv64_trap
.Ltrap_halt:
    wfi
    j       .Ltrap_halt
