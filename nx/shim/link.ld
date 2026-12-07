/* Guest runtime (ARM32) layout.  The host maps the whole arena at 0x90000000; this script only
   fixes where the runtime's own code/data live. */
ENTRY(_start)
SECTIONS
{
    . = 0x90000000;
    .text : {
        *(.text.start)
        *(.text*)
        *(.rodata*)
    }
    .data : ALIGN(8) {
        *(.data*)
        *(.got*)
    }
    .bss : ALIGN(8) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    }
    __shim_end = .;
    PROVIDE(end = .);
    PROVIDE(_end = .);
    PROVIDE(__end__ = .);
    PROVIDE(__exidx_start = .);
    PROVIDE(__exidx_end = .);
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.ARM.attributes) }
}
