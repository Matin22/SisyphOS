OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start32)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
    note PT_NOTE FLAGS(4);
}

SECTIONS
{
    . = 0x00100000;

    .note.pvh : ALIGN(4)
    {
        KEEP(*(.note.pvh))
    } :text :note

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    } :text

    .rodata : ALIGN(4096)
    {
        *(.rodata .rodata.*)
    } :text

    .data : ALIGN(4096)
    {
        *(.data .data.*)
    } :data

    /* Page tables placed outside __bss_start..__bss_end so _start64 never wipes them */
    .pagetables (NOLOAD) : ALIGN(4096)
    {
        KEEP(*(.pagetables))
    } :data

    .bss (NOLOAD) : ALIGN(4096)
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } :data

    . = ALIGN(16);
    _stack_bottom = .;
    . += 65536;
    _stack_top = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame*)
    }
}
