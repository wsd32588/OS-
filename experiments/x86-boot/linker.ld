OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    .boot 0x7c00 : {
        KEEP(*(.text.boot))
        *(.text .text.*)
        *(.rodata .rodata.*)
    } :text

    .data : {
        *(.data .data.*)
    } :data
    __payload_end = .;

    .signature 0x7dfe : {
        SHORT(0xaa55)
    } :data

    .bss 0x7e00 (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        __bss_end = .;
    } :data

    ASSERT(_start == 0x7c00, "boot code must start at 0x7c00")
    ASSERT(__payload_end <= 0x7dfe, "boot code and C must fit before the boot signature")

    /DISCARD/ : { *(.comment .note.* .eh_frame .eh_frame.*) }
}
