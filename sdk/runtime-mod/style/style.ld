/* RMS1: flat PIE, one resident descriptor, then a table of R_ARM_RELATIVE pairs. */
SECTIONS {
    .header 0 : { LONG(0x31534d52) LONG(ADDR(.controller)) LONG(ADDR(.rel.dyn)) LONG(_end) }
    .text : { *(.text .text.*) }
    .controller ALIGN(8) : { KEEP(*(.rm_style)) }
    ASSERT(SIZEOF(.controller) == 44, "expected exactly one RM_STYLE_MODULE declaration")
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.* .got .got.*) }
    .rel.dyn ALIGN(4) : { *(.rel.dyn) }
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) }
    _end = ALIGN(16);
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note* .dynsym .dynstr .gnu.hash .hash .dynamic) }
}
