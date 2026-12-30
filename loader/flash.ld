ENTRY(flash_main)
SECTIONS {
    . = 0x180000;
    .text : { KEEP(*(.text.start)) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    ASSERT(flash_main == 0x180000, "FLASH entry moved")
    ASSERT(SIZEOF(.bss) == 0, "FLASH must not depend on cleared BSS")
    ASSERT(. <= 0x200000, "FLASH exceeds temporary RESMAN region")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
