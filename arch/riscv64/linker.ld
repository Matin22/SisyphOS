OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 128M
}

SECTIONS
{
    . = 0x80000000;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    } > RAM

    .rodata : ALIGN(4096)
    {
        *(.srodata .srodata.*)
        *(.rodata .rodata.*)
    } > RAM

    .data : ALIGN(4096)
    {
        *(.sdata .sdata.*)
        *(.data .data.*)
    } > RAM

    .bss (NOLOAD) : ALIGN(4096)
    {
        __bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } > RAM

    . = ALIGN(16);
    _stack_bottom = .;
    . += 65536;
    _stack_top = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame*)
        *(.note.*)
    }
}
