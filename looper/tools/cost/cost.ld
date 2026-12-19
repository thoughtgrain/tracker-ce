/* The original Tracker's three memories, at the addresses the firmware's own linker script
   gives them, so the emulator can charge each access what that memory costs. */
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 1024K
    RAM   (rwx) : ORIGIN = 0x1FFF0000, LENGTH = 256K
    SDRAM (rw)  : ORIGIN = 0x70000000, LENGTH = 16M
}
ENTRY(cost_init)
SECTIONS
{
    .text : {
        *(.text*) *(.rodata*) *(.glue_7*) *(.vfp11_veneer) *(.v4_bx)
        KEEP(*(.init)) KEEP(*(.fini))
        . = ALIGN(4);
        __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .;
        __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .;
        __fini_array_start = .; KEEP(*(.fini_array)) __fini_array_end = .;
        *(.ARM.extab*) *(.ARM.exidx*) *(.eh_frame*)
        /* The firmware's "audio code" sections: flash on this processor. */
        *(.audio_core*) *(.fastrun*) *(.flashmem*)
    } > FLASH
    .data : { *(.data*) } > RAM
    .bss (NOLOAD) : { __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; end = .; _end = .; } > RAM
    .sdram (NOLOAD) : { *(.sdram*) } > SDRAM
}
