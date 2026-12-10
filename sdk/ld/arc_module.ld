/* Linker script for Arclet game modules (.arc), Phase 0 prototype.
 * Two segments with separate link bases so the packer can tell, for every pointer,
 * which segment it points into. Text (code + literals) goes to IRAM, everything
 * byte-addressed (rodata, data, bss) to DRAM: IRAM on ESP32 allows only 32-bit access. */
ENTRY(game_main)

SECTIONS
{
  .text 0x00000000 : ALIGN(4)
  {
    *(.entry.text)
    *(.literal .text .literal.* .text.* .iram1 .iram1.*)
    . = ALIGN(4);
  }

  .data 0x20000000 : ALIGN(4)
  {
    *(.rodata .rodata.* .data .data.* .sdata .sdata.* .dram1 .dram1.*)
    . = ALIGN(4);
  }

  .bss (NOLOAD) : ALIGN(4)
  {
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(4);
  }

  /* No constructors, exceptions or unwinding in modules (yet). */
  /DISCARD/ :
  {
    *(.comment) *(.note.*) *(.xtensa.info) *(.eh_frame) *(.init_array*) *(.fini_array*) *(.ctors*) *(.dtors*)
  }
}
